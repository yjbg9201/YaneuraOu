#include "../../../config.h"

#if defined(USER_ENGINE)

#include "stage4_tests.h"

#include <array>
#include <memory>

#include "../../../movegen.h"
#include "../../../usi.h"
#include "position_search.h"
#include "proof_check.h"
#include "random_position.h"
#include "ref_search.h"
#include "solver_args.h"
#include "solver_test_util.h"

namespace YaneuraOu::Nyugyoku {

namespace {

// 参照実装で、宣言条件までの不足分を計算する。
Shortage reference_shortage(const RefShogi::Board& b, RefShogi::Side side) {
    const auto st = RefShogi::declaration_status(b, side);
    Shortage   s;
    s.pieces = std::max(0, 10 - st.pieces);
    s.points = std::max(0, (side == RefShogi::SENTE ? 28 : 27) - st.points);
    for (int row = 0; row < 9; ++row)
        for (int col = 0; col < 9; ++col)
            if (b.sq[row][col] == (side == RefShogi::SENTE ? RefShogi::OU : -RefShogi::OU))
                s.king = std::max(0, side == RefShogi::SENTE ? row - 2 : 6 - row);
    return s;
}

bool same(const Shortage& a, const Shortage& b) { return a.pieces == b.pieces && a.points == b.points && a.king == b.king; }

}  // namespace

// ------------------------------------------------------------
//  下限による枝刈りの根拠
// ------------------------------------------------------------

// 1手ごとに、次の3つを確かめる。これが成り立てば、宣言側の残りの手の数が下限に足りない局面では
// 宣言に届かないことが、残り手数についての帰納法で言える。
//  - 宣言条件が成立している局面の下限は0
//  - 宣言側の1手で、下限は高々1しか減らない
//  - 相手側の1手で、下限は減らない
bool test_shortage(const Args& args) {
    const usize count   = usize(args.num("n", 100000));
    const int   threads = int(args.num("threads", 4));
    const u64   seed    = u64(args.num("seed", 1));

    std::vector<std::vector<std::string>> rows;
    if (!args.str("in").empty() && !read_tsv(args.str("in"), rows))
        return false;

    Checker value("不足分が、独立に計算した値と一致"), zero("宣言できる局面の下限は0"), own("宣言側の1手で減る下限は1まで"),
      other("相手側の1手で、下限は減らない");
    std::atomic<u64> moves{0}, by_pieces{0}, by_king{0}, by_ten{0}, almost{0};

    parallel_for(rows.size() + count, threads, [&](usize i, int) {
        thread_local auto pos = std::make_unique<Position>();
        Rng               rng(seed * 7919 + i);
        RefShogi::Board   b;
        if (i < rows.size())
            b = board_of(rows[i][1]);
        else if (!random_position(rng, b))
            return;
        const std::string sfen = RefShogi::to_sfen(b);
        pos->set(sfen + " 1");
        rule27.prepare(*pos);

        const Color    us = pos->side_to_move();
        const Shortage before[2] = {rule27.shortage(*pos, BLACK), rule27.shortage(*pos, WHITE)};
        for (const Color c : {BLACK, WHITE})
            value.expect(same(before[c], reference_shortage(b, c == BLACK ? RefShogi::SENTE : RefShogi::GOTE)), sfen);
        if (rule27.satisfied(*pos))
            zero.expect(before[us].min_moves() == 0, sfen);
        almost += before[us].min_moves() <= 2;

        for (Move m : MoveList<LEGAL_ALL>(*pos))
        {
            pos->do_move(m);
            const Shortage mine = rule27.shortage(*pos, us), theirs = rule27.shortage(*pos, ~us);
            pos->undo_move(m);
            ++moves;
            const Shortage &m0 = before[us], &t0 = before[~us];
            const std::string where = sfen + " " + to_usi_string(m);
            own.expect(mine.min_moves() >= m0.min_moves() - 1 && mine.pieces + mine.king >= m0.pieces + m0.king - 1
                         && mine.points >= m0.points - 10,
                       where);
            other.expect(theirs.min_moves() >= t0.min_moves() && theirs.pieces >= t0.pieces && theirs.points >= t0.points
                           && theirs.king == t0.king,
                         where);
            by_pieces += mine.pieces < m0.pieces;
            by_king += mine.king < m0.king;
            by_ten += m0.points - mine.points == 10;
        }
    });
    sync_cout << "  局面 " << rows.size() + count << " , 指し手 " << moves << " , 枚数の不足が1減る手 " << by_pieces
              << " , 玉の段が1進む手 " << by_king << " , 点数の不足が10減る手 " << by_ten << " , 下限が2以下の局面 " << almost << sync_endl;
    bool ok = true;
    for (const Checker* c : {&value, &zero, &own, &other})
        ok &= c->report();
    return ok;
}

// ------------------------------------------------------------
//  設定の全組み合わせ
// ------------------------------------------------------------

bool test_options(const Args& args) {
    std::vector<Truth> chosen;
    if (!choose_truth(args, 16, chosen))
        return false;
    const int   dmax    = int(args.num("dmax", 4));
    const int   threads = int(args.num("threads", 4));
    SearchLimits limits;
    limits.nodes = u64(args.num("nodes", 200000));

    Checker agree("設定の全組み合わせと正解データの一致"), proofs("証明木の検査"), budget("不明は、上限に達したときだけ"),
      table_ok("置換表の矛盾なし");
    std::array<std::array<std::atomic<u64>, 3>, OptionPatterns> tally{};  // [設定][結果]
    std::vector<std::unique_ptr<Bench>>                         benches;
    for (int t = 0; t < threads; ++t)
        benches.push_back(std::make_unique<Bench>(usize(4) << 20));

    parallel_for(chosen.size(), threads, [&](usize i, int t) {
        const Truth&          row   = chosen[i];
        Bench&                b     = *benches[usize(t)];
        const RefShogi::Board board = board_of(row.sfen);
        Rng                   rng(i * 31 + 7);
        b.pos->set(row.sfen);
        for (int k = 0; k < 2; ++k)
            for (int di = 1; di < 4 && Depths[di] <= dmax; ++di)
            {
                const Mode    mode  = Modes[k];
                const int     d     = Depths[di];
                const Verdict truth = row.verdict[k][di];
                for (int c = 0; truth != Verdict::Unknown && c < OptionPatterns; ++c)
                {
                    b.solver.set_options(options_of(c, rng));
                    b.solver.clear();
                    const SearchResult r = b.solver.search(*b.pos, mode, d, limits);
                    ++tally[usize(c)][usize(r.verdict)];
                    const std::string where = label(row.id, mode, d) + " " + describe(b.solver.get_options());
                    if (r.verdict == Verdict::Unknown)
                    {
                        budget.expect(r.nodes >= limits.nodes, where);
                        continue;
                    }
                    agree.expect(r.verdict == truth, where + " " + name(r.verdict));
                    Proof proof;
                    if (r.verdict == Verdict::Proven && b.solver.extract_proof(*b.pos, mode, d, proof, limits))
                    {
                        const auto checked = RefShogi::check_proof(board, mode, r.d, proof);
                        proofs.expect(checked.ok, where + " " + checked.error);
                    }
                }
            }
    });
    for (auto& b : benches)
        table_ok.expect(b->solver.transposition_table().contradictions() == 0, "両立しない確定結果が書き込まれた");

    u64 solved = 0, unknown = 0, fewest = ~u64(0);
    for (const auto& y : tally)
    {
        solved += y[0] + y[1];
        unknown += y[2];
        fewest = std::min<u64>(fewest, y[0] + y[1]);
    }
    sync_cout << "  局面 " << chosen.size() << " , 設定 " << OptionPatterns << " 通り , 確定 " << solved << " , 上限 " << limits.nodes
              << " ノードで不明 " << unknown << " , 確定が最も少ない設定でも " << fewest << sync_endl;
    bool ok = true;
    for (const Checker* c : {&agree, &proofs, &budget, &table_ok})
        ok &= c->report();
    return ok;
}

// ------------------------------------------------------------
//  絞り込み
// ------------------------------------------------------------

bool test_filters(const Args& args) {
    std::vector<Truth> chosen;
    if (!choose_truth(args, 4, chosen))
        return false;
    const int   threads = int(args.num("threads", 4));
    // 参照実装のノード数の上限。超えた組は、照合から外して数を示す。
    const u64 ref_nodes         = u64(args.num("ref_nodes", 20000000));
    const u64 independent_nodes = u64(args.num("independent_nodes", 100000));

    constexpr Filter Filters[] = {Filter::None, Filter::CampTo, Filter::CampToPlus};
    Checker refs("絞り込みつきの、2つの参照実装の一致"), agree("絞り込みごとの、参照実装との一致"),
      contain("絞り込みで証明できるなら、広い絞り込みでも証明できる"), inside("証明木は、絞り込みの手だけでできた正しい証明である"),
      mixed("絞り込み・モード・dを混ぜて、同じ置換表を使う"), record("絞り込みと棋譜の条件の組み合わせ"), table_ok("置換表の矛盾なし");
    std::atomic<u64> skipped{0}, confirmed{0}, history_cases{0}, history_changed{0};
    std::atomic<u64> proven[3][4]{}, missed[3][4]{};  // [絞り込み][d]。noneで証明できた数と、そのうち絞り込みで反証になった数

    std::vector<std::unique_ptr<Bench>> benches;
    for (int t = 0; t < threads; ++t)
        benches.push_back(std::make_unique<Bench>(usize(16) << 20));

    parallel_for(chosen.size(), threads, [&](usize i, int t) {
        const Truth&          row   = chosen[i];
        Bench&                b     = *benches[usize(t)];
        const RefShogi::Board board = board_of(row.sfen);
        Rng                   rng(i * 13 + 3);
        b.pos->set(row.sfen);
        rule27.prepare(*b.pos);

        // --- 正解 : 絞り込みなしは正解データ、絞り込みありは参照実装で求める
        Verdict want[3][2][3];
        for (int f = 0; f < 3; ++f)
            for (int k = 0; k < 2; ++k)
                for (int di = 0; di < 3; ++di)
                {
                    Verdict& w = want[f][k][di];
                    w          = row.verdict[k][di];
                    if (f == 0 || di == 0)
                        continue;
                    PositionReferenceSearch search(b.pos->side_to_move(), Modes[k], rule27);
                    search.set_filter(Filters[f]);
                    search.set_node_limit(ref_nodes);
                    const bool ok = search.prove(*b.pos, Depths[di]);
                    w             = ok ? Verdict::Proven : search.aborted() ? Verdict::Unknown : Verdict::Disproven;
                    if (w == Verdict::Unknown)
                    {
                        ++skipped;
                        continue;
                    }
                    const std::string where = label(row.id, Modes[k], Depths[di]) + " " + FilterNames[f];

                    // 完全独立版でも確かめる。(遅いので、ノード数の少ないものだけ)
                    if (search.nodes() <= independent_nodes)
                    {
                        RefShogi::SearchSettings cfg;
                        cfg.mode       = Modes[k];
                        cfg.filter     = Filters[f];
                        cfg.exhaustive = false;
                        RefShogi::ReferenceSearch independent(board.turn, cfg);
                        refs.expect(independent.prove(board, Depths[di]) == ok, where);
                        ++confirmed;
                    }
                    // camp_toの手はcamp_to_plusに、camp_to_plusの手は全合法手に含まれる
                    contain.expect(w != Verdict::Proven || row.verdict[k][di] == Verdict::Proven, where + " だけで証明");
                    contain.expect(f != 2 || want[1][k][di] != Verdict::Proven || w == Verdict::Proven, where + " だけで反証");
                    if (row.verdict[k][di] == Verdict::Proven)
                    {
                        ++proven[f][di];
                        missed[f][di] += w == Verdict::Disproven;
                    }
                }

        // --- 1件ごとに置換表を消して照合し、証明木も調べる
        const auto solve = [&](int f, int k, int di, Checker& check, const std::string& note) {
            if (want[f][k][di] == Verdict::Unknown)
                return;
            const auto        r     = b.solver.search(*b.pos, Modes[k], Depths[di], {});
            const std::string where = label(row.id, Modes[k], Depths[di]) + " " + note + describe(b.solver.get_options());
            check.expect(r.verdict == want[f][k][di] && r.filter == Filters[f], where + " " + name(r.verdict));
            Proof proof;
            if (r.verdict != Verdict::Proven)
                return;
            if (!inside.expect(b.solver.extract_proof(*b.pos, Modes[k], Depths[di], proof, {}), where + " 証明木を取り出せない"))
                return;
            // 検査器は絞り込みを知らないので、合格すれば、絞り込みなしでも正しい証明である
            const auto checked = RefShogi::check_proof(board, Modes[k], r.d, proof);
            inside.expect(checked.ok, where + " " + checked.error);
            for (const auto& [sfen, step_] : proof)
            {
                const RefShogi::Board at = board_of(sfen);
                bool                  ok = false;
                for (const auto& m : RefShogi::legal_moves(at))
                    ok |= RefShogi::to_usi(m) == step_.move && RefShogi::passes_filter(at, m, Filters[f]);
                inside.expect(ok, where + " 絞り込みの外の手 " + sfen + " " + step_.move);
            }
        };
        const auto use = [&](int f) {
            SolverOptions o = options_of(rng.below(OptionPatterns), rng);
            o.direct = o.mobility = true;  // 遅い組み合わせを避ける。(組み合わせの網羅はtest_optionsで行う)
            o.filter              = Filters[f];
            b.solver.set_options(o);
        };
        for (int f = 1; f < 3; ++f)
            for (int k = 0; k < 2; ++k)
                for (int di = 0; di < 3; ++di)
                {
                    use(f);
                    b.solver.clear();
                    solve(f, k, di, agree, "");
                }

        // --- 最小のdを求める反復でも、同じ結果になる
        for (int f = 1; f < 3; ++f)
            for (int k = 0; k < 2; ++k)
            {
                int best = 0;
                while (best < 3 && want[f][k][best] == Verdict::Disproven)
                    ++best;
                if (best < 3 && want[f][k][best] == Verdict::Unknown)
                    continue;
                use(f);
                b.solver.clear();
                const auto r = b.solver.search_shortest(*b.pos, Modes[k], 4, {});
                agree.expect(r.filter == Filters[f] && (best == 3 ? r.verdict == Verdict::Disproven && r.d == 4
                                                                  : r.verdict == Verdict::Proven && r.d == Depths[best]),
                             label(row.id, Modes[k], r.d) + " 最小のd " + FilterNames[f] + " " + name(r.verdict));
            }

        // --- 置換表を消さずに、順序と設定を変えながら全部を解く。反証が、ほかの絞り込みに流用されれば食い違う
        struct Job {
            int f, k, di;
        };
        std::vector<Job> jobs;
        for (int f = 0; f < 3; ++f)
            for (int k = 0; k < 2; ++k)
                for (int di = 0; di < 3; ++di)
                    jobs.push_back({f, k, di});
        for (int round = 0; round < 3; ++round)
        {
            for (usize n = jobs.size(); n > 1; --n)
                std::swap(jobs[n - 1], jobs[usize(rng.below(int(n)))]);
            b.solver.clear();
            for (const Job& j : jobs)
            {
                use(j.f);
                solve(j.f, j.k, j.di, mixed, "混在 ");
            }
        }

        // --- 棋譜の条件との組み合わせ : 証明につながる手の直後の局面を、3回現れたことにする
        for (int f = 1; f < 3; ++f)
            for (int k = 0; k < 2; ++k)
            {
                if (want[f][k][1] != Verdict::Proven || want[f][k][0] == Verdict::Proven)
                    continue;
                RefShogi::SearchSettings cfg;
                cfg.mode   = Modes[k];
                cfg.filter = Filters[f];
                std::vector<std::string> after;
                for (const auto& m : RefShogi::ReferenceSearch(board.turn, cfg).proving_moves(board, 2))
                    after.push_back(RefShogi::to_sfen(RefShogi::apply(board, m)));
                History all, one;
                for (const auto& sfen : after)
                    all[sfen] = 3;
                one[after[usize(rng.below(int(after.size())))]] = 3;
                for (const History* h : {&one, &all})
                    for (const int di : {1, 2})
                    {
                        PositionReferenceSearch search(b.pos->side_to_move(), Modes[k], rule27, h);
                        search.set_filter(Filters[f]);
                        search.set_node_limit(ref_nodes);
                        const bool ok = search.prove(*b.pos, Depths[di]);
                        if (search.aborted())
                            continue;
                        use(f);
                        b.solver.set_history(*h);
                        const auto r = b.solver.search(*b.pos, Modes[k], Depths[di], {});
                        record.expect(r.verdict == (ok ? Verdict::Proven : Verdict::Disproven),
                                      label(row.id, Modes[k], Depths[di]) + " " + FilterNames[f] + " " + name(r.verdict));
                        ++history_cases;
                        history_changed += !ok;
                    }
                b.solver.set_history({});
            }
    });
    for (auto& b : benches)
        table_ok.expect(b->solver.transposition_table().contradictions() == 0, "両立しない確定結果が書き込まれた");

    sync_cout << "  局面 " << chosen.size() << " , 完全独立版でも確かめた組 " << confirmed << " , 参照実装が上限に達して外した組 " << skipped
              << " , 棋譜の条件を加えた探索 " << history_cases << "(うち反証に変わった " << history_changed << ")" << sync_endl;
    for (int f = 1; f < 3; ++f)
        for (int di = 1; di < 3; ++di)
            sync_cout << "  " << FilterNames[f] << " d=" << Depths[di] << " : 絞り込みなしで証明できた " << proven[f][di]
                      << " 件のうち、見逃し " << missed[f][di] << " 件" << sync_endl;
    bool ok = true;
    for (const Checker* c : {&refs, &contain, &agree, &inside, &mixed, &record, &table_ok})
        ok &= c->report();
    return ok;
}

}  // namespace YaneuraOu::Nyugyoku

#endif  // defined(USER_ENGINE)
