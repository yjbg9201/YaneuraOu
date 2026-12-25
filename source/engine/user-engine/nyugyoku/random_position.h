#ifndef NYUGYOKU_RANDOM_POSITION_H_INCLUDED
#define NYUGYOKU_RANDOM_POSITION_H_INCLUDED

#include "ref_shogi.h"
#include "test_util.h"

namespace YaneuraOu::Nyugyoku {

struct RandomPositionOptions {
    // trueなら、手番側の玉を必ず敵陣に置く。(仕様書1章の初版の対象)
    // falseなら、ときどき敵陣の外にも置く。
    bool king_in_camp = false;
    // trueなら、手番側の玉を必ず敵陣の外の、敵陣から3段以内に置く。(king_in_campより優先する)
    bool king_outside = false;
    // trueなら、両者の持ち駒をほとんど無くし、合法手の少ない局面にする。
    bool few_moves = false;
};

// 40枚の駒をランダムに置いた、反則のない局面を作る。手番側を宣言側とみなし、
// 宣言条件の境界(10枚前後、27点・28点前後)に近い局面が多く出るようにしてある。
// 実戦に現れる局面とは限らない。作れなかったときはfalseを返す。
bool random_position(Rng& rng, RefShogi::Board& out, const RandomPositionOptions& opt = {});

}  // namespace YaneuraOu::Nyugyoku

#endif  // NYUGYOKU_RANDOM_POSITION_H_INCLUDED
