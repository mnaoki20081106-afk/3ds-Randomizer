#pragma once

#include <CTRPluginFramework.hpp>

namespace SW {
namespace RomfsTest {
    // メニューの「RomFS 読み込みテスト」: ゲーム自身の RomFS から yw2_a.fa を探して読めるか確かめる
    void Run(CTRPluginFramework::MenuEntry *entry);
} // namespace RomfsTest
} // namespace SW
