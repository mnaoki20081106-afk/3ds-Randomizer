// PC 用テスト: 本体の fa に更新データにだけあるフォルダ・ファイルを足して書き出し、読み直して確かめる
#include <cstdio>
#include <cstring>
#include <map>
#include "Arc0.hpp"
#include "Level5Compress.hpp"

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
    bool WriteAt(uint64_t off, const void *b, size_t n) override { long cur = std::ftell(f); bool ok = std::fseek(f, long(off), SEEK_SET) == 0 && std::fwrite(b, 1, n, f) == n; std::fseek(f, cur, SEEK_SET); return ok; }
};
#define CHECK(c) do { if (!(c)) { std::printf("NG: %s (line %d)\n", #c, __LINE__); return 1; } } while (0)

static std::string Str(const Bytes &b) { return std::string(b.begin(), b.end()); }
static std::string Read(const Arc0 &a, const std::string &p) {
    Bytes b;
    const int i = a.Find(p);
    if (i < 0 || !a.ReadFile(i, b)) return "<none>";
    return Str(b);
}

int main(int argc, char **argv) {
    if (argc < 4) return 2;
    std::string err;
    FileSource bs(argv[1]), us(argv[2]), us2(argv[2]);
    Arc0 base, up, upOnly;
    CHECK(base.Open(bs, err, {"data/res/shop/"}));
    CHECK(up.Open(us, err, {"*"}));
    CHECK(upOnly.Open(us2, err, {"*"}));
    const size_t baseFiles = base.FileCount(), baseDirs = base.DirCount();
    std::map<std::string, std::string> before;   // 本体の全ファイルの中身（統合の前）
    // 名前を残していないフォルダもあるので、パスは #crc の形も含めて PathOf で
    for (size_t i = 0; i < baseFiles; i++) {
        Bytes b;
        CHECK(base.ReadFile(int(i), b));
        before[base.PathOf(int(i))] = Str(b);
    }
    const uint64_t at = (bs.Size() + 15) & ~uint64_t(15);
    JoinSource joined(bs, us, at);
    int added = 0;
    CHECK(base.AddUpdate(up, joined, at, added, err));
    CHECK(base.IsUnion());
    // 足したもの: shop 2・npc 1・ev22 2・ev70/sub 1
    std::printf("added %d files, dirs %zu -> %zu\n", added, baseDirs, base.DirCount());
    CHECK(added == 6);
    CHECK(base.DirCount() == baseDirs + 2);
    CHECK(base.FileCount() == baseFiles + 6);
    // 本体のファイルは、番号が変わっても同じパス・同じ中身で見つかる
    for (size_t i = 0; i < base.FileCount(); i++) {
        const std::string p = base.PathOf(int(i));

        CHECK(base.Find(p) == int(i) || p.find('#') != std::string::npos);
        auto it = before.find(p);
        Bytes b;
        CHECK(base.ReadFile(int(i), b));
        if (it != before.end()) CHECK(it->second == Str(b));
    }
    for (auto &kv : before) {
        if (kv.first.find('#') != std::string::npos) continue;
        CHECK(Read(base, kv.first) == kv.second);
    }
    // 更新データにだけあるものも、名前で見つかり中身が読める（データは更新データの fa から）
    CHECK(Read(base, "data/res/shop/shop_shpN023.cfg.bin") == Read(upOnly, "data/res/shop/shop_shpN023.cfg.bin"));
    CHECK(Read(base, "/data/res/event/ev22/ev22_b.bin") == Read(upOnly, "data/res/event/ev22/ev22_b.bin"));
    CHECK(Read(base, "data/res/event/ev70/sub/ev70.bin") == Read(upOnly, "data/res/event/ev70/sub/ev70.bin"));
    CHECK(Read(base, "data/res/map/t404d01/y802000_qsa0027_b.npcbin") == Read(upOnly, "data/res/map/t404d01/y802000_qsa0027_b.npcbin"));
    // 本体にもあるファイルは、統合した表では本体の中身のまま（更新データの中身にするのは書き出しの content の役目）
    CHECK(Read(base, "data/res/shop/shop_shpN030.cfg.bin") == before["data/res/shop/shop_shpN030.cfg.bin"]);
    // 名前を残したフォルダの一覧に、足したファイルも出る
    {
        const auto l = base.ListFolder("data/res/shop/");
        CHECK(l.size() == 5);
        CHECK(l[1] == "shop_shpN022.cfg.bin" && l[2] == "shop_shpN023.cfg.bin" && l[4] == "shop_shpN166.cfg.bin");
        const auto e = base.ListFolder("data/res/event/ev22/");
        CHECK(e.size() == 2 && e[0] == "ev22.bin");
    }
    // 書き出し: 更新データにもあるファイルは更新データの中身（FileStore::ContentForBase と同じ）、
    // 1 つは中身をメモリのものに替える（表の書き換えと同じ）
    Bytes mem(777, 'M');
    const int memIdx = base.Find("data/res/shop/shop_shpN166.cfg.bin");   // 更新データにだけあるファイルを書き換える
    const int memIdx2 = base.Find("data/res/character/chara_base_0.03.25.cfg.bin");
    auto content = [&](int i) {
        Arc0Content c;
        if (i == memIdx || i == memIdx2) { c.kind = Arc0Content::Memory; c.memory = &mem; c.reserve = i == memIdx2; return c; }
        const int ui = up.FindSame(base, i);
        if (ui >= 0) {
            const Arc0File f = up.FileAt(ui);
            c.kind = Arc0Content::External;
            c.source = up.Src();
            c.offset = up.DataOffset() + f.offset;
            c.size = f.size;
        }
        return c;
    };
    {
        FileSink out(argv[3]);
        CHECK(base.Write(out, content, nullptr, err));
    }
    // 読み直す（全部の名前を残して）
    FileSource os(argv[3]);
    Arc0 o;
    CHECK(o.Open(os, err, {"*"}));
    CHECK(o.CrcLookup());
    CHECK(o.FileCount() == base.FileCount() && o.DirCount() == base.DirCount());
    for (size_t i = 0; i < o.FileCount(); i++) CHECK(o.PathOf(int(i)) == base.PathOf(int(i)) || base.PathOf(int(i)).find('#') != std::string::npos);
    for (auto &kv : before) {
        if (kv.first.find('#') != std::string::npos) continue;
        const std::string u = Read(upOnly, kv.first);
        if (kv.first.find("chara_base") != std::string::npos) CHECK(Read(o, kv.first) == Str(mem));
        else CHECK(Read(o, kv.first) == (u != "<none>" ? u : kv.second));
    }
    for (const std::string &p : upOnly.Folders())
        for (const std::string &f : upOnly.ListFolder(p)) {
            if (p + f == "data/res/shop/shop_shpN166.cfg.bin") { CHECK(Read(o, p + f) == Str(mem)); continue; }
            CHECK(Read(o, p + f) == Read(upOnly, p + f));
        }
    // 表の形: フォルダは CRC 順、ハッシュ表 = フォルダの CRC、各フォルダのファイルは CRC 順で隙間なく
    uint8_t h[0x48], h0[0x48];
    CHECK(os.Read(0, h, 0x48) && bs.Read(0, h0, 0x48));
    CHECK(RdU16(h + 0x18) == o.DirCount() && RdU16(h + 0x1A) == o.DirCount() && RdU32(h + 0x1C) == o.FileCount());
    CHECK(RdU32(h + 0x38) == RdU32(h0 + 0x38) + 2 && RdU32(h + 0x3C) == RdU32(h0 + 0x3C) + 6);
    for (int k = 0x28; k < 0x38; k++) CHECK(h[k] == h0[k]);
    CHECK(RdU32(h + 0x40) == RdU32(h0 + 0x40));
    {
        // 表の大きさ: 元の exe と同じ決め方で数え直した値と同じ
        Bytes names;
        uint8_t t[4];
        CHECK(os.Read(RdU32(h + 0x10), t, 4));
        const uint32_t nsz = Level5Size(t);
        const uint32_t want = (o.DirCount() * 24 + uint32_t(o.FileCount()) * 16 + nsz + 0x20 + 3) & ~3u;
        std::printf("table size %u (want %u)\n", RdU32(h + 0x20), want);
        CHECK(RdU32(h + 0x20) == want);
        // ハッシュ表
        Bytes raw(RdU32(h + 0x0C) - RdU32(h + 0x08)), plain;
        CHECK(os.Read(RdU32(h + 0x08), raw.data(), raw.size()) && Level5Decompress(raw.data(), raw.size(), plain));
        Bytes rawd(RdU32(h + 0x08) - RdU32(h + 0x04)), dirs;
        CHECK(os.Read(RdU32(h + 0x04), rawd.data(), rawd.size()) && Level5Decompress(rawd.data(), rawd.size(), dirs));
        CHECK(plain.size() == o.DirCount() * 4 && dirs.size() == o.DirCount() * 20);
        size_t files = 0;
        for (size_t i = 0; i < o.DirCount(); i++) {
            CHECK(RdU32(plain.data() + i * 4) == RdU32(dirs.data() + i * 20));
            if (i) CHECK(RdU32(dirs.data() + i * 20) > RdU32(dirs.data() + (i - 1) * 20));
            const uint16_t first = RdU16(dirs.data() + i * 20 + 8), cnt = RdU16(dirs.data() + i * 20 + 10);
            for (uint16_t k = 1; k < cnt; k++) CHECK(o.FileAt(first + k).crc32 > o.FileAt(first + k - 1).crc32);
            files += cnt;
        }
        CHECK(files == o.FileCount());
    }
    // 名前を少しずつ読む開き方（ショップだけ残す）でも同じ
    {
        FileSource os2(argv[3]);
        Arc0 o2;
        CHECK(o2.Open(os2, err, {"data/res/shop/"}));
        CHECK(o2.NameMode() == 0);
        CHECK(o2.ListFolder("data/res/shop/") == o.ListFolder("data/res/shop/"));
        CHECK(Read(o2, "data/res/event/ev70/sub/ev70.bin") == Read(upOnly, "data/res/event/ev70/sub/ev70.bin"));
    }
    // その場の書き換え用に開ける（統合した表と同じ並び）
    {
        FileSource os3(argv[3]);
        FileSink dummy("/dev/null");
        OutFa of;
        CHECK(of.Open(os3, dummy, base, err));
    }
    // 2 回目の統合は断る
    CHECK(!base.AddUpdate(up, joined, at, added, err));
    std::printf("union OK\n");
    return 0;
}
