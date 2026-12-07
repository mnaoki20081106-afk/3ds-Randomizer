#include "CfgDoc.hpp"
#include <cstring>

namespace rnd {
uint32_t NameCrc(const char *s) {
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
    for (; *s; s++) c = table[(c ^ uint8_t(*s)) & 0xFF] ^ (c >> 8);
    return ~c;
}

float CfgDoc::Ent::F(size_t i) const {
    if (i >= vals.size()) return 0;
    if (types[i] != 2) return float(int32_t(vals[i]));
    float f;
    std::memcpy(&f, &vals[i], 4);
    return f;
}

void CfgDoc::Ent::SetI(size_t i, int v) {
    if (i >= vals.size()) return;
    if (types[i] == 2) { SetF(i, float(v)); return; }
    vals[i] = uint32_t(v);
}

void CfgDoc::Ent::SetF(size_t i, float v) {
    if (i >= vals.size()) return;
    if (types[i] != 2) { vals[i] = uint32_t(int32_t(v)); return; }
    std::memcpy(&vals[i], &v, 4);
}

void CfgDoc::Ent::SetNum(size_t i, float v) {
    if (i >= vals.size()) return;
    // 整数の欄に整数で書ける値なら整数のまま。そうでなければ欄の種類を小数にする（大きさは変わらない）
    if (types[i] != 2 && v == float(int32_t(v))) { vals[i] = uint32_t(int32_t(v)); return; }
    types[i] = 2;
    std::memcpy(&vals[i], &v, 4);
}

bool CfgDoc::Parse(const Bytes &d, std::string &error) {
    ents.clear();
    if (d.size() < 16) { error = "cfg.bin が短すぎます"; return false; }
    const uint32_t n = RdU32(d.data()), so = RdU32(d.data() + 4), sl = RdU32(d.data() + 8), sc = RdU32(d.data() + 12);
    if (so < 16 || so > d.size() || sl > d.size() - so) { error = "cfg.bin の形が違います"; return false; }
    ents.reserve(n);
    size_t p = 16;
    for (uint32_t i = 0; i < n; i++) {
        if (p + 5 > so) { error = "cfg.bin の項目が壊れています"; return false; }
        Ent e;
        e.crc = RdU32(d.data() + p);
        const uint8_t cnt = d[p + 4];
        size_t v = (p + 5 + (cnt + 3) / 4 + 3) & ~size_t(3);
        if (v + size_t(cnt) * 4 > so) { error = "cfg.bin の項目が壊れています"; return false; }
        e.types.resize(cnt);
        e.vals.resize(cnt);
        for (int k = 0; k < cnt; k++) {
            e.types[k] = (d[p + 5 + k / 4] >> ((k % 4) * 2)) & 3;
            e.vals[k] = RdU32(d.data() + v + size_t(k) * 4);
        }
        ents.push_back(std::move(e));
        p = v + size_t(cnt) * 4;
    }
    _tail.assign(d.begin() + so, d.end());
    _strLen = sl;
    _strCount = sc;
    return true;
}

Bytes CfgDoc::Save() const {
    Bytes out(16, 0);
    for (const Ent &e : ents) {
        const size_t cnt = e.vals.size();
        const size_t at = out.size();
        out.resize(at + 5);
        WrU32(out.data() + at, e.crc);
        out[at + 4] = uint8_t(cnt);
        for (size_t k = 0; k < (cnt + 3) / 4; k++) {
            uint8_t t = 0;
            for (size_t j = k * 4; j < cnt && j < k * 4 + 4; j++) t |= uint8_t((e.types[j] & 3) << ((j % 4) * 2));
            out.push_back(t);
        }
        while (out.size() % 4) out.push_back(0xFF);
        for (size_t k = 0; k < cnt; k++) {
            const size_t q = out.size();
            out.resize(q + 4);
            WrU32(out.data() + q, e.vals[k]);
        }
    }
    // 文字の表の位置は 16 にそろえる（名前の表の位置は「文字の表の終わりを 16 にそろえた所」なので、そろえ方を変えない）
    while (out.size() % 16) out.push_back(0xFF);
    const uint32_t so = uint32_t(out.size());
    WrU32(out.data(), uint32_t(ents.size()));
    WrU32(out.data() + 4, so);
    WrU32(out.data() + 8, _strLen);
    WrU32(out.data() + 12, _strCount);
    out.insert(out.end(), _tail.begin(), _tail.end());
    return out;
}

namespace {
// XXX_BEGIN → XXX_END（_BEG・_START も）
std::string EndName(const std::string &b) {
    static const char *const kTail[] = {"_BEGIN", "_BEG", "_START"};
    for (const char *t : kTail) {
        const size_t n = std::strlen(t);
        if (b.size() > n && b.compare(b.size() - n, n, t) == 0) return b.substr(0, b.size() - n) + "_END";
    }
    return std::string();
}
} // namespace

bool CfgDoc::Block(const char *beginName, size_t &begin, size_t &end) const {
    const std::string endName = EndName(beginName);
    if (endName.empty()) return false;
    const uint32_t bc = NameCrc(beginName), ec = NameCrc(endName.c_str());
    for (size_t i = 0; i < ents.size(); i++) {
        if (ents[i].crc != bc) continue;
        int depth = 0;
        for (size_t j = i + 1; j < ents.size(); j++) {
            if (ents[j].crc == bc) depth++;
            else if (ents[j].crc == ec) {
                if (depth == 0) { begin = i; end = j; return true; }
                depth--;
            }
        }
        return false;
    }
    return false;
}

std::vector<size_t> CfgDoc::Children(const char *beginName, const char *child) const {
    std::vector<size_t> out;
    size_t b, e;
    if (!Block(beginName, b, e)) return out;
    const uint32_t cc = NameCrc(child);
    for (size_t i = b + 1; i < e; i++)
        if (ents[i].crc == cc) out.push_back(i);
    return out;
}

bool CfgDoc::CheckChildren(const char *beginName, const char *child, size_t want, std::string &error) const {
    size_t b, e;
    if (!Block(beginName, b, e)) { error = std::string(beginName) + " がありません"; return false; }
    for (size_t i : Children(beginName, child)) {
        if (ents[i].vals.size() != want) {
            error = std::string(child) + " の値の数が " + std::to_string(ents[i].vals.size()) + " 個です（想定 " + std::to_string(want) + " 個）";
            return false;
        }
    }
    return true;
}

bool CfgDoc::ReplaceChildren(const char *beginName, const char *child, std::vector<Ent> entries) {
    size_t b, e;
    if (!Block(beginName, b, e)) return false;
    const uint32_t cc = NameCrc(child);
    const Ent *model = nullptr;
    size_t first = e;
    for (size_t i = b + 1; i < e; i++)
        if (ents[i].crc == cc) { if (!model) { model = &ents[i]; first = i; } }
    for (Ent &n : entries) {
        if (n.crc == 0) n.crc = cc;
        if (n.types.empty()) {
            if (!model || model->vals.size() != n.vals.size()) return false;
            n.types = model->types;
        }
        if (n.types.size() != n.vals.size()) return false;
    }
    if (!ents[b].vals.empty()) ents[b].vals[0] = uint32_t(entries.size());
    std::vector<Ent> rebuilt;
    rebuilt.reserve(ents.size() - (e - b) + entries.size() + (e - b));
    for (size_t i = 0; i < ents.size(); i++) {
        if (i == first) for (Ent &n : entries) rebuilt.push_back(std::move(n));
        if (i > b && i < e && ents[i].crc == cc) continue;
        rebuilt.push_back(std::move(ents[i]));
    }
    ents.swap(rebuilt);
    return true;
}
} // namespace rnd
