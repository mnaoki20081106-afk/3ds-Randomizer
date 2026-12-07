// 初代のランダマイザー（Yw1Randomizer）のテスト: make_yw1.py の fa で、詰み・壊れた値が出ないかを見る
#include <cstdio>
#include <cstring>
#include <set>
#include "Arc0.hpp"
#include "CfgDoc.hpp"
#include "Yw1Randomizer.hpp"
#include "JpNames.hpp"
#include "Search.hpp"

using namespace rnd;
struct FileSource : Source {
    FILE *f;
    explicit FileSource(const char *p) { f = std::fopen(p, "rb"); }
    ~FileSource() { if (f) std::fclose(f); }
    bool Read(uint64_t off, void *b, size_t n) override { return std::fseek(f, long(off), SEEK_SET) == 0 && std::fread(b, 1, n, f) == n; }
    uint64_t Size() override { std::fseek(f, 0, SEEK_END); return std::ftell(f); }
};
struct FileSink : Sink {
    FILE *f;
    explicit FileSink(const char *p) { f = std::fopen(p, "wb"); }
    ~FileSink() { if (f) std::fclose(f); }
    bool Write(const void *b, size_t n) override { return std::fwrite(b, 1, n, f) == n; }
    bool WriteAt(uint64_t, const void *, size_t) override { return false; }
};
struct RwFile : Source, Sink {
    FILE *f;
    explicit RwFile(const char *p) { f = std::fopen(p, "r+b"); }
    ~RwFile() { if (f) std::fclose(f); }
    bool Read(uint64_t off, void *b, size_t n) override { return std::fseek(f, long(off), SEEK_SET) == 0 && std::fread(b, 1, n, f) == n; }
    uint64_t Size() override { std::fseek(f, 0, SEEK_END); return std::ftell(f); }
    bool Write(const void *, size_t) override { return false; }
    bool WriteAt(uint64_t off, const void *b, size_t n) override { return std::fseek(f, long(off), SEEK_SET) == 0 && std::fwrite(b, 1, n, f) == n; }
};
#define CHECK(c) do { if (!(c)) { std::printf("NG: %s (line %d)\n", #c, __LINE__); return 1; } } while (0)
static bool ReadPath(Arc0 &a, const char *p, Bytes &out) { int i = a.Find(p); return i >= 0 && a.ReadFile(i, out); }
static bool Doc(Arc0 &a, const char *p, CfgDoc &d) { Bytes b; std::string e; return ReadPath(a, p, b) && d.Parse(b, e); }

static StatMode gStat = StatMode::Random;
static Options AllOn(uint32_t seed) {
    Options o;
    o.seed = seed;
    o.tribe = o.rank = o.rarity = o.attribute = Mode::Random;
    o.attack = o.technique = o.inspirit = o.soultimate = Mode::Follow;
    o.baseStat = gStat;
    o.drop = o.expCurve = o.skill = o.evolution = o.newEvolution = o.fusion = o.scaleMoney = o.scaleExp = true;
    o.bossStatPct = 50; o.staticYokai = true; o.staticLevelPct = 50; o.wild = true; o.wildLevelPct = 100;
    o.legendary = o.lockLegendary = o.legendRequirement = o.crank = o.treasure = o.shop = true;
    return o;
}

static int Run(const char *bf, const char *uf, const char *obf, const char *ouf, uint32_t seed, std::string &log) {
    std::string err;
    FileSource bs(bf), us(uf);
    Arc0 base, update;
    CHECK(base.Open(bs, err, Yw1Randomizer::KeepNames()) && update.Open(us, err, Yw1Randomizer::KeepNames()));
    FileStore store(base, &update);
    Yw1Randomizer r(store, AllOn(seed));
    if (!r.RunTables(nullptr, err)) { std::printf("NG run: %s\n", err.c_str()); return 1; }
    {
        FileSink o1(obf), o2(ouf);
        CHECK(base.Write(o1, [&](int i) { return store.ContentForBase(i); }, nullptr, err));
        CHECK(update.Write(o2, [&](int i) { return store.ContentForUpdate(i); }, nullptr, err));
    }
    {
        RwFile wb(obf), wu(ouf);
        OutFa ob, ou;
        if (!ob.Open(wb, wb, base, err) || !ou.Open(wu, wu, update, err)) { std::printf("NG outfa: %s\n", err.c_str()); return 1; }
        store.DropCache();
        store.SetOutputs(&ob, &ou);
        if (!r.RunInPlace(store, false, nullptr, err)) { std::printf("NG in place: %s\n", err.c_str()); return 1; }
    }
    log = r.Log();
    return 0;
}

int main(int, char **argv) {
    // argv: base.fa update.fa bad.fa out.base.fa out.update.fa
    std::string err;
    {
        // 形の違う版: 止まって、何も変えない
        FileSource bs(argv[3]), us(argv[2]);
        Arc0 base, update;
        CHECK(base.Open(bs, err, Yw1Randomizer::KeepNames()) && update.Open(us, err, Yw1Randomizer::KeepNames()));
        FileStore store(base, &update);
        Yw1Randomizer r(store, AllOn(1));
        CHECK(!r.RunTables(nullptr, err));
        std::printf("  形の違い: %s\n", err.c_str());
        CHECK(err.find("想定と違います") != std::string::npos);
    }
    {
        // 作った cfg は読み書きで同じバイトに戻る
        FileSource bs(argv[1]);
        Arc0 base;
        CHECK(base.Open(bs, err, Yw1Randomizer::KeepNames()));
        for (const char *p : {"data/res/character/chara_param_0.02.cfg.bin", "data/res/character/chara_base_0.04j.cfg.bin",
                              "data/res/map/t101d03/t101d03_enc_0.01.cfg.bin", "data/res/shop/shop_shpN001.cfg.bin"}) {
            Bytes b; CfgDoc d;
            CHECK(ReadPath(base, p, b) && d.Parse(b, err));
            CHECK(d.Save() == b);
        }
    }
    std::string log1, log2;
    if (Run(argv[1], argv[2], argv[4], argv[5], 777, log1)) return 1;
    std::printf("%s", log1.c_str());

    FileSource bs(argv[1]), us(argv[2]), os(argv[4]), ous(argv[5]);
    Arc0 base, update, ob, ou;
    const auto &K = Yw1Randomizer::KeepNames();
    CHECK(base.Open(bs, err, K) && update.Open(us, err, K) && ob.Open(os, err, K) && ou.Open(ous, err, K));
    CHECK(ob.FileCount() == base.FileCount() && ou.FileCount() == update.FileCount());

    // 妖怪の表
    CfgDoc param, cbase;
    CHECK(Doc(ob, "data/res/character/chara_param_0.02.cfg.bin", param) && Doc(ob, "data/res/character/chara_base_0.04j.cfg.bin", cbase));
    const auto rows = param.Children("CHARA_PARAM_INFO_BEGIN", "CHARA_PARAM_INFO");
    const auto evo = param.Children("CHARA_EVOLVE_INFO_BEGIN", "CHARA_EVOLVE_INFO");
    CHECK(rows.size() == 16);
    std::set<uint32_t> pids;
    for (size_t i : rows) { CHECK(param.ents[i].vals.size() == 51); pids.insert(param.ents[i].vals[0]); }
    size_t b, e;
    CHECK(param.Block("CHARA_EVOLVE_INFO_BEGIN", b, e) && param.ents[b].vals[0] == evo.size());
    std::set<int> usedOffsets;
    for (size_t i : rows) {
        const CfgDoc::Ent &p = param.ents[i];
        const int off = p.I(48);
        CHECK(off == -1 || (off >= 0 && size_t(off) < evo.size()));   // 進化の番号が表の外を指さない
        if (off >= 0) { CHECK(usedOffsets.insert(off).second); CHECK(pids.count(param.ents[evo[off]].vals[1])); CHECK(param.ents[evo[off]].I(0) >= 1 && param.ents[evo[off]].I(0) <= 99); }
        const int tribe = p.I(2);
        CHECK(tribe >= 0 && tribe <= 9);
        for (int a = 18; a < 24; a++) {
            // 属性: 0.1〜2.2。整数で書けない値（0.5 など）は欄が小数になっている（整数の欄に書くと 0 になる）
            CHECK(p.F(a) > 0.05f && p.F(a) < 2.5f);
            if (p.F(a) != float(int(p.F(a)))) CHECK(param.ents[i].types[a] == 2);
        }
        if (p.vals[0] == 0x10002u) CHECK(p.vals[31] == 0x3FFFFu);   // 大事なもののドロップは変えない
        if (p.vals[0] == 0x10003u) CHECK(p.F(10) + p.F(12) + p.F(14) + p.F(16) > 0.f);   // 行動の割合が全部 0 だったのを直す
        if (p.vals[0] == 0x10000u + 12) CHECK(p.vals[27] == 0x13345632u);   // 元のレジェンドは仲間にできる
    }
    CHECK(usedOffsets.size() == evo.size());
    for (size_t i : cbase.Children("CHARA_BASE_YOKAI_INFO_BEGIN", "CHARA_BASE_YOKAI_INFO")) {
        const CfgDoc::Ent &c = cbase.ents[i];
        CHECK(c.I(11) >= 0 && c.I(11) <= 5);
        if (c.vals[0] == 0x871F067Cu) CHECK(c.I(11) == 0);   // 詰み防止（合体のクエスト）
    }
    // レジェンド・固定妖怪・ガシャ
    CfgDoc legend, cenc, cap;
    CHECK(Doc(ob, "data/res/legend/legend_config_0.01.cfg.bin", legend) && Doc(ob, "data/res/battle/common_enc_0.01.cfg.bin", cenc) &&
          Doc(ob, "data/res/capsule/capsule_config_0.01.cfg.bin", cap));
    for (size_t i : legend.Children("LEGEND_DATA_CONFIG_BEGIN", "LEGEND_DATA_CONFIG")) {
        CHECK(pids.count(legend.ents[i].vals[1]));
        for (int s = 0; s < 8; s++) CHECK(pids.count(legend.ents[i].vals[2 + s * 2]));
    }
    // 固定妖怪の表は更新データの方
    for (size_t i : cenc.Children("ENCOUNT_CHARA_BEGIN", "ENCOUNT_CHARA")) CHECK(pids.count(cenc.ents[i].vals[0]));
    const auto caps = cap.Children("CAPSULE_CONFIG_INFO_BEGIN", "CAPSULE_CONFIG_INFO");
    CHECK(caps.size() == 3 && pids.count(cap.ents[caps[0]].vals[2]) && cap.ents[caps[2]].vals[2] == 0x3FFFFu);
    // マップ（その場で書き換え。大きさは同じ）
    Bytes before, after;
    for (const char *p : {"data/res/map/t101d01/t101d01_enc_0.01.cfg.bin", "data/res/map/t101d03/t101d03_enc_0.01.cfg.bin",
                          "data/res/map/t101d01/t101d01_tbox.cfg.bin", "data/res/shop/shop_shpN001.cfg.bin", "data/res/shop/shop_shpN007_0.01.cfg.bin"}) {
        CHECK(ReadPath(base, p, before) && ReadPath(ob, p, after) && before.size() == after.size());
    }
    CHECK(ReadPath(update, "data/res/map/t102g00/t102g00_enc_0.01.cfg.bin", before) && ReadPath(ou, "data/res/map/t102g00/t102g00_enc_0.01.cfg.bin", after));
    CHECK(before.size() == after.size() && before != after);
    CfgDoc m1, m3, m2, tb, s1, s7;
    CHECK(Doc(ob, "data/res/map/t101d01/t101d01_enc_0.01.cfg.bin", m1) && Doc(ob, "data/res/map/t101d03/t101d03_enc_0.01.cfg.bin", m3) &&
          Doc(ou, "data/res/map/t102g00/t102g00_enc_0.01.cfg.bin", m2) && Doc(ob, "data/res/map/t101d01/t101d01_tbox.cfg.bin", tb) &&
          Doc(ob, "data/res/shop/shop_shpN001.cfg.bin", s1) && Doc(ob, "data/res/shop/shop_shpN007_0.01.cfg.bin", s7));
    for (CfgDoc *m : {&m1, &m3, &m2})
        for (size_t i : m->Children("ENCOUNT_CHARA_BEGIN", "ENCOUNT_CHARA")) {
            CHECK(pids.count(m->ents[i].vals[0]) || m->ents[i].vals[0] == 0xAEACEBD9u);
            CHECK(m->ents[i].I(1) == 20);   // レベル 100% 増し
        }
    const auto r3 = m3.Children("ENCOUNT_CHARA_BEGIN", "ENCOUNT_CHARA");
    for (int k : {0, 3, 6, 7}) CHECK(m3.ents[r3[k]].vals[0] == 0xAEACEBD9u);   // 詰み防止（合体のクエスト）
    const auto r1 = m1.Children("ENCOUNT_CHARA_BEGIN", "ENCOUNT_CHARA");
    CHECK(m1.ents[r1[2]].vals[0] == 0x910D0C8Du);   // 固定妖怪の欄には固定妖怪（1 体だけなので同じ）
    const auto tr = tb.Children("ITABLE_DATA_MORE_BEGIN", "ITABLE_DATA_MORE");
    CHECK(tr.size() == 2 && tb.ents[tr[1]].vals[0] == 0x3FFFFu);   // 大事なものは変えない
    const auto sr = s1.Children("SHOP_CONFIG_INFO_BEGIN", "SHOP_CONFIG_INFO");
    CHECK(sr.size() == 3 && s1.ents[sr[2]].vals[1] == 0x3FFFFu);
    for (int k = 0; k < 2; k++) {
        const uint32_t it = s1.ents[sr[k]].vals[1];
        CHECK(it >= 0x30000u && it <= 0x30004u);   // 買えるもの（0x30005 は値段 0）
        CHECK(s1.ents[sr[k]].I(2) == (it <= 0x30002u ? 100 * int(it - 0x30000u + 1) : 30));
    }
    const auto s7r = s7.Children("SHOP_CONFIG_INFO_BEGIN", "SHOP_CONFIG_INFO");
    CHECK(s7.ents[s7r[0]].vals[1] == 0x389FE8FCu && s7.ents[s7r[0]].I(2) == 100);   // 詰み防止（コイのクエスト）
    CHECK(ReadPath(base, "data/res/other.bin", before) && ReadPath(ob, "data/res/other.bin", after) && before == after);

    // 日本語の名前・検索（真打と同じ形）: 書き出した fa から読む
    {
        FileStore store(ob, nullptr);
        std::vector<YokaiInfo> info;
        CHECK(LoadYokaiInfo(store, info, err, GameKind::YW1));
        bool jpYokai = false, jpCmd = false, jpSkill = false, jpItem = false, boss = false;
        for (const YokaiInfo &y : info) {
            jpYokai |= y.name.find("妖怪") == 0;   // ふりがなの印は外れる
            jpCmd |= y.attack.find("わざ") == 0;
            jpSkill |= y.skill.find("スキル") == 0;
            jpItem |= y.drop[0].find("アイテム") == 0 || y.drop[0] == "だいじなもの";
            boss |= y.tribe == 10;
            CHECK(y.tribe >= 1 && y.tribe <= 10 && y.tribe != 9);   // 初代に「かいま」は無い
        }
        std::printf("  検索: %u 体 / 例 %s %s %s %s\n", unsigned(info.size()), info[0].name.c_str(), info[0].attack.c_str(), info[0].skill.c_str(), info[0].drop[0].c_str());
        CHECK(jpYokai && jpCmd && jpSkill && jpItem);
        // 検索用ファイル
        struct Mem : Sink {
            std::string s;
            bool Write(const void *b, size_t n) override { s.append((const char *)b, n); return true; }
            bool WriteAt(uint64_t, const void *, size_t) override { return false; }
        } mem;
        size_t count = 0;
        FileStore store2(ob, nullptr);
        CHECK(BuildIndex(store2, "key", mem, count, err, GameKind::YW1) && count == info.size());
        CHECK(mem.s.compare(0, 14, "YW2SEARCH2\tkey") == 0);   // 日本語の名前が全部読めた（names=en が付かない）
        YokaiInfo back;
        const size_t nl = mem.s.find('\n');
        CHECK(ParseIndexLine(mem.s.substr(nl + 1, mem.s.find('\n', nl + 1) - nl - 1), back) && back.name == info[0].name);
    }
    // 999ダメージバグを直す: 小数の中身なのに整数の欄（ほかのランダマイザーの fa）を小数の欄に。元のゲームの形はそのまま
    {
        Bytes pb;
        CHECK(ReadPath(base, "data/res/character/chara_param_0.02.cfg.bin", pb));
        const size_t size = pb.size();
        CHECK(Yw1Randomizer::FixAttributeTypes(pb) == 0);   // 元の形（整数 1・小数 0.5）は直す所が無い
        CfgDoc d;
        CHECK(d.Parse(pb, err));
        auto rows = d.Children("CHARA_PARAM_INFO_BEGIN", "CHARA_PARAM_INFO");
        float half = 0.5f, one = 1.0f;
        std::memcpy(&d.ents[rows[0]].vals[18], &half, 4); d.ents[rows[0]].types[18] = 1;   // 小数の中身・整数の欄（999 ダメージ）
        d.ents[rows[1]].vals[19] = 1; d.ents[rows[1]].types[19] = 2;                       // 整数の中身・小数の欄
        std::memcpy(&d.ents[rows[2]].vals[20], &one, 4); d.ents[rows[2]].types[20] = 2;    // 小数の 1.0（そのまま）
        pb = d.Save();
        CHECK(Yw1Randomizer::FixAttributeTypes(pb) == 2 && pb.size() == size);
        CHECK(d.Parse(pb, err));
        CHECK(d.ents[rows[0]].types[18] == 2 && d.ents[rows[0]].F(18) == 0.5f);
        CHECK(d.ents[rows[1]].types[19] == 1 && d.ents[rows[1]].F(19) == 1.0f);
        CHECK(d.ents[rows[2]].types[20] == 2 && d.ents[rows[2]].F(20) == 1.0f);
        CHECK(Yw1Randomizer::FixAttributeTypes(pb) == 0);
    }
    // 保存・復元で使う一覧（ランダム化が書き換えるファイル）
    {
        FileStore store(base, &update);
        Yw1Randomizer::MarkTouched(store);
        CHECK(store.Tables().size() == 6);
        CHECK(store.InPlaceFiles().size() == 6);   // 野生 3・宝箱 1・ショップ 2
    }
    // 同じシードなら同じ結果
    if (Run(argv[1], argv[2], argv[4], argv[5], 777, log2)) return 1;
    CHECK(log1 == log2);
    // いろいろなシードで落ちない・表の外を指さない
    for (uint32_t s = 1; s <= 200; s++) {
        gStat = s % 3 == 0 ? StatMode::RankBased : s % 3 == 1 ? StatMode::Random : StatMode::Shuffle;   // ランク準拠も
        std::string l;
        if (Run(argv[1], argv[2], argv[4], argv[5], s, l)) { std::printf("seed %u\n", s); return 1; }
    }
    std::printf("yw1 OK\n");
    return 0;
}
