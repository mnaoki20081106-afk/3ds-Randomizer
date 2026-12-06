// シード付きの乱数（xoshiro128**）。同じシードなら同じ結果になる
// （元の exe は毎回 OS の乱数を混ぜていたのでシードを再現できなかった）
#pragma once
#include <cstdint>
#include <vector>

namespace rnd {
class Rng {
public:
    explicit Rng(uint32_t seed) : _seed(seed) {
        uint64_t x = seed;
        for (uint32_t &v : _s) {   // splitmix64 で初期化
            x += 0x9E3779B97F4A7C15ull;
            uint64_t z = x;
            z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
            z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
            v = uint32_t(z ^ (z >> 31));
        }
    }
    uint32_t Seed() const { return _seed; }
    uint32_t U32() {
        uint32_t r = Rotl(_s[1] * 5, 7) * 9, t = _s[1] << 9;
        _s[2] ^= _s[0]; _s[3] ^= _s[1]; _s[1] ^= _s[2]; _s[0] ^= _s[3]; _s[2] ^= t; _s[3] = Rotl(_s[3], 11);
        return r;
    }
    // [0, max)
    int Next(int max) { return max <= 0 ? 0 : int(uint64_t(U32()) * uint32_t(max) >> 32); }
    // [min, max)（C# の Random.Next(min, max) と同じ範囲）
    int Next(int min, int max) { return max <= min ? min : min + Next(max - min); }
    int NextExcept(int min, int max, int except) { int v; do v = Next(min, max); while (v == except && max - min > 1); return v; }
    // 重み（%）から 1 つ選んで番号を返す
    int Probability(const std::vector<int> &weights) {
        int total = 0;
        for (int w : weights) total += w;
        int r = Next(total);
        for (size_t i = 0; i < weights.size(); i++) { if (r < weights[i]) return int(i); r -= weights[i]; }
        return int(weights.size()) - 1;
    }
    // 重ならない count 個
    std::vector<int> Distinct(int min, int max, int count) {
        std::vector<int> out;
        while (int(out.size()) < count && int(out.size()) < max - min) {
            int v = Next(min, max);
            bool dup = false;
            for (int o : out) dup |= o == v;
            if (!dup) out.push_back(v);
        }
        return out;
    }
private:
    static uint32_t Rotl(uint32_t x, int k) { return (x << k) | (x >> (32 - k)); }
    uint32_t _seed;
    uint32_t _s[4];
};
} // namespace rnd
