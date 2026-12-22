#!/usr/bin/python3
"""Obsidian agent: runs next to Obsidian inside the arm64 environment.

It connects three things:
  * the X server (Xvfb): reports which screen areas changed (XDamage);
  * Obsidian itself, over the Chrome DevTools Protocol on 127.0.0.1: injects
    pen, touch and text input, and asks where drawing areas are on screen;
  * the bridge app (InkView, outside the environment) over a unix socket.

Obsidian's own files are not modified. Line protocol on the unix socket:
  agent -> bridge   H w h scale          hello: screen size in pixels, UI scale
                    D x y w h            screen area changed
                    Z n (x y w h)*n      drawing areas (pen draws ink there)
                    X n (x y w h)*n      buttons and toolbars inside them
                    S text               status for the bridge's bar
  bridge -> agent   P d|m|u x y pressure tiltx tilty buttons   pen
                    T d|m|u id x y       finger
                    C                    close the window in front
                    I text               insert text (\\n and \\\\ escaped)
                    K name               key: Enter, Backspace, Escape, Tab ...
                    Q                    quit
                    F n title            (direct mode) number of windows, title of the one in front
                    N                    (direct mode) the screen changed
All coordinates are screen pixels.

Direct mode (OBS_DISPLAY=wayland): the bridge app is the display server
itself, so there is no X server here and no input passes through the agent.
The agent then only reads the drawing areas and the handwriting plugin's
events, and inserts text that the keyboard layout cannot type.
"""
import base64, json, os, selectors, socket, struct, sys, time, urllib.request

RUN = os.environ.get("OBS_RUN", "/run/obs")
PORT = int(os.environ.get("OBS_CDP_PORT", "9222"))
SCALE = float(os.environ.get("OBS_SCALE", "1.75"))
ZONE_SEL = os.environ.get(
    "OBS_ZONE_SELECTORS",
    ".tl-container, .excalidraw .excalidraw__canvas, .ddc_ink_drawing-editor, "
    ".ddc_ink_writing-editor, canvas.ink-canvas, .handwriting-canvas")
EXCL_SEL = os.environ.get(
    "OBS_EXCLUDE_SELECTORS",
    "button, input, select, textarea, [role=button], .tlui-toolbar, .tlui-menu-zone, "
    ".tlui-style-panel, .tlui-navigation-zone, .Island, .App-toolbar, .ddc_ink_btn, .clickable-icon")
LOG = open(os.path.join(RUN, "agent.log"), "a", buffering=1)


def log(*a):
    print(time.strftime("%H:%M:%S"), *a, file=LOG)


# ---------------------------------------------------------------- DevTools
class CDP:
    """Minimal DevTools client: one websocket, text frames only."""

    def __init__(self):
        self.sock = None
        self.buf = b""
        self.next_id = 1
        self.pending = {}
        self.last_try = 0.0
        self.on_event = None
        self.errors = 0
        self.pages = {}
        self.session = None

    def connect(self):
        """Attach to the browser; every window (page) becomes a session."""
        self.last_try = time.time()
        try:
            with urllib.request.urlopen("http://127.0.0.1:%d/json/version" % PORT, timeout=1) as r:
                url = json.load(r)["webSocketDebuggerUrl"]
        except Exception:
            return False
        path = url.split("%d" % PORT, 1)[1]
        s = socket.create_connection(("127.0.0.1", PORT), timeout=2)
        key = base64.b64encode(os.urandom(16)).decode()
        s.sendall(("GET %s HTTP/1.1\r\nHost: 127.0.0.1:%d\r\nUpgrade: websocket\r\n"
                   "Connection: Upgrade\r\nSec-WebSocket-Key: %s\r\n"
                   "Sec-WebSocket-Version: 13\r\n\r\n" % (path, PORT, key)).encode())
        head = b""
        while b"\r\n\r\n" not in head:
            c = s.recv(4096)
            if not c:
                return False
            head += c
        if b" 101 " not in head.split(b"\r\n", 1)[0]:
            log("devtools refused:", head[:120])
            return False
        self.buf = head.split(b"\r\n\r\n", 1)[1]
        s.settimeout(None)
        s.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
        self.sock = s
        self.pages = {}      # sessionId -> {"title":, "url":, "id":}
        self.session = None  # the window that gets input
        self.browser("Target.setDiscoverTargets", {"discover": True})
        self.browser("Target.setAutoAttach", {"autoAttach": True, "waitForDebuggerOnStart": False,
                                              "flatten": True})
        log("devtools connected")
        return True

    def browser(self, method, params=None):
        self.send(method, params, session="")

    def main_session(self):
        """The main Obsidian window (the one that has `app`)."""
        for sid, p in self.pages.items():
            if p["url"].startswith("app://obsidian.md/index"):
                return sid
        return None

    def pick(self, title):
        """Send input to the window whose title is `title` (the top X window)."""
        best = None
        for sid, p in self.pages.items():
            if title and p["title"] == title:
                best = sid
        if best is None and title and self.sock:
            # titles change after a window opens: ask again, the next pick finds it
            def got(msg):
                for ti in msg.get("result", {}).get("targetInfos", []):
                    for pg in self.pages.values():
                        if pg["id"] == ti.get("targetId"):
                            pg["title"], pg["url"] = ti.get("title", ""), ti.get("url", "")
            self.send("Target.getTargets", {}, got, session="")
        self.session = best or self.main_session() or next(iter(self.pages), None)

    def on_target(self, msg):
        m, p = msg.get("method"), msg.get("params", {})
        if m == "Target.attachedToTarget":
            ti = p["targetInfo"]
            # a window opened by an attached page starts paused: let it run
            self.send("Runtime.runIfWaitingForDebugger", session=p["sessionId"])
            if ti.get("type") == "page":
                sid = p["sessionId"]
                self.pages[sid] = {"title": ti.get("title", ""), "url": ti.get("url", ""),
                                   "id": ti["targetId"]}
                self.send("Runtime.enable", session=sid)
                self.send("Runtime.addBinding", {"name": "__inkpadEvt"}, session=sid)
                if HIDE_BUTTONS:
                    self.send("Page.addScriptToEvaluateOnNewDocument", {"source": STYLE_JS}, session=sid)
                    self.send("Runtime.evaluate", {"expression": STYLE_JS}, session=sid)
                log("window attached:", ti.get("title"), ti.get("url"))
                if self.session is None:
                    self.session = sid
        elif m == "Target.detachedFromTarget":
            if self.pages.pop(p.get("sessionId"), None):
                log("window detached")
            if self.session == p.get("sessionId"):
                self.session = self.main_session()
        elif m == "Target.targetInfoChanged":
            ti = p["targetInfo"]
            for pg in self.pages.values():
                if pg["id"] == ti["targetId"]:
                    pg["title"], pg["url"] = ti.get("title", ""), ti.get("url", "")

    def send(self, method, params=None, cb=None, session=None):
        """Send to `session` (default: the window that gets input; "" = browser)."""
        if not self.sock:
            return
        if session is None:
            session = self.session
            if session is None:
                return
        i = self.next_id
        self.next_id += 1
        if cb:
            self.pending[i] = cb
        m = {"id": i, "method": method, "params": params or {}}
        if session:
            m["sessionId"] = session
        data = json.dumps(m).encode()
        n = len(data)
        mask = os.urandom(4)
        if n < 126:
            head = struct.pack("!BB", 0x81, 0x80 | n)
        elif n < 65536:
            head = struct.pack("!BBH", 0x81, 0x80 | 126, n)
        else:
            head = struct.pack("!BBQ", 0x81, 0x80 | 127, n)
        body = bytes(b ^ mask[k & 3] for k, b in enumerate(data))
        try:
            self.sock.sendall(head + mask + body)
        except OSError as e:
            log("devtools send failed:", e)
            self.close()

    def close(self):
        if self.sock:
            try:
                self.sock.close()
            except OSError:
                pass
        self.sock = None
        self.pending.clear()

    def on_readable(self):
        try:
            c = self.sock.recv(65536)
        except OSError:
            c = b""
        if not c:
            log("devtools closed")
            self.close()
            return
        self.buf += c
        while True:
            b = self.buf
            if len(b) < 2:
                return
            n = b[1] & 0x7F
            off = 2
            if n == 126:
                if len(b) < 4:
                    return
                n = struct.unpack("!H", b[2:4])[0]
                off = 4
            elif n == 127:
                if len(b) < 10:
                    return
                n = struct.unpack("!Q", b[2:10])[0]
                off = 10
            if len(b) < off + n:
                return
            op = b[0] & 0x0F
            payload = b[off:off + n]
            self.buf = b[off + n:]
            if op == 1:
                try:
                    msg = json.loads(payload)
                except ValueError:
                    continue
                cb = self.pending.pop(msg.get("id"), None)
                if "error" in msg and self.errors < 20:
                    self.errors += 1
                    log("devtools error:", json.dumps(msg["error"])[:200])
                if cb:
                    cb(msg)
                elif msg.get("method") == "Runtime.bindingCalled" and self.on_event:
                    self.on_event(msg["params"].get("payload", ""))
                elif msg.get("method", "").startswith("Target."):
                    self.on_target(msg)
            elif op == 8:
                self.close()
                return


WAYLAND = os.environ.get("OBS_DISPLAY", "") == "wayland"


class NoDisplay:
    """Direct mode: the bridge owns the screen; nothing to watch here."""

    def __init__(self):
        self.w = int(os.environ.get("OBS_W", "1404"))
        self.h = int(os.environ.get("OBS_H", "1672"))
        self.top_title = None
        self.n_windows = 0
        self.popups = 0
        self._r, self._w = os.pipe()

    def fileno(self):
        return self._r

    def fit_windows(self):
        return False

    def read(self):
        return []


# ---------------------------------------------------------------- X damage
class Damage:
    def __init__(self):
        from Xlib import display
        from Xlib.ext import damage
        self.d = display.Display()
        scr = self.d.screen()
        self.w, self.h = scr.width_in_pixels, scr.height_in_pixels
        if not self.d.has_extension("DAMAGE"):
            raise RuntimeError("X server has no DAMAGE extension")
        self.d.damage_query_version()
        self.top_title = None
        self.n_windows = 0
        self.popups = 0
        self.xg = None
        self.dmg = scr.root.damage_create(damage.DamageReportRawRectangles)
        self.ev = self.d.extension_event.DamageNotify
        self.d.sync()

    def fileno(self):
        return self.d.fileno()

    def fit_windows(self):
        """There is no window manager: make Obsidian's windows fill the screen."""
        from Xlib import X
        n = 0
        self.top_title = None
        self.n_windows = 0
        self.popups = 0
        try:
            for w in self.d.screen().root.query_tree().children:
                a = w.get_attributes()
                g = w.get_geometry()
                if a.map_state == X.IsViewable and a.override_redirect and g.width > 20 and g.height > 20:
                    self.popups += 1  # the list of a dropdown: its own X window
                if a.map_state != X.IsViewable or a.override_redirect or g.width < 300:
                    continue
                try:
                    name = w.get_full_text_property(self.d.intern_atom("_NET_WM_NAME")) or w.get_wm_name()
                except Exception:
                    name = None
                self.n_windows += 1
                if name:
                    self.top_title = name  # children are listed bottom to top
                if (g.x, g.y, g.width, g.height) != (0, 0, self.w, self.h):
                    w.configure(x=0, y=0, width=self.w, height=self.h)
                    n += 1
            self.d.sync()
        except Exception as e:
            log("fit_windows:", e)
        return n

    # --- input for windows that are not Obsidian pages (native file dialogs) ---
    def x_pointer(self, phase, x, y):
        """A tap is a click; a vertical drag turns the mouse wheel (lists scroll)."""
        from Xlib import X
        from Xlib.ext import xtest
        x, y = int(x), int(y)
        xtest.fake_input(self.d, X.MotionNotify, x=x, y=y)
        if phase == "d":
            self.xg = [y, y, False]  # start y, last wheel y, scrolled
        elif phase == "m" and self.xg:
            if abs(y - self.xg[0]) > 25:
                self.xg[2] = True
            while self.xg[2] and abs(y - self.xg[1]) >= 40:
                up = y < self.xg[1]  # finger moves up: content moves up
                self.xg[1] += -40 if up else 40
                b = 5 if up else 4
                xtest.fake_input(self.d, X.ButtonPress, b)
                xtest.fake_input(self.d, X.ButtonRelease, b)
        elif phase == "u":
            if self.xg and not self.xg[2]:
                xtest.fake_input(self.d, X.ButtonPress, 1)
                xtest.fake_input(self.d, X.ButtonRelease, 1)
            self.xg = None
        self.d.sync()

    def x_key(self, keysym, shift=False):
        from Xlib import X, XK
        from Xlib.ext import xtest
        kc = self.d.keysym_to_keycode(keysym)
        if not kc:
            return
        sh = self.d.keysym_to_keycode(XK.XK_Shift_L)
        if shift:
            xtest.fake_input(self.d, X.KeyPress, sh)
        xtest.fake_input(self.d, X.KeyPress, kc)
        xtest.fake_input(self.d, X.KeyRelease, kc)
        if shift:
            xtest.fake_input(self.d, X.KeyRelease, sh)
        self.d.sync()

    def x_text(self, text):
        from Xlib import XK
        for ch in text:
            ks = XK.XK_Return if ch == "\n" else XK.string_to_keysym(ch) or ord(ch)
            if ch == " ":
                ks = XK.XK_space
            kc = self.d.keysym_to_keycode(ks)
            if not kc:
                names = {"/": "slash", ".": "period", "-": "minus", "_": "underscore", ",": "comma",
                         ":": "colon", "~": "asciitilde", "(": "parenleft", ")": "parenright",
                         "+": "plus", "=": "equal", "@": "at", "#": "numbersign", "&": "ampersand",
                         "'": "apostrophe", "!": "exclam", "?": "question", ";": "semicolon"}
                ks = XK.string_to_keysym(names.get(ch, ""))
                kc = self.d.keysym_to_keycode(ks) if ks else 0
            if not kc:
                continue
            self.x_key(ks, shift=self.d.keycode_to_keysym(kc, 0) != ks)

    def read(self):
        """Return the changed rectangles reported since the last call."""
        out = []
        for _ in range(self.d.pending_events()):
            e = self.d.next_event()
            if e.type == self.ev:
                a = e.area
                out.append((a.x, a.y, a.width, a.height))
        return out


def merge(rects, w, h):
    """Merge rectangles into at most a few larger ones (cheap for E-Ink)."""
    out = []
    for x, y, rw, rh in rects:
        x0, y0, x1, y1 = max(0, x), max(0, y), min(w, x + rw), min(h, y + rh)
        if x1 <= x0 or y1 <= y0:
            continue
        for i, (a0, b0, a1, b1) in enumerate(out):
            # merge when they overlap or nearly touch
            if x0 <= a1 + 24 and a0 <= x1 + 24 and y0 <= b1 + 24 and b0 <= y1 + 24:
                out[i] = (min(a0, x0), min(b0, y0), max(a1, x1), max(b1, y1))
                break
        else:
            out.append((x0, y0, x1, y1))
    if len(out) > 6:
        out = [(min(r[0] for r in out), min(r[1] for r in out),
                max(r[2] for r in out), max(r[3] for r in out))]
    return out


ZONE_JS = """(()=>{const R=(s)=>{const o=[];let l;try{l=document.querySelectorAll(s)}catch(e){return o}
for(const e of l){const r=e.getBoundingClientRect();
if(r.width>8&&r.height>8&&r.bottom>0&&r.right>0&&r.top<innerHeight&&r.left<innerWidth)
o.push([Math.round(r.x),Math.round(r.y),Math.round(r.width),Math.round(r.height)])}return o};
const hit=(z,l)=>l.filter(b=>z.some(a=>b[0]<a[0]+a[2]&&a[0]<b[0]+b[2]&&b[1]<a[1]+a[3]&&a[1]<b[1]+b[3])).slice(0,60);
const cover=(z)=>{const G=12,cells=[],cnt=new Map();
for(const a of z)for(let y=a[1]+G/2;y<a[1]+a[3];y+=G)for(let x=a[0]+G/2;x<a[0]+a[2];x+=G){
const e=document.elementFromPoint(x,y);cells.push([x,y,e]);cnt.set(e,(cnt.get(e)||0)+1)}
let top=null,n=0;for(const [e,c] of cnt)if(c>n){n=c;top=e}
const runs=[];for(const [x,y,e] of cells){if(e===top)continue;const l=runs[runs.length-1];
if(l&&l[1]===y-G/2&&l[0]+l[2]===x-G/2)l[2]+=G;else runs.push([x-G/2,y-G/2,G,G])}
const out=[];for(const r of runs){const p=out.find(o=>o[0]===r[0]&&o[2]===r[2]&&o[1]+o[3]===r[1]);
if(p)p[3]+=G;else out.push(r)}
if(out.length>60){let x0=1e9,y0=1e9,x1=0,y1=0;for(const o of out){x0=Math.min(x0,o[0]);y0=Math.min(y0,o[1]);
x1=Math.max(x1,o[0]+o[2]);y1=Math.max(y1,o[1]+o[3])}return [[x0,y0,x1-x0,y1-y0]]}
return out.map(o=>[o[0]-2,o[1]-2,o[2]+4,o[3]+4])};
let api=null;try{api=window.app.plugins.plugins.finenotes.api}catch(e){}
if(api&&api.activeNotebook){
 if(!window.__inkpadHooked&&window.__inkpadEvt){window.__inkpadHooked=1;
  for(const ev of ['pen-down','pen-up','stroke-saved','view-changed'])
   api.on(ev,p=>{try{window.__inkpadEvt(JSON.stringify({ev:ev,p:p,t:performance.now()}))}catch(e){}});
  api.on('unload',()=>{window.__inkpadHooked=0})}
 let nb=null;try{nb=api.activeNotebook()}catch(e){}
 if(nb){const p=nb.pane,z=[];
  if(nb.pen)for(const g of nb.pages){const x0=Math.max(g.left,p.left),y0=Math.max(g.top,p.top),
   x1=Math.min(g.left+g.width,p.left+p.width),y1=Math.min(g.top+g.height,p.top+p.height);
   if(x1>x0&&y1>y0)z.push([x0,y0,x1-x0,y1-y0])}
  return JSON.stringify({src:'finenotes',z:z,x:cover(z),pen:nb.pen,zoom:nb.zoom})}
 return JSON.stringify({src:'finenotes',z:[],x:[],pen:null})}
const z=R(%s);return JSON.stringify({src:'dom',z:z,x:z.length?hit(z,R(%s)):[],pen:null})})()""" % (
    json.dumps(ZONE_SEL), json.dumps(EXCL_SEL))

# Obsidian's own minimise/maximise/close buttons make no sense on the InkPad
# (the bridge's bar has Close, and the home gesture leaves the app). They are
# hidden by a style added to the running page; no file of Obsidian changes.
STYLE_JS = """(()=>{const f=()=>{if(!document.head||document.getElementById('inkpad-style'))return;
const s=document.createElement('style');s.id='inkpad-style';
s.textContent='.titlebar-button-container.mod-right{display:none!important}body{--frame-right-space:0px!important}';
document.head.appendChild(s)};f();document.addEventListener('DOMContentLoaded',f)})()"""
HIDE_BUTTONS = os.environ.get("OBS_HIDE_WINDOW_BUTTONS", "1") != "0"

KEYS = {"Enter": (13, "\r"), "Backspace": (8, ""), "Escape": (27, ""), "Tab": (9, "\t"),
        "ArrowLeft": (37, ""), "ArrowUp": (38, ""), "ArrowRight": (39, ""), "ArrowDown": (40, ""),
        "Delete": (46, "")}


def main():
    try:
        os.unlink(os.path.join(RUN, "bridge.sock"))
    except OSError:
        pass
    srv = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    srv.bind(os.path.join(RUN, "bridge.sock"))
    os.chmod(os.path.join(RUN, "bridge.sock"), 0o666)
    srv.listen(1)
    dmg = NoDisplay() if WAYLAND else Damage()
    cdp = CDP()
    sel = selectors.DefaultSelector()
    sel.register(srv, selectors.EVENT_READ, "srv")
    sel.register(dmg, selectors.EVENT_READ, "x")
    bridge = None
    bbuf = b""
    zones_sent = None
    last_zone = 0.0
    zone_due = 0.0
    pen_down = False
    stats = {"pen": 0, "dmg": 0}
    last_pen_up = [0.0]
    touches = {}       # fingers that are down, by slot
    x_route = False    # the top window is not an Obsidian page
    gesture_x = False  # the current press goes to X
    x_id = None        # which finger (or the pen) that press is
    log("agent up, screen %dx%d scale %.2f" % (dmg.w, dmg.h, SCALE))

    def to_bridge(line):
        nonlocal bridge
        if bridge:
            try:
                bridge.sendall(line.encode() + b"\n")
            except OSError:
                drop_bridge()

    def drop_bridge():
        nonlocal bridge, zones_sent
        if bridge:
            sel.unregister(bridge)
            bridge.close()
            log("bridge disconnected")
        bridge = None
        zones_sent = None

    def on_zones(msg):
        nonlocal zones_sent
        try:
            v = json.loads(msg["result"]["result"]["value"])
        except Exception:
            return
        key = json.dumps(v)
        if key == zones_sent:
            return
        zones_sent = key
        for tag, rects in (("Z", v["z"]), ("X", v["x"])):
            flat = " ".join("%d %d %d %d" % tuple(int(round(c * SCALE)) for c in r) for r in rects)
            to_bridge(("%s %d %s" % (tag, len(rects), flat)).rstrip())
        pen = v.get("pen")
        if pen:
            c = pen.get("color", "#000000").lstrip("#")
            try:
                r, g, b = int(c[0:2], 16), int(c[2:4], 16), int(c[4:6], 16)
            except ValueError:
                r = g = b = 0
            gray = (r * 299 + g * 587 + b * 114) // 1000
            to_bridge("W %.2f %d %s" % (pen.get("width", 2) * SCALE, gray, pen.get("tool", "pen")))
        log("zones:", v.get("src"), len(v["z"]), "exclusions:", len(v["x"]), "pen:", pen)

    XKEYS = {"Enter": 0xFF0D, "Backspace": 0xFF08, "Escape": 0xFF1B, "Tab": 0xFF09,
             "ArrowLeft": 0xFF51, "ArrowUp": 0xFF52, "ArrowRight": 0xFF53, "ArrowDown": 0xFF54,
             "Delete": 0xFFFF}

    def handle(line):
        nonlocal pen_down, zone_due, gesture_x, x_id
        p = line.split(" ")
        c = p[0]
        if c == "F":
            dmg.n_windows = int(p[1]) if len(p) > 1 and p[1].isdigit() else 0
            dmg.top_title = " ".join(p[2:])
            zone_due = time.time()
            return
        if c == "N":
            if zone_due == 0.0:
                zone_due = time.time() + 0.15
            return
        if WAYLAND and c in ("P", "T", "K", "C"):
            return
        if c in ("P", "T") and len(p) >= 5:
            # a native window (file dialog) is in front: it only takes X input
            if p[1] == "d" and not touches and not gesture_x:
                if not x_route:
                    dmg.fit_windows()  # a dropdown list may have opened just now
                gesture_x = x_route or dmg.popups > 0
                x_id = p[2] if c == "T" else "pen"
            if gesture_x:
                if (p[2] if c == "T" else "pen") != x_id:
                    return  # a second finger: nothing for a mouse to do
                xy = (p[2], p[3]) if c == "P" else (p[3], p[4])
                dmg.x_pointer(p[1], float(xy[0]), float(xy[1]))
                if p[1] == "u":
                    gesture_x = False
                return
        elif c == "I" and x_route:
            dmg.x_text(line[2:].replace("\\n", "\n").replace("\\\\", "\\"))
            return
        elif c == "K" and x_route and len(p) >= 2 and p[1] in XKEYS:
            dmg.x_key(XKEYS[p[1]])
            return
        if c == "P" and len(p) >= 8:
            ph = p[1]
            x, y = float(p[2]) / SCALE, float(p[3]) / SCALE
            force = max(0.0, min(1.0, float(p[4]) / 4095.0))
            # No tilt: InkView's two extra values (about 400..4200) are not degrees,
            # and DevTools rejects the whole event when tilt is outside -90..90.
            ev = {"x": x, "y": y, "button": "left", "pointerType": "pen"}
            if ph == "d":
                pen_down = True
                ev.update(type="mousePressed", buttons=1, clickCount=1, force=max(force, 0.02))
            elif ph == "m":
                ev.update(type="mouseMoved", buttons=1 if pen_down else 0,
                          force=max(force, 0.02) if pen_down else 0)
                if not pen_down:
                    ev["button"] = "none"
            else:
                pen_down = False
                last_pen_up[0] = time.time()
                ev.update(type="mouseReleased", buttons=0, clickCount=1, force=0)
                zone_due = time.time() + 0.4
            stats["pen"] += 1
            cdp.send("Input.dispatchMouseEvent", ev)
        elif c == "T" and len(p) >= 5:
            # DevTools wants every finger that is down with each event
            ph, tid = p[1], int(p[2])
            pt = {"x": float(p[3]) / SCALE, "y": float(p[4]) / SCALE, "id": tid,
                  "radiusX": 4, "radiusY": 4, "force": 1}
            if ph == "u":
                touches.pop(tid, None)
            else:
                touches[tid] = pt
            t = {"d": "touchStart", "m": "touchMove", "u": "touchEnd"}[ph]
            cdp.send("Input.dispatchTouchEvent", {"type": t, "touchPoints": list(touches.values())})
            if ph == "u" and not touches:
                zone_due = time.time() + 0.4
        elif c == "I":
            text = line[2:].replace("\\n", "\n").replace("\\\\", "\\")
            cdp.send("Input.insertText", {"text": text})
        elif c == "K" and len(p) >= 2 and p[1] in KEYS:
            code, text = KEYS[p[1]]
            base = {"key": p[1], "code": p[1], "windowsVirtualKeyCode": code,
                    "nativeVirtualKeyCode": code}
            down = dict(base, type="keyDown" if text else "rawKeyDown")
            if text:
                down["text"] = text
            cdp.send("Input.dispatchKeyEvent", down)
            cdp.send("Input.dispatchKeyEvent", dict(base, type="keyUp"))
        elif c == "C":
            # close what is in front: a native dialog, or a second Obsidian window
            if x_route:
                dmg.x_key(XKEYS["Escape"])
            elif cdp.session and cdp.session != cdp.main_session():
                cdp.browser("Target.closeTarget", {"targetId": cdp.pages[cdp.session]["id"]})
            else:
                handle("K Escape")
        elif c == "Q":
            log("quit requested")
            sys.exit(0)

    def on_page_event(payload):
        nonlocal zone_due
        try:
            e = json.loads(payload)
        except ValueError:
            return
        ev, p = e.get("ev"), e.get("p") or {}
        if ev == "stroke-saved":
            r = p.get("rect") or {}
            to_bridge("E saved %d %d %d %d" % tuple(int(round(r.get(k, 0) * SCALE))
                                                    for k in ("left", "top", "width", "height")))
            if last_pen_up[0]:
                log("stroke saved %.0f ms after pen-up" % ((time.time() - last_pen_up[0]) * 1000))
                last_pen_up[0] = 0
        elif ev == "view-changed":
            zone_due = time.time() + 0.05
        elif ev in ("pen-down", "pen-up"):
            to_bridge("E " + ev)

    cdp.on_event = on_page_event
    last_fit = 0.0
    last_style = 0.0
    pending = []
    flush_at = None
    while True:
        now = time.time()
        timeout = 0.5
        if flush_at is not None:
            timeout = max(0.0, flush_at - now)
        for key, _ in sel.select(timeout):
            tag = key.data
            if tag == "srv":
                c, _ = srv.accept()
                drop_bridge()
                bridge = c
                bbuf = b""
                sel.register(bridge, selectors.EVENT_READ, "bridge")
                log("bridge connected")
                to_bridge("H %d %d %.3f" % (dmg.w, dmg.h, SCALE))
                to_bridge("S " + ("Obsidian connected" if cdp.sock else "Waiting for Obsidian"))
                zone_due = now
            elif tag == "x":
                r = dmg.read()
                if r:
                    stats["dmg"] += len(r)
                    pending.extend(r)
                    if flush_at is None:
                        flush_at = time.time() + 0.012
            elif tag == "bridge":
                try:
                    d = bridge.recv(65536)
                except OSError:
                    d = b""
                if not d:
                    drop_bridge()
                    continue
                bbuf += d
                *lines, bbuf = bbuf.split(b"\n")
                for ln in lines:
                    try:
                        handle(ln.decode("utf-8", "replace"))
                    except SystemExit:
                        raise
                    except Exception as e:
                        log("bad line", ln[:80], e)
            elif tag == "cdp":
                cdp.on_readable()
                if not cdp.sock:
                    sel.unregister(key.fileobj)
                    to_bridge("S Obsidian closed")
        now = time.time()
        if flush_at is not None and now >= flush_at:
            for x0, y0, x1, y1 in merge(pending, dmg.w, dmg.h):
                to_bridge("D %d %d %d %d" % (x0, y0, x1 - x0, y1 - y0))
            pending = []
            flush_at = None
            if zone_due < now:
                zone_due = now + 0.3
        if now - last_fit > 0.5:
            last_fit = now
            if dmg.fit_windows():
                log("window resized to the screen")
            if HIDE_BUTTONS and cdp.sock and now - last_style > 2.0:
                last_style = now
                for sid in list(cdp.pages):
                    cdp.send("Runtime.evaluate", {"expression": STYLE_JS}, session=sid)
            if cdp.sock:
                before = cdp.session
                was = x_route
                x_route = (dmg.n_windows > len(cdp.pages) and
                           all(pg["title"] != dmg.top_title for pg in cdp.pages.values()))
                if x_route != was:
                    log("native window in front:" if x_route else "native window closed:", dmg.top_title)
                    to_bridge("Z 0")
                    to_bridge("X 0")
                    zones_sent = None
                    zone_due = now + 0.3
                cdp.pick(dmg.top_title)
                if cdp.session != before:
                    log("input goes to:", cdp.pages.get(cdp.session, {}).get("title"))
                    zone_due = now
        if not cdp.sock and now - cdp.last_try > 1.0:
            if cdp.connect():
                sel.register(cdp.sock, selectors.EVENT_READ, "cdp")
                to_bridge("S Obsidian connected")
                zone_due = now
        # ask Obsidian for its drawing areas: after changes settle, and every 2 s
        if cdp.sock and bridge and not pen_down and (
                (zone_due and now >= zone_due and now - last_zone > 0.25) or now - last_zone > 2.0):
            last_zone = now
            zone_due = 0.0
            if x_route:
                pass
            elif cdp.session == cdp.main_session():
                cdp.send("Runtime.evaluate", {"expression": ZONE_JS, "returnByValue": True}, on_zones)
            elif zones_sent != "none":
                zones_sent = "none"
                to_bridge("Z 0")
                to_bridge("X 0")


if __name__ == "__main__":
    try:
        main()
    except SystemExit:
        pass
    except Exception:
        import traceback
        traceback.print_exc(file=LOG)
        raise
