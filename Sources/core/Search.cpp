#include "Search.hpp"

#include <cstdio>
#include <cstdlib>
#include "JpNames.hpp"
#include "Yw2Tables.hpp"
#include "Yw1Randomizer.hpp"
#include "Yw3Randomizer.hpp"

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
} // namespace

const char *TribeName(int tribe) {
    // 元の exe の並び（Untribe, Brave, Mysterious, Tough, Charming, Heartful, Shady, Eerie, Slippery, Wicked, Boss）
    static const char *const kJa[] = {"なし", "イサマシ", "フシギ", "ゴーケツ", "プリチー", "ポカポカ", "ウスラカゲ", "ブキミー", "ニョロロン", "かいま", "ボス", "エンマ", "ハグレ"};
    if (tribe >= 0 && tribe < 13) return kJa[tribe];
    if (tribe >= 0 && size_t(tribe) < yw2::kTribesCount) return yw2::kTribes[tribe];
    return "?";
}

char RankLetter(int rank) { return "EDCBAS"[rank >= 0 && rank < 6 ? rank : 0]; }

const char *FieldName(Field f) {
    switch (f) {
    case Field::Skill: return "スキル";
    case Field::Attack: return "こうげき";
    case Field::Technique: return "妖術";
    case Field::Inspirit: return "とりつき";
    case Field::Soultimate: return "ひっさつ";
    default: return "?";
    }
}

const std::string &FieldValue(const YokaiInfo &y, Field f) {
    switch (f) {
    case Field::Skill: return y.skill;
    case Field::Attack: return y.attack;
    case Field::Technique: return y.technique;
    case Field::Inspirit: return y.inspirit;
    default: return y.soultimate;
    }
}

Rarity RarityOf(const YokaiInfo &y) { return y.legendary ? Rarity::Legend : y.rare ? Rarity::Rare : Rarity::Normal; }

const char *RarityName(Rarity r) {
    switch (r) {
    case Rarity::Normal: return "ノーマル";
    case Rarity::Rare: return "レア";
    case Rarity::Legend: return "レジェンド";
    default: return "どれでも";
    }
}

void ForEachYokaiInfo(const GameView &v, const std::function<void(const YokaiInfo &)> &fn) {
    // 名前は日本語（SetNames。読めなかった物は英語名）。0 は「なし」
    auto YokaiName = [&](uint32_t id) { return YokaiNameFor(v.names, v.game, id); };
    auto Name = [&](NameKind k, uint32_t id) { return NameFor(v.names, v.game, k, id); };
    for (const Yokai &y : *v.yokais) {
        // スカウトできる妖怪・固定の妖怪・レジェンド（ボスは出さない）。
        // ロックしたレジェンドは fa の表では固定と同じ形。生成の時（メモリ上）はレジェンドの印だけなので、ここで同じに扱う
        if (!y.isScoutable && !y.isStatic && !y.isLegendary) continue;
        YokaiInfo i;
        i.name = YokaiName(y.paramId);
        // 初代の種族 9 はボス（真打の並びでは 10）
        // スキヤキは 10 エンマ・11 ハグレ・12 ボス（ここの並びでは 11・12・10）
        i.tribe = v.game == GameKind::YW1 && y.tribe == 9 ? 10 : y.tribe;
        if (v.game == GameKind::YW3) i.tribe = y.tribe == 12 ? 10 : y.tribe == 10 ? 11 : y.tribe == 11 ? 12 : y.tribe;
        i.rank = y.rank;
        i.rare = y.isRare;
        i.legendary = y.isLegendary;
        i.scoutable = y.isScoutable;
        for (int s = 0; s < 5; s++) { i.minStat[s] = y.minStat[s]; i.maxStat[s] = y.maxStat[s]; }
        i.attack = Name(NameKind::Command, y.attack);
        i.technique = Name(NameKind::Command, y.technique);
        i.inspirit = Name(NameKind::Command, y.inspirit);
        i.soultimate = Name(NameKind::Command, y.soultimate);
        i.skill = Name(NameKind::Skill, y.skill);
        for (int d = 0; d < 2; d++) i.drop[d] = Name(NameKind::Item, y.drop[d]);
        if (v.evolutions)
            for (const Evolution &e : *v.evolutions) {
                if (!e.base) continue;
                if (e.base == y.paramId) i.evolveTo.push_back(YokaiName(e.evolveTo) + "（Lv " + std::to_string(e.level) + "）");
                if (e.evolveTo == y.paramId) i.evolveFrom.push_back(YokaiName(e.base) + "（Lv " + std::to_string(e.level) + "）");
            }
        if (v.fusions)
            for (const Fusion &f : *v.fusions) {
                if (f.baseIsItem || f.evolveToIsItem) continue;
                const std::string mat = f.materialIsItem ? Name(NameKind::Item, f.material) : YokaiName(f.material);
                const bool involved = f.base == y.paramId || f.evolveTo == y.paramId || (!f.materialIsItem && f.material == y.paramId);
                if (involved) i.fusion.push_back(YokaiName(f.base) + " + " + mat + " → " + YokaiName(f.evolveTo));
            }
        fn(i);
    }
}

namespace {
// 表を読むだけのランダマイザー（ゲームごと）で、日本語の名前を付けて fn に渡す。jp: 日本語の名前を全部読めたか
bool WithLoaded(FileStore &store, GameKind game, std::string &error, const std::function<void(const GameView &, bool jp)> &fn) {
    Options none;
    JpNames names;
    std::string e;
    if (game == GameKind::YW1) {
        Yw1Randomizer r(store, none);
        if (!r.LoadOnly(error)) return false;
        store.DropCache();   // 妖怪の表は r に写してあるので、名前を読む前にメモリを空ける
        const bool jp = names.Load(store, r.View(), e);   // 読めなかった物は英語名
        r.SetNames(&names);
        fn(r.View(), jp);
        return true;
    }
    if (game == GameKind::YW3) {
        Yw3Randomizer r(store, none);
        if (!r.LoadOnly(error)) return false;
        store.DropCache();
        const bool jp = names.Load(store, r.View(), e);
        r.SetNames(&names);
        fn(r.View(), jp);
        return true;
    }
    Yw2Randomizer r(store, none);
    if (!r.LoadOnly(error)) return false;
    store.DropCache();
    const bool jp = names.Load(store, r, e);
    r.SetNames(&names);
    fn(r.View(), jp);
    return true;
}
} // namespace

bool LoadYokaiInfo(FileStore &store, std::vector<YokaiInfo> &out, std::string &error, GameKind game) {
    out.clear();
    if (!WithLoaded(store, game, error, [&](const GameView &v, bool) { ForEachYokaiInfo(v, [&](const YokaiInfo &i) { out.push_back(i); }); })) return false;
    if (out.empty()) { error = "妖怪が見つかりません"; return false; }
    return true;
}

// ---------------------------------------------------------------------------
// 検索用ファイル: 1 行目 "YW2SEARCH2\t鍵"、2 行目から 1 体 1 行（タブ区切り。並びの中は \x1F 区切り）
// ---------------------------------------------------------------------------
namespace {
const char kIndexMagic[] = "YW2SEARCH2";   // 2: 名前を日本語に（1 の英語のファイルは作り直す）
std::string Clean(const std::string &s) {
    std::string o;
    for (char c : s) o += (c == '\t' || c == '\n' || c == '\r' || c == '\x1F') ? ' ' : c;
    return o;
}
std::string JoinList(const std::vector<std::string> &v) {
    std::string o;
    for (size_t i = 0; i < v.size(); i++) { if (i) o += '\x1F'; o += Clean(v[i]); }
    return o;
}
std::vector<std::string> Split(const std::string &s, char sep) {
    std::vector<std::string> v;
    size_t p = 0;
    for (;;) {
        const size_t e = s.find(sep, p);
        v.push_back(s.substr(p, e == std::string::npos ? std::string::npos : e - p));
        if (e == std::string::npos) break;
        p = e + 1;
    }
    return v;
}
constexpr size_t kFields = 23;
} // namespace

std::string IndexLine(const YokaiInfo &y) {
    std::string o = Clean(y.name);
    auto num = [&](long v) { o += '\t'; o += std::to_string(v); };
    auto str = [&](const std::string &v) { o += '\t'; o += Clean(v); };
    num(y.tribe); num(y.rank); num(y.rare); num(y.legendary); num(y.scoutable);
    for (int s = 0; s < 5; s++) { num(y.minStat[s]); num(y.maxStat[s]); }
    str(y.attack); str(y.technique); str(y.inspirit); str(y.soultimate); str(y.skill); str(y.drop[0]); str(y.drop[1]);
    o += '\t'; o += JoinList(y.evolveTo);
    o += '\t'; o += JoinList(y.evolveFrom);
    o += '\t'; o += JoinList(y.fusion);
    return o + "\n";
}

bool ParseIndexLine(const std::string &line, YokaiInfo &y) {
    const std::vector<std::string> f = Split(line, '\t');
    if (f.size() != kFields + 3) return false;
    y = YokaiInfo();
    size_t k = 0;
    y.name = f[k++];
    auto num = [&]() { return int(std::strtol(f[k++].c_str(), nullptr, 10)); };
    y.tribe = num(); y.rank = num(); y.rare = num() != 0; y.legendary = num() != 0; y.scoutable = num() != 0;
    for (int s = 0; s < 5; s++) { y.minStat[s] = num(); y.maxStat[s] = num(); }
    y.attack = f[k++]; y.technique = f[k++]; y.inspirit = f[k++]; y.soultimate = f[k++]; y.skill = f[k++];
    y.drop[0] = f[k++]; y.drop[1] = f[k++];
    for (auto *v : {&y.evolveTo, &y.evolveFrom, &y.fusion}) {
        const std::string &s = f[k++];
        v->clear();
        if (!s.empty()) *v = Split(s, '\x1F');
    }
    return true;
}

bool WriteIndex(const GameView &v, const std::string &key, Sink &out, size_t &count) {
    count = 0;
    const std::string head = std::string(kIndexMagic) + "\t" + Clean(key) + "\n";
    bool ok = out.Write(head.data(), head.size());
    ForEachYokaiInfo(v, [&](const YokaiInfo &y) {
        if (!ok) return;
        const std::string l = IndexLine(y);
        ok = out.Write(l.data(), l.size());
        count++;
    });
    return ok;
}

bool BuildIndex(FileStore &store, const std::string &key, Sink &out, size_t &count, std::string &error, GameKind game) {
    bool ok = true;
    // 日本語の名前が読めなかった時は、鍵を変えておく（次の検索で作り直す）
    if (!WithLoaded(store, game, error, [&](const GameView &v, bool jp) { ok = WriteIndex(v, jp ? key : key + " names=en", out, count); })) return false;
    if (!ok) { error = "検索用ファイルを書けません"; return false; }
    if (count == 0) { error = "妖怪が見つかりません"; return false; }
    return true;
}

bool IndexReader::Open(std::string &key) {
    _size = _src.Size();
    std::string first;
    uint64_t next = 0;
    if (!Line(0, first, next)) return false;
    const size_t tab = first.find('\t');
    if (tab == std::string::npos || first.compare(0, tab, kIndexMagic) != 0) return false;
    key = first.substr(tab + 1);
    _start = next;
    return true;
}

bool IndexReader::Line(uint64_t at, std::string &line, uint64_t &next) {
    line.clear();
    uint64_t p = at;
    while (p < _size) {
        if (p < _bufAt || p >= _bufAt + _bufLen) {
            _bufAt = p;
            _bufLen = size_t(_size - p < sizeof _buf ? _size - p : sizeof _buf);
            if (!_src.Read(p, _buf, _bufLen)) { _bufLen = 0; return false; }
        }
        const char c = char(_buf[p - _bufAt]);
        p++;
        if (c == '\n') { next = p; return true; }
        if (c != '\r') line += c;
        if (line.size() > 64 * 1024) return false;
    }
    next = p;
    return !line.empty();
}

bool IndexReader::ForEach(const std::function<bool(const YokaiInfo &, uint64_t)> &fn) {
    std::string l;
    YokaiInfo y;
    for (uint64_t at = _start, next = 0; at < _size; at = next) {
        if (!Line(at, l, next)) return false;
        if (l.empty()) continue;
        if (!ParseIndexLine(l, y)) return false;
        if (!fn(y, at)) break;
    }
    return true;
}

bool IndexReader::ReadAt(uint64_t at, YokaiInfo &y) {
    std::string l;
    uint64_t next = 0;
    return Line(at, l, next) && ParseIndexLine(l, y);
}

bool Matches(const YokaiInfo &y, const Query &q) {
    if (q.tribe >= 0 && y.tribe != q.tribe) return false;
    if (q.rank >= 0 && y.rank != q.rank) return false;
    if (q.rarity != Rarity::Any && RarityOf(y) != q.rarity) return false;
    for (int f = 0; f < int(Field::Count); f++)
        if (!q.value[f].empty() && FieldValue(y, Field(f)) != q.value[f]) return false;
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
    if (q.rarity != Rarity::Any) add(RarityName(q.rarity));
    for (int f = 0; f < int(Field::Count); f++)
        if (!q.value[f].empty()) add(std::string(FieldName(Field(f))) + " " + q.value[f]);
    return s.empty() ? "条件なし（全部）" : s;
}

} // namespace rnd
