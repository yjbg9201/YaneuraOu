#ifndef NYUGYOKU_PROOF_CHECK_H_INCLUDED
#define NYUGYOKU_PROOF_CHECK_H_INCLUDED

#include <cstdint>
#include <string>
#include <vector>

#include "proposition.h"
#include "ref_shogi.h"

// ============================================================
//  証明木の検査器(仕様書10章の6)
//
//  ソルバが出した証明を、ソルバともやねうら王とも別の実装(ref_shogi)だけで確かめる。
//  やねうら王のヘッダーを読み込まないこと。
// ============================================================

namespace RefShogi {

struct ProofCheck {
    bool          ok = false;
    std::string   error;          // 最初に見つけた誤り
    std::uint64_t or_nodes  = 0;  // 手を指したORノード
    std::uint64_t replies   = 0;  // 調べた相手の応手
    std::uint64_t declared  = 0;  // 宣言で終わる末端
    std::uint64_t mates     = 0;  // 相手の合法手がなくて終わる末端(通常モードだけ)
};

// rootで手番側が、残り手数d以内に命題を成り立たせられることを、proofが示しているか。
// 次をすべて確かめる。
//  - ORノードの手が合法手である
//  - ANDノードで、相手の全合法手に続きがある
//  - 末端が、宣言条件の成立(厳格・通常)か、相手の合法手なし(通常だけ)である
//  - 相手が先に宣言できる局面や、棋譜に3回現れた局面を通らない
//  - 残り手数がdから始まり、1往復ごとに2以上減る。したがって、経路に同じ局面が2回現れない
ProofCheck check_proof(const Board& root, YaneuraOu::Nyugyoku::Mode mode, int d, const YaneuraOu::Nyugyoku::Proof& proof,
                       const DeclarationNeeds& needs = {}, const YaneuraOu::Nyugyoku::History* history = nullptr);

// 証明木から、相手が最も長く粘る手順を取り出す。宣言で終わるなら、最後に"win"を付ける。(詰みで終わるなら付けない)
std::vector<std::string> longest_line(Board b, const YaneuraOu::Nyugyoku::Proof& proof);

}  // namespace RefShogi

#endif  // NYUGYOKU_PROOF_CHECK_H_INCLUDED
