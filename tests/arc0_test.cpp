// PC 用テスト: fa を読み、1 ファイルを差し替えて書き出し、読み直して確かめる
#include <cstdio>
#include "Arc0.hpp"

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

int main(int argc, char **argv) {
    std::string err;
    FileSource src(argv[1]);
    Arc0 a;
    CHECK(a.Open(src, err, {"data/res/map/t101d01/"}));
    CHECK(a.CrcLookup());   // 名前を捨てて CRC で探している
    CHECK(a.FileCount() == 6);
    int idx = a.Find("/data/res/character/chara_base_0.04c.cfg.bin");
    CHECK(idx >= 0);
    Bytes b;
    CHECK(a.ReadFile(idx, b) && b.size() == 200 && std::memcmp(b.data(), "BASE", 4) == 0);
    CHECK(a.Find("data/res/nothing.bin") < 0);
    CHECK(a.ListFolder("data/res/map/t101d01/").size() == 1);
    CHECK(a.Find("yw2_root.bin") >= 0);
    CHECK(a.ListFolder("data/res/character/").empty());   // 名前を残していないフォルダ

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
    std::printf("OK %s\n", argv[1]);
    return 0;
}
