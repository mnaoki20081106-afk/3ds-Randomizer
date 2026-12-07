// ランダム化の結果を検索する画面（カスタム描画）
#pragma once
#include <CTRPluginFramework.hpp>
#include "Search.hpp"

namespace SW {
namespace App {
// 検索用ファイルを開いた状態で呼ぶ。B か × で閉じるまで戻らない
void RunSearchScreen(rnd::IndexReader &ir, size_t total);
} // namespace App
} // namespace SW
