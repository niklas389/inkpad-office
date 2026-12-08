#include "inkcore/storage.h"

#include <sys/stat.h>

#include <cerrno>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>

#include "inkcore/json.h"

namespace inkcore {

static_assert(sizeof(float) == 4, "float must be 32-bit");
static const char kMagic[4] = {'I', 'N', 'K', 'P'};
static const uint32_t kPageVersion = 1;
static const char *kFormat = "inkpad-notebook";
static const int kManifestVersion = 1;

static bool set_err(std::string *err, const std::string &m) {
    if (err) *err = m;
    return false;
}

static bool host_is_le() {
    uint16_t v = 1;
    return *(const uint8_t *)&v == 1;
}

namespace {
struct Writer {
    std::string out;
    template <typename T> void put(T v) {
        char b[sizeof(T)];
        std::memcpy(b, &v, sizeof(T));
        if (!host_is_le()) for (size_t i = 0; i < sizeof(T) / 2; i++) std::swap(b[i], b[sizeof(T) - 1 - i]);
        out.append(b, sizeof(T));
    }
    void str(const std::string &s) { put<uint16_t>((uint16_t)s.size()); out += s; }
};
struct Reader {
    const std::string &in;
    size_t pos = 0;
    bool ok = true;
    template <typename T> T get() {
        T v{};
        if (pos + sizeof(T) > in.size()) { ok = false; return v; }
        char b[sizeof(T)];
        std::memcpy(b, in.data() + pos, sizeof(T));
        if (!host_is_le()) for (size_t i = 0; i < sizeof(T) / 2; i++) std::swap(b[i], b[sizeof(T) - 1 - i]);
        std::memcpy(&v, b, sizeof(T));
        pos += sizeof(T);
        return v;
    }
    std::string str() {
        uint16_t n = get<uint16_t>();
        if (!ok || pos + n > in.size()) { ok = false; return {}; }
        std::string s = in.substr(pos, n);
        pos += n;
        return s;
    }
};
}  // namespace

std::string encode_page_strokes(const Page &p) {
    Writer w;
    w.out.append(kMagic, 4);
    w.put<uint32_t>(kPageVersion);
    w.put<uint32_t>((uint32_t)p.layers.size());
    for (const Layer &l : p.layers) {
        w.str(l.id);
        w.put<uint32_t>((uint32_t)l.strokes.size());
        for (const StrokePtr &sp : l.strokes) {
            const Stroke &s = *sp;
            w.put<uint8_t>((uint8_t)s.tool);
            w.put<uint8_t>(s.gray);
            w.put<uint16_t>(0);  // flags, reserved
            w.put<float>(s.width);
            w.put<int64_t>(s.created_ms);
            w.put<uint32_t>((uint32_t)s.samples.size());
            for (const Sample &m : s.samples) {
                w.put<float>(m.x);
                w.put<float>(m.y);
                w.put<float>(m.pressure);
                w.put<float>(m.tilt_x);
                w.put<float>(m.tilt_y);
                w.put<uint32_t>(m.t_ms);
            }
        }
    }
    return w.out;
}

bool decode_page_strokes(const std::string &data, Page &p, std::string *err) {
    if (data.size() < 12 || std::memcmp(data.data(), kMagic, 4) != 0)
        return set_err(err, "not an ink page file");
    Reader r{data, 4};
    uint32_t ver = r.get<uint32_t>();
    if (ver != kPageVersion) return set_err(err, "unsupported page version " + std::to_string(ver));
    uint32_t nl = r.get<uint32_t>();
    if (nl > 1000) return set_err(err, "implausible layer count");
    for (uint32_t li = 0; li < nl && r.ok; li++) {
        std::string id = r.str();
        // layer metadata comes from the manifest; match by id, else append
        Layer *layer = nullptr;
        for (Layer &l : p.layers) if (l.id == id) layer = &l;
        if (!layer) {
            p.layers.push_back(new_layer("Layer " + std::to_string(p.layers.size() + 1)));
            p.layers.back().id = id;
            layer = &p.layers.back();
        }
        uint32_t ns = r.get<uint32_t>();
        layer->strokes.clear();
        for (uint32_t si = 0; si < ns && r.ok; si++) {
            auto s = std::make_shared<Stroke>();
            uint8_t tool = r.get<uint8_t>();
            s->tool = tool < kToolCount ? Tool(tool) : Tool::Ballpoint;
            s->gray = r.get<uint8_t>();
            r.get<uint16_t>();
            s->width = r.get<float>();
            s->created_ms = r.get<int64_t>();
            uint32_t n = r.get<uint32_t>();
            if (!r.ok || (uint64_t)n * 24 > data.size() - r.pos) return set_err(err, "truncated stroke");
            s->samples.resize(n);
            for (Sample &m : s->samples) {
                m.x = r.get<float>();
                m.y = r.get<float>();
                m.pressure = r.get<float>();
                m.tilt_x = r.get<float>();
                m.tilt_y = r.get<float>();
                m.t_ms = r.get<uint32_t>();
            }
            layer->strokes.push_back(std::move(s));
        }
    }
    if (!r.ok) return set_err(err, "truncated page file");
    return true;
}

static bool write_atomic(const std::string &path, const std::string &data, std::string *err) {
    std::string tmp = path + ".tmp";
    FILE *f = fopen(tmp.c_str(), "wb");
    if (!f) return set_err(err, "cannot write " + tmp + ": " + strerror(errno));
    bool ok = fwrite(data.data(), 1, data.size(), f) == data.size();
    ok = (fflush(f) == 0) && ok;
    ok = (fclose(f) == 0) && ok;
    if (!ok || rename(tmp.c_str(), path.c_str()) != 0) {
        remove(tmp.c_str());
        return set_err(err, "cannot write " + path + ": " + strerror(errno));
    }
    return true;
}

static bool read_file(const std::string &path, std::string &out) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    std::ostringstream ss;
    ss << f.rdbuf();
    out = ss.str();
    return true;
}

static bool ensure_dir(const std::string &path, std::string *err) {
    // create parents as needed (like mkdir -p)
    for (size_t i = 1; i < path.size(); i++)
        if (path[i] == '/') mkdir(path.substr(0, i).c_str(), 0755);
    if (mkdir(path.c_str(), 0755) == 0 || errno == EEXIST) return true;
    return set_err(err, "cannot create " + path + ": " + strerror(errno));
}

bool save_manifest(const Notebook &nb, const std::string &folder, std::string *err) {
    if (!ensure_dir(folder, err)) return false;
    Json m = Json::object();
    m.set("format", kFormat).set("version", kManifestVersion).set("id", nb.id).set("title", nb.title);
    m.set("created_ms", (long long)nb.created_ms).set("modified_ms", (long long)nb.modified_ms);
    Json pages = Json::array();
    for (const Page &p : nb.pages) {
        Json pj = Json::object();
        pj.set("id", p.id).set("width", (double)p.width).set("height", (double)p.height);
        pj.set("template", template_name(p.tmpl)).set("template_spacing", (double)p.tmpl_spacing);
        Json layers = Json::array();
        for (const Layer &l : p.layers) {
            Json lj = Json::object();
            lj.set("id", l.id).set("name", l.name).set("visible", l.visible);
            layers.push(lj);
        }
        pj.set("layers", layers);
        if (!p.bg_file.empty() && p.bg_page >= 0) {
            Json bg = Json::object();
            bg.set("file", p.bg_file).set("page", (double)p.bg_page);
            pj.set("background", bg);
        }
        if (!p.links.empty()) {
            Json links = Json::array();
            for (const Link &l : p.links) {
                Json lj = Json::object();
                lj.set("kind", l.kind).set("target", l.target).set("label", l.label);
                Json r = Json::array();
                r.push((double)l.rect.x0).push((double)l.rect.y0).push((double)l.rect.x1).push((double)l.rect.y1);
                lj.set("rect", r);
                links.push(lj);
            }
            pj.set("links", links);
        }
        pages.push(pj);
    }
    m.set("pages", pages);
    return write_atomic(folder + "/notebook.json", m.dump(1), err);
}

bool save_page(const Page &p, const std::string &folder, std::string *err) {
    if (!ensure_dir(folder, err) || !ensure_dir(folder + "/pages", err)) return false;
    return write_atomic(folder + "/pages/" + p.id + ".ink", encode_page_strokes(p), err);
}

bool save_notebook(const Notebook &nb, const std::string &folder, std::string *err) {
    if (!save_manifest(nb, folder, err)) return false;
    for (const Page &p : nb.pages)
        if (!save_page(p, folder, err)) return false;
    return true;
}

bool load_notebook(const std::string &folder, Notebook &out, std::string *err) {
    std::string text;
    if (!read_file(folder + "/notebook.json", text)) return set_err(err, "no notebook.json in " + folder);
    Json m;
    std::string perr;
    if (!Json::parse(text, m, &perr)) return set_err(err, "notebook.json: " + perr);
    if (m["format"].as_string() != kFormat) return set_err(err, "not an inkpad notebook");
    if (m["version"].as_number() > kManifestVersion) return set_err(err, "notebook from a newer app version");
    Notebook nb;
    nb.id = m["id"].as_string();
    nb.title = m["title"].as_string();
    nb.created_ms = (int64_t)m["created_ms"].as_number();
    nb.modified_ms = (int64_t)m["modified_ms"].as_number();
    for (const Json &pj : m["pages"].arr) {
        Page p;
        p.id = pj["id"].as_string();
        if (p.id.empty()) continue;
        p.width = (float)pj["width"].as_number(1404);
        p.height = (float)pj["height"].as_number(1872);
        template_from_name(pj["template"].as_string("blank"), p.tmpl);
        p.tmpl_spacing = (float)pj["template_spacing"].as_number(60);
        p.bg_file = pj["background"]["file"].as_string();
        p.bg_page = p.bg_file.empty() ? -1 : (int)pj["background"]["page"].as_number(-1);
        for (const Json &lj : pj["links"].arr) {
            Link l;
            l.kind = lj["kind"].as_string();
            l.target = lj["target"].as_string();
            l.label = lj["label"].as_string();
            const auto &r = lj["rect"].arr;
            if (r.size() == 4) l.rect = RectF{(float)r[0].as_number(), (float)r[1].as_number(), (float)r[2].as_number(), (float)r[3].as_number()};
            if (!l.kind.empty()) p.links.push_back(std::move(l));
        }
        for (const Json &lj : pj["layers"].arr) {
            Layer l;
            l.id = lj["id"].as_string();
            l.name = lj["name"].as_string("Layer");
            l.visible = lj["visible"].as_bool(true);
            p.layers.push_back(std::move(l));
        }
        std::string data;
        if (read_file(folder + "/pages/" + p.id + ".ink", data)) {
            std::string derr;
            if (!decode_page_strokes(data, p, &derr)) return set_err(err, "page " + p.id + ": " + derr);
        }
        if (p.layers.empty()) p.layers.push_back(new_layer("Layer 1"));
        nb.pages.push_back(std::move(p));
    }
    if (nb.pages.empty()) nb.pages.push_back(new_page());
    out = std::move(nb);
    return true;
}

}  // namespace inkcore
