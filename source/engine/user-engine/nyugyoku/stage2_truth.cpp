#include "../../../config.h"

#if defined(USER_ENGINE)

#include "stage2_truth.h"

#include <algorithm>
#include <memory>

#include "../../../movegen.h"
#include "../../../position.h"
#include "../../../usi.h"
#include "declaration_rule.h"
#include "position_search.h"
#include "ref_search.h"

namespace YaneuraOu::Nyugyoku {

using RefShogi::Mode;

namespace {

const Declaration27 rule27;
constexpr Mode      Modes[] = {Mode::Strict, Mode::Normal};

const char* mode_name(Mode m) { return m == Mode::Strict ? "strict" : "normal"; }
const char* verdict(bool proven) { return proven ? "proven" : "disproven"; }

std::string join(const std::vector<std::string>& v, const char* sep) {
    std::string s;
    for (usize i = 0; i < v.size(); ++i)
        s += (i ? sep : "") + v[i];
    return s;
}

std::vector<std::string> usi_list(const std::vector<RefShogi::Move>& moves) {
    std::vector<std::string> v;
    for (const auto& m : moves)
        v.push_back(RefShogi::to_usi(m));
    std::sort(v.begin(), v.end());
    return v;
}

// 1局面・1モードについての、d = 0 と d = 2 の結果
struct Shallow {
    bool                     d0 = false, d2 = false;
    std::vector<std::string> moves;  // d = 2 で証明につながる初手。今すぐ宣言できる局面では空。
};

// 完全独立版の全幅探索。証明につながる初手は、結果が決まった後も打ち切らずに全部の手を調べて集める。
Shallow solve_independent(const RefShogi::Board& b, Mode mode, RefShogi::SearchCounters& counters,
                          const RefShogi::DeclarationNeeds& needs = {}) {
    RefShogi::SearchSettings cfg;
    cfg.mode  = mode;
    cfg.needs = needs;
    RefShogi::ReferenceSearch full(b.turn, cfg);
    cfg.exhaustive = false;
    RefShogi::ReferenceSearch quick(b.turn, cfg);

    Shallow r;
    r.d0 = full.prove(b, 0);
    r.d2 = quick.prove(b, 2);
    if (!r.d0)
        r.moves = usi_list(full.proving_moves(b, 2));
    counters.add(full.counters());
    return r;
}

// Position版の全幅探索
Shallow solve_position(Position& pos, Mode mode, const RefShogi::History* history, u64& mismatches) {
    PositionReferenceSearch search(pos.side_to_move(), mode, rule27, history);
    Shallow                 r;
    r.d0 = search.prove(pos, 0);
    r.d2 = search.prove(pos, 2);
    if (!r.d0)
        r.moves = search.proving_moves(pos, 2);
    mismatches += search.rule_mismatches();
    return r;
}

bool same(const Shallow& a, const Shallow& b) { return a.d0 == b.d0 && a.d2 == b.d2 && a.moves == b.moves; }

std::string describe(const Shallow& r) {
    return std::string("d0=") + verdict(r.d0) + " d2=" + verdict(r.d2) + " moves=[" + join(r.moves, " ") + "]";
}

const char* name(Verdict v) {
    return v == Verdict::Proven ? "proven" : v == Verdict::Disproven ? "disproven" : "unknown";
}

struct Deep {
    Verdict by_position    = Verdict::Unknown;
    Verdict by_independent = Verdict::Unknown;
    u64     nodes          = 0;
    u64     ms             = 0;
};

Deep solve_deep(Position& pos, const RefShogi::Board& b, Mode mode, int d, u64 limit, u64 independent_limit,
                u64& mismatches) {
    Deep r;
    {
        PositionReferenceSearch search(pos.side_to_move(), mode, rule27);
        search.set_node_limit(limit);
        const auto start  = now();
        const bool proven = search.prove(pos, d);
        r.ms              = u64(now() - start);
        r.nodes           = search.nodes();
        r.by_position     = proven ? Verdict::Proven : search.aborted() ? Verdict::Unknown : Verdict::Disproven;
        mismatches += search.rule_mismatches();
    }
    if (independent_limit != 0)
    {
        RefShogi::SearchSettings cfg;
        cfg.mode       = mode;
        cfg.exhaustive = false;
        cfg.node_limit = independent_limit;
        RefShogi::ReferenceSearch search(b.turn, cfg);
        const bool                proven = search.prove(b, d);
        r.by_independent = proven ? Verdict::Proven : search.aborted() ? Verdict::Unknown : Verdict::Disproven;
    }
    return r;
}

bool load(const std::string& sfen, RefShogi::Board& b, Position& pos, std::string& err) {
    if (!RefShogi::parse_sfen(sfen, b, err))
        return false;
    err = RefShogi::validate(b);
    if (!err.empty())
        return false;
    pos.set(RefShogi::to_sfen(b) + " 1");
    rule27.prepare(pos);
    return true;
}

}  // namespace

// ------------------------------------------------------------
//  手作り局面
// ------------------------------------------------------------

bool test_handmade(const Args& args) {
    std::vector<std::vector<std::string>> rows;
    if (!read_tsv(args.str("in"), rows))
        return false;
    const u64 limit = u64(args.num("d4_nodes", 200000000));

    Checker expect("手作り局面の期待値と参照実装"), agree("2つの参照実装の一致"), rule("DeclarationWin()との一致");
    std::vector<std::string> lines(rows.size());

    parallel_for(rows.size(), int(args.num("threads", 4)), [&](usize i, int) {
        const auto& r = rows[i];
        if (!expect.expect(r.size() == 10, "列数が違う: " + r[0]))
            return;
        const std::string& id  = r[0];
        auto               pos = std::make_unique<Position>();
        RefShogi::Board    b;
        std::string        err;
        if (!expect.expect(load(r[1], b, *pos, err), id + " 局面が不正: " + err))
            return;

        RefShogi::SearchCounters counters;
        u64                      mismatches = 0;
        std::string              line       = id + " ";
        for (int k = 0; k < 2; ++k)
        {
            const Mode    mode = Modes[k];
            const Shallow a    = solve_independent(b, mode, counters);
            const Shallow c    = solve_position(*pos, mode, nullptr, mismatches);
            agree.expect(same(a, c), id + " " + mode_name(mode) + " 独立版 " + describe(a) + " / Position版 " + describe(c));

            const auto check = [&](const char* d, const std::string& want, const char* got) {
                line += std::string(" ") + mode_name(mode) + "." + d + "=" + got;
                if (want != "-")
                    expect.expect(want == (std::string(got) == "proven" ? "P" : std::string(got) == "disproven" ? "D" : "?"),
                                  id + " " + mode_name(mode) + " " + d + " 期待値 " + want + " に対して " + got + " : " + r[9]);
            };
            check("d0", r[usize(2 + k * 3)], verdict(a.d0));
            check("d2", r[usize(3 + k * 3)], verdict(a.d2));
            if (r[usize(4 + k * 3)] != "-")
            {
                const Deep deep = solve_deep(*pos, b, mode, 4, limit, 0, mismatches);
                check("d4", r[usize(4 + k * 3)], name(deep.by_position));
            }
            if (mode == Mode::Strict && r[8] != "*")
            {
                const std::string got = a.moves.empty() ? "-" : join(a.moves, " ");
                expect.expect(got == r[8], id + " 厳格d2の証明手 期待値 [" + r[8] + "] に対して [" + got + "]");
            }
        }
        rule.expect(mismatches == 0, id + " 宣言判定の食い違い " + std::to_string(mismatches));
        lines[i] = line;
    });
    if (args.num("verbose", 0))
        for (auto& l : lines)
            sync_cout << "  " << l << sync_endl;
    const bool ok1 = expect.report(), ok2 = agree.report(), ok3 = rule.report();
    return ok1 && ok2 && ok3;
}

// ------------------------------------------------------------
//  棋譜にある千日手(仕様書7章)
// ------------------------------------------------------------

bool test_repetition(const Args&) {
    // 手作り局面H04。歩を取る9e9dだけが証明につながる。
    const std::string sfen = "+R+B5GK/1+P+P+P+P1SGS/9/p8/S8/9/9/9/4k4 b R4Pb2g1s4n4l9p 1";
    Checker           check("棋譜に3回現れた局面に入る手は反証");
    auto              pos = std::make_unique<Position>();
    RefShogi::Board   b;
    std::string       err;
    if (!check.expect(load(sfen, b, *pos, err), err))
        return check.report();

    // 証明手の直後の局面と、その後の相手の応手の1つで生じる局面
    RefShogi::Board after_move, after_reply;
    for (const auto& m : RefShogi::legal_moves(b))
        if (RefShogi::to_usi(m) == "9e9d")
            after_move = RefShogi::apply(b, m);
    for (const auto& m : RefShogi::legal_moves(after_move))
        if (RefShogi::to_usi(m) == "5i5h")
            after_reply = RefShogi::apply(after_move, m);

    const auto solve = [&](const RefShogi::History& history, const std::string& label, bool expected) {
        for (const Mode mode : Modes)
        {
            RefShogi::SearchSettings cfg;
            cfg.mode    = mode;
            cfg.history = &history;
            RefShogi::ReferenceSearch independent(b.turn, cfg);
            check.expect(independent.prove(b, 2) == expected, label + " 独立版 " + mode_name(mode));
            PositionReferenceSearch by_position(pos->side_to_move(), mode, rule27, &history);
            check.expect(by_position.prove(*pos, 2) == expected, label + " Position版 " + mode_name(mode));
        }
    };
    solve({}, "棋譜なし", true);
    solve({{RefShogi::to_sfen(after_move), 2}}, "宣言側の手の直後が2回", true);
    solve({{RefShogi::to_sfen(after_move), 3}}, "宣言側の手の直後が3回", false);
    solve({{RefShogi::to_sfen(after_reply), 2}}, "相手側の手の直後が2回", true);
    solve({{RefShogi::to_sfen(after_reply), 3}}, "相手側の手の直後が3回", false);

    // やねうら王の内蔵判定は、棋譜の回数を数える代わりにはならない。
    // 玉だけの局面で、両者の玉が同じ周期で動き、同じ局面が4回現れるまで進める。
    Checker    builtin("Position::is_repetition()は32手より離れた同一局面を見つけない");
    const auto fourth_occurrence = [&](const std::vector<std::string>& cycle) {
        pos->set("4k4/9/9/9/9/9/9/9/4K4 b - 1");
        const std::string        begin = pos->sfen(-1);
        int                      count = 1;
        for (int round = 0; round < 3; ++round)
            for (const auto& m : cycle)
            {
                pos->do_move(USIEngine::to_move(*pos, m));
                count += pos->sfen(-1) == begin;
            }
        builtin.expect(count == 4 && pos->sfen(-1) == begin, "4回目の同一局面になっていない");
        return pos->is_repetition(int(cycle.size()) * 3 + 1);
    };
    builtin.expect(fourth_occurrence({"5i5h", "5a5b", "5h5i", "5b5a"}) == REPETITION_DRAW, "4手周期なら千日手と判定する");

    // 先手玉は八段目と九段目、後手玉は一段目と二段目を、それぞれ18手で一周する。36手周期。
    std::vector<std::string> around;
    const auto               step = [&](int f0, char r0, int f1, char r1) {
        const auto square = [](int f, char r) { return std::string(1, char('0' + f)) + r; };
        const auto flip   = [](char r) { return char('a' + 'i' - r); };
        around.push_back(square(f0, r0) + square(f1, r1));
        around.push_back(square(f0, flip(r0)) + square(f1, flip(r1)));
    };
    for (int f = 5; f > 1; --f)
        step(f, 'i', f - 1, 'i');
    step(1, 'i', 1, 'h');
    for (int f = 1; f < 9; ++f)
        step(f, 'h', f + 1, 'h');
    step(9, 'h', 9, 'i');
    for (int f = 9; f > 5; --f)
        step(f, 'i', f - 1, 'i');
    builtin.expect(around.size() == 36, "周期が36手でない");
    builtin.expect(fourth_occurrence(around) == REPETITION_NONE, "36手周期では見つけられないはず");

    const bool ok1 = check.report(), ok2 = builtin.report();
    return ok1 && ok2;
}

// ------------------------------------------------------------
//  反転しても結果が変わらないこと
// ------------------------------------------------------------

bool test_symmetry(const Args& args) {
    std::vector<std::vector<std::string>> rows;
    if (!read_tsv(args.str("in"), rows))
        return false;

    // USI形式の指し手を反転する。筋は必ず、段はrankがtrueのときだけ反転する。
    const auto turn_moves = [](std::vector<std::string> moves, bool rank) {
        for (auto& m : moves)
        {
            for (auto& ch : m)
                if (ch >= '1' && ch <= '9')
                    ch = char('1' + '9' - ch);
                else if (rank && ch >= 'a' && ch <= 'i')
                    ch = char('a' + 'i' - ch);
        }
        std::sort(moves.begin(), moves.end());
        return moves;
    };

    Checker          check("左右反転・先後反転(必要点数も入れ替え)で結果が変わらない");
    std::atomic<u64> by_points{0};
    parallel_for(rows.size(), int(args.num("threads", 4)), [&](usize i, int) {
        const std::string& id  = rows[i][0];
        auto               pos = std::make_unique<Position>();
        RefShogi::Board    b;
        std::string        err;
        if (!check.expect(load(rows[i][1], b, *pos, err), id + " " + err))
            return;
        const RefShogi::Board      mirror = RefShogi::mirrored(b), flip = RefShogi::flipped(b);
        RefShogi::DeclarationNeeds swapped;
        std::swap(swapped.points[0], swapped.points[1]);

        bool points_matter = false;
        for (const Mode mode : Modes)
        {
            RefShogi::SearchCounters c;
            u64                      mismatches = 0;
            const Shallow            base       = solve_independent(b, mode, c);
            Shallow                  turned     = base;

            turned.moves = turn_moves(base.moves, false);
            check.expect(same(solve_independent(mirror, mode, c), turned), id + " 左右反転 独立版 " + mode_name(mode));
            pos->set(RefShogi::to_sfen(mirror) + " 1");
            rule27.prepare(*pos);
            check.expect(same(solve_position(*pos, mode, nullptr, mismatches), turned),
                         id + " 左右反転 Position版 " + mode_name(mode));

            turned.moves = turn_moves(base.moves, true);
            check.expect(same(solve_independent(flip, mode, c, swapped), turned), id + " 先後反転 " + mode_name(mode));
            // 必要点数を入れ替えずに反転すると、先手28点・後手27点の差だけが結果に現れる
            points_matter |= !same(solve_independent(flip, mode, c), turned);
        }
        by_points += points_matter;
    });
    sync_cout << "  必要点数を入れ替えずに先後反転すると結果が変わる局面 " << by_points << sync_endl;
    return check.report();
}

// ------------------------------------------------------------
//  正解データ
// ------------------------------------------------------------

namespace {

constexpr int DeepDepths[] = {4, 6};

// 1局面についての計算結果
struct TruthRow {
    std::string                 id, sfen;
    RefShogi::DeclarationStatus status;
    int                         need_points = 0;
    usize                       legal_moves = 0;
    u64                         perft2      = 0;  // 2手先までの局面数
    Shallow                     shallow[2];       // [モード]
    Deep                        deep[2][2];       // [d = 4, 6][モード]
    RefShogi::SearchCounters    counters;         // d = 0, 2 の全幅探索で起きたこと(両モードの合計)
};

std::string to_json(const TruthRow& r, const u64 (&limits)[2]) {
    std::ostringstream os;
    os << "{\"id\":\"" << r.id << "\",\"sfen\":\"" << r.sfen << "\",\"in_check\":" << (r.status.checked ? "true" : "false")
       << ",\"pieces\":" << r.status.pieces << ",\"points\":" << r.status.points << ",\"legal_moves\":" << r.legal_moves
       << ",\"perft2\":" << r.perft2;
    for (int k = 0; k < 2; ++k)
    {
        const Shallow& s = r.shallow[k];
        os << ",\"" << mode_name(Modes[k]) << "\":{\"d0\":\"" << verdict(s.d0) << "\",\"d2\":\"" << verdict(s.d2) << "\"";
        for (int t = 0; t < 2; ++t)
            if (limits[t] != 0)
                os << ",\"d" << DeepDepths[t] << "\":\"" << name(r.deep[t][k].by_position) << "\"";
        os << ",\"d2_moves\":[" << (s.moves.empty() ? "" : "\"" + join(s.moves, "\",\"") + "\"") << "]";
        for (int t = 0; t < 2; ++t)
            if (limits[t] != 0)
                os << ",\"d" << DeepDepths[t] << "_nodes\":" << r.deep[t][k].nodes << ",\"d" << DeepDepths[t]
                   << "_confirmed\":" << (r.deep[t][k].by_independent != Verdict::Unknown ? "true" : "false");
        os << "}";
    }
    os << "}";
    return os.str();
}

// 仕様書の主張のうち、結果どうしの関係として確かめられるもの
void check_claims(const TruthRow& r, Checker& check) {
    // [モード][d = 0, 2, 4, 6]
    Verdict v[2][4];
    for (int k = 0; k < 2; ++k)
    {
        v[k][0] = r.shallow[k].d0 ? Verdict::Proven : Verdict::Disproven;
        v[k][1] = r.shallow[k].d2 ? Verdict::Proven : Verdict::Disproven;
        v[k][2] = r.deep[0][k].by_position;
        v[k][3] = r.deep[1][k].by_position;
        check.expect(r.shallow[k].d2 == (r.shallow[k].d0 || !r.shallow[k].moves.empty()),
                     r.id + " d=2の結果と、証明につながる初手の有無が合わない");
    }
    const auto contradicts = [](Verdict weaker, Verdict stronger) {
        return weaker == Verdict::Proven && stronger == Verdict::Disproven;
    };
    for (int i = 0; i < 4; ++i)
    {
        // 8章 : dでの証明は、d以上でも証明
        for (int j = i + 1; j < 4; ++j)
            for (int k = 0; k < 2; ++k)
                check.expect(!contradicts(v[k][i], v[k][j]), r.id + " 小さいdの証明が、大きいdで反証になった");
        // 8章 : 厳格モードの証明は、通常モードでも証明
        check.expect(!contradicts(v[0][i], v[1][i]), r.id + " 厳格モードの証明が、通常モードで反証になった");
    }
    const auto &strict_moves = r.shallow[0].moves, &normal_moves = r.shallow[1].moves;
    check.expect(std::includes(normal_moves.begin(), normal_moves.end(), strict_moves.begin(), strict_moves.end()),
                 r.id + " 厳格モードの証明手が、通常モードの証明手に含まれない");

    // 9章 : 厳格モードでは、下限より小さいdで証明されない。(玉は敵陣にいるので king_dist = 0)
    const int need_count = std::max(0, 10 - r.status.pieces);
    const int need_point = std::max(0, r.need_points - r.status.points);
    const int bound      = std::max(2 * need_count, 2 * ((need_point + 9) / 10));
    if (r.status.king_in_camp)
        for (int i = 0; i < 4; ++i)
            check.expect(!(v[0][i] == Verdict::Proven && i * 2 < bound), r.id + " 9章の下限より小さいdで証明された");
}

std::string percentiles(std::vector<u64> v) {
    std::sort(v.begin(), v.end());
    const auto at = [&](usize percent) { return std::to_string(v[(v.size() - 1) * percent / 100]); };
    return "中央値 " + at(50) + " , 90% " + at(90) + " , 最大 " + at(100);
}

}  // namespace

bool make_truth(const Args& args) {
    std::vector<std::vector<std::string>> input;
    if (!read_tsv(args.str("in"), input))
        return false;
    // d = 4 と d = 6 の計算。ノード数の上限が0なら計算しない。上限を超えたものは「不明」になる。
    const u64 limits[2] = {u64(args.num("d4_nodes", 0)), u64(args.num("d6_nodes", 0))};
    // それを完全独立版でも確かめるときの、ノード数の上限
    const u64 independents[2] = {u64(args.num("d4_independent_nodes", 0)), u64(args.num("d6_independent_nodes", 0))};

    Checker valid("局面の妥当性"), agree("2つの参照実装の一致"), rule("DeclarationWin()との一致"),
      claims("仕様書8章・9章の主張");
    std::vector<TruthRow> rows(input.size());
    std::atomic<usize>    done{0};

    parallel_for(input.size(), int(args.num("threads", 4)), [&](usize i, int) {
        TruthRow&       r   = rows[i];
        auto            pos = std::make_unique<Position>();
        RefShogi::Board b;
        std::string     err;
        if (!valid.expect(input[i].size() >= 2 && load(input[i][1], b, *pos, err), input[i][0] + " " + err))
            return;
        r.id          = input[i][0];
        r.sfen        = RefShogi::to_sfen(b) + " 1";
        r.status      = RefShogi::declaration_status(b, b.turn);
        r.need_points = RefShogi::DeclarationNeeds().points[b.turn];

        const auto moves = RefShogi::legal_moves(b);
        r.legal_moves    = moves.size();
        for (const auto& m : moves)
            r.perft2 += RefShogi::legal_moves(RefShogi::apply(b, m)).size();
        u64 perft2 = 0;
        for (Move m : MoveList<LEGAL_ALL>(*pos))
        {
            pos->do_move(m);
            perft2 += MoveList<LEGAL_ALL>(*pos).size();
            pos->undo_move(m);
        }
        agree.expect(perft2 == r.perft2, r.id + " perft(2)");

        u64 mismatches = 0;
        for (int k = 0; k < 2; ++k)
        {
            r.shallow[k]         = solve_independent(b, Modes[k], r.counters);
            const Shallow by_pos = solve_position(*pos, Modes[k], nullptr, mismatches);
            agree.expect(same(r.shallow[k], by_pos), r.id + " " + mode_name(Modes[k]) + " 独立版 "
                                                       + describe(r.shallow[k]) + " / Position版 " + describe(by_pos));
        }
        for (int t = 0; t < 2; ++t)
            for (int k = 0; k < 2 && limits[t] != 0; ++k)
            {
                Deep& d = r.deep[t][k];
                d       = solve_deep(*pos, b, Modes[k], DeepDepths[t], limits[t], independents[t], mismatches);
                if (d.by_position != Verdict::Unknown && d.by_independent != Verdict::Unknown)
                    agree.expect(d.by_position == d.by_independent,
                                 r.id + " " + mode_name(Modes[k]) + " d=" + std::to_string(DeepDepths[t]));
            }
        rule.expect(mismatches == 0, r.id + " 宣言判定の食い違い " + std::to_string(mismatches));
        check_claims(r, claims);

        const usize n = ++done;
        if (limits[0] + limits[1] != 0 && n % 100 == 0)
            sync_cout << "  計算中 " << n << " / " << input.size() << sync_endl;
    });

    const std::string out = args.str("out");
    if (!out.empty())
    {
        std::ofstream os(out, std::ios::binary);
        for (const auto& r : rows)
            if (!r.id.empty())
                os << to_json(r, limits) << "\n";
        if (!os)
        {
            sync_cout << "FAIL 書き込めない: " << out << sync_endl;
            return false;
        }
    }

    RefShogi::SearchCounters total;
    for (const auto& r : rows)
        total.add(r.counters);
    sync_cout << "  局面 " << rows.size() << "\n  d=0,2 の全幅探索(両モードの合計) : ORノード " << total.or_nodes << " , ANDノード "
              << total.and_nodes << " , 相手側の宣言 " << total.opponent_declared << " , 詰み " << total.checkmates
              << " , 王手でない合法手なし " << total.stalemates << " , 宣言側の合法手なし " << total.own_no_moves
              << " , 宣言条件の成立と合法手なしの重なり " << total.declared_without_moves << sync_endl;
    for (int t = 0; t < 2; ++t)
        if (limits[t] != 0)
        {
            std::vector<u64> nodes, ms;
            usize            unknown = 0, confirmed = 0;
            for (const auto& r : rows)
                for (const Deep& d : r.deep[t])
                {
                    nodes.push_back(d.nodes);
                    ms.push_back(d.ms);
                    unknown += d.by_position == Verdict::Unknown;
                    confirmed += d.by_position != Verdict::Unknown && d.by_independent != Verdict::Unknown;
                }
            sync_cout << "  d=" << DeepDepths[t] << " : 確定 " << nodes.size() - unknown << " , 不明(上限で打ち切り) " << unknown
                      << " , 独立版でも確認 " << confirmed << "\n    ノード数 " << percentiles(nodes) << "\n    時間(ms) "
                      << percentiles(ms) << sync_endl;
        }
    const bool ok1 = valid.report(), ok2 = agree.report(), ok3 = rule.report(), ok4 = claims.report();
    return ok1 && ok2 && ok3 && ok4;
}

}  // namespace YaneuraOu::Nyugyoku

#endif  // defined(USER_ENGINE)
