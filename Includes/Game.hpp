#pragma once
// どのゲームで動いているか（タイトル ID で見分ける）。3gx はゲームごとに /luma/plugins/<タイトル ID>/ に置く
#include <3ds.h>
#include <string>

namespace SW {
namespace Game {
enum class Id { YW2, YW1, YW3, Unknown };

struct Info {
    Id id;
    u64 title;          // 本体のタイトル ID
    const char *name;   // 画面に出す名前
    const char *shortName;   // メニューの下の帯に出す短い名前
    bool randomizer;    // ランダム化に対応しているか（まだのゲームはテストの機能だけ）
    const char *faName; // RomFS のルートにある、ランダム化する fa
};

const Info &Current();
u64 UpdateTitle();          // 更新データのタイトル ID（0004000E…）
std::string PluginDir();    // /luma/plugins/<タイトル ID>
} // namespace Game
} // namespace SW
