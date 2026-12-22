// What QuickJS lacks compared with a browser. Runs first.
var globalThis = this, window = this;
(function (g) {
  if (!g.TextEncoder) {
    g.TextEncoder = function () {};
    g.TextEncoder.prototype.encode = function (s) {
      s = String(s);
      var n = 0, i, c, d;
      for (i = 0; i < s.length; i++) {
        c = s.charCodeAt(i);
        if (c < 0x80) n += 1;
        else if (c < 0x800) n += 2;
        else if (c >= 0xd800 && c < 0xdc00 && (d = s.charCodeAt(i + 1)) >= 0xdc00 && d < 0xe000) { n += 4; i++; }
        else n += 3;
      }
      var out = new Uint8Array(n), k = 0;
      for (i = 0; i < s.length; i++) {
        c = s.charCodeAt(i);
        if (c < 0x80) out[k++] = c;
        else if (c < 0x800) { out[k++] = 0xc0 | (c >> 6); out[k++] = 0x80 | (c & 63); }
        else {
          if (c >= 0xd800 && c < 0xe000) {
            d = s.charCodeAt(i + 1);
            if (c < 0xdc00 && d >= 0xdc00 && d < 0xe000) {
              c = 0x10000 + ((c - 0xd800) << 10) + (d - 0xdc00);
              i++;
              out[k++] = 0xf0 | (c >> 18); out[k++] = 0x80 | ((c >> 12) & 63);
              out[k++] = 0x80 | ((c >> 6) & 63); out[k++] = 0x80 | (c & 63);
              continue;
            }
            c = 0xfffd;
          }
          out[k++] = 0xe0 | (c >> 12); out[k++] = 0x80 | ((c >> 6) & 63); out[k++] = 0x80 | (c & 63);
        }
      }
      return out;
    };
  }
  if (!g.structuredClone) {
    // plain data only (which is all a notebook holds)
    g.structuredClone = function clone(v) {
      if (typeof v !== "object" || v === null) return v;
      if (Array.isArray(v)) return v.map(clone);
      var o = {};
      for (var k of Object.keys(v)) o[k] = clone(v[k]);
      return o;
    };
  }
})(this);
