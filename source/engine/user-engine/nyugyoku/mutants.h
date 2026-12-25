#ifndef NYUGYOKU_MUTANTS_H_INCLUDED
#define NYUGYOKU_MUTANTS_H_INCLUDED

#include "test_util.h"

// テスト局面の検出力を測る道具。
//
// 段階3以降で起こりそうな誤りを1つだけ入れた探索(変異)を用意し、正しい結果と違う答えを
// 出す局面がテスト局面の中にあるかを調べる。1つもなければ、その誤りは見逃される。
// 正解データの作成には使わない。

namespace YaneuraOu::Nyugyoku {

bool measure_mutants(const Args& args);  // 局面集が、それぞれの誤りを検出できる局面数を数える
bool find_positions(const Args& args);   // ランダムに局面を作り、条件に合うものを集める

}  // namespace YaneuraOu::Nyugyoku

#endif  // NYUGYOKU_MUTANTS_H_INCLUDED
