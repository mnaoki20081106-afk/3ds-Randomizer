#include "JpNames.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include "CfgBin.hpp"
#include "Sjis.hpp"
#include "Yw1Randomizer.hpp"
#include "YkwTables.hpp"

namespace rnd {
namespace {
constexpr const char *kCharaText = "/data/res/text/chara_text_ja.cfg.bin";
constexpr const char *kSkillText = "/data/res/text/skill_text_ja.cfg.bin";
constexpr const char *kAbilityText = "/data/res/text/chara_ability_text_ja.cfg.bin";
constexpr const char *kItemText = "/data/res/text/item_text_ja.cfg.bin";
constexpr const char *kCommand = "/data/res/battle/battle_command_0.04d.cfg.bin";
constexpr const char *kAbility = "/data/res/skill/chara_ability_0.04b.cfg.bin";
constexpr const char *kItemConfig = "/data/res/item/item_config_0.04b.cfg.bin";

const char *Find(const yw2::IdName *t, size_t n, uint32_t id) {
    for (size_t i = 0; i < n; i++) if (t[i].id == id) return t[i].name;
    return nullptr;
}
std::string Hex(uint32_t id) {
    char b[16];
    std::snprintf(b, sizeof b, "0x%08X", unsigned(id));
    return b;
}
void AddAll(std::vector<uint32_t> &v, const yw2::IdName *t, size_t n) {
    for (size_t i = 0; i < n; i++) v.push_back(t[i].id);
}
void SortUnique(std::vector<uint32_t> &v) {
    std::sort(v.begin(), v.end());
    v.erase(std::unique(v.begin(), v.end()), v.end());
}
bool Has(const std::vector<uint32_t> &v, uint32_t id) { return std::binary_search(v.begin(), v.end(), id); }

// 表のファイルを読む（無い / メモリが足りない を分ける）
bool LoadFile(FileStore &store, const char *path, const char *what, Bytes &out, CfgBin &cfg, std::string &error) {
    if (!store.Load(path, out)) {
        char buf[160];
        if (!store.Has(path)) std::snprintf(buf, sizeof buf, "%sのファイルが fa にありません", what);
        else std::snprintf(buf, sizeof buf, "%sを読むメモリが足りません（%u KB のファイル）", what, unsigned(store.SizeOf(path) / 1024));
        error = buf;
        return false;
    }
    if (!cfg.Parse(out)) { error = std::string(what) + "の形が想定と違います"; return false; }
    return true;
}
// 名前の番号の表（番号 → 名前の番号）を読む。fit(項目名) が true の項目の 0 番目・1 番目
bool ReadLinks(FileStore &store, const char *path, const char *what, const std::vector<uint32_t> &wanted,
               bool (*fit)(const char *), std::vector<uint32_t> &ids, std::vector<uint32_t> &nameIds, std::string &error,
               size_t nameCol = 1) {
    Bytes data;
    CfgBin cfg;
    if (!LoadFile(store, path, what, data, cfg, error)) return false;
    cfg.ForEach([&](const char *name, const CfgBin::Entry &e) {
        if (size_t(e.count) <= nameCol || !fit(name) || e.TypeOf(0) != CfgBin::Int || e.TypeOf(nameCol) != CfgBin::Int) return;
        const uint32_t id = e.U32(0), nameId = e.U32(nameCol);
        if (nameId == 0 || (!wanted.empty() && !Has(wanted, id))) return;
        ids.push_back(id);
        nameIds.push_back(nameId);
    });
    return true;
}
bool IsCommand(const char *n) { return std::strcmp(n, "BATTLE_COMMAND_INFO") == 0; }
bool IsAbility(const char *n) { return std::strcmp(n, "CHARA_ABILITY_CONFIG_INFO") == 0; }
bool IsItem(const char *n) {
    // ITEM_CONSUME / ITEM_EQUIPMENT / ITEM_SOUL / ITEM_CREATURE / ITEM_IMPORTANT（並びの印・番号順の表・装備の条件は除く）
    if (std::strncmp(n, "ITEM_", 5) != 0) return false;
    const size_t len = std::strlen(n);
    auto ends = [&](const char *s) { const size_t k = std::strlen(s); return len >= k && std::strcmp(n + len - k, s) == 0; };
    if (ends("_BEGIN") || ends("_END")) return false;
    return std::strcmp(n, "ITEM_INDEX") != 0 && std::strncmp(n, "ITEM_EQUIP_COND", 15) != 0;
}
// スキヤキの技: skill/skill_config の SKILL_CONFIG_INFO（番号, …, 3 番目が名前の番号）
bool IsSkillConfig(const char *n) { return std::strcmp(n, "SKILL_CONFIG_INFO") == 0; }
bool IsTechnic(const char *n) { return std::strcmp(n, "HACKSLASH_TECHNIC_INFO") == 0; }
// スキヤキのアイテム: 品物の表だけ（_REF_ の結び付けの表・装備の条件・フラグの表は除く）
bool IsItem3(const char *n) {
    static const char *const k[] = {"ITEM_CONSUME", "ITEM_CREATURE", "ITEM_EQUIPMENT", "ITEM_HACKSLASH_BATTLE", "ITEM_HACKSLASH_EQUIPMENT",
                                    "ITEM_HIDDEN_TREASURE", "ITEM_IMPORTANT", "ITEM_SOUL"};
    for (const char *s : k) if (std::strcmp(n, s) == 0) return true;
    return false;
}
} // namespace

bool JpNames::Resolve(FileStore &store, const char *textPath, std::vector<Link> &links, NameKind k, std::string &error) {
    std::sort(links.begin(), links.end(), [](const Link &a, const Link &b) { return a.nameId < b.nameId; });
    Bytes data;
    CfgBin cfg;
    if (!LoadFile(store, textPath, "日本語の文字の表", data, cfg, error)) return false;
    std::vector<E> &out = _e[int(k)];
    cfg.ForEach([&](const char *name, const CfgBin::Entry &e) {
        if (e.count < 6 || std::strcmp(name, "NOUN_INFO") != 0 || e.U32(1) != 0) return;   // 1 番目が 0 = 名前（ほかは複数形など）
        const uint32_t textId = e.U32(0);
        auto lo = std::lower_bound(links.begin(), links.end(), textId, [](const Link &l, uint32_t v) { return l.nameId < v; });
        if (lo == links.end() || lo->nameId != textId) return;
        size_t len = 0;
        const char *s = e.Str(5, len);
        if (!s || !len) return;
        const std::string jp = StripRuby(SjisToUtf8(s, len));
        if (jp.empty()) return;
        const uint32_t off = uint32_t(_pool.size());
        _pool += jp;
        _pool += '\0';
        for (; lo != links.end() && lo->nameId == textId; ++lo) out.push_back({lo->id, off});
    });
    // 同じ番号が 2 回あれば最初の名前
    std::stable_sort(out.begin(), out.end(), [](const E &a, const E &b) { return a.id < b.id; });
    out.erase(std::unique(out.begin(), out.end(), [](const E &a, const E &b) { return a.id == b.id; }), out.end());
    return true;
}

namespace {
template <class T> void AddAllT(std::vector<uint32_t> &v, const T *t, size_t n) {
    for (size_t i = 0; i < n; i++) v.push_back(t[i].id);
}
// 初代: フォルダの中で名前の頭が prefix の一番新しい版。文字の表は _ja の付いたものを先に
std::string Yw1File(FileStore &store, const char *dir, const char *prefix, const char *exclude = nullptr) {
    std::string best;
    for (const std::string &n : store.FilesIn(dir)) {
        if (n.compare(0, std::strlen(prefix), prefix) != 0 || (exclude && n.find(exclude) != std::string::npos)) continue;
        const bool ja = n.find("_ja") != std::string::npos, bestJa = best.find("_ja") != std::string::npos;
        if (best.empty() || (ja && !bestJa) || (ja == bestJa && n > best)) best = n;
    }
    return best.empty() ? std::string() : std::string(dir) + best;
}
} // namespace

bool JpNames::Load(FileStore &store, const GameView &v, std::string &error) {
    for (auto &e : _e) e.clear();
    _pool.clear();
    // 名前は実物で 37KB ほど・番号の表が 17KB ほど。先にまとめて取る（足りなければ英語名のまま）
    constexpr size_t kPool = 48 * 1024;
    if (!Room(kPool + 32 * 1024)) { error = "日本語の名前を読むメモリが足りません"; return false; }
    _pool.reserve(kPool);
    std::string errors;
    auto fail = [&](const char *what, const std::string &e) { errors += std::string(errors.empty() ? "" : "\n") + what + ": " + e; };
    const bool yw1 = v.game == GameKind::YW1, yw3 = v.game == GameKind::YW3;
    const std::vector<Yokai> &yokais = *v.yokais;

    // ファイルの場所（真打は決まった名前。初代は版の番号が付くので頭で探す）
    std::string charaText = kCharaText, skillText = kSkillText, abilityText = kAbilityText, itemText = kItemText;
    std::string command = kCommand, ability = kAbility, itemConfig = kItemConfig;
    if (yw1) {
        charaText = Yw1File(store, "data/res/text/", "chara_text");
        skillText = Yw1File(store, "data/res/text/", "skill_text");
        abilityText = Yw1File(store, "data/res/text/", "chara_ability_text");
        itemText = Yw1File(store, "data/res/text/", "item_text");
        command = Yw1File(store, "data/res/battle/", "battle_command", "config");
        ability = Yw1File(store, "data/res/character/", "chara_ability");
        itemConfig = Yw1File(store, "data/res/item/", "item_config");
    }
    std::string btTechnic, btTechnicText, btAbility, btAbilityText;
    if (yw3) {
        charaText = Yw1File(store, "data/res/text/", "chara_text");
        skillText = Yw1File(store, "data/res/text/", "skill_text");
        abilityText = Yw1File(store, "data/res/text/", "chara_ability_text");
        itemText = Yw1File(store, "data/res/text/", "item_text");
        command = Yw1File(store, "data/res/skill/", "skill_config");
        ability = Yw1File(store, "data/res/skill/", "chara_ability");
        itemConfig = Yw1File(store, "data/res/item/", "item_config");
        btTechnic = Yw1File(store, "data/res/hackslash/", "hackslash_technic", "menu");
        btTechnicText = Yw1File(store, "data/res/text/hackslash/", "hackslash_technic_text");
        btAbility = Yw1File(store, "data/res/hackslash/", "hackslash_chara_ability");
        btAbilityText = Yw1File(store, "data/res/text/hackslash/", "hackslash_chara_ability_text");
    }
    auto missing = [](const std::string &p) { return p.empty() ? "のファイルが fa にありません" : ""; };

    // 妖怪: 名前の番号は chara_base から読んである
    {
        std::vector<Link> links;
        for (const Yokai &y : yokais) if (y.nameId) links.push_back({y.nameId, y.paramId});
        std::string e;
        if (charaText.empty()) fail("妖怪", std::string("名前の文字の表") + missing(charaText));
        else if (!Resolve(store, charaText.c_str(), links, NameKind::Yokai, e)) fail("妖怪", e);
    }
    // 技・スキル・アイテム: 英語名の表にある番号と、妖怪が今持っている番号（初代のアイテムは全部）
    struct Part { NameKind kind; const char *what; const std::string *config, *text; bool (*fit)(const char *); size_t col; };
    const Part parts[] = {
        {NameKind::Command, "技", &command, &skillText, yw3 ? IsSkillConfig : IsCommand, size_t(yw3 ? 3 : 1)},
        {NameKind::Skill, "スキル", &ability, &abilityText, IsAbility, 1},
        {NameKind::Item, "アイテム", &itemConfig, &itemText, yw3 ? IsItem3 : IsItem, 1},
        {NameKind::BtCommand, "バスターズT の技", &btTechnic, &btTechnicText, IsTechnic, 1},
        {NameKind::BtSkill, "バスターズT のスキル", &btAbility, &btAbilityText, IsAbility, 1},
    };
    for (const Part &p : parts) {
        const bool bt = p.kind == NameKind::BtCommand || p.kind == NameKind::BtSkill;
        if (bt && !yw3) continue;
        if (p.config->empty() || p.text->empty()) { fail(p.what, "表のファイルが fa にありません"); continue; }
        std::vector<uint32_t> wanted;
        bool all = false;
        switch (p.kind) {
        case NameKind::Command:
            if (yw1 || yw3) {
                const ykw::GameTables &t = yw3 ? ykw::kYW3 : ykw::kYW1;
                AddAllT(wanted, t.attacks, t.attacksCount);
                AddAllT(wanted, t.techniques, t.techniquesCount);
                AddAllT(wanted, t.inspirits, t.inspiritsCount);
                AddAllT(wanted, t.soultimates, t.soultimatesCount);
            } else {
                AddAll(wanted, yw2::kAttacks, yw2::kAttacksCount);
                AddAll(wanted, yw2::kTechniques, yw2::kTechniquesCount);
                AddAll(wanted, yw2::kInspirits, yw2::kInspiritsCount);
                AddAll(wanted, yw2::kSoultimates, yw2::kSoultimatesCount);
            }
            for (const Yokai &y : yokais) { wanted.push_back(y.attack); wanted.push_back(y.technique); wanted.push_back(y.inspirit); wanted.push_back(y.soultimate); }
            break;
        case NameKind::Skill:
            if (yw1 || yw3) { const ykw::GameTables &t = yw3 ? ykw::kYW3 : ykw::kYW1; AddAllT(wanted, t.skills, t.skillsCount); }
            else AddAll(wanted, yw2::kSkills, yw2::kSkillsCount);
            for (const Yokai &y : yokais) wanted.push_back(y.skill);
            break;
        case NameKind::BtCommand:
            AddAllT(wanted, ykw::kYW3.btAttacks, ykw::kYW3.btAttacksCount);
            AddAllT(wanted, ykw::kYW3.btSoultimates, ykw::kYW3.btSoultimatesCount);
            if (v.btIds) wanted.insert(wanted.end(), v.btIds->begin(), v.btIds->end());
            break;
        case NameKind::BtSkill:
            AddAllT(wanted, ykw::kYW3.btSkills, ykw::kYW3.btSkillsCount);
            if (v.btIds) wanted.insert(wanted.end(), v.btIds->begin(), v.btIds->end());
            break;
        default:
            all = yw1 || yw3;
            if (!all) AddAll(wanted, yw2::kItems, yw2::kItemsCount);
            for (const Yokai &y : yokais) { wanted.push_back(y.drop[0]); wanted.push_back(y.drop[1]); }
            if (v.fusions) for (const Fusion &f : *v.fusions) if (f.materialIsItem) wanted.push_back(f.material);
            break;
        }
        SortUnique(wanted);
        std::vector<uint32_t> ids, nameIds;
        std::string e;
        if (!ReadLinks(store, p.config->c_str(), p.what, all ? std::vector<uint32_t>() : wanted, p.fit, ids, nameIds, e, p.col)) { fail(p.what, e); continue; }
        std::vector<uint32_t>().swap(wanted);
        std::vector<Link> links(ids.size());
        for (size_t i = 0; i < ids.size(); i++) links[i] = {nameIds[i], ids[i]};
        std::vector<uint32_t>().swap(ids);
        std::vector<uint32_t>().swap(nameIds);
        if (!Resolve(store, p.text->c_str(), links, p.kind, e)) fail(p.what, e);
    }
    _pool.shrink_to_fit();
    error = errors;
    return errors.empty();
}

const char *JpNames::Find(NameKind k, uint32_t id) const {
    const std::vector<E> &v = _e[int(k)];
    auto it = std::lower_bound(v.begin(), v.end(), id, [](const E &a, uint32_t b) { return a.id < b; });
    return it != v.end() && it->id == id ? _pool.c_str() + it->off : nullptr;
}

std::string JpNames::Summary() const {
    char buf[192];
    std::snprintf(buf, sizeof buf, "日本語名: 妖怪 %u / 技 %u / スキル %u / アイテム %u", unsigned(Count(NameKind::Yokai)),
                  unsigned(Count(NameKind::Command)), unsigned(Count(NameKind::Skill)), unsigned(Count(NameKind::Item)));
    if (Count(NameKind::BtCommand) || Count(NameKind::BtSkill)) {
        const size_t n = std::strlen(buf);
        std::snprintf(buf + n, sizeof buf - n, " / バスターズT %u", unsigned(Count(NameKind::BtCommand) + Count(NameKind::BtSkill)));
    }
    return buf;
}

std::string DisplayName(const JpNames *names, NameKind k, const yw2::IdName *t, size_t n, uint32_t id) {
    if (names) if (const char *s = names->Find(k, id)) return s;
    if (const char *s = Find(t, n, id)) return s;
    return Hex(id);
}

std::string YokaiDisplayName(const JpNames *names, uint32_t paramId) {
    if (names) if (const char *s = names->Find(NameKind::Yokai, paramId)) return s;
    if (const char *s = Find(yw2::kYokaiScoutable, yw2::kYokaiScoutableCount, paramId)) return s;
    if (const char *s = Find(yw2::kYokaiStatic, yw2::kYokaiStaticCount, paramId)) return s;
    if (const char *s = Find(yw2::kYokaiBoss, yw2::kYokaiBossCount, paramId)) return s;
    return Hex(paramId);
}
namespace {
const char *Yw1English(NameKind k, uint32_t id) {
    const ykw::GameTables &t = ykw::kYW1;
    auto in = [&](const ykw::IdName *a, size_t n) -> const char * {
        for (size_t i = 0; i < n; i++) if (a[i].id == id) return a[i].name;
        return nullptr;
    };
    switch (k) {
    case NameKind::Command: {
        const char *s = in(t.attacks, t.attacksCount);
        if (!s) s = in(t.techniques, t.techniquesCount);
        if (!s) s = in(t.inspirits, t.inspiritsCount);
        if (!s) s = in(t.soultimates, t.soultimatesCount);
        return s;
    }
    case NameKind::Skill: return in(t.skills, t.skillsCount);
    case NameKind::Yokai: return in(t.statics, t.staticsCount);
    default: return nullptr;
    }
}
const char *Yw2English(NameKind k, uint32_t id) {
    switch (k) {
    case NameKind::Command: {
        const char *s = Find(yw2::kAttacks, yw2::kAttacksCount, id);
        if (!s) s = Find(yw2::kTechniques, yw2::kTechniquesCount, id);
        if (!s) s = Find(yw2::kInspirits, yw2::kInspiritsCount, id);
        if (!s) s = Find(yw2::kSoultimates, yw2::kSoultimatesCount, id);
        return s;
    }
    case NameKind::Skill: return Find(yw2::kSkills, yw2::kSkillsCount, id);
    case NameKind::Item: return Find(yw2::kItems, yw2::kItemsCount, id);
    default: return nullptr;
    }
}
} // namespace

std::string NameFor(const JpNames *names, GameKind game, NameKind k, uint32_t id) {
    if (id == 0) return "なし";
    if (k == NameKind::Yokai) return YokaiNameFor(names, game, id);
    if (names) if (const char *s = names->Find(k, id)) return s;
    if (game != GameKind::YW3) if (const char *s = game == GameKind::YW1 ? Yw1English(k, id) : Yw2English(k, id)) return s;
    return Hex(id);
}

std::string YokaiNameFor(const JpNames *names, GameKind game, uint32_t paramId) {
    if (game == GameKind::YW2) return YokaiDisplayName(names, paramId);
    if (names) if (const char *s = names->Find(NameKind::Yokai, paramId)) return s;
    if (game == GameKind::YW1) if (const char *s = Yw1English(NameKind::Yokai, paramId)) return s;
    return Hex(paramId);
}
} // namespace rnd
