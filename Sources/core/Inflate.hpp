// 生の deflate を展開する小さな実装（zlib の puff.c と同じ考え方）。ライブラリに頼らないため
#pragma once
#include <cstddef>
#include <cstdint>
#include <vector>
#include "Stream.hpp"

namespace rnd {
// in の deflate データを展開して out の後ろに足す。壊れていれば false
bool Inflate(const uint8_t *in, size_t len, std::vector<uint8_t> &out);

// 全体を配列に持たずに展開する先。直前 32 KB を Back で引ければよい
struct InflateOut {
    virtual void Put(uint8_t b) = 0;
    virtual size_t Size() const = 0;               // これまでに出した大きさ
    virtual uint8_t Back(size_t dist) const = 0;   // dist バイト前（1..32768、Size 以下）
    virtual ~InflateOut() = default;
};
bool InflateStream(const uint8_t *in, size_t len, InflateOut &out);
// 同じことを、src の off から len バイトを 16KB ずつ読みながら行う（圧縮分をメモリに置かない）
bool InflateStream(Source &src, uint64_t off, size_t len, InflateOut &out);
}
