#ifndef NYUGYOKU_STAGE2_TRUTH_H_INCLUDED
#define NYUGYOKU_STAGE2_TRUTH_H_INCLUDED

#include "test_util.h"

// 段階2 : 参照実装による正解データの作成と検査(仕様書10章の3)

namespace YaneuraOu::Nyugyoku {

bool test_handmade(const Args& args);    // 手作り局面の、読みだけで決めた期待値と、参照実装の結果を照合
bool test_repetition(const Args& args);  // 棋譜にある千日手の扱い(仕様書7章)
bool test_symmetry(const Args& args);    // 先後反転・左右反転で結果が変わらないこと(仕様書10章の5)
bool make_truth(const Args& args);       // 正解データ(JSON Lines)を作る

}  // namespace YaneuraOu::Nyugyoku

#endif  // NYUGYOKU_STAGE2_TRUTH_H_INCLUDED
