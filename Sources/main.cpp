#include <3ds.h>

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

// This function is called before main and before the game starts
// 生成した fa の入れ替え（真打の /luma/titles/ だけを見る。ほかのゲームで動いても何も変えない）
void PatchProcess(FwkSettings &settings) { App::ApplyPendingFa(); }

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
        Keyboard kb("ランダマイザー（設定済）\n\n設定して生成: 設定画面を開く（START で生成）\n今の設定で再生成: 前回の設定のままランダム化する",
                    {"設定して生成", "今の設定で再生成"});
        const int choice = kb.Open();
        if (choice == 0) App::OpenScreenEntry(entry);
        else if (choice == 1) App::GenerateEntry(entry);
    } else App::OpenScreenEntry(entry);
    entry->Name() = RandomizerName();
}

// 共通: 「その他」の残りとプラグインの設定（ランダム化にまだ対応していないゲームでも出す）
static void AddCommon(PluginMenu &menu, MenuFolder *test) {
    *test += new MenuEntry("名前の表を書き出す", nullptr, App::DumpTextEntry,
                           "不具合を調べる時に頼まれた場合だけ使う。\nゲームの文字のデータを SD の text_dump/ に写す");
    *test += new MenuEntry("空きメモリを見る", nullptr, App::MemoryEntry, "プラグインが今使える空きメモリを表示する");
    *test += new MenuEntry("HOME メニューに戻る", nullptr, Reboot::TestEntry,
                           "確認してから HOME メニューに戻る（セーブしていない内容は消える）");
    menu += test;

    MenuFolder *settings = new MenuFolder("プラグインの設定", "プラグインそのものの設定。ランダム化の設定は「ランダマイザー」から");
    *settings += new MenuEntry("プラグインの更新", nullptr, Updater::Run,
                               std::string("インターネットから最新版を取ってきて入れ替える\n今のバージョン: ") + PLUGIN_VERSION);
    menu += settings;
}

// ランダム化にまだ対応していないゲーム: 解析用の機能だけ
static void InitPreparingMenu(PluginMenu &menu) {
    AddCommon(menu, new MenuFolder("その他", "このゲームのランダム化は準備中です"));
}

// 真打・初代・スキヤキで同じメニュー
static void InitMenu(PluginMenu &menu) {
    menu += new MenuEntry(RandomizerName(), nullptr, RandomizerEntry,
                          "項目を選んでランダム化する。作った後はゲームを起動し直せば、そのまま遊べる。\n"
                          "設定済なら「今の設定で再生成」も選べる（設定画面を開かずに前回の設定で作る）。\n"
                          "設定画面: L/R でタブ、↑↓で項目、←→で値、START で生成");
    menu += new MenuEntry("ランダム化をやめる（元に戻す）", nullptr, App::RemoveEntry,
                          "作ったランダム化のデータを消して、元のゲームに戻す");
    menu += new MenuEntry("ランダム化の結果を検索（ネタバレ注意）", nullptr, [](MenuEntry *) { App::SearchEntry(); },
                          "ランダム化した妖怪を、種族・ランク・レアリティ・スキル・こうげき・妖術・とりつき・ひっさつで探す（一覧から選ぶ）。\n"
                          "注意: 結果を見ると、ゲームの面白さを損ねる可能性があります。");
    menu += new MenuEntry("999ダメージバグを直す", nullptr, [](MenuEntry *) { App::RepairAttributes(); },
                          "ほかのランダマイザーで遊んでいて、このプラグインに移った人向け。\n"
                          "妖術が 999 ダメージになるバグを直す（スキヤキはまだ未対応）。\n"
                          "ランダム化の中身はそのままなので、今のセーブデータのまま遊べる");

    MenuFolder *slots = new MenuFolder("ランダム化保存", "今のランダム化をスロット 1〜10 に保存・戻す・管理する");
    *slots += new MenuEntry("ランダム化を保存", nullptr, [](MenuEntry *) { App::SaveSlotEntry(); },
                            "今のランダム化を、スロット 1〜10 に名前を付けて保存する");
    *slots += new MenuEntry("保存したランダム化に戻す", nullptr, [](MenuEntry *) { App::RestoreSlotEntry(); },
                            "保存したスロットのランダム化に戻す。\n"
                            "ランダム化の内容（random_log.txt）も戻る");
    *slots += new MenuEntry("保存したランダム化の管理", nullptr, [](MenuEntry *) { App::ManageSlotEntry(); },
                            "保存したスロットの名前を変える・詳しく見る（日時・シード・版）・消す");
    menu += slots;

    MenuFolder *test = new MenuFolder("その他", "うまく動かない時に調べるための機能など");
    *test += new MenuEntry("ゲームのデータの読み込みを調べる", nullptr, RomfsTest::Run,
                           "ゲームのデータを読めるか・読む速さを表示する（うまく動かない時に）");
    *test += new MenuEntry("ランダム化のデータを調べる", nullptr, App::FaTablesEntry,
                           "ゲームのデータと作ったランダム化のデータの中身を表示する。\n"
                           "保存や検索でエラーが出る時に、その画面を送ってください");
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
