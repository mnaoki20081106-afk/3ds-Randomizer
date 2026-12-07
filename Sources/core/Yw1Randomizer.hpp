// 妖怪ウォッチ（初代）のランダマイザー。YKWrandomizer（Tiniifan, MIT）の YW1 と Randomizer の処理を移したもの。
// 設定（Options）と 2 段の流れは真打（Yw2Randomizer）と同じ:
//   1. RunTables: 妖怪・進化・合体・レジェンド・固定妖怪・ガシャの表を変える（大きさが変わりうる）
//   2. RunInPlace: 書き出した fa の上で、マップ（野生・宝箱）・ショップを 1 つずつ書き換える（大きさは変えない）
// 日本版の表は YKWrandomizer（EU/US 版）と同じ名前の頭で探し、値の数が想定と違えば何も変えずに止める
#pragma once
#include <functional>
#include <string>
#include <vector>
#include "CfgDoc.hpp"
#include "Rng.hpp"
#include "Yw2Randomizer.hpp"
#include "YkwTables.hpp"

namespace rnd {
class Yw1Randomizer {
public:
    Yw1Randomizer(FileStore &files, const Options &opt) : _files(&files), _opt(opt), _rng(opt.seed) {}
    bool RunTables(const std::function<void(const char *)> &step, std::string &error);
    bool RunInPlace(FileStore &files, bool restore, const std::function<void(const char *)> &step, std::string &error);
    std::string Log() const;
    void WriteLog(const std::function<void(const char *)> &out) const;
    bool LoadOnly(std::string &error) { return Load(error); }
    // ログ・検索で使う日本語の名前（無ければ英語名）。names は使う間ずっと残しておく
    void SetNames(const JpNames *names) { _names = names; }
    const JpNames *Names() const { return _names; }
    GameView View() const { return {GameKind::YW1, &_yokais, &_evolutions, &_fusions, _names}; }
    const std::vector<Yokai> &Yokais() const { return _yokais; }
    const std::vector<Evolution> &Evolutions() const { return _evolutions; }
    const std::vector<Fusion> &Fusions() const { return _fusions; }
    // ランダム化が書き換えるファイル（表・その場で書き換えるもの）に印を付ける
    static void MarkTouched(FileStore &files);
    // フォルダの中で、名前が prefix で始まる一番新しい版（名前の大きい方）。exclude を含むものは除く。無ければ ""
    static std::string Latest(const FileStore &files, const std::string &dir, const std::string &prefix, const char *exclude = nullptr);
    // fa を開く時に名前を残すフォルダ（版の番号の付いた名前で探すので）
    static const std::vector<std::string> &KeepNames();
    // 「999ダメージバグを直す」: chara_param の属性ダメージ（18〜23 番目）の欄の種類を、中身に合わせる。
    // 中身が 0〜100 の整数なら整数の欄、それ以外（小数の中身）なら小数の欄。大きさは変わらない。
    // 直した妖怪の数（形が違えば -1）
    static int FixAttributeTypes(Bytes &param);

private:
    struct Doc {
        std::string path;
        CfgDoc doc;
    };
    bool Open(Doc &d, const std::string &dir, const std::string &prefix, const char *what, std::string &error, const char *exclude = nullptr);
    bool Store(Doc &d, std::string &error);   // 表のファイルとして（大きさが変わってよい）
    bool Load(std::string &error);
    bool Save(std::string &error);
    void ApplyYokai(Yokai &y);
    void YokaiInheritance(const Yokai &o, Yokai &n);
    void RandomizeYokai();
    bool RandomizeLegendary(std::string &error);
    bool RandomizeStatic(std::string &error);
    bool RandomizeCrank(std::string &error);
    bool RandomizeWild(bool randomize, std::string &error);
    bool RandomizeTreasure(bool randomize, std::string &error);
    bool RandomizeShop(bool randomize, std::string &error);
    // ファイルをその場で書き換える（大きさが同じ時だけ）
    bool WriteSame(const std::string &path, const Bytes &before, const CfgDoc &doc, std::string &error);
    Yokai *FindYokai(uint32_t paramId);
    bool IsPlayable(const Yokai &y) const;
    bool IsStaticId(uint32_t id) const;
    uint32_t PickByRank(const std::vector<const Yokai *> &pool);
    int ScaleLevel(int level, int pct) const;
    // 基本ステータス「ランダム(ランク準拠)」: 元の表のランクごとの平均から、ランクごとの強さを決める
    void RankTable();
    void RankStats(Yokai &y);

    FileStore *_files;
    Options _opt;
    Rng _rng;
    const ykw::GameTables &_t = ykw::kYW1;
    Doc _param, _base, _item, _combine;
    std::vector<size_t> _paramAt, _baseAt;   // _yokais[i] の項目の位置
    std::vector<Yokai> _yokais;
    std::vector<bool> _show;                 // ShowInMedalium
    std::vector<Evolution> _evolutions;
    std::vector<Fusion> _fusions;
    std::vector<uint32_t> _items, _buyable;  // 装備・消費アイテム / 買えるもの
    std::vector<int> _buyPrice;
    std::vector<std::string> _notes;
    struct LegendNote { uint32_t id, seal[8]; };
    std::vector<LegendNote> _legendNotes;
    const JpNames *_names = nullptr;
    int _rankHp[6] = {}, _rankOther[6] = {}, _hpJitter[6] = {}, _otherJitter[6] = {};
};
} // namespace rnd
