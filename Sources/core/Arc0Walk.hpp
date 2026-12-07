// fa（ARC0）の全ファイルを、表をメモリに置かずに見る（解析用の書き出しで使う）。
// フォルダ表・ファイル表・名前表を展開しながら一時ファイル（SD）に少しずつ書き、そこから小さく読み直す。
// 妖怪ウォッチ3 の yw_a.fa（56080 ファイル・表を展開すると 1MB 超）でも、使うメモリは百数十 KB で済む
#pragma once
#include <cstdint>
#include <functional>
#include <string>
#include <vector>
#include "Bytes.hpp"
#include "Stream.hpp"

namespace rnd {
// 書いて（後ろに足すだけ）読み直す一時ファイル
class TempFile {
public:
    virtual ~TempFile() = default;
    virtual bool Append(const void *buf, size_t size) = 0;
    virtual bool Read(uint64_t offset, void *buf, size_t size) = 0;   // 書いたものの範囲だけ
    virtual uint64_t Size() = 0;                                       // 書いた大きさ
};

class Arc0Walk {
public:
    // 表を一時ファイルに書き出す（dirs・files・names は空のものを渡す）
    bool Open(Source &fa, TempFile &dirs, TempFile &files, TempFile &names, std::string &error);
    int DirCount() const { return _dirCount; }
    uint32_t FileCount() const { return _fileCount; }
    ~Arc0Walk();
    // フォルダを名前表の並び順に（名前を先頭から順に読めるので SD を読む回数が少ない。メモリが無い時は表の順）。wantDir(フォルダ名) が true のフォルダだけ、file(フォルダ名, ファイル名, ファイル番号, 大きさ) を呼ぶ。
    // file が false を返したら止める。フォルダ名は "data/res/map/" の形
    bool ForEach(const std::function<bool(const std::string &)> &wantDir,
                 const std::function<bool(const std::string &, const std::string &, uint32_t, uint32_t)> &file, std::string &error);
    // ForEach で渡されたファイルの一部を読む（index はファイル番号）
    bool ReadRange(uint32_t index, uint64_t offset, void *buf, size_t size);

private:
    // フォルダ表を手元に持つ（1 フォルダ 12 バイト。細切れのメモリでも取れるよう 1024 個ずつ）
    struct DirRec {
        uint16_t first;
        int16_t count;
        int32_t fileNameStart, dirNameStart;
    };
    static constexpr int kPerChunk = 1024;
    std::vector<DirRec *> _chunks;
    uint16_t *_order = nullptr;   // 名前表の並び順。nullptr なら表の順に一時ファイルから読む
    void LoadDirs();
    void FreeDirs();

    Source *_fa = nullptr;
    TempFile *_dirs = nullptr, *_files = nullptr, *_names = nullptr;
    uint64_t _dataOffset = 0;
    int _dirCount = 0;
    uint32_t _fileCount = 0;
    uint32_t _lastIndex = UINT32_MAX, _lastOffset = 0, _lastSize = 0;
};
} // namespace rnd
