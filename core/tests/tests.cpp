// inkcore tests: no framework, exits non-zero on the first failure.
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <unistd.h>

#include "inkcore/editor.h"
#include "inkcore/export.h"
#include "inkcore/json.h"
#include "inkcore/storage.h"

using namespace inkcore;

static int g_checks = 0;
#define CHECK(cond)                                                              \
    do {                                                                         \
        g_checks++;                                                              \
        if (!(cond)) {                                                           \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);      \
            exit(1);                                                             \
        }                                                                        \
    } while (0)

static StrokePtr line(float x0, float y0, float x1, float y1, int n = 50, Tool t = Tool::Fineliner, float w = 4) {
    auto s = std::make_shared<Stroke>();
    s->tool = t;
    s->width = w;
    for (int i = 0; i <= n; i++) {
        Sample m;
        m.x = x0 + (x1 - x0) * i / n;
        m.y = y0 + (y1 - y0) * i / n;
        m.pressure = 0.5f;
        m.tilt_x = 0.1f;
        m.tilt_y = -0.2f;
        m.t_ms = (uint32_t)i * 5;
        s->samples.push_back(m);
    }
    return s;
}

static void test_json() {
    Json j = Json::object();
    j.set("s", "a\"b\\c\n\xc3\xa4").set("n", 1.5).set("i", 42).set("b", true);
    j.set("a", Json::array().push(1).push("x"));
    Json k;
    std::string err;
    CHECK(Json::parse(j.dump(), k, &err));
    CHECK(k["s"].as_string() == "a\"b\\c\n\xc3\xa4");
    CHECK(k["n"].as_number() == 1.5);
    CHECK(k["i"].as_number() == 42);
    CHECK(k["b"].as_bool());
    CHECK(k["a"].arr.size() == 2 && k["a"].arr[1].as_string() == "x");
    CHECK(Json::parse("{\"u\":\"\\u00e4\\ud83d\\ude00\"}", k));
    CHECK(k["u"].as_string() == "\xc3\xa4\xf0\x9f\x98\x80");
    CHECK(!Json::parse("{\"a\":1,}", k));
    CHECK(!Json::parse("[1 2]", k));
    CHECK(k["missing"]["deeper"].kind == Json::Null);
}

static void test_storage_roundtrip() {
    Notebook nb = new_notebook("T\xc3\xbctel");
    Editor ed(nb);
    ed.add_stroke(0, 0, line(10, 10, 200, 200));
    ed.add_stroke(0, 0, line(10, 300, 200, 300, 10, Tool::Highlighter, 20));
    size_t l2 = ed.add_layer(0, "Second");
    ed.add_stroke(0, l2, line(0, 0, 5, 5, 3, Tool::Pencil, 2));
    ed.set_layer_visible(0, l2, false);
    ed.add_page(0, Template::Dots);

    char tmpl[] = "/tmp/inkcore-test-XXXXXX";
    std::string dir = mkdtemp(tmpl);
    std::string err;
    CHECK(save_notebook(nb, dir + "/nb", &err));
    Notebook back;
    CHECK(load_notebook(dir + "/nb", back, &err));
    CHECK(back.title == nb.title && back.id == nb.id);
    CHECK(back.pages.size() == 2);
    CHECK(back.pages[1].tmpl == Template::Dots);
    CHECK(back.pages[0].layers.size() == 2);
    CHECK(back.pages[0].layers[1].name == "Second" && !back.pages[0].layers[1].visible);
    const Stroke &a = *nb.pages[0].layers[0].strokes[1], &b = *back.pages[0].layers[0].strokes[1];
    CHECK(a.tool == b.tool && a.width == b.width && a.samples.size() == b.samples.size());
    CHECK(b.samples[3].x == a.samples[3].x && b.samples[3].tilt_y == a.samples[3].tilt_y && b.samples[3].t_ms == a.samples[3].t_ms);
    CHECK(back.pages[0].layers[1].strokes.size() == 1);

    // corrupt page file is rejected, not crashed on
    Page p;
    std::string data = encode_page_strokes(nb.pages[0]);
    CHECK(!decode_page_strokes(data.substr(0, data.size() - 7), p, &err));
    CHECK(!decode_page_strokes("garbage", p, &err));
    std::string cmd = "rm -rf " + dir;
    CHECK(system(cmd.c_str()) == 0);
}

static void test_undo_redo() {
    Notebook nb = new_notebook("u");
    Editor ed(nb);
    ed.add_stroke(0, 0, line(0, 0, 10, 10));
    ed.add_stroke(0, 0, line(0, 20, 10, 30));
    CHECK(nb.pages[0].layers[0].strokes.size() == 2);
    CHECK(ed.undo());
    CHECK(nb.pages[0].layers[0].strokes.size() == 1);
    CHECK(ed.redo());
    CHECK(nb.pages[0].layers[0].strokes.size() == 2);
    ed.add_page(0, Template::Grid);
    CHECK(nb.pages.size() == 2);
    CHECK(ed.undo());
    CHECK(nb.pages.size() == 1);
    CHECK(ed.undo() && ed.undo());
    CHECK(nb.pages[0].layers[0].strokes.empty());
    CHECK(!ed.undo());
    ed.add_stroke(0, 0, line(0, 0, 1, 1));
    CHECK(!ed.can_redo());  // new edit clears redo
    CHECK(!ed.dirty_pages().empty());
    ed.mark_saved();
    CHECK(ed.dirty_pages().empty() && !ed.manifest_dirty());
}

static void test_erasers() {
    Notebook nb = new_notebook("e");
    Editor ed(nb);
    ed.add_stroke(0, 0, line(0, 100, 400, 100));   // horizontal
    ed.add_stroke(0, 0, line(0, 500, 400, 500));   // far away
    // whole-stroke eraser crossing the first line only
    CHECK(ed.erase_strokes(0, 0, {{200, 50}, {200, 150}}, 5) == 1);
    CHECK(nb.pages[0].layers[0].strokes.size() == 1);
    CHECK(ed.undo());
    // area eraser cuts the first line into two pieces
    CHECK(ed.erase_area(0, 0, {{200, 50}, {200, 150}}, 10) == 1);
    auto &s = nb.pages[0].layers[0].strokes;
    CHECK(s.size() == 3);
    float max_left = -1, min_right = 1e9;
    for (auto &st : s) {
        if (st->samples[0].y != 100) continue;
        for (auto &m : st->samples) {
            if (m.x < 200) max_left = std::fmax(max_left, m.x);
            else min_right = std::fmin(min_right, m.x);
        }
    }
    // gap covers eraser radius plus half the stroke width (10 + 2)
    CHECK(max_left < 200 - 11.5f && max_left > 200 - 14.5f);
    CHECK(min_right > 200 + 11.5f && min_right < 200 + 14.5f);
    CHECK(ed.undo());
    CHECK(s.size() == 2);
    // eraser that touches nothing creates no undo step
    size_t before = 0;
    while (ed.can_undo()) { ed.undo(); before++; }
    while (ed.can_redo()) ed.redo();
    CHECK(ed.erase_area(0, 0, {{1000, 1000}}, 5) == 0);
}

static void test_lasso_transform_paste() {
    Notebook nb = new_notebook("l");
    Editor ed(nb);
    ed.add_stroke(0, 0, line(100, 100, 200, 100));
    ed.add_stroke(0, 0, line(100, 400, 200, 400));
    std::vector<PointF> lasso = {{50, 50}, {250, 50}, {250, 150}, {50, 150}};
    Selection sel = ed.select_lasso(0, 0, lasso);
    CHECK(sel.indices.size() == 1 && sel.indices[0] == 0);
    ed.transform_selection(sel, Affine::translate(10, 20));
    CHECK(nb.pages[0].layers[0].strokes[0]->samples[0].x == 110);
    CHECK(nb.pages[0].layers[0].strokes[0]->samples[0].y == 120);
    ed.transform_selection(sel, Affine::scale(2, 110, 120));
    CHECK(std::fabs(nb.pages[0].layers[0].strokes[0]->width - 8) < 1e-4f);
    CHECK(std::fabs(nb.pages[0].layers[0].strokes[0]->samples.back().x - 310) < 1e-3f);
    Affine r = Affine::rotate(3.14159265f / 2, 0, 0);
    PointF q = r.map(1, 0);
    CHECK(std::fabs(q.x) < 1e-5f && std::fabs(q.y - 1) < 1e-5f);
    auto clip = ed.copy_selection(sel);
    Selection pasted = ed.paste(0, 0, clip, 0, 500);
    CHECK(nb.pages[0].layers[0].strokes.size() == 3 && pasted.indices[0] == 2);
    CHECK(nb.pages[0].layers[0].strokes[2]->samples[0].y == 620);
    ed.delete_selection(pasted);
    CHECK(nb.pages[0].layers[0].strokes.size() == 2);
    CHECK(point_in_polygon(100, 100, lasso) && !point_in_polygon(300, 100, lasso));
}

static void test_pages_layers() {
    Notebook nb = new_notebook("p");
    Editor ed(nb);
    std::string first = nb.pages[0].id;
    size_t p1 = ed.add_page(0, Template::Lined);
    ed.add_page(p1, Template::Grid);
    ed.move_page(0, 2);
    CHECK(nb.pages[2].id == first);
    size_t d = ed.duplicate_page(2);
    CHECK(nb.pages.size() == 4 && nb.pages[d].id != first);
    ed.delete_page(0);
    CHECK(nb.pages.size() == 3);
    size_t l = ed.add_layer(0, "B");
    ed.rename_layer(0, l, "C");
    ed.move_layer(0, l, 0);
    CHECK(nb.pages[0].layers[0].name == "C");
    ed.delete_layer(0, 0);
    ed.delete_layer(0, 0);
    CHECK(nb.pages[0].layers.size() == 1);  // never empty
}

static void test_render_and_export() {
    Notebook nb = new_notebook("r");
    Editor ed(nb);
    ed.set_template(0, Template::Lined, 60);
    ed.add_stroke(0, 0, line(100, 300, 600, 300, 100, Tool::Marker, 12));
    ed.add_stroke(0, 0, line(100, 500, 600, 500, 100, Tool::Highlighter, 30));
    ed.add_stroke(0, 0, line(100, 500, 600, 500, 100, Tool::Ballpoint, 4));
    ed.add_stroke(0, 0, line(100, 800, 600, 930, 100, Tool::Fineliner, 5));
    const Page &p = nb.pages[0];
    GrayImage img((int)p.width, (int)p.height);
    render_page(p, img, RectF{0, 0, p.width, p.height}, 1.0f);
    CHECK(img.at(350, 300) < 10);                        // marker centre is black
    CHECK(img.at(350, 312) > 200);                       // outside marker (radius 6)
    CHECK(img.at(350, 500) < 10);                        // ink on top of highlighter
    int hl = img.at(350, 512);                           // highlighter only
    CHECK(hl > 60 && hl < 200);
    CHECK(img.at(700, 1000) > 150);                      // template line or paper
    CHECK(img.at(700, 1001 + 29) == 255);               // between lines
    // edges are anti-aliased (some grey between black and white)
    bool grey = false;
    for (int y = 850; y <= 880; y++) grey |= img.at(350, y) > 20 && img.at(350, y) < 235;
    CHECK(grey);

    std::string pdf = export_pdf(nb);
    CHECK(pdf.rfind("%PDF-1.4", 0) == 0);
    CHECK(pdf.find("%%EOF") != std::string::npos);
    CHECK(pdf.find("/GSH gs") != std::string::npos);
    std::string svg = export_svg(p);
    CHECK(svg.find("<svg") != std::string::npos && svg.find("stroke-opacity") != std::string::npos);
    std::string png = encode_png(img);
    CHECK(png.size() > (size_t)(p.width * p.height));
    CHECK(png.compare(1, 3, "PNG") == 0);
}

static void test_background_links_roundtrip() {
    Notebook nb = new_notebook("bg");
    nb.pages[0].bg_file = "source.pdf";
    nb.pages[0].bg_page = 3;
    nb.pages[0].links.push_back(Link{"day", "2026-12-24", "Christmas", RectF{10, 20, 300, 80}});
    std::string dir = "/tmp/inkcore-test-bg";
    std::string err;
    CHECK(save_notebook(nb, dir, &err));
    Notebook back;
    CHECK(load_notebook(dir, back, &err));
    CHECK(back.pages[0].bg_file == "source.pdf" && back.pages[0].bg_page == 3);
    CHECK(back.pages[0].links.size() == 1 && back.pages[0].links[0].target == "2026-12-24");
    CHECK(back.pages[0].links[0].rect.x1 == 300 && back.pages[0].links[0].label == "Christmas");
}

static void test_templates() {
    for (int i = 0; i < kTemplateCount; i++) {
        Template t;
        CHECK(template_from_name(template_name(Template(i)), t) && t == Template(i));
        Page p = new_page(Template(i));
        std::vector<TemplateLine> lines;
        std::vector<TemplateDot> dots;
        template_geometry(p, lines, dots);
        CHECK((Template(i) == Template::Blank) == (lines.empty() && dots.empty()));
    }
}

static void test_undo_group() {
    Notebook nb = new_notebook("g");
    Editor ed(nb);
    ed.add_stroke(0, 0, line(0, 100, 400, 100));
    ed.add_stroke(0, 0, line(0, 300, 400, 300));
    ed.add_stroke(0, 0, line(0, 500, 400, 500));
    // a live eraser gesture erases in three pieces: one undo step
    ed.begin_group();
    CHECK(ed.erase_strokes(0, 0, {{100, 50}, {100, 150}}, 5) == 1);
    CHECK(ed.erase_strokes(0, 0, {{100, 150}, {100, 350}}, 5) == 1);
    CHECK(ed.erase_strokes(0, 0, {{100, 350}, {100, 380}}, 5) == 0);
    ed.end_group();
    CHECK(nb.pages[0].layers[0].strokes.size() == 1);
    CHECK(ed.undo());
    CHECK(nb.pages[0].layers[0].strokes.size() == 3);
    CHECK(ed.undo());  // the third add_stroke
    CHECK(nb.pages[0].layers[0].strokes.size() == 2);
    CHECK(ed.redo() && ed.redo());
    CHECK(nb.pages[0].layers[0].strokes.size() == 1);
    // after the group, edits are separate steps again
    CHECK(ed.erase_strokes(0, 0, {{100, 450}, {100, 550}}, 5) == 1);
    CHECK(ed.undo());
    CHECK(nb.pages[0].layers[0].strokes.size() == 1);
}

// What the app needs for notebooks another program owns.
static void test_foreign_pages() {
    Notebook nb = new_notebook("f");
    Editor ed(nb);
    auto s = std::make_shared<Stroke>();
    s->src = 7;
    s->wide_pressure = true;
    s->width = 10;
    for (int i = 0; i <= 40; i++) s->samples.push_back({100.0f + i * 10, 200, 1, 0});
    ed.add_stroke(0, 0, s);
    CHECK(s->bounds().y0 <= 200 - 8);  // full pressure is 1.6x the width
    ed.set_paper(0, "a");
    CHECK(nb.pages[0].paper == "a" && ed.manifest_dirty());
    CHECK(ed.undo() && nb.pages[0].paper.empty() && ed.redo());
    // pieces and moved strokes remember where they come from
    CHECK(ed.erase_area(0, 0, {{300, 150}, {300, 250}}, 10) == 1);
    const auto &left = nb.pages[0].layers[0].strokes;
    CHECK(left.size() == 2 && left[0]->cut && left[1]->src == 7);
    const size_t at = ed.duplicate_page(0);
    CHECK(at == 1 && nb.pages[1].copied_from == nb.pages[0].id && nb.pages[1].paper == "a");
    Page p = new_page(Template::Blank);
    p.paper = "b";
    CHECK(ed.insert_page(0, p) == 1 && nb.pages[1].paper == "b" && nb.pages.size() == 3);
    CHECK(ed.dirty_pages().count(nb.pages[1].id) == 1);
    CHECK(ed.undo() && nb.pages.size() == 2);
}

int main() {
    test_foreign_pages();
    test_json();
    test_storage_roundtrip();
    test_undo_redo();
    test_erasers();
    test_undo_group();
    test_templates();
    test_background_links_roundtrip();
    test_lasso_transform_paste();
    test_pages_layers();
    test_render_and_export();
    printf("inkcore tests passed (%d checks)\n", g_checks);
    return 0;
}
