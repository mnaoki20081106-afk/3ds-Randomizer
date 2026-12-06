// 外付けアップデーターの入口。本体から ext_entry(api) で呼ばれる。
// この中の C ライブラリ・libctru は本体とは別物なので、ここで自分用に準備して、帰る前に本体の状態を元に戻す
#include <3ds.h>
#include <clocale>
#include <cstring>
#include "ExtApi.h"

extern "C" {
extern char *fake_heap_start;
extern char *fake_heap_end;
extern char __end__[];
void __system_initSyscalls(void);
void __libc_init_array(void);
u32 UpdaterMain(const ExtHostApi *api);
}
namespace Shim { extern unsigned char gHostTls[0x40]; void Log(const char *); extern const ExtHostApi *gApiRaw; }
extern "C" {

// 普通は crt0 が持つもの（このモジュールには crt0 が無い）
void *__service_ptr = nullptr;    // サービスのハンドルは srv から取る（宣言は 3ds/env.h）
u32 __system_runflags = 0;
u32 __apt_appid = 0x300;
void _init(void) {}
void _fini(void) {}

__attribute__((section(".text.entry"), used)) u32 ext_entry(const ExtHostApi *api)
{
    if (!api || api->version != EXT_API_VERSION) return 0xBAD00001;
    // スレッドの TLS 先頭（libctru の ThreadVars: reent / TLS ポインタ）を本体のものから一時的に入れ替える
    u8 *tls = static_cast<u8 *>(getThreadLocalStorage());
    u8 saved[0x40];
    std::memcpy(saved, tls, sizeof saved);
    std::memcpy(Shim::gHostTls, tls, sizeof saved);
    Shim::gApiRaw = api;
    Shim::Log("1 start");

    fake_heap_start = __end__;                                         // ヒープ = 借りた領域の残り
    fake_heap_end = reinterpret_cast<char *>(api->regionBase + api->regionSize);
    __system_initSyscalls();
    __libc_init_array();
    // 日本語（UTF-8）の書式を通す。C ロケールのままだと vsnprintf が日本語で失敗して文字が空になる
    setlocale(LC_ALL, "C.UTF-8");
    srvInit();
    psInit();
    Shim::Log("1b init done");

    const u32 r = UpdaterMain(api);

    psExit();
    srvExit();
    std::memcpy(tls, saved, sizeof saved);
    return r;
}
}
