#include "CfgBin.hpp"

namespace rnd {
bool CfgBin::Parse(const Bytes &d) {
    _data = &d;
    _count = 0;
    _keys.clear();
    if (d.size() < 16) return false;
    const uint32_t n = RdU32(d.data()), so = RdU32(d.data() + 4), sl = RdU32(d.data() + 8);
    if (so > d.size() || sl > d.size() - so) return false;
    _strOff = so;
    _strLen = sl;
    size_t p = 16;
    for (uint32_t i = 0; i < n; i++) {
        if (p + 5 > so) return false;
        const uint32_t crc = RdU32(d.data() + p);
        const uint8_t cnt = d[p + 4];
        const size_t tb = (cnt + 3) / 4;
        size_t v = p + 5 + tb;
        v = (v + 3) & ~size_t(3);
        if (v + size_t(cnt) * 4 > so) return false;
        (void)crc;
        p = v + size_t(cnt) * 4;
    }
    _count = n;
    // 名前の表（無くても項目は読める）
    const size_t kt = (size_t(so) + sl + 15) & ~size_t(15);
    if (kt + 16 <= d.size()) {
        const uint32_t kc = RdU32(d.data() + kt + 4), kso = RdU32(d.data() + kt + 8);
        if (kc < 65536 && kt + 16 + size_t(kc) * 8 <= d.size() && kt + kso <= d.size()) {
            for (uint32_t i = 0; i < kc; i++) {
                const uint8_t *k = d.data() + kt + 16 + i * 8;
                const size_t at = kt + kso + RdU32(k + 4);
                if (at < d.size()) _keys.push_back({RdU32(k), uint32_t(at)});
            }
        }
    }
    return true;
}

const char *CfgBin::KeyName(uint32_t crc) const {
    for (const auto &k : _keys) {
        if (k.first != crc) continue;
        // 終わりの 0 があるか確かめてから返す
        for (size_t i = k.second; i < _data->size(); i++)
            if ((*_data)[i] == 0) return reinterpret_cast<const char *>(_data->data() + k.second);
        return "";
    }
    return "";
}

const char *CfgBin::Entry::Str(int i, size_t &len) const {
    len = 0;
    if (i >= count || TypeOf(i) != String) return nullptr;
    const uint32_t off = U32(i);
    if (off == 0xFFFFFFFFu || off >= cfg->_strLen) return nullptr;
    const uint8_t *s = cfg->_data->data() + cfg->_strOff + off, *end = cfg->_data->data() + cfg->_strOff + cfg->_strLen;
    const uint8_t *e = s;
    while (e < end && *e) e++;
    if (e == end) return nullptr;
    len = size_t(e - s);
    return reinterpret_cast<const char *>(s);
}

void CfgBin::ForEach(const std::function<void(const char *, const Entry &)> &fn) const {
    // 同じ名前の CRC が続くので、直前の名前を覚えて探し直さない
    uint32_t lastCrc = 0;
    const char *lastName = nullptr;
    // 形は Parse で確かめてある
    size_t p = 16;
    for (uint32_t i = 0; i < _count; i++) {
        const uint8_t *b = _data->data() + p;
        const uint32_t crc = RdU32(b);
        const uint8_t cnt = b[4];
        const size_t v = (p + 5 + (cnt + 3) / 4 + 3) & ~size_t(3);
        if (!lastName || crc != lastCrc) { lastCrc = crc; lastName = KeyName(crc); }
        Entry e{this, crc, cnt, b + 5, _data->data() + v};
        fn(lastName, e);
        p = v + size_t(cnt) * 4;
    }
}
} // namespace rnd
