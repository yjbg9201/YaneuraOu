#include "../../../config.h"

#if defined(USER_ENGINE)

#include "position_search.h"

#include <algorithm>

#include "../../../movegen.h"

namespace YaneuraOu::Nyugyoku {

bool spec_declaration(const Position& pos, const RefShogi::DeclarationNeeds& needs) {
    const Color us = pos.side_to_move();

    // 2. 玉に王手がかかっていない
    if (pos.checkers())
        return false;

    bool king_in_camp = false;
    int  pieces       = 0;
    int  points       = 0;

    for (File f = FILE_1; f <= FILE_9; ++f)
        for (int i = 0; i < 3; ++i)
        {
            // 敵陣 : 先手なら一段目～三段目、後手なら九段目～七段目
            const Rank  r  = us == BLACK ? Rank(RANK_1 + i) : Rank(RANK_9 - i);
            const Piece pc = pos.piece_on(f | r);
            if (pc == NO_PIECE || color_of(pc) != us)
                continue;
            switch (type_of(pc))
            {
            case KING   : king_in_camp = true; break;
            case BISHOP :
            case ROOK   :
            case HORSE  :
            case DRAGON : ++pieces; points += 5; break;
            default     : ++pieces; points += 1; break;
            }
        }

    const Hand h = pos.hand_of(us);
    points += hand_count(h, PAWN) + hand_count(h, LANCE) + hand_count(h, KNIGHT) + hand_count(h, SILVER)
            + hand_count(h, GOLD);
    points += 5 * (hand_count(h, BISHOP) + hand_count(h, ROOK));

    return king_in_camp                                    // 1. 玉が敵陣にいる
        && pieces >= needs.pieces                          // 3. 玉を除いて10枚以上が敵陣にある
        && points >= needs.points[us == BLACK ? 0 : 1];    // 4. 先手28点以上、後手27点以上
}

bool PositionReferenceSearch::declared(const Position& pos) {
    const bool by_spec = spec_declaration(pos);
    if (by_spec != rule.satisfied(pos))
        ++mismatchCount;
    return by_spec;
}

// 実戦の棋譜ですでに3回現れた局面に入ったか(仕様書7章)
// Position::is_repetition()は32手前までしか遡らず、copy_from()も古い履歴を捨てるので使わない。
bool PositionReferenceSearch::enters_repetition(const Position& pos) const {
    if (history == nullptr)
        return false;
    const auto it = history->find(pos.sfen(-1));
    return it != history->end() && it->second >= 3;
}

bool PositionReferenceSearch::out_of_budget() {
    if (nodeLimit != 0 && nodeCount > nodeLimit)
        isAborted = true;
    return isAborted;
}

// 絞り込みから外れる手か。宣言側の手番でだけ使う。
// (ソルバのDfpnSolver::allowed()と、完全独立版のpasses_filter()とは別に書いてある)
bool PositionReferenceSearch::skipped(const Position& pos, Move m) const {
    const Rank r       = rank_of(m.to_sq());
    const bool to_camp = us == BLACK ? r <= RANK_3 : r >= RANK_7;
    if (filter == Filter::None || to_camp)
        return false;
    if (filter == Filter::CampToPlus && (pos.capture(m) || type_of(pos.moved_piece(m)) == KING || pos.checkers()))
        return false;
    return true;
}

// 宣言側の手番。終端の扱いは仕様書4章の表のとおりで、宣言条件を合法手の有無より先に判定する。
bool PositionReferenceSearch::or_node(Position& pos, int d) {
    ++nodeCount;
    if (declared(pos))
        return true;
    if (d == 0 || out_of_budget())
        return false;

    // 合法手がなければ、1手も証明できないので反証になる。
    for (Move m : MoveList<LEGAL_ALL>(pos))
    {
        if (skipped(pos, m))
            continue;
        pos.do_move(m);
        const bool ok = !enters_repetition(pos) && and_node(pos, d - 1);
        pos.undo_move(m);
        if (ok)
            return true;
        if (isAborted)
            return false;
    }
    return false;
}

// 相手側の手番。終端の扱いは仕様書4章の表のとおりで、宣言条件を合法手の有無より先に判定する。
bool PositionReferenceSearch::and_node(Position& pos, int d) {
    ++nodeCount;
    if (declared(pos))
        return false;

    const MoveList<LEGAL_ALL> moves(pos);
    if (moves.size() == 0)
        return mode == RefShogi::Mode::Normal;

    for (Move m : moves)
    {
        pos.do_move(m);
        const bool ok = !enters_repetition(pos) && or_node(pos, d - 1);
        pos.undo_move(m);
        if (!ok)
            return false;
    }
    return true;
}

std::vector<std::string> PositionReferenceSearch::proving_moves(Position& pos, int d) {
    std::vector<std::string> result;
    if (d <= 0)
        return result;
    for (Move m : MoveList<LEGAL_ALL>(pos))
    {
        if (skipped(pos, m))
            continue;
        pos.do_move(m);
        if (!enters_repetition(pos) && and_node(pos, d - 1))
            result.push_back(to_usi_string(m));
        pos.undo_move(m);
    }
    std::sort(result.begin(), result.end());
    return result;
}

}  // namespace YaneuraOu::Nyugyoku

#endif  // defined(USER_ENGINE)
