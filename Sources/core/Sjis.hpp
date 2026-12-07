// Shift-JIS（cp932。ゲームの文字）→ UTF-8（CTRPF の表示）
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>

namespace rnd {
uint16_t SjisChar(uint8_t lead, uint8_t trail);   // 0 = 割り当てなし（SjisTable.cpp）
bool SjisLead(uint8_t b);
// 読めない文字は「?」にする
std::string SjisToUtf8(const char *s, size_t n);
// ふりがなの印「[漢字/かな]」を「漢字」にする（UTF-8 の文字列に）
std::string StripRuby(const std::string &s);
} // namespace rnd
