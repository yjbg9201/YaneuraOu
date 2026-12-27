#include "../../../config.h"

#if defined(USER_ENGINE)

#include "player.h"

#include <algorithm>

#include "../../../misc.h"
#include "../../../usi.h"

namespace YaneuraOu::Nyugyoku {

DeclarationPlayer::DeclarationPlayer(const DeclarationRule& rule_, const EntryCondition& entry_, usize table_bytes) :
    rule(rule_), entry(entry_), solver(rule_, table_bytes) {}

void DeclarationPlayer::new_game() {
    saved.clear();
    solver.clear();
}

// d = 2, 4, 6, … の順に調べ、証明できたらそこで終える。
ModeReport DeclarationPlayer::search_mode(Position& root, Mode mode, int d_limit, u64 milliseconds,
                                          const std::atomic<bool>* stop) {
    ModeReport      r;
    const TimePoint start = now();
    r.searched            = true;
    r.verdict             = Verdict::Disproven;  // 1つも調べられないときは、d = 0 の反証(今すぐは宣言できない)
    for (int d = 2; d <= d_limit && r.verdict == Verdict::Disproven; d += 2)
        for (const Filter filter : {Filter::CampToPlus, Filter::None})
        {
            if (filter != Filter::None && d < options.filter_from)
                continue;
            SearchLimits limits;
            limits.stop = stop;
            if (milliseconds != 0)
            {
                const u64 used      = u64(now() - start);
                limits.milliseconds = used < milliseconds ? milliseconds - used : 1;
            }
            SolverOptions o = options.solver;
            o.filter        = filter;
            solver.set_options(o);
            const SearchResult s = solver.search(root, mode, d, limits);
            r.nodes += s.nodes;
            if (s.verdict == Verdict::Proven)
            {
                r.verdict = s.verdict;
                r.d       = s.d;
                r.filter  = filter;
                r.move    = s.move;
                break;
            }
            // 絞り込みの反証と不明は、その絞り込みの中だけのものなので、結果には使わない(仕様書6章)
            if (filter == Filter::None)
            {
                r.verdict = s.verdict;
                r.d       = d;
            }
        }
    r.milliseconds = u64(now() - start);
    return r;
}

// 証明できた手を採用し、証明木を保存する。
void DeclarationPlayer::adopt(Position& root, Mode mode, const ModeReport& report, Decision& decision) {
    SolverOptions o = options.solver;
    o.filter        = report.filter;
    solver.set_options(o);
    SearchLimits limits;
    limits.milliseconds = options.extract_ms;

    Proof proof;
    if (solver.extract_proof(root, mode, report.d, proof, limits))
    {
        // 新しい証明木の最初の手は、報告された手と同じ残り手数の、別の手になることがある。
        // 保存した証明木の続きを指せるように、証明木のほうの手を指す。
        saved     = std::move(proof);
        savedMode = mode;
        follow_saved(root, mode, decision);
    }
    else if (!follow_saved(root, mode, decision))
    {
        // 証明木を時間内に取り出せず、前の証明木の続きにもいない。証明できた手だけを指す。
        saved.clear();
        decision.move = report.move;
        decision.d    = report.d;
    }
    else
        return;  // 前の証明木の続きを指す
    decision.source = mode == Mode::Strict ? Source::Strict : Source::Normal;
}

// 保存した証明木がrootの続きを持っていれば、それを指す。
bool DeclarationPlayer::follow_saved(Position& root, Mode mode, Decision& decision) {
    const auto it = saved.find(root.sfen(-1));
    if (it == saved.end() || savedMode != mode)
        return false;
    decision.source      = mode == Mode::Strict ? Source::SavedStrict : Source::SavedNormal;
    decision.move        = USIEngine::to_move(root, it->second.move);
    decision.d           = it->second.d;
    decision.proof_saved = true;
    return true;
}

Decision DeclarationPlayer::decide(Position& root, const History& history, u64 milliseconds, int depth_limit,
                                   const std::atomic<bool>* stop) {
    Decision r;
    rule.prepare(root);

    // 1. 今すぐ宣言できるなら宣言する
    if (rule.satisfied(root))
    {
        r.source  = Source::Declare;
        r.move    = Move::win();
        r.entered = true;
        return r;
    }

    // 2. 入口判定。
    // 証明した手順の途中で玉が敵陣の外に出ることもある(仕様書6章)。そのとき通常エンジンに任せると、
    // 証明した勝ちを捨ててしまうので、保存した証明木の続きにいるなら、入口判定を満たしたものとして扱う。
    const bool has_saved = saved.count(root.sfen(-1)) != 0;
    r.entered            = has_saved || entry.satisfied(root);
    if (!r.entered)
    {
        saved.clear();
        return r;
    }

    solver.set_history(history);
    const int d_limit   = std::min(options.max_depth, depth_limit);
    const u64 strict_ms = milliseconds == 0 ? 0 : std::max<u64>(1, milliseconds * u64(options.strict_percent) / 100);
    const u64 normal_ms = milliseconds == 0 ? 0 : milliseconds > strict_ms ? milliseconds - strict_ms : 1;

    for (const Mode mode : {Mode::Strict, Mode::Normal})
    {
        if (mode == Mode::Normal && options.policy == Policy::B && options.skip_unused)
            break;
        // 3. 厳格モード , 4. 通常モード。時間は別枠で割り当てる
        ModeReport& report = mode == Mode::Strict ? r.strict : r.normal;
        report             = search_mode(root, mode, d_limit, mode == Mode::Strict ? strict_ms : normal_ms, stop);

        const bool accept = mode == Mode::Strict || options.policy == Policy::A;
        if (!accept)
            break;
        if (report.verdict == Verdict::Proven)
        {
            adopt(root, mode, report, r);
            return r;
        }
        // 再探索が時間切れになったら、保存した証明木の続きを指す
        if (report.verdict == Verdict::Unknown && follow_saved(root, mode, r))
            return r;
        if (has_saved && savedMode == mode && report.verdict == Verdict::Disproven)
            r.conflict = true;
    }

    // 5. 通常エンジンに任せる
    saved.clear();
    return r;
}

}  // namespace YaneuraOu::Nyugyoku

#endif  // defined(USER_ENGINE)
