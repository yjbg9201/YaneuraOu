#include "ref_search.h"

// やねうら王のヘッダーを読み込まないこと。(理由はref_shogi.hを参照)

namespace RefShogi {

void SearchCounters::add(const SearchCounters& o) {
    or_nodes += o.or_nodes;
    and_nodes += o.and_nodes;
    declared += o.declared;
    opponent_declared += o.opponent_declared;
    checkmates += o.checkmates;
    stalemates += o.stalemates;
    own_no_moves += o.own_no_moves;
    repetitions += o.repetitions;
    declared_without_moves += o.declared_without_moves;
}

namespace {

// 王手されていない手番側に、合法手が1つもないか
bool has_no_legal_move(const Board& b) {
    // 金・銀・角・飛はどの空き升にも打てるので、持っていれば必ず合法手がある。
    // (王手されていないことが前提。全81升が埋まることは駒数から起こらない)
    for (int kind : {KI, GI, KA, HI})
        if (b.hand[b.turn][kind] > 0)
            return false;
    return legal_moves(b).empty();
}

}  // namespace

bool passes_filter(const Board& b, const Move& m, Filter filter) {
    if (filter == Filter::None || in_camp(b.turn, m.to_row))
        return true;
    if (filter == Filter::CampTo)
        return false;
    const bool capture = b.sq[m.to_row][m.to_col] != 0;
    const bool king    = m.kind == OU;
    const bool evasion = in_check(b, b.turn);
    return capture || king || evasion;
}

// 実戦の棋譜ですでに3回現れた局面に入ったか(仕様書7章)
bool ReferenceSearch::enters_repetition(const Board& b) {
    if (cfg.history == nullptr)
        return false;
    const auto it = cfg.history->find(to_sfen(b));
    if (it == cfg.history->end() || it->second < 3)
        return false;
    ++cnt.repetitions;
    return true;
}

bool ReferenceSearch::out_of_budget() {
    if (cfg.node_limit != 0 && cnt.or_nodes + cnt.and_nodes > cfg.node_limit)
        isAborted = true;
    return isAborted;
}

// 宣言側の手番。1手でも証明できれば証明。
bool ReferenceSearch::or_node(const Board& b, int d) {
    ++cnt.or_nodes;

    // 宣言条件を満たす → 証明
    if (can_declare(b, us, cfg.needs))
    {
        ++cnt.declared;
        if (has_no_legal_move(b))
            ++cnt.declared_without_moves;
        return true;
    }

    // d = 0 で宣言条件は不成立 → 反証
    if (d == 0 || out_of_budget())
        return false;

    const std::vector<Move> moves = legal_moves(b);

    // 宣言側の合法手がない → 反証
    if (moves.empty())
    {
        ++cnt.own_no_moves;
        return false;
    }

    bool proven = false;
    for (const Move& m : moves)
    {
        if (!passes_filter(b, m, cfg.filter))
            continue;
        const Board child = apply(b, m);
        if (!enters_repetition(child) && and_node(child, d - 1))
        {
            proven = true;
            if (!cfg.exhaustive)
                break;
        }
        if (isAborted)
            break;
    }
    return proven;
}

// 相手側の手番。全合法手に対して証明できれば証明。
bool ReferenceSearch::and_node(const Board& b, int d) {
    ++cnt.and_nodes;

    const std::vector<Move> moves = legal_moves(b);

    // 相手側が宣言条件を満たす → 反証
    if (can_declare(b, opponent(us), cfg.needs))
    {
        ++cnt.opponent_declared;
        if (moves.empty())
            ++cnt.declared_without_moves;
        return false;
    }

    // 相手側の合法手がない → 厳格モードは反証、通常モードは証明
    if (moves.empty())
    {
        ++(in_check(b, b.turn) ? cnt.checkmates : cnt.stalemates);
        return cfg.mode == Mode::Normal;
    }

    bool proven = true;
    for (const Move& m : moves)
    {
        const Board child = apply(b, m);
        if (enters_repetition(child) || !or_node(child, d - 1))
        {
            proven = false;
            if (!cfg.exhaustive)
                break;
        }
    }
    return proven;
}

std::vector<Move> ReferenceSearch::proving_moves(const Board& root, int d) {
    std::vector<Move> result;
    if (d <= 0)
        return result;
    for (const Move& m : legal_moves(root))
    {
        if (!passes_filter(root, m, cfg.filter))
            continue;
        const Board child = apply(root, m);
        if (!enters_repetition(child) && and_node(child, d - 1))
            result.push_back(m);
    }
    return result;
}

}  // namespace RefShogi
