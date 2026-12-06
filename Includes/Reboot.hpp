#pragma once

#include <CTRPluginFramework.hpp>
#include <string>

namespace SW {
namespace Reboot {
    // 「再起動しますか？」と聞いて、はいならすぐ本体を再起動する。
    // いいえ・失敗のときは false を返す（失敗したときはメッセージを出す）
    bool AskAndReboot(const std::string &message);

    // メニューの「再起動テスト」
    void TestEntry(CTRPluginFramework::MenuEntry *entry);
} // namespace Reboot
} // namespace SW
