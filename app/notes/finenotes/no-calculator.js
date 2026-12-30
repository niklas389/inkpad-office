// FineNotes' calculator only plots graphs, which InkPad Notes does not do, so it
// is left out. Calling it is an error, so a graph can never be dropped quietly.
module.exports = new Proxy({}, {
  get: (_, name) => () => { throw new Error("FineNotes calculator is not in InkPad Notes: " + String(name)); },
});
