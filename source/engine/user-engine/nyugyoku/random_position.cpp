#include "../../../config.h"

#if defined(USER_ENGINE)

#include "random_position.h"

#include <utility>

namespace YaneuraOu::Nyugyoku {

using namespace RefShogi;

namespace {

// usから見た段(0 = 相手側の端)を、盤の段に直す
int row_from(Side us, int relative) { return us == SENTE ? relative : 8 - relative; }

// (row, col)に、sideの駒kindを置けるか(空き升・二歩・行き所のない駒)
bool can_put(const Board& b, Side side, int kind, int row, int col) {
    if (b.sq[row][col] != 0)
        return false;
    const int from_edge = side == SENTE ? row : 8 - row;
    if ((kind == FU || kind == KY) && from_edge == 0)
        return false;
    if (kind == KE && from_edge <= 1)
        return false;
    if (kind == FU)
        for (int r = 0; r < 9; ++r)
            if (b.sq[r][col] == (side == SENTE ? FU : -FU))
                return false;
    return true;
}

void put(Board& b, Side side, int kind, int row, int col) {
    b.sq[row][col] = (signed char) (side == SENTE ? kind : -kind);
}

// usから見た段が[first, last]の範囲のどこかに、sideの駒を置く。置けなければfalse。
bool put_somewhere(Board& b, Rng& rng, Side us, Side side, int kind, int first, int last) {
    for (int i = 0; i < 12; ++i)
    {
        const int row = row_from(us, first + rng.below(last - first + 1)), col = rng.below(9);
        if (can_put(b, side, kind, row, col))
        {
            put(b, side, kind, row, col);
            return true;
        }
    }
    return false;
}

bool build(Rng& rng, Board& out, const RandomPositionOptions& opt) {
    Board      b;
    const Side us = rng.chance(50) ? SENTE : GOTE, them = opponent(us);
    b.turn        = us;

    // 手番側の玉
    const bool outside  = !opt.king_outside && !opt.king_in_camp && rng.chance(12);
    const int  king_row = row_from(us, opt.king_outside ? 3 + rng.below(3) : outside ? 3 + rng.below(6) : rng.below(3)),
              king_col = rng.below(9);
    put(b, us, OU, king_row, king_col);

    // 玉以外の38枚を混ぜる
    std::vector<int> stock;
    const int        full[] = {0, 18, 4, 4, 4, 4, 2, 2};
    for (int kind = FU; kind <= HI; ++kind)
        stock.insert(stock.end(), usize(full[kind]), kind);
    for (usize i = stock.size(); i > 1; --i)
        std::swap(stock[i - 1], stock[usize(rng.below(int(i)))]);

    // 局面ごとに偏りを変える
    const int own_small = 40 + rng.below(56), own_big = 35 + rng.below(66);
    const int our_camp = 20 + rng.below(80), our_outside = rng.below(30);
    const int our_hand      = opt.few_moves ? rng.below(6) : rng.below(80);
    const int their_near    = rng.below(40), their_far = 5 + rng.below(80);
    const int their_hand    = opt.few_moves ? rng.below(6) : rng.below(100);
    const int our_promote   = rng.below(101), their_promote = rng.below(101);
    const bool wall         = rng.chance(60);
    const int  wall_density = 70 + rng.below(31);

    const auto maybe_promote = [&](int kind, int percent) {
        return can_promote_kind(kind) && rng.chance(percent) ? kind + 8 : kind;
    };

    // 手番側の玉の周囲を、自分の駒で囲む
    if (wall)
        for (int dr = -1; dr <= 1; ++dr)
            for (int dc = -1; dc <= 1; ++dc)
            {
                const int row = king_row + dr, col = king_col + dc;
                if (row < 0 || row > 8 || col < 0 || col > 8 || stock.empty() || b.sq[row][col] != 0
                    || !rng.chance(wall_density))
                    continue;
                const int kind = maybe_promote(stock.back(), our_promote);
                if (can_put(b, us, kind, row, col))
                {
                    put(b, us, kind, row, col);
                    stock.pop_back();
                }
            }

    // 残りの駒を配る。置けなかった駒は持ち駒にする。
    for (const int raw : stock)
    {
        const bool ours   = rng.chance(is_big(raw) ? own_big : own_small);
        const Side side   = ours ? us : them;
        const int  kind   = maybe_promote(raw, ours ? our_promote : their_promote);
        const int  w0     = ours ? our_camp : their_near;
        const int  w1     = ours ? our_outside : their_far;
        const int  w2     = ours ? our_hand : their_hand;
        const int  pick   = rng.below(w0 + w1 + w2);
        bool       placed = false;
        if (pick < w0)
            placed = put_somewhere(b, rng, us, side, kind, 0, ours ? 2 : 3);
        else if (pick < w0 + w1)
            placed = put_somewhere(b, rng, us, side, kind, ours ? 3 : 4, 8);
        if (!placed)
            ++b.hand[side][raw];
    }

    // 相手玉は最後に、手番側の利きがない升へ置く
    const int area = rng.below(100);  // 相手玉も入玉している / 手番側の駒の近くにいる / どこか
    const int first = area < 40 ? 6 : 0, last = area < 40 ? 8 : area < 65 ? 3 : 8;
    for (int i = 0; i < 40; ++i)
    {
        const int row = row_from(us, first + rng.below(last - first + 1)), col = rng.below(9);
        if (b.sq[row][col] != 0 || is_attacked(b, us, row, col))
            continue;
        put(b, them, OU, row, col);
        if (validate(b).empty())
        {
            out = b;
            return true;
        }
        b.sq[row][col] = 0;
    }
    return false;
}

}  // namespace

bool random_position(Rng& rng, Board& out, const RandomPositionOptions& opt) {
    for (int attempt = 0; attempt < 50; ++attempt)
    {
        Board b;
        if (!build(rng, b, opt))
            continue;
        const auto st        = declaration_status(b, b.turn);
        const bool near_edge = st.pieces >= 7 && st.pieces <= 13 && st.points >= 18 && st.points <= 34;
        if (near_edge || rng.chance(10))
        {
            out = b;
            return true;
        }
    }
    return false;
}

}  // namespace YaneuraOu::Nyugyoku

#endif  // defined(USER_ENGINE)
