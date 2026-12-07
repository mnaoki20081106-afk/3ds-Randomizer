// 元の exe（YKWrandomizer.Level5.Compression）の Decompress をそのまま移したもの
#include "Level5Compress.hpp"
#include "Inflate.hpp"
#include <functional>
#include <new>

namespace rnd {
namespace {
// out は size 分を先に確保してある。size を超えたら止める（倍々に取り直すとメモリが一時的に 3 倍要る）
void Lz10(const uint8_t *d, size_t n, size_t size, Bytes &out) {
    size_t i = 4;
    int mask = 0, flags = 0;
    while (i < n && out.size() < size) {
        if (mask == 0) { flags = d[i++]; mask = 0x80; }
        if ((flags & mask) == 0) {
            if (i + 1 > n) break;
            out.push_back(d[i++]);
        } else {
            if (i + 2 > n) break;
            int v = (d[i] << 8) | d[i + 1];
            i += 2;
            size_t disp = (v & 0xFFF) + 1;
            int count = (v >> 12) + 3;
            for (int k = 0; k < count && out.size() < size; k++)
                if (out.size() >= disp) out.push_back(out[out.size() - disp]);
        }
        mask >>= 1;
    }
}

void Rle(const uint8_t *d, size_t n, size_t size, Bytes &out) {
    size_t pos = 1;
    uint32_t sz = d[pos] | (d[pos + 1] << 8) | (d[pos + 2] << 16);
    pos += 3;
    size_t read = 4;
    if (sz == 0) { pos++; read += 4; }
    while (pos < n && out.size() < size) {
        int flag = d[pos++];
        read++;
        bool run = (flag & 0x80) != 0;
        int len = (flag & 0x7F) + (run ? 3 : 1);
        if (run) {
            if (pos >= n) break;
            uint8_t b = d[pos++];
            read++;
            if (out.size() + len > size) len = int(size - out.size());
            out.insert(out.end(), len, b);
            continue;
        }
        size_t take = len;
        if (read + take > n) take = n - read;
        read += take;
        for (size_t k = 0; k < take && pos < n && out.size() < size; k++) out.push_back(d[pos++]);
    }
}

bool Huffman(const uint8_t *d, size_t n, int bitDepth, uint32_t size, Bytes &out) {
    // 4 ビットのときも 2 倍の一時配列は作らず、out に直接まとめる
    size_t symbols = size_t(size) * 8 / bitDepth;
    out.assign(size, 0);
    size_t pos = 4;
    if (pos + 2 > n) return false;
    uint8_t treeSize = d[pos++];
    uint8_t root = d[pos++];
    const uint8_t *tree = d + pos;
    pos += size_t(treeSize) * 2;
    int bit = 0;
    int32_t word = 0;
    int node = 0;
    int cur = root;
    size_t o = 0;
    while (o < symbols) {
        if (bit % 32 == 0) {
            if (pos + 4 > n) return false;
            word = RdI32(d + pos);
            pos += 4;
        }
        node += ((cur & 0x3F) << 1) + 2;
        int dir = ((word >> ((31 - bit) & 31)) & 1) ? 1 : 2;
        bool leaf = ((cur >> 5 >> dir) & 1) != 0;
        if (node - dir < 0 || size_t(node - dir) >= size_t(treeSize) * 2) return false;
        cur = tree[node - dir];
        if (leaf) {
            if (bitDepth == 8) out[o] = uint8_t(cur);
            else out[o / 2] |= uint8_t((cur & 0xF) << (o % 2 ? 4 : 0));
            o++;
            cur = root;
            node = 0;
        }
        bit++;
    }
    return true;
}

bool Zlib(const uint8_t *d, size_t n, uint32_t size, Bytes &out) {
    // 4 バイトの後ろ。zlib ヘッダー（0x78..）付きならそのまま、無ければ生の deflate として展開する
    const uint8_t *p = d + 4;
    size_t len = n - 4;
    bool hasHeader = len >= 2 && (p[0] & 0x0F) == 8 && ((p[0] << 8) | p[1]) % 31 == 0;
    if (hasHeader) { p += 2; len -= 2; }   // 後ろの adler32 は見ない
    out.clear();
    if (size) out.reserve(size);
    return Inflate(p, len, out);
}
} // namespace

bool Level5Decompress(const uint8_t *d, size_t n, Bytes &out) {
    Bytes().swap(out);   // 前の中身の領域も返す
    if (n < 4) return false;
    uint32_t size = (d[0] >> 3) | (d[1] << 5) | (d[2] << 13) | (uint32_t(d[3]) << 21);
    bool ok = true;
    const int method = d[0] & 7;
    if (method == 1 || method == 4) out.reserve(size);   // 最初に一度だけ確保する
    switch (d[0] & 7) {
    case 0: out.assign(d + 4, d + n); break;
    case 1: Lz10(d, n, size, out); break;
    case 2: ok = Huffman(d, n, 4, size, out); break;
    case 3: ok = Huffman(d, n, 8, size, out); break;
    case 4: Rle(d, n, size, out); break;
    case 5: ok = Zlib(d, n, size, out); break;
    default: return false;
    }
    if (out.size() > size) out.resize(size);
    return ok;
}

namespace {
// 展開した後ろ 64 KB だけを持つ出し口。16 KB たまるごとに sink へ渡す。size を超えた分は渡さない
struct RingOut final : InflateOut {
    // zlib の窓（32KB）+ まだ渡していない分（16KB まで）が入ればよい
    static constexpr size_t kSize = 64 * 1024, kMask = kSize - 1, kFlush = 16 * 1024;
    uint8_t *buf;
    size_t total = 0, flushed = 0, limit;
    const std::function<void(const uint8_t *, size_t)> &sink;
    RingOut(size_t lim, const std::function<void(const uint8_t *, size_t)> &s)
        : buf(new (std::nothrow) uint8_t[kSize]), limit(lim), sink(s) {}
    ~RingOut() override { delete[] buf; }
    RingOut(const RingOut &) = delete;
    RingOut &operator=(const RingOut &) = delete;
    bool Ok() const { return buf != nullptr; }
    void Put(uint8_t b) override {
        buf[total & kMask] = b;
        total++;
        if (total - flushed >= kFlush) Flush();
    }
    size_t Size() const override { return total; }
    uint8_t Back(size_t dist) const override { return buf[(total - dist) & kMask]; }
    void Flush() {
        const size_t end = total < limit ? total : limit;
        while (flushed < end) {
            const size_t at = flushed & kMask;
            size_t len = end - flushed;
            if (len > kSize - at) len = kSize - at;
            sink(buf + at, len);
            flushed += len;
        }
        if (flushed < total) flushed = total;   // limit を超えた分は捨てる
    }
};

// 圧縮されたものの読み口。メモリ上（MemIn）と fa の中（SrcIn: 16KB ずつ読む）のどちらでも同じ展開をする
struct MemIn {
    const uint8_t *d;
    bool bad = false;
    uint8_t operator[](size_t i) { return d[i]; }
};
struct SrcIn {
    Source &src;
    uint64_t off, n;
    SrcIn(Source &s, uint64_t o, uint64_t len) : src(s), off(o), n(len) {}
    uint8_t buf[16 * 1024];
    uint64_t at = 0;
    size_t len = 0;
    bool bad = false;
    uint8_t operator[](size_t i) {
        if (i < at || i >= at + len) {
            at = i;
            len = size_t(n - i < sizeof buf ? n - i : sizeof buf);
            if (i >= n || !src.Read(off + i, buf, len)) { len = 0; bad = true; return 0; }
        }
        return buf[i - at];
    }
};
template <class In> int32_t RdI32In(In &d, size_t p) {
    return int32_t(uint32_t(d[p]) | (uint32_t(d[p + 1]) << 8) | (uint32_t(d[p + 2]) << 16) | (uint32_t(d[p + 3]) << 24));
}

// 方式 0〜4 を少しずつ展開する（方式 5 の zlib は呼ぶ側で扱う）。中身は Level5Decompress と同じ
template <class In> bool StreamCore(In &d, size_t n, uint32_t size, int method, RingOut &out) {
    if (method == 1) {   // Lz10 と同じ
        size_t i = 4;
        int mask = 0, flags = 0;
        while (i < n && out.total < size) {
            if (mask == 0) { flags = d[i++]; mask = 0x80; }
            if ((flags & mask) == 0) {
                if (i + 1 > n) break;
                out.Put(d[i++]);
            } else {
                if (i + 2 > n) break;
                int v = (d[i] << 8) | d[i + 1];
                i += 2;
                size_t disp = (v & 0xFFF) + 1;
                int count = (v >> 12) + 3;
                for (int k = 0; k < count && out.total < size; k++)
                    if (out.total >= disp) out.Put(out.Back(disp));
            }
            mask >>= 1;
        }
    } else if (method == 4) {   // Rle と同じ
        size_t pos = 1;
        uint32_t sz = d[pos] | (d[pos + 1] << 8) | (d[pos + 2] << 16);
        pos += 3;
        size_t read = 4;
        if (sz == 0) { pos++; read += 4; }
        while (pos < n && out.total < size) {
            int flag = d[pos++];
            read++;
            bool run = (flag & 0x80) != 0;
            int len = (flag & 0x7F) + (run ? 3 : 1);
            if (run) {
                if (pos >= n) break;
                uint8_t b = d[pos++];
                read++;
                if (out.total + len > size) len = int(size - out.total);
                for (int k = 0; k < len; k++) out.Put(b);
                continue;
            }
            size_t take = len;
            if (read + take > n) take = n - read;
            read += take;
            for (size_t k = 0; k < take && pos < n && out.total < size; k++) out.Put(d[pos++]);
        }
    } else if (method == 2 || method == 3) {   // Huffman と同じ
        const int bitDepth = method == 2 ? 4 : 8;
        size_t symbols = size_t(size) * 8 / bitDepth;
        size_t pos = 4;
        if (pos + 2 > n) return false;
        uint8_t treeSize = d[pos++];
        uint8_t root = d[pos++];
        uint8_t tree[512];   // 木は最大 255 x 2 バイト。手元に写す（飛び飛びに読むので）
        const size_t treeLen = size_t(treeSize) * 2;
        if (pos + treeLen > n) return false;
        for (size_t k = 0; k < treeLen; k++) tree[k] = d[pos + k];
        pos += treeLen;
        int bit = 0;
        int32_t word = 0;
        int node = 0;
        int cur = root;
        uint8_t half = 0;
        for (size_t o = 0; o < symbols;) {
            if (bit % 32 == 0) {
                if (pos + 4 > n) return false;
                word = RdI32In(d, pos);
                pos += 4;
            }
            node += ((cur & 0x3F) << 1) + 2;
            int dir = ((word >> ((31 - bit) & 31)) & 1) ? 1 : 2;
            bool leaf = ((cur >> 5 >> dir) & 1) != 0;
            if (node - dir < 0 || size_t(node - dir) >= treeLen) return false;
            cur = tree[node - dir];
            if (leaf) {
                if (bitDepth == 8) out.Put(uint8_t(cur));
                else if (o % 2 == 0) half = uint8_t(cur & 0xF);
                else out.Put(uint8_t(half | ((cur & 0xF) << 4)));
                o++;
                cur = root;
                node = 0;
            }
            bit++;
        }
    } else {
        return false;
    }
    return !d.bad;
}
} // namespace

bool Level5DecompressStream(const uint8_t *d, size_t n, const std::function<void(const uint8_t *, size_t)> &sink) {
    if (n < 4) return false;
    const uint32_t size = Level5Size(d);
    const int method = d[0] & 7;
    if (method == 0) {
        size_t len = n - 4 < size ? n - 4 : size;
        if (len) sink(d + 4, len);
        return true;
    }
    if (method > 5) return false;
    RingOut out(size, sink);
    if (!out.Ok()) return false;
    bool ok = true;
    if (method == 5) {   // Zlib と同じ
        const uint8_t *p = d + 4;
        size_t len = n - 4;
        bool hasHeader = len >= 2 && (p[0] & 0x0F) == 8 && ((p[0] << 8) | p[1]) % 31 == 0;
        if (hasHeader) { p += 2; len -= 2; }
        ok = InflateStream(p, len, out);
    } else {
        MemIn in{d};
        ok = StreamCore(in, n, size, method, out);
    }
    if (ok) out.Flush();
    return ok;
}

bool Level5StreamFromSource(Source &src, uint64_t off, uint64_t n, const std::function<void(const uint8_t *, size_t)> &sink) {
    uint8_t head[4];
    if (n < 4 || !src.Read(off, head, 4)) return false;
    const uint32_t size = Level5Size(head);
    const int method = head[0] & 7;
    if (method == 0) {
        uint8_t buf[16 * 1024];
        const uint64_t len = n - 4 < size ? n - 4 : size;
        for (uint64_t p = 0; p < len;) {
            const size_t k = size_t(len - p < sizeof buf ? len - p : sizeof buf);
            if (!src.Read(off + 4 + p, buf, k)) return false;
            sink(buf, k);
            p += k;
        }
        return true;
    }
    if (method > 5) return false;
    RingOut out(size, sink);
    if (!out.Ok()) return false;
    bool ok;
    if (method == 5) {   // zlib: ヘッダー（2 バイト）があれば飛ばし、fa から 16KB ずつ読みながら展開する
        uint64_t p = off + 4, len = n - 4;
        uint8_t zh[2];
        if (len >= 2 && src.Read(p, zh, 2) && (zh[0] & 0x0F) == 8 && ((zh[0] << 8) | zh[1]) % 31 == 0) { p += 2; len -= 2; }
        ok = InflateStream(src, p, size_t(len), out);
    } else {
        SrcIn *in = new (std::nothrow) SrcIn(src, off, n);
        if (!in) return false;
        ok = StreamCore(*in, size_t(n), size, method, out);
        delete in;
    }
    if (ok) out.Flush();
    return ok;
}

Bytes Level5WrapNone(const Bytes &raw) {
    Bytes out(4 + raw.size());
    uint32_t n = uint32_t(raw.size());
    out[0] = uint8_t(n << 3);
    out[1] = uint8_t(n >> 5);
    out[2] = uint8_t(n >> 13);
    out[3] = uint8_t(n >> 21);
    std::memcpy(out.data() + 4, raw.data(), raw.size());
    return out;
}
} // namespace rnd
