// 生の deflate を展開する小さな実装（zlib の puff.c と同じ考え方）。ライブラリに頼らないため
#pragma once
#include <cstddef>
#include <cstdint>
#include <vector>

namespace rnd {
// in の deflate データを展開して out の後ろに足す。壊れていれば false
bool Inflate(const uint8_t *in, size_t len, std::vector<uint8_t> &out);
}
