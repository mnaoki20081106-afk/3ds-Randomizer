// 日本語入力の中身（3DS に依存しない部分。PC でテストする: tests/jpime_test.cpp）
//   かな・カナの変換、kanji-list.txt の検索（完全一致・前方一致）、学習、ローマ字、ネット変換の返事の読み取り
// Snackworld.3gx の JpIme を元に、学習・予測・ローマ字・ネット変換を足した
#pragma once

#include <string>
#include <vector>

namespace JpIme {
using U32 = std::u32string;

// UTF-8 <-> コードポイント列
U32         Decode(const std::string &s);
std::string Encode(const U32 &s);
std::string Encode(char32_t c);

bool     IsHiragana(char32_t c);
bool     IsKatakana(char32_t c);
bool     IsKana(char32_t c);   // ひらがな・カタカナ・長音（変換の読みに入る文字）
char32_t ToHira(char32_t c);
char32_t ToKata(char32_t c);
U32      ToHira(const U32 &s);
U32      ToKata(const U32 &s);

// 濁点・半濁点・小文字の切り替え。付けられない文字は 0 を返す
char32_t ToggleDakuten(char32_t c);
char32_t ToggleHandakuten(char32_t c);
char32_t ToggleSmall(char32_t c);
// かなを長押しした時に選べる文字（元の文字・濁点・半濁点・小文字。重複なし。元の文字が先頭）
U32 Variants(char32_t c);

// ひらがな（カタカナ可）をローマ字に（よう → you、きゃっと → kyatto）。かな以外が入っていれば空
std::string ToRomaji(const U32 &kana);

// kanji-list.txt（よみ<TAB>候補<TAB>候補...、よみの UTF-8 バイト順）を読む口
class Reader {
public:
    virtual ~Reader() {}
    virtual unsigned Size(void) = 0;
    // off から len バイト読む。読めたバイト数を返す
    virtual unsigned ReadAt(unsigned off, char *buf, unsigned len) = 0;
};

// 読んだ所を 4KB ずつ覚えておく（SD を何度も読まないように。二分探索の上の方は毎回同じ所を読む）
class CachedReader : public Reader {
public:
    explicit CachedReader(Reader &inner, unsigned blocks = 48) : _in(inner), _blocks(blocks) {}
    unsigned Size(void) override { return _in.Size(); }
    unsigned ReadAt(unsigned off, char *buf, unsigned len) override;
    unsigned Misses(void) const { return _misses; }
    void Clear(void) { _cache.clear(); }
    static const unsigned kBlock = 4096;

private:
    struct Block { unsigned index; unsigned len; unsigned used; std::string data; };
    Reader &_in;
    unsigned _blocks;
    unsigned _tick = 0, _misses = 0;
    std::vector<Block> _cache;
};

// よみがちょうど一致する行の候補を返す（二分探索）
bool Lookup(Reader &r, const std::string &reading, std::vector<std::string> &out);

// よみが reading で始まる行（reading と同じ行は除く）を、辞書の並びで最大 maxLines 行
struct DictLine {
    std::string reading;
    std::vector<std::string> words;
};
void LookupPrefix(Reader &r, const std::string &reading, size_t maxLines, std::vector<DictLine> &out);

// 学習: 選んだ候補（よみ → 語）を覚え、次から先に出す。新しく選んだものほど先
class Learning {
public:
    // ファイルの中身（1 行 "よみ<TAB>語"、新しい順）
    void Load(const std::string &text);
    std::string Save(void) const;
    void Learn(const U32 &reading, const U32 &word);
    bool Forget(const U32 &word);   // その語を全部のよみから消す
    bool Has(const U32 &word) const;
    // よみが一致する語（新しい順）
    std::vector<U32> Exact(const U32 &reading) const;
    // よみが reading で始まり、reading より長い語（新しい順）
    std::vector<U32> Prefix(const U32 &reading, size_t max) const;
    size_t Size(void) const { return _items.size(); }
    bool Dirty(void) const { return _dirty; }
    void ClearDirty(void) { _dirty = false; }
    static const size_t kMax = 1000;

private:
    struct Item { U32 reading, word; };
    std::vector<Item> _items;
    bool _dirty = false;
};

struct Cand {
    U32 text;
    bool learned = false;   // 学習した語（長押しで消せる）
    bool net = false;       // ネット変換の結果
};

// 変換候補の一覧を作る（typed: 打ったかな。カタカナが混じってもよい）
// 1. 学習した語（よみが一致 → よみの続き）
// 2. 辞書の候補（上の 2 つ）
// 3. 打ったまま・ひらがな・カタカナ・ローマ字
// 4. 辞書の残りの候補。載っていない時は、前から一番長く載っている部分だけ変換したもの（かいた → 書い + た）
// 5. よみの続きの予測（2 文字以上の時）
// 同じ字の候補は 1 つだけ
std::vector<Cand> Candidates(Reader *dict, const Learning *learn, const U32 &typed);

// ネット変換（Google の CGI API for Japanese Input）
// リクエストの URL（https / http は呼ぶ側で付ける）。よみはひらがなにして送る
std::string NetQuery(const U32 &typed);
// 返事 [["よみ",["候補",...]], ...] を読む。区切りごとの候補
bool ParseNet(const std::string &json, std::vector<std::vector<U32>> &segments);
// 区切りの候補から、文全体の候補を作る（全部 1 番目 → 1 か所ずつ 2 番目以降に変えたもの）
std::vector<U32> NetSentences(const std::vector<std::vector<U32>> &segments, size_t max);
} // namespace JpIme
