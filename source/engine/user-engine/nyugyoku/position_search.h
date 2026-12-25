#ifndef NYUGYOKU_POSITION_SEARCH_H_INCLUDED
#define NYUGYOKU_POSITION_SEARCH_H_INCLUDED

#include <string>
#include <vector>

#include "../../../position.h"
#include "../../../types.h"
#include "declaration_rule.h"
#include "ref_search.h"

// ============================================================
//  参照実装のもう1つの版 : やねうら王のPosition上で動く全幅探索
//
//  合法手生成(MoveList<LEGAL_ALL>)と局面更新はやねうら王のものを使い、
//  宣言条件だけは、3章の条件を独立に書いたspec_declaration()を使う。
//  完全独立版(ref_search)と結果を突き合わせて、正解データの正しさを確かめる。
//  完全独立版より速いので、d = 4 の計算にも使う。枝刈りと置換表は使わない。
// ============================================================

namespace YaneuraOu::Nyugyoku {

// 手番側が27点法の宣言条件を満たすか。DeclarationWin()を使わずに、仕様書3章をそのまま書いたもの。
bool spec_declaration(const Position& pos, const RefShogi::DeclarationNeeds& needs = {});

// spec_declaration()による判定。必要点数を差し替えられるので、先後を反転した検査(仕様書10章の5)に使う。
// (DeclarationWin()の必要点数は、手番の色で固定されている)
class DeclarationBySpec final: public DeclarationRule {
   public:
    explicit DeclarationBySpec(const RefShogi::DeclarationNeeds& needs_) :
        needs(needs_) {}
    void prepare(Position&) const override {}
    bool satisfied(const Position& pos) const override { return spec_declaration(pos, needs); }
    Shortage shortage(const Position& pos, Color c) const override {
        return shortage_from(pos, c, needs.pieces, needs.points[c == BLACK ? 0 : 1]);
    }

   private:
    RefShogi::DeclarationNeeds needs;
};

class PositionReferenceSearch {
   public:
    // history : 実戦の棋譜。不要ならnullptr。
    PositionReferenceSearch(Color declarer, RefShogi::Mode mode_, const DeclarationRule& rule_,
                            const RefShogi::History* history_ = nullptr) :
        us(declarer), mode(mode_), rule(rule_), history(history_) {}

    // 宣言側の候補手の絞り込み(仕様書6章)
    void set_filter(Filter f) { filter = f; }

    // 残り手数dで命題を証明できるか。posは宣言側の手番、dは0以上の偶数であること。
    // ORノードは証明、ANDノードは反証が1つ見つかった時点で、残りの手の探索を打ち切る。
    bool prove(Position& pos, int d) { return or_node(pos, d); }

    // 証明につながる初手をすべて、USI文字列の昇順で返す。
    std::vector<std::string> proving_moves(Position& pos, int d);

    // 訪れたノード数
    u64 nodes() const { return nodeCount; }

    // spec_declaration()とDeclarationRuleの判定が食い違った回数。0でなければ誤りがある。
    u64 rule_mismatches() const { return mismatchCount; }

    // ノード数の上限。0なら無制限。超えたらaborted()がtrueになり、結果は「不明」として扱う。
    void set_node_limit(u64 limit) { nodeLimit = limit; }
    bool aborted() const { return isAborted; }

   private:
    bool or_node(Position& pos, int d);
    bool and_node(Position& pos, int d);
    bool declared(const Position& pos);
    bool skipped(const Position& pos, Move m) const;
    bool enters_repetition(const Position& pos) const;
    bool out_of_budget();

    Color                    us;
    RefShogi::Mode           mode;
    const DeclarationRule&   rule;
    const RefShogi::History* history;
    Filter                   filter = Filter::None;

    u64  nodeCount     = 0;
    u64  mismatchCount = 0;
    u64  nodeLimit     = 0;
    bool isAborted     = false;
};

}  // namespace YaneuraOu::Nyugyoku

#endif  // NYUGYOKU_POSITION_SEARCH_H_INCLUDED
