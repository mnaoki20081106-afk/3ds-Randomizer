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

// 一部分の書き換え（ファイルの先頭からの位置と、新しいバイト列）
using Arc0Patches = std::vector<std::pair<size_t, Bytes>>;

// 書き出し時の、1 ファイル分の中身
struct Arc0Content {
    enum Kind { Original, Memory, External } kind = Original;
    const Bytes *memory = nullptr;     // Memory
    Source *source = nullptr;          // External（例: 更新データ側の fa）
    uint64_t offset = 0;               // External: source の中の位置（絶対）
    uint32_t size = 0;                 // External
    const Arc0Patches *patches = nullptr;   // Original / External: 読みながら当てる書き換え（大きいマップの pck 用）
};

class Arc0 {
public:
    // 表を読む。失敗したら false（error に理由）
    bool Open(Source &src, std::string &error);

    // "/data/res/character/chara_param_0.03a.cfg.bin" の形で探す。無ければ -1
    int Find(const std::string &path) const;
    // ファイルの中身を読む
    bool ReadFile(int index, Bytes &out) const;
    // ファイルの一部だけを読む
    bool ReadRange(int index, uint64_t offset, void *buf, size_t size) const;
    // フォルダ（"data/res/map/" など、先頭の / は無し・末尾の / 有り）の直下のファイル名一覧
    std::vector<std::string> ListFolder(const std::string &dir) const;
    // フォルダ一覧（"data/res/map/t101d01/" など）
    std::vector<std::string> Folders() const;

    size_t FileCount() const { return _files.size(); }
    // 完全なパス（"data/res/.../x.cfg.bin"）。メモリ節約のため、その都度組み立てる
    std::string PathOf(int index) const;
    uint64_t DataOffset() const { return _dataOffset; }
    const Arc0File &FileAt(int index) const { return _files[index]; }
    Source *Src() const { return _src; }

    // 書き出し。content(i) で各ファイルの中身を決める。progress(done, total) は進み具合（バイト）
    bool Write(Sink &out, const std::function<Arc0Content(int)> &content,
               const std::function<void(uint64_t, uint64_t)> &progress, std::string &error) const;

private:
    Source *_src = nullptr;
    uint8_t _header[0x48] = {};
    uint32_t _dirOff = 0, _hashOff = 0, _fileOff = 0, _nameOff = 0;
    uint64_t _dataOffset = 0;
    Bytes _dirAndHashRaw;   // フォルダ表とハッシュ表（元のまま、圧縮されたまま）
    Bytes _namesRaw;        // 名前表（元のまま）
    std::vector<Arc0Dir> _dirs;
    std::vector<Arc0File> _files;
    // パスは全ファイル分を文字列で持たない（数万ファイルあるとプラグインのヒープが足りない）
    Bytes _names;                       // 展開した名前表
    std::vector<std::string> _dirNames;
    std::vector<uint16_t> _fileDir;     // ファイルごとのフォルダ番号
    std::unordered_map<std::string, int> _dirByName;
};
} // namespace rnd
