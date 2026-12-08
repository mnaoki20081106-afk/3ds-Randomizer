#include <3ds.h>
#include <new>

#include <CTRPluginFramework.hpp>

#include "App.hpp"
#include "Game.hpp"
#include "Reboot.hpp"
#include "RomfsTest.hpp"
#include "Updater.hpp"

// PLUGIN_VERSION ("v0.1.0") の数字を最初の画面のバージョン表示に使う
static constexpr int VerPart(const char *v, int idx)
{
    int part = 0, n = 0; bool in = false;
    for (; *v; ++v) {
        if (*v >= '0' && *v <= '9') { n = n * 10 + (*v - '0'); in = true; }
        else if (in) { if (part == idx) return n; ++part; n = 0; in = false; }
    }
    return (in && part == idx) ? n : 0;
}

namespace CTRPluginFramework {
using namespace SW;

namespace Heap {
extern u8 *__ctrpf_heap;   // CTRPF が起動時に取る自分用の作業メモリ（libctrpf の pluginInit.cpp の InitHeap）
extern u32 __ctrpf_heap_size;
}

// CTRPF は起動時に、ゲーム内のメモリ検索（チート探し）用に 1MB を取ったままにする。
// この 3gx はそれを使わないので、検索を使えなくして 192KB に小さくし、残りを生成に回す。
// 検索のボタンは消えずにグレーになり、押しても反応しない（CTRPF の PluginMenuHome が Lock する）。
// 作業メモリはここ（InitHeap の直後）ではまだ使われていない（初めて使う時に表を作る）。
// 192KB は、フォルダ一覧（100 件で約 55KB）や行の読み書き（4KB）などに使う分
static void ShrinkCtrpfHeap(FwkSettings &settings) {
    constexpr u32 kSize = 192 * 1024;
    settings.AllowSearchEngine = false;   // 検索は 384KB を取るので、小さくした作業メモリでは動かない
    if (!Heap::__ctrpf_heap || Heap::__ctrpf_heap_size <= kSize) return;
    void *small = ::operator new(kSize, std::nothrow);   // 先に小さい方を取る（取れなければ何も変えない）
    if (!small) return;
    ::operator delete(Heap::__ctrpf_heap);
    Heap::__ctrpf_heap = static_cast<u8 *>(small);
    Heap::__ctrpf_heap_size = kSize;
}

// This function is called before main and before the game starts
// 生成した fa の入れ替え（真打の /luma/titles/ だけを見る。ほかのゲームで動いても何も変えない）
void PatchProcess(FwkSettings &settings) {
    ShrinkCtrpfHeap(settings);
    App::ApplyPendingFa();
}

// プロセス終了時
void OnProcessEvent(Process::Event event) {
    if (event == Process::Event::EXIT)
        Updater::Shutdown();
}

// 「設定済」だけを青（#4778FF）にする。0x18 で CTRPF の色を元に戻すので、後ろの「）」は元の色
static std::string RandomizerName() {
    if (!App::HasSettings()) return "ランダマイザー（未設定）";
    return std::string("ランダマイザー（") + (Color(0x47, 0x78, 0xFF) << std::string("設定済")) + "\x18" + "）";
}

// 未設定なら設定画面へ。設定済なら「設定して生成」か「今の設定で再生成」を選ぶ
static void RandomizerEntry(MenuEntry *entry) {
    if (App::HasSettings()) {
        Keyboard kb("ランダマイザー（設定済）\n\n設定して生成: 設定画面を開く（START で生成）\n今の設定で再生成: 前回の設定（settings.txt）のまま fa を作る",
                    {"設定して生成", "今の設定で再生成"});
        const int choice = kb.Open();
        if (choice == 0) App::OpenScreenEntry(entry);
        else if (choice == 1) App::GenerateEntry(entry);
    } else App::OpenScreenEntry(entry);
    entry->Name() = RandomizerName();
}

// 共通: テストの残りと CTRPF設定（ランダム化にまだ対応していないゲームでも出す）
static void AddCommon(PluginMenu &menu, MenuFolder *test) {
    *test += new MenuEntry("名前の表を書き出す", nullptr, App::DumpTextEntry,
                           "ゲームの fa から表のファイルを text_dump/ に写す（3gx と同じ場所・押した時だけ）");
    *test += new MenuEntry("空きメモリを見る", nullptr, App::MemoryEntry, "プラグインが今使える空きメモリ（ヒープ）を表示する");
    *test += new MenuEntry("再起動テスト", nullptr, Reboot::TestEntry,
                           "確認ダイアログを出して、はいなら HOME メニューに戻る（fa を作った後に使う処理）");
    menu += test;

    MenuFolder *settings = new MenuFolder("CTRPF設定", "プラグイン（3gx）そのものの設定。ランダマイザーの設定は「ランダマイザー」から");
    *settings += new MenuEntry("3gxの更新", nullptr, Updater::Run,
                               std::string("GitHub Releases から最新版を取得して差し替える\n今のバージョン: ") + PLUGIN_VERSION);
    menu += settings;
}

// ランダム化にまだ対応していないゲーム: 解析用の機能だけ
static void InitPreparingMenu(PluginMenu &menu) {
    AddCommon(menu, new MenuFolder("テスト", "このゲームのランダム化は準備中です。「名前の表を書き出す」の結果を送ってください"));
}

// 真打・初代で同じメニュー
static void InitMenu(PluginMenu &menu) {
    const Game::Info &game = Game::Current();
    menu += new MenuEntry(RandomizerName(), nullptr, RandomizerEntry,
                          std::string("項目を選んで、ランダム化した ") + game.faName + " を作る。\n"
                          "作った fa は Luma の LayeredFS の場所に置くので、起動し直せばそのまま遊べる。\n"
                          "設定済なら「今の設定で再生成」も選べる（設定画面を開かずに前回の設定で作る）。\n"
                          "設定画面: L/R でタブ、↑↓で項目、←→で値、START で生成");
    menu += new MenuEntry("生成した fa を消す（元に戻す）", nullptr, App::RemoveEntry,
                          std::string("/luma/titles/ に置いた ") + game.faName + " を消して、元のゲームに戻す");
    menu += new MenuEntry("ランダム化の結果を検索（ネタバレ注意）", nullptr, [](MenuEntry *) { App::SearchEntry(); },
                          "ランダム化した妖怪を、種族・ランク・レアリティ・スキル・こうげき・妖術・とりつき・ひっさつで探す（一覧から選ぶ）。\n"
                          "注意: 結果を見ると、ゲームの面白さを損ねる可能性があります。");
    menu += new MenuEntry("999ダメージバグを直す", nullptr, [](MenuEntry *) { App::RepairAttributes(); },
                          "ストーリーを既に始めていて、ほかのランダマイザーで作った fa からこの 3gx に移った人向け。\n"
                          "妖術が 999 ダメージになるバグを直す（属性ダメージの欄の種類だけを書き換える）。\n"
                          "（スキヤキはまだ未対応）\n"
                          "注意: ランダム化された妖怪・ステータス・技・ショップ・宝箱などはそのまま。\n"
                          "作り直さないので、今のセーブデータのまま遊べる");

    MenuFolder *slots = new MenuFolder("ランダム化保存", "今のランダム化をスロット 1〜10 に保存・戻す・管理する");
    *slots += new MenuEntry("ランダム化を保存", nullptr, [](MenuEntry *) { App::SaveSlotEntry(); },
                            "今の fa のランダム化を、スロット 1〜10 に名前を付けて保存する。\n"
                            "ゲームの元の fa と比べて、違う所だけを saves/ に書く（3gx と同じ場所）");
    *slots += new MenuEntry("保存したランダム化に戻す", nullptr, [](MenuEntry *) { App::RestoreSlotEntry(); },
                            "保存したスロットのランダム化に、SD の fa を戻す（fa の書き直しはしない）。\n"
                            "ランダム化の内容（random_log.txt）も戻る");
    *slots += new MenuEntry("保存したランダム化の管理", nullptr, [](MenuEntry *) { App::ManageSlotEntry(); },
                            "保存したスロットの名前を変える・詳しく見る（日時・シード・版）・消す");
    menu += slots;

    MenuFolder *test = new MenuFolder("テスト");
    *test += new MenuEntry("RomFS 読み込みテスト", nullptr, RomfsTest::Run,
                           std::string("ゲームの RomFS から ") + game.faName + " を探して、大きさ・先頭・読み込み速度を表示する");
    *test += new MenuEntry("fa の表を調べる", nullptr, App::FaTablesEntry,
                           "元の fa と SD の fa の表（ファイル数・名前表の読み方・主なファイルが見つかるか）を表示する。\n"
                           "保存や検索で「fa にありません」と出る時に、その画面を送ってください");
    AddCommon(menu, test);
}

int main(void) {
    const Game::Info &game = Game::Current();
    PluginMenu *menu = new PluginMenu("3ds-Randomizer", VerPart(PLUGIN_VERSION, 0), VerPart(PLUGIN_VERSION, 1), VerPart(PLUGIN_VERSION, 2),
                                      std::string(game.name) + (game.randomizer ? " 用ランダマイザー" : "（ランダム化は準備中）") +
                                          "\nバージョン: " + PLUGIN_VERSION + "\nhttps://github.com/mnaoki20081106-afk/3ds-Randomizer");
    menu->SynchronizeWithFrame(true);
    menu->ShowWelcomeMessage(false);

    if (game.id == Game::Id::YW2) InitMenu(*menu);
    else if (game.id == Game::Id::YW1 || game.id == Game::Id::YW3) InitMenu(*menu);
    else InitPreparingMenu(*menu);
    Process::SetProcessEventCallback(OnProcessEvent);

    menu->Run();
    delete menu;
    return 0;
}
} // namespace CTRPluginFramework
