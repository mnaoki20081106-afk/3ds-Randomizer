#include "Game.hpp"
#include <CTRPluginFramework.hpp>

namespace SW {
namespace Game {
namespace {
const Info kGames[] = {
    {Id::YW2, 0x0004000000155100ULL, "妖怪ウォッチ2 真打", "yw2 真打", true, "yw2_a.fa"},
    {Id::YW1, 0x00040000000CF400ULL, "妖怪ウォッチ", "yw 初代", true, "yw1_a.fa"},   // 名前は YKWrandomizer と同じ（日本版の実物では未確認）
    {Id::YW3, 0x00040000001AF400ULL, "妖怪ウォッチ3 スキヤキ", "yw3 スキヤキ", true, "yw_a.fa"},   // 名前は YKWrandomizer と同じ
};
} // namespace

const Info &Current() {
    static Info unknown{Id::Unknown, 0, "未対応のゲーム", "", false, ""};
    const u64 tid = CTRPluginFramework::Process::GetTitleID();
    for (const Info &g : kGames) if (g.title == tid) return g;
    unknown.title = tid;
    return unknown;
}

// 更新データは本体の ID の上位を 0004000E にしたもの
u64 UpdateTitle() { return (Current().title & 0xFFFFFFFFULL) | 0x0004000E00000000ULL; }

std::string PluginDir() {
    return CTRPluginFramework::Utils::Format("/luma/plugins/%016llX", (unsigned long long)Current().title);
}
} // namespace Game
} // namespace SW
