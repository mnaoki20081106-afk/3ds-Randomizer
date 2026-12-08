#include "Arc0.hpp"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <array>
#include <functional>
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

// keepNamesIn の 1 つがフォルダ名に合うか。"data/res/map/*" のように * で終わるものは頭が合えばよい
bool KeepMatches(const std::string &keep, const char *dir) {
    const std::string k = Normalize(keep);
    if (!k.empty() && k.back() == '*') return std::strncmp(dir, k.c_str(), k.size() - 1) == 0;
    return k == dir;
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

bool ChunkBytes::Push(uint8_t b) {
    if (_size % kChunk == 0) {
        if (_size / kChunk == _c.size()) {
            if (!Room(kChunk)) return false;
            _c.emplace_back();
            _c.back().reserve(kChunk);
        }
    }
    _c[_size / kChunk].push_back(b);
    _size++;
    return true;
}
bool ChunkBytes::Append(const uint8_t *p, size_t n) {
    for (size_t i = 0; i < n; i++) if (!Push(p[i])) return false;
    return true;
}
void ChunkBytes::Truncate(size_t n) {
    if (n >= _size) return;
    _c.resize((n + kChunk - 1) / kChunk);
    if (!_c.empty()) _c.back().resize(n - (_c.size() - 1) * kChunk);
    _size = n;
    if (_c.size() * kChunk > _size && !_c.empty()) { _c.back().shrink_to_fit(); }
}

namespace {
// LZ10 の本体: 圧縮されたものを src から 16KB ずつ読み、put(b) / back(disp) / size() で書く
template <class Out>
bool Lz10Core(Source &src, uint64_t off, uint64_t size, uint32_t outSize, Out &out) {
    uint8_t buf[16 * 1024];
    uint64_t pos = 4, bufAt = 0;
    size_t bufLen = 0;
    auto get = [&](uint8_t &b) {
        if (pos >= size) return false;
        if (pos < bufAt || pos >= bufAt + bufLen) {
            bufAt = pos;
            bufLen = size_t(size - pos < sizeof buf ? size - pos : sizeof buf);
            if (!src.Read(off + pos, buf, bufLen)) { bufLen = 0; return false; }
        }
        b = buf[pos - bufAt];
        pos++;
        return true;
    };
    int mask = 0, flags = 0;
    while (out.Size() < outSize) {
        uint8_t b;
        if (mask == 0) {
            if (!get(b)) break;
            flags = b;
            mask = 0x80;
        }
        if ((flags & mask) == 0) {
            if (!get(b)) break;
            if (!out.Put(b)) return false;
        } else {
            uint8_t hi, lo;
            if (!get(hi) || !get(lo)) break;
            const int v = (hi << 8) | lo;
            const size_t disp = (v & 0xFFF) + 1;
            const int count = (v >> 12) + 3;
            for (int k = 0; k < count && out.Size() < outSize; k++)
                if (out.Size() >= disp && !out.Put(out.Back(disp))) return false;
        }
        mask >>= 1;
    }
    return true;
}
struct VecOut2 {
    Bytes &b;
    size_t Size() const { return b.size(); }
    bool Put(uint8_t x) { b.push_back(x); return true; }
    uint8_t Back(size_t d) const { return b[b.size() - d]; }
};
struct ChunkOut {
    ChunkBytes &b;
    size_t Size() const { return b.size(); }
    bool Put(uint8_t x) { return b.Push(x); }
    uint8_t Back(size_t d) const { return b.Get(b.size() - d); }
};
} // namespace

// LZ10（方式 1）を、圧縮されたものを全部メモリに置かずに展開する（16KB ずつ読む）。
// 展開したもの（out）だけをメモリに持つ。中身は Level5Decompress と同じ
bool Lz10FromSource(Source &src, uint64_t off, uint64_t size, uint32_t outSize, Bytes &out) {
    out.clear();
    out.reserve(outSize);
    VecOut2 o{out};
    return Lz10Core(src, off, size, outSize, o);
}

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
        uint8_t head[4];
        if (size < 4 || !src.Read(off, head, 4)) { error = std::string(what) + "を読めません"; return false; }
        if ((head[0] & 7) == 0) {
            // 無圧縮（このプラグインが書いた fa のファイル表など）: 展開したものと同じなので、直接読む（2 つ分のメモリを使わない）
            const uint64_t n = std::min<uint64_t>(Level5Size(head), size - 4);
            if (!Room(size_t(n))) {
                char b[128];
                std::snprintf(b, sizeof b, "%s: メモリが足りません（約 %u KB 必要）", what, unsigned(n / 1024));
                error = b;
                return false;
            }
            Bytes().swap(plain);
            if (!ReadBlock(src, off + 4, n, plain)) { error = std::string(what) + "を読めません"; return false; }
            return true;
        }
        if ((head[0] & 7) >= 1 && (head[0] & 7) <= 5) {
            // LZ10・Huffman・RLE・zlib: 圧縮されたものは少しずつ読み、展開したものだけを持つ（妖怪ウォッチ3 のように表が大きい fa のため）
            const uint32_t need = Level5Size(head);
            if (!Room(size_t(need) + 4096)) {
                char b[128];
                std::snprintf(b, sizeof b, "%s: メモリが足りません（展開に約 %u KB 必要）", what, unsigned(need / 1024));
                error = b;
                return false;
            }
            Bytes().swap(plain);
            plain.reserve(need);
            const bool ok = (head[0] & 7) == 1 ? Lz10FromSource(src, off, size, need, plain)
                                               : Level5StreamFromSource(src, off, size, [&](const uint8_t *p, size_t n) { plain.insert(plain.end(), p, p + n); });
            if (!ok) { error = std::string(what) + "を展開できません"; return false; }
            return true;
        }
        error = std::string(what) + "の圧縮方式が分かりません";
        return false;
    };

    // ファイル表: どの方式でも fa から少しずつ読む
    auto readFileTable = [&](size_t want) {
        const char *what = "ファイル表";
        const uint64_t off = _fileOff, size = _nameOff - _fileOff;
        _fileTable.Clear();
        uint8_t head[4];
        if (size < 4 || !src.Read(off, head, 4)) { error = std::string(what) + "を読めません"; return false; }
        const int method = head[0] & 7;
        const uint32_t plainSize = Level5Size(head);
        bool ok = true, room = true;
        if (method == 0) {
            uint8_t buf[16 * 1024];
            const uint64_t n = std::min<uint64_t>(plainSize, size - 4);
            for (uint64_t p = 0; ok && room && p < n;) {
                const size_t k = size_t(n - p < sizeof buf ? n - p : sizeof buf);
                ok = src.Read(off + 4 + p, buf, k);
                room = ok && _fileTable.Append(buf, k);
                p += k;
            }
        } else if (method == 1) {
            ChunkOut o{_fileTable};
            room = Lz10Core(src, off, size, plainSize, o);
        } else {   // Huffman・RLE・zlib: fa から 16KB ずつ読みながら展開する
            ok = Level5StreamFromSource(src, off, size, [&](const uint8_t *p, size_t n) {
                if (room && _fileTable.size() < want) room = _fileTable.Append(p, std::min(n, want - _fileTable.size()));
            });
        }
        if (!room) {
            char b[128];
            std::snprintf(b, sizeof b, "%s: メモリが足りません（展開に約 %u KB 必要・方式 %d）", what, unsigned(want / 1024), method);
            error = b;
            _fileTable.Clear();
            return false;
        }
        if (!ok) { error = std::string(what) + "を展開できません"; return false; }
        if (_fileTable.size() < want) { error = "ファイル表が短すぎます"; return false; }
        _fileTable.Truncate(want);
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

    // ファイル表は 64KB ずつに分けて持つ（展開したものに大きなひとかたまりは要らない。妖怪ウォッチ3 は 876KB ある）
    if (!readFileTable(size_t(fileCount) * 16)) {
        char b[96];
        std::snprintf(b, sizeof b, "\n（ファイル %d 個・フォルダ %d 個・展開すると %u KB）", fileCount, dirCount, unsigned(size_t(fileCount) * 16 / 1024));
        error += b;
        return false;
    }
    _fileDir.assign(fileCount, 0xFFFF);
    for (int di = 0; di < dirCount; di++)
        for (int k = 0; k < _dirs[di].fileCount; k++) {
            const int idx = _dirs[di].firstFileIndex + k;
            if (idx < fileCount) _fileDir[idx] = uint16_t(di);
        }

    // 名前表: 全体（展開すると数百 KB）をメモリに持たず、展開しながら必要な名前だけを拾う。
    // フォルダ名と、残すフォルダのファイル名だけを取り出し、全ファイルの CRC を確かめる
    const uint64_t nameSize = _dataOffset - _nameOff;
    // 圧縮分も fa から少しずつ読む（どの方式でも）
    uint8_t nameHead[4];
    if (nameSize < 4 || !src.Read(_nameOff, nameHead, 4)) { error = "名前表を読めません"; return false; }
    _nameTableSize = Level5Size(nameHead);
    _nameMethod = nameHead[0] & 7;
    const NameStream stream = [&](const std::function<void(const uint8_t *, size_t)> &sink) {
        return Level5StreamFromSource(src, _nameOff, nameSize, sink);
    };
    error.clear();
    _nameMode = 0;
    bool ordered = true;
    const bool room = Room(RingNeed);
    if (room && !ForceFullNames() && ScanNames(stream, _nameTableSize, keepNamesIn, ordered, error)) return true;
    if (!error.empty()) return false;
    _nameMode = !room ? 3 : ForceFullNames() ? 1 : ordered ? 2 : 1;
    if (!room) { error = "名前表: メモリが足りません（少しずつ展開するのに約 100 KB 必要）"; return false; }
    // 名前の並びが想定と違う、または CRC が合わない fa: 全部展開する（CRC が合わない時は名前を全部残す）
    Bytes names;
    if (!readTable(_nameOff, nameSize, names, "名前表")) return false;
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
            if (KeepMatches(keep, dir.c_str()) && end <= names.size())
                _keptNames.emplace_back(di, Bytes(names.begin() + d.fileNameStart, names.begin() + end));
    }
    if (_crcOk) Bytes().swap(names);
    else _names = std::move(names);   // CRC で探せないので、名前を全部残す
    SortDirs();
    return true;
}

void Arc0::SortDirs() {
    const int dirCount = int(_dirs.size());
    _dirSorted.resize(dirCount);
    for (int i = 0; i < dirCount; i++) _dirSorted[i] = uint16_t(i);
    std::sort(_dirSorted.begin(), _dirSorted.end(),
              [&](uint16_t a, uint16_t b) { return std::strcmp(_dirNameBlob.c_str() + _dirNameAt[a], _dirNameBlob.c_str() + _dirNameAt[b]) < 0; });
}

namespace {
// 名前表を展開しながら、欲しい位置から始まる文字列（\0 まで）を拾う。
// next(off, tag) は欲しい位置を小さい順に返す（終われば false）。順になっていなければ ordered=false にする。
// done(tag, 文字列, \0 で終わっていたか)。表の外の位置は空の文字列（\0 で終わっていない扱い）
bool ScanStrings(const NameStream &stream, const std::function<bool(uint64_t &, int64_t &)> &next,
                 const std::function<void(int64_t, const std::string &, bool)> &done, bool &ordered) {
    struct P {
        uint64_t off;
        int64_t tag;
    };
    std::vector<P> pending;
    std::string buf;
    uint64_t pos = 0, nOff = 0;
    int64_t nTag = 0;
    ordered = true;
    bool have = next(nOff, nTag);
    auto advance = [&]() {
        const uint64_t prev = nOff;
        have = next(nOff, nTag);
        if (have && nOff < prev) { ordered = false; have = false; }
    };
    auto finish = [&](bool terminated) {
        for (const P &q : pending) done(q.tag, buf.substr(size_t(q.off - pending[0].off)), terminated);
        pending.clear();
        buf.clear();
    };
    auto sink = [&](const uint8_t *p, size_t len) {
        for (size_t i = 0; i < len && ordered; i++, pos++) {
            while (have && nOff == pos) {
                pending.push_back({nOff, nTag});
                advance();
            }
            if (pending.empty()) continue;
            if (p[i] == 0) finish(true);
            else buf += char(p[i]);
        }
    };
    if (!stream(sink)) return false;
    if (!ordered) return true;
    finish(false);
    while (have) {
        done(nTag, std::string(), false);
        advance();
    }
    return true;
}

uint64_t AbsOff(int32_t start, uint32_t add) { return start < 0 ? UINT64_MAX : uint64_t(start) + add; }
} // namespace

// 名前表を展開しながら読む（全体を持たない）。名前の並びが想定（フォルダごとにまとまっている）と違う、
// または CRC が合わない時は false（error は空）。展開できない時は false で error に理由
bool Arc0::ScanNames(const NameStream &raw, uint64_t tableSize, const std::vector<std::string> &keepNamesIn, bool &ordered, std::string &error) {
    const int dirCount = int(_dirs.size());
    const size_t fileCount = FileCount();
    _dirNameBlob.clear();
    _dirNameAt.assign(dirCount, 0);
    _keptNames.clear();
    _crcOk = true;

    // 残すフォルダは、フォルダ表の CRC で見当をつけて最初の 1 回で拾う（名前が分かってから確かめる）
    std::vector<uint32_t> keepCrc;
    for (const std::string &keep : keepNamesIn) {
        const std::string k = Normalize(keep);
        keepCrc.push_back(Crc32(k.data(), k.size()));
    }
    struct Kept {
        int dir;
        Bytes names;
        bool ok;
    };
    std::vector<Kept> kept;
    auto keptOf = [&](int di) -> Kept * {
        for (Kept &k : kept)
            if (k.dir == di) return &k;
        return nullptr;
    };
    auto store = [&](Kept &k, uint32_t at, const std::string &n, bool terminated) {
        if (!terminated || uint64_t(at) + n.size() + 1 > tableSize) { k.ok = false; return; }
        if (k.names.size() < at + n.size() + 1) k.names.resize(at + n.size() + 1, 0);
        std::memcpy(k.names.data() + at, n.data(), n.size());
    };

    // フォルダの順（名前の位置の順）
    std::vector<uint16_t> order(dirCount);
    for (int i = 0; i < dirCount; i++) order[i] = uint16_t(i);
    auto first = [&](int di) { return std::min(AbsOff(_dirs[di].dirNameStart, 0), AbsOff(_dirs[di].fileNameStart, 0)); };
    std::sort(order.begin(), order.end(), [&](uint16_t a, uint16_t b) { return first(a) < first(b); });

    // 1 フォルダ分の欲しい位置（フォルダ名 + ファイル名）を作って、小さい順に返す
    std::vector<std::pair<uint64_t, int64_t>> cur;
    size_t curAt = 0, nextDir = 0;
    auto build = [&](int di, bool withDirName) {
        cur.clear();
        curAt = 0;
        const Arc0Dir &d = _dirs[di];
        if (withDirName) cur.push_back({AbsOff(d.dirNameStart, 0), -1 - int64_t(di)});
        for (int k = 0; k < d.fileCount; k++) {
            const size_t idx = size_t(d.firstFileIndex) + k;
            if (idx >= fileCount) break;
            cur.push_back({AbsOff(d.fileNameStart, FileAt(int(idx)).nameOffsetInFolder), (int64_t(di) << 32) | int64_t(idx)});
        }
        std::stable_sort(cur.begin(), cur.end(), [](const std::pair<uint64_t, int64_t> &a, const std::pair<uint64_t, int64_t> &b) {
            return a.first < b.first;
        });
    };
    auto next = [&](uint64_t &off, int64_t &tag) {
        while (curAt >= cur.size()) {
            if (nextDir >= order.size()) return false;
            build(order[nextDir++], true);
        }
        off = cur[curAt].first;
        tag = cur[curAt].second;
        curAt++;
        return true;
    };
    std::vector<bool> nameDone(dirCount, false);
    auto done = [&](int64_t tag, const std::string &n, bool terminated) {
        if (tag < 0) {
            const int di = int(-1 - tag);
            if (nameDone[di]) return;
            nameDone[di] = true;
            _dirNameAt[di] = uint32_t(_dirNameBlob.size());
            _dirNameBlob += n;
            _dirNameBlob += '\0';
            return;
        }
        const int di = int(tag >> 32);
        const int idx = int(tag & 0xFFFFFFFF);
        const Arc0File f = FileAt(idx);
        if (Crc32(n.data(), n.size()) != f.crc32) _crcOk = false;
        if (std::find(keepCrc.begin(), keepCrc.end(), _dirs[di].crc32) != keepCrc.end()) {
            Kept *k = keptOf(di);
            if (!k) {
                kept.push_back({di, Bytes(), true});
                k = &kept.back();
            }
            store(*k, f.nameOffsetInFolder, n, terminated);
        }
    };
    if (!ScanStrings(raw, next, done, ordered)) { error = "名前表を展開できません"; return false; }
    if (!ordered || !_crcOk) return false;
    SortDirs();

    // 残すフォルダを名前で確かめる。CRC の見当で拾えていないフォルダ（"…*" の頭で決めるものを含む）は、
    // まとめてもう一度だけ展開して拾う
    std::vector<int> want;
    for (int di = 0; di < dirCount; di++) {
        const char *dn = _dirNameBlob.c_str() + _dirNameAt[di];
        bool match = false;
        for (const std::string &keep : keepNamesIn) match |= KeepMatches(keep, dn);
        if (!match) continue;
        if (Kept *k = keptOf(di)) { if (k->ok) _keptNames.emplace_back(di, std::move(k->names)); continue; }
        want.push_back(di);
    }
    if (!want.empty()) {
        std::vector<Kept> again;
        std::vector<std::pair<uint64_t, int64_t>> all;
        for (int di : want) {
            again.push_back({di, Bytes(), true});
            build(di, false);
            all.insert(all.end(), cur.begin(), cur.end());
        }
        std::stable_sort(all.begin(), all.end(), [](const std::pair<uint64_t, int64_t> &a, const std::pair<uint64_t, int64_t> &b) {
            return a.first < b.first;
        });
        cur = std::move(all);
        curAt = 0;
        nextDir = order.size();
        auto add = [&](int64_t tag, const std::string &n, bool terminated) {
            const int di = int(tag >> 32);
            for (Kept &k : again)
                if (k.dir == di) { store(k, FileAt(int(tag & 0xFFFFFFFF)).nameOffsetInFolder, n, terminated); break; }
        };
        bool ord = true;
        if (!cur.empty() && !ScanStrings(raw, next, add, ord)) { error = "名前表を展開できません"; return false; }
        for (Kept &k : again)
            if (k.ok) _keptNames.emplace_back(k.dir, std::move(k.names));
    }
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
    if (_union) {
        // 統合した表の位置 → 差し込んだ名前か、本体の名前表の位置か
        if (_dirs[dir].fileNameStart < 0) return nullptr;
        const uint64_t at = uint64_t(_dirs[dir].fileNameStart) + nameOffsetInFolder;
        for (const NameIns &q : _nameIns)
            if (at >= q.newPos && at < uint64_t(q.newPos) + q.len) return reinterpret_cast<const char *>(_extraNames.data() + q.extraOff + (at - q.newPos));
        auto toBase = [&](uint64_t x) {
            for (const NameIns &q : _nameIns) if (q.newPos + uint64_t(q.len) <= x) x -= q.len;
            return x;
        };
        const uint64_t b = toBase(at), bf = toBase(uint64_t(_dirs[dir].fileNameStart));
        for (const auto &k : _keptNames)
            if (k.first == dir) return b - bf < k.second.size() ? reinterpret_cast<const char *>(k.second.data() + (b - bf)) : nullptr;
        return nullptr;
    }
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

// 更新データの fa にだけあるフォルダ・ファイルを足す。
// 表の形（元の exe の ARC0.Save と同じ決まり）: フォルダ表は CRC 順、ハッシュ表はフォルダの CRC を同じ順で、
// 1 フォルダのファイルはファイル表で続けて置き CRC 順。足した名前は名前表の後ろに続ける（名前の位置は 4 バイトの数なので届く）。
// 本体のフォルダ・ファイルの並び・中身・名前の位置は変えない（ファイル番号だけ、足した分ずれる）
bool Arc0::AddUpdate(const Arc0 &up, Source &joined, uint64_t updateAt, int &added, std::string &error) {
    added = 0;
    if (_union) { error = "更新データはもう合わせてあります"; return false; }
    if (!_crcOk || !up._crcOk) { error = "fa の名前の CRC が合わないので、更新データと合わせられません"; return false; }
    const int dirCount = int(_dirs.size());
    const size_t n = FileCount();
    if (int16_t(RdU16(_header + 0x1A)) != dirCount) { error = "fa のハッシュ表の数がフォルダの数と違います（この形には未対応）"; return false; }
    for (int i = 1; i < dirCount; i++)
        if (_dirs[i - 1].crc32 >= _dirs[i].crc32) { error = "fa のフォルダ表が CRC 順ではありません（この形には未対応）"; return false; }
    const uint64_t baseSize = _src->Size();
    if (updateAt < baseSize || updateAt % 16 != 0) { error = "更新データをつなぐ位置が不正です"; return false; }
    // 本体のファイル表を、フォルダごとに隙間・重なりなく並んでいるか確かめる（並べ直しの前提）
    std::vector<uint16_t> tiling;
    for (int i = 0; i < dirCount; i++) {
        if (_dirs[i].fileCount < 0) { error = "fa のフォルダ表が不正です"; return false; }
        tiling.push_back(uint16_t(i));
    }
    std::stable_sort(tiling.begin(), tiling.end(), [&](uint16_t a, uint16_t b) {
        const size_t fa = _dirs[a].fileCount ? _dirs[a].firstFileIndex : SIZE_MAX, fb = _dirs[b].fileCount ? _dirs[b].firstFileIndex : SIZE_MAX;
        return fa < fb;
    });
    {
        size_t at = 0;
        for (uint16_t d : tiling) {
            if (_dirs[d].fileCount == 0) continue;
            if (_dirs[d].firstFileIndex != at) { error = "fa のファイル表の並びが想定と違います（この形には未対応）"; return false; }
            at += size_t(_dirs[d].fileCount);
        }
        if (at != n) { error = "fa のファイル表の並びが想定と違います（この形には未対応）"; return false; }
    }

    // 足すもの
    struct NewFile {
        int dir;              // 足した後のフォルダ番号（並べ替え前: 本体は 0..dirCount-1、足したフォルダはその後ろ）
        uint32_t crc, offset, size;
        const char *name;
    };
    struct NewDir {
        uint32_t crc;
        const char *name;
    };
    std::vector<NewDir> newDirs;
    std::vector<NewFile> newFiles;
    for (int ud = 0; ud < int(up._dirs.size()); ud++) {
        const char *dn = up._dirNameBlob.c_str() + up._dirNameAt[ud];
        const int bd = FindDir(dn);
        int target = bd;
        if (bd < 0) {
            target = dirCount + int(newDirs.size());
            newDirs.push_back({up._dirs[ud].crc32, dn});
        }
        const Arc0Dir &d = up._dirs[ud];
        for (int k = 0; k < d.fileCount; k++) {
            const size_t idx = size_t(d.firstFileIndex) + k;
            if (idx >= up.FileCount()) break;
            const Arc0File f = up.FileAt(int(idx));
            if (bd >= 0 && FindInDir(bd, f.crc32, nullptr) >= 0) continue;
            const char *name = up.NameIn(ud, f.nameOffsetInFolder);
            if (!name) { error = std::string("更新データのファイル名を読めません: ") + dn; return false; }
            const uint64_t off = updateAt + up._dataOffset + f.offset - _dataOffset;
            if (off + f.size > 0xFFFFFFFFull) { error = "fa が大きすぎます"; return false; }
            newFiles.push_back({target, f.crc32, uint32_t(off), f.size, name});
        }
    }
    const size_t total = n + newFiles.size();
    const int totalDirs = dirCount + int(newDirs.size());
    if (totalDirs > 0x7FFF) { error = "フォルダが多すぎます"; return false; }

    // 名前は、足すファイルのあるフォルダごとに「そのフォルダの名前のすぐ後ろ」へ差し込み、足したフォルダの名前は最後に置く。
    // 名前表がフォルダごとにまとまったままなので、書き出した fa も名前表を少しずつ読める
    const uint64_t baseNames = _nameTableSize;
    struct Chunk {
        uint64_t basePos;     // 本体の名前表のこの位置の前に差し込む
        int dir;              // 足すファイルのある本体のフォルダ（足したフォルダの分は -1）
        Bytes bytes;
    };
    std::vector<Chunk> chunks;
    std::vector<uint32_t> relOff(newFiles.size());   // 差し込むかたまりの中の位置
    auto put = [](Bytes &b, const char *s) { const size_t k = std::strlen(s); b.insert(b.end(), s, s + k + 1); };
    {
        // 本体のフォルダで足すファイルのあるもの: そのフォルダの最後の名前の始まり（maxStart）より後の、表の中で次の名前の始まりに差し込む
        std::vector<int> touched;
        for (const NewFile &f : newFiles)
            if (f.dir < dirCount && std::find(touched.begin(), touched.end(), f.dir) == touched.end()) touched.push_back(f.dir);
        std::vector<uint64_t> maxStart(touched.size()), nextStart(touched.size(), baseNames);
        for (size_t t = 0; t < touched.size(); t++) {
            const Arc0Dir &d = _dirs[size_t(touched[t])];
            if (d.fileNameStart < 0) { error = "fa のフォルダ表が不正です"; return false; }
            uint64_t m = d.dirNameStart >= 0 ? uint64_t(d.dirNameStart) : 0;
            for (int k = 0; k < d.fileCount; k++) m = std::max<uint64_t>(m, uint64_t(d.fileNameStart) + FileAt(d.firstFileIndex + k).nameOffsetInFolder);
            maxStart[t] = m;
        }
        auto see = [&](uint64_t pos) {
            for (size_t t = 0; t < touched.size(); t++)
                if (pos > maxStart[t] && pos < nextStart[t]) nextStart[t] = pos;
        };
        if (!touched.empty())
            for (int di = 0; di < dirCount; di++) {
                const Arc0Dir &d = _dirs[size_t(di)];
                if (d.dirNameStart >= 0) see(uint64_t(d.dirNameStart));
                if (d.fileNameStart < 0) continue;
                for (int k = 0; k < d.fileCount; k++) see(uint64_t(d.fileNameStart) + FileAt(d.firstFileIndex + k).nameOffsetInFolder);
            }
        for (size_t t = 0; t < touched.size(); t++) {
            Chunk c{nextStart[t], touched[t], Bytes()};
            for (size_t k = 0; k < newFiles.size(); k++)
                if (newFiles[k].dir == touched[t]) { relOff[k] = uint32_t(c.bytes.size()); put(c.bytes, newFiles[k].name); }
            chunks.push_back(std::move(c));
        }
        // 足したフォルダ: 最後に、フォルダ名とそのファイル名をまとめて
        Chunk tail{baseNames, -1, Bytes()};
        for (size_t i = 0; i < newDirs.size(); i++) {
            put(tail.bytes, newDirs[i].name);
            for (size_t k = 0; k < newFiles.size(); k++)
                if (newFiles[k].dir == dirCount + int(i)) { relOff[k] = uint32_t(tail.bytes.size()); put(tail.bytes, newFiles[k].name); }
        }
        if (!tail.bytes.empty()) chunks.push_back(std::move(tail));
        std::stable_sort(chunks.begin(), chunks.end(), [](const Chunk &x, const Chunk &y) { return x.basePos < y.basePos; });
    }
    // 位置の付け替え: 本体の位置 x は、x 以前に差し込んだ分だけ後ろへ
    std::vector<NameIns> ins;
    Bytes extra;
    {
        uint64_t shift = 0;
        for (const Chunk &c : chunks) {
            ins.push_back({uint32_t(c.basePos), uint32_t(c.basePos + shift), uint32_t(extra.size()), uint32_t(c.bytes.size())});
            extra.insert(extra.end(), c.bytes.begin(), c.bytes.end());
            shift += c.bytes.size();
        }
    }
    if (baseNames + extra.size() > 0x1FFFFFFFull) { error = "名前表が大きすぎます"; return false; }
    auto toNew = [&](uint64_t x) {
        uint64_t add = 0;
        for (const NameIns &q : ins) if (q.basePos <= x) add += q.len;
        return x + add;
    };
    std::vector<Arc0Dir> dirs(_dirs);
    std::vector<uint32_t> nameAt(_dirNameAt);
    std::string blob = _dirNameBlob;
    for (Arc0Dir &d : dirs) {
        if (d.dirNameStart >= 0) d.dirNameStart = int32_t(toNew(uint64_t(d.dirNameStart)));
        if (d.fileNameStart >= 0) d.fileNameStart = int32_t(toNew(uint64_t(d.fileNameStart)));
    }
    std::vector<uint32_t> newNameOff(newFiles.size());
    auto chunkOf = [&](int dir) -> const NameIns * {
        for (size_t c = 0; c < chunks.size(); c++) if (chunks[c].dir == dir) return &ins[c];
        return nullptr;
    };
    const NameIns *tailIns = chunkOf(-1);
    {
        uint64_t at = tailIns ? tailIns->newPos : 0;   // 足したフォルダの名前は、tail の中を順に
        for (size_t i = 0; i < newDirs.size(); i++) {
            Arc0Dir d{};
            d.crc32 = newDirs[i].crc;
            d.dirNameStart = int32_t(at);
            at += std::strlen(newDirs[i].name) + 1;
            d.fileNameStart = int32_t(at);
            for (size_t k = 0; k < newFiles.size(); k++)
                if (newFiles[k].dir == dirCount + int(i)) {
                    newNameOff[k] = uint32_t(tailIns->newPos + relOff[k] - uint64_t(d.fileNameStart));
                    at = tailIns->newPos + relOff[k] + std::strlen(newFiles[k].name) + 1;
                }
            dirs.push_back(d);
            nameAt.push_back(uint32_t(blob.size()));
            blob += newDirs[i].name;
            blob += '\0';
        }
    }
    for (size_t k = 0; k < newFiles.size(); k++) {
        if (newFiles[k].dir >= dirCount) continue;
        const NameIns *q = chunkOf(newFiles[k].dir);
        newNameOff[k] = uint32_t(q->newPos + relOff[k] - uint64_t(dirs[size_t(newFiles[k].dir)].fileNameStart));
    }

    // ファイル表: 本体の並びのまま、フォルダごとに足すファイルを CRC 順に混ぜる（足したフォルダは最後）。
    // 後ろから詰める（新しい位置は元の位置より前にならないので、まだ読んでいない所を上書きしない）
    if (!Room(newFiles.size() * 16 + 4096)) { error = "更新データを合わせる: メモリが足りません"; return false; }
    static const uint8_t zero16[16] = {};
    for (size_t i = n; i < total; i++)
        if (!_fileTable.Append(zero16, 16)) { _fileTable.Truncate(n * 16); error = "更新データを合わせる: メモリが足りません"; return false; }
    std::vector<int> order(tiling.begin(), tiling.end());
    for (int i = dirCount; i < totalDirs; i++) order.push_back(i);
    // 1 フォルダ分ずつ（後ろから）
    size_t end = total;
    std::vector<std::array<uint32_t, 4>> tmp;
    for (size_t oi = order.size(); oi-- > 0;) {
        const int di = order[oi];
        Arc0Dir &d = dirs[size_t(di)];
        tmp.clear();
        if (di < dirCount)
            for (int k = 0; k < d.fileCount; k++) {
                const uint8_t *p = _fileTable.At((size_t(d.firstFileIndex) + k) * 16);
                tmp.push_back({RdU32(p), RdU32(p + 4), RdU32(p + 8), RdU32(p + 12)});
            }
        for (size_t k = 0; k < newFiles.size(); k++)
            if (newFiles[k].dir == di) tmp.push_back({newFiles[k].crc, newNameOff[k], newFiles[k].offset, newFiles[k].size});
        std::stable_sort(tmp.begin(), tmp.end(), [](const std::array<uint32_t, 4> &a, const std::array<uint32_t, 4> &b) { return a[0] < b[0]; });
        if (tmp.size() > 0x7FFF) { error = "1 つのフォルダのファイルが多すぎます"; return false; }
        const size_t first = end - tmp.size();
        for (size_t k = 0; k < tmp.size(); k++) {
            uint8_t *p = _fileTable.AtMut((first + k) * 16);
            for (int q = 0; q < 4; q++) WrU32(p + q * 4, tmp[k][q]);
        }
        if (!tmp.empty() && first > 0xFFFF) { error = "ファイルが多すぎます（この形には未対応）"; return false; }
        d.firstFileIndex = uint16_t(tmp.empty() ? (first > 0xFFFF ? 0xFFFF : first) : first);
        d.fileCount = int16_t(tmp.size());
        end = first;
    }
    if (end != 0) { error = "更新データを合わせられません（ファイル表）"; return false; }

    // 足したフォルダのサブフォルダの数・最初のサブフォルダの番号（元の exe の ARC0.Save と同じ決め方。本体のフォルダはそのまま）
    auto nameOf = [&](int i) { return blob.c_str() + nameAt[size_t(i)]; };
    for (int i = dirCount; i < totalDirs; i++) {
        const std::string me = nameOf(i);
        int sub = 0;
        for (int j = 0; j < totalDirs; j++) {
            const char *o = nameOf(j);
            const size_t ol = std::strlen(o);
            if (ol <= me.size() || std::strncmp(o, me.c_str(), me.size()) != 0) continue;
            const char *rest = o + me.size();
            const char *slash = std::strchr(rest, '/');
            if (slash && slash[1] == 0) sub++;
        }
        dirs[size_t(i)].dirCount = int16_t(sub);
    }
    // CRC 順に並べる
    std::vector<int> byCrc(static_cast<size_t>(totalDirs));
    for (int i = 0; i < totalDirs; i++) byCrc[size_t(i)] = i;
    std::stable_sort(byCrc.begin(), byCrc.end(), [&](int a, int b) { return dirs[size_t(a)].crc32 < dirs[size_t(b)].crc32; });
    std::vector<Arc0Dir> sorted;
    std::vector<uint32_t> sortedAt;
    std::vector<int> newIndex(static_cast<size_t>(totalDirs));
    uint32_t firstDir = 0;
    for (size_t k = 0; k < byCrc.size(); k++) {
        Arc0Dir d = dirs[size_t(byCrc[k])];
        if (k > 0 && sorted.back().crc32 == d.crc32) { error = "更新データのフォルダの CRC が本体と重なっています"; return false; }
        if (byCrc[k] >= dirCount) d.firstDirIndex = uint16_t(firstDir);
        firstDir += uint32_t(d.dirCount > 0 ? d.dirCount : 0);
        newIndex[size_t(byCrc[k])] = int(k);
        sorted.push_back(d);
        sortedAt.push_back(nameAt[size_t(byCrc[k])]);
    }
    for (auto &k : _keptNames) k.first = newIndex[size_t(k.first)];
    _dirs = std::move(sorted);
    _dirNameAt = std::move(sortedAt);
    _dirNameBlob = std::move(blob);
    _fileDir.assign(total, 0xFFFF);
    for (int di = 0; di < totalDirs; di++)
        for (int k = 0; k < _dirs[size_t(di)].fileCount; k++) _fileDir[size_t(_dirs[size_t(di)].firstFileIndex) + k] = uint16_t(di);
    SortDirs();
    _extraNames = std::move(extra);
    _nameIns = std::move(ins);
    _baseNameSize = uint32_t(baseNames);
    _dataEnd = baseSize - _dataOffset;
    _src = &joined;
    _addedDirs = int(newDirs.size());
    _addedFiles = int(newFiles.size());
    _union = true;
    added = _addedFiles;
    return true;
}

// 書き出し。全ファイル分の作業配列は作らない（数万ファイルあるので、1 件 10 数バイトでも数百 KB になる）。
// 元のデータ領域をそのまま写し、変えたファイルだけ差し替える。差し替えで大きさが変わったら、後ろを 16 バイト単位でずらす
// （並び・すき間・共有はそのまま）。ほかと中身を共有しているファイルを変える時は、共有を壊さないよう末尾に足す
bool Arc0::Write(Sink &out, const std::function<Arc0Content(int)> &content,
                 const std::function<void(uint64_t, uint64_t)> &progress, std::string &error) const {
    const size_t n = FileCount();
    // 写すかたまり。空きがひとかたまりで取れない時（メモリが細切れの時）は小さくする（遅くなるだけ）
    size_t kChunk = 128 * 1024;
    while (kChunk > 16 * 1024 && !Room(kChunk + 16 * 1024)) kChunk /= 2;
    if (!Room(kChunk + 16 * 1024)) {
        error = "書き出し: メモリが足りません（約 32 KB 必要）";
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
        bool reserve = false; // 余裕を取る
        bool original = false;
    };
    // 本体のデータ領域の大きさ（更新データと合わせた表なら、それより後ろは更新データの fa の中。そこのファイルは必ず末尾に足す）
    const uint64_t oldDataSize = _union ? _dataEnd : _src->Size() - _dataOffset;
    std::vector<Change> changes;
    for (size_t i = 0; i < n; i++) {
        const Arc0Content c = content(int(i));
        const Arc0File f = FileAt(int(i));
        const bool outside = f.offset >= oldDataSize;
        if (c.kind == Arc0Content::Original && !c.unique && !c.reserve && !outside) continue;
        const uint32_t ns = c.kind == Arc0Content::Memory ? uint32_t(c.memory->size()) : c.kind == Arc0Content::External ? c.size : f.size;
        Change ch{int(i), f.offset, f.size, ns, outside};
        ch.reserve = c.reserve;
        ch.original = c.kind == Arc0Content::Original;
        changes.push_back(ch);
    }
    // ほかのファイルと同じ位置を使っているものは末尾に足す。そうでなければ、元の場所の広さ（次のファイルまで）を調べる。
    // ファイル表を 1 回だけ見る: 位置の順に並べた変更の中から、そのファイルの位置と同じもの・すぐ前のものを二分探索で探す
    {
        std::vector<int> byOff;
        for (size_t k = 0; k < changes.size(); k++)
            if (!changes[k].append) byOff.push_back(int(k));
        std::sort(byOff.begin(), byOff.end(), [&](int a, int b) { return changes[size_t(a)].oldOff < changes[size_t(b)].oldOff; });
        std::vector<uint64_t> next(changes.size(), oldDataSize);
        for (size_t j = 0; j < n && !byOff.empty(); j++) {
            const uint32_t off = FileAt(int(j)).offset;
            if (off >= oldDataSize) continue;
            auto lo = std::lower_bound(byOff.begin(), byOff.end(), off, [&](int k, uint32_t o) { return changes[size_t(k)].oldOff < o; });
            for (auto it = lo; it != byOff.end() && changes[size_t(*it)].oldOff == off; ++it)
                if (changes[size_t(*it)].index != int(j)) changes[size_t(*it)].append = true;
            if (lo == byOff.begin()) continue;
            const uint32_t prevOff = changes[size_t(*(lo - 1))].oldOff;
            for (auto it = lo; it != byOff.begin() && changes[size_t(*(it - 1))].oldOff == prevOff; --it)
                if (off < next[size_t(*(it - 1))]) next[size_t(*(it - 1))] = off;
        }
        for (size_t k = 0; k < changes.size(); k++)
            changes[k].oldSlot = changes[k].oldOff < oldDataSize ? next[k] - changes[k].oldOff : 0;
    }
    for (Change &ch : changes) {
        // 広がる時は 16 バイト単位で（後ろのファイルの境目の揃い方を変えない）
        const uint64_t want = ch.reserve ? uint64_t(ch.newSize) + ch.newSize / 4 + 16 * 1024 : ch.newSize;
        ch.newSlot = want <= ch.oldSlot ? ch.oldSlot : ch.oldSlot + ((want - ch.oldSlot + 15) & ~uint64_t(15));
        if (ch.append) ch.newSlot = (want + 15) & ~uint64_t(15);
    }
    // Original で共有もしていないものは、そのままでよい
    changes.erase(std::remove_if(changes.begin(), changes.end(), [&](const Change &ch) {
                      return !ch.append && ch.original && ch.newSlot == ch.oldSlot;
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
            appendAt += ch.newSlot;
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
    // 更新データと合わせた表では、フォルダ表・ハッシュ表・名前表も作り直す（無圧縮）:
    // [ヘッダー][フォルダ表][ハッシュ表][ファイル表][名前表（本体のものを展開して + 足した名前）][データ]
    const uint32_t fileBlockSize = uint32_t((4 + n * 16 + 3) & ~size_t(3));
    const size_t dn = _dirs.size();
    const uint32_t dirBlockSize = uint32_t((4 + dn * 20 + 3) & ~size_t(3)), hashBlockSize = uint32_t(4 + dn * 4);
    const uint64_t unionNames = uint64_t(_baseNameSize) + _extraNames.size();
    const uint64_t dirAndHashSize = _union ? uint64_t(dirBlockSize) + hashBlockSize : _fileOff - _dirOff;
    const uint64_t namesSize = _union ? (4 + unionNames + 3) & ~uint64_t(3) : _dataOffset - _nameOff;
    uint8_t header[0x48];
    std::memcpy(header, _header, sizeof header);
    const uint32_t dirOff = 0x48;
    const uint32_t hashOff = dirOff + (_union ? dirBlockSize : _hashOff - _dirOff);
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
    if (_union) {
        // 数は足した分だけ増やす（元の値の決め方を変えない）。表の大きさ（0x20）も、展開した表が増えた分だけ増やす
        WrU16(header + 0x18, uint16_t(dn));
        WrU16(header + 0x1A, uint16_t(dn));
        WrU32(header + 0x1C, uint32_t(n));
        // 元の値が元の exe の ARC0.Save と同じ決め方（フォルダ x 24 + ファイル x 16 + 名前表 + 0x20 を 4 の倍数に）なら、同じ決め方で数え直す
        auto chunk = [](uint64_t dirs, uint64_t files, uint64_t names) { return uint32_t((dirs * 24 + files * 16 + names + 0x20 + 3) & ~uint64_t(3)); };
        const uint64_t oldDirs = dn - uint64_t(_addedDirs), oldFiles = n - uint64_t(_addedFiles);
        const uint64_t grow = uint64_t(_addedDirs) * 24 + uint64_t(_addedFiles) * 16 + _extraNames.size();
        const uint32_t was = RdU32(_header + 0x20);
        WrU32(header + 0x20, was == chunk(oldDirs, oldFiles, _baseNameSize) ? chunk(dn, n, unionNames) : uint32_t((was + grow + 3) & ~uint64_t(3)));
        WrU32(header + 0x38, RdU32(_header + 0x38) + uint32_t(_addedDirs));
        WrU32(header + 0x3C, RdU32(_header + 0x3C) + uint32_t(_addedFiles));
    }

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
    auto writeDirs = [&]() {
        uint8_t e[20];
        WrU32(e, uint32_t(dn * 20) << 3);
        if (!out.Write(e, 4)) return false;
        for (const Arc0Dir &d : _dirs) {
            WrU32(e, d.crc32);
            WrU16(e + 4, d.firstDirIndex);
            WrU16(e + 6, uint16_t(d.dirCount));
            WrU16(e + 8, d.firstFileIndex);
            WrU16(e + 10, uint16_t(d.fileCount));
            WrU32(e + 12, uint32_t(d.fileNameStart));
            WrU32(e + 16, uint32_t(d.dirNameStart));
            if (!out.Write(e, 20)) return false;
        }
        if (!out.Write(zeros, dirBlockSize - (4 + dn * 20))) return false;
        WrU32(e, uint32_t(dn * 4) << 3);
        if (!out.Write(e, 4)) return false;
        for (const Arc0Dir &d : _dirs) {
            WrU32(e, d.crc32);
            if (!out.Write(e, 4)) return false;
        }
        return true;
    };
    auto writeNames = [&]() {
        uint8_t e[4];
        WrU32(e, uint32_t(unionNames) << 3);
        if (!out.Write(e, 4)) return false;
        // 本体の名前表を展開しながら写し、決めた位置で足した名前を差し込む
        bool ok = true;
        uint64_t got = 0;
        size_t qi = 0;
        auto inject = [&]() {
            while (ok && qi < _nameIns.size() && _nameIns[qi].basePos == got) {
                ok = _nameIns[qi].len == 0 || out.Write(_extraNames.data() + _nameIns[qi].extraOff, _nameIns[qi].len);
                qi++;
            }
        };
        if (!Level5StreamFromSource(*_src, _nameOff, _dataOffset - _nameOff, [&](const uint8_t *p, size_t k) {
                while (ok && k > 0 && got < _baseNameSize) {
                    inject();
                    size_t step = size_t(std::min<uint64_t>(k, _baseNameSize - got));
                    if (qi < _nameIns.size()) step = size_t(std::min<uint64_t>(step, _nameIns[qi].basePos - got));
                    if (ok && step) ok = out.Write(p, step);
                    p += step;
                    k -= step;
                    got += step;
                }
            }) || !ok || got != _baseNameSize)
            return false;
        inject();   // 最後（足したフォルダの名前）
        if (qi != _nameIns.size()) return false;
        return out.Write(zeros, size_t(namesSize - (4 + unionNames)));
    };
    const bool tablesOk = _union ? out.Write(header, sizeof header) && writeDirs() && writeFileTable() && writeNames() && out.Write(zeros, pad)
                                 : out.Write(header, sizeof header) && copy(_src, _dirOff, dirAndHashSize, false) && writeFileTable() &&
                                       copy(_src, _nameOff, namesSize, false) && out.Write(zeros, pad);
    if (!tablesOk) {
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
    return zerosOut(newDataSize - at);   // 最後のファイルの余裕の分も書いておく（後で大きくなった時に使う）
}

// ---------------------------------------------------------------------------
// OutFa
// ---------------------------------------------------------------------------
bool OutFa::Open(Source &src, Sink &sink, const Arc0 &orig, std::string &error) {
    _src = &src;
    _sink = &sink;
    _n = orig.FileCount();
    uint8_t h[0x48];
    if (!src.Read(0, h, sizeof h) || RdU32(h) != 0x30435241) { error = "fa の形ではありません"; return false; }
    _fileOff = RdU32(h + 0x0C);
    _dataOff = RdU32(h + 0x14);
    const uint64_t total = src.Size();
    uint8_t t[4];
    // このプラグインが書いた fa は、ファイル表が無圧縮（先頭 4 バイト = 大きさ << 3）
    if (_dataOff > total || !src.Read(_fileOff, t, 4) || RdU32(t) != (uint32_t(_n * 16) << 3)) {
        error = "このプラグインで作った fa ではないか、元の fa と合いません";
        return false;
    }
    _dataSize = total - _dataOff;
    // 全ファイルの名前の CRC が元と同じで、データが途中で切れていないか
    Bytes tbl(16 * 256);   // スタックに大きな配列を置かない（プラグインのスレッドのスタックは小さい）
    uint8_t *buf = tbl.data();
    for (size_t i = 0; i < _n; i += 256) {
        const size_t k = _n - i < 256 ? _n - i : 256;
        if (!src.Read(_fileOff + 4 + i * 16, buf, k * 16)) { error = "fa の表を読めません"; return false; }
        for (size_t j = 0; j < k; j++) {
            const uint8_t *e = buf + j * 16;
            if (RdU32(e) != orig.FileAt(int(i + j)).crc32 || uint64_t(RdU32(e + 8)) + RdU32(e + 12) > _dataSize) {
                error = "前に作った fa が元の fa と合いません（途中で切れているかもしれません）";
                return false;
            }
        }
    }
    return true;
}

bool OutFa::Entry(int index, uint32_t &offset, uint32_t &size) {
    uint8_t e[16];
    if (index < 0 || size_t(index) >= _n || !_src->Read(_fileOff + 4 + uint64_t(index) * 16, e, 16)) return false;
    offset = RdU32(e + 8);
    size = RdU32(e + 12);
    return true;
}

bool OutFa::WriteFile(int index, uint64_t offset, const void *data, size_t size) {
    uint32_t off, sz;
    return Entry(index, off, sz) && offset + size <= sz && _sink->WriteAt(_dataOff + off + offset, data, size);
}

bool OutFa::ReadFile(int index, uint64_t offset, void *buf, size_t size) {
    uint32_t off, sz;
    return Entry(index, off, sz) && offset + size <= sz && _src->Read(_dataOff + off + offset, buf, size);
}

bool OutFa::Replace(int index, const void *data, size_t size, uint64_t room) {
    uint32_t off, sz;
    if (!Entry(index, off, sz) || size > room) return false;
    uint8_t e[4];
    WrU32(e, uint32_t(size));
    return (size == 0 || _sink->WriteAt(_dataOff + off, data, size)) && _sink->WriteAt(_fileOff + 4 + uint64_t(index) * 16 + 12, e, 4);
}

bool OutFa::Rooms(const std::vector<int> &indices, std::vector<uint64_t> &rooms) {
    std::vector<uint32_t> offs(indices.size());
    rooms.assign(indices.size(), 0);
    for (size_t k = 0; k < indices.size(); k++) {
        uint32_t sz;
        if (!Entry(indices[k], offs[k], sz)) return false;
        rooms[k] = _dataSize - offs[k];
    }
    Bytes tbl(16 * 256);   // スタックに大きな配列を置かない（プラグインのスレッドのスタックは小さい）
    uint8_t *buf = tbl.data();
    for (size_t i = 0; i < _n; i += 256) {
        const size_t k = _n - i < 256 ? _n - i : 256;
        if (!_src->Read(_fileOff + 4 + i * 16, buf, k * 16)) return false;
        for (size_t j = 0; j < k; j++) {
            const uint32_t off = RdU32(buf + j * 16 + 8);
            for (size_t q = 0; q < indices.size(); q++) {
                if (int(i + j) == indices[q]) continue;
                if (off == offs[q] && RdU32(buf + j * 16 + 12) != 0) return false;   // ほかと共有している（このプラグインの fa では無いはず）
                if (off > offs[q] && off - offs[q] < rooms[q]) rooms[q] = off - offs[q];
            }
        }
    }
    return true;
}

bool OutFa::AnyShared(const std::vector<int> &indices, bool &shared) {
    shared = false;
    std::vector<std::pair<uint32_t, int>> offs;   // (位置, ファイル番号)
    for (int i : indices) {
        uint32_t off, sz;
        if (!Entry(i, off, sz)) return false;
        offs.push_back({off, i});
    }
    std::sort(offs.begin(), offs.end());
    Bytes tbl(16 * 256);   // スタックに大きな配列を置かない（プラグインのスレッドのスタックは小さい）
    uint8_t *buf = tbl.data();
    for (size_t i = 0; i < _n && !shared; i += 256) {
        const size_t k = _n - i < 256 ? _n - i : 256;
        if (!_src->Read(_fileOff + 4 + i * 16, buf, k * 16)) return false;
        for (size_t j = 0; j < k; j++) {
            const uint32_t off = RdU32(buf + j * 16 + 8);
            if (RdU32(buf + j * 16 + 12) == 0) continue;   // 大きさ 0 は重なっても困らない
            auto it = std::lower_bound(offs.begin(), offs.end(), std::pair<uint32_t, int>{off, -1});
            for (; it != offs.end() && it->first == off; ++it)
                if (it->second != int(i + j)) { shared = true; break; }
        }
    }
    return true;
}
} // namespace rnd
