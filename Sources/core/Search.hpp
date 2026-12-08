#pragma once
// ランダム化の結果の検索（SD の fa の表を読んで、妖怪を条件で探す）
// 名前は random_log.txt と同じ（元の exe の英語名）。種族・ランクは日本語
#include <functional>
#include <string>
#include <vector>
#include "Yw2Randomizer.hpp"

namespace rnd {

struct YokaiInfo {
    std::string name;
    int tribe = 0, rank = 0;
    bool rare = false, legendary = false, scoutable = false;
    int minStat[5] = {}, maxStat[5] = {};
    std::string attack, technique, inspirit, soultimate, skill, drop[2];
    std::vector<std::string> evolveTo, evolveFrom, fusion;   // 「→ 名前（Lv 20）」など
};

// fa の表（chara_param・chara_base・combine_config）から、スカウトできる妖怪・固定の妖怪を読む
// game が YW1 なら、fa は Yw1Randomizer::KeepNames で開いておく（YW3 は Yw3Randomizer::KeepNames で開き、更新データを足した統合の fa）
bool LoadYokaiInfo(FileStore &store, std::vector<YokaiInfo> &out, std::string &error, GameKind game = GameKind::YW2);
// 読み込んだ（またはランダム化した）表から、1 体ずつ渡す
void ForEachYokaiInfo(const GameView &v, const std::function<void(const YokaiInfo &)> &fn);
inline void ForEachYokaiInfo(const Yw2Randomizer &r, const std::function<void(const YokaiInfo &)> &fn) { ForEachYokaiInfo(r.View(), fn); }

// 検索用ファイル（1 体 1 行）。生成の時に書き、無い・古い時は fa から作る。
// key は「どのランダム化の結果か」を表す文字列（1 行目に書く）
std::string IndexLine(const YokaiInfo &y);
bool ParseIndexLine(const std::string &line, YokaiInfo &y);
bool WriteIndex(const GameView &v, const std::string &key, Sink &out, size_t &count);
inline bool WriteIndex(const Yw2Randomizer &r, const std::string &key, Sink &out, size_t &count) { return WriteIndex(r.View(), key, out, count); }
bool BuildIndex(FileStore &store, const std::string &key, Sink &out, size_t &count, std::string &error, GameKind game = GameKind::YW2);

// 検索用ファイルを、全体をメモリに置かずに 1 行ずつ読む（4KB ずつ読む）
class IndexReader {
public:
    explicit IndexReader(Source &src) : _src(src) {}
    bool Open(std::string &key);   // 1 行目を確かめて鍵を返す
    // 1 体ずつ（at はその行の位置。ReadAt で読み直せる）。fn が false で止める
    bool ForEach(const std::function<bool(const YokaiInfo &, uint64_t)> &fn);
    bool ReadAt(uint64_t at, YokaiInfo &y);

private:
    bool Line(uint64_t at, std::string &line, uint64_t &next);
    Source &_src;
    uint64_t _size = 0, _start = 0, _bufAt = 0;
    size_t _bufLen = 0;
    uint8_t _buf[4096];
};

const char *TribeName(int tribe);   // イサマシ など
char RankLetter(int rank);          // E D C B A S

// 一覧から選ぶ条件（技・スキル）
enum class Field { Skill, Attack, Technique, Inspirit, Soultimate, Count };
const char *FieldName(Field f);                                // スキル / こうげき / 妖術 / とりつき / ひっさつ
const std::string &FieldValue(const YokaiInfo &y, Field f);    // その妖怪の値

// レアリティ: ノーマル（レアでもレジェンドでもない）/ レア / レジェンド
enum class Rarity { Any = -1, Normal = 0, Rare = 1, Legend = 2 };
Rarity RarityOf(const YokaiInfo &y);
const char *RarityName(Rarity r);

struct Query {
    int tribe = -1;   // -1 = どれでも
    int rank = -1;    // 0..5 = E..S
    Rarity rarity = Rarity::Any;
    std::string value[int(Field::Count)];   // 空ならどれでも。一覧から選んだ名前と同じもの
};

bool Matches(const YokaiInfo &y, const Query &q);
// 一覧の 1 行（名前  種族 ランク）
std::string Summary(const YokaiInfo &y);
// 詳しい中身（何行か）
std::string Detail(const YokaiInfo &y);
// 条件を 1 行で（「種族 イサマシ / ランク S / "light"」）
std::string Describe(const Query &q);

} // namespace rnd
