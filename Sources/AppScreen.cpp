// ランダマイザーの設定画面（元の exe の画面をまねて、タブごとに項目を並べる）
// 下画面: タブ・項目・ボタン / 上画面: 選んでいる項目の説明と今の状態
#include <3ds.h>
#include "App.hpp"
#include "Ui.hpp"

namespace SW {
namespace App {
using namespace CTRPluginFramework;
using rnd::Options;
using ui::Canvas;
using ui::Rect;
using ui::Rgb;
namespace pal = ui::pal;

namespace {
constexpr int kRowY = 56, kRowH = 20, kRows = 7;
const Rect kClose{289, 8, 20, 17};
const Rect kBtnSeed{10, 206, 96, 22}, kBtnPreset{112, 206, 96, 22}, kBtnGen{214, 206, 96, 22};
Rect TabRect(int i) { return {10 + i * 75, 30, 73, 20}; }

struct State {
    int tab = 0, focus = 0, scroll = 0;
    int sdMb = -1;
    std::vector<int> rows;   // 今のタブの項目番号
};

void BuildRows(State &st) {
    st.rows.clear();
    for (int i = 0; i < ItemCount(); i++) if (Items()[i].tab == st.tab && Shown(Items()[i])) st.rows.push_back(i);
    if (st.focus >= int(st.rows.size())) st.focus = int(st.rows.size()) - 1;
    if (st.focus < 0) st.focus = 0;
    if (st.focus < st.scroll) st.scroll = st.focus;
    if (st.focus >= st.scroll + kRows) st.scroll = st.focus - kRows + 1;
}

int FieldWidth(Kind k) {
    switch (k) {
    case Kind::Mode3:
    case Kind::Stat3: return 132;
    case Kind::Rand2: return 92;
    case Kind::Percent: return 80;
    case Kind::Check: return 52;
    }
    return 80;
}
Rect RowRect(int slot) { return {10, kRowY + slot * kRowH, 292, kRowH - 2}; }
Rect FieldRect(const Item &it, int slot) {
    const int w = FieldWidth(it.kind);
    return {300 - w, kRowY + slot * kRowH, w, kRowH - 2};
}

// 値を変える（dir = +1 / -1）。Percent は 5 ずつ
void Change(const Item &it, int dir) {
    Options &o = Opt();
    const int n = ValueCount(it), v = it.get(o);
    if (it.kind == Kind::Percent) {
        int nv = v + dir * 5;
        it.set(o, nv < 0 ? 0 : nv > 100 ? 100 : nv);
    } else {
        it.set(o, (v + dir + n) % n);
    }
    Save();
}

void EnterPercent(const Item &it) {
    Keyboard kb(std::string(it.label) + "\n0〜100 で入力（0 は変更しない）");
    kb.IsHexadecimal(false);
    u32 v = u32(it.get(Opt()));
    if (kb.Open(v, v) == 0) {
        it.set(Opt(), int(v > 100 ? 100 : v));
        Save();
    }
}

void SeedMenu() {
    Keyboard kb(Utils::Format("シード: %lu\n生成するたびに新しいシードになります\n前と同じ結果を作り直す時は、そのシードを数字で入力\n（次の 1 回の生成だけ、そのシードを使います）", (unsigned long)Opt().seed),
                {"新しいシードにする", "数字で入力する", "やめる"});
    const int r = kb.Open();
    if (r == 0) NewSeed();
    else if (r == 1) {
        Keyboard num("シードを入力（0〜4294967295）");
        num.IsHexadecimal(false);
        u32 v = Opt().seed;
        if (num.Open(v, v) == 0) FixSeed(v);
    }
}

void PresetMenu() {
    Keyboard kb("おまかせ設定", {"全部ランダム（おすすめ）", "全部「変更しない」に戻す", "やめる"});
    const int r = kb.Open();
    if (r == 0) PresetAllRandom();
    else if (r == 1) PresetClear();
}

void DrawTop(const State &st) {
    Canvas top(400, 240);
    top.Clear(pal::Bg);
    top.Text(12, 6, std::string("3ds-Randomizer ") + PLUGIN_VERSION, pal::Title);
    top.TextR(390, 6, "妖怪ウォッチ2 真打", pal::TextDim);
    top.Text(12, 24, std::string("―――――――――――――――――――――――――――――"), pal::FrameGrey);
    if (!st.rows.empty()) {
        const Item &it = Items()[st.rows[st.focus]];
        top.Text(12, 42, it.label, pal::Accent);
        const std::string help = Help(it);
        int y = 64;
        for (size_t p = 0; p <= help.size() && y < 150;) {
            size_t e = help.find('\n', p);
            if (e == std::string::npos) e = help.size();
            top.Text(16, y, ui::FitText(help.substr(p, e - p), 372), pal::Text);
            y += 18;
            p = e + 1;
        }
        std::string now = "今の値: " + ValueText(it, it.get(Opt()));
        if (!Enabled(it)) now += Utils::Format("（「%s」が変更しないので無効）", Items()[it.parent].label);
        top.Text(16, 156, ui::FitText(now, 372), Enabled(it) ? pal::Green : pal::TextDim);
    }
    top.Text(12, 178, Utils::Format("シード: %lu", (unsigned long)Opt().seed), pal::Text);
    top.Text(200, 178, Utils::Format("変える項目: %d 個", ChangedCount()), pal::Text);
    top.Text(12, 197, st.sdMb >= 0 ? Utils::Format("SD の生成済み fa: あり（%d MB）", st.sdMb) : std::string("SD の生成済み fa: なし"),
             st.sdMb >= 0 ? pal::Green : pal::TextDim);
    top.Text(12, 218, "↑↓選ぶ ←→変える L/Rタブ Yシード STARTで生成 B閉じる", pal::TextDim);
    top.Present(OSD::GetTopScreen());
}

void DrawBottom(const State &st) {
    Canvas c(320, 240);
    ui::DrawWindow(c);
    c.Text(14, 9, "ランダマイザー設定", pal::Title);
    ui::DrawCloseBox(c, kClose);
    for (int i = 0; i < 4; i++) {
        const Rect r = TabRect(i);
        const bool on = i == st.tab;
        c.Fill(r, on ? pal::Accent : pal::PillFill);
        c.Box(r, on ? pal::Accent : pal::PillEdge);
        c.TextC(r, kTabNames[i], on ? Rgb{255, 255, 255} : pal::TextDim);
    }
    c.HLine(10, 51, 300, pal::Accent);

    for (int slot = 0; slot < kRows; slot++) {
        const int k = st.scroll + slot;
        if (k >= int(st.rows.size())) break;
        const Item &it = Items()[st.rows[k]];
        const bool en = Enabled(it), focused = k == st.focus;
        const Rect row = RowRect(slot), field = FieldRect(it, slot);
        if (focused) c.Fill(row, pal::SubFill);
        const int lx = it.parent >= 0 ? 26 : 16;
        if (it.parent >= 0) c.Text(14, row.y + 1, "└", pal::TextDim);   // 上の項目に付いている項目
        c.Text(lx, row.y + 1, ui::FitText(it.label, field.x - lx - 6), en ? pal::Text : pal::TextDim);
        const int v = it.get(Opt());
        if (en) ui::DrawField(c, field);
        else c.Box(field, pal::CellEdge);
        const Rgb vc = !en ? pal::TextDim : v == 0 ? pal::TextDark : pal::ValueBlue;
        c.TextC(field, ValueText(it, v), vc);
        if (focused) ui::DrawFocus(c, {field.x - 2, field.y - 2, field.w + 4, field.h + 4});
    }
    // スクロールの印
    if (int(st.rows.size()) > kRows) {
        const int h = kRows * kRowH, total = int(st.rows.size());
        const int y0 = kRowY + h * st.scroll / total, y1 = kRowY + h * (st.scroll + kRows) / total;
        c.Fill({305, kRowY, 3, h}, pal::CellEdge);
        c.Fill({305, y0, 3, y1 - y0}, pal::FrameWhite);
    }
    ui::DrawButton(c, kBtnSeed, "Y シード");
    ui::DrawButton(c, kBtnPreset, "X おまかせ");
    c.Fill(kBtnGen, pal::Accent);
    c.Box(kBtnGen, pal::SubEdge);
    c.TextC(kBtnGen, "START 生成", {255, 255, 255});
    c.Present(OSD::GetBottomScreen());
}
} // namespace

void OpenScreenEntry(MenuEntry *) {
    State st;
    Opt();
    st.sdMb = GeneratedSizeMb();
    BuildRows(st);
    ui::Redraw rd;
    bool done = false;
    while (!done) {
        const ui::Input in = ui::Input::Poll();
        const int count = int(st.rows.size());
        const Item *cur = count ? &Items()[st.rows[st.focus]] : nullptr;
        bool changed = true;
        enum class Act { None, Seed, Preset, Gen } act = Act::None;

        if (in.pressed & Key::B) done = true;
        else if (in.pressed & Key::DPadUp) { if (st.focus > 0) st.focus--; }
        else if (in.pressed & Key::DPadDown) { if (st.focus + 1 < count) st.focus++; }
        else if ((in.pressed & Key::DPadLeft) && cur && Enabled(*cur)) Change(*cur, -1);
        else if ((in.pressed & Key::DPadRight) && cur && Enabled(*cur)) Change(*cur, +1);
        else if ((in.pressed & Key::A) && cur && Enabled(*cur)) {
            if (cur->kind == Kind::Percent) EnterPercent(*cur);
            else Change(*cur, +1);
        }
        else if (in.pressed & Key::L) { st.tab = (st.tab + 3) % 4; st.focus = st.scroll = 0; }
        else if (in.pressed & Key::R) { st.tab = (st.tab + 1) % 4; st.focus = st.scroll = 0; }
        else if (in.pressed & Key::Y) act = Act::Seed;
        else if (in.pressed & Key::X) act = Act::Preset;
        else if (in.pressed & Key::Start) act = Act::Gen;
        else if (in.tap) {
            if (kClose.Hit(in.tx, in.ty)) done = true;
            else if (kBtnSeed.Hit(in.tx, in.ty)) act = Act::Seed;
            else if (kBtnPreset.Hit(in.tx, in.ty)) act = Act::Preset;
            else if (kBtnGen.Hit(in.tx, in.ty)) act = Act::Gen;
            else {
                bool hit = false;
                for (int i = 0; i < 4 && !hit; i++)
                    if (TabRect(i).Hit(in.tx, in.ty)) { hit = true; if (st.tab != i) { st.tab = i; st.focus = st.scroll = 0; } }
                for (int slot = 0; slot < kRows && !hit; slot++) {
                    const int k = st.scroll + slot;
                    if (k >= count || !RowRect(slot).Hit(in.tx, in.ty)) continue;
                    hit = true;
                    const Item &it = Items()[st.rows[k]];
                    // 選んでいる行の値を触ったら変える。他の行なら選ぶだけ
                    if (k == st.focus && FieldRect(it, slot).Hit(in.tx, in.ty) && Enabled(it)) {
                        if (it.kind == Kind::Percent) EnterPercent(it);
                        else Change(it, +1);
                    }
                    st.focus = k;
                }
                changed = hit;
            }
        } else changed = false;

        if (act == Act::Seed) SeedMenu();
        else if (act == Act::Preset) PresetMenu();
        else if (act == Act::Gen) {
            Generate();   // 再起動を選べば戻ってこない
            st.sdMb = GeneratedSizeMb();
        }
        if (changed || act != Act::None) {
            BuildRows(st);
            rd.Mark();
        }
        if (rd.Need() && !done) {
            DrawTop(st);
            DrawBottom(st);
            rd.Done();
        }
        ui::EndFrame();
    }
    Save();
    ui::ReleaseCanvasBuffers();
    ui::RestoreMenuScreens();
}
} // namespace App
} // namespace SW
