// 画面描画の小さな道具（Snackworld.3gx の editor/Ui から移植。絵の表示などは外した）
#pragma once

#include <3ds/types.h>
#include <string>
#include <vector>

namespace CTRPluginFramework { class Screen; }

namespace ui {

struct Rgb { u8 r, g, b; };

struct Rect {
    int x = 0, y = 0, w = 0, h = 0;
    bool Hit(int px, int py) const { return px >= x && py >= y && px < x + w && py < y + h; }
    int R() const { return x + w; }
    int B() const { return y + h; }
    Rect Inset(int d) const { return { x + d, y + d, w - 2 * d, h - 2 * d }; }
};

namespace pal {
    constexpr Rgb Black      { 0, 0, 0 };
    constexpr Rgb Bg         { 8, 7, 12 };
    constexpr Rgb FrameGrey  { 87, 86, 90 };
    constexpr Rgb FrameWhite { 213, 212, 214 };
    constexpr Rgb Title      { 228, 228, 230 };
    constexpr Rgb Text       { 232, 232, 232 };
    constexpr Rgb TextDim    { 150, 150, 156 };
    constexpr Rgb TextDark   { 70, 70, 72 };
    constexpr Rgb BtnFill    { 246, 246, 246 };
    constexpr Rgb BtnEdge    { 110, 110, 113 };
    constexpr Rgb FieldGrey  { 214, 214, 214 };
    constexpr Rgb Focus      { 90, 195, 250 };    // 選んでいる枠（明るい水色）
    constexpr Rgb Unsaved    { 90, 195, 250 };
    constexpr Rgb CloseRed   { 160, 55, 55 };
    constexpr Rgb CloseFill  { 170, 41, 38 };
    constexpr Rgb Accent     { 30, 128, 205 };    // 基調の青（白い文字が読める濃さ）
    constexpr Rgb HeadBlue   { 73, 146, 228 };
    constexpr Rgb SubEdge    { 28, 72, 115 };
    constexpr Rgb SubFill    { 12, 22, 36 };     // 選んでいる行
    constexpr Rgb CellEdge   { 64, 63, 69 };
    constexpr Rgb CellFill   { 16, 15, 21 };
    constexpr Rgb PillFill   { 28, 28, 38 };
    constexpr Rgb PillEdge   { 80, 79, 88 };
    constexpr Rgb DotOff     { 88, 88, 98 };
    constexpr Rgb Label      { 70, 130, 210 };   // top-screen labels
    constexpr Rgb ValueBlue  { 18, 96, 178 };    // 明るい欄の中の、変える値の文字
    constexpr Rgb Green      { 108, 191, 110 };
}

// Text is drawn with the CTRPF system font after the pixel buffer has been copied to the screen.
int  TextWidth(const std::string &s);
std::string FitText(const std::string &s, int maxW);        // cuts and appends "…"

class Canvas {
public:
    // Pixels live in one shared RGB565 buffer per size (400x240 / 320x240), not per screen: nested screens
    // reuse it, which keeps the editor inside the plugin heap. Draw everything again before each Present.
    // direct: ピクセルバッファを使わず、塗りつぶしを Present の時に直接描く（長方形と文字だけの画面用。メモリを使わない）
    Canvas(int w, int h, bool direct = false);
    ~Canvas();
    Canvas(const Canvas &) = delete;
    Canvas &operator=(const Canvas &) = delete;
    int W() const { return _w; }
    int H() const { return _h; }
    void Clear(Rgb c);
    void Fill(const Rect &r, Rgb c);
    void Box(const Rect &r, Rgb c, int thick = 1);
    void HLine(int x, int y, int w, Rgb c);
    void VLine(int x, int y, int h, Rgb c);
    void Disc(int cx, int cy, int r, Rgb c);
    void Text(int x, int y, const std::string &s, Rgb c);
    void TextC(const Rect &r, const std::string &s, Rgb c);   // centred in r
    void TextR(int right, int y, const std::string &s, Rgb c);
    void Present(const CTRPluginFramework::Screen &scr) const;
private:
    void Put(int x, int y, Rgb c);
    void Mix(int x, int y, Rgb c, u8 a);
    struct TextCmd { int x, y; std::string s; Rgb c; };
    struct FillCmd { Rect r; Rgb c; };
    bool _direct = false;
    std::vector<FillCmd> _fills;
    u16 *Px();                       // pixel buffer, taken from the shared pool on the first pixel operation
    int _w, _h;
    u16 *_px = nullptr;              // nullptr while only Clear + Text were used (top screen: no 192 KB buffer)
    Rgb _bg{ 0, 0, 0 };              // Clear colour while there is no buffer
    std::vector<TextCmd> _text;
};

// 1フレーム分の描画を画面に出す（CTRPF 0.7.4 の Renderer::EndFrame）
void EndFrame();

// ---- widgets (layout constants come from the approved mock, 320x240) ----
void DrawWindow(Canvas &c);
void DrawTitle(Canvas &c, const std::string &title, int underlineRight);
void DrawCloseBox(Canvas &c, const Rect &r);                 // red outline + red x (edit screens)
void DrawCloseFilled(Canvas &c, const Rect &r);              // red filled + white x (list headers)
void DrawButton(Canvas &c, const Rect &r, const std::string &label, bool enabled = true);
void DrawField(Canvas &c, const Rect &r);                    // white value field
void DrawGroup(Canvas &c, const Rect &r, const std::string &title);
void DrawFocus(Canvas &c, const Rect &r);                    // orange 2px, inside r
void DrawHeaderBar(Canvas &c, Rgb color, const std::string &title, const std::string &count);
void DrawSortPill(Canvas &c, const Rect &r, const std::string &label, int count, int index, Rgb dot);
void DrawArrow(Canvas &c, const Rect &r, bool left);
void DrawScroll(Canvas &c, const Rect &r, float from, float to);

// ---- input ----
struct Input {
    u32 pressed = 0;          // edge-triggered keys
    u32 held = 0;
    bool tap = false;         // touch went down this frame
    int tx = 0, ty = 0;
    static Input Poll();
};

// Spatial focus move among rects (dx/dy = -1/0/1). Returns `cur` when nothing lies that way.
int MoveFocus(const std::vector<Rect> &rects, int cur, int dx, int dy);

// Draw-twice helper for the double-buffered OSD.
// Bumped whenever a Canvas goes away (a nested screen closed): the screens share one pixel buffer per size,
// so the screen underneath has to draw itself again.
u32 CanvasEpoch();
// Frees the shared pixel buffers. Only when no Canvas exists (editor closed).
void ReleaseCanvasBuffers();

struct Redraw {
    int left = 2;
    u32 seen = CanvasEpoch();
    void Mark() { left = 2; }
    bool Need() const { return left > 0 || seen != CanvasEpoch(); }
    void Done() { seen = CanvasEpoch(); if (left > 0) --left; }
};

// Shows a message on the bottom screen in the editor style until A/B/tap. Yes/No when `question`.
// defaultYes: 最初から「はい」を選んでおく
bool UiMessage(const std::string &text, bool question = false, bool defaultYes = false);

// 全面に描いた後、CTRPF のメニュー画面（一時停止中のゲーム画面を暗くしたもの）に戻す
void RestoreMenuScreens();
// 大きな確保の前に、空きがあるか確かめる（64KB は残す）
bool HeapRoom(size_t bytes);
size_t FreeHeapBytes();

} // namespace ui
