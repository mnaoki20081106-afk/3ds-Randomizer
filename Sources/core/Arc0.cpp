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

// 書き出し。全ファイル分の作業配列は作らない（数万ファイルあるので、1 件 10 数バイトでも数百 KB になる）。
// 元のデータ領域をそのまま写し、変えたファイルだけ差し替える。差し替えで大きさが変わったら、後ろを 16 バイト単位でずらす
// （並び・すき間・共有はそのまま）。ほかと中身を共有しているファイルを変える時は、共有を壊さないよう末尾に足す
bool Arc0::Write(Sink &out, const std::function<Arc0Content(int)> &content,
                 const std::function<void(uint64_t, uint64_t)> &progress, std::string &error) const {
    const size_t n = FileCount();
    constexpr size_t kChunk = 128 * 1024;
    if (!Room(kChunk + 64 * 1024)) {
        error = "書き出し: メモリが足りません（約 192 KB 必要）";
        return false;
    }
    // 変えるファイル（Original 以外か、共有させないもの）だけを集める
    struct Change {
        int index;
        uint32_t oldOff, oldSize, newSize;
        bool append;          // 末尾に足す
        uint64_t oldSlot = 0; // 元の場所の広さ（次のファイルまで）
        uint64_t newSlot = 0; // 新しい場所の広さ
        uint64_t newOff = 0;  // 新しい位置（データ領域の中）
    };
    std::vector<Change> changes;
    for (size_t i = 0; i < n; i++) {
        const Arc0Content c = content(int(i));
        if (c.kind == Arc0Content::Original && !c.unique) continue;
        const Arc0File f = FileAt(int(i));
        const uint32_t ns = c.kind == Arc0Content::Memory ? uint32_t(c.memory->size()) : c.kind == Arc0Content::External ? c.size : f.size;
        changes.push_back({int(i), f.offset, f.size, ns, false});
    }
    // ほかのファイルと同じ位置を使っているものは末尾に足す。そうでなければ、元の場所の広さ（次のファイルまで）を調べる
    const uint64_t oldDataSize = _src->Size() - _dataOffset;
    for (Change &ch : changes) {
        uint64_t next = oldDataSize;
        for (size_t j = 0; j < n; j++) {
            const uint32_t off = RdU32(_fileTable.data() + j * 16 + 8);
            if (off == ch.oldOff && int(j) != ch.index) ch.append = true;
            if (off > ch.oldOff && off < next) next = off;
        }
        ch.oldSlot = next - ch.oldOff;
        // 広がる時は 16 バイト単位で（後ろのファイルの境目の揃い方を変えない）
        ch.newSlot = ch.newSize <= ch.oldSlot ? ch.oldSlot : ch.oldSlot + ((uint64_t(ch.newSize) - ch.oldSlot + 15) & ~uint64_t(15));
    }
    // Original で共有もしていないものは、そのままでよい
    changes.erase(std::remove_if(changes.begin(), changes.end(), [&](const Change &ch) {
                      return !ch.append && content(ch.index).kind == Arc0Content::Original;
                  }), changes.end());
    std::sort(changes.begin(), changes.end(), [](const Change &a, const Change &b) { return a.oldOff < b.oldOff; });

    // その場で差し替えるものの「ずれ」を決める
    std::vector<int64_t> shiftAfter(changes.size());   // この変更より後ろのずれ（累計）
    int64_t shift = 0;
    for (size_t k = 0; k < changes.size(); k++) {
        Change &ch = changes[k];
        if (!ch.append) {
            ch.newOff = uint64_t(int64_t(ch.oldOff) + shift);
            shift += int64_t(ch.newSlot) - int64_t(ch.oldSlot);
        }
        shiftAfter[k] = shift;
    }
    uint64_t appendAt = (uint64_t(int64_t(oldDataSize) + shift) + 15) & ~uint64_t(15);
    for (Change &ch : changes)
        if (ch.append) {
            ch.newOff = appendAt;
            appendAt = (appendAt + ch.newSize + 15) & ~uint64_t(15);
        }
    if (appendAt > 0xFFFFFFFFull) { error = "fa が大きすぎます"; return false; }
    const uint64_t newDataSize = appendAt;

    // 元の位置 off にあったファイルの、新しい位置（その場で差し替えたものより後ろならずらす）
    auto shiftAt = [&](uint32_t off) -> int64_t {
        const auto it = std::lower_bound(changes.begin(), changes.end(), off, [](const Change &c, uint32_t o) { return c.oldOff < o; });
        return it == changes.begin() ? 0 : shiftAfter[size_t(it - changes.begin()) - 1];
    };
    std::vector<std::pair<int, int>> byIndex;   // (ファイル番号, changes の何番目)
    for (size_t k = 0; k < changes.size(); k++) byIndex.push_back({changes[k].index, int(k)});
    std::sort(byIndex.begin(), byIndex.end());
    auto findChange = [&](int index) -> const Change * {
        const auto it = std::lower_bound(byIndex.begin(), byIndex.end(), std::pair<int, int>{index, -1});
        return it != byIndex.end() && it->first == index ? &changes[size_t(it->second)] : nullptr;
    };

    // 表: [ヘッダー][フォルダ表+ハッシュ表（元のまま）][ファイル表（無圧縮）][名前表（元のまま）][データ]
    const uint32_t fileBlockSize = uint32_t((4 + n * 16 + 3) & ~size_t(3));
    const uint64_t dirAndHashSize = _fileOff - _dirOff, namesSize = _dataOffset - _nameOff;
    uint8_t header[0x48];
    std::memcpy(header, _header, sizeof header);
    const uint32_t dirOff = 0x48;
    const uint32_t hashOff = dirOff + (_hashOff - _dirOff);
    const uint32_t fileOff = dirOff + uint32_t(dirAndHashSize);
    const uint32_t nameOff = fileOff + fileBlockSize;
    uint32_t dataOff = nameOff + uint32_t(namesSize);
    const uint32_t pad = (16 - dataOff % 16) % 16;   // データ領域の先頭も 16 バイトの境目にする
    dataOff += pad;
    WrU32(header + 0x04, dirOff);
    WrU32(header + 0x08, hashOff);
    WrU32(header + 0x0C, fileOff);
    WrU32(header + 0x10, nameOff);
    WrU32(header + 0x14, dataOff);

    static const uint8_t zeros[16] = {};
    Bytes buf(kChunk);
    uint64_t done = 0;
    // src の off から size バイトを写す
    auto copy = [&](Source *src, uint64_t off, uint64_t size, bool count) {
        for (uint64_t left = size; left > 0;) {
            const size_t step = left > kChunk ? kChunk : size_t(left);
            if (!src->Read(off, buf.data(), step) || !out.Write(buf.data(), step)) return false;
            off += step;
            left -= step;
            if (count) { done += step; if (progress) progress(done, newDataSize); }
        }
        return true;
    };
    auto zerosOut = [&](uint64_t k) {
        for (; k > 0;) { const size_t s2 = k > 16 ? 16 : size_t(k); if (!out.Write(zeros, s2)) return false; k -= s2; }
        return true;
    };
    auto writeFileTable = [&]() {
        uint8_t e[16];
        WrU32(e, uint32_t(n * 16) << 3);
        if (!out.Write(e, 4)) return false;
        for (size_t i = 0; i < n; i++) {
            const Arc0File f = FileAt(int(i));
            const Change *ch = findChange(int(i));
            WrU32(e, f.crc32);
            WrU32(e + 4, f.nameOffsetInFolder);
            WrU32(e + 8, ch ? uint32_t(ch->newOff) : uint32_t(int64_t(f.offset) + shiftAt(f.offset)));
            WrU32(e + 12, ch ? ch->newSize : f.size);
            if (!out.Write(e, 16)) return false;
        }
        return out.Write(zeros, fileBlockSize - (4 + n * 16));
    };
    if (!out.Write(header, sizeof header) || !copy(_src, _dirOff, dirAndHashSize, false) || !writeFileTable() ||
        !copy(_src, _nameOff, namesSize, false) || !out.Write(zeros, pad)) {
        error = "表を書き込めません";
        return false;
    }

    // 1 ファイル分の新しい中身を書く
    auto writeContent = [&](const Change &ch) {
        const Arc0Content c = content(ch.index);
        if (c.kind == Arc0Content::Memory) {
            if (!c.memory->empty() && !out.Write(c.memory->data(), c.memory->size())) return false;
            done += c.memory->size();
            if (progress) progress(done, newDataSize);
            return true;
        }
        if (c.kind == Arc0Content::External) return copy(c.source, c.offset, c.size, true);
        return copy(_src, _dataOffset + ch.oldOff, ch.oldSize, true);
    };
    // データ: 元の領域を写しながら、その場で差し替えるものを入れる
    uint64_t cursor = 0;   // 元のデータ領域の中の、次に写す位置
    for (const Change &ch : changes) {
        if (ch.append) continue;
        if (ch.oldOff < cursor) continue;   // 重なり（普通は無い）
        if (!copy(_src, _dataOffset + cursor, ch.oldOff - cursor, true) || !writeContent(ch) ||
            !zerosOut(ch.newSlot - ch.newSize)) {
            if (error.empty()) error = "書き込みに失敗しました: " + PathOf(ch.index);
            return false;
        }
        cursor = ch.oldOff + ch.oldSlot;
    }
    if (cursor < oldDataSize && !copy(_src, _dataOffset + cursor, oldDataSize - cursor, true)) { error = "書き込みに失敗しました"; return false; }
    // 末尾に足すもの
    uint64_t at = uint64_t(int64_t(oldDataSize) + shift);
    for (const Change &ch : changes) {
        if (!ch.append) continue;
        if (!zerosOut(ch.newOff - at) || !writeContent(ch)) { error = "書き込みに失敗しました: " + PathOf(ch.index); return false; }
        at = ch.newOff + ch.newSize;
    }
    return true;
}
} // namespace rnd
