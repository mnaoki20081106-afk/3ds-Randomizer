// PC 用テスト: 偽の本体・更新データ fa を全部の項目でランダム化して書き出し、中身を確かめる
#include <cstdio>
#include "Arc0.hpp"
#include "Yw2Randomizer.hpp"
#include "SaveSlot.hpp"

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
// 書き出した fa をその場で書き換える用（読み書き）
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

    std::printf("%s\n", r.Log().c_str());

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
