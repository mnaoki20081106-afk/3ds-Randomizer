// 日本語の名前（妖怪・技・スキル・アイテム）。ゲームの fa の文字の表から読む（リポジトリにゲームの文字は入れない）
//   妖怪:   chara_param（paramId → baseId）→ chara_base（名前の番号）→ text/chara_text_ja
//   技:     battle/battle_command の BATTLE_COMMAND_INFO（番号, 名前の番号）→ text/skill_text_ja
//           （こうげき・妖術・とりつき・ひっさつ。元の exe の番号はこの表の番号）
//   スキル: skill/chara_ability の CHARA_ABILITY_CONFIG_INFO（番号, 名前の番号）→ text/chara_ability_text_ja
//   アイテム: item/item_config の ITEM_*（番号, 名前の番号）→ text/item_text_ja
//   文字の表: NOUN_INFO（名前の番号, 0, …, 名前）。ふりがなの印 [漢字/かな] は外す
#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include "Yw2Randomizer.hpp"
#include "Yw2Tables.hpp"

namespace rnd {
// BtCommand・BtSkill はスキヤキのバスターズT の技（A・X・Y・必殺技）とスキル
enum class NameKind : uint8_t { Yokai, Command, Skill, Item, BtCommand, BtSkill, Count };

class JpNames {
public:
    // r の妖怪（LoadOnly かランダム化の後）と、元の exe の表にある番号の名前を読む。
    // 読めなかった種類があれば false（error に理由。読めた種類は使える）
    bool Load(FileStore &store, const Yw2Randomizer &r, std::string &error) { return Load(store, r.View(), error); }
    // 初代: 表の名前に版の番号が付くので、名前の頭で一番新しい版を探す（fa は Yw1Randomizer::KeepNames で開く）
    bool Load(FileStore &store, const GameView &v, std::string &error);
    const char *Find(NameKind k, uint32_t id) const;   // 無ければ nullptr
    size_t Count(NameKind k) const { return _e[int(k)].size(); }
    // 「日本語名: 妖怪 700 / 技 1000 / …」
    std::string Summary() const;

private:
    struct E { uint32_t id, off; };
    struct Link { uint32_t nameId, id; };
    bool Resolve(FileStore &store, const char *textPath, std::vector<Link> &links, NameKind k, std::string &error);
    std::vector<E> _e[int(NameKind::Count)];
    std::string _pool;   // 名前を \0 区切りで
};

// 表示する名前: 日本語 → 元の exe の英語名 → 0x…（names が nullptr なら英語から）
std::string DisplayName(const JpNames *names, NameKind k, const yw2::IdName *t, size_t n, uint32_t id);
std::string YokaiDisplayName(const JpNames *names, uint32_t paramId);
// ゲームごと: 日本語 → 英語名（真打は元の exe・初代は YKWrandomizer の表）→ 0x…。技は こうげき〜ひっさつ をまとめて探す。0 は「なし」
std::string NameFor(const JpNames *names, GameKind game, NameKind k, uint32_t id);
std::string YokaiNameFor(const JpNames *names, GameKind game, uint32_t paramId);
} // namespace rnd
