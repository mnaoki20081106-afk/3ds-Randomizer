// 外付けアップデーターの中で、CTRPF の File / Directory / MessageBox / OSD / Utils::Format の代わりをする
// （中身は本体の関数を ExtHostApi で呼ぶ。Updater の処理は本体にあったときのまま使う）
#pragma once
#include <3ds/types.h>
#include <cstdarg>
#include <cstdio>
#include <string>
#include "ExtApi.h"

namespace Shim {
extern const ExtHostApi *gApiRaw;
// 本体の関数を呼ぶ間だけ、スレッドの TLS（libctru の ThreadVars）を本体のものに戻す。
// 戻さないと本体側（CTRPF の描画・malloc・スレッド変数）がこのモジュールの C ライブラリの状態で動いてしまう
void EnterHost();
void LeaveHost();
struct HostGuard { HostGuard() { EnterHost(); } ~HostGuard() { LeaveHost(); } };
struct ApiProxy {
    template <class F, class... A> static auto Call(F f, A... a) { HostGuard g; return f(a...); }
};
#define HOST(fn, ...) ::Shim::ApiProxy::Call(::Shim::gApiRaw->fn, ##__VA_ARGS__)
void Log(const char *step);   // ext/updater_log.txt に 1 行足す（固まった場所を知るため）

enum class DialogType { DialogOk, DialogYesNo };

struct MessageBox {
    std::string title, text;
    DialogType type;
    MessageBox(const std::string &t, const std::string &x, DialogType d = DialogType::DialogOk) : title(t), text(x), type(d) {}
    bool operator()() const { return HOST(message, title.c_str(), text.c_str(), (int)(type == DialogType::DialogYesNo)) != 0; }
};

namespace OSD { inline void Notify(const std::string &s) { HOST(notify, s.c_str()); } }

namespace Utils {
inline std::string Format(const char *fmt, ...) {
    char buf[512];
    va_list ap; va_start(ap, fmt); const int n = vsnprintf(buf, sizeof buf, fmt, ap); va_end(ap);
    if (n < 0) return fmt;   // 書式に失敗したら、そのまま（空にしない）
    return buf;
}
}

class File {
public:
    enum Mode { READ = 0, RWC = 1 };
    enum class OPResult { SUCCESS = 0, FAILED = -1 };
    ~File() { Close(); }
    static OPResult Open(File &f, const std::string &path, Mode m) {
        f.Close();
        f._h = HOST(fileOpen, path.c_str(), (int)(m == RWC));
        return f._h ? OPResult::SUCCESS : OPResult::FAILED;
    }
    OPResult Read(void *b, u32 n) { return HOST(fileRead, _h, b, n) == 0 ? OPResult::SUCCESS : OPResult::FAILED; }
    OPResult Write(const void *b, u32 n) { return HOST(fileWrite, _h, b, n) == 0 ? OPResult::SUCCESS : OPResult::FAILED; }
    u64 GetSize() { return HOST(fileSize, _h); }
    void Flush() {}
    void Close() { if (_h) { HOST(fileClose, _h); _h = nullptr; } }
    static int Exists(const std::string &p) { return HOST(fileExists, p.c_str()); }
    static int Remove(const std::string &p) { return HOST(fileRemove, p.c_str()); }
    static OPResult Rename(const std::string &a, const std::string &b) {
        return HOST(fileRename, a.c_str(), b.c_str()) == 0 ? OPResult::SUCCESS : OPResult::FAILED;
    }
private:
    void *_h = nullptr;
};
inline bool operator!=(File::OPResult a, int b) { return (int)a != b; }

namespace Directory {
inline int IsExists(const std::string &p) { return HOST(dirExists, p.c_str()); }
inline int Create(const std::string &p) { return HOST(dirCreate, p.c_str()); }
}
} // namespace Shim
