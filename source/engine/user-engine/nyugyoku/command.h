#ifndef NYUGYOKU_COMMAND_H_INCLUDED
#define NYUGYOKU_COMMAND_H_INCLUDED

#include <sstream>

namespace YaneuraOu::Nyugyoku {

// USI拡張コマンド "user <サブコマンド> [key=value …]" の処理。
// "user help" で一覧を出力する。
void user_command(std::istringstream& is);

}  // namespace YaneuraOu::Nyugyoku

#endif  // NYUGYOKU_COMMAND_H_INCLUDED
