#include "SaveSlot.hpp"

#include <cstring>
#include <set>
#include <vector>

namespace rnd {

namespace {
// ファイルの形:
//   "YW2RSAV1" / u32 説明の長さ / 説明
//   ファイルごと: u16 パスの長さ（0 で終わり） / パス / u8 種類
//     種類 0（表）: u32 大きさ / 中身
//     種類 1（その場で書き換えるファイル）: u32 元の大きさ / [u32 位置 / u32 長さ / 中身] の繰り返し / u32 0xFFFFFFFF
//   最後に "END!" / u32 ここまで全部の CRC32（v0.2.28 の保存には無い）
constexpr char kMagic[8] = {'Y', 'W', '2', 'R', 'S', 'A', 'V', '1'};
constexpr char kEnd[4] = {'E', 'N', 'D', '!'};
constexpr uint32_t kRunEnd = 0xFFFFFFFFu;
constexpr size_t kChunk = 16 * 1024;
constexpr size_t kMergeGap = 8;          // 違う所の間がこれ以下なら 1 つにまとめる
constexpr size_t kMaxRun = 32 * 1024;    // 1 つの塊の最大

uint32_t CrcUpdate(uint32_t c, const void *data, size_t n) {
    static uint32_t table[256];
    static bool ready = false;
    if (!ready) {
        for (uint32_t i = 0; i < 256; i++) {
            uint32_t v = i;
            for (int k = 0; k < 8; k++) v = v & 1 ? 0xEDB88320u ^ (v >> 1) : v >> 1;
            table[i] = v;
        }
        ready = true;
    }
    const uint8_t *p = static_cast<const uint8_t *>(data);
    c = ~c;
    for (size_t i = 0; i < n; i++) c = table[(c ^ p[i]) & 0xFF] ^ (c >> 8);
    return ~c;
}

// 書いた中身の CRC を数えながら書く
struct CrcSink : Sink {
    Sink &out;
    uint32_t crc = 0;
    explicit CrcSink(Sink &o) : out(o) {}
    bool Write(const void *b, size_t n) override { crc = CrcUpdate(crc, b, n); return out.Write(b, n); }
    bool WriteAt(uint64_t, const void *, size_t) override { return false; }
};

bool PutU8(Sink &o, uint8_t v) { return o.Write(&v, 1); }
bool PutU16(Sink &o, uint16_t v) { uint8_t b[2] = {uint8_t(v), uint8_t(v >> 8)}; return o.Write(b, 2); }
bool PutU32(Sink &o, uint32_t v) { uint8_t b[4] = {uint8_t(v), uint8_t(v >> 8), uint8_t(v >> 16), uint8_t(v >> 24)}; return o.Write(b, 4); }

class Reader {
public:
    explicit Reader(Source &s) : _s(s), _size(s.Size()) {}
    bool Bytes(void *buf, size_t n) {
        if (n > _size - _pos || !_s.Read(_pos, buf, n)) return false;
        _pos += n;
        crc = CrcUpdate(crc, buf, n);
        return true;
    }
    bool Skip(uint64_t n) { if (n > _size - _pos) return false; _pos += n; return true; }
    // 読み飛ばすが、CRC には数える
    bool Consume(uint64_t n) {
        uint8_t buf[512];
        while (n) {
            const size_t k = n < sizeof buf ? size_t(n) : sizeof buf;
            if (!Bytes(buf, k)) return false;
            n -= k;
        }
        return true;
    }
    uint64_t Left() const { return _size - _pos; }
    uint32_t crc = 0;
    bool U8(uint8_t &v) { return Bytes(&v, 1); }
    bool U16(uint16_t &v) { uint8_t b[2]; if (!Bytes(b, 2)) return false; v = uint16_t(b[0] | b[1] << 8); return true; }
    bool U32(uint32_t &v) {
        uint8_t b[4];
        if (!Bytes(b, 4)) return false;
        v = uint32_t(b[0]) | uint32_t(b[1]) << 8 | uint32_t(b[2]) << 16 | uint32_t(b[3]) << 24;
        return true;
    }
    bool Str(size_t n, std::string &out) { out.resize(n); return n == 0 || Bytes(&out[0], n); }
    uint64_t Pos() const { return _pos; }
    void Seek(uint64_t p) { _pos = p; }

private:
    Source &_s;
    uint64_t _size, _pos = 0;
};

bool ReadHeader(Reader &r, std::string &header, std::string &error) {
    char m[8];
    uint32_t n = 0;
    if (!r.Bytes(m, 8) || std::memcmp(m, kMagic, 8) != 0) { error = "保存ファイルではありません"; return false; }
    if (!r.U32(n) || n > 64 * 1024 || !r.Str(n, header)) { error = "保存ファイルが壊れています（説明）"; return false; }
    return true;
}

// 今の fa のそのファイルの大きさが、元と同じか（その場で書き換えるファイルは大きさが変わらない）
bool SameSize(FileStore &store, OutFa &cur, const std::string &path, int &idx, uint32_t &size, std::string &error) {
    idx = store.BaseIndex(path);
    uint32_t off = 0, curSize = 0;
    size = uint32_t(store.SizeOf(path));
    if (idx < 0 || !cur.Entry(idx, off, curSize)) { error = "fa にありません: " + path; return false; }
    if (curSize != size) { error = "今の fa のファイルの大きさが元と違います: " + path; return false; }
    return true;
}

// その場で比べるファイル（表は丸ごと保存するので除く。combine_config は shop フォルダにある表）
std::vector<std::string> InPlaceOnly(FileStore &store) {
    std::vector<std::string> v;
    for (const std::string &p : store.InPlaceFiles())
        if (!store.Tables().count(p)) v.push_back(p);
    return v;
}
} // namespace

bool SaveRandomization(FileStore &store, OutFa &cur, const std::string &header, Sink &rawOut,
                       const std::function<void(size_t, size_t)> &progress, std::string &error) {
    CrcSink out(rawOut);
    const std::vector<std::string> inPlace = InPlaceOnly(store);
    if (!out.Write(kMagic, 8) || !PutU32(out, uint32_t(header.size())) || !out.Write(header.data(), header.size())) {
        error = "書き込めません";
        return false;
    }
    const size_t total = store.Tables().size() + inPlace.size();
    size_t done = 0;
    auto putPath = [&](const std::string &p, uint8_t kind) {
        return PutU16(out, uint16_t(p.size())) && out.Write(p.data(), p.size()) && PutU8(out, kind);
    };

    // 表: 今の fa の中身をまるごと
    for (const std::string &path : store.Tables()) {
        if (progress) progress(done++, total);
        const int idx = store.BaseIndex(path);
        uint32_t off = 0, size = 0;
        if (idx < 0 || !cur.Entry(idx, off, size)) { error = "fa にありません: " + path; return false; }
        if (!Room(size)) { error = "メモリが足りません: " + path; return false; }
        Bytes data(size);
        if (size && !cur.ReadFile(idx, 0, data.data(), size)) { error = "今の fa を読めません: " + path; return false; }
        if (!putPath(path, 0) || !PutU32(out, size) || (size && !out.Write(data.data(), size))) { error = "書き込めません"; return false; }
    }

    // マップ・ショップ: 元と違う所だけ
    if (!Room(kChunk * 2 + kMaxRun)) { error = "メモリが足りません"; return false; }
    Bytes a(kChunk), b(kChunk), run;
    run.reserve(kMaxRun);
    for (const std::string &path : inPlace) {
        if (progress) progress(done++, total);
        int idx = 0;
        uint32_t size = 0;
        if (!SameSize(store, cur, path, idx, size, error)) return false;
        if (!putPath(path, 1) || !PutU32(out, size)) { error = "書き込めません"; return false; }
        bool open = false;
        uint32_t runStart = 0, lastDiff = 0;   // lastDiff: 最後に違った所の次
        auto flush = [&]() {
            const uint32_t len = lastDiff - runStart;
            open = false;
            return PutU32(out, runStart) && PutU32(out, len) && out.Write(run.data(), len);
        };
        for (uint32_t pos = 0; pos < size; pos += uint32_t(kChunk)) {
            const size_t n = size - pos < kChunk ? size - pos : kChunk;
            if (!store.ReadRange(path, pos, a.data(), n)) { error = "元の fa を読めません: " + path; return false; }
            if (!cur.ReadFile(idx, pos, b.data(), n)) { error = "今の fa を読めません: " + path; return false; }
            for (size_t i = 0; i < n; i++) {
                const uint32_t at = pos + uint32_t(i);
                const bool diff = a[i] != b[i];
                if (open && (at - lastDiff > kMergeGap || at - runStart >= kMaxRun)) {
                    if (!flush()) { error = "書き込めません"; return false; }
                }
                if (diff) {
                    if (!open) { open = true; runStart = at; run.clear(); }
                    lastDiff = at + 1;
                }
                if (open) run.push_back(b[i]);
            }
        }
        if (open && !flush()) { error = "書き込めません"; return false; }
        if (!PutU32(out, kRunEnd)) { error = "書き込めません"; return false; }
    }
    if (!PutU16(out, 0) || !out.Write(kEnd, 4) || !PutU32(rawOut, out.crc)) { error = "書き込めません"; return false; }
    if (progress) progress(total, total);
    return true;
}

std::string SaveHeaderValue(const std::string &h, const char *key) {
    const std::string k = std::string(key) + "=";
    for (size_t p = 0; p < h.size();) {
        size_t e = h.find('\n', p);
        if (e == std::string::npos) e = h.size();
        if (h.compare(p, k.size(), k) == 0) return h.substr(p + k.size(), e - p - k.size());
        p = e + 1;
    }
    return "";
}

std::string SetSaveHeaderValue(const std::string &h, const char *key, const std::string &value) {
    const std::string k = std::string(key) + "=";
    std::string v = value;
    for (char &c : v) if (c == '\n' || c == '\r') c = ' ';
    std::string out;
    bool done = false;
    for (size_t p = 0; p < h.size();) {
        size_t e = h.find('\n', p);
        if (e == std::string::npos) e = h.size();
        const std::string line = h.substr(p, e - p);
        p = e + 1;
        if (line.compare(0, k.size(), k) == 0) {
            if (!done && !v.empty()) out += k + v + "\n";
            done = true;
        } else if (!line.empty()) {
            out += line + "\n";
        }
    }
    if (!done && !v.empty()) out = k + v + "\n" + out;
    return out;
}

bool RewriteSaveHeader(Source &src, const std::string &header, Sink &rawOut, std::string &error) {
    if (header.size() > 64 * 1024) { error = "説明が長すぎます"; return false; }
    Reader r(src);
    std::string old;
    if (!ReadHeader(r, old, error)) return false;
    const uint64_t bodyStart = r.Pos();
    r.crc = 0;
    // 形を確かめる（表・マップ・ショップの中身は見ない）
    for (;;) {
        uint16_t len = 0;
        std::string path;
        uint8_t kind = 0;
        uint32_t size = 0;
        if (!r.U16(len)) { error = "保存ファイルが壊れています"; return false; }
        if (len == 0) break;
        if (!r.Str(len, path) || !r.U8(kind) || !r.U32(size)) { error = "保存ファイルが壊れています"; return false; }
        if (kind == 0) {
            if (!r.Consume(size)) { error = "保存ファイルが壊れています: " + path; return false; }
        } else if (kind == 1) {
            for (;;) {
                uint32_t off = 0, n = 0;
                if (!r.U32(off)) { error = "保存ファイルが壊れています: " + path; return false; }
                if (off == kRunEnd) break;
                if (!r.U32(n) || uint64_t(off) + n > size || !r.Consume(n)) { error = "保存ファイルが壊れています: " + path; return false; }
            }
        } else {
            error = "保存ファイルが壊れています（種類）";
            return false;
        }
    }
    char end[4];
    if (!r.Bytes(end, 4) || std::memcmp(end, kEnd, 4) != 0) { error = "保存ファイルが途中で切れています"; return false; }
    const uint64_t bodyEnd = r.Pos();
    // 元の CRC（説明も含めた全体）を確かめる
    {
        Reader all(src);
        uint8_t buf[512];
        for (uint64_t left = bodyEnd; left;) {
            const size_t k = left < sizeof buf ? size_t(left) : sizeof buf;
            if (!all.Bytes(buf, k)) { error = "保存ファイルを読めません"; return false; }
            left -= k;
        }
        uint32_t saved = 0;
        if (r.Left() != 0 && (r.Left() != 4 || !r.U32(saved) || saved != all.crc)) { error = "保存ファイルが壊れています（CRC が合いません）"; return false; }
    }
    // 新しい説明 + 元の中身 + 新しい CRC
    CrcSink out(rawOut);
    if (!out.Write(kMagic, 8) || !PutU32(out, uint32_t(header.size())) || !out.Write(header.data(), header.size())) { error = "書き込めません"; return false; }
    r.Seek(bodyStart);
    uint8_t buf[4096];
    for (uint64_t left = bodyEnd - bodyStart; left;) {
        const size_t k = left < sizeof buf ? size_t(left) : sizeof buf;
        if (!r.Bytes(buf, k)) { error = "保存ファイルを読めません"; return false; }
        if (!out.Write(buf, k)) { error = "書き込めません"; return false; }
        left -= k;
    }
    if (!PutU32(rawOut, out.crc)) { error = "書き込めません"; return false; }
    return true;
}

bool ReadSaveHeader(Source &src, std::string &header, std::string &error) {
    Reader r(src);
    return ReadHeader(r, header, error);
}

bool RestoreRandomization(FileStore &store, OutFa &cur, Source &src,
                          const std::function<void(size_t, size_t)> &progress, bool &noRoom, std::string &error) {
    noRoom = false;
    Reader r(src);
    std::string header;
    if (!ReadHeader(r, header, error)) return false;
    const uint64_t bodyStart = r.Pos();
    const std::vector<std::string> inPlaceList = InPlaceOnly(store);
    const std::set<std::string> inPlace(inPlaceList.begin(), inPlaceList.end());

    // 1 回目: 形と CRC を確かめながら、表の中身を読む（ここではまだ何も書かない）
    std::set<std::string> tablesSeen, seen;
    for (;;) {
        uint16_t len = 0;
        std::string path;
        uint8_t kind = 0;
        if (!r.U16(len)) { error = "保存ファイルが壊れています"; return false; }
        if (len == 0) break;
        if (!r.Str(len, path) || !r.U8(kind)) { error = "保存ファイルが壊れています"; return false; }
        // 同じファイルは種類ごとに 1 回（v0.2.28 の保存は combine_config が種類 0 と 1 の両方にある）
        if (!seen.insert(path + char('0' + kind)).second) { error = "保存ファイルが壊れています（同じファイルが 2 回）: " + path; return false; }
        if (kind == 0) {
            uint32_t size = 0;
            if (!store.Tables().count(path) || !r.U32(size)) { error = "保存ファイルの中身が今の版と合いません: " + path; return false; }
            if (!Room(size)) { error = "メモリが足りません: " + path; return false; }
            Bytes data(size);
            if (size && !r.Bytes(data.data(), size)) { error = "保存ファイルが壊れています: " + path; return false; }
            store.SetContent(path, std::move(data));
            tablesSeen.insert(path);
        } else if (kind == 1) {
            uint32_t size = 0, off = 0, n = 0;
            // v0.2.28 の保存は表（combine_config）も種類 1 で入っている。形だけ確かめて使わない
            const bool known = inPlace.count(path) || store.Tables().count(path);
            if (!known || !r.U32(size) || size != store.SizeOf(path)) {
                error = "保存ファイルの中身が今のゲームと合いません: " + path;
                return false;
            }
            for (;;) {
                if (!r.U32(off)) { error = "保存ファイルが壊れています: " + path; return false; }
                if (off == kRunEnd) break;
                if (!r.U32(n) || uint64_t(off) + n > size || !r.Consume(n)) { error = "保存ファイルが壊れています: " + path; return false; }
            }
        } else {
            error = "保存ファイルが壊れています（種類）";
            return false;
        }
    }
    char end[4];
    if (!r.Bytes(end, 4) || std::memcmp(end, kEnd, 4) != 0) { error = "保存ファイルが途中で切れています"; return false; }
    const uint32_t crc = r.crc;
    uint32_t saved = 0;
    if (r.Left() != 0 && (r.Left() != 4 || !r.U32(saved) || saved != crc)) { error = "保存ファイルが壊れています（CRC が合いません）"; return false; }
    if (tablesSeen.size() != store.Tables().size()) { error = "保存ファイルに表が足りません"; return false; }

    // 表を入れ替える（入りきらなければ何も書かずにやめる）
    if (!store.ReplaceTables(cur, noRoom, error)) return false;
    store.DropCache();

    // 2 回目: マップ・ショップを元に戻してから、保存した所を書く
    const size_t total = inPlaceList.size();
    size_t done = 0;
    if (!Room(kChunk * 2 + kMaxRun)) { error = "メモリが足りません"; return false; }
    Bytes a(kChunk), b(kChunk), run;
    auto revert = [&](const std::string &path) {
        int idx = 0;
        uint32_t size = 0;
        if (!SameSize(store, cur, path, idx, size, error)) return false;
        for (uint32_t pos = 0; pos < size; pos += uint32_t(kChunk)) {
            const size_t n = size - pos < kChunk ? size - pos : kChunk;
            if (!store.ReadRange(path, pos, a.data(), n)) { error = "元の fa を読めません: " + path; return false; }
            if (!cur.ReadFile(idx, pos, b.data(), n)) { error = "今の fa を読めません: " + path; return false; }
            if (std::memcmp(a.data(), b.data(), n) != 0 && !store.WriteRange(path, pos, a.data(), n, error)) return false;
        }
        return true;
    };
    std::set<std::string> restored;
    r.Seek(bodyStart);
    for (;;) {
        uint16_t len = 0;
        std::string path;
        uint8_t kind = 0;
        if (!r.U16(len) || len == 0) break;
        if (!r.Str(len, path) || !r.U8(kind)) break;
        uint32_t size = 0;
        if (!r.U32(size)) { error = "保存ファイルが壊れています"; return false; }
        if (kind == 0 || !inPlace.count(path)) {   // 表（v0.2.28 の種類 1 の表も）は書いた
            if (kind == 0) { r.Skip(size); continue; }
            for (;;) {
                uint32_t off = 0, n = 0;
                if (!r.U32(off)) { error = "保存ファイルが壊れています: " + path; return false; }
                if (off == kRunEnd) break;
                if (!r.U32(n) || !r.Skip(n)) { error = "保存ファイルが壊れています: " + path; return false; }
            }
            continue;
        }
        if (progress) progress(done++, total);
        if (!revert(path)) return false;
        for (;;) {
            uint32_t off = 0, n = 0;
            if (!r.U32(off)) { error = "保存ファイルが壊れています: " + path; return false; }
            if (off == kRunEnd) break;
            if (!r.U32(n)) { error = "保存ファイルが壊れています: " + path; return false; }
            run.resize(n);
            if (n && (!r.Bytes(run.data(), n) || !store.WriteRange(path, off, run.data(), n, error))) {
                if (error.empty()) error = "保存ファイルが壊れています: " + path;
                return false;
            }
        }
        restored.insert(path);
    }
    // 保存に無かったファイル（古い版の保存など）は元のまま
    for (const std::string &path : inPlaceList) {
        if (restored.count(path)) continue;
        if (progress) progress(done++, total);
        if (!revert(path)) return false;
    }
    if (progress) progress(total, total);
    return true;
}

} // namespace rnd
