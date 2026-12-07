// Level-5 の cfg.bin を項目ごとに読み、書き換えて書き出す（YKWrandomizer の CfgBin / Entry の ReplaceEntry・ToClass と同じことをする）。
// 項目は平らな並びで持つ。XXX_BEGIN（_BEG / _START）〜 XXX_END の間にある、名前が child の項目を「子」として扱う。
// 文字の表と名前の表は元のまま残す（書き換えるのは値だけ。新しい名前は足せない）。
// 値の種類（文字・整数・小数）は元の項目のまま持つ: 新しく足す項目は、同じ名前の項目の種類を写す
#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include "Bytes.hpp"

namespace rnd {
uint32_t NameCrc(const char *s);

class CfgDoc {
public:
    struct Ent {
        uint32_t crc = 0;
        std::vector<uint8_t> types;   // 0 文字 / 1 整数 / 2 小数（値ごと）
        std::vector<uint32_t> vals;
        int I(size_t i) const { return i < vals.size() ? int32_t(vals[i]) : 0; }
        float F(size_t i) const;
        // 種類は変えない（小数の欄に整数を入れる時も、小数のビットで書く）
        void SetI(size_t i, int v);
        void SetF(size_t i, float v);
        // 欄の種類ごと書く: 整数の欄に整数で書けない値（0.5 など）を書く時は、欄を小数にする（初代の chara_param は妖怪ごとに整数・小数が混ざる）
        void SetNum(size_t i, float v);
        // 値は元の種類のまま読む（小数の欄は小数→整数に丸めない。そのままのビット）
        uint32_t Raw(size_t i) const { return i < vals.size() ? vals[i] : 0; }
    };

    bool Parse(const Bytes &data, std::string &error);
    Bytes Save() const;

    // 名前が beginName の項目（最初のもの）と、それを閉じる END の位置。無ければ false
    bool Block(const char *beginName, size_t &begin, size_t &end) const;
    // BEGIN〜END の中の、名前が child の項目の位置（並び順）
    std::vector<size_t> Children(const char *beginName, const char *child) const;
    // 子の値の数がすべて want か（日本版の形が YKWrandomizer の想定と同じか確かめる）。違えば error に理由
    bool CheckChildren(const char *beginName, const char *child, size_t want, std::string &error) const;
    // 子を entries に入れ替える（元の子の最初の位置に。無ければ END の前）。BEGIN の 1 つ目の値を数に。
    // entries の crc・種類が空なら、元の子から写す（元の子が無ければ false）
    bool ReplaceChildren(const char *beginName, const char *child, std::vector<Ent> entries);

    std::vector<Ent> ents;

private:
    Bytes _tail;          // 文字の表から最後まで（そのまま書き戻す）
    uint32_t _strLen = 0, _strCount = 0;
};
} // namespace rnd
