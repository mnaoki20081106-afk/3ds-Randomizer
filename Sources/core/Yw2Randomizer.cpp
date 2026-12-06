// 元の exe（YKWrandomizer の YW2 / Randomizer）の処理を移したもの。
// 表の場所の探し方（SeekOf）・構造体の並び・書き換える値は元のまま。
// 元と違う点:
//  - 乱数はシード付き（同じシードなら同じ結果）
//  - 野生・固定妖怪の「レベル補正(%)」が効くようにした（元は計算して捨てていた）
//  - 「経験値を調整」が「お金を調整」と別々に効くようにした（元はお金のチェックで両方変わった）
//  - 表の数が変わらない書き換えは、その場で値だけを書き換える（元は同じ中身で作り直していた）
#include <set>
#include "Yw2Randomizer.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include "Xpck.hpp"
#include "Yw2Tables.hpp"

namespace rnd {
namespace {
constexpr const char *kCharaParam = "/data/res/character/chara_param_0.03a.cfg.bin";
constexpr const char *kCharaBase = "/data/res/character/chara_base_0.04c.cfg.bin";
constexpr const char *kLegend = "/data/res/character/legend_config_0.01b.cfg.bin";
constexpr const char *kCombine = "/data/res/shop/combine_config.cfg.bin";
constexpr const char *kSoul = "/data/res/skill/soul_config_0.04b.cfg.bin";
constexpr const char *kCommonEnc = "/data/res/battle/common_enc_0.03a.cfg.bin";
constexpr const char *kCapsule = "/data/res/capsule/capsule_config_0.03.cfg.bin";
constexpr const char *kQuest = "/data/res/quest/quest_config_0.06b.cfg.bin";
constexpr const char *kTerritory = "/data/res/map/territory_0.01j.cfg.bin";

constexpr uint32_t kTableType = 4294902017u;   // 0xFFFF0101
constexpr uint32_t kParamMagic = 4008683570u;
constexpr uint32_t kEvoMagic = 1281458635u;
constexpr uint32_t kEvoEntry1 = 340312303u, kEvoEntry2 = 4294903042u;
constexpr uint32_t kParamEnd = 2318970824u;
constexpr uint32_t kBaseMagic = 1986558032u;
constexpr uint32_t kLegendMagic = 2204063168u;
constexpr uint32_t kCombineMagic = 2650412566u;
constexpr uint32_t kEncMagic = 1559804644u;
constexpr uint32_t kCapsuleMagic = 1586445965u;
constexpr uint32_t kShopMagic = 1828454938u;
constexpr uint32_t kTboxMagic = 2299176638u;

constexpr size_t kParamSize = 232, kBaseSize = 120, kEvoSize = 16, kFusionSize = 40, kLegendSize = 92;
constexpr size_t kEncSize = 36, kCapsuleSize = 52, kShopSize = 52, kTboxSize = 28;

constexpr uint32_t kJibanyan = 3316480669u;   // 詰み防止で要求を置き換える先
constexpr uint32_t kFidgephant = 3245191076u;
constexpr uint32_t kBrushido = 2859601318u;
constexpr uint32_t kQuestItem = 1022733316u;

float AttrToFloat(uint32_t v) {
    if (v == 1) return 1.0f;
    float f;
    std::memcpy(&f, &v, 4);
    return f;
}

// cfg.bin の 1 項目: [CRC 4][値の数 1][値の種類 2 ビットずつ（下位から）][4 バイトそろえ][値 4 バイトずつ]。
// 種類 1 = 整数・2 = 小数。ゲーム（code.bin 0x4d1378 の CHARA_PARAM_INFO の読み込み）は種類を見て読み方を変え、小数で読む欄が「整数」だと
// 中身のビットを整数として読んで小数に直す。だから小数を書く欄は種類も 2 にしないといけない（元の exe はしていない）
int FieldTypeBit(const uint8_t *e, size_t entrySize, size_t valueOffset, size_t &byteAt) {
    const int cnt = e[4];
    const size_t h = (5 + size_t(cnt + 3) / 4 + 3) & ~size_t(3);
    if (h + size_t(cnt) * 4 != entrySize || valueOffset < h || (valueOffset - h) % 4) return -1;
    const size_t idx = (valueOffset - h) / 4;
    byteAt = 5 + idx / 4;
    return int(idx % 4) * 2;
}

// C# の Convert.ToInt32(decimal)（偶数への丸め）
int RoundEven(double v) {
    double r = std::nearbyint(v);
    return int(r);
}

// 表: magic の位置から 8 バイト先に数、その後に entry が並ぶ（skip は magic から数までの距離）
struct Table {
    long magicPos = -1;
    size_t start = 0;
    int count = 0;
    bool Find(const Bytes &b, uint32_t magic, size_t entrySize, size_t skip = 8) {
        magicPos = FindU32(b, magic, 16);
        if (magicPos < 0 || size_t(magicPos) + skip + 4 > b.size()) return false;
        count = RdI32(b.data() + magicPos + skip);
        start = magicPos + skip + 4;
        return count >= 0 && start + size_t(count) * entrySize <= b.size();
    }
};

const char *NameOf(const yw2::IdName *t, size_t n, uint32_t id) {
    for (size_t i = 0; i < n; i++) if (t[i].id == id) return t[i].name;
    return nullptr;
}
bool InTable(const yw2::IdName *t, size_t n, uint32_t id) { return NameOf(t, n, id) != nullptr; }

std::string YokaiName(uint32_t paramId) {
    if (const char *n = NameOf(yw2::kYokaiScoutable, yw2::kYokaiScoutableCount, paramId)) return n;
    if (const char *n = NameOf(yw2::kYokaiStatic, yw2::kYokaiStaticCount, paramId)) return n;
    if (const char *n = NameOf(yw2::kYokaiBoss, yw2::kYokaiBossCount, paramId)) return n;
    char buf[16];
    std::snprintf(buf, sizeof buf, "0x%08X", unsigned(paramId));
    return buf;
}
std::string IdName(const yw2::IdName *t, size_t n, uint32_t id) {
    if (const char *s = NameOf(t, n, id)) return s;
    char buf[16];
    std::snprintf(buf, sizeof buf, "0x%08X", unsigned(id));
    return buf;
}
} // namespace

// ---------------------------------------------------------------------------
// FileStore
// ---------------------------------------------------------------------------
std::string FileStore::Key(const std::string &path) {
    size_t b = 0;
    while (b < path.size() && path[b] == '/') b++;
    return path.substr(b);
}

Bytes *FileStore::Get(const std::string &path) {
    const std::string key = Key(path);
    auto it = _cache.find(key);
    if (it != _cache.end()) return &it->second;
    Bytes data;
    if (!Load(key, data)) return nullptr;
    return &(_cache[key] = std::move(data));
}

bool FileStore::Load(const std::string &path, Bytes &out) const {
    const std::string key = Key(path);
    int bi = _base.Find(key);
    if (bi < 0) return false;
    if (_update) {
        int ui = _update->Find(key);
        if (ui >= 0) return _update->ReadFile(ui, out);
    }
    return _base.ReadFile(bi, out);
}

Bytes *FileStore::Need(const std::string &path, const char *what, std::string &error) {
    if (Bytes *b = Get(path)) return b;
    char buf[160];
    if (!Has(path)) std::snprintf(buf, sizeof buf, "%sのファイルが fa にありません", what);
    else std::snprintf(buf, sizeof buf, "%sを読むメモリが足りません（%u KB のファイル）", what, unsigned(SizeOf(path) / 1024));
    error = std::string(buf) + "\n" + Key(path);
    return nullptr;
}

std::vector<std::string> FileStore::SubFolders(const std::string &dir) const {
    std::string d = Key(dir);
    if (!d.empty() && d.back() != '/') d += '/';
    std::vector<std::string> out;
    for (const std::string &f : _base.Folders()) {
        if (f.size() <= d.size() || f.compare(0, d.size(), d) != 0) continue;
        std::string rest = f.substr(d.size());
        size_t slash = rest.find('/');
        if (slash != std::string::npos && slash + 1 == rest.size()) out.push_back(rest.substr(0, slash));
    }
    return out;
}

// 更新データにあればそちらの fa と番号
static int Pick(const Arc0 &base, const Arc0 *update, const std::string &key, const Arc0 *&arc) {
    if (base.Find(key) < 0) return -1;
    if (update) {
        int ui = update->Find(key);
        if (ui >= 0) { arc = update; return ui; }
    }
    arc = &base;
    return base.Find(key);
}

bool FileStore::ReadRange(const std::string &path, size_t offset, void *buf, size_t size) const {
    const Arc0 *arc = nullptr;
    int i = Pick(_base, _update, Key(path), arc);
    return i >= 0 && arc->ReadRange(i, offset, buf, size);
}

size_t FileStore::SizeOf(const std::string &path) const {
    const Arc0 *arc = nullptr;
    int i = Pick(_base, _update, Key(path), arc);
    return i >= 0 ? arc->FileAt(i).size : 0;
}

void FileStore::MarkInPlace(const std::string &path) {
    const std::string key = Key(path);
    const int bi = _base.Find(key);
    if (bi >= 0) _inPlaceBase.insert(bi);
    const int ui = _update ? _update->Find(key) : -1;
    if (ui >= 0) _inPlaceUpdate.insert(ui);
}

void FileStore::MarkTable(const std::string &path) {
    const std::string key = Key(path);
    _tables.insert(key);
    const int bi = _base.Find(key);
    if (bi >= 0) _tableBase.insert(bi);
    const int ui = _update ? _update->Find(key) : -1;
    if (ui >= 0) _tableUpdate.insert(ui);
}

bool FileStore::CheckUnshared(OutFa &out, std::string &error) {
    std::vector<int> idx(_inPlaceBase.begin(), _inPlaceBase.end());
    idx.insert(idx.end(), _tableBase.begin(), _tableBase.end());
    bool shared = false;
    if (!out.AnyShared(idx, shared)) { error = "前に作った fa の表を読めません"; return false; }
    if (shared) { error = "前に作った fa は古い版で作られています"; return false; }
    return true;
}

bool FileStore::CheckMerged(OutFa &out, std::string &error) {
    // 更新データにもある（表・マップ・ショップ以外の）ファイルを 3 つまで比べる。
    // 更新データありで作った fa なら、本体側にも更新データの中身が入っている。なしで作った fa なら元の本体の中身
    int checked = 0;
    const size_t n = _update ? _update->FileCount() : 0;
    for (size_t i = 0; i < n && checked < 3; i++) {
        const int bi = _base.FindSame(*_update, int(i));
        if (bi < 0 || _inPlaceBase.count(bi) || _tableBase.count(bi)) continue;
        const Arc0File uf = _update->FileAt(int(i)), bf = _base.FileAt(bi);
        if (uf.size == bf.size) {
            uint8_t a[64], b[64];
            const size_t k = uf.size < 64 ? uf.size : 64;
            if (!_update->ReadRange(int(i), 0, a, k) || !_base.ReadRange(bi, 0, b, k)) continue;
            if (std::memcmp(a, b, k) == 0) continue;   // 本体と更新データで同じ中身なら見分けられない
        }
        uint32_t off, size;
        uint8_t c[64], a[64];
        const size_t k = uf.size < 64 ? uf.size : 64;
        if (!out.Entry(bi, off, size) || !_update->ReadRange(int(i), 0, a, k) || !out.ReadFile(bi, 0, c, k) || size != uf.size ||
            std::memcmp(a, c, k) != 0) {
            error = "前に作った fa は更新データなしで作られています";
            return false;
        }
        checked++;
    }
    // 更新データなしの時: 前の fa に更新データの中身が入っていても困らない（ゲームは本体分しか読まない）ので見ない
    return true;
}

bool FileStore::ReplaceTables(OutFa &out, bool &noRoom, std::string &error) {
    noRoom = false;
    std::vector<std::string> keys;
    std::vector<int> idx;
    for (const std::string &key : _tables) {
        const int bi = _base.Find(key);
        if (bi >= 0) { keys.push_back(key); idx.push_back(bi); }
    }
    std::vector<uint64_t> rooms;
    if (!out.Rooms(idx, rooms)) { noRoom = true; error = "前に作った fa の並びを読めません"; return false; }
    for (size_t k = 0; k < keys.size(); k++) {
        Bytes orig;
        const Bytes *data = nullptr;
        if (_changed.count(keys[k])) data = &_cache[keys[k]];
        else if (Load(keys[k], orig)) data = &orig;
        else { error = "読めません: " + keys[k]; return false; }
        if (data->size() > rooms[k]) { noRoom = true; error = "前に作った fa に入りきりません: " + keys[k]; return false; }
        if (!out.Replace(idx[k], data->data(), data->size(), rooms[k])) { error = "SD への書き込みに失敗しました: " + keys[k]; return false; }
    }
    return true;
}

// 変えたファイルを、本体・更新データの fa のファイル番号に結び付ける（最初の 1 回だけ）
void FileStore::PrepareWrite() {
    if (_prepared) return;
    _prepared = true;
    for (const std::string &key : _changed) {
        const int bi = _base.Find(key);
        if (bi < 0) continue;   // 本体に無いものは元の exe でも触らない
        _baseEntries[bi] = &_cache[key];
        const int ui = _update ? _update->Find(key) : -1;
        if (ui >= 0) _updateEntries[ui] = &_cache[key];
    }
}

Arc0Content FileStore::ContentForBase(int index) {
    PrepareWrite();
    Arc0Content c;
    c.unique = _inPlaceBase.count(index) > 0;
    c.reserve = _tableBase.count(index) > 0;
    auto it = _baseEntries.find(index);
    if (it != _baseEntries.end()) {
        c.kind = Arc0Content::Memory;
        c.memory = it->second;
        return c;
    }
    // 更新データに同じファイルがあれば、そちらの中身にする（元の exe の MergeUpdate）
    const int ui = _update ? _update->FindSame(_base, index) : -1;
    if (ui >= 0) {
        const Arc0File f = _update->FileAt(ui);
        c.kind = Arc0Content::External;
        c.source = _update->Src();
        c.offset = _update->DataOffset() + f.offset;
        c.size = f.size;
    }
    return c;
}

Arc0Content FileStore::ContentForUpdate(int index) {
    PrepareWrite();
    Arc0Content c;
    c.unique = _inPlaceUpdate.count(index) > 0;
    c.reserve = _tableUpdate.count(index) > 0;
    auto it = _updateEntries.find(index);
    if (it != _updateEntries.end()) {
        c.kind = Arc0Content::Memory;
        c.memory = it->second;
    }
    return c;
}

bool FileStore::WriteRange(const std::string &path, size_t offset, const void *data, size_t size, std::string &error) {
    const std::string key = Key(path);
    _cache.erase(key);   // 覚えている中身は古くなる
    auto put = [&](Arc0 &arc, OutFa *out) {
        const int i = arc.Find(key);
        if (i < 0) return true;
        // 大きさは書き出した側で確かめる（本体側には更新データの中身が入っているので、元の本体の大きさとは違うことがある）
        if (!out || !out->WriteFile(i, offset, data, size)) { error = "SD への書き込みに失敗しました（位置か大きさが合いません）: " + key; return false; }
        return true;
    };
    if (_base.Find(key) < 0) { error = "ファイルが fa にありません: " + key; return false; }
    return put(_base, _baseOut) && (!_update || !_updateOut || put(*_update, _updateOut));   // 更新データの fa を書かない時は本体だけ
}

// ---------------------------------------------------------------------------
// 妖怪の表
// ---------------------------------------------------------------------------
bool Yw2Randomizer::LoadYokais(std::string &error) {
    Bytes *param = _files->Get(kCharaParam);
    Bytes *base = _files->Get(kCharaBase);
    if (!param || !base) { error = "chara_param / chara_base が見つかりません"; return false; }
    Table pt, bt, et;
    if (!pt.Find(*param, kParamMagic, kParamSize) || !bt.Find(*base, kBaseMagic, kBaseSize) || !et.Find(*param, kEvoMagic, kEvoSize)) {
        error = "妖怪の表の形式が想定と違います（真打 JP の fa ですか？）";
        return false;
    }
    std::map<uint32_t, size_t> baseById;
    for (int i = 0; i < bt.count; i++) baseById.emplace(RdU32(base->data() + bt.start + i * kBaseSize + 12), bt.start + i * kBaseSize);

    _yokais.clear();
    for (int i = 0; i < pt.count; i++) {
        const uint8_t *p = param->data() + pt.start + i * kParamSize;
        Yokai y;
        y.paramId = RdU32(p + 20);
        y.baseId = RdU32(p + 24);
        auto bit = baseById.find(y.baseId);
        if (bit == baseById.end()) continue;
        const uint8_t *b = base->data() + bit->second;
        for (int s = 0; s < 5; s++) { y.minStat[s] = RdI32(p + 28 + s * 4); y.maxStat[s] = RdI32(p + 48 + s * 4); }
        y.attack = RdU32(p + 72);
        y.technique = RdU32(p + 80);
        y.inspirit = RdU32(p + 88);
        for (int a = 0; a < 6; a++) y.attr[a] = AttrToFloat(RdU32(p + 108 + a * 4));
        y.soultimate = RdU32(p + 132);
        y.scoutableId = RdU32(p + 144);
        y.skill = RdU32(p + 148);
        y.money = RdI32(p + 152);
        y.exp = RdI32(p + 156);
        y.drop[0] = RdU32(p + 164); y.dropRate[0] = RdI32(p + 168);
        y.drop[1] = RdU32(p + 172); y.dropRate[1] = RdI32(p + 176);
        y.expCurve = RdI32(p + 188);
        y.evolveOffset = RdI32(p + 212);
        y.medaliumOffset = RdI32(p + 216);
        y.nameId = RdU32(b + 28);
        y.rank = RdI32(b + 68);
        y.isRare = RdU32(b + 72) != 0;
        y.isLegendary = RdU32(b + 76) != 0;
        y.tribe = RdI32(b + 108);
        y.isBoss = y.tribe == 9 || y.tribe == 0;
        y.isScoutable = y.scoutableId != 0;
        y.isStatic = y.scoutableId == 0 && y.tribe != 9 && y.tribe != 0;
        _yokais.push_back(y);
    }

    _evolutions.clear();
    for (int i = 0; i < et.count; i++) {
        const uint8_t *e = param->data() + et.start + i * kEvoSize;
        Evolution ev;
        ev.level = RdI32(e + 8);
        ev.evolveTo = RdU32(e + 12);
        for (const Yokai &y : _yokais) if (y.evolveOffset == i) { ev.base = y.paramId; break; }
        _evolutions.push_back(ev);
    }

    Bytes *combine = _files->Get(kCombine);
    Table ct;
    if (!combine || !ct.Find(*combine, kCombineMagic, kFusionSize)) { error = "合体の表が読めません"; return false; }
    _fusions.clear();
    for (int i = 0; i < ct.count; i++) {
        const uint8_t *f = combine->data() + ct.start + i * kFusionSize;
        Fusion fu;
        fu.baseIsItem = RdU32(f + 8) != 0; fu.base = RdU32(f + 12);
        fu.materialIsItem = RdU32(f + 16) != 0; fu.material = RdU32(f + 20);
        fu.evolveToIsItem = RdU32(f + 24) != 0; fu.evolveTo = RdU32(f + 28);
        fu.fusionId = RdU32(f + 32); fu.fusionIsItem = RdU32(f + 36) != 0;
        _fusions.push_back(fu);
    }
    return true;
}

// 元の exe の SaveYokais: chara_param は進化の数が変わり得るので作り直す。chara_base はその場で書き換える
bool Yw2Randomizer::SaveYokais(std::string &error) {
    for (size_t i = 0; i < _evolutions.size(); i++)
        if (Yokai *y = FindYokai(_evolutions[i].base)) y->evolveOffset = int(i);

    Bytes *param = _files->Get(kCharaParam);
    Table pt, et;
    if (!param || !pt.Find(*param, kParamMagic, kParamSize) || !et.Find(*param, kEvoMagic, kEvoSize)) { error = "chara_param を書けません"; return false; }
    const Bytes &in = *param;
    int headerCount = RdI32(in.data());
    uint32_t stringOff = RdU32(in.data() + 4);
    long endPos = FindU32(in, kParamEnd, 16);
    if (endPos < 0 || size_t(et.magicPos) < pt.start + pt.count * kParamSize || size_t(endPos) < et.start + et.count * kEvoSize ||
        stringOff > in.size()) {
        error = "chara_param の形式が想定と違います";
        return false;
    }
    Writer w;
    w.Raw(in, 0, pt.magicPos);
    w.U32(kParamMagic); w.U32(kTableType); w.I32(pt.count);
    for (int i = 0; i < pt.count; i++) {
        uint8_t e[kParamSize];
        std::memcpy(e, in.data() + pt.start + i * kParamSize, kParamSize);
        Yokai *y = FindYokai(RdU32(e + 20));
        if (y) {
            for (int s = 0; s < 5; s++) { WrU32(e + 28 + s * 4, uint32_t(y->minStat[s])); WrU32(e + 48 + s * 4, uint32_t(y->maxStat[s])); }
            WrU32(e + 72, y->attack);
            WrU32(e + 80, y->technique);
            WrU32(e + 88, y->inspirit);
            // 属性ダメージ: 変える時は 6 つとも「小数」の種類にして小数で書く（等倍も 1.0f）。
            // 種類を「整数」のまま 1.3 などを書くと、ゲームは約 10 億倍と読んで 999 ダメージになる
            bool changed = false;
            for (int a = 0; a < 6; a++) changed |= AttrToFloat(RdU32(e + 108 + a * 4)) != y->attr[a];
            if (changed) {
                size_t at[6];
                int sh[6];
                bool ok = true;
                for (int a = 0; a < 6; a++) {
                    sh[a] = FieldTypeBit(e, kParamSize, 108 + a * 4, at[a]);
                    const int cur = sh[a] < 0 ? -1 : (e[at[a]] >> sh[a]) & 3;
                    ok &= cur == 1 || cur == 2;
                }
                if (ok) {   // 形が想定どおりの時だけ。違えば元のまま（変えない）
                    for (int a = 0; a < 6; a++) {
                        e[at[a]] = uint8_t((e[at[a]] & ~(3 << sh[a])) | (2 << sh[a]));
                        uint32_t v;
                        std::memcpy(&v, &y->attr[a], 4);
                        WrU32(e + 108 + a * 4, v);
                    }
                }
            }
            WrU32(e + 132, y->soultimate);
            WrU32(e + 144, y->scoutableId);
            WrU32(e + 148, y->skill);
            WrU32(e + 152, uint32_t(y->money));
            WrU32(e + 156, uint32_t(y->exp));
            WrU32(e + 164, y->drop[0]); WrU32(e + 168, uint32_t(y->dropRate[0]));
            WrU32(e + 172, y->drop[1]); WrU32(e + 176, uint32_t(y->dropRate[1]));
            WrU32(e + 188, uint32_t(y->expCurve));
            WrU32(e + 212, uint32_t(y->evolveOffset));
            WrU32(e + 216, uint32_t(y->medaliumOffset));
            if (y->isScoutable) WrU32(e + 220, 1);
        }
        w.Raw(e, kParamSize);
    }
    size_t pos = pt.start + pt.count * kParamSize;
    w.Raw(in, pos, et.magicPos - pos);
    w.U32(kEvoMagic); w.U32(kTableType); w.I32(int(_evolutions.size()));
    for (const Evolution &ev : _evolutions) { w.U32(kEvoEntry1); w.U32(kEvoEntry2); w.I32(ev.level); w.U32(ev.evolveTo); }
    pos = et.start + et.count * kEvoSize;
    w.Raw(in, pos, endPos - pos);
    w.U32(kParamEnd);
    w.Align();
    uint32_t newStringOff = uint32_t(w.Size());
    w.Raw(in, stringOff, in.size() - stringOff);
    WrU32(w.data.data(), uint32_t(headerCount - pt.count - et.count + pt.count + int(_evolutions.size())));
    WrU32(w.data.data() + 4, newStringOff);
    *param = std::move(w.data);
    _files->MarkChanged(kCharaParam);

    Bytes *base = _files->Get(kCharaBase);
    Table bt;
    if (!base || !bt.Find(*base, kBaseMagic, kBaseSize)) { error = "chara_base を書けません"; return false; }
    for (int i = 0; i < bt.count; i++) {
        uint8_t *b = base->data() + bt.start + i * kBaseSize;
        uint32_t baseId = RdU32(b + 12);
        const Yokai *y = nullptr;
        for (const Yokai &c : _yokais) if (c.baseId == baseId) { y = &c; break; }
        if (!y) continue;
        WrU32(b + 68, uint32_t(y->rank));
        WrU32(b + 72, y->isRare ? 1 : 0);
        WrU32(b + 76, y->isLegendary ? 1 : 0);
        WrU32(b + 108, uint32_t(y->tribe));
        WrU32(b + 112, y->isClassic ? 1 : 0);
    }
    _files->MarkChanged(kCharaBase);

    // 合体（数は変わらないので EvolveTo だけ書き換える）
    Bytes *combine = _files->Get(kCombine);
    Table ct;
    if (!combine || !ct.Find(*combine, kCombineMagic, kFusionSize) || ct.count != int(_fusions.size())) { error = "合体の表を書けません"; return false; }
    for (int i = 0; i < ct.count; i++) WrU32(combine->data() + ct.start + i * kFusionSize + 28, _fusions[i].evolveTo);
    _files->MarkChanged(kCombine);
    return true;
}

Yokai *Yw2Randomizer::FindYokai(uint32_t paramId) {
    for (Yokai &y : _yokais) if (y.paramId == paramId) return &y;
    return nullptr;
}

std::vector<uint32_t> Yw2Randomizer::Ids(bool scoutable, bool rankE) const {
    std::vector<uint32_t> out;
    for (const Yokai &y : _yokais) {
        if (scoutable ? !y.isScoutable : !y.isStatic) continue;
        if (rankE && y.rank != 0) continue;
        out.push_back(y.paramId);
    }
    return out;
}

uint32_t Yw2Randomizer::RandomItem() { return yw2::kItems[_rng.Next(0, int(yw2::kItemsCount))].id; }

int Yw2Randomizer::ScaleLevel(int level, int pct) const {
    if (pct <= 0 || level <= 0) return level;
    int v = level + RoundEven(double(level) * pct / 100.0);
    return v > 99 ? 99 : v;
}

// ---------------------------------------------------------------------------
// 各ランダム化
// ---------------------------------------------------------------------------
void Yw2Randomizer::YokaiInheritance(const Yokai &o, Yokai &n) {
    if (_opt.tribe == Mode::Follow) n.tribe = o.tribe;
    if (_opt.rank == Mode::Follow) n.rank = _rng.Next(o.rank, 6);
    if (_opt.rarity == Mode::Follow) {
        n.isRare = o.isRare; n.isLegendary = o.isLegendary; n.isClassic = o.isClassic;
        n.isBoss = o.isBoss; n.isStatic = o.isStatic; n.isScoutable = o.isScoutable;
    }
    if (_opt.attribute == Mode::Follow) std::memcpy(n.attr, o.attr, sizeof n.attr);
    if (_opt.baseStat == StatMode::Random) {
        for (int i = 0; i < 5; i++) {
            if (i == 0) {
                n.minStat[i] = o.minStat[i] + _rng.Next(10, 21) + n.rank;
                n.maxStat[i] = o.maxStat[i] + _rng.Next(10, 21) + n.rank * 5;
            } else {
                n.minStat[i] = o.minStat[i] + _rng.Next(5, 11) + n.rank;
                n.maxStat[i] = o.maxStat[i] + _rng.Next(5, 11) + n.rank * 5;
            }
        }
    }
    // ランク準拠では進化・合体の後もその妖怪のランクだけで決める（進化前より弱くなることもある）
    if (_opt.attack == Mode::Follow) n.attack = o.attack;
    if (_opt.technique == Mode::Follow) n.technique = o.technique;
    if (_opt.inspirit == Mode::Follow) n.inspirit = o.inspirit;
    if (_opt.soultimate == Mode::Follow) n.soultimate = o.soultimate;
}

// ランク準拠のステータス（E=0 〜 S=5）。
// HP はランクで範囲を決める。ほかの 4 つは最大値の合計をランクで決め（E 約 240 〜 S 約 560、±3%）、配分だけをランダムにする。
// ランクの差（1 段で 64）が揺れ（±3%）より大きいので、合計は必ず上のランクのほうが高い
void Yw2Randomizer::RankStats(Yokai &y) {
    const int r = y.rank < 0 ? 0 : y.rank > 5 ? 5 : y.rank;
    y.minStat[0] = 23 + r * 14 / 5 + _rng.Next(0, 3);
    y.maxStat[0] = 233 + r * 46 / 5 + _rng.Next(0, 6);
    int w[4], sum = 0;
    for (int k = 0; k < 4; k++) { w[k] = _rng.Next(80, 121); sum += w[k]; }
    const int total = (240 + 64 * r) * _rng.Next(97, 104) / 100;
    for (int k = 0; k < 4; k++) {
        int mx = total * w[k] / sum;
        mx = mx < 30 ? 30 : mx > 220 ? 220 : mx;
        int mn = mx * 12 / 100 + _rng.Next(0, 3);
        mn = mn < 1 ? 1 : mn;
        // レア・レジェンドの上乗せは元の exe と同じ
        if (y.isRare && !y.isLegendary && y.tribe != 9) mn += int(0.07 * mn);
        if (y.isLegendary && y.tribe != 9) mn += int(0.1 * mn);
        if (y.tribe == 9) mn += int(0.25 * mn);
        y.minStat[k + 1] = mn;
        y.maxStat[k + 1] = mx;
    }
}

void Yw2Randomizer::RemoveUnscoutable() {
    for (size_t i = 0; i < yw2::kUnscoutableAllowedCount; i++) {
        if (Yokai *y = FindYokai(yw2::kUnscoutableAllowed[i])) {
            y->medaliumOffset = 1;
            y->isScoutable = true;
            y->scoutableId = 6636337u;
        }
    }
}

bool Yw2Randomizer::RandomizeSoul(std::string &error) {
    Bytes *data = _files->Get(kSoul);
    if (!data) { error = "魂の表が見つかりません"; return false; }
    // 元の exe の GetSoulYokaiOffsets
    std::vector<size_t> offsets;
    const Bytes &d = *data;
    long start = -1;
    for (size_t i = 16; i + 12 <= d.size(); i += 4) if (RdU32(d.data() + i) == 1768302969u) { start = long(i); break; }
    if (start >= 0) {
        int count = RdI32(d.data() + start + 8);
        size_t p = start + 12;
        for (int j = 0; j < count; j++) {
            while (p + 8 <= d.size()) {
                uint32_t tag = RdU32(d.data() + p);
                int n = int(RdU32(d.data() + p + 4) & 0xFF);
                if (tag == 653726296u && n == 1 && p + 12 <= d.size()) offsets.push_back(p + 8);
                p += 8 + n * 4;
                if (tag == 3733384906u) break;
            }
        }
    }
    std::vector<uint32_t> souls, pool;
    for (size_t o : offsets) souls.push_back(RdU32(d.data() + o));
    pool = souls;
    for (size_t i = 0; i < souls.size(); i++) {
        int k = _rng.Next(0, int(pool.size()));
        souls[i] = pool[k];
        pool.erase(pool.begin() + k);
    }
    for (size_t i = 0; i < offsets.size(); i++) WrU32(*data, offsets[i], souls[i]);
    _files->MarkChanged(kSoul);
    return true;
}

bool Yw2Randomizer::RandomizeLegendary(std::string &error) {
    Bytes *data = _files->Get(kLegend);
    Table t;
    if (!data || !t.Find(*data, kLegendMagic, kLegendSize)) { error = "レジェンドの表が読めません"; return false; }
    for (Yokai &y : _yokais) y.isLegendary = false;
    std::vector<uint32_t> pool = Ids(true);
    for (int j = 0; j < t.count; j++) {
        if (pool.empty()) break;
        uint8_t *e = data->data() + t.start + j * kLegendSize;
        int k = _rng.Next(0, int(pool.size()));
        uint32_t id = pool[k];
        pool.erase(pool.begin() + k);
        WrU32(e + 16, id);
        Yokai *y = FindYokai(id);
        if (y) {
            y->isLegendary = true;
            if (_opt.lockLegendary) { y->scoutableId = 0; y->isScoutable = false; }
        }
        for (int r = 0; r < 8; r++) {
            if (_opt.legendRequirement && !pool.empty()) {
                int q = _rng.Next(0, int(pool.size()));
                WrU32(e + 20 + r * 8, pool[q]);
                pool.erase(pool.begin() + q);
            }
            WrU32(e + 24 + r * 8, 1);   // 元の exe は spoil=true で書く
        }
        WrU32(e + 84, 8);
        WrU32(e + 88, 0);
        char buf[160];
        std::snprintf(buf, sizeof buf, "レジェンド %d: %s", j + 1, YokaiName(id).c_str());
        std::string note = buf;
        note += " / 封印:";
        for (int r = 0; r < 8; r++) note += " " + YokaiName(RdU32(e + 20 + r * 8));
        _notes.push_back(note);
    }
    _files->MarkChanged(kLegend);
    return true;
}

void Yw2Randomizer::RandomizeYokai() {
    // とりつきの候補: 元の exe の YW2 用の一覧のうち、真打の元のデータでスカウトできる妖怪が実際に持っているものだけ。
    // 一覧には真打に無い（名前も効果も無い）ID が混ざっていて、それを入れると「とりつき」が空欄になる
    std::vector<uint32_t> inspiritPool;
    {
        std::set<uint32_t> used;
        for (const Yokai &y : _yokais) if (y.isScoutable) used.insert(y.inspirit);
        for (size_t i = 0; i < yw2::kInspiritsCount; i++)
            if (used.count(yw2::kInspirits[i].id)) inspiritPool.push_back(yw2::kInspirits[i].id);
        if (inspiritPool.empty())
            for (size_t i = 0; i < yw2::kInspiritsCount; i++) inspiritPool.push_back(yw2::kInspirits[i].id);
    }
    for (Yokai &y : _yokais) {
        if (_opt.drop) {
            std::vector<int> two = _rng.Distinct(0, int(yw2::kItemsCount), 2);
            y.drop[0] = yw2::kItems[two[0]].id;
            y.drop[1] = yw2::kItems[two.size() > 1 ? two[1] : two[0]].id;
        }
        if (y.isScoutable) {
            if (_opt.tribe != Mode::Unchanged) y.tribe = _rng.Next(1, int(yw2::kTribesCount) - 1);
            if (_opt.rank != Mode::Unchanged) y.rank = _rng.Next(0, 6);
            if (_opt.rarity != Mode::Unchanged) y.isRare = _rng.Probability({80, 20}) == 1;
            if (_opt.expCurve) y.expCurve = _rng.Next(0, 7);
            if (_opt.attribute != Mode::Unchanged) {
                int guard = _rng.Next(0, 6);
                int weak = _rng.NextExcept(0, 6, guard);
                int guardDamage = _rng.Next(3, 8);
                int weakDamage = _rng.Next(13, 18);
                for (int a = 0; a < 6; a++) y.attr[a] = a == guard ? float(guardDamage) * 0.1f : a == weak ? float(weakDamage) * 0.1f : 1.0f;
            }
            if (_opt.baseStat == StatMode::Shuffle) {
                for (int *arr : {y.minStat, y.maxStat})
                    for (int n = 5; n > 1;) { n--; int k = _rng.Next(n + 1); std::swap(arr[k], arr[n]); }
            } else if (_opt.baseStat == StatMode::RankBased) {
                RankStats(y);
            } else if (_opt.baseStat == StatMode::Random) {
                int bonusRank = y.rank * 10;
                for (int k = 0; k < 5; k++) {
                    int mn, mx;
                    if (k == 0) { mn = _rng.Next(23, 38); mx = _rng.Next(233, 280); }
                    else { mn = _rng.Next(1, 24); mx = _rng.Next(43, 155); }
                    if (y.isRare && !y.isLegendary && y.tribe != 9) mn += int(0.07 * mn);
                    if (y.isLegendary && y.tribe != 9) mn += int(0.1 * mn);
                    if (y.tribe == 9) mn += int(0.25 * mn);
                    int bonus = int(bonusRank * 0.01 * mn);
                    mn += bonus;
                    mx += int(bonusRank * 0.01 * mn);
                    y.minStat[k] = mn;
                    y.maxStat[k] = mx;
                }
            }
        }
        if (y.isScoutable || y.isStatic) {
            if (_opt.attack != Mode::Unchanged) y.attack = yw2::kAttacks[_rng.Next(int(yw2::kAttacksCount))].id;
            if (_opt.technique != Mode::Unchanged) y.technique = yw2::kTechniques[_rng.Next(int(yw2::kTechniquesCount))].id;
            if (_opt.inspirit != Mode::Unchanged) y.inspirit = inspiritPool[_rng.Next(int(inspiritPool.size()))];
            if (_opt.soultimate != Mode::Unchanged) y.soultimate = yw2::kSoultimates[_rng.Next(int(yw2::kSoultimatesCount))].id;
            if (_opt.skill) y.skill = yw2::kSkills[_rng.Next(int(yw2::kSkillsCount))].id;
            if (_opt.scaleMoney && y.money > 35) y.money = 5 + (y.rank + 1) * 6;
            if (_opt.scaleExp && y.exp > 46) y.exp = 26 + (y.rank + 1) * 4;
        }
    }

    // 元の exe の FixYokai（ストーリーで詰まらないように）
    for (auto [id, maxRank] : {std::pair<uint32_t, int>{kFidgephant, 1}, std::pair<uint32_t, int>{kBrushido, 0}}) {
        Yokai *y = FindYokai(id);
        if (!y) continue;
        const bool lowered = id == kBrushido ? y->rank != 0 : y->rank > maxRank;
        if (id == kBrushido) y->rank = 0;
        else if (y->rank > maxRank) y->rank = maxRank;
        // ランク準拠なら、下げたランクに合わせてステータスも作り直す
        if (lowered && y->isScoutable && _opt.baseStat == StatMode::RankBased) RankStats(*y);
    }

    if (_opt.evolution) {
        auto notBase = [&](uint32_t id) {
            for (const Evolution &e : _evolutions) if (e.base == id) return false;
            return true;
        };
        std::vector<uint32_t> pool;
        for (const Yokai &y : _yokais) if (y.isScoutable && notBase(y.paramId)) pool.push_back(y.paramId);
        if (_opt.newEvolution) {
            int scoutable = int(Ids(true).size());
            int add = _rng.Next(0, 10 * scoutable / 100);
            for (int i = 0; i < add && !pool.empty(); i++) {
                int k = _rng.Next(0, int(pool.size()));
                Evolution e;
                e.base = pool[k];
                e.level = _rng.Next(1, 99);
                pool.erase(pool.begin() + k);
                _evolutions.push_back(e);
            }
        }
        for (Evolution &e : _evolutions) {
            if (pool.empty()) break;
            int k = _rng.Next(0, int(pool.size()));
            e.evolveTo = pool[k];
            pool.erase(pool.begin() + k);
        }
    }

    if (_opt.fusion) {
        std::vector<uint32_t> pool;
        for (const Yokai &y : _yokais) {
            if (!y.isScoutable) continue;
            bool used = false;
            for (const Fusion &f : _fusions) used |= f.base == y.paramId || f.material == y.paramId;
            if (!used) pool.push_back(y.paramId);
        }
        for (Fusion &f : _fusions) {
            if (f.baseIsItem || f.evolveToIsItem || pool.empty()) continue;
            int k = _rng.Next(0, int(pool.size()));
            f.evolveTo = pool[k];
            pool.erase(pool.begin() + k);
        }
    }

    for (const Evolution &e : _evolutions) {
        Yokai *o = FindYokai(e.base), *n = FindYokai(e.evolveTo);
        if (o && n) YokaiInheritance(*o, *n);
    }
    for (const Fusion &f : _fusions) {
        if (f.baseIsItem || f.evolveToIsItem) continue;
        Yokai *o = FindYokai(f.base), *n = FindYokai(f.evolveTo);
        if (o && n) YokaiInheritance(*o, *n);
    }

    if (_opt.bossStatPct > 0) {
        for (Yokai &y : _yokais) {
            if (y.isScoutable) continue;
            for (int s = 0; s < 5; s++) {
                y.minStat[s] += RoundEven(double(_opt.bossStatPct) * y.minStat[s] / 100.0);
                y.maxStat[s] += RoundEven(double(_opt.bossStatPct) * y.maxStat[s] / 100.0);
            }
        }
    }
}

bool Yw2Randomizer::RandomizeStatic(std::string &error) {
    Bytes *data = _files->Get(kCommonEnc);
    Table t;
    if (!data || !t.Find(*data, kEncMagic, kEncSize)) { error = "固定妖怪の表が読めません"; return false; }
    std::vector<uint32_t> scout = Ids(true), stat = Ids(false);
    for (int j = 0; j < t.count; j++) {
        uint8_t *e = data->data() + t.start + j * kEncSize;
        uint32_t id = RdU32(e + 8);
        int level = RdI32(e + 12);
        Yokai *y = FindYokai(id);
        if (!y) continue;
        if (y->isScoutable && !scout.empty()) id = scout[_rng.Next(0, int(scout.size()))];
        else if (y->isStatic && !stat.empty()) id = stat[_rng.Next(0, int(stat.size()))];
        WrU32(e + 8, id);
        WrU32(e + 12, uint32_t(ScaleLevel(level, _opt.staticLevelPct)));
    }
    _files->MarkChanged(kCommonEnc);
    return true;
}

// 野生（wild=true）または宝箱（wild=false）: data/res/map/<名前>/<名前>.pck の中の表を書き換える
// 書き出した fa の上で、1 マップずつ読んで書き換え、すぐ書き込む（溜めない）
bool Yw2Randomizer::RandomizeMaps(bool wild, bool randomize, std::string &error) {
    std::vector<uint32_t> scout = Ids(true), poor = Ids(true, true), stat = Ids(false);
    const std::string suffix = wild ? "_enc_0.03a.cfg.bin" : "_tbox.cfg.bin";
    int maps = 0;
    for (const std::string &name : _files->SubFolders("data/res/map/")) {
        const std::string pckPath = "data/res/map/" + name + "/" + name + ".pck";
        if (!_files->Has(pckPath)) continue;
        // pck 全体は読まない（大きいので）。中の表と目的のファイルだけ読む
        XpckEntry ent;
        auto read = [&](size_t off, void *buf, size_t n) { return _files->ReadRange(pckPath, off, buf, n); };
        if (!XpckFind(read, _files->SizeOf(pckPath), name + suffix, ent)) continue;
        Bytes sub(ent.size);
        if (!read(ent.offset, sub.data(), sub.size())) continue;
        Table t;
        if (!t.Find(sub, wild ? kEncMagic : kTboxMagic, wild ? kEncSize : kTboxSize) || t.count == 0) continue;
        for (int j = 0; randomize && j < t.count; j++) {
            size_t at = t.start + j * (wild ? kEncSize : kTboxSize);
            if (wild) {
                uint32_t id = RdU32(sub.data() + at + 8);
                int level = RdI32(sub.data() + at + 12);
                Yokai *y = FindYokai(id);
                if (!y) continue;
                if (y->isScoutable) {
                    const std::vector<uint32_t> &pool = j < 6 ? poor : scout;
                    if (!pool.empty()) id = pool[_rng.Next(0, int(pool.size()))];
                } else if (y->isStatic && !stat.empty()) {
                    id = stat[_rng.Next(0, int(stat.size()))];
                }
                WrU32(sub.data() + at + 8, id);
                WrU32(sub.data() + at + 12, uint32_t(ScaleLevel(level, _opt.wildLevelPct)));
            } else {
                uint32_t item = RdU32(sub.data() + at + 8);
                if (!InTable(yw2::kItems, yw2::kItemsCount, item)) continue;
                WrU32(sub.data() + at + 8, RandomItem());
            }
        }
        if (!_files->WriteRange(pckPath, ent.offset, sub.data(), sub.size(), error)) return false;
        maps++;
    }
    char buf[96];
    std::snprintf(buf, sizeof buf, "%s: %d マップ", wild ? "野生妖怪" : "宝箱", maps);
    _notes.push_back(buf);
    return true;
}

bool Yw2Randomizer::RandomizeShop(bool randomize, std::string &error) {
    // クエストで要るアイテムは変えない（元の exe の GetQuestRequiredItems）
    std::set<uint32_t> keep = {kQuestItem};
    if (Bytes *q = _files->Get(kQuest)) {
        const Bytes &d = *q;
        for (size_t i = 12; i + 8 <= d.size(); i += 4)
            if (RdU32(d.data() + i - 12) == 592331920u && RdU32(d.data() + i - 8) == 4294907139u && RdU32(d.data() + i - 4) == 3)
                keep.insert(RdU32(d.data() + i));
    }
    int shops = 0;
    for (const std::string &name : _files->FilesIn("data/res/shop/")) {
        if (name.compare(0, 8, "shop_shp") != 0) continue;
        const std::string path = "data/res/shop/" + name;
        // 1 店ずつ読んで書き換え、すぐ書き込む
        Bytes data;
        Table t;
        if (!_files->Load(path, data) || !t.Find(data, kShopMagic, kShopSize, 12) || t.count == 0) continue;
        for (int i = 0; randomize && i < t.count; i++) {
            const size_t at = t.start + i * kShopSize + 12;
            uint32_t item = RdU32(data.data() + at);
            if (InTable(yw2::kItems, yw2::kItemsCount, item) && !keep.count(item)) WrU32(data.data() + at, RandomItem());
        }
        if (!_files->WriteRange(path, 0, data.data(), data.size(), error)) return false;
        shops++;
    }
    char buf[64];
    std::snprintf(buf, sizeof buf, "ショップ: %d 店", shops);
    _notes.push_back(buf);
    return true;
}

bool Yw2Randomizer::RandomizeCrank(std::string &error) {
    Bytes *data = _files->Need(kCapsule, "ガシャの表", error);
    if (!data) return false;
    Table t;
    if (!t.Find(*data, kCapsuleMagic, kCapsuleSize)) {
        char b[96];
        std::snprintf(b, sizeof b, "ガシャの表の形が想定と違います（%u バイト / 目印 %s）", unsigned(data->size()),
                      FindU32(*data, kCapsuleMagic, 16) >= 0 ? "あり" : "なし");
        error = b;
        return false;
    }
    std::vector<uint32_t> scout = Ids(true);
    for (int i = 0; i < t.count; i++) {
        uint8_t *e = data->data() + t.start + i * kCapsuleSize;
        uint32_t id = RdU32(e + 16);
        if (std::find(scout.begin(), scout.end(), id) != scout.end()) WrU32(e + 16, scout[_rng.Next(0, int(scout.size()))]);
        else if (InTable(yw2::kItems, yw2::kItemsCount, id)) WrU32(e + 16, RandomItem());
    }
    _files->MarkChanged(kCapsule);
    return true;
}

// 元の exe の FixStory（日本語版の分岐）
bool Yw2Randomizer::FixStory(std::string &error) {
    Bytes *quest = _files->Get(kQuest);
    if (!quest) { error = "クエストの表が見つかりません"; return false; }
    for (uint32_t oldId : {1027456556u, 307797298u}) {
        Bytes &d = *quest;
        for (size_t i = 12; i + 4 <= d.size(); i += 4)
            if (RdU32(d.data() + i) == oldId && RdU32(d.data() + i - 4) == 2 && RdU32(d.data() + i - 8) == 4294907139u &&
                RdU32(d.data() + i - 12) == 592331920u)
                WrU32(d.data() + i, kJibanyan);
    }
    _files->MarkChanged(kQuest);

    if (Bytes *t = _files->Get(kTerritory)) {
        for (size_t off : {572u, 600u, 628u}) WrU32(*t, off, kJibanyan);
        _files->MarkChanged(kTerritory);
    }
    return true;
}

// 詰み防止のうち、マップ・ショップの分（書き出した fa の上で。ショップのランダム化の後）
// apply=false（差分で、今回は詰み防止をしない）なら元の中身を書き戻す
bool Yw2Randomizer::FixStoryInPlace(bool apply, std::string &error) {
    const uint8_t questItem[4] = {uint8_t(kQuestItem), uint8_t(kQuestItem >> 8), uint8_t(kQuestItem >> 16), uint8_t(kQuestItem >> 24)};
    const uint8_t fidge[4] = {uint8_t(kFidgephant), uint8_t(kFidgephant >> 8), uint8_t(kFidgephant >> 16), uint8_t(kFidgephant >> 24)};
    for (auto [path, off] : {std::pair<const char *, size_t>{"data/res/shop/shop_shpN024.cfg.bin", 148},
                             std::pair<const char *, size_t>{"data/res/shop/shop_shpN024_0.01n.cfg.bin", 252}}) {
        if (!apply) continue;   // ショップは、元に戻す時はショップの処理で丸ごと書き戻している
        if (_files->Has(path) && off + 4 <= _files->SizeOf(path) && !_files->WriteRange(path, off, questItem, 4, error)) return false;
    }
    const char *pck = "data/res/map/t131g00/t131g00.pck";
    if (_files->Has(pck)) {
        for (size_t off : {8052u, 8088u, 8124u, 8160u, 9852u, 9888u, 10104u}) {
            uint8_t v[4];
            if (!apply && !_files->ReadRange(pck, off, v, 4)) { error = "読めません: t131g00.pck"; return false; }
            if (!_files->WriteRange(pck, off, apply ? fidge : v, 4, error)) return false;
        }
    }
    return true;
}

bool Yw2Randomizer::RunTables(const std::function<void(const char *)> &step, std::string &error) {
    auto Step = [&](const char *s) { if (step) step(s); };
    Step("妖怪の表を読み込み中");
    if (!LoadYokais(error)) return false;
    if (_opt.unlockUnscoutable) RemoveUnscoutable();
    if (_opt.soul) { Step("魂"); if (!RandomizeSoul(error)) return false; }
    if (_opt.legendary) { Step("レジェンド妖怪"); if (!RandomizeLegendary(error)) return false; }
    Step("妖怪");
    RandomizeYokai();
    if (!SaveYokais(error)) return false;
    if (_opt.staticYokai) { Step("固定妖怪"); if (!RandomizeStatic(error)) return false; }
    if (_opt.crank) { Step("ガシャ"); if (!RandomizeCrank(error)) return false; }
    if (_opt.avoidBlocked) { Step("ストーリーの修正"); if (!FixStory(error)) return false; }
    // 2 段目で書き換えるファイルは、書き出しの時にほかと中身を共有させない（次の差分で使うので、項目が OFF でも）
    for (const std::string &name : _files->SubFolders("data/res/map/")) _files->MarkInPlace("data/res/map/" + name + "/" + name + ".pck");
    for (const std::string &name : _files->FilesIn("data/res/shop/")) _files->MarkInPlace("data/res/shop/" + name);
    // 表のファイルは余裕を取って書く（次の差分で大きくなっても入るように）
    for (const char *t : {kCharaParam, kCharaBase, kLegend, kCombine, kSoul, kCommonEnc, kCapsule, kQuest, kTerritory})
        if (_files->Has(t)) _files->MarkTable(t);
    return true;
}

bool Yw2Randomizer::RunInPlace(FileStore &files, bool restore, const std::function<void(const char *)> &step, std::string &error) {
    auto Step = [&](const char *s) { if (step) step(s); };
    _files = &files;
    // t131g00.pck の詰み防止の位置は、野生の表と重なるかもしれないので、元に戻すのは野生より先
    if (restore && !_opt.avoidBlocked && !FixStoryInPlace(false, error)) return false;
    if (_opt.wild || restore) { Step("野生妖怪"); if (!RandomizeMaps(true, _opt.wild, error)) return false; }
    if (_opt.shop || restore) { Step("ショップ"); if (!RandomizeShop(_opt.shop, error)) return false; }
    if (_opt.treasure || restore) { Step("宝箱"); if (!RandomizeMaps(false, _opt.treasure, error)) return false; }
    if (_opt.avoidBlocked) { Step("ストーリーの修正（マップ・ショップ）"); if (!FixStoryInPlace(true, error)) return false; }
    return true;
}

// 1 行ずつ out に渡す（全部を 1 つの文字列にすると、生成直後のメモリが足りない時に CTRPF ごと落ちる）
void Yw2Randomizer::WriteLog(const std::function<void(const char *)> &out) const {
    char buf[512];
    std::snprintf(buf, sizeof buf, "Random seed: %u\n\n", unsigned(_rng.Seed()));
    out(buf);
    for (const std::string &n : _notes) { out(n.c_str()); out("\n"); }
    out("\nYo-kai Information:\n");
    for (const Yokai &y : _yokais) {
        if (!y.isScoutable && !y.isStatic) continue;
        std::snprintf(buf, sizeof buf,
                      "- %s: 種族 %s / ランク %c%s%s / HP %d-%d 力 %d-%d 妖 %d-%d 守 %d-%d 速 %d-%d\n"
                      "    こうげき %s / 妖術 %s / とりつき %s / ひっさつ %s / スキル %s / ドロップ %s, %s\n",
                      YokaiName(y.paramId).c_str(), y.tribe >= 0 && size_t(y.tribe) < yw2::kTribesCount ? yw2::kTribes[y.tribe] : "?",
                      "EDCBAS"[y.rank >= 0 && y.rank < 6 ? y.rank : 0], y.isRare ? " レア" : "", y.isLegendary ? " レジェンド" : "",
                      y.minStat[0], y.maxStat[0], y.minStat[1], y.maxStat[1], y.minStat[2], y.maxStat[2], y.minStat[3], y.maxStat[3],
                      y.minStat[4], y.maxStat[4], IdName(yw2::kAttacks, yw2::kAttacksCount, y.attack).c_str(),
                      IdName(yw2::kTechniques, yw2::kTechniquesCount, y.technique).c_str(),
                      IdName(yw2::kInspirits, yw2::kInspiritsCount, y.inspirit).c_str(),
                      IdName(yw2::kSoultimates, yw2::kSoultimatesCount, y.soultimate).c_str(),
                      IdName(yw2::kSkills, yw2::kSkillsCount, y.skill).c_str(), IdName(yw2::kItems, yw2::kItemsCount, y.drop[0]).c_str(),
                      IdName(yw2::kItems, yw2::kItemsCount, y.drop[1]).c_str());
        out(buf);
    }
    out("\nEvolution Information:\n");
    for (const Evolution &e : _evolutions) {
        if (!e.base) continue;
        std::snprintf(buf, sizeof buf, "- %s -> %s (Lv %d)\n", YokaiName(e.base).c_str(), YokaiName(e.evolveTo).c_str(), e.level);
        out(buf);
    }
    out("\nFusion Information:\n");
    for (const Fusion &f : _fusions) {
        if (f.baseIsItem || f.evolveToIsItem) continue;
        std::snprintf(buf, sizeof buf, "- %s + %s -> %s\n", YokaiName(f.base).c_str(),
                      f.materialIsItem ? IdName(yw2::kItems, yw2::kItemsCount, f.material).c_str() : YokaiName(f.material).c_str(),
                      YokaiName(f.evolveTo).c_str());
        out(buf);
    }
}

std::string Yw2Randomizer::Log() const {
    std::string s;
    WriteLog([&](const char *t) { s += t; });
    return s;
}

// ゲーム（code.bin 0x4d1378、CHARA_PARAM_INFO を読む所）は、項目の 23〜28 番目の値（+108〜+128）を小数として読む。
// 種類が整数なら中身を整数として読んで小数に直す（vcvt.f32.s32）、小数ならそのまま
int FixAttributeTypes(Bytes &param) {
    Table pt;
    if (!pt.Find(param, kParamMagic, kParamSize)) return -1;
    if (pt.start + size_t(pt.count) * kParamSize > param.size()) return -1;
    int fixed = 0;
    for (int i = 0; i < pt.count; i++) {
        uint8_t *e = param.data() + pt.start + i * kParamSize;
        size_t at[6];
        int sh[6];
        for (int a = 0; a < 6; a++) {
            sh[a] = FieldTypeBit(e, kParamSize, 108 + a * 4, at[a]);
            if (sh[a] < 0) return -1;
            const int cur = (e[at[a]] >> sh[a]) & 3;
            if (cur != 1 && cur != 2) return -1;
        }
        bool changed = false;
        for (int a = 0; a < 6; a++) {
            const int want = RdU32(e + 108 + a * 4) == 1 ? 1 : 2;
            const int cur = (e[at[a]] >> sh[a]) & 3;
            if (cur == want) continue;
            e[at[a]] = uint8_t((e[at[a]] & ~(3 << sh[a])) | (want << sh[a]));
            changed = true;
        }
        if (changed) fixed++;
    }
    return fixed;
}
} // namespace rnd
