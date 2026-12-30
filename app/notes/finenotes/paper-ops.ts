// Turns what FineNotes draws on a canvas (paper rulings) and the page elements
// InkPad Notes only shows (pictures, text, tables) into a flat list of drawing
// operations in page pixels, which the app paints in grey (vaultpaper.cpp).
import { LIGHT_PAPER, drawSynthetic } from "@fn/canvas/backdrop";
import type { Backdrop, Page, PageGeometry, TextBoxElement } from "@fn/model/document";
import { pdfFrameOf } from "@fn/model/document";
import { textSegments } from "@fn/model/text-links";

export type Op = (string | number | string[][])[];
/** x, y scale and shift: rulings use no rotation or skew. */
type M = [number, number, number, number, number, number];

export interface Rgba { r: number; g: number; b: number; a: number }

export function parseColor(text: unknown): Rgba {
  const s = String(text).trim().toLowerCase();
  let m = /^#([0-9a-f]{3,8})$/.exec(s);
  if (m) {
    let h = m[1];
    if (h.length <= 4) h = [...h].map((c) => c + c).join("");
    const n = (i: number): number => parseInt(h.slice(i, i + 2), 16);
    return { r: n(0), g: n(2), b: n(4), a: h.length >= 8 ? n(6) / 255 : 1 };
  }
  m = /^rgba?\(([^)]*)\)$/.exec(s);
  if (m) {
    const v = m[1].split(/[\s,/]+/).filter(Boolean).map(Number);
    return { r: v[0] || 0, g: v[1] || 0, b: v[2] || 0, a: v[3] === undefined ? 1 : v[3] };
  }
  if (s === "transparent") return { r: 255, g: 255, b: 255, a: 0 };
  if (s === "white") return { r: 255, g: 255, b: 255, a: 1 };
  return { r: 0, g: 0, b: 0, a: 1 };
}

/** The grey (0 black .. 255 white) a colour has on white paper. */
export function greyOf(color: unknown, alpha = 1): number {
  const c = parseColor(color);
  const l = 0.299 * c.r + 0.587 * c.g + 0.114 * c.b;
  const a = c.a * alpha;
  return Math.round(255 + (l - 255) * a);
}

/** A stand-in for CanvasRenderingContext2D that writes {@link Op}s. */
class Recorder {
  readonly ops: Op[] = [];
  strokeStyle: unknown = "#000";
  fillStyle: unknown = "#000";
  lineWidth = 1;
  globalAlpha = 1;
  font = "16px sans-serif";
  textAlign = "left";
  textBaseline = "alphabetic";
  lineCap = "butt";
  lineJoin = "miter";
  filter = "none";
  shadowBlur = 0;
  shadowColor = "transparent";
  globalCompositeOperation = "source-over";
  private dash = false;
  private m: M = [1, 0, 0, 1, 0, 0];
  private clipRect: number[] | null = null;
  private stack: unknown[] = [];
  private subs: { p: number[]; closed: boolean; dot?: number[] }[] = [];

  save(): void {
    this.stack.push([this.strokeStyle, this.fillStyle, this.lineWidth, this.globalAlpha, this.font,
      this.textAlign, this.textBaseline, this.dash, [...this.m], this.clipRect]);
  }
  restore(): void {
    const s = this.stack.pop() as unknown[] | undefined;
    if (!s) return;
    this.strokeStyle = s[0]; this.fillStyle = s[1]; this.lineWidth = s[2] as number;
    this.globalAlpha = s[3] as number; this.font = s[4] as string; this.textAlign = s[5] as string;
    this.textBaseline = s[6] as string; this.dash = s[7] as boolean; this.m = s[8] as M;
    this.clipRect = s[9] as number[] | null;
  }
  transform(a: number, b: number, c: number, d: number, e: number, f: number): void {
    const [A, B, C, D, E, F] = this.m;
    this.m = [A * a + C * b, B * a + D * b, A * c + C * d, B * c + D * d, A * e + C * f + E, B * e + D * f + F];
  }
  setTransform(a: number, b: number, c: number, d: number, e: number, f: number): void { this.m = [a, b, c, d, e, f]; }
  translate(x: number, y: number): void { this.transform(1, 0, 0, 1, x, y); }
  scale(x: number, y: number): void { this.transform(x, 0, 0, y, 0, 0); }
  rotate(t: number): void { this.transform(Math.cos(t), Math.sin(t), -Math.sin(t), Math.cos(t), 0, 0); }
  setLineDash(d: number[]): void { this.dash = d.length > 0; }
  getLineDash(): number[] { return []; }

  private pt(x: number, y: number): [number, number] {
    const [a, b, c, d, e, f] = this.m;
    return [a * x + c * y + e, b * x + d * y + f];
  }
  private get k(): number { return Math.sqrt(Math.abs(this.m[0] * this.m[3] - this.m[1] * this.m[2])); }
  beginPath(): void { this.subs = []; }
  moveTo(x: number, y: number): void { this.subs.push({ p: this.pt(x, y), closed: false }); }
  lineTo(x: number, y: number): void {
    const s = this.subs[this.subs.length - 1];
    if (!s || s.closed) this.moveTo(x, y);
    else s.p.push(...this.pt(x, y));
  }
  private last(): [number, number] | null {
    const p = this.subs[this.subs.length - 1]?.p;
    if (!p) return null;
    const [a, b, c, d, e, f] = this.m;
    const det = a * d - b * c, X = p[p.length - 2] - e, Y = p[p.length - 1] - f;
    return [(d * X - c * Y) / det, (a * Y - b * X) / det];
  }
  quadraticCurveTo(cx: number, cy: number, x: number, y: number): void { this.bezierCurveTo(cx, cy, cx, cy, x, y, true); }
  bezierCurveTo(ax: number, ay: number, bx: number, by: number, x: number, y: number, quad = false): void {
    const [x0, y0] = this.last() ?? [ax, ay];
    for (let i = 1; i <= 12; i++) {
      const t = i / 12, u = 1 - t;
      if (quad) this.lineTo(u * u * x0 + 2 * u * t * ax + t * t * x, u * u * y0 + 2 * u * t * ay + t * t * y);
      else this.lineTo(u * u * u * x0 + 3 * u * u * t * ax + 3 * u * t * t * bx + t * t * t * x,
        u * u * u * y0 + 3 * u * u * t * ay + 3 * u * t * t * by + t * t * t * y);
    }
  }
  arc(x: number, y: number, r: number, a0: number, a1: number, ccw = false): void {
    if (Math.abs(a1 - a0) >= Math.PI * 2 - 1e-6) {
      this.subs.push({ p: [], closed: true, dot: [...this.pt(x, y), r * this.k] });
      return;
    }
    this.ellipse(x, y, r, r, 0, a0, a1, ccw);
  }
  ellipse(x: number, y: number, rx: number, ry: number, rot: number, a0: number, a1: number, ccw = false): void {
    let sweep = a1 - a0;
    if (ccw && sweep > 0) sweep -= Math.PI * 2;
    if (!ccw && sweep < 0) sweep += Math.PI * 2;
    const n = Math.max(6, Math.ceil(Math.abs(sweep) * 6));
    for (let i = 0; i <= n; i++) {
      const t = a0 + (sweep * i) / n, px = rx * Math.cos(t), py = ry * Math.sin(t);
      const X = x + px * Math.cos(rot) - py * Math.sin(rot), Y = y + px * Math.sin(rot) + py * Math.cos(rot);
      if (i === 0 && this.subs.length === 0) this.moveTo(X, Y);
      else if (i === 0) { const s = this.subs[this.subs.length - 1]; if (s.closed) this.moveTo(X, Y); else this.lineTo(X, Y); }
      else this.lineTo(X, Y);
    }
  }
  arcTo(x1: number, y1: number, x2: number, y2: number): void { this.quadraticCurveTo(x1, y1, x2, y2); }
  rect(x: number, y: number, w: number, h: number): void {
    this.subs.push({ p: [...this.pt(x, y), ...this.pt(x + w, y), ...this.pt(x + w, y + h), ...this.pt(x, y + h)], closed: true });
  }
  roundRect(x: number, y: number, w: number, h: number): void { this.rect(x, y, w, h); }
  closePath(): void { const s = this.subs[this.subs.length - 1]; if (s) s.closed = true; }
  clip(): void {
    const p = this.subs[0]?.p;
    if (p && p.length >= 6) this.clipRect = [p[0], p[1], p[4], p[5]];
  }
  private grey(style: unknown): number {
    return typeof style === "object" && style !== null
      ? (style as { grey?: number }).grey ?? 230
      : greyOf(style, this.globalAlpha);
  }
  private push(op: Op, x: number, y: number): void {
    const c = this.clipRect;
    // clips are whole rectangles (margins): what starts far outside is left out
    if (c && (x < c[0] - 1 || x > c[2] + 1 || y < c[1] - 1 || y > c[3] + 1)) return;
    this.ops.push(op);
  }
  stroke(): void {
    const g = this.grey(this.strokeStyle), w = this.lineWidth * this.k;
    if (g >= 254) return;
    for (const s of this.subs) {
      if (s.dot) { this.push(["o", g, w, ...s.dot], s.dot[0], s.dot[1]); continue; }
      if (s.p.length < 4) continue;
      const pts = s.closed ? [...s.p, s.p[0], s.p[1]] : [...s.p];
      const c = this.clipRect;
      if (c && pts.length === 4) {
        pts[0] = Math.min(c[2], Math.max(c[0], pts[0])); pts[2] = Math.min(c[2], Math.max(c[0], pts[2]));
        pts[1] = Math.min(c[3], Math.max(c[1], pts[1])); pts[3] = Math.min(c[3], Math.max(c[1], pts[3]));
      }
      this.push(["l", g, w, this.dash ? 1 : 0, ...pts], pts[0], pts[1]);
    }
  }
  fill(): void {
    const g = this.grey(this.fillStyle);
    for (const s of this.subs) {
      if (s.dot) this.push(["c", g, ...s.dot], s.dot[0], s.dot[1]);
      else if (s.p.length >= 6) this.push(["f", g, ...s.p], s.p[0], s.p[1]);
    }
  }
  fillRect(x: number, y: number, w: number, h: number): void { const s = this.subs; this.subs = []; this.rect(x, y, w, h); this.fill(); this.subs = s; }
  strokeRect(x: number, y: number, w: number, h: number): void { const s = this.subs; this.subs = []; this.rect(x, y, w, h); this.stroke(); this.subs = s; }
  clearRect(): void {}
  drawImage(): void {}
  private get px(): number { return Number(/([\d.]+)px/.exec(this.font)?.[1] ?? 16); }
  measureText(t: string): { width: number; actualBoundingBoxAscent: number; actualBoundingBoxDescent: number } {
    return { width: t.length * this.px * 0.52, actualBoundingBoxAscent: this.px * 0.75, actualBoundingBoxDescent: this.px * 0.2 };
  }
  fillText(t: string, x: number, y: number): void {
    const px = this.px;
    const dy = this.textBaseline === "middle" ? px * 0.35 : this.textBaseline === "top" ? px * 0.8 : 0;
    const p = this.pt(x, y + dy);
    const bold = /\b(bold|[6-9]00)\b/.test(this.font) ? 1 : 0;
    const align = this.textAlign === "center" ? 1 : this.textAlign === "right" || this.textAlign === "end" ? 2 : 0;
    this.push(["t", this.grey(this.fillStyle), p[0], p[1], px * this.k, bold, align, t], p[0], p[1]);
  }
  strokeText(): void {}
  createLinearGradient(): unknown { return gradient(); }
  createRadialGradient(): unknown { return gradient(); }
  createPattern(): unknown { return gradient(); }
}

/** A gradient, as the mean grey of its stops. */
function gradient(): unknown {
  const stops: number[] = [];
  return {
    addColorStop(_: number, c: string) { stops.push(greyOf(c)); },
    setTransform() {},
    get grey() { return stops.length ? Math.round(stops.reduce((a, b) => a + b, 0) / stops.length) : 230; },
  };
}

const r2 = (v: number): number => Math.round(v * 100) / 100;
function round(ops: Op[]): Op[] {
  return ops.map((op) => op.map((v) => (typeof v === "number" ? r2(v) : v)));
}

/** Whether a page's own paper is dark, so its ink is stored in light colours. */
export function isDarkPaper(b: Backdrop): boolean {
  return b.kind !== "pdf" && !String(b.kind).startsWith("cover-") && b.paperColor !== undefined &&
    b.paperColor !== "transparent" && greyOf(b.paperColor) < 110;
}

/** The paper under a page's ink. */
export function paperOps(b: Backdrop, g: PageGeometry): Op[] {
  if (b.kind === "pdf") {
    const f = pdfFrameOf(b, g);
    return [["p", b.path, b.page, f.x, f.y, f.width, f.height, b.turn ?? 0]];
  }
  const rec = new Recorder();
  // a light tint would only print as grey mist on e-ink: paper is white unless it is a cover or dark
  const cover = String(b.kind).startsWith("cover-");
  const plain = cover || isDarkPaper(b) ? b : { ...b, paperColor: undefined, texture: undefined };
  drawSynthetic(rec as unknown as CanvasRenderingContext2D, plain, g, LIGHT_PAPER);
  return round(rec.ops);
}

/** A box's text and, when it has links, its runs `[shown, target?]`; Markdown gets its wikilinks as `[shown](fn:target)`. */
function boxText(b: Partial<TextBoxElement> & { text: string }): [string] | [string, string[][]] {
  const caps = (s: string): string => (b.caps ? s.toUpperCase() : s);
  const runs = textSegments(b.text);
  if (!runs.some((r) => r.target !== undefined)) return [caps(b.text)];
  if (!b.markdown) return ["", runs.map((r) => (r.target === undefined ? [caps(r.text)] : [caps(r.text), r.target]))];
  return [b.text.replace(/\[\[([^[\]\n]+?)\]\]/g, (_, w: string) => {
    const bar = w.indexOf("|"), target = (bar < 0 ? w : w.slice(0, bar)).trim();
    const to = encodeURIComponent(target).replace(/[()]/g, (c) => (c === "(" ? "%28" : "%29"));
    return `[${(bar < 0 ? w : w.slice(bar + 1)).trim()}](fn:${to})`;
  })];
}

function textOp(b: Pick<TextBoxElement, "x" | "y" | "w" | "text" | "color" | "fontSize"> & Partial<TextBoxElement>): Op {
  return ["b", greyOf(b.color), b.x, b.y, b.w, b.h ?? 0, b.fontSize, b.bold ? 1 : 0, b.italic ? 1 : 0,
    b.align === "center" ? 1 : b.align === "right" ? 2 : 0, b.lineHeight ?? 1.3, b.padding ?? 0, b.rotation ?? 0,
    b.fill ? greyOf(b.fill) : -1, b.border ? greyOf(b.border.color) : -1, b.border?.width ?? 0,
    b.markdown ? 1 : 0, ...boxText(b)];
}

/** Everything on a page besides its paper and its ink: shown, never edited here. */
export function elementOps(page: Page): Op[] {
  const ops: Op[] = [];
  const pic = (front: boolean): void => {
    for (const i of page.images) {
      if ((i.front === true) !== front) continue;
      if (i.sticky) {
        const w = i.sticky.folded ? Math.min(i.w, 48) : i.w, h = i.sticky.folded ? Math.min(i.h, 48) : i.h;
        ops.push(["f", Math.max(225, greyOf(i.sticky.color)), i.x, i.y, i.x + w, i.y, i.x + w, i.y + h, i.x, i.y + h]);
        ops.push(["l", 120, 1.5, 0, i.x, i.y, i.x + w, i.y, i.x + w, i.y + h, i.x, i.y + h, i.x, i.y]);
        continue;
      }
      ops.push(["i", i.path, i.x, i.y, i.w, i.h, i.rotation ?? 0, i.flipX ? 1 : 0, i.flipY ? 1 : 0,
        i.crop?.x ?? 0, i.crop?.y ?? 0, i.crop?.w ?? 1, i.crop?.h ?? 1, i.opacity ?? 1]);
    }
  };
  pic(false);
  for (const t of page.tables ?? []) {
    const W = t.cols.reduce((a, b) => a + b, 0), H = t.rows.reduce((a, b) => a + b, 0);
    let y = t.y;
    for (let r = 0; r <= t.rows.length; r++) {
      ops.push(["l", greyOf(t.color), t.size, 0, t.x, y, t.x + W, y]);
      let x = t.x;
      if (r < t.rows.length) {
        t.cols.forEach((w, c) => {
          const text = t.cells[r]?.[c];
          if (text) ops.push(textOp({ x, y, w, h: t.rows[r], text, color: t.textColor, fontSize: t.fontSize, bold: t.header && r === 0, padding: 6 }));
          x += w;
        });
      }
      y += t.rows[r] ?? 0;
    }
    let x = t.x;
    for (let c = 0; c <= t.cols.length; c++) {
      ops.push(["l", greyOf(t.color), t.size, 0, x, t.y, x, t.y + H]);
      x += t.cols[c] ?? 0;
    }
  }
  for (const g of page.graphs ?? []) ops.push(["h", g.x, g.y, g.w, g.h, `Graph: ${g.spec.expressions.join(", ")}`]);
  for (const e of page.equations ?? []) ops.push(["h", e.x, e.y, e.w, e.h, e.tex]);
  for (const b of page.textBoxes) if (b.text) ops.push(textOp(b));
  pic(true);
  return round(ops);
}
