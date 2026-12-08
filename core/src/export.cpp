#include "inkcore/export.h"

#include <cmath>
#include <cstdio>
#include <vector>

namespace inkcore {

static std::string fmt(float v) {
    char b[32];
    snprintf(b, sizeof b, "%.2f", v);
    std::string s = b;
    while (!s.empty() && s.back() == '0') s.pop_back();
    if (!s.empty() && s.back() == '.') s.pop_back();
    return s == "-0" ? "0" : s;
}

static bool constant_width(const InkGeometry &g) {
    for (const InkSegment &s : g.segments)
        if (std::fabs(s.ra - g.segments[0].ra) > 0.05f || std::fabs(s.rb - g.segments[0].ra) > 0.05f ||
            s.gray != g.segments[0].gray)
            return false;
    return true;
}

// ---------- PDF ----------

static void pdf_stroke(std::string &c, const InkGeometry &g) {
    if (g.segments.empty()) return;
    if (g.alpha < 1) c += "q /GSH gs\n";
    if (constant_width(g)) {
        const InkSegment &s0 = g.segments[0];
        c += fmt(s0.gray / 255.0f) + " G " + fmt(s0.ra * 2) + " w\n";
        c += fmt(s0.ax) + " " + fmt(s0.ay) + " m\n";
        for (const InkSegment &s : g.segments) c += fmt(s.bx) + " " + fmt(s.by) + " l\n";
        if (g.segments.size() == 1 && s0.ax == s0.bx && s0.ay == s0.by) c += fmt(s0.bx + 0.01f) + " " + fmt(s0.by) + " l\n";
        c += "S\n";
    } else {
        for (const InkSegment &s : g.segments) {
            c += fmt(s.gray / 255.0f) + " G " + fmt(s.ra + s.rb) + " w " + fmt(s.ax) + " " + fmt(s.ay) + " m " +
                 fmt(s.bx + (s.ax == s.bx && s.ay == s.by ? 0.01f : 0)) + " " + fmt(s.by) + " l S\n";
        }
    }
    if (g.alpha < 1) c += "Q\n";
}

static std::string pdf_page_content(const Page &p, bool with_template) {
    std::string c;
    float k = 72.0f / kPageDpi;
    // page units, origin top-left, y down
    c += fmt(k) + " 0 0 " + fmt(-k) + " 0 " + fmt(p.height * k) + " cm 1 J 1 j\n";
    if (with_template) {
        std::vector<TemplateLine> lines;
        std::vector<TemplateDot> dots;
        template_geometry(p, lines, dots);
        for (const TemplateLine &l : lines)
            c += fmt(l.gray / 255.0f) + " G " + fmt(l.width) + " w " + fmt(l.x0) + " " + fmt(l.y0) + " m " +
                 fmt(l.x1) + " " + fmt(l.y1) + " l S\n";
        for (const TemplateDot &d : dots)
            c += fmt(d.gray / 255.0f) + " G " + fmt(d.r * 2) + " w " + fmt(d.x) + " " + fmt(d.y) + " m " +
                 fmt(d.x + 0.01f) + " " + fmt(d.y) + " l S\n";
    }
    for (const Layer &l : p.layers) {
        if (!l.visible) continue;
        for (int pass = 0; pass < 2; pass++)
            for (const StrokePtr &s : l.strokes)
                if ((s->tool == Tool::Highlighter) == (pass == 0)) pdf_stroke(c, stroke_geometry(*s));
    }
    return c;
}

static std::string pdf_text(const std::string &s) {
    // PDF text string as UTF-16BE hex, so any title survives
    std::string out = "<FEFF";
    size_t i = 0;
    auto hex = [&](unsigned v) { char b[8]; snprintf(b, sizeof b, "%04X", v); out += b; };
    while (i < s.size()) {
        unsigned char c = (unsigned char)s[i];
        unsigned cp;
        int n;
        if (c < 0x80) { cp = c; n = 1; }
        else if ((c >> 5) == 6) { cp = c & 0x1f; n = 2; }
        else if ((c >> 4) == 14) { cp = c & 0x0f; n = 3; }
        else { cp = c & 0x07; n = 4; }
        for (int k = 1; k < n && i + k < s.size(); k++) cp = (cp << 6) | ((unsigned char)s[i + k] & 0x3f);
        i += n;
        if (cp >= 0x10000) { cp -= 0x10000; hex(0xD800 + (cp >> 10)); hex(0xDC00 + (cp & 0x3ff)); }
        else hex(cp);
    }
    return out + ">";
}

std::string export_pdf(const Notebook &nb, bool with_template) {
    std::vector<std::string> objs;  // object bodies, numbered from 1
    auto add = [&](std::string body) { objs.push_back(std::move(body)); return (int)objs.size(); };
    int catalog = add("");
    int pages = add("");
    int gs = add("<< /Type /ExtGState /CA 0.45 /ca 0.45 /BM /Multiply >>");
    int info = add("<< /Title " + pdf_text(nb.title) + " /Producer (inkpad-office inkcore) >>");
    std::string kids;
    for (const Page &p : nb.pages) {
        std::string content = pdf_page_content(p, with_template);
        int cs = add("<< /Length " + std::to_string(content.size()) + " >>\nstream\n" + content + "endstream");
        float k = 72.0f / kPageDpi;
        int pg = add("<< /Type /Page /Parent " + std::to_string(pages) + " 0 R /MediaBox [0 0 " + fmt(p.width * k) +
                     " " + fmt(p.height * k) + "] /Contents " + std::to_string(cs) +
                     " 0 R /Resources << /ExtGState << /GSH " + std::to_string(gs) + " 0 R >> >> >>");
        kids += std::to_string(pg) + " 0 R ";
    }
    objs[catalog - 1] = "<< /Type /Catalog /Pages " + std::to_string(pages) + " 0 R >>";
    objs[pages - 1] = "<< /Type /Pages /Kids [" + kids + "] /Count " + std::to_string(nb.pages.size()) + " >>";

    std::string out = "%PDF-1.4\n%\xE2\xE3\xCF\xD3\n";
    std::vector<size_t> offsets;
    for (size_t i = 0; i < objs.size(); i++) {
        offsets.push_back(out.size());
        out += std::to_string(i + 1) + " 0 obj\n" + objs[i] + "\nendobj\n";
    }
    size_t xref = out.size();
    out += "xref\n0 " + std::to_string(objs.size() + 1) + "\n0000000000 65535 f \n";
    for (size_t off : offsets) {
        char b[24];
        snprintf(b, sizeof b, "%010zu 00000 n \n", off);
        out += b;
    }
    out += "trailer\n<< /Size " + std::to_string(objs.size() + 1) + " /Root " + std::to_string(catalog) +
           " 0 R /Info " + std::to_string(info) + " 0 R >>\nstartxref\n" + std::to_string(xref) + "\n%%EOF\n";
    return out;
}

// ---------- SVG ----------

static std::string svg_gray(uint8_t g) {
    char b[8];
    snprintf(b, sizeof b, "#%02x%02x%02x", g, g, g);
    return b;
}

std::string export_svg(const Page &p, bool with_template) {
    std::string o = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"" +
                    fmt(p.width / kPageDpi * 25.4f) + "mm\" height=\"" + fmt(p.height / kPageDpi * 25.4f) +
                    "mm\" viewBox=\"0 0 " + fmt(p.width) + " " + fmt(p.height) + "\">\n";
    o += "<rect width=\"100%\" height=\"100%\" fill=\"#ffffff\"/>\n";
    if (with_template) {
        std::vector<TemplateLine> lines;
        std::vector<TemplateDot> dots;
        template_geometry(p, lines, dots);
        o += "<g id=\"template\">\n";
        for (const TemplateLine &l : lines)
            o += "<line x1=\"" + fmt(l.x0) + "\" y1=\"" + fmt(l.y0) + "\" x2=\"" + fmt(l.x1) + "\" y2=\"" + fmt(l.y1) +
                 "\" stroke=\"" + svg_gray(l.gray) + "\" stroke-width=\"" + fmt(l.width) + "\"/>\n";
        for (const TemplateDot &d : dots)
            o += "<circle cx=\"" + fmt(d.x) + "\" cy=\"" + fmt(d.y) + "\" r=\"" + fmt(d.r) + "\" fill=\"" +
                 svg_gray(d.gray) + "\"/>\n";
        o += "</g>\n";
    }
    for (const Layer &l : p.layers) {
        if (!l.visible) continue;
        o += "<g id=\"layer-" + l.id + "\" fill=\"none\" stroke-linecap=\"round\" stroke-linejoin=\"round\">\n";
        for (int pass = 0; pass < 2; pass++) {
            for (const StrokePtr &s : l.strokes) {
                if ((s->tool == Tool::Highlighter) != (pass == 0)) continue;
                InkGeometry g = stroke_geometry(*s);
                if (g.segments.empty()) continue;
                std::string extra = g.alpha < 1 ? " stroke-opacity=\"" + fmt(g.alpha) + "\" style=\"mix-blend-mode:multiply\"" : "";
                if (constant_width(g)) {
                    const InkSegment &s0 = g.segments[0];
                    o += "<path d=\"M" + fmt(s0.ax) + " " + fmt(s0.ay);
                    for (const InkSegment &sg : g.segments) o += " L" + fmt(sg.bx + (sg.ax == sg.bx && sg.ay == sg.by ? 0.01f : 0)) + " " + fmt(sg.by);
                    o += "\" stroke=\"" + svg_gray(s0.gray) + "\" stroke-width=\"" + fmt(s0.ra * 2) + "\"" + extra + "/>\n";
                } else {
                    o += "<g" + extra + ">";
                    for (const InkSegment &sg : g.segments)
                        o += "<path d=\"M" + fmt(sg.ax) + " " + fmt(sg.ay) + " L" + fmt(sg.bx + (sg.ax == sg.bx && sg.ay == sg.by ? 0.01f : 0)) + " " +
                             fmt(sg.by) + "\" stroke=\"" + svg_gray(sg.gray) + "\" stroke-width=\"" + fmt(sg.ra + sg.rb) + "\"/>";
                    o += "</g>\n";
                }
            }
        }
        o += "</g>\n";
    }
    o += "</svg>\n";
    return o;
}

// ---------- PNG ----------

static uint32_t crc32(const uint8_t *d, size_t n, uint32_t c = 0) {
    static uint32_t table[256];
    static bool init = false;
    if (!init) {
        for (uint32_t i = 0; i < 256; i++) {
            uint32_t v = i;
            for (int k = 0; k < 8; k++) v = v & 1 ? 0xEDB88320u ^ (v >> 1) : v >> 1;
            table[i] = v;
        }
        init = true;
    }
    c ^= 0xffffffffu;
    for (size_t i = 0; i < n; i++) c = table[(c ^ d[i]) & 0xff] ^ (c >> 8);
    return c ^ 0xffffffffu;
}

static void be32(std::string &o, uint32_t v) {
    o += (char)(v >> 24); o += (char)(v >> 16); o += (char)(v >> 8); o += (char)v;
}

static void chunk(std::string &o, const char *type, const std::string &data) {
    be32(o, (uint32_t)data.size());
    std::string td = std::string(type, 4) + data;
    o += td;
    be32(o, crc32((const uint8_t *)td.data(), td.size()));
}

std::string encode_png(const GrayImage &img) {
    // raw scanlines with filter byte 0
    std::string raw;
    raw.reserve((size_t)(img.width + 1) * img.height);
    for (int y = 0; y < img.height; y++) {
        raw += '\0';
        raw.append((const char *)&img.px[(size_t)y * img.width], (size_t)img.width);
    }
    // zlib stream with stored (uncompressed) deflate blocks
    std::string z = "\x78\x01";
    size_t pos = 0;
    do {
        size_t n = std::min<size_t>(65535, raw.size() - pos);
        bool last = pos + n == raw.size();
        z += (char)(last ? 1 : 0);
        z += (char)(n & 0xff); z += (char)(n >> 8);
        z += (char)(~n & 0xff); z += (char)((~n >> 8) & 0xff);
        z.append(raw, pos, n);
        pos += n;
    } while (pos < raw.size());
    uint32_t a = 1, b = 0;
    for (unsigned char c : raw) { a = (a + c) % 65521; b = (b + a) % 65521; }
    be32(z, (b << 16) | a);

    std::string o = "\x89PNG\r\n\x1a\n";
    std::string ihdr;
    be32(ihdr, (uint32_t)img.width);
    be32(ihdr, (uint32_t)img.height);
    ihdr += '\x08'; ihdr += '\x00'; ihdr += '\x00'; ihdr += '\x00'; ihdr += '\x00';  // 8-bit grey
    chunk(o, "IHDR", ihdr);
    chunk(o, "IDAT", z);
    chunk(o, "IEND", "");
    return o;
}

}  // namespace inkcore
