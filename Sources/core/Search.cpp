#include "Search.hpp"

#include <cstdio>
#include "Yw2Tables.hpp"

namespace rnd {
namespace {
const char *Find(const yw2::IdName *t, size_t n, uint32_t id) {
    for (size_t i = 0; i < n; i++) if (t[i].id == id) return t[i].name;
    return nullptr;
}
std::string Hex(uint32_t id) {
    char b[16];
    std::snprintf(b, sizeof b, "0x%08X", unsigned(id));
    return b;
}
std::string Name(const yw2::IdName *t, size_t n, uint32_t id) {
    if (id == 0) return "なし";
    const char *s = Find(t, n, id);
    return s ? s : Hex(id);
}
std::string YokaiName(uint32_t id) {
    if (const char *s = Find(yw2::kYokaiScoutable, yw2::kYokaiScoutableCount, id)) return s;
    if (const char *s = Find(yw2::kYokaiStatic, yw2::kYokaiStaticCount, id)) return s;
    if (const char *s = Find(yw2::kYokaiBoss, yw2::kYokaiBossCount, id)) return s;
    return Hex(id);
}
std::string Lower(std::string s) {
    for (char &c : s) if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
    return s;
}
bool Contains(const std::string &hay, const std::string &needleLower) { return Lower(hay).find(needleLower) != std::string::npos; }
} // namespace

const char *TribeName(int tribe) {
    // 元の exe の並び（Untribe, Brave, Mysterious, Tough, Charming, Heartful, Shady, Eerie, Slippery, Wicked, Boss）
    static const char *const kJa[] = {"なし", "イサマシ", "フシギ", "ゴーケツ", "プリチー", "ポカポカ", "ウスラカゲ", "ブキミー", "ニョロロン"};
    if (tribe >= 0 && tribe < 9) return kJa[tribe];
    if (tribe >= 0 && size_t(tribe) < yw2::kTribesCount) return yw2::kTribes[tribe];
    return "?";
}

char RankLetter(int rank) { return "EDCBAS"[rank >= 0 && rank < 6 ? rank : 0]; }

const char *FieldName(Field f) {
    switch (f) {
    case Field::All: return "全部";
    case Field::Name: return "名前";
    case Field::Attack: return "こうげき";
    case Field::Technique: return "妖術";
    case Field::Inspirit: return "とりつき";
    case Field::Soultimate: return "ひっさつ";
    case Field::Skill: return "スキル";
    case Field::Drop: return "ドロップ";
    case Field::Evolution: return "進化・合体";
    default: return "?";
    }
}

bool LoadYokaiInfo(FileStore &store, std::vector<YokaiInfo> &out, std::string &error) {
    out.clear();
    Options none;
    Yw2Randomizer r(store, none);
    if (!r.LoadOnly(error)) return false;
    for (const Yokai &y : r.Yokais()) {
        // スカウトできる妖怪・固定の妖怪（ボスは出さない）。ロックしたレジェンドも表では固定と同じ形なので出る
        if (!y.isScoutable && !y.isStatic) continue;
        YokaiInfo i;
        i.name = YokaiName(y.paramId);
        i.tribe = y.tribe;
        i.rank = y.rank;
        i.rare = y.isRare;
        i.legendary = y.isLegendary;
        i.scoutable = y.isScoutable;
        for (int s = 0; s < 5; s++) { i.minStat[s] = y.minStat[s]; i.maxStat[s] = y.maxStat[s]; }
        i.attack = Name(yw2::kAttacks, yw2::kAttacksCount, y.attack);
        i.technique = Name(yw2::kTechniques, yw2::kTechniquesCount, y.technique);
        i.inspirit = Name(yw2::kInspirits, yw2::kInspiritsCount, y.inspirit);
        i.soultimate = Name(yw2::kSoultimates, yw2::kSoultimatesCount, y.soultimate);
        i.skill = Name(yw2::kSkills, yw2::kSkillsCount, y.skill);
        for (int d = 0; d < 2; d++) i.drop[d] = Name(yw2::kItems, yw2::kItemsCount, y.drop[d]);
        for (const Evolution &e : r.Evolutions()) {
            if (!e.base) continue;
            if (e.base == y.paramId) i.evolveTo.push_back(YokaiName(e.evolveTo) + "（Lv " + std::to_string(e.level) + "）");
            if (e.evolveTo == y.paramId) i.evolveFrom.push_back(YokaiName(e.base) + "（Lv " + std::to_string(e.level) + "）");
        }
        for (const Fusion &f : r.Fusions()) {
            if (f.baseIsItem || f.evolveToIsItem) continue;
            const std::string mat = f.materialIsItem ? Name(yw2::kItems, yw2::kItemsCount, f.material) : YokaiName(f.material);
            const bool involved = f.base == y.paramId || f.evolveTo == y.paramId || (!f.materialIsItem && f.material == y.paramId);
            if (involved) i.fusion.push_back(YokaiName(f.base) + " + " + mat + " → " + YokaiName(f.evolveTo));
        }
        out.push_back(i);
    }
    if (out.empty()) { error = "妖怪が見つかりません"; return false; }
    return true;
}

bool Matches(const YokaiInfo &y, const Query &q) {
    if (q.tribe >= 0 && y.tribe != q.tribe) return false;
    if (q.rank >= 0 && y.rank != q.rank) return false;
    if (q.rare >= 0 && y.rare != (q.rare == 1)) return false;
    if (q.legendary >= 0 && y.legendary != (q.legendary == 1)) return false;
    // 空白で区切った言葉を全部含むもの
    const std::string text = Lower(q.text);
    size_t p = 0;
    while (p < text.size()) {
        while (p < text.size() && text[p] == ' ') p++;
        size_t e = p;
        while (e < text.size() && text[e] != ' ') e++;
        if (e == p) break;
        const std::string word = text.substr(p, e - p);
        p = e;
        auto in = [&](Field f) {
            switch (f) {
            case Field::Name: return Contains(y.name, word);
            case Field::Attack: return Contains(y.attack, word);
            case Field::Technique: return Contains(y.technique, word);
            case Field::Inspirit: return Contains(y.inspirit, word);
            case Field::Soultimate: return Contains(y.soultimate, word);
            case Field::Skill: return Contains(y.skill, word);
            case Field::Drop: return Contains(y.drop[0], word) || Contains(y.drop[1], word);
            case Field::Evolution: {
                for (const auto *v : {&y.evolveTo, &y.evolveFrom, &y.fusion})
                    for (const std::string &s : *v) if (Contains(s, word)) return true;
                return false;
            }
            default: return false;
            }
        };
        bool hit = false;
        if (q.field == Field::All) {
            for (int f = int(Field::Name); f < int(Field::Count) && !hit; f++) hit = in(Field(f));
        } else {
            hit = in(q.field);
        }
        if (!hit) return false;
    }
    return true;
}

std::string Summary(const YokaiInfo &y) {
    std::string s = y.name + "  " + TribeName(y.tribe) + " " + RankLetter(y.rank);
    if (y.rare) s += " レア";
    if (y.legendary) s += " レジェンド";
    if (!y.scoutable && !y.legendary) s += "（固定）";
    return s;
}

std::string Detail(const YokaiInfo &y) {
    char buf[256];
    std::string s = std::string("種族 ") + TribeName(y.tribe) + " / ランク " + RankLetter(y.rank);
    if (y.rare) s += " / レア";
    if (y.legendary) s += " / レジェンド";
    if (!y.scoutable) s += y.legendary ? " / スカウトできない（封印など）" : " / 固定の妖怪（スカウトできない）";
    std::snprintf(buf, sizeof buf, "\nHP %d-%d  力 %d-%d  妖 %d-%d\n守 %d-%d  速 %d-%d", y.minStat[0], y.maxStat[0], y.minStat[1], y.maxStat[1],
                  y.minStat[2], y.maxStat[2], y.minStat[3], y.maxStat[3], y.minStat[4], y.maxStat[4]);
    s += buf;
    s += "\nこうげき: " + y.attack + "\n妖術: " + y.technique + "\nとりつき: " + y.inspirit + "\nひっさつ: " + y.soultimate;
    s += "\nスキル: " + y.skill + "\nドロップ: " + y.drop[0] + ", " + y.drop[1];
    for (const std::string &e : y.evolveTo) s += "\n進化 → " + e;
    for (const std::string &e : y.evolveFrom) s += "\n進化元 ← " + e;
    for (const std::string &f : y.fusion) s += "\n合体: " + f;
    return s;
}

std::string Describe(const Query &q) {
    std::string s;
    auto add = [&](const std::string &t) { s += (s.empty() ? "" : " / ") + t; };
    if (q.tribe >= 0) add(std::string("種族 ") + TribeName(q.tribe));
    if (q.rank >= 0) add(std::string("ランク ") + RankLetter(q.rank));
    if (q.rare >= 0) add(q.rare ? "レア" : "レア以外");
    if (q.legendary >= 0) add(q.legendary ? "レジェンド" : "レジェンド以外");
    if (!q.text.empty()) add(std::string(FieldName(q.field)) + "「" + q.text + "」");
    return s.empty() ? "条件なし（全部）" : s;
}

} // namespace rnd
