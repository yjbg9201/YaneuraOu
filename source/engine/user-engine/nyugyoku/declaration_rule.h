#ifndef NYUGYOKU_DECLARATION_RULE_H_INCLUDED
#define NYUGYOKU_DECLARATION_RULE_H_INCLUDED

#include <algorithm>

#include "../../../bitboard.h"
#include "../../../position.h"
#include "../../../types.h"

namespace YaneuraOu::Nyugyoku {

// 宣言条件までの不足分(仕様書9章)。王手の有無は含まない。
struct Shortage {
    int pieces = 0;  // 敵陣の枚数の不足
    int points = 0;  // 点数の不足
    int king   = 0;  // 玉が敵陣に入るまでに必要な段数

    // 宣言できるまでに、宣言側が少なくともあと何手指さなければならないか(仕様書9章の下限)
    //  - 敵陣の枚数は、1手で最大1枚しか増えない。玉は1手で1段しか進めず、玉の移動では枚数が増えない
    //  - 点数は、1手で最大10点しか増えない(敵陣の外の大駒が、敵陣の中の大駒を取る場合)
    // 相手の手で、不足分が減ることはない。
    int min_moves() const { return std::max(pieces + king, (points + 9) / 10); }
};

// 宣言条件(仕様書3章)。ソルバ本体は、この窓口だけを通して宣言条件を調べる。
// 24点法を加えるときは、派生クラスを1つ追加する。
class DeclarationRule {
   public:
    virtual ~DeclarationRule() = default;

    // ルート局面を用意した後に呼ぶ。
    // ⚠ Position::set()は入玉ルールの設定を消すので、set()のたびに呼び直すこと。
    //    呼び忘れてもエラーにはならず、satisfied()が常にfalseを返す。
    //    do_move() / undo_move() / copy_from() では設定が保たれる。
    virtual void prepare(Position& pos) const = 0;

    // 手番側が宣言条件を満たしているか。
    // ORノードで呼べば宣言側、ANDノードで呼べば相手側の判定になる。
    virtual bool satisfied(const Position& pos) const = 0;

    // c側の、宣言条件までの不足分。どちらの手番でもよい。
    virtual Shortage shortage(const Position& pos, Color c) const = 0;

   protected:
    // 必要枚数と必要点数から、不足分を求める。大駒は5点、それ以外は1点。
    static Shortage shortage_from(const Position& pos, Color c, int need_pieces, int need_points) {
        const Bitboard camp = enemy_field(c);
        const Square   king = pos.square<KING>(c);

        Shortage s;
        s.king           = std::max(0, int(relative_rank(c, rank_of(king))) - int(RANK_3));
        const int pieces = int((pos.pieces(c) & camp).popcount()) - (s.king == 0);
        const int big    = int((pos.pieces(c, BISHOP_HORSE, ROOK_DRAGON) & camp).popcount());
        const Hand h     = pos.hand_of(c);
        const int points = pieces + big * 4 + hand_count(h, PAWN) + hand_count(h, LANCE) + hand_count(h, KNIGHT)
                         + hand_count(h, SILVER) + hand_count(h, GOLD) + (hand_count(h, BISHOP) + hand_count(h, ROOK)) * 5;
        s.pieces = std::max(0, need_pieces - pieces);
        s.points = std::max(0, need_points - points);
        return s;
    }
};

// 27点法。判定はやねうら王のPosition::DeclarationWin()に任せる。
class Declaration27 final: public DeclarationRule {
   public:
    void     prepare(Position& pos) const override { pos.set_ekr(EKR_27_POINT); }
    bool     satisfied(const Position& pos) const override { return pos.DeclarationWin() == Move::win(); }
    Shortage shortage(const Position& pos, Color c) const override {
        return shortage_from(pos, c, 10, c == BLACK ? 28 : 27);
    }
};

}  // namespace YaneuraOu::Nyugyoku

#endif  // NYUGYOKU_DECLARATION_RULE_H_INCLUDED
