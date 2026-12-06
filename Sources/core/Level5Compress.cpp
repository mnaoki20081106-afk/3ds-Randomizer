// 元の exe（YKWrandomizer.Level5.Compression）の Decompress をそのまま移したもの
#include "Level5Compress.hpp"
#include "Inflate.hpp"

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
