// Export: vector PDF (whole notebook), SVG and PNG (one page).
#pragma once
#include <string>

#include "inkcore/model.h"
#include "inkcore/render.h"

namespace inkcore {

constexpr float kPageDpi = 226.0f;  // InkPad One screen; page units are its pixels

std::string export_pdf(const Notebook &nb, bool with_template = true);
std::string export_svg(const Page &p, bool with_template = true);
std::string encode_png(const GrayImage &img);  // 8-bit greyscale, no external zlib

}  // namespace inkcore
