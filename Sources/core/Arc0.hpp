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
// 何千件にもなるので、1 件 8 バイトで持つ（小さな配列を件数分作ると、管理の分でメモリが足りなくなる）
struct Arc0Patch {
    uint32_t offset;
    uint32_t value;
};
using Arc0Patches = std::vector<Arc0Patch>;

// 書き出し時の、1 ファイル分の中身
struct Arc0Content {
    enum Kind { Original, Memory, External } kind = Original;
    const Bytes *memory = nullptr;     // Memory
    Source *source = nullptr;          // External（例: 更新データ側の fa）
    uint64_t offset = 0;               // External: source の中の位置（絶対）
    uint32_t size = 0;                 // External
    const Arc0Patches *patches = nullptr;   // Original / External: 読みながら当てる書き換え
    bool unique = false;               // ほかのファイルと中身を共有させない（後でその場で書き換えるもの）
};

class Arc0 {
public:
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

    size_t FileCount() const { return _fileTable.size() / 16; }
    // パス。名前を残していないファイルは "フォルダ/#crc" の形（エラー表示用）
    std::string PathOf(int index) const;
    uint64_t DataOffset() const { return _dataOffset; }
    Arc0File FileAt(int index) const {
        const uint8_t *p = _fileTable.data() + size_t(index) * 16;
        return {RdU32(p), RdU32(p + 4), RdU32(p + 8), RdU32(p + 12)};
    }
    Source *Src() const { return _src; }
    // 名前の CRC で探せる fa か（読み込み時に全ファイルで確かめた結果）
    bool CrcLookup() const { return _crcOk; }

    // 書き出し。content(i) で各ファイルの中身を決める。progress(done, total) は進み具合（バイト）
    bool Write(Sink &out, const std::function<Arc0Content(int)> &content,
               const std::function<void(uint64_t, uint64_t)> &progress, std::string &error) const;

private:
    int FindDir(const std::string &dir) const;
    int FindInDir(int dir, uint32_t crc, const char *name) const;
    const char *NameIn(int dir, uint32_t nameOffsetInFolder) const;   // 残していなければ nullptr

    Source *_src = nullptr;
    uint8_t _header[0x48] = {};
    uint32_t _dirOff = 0, _hashOff = 0, _fileOff = 0, _nameOff = 0;
    uint64_t _dataOffset = 0;
    // フォルダ表・ハッシュ表・名前表の圧縮されたままのデータは持たない（書き出す時に元の fa から読み直す）
    std::vector<Arc0Dir> _dirs;
    Bytes _fileTable;                   // 展開したファイル表そのまま（16 バイト x ファイル数）
    std::string _dirNameBlob;           // フォルダ名を \0 区切りで
    std::vector<uint32_t> _dirNameAt;   // フォルダごとの _dirNameBlob の位置
    std::vector<uint16_t> _dirSorted;   // 名前順のフォルダ番号（二分探索用）
    std::vector<uint16_t> _fileDir;     // ファイルごとのフォルダ番号
    bool _crcOk = false;
    Bytes _names;                       // 名前を全部残す時だけ（CRC が合わない fa）
    std::vector<std::pair<int, Bytes>> _keptNames;   // 名前を残したフォルダ: (フォルダ番号, そのフォルダの名前の部分)
};
} // namespace rnd
