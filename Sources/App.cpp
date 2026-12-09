// ランダマイザーの設定と fa の生成
// 生成の流れ: ゲーム自身の RomFS から元の yw2_a.fa（あれば更新データの yw2_a.fa も）を読み、ランダム化して
// Luma の LayeredFS の場所（/luma/titles/<タイトルID>/romfs/yw2_a.fa）へ書き出す。最後に再起動を聞く。
#include "App.hpp"
#include <3ds.h>
#include <algorithm>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include "Arc0.hpp"
#include "Arc0Walk.hpp"
#include "Xpck.hpp"
#include "Yw1Randomizer.hpp"
#include "Yw3Randomizer.hpp"
#include "Game.hpp"
#include "JpNames.hpp"
#include "SaveSlot.hpp"
#include "Search.hpp"
#include "SearchScreen.hpp"
#include "Reboot.hpp"
#include "Ui.hpp"

namespace SW {
namespace App {
using namespace CTRPluginFramework;
using rnd::Mode;
using rnd::Options;
using rnd::StatMode;

namespace {
// 読み書き用の一時バッファ。使う間だけヒープから取る（3gx に常に置くと、生成に使えるメモリがその分減る）。
// 取れなければ半分ずつ小さくして試す（最小 1KB）。n == 0 なら取れなかった
struct TmpBuf {
    u8 *p = nullptr;
    u32 n = 0;
    explicit TmpBuf(u32 want) {
        for (u32 k = want; k >= 1024 && !p; k /= 2) if ((p = static_cast<u8 *>(std::malloc(k)))) n = k;
    }
    ~TmpBuf() { std::free(p); }
    TmpBuf(const TmpBuf &) = delete;
    TmpBuf &operator=(const TmpBuf &) = delete;
};
constexpr const char *kSettingsFile = "settings.txt";     // 3gx と同じフォルダ
constexpr const char *kLogFile = "random_log.txt";
// 3gx の置き場所（ゲームごと: /luma/plugins/<タイトル ID>）
std::string PluginDir() { return Game::PluginDir(); }
// Luma の LayeredFS の場所（ゲームごと）。更新データの RomFS は自分の RomFS の種類 5 で開く
const char *BaseDir() { static const std::string s = Utils::Format("/luma/titles/%016llX/romfs", (unsigned long long)Game::Current().title); return s.c_str(); }
const char *UpdateDir() { static const std::string s = Utils::Format("/luma/titles/%016llX/romfs", (unsigned long long)Game::UpdateTitle()); return s.c_str(); }
const char *FaName() { return Game::Current().faName; }
bool IsYw1() { return Game::Current().id == Game::Id::YW1; }
bool IsYw3() { return Game::Current().id == Game::Id::YW3; }
rnd::GameKind GameKindNow() { return IsYw1() ? rnd::GameKind::YW1 : IsYw3() ? rnd::GameKind::YW3 : rnd::GameKind::YW2; }
// fa を開く時に名前を残すフォルダ（初代・スキヤキは表の名前に版の番号が付くので、表のフォルダの名前を残す）
std::vector<std::string> KeepNames() {
    if (IsYw1()) return rnd::Yw1Randomizer::KeepNames();
    if (IsYw3()) return rnd::Yw3Randomizer::KeepNames();
    return std::vector<std::string>{"data/res/shop/"};
}
// 更新データの fa を開く時に名前を残すフォルダ（スキヤキは本体の表に足すので全部）
std::vector<std::string> UpdateKeepNames() { return IsYw3() ? rnd::Yw3Randomizer::UpdateKeepNames() : KeepNames(); }
// ランダム化が書き換えるファイルに印を付ける（保存・復元で使う一覧）
void MarkTouched(rnd::FileStore &store) {
    if (IsYw1()) rnd::Yw1Randomizer::MarkTouched(store);
    else if (IsYw3()) rnd::Yw3Randomizer::MarkTouched(store);
    else store.MarkTouched();
}
constexpr const char *kReadySuffix = ".ready";
constexpr const char *kRemoveSuffix = ".remove";   // 「消す」を頼まれたが、ゲームが fa を開いていて消せなかった印（次の起動時に消す）
constexpr const char *kFixSuffix = ".fixattr";   // 属性ダメージの修正を次の起動時にやる印（一時的）   // .tmp を次の起動時に入れ替える印

Options g_opt;
bool g_loaded = false;
bool g_seedFixed = false;   // シードを数字で入れた時だけ true（次の生成でそのシードを使う）
u64 g_traceStart = 0;
// 生成の途中経過（SD には書かない。失敗した時に画面に出す）と、生成中の空きメモリの最小値
std::vector<std::string> g_trace;
size_t g_minFree = 0;

size_t SampleFree() {
    const size_t f = ui::FreeHeapBytes();
    if (f < g_minFree) g_minFree = f;
    return f;
}

void Trace(const std::string &line) {
    const u32 ms = u32((svcGetSystemTick() - g_traceStart) / (SYSCLOCK_ARM11 / 1000));
    if (g_trace.size() >= 20) g_trace.erase(g_trace.begin());   // 最後の 20 行だけ
    g_trace.push_back(Utils::Format("%lu.%01lus 空き%uKB ", (unsigned long)(ms / 1000), (unsigned long)(ms % 1000 / 100),
                                    unsigned(SampleFree() >> 10)) + line);
}

// スキヤキ: 更新データにだけあるファイル（新しいフォルダ・ショップなど）も本体の fa の表に足す（統合の fa）。
// Luma の LayeredFS は rom: と patch:（更新データ）の両方を SD の 1 つの fa に向けるので、両方の中身を 1 つに入れる。
// 足したファイルの中身は joined（本体の後ろに更新データをつないだもの）から読む。真打・初代では何もしない
bool JoinUpdate(rnd::Arc0 &base, rnd::Arc0 &update, rnd::Source &baseSrc, rnd::Source &updSrc, std::unique_ptr<rnd::JoinSource> &joined,
                std::string &error) {
    if (!IsYw3()) return true;
    const uint64_t at = (baseSrc.Size() + 15) & ~uint64_t(15);
    joined.reset(new rnd::JoinSource(baseSrc, updSrc, at));
    int added = 0;
    if (!base.AddUpdate(update, *joined, at, added, error)) { error = "更新データの fa を本体の表に足せません: " + error; return false; }
    Trace(Utils::Format("  更新データにだけあるファイル %d 個を表に足しました", added));
    return true;
}

// ---------------------------------------------------------------------------
// 設定の項目
// ---------------------------------------------------------------------------
#define M3(field) [](const Options &o) { return int(o.field); }, [](Options &o, int v) { o.field = Mode(v); }
#define S3(field) [](const Options &o) { return int(o.field); }, [](Options &o, int v) { o.field = StatMode(v); }
#define B2(field) [](const Options &o) { return int(o.field); }, [](Options &o, int v) { o.field = v != 0; }
#define PC(field) [](const Options &o) { return o.field; }, [](Options &o, int v) { o.field = v < 0 ? 0 : v > 100 ? 100 : v; }

const Item kItems[] = {
    // 特性 (1)
    {"tribe", "種族", Kind::Mode3, 0, -1, "妖怪の種族（イサマシ・ゴーケツなど）を変える。\nランダム(進化連動): 進化した後も進化前と同じ種族", M3(tribe)},
    {"rank", "ランク", Kind::Mode3, 0, -1, "ランク（E〜S）を変える。\nランダム(進化連動): 進化した後は進化前と同じかそれより上", M3(rank)},
    {"rarity", "レア度", Kind::Mode3, 0, -1, "レア妖怪かどうかを変える（2 割ほどがレアになる）。\nランダム(進化連動): 進化した後も進化前と同じ", M3(rarity)},
    {"attribute", "属性ダメージ", Kind::Mode3, 0, -1, "得意な属性と苦手な属性を決め直す。\nランダム(進化連動): 進化した後も進化前と同じ", M3(attribute)},
    {"baseStat", "基本ステータス", Kind::Stat3, 0, -1, "入れ替え: HP・ちから・ようりょく・まもり・すばやさの並びを入れ替える\nランダム: ランクとほぼ関係なく決まる\nランダム(ランク準拠): 強さの合計はランクで決まり、配分だけランダム\n　上のランクほど必ず強い（進化・合体の後もランクどおり）", S3(baseStat)},
    {"drop", "ドロップアイテム", Kind::Rand2, 0, -1, "戦闘で落とすアイテム 2 つをランダムにする", B2(drop)},
    {"expCurve", "経験値曲線", Kind::Rand2, 0, -1, "レベルアップに必要な経験値の伸び方を変える", B2(expCurve)},
    // 特性 (2)
    {"attack", "こうげき", Kind::Mode3, 1, -1, "こうげきの技を変える。\nランダム(進化連動): 進化した後も進化前と同じ技", M3(attack)},
    {"technique", "妖術", Kind::Mode3, 1, -1, "妖術を変える。\nランダム(進化連動): 進化した後も進化前と同じ妖術", M3(technique)},
    {"inspirit", "とりつき", Kind::Mode3, 1, -1, "とりつきを変える。\nランダム(進化連動): 進化した後も進化前と同じ", M3(inspirit)},
    {"soultimate", "ひっさつわざ", Kind::Mode3, 1, -1, "ひっさつわざを変える。\nランダム(進化連動): 進化した後も進化前と同じ", M3(soultimate)},
    {"skill", "スキル", Kind::Rand2, 1, -1, "スキルをランダムにする", B2(skill)},
    {"evolution", "進化", Kind::Rand2, 1, -1, "進化先をランダムにする（進化するレベルはそのまま）", B2(evolution)},
    {"newEvolution", "進化を追加", Kind::Check, 1, 12, "進化しない妖怪の一部（最大 1 割）に、新しく進化を付ける", B2(newEvolution)},
    {"fusion", "合体", Kind::Rand2, 1, -1, "合体で生まれる妖怪をランダムにする（アイテムの合体は変えない）", B2(fusion)},
    {"soul", "魂", Kind::Rand2, 1, -1, "妖怪の魂（ソウル）に対応する妖怪を入れ替える", B2(soul)},
    {"scaleMoney", "お金を調整", Kind::Check, 1, -1, "戦闘でもらえるお金を、ランクに合わせてそろえる\n（多すぎる妖怪だけ下げる）", B2(scaleMoney)},
    {"scaleExp", "経験値を調整", Kind::Check, 1, -1, "戦闘でもらえる経験値を、ランクに合わせてそろえる\n（多すぎる妖怪だけ下げる）", B2(scaleExp)},
    // 野生エリア
    {"bossStatPct", "ボスの基本ステータス(%)", Kind::Percent, 2, -1, "ボスなど仲間にできない妖怪のステータスを、この % だけ上げる。\n0 なら変えない", PC(bossStatPct)},
    {"staticYokai", "固定妖怪", Kind::Rand2, 2, -1, "決まった場所で戦う妖怪を入れ替える", B2(staticYokai)},
    {"staticLevelPct", "レベル補正(%)", Kind::Percent, 2, 19, "固定妖怪のレベルを、この % だけ上げる。0 なら変えない", PC(staticLevelPct)},
    {"wild", "野生妖怪", Kind::Rand2, 2, -1, "草むらなどで出る妖怪を、マップごとに入れ替える。\n各マップの最初の 6 枠はランク E の妖怪から選ぶ", B2(wild)},
    {"wildLevelPct", "レベル補正(%)", Kind::Percent, 2, 21, "野生妖怪のレベルを、この % だけ上げる。0 なら変えない", PC(wildLevelPct)},
    // その他
    {"legendary", "レジェンド妖怪", Kind::Rand2, 3, -1, "封印を解いて仲間にするレジェンド妖怪を選び直す", B2(legendary)},
    {"lockLegendary", "レジェンドを通常入手不可に", Kind::Check, 3, 23, "選ばれたレジェンド妖怪は、封印を解く以外では仲間にならない", B2(lockLegendary)},
    {"legendRequirement", "封印条件もランダム化", Kind::Check, 3, 23, "封印を解くのに必要な 8 体もランダムにする", B2(legendRequirement)},
    {"crank", "ガシャ", Kind::Rand2, 3, -1, "ガシャから出る妖怪・アイテムをランダムにする", B2(crank)},
    {"treasure", "宝箱", Kind::Rand2, 3, -1, "宝箱の中身をランダムにする", B2(treasure)},
    {"shop", "ショップ", Kind::Rand2, 3, -1, "お店の品物をランダムにする（クエストで要る物は変えない）", B2(shop)},
    {"avoidBlocked", "ストーリーで詰まらない様に修正", Kind::Check, 3, -1, "ストーリーで特定の妖怪・アイテムが要る所を、\n手に入る物に変える（ランダム化するならおすすめ）", B2(avoidBlocked)},
    {"unlockUnscoutable", "仲間にできない妖怪を解禁", Kind::Check, 3, -1, "本来は仲間にできない一部の妖怪を、仲間にできるようにする", B2(unlockUnscoutable)},
    // スキヤキだけ: バスターズT（後ろに足す。親の番号を変えないため）
    {"btA", "バスターズT: A のわざ", Kind::Mode3, 1, -1, "バスターズT の A ボタンのわざを変える（A・X・Y は互いに違うわざ）。\nランダム(進化連動): 進化した後も進化前と同じ", M3(btA)},
    {"btX", "バスターズT: X のわざ", Kind::Mode3, 1, -1, "バスターズT の X ボタンのわざを変える。\nランダム(進化連動): 進化した後も進化前と同じ", M3(btX)},
    {"btY", "バスターズT: Y のわざ", Kind::Mode3, 1, -1, "バスターズT の Y ボタンのわざを変える。\nランダム(進化連動): 進化した後も進化前と同じ", M3(btY)},
    {"btSoultimate", "バスターズT: ひっさつわざ", Kind::Mode3, 1, -1, "バスターズT のひっさつわざを変える。\nランダム(進化連動): 進化した後も進化前と同じ", M3(btSoultimate)},
    {"btSkill", "バスターズT: スキル", Kind::Mode3, 1, -1, "バスターズT のスキルを変える。\nランダム(進化連動): 進化した後も進化前と同じ", M3(btSkill)},
};
constexpr int kItemCount = int(sizeof kItems / sizeof kItems[0]);

// ---------------------------------------------------------------------------
// 設定ファイル（key=value の行）
// ---------------------------------------------------------------------------
void Load() {
    g_loaded = true;
    File f;
    if (File::Open(f, kSettingsFile, File::READ) != File::OPResult::SUCCESS) {
        NewSeed();
        return;
    }
    const u64 size = f.GetSize();
    std::string text(size_t(size > 8192 ? 8192 : size), '\0');
    if (!text.empty()) f.Read(&text[0], text.size());
    f.Close();
    bool seedFound = false;
    for (size_t p = 0; p < text.size();) {
        size_t e = text.find('\n', p);
        if (e == std::string::npos) e = text.size();
        const std::string line = text.substr(p, e - p);
        p = e + 1;
        const size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        const std::string key = line.substr(0, eq);
        const unsigned long value = std::strtoul(line.c_str() + eq + 1, nullptr, 10);
        if (key == "seed") { g_opt.seed = u32(value); seedFound = true; continue; }
        if (key == "seed_fixed") { g_seedFixed = value != 0; continue; }
        for (const Item &it : kItems)
            if (key == it.key) { int v = int(value); if (v >= 0 && v < ValueCount(it)) it.set(g_opt, v); }
    }
    if (!seedFound) NewSeed();
}

// ---------------------------------------------------------------------------
// 読み込み元（RomFS）と書き込み先（SD）
// ---------------------------------------------------------------------------
class RomfsSource : public rnd::Source {
public:
    RomfsSource(Handle h, u64 offset, u64 size) : _h(h), _offset(offset), _size(size) {}
    bool Read(uint64_t off, void *buf, size_t n) override {
        if (off + n > _size) return false;
        u8 *p = static_cast<u8 *>(buf);
        while (n > 0) {
            u32 got = 0;
            if (R_FAILED(FSFILE_Read(_h, &got, _offset + off, p, u32(n))) || got == 0) return false;
            off += got;
            p += got;
            n -= got;
        }
        return true;
    }
    uint64_t Size() override { return _size; }

private:
    Handle _h;
    u64 _offset, _size;
};

// まとめて書く（細かい書き込みは SD で遅いので 256KB ずつ）
class SdSink : public rnd::Sink {
public:
    SdSink(Handle h, u8 *buf, size_t cap) : _h(h), _buf(buf), _cap(cap) {}
    bool Write(const void *data, size_t n) override {
        const u8 *p = static_cast<const u8 *>(data);
        if (n >= _cap) {   // 大きいかたまりは溜めずにそのまま書く（バッファは小さい書き込みをまとめる用）
            u32 written = 0;
            if (!Flush() || R_FAILED(FSFILE_Write(_h, &written, _pos, p, u32(n), 0)) || written != n) return false;
            _pos += n;
            return true;
        }
        while (n > 0) {
            size_t step = _cap - _used < n ? _cap - _used : n;
            std::memcpy(_buf + _used, p, step);
            _used += step;
            p += step;
            n -= step;
            if (_used == _cap && !Flush()) return false;
        }
        return true;
    }
    bool WriteAt(uint64_t, const void *, size_t) override { return false; }
    bool Flush() {
        if (_used == 0) return true;
        u32 written = 0;
        if (R_FAILED(FSFILE_Write(_h, &written, _pos, _buf, u32(_used), 0)) || written != _used) return false;
        _pos += _used;
        _used = 0;
        return true;
    }
    u64 Written() const { return _pos + _used; }

private:
    Handle _h;
    u8 *_buf;
    size_t _cap, _used = 0;
    u64 _pos = 0;
};

FS_Archive g_sdmc = 0;

// 書き出した fa（.tmp）を読み書きする。2 段目でマップ・ショップをその場で書き換える用
class SdRwFile : public rnd::Source, public rnd::Sink {
public:
    explicit SdRwFile(Handle h) : _h(h) { FSFILE_GetSize(h, &_size); }
    bool Read(uint64_t off, void *buf, size_t n) override {
        u32 got = 0;
        return off + n <= _size && R_SUCCEEDED(FSFILE_Read(_h, &got, off, buf, u32(n))) && got == n;
    }
    uint64_t Size() override { return _size; }
    bool Write(const void *, size_t) override { return false; }
    bool WriteAt(uint64_t off, const void *data, size_t n) override {
        u32 w = 0;
        return off + n <= _size && R_SUCCEEDED(FSFILE_Write(_h, &w, off, data, u32(n), 0)) && w == n;
    }

private:
    Handle _h;
    u64 _size = 0;
};

bool OpenSd() {
    if (g_sdmc) return true;
    return R_SUCCEEDED(FSUSER_OpenArchive(&g_sdmc, ARCHIVE_SDMC, fsMakePath(PATH_EMPTY, "")));
}
void CloseSd() {
    if (g_sdmc) FSUSER_CloseArchive(g_sdmc);
    g_sdmc = 0;
}
// SD のファイルの大きさ。無ければ -1
s64 SdFileSize(const std::string &path) {
    Handle h;
    if (R_FAILED(FSUSER_OpenFile(&h, g_sdmc, fsMakePath(PATH_ASCII, path.c_str()), FS_OPEN_READ, 0))) return -1;
    u64 size = 0;
    FSFILE_GetSize(h, &size);
    FSFILE_Close(h);
    return s64(size);
}
void SdDelete(const std::string &path) { FSUSER_DeleteFile(g_sdmc, fsMakePath(PATH_ASCII, path.c_str())); }
void SdMakeDirs(const std::string &dir) {
    for (size_t p = 1; p <= dir.size(); p++) {
        if (p == dir.size() || dir[p] == '/')
            FSUSER_CreateDirectory(g_sdmc, fsMakePath(PATH_ASCII, dir.substr(0, p).c_str()), 0);   // あればエラーになるだけ
    }
}
u64 SdFreeBytes() {
    FS_ArchiveResource res{};
    if (R_FAILED(FSUSER_GetArchiveResource(&res, SYSTEM_MEDIATYPE_SD))) return 0;
    return u64(res.freeClusters) * res.clusterSize;
}

// ---------------------------------------------------------------------------
// 検索用ファイル（search_index.txt）: 生成の時に書く。無い・今の結果と合わない時は、検索の時に fa から作る
// ---------------------------------------------------------------------------
constexpr const char *kIndexFile = "search_index.txt";
std::string IndexPath() { return PluginDir() + "/" + kIndexFile; }
std::string SeedFromLog();
Result RenameSd(const std::string &from, const std::string &to);
// 今のランダム化の結果の fa（次の起動で入れ替える fa があれば、そちら）
std::string CurrentFaPath() {
    const std::string path = std::string(BaseDir()) + "/" + FaName(), tmp = path + ".tmp";
    return (SdFileSize(path + kReadySuffix) >= 0 && SdFileSize(tmp) > 0) ? tmp : path;
}

std::string Join(const char *dir, const char *name) { return std::string(dir) + "/" + name; }
// メニューの下の帯に出す状態。描画は別のスレッドなので、ここでは値を置くだけ（描画の時は SD を見ない）
bool g_bootApplied = false;   // 起動した時に、ゲームがランダム化した fa を読む状態だったか
bool g_changedNow = false;    // 起動してから fa を作った・戻した・直した
volatile int g_band = int(BandState::Original);
// SD を開いた状態で呼ぶ
void UpdateBand() {
    const std::string path = Join(BaseDir(), FaName());
    const bool pending = SdFileSize(path + kReadySuffix) >= 0 && SdFileSize(path + ".tmp") > 0;
    const bool removing = SdFileSize(path + kRemoveSuffix) >= 0;   // 次の起動時に消す
    const bool now = pending || (SdFileSize(path) > 0 && !removing);
    BandState s;
    if (!now) s = g_bootApplied ? BandState::NextOriginal : BandState::Original;
    else s = (pending || g_changedNow || !g_bootApplied) ? BandState::NextApply : BandState::Applied;
    g_band = int(s);
}
// SD のファイルの CRC32（無ければ false）
bool SdCrc(const std::string &path, u32 &crc, u64 &size) {
    Handle h;
    if (R_FAILED(FSUSER_OpenFile(&h, g_sdmc, fsMakePath(PATH_ASCII, path.c_str()), FS_OPEN_READ, 0))) return false;
    TmpBuf tb(4096);
    if (!tb.n) { FSFILE_Close(h); return false; }
    u8 *const buf = tb.p;
    FSFILE_GetSize(h, &size);
    u32 c = 0xFFFFFFFFu;
    bool ok = true;
    for (u64 pos = 0; ok && pos < size;) {
        const u32 n = u32(size - pos < tb.n ? size - pos : tb.n);
        u32 got = 0;
        ok = R_SUCCEEDED(FSFILE_Read(h, &got, pos, buf, n)) && got == n;
        for (u32 i = 0; ok && i < n; i++) {
            c ^= buf[i];
            for (int k = 0; k < 8; k++) c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
        }
        pos += n;
    }
    FSFILE_Close(h);
    crc = ~c;
    return ok;
}
// どのランダム化の結果か: シード・ランダム化の内容（random_log.txt）の CRC と大きさ・fa の大きさ。
// 保存したランダム化に戻すと random_log.txt も戻るので、検索用ファイルも一緒に戻せば合う
std::string IndexKey() {
    u32 crc = 0;
    u64 size = 0;
    const std::string log = PluginDir() + "/" + kLogFile;
    const std::string logPart = SdCrc(log, crc, size) ? Utils::Format("log=%08lX:%llu", (unsigned long)crc, (unsigned long long)size) : "log=none";
    const std::string seed = SeedFromLog();
    return "seed=" + (seed.empty() ? std::string("?") : seed) + " " + logPart + Utils::Format(" fa=%lld", (long long)SdFileSize(CurrentFaPath()));
}
// 検索用ファイルの 1 行目の鍵（無い・形が違う・途中で壊れていれば空）
std::string IndexFileKey() {
    Handle h;
    if (R_FAILED(FSUSER_OpenFile(&h, g_sdmc, fsMakePath(PATH_ASCII, IndexPath().c_str()), FS_OPEN_READ, 0))) return "";
    std::string key;
    {
        SdRwFile f(h);
        rnd::IndexReader r(f);
        size_t n = 0;
        if (!r.Open(key) || !r.ForEach([&](const rnd::YokaiInfo &, uint64_t) { n++; return true; }) || n == 0) key.clear();
    }
    FSFILE_Close(h);
    return key;
}
// 検索用ファイルを書く（.tmp に書いてから入れ替える）。write が中身を書く
bool WriteIndexFile(const std::function<bool(rnd::Sink &, std::string &)> &write, std::string &error) {
    const std::string path = IndexPath(), tmp = path + ".tmp";
    SdDelete(tmp);
    Handle h;
    if (R_FAILED(FSUSER_OpenFile(&h, g_sdmc, fsMakePath(PATH_ASCII, tmp.c_str()), FS_OPEN_WRITE | FS_OPEN_CREATE, 0))) {
        error = "検索用ファイルを作れません";
        return false;
    }
    TmpBuf tb(4096);
    bool ok = tb.n != 0;
    if (!ok) error = "検索用ファイルを書くメモリが足りません";
    if (ok) {
        SdSink sink(h, tb.p, tb.n);
        ok = write(sink, error) && sink.Flush();
        if (!ok && error.empty()) error = "検索用ファイルを書けません（SD の空きを確認してください）";
    }
    FSFILE_Close(h);
    if (ok) {
        SdDelete(path);
        ok = R_SUCCEEDED(RenameSd(tmp, path));
        if (!ok) error = "検索用ファイルの名前を変えられません";
    }
    if (!ok) SdDelete(tmp);
    return ok;
}

// RomFS（レベル3）のルートのファイルを 1 つずつ（名前・位置・大きさ）。fn が false で止める。表が読めなければ false
bool ForEachRootFile(Handle fh, const std::function<bool(const std::string &, u64, u64)> &fn) {
    struct Lv3Header {
        u32 headerSize, dirHashOff, dirHashSize, dirMetaOff, dirMetaSize, fileHashOff, fileHashSize, fileMetaOff, fileMetaSize, fileDataOff;
    } h{};
    auto rd = [&](u64 off, void *buf, u32 n) {
        u32 got = 0;
        return R_SUCCEEDED(FSFILE_Read(fh, &got, off, buf, n)) && got == n;
    };
    u8 head[4] = {};
    if (!rd(0, head, 4)) return false;
    const u64 lv3 = std::memcmp(head, "IVFC", 4) == 0 ? 0x1000 : 0;
    if (!rd(lv3, &h, sizeof h) || h.headerSize != sizeof h) return false;
    u32 off = 0xFFFFFFFF;
    rd(lv3 + h.dirMetaOff + 0xC, &off, 4);
    u8 entry[0x20 + 0x200];
    for (int n = 0; off != 0xFFFFFFFF && n < 256; n++) {
        if (!rd(lv3 + h.fileMetaOff + off, entry, 0x20)) return false;
        u32 sibling, nameLen;
        u64 dataOff, dataSize;
        std::memcpy(&sibling, entry + 0x04, 4);
        std::memcpy(&dataOff, entry + 0x08, 8);
        std::memcpy(&dataSize, entry + 0x10, 8);
        std::memcpy(&nameLen, entry + 0x1C, 4);
        if (nameLen > 0x200) nameLen = 0x200;
        rd(lv3 + h.fileMetaOff + off + 0x20, entry + 0x20, nameLen);
        std::string name;
        for (u32 i = 0; i + 1 < nameLen; i += 2) {
            u16 c = u16(entry[0x20 + i] | (entry[0x21 + i] << 8));
            name += c < 0x80 ? char(c) : '?';
        }
        if (!fn(name, lv3 + h.fileDataOff + dataOff, dataSize)) return true;
        off = sibling;
    }
    return true;
}

// RomFS のルートから yw2_a.fa を探す（RomFS 読み込みテストと同じ）
bool FindFa(Handle fh, u64 &faOff, u64 &faSize) {
    bool found = false;
    ForEachRootFile(fh, [&](const std::string &name, u64 o, u64 sz) {
        if (name != FaName()) return true;
        faOff = o; faSize = sz; found = true;
        return false;
    });
    return found;
}

// 見つからなかった時に出す: RomFS のルートにある .fa の名前
std::string RootFaList(Handle fh) {
    std::string names;
    if (!fh) return names;
    ForEachRootFile(fh, [&](const std::string &name, u64, u64) {
        if (name.size() > 3 && name.compare(name.size() - 3, 3, ".fa") == 0) names += (names.empty() ? "" : " ") + name;
        return names.size() < 200;
    });
    return names.empty() ? std::string() : "\nRomFS にある fa: " + names;
}

Result OpenOwnRomfs(Handle &fh) {
    u8 zeros[0xC] = {};
    FS_Path archPath = {PATH_EMPTY, 1, ""};
    FS_Path filePath = {PATH_BINARY, sizeof(zeros), zeros};
    return FSUSER_OpenFileDirectly(&fh, ARCHIVE_ROMFS, archPath, filePath, FS_OPEN_READ, 0);
}

// 更新データの RomFS: 自分の RomFS の種類 5（3dbrew「Update RomFS?」）。タイトル ID 指定ではゲームから開けなかった
Result OpenUpdateRomfs(Handle &fh) {
    static const u32 lowpath[3] = {5, 0, 0};
    FS_Path archPath = {PATH_EMPTY, 1, ""};
    FS_Path filePath = {PATH_BINARY, sizeof(lowpath), lowpath};
    return FSUSER_OpenFileDirectly(&fh, ARCHIVE_ROMFS, archPath, filePath, FS_OPEN_READ, 0);
}


// ---------------------------------------------------------------------------
// 進み具合の画面（上: 文字 / 下: 棒）
// ---------------------------------------------------------------------------
// 全体のゲージ（0〜1000）。段階ごとに受け持つ範囲を決め、その中で進める
//   開く 0〜10 / 表の読み込み 10〜30 / ランダム化 30〜100 / 書き出し 100〜1000（本体と更新データは大きさで分ける）
class Progress {
public:
    Progress() : _start(svcGetSystemTick()) {}
    void SetPhase(const std::string &p, int lo, int hi) { _phase = p; _lo = lo; _hi = hi; _sub = 0; Trace(p); }
    // 段階の中の 1 歩（ランダム化の各項目など。stepsInPhase 歩で hi に届く）
    void Step(const std::string &s, int stepsInPhase = 1) {
        _step = s;
        _decile = -1;
        Trace("  " + s);
        _done = _total = 0;
        _overall = _lo + (_hi - _lo) * (_sub < stepsInPhase ? _sub : stepsInPhase) / (stepsInPhase ? stepsInPhase : 1);
        _sub++;
        Draw(true);
    }
    void Bytes(u64 done, u64 total) {
        _done = done;
        _total = total;
        if (total) {
            _overall = _lo + int((_hi - _lo) * done / total);
            const int dec = int(done * 10 / total);
            if (dec != _decile) { _decile = dec; Trace(Utils::Format("  %d0%% (%llu MB)", dec, done >> 20)); }
        }
        if (!_writeStart) _writeStart = svcGetSystemTick();
        Draw(false);
    }
    void Finish() { _overall = 1000; _step = "完了"; Draw(true); }
    void SetTitle(const std::string &t) { _title = t; }
    // 保存・リストア: 何個目のファイルか
    void Files(size_t done, size_t total, const std::string &name = std::string()) {
        if (total) _overall = _lo + int(u64(_hi - _lo) * done / total);
        _step = (total ? Utils::Format("%u / %u ファイル", unsigned(done), unsigned(total)) : Utils::Format("%u ファイル目", unsigned(done + 1))) +
                (name.empty() ? "" : "  " + name);
        Draw(false);
    }
    // 下画面の見出し（初めは「生成中」）
    void SetBottomTitle(const std::string &t) { _botTitle = t; }

private:
    void Draw(bool force) {
        const u64 now = svcGetSystemTick();
        if (!force && now - _last < SYSCLOCK_ARM11 / 2) return;   // 0.5 秒に 1 回
        _last = now;
        _free = SampleFree();
        const u32 sec = u32((now - _start) / SYSCLOCK_ARM11);
        const unsigned pct = unsigned(_overall / 10);
        // 残り時間: 書き出しが始まってからの速さで見積もる（時間のほとんどは書き出し）
        std::string left;
        if (_writeStart && _overall > _lo + 5 && _overall < 1000) {
            const double el = double(now - _writeStart) / SYSCLOCK_ARM11;
            const double rate = double(_overall - 100) / (el > 0.1 ? el : 0.1);   // 1 秒あたりの進み
            if (rate > 0) {
                const u32 l = u32(double(1000 - _overall) / rate);
                left = Utils::Format("のこり 約 %u 分 %02u 秒", l / 60, l % 60);
            }
        }
        for (int pass = 0; pass < 2; pass++) {   // 2 枚の画面の両方に描く
            ui::Canvas top(400, 240);
            top.Clear(ui::pal::Bg);
            top.Text(16, 14, _title, ui::pal::Title);
            top.Text(16, 50, _phase, ui::pal::Accent);
            top.Text(16, 74, ui::FitText(_step, 368), ui::pal::Text);
            if (_total) top.Text(16, 106, Utils::Format("%llu / %llu MB", _done >> 20, _total >> 20), ui::pal::Text);
            if (!left.empty()) top.Text(16, 128, left, ui::pal::TextDim);
            top.Text(16, 160, Utils::Format("空きメモリ: %u KB（生成中の最小 %u KB）", unsigned(_free >> 10), unsigned(g_minFree >> 10)),
                     ui::pal::TextDim);
            top.Text(16, 196, Utils::Format("経過 %u 分 %02u 秒", sec / 60, sec % 60), ui::pal::TextDim);
            top.Text(16, 216, "終わるまで電源を切ったり SD を抜いたりしないでください", ui::pal::TextDim);
            top.Present(OSD::GetTopScreen());

            ui::Canvas bot(320, 240, true);   // ピクセルバッファを使わない（生成中はメモリを空けておく）
            ui::DrawWindow(bot);
            ui::DrawTitle(bot, _botTitle, 310);
            bot.TextC({20, 60, 280, 20}, _phase, ui::pal::Accent);
            // 全体のゲージ
            const ui::Rect bar{20, 96, 280, 24};
            bot.Box(bar, ui::pal::FrameWhite);
            bot.Fill({bar.x + 2, bar.y + 2, (bar.w - 4) * _overall / 1000, bar.h - 4}, ui::pal::Green);
            bot.TextC({20, 124, 280, 20}, Utils::Format("全体 %u%%", pct), ui::pal::Text);
            // 今の段階の細いゲージ（書き出し中だけ）
            if (_total) {
                const ui::Rect sub{20, 156, 280, 8};
                bot.Box(sub, ui::pal::CellEdge);
                bot.Fill({sub.x + 1, sub.y + 1, int(u64(sub.w - 2) * _done / _total), sub.h - 2}, ui::pal::HeadBlue);
                bot.TextC({20, 168, 280, 20}, Utils::Format("このファイル %u%%", unsigned(_done * 100 / _total)), ui::pal::TextDim);
            }
            bot.Present(OSD::GetBottomScreen());
            ui::EndFrame();
        }
    }
    u64 _start, _last = 0, _writeStart = 0;
    std::string _title = "3ds-Randomizer  fa を作っています";
    std::string _phase, _step;
    u64 _done = 0, _total = 0;
    int _lo = 0, _hi = 0, _sub = 0, _overall = 0, _decile = -1;
    size_t _free = 0;
    std::string _botTitle = "生成中";
};


// 1 つの fa を .tmp に書き出す（名前を変えるのは 2 段目が終わってから。途中で失敗したら .tmp を消す）
bool WriteFa(const rnd::Arc0 &arc, const std::function<rnd::Arc0Content(int)> &content, const char *dir, u8 *buf, size_t cap,
             Progress &prog, std::string &error) {
    SdMakeDirs(dir);
    const std::string path = Join(dir, FaName()), tmp = path + ".tmp";
    SdDelete(tmp);
    SdDelete(path);
    Handle h;
    if (R_FAILED(FSUSER_OpenFile(&h, g_sdmc, fsMakePath(PATH_ASCII, tmp.c_str()), FS_OPEN_WRITE | FS_OPEN_CREATE, 0))) {
        error = "SD にファイルを作れません: " + tmp;
        return false;
    }
    SdSink sink(h, buf, cap);
    bool ok = arc.Write(sink, content, [&](uint64_t d, uint64_t t) { prog.Bytes(d, t); }, error) && sink.Flush();
    // 消せずに残っていた .tmp（ゲームが開いたままのもの）に上書きした時は、後ろの余りを切る
    if (ok && R_FAILED(FSFILE_SetSize(h, sink.Written()))) { ok = false; error = "SD のファイルの大きさを直せません: " + tmp; }
    if (!ok && error.empty()) error = "SD への書き込みに失敗しました（空き容量を確認してください）";
    FSFILE_Close(h);
    if (!ok) SdDelete(tmp);
    return ok;
}

// .tmp を本当の名前にする
// ゲームは起動時に開いた fa をずっと開いたままにするので、ゲーム中は名前を変えられないことがある。
// その時は .tmp の横に「入れ替え待ち」の印を置き、次にゲームを起動した時（ゲームが fa を開く前）に入れ替える
Result RenameSd(const std::string &from, const std::string &to) {
    return FSUSER_RenameFile(g_sdmc, fsMakePath(PATH_ASCII, from.c_str()), g_sdmc, fsMakePath(PATH_ASCII, to.c_str()));
}
bool FinishFa(const char *dir, bool &pending, std::string &error) {
    const std::string path = Join(dir, FaName()), tmp = path + ".tmp", mark = path + kReadySuffix;
    pending = false;
    SdDelete(mark);
    SdDelete(path + kRemoveSuffix);   // 前に「消す」を頼まれていても、新しく作った fa は消さない
    Result r = RenameSd(tmp, path);
    if (R_FAILED(r)) {
        SdDelete(path);
        r = RenameSd(tmp, path);
    }
    if (R_SUCCEEDED(r)) return true;
    Trace(Utils::Format("  名前を変えられません (0x%08lX)。次の起動時に入れ替えます", (unsigned long)r));
    Handle h;
    if (R_FAILED(FSUSER_OpenFile(&h, g_sdmc, fsMakePath(PATH_ASCII, mark.c_str()), FS_OPEN_WRITE | FS_OPEN_CREATE, 0))) {
        error = Utils::Format("名前を変えられません (0x%08lX): ", (unsigned long)r) + tmp;
        return false;
    }
    FSFILE_Close(h);
    pending = true;
    return true;
}

std::string SettingsSummary() {
    std::string s = Utils::Format("シード: %lu\n", (unsigned long)g_opt.seed);
    for (const Item &it : kItems)
        if (Shown(it)) s += std::string(it.label) + ": " + ValueText(it, it.get(g_opt)) + (Enabled(it) ? "" : "（無効）") + "\n";
    return s;
}

void SaveText(const char *path, const std::string &text) {
    File f;
    if (File::Open(f, path, File::RWC | File::TRUNCATE) == File::OPResult::SUCCESS) {
        f.Write(text.data(), text.size());
        f.Close();
    }
}

// 生成の本体。fsInit 済み・SD を開いた状態で呼ぶ
bool DoGenerate(std::string &error, std::string &report) {
    Progress prog;
    prog.SetPhase("1/4 元の fa を開いています", 0, 10);
    prog.Step("ゲームの RomFS");

    Handle baseH = 0, updH = 0;
    u64 baseOff = 0, baseSize = 0, updOff = 0, updSize = 0;
    if (R_FAILED(OpenOwnRomfs(baseH)) || !FindFa(baseH, baseOff, baseSize)) {
        if (baseH) FSFILE_Close(baseH);
        error = std::string("ゲームの RomFS から ") + FaName() + " を読めません" + RootFaList(baseH);
        return false;
    }
    // 更新データ（Ver1.1 以降）の fa。ゲームは同じファイルなら更新データ側を読むので、これが読めないとランダム化が効かない
    const Result updRc = OpenUpdateRomfs(updH);
    bool hasUpdate = R_SUCCEEDED(updRc) && FindFa(updH, updOff, updSize);
    if (!hasUpdate && updH) { FSFILE_Close(updH); updH = 0; }
    Trace(hasUpdate ? Utils::Format("  更新データの fa: %llu MB", updSize >> 20)
                    : Utils::Format("  更新データの fa: なし (0x%08lX)", (unsigned long)updRc));
    if (!hasUpdate) {
        const std::string q = R_SUCCEEDED(updRc)
            ? std::string("更新データに ") + FaName() + " がありません\n本体分だけで作りますか？"
            : Utils::Format("更新データを読めません (0x%08lX)\n更新データを入れている場合、本体分だけでは\nランダム化が効きません。本体分だけで作りますか？", (unsigned long)updRc);
        if (!ui::UiMessage(q, true, false)) {
            if (baseH) FSFILE_Close(baseH);
            error = "更新データの fa が読めないのでやめました";
            return false;
        }
    }

    struct Closer {
        Handle &a, &b;
        ~Closer() { if (a) FSFILE_Close(a); if (b) FSFILE_Close(b); }
    } closer{baseH, updH};

    RomfsSource baseSrc(baseH, baseOff, baseSize), updSrc(updH, updOff, updSize);

    // 読んでいるのが SD の生成済み fa ではないことを確かめる（LayeredFS の影響を受けていたら、ランダム化を重ねてしまう）
    const std::string basePath = Join(BaseDir(), FaName()), updPath = Join(UpdateDir(), FaName());
    const s64 oldBase = SdFileSize(basePath), oldUpd = SdFileSize(updPath);
    if (oldBase >= 0 && u64(oldBase) == baseSize) {
        u8 a[0x48], b[0x48];
        Handle h;
        bool same = false;
        if (R_SUCCEEDED(FSUSER_OpenFile(&h, g_sdmc, fsMakePath(PATH_ASCII, basePath.c_str()), FS_OPEN_READ, 0))) {
            u32 got = 0;
            same = baseSrc.Read(0, a, sizeof a) && R_SUCCEEDED(FSFILE_Read(h, &got, 0, b, sizeof b)) && got == sizeof b && std::memcmp(a, b, sizeof a) == 0;
            FSFILE_Close(h);
        }
        if (same) {
            error = "元の fa の代わりに、SD の生成済み fa が読まれているようです。\n"
                    "「生成した fa を消す」で消してから、ゲームを起動し直してください";
            return false;
        }
    }

    // 作業用の fa（SD の yw2_a.fa）。前回作ったもの（または途中で止まった .tmp）があれば、それに差分だけ書く。
    // 元の中身はいつも RomFS から読む。作業中は .tmp の名前にしておき、最後まで通ったら本当の名前に戻す
    const std::string baseTmp = basePath + ".tmp", updTmp = updPath + ".tmp";
    const s64 oldTmp = SdFileSize(baseTmp);
    bool reuse = false;
    {
        if (oldBase > 0) {
            SdDelete(baseTmp);
            reuse = R_SUCCEEDED(FSUSER_RenameFile(g_sdmc, fsMakePath(PATH_ASCII, basePath.c_str()), g_sdmc, fsMakePath(PATH_ASCII, baseTmp.c_str())));
        } else if (oldTmp > 0) {
            reuse = true;
        }
    }

    Trace(Utils::Format("  SD: fa %lld / .tmp %lld バイト → %s", (long long)oldBase, (long long)oldTmp, reuse ? "差分を試す" : "丸ごと書く"));
    prog.SetPhase("1/4 元の fa を開いています", 10, 30);
    prog.Step("fa の表を読み込み中");
    rnd::Arc0 base, update;
    // 初代は表の名前に版の番号が付いていて名前で探すので、そのフォルダの名前を残す
    const std::vector<std::string> keep = KeepNames();
    if (!base.Open(baseSrc, error, keep)) { error = "本体の fa: " + error; return false; }
    Trace(Utils::Format("  本体の fa: %u ファイル", unsigned(base.FileCount())));
    if (hasUpdate && !update.Open(updSrc, error, UpdateKeepNames())) { error = "更新データの fa: " + error; return false; }
    if (hasUpdate) Trace(Utils::Format("  更新データの fa: %u ファイル", unsigned(update.FileCount())));
    std::unique_ptr<rnd::JoinSource> joined;
    if (hasUpdate && !JoinUpdate(base, update, baseSrc, updSrc, joined, error)) return false;

    prog.SetPhase("2/4 ランダム化（妖怪の表など）", 30, 100);
    rnd::FileStore store(base, hasUpdate ? &update : nullptr);
    // ゲームごとのランダマイザー（2 段の流れは同じ）
    std::unique_ptr<rnd::Yw2Randomizer> r2;
    std::unique_ptr<rnd::Yw1Randomizer> r1;
    std::unique_ptr<rnd::Yw3Randomizer> r3;
    if (IsYw1()) r1.reset(new rnd::Yw1Randomizer(store, g_opt));
    else if (IsYw3()) r3.reset(new rnd::Yw3Randomizer(store, g_opt));
    else r2.reset(new rnd::Yw2Randomizer(store, g_opt));
    {
        auto step = [&](const char *s) { prog.Step(s, 8); };
        if (!(r1 ? r1->RunTables(step, error) : r3 ? r3->RunTables(step, error) : r2->RunTables(step, error))) return false;
    }

    auto openRw = [&](const std::string &path, Handle &h) {
        return R_SUCCEEDED(FSUSER_OpenFile(&h, g_sdmc, fsMakePath(PATH_ASCII, path.c_str()), FS_OPEN_READ | FS_OPEN_WRITE, 0));
    };
    Handle bh = 0;
    struct RwCloser {
        Handle &a;
        ~RwCloser() { if (a) FSFILE_Close(a); }
    } rwCloser{bh};
    std::unique_ptr<SdRwFile> bf;
    rnd::OutFa ob;

    // 差分: 前回の fa の表のファイルを入れ替える（大きいデータは書かない）
    bool diff = false;
    if (reuse) {
        prog.SetPhase("3/4 前回の fa に書き込み", 100, 500);
        prog.Step("前回の fa を確かめています");
        std::string why;
        if (openRw(baseTmp, bh)) {
            bf.reset(new SdRwFile(bh));
            bool noRoom = false;
            if (ob.Open(*bf, *bf, base, why) && store.CheckUnshared(ob, why) && store.CheckMerged(ob, why)) {
                prog.Step("妖怪の表などを書き込み中");
                if (store.ReplaceTables(ob, noRoom, why)) diff = true;
                else if (!noRoom) { error = why; return false; }   // 書き込みの失敗。.tmp は残す（次回また差分で使う）
            }
        } else {
            why = "開けません";
        }
        if (!diff) {
            Trace("  前回の fa は使わず作り直します: " + why);
            bf.reset();
            if (bh) { FSFILE_Close(bh); bh = 0; }
        }
    }
    // 更新データの fa は SD に置かない。Luma の LayeredFS は rom: と patch:（更新データ）の両方を
    // /luma/titles/0004000000155100/romfs/ に向けるので、本体の fa に更新データの中身を入れておけば両方に効く（元の exe と同じ）

    // 初回（または前回の fa が使えない時）: 元の fa を丸ごと書き出す
    if (!diff) {
        const u64 need = baseSize + (IsYw3() && hasUpdate ? updSize : 0) + (16u << 20);   // スキヤキは更新データの中身も入る
        const u64 freeB = SdFreeBytes() + u64(oldBase > 0 ? oldBase : 0) + u64(oldTmp > 0 ? oldTmp : 0) + u64(oldUpd > 0 ? oldUpd : 0);
        if (freeB < need) {
            error = Utils::Format("SD の空きが足りません\n必要: 約 %llu MB / 空き: 約 %llu MB", need >> 20, freeB >> 20);
            return false;
        }
        const size_t cap = 16 * 1024;   // 表の小さい書き込みをまとめる分だけ（データは Write の 128KB のかたまりで直接書く）
        if (!ui::HeapRoom(cap)) { error = Utils::Format("メモリが足りません (空き %u KB)", unsigned(ui::FreeHeapBytes() >> 10)); return false; }
        std::vector<u8> buf(cap);
        const int end = 960;
        prog.SetPhase(hasUpdate ? "3/4 書き出し（初回だけ・更新データ入り）" : "3/4 書き出し（初回だけ）", 100, end);
        prog.Step(basePath);
        if (!WriteFa(base, [&](int i) { return store.ContentForBase(i); }, BaseDir(), buf.data(), cap, prog, error)) return false;
        if (!openRw(baseTmp, bh)) { error = "書き出した fa を開けません"; return false; }
        bf.reset(new SdRwFile(bh));
        if (!ob.Open(*bf, *bf, base, error)) { error = "書き出した fa: " + error; return false; }
    }

    // 2 段目: 元の fa からマップ・ショップを 1 つずつ読み、作業用の fa にその場で書く。
    // 差分の時は、今回 OFF の項目も元に戻す（前回の結果を残さない）
    prog.SetPhase("4/4 ランダム化（マップ・ショップ）", diff ? 500 : 960, 1000);
    store.DropCache();
    store.SetOutputs(&ob, nullptr);
    auto step2 = [&](const char *s) { prog.Step(s, 5); };
    if (!(r1 ? r1->RunInPlace(store, diff, step2, error) : r3 ? r3->RunInPlace(store, diff, step2, error) : r2->RunInPlace(store, diff, step2, error))) {
        // 作業用の fa（.tmp）は残す。形は壊れていないので、次回は差分で短くやり直せる
        error += "\n（作業用の fa は残しました。次の生成は短時間で済みます）";
        return false;
    }
    bf.reset();
    if (bh) { FSFILE_Close(bh); bh = 0; }
    bool pending = false;
    if (!FinishFa(BaseDir(), pending, error)) return false;
    SdDelete(updPath);   // 前の版が作った更新データ用の fa（Luma は読まない）は消す
    SdDelete(updTmp);
    Trace(diff ? "  前回の fa に差分を書きました" : "  fa を丸ごと書き出しました");

    prog.Finish();
    // ランダム化の内容: 1 行ずつ書く（まとめた文字列を作らない）。表などはここで先に捨てる
    store.DropCache();
    // 名前は日本語で（元の fa の文字の表から。ランダム化では変えないファイル）。読めなければ英語のまま
    rnd::JpNames names;
    bool jpNames = false;
    {
        std::string e;
        jpNames = names.Load(store, r1 ? r1->View() : r3 ? r3->View() : r2->View(), e);
        if (!jpNames) Trace("  日本語の名前を読めなかった物は英語にしました: " + e);
        if (r1) r1->SetNames(&names);
        else if (r3) r3->SetNames(&names);
        else r2->SetNames(&names);
    }
    // fa と同じく libctru の SD 操作で書く（CTRPF の File とは混ぜない）
    {
        const std::string logPath = PluginDir() + "/" + kLogFile;
        SdDelete(logPath);
        Handle h;
        if (R_SUCCEEDED(FSUSER_OpenFile(&h, g_sdmc, fsMakePath(PATH_ASCII, logPath.c_str()), FS_OPEN_WRITE | FS_OPEN_CREATE, 0))) {
            TmpBuf tb(4096);   // 小さく分けて書くと遅いので、4KB ずつまとめる（スタックには置かない）
            char *const chunk = reinterpret_cast<char *>(tb.p);
            const size_t chunkSize = tb.n;
            size_t used = 0;
            u64 pos = 0;
            auto flush = [&]() { u32 w = 0; FSFILE_Write(h, &w, pos, chunk, u32(used), 0); pos += used; used = 0; };
            auto put = [&](const char *t) {
                for (size_t n = std::strlen(t); n > 0;) {
                    if (!chunkSize) return;
                    const size_t k = n < chunkSize - used ? n : chunkSize - used;
                    std::memcpy(chunk + used, t, k);
                    used += k; t += k; n -= k;
                    if (used == chunkSize) flush();
                }
            };
            put((std::string("3ds-Randomizer ") + PLUGIN_VERSION + "\n\n" + SettingsSummary() + "\n").c_str());
            if (r1) r1->WriteLog(put);
            else if (r3) r3->WriteLog(put);
            else r2->WriteLog(put);
            if (used) flush();
            FSFILE_Close(h);
        }
    }
    // 検索用ファイル: ランダム化した表がまだメモリにあるので、fa を読み直さずに書ける
    {
        const rnd::GameView view = r1 ? r1->View() : r3 ? r3->View() : r2->View();
        std::string e;
        size_t count = 0;
        // 日本語の名前が読めなかった時は鍵を変えておく（次の検索で作り直す）
        const std::string key = IndexKey() + (jpNames ? "" : " names=en");
        if (!WriteIndexFile([&](rnd::Sink &out, std::string &) { return rnd::WriteIndex(view, key, out, count); }, e)) {
            SdDelete(IndexPath());   // 古いものは残さない（検索の時に fa から作り直す）
            Trace("  検索用ファイル: " + e);
        }
    }
    report = Utils::Format("シード %lu で作りました\n", (unsigned long)g_opt.seed) + basePath + "\n" +
             (hasUpdate ? std::string("（更新データの中身入り）\n") : std::string("（更新データの fa は無かったので本体分だけ）\n")) +
             (pending ? "ゲームが今の fa を使っているので、次の起動時に入れ替えます\n" : "") +
             "ランダム化の内容: " + kLogFile;
    return true;
}
} // namespace

// ---------------------------------------------------------------------------
// 公開する関数
// ---------------------------------------------------------------------------
Options &Opt() {
    if (!g_loaded) Load();
    return g_opt;
}

void Save() {
    std::string s = Utils::Format("seed=%lu\nseed_fixed=%d\n", (unsigned long)Opt().seed, g_seedFixed ? 1 : 0);
    for (const Item &it : kItems) s += Utils::Format("%s=%d\n", it.key, it.get(g_opt));
    SaveText(kSettingsFile, s);
}

bool HasSettings() { return File::Exists(kSettingsFile); }

const Item *Items() { return kItems; }
int ItemCount() { return kItemCount; }
const char *const kTabNames[4] = {"特性 (1)", "特性 (2)", "野生エリア", "その他"};

int ValueCount(const Item &it) {
    switch (it.kind) {
    case Kind::Mode3: return 3;
    case Kind::Stat3: return 4;
    case Kind::Rand2:
    case Kind::Check: return 2;
    case Kind::Percent: return 101;
    }
    return 1;
}

std::string ValueText(const Item &it, int v) {
    static const char *const mode3[] = {"変更しない", "ランダム(進化連動)", "完全ランダム"};
    static const char *const stat3[] = {"変更しない", "入れ替え", "ランダム", "ランダム(ランク準拠)"};
    switch (it.kind) {
    case Kind::Mode3: return mode3[v % 3];
    case Kind::Stat3: return stat3[v % 4];
    case Kind::Rand2: return v ? "ランダム" : "変更しない";
    case Kind::Check: return v ? "ON" : "OFF";
    case Kind::Percent: return v ? Utils::Format("+%d%%", v) : std::string("変更しない");
    }
    return "";
}

bool Enabled(const Item &it) { return it.parent < 0 || kItems[it.parent].get(Opt()) != 0; }

// 初代に無い項目は出さない（魂は無い。詰み防止はいつも入れる。仲間にできない妖怪の解禁はまだ）。
// バスターズT はスキヤキだけ。スキヤキも詰み防止はいつも入れる
bool Shown(const Item &it) {
    const bool bt = std::strncmp(it.key, "bt", 2) == 0;   // バスターズT はスキヤキだけ
    if (IsYw3()) return std::strcmp(it.key, "avoidBlocked") != 0;   // 詰み防止はいつも入れる（元の YW3 と同じ）
    if (bt) return false;
    if (!IsYw1()) return true;
    return std::strcmp(it.key, "soul") != 0 && std::strcmp(it.key, "avoidBlocked") != 0 && std::strcmp(it.key, "unlockUnscoutable") != 0;
}

// 初代で中身の違う項目の説明
const char *Help(const Item &it) {
    if (IsYw3()) {
        static const struct { const char *key, *help; } kYw3[] = {
            {"tribe", "妖怪の種族（イサマシ・ゴーケツ・エンマ・ハグレなど）を変える。\nランダム(進化連動): 進化した後も進化前と同じ種族"},
            {"rarity", "レア妖怪かどうかを変える（1 割ほどがレアになる）。\nランダム(進化連動): 進化した後も進化前と同じ"},
            {"baseStat", "入れ替え: HP・ちから・ようりょく・まもり・すばやさの並びを入れ替える\nランダム: ランクとほぼ関係なく決まる（レア・レジェンドは高め）\nランダム(ランク準拠): 強さの合計はランクで決まり、配分だけランダム\n　（上のランクほど必ず強い）"},
            {"newEvolution", "進化しない妖怪の 2〜3 割ほどを 2 体ずつ組にして、新しく進化を付ける"},
            {"wild", "草むらなどで出る妖怪を、マップごとに入れ替える。\n仲間にできる妖怪は、枠が足りればどこかのマップに出る\n（クエスト・合体で要る妖怪は決まった場所に出す）"},
            {"soul", "どの妖怪からどの魂ができるかを入れ替える"},
            {"legendary", "封印を解いて仲間にするレジェンド妖怪を選び直す\n（レジェンド・レジェンドミステリー・パイオニアのどれかになる）"},
            {"unlockUnscoutable", "指名手配・黒服など、ボス以外で本来は仲間にできない妖怪を\n仲間にできるようにする（ボスは対象外）"},
            {"shop", "お店の品物をランダムにする（大事なものは変えない。\nクエストで要る物は決まった店で売る）"},
        };
        for (const auto &h : kYw3) if (std::strcmp(it.key, h.key) == 0) return h.help;
        return it.help;
    }
    if (!IsYw1()) return it.help;
    static const struct { const char *key, *help; } kYw1[] = {
        {"rarity", "レア妖怪かどうかを変える（1 割ほどがレアになる）。\nランダム(進化連動): 進化した後も進化前と同じ"},
        {"baseStat", "入れ替え: HP・ちから・ようりょく・まもり・すばやさの並びを入れ替える\nランダム: ランクとほぼ関係なく決まる（レア・レジェンドは高め）\nランダム(ランク準拠): 強さの合計はランクで決まり、配分だけランダム\n　（上のランクほど必ず強い）"},
        {"newEvolution", "進化しない妖怪の 2〜3 割ほどを 2 体ずつ組にして、新しく進化を付ける"},
        {"wild", "草むらなどで出る妖怪を、マップごとに入れ替える。\n仲間にできる妖怪は、枠が足りればどこかのマップに出る"},
    };
    for (const auto &h : kYw1) if (std::strcmp(it.key, h.key) == 0) return h.help;
    return it.help;
}

int ChangedCount() {
    int n = 0;
    for (const Item &it : kItems) if (it.get(Opt()) != 0 && Enabled(it) && Shown(it)) n++;
    return n;
}

void PresetAllRandom() {
    Options &o = Opt();
    const u32 seed = o.seed;
    o = Options();
    o.seed = seed;
    o.tribe = o.rank = o.rarity = o.attribute = Mode::Follow;
    o.attack = o.technique = o.inspirit = o.soultimate = Mode::Follow;
    o.btA = o.btX = o.btY = o.btSoultimate = o.btSkill = Mode::Follow;   // スキヤキだけ（ほかでは使わない）
    o.baseStat = StatMode::RankBased;
    o.drop = o.expCurve = o.skill = o.evolution = o.fusion = o.soul = true;
    o.scaleMoney = o.scaleExp = true;
    o.staticYokai = o.wild = true;
    o.legendary = o.legendRequirement = true;
    o.crank = o.treasure = o.shop = true;
    o.avoidBlocked = true;
    Save();
}

void PresetClear() {
    const u32 seed = Opt().seed;
    g_opt = Options();
    g_opt.seed = seed;
    Save();
}

void NewSeed() {
    u64 t = svcGetSystemTick();
    t ^= t >> 29;
    t *= 0xBF58476D1CE4E5B9ULL;
    t ^= t >> 32;
    g_opt.seed = u32(t) ? u32(t) : 1;
    g_seedFixed = false;
    if (g_loaded) Save();
}

void FixSeed(u32 seed) {
    Opt().seed = seed;
    g_seedFixed = true;
    Save();
}

int GeneratedSizeMb() {
    fsInit();
    int mb = -1;
    if (OpenSd()) {
        const s64 s = SdFileSize(Join(BaseDir(), FaName()));
        if (s >= 0) mb = int(s >> 20);
        CloseSd();
    }
    fsExit();
    return mb;
}

bool Generate() {
    Opt();
    // 生成のたびに新しいシード。数字で入れたシードは、次の 1 回だけそのまま使う（前と同じ結果を作り直す用）
    const bool fixedSeed = g_seedFixed;
    if (!fixedSeed) NewSeed();
    // スキヤキ: 詰み防止は 5 章までしか確かめられていない（元にしたツールと同じ）
    const char *warn = IsYw3() ? "注意: スキヤキは 6 章以降、ストーリーで詰むおそれがあります\n" : "";
    if (!ui::UiMessage(Utils::Format("この設定で fa を作ります（シード %lu）\n変える項目: %d 個\n%s初回は 15 分ほど、2 回目からは短時間で終わります\n作った後は再起動で遊べます\nよろしいですか？",
                                     (unsigned long)g_opt.seed, ChangedCount(), warn), true, true)) {
        ui::UiMessage("生成をやめました");
        ui::RestoreMenuScreens();
        return false;
    }
    // 前回の途中経過を消して、最初から書く
    // 大きな確保の前に空きを確かめる。CTRPF 自身もメモリを使うので 192KB は残す（足りないとゲームごと落ちる）
    rnd::MemCheck() = [](size_t bytes) { return ui::HeapRoom(bytes + 192 * 1024); };
    g_traceStart = svcGetSystemTick();
    g_trace.clear();
    g_minFree = ui::FreeHeapBytes();
    Trace(std::string("生成開始 ") + PLUGIN_VERSION + Utils::Format(" シード %lu 空きメモリ %u KB", (unsigned long)g_opt.seed, unsigned(ui::FreeHeapBytes() >> 10)));
    Save();
    ui::ReleaseCanvasBuffers();   // 設定画面の絵のバッファ（150KB）を返してから始める
    fsInit();   // 参照カウント付き
    std::string error, report;
    bool ok = OpenSd();
    if (!ok) error = "SD を開けません";
    else ok = DoGenerate(error, report);
    if (ok) g_changedNow = true;
    if (ok && fixedSeed) { g_seedFixed = false; Save(); }
    if (g_sdmc) UpdateBand();
    CloseSd();
    fsExit();
    Trace(ok ? std::string("完了") : "失敗: " + error);
    ui::ReleaseCanvasBuffers();
    ui::RestoreMenuScreens();
    if (!ok) {
        std::string detail = error + Utils::Format("\n\n空きメモリ: 今 %u KB / 生成中の最小 %u KB\n\n途中経過（最後の 20 行）:",
                                                   unsigned(ui::FreeHeapBytes() >> 10), unsigned(g_minFree >> 10));
        for (const std::string &l : g_trace) detail += "\n" + l;
        std::vector<std::string>().swap(g_trace);
        MessageBox("fa を作れませんでした", detail)();
        return false;
    }
    std::vector<std::string>().swap(g_trace);
    // 完了画面は自前の画面で 1 回だけ出す（CTRPF の MessageBox を続けて出していた所で固まったため）
    const bool home = ui::UiMessage(Utils::Format("fa を作りました（シード %lu）\n空きメモリ: 今 %u KB / 最小 %u KB\nゲームを起動し直すと遊べます\nHOME メニューに戻りますか？",
                                                  (unsigned long)g_opt.seed, unsigned(ui::FreeHeapBytes() >> 10), unsigned(g_minFree >> 10)),
                                    true, true);
    ui::ReleaseCanvasBuffers();
    ui::RestoreMenuScreens();
    (void)report;
    if (home) Process::ReturnToHomeMenu();
    return true;
}

// 999 ダメージのバグを直す: 属性ダメージの欄の「整数・小数の種類」だけを中身に合わせる。
// ほかのランダマイザー（または前の版）で作った fa でストーリーを始めていて、この 3gx に移った人のため。
// ランダム化の中身は変えないので、遊んでいたセーブデータはそのまま使える。
// 戻り値: 1 = 直した / 0 = 直す所が無かった / -1 = 開けない（ゲームが使用中など） / -2 = 失敗
static int RepairAttrFa(const std::string &path, int &fixed, std::string &error) {
    fixed = 0;
    Handle h;
    if (R_FAILED(FSUSER_OpenFile(&h, g_sdmc, fsMakePath(PATH_ASCII, path.c_str()), FS_OPEN_READ | FS_OPEN_WRITE, 0))) return -1;
    struct C { Handle h; ~C() { FSFILE_Close(h); } } closer{h};
    SdRwFile f(h);
    rnd::Arc0 arc;
    if (!arc.Open(f, error, KeepNames())) { error = "fa を読めません: " + error; return -2; }
    // 初代は chara_param の一番新しい版（ゲームが使う方）
    std::string param = "data/res/character/chara_param_0.03a.cfg.bin";
    if (IsYw1()) {
        rnd::FileStore fs(arc, nullptr);
        const std::string n = rnd::Yw1Randomizer::Latest(fs, "data/res/character/", "chara_param");
        param = n.empty() ? std::string() : "data/res/character/" + n;
    }
    const int idx = param.empty() ? -1 : arc.Find(param);
    rnd::Bytes b;
    if (idx < 0 || !arc.ReadFile(idx, b)) { error = "chara_param を読めません"; return -2; }
    const size_t size = b.size();
    fixed = IsYw1() ? rnd::Yw1Randomizer::FixAttributeTypes(b) : rnd::FixAttributeTypes(b);
    if (fixed < 0 || b.size() != size) { error = "chara_param の形が想定と違うので、直しませんでした"; return -2; }
    if (fixed == 0) return 0;
    if (!f.WriteAt(arc.DataOffset() + arc.FileAt(idx).offset, b.data(), b.size())) { error = "SD に書けません"; return -2; }
    return 1;
}

void RepairAttributes() {
    if (IsYw3()) {
        // スキヤキの属性ダメージの欄の形はまだ確かめていない（推測で書き換えない）
        MessageBox("999ダメージバグを直す", "スキヤキはまだ対応していません")();
        return;
    }
    if (!(MessageBox("999ダメージバグを直す",
                     "ほかのランダマイザーで作った fa でストーリーを始めていて、\n"
                     "この 3gx に移った時の、妖術で 999 ダメージになるバグを直します。\n"
                     "（属性ダメージの欄の「整数・小数の種類」だけを書き換えます）\n\n"
                     "注意: ランダム化された要素（妖怪・ステータス・技・弱点の倍率・\n"
                     "ショップ・宝箱など）はそのままです。作り直さないので、\n"
                     "今のセーブデータのまま遊べます。\n\n"
                     "よろしいですか？", DialogType::DialogYesNo))()) return;
    fsInit();
    std::string msg, error;
    if (OpenSd()) {
        const std::string path = Join(BaseDir(), FaName());
        std::string target = path;
        if (SdFileSize(path + kReadySuffix) >= 0 && SdFileSize(path + ".tmp") > 0) target = path + ".tmp";   // 入れ替え待ちの方
        if (SdFileSize(target) <= 0) {
            msg = "生成した fa がありません";
        } else {
            int fixed = 0;
            const int r = RepairAttrFa(target, fixed, error);
            if (r == 1) { msg = Utils::Format("直しました（%d 体）\nゲームを起動し直すと反映されます", fixed); g_changedNow = true; }
            else if (r == 0) msg = "直す所はありませんでした（すでに直っています）";
            else if (r == -1) {
                Handle h;
                const std::string mark = path + kFixSuffix;
                if (R_SUCCEEDED(FSUSER_OpenFile(&h, g_sdmc, fsMakePath(PATH_ASCII, mark.c_str()), FS_OPEN_WRITE | FS_OPEN_CREATE, 0))) {
                    FSFILE_Close(h);
                    msg = "ゲームが fa を使っているので、次にゲームを起動した時に直します";
                } else {
                    msg = "fa を開けませんでした";
                }
            } else msg = "直せませんでした: " + error;
        }
        UpdateBand();
        CloseSd();
    } else {
        msg = "SD を開けません";
    }
    fsExit();
    MessageBox("999ダメージバグを直す", msg)();
}

// ---------------------------------------------------------------------------
// ランダム化の保存・リストア（スロット 1〜5）
// 保存: ゲームの元の fa と SD の fa を比べ、違う所だけを /luma/plugins/0004000000155100/saves/slotN.sav に書く。
//       ランダム化の内容（random_log.txt）も slotN_log.txt に写す
// リストア: SD の fa に、保存した中身を書き戻す（fa の書き直しはしない）
// ---------------------------------------------------------------------------
namespace {
constexpr int kSlots = 10;
constexpr u32 kNameMax = 24;   // 保存の名前の長さ（文字数。日本語も可）
std::string SaveDir() { return PluginDir() + "/saves"; }
std::string SlotPath(int i) { return SaveDir() + Utils::Format("/slot%d.sav", i + 1); }
std::string SlotLogPath(int i) { return SaveDir() + Utils::Format("/slot%d_log.txt", i + 1); }
std::string SlotIndexPath(int i) { return SaveDir() + Utils::Format("/slot%d_index.txt", i + 1); }
std::string LogPath() { return PluginDir() + "/" + kLogFile; }

// ゲームの元の fa（RomFS と更新データ）
struct OriginalFa {
    Handle baseH = 0, updH = 0;
    std::unique_ptr<RomfsSource> baseSrc, updSrc;
    rnd::Arc0 base, update;
    std::unique_ptr<rnd::JoinSource> joined;   // スキヤキ: 統合の fa の、更新データにだけあるファイルの読み先
    bool hasUpdate = false;
    ~OriginalFa() {
        if (baseH) FSFILE_Close(baseH);
        if (updH) FSFILE_Close(updH);
    }
    bool Open(std::string &error, const std::vector<std::string> &keep = KeepNames()) {
        u64 bo = 0, bs = 0, uo = 0, us = 0;
        if (R_FAILED(OpenOwnRomfs(baseH)) || !FindFa(baseH, bo, bs)) { error = std::string("ゲームの RomFS から ") + FaName() + " を読めません" + RootFaList(baseH); return false; }
        hasUpdate = R_SUCCEEDED(OpenUpdateRomfs(updH)) && FindFa(updH, uo, us);
        if (!hasUpdate && updH) { FSFILE_Close(updH); updH = 0; }
        baseSrc.reset(new RomfsSource(baseH, bo, bs));
        if (!base.Open(*baseSrc, error, keep)) { error = "本体の fa: " + error; return false; }
        if (hasUpdate) {
            updSrc.reset(new RomfsSource(updH, uo, us));
            if (!update.Open(*updSrc, error, IsYw3() ? UpdateKeepNames() : keep)) { error = "更新データの fa: " + error; return false; }
            if (!JoinUpdate(base, update, *baseSrc, *updSrc, joined, error)) return false;
        }
        return true;
    }
};

// SD のファイルを丸ごと写す（無ければ false）
bool SdCopy(const std::string &from, const std::string &to) {
    Handle a = 0, b = 0;
    if (R_FAILED(FSUSER_OpenFile(&a, g_sdmc, fsMakePath(PATH_ASCII, from.c_str()), FS_OPEN_READ, 0))) return false;
    SdDelete(to);
    if (R_FAILED(FSUSER_OpenFile(&b, g_sdmc, fsMakePath(PATH_ASCII, to.c_str()), FS_OPEN_WRITE | FS_OPEN_CREATE, 0))) { FSFILE_Close(a); return false; }
    TmpBuf tb(16 * 1024);
    u8 *const buf = tb.p;
    u64 size = 0, pos = 0;
    FSFILE_GetSize(a, &size);
    bool ok = tb.n != 0;
    while (ok && pos < size) {
        u32 n = u32(size - pos < tb.n ? size - pos : tb.n), got = 0, w = 0;
        ok = R_SUCCEEDED(FSFILE_Read(a, &got, pos, buf, n)) && got == n && R_SUCCEEDED(FSFILE_Write(b, &w, pos, buf, n, 0)) && w == n;
        pos += n;
    }
    FSFILE_Close(a);
    FSFILE_Close(b);
    if (!ok) SdDelete(to);
    return ok;
}

// 保存ファイルの説明から 1 行（"key=value"）
std::string HeaderValue(const std::string &h, const char *key) { return rnd::SaveHeaderValue(h, key); }

// random_log.txt の頭からシードを読む（生成した時の設定）。無ければ空
std::string SeedFromLog() {
    Handle h;
    if (R_FAILED(FSUSER_OpenFile(&h, g_sdmc, fsMakePath(PATH_ASCII, LogPath().c_str()), FS_OPEN_READ, 0))) return "";
    char buf[512] = {};
    u32 got = 0;
    FSFILE_Read(h, &got, 0, buf, sizeof buf - 1);
    FSFILE_Close(h);
    const char *p = std::strstr(buf, "シード: ");
    if (!p) return "";
    p += std::strlen("シード: ");
    std::string s;
    while (*p >= '0' && *p <= '9') s += *p++;
    return s;
}

// スロットの保存ファイルの説明を読む（無い・読めない時は false。readable: ファイルはあるが読めない時 false）
bool SlotHeader(int i, std::string &header, bool &exists) {
    Handle h;
    exists = false;
    if (R_FAILED(FSUSER_OpenFile(&h, g_sdmc, fsMakePath(PATH_ASCII, SlotPath(i).c_str()), FS_OPEN_READ, 0))) return false;
    exists = true;
    SdRwFile f(h);
    std::string error;
    const bool ok = rnd::ReadSaveHeader(f, header, error);
    FSFILE_Close(h);
    return ok;
}

// スロットの一覧（選ぶ画面に出す文字）: 「1: 名前  日時  シード」
std::vector<std::string> SlotLabels() {
    std::vector<std::string> v;
    for (int i = 0; i < kSlots; i++) {
        std::string label = Utils::Format("%d: ", i + 1), header;
        bool exists = false;
        if (SlotHeader(i, header, exists)) {
            const std::string name = HeaderValue(header, "name"), seed = HeaderValue(header, "seed");
            label += (name.empty() ? std::string("（名前なし）") : name) + "  " + HeaderValue(header, "date") + "  シード " + (seed.empty() ? "?" : seed);
        } else {
            label += exists ? "（読めません）" : "（空き）";
        }
        v.push_back(label);
    }
    return v;
}

int ChooseSlot(const std::string &title) {
    std::vector<std::string> labels = SlotLabels();
    Keyboard kb(title, labels);
    return kb.Open();
}

// 名前を聞く（B でやめたら false）。前後の空白は消す
bool AskName(const std::string &title, const std::string &start, std::string &name) {
    Keyboard kb(title + Utils::Format("\n%u 文字まで。空のままでも保存できます", (unsigned)kNameMax));
    kb.SetMaxLength(kNameMax);
    std::string s = start;
    if (kb.Open(s, start) < 0) return false;
    size_t a = s.find_first_not_of(' '), b = s.find_last_not_of(' ');
    name = a == std::string::npos ? "" : s.substr(a, b - a + 1);
    return true;
}

// 保存・リストアの前後の共通の準備（生成と同じ: メモリの見張り・途中経過・SD）
struct SlotSession {
    SlotSession() {
        rnd::MemCheck() = [](size_t bytes) { return ui::HeapRoom(bytes + 192 * 1024); };
        g_traceStart = svcGetSystemTick();
        g_trace.clear();
        g_minFree = ui::FreeHeapBytes();
        ui::ReleaseCanvasBuffers();
        fsInit();
        ok = OpenSd();
    }
    ~SlotSession() {
        CloseSd();
        fsExit();
        ui::ReleaseCanvasBuffers();
        ui::RestoreMenuScreens();
    }
    bool ok = false;
};

void ShowFailure(const char *title, const std::string &error) {
    std::string detail = error + "\n\n途中経過:";
    for (const std::string &l : g_trace) detail += "\n" + l;
    std::vector<std::string>().swap(g_trace);
    MessageBox(title, detail)();
}

bool DoSaveSlot(int slot, const std::string &name, std::string &error) {
    Progress prog;
    prog.SetTitle("3ds-Randomizer  ランダム化を保存しています");
    prog.SetBottomTitle("保存中");
    prog.SetPhase("元の fa を開いています", 0, 50);
    prog.Step("ゲームの RomFS");
    const std::string path = Join(BaseDir(), FaName()), tmp = path + ".tmp";
    // 次の起動で入れ替える fa があれば、そちらが今の結果
    const std::string target = (SdFileSize(path + kReadySuffix) >= 0 && SdFileSize(tmp) > 0) ? tmp : path;
    if (SdFileSize(target) <= 0) { error = "生成した fa がありません"; return false; }
    OriginalFa orig;
    if (!orig.Open(error)) return false;
    rnd::FileStore store(orig.base, orig.hasUpdate ? &orig.update : nullptr);
    MarkTouched(store);

    Handle h;
    if (R_FAILED(FSUSER_OpenFile(&h, g_sdmc, fsMakePath(PATH_ASCII, target.c_str()), FS_OPEN_READ, 0))) { error = "SD の fa を開けません"; return false; }
    struct C { Handle h; ~C() { FSFILE_Close(h); } } closer{h};
    SdRwFile cur(h);
    rnd::OutFa of;
    if (!of.Open(cur, cur, orig.base, error)) { error = "SD の fa: " + error; return false; }
    if (!store.CheckMerged(of, error)) return false;

    // 説明: 日時・シード・版など
    const time_t now = time(nullptr);
    const struct tm *t = gmtime(&now);   // 3DS の時計（本体の設定の時刻）
    std::string header = name.empty() ? "" : "name=" + name + "\n";
    header += Utils::Format("date=%04d-%02d-%02d %02d:%02d\n", t->tm_year + 1900, t->tm_mon + 1, t->tm_mday, t->tm_hour, t->tm_min);
    header += "seed=" + SeedFromLog() + "\n";
    header += std::string("version=") + PLUGIN_VERSION + "\n";
    header += std::string("update=") + (orig.hasUpdate ? "1" : "0") + "\n";

    SdMakeDirs(SaveDir());
    const std::string out = SlotPath(slot), outTmp = out + ".tmp";
    SdDelete(outTmp);
    Handle oh;
    if (R_FAILED(FSUSER_OpenFile(&oh, g_sdmc, fsMakePath(PATH_ASCII, outTmp.c_str()), FS_OPEN_WRITE | FS_OPEN_CREATE, 0))) { error = "保存ファイルを作れません"; return false; }
    TmpBuf tb(16 * 1024);
    bool ok = tb.n != 0;
    if (!ok) error = "保存に使うメモリが足りません";
    if (ok) {
        SdSink sink(oh, tb.p, tb.n);
        prog.SetPhase("今の fa と比べています", 50, 1000);
        ok = rnd::SaveRandomization(store, of, header, sink, [&](size_t d, size_t n) { prog.Files(d, n); }, error) && sink.Flush();
        if (ok && R_FAILED(FSFILE_SetSize(oh, sink.Written()))) ok = false;
    }
    FSFILE_Close(oh);
    if (!ok) {
        SdDelete(outTmp);
        if (error.empty()) error = "SD に書けません（空き容量を確認してください）";
        return false;
    }
    SdDelete(out);
    if (R_FAILED(RenameSd(outTmp, out))) { error = "保存ファイルの名前を変えられません"; return false; }
    if (!SdCopy(LogPath(), SlotLogPath(slot))) SdDelete(SlotLogPath(slot));
    if (!SdCopy(IndexPath(), SlotIndexPath(slot))) SdDelete(SlotIndexPath(slot));   // 検索用ファイルも一緒に
    prog.Finish();
    return true;
}

bool DoRestoreSlot(int slot, std::string &error) {
    Progress prog;
    prog.SetTitle("3ds-Randomizer  保存したランダム化に戻しています");
    prog.SetBottomTitle("戻しています");
    prog.SetPhase("元の fa を開いています", 0, 50);
    prog.Step("ゲームの RomFS");
    Handle sh;
    if (R_FAILED(FSUSER_OpenFile(&sh, g_sdmc, fsMakePath(PATH_ASCII, SlotPath(slot).c_str()), FS_OPEN_READ, 0))) { error = "保存ファイルがありません"; return false; }
    struct C { Handle h; ~C() { FSFILE_Close(h); } } slotCloser{sh};
    SdRwFile save(sh);
    std::string header;
    if (!rnd::ReadSaveHeader(save, header, error)) return false;

    OriginalFa orig;
    if (!orig.Open(error)) return false;
    if (HeaderValue(header, "update") != (orig.hasUpdate ? "1" : "0")) {
        error = "保存した時と、更新データの有り無しが違います";
        return false;
    }
    rnd::FileStore store(orig.base, orig.hasUpdate ? &orig.update : nullptr);
    MarkTouched(store);

    // 生成の差分と同じ: 作業中は .tmp の名前にして、最後に戻す（ゲームが使っていれば次の起動で入れ替える）
    const std::string path = Join(BaseDir(), FaName()), tmp = path + ".tmp";
    const bool pendingBefore = SdFileSize(path + kReadySuffix) >= 0 && SdFileSize(tmp) > 0;
    if (!pendingBefore) {
        if (SdFileSize(path) <= 0) { error = "生成した fa がありません（先に一度生成してください）"; return false; }
        SdDelete(tmp);
        if (R_FAILED(RenameSd(path, tmp))) { error = "SD の fa の名前を変えられません"; return false; }
    }
    Handle h;
    if (R_FAILED(FSUSER_OpenFile(&h, g_sdmc, fsMakePath(PATH_ASCII, tmp.c_str()), FS_OPEN_READ | FS_OPEN_WRITE, 0))) {
        if (!pendingBefore) RenameSd(tmp, path);
        error = "SD の fa を開けません";
        return false;
    }
    bool ok;
    {
        struct C2 { Handle h; ~C2() { FSFILE_Close(h); } } closer{h};
        SdRwFile cur(h);
        rnd::OutFa of;
        ok = of.Open(cur, cur, orig.base, error) && store.CheckUnshared(of, error) && store.CheckMerged(of, error);
        if (ok) {
            store.SetOutputs(&of, nullptr);
            prog.SetPhase("保存した中身を書いています", 50, 1000);
            bool noRoom = false;
            ok = rnd::RestoreRandomization(store, of, save, [&](size_t d, size_t n) { prog.Files(d, n); }, noRoom, error);
            if (!ok && noRoom) error += "\n（今の fa に入りきりません。一度生成し直してから戻してください）";
        }
    }
    bool pending = false;
    std::string e2;
    if (!FinishFa(BaseDir(), pending, e2) && ok) { error = e2; ok = false; }
    if (!ok) return false;
    // ランダム化の内容も戻す
    if (!SdCopy(SlotLogPath(slot), LogPath())) SdDelete(LogPath());
    if (!SdCopy(SlotIndexPath(slot), IndexPath())) SdDelete(IndexPath());   // 無ければ検索の時に fa から作る
    prog.Finish();
    return true;
}
// 保存ファイルの名前だけを変える（.tmp に写してから入れ替える）
bool RenameSlot(int slot, const std::string &name, std::string &error) {
    const std::string path = SlotPath(slot), tmp = path + ".tmp";
    Handle sh;
    if (R_FAILED(FSUSER_OpenFile(&sh, g_sdmc, fsMakePath(PATH_ASCII, path.c_str()), FS_OPEN_READ, 0))) { error = "保存ファイルがありません"; return false; }
    bool ok;
    {
        struct C { Handle h; ~C() { FSFILE_Close(h); } } closer{sh};
        SdRwFile src(sh);
        std::string header;
        if (!rnd::ReadSaveHeader(src, header, error)) return false;
        header = rnd::SetSaveHeaderValue(header, "name", name);
        SdDelete(tmp);
        Handle oh;
        if (R_FAILED(FSUSER_OpenFile(&oh, g_sdmc, fsMakePath(PATH_ASCII, tmp.c_str()), FS_OPEN_WRITE | FS_OPEN_CREATE, 0))) { error = "保存ファイルを作れません"; return false; }
        TmpBuf tb(16 * 1024);
        ok = tb.n != 0;
        if (!ok) error = "名前の変更に使うメモリが足りません";
        if (ok) {
            SdSink sink(oh, tb.p, tb.n);
            ok = rnd::RewriteSaveHeader(src, header, sink, error) && sink.Flush();
            if (ok && R_FAILED(FSFILE_SetSize(oh, sink.Written()))) ok = false;
        }
        FSFILE_Close(oh);
    }
    if (!ok) {
        SdDelete(tmp);
        if (error.empty()) error = "SD に書けません（空き容量を確認してください）";
        return false;
    }
    SdDelete(path);
    if (R_FAILED(RenameSd(tmp, path))) { error = "保存ファイルの名前を変えられません"; return false; }
    return true;
}

std::string SlotTitle(int slot, const std::string &header) {
    const std::string name = HeaderValue(header, "name");
    return Utils::Format("スロット %d", slot + 1) + (name.empty() ? "" : "「" + name + "」");
}
} // namespace

void SaveSlotEntry() {
    SlotSession session;
    if (!session.ok) { MessageBox("SD を開けません")(); return; }
    const int slot = ChooseSlot("ランダム化を保存\n今の fa のランダム化を、どのスロットに保存しますか？");
    if (slot < 0) return;
    std::string old, name;
    bool exists = false;
    const bool used = SlotHeader(slot, old, exists);
    if (exists && !(MessageBox("ランダム化を保存",
                               (used ? SlotTitle(slot, old) : Utils::Format("スロット %d", slot + 1)) +
                                   " には保存があります。\n上書きしますか？", DialogType::DialogYesNo))()) return;
    if (!AskName(Utils::Format("スロット %d に付ける名前", slot + 1), used ? HeaderValue(old, "name") : "", name)) return;
    std::string error;
    Trace(Utils::Format("保存 スロット %d", slot + 1));
    if (!DoSaveSlot(slot, name, error)) { ShowFailure("保存できませんでした", error); return; }
    std::vector<std::string>().swap(g_trace);
    MessageBox("ランダム化を保存", Utils::Format("スロット %d に保存しました", slot + 1) + (name.empty() ? "" : "\n名前: " + name))();
}

void RestoreSlotEntry() {
    SlotSession session;
    if (!session.ok) { MessageBox("SD を開けません")(); return; }
    const int slot = ChooseSlot("保存したランダム化に戻す\nどのスロットに戻しますか？");
    if (slot < 0) return;
    std::string header;
    bool exists = false;
    if (!SlotHeader(slot, header, exists)) { MessageBox(exists ? "保存ファイルを読めません" : "このスロットは空きです")(); return; }
    if (!(MessageBox("保存したランダム化に戻す",
                     "SD の fa を、" + SlotTitle(slot, header) + " に保存したランダム化に戻します。\n"
                     "今の fa のランダム化は消えます（必要なら先に保存してください）。\n"
                     "よろしいですか？", DialogType::DialogYesNo))()) return;
    std::string error;
    Trace(Utils::Format("リストア スロット %d", slot + 1));
    const bool restored = DoRestoreSlot(slot, error);
    if (restored) g_changedNow = true;
    UpdateBand();
    if (!restored) { ShowFailure("戻せませんでした", error); return; }
    std::vector<std::string>().swap(g_trace);
    MessageBox("保存したランダム化に戻す", SlotTitle(slot, header) + " のランダム化に戻しました\nゲームを起動し直すと反映されます")();
}

void ManageSlotEntry() {
    SlotSession session;
    if (!session.ok) { MessageBox("SD を開けません")(); return; }
    for (;;) {
        const int slot = ChooseSlot("保存したランダム化の管理\nどのスロットですか？");
        if (slot < 0) return;
        std::string header;
        bool exists = false;
        const bool used = SlotHeader(slot, header, exists);
        if (!exists) { MessageBox("このスロットは空きです")(); continue; }
        const std::string title = used ? SlotTitle(slot, header) : Utils::Format("スロット %d（読めません）", slot + 1);
        std::vector<std::string> items = {"名前を変える", "詳しく見る", "消す"};
        if (!used) items = {"消す"};
        Keyboard kb("保存したランダム化の管理\n" + title, items);
        const int pick = kb.Open();
        if (pick < 0) continue;
        const std::string what = items[pick];
        if (what == "名前を変える") {
            std::string name, error;
            if (!AskName(title + " の新しい名前", HeaderValue(header, "name"), name)) continue;
            if (!RenameSlot(slot, name, error)) { MessageBox("名前を変えられませんでした", error)(); continue; }
            MessageBox("保存したランダム化の管理", name.empty() ? std::string("名前を消しました") : "名前を「" + name + "」にしました")();
        } else if (what == "詳しく見る") {
            const std::string name = HeaderValue(header, "name"), seed = HeaderValue(header, "seed");
            const s64 size = SdFileSize(SlotPath(slot));
            std::string text = "名前: " + (name.empty() ? std::string("（なし）") : name) +
                               "\n保存した日時: " + HeaderValue(header, "date") +
                               "\nシード: " + (seed.empty() ? std::string("?") : seed) +
                               "\n保存した版: " + HeaderValue(header, "version") +
                               "\n更新データ: " + (HeaderValue(header, "update") == "1" ? "あり" : "なし") +
                               Utils::Format("\n大きさ: %lld KB", (long long)((size + 1023) / 1024)) +
                               "\nランダム化の内容: " + (SdFileSize(SlotLogPath(slot)) >= 0 ? SlotLogPath(slot) : std::string("（なし）"));
            MessageBox(title, text)();
        } else {
            if (!(MessageBox("保存したランダム化の管理", title + " を消します。\nよろしいですか？", DialogType::DialogYesNo))()) continue;
            SdDelete(SlotPath(slot));
            SdDelete(SlotLogPath(slot));
            SdDelete(SlotIndexPath(slot));
            MessageBox("保存したランダム化の管理", title + " を消しました")();
        }
    }
}

// ---------------------------------------------------------------------------
// ランダム化の結果を検索（ネタバレ）
// ---------------------------------------------------------------------------
namespace {
// fa から検索用ファイルを作る（初めて検索する時・ほかのランダマイザーの fa・前の版で作った fa）
bool BuildIndexFromFa(const std::string &key, size_t &count, std::string &error) {
    const std::string target = CurrentFaPath();
    if (SdFileSize(target) <= 0) { error = "生成した fa がありません（先に生成してください）"; return false; }
    Handle h;
    if (R_FAILED(FSUSER_OpenFile(&h, g_sdmc, fsMakePath(PATH_ASCII, target.c_str()), FS_OPEN_READ, 0))) { error = "SD の fa を開けません"; return false; }
    struct C { Handle h; ~C() { FSFILE_Close(h); } } closer{h};
    SdRwFile src(h);
    rnd::Arc0 arc;
    if (!arc.Open(src, error, KeepNames())) { error = "SD の fa: " + error; return false; }
    rnd::FileStore store(arc, nullptr);   // SD の fa は更新データの中身入り
    return WriteIndexFile([&](rnd::Sink &out, std::string &e) { return rnd::BuildIndex(store, key, out, count, e, GameKindNow()); }, error);
}

// 検索用ファイルを開いて 1 体ずつ読む
struct IndexFile {
    Handle h = 0;
    std::unique_ptr<SdRwFile> file;
    std::unique_ptr<rnd::IndexReader> reader;
    bool Open() {
        if (R_FAILED(FSUSER_OpenFile(&h, g_sdmc, fsMakePath(PATH_ASCII, IndexPath().c_str()), FS_OPEN_READ, 0))) { h = 0; return false; }
        file.reset(new SdRwFile(h));
        reader.reset(new rnd::IndexReader(*file));
        std::string key;
        return reader->Open(key);
    }
    ~IndexFile() {
        reader.reset();
        file.reset();
        if (h) FSFILE_Close(h);
    }
};

} // namespace

void SearchEntry() {
    static bool agreed = false;   // 起動中に 1 回だけ聞く
    if (!agreed) {
        if (!(MessageBox("ネタバレ注意",
                         "ランダム化の結果（どの妖怪がどの種族・ランク・技・スキルになったか）を探して見られます。\n"
                         "見ると、何が出てくるか分からない楽しさなど、ゲームの面白さを損ねる可能性があります。\n"
                         "それでも見ますか？", DialogType::DialogYesNo))()) return;
        agreed = true;
    }
    SlotSession session;   // SD を開き、メモリの確かめ方を決める（検索の間ずっと）
    if (!session.ok) { MessageBox("検索できません", "SD を開けません")(); return; }
    // 検索用ファイルが無い・今の結果と合わない時は、fa から作る（初回だけ）
    const std::string key = IndexKey();
    if (IndexFileKey() != key) {
        if (SdFileSize(CurrentFaPath()) <= 0) { MessageBox("検索できません", "生成した fa がありません（先に生成してください）")(); return; }
        const bool had = SdFileSize(IndexPath()) >= 0;
        if (!(MessageBox("検索の準備",
                         std::string(had ? "検索用ファイルが今のランダム化と合わないので、作り直します。\n"
                                         : "検索用ファイルがまだ無いので、今の fa から作ります（初回だけ）。\n") +
                             "少し時間がかかります。次からはすぐに検索できます。\n"
                             "作ったファイル: " + IndexPath(),
                         DialogType::DialogOkCancel))()) return;
        std::string error;
        size_t count = 0;
        if (!BuildIndexFromFa(key, count, error)) { MessageBox("検索できません", error)(); return; }
    }
    IndexFile idx;
    if (!idx.Open()) { MessageBox("検索できません", "検索用ファイルを開けません")(); return; }
    rnd::IndexReader &ir = *idx.reader;
    size_t total = 0;
    ir.ForEach([&](const rnd::YokaiInfo &, uint64_t) { total++; return true; });

    RunSearchScreen(ir, total);
}

void ApplyPendingFa() {
    fsInit();
    if (OpenSd()) {
        const std::string path = Join(BaseDir(), FaName()), tmp = path + ".tmp", mark = path + kReadySuffix;
        // 「消す」を頼まれていたら、ゲームが fa を開く前に消す
        for (const char *dir : {BaseDir(), UpdateDir()}) {
            const std::string p = Join(dir, FaName());
            if (SdFileSize(p + kRemoveSuffix) < 0) continue;
            SdDelete(p);
            if (SdFileSize(p) < 0) SdDelete(p + kRemoveSuffix);
        }
        if (SdFileSize(mark) >= 0 && SdFileSize(tmp) > 0) {
            SdDelete(path);
            if (R_SUCCEEDED(RenameSd(tmp, path))) SdDelete(mark);
        }
        // 一時的: 属性ダメージの修正を頼まれていたら、ゲームが fa を開く前にやる
        if (SdFileSize(path + kFixSuffix) >= 0) {
            int fixed = 0;
            std::string error;
            if (RepairAttrFa(path, fixed, error) != -1) SdDelete(path + kFixSuffix);
        }
        g_bootApplied = SdFileSize(path) > 0;   // ゲームはこの後、この fa を読む
        UpdateBand();
        CloseSd();
    }
    fsExit();
}

BandState CurrentBandState() { return BandState(g_band); }

bool RemoveGenerated() {
    if (!(MessageBox("生成した fa を消す", "SD の " + std::string(FaName()) + "（本体・更新データ用）を消して、元のゲームに戻します。\nよろしいですか？",
                     DialogType::DialogYesNo))()) return false;
    fsInit();
    int removed = 0, later = 0, failed = 0;
    if (OpenSd()) {
        for (const char *dir : {BaseDir(), UpdateDir()}) {
            const std::string p = Join(dir, FaName());
            SdDelete(p + ".tmp");
            SdDelete(p + kReadySuffix);
            SdDelete(p + kFixSuffix);
            if (SdFileSize(p) < 0) { SdDelete(p + kRemoveSuffix); continue; }
            removed++;
            SdDelete(p);
            if (SdFileSize(p) < 0) { SdDelete(p + kRemoveSuffix); continue; }
            // ゲームが起動時に開いた fa は、ゲーム中は消せない。印を置いて、次の起動時（ゲームが開く前）に消す
            Handle h;
            if (R_SUCCEEDED(FSUSER_OpenFile(&h, g_sdmc, fsMakePath(PATH_ASCII, (p + kRemoveSuffix).c_str()), FS_OPEN_WRITE | FS_OPEN_CREATE, 0))) {
                FSFILE_Close(h);
                later++;
            } else {
                failed++;
            }
        }
        g_changedNow = true;
        UpdateBand();
        CloseSd();
    }
    fsExit();
    if (removed == 0) {
        MessageBox("生成した fa はありませんでした")();
        return false;
    }
    if (failed) {
        MessageBox("生成した fa を消せませんでした（SD に書けません）")();
        return false;
    }
    if (later) Reboot::AskAndReboot("ゲームが今の fa を使っているので、次の起動時に消します。\n元のゲームに戻すには起動し直します。");
    else Reboot::AskAndReboot("消しました。元のゲームに戻すには起動し直します。");
    return true;
}

// テスト: 名前の表を書き出す（日本語化のためのファイルを取る。押した時だけ SD に書く）。どのゲームでも動く
// RomFS（本体・更新データ）のルートにある fa を全部開き、text_dump/<base|update>/<fa の名前>/ に写す:
//   - 文字の表（data/res/text/ とその下）
//   - 名前の番号を持つ表（data/res/ の character・battle・skill・item・hackslash・quest・event・sys・legend・capsule・shop）
// RomFS のルートの一覧は romfs.txt、全部のフォルダは folders.txt、写したファイルは list.txt
namespace {
struct DumpState {
    std::string root;
    Progress *prog;
    SdSink *list, *folders;
    unsigned files = 0, skipped = 0, already = 0;
    u64 bytes = 0;
    std::string madeDir;   // 最後に作ったフォルダ（同じフォルダのファイルが続くので、作るのはフォルダが変わった時だけ）
};
constexpr u64 kDumpTotal = 512ull << 20;   // 全マップ・イベントも写すので大きめに
constexpr u32 kDumpFile = 8u << 20;

// SD に書く（read(位置, 先, 大きさ)）。失敗したら消す
bool DumpWrite(DumpState &st, const std::string &dir, const std::string &name, u32 size, const std::function<bool(u32, void *, u32)> &read) {
    if (size > kDumpFile || st.bytes + size > kDumpTotal) { st.skipped++; return false; }
    const std::string path = dir + "/" + name;
    // 前回書き出して、同じ大きさであるものは書き直さない（途中で止まったファイルは大きさが足りないので書き直す）
    const s64 have = SdFileSize(path);
    if (have == s64(size)) { st.already++; st.bytes += size; return true; }
    if (have >= 0) SdDelete(path);
    else if (st.madeDir != dir) {
        // 親（text_dump/<base|update>/<fa の名前>）はできているので、その下だけ作る
        const size_t keep = dir.compare(0, st.root.size(), st.root) == 0 ? st.root.size() : 0;
        for (size_t p = keep + 1; p <= dir.size(); p++)
            if (p == dir.size() || dir[p] == '/') FSUSER_CreateDirectory(g_sdmc, fsMakePath(PATH_ASCII, dir.substr(0, p).c_str()), 0);
        st.madeDir = dir;
    }
    Handle h;
    if (R_FAILED(FSUSER_OpenFile(&h, g_sdmc, fsMakePath(PATH_ASCII, path.c_str()), FS_OPEN_WRITE | FS_OPEN_CREATE, 0))) { st.skipped++; return false; }
    TmpBuf tb(32 * 1024);
    u8 *const buf = tb.p;
    bool ok = tb.n != 0;
    for (u32 pos = 0; ok && pos < size;) {
        const u32 k = size - pos < tb.n ? size - pos : tb.n;
        u32 w = 0;
        ok = read(pos, buf, k) && R_SUCCEEDED(FSFILE_Write(h, &w, pos, buf, k, 0)) && w == k;
        pos += k;
    }
    FSFILE_Close(h);
    if (!ok) { SdDelete(path); st.skipped++; return false; }
    st.files++;
    st.bytes += size;
    return true;
}

// 日本語化に要るフォルダか（文字の表と、名前の番号を持つ表）
bool DumpWanted(const std::string &d) {
    // スキヤキの 6 章以降の詰み対策を調べるため、イベント（data/event/ev00〜/ の下。ev_item・ev_mot は除く）も
    const std::string ev = "data/event/ev";
    if (d.compare(0, ev.size(), ev) == 0) return d.size() > ev.size() && d[ev.size()] != '_';
    const std::string res = "data/res/";
    if (d.compare(0, res.size(), res) != 0) return false;
    const std::string rest = d.substr(res.size());
    if (rest.compare(0, 5, "text/") == 0) return true;   // 下のフォルダ（text/menu/ など）も
    // 表のフォルダ（下のフォルダは含めない）。quest・event・sys は初代の指名手配妖怪の表を探すため、
    // legend・capsule・shop はランダム化で書き換える表の形を確かめるため
    static const char *const kTables[] = {"character/", "battle/", "skill/", "item/", "hackslash/", "quest/", "event/", "sys/",
                                          "legend/", "capsule/", "shop/"};
    for (const char *t : kTables) if (rest == t) return true;
    // マップは全部（NPC の会話・出現の条件に、クエストで連れてくる妖怪が入っている。中の pck に出現表）。
    // スキヤキの 6 章以降の詰み対策で、どのマップで何を求めるかを調べるため
    if (rest.compare(0, 4, "map/") == 0) return true;
    return false;
}

// SD の一時ファイル（fa の表を展開して置く）。後ろに足して読み直す。消すのはこのオブジェクトが消える時
class SdTempFile : public rnd::TempFile {
public:
    explicit SdTempFile(const std::string &path) : _path(path), _buf(16 * 1024) {
        SdDelete(path);
        if (R_FAILED(FSUSER_OpenFile(&_h, g_sdmc, fsMakePath(PATH_ASCII, path.c_str()), FS_OPEN_READ | FS_OPEN_WRITE | FS_OPEN_CREATE, 0))) _h = 0;
    }
    ~SdTempFile() override {
        if (_h) FSFILE_Close(_h);
        SdDelete(_path);
    }
    bool Ok() const { return _h != 0; }
    bool Append(const void *data, size_t n) override {
        const u8 *p = static_cast<const u8 *>(data);
        while (n > 0) {
            const size_t k = _buf.size() - _used < n ? _buf.size() - _used : n;
            std::memcpy(_buf.data() + _used, p, k);
            _used += k;
            p += k;
            n -= k;
            if (_used == _buf.size() && !Flush()) return false;
        }
        return true;
    }
    bool Read(uint64_t off, void *buf, size_t n) override {
        if (off + n > Size() || !Flush()) return false;
        u8 *p = static_cast<u8 *>(buf);
        while (n > 0) {
            u32 got = 0;
            if (R_FAILED(FSFILE_Read(_h, &got, off, p, u32(n))) || got == 0) return false;
            off += got;
            p += got;
            n -= got;
        }
        return true;
    }
    uint64_t Size() override { return _written + _used; }

private:
    bool Flush() {
        if (_used == 0) return true;
        u32 w = 0;
        if (!_h || R_FAILED(FSFILE_Write(_h, &w, _written, _buf.data(), u32(_used), 0)) || w != _used) return false;
        _written += _used;
        _used = 0;
        return true;
    }
    std::string _path;
    Handle _h = 0;
    std::vector<u8> _buf;
    size_t _used = 0;
    u64 _written = 0;
};

// fa の表は SD の一時ファイルに少しずつ書き出し、そこから小さく読み直す（表をメモリに置かない。
// 妖怪ウォッチ3 の yw_a.fa は 56080 ファイル・表を展開すると 1MB を超える）
bool DumpOneFa(DumpState &st, bool update, const std::string &faName, std::string &error) {
    const char *tag = update ? "update" : "base";
    const std::string label = std::string(tag) + "/" + faName;
    Handle h = 0;
    if (R_FAILED(update ? OpenUpdateRomfs(h) : OpenOwnRomfs(h))) { error = label + " を開けません"; return false; }
    struct C { Handle h; ~C() { FSFILE_Close(h); } } c{h};
    u64 off = 0, size = 0;
    bool found = false;
    ForEachRootFile(h, [&](const std::string &n, u64 o, u64 sz) {
        if (n != faName) return true;
        off = o; size = sz; found = true;
        return false;
    });
    if (!found) { error = label + " を開けません"; return false; }
    RomfsSource src(h, off, size);
    SdTempFile td(st.root + "/_tmp_dirs.bin"), tf(st.root + "/_tmp_files.bin"), tn(st.root + "/_tmp_names.bin");
    if (!td.Ok() || !tf.Ok() || !tn.Ok()) { error = label + ": SD に一時ファイルを作れません"; return false; }
    st.prog->Step(label + " の表を SD に書き出しています");
    rnd::Arc0Walk w;
    if (!w.Open(src, td, tf, tn, error)) { error = label + ": " + error; return false; }

    // フォルダの一覧（folders.txt）
    const std::string head = "# " + label + Utils::Format("（%u ファイル・%d フォルダ）\n", unsigned(w.FileCount()), w.DirCount());
    st.folders->Write(head.data(), head.size());
    if (!w.ForEach([&](const std::string &d) {
            st.folders->Write(d.data(), d.size());
            st.folders->Write("\n", 1);
            return false;
        }, nullptr, error)) { error = label + ": " + error; return false; }

    // 日本語化に要るフォルダだけを写す
    st.prog->Step(label + " を写しています");
    size_t done = 0;
    const bool ok = w.ForEach(DumpWanted, [&](const std::string &d, const std::string &n, uint32_t i, uint32_t fsize) {
            st.prog->Files(done++, 0, label + "/" + d + n);
            const std::string outDir = st.root + "/" + label + "/" + d.substr(0, d.size() - 1);
            const bool wr = DumpWrite(st, outDir, n, fsize, [&](u32 pos, void *buf, u32 k) { return w.ReadRange(i, pos, buf, k); });
            const std::string l = Utils::Format("%s/%s%s\t%lu\t%s\n", label.c_str(), d.c_str(), n.c_str(), (unsigned long)fsize, wr ? "copied" : "-");
            st.list->Write(l.data(), l.size());
            return true;
        }, error);
    if (!ok) { error = label + ": " + error; return false; }
    return true;
}
} // namespace

void DumpTextEntry(MenuEntry *) {
    const std::string root = PluginDir() + "/text_dump";
    if (!(MessageBox("名前の表を書き出す",
                     "日本語化のため、ゲームの fa から文字の表と\n名前の番号を持つ表を\n" + root + "/\nに写します。よろしいですか？",
                     DialogType::DialogYesNo))()) return;
    std::string text, error;
    {
        SlotSession session;
        if (!session.ok) { MessageBox("SD を開けません")(); return; }
        SdMakeDirs(root);
        Progress prog;
        prog.SetTitle("3ds-Randomizer  表を書き出しています");
        prog.SetBottomTitle("書き出し中");
        // 書き出す一覧のファイル（少しずつ書く）
        struct Out {
            Handle h = 0;
            u8 buf[4096];
            std::unique_ptr<SdSink> s;
            Out(const std::string &path) {
                SdDelete(path);
                if (R_FAILED(FSUSER_OpenFile(&h, g_sdmc, fsMakePath(PATH_ASCII, path.c_str()), FS_OPEN_WRITE | FS_OPEN_CREATE, 0))) h = 0;
                s.reset(new SdSink(h, buf, sizeof buf));
            }
            void Put(const std::string &t) { if (h) s->Write(t.data(), t.size()); }
            ~Out() { if (h) { s->Flush(); FSFILE_Close(h); } }
        };
        std::unique_ptr<Out> romfs(new Out(root + "/romfs.txt")), list(new Out(root + "/list.txt")), folders(new Out(root + "/folders.txt"));
        const Game::Info &g = Game::Current();
        const std::string head = "# 3ds-Randomizer " + std::string(PLUGIN_VERSION) + Utils::Format(" / %s / %016llX\n", g.name, (unsigned long long)g.title);
        romfs->Put(head); list->Put(head); folders->Put(head);
        // RomFS のルートの一覧と、fa の名前
        std::vector<std::pair<bool, std::string>> fas;
        for (bool update : {false, true}) {
            Handle h = 0;
            if (R_FAILED(update ? OpenUpdateRomfs(h) : OpenOwnRomfs(h))) { romfs->Put(update ? "# update: なし\n" : "# base: 開けません\n"); continue; }
            romfs->Put(update ? "# update\n" : "# base\n");
            ForEachRootFile(h, [&](const std::string &n, u64, u64 sz) {
                romfs->Put(Utils::Format("%s\t%llu\n", n.c_str(), (unsigned long long)sz));
                if (n.size() > 3 && n.compare(n.size() - 3, 3, ".fa") == 0) fas.push_back({update, n});
                return true;
            });
            FSFILE_Close(h);
        }
        romfs.reset();
        if (fas.empty()) { MessageBox("書き出せません", "RomFS に fa が見つかりません\n" + root + "/romfs.txt を送ってください")(); return; }
        DumpState st;
        st.root = root;
        st.prog = &prog;
        st.list = list->s.get();
        st.folders = folders->s.get();
        std::string failed;
        for (size_t k = 0; k < fas.size(); k++) {
            prog.SetPhase(Utils::Format("%u/%u ", unsigned(k + 1), unsigned(fas.size())) + (fas[k].first ? "update/" : "base/") + fas[k].second,
                          int(1000 * k / fas.size()), int(1000 * (k + 1) / fas.size()));
            std::string e;
            if (!DumpOneFa(st, fas[k].first, fas[k].second, e)) failed += "\n" + e + Utils::Format("（空きメモリ %u KB）", unsigned(ui::FreeHeapBytes() >> 10));
        }
        prog.Finish();
        text = Utils::Format("fa %u 個から %u ファイルを写しました（前回の分 %u ファイルはそのまま・全部で %llu KB）", unsigned(fas.size()), st.files,
                             st.already, (unsigned long long)(st.bytes >> 10)) +
               (st.skipped ? Utils::Format("\n写さなかったもの: %u（大きすぎる・書けない）", st.skipped) : std::string()) +
               (failed.empty() ? std::string() : "\n読めなかった fa:" + failed) +
               "\n場所: " + root + "\nフォルダごと zip にして送ってください";
    }
    MessageBox("名前の表を書き出す", text)();
}

// テスト: fa の表を調べる（保存・検索で「fa にありません」が出る時の原因を見る。SD には何も書かない）
void FaTablesEntry(MenuEntry *) {
    std::string text;
    {
        SlotSession session;
        if (!session.ok) { MessageBox("SD を開けません")(); return; }
        auto describe = [&](const char *what, rnd::Arc0 &a) {
            static const char *const kMode[] = {"少しずつ展開", "全部展開（並びが想定外）", "全部展開（CRC 不一致）", "全部展開（メモリ不足）"};
            text += Utils::Format("[%s] ファイル %u / フォルダ %u\n名前表: 方式 %d・%u KB・%s・CRC %s\n", what, unsigned(a.FileCount()),
                                  unsigned(a.DirCount()), a.NameTableMethod(), unsigned(a.NameTableSize() >> 10),
                                  kMode[a.NameMode() & 3], a.CrcLookup() ? "一致" : "不一致");
            int common = 0;
            for (const std::string &d : a.Folders()) if (d.find("map/common") != std::string::npos) common++;
            if (IsYw1() || IsYw3()) {
                // 初代・スキヤキ: 表は名前の頭で一番新しい版を使う
                rnd::FileStore fs(a, nullptr);
                for (const char *t : {"chara_param", "chara_base"}) {
                    const std::string n = rnd::Yw1Randomizer::Latest(fs, "data/res/character/", t);
                    text += std::string(t) + ": " + (n.empty() ? "×" : n) + "\n";
                }
                text += Utils::Format("map のフォルダ %d\n", int(fs.SubFolders("data/res/map/").size()));
                return;
            }
            text += Utils::Format("chara_param %s / chara_base %s / common.pck %s / map/common フォルダ %d\n",
                                  a.Find("data/res/character/chara_param_0.03a.cfg.bin") >= 0 ? "○" : "×",
                                  a.Find("data/res/character/chara_base_0.04c.cfg.bin") >= 0 ? "○" : "×",
                                  a.Find("data/res/map/common/common.pck") >= 0 ? "○" : "×", common);
        };
        std::string error;
        const u32 free0 = u32(ui::FreeHeapBytes() >> 10);
        {
            OriginalFa orig;
            if (orig.Open(error)) {
                describe("元の fa（本体）", orig.base);
                if (orig.hasUpdate) describe("元の fa（更新データ）", orig.update);
            } else text += "元の fa: " + error + "\n";
            text += Utils::Format("空きメモリ %u KB → 開いた後 %u KB\n", free0, unsigned(ui::FreeHeapBytes() >> 10));
        }
        const std::string sd = CurrentFaPath();
        Handle h;
        if (SdFileSize(sd) > 0 && R_SUCCEEDED(FSUSER_OpenFile(&h, g_sdmc, fsMakePath(PATH_ASCII, sd.c_str()), FS_OPEN_READ, 0))) {
            {
                SdRwFile f(h);
                rnd::Arc0 a;
                if (a.Open(f, error, KeepNames())) describe("SD の fa", a);
                else text += "SD の fa: " + error + "\n";
            }
            FSFILE_Close(h);
        } else text += "SD の fa: ありません\n";
    }
    MessageBox("fa の表を調べる", text)();
}

void GenerateEntry(MenuEntry *) { Generate(); }
void MemoryEntry(MenuEntry *) {
    MessageBox("空きメモリ", Utils::Format("プラグインの空きメモリ: %u KB\n（生成中はここから fa の表などを読み込みます）",
                                         unsigned(ui::FreeHeapBytes() >> 10)))();
}
void RemoveEntry(MenuEntry *) { RemoveGenerated(); }
} // namespace App
} // namespace SW
