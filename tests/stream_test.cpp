// PC 用テスト: 少しずつ展開する Level5DecompressStream が、全部を展開する Level5Decompress と同じ結果になるか
#include <zlib.h>
#include <cstdio>
#include <random>
#include "Level5Compress.hpp"
#include "Arc0.hpp"
#include <cstring>

using namespace rnd;
static int gFail = 0;
static void Header(Bytes &b, int method, uint32_t size) {
    b[0] = uint8_t((size << 3) | method);
    b[1] = uint8_t(size >> 5);
    b[2] = uint8_t(size >> 13);
    b[3] = uint8_t(size >> 21);
}
static void Same(const Bytes &in, const char *what) {
    Bytes full;
    const bool ok1 = Level5Decompress(in.data(), in.size(), full);
    Bytes st;
    size_t calls = 0;
    const bool ok2 = Level5DecompressStream(in.data(), in.size(), [&](const uint8_t *p, size_t n) {
        st.insert(st.end(), p, p + n);
        calls++;
    });
    if (ok1 != ok2 || (ok1 && full != st)) {
        if (gFail++ < 10) std::printf("NG %s: ok %d/%d size %zu/%zu\n", what, ok1, ok2, full.size(), st.size());
    }
    struct Mem : Source {
        Bytes b;
        bool Read(uint64_t o, void *p, size_t n) override { if (o + n > b.size()) return false; std::memcpy(p, b.data() + o, n); return true; }
        uint64_t Size() override { return b.size(); }
    };
    // zlib 以外は fa から少しずつ読む展開（ファイル表・名前表用）も同じ結果。前後に余計なデータがあっても範囲だけ読む
    if (in.size() >= 4 && (in[0] & 7) <= 4) {
        Mem m;
        m.b.assign(3, 0xEE);
        m.b.insert(m.b.end(), in.begin(), in.end());
        m.b.insert(m.b.end(), 9, 0xEE);
        Bytes z;
        const bool ok3 = Level5StreamFromSource(m, 3, in.size(), [&](const uint8_t *p, size_t n) { z.insert(z.end(), p, p + n); });
        if (ok3 != ok2 || (ok2 && z != st))
            if (gFail++ < 10) std::printf("NG %s: Level5StreamFromSource ok %d/%d size %zu/%zu\n", what, ok3, ok2, z.size(), st.size());
    }
    // LZ10 は SD から少しずつ読む展開（ファイル表用）も同じ結果。前後に余計なデータがあっても範囲だけ読む
    if (in.size() >= 4 && (in[0] & 7) == 1 && ok1) {
        Mem m;
        m.b.assign(7, 0xEE);
        m.b.insert(m.b.end(), in.begin(), in.end());
        m.b.insert(m.b.end(), 5, 0xEE);
        Bytes z;
        if (!Lz10FromSource(m, 7, in.size(), Level5Size(in.data()), z) || z != full)
            if (gFail++ < 10) std::printf("NG %s: Lz10FromSource size %zu/%zu\n", what, z.size(), full.size());
    }
}
// 4 KB 窓の貪欲な LZ10（本物の形）
static Bytes Lz10(const Bytes &b) {
    Bytes out(4);
    Header(out, 1, uint32_t(b.size()));
    size_t i = 0;
    while (i < b.size()) {
        size_t flagAt = out.size();
        out.push_back(0);
        for (int bit = 0; bit < 8 && i < b.size(); bit++) {
            size_t best = 0, bestD = 0;
            for (size_t d = 1; d <= 4096 && d <= i; d += (d < 64 ? 1 : 7)) {
                size_t l = 0;
                while (l < 18 && i + l < b.size() && b[i + l] == b[i + l - d]) l++;
                if (l > best) { best = l; bestD = d; }
            }
            if (best >= 3) {
                out[flagAt] |= uint8_t(0x80 >> bit);
                int v = int((best - 3) << 12) | int(bestD - 1);
                out.push_back(uint8_t(v >> 8));
                out.push_back(uint8_t(v));
                i += best;
            } else out.push_back(b[i++]);
        }
    }
    return out;
}
static Bytes Zlib(const Bytes &b, bool header) {
    uLongf n = compressBound(uLong(b.size()));
    Bytes z(n);
    compress2(z.data(), &n, b.data(), uLong(b.size()), 9);
    z.resize(n);
    Bytes out(4);
    Header(out, 5, uint32_t(b.size()));
    out.insert(out.end(), z.begin() + (header ? 0 : 2), z.end());
    return out;
}
static Bytes Rle(const Bytes &b) {
    Bytes out(4);
    Header(out, 4, uint32_t(b.size()));
    size_t i = 0;
    while (i < b.size()) {
        size_t r = 1;
        while (i + r < b.size() && r < 130 && b[i + r] == b[i]) r++;
        if (r >= 3) {
            out.push_back(uint8_t(0x80 | (r - 3)));
            out.push_back(b[i]);
            i += r;
        } else {
            size_t l = std::min<size_t>(128, b.size() - i);
            out.push_back(uint8_t(l - 1));
            out.insert(out.end(), b.begin() + i, b.begin() + i + l);
            i += l;
        }
    }
    return out;
}

int main() {
    std::mt19937 rng(7);
    // 名前表に似たもの（1 MB 近く）
    Bytes text;
    const char *parts[] = {"data/res/map/", "t101d01", ".pck", "chara_", "param_0.03a.cfg.bin", "shop_shpN0", "\0"};
    while (text.size() < 900 * 1024) {
        const char *p = parts[rng() % 7];
        size_t n = std::strlen(p);
        if (!n) text.push_back(0);
        text.insert(text.end(), p, p + n);
        if (rng() % 5 == 0) text.push_back(uint8_t('0' + rng() % 10));
        if (rng() % 50 == 0) for (int k = 0; k < 20; k++) text.push_back(uint8_t(rng()));
    }
    Same(Lz10(text), "lz10 text");
    Same(Zlib(text, true), "zlib text");
    Same(Zlib(text, false), "deflate text");
    Same(Rle(text), "rle text");
    Bytes none(4);
    Header(none, 0, uint32_t(text.size()));
    none.insert(none.end(), text.begin(), text.end());
    Same(none, "none text");
    // 長い距離の参照（32 KB 近く）がある zlib
    Bytes far;
    Bytes blk(30000);
    for (auto &c : blk) c = uint8_t(rng());
    for (int k = 0; k < 10; k++) far.insert(far.end(), blk.begin(), blk.end());
    Same(Zlib(far, true), "zlib far");
    // 壊れたもの・でたらめなもの（全方式、途中で切ったものも）
    for (int t = 0; t < 20000; t++) {
        const int m = t % 6;
        Bytes in;
        if (t % 3 == 0) {
            Bytes src(rng() % 5000);
            for (auto &c : src) c = uint8_t(rng() % 4 ? 'a' + rng() % 3 : rng());
            in = m == 1 ? Lz10(src) : m == 4 ? Rle(src) : m == 5 ? Zlib(src, t % 2) : Lz10(src);
            if (rng() % 2 && in.size() > 5) in.resize(4 + rng() % (in.size() - 4));
            if (rng() % 2 && in.size() > 5) in[4 + rng() % (in.size() - 4)] ^= uint8_t(1 << (rng() % 8));
        } else {
            in.resize(4 + rng() % 3000);
            for (auto &c : in) c = uint8_t(rng());
            Header(in, m, uint32_t(rng() % 20000));
            if (m == 2 || m == 3) {   // ハフマン: 木を作りやすく
                in[4] = uint8_t(rng() % 64);
            }
        }
        if (m == 2 || m == 3) in[0] = uint8_t((in[0] & ~7) | m);
        Same(in, "fuzz");
    }
    // ハフマン: 短い出力なら、でたらめな木でも最後まで展開できるものが多い（成功した分も中身を比べる）
    for (int t = 0; t < 100000; t++) {
        Bytes in(4 + rng() % 400);
        for (auto &c : in) c = uint8_t(rng());
        Header(in, 2 + t % 2, 1 + rng() % 40);
        in[4] = uint8_t(rng() % 128);
        Same(in, "huffman");
    }
    if (gFail) { std::printf("NG %d\n", gFail); return 1; }
    std::printf("OK stream\n");
    return 0;
}
