// 本体の再起動。
// ゲームは APT:A を使える（exheader のサービス一覧にある）ので、APT の HardwareResetAsync (0x004E) を直接送る。
// 再起動すると Luma が LayeredFS の fa を読むので、ゲームを起動すればそのままランダマイザーで遊べる。
#include "Reboot.hpp"
#include <3ds.h>

namespace SW {
namespace Reboot {
using namespace CTRPluginFramework;

namespace {
Result HardwareReset() {
    Handle apt = 0;
    Result rc = srvGetServiceHandle(&apt, "APT:A");
    if (R_FAILED(rc)) return rc;
    u32 *cmd = getThreadCommandBuffer();
    cmd[0] = IPC_MakeHeader(0x4E, 0, 0);   // HardwareResetAsync
    rc = svcSendSyncRequest(apt);
    if (R_SUCCEEDED(rc)) rc = static_cast<Result>(cmd[1]);
    svcCloseHandle(apt);
    return rc;
}
} // namespace

bool AskAndReboot(const std::string &message) {
    if (!MessageBox("再起動", message + "\n\n今すぐ再起動しますか？", DialogType::DialogYesNo)())
        return false;
    Result rc = HardwareReset();
    if (R_FAILED(rc)) {
        MessageBox("再起動", Utils::Format("再起動できませんでした (0x%08lX)\n手動で再起動してください", (unsigned long)rc))();
        return false;
    }
    // 再起動が始まるまで待つ（ここから先には戻らない想定）
    for (;;) svcSleepThread(1000000000LL);
}

void TestEntry(MenuEntry *) {
    AskAndReboot("再起動テストです。\n「はい」を押すと本体がすぐ再起動します。\nセーブしていない内容は消えます。");
}
} // namespace Reboot
} // namespace SW
