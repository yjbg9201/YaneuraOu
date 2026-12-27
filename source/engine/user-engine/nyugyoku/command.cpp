#include "../../../config.h"

#if defined(USER_ENGINE)

#include "command.h"

#include "mutants.h"
#include "solve_command.h"
#include "solver_args.h"
#include "stage1_tests.h"
#include "stage2_truth.h"
#include "stage3_tests.h"
#include "stage4_compare.h"
#include "stage4_tests.h"
#include "stage5_tests.h"
#include "stage6_tests.h"
#include "test_util.h"

namespace YaneuraOu::Nyugyoku {

namespace {

struct Command {
    const char* name;
    const char* help;
    bool (*run)(const Args&);
};

const Command Commands[] = {
  {"perft", "perftの既知値との照合 [depth=6]", test_perft},
  {"crosscheck", "独立実装との照合 [in=局面.tsv] [playouts=2] [plies=60] [threads=4] [seed=1]", test_crosscheck},
  {"declaration", "宣言条件の単体テスト", test_declaration},
  {"declaration_random", "ランダム局面での宣言判定の照合 [n=200000] [threads=4] [seed=1]", test_declaration_random},
  {"handmade", "手作り局面の期待値と参照実装の照合 in=handmade.tsv [verbose=1] [threads=4]", test_handmade},
  {"repetition", "棋譜にある千日手の扱いの単体テスト", test_repetition},
  {"symmetry", "先後反転・左右反転で結果が変わらないことの検査 in=局面.tsv [threads=4]", test_symmetry},
  {"truth",
   "正解データの作成 in=局面.tsv [out=正解.jsonl] [d4_nodes=0] [d6_nodes=0] [d4_independent_nodes=0] [d6_independent_nodes=0] [threads=4]",
   make_truth},
  {"solve", "1局面を解く [by=dfpn|reference] [d=6] [nodes=上限] [ms=上限] [proof=証明木の出力先] [ソルバの設定] <SFEN>", solve_one},
  {"mutants", "局面集がどの誤りを検出できるかを測る in=局面.tsv [ids=番号の先頭の文字] [d4_nodes=0] [only=変異名] [threads=4]", measure_mutants},
  {"find",
   "ランダム局面を集める out=局面.tsv what=any|proven|split|変異名 [d=2] [n=10000] [want=100] [king_outside=0] [in_check=0] [few_moves=0] [seed=1]",
   find_positions},
  {"table", "置換表の流用規則の単体テスト", test_transposition},
  {"proof_check", "証明木の検査器が、誤った証明を拒否することの単体テスト", test_proof_check},
  {"limits", "上限と停止の指示の単体テスト", test_limits},
  {"dfpn",
   "ソルバと正解データの照合、証明木の検査 in=truth.jsonl [dmax=4] [order=cold|warm|reverse] [ids=番号の先頭の文字] [step=1] [offset=0] [d6_nodes=20000000] [tt_mb=64] [threads=4] [ソルバの設定]",
   test_dfpn_truth},
  {"dfpn_conditions", "ソルバの、誤りが出やすい状況の検査 in=truth.jsonl [ids=] [step=4] [offset=0] [threads=4] [ソルバの設定]", test_dfpn_conditions},
  {"shortage", "下限による枝刈りの根拠の検査 [in=局面.tsv] [n=100000] [threads=4] [seed=1]", test_shortage},
  {"options", "設定の全組み合わせと正解データの照合 in=truth.jsonl [ids=] [step=16] [offset=0] [dmax=4] [nodes=200000] [threads=4]", test_options},
  {"filters", "絞り込みの検査と見逃し率 in=truth.jsonl [ids=] [step=4] [offset=0] [ref_nodes=20000000] [independent_nodes=100000] [threads=4]",
   test_filters},
  {"compare",
   "設定ごとの性能比較 in=局面.tsv compare=steps|methods|filters [d=6] [shortest=0|1] [nodes=2000000] [ms=0] [ids=番号の先頭の文字] [step=1] [offset=0] [tt_mb=64] [threads=4]",
   compare_options},
  {"depth", "制限時間ごとに、どの残り手数まで調べ切れるかを測る in=局面.tsv [dmax=10] [ms=10000] [ids=番号の先頭の文字] [step=1] [offset=0] [tt_mb=256] [threads=4]",
   measure_depth},
  {"flow", "対局での、場面ごとの判断の検査 in=truth.jsonl [deep=deep.tsv] [step=4] [threads=4]", test_flow},
  {"playout",
   "証明した勝ちを、最後まで実現できることの検査 in=truth.jsonl [deep=deep.tsv] [ids=] [step=4] [offset=0] [repeats=2] [first_ms=4000] [paths=0|1] [threads=4]",
   test_playout},
  {"seek", "詰みより宣言を選ぶ判断の検査", test_seek},
};

}  // namespace

void user_command(std::istringstream& is) {
    std::string name;
    is >> name;
    const Args args(is);
    for (const auto& c : Commands)
        if (name == c.name)
        {
            const auto start = now();
            const bool ok    = c.run(args);
            sync_cout << (ok ? "OK " : "ERROR ") << name << " (" << (now() - start) << " ms)" << sync_endl;
            return;
        }
    sync_cout << "使い方: user <サブコマンド> [key=value …]" << sync_endl;
    for (const auto& c : Commands)
        sync_cout << "  " << c.name << " : " << c.help << sync_endl;
    sync_cout << "ソルバの設定: " << SolverOptionsHelp << sync_endl;
}

}  // namespace YaneuraOu::Nyugyoku

#endif  // defined(USER_ENGINE)
