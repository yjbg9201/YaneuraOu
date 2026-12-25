#include "../../../config.h"

#if defined(USER_ENGINE)

#include "solve_command.h"

#include <memory>

#include "../../../usi.h"
#include "position_search.h"
#include "proof_check.h"
#include "solver_args.h"
#include "solver_test_util.h"

namespace YaneuraOu::Nyugyoku {

namespace {

// 証明木から、相手が最も長く粘る手順を取り出す。
std::string principal_line(RefShogi::Board b, const Proof& proof) {
    const RefShogi::Side us = b.turn;
    std::string          line;
    const auto           play = [&](const RefShogi::Move& m) {
        line += " " + RefShogi::to_usi(m);
        b = RefShogi::apply(b, m);
    };
    for (auto step = proof.find(RefShogi::to_sfen(b)); step != proof.end(); step = proof.find(RefShogi::to_sfen(b)))
    {
        for (const auto& m : RefShogi::legal_moves(b))
            if (RefShogi::to_usi(m) == step->second.move)
            {
                play(m);
                break;
            }
        const auto replies = RefShogi::legal_moves(b);
        if (replies.empty())
            return line + " (詰み)";
        const RefShogi::Move* longest = nullptr;
        int                   d       = -1;
        for (const auto& m : replies)
        {
            const auto next = proof.find(RefShogi::to_sfen(RefShogi::apply(b, m)));
            const int  left = next == proof.end() ? 0 : next->second.d;
            if (left > d)
            {
                d       = left;
                longest = &m;
            }
        }
        play(*longest);
    }
    return line + (RefShogi::can_declare(b, us) ? " (宣言)" : " (続きがない)");
}

}  // namespace

bool solve_one(const Args& args) {
    // 例 : user solve d=4 +R+B5GK/2+P+P+P1SGS/9/9/9/9/9/9/4k4 b R6Pb2g2s4n4l9p 1
    const int       d_max = int(args.num("d", 6));
    const bool      dfpn  = args.str("by", "dfpn") == "dfpn";
    auto            pos   = std::make_unique<Position>();
    RefShogi::Board b;
    std::string     err;
    if (d_max < 0 || d_max % 2 != 0)
        err = "dは0以上の偶数にする";
    else if (RefShogi::parse_sfen(args.rest(), b, err))
        err = RefShogi::validate(b);
    if (!err.empty())
    {
        sync_cout << "解けない: " << err << sync_endl;
        return false;
    }
    pos->set(RefShogi::to_sfen(b) + " 1");
    rule27.prepare(*pos);

    SearchLimits limits;
    limits.nodes        = u64(args.num("nodes", 0));
    limits.milliseconds = u64(args.num("ms", 0));
    SolverOptions options;
    if (!parse_solver_options(args, options))
        return false;
    DfpnSolver solver(rule27, usize(args.num("tt_mb", 256)) << 20, options);

    // 絞り込みの中での反証は、命題の反証ではないので、区別して表示する
    const auto verdict_text = [](Verdict v, Filter f) {
        const bool partial = v == Verdict::Disproven && f != Filter::None;
        return name(v) + (partial ? std::string("(") + FilterNames[int(f)] + "の手の中だけ)" : std::string());
    };

    // 厳格モードを先に試し、証明できなければ通常モードを試す(仕様書5章)
    for (const Mode mode : {Mode::Strict, Mode::Normal})
    {
        if (!dfpn)
        {
            PositionReferenceSearch search(pos->side_to_move(), mode, rule27);
            search.set_filter(options.filter);
            search.set_node_limit(limits.nodes);
            const auto start  = now();
            const bool proven = search.prove(*pos, d_max);
            sync_cout << name(mode) << " d=" << d_max << " : "
                      << verdict_text(proven ? Verdict::Proven : search.aborted() ? Verdict::Unknown : Verdict::Disproven, options.filter)
                      << " , ノード "
                      << search.nodes() << " , " << (now() - start) << " ms" << sync_endl;
            continue;
        }

        const SearchResult r = solver.search_shortest(*pos, mode, d_max, limits);
        sync_cout << name(mode) << " d=" << r.d << " : " << verdict_text(r.verdict, r.filter) << " , ノード " << r.nodes << " , "
                  << r.milliseconds << " ms" << (r.verdict == Verdict::Proven ? " , 最初の一手 " + to_usi_string(r.move) : "")
                  << sync_endl;
        if (r.verdict != Verdict::Proven || r.move == Move::win())
            continue;

        Proof proof;
        if (!solver.extract_proof(*pos, mode, r.d, proof, limits))
        {
            sync_cout << "  証明木を取り出せない(上限に達した)" << sync_endl;
            continue;
        }
        const auto checked = RefShogi::check_proof(b, mode, r.d, proof);
        sync_cout << "  読み筋 :" << principal_line(b, proof) << "\n  証明木 : ORノード " << checked.or_nodes << " , 応手 "
                  << checked.replies << " , 独立した検査 " << (checked.ok ? "合格" : "不合格 " + checked.error) << sync_endl;

        const std::string path = args.str("proof");
        if (!path.empty())
        {
            std::ofstream os(path + (mode == Mode::Strict ? ".strict.tsv" : ".normal.tsv"), std::ios::binary);
            os << "# 局面(手数を除いたSFEN) <TAB> 残り手数 <TAB> 指す手\n";
            for (const auto& [sfen, step] : proof)
                os << sfen << "\t" << step.d << "\t" << step.move << "\n";
        }
    }
    return true;
}

}  // namespace YaneuraOu::Nyugyoku

#endif  // defined(USER_ENGINE)
