// 妖怪ウォッチ2 真打 (JP) のランダマイザー本体。元の exe（YKWrandomizer 1.4.0.8 の日本語版）の処理を移したもの。
// 2 段に分けて、メモリに溜めるものを少なくする:
//   1. RunTables: 大きさが変わりうる表（妖怪・魂・ガシャなど）をメモリで変え、fa を書き出す時に差し替える
//   2. RunInPlace: 書き出した fa を開き直し、マップ・ショップを 1 つずつ読んで、その場で書き換えてすぐ捨てる
#pragma once
#include <functional>
#include <map>
#include <set>
#include <string>
#include "Arc0.hpp"
#include "Rng.hpp"

namespace rnd {
// 3 択の項目（元の exe の「変更しない / ランダム(進化連動) / 完全ランダム」）
enum class Mode : uint8_t { Unchanged = 0, Follow = 1, Random = 2 };
// 基本ステータスは「変更しない / 入れ替え / ランダム」
// RankBased は元の exe に無い: ランクで強さ（合計）を決め、配分だけをランダムにする
enum class StatMode : uint8_t { Unchanged = 0, Shuffle = 1, Random = 2, RankBased = 3 };

struct Options {
    uint32_t seed = 0;
    // 特性 (1)
    Mode tribe = Mode::Unchanged;
    Mode rank = Mode::Unchanged;
    Mode rarity = Mode::Unchanged;
    Mode attribute = Mode::Unchanged;   // 属性ダメージ
    StatMode baseStat = StatMode::Unchanged;
    bool drop = false;
    bool expCurve = false;
    // 特性 (2)
    Mode attack = Mode::Unchanged;
    Mode technique = Mode::Unchanged;
    Mode inspirit = Mode::Unchanged;
    Mode soultimate = Mode::Unchanged;
    bool skill = false;
    bool evolution = false;
    bool newEvolution = false;
    bool fusion = false;
    bool soul = false;
    bool scaleMoney = false;
    bool scaleExp = false;
    // 野生エリア
    int bossStatPct = 0;
    bool staticYokai = false;
    int staticLevelPct = 0;
    bool wild = false;
    int wildLevelPct = 0;
    // その他
    bool legendary = false;
    bool lockLegendary = false;
    bool legendRequirement = false;
    bool crank = false;
    bool treasure = false;
    bool shop = false;
    bool avoidBlocked = false;
    bool unlockUnscoutable = false;
    // スキヤキだけ: バスターズT の技（A・X・Y）・必殺技・スキル（元の YW3 と同じく、変更しない / 受け継ぐ / ランダム）
    Mode btA = Mode::Unchanged;
    Mode btX = Mode::Unchanged;
    Mode btY = Mode::Unchanged;
    Mode btSoultimate = Mode::Unchanged;
    Mode btSkill = Mode::Unchanged;
};

struct Yokai {
    uint32_t paramId = 0, baseId = 0, nameId = 0;
    int rank = 0, tribe = 0;
    int minStat[5] = {}, maxStat[5] = {};
    float attr[6] = {};
    uint32_t attack = 0, technique = 0, inspirit = 0, soultimate = 0, skill = 0;
    int money = 0, exp = 0;
    uint32_t drop[2] = {};
    int dropRate[2] = {};
    int expCurve = 0, evolveOffset = 0, medaliumOffset = 0;
    uint32_t scoutableId = 0;
    bool isLegendary = false, isRare = false, isBoss = false, isScoutable = false, isStatic = false, isClassic = false;
};

struct Evolution {
    uint32_t base = 0, evolveTo = 0;
    int level = 0;
};

struct Fusion {
    bool baseIsItem = false, materialIsItem = false, evolveToIsItem = false, fusionIsItem = false;
    uint32_t base = 0, material = 0, evolveTo = 0, fusionId = 0;
};

// 本体と更新データの fa をまとめて扱う。変えたファイル（中身ごと）はここに持つ
class FileStore {
public:
    FileStore(Arc0 &base, Arc0 *update) : _base(base), _update(update) {}
    bool Has(const std::string &path) const { return _base.Find(path) >= 0; }
    // 中身（更新データにあればそちら。元の exe の MergeUpdate と同じ）。無ければ nullptr
    Bytes *Get(const std::string &path);
    // 読むだけ（覚えない）
    bool Load(const std::string &path, Bytes &out) const;
    // 一部だけ読む（更新データにあればそちら）。大きさは SizeOf
    bool ReadRange(const std::string &path, size_t offset, void *buf, size_t size) const;
    size_t SizeOf(const std::string &path) const;
    // Get で取った中身を書き換えたことにする（書き出し時に差し替える）
    void MarkChanged(const std::string &path) { _changed.insert(Key(path)); }
    // ファイルが無い / メモリが足りない を見分けた Get。失敗したら error に理由を入れて nullptr
    Bytes *Need(const std::string &path, const char *what, std::string &error);
    std::vector<std::string> SubFolders(const std::string &dir) const;
    std::vector<std::string> FilesIn(const std::string &dir) const { return _base.ListFolder(dir); }
    // 更新データの fa のフォルダの中（更新データが無ければ空）
    std::vector<std::string> UpdateFilesIn(const std::string &dir) const { return _update ? _update->ListFolder(dir) : std::vector<std::string>(); }

    // 後でその場で書き換えるファイル。書き出しの時、ほかのファイルと中身を共有させない
    void MarkInPlace(const std::string &path);
    // 表のファイル（大きさが変わりうる）。書き出しの時に余裕を取り、差分の時は丸ごと入れ替える
    void MarkTable(const std::string &path);
    // ランダム化が書き換えるファイル全部に、上の 2 つの印を付ける（RunTables と保存・リストアで同じ一覧を使う）
    void MarkTouched();
    const std::set<std::string> &Tables() const { return _tables; }
    const std::vector<std::string> &InPlaceFiles() const { return _inPlaceKeys; }
    // 本体の fa でのファイル番号（無ければ -1）
    int BaseIndex(const std::string &path) const { return _base.Find(Key(path)); }
    // 中身をまるごと置き換えたことにする（差分の書き込みで使う）
    void SetContent(const std::string &path, Bytes &&data) { _cache[Key(path)] = std::move(data); MarkChanged(path); }
    // 書き出し用: その fa の index 番目のファイルの中身
    Arc0Content ContentForBase(int index);
    Arc0Content ContentForUpdate(int index);

    // 2 段目: 読むのは元の fa のまま、書き込みは書き出した fa（本体用・更新データ用）へ
    void SetOutputs(OutFa *baseOut, OutFa *updateOut) { _baseOut = baseOut; _updateOut = updateOut; }
    // 1 段目で変えた中身を捨てる（書き出した後）
    void DropCache() { _cache.clear(); _changed.clear(); _baseEntries.clear(); _updateEntries.clear(); _prepared = false; }
    // 差分: 前に作った fa の表のファイルを、今回の中身（変えていなければ元の中身）に入れ替える。
    // 入りきらなければ noRoom = true で false
    bool ReplaceTables(OutFa &out, bool &noRoom, std::string &error);
    // 差分の前に: その場で書き換えるファイルが、前の fa でほかと中身を共有していないか（古い版で作った fa だとありうる）
    bool CheckUnshared(OutFa &out, std::string &error);
    // 差分の前に: 前の本体の fa が、更新データの中身を入れて作られたか（更新データの有り無しが前回と同じか）
    bool CheckMerged(OutFa &out, std::string &error);
    // ファイルの一部をその場で書き換える（両方の fa にあれば両方）。大きさは変わらない
    bool WriteRange(const std::string &path, size_t offset, const void *data, size_t size, std::string &error);

private:
    static std::string Key(const std::string &path);
    Arc0 &_base;
    Arc0 *_update;
    OutFa *_baseOut = nullptr, *_updateOut = nullptr;
    std::set<std::string> _tables;
    std::vector<std::string> _inPlaceKeys;
    std::map<std::string, Bytes> _cache;
    std::set<std::string> _changed;
    std::set<int> _inPlaceBase, _inPlaceUpdate, _tableBase, _tableUpdate;
    void PrepareWrite();
    bool _prepared = false;
    std::map<int, const Bytes *> _baseEntries, _updateEntries;   // 変えたファイルだけ（ファイル番号 → 中身）
};

// 一時的な修正: 前の版（v0.2.21 まで）で作った chara_param の属性ダメージの「種類」を直す。値（ランダム化の中身）は変えない。
// 値が整数 1（等倍）の欄は種類を整数に、それ以外（小数のビット）は種類を小数にする。直した妖怪の数を返す。形が違えば -1
int FixAttributeTypes(Bytes &param);

class JpNames;

// どのゲームの表か（名前の表・種族の並びが違う）
enum class GameKind : uint8_t { YW2, YW1, YW3 };
// 検索・名前で使う、読んだ（またはランダム化した）妖怪・進化・合体
struct GameView {
    GameKind game = GameKind::YW2;
    const std::vector<Yokai> *yokais = nullptr;
    const std::vector<Evolution> *evolutions = nullptr;
    const std::vector<Fusion> *fusions = nullptr;
    const JpNames *names = nullptr;
    const std::vector<uint32_t> *btIds = nullptr;   // スキヤキ: 妖怪が今持っているバスターズT の技・スキル（名前を読む用）
};

class Yw2Randomizer {
public:
    Yw2Randomizer(FileStore &files, const Options &opt) : _files(&files), _opt(opt), _rng(opt.seed) {}
    // 1 段目: 表のランダム化（この後 files の fa を書き出す）。step(名前) は進み具合の表示用
    bool RunTables(const std::function<void(const char *)> &step, std::string &error);
    // 2 段目: 書き出した fa の FileStore（SetOutputs 済み）に替えて、マップ・ショップをその場で書き換える
    // restore: 差分のとき。今回変えない項目も元の中身を書き戻す（前回の結果を残さない）
    bool RunInPlace(FileStore &files, bool restore, const std::function<void(const char *)> &step, std::string &error);
    // ログ・検索で使う日本語の名前（無ければ元の exe の英語名）。names は使う間ずっと残しておく
    void SetNames(const JpNames *names) { _names = names; }
    const JpNames *Names() const { return _names; }
    GameView View() const { return {GameKind::YW2, &_yokais, &_evolutions, &_fusions, _names}; }
    // ランダム化のログ（random_log.txt）
    std::string Log() const;
    void WriteLog(const std::function<void(const char *)> &out) const;
    // 表を読むだけ（ランダム化しない。検索用）。読んだ妖怪・進化・合体
    bool LoadOnly(std::string &error) { return LoadYokais(error); }
    const std::vector<Yokai> &Yokais() const { return _yokais; }
    const std::vector<Evolution> &Evolutions() const { return _evolutions; }
    const std::vector<Fusion> &Fusions() const { return _fusions; }

private:
    bool LoadYokais(std::string &error);
    bool SaveYokais(std::string &error);
    void YokaiInheritance(const Yokai &oldY, Yokai &newY);
    void RankStats(Yokai &y);
    void RemoveUnscoutable();
    bool RandomizeSoul(std::string &error);
    bool RandomizeLegendary(std::string &error);
    void RandomizeYokai();
    bool RandomizeStatic(std::string &error);
    bool RandomizeMaps(bool wild, bool randomize, std::string &error);   // wild=false で宝箱。randomize=false は元に戻すだけ
    bool RandomizeShop(bool randomize, std::string &error);
    bool RandomizeCrank(std::string &error);
    bool FixStory(std::string &error);
    bool FixStoryInPlace(bool apply, std::string &error);
    Yokai *FindYokai(uint32_t paramId);
    std::vector<uint32_t> Ids(bool scoutable, bool rankE = false) const;
    uint32_t RandomItem();
    int ScaleLevel(int level, int pct) const;

    FileStore *_files;
    Options _opt;
    Rng _rng;
    std::vector<Yokai> _yokais;
    std::vector<Evolution> _evolutions;
    std::vector<Fusion> _fusions;
    std::vector<std::string> _notes;   // ログに書く補足
    struct LegendNote { uint32_t id, seal[8]; };
    std::vector<LegendNote> _legendNotes;   // 名前はログを書く時に（日本語の名前はランダム化の後で読むので）
    const JpNames *_names = nullptr;
};
} // namespace rnd
