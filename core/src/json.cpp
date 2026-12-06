#include "inkcore/json.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace inkcore {

const Json &Json::operator[](const std::string &k) const {
    static const Json null_value;
    if (kind != Object) return null_value;
    auto it = obj.find(k);
    return it == obj.end() ? null_value : it->second;
}

static void dump_string(const std::string &s, std::string &o) {
    o += '"';
    for (unsigned char c : s) {
        switch (c) {
        case '"': o += "\\\""; break;
        case '\\': o += "\\\\"; break;
        case '\n': o += "\\n"; break;
        case '\r': o += "\\r"; break;
        case '\t': o += "\\t"; break;
        default:
            if (c < 0x20) {
                char b[8];
                snprintf(b, sizeof b, "\\u%04x", c);
                o += b;
            } else {
                o += (char)c;
            }
        }
    }
    o += '"';
}

static void dump_value(const Json &j, std::string &o, int indent, int depth) {
    auto nl = [&](int d) {
        if (indent > 0) { o += '\n'; o.append((size_t)(d * indent), ' '); }
    };
    switch (j.kind) {
    case Json::Null: o += "null"; break;
    case Json::Bool: o += j.b ? "true" : "false"; break;
    case Json::Number: {
        char b[40];
        if (std::fabs(j.num) < 9e15 && j.num == std::floor(j.num))
            snprintf(b, sizeof b, "%.0f", j.num);
        else
            snprintf(b, sizeof b, "%.9g", j.num);
        o += b;
        break;
    }
    case Json::String: dump_string(j.str, o); break;
    case Json::Array:
        o += '[';
        for (size_t i = 0; i < j.arr.size(); i++) {
            if (i) o += ',';
            nl(depth + 1);
            dump_value(j.arr[i], o, indent, depth + 1);
        }
        if (!j.arr.empty()) nl(depth);
        o += ']';
        break;
    case Json::Object: {
        o += '{';
        bool first = true;
        for (auto &kv : j.obj) {
            if (!first) o += ',';
            first = false;
            nl(depth + 1);
            dump_string(kv.first, o);
            o += indent > 0 ? ": " : ":";
            dump_value(kv.second, o, indent, depth + 1);
        }
        if (!j.obj.empty()) nl(depth);
        o += '}';
        break;
    }
    }
}

std::string Json::dump(int indent) const {
    std::string o;
    dump_value(*this, o, indent, 0);
    o += '\n';
    return o;
}

namespace {
struct Parser {
    const std::string &s;
    size_t i = 0;
    std::string err;

    void ws() { while (i < s.size() && (s[i] == ' ' || s[i] == '\n' || s[i] == '\r' || s[i] == '\t')) i++; }
    bool fail(const char *m) { if (err.empty()) err = std::string(m) + " at offset " + std::to_string(i); return false; }

    static void utf8(unsigned cp, std::string &o) {
        if (cp < 0x80) o += (char)cp;
        else if (cp < 0x800) { o += (char)(0xc0 | (cp >> 6)); o += (char)(0x80 | (cp & 0x3f)); }
        else if (cp < 0x10000) { o += (char)(0xe0 | (cp >> 12)); o += (char)(0x80 | ((cp >> 6) & 0x3f)); o += (char)(0x80 | (cp & 0x3f)); }
        else { o += (char)(0xf0 | (cp >> 18)); o += (char)(0x80 | ((cp >> 12) & 0x3f)); o += (char)(0x80 | ((cp >> 6) & 0x3f)); o += (char)(0x80 | (cp & 0x3f)); }
    }
    bool hex4(unsigned &v) {
        if (i + 4 > s.size()) return fail("short \\u escape");
        v = 0;
        for (int k = 0; k < 4; k++) {
            char c = s[i++];
            v <<= 4;
            if (c >= '0' && c <= '9') v |= c - '0';
            else if (c >= 'a' && c <= 'f') v |= c - 'a' + 10;
            else if (c >= 'A' && c <= 'F') v |= c - 'A' + 10;
            else return fail("bad hex digit");
        }
        return true;
    }
    bool string(std::string &o) {
        if (s[i] != '"') return fail("expected string");
        i++;
        while (i < s.size()) {
            char c = s[i++];
            if (c == '"') return true;
            if (c != '\\') { o += c; continue; }
            if (i >= s.size()) break;
            char e = s[i++];
            switch (e) {
            case '"': o += '"'; break;
            case '\\': o += '\\'; break;
            case '/': o += '/'; break;
            case 'b': o += '\b'; break;
            case 'f': o += '\f'; break;
            case 'n': o += '\n'; break;
            case 'r': o += '\r'; break;
            case 't': o += '\t'; break;
            case 'u': {
                unsigned cp = 0;
                if (!hex4(cp)) return false;
                if (cp >= 0xd800 && cp < 0xdc00 && i + 6 <= s.size() && s[i] == '\\' && s[i + 1] == 'u') {
                    i += 2;
                    unsigned lo = 0;
                    if (!hex4(lo)) return false;
                    cp = 0x10000 + ((cp - 0xd800) << 10) + (lo - 0xdc00);
                }
                utf8(cp, o);
                break;
            }
            default: return fail("bad escape");
            }
        }
        return fail("unterminated string");
    }
    bool value(Json &out, int depth) {
        if (depth > 64) return fail("nesting too deep");
        ws();
        if (i >= s.size()) return fail("unexpected end");
        char c = s[i];
        if (c == '{') {
            out = Json::object();
            i++;
            ws();
            if (i < s.size() && s[i] == '}') { i++; return true; }
            while (true) {
                ws();
                std::string k;
                if (i >= s.size() || !string(k)) return fail("expected key");
                ws();
                if (i >= s.size() || s[i] != ':') return fail("expected ':'");
                i++;
                Json v;
                if (!value(v, depth + 1)) return false;
                out.obj[k] = std::move(v);
                ws();
                if (i < s.size() && s[i] == ',') { i++; continue; }
                if (i < s.size() && s[i] == '}') { i++; return true; }
                return fail("expected ',' or '}'");
            }
        }
        if (c == '[') {
            out = Json::array();
            i++;
            ws();
            if (i < s.size() && s[i] == ']') { i++; return true; }
            while (true) {
                Json v;
                if (!value(v, depth + 1)) return false;
                out.arr.push_back(std::move(v));
                ws();
                if (i < s.size() && s[i] == ',') { i++; continue; }
                if (i < s.size() && s[i] == ']') { i++; return true; }
                return fail("expected ',' or ']'");
            }
        }
        if (c == '"') { out = Json(""); return string(out.str); }
        if (s.compare(i, 4, "true") == 0) { out = Json(true); i += 4; return true; }
        if (s.compare(i, 5, "false") == 0) { out = Json(false); i += 5; return true; }
        if (s.compare(i, 4, "null") == 0) { out = Json(); i += 4; return true; }
        if (c == '-' || (c >= '0' && c <= '9')) {
            const char *start = s.c_str() + i;
            char *end = nullptr;
            double v = strtod(start, &end);
            if (end == start) return fail("bad number");
            i += (size_t)(end - start);
            out = Json(v);
            return true;
        }
        return fail("unexpected character");
    }
};
}  // namespace

bool Json::parse(const std::string &text, Json &out, std::string *err) {
    Parser p{text, 0, {}};
    bool ok = p.value(out, 0);
    if (ok) {
        p.ws();
        if (p.i != text.size()) ok = p.fail("trailing characters");
    }
    if (!ok && err) *err = p.err;
    return ok;
}

}  // namespace inkcore
