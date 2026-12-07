#include "Arc0Walk.hpp"
#include <cstdio>
#include <algorithm>
#include <cstring>
#include <new>
#include "Level5Compress.hpp"

namespace rnd {
namespace {
// 表を 1 つ展開しながら一時ファイルに書く
bool Unpack(Source &fa, uint64_t off, uint64_t size, TempFile &out, uint64_t want, const char *what, std::string &error) {
    uint8_t head[4];
    if (size < 4 || !fa.Read(off, head, 4)) { error = std::string(what) + "を読めません"; return false; }
    bool wrote = true;
    auto sink = [&](const uint8_t *p, size_t n) {
        const uint64_t have = out.Size();
        if (!wrote || have >= want) return;
        if (n > want - have) n = size_t(want - have);
        wrote = out.Append(p, n);
    };
    // どの方式（zlib も）でも、圧縮分は fa から 16KB ずつ読む（大きなひとかたまりを頼まない）
    const bool ok = Level5StreamFromSource(fa, off, size, sink);
    if (!wrote) { error = std::string(what) + ": SD に書けません"; return false; }
    if (!ok) { error = std::string(what) + "を展開できません"; return false; }
    if (want != UINT64_MAX && out.Size() < want) { error = std::string(what) + "が短すぎます"; return false; }
    return true;
}

// 一時ファイルを 16KB ずつ覚えて読む（取れなければ 4KB）
struct Reader {
    TempFile &f;
    uint64_t size;
    uint8_t *buf;
    size_t cap;
    uint64_t at = 0;
    size_t len = 0;
    explicit Reader(TempFile &t) : f(t), size(t.Size()), buf(new (std::nothrow) uint8_t[16 * 1024]), cap(16 * 1024) {
        if (!buf) { buf = new (std::nothrow) uint8_t[4096]; cap = buf ? 4096 : 0; }
    }
    ~Reader() { delete[] buf; }
    Reader(const Reader &) = delete;
    Reader &operator=(const Reader &) = delete;
    bool Get(uint64_t pos, uint8_t &b) {
        if (pos >= size || !buf) return false;
        if (pos < at || pos >= at + len) {
            at = pos & ~uint64_t(15);
            len = size_t(size - at < cap ? size - at : cap);
            if (!f.Read(at, buf, len)) { len = 0; return false; }
        }
        b = buf[size_t(pos - at)];
        return true;
    }
    bool Block(uint64_t pos, uint8_t *p, size_t n) {
        for (size_t i = 0; i < n; i++) if (!Get(pos + i, p[i])) return false;
        return true;
    }
    // pos から \0 まで（最大 512 バイト）。表の外なら false
    bool Str(int64_t pos, std::string &s) {
        s.clear();
        if (pos < 0) return false;
        for (int i = 0; i < 512; i++) {
            uint8_t c;
            if (!Get(uint64_t(pos) + i, c)) return false;
            if (!c) return true;
            s += char(c);
        }
        return false;
    }
};
} // namespace

bool Arc0Walk::Open(Source &fa, TempFile &dirs, TempFile &files, TempFile &names, std::string &error) {
    _fa = &fa;
    _dirs = &dirs;
    _files = &files;
    _names = &names;
    uint8_t h[0x48];
    if (!fa.Read(0, h, sizeof h) || RdU32(h) != 0x30435241) { error = "ARC0 ではありません"; return false; }
    const uint32_t dirOff = RdU32(h + 0x04), hashOff = RdU32(h + 0x08), fileOff = RdU32(h + 0x0C), nameOff = RdU32(h + 0x10);
    _dataOffset = RdU32(h + 0x14);
    _dirCount = int16_t(RdU16(h + 0x18));
    const int32_t fileCount = RdI32(h + 0x1C);
    if (!(dirOff <= hashOff && hashOff <= fileOff && fileOff <= nameOff && nameOff <= _dataOffset) || _dirCount < 0 || fileCount < 0) {
        error = "ARC0 のヘッダーが不正です";
        return false;
    }
    _fileCount = uint32_t(fileCount);
    if (!Unpack(fa, dirOff, hashOff - dirOff, dirs, uint64_t(_dirCount) * 20, "フォルダ表", error)) return false;
    if (!Unpack(fa, fileOff, nameOff - fileOff, files, uint64_t(_fileCount) * 16, "ファイル表", error)) return false;
    if (!Unpack(fa, nameOff, _dataOffset - nameOff, names, UINT64_MAX, "名前表", error)) return false;
    LoadDirs();
    return true;
}

Arc0Walk::~Arc0Walk() { FreeDirs(); }

void Arc0Walk::FreeDirs() {
    for (DirRec *c : _chunks) delete[] c;
    std::vector<DirRec *>().swap(_chunks);
    delete[] _order;
    _order = nullptr;
}

// フォルダ表を手元に読み、名前の位置の順に並べる。メモリが取れなければ何もしない（表の順に一時ファイルから読む）
void Arc0Walk::LoadDirs() {
    FreeDirs();
    if (_dirCount <= 0) return;
    const int chunks = (_dirCount + kPerChunk - 1) / kPerChunk;
    _chunks.reserve(chunks);
    if (_chunks.capacity() < size_t(chunks)) return;
    for (int c = 0; c < chunks; c++) {
        DirRec *p = new (std::nothrow) DirRec[kPerChunk];
        if (!p) { FreeDirs(); return; }
        _chunks.push_back(p);
    }
    _order = new (std::nothrow) uint16_t[_dirCount];
    if (!_order) { FreeDirs(); return; }
    Reader d(*_dirs);
    for (int di = 0; di < _dirCount; di++) {
        uint8_t e[20];
        if (!d.Block(uint64_t(di) * 20, e, 20)) { FreeDirs(); return; }
        _chunks[di / kPerChunk][di % kPerChunk] = {RdU16(e + 8), int16_t(RdU16(e + 10)), RdI32(e + 12), RdI32(e + 16)};
        _order[di] = uint16_t(di);
    }
    // フォルダ名とファイル名のうち前にある方の位置（Arc0::ScanNames と同じ）。名前の無いものは後ろ
    auto key = [&](uint16_t di) {
        const DirRec &r = _chunks[di / kPerChunk][di % kPerChunk];
        const uint64_t a = r.dirNameStart < 0 ? UINT64_MAX : uint64_t(r.dirNameStart);
        const uint64_t b = r.fileNameStart < 0 ? UINT64_MAX : uint64_t(r.fileNameStart);
        return a < b ? a : b;
    };
    std::stable_sort(_order, _order + _dirCount, [&](uint16_t a, uint16_t b) { return key(a) < key(b); });
}

bool Arc0Walk::ForEach(const std::function<bool(const std::string &)> &wantDir,
                       const std::function<bool(const std::string &, const std::string &, uint32_t, uint32_t)> &file, std::string &error) {
    Reader d(*_dirs), f(*_files), n(*_names);
    std::string dir, name;
    for (int oi = 0; oi < _dirCount; oi++) {
        const int di = _order ? _order[oi] : oi;
        DirRec r;
        if (_order) r = _chunks[di / kPerChunk][di % kPerChunk];
        else {
            uint8_t e[20];
            if (!d.Block(uint64_t(di) * 20, e, 20)) { error = "フォルダ表を読めません"; return false; }
            r = {RdU16(e + 8), int16_t(RdU16(e + 10)), RdI32(e + 12), RdI32(e + 16)};
        }
        const uint16_t first = r.first;
        const int16_t count = r.count;
        const int32_t fileNameStart = r.fileNameStart, dirNameStart = r.dirNameStart;
        if (!n.Str(dirNameStart, dir)) continue;   // 名前の無いフォルダは見ない
        if (!wantDir(dir)) continue;
        for (int k = 0; k < count; k++) {
            const uint32_t idx = uint32_t(first) + uint32_t(k);
            if (idx >= _fileCount) break;
            uint8_t fe[16];
            if (!f.Block(uint64_t(idx) * 16, fe, 16)) { error = "ファイル表を読めません"; return false; }
            if (fileNameStart < 0 || !n.Str(int64_t(fileNameStart) + RdU32(fe + 4), name)) continue;
            if (!file(dir, name, idx, RdU32(fe + 12))) return true;
        }
    }
    return true;
}

bool Arc0Walk::ReadRange(uint32_t index, uint64_t offset, void *buf, size_t size) {
    if (index >= _fileCount) return false;
    if (index != _lastIndex) {   // 同じファイルを続けて読むことが多いので、1 件だけ覚える
        uint8_t fe[16];
        if (!_files->Read(uint64_t(index) * 16, fe, 16)) return false;
        _lastIndex = index;
        _lastOffset = RdU32(fe + 8);
        _lastSize = RdU32(fe + 12);
    }
    if (offset + size > _lastSize) return false;
    return _fa->Read(_dataOffset + _lastOffset + offset, buf, size);
}
} // namespace rnd
