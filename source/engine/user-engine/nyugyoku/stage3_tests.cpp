#include "../../../config.h"

#if defined(USER_ENGINE)

#include "stage3_tests.h"

#include <algorithm>
#include <memory>

#include "../../../movegen.h"
#include "../../../usi.h"
#include "position_search.h"
#include "proof_check.h"
#include "solver_args.h"
#include "solver_test_util.h"

namespace YaneuraOu::Nyugyoku {

// ------------------------------------------------------------
//  置換表の流用規則
// ------------------------------------------------------------

bool test_transposition(const Args&) {
    Checker  check("置換表の流用規則(8章)");
    HASH_KEY key, other;
    key.set(0x123456789ABCDEF0ULL, 0x0FEDCBA987654321ULL);
    other.set(0x123456789ABCDEF0ULL, 0x0FEDCBA987654320ULL);  // 下位64bitが同じで、上位だけ違う

    const auto is = [](const std::optional<Numbers>& n, const char* want) {
        return std::string(!n ? "未展開" : n->proven() ? "証明" : n->disproven() ? "反証" : "途中") == want;
    };
    const Move16 move = make_move16(SQ_55, SQ_54);

    // 書き込んだ1件から、(モード, d)ごとに何が読めるかを調べる。
    // 期待値の並びは、厳格 d=2,4,6 , 通常 d=2,4,6
    struct Case {
        const char* what;
        Mode        mode;
        Numbers     n;
        const char* want[6];
    };
    const Case cases[] = {
      {"厳格d4の証明", Mode::Strict, ProvenNumbers, {"未展開", "証明", "証明", "未展開", "証明", "証明"}},
      {"通常d4の証明", Mode::Normal, ProvenNumbers, {"未展開", "未展開", "未展開", "未展開", "証明", "証明"}},
      {"厳格d4の反証", Mode::Strict, DisprovenNumbers, {"反証", "反証", "未展開", "未展開", "未展開", "未展開"}},
      {"通常d4の反証", Mode::Normal, DisprovenNumbers, {"反証", "反証", "未展開", "反証", "反証", "未展開"}},
      {"厳格d4の途中の値", Mode::Strict, {7, 9}, {"未展開", "途中", "未展開", "未展開", "未展開", "未展開"}},
      {"通常d4の途中の値", Mode::Normal, {7, 9}, {"未展開", "未展開", "未展開", "未展開", "途中", "未展開"}},
    };
    for (const Case& c : cases)
    {
        TranspositionTable table(4096);
        table.store(key, c.mode, 4, c.n, move, 1);
        for (int i = 0; i < 6; ++i)
            check.expect(is(table.probe(key, Modes[i / 3], 2 + i % 3 * 2), c.want[i]),
                         std::string(c.what) + " → " + label("", Modes[i / 3], 2 + i % 3 * 2) + " は " + c.want[i] + " のはず");
        check.expect(is(table.probe(other, c.mode, 4), "未展開"), std::string(c.what) + " が、上位64bitだけ違うキーで読めた");
        for (int i = 0; i < 6; ++i)
        {
            const auto at = table.proven_at(key, Modes[i / 3], 2 + i % 3 * 2);
            check.expect(at.has_value() == (std::string(c.want[i]) == "証明"), std::string(c.what) + " のproven_at()");
            check.expect(!at || (at->d == 4 && at->move == move), std::string(c.what) + " の証明の手");
        }
    }

    // 途中の値を書いても、確定した結果は消えない。複数の確定結果は、いちばん広い範囲で残る。
    TranspositionTable table(4096);
    table.store(key, Mode::Strict, 6, ProvenNumbers, move, 1);
    table.store(key, Mode::Strict, 2, DisprovenNumbers, Move16::none(), 1);
    table.store(key, Mode::Strict, 4, {3, 5}, Move16::none(), 1);
    check.expect(is(table.probe(key, Mode::Strict, 6), "証明") && is(table.probe(key, Mode::Strict, 2), "反証")
                   && is(table.probe(key, Mode::Strict, 4), "途中"),
                 "確定結果と途中の値が共存するはず");
    table.store(key, Mode::Strict, 4, ProvenNumbers, move, 1);
    check.expect(table.proven_at(key, Mode::Strict, 6)->d == 4, "証明できた最小のdに更新されるはず");
    table.store(key, Mode::Strict, 6, ProvenNumbers, Move16::none(), 1);
    check.expect(table.proven_at(key, Mode::Strict, 6)->d == 4, "大きいdの証明で、小さいdの証明が消えないはず");
    check.expect(table.contradictions() == 0, "矛盾はないはず");
    // 両立しない結果は、見つけて数える
    table.store(key, Mode::Normal, 4, DisprovenNumbers, Move16::none(), 1);
    check.expect(table.contradictions() != 0, "厳格d4の証明と通常d4の反証は両立しないので、見つかるはず");
    return check.report();
}

// ------------------------------------------------------------
//  検査器が、誤った証明を拒否すること
// ------------------------------------------------------------

bool test_proof_check(const Args&) {
    Checker check("証明木の検査器は、誤った証明を拒否する");

    // 正しい証明を作り、それを1か所ずつ壊す。局面は手作り局面から。
    const std::string h20 = "R3R2BB/G2SGSSGG/4K4/4p4/9/pppp1pppp/2nn1nn2/ll2s2ll/4k4 b 9p 1";        // 厳格d=4で証明
    const std::string h13 = "7GK/7GS/9/9/9/9/9/6+R2/8k b R2b2g3s4n4l18p 1";                          // 通常d=2で証明(詰み)
    const std::string h21 = "+P+P4+PGK/+P+P4+PGS/6+P+P+P/9/9/9/s+l+nr1r3/sg+n6/kg+l6 b 2BS4P2l2n5p 1";  // 相手が先に宣言できる

    Bench      t(usize(16) << 20);
    const auto prove = [&](const std::string& sfen, Mode mode, int d) {
        Proof proof;
        t.pos->set(sfen);
        const bool ok = t.solver.search(*t.pos, mode, d, {}).verdict == Verdict::Proven
                     && t.solver.extract_proof(*t.pos, mode, d, proof, {});
        check.expect(ok, "証明を作れるはず: " + sfen);
        return proof;
    };
    const auto accepts = [](const std::string& sfen, Mode mode, int d, const Proof& proof,
                            const RefShogi::DeclarationNeeds& needs = {}, const History* history = nullptr) {
        return RefShogi::check_proof(board_of(sfen), mode, d, proof, needs, history).ok;
    };

    const Proof king_walk = prove(h20, Mode::Strict, 4);
    check.expect(accepts(h20, Mode::Strict, 4, king_walk), "正しい証明は受け入れる");
    check.expect(accepts(h20, Mode::Normal, 4, king_walk), "厳格モードの証明は、通常モードでも受け入れる");
    check.expect(accepts(h20, Mode::Strict, 6, king_walk), "残り手数に余裕があっても受け入れる");
    check.expect(!accepts(h20, Mode::Strict, 2, king_walk), "残り手数が足りなければ拒否する");
    check.expect(!accepts(h20, Mode::Strict, 4, {}), "空の証明は拒否する");

    const std::string root = RefShogi::to_sfen(board_of(h20));
    for (const auto& [sfen, step] : king_walk)
    {
        Proof broken = king_walk;
        broken.erase(sfen);
        check.expect(!accepts(h20, Mode::Strict, 4, broken), "続きが1つ欠けた証明は拒否する");
        broken          = king_walk;
        broken[sfen].d += 2;
        check.expect(!accepts(h20, Mode::Strict, 4, broken), "残り手数を2増やした証明は拒否する");
        broken             = king_walk;
        broken[sfen].move = "1a1b";
        check.expect(!accepts(h20, Mode::Strict, 4, broken), "合法手でない手を含む証明は拒否する");
        // 証明につながらない手に差し替える。(続きの局面が証明に載っていないので、拒否される)
        for (const auto& m : RefShogi::legal_moves(board_of(sfen)))
            if (RefShogi::to_usi(m) != step.move)
            {
                broken             = king_walk;
                broken[sfen].move = RefShogi::to_usi(m);
                if (!accepts(h20, Mode::Strict, 4, broken))
                    continue;
                // 受け入れたなら、その手でも本当に証明できるはず
                t.pos->set(sfen + " 1");
                rule27.prepare(*t.pos);
                PositionReferenceSearch ref(t.pos->side_to_move(), Mode::Strict, rule27);
                const auto              good = ref.proving_moves(*t.pos, step.d);
                check.expect(std::find(good.begin(), good.end(), RefShogi::to_usi(m)) != good.end(),
                             "証明にならない手を受け入れた: " + sfen + " " + RefShogi::to_usi(m));
            }
    }

    const Proof mate = prove(h13, Mode::Normal, 2);
    check.expect(accepts(h13, Mode::Normal, 2, mate), "詰みで終わる証明は、通常モードで受け入れる");
    check.expect(!accepts(h13, Mode::Strict, 2, mate), "詰みで終わる証明は、厳格モードでは拒否する");

    // 相手が先に宣言できることを見落とした証明。必要点数を変えて作り、本来の点数で検査する。
    {
        RefShogi::DeclarationNeeds lenient;
        lenient.points = {28, 99};  // 後手は宣言できないことにする
        const DeclarationBySpec wrong_rule(lenient);
        Bench                   w(usize(16) << 20, {}, wrong_rule);
        Proof                   proof;
        w.pos->set(h21);
        check.expect(w.solver.search(*w.pos, Mode::Strict, 4, {}).verdict == Verdict::Proven
                       && w.solver.extract_proof(*w.pos, Mode::Strict, 4, proof, {}),
                     "後手が宣言できなければ、証明できるはず");
        check.expect(accepts(h21, Mode::Strict, 4, proof, lenient), "同じ条件なら受け入れる");
        check.expect(!accepts(h21, Mode::Strict, 4, proof), "相手が先に宣言できる証明は拒否する");
    }

    // 棋譜に3回現れた局面を通る証明
    {
        RefShogi::Board after = board_of(h20);
        for (const auto& m : RefShogi::legal_moves(after))
            if (RefShogi::to_usi(m) == king_walk.at(root).move)
            {
                after = RefShogi::apply(after, m);
                break;
            }
        const History twice = {{RefShogi::to_sfen(after), 2}}, thrice = {{RefShogi::to_sfen(after), 3}};
        check.expect(accepts(h20, Mode::Strict, 4, king_walk, {}, &twice), "2回現れた局面を通る証明は受け入れる");
        check.expect(!accepts(h20, Mode::Strict, 4, king_walk, {}, &thrice), "3回現れた局面を通る証明は拒否する");
    }
    return check.report();
}

// ------------------------------------------------------------
//  上限と停止
// ------------------------------------------------------------

bool test_limits(const Args&) {
    Checker check("上限と停止の指示では、反証ではなく不明を返す");
    // 手作り局面H02。厳格d=2で証明できる。d=6は、上限なしでは解き終わらない局面H03を使う。
    const std::string easy = "+R+B5GK/2+P+P+P1SGS/9/9/9/9/9/9/4k4 b R6Pb2g2s4n4l9p 1";
    const std::string hard = "+R+B5GK/1+P+P+P+P1SGS/9/9/9/9/9/9/4k4 b R4Pb2g2s4n4l10p 1";
    Bench             t(usize(16) << 20);

    SearchLimits by_time;
    by_time.milliseconds = 100;
    t.pos->set(hard);
    const auto slow = t.solver.search(*t.pos, Mode::Normal, 6, by_time);
    check.expect(slow.verdict == Verdict::Unknown, "100ミリ秒では解けないので不明のはず");
    check.expect(slow.milliseconds >= 100 && slow.milliseconds < 300, "100ミリ秒ほどで戻るはず: " + std::to_string(slow.milliseconds));

    SearchLimits by_nodes;
    by_nodes.nodes  = 10000;
    const auto few = t.solver.search(*t.pos, Mode::Normal, 6, by_nodes);
    check.expect(few.verdict == Verdict::Unknown && few.nodes >= 10000 && few.nodes < 12000, "1万ノードほどで戻り、不明のはず");
    const auto shortest = t.solver.search_shortest(*t.pos, Mode::Normal, 6, by_nodes);
    check.expect(shortest.verdict == Verdict::Unknown && shortest.nodes < 13000, "反復全体でも、1万ノードほどで不明のはず");

    std::atomic<bool> stop{true};
    SearchLimits      by_flag;
    by_flag.stop = &stop;
    t.pos->set(easy);
    check.expect(t.solver.search(*t.pos, Mode::Strict, 2, by_flag).verdict == Verdict::Unknown, "停止の指示があれば不明のはず");
    check.expect(t.solver.search(*t.pos, Mode::Strict, 0, by_flag).verdict == Verdict::Disproven, "d=0は探索しないので、確定するはず");
    stop = false;
    check.expect(t.solver.search(*t.pos, Mode::Strict, 2, by_flag).verdict == Verdict::Proven, "停止の指示がなければ証明できるはず");
    return check.report();
}

// ------------------------------------------------------------
//  正解データとの照合
// ------------------------------------------------------------

bool test_dfpn_truth(const Args& args) {
    std::vector<Truth> chosen;
    if (!choose_truth(args, 1, chosen))
        return false;
    const int   dmax    = int(args.num("dmax", 4));
    const u64   d6nodes = u64(args.num("d6_nodes", 20000000));
    const usize table   = usize(args.num("tt_mb", 64)) << 20;
    const int   threads = int(args.num("threads", 4));
    // cold    : 1件ごとに置換表を消す
    // warm    : 置換表を消さず、厳格→通常、dの小さい順
    // reverse : 置換表を消さず、通常→厳格、dの大きい順
    const std::string order = args.str("order", "cold");
    SolverOptions     options;
    if (!parse_solver_options(args, options))
        return false;

    Checker agree("df-pnと正解データの一致"), moves("d=2で返した手が、証明につながる手である"), proofs("証明木の検査"),
      table_ok("置換表の矛盾なし");
    std::vector<std::unique_ptr<Bench>> benches;
    for (int t = 0; t < threads; ++t)
        benches.push_back(std::make_unique<Bench>(table, options));

    struct Tally {
        std::vector<u64> nodes, ms;
        u64              proven = 0, disproven = 0, unknown = 0;
        u64              beyond = 0;  // 正解データでは不明なのに、確定した
    } tally[4];
    std::mutex       mtx;
    std::atomic<u64> proof_nodes{0}, proof_replies{0}, declared{0}, mates{0}, largest{0};
    std::atomic<usize> done{0};

    parallel_for(chosen.size(), threads, [&](usize i, int t) {
        const Truth& row = chosen[i];
        Bench&       b   = *benches[usize(t)];
        b.pos->set(row.sfen);
        const RefShogi::Board board = board_of(row.sfen);

        struct Job {
            int k, di;
        };
        std::vector<Job> jobs;
        for (int k = 0; k < 2; ++k)
            for (int di = 0; di < 4 && Depths[di] <= dmax; ++di)
                jobs.push_back({k, di});
        if (order == "reverse")
            std::reverse(jobs.begin(), jobs.end());

        for (const Job& job : jobs)
        {
            const Mode    mode  = Modes[job.k];
            const int     d     = Depths[job.di];
            const Verdict truth = row.verdict[job.k][job.di];
            if (order == "cold")
                b.solver.clear();

            SearchLimits limits;
            limits.nodes         = d == 6 ? d6nodes : 0;
            const SearchResult r = b.solver.search(*b.pos, mode, d, limits);
            {
                std::lock_guard<std::mutex> lock(mtx);
                Tally&                      y = tally[job.di];
                y.nodes.push_back(r.nodes);
                y.ms.push_back(r.milliseconds);
                ++(r.verdict == Verdict::Proven ? y.proven : r.verdict == Verdict::Disproven ? y.disproven : y.unknown);
                y.beyond += truth == Verdict::Unknown && r.verdict != Verdict::Unknown;
            }
            // d=6は、どちらかが不明なら比べられない。d=4までは、不明であってはならない。
            if (d <= 4 || (r.verdict != Verdict::Unknown && truth != Verdict::Unknown))
                agree.expect(r.verdict == truth, label(row.id, mode, d) + " df-pn " + name(r.verdict) + " / 正解 " + name(truth));
            if (r.verdict != Verdict::Proven)
                continue;

            // 最初の一手
            const std::string move = to_usi_string(r.move);
            const auto&       good = row.d2_moves[job.k];
            if (row.verdict[job.k][0] == Verdict::Proven)
                moves.expect(r.move == Move::win() && r.d == 0, label(row.id, mode, d) + " 今すぐ宣言するはずが " + move);
            else if (r.d == 2)
                moves.expect(std::find(good.begin(), good.end(), move) != good.end(), label(row.id, mode, d) + " " + move);

            // 証明木
            Proof proof;
            if (!proofs.expect(b.solver.extract_proof(*b.pos, mode, d, proof, {}), label(row.id, mode, d) + " 証明木を取り出せない"))
                continue;
            const auto checked = RefShogi::check_proof(board, mode, r.d, proof);
            proofs.expect(checked.ok, label(row.id, mode, d) + " " + checked.error);
            proof_nodes += checked.or_nodes;
            proof_replies += checked.replies;
            declared += checked.declared;
            mates += checked.mates;
            for (u64 cur = largest; cur < proof.size() && !largest.compare_exchange_weak(cur, proof.size());)
            {}
        }
        const usize n = ++done;
        if (n % 200 == 0)
            sync_cout << "  計算中 " << n << " / " << chosen.size() << sync_endl;
    });
    for (auto& b : benches)
        table_ok.expect(b->solver.transposition_table().contradictions() == 0, "両立しない確定結果が書き込まれた");

    sync_cout << "  局面 " << chosen.size() << " , 置換表の使い方 " << order << " , " << describe(options) << sync_endl;
    for (int di = 0; di < 4 && Depths[di] <= dmax; ++di)
        sync_cout << "  d=" << Depths[di] << " : 証明 " << tally[di].proven << " , 反証 " << tally[di].disproven << " , 不明 "
                  << tally[di].unknown << " , 正解データが不明なのに確定 " << tally[di].beyond << "\n"
                  << "    ノード数 " << percentiles(tally[di].nodes) << "\n    時間(ms) " << percentiles(tally[di].ms) << sync_endl;
    sync_cout << "  検査した証明木 : ORノード " << proof_nodes << " , 応手 " << proof_replies << " , 宣言で終わる末端 " << declared
              << " , 詰みで終わる末端 " << mates << " , 最大の証明木のORノード " << largest << sync_endl;
    const bool ok1 = agree.report(), ok2 = moves.report(), ok3 = proofs.report(), ok4 = table_ok.report();
    return ok1 && ok2 && ok3 && ok4;
}

// ------------------------------------------------------------
//  誤りが出やすい状況
// ------------------------------------------------------------

bool test_dfpn_conditions(const Args& args) {
    std::vector<Truth> chosen;
    if (!choose_truth(args, 4, chosen))
        return false;
    const int   threads = int(args.num("threads", 4));
    const usize big     = usize(16) << 20;
    SolverOptions options;
    if (!parse_solver_options(args, options))
        return false;

    Checker small("極端に小さい置換表"), resumed("途中で打ち切ってから、同じ置換表で再開"), roles("宣言側を入れ替えて、同じ置換表を使う"),
      record("棋譜の条件を変えながら、同じ置換表を使う"), flipped("先後反転(必要点数も入れ替え)"), shortest("最小のdを求める反復"),
      table_ok("置換表の矛盾なし");
    std::atomic<u64> cut{0}, cut_unknown{0}, history_cases{0}, changed_by_history{0}, role_cases{0}, role_proven{0};

    RefShogi::DeclarationNeeds swapped;
    std::swap(swapped.points[0], swapped.points[1]);
    const DeclarationBySpec swapped_rule(swapped);

    struct Kit {
        Kit(usize big, const SolverOptions& o, const DeclarationRule& other) :
            tiny(4096, o), shared(big, o), flip(big, o, other) {}
        Bench tiny, shared, flip;
    };
    std::vector<std::unique_ptr<Kit>> kits;
    for (int t = 0; t < threads; ++t)
        kits.push_back(std::make_unique<Kit>(big, options, swapped_rule));

    parallel_for(chosen.size(), threads, [&](usize i, int t) {
        const Truth&          row   = chosen[i];
        Kit&                  kit   = *kits[usize(t)];
        const RefShogi::Board board = board_of(row.sfen);
        Rng                   rng(i * 7 + 5);
        Bench&                s = kit.shared;

        for (int k = 0; k < 2; ++k)
        {
            const Mode mode = Modes[k];

            // 極端に小さい置換表(84要素)でも、結果と証明木は正しい
            for (const int di : {1, 2})
            {
                kit.tiny.pos->set(row.sfen);
                SearchLimits limits;
                limits.nodes = di == 2 ? 3000000 : 0;
                const auto r = kit.tiny.solver.search(*kit.tiny.pos, mode, Depths[di], limits);
                if (r.verdict == Verdict::Unknown)
                    continue;
                small.expect(r.verdict == row.verdict[k][di], label(row.id, mode, Depths[di]) + " " + name(r.verdict));
                Proof proof;
                if (r.verdict == Verdict::Proven && kit.tiny.solver.extract_proof(*kit.tiny.pos, mode, Depths[di], proof, limits))
                    small.expect(RefShogi::check_proof(board, mode, Depths[di], proof).ok, label(row.id, mode, Depths[di]) + " 証明木");
            }

            // 途中で打ち切ったときは、不明か、正しい結果を返す。そのあと同じ置換表で最後まで解けば、正しい結果になる。
            // 打ち切りの後始末を誤ると、調べ終えていない節が反証として置換表に残る。それが結果に表れるのは、
            // 証明に関わる節を調べている最中に打ち切ったときなので、解き終わる間際を多めに選ぶ。
            // 打ち切られる場所は設定によって変わるので、指定の設定のほかに、無作為に選んだ設定でも調べる。
            s.pos->set(row.sfen);
            for (int variant = 0; variant < 6; ++variant)
            {
                SolverOptions o = options;
                if (variant >= 2)
                {
                    o        = options_of(rng.below(OptionPatterns), rng);
                    o.direct = variant >= 4;
                }
                s.solver.set_options(o);
                const int     d     = variant % 2 == 0 ? 4 : 6;
                const Verdict truth = row.verdict[k][d / 2];
                if (truth == Verdict::Unknown)
                    continue;
                SearchLimits cap;
                cap.nodes = 100000;
                s.solver.clear();
                const auto  full  = s.solver.search(*s.pos, mode, d, cap);
                const u64   whole = full.nodes;
                const auto  where = label(row.id, mode, d) + " " + describe(o) + " ";
                resumed.expect(full.verdict == truth || (full.verdict == Verdict::Unknown && whole >= cap.nodes), where + name(full.verdict));
                for (int n = 0; full.verdict != Verdict::Unknown && whole > 1 && n < 9; ++n)
                {
                    SearchLimits limits;
                    const u64    span = n % 3 == 0 ? whole : std::min<u64>(whole, n % 3 == 1 ? 3000 : 300);
                    limits.nodes      = std::max<u64>(1, whole - rng.next() % span);
                    s.solver.clear();
                    const auto r = s.solver.search(*s.pos, mode, d, limits);
                    ++cut;
                    cut_unknown += r.verdict == Verdict::Unknown;
                    const auto at = where + std::to_string(limits.nodes) + "ノードで打ち切り";
                    resumed.expect(r.verdict == Verdict::Unknown || r.verdict == truth, at + " " + name(r.verdict));
                    const auto again = s.solver.search(*s.pos, mode, d, {});
                    resumed.expect(again.verdict == truth, at + "、再開 " + name(again.verdict));
                }
            }
            s.solver.set_options(options);
            s.solver.clear();

            // 最小のd
            const auto r    = s.solver.search_shortest(*s.pos, mode, 4, {});
            int        best = 0;
            while (best < 3 && row.verdict[k][best] == Verdict::Disproven)
                ++best;
            shortest.expect(best == 3 ? r.verdict == Verdict::Disproven && r.d == 4
                                      : r.verdict == Verdict::Proven && r.d == Depths[best],
                            label(row.id, mode, r.d) + " " + name(r.verdict));

            // 先後反転
            kit.flip.solver.clear();
            kit.flip.pos->set(RefShogi::to_sfen(RefShogi::flipped(board)) + " 1");
            for (const int di : {0, 1, 2})
            {
                const auto f = kit.flip.solver.search(*kit.flip.pos, mode, Depths[di], {});
                flipped.expect(f.verdict == row.verdict[k][di], label(row.id, mode, Depths[di]) + " " + name(f.verdict));
                Proof proof;
                if (f.verdict == Verdict::Proven)
                    flipped.expect(kit.flip.solver.extract_proof(*kit.flip.pos, mode, Depths[di], proof, {})
                                     && RefShogi::check_proof(RefShogi::flipped(board), mode, Depths[di], proof, swapped).ok,
                                   label(row.id, mode, Depths[di]) + " 証明木");
            }
        }

        // 宣言側の入れ替え : 1手進めて、直前の探索ではANDノードだった局面を、相手側を宣言側とするルートとして解く。
        // 置換表は消さない。取り違えが結果に表れるのは、次の2つの場合なので、それを狙って手を選ぶ。
        //  - 宣言側の証明につながる手の直後 : 「証明」が、相手側の証明として読まれてしまう
        //  - 相手側に証明がある局面         : 「反証」が、相手側の反証として読まれてしまう
        s.solver.clear();
        s.pos->set(row.sfen);
        std::vector<Move> first_moves;
        for (const Mode mode : Modes)
        {
            // 最小のdから解くと、証明が「残り1手」のような小さい残り手数で記録され、流用される範囲が広くなる
            const auto r = s.solver.search_shortest(*s.pos, mode, 4, {});
            if (r.verdict == Verdict::Proven && r.move != Move::win())
                first_moves.push_back(r.move);
        }
        const auto by_reference = [&](Mode mode, int d) {
            PositionReferenceSearch ref(s.pos->side_to_move(), mode, rule27);
            ref.set_node_limit(300000);
            return ref.prove(*s.pos, d) ? Verdict::Proven : ref.aborted() ? Verdict::Unknown : Verdict::Disproven;
        };
        int opponent_wins = 0;
        for (Move m : MoveList<LEGAL_ALL>(*s.pos))
        {
            const bool pick = rng.chance(2);
            s.pos->do_move(m);
            const bool wins = opponent_wins < 3 && !rule27.satisfied(*s.pos) && by_reference(Mode::Normal, 2) == Verdict::Proven;
            s.pos->undo_move(m);
            opponent_wins += wins;
            if (pick || wins)
                first_moves.push_back(m);
        }
        for (const Move m : first_moves)
        {
            s.pos->do_move(m);
            for (const Mode mode : Modes)
                for (const int d : {0, 2, 4})
                {
                    const Verdict want = by_reference(mode, d);
                    if (want == Verdict::Unknown)
                        continue;
                    ++role_cases;
                    role_proven += want == Verdict::Proven;
                    roles.expect(s.solver.search(*s.pos, mode, d, {}).verdict == want,
                                 label(row.id, mode, d) + " 1手後の局面 " + s.pos->sfen(-1));
                }
            s.pos->undo_move(m);
        }

        // 棋譜の条件 : 証明に関わる局面を「n回現れた」ことにして、参照実装と比べる。置換表は消さない。
        // 条件を戻したら、結果も元に戻る。
        s.solver.clear();
        s.pos->set(row.sfen);
        for (int k = 0; k < 2; ++k)
        {
            const Mode  mode = Modes[k];
            const auto& good = row.d2_moves[k];
            if (row.verdict[k][1] != Verdict::Proven || good.empty())
                continue;

            // 証明につながる初手すべてについて、指した直後の局面と、その後の応手で生じる局面を1つずつ
            std::vector<std::string> after_moves, after_replies;
            for (const auto& m : RefShogi::legal_moves(board))
                if (std::binary_search(good.begin(), good.end(), RefShogi::to_usi(m)))
                {
                    const auto next    = RefShogi::apply(board, m);
                    const auto replies = RefShogi::legal_moves(next);
                    after_moves.push_back(RefShogi::to_sfen(next));
                    if (!replies.empty())
                        after_replies.push_back(RefShogi::to_sfen(RefShogi::apply(next, replies[usize(rng.below(int(replies.size())))])));
                }
            const auto marked = [](const std::vector<std::string>& sfens, int count) {
                History h;
                for (const auto& sfen : sfens)
                    h[sfen] = count;
                return h;
            };
            const History variants[] = {
              {},
              marked(after_moves, 2),                                          // 2回までなら影響しない
              marked(after_moves, 3),                                          // 証明につながる手がすべて反証になる
              marked(after_replies, 2),
              marked(after_replies, 4),                                        // どの手にも、反証になる応手がある
              marked({after_moves[usize(rng.below(int(after_moves.size())))]}, 3),  // 1つだけ塞ぐ
              {},
            };
            for (const History& history : variants)
                for (const int d : {2, 4})
                {
                    PositionReferenceSearch ref(s.pos->side_to_move(), mode, rule27, &history);
                    ref.set_node_limit(300000);
                    const Verdict want = ref.prove(*s.pos, d) ? Verdict::Proven : Verdict::Disproven;
                    if (ref.aborted())
                        continue;
                    s.solver.set_history(history);
                    const auto r = s.solver.search(*s.pos, mode, d, {});
                    ++history_cases;
                    changed_by_history += want != Verdict::Proven;
                    record.expect(r.verdict == want, label(row.id, mode, d) + " 棋譜の条件 " + std::to_string(&history - variants) + "番 "
                                                       + name(r.verdict) + " / 参照実装 " + name(want));
                    Proof proof;
                    if (r.verdict == Verdict::Proven)
                        record.expect(s.solver.extract_proof(*s.pos, mode, d, proof, {})
                                        && RefShogi::check_proof(board, mode, d, proof, {}, &history).ok,
                                      label(row.id, mode, d) + " 棋譜の条件ありの証明木");
                }
            s.solver.set_history({});
        }
    });
    for (auto& kit : kits)
        for (Bench* b : {&kit->tiny, &kit->shared, &kit->flip})
            table_ok.expect(b->solver.transposition_table().contradictions() == 0, "両立しない確定結果が書き込まれた");

    sync_cout << "  " << describe(options) << "\n  局面 " << chosen.size() << " , 途中で打ち切った探索 " << cut << "(うち不明 " << cut_unknown
              << ") , 宣言側を入れ替えた探索 " << role_cases << "(うち証明 " << role_proven << ") , 棋譜の条件を変えた探索 " << history_cases
              << "(うち反証に変わった " << changed_by_history << ")" << sync_endl;
    bool ok = true;
    for (const Checker* c : {&small, &resumed, &shortest, &roles, &record, &flipped, &table_ok})
        ok &= c->report();
    return ok;
}

}  // namespace YaneuraOu::Nyugyoku

#endif  // defined(USER_ENGINE)
