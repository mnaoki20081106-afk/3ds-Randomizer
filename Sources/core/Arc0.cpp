#include "Arc0.hpp"
#include <algorithm>
#include <cstdio>
#include <cstring>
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
        Bytes raw;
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
        if ((head[0] & 7) >= 1 && (head[0] & 7) <= 4) {
            // LZ10・Huffman・RLE: 圧縮されたものは少しずつ読み、展開したものだけを持つ（妖怪ウォッチ3 のように表が大きい fa のため）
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
        if (!Room(size_t(size))) {
            char b[160];
            std::snprintf(b, sizeof b, "%s: メモリが足りません（圧縮分 %u KB を読めない）", what, unsigned(size / 1024));
            error = b;
            return false;
        }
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

    // ファイル表: zlib 以外は fa から少しずつ読む。zlib は圧縮分だけひとかたまりで読み、少しずつ展開する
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
        } else if (method != 5) {   // Huffman・RLE: fa から 16KB ずつ読みながら展開する
            ok = Level5StreamFromSource(src, off, size, [&](const uint8_t *p, size_t n) {
                if (room && _fileTable.size() < want) room = _fileTable.Append(p, std::min(n, want - _fileTable.size()));
            });
        } else {
            Bytes raw;
            if (!Room(size_t(size))) {
                char b[160];
                std::snprintf(b, sizeof b, "%s: メモリが足りません（圧縮分 %u KB をひとかたまりで読めない・方式 %d）", what, unsigned(size / 1024), method);
                error = b;
                return false;
            }
            if (!ReadBlock(src, off, size, raw)) { error = std::string(what) + "を読めません"; return false; }
            ok = Level5DecompressStream(raw.data(), raw.size(), [&](const uint8_t *p, size_t n) {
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
    // 圧縮分も fa から少しずつ読む（zlib だけは圧縮分をひとかたまりで読む）
    uint8_t nameHead[4];
    if (nameSize < 4 || !src.Read(_nameOff, nameHead, 4)) { error = "名前表を読めません"; return false; }
    _nameTableSize = Level5Size(nameHead);
    _nameMethod = nameHead[0] & 7;
    Bytes raw;
    if (_nameMethod == 5) {
        if (!Room(size_t(nameSize))) {
            char b[96];
            std::snprintf(b, sizeof b, "名前表: メモリが足りません（圧縮分 %u KB を読めない）", unsigned(nameSize / 1024));
            error = b;
            return false;
        }
        if (!ReadBlock(src, _nameOff, nameSize, raw)) { error = "名前表を読めません"; return false; }
    }
    const NameStream stream = [&](const std::function<void(const uint8_t *, size_t)> &sink) {
        if (_nameMethod == 5) return Level5DecompressStream(raw.data(), raw.size(), sink);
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
    Bytes().swap(raw);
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
            if (Normalize(keep) == dir && end <= names.size())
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

    // 残すフォルダを名前で確かめる。CRC の見当で拾えていなければ、そのフォルダだけもう一度展開して拾う
    for (const std::string &keep : keepNamesIn) {
        const int di = FindDir(Normalize(keep));
        if (di < 0) continue;
        bool listed = false;
        for (const auto &k : _keptNames) listed |= k.first == di;
        if (listed) continue;
        Kept *k = keptOf(di);
        Kept again{di, Bytes(), true};
        if (!k) {
            build(di, false);
            nextDir = order.size();
            auto add = [&](int64_t tag, const std::string &n, bool terminated) {
                store(again, FileAt(int(tag & 0xFFFFFFFF)).nameOffsetInFolder, n, terminated);
            };
            bool ord = true;
            if (!cur.empty() && !ScanStrings(raw, next, add, ord)) { error = "名前表を展開できません"; return false; }
            k = &again;
        }
        if (k->ok) _keptNames.emplace_back(di, std::move(k->names));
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
    std::vector<Change> changes;
    for (size_t i = 0; i < n; i++) {
        const Arc0Content c = content(int(i));
        if (c.kind == Arc0Content::Original && !c.unique && !c.reserve) continue;
        const Arc0File f = FileAt(int(i));
        const uint32_t ns = c.kind == Arc0Content::Memory ? uint32_t(c.memory->size()) : c.kind == Arc0Content::External ? c.size : f.size;
        Change ch{int(i), f.offset, f.size, ns, false};
        ch.reserve = c.reserve;
        ch.original = c.kind == Arc0Content::Original;
        changes.push_back(ch);
    }
    // ほかのファイルと同じ位置を使っているものは末尾に足す。そうでなければ、元の場所の広さ（次のファイルまで）を調べる
    const uint64_t oldDataSize = _src->Size() - _dataOffset;
    for (Change &ch : changes) {
        uint64_t next = oldDataSize;
        for (size_t j = 0; j < n; j++) {
            const uint32_t off = FileAt(int(j)).offset;
            if (off == ch.oldOff && int(j) != ch.index) ch.append = true;
            if (off > ch.oldOff && off < next) next = off;
        }
        ch.oldSlot = next - ch.oldOff;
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
