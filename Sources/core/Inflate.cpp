#include "Inflate.hpp"
#include <new>

namespace rnd {
namespace {
// 読み口: メモリ上（MemIn）か、Source から 16KB ずつ読む（SrcIn）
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
    size_t got = 0;
    bool bad = false;
    uint8_t operator[](size_t i) {
        if (i < at || i >= at + got) {
            if (i >= n) { got = 0; bad = true; return 0; }
            at = i;
            got = size_t(n - i < sizeof buf ? n - i : sizeof buf);
            if (!src.Read(off + i, buf, got)) { got = 0; bad = true; return 0; }
        }
        return buf[i - at];
    }
};

template <class In> struct State {
    In &in;
    size_t len, pos = 0;
    uint32_t bitbuf = 0;
    int bitcnt = 0;
    bool bad = false;
    int Bits(int need) {
        uint32_t v = bitbuf;
        while (bitcnt < need) {
            if (pos >= len || in.bad) { bad = true; return 0; }
            v |= uint32_t(in[pos++]) << bitcnt;
            bitcnt += 8;
        }
        bitbuf = v >> need;
        bitcnt -= need;
        return int(v & ((1u << need) - 1));
    }
};
struct Huffman {
    short count[16];
    short symbol[288];
};
template <class S> int Decode(S &s, const Huffman &h) {
    int code = 0, first = 0, index = 0;
    for (int l = 1; l < 16; l++) {
        code |= s.Bits(1);
        if (s.bad) return -1;
        int c = h.count[l];
        if (code - c < first) return h.symbol[index + (code - first)];
        index += c;
        first += c;
        first <<= 1;
        code <<= 1;
    }
    return -1;
}
bool Build(Huffman &h, const short *length, int n) {
    for (int l = 0; l < 16; l++) h.count[l] = 0;
    for (int i = 0; i < n; i++) h.count[length[i]]++;
    if (h.count[0] == n) return true;   // 符号なし（距離表で起こる）
    int left = 1;
    for (int l = 1; l < 16; l++) {
        left <<= 1;
        left -= h.count[l];
        if (left < 0) return false;
    }
    short offs[16];
    offs[1] = 0;
    for (int l = 1; l < 15; l++) offs[l + 1] = short(offs[l] + h.count[l]);
    for (int i = 0; i < n; i++)
        if (length[i]) h.symbol[offs[length[i]]++] = short(i);
    return true;
}
const short kLBase[29] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
const short kLExt[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
const short kDBase[30] = {1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
const short kDExt[30] = {0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};

template <class S, class O> bool Codes(S &s, O &out, const Huffman &lc, const Huffman &dc) {
    for (;;) {
        int sym = Decode(s, lc);
        if (sym < 0) return false;
        if (sym < 256) { out.Put(uint8_t(sym)); continue; }
        if (sym == 256) return true;
        sym -= 257;
        if (sym >= 29) return false;
        int len = kLBase[sym] + s.Bits(kLExt[sym]);
        int ds = Decode(s, dc);
        if (ds < 0 || ds >= 30) return false;
        size_t dist = size_t(kDBase[ds] + s.Bits(kDExt[ds]));
        if (s.bad || dist > out.Size()) return false;
        for (int i = 0; i < len; i++) out.Put(out.Back(dist));
    }
}
template <class S, class O> bool Fixed(S &s, O &out) {
    static Huffman lc, dc;
    static bool ready = false;
    if (!ready) {
        short l[288];
        int i = 0;
        for (; i < 144; i++) l[i] = 8;
        for (; i < 256; i++) l[i] = 9;
        for (; i < 280; i++) l[i] = 7;
        for (; i < 288; i++) l[i] = 8;
        Build(lc, l, 288);
        for (i = 0; i < 30; i++) l[i] = 5;
        Build(dc, l, 30);
        ready = true;
    }
    return Codes(s, out, lc, dc);
}
template <class S, class O> bool Dynamic(S &s, O &out) {
    static const short order[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
    int nlen = s.Bits(5) + 257, ndist = s.Bits(5) + 1, ncode = s.Bits(4) + 4;
    if (s.bad || nlen > 286 || ndist > 30) return false;
    short lengths[320] = {};
    for (int i = 0; i < ncode; i++) lengths[order[i]] = short(s.Bits(3));
    Huffman lc, dc;
    if (!Build(lc, lengths, 19)) return false;
    int index = 0;
    while (index < nlen + ndist) {
        int sym = Decode(s, lc);
        if (sym < 0) return false;
        if (sym < 16) { lengths[index++] = short(sym); continue; }
        short len = 0;
        int rep;
        if (sym == 16) {
            if (index == 0) return false;
            len = lengths[index - 1];
            rep = 3 + s.Bits(2);
        } else if (sym == 17) rep = 3 + s.Bits(3);
        else rep = 11 + s.Bits(7);
        if (s.bad || index + rep > nlen + ndist) return false;
        while (rep--) lengths[index++] = len;
    }
    if (lengths[256] == 0) return false;
    if (!Build(lc, lengths, nlen) || !Build(dc, lengths + nlen, ndist)) return false;
    return Codes(s, out, lc, dc);
}
} // namespace

template <class In, class O> bool InflateTo(In &in, size_t len, O &out) {
    State<In> s{in, len};
    int last;
    do {
        last = s.Bits(1);
        int type = s.Bits(2);
        if (s.bad) return false;
        bool ok;
        if (type == 0) {
            s.bitbuf = 0;
            s.bitcnt = 0;
            if (s.pos + 4 > len) return false;
            unsigned n = in[s.pos] | (in[s.pos + 1] << 8);
            unsigned nc = in[s.pos + 2] | (in[s.pos + 3] << 8);
            s.pos += 4;
            if (n != (~nc & 0xffff) || s.pos + n > len) return false;
            for (unsigned k = 0; k < n; k++) out.Put(in[s.pos + k]);
            if (in.bad) return false;
            s.pos += n;
            ok = true;
        } else if (type == 1) ok = Fixed(s, out);
        else if (type == 2) ok = Dynamic(s, out);
        else ok = false;
        if (!ok || s.bad || in.bad) return false;
    } while (!last);
    return true;
}
} // namespace rnd

namespace rnd {
namespace {
struct VecOut {
    std::vector<uint8_t> &v;
    size_t start;
    void Put(uint8_t b) { v.push_back(b); }
    size_t Size() const { return v.size() - start; }
    uint8_t Back(size_t dist) const { return v[v.size() - dist]; }
};
} // namespace

bool Inflate(const uint8_t *in, size_t len, std::vector<uint8_t> &out) {
    VecOut o{out, out.size()};
    MemIn m{in};
    return InflateTo(m, len, o);
}

bool InflateStream(const uint8_t *in, size_t len, InflateOut &out) {
    MemIn m{in};
    return InflateTo(m, len, out);
}

bool InflateStream(Source &src, uint64_t off, size_t len, InflateOut &out) {
    SrcIn *in = new (std::nothrow) SrcIn(src, off, len);
    if (!in) return false;
    const bool ok = InflateTo(*in, len, out);
    delete in;
    return ok;
}
} // namespace rnd
