// 画面描画の小さな道具（Snackworld.3gx の editor/Ui から移植）
#include "Ui.hpp"
#include "CTRPluginFrameworkImpl/Graphics/Renderer.hpp"
#include "CTRPluginFrameworkImpl/System/Screen.hpp"
#include <CTRPluginFramework.hpp>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <malloc.h>
#include <unistd.h>

extern "C" char *fake_heap_end;

using namespace CTRPluginFramework;

namespace ui {

int TextWidth(const std::string &s) { return (int)Renderer::GetTextSize(s.c_str()); } // 描画と同じ Renderer のフォントで測る

std::string FitText(const std::string &s, int maxW)
{
    if (TextWidth(s) <= maxW) return s;
    const std::string dots = "…";
    std::string out = s;
    while (!out.empty()) {
        size_t n = out.size() - 1;                         // drop one UTF-8 code point
        while (n > 0 && ((u8)out[n] & 0xC0) == 0x80) --n;
        out.erase(n);
        if (TextWidth(out + dots) <= maxW) return out + dots;
    }
    return dots;
}

// RGB565, the format CTRPF's own screens use while the game is paused
static u16 Pack(Rgb c) { return (u16)(((c.r & 0xF8) << 8) | ((c.g & 0xFC) << 3) | (c.b >> 3)); }
static Rgb Unpack(u16 v)
{
    const u8 r = (u8)((v >> 11) & 0x1F), g = (u8)((v >> 5) & 0x3F), b = (u8)(v & 0x1F);
    return { (u8)((r << 3) | (r >> 2)), (u8)((g << 2) | (g >> 4)), (u8)((b << 3) | (b >> 2)) };
}

namespace {
u32 g_canvasEpoch = 0;
struct SharedBuf { int w = 0, h = 0; std::vector<u16> px; };
SharedBuf g_bufs[3];

// nullptr when the heap has no room for it (the canvas then shows only its Clear colour and text, no crash)
u16 *SharedPixels(int w, int h)
{
    for (SharedBuf &b : g_bufs)
        if (b.w == w && b.h == h) return b.px.data();
    if (!HeapRoom((size_t)w * h * 2)) return nullptr;
    for (SharedBuf &b : g_bufs)
        if (b.px.empty()) { b.w = w; b.h = h; b.px.assign((size_t)w * h, 0); return b.px.data(); }
    // more than 3 sizes never happens in this editor; reuse the last slot
    SharedBuf &b = g_bufs[2];
    b.w = w; b.h = h; b.px.assign((size_t)w * h, 0);
    return b.px.data();
}
} // namespace

u32 CanvasEpoch() { return g_canvasEpoch; }

void ReleaseCanvasBuffers()
{
    for (SharedBuf &b : g_bufs) { b.w = b.h = 0; std::vector<u16>().swap(b.px); }
}

// The buffer is taken only when something is drawn into it (Fill / Box / Blit / Tiny ...). A canvas that only gets
// Clear + Text (the top screen: label rows) never takes one; Present fills the screen with the Clear colour instead.
Canvas::Canvas(int w, int h, bool direct) : _w(w), _h(h), _direct(direct) {}
u16 *Canvas::Px()
{
    if (_direct) return nullptr;
    if (!_px) {
        _px = SharedPixels(_w, _h);
        if (_px) std::fill(_px, _px + (size_t)_w * _h, Pack(_bg));
    }
    return _px;
}
Canvas::~Canvas() { ++g_canvasEpoch; }

void Canvas::Clear(Rgb c)
{
    _bg = c;
    if (_px) std::fill(_px, _px + (size_t)_w * _h, Pack(c));
    _text.clear();
    _fills.clear();
}

void Canvas::Put(int x, int y, Rgb c)
{
    if (x < 0 || y < 0 || x >= _w || y >= _h) return;
    if (u16 *px = Px()) px[(size_t)y * _w + x] = Pack(c);
}

void Canvas::Mix(int x, int y, Rgb c, u8 a)
{
    if (x < 0 || y < 0 || x >= _w || y >= _h || !a) return;
    u16 *const px = Px();
    if (!px) return;
    u16 &d = px[(size_t)y * _w + x];
    if (a == 255) { d = Pack(c); return; }
    const Rgb o = Unpack(d);
    d = Pack({ (u8)((c.r * a + o.r * (255 - a)) / 255), (u8)((c.g * a + o.g * (255 - a)) / 255), (u8)((c.b * a + o.b * (255 - a)) / 255) });
}

void Canvas::Fill(const Rect &r, Rgb c)
{
    const int x0 = std::max(0, r.x), y0 = std::max(0, r.y), x1 = std::min(_w, r.R()), y1 = std::min(_h, r.B());
    if (x1 <= x0 || y1 <= y0) return;
    if (_direct) { _fills.push_back({ { x0, y0, x1 - x0, y1 - y0 }, c }); return; }
    const u16 v = Pack(c);
    u16 *const px = Px();
    if (!px) return;
    for (int y = y0; y < y1; ++y) std::fill(px + (size_t)y * _w + x0, px + (size_t)y * _w + x1, v);
}

void Canvas::HLine(int x, int y, int w, Rgb c) { Fill({ x, y, w, 1 }, c); }
void Canvas::VLine(int x, int y, int h, Rgb c) { Fill({ x, y, 1, h }, c); }

void Canvas::Box(const Rect &r, Rgb c, int t)
{
    for (int i = 0; i < t; ++i) {
        HLine(r.x + i, r.y + i, r.w - 2 * i, c);
        HLine(r.x + i, r.B() - 1 - i, r.w - 2 * i, c);
        VLine(r.x + i, r.y + i, r.h - 2 * i, c);
        VLine(r.R() - 1 - i, r.y + i, r.h - 2 * i, c);
    }
}

void Canvas::Disc(int cx, int cy, int r, Rgb c)
{
    for (int y = -r; y <= r; ++y)
        for (int x = -r; x <= r; ++x) {
            const float d = std::sqrt((float)(x * x + y * y)) - (float)r + 0.5f;
            if (d <= 0) Put(cx + x, cy + y, c);
            else if (d < 1) Mix(cx + x, cy + y, c, (u8)(255 * (1 - d)));
        }
}

void Canvas::Text(int x, int y, const std::string &s, Rgb c) { if (!s.empty()) _text.push_back({ x, y, s, c }); }

void Canvas::TextC(const Rect &r, const std::string &s, Rgb c)
{
    const std::string t = FitText(s, r.w - 4);
    Text(r.x + (r.w - TextWidth(t)) / 2, r.y + (r.h - 16) / 2, t, c);
}

void Canvas::TextR(int right, int y, const std::string &s, Rgb c) { Text(right - TextWidth(s), y, s, c); }

// CTRPF 0.7.4 の Renderer で描く（日本語キーボードと同じ仕組み）。
// 一時停止中は CTRPF 専用の画面に描かれるので、閉じたあとゲームの画面に絵が残らない。
// 幅 400 は上画面、それ以外は下画面。引数の Screen は使わない
void Canvas::Present(const Screen &) const
{
    const bool top = _w >= 400;
    Renderer::SetTarget(top ? TOP : BOTTOM);
    ScreenImpl *scr = top ? ScreenImpl::Top : ScreenImpl::Bottom;
    const int sw = top ? 400 : 320;
    if (!_px) {
        // nothing but Clear + Text: fill with the Clear colour (same pixels as a cleared buffer)
        const int w = std::min(_w, sw), h = std::min(_h, 240);
        if (scr && scr->GetFormat() == GSP_RGB565_OES && scr->GetBytesPerPixel() == 2) {
            const u16 v = Pack(_bg);
            for (int x = 0; x < w; ++x) {
                u16 *col = reinterpret_cast<u16 *>(scr->GetLeftFrameBuffer(x, 0));
                for (int y = 0; y < h; ++y) col[-y] = v;
            }
        } else {
            const Rgb c = Unpack(Pack(_bg));
            Renderer::DrawRect(0, 0, w, h, Color(c.r, c.g, c.b), true);
        }
    } else if (scr && scr->GetFormat() == GSP_RGB565_OES && scr->GetBytesPerPixel() == 2) {
        // paused CTRPF screen: 240-pixel columns, y grows towards lower addresses
        const int w = std::min(_w, sw), h = std::min(_h, 240);
        for (int x = 0; x < w; ++x) {
            u16 *col = reinterpret_cast<u16 *>(scr->GetLeftFrameBuffer(x, 0));
            const u16 *src = _px + x;
            for (int y = 0; y < h; ++y, src += _w) col[-y] = *src;
        }
    } else {
        for (int y = 0; y < _h && y < 240; ++y) {
            const u16 *row = _px + (size_t)y * _w;
            int x = 0;
            while (x < _w && x < sw) {
                int e = x + 1;
                while (e < _w && e < sw && row[e] == row[x]) ++e;
                const Rgb c = Unpack(row[x]);
                Renderer::DrawRect(x, y, e - x, 1, Color(c.r, c.g, c.b), true);
                x = e;
            }
        }
    }
    for (const FillCmd &f : _fills) {
        const Rgb c = Unpack(Pack(f.c));
        Renderer::DrawRect(f.r.x, f.r.y, f.r.w, f.r.h, Color(c.r, c.g, c.b), true);
    }
    for (const TextCmd &t : _text) {
        if (t.y < 0 || t.y >= 240 || t.x >= sw) continue;
        int y = t.y;
        Renderer::DrawSysString(t.s.c_str(), std::max(0, t.x), y, sw, Color(t.c.r, t.c.g, t.c.b));
    }
}

void EndFrame()
{
    Renderer::EndFrame();
}

// ---- widgets ----
void DrawWindow(Canvas &c)
{
    c.Clear(pal::Black);
    c.Fill({ 5, 5, 310, 230 }, pal::Bg);
    c.Box({ 4, 4, 312, 232 }, pal::FrameGrey);
    c.Box({ 6, 6, 308, 228 }, pal::FrameWhite);
}

void DrawTitle(Canvas &c, const std::string &title, int underlineRight)
{
    c.Text(14, 9, title, pal::Title);
    c.HLine(10, 25, underlineRight - 10, pal::FrameWhite);
}

static void Cross(Canvas &c, const Rect &r, Rgb col, int inset)
{
    const int n = std::min(r.w, r.h) - 2 * inset;
    const int x0 = r.x + (r.w - n) / 2, y0 = r.y + (r.h - n) / 2;
    for (int i = 0; i < n; ++i) {
        c.Fill({ x0 + i, y0 + i, 1, 1 }, col);
        c.Fill({ x0 + n - 1 - i, y0 + i, 1, 1 }, col);
    }
}

void DrawCloseBox(Canvas &c, const Rect &r)
{
    c.Box(r, pal::CloseRed);
    Cross(c, r, pal::CloseRed, 6);
}

void DrawCloseFilled(Canvas &c, const Rect &r)
{
    c.Fill(r, pal::CloseFill);
    Cross(c, r, { 250, 240, 240 }, 5);
}

void DrawButton(Canvas &c, const Rect &r, const std::string &label, bool enabled)
{
    c.Fill(r, pal::BtnFill);
    c.Box(r, pal::BtnEdge);
    if (!label.empty()) c.TextC(r, label, enabled ? pal::TextDark : Rgb{ 170, 170, 170 });
}

void DrawField(Canvas &c, const Rect &r)
{
    c.Fill(r, pal::BtnFill);
    c.HLine(r.x, r.B() - 1, r.w, { 116, 116, 116 });
    c.VLine(r.R() - 1, r.y, r.h, { 116, 116, 116 });
}

void DrawGroup(Canvas &c, const Rect &r, const std::string &title)
{
    c.Box(r, pal::FrameWhite);
    if (title.empty()) return;
    const int w = TextWidth(title);
    c.Fill({ r.x + 6, r.y - 1, w + 8, 3 }, pal::Bg);
    c.Text(r.x + 10, r.y - 8, title, pal::Title);
}

void DrawFocus(Canvas &c, const Rect &r) { c.Box(r, pal::Focus, 2); }

void DrawHeaderBar(Canvas &c, Rgb color, const std::string &title, const std::string &count)
{
    c.Fill({ 6, 6, 308, 20 }, color);
    c.Text(12, 8, FitText(title, 220), { 255, 255, 255 });
    c.TextR(277, 8, count, { 255, 255, 255 });
    DrawCloseFilled(c, { 289, 8, 20, 17 });
}

void DrawSortPill(Canvas &c, const Rect &r, const std::string &label, int count, int index, Rgb dot)
{
    c.Fill(r.Inset(1), pal::PillFill);
    c.Box(r, pal::PillEdge);
    // rounded look: knock out the corner pixels
    for (const auto &p : { std::pair<int, int>{ r.x, r.y }, { r.R() - 1, r.y }, { r.x, r.B() - 1 }, { r.R() - 1, r.B() - 1 } })
        c.Fill({ p.first, p.second, 1, 1 }, pal::Bg);
    c.TextC({ r.x, r.y - 2, r.w, r.h }, label, { 205, 205, 210 });
    const int span = (count - 1) * 7;
    const int x0 = r.x + r.w / 2 - span / 2 - 10, y = r.B() - 4;
    for (int i = 0; i < count; ++i) c.Disc(x0 + i * 7, y, 2, i == index ? dot : pal::DotOff);
}

void DrawArrow(Canvas &c, const Rect &r, bool left)
{
    c.Fill(r, { 245, 245, 245 });
    const int cy = r.y + r.h / 2, cx = r.x + r.w / 2;
    for (int i = 0; i < 6; ++i) {
        const int x = left ? cx - 3 + i : cx + 2 - i;
        c.VLine(x, cy - i, 2 * i + 1, { 20, 20, 24 });
    }
}

void DrawScroll(Canvas &c, const Rect &r, float from, float to)
{
    c.Box(r, { 83, 82, 92 });
    const int x0 = r.x + 2 + (int)(from * (r.w - 4)), x1 = r.x + 2 + (int)(to * (r.w - 4));
    c.Fill({ x0, r.y + 2, std::max(4, x1 - x0), r.h - 4 }, { 211, 210, 214 });
}

// ---- input ----
Input Input::Poll()
{
    static bool wasDown = false;
    Controller::Update();
    Input in;
    static const u32 keys[] = { Key::A, Key::B, Key::X, Key::Y, Key::L, Key::R, Key::Start, Key::Select,
                                Key::DPadUp, Key::DPadDown, Key::DPadLeft, Key::DPadRight };
    for (u32 k : keys) {
        if (Controller::IsKeyPressed(static_cast<Key>(k))) in.pressed |= k; // CTRPF 0.7.4 は Key 型
        if (Controller::IsKeyDown(static_cast<Key>(k))) in.held |= k;
    }
    const bool down = Touch::IsDown();
    if (down && !wasDown) {
        const UIntVector p = Touch::GetPosition();
        in.tap = true; in.tx = (int)p.x; in.ty = (int)p.y;
    }
    wasDown = down;
    return in;
}

int MoveFocus(const std::vector<Rect> &rs, int cur, int dx, int dy)
{
    if (cur < 0 || cur >= (int)rs.size()) return rs.empty() ? -1 : 0;
    const Rect &a = rs[cur];
    const int ax = a.x + a.w / 2, ay = a.y + a.h / 2;
    int best = cur; long bestScore = 0x7FFFFFFF;
    for (int i = 0; i < (int)rs.size(); ++i) {
        if (i == cur) continue;
        const Rect &b = rs[i];
        const int bx = b.x + b.w / 2, by = b.y + b.h / 2;
        int along, across;
        bool overlap;
        if (dx) {
            along = (bx - ax) * dx;
            overlap = std::min(a.B(), b.B()) - std::max(a.y, b.y) > 0;
            across = std::abs(by - ay);
        } else {
            along = (by - ay) * dy;
            overlap = std::min(a.R(), b.R()) - std::max(a.x, b.x) > 0;
            across = std::abs(bx - ax);
        }
        if (along <= 0) continue;
        // same row / column first; otherwise the nearest one that way
        const long score = overlap ? (long)along + across / 4 : 100000L + along + 3L * across;
        if (score < bestScore) { bestScore = score; best = i; }
    }
    return best;
}

bool UiMessage(const std::string &text, bool question, bool defaultYes)
{
    Canvas c(320, 240);
    const Rect box{ 30, 60, 260, 120 };
    const Rect ok = question ? Rect{ 168, 146, 100, 22 } : Rect{ 110, 146, 100, 22 };
    const Rect no{ 52, 146, 100, 22 };
    int focus = question && !defaultYes ? 0 : 1;        // 0 = いいえ, 1 = はい / OK
    Redraw rd;
    for (;;) {
        const Input in = Input::Poll();
        if (in.pressed & (Key::DPadLeft | Key::DPadRight)) { if (question) { focus ^= 1; rd.Mark(); } }
        if (in.pressed & Key::A) return question ? focus == 1 : true;
        if (in.pressed & Key::B) return false;
        if (in.tap) {
            if (ok.Hit(in.tx, in.ty)) return true;
            if (question && no.Hit(in.tx, in.ty)) return false;
        }
        if (rd.Need()) {
            c.Clear(pal::Black);
            c.Fill(box, pal::Bg);
            c.Box(box, pal::FrameGrey);
            c.Box(box.Inset(2), pal::FrameWhite);
            // up to 4 lines, split at '\n'
            int y = box.y + 12; size_t p = 0;
            while (p <= text.size() && y < box.y + 80) {
                size_t e = text.find('\n', p);
                if (e == std::string::npos) e = text.size();
                c.Text(box.x + 12, y, FitText(text.substr(p, e - p), box.w - 24), pal::Text);
                y += 18; p = e + 1;
            }
            DrawButton(c, ok, question ? "はい" : "OK");
            if (question) DrawButton(c, no, "いいえ");
            DrawFocus(c, focus == 1 ? ok : no);
            c.Present(OSD::GetBottomScreen());
            rd.Done();
        }
        EndFrame();
    }
}

void RestoreMenuScreens()
{
    if (ScreenImpl::Top) ScreenImpl::Top->Acquire(true);
    if (ScreenImpl::Bottom) ScreenImpl::Bottom->Acquire(true);
}

size_t FreeHeapBytes()
{
    const struct mallinfo mi = mallinfo();
    const char *top = static_cast<const char *>(sbrk(0));
    const size_t tail = (top != (const char *)-1 && fake_heap_end > top) ? (size_t)(fake_heap_end - top) : 0;
    return tail + (size_t)mi.fordblks;
}

bool HeapRoom(size_t bytes)
{
    constexpr size_t kReserve = 64u * 1024;
    const char *top = static_cast<const char *>(sbrk(0));
    if (top != (const char *)-1 && fake_heap_end > top && (size_t)(fake_heap_end - top) >= bytes + kReserve) return true;
    void *p = std::malloc(bytes + kReserve);
    if (!p) return false;
    std::free(p);
    return true;
}

} // namespace ui
