#include "Arc0.hpp"
#include <algorithm>
#include <cstdio>
#include "Level5Compress.hpp"

namespace rnd {
namespace {
bool ReadBlock(Source &src, uint64_t off, uint64_t size, Bytes &raw) {
    raw.resize(size);
    return size == 0 || src.Read(off, raw.data(), size);
}

std::string CStr(const Bytes &b, size_t off) {
    std::string s;
    while (off < b.size() && b[off]) s += char(b[off++]);
    return s;
}

std::string Normalize(const std::string &path) {
    size_t b = 0;
    while (b < path.size() && path[b] == '/') b++;
    return path.substr(b);
}


uint32_t Crc32(const char *s, size_t n) {
    static uint32_t table[256];
    static bool ready = false;
    if (!ready) {
        for (uint32_t i = 0; i < 256; i++) {
            uint32_t c = i;
            for (int k = 0; k < 8; k++) c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            table[i] = c;
        }
        ready = true;
    }
    uint32_t c = 0xFFFFFFFFu;
    for (size_t i = 0; i < n; i++) c = table[(c ^ uint8_t(s[i])) & 0xFF] ^ (c >> 8);
    return c ^ 0xFFFFFFFFu;
}
} // namespace

bool Arc0::Open(Source &src, std::string &error, const std::vector<std::string> &keepNamesIn) {
    _src = &src;
    if (!src.Read(0, _header, sizeof _header) || RdU32(_header) != 0x30435241) {   // "ARC0"
        error = "ARC0 ではありません";
        return false;
    }
    _dirOff = RdU32(_header + 0x04);
    _hashOff = RdU32(_header + 0x08);
    _fileOff = RdU32(_header + 0x0C);
    _nameOff = RdU32(_header + 0x10);
    _dataOffset = RdU32(_header + 0x14);
    const int dirCount = int16_t(RdU16(_header + 0x18));
    const int fileCount = RdI32(_header + 0x1C);
    if (!(_dirOff <= _hashOff && _hashOff <= _fileOff && _fileOff <= _nameOff && _nameOff <= _dataOffset) || dirCount < 0 || fileCount < 0) {
        error = "ARC0 のヘッダーが不正です";
        return false;
    }

    // 表を読むのに要るメモリ（圧縮されたもの + 展開したもの）があるか確かめてから読む
    auto readTable = [&](uint64_t off, uint64_t size, Bytes &plain, const char *what) {
        Bytes raw;
        if (size < 4 || !Room(size_t(size))) { error = std::string(what) + ": メモリが足りません"; return false; }
        if (!ReadBlock(src, off, size, raw)) { error = std::string(what) + "を読めません"; return false; }
        const uint32_t need = Level5Size(raw.data());
        if (!Room(size_t(need) + 4096)) {
            char b[128];
            std::snprintf(b, sizeof b, "%s: メモリが足りません（展開に約 %u KB + 圧縮分 %u KB 必要）", what, unsigned(need / 1024),
                          unsigned(size / 1024));
            error = b;
            return false;
        }
        if (!Level5Decompress(raw.data(), raw.size(), plain)) { error = std::string(what) + "を展開できません"; return false; }
        return true;
    };

    Bytes plain;
    if (!readTable(_dirOff, _hashOff - _dirOff, plain, "フォルダ表")) return false;
    if (plain.size() < size_t(dirCount) * 20) { error = "フォルダ表が短すぎます"; return false; }
    _dirs.resize(dirCount);
    for (int i = 0; i < dirCount; i++) {
        const uint8_t *p = plain.data() + i * 20;
        _dirs[i] = {RdU32(p), RdU16(p + 4), int16_t(RdU16(p + 6)), RdU16(p + 8), int16_t(RdU16(p + 10)), RdI32(p + 12), RdI32(p + 16)};
    }
    Bytes().swap(plain);

    // ファイル表は展開したものをそのまま持つ（コピーを作らない）
    if (!readTable(_fileOff, _nameOff - _fileOff, _fileTable, "ファイル表")) return false;
    if (_fileTable.size() < size_t(fileCount) * 16) { error = "ファイル表が短すぎます"; return false; }
    _fileTable.resize(size_t(fileCount) * 16);
    _fileTable.shrink_to_fit();
    _fileDir.assign(fileCount, 0xFFFF);
    for (int di = 0; di < dirCount; di++)
        for (int k = 0; k < _dirs[di].fileCount; k++) {
            const int idx = _dirs[di].firstFileIndex + k;
            if (idx < fileCount) _fileDir[idx] = uint16_t(di);
        }

    // 名前表: 展開して、フォルダ名と、残すフォルダのファイル名だけを取り出し、全ファイルの CRC を確かめてから捨てる
    Bytes names;
    if (!readTable(_nameOff, _dataOffset - _nameOff, names, "名前表")) return false;
    _dirNameBlob.clear();
    _dirNameAt.assign(dirCount, 0);
    _keptNames.clear();
    _crcOk = true;
    for (int di = 0; di < dirCount; di++) {
        const Arc0Dir &d = _dirs[di];
        const std::string dir = CStr(names, size_t(d.dirNameStart));
        _dirNameAt[di] = uint32_t(_dirNameBlob.size());
        _dirNameBlob += dir;
        _dirNameBlob += '\0';
        size_t end = size_t(d.fileNameStart);
        for (int k = 0; k < d.fileCount; k++) {
            const int idx = d.firstFileIndex + k;
            if (idx >= fileCount) break;
            const Arc0File f = FileAt(idx);
            const size_t at = size_t(d.fileNameStart) + f.nameOffsetInFolder;
            const std::string n = CStr(names, at);
            if (Crc32(n.data(), n.size()) != f.crc32) _crcOk = false;
            if (at + n.size() + 1 > end) end = at + n.size() + 1;
        }
        for (const std::string &keep : keepNamesIn)
            if (Normalize(keep) == dir && end <= names.size())
                _keptNames.emplace_back(di, Bytes(names.begin() + d.fileNameStart, names.begin() + end));
    }
    if (_crcOk) Bytes().swap(names);
    else _names = std::move(names);   // CRC で探せないので、名前を全部残す

    _dirSorted.resize(dirCount);
    for (int i = 0; i < dirCount; i++) _dirSorted[i] = uint16_t(i);
    std::sort(_dirSorted.begin(), _dirSorted.end(),
              [&](uint16_t a, uint16_t b) { return std::strcmp(_dirNameBlob.c_str() + _dirNameAt[a], _dirNameBlob.c_str() + _dirNameAt[b]) < 0; });
    return true;
}

int Arc0::FindDir(const std::string &dir) const {
    size_t lo = 0, hi = _dirSorted.size();
    while (lo < hi) {
        const size_t mid = (lo + hi) / 2;
        const int c = std::strcmp(_dirNameBlob.c_str() + _dirNameAt[_dirSorted[mid]], dir.c_str());
        if (c == 0) return _dirSorted[mid];
        if (c < 0) lo = mid + 1;
        else hi = mid;
    }
    return -1;
}

const char *Arc0::NameIn(int dir, uint32_t nameOffsetInFolder) const {
    if (!_names.empty()) {
        const size_t at = size_t(_dirs[dir].fileNameStart) + nameOffsetInFolder;
        return at < _names.size() ? reinterpret_cast<const char *>(_names.data() + at) : nullptr;
    }
    for (const auto &k : _keptNames)
        if (k.first == dir) return nameOffsetInFolder < k.second.size() ? reinterpret_cast<const char *>(k.second.data() + nameOffsetInFolder) : nullptr;
    return nullptr;
}

// フォルダ dir の中から探す。name があれば名前で（名前を残していれば）、無ければ CRC で
int Arc0::FindInDir(int dir, uint32_t crc, const char *name) const {
    const Arc0Dir &d = _dirs[dir];
    for (int k = 0; k < d.fileCount; k++) {
        const int idx = d.firstFileIndex + k;
        if (size_t(idx) >= FileCount()) break;
        const Arc0File f = FileAt(idx);
        if (_crcOk) {
            if (f.crc32 == crc) return idx;
        } else if (name) {
            const char *n = NameIn(dir, f.nameOffsetInFolder);
            if (n && std::strcmp(n, name) == 0) return idx;
        }
    }
    return -1;
}

int Arc0::Find(const std::string &path) const {
    const std::string p = Normalize(path);
    const size_t slash = p.rfind('/');
    const std::string dir = slash == std::string::npos ? std::string() : p.substr(0, slash + 1);
    const std::string name = p.substr(slash == std::string::npos ? 0 : slash + 1);
    const int di = FindDir(dir);
    return di < 0 ? -1 : FindInDir(di, Crc32(name.data(), name.size()), name.c_str());
}

int Arc0::FindSame(const Arc0 &other, int index) const {
    if (index < 0 || size_t(index) >= other.FileCount() || other._fileDir[index] == 0xFFFF) return -1;
    const int od = other._fileDir[index];
    const Arc0File f = other.FileAt(index);
    if (_crcOk && other._crcOk) {
        const int di = FindDir(other._dirNameBlob.c_str() + other._dirNameAt[od]);
        return di < 0 ? -1 : FindInDir(di, f.crc32, nullptr);
    }
    return Find(other.PathOf(index));
}

std::string Arc0::PathOf(int index) const {
    if (index < 0 || size_t(index) >= FileCount() || _fileDir[index] == 0xFFFF) return std::string();
    const int di = _fileDir[index];
    const Arc0File f = FileAt(index);
    const std::string dir = _dirNameBlob.c_str() + _dirNameAt[di];
    if (const char *n = NameIn(di, f.nameOffsetInFolder)) return dir + n;
    char b[16];
    std::snprintf(b, sizeof b, "#%08lX", (unsigned long)f.crc32);
    return dir + b;
}

bool Arc0::ReadFile(int index, Bytes &out) const {
    if (index < 0 || size_t(index) >= FileCount()) return false;
    const Arc0File f = FileAt(index);
    if (!Room(f.size)) return false;
    out.resize(f.size);
    return out.empty() || _src->Read(_dataOffset + f.offset, out.data(), out.size());
}

std::vector<std::string> Arc0::ListFolder(const std::string &dir) const {
    std::string d = Normalize(dir);
    if (!d.empty() && d.back() != '/') d += '/';
    std::vector<std::string> out;
    const int di = FindDir(d);
    if (di < 0) return out;
    const Arc0Dir &dd = _dirs[di];
    for (int k = 0; k < dd.fileCount; k++) {
        const int idx = dd.firstFileIndex + k;
        if (size_t(idx) >= FileCount()) break;
        if (const char *n = NameIn(di, FileAt(idx).nameOffsetInFolder)) out.push_back(n);
    }
    std::sort(out.begin(), out.end());
    return out;
}

std::vector<std::string> Arc0::Folders() const {
    std::vector<std::string> out;
    for (size_t i = 0; i < _dirNameAt.size(); i++) out.push_back(_dirNameBlob.c_str() + _dirNameAt[i]);
    std::sort(out.begin(), out.end());
    return out;
}

bool Arc0::ReadRange(int index, uint64_t offset, void *buf, size_t size) const {
    if (index < 0 || size_t(index) >= FileCount()) return false;
    const Arc0File f = FileAt(index);
    if (offset + size > f.size) return false;
    return _src->Read(_dataOffset + f.offset + offset, buf, size);
}

bool Arc0::Write(Sink &out, const std::function<Arc0Content(int)> &content,
                 const std::function<void(uint64_t, uint64_t)> &progress, std::string &error) const {
    const size_t n = FileCount();
    // 作業用の配列（大きさ・並び順・新しい位置: 1 ファイル約 17 バイト）と読み書きのバッファ 256KB
    if (!Room(n * 17 + 256 * 1024)) {
        char b[96];
        std::snprintf(b, sizeof b, "書き出し: メモリが足りません（約 %u KB 必要）", unsigned((n * 17 + 256 * 1024) / 1024));
        error = b;
        return false;
    }
    // 中身の決め方は 2 回聞く（数万ファイル分を配列で持つとメモリが足りないため）。original は「元のまま」か
    std::vector<uint32_t> sizes(n);
    std::vector<bool> original(n);
    uint64_t total = 0;
    for (size_t i = 0; i < n; i++) {
        const Arc0Content c = content(int(i));
        switch (c.kind) {
        case Arc0Content::Original: sizes[i] = FileAt(int(i)).size; break;
        case Arc0Content::Memory: sizes[i] = uint32_t(c.memory->size()); break;
        case Arc0Content::External: sizes[i] = c.size; break;
        }
        original[i] = c.kind == Arc0Content::Original && !c.patches;
        total += sizes[i];
    }

    // 元のデータの並び（offset 順）に新しい位置を決める。元で同じ位置を共有していた未変更のファイルは共有したまま
    std::vector<int> order(n);
    for (size_t i = 0; i < n; i++) order[i] = int(i);
    std::stable_sort(order.begin(), order.end(), [&](int a, int b) { return FileAt(a).offset < FileAt(b).offset; });
    std::vector<uint32_t> newOffset(n);
    uint64_t cursor = 0;
    int prevOriginal = -1;
    for (int i : order) {
        if (original[i] && prevOriginal >= 0 && FileAt(prevOriginal).offset == FileAt(i).offset &&
            FileAt(prevOriginal).size == FileAt(i).size) {
            newOffset[i] = newOffset[prevOriginal];
            continue;
        }
        if (cursor > 0xFFFFFFFFull) { error = "fa が大きすぎます"; return false; }
        newOffset[i] = uint32_t(cursor);
        cursor = (cursor + sizes[i] + 3) & ~uint64_t(3);
        if (original[i]) prevOriginal = i;
    }

    // 表: [ヘッダー][フォルダ表+ハッシュ表（元のまま）][ファイル表（無圧縮）][名前表（元のまま）][データ]
    // ファイル表は無圧縮（方式 0: 先頭 4 バイトに大きさ）で、1 件ずつ書く（まとめた配列は作らない）
    const uint32_t fileBlockSize = uint32_t((4 + n * 16 + 3) & ~size_t(3));
    const uint64_t dirAndHashSize = _fileOff - _dirOff, namesSize = _dataOffset - _nameOff;

    uint8_t header[0x48];
    std::memcpy(header, _header, sizeof header);
    const uint32_t dirOff = 0x48;
    const uint32_t hashOff = dirOff + (_hashOff - _dirOff);
    const uint32_t fileOff = dirOff + uint32_t(dirAndHashSize);
    const uint32_t nameOff = fileOff + fileBlockSize;
    uint32_t dataOff = nameOff + uint32_t(namesSize);
    const uint32_t pad = (4 - dataOff % 4) % 4;
    dataOff += pad;
    WrU32(header + 0x04, dirOff);
    WrU32(header + 0x08, hashOff);
    WrU32(header + 0x0C, fileOff);
    WrU32(header + 0x10, nameOff);
    WrU32(header + 0x14, dataOff);

    static const uint8_t zeros[4] = {};
    constexpr size_t kChunk = 256 * 1024;
    Bytes buf(kChunk);
    // 元の fa の off から size バイトをそのまま写す
    auto copy = [&](uint64_t off, uint64_t size) {
        for (uint64_t left = size; left > 0;) {
            size_t step = left > kChunk ? kChunk : size_t(left);
            if (!_src->Read(off, buf.data(), step) || !out.Write(buf.data(), step)) return false;
            off += step;
            left -= step;
        }
        return true;
    };
    auto writeFileTable = [&]() {
        uint8_t e[16];
        WrU32(e, uint32_t(n * 16) << 3);
        if (!out.Write(e, 4)) return false;
        for (size_t i = 0; i < n; i++) {
            const Arc0File f = FileAt(int(i));
            WrU32(e, f.crc32);
            WrU32(e + 4, f.nameOffsetInFolder);
            WrU32(e + 8, newOffset[i]);
            WrU32(e + 12, sizes[i]);
            if (!out.Write(e, 16)) return false;
        }
        return out.Write(zeros, fileBlockSize - (4 + n * 16));
    };
    if (!out.Write(header, sizeof header) || !copy(_dirOff, dirAndHashSize) || !writeFileTable() || !copy(_nameOff, namesSize) ||
        !out.Write(zeros, pad)) {
        error = "表を書き込めません";
        return false;
    }

    // データを順に書く（元の fa を先頭から順に読むので速い）
    uint64_t written = 0, done = 0;
    for (int i : order) {
        if (newOffset[i] < written) continue;   // 共有しているので書かない
        const Arc0Content c = content(i);
        if (c.kind == Arc0Content::Memory) {
            if (!c.memory->empty() && !out.Write(c.memory->data(), c.memory->size())) { error = "書き込みに失敗しました"; return false; }
        } else {
            Source *src = c.kind == Arc0Content::Original ? _src : c.source;
            uint64_t from = c.kind == Arc0Content::Original ? _dataOffset + FileAt(i).offset : c.offset;
            for (uint64_t left = sizes[i]; left > 0;) {
                size_t step = left > kChunk ? kChunk : size_t(left);
                if (!src->Read(from, buf.data(), step)) { error = "読み込みに失敗しました: " + PathOf(int(i)); return false; }
                if (c.patches) {
                    const uint64_t rel = sizes[i] - left;   // このかたまりのファイル内での位置
                    for (const auto &p : *c.patches) {
                        const uint64_t ps = p.first, pe = p.first + p.second.size();
                        const uint64_t s = ps > rel ? ps : rel, e = pe < rel + step ? pe : rel + step;
                        if (s < e) std::memcpy(buf.data() + (s - rel), p.second.data() + (s - ps), size_t(e - s));
                    }
                }
                if (!out.Write(buf.data(), step)) { error = "書き込みに失敗しました"; return false; }
                from += step;
                left -= step;
                done += step;
                if (progress) progress(done, total);
            }
        }
        uint32_t p = (4 - sizes[i] % 4) % 4;
        if (!out.Write(zeros, p)) { error = "書き込みに失敗しました"; return false; }
        written = newOffset[i] + sizes[i] + p;
        if (c.kind == Arc0Content::Memory) { done += sizes[i]; if (progress) progress(done, total); }
    }
    return true;
}
} // namespace rnd
