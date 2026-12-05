# Samsung Notes to InkPad (Phase 1, read-only)

```
Tablet (rooted)                     Server                               InkPad
Samsung Notes storage --rsync-->   mirror/  --sdocx2pdf.py-->  pdf/  --(Syncthing/WebDAV/USB)--> reader
  pull-notes.sh (Termux + su)                                    by folder and title
```

## Tablet

1. Install Termux, then `pkg install rsync openssh` and set up an SSH key for the server.
2. Copy `tablet/pull-notes.sh` to the Termux home and run:
   ```sh
   NOTES_SERVER=user@server NOTES_REMOTE=samsung-notes/mirror sh pull-notes.sh
   ```
   Termux asks for root on first run. Nothing in the Samsung Notes folder is changed.
3. Schedule it, e.g. `termux-job-scheduler --script ~/pull-notes.sh --period-ms 900000` (put the variables at the top of the script).

The script finds every `.sdocx` under `/data/data/com.samsung.android.app.notes` and copies `databases/sdoc.db` (with `-wal`/`-shm`) for titles, folders and deletions. The storage layout comes from the APK and is not yet confirmed on your tablet; run `su -c 'find /data/data/com.samsung.android.app.notes -name "*.sdocx" | head'` once to confirm.

## Server

```sh
cargo install sdocx-cli          # converter, https://github.com/twangodev/sdocx (GPL-3.0)
python3 server/sdocx2pdf.py ~/samsung-notes/mirror ~/samsung-notes/pdf
```

- One PDF per note, named by note title, in folders that follow Samsung Notes' folder tree. Duplicate titles get a short ID suffix.
- Unchanged notes are skipped (SHA-256). PDFs of deleted or trashed notes are removed. Locked notes are skipped.
- Only PDFs the script created are ever removed (state in `pdf/.sdocx2pdf-state.json`).
- Without `sdoc.db` it falls back to file names.
- Cron example: `*/15 * * * * python3 /path/sdocx2pdf.py ~/samsung-notes/mirror ~/samsung-notes/pdf >> ~/samsung-notes/log 2>&1`

## To the InkPad

Not decided yet. Options: Syncthing, a WebDAV share from the server, or USB copies into a `Notes` folder.
