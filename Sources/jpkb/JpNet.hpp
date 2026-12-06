// ネット変換（Wi-Fi）。打ったかなを Google の変換に送り、文全体の候補を返す
#pragma once

#include <string>
#include <vector>
#include "JpIme.hpp"

namespace JpNet {
// 終わるまで待つ（数秒かかることがある）。失敗したら error に理由
bool Convert(const JpIme::U32 &typed, std::vector<JpIme::U32> &out, std::string &error);
} // namespace JpNet
