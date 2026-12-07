#include "JpNames.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include "CfgBin.hpp"
#include "Sjis.hpp"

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
               bool (*fit)(const char *), std::vector<uint32_t> &ids, std::vector<uint32_t> &nameIds, std::string &error) {
    Bytes data;
    CfgBin cfg;
    if (!LoadFile(store, path, what, data, cfg, error)) return false;
    cfg.ForEach([&](const char *name, const CfgBin::Entry &e) {
        if (e.count < 2 || !fit(name) || e.TypeOf(0) != CfgBin::Int || e.TypeOf(1) != CfgBin::Int) return;
        const uint32_t id = e.U32(0), nameId = e.U32(1);
        if (nameId == 0 || !Has(wanted, id)) return;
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

bool JpNames::Load(FileStore &store, const Yw2Randomizer &r, std::string &error) {
    for (auto &v : _e) v.clear();
    _pool.clear();
    // 名前は実物で 37KB ほど・番号の表が 17KB ほど。先にまとめて取る（足りなければ英語名のまま）
    constexpr size_t kPool = 48 * 1024;
    if (!Room(kPool + 32 * 1024)) { error = "日本語の名前を読むメモリが足りません"; return false; }
    _pool.reserve(kPool);
    std::string errors;
    auto fail = [&](const char *what, const std::string &e) { errors += std::string(errors.empty() ? "" : "\n") + what + ": " + e; };

    // 妖怪: 名前の番号は chara_base から読んである
    {
        std::vector<Link> links;
        for (const Yokai &y : r.Yokais()) if (y.nameId) links.push_back({y.nameId, y.paramId});
        std::string e;
        if (!Resolve(store, kCharaText, links, NameKind::Yokai, e)) fail("妖怪", e);
    }
    // 技・スキル・アイテム: 元の exe の表の番号と、妖怪が今持っている番号
    struct Part { NameKind kind; const char *what, *config, *text; bool (*fit)(const char *); };
    const Part parts[] = {
        {NameKind::Command, "技", kCommand, kSkillText, IsCommand},
        {NameKind::Skill, "スキル", kAbility, kAbilityText, IsAbility},
        {NameKind::Item, "アイテム", kItemConfig, kItemText, IsItem},
    };
    for (const Part &p : parts) {
        std::vector<uint32_t> wanted;
        switch (p.kind) {
        case NameKind::Command:
            AddAll(wanted, yw2::kAttacks, yw2::kAttacksCount);
            AddAll(wanted, yw2::kTechniques, yw2::kTechniquesCount);
            AddAll(wanted, yw2::kInspirits, yw2::kInspiritsCount);
            AddAll(wanted, yw2::kSoultimates, yw2::kSoultimatesCount);
            for (const Yokai &y : r.Yokais()) { wanted.push_back(y.attack); wanted.push_back(y.technique); wanted.push_back(y.inspirit); wanted.push_back(y.soultimate); }
            break;
        case NameKind::Skill:
            AddAll(wanted, yw2::kSkills, yw2::kSkillsCount);
            for (const Yokai &y : r.Yokais()) wanted.push_back(y.skill);
            break;
        default:
            AddAll(wanted, yw2::kItems, yw2::kItemsCount);
            for (const Yokai &y : r.Yokais()) { wanted.push_back(y.drop[0]); wanted.push_back(y.drop[1]); }
            for (const Fusion &f : r.Fusions()) if (f.materialIsItem) wanted.push_back(f.material);
            break;
        }
        SortUnique(wanted);
        std::vector<uint32_t> ids, nameIds;
        std::string e;
        if (!ReadLinks(store, p.config, p.what, wanted, p.fit, ids, nameIds, e)) { fail(p.what, e); continue; }
        std::vector<uint32_t>().swap(wanted);
        std::vector<Link> links(ids.size());
        for (size_t i = 0; i < ids.size(); i++) links[i] = {nameIds[i], ids[i]};
        std::vector<uint32_t>().swap(ids);
        std::vector<uint32_t>().swap(nameIds);
        if (!Resolve(store, p.text, links, p.kind, e)) fail(p.what, e);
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
    char buf[128];
    std::snprintf(buf, sizeof buf, "日本語名: 妖怪 %u / 技 %u / スキル %u / アイテム %u", unsigned(Count(NameKind::Yokai)),
                  unsigned(Count(NameKind::Command)), unsigned(Count(NameKind::Skill)), unsigned(Count(NameKind::Item)));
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
} // namespace rnd
