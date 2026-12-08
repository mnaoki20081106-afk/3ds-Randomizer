// メニューの下の帯（ゲームの略称とランダム化の状態）。CTRPF（ビルド済みのライブラリ）の Window::Draw() を
// リンカーの --wrap で横取りして、上画面の枠（TopWindow: x 30・y 20・幅 340・高さ 200）を描いた後に、
// その下に同じ幅の帯を描く。Makefile の LDFLAGS を参照
// 描画は CTRPF の別のスレッドで毎フレーム呼ばれるので、ここでは SD を見ない（状態は App が置いた値を読むだけ）
#include <3ds.h>
#include <cstdio>

#include "CTRPluginFramework/Graphics/Color.hpp"
#include "CTRPluginFramework/System/Rect.hpp"
#include "CTRPluginFrameworkImpl/Graphics/Renderer.hpp"
#include "CTRPluginFrameworkImpl/Graphics/Window.hpp"
#include "CTRPluginFrameworkImpl/Preferences.hpp"
#include "App.hpp"
#include "Game.hpp"

using namespace CTRPluginFramework;

namespace {
// 帯の位置: 枠（y 20〜219）の 2 ドット下から、画面の下の端（239）まで。左右は枠と同じ
constexpr int kX = 30, kW = 340, kY = 222, kH = 18;
constexpr int kPad = 8;   // 左右の文字の余白（枠の題名と同じくらい）

// 状態の丸（直径 8）
void DrawDot(int cx, int cy, const Color &c) {
    for (int y = -4; y < 4; y++)
        for (int x = -4; x < 4; x++) {
            const int dx = 2 * x + 1, dy = 2 * y + 1;   // 中心からの距離（半ドット単位）
            if (dx * dx + dy * dy <= 64) Renderer::DrawPixel(cx + x, cy + y, c);
        }
}

void DrawBand() {
    const SW::Game::Info &game = SW::Game::Current();
    if (!game.randomizer || !game.shortName || !*game.shortName) return;
    const FwkSettings &s = Preferences::Settings;
    const IntRect band(kX, kY, kW, kH);
    Renderer::DrawRect2(band, s.BackgroundMainColor, s.BackgroundSecondaryColor);
    Renderer::DrawRect(band, s.BackgroundBorderColor, false);

    // 左: 「title：」とゲームの略称
    static char title[48];
    if (!title[0]) std::snprintf(title, sizeof title, "title：%s", game.shortName);
    int y = kY + 1;
    Renderer::DrawSysString(title, kX + kPad, y, kX + kW - kPad, s.MainTextColor);

    // 右: 状態（丸の色で見分ける）
    const char *text;
    Color dot;
    switch (SW::App::CurrentBandState()) {
    case SW::App::BandState::Applied: text = "ランダマイザ適用中"; dot = Color(0x47, 0x78, 0xFF); break;
    case SW::App::BandState::NextApply: text = "次回起動で適用"; dot = Color(0xFF, 0xB4, 0x3C); break;
    case SW::App::BandState::NextOriginal: text = "次回起動で元に戻る"; dot = Color(0xFF, 0xB4, 0x3C); break;
    default: text = "ランダマイザ未適用"; dot = Color(0x80, 0x80, 0x80); break;
    }
    const int textW = int(Renderer::GetTextSize(text) + 0.5f);
    const int textX = kX + kW - kPad - textW;
    DrawDot(textX - 8, kY + kH / 2, dot);
    y = kY + 1;
    Renderer::DrawSysString(text, textX, y, kX + kW - 2, s.MainTextColor);
}
} // namespace

// CTRPluginFramework::Window::Draw() const（メニューの一覧・メッセージの上画面の枠）
extern "C" void __real__ZNK18CTRPluginFramework6Window4DrawEv(const Window *self);
extern "C" void __wrap__ZNK18CTRPluginFramework6Window4DrawEv(const Window *self) {
    __real__ZNK18CTRPluginFramework6Window4DrawEv(self);
    if (self == &Window::TopWindow) DrawBand();
}
