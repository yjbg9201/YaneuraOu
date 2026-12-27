#ifndef NYUGYOKU_PLAYER_H_INCLUDED
#define NYUGYOKU_PLAYER_H_INCLUDED

#include <atomic>
#include <limits>
#include <string>

#include "../../../position.h"
#include "../../../types.h"
#include "declaration_rule.h"
#include "dfpn.h"
#include "entry_condition.h"
#include "proposition.h"

// ============================================================
//  対局での、1手ごとの判断(仕様書5章「探索の流れ」)
//
//  1. 今すぐ宣言できるなら宣言する
//  2. 入口判定を満たさなければ、通常エンジンに任せる
//  3. 厳格モードで証明できれば、その手を採用する
//  4. 通常モードで証明できれば、方針Aなら採用し、方針Bなら採用しない
//  5. どちらも証明できなければ、通常エンジンに任せる
//
//  通常エンジンとのやり取りは、ここには含めない。任せるべきときはSource::Engineを返す。
// ============================================================

namespace YaneuraOu::Nyugyoku {

// 通常モードの証明が得られたときの方針
enum class Policy {
    A,  // 証明した手を採用し、詰みも受け入れる
    B,  // 採用せず、宣言を狙い続ける(宣言を狙うエンジンがあれば、それを使う。seek.h)
};

// 採用した手の出所(仕様書11章)
enum class Source {
    Declare,      // 今すぐ宣言
    Strict,       // 厳格モードの証明
    Normal,       // 通常モードの証明
    SavedStrict,  // 保存した証明木(厳格モード)の続き
    SavedNormal,  // 保存した証明木(通常モード)の続き
    Engine,       // 通常エンジンに任せる
};

struct PlayerOptions {
    int    max_depth      = 8;          // 残り手数dの上限(2以上の偶数)
    Policy policy         = Policy::A;
    int    strict_percent = 70;         // ソルバに使う時間のうち、厳格モードに割り当てる割合。残りは通常モード(仕様書12章)
    int    filter_from    = 8;          // dがこれ以上なら、先にcamp_to_plusで探し、証明できなければ絞り込みなしで調べ直す
    u64    extract_ms     = 500;        // 証明木の取り出しにかけてよい時間
    bool   skip_unused    = false;      // 方針Bのとき、採用しない通常モードの探索を省く(記録にも残らない)
    SolverOptions solver;               // 絞り込み(filter)は、上のfilter_fromに従って切り替えるので使わない
};

// 1つのモードを、d = 2, 4, 6, … と順に調べた結果
struct ModeReport {
    bool    searched     = false;
    Verdict verdict      = Verdict::Unknown;
    int     d            = 0;             // 証明 : 証明できた最小のd , 反証 : 調べ切った最大のd , 不明 : 調べ切れなかったd
    Filter  filter       = Filter::None;  // 証明に使った絞り込み。(絞り込みで得た証明は、絞り込みなしでも正しい)
    Move    move         = Move::none();  // 証明できたときの最初の一手
    u64     nodes        = 0;
    u64     milliseconds = 0;
};

struct Decision {
    Source     source = Source::Engine;
    Move       move   = Move::none();  // 宣言ならMove::win()、通常エンジンに任せるならMove::none()
    int        d      = 0;             // 採用した証明の残り手数
    bool       entered     = false;    // 入口判定を満たした(保存した証明木の続きにいる場合を含む)
    bool       proof_saved = false;    // 採用した手の証明木を保存できた
    bool       conflict    = false;    // 保存した証明木があるのに反証された。起こらないはずで、起きたら誤りがある
    ModeReport strict, normal;
};

class DeclarationPlayer {
   public:
    // rule, entry : playerより長く生存すること
    DeclarationPlayer(const DeclarationRule& rule, const EntryCondition& entry, usize table_bytes);

    void                 set_options(const PlayerOptions& o) { options = o; }
    const PlayerOptions& get_options() const { return options; }

    // 対局の始まり。保存した証明木と置換表を消す。
    void new_game();


    // rootの手番側の手を決める。
    //  history      : 棋譜の全局面と、その回数(rootを含む)
    //  milliseconds : ソルバに使ってよい時間の合計。0なら無制限
    //  depth_limit  : max_depthとは別の、残り手数dの上限。最大手数で引き分けになる規定があるとき、
    //                 規定の手数までに終わらない証明は成り立たないので、残りの手数を渡して探さないようにする
    //  stop         : trueになったら、すぐに打ち切る
    Decision decide(Position& root, const History& history, u64 milliseconds,
                    int depth_limit = std::numeric_limits<int>::max(), const std::atomic<bool>* stop = nullptr);

    // 保存した証明木。(読み筋の表示と検査に使う)
    const Proof& saved_proof() const { return saved; }
    Mode         saved_mode() const { return savedMode; }
    // 証明木を外から渡す。(検査で、証明木だけを頼りに指し継ぐ状況を作るために使う)
    void set_saved_proof(const Proof& proof, Mode mode) {
        saved     = proof;
        savedMode = mode;
    }

   private:
    ModeReport search_mode(Position& root, Mode mode, int d_limit, u64 milliseconds, const std::atomic<bool>* stop);
    void       adopt(Position& root, Mode mode, const ModeReport& report, Decision& decision);
    bool       follow_saved(Position& root, Mode mode, Decision& decision);

    const DeclarationRule& rule;
    const EntryCondition&  entry;
    DfpnSolver             solver;
    PlayerOptions          options;

    // 最後に採用した証明の証明木。次の手番の再探索が時間切れになったら、この続きを指す(仕様書5章)
    Proof saved;
    Mode  savedMode = Mode::Strict;
};

}  // namespace YaneuraOu::Nyugyoku

#endif  // NYUGYOKU_PLAYER_H_INCLUDED
