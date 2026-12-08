// Stroke geometry (pen styles), page templates and an anti-aliased 8-bit
// grey rasteriser for the e-ink screen and PNG export.
#pragma once
#include <cstdint>
#include <vector>

#include "inkcore/model.h"

namespace inkcore {

// A stroke is drawn as a chain of round-capped segments whose radius varies
// linearly from ra to rb. Shared by the rasteriser, PDF and SVG export.
struct InkSegment {
    float ax, ay, ra, bx, by, rb;
    uint8_t gray;   // colour of this segment
};
struct InkGeometry {
    std::vector<InkSegment> segments;
    float alpha = 1;       // < 1 for translucent tools
    bool underlay = false; // drawn before normal ink of the same layer
};
InkGeometry stroke_geometry(const Stroke &s);

// Template lines in page coordinates.
struct TemplateLine { float x0, y0, x1, y1, width; uint8_t gray; };
struct TemplateDot { float x, y, r; uint8_t gray; };
void template_geometry(const Page &p, std::vector<TemplateLine> &lines, std::vector<TemplateDot> &dots);

struct GrayImage {
    int width = 0, height = 0;
    std::vector<uint8_t> px;  // row-major, 0 black .. 255 white
    GrayImage() = default;
    GrayImage(int w, int h, uint8_t fill = 255) : width(w), height(h), px((size_t)w * h, fill) {}
    uint8_t at(int x, int y) const { return px[(size_t)y * width + x]; }
};

// Render the part of a page given by `view` (page coordinates) into `img`,
// scaling page units by `scale`. The image origin maps to (view.x0, view.y0).
void render_page(const Page &p, GrayImage &img, const RectF &view, float scale,
                 bool draw_template = true);
// Render one stroke onto an image (live drawing uses this for new ink).
void render_stroke(const Stroke &s, GrayImage &img, float ox, float oy, float scale);
void render_template(const Page &p, GrayImage &img, float ox, float oy, float scale);

}  // namespace inkcore
