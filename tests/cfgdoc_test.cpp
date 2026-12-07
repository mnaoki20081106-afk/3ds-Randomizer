// CfgDoc: 読んで書き出すと同じ中身に戻るか・子の入れ替え・値の数の確かめ
#include <cstdio>
#include <algorithm>
#include <cstring>
#include "CfgDoc.hpp"
#include "CfgBin.hpp"
using namespace rnd;
#define CHECK(c) do { if (!(c)) { std::printf("NG: %s (line %d)\n", #c, __LINE__); return 1; } } while (0)

// テスト用の cfg.bin を作る（文字の表・名前の表つき）
struct Maker {
    Bytes body, strs;
    std::vector<std::string> keys;
    uint32_t n = 0;
    void Add(const char *name, std::vector<std::pair<int, uint32_t>> vals) {
        if (std::find(keys.begin(), keys.end(), name) == keys.end()) keys.push_back(name);
        size_t at = body.size();
        body.resize(at + 5);
        WrU32(body.data() + at, NameCrc(name));
        body[at + 4] = uint8_t(vals.size());
        for (size_t k = 0; k < (vals.size() + 3) / 4; k++) {
            uint8_t t = 0;
            for (size_t j = k * 4; j < vals.size() && j < k * 4 + 4; j++) t |= uint8_t(vals[j].first << ((j % 4) * 2));
            body.push_back(t);
        }
        while (body.size() % 4) body.push_back(0xFF);
        for (auto &v : vals) { size_t q = body.size(); body.resize(q + 4); WrU32(body.data() + q, v.second); }
        n++;
    }
    uint32_t Str(const char *s) { uint32_t o = uint32_t(strs.size()); strs.insert(strs.end(), s, s + std::strlen(s) + 1); return o; }
    Bytes Build() {
        Bytes out(16);
        out.insert(out.end(), body.begin(), body.end());
        while (out.size() % 16) out.push_back(0xFF);
        WrU32(out.data(), n); WrU32(out.data() + 4, uint32_t(out.size())); WrU32(out.data() + 8, uint32_t(strs.size())); WrU32(out.data() + 12, 2);
        out.insert(out.end(), strs.begin(), strs.end());
        while (out.size() % 16) out.push_back(0xFF);
        Bytes kt, kn;
        for (auto &k : keys) {
            size_t q = kt.size(); kt.resize(q + 8); WrU32(kt.data() + q, NameCrc(k.c_str())); WrU32(kt.data() + q + 4, uint32_t(kn.size()));
            kn.insert(kn.end(), k.begin(), k.end()); kn.push_back(0);
        }
        size_t q = out.size(); out.resize(q + 16);
        WrU32(out.data() + q, 0); WrU32(out.data() + q + 4, uint32_t(keys.size())); WrU32(out.data() + q + 8, uint32_t(16 + kt.size())); WrU32(out.data() + q + 12, uint32_t(kn.size()));
        out.insert(out.end(), kt.begin(), kt.end()); out.insert(out.end(), kn.begin(), kn.end());
        return out;
    }
};

int main() {
    Maker m;
    uint32_t a = m.Str("abc"), b = m.Str("日本");
    m.Add("HEAD", {{0, a}, {1, 5}});
    m.Add("CHARA_PARAM_INFO_BEGIN", {{1, 3}});
    for (int i = 0; i < 3; i++) { float f = 1.5f * i; uint32_t fb; std::memcpy(&fb, &f, 4); m.Add("CHARA_PARAM_INFO", {{1, uint32_t(100 + i)}, {2, fb}, {0, b}, {1, 7}, {1, 8}}); }
    m.Add("CHARA_PARAM_INFO_END", {});
    m.Add("CHARA_EVOLVE_INFO_BEGIN", {{1, 1}});
    m.Add("CHARA_EVOLVE_INFO", {{1, 10}, {1, 20}});
    m.Add("CHARA_EVOLVE_INFO_END", {});
    const Bytes src = m.Build();

    std::string err;
    CfgDoc d;
    CHECK(d.Parse(src, err));
    CHECK(d.ents.size() == 9);
    CHECK(d.Save() == src);   // そのまま書き出すと同じ（そろえは 0xFF）
    auto ch = d.Children("CHARA_PARAM_INFO_BEGIN", "CHARA_PARAM_INFO");
    CHECK(ch.size() == 3 && d.ents[ch[2]].I(0) == 102 && d.ents[ch[2]].F(1) == 3.0f);
    CHECK(d.CheckChildren("CHARA_PARAM_INFO_BEGIN", "CHARA_PARAM_INFO", 5, err));
    CHECK(!d.CheckChildren("CHARA_PARAM_INFO_BEGIN", "CHARA_PARAM_INFO", 6, err) && !err.empty());
    // 小数の欄に整数を入れても小数のまま
    d.ents[ch[0]].SetI(1, 4);
    CHECK(d.ents[ch[0]].types[1] == 2 && d.ents[ch[0]].F(1) == 4.0f);

    // 子を 4 つに増やす（種類は元の子から写す）
    std::vector<CfgDoc::Ent> nu;
    for (int i = 0; i < 4; i++) { CfgDoc::Ent e; e.vals = {uint32_t(200 + i), 0, d.ents[ch[0]].vals[2], 1, 2}; nu.push_back(e); }
    CHECK(d.ReplaceChildren("CHARA_PARAM_INFO_BEGIN", "CHARA_PARAM_INFO", nu));
    const Bytes out = d.Save();
    CfgDoc d2;
    CHECK(d2.Parse(out, err));
    auto ch2 = d2.Children("CHARA_PARAM_INFO_BEGIN", "CHARA_PARAM_INFO");
    CHECK(ch2.size() == 4 && d2.ents[ch2[3]].I(0) == 203 && d2.ents[ch2[3]].types[1] == 2);
    size_t bb, ee;
    CHECK(d2.Block("CHARA_PARAM_INFO_BEGIN", bb, ee) && d2.ents[bb].I(0) == 4);
    CHECK(d2.Children("CHARA_EVOLVE_INFO_BEGIN", "CHARA_EVOLVE_INFO").size() == 1);
    // 前からある読み方（CfgBin）でも読める: 文字・名前の表が合っている
    CfgBin c;
    CHECK(c.Parse(out));
    int seen = 0;
    c.ForEach([&](const char *name, const CfgBin::Entry &e) {
        if (std::strcmp(name, "CHARA_PARAM_INFO") == 0) { size_t len; const char *s = e.Str(2, len); if (s && len == std::strlen("日本") && !std::memcmp(s, "日本", len)) seen++; }
    });
    CHECK(seen == 4);
    // 減らす・0 にする
    CHECK(d2.ReplaceChildren("CHARA_EVOLVE_INFO_BEGIN", "CHARA_EVOLVE_INFO", {}));
    CHECK(d2.Children("CHARA_EVOLVE_INFO_BEGIN", "CHARA_EVOLVE_INFO").empty());
    CfgDoc d3;
    CHECK(d3.Parse(d2.Save(), err) && d3.ents.size() == 9);
    std::printf("OK cfgdoc\n");
    return 0;
}
