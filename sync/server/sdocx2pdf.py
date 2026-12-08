#!/usr/bin/env python3
"""Convert a mirrored Samsung Notes storage folder to PDFs named by note title.

Input: a folder that the tablet script (sync/tablet/pull-notes.sh) keeps in
sync. It holds the .sdocx files and, if available, a copy of sdoc.db.

Output: one PDF per note, in sub-folders that follow the Samsung Notes folder
tree. Unchanged notes are skipped; PDFs of deleted notes are removed. Only
files this script created are ever removed (tracked in .sdocx2pdf-state.json).

Needs sdocx-cli (https://github.com/twangodev/sdocx, `cargo install sdocx-cli`).
"""
import argparse
import hashlib
import json
import os
import re
import sqlite3
import subprocess
import sys
import tempfile

STATE_FILE = ".sdocx2pdf-state.json"
TRASHED = 1  # sdoc.isDeleted values other than 0 mean "in recycle bin" or gone


def log(msg):
    print(msg, flush=True)


def safe_name(s, fallback):
    s = (s or "").strip()
    s = re.sub(r"[\x00-\x1f/\\:*?\"<>|]+", "_", s)
    s = re.sub(r"\s+", " ", s).strip(" .")
    return (s or fallback)[:120]


def file_digest(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def find_files(src):
    sdocx, dbs = {}, []
    for root, _dirs, files in os.walk(src):
        for name in files:
            p = os.path.join(root, name)
            if name.endswith(".sdocx"):
                sdocx.setdefault(name, p)
            elif name == "sdoc.db":
                dbs.append(p)
    return sdocx, dbs


def open_db_copy(db_path):
    """Open a private copy so a live -wal/-shm pair is merged and never modified."""
    tmp = tempfile.mkdtemp(prefix="sdoc-db-")
    for suffix in ("", "-wal", "-shm"):
        if os.path.exists(db_path + suffix):
            with open(db_path + suffix, "rb") as a, open(os.path.join(tmp, "sdoc.db" + suffix), "wb") as b:
                b.write(a.read())
    con = sqlite3.connect(os.path.join(tmp, "sdoc.db"))
    con.row_factory = sqlite3.Row
    return con


def columns(con, table):
    try:
        return {r[1] for r in con.execute(f"PRAGMA table_info({table})")}
    except sqlite3.DatabaseError:
        return set()


def folder_paths(con):
    """Map category UUID -> relative folder path, from category_tree or category."""
    names, parents = {}, {}
    if {"UUID", "displayName", "parentUUID"} <= columns(con, "category_tree"):
        for r in con.execute("SELECT UUID, displayName, parentUUID FROM category_tree WHERE isDeleted = 0"):
            names[r["UUID"]] = r["displayName"]
            parents[r["UUID"]] = r["parentUUID"]
    else:
        cols = columns(con, "category")
        name_col = "displayName" if "displayName" in cols else "_display_name" if "_display_name" in cols else None
        if name_col:
            for r in con.execute(f"SELECT UUID, {name_col} AS n FROM category WHERE isDeleted = 0"):
                names[r["UUID"]] = r["n"]

    def path(uuid, depth=0):
        if uuid not in names or depth > 20:
            return ""
        parent = path(parents.get(uuid), depth + 1) if parents.get(uuid) else ""
        own = safe_name(names[uuid], "")
        # Samsung's root and "Uncategorised" entries have internal names; keep them flat
        if not own or uuid in ("1", "2", "old:///"):
            return parent
        return os.path.join(parent, own) if parent else own

    return {u: path(u) for u in names}


def notes_from_db(con, sdocx_by_name):
    cols = columns(con, "sdoc")
    want = [c for c in ("UUID", "title", "filePath", "absolutePath", "isDeleted", "isLock",
                        "categoryUUID", "lastModifiedAt") if c in cols]
    folders = folder_paths(con)
    notes = []
    for r in con.execute(f"SELECT {', '.join(want)} FROM sdoc"):
        r = dict(r)
        candidates = [os.path.basename(r.get(k) or "") for k in ("filePath", "absolutePath")]
        candidates.append(f"{r['UUID']}.sdocx")
        path = next((sdocx_by_name[c] for c in candidates if c in sdocx_by_name), None)
        notes.append({
            "uuid": r["UUID"],
            "title": r.get("title") or "",
            "deleted": bool(r.get("isDeleted")),
            "locked": bool(r.get("isLock")),
            "folder": folders.get(r.get("categoryUUID"), ""),
            "path": path,
        })
    return notes


def notes_from_files(sdocx_by_name):
    return [{"uuid": n[:-6], "title": n[:-6], "deleted": False, "locked": False,
             "folder": "", "path": p} for n, p in sdocx_by_name.items()]


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("src", help="mirrored Samsung Notes folder (from pull-notes.sh)")
    ap.add_argument("out", help="output folder for PDFs (synced to the InkPad)")
    ap.add_argument("--cli", default="sdocx-cli", help="path to sdocx-cli")
    ap.add_argument("--timeout", type=int, default=300, help="seconds per note")
    ap.add_argument("--dry-run", action="store_true")
    a = ap.parse_args()

    os.makedirs(a.out, exist_ok=True)
    state_path = os.path.join(a.out, STATE_FILE)
    state = {}
    if os.path.exists(state_path):
        with open(state_path) as f:
            state = json.load(f)

    sdocx_by_name, dbs = find_files(a.src)
    if dbs:
        notes = notes_from_db(open_db_copy(dbs[0]), sdocx_by_name)
        log(f"{len(notes)} notes in {dbs[0]}, {len(sdocx_by_name)} .sdocx files")
    else:
        notes = notes_from_files(sdocx_by_name)
        log(f"no sdoc.db found; converting {len(notes)} .sdocx files by file name")

    # unique output paths
    used, plan = set(), []
    for n in notes:
        if n["deleted"] or not n["path"]:
            continue
        if n["locked"]:
            log(f"skip locked note {n['uuid']}")
            continue
        base = safe_name(n["title"], n["uuid"][:8])
        rel = os.path.join(n["folder"], base + ".pdf")
        if rel.lower() in used:
            rel = os.path.join(n["folder"], f"{base} ({n['uuid'][:8]}).pdf")
        used.add(rel.lower())
        plan.append((n, rel))

    converted = failed = skipped = 0
    new_state = {}
    for n, rel in plan:
        digest = file_digest(n["path"])
        old = state.get(n["uuid"])
        dst = os.path.join(a.out, rel)
        if old and old["sha256"] == digest and old["pdf"] == rel and os.path.exists(dst):
            new_state[n["uuid"]] = old
            skipped += 1
            continue
        if old and old["pdf"] != rel and not a.dry_run:
            remove_pdf(a.out, old["pdf"])
        log(f"convert {n['path']} -> {rel}")
        if a.dry_run:
            continue
        os.makedirs(os.path.dirname(dst) or a.out, exist_ok=True)
        tmp = dst + ".tmp.pdf"
        try:
            subprocess.run([a.cli, n["path"], "-o", tmp], check=True, timeout=a.timeout,
                           stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
            os.replace(tmp, dst)
            new_state[n["uuid"]] = {"sha256": digest, "pdf": rel}
            converted += 1
        except (subprocess.CalledProcessError, subprocess.TimeoutExpired) as e:
            err = getattr(e, "stderr", b"") or b""
            log(f"FAILED {n['path']}: {err.decode(errors='replace').strip()[:300] or e}")
            if os.path.exists(tmp):
                os.remove(tmp)
            if old:
                new_state[n["uuid"]] = old  # keep the previous PDF
            failed += 1

    removed = 0
    for uuid, old in state.items():
        if uuid not in new_state:
            log(f"remove {old['pdf']} (note deleted)")
            if not a.dry_run:
                remove_pdf(a.out, old["pdf"])
            removed += 1

    if not a.dry_run:
        with open(state_path + ".tmp", "w") as f:
            json.dump(new_state, f, indent=1, ensure_ascii=False)
        os.replace(state_path + ".tmp", state_path)
    log(f"done: {converted} converted, {skipped} unchanged, {removed} removed, {failed} failed")
    return 1 if failed else 0


def remove_pdf(out, rel):
    p = os.path.join(out, rel)
    if os.path.exists(p):
        os.remove(p)
    d = os.path.dirname(p)
    while d and os.path.abspath(d) != os.path.abspath(out):
        try:
            os.rmdir(d)  # only removes empty folders
        except OSError:
            break
        d = os.path.dirname(d)


if __name__ == "__main__":
    sys.exit(main())
