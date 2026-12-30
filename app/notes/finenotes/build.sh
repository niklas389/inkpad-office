#!/bin/sh
# Bundles FineNotes' model code with engine.ts into finenotes.js.
#   build.sh <FineNotes source folder, after `npm install --ignore-scripts`>
# FineNotes: https://github.com/Joost-8/FineNotes (GPL-3.0-or-later).
set -e
cd "$(dirname "$0")"
FN=$(cd "$1" && pwd)
FN="$FN" NODE_PATH="$FN/node_modules" node - <<'JS'
const path = require("path"), fs = require("fs"), esbuild = require("esbuild");
const fn = process.env.FN, here = process.cwd();
const version = JSON.parse(fs.readFileSync(fn + "/manifest.json", "utf8")).version;

esbuild.build({
  entryPoints: ["engine.ts"], bundle: true, outfile: "finenotes.js", format: "iife", target: "es2020",
  charset: "utf8", legalComments: "none", minifySyntax: true, minifyWhitespace: true, minifyIdentifiers: false,
  logLevel: "error", metafile: true,
  banner: { js: `/* FineNotes ${version} model code (https://github.com/Joost-8/FineNotes, GPL-3.0-or-later) for InkPad Notes. Built by build.sh; do not edit. */\n${fs.readFileSync("polyfills.js", "utf8")}` },
  plugins: [{ name: "finenotes", setup(b) {
    b.onResolve({ filter: /^@fn\// }, (a) => ({ path: path.join(fn, "src", a.path.slice(4)) + ".ts" }));
    b.onResolve({ filter: /\/compress$/ }, () => ({ path: path.join(here, "compress-native.ts") }));
    b.onResolve({ filter: /^\.\/calculator$/ }, (a) => a.importer.includes("i18n") ? undefined : ({ path: path.join(here, "no-calculator.js") }));
    b.onResolve({ filter: /^obsidian$/ }, () => { throw new Error("the bundle must not need Obsidian"); });
  } }],
}).then((r) => { if (process.env.WHY) for (const [f, i] of Object.entries(r.metafile.inputs)) for (const x of i.imports) if (x.path.includes(process.env.WHY)) console.log(f, "->", x.path);
  if (process.env.WHY) for (const [f, i] of Object.entries(r.metafile.outputs["finenotes.js"].inputs).sort((a, b) => b[1].bytesInOutput - a[1].bytesInOutput).slice(0, 25)) console.log(i.bytesInOutput, f);
  console.log("finenotes.js", version, fs.statSync("finenotes.js").size, "bytes"); }, () => process.exit(1));
JS
