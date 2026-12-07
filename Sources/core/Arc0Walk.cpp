#include "Arc0Walk.hpp"
#include <cstdio>
#include <cstring>
#include "Level5Compress.hpp"

namespace rnd {
namespace {
// 表を 1 つ展開しながら一時ファイルに書く。zlib（方式 5）だけは圧縮分をひとかたまりで読む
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
    bool ok;
    if ((head[0] & 7) == 5) {
        if (!Room(size_t(size))) {
            char b[128];
            std::snprintf(b, sizeof b, "%s: メモリが足りません（zlib の圧縮分 %u KB を読めない）", what, unsigned(size / 1024));
            error = b;
            return false;
        }
        Bytes raw(static_cast<size_t>(size));
        ok = fa.Read(off, raw.data(), raw.size()) && Level5DecompressStream(raw.data(), raw.size(), sink);
    } else {
        ok = Level5StreamFromSource(fa, off, size, sink);
    }
    if (!wrote) { error = std::string(what) + ": SD に書けません"; return false; }
    if (!ok) { error = std::string(what) + "を展開できません"; return false; }
    if (want != UINT64_MAX && out.Size() < want) { error = std::string(what) + "が短すぎます"; return false; }
    return true;
}

// 一時ファイルを 4KB ずつ覚えて読む
struct Reader {
    TempFile &f;
    uint64_t size;
    Bytes buf;
    uint64_t at = 0;
    size_t len = 0;
    explicit Reader(TempFile &t) : f(t), size(t.Size()), buf(4096) {}
    bool Get(uint64_t pos, uint8_t &b) {
        if (pos >= size) return false;
        if (pos < at || pos >= at + len) {
            at = pos & ~uint64_t(15);
            len = size_t(size - at < buf.size() ? size - at : buf.size());
            if (!f.Read(at, buf.data(), len)) { len = 0; return false; }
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
    return true;
}

bool Arc0Walk::ForEach(const std::function<bool(const std::string &)> &wantDir,
                       const std::function<bool(const std::string &, const std::string &, uint32_t, uint32_t)> &file, std::string &error) {
    Reader d(*_dirs), f(*_files), n(*_names);
    std::string dir, name;
    for (int di = 0; di < _dirCount; di++) {
        uint8_t e[20];
        if (!d.Block(uint64_t(di) * 20, e, 20)) { error = "フォルダ表を読めません"; return false; }
        const uint16_t first = RdU16(e + 8);
        const int16_t count = int16_t(RdU16(e + 10));
        const int32_t fileNameStart = RdI32(e + 12), dirNameStart = RdI32(e + 16);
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
