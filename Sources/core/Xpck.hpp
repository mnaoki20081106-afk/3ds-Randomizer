// Level-5 の XPCK（マップの .pck）。中のファイルを探して、その場で書き換える（大きさは変えない。元の exe の XPCK.Save と同じ）
#pragma once
#include <functional>
#include <string>
#include "Bytes.hpp"

namespace rnd {
struct XpckEntry {
    size_t offset = 0;   // pck の先頭から
    size_t size = 0;
};

// name のファイルを探す。見つかれば true
bool XpckFind(const Bytes &pck, const std::string &name, XpckEntry &entry);
// 同じだが、pck 全体を読まずに read(位置, 先, 大きさ) で表だけを読む（大きさ size の pck）
bool XpckFind(const std::function<bool(size_t, void *, size_t)> &read, size_t size, const std::string &name, XpckEntry &entry);
// 中のファイルを全部（名前と位置。位置が範囲外なら offset = SIZE_MAX）。fn が false で止める。形が違えば false
bool XpckList(const std::function<bool(size_t, void *, size_t)> &read, size_t size,
              const std::function<bool(const std::string &, const XpckEntry &)> &fn);
} // namespace rnd
