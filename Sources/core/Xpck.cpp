#include "Xpck.hpp"
#include "Level5Compress.hpp"
#include <cstdint>

namespace rnd {
bool XpckList(const std::function<bool(size_t, void *, size_t)> &read, size_t size,
              const std::function<bool(const std::string &, const XpckEntry &)> &fn) {
    uint8_t h[0x14];
    if (size < sizeof h || !read(0, h, sizeof h) || RdU32(h) != 0x4B435058) return false;   // "XPCK"
    const size_t fileCount = ((h[5] & 0xF) << 8) | h[4];
    const size_t infoOff = size_t(RdU16(h + 6)) << 2;
    const size_t nameOff = size_t(RdU16(h + 8)) << 2;
    const size_t dataOff = size_t(RdU16(h + 10)) << 2;
    if (nameOff > dataOff || dataOff > size || infoOff + fileCount * 12 > size) return false;
    Bytes info(fileCount * 12), packed(dataOff - nameOff), names;
    if (!read(infoOff, info.data(), info.size()) || !read(nameOff, packed.data(), packed.size())) return false;
    if (!Level5Decompress(packed.data(), packed.size(), names)) return false;
    for (size_t i = 0; i < fileCount; i++) {
        const uint8_t *e = info.data() + i * 12;
        size_t no = RdU16(e + 4);
        std::string n;
        while (no < names.size() && names[no]) n += char(names[no++]);
        size_t off = ((size_t(e[10]) << 16) | RdU16(e + 6)) << 2;
        size_t sz = (size_t(e[11]) << 16) | RdU16(e + 8);
        if (dataOff + off + sz > size) { if (!fn(n, XpckEntry{SIZE_MAX, 0})) return true; continue; }   // 範囲外（印だけ渡す）
        XpckEntry entry;
        entry.offset = dataOff + off;
        entry.size = sz;
        if (!fn(n, entry)) return true;
    }
    return true;
}

bool XpckFind(const std::function<bool(size_t, void *, size_t)> &read, size_t size, const std::string &name, XpckEntry &entry) {
    bool found = false;
    const bool ok = XpckList(read, size, [&](const std::string &n, const XpckEntry &e) {
        if (n != name) return true;
        if (e.offset == SIZE_MAX) return false;   // 前と同じ: 探していたファイルが範囲外なら見つからない
        entry = e;
        found = true;
        return false;
    });
    return ok && found;
}

bool XpckFind(const Bytes &pck, const std::string &name, XpckEntry &entry) {
    return XpckFind([&](size_t off, void *buf, size_t n) {
        if (off + n > pck.size()) return false;
        std::memcpy(buf, pck.data() + off, n);
        return true;
    }, pck.size(), name, entry);
}
} // namespace rnd
