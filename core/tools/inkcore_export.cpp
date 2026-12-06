// inkcore-export: export a notebook folder, or create a demo notebook.
//   inkcore-export <notebook-folder> out.pdf           whole notebook, vector
//   inkcore-export <notebook-folder> out.svg [page]    one page (1-based)
//   inkcore-export <notebook-folder> out.png [page]    one page, screen resolution
//   inkcore-export --demo <notebook-folder>            write a demo notebook
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>

#include "inkcore/editor.h"
#include "inkcore/export.h"
#include "inkcore/storage.h"

using namespace inkcore;

static bool write_file(const std::string &path, const std::string &data) {
    std::ofstream f(path, std::ios::binary);
    f.write(data.data(), (std::streamsize)data.size());
    return (bool)f;
}

static StrokePtr wave(Tool t, float x0, float y0, float len, float amp, float width, bool vary_pressure) {
    auto s = std::make_shared<Stroke>();
    s->tool = t;
    s->width = width;
    s->created_ms = now_ms();
    for (int i = 0; i <= 120; i++) {
        float u = i / 120.0f;
        Sample m;
        m.x = x0 + u * len;
        m.y = y0 + amp * std::sin(u * 6.2832f * 1.5f);
        m.pressure = vary_pressure ? 0.15f + 0.85f * std::sin(u * 3.1416f) : 0.8f;
        m.t_ms = (uint32_t)(i * 8);
        s->samples.push_back(m);
    }
    return s;
}

static int demo(const std::string &folder) {
    Notebook nb = new_notebook("inkcore demo");
    Editor ed(nb);
    ed.set_template(0, Template::Lined, 60);
    const Tool tools[] = {Tool::Ballpoint, Tool::Fineliner, Tool::Marker, Tool::Highlighter, Tool::Pencil, Tool::Calligraphy};
    const float widths[] = {4, 3, 10, 28, 5, 12};
    for (int i = 0; i < 6; i++) ed.add_stroke(0, 0, wave(tools[i], 160, 220 + i * 240.0f, 1100, 50, widths[i], true));
    // erase a vertical band through all strokes with the area eraser
    ed.erase_area(0, 0, {{700, 100}, {700, 1700}}, 15);
    size_t p2 = ed.add_page(0, Template::Grid);
    ed.add_stroke(p2, 0, wave(Tool::Fineliner, 200, 400, 900, 120, 3, false));
    size_t p3 = ed.add_page(p2, Template::Dots);
    ed.add_stroke(p3, 0, wave(Tool::Ballpoint, 200, 400, 900, 120, 4, true));
    size_t p4 = ed.add_page(p3, Template::Cornell);
    (void)p4;
    std::string err;
    if (!save_notebook(nb, folder, &err)) { fprintf(stderr, "%s\n", err.c_str()); return 1; }
    printf("demo notebook written to %s (%zu pages)\n", folder.c_str(), nb.pages.size());
    return 0;
}

int main(int argc, char **argv) {
    if (argc == 3 && strcmp(argv[1], "--demo") == 0) return demo(argv[2]);
    if (argc < 3) {
        fprintf(stderr, "usage: %s <notebook> out.pdf|out.svg|out.png [page] | --demo <notebook>\n", argv[0]);
        return 2;
    }
    Notebook nb;
    std::string err;
    if (!load_notebook(argv[1], nb, &err)) { fprintf(stderr, "%s\n", err.c_str()); return 1; }
    std::string out = argv[2];
    size_t page = argc > 3 ? (size_t)atoi(argv[3]) : 1;
    if (page < 1 || page > nb.pages.size()) { fprintf(stderr, "page out of range\n"); return 2; }
    const Page &p = nb.pages[page - 1];
    std::string ext = out.size() > 4 ? out.substr(out.size() - 4) : "";
    std::string data;
    if (ext == ".pdf") data = export_pdf(nb);
    else if (ext == ".svg") data = export_svg(p);
    else if (ext == ".png") {
        GrayImage img((int)p.width, (int)p.height);
        RectF view{0, 0, p.width, p.height};
        render_page(p, img, view, 1.0f);
        data = encode_png(img);
    } else { fprintf(stderr, "unknown output type\n"); return 2; }
    if (!write_file(out, data)) { fprintf(stderr, "cannot write %s\n", out.c_str()); return 1; }
    printf("%s written\n", out.c_str());
    return 0;
}
