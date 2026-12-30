#include "inkcore/model.h"

#include <chrono>
#include <cstdio>
#include <random>

namespace inkcore {

const char *tool_name(Tool t) {
    switch (t) {
    case Tool::Ballpoint: return "ballpoint";
    case Tool::Fineliner: return "fineliner";
    case Tool::Marker: return "marker";
    case Tool::Highlighter: return "highlighter";
    case Tool::Pencil: return "pencil";
    case Tool::Calligraphy: return "calligraphy";
    }
    return "?";
}

const char *template_name(Template t) {
    switch (t) {
    case Template::Blank: return "blank";
    case Template::Lined: return "lined";
    case Template::Grid: return "grid";
    case Template::Dots: return "dots";
    case Template::Cornell: return "cornell";
    case Template::Margins: return "margins";
    case Template::Weekly: return "weekly";
    }
    return "blank";
}

bool template_from_name(const std::string &s, Template &out) {
    for (int i = 0; i < kTemplateCount; i++) {
        if (s == template_name(Template(i))) { out = Template(i); return true; }
    }
    return false;
}

RectF Stroke::bounds() const {
    RectF r;
    float rad = width * (tool == Tool::Calligraphy ? 1.0f : wide_pressure ? 0.8f : 0.5f) + 1;
    for (const Sample &s : samples) r.add(s.x, s.y, rad);
    return r;
}

std::string new_id() {
    static std::mt19937_64 rng{std::random_device{}() ^ (uint64_t)now_ms()};
    uint64_t a = rng(), b = rng();
    a = (a & 0xffffffffffff0fffULL) | 0x0000000000004000ULL;  // version 4
    b = (b & 0x3fffffffffffffffULL) | 0x8000000000000000ULL;  // variant 1
    char buf[40];
    snprintf(buf, sizeof buf, "%08x-%04x-%04x-%04x-%012llx", (unsigned)(a >> 32),
             (unsigned)((a >> 16) & 0xffff), (unsigned)(a & 0xffff), (unsigned)(b >> 48),
             (unsigned long long)(b & 0xffffffffffffULL));
    return buf;
}

int64_t now_ms() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count();
}

Layer new_layer(const std::string &name) {
    Layer l;
    l.id = new_id();
    l.name = name;
    return l;
}

Page new_page(Template t) {
    Page p;
    p.id = new_id();
    p.tmpl = t;
    p.layers.push_back(new_layer("Layer 1"));
    return p;
}

Notebook new_notebook(const std::string &title) {
    Notebook n;
    n.id = new_id();
    n.title = title;
    n.created_ms = n.modified_ms = now_ms();
    n.pages.push_back(new_page());
    return n;
}

}  // namespace inkcore
