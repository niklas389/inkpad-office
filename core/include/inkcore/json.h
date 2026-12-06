// Minimal JSON value, parser and writer (objects, arrays, strings, numbers,
// booleans, null). Enough for notebook manifests; no external dependency.
#pragma once
#include <map>
#include <string>
#include <vector>

namespace inkcore {

struct Json {
    enum Kind { Null, Bool, Number, String, Array, Object } kind = Null;
    bool b = false;
    double num = 0;
    std::string str;
    std::vector<Json> arr;
    std::map<std::string, Json> obj;

    Json() = default;
    Json(bool v) : kind(Bool), b(v) {}
    Json(double v) : kind(Number), num(v) {}
    Json(int v) : kind(Number), num(v) {}
    Json(long long v) : kind(Number), num((double)v) {}
    Json(long v) : kind(Number), num((double)v) {}
    Json(const char *v) : kind(String), str(v) {}
    Json(const std::string &v) : kind(String), str(v) {}
    static Json array() { Json j; j.kind = Array; return j; }
    static Json object() { Json j; j.kind = Object; return j; }

    const Json &operator[](const std::string &k) const;  // Null if missing
    Json &set(const std::string &k, Json v) { kind = Object; obj[k] = std::move(v); return *this; }
    Json &push(Json v) { kind = Array; arr.push_back(std::move(v)); return *this; }

    std::string as_string(const std::string &def = "") const { return kind == String ? str : def; }
    double as_number(double def = 0) const { return kind == Number ? num : def; }
    bool as_bool(bool def = false) const { return kind == Bool ? b : def; }

    std::string dump(int indent = 1) const;
    static bool parse(const std::string &text, Json &out, std::string *err = nullptr);
};

}  // namespace inkcore
