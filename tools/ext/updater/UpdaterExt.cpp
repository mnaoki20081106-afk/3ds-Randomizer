// 外付けアップデーター（ext/updater.bin）。本体の「3gxを更新」を押した時だけ読み込まれて動く。
// Snackworld.3gx の外付けアップデーターを流用。CTRPF の代わりは Shim.hpp（本体の関数を呼ぶ）
#include <3ds.h>
#include <mbedtls/sha256.h>
#include <mbedtls/ssl.h>
#include <mbedtls/version.h>
#include <mbedtls/x509_crt.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include "curl/curl.h"
#include "RootCAs.hpp"
#include "Shim.hpp"

namespace Shim {
const ExtHostApi *gApiRaw = nullptr;
unsigned char gHostTls[0x40], gModTls[0x40];
void EnterHost() {
    unsigned char *t = static_cast<unsigned char *>(getThreadLocalStorage());
    std::memcpy(gModTls, t, sizeof gModTls);
    std::memcpy(t, gHostTls, sizeof gHostTls);
}
void LeaveHost() {
    unsigned char *t = static_cast<unsigned char *>(getThreadLocalStorage());
    std::memcpy(t, gModTls, sizeof gModTls);
}
void Log(const char *step) {
    HostGuard g;
    // 最後に通った段階だけを書く（固まったらこのファイルの中身がその場所）
    void *o = gApiRaw->fileOpen("ext/updater_log.txt", 1);
    if (o) { gApiRaw->fileWrite(o, step, (uint32_t)std::strlen(step)); gApiRaw->fileClose(o); }
}
}
using namespace Shim;
using SW::kRootCAs;

static const char *gPluginVersion = "";
static constexpr const char *kPluginFile = "3ds-Randomizer.3gx";
static constexpr const char *kDataManifest = "data-manifest.txt";
static constexpr const char *kReleaseBase = "https://github.com/mnaoki20081106-afk/3ds-Randomizer/releases/latest/download/";

// ---------------------------------------------------------------------------
// SHA-256（mbedTLS 2.x / 3.x 両対応）
// ---------------------------------------------------------------------------
class Sha256 {
public:
    Sha256() {
        mbedtls_sha256_init(&_ctx);
#if MBEDTLS_VERSION_NUMBER >= 0x03000000
        mbedtls_sha256_starts(&_ctx, 0);
#else
        mbedtls_sha256_starts_ret(&_ctx, 0);
#endif
    }
    ~Sha256() { mbedtls_sha256_free(&_ctx); }

    void Update(const void *data, size_t size) {
#if MBEDTLS_VERSION_NUMBER >= 0x03000000
        mbedtls_sha256_update(&_ctx, static_cast<const unsigned char *>(data), size);
#else
        mbedtls_sha256_update_ret(&_ctx, static_cast<const unsigned char *>(data), size);
#endif
    }

    std::string HexDigest(void) {
        unsigned char out[32];
#if MBEDTLS_VERSION_NUMBER >= 0x03000000
        mbedtls_sha256_finish(&_ctx, out);
#else
        mbedtls_sha256_finish_ret(&_ctx, out);
#endif
        std::string hex;
        for (unsigned char c : out)
            hex += Utils::Format("%02x", c);
        return hex;
    }

private:
    mbedtls_sha256_context _ctx;
};

// ---------------------------------------------------------------------------
// HTTP（libcurl + mbedTLS）
// 証明書は GitHub 用のルート証明書を埋め込んで検証する
// ---------------------------------------------------------------------------
static mbedtls_x509_crt sRoots;
static bool             sRootsLoaded = false;

static CURLcode SslContextCallback(CURL *, void *sslCtx, void *) {
    if (!sRootsLoaded) {
        mbedtls_x509_crt_init(&sRoots);
        if (mbedtls_x509_crt_parse(&sRoots, reinterpret_cast<const unsigned char *>(kRootCAs),
                                   sizeof(kRootCAs)) < 0)
            return CURLE_SSL_CACERT_BADFILE;
        sRootsLoaded = true;
    }
    mbedtls_ssl_conf_ca_chain(static_cast<mbedtls_ssl_config *>(sslCtx), &sRoots, nullptr);
    return CURLE_OK;
}

struct Sink {
    std::string *text = nullptr; // テキストとして受け取る
    File        *file = nullptr; // ファイルに書く
    Sha256      *hash = nullptr;
    u32          size = 0;
    bool         failed = false;
};

static size_t WriteCallback(char *ptr, size_t size, size_t nmemb, void *userdata) {
    Sink  *sink = static_cast<Sink *>(userdata);
    size_t len = size * nmemb;
    if (sink->text) {
        if (sink->text->size() + len > 4096) // latest.txt はごく小さい
            return 0;
        sink->text->append(ptr, len);
    }
    if (sink->file && sink->file->Write(ptr, len) != File::OPResult::SUCCESS) {
        sink->failed = true;
        return 0;
    }
    if (sink->hash)
        sink->hash->Update(ptr, len);
    sink->size += len;
    return len;
}

static CURLcode HttpGet(const std::string &url, Sink &sink, bool verify, long &status) {
    CURL *curl = curl_easy_init();
    if (curl == nullptr)
        return CURLE_FAILED_INIT;

    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 8L);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "3ds-Randomizer.3gx-updater");
    curl_easy_setopt(curl, CURLOPT_PROXY, "");
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 20L);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, WriteCallback);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &sink);
    if (verify) {
        curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L);
        curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L);
        curl_easy_setopt(curl, CURLOPT_CAINFO, nullptr);
        curl_easy_setopt(curl, CURLOPT_CAPATH, nullptr);
        curl_easy_setopt(curl, CURLOPT_SSL_CTX_FUNCTION, SslContextCallback);
    } else {
        curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 0L);
        curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 0L);
    }

    CURLcode res = curl_easy_perform(curl);
    status = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
    curl_easy_cleanup(curl);
    return res;
}

// つながらない・時間切れのときは少し待って2回までやり直す
static bool IsRetryable(CURLcode res) {
    return res == CURLE_OPERATION_TIMEDOUT || res == CURLE_COULDNT_CONNECT || res == CURLE_COULDNT_RESOLVE_HOST ||
           res == CURLE_RECV_ERROR || res == CURLE_SEND_ERROR;
}

static bool IsCertError(CURLcode res) {
    return res == CURLE_PEER_FAILED_VERIFICATION || res == CURLE_SSL_CACERT_BADFILE ||
           res == CURLE_SSL_CONNECT_ERROR;
}

// ---------------------------------------------------------------------------
// latest.txt: 1行目=バージョン、2行目=SHA-256、3行目=サイズ
// ---------------------------------------------------------------------------
struct LatestInfo {
    std::string version;
    std::string sha256;
    u32         size = 0;
};

static void ToLowerHex(std::string &s) {
    for (char &c : s)
        if (c >= 'A' && c <= 'F')
            c = c - 'A' + 'a';
}

static std::string Trim(const std::string &s) {
    size_t b = s.find_first_not_of(" \t\r\n");
    size_t e = s.find_last_not_of(" \t\r\n");
    return b == std::string::npos ? "" : s.substr(b, e - b + 1);
}

static bool ParseLatest(const std::string &text, LatestInfo &info) {
    std::vector<std::string> lines;
    size_t start = 0;
    while (start <= text.size()) {
        size_t nl = text.find('\n', start);
        lines.push_back(Trim(text.substr(start, nl == std::string::npos ? std::string::npos : nl - start)));
        if (nl == std::string::npos)
            break;
        start = nl + 1;
    }
    if (lines.size() < 3 || lines[0].empty() || lines[1].size() != 64)
        return false;
    info.version = lines[0];
    info.sha256 = lines[1];
    ToLowerHex(info.sha256);
    info.size = static_cast<u32>(std::strtoul(lines[2].c_str(), nullptr, 10));
    return info.size > 0;
}

// ---------------------------------------------------------------------------
// 差し替え: .new に保存 → 今のファイルを .bak へ → .new を本名へ → .bak を削除
// 途中で失敗したら .bak を戻すので、3gx がなくなることはない
// ---------------------------------------------------------------------------
static bool ReplacePlugin(const std::string &newFile, std::string &error) {
    const std::string current = kPluginFile;
    const std::string backup = current + ".bak";

    if (File::Exists(backup) == 1)
        File::Remove(backup);

    bool hadCurrent = File::Exists(current) == 1;
    if (hadCurrent && File::Rename(current, backup) != File::OPResult::SUCCESS) {
        error = "今の3gxを退避できませんでした";
        return false;
    }
    if (File::Rename(newFile, current) != File::OPResult::SUCCESS) {
        if (hadCurrent)
            File::Rename(backup, current);
        error = "新しい3gxを配置できませんでした（元に戻しました）";
        return false;
    }
    if (hadCurrent)
        File::Remove(backup);
    return true;
}

// url を tmp にダウンロードして、サイズと SHA-256 を確かめてから dest に置き換える
static bool DownloadVerified(const std::string &url, const std::string &dest, const std::string &sha256, u32 size,
                             bool verify, std::string &error) {
    const std::string tmp = dest + ".new";
    CURLcode res = CURLE_OK;
    long     status = 0;
    for (int attempt = 0; attempt < 3; attempt++) {
        if (File::Exists(tmp) == 1)
            File::Remove(tmp);
        File file;
        if (File::Open(file, tmp, File::RWC) != File::OPResult::SUCCESS) {
            error = "一時ファイルを作れませんでした";
            return false;
        }
        Sha256 hash;
        Sink   sink;
        sink.file = &file;
        sink.hash = &hash;
        res = HttpGet(url, sink, verify, status);
        file.Flush();
        file.Close();
        if (res == CURLE_OK && status == 200 && !sink.failed) {
            if (sink.size != size || hash.HexDigest() != sha256) {
                File::Remove(tmp);
                error = Utils::Format("ファイルの検証に失敗しました\nサイズ: %lu / %lu", sink.size, size);
                return false;
            }
            return true;
        }
        File::Remove(tmp);
        if (!IsRetryable(res))
            break;
        svcSleepThread(1000000000LL);
    }
    error = Utils::Format("ダウンロードに失敗しました\n(curl %d / HTTP %ld)", res, status);
    return false;
}

// path のファイルが size / sha256 と違うか（無ければ違う）
static bool FileDiffers(const std::string &path, u32 size, const std::string &sha256) {
    File file;
    if (File::Open(file, path, File::READ) != File::OPResult::SUCCESS)
        return true;
    if (file.GetSize() != size)
        return true;
    Sha256              hash;
    std::vector<char>   buf(0x4000);
    u64                 left = file.GetSize();
    while (left > 0) {
        u32 n = left > buf.size() ? buf.size() : static_cast<u32>(left);
        if (file.Read(buf.data(), n) != File::OPResult::SUCCESS)
            return true;
        hash.Update(buf.data(), n);
        left -= n;
    }
    return hash.HexDigest() != sha256;
}

// ---------------------------------------------------------------------------
// 追加データ（外付けアップデーター本体など）: data-manifest.txt の各行
//   <置き場所（3gx からの相対パス）> <TAB> <SHA-256> <TAB> <サイズ>
// ファイルは Release の同じ名前（パスの最後の部分）から取る
// ---------------------------------------------------------------------------
struct DataFile {
    std::string path;
    std::string sha256;
    u32         size = 0;
};

static bool FetchManifest(bool verify, std::vector<DataFile> &files) {
    std::string text;
    Sink        sink;
    sink.text = &text;
    long     status = 0;
    CURLcode res = HttpGet(std::string(kReleaseBase) + kDataManifest, sink, verify, status);
    for (int retry = 0; retry < 2 && IsRetryable(res); retry++) {
        svcSleepThread(1000000000LL);
        text.clear();
        sink = Sink();
        sink.text = &text;
        res = HttpGet(std::string(kReleaseBase) + kDataManifest, sink, verify, status);
    }
    if (res != CURLE_OK || status != 200)
        return false;
    size_t start = 0;
    while (start < text.size()) {
        size_t nl = text.find('\n', start);
        std::string line = Trim(text.substr(start, nl == std::string::npos ? std::string::npos : nl - start));
        start = nl == std::string::npos ? text.size() : nl + 1;
        size_t t1 = line.find('\t'), t2 = t1 == std::string::npos ? t1 : line.find('\t', t1 + 1);
        if (t2 == std::string::npos)
            continue;
        DataFile f;
        f.path = line.substr(0, t1);
        f.sha256 = line.substr(t1 + 1, t2 - t1 - 1);
        ToLowerHex(f.sha256);
        f.size = static_cast<u32>(std::strtoul(line.c_str() + t2 + 1, nullptr, 10));
        // 3gx の場所より上や絶対パスには書かない
        if (f.path.empty() || f.path[0] == '/' || f.path.find("..") != std::string::npos || f.sha256.size() != 64 || f.size == 0)
            continue;
        files.push_back(f);
    }
    return true;
}

static std::vector<DataFile> DataNeedingUpdate(const std::vector<DataFile> &files) {
    std::vector<DataFile> out;
    for (const DataFile &f : files)
        if (FileDiffers(f.path, f.size, f.sha256))
            out.push_back(f);
    return out;
}

static u32 TotalSize(const std::vector<DataFile> &files) {
    u32 n = 0;
    for (const DataFile &f : files)
        n += f.size;
    return n;
}

static bool UpdateData(const std::vector<DataFile> &files, bool verify, std::string &error) {
    for (const DataFile &f : files) {
        size_t slash = f.path.rfind('/');
        if (slash != std::string::npos) {
            std::string dir = f.path.substr(0, slash);
            if (Directory::IsExists(dir) != 1)
                Directory::Create(dir);
        }
        std::string name = slash == std::string::npos ? f.path : f.path.substr(slash + 1);
        OSD::Notify("Downloading " + name + "..."); // OSD は日本語が化けるので英字
        if (!DownloadVerified(std::string(kReleaseBase) + name, f.path, f.sha256, f.size, verify, error)) {
            error = name + ": " + error;
            return false;
        }
        const std::string tmp = f.path + ".new";
        if (File::Exists(f.path) == 1)
            File::Remove(f.path);
        if (File::Rename(tmp, f.path) != File::OPResult::SUCCESS) {
            error = name + " を配置できませんでした";
            return false;
        }
    }
    return true;
}

static u32 RunImpl() {
    std::string error;

    // 1. latest.txt を取得
    bool        verify = true;
    std::string text;
    long        status = 0;
    Sink        sink;
    sink.text = &text;
    Log("4 latest.txt");
    CURLcode res = HttpGet(std::string(kReleaseBase) + "latest.txt", sink, verify, status);
    Log(Utils::Format("5 latest.txt curl %d http %ld", (int)res, status).c_str());
    for (int retry = 0; retry < 2 && IsRetryable(res); retry++) {
        svcSleepThread(1000000000LL);
        text.clear();
        sink = Sink();
        sink.text = &text;
        res = HttpGet(std::string(kReleaseBase) + "latest.txt", sink, verify, status);
    }

    if (res != CURLE_OK && IsCertError(res)) {
        if (!MessageBox("アップデート",
                        Utils::Format("証明書の検証に失敗しました (curl %d)。\n"
                                      "本体の日時がずれていると起きます。\n\n"
                                      "検証なしで続けますか？\n（ファイルのSHA-256は確認します）",
                                      res),
                        DialogType::DialogYesNo)())
            return EXT_RESULT_DONE;
        verify = false;
        text.clear();
        sink = Sink();
        sink.text = &text;
        res = HttpGet(std::string(kReleaseBase) + "latest.txt", sink, verify, status);
    }
    if (res != CURLE_OK || status != 200) {
        MessageBox("アップデート", Utils::Format("latest.txt を取得できませんでした\n(curl %d / HTTP %ld)", res, status))();
        return EXT_RESULT_DONE;
    }

    LatestInfo info;
    if (!ParseLatest(text, info)) {
        MessageBox("アップデート", "latest.txt の形式が不正です")();
        return EXT_RESULT_DONE;
    }

    // 2. バージョン確認（3gx が最新でも、追加データが無い・古いときはそれだけ取る）
    std::vector<DataFile> manifest, needData;
    if (FetchManifest(verify, manifest))
        needData = DataNeedingUpdate(manifest);
    if (info.version == gPluginVersion) {
        if (needData.empty()) {
            MessageBox("アップデート", Utils::Format("最新版です (%s)", gPluginVersion))();
            return EXT_RESULT_DONE;
        }
        u32 bytes = TotalSize(needData);
        if (!MessageBox("アップデート",
                        Utils::Format("3gxは最新版です。\n追加データ（%u件、約%luKB）を取得しますか？",
                                      (unsigned)needData.size(), (unsigned long)(bytes / 1024)),
                        DialogType::DialogYesNo)())
            return EXT_RESULT_DONE;
        if (!UpdateData(needData, verify, error)) {
            MessageBox("アップデート", error)();
            return EXT_RESULT_DONE;
        }
        MessageBox("アップデート", "データを取得しました")();
        return EXT_RESULT_DONE;
    }
    if (!MessageBox("アップデート",
                    Utils::Format("新しいバージョンがあります\n\n今: %s\n最新: %s\n\n更新しますか？",
                                  gPluginVersion, info.version.c_str()),
                    DialogType::DialogYesNo)())
        return EXT_RESULT_DONE;

    // 3. .new にダウンロードしながら SHA-256 を計算（時間切れなら2回までやり直す）
    OSD::Notify("Downloading..."); // OSD は日本語が化けるので英字
    const std::string newFile = std::string(kPluginFile) + ".new";
    if (!DownloadVerified(std::string(kReleaseBase) + kPluginFile, kPluginFile, info.sha256, info.size, verify, error)) {
        MessageBox("アップデート", error + "\n差し替えは中止しました")();
        return EXT_RESULT_DONE;
    }

    // 4. 差し替え
    if (!ReplacePlugin(newFile, error)) {
        File::Remove(newFile);
        MessageBox("アップデート", error)();
        return EXT_RESULT_DONE;
    }

    // 5. 追加データ
    std::string extraNote;
    if (!needData.empty()) {
        if (UpdateData(needData, verify, error))
            extraNote += Utils::Format("\n追加データ（%u件）も更新しました", (unsigned)needData.size());
        else
            extraNote += "\n追加データは更新できませんでした: " + error;
    }

    if (MessageBox("アップデート",
                   Utils::Format("%s に更新しました%s\nHOMEメニューに戻って再起動しますか？", info.version.c_str(), extraNote.c_str()),
                   DialogType::DialogYesNo)())
        return EXT_RESULT_HOME;
    return EXT_RESULT_DONE;
}

extern "C" u32 UpdaterMain(const ExtHostApi *api) {
    gApiRaw = api;
    gPluginVersion = api->pluginVersion;
    Log("2 socInit");
    Result rc = socInit(reinterpret_cast<u32 *>(api->socBase), api->socSize);
    if (R_FAILED(rc)) {
        MessageBox("アップデート", Utils::Format("socInit に失敗 (0x%08lX)", rc))();
        return EXT_RESULT_DONE;
    }
    Log("3 run");
    const u32 r = RunImpl();
    Log("9 done");
    if (sRootsLoaded) { mbedtls_x509_crt_free(&sRoots); sRootsLoaded = false; }
    curl_global_cleanup();
    socExit();
    return r;
}
