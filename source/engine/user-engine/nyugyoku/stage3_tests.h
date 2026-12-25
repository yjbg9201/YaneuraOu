#ifndef NYUGYOKU_STAGE3_TESTS_H_INCLUDED
#define NYUGYOKU_STAGE3_TESTS_H_INCLUDED

#include "test_util.h"

// 段階3の検証 : df-pn・置換表・証明木

namespace YaneuraOu::Nyugyoku {

bool test_transposition(const Args& args);   // 置換表の流用規則(仕様書8章)
bool test_proof_check(const Args& args);     // 検査器が、誤った証明を拒否すること
bool test_limits(const Args& args);          // 時間・ノード数の上限と、停止の指示
bool test_dfpn_truth(const Args& args);      // 正解データとの照合と、証明木の検査(仕様書10章の3と6)
bool test_dfpn_conditions(const Args& args); // 置換表の共有・小容量・中断と再開・棋譜の条件・先後反転

}  // namespace YaneuraOu::Nyugyoku

#endif  // NYUGYOKU_STAGE3_TESTS_H_INCLUDED
