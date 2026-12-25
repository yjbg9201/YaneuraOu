#ifndef NYUGYOKU_ENTRY_CONDITION_H_INCLUDED
#define NYUGYOKU_ENTRY_CONDITION_H_INCLUDED

#include "../../../bitboard.h"
#include "../../../position.h"
#include "../../../types.h"

namespace YaneuraOu::Nyugyoku {

// 入口判定(仕様書5章の2)。満たさない局面では、ソルバを使わず通常エンジンに任せる。
// 入玉前の局面にも広げるときは、派生クラスを追加する。探索本体は玉の位置を仮定していない(仕様書14章)。
class EntryCondition {
   public:
    virtual ~EntryCondition() = default;
    virtual bool satisfied(const Position& pos) const = 0;
};

// 初版の対象 : 手番側の玉が敵陣にいる局面(仕様書1章)
class KingInCamp final: public EntryCondition {
   public:
    bool satisfied(const Position& pos) const override {
        const Color us = pos.side_to_move();
        return bool(enemy_field(us) & pos.square<KING>(us));
    }
};

}  // namespace YaneuraOu::Nyugyoku

#endif  // NYUGYOKU_ENTRY_CONDITION_H_INCLUDED
