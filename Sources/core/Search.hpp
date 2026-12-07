#pragma once
// ランダム化の結果の検索（SD の fa の表を読んで、妖怪を条件で探す）
// 名前は random_log.txt と同じ（元の exe の英語名）。種族・ランクは日本語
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
bool LoadYokaiInfo(FileStore &store, std::vector<YokaiInfo> &out, std::string &error);

const char *TribeName(int tribe);   // イサマシ など
char RankLetter(int rank);          // E D C B A S

enum class Field { All, Name, Attack, Technique, Inspirit, Soultimate, Skill, Drop, Evolution, Count };
const char *FieldName(Field f);

struct Query {
    int tribe = -1;       // -1 = どれでも
    int rank = -1;
    int rare = -1;        // -1 = どちらでも、1 = レアだけ、0 = レア以外
    int legendary = -1;
    std::string text;     // 空なら文字の条件なし。大文字・小文字は区別しない。空白で区切ると全部を含むもの
    Field field = Field::All;
};

bool Matches(const YokaiInfo &y, const Query &q);
// 一覧の 1 行（名前  種族 ランク）
std::string Summary(const YokaiInfo &y);
// 詳しい中身（何行か）
std::string Detail(const YokaiInfo &y);
// 条件を 1 行で（「種族 イサマシ / ランク S / "light"」）
std::string Describe(const Query &q);

} // namespace rnd
