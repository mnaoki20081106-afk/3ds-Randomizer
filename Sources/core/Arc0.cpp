#include "Arc0.hpp"
#include <algorithm>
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
} // namespace

bool Arc0::Open(Source &src, std::string &error) {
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
    int dirCount = int16_t(RdU16(_header + 0x18));
    int fileCount = RdI32(_header + 0x1C);
    if (!(_dirOff <= _hashOff && _hashOff <= _fileOff && _fileOff <= _nameOff && _nameOff <= _dataOffset) || dirCount < 0 || fileCount < 0) {
        error = "ARC0 のヘッダーが不正です";
        return false;
    }

    Bytes raw, plain;
    if (!ReadBlock(src, _dirOff, _fileOff - _dirOff, _dirAndHashRaw)) { error = "フォルダ表を読めません"; return false; }
    if (!Level5Decompress(_dirAndHashRaw.data(), _hashOff - _dirOff, plain) || plain.size() < size_t(dirCount) * 20) {
        error = "フォルダ表を展開できません";
        return false;
    }
    _dirs.resize(dirCount);
    for (int i = 0; i < dirCount; i++) {
        const uint8_t *p = plain.data() + i * 20;
        _dirs[i] = {RdU32(p), RdU16(p + 4), int16_t(RdU16(p + 6)), RdU16(p + 8), int16_t(RdU16(p + 10)), RdI32(p + 12), RdI32(p + 16)};
    }

    if (!ReadBlock(src, _fileOff, _nameOff - _fileOff, raw) || !Level5Decompress(raw.data(), raw.size(), plain) ||
        plain.size() < size_t(fileCount) * 16) {
        error = "ファイル表を読めません";
        return false;
    }
    _files.resize(fileCount);
    for (int i = 0; i < fileCount; i++) {
        const uint8_t *p = plain.data() + i * 16;
        _files[i] = {RdU32(p), RdU32(p + 4), RdU32(p + 8), RdU32(p + 12)};
    }

    if (!ReadBlock(src, _nameOff, _dataOffset - _nameOff, _namesRaw) || !Level5Decompress(_namesRaw.data(), _namesRaw.size(), _names)) {
        error = "名前表を読めません";
        return false;
    }

    _dirNames.clear();
    _dirByName.clear();
    _fileDir.assign(fileCount, 0xFFFF);
    for (size_t di = 0; di < _dirs.size(); di++) {
        const Arc0Dir &d = _dirs[di];
        std::string dir = CStr(_names, d.dirNameStart);
        _dirByName[dir] = int(di);
        _dirNames.push_back(std::move(dir));
        for (int k = 0; k < d.fileCount; k++) {
            int idx = d.firstFileIndex + k;
            if (idx >= fileCount) break;
            _fileDir[idx] = uint16_t(di);
        }
    }
    return true;
}

std::string Arc0::PathOf(int index) const {
    if (index < 0 || size_t(index) >= _files.size() || _fileDir[index] == 0xFFFF) return std::string();
    const int di = _fileDir[index];
    return _dirNames[di] + CStr(_names, size_t(_dirs[di].fileNameStart) + _files[index].nameOffsetInFolder);
}

int Arc0::Find(const std::string &path) const {
    const std::string p = Normalize(path);
    const size_t slash = p.rfind('/');
    const std::string dir = slash == std::string::npos ? std::string() : p.substr(0, slash + 1);
    const char *name = p.c_str() + (slash == std::string::npos ? 0 : slash + 1);
    const size_t nameLen = std::strlen(name);
    auto it = _dirByName.find(dir);
    if (it == _dirByName.end()) return -1;
    const Arc0Dir &d = _dirs[it->second];
    for (int k = 0; k < d.fileCount; k++) {
        const int idx = d.firstFileIndex + k;
        if (size_t(idx) >= _files.size()) break;
        const size_t at = size_t(d.fileNameStart) + _files[idx].nameOffsetInFolder;
        if (at + nameLen < _names.size() && std::memcmp(_names.data() + at, name, nameLen) == 0 && _names[at + nameLen] == 0) return idx;
    }
    return -1;
}

bool Arc0::ReadFile(int index, Bytes &out) const {
    if (index < 0 || size_t(index) >= _files.size()) return false;
    out.resize(_files[index].size);
    return out.empty() || _src->Read(_dataOffset + _files[index].offset, out.data(), out.size());
}

std::vector<std::string> Arc0::ListFolder(const std::string &dir) const {
    std::string d = Normalize(dir);
    if (!d.empty() && d.back() != '/') d += '/';
    std::vector<std::string> out;
    auto it = _dirByName.find(d);
    if (it == _dirByName.end()) return out;
    const Arc0Dir &dd = _dirs[it->second];
    for (int k = 0; k < dd.fileCount; k++) {
        const int idx = dd.firstFileIndex + k;
        if (size_t(idx) >= _files.size()) break;
        out.push_back(CStr(_names, size_t(dd.fileNameStart) + _files[idx].nameOffsetInFolder));
    }
    std::sort(out.begin(), out.end());
    return out;
}

std::vector<std::string> Arc0::Folders() const {
    std::vector<std::string> out = _dirNames;
    std::sort(out.begin(), out.end());
    return out;
}

bool Arc0::ReadRange(int index, uint64_t offset, void *buf, size_t size) const {
    if (index < 0 || size_t(index) >= _files.size() || offset + size > _files[index].size) return false;
    return _src->Read(_dataOffset + _files[index].offset + offset, buf, size);
}

bool Arc0::Write(Sink &out, const std::function<Arc0Content(int)> &content,
                 const std::function<void(uint64_t, uint64_t)> &progress, std::string &error) const {
    const size_t n = _files.size();
    // 中身の決め方は 2 回聞く（数万ファイル分を配列で持つとメモリが足りないため）。original は「元のまま」か
    std::vector<uint32_t> sizes(n);
    std::vector<bool> original(n);
    uint64_t total = 0;
    for (size_t i = 0; i < n; i++) {
        const Arc0Content c = content(int(i));
        switch (c.kind) {
        case Arc0Content::Original: sizes[i] = _files[i].size; break;
        case Arc0Content::Memory: sizes[i] = uint32_t(c.memory->size()); break;
        case Arc0Content::External: sizes[i] = c.size; break;
        }
        original[i] = c.kind == Arc0Content::Original && !c.patches;
        total += sizes[i];
    }

    // 元のデータの並び（offset 順）に新しい位置を決める。元で同じ位置を共有していた未変更のファイルは共有したまま
    std::vector<int> order(n);
    for (size_t i = 0; i < n; i++) order[i] = int(i);
    std::stable_sort(order.begin(), order.end(), [&](int a, int b) { return _files[a].offset < _files[b].offset; });
    std::vector<uint32_t> newOffset(n);
    uint64_t cursor = 0;
    int prevOriginal = -1;
    for (int i : order) {
        if (original[i] && prevOriginal >= 0 && _files[prevOriginal].offset == _files[i].offset &&
            _files[prevOriginal].size == _files[i].size) {
            newOffset[i] = newOffset[prevOriginal];
            continue;
        }
        if (cursor > 0xFFFFFFFFull) { error = "fa が大きすぎます"; return false; }
        newOffset[i] = uint32_t(cursor);
        cursor = (cursor + sizes[i] + 3) & ~uint64_t(3);
        if (original[i]) prevOriginal = i;
    }

    // 表: [ヘッダー][フォルダ表+ハッシュ表（元のまま）][ファイル表（無圧縮）][名前表（元のまま）][データ]
    Bytes fileTable(n * 16);
    for (size_t i = 0; i < n; i++) {
        uint8_t *p = fileTable.data() + i * 16;
        WrU32(p, _files[i].crc32);
        WrU32(p + 4, _files[i].nameOffsetInFolder);
        WrU32(p + 8, newOffset[i]);
        WrU32(p + 12, sizes[i]);
    }
    Bytes fileBlock = Level5WrapNone(fileTable);
    while (fileBlock.size() % 4) fileBlock.push_back(0);

    uint8_t header[0x48];
    std::memcpy(header, _header, sizeof header);
    const uint32_t dirOff = 0x48;
    const uint32_t hashOff = dirOff + (_hashOff - _dirOff);
    const uint32_t fileOff = dirOff + uint32_t(_dirAndHashRaw.size());
    const uint32_t nameOff = fileOff + uint32_t(fileBlock.size());
    uint32_t dataOff = nameOff + uint32_t(_namesRaw.size());
    const uint32_t pad = (4 - dataOff % 4) % 4;
    dataOff += pad;
    WrU32(header + 0x04, dirOff);
    WrU32(header + 0x08, hashOff);
    WrU32(header + 0x0C, fileOff);
    WrU32(header + 0x10, nameOff);
    WrU32(header + 0x14, dataOff);

    static const uint8_t zeros[4] = {};
    if (!out.Write(header, sizeof header) || !out.Write(_dirAndHashRaw.data(), _dirAndHashRaw.size()) ||
        !out.Write(fileBlock.data(), fileBlock.size()) || !out.Write(_namesRaw.data(), _namesRaw.size()) || !out.Write(zeros, pad)) {
        error = "表を書き込めません";
        return false;
    }

    // データを順に書く（元の fa を先頭から順に読むので速い）
    constexpr size_t kChunk = 256 * 1024;
    Bytes buf(kChunk);
    uint64_t written = 0, done = 0;
    for (int i : order) {
        if (newOffset[i] < written) continue;   // 共有しているので書かない
        const Arc0Content c = content(i);
        if (c.kind == Arc0Content::Memory) {
            if (!c.memory->empty() && !out.Write(c.memory->data(), c.memory->size())) { error = "書き込みに失敗しました"; return false; }
        } else {
            Source *src = c.kind == Arc0Content::Original ? _src : c.source;
            uint64_t from = c.kind == Arc0Content::Original ? _dataOffset + _files[i].offset : c.offset;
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
