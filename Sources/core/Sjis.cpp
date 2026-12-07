#include "Sjis.hpp"

namespace rnd {
namespace {
void PutUtf8(std::string &o, uint32_t c) {
    if (c < 0x80) o += char(c);
    else if (c < 0x800) { o += char(0xC0 | (c >> 6)); o += char(0x80 | (c & 0x3F)); }
    else { o += char(0xE0 | (c >> 12)); o += char(0x80 | ((c >> 6) & 0x3F)); o += char(0x80 | (c & 0x3F)); }
}
} // namespace

std::string SjisToUtf8(const char *s, size_t n) {
    std::string o;
    o.reserve(n * 3 / 2);
    for (size_t i = 0; i < n; i++) {
        const uint8_t b = uint8_t(s[i]);
        if (b < 0x80) { o += char(b); continue; }
        if (b >= 0xA1 && b <= 0xDF) { PutUtf8(o, 0xFF61 + (b - 0xA1)); continue; }   // 半角カナ
        if (SjisLead(b) && i + 1 < n) {
            const uint16_t c = SjisChar(b, uint8_t(s[i + 1]));
            if (c) { PutUtf8(o, c); i++; continue; }
        }
        o += '?';
    }
    return o;
}

std::string StripRuby(const std::string &s) {
    // [漢字/かな] → 漢字。'[' '/' ']' は UTF-8 の多バイト文字の中には出ないので、そのまま探せる
    std::string o;
    o.reserve(s.size());
    size_t i = 0;
    while (i < s.size()) {
        if (s[i] == '[') {
            const size_t slash = s.find('/', i + 1), close = s.find(']', i + 1);
            if (slash != std::string::npos && close != std::string::npos && slash < close && s.find('[', i + 1) > close) {
                o.append(s, i + 1, slash - i - 1);
                i = close + 1;
                continue;
            }
        }
        o += s[i++];
    }
    return o;
}
} // namespace rnd
