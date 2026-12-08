// YKWrandomizer（Tiniifan, MIT）の Games/YW3/YW3.cs と Randomizer.cs を移したもの。
// 元と違う点:
//  - 乱数はシード付き。設定は真打・初代の 3gx と同じ形（Options）。バスターズT の 5 つは Options の btA など
//  - 「弱点を受け継ぐ」で、元は得意（Strongest）に親の弱点を入れていたのを、弱点（Weakness）に入れる
//  - 「バスターズT を受け継ぐ」で、元は「受け継ぐ」以外の時に受け継いでいた（逆）のを、「受け継ぐ」の時だけに
//  - 「基本ステータス: ランダム」の受け継ぎで、計算した値を捨てていたのを効くように（真打の 3gx と同じ足し方）
//  - 属性は 1 つの設定（真打と同じ）で、得意・弱点の両方を変える／受け継ぐ（元は得意と弱点が別の設定）
//  - 進化の後の受け継ぎは、進化前 → 進化後に（元は自分から自分へ受け継いでいて効いていなかった）
//  - 「仲間にできない妖怪を解禁」は元の 1 つ目（ボス以外の 100 体の表を変える）だけ。2 つ目（ボス 109 体を
//    新しい妖怪として足す）はしない（ボスは仲間にできないもの）
//  - 表の値の数が想定と違う時は、何も変えずに止める（日本版の形の確かめ）
#include "Yw3Randomizer.hpp"
#include "JpNames.hpp"
#include "Search.hpp"
#include "Xpck.hpp"
#include "Yw1Randomizer.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <set>

namespace rnd {
namespace {
// chara_param（CHARA_PARAM_INFO）の値の位置（YKWrandomizer の YW3 Charaparam の並び）
enum P : size_t {
    pParam = 0, pBase = 1, pShow = 2, pMedal = 3,
    pMinHp = 5, pMinStr = 6, pMinSpi = 7, pMinSpd = 8, pMinDef = 9,
    pMaxHp = 10, pMaxStr = 11, pMaxSpi = 12, pMaxDef = 13, pMaxSpd = 14,
    pCurve = 15, pStrongest = 16, pWeakness = 17, pAttack = 19, pAttackPct = 20, pTechnique = 21, pTechniquePct = 22,
    pInspirit = 23, pInspiritPct = 24, pGuardPct = 26, pSoultimate = 27, pSkill = 28, pBattleType = 30, pScout = 31,
    pEvolve = 38, pCount = 41
};
// Yokai の minStat / maxStat の並び（HP・力・妖力・守り・素早さ）での、chara_param の位置
const size_t kMinAt[5] = {pMinHp, pMinStr, pMinSpi, pMinDef, pMinSpd};
const size_t kMaxAt[5] = {pMaxHp, pMaxStr, pMaxSpi, pMaxDef, pMaxSpd};
// chara_base（CHARA_BASE_YOKAI_INFO）
enum B : size_t {
    bBase = 0, bName = 4, bRank = 14, bRare = 15, bLegend = 16, bPionner = 17, bCommandant = 18, bTribe = 23,
    bDeva = 28, bMystery = 29, bTreasure = 30, bCount = 31
};
// battle_chara_param（BATTLE_CHARA_PARAM_INFO）
enum BP : size_t { bpParam = 0, bpMoney = 3, bpExp = 4, bpDrop1 = 5, bpRate1 = 6, bpDrop2 = 7, bpRate2 = 8, bpCount = 10 };
// hackslash_chara_param（HACKSLASH_CHARA_PARAM_INFO）: バスターズT
enum H : size_t { hParam = 0, hSkill = 3, hSoultimate = 4, hA = 5, hY = 6, hX = 7, hCount = 20 };
constexpr size_t kEvolveCount = 2;     // ParamHash, Level
constexpr size_t kCombineCount = 8;    // BaseIsItem, Base, MaterialIsItem, Material, EvolveToIsItem, EvolveTo, Hash, CombineIsItem
constexpr size_t kLegendCount = 22;    // Hash, Yokai, (Seal, Spoil) x 8, SealNumbers, …
constexpr size_t kCapsuleCount = 10;   // Hash, Unk, ItemOrYokai, …
constexpr size_t kItemMin = 12;        // ItemHash … PurchasePrice（11 番目）
constexpr size_t kShopCount = 11;      // Hash, Item, Price, …, ValidConditionIndex（9 番目）, …
constexpr size_t kTboxCount = 6;       // Unk, Item, …

constexpr int kTribeBoss = 12, kTribeUntribe = 0;
constexpr uint32_t kBadSkill = 0x5876010Eu;   // YKWrandomizer の表にあるが日本版に無いスキル（使わない）
constexpr uint32_t kFixShopMaddiman = 0x6BE1ACBFu, kFixShopYoNet = 0x5885594Bu;

// 元の UnlockUnscoutableYokai の 1 つ目の表（ボス以外の、仲間にできない妖怪: 指名手配・黒服など）
const uint32_t kUnlockParams[] = {
    0x7D7ED684U, 0xF21C41D3U, 0x0076990EU, 0xB8CAFE6BU, 0x52AB50DAU, 0xEA1737BFU,
    0x77C00F06U, 0x6575A0E8U, 0x85AAD7DBU, 0xBF02E281U, 0x150B2A0AU, 0xADB74D6FU,
    0x88DC12B3U, 0x3ADEAC54U, 0x286B03BAU, 0x47D6E3DEU, 0x079CE713U, 0xAD952F98U,
    0x4D4A58ABU, 0xB59E59F4U, 0xA72BF61AU, 0x90F50628U, 0xC896167EU, 0x702A711BU,
    0x4A824441U, 0xF23E2324U, 0x5837EBAFU, 0x6FE91B9DU, 0xD7557CF8U, 0x378A0BCBU,
    0xCF5E0A94U, 0xDDEBA57AU, 0xF880FAA6U, 0x403C9DC3U, 0x0AEA227BU, 0x4D0E9D45U,
    0x7AD06D77U, 0x88BAB5AAU, 0x706EB4F5U, 0x62DB1B1BU, 0xDA677C7EU, 0xFF0C23A2U,
    0xEDB98C4CU, 0x7488337DU, 0x663D9C93U, 0x86E2EBA0U, 0x7E36EAFFU, 0xC68A8D9AU,
    0x6C834511U, 0xE3E1D246U, 0xBB82C210U, 0x3996902FU, 0x332849ADU, 0x99218126U,
    0x39B4F2D8U, 0xCBDE2A05U, 0x661FFE64U, 0x51C10E56U, 0x09A21E00U, 0x7E148808U,
    0x6CA127E6U, 0x7326888EU, 0xCB9AEFEBU, 0xF6FAC65BU, 0x9ABFBF04U, 0x0DD65E3FU,
    0x4A7624EFU, 0x58C38B01U, 0x612EDE03U, 0xD992B966U, 0x444581DFU, 0x89AB487BU,
    0x698D03C5U, 0x9BE7DB18U, 0x36260F79U, 0xABF137C0U, 0xA14FEE42U, 0xABD35537U,
    0x96B37C87U, 0x3CBAB40CU, 0xE6CDF665U, 0x6E23B836U, 0xBD1EE51BU, 0xCE94A93FU,
    0xCA722EB7U, 0xC0CCF735U, 0x9F67FB89U, 0x10056CDEU, 0x95FB40FCU, 0x5674D2DEU,
    0xF003D96AU, 0x3062F43CU, 0xE387EF89U, 0x45F0E43DU, 0x8057DAB3U, 0x0BA3747DU,
    0xC4B68260U, 0xB3285090U, 0x288D1CFFU, 0x8149C5ECU
};

// 元の FixArea（クエスト・合体で要る妖怪を、そのマップの決まった欄に出す）
struct FixArea { const char *map; uint32_t id; int idx[6]; };
const FixArea kFixAreas[] = {
    {"t104d07", 0xD8CADD7Au, {0, 1, -1}},
    {"t104d07", 0x8A1714AEu, {4, 7, 24, -1}},
    {"t104d01", 0x5E5EAFD4u, {0, -1}},
    {"t109g00", 0x9DACFD94u, {58, 59, 60, 61, -1}},
    {"t104d05", 0x8A1714AEu, {8, 9, 10, 11, -1}},
    {"t401d01", 0x948C1A34u, {2, 3, 5, 15, -1}},
    {"t102d03", 0x0059A7DAu, {63, 65, 66, 79, -1}},
    {"t101d05", 0x7E5D11C5u, {37, 38, 39, 46, -1}},
    {"t404d05", 0xE406F078u, {0, 1, -1}},
    {"t404d01", 0xD5BC1812u, {3, 4, -1}},
    {"t104i45", 0xBDEB866Bu, {4, 19, 20, 26, -1}},
    {"t108d03", 0xAC347709u, {34, 37, 38, 41, 47, -1}},
    {"t102g00", 0x4075040Eu, {40, 41, 42, 43, -1}},
};
// 元の FixShop（クエストで要るアイテムを、決まった店の決まった欄で 220 で売る）
struct FixShop { const char *shop; int pos; uint32_t item; };
const FixShop kFixShops[] = {
    {"shop_shpM004", 0, kFixShopMaddiman}, {"shop_shpN120", 4, kFixShopMaddiman},
    {"shop_shpN018", 1, kFixShopYoNet}, {"shop_shpN125", 8, kFixShopYoNet}, {"shop_shpN131", 1, kFixShopYoNet},
};

const char *kCharaDir = "data/res/character/";

int RoundEven(double v) { return int(std::nearbyint(v)); }

bool InIds(const ykw::IdName *t, size_t n, uint32_t id) {
    for (size_t i = 0; i < n; i++) if (t[i].id == id) return true;
    return false;
}

// BEGIN〜END の中の、名前が child で値が min 個以上の項目
std::vector<size_t> RowsNamed(const CfgDoc &d, const char *begin, const char *child, size_t min) {
    std::vector<size_t> out;
    for (size_t i : d.Children(begin, child)) if (d.ents[i].vals.size() >= min) out.push_back(i);
    return out;
}
// 名前が name の項目すべて（入れ子の表用）
std::vector<size_t> AllNamed(const CfgDoc &d, const char *name) {
    std::vector<size_t> out;
    const uint32_t crc = NameCrc(name);
    for (size_t i = 0; i < d.ents.size(); i++) if (d.ents[i].crc == crc) out.push_back(i);
    return out;
}
bool AtLeast(const CfgDoc &d, const std::vector<size_t> &rows, size_t want) {
    for (size_t i : rows) if (d.ents[i].vals.size() < want) return false;
    return true;
}
} // namespace

const std::vector<std::string> &Yw3Randomizer::KeepNames() {
    static const std::vector<std::string> k = {"data/res/character/", "data/res/item/", "data/res/shop/", "data/res/battle/",
                                               "data/res/capsule/", "data/res/text/", "data/res/text/hackslash/", "data/res/skill/",
                                               "data/res/hackslash/", "data/res/map/*"};
    return k;
}
const std::vector<std::string> &Yw3Randomizer::UpdateKeepNames() {
    static const std::vector<std::string> k = {"*"};
    return k;
}

bool Yw3Randomizer::Open(Doc &d, const std::string &dir, const std::string &prefix, const char *what, std::string &error, const char *exclude) {
    const std::string name = Yw1Randomizer::Latest(*_files, dir, prefix, exclude);
    if (name.empty()) { error = std::string(what) + "のファイルが fa にありません（" + dir + prefix + "…）"; return false; }
    d.path = dir + name;
    Bytes *b = _files->Need(d.path, what, error);
    if (!b) return false;
    if (!d.doc.Parse(*b, error)) { error = std::string(what) + ": " + error + "\n" + d.path; return false; }
    return true;
}

bool Yw3Randomizer::Store(Doc &d, std::string &error) {
    Bytes *b = _files->Get(d.path);
    if (!b) { error = "書き戻せません: " + d.path; return false; }
    *b = d.doc.Save();
    _files->MarkChanged(d.path);
    return true;
}

Yokai *Yw3Randomizer::FindYokai(uint32_t paramId) {
    for (Yokai &y : _yokais) if (y.paramId == paramId) return &y;
    return nullptr;
}

bool Yw3Randomizer::IsStaticId(uint32_t id) const { return InIds(_t.statics, _t.staticsCount, id); }

// 仲間にできる妖怪（元の Randomizer の「Playable yokai」の条件）
bool Yw3Randomizer::IsPlayable(const Yokai &y) const {
    const size_t i = size_t(&y - _yokais.data());
    if (i >= _show.size() || !_show[i]) return false;
    if (y.scoutableId != 0) return true;
    return y.tribe != kTribeBoss && y.tribe != kTribeUntribe;
}

int Yw3Randomizer::ScaleLevel(int level, int pct) const {
    if (pct <= 0 || level <= 0) return level;
    const int v = level + RoundEven(double(level) * pct / 100.0);
    return v > 99 ? 99 : v;
}

// ---------------------------------------------------------------------------
// 読み込み・書き戻し
// ---------------------------------------------------------------------------
bool Yw3Randomizer::Load(std::string &error) {
    if (!Open(_param, kCharaDir, "chara_param", "chara_param", error)) return false;
    if (!Open(_base, kCharaDir, "chara_base", "chara_base", error)) return false;
    if (!Open(_battle, kCharaDir, "battle_chara_param", "battle_chara_param", error)) return false;
    if (!Open(_hack, kCharaDir, "hackslash_chara_param", "バスターズT の妖怪の表", error)) return false;
    if (!_param.doc.CheckChildren("CHARA_PARAM_INFO_LIST_BEG", "CHARA_PARAM_INFO", pCount, error) ||
        !_param.doc.CheckChildren("CHARA_EVOLVE_INFO_LIST_BEG", "CHARA_EVOLVE_INFO", kEvolveCount, error) ||
        !_base.doc.CheckChildren("CHARA_BASE_YOKAI_INFO_BEGIN", "CHARA_BASE_YOKAI_INFO", bCount, error) ||
        !_battle.doc.CheckChildren("BATTLE_CHARA_PARAM_INFO_LIST_BEG", "BATTLE_CHARA_PARAM_INFO", bpCount, error) ||
        !_hack.doc.CheckChildren("HACKSLASH_CHARA_PARAM_INFO_LIST_BEG", "HACKSLASH_CHARA_PARAM_INFO", hCount, error)) {
        error = "妖怪の表の形が想定と違います（日本版の違い）\n" + error;
        return false;
    }
    if (_opt.unlockUnscoutable) Unlock();

    std::map<uint32_t, size_t> baseById, battleById, hackById;
    for (size_t i : _base.doc.Children("CHARA_BASE_YOKAI_INFO_BEGIN", "CHARA_BASE_YOKAI_INFO")) baseById.emplace(_base.doc.ents[i].vals[bBase], i);
    for (size_t i : _battle.doc.Children("BATTLE_CHARA_PARAM_INFO_LIST_BEG", "BATTLE_CHARA_PARAM_INFO")) battleById.emplace(_battle.doc.ents[i].vals[bpParam], i);
    for (size_t i : _hack.doc.Children("HACKSLASH_CHARA_PARAM_INFO_LIST_BEG", "HACKSLASH_CHARA_PARAM_INFO")) hackById.emplace(_hack.doc.ents[i].vals[hParam], i);
    const std::vector<size_t> evolves = _param.doc.Children("CHARA_EVOLVE_INFO_LIST_BEG", "CHARA_EVOLVE_INFO");

    _yokais.clear(); _extra.clear(); _paramAt.clear(); _baseAt.clear(); _show.clear(); _evolutions.clear();
    for (size_t pi : _param.doc.Children("CHARA_PARAM_INFO_LIST_BEG", "CHARA_PARAM_INFO")) {
        const CfgDoc::Ent &p = _param.doc.ents[pi];
        auto bit = baseById.find(p.vals[pBase]);
        if (bit == baseById.end()) continue;   // 妖怪でない（人など）
        const CfgDoc::Ent &b = _base.doc.ents[bit->second];
        Yokai y;
        Extra x;
        y.paramId = p.vals[pParam];
        y.baseId = p.vals[pBase];
        y.nameId = b.vals[bName];
        y.tribe = b.I(bTribe);
        for (int s = 0; s < 5; s++) { y.minStat[s] = p.I(kMinAt[s]); y.maxStat[s] = p.I(kMaxAt[s]); }
        y.attack = p.vals[pAttack];
        y.technique = p.vals[pTechnique];
        y.inspirit = p.vals[pInspirit];
        y.soultimate = p.vals[pSoultimate];
        y.skill = p.vals[pSkill];
        y.scoutableId = p.vals[pScout];
        y.expCurve = p.I(pCurve);
        y.evolveOffset = p.I(pEvolve);
        y.medaliumOffset = p.I(pMedal);
        y.rank = b.I(bRank);
        y.isRare = b.I(bRare) != 0;
        x.legend = b.I(bLegend) ? 1 : b.I(bMystery) ? 2 : b.I(bPionner) ? 3 : 0;
        x.special = b.I(bCommandant) || b.I(bDeva) || b.I(bTreasure);
        y.isLegendary = x.legend != 0;
        y.isBoss = y.tribe == kTribeBoss || y.tribe == kTribeUntribe;
        y.isScoutable = y.scoutableId != 0 && p.I(pShow) != 0;
        y.isStatic = IsStaticId(y.paramId);
        x.strongest = p.I(pStrongest);
        x.weakness = p.I(pWeakness);
        auto bp = battleById.find(y.paramId);
        if (bp != battleById.end()) {
            const CfgDoc::Ent &e = _battle.doc.ents[bp->second];
            x.battleAt = long(bp->second);
            y.money = e.I(bpMoney);
            y.exp = e.I(bpExp);
            y.drop[0] = e.vals[bpDrop1]; y.dropRate[0] = e.I(bpRate1);
            y.drop[1] = e.vals[bpDrop2]; y.dropRate[1] = e.I(bpRate2);
        }
        auto hk = hackById.find(y.paramId);
        if (hk != hackById.end()) {
            const CfgDoc::Ent &e = _hack.doc.ents[hk->second];
            x.btAt = long(hk->second);
            x.bt[0] = e.vals[hA]; x.bt[1] = e.vals[hX]; x.bt[2] = e.vals[hY];
            x.bt[3] = e.vals[hSoultimate]; x.bt[4] = e.vals[hSkill];
        }
        _yokais.push_back(y);
        _extra.push_back(x);
        _paramAt.push_back(pi);
        _baseAt.push_back(bit->second);
        _show.push_back(p.I(pShow) != 0);
        if (y.evolveOffset >= 0 && size_t(y.evolveOffset) < evolves.size()) {
            const CfgDoc::Ent &e = _param.doc.ents[evolves[y.evolveOffset]];
            _evolutions.push_back({y.paramId, e.vals[0], e.I(1)});
        }
    }
    if (_yokais.empty()) { error = "妖怪の表に妖怪がいません"; return false; }
    CollectBt();

    // 合体
    if (!Open(_combine, "data/res/shop/", "combine_config", "合体の表", error)) return false;
    if (!_combine.doc.CheckChildren("COMBINE_INFO_LIST_BEG", "COMBINE_INFO", kCombineCount, error)) { error = "合体の表の形が想定と違います\n" + error; return false; }
    _fusions.clear();
    for (size_t i : _combine.doc.Children("COMBINE_INFO_LIST_BEG", "COMBINE_INFO")) {
        const CfgDoc::Ent &c = _combine.doc.ents[i];
        Fusion f;
        f.baseIsItem = c.I(0) != 0; f.base = c.vals[1];
        f.materialIsItem = c.I(2) != 0; f.material = c.vals[3];
        f.evolveToIsItem = c.I(4) != 0; f.evolveTo = c.vals[5];
        f.fusionId = c.vals[6];
        f.fusionIsItem = c.I(7) != 0;
        _fusions.push_back(f);
    }

    // アイテム（元の GetItems("all"): 消費・バスターズT・魂・装備）
    if (!Open(_item, "data/res/item/", "item_config", "アイテムの表", error)) return false;
    _items.clear(); _buyable.clear(); _buyPrice.clear();
    const std::pair<const char *, const char *> blocks[] = {{"ITEM_CONSUME_LIST_BEG", "ITEM_CONSUME"},
                                                            {"ITEM_HACKSLASH_BATTLE_LIST_BEG", "ITEM_HACKSLASH_BATTLE"},
                                                            {"ITEM_SOUL_LIST_BEG", "ITEM_SOUL"},
                                                            {"ITEM_EQUIPMENT_LIST_BEG", "ITEM_EQUIPMENT"}};
    for (const auto &blk : blocks) {
        for (size_t i : RowsNamed(_item.doc, blk.first, blk.second, kItemMin)) {
            const CfgDoc::Ent &it = _item.doc.ents[i];
            _items.push_back(it.vals[0]);
            if (it.I(11) > 0) { _buyable.push_back(it.vals[0]); _buyPrice.push_back(it.I(11)); }
        }
    }
    if (_items.empty()) { error = "アイテムの表にアイテムがありません（形が想定と違います）\n" + _item.path; return false; }
    return true;
}

// 元の UnlockUnscoutableYokai の 1 つ目: ボス以外の仲間にできない妖怪を図鑑に出し、仲間にできるようにする。
// その後、仲間にできる妖怪すべての「仲間になる種類」を 4・戦い方を 2 にする（元のまま）
void Yw3Randomizer::Unlock() {
    std::set<uint32_t> want(std::begin(kUnlockParams), std::end(kUnlockParams));
    _unlocked = 0;
    for (size_t i : _param.doc.Children("CHARA_PARAM_INFO_LIST_BEG", "CHARA_PARAM_INFO")) {
        CfgDoc::Ent &p = _param.doc.ents[i];
        if (!want.count(p.vals[pParam])) continue;
        p.SetI(pShow, 1);
        p.SetI(pScout, 4);
        p.SetI(pBattleType, 2);
        if (p.I(pMedal) == 0) p.SetI(pMedal, 699);
        _unlocked++;
    }
    for (size_t i : _param.doc.Children("CHARA_PARAM_INFO_LIST_BEG", "CHARA_PARAM_INFO")) {
        CfgDoc::Ent &p = _param.doc.ents[i];
        if (p.vals[pScout] == 0) continue;
        p.SetI(pScout, 4);
        p.SetI(pBattleType, 2);
    }
    _notes.push_back("仲間にできない妖怪を解禁: " + std::to_string(_unlocked) + " 体");
}

void Yw3Randomizer::ApplyYokai(size_t i) {
    Yokai &y = _yokais[i];
    const Extra &x = _extra[i];
    CfgDoc::Ent &p = _param.doc.ents[_paramAt[i]];
    CfgDoc::Ent &b = _base.doc.ents[_baseAt[i]];
    b.SetI(bTribe, y.tribe);
    for (int s = 0; s < 5; s++) { p.SetI(kMinAt[s], y.minStat[s]); p.SetI(kMaxAt[s], y.maxStat[s]); }
    p.vals[pAttack] = y.attack;
    p.vals[pTechnique] = y.technique;
    p.vals[pInspirit] = y.inspirit;
    p.vals[pSoultimate] = y.soultimate;
    p.vals[pSkill] = y.skill;
    p.vals[pScout] = y.scoutableId;
    p.SetI(pCurve, y.expCurve);
    p.SetI(pEvolve, y.evolveOffset);
    p.SetI(pStrongest, x.strongest);
    p.SetI(pWeakness, x.weakness);
    b.SetI(bRank, y.rank);
    b.SetI(bRare, y.isRare ? 1 : 0);
    b.SetI(bLegend, x.legend == 1 ? 1 : 0);
    b.SetI(bMystery, x.legend == 2 ? 1 : 0);
    b.SetI(bPionner, x.legend == 3 ? 1 : 0);
    if (x.battleAt >= 0) {
        CfgDoc::Ent &e = _battle.doc.ents[size_t(x.battleAt)];
        e.SetI(bpMoney, y.money);
        e.SetI(bpExp, y.exp);
        e.vals[bpDrop1] = y.drop[0];
        e.vals[bpDrop2] = y.drop[1];
    }
    if (x.btAt >= 0) {
        CfgDoc::Ent &e = _hack.doc.ents[size_t(x.btAt)];
        e.vals[hA] = x.bt[0]; e.vals[hX] = x.bt[1]; e.vals[hY] = x.bt[2];
        e.vals[hSoultimate] = x.bt[3]; e.vals[hSkill] = x.bt[4];
    }
}

void Yw3Randomizer::CollectBt() {
    _btIds.clear();
    for (const Extra &x : _extra) if (x.btAt >= 0) _btIds.insert(_btIds.end(), std::begin(x.bt), std::end(x.bt));
    std::sort(_btIds.begin(), _btIds.end());
    _btIds.erase(std::unique(_btIds.begin(), _btIds.end()), _btIds.end());
}

bool Yw3Randomizer::Save(std::string &error) {
    // 進化の表を作り直す（chara_param の並び順。進化しない妖怪は -1）
    std::map<uint32_t, const Evolution *> evoOf;
    for (const Evolution &e : _evolutions) if (e.base && e.evolveTo) evoOf[e.base] = &e;
    std::vector<CfgDoc::Ent> evolves;
    for (Yokai &y : _yokais) {
        auto it = evoOf.find(y.paramId);
        if (it == evoOf.end()) { y.evolveOffset = -1; continue; }
        y.evolveOffset = int(evolves.size());
        CfgDoc::Ent e;
        e.types = {1, 1};
        e.vals = {it->second->evolveTo, uint32_t(it->second->level)};
        evolves.push_back(e);
    }
    for (size_t i = 0; i < _yokais.size(); i++) ApplyYokai(i);
    CollectBt();
    if (!_param.doc.ReplaceChildren("CHARA_EVOLVE_INFO_LIST_BEG", "CHARA_EVOLVE_INFO", evolves)) { error = "進化の表を作れません"; return false; }
    const std::vector<size_t> rows = _combine.doc.Children("COMBINE_INFO_LIST_BEG", "COMBINE_INFO");
    for (size_t k = 0; k < rows.size() && k < _fusions.size(); k++) {
        CfgDoc::Ent &c = _combine.doc.ents[rows[k]];
        c.vals[1] = _fusions[k].base;
        c.vals[3] = _fusions[k].material;
        c.vals[5] = _fusions[k].evolveTo;
    }
    return Store(_param, error) && Store(_base, error) && Store(_battle, error) && Store(_hack, error) && Store(_combine, error);
}

// ---------------------------------------------------------------------------
// 妖怪
// ---------------------------------------------------------------------------
void Yw3Randomizer::YokaiInheritance(const Yokai &o, Yokai &n) {
    const Extra &ox = Ex(o);
    Extra &nx = Ex(n);
    if (_opt.tribe == Mode::Follow) n.tribe = o.tribe;
    if (_opt.rank == Mode::Follow) n.rank = _rng.Next(o.rank, 6);
    if (_opt.rarity == Mode::Follow) n.isRare = o.isRare;
    if (_opt.attribute == Mode::Follow) { nx.strongest = ox.strongest; nx.weakness = ox.weakness; }
    if (_opt.baseStat == StatMode::Random) {   // ランク準拠は受け継がない（真打と同じ）
        for (int s = 0; s < 5; s++) {
            if (s == 0) {
                n.minStat[s] = o.minStat[s] + _rng.Next(10, 21) + n.rank;
                n.maxStat[s] = o.maxStat[s] + _rng.Next(10, 21) + n.rank * 5;
            } else {
                n.minStat[s] = o.minStat[s] + _rng.Next(5, 11) + n.rank;
                n.maxStat[s] = o.maxStat[s] + _rng.Next(5, 11) + n.rank * 5;
            }
        }
    }
    if (_opt.attack == Mode::Follow) n.attack = o.attack;
    if (_opt.technique == Mode::Follow) n.technique = o.technique;
    if (_opt.inspirit == Mode::Follow) n.inspirit = o.inspirit;
    if (_opt.soultimate == Mode::Follow) n.soultimate = o.soultimate;
    if (ox.btAt >= 0 && nx.btAt >= 0) {
        const Mode m[5] = {_opt.btA, _opt.btX, _opt.btY, _opt.btSoultimate, _opt.btSkill};
        for (int k = 0; k < 5; k++) if (m[k] == Mode::Follow) nx.bt[k] = ox.bt[k];
    }
}

// 元の表（ランダム化の前）で、仲間にできる妖怪のランクごとの平均を出す（最小 HP・最大 HP・ほかの 4 つの最小の合計・最大の合計）。
// 上のランクほど必ず大きくなるようにそろえ、揺れはとなりのランクとの差の半分より小さくする（初代と同じ決め方）
void Yw3Randomizer::RankTable() {
    long sum[4][6] = {}, n[6] = {};
    for (const Yokai &y : _yokais) {
        if (!IsPlayable(y) || y.rank < 0 || y.rank > 5) continue;
        sum[0][y.rank] += y.minStat[0];
        sum[1][y.rank] += y.maxStat[0];
        sum[2][y.rank] += y.minStat[1] + y.minStat[2] + y.minStat[3] + y.minStat[4];
        sum[3][y.rank] += y.maxStat[1] + y.maxStat[2] + y.maxStat[3] + y.maxStat[4];
        n[y.rank]++;
    }
    const int fill0[4] = {20, 200, 20, 200}, step[4] = {1, 1, 4, 4};
    for (int k = 0; k < 4; k++) {
        for (int r = 0; r < 6; r++) _rank[k][r] = n[r] ? int(sum[k][r] / n[r]) : 0;
        for (int r = 0; r < 6; r++) {
            if (r == 0) { if (!_rank[k][0]) _rank[k][0] = fill0[k]; continue; }
            if (_rank[k][r] < _rank[k][r - 1] + step[k]) _rank[k][r] = _rank[k][r - 1] + step[k];
        }
        for (int r = 0; r < 6; r++) {
            const int g = std::min(r > 0 ? _rank[k][r] - _rank[k][r - 1] : 99, r < 5 ? _rank[k][r + 1] - _rank[k][r] : 99);
            _jitter[k][r] = (g - 1) / 2;
        }
    }
}

void Yw3Randomizer::RankStats(Yokai &y) {
    const int r = y.rank < 0 ? 0 : y.rank > 5 ? 5 : y.rank;
    const Extra &x = Ex(y);
    auto pick = [&](int k) { return _rank[k][r] + _rng.Next(-_jitter[k][r], _jitter[k][r] + 1); };
    y.minStat[0] = pick(0);
    y.maxStat[0] = std::max(pick(1), y.minStat[0] + 1);
    const int totalMin = pick(2), totalMax = pick(3);
    int w[4], sum = 0;
    for (int k = 0; k < 4; k++) { w[k] = _rng.Next(80, 121); sum += w[k]; }
    int leftMin = totalMin, leftMax = totalMax;
    for (int k = 0; k < 4; k++) {
        int mn = k < 3 ? totalMin * w[k] / sum : leftMin;   // 最後は残り（合計をぴったりに）
        int mx = k < 3 ? totalMax * w[k] / sum : leftMax;
        if (mn < 1) mn = 1;
        leftMin -= mn;
        leftMax -= mx;
        // レアなどの上乗せは元の YW3 と同じ（最小値に）
        if ((y.isRare || x.special) && x.legend == 0) mn += int(0.07 * mn);
        if (x.legend != 0) mn += int(0.1 * mn);
        if (mx <= mn) mx = mn + 1;
        y.minStat[k + 1] = mn;
        y.maxStat[k + 1] = mx;
    }
}

// バスターズT の技（元のまま: A・X・Y は互いに違うもの）
void Yw3Randomizer::RandomBt(Extra &e) {
    const ykw::IdName *a = _t.btAttacks;
    const int an = int(_t.btAttacksCount);
    const Mode m[3] = {_opt.btA, _opt.btX, _opt.btY};
    for (int k = 0; k < 3 && an >= 3; k++) {
        if (m[k] == Mode::Unchanged) continue;
        uint32_t v;
        do v = a[_rng.Next(an)].id; while (v == 0 || v == e.bt[(k + 1) % 3] || v == e.bt[(k + 2) % 3]);
        e.bt[k] = v;
    }
    if (_opt.btSoultimate != Mode::Unchanged && _t.btSoultimatesCount) e.bt[3] = _t.btSoultimates[_rng.Next(int(_t.btSoultimatesCount))].id;
    if (_opt.btSkill != Mode::Unchanged && _t.btSkillsCount) e.bt[4] = _t.btSkills[_rng.Next(int(_t.btSkillsCount))].id;
}

void Yw3Randomizer::RandomizeYokai() {
    const int tribes = int(_t.tribesCount);
    if (_opt.baseStat == StatMode::RankBased) RankTable();
    std::vector<uint32_t> skills;
    for (size_t i = 0; i < _t.skillsCount; i++) if (_t.skills[i].id != kBadSkill) skills.push_back(_t.skills[i].id);
    for (size_t i = 0; i < _yokais.size(); i++) {
        Yokai &y = _yokais[i];
        Extra &x = _extra[i];
        CfgDoc::Ent &p = _param.doc.ents[_paramAt[i]];
        if (_opt.drop && x.battleAt >= 0) {
            for (int d = 0; d < 2; d++) {
                const bool item = y.drop[d] == 0 || std::find(_items.begin(), _items.end(), y.drop[d]) != _items.end();   // 大事なものは変えない
                if (item) y.drop[d] = _items[_rng.Next(int(_items.size()))];
            }
        }
        const bool playable = IsPlayable(y);
        if (playable) {
            // 行動の割合が全部 0 の妖怪を直す（元のまま、いつも）
            if (p.F(pAttackPct) == 0 && p.F(pTechniquePct) == 0 && p.F(pInspiritPct) == 0 && p.F(pGuardPct) == 0 && _t.actionsCount) {
                const ykw::Action &a = _t.actions[_rng.Next(int(_t.actionsCount))];
                p.SetNum(pAttackPct, a.attack);   // 日本版は整数の欄（値も整数）
                p.SetNum(pTechniquePct, a.technique);
                p.SetNum(pInspiritPct, a.inspirit);
                p.SetNum(pGuardPct, a.guard);
            }
            if (_opt.tribe != Mode::Unchanged) {
                int t;
                do t = _rng.Next(1, tribes); while (std::strcmp(_t.tribes[t].name, "Boss") == 0);
                y.tribe = int(_t.tribes[t].id);
            }
            if (_opt.rank != Mode::Unchanged) y.rank = _rng.Next(0, 6);
            if (_opt.rarity != Mode::Unchanged) y.isRare = _rng.Probability({90, 10}) == 1;
            if (_opt.attribute != Mode::Unchanged) {
                x.strongest = _rng.Next(1, 7);
                x.weakness = _rng.Next(1, 7);
            }
            if (_opt.baseStat == StatMode::Shuffle) {
                const std::vector<int> a = _rng.Distinct(0, 5, 5), b = _rng.Distinct(0, 5, 5);
                int mn[5], mx[5];
                std::memcpy(mn, y.minStat, sizeof mn);
                std::memcpy(mx, y.maxStat, sizeof mx);
                for (int s = 0; s < 5; s++) { y.minStat[s] = mn[a[s]]; y.maxStat[s] = mx[b[s]]; }
            } else if (_opt.baseStat == StatMode::RankBased) {
                RankStats(y);
            } else if (_opt.baseStat == StatMode::Random) {
                int mn[5], mx[5];
                const int bonusRank = y.rank * 10;
                for (int s = 0; s < 5; s++) {
                    int a = s == 0 ? _rng.Next(23, 38) : _rng.Next(1, 24);
                    int b = s == 0 ? _rng.Next(233, 280) : _rng.Next(43, 155);
                    if (y.isRare || x.special) a += int(0.07 * a);
                    if (x.legend != 0) a += int(0.1 * a);
                    a += int(bonusRank * 0.01 * a);
                    b += int(bonusRank * 0.01 * a);
                    mn[s] = a;
                    mx[s] = b;
                }
                const std::vector<int> oa = _rng.Distinct(1, 5, 4), ob = _rng.Distinct(1, 5, 4);
                y.minStat[0] = mn[0];
                y.maxStat[0] = mx[0];
                for (int s = 0; s < 4; s++) { y.minStat[s + 1] = mn[oa[s]]; y.maxStat[s + 1] = mx[ob[s]]; }
            }
            if (_opt.expCurve) y.expCurve = _rng.Next(0, 7);
        } else if (_opt.bossStatPct > 0) {
            for (int s = 0; s < 5; s++) {
                y.minStat[s] += RoundEven(double(_opt.bossStatPct) * y.minStat[s] / 100.0);
                y.maxStat[s] += RoundEven(double(_opt.bossStatPct) * y.maxStat[s] / 100.0);
            }
        }
        if (playable || y.isStatic) {
            if (_opt.attack != Mode::Unchanged) y.attack = _t.attacks[_rng.Next(int(_t.attacksCount))].id;
            if (_opt.technique != Mode::Unchanged) y.technique = _t.techniques[_rng.Next(int(_t.techniquesCount))].id;
            if (_opt.inspirit != Mode::Unchanged) y.inspirit = _t.inspirits[_rng.Next(int(_t.inspiritsCount))].id;
            if (_opt.soultimate != Mode::Unchanged) y.soultimate = _t.soultimates[_rng.Next(int(_t.soultimatesCount))].id;
            if (_opt.skill && !skills.empty()) y.skill = skills[_rng.Next(int(skills.size()))];
            if (x.btAt >= 0) RandomBt(x);
            if (x.battleAt >= 0) {
                if (y.money == 0) y.money = 5 + (y.rank + 1) * 6;
                if (_opt.scaleMoney && y.money > 35) y.money = 5 + (y.rank + 1) * 6;
                if (y.exp == 0) y.exp = 26 + (y.rank + 1) * 4;
                if (_opt.scaleExp && y.exp > 46) y.exp = 26 + (y.rank + 1) * 4;
            }
        }
    }

    // 元の FixYokai（ストーリー・クエストで要る妖怪のランクを下げる）
    for (Yokai &y : _yokais) {
        const int before = y.rank;
        if (y.baseId == 0x9BCCD58Au) y.rank = 0;
        else if (y.baseId == 0x267EF43Bu && y.rank > 3) y.rank = 3;
        else if (y.baseId == 0xFBA70DA1u && y.rank > 2) y.rank = 2;
        if (y.rank != before && IsPlayable(y) && _opt.baseStat == StatMode::RankBased) RankStats(y);
    }

    // 進化
    if (_opt.evolution) {
        std::vector<uint32_t> pool;
        for (const Yokai &y : _yokais)
            if (y.isScoutable && y.evolveOffset == -1 && !y.isLegendary) pool.push_back(y.paramId);
        for (Evolution &e : _evolutions) {
            if (pool.empty()) break;
            const int k = _rng.Next(0, int(pool.size()));
            e.evolveTo = pool[k];
            pool.erase(pool.begin() + k);
        }
        if (_opt.newEvolution && !pool.empty()) {
            const int minN = 20 * int(pool.size()) / 100, maxN = 30 * int(pool.size()) / 100;
            const int add = _rng.Next(minN, maxN) / 2;
            for (int i = 0; i < add && pool.size() >= 2; i++) {
                const int a = _rng.Next(0, int(pool.size()));
                const int b = _rng.NextExcept(0, int(pool.size()), a);
                Evolution e{pool[a], pool[b], _rng.Next(1, 99)};
                _evolutions.push_back(e);
                const uint32_t ia = pool[a], ib = pool[b];
                pool.erase(std::remove(pool.begin(), pool.end(), ia), pool.end());
                pool.erase(std::remove(pool.begin(), pool.end(), ib), pool.end());
            }
        }
    }

    // 合体
    if (_opt.fusion) {
        std::vector<uint32_t> pool;
        for (const Yokai &y : _yokais) {
            if (!y.isScoutable || y.evolveOffset != -1 || y.isLegendary) continue;
            bool used = false;
            for (const Evolution &e : _evolutions) used |= e.evolveTo == y.paramId;
            for (const Fusion &f : _fusions) used |= f.base == y.paramId || f.material == y.paramId;
            if (!used) pool.push_back(y.paramId);
        }
        for (Fusion &f : _fusions) {
            if (f.evolveToIsItem || pool.empty()) continue;
            const int k = _rng.Next(int(pool.size()));
            f.evolveTo = pool[k];
            pool.erase(pool.begin() + k);
        }
    }
    for (const Fusion &f : _fusions) {
        if (f.evolveToIsItem) continue;
        Yokai *child = FindYokai(f.evolveTo), *parent = nullptr;
        if (!f.baseIsItem && f.materialIsItem) parent = FindYokai(f.base);
        else if (f.baseIsItem && !f.materialIsItem) parent = FindYokai(f.material);
        else if (!f.baseIsItem && !f.materialIsItem) parent = FindYokai(_rng.Next(0, 100) < 50 ? f.base : f.material);
        if (parent && child) YokaiInheritance(*parent, *child);
    }
    for (const Evolution &e : _evolutions) {
        Yokai *o = FindYokai(e.base), *n = FindYokai(e.evolveTo);
        if (o && n) YokaiInheritance(*o, *n);
    }
    if (_opt.baseStat == StatMode::RankBased) {
        for (const Evolution &e : _evolutions) if (Yokai *n = FindYokai(e.evolveTo)) if (IsPlayable(*n)) RankStats(*n);
        for (const Fusion &f : _fusions) if (!f.evolveToIsItem) if (Yokai *n = FindYokai(f.evolveTo)) if (IsPlayable(*n)) RankStats(*n);
    }
}

// ---------------------------------------------------------------------------
// レジェンド・固定妖怪・ガシャ・魂（表のファイル）
// ---------------------------------------------------------------------------
bool Yw3Randomizer::RandomizeLegendary(std::string &error) {
    Doc legend;
    if (!Open(legend, kCharaDir, "dictionary_config", "レジェンドの表", error)) return false;
    if (!legend.doc.CheckChildren("LEGEND_DATA_CONFIG_LIST_BEG", "LEGEND_DATA_CONFIG", kLegendCount, error)) { error = "レジェンドの表の形が想定と違います\n" + error; return false; }
    std::vector<uint32_t> pool;
    for (const Yokai &y : _yokais) if (y.isScoutable && y.evolveOffset == -1) pool.push_back(y.paramId);
    // 元の YW3 は、元のレジェンドの「仲間になる種類」を戻さない（元から 0 でないので、印を外せば仲間にできる）
    for (Yokai &y : _yokais) { y.isLegendary = false; Ex(y).legend = 0; }
    for (size_t row : legend.doc.Children("LEGEND_DATA_CONFIG_LIST_BEG", "LEGEND_DATA_CONFIG")) {
        if (pool.empty()) break;
        CfgDoc::Ent &e = legend.doc.ents[row];
        const int k = _rng.Next(int(pool.size()));
        const uint32_t id = pool[k];
        pool.erase(pool.begin() + k);
        int kind = 1;
        if (Yokai *y = FindYokai(id)) {
            kind = 1 + _rng.Probability({70, 20, 10});   // レジェンド / レジェンドミステリー / パイオニア（元のまま）
            y->isLegendary = true;
            y->isRare = false;
            Ex(*y).legend = kind;
            if (_opt.lockLegendary) { y->scoutableId = 0; y->isScoutable = false; }
        }
        e.vals[1] = id;
        if (_opt.legendRequirement && pool.size() >= 8) {
            std::vector<int> pick = _rng.Distinct(0, int(pool.size()), 8);
            std::vector<uint32_t> seals;
            for (int q : pick) seals.push_back(pool[q]);
            for (int r = 0; r < 8; r++) { e.vals[2 + r * 2] = seals[r]; e.SetI(3 + r * 2, 1); }
            for (uint32_t s : seals) pool.erase(std::remove(pool.begin(), pool.end(), s), pool.end());
        }
        LegendNote note{id, {}, kind};
        for (int r = 0; r < 8; r++) note.seal[r] = e.vals[2 + r * 2];
        _legendNotes.push_back(note);
    }
    return Store(legend, error);
}

uint32_t Yw3Randomizer::PickByRank(const std::vector<const Yokai *> &pool) {
    const int g = _rng.Probability({25, 25, 20, 15, 9, 5, 1});
    std::vector<const Yokai *> f;
    for (const Yokai *y : pool) if (g < 6 ? y->rank == g : y->isRare) f.push_back(y);
    const std::vector<const Yokai *> &from = f.empty() ? pool : f;
    return from[_rng.Next(int(from.size()))]->paramId;
}

bool Yw3Randomizer::RandomizeStatic(std::string &error) {
    Doc enc;
    if (!Open(enc, "data/res/battle/", "common_enc", "固定妖怪の表", error)) return false;
    const std::vector<size_t> rows = enc.doc.Children("ENCOUNT_CHARA_BEGIN", "ENCOUNT_CHARA");
    if (!AtLeast(enc.doc, rows, 2)) { error = "固定妖怪の表の形が想定と違います\n" + enc.path; return false; }
    std::vector<uint32_t> scout, stat;
    for (const Yokai &y : _yokais) {
        if (y.isScoutable) scout.push_back(y.paramId);
        if (y.isStatic) stat.push_back(y.paramId);
    }
    for (size_t r : rows) {
        CfgDoc::Ent &e = enc.doc.ents[r];
        const uint32_t id = e.vals[0];
        if (std::find(scout.begin(), scout.end(), id) != scout.end()) e.vals[0] = scout[_rng.Next(int(scout.size()))];
        else if (std::find(stat.begin(), stat.end(), id) != stat.end()) e.vals[0] = stat[_rng.Next(int(stat.size()))];
        e.SetI(1, ScaleLevel(e.I(1), _opt.staticLevelPct));
    }
    return Store(enc, error);
}

bool Yw3Randomizer::RandomizeCrank(std::string &error) {
    Doc cap;
    if (!Open(cap, "data/res/capsule/", "capsule_prize_config", "ガシャの表", error)) return false;
    if (!cap.doc.CheckChildren("CPSL_PRIZE_INFO_LIST_BEG", "CPSL_PRIZE_INFO", kCapsuleCount, error)) { error = "ガシャの表の形が想定と違います\n" + error; return false; }
    std::vector<const Yokai *> scout;
    for (const Yokai &y : _yokais) if (y.isScoutable) scout.push_back(&y);
    for (size_t r : cap.doc.Children("CPSL_PRIZE_INFO_LIST_BEG", "CPSL_PRIZE_INFO")) {
        CfgDoc::Ent &e = cap.doc.ents[r];
        const uint32_t id = e.vals[2];
        if (std::find(_items.begin(), _items.end(), id) != _items.end()) e.vals[2] = _items[_rng.Next(int(_items.size()))];
        else if (!scout.empty() && std::find_if(scout.begin(), scout.end(), [&](const Yokai *y) { return y->paramId == id; }) != scout.end())
            e.vals[2] = PickByRank(scout);
    }
    return Store(cap, error);
}

// 魂: どの妖怪からどの魂ができるか（item_config の ITEM_SOUL_SRC_CHARA の妖怪）を入れ替える（真打と同じく並べ替えだけ）
bool Yw3Randomizer::RandomizeSoul(std::string &error) {
    const std::vector<size_t> rows = RowsNamed(_item.doc, "ITEM_SOUL_SRC_CHARA_LIST_BEG", "ITEM_SOUL_SRC_CHARA", 1);
    if (rows.empty()) { error = "魂の表（ITEM_SOUL_SRC_CHARA）が見つかりません\n" + _item.path; return false; }
    std::vector<uint32_t> pool;
    for (size_t r : rows) pool.push_back(_item.doc.ents[r].vals[0]);
    for (size_t r : rows) {
        const int k = _rng.Next(int(pool.size()));
        _item.doc.ents[r].vals[0] = pool[k];
        pool.erase(pool.begin() + k);
    }
    _notes.push_back("魂: " + std::to_string(rows.size()) + " 個の元の妖怪を入れ替え");
    return Store(_item, error);
}

// 元の FixArea のうち、合体の表の分（17 番目の合体）
bool Yw3Randomizer::FixFusion() {
    if (_fusions.size() <= 16) { _notes.push_back("合体のクエストの修正をできませんでした（合体が少ない）"); return true; }
    Fusion &f = _fusions[16];
    f.base = 0xD59E7AE5u;
    f.material = 0x948C1A34u;
    f.evolveTo = 0xF0F52539u;
    return true;
}

// ---------------------------------------------------------------------------
// マップ（pck の中）・ショップ（書き出した fa の上で、その場で書き換える）
// ---------------------------------------------------------------------------
bool Yw3Randomizer::FindInPck(const std::string &pck, const std::string &prefix, const char *exclude, std::string &name, size_t &offset, size_t &size) {
    if (!_files->Has(pck)) return false;
    auto read = [&](size_t off, void *buf, size_t n) { return _files->ReadRange(pck, off, buf, n); };
    name.clear();
    XpckList(read, _files->SizeOf(pck), [&](const std::string &n, const XpckEntry &e) {
        if (n.compare(0, prefix.size(), prefix) != 0 || (exclude && n.find(exclude) != std::string::npos) || e.offset == SIZE_MAX) return true;
        if (name.empty() || n > name) { name = n; offset = e.offset; size = e.size; }
        return true;
    });
    return !name.empty();
}

bool Yw3Randomizer::RandomizeWild(bool randomize, std::string &error) {
    struct Area {
        std::string name, pck;
        size_t off = 0, size = 0;
        int scout = 0, stat = 0;
        std::vector<uint32_t> scoutIds, statIds;
    };
    std::vector<const Yokai *> scoutable;
    std::vector<uint32_t> stat;
    for (const Yokai &y : _yokais) {
        if (y.isScoutable) scoutable.push_back(&y);
        if (y.isStatic) stat.push_back(y.paramId);
    }
    std::set<uint32_t> scoutSet;
    for (const Yokai *y : scoutable) scoutSet.insert(y->paramId);
    auto isScout = [&](uint32_t id) { return scoutSet.count(id) > 0; };
    auto isStat = [&](uint32_t id) { return std::find(stat.begin(), stat.end(), id) != stat.end(); };
    auto readSub = [&](const Area &a, Bytes &d) {
        d.resize(a.size);
        return _files->ReadRange(a.pck, a.off, d.data(), d.size());
    };

    // 1 回目: マップごとに、仲間にできる妖怪・固定妖怪の数を数える
    std::vector<Area> areas;
    for (const std::string &m : _files->SubFolders("data/res/map/")) {
        Area a;
        a.name = m;
        a.pck = "data/res/map/" + m + "/" + m + ".pck";
        std::string sub;
        if (!FindInPck(a.pck, m + "_enc_", "_enc_pos", sub, a.off, a.size)) continue;
        if (randomize) {
            Bytes d;
            CfgDoc doc;
            std::string e;
            if (!readSub(a, d) || !doc.Parse(d, e)) continue;
            for (size_t r : doc.Children("ENCOUNT_CHARA_BEGIN", "ENCOUNT_CHARA")) {
                if (doc.ents[r].vals.empty()) continue;
                const uint32_t id = doc.ents[r].vals[0];
                if (isScout(id)) a.scout++;
                else if (isStat(id)) a.stat++;
            }
        }
        areas.push_back(std::move(a));
    }

    if (randomize && !scoutable.empty()) {
        // 元の RandomizeWild: ランク・レアの割合で選び、出てこない妖怪がいれば空いた所に入れる（全員どこかに出る）
        std::set<uint32_t> used;
        for (Area &a : areas) {
            for (int i = 0; i < a.scout; i++) {
                const uint32_t id = PickByRank(scoutable);
                used.insert(id);
                a.scoutIds.push_back(id);
            }
            for (int i = 0; i < a.stat && !stat.empty(); i++) a.statIds.push_back(stat[_rng.Next(int(stat.size()))]);
        }
        std::vector<size_t> withScout;
        for (size_t k = 0; k < areas.size(); k++) if (areas[k].scout > 0) withScout.push_back(k);
        std::map<size_t, std::set<int>> banned;
        for (const Yokai *y : scoutable) {
            if (used.count(y->paramId) || withScout.empty()) continue;
            size_t k;
            int tries = 0;
            do k = withScout[_rng.Next(int(withScout.size()))];
            while (banned[k].size() >= areas[k].scoutIds.size() && ++tries < 10000);
            if (banned[k].size() >= areas[k].scoutIds.size()) break;
            int idx;
            do idx = _rng.Next(int(areas[k].scoutIds.size())); while (banned[k].count(idx));
            banned[k].insert(idx);
            areas[k].scoutIds[idx] = y->paramId;
            used.insert(y->paramId);
        }
        size_t missing = 0;
        for (const Yokai *y : scoutable) missing += used.count(y->paramId) ? 0 : 1;
        if (missing) _notes.push_back("野生に出せなかった妖怪: " + std::to_string(missing) + " 体（欄が足りない）");
    }

    // 2 回目: 1 マップずつ読んで書き換え、すぐ書き込む
    int maps = 0;
    for (Area &a : areas) {
        Bytes d;
        if (!readSub(a, d)) continue;
        if (!randomize) {   // 差分で今回は変えない: 元の中身を書き戻す
            if (!_files->WriteRange(a.pck, a.off, d.data(), d.size(), error)) return false;
            continue;
        }
        CfgDoc doc;
        std::string e;
        if (!doc.Parse(d, e)) { _notes.push_back("読めないので変えませんでした: " + a.pck); continue; }
        const std::vector<size_t> rows = doc.Children("ENCOUNT_CHARA_BEGIN", "ENCOUNT_CHARA");
        if (!AtLeast(doc, rows, 2)) { _notes.push_back("形が違うので変えませんでした: " + a.pck); continue; }
        size_t si = 0, ti = 0;
        for (size_t r : rows) {
            CfgDoc::Ent &en = doc.ents[r];
            const uint32_t id = en.vals[0];
            if (isScout(id) && si < a.scoutIds.size()) en.vals[0] = a.scoutIds[si++];
            else if (isStat(id) && ti < a.statIds.size()) en.vals[0] = a.statIds[ti++];
            en.SetI(1, ScaleLevel(en.I(1), _opt.wildLevelPct));
        }
        // 元の FixArea（クエスト・合体で要る妖怪をそのマップに出す）
        for (const FixArea &f : kFixAreas) {
            if (a.name != f.map) continue;
            for (const int *ix = f.idx; *ix >= 0; ix++)
                if (size_t(*ix) < rows.size()) doc.ents[rows[size_t(*ix)]].vals[0] = f.id;
                else _notes.push_back("クエストの妖怪を置けませんでした: " + a.name);
        }
        const Bytes after = doc.Save();
        if (after.size() != d.size()) { _notes.push_back("大きさが変わるので変えませんでした: " + a.pck); continue; }
        if (!_files->WriteRange(a.pck, a.off, after.data(), after.size(), error)) return false;
        maps++;
    }
    if (randomize) _notes.push_back("野生妖怪: " + std::to_string(maps) + " マップ");
    return true;
}

bool Yw3Randomizer::RandomizeTreasure(bool randomize, std::string &error) {
    int maps = 0;
    for (const std::string &m : _files->SubFolders("data/res/map/")) {
        const std::string pck = "data/res/map/" + m + "/" + m + ".pck";
        std::string sub;
        size_t off = 0, size = 0;
        if (!FindInPck(pck, m + "_tbox", nullptr, sub, off, size)) continue;
        Bytes d(size);
        if (!_files->ReadRange(pck, off, d.data(), d.size())) continue;
        if (!randomize) { if (!_files->WriteRange(pck, off, d.data(), d.size(), error)) return false; continue; }
        CfgDoc doc;
        std::string e;
        if (!doc.Parse(d, e)) continue;
        const std::vector<size_t> rows = AllNamed(doc, "REWARD_INFO_DATA");   // REWARD_INFO_LIST の中の、各 REWARD_INFO_DATA_LIST の中
        if (rows.empty() || !AtLeast(doc, rows, kTboxCount)) continue;
        const bool distinct = rows.size() < _items.size() && rows.size() < 10;
        const std::vector<int> pick = distinct ? _rng.Distinct(0, int(_items.size()), int(rows.size())) : std::vector<int>();
        for (size_t k = 0; k < rows.size(); k++) {
            CfgDoc::Ent &en = doc.ents[rows[k]];
            if (std::find(_items.begin(), _items.end(), en.vals[1]) == _items.end()) continue;   // 大事なものは変えない
            en.vals[1] = _items[distinct && k < pick.size() ? pick[k] : _rng.Next(0, int(_items.size()))];
        }
        const Bytes after = doc.Save();
        if (after.size() != d.size()) { _notes.push_back("大きさが変わるので変えませんでした: " + pck); continue; }
        if (!_files->WriteRange(pck, off, after.data(), after.size(), error)) return false;
        maps++;
    }
    if (randomize) _notes.push_back("宝箱: " + std::to_string(maps) + " マップ");
    return true;
}

bool Yw3Randomizer::RandomizeShop(bool randomize, std::string &error) {
    // 元の FixShop の店（同じ店の一番新しい版）
    std::map<std::string, std::vector<const FixShop *>> fixes;
    for (const FixShop &f : kFixShops) {
        const std::string n = Yw1Randomizer::Latest(*_files, "data/res/shop/", f.shop);
        if (n.empty()) _notes.push_back(std::string("クエストのアイテムの店が見つかりません: ") + f.shop);
        else fixes[n].push_back(&f);
    }
    int shops = 0;
    for (const std::string &name : _files->FilesIn("data/res/shop/")) {
        if (name.compare(0, 8, "shop_shp") != 0) continue;
        const std::string path = "data/res/shop/" + name;
        Bytes d;
        if (!_files->Load(path, d)) continue;
        if (!randomize) { if (!_files->WriteRange(path, 0, d.data(), d.size(), error)) return false; continue; }
        CfgDoc doc;
        std::string e;
        if (!doc.Parse(d, e)) continue;
        const std::vector<size_t> rows = doc.Children("SHOP_CONFIG_INFO_BEGIN", "SHOP_CONFIG_INFO");
        if (!AtLeast(doc, rows, kShopCount)) continue;
        const std::vector<size_t> valid = doc.Children("SHOP_VALID_CONDITION_BEGIN", "SHOP_VALID_CONDITION");
        auto setValid = [&](CfgDoc::Ent &en, int price) {
            const int vi = en.I(9);
            if (vi >= 0 && size_t(vi) < valid.size() && !doc.ents[valid[size_t(vi)]].vals.empty()) doc.ents[valid[size_t(vi)]].SetI(0, price);
        };
        const std::vector<int> pick = _buyable.empty() ? std::vector<int>() : _rng.Distinct(0, int(_buyable.size()), int(rows.size()));
        for (size_t k = 0; k < rows.size() && !_buyable.empty(); k++) {
            CfgDoc::Ent &en = doc.ents[rows[k]];
            if (std::find(_items.begin(), _items.end(), en.vals[1]) == _items.end()) continue;   // 大事なものは変えない
            const int j = k < pick.size() ? pick[k] : _rng.Next(int(_buyable.size()));
            en.vals[1] = _buyable[j];
            if (en.I(2) > 0) en.SetI(2, _buyPrice[j]);
            setValid(en, _buyPrice[j]);
        }
        // 元の FixShop
        auto fit = fixes.find(name);
        if (fit != fixes.end())
            for (const FixShop *f : fit->second) {
                if (size_t(f->pos) >= rows.size()) { _notes.push_back("クエストのアイテムを置けませんでした: " + name); continue; }
                CfgDoc::Ent &en = doc.ents[rows[size_t(f->pos)]];
                en.vals[1] = f->item;
                en.SetI(2, 220);
                setValid(en, 220);
            }
        const Bytes after = doc.Save();
        if (after.size() != d.size()) { _notes.push_back("大きさが変わるので変えませんでした: " + path); continue; }
        if (!_files->WriteRange(path, 0, after.data(), after.size(), error)) return false;
        shops++;
    }
    if (randomize) _notes.push_back("ショップ: " + std::to_string(shops) + " 店");
    return true;
}

// ---------------------------------------------------------------------------
// 流れ
// ---------------------------------------------------------------------------
bool Yw3Randomizer::RunTables(const std::function<void(const char *)> &step, std::string &error) {
    auto Step = [&](const char *s) { if (step) step(s); };
    Step("妖怪の表を読み込み中");
    if (!Load(error)) return false;
    if (_opt.soul) { Step("魂"); if (!RandomizeSoul(error)) return false; }
    if (_opt.legendary) { Step("レジェンド妖怪"); if (!RandomizeLegendary(error)) return false; }
    Step("妖怪");
    RandomizeYokai();
    if (_opt.wild) FixFusion();   // 元の FixArea は野生のランダム化の後に合体の表も直す
    if (!Save(error)) return false;
    if (_opt.staticYokai) { Step("固定妖怪"); if (!RandomizeStatic(error)) return false; }
    if (_opt.crank) { Step("ガシャ"); if (!RandomizeCrank(error)) return false; }
    MarkTouched(*_files);
    return true;
}

void Yw3Randomizer::MarkTouched(FileStore &files) {
    for (const std::string &m : files.SubFolders("data/res/map/")) {
        const std::string pck = "data/res/map/" + m + "/" + m + ".pck";
        if (files.Has(pck)) files.MarkInPlace(pck);
    }
    for (const std::string &n : files.FilesIn("data/res/shop/")) if (n.compare(0, 8, "shop_shp") == 0) files.MarkInPlace("data/res/shop/" + n);
    const std::pair<const char *, const char *> tables[] = {
        {kCharaDir, "chara_param"}, {kCharaDir, "chara_base"}, {kCharaDir, "battle_chara_param"}, {kCharaDir, "hackslash_chara_param"},
        {kCharaDir, "dictionary_config"}, {"data/res/shop/", "combine_config"}, {"data/res/battle/", "common_enc"},
        {"data/res/capsule/", "capsule_prize_config"}, {"data/res/item/", "item_config"}};
    for (const auto &t : tables) {
        const std::string n = Yw1Randomizer::Latest(files, t.first, t.second);
        if (!n.empty()) files.MarkTable(std::string(t.first) + n);
    }
}

bool Yw3Randomizer::RunInPlace(FileStore &files, bool restore, const std::function<void(const char *)> &step, std::string &error) {
    auto Step = [&](const char *s) { if (step) step(s); };
    _files = &files;
    if (_opt.wild || restore) { Step("野生妖怪"); if (!RandomizeWild(_opt.wild, error)) return false; }
    if (_opt.shop || restore) { Step("ショップ"); if (!RandomizeShop(_opt.shop, error)) return false; }
    if (_opt.treasure || restore) { Step("宝箱"); if (!RandomizeTreasure(_opt.treasure, error)) return false; }
    return true;
}

// ---------------------------------------------------------------------------
// ログ（真打・初代と同じ形）
// ---------------------------------------------------------------------------
void Yw3Randomizer::WriteLog(const std::function<void(const char *)> &out) const {
    auto Yk = [&](uint32_t id) { return YokaiNameFor(_names, GameKind::YW3, id); };
    auto Nm = [&](NameKind k, uint32_t id) { return NameFor(_names, GameKind::YW3, k, id); };
    static char buf[1024];   // スタックには置かない
    std::snprintf(buf, sizeof buf, "Random seed: %u\n\n", unsigned(_rng.Seed()));
    out(buf);
    static const char *const kKind[] = {"", "レジェンド", "レジェンドミステリー", "パイオニア"};
    for (size_t j = 0; j < _legendNotes.size(); j++) {
        std::string note = "レジェンド " + std::to_string(j + 1) + ": " + Yk(_legendNotes[j].id) + "（" + kKind[_legendNotes[j].kind & 3] + "）/ 封印:";
        for (uint32_t s : _legendNotes[j].seal) note += " " + Yk(s);
        out((note + "\n").c_str());
    }
    for (const std::string &n : _notes) { out(n.c_str()); out("\n"); }
    out("\nYo-kai Information:\n");
    for (size_t i = 0; i < _yokais.size(); i++) {
        const Yokai &y = _yokais[i];
        const Extra &x = _extra[i];
        if (!y.isScoutable && !y.isStatic && !y.isLegendary) continue;
        const int t = y.tribe == kTribeBoss ? 10 : y.tribe == 10 ? 11 : y.tribe == 11 ? 12 : y.tribe;
        std::snprintf(buf, sizeof buf,
                      "- %s: 種族 %s / ランク %c%s%s / HP %d-%d 力 %d-%d 妖 %d-%d 守 %d-%d 速 %d-%d\n"
                      "    こうげき %s / 妖術 %s / とりつき %s / ひっさつ %s / スキル %s / ドロップ %s, %s\n",
                      Yk(y.paramId).c_str(), TribeName(t), "EDCBAS"[y.rank >= 0 && y.rank < 6 ? y.rank : 0], y.isRare ? " レア" : "",
                      y.isLegendary ? " レジェンド" : "", y.minStat[0], y.maxStat[0], y.minStat[1], y.maxStat[1], y.minStat[2], y.maxStat[2],
                      y.minStat[3], y.maxStat[3], y.minStat[4], y.maxStat[4], Nm(NameKind::Command, y.attack).c_str(),
                      Nm(NameKind::Command, y.technique).c_str(), Nm(NameKind::Command, y.inspirit).c_str(),
                      Nm(NameKind::Command, y.soultimate).c_str(), Nm(NameKind::Skill, y.skill).c_str(), Nm(NameKind::Item, y.drop[0]).c_str(),
                      Nm(NameKind::Item, y.drop[1]).c_str());
        out(buf);
        if (x.btAt >= 0) {
            std::snprintf(buf, sizeof buf, "    バスターズT: A %s / X %s / Y %s / ひっさつ %s / スキル %s\n", Nm(NameKind::BtCommand, x.bt[0]).c_str(),
                          Nm(NameKind::BtCommand, x.bt[1]).c_str(), Nm(NameKind::BtCommand, x.bt[2]).c_str(),
                          Nm(NameKind::BtCommand, x.bt[3]).c_str(), Nm(NameKind::BtSkill, x.bt[4]).c_str());
            out(buf);
        }
    }
    out("\nEvolution Information:\n");
    for (const Evolution &e : _evolutions) {
        std::snprintf(buf, sizeof buf, "- %s -> %s (Lv %d)\n", Yk(e.base).c_str(), Yk(e.evolveTo).c_str(), e.level);
        out(buf);
    }
    out("\nFusion Information:\n");
    for (const Fusion &f : _fusions) {
        if (f.baseIsItem || f.evolveToIsItem) continue;
        std::snprintf(buf, sizeof buf, "- %s + %s -> %s\n", Yk(f.base).c_str(),
                      f.materialIsItem ? Nm(NameKind::Item, f.material).c_str() : Yk(f.material).c_str(), Yk(f.evolveTo).c_str());
        out(buf);
    }
}

std::string Yw3Randomizer::Log() const {
    std::string s;
    WriteLog([&](const char *t) { s += t; });
    return s;
}
} // namespace rnd
