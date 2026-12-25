#include "../../../config.h"

#if defined(USER_ENGINE)

#include "stage5_tests.h"

#include <memory>

#include "../../../usi.h"
#include "player.h"
#include "proof_check.h"
#include "solver_test_util.h"

namespace YaneuraOu::Nyugyoku {

namespace {

const KingInCamp king_in_camp;

const char* source_name(Source s) {
    constexpr const char* Names[] = {"宣言", "厳格", "通常", "保存した厳格", "保存した通常", "通常エンジン"};
    return Names[int(s)];
}

struct Seat {
    explicit Seat(usize megabytes) :
        player(rule27, king_in_camp, megabytes << 20) {}
    DeclarationPlayer         player;
    std::unique_ptr<Position> pos = std::make_unique<Position>();
};

History only(const std::string& sfen) {
    History h;
    h[RefShogi::to_sfen(board_of(sfen))] = 1;
    return h;
}

// 相手の手の選び方
enum class Reply { Longest /* 証明木で最も長く粘る手 */, Random, Violent /* 王手と駒取りを優先 */ };
constexpr const char* ReplyNames[] = {"最長", "乱数", "王手と駒取り"};

// 1手ごとの時間
enum class Hurry {
    Enough,  // 十分
    Little,  // 1ミリ秒。置換表に前の手番の結果が残っているので、再探索が間に合うことも多い
    None,    // 停止の指示を出しておく。置換表も空なので再探索は必ず失敗し、保存した証明木だけが頼りになる
};
constexpr const char* HurryNames[] = {"十分", "1ms", "なし"};

struct Playout {
    std::string error;            // 空なら正しく終わった
    bool        started = false;  // 最初の局面で証明できた
    bool        declared = false; // 宣言で終わった(falseなら詰み)
    int         plies = 0, saved = 0, outside = 0, switched = 0;
};

// 独立した将棋の実装を審判にして、宣言側が勝つまで指し継ぐ。
Playout play(Seat& seat, const std::string& sfen, Reply style, u64 enough_ms, Hurry hurry, Rng& rng) {
    using RefMove = RefShogi::Move;
    Playout    r;
    auto       b  = board_of(sfen);
    const auto us = b.turn;
    History    history;
    int        last_d   = 1000;
    bool       strictly = false;  // 厳格モードの証明を採用した。以後は、必ず宣言で終わらなければならない
    for (;;)
    {
        const std::string at = RefShogi::to_sfen(b);
        ++history[at];
        seat.pos->set(at + " 1");
        const bool     in_camp_now = king_in_camp.satisfied(*seat.pos);
        const std::atomic<bool> stop{hurry == Hurry::None};
        const Decision d = seat.player.decide(*seat.pos, history, hurry == Hurry::Enough ? enough_ms : 1,
                                              std::numeric_limits<int>::max(), &stop);
        const auto     fail        = [&](const std::string& why) {
            r.error = why + " (" + std::to_string(r.plies) + "手目 , " + source_name(d.source) + " , 残り" + std::to_string(d.d) + ") " + at;
            return r;
        };
        if (d.source == Source::Engine)
        {
            // 1ミリ秒では、最初の証明を得られないことがある。それ以外は、必ず指せるはず
            if (!r.started && hurry == Hurry::Little)
                return r;
            return fail("証明した勝ちがあるのに、通常エンジンに任せた");
        }
        r.started = true;
        if (d.conflict)
            return fail("保存した証明木があるのに反証された");
        if (d.source == Source::Declare)
        {
            if (!RefShogi::can_declare(b, us))
                return fail("宣言条件を満たさないのに宣言した");
            r.declared = true;
            return r;
        }
        const bool strict = d.source == Source::Strict || d.source == Source::SavedStrict;
        if (hurry == Hurry::None && d.source != Source::SavedStrict && d.source != Source::SavedNormal)
            return fail("再探索できないはずなのに、保存した証明木を使っていない");
        if (strictly && !strict)
            return fail("厳格モードの証明を採用した後で、通常モードの証明に移った");
        if (strict && !strictly && r.plies != 0)
        {
            ++r.switched;
            last_d = 1000;  // 通常モードから厳格モードに戻ったときは、残り手数が増えてもよい
        }
        strictly |= strict;
        if (d.d > last_d - 2 || d.d < 2)
            return fail("残り手数が、1往復で2以上減っていない(前は" + std::to_string(last_d) + ")");
        last_d = d.d;
        r.saved += d.source == Source::SavedStrict || d.source == Source::SavedNormal;
        r.outside += !in_camp_now;

        const auto find_move = [&](const std::string& usi, const RefMove*& found, const std::vector<RefMove>& moves) {
            for (const RefMove& m : moves)
                if (RefShogi::to_usi(m) == usi)
                    found = &m;
            return found != nullptr;
        };
        const auto  moves = RefShogi::legal_moves(b);
        const RefMove* ours  = nullptr;
        if (!find_move(to_usi_string(d.move), ours, moves))
            return fail("合法手でない手を指した: " + to_usi_string(d.move));
        b = RefShogi::apply(b, *ours);
        ++r.plies;
        ++history[RefShogi::to_sfen(b)];

        if (RefShogi::can_declare(b, RefShogi::opponent(us)))
            return fail("相手が先に宣言できる局面にした");
        const auto replies = RefShogi::legal_moves(b);
        if (replies.empty())
        {
            if (strictly)
                return fail("厳格モードの証明なのに、相手を詰ませた");
            return r;
        }
        // 相手の手を選ぶ
        const RefMove* reply = &replies[usize(rng.below(int(replies.size())))];
        if (style == Reply::Longest)
        {
            int longest = -1;
            for (const RefMove& m : replies)
            {
                const auto it   = seat.player.saved_proof().find(RefShogi::to_sfen(RefShogi::apply(b, m)));
                const int  left = it == seat.player.saved_proof().end() ? 0 : it->second.d * 1000 + rng.below(1000);
                if (left > longest)
                {
                    longest = left;
                    reply   = &m;
                }
            }
        }
        else if (style == Reply::Violent)
        {
            std::vector<const RefMove*> hard;
            for (const RefMove& m : replies)
                if (b.sq[m.to_row][m.to_col] != 0 || RefShogi::in_check(RefShogi::apply(b, m), us))
                    hard.push_back(&m);
            if (!hard.empty())
                reply = hard[usize(rng.below(int(hard.size())))];
        }
        b = RefShogi::apply(b, *reply);
        ++r.plies;
    }
}

}  // namespace

// ------------------------------------------------------------
//  場面ごとの判断
// ------------------------------------------------------------

bool test_flow(const Args& args) {
    std::vector<Truth> rows;
    if (!read_truth(args.str("in"), rows))
        return false;
    const int   threads = int(args.num("threads", 4));
    const usize step    = usize(args.num("step", 4));

    Checker basic("場面ごとの判断が、仕様書5章のとおり"), policy("方針Aと方針B"), limits("dの上限と、棋譜の千日手条件"),
      timing("時間の配分と、停止の指示");
    std::atomic<u64> cases[4] = {};  // 宣言 , 厳格 , 通常だけ , 証明なし

    parallel_for((rows.size() + step - 1) / step, threads, [&](usize i, int) {
        thread_local Seat seat(64);
        const Truth&      row     = rows[i * step];
        const History     history = only(row.sfen);
        seat.pos->set(row.sfen);
        const bool in_camp = king_in_camp.satisfied(*seat.pos);

        // d = 6 までの正解データを、期待値として使う。(正解が不明な局面は、期待値を決められないので外す)
        const auto shortest = [&](int k) {
            for (int di = 0; di < 4; ++di)
                if (row.verdict[k][di] != Verdict::Disproven)
                    return row.verdict[k][di] == Verdict::Proven ? Depths[di] : -1;
            return 99;
        };
        const int strict = shortest(0), normal = shortest(1);
        if (strict < 0 || normal < 0)
            return;

        // 先に絞り込みで探すdを2からにしても、絞り込みで見逃した証明は絞り込みなしで見つかるので、判断は変わらない
        struct Setting {
            Policy policy;
            int    filter_from;
        };
        PlayerOptions o;
        o.max_depth = 6;
        for (const Setting s : {Setting{Policy::A, 8}, Setting{Policy::B, 8}, Setting{Policy::A, 2}})
        {
            const Policy p = s.policy;
            o.policy       = s.policy;
            o.filter_from  = s.filter_from;
            seat.player.set_options(o);
            seat.player.new_game();
            const Decision    d     = seat.player.decide(*seat.pos, history, 0);
            const std::string where = row.id + " 方針" + (p == Policy::A ? "A" : "B") + " 絞り込みはd=" + std::to_string(s.filter_from) + "から " + source_name(d.source) + " d=" + std::to_string(d.d);
            Checker&          check = p == Policy::A ? basic : policy;
            check.expect(!d.conflict, where + " 証明と反証の矛盾");
            if (strict == 0)
            {
                cases[0] += p == Policy::A;
                check.expect(d.source == Source::Declare && d.move == Move::win() && !d.strict.searched, where);
            }
            else if (!in_camp)
                check.expect(d.source == Source::Engine && !d.entered && !d.strict.searched && !d.normal.searched, where + " 入口判定");
            else if (strict <= 6)
            {
                // 宣言できるなら、通常モードは調べもしない。通常モードのほうが短く勝てるときも、宣言を優先する(仕様書1章)
                cases[1] += p == Policy::A;
                check.expect(d.source == Source::Strict && d.d == strict && d.proof_saved && !d.normal.searched, where);
            }
            else if (normal <= 6)
            {
                cases[2] += p == Policy::A;
                check.expect(d.strict.verdict == Verdict::Disproven && d.strict.d == 6, where + " 厳格モードの結果");
                check.expect(d.normal.verdict == Verdict::Proven && d.normal.d == normal, where + " 通常モードの結果");
                if (p == Policy::A)
                    check.expect(d.source == Source::Normal && d.d == normal && d.proof_saved, where);
                else
                    check.expect(d.source == Source::Engine && d.entered && d.move == Move::none() && seat.player.saved_proof().empty(), where);
            }
            else
            {
                cases[3] += p == Policy::A;
                check.expect(d.source == Source::Engine && d.entered && d.strict.verdict == Verdict::Disproven
                               && d.normal.verdict == Verdict::Disproven,
                             where);
            }
        }

        o = {};
        o.max_depth = 6;
        seat.player.set_options(o);
        if (!in_camp || strict < 2 || strict > 6)
            return;

        // dの上限を証明に必要な手数より小さくすると、証明できない。ちょうどなら証明できる
        seat.player.new_game();
        limits.expect(seat.player.decide(*seat.pos, history, 0, strict).source == Source::Strict, row.id + " 上限がちょうど");
        seat.player.new_game();
        const Decision less = seat.player.decide(*seat.pos, history, 0, strict - 1);
        limits.expect(less.strict.verdict == Verdict::Disproven && less.source != Source::Strict, row.id + " 上限が1手足りない");

        // 証明につながる手がすべて、3回現れた局面に入るなら、採用しない
        if (strict == 2)
        {
            const auto board  = board_of(row.sfen);
            History    marked = history;
            for (const auto& m : RefShogi::legal_moves(board))
                if (std::binary_search(row.d2_moves[0].begin(), row.d2_moves[0].end(), RefShogi::to_usi(m)))
                    marked[RefShogi::to_sfen(RefShogi::apply(board, m))] = 3;
            seat.player.new_game();
            const Decision d = seat.player.decide(*seat.pos, marked, 0, 2);
            limits.expect(d.strict.verdict == Verdict::Disproven && d.source != Source::Strict, row.id + " 千日手になる手だけ");
        }
    });

    // --- d = 8 で初めて証明できる局面。うち3局面(S158, S373, S377)は、camp_to_plusでは証明できず、絞り込みなしで初めて見つかる
    std::vector<std::vector<std::string>> deep;
    if (!args.str("deep").empty() && !read_tsv(args.str("deep"), deep))
        return false;
    std::atomic<u64> without_filter{0};
    parallel_for(deep.size(), threads, [&](usize i, int) {
        thread_local Seat seat(256);
        const auto&       row = deep[i];
        seat.player.set_options({});
        seat.player.new_game();
        seat.pos->set(row[1]);
        const Decision    d      = seat.player.decide(*seat.pos, only(row[1]), 20000);
        const bool        strict = row[2] != "-";
        const ModeReport& r      = strict ? d.strict : d.normal;
        basic.expect(d.source == (strict ? Source::Strict : Source::Normal) && std::to_string(d.d) == row[strict ? 2 : 3],
                     row[0] + " " + source_name(d.source) + " d=" + std::to_string(d.d));
        without_filter += r.filter == Filter::None;
    });
    if (!deep.empty())
        basic.expect(without_filter >= 3, "絞り込みなしで初めて見つかる証明が、3つはあるはず");

    // --- 時間。無制限なら長くかかる局面(手作りのH03)で、割り当てた時間だけを使う
    {
        Seat seat(64);
        seat.pos->set("+R+B5GK/1+P+P+P+P1SGS/9/9/9/9/9/9/4k4 b R4Pb2g2s4n4l10p 1");
        const History history = only(seat.pos->sfen());
        for (const auto& [total, percent] : {std::pair<u64, int>{1000, 70}, {600, 50}, {400, 20}})
        {
            PlayerOptions o;
            o.strict_percent = percent;
            seat.player.set_options(o);
            seat.player.new_game();
            const Decision d      = seat.player.decide(*seat.pos, history, total);
            const u64      strict = total * u64(percent) / 100, normal = total - strict;
            const auto     as_given = [](u64 used, u64 given) { return used + 5 >= given && used <= given + 60; };
            timing.expect(d.source == Source::Engine && d.strict.verdict == Verdict::Unknown && d.normal.verdict == Verdict::Unknown,
                          "時間切れは不明になるはず");
            timing.expect(as_given(d.strict.milliseconds, strict) && as_given(d.normal.milliseconds, normal),
                          "割り当て " + std::to_string(strict) + ":" + std::to_string(normal) + " に対して "
                            + std::to_string(d.strict.milliseconds) + ":" + std::to_string(d.normal.milliseconds));
        }
        // 停止の指示が来ていれば、すぐに戻る
        std::atomic<bool> stop{true};
        seat.player.new_game();
        const TimePoint start = now();
        const Decision  d     = seat.player.decide(*seat.pos, history, 5000, 8, &stop);
        timing.expect(d.source == Source::Engine && now() - start < 60, "停止の指示で、すぐに戻るはず");
    }

    sync_cout << "  宣言できる局面 " << cases[0] << " , 厳格モードで証明できる局面 " << cases[1] << " , 通常モードだけで証明できる局面 "
              << cases[2] << " , どちらも反証の局面 " << cases[3] << sync_endl;
    bool ok = true;
    for (const Checker* c : {&basic, &policy, &limits, &timing})
        ok &= c->report();
    return ok;
}

// ------------------------------------------------------------
//  証明した勝ちを、最後まで実現できるか
// ------------------------------------------------------------

bool test_playout(const Args& args) {
    std::vector<Truth> rows;
    if (!choose_truth(args, 4, rows))
        return false;
    const int   threads  = int(args.num("threads", 4));
    const int   repeats  = int(args.num("repeats", 2));
    const u64   first_ms = u64(args.num("first_ms", 4000));

    // d = 6 までに、どちらかのモードで証明できる局面(今すぐ宣言できるものは除く)
    std::vector<std::pair<std::string, std::string>> chosen;
    for (const Truth& r : rows)
        if (r.verdict[1][0] != Verdict::Proven && (r.verdict[1][3] == Verdict::Proven || r.verdict[1][2] == Verdict::Proven))
            chosen.emplace_back(r.id, r.sfen);
    // d = 8 で初めて証明できる局面
    std::vector<std::vector<std::string>> deep;
    if (!args.str("deep").empty())
    {
        if (!read_tsv(args.str("deep"), deep))
            return false;
        for (const auto& row : deep)
            chosen.emplace_back(row[0], row[1]);
    }

    Checker          check("証明した勝ちを、最後まで実現できる"), proofs("採用した証明木の、独立した検査");
    std::atomic<u64> games{0}, declared{0}, mated{0}, unproven{0}, unfinished{0}, saved{0}, outside{0}, switched{0}, longest{0}, eight{0};
    parallel_for(chosen.size(), threads, [&](usize i, int) {
        thread_local Seat seat(64), empty(1);
        const auto& [id, sfen] = chosen[i];
        Rng rng(i * 17 + 9);
        seat.player.set_options({});
        empty.player.set_options({});

        // 採用した証明木を、ソルバとは別の検査器で確かめる
        seat.player.new_game();
        seat.pos->set(sfen);
        const Decision d = seat.player.decide(*seat.pos, only(sfen), first_ms);
        const Proof proof = seat.player.saved_proof();
        const Mode  mode  = seat.player.saved_mode();
        if (!d.proof_saved)
        {
            ++unproven;
            return;
        }
        {
            const auto checked = RefShogi::check_proof(board_of(sfen), mode, d.d, proof);
            proofs.expect(checked.ok, id + " " + checked.error);
            eight += d.d == 8;
        }

        for (const Hurry hurry : {Hurry::Enough, Hurry::Little, Hurry::None})
            for (const Reply style : {Reply::Longest, Reply::Random, Reply::Violent})
                for (int n = 0; n < repeats; ++n)
                {
                    // 置換表には最初の証明が残っているので、2回目からの最初の1手はすぐに決まる
                    Seat& s = hurry == Hurry::None ? empty : seat;
                    if (hurry == Hurry::None)
                    {
                        s.player.new_game();
                        s.player.set_saved_proof(proof, mode);
                    }
                    const Playout p = play(s, sfen, style, first_ms, hurry, rng);
                    check.expect(p.error.empty(), id + " 相手=" + ReplyNames[int(style)] + " 時間=" + HurryNames[int(hurry)] + " : " + p.error);
                    ++games;
                    unfinished += !p.started;
                    declared += p.started && p.declared;
                    mated += p.started && !p.declared;
                    saved += u64(p.saved);
                    outside += u64(p.outside);
                    switched += u64(p.switched);
                    for (u64 cur = longest; cur < u64(p.plies) && !longest.compare_exchange_weak(cur, u64(p.plies));)
                    {}
                }
    });
    sync_cout << "  局面 " << chosen.size() << "(うち d=8 の証明 " << eight << " , 時間内に証明できず外した " << unproven << ") , 指し継いだ回数 "
              << games << " , 宣言で終局 " << declared << " , 詰みで終局 " << mated << " , 1ミリ秒では始められず " << unfinished << "\n  保存した証明木の続きを指した手 " << saved
              << " , うち玉が敵陣の外にいた手 " << outside << " , 通常から厳格に戻った回数 " << switched << " , 最長 " << longest << " 手"
              << sync_endl;
    // 肝心の経路を1度も通らないまま合格するのを防ぐ
    Checker paths("保存した証明木の続き・玉が敵陣の外・通常から厳格への復帰の、どの場面も通った");
    if (args.num("paths", 0) != 0)
        paths.expect(saved != 0 && outside != 0 && switched != 0, "通っていない場面がある");
    const bool ok1 = check.report(), ok2 = proofs.report(), ok3 = args.num("paths", 0) == 0 || paths.report();
    return ok1 && ok2 && ok3;
}

}  // namespace YaneuraOu::Nyugyoku

#endif  // defined(USER_ENGINE)
