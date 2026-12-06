// ネット変換: Google の CGI API for Japanese Input に、打ったかな（ひらがな）を送って変換してもらう
// http で試し、つながらなければ https（証明書は確かめない。送るのは変換するかなだけ）
#include "JpNet.hpp"

#include <3ds.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace JpNet {
namespace {

bool WifiOn(void) {
    u32 status = 0;
    if (R_FAILED(acInit()))
        return true;   // 分からなければ試す
    Result r = ACU_GetWifiStatus(&status);
    acExit();
    return R_FAILED(r) || status != 0;
}

// 1 回の GET。redirect: 3xx の時の Location
Result Get(const std::string &url, std::string &body, u32 &status, std::string &redirect) {
    httpcContext ctx;
    body.clear();
    redirect.clear();
    status = 0;
    Result r = httpcOpenContext(&ctx, HTTPC_METHOD_GET, url.c_str(), 0);
    if (R_FAILED(r))
        return r;
    httpcSetSSLOpt(&ctx, SSLCOPT_DisableVerify);
    httpcSetKeepAlive(&ctx, HTTPC_KEEPALIVE_DISABLED);
    httpcAddRequestHeaderField(&ctx, "User-Agent", "Mozilla/5.0 (Nintendo 3DS) jpkb");
    httpcAddRequestHeaderField(&ctx, "Connection", "close");
    r = httpcBeginRequest(&ctx);
    if (R_SUCCEEDED(r))
        r = httpcGetResponseStatusCode(&ctx, &status);
    if (R_SUCCEEDED(r) && status >= 300 && status < 400) {
        char loc[512] = {};
        if (R_SUCCEEDED(httpcGetResponseHeader(&ctx, "Location", loc, sizeof loc - 1)))
            redirect = loc;
    } else if (R_SUCCEEDED(r) && status == 200) {
        char buf[2048];
        for (;;) {
            u32 got = 0;
            Result d = httpcDownloadData(&ctx, reinterpret_cast<u8 *>(buf), sizeof buf, &got);
            body.append(buf, got);
            if (body.size() > 64 * 1024)
                break;   // 変換の返事はこんなに大きくない
            if (d != (Result)HTTPC_RESULTCODE_DOWNLOADPENDING) {
                if (R_FAILED(d))
                    r = d;
                break;
            }
        }
    }
    httpcCloseContext(&ctx);
    return r;
}
} // namespace

bool Convert(const JpIme::U32 &typed, std::vector<JpIme::U32> &out, std::string &error) {
    out.clear();
    if (typed.empty()) {
        error = "変換するかながありません";
        return false;
    }
    if (!WifiOn()) {
        error = "Wi-Fi につながっていません";
        return false;
    }
    if (R_FAILED(httpcInit(0))) {
        error = "通信を始められません";
        return false;
    }
    const std::string query = JpIme::NetQuery(typed);
    std::string body, redirect, url;
    u32 status = 0;
    Result r = 0;
    bool ok = false;
    for (const char *scheme : {"http://", "https://"}) {
        url = std::string(scheme) + query;
        for (int hop = 0; hop < 3; hop++) {   // 転送されたら付いていく
            r = Get(url, body, status, redirect);
            if (R_FAILED(r) || redirect.empty())
                break;
            url = redirect;
        }
        if (R_SUCCEEDED(r) && status == 200) {
            ok = true;
            break;
        }
    }
    httpcExit();
    if (!ok) {
        char buf[96];
        if (R_FAILED(r))
            std::snprintf(buf, sizeof buf, "つながりません（%08lX）", (unsigned long)r);
        else
            std::snprintf(buf, sizeof buf, "変換できません（HTTP %lu）", (unsigned long)status);
        error = buf;
        return false;
    }
    std::vector<std::vector<JpIme::U32>> seg;
    if (!JpIme::ParseNet(body, seg)) {
        error = "変換の返事を読めません";
        return false;
    }
    out = JpIme::NetSentences(seg, 12);
    return !out.empty();
}
} // namespace JpNet
