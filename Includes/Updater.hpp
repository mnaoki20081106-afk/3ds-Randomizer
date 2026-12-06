#pragma once

#include <CTRPluginFramework.hpp>

#ifndef PLUGIN_VERSION
#define PLUGIN_VERSION "dev"
#endif

namespace SW {
namespace Updater {
    // 3gx のファイル名（/luma/plugins/0004000000155100/ に置く）
    constexpr const char *kPluginFile = "3ds-Randomizer.3gx";
    // 追加データの一覧（置き場所・SHA-256・サイズ）。Release に置く
    constexpr const char *kDataManifest = "data-manifest.txt";
    constexpr const char *kReleaseBase =
        "https://github.com/mnaoki20081106-afk/3ds-Randomizer/releases/latest/download/";

    // メニューの「3gxを更新」
    void Run(CTRPluginFramework::MenuEntry *entry);

    // 終了時の後片付け（ソケットとバッファ）
    void Shutdown(void);
} // namespace Updater
} // namespace SW
