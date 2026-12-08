// Level-5 の ARC0 アーカイブ（.fa）
// 表（フォルダ・ハッシュ・ファイル・名前）だけをメモリに持ち、中身は必要な時に Source から読む。
// 書き出しは元の並びのまま、変えたファイルの中身と大きさだけを差し替える（元の exe の Save と同じく表は crc 順のまま）。
#pragma once
#include <functional>
#include <string>
#include <unordered_map>
#include "Bytes.hpp"
#include "Stream.hpp"

namespace rnd {
struct Arc0File {
    uint32_t crc32;
    uint32_t nameOffsetInFolder;
    uint32_t offset;   // データ領域の先頭から
    uint32_t size;
};

struct Arc0Dir {
    uint32_t crc32;
    uint16_t firstDirIndex;
    int16_t dirCount;
    uint16_t firstFileIndex;
    int16_t fileCount;
    int32_t fileNameStart;
    int32_t dirNameStart;
};

// 一部分の書き換え（ファイルの先頭からの位置と、新しい 4 バイトの値）。
// 書き出し時の、1 ファイル分の中身
struct Arc0Content {
    enum Kind { Original, Memory, External } kind = Original;
    const Bytes *memory = nullptr;     // Memory
    Source *source = nullptr;          // External（例: 更新データ側の fa）
    uint64_t offset = 0;               // External: source の中の位置（絶対）
    uint32_t size = 0;                 // External
    bool unique = false;               // ほかのファイルと中身を共有させない（後でその場で書き換えるもの）
    bool reserve = false;              // 後で大きくなっても入るよう、場所に余裕を取る（unique も兼ねる）
};

// 大きな表を 64KB ずつに分けて持つ（ひとかたまりの大きな確保をしない。メモリが細切れでも読める）
class ChunkBytes {
public:
    static constexpr size_t kChunk = 64 * 1024;   // 16 の倍数（ファイル表の 1 項目が 2 つにまたがらない）
    size_t size() const { return _size; }
    const uint8_t *At(size_t off) const { return _c[off / kChunk].data() + off % kChunk; }
    uint8_t *AtMut(size_t off) { return _c[off / kChunk].data() + off % kChunk; }
    uint8_t Get(size_t off) const { return *At(off); }
    bool Push(uint8_t b);                         // 足りなければ false
    bool Append(const uint8_t *p, size_t n);
    void Truncate(size_t n);
    void Clear() { std::vector<Bytes>().swap(_c); _size = 0; }

private:
    std::vector<Bytes> _c;
    size_t _size = 0;
};

// LZ10（Level-5 の方式 1）を、src の off から size バイトを少しずつ読んで展開する（展開したものだけをメモリに持つ）。
// 中身は Level5Decompress と同じ
bool Lz10FromSource(Source &src, uint64_t off, uint64_t size, uint32_t outSize, Bytes &out);

// 名前表を展開しながら sink に渡すもの
using NameStream = std::function<bool(const std::function<void(const uint8_t *, size_t)> &)>;

class Arc0 {
public:
    static constexpr size_t RingNeed = 96 * 1024;   // 名前表を少しずつ展開する時に要るメモリの目安
    // テスト用: 名前表を必ず全部展開する（前のやり方と結果を比べる）
    static bool &ForceFullNames() { static bool f = false; return f; }
    // 表を読む。失敗したら false（error に理由）。
    // メモリ節約のため、名前表はフォルダ名と keepNamesIn のフォルダのファイル名だけを残して捨てる。
    // ファイルは名前の CRC32（ファイル表にある）で探す。CRC が名前と合わない fa なら、名前を全部残す
    bool Open(Source &src, std::string &error, const std::vector<std::string> &keepNamesIn = {"data/res/shop/"});

    // "/data/res/character/chara_param_0.03a.cfg.bin" の形で探す。無ければ -1
    int Find(const std::string &path) const;
    // other の index 番目と同じパスのファイルを、この fa から探す（名前を持っていなくてもよい）。無ければ -1
    int FindSame(const Arc0 &other, int index) const;
    // ファイルの中身を読む
    bool ReadFile(int index, Bytes &out) const;
    // ファイルの一部だけを読む
    bool ReadRange(int index, uint64_t offset, void *buf, size_t size) const;
    // フォルダ（"data/res/shop/" など）の直下のファイル名一覧。名前を残したフォルダだけ
    std::vector<std::string> ListFolder(const std::string &dir) const;
    // フォルダ一覧（"data/res/map/t101d01/" など）
    std::vector<std::string> Folders() const;
    // フォルダを 1 つずつ（一覧を作らない。並びは表の順）
    void ForEachFolder(const std::function<void(const char *)> &fn) const {
        for (uint32_t at : _dirNameAt) fn(_dirNameBlob.c_str() + at);
    }

    size_t FileCount() const { return _fileTable.size() / 16; }
    // パス。名前を残していないファイルは "フォルダ/#crc" の形（エラー表示用）
    std::string PathOf(int index) const;
    uint64_t DataOffset() const { return _dataOffset; }
    Arc0File FileAt(int index) const {
        const uint8_t *p = _fileTable.At(size_t(index) * 16);
        return {RdU32(p), RdU32(p + 4), RdU32(p + 8), RdU32(p + 12)};
    }
    Source *Src() const { return _src; }
    // 名前の CRC で探せる fa か（読み込み時に全ファイルで確かめた結果）
    bool CrcLookup() const { return _crcOk; }
    // 名前表の読み方（調べる用）: 0 少しずつ展開した / 1 並びが想定と違うので全部展開した / 2 CRC が合わないので全部展開した / 3 メモリが無く全部展開した
    int NameMode() const { return _nameMode; }
    size_t DirCount() const { return _dirs.size(); }
    uint32_t NameTableSize() const { return _nameTableSize; }
    int NameTableMethod() const { return _nameMethod; }

    // 更新データの fa にだけあるフォルダ・ファイルを足して、この表を「本体 ∪ 更新データ」にする（妖怪ウォッチ3 用）。
    // 書き出す fa に更新データにしか無いファイルも入れるため（Luma は本体・更新データとも同じ 1 つの fa を読ませる）。
    // update は全フォルダの名前を残して開いたもの。joined は本体の Source の後ろ（updateAt から）に更新データの fa をつないだもの。
    // 以後この Arc0 のファイル番号は統合した表の番号になる。added に足したファイル数
    bool AddUpdate(const Arc0 &update, Source &joined, uint64_t updateAt, int &added, std::string &error);
    bool IsUnion() const { return _union; }

    // 書き出し。content(i) で各ファイルの中身を決める。progress(done, total) は進み具合（バイト）
    bool Write(Sink &out, const std::function<Arc0Content(int)> &content,
               const std::function<void(uint64_t, uint64_t)> &progress, std::string &error) const;

private:
    int FindDir(const std::string &dir) const;
    int FindInDir(int dir, uint32_t crc, const char *name) const;
    const char *NameIn(int dir, uint32_t nameOffsetInFolder) const;   // 残していなければ nullptr
    bool ScanNames(const NameStream &raw, uint64_t tableSize, const std::vector<std::string> &keepNamesIn, bool &ordered, std::string &error);
    void SortDirs();

    Source *_src = nullptr;
    uint8_t _header[0x48] = {};
    uint32_t _dirOff = 0, _hashOff = 0, _fileOff = 0, _nameOff = 0;
    uint64_t _dataOffset = 0;
    // フォルダ表・ハッシュ表・名前表の圧縮されたままのデータは持たない（書き出す時に元の fa から読み直す）
    std::vector<Arc0Dir> _dirs;
    ChunkBytes _fileTable;              // 展開したファイル表そのまま（16 バイト x ファイル数。64KB ずつ）
    std::string _dirNameBlob;           // フォルダ名を \0 区切りで
    std::vector<uint32_t> _dirNameAt;   // フォルダごとの _dirNameBlob の位置
    std::vector<uint16_t> _dirSorted;   // 名前順のフォルダ番号（二分探索用）
    std::vector<uint16_t> _fileDir;     // ファイルごとのフォルダ番号
    bool _crcOk = false;
    int _nameMode = 0, _nameMethod = 0;
    uint32_t _nameTableSize = 0;
    Bytes _names;                       // 名前を全部残す時だけ（CRC が合わない fa）
    std::vector<std::pair<int, Bytes>> _keptNames;   // 名前を残したフォルダ: (フォルダ番号, そのフォルダの名前の部分)
    // AddUpdate の後
    int _addedDirs = 0, _addedFiles = 0;
    bool _union = false;
    uint64_t _dataEnd = 0;              // 本体のデータ領域の大きさ（これより後ろの位置は更新データの fa の中）
    uint32_t _baseNameSize = 0;         // 本体の名前表（展開後）の大きさ。足した名前はこの後ろに続く
    Bytes _extraNames;                  // 足したフォルダ・ファイルの名前（差し込むかたまりを順に）
    struct NameIns {
        uint32_t basePos;   // 本体の名前表のこの位置の前に差し込んだ
        uint32_t newPos;    // 統合した名前表での位置
        uint32_t extraOff;  // _extraNames の中の位置
        uint32_t len;
    };
    std::vector<NameIns> _nameIns;      // basePos の順
};

// Arc0::Write で書き出した fa（ファイル表が無圧縮）を、表をメモリに持たずに読み書きする。
// 書き出した fa を Arc0 で開き直すと名前表の展開などでメモリが要るので、ファイル番号で直接さわる
class OutFa {
public:
    // 元の fa と同じ並び（ファイル数・名前の CRC）で、データが途中で切れていないかも確かめる
    bool Open(Source &src, Sink &sink, const Arc0 &orig, std::string &error);
    bool Entry(int index, uint32_t &offset, uint32_t &size);
    // ファイルの一部を書き換える（大きさは変えない）
    bool WriteFile(int index, uint64_t offset, const void *data, size_t size);
    // ファイルの中身を丸ごと入れ替える（room バイトまで。大きさも書き換える）
    bool Replace(int index, const void *data, size_t size, uint64_t room);
    // それぞれのファイルが使える広さ（次のファイルの位置まで）
    bool Rooms(const std::vector<int> &indices, std::vector<uint64_t> &rooms);
    bool ReadFile(int index, uint64_t offset, void *buf, size_t size);
    // indices のどれかが、ほかのファイルと同じ位置を使っていたら true（その場で書き換えると、ほかも変わってしまう）
    bool AnyShared(const std::vector<int> &indices, bool &shared);

private:
    Source *_src = nullptr;
    Sink *_sink = nullptr;
    uint32_t _fileOff = 0, _dataOff = 0;
    size_t _n = 0;
    uint64_t _dataSize = 0;
};
} // namespace rnd
