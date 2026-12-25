#ifndef NYUGYOKU_STAGE5_TESTS_H_INCLUDED
#define NYUGYOKU_STAGE5_TESTS_H_INCLUDED

#include "test_util.h"

// 段階5の検証 : 対局での判断(仕様書5章)

namespace YaneuraOu::Nyugyoku {

bool test_flow(const Args& args);     // 場面ごとの判断 : 宣言・入口判定・厳格・通常・方針A/B・時間の配分・棋譜の条件
bool test_playout(const Args& args);  // 証明した勝ちを、相手がどう応じても、時間がなくても、最後まで実現できること

}  // namespace YaneuraOu::Nyugyoku

#endif  // NYUGYOKU_STAGE5_TESTS_H_INCLUDED
