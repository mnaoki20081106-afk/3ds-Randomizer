// ランダム化の結果を検索する画面（設定画面と同じ見た目で描く）
// 下画面: 条件の一覧（種族・ランク・レアリティ・スキル・技）と「結果を見る」/ 上画面: 今の条件と当てはまる妖怪
// 結果の一覧では、上画面に選んでいる妖怪の詳しい中身を出す。検索用ファイル（search_index.txt）を 1 行ずつ読む
#include <3ds.h>
#include <cstdlib>
#include <map>
#include "Game.hpp"
#include "SearchScreen.hpp"
#include "Ui.hpp"

namespace SW {
namespace App {
using namespace CTRPluginFramework;
using ui::Canvas;
using ui::Rect;
using ui::Rgb;
namespace pal = ui::pal;

namespace {
constexpr Rgb kWhite{255, 255, 255};
const Rect kClose{289, 8, 20, 17};

// 十字キーを押しっぱなしにした時の繰り返し
struct Repeat {
    int t = 0;
    bool Step(const ui::Input &in, u32 key) {
        if (in.pressed & key) { t = 0; return true; }
        if (!(in.held & key)) return false;
        return ++t > 18 && t % 3 == 0;
    }
};

// 上画面に何行かの文字（長い行は切る）
void TopLines(Canvas &top, int y, const std::string &text, Rgb c, int step = 17, int maxY = 214) {
    for (size_t p = 0; p <= text.size() && y <= maxY;) {
        size_t e = text.find('\n', p);
        if (e == std::string::npos) e = text.size();
        top.Text(14, y, ui::FitText(text.substr(p, e - p), 374), c);
        y += step;
        p = e + 1;
    }
}
void TopHeader(Canvas &top, const std::string &title) {
    top.Clear(pal::Bg);
    top.Text(12, 6, title, pal::Title);
    top.TextR(390, 6, "ネタバレ注意", {230, 120, 120});
    top.Text(12, 22, "―――――――――――――――――――――――――――――", pal::FrameGrey);
}

// 縦のスクロールの印
void VScroll(Canvas &c, int x, int y, int h, int first, int shown, int total) {
    if (total <= shown) return;
    const int y0 = y + h * first / total, y1 = y + h * (first + shown) / total;
    c.Fill({x, y, 3, h}, pal::CellEdge);
    c.Fill({x, y0, 3, y1 - y0 < 4 ? 4 : y1 - y0}, pal::FrameWhite);
}

// ---------------------------------------------------------------------------
// 一覧の画面（値を選ぶ・結果を見る で共通）
// ---------------------------------------------------------------------------
constexpr int kListY = 32, kListH = 19, kListRows = 9;
Rect ListRow(int slot) { return {10, kListY + slot * kListH, 292, kListH - 1}; }
const Rect kListBtnBack{10, 206, 300, 22};

struct ListView {
    int focus = 0, scroll = 0;
    void Clamp(int count) {
        if (focus >= count) focus = count - 1;
        if (focus < 0) focus = 0;
        if (focus < scroll) scroll = focus;
        if (focus >= scroll + kListRows) scroll = focus - kListRows + 1;
        if (scroll < 0) scroll = 0;
    }
};

// 下画面に一覧を描く。right は行の右に出す文字（体数など）
void DrawList(Canvas &c, const std::string &title, const std::vector<std::string> &labels, const std::vector<std::string> &right,
              const ListView &v, int current, const std::string &backLabel) {
    ui::DrawWindow(c);
    c.Text(14, 9, ui::FitText(title, 268), pal::Title);
    ui::DrawCloseBox(c, kClose);
    c.HLine(10, 28, 300, pal::Accent);
    for (int slot = 0; slot < kListRows; slot++) {
        const int k = v.scroll + slot;
        if (k >= int(labels.size())) break;
        const Rect r = ListRow(slot);
        const bool focused = k == v.focus;
        if (focused) c.Fill(r, pal::SubFill);
        const int rw = right.empty() || right[k].empty() ? 0 : ui::TextWidth(right[k]) + 8;
        c.Text(16, r.y + 1, ui::FitText(labels[k], 280 - rw), k == current ? pal::Focus : pal::Text);
        if (rw) c.TextR(296, r.y + 1, right[k], pal::TextDim);
        if (focused) c.Box(r, pal::Focus, 2);
    }
    VScroll(c, 305, kListY, kListRows * kListH, v.scroll, kListRows, int(labels.size()));
    ui::DrawButton(c, kListBtnBack, backLabel);
}

// 共通の操作。戻り値: 1 = A で決めた（v.focus）、-1 = 閉じた、0 = それ以外
int ListInput(const ui::Input &in, ListView &v, int count, Repeat &up, Repeat &down, bool &changed) {
    changed = true;
    if (in.pressed & Key::B) return -1;
    if (up.Step(in, Key::DPadUp)) { v.focus = v.focus > 0 ? v.focus - 1 : count - 1; }
    else if (down.Step(in, Key::DPadDown)) { v.focus = v.focus + 1 < count ? v.focus + 1 : 0; }
    else if (in.pressed & (Key::DPadLeft | Key::L)) v.focus -= kListRows;
    else if (in.pressed & (Key::DPadRight | Key::R)) v.focus += kListRows;
    else if (in.pressed & Key::A) return count > 0 ? 1 : 0;
    else if (in.tap) {
        if (kClose.Hit(in.tx, in.ty) || kListBtnBack.Hit(in.tx, in.ty)) return -1;
        for (int slot = 0; slot < kListRows; slot++) {
            const int k = v.scroll + slot;
            if (k < count && ListRow(slot).Hit(in.tx, in.ty)) {
                if (k == v.focus) return 1;   // 選んでいる行をもう一度タッチで決める
                v.focus = k;
            }
        }
    } else changed = false;
    if (v.focus < 0) v.focus = 0;
    v.Clamp(count);
    return 0;
}

// 探す時の比べ方: カタカナはひらがなにそろえる（「ふしぎ」で「フシギ」も当たる）
std::string Fold(const std::string &s) {
    std::string o;
    o.reserve(s.size());
    for (size_t i = 0; i < s.size();) {
        const u8 c = u8(s[i]);
        if (c == 0xE3 && i + 2 < s.size()) {
            u32 cp = ((c & 0x0F) << 12) | ((u8(s[i + 1]) & 0x3F) << 6) | (u8(s[i + 2]) & 0x3F);
            if (cp >= 0x30A1 && cp <= 0x30F6) cp -= 0x60;
            o += char(0xE0 | (cp >> 12)); o += char(0x80 | ((cp >> 6) & 0x3F)); o += char(0x80 | (cp & 0x3F));
            i += 3;
            continue;
        }
        o += s[i++];
    }
    return o;
}

// 値を選ぶ。選んだら index を変えて true。canFind: Y で名前の一部から探せる（数が多い一覧）
bool PickValue(const std::string &title, const std::string &help, const std::vector<std::string> &labels,
               const std::vector<std::string> &right, int &index, bool canFind) {
    std::string find;               // 探している文字（空 = 全部）
    std::vector<int> shown;         // 出している行（labels の番号）
    std::vector<std::string> sl, sr;
    auto Filter = [&]() {
        shown.clear(); sl.clear(); sr.clear();
        const std::string f = Fold(find);
        for (int i = 0; i < int(labels.size()); i++) {
            if (!f.empty() && Fold(labels[i]).find(f) == std::string::npos) continue;
            shown.push_back(i);
            sl.push_back(labels[i]);
            sr.push_back(right[i]);
        }
    };
    Filter();
    ListView v;
    v.focus = index;
    v.Clamp(int(sl.size()));
    Repeat up, down;
    ui::Redraw rd;
    for (;;) {
        const ui::Input in = ui::Input::Poll();
        bool changed = false;
        if (canFind && (in.pressed & Key::Y)) {
            Keyboard kb("名前の一部を入れてください（ひらがな・カタカナどちらでも）");
            std::string s = find;
            if (kb.Open(s, find) >= 0) {
                find = s;
                Filter();
                v = ListView();
            }
            rd.Mark();
            ui::EndFrame();
            continue;
        }
        if (canFind && (in.pressed & Key::X) && !find.empty()) {
            find.clear();
            Filter();
            v = ListView();
            for (int k = 0; k < int(shown.size()); k++) if (shown[k] == index) v.focus = k;
            v.Clamp(int(sl.size()));
            rd.Mark();
        }
        const int r = ListInput(in, v, int(sl.size()), up, down, changed);
        if (r < 0) return false;
        if (r > 0) { index = shown[v.focus]; return true; }
        if (changed) rd.Mark();
        if (rd.Need()) {
            Canvas top(400, 240, true);
            TopHeader(top, title);
            TopLines(top, 34, help, pal::Text);
            int y = 96;
            if (canFind) {
                top.Text(14, y, ui::FitText(find.empty() ? std::string("Y で名前の一部から探せます")
                                                         : Utils::Format("「%s」で探しています: %u 件", find.c_str(), unsigned(sl.size())), 374),
                         find.empty() ? pal::TextDim : pal::Accent);
                y += 22;
            }
            top.Text(14, 150, ui::FitText("今: " + labels[index < int(labels.size()) ? index : 0], 374), pal::Green);
            if (!sl.empty()) top.Text(14, 172, ui::FitText("選んでいるもの: " + sl[v.focus], 374), pal::Focus);
            else top.Text(14, 172, "当てはまる名前がありません", Rgb{230, 120, 120});
            top.Text(12, 218, canFind ? (find.empty() ? "↑↓選ぶ ←→ページ A決める Y探す B戻る" : "↑↓選ぶ ←→ページ A決める Y探し直す X全部出す B戻る")
                                      : "↑↓選ぶ ←→/L/Rページ A決める B戻る", pal::TextDim);
            top.Present(OSD::GetTopScreen());
            Canvas c(320, 240);
            int cur = -1;
            for (int k = 0; k < int(shown.size()); k++) if (shown[k] == index) cur = k;
            DrawList(c, title, sl, sr, v, cur, "B 戻る（変えない）");
            c.Present(OSD::GetBottomScreen());
            rd.Done();
        }
        ui::EndFrame();
    }
}

// 結果の一覧。上画面に選んでいる妖怪の詳しい中身
void ShowResultList(rnd::IndexReader &ir, const rnd::Query &q, const std::vector<uint64_t> &hits, const std::vector<std::string> &labels,
                    const std::vector<std::string> &right) {
    ListView v;
    Repeat up, down;
    ui::Redraw rd;
    int detailOf = -1;
    std::string detail, name;
    for (;;) {
        const ui::Input in = ui::Input::Poll();
        bool changed = false;
        const int r = ListInput(in, v, int(hits.size()), up, down, changed);
        if (r < 0) return;
        if (changed) rd.Mark();
        if (detailOf != v.focus) {   // 選んでいる妖怪が変わった時だけ読み直す
            detailOf = v.focus;
            rnd::YokaiInfo y;
            if (ir.ReadAt(hits[v.focus], y)) { name = y.name; detail = rnd::Detail(y); }
            else { name = labels[v.focus]; detail = "読めませんでした"; }
            rd.Mark();
        }
        if (rd.Need()) {
            Canvas top(400, 240, true);
            TopHeader(top, Utils::Format("%d / %u 体目", v.focus + 1, unsigned(hits.size())));
            top.Text(14, 30, ui::FitText(name, 374), pal::Accent);
            TopLines(top, 50, detail, pal::Text, 16, 220);
            top.Present(OSD::GetTopScreen());
            Canvas c(320, 240);
            DrawList(c, Utils::Format("結果 %u 体: ", unsigned(hits.size())) + rnd::Describe(q), labels, right, v, -1, "B 条件に戻る");
            c.Present(OSD::GetBottomScreen());
            rd.Done();
        }
        ui::EndFrame();
    }
}

// ---------------------------------------------------------------------------
// 条件の画面
// ---------------------------------------------------------------------------
constexpr int kFields = int(rnd::Field::Count);
constexpr int kRowCount = 3 + kFields;   // 種族・ランク・レアリティ + スキル・技
constexpr int kRowY = 34, kRowH = 19;
Rect CondRow(int i) { return {10, kRowY + i * kRowH, 292, kRowH - 1}; }
Rect CondField(int i) { return {106, kRowY + i * kRowH, 194, kRowH - 1}; }
const Rect kBtnClear{10, 206, 96, 22}, kBtnResults{112, 206, 198, 22};

const char *RowName(int row) {
    if (row == 0) return "種族";
    if (row == 1) return "ランク";
    if (row == 2) return "レアリティ";
    return rnd::FieldName(rnd::Field(row - 3));
}
std::string RowValue(const rnd::Query &q, int row) {
    if (row == 0) return q.tribe >= 0 ? rnd::TribeName(q.tribe) : "どれでも";
    if (row == 1) return q.rank >= 0 ? std::string(1, rnd::RankLetter(q.rank)) : "どれでも";
    if (row == 2) return rnd::RarityName(q.rarity);
    const std::string &v = q.value[row - 3];
    return v.empty() ? "どれでも" : v;
}
bool RowSet(const rnd::Query &q, int row) {
    if (row == 0) return q.tribe >= 0;
    if (row == 1) return q.rank >= 0;
    if (row == 2) return q.rarity != rnd::Rarity::Any;
    return !q.value[row - 3].empty();
}
void RowClear(rnd::Query &q, int row) {
    if (row == 0) q.tribe = -1;
    else if (row == 1) q.rank = -1;
    else if (row == 2) q.rarity = rnd::Rarity::Any;
    else q.value[row - 3].clear();
}
// その行で選べる値（0 番目は「どれでも」）。key はその妖怪の値
struct Choices {
    std::vector<std::string> labels, keys;
};
Choices RowChoices(int row) {
    Choices c;
    c.labels.push_back("どれでも");
    c.keys.push_back("");
    // 初代に「かいま」は無い
    const int lastTribe = Game::Current().id == Game::Id::YW1 ? 8 : 9;
    if (row == 0) {
        for (int t = 1; t <= lastTribe; t++) { c.labels.push_back(rnd::TribeName(t)); c.keys.push_back(std::to_string(t)); }
        if (Game::Current().id == Game::Id::YW3)   // スキヤキ: エンマ・ハグレ
            for (int t = 11; t <= 12; t++) { c.labels.push_back(rnd::TribeName(t)); c.keys.push_back(std::to_string(t)); }
    } else if (row == 1) for (int k = 0; k < 6; k++) { c.labels.push_back(std::string(1, rnd::RankLetter(k))); c.keys.push_back(std::to_string(k)); }   // E〜S
    else if (row == 2)
        for (rnd::Rarity r : {rnd::Rarity::Normal, rnd::Rarity::Rare, rnd::Rarity::Legend}) {
            c.labels.push_back(rnd::RarityName(r));
            c.keys.push_back(std::to_string(int(r)));
        }
    return c;
}
std::string KeyOf(const rnd::YokaiInfo &y, int row) {
    if (row == 0) return std::to_string(y.tribe);
    if (row == 1) return std::to_string(y.rank);
    if (row == 2) return std::to_string(int(rnd::RarityOf(y)));
    return rnd::FieldValue(y, rnd::Field(row - 3));
}
std::string KeyOfQuery(const rnd::Query &q, int row) {
    if (!RowSet(q, row)) return "";
    if (row == 0) return std::to_string(q.tribe);
    if (row == 1) return std::to_string(q.rank);
    if (row == 2) return std::to_string(int(q.rarity));
    return q.value[row - 3];
}
void SetFromKey(rnd::Query &q, int row, const std::string &key) {
    if (key.empty()) { RowClear(q, row); return; }
    if (row == 0) q.tribe = std::atoi(key.c_str());
    else if (row == 1) q.rank = std::atoi(key.c_str());
    else if (row == 2) q.rarity = rnd::Rarity(std::atoi(key.c_str()));
    else q.value[row - 3] = key;
}

const char *RowHelp(int row) {
    if (row == 0) return "妖怪の種族で絞ります。";
    if (row == 1) return "ランク（E〜S）で絞ります。";
    if (row == 2) return "ノーマル = レアでもレジェンドでもない妖怪。\nレア・レジェンドはランダム化した後の印です。";
    return "一覧から選びます。\n今の条件で当てはまる妖怪がいるものだけ出ます。";
}

struct Search {
    Search(rnd::IndexReader &r, size_t n) : ir(r), total(n) {}
    rnd::IndexReader &ir;
    size_t total;
    rnd::Query q;
    std::vector<uint64_t> hits;
    std::vector<std::string> labels, right;   // 結果の一覧の文字（名前 / 種族 ランク）
    void Run() {
        hits.clear();
        labels.clear();
        right.clear();
        ir.ForEach([&](const rnd::YokaiInfo &y, uint64_t at) {
            if (!rnd::Matches(y, q)) return true;
            hits.push_back(at);
            labels.push_back(y.name);
            std::string r = std::string(rnd::TribeName(y.tribe)) + " " + rnd::RankLetter(y.rank);
            if (y.legendary) r += " レジェンド";
            else if (y.rare) r += " レア";
            if (!y.scoutable && !y.legendary) r += " 固定";
            right.push_back(r);
            return true;
        });
    }
    // その行の値を選ぶ（ほかの条件はそのままで、値ごとの体数を数える）
    void Pick(int row) {
        rnd::Query q2 = q;
        RowClear(q2, row);
        std::map<std::string, int> counts;
        ir.ForEach([&](const rnd::YokaiInfo &y, uint64_t) {
            if (rnd::Matches(y, q2)) counts[KeyOf(y, row)]++;
            return true;
        });
        Choices c = RowChoices(row);
        if (row >= 3)
            for (const auto &kv : counts) { c.labels.push_back(kv.first); c.keys.push_back(kv.first); }   // 名前の順・0 体は出さない
        std::vector<std::string> right;
        int all = 0;
        for (const auto &kv : counts) all += kv.second;
        for (size_t i = 0; i < c.keys.size(); i++) right.push_back(Utils::Format("%d 体", i == 0 ? all : counts.count(c.keys[i]) ? counts[c.keys[i]] : 0));
        int index = 0;
        const std::string cur = KeyOfQuery(q, row);
        for (size_t i = 0; i < c.keys.size(); i++) if (c.keys[i] == cur) index = int(i);
        if (PickValue(std::string(RowName(row)) + "を選ぶ", RowHelp(row), c.labels, right, index, row >= 3)) SetFromKey(q, row, c.keys[index]);
    }
    // ←→ で値を順に変える（種族・ランク・レアリティだけ。名前の一覧は A で開く）
    void Cycle(int row, int dir) {
        if (row >= 3) return;
        const Choices c = RowChoices(row);
        const int n = int(c.keys.size());
        int i = 0;
        const std::string cur = KeyOfQuery(q, row);
        for (int k = 0; k < n; k++) if (c.keys[k] == cur) i = k;
        SetFromKey(q, row, c.keys[(i + dir + n) % n]);
    }

    void DrawTop(int focus) {
        Canvas top(400, 240, true);
        TopHeader(top, "ランダム化の結果を検索");
        top.Text(14, 30, ui::FitText("条件: " + rnd::Describe(q), 374), pal::Text);
        top.Text(14, 48, Utils::Format("当てはまる妖怪: %u 体（全部で %u 体）", unsigned(hits.size()), unsigned(total)),
                 hits.empty() ? Rgb{230, 120, 120} : pal::Green);
        // 当てはまる妖怪の先頭（ここまで見れば足りることも多い）
        // 説明（下の 2 行）と重ならないように、先頭 5 体と「ほか」まで（70〜155）
        int y = 70;
        for (size_t i = 0; i < hits.size() && i < 5; i++, y += 17)
            top.Text(20, y, ui::FitText(labels[i] + "  " + right[i], 366), pal::TextDim);
        if (hits.size() > 5) top.Text(20, y, Utils::Format("ほか %u 体…", unsigned(hits.size() - 5)), pal::TextDim);
        TopLines(top, 178, std::string(RowName(focus)) + ": " + RowHelp(focus), pal::Accent, 17, 195);
        top.Text(12, 218, "↑↓選ぶ ←→変える A一覧 Y消す X全部消す START結果 B閉じる", pal::TextDim);
        top.Present(OSD::GetTopScreen());
    }
    void DrawBottom(int focus) {
        Canvas c(320, 240);
        ui::DrawWindow(c);
        c.Text(14, 9, "結果を検索（ネタバレ注意）", pal::Title);
        ui::DrawCloseBox(c, kClose);
        c.HLine(10, 28, 300, pal::Accent);
        for (int i = 0; i < kRowCount; i++) {
            const Rect row = CondRow(i), field = CondField(i);
            if (i == focus) c.Fill(row, pal::SubFill);
            c.Text(16, row.y + 1, RowName(i), pal::Text);
            ui::DrawField(c, field);
            const bool set = RowSet(q, i);
            std::string v = RowValue(q, i);
            if (i < 3 && i == focus) v = "← " + v + " →";
            c.TextC(field, ui::FitText(v, field.w - 8), set ? pal::ValueBlue : pal::TextDark);
            if (i == focus) ui::DrawFocus(c, {field.x - 2, field.y - 2, field.w + 4, field.h + 4});
        }
        ui::DrawButton(c, kBtnClear, "X 全部消す");
        c.Fill(kBtnResults, hits.empty() ? pal::CellEdge : pal::Accent);
        c.Box(kBtnResults, pal::SubEdge);
        c.TextC(kBtnResults, Utils::Format("START 結果を見る（%u 体）", unsigned(hits.size())), hits.empty() ? pal::TextDim : kWhite);
        c.Present(OSD::GetBottomScreen());
    }
};
} // namespace

void RunSearchScreen(rnd::IndexReader &ir, size_t total) {
    Search s(ir, total);
    s.Run();
    int focus = 0;
    Repeat up, down;
    ui::Redraw rd;
    bool done = false;
    while (!done) {
        const ui::Input in = ui::Input::Poll();
        bool changed = true, query = false;
        enum class Act { None, Pick, Results } act = Act::None;
        if (in.pressed & Key::B) done = true;
        else if (up.Step(in, Key::DPadUp)) focus = (focus + kRowCount - 1) % kRowCount;
        else if (down.Step(in, Key::DPadDown)) focus = (focus + 1) % kRowCount;
        else if (in.pressed & Key::DPadLeft) { s.Cycle(focus, -1); query = true; }
        else if (in.pressed & Key::DPadRight) { s.Cycle(focus, +1); query = true; }
        else if (in.pressed & Key::A) act = Act::Pick;
        else if (in.pressed & Key::Y) { RowClear(s.q, focus); query = true; }
        else if (in.pressed & Key::X) { s.q = rnd::Query(); query = true; }
        else if (in.pressed & Key::Start) act = Act::Results;
        else if (in.tap) {
            if (kClose.Hit(in.tx, in.ty)) done = true;
            else if (kBtnClear.Hit(in.tx, in.ty)) { s.q = rnd::Query(); query = true; }
            else if (kBtnResults.Hit(in.tx, in.ty)) act = Act::Results;
            else {
                for (int i = 0; i < kRowCount; i++) {
                    if (!CondRow(i).Hit(in.tx, in.ty)) continue;
                    if (i == focus) act = Act::Pick;   // 選んでいる行をもう一度タッチで一覧
                    focus = i;
                }
            }
        } else changed = false;

        if (act == Act::Pick) { s.Pick(focus); query = true; }
        else if (act == Act::Results && !s.hits.empty()) ShowResultList(ir, s.q, s.hits, s.labels, s.right);
        if (query) s.Run();
        if (changed || act != Act::None) rd.Mark();
        if (rd.Need() && !done) {
            s.DrawTop(focus);
            s.DrawBottom(focus);
            rd.Done();
        }
        ui::EndFrame();
    }
    ui::ReleaseCanvasBuffers();
    ui::RestoreMenuScreens();
}
} // namespace App
} // namespace SW
