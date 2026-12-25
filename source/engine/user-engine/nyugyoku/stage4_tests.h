#ifndef NYUGYOKU_STAGE4_TESTS_H_INCLUDED
#define NYUGYOKU_STAGE4_TESTS_H_INCLUDED

#include "test_util.h"

// 段階4の検証 : 3方式・下限による枝刈り・絞り込みが、結果の正しさを崩さないこと

namespace YaneuraOu::Nyugyoku {

bool test_shortage(const Args& args);  // 不足分の計算と、下限による枝刈りの根拠(仕様書9章)
bool test_options(const Args& args);   // 設定の全組み合わせと正解データの照合(仕様書10章の3と4)
bool test_filters(const Args& args);   // 絞り込み(仕様書6章)と、絞り込みごとの参照実装の照合

}  // namespace YaneuraOu::Nyugyoku

#endif  // NYUGYOKU_STAGE4_TESTS_H_INCLUDED
