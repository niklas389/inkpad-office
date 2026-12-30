QuickJS-ng v0.15.1 (https://github.com/quickjs-ng/quickjs, commit fd0a0210, MIT licence), unmodified; only the engine's own files.
It runs `finenotes/finenotes.js`. Qt's built-in JavaScript is not used for that: Qt 6.10.3 sorts wrongly
when a comparator destructures its parameters (`.sort(([a], [b]) => a - b)`), which FineNotes does, and its
`JSON.parse` fails on large arrays.
