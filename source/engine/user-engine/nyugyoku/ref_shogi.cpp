#include "ref_shogi.h"

#include <cstdlib>

// やねうら王のヘッダーを読み込まないこと。(理由はref_shogi.hを参照)

namespace RefShogi {

namespace {

// USI形式の駒文字。添字はKind(成駒を除く)。
constexpr char KindChar[] = {' ', 'P', 'L', 'N', 'S', 'G', 'B', 'R', 'K'};

int kind_of_char(char upper) {
    for (int k = FU; k <= OU; ++k)
        if (KindChar[k] == upper)
            return k;
    return NONE;
}

// 駒の総数。添字はKind(成駒は元の駒種に数える)。
constexpr int FullSet[] = {0, 18, 4, 4, 4, 4, 2, 2, 2};

Side side_of(int piece) { return piece > 0 ? SENTE : GOTE; }

// 移動先に置いたとき、二度と動けなくなる駒か
bool is_dead_end(Side side, int kind, int row) {
    const int from_edge = side == SENTE ? row : 8 - row;  // 相手側の端の段からの距離
    if (kind == FU || kind == KY)
        return from_edge == 0;
    if (kind == KE)
        return from_edge <= 1;
    return false;
}

bool has_unpromoted_pawn(const Board& b, Side side, int col) {
    const int pawn = side == SENTE ? FU : -FU;
    for (int row = 0; row < 9; ++row)
        if (b.sq[row][col] == pawn)
            return true;
    return false;
}

// 2升の間(両端を含まない)がすべて空いているか。2升は縦・横・斜めの直線上にあること。
bool path_is_clear(const Board& b, int row, int col, int to_row, int to_col) {
    const int dr = (to_row > row) - (to_row < row);
    const int dc = (to_col > col) - (to_col < col);
    for (int r = row + dr, c = col + dc; r != to_row || c != to_col; r += dr, c += dc)
        if (b.sq[r][c] != 0)
            return false;
    return true;
}

// 駒の動きだけを満たす手。王手放置・二歩・打ち歩詰めは、まだ含んでいる。
std::vector<Move> candidate_moves(const Board& b) {
    std::vector<Move> moves;
    const Side        us = b.turn;

    // 盤上の駒を動かす手
    for (int row = 0; row < 9; ++row)
        for (int col = 0; col < 9; ++col)
        {
            const int piece = b.sq[row][col];
            if (piece == 0 || side_of(piece) != us)
                continue;
            const int kind = std::abs(piece);

            for (int to_row = 0; to_row < 9; ++to_row)
                for (int to_col = 0; to_col < 9; ++to_col)
                {
                    const int target = b.sq[to_row][to_col];
                    if (target != 0 && side_of(target) == us)
                        continue;
                    if (!attacks(b, row, col, to_row, to_col))
                        continue;

                    Move m;
                    m.from_row = (signed char) row;
                    m.from_col = (signed char) col;
                    m.to_row   = (signed char) to_row;
                    m.to_col   = (signed char) to_col;
                    m.kind     = (signed char) kind;

                    // 成り : 移動元か移動先が敵陣
                    if (can_promote_kind(kind) && (in_camp(us, row) || in_camp(us, to_row)))
                    {
                        m.promote = true;
                        moves.push_back(m);
                    }
                    // 不成 : 行き所のない駒にならない限り、すべて指せる
                    if (!is_dead_end(us, kind, to_row))
                    {
                        m.promote = false;
                        moves.push_back(m);
                    }
                }
        }

    // 持ち駒を打つ手
    for (int kind = FU; kind <= HI; ++kind)
    {
        if (b.hand[us][kind] == 0)
            continue;
        for (int row = 0; row < 9; ++row)
            for (int col = 0; col < 9; ++col)
            {
                if (b.sq[row][col] != 0 || is_dead_end(us, kind, row))
                    continue;
                Move m;
                m.to_row = (signed char) row;
                m.to_col = (signed char) col;
                m.kind   = (signed char) kind;
                moves.push_back(m);
            }
    }
    return moves;
}

// 手番側が王手されていて、どう指しても王手を解消できないか。
// 応手の打ち歩詰めは考えなくてよい。この関数は歩を打った王手(隣接した王手)にだけ使い、
// 隣接した王手は駒を打っても防げないためである。
bool cannot_escape_check(const Board& b) {
    if (!in_check(b, b.turn))
        return false;
    for (const Move& m : candidate_moves(b))
        if (!in_check(apply(b, m), b.turn))
            return false;
    return true;
}

bool is_legal(const Board& b, const Move& m) {
    const Side us = b.turn;

    // 二歩
    if (m.is_drop() && m.kind == FU && has_unpromoted_pawn(b, us, m.to_col))
        return false;

    const Board after = apply(b, m);

    // 指したあと、自玉に王手が残ってはならない
    if (in_check(after, us))
        return false;

    // 打ち歩詰め
    if (m.is_drop() && m.kind == FU && cannot_escape_check(after))
        return false;

    return true;
}

}  // namespace

// ------------------------------------------------------------
//  局面の入出力
// ------------------------------------------------------------

bool parse_sfen(const std::string& sfen, Board& out, std::string& err) {
    Board b;

    std::size_t i   = 0;
    int         row = 0, col = 0;
    bool        promoted = false;

    for (; i < sfen.size() && sfen[i] != ' '; ++i)
    {
        const char ch = sfen[i];
        if (ch == '/')
        {
            if (col != 9 || row >= 8 || promoted)
            {
                err = "段の区切りが不正";
                return false;
            }
            ++row;
            col = 0;
        }
        else if (ch >= '1' && ch <= '9')
        {
            col += ch - '0';
            if (col > 9 || promoted)
            {
                err = "空き升の数が不正";
                return false;
            }
        }
        else if (ch == '+')
        {
            if (promoted)
            {
                err = "成りの指定が重複";
                return false;
            }
            promoted = true;
        }
        else
        {
            const bool lower = ch >= 'a' && ch <= 'z';
            int        kind  = kind_of_char(lower ? char(ch - 'a' + 'A') : ch);
            if (kind == NONE || col > 8 || (promoted && !can_promote_kind(kind)))
            {
                err = "駒の指定が不正";
                return false;
            }
            if (promoted)
                kind += 8;
            b.sq[row][col++] = (signed char) (lower ? -kind : kind);
            promoted         = false;
        }
    }
    if (row != 8 || col != 9 || promoted)
    {
        err = "盤面が81升になっていない";
        return false;
    }

    // 手番
    if (i + 2 >= sfen.size() || (sfen[i + 1] != 'b' && sfen[i + 1] != 'w') || sfen[i + 2] != ' ')
    {
        err = "手番の指定が不正";
        return false;
    }
    b.turn = sfen[i + 1] == 'b' ? SENTE : GOTE;
    i += 3;

    // 持ち駒
    if (i >= sfen.size())
    {
        err = "持ち駒の指定がない";
        return false;
    }
    if (sfen[i] != '-')
    {
        int count = 0;
        for (; i < sfen.size() && sfen[i] != ' '; ++i)
        {
            const char ch = sfen[i];
            if (ch >= '0' && ch <= '9')
            {
                count = count * 10 + (ch - '0');
                continue;
            }
            const bool lower = ch >= 'a' && ch <= 'z';
            const int  kind  = kind_of_char(lower ? char(ch - 'a' + 'A') : ch);
            if (kind == NONE || kind == OU || count > 18)
            {
                err = "持ち駒の指定が不正";
                return false;
            }
            b.hand[lower ? GOTE : SENTE][kind] += (signed char) (count == 0 ? 1 : count);
            count = 0;
        }
    }

    out = b;
    return true;
}

std::string to_sfen(const Board& b) {
    std::string s;
    for (int row = 0; row < 9; ++row)
    {
        int empty = 0;
        for (int col = 0; col < 9; ++col)
        {
            const int piece = b.sq[row][col];
            if (piece == 0)
            {
                ++empty;
                continue;
            }
            if (empty)
                s += char('0' + empty);
            empty          = 0;
            const int kind = std::abs(piece);
            if (kind > OU)
                s += '+';
            const char ch = KindChar[unpromoted(kind)];
            s += piece > 0 ? ch : char(ch - 'A' + 'a');
        }
        if (empty)
            s += char('0' + empty);
        if (row != 8)
            s += '/';
    }
    s += b.turn == SENTE ? " b " : " w ";

    bool any = false;
    for (int side = SENTE; side <= GOTE; ++side)
        for (int kind : {HI, KA, KI, GI, KE, KY, FU})
        {
            const int n = b.hand[side][kind];
            if (n == 0)
                continue;
            any = true;
            if (n > 1)
                s += std::to_string(n);
            s += side == SENTE ? KindChar[kind] : char(KindChar[kind] - 'A' + 'a');
        }
    if (!any)
        s += '-';
    return s;
}

std::string to_usi(const Move& m) {
    std::string s;
    if (m.is_drop())
    {
        s += KindChar[int(m.kind)];
        s += '*';
    }
    else
    {
        s += char('9' - m.from_col);
        s += char('a' + m.from_row);
    }
    s += char('9' - m.to_col);
    s += char('a' + m.to_row);
    if (m.promote)
        s += '+';
    return s;
}

std::string validate(const Board& b) {
    int count[9] = {};
    int kings[2] = {};

    for (int row = 0; row < 9; ++row)
        for (int col = 0; col < 9; ++col)
        {
            const int piece = b.sq[row][col];
            if (piece == 0)
                continue;
            const int  kind = std::abs(piece);
            const Side side = side_of(piece);
            ++count[unpromoted(kind)];
            if (kind == OU)
                ++kings[side];
            if (is_dead_end(side, kind, row))
                return "行き所のない駒がある";
        }
    for (int side = SENTE; side <= GOTE; ++side)
        for (int kind = FU; kind <= HI; ++kind)
        {
            if (b.hand[side][kind] < 0)
                return "持ち駒の枚数が負";
            count[kind] += b.hand[side][kind];
        }

    if (kings[SENTE] != 1 || kings[GOTE] != 1)
        return "玉が両者1枚ずつでない";
    for (int kind = FU; kind <= HI; ++kind)
        if (count[kind] != FullSet[kind])
            return std::string("駒の総数が平手と異なる: ") + KindChar[kind] + "=" + std::to_string(count[kind]);

    for (int side = SENTE; side <= GOTE; ++side)
        for (int col = 0; col < 9; ++col)
        {
            int       pawns = 0;
            const int pawn  = side == SENTE ? FU : -FU;
            for (int row = 0; row < 9; ++row)
                pawns += b.sq[row][col] == pawn;
            if (pawns > 1)
                return "二歩";
        }

    if (in_check(b, opponent(b.turn)))
        return "手番でない側の玉に王手がかかっている";
    return "";
}

Board flipped(const Board& b) {
    Board f;
    for (int row = 0; row < 9; ++row)
        for (int col = 0; col < 9; ++col)
            f.sq[8 - row][8 - col] = (signed char) -b.sq[row][col];
    for (int kind = FU; kind <= HI; ++kind)
    {
        f.hand[SENTE][kind] = b.hand[GOTE][kind];
        f.hand[GOTE][kind]  = b.hand[SENTE][kind];
    }
    f.turn = opponent(b.turn);
    return f;
}

Board mirrored(const Board& b) {
    Board m = b;
    for (int row = 0; row < 9; ++row)
        for (int col = 0; col < 9; ++col)
            m.sq[row][8 - col] = b.sq[row][col];
    return m;
}

// ------------------------------------------------------------
//  利きと合法手
// ------------------------------------------------------------

bool attacks(const Board& b, int row, int col, int to_row, int to_col) {
    const int piece = b.sq[row][col];
    if (piece == 0)
        return false;

    // u : 前へ何段進むか(後ろなら負) , v : 横へ何筋動くか(絶対値)
    const int u = piece > 0 ? row - to_row : to_row - row;
    const int v = std::abs(to_col - col);
    if (u == 0 && v == 0)
        return false;

    const bool gold_step = (u == 1 && v <= 1) || (u == 0 && v == 1) || (u == -1 && v == 0);
    const bool diagonal  = std::abs(u) == v;
    const bool straight  = u == 0 || v == 0;

    switch (std::abs(piece))
    {
    case FU : return u == 1 && v == 0;
    case KY : return u >= 1 && v == 0 && path_is_clear(b, row, col, to_row, to_col);
    case KE : return u == 2 && v == 1;
    case GI : return (u == 1 && v <= 1) || (u == -1 && v == 1);
    case KI :
    case TO :
    case NY :
    case NK :
    case NG : return gold_step;
    case KA : return diagonal && path_is_clear(b, row, col, to_row, to_col);
    case HI : return straight && path_is_clear(b, row, col, to_row, to_col);
    case UM : return (diagonal && path_is_clear(b, row, col, to_row, to_col)) || std::abs(u) + v == 1;
    case RY : return (straight && path_is_clear(b, row, col, to_row, to_col)) || (std::abs(u) == 1 && v == 1);
    case OU : return std::abs(u) <= 1 && v <= 1;
    default : return false;
    }
}

bool is_attacked(const Board& b, Side by, int row, int col) {
    for (int r = 0; r < 9; ++r)
        for (int c = 0; c < 9; ++c)
            if (b.sq[r][c] != 0 && side_of(b.sq[r][c]) == by && attacks(b, r, c, row, col))
                return true;
    return false;
}

bool in_check(const Board& b, Side side) {
    const int king = side == SENTE ? OU : -OU;
    for (int row = 0; row < 9; ++row)
        for (int col = 0; col < 9; ++col)
            if (b.sq[row][col] == king)
                return is_attacked(b, opponent(side), row, col);
    return false;
}

Board apply(const Board& b, const Move& m) {
    Board      next = b;
    const Side us   = b.turn;
    int        kind = m.kind;

    if (m.is_drop())
        --next.hand[us][kind];
    else
    {
        next.sq[int(m.from_row)][int(m.from_col)] = 0;
        const int captured                        = std::abs(b.sq[int(m.to_row)][int(m.to_col)]);
        if (captured != 0 && captured != OU)
            ++next.hand[us][unpromoted(captured)];
        if (m.promote)
            kind += 8;
    }
    next.sq[int(m.to_row)][int(m.to_col)] = (signed char) (us == SENTE ? kind : -kind);
    next.turn                             = opponent(us);
    return next;
}

std::vector<Move> legal_moves(const Board& b) {
    std::vector<Move> moves;
    for (const Move& m : candidate_moves(b))
        if (is_legal(b, m))
            moves.push_back(m);
    return moves;
}

std::vector<Move> pawn_drop_mates(const Board& b) {
    std::vector<Move> moves;
    if (b.hand[b.turn][FU] == 0)
        return moves;
    for (const Move& m : candidate_moves(b))
    {
        if (!m.is_drop() || m.kind != FU || has_unpromoted_pawn(b, b.turn, m.to_col))
            continue;
        const Board after = apply(b, m);
        if (!in_check(after, b.turn) && cannot_escape_check(after))
            moves.push_back(m);
    }
    return moves;
}

// ------------------------------------------------------------
//  宣言条件(仕様書3章)
// ------------------------------------------------------------

DeclarationStatus declaration_status(const Board& b, Side side) {
    DeclarationStatus st;
    for (int row = 0; row < 9; ++row)
    {
        if (!in_camp(side, row))
            continue;
        for (int col = 0; col < 9; ++col)
        {
            const int piece = b.sq[row][col];
            if (piece == 0 || side_of(piece) != side)
                continue;
            const int kind = std::abs(piece);
            if (kind == OU)
            {
                st.king_in_camp = true;
                continue;
            }
            st.pieces += 1;
            st.points += is_big(kind) ? 5 : 1;
        }
    }
    for (int kind = FU; kind <= HI; ++kind)
        st.points += b.hand[side][kind] * (is_big(kind) ? 5 : 1);
    st.checked = in_check(b, side);
    return st;
}

bool can_declare(const Board& b, Side side, const DeclarationNeeds& needs) {
    const DeclarationStatus st = declaration_status(b, side);
    return st.king_in_camp                        // 1. 玉が敵陣にいる
        && !st.checked                            // 2. 王手がかかっていない
        && st.pieces >= needs.pieces              // 3. 玉を除いて10枚以上が敵陣にある
        && st.points >= needs.points[int(side)];  // 4. 先手28点以上、後手27点以上
}

}  // namespace RefShogi
