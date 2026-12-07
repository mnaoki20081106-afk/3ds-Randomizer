// 妖怪ウォッチ・妖怪ウォッチ3 の表（YKWrandomizer の Common の中身・同じ並び）。中身は tools/gen/gen_ykw_tables.py で生成
#pragma once
#include <cstddef>
#include <cstdint>

namespace rnd {
namespace ykw {
struct IdName {
    uint32_t id;
    const char *name;   // 英語名（ログ用）
};
struct IdInt {
    uint32_t id;
    int value;
};
struct Action {
    float attack, technique, inspirit, guard;
};
struct GameTables {
    const IdName *attacks; size_t attacksCount;
    const IdName *techniques; size_t techniquesCount;
    const IdName *inspirits; size_t inspiritsCount;
    const IdName *soultimates; size_t soultimatesCount;
    const IdName *skills; size_t skillsCount;
    const IdName *statics; size_t staticsCount;         // 固定妖怪（ボス・中ボス）
    const IdName *tribes; size_t tribesCount;           // id = 種族の番号
    const IdName *foods; size_t foodsCount;
    const IdName *scoutables; size_t scoutablesCount;
    const IdName *btAttacks; size_t btAttacksCount;     // YW3 のバスターズT
    const IdName *btSoultimates; size_t btSoultimatesCount;
    const IdName *btSkills; size_t btSkillsCount;
    const IdInt *boss; size_t bossCount;                // ボス戦（param → 番号）
    const Action *actions; size_t actionsCount;         // 行動の割合
};
extern const GameTables kYW1, kYW3;
} // namespace ykw
} // namespace rnd
