// 「3gxの更新」: 外付けアップデーター（ext/updater.bin）を押した時だけ読み込んで動かす。
// 通信（curl / mbedTLS）は 3gx に入れない（常に約 650 KB 使っていた）。終わったら借りたメモリを全部返す
#include "Updater.hpp"
#include "Game.hpp"
#include <3ds.h>
#include <cstring>
#include "csvc.h"
#include "../tools/ext/updater/ExtApi.h"

namespace SW {
namespace Updater {
using namespace CTRPluginFramework;

namespace {
constexpr const char *kExtFile = "ext/updater.bin";

bool Borrow(u32 addr, u32 size) {
    u32 out = 0;
    return R_SUCCEEDED(svcControlMemoryUnsafe(&out, addr, size, static_cast<MemOp>(MEMOP_REGION_SYSTEM | MEMOP_ALLOC),
                                              static_cast<MemPerm>(MEMPERM_READ | MEMPERM_WRITE))) && out;
}
void GiveBack(u32 addr, u32 size) {
    svcControlMemoryUnsafe(nullptr, addr, size, MEMOP_FREE, static_cast<MemPerm>(0));
}

// --- 外付け側から呼ばれる関数 ---
int HostMessage(const char *title, const char *text, int yesNo) {
    return MessageBox(title, text, yesNo ? DialogType::DialogYesNo : DialogType::DialogOk)() ? 1 : 0;
}
void HostNotify(const char *text) { OSD::Notify(text); }
void *HostFileOpen(const char *path, int create) {
    File *f = new File();
    if (File::Open(*f, path, create ? File::RWC : File::READ) != File::OPResult::SUCCESS) { delete f; return nullptr; }
    return f;
}
int HostFileRead(void *f, void *buf, u32 n) { return static_cast<File *>(f)->Read(buf, n) == File::OPResult::SUCCESS ? 0 : -1; }
int HostFileWrite(void *f, const void *buf, u32 n) { return static_cast<File *>(f)->Write(buf, n) == File::OPResult::SUCCESS ? 0 : -1; }
u64 HostFileSize(void *f) { return static_cast<File *>(f)->GetSize(); }
void HostFileClose(void *f) { File *p = static_cast<File *>(f); p->Flush(); p->Close(); delete p; }
int HostFileExists(const char *p) { return File::Exists(p); }
int HostFileRemove(const char *p) { return static_cast<int>(File::Remove(p)) == 0 ? 0 : -1; }
int HostFileRename(const char *a, const char *b) { return static_cast<int>(File::Rename(a, b)) == 0 ? 0 : -1; }
int HostDirExists(const char *p) { return Directory::IsExists(p); }
int HostDirCreate(const char *p) { return static_cast<int>(Directory::Create(p)) == 0 ? 0 : -1; }
} // namespace

void Run(MenuEntry *) {
    File f;
    if (File::Open(f, kExtFile, File::READ) != File::OPResult::SUCCESS) {
        MessageBox("アップデート", std::string(kExtFile) + " がありません。\n"
                   "GitHub Releases の updater.bin を\n" + Game::PluginDir() + "/ext/ に置いてください")();
        return;
    }
    const u32 fsize = static_cast<u32>(f.GetSize());
    if (fsize == 0 || fsize > EXT_UPDATER_REGION - 0x80000) {
        MessageBox("アップデート", std::string(kExtFile) + " の大きさが不正です")();
        return;
    }
    if (!Borrow(EXT_UPDATER_BASE, EXT_UPDATER_REGION)) {
        MessageBox("アップデート", "アップデーター用のメモリを借りられませんでした")();
        return;
    }
    if (!Borrow(EXT_SOC_BASE, EXT_SOC_SIZE)) {
        GiveBack(EXT_UPDATER_BASE, EXT_UPDATER_REGION);
        MessageBox("アップデート", "通信用のメモリを借りられませんでした")();
        return;
    }
    std::memset(reinterpret_cast<void *>(EXT_UPDATER_BASE), 0, EXT_UPDATER_REGION);
    const bool readOk = f.Read(reinterpret_cast<void *>(EXT_UPDATER_BASE), fsize) == File::OPResult::SUCCESS;
    f.Close();
    u32 result = EXT_RESULT_DONE;
    Result rc = -1;
    if (readOk) {
        svcFlushProcessDataCache(CUR_PROCESS_HANDLE, EXT_UPDATER_BASE, EXT_UPDATER_REGION);
        rc = svcControlProcessMemory(Process::GetHandle(), EXT_UPDATER_BASE, EXT_UPDATER_BASE, EXT_UPDATER_REGION, MEMOP_PROT,
                                     static_cast<MemPerm>(MEMPERM_READ | MEMPERM_WRITE | MEMPERM_EXECUTE));
    }
    if (readOk && R_SUCCEEDED(rc)) {
        svcInvalidateEntireInstructionCache();
        ExtHostApi api{};
        api.version = EXT_API_VERSION;
        api.pluginVersion = PLUGIN_VERSION;
        api.regionBase = EXT_UPDATER_BASE; api.regionSize = EXT_UPDATER_REGION;
        api.socBase = EXT_SOC_BASE; api.socSize = EXT_SOC_SIZE;
        api.message = HostMessage; api.notify = HostNotify;
        api.fileOpen = HostFileOpen; api.fileRead = HostFileRead; api.fileWrite = HostFileWrite;
        api.fileSize = HostFileSize; api.fileClose = HostFileClose; api.fileExists = HostFileExists;
        api.fileRemove = HostFileRemove; api.fileRename = HostFileRename;
        api.dirExists = HostDirExists; api.dirCreate = HostDirCreate;
        using Entry = u32 (*)(const ExtHostApi *);
        result = reinterpret_cast<Entry>(EXT_UPDATER_BASE)(&api);
    }
    GiveBack(EXT_SOC_BASE, EXT_SOC_SIZE);
    GiveBack(EXT_UPDATER_BASE, EXT_UPDATER_REGION);
    if (!readOk) MessageBox("アップデート", std::string(kExtFile) + " を読めませんでした")();
    else if (R_FAILED(rc)) MessageBox("アップデート", Utils::Format("アップデーターを実行できませんでした (0x%08lX)", (unsigned long)rc))();
    else if (result == EXT_RESULT_HOME) Process::ReturnToHomeMenu();
}

void Shutdown(void) {}   // 何も持ち続けない
} // namespace Updater
} // namespace SW
