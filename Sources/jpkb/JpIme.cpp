// 日本語入力の中身（Snackworld.3gx の JpIme.cpp を元に、学習・予測・ローマ字・ネット変換を足した）
#include "JpIme.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace JpIme {

U32 Decode(const std::string &s) {
    U32 out;
    size_t i = 0, n = s.size();
    while (i < n) {
        unsigned char c = s[i];
        char32_t cp;
        int len;
        if (c < 0x80) { cp = c; len = 1; }
        else if ((c >> 5) == 6) { cp = c & 0x1F; len = 2; }
        else if ((c >> 4) == 14) { cp = c & 0x0F; len = 3; }
        else if ((c >> 3) == 30) { cp = c & 0x07; len = 4; }
        else { i++; continue; } // 壊れたバイトは飛ばす
        if (i + len > n)
            break;
        for (int k = 1; k < len; k++)
            cp = (cp << 6) | (s[i + k] & 0x3F);
        out.push_back(cp);
        i += len;
    }
    return out;
}

std::string Encode(char32_t c) {
    std::string o;
    if (c < 0x80) o += (char)c;
    else if (c < 0x800) { o += (char)(0xC0 | (c >> 6)); o += (char)(0x80 | (c & 0x3F)); }
    else if (c < 0x10000) { o += (char)(0xE0 | (c >> 12)); o += (char)(0x80 | ((c >> 6) & 0x3F)); o += (char)(0x80 | (c & 0x3F)); }
    else { o += (char)(0xF0 | (c >> 18)); o += (char)(0x80 | ((c >> 12) & 0x3F)); o += (char)(0x80 | ((c >> 6) & 0x3F)); o += (char)(0x80 | (c & 0x3F)); }
    return o;
}

std::string Encode(const U32 &s) {
    std::string o;
    for (char32_t c : s)
        o += Encode(c);
    return o;
}

bool IsHiragana(char32_t c) { return c >= 0x3041 && c <= 0x3096; }
bool IsKatakana(char32_t c) { return c >= 0x30A1 && c <= 0x30F6; }
bool IsKana(char32_t c) { return IsHiragana(c) || IsKatakana(c) || c == 0x30FC; }
char32_t ToHira(char32_t c) { return IsKatakana(c) && c <= 0x30F6 ? c - 0x60 : c; }
char32_t ToKata(char32_t c) { return IsHiragana(c) ? c + 0x60 : c; }

U32 ToHira(const U32 &s) {
    U32 o = s;
    for (char32_t &c : o) c = ToHira(c);
    return o;
}

U32 ToKata(const U32 &s) {
    U32 o = s;
    for (char32_t &c : o) c = ToKata(c);
    return o;
}

// ひらがなの組（a, b）。a <-> b を切り替える
static char32_t Swap(char32_t c, const char32_t (*pairs)[2], size_t n) {
    bool kata = IsKatakana(c);
    char32_t h = ToHira(c);
    for (size_t i = 0; i < n; i++) {
        char32_t r = 0;
        if (pairs[i][0] == h) r = pairs[i][1];
        else if (pairs[i][1] == h) r = pairs[i][0];
        if (r)
            return kata ? ToKata(r) : r;
    }
    return 0;
}

char32_t ToggleDakuten(char32_t c) {
    static const char32_t p[][2] = {
        {U'か', U'が'}, {U'き', U'ぎ'}, {U'く', U'ぐ'}, {U'け', U'げ'}, {U'こ', U'ご'},
        {U'さ', U'ざ'}, {U'し', U'じ'}, {U'す', U'ず'}, {U'せ', U'ぜ'}, {U'そ', U'ぞ'},
        {U'た', U'だ'}, {U'ち', U'ぢ'}, {U'つ', U'づ'}, {U'て', U'で'}, {U'と', U'ど'},
        {U'は', U'ば'}, {U'ひ', U'び'}, {U'ふ', U'ぶ'}, {U'へ', U'べ'}, {U'ほ', U'ぼ'},
        {U'う', U'ゔ'}, {U'ぱ', U'ば'}, {U'ぴ', U'び'}, {U'ぷ', U'ぶ'}, {U'ぺ', U'べ'}, {U'ぽ', U'ぼ'},
    };
    // ぱ → ば（半濁点から濁点へ）は片方向
    char32_t h = ToHira(c);
    if (h == U'ぱ' || h == U'ぴ' || h == U'ぷ' || h == U'ぺ' || h == U'ぽ') {
        char32_t r = h - 1;
        return IsKatakana(c) ? ToKata(r) : r;
    }
    return Swap(c, p, 21);
}

char32_t ToggleHandakuten(char32_t c) {
    char32_t h = ToHira(c);
    char32_t r = 0;
    // は行: は(0x306F) ば(+1) ぱ(+2)、3文字おき。は/ば → ぱ、ぱ → は
    if (h >= U'は' && h <= U'ぽ') {
        int k = (h - U'は') % 3;
        char32_t base = h - k;
        r = (k == 2) ? base : base + 2;
    }
    if (!r)
        return 0;
    return IsKatakana(c) ? ToKata(r) : r;
}

char32_t ToggleSmall(char32_t c) {
    static const char32_t p[][2] = {
        {U'あ', U'ぁ'}, {U'い', U'ぃ'}, {U'う', U'ぅ'}, {U'え', U'ぇ'}, {U'お', U'ぉ'},
        {U'つ', U'っ'}, {U'や', U'ゃ'}, {U'ゆ', U'ゅ'}, {U'よ', U'ょ'}, {U'わ', U'ゎ'},
        {U'か', U'ゕ'}, {U'け', U'ゖ'},
    };
    return Swap(c, p, sizeof(p) / sizeof(p[0]));
}

// ---------------------------------------------------------------------------
// 辞書
// ---------------------------------------------------------------------------
static const unsigned kChunk = 512;

// off 以降の最初の行頭（off == 0 なら 0）。無ければ size
static unsigned LineStart(Reader &r, unsigned off, unsigned size) {
    if (off == 0)
        return 0;
    char buf[kChunk];
    unsigned pos = off - 1;
    while (pos < size) {
        unsigned n = r.ReadAt(pos, buf, kChunk);
        if (n == 0)
            break;
        for (unsigned i = 0; i < n; i++)
            if (buf[i] == '\n')
                return pos + i + 1;
        pos += n;
    }
    return size;
}

// start からの1行（改行は含まない）。end は次の行頭
static std::string ReadLine(Reader &r, unsigned start, unsigned size, unsigned &end) {
    std::string line;
    char buf[kChunk];
    unsigned pos = start;
    while (pos < size) {
        unsigned n = r.ReadAt(pos, buf, kChunk);
        if (n == 0)
            break;
        for (unsigned i = 0; i < n; i++) {
            if (buf[i] == '\n') {
                end = pos + i + 1;
                return line;
            }
            line += buf[i];
        }
        pos += n;
    }
    end = size;
    return line;
}

bool Lookup(Reader &r, const std::string &reading, std::vector<std::string> &out) {
    out.clear();
    unsigned size = r.Size();
    unsigned lo = 0, hi = size;
    while (lo < hi) {
        unsigned mid = lo + (hi - lo) / 2;
        unsigned start = LineStart(r, mid, size);
        if (start >= hi) {
            hi = mid;
            continue;
        }
        unsigned end = 0;
        std::string line = ReadLine(r, start, size, end);
        size_t tab = line.find('\t');
        std::string key = line.substr(0, tab);
        int cmp = std::strcmp(key.c_str(), reading.c_str()); // UTF-8 のバイト順
        if (cmp == 0) {
            while (tab != std::string::npos) {
                size_t next = line.find('\t', tab + 1);
                std::string cand = line.substr(tab + 1, next == std::string::npos ? std::string::npos : next - tab - 1);
                if (!cand.empty())
                    out.push_back(cand);
                tab = next;
            }
            return !out.empty();
        }
        if (cmp < 0)
            lo = end;
        else
            hi = start;
    }
    return false;
}

U32 Variants(char32_t c) {
    U32 v(1, c);
    for (char32_t r : {ToggleDakuten(c), ToggleHandakuten(c), ToggleSmall(c)})
        if (r && r != U'ゕ' && r != U'ゖ' && v.find(r) == U32::npos)   // ひらがなの小さい か・け は出さない（カタカナの ヵ・ヶ は出す）
            v.push_back(r);
    // が → か（濁点を外す）も選べるように: 濁点付きなら、外した文字の変化も足す
    char32_t base = ToggleDakuten(c);
    if (base && base != c) {
        for (char32_t r : {base, ToggleHandakuten(base)})
            if (r && v.find(r) == U32::npos)
                v.push_back(r);
    }
    return v;
}

// ---------------------------------------------------------------------------
// ローマ字
// ---------------------------------------------------------------------------
static const char *RomajiOf(char32_t h) {
    static const struct { char32_t k; const char *r; } t[] = {
        {U'あ', "a"}, {U'い', "i"}, {U'う', "u"}, {U'え', "e"}, {U'お', "o"},
        {U'か', "ka"}, {U'き', "ki"}, {U'く', "ku"}, {U'け', "ke"}, {U'こ', "ko"},
        {U'が', "ga"}, {U'ぎ', "gi"}, {U'ぐ', "gu"}, {U'げ', "ge"}, {U'ご', "go"},
        {U'さ', "sa"}, {U'し', "shi"}, {U'す', "su"}, {U'せ', "se"}, {U'そ', "so"},
        {U'ざ', "za"}, {U'じ', "ji"}, {U'ず', "zu"}, {U'ぜ', "ze"}, {U'ぞ', "zo"},
        {U'た', "ta"}, {U'ち', "chi"}, {U'つ', "tsu"}, {U'て', "te"}, {U'と', "to"},
        {U'だ', "da"}, {U'ぢ', "ji"}, {U'づ', "zu"}, {U'で', "de"}, {U'ど', "do"},
        {U'な', "na"}, {U'に', "ni"}, {U'ぬ', "nu"}, {U'ね', "ne"}, {U'の', "no"},
        {U'は', "ha"}, {U'ひ', "hi"}, {U'ふ', "fu"}, {U'へ', "he"}, {U'ほ', "ho"},
        {U'ば', "ba"}, {U'び', "bi"}, {U'ぶ', "bu"}, {U'べ', "be"}, {U'ぼ', "bo"},
        {U'ぱ', "pa"}, {U'ぴ', "pi"}, {U'ぷ', "pu"}, {U'ぺ', "pe"}, {U'ぽ', "po"},
        {U'ま', "ma"}, {U'み', "mi"}, {U'む', "mu"}, {U'め', "me"}, {U'も', "mo"},
        {U'や', "ya"}, {U'ゆ', "yu"}, {U'よ', "yo"},
        {U'ら', "ra"}, {U'り', "ri"}, {U'る', "ru"}, {U'れ', "re"}, {U'ろ', "ro"},
        {U'わ', "wa"}, {U'ゐ', "wi"}, {U'ゑ', "we"}, {U'を', "wo"}, {U'ん', "n"}, {U'ゔ', "vu"},
        {U'ぁ', "xa"}, {U'ぃ', "xi"}, {U'ぅ', "xu"}, {U'ぇ', "xe"}, {U'ぉ', "xo"},
        {U'ゃ', "xya"}, {U'ゅ', "xyu"}, {U'ょ', "xyo"}, {U'ゎ', "xwa"}, {U'ゕ', "xka"}, {U'ゖ', "xke"},
        {U'っ', "xtsu"}, {0x30FC, "-"},
    };
    for (const auto &e : t)
        if (e.k == h)
            return e.r;
    return nullptr;
}

std::string ToRomaji(const U32 &kana) {
    std::string out;
    const U32 h = ToHira(kana);
    bool sokuon = false;
    for (size_t i = 0; i < h.size(); i++) {
        const char32_t c = h[i];
        if (c == U'っ' && i + 1 < h.size() && RomajiOf(h[i + 1]) && h[i + 1] != U'っ') {
            sokuon = true;
            continue;
        }
        const char *r = RomajiOf(c);
        if (!r)
            return "";
        std::string s = r;
        // 小さい字と組み合わせる（きゃ → kya、しゃ → sha、ふぁ → fa）
        if (i + 1 < h.size() && s.size() >= 2 && s[0] != 'x') {
            const char32_t n = h[i + 1];
            const char *y = n == U'ゃ' ? "a" : n == U'ゅ' ? "u" : n == U'ょ' ? "o" : nullptr;
            const char *v = n == U'ぁ' ? "a" : n == U'ぃ' ? "i" : n == U'ぅ' ? "u" : n == U'ぇ' ? "e" : n == U'ぉ' ? "o" : nullptr;
            if (y && s.back() == 'i') {
                s.pop_back();
                if (s != "sh" && s != "ch" && s != "j")
                    s += 'y';
                s += y;
                i++;
            } else if (v) {
                s.pop_back();
                if (s == "ts") s = "ts";
                s += v;
                i++;
            }
        }
        if (sokuon) {
            if (s[0] == 'c') out += 't';   // っち → tchi
            else if (s[0] != 'a' && s[0] != 'i' && s[0] != 'u' && s[0] != 'e' && s[0] != 'o' && s[0] != 'n' && s[0] != '-')
                out += s[0];
            else
                out += "xtsu";
            sokuon = false;
        }
        // ん の後に母音・や行が来たら n'（きんえん → kin'en）
        if (!out.empty() && out.back() == 'n' && i > 0 && h[i - 1] == U'ん' &&
            (s[0] == 'a' || s[0] == 'i' || s[0] == 'u' || s[0] == 'e' || s[0] == 'o' || s[0] == 'y'))
            out += '\'';
        out += s;
    }
    if (sokuon)
        out += "xtsu";
    return out;
}

unsigned CachedReader::ReadAt(unsigned off, char *buf, unsigned len) {
    const unsigned size = _in.Size();
    if (off >= size)
        return 0;
    if (len > size - off)
        len = size - off;
    unsigned done = 0;
    while (done < len) {
        const unsigned pos = off + done, index = pos / kBlock;
        Block *b = nullptr;
        for (Block &x : _cache)
            if (x.index == index) { b = &x; break; }
        if (!b) {
            _misses++;
            if (_cache.size() < _blocks) {
                _cache.push_back(Block());
                b = &_cache.back();
            } else {   // 一番長く使っていないものを捨てる
                b = &_cache[0];
                for (Block &x : _cache)
                    if (x.used < b->used) b = &x;
            }
            b->index = index;
            b->data.resize(kBlock);
            b->len = _in.ReadAt(index * kBlock, &b->data[0], kBlock);
            if (b->len == 0) {   // 読めなかった: 覚えない
                b->index = ~0u;
                return done;
            }
        }
        b->used = ++_tick;
        const unsigned inBlock = pos - index * kBlock;
        if (inBlock >= b->len)
            return done;
        unsigned n = b->len - inBlock;
        if (n > len - done)
            n = len - done;
        std::memcpy(buf + done, b->data.data() + inBlock, n);
        done += n;
    }
    return done;
}

// ---------------------------------------------------------------------------
// 前方一致
// ---------------------------------------------------------------------------
static void SplitWords(const std::string &line, size_t tab, std::vector<std::string> &out) {
    while (tab != std::string::npos) {
        size_t next = line.find('\t', tab + 1);
        std::string w = line.substr(tab + 1, next == std::string::npos ? std::string::npos : next - tab - 1);
        if (!w.empty())
            out.push_back(w);
        tab = next;
    }
}

void LookupPrefix(Reader &r, const std::string &reading, size_t maxLines, std::vector<DictLine> &out) {
    out.clear();
    if (reading.empty() || maxLines == 0)
        return;
    const unsigned size = r.Size();
    // reading より大きい最初の行（reading と同じ行の次）を探す
    unsigned lo = 0, hi = size;   // 行頭の範囲
    while (lo < hi) {
        unsigned mid = lo + (hi - lo) / 2;
        unsigned start = LineStart(r, mid, size);
        if (start >= hi) {
            hi = mid;
            continue;
        }
        unsigned end = 0;
        std::string line = ReadLine(r, start, size, end);
        std::string key = line.substr(0, line.find('\t'));
        if (std::strcmp(key.c_str(), reading.c_str()) <= 0)
            lo = end;
        else
            hi = start;
    }
    unsigned pos = lo;
    while (pos < size && out.size() < maxLines) {
        unsigned end = 0;
        std::string line = ReadLine(r, pos, size, end);
        if (end <= pos)
            break;
        pos = end;
        size_t tab = line.find('\t');
        std::string key = line.substr(0, tab);
        if (key.compare(0, reading.size(), reading) != 0)
            break;
        DictLine d;
        d.reading = key;
        SplitWords(line, tab, d.words);
        if (!d.words.empty())
            out.push_back(d);
    }
}

// ---------------------------------------------------------------------------
// 学習
// ---------------------------------------------------------------------------
void Learning::Load(const std::string &text) {
    _items.clear();
    size_t p = 0;
    while (p < text.size() && _items.size() < kMax) {
        size_t e = text.find('\n', p);
        if (e == std::string::npos)
            e = text.size();
        std::string line = text.substr(p, e - p);
        p = e + 1;
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        size_t tab = line.find('\t');
        if (tab == std::string::npos || tab == 0 || tab + 1 >= line.size())
            continue;
        Item it{Decode(line.substr(0, tab)), Decode(line.substr(tab + 1))};
        bool dup = false;
        for (const Item &x : _items)
            if (x.reading == it.reading && x.word == it.word)
                dup = true;
        if (!dup)
            _items.push_back(it);
    }
    _dirty = false;
}

std::string Learning::Save(void) const {
    std::string s;
    for (const Item &it : _items)
        s += Encode(it.reading) + "\t" + Encode(it.word) + "\n";
    return s;
}

void Learning::Learn(const U32 &reading, const U32 &word) {
    const U32 r = ToHira(reading);
    if (r.empty() || word.empty())
        return;
    for (size_t i = 0; i < _items.size(); i++)
        if (_items[i].reading == r && _items[i].word == word) {
            if (i == 0)
                return;
            _items.erase(_items.begin() + i);
            break;
        }
    _items.insert(_items.begin(), Item{r, word});
    if (_items.size() > kMax)
        _items.resize(kMax);
    _dirty = true;
}

bool Learning::Forget(const U32 &word) {
    size_t n = _items.size();
    _items.erase(std::remove_if(_items.begin(), _items.end(), [&](const Item &it) { return it.word == word; }), _items.end());
    if (n != _items.size())
        _dirty = true;
    return n != _items.size();
}

bool Learning::Has(const U32 &word) const {
    for (const Item &it : _items)
        if (it.word == word)
            return true;
    return false;
}

std::vector<U32> Learning::Exact(const U32 &reading) const {
    const U32 r = ToHira(reading);
    std::vector<U32> v;
    for (const Item &it : _items)
        if (it.reading == r)
            v.push_back(it.word);
    return v;
}

std::vector<U32> Learning::Prefix(const U32 &reading, size_t max) const {
    const U32 r = ToHira(reading);
    std::vector<U32> v;
    for (const Item &it : _items)
        if (v.size() < max && it.reading.size() > r.size() && it.reading.compare(0, r.size(), r) == 0)
            v.push_back(it.word);
    return v;
}

// ---------------------------------------------------------------------------
// 候補
// ---------------------------------------------------------------------------
static void Add(std::vector<Cand> &v, const U32 &s, bool learned = false) {
    if (s.empty())
        return;
    for (const Cand &c : v)
        if (c.text == s)
            return;
    Cand c;
    c.text = s;
    c.learned = learned;
    v.push_back(c);
}

std::vector<Cand> Candidates(Reader *r, const Learning *learn, const U32 &typed) {
    std::vector<Cand> out;
    if (typed.empty())
        return out;
    const U32 hira = ToHira(typed);
    const bool allKana = std::all_of(typed.begin(), typed.end(), [](char32_t c) { return IsKana(c); });

    // 1. 学習
    if (learn) {
        for (const U32 &w : learn->Exact(hira))
            Add(out, w, true);
        for (const U32 &w : learn->Prefix(hira, 3))
            Add(out, w, true);
    }
    // 2. 辞書
    std::vector<std::string> found;
    const bool exact = r && allKana && Lookup(*r, Encode(hira), found);
    for (size_t i = 0; i < found.size() && i < 2; i++)
        Add(out, Decode(found[i]));
    // 3. かな・ローマ字
    Add(out, typed);
    Add(out, hira);
    Add(out, ToKata(typed));
    if (allKana) {
        const std::string ro = ToRomaji(hira);
        if (!ro.empty())
            Add(out, Decode(ro));
    }
    // 4. 辞書の残り・前の部分だけの変換
    for (size_t i = 2; i < found.size(); i++)
        Add(out, Decode(found[i]));
    if (r && allKana && (!exact || found.size() < 4) && hira.size() >= 3) {
        size_t maxLen = std::min<size_t>(hira.size() - 1, 8);
        std::vector<std::string> part;
        for (size_t len = maxLen; len >= 2; len--) {
            if (Lookup(*r, Encode(hira.substr(0, len)), part)) {
                const U32 rest = typed.substr(len);
                for (const std::string &c : part) {
                    U32 w = Decode(c);
                    if (w.size() >= 2)   // 単漢字は混ぜない（会た、階た…を避ける）
                        Add(out, w + rest);
                }
                break;
            }
        }
    }
    // 5. 予測（よみの続き）。短いよみから
    if (r && allKana && hira.size() >= 2) {
        std::vector<DictLine> lines;
        LookupPrefix(*r, Encode(hira), 200, lines);
        std::stable_sort(lines.begin(), lines.end(), [](const DictLine &a, const DictLine &b) { return a.reading.size() < b.reading.size(); });
        size_t added = 0;
        for (const DictLine &d : lines) {
            for (size_t i = 0; i < d.words.size() && i < 2 && added < 30; i++, added++)
                Add(out, Decode(d.words[i]));
        }
    }
    return out;
}

// ---------------------------------------------------------------------------
// ネット変換
// ---------------------------------------------------------------------------
std::string NetQuery(const U32 &typed) {
    std::string q = "www.google.com/transliterate?langpair=ja-Hira%7Cja&text=";
    const std::string t = Encode(ToHira(typed));
    static const char *hex = "0123456789ABCDEF";
    for (unsigned char c : t) {
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.')
            q += char(c);
        else {
            q += '%';
            q += hex[c >> 4];
            q += hex[c & 15];
        }
    }
    return q;
}

namespace {
struct Json {
    const std::string &s;
    size_t p = 0;
    void Ws() { while (p < s.size() && (s[p] == ' ' || s[p] == '\n' || s[p] == '\r' || s[p] == '\t')) p++; }
    bool Eat(char c) { Ws(); if (p < s.size() && s[p] == c) { p++; return true; } return false; }
    bool Peek(char c) { Ws(); return p < s.size() && s[p] == c; }
    bool Hex4(unsigned &v) {
        if (p + 4 > s.size()) return false;
        v = 0;
        for (int i = 0; i < 4; i++) {
            char c = s[p++];
            v <<= 4;
            if (c >= '0' && c <= '9') v |= c - '0';
            else if (c >= 'a' && c <= 'f') v |= c - 'a' + 10;
            else if (c >= 'A' && c <= 'F') v |= c - 'A' + 10;
            else return false;
        }
        return true;
    }
    bool Str(U32 &out) {
        out.clear();
        if (!Eat('"')) return false;
        std::string raw;
        while (p < s.size()) {
            char c = s[p++];
            if (c == '"') { out += Decode(raw); return true; }
            if (c != '\\') { raw += c; continue; }
            if (p >= s.size()) return false;
            char e = s[p++];
            switch (e) {
            case 'n': raw += '\n'; break;
            case 't': raw += '\t'; break;
            case 'r': raw += '\r'; break;
            case 'b': raw += '\b'; break;
            case 'f': raw += '\f'; break;
            case 'u': {
                unsigned v = 0;
                if (!Hex4(v)) return false;
                if (v >= 0xD800 && v < 0xDC00 && p + 6 <= s.size() && s[p] == '\\' && s[p + 1] == 'u') {
                    p += 2;
                    unsigned lo = 0;
                    if (!Hex4(lo)) return false;
                    v = 0x10000 + ((v - 0xD800) << 10) + (lo - 0xDC00);
                }
                raw += Encode(char32_t(v));
                break;
            }
            default: raw += e; break;   // \" \\ \/
            }
        }
        return false;
    }
};
} // namespace

bool ParseNet(const std::string &json, std::vector<std::vector<U32>> &segments) {
    segments.clear();
    Json j{json};
    if (!j.Eat('['))
        return false;
    if (j.Eat(']'))
        return false;
    do {
        U32 reading;
        std::vector<U32> words;
        if (!j.Eat('[') || !j.Str(reading) || !j.Eat(',') || !j.Eat('['))
            return false;
        if (!j.Eat(']')) {
            do {
                U32 w;
                if (!j.Str(w))
                    return false;
                if (!w.empty() && std::find(words.begin(), words.end(), w) == words.end())
                    words.push_back(w);
            } while (j.Eat(','));
            if (!j.Eat(']'))
                return false;
        }
        if (!j.Eat(']'))
            return false;
        if (words.empty())
            words.push_back(reading);
        segments.push_back(words);
    } while (j.Eat(','));
    if (!j.Eat(']'))
        return false;
    j.Ws();
    return j.p == json.size() && !segments.empty();
}

std::vector<U32> NetSentences(const std::vector<std::vector<U32>> &seg, size_t max) {
    std::vector<U32> out;
    auto add = [&](const U32 &s) {
        if (out.size() < max && !s.empty() && std::find(out.begin(), out.end(), s) == out.end())
            out.push_back(s);
    };
    U32 first;
    for (const auto &s : seg)
        first += s[0];
    add(first);
    // 1 か所ずつ、2 番目以降の候補に変える（前の区切りから）
    for (size_t alt = 1; alt < 6 && out.size() < max; alt++)
        for (size_t k = 0; k < seg.size() && out.size() < max; k++) {
            if (alt >= seg[k].size())
                continue;
            U32 s;
            for (size_t i = 0; i < seg.size(); i++)
                s += i == k ? seg[k][alt] : seg[i][0];
            add(s);
        }
    return out;
}
} // namespace JpIme
