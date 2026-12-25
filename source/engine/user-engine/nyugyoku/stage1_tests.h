#ifndef NYUGYOKU_STAGE1_TESTS_H_INCLUDED
#define NYUGYOKU_STAGE1_TESTS_H_INCLUDED

#include <string>

#include "../../../position.h"
#include "ref_shogi.h"
#include "test_util.h"

// 段階1の検証(仕様書10章の1と2)

namespace YaneuraOu::Nyugyoku {

// やねうら王のPositionと独立実装のBoardを突き合わせる。
// 局面(SFEN)、王手の有無、全合法手、宣言判定(3通りの実装)のすべてが一致すればtrue。
bool agree(const Position& pos, const RefShogi::Board& b, std::string& diff);

bool test_declaration(const Args& args);         // 宣言条件の単体テスト
bool test_declaration_random(const Args& args);  // ランダムな局面で宣言判定を照合
bool test_perft(const Args& args);               // perftの既知値との照合
bool test_crosscheck(const Args& args);          // 独立実装との照合(perftの内容比較とランダム対局)

}  // namespace YaneuraOu::Nyugyoku

#endif  // NYUGYOKU_STAGE1_TESTS_H_INCLUDED
