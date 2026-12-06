#pragma once
// ランダム化の保存・リストア。
// 保存: 元の fa（RomFS・更新データ入り）と、SD の今の fa を比べ、ランダム化が書き換えるファイルの違いだけを 1 つのファイルに書く。
//   表のファイル（大きさが変わりうる 9 個）は中身をまるごと、マップ・ショップは元と違うバイトの所だけ。
// リストア: SD の fa の、ランダム化が書き換えるファイルを全部いったん元に戻し、保存した中身を書く（fa の書き直しはしない）
#include <cstdint>
#include <functional>
#include <string>
#include "Stream.hpp"
#include "Yw2Randomizer.hpp"

namespace rnd {

// store: 元の fa（MarkTouched 済み）。cur: SD の今の fa。header: 保存に付ける説明（シード・設定など。1 行ずつ "key=value"）
// progress(何個目, 全部の数)
bool SaveRandomization(FileStore &store, OutFa &cur, const std::string &header, Sink &out,
                       const std::function<void(size_t, size_t)> &progress, std::string &error);

// 保存ファイルの説明だけを読む
bool ReadSaveHeader(Source &src, std::string &header, std::string &error);

// 説明の 1 行（"key=value"）を読む・書き換える（value の改行は空白にする。空なら行を消す）
std::string SaveHeaderValue(const std::string &header, const char *key);
std::string SetSaveHeaderValue(const std::string &header, const char *key, const std::string &value);

// 保存ファイルの説明だけを入れ替えて out に写す（名前を変える時など）。中身の形と CRC を確かめてから写し、CRC を付け直す
bool RewriteSaveHeader(Source &src, const std::string &header, Sink &out, std::string &error);

// store: 元の fa（MarkTouched 済み。cur を SetOutputs で書き込み先にしておく）。cur: SD の今の fa。
// 表が今の fa に入りきらない時は noRoom = true で false（その時は fa を作り直してから）
bool RestoreRandomization(FileStore &store, OutFa &cur, Source &src,
                          const std::function<void(size_t, size_t)> &progress, bool &noRoom, std::string &error);

} // namespace rnd
