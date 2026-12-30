// Editing operations with undo/redo: strokes, erasers, lasso selection,
// transforms, copy/paste, pages and layers.
#pragma once
#include <cstddef>
#include <set>
#include <string>
#include <vector>

#include "inkcore/model.h"

namespace inkcore {

struct Selection {
    size_t page = 0, layer = 0;
    std::vector<size_t> indices;  // stroke indices in the layer, ascending
    bool empty() const { return indices.empty(); }
};

// Geometry helpers (exposed for the UI and tests)
float distance_to_segment(float px, float py, float ax, float ay, float bx, float by);
bool point_in_polygon(float x, float y, const std::vector<PointF> &poly);
bool stroke_hits_path(const Stroke &s, const std::vector<PointF> &path, float radius);

class Editor {
public:
    explicit Editor(Notebook &nb, size_t undo_limit = 200);

    Notebook &notebook() { return nb_; }

    // strokes
    void add_stroke(size_t page, size_t layer, StrokePtr s);
    // Whole-stroke eraser: removes every stroke on the layer touched by the
    // eraser path (radius in page units). Returns the number removed.
    int erase_strokes(size_t page, size_t layer, const std::vector<PointF> &path, float radius);
    // Area eraser: removes only the parts of strokes under the eraser path,
    // splitting strokes where needed. Returns the number of strokes changed.
    int erase_area(size_t page, size_t layer, const std::vector<PointF> &path, float radius);

    // selection
    Selection select_lasso(size_t page, size_t layer, const std::vector<PointF> &polygon) const;
    RectF selection_bounds(const Selection &sel) const;
    void transform_selection(const Selection &sel, const Affine &m);
    void delete_selection(const Selection &sel);
    std::vector<StrokePtr> copy_selection(const Selection &sel) const;
    // Pastes strokes moved by (dx, dy); returns the selection of the pasted strokes.
    Selection paste(size_t page, size_t layer, const std::vector<StrokePtr> &strokes, float dx, float dy);

    // pages
    size_t add_page(size_t after, Template t);
    size_t insert_page(size_t after, Page p);
    void set_paper(size_t page, std::string paper);
    void delete_page(size_t page);
    void move_page(size_t from, size_t to);
    void set_template(size_t page, Template t, float spacing);
    void set_links(size_t page, std::vector<Link> links);
    size_t duplicate_page(size_t page);

    // layers
    size_t add_layer(size_t page, const std::string &name);
    void delete_layer(size_t page, size_t layer);
    void set_layer_visible(size_t page, size_t layer, bool visible);
    void move_layer(size_t page, size_t from, size_t to);
    void rename_layer(size_t page, size_t layer, const std::string &name);

    // undo
    bool can_undo() const { return pos_ > 0; }
    bool can_redo() const { return pos_ < history_.size(); }
    bool undo();
    bool redo();
    // Group page edits into one undo step (e.g. a live eraser gesture that
    // erases piece by piece): consecutive edits of the same page between
    // begin_group() and end_group() merge into one command.
    void begin_group() { group_open_ = true; group_has_cmd_ = false; }
    void end_group() { group_open_ = false; }

    // dirty tracking for saving: ids of pages whose strokes changed, and
    // whether the manifest (page list, templates, layers) changed.
    const std::set<std::string> &dirty_pages() const { return dirty_pages_; }
    bool manifest_dirty() const { return manifest_dirty_; }
    void mark_saved() { dirty_pages_.clear(); manifest_dirty_ = false; }

private:
    struct Command {
        bool whole_notebook = false;
        size_t page = 0;
        Page before, after;                        // page edit
        std::vector<Page> pages_before, pages_after; // structural edit
    };
    void commit_page(size_t page, Page before, bool manifest_changed);
    void commit_notebook(std::vector<Page> before);
    void apply(const Command &c, bool forward);
    void push(Command c);

    Notebook &nb_;
    size_t limit_;
    std::vector<Command> history_;
    size_t pos_ = 0;
    std::set<std::string> dirty_pages_;
    bool manifest_dirty_ = false;
    bool group_open_ = false, group_has_cmd_ = false;
};

}  // namespace inkcore
