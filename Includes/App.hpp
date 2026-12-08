// ランダマイザーの本体（設定・設定画面・fa の生成）
#pragma once
#include <CTRPluginFramework.hpp>
#include <string>
#include "Yw2Randomizer.hpp"

namespace SW {
namespace App {
    // 今の設定（settings.txt から読む。変えたら Save）
    rnd::Options &Opt();
    void Save();
    // settings.txt があるか（一度でも設定した・生成した）
    bool HasSettings();

    // 設定の項目（画面と settings.txt で共通）
    enum class Kind { Mode3, Stat3, Rand2, Check, Percent };
    struct Item {
        const char *key;     // settings.txt での名前
        const char *label;   // 画面の名前（元の exe の日本語版と同じ）
        Kind kind;
        int tab;             // 0 特性(1) / 1 特性(2) / 2 野生エリア / 3 その他
        int parent;          // これが「変更しない」の時は効かない項目の番号（-1 なら無し）
        const char *help;    // 上画面の説明
        int (*get)(const rnd::Options &);
        void (*set)(rnd::Options &, int);
    };
    const Item *Items();
    int ItemCount();
    extern const char *const kTabNames[4];
    // その項目の値の名前（「完全ランダム」「ON」「+50%」など）
    std::string ValueText(const Item &item, int value);
    // 選べる値の数（Percent は 101）
    int ValueCount(const Item &item);
    // 親が「変更しない」で効かない項目なら false
    bool Enabled(const Item &item);
    bool Shown(const Item &item);         // このゲームで出す項目か
    const char *Help(const Item &item);   // このゲームでの説明
    // 「変更しない」以外になっている項目の数
    int ChangedCount();
    // おまかせ設定（全部ランダム / 全部元に戻す）
    void PresetAllRandom();
    void PresetClear();
    // 新しいシード
    void NewSeed();
    // シードを数字で決める（次の 1 回の生成だけ、このシードを使う）
    void FixSeed(u32 seed);

    // SD に生成済みの fa があれば、その大きさ（MB）。無ければ -1
    int GeneratedSizeMb();

    // fa を作って LayeredFS の場所に置き、最後に再起動を聞く。キャンセル・失敗時は false
    bool Generate();
    // 生成した fa を消す（元のゲームに戻す）
    bool RemoveGenerated();
    // 生成中に入れ替えられなかった fa を入れ替える（ゲームが fa を開く前、PatchProcess で呼ぶ）
    void ApplyPendingFa();
    // メニューの下の帯に出す、ランダム化の状態
    enum class BandState { Original, Applied, NextApply, NextOriginal };
    BandState CurrentBandState();
    // 一時的: 前の版で作った fa の属性ダメージの種類だけ直す（999 ダメージのバグ。ランダム化の中身は変えない）
    void RepairAttributes();
    // ランダム化の保存・リストア（スロット 1〜10）。管理: 名前を変える・詳しく見る・消す
    void SaveSlotEntry();
    void RestoreSlotEntry();
    void ManageSlotEntry();
    // ランダム化の結果を検索（ネタバレ。最初に確かめる）
    void SearchEntry();

    // メニューの項目
    void OpenScreenEntry(CTRPluginFramework::MenuEntry *entry);
    void GenerateEntry(CTRPluginFramework::MenuEntry *entry);
    void RemoveEntry(CTRPluginFramework::MenuEntry *entry);
    void MemoryEntry(CTRPluginFramework::MenuEntry *entry);
    void FaTablesEntry(CTRPluginFramework::MenuEntry *entry);
    void DumpTextEntry(CTRPluginFramework::MenuEntry *entry);
} // namespace App
} // namespace SW
