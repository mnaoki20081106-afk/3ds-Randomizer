// PC 用テスト: 偽の本体・更新データ fa を全部の項目でランダム化して書き出し、中身を確かめる
#include <cstdio>
#include <cctype>
#include <cstring>
#include "Arc0.hpp"
#include "Yw2Randomizer.hpp"
#include "SaveSlot.hpp"
#include "Search.hpp"
#include "JpNames.hpp"
#include "Sjis.hpp"
#include <set>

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
// 書き出した fa をその場で書き換える用（読み書き）。書いた回数を数える（失敗したリストアが何も書いていないかを見る）
static long gFaWrites = 0;
struct RwFile : Source, Sink {
    FILE *f;
    explicit RwFile(const char *p) { f = std::fopen(p, "r+b"); }
    ~RwFile() { if (f) std::fclose(f); }
    bool Read(uint64_t off, void *b, size_t n) override { return std::fseek(f, long(off), SEEK_SET) == 0 && std::fread(b, 1, n, f) == n; }
    uint64_t Size() override { std::fseek(f, 0, SEEK_END); return std::ftell(f); }
    bool Write(const void *, size_t) override { return false; }
    bool WriteAt(uint64_t off, const void *b, size_t n) override { gFaWrites++; return std::fseek(f, long(off), SEEK_SET) == 0 && std::fwrite(b, 1, n, f) == n; }
};
#define CHECK(c) do { if (!(c)) { std::printf("NG: %s (line %d)\n", #c, __LINE__); return 1; } } while (0)

static std::string Lower(std::string s) { for (char &c : s) c = char(std::tolower((unsigned char)c)); return s; }
static bool ReadPath(Arc0 &a, const char *p, Bytes &out) { int i = a.Find(p); return i >= 0 && a.ReadFile(i, out); }

// 保存ファイルのテスト用
struct MemSource : Source {
    const Bytes &b;
    explicit MemSource(const Bytes &x) : b(x) {}
    bool Read(uint64_t off, void *buf, size_t n) override {
        if (off > b.size() || n > b.size() - off) return false;
        if (n) std::memcpy(buf, b.data() + off, n);
        return true;
    }
    uint64_t Size() override { return b.size(); }
};
struct MemSink : Sink {
    Bytes &b;
    explicit MemSink(Bytes &x) : b(x) {}
    bool Write(const void *p, size_t n) override { b.insert(b.end(), (const uint8_t *)p, (const uint8_t *)p + n); return true; }
    bool WriteAt(uint64_t, const void *, size_t) override { return false; }
};
static uint32_t TestCrc(const uint8_t *p, size_t n) {
    uint32_t c = 0xFFFFFFFFu;
    for (size_t i = 0; i < n; i++) { c ^= p[i]; for (int k = 0; k < 8; k++) c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1; }
    return ~c;
}
static Bytes FileBytes(const std::string &p) {
    Bytes v;
    FILE *f = std::fopen(p.c_str(), "rb");
    if (!f) return v;
    std::fseek(f, 0, SEEK_END); v.resize(std::ftell(f)); std::fseek(f, 0, SEEK_SET);
    if (!v.empty() && std::fread(v.data(), 1, v.size(), f) != v.size()) v.clear();
    std::fclose(f);
    return v;
}
// 保存ファイルの中身（テストでは自分で読み書きして形を確かめる）
struct SavRun { uint32_t off; Bytes data; bool operator==(const SavRun &o) const { return off == o.off && data == o.data; } };
struct SavEnt { std::string path; uint8_t kind = 0; uint32_t size = 0; Bytes data; std::vector<SavRun> runs; };
struct Sav { std::string header; std::vector<SavEnt> ents; bool hasCrc = false; };
static bool ParseSav(const Bytes &s, Sav &out) {
    size_t p = 0;
    auto need = [&](size_t n) { return n <= s.size() - p; };
    auto u32 = [&](uint32_t &v) { if (!need(4)) return false; v = RdU32(s.data() + p); p += 4; return true; };
    auto u16 = [&](uint16_t &v) { if (!need(2)) return false; v = uint16_t(s[p] | s[p + 1] << 8); p += 2; return true; };
    if (!need(8) || std::memcmp(s.data(), "YW2RSAV1", 8) != 0) return false;
    p = 8;
    uint32_t hl = 0;
    if (!u32(hl) || !need(hl)) return false;
    out.header.assign((const char *)s.data() + p, hl); p += hl;
    for (;;) {
        uint16_t len = 0;
        if (!u16(len)) return false;
        if (!len) break;
        SavEnt e;
        if (!need(len + 1u)) return false;
        e.path.assign((const char *)s.data() + p, len); p += len;
        e.kind = s[p++];
        if (!u32(e.size)) return false;
        if (e.kind == 0) {
            if (!need(e.size)) return false;
            e.data.assign(s.begin() + p, s.begin() + p + e.size); p += e.size;
        } else {
            for (;;) {
                uint32_t off = 0, n = 0;
                if (!u32(off)) return false;
                if (off == 0xFFFFFFFFu) break;
                if (!u32(n) || !need(n)) return false;
                e.runs.push_back({off, Bytes(s.begin() + p, s.begin() + p + n)}); p += n;
            }
        }
        out.ents.push_back(std::move(e));
    }
    if (!need(4) || std::memcmp(s.data() + p, "END!", 4) != 0) return false;
    p += 4;
    if (p == s.size()) { out.hasCrc = false; return true; }
    out.hasCrc = true;
    return p + 4 == s.size() && RdU32(s.data() + p) == TestCrc(s.data(), p);
}
static Bytes BuildSav(const Sav &v, bool crc = true) {
    Bytes s;
    auto put = [&](const void *d, size_t n) { s.insert(s.end(), (const uint8_t *)d, (const uint8_t *)d + n); };
    auto u32 = [&](uint32_t x) { uint8_t b[4] = {uint8_t(x), uint8_t(x >> 8), uint8_t(x >> 16), uint8_t(x >> 24)}; put(b, 4); };
    auto u16 = [&](uint16_t x) { uint8_t b[2] = {uint8_t(x), uint8_t(x >> 8)}; put(b, 2); };
    put("YW2RSAV1", 8); u32(uint32_t(v.header.size())); put(v.header.data(), v.header.size());
    for (const SavEnt &e : v.ents) {
        u16(uint16_t(e.path.size())); put(e.path.data(), e.path.size()); put(&e.kind, 1); u32(e.size);
        if (e.kind == 0) put(e.data.data(), e.data.size());
        else { for (const SavRun &r : e.runs) { u32(r.off); u32(uint32_t(r.data.size())); put(r.data.data(), r.data.size()); } u32(0xFFFFFFFFu); }
    }
    u16(0); put("END!", 4);
    if (crc) u32(TestCrc(s.data(), s.size()));
    return s;
}

int main(int, char **argv) {
    std::string err;
    FileSource bs(argv[1]), us(argv[2]);
    Arc0 base, update;
    CHECK(base.Open(bs, err) && update.Open(us, err));
    Options o;
    o.seed = 12345;
    o.tribe = o.rank = o.rarity = o.attribute = Mode::Random;
    o.attack = o.technique = o.inspirit = o.soultimate = Mode::Follow;
    o.baseStat = StatMode::Random;
    o.drop = o.expCurve = o.skill = o.evolution = o.newEvolution = o.fusion = o.soul = o.scaleMoney = o.scaleExp = true;
    o.bossStatPct = 50; o.staticYokai = true; o.staticLevelPct = 50; o.wild = true; o.wildLevelPct = 100;
    o.legendary = o.lockLegendary = o.legendRequirement = o.crank = o.treasure = o.shop = o.avoidBlocked = o.unlockUnscoutable = true;

    FileStore store(base, &update);
    Yw2Randomizer r(store, o);
    if (!r.RunTables([](const char *s) { std::printf("  - %s\n", s); }, err)) { std::printf("NG run: %s\n", err.c_str()); return 1; }
    {
        FileSink out(argv[3]);
        CHECK(base.Write(out, [&](int i) { return store.ContentForBase(i); }, nullptr, err));
        FileSink out2(argv[4]);
        CHECK(update.Write(out2, [&](int i) { return store.ContentForUpdate(i); }, nullptr, err));
    }
    {
        // 2 段目: 元の fa から読み、書き出した fa にその場で書く（開き直さない）
        RwFile wb(argv[3]), wu(argv[4]);
        OutFa ob2, ou2;
        if (!ob2.Open(wb, wb, base, err) || !ou2.Open(wu, wu, update, err)) { std::printf("NG outfa: %s\n", err.c_str()); return 1; }
        store.DropCache();
        store.SetOutputs(&ob2, &ou2);
        if (!r.RunInPlace(store, false, [](const char *s) { std::printf("  - %s\n", s); }, err)) { std::printf("NG in place: %s\n", err.c_str()); return 1; }
    }
    FileSource os(argv[3]), ous(argv[4]);
    Arc0 ob, ou;
    CHECK(ob.Open(os, err) && ou.Open(ous, err));
    CHECK(ob.FileCount() == base.FileCount() && ou.FileCount() == update.FileCount());

    Bytes a, b;
    // 変えていない大きなファイルはそのまま
    CHECK(ReadPath(base, "data/big.bin", a) && ReadPath(ob, "data/big.bin", b) && a == b);
    // 本体側の pck は更新データの中身（+ 書き換え）になる。更新データ側と同じ中身
    CHECK(ReadPath(ob, "data/res/map/t101d01/t101d01.pck", a) && ReadPath(ou, "data/res/map/t101d01/t101d01.pck", b) && a == b);
    Bytes orig;
    CHECK(ReadPath(update, "data/res/map/t101d01/t101d01.pck", orig) && orig.size() == a.size() && orig != a);
    // 野生のレベルは 100% 増し（10 → 20）
    long enc = FindU32(a, 1559804644u, 0);
    CHECK(enc > 0);
    // pck の中の表: magic の 12 バイト先から 36 バイトずつ。Level は +12
    CHECK(RdI32(a.data() + enc + 12 + 12) == 20);
    // 更新データにしか無いファイルはそのまま
    CHECK(ReadPath(ou, "data/res/update_only.bin", a) && a.size() == 3);
    // 詰み防止: クエストの要求がジバニャンに
    CHECK(ReadPath(ob, "data/res/quest/quest_config_0.06b.cfg.bin", a) && RdU32(a.data() + 28) == 3316480669u);
    // ショップ（2 段目で書き換え）: 詰み防止のアイテムが入っている
    CHECK(ReadPath(ob, "data/res/shop/shop_shpN024.cfg.bin", a));
    CHECK(RdU32(a.data() + 148) == 1022733316u);
    // t131g00.pck のパッチ
    CHECK(ReadPath(ob, "data/res/map/t131g00/t131g00.pck", a) && RdU32(a.data() + 8052) == 3245191076u && a.size() == 10200);
    // chara_param: 新しい進化で大きさが変わることがある。文字列は最後に残る
    CHECK(ReadPath(ob, "data/res/character/chara_param_0.03a.cfg.bin", a));
    uint32_t soff = RdU32(a.data() + 4);
    CHECK(soff < a.size() && std::memcmp(a.data() + soff, "PARAM-STRINGS", 13) == 0);
    // 属性ダメージ: 変えた妖怪は 6 欄とも種類が「小数」(2) で、値は 0.3〜1.7 の小数
    {
        long pm = FindU32(a, 4008683570u, 0);
        CHECK(pm >= 0);
        int n = RdI32(a.data() + pm + 8), floats = 0;
        for (int i = 0; i < n; i++) {
            const uint8_t *e = a.data() + pm + 12 + i * 232;
            CHECK(e[4] == 53);
            int t = 0;
            for (int k = 22; k < 28; k++) t += ((e[5 + k / 4] >> (k % 4 * 2)) & 3) == 2;
            CHECK(t == 0 || t == 6);
            if (t == 6) {
                floats++;
                for (int k = 0; k < 6; k++) {
                    float f;
                    std::memcpy(&f, e + 108 + k * 4, 4);
                    CHECK(f >= 0.29f && f <= 1.71f);
                }
            } else {
                for (int k = 0; k < 6; k++) CHECK(RdU32(e + 108 + k * 4) == 1);   // 変えていない妖怪は元のまま
            }
            CHECK(((e[5 + 2] >> 0) & 3) == 1);   // ほかの欄（8 番目の値）は整数のまま
        }
        CHECK(floats > 0);

        // 一時的な修正: 前の版の形（種類は整数のまま・等倍は整数 1）にした物を直すと、ゲームが読む値が今の版と同じになる
        auto value = [](const uint8_t *e, int k) {
            const int t = (e[5 + (22 + k) / 4] >> ((22 + k) % 4 * 2)) & 3;
            uint32_t raw = RdU32(e + 108 + k * 4);
            float f;
            std::memcpy(&f, &raw, 4);
            return t == 1 ? float(int32_t(raw)) : f;
        };
        Bytes old = a;
        for (int i = 0; i < n; i++) {
            uint8_t *e = old.data() + pm + 12 + i * 232;
            for (int k = 22; k < 28; k++) {
                uint8_t &tb = e[5 + k / 4];
                const int sh = k % 4 * 2;
                if (((tb >> sh) & 3) != 2) continue;
                float f;
                std::memcpy(&f, e + 108 + (k - 22) * 4, 4);
                if (f == 1.0f) WrU32(e + 108 + (k - 22) * 4, 1);
                tb = uint8_t((tb & ~(3 << sh)) | (1 << sh));
            }
        }
        int broken = 0;
        for (int i = 0; i < n; i++)
            for (int k = 0; k < 6; k++) broken += value(old.data() + pm + 12 + i * 232, k) != value(a.data() + pm + 12 + i * 232, k);
        CHECK(broken > 0);   // 前の版の形では、値が大きく狂っている（999 ダメージの元）
        CHECK(FixAttributeTypes(old) == floats);
        for (int i = 0; i < n; i++)
            for (int k = 0; k < 6; k++) CHECK(value(old.data() + pm + 12 + i * 232, k) == value(a.data() + pm + 12 + i * 232, k));
        CHECK(FixAttributeTypes(old) == 0);   // 2 回やっても変わらない
        Bytes junk(100, 0);
        CHECK(FixAttributeTypes(junk) == -1);
    }
    // 固定妖怪のレベル（20 → 30）は本体側・更新データ側の両方
    CHECK(ReadPath(ob, "data/res/battle/common_enc_0.03a.cfg.bin", a) && ReadPath(ou, "data/res/battle/common_enc_0.03a.cfg.bin", b) && a == b);
    CHECK(RdI32(a.data() + 16 + 12 + 12) == 30);

    // 日本語の名前（元の fa の文字の表から。更新データの方が使われる）
    JpNames names;
    if (!names.Load(store, r, err)) { std::printf("NG names: %s\n", err.c_str()); return 1; }
    r.SetNames(&names);
    {
        CHECK(names.Count(NameKind::Yokai) == 6);
        CHECK(std::string(names.Find(NameKind::Yokai, 0xC16DAFA4)) == "武士ニャン");   // ふりがなを外す・複数形（1 番目が 1）は使わない
        CHECK(std::string(names.Find(NameKind::Yokai, 0xAA720DA6)) == "筆ノ介改");     // 更新データの名前
        CHECK(std::string(names.Find(NameKind::Yokai, 0x11111111)) == "ｶﾀｶﾅ妖怪");     // 半角カナ
        CHECK(std::string(names.Find(NameKind::Yokai, 0x22222222)) == "ほし★");
        CHECK(std::string(names.Find(NameKind::Yokai, 0x33333333)) == "まる…");
        CHECK(std::string(names.Find(NameKind::Yokai, 0x44444444)) == "大妖怪");      // ふりがなが 2 つ
        CHECK(!names.Find(NameKind::Yokai, 0x55555555) && YokaiDisplayName(&names, 0x55555555) == "0x55555555");   // 名前の番号 0
        CHECK(!names.Find(NameKind::Yokai, 0x66666666));
        // 技: 元の exe の表の全部（名前の番号 0 のとりつき 1 つは英語名）
        const size_t cmds = yw2::kAttacksCount + yw2::kTechniquesCount + yw2::kInspiritsCount + yw2::kSoultimatesCount;
        CHECK(names.Count(NameKind::Command) == cmds - 1);
        CHECK(std::string(names.Find(NameKind::Command, yw2::kAttacks[0].id)) == "技0");
        CHECK(!names.Find(NameKind::Command, yw2::kInspirits[0].id));
        CHECK(DisplayName(&names, NameKind::Command, yw2::kInspirits, yw2::kInspiritsCount, yw2::kInspirits[0].id) == yw2::kInspirits[0].name);
        CHECK(names.Count(NameKind::Skill) == yw2::kSkillsCount - 1);
        CHECK(std::string(names.Find(NameKind::Skill, yw2::kSkills[0].id)) == "スキル0");
        CHECK(DisplayName(&names, NameKind::Skill, yw2::kSkills, yw2::kSkillsCount, yw2::kSkills[yw2::kSkillsCount - 1].id) == yw2::kSkills[yw2::kSkillsCount - 1].name);
        // アイテム: ITEM_INDEX・装備の条件の番号（まちがい）は使わない
        CHECK(names.Count(NameKind::Item) == yw2::kItemsCount);
        for (size_t i = 0; i < yw2::kItemsCount; i++) CHECK(std::string(names.Find(NameKind::Item, yw2::kItems[i].id)) == "アイテム" + std::to_string(i));
        CHECK(StripRuby("a[b/c]d[e]f[g/h") == "abde]f[g/h" || StripRuby("a[b/c]d[e]f[g/h") == "abd[e]f[g/h");
        CHECK(SjisToUtf8("\x82\xa0" "A" "\xb1\xff", 5) == "あAｱ?");
        std::printf("OK 日本語の名前（%s）\n", names.Summary().c_str());
    }
    std::printf("%s\n", r.Log().c_str());
    {
        const std::string log = r.Log();
        CHECK(log.find("武士ニャン") != std::string::npos && log.find("技") != std::string::npos && log.find("[武/ぶ]") == std::string::npos);
    }

    // 検索: 書き出した fa から読んだ妖怪が、ランダム化した結果（ログと同じ中身）と一致する
    {
        FileStore st(ob, nullptr);   // 本体の fa（更新データの中身入り）だけで読める
        std::vector<YokaiInfo> v;
        if (!LoadYokaiInfo(st, v, err)) { std::printf("NG search load: %s\n", err.c_str()); return 1; }
        size_t want = 0;
        // 表の中身で数える（ロックしたレジェンドは、表ではスカウトの印が 0 なので「固定」と同じ形。ログには出ないが検索には出す）
        for (const Yokai &y : r.Yokais()) if (y.scoutableId != 0 || (y.tribe != 9 && y.tribe != 0)) want++;
        if (v.size() != want) std::printf("  v %zu want %zu\n", v.size(), want);
        CHECK(v.size() == want && want > 0);
        const std::string log = r.Log();
        for (const YokaiInfo &y : v) {
            // ログの行と同じ名前・種族・技・スキル
            const std::string line = "- " + y.name + ": ";
            size_t at = log.find(line);
            if (at == std::string::npos) { CHECK(y.legendary && !y.scoutable); continue; }   // ロックしたレジェンドだけ
            const std::string rest = log.substr(at, log.find('\n', log.find('\n', at) + 1) - at);
            CHECK(rest.find(std::string("ランク ") + RankLetter(y.rank)) != std::string::npos);
            CHECK(rest.find("スキル " + y.skill) != std::string::npos || y.skill == "なし");
            CHECK(rest.find("こうげき " + y.attack) != std::string::npos || y.attack == "なし");
            CHECK(rest.find("妖術 " + y.technique) != std::string::npos || y.technique == "なし");
            char hp[32];
            std::snprintf(hp, sizeof hp, "HP %d-%d", y.minStat[0], y.maxStat[0]);
            CHECK(rest.find(hp) != std::string::npos);
        }
        // 進化はログの進化と同じ数
        size_t evo = 0, evoLog = 0;
        for (const YokaiInfo &y : v) evo += y.evolveTo.size();
        for (size_t p = log.find("Evolution Information:"); (p = log.find("\n- ", p + 1)) != std::string::npos && p < log.find("Fusion Information:");) evoLog++;
        CHECK(evo == evoLog);

        // 条件
        auto count = [&](const Query &q) { size_t n = 0; for (const YokaiInfo &y : v) if (Matches(y, q)) n++; return n; };
        Query q;
        CHECK(count(q) == v.size());
        for (int t = 0; t < 11; t++) {
            q = Query(); q.tribe = t;
            size_t n = 0; for (const YokaiInfo &y : v) if (y.tribe == t) n++;
            CHECK(count(q) == n);
        }
        // レアリティ: ノーマル・レア・レジェンドで全部に分かれる
        q = Query(); q.rarity = Rarity::Rare; size_t rare = count(q);
        q.rarity = Rarity::Legend; size_t leg = count(q);
        q.rarity = Rarity::Normal; CHECK(rare + leg + count(q) == v.size());
        CHECK(leg > 0);
        // ランク E〜S で全部に分かれる
        size_t ranks = 0;
        for (int k = 0; k < 6; k++) { q = Query(); q.rank = k; ranks += count(q); }
        CHECK(ranks == v.size());
        // 技・スキル: 一覧から選んだ名前と同じものだけ（一部だけ同じものは当たらない）
        const YokaiInfo &a = v[1];
        for (int f = 0; f < int(Field::Count); f++) {
            q = Query(); q.value[f] = FieldValue(a, Field(f));
            size_t n = 0; for (const YokaiInfo &y : v) if (FieldValue(y, Field(f)) == q.value[f]) n++;
            CHECK(Matches(a, q) && count(q) == n);
            q.value[f] = q.value[f].substr(0, q.value[f].size() - 1);
            CHECK(!Matches(a, q));
        }
        q = Query(); q.tribe = a.tribe; q.rank = a.rank; q.value[int(Field::Skill)] = a.skill; q.value[int(Field::Attack)] = a.attack;
        CHECK(Matches(a, q));
        q.rank = (a.rank + 1) % 6; CHECK(!Matches(a, q));
        CHECK(Describe(Query()) == "条件なし（全部）");
        q = Query(); q.tribe = 1; q.rank = 5; q.rarity = Rarity::Rare; q.value[int(Field::Skill)] = "Light Speed";
        CHECK(Describe(q) == "種族 イサマシ / ランク S / レア / スキル Light Speed");
        CHECK(Detail(a).find("スキル: " + a.skill) != std::string::npos && Summary(a).find(a.name) == 0);
        std::printf("OK 検索（%zu 体、レア %zu、レジェンド %zu）\n", v.size(), rare, leg);

        // 検索用ファイル: 生成の時（ランダム化した表から）と、fa から作った時が同じで、読み直すと元と同じ
        Bytes gen, fromFa;
        size_t n1 = 0, n2 = 0;
        { MemSink k(gen); CHECK(WriteIndex(r, "log=1234:56 fa=789", k, n1)); }
        { MemSink k(fromFa); CHECK(BuildIndex(st, "log=1234:56 fa=789", k, n2, err)); }
        if (!(n1 == v.size() && n2 == v.size() && gen == fromFa)) std::printf("%zu %zu %zu\n---\n%s---\n%s", n1, n2, v.size(), std::string(gen.begin(), gen.end()).c_str(), std::string(fromFa.begin(), fromFa.end()).c_str());
        CHECK(n1 == v.size() && n2 == v.size() && gen == fromFa);
        MemSource ms(gen);
        IndexReader ir(ms);
        std::string key;
        CHECK(ir.Open(key) && key == "log=1234:56 fa=789");
        size_t i = 0;
        std::vector<uint64_t> at;
        CHECK(ir.ForEach([&](const YokaiInfo &y, uint64_t pos) {
            if (i >= v.size() || IndexLine(y) != IndexLine(v[i])) return false;
            if (!(y.name == v[i].name && y.evolveTo == v[i].evolveTo && y.fusion == v[i].fusion && y.drop[1] == v[i].drop[1] &&
                  y.maxStat[4] == v[i].maxStat[4] && y.rare == v[i].rare && y.legendary == v[i].legendary)) return false;
            at.push_back(pos);
            i++;
            return true;
        }));
        CHECK(i == v.size());
        YokaiInfo back;
        CHECK(ir.ReadAt(at.back(), back) && IndexLine(back) == IndexLine(v.back()));
        CHECK(ir.ReadAt(at[0], back) && IndexLine(back) == IndexLine(v[0]));
        // 区切りの文字が名前に入っていても壊れない
        YokaiInfo odd = v[0];
        odd.name = "a\tb\nc"; odd.fusion = {"x\x1Fy", "z"}; odd.evolveFrom.clear();
        CHECK(ParseIndexLine(IndexLine(odd).substr(0, IndexLine(odd).size() - 1), back) && back.name == "a b c" && back.fusion.size() == 2 && back.evolveFrom.empty());
        // 壊れた・違うファイルは読まない
        Bytes bad = gen;
        bad[0] = 'X';
        { MemSource b2(bad); IndexReader r2(b2); CHECK(!r2.Open(key)); }
        bad = gen;
        bad.resize(gen.size() - 7);   // 最後の行が途中で切れている
        { MemSource b2(bad); IndexReader r2(b2); size_t c = 0; CHECK(r2.Open(key)); CHECK(!r2.ForEach([&](const YokaiInfo &, uint64_t) { c++; return true; })); }
        std::printf("OK 検索用ファイル（%zu 体、%zu バイト）\n", n1, gen.size());
    }

    // 差分: 「全部 ON で作る」→「設定を変えて差分で作り直す」と、「最初からその設定で作る」が同じ中身になる
    // 本体だけの場合と、更新データありの場合（本体は差分、更新データは毎回丸ごと）の両方
    for (int withUpd = 0; withUpd < 2; withUpd++) {
        Arc0 *up = withUpd ? &update : nullptr;
        // アプリと同じ: 更新データの fa は書かず、本体の fa（更新データの中身入り）だけ
        auto stage2 = [&](FileStore &st, Yw2Randomizer &rr, const char *path, const char *, bool restore) {
            RwFile w(path);
            OutFa of;
            if (!of.Open(w, w, base, err)) return false;
            st.DropCache();
            st.SetOutputs(&of, nullptr);
            return rr.RunInPlace(st, restore, nullptr, err);
        };
        auto full = [&](const Options &opt, const char *path, const char *upath) {
            FileStore st(base, up);
            Yw2Randomizer rr(st, opt);
            if (!rr.RunTables(nullptr, err)) return false;
            {
                FileSink out(path);
                if (!base.Write(out, [&](int i) { return st.ContentForBase(i); }, nullptr, err)) return false;
            }
            return stage2(st, rr, path, upath, false);
        };
        auto diff = [&](const Options &opt, const char *path, const char *upath) {
            FileStore st(base, up);
            Yw2Randomizer rr(st, opt);
            if (!rr.RunTables(nullptr, err)) return false;
            {
                RwFile w(path);
                OutFa of;
                bool noRoom = false;
                if (!of.Open(w, w, base, err) || !st.CheckUnshared(of, err) || !st.CheckMerged(of, err) || !st.ReplaceTables(of, noRoom, err)) return false;
            }
            return stage2(st, rr, path, upath, true);
        };
        Options q = o;
        q.seed = 777;
        q.wild = false;           // 前回 ON → 今回 OFF（元に戻る）
        q.avoidBlocked = false;
        q.soul = false;
        const std::string d1 = std::string(argv[3]) + ".diff", f1 = std::string(argv[3]) + ".fresh";
        const std::string du = std::string(argv[4]) + ".diff", fu = std::string(argv[4]) + ".fresh";
        if (!full(o, d1.c_str(), du.c_str())) { std::printf("NG full: %s\n", err.c_str()); return 1; }
        if (!diff(q, d1.c_str(), du.c_str())) { std::printf("NG diff: %s\n", err.c_str()); return 1; }
        if (!full(q, f1.c_str(), fu.c_str())) { std::printf("NG fresh: %s\n", err.c_str()); return 1; }
        if (withUpd) {   // 本体の fa に更新データの中身が入っている
            FileSource ds(d1.c_str());
            Arc0 da;
            Bytes x, y;
            CHECK(da.Open(ds, err) && ReadPath(da, "data/res/text/chara_text_ja.cfg.bin", x) && ReadPath(update, "data/res/text/chara_text_ja.cfg.bin", y) && x == y);
        }
        for (int k = 0; k < 1; k++) {
            FileSource ds(d1.c_str()), fs(f1.c_str());
            Arc0 da, fa;
            CHECK(da.Open(ds, err) && fa.Open(fs, err));
            CHECK(da.FileCount() == fa.FileCount());
            for (size_t i = 0; i < da.FileCount(); i++) {
                Bytes x, y;
                CHECK(da.ReadFile(int(i), x) && fa.ReadFile(int(i), y));
                if (x != y) { std::printf("NG diff file (%s) %s\n", k ? "update" : "base", da.PathOf(int(i)).c_str()); return 1; }
            }
        }
        // もう一度、新しい進化で表が大きくなる設定でも入る
        Options q2 = o;
        q2.seed = 4242;
        if (!diff(q2, d1.c_str(), du.c_str())) { std::printf("NG diff2: %s\n", err.c_str()); return 1; }
        // 更新データありで作った fa を、更新データなしの差分に使うのは OK。逆（なしで作った fa をありで使う）は作り直しになる
        if (withUpd == 0) {
            FileStore st(base, &update);
            Yw2Randomizer rr(st, o);
            CHECK(rr.RunTables(nullptr, err));   // 表・マップ・ショップは比べない（普通のファイルで見分ける）
            RwFile w(d1.c_str());
            OutFa of;
            std::string e2;
            CHECK(of.Open(w, w, base, e2) && !st.CheckMerged(of, e2));
        }
        // 保存 → 別のシードで作り直し → リストア で、保存した時と同じ中身に戻る
        {
            auto readAll = [&](const std::string &path, std::vector<Bytes> &v) {
                FileSource s(path.c_str());
                Arc0 x;
                if (!x.Open(s, err)) return false;
                v.assign(x.FileCount(), Bytes());
                for (size_t i = 0; i < x.FileCount(); i++) if (!x.ReadFile(int(i), v[i])) return false;
                return true;
            };
            const std::string sv = d1 + ".sav";
            std::vector<Bytes> before, mid, after;
            CHECK(readAll(d1, before));
            {
                FileStore st(base, up);
                st.MarkTouched();
                RwFile w(d1.c_str());
                OutFa of;
                CHECK(of.Open(w, w, base, err));
                FileSink so(sv.c_str());
                CHECK(SaveRandomization(st, of, "seed=4242\n", so, nullptr, err));
            }
            {
                FileSource ss(sv.c_str());
                std::string h;
                CHECK(ReadSaveHeader(ss, h, err) && h == "seed=4242\n");
                std::printf("  保存ファイル %llu バイト（fa %zu ファイル）\n", (unsigned long long)ss.Size(), before.size());
            }
            Options q3 = o;
            q3.seed = 999;
            q3.newEvolution = false;
            CHECK(diff(q3, d1.c_str(), du.c_str()));
            CHECK(readAll(d1, mid) && mid != before);
            {
                FileStore st(base, up);
                st.MarkTouched();
                RwFile w(d1.c_str());
                OutFa of;
                CHECK(of.Open(w, w, base, err));
                st.SetOutputs(&of, nullptr);
                FileSource ss(sv.c_str());
                bool noRoom = false;
                if (!RestoreRandomization(st, of, ss, nullptr, noRoom, err)) { std::printf("NG restore: %s\n", err.c_str()); return 1; }
            }
            CHECK(readAll(d1, after));
            for (size_t i = 0; i < before.size(); i++) if (after[i] != before[i]) { std::printf("NG restore file %zu\n", i); return 1; }
            // 壊れた保存ファイルは読まない
            {
                FileSource ss(d1.c_str());
                std::string h;
                CHECK(!ReadSaveHeader(ss, h, err));
            }

            // ---- ここから保存・リストアの細かいテスト ----
            const char *kBig = "data/res/shop/shop_big.cfg.bin";
            auto doSave = [&](Bytes &out) {
                out.clear();
                FileStore st(base, up);
                st.MarkTouched();
                RwFile w(d1.c_str());
                OutFa of;
                MemSink so(out);
                return of.Open(w, w, base, err) && SaveRandomization(st, of, "t\n", so, nullptr, err);
            };
            auto doRestore = [&](const Bytes &sav, bool &noRoom, Arc0 *upd) {
                FileStore st(base, upd);
                st.MarkTouched();
                RwFile w(d1.c_str());
                OutFa of;
                if (!of.Open(w, w, base, err)) return false;
                st.SetOutputs(&of, nullptr);
                MemSource ss(sav);
                return RestoreRandomization(st, of, ss, nullptr, noRoom, err);
            };
            // 失敗するはずの保存ファイル: 失敗して、fa には 1 回も書かない
            auto mustFail = [&](const Bytes &sav, const char *what, Arc0 *upd, bool wantNoRoom = false) {
                const long writes = gFaWrites;
                bool noRoom = false;
                err.clear();
                if (doRestore(sav, noRoom, upd)) { std::printf("NG %s: リストアできてしまった\n", what); return false; }
                if (err.empty()) { std::printf("NG %s: エラーの文が無い\n", what); return false; }
                if (wantNoRoom && !noRoom) { std::printf("NG %s: noRoom にならない（%s）\n", what, err.c_str()); return false; }
                if (gFaWrites != writes) { std::printf("NG %s: 失敗したのに fa に書いた（%s）\n", what, err.c_str()); return false; }
                return true;
            };
            auto restoreOk = [&](const Bytes &sav, const std::vector<Bytes> &want, const char *what) {
                bool noRoom = false;
                if (!doRestore(sav, noRoom, up)) { std::printf("NG %s: %s\n", what, err.c_str()); return false; }
                std::vector<Bytes> got;
                if (!readAll(d1, got) || got.size() != want.size()) { std::printf("NG %s: 読めない\n", what); return false; }
                for (size_t i = 0; i < got.size(); i++)
                    if (got[i] != want[i]) { std::printf("NG %s: ファイル %zu が違う\n", what, i); return false; }
                return true;
            };
            auto poke = [&](const char *path, uint32_t off, const Bytes &data) {
                RwFile w(d1.c_str());
                OutFa of;
                const int idx = base.Find(path);
                return idx >= 0 && of.Open(w, w, base, err) && of.WriteFile(idx, off, data.data(), data.size());
            };
            Bytes savA = FileBytes(sv);
            const std::set<std::string> tableSet = [&] { FileStore st(base, up); st.MarkTouched(); return st.Tables(); }();

            // (1) 形: CRC が付いていて、自分で組み直すと同じバイト列。表は種類 0 で 1 回ずつ、combine_config（shop にある表）は種類 1 に入らない
            {
                Sav v;
                CHECK(ParseSav(savA, v) && v.hasCrc && v.header == "seed=4242\n");
                CHECK(BuildSav(v) == savA);
                std::set<std::string> t0, t1;
                for (const SavEnt &e : v.ents) (e.kind == 0 ? t0 : t1).insert(e.path);
                CHECK(t0 == tableSet && tableSet.size() == 9);
                CHECK(t1.count(kBig) && t1.count("data/res/map/t131g00/t131g00.pck") && !t1.count("data/res/shop/combine_config.cfg.bin"));
                for (const SavEnt &e : v.ents) if (e.kind == 0) CHECK(!t1.count(e.path));
            }
            // (2) 同じ状態へのリストアを 2 回: 何も変わらない
            CHECK(restoreOk(savA, before, "同じ状態へのリストア 1"));
            CHECK(restoreOk(savA, before, "同じ状態へのリストア 2"));

            // (3) 塊の作り方: 先頭・8 バイト空き（まとめる）・9 バイト空き（分ける）・16KB の境目・32KB を超える塊・最後のバイト
            Bytes bigOrig;
            CHECK(ReadPath(base, kBig, bigOrig) && bigOrig.size() == 80003);
            Bytes big = bigOrig;
            auto flip = [&](uint32_t from, uint32_t to) { for (uint32_t i = from; i < to; i++) big[i] ^= 0xFF; };
            flip(0, 1); flip(9, 10); flip(19, 20); flip(16383, 16385); flip(20000, 60000); flip(80002, 80003);
            CHECK(poke(kBig, 0, big));
            std::vector<Bytes> snapB;
            CHECK(readAll(d1, snapB));
            Bytes savB;
            CHECK(doSave(savB));
            {
                Sav v;
                CHECK(ParseSav(savB, v));
                const SavEnt *e = nullptr;
                for (const SavEnt &x : v.ents) if (x.path == kBig) e = &x;
                CHECK(e && e->kind == 1 && e->size == 80003);
                auto run = [&](uint32_t a, uint32_t b) { return SavRun{a, Bytes(big.begin() + a, big.begin() + b)}; };
                const std::vector<SavRun> want = {run(0, 10), run(19, 20), run(16383, 16385), run(20000, 52768), run(52768, 60000), run(80002, 80003)};
                if (!(e->runs == want)) {
                    std::printf("NG 塊:");
                    for (const SavRun &r : e->runs) std::printf(" [%u,+%zu)", r.off, r.data.size());
                    std::printf("\n");
                    return 1;
                }
                // 変えていないファイルには塊が無い
                for (const SavEnt &x : v.ents) if (x.path == "data/res/shop/shop_shpN024.cfg.bin" && !o.shop) CHECK(x.runs.empty());
            }
            // 保存の後に表を作り直し、保存に無い所も書き換えてから、リストア
            CHECK(diff(q3, d1.c_str(), du.c_str()));
            {
                Bytes junk(300, 0x55);
                CHECK(poke(kBig, 100, junk) && poke(kBig, 79990, Bytes(13, 0xAA)) && poke("data/res/map/t131g00/t131g00.pck", 0, Bytes(64, 0x77)));
            }
            CHECK(restoreOk(savB, snapB, "塊のリストア"));

            // (4) 表が小さくなる・大きくなるリストア（偽の fa では新しい進化でも表の大きさが変わらないので、保存ファイルを作る）
            //     chara_param を 200 バイト小さく、legend を 8KB 大きく（余裕の中）
            CHECK(diff(q3, d1.c_str(), du.c_str()));
            {
                Sav v;
                CHECK(ParseSav(savB, v));
                std::vector<Bytes> want = snapB;
                for (SavEnt &e : v.ents) {
                    if (e.path == "data/res/character/chara_param_0.03a.cfg.bin") e.data.resize(e.data.size() - 200);
                    else if (e.path == "data/res/character/legend_config_0.01b.cfg.bin") e.data.resize(e.data.size() + 8192, 0x5A);
                    else continue;
                    e.size = uint32_t(e.data.size());
                    want[base.Find(e.path.c_str())] = e.data;
                }
                const Bytes savC = BuildSav(v);
                CHECK(restoreOk(savC, want, "大きさの変わる表へのリストア"));
                CHECK(restoreOk(savB, snapB, "元の大きさに戻すリストア"));
                CHECK(restoreOk(savC, want, "もう一度大きさの変わる表へ"));
                // その状態を保存し直しても同じ中身（保存 → リストアの往復）
                Bytes savC2;
                CHECK(doSave(savC2));
                CHECK(restoreOk(savB, snapB, "往復の前に戻す") && restoreOk(savC2, want, "保存し直したもの"));
                CHECK(restoreOk(savB, snapB, "元に戻す"));
            }

            // (5) ランダム化していない fa の保存: 塊が 1 つも無い。リストアすると全部元の中身
            {
                const std::string c1 = d1 + ".clean";
                Options none;
                CHECK(full(none, c1.c_str(), du.c_str()));
                std::vector<Bytes> clean;
                CHECK(readAll(c1, clean));
                Bytes savD;
                {
                    FileStore st(base, up);
                    st.MarkTouched();
                    RwFile w(c1.c_str());
                    OutFa of;
                    MemSink so(savD);
                    CHECK(of.Open(w, w, base, err) && SaveRandomization(st, of, "", so, nullptr, err));
                }
                Sav v;
                CHECK(ParseSav(savD, v));
                for (const SavEnt &e : v.ents) if (e.kind == 1) { if (!e.runs.empty()) { std::printf("NG 元のままなのに塊: %s\n", e.path.c_str()); return 1; } }
                CHECK(restoreOk(savD, clean, "元の中身へのリストア"));
                for (size_t i = 0; i < clean.size(); i++) {   // マップ・ショップは元の fa と同じ
                    const std::string path = base.PathOf(int(i));
                    if (path.rfind("data/res/shop/", 0) == 0 || path.find(".pck") != std::string::npos) {
                        Bytes orig;
                        CHECK((up && up->Find(path.c_str()) >= 0 ? ReadPath(*up, path.c_str(), orig) : base.ReadFile(int(i), orig)));
                        if (!tableSet.count(path) && clean[i] != orig) { std::printf("NG 元に戻らない: %s\n", path.c_str()); return 1; }
                    }
                }
            }

            // (6) v0.2.28 の保存（CRC 無し・combine_config が種類 1 にもある）も読める
            {
                Sav v;
                CHECK(ParseSav(savB, v));
                SavEnt c;
                c.path = "data/res/shop/combine_config.cfg.bin";
                c.kind = 1;
                FileStore st(base, up);
                c.size = uint32_t(st.SizeOf(c.path));
                v.ents.push_back(c);
                CHECK(restoreOk(BuildSav(v, false), snapB, "古い形の保存"));
            }
            // 今 d1 は snapB

            // (6b) 名前: 説明の行を書き換え、保存ファイルの説明だけを入れ替える（中身はそのまま、CRC は付け直す）
            {
                const std::string h0 = "date=2026-12-06 10:00\nseed=4242\nversion=v0.2.29\nupdate=1\n";
                CHECK(SaveHeaderValue(h0, "seed") == "4242" && SaveHeaderValue(h0, "name") == "");
                std::string h1 = SetSaveHeaderValue(h0, "name", "1st run");
                CHECK(SaveHeaderValue(h1, "name") == "1st run" && SaveHeaderValue(h1, "seed") == "4242" && SaveHeaderValue(h1, "update") == "1");
                std::string h2 = SetSaveHeaderValue(h1, "name", "a\nseed=1\rb");   // 改行を入れて別の行を作れない
                CHECK(SaveHeaderValue(h2, "name") == "a seed=1 b" && SaveHeaderValue(h2, "seed") == "4242");
                CHECK(SetSaveHeaderValue(h1, "name", "") == h0);                    // 空にすると行が消える
                CHECK(SetSaveHeaderValue(h0, "seed", "77") == "date=2026-12-06 10:00\nseed=77\nversion=v0.2.29\nupdate=1\n");

                auto rewrite = [&](const Bytes &in, const std::string &h, Bytes &out) {
                    out.clear();
                    MemSource src(in);
                    MemSink so(out);
                    return RewriteSaveHeader(src, h, so, err);
                };
                Sav v0;
                CHECK(ParseSav(savB, v0));
                Bytes named;
                const std::string hn = SetSaveHeaderValue(v0.header, "name", "My Save #1");
                CHECK(rewrite(savB, hn, named));
                {
                    Sav v;
                    CHECK(ParseSav(named, v) && v.hasCrc && v.header == hn && v.ents.size() == v0.ents.size());
                    for (size_t k = 0; k < v.ents.size(); k++)
                        CHECK(v.ents[k].path == v0.ents[k].path && v.ents[k].kind == v0.ents[k].kind && v.ents[k].data == v0.ents[k].data && v.ents[k].runs == v0.ents[k].runs);
                    std::string h;
                    MemSource ms(named);
                    CHECK(ReadSaveHeader(ms, h, err) && SaveHeaderValue(h, "name") == "My Save #1");
                }
                Bytes back;
                CHECK(rewrite(named, v0.header, back) && back == savB);   // 元の説明に戻すとバイトまで同じ
                CHECK(restoreOk(named, snapB, "名前を付けた保存"));
                // CRC の無い古い保存も名前を付けられ、CRC が付く
                Bytes old = BuildSav(v0, false), oldNamed;
                CHECK(rewrite(old, hn, oldNamed) && oldNamed == named);
                // 壊れた保存には名前を付けない
                Bytes bad;
                for (size_t cut : {size_t(0), size_t(7), size_t(20), named.size() / 2, named.size() - 5, named.size() - 1}) {
                    Bytes t(named.begin(), named.begin() + cut);
                    CHECK(!rewrite(t, hn, bad));
                }
                for (size_t pos : {size_t(3), size_t(12), named.size() / 3, named.size() - 8, named.size() - 2}) {
                    Bytes t = named;
                    t[pos] ^= 0x10;
                    CHECK(!rewrite(t, hn, bad));
                }
                Bytes t = named;
                t.push_back(0);
                CHECK(!rewrite(t, hn, bad));
                CHECK(!rewrite(named, std::string(70000, 'x'), bad));
            }

            // (7) 本体だけ ⇔ 更新データあり の取り違えは読まない
            CHECK(mustFail(savB, "更新データの有無の取り違え", up ? nullptr : &update));

            // (8) 表が入りきらない: どの表でも、何も書かずに noRoom（fa は保存と違う中身にしておく。同じだと書いても分からない）
            CHECK(diff(q3, d1.c_str(), du.c_str()));
            {
                Sav v0;
                CHECK(ParseSav(savB, v0));
                for (size_t k = 0; k < v0.ents.size(); k++) {
                    if (v0.ents[k].kind != 0) continue;
                    Sav v = v0;
                    v.ents[k].data.resize(v.ents[k].data.size() + 4 * 1024 * 1024, 0);
                    v.ents[k].size = uint32_t(v.ents[k].data.size());
                    const std::string what = "入りきらない表 " + v.ents[k].path;
                    CHECK(mustFail(BuildSav(v), what.c_str(), up, true));
                }
            }
            CHECK(restoreOk(savB, snapB, "入りきらない表の後で戻す"));
            // (9) 形の壊れ（CRC は合わせてある）
            {
                Sav v0;
                CHECK(ParseSav(savB, v0));
                auto bigAt = [&](Sav &v) -> SavEnt & { for (SavEnt &e : v.ents) if (e.path == kBig) return e; return v.ents[0]; };
                Sav v;
                v = v0; for (size_t k = 0; k < v.ents.size(); k++) if (v.ents[k].kind == 0) { v.ents.erase(v.ents.begin() + k); break; }
                CHECK(mustFail(BuildSav(v), "表が足りない", up));
                v = v0; v.ents.push_back(v0.ents[0]);
                CHECK(mustFail(BuildSav(v), "同じファイルが 2 回", up));
                v = v0; v.ents.push_back(bigAt(v0));
                CHECK(mustFail(BuildSav(v), "同じマップ・ショップが 2 回", up));
                v = v0; v.ents[0].path = "data/res/nothing.cfg.bin";
                CHECK(mustFail(BuildSav(v), "知らない表", up));
                v = v0; bigAt(v).path = "data/big.bin";
                CHECK(mustFail(BuildSav(v), "その場で書き換えないファイル", up));
                v = v0; bigAt(v).kind = 2;
                CHECK(mustFail(BuildSav(v), "知らない種類", up));
                v = v0; bigAt(v).size = 80004;
                CHECK(mustFail(BuildSav(v), "大きさが違う", up));
                v = v0; bigAt(v).runs.push_back({80000, Bytes(4, 1)});
                CHECK(mustFail(BuildSav(v), "塊がはみ出す", up));
                v = v0; bigAt(v).runs.push_back({0xFFFFFFF0u, Bytes(32, 1)});
                CHECK(mustFail(BuildSav(v), "塊の位置があふれる", up));
                {
                    Bytes b = BuildSav(v0);
                    b.erase(b.end() - 8, b.end() - 4);   // END! を消す
                    CHECK(mustFail(b, "END! が無い", up));
                    b = BuildSav(v0);
                    b.push_back(0);
                    CHECK(mustFail(b, "後ろにゴミ", up));
                    b = BuildSav(v0);
                    b.back() ^= 1;
                    CHECK(mustFail(b, "CRC 違い", up));
                }
                // 保存に無いマップ・ショップは元に戻る
                v = v0;
                for (size_t k = 0; k < v.ents.size(); k++) if (v.ents[k].path == kBig) { v.ents.erase(v.ents.begin() + k); break; }
                std::vector<Bytes> want = snapB;
                want[base.Find(kBig)] = bigOrig;
                CHECK(restoreOk(BuildSav(v), want, "保存に無いファイル"));
                CHECK(restoreOk(savB, snapB, "元の保存に戻す"));
            }
            // (10) 途中で切れた保存・1 ビット違う保存は、どこが壊れていても読まない（fa はそのまま）
            {
                const size_t n = savB.size();
                size_t tried = 0;
                for (size_t cut = 0; cut < n; cut++) {
                    if (!(cut < 300 || n - cut < 300 || cut % (n / 800 + 1) == 0)) continue;
                    if (cut == n - 4) continue;   // CRC だけ無いのは古い形として読める（中身は全部ある）
                    Bytes b(savB.begin(), savB.begin() + cut);
                    char what[64]; std::snprintf(what, sizeof what, "%zu バイトで切れた保存", cut);
                    CHECK(mustFail(b, what, up));
                    tried++;
                }
                for (size_t pos = 0; pos < n; pos++) {
                    if (!(pos < 300 || n - pos < 300 || pos % (n / 800 + 1) == 0)) continue;
                    Bytes b = savB;
                    b[pos] ^= uint8_t(1u << (pos % 8));
                    char what[64]; std::snprintf(what, sizeof what, "%zu バイト目が違う保存", pos);
                    CHECK(mustFail(b, what, up));
                    tried++;
                }
                std::printf("  壊れた保存 %zu 通り（保存 %zu バイト）: 全部読まず、fa に 1 回も書かない\n", tried, n);
            }
            // (11) CRC を合わせた 1 バイトの書き換え: 落ちない。読まなかった時は fa に 1 回も書かない
            //      （読んだ時は fa の中身が変わるが、ここでは確かめない。最後に元の保存へ戻して確かめる）
            {
                const size_t n = savB.size();
                size_t ok = 0, ng = 0;
                for (size_t pos = 0; pos + 4 < n; pos += (pos < 200 ? 1 : n / 200 + 1)) {
                    for (uint8_t x : {uint8_t(0x01), uint8_t(0x80), uint8_t(0xFF)}) {
                        Bytes b = savB;
                        b[pos] ^= x;
                        const uint32_t c = TestCrc(b.data(), n - 4);
                        for (int k = 0; k < 4; k++) b[n - 4 + k] = uint8_t(c >> (8 * k));
                        const long writes = gFaWrites;
                        bool noRoom = false;
                        if (doRestore(b, noRoom, up)) ok++;
                        else {
                            ng++;
                            if (gFaWrites != writes) { std::printf("NG %zu バイト目 ^%02x: 失敗したのに fa に書いた（%s）\n", pos, x, err.c_str()); return 1; }
                        }
                    }
                }
                std::printf("  CRC を合わせた書き換え: 読んだ %zu / 読まない %zu\n", ok, ng);
                CHECK(restoreOk(savB, snapB, "書き換えの後で戻す"));
            }
            CHECK(restoreOk(savA, before, "最初の保存に戻す"));
        }
        std::printf("OK 差分の作り直し（%s）\n", withUpd ? "更新データあり" : "本体だけ");
    }

    // ランク準拠: 何回やっても、上のランクの妖怪のほうが（HP の最大と、ほかの 4 つの最大の合計が）高い
    for (uint32_t seed = 1; seed <= 300; seed++) {
        Options q;
        q.seed = seed;
        q.rank = Mode::Random;
        q.baseStat = StatMode::RankBased;
        FileStore st(base, &update);
        Yw2Randomizer rr(st, q);
        CHECK(rr.RunTables(nullptr, err));
        Bytes *pp = st.Get("data/res/character/chara_param_0.03a.cfg.bin"), *bb = st.Get("data/res/character/chara_base_0.04c.cfg.bin");
        CHECK(pp && bb);
        long pm = FindU32(*pp, 4008683570u, 0), bm = FindU32(*bb, 1986558032u, 0);
        int n = RdI32(pp->data() + pm + 8), nb = RdI32(bb->data() + bm + 8);
        struct S { int rank, hp, sum; };
        std::vector<S> v;
        for (int i = 0; i < n; i++) {
            const uint8_t *e = pp->data() + pm + 12 + i * 232;
            if (RdU32(e + 144) == 0) continue;   // スカウトできる妖怪だけ
            uint32_t bid = RdU32(e + 24);
            int rank = -1;
            for (int j = 0; j < nb; j++) if (RdU32(bb->data() + bm + 12 + j * 120 + 12) == bid) rank = RdI32(bb->data() + bm + 12 + j * 120 + 68);
            int sum = 0;
            for (int k = 1; k < 5; k++) sum += RdI32(e + 48 + k * 4);
            v.push_back({rank, RdI32(e + 48), sum});
        }
        for (const S &a : v) for (const S &c : v)
            if (a.rank > c.rank && !(a.hp > c.hp && a.sum > c.sum)) {
                std::printf("NG seed %u: rank %d (hp %d, sum %d) <= rank %d (hp %d, sum %d)\n", seed, a.rank, a.hp, a.sum, c.rank, c.hp, c.sum);
                return 1;
            }
    }
    std::printf("OK yw2 (ランク準拠 300 シード)\n");
    return 0;
}
