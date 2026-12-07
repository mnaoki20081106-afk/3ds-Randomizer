// PC 用テスト: fa を読み、1 ファイルを差し替えて書き出し、読み直して確かめる
#include <cstdio>
#include "Arc0.hpp"
#include "Arc0Walk.hpp"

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

// 名前表を少しずつ展開して読んだ結果が、全部展開して読んだ結果（前のやり方）と同じか
static std::vector<size_t> gAsked;
static int SameAsFull(const char *path, const std::vector<std::string> &keep, bool streamed) {
    std::string err;
    FileSource s1(path), s2(path);
    Arc0 a, b;
    gAsked.clear();
    MemCheck() = [](size_t n) { gAsked.push_back(n); return true; };
    CHECK(a.Open(s1, err, keep));
    MemCheck() = nullptr;
    // 少しずつ展開できた時は、その後に全部展開する確保をしない（できない並びの時だけ全部展開に戻る）
    CHECK(!gAsked.empty() && (gAsked.back() == Arc0::RingNeed) == streamed);
    Arc0::ForceFullNames() = true;   // 少しずつ展開する方を使わせない
    const bool ok = b.Open(s2, err, keep);
    Arc0::ForceFullNames() = false;
    // 少しずつ展開するメモリも無い時は、全部展開しようとせず（もっと要るので）分かる理由で断る
    {
        FileSource s3(path);
        Arc0 c;
        std::string e3;
        MemCheck() = [](size_t n) { return n != Arc0::RingNeed; };
        const bool ok3 = c.Open(s3, e3, keep);
        MemCheck() = nullptr;
        CHECK(!ok3 && e3.find("少しずつ") != std::string::npos);
    }
    CHECK(ok);
    CHECK(a.CrcLookup() == b.CrcLookup());
    CHECK(a.Folders() == b.Folders());
    CHECK(a.FileCount() == b.FileCount());
    for (size_t i = 0; i < a.FileCount(); i++) {
        CHECK(a.PathOf(int(i)) == b.PathOf(int(i)));
        CHECK(a.Find(a.PathOf(int(i))) == b.Find(b.PathOf(int(i))));
    }
    for (const std::string &d : a.Folders()) CHECK(a.ListFolder(d) == b.ListFolder(d));
    return 0;
}

// 表をメモリに置かずに見る（一時ファイルに書いて読み直す）。大きなメモリを 1 回も頼まない。結果は Arc0 と同じ
struct MemTemp : TempFile {
    Bytes b;
    size_t reads = 0;
    bool Append(const void *p, size_t n) override { b.insert(b.end(), (const uint8_t *)p, (const uint8_t *)p + n); return true; }
    bool Read(uint64_t o, void *p, size_t n) override { reads++; if (o + n > b.size()) return false; std::memcpy(p, b.data() + o, n); return true; }
    uint64_t Size() override { return b.size(); }
};
static int WalkSame(const char *path) {
    std::string err;
    FileSource s1(path), s2(path);
    MemTemp d, f, n;
    Arc0Walk w;
    size_t asked = 0;
    static size_t *gA;
    gA = &asked;
    MemCheck() = [](size_t k) { (void)k; ++*gA; return true; };
    if (!w.Open(s1, d, f, n, err)) std::printf("walk: %s\n", err.c_str());
    CHECK(err.empty());
    MemCheck() = nullptr;
    CHECK(asked == 0);   // zlib の表も含め、大きなメモリを 1 回も頼まない
    // フォルダ名だけを全部見る 1 周（folders.txt）: 名前表を先頭から順に読むので、一時ファイルを読む回数は 名前表 / 16KB + 1 くらい
    {
        n.reads = d.reads = 0;
        size_t dirs = 0;
        CHECK(w.ForEach([&](const std::string &) { dirs++; return false; }, nullptr, err));
        CHECK(dirs > 0);
        if (n.reads > n.b.size() / (16 * 1024) + 2 || d.reads != 0) { std::printf("NG 名前表を読む回数 %zu（%zu バイト）・フォルダ表 %zu\n", n.reads, n.b.size(), d.reads); return 1; }
    }
    Arc0 a;
    std::vector<std::string> all;
    {
        FileSource s3(path);
        Arc0 t;
        CHECK(t.Open(s3, err, {}));
        all = t.Folders();
    }
    CHECK(a.Open(s2, err, all));
    CHECK(w.FileCount() == a.FileCount());
    size_t seen = 0, skippedDirs = 0;
    CHECK(w.ForEach([&](const std::string &dir) { if (dir == "data/res/shop/") { skippedDirs++; return false; } return true; },
                    [&](const std::string &dir, const std::string &name, uint32_t idx, uint32_t size) {
                        seen++;
                        if (a.PathOf(int(idx)) != dir + name || a.FileAt(int(idx)).size != size) { std::printf("NG walk %s%s\n", dir.c_str(), name.c_str()); return false; }
                        Bytes x, y(size);
                        if (!a.ReadFile(int(idx), x) || (size && !w.ReadRange(idx, 0, y.data(), size)) || x != y) { std::printf("NG walk read %s%s\n", dir.c_str(), name.c_str()); return false; }
                        return true;
                    }, err));
    CHECK(skippedDirs == 1 && seen == a.FileCount() - 2);   // shop の 2 ファイルは見ない
    return 0;
}

int main(int argc, char **argv) {
    std::string err;
    const std::string layout = argc > 3 ? argv[3] : "normal";
    const bool streamed = layout == "normal" || layout == "dircrc0";
    if (SameAsFull(argv[1], {"data/res/map/t101d01/"}, streamed) ||
        SameAsFull(argv[1], {"data/res/shop/", "data/res/map/t101d01/", "nothing/"}, streamed) || SameAsFull(argv[1], {}, streamed))
        return 1;
    if (WalkSame(argv[1])) return 1;
    FileSource src(argv[1]);
    Arc0 a;
    CHECK(a.Open(src, err, {"data/res/map/t101d01/"}));
    if (layout == "badcrc") {   // CRC が合わない fa は名前を全部残して名前で探す
        CHECK(!a.CrcLookup());
        CHECK(a.Find("/data/res/character/chara_base_0.04c.cfg.bin") >= 0);
        CHECK(a.ListFolder("data/res/character/").size() == 2);
        std::printf("OK %s %s\n", argv[1], layout.c_str());
        return 0;
    }
    CHECK(a.CrcLookup());   // 名前を捨てて CRC で探している
    CHECK(a.FileCount() == 6 + 4200);
    int idx = a.Find("/data/res/character/chara_base_0.04c.cfg.bin");
    CHECK(idx >= 0);
    Bytes b;
    CHECK(a.ReadFile(idx, b) && b.size() == 200 && std::memcmp(b.data(), "BASE", 4) == 0);
    CHECK(a.Find("data/res/nothing.bin") < 0);
    CHECK(a.ListFolder("data/res/map/t101d01/").size() == 1);
    CHECK(a.Find("yw2_root.bin") >= 0);
    CHECK(a.ListFolder("data/res/character/").empty());   // 名前を残していないフォルダ
    // ファイル表の 64KB の区切り（4096 個目）をまたいでも、全部のファイルが読める
    for (int i = 0; i < 4200; i++) {
        char p[48], want[8];
        std::snprintf(p, sizeof p, "data/res/many/f%04d.bin", i);
        std::snprintf(want, sizeof want, "%d", i % 50);
        const int k = a.Find(p);
        Bytes c;
        CHECK(k >= 0 && a.ReadFile(k, c) && std::string(c.begin(), c.end()) == want);
    }

    Bytes repl(1001, 0xAB);   // 大きさが変わる（途中のファイルが広がるので、後ろがずれる）
    // 共有しているショップの片方を変える → もう片方はそのまま。pck は共有させない印だけ
    const int shop = a.Find("data/res/shop/shop_shpN024.cfg.bin"), copyIdx = a.Find("data/res/shop/shop_copy.cfg.bin");
    CHECK(shop >= 0 && copyIdx >= 0 && a.FileAt(shop).offset == a.FileAt(copyIdx).offset);
    Bytes shopNew(17, 0x5A);
    {
        FileSink out(argv[2]);
        CHECK(a.Write(out, [&](int i) {
            Arc0Content c;
            if (i == idx) { c.kind = Arc0Content::Memory; c.memory = &repl; }
            if (i == shop) { c.kind = Arc0Content::Memory; c.memory = &shopNew; }
            if (i == copyIdx) c.unique = true;
            return c; }, nullptr, err));
    }
    FileSource src2(argv[2]);
    Arc0 b2;
    CHECK(b2.Open(src2, err));
    for (size_t i = 0; i < a.FileCount(); i++) {
        Bytes x, y;
        CHECK(a.ReadFile(int(i), x));
        int j = b2.FindSame(a, int(i));
        CHECK(j >= 0 && b2.ReadFile(j, y));
        if (int(i) == idx) CHECK(y == repl); else if (int(i) == shop) CHECK(y == shopNew); else CHECK(x == y);
    }
    // 変えたものと共有させないものは、ほかと位置が重ならない
    const int s2 = b2.FindSame(a, shop), c2 = b2.FindSame(a, copyIdx);
    for (size_t j = 0; j < b2.FileCount(); j++) {
        if (int(j) != s2) CHECK(b2.FileAt(int(j)).offset != b2.FileAt(s2).offset);
        if (int(j) != c2) CHECK(b2.FileAt(int(j)).offset != b2.FileAt(c2).offset);
    }
    std::printf("OK %s %s\n", argv[1], layout.c_str());
    return 0;
}
