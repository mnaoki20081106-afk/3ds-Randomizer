// PC 用テスト: 日本語入力の中身（JpIme）。本物の変換辞書 dict/kanji-list.txt を使う
#include <cstdio>
#include <algorithm>
#include <cstring>
#include <fstream>
#include <sstream>
#include "JpIme.hpp"

using namespace JpIme;
#define CHECK(c) do { if (!(c)) { std::printf("NG: %s (line %d)\n", #c, __LINE__); return 1; } } while (0)

struct MemReader : Reader {
    std::string s;
    unsigned reads = 0;
    unsigned Size(void) override { return unsigned(s.size()); }
    unsigned ReadAt(unsigned off, char *buf, unsigned len) override {
        reads++;
        if (off >= s.size()) return 0;
        if (len > s.size() - off) len = unsigned(s.size() - off);
        std::memcpy(buf, s.data() + off, len);
        return len;
    }
};

static U32 u(const char *s) { return Decode(s); }
static bool Has(const std::vector<Cand> &v, const char *w) {
    for (const Cand &c : v) if (c.text == u(w)) return true;
    return false;
}
static int IndexOf(const std::vector<Cand> &v, const char *w) {
    for (size_t i = 0; i < v.size(); i++) if (v[i].text == u(w)) return int(i);
    return -1;
}

int main(int, char **argv) {
    MemReader dict;
    {
        std::ifstream f(argv[1], std::ios::binary);
        std::stringstream ss;
        ss << f.rdbuf();
        dict.s = ss.str();
    }
    CHECK(dict.s.size() > 1000000);

    // UTF-8
    CHECK(Encode(u("陽太デス。abc")) == "陽太デス。abc");
    CHECK(u("𠮷").size() == 1);

    // 長押しで選べる文字
    CHECK(Variants(U'か') == u("かが"));
    CHECK(Variants(U'は') == u("はばぱ"));
    CHECK(Variants(U'つ') == u("つづっ"));
    CHECK(Variants(U'テ') == u("テデ"));
    CHECK(Variants(U'が') == u("がか"));
    CHECK(Variants(U'ぱ') == u("ぱばは"));
    CHECK(Variants(U'あ') == u("あぁ"));
    CHECK(Variants(U'ん') == u("ん"));

    // ローマ字
    const char *ro[][2] = {
        {"よう", "you"}, {"です", "desu"}, {"おろち", "orochi"}, {"きゃっと", "kyatto"}, {"しゃしん", "shashin"},
        {"まっちゃ", "matcha"}, {"きんえん", "kin'en"}, {"らーめん", "ra-men"}, {"ふぁん", "fan"}, {"じゅう", "juu"},
        {"ちょこ", "choko"}, {"っ", "xtsu"}, {"あっ", "axtsu"}, {"ヨウタ", "youta"}, {"てぃー", "ti-"},
    };
    for (auto &p : ro) {
        if (ToRomaji(u(p[0])) != p[1]) { std::printf("NG romaji %s -> %s (want %s)\n", p[0], ToRomaji(u(p[0])).c_str(), p[1]); return 1; }
    }
    CHECK(ToRomaji(u("漢字")) == "");

    // 辞書: 全部の行のうち 3000 行を、よみで引くと同じ候補が出る
    {
        std::vector<std::pair<std::string, std::vector<std::string>>> lines;
        size_t p = 0;
        while (p < dict.s.size()) {
            size_t e = dict.s.find('\n', p);
            std::string line = dict.s.substr(p, e - p);
            p = e + 1;
            size_t t = line.find('\t');
            std::vector<std::string> w;
            for (size_t q = t; q != std::string::npos;) {
                size_t n = line.find('\t', q + 1);
                w.push_back(line.substr(q + 1, n == std::string::npos ? std::string::npos : n - q - 1));
                q = n;
            }
            lines.push_back({line.substr(0, t), w});
        }
        // 並びがバイト順（二分探索の前提）
        for (size_t i = 1; i < lines.size(); i++) CHECK(std::strcmp(lines[i - 1].first.c_str(), lines[i].first.c_str()) < 0);
        const size_t step = lines.size() / 3000;
        unsigned maxReads = 0;
        for (size_t i = 0; i < lines.size(); i += step) {
            std::vector<std::string> out;
            dict.reads = 0;
            CHECK(Lookup(dict, lines[i].first, out) && out == lines[i].second);
            if (dict.reads > maxReads) maxReads = dict.reads;
        }
        // 最初と最後の行
        std::vector<std::string> out;
        CHECK(Lookup(dict, lines.front().first, out) && out == lines.front().second);
        CHECK(Lookup(dict, lines.back().first, out) && out == lines.back().second);
        CHECK(!Lookup(dict, "ゔゔゔゔゔ", out) && !Lookup(dict, "", out) && !Lookup(dict, "abc", out));
        std::printf("  辞書 %zu 行: 3000 行を引いて全部一致（1 回の検索で読むのは最大 %u 回）\n", lines.size(), maxReads);

        // 前方一致: 数えたものと同じ
        for (const char *pre : {"あい", "おろち", "ようた", "ん", "ゔ"}) {
            size_t want = 0;
            for (auto &l : lines) if (l.first.compare(0, std::strlen(pre), pre) == 0 && l.first != pre) want++;
            std::vector<DictLine> got;
            LookupPrefix(dict, pre, 100000, got);
            CHECK(got.size() == want);
            for (auto &d : got) CHECK(d.reading.compare(0, std::strlen(pre), pre) == 0 && d.reading != pre && !d.words.empty());
            LookupPrefix(dict, pre, 5, got);
            CHECK(got.size() == (want < 5 ? want : 5));
        }
    }

    // 候補
    {
        std::vector<Cand> c = Candidates(&dict, nullptr, u("よう"));
        CHECK(Has(c, "用") && Has(c, "よう") && Has(c, "ヨウ") && Has(c, "you") && Has(c, "様"));
        CHECK(IndexOf(c, "よう") <= 3);   // 辞書の上 2 つの次
        for (size_t i = 0; i < c.size(); i++) for (size_t j = i + 1; j < c.size(); j++) CHECK(c[i].text != c[j].text);
        // 予測: 続きの語も出る
        c = Candidates(&dict, nullptr, u("おろち"));
        CHECK(Has(c, "大蛇") && Has(c, "orochi") && Has(c, "オロチ"));
        // カタカナで打っても辞書を引く
        c = Candidates(&dict, nullptr, u("ヨウ"));
        CHECK(Has(c, "用") && c[0].text == u("用") && Has(c, "ヨウ"));
        // 前だけ変換（載っていない語）
        c = Candidates(&dict, nullptr, u("たべものだよ"));
        bool part = false;
        for (const Cand &x : c) if (x.text.size() > 2 && x.text.substr(x.text.size() - 2) == u("だよ") && x.text != u("たべものだよ")) part = true;
        CHECK(part);
        // かな以外が入っている時は辞書を引かない
        c = Candidates(&dict, nullptr, u("abc"));
        CHECK(c.size() == 1 && c[0].text == u("abc"));
        CHECK(Candidates(&dict, nullptr, U"").empty());
        // 辞書なし・空の辞書
        c = Candidates(nullptr, nullptr, u("あい"));
        CHECK(c.size() == 3 && Has(c, "あい") && Has(c, "アイ") && Has(c, "ai"));
        MemReader empty;
        c = Candidates(&empty, nullptr, u("あい"));
        CHECK(c.size() == 3);
        // 壊れた辞書（改行なし・タブなし）でも止まらない
        MemReader junk;
        junk.s = std::string(5000, 'x');
        c = Candidates(&junk, nullptr, u("あい"));
        CHECK(c.size() == 3);
    }

    // 4KB ずつ覚える読み口: 結果は同じで、SD を読む回数が減る。1 文字ずつ打った時の回数を見る
    {
        CachedReader cr(dict);
        std::vector<Cand> a = Candidates(&dict, nullptr, u("おろちだいすき")), b = Candidates(&cr, nullptr, u("おろちだいすき"));
        CHECK(a.size() == b.size());
        for (size_t i = 0; i < a.size(); i++) CHECK(a[i].text == b[i].text);
        const U32 typed = u("ようたです");
        unsigned maxMiss = 0, total = 0;
        dict.reads = 0;
        for (size_t n = 1; n <= typed.size(); n++) {
            const unsigned before = cr.Misses();
            Candidates(&cr, nullptr, typed.substr(0, n));
            maxMiss = std::max(maxMiss, cr.Misses() - before);
            total += cr.Misses() - before;
        }
        // 覚えない場合
        unsigned raw = 0;
        for (size_t n = 1; n <= typed.size(); n++) { dict.reads = 0; Candidates(&dict, nullptr, typed.substr(0, n)); raw += dict.reads; }
        std::printf("  「ようたです」を 1 文字ずつ: SD を読む回数 %u 回（覚えないと 512B ずつ %u 回）。1 文字で最大 %u 回\n", total, raw, maxMiss);
        CHECK(total < raw / 3);
        // 境目をまたぐ読み・最後の半端なブロック・範囲外
        char x[10000], y[10000];
        for (unsigned off : {0u, 4090u, 4096u, 8191u, unsigned(dict.s.size()) - 5000, unsigned(dict.s.size()) - 3}) {
            unsigned n1 = cr.ReadAt(off, x, sizeof x), n2 = dict.ReadAt(off, y, sizeof y);
            CHECK(n1 == n2 && std::memcmp(x, y, n1) == 0);
        }
        CHECK(cr.ReadAt(unsigned(dict.s.size()), x, 10) == 0);
        CachedReader small(dict, 2);   // 2 ブロックだけでも正しい
        for (unsigned off = 0; off < 200000; off += 3001) {
            unsigned n1 = small.ReadAt(off, x, 9000), n2 = dict.ReadAt(off, y, 9000);
            CHECK(n1 == n2 && std::memcmp(x, y, n1) == 0);
        }
    }

    // 学習
    {
        Learning l;
        l.Learn(u("あいあんごーれむ"), u("アイアンゴーレム"));
        l.Learn(u("あい"), u("藍"));
        std::vector<Cand> c = Candidates(&dict, &l, u("あい"));
        CHECK(c[0].text == u("藍") && c[0].learned && c[1].text == u("アイアンゴーレム") && c[1].learned);
        CHECK(!c[2].learned);
        for (size_t i = 2; i < c.size(); i++) CHECK(c[i].text != u("藍"));   // 重ならない
        // カタカナで打ったよみでも同じ
        c = Candidates(&dict, &l, u("アイ"));
        CHECK(c[0].text == u("藍"));
        // 選び直すと先頭へ
        l.Learn(u("あい"), u("愛"));
        CHECK(l.Exact(u("あい")).size() == 2 && l.Exact(u("あい"))[0] == u("愛"));
        l.Learn(u("あい"), u("藍"));
        CHECK(l.Exact(u("あい"))[0] == u("藍") && l.Size() == 3);
        // 保存 → 読み込み
        const std::string saved = l.Save();
        Learning l2;
        l2.Load(saved);
        CHECK(l2.Save() == saved && !l2.Dirty());
        l2.Load(saved + "壊れた行\n\tx\nあ\t\n" + "あい\t藍\r\n");   // 壊れた行・重なりは読まない
        CHECK(l2.Save() == saved);
        // 消す
        CHECK(l.Forget(u("アイアンゴーレム")) && !l.Has(u("アイアンゴーレム")) && !l.Forget(u("アイアンゴーレム")));
        c = Candidates(&dict, &l, u("あい"));
        CHECK(!Has(c, "アイアンゴーレム"));
        // 上限
        Learning big;
        for (int i = 0; i < 1500; i++) big.Learn(u("よみ"), Decode("語" + std::to_string(i)));
        CHECK(big.Size() == Learning::kMax && big.Exact(u("よみ"))[0] == Decode("語1499"));
        big.Learn(U"", u("x"));
        big.Learn(u("x"), U"");
        CHECK(big.Size() == Learning::kMax);
    }

    // ネット変換
    {
        CHECK(NetQuery(u("あい")) == "www.google.com/transliterate?langpair=ja-Hira%7Cja&text=%E3%81%82%E3%81%84");
        CHECK(NetQuery(u("アイ")) == NetQuery(u("あい")));
        std::vector<std::vector<U32>> seg;
        CHECK(ParseNet("[[\"おろち\",[\"オロチ\",\"大蛇\",\"おろち\"]],[\"だいすき\",[\"大好き\",\"だいすき\",\"ダイスキ\"]]]", seg));
        CHECK(seg.size() == 2 && seg[0][1] == u("大蛇") && seg[1][0] == u("大好き"));
        std::vector<U32> s = NetSentences(seg, 10);
        CHECK(s.size() == 5 && s[0] == u("オロチ大好き") && s[1] == u("大蛇大好き") && s[2] == u("オロチだいすき") && s[3] == u("おろち大好き") && s[4] == u("オロチダイスキ"));
        CHECK(NetSentences(seg, 2).size() == 2);
        // 空白・\u・\" ・サロゲート
        CHECK(ParseNet(" [ [ \"a\" , [ \"\\u5927\\u86c7\" , \"x\\\"y\" , \"\\ud842\\udfb7\" ] ] ] \n", seg));
        CHECK(seg.size() == 1 && seg[0][0] == u("大蛇") && seg[0][1] == u("x\"y") && seg[0][2] == u("𠮷"));
        // 候補が空なら、よみをそのまま
        CHECK(ParseNet("[[\"あ\",[]]]", seg) && seg[0][0] == u("あ"));
        for (const char *bad : {"", "[]", "[", "[[\"a\"]]", "[[\"a\",[\"b\"]]", "[[\"a\",[\"b\"]]] x", "<html>error</html>", "[[1,[\"b\"]]]",
                                "[[\"a\",[\"b\\u12\"]]]", "[[\"a\",[\"b"}) {
            if (ParseNet(bad, seg)) { std::printf("NG ParseNet accepted: %s\n", bad); return 1; }
        }
    }
    std::printf("OK jpime\n");
    return 0;
}
