// RomFS 読み込みテスト
// 自分の RomFS（ARCHIVE_ROMFS）と、タイトル ID 指定の本体・更新データの RomFS を fs:USER で直接開き、
// RomFS（レベル3）のファイル表から yw2_a.fa を探して、大きさ・先頭・読み込み速度を調べる。
// 結果は画面に出す（SD には書かない）。
#include "RomfsTest.hpp"
#include "Game.hpp"
#include <3ds.h>
#include <cstring>
#include <string>

namespace SW {
namespace RomfsTest {
using namespace CTRPluginFramework;

namespace {
// ゲームごと（Game.cpp の fa の名前とタイトル ID）
std::string TargetName() { return Game::Current().faName; }
std::string LayeredFsPath(u64 title) { return Utils::Format("/luma/titles/%016llX/romfs/", (unsigned long long)title) + TargetName(); }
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

// 開いた RomFS の中から yw2_a.fa を探す。見つかれば位置と大きさを返す
bool FindFa(Handle fh, std::string &log, u64 &faOff, u64 &faSize) {
    Reader r(fh);
    u64 romfsSize = 0;
    FSFILE_GetSize(fh, &romfsSize);
    Log(log, Utils::Format("   RomFS の大きさ: %llu MB", romfsSize >> 20));

    // 先頭を見て、レベル3 の位置を決める（IVFC ならその 0x1000 先、そうでなければ先頭がレベル3）
    u8 head[0x10] = {};
    r.Read(0, head, sizeof head);
    u64 lv3 = std::memcmp(head, "IVFC", 4) == 0 ? 0x1000 : 0;
    Lv3Header h{};
    Result rc = r.Read(lv3, &h, sizeof h);
    if (R_FAILED(rc) || h.headerSize != sizeof(Lv3Header)) {
        Log(log, Utils::Format("   レベル3 のヘッダーが読めない (rc 0x%08lX, 先頭 %s)", (unsigned long)rc, Ascii(head, 4).c_str()));
        return false;
    }

    // ルートのファイルを順に見て yw2_a.fa を探す
    u32 rootChildFile = 0xFFFFFFFF;
    r.Read(lv3 + h.dirMetaOff + 0xC, &rootChildFile, 4);
    bool found = false;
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
        Log(log, Utils::Format("   - %s (%llu バイト)", name.c_str(), dataSize));
        if (name == TargetName()) {
            found = true;
            faOff = lv3 + h.fileDataOff + dataOff;
            faSize = dataSize;
        }
        off = sibling;
    }
    if (!found) {
        Log(log, "   " + TargetName() + " が無い");
        return false;
    }
    u8 faHead[4] = {};
    r.Read(faOff, faHead, sizeof faHead);
    Log(log, std::string("   fa の先頭: ") + Ascii(faHead, 4) + (std::memcmp(faHead, "ARC0", 4) == 0 ? " (ARC0 OK)" : " (ARC0 ではない)"));
    return true;
}

// 他のタイトル（本体・更新データ）の RomFS を開く（libctru の romfsMountFromTitle と同じ指定）
Result OpenTitleRomfs(Handle &fh, u64 titleId, FS_MediaType media) {
    u32 archPath[4] = {static_cast<u32>(titleId), static_cast<u32>(titleId >> 32), static_cast<u32>(media), 0};
    static const u32 filePath[5] = {0, 0, 0, 0, 0};   // RomFS（libctru の romfsMountFromTitle と同じ。2 にすると ExeFS になり開けない）
    FS_Path archArg = {PATH_BINARY, sizeof(archPath), archPath};
    FS_Path fileArg = {PATH_BINARY, sizeof(filePath), filePath};
    return FSUSER_OpenFileDirectly(&fh, ARCHIVE_SAVEDATA_AND_CONTENT, archArg, fileArg, FS_OPEN_READ, 0);
}

void TryTitle(std::string &log, const char *label, u64 titleId, FS_MediaType media) {
    Handle fh = 0;
    Result rc = OpenTitleRomfs(fh, titleId, media);
    Log(log, Utils::Format("%s (%016llX): 0x%08lX %s", label, titleId, (unsigned long)rc, R_SUCCEEDED(rc) ? "OK" : "開けない"));
    if (R_FAILED(rc)) return;
    u64 off, size;
    FindFa(fh, log, off, size);
    FSFILE_Close(fh);
}

// 本体: 結果を log に書いていく
void Test(std::string &log) {
    // 1. 自分の RomFS（ゲームが rom: として読むもの）
    u8 zeros[0xC] = {};
    FS_Path archPath = {PATH_EMPTY, 1, ""};
    FS_Path filePath = {PATH_BINARY, sizeof(zeros), zeros};
    Handle fh = 0;
    Result rc = FSUSER_OpenFileDirectly(&fh, ARCHIVE_ROMFS, archPath, filePath, FS_OPEN_READ, 0);
    Log(log, Utils::Format("1. 自分の RomFS: 0x%08lX %s", (unsigned long)rc, R_SUCCEEDED(rc) ? "OK" : "開けない"));
    u64 faOff = 0, faSize = 0;
    if (R_SUCCEEDED(rc)) {
        if (FindFa(fh, log, faOff, faSize)) {
            // 読み込み速度（fa の先頭から 8MB）
            Reader r(fh);
            u8 *buf = new u8[kChunk];
            u64 start = svcGetSystemTick();
            u32 done = 0;
            for (; done < kSpeedBytes && done < faSize; done += kChunk)
                if (R_FAILED(r.Read(faOff + done, buf, kChunk))) break;
            u64 ticks = svcGetSystemTick() - start;
            delete[] buf;
            u32 ms = static_cast<u32>(ticks / (SYSCLOCK_ARM11 / 1000));
            Log(log, Utils::Format("   読み込み速度: 約 %lu KB/秒", (unsigned long)(ms ? (u64)(done >> 10) * 1000 / ms : 0)));
        }
        FSFILE_Close(fh);
    }

    // 2. 更新データの RomFS: 自分の RomFS の種類 5（3dbrew に「Update RomFS?」とある）
    {
        u32 upd[3] = {5, 0, 0};
        FS_Path up = {PATH_BINARY, sizeof(upd), upd};
        Handle uh = 0;
        Result urc = FSUSER_OpenFileDirectly(&uh, ARCHIVE_ROMFS, archPath, up, FS_OPEN_READ, 0);
        Log(log, Utils::Format("2. 更新データの RomFS (種類5): 0x%08lX %s", (unsigned long)urc, R_SUCCEEDED(urc) ? "OK" : "開けない"));
        if (R_SUCCEEDED(urc)) {
            u64 o, z;
            FindFa(uh, log, o, z);
            FSFILE_Close(uh);
        }
    }

    // 3. ゲームが更新データをどの名前でマウントしているか（Luma の LayeredFS と同じ探し方）
    //    Luma は rom: と、この名前の両方を /luma/titles/0004000000155100/romfs/ に向ける
    {
        MemInfo mi{};
        PageInfo pi{};
        const u32 text = 0x00100000;
        if (R_SUCCEEDED(svcQueryMemory(&mi, &pi, text))) {
            const u8 *code = reinterpret_cast<const u8 *>(mi.base_addr);
            const u32 size = mi.size;
            std::string found;
            for (const char *m : {"ro2:", "rom2:", "rex:", "patch:", "ext:"}) {
                const u32 n = std::strlen(m);
                for (u32 i = 0; i + n + 1 <= size; i++)
                    if (code[i] == 0 && std::memcmp(code + i + 1, m, n) == 0) { found = m; break; }
                if (!found.empty()) break;
            }
            Log(log, Utils::Format("3. 更新データのマウント名: %s（コード %lu KB を検索）", found.empty() ? "見つからない" : found.c_str(),
                                   (unsigned long)(size >> 10)));
        } else {
            Log(log, "3. ゲームのコードを読めない");
        }
    }

    // 4. タイトル ID で開く（以前の方法。ゲームからは開けないことが多い）
    TryTitle(log, "4. 更新データ (SD・タイトル ID)", Game::UpdateTitle(), MEDIATYPE_SD);

    // 5. SD の LayeredFS 用 fa（あれば）
    for (const std::string &path : {LayeredFsPath(Game::Current().title), LayeredFsPath(Game::UpdateTitle())}) {
        File sd;
        if (File::Open(sd, path, File::READ) == File::OPResult::SUCCESS) {
            Log(log, Utils::Format("5. SD の %s: %llu バイト", path.c_str(), (unsigned long long)sd.GetSize()));
            sd.Close();
        } else {
            Log(log, std::string("5. SD に ") + path + " は無い");
        }
    }
}
} // namespace

void Run(MenuEntry *) {
    std::string log = std::string("ゲームのデータの読み込み (") + PLUGIN_VERSION + ")\n";
    fsInit();   // 参照カウント付きなので、すでに開いていても問題ない
    Test(log);
    fsExit();

    MessageBox("ゲームのデータの読み込みを調べる", log)();
}
} // namespace RomfsTest
} // namespace SW
