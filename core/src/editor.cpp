#include "inkcore/editor.h"

#include <algorithm>
#include <cmath>

namespace inkcore {

float distance_to_segment(float px, float py, float ax, float ay, float bx, float by) {
    float dx = bx - ax, dy = by - ay;
    float len2 = dx * dx + dy * dy;
    float t = len2 > 0 ? ((px - ax) * dx + (py - ay) * dy) / len2 : 0;
    t = std::clamp(t, 0.0f, 1.0f);
    float cx = ax + t * dx - px, cy = ay + t * dy - py;
    return std::sqrt(cx * cx + cy * cy);
}

bool point_in_polygon(float x, float y, const std::vector<PointF> &poly) {
    bool in = false;
    size_t n = poly.size();
    for (size_t i = 0, j = n - 1; i < n; j = i++) {
        const PointF &a = poly[i], &b = poly[j];
        if ((a.y > y) != (b.y > y) && x < (b.x - a.x) * (y - a.y) / (b.y - a.y) + a.x) in = !in;
    }
    return in;
}

static float dist_to_path(float x, float y, const std::vector<PointF> &path) {
    if (path.empty()) return INFINITY;
    if (path.size() == 1) return std::hypot(x - path[0].x, y - path[0].y);
    float best = INFINITY;
    for (size_t i = 1; i < path.size(); i++)
        best = std::min(best, distance_to_segment(x, y, path[i - 1].x, path[i - 1].y, path[i].x, path[i].y));
    return best;
}

static RectF path_bounds(const std::vector<PointF> &path, float r) {
    RectF b;
    for (const PointF &p : path) b.add(p.x, p.y, r);
    return b;
}

bool stroke_hits_path(const Stroke &s, const std::vector<PointF> &path, float radius) {
    float r = radius + s.width * 0.5f;
    if (!s.bounds().intersects(path_bounds(path, radius))) return false;
    const auto &m = s.samples;
    if (m.size() == 1) return dist_to_path(m[0].x, m[0].y, path) <= r;
    // check eraser points against stroke segments, and stroke points against eraser path
    for (size_t i = 1; i < m.size(); i++)
        for (const PointF &p : path)
            if (distance_to_segment(p.x, p.y, m[i - 1].x, m[i - 1].y, m[i].x, m[i].y) <= r) return true;
    for (const Sample &q : m)
        if (dist_to_path(q.x, q.y, path) <= r) return true;
    return false;
}

// Insert samples so that neighbouring samples are at most `step` apart.
static std::vector<Sample> densify(const std::vector<Sample> &in, float step) {
    std::vector<Sample> out;
    if (in.empty()) return out;
    out.push_back(in[0]);
    for (size_t i = 1; i < in.size(); i++) {
        const Sample &a = in[i - 1], &b = in[i];
        float d = std::hypot(b.x - a.x, b.y - a.y);
        int n = (int)std::ceil(d / step);
        for (int k = 1; k < n; k++) {
            float t = (float)k / n;
            Sample s;
            s.x = a.x + (b.x - a.x) * t;
            s.y = a.y + (b.y - a.y) * t;
            s.pressure = a.pressure + (b.pressure - a.pressure) * t;
            s.tilt_x = a.tilt_x + (b.tilt_x - a.tilt_x) * t;
            s.tilt_y = a.tilt_y + (b.tilt_y - a.tilt_y) * t;
            s.t_ms = a.t_ms + (uint32_t)((float)(b.t_ms - a.t_ms) * t);
            out.push_back(s);
        }
        out.push_back(b);
    }
    return out;
}

Editor::Editor(Notebook &nb, size_t undo_limit) : nb_(nb), limit_(undo_limit) {}

void Editor::push(Command c) {
    history_.resize(pos_);
    history_.push_back(std::move(c));
    if (history_.size() > limit_) history_.erase(history_.begin());
    pos_ = history_.size();
    nb_.modified_ms = now_ms();
}

void Editor::commit_page(size_t page, Page before, bool manifest_changed) {
    if (manifest_changed) manifest_dirty_ = true;
    if (group_open_ && group_has_cmd_ && pos_ > 0 && pos_ == history_.size() && !history_[pos_ - 1].whole_notebook &&
        history_[pos_ - 1].page == page) {
        history_[pos_ - 1].after = nb_.pages[page];
        dirty_pages_.insert(nb_.pages[page].id);
        return;
    }
    if (group_open_) group_has_cmd_ = true;
    Command c;
    c.page = page;
    c.before = std::move(before);
    c.after = nb_.pages[page];
    dirty_pages_.insert(c.after.id);
    if (manifest_changed) manifest_dirty_ = true;
    push(std::move(c));
}

void Editor::commit_notebook(std::vector<Page> before) {
    Command c;
    c.whole_notebook = true;
    c.pages_before = std::move(before);
    c.pages_after = nb_.pages;
    manifest_dirty_ = true;
    for (const Page &p : nb_.pages) dirty_pages_.insert(p.id);
    push(std::move(c));
}

void Editor::apply(const Command &c, bool forward) {
    if (c.whole_notebook) {
        nb_.pages = forward ? c.pages_after : c.pages_before;
        manifest_dirty_ = true;
        for (const Page &p : nb_.pages) dirty_pages_.insert(p.id);
    } else {
        nb_.pages[c.page] = forward ? c.after : c.before;
        dirty_pages_.insert(nb_.pages[c.page].id);
        manifest_dirty_ = true;  // layers or template may differ
    }
    nb_.modified_ms = now_ms();
}

bool Editor::undo() {
    if (!can_undo()) return false;
    apply(history_[--pos_], false);
    return true;
}

bool Editor::redo() {
    if (!can_redo()) return false;
    apply(history_[pos_++], true);
    return true;
}

void Editor::add_stroke(size_t page, size_t layer, StrokePtr s) {
    if (!s || s->samples.empty()) return;
    Page before = nb_.pages[page];
    nb_.pages[page].layers[layer].strokes.push_back(std::move(s));
    commit_page(page, std::move(before), false);
}

int Editor::erase_strokes(size_t page, size_t layer, const std::vector<PointF> &path, float radius) {
    auto &strokes = nb_.pages[page].layers[layer].strokes;
    Page before = nb_.pages[page];
    size_t n0 = strokes.size();
    strokes.erase(std::remove_if(strokes.begin(), strokes.end(),
                                 [&](const StrokePtr &s) { return stroke_hits_path(*s, path, radius); }),
                  strokes.end());
    int removed = (int)(n0 - strokes.size());
    if (removed) commit_page(page, std::move(before), false);
    return removed;
}

int Editor::erase_area(size_t page, size_t layer, const std::vector<PointF> &path, float radius) {
    auto &strokes = nb_.pages[page].layers[layer].strokes;
    Page before = nb_.pages[page];
    RectF eb = path_bounds(path, radius);
    std::vector<StrokePtr> out;
    int changed = 0;
    for (const StrokePtr &sp : strokes) {
        if (!sp->bounds().intersects(eb) || !stroke_hits_path(*sp, path, radius)) {
            out.push_back(sp);
            continue;
        }
        changed++;
        float r = radius + sp->width * 0.5f;
        std::vector<Sample> dense = densify(sp->samples, 2.0f);
        std::vector<Sample> run;
        auto flush = [&]() {
            if (run.size() >= 2) {
                auto piece = std::make_shared<Stroke>(*sp);
                piece->samples = std::move(run);
                piece->cut = true;
                out.push_back(std::move(piece));
            }
            run.clear();
        };
        for (const Sample &s : dense) {
            if (dist_to_path(s.x, s.y, path) <= r) flush();
            else run.push_back(s);
        }
        flush();
    }
    if (changed) {
        strokes = std::move(out);
        commit_page(page, std::move(before), false);
    }
    return changed;
}

Selection Editor::select_lasso(size_t page, size_t layer, const std::vector<PointF> &polygon) const {
    Selection sel;
    sel.page = page;
    sel.layer = layer;
    if (polygon.size() < 3) return sel;
    RectF pb = path_bounds(polygon, 0);
    const auto &strokes = nb_.pages[page].layers[layer].strokes;
    for (size_t i = 0; i < strokes.size(); i++) {
        const Stroke &s = *strokes[i];
        if (!s.bounds().intersects(pb)) continue;
        size_t inside = 0;
        for (const Sample &m : s.samples) inside += point_in_polygon(m.x, m.y, polygon);
        if (inside * 2 >= s.samples.size() && inside > 0) sel.indices.push_back(i);
    }
    return sel;
}

RectF Editor::selection_bounds(const Selection &sel) const {
    RectF b;
    const auto &strokes = nb_.pages[sel.page].layers[sel.layer].strokes;
    for (size_t i : sel.indices) b.add(strokes[i]->bounds());
    return b;
}

void Editor::transform_selection(const Selection &sel, const Affine &m) {
    if (sel.empty()) return;
    Page before = nb_.pages[sel.page];
    auto &strokes = nb_.pages[sel.page].layers[sel.layer].strokes;
    float k = m.scale_factor();
    for (size_t i : sel.indices) {
        auto s = std::make_shared<Stroke>(*strokes[i]);
        for (Sample &q : s->samples) {
            PointF p = m.map(q.x, q.y);
            q.x = p.x;
            q.y = p.y;
        }
        s->width *= k;
        strokes[i] = std::move(s);
    }
    commit_page(sel.page, std::move(before), false);
}

void Editor::delete_selection(const Selection &sel) {
    if (sel.empty()) return;
    Page before = nb_.pages[sel.page];
    auto &strokes = nb_.pages[sel.page].layers[sel.layer].strokes;
    for (auto it = sel.indices.rbegin(); it != sel.indices.rend(); ++it) strokes.erase(strokes.begin() + (long)*it);
    commit_page(sel.page, std::move(before), false);
}

std::vector<StrokePtr> Editor::copy_selection(const Selection &sel) const {
    std::vector<StrokePtr> out;
    const auto &strokes = nb_.pages[sel.page].layers[sel.layer].strokes;
    for (size_t i : sel.indices) out.push_back(strokes[i]);
    return out;
}

Selection Editor::paste(size_t page, size_t layer, const std::vector<StrokePtr> &in, float dx, float dy) {
    Selection sel;
    sel.page = page;
    sel.layer = layer;
    if (in.empty()) return sel;
    Page before = nb_.pages[page];
    auto &strokes = nb_.pages[page].layers[layer].strokes;
    for (const StrokePtr &sp : in) {
        auto s = std::make_shared<Stroke>(*sp);
        for (Sample &q : s->samples) { q.x += dx; q.y += dy; }
        s->created_ms = now_ms();
        sel.indices.push_back(strokes.size());
        strokes.push_back(std::move(s));
    }
    commit_page(page, std::move(before), false);
    return sel;
}

size_t Editor::add_page(size_t after, Template t) {
    Page p = new_page(t);
    if (!nb_.pages.empty()) {
        const Page &ref = nb_.pages[std::min(after, nb_.pages.size() - 1)];
        p.width = ref.width;
        p.height = ref.height;
        p.tmpl_spacing = ref.tmpl_spacing;
    }
    return insert_page(after, std::move(p));
}

size_t Editor::insert_page(size_t after, Page p) {
    auto before = nb_.pages;
    size_t at = std::min(after + 1, nb_.pages.size());
    nb_.pages.insert(nb_.pages.begin() + (long)at, std::move(p));
    commit_notebook(std::move(before));
    return at;
}

void Editor::delete_page(size_t page) {
    auto before = nb_.pages;
    nb_.pages.erase(nb_.pages.begin() + (long)page);
    if (nb_.pages.empty()) nb_.pages.push_back(new_page());
    commit_notebook(std::move(before));
}

void Editor::move_page(size_t from, size_t to) {
    if (from == to || from >= nb_.pages.size() || to >= nb_.pages.size()) return;
    auto before = nb_.pages;
    Page p = std::move(nb_.pages[from]);
    nb_.pages.erase(nb_.pages.begin() + (long)from);
    nb_.pages.insert(nb_.pages.begin() + (long)to, std::move(p));
    commit_notebook(std::move(before));
}

size_t Editor::duplicate_page(size_t page) {
    auto before = nb_.pages;
    Page copy = nb_.pages[page];
    copy.copied_from = copy.id;
    copy.id = new_id();
    for (Layer &l : copy.layers) l.id = new_id();
    nb_.pages.insert(nb_.pages.begin() + (long)page + 1, std::move(copy));
    commit_notebook(std::move(before));
    return page + 1;
}

void Editor::set_template(size_t page, Template t, float spacing) {
    Page before = nb_.pages[page];
    nb_.pages[page].tmpl = t;
    if (spacing > 0) nb_.pages[page].tmpl_spacing = spacing;
    commit_page(page, std::move(before), true);
}

void Editor::set_paper(size_t page, std::string paper) {
    Page before = nb_.pages[page];
    nb_.pages[page].paper = std::move(paper);
    commit_page(page, std::move(before), true);
}

void Editor::set_links(size_t page, std::vector<Link> links) {
    Page before = nb_.pages[page];
    nb_.pages[page].links = std::move(links);
    commit_page(page, std::move(before), true);
}

size_t Editor::add_layer(size_t page, const std::string &name) {
    Page before = nb_.pages[page];
    nb_.pages[page].layers.push_back(new_layer(name));
    commit_page(page, std::move(before), true);
    return nb_.pages[page].layers.size() - 1;
}

void Editor::delete_layer(size_t page, size_t layer) {
    Page before = nb_.pages[page];
    auto &layers = nb_.pages[page].layers;
    layers.erase(layers.begin() + (long)layer);
    if (layers.empty()) layers.push_back(new_layer("Layer 1"));
    commit_page(page, std::move(before), true);
}

void Editor::set_layer_visible(size_t page, size_t layer, bool visible) {
    Page before = nb_.pages[page];
    nb_.pages[page].layers[layer].visible = visible;
    commit_page(page, std::move(before), true);
}

void Editor::move_layer(size_t page, size_t from, size_t to) {
    auto &layers = nb_.pages[page].layers;
    if (from == to || from >= layers.size() || to >= layers.size()) return;
    Page before = nb_.pages[page];
    Layer l = std::move(layers[from]);
    layers.erase(layers.begin() + (long)from);
    layers.insert(layers.begin() + (long)to, std::move(l));
    commit_page(page, std::move(before), true);
}

void Editor::rename_layer(size_t page, size_t layer, const std::string &name) {
    Page before = nb_.pages[page];
    nb_.pages[page].layers[layer].name = name;
    commit_page(page, std::move(before), true);
}

}  // namespace inkcore
