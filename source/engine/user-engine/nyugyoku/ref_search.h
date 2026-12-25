#ifndef NYUGYOKU_REF_SEARCH_H_INCLUDED
#define NYUGYOKU_REF_SEARCH_H_INCLUDED

#include <cstdint>
#include <vector>

#include "proposition.h"
#include "ref_shogi.h"

// ============================================================
//  参照実装 : 枝刈りも置換表も使わない、単純な全幅探索(仕様書10章の3)
//
//  ref_shogi の上だけで動き、やねうら王のコードを一切使わない。
//  正解データを作るためのものなので、仕様書4章の終端表をそのまま書き下す。
// ============================================================

namespace RefShogi {

using YaneuraOu::Nyugyoku::Filter;
using YaneuraOu::Nyugyoku::History;  // キーは to_sfen() の文字列
using YaneuraOu::Nyugyoku::Mode;

// 探索中に起きたことの集計
struct SearchCounters {
    std::uint64_t or_nodes          = 0;  // 訪れたORノード(宣言側の手番)
    std::uint64_t and_nodes         = 0;  // 訪れたANDノード(相手側の手番)
    std::uint64_t declared          = 0;  // ORノードで宣言条件が成立した
    std::uint64_t opponent_declared = 0;  // ANDノードで相手側の宣言条件が成立した
    std::uint64_t checkmates        = 0;  // ANDノードで、王手されていて合法手がない
    std::uint64_t stalemates        = 0;  // ANDノードで、王手されていないのに合法手がない
    std::uint64_t own_no_moves      = 0;  // ORノードで合法手がない
    std::uint64_t repetitions       = 0;  // 棋譜に3回現れた局面に入る手だった

    // 手番側が宣言条件を満たし、かつ合法手もない局面。終端表の2つの行に同時に当てはまるので、
    // 宣言条件を先に判定するという決まりが結果を左右する。
    std::uint64_t declared_without_moves = 0;

    void add(const SearchCounters& o);
};

struct SearchSettings {
    Mode             mode = Mode::Strict;
    DeclarationNeeds needs;

    // 宣言側の候補手の絞り込み(仕様書6章)。None以外のとき、falseは「この絞り込みの手だけでは証明できない」を表す。
    Filter filter = Filter::None;

    // trueなら、結果が決まったあとも残りの手をすべて調べる。
    // falseなら、ORノードは証明、ANDノードは反証が1つ見つかった時点で打ち切る。
    // 後者もAND/OR木の値の定義そのものであり、値は変わらない。
    bool exhaustive = true;

    // 実戦の棋譜。不要ならnullptr。
    const History* history = nullptr;

    // 訪れるノード数の上限。0なら無制限。
    // 上限に達したらaborted()がtrueになる。そのときのfalseは「反証」ではなく「不明」である。
    std::uint64_t node_limit = 0;
};

// 手番側の手mが、絞り込みに入るか。宣言側の手にだけ使う。
bool passes_filter(const Board& b, const Move& m, Filter filter);

// 終端の判定は、仕様書4章の表のとおり。宣言条件は、合法手の有無より先に判定する。
// (手番側が宣言条件を満たし、かつ合法手がない局面は、ORノードなら証明、ANDノードなら反証)
class ReferenceSearch {
   public:
    // declarer : 宣言側(ルート局面の手番側)
    ReferenceSearch(Side declarer, const SearchSettings& settings) :
        us(declarer), cfg(settings) {}

    // 残り手数dで命題を証明できるか。rootは宣言側の手番、dは0以上の偶数であること。
    bool prove(const Board& root, int d) { return or_node(root, d); }

    // 残り手数dで証明につながる初手をすべて返す。
    std::vector<Move> proving_moves(const Board& root, int d);

    const SearchCounters& counters() const { return cnt; }

    // ノード数の上限に達して、探索を打ち切ったか
    bool aborted() const { return isAborted; }

   private:
    bool or_node(const Board& b, int d);
    bool and_node(const Board& b, int d);
    bool enters_repetition(const Board& b);
    bool out_of_budget();

    Side           us;
    SearchSettings cfg;
    SearchCounters cnt;
    bool           isAborted = false;
};

}  // namespace RefShogi

#endif  // NYUGYOKU_REF_SEARCH_H_INCLUDED
