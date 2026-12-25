#include "proof_check.h"

#include <unordered_set>

// やねうら王のヘッダーを読み込まないこと。(理由はproof_check.hを参照)

namespace RefShogi {

using YaneuraOu::Nyugyoku::History;
using YaneuraOu::Nyugyoku::Mode;
using YaneuraOu::Nyugyoku::Proof;

namespace {

class Checker {
   public:
    Checker(Side declarer, Mode mode_, const Proof& proof_, const DeclarationNeeds& needs_, const History* history_) :
        us(declarer), mode(mode_), proof(proof_), needs(needs_), history(history_) {}

    // 宣言側の手番。残り手数d以内に終わることを確かめる。
    bool or_node(const Board& b, int d) {
        if (can_declare(b, us, needs))
        {
            ++result.declared;
            return true;
        }
        const std::string sfen = to_sfen(b);
        const auto        step = proof.find(sfen);
        if (step == proof.end())
            return fail("宣言できず、続きの手もない局面", sfen);
        if (step->second.d > d || step->second.d < 2 || step->second.d % 2 != 0)
            return fail("残り手数が合わない(許容 " + std::to_string(d) + " , 記録 " + std::to_string(step->second.d) + ")", sfen);

        // この局面から先は、記録された手と残り手数だけで決まる。一度確かめれば十分である。
        if (!verified.insert(sfen).second)
            return true;
        ++result.or_nodes;

        for (const Move& m : legal_moves(b))
            if (to_usi(m) == step->second.move)
                return and_node(apply(b, m), step->second.d - 1);
        return fail("合法手でない手 " + step->second.move, sfen);
    }

    ProofCheck result;

   private:
    // 相手側の手番。どの応手にも続きがあることを確かめる。
    bool and_node(const Board& b, int d) {
        if (repeated(b))
            return fail("棋譜に3回現れた局面に入る", to_sfen(b));
        if (can_declare(b, opponent(us), needs))
            return fail("相手が先に宣言できる", to_sfen(b));

        const auto replies = legal_moves(b);
        if (replies.empty())
        {
            if (mode == Mode::Strict)
                return fail("厳格モードなのに、相手の合法手がなくて終わる", to_sfen(b));
            ++result.mates;
            return true;
        }
        for (const Move& m : replies)
        {
            const Board child = apply(b, m);
            ++result.replies;
            if (repeated(child))
                return fail("棋譜に3回現れた局面に入る", to_sfen(child));
            if (!or_node(child, d - 1))
                return false;
        }
        return true;
    }

    bool repeated(const Board& b) const {
        if (history == nullptr)
            return false;
        const auto it = history->find(to_sfen(b));
        return it != history->end() && it->second >= 3;
    }

    bool fail(const std::string& what, const std::string& sfen) {
        result.error = what + " : " + sfen;
        return false;
    }

    Side                            us;
    Mode                            mode;
    const Proof&                    proof;
    const DeclarationNeeds&         needs;
    const History*                  history;
    std::unordered_set<std::string> verified;
};

}  // namespace

ProofCheck check_proof(const Board& root, Mode mode, int d, const Proof& proof, const DeclarationNeeds& needs,
                       const History* history) {
    Checker checker(root.turn, mode, proof, needs, history);
    checker.result.ok = checker.or_node(root, d);
    return checker.result;
}

std::vector<std::string> longest_line(Board b, const YaneuraOu::Nyugyoku::Proof& proof) {
    const Side               us = b.turn;
    std::vector<std::string> line;
    for (auto step = proof.find(to_sfen(b)); step != proof.end(); step = proof.find(to_sfen(b)))
    {
        line.push_back(step->second.move);
        for (const Move& m : legal_moves(b))
            if (to_usi(m) == step->second.move)
            {
                b = apply(b, m);
                break;
            }
        // 残り手数が最も多く残る応手を選ぶ。証明木にない局面は、すぐに宣言できる局面である
        const std::vector<Move> replies = legal_moves(b);
        const Move*             longest = nullptr;
        int                     d       = -1;
        for (const Move& m : replies)
        {
            const auto next = proof.find(to_sfen(apply(b, m)));
            const int  left = next == proof.end() ? 0 : next->second.d;
            if (left > d)
            {
                d       = left;
                longest = &m;
            }
        }
        if (longest == nullptr)
            return line;  // 詰み
        line.push_back(to_usi(*longest));
        b = apply(b, *longest);
    }
    if (can_declare(b, us))
        line.push_back("win");
    return line;
}

}  // namespace RefShogi
