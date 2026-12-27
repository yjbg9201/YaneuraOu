#ifndef NYUGYOKU_SEEK_H_INCLUDED
#define NYUGYOKU_SEEK_H_INCLUDED

#include <functional>
#include <optional>
#include <string>

// ============================================================
//  方針Bで、詰みより宣言を選ぶ
//
//  通常エンジンは詰みと宣言を区別しないので、そのままでは詰みで勝ってしまう。
//  そこで、詰みを勝ちとして扱わないように設定したやねうら王(以下、宣言を狙うエンジン)に手を選ばせ、
//  その手が安全なことを、通常エンジンで確かめてから指す。
//
//  1. 通常エンジンが勝勢と見るまでは、通常エンジンの手を指す
//  2. 勝勢なら、宣言を狙うエンジンに手を選ばせ、通常エンジンで読み直す。勝勢が保たれるなら指す
//  3. 指せなければ、通常エンジンの手(詰みを含む)を指す
//
//  ここには判断だけを置き、エンジンとのやり取りは含めない。
// ============================================================

namespace YaneuraOu::Nyugyoku {

// エンジンが返した手と、手番側から見た評価値
struct Evaluation {
    std::string move;           // 応答がなければ空
    int         score = 0;      // mateなら詰みか宣言までの手数(負なら負け)、そうでなければ評価値(歩1枚が100)
    bool        mate  = false;

    // 勝ちを読み切っているか、評価値がleast以上である。(手数が0の表示は、詰まされている局面で使われる)
    bool winning(int least) const { return mate ? score > 0 : score >= least; }
    bool playable() const { return !move.empty() && move != "resign"; }
};

// 1回の探索にかけてよい量
enum class Effort {
    Full,  // 1手分すべて
    Part,  // 宣言を狙うエンジンが手を選ぶときと、その手を通常エンジンで確かめるとき
    Rest,  // その手を指せず、通常エンジンの手を選び直すとき
};

// 判断に使う問い合わせ
struct SeekActions {
    std::function<Evaluation(Effort)>             usual;    // 通常エンジンに、手を選ばせる
    std::function<Evaluation()>                   choose;   // 宣言を狙うエンジンに、手を選ばせる
    std::function<Evaluation(const std::string&)> confirm;  // 通常エンジンに、この手だけを読ませる
    std::function<bool(const std::string&)>       repeats;  // この手を指すと、棋譜に現れた局面に戻る
    // 探索を続けてよい。(停止の指示が来ておらず、時間も残っている)
    //  started : この手番で狙い始めた。(通常エンジンが、1手分をすでに使っている)
    std::function<bool(bool started)>             may_continue;
};

// 1手番の経過
struct SeekReport {
    std::string               move;            // 指す手
    bool                      sought = false;  // 宣言を狙う手を採用した
    std::optional<Evaluation> usual, wish, check;
};

class DeclarationSeeker {
   public:
    void new_game() { leading = seeking = false; }
    void set_least(int score) { least = score; }

    // 直前の手番で、宣言を狙う手を指した。玉が一時的に敵陣の外に出ても、続けて狙う。
    bool is_seeking() const { return seeking; }

    // allowed : この手番で宣言を狙ってよい。falseなら、通常エンジンの手を指す
    SeekReport decide(const SeekActions& actions, bool allowed);

   private:
    int  least   = 3000;   // 勝勢とみなす評価値
    bool leading = false;  // 直前の手番で、通常エンジンが勝勢と見ていた
    bool seeking = false;
};

}  // namespace YaneuraOu::Nyugyoku

#endif  // NYUGYOKU_SEEK_H_INCLUDED
