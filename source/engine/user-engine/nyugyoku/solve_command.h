#ifndef NYUGYOKU_SOLVE_COMMAND_H_INCLUDED
#define NYUGYOKU_SOLVE_COMMAND_H_INCLUDED

#include "test_util.h"

namespace YaneuraOu::Nyugyoku {

// 1局面を解いて、結果・読み筋・証明木を出力する。
bool solve_one(const Args& args);

}  // namespace YaneuraOu::Nyugyoku

#endif  // NYUGYOKU_SOLVE_COMMAND_H_INCLUDED
