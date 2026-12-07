// Level-5 の圧縮（先頭 4 バイト: 下位 3 ビット=方式、残り=展開後の大きさ）の展開
#pragma once
#include <functional>
#include "Bytes.hpp"
#include "Stream.hpp"

namespace rnd {
// 展開に失敗したら false
bool Level5Decompress(const uint8_t *data, size_t size, Bytes &out);
// 全体をメモリに持たずに展開する（後ろ 64 KB だけ持つ）。展開したものを先頭から順に sink に渡す。
// 渡す中身と成否は Level5Decompress と同じ
bool Level5DecompressStream(const uint8_t *data, size_t size, const std::function<void(const uint8_t *, size_t)> &sink);
// 同じことを、圧縮されたものを fa（src の off から n バイト）から 16KB ずつ読みながら行う（全体をメモリに置かない）。
// 全方式（zlib も）。使うメモリは 64KB + 16KB ほどで、表の大きさによらない
bool Level5StreamFromSource(Source &src, uint64_t off, uint64_t n, const std::function<void(const uint8_t *, size_t)> &sink);
// 無圧縮（方式 0）で包む
Bytes Level5WrapNone(const Bytes &raw);
} // namespace rnd
