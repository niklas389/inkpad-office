// The notebook side of FineNotes in InkPad Notes. FineNotes' own model code
// (compiled in from its source, see build.sh) reads and writes the files; this
// file only translates between its document and what the app edits.
//
// Every function takes and returns JSON text. Strokes the app was given carry a
// handle (a number); what the app sends back names handles for strokes it did
// not touch, so those keep every field FineNotes gave them.
import type { Backdrop, InkDocument, Page, PageGeometry, Ruling, Stroke } from "@fn/model/document";
import {
  classifyFolderEntry, notebookIdOf, notebookIdOfText, readDevicePagesNotebook, readMetaFile, readPageFile,
} from "@fn/model/device-pages";
import { DevicePagesWriter, devicePagesNotebookText, randomId } from "@fn/model/device-pages-writer";
import { computeSyncHold, isPageReadOnlyBySync } from "@fn/model/device-pages-hold";
import { DotClock, attachDotClock, mintedId } from "@fn/model/dot-ids";
import { duplicatePageAfter } from "@fn/model/page-commands";
import { buildNewDocument, DEFAULT_NOTEBOOK_CHOICES, newNoteBody } from "@fn/model/new-notebook";
import { parseInkFile } from "@fn/model/serialize";
import { hasLayers, isLocked, layerOf } from "@fn/model/layers";
import { findRegion, regionSubpathName } from "@fn/model/regions";
import { findSpot } from "@fn/model/spot-link";
import { pageFromSubpath } from "@fn/search/notebook-search";
import { foldedAway, noteAt } from "@fn/model/sticky-notes";
import {
  TEMPLATE_SECTIONS, paperColorOf, paperTemplateFor, repeatedPaper, shapePageFor, templateBackdrop, templateName,
} from "@fn/model/templates";
import { RULINGS } from "@fn/canvas/backdrop";
import { type Op, elementOps, greyOf, isDarkPaper, paperOps } from "./paper-ops";

/** Hands a stroke's points to the app directly: as JSON they were most of the time an open took. */
declare const native: { points(handle: number, pts: number[]): void };

interface Session {
  payload: string;
  device: string;
  clock: DotClock;
  doc: InkDocument;
  writer: DevicePagesWriter | null;
  /** Makes the writer from what was read: before the first save, but not while the user waits. */
  makeWriter: (() => DevicePagesWriter) | null;
  /** The last text of each file that read whole (one a sync is writing is read as this). */
  whole: Map<string, string>;
  /** Strokes given to the app, by handle; kept after an erase, for undo. */
  strokes: Map<number, Stroke>;
  handleOf: Map<Stroke, number>;
  nextHandle: number;
  /** The app's page ids to FineNotes' pages; kept after a delete, for undo. */
  pages: Map<string, Page>;
}

const sessions = new Map<number, Session>();
let nextSession = 1;

// ---- what the app gets --------------------------------------------------------

/** Strokes the app does not edit (tape, locked layers, ink on a folded note). */
function isFixed(page: Page, s: Stroke): "hidden" | "shown" | null {
  if (foldedAway(page, s)) return "hidden";
  if (s.tool === "tape") return "shown";
  return hasLayers(page) && isLocked(page, layerOf(page, s)) ? "shown" : null;
}

function strokeOp(s: Stroke): Op {
  const op: Op = ["l", s.tool === "tape" ? 200 : Math.min(170, greyOf(s.color)), s.size, 0];
  for (let i = 0; i + 2 < s.pts.length; i += 3) op.push(s.pts[i], s.pts[i + 1]);
  if (op.length === 6) op.push(op[4], op[5]);
  return op;
}

function handle(session: Session, s: Stroke): number {
  let h = session.handleOf.get(s);
  if (h === undefined) {
    h = session.nextHandle++;
    session.handleOf.set(s, h);
    session.strokes.set(h, s);
  }
  return h;
}

function strokeOut(session: Session, s: Stroke, dark: boolean): unknown {
  const grey = greyOf(s.color), h = handle(session, s);
  native.points(h, s.pts);
  return {
    h,
    t: s.tool === "highlighter" ? "h" : "p",
    // Light inks are darkened so that e-ink shows them.
    g: s.tool === "highlighter" ? Math.min(grey, 130) : Math.min(dark ? 255 - grey : grey, 160),
    w: s.size,
    ...(s.nib !== undefined ? { n: s.nib } : {}),
    ...(s.shape !== undefined ? { c: 1 } : {}),
  };
}

/** Linked ink: `[left, top, right, bottom, target]` of each link. */
function linksOut(page: Page): unknown[] {
  return (page.links ?? []).flatMap((link) => {
    const box = [Infinity, Infinity, -Infinity, -Infinity];
    for (const s of page.strokes) {
      if (!link.strokes.includes(s.id) || foldedAway(page, s)) continue;
      for (let i = 0; i + 2 < s.pts.length; i += 3) {
        box[0] = Math.min(box[0], s.pts[i]); box[1] = Math.min(box[1], s.pts[i + 1]);
        box[2] = Math.max(box[2], s.pts[i]); box[3] = Math.max(box[3], s.pts[i + 1]);
      }
    }
    return box[0] <= box[2] ? [[...box, link.target]] : [];
  });
}

/** {session, subpath: "#page=3"} -> the page a link into this notebook names, from 0, or -1. */
function pageOf(arg: { session: number; subpath: string }): unknown {
  const pages = sessions.get(arg.session)?.doc.pages ?? [];
  let subpath = arg.subpath;
  try { subpath = decodeURIComponent(subpath); } catch { /* not an escape after all */ }
  const page = findSpot(pages, subpath)?.index ?? pageFromSubpath(subpath, pages.length);
  const name = page === null ? regionSubpathName(subpath) : null;
  return { page: page ?? (name !== null ? findRegion(pages, name)?.index : undefined) ?? -1 };
}

function pageOut(session: Session, page: Page, readOnly: boolean): unknown {
  const dark = isDarkPaper(page.backdrop);
  const ops = elementOps(page);
  const ink: unknown[] = [];
  for (const s of page.strokes) {
    const fixed = isFixed(page, s);
    if (fixed === "shown") ops.push(strokeOp(s));
    else if (!fixed) ink.push(strokeOut(session, s, dark));
  }
  session.pages.set(page.id, page);
  return {
    id: page.id, w: page.geometry.width, h: page.geometry.height,
    paper: JSON.stringify(page.backdrop), ops, ink, links: linksOut(page),
    ...(readOnly ? { ro: 1 } : {}), ...(dark ? { dark: 1 } : {}),
  };
}

// ---- reading ------------------------------------------------------------------

function wholeFiles(session: Pick<Session, "whole">, files: Record<string, string>): Map<string, string> {
  const out = new Map<string, string>();
  for (const [name, text] of Object.entries(files)) {
    const kind = classifyFolderEntry(name);
    if (!kind) continue;
    if (kind.kind !== "conflict") {
      const read = kind.kind === "meta" ? readMetaFile(text, kind.device) : readPageFile(text, kind.device);
      if (read === "unreadable" || read === "not-a-file") {
        out.set(name, session.whole.get(name) ?? text);
        continue;
      }
      session.whole.set(name, text);
    }
    out.set(name, text);
  }
  return out;
}

function load(session: Session, files: Record<string, string>): unknown {
  const read = readDevicePagesNotebook(session.payload, wholeFiles(session, files), 1024);
  const doc = read.doc;
  attachDotClock(doc, session.clock);
  const hold = computeSyncHold(read, session.device);
  let why = "";
  if (hold.lockReason === "newer-format") why = "Written by a newer FineNotes version: view only";
  else if (hold.locked) why = "This notebook is still syncing: view only for now";
  else if (doc.readOnly) why = "This notebook is set to read-only in FineNotes";
  else if (doc.endless || doc.pages.some((p) => p.board)) why = "Endless boards are view only here";
  else if (doc.practice) why = "Practice notebooks are view only here";
  session.doc = doc;
  session.writer = null;
  session.makeWriter = why ? null : () => DevicePagesWriter.fromRead(
    session.device, session.clock, doc, read.sources, read.union, !read.syncing && read.conflicts.length === 0);
  session.strokes = new Map();
  session.handleOf = new Map();
  session.pages = new Map();
  const pages = doc.pages.map((p) => pageOut(session, p, why !== "" || isPageReadOnlyBySync(hold, p.id)));
  return {
    ok: 1, why, nextHandle: session.nextHandle, single: doc.single ? 1 : 0, pending: hold.pendingCount, pages,
  };
}

/** {text, files:{name:text}, device} -> the notebook, or {error}. */
function open(arg: { text: string; files: Record<string, string>; device: string }): unknown {
  const { payload } = splitNotebook(arg.text);
  const session: Session = {
    payload, device: arg.device, clock: new DotClock(arg.device), doc: { version: 2, view: { scrollY: 0, width: 1024, scale: 1 }, pages: [] },
    writer: null, makeWriter: null, whole: new Map(), strokes: new Map(), handleOf: new Map(), nextHandle: 1, pages: new Map(),
  };
  if (notebookIdOf(payload) === null) {
    // One file for everything (before FineNotes 3.0, or not saved since): shown, never written.
    const doc = parseInkFile(arg.text, 1024).doc;
    session.doc = doc;
    const s = nextSession++;
    sessions.set(s, session);
    const pages = doc.pages.map((p) => pageOut(session, p, true));
    return {
      ok: 1, session: s, nextHandle: session.nextHandle, single: doc.single ? 1 : 0, pending: 0,
      why: "Older FineNotes format: open it once in FineNotes 3 and write a stroke, then it can be edited here",
      pages,
    };
  }
  const out = load(session, arg.files) as Record<string, unknown>;
  const s = nextSession++;
  sessions.set(s, session);
  return { ...out, session: s };
}

function reload(arg: { session: number; files: Record<string, string> }): unknown {
  const session = sessions.get(arg.session);
  if (!session) throw new Error("not open");
  if (notebookIdOf(session.payload) === null) return { ok: 1, same: 1 };
  return load(session, arg.files);
}

function splitNotebook(text: string): { payload: string } {
  const at = /^%%(?:goodobsidian|inkedmark)[ \t]*\r?\n/m.exec(text);
  if (!at) throw new Error("no FineNotes data in this file");
  const from = at.index + at[0].length;
  const end = text.indexOf("\n%%", from);
  return { payload: text.slice(from, end < 0 ? undefined : end).trim() };
}

// ---- writing ------------------------------------------------------------------

/** A stroke the app changed or made: `k` the handle it gives it from now on, `s` the handle it came from (0: new), `c` cut by an eraser. */
interface InkIn { k: number; s: number; c?: 1; t: "p" | "h"; w: number; n?: number; p: number[] }
interface PageIn { id: string; from?: string; w: number; h: number; paper: string; ink?: (number | InkIn)[] }

const round = (v: number): number => Math.round(v * 100) / 100;

function newInk(session: Session, page: Page, e: InkIn): Stroke {
  const dark = isDarkPaper(page.backdrop);
  const id = mintedId(session.doc) as string;
  const src = e.s ? session.strokes.get(e.s) : undefined;
  let s: Stroke;
  if (src) {
    s = { ...src, id, size: round(e.w), pts: e.p };
    delete s.samples; delete s.join; delete s.onSticky; delete s.t0;
    if (e.c || !src.tilt || src.tilt.length * 3 !== e.p.length) delete s.tilt;
    if (e.c) { delete s.fill; delete s.heads; delete s.noLine; }
    if (s.layer && !page.layers?.some((l) => l.id === s.layer)) delete s.layer;
  } else {
    s = {
      id, color: e.t === "h" ? "#ffd43b" : dark ? "#ffffff" : "#1a1a1a", size: round(e.w),
      tool: e.t === "h" ? "highlighter" : "pen", pts: e.p, ...(e.n !== undefined ? { nib: e.n } : {}),
    };
  }
  // ink that starts on a sticky note belongs to it, as in FineNotes
  const note = noteAt(page, e.p[0], e.p[1]);
  if (note) s.onSticky = note.id;
  return s;
}

/** Make `page.strokes` what the app shows; strokes it was never given stay. */
function putInk(session: Session, page: Page, ink: (number | InkIn)[]): void {
  const here = new Map(page.strokes.map((s) => [s.id, s]));
  const taken = new Set<string>();
  const known = ink.map((e) => {
    // Untouched, or back after an undo: the very stroke FineNotes stored.
    const s = typeof e === "number" ? session.strokes.get(e) : undefined;
    if (typeof e === "number" && !s) throw new Error("unknown stroke");
    if (!s || taken.has(s.id)) return undefined;
    taken.add(s.id);
    return s;
  });
  const list = ink.map((e, i): Stroke => {
    const same = known[i];
    if (same) return same;
    if (typeof e === "number") {
      const s = session.strokes.get(e) as Stroke;
      return { ...s, id: mintedId(session.doc) as string };
    }
    const src = e.s ? session.strokes.get(e.s) : undefined;
    const now = src && !e.c && !taken.has(src.id) ? here.get(src.id) : undefined;
    if (now && now.pts.length === e.p.length) {
      // Moved or resized: still the same stroke. A new object, so an undo finds the old one.
      taken.add(now.id);
      const s: Stroke = { ...now, pts: e.p, size: round(e.w) };
      delete s.samples;
      return s;
    }
    return newInk(session, page, e);
  });
  // As they were, new ones last; the app keeps the same order.
  const fixed = page.strokes.filter((s) => !session.handleOf.has(s));
  page.strokes = [...fixed, ...list];
  list.forEach((s, i) => {
    const e = ink[i], h = typeof e === "number" ? e : e.k;
    session.strokes.set(h, s);
    session.handleOf.set(s, h);
  });
}

/** Everything a first save needs, done ahead of it (right after an open). */
function prepare(arg: { session: number }): unknown {
  const session = sessions.get(arg.session);
  if (session?.makeWriter) {
    session.writer = session.makeWriter();
    session.makeWriter = null;
  }
  return { ok: 1 };
}

/** {session, pages:[every page in order; `ink` only where it changed]} -> {files, ids}. */
function save(arg: { session: number; pages: PageIn[] }): unknown {
  const session = sessions.get(arg.session);
  if (!session) throw new Error("not open");
  prepare(arg);
  if (!session.writer) return { files: [], ids: {}, why: "read-only" };
  const doc = session.doc;
  const changed = new Set<string>();
  const pages: Page[] = [];
  for (const p of arg.pages) {
    let page = session.pages.get(p.id);
    if (!page) {
      const from = p.from ? session.pages.get(p.from) : undefined;
      const at = from ? doc.pages.indexOf(from) : -1;
      if (from && at >= 0) {
        page = duplicatePageAfter(doc, at)?.page as Page;
        // The app sends the copy's ink itself; ink it was never given is copied as it is.
        page.strokes = page.strokes.filter((_, i) => !session.handleOf.has(from.strokes[i]));
        delete page.connectors;
      } else {
        page = {
          id: mintedId(doc) as string, kind: "ink", geometry: { width: p.w, height: p.h },
          backdrop: JSON.parse(p.paper) as Backdrop, strokes: [], images: [], textBoxes: [],
        };
      }
      session.pages.set(p.id, page);
      changed.add(page.id);
    }
    if (JSON.stringify(page.backdrop) !== p.paper) {
      page.backdrop = JSON.parse(p.paper) as Backdrop;
      changed.add(page.id);
    }
    if (p.ink) {
      putInk(session, page, p.ink);
      changed.add(page.id);
    }
    pages.push(page);
  }
  doc.pages = pages;
  const files = session.writer.save(doc, changed);
  return {
    files, ids: Object.fromEntries(arg.pages.map((p) => [p.id, session.pages.get(p.id)?.id])),
    links: Object.fromEntries(arg.pages.filter((p) => p.ink).map((p) => [p.id, linksOut(session.pages.get(p.id) as Page)])),
  };
}

/** {session, names, failed}: which files of the last save are on disk. */
function written(arg: { session: number; names: string[]; failed: boolean }): unknown {
  const w = sessions.get(arg.session)?.writer;
  if (arg.failed) w?.unwritten(new Set(arg.names));
  else w?.commit(new Set(arg.names));
  return { ok: 1 };
}

function close(arg: { session: number }): unknown {
  sessions.delete(arg.session);
  return { ok: 1 };
}

// ---- papers and new notebooks --------------------------------------------------

/** The templates FineNotes offers, with their usual spacing. */
function templates(): unknown {
  return { sections: TEMPLATE_SECTIONS.map((s) => ({
    title: s.title, items: s.templates.map((t) => ({ kind: t.ruling, name: t.name, spacing: RULINGS[t.ruling].spacing })),
  })) };
}

/** {paper, w, h} -> what the app draws for it. */
function paper(arg: { paper: string; w: number; h: number }): unknown {
  const b = JSON.parse(arg.paper) as Backdrop;
  return { ops: paperOps(b, { width: arg.w, height: arg.h }), dark: isDarkPaper(b) ? 1 : 0, name: b.kind === "pdf" ? "PDF" : templateName(b.kind),
    kind: b.kind, factor: b.kind === "pdf" ? 1 : b.spacing / (RULINGS[b.kind].spacing || 1) };
}

/** {paper, kind, spacing: factor} -> the page's backdrop with another template, on the same colour of paper. */
function setPaper(arg: { paper: string; kind: Ruling; spacing: number }): unknown {
  const out = templateBackdrop(arg.kind, paperColorOf(JSON.parse(arg.paper) as Backdrop));
  if (arg.spacing !== 1) out.spacing = Math.round(RULINGS[arg.kind].spacing * arg.spacing);
  return { paper: JSON.stringify(out) };
}

/** {pages:[{paper,w,h}], at} -> the paper and size of a new page after page `at`. */
function nextPaper(arg: { pages: { paper: string; w: number; h: number }[]; at: number }): unknown {
  const pages = arg.pages.map((p) => ({ backdrop: JSON.parse(p.paper) as Backdrop, geometry: { width: p.w, height: p.h } as PageGeometry, images: [] })) as unknown as Page[];
  const g = shapePageFor(pages, arg.at)?.geometry ?? { width: 1024, height: 1448 };
  return { paper: JSON.stringify(repeatedPaper(paperTemplateFor(pages, arg.at), new Set())), w: g.width, h: g.height };
}

/** {title, iso, kind, spacing} -> the text of a new notebook file. */
function create(arg: { title: string; iso: string; kind: Ruling; spacing: number }): unknown {
  const ruling = (Object.keys(RULINGS) as Ruling[]).includes(arg.kind) ? arg.kind : "blank";
  const doc = buildNewDocument({ ...DEFAULT_NOTEBOOK_CHOICES, cover: "none", ruling }, arg.title);
  const b = doc.pages[0].backdrop;
  if (arg.spacing !== 1 && b.kind !== "pdf") b.spacing = Math.round(RULINGS[ruling].spacing * arg.spacing);
  return { text: devicePagesNotebookText(newNoteBody(arg.title, arg.iso), doc) };
}

/** {text} -> the id its page folder is named by, or "" for a one-file notebook. */
function notebookId(arg: { text: string }): unknown {
  return { id: notebookIdOfText(arg.text) ?? "" };
}

const api: Record<string, (arg: never) => unknown> = {
  notebookId, open, reload, prepare, save, written, close, templates, paper, setPaper, nextPaper, create, pageOf, deviceId: () => ({ id: randomId() }),
};

/** The one entry point: `inkpadFineNotes(name, json)`. */
(globalThis as unknown as Record<string, unknown>).inkpadFineNotes = (name: string, json: string): string => {
  try {
    return JSON.stringify(api[name](JSON.parse(json || "{}") as never));
  } catch (error) {
    return JSON.stringify({ error: String((error as Error)?.message ?? error), stack: String((error as Error)?.stack ?? "") });
  }
};
