#include "../../../config.h"

#if defined(USER_ENGINE)

#include "stage4_compare.h"

#include <algorithm>
#include <iomanip>
#include <memory>

#include "proof_check.h"
#include "solver_args.h"
#include "solver_test_util.h"

namespace YaneuraOu::Nyugyoku {

namespace {

struct Config {
    std::string   name;
    SolverOptions options;
};

// 比べる設定の一覧。基準のdf-pnに、改良を1つずつ加えたものと、方式・絞り込みを変えたもの。
std::vector<Config> preset(const std::string& what, const SolverOptions& base) {
    std::vector<Config> list;
    const auto          add = [&](const std::string& name, auto change) {
        Config c{name, base};
        change(c.options);
        list.push_back(c);
    };
    const auto off = [](SolverOptions& o) { o.direct = o.lower_bound = o.ordering = o.mobility = false; };
    if (what == "steps")
    {
        add("基準のdf-pn", [&](SolverOptions& o) { off(o); });  // 方式は、method=で指定したもの
        add("+直接探索", [&](SolverOptions& o) { off(o); o.direct = true; });
        add("+下限枝刈り", [&](SolverOptions& o) { off(o); o.direct = o.lower_bound = true; });
        add("+順序付け", [&](SolverOptions& o) { off(o); o.direct = o.lower_bound = o.ordering = true; });
        add("+手の数", [&](SolverOptions& o) { off(o); o.direct = o.lower_bound = o.ordering = o.mobility = true; });
    }
    else if (what == "methods")
        for (int m = 0; m < 4; ++m)
            add(MethodNames[m], [&](SolverOptions& o) { o.method = Method(m); });
    else if (what == "filters")
        for (int f = 0; f < 3; ++f)
            add(FilterNames[f], [&](SolverOptions& o) { o.filter = Filter(f); });
    else
        add("指定した設定", [](SolverOptions&) {});
    return list;
}

struct Tally {
    int              proven = 0, disproven = 0, unknown = 0;
    u64              nodes = 0, ms = 0;
    std::vector<u64> each_nodes, each_ms;
    // 最初の設定で証明できた局面のうち、この設定で反証・不明になった数(絞り込みの見逃し)
    int missed = 0, missed_unknown = 0;
    // 最初の設定では不明で、この設定で証明できた数
    int gained = 0;
};

// 局面のファイルを読み、ids(番号の先頭の文字)とstep・offsetで選ぶ。ids=S なら、自己対局から取った局面だけになる。
bool choose_positions(const Args& args, std::vector<std::vector<std::string>>& chosen) {
    std::vector<std::vector<std::string>> rows, group;
    if (!read_tsv(args.str("in"), rows))
        return false;
    const std::string ids = args.str("ids");
    for (const auto& row : rows)
        if (ids.empty() || ids.find(row[0][0]) != std::string::npos)
            group.push_back(row);
    for (usize i = usize(args.num("offset", 0)); i < group.size(); i += usize(args.num("step", 1)))
        chosen.push_back(group[i]);
    if (chosen.empty())
        sync_cout << "FAIL 対象の局面がない" << sync_endl;
    return !chosen.empty();
}

std::string at(std::vector<u64>& v, usize percent) {
    std::sort(v.begin(), v.end());
    return std::to_string(v[(v.size() - 1) * percent / 100]);
}

}  // namespace

bool compare_options(const Args& args) {
    std::vector<std::vector<std::string>> chosen;
    SolverOptions                         base;
    if (!choose_positions(args, chosen) || !parse_solver_options(args, base))
        return false;
    const auto  configs = preset(args.str("compare", "methods"), base);
    const int   d       = int(args.num("d", 6));
    const usize table   = usize(args.num("tt_mb", 64)) << 20;
    const int   threads = int(args.num("threads", 4));
    // 0 : 残り手数dだけを、いきなり調べる。1 : d = 0, 2, 4, … と順に深くする(実戦での使い方。上限は合計に対するもの)
    const bool  shortest = args.num("shortest", 0) != 0;
    SearchLimits limits;
    limits.nodes        = u64(args.num("nodes", 2000000));
    limits.milliseconds = u64(args.num("ms", 0));

    Checker agree("設定どうしで、確定した結果が食い違わない"), proofs("証明木の検査");
    std::vector<std::vector<Tally>> tally(2, std::vector<Tally>(configs.size()));
    std::vector<std::unique_ptr<DfpnSolver>> solvers;
    for (int t = 0; t < threads; ++t)
        solvers.push_back(std::make_unique<DfpnSolver>(rule27, table));
    std::mutex mtx;

    parallel_for(chosen.size(), threads, [&](usize i, int t) {
        DfpnSolver&     solver = *solvers[usize(t)];
        auto            pos    = std::make_unique<Position>();
        RefShogi::Board board;
        std::string     err;
        RefShogi::parse_sfen(chosen[i][1], board, err);
        pos->set(chosen[i][1]);

        for (int k = 0; k < 2; ++k)
        {
            const Mode mode           = Mode(k);
            Verdict    settled        = Verdict::Unknown;  // 絞り込みなしの設定で確定した結果
            Verdict    first          = Verdict::Unknown;  // 最初の設定の結果
            bool       filtered_proof = false;
            for (usize c = 0; c < configs.size(); ++c)
            {
                solver.set_options(configs[c].options);
                solver.clear();
                const SearchResult r        = shortest ? solver.search_shortest(*pos, mode, d, limits) : solver.search(*pos, mode, d, limits);
                const bool         filtered = configs[c].options.filter != Filter::None;
                const std::string  where    = chosen[i][0] + (k ? " 通常 " : " 厳格 ") + configs[c].name;
                if (r.verdict == Verdict::Proven)
                {
                    // 証明木は、絞り込みなしの検査器で調べる。(絞り込みで得た証明は、絞り込みなしでも正しい)
                    Proof proof;
                    if (proofs.expect(solver.extract_proof(*pos, mode, r.d, proof, {}), where + " 証明木を取り出せない"))
                    {
                        const auto checked = RefShogi::check_proof(board, mode, r.d, proof);
                        proofs.expect(checked.ok, where + " " + checked.error);
                    }
                    filtered_proof |= filtered;
                }
                if (!filtered && r.verdict != Verdict::Unknown)
                {
                    agree.expect(settled == Verdict::Unknown || settled == r.verdict, where + " が、ほかの設定の結果と違う");
                    settled = r.verdict;
                }
                if (c == 0)
                    first = r.verdict;
                std::lock_guard<std::mutex> lock(mtx);
                Tally&                      y = tally[usize(k)][c];
                y.missed += first == Verdict::Proven && r.verdict == Verdict::Disproven;
                y.missed_unknown += first == Verdict::Proven && r.verdict == Verdict::Unknown;
                y.gained += first == Verdict::Unknown && r.verdict == Verdict::Proven;
                ++(r.verdict == Verdict::Proven ? y.proven : r.verdict == Verdict::Disproven ? y.disproven : y.unknown);
                y.nodes += r.nodes;
                y.ms += r.milliseconds;
                y.each_nodes.push_back(r.nodes);
                y.each_ms.push_back(r.milliseconds);
            }
            agree.expect(!(filtered_proof && settled == Verdict::Disproven), chosen[i][0] + " 絞り込みで証明したのに、絞り込みなしで反証になった");
        }
    });

    sync_cout << "  局面 " << chosen.size() << " , d=" << (shortest ? "0から順に" : "") << d << " , 上限 " << limits.nodes << " ノード " << limits.milliseconds
              << " ms , 土台 " << describe(base) << sync_endl;
    for (int k = 0; k < 2; ++k)
        for (usize c = 0; c < configs.size(); ++c)
        {
            Tally& y = tally[usize(k)][c];
            sync_cout << "  " << (k ? "通常" : "厳格") << " | " << configs[c].name << " | 証明 " << y.proven << " | 反証 " << y.disproven
                      << " | 不明 " << y.unknown << " | 総ノード(百万) " << std::fixed << std::setprecision(1) << double(y.nodes) / 1e6
                      << " | 総時間(秒) " << double(y.ms) / 1000 << " | ノード中央値 " << at(y.each_nodes, 50) << " | 90% "
                      << at(y.each_nodes, 90) << " | 時間(ms) 90% " << at(y.each_ms, 90) << " | 最大 " << at(y.each_ms, 100);
            if (configs[c].options.filter != Filter::None)
                std::cout << " | 見逃し " << y.missed << " / " << tally[usize(k)][0].proven << " (ほかに不明 " << y.missed_unknown << ")"
                          << " | " << configs[0].name << "で不明のうち証明 " << y.gained << " / " << tally[usize(k)][0].unknown;
            std::cout << sync_endl;
        }
    const bool ok1 = agree.report(), ok2 = proofs.report();
    return ok1 && ok2;
}

bool measure_depth(const Args& args) {
    std::vector<std::vector<std::string>> chosen;
    SolverOptions                         options;
    if (!choose_positions(args, chosen) || !parse_solver_options(args, options))
        return false;
    const int   dmax    = int(args.num("dmax", 10));
    const u64   ms      = u64(args.num("ms", 10000));  // 1局面・1モードあたりの制限時間
    const usize table   = usize(args.num("tt_mb", 256)) << 20;
    const int   threads = int(args.num("threads", 4));

    // [モード][d / 2]。そのdまで調べ切ったときの経過時間(ミリ秒)と、そのdで初めて証明できた局面数
    std::vector<std::vector<std::vector<u64>>> finished(2, std::vector<std::vector<u64>>(usize(dmax / 2) + 1));
    std::vector<std::vector<int>>              first(2, std::vector<int>(usize(dmax / 2) + 1));
    std::vector<u64>                           extraction;  // 証明木の取り出しにかかった時間(ミリ秒)
    Checker                                    proofs("証明木の検査");
    std::mutex                                 mtx;
    std::vector<std::unique_ptr<DfpnSolver>>   solvers;
    for (int t = 0; t < threads; ++t)
        solvers.push_back(std::make_unique<DfpnSolver>(rule27, table, options));

    parallel_for(chosen.size(), threads, [&](usize i, int t) {
        DfpnSolver& solver = *solvers[usize(t)];
        auto        pos    = std::make_unique<Position>();
        pos->set(chosen[i][1]);
        const auto  board  = board_of(chosen[i][1]);
        for (int k = 0; k < 2; ++k)
        {
            solver.clear();
            const TimePoint start = now();
            for (int d = 0; d <= dmax; d += 2)
            {
                const u64    used = u64(now() - start);
                SearchLimits limits;
                limits.milliseconds = used < ms ? ms - used : 1;
                const auto r        = solver.search(*pos, Mode(k), d, limits);
                if (r.verdict == Verdict::Unknown)
                    break;
                const u64 elapsed = u64(now() - start);
                if (r.verdict == Verdict::Disproven)
                {
                    std::lock_guard<std::mutex> lock(mtx);
                    finished[usize(k)][usize(d / 2)].push_back(elapsed);
                    continue;
                }
                // 証明木を取り出して検査する。(かかった時間は、割合の計算には含めない)
                Proof             proof;
                const TimePoint   began     = now();
                const bool        extracted = solver.extract_proof(*pos, Mode(k), r.d, proof, {});
                const u64         spent     = u64(now() - began);
                const std::string where     = label(chosen[i][0], Mode(k), r.d);
                if (proofs.expect(extracted, where + " 証明木を取り出せない"))
                {
                    const auto checked = RefShogi::check_proof(board, Mode(k), r.d, proof);
                    proofs.expect(checked.ok, where + " " + checked.error);
                }

                // 証明できたら、より大きいdも同時に確定する
                std::lock_guard<std::mutex> lock(mtx);
                extraction.push_back(spent);
                ++first[usize(k)][usize(d / 2)];
                for (int e = d; e <= dmax; e += 2)
                    finished[usize(k)][usize(e / 2)].push_back(elapsed);
                break;
            }
        }
    });

    const usize total = chosen.size();
    sync_cout << "  局面 " << total << " , " << describe(options) << " , 置換表 " << (table >> 20) << " MB , 並行 " << threads << sync_endl;
    for (int k = 0; k < 2; ++k)
        for (int d = 2; d <= dmax; d += 2)
        {
            sync_cout << "  " << name(Mode(k)) << " | d=" << d << " まで | 新たに証明 " << first[usize(k)][usize(d / 2)] << " | 調べ切れた割合";
            for (const u64 limit : {u64(100), u64(300), u64(1000), u64(3000), u64(10000), u64(30000)})
                if (limit <= ms)
                {
                    const auto& v = finished[usize(k)][usize(d / 2)];
                    const auto  n = usize(std::count_if(v.begin(), v.end(), [&](u64 x) { return x <= limit; }));
                    std::cout << " | " << double(limit) / 1000 << "秒 " << (n * 100 + total / 2) / total << "%";
                }
            std::cout << sync_endl;
        }
    if (!extraction.empty())
        sync_cout << "  証明木の取り出し(ms) : 90% " << at(extraction, 90) << " , 最大 " << at(extraction, 100) << sync_endl;
    return proofs.report();
}

}  // namespace YaneuraOu::Nyugyoku

#endif  // defined(USER_ENGINE)
