#ifndef NYUGYOKU_DFPN_H_INCLUDED
#define NYUGYOKU_DFPN_H_INCLUDED

#include <atomic>
#include <vector>

#include "../../../position.h"
#include "../../../types.h"
#include "declaration_rule.h"
#include "proposition.h"
#include "transposition.h"

namespace YaneuraOu::Nyugyoku {

// 証明数・反証数の決め方(仕様書9章)
enum class Method {
    DfPn,       // 基準。未展開ノードは pn = dn = 1
    DfPnPlus,   // 未展開ノードの証明数を、宣言条件までの不足分で初期化する
    DfWpn,      // 子の値の合計の代わりに、「最大値 + (未解決の子の数 - 1)」を使う
    DfWpnPlus,  // 上の2つの組み合わせ。仕様書にはない、比較の参考
};

// ソルバの設定。どの組み合わせでも、確定した結果は変わらない。(絞り込みの反証だけは、その絞り込みの中での反証)
struct SolverOptions {
    // 既定のdf-wpnは、d = 8の比較で、df-pnより反証を多く確定できた。証明できる数はどの方式もほぼ同じ。(REPORT-stage4.md)
    Method method = Method::DfWpn;
    Filter filter = Filter::None;

    // 残り2手の宣言側の節を、証明数・反証数で展開せずに、その場で全幅探索して確定させる。
    // 届かない局面の反証で、応手をひととおり展開する無駄がなくなる。
    bool direct = true;

    // 下限による枝刈り(仕様書9章)。厳格モードだけに働く。
    // 通常モードでは、宣言条件が遠くても詰みで勝てるので、使ってはならない。
    bool lower_bound = true;

    // 値が同じ子の中では、宣言側は不足分の小さくなる手、相手側は不足分の大きくなる手を先に調べる。
    bool ordering = true;

    // 未展開ノードの、和を取る側の値(宣言側の手番なら反証数、相手側の手番なら証明数)を、1ではなく手の数で始める。
    // 手が100以上ある局面では、1から始めると実際の手間とかけ離れ、どの節もひととおり展開してしまう。
    // 仕様書9章にはない工夫で、falseにすると仕様書どおりの初期値になる。
    bool mobility = true;

    // 不足分の重み。df-pn+の初期値と、順序付けに使う。
    int weight_pieces = 1, weight_points = 1, weight_king = 1;
};

// 探索の上限。0とnullptrは無制限。上限に達したら、結果はVerdict::Unknown(不明)になる。
struct SearchLimits {
    u64                      nodes        = 0;
    u64                      milliseconds = 0;
    const std::atomic<bool>* stop         = nullptr;
};

struct SearchResult {
    Verdict verdict = Verdict::Unknown;
    // 探索に使った絞り込み。None以外のとき、反証は「この絞り込みの手だけでは証明できない」という意味でしかなく、
    // 命題の反証として扱ってはならない。証明は、絞り込みなしでも正しい。(仕様書6章)
    Filter  filter  = Filter::None;
    int     d       = 0;             // verdictが成り立つ残り手数
    Move    move    = Move::none();  // 証明できたときの最初の一手。今すぐ宣言できるならMove::win()
    u64     nodes   = 0;             // 進めた局面の数(do_moveの回数)
    u64     milliseconds = 0;
};

// 宣言ソルバ : df-pn系の探索(仕様書9章)
//
// 残り手数dを局面と組にして探索するので、探索は必ず有限で終わり、同じ局面の再出現を
// 特別扱いする必要がない(仕様書7章)。結果は探索経路に依存しない。
class DfpnSolver {
   public:
    // rule : 宣言条件。solverより長く生存すること。
    //        ルート局面への適用(DeclarationRule::prepare)は、探索を始めるときにsolverが行う。
    DfpnSolver(const DeclarationRule& rule, usize table_bytes, const SolverOptions& options = {});

    // 設定を変える。絞り込みは置換表のキーに混ぜてあるので、置換表を消す必要はない。
    void                 set_options(const SolverOptions& o) { options = o; }
    const SolverOptions& get_options() const { return options; }

    // 実戦の棋譜に現れた局面と回数を設定する。3回以上現れた局面に入る手は、反証になる(仕様書7章)。
    // ルート局面が変わるたびに、棋譜の全局面を渡すこと。
    // 棋譜の条件は置換表のキーに混ぜてあるので、置換表を消す必要はない。
    void set_history(const History& history);

    void clear() { table.clear(); }

    // 残り手数d以内で、命題が成り立つか。rootは宣言側の手番、dは0以上の偶数であること。
    SearchResult search(Position& root, Mode mode, int d, const SearchLimits& limits);

    // d = 0, 2, 4, … , d_max の順に探索し、証明できる最小のdを求める(仕様書5章)。
    // 途中のdが不明なら、そこで打ち切って不明を返す。
    SearchResult search_shortest(Position& root, Mode mode, int d_max, const SearchLimits& limits);

    // search()で証明できた局面の証明木を取り出す。
    // 置換表から失われた部分は探索し直す。上限に達して完成しなかったら、falseを返す。
    // 各局面では証明できた最小のdを使うので、証明木の経路に同じ局面が2回現れることはない。
    bool extract_proof(Position& root, Mode mode, int d, Proof& proof, const SearchLimits& limits);

    const TranspositionTable& transposition_table() const { return table; }

   private:
    // 1手進めた局面の値
    struct Evaluation {
        Numbers n;
        int     shortage = 0;  // 宣言側の不足分の重み付き和
    };
    struct Child: Evaluation {
        Move move;
    };

    void       begin(Position& root, Mode m, int d, const SearchLimits& l);
    Numbers    solve(Position& pos, int d);
    Numbers    visit(Position& pos, int d, Numbers limit);
    Numbers    search_two_plies(Position& pos);
    bool       proven_after_any_reply(Position& pos);
    Evaluation evaluate(const Position& pos, int d) const;
    Numbers    without_moves(bool or_node) const;
    bool       pruned_by_bound(const Shortage& s, int own_moves_left) const;
    bool       allowed(const Position& pos, Move m) const;
    HASH_KEY   table_key(const Position& pos) const { return pos.key() ^ context; }
    bool       enters_repetition(const Position& pos) const;
    bool       out_of_budget();
    bool       extract(Position& pos, int d, Proof& proof);

    const DeclarationRule& rule;
    TranspositionTable     table;
    SolverOptions          options;

    // 棋譜に3回以上現れた局面と、それを表す値
    std::vector<HASH_KEY> repeated;
    HASH_KEY              historyKey;

    // 探索1回ごとの状態
    Color        us;       // 宣言側
    Mode         mode;
    HASH_KEY     context;  // 置換表のキーに混ぜる値。宣言側・棋譜の条件・絞り込みを表す
    SearchLimits limits;
    u64          nodeCount = 0;
    u64          checks    = 0;  // 上限を調べた回数
    TimePoint    startTime = 0;
    bool         aborted   = false;
    std::vector<std::vector<Child>> children;    // [残り手数]。未解決の子だけを持つ
    std::vector<Number>             moveCounts;  // [残り手数]。いま調べている手順の上にある節の、手の数
};

}  // namespace YaneuraOu::Nyugyoku

#endif  // NYUGYOKU_DFPN_H_INCLUDED
