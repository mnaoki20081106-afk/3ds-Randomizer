// リトルエンディアンの読み書きと、元の exe の BinaryDataReader.SeekOf と同じ検索
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

namespace rnd {
using Bytes = std::vector<uint8_t>;

// 大きな確保の前に空きを確かめる関数（3DS ではプラグインのヒープを見る。PC では設定しない＝いつでも OK）。
// 足りないときに std::vector が確保に失敗すると、プラグインごと落ちるため
using MemoryCheck = bool (*)(size_t bytes);
inline MemoryCheck &MemCheck() { static MemoryCheck f = nullptr; return f; }
inline bool Room(size_t bytes) { return !MemCheck() || MemCheck()(bytes); }
// Level-5 圧縮の先頭 4 バイトにある、展開後の大きさ
inline uint32_t Level5Size(const uint8_t *p) { return (p[0] >> 3) | (p[1] << 5) | (p[2] << 13) | (uint32_t(p[3]) << 21); }

inline uint32_t RdU32(const uint8_t *p) { return p[0] | (p[1] << 8) | (p[2] << 16) | (uint32_t(p[3]) << 24); }
inline uint16_t RdU16(const uint8_t *p) { return uint16_t(p[0] | (p[1] << 8)); }
inline int32_t RdI32(const uint8_t *p) { return int32_t(RdU32(p)); }
inline void WrU32(uint8_t *p, uint32_t v) { p[0] = uint8_t(v); p[1] = uint8_t(v >> 8); p[2] = uint8_t(v >> 16); p[3] = uint8_t(v >> 24); }
inline void WrU16(uint8_t *p, uint16_t v) { p[0] = uint8_t(v); p[1] = uint8_t(v >> 8); }

inline uint32_t RdU32(const Bytes &b, size_t off) { return off + 4 <= b.size() ? RdU32(b.data() + off) : 0; }
inline void WrU32(Bytes &b, size_t off, uint32_t v) { if (off + 4 <= b.size()) WrU32(b.data() + off, v); }

// start から 4 バイトおきに value を探す（SeekOf<uint>(value, start) と同じ）。無ければ -1
inline long FindU32(const Bytes &b, uint32_t value, size_t start = 16) {
    for (size_t off = start; off + 4 <= b.size(); off += 4)
        if (RdU32(b.data() + off) == value) return long(off);
    return -1;
}

// 書き込み用（MemoryStream + BinaryDataWriter の代わり）
class Writer {
public:
    Bytes data;
    void U32(uint32_t v) { size_t n = data.size(); data.resize(n + 4); WrU32(data.data() + n, v); }
    void I32(int32_t v) { U32(uint32_t(v)); }
    void Raw(const uint8_t *p, size_t n) { data.insert(data.end(), p, p + n); }
    void Raw(const Bytes &b, size_t off, size_t n) { Raw(b.data() + off, n); }
    // BinaryDataWriter.WriteAlignment() は 16 バイト境界・0 埋め
    void Align(size_t a = 16) { while (data.size() % a) data.push_back(0); }
    size_t Size() const { return data.size(); }
};
} // namespace rnd
