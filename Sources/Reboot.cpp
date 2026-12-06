// ゲームの再起動（Snackworld.3gx のアップデーターと同じく HOME メニューに戻る）。
// LayeredFS の fa はゲームを起動した時に読まれるので、本体ごとの再起動は要らない。
// HOME に戻ってゲームを起動し直せば、そのままランダマイザーで遊べる。
#include "Reboot.hpp"
#include <3ds.h>

namespace SW {
namespace Reboot {
using namespace CTRPluginFramework;

bool AskAndReboot(const std::string &message) {
    if (!MessageBox("再起動", message + "\n\nHOMEメニューに戻って再起動しますか？", DialogType::DialogYesNo)())
        return false;
    Process::ReturnToHomeMenu();
    return true;
}

void TestEntry(MenuEntry *) {
    AskAndReboot("再起動テストです。\n「はい」を押すと HOME メニューに戻ります。\nセーブしていない内容は消えます。");
}
} // namespace Reboot
} // namespace SW
