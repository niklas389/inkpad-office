// inkcore: document model for handwritten notebooks.
// Toolkit independent (no Qt, no InkView), so the same code runs in the
// device app, in tests on a PC and in export tools.
#pragma once
#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace inkcore {

struct PointF {
    float x = 0, y = 0;
};

struct RectF {
    float x0 = 0, y0 = 0, x1 = -1, y1 = -1;  // empty when x1 < x0
    bool empty() const { return x1 < x0 || y1 < y0; }
    void add(float x, float y, float r = 0) {
        if (empty()) { x0 = x - r; y0 = y - r; x1 = x + r; y1 = y + r; return; }
        x0 = std::fmin(x0, x - r); y0 = std::fmin(y0, y - r);
        x1 = std::fmax(x1, x + r); y1 = std::fmax(y1, y + r);
    }
    void add(const RectF &o) { if (!o.empty()) { add(o.x0, o.y0); add(o.x1, o.y1); } }
    bool intersects(const RectF &o) const {
        return !empty() && !o.empty() && x0 <= o.x1 && o.x0 <= x1 && y0 <= o.y1 && o.y0 <= y1;
    }
};

// 2D affine transform: x' = a*x + c*y + e, y' = b*x + d*y + f
struct Affine {
    float a = 1, b = 0, c = 0, d = 1, e = 0, f = 0;
    static Affine translate(float dx, float dy) { return {1, 0, 0, 1, dx, dy}; }
    static Affine scale(float s, float cx, float cy) { return {s, 0, 0, s, cx - s * cx, cy - s * cy}; }
    static Affine rotate(float rad, float cx, float cy) {
        float co = std::cos(rad), si = std::sin(rad);
        return {co, si, -si, co, cx - co * cx + si * cy, cy - si * cx - co * cy};
    }
    PointF map(float x, float y) const { return {a * x + c * y + e, b * x + d * y + f}; }
    float scale_factor() const { return std::sqrt(std::fabs(a * d - b * c)); }
    Affine then(const Affine &o) const {  // apply *this, then o
        return {o.a * a + o.c * b, o.b * a + o.d * b, o.a * c + o.c * d, o.b * c + o.d * d,
                o.a * e + o.c * f + o.e, o.b * e + o.d * f + o.f};
    }
};

enum class Tool : uint8_t {
    Ballpoint = 0,   // slight pressure response
    Fineliner = 1,   // constant width
    Marker = 2,      // wide, constant
    Highlighter = 3, // wide, translucent grey, drawn below ink
    Pencil = 4,      // pressure controls darkness and width
    Calligraphy = 5, // width depends on stroke direction (45 degree nib)
};
constexpr int kToolCount = 6;
const char *tool_name(Tool t);

// One pen sample. Pressure and tilt are normalised: pressure 0..1, tilt -1..1.
struct Sample {
    float x = 0, y = 0;
    float pressure = 1;
    float tilt_x = 0, tilt_y = 0;
    uint32_t t_ms = 0;  // milliseconds since stroke start
};

struct Stroke {
    Tool tool = Tool::Ballpoint;
    uint8_t gray = 0;    // ink colour: 0 black .. 255 white
    float width = 3;     // nominal width in page units (pixels at 226 dpi)
    int64_t created_ms = 0;  // wall clock, for merge and sync
    std::vector<Sample> samples;

    // For notebooks another program owns (FineNotes in an Obsidian vault);
    // not stored by inkcore. `src` names the stroke this one was made from
    // (0: none) and is kept by copies, so that the app can carry over what
    // inkcore does not know about it; `cut` marks what an eraser left of it.
    uint32_t src = 0;
    bool cut = false;
    bool wide_pressure = false;  // FineNotes' pressure law: 0.4x to 1.6x the width
    float nib_deg = 45;          // Calligraphy: angle of the nib

    RectF bounds() const;  // includes stroke width
};
using StrokePtr = std::shared_ptr<const Stroke>;  // immutable once committed

struct Layer {
    std::string id;
    std::string name;
    bool visible = true;
    std::vector<StrokePtr> strokes;
};

enum class Template : uint8_t { Blank = 0, Lined = 1, Grid = 2, Dots = 3, Cornell = 4, Margins = 5, Weekly = 6 };
constexpr int kTemplateCount = 7;
const char *template_name(Template t);
bool template_from_name(const std::string &s, Template &out);

// A link from an area of a page to something outside the notebook, e.g. a
// planner day ("day", target "2026-12-24") or task ("task", target = task id).
struct Link {
    std::string kind, target, label;
    RectF rect;  // page coordinates
};

struct Page {
    std::string id;
    float width = 1404, height = 1872;  // InkPad One portrait, 226 dpi
    Template tmpl = Template::Blank;
    float tmpl_spacing = 60;            // line/grid spacing in page units (~6.7 mm)
    std::vector<Layer> layers;          // bottom to top; never empty after new_page()
    // Optional background: page bg_page (0-based) of a PDF stored in the
    // notebook folder (bg_file, relative). Rendering it is up to the app.
    std::string bg_file;
    int bg_page = -1;
    std::vector<Link> links;
    // Paper of a page another program owns, as that program describes it
    // (the app draws it), and the page this one was copied from.
    std::string paper, copied_from;
};

struct Notebook {
    std::string id;
    std::string title;
    int64_t created_ms = 0, modified_ms = 0;
    std::vector<Page> pages;
};

std::string new_id();             // random UUID v4
int64_t now_ms();
Page new_page(Template t = Template::Blank);
Layer new_layer(const std::string &name);
Notebook new_notebook(const std::string &title);

}  // namespace inkcore
