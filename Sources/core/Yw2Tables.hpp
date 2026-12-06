// 妖怪ウォッチ2 の表（元の exe と同じ中身・同じ並び）。中身は tools/gen/gen_tables.py で生成
#pragma once
#include <cstddef>
#include <cstdint>

namespace rnd {
namespace yw2 {
struct IdName {
    uint32_t id;
    const char *name;   // 英語名（ログ用）
};
extern const IdName kItems[], kAttacks[], kTechniques[], kInspirits[], kSoultimates[], kSkills[];
extern const size_t kItemsCount, kAttacksCount, kTechniquesCount, kInspiritsCount, kSoultimatesCount, kSkillsCount;
extern const IdName kYokaiScoutable[], kYokaiStatic[], kYokaiBoss[];
extern const size_t kYokaiScoutableCount, kYokaiStaticCount, kYokaiBossCount;
extern const char *const kTribes[];
extern const size_t kTribesCount;
extern const uint32_t kUnscoutableAllowed[];
extern const size_t kUnscoutableAllowedCount;
} // namespace yw2
} // namespace rnd
