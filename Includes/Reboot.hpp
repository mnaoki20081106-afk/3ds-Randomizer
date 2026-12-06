#pragma once

#include <CTRPluginFramework.hpp>
#include <string>

namespace SW {
namespace Reboot {
    // 「再起動しますか？」と聞いて、はいなら HOME メニューに戻る（アップデーターと同じ）。
    // いいえのときは false を返す
    bool AskAndReboot(const std::string &message);

    // メニューの「再起動テスト」
    void TestEntry(CTRPluginFramework::MenuEntry *entry);
} // namespace Reboot
} // namespace SW
