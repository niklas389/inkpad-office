#include "inkcore/render.h"

#include <algorithm>
#include <cmath>

namespace inkcore {

static float clampf(float v, float a, float b) { return v < a ? a : v > b ? b : v; }

InkGeometry stroke_geometry(const Stroke &s) {
    InkGeometry g;
    const float hw = s.width * 0.5f;
    const uint8_t ink = s.gray;
    auto radius = [&](const Sample &m, float dir_x, float dir_y) {
        float p = clampf(m.pressure, 0, 1);
        if (s.wide_pressure && (s.tool == Tool::Ballpoint || s.tool == Tool::Calligraphy)) {
            // as FineNotes draws it (its src/ink/freehand.ts: radiusAt, nibFactor)
            float r = hw * (0.4f + 1.2f * p);
            float len = std::hypot(dir_x, dir_y);
            if (s.tool == Tool::Ballpoint || len <= 0) return r;
            float a = s.nib_deg * 0.017453293f;
            return r * (0.18f + 0.82f * std::fabs(dir_y * std::cos(a) - dir_x * std::sin(a)) / len);
        }
        switch (s.tool) {
        case Tool::Ballpoint: return hw * (0.75f + 0.25f * p);
        case Tool::Fineliner:
        case Tool::Marker:
        case Tool::Highlighter: return hw;
        case Tool::Pencil: return hw * (0.5f + 0.5f * p);
        case Tool::Calligraphy: {
            // 45 degree nib: thin when moving along the nib, wide across it
            float len = std::hypot(dir_x, dir_y);
            float across = len > 0 ? std::fabs((dir_x - dir_y) * 0.70710678f / len) : 1;
            return hw * (0.15f + 0.85f * across) * (0.6f + 0.4f * p);
        }
        }
        return hw;
    };
    auto shade = [&](const Sample &m) -> uint8_t {
        if (s.tool != Tool::Pencil) return ink;
        float p = clampf(m.pressure, 0, 1);
        return (uint8_t)(255 - (255 - ink) * (0.35f + 0.65f * p));
    };
    if (s.tool == Tool::Highlighter) {
        g.alpha = 0.45f;
        g.underlay = true;
    }
    const auto &m = s.samples;
    if (m.empty()) return g;
    if (m.size() == 1) {
        float r = radius(m[0], 1, 1);
        g.segments.push_back({m[0].x, m[0].y, r, m[0].x, m[0].y, r, shade(m[0])});
        return g;
    }
    float prev_r = -1;
    for (size_t i = 1; i < m.size(); i++) {
        const Sample &a = m[i - 1], &b = m[i];
        float dx = b.x - a.x, dy = b.y - a.y;
        float ra = prev_r >= 0 ? prev_r : radius(a, dx, dy);
        float rb = radius(b, dx, dy);
        prev_r = rb;
        g.segments.push_back({a.x, a.y, ra, b.x, b.y, rb, shade(b)});
    }
    return g;
}

// Minimal stroke font for template labels: glyph polylines on a 4x6 grid
// (y down), -1,-1 separates polylines.
static void template_text(std::vector<TemplateLine> &lines, float x, float y, float u, const char *text) {
    struct Glyph { char c; float w; std::vector<float> pts; };
    static const Glyph glyphs[] = {
        {'M', 4, {0,6, 0,0, 2,3, 4,0, 4,6}},
        {'T', 4, {0,0, 4,0, -1,-1, 2,0, 2,6}},
        {'W', 4, {0,0, 1,6, 2,2, 3,6, 4,0}},
        {'F', 3.5f, {3.5f,0, 0,0, 0,6, -1,-1, 0,3, 3,3}},
        {'S', 4, {4,0.5f, 3,0, 1,0, 0,1, 0,2, 1,3, 3,3, 4,4, 4,5, 3,6, 1,6, 0,5.5f}},
        {'N', 4, {0,6, 0,0, 4,6, 4,0}},
        {'o', 3, {1,2, 2,2, 3,3, 3,5, 2,6, 1,6, 0,5, 0,3, 1,2}},
        {'u', 3, {0,2, 0,5, 1,6, 2,6, 3,5, -1,-1, 3,2, 3,6}},
        {'e', 3, {0,4, 3,4, 3,3, 2,2, 1,2, 0,3, 0,5, 1,6, 3,6}},
        {'h', 3, {0,0, 0,6, -1,-1, 0,3, 1,2, 2,2, 3,3, 3,6}},
        {'r', 3, {0,2, 0,6, -1,-1, 0,3, 1,2, 3,2}},
        {'a', 3, {0,2, 2,2, 3,3, 3,6, -1,-1, 3,4, 1,4, 0,5, 1,6, 3,6}},
        {'t', 3, {1,0, 1,5, 2,6, 3,6, -1,-1, 0,2, 3,2}},
        {'s', 3, {3,2, 1,2, 0,3, 1,4, 2,4, 3,5, 2,6, 0,6}},
    };
    for (const char *c = text; *c; c++) {
        const Glyph *gl = nullptr;
        for (const Glyph &g : glyphs) if (g.c == *c) gl = &g;
        if (!gl) { x += 3 * u; continue; }
        for (size_t i = 0; i + 3 < gl->pts.size(); i += 2) {
            if (gl->pts[i] < 0 || gl->pts[i + 2] < 0) continue;
            lines.push_back({x + gl->pts[i] * u, y + gl->pts[i + 1] * u, x + gl->pts[i + 2] * u, y + gl->pts[i + 3] * u, u * 0.35f, 90});
        }
        x += (gl->w + 1.5f) * u;
    }
}

void template_geometry(const Page &p, std::vector<TemplateLine> &lines, std::vector<TemplateDot> &dots) {
    const float sp = p.tmpl_spacing > 4 ? p.tmpl_spacing : 60;
    const uint8_t g = 190;
    const float top = sp * 2;
    switch (p.tmpl) {
    case Template::Blank: break;
    case Template::Lined:
        for (float y = top; y < p.height - sp * 0.5f; y += sp) lines.push_back({0, y, p.width, y, 1.5f, g});
        lines.push_back({sp * 1.5f, 0, sp * 1.5f, p.height, 1.5f, g});  // margin
        break;
    case Template::Grid:
        for (float y = sp; y < p.height; y += sp) lines.push_back({0, y, p.width, y, 1, g});
        for (float x = sp; x < p.width; x += sp) lines.push_back({x, 0, x, p.height, 1, g});
        break;
    case Template::Dots:
        for (float y = sp; y < p.height; y += sp)
            for (float x = sp; x < p.width; x += sp) dots.push_back({x, y, 2.0f, 150});
        break;
    case Template::Cornell: {
        float cue = p.width * 0.28f, summary = p.height * 0.80f;
        for (float y = top; y < summary - sp * 0.5f; y += sp) lines.push_back({0, y, p.width, y, 1.5f, g});
        lines.push_back({cue, top - sp, cue, summary, 2, 150});
        lines.push_back({0, summary, p.width, summary, 2, 150});
        lines.push_back({0, top - sp, p.width, top - sp, 2, 150});
        break;
    }
    case Template::Margins: {
        // lined, with a margin column on the left and on the right
        const float m = sp * 2;
        for (float y = top; y < p.height - sp * 0.5f; y += sp) lines.push_back({0, y, p.width, y, 1.5f, g});
        lines.push_back({m, 0, m, p.height, 1.5f, 150});
        lines.push_back({p.width - m, 0, p.width - m, p.height, 1.5f, 150});
        break;
    }
    case Template::Weekly: {
        // header strip for the date, then 2 columns x 4 rows: Mo..Su + Notes,
        // each box with a small label and faint writing lines
        static const char *names[8] = {"Mo", "Tu", "We", "Th", "Fr", "Sa", "Su", "Notes"};
        const float m = sp * 0.5f, head = sp * 1.5f;
        const float bw = (p.width - 2 * m) / 2, bh = (p.height - head - m) / 4;
        lines.push_back({m, head, p.width - m, head, 2, 120});
        for (int i = 0; i < 8; i++) {
            float x0 = m + (i < 4 ? 0 : bw), y0 = head + (i % 4) * bh;
            if (i >= 4) y0 = head + (i - 4) * bh;
            float x1 = x0 + bw, y1 = y0 + bh;
            lines.push_back({x0, y1, x1, y1, 2, 120});
            if (i < 4) lines.push_back({x1, y0, x1, y1, 2, 120});
            for (float y = y0 + sp * 1.5f; y < y1 - sp * 0.4f; y += sp) lines.push_back({x0 + m * 0.5f, y, x1 - m * 0.5f, y, 1, 210});
            template_text(lines, x0 + m * 0.6f, y0 + sp * 0.3f, sp * 0.11f, names[i]);
        }
        break;
    }
    }
}

namespace {
// Coverage accumulator for one stroke: max coverage per pixel, plus the grey
// of the segment that produced it. Max (not sum) avoids dark joints.
struct Coverage {
    int x0, y0, w, h;
    std::vector<float> cov;
    std::vector<uint8_t> gray;
};
}  // namespace

static void paint_segment(Coverage &c, const InkSegment &s, float ox, float oy, float scale) {
    float ax = (s.ax - ox) * scale, ay = (s.ay - oy) * scale;
    float bx = (s.bx - ox) * scale, by = (s.by - oy) * scale;
    float ra = std::max(s.ra * scale, 0.5f), rb = std::max(s.rb * scale, 0.5f);
    float rmax = std::max(ra, rb) + 1;
    int px0 = std::max(c.x0, (int)std::floor(std::min(ax, bx) - rmax));
    int py0 = std::max(c.y0, (int)std::floor(std::min(ay, by) - rmax));
    int px1 = std::min(c.x0 + c.w - 1, (int)std::ceil(std::max(ax, bx) + rmax));
    int py1 = std::min(c.y0 + c.h - 1, (int)std::ceil(std::max(ay, by) + rmax));
    float dx = bx - ax, dy = by - ay, len2 = dx * dx + dy * dy;
    for (int y = py0; y <= py1; y++) {
        float fy = y + 0.5f;
        for (int x = px0; x <= px1; x++) {
            float fx = x + 0.5f;
            float t = len2 > 0 ? clampf(((fx - ax) * dx + (fy - ay) * dy) / len2, 0, 1) : 0;
            float cx = ax + t * dx - fx, cy = ay + t * dy - fy;
            float d = std::sqrt(cx * cx + cy * cy);
            float r = ra + (rb - ra) * t;
            float v = clampf(r - d + 0.5f, 0, 1);
            if (v <= 0) continue;
            size_t i = (size_t)(y - c.y0) * c.w + (x - c.x0);
            if (v > c.cov[i]) {
                c.cov[i] = v;
                c.gray[i] = s.gray;
            }
        }
    }
}

static void composite(const InkGeometry &g, GrayImage &img, float ox, float oy, float scale) {
    if (g.segments.empty()) return;
    RectF b;
    for (const InkSegment &s : g.segments) {
        b.add(s.ax, s.ay, s.ra);
        b.add(s.bx, s.by, s.rb);
    }
    int x0 = std::max(0, (int)std::floor((b.x0 - ox) * scale) - 2);
    int y0 = std::max(0, (int)std::floor((b.y0 - oy) * scale) - 2);
    int x1 = std::min(img.width - 1, (int)std::ceil((b.x1 - ox) * scale) + 2);
    int y1 = std::min(img.height - 1, (int)std::ceil((b.y1 - oy) * scale) + 2);
    if (x1 < x0 || y1 < y0) return;
    Coverage c{x0, y0, x1 - x0 + 1, y1 - y0 + 1, {}, {}};
    c.cov.assign((size_t)c.w * c.h, 0);
    c.gray.assign((size_t)c.w * c.h, 0);
    for (const InkSegment &s : g.segments) paint_segment(c, s, ox, oy, scale);
    for (int y = 0; y < c.h; y++) {
        for (int x = 0; x < c.w; x++) {
            size_t i = (size_t)y * c.w + x;
            float a = c.cov[i] * g.alpha;
            if (a <= 0) continue;
            uint8_t &d = img.px[(size_t)(y + y0) * img.width + (x + x0)];
            if (g.underlay)  // multiply, so highlighter never lightens ink
                d = (uint8_t)(d * (1 - a + a * c.gray[i] / 255.0f) + 0.5f);
            else
                d = (uint8_t)(d * (1 - a) + c.gray[i] * a + 0.5f);
        }
    }
}

void render_stroke(const Stroke &s, GrayImage &img, float ox, float oy, float scale) {
    composite(stroke_geometry(s), img, ox, oy, scale);
}

void render_template(const Page &p, GrayImage &img, float ox, float oy, float scale) {
    std::vector<TemplateLine> lines;
    std::vector<TemplateDot> dots;
    template_geometry(p, lines, dots);
    for (const TemplateLine &l : lines) {
        InkGeometry g;
        float r = std::max(l.width * 0.5f, 0.5f / scale);
        g.segments.push_back({l.x0, l.y0, r, l.x1, l.y1, r, l.gray});
        composite(g, img, ox, oy, scale);
    }
    for (const TemplateDot &d : dots) {
        InkGeometry g;
        g.segments.push_back({d.x, d.y, d.r, d.x, d.y, d.r, d.gray});
        composite(g, img, ox, oy, scale);
    }
}

void render_page(const Page &p, GrayImage &img, const RectF &view, float scale, bool draw_template) {
    std::fill(img.px.begin(), img.px.end(), 255);
    if (draw_template) render_template(p, img, view.x0, view.y0, scale);
    for (const Layer &l : p.layers) {
        if (!l.visible) continue;
        for (int pass = 0; pass < 2; pass++) {
            for (const StrokePtr &s : l.strokes) {
                bool under = s->tool == Tool::Highlighter;
                if ((pass == 0) != under) continue;
                if (!s->bounds().intersects(view)) continue;
                render_stroke(*s, img, view.x0, view.y0, scale);
            }
        }
    }
}

}  // namespace inkcore
