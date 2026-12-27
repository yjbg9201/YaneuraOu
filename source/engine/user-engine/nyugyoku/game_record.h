#ifndef NYUGYOKU_GAME_RECORD_H_INCLUDED
#define NYUGYOKU_GAME_RECORD_H_INCLUDED

#include <fstream>
#include <optional>
#include <string>

#include "../../../types.h"
#include "player.h"
#include "seek.h"

// 実戦の記録(仕様書11章)。1行に1つのJSONを書く(JSON Lines)。
//  "type":"move" : 毎手番の記録
//  "type":"game" : 対局ごとの記録。終局が分かった時点か、次の対局が始まった時点で書く

namespace YaneuraOu::Nyugyoku {

// 1手番の記録
struct MoveRecord {
    std::string sfen;               // 指す前の局面(手数を含む)
    int         ply = 0;            // 何手目を指すところか
    Policy      policy = Policy::A;
    Decision    decision;
    std::string move;               // 実際に指した手(USI形式。win, resignを含む)
    std::string source;             // 出所。通常はname(decision.source)
    bool        mate         = false;  // 指した後の局面で、相手に合法手がない
    u64         budget       = 0;      // ソルバに割り当てた時間(ミリ秒)。0なら無制限
    u64         milliseconds = 0;      // goを受け取ってから指すまでの時間(ミリ秒)
    std::optional<SeekReport> seek;    // 宣言を狙うエンジンを使った手番の経過
};

class GameRecorder {
   public:
    ~GameRecorder() { finish("other"); }

    // 追記で開く。空文字列なら記録しない。
    bool open(const std::string& path);

    // 次の対局が始まる。前の対局が終わっていなければ、終局の種類を「その他」として書く。
    // (USIでは、相手の投了・宣言・千日手などで終わったことを、エンジンの側からは区別できない)
    void new_game();

    void add(const MoveRecord& record);

   private:
    void finish(const char* end);
    void write(const std::string& line);

    std::ofstream os;
    std::string   openedPath;
    std::string   gameId;

    // 対局ごとの集計
    int  moves = 0, entered = 0, lastPly = 0;
    int  fell = 0, returned = 0;  // 通常モードに落ちた回数と、その後に厳格モードへ戻れた回数
    bool wasNormal = false, owesReturn = false;
    bool finished = true;
    std::string policy;
    int  games = 0;
};

const char* name(Source s);
const char* name(Policy p);

}  // namespace YaneuraOu::Nyugyoku

#endif  // NYUGYOKU_GAME_RECORD_H_INCLUDED
