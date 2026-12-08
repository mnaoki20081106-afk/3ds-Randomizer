// 妖怪ウォッチ3 スキヤキのランダマイザー。YKWrandomizer（Tiniifan, MIT）の YW3 と Randomizer の処理を移したもの。
// 設定（Options）と 2 段の流れは真打・初代と同じ:
//   1. RunTables: 妖怪（chara_param・chara_base・battle_chara_param・hackslash_chara_param）・進化・合体・レジェンド・
//      固定妖怪・ガシャ・魂の表を変える（大きさが変わりうる）
//   2. RunInPlace: 書き出した fa の上で、マップの pck の中の野生・宝箱の表と、ショップを 1 つずつ書き換える（大きさは変えない）
// 日本版の表は YKWrandomizer と同じ名前の頭で探し、値の数が想定と違えば何も変えずに止める
#pragma once
#include <functional>
#include <string>
#include <vector>
#include "CfgDoc.hpp"
#include "Rng.hpp"
#include "Yw2Randomizer.hpp"
#include "YkwTables.hpp"

namespace rnd {
class Yw3Randomizer {
public:
    Yw3Randomizer(FileStore &files, const Options &opt) : _files(&files), _opt(opt), _rng(opt.seed) {}
    bool RunTables(const std::function<void(const char *)> &step, std::string &error);
    bool RunInPlace(FileStore &files, bool restore, const std::function<void(const char *)> &step, std::string &error);
    std::string Log() const;
    void WriteLog(const std::function<void(const char *)> &out) const;
    bool LoadOnly(std::string &error) { return Load(error); }
    void SetNames(const JpNames *names) { _names = names; }
    const JpNames *Names() const { return _names; }
    GameView View() const { return {GameKind::YW3, &_yokais, &_evolutions, &_fusions, _names, &_btIds}; }
    const std::vector<Yokai> &Yokais() const { return _yokais; }
    const std::vector<Evolution> &Evolutions() const { return _evolutions; }
    const std::vector<Fusion> &Fusions() const { return _fusions; }
    static void MarkTouched(FileStore &files);
    // fa を開く時に名前を残すフォルダ（版の番号の付いた名前で探すので）
    static const std::vector<std::string> &KeepNames();
    // 統合した fa に足すべき、更新データの fa を開く時に名前を残すフォルダ（全部）
    static const std::vector<std::string> &UpdateKeepNames();

private:
    struct Doc {
        std::string path;
        CfgDoc doc;
    };
    // 妖怪ごとの、Yokai に無い値
    struct Extra {
        int strongest = 0, weakness = 0;
        int legend = 0;          // 0 なし / 1 レジェンド / 2 レジェンドミステリー（元の IsLegendaryMystery）/ 3 パイオニア（元の IsPionner）
        bool special = false;    // 元の IsCommandant・IsDeva・IsTreasure（ステータスの上乗せだけに使う）
        long battleAt = -1;      // battle_chara_param の項目の位置
        long btAt = -1;          // hackslash_chara_param の項目の位置
        uint32_t bt[5] = {};     // A・X・Y・必殺技・スキル
    };
    bool Open(Doc &d, const std::string &dir, const std::string &prefix, const char *what, std::string &error, const char *exclude = nullptr);
    bool Store(Doc &d, std::string &error);
    bool Load(std::string &error);
    void Unlock();
    bool Save(std::string &error);
    void ApplyYokai(size_t i);
    void YokaiInheritance(const Yokai &o, Yokai &n);
    void RandomizeYokai();
    bool RandomizeLegendary(std::string &error);
    bool RandomizeStatic(std::string &error);
    bool RandomizeCrank(std::string &error);
    bool RandomizeSoul(std::string &error);
    bool FixFusion();
    bool RandomizeWild(bool randomize, std::string &error);
    bool RandomizeTreasure(bool randomize, std::string &error);
    bool RandomizeShop(bool randomize, std::string &error);
    // pck の中の、名前が prefix で始まる一番新しい版（exclude を含むものは除く）
    bool FindInPck(const std::string &pck, const std::string &prefix, const char *exclude, std::string &name, size_t &offset, size_t &size);
    Yokai *FindYokai(uint32_t paramId);
    Extra &Ex(const Yokai &y) { return _extra[size_t(&y - _yokais.data())]; }
    bool IsPlayable(const Yokai &y) const;
    bool IsStaticId(uint32_t id) const;
    uint32_t PickByRank(const std::vector<const Yokai *> &pool);
    int ScaleLevel(int level, int pct) const;
    void RankTable();
    void RankStats(Yokai &y);
    void RandomBt(Extra &e);

    FileStore *_files;
    Options _opt;
    Rng _rng;
    const ykw::GameTables &_t = ykw::kYW3;
    Doc _param, _base, _battle, _hack, _item, _combine;
    std::vector<size_t> _paramAt, _baseAt;
    std::vector<Yokai> _yokais;
    std::vector<Extra> _extra;
    std::vector<bool> _show;
    std::vector<Evolution> _evolutions;
    std::vector<Fusion> _fusions;
    std::vector<uint32_t> _items, _buyable;
    std::vector<int> _buyPrice;
    std::vector<std::string> _notes;
    std::vector<uint32_t> _btIds;   // 妖怪が今持っているバスターズT の技・スキル（名前を読む用）
    void CollectBt();
    struct LegendNote { uint32_t id, seal[8]; int kind; };
    std::vector<LegendNote> _legendNotes;
    const JpNames *_names = nullptr;
    int _unlocked = 0;
    // ランク準拠: ランクごとの平均（最小 HP・最大 HP・ほかの 4 つの最小の合計・最大の合計）と揺れ
    int _rank[4][6] = {}, _jitter[4][6] = {};
};
} // namespace rnd
