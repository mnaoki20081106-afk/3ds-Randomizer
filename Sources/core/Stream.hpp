// 読み込み元・書き込み先（3DS では RomFS / SD、PC ではファイル）
#pragma once
#include <cstdint>
#include <cstddef>

namespace rnd {
class Source {
public:
    virtual ~Source() = default;
    virtual bool Read(uint64_t offset, void *buf, size_t size) = 0;
    virtual uint64_t Size() = 0;
};

class Sink {
public:
    virtual ~Sink() = default;
    virtual bool Write(const void *buf, size_t size) = 0;   // 今の位置に書いて進める
    virtual bool WriteAt(uint64_t offset, const void *buf, size_t size) = 0;   // 位置を指定して書く（ヘッダー用）
};

// Source の一部分（RomFS の中の fa など）
class SubSource : public Source {
public:
    SubSource(Source &base, uint64_t offset, uint64_t size) : _base(base), _offset(offset), _size(size) {}
    bool Read(uint64_t off, void *buf, size_t n) override { return off + n <= _size && _base.Read(_offset + off, buf, n); }
    uint64_t Size() override { return _size; }
private:
    Source &_base;
    uint64_t _offset, _size;
};

// 2 つの Source をつないだもの: [0, at) は a、[at, at + b の大きさ) は b。本体と更新データを合わせた fa のデータ用
class JoinSource : public Source {
public:
    JoinSource(Source &a, Source &b, uint64_t at) : _a(a), _b(b), _at(at) {}
    bool Read(uint64_t off, void *buf, size_t n) override {
        if (off + n <= _at) return _a.Read(off, buf, n);
        if (off >= _at) return _b.Read(off - _at, buf, n);
        return false;   // 境目をまたぐ読み方はしない（ファイルはどちらか一方にある）
    }
    uint64_t Size() override { return _at + _b.Size(); }
private:
    Source &_a, &_b;
    uint64_t _at;
};
} // namespace rnd
