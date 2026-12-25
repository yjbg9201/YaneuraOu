#ifndef NYUGYOKU_STAGE4_COMPARE_H_INCLUDED
#define NYUGYOKU_STAGE4_COMPARE_H_INCLUDED

#include "test_util.h"

// 段階4 : 設定ごとの性能比較(仕様書10章の性能)

namespace YaneuraOu::Nyugyoku {

// 同じ局面を複数の設定で解き、解けた数・ノード数・時間を表にする。
// 確定した結果が設定どうしで食い違わないことと、証明木も検査する。
bool compare_options(const Args& args);

// 残り手数を2ずつ増やしながら解き、制限時間ごとに、どの残り手数まで調べ切れるかを表にする。(仕様書12章のdの上限を決める資料)
bool measure_depth(const Args& args);

}  // namespace YaneuraOu::Nyugyoku

#endif  // NYUGYOKU_STAGE4_COMPARE_H_INCLUDED
