// YKWrandomizer（Tiniifan, MIT）の Games/YW1/YW1.cs と Randomizer.cs を移したもの。
// 元と違う点:
//  - 乱数はシード付き。設定は真打の 3gx と同じ形（Options）
//  - 進化の後の受け継ぎは、進化前 → 進化後に（元は自分から自分へ受け継いでいて効いていなかった）
//  - 「基本ステータス: ランダム」の受け継ぎで、計算した値を捨てていたのを効くように（真打の 3gx と同じ足し方。初代は最小値だけ）
//  - ショップは版の違うファイルも全部変える（元は同じ店の一番新しい版だけを何度も変えていた）
//  - 表の値の数が想定と違う時は、何も変えずに止める（日本版の形の確かめ）
#include "Yw1Randomizer.hpp"
#include "JpNames.hpp"
#include "Search.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <set>

namespace rnd {
namespace {
// chara_param（CHARA_PARAM_INFO）の値の位置（YKWrandomizer の YW1 Charaparam の並び）
enum P : size_t {
    pParam = 0, pBase = 1, pTribe = 2, pMin = 3, pAttack = 9, pAttackPct = 10, pTechnique = 11, pTechniquePct = 12, pInspirit = 13,
    pInspiritPct = 14, pGuardPct = 16, pAttr = 18, pSoultimate = 24, pScout = 27, pSkill = 28, pMoney = 29, pExp = 30, pDrop1 = 31,
    pRate1 = 32, pDrop2 = 33, pRate2 = 34, pCurve = 42, pEvolve = 48, pMedal = 49, pShow = 50, pCount = 51
};
// chara_base（CHARA_BASE_YOKAI_INFO）
enum B : size_t { bBase = 0, bName = 4, bRank = 11, bRare = 12, bLegend = 13, bCount = 24 };
constexpr size_t kEvolveCount = 2;     // Level, ParamHash
constexpr size_t kCombineCount = 7;    // BaseIsItem, Base, MaterialIsItem, Material, EvolveToIsItem, EvolveTo, Hash
constexpr size_t kLegendCount = 19;    // Hash, Yokai, (Seal, Spoil) x 8, SealNumbers
constexpr size_t kCapsuleCount = 11;   // Hash, Unk, ItemOrYokai, Text, Unk x 7
constexpr size_t kItemMin = 12;        // ItemHash … PurchasePrice（11 番目）

constexpr uint32_t kScoutAgain = 0x13345632u;   // 元のレジェンドを仲間にできるようにする印（元の YW1 と同じ）
constexpr uint32_t kFixAreaYokai = 0xAEACEBD9u;   // 合体のクエスト用（FixArea）
constexpr uint32_t kFixShopItem = 0x389FE8FCu;    // コイのクエスト用（FixShop）

const char *kParamDir = "data/res/character/";

int RoundEven(double v) { return int(std::nearbyint(v)); }

bool InIds(const ykw::IdName *t, size_t n, uint32_t id) {
    for (size_t i = 0; i < n; i++) if (t[i].id == id) return true;
    return false;
}
const char *NameIn(const ykw::IdName *t, size_t n, uint32_t id) {
    for (size_t i = 0; i < n; i++) if (t[i].id == id) return t[i].name;
    return nullptr;
}

// BEGIN〜END の中の項目で、値が min 個以上のもの（名前は問わない。アイテムの表用）
std::vector<size_t> Rows(const CfgDoc &d, const char *begin, size_t min) {
    std::vector<size_t> out;
    size_t b, e;
    if (!d.Block(begin, b, e)) return out;
    for (size_t i = b + 1; i < e; i++) if (d.ents[i].vals.size() >= min) out.push_back(i);
    return out;
}

// 子がすべて want 個以上の値を持つか
bool AtLeast(const CfgDoc &d, const std::vector<size_t> &rows, size_t want) {
    for (size_t i : rows) if (d.ents[i].vals.size() < want) return false;
    return true;
}
} // namespace

std::string Yw1Randomizer::Latest(const FileStore &files, const std::string &dir, const std::string &prefix, const char *exclude) {
    std::string best;
    for (const std::string &n : files.FilesIn(dir)) {
        if (n.compare(0, prefix.size(), prefix) != 0) continue;
        if (exclude && n.find(exclude) != std::string::npos) continue;
        if (best.empty() || n > best) best = n;
    }
    return best;
}

const std::vector<std::string> &Yw1Randomizer::KeepNames() {
    static const std::vector<std::string> k = {"data/res/character/", "data/res/item/", "data/res/shop/", "data/res/legend/",
                                               "data/res/battle/", "data/res/capsule/", "data/res/text/", "data/res/map/*"};
    return k;
}

int Yw1Randomizer::FixAttributeTypes(Bytes &param) {
    CfgDoc doc;
    std::string e;
    if (!doc.Parse(param, e) || !doc.CheckChildren("CHARA_PARAM_INFO_BEGIN", "CHARA_PARAM_INFO", pCount, e)) return -1;
    int fixed = 0;
    for (size_t i : doc.Children("CHARA_PARAM_INFO_BEGIN", "CHARA_PARAM_INFO")) {
        CfgDoc::Ent &p = doc.ents[i];
        bool changed = false;
        for (size_t a = pAttr; a < pAttr + 6; a++) {
            if (p.types[a] != 1 && p.types[a] != 2) return -1;   // 文字の欄なら形が違う
            // 元のゲームは整数の欄に 0・1・3、小数の欄に 0.5 など。小数 0.0001 以上の中身は 100 より大きい
            const uint8_t want = p.vals[a] <= 100 ? 1 : 2;
            if (p.types[a] != want) { p.types[a] = want; changed = true; }
        }
        fixed += changed ? 1 : 0;
    }
    if (fixed == 0) return 0;
    Bytes out = doc.Save();
    if (out.size() != param.size()) return -1;   // 大きさが変わるなら直さない（その場で書くので）
    param.swap(out);
    return fixed;
}

bool Yw1Randomizer::Open(Doc &d, const std::string &dir, const std::string &prefix, const char *what, std::string &error, const char *exclude) {
    const std::string name = Latest(*_files, dir, prefix, exclude);
    if (name.empty()) { error = std::string(what) + "のファイルが fa にありません（" + dir + prefix + "…）"; return false; }
    // 更新データにだけある新しい版があれば、ゲームはそちらを使うので、本体の古い版を変えても効かない。止める
    for (const std::string &n : _files->UpdateFilesIn(dir)) {
        if (n.compare(0, prefix.size(), prefix) != 0 || (exclude && n.find(exclude) != std::string::npos) || n <= name) continue;
        error = std::string(what) + "の新しい版が更新データにだけあります（今は扱えません）\n" + dir + n;
        return false;
    }
    d.path = dir + name;
    Bytes *b = _files->Need(d.path, what, error);
    if (!b) return false;
    if (!d.doc.Parse(*b, error)) { error = std::string(what) + ": " + error + "\n" + d.path; return false; }
    return true;
}

bool Yw1Randomizer::Store(Doc &d, std::string &error) {
    Bytes *b = _files->Get(d.path);
    if (!b) { error = "書き戻せません: " + d.path; return false; }
    *b = d.doc.Save();
    _files->MarkChanged(d.path);
    return true;
}

Yokai *Yw1Randomizer::FindYokai(uint32_t paramId) {
    for (Yokai &y : _yokais) if (y.paramId == paramId) return &y;
    return nullptr;
}

bool Yw1Randomizer::IsStaticId(uint32_t id) const { return InIds(_t.statics, _t.staticsCount, id); }

// 仲間にできる妖怪（元の Randomizer の「Playable yokai」の条件）
bool Yw1Randomizer::IsPlayable(const Yokai &y) const {
    const size_t i = size_t(&y - _yokais.data());
    const bool show = i < _show.size() && _show[i];
    if (!show) return false;
    if (y.scoutableId != 0) return true;
    return y.tribe != 0 && y.tribe != 9;   // Untribe・Boss 以外
}

int Yw1Randomizer::ScaleLevel(int level, int pct) const {
    if (pct <= 0 || level <= 0) return level;
    const int v = level + RoundEven(double(level) * pct / 100.0);
    return v > 99 ? 99 : v;
}

// ---------------------------------------------------------------------------
// 読み込み・書き戻し
// ---------------------------------------------------------------------------
bool Yw1Randomizer::Load(std::string &error) {
    if (!Open(_param, kParamDir, "chara_param", "chara_param", error)) return false;
    if (!Open(_base, kParamDir, "chara_base", "chara_base", error)) return false;
    if (!_param.doc.CheckChildren("CHARA_PARAM_INFO_BEGIN", "CHARA_PARAM_INFO", pCount, error) ||
        !_param.doc.CheckChildren("CHARA_EVOLVE_INFO_BEGIN", "CHARA_EVOLVE_INFO", kEvolveCount, error) ||
        !_base.doc.CheckChildren("CHARA_BASE_YOKAI_INFO_BEGIN", "CHARA_BASE_YOKAI_INFO", bCount, error)) {
        error = "妖怪の表の形が想定と違います（日本版の違い）\n" + error;
        return false;
    }
    std::map<uint32_t, size_t> baseById;
    for (size_t i : _base.doc.Children("CHARA_BASE_YOKAI_INFO_BEGIN", "CHARA_BASE_YOKAI_INFO")) baseById.emplace(_base.doc.ents[i].vals[bBase], i);
    const std::vector<size_t> evolves = _param.doc.Children("CHARA_EVOLVE_INFO_BEGIN", "CHARA_EVOLVE_INFO");

    _yokais.clear(); _paramAt.clear(); _baseAt.clear(); _show.clear(); _evolutions.clear();
    for (size_t pi : _param.doc.Children("CHARA_PARAM_INFO_BEGIN", "CHARA_PARAM_INFO")) {
        const CfgDoc::Ent &p = _param.doc.ents[pi];
        auto bit = baseById.find(p.vals[pBase]);
        if (bit == baseById.end()) continue;   // 妖怪でない（人など）
        const CfgDoc::Ent &b = _base.doc.ents[bit->second];
        Yokai y;
        y.paramId = p.vals[pParam];
        y.baseId = p.vals[pBase];
        y.nameId = b.vals[bName];
        y.tribe = p.I(pTribe);
        for (int s = 0; s < 5; s++) y.minStat[s] = y.maxStat[s] = p.I(pMin + s);   // 初代は最小値だけ（最大値の欄は無い）
        y.attack = p.vals[pAttack];
        y.technique = p.vals[pTechnique];
        y.inspirit = p.vals[pInspirit];
        for (int a = 0; a < 6; a++) y.attr[a] = p.F(pAttr + a);
        y.soultimate = p.vals[pSoultimate];
        y.scoutableId = p.vals[pScout];
        y.skill = p.vals[pSkill];
        y.money = p.I(pMoney);
        y.exp = p.I(pExp);
        y.drop[0] = p.vals[pDrop1]; y.dropRate[0] = p.I(pRate1);
        y.drop[1] = p.vals[pDrop2]; y.dropRate[1] = p.I(pRate2);
        y.expCurve = p.I(pCurve);
        y.evolveOffset = p.I(pEvolve);
        y.medaliumOffset = p.I(pMedal);
        y.rank = b.I(bRank);
        y.isRare = b.I(bRare) != 0;
        y.isLegendary = b.I(bLegend) != 0;
        y.isBoss = y.tribe == 9 || y.tribe == 0;
        y.isScoutable = y.scoutableId != 0 && p.I(pShow) != 0;
        y.isStatic = IsStaticId(y.paramId);
        _yokais.push_back(y);
        _paramAt.push_back(pi);
        _baseAt.push_back(bit->second);
        _show.push_back(p.I(pShow) != 0);
        if (y.evolveOffset >= 0 && size_t(y.evolveOffset) < evolves.size()) {
            const CfgDoc::Ent &e = _param.doc.ents[evolves[y.evolveOffset]];
            _evolutions.push_back({y.paramId, e.vals[1], e.I(0)});
        }
    }
    if (_yokais.empty()) { error = "妖怪の表に妖怪がいません"; return false; }

    // 合体
    if (!Open(_combine, "data/res/shop/", "combine_config", "合体の表", error)) return false;
    if (!_combine.doc.CheckChildren("COMBINE_INFO_BEGIN", "COMBINE_INFO", kCombineCount, error)) { error = "合体の表の形が想定と違います\n" + error; return false; }
    _fusions.clear();
    for (size_t i : _combine.doc.Children("COMBINE_INFO_BEGIN", "COMBINE_INFO")) {
        const CfgDoc::Ent &c = _combine.doc.ents[i];
        Fusion f;
        f.baseIsItem = c.I(0) != 0; f.base = c.vals[1];
        f.materialIsItem = c.I(2) != 0; f.material = c.vals[3];
        f.evolveToIsItem = c.I(4) != 0; f.evolveTo = c.vals[5];
        f.fusionId = c.vals[6];
        _fusions.push_back(f);
    }

    // アイテム（装備・消費。元の GetItems("all")）
    if (!Open(_item, "data/res/item/", "item_config", "アイテムの表", error)) return false;
    _items.clear(); _buyable.clear(); _buyPrice.clear();
    for (const char *blk : {"ITEM_EQUIPMENT_BEGIN", "ITEM_CONSUME_BEGIN"}) {
        for (size_t i : Rows(_item.doc, blk, kItemMin)) {
            const CfgDoc::Ent &it = _item.doc.ents[i];
            _items.push_back(it.vals[0]);
            if (it.I(11) > 0) { _buyable.push_back(it.vals[0]); _buyPrice.push_back(it.I(11)); }
        }
    }
    if (_items.empty()) { error = "アイテムの表にアイテムがありません（形が想定と違います）\n" + _item.path; return false; }
    return true;
}

void Yw1Randomizer::ApplyYokai(Yokai &y) {
    const size_t i = size_t(&y - _yokais.data());
    CfgDoc::Ent &p = _param.doc.ents[_paramAt[i]];
    CfgDoc::Ent &b = _base.doc.ents[_baseAt[i]];
    p.SetI(pTribe, y.tribe);
    for (int s = 0; s < 5; s++) p.SetI(pMin + s, y.minStat[s]);
    p.vals[pAttack] = y.attack;
    p.vals[pTechnique] = y.technique;
    p.vals[pInspirit] = y.inspirit;
    // 日本版は属性ダメージの欄が妖怪ごとに整数（0・1・3）か小数。0.5 などを整数の欄に書くと 0 になるので、欄の種類を合わせる
    for (int a = 0; a < 6; a++) p.SetNum(pAttr + a, y.attr[a]);
    p.vals[pSoultimate] = y.soultimate;
    p.vals[pScout] = y.scoutableId;
    p.vals[pSkill] = y.skill;
    p.SetI(pMoney, y.money);
    p.SetI(pExp, y.exp);
    p.vals[pDrop1] = y.drop[0];
    p.vals[pDrop2] = y.drop[1];
    p.SetI(pCurve, y.expCurve);
    p.SetI(pEvolve, y.evolveOffset);
    b.SetI(bRank, y.rank);
    b.SetI(bRare, y.isRare ? 1 : 0);
    b.SetI(bLegend, y.isLegendary ? 1 : 0);
}

bool Yw1Randomizer::Save(std::string &error) {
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
        e.vals = {uint32_t(it->second->level), it->second->evolveTo};
        evolves.push_back(e);
    }
    for (Yokai &y : _yokais) ApplyYokai(y);
    if (!_param.doc.ReplaceChildren("CHARA_EVOLVE_INFO_BEGIN", "CHARA_EVOLVE_INFO", evolves)) { error = "進化の表を作れません"; return false; }
    // 合体
    const std::vector<size_t> rows = _combine.doc.Children("COMBINE_INFO_BEGIN", "COMBINE_INFO");
    for (size_t k = 0; k < rows.size() && k < _fusions.size(); k++) _combine.doc.ents[rows[k]].vals[5] = _fusions[k].evolveTo;
    return Store(_param, error) && Store(_base, error) && Store(_combine, error);
}

// ---------------------------------------------------------------------------
// 妖怪
// ---------------------------------------------------------------------------
void Yw1Randomizer::YokaiInheritance(const Yokai &o, Yokai &n) {
    if (_opt.tribe == Mode::Follow) n.tribe = o.tribe;
    if (_opt.rank == Mode::Follow) n.rank = _rng.Next(o.rank, 6);
    if (_opt.rarity == Mode::Follow) n.isRare = o.isRare;
    if (_opt.attribute == Mode::Follow) std::memcpy(n.attr, o.attr, sizeof n.attr);
    if (_opt.baseStat == StatMode::Random) {   // ランク準拠は受け継がない（真打と同じ）
        for (int s = 0; s < 5; s++) n.minStat[s] = n.maxStat[s] = o.minStat[s] + (s == 0 ? _rng.Next(10, 21) : _rng.Next(5, 11)) + n.rank;
    }
    if (_opt.attack == Mode::Follow) n.attack = o.attack;
    if (_opt.technique == Mode::Follow) n.technique = o.technique;
    if (_opt.inspirit == Mode::Follow) n.inspirit = o.inspirit;
    if (_opt.soultimate == Mode::Follow) n.soultimate = o.soultimate;
}

// 元の表（ランダム化の前）で、仲間にできる妖怪のランクごとの平均（HP・ほかの 4 つの合計）を出す。
// 上のランクほど必ず大きくなるようにそろえ、揺れはとなりのランクとの差の半分より小さくする（合計は必ず上のランクの方が高い）
void Yw1Randomizer::RankTable() {
    long hp[6] = {}, other[6] = {}, n[6] = {};
    for (const Yokai &y : _yokais) {
        if (!IsPlayable(y) || y.rank < 0 || y.rank > 5) continue;
        hp[y.rank] += y.minStat[0];
        other[y.rank] += y.minStat[1] + y.minStat[2] + y.minStat[3] + y.minStat[4];
        n[y.rank]++;
    }
    for (int r = 0; r < 6; r++) {
        _rankHp[r] = n[r] ? int(hp[r] / n[r]) : 0;
        _rankOther[r] = n[r] ? int(other[r] / n[r]) : 0;
    }
    // 妖怪のいないランクは、となりから埋める。上のランクほど HP は 1 以上、合計は 4 以上大きく
    for (int r = 0; r < 6; r++) {
        if (r == 0) {
            if (!_rankHp[0]) _rankHp[0] = 20;
            if (!_rankOther[0]) _rankOther[0] = 80;
            continue;
        }
        if (_rankHp[r] < _rankHp[r - 1] + 1) _rankHp[r] = _rankHp[r - 1] + 1;
        if (_rankOther[r] < _rankOther[r - 1] + 4) _rankOther[r] = _rankOther[r - 1] + 4;
    }
    for (int r = 0; r < 6; r++) {
        const int gh = std::min(r > 0 ? _rankHp[r] - _rankHp[r - 1] : 99, r < 5 ? _rankHp[r + 1] - _rankHp[r] : 99);
        const int go = std::min(r > 0 ? _rankOther[r] - _rankOther[r - 1] : 99, r < 5 ? _rankOther[r + 1] - _rankOther[r] : 99);
        _hpJitter[r] = (gh - 1) / 2;
        _otherJitter[r] = (go - 1) / 2;
    }
}

void Yw1Randomizer::RankStats(Yokai &y) {
    const int r = y.rank < 0 ? 0 : y.rank > 5 ? 5 : y.rank;
    y.minStat[0] = y.maxStat[0] = _rankHp[r] + _rng.Next(-_hpJitter[r], _hpJitter[r] + 1);
    const int total = _rankOther[r] + _rng.Next(-_otherJitter[r], _otherJitter[r] + 1);
    int w[4], sum = 0;
    for (int k = 0; k < 4; k++) { w[k] = _rng.Next(80, 121); sum += w[k]; }
    int left = total;
    for (int k = 0; k < 4; k++) {
        int v = k < 3 ? total * w[k] / sum : left;   // 最後は残り（合計をぴったりに）
        if (v < 1) v = 1;
        left -= v;
        // レア・レジェンドの上乗せは真打と同じ
        if (y.isRare && !y.isLegendary) v += int(0.07 * v);
        if (y.isLegendary) v += int(0.1 * v);
        y.minStat[k + 1] = y.maxStat[k + 1] = v;
    }
}

void Yw1Randomizer::RandomizeYokai() {
    const int tribes = int(_t.tribesCount);
    if (_opt.baseStat == StatMode::RankBased) RankTable();
    for (size_t i = 0; i < _yokais.size(); i++) {
        Yokai &y = _yokais[i];
        CfgDoc::Ent &p = _param.doc.ents[_paramAt[i]];
        if (_opt.drop) {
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
                float dmg[6] = {1, 1, 1, 1, 1, 1};
                const bool weaked = _rng.Probability({10, 90}) == 1;
                // 弱点型: 弱点 0〜3 個 + 耐性 0〜1 個 / 耐性型: 耐性 0〜3 個 + 0〜1 個
                const int many = _rng.Next(0, 4);
                std::vector<int> idx = many > 0 ? _rng.Distinct(0, 6, many) : std::vector<int>();
                for (int k : idx) dmg[k] = weaked ? float(_rng.Next(11, 23) * 0.1) : float(_rng.Next(1, 11) * 0.1);
                if (_rng.Next(0, 2) > 0) {
                    int other;
                    do other = _rng.Next(0, 6); while (!idx.empty() && std::find(idx.begin(), idx.end(), other) != idx.end());
                    dmg[other] = float(_rng.Next(1, 11) * 0.1);
                }
                std::memcpy(y.attr, dmg, sizeof dmg);
            }
            if (_opt.baseStat == StatMode::Shuffle) {
                std::vector<int> order = _rng.Distinct(0, 5, 5);
                int old[5];
                std::memcpy(old, y.minStat, sizeof old);
                for (int s = 0; s < 5; s++) y.minStat[s] = y.maxStat[s] = old[order[s]];
            } else if (_opt.baseStat == StatMode::RankBased) {
                RankStats(y);
            } else if (_opt.baseStat == StatMode::Random) {
                int st[5];
                for (int s = 0; s < 5; s++) {
                    int v = s == 0 ? _rng.Next(19, 31) : _rng.Next(13, 26);
                    if (y.isRare) v += 7;
                    if (y.isLegendary) v += 14;
                    st[s] = v + y.rank;
                }
                std::vector<int> order = _rng.Distinct(1, 5, 4);
                y.minStat[0] = y.maxStat[0] = st[0];
                for (int s = 0; s < 4; s++) y.minStat[s + 1] = y.maxStat[s + 1] = st[order[s]];
            }
            if (_opt.expCurve) y.expCurve = _rng.Next(0, 7);
        } else if (_opt.bossStatPct > 0) {
            for (int s = 0; s < 5; s++) y.minStat[s] = y.maxStat[s] = y.minStat[s] + RoundEven(double(_opt.bossStatPct) * y.minStat[s] / 100.0);
        }
        if (playable || y.isStatic) {
            if (_opt.attack != Mode::Unchanged) y.attack = _t.attacks[_rng.Next(int(_t.attacksCount))].id;
            if (_opt.technique != Mode::Unchanged) y.technique = _t.techniques[_rng.Next(int(_t.techniquesCount))].id;
            if (_opt.inspirit != Mode::Unchanged) y.inspirit = _t.inspirits[_rng.Next(int(_t.inspiritsCount))].id;
            if (_opt.soultimate != Mode::Unchanged) y.soultimate = _t.soultimates[_rng.Next(int(_t.soultimatesCount))].id;
            if (_opt.skill) y.skill = _t.skills[_rng.Next(int(_t.skillsCount))].id;
            if (y.money == 0) y.money = 5 + (y.rank + 1) * 6;
            if (_opt.scaleMoney && y.money > 35) y.money = 5 + (y.rank + 1) * 6;
            if (y.exp == 0) y.exp = 26 + (y.rank + 1) * 4;
            if (_opt.scaleExp && y.exp > 46) y.exp = 26 + (y.rank + 1) * 4;
        }
    }

    // 元の FixYokai（ストーリーで要る妖怪のランクを下げる: 合体のクエストなど）
    for (Yokai &y : _yokais) {
        const int before = y.rank;
        if (y.baseId == 0x871F067Cu || y.baseId == 0xADF03F88u) y.rank = 0;    // ダルマ・ブーフー
        else if (y.baseId == 0xAFB681D1u && y.rank > 1) y.rank = 1;            // もちもち
        // ランク準拠なら、下げたランクに合わせてステータスも作り直す（真打と同じ）
        if (y.rank != before && IsPlayable(y) && _opt.baseStat == StatMode::RankBased) RankStats(y);
    }

    // 進化
    if (_opt.evolution) {
        std::set<uint32_t> isEvolved;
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
    // 合体の後の妖怪に受け継ぐ
    for (const Fusion &f : _fusions) {
        if (f.evolveToIsItem) continue;
        Yokai *child = FindYokai(f.evolveTo), *parent = nullptr;
        if (!f.baseIsItem && f.materialIsItem) parent = FindYokai(f.base);
        else if (f.baseIsItem && !f.materialIsItem) parent = FindYokai(f.material);
        else if (!f.baseIsItem && !f.materialIsItem) parent = FindYokai(_rng.Next(0, 100) < 50 ? f.base : f.material);
        if (parent && child) YokaiInheritance(*parent, *child);
    }
    // 進化の後の妖怪に受け継ぐ
    for (const Evolution &e : _evolutions) {
        Yokai *o = FindYokai(e.base), *n = FindYokai(e.evolveTo);
        if (o && n) YokaiInheritance(*o, *n);
    }
    // ランク準拠: 受け継ぎでランクが変わった妖怪も、今のランクどおりに作り直す
    if (_opt.baseStat == StatMode::RankBased) {
        for (const Evolution &e : _evolutions) if (Yokai *n = FindYokai(e.evolveTo)) if (IsPlayable(*n)) RankStats(*n);
        for (const Fusion &f : _fusions) if (!f.evolveToIsItem) if (Yokai *n = FindYokai(f.evolveTo)) if (IsPlayable(*n)) RankStats(*n);
    }
}

// ---------------------------------------------------------------------------
// レジェンド・固定妖怪・ガシャ（表のファイル）
// ---------------------------------------------------------------------------
bool Yw1Randomizer::RandomizeLegendary(std::string &error) {
    Doc legend;
    if (!Open(legend, "data/res/legend/", "legend_config", "レジェンドの表", error)) return false;
    if (!legend.doc.CheckChildren("LEGEND_DATA_CONFIG_BEGIN", "LEGEND_DATA_CONFIG", kLegendCount, error)) { error = "レジェンドの表の形が想定と違います\n" + error; return false; }
    std::vector<uint32_t> pool;
    for (const Yokai &y : _yokais) if (y.isScoutable && y.evolveOffset == -1) pool.push_back(y.paramId);
    for (Yokai &y : _yokais) {
        if (y.isLegendary) { y.scoutableId = kScoutAgain; y.isScoutable = true; }   // 元のレジェンドは仲間にできるように
        y.isLegendary = false;
    }
    for (size_t row : legend.doc.Children("LEGEND_DATA_CONFIG_BEGIN", "LEGEND_DATA_CONFIG")) {
        if (pool.empty()) break;
        CfgDoc::Ent &e = legend.doc.ents[row];
        const int k = _rng.Next(int(pool.size()));
        const uint32_t id = pool[k];
        pool.erase(pool.begin() + k);
        if (Yokai *y = FindYokai(id)) {
            y->isLegendary = true;
            y->isRare = false;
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
        LegendNote note{id, {}};
        for (int r = 0; r < 8; r++) note.seal[r] = e.vals[2 + r * 2];
        _legendNotes.push_back(note);
    }
    return Store(legend, error);
}

uint32_t Yw1Randomizer::PickByRank(const std::vector<const Yokai *> &pool) {
    const int g = _rng.Probability({25, 25, 20, 15, 9, 5, 1});
    std::vector<const Yokai *> f;
    for (const Yokai *y : pool) if (g < 6 ? y->rank == g : y->isRare) f.push_back(y);
    const std::vector<const Yokai *> &from = f.empty() ? pool : f;
    return from[_rng.Next(int(from.size()))]->paramId;
}

bool Yw1Randomizer::RandomizeStatic(std::string &error) {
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

bool Yw1Randomizer::RandomizeCrank(std::string &error) {
    Doc cap;
    if (!Open(cap, "data/res/capsule/", "capsule_config", "ガシャの表", error)) return false;
    if (!cap.doc.CheckChildren("CAPSULE_CONFIG_INFO_BEGIN", "CAPSULE_CONFIG_INFO", kCapsuleCount, error)) { error = "ガシャの表の形が想定と違います\n" + error; return false; }
    std::vector<const Yokai *> scout;
    for (const Yokai &y : _yokais) if (y.isScoutable) scout.push_back(&y);
    for (size_t r : cap.doc.Children("CAPSULE_CONFIG_INFO_BEGIN", "CAPSULE_CONFIG_INFO")) {
        CfgDoc::Ent &e = cap.doc.ents[r];
        const uint32_t id = e.vals[2];
        if (std::find(_items.begin(), _items.end(), id) != _items.end()) e.vals[2] = _items[_rng.Next(int(_items.size()))];
        else if (!scout.empty() && std::find_if(scout.begin(), scout.end(), [&](const Yokai *y) { return y->paramId == id; }) != scout.end())
            e.vals[2] = PickByRank(scout);
    }
    return Store(cap, error);
}

// ---------------------------------------------------------------------------
// マップ・ショップ（書き出した fa の上で、その場で書き換える）
// ---------------------------------------------------------------------------
bool Yw1Randomizer::WriteSame(const std::string &path, const Bytes &before, const CfgDoc &doc, std::string &error) {
    const Bytes after = doc.Save();
    if (after.size() != before.size()) {   // 大きさが変わるなら書かない（その場で書き換えられない）
        _notes.push_back("大きさが変わるので変えませんでした: " + path);
        return true;
    }
    return _files->WriteRange(path, 0, after.data(), after.size(), error);
}

bool Yw1Randomizer::RandomizeWild(bool randomize, std::string &error) {
    struct Area {
        std::string name, path;
        Bytes data;
        int scout = 0, stat = 0;
        std::vector<uint32_t> scoutIds, statIds;
    };
    std::vector<const Yokai *> scoutable;
    std::vector<uint32_t> stat;
    for (const Yokai &y : _yokais) {
        if (y.isScoutable) scoutable.push_back(&y);
        if (y.isStatic) stat.push_back(y.paramId);
    }
    auto isScout = [&](uint32_t id) { return std::find_if(scoutable.begin(), scoutable.end(), [&](const Yokai *y) { return y->paramId == id; }) != scoutable.end(); };
    auto isStat = [&](uint32_t id) { return std::find(stat.begin(), stat.end(), id) != stat.end(); };

    // 1 回目: マップごとに、仲間にできる妖怪・固定妖怪の数を数える（中身は持たない）
    std::vector<Area> areas;
    for (const std::string &m : _files->SubFolders("data/res/map/")) {
        const std::string dir = "data/res/map/" + m + "/";
        const std::string name = Latest(*_files, dir, m + "_enc_", "_enc_pos");
        if (name.empty()) continue;
        Area a;
        a.name = m;
        a.path = dir + name;
        if (randomize) {
            Bytes d;
            CfgDoc doc;
            std::string e;
            if (!_files->Load(a.path, d) || !doc.Parse(d, e)) continue;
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
            // 空き（まだ置き換えていない欄）のあるマップを選ぶ
            size_t k;
            int tries = 0;
            do k = withScout[_rng.Next(int(withScout.size()))];
            while (banned[k].size() >= areas[k].scoutIds.size() && ++tries < 10000);
            if (banned[k].size() >= areas[k].scoutIds.size()) break;   // 全部埋まった（妖怪の方が多い）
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
        if (!_files->Load(a.path, d)) continue;
        if (!randomize) {   // 差分で今回は変えない: 元の中身を書き戻す
            if (!_files->WriteRange(a.path, 0, d.data(), d.size(), error)) return false;
            continue;
        }
        CfgDoc doc;
        std::string e;
        if (!doc.Parse(d, e)) continue;
        const std::vector<size_t> rows = doc.Children("ENCOUNT_CHARA_BEGIN", "ENCOUNT_CHARA");
        if (!AtLeast(doc, rows, 2)) { _notes.push_back("形が違うので変えませんでした: " + a.path); continue; }
        size_t si = 0, ti = 0;
        for (size_t r : rows) {
            CfgDoc::Ent &en = doc.ents[r];
            const uint32_t id = en.vals[0];
            if (isScout(id) && si < a.scoutIds.size()) en.vals[0] = a.scoutIds[si++];
            else if (isStat(id) && ti < a.statIds.size()) en.vals[0] = a.statIds[ti++];
            en.SetI(1, ScaleLevel(en.I(1), _opt.wildLevelPct));
        }
        // 元の FixArea（合体のクエストで要る妖怪をそのマップに出す）
        const int *fix = nullptr;
        static const int kT101d03[] = {0, 3, 6, 7, -1}, kT103d11[] = {7, 9, 11, 15, -1};
        if (a.name == "t101d03") fix = kT101d03;
        else if (a.name == "t103d11") fix = kT103d11;
        for (; fix && *fix >= 0; fix++)
            if (size_t(*fix) < rows.size()) doc.ents[rows[*fix]].vals[0] = kFixAreaYokai;
            else _notes.push_back("合体のクエストの妖怪を置けませんでした: " + a.name);
        if (!WriteSame(a.path, d, doc, error)) return false;
        maps++;
    }
    if (randomize) _notes.push_back("野生妖怪: " + std::to_string(maps) + " マップ");
    return true;
}

bool Yw1Randomizer::RandomizeTreasure(bool randomize, std::string &error) {
    int maps = 0;
    for (const std::string &m : _files->SubFolders("data/res/map/")) {
        const std::string dir = "data/res/map/" + m + "/";
        const std::string name = Latest(*_files, dir, m + "_tbox");
        if (name.empty()) continue;
        const std::string path = dir + name;
        Bytes d;
        if (!_files->Load(path, d)) continue;
        if (!randomize) { if (!_files->WriteRange(path, 0, d.data(), d.size(), error)) return false; continue; }
        CfgDoc doc;
        std::string e;
        if (!doc.Parse(d, e)) continue;
        const std::vector<size_t> rows = doc.Children("ITABLE_DATA_MORE_BEGIN", "ITABLE_DATA_MORE");
        if (!AtLeast(doc, rows, 1)) continue;
        const bool distinct = rows.size() < _items.size() && rows.size() < 10;
        const std::vector<int> pick = distinct ? _rng.Distinct(0, int(_items.size()), int(rows.size())) : std::vector<int>();
        for (size_t k = 0; k < rows.size(); k++) {
            CfgDoc::Ent &en = doc.ents[rows[k]];
            if (std::find(_items.begin(), _items.end(), en.vals[0]) == _items.end()) continue;
            en.vals[0] = _items[distinct && k < pick.size() ? pick[k] : _rng.Next(0, int(_items.size()))];
        }
        if (!WriteSame(path, d, doc, error)) return false;
        maps++;
    }
    if (randomize) _notes.push_back("宝箱: " + std::to_string(maps) + " マップ");
    return true;
}

bool Yw1Randomizer::RandomizeShop(bool randomize, std::string &error) {
    const std::string fixShop = Latest(*_files, "data/res/shop/", "shop_shpN007");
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
        if (!AtLeast(doc, rows, 3)) continue;
        const std::vector<int> pick = _buyable.empty() ? std::vector<int>() : _rng.Distinct(0, int(_buyable.size()), int(rows.size()));
        for (size_t k = 0; k < rows.size() && !_buyable.empty(); k++) {
            CfgDoc::Ent &en = doc.ents[rows[k]];
            if (std::find(_items.begin(), _items.end(), en.vals[1]) == _items.end()) continue;   // 大事なものは変えない
            const int j = k < pick.size() ? pick[k] : _rng.Next(int(_buyable.size()));
            en.vals[1] = _buyable[j];
            if (en.I(2) > 0) en.SetI(2, _buyPrice[j]);
        }
        // 元の FixShop（コイのクエストで要るアイテムを売る）
        if (name == fixShop && !rows.empty()) {
            doc.ents[rows[0]].vals[1] = kFixShopItem;
            doc.ents[rows[0]].SetI(2, 100);
        }
        if (!WriteSame(path, d, doc, error)) return false;
        shops++;
    }
    if (randomize) _notes.push_back("ショップ: " + std::to_string(shops) + " 店");
    return true;
}

// ---------------------------------------------------------------------------
// 流れ
// ---------------------------------------------------------------------------
bool Yw1Randomizer::RunTables(const std::function<void(const char *)> &step, std::string &error) {
    auto Step = [&](const char *s) { if (step) step(s); };
    Step("妖怪の表を読み込み中");
    if (!Load(error)) return false;
    if (_opt.legendary) { Step("レジェンド妖怪"); if (!RandomizeLegendary(error)) return false; }
    Step("妖怪");
    RandomizeYokai();
    if (!Save(error)) return false;
    if (_opt.staticYokai) { Step("固定妖怪"); if (!RandomizeStatic(error)) return false; }
    if (_opt.crank) { Step("ガシャ"); if (!RandomizeCrank(error)) return false; }
    MarkTouched(*_files);
    return true;
}

void Yw1Randomizer::MarkTouched(FileStore &files) {
    for (const std::string &m : files.SubFolders("data/res/map/")) {
        const std::string dir = "data/res/map/" + m + "/";
        for (const std::string &n : files.FilesIn(dir))
            if ((n.compare(0, m.size() + 5, m + "_enc_") == 0 && n.find("_enc_pos") == std::string::npos) || n.compare(0, m.size() + 5, m + "_tbox") == 0)
                files.MarkInPlace(dir + n);
    }
    for (const std::string &n : files.FilesIn("data/res/shop/")) if (n.compare(0, 8, "shop_shp") == 0) files.MarkInPlace("data/res/shop/" + n);
    const std::pair<const char *, const char *> tables[] = {{kParamDir, "chara_param"}, {kParamDir, "chara_base"}, {"data/res/shop/", "combine_config"},
                                                            {"data/res/legend/", "legend_config"}, {"data/res/battle/", "common_enc"},
                                                            {"data/res/capsule/", "capsule_config"}};
    for (const auto &t : tables) {
        const std::string n = Latest(files, t.first, t.second);
        if (!n.empty()) files.MarkTable(std::string(t.first) + n);
    }
}

bool Yw1Randomizer::RunInPlace(FileStore &files, bool restore, const std::function<void(const char *)> &step, std::string &error) {
    auto Step = [&](const char *s) { if (step) step(s); };
    _files = &files;
    if (_opt.wild || restore) { Step("野生妖怪"); if (!RandomizeWild(_opt.wild, error)) return false; }
    if (_opt.shop || restore) { Step("ショップ"); if (!RandomizeShop(_opt.shop, error)) return false; }
    if (_opt.treasure || restore) { Step("宝箱"); if (!RandomizeTreasure(_opt.treasure, error)) return false; }
    return true;
}

// ---------------------------------------------------------------------------
// ログ（真打と同じ形。名前は日本語、読めなければ英語名か番号）
// ---------------------------------------------------------------------------
void Yw1Randomizer::WriteLog(const std::function<void(const char *)> &out) const {
    auto Yk = [&](uint32_t id) { return YokaiNameFor(_names, GameKind::YW1, id); };
    auto Nm = [&](NameKind k, uint32_t id) { return NameFor(_names, GameKind::YW1, k, id); };
    static char buf[768];   // スタックには置かない
    std::snprintf(buf, sizeof buf, "Random seed: %u\n\n", unsigned(_rng.Seed()));
    out(buf);
    for (size_t j = 0; j < _legendNotes.size(); j++) {
        std::string note = "レジェンド " + std::to_string(j + 1) + ": " + Yk(_legendNotes[j].id) + " / 封印:";
        for (uint32_t s : _legendNotes[j].seal) note += " " + Yk(s);
        out((note + "\n").c_str());
    }
    for (const std::string &n : _notes) { out(n.c_str()); out("\n"); }
    out("\nYo-kai Information:\n");
    for (const Yokai &y : _yokais) {
        if (!y.isScoutable && !y.isStatic) continue;
        std::snprintf(buf, sizeof buf,
                      "- %s: 種族 %s / ランク %c%s%s / HP %d 力 %d 妖 %d 守 %d 速 %d\n"
                      "    こうげき %s / 妖術 %s / とりつき %s / ひっさつ %s / スキル %s / ドロップ %s, %s\n",
                      Yk(y.paramId).c_str(), TribeName(y.tribe == 9 ? 10 : y.tribe), "EDCBAS"[y.rank >= 0 && y.rank < 6 ? y.rank : 0],
                      y.isRare ? " レア" : "", y.isLegendary ? " レジェンド" : "", y.minStat[0], y.minStat[1], y.minStat[2], y.minStat[3],
                      y.minStat[4], Nm(NameKind::Command, y.attack).c_str(), Nm(NameKind::Command, y.technique).c_str(),
                      Nm(NameKind::Command, y.inspirit).c_str(), Nm(NameKind::Command, y.soultimate).c_str(), Nm(NameKind::Skill, y.skill).c_str(),
                      Nm(NameKind::Item, y.drop[0]).c_str(), Nm(NameKind::Item, y.drop[1]).c_str());
        out(buf);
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

std::string Yw1Randomizer::Log() const {
    std::string s;
    WriteLog([&](const char *t) { s += t; });
    return s;
}
} // namespace rnd
