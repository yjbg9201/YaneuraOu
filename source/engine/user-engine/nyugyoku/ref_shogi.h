#ifndef NYUGYOKU_REF_SHOGI_H_INCLUDED
#define NYUGYOKU_REF_SHOGI_H_INCLUDED

#include <array>
#include <string>
#include <vector>

// ============================================================
//  検証専用の、独立した将棋の実装
//
//  やねうら王のヘッダーは一切読み込まない。やねうら王の合法手生成・局面更新・
//  王手判定・宣言判定に誤りがあったとき、同じ誤りを共有しないためである。
//  速度は求めず、将棋の規則をそのまま書き下すことを優先する。
// ============================================================

namespace RefShogi {

enum Side : int { SENTE = 0, GOTE = 1 };
constexpr Side opponent(Side s) { return s == SENTE ? GOTE : SENTE; }

// 駒種。成駒は、元の駒種 + 8。
enum Kind : int {
    NONE = 0,
    FU = 1, KY = 2, KE = 3, GI = 4, KI = 5, KA = 6, HI = 7, OU = 8,
    TO = 9, NY = 10, NK = 11, NG = 12, /* 13は欠番(金は成れない) */ UM = 14, RY = 15,
};

constexpr bool can_promote_kind(int k) { return k == FU || k == KY || k == KE || k == GI || k == KA || k == HI; }
constexpr int  unpromoted(int k) { return k > OU ? k - 8 : k; }

// 大駒(飛・角・竜・馬)か
constexpr bool is_big(int k) { return k == KA || k == HI || k == UM || k == RY; }

struct Board {
    // sq[row][col] : row 0 = 一段目 … 8 = 九段目, col 0 = ９筋 … 8 = １筋。(SFENに書かれる順)
    // 先手の駒は +Kind, 後手の駒は -Kind, 空き升は 0。
    signed char sq[9][9] = {};
    // 持ち駒の枚数。hand[side][FU..HI]
    signed char hand[2][8] = {};
    Side turn = SENTE;
};

struct Move {
    // 移動元。打つ手では from_row = -1。
    signed char from_row = -1, from_col = -1;
    signed char to_row = 0, to_col = 0;
    // 打つ駒種、または移動前の駒種
    signed char kind = NONE;
    bool        promote = false;

    bool is_drop() const { return from_row < 0; }
};

// 段rowが、sideから見た敵陣(相手側の三段以内)か
constexpr bool in_camp(Side side, int row) { return side == SENTE ? row <= 2 : row >= 6; }

// --- 局面の入出力

// SFEN文字列を読む。末尾の手数は省略できる。失敗したらfalseを返し、errに理由を入れる。
bool parse_sfen(const std::string& sfen, Board& out, std::string& err);

// 手数を含まないSFEN文字列。同じ局面(盤面・手番・持ち駒)なら必ず同じ文字列になる。
std::string to_sfen(const Board& b);

// USI形式の指し手文字列
std::string to_usi(const Move& m);

// 平手の対局で現れうる形かを調べる。問題がなければ空文字列、あれば理由を返す。
// 調べるもの : 駒の総数(40枚)、玉が両者1枚、二歩、行き所のない駒、相手玉への王手放置。
std::string validate(const Board& b);

// 180度回転し、先後を入れ替えた局面
Board flipped(const Board& b);

// 左右を反転した局面(1筋と9筋を入れ替える)
Board mirrored(const Board& b);

// --- 利きと合法手

// (row, col)にある駒が(to_row, to_col)に利いているか
bool attacks(const Board& b, int row, int col, int to_row, int to_col);

// 升(row, col)に、by側の駒が利いているか
bool is_attacked(const Board& b, Side by, int row, int col);

// sideの玉に王手がかかっているか
bool in_check(const Board& b, Side side);

// 指し手を適用した局面を返す。合法性は調べない。
Board apply(const Board& b, const Move& m);

// 手番側の全合法手。不成を省略しない。二歩・行き所のない駒・打ち歩詰め・王手放置を除く。
std::vector<Move> legal_moves(const Board& b);

// 打ち歩詰めだけを理由に反則となる手。(あっても1つ)
std::vector<Move> pawn_drop_mates(const Board& b);

// --- 宣言条件(仕様書3章)

struct DeclarationNeeds {
    std::array<int, 2> points = {28, 27};  // {先手, 後手}
    int                pieces = 10;
};

struct DeclarationStatus {
    bool king_in_camp = false;
    bool checked      = false;
    int  pieces       = 0;  // 敵陣にある玉以外の自駒の枚数
    int  points       = 0;  // 持ち駒と、敵陣にある玉以外の自駒の点数
};

DeclarationStatus declaration_status(const Board& b, Side side);

// sideが宣言条件を満たしているか。sideの手番であることは、呼び出し側が確かめる。
bool can_declare(const Board& b, Side side, const DeclarationNeeds& needs = {});

}  // namespace RefShogi

#endif  // NYUGYOKU_REF_SHOGI_H_INCLUDED
