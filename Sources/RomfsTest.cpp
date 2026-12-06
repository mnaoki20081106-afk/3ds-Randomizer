// RomFS 読み込みテスト
// ゲーム（code.bin）は "rom:/yw2_a.fa" だけを読む。プラグインからも同じ RomFS（ARCHIVE_ROMFS = 自分のプロセスの RomFS）を
// fs:USER で直接開き、RomFS（レベル3）のファイル表から yw2_a.fa を探して、大きさ・先頭・読み込み速度を調べる。
// 結果は画面と romfs_test.txt（3gx と同じ場所）に出す。
#include "RomfsTest.hpp"
#include <3ds.h>
#include <cstring>
#include <string>

namespace SW {
namespace RomfsTest {
using namespace CTRPluginFramework;

namespace {
constexpr const char *kTargetName = "yw2_a.fa";
constexpr const char *kLayeredFsPath = "/luma/titles/0004000000155100/romfs/yw2_a.fa";
constexpr const char *kLogFile = "romfs_test.txt";
constexpr u32 kSpeedBytes = 8 * 1024 * 1024;   // 速度を測る量
constexpr u32 kChunk = 256 * 1024;

// RomFS レベル3 のヘッダー
struct Lv3Header {
    u32 headerSize;
    u32 dirHashOff, dirHashSize;
    u32 dirMetaOff, dirMetaSize;
    u32 fileHashOff, fileHashSize;
    u32 fileMetaOff, fileMetaSize;
    u32 fileDataOff;
};

class Reader {
public:
    explicit Reader(Handle h) : _h(h) {}
    Result Read(u64 off, void *buf, u32 size) {
        u32 got = 0;
        Result rc = FSFILE_Read(_h, &got, off, buf, size);
        if (R_SUCCEEDED(rc) && got != size) rc = -1;
        return rc;
    }
private:
    Handle _h;
};

std::string Hex(const u8 *p, u32 n) {
    std::string s;
    for (u32 i = 0; i < n; i++) s += Utils::Format("%02X", p[i]);
    return s;
}

std::string Ascii(const u8 *p, u32 n) {
    std::string s;
    for (u32 i = 0; i < n; i++) s += (p[i] >= 0x20 && p[i] < 0x7F) ? static_cast<char>(p[i]) : '.';
    return s;
}

// UTF-16 の名前（ASCII だけ想定）を普通の文字列に
std::string Utf16Name(const u8 *p, u32 bytes) {
    std::string s;
    for (u32 i = 0; i + 1 < bytes; i += 2) {
        u16 c = p[i] | (p[i + 1] << 8);
        s += c < 0x80 ? static_cast<char>(c) : '?';
    }
    return s;
}

void Log(std::string &log, const std::string &line) {
    log += line;
    log += '\n';
}

// 本体: 結果を log に書いていく
void Test(std::string &log) {
    // 1. ARCHIVE_ROMFS を開く
    u8 zeros[0xC] = {};
    FS_Path archPath = {PATH_EMPTY, 1, ""};
    FS_Path filePath = {PATH_BINARY, sizeof(zeros), zeros};
    Handle fh = 0;
    Result rc = FSUSER_OpenFileDirectly(&fh, ARCHIVE_ROMFS, archPath, filePath, FS_OPEN_READ, 0);
    Log(log, Utils::Format("1. RomFS を開く: 0x%08lX %s", (unsigned long)rc, R_SUCCEEDED(rc) ? "OK" : "失敗"));
    if (R_FAILED(rc)) return;

    u64 romfsSize = 0;
    FSFILE_GetSize(fh, &romfsSize);
    Log(log, Utils::Format("   RomFS の大きさ: %llu バイト (%llu MB)", romfsSize, romfsSize >> 20));
    Reader r(fh);

    // 2. 先頭を見て、レベル3 の位置を決める（IVFC ならその 0x1000 先、そうでなければ先頭がレベル3）
    u8 head[0x10] = {};
    rc = r.Read(0, head, sizeof head);
    Log(log, "2. RomFS の先頭: " + Hex(head, sizeof head) + " (" + Ascii(head, sizeof head) + ")");
    u64 lv3 = std::memcmp(head, "IVFC", 4) == 0 ? 0x1000 : 0;
    Lv3Header h{};
    rc = r.Read(lv3, &h, sizeof h);
    if (R_FAILED(rc) || h.headerSize != sizeof(Lv3Header)) {
        Log(log, Utils::Format("   レベル3 のヘッダーが読めない (rc 0x%08lX, size 0x%lX, 位置 0x%llX)",
                               (unsigned long)rc, (unsigned long)h.headerSize, lv3));
        FSFILE_Close(fh);
        return;
    }
    Log(log, Utils::Format("   レベル3 の位置 0x%llX / ファイル表 0x%lX (0x%lX バイト) / データ 0x%lX", lv3,
                           (unsigned long)h.fileMetaOff, (unsigned long)h.fileMetaSize, (unsigned long)h.fileDataOff));

    // 3. ルートのファイルを順に見て yw2_a.fa を探す
    u32 rootChildFile = 0xFFFFFFFF;
    r.Read(lv3 + h.dirMetaOff + 0xC, &rootChildFile, 4);
    u64 faOff = 0, faSize = 0;
    bool found = false;
    std::string names;
    u8 entry[0x20 + 0x200];
    for (u32 off = rootChildFile, n = 0; off != 0xFFFFFFFF && n < 64; n++) {
        if (R_FAILED(r.Read(lv3 + h.fileMetaOff + off, entry, 0x20))) break;
        u32 sibling, nameLen;
        u64 dataOff, dataSize;
        std::memcpy(&sibling, entry + 0x04, 4);
        std::memcpy(&dataOff, entry + 0x08, 8);
        std::memcpy(&dataSize, entry + 0x10, 8);
        std::memcpy(&nameLen, entry + 0x1C, 4);
        if (nameLen > 0x200) nameLen = 0x200;
        r.Read(lv3 + h.fileMetaOff + off + 0x20, entry + 0x20, nameLen);
        std::string name = Utf16Name(entry + 0x20, nameLen);
        names += Utils::Format("   - %s (%llu MB)\n", name.c_str(), dataSize >> 20);
        if (name == kTargetName) {
            found = true;
            faOff = lv3 + h.fileDataOff + dataOff;
            faSize = dataSize;
        }
        off = sibling;
    }
    Log(log, "3. ルートのファイル:");
    log += names;
    if (!found) {
        Log(log, std::string("   ") + kTargetName + " が見つからない");
        FSFILE_Close(fh);
        return;
    }
    Log(log, Utils::Format("   %s: 位置 0x%llX / 大きさ %llu バイト (%llu MB)", kTargetName, faOff, faSize, faSize >> 20));

    // 4. fa の先頭（ARC0 のヘッダー）
    u8 faHead[0x20] = {};
    rc = r.Read(faOff, faHead, sizeof faHead);
    Log(log, Utils::Format("4. fa の先頭 (rc 0x%08lX): ", (unsigned long)rc) + Hex(faHead, sizeof faHead));
    Log(log, "   = " + Ascii(faHead, sizeof faHead) + (std::memcmp(faHead, "ARC0", 4) == 0 ? "  → ARC0 OK" : "  → ARC0 ではない"));

    // 5. 読み込み速度（fa の先頭から 8MB）
    u8 *buf = new u8[kChunk];
    u64 start = svcGetSystemTick();
    u32 done = 0;
    for (; done < kSpeedBytes && done < faSize; done += kChunk)
        if (R_FAILED(r.Read(faOff + done, buf, kChunk))) break;
    u64 ticks = svcGetSystemTick() - start;
    delete[] buf;
    u32 ms = static_cast<u32>(ticks / (SYSCLOCK_ARM11 / 1000));
    Log(log, Utils::Format("5. 読み込み速度: %lu KB を %lu ms (約 %lu KB/秒)", (unsigned long)(done >> 10), (unsigned long)ms,
                           (unsigned long)(ms ? (u64)(done >> 10) * 1000 / ms : 0)));
    FSFILE_Close(fh);

    // 6. SD の LayeredFS 用 fa（あれば比べる）
    File sd;
    if (File::Open(sd, kLayeredFsPath, File::READ) == File::OPResult::SUCCESS) {
        u8 sdHead[0x20] = {};
        sd.Read(sdHead, sizeof sdHead);
        Log(log, Utils::Format("6. SD の %s: %llu バイト", kLayeredFsPath, (unsigned long long)sd.GetSize()));
        Log(log, std::string("   先頭が RomFS の fa と") + (std::memcmp(sdHead, faHead, sizeof sdHead) == 0 ? "同じ" : "違う"));
        sd.Close();
    } else {
        Log(log, std::string("6. SD に ") + kLayeredFsPath + " は無い");
    }
}
} // namespace

void Run(MenuEntry *) {
    std::string log = std::string("RomFS 読み込みテスト (") + PLUGIN_VERSION + ")\n";
    fsInit();   // 参照カウント付きなので、すでに開いていても問題ない
    Test(log);
    fsExit();

    File f;
    if (File::Open(f, kLogFile, File::RWC) == File::OPResult::SUCCESS) {
        f.Write(log.c_str(), log.size());
        f.Close();
    }
    MessageBox("RomFS 読み込みテスト", log + "\n（" + kLogFile + " にも保存しました）")();
}
} // namespace RomfsTest
} // namespace SW
