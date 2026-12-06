// Notebook storage: one folder per notebook.
//
//   <folder>/notebook.json      manifest: title, page order, templates, layers
//   <folder>/pages/<id>.ink     strokes of one page (binary, little endian)
//
// One file per page keeps sync conflicts (Syncthing) local to a page, and lets
// the app save only the page that changed. Writes are atomic (temp + rename).
#pragma once
#include <string>

#include "inkcore/model.h"

namespace inkcore {

bool save_notebook(const Notebook &nb, const std::string &folder, std::string *err = nullptr);
bool save_manifest(const Notebook &nb, const std::string &folder, std::string *err = nullptr);
bool save_page(const Page &p, const std::string &folder, std::string *err = nullptr);
bool load_notebook(const std::string &folder, Notebook &out, std::string *err = nullptr);

// Page file encoding, exposed for tests and tools.
std::string encode_page_strokes(const Page &p);
bool decode_page_strokes(const std::string &data, Page &p, std::string *err = nullptr);

}  // namespace inkcore
