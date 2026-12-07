// Level-5 の cfg.bin（表のファイル）を読む。中身はコピーせず、渡した Bytes の上で読む
// 形: [項目の数, 文字の表の位置, 長さ, 数] → 項目（名前の CRC, 値の数, 2 ビットずつの種類, 4 に揃える, 値 4 バイトずつ）
//     → 文字の表 → 16 に揃えて名前の表（CRC → "NOUN_INFO" など）
#pragma once
#include <cstdint>
#include <functional>
#include <vector>
#include "Bytes.hpp"

namespace rnd {
class CfgBin {
public:
    enum Type : uint8_t { String = 0, Int = 1, Float = 2 };
    struct Entry {
        const CfgBin *cfg;
        uint32_t crc;
        int count;
        const uint8_t *types, *values;
        Type TypeOf(int i) const { return Type((types[i / 4] >> ((i % 4) * 2)) & 3); }
        uint32_t U32(int i) const { return i < count ? RdU32(values + i * 4) : 0; }
        // 文字の値（無い・種類が違えば nullptr）。len に長さ（終わりの 0 は含まない）
        const char *Str(int i, size_t &len) const;
    };
    // 形が合わなければ false
    bool Parse(const Bytes &data);
    size_t Count() const { return _count; }
    // 名前の表での名前（無ければ ""）
    const char *KeyName(uint32_t crc) const;
    // 項目を 1 つずつ（name は名前の表での名前）
    void ForEach(const std::function<void(const char *name, const Entry &)> &fn) const;

private:
    const Bytes *_data = nullptr;
    uint32_t _strOff = 0, _strLen = 0, _count = 0;
    std::vector<std::pair<uint32_t, uint32_t>> _keys;   // CRC → 名前の位置
};
} // namespace rnd
