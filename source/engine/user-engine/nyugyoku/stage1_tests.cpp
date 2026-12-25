#include "../../../config.h"

#if defined(USER_ENGINE)

#include "stage1_tests.h"

#include <algorithm>
#include <memory>

#include "../../../movegen.h"
#include "../../../usi.h"
#include "declaration_rule.h"
#include "position_search.h"
#include "random_position.h"

namespace YaneuraOu::Nyugyoku {

namespace {

const Declaration27 rule27;

std::vector<std::string> sorted_moves(const Position& pos) {
    std::vector<std::string> v;
    for (Move m : MoveList<LEGAL_ALL>(pos))
        v.push_back(to_usi_string(m));
    std::sort(v.begin(), v.end());
    return v;
}

std::vector<std::string> sorted_moves(const RefShogi::Board& b) {
    std::vector<std::string> v;
    for (const RefShogi::Move& m : RefShogi::legal_moves(b))
        v.push_back(RefShogi::to_usi(m));
    std::sort(v.begin(), v.end());
    return v;
}

// 2つの昇順の列の差を、読める形にする
std::string set_difference_text(const std::vector<std::string>& a, const std::vector<std::string>& b) {
    std::vector<std::string> only_a, only_b;
    std::set_difference(a.begin(), a.end(), b.begin(), b.end(), std::back_inserter(only_a));
    std::set_difference(b.begin(), b.end(), a.begin(), a.end(), std::back_inserter(only_b));
    std::string s = "やねうら王だけ:";
    for (auto& m : only_a)
        s += " " + m;
    s += " / 独立実装だけ:";
    for (auto& m : only_b)
        s += " " + m;
    return s;
}

u64 perft(Position& pos, int depth) {
    if (depth == 1)
        return MoveList<LEGAL_ALL>(pos).size();
    u64 n = 0;
    for (Move m : MoveList<LEGAL_ALL>(pos))
    {
        pos.do_move(m);
        n += perft(pos, depth - 1);
        pos.undo_move(m);
    }
    return n;
}

u64 perft(const RefShogi::Board& b, int depth) {
    const auto moves = RefShogi::legal_moves(b);
    if (depth == 1)
        return moves.size();
    u64 n = 0;
    for (const auto& m : moves)
        n += perft(RefShogi::apply(b, m), depth - 1);
    return n;
}

// ------------------------------------------------------------
//  宣言条件の単体テスト
// ------------------------------------------------------------

struct DeclarationCase {
    const char* name;
    const char* sfen;
    bool        as_is;    // そのままの局面で、手番側が宣言できるか
    bool        flipped;  // 180度回転して先後を入れ替えた局面で、手番側が宣言できるか
};

// どの局面も40枚の駒がそろっている。期待値は、判定関数の出力を写したものではなく、枚数と点数を数えて決めたもの。
// 先手は28点以上、後手は27点以上なので、27点の局面だけは先後で期待値が変わる。
const DeclarationCase DeclarationCases[] = {
  // --- 点数の境界
  {"28点・10枚", "+R+B5GK/1+P+P+P+P1SGS/9/9/9/9/9/9/4k4 b R5Pb2g2s4n4l9p 1", true, true},
  {"27点・10枚(玉を1点と数えると28点)", "+R+B5GK/1+P+P+P+P1SGS/9/9/9/9/9/9/4k4 b R4Pb2g2s4n4l10p 1", false, true},
  {"26点・10枚(玉を1点と数えると27点)", "+R+B5GK/1+P+P+P+P1SGS/9/9/9/9/9/9/4k4 b R3Pb2g2s4n4l11p 1", false, false},
  {"29点・10枚", "+R+B5GK/1+P+P+P+P1SGS/9/9/9/9/9/9/4k4 b R6Pb2g2s4n4l8p 1", true, true},
  // --- 枚数の境界
  {"28点・9枚(玉を数えると10枚)", "+R+B5GK/2+P+P+P1SGS/9/9/9/9/9/9/4k4 b R6Pb2g2s4n4l9p 1", false, false},
  {"28点・11枚", "+R+B5GK/+P+P+P+P+P1SGS/9/9/9/9/9/9/4k4 b R4Pb2g2s4n4l9p 1", true, true},
  // --- 王手
  {"28点・10枚だが王手中", "+R+B5GK/1+P+P+P+PGS1S/9/9/4b4/9/9/9/4k4 b R5P2g2s4n4l9p 1", false, false},
  {"角の筋が外れていて王手でない", "+R+B5GK/1+P+P+P+PGS1S/9/9/3b5/9/9/9/4k4 b R5P2g2s4n4l9p 1", true, true},
  {"角の利きを自駒が遮っていて王手でない", "+R+B5GK/2+P+P+PGS1S/6+P2/9/4b4/9/9/9/4k4 b R5P2g2s4n4l9p 1", true, true},
  // --- 玉の位置
  {"玉が四段目(敵陣の外)", "+R+B5G1/1+P+P+P+P1SGS/9/8K/9/9/9/9/4k4 b R5Pb2g2s4n4l9p 1", false, false},
  {"玉が三段目(敵陣の端)", "+R+B5G1/1+P+P+P+P1SGS/8K/9/9/9/9/9/4k4 b R5Pb2g2s4n4l9p 1", true, true},
  // --- 敵陣の外の駒
  {"敵陣の外の竜は点数に入らない(入れると28点)", "1+B5GK/+P+P+P+P+P1SGS/9/+R8/9/9/9/9/4k4 b R4Pb2g2s4n4l9p 1", false, false},
  {"敵陣の外のと金は枚数に入らない(入れると10枚)", "+R+B5GK/2+P+P+P1SGS/9/1+P7/9/9/9/9/4k4 b R6Pb2g2s4n4l8p 1", false, false},
  {"三段目のと金は枚数に入る", "+R+B5GK/2+P+P+P1SGS/1+P7/9/9/9/9/9/4k4 b R5Pb2g2s4n4l9p 1", true, true},
  // --- 駒種ごとの点数
  {"と金・成香・成桂・成銀は1点で、28点", "+R+B5GK/1+P+P+L+N1+SGS/9/9/9/9/9/9/4k4 b R5Pb2g2s3n3l11p 1", true, true},
  {"と金・成香・成桂・成銀は1点で、27点", "+R+B5GK/1+P+P+L+N1+SGS/9/9/9/9/9/9/4k4 b R4Pb2g2s3n3l12p 1", false, true},
  {"と金・成香・成桂・成銀は1点で、26点", "+R+B5GK/1+P+P+L+N1+SGS/9/9/9/9/9/9/4k4 b R3Pb2g2s3n3l13p 1", false, false},
  {"成っていない飛・角も5点", "RB5GK/1+P+P+P+P1SGS/9/9/9/9/9/9/4k4 b R5Pb2g2s4n4l9p 1", true, true},
  {"持ち駒の角は5点", "+R+R5GK/1+P+P+P+P1SGS/9/9/9/9/9/9/4k4 b B5Pb2g2s4n4l9p 1", true, true},
  {"持ち駒の香は1点で、28点", "+R+B5GK/1+P+P+P+P1SGS/9/9/9/9/9/9/4k4 b R4LPb2g2s4n13p 1", true, true},
  {"持ち駒の香は1点で、27点", "+R+B5GK/1+P+P+P+P1SGS/9/9/9/9/9/9/4k4 b R4Lb2g2s4n14p 1", false, true},
  {"持ち駒の桂は1点で、28点", "+R+B5GK/1+P+P+P+P1SGS/9/9/9/9/9/9/4k4 b R4NPb2g2s4l13p 1", true, true},
  {"持ち駒の桂は1点で、27点", "+R+B5GK/1+P+P+P+P1SGS/9/9/9/9/9/9/4k4 b R4Nb2g2s4l14p 1", false, true},
  {"持ち駒の銀は1点で、28点", "+R+B5GK/1+P+P+P+P1SGS/9/9/9/9/9/9/4k4 b R2S3Pb2g4n4l11p 1", true, true},
  {"持ち駒の銀は1点で、27点", "+R+B5GK/1+P+P+P+P1SGS/9/9/9/9/9/9/4k4 b R2S2Pb2g4n4l12p 1", false, true},
  {"持ち駒の金は1点で、28点", "+R+B5GK/1+P+P+P+P1SGS/9/9/9/9/9/9/4k4 b R2G3Pb2s4n4l11p 1", true, true},
  {"持ち駒の金は1点で、27点", "+R+B5GK/1+P+P+P+P1SGS/9/9/9/9/9/9/4k4 b R2G2Pb2s4n4l12p 1", false, true},
  // --- 相手の駒と手番
  {"敵陣にいる相手の駒は枚数に入らない", "+R+B5GK/2+P+P+P1SGS/gs7/9/9/9/9/9/4k4 b R6Pbgs4n4l9p 1", false, false},
  {"条件を満たすのが手番でない側", "+R+B5GK/1+P+P+P+P1SGS/9/9/9/9/9/9/4k4 w R5Pb2g2s4n4l9p 1", false, false},
};

}  // namespace

bool agree(const Position& pos, const RefShogi::Board& b, std::string& diff) {
    const std::string sfen = pos.sfen(-1);
    if (sfen != RefShogi::to_sfen(b))
    {
        diff = "局面が違う: " + sfen + " / " + RefShogi::to_sfen(b);
        return false;
    }
    if (bool(pos.checkers()) != RefShogi::in_check(b, b.turn))
    {
        diff = "王手の有無が違う: " + sfen;
        return false;
    }
    const auto a = sorted_moves(pos), c = sorted_moves(b);
    if (a != c)
    {
        diff = "合法手が違う: " + sfen + " " + set_difference_text(a, c);
        return false;
    }
    const bool by_engine = rule27.satisfied(pos);
    const bool by_spec   = spec_declaration(pos);
    const bool by_ref    = RefShogi::can_declare(b, b.turn);
    if (by_engine != by_ref || by_spec != by_ref)
    {
        diff = "宣言判定が違う: " + sfen + " DeclarationWin=" + std::to_string(by_engine)
             + " spec=" + std::to_string(by_spec) + " ref=" + std::to_string(by_ref);
        return false;
    }
    return true;
}

bool test_declaration(const Args&) {
    Checker     cases("宣言条件の単体テスト"), setup("入玉ルール設定の挙動");
    auto        pos = std::make_unique<Position>();
    std::string err;

    for (const auto& c : DeclarationCases)
    {
        RefShogi::Board original;
        const bool      parsed = RefShogi::parse_sfen(c.sfen, original, err);
        cases.expect(parsed, std::string(c.name) + " SFENが読めない " + err);

        for (const bool flip : {false, true})
        {
            const RefShogi::Board b        = flip ? RefShogi::flipped(original) : original;
            const bool            expected = flip ? c.flipped : c.as_is;
            const std::string     label    = std::string(c.name) + (flip ? " [先後反転]" : "");

            const std::string problem = RefShogi::validate(b);
            cases.expect(problem.empty(), label + " 局面が不正: " + problem);

            pos->set(RefShogi::to_sfen(b) + " 1");
            rule27.prepare(*pos);
            cases.expect(rule27.satisfied(*pos) == expected, label + " DeclarationWin()が期待値と違う");
            cases.expect(spec_declaration(*pos) == expected, label + " spec_declaration()が期待値と違う");
            cases.expect(RefShogi::can_declare(b, b.turn) == expected, label + " 独立実装が期待値と違う");
        }
    }

    // set_ekr()を呼び忘れたときと、設定が保たれる範囲(仕様書13章の注意点)
    const std::string declarable = DeclarationCases[0].sfen;
    pos->set(declarable);
    setup.expect(pos->DeclarationWin() == Move::none(), "set()直後はset_ekr()なしで不成立が返るはず");
    rule27.prepare(*pos);
    setup.expect(pos->DeclarationWin() == Move::win(), "set_ekr()の後は成立するはず");
    {
        auto copied = std::make_unique<Position>();
        copied->copy_from(*pos);
        setup.expect(copied->DeclarationWin() == Move::win(), "copy_from()は設定を引き継ぐはず");
    }
    for (Move m : MoveList<LEGAL_ALL>(*pos))
    {
        pos->do_move(m);
        pos->undo_move(m);
        setup.expect(pos->DeclarationWin() == Move::win(), "do_move()とundo_move()で設定が保たれるはず");
    }
    pos->set(declarable);
    setup.expect(pos->DeclarationWin() == Move::none(), "再度set()すると設定が消えるはず");

    const bool ok1 = cases.report(), ok2 = setup.report();
    return ok1 && ok2;
}

bool test_declaration_random(const Args& args) {
    const usize count   = usize(args.num("n", 200000));
    const int   threads = int(args.num("threads", 4));
    const u64   seed    = u64(args.num("seed", 1));

    Checker          check("ランダム局面での宣言判定の照合");
    std::atomic<u64> satisfied{0}, only_king{0}, only_check{0}, only_pieces{0}, only_points{0};
    std::vector<std::string> sfens(count);

    parallel_for(count, threads, [&](usize i, int) {
        thread_local auto pos = std::make_unique<Position>();
        Rng               rng(seed * 1000003 + i);
        RefShogi::Board   b;
        if (!random_position(rng, b))
            return;

        sfens[i] = RefShogi::to_sfen(b);
        pos->set(sfens[i] + " 1");
        rule27.prepare(*pos);
        const bool by_engine = rule27.satisfied(*pos), by_spec = spec_declaration(*pos),
                   by_ref = RefShogi::can_declare(b, b.turn);
        check.expect(by_engine == by_ref && by_spec == by_ref, sfens[i]);

        // 条件が1つだけ欠けた局面が十分に含まれているかを数える
        const auto st     = RefShogi::declaration_status(b, b.turn);
        const bool points = st.points >= (b.turn == RefShogi::SENTE ? 28 : 27), pieces = st.pieces >= 10;
        const int  missing = int(!st.king_in_camp) + int(st.checked) + int(!pieces) + int(!points);
        if (missing == 0)
            ++satisfied;
        else if (missing == 1)
            ++(!st.king_in_camp ? only_king : st.checked ? only_check : !pieces ? only_pieces : only_points);
    });
    std::sort(sfens.begin(), sfens.end());
    const auto distinct = std::unique(sfens.begin(), sfens.end()) - sfens.begin();
    sync_cout << "  異なる局面 " << distinct << " , 成立 " << satisfied << " , 1条件だけ欠ける局面: 玉の位置 " << only_king << " , 王手 " << only_check
              << " , 枚数 " << only_pieces << " , 点数 " << only_points << sync_endl;
    return check.report();
}

bool test_perft(const Args& args) {
    struct Known {
        const char*      name;
        const char*      sfen;
        std::vector<u64> nodes;  // 深さ1, 2, 3, …
    };
    // 初期局面と「指し手生成祭り」の値は、やねうら王の source/testcmd/position_test.cpp にあるものと同じ。
    const Known table[] = {
      {"平手初期局面", "lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1",
       {30, 900, 25470, 719731, 19861490, 547581517}},
      {"指し手生成祭り", "l6nl/5+P1gk/2np1S3/p1p4Pp/3P2Sp1/1PPb2P1P/P5GS1/R8/LN4bKL w GR5pnsg 1",
       {207, 28684, 4809015, 516925165}},
      {"合法手593手", "R8/2K1S1SSk/4B4/9/9/9/9/9/1L1L1L3 b RBGSNLP3g3n17p 1", {593, 105677, 53393368}},
    };
    const int limit = int(args.num("depth", 6));

    Checker check("perftの既知値");
    for (const auto& k : table)
    {
        auto pos = std::make_unique<Position>();
        pos->set(k.sfen);
        RefShogi::Board b;
        std::string     err;
        RefShogi::parse_sfen(k.sfen, b, err);

        for (int d = 1; d <= std::min(limit, int(k.nodes.size())); ++d)
        {
            const u64         n     = perft(*pos, d);
            const std::string label = std::string(k.name) + " 深さ" + std::to_string(d);
            check.expect(n == k.nodes[usize(d - 1)], label + " = " + std::to_string(n));

            // 独立実装は遅いので、小さいものだけ
            std::string note = "独立実装は省略";
            if (k.nodes[usize(d - 1)] <= 1000000)
            {
                const u64 r = perft(b, d);
                check.expect(r == n, label + " 独立実装 = " + std::to_string(r));
                note = "独立実装 " + std::to_string(r);
            }
            sync_cout << "  " << label << " : " << n << " (" << note << ")" << sync_endl;
        }
    }
    return check.report();
}

bool test_crosscheck(const Args& args) {
    // 開始局面の一覧(id, …, sfen)。ファイルがなければ、単体テストの局面を使う。
    std::vector<std::string> starts;
    const std::string        path = args.str("in");
    if (!path.empty())
    {
        std::vector<std::vector<std::string>> rows;
        if (!read_tsv(path, rows))
            return false;
        for (auto& r : rows)
            starts.push_back(r.size() > 1 ? r[1] : r[0]);
    }
    else
        for (const auto& c : DeclarationCases)
            starts.push_back(c.sfen);

    const int playouts = int(args.num("playouts", 2));   // 1局面あたりのランダム対局の数
    const int plies    = int(args.num("plies", 60));     // ランダム対局の手数
    const int threads  = int(args.num("threads", 4));
    const u64 seed     = u64(args.num("seed", 1));

    Checker          check("独立実装との照合(局面・王手・全合法手・宣言判定)");
    std::atomic<u64> visited{0}, checks{0}, declared{0}, drop_mates{0}, no_moves{0}, legal_total{0}, max_moves{0};

    const auto visit = [&](const Position& pos, const RefShogi::Board& b) {
        std::string diff;
        const bool  ok = agree(pos, b, diff);
        check.expect(ok, diff);
        const auto n = RefShogi::legal_moves(b).size();
        ++visited;
        checks += RefShogi::in_check(b, b.turn);
        declared += RefShogi::can_declare(b, b.turn);
        drop_mates += !RefShogi::pawn_drop_mates(b).empty();
        no_moves += n == 0;
        legal_total += n;
        for (u64 cur = max_moves; cur < n && !max_moves.compare_exchange_weak(cur, n);)
        {}
        return ok;
    };

    parallel_for(starts.size() * usize(playouts + 1), threads, [&](usize i, int) {
        const usize     index = i / usize(playouts + 1), round = i % usize(playouts + 1);
        Rng             rng(seed * 7919 + i);
        auto            pos = std::make_unique<Position>();
        RefShogi::Board b;
        std::string     err;
        if (!check.expect(RefShogi::parse_sfen(starts[index], b, err), "SFENが読めない: " + starts[index] + " " + err))
            return;
        pos->set(RefShogi::to_sfen(b) + " 1");
        rule27.prepare(*pos);

        if (round == 0)
        {
            // 開始局面と、1手先の全局面を比べる
            visit(*pos, b);
            for (const RefShogi::Move& m : RefShogi::legal_moves(b))
            {
                const Move em = USIEngine::to_move(*pos, RefShogi::to_usi(m));
                if (!check.expect(em != Move::none(), "手を変換できない: " + RefShogi::to_usi(m)))
                    continue;
                pos->do_move(em);
                visit(*pos, RefShogi::apply(b, m));
                pos->undo_move(em);
            }
            return;
        }

        // ランダム対局。最後に全部の手を戻し、元の局面に戻ることも確かめる。
        const std::string        begin = pos->sfen(-1);
        std::vector<Move>        line;
        for (int ply = 0; ply < plies; ++ply)
        {
            if (!visit(*pos, b))
                break;
            const auto moves = RefShogi::legal_moves(b);
            if (moves.empty())
                break;
            const auto& m  = moves[usize(rng.below(int(moves.size())))];
            const Move  em = USIEngine::to_move(*pos, RefShogi::to_usi(m));
            if (!check.expect(em != Move::none(), "手を変換できない: " + RefShogi::to_usi(m)))
                break;
            pos->do_move(em);
            line.push_back(em);
            b = RefShogi::apply(b, m);
        }
        while (!line.empty())
        {
            pos->undo_move(line.back());
            line.pop_back();
        }
        check.expect(pos->sfen(-1) == begin, "undo_move()で元の局面に戻らない: " + begin);
    });

    sync_cout << "  開始局面 " << starts.size() << " , 照合した局面 " << visited << " , 王手局面 " << checks << " , 宣言できる局面 " << declared
              << " , 打ち歩詰めを除外した局面 " << drop_mates << " , 合法手なし " << no_moves << " , 合法手の総数 "
              << legal_total << " , 合法手の最大数 " << max_moves << sync_endl;
    return check.report();
}

}  // namespace YaneuraOu::Nyugyoku

#endif  // defined(USER_ENGINE)
