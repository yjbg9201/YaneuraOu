#include "../../../config.h"

#if defined(USER_ENGINE)

#include "dfpn.h"

#include <algorithm>
#include <memory>

#include "../../../misc.h"
#include "../../../movegen.h"
#include "../../../usi.h"

namespace YaneuraOu::Nyugyoku {

namespace {

u64 mix(u64 z) {
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31);
}

HASH_KEY make_key(u64 low, u64 high) {
    HASH_KEY k;
    k.set(low, high);
    return k;
}

Number add(Number a, Number b) { return std::min(a + b, MaxUnsolved); }

// 最初の1往復の節には、手の数の見積もりに使える節がないので、この値を使う。
constexpr Number TypicalMoves = 100;

bool uses_shortage(Method m) { return m == Method::DfPnPlus || m == Method::DfWpnPlus; }
bool uses_weak_sum(Method m) { return m == Method::DfWpn || m == Method::DfWpnPlus; }

}  // namespace

DfpnSolver::DfpnSolver(const DeclarationRule& rule_, usize table_bytes, const SolverOptions& options_) :
    rule(rule_), table(table_bytes), options(options_), historyKey(make_key(0, 0)) {}

void DfpnSolver::set_history(const History& history) {
    repeated.clear();
    u64  low = 0, high = 0;
    auto pos = std::make_unique<Position>();
    for (const auto& [sfen, count] : history)
        if (count >= 3)
        {
            pos->set(sfen + " 1");
            const HASH_KEY k = pos->key();
            repeated.push_back(k);
            // 集合を表す値なので、足す順番によらないようにする
            low += mix(k.extract64<0>() + 0x9E3779B97F4A7C15ULL);
            high += mix(k.extract64<1>() + 0xD1B54A32D192ED03ULL);
        }
    historyKey = make_key(low, high);
}

void DfpnSolver::begin(Position& root, Mode m, int d, const SearchLimits& l) {
    rule.prepare(root);
    if (children.size() < usize(d) + 1)
        children.resize(usize(d) + 1);
    moveCounts.assign(usize(d) + 3, TypicalMoves);

    us     = root.side_to_move();
    mode   = m;
    limits = l;
    // 同じ局面が、宣言側が先手ならORノード、後手ならANDノードになる。取り違えないように区別する。
    context = historyKey ^ (us == BLACK ? make_key(0, 0) : make_key(0x5851F42D4C957F2CULL, 0x14057B7EF767814FULL));
    // 絞り込みの反証は、別の絞り込みでは成り立たない。
    if (options.filter != Filter::None)
        context ^= make_key(mix(0xA0761D6478BD642FULL + u64(options.filter)), mix(0xE7037ED1A0B428DBULL + u64(options.filter)));
    nodeCount = checks = 0;
    startTime          = now();
    aborted            = false;
    table.new_search();
}

bool DfpnSolver::enters_repetition(const Position& pos) const {
    return !repeated.empty() && std::find(repeated.begin(), repeated.end(), pos.key()) != repeated.end();
}

bool DfpnSolver::out_of_budget() {
    ++checks;
    if ((limits.nodes != 0 && nodeCount >= limits.nodes)
        || (limits.stop != nullptr && limits.stop->load(std::memory_order_relaxed))
        // 時刻の取得は遅いので、ときどき調べる
        || (limits.milliseconds != 0 && checks % 256 == 0 && u64(now() - startTime) >= limits.milliseconds))
        aborted = true;
    return aborted;
}

// 宣言側の候補手の絞り込み(仕様書6章)。posは宣言側の手番であること。
bool DfpnSolver::allowed(const Position& pos, Move m) const {
    if (options.filter == Filter::None || (enemy_field(us) & m.to_sq()))
        return true;
    if (options.filter == Filter::CampTo)
        return false;
    return pos.checkers()                                                  // 王手への応手
        || pos.piece_on(m.to_sq()) != NO_PIECE                             // 駒取り
        || (!m.is_drop() && type_of(pos.piece_on(m.from_sq())) == KING);  // 玉の移動
}

// 手番側に指せる手がない局面の値。宣言条件の判定を済ませてから使うこと。
//  - 宣言側の手番 : 反証。(絞り込みで候補が0手になったときも同じ。詰みではなく、その絞り込みの中での反証である)
//  - 相手側の手番 : 厳格モードは反証、通常モードは証明
Numbers DfpnSolver::without_moves(bool or_node) const {
    return !or_node && mode == Mode::Normal ? ProvenNumbers : DisprovenNumbers;
}

// 宣言側があとown_moves_left手しか指せないとき、不足分を埋められないと分かるか(仕様書9章の下限)
bool DfpnSolver::pruned_by_bound(const Shortage& s, int own_moves_left) const {
    return options.lower_bound && mode == Mode::Strict && own_moves_left < s.min_moves();
}

// 1手進めた直後の局面の値。展開しなくても決まるものは、ここで決める。
// 指せる手がないことによる終端は、ここで分かるとは限らないので、呼び出し側でも判定する。
DfpnSolver::Evaluation DfpnSolver::evaluate(const Position& pos, int d) const {
    // 実戦の棋譜ですでに3回現れた局面に入る手は、どちらの手番でも反証
    if (enters_repetition(pos))
        return {DisprovenNumbers};

    const bool or_node = pos.side_to_move() == us;

    // 宣言条件は、合法手の有無より先に判定する。宣言側が満たせば証明、相手側が満たせば反証。
    if (rule.satisfied(pos))
        return {or_node ? ProvenNumbers : DisprovenNumbers};

    // d = 0 で宣言条件は不成立
    if (or_node && d == 0)
        return {DisprovenNumbers};

    Evaluation e;
    if (options.lower_bound || options.ordering || uses_shortage(options.method))
    {
        const Shortage s = rule.shortage(pos, us);
        // 残り手数dのうち、宣言側が指すのは、どちらの手番でもd / 2手(端数切り捨て)。
        // 相手の手で不足分が減ることはないので、ANDノードでも、応手を調べる前に判定できる。
        if (pruned_by_bound(s, d / 2))
            return {DisprovenNumbers};
        e.shortage = s.pieces * options.weight_pieces + s.points * options.weight_points + s.king * options.weight_king;
    }

    if (const auto known = table.probe(table_key(pos), mode, d))
    {
        e.n = *known;
        return e;
    }

    // --- 未展開ノードの初期値

    if (uses_shortage(options.method))
        e.n.pn = Number(1 + e.shortage);
    if (options.mobility)
    {
        // 王手されていれば手が少ないので、実際に数える。それ以外は、2手前の同じ側の手の数で見積もる。
        Number moves = moveCounts[usize(d) + 2];
        if (pos.checkers())
        {
            const MoveList<LEGAL_ALL> evasions(pos);
            moves = Number(std::count_if(evasions.begin(), evasions.end(), [&](Move m) { return !or_node || allowed(pos, m); }));
            if (moves == 0)
                return {without_moves(or_node)};
        }
        else if (moves == 0)
            moves = 1;
        (or_node ? e.n.dn : e.n.pn) += moves - 1;
    }
    return e;
}

// 残り1手のANDノード。相手がどう応じても、次に宣言できるか。
// 相手に合法手がないときは、通常モードなら証明、厳格モードなら反証。
bool DfpnSolver::proven_after_any_reply(Position& pos) {
    if (enters_repetition(pos) || rule.satisfied(pos) || pruned_by_bound(rule.shortage(pos, us), 0))
        return false;
    const MoveList<LEGAL_ALL> replies(pos);
    for (Move m : replies)
    {
        pos.do_move(m);
        ++nodeCount;
        const bool ok = !enters_repetition(pos) && rule.satisfied(pos);
        pos.undo_move(m);
        if (!ok)
            return false;
    }
    return replies.size() != 0 || without_moves(false).proven();
}

// 残り2手のORノードを、全幅探索で確定させる。
Numbers DfpnSolver::search_two_plies(Position& pos) {
    const u64 before = nodeCount;
    for (Move m : MoveList<LEGAL_ALL>(pos))
    {
        if (!allowed(pos, m))
            continue;
        if (out_of_budget())
            return {};
        pos.do_move(m);
        ++nodeCount;
        const bool ok = proven_after_any_reply(pos);
        pos.undo_move(m);
        if (ok)
        {
            table.store(table_key(pos), mode, 2, ProvenNumbers, m.to_move16(), nodeCount - before);
            return ProvenNumbers;
        }
    }
    table.store(table_key(pos), mode, 2, DisprovenNumbers, Move16::none(), nodeCount - before);
    return DisprovenNumbers;
}

// posを根とする部分木を、証明数がlimit.pn以上か、反証数がlimit.dn以上になるまで調べる。
// evaluate()で決まる局面は、呼び出し側が除いてある。
Numbers DfpnSolver::visit(Position& pos, int d, Numbers limit) {
    if (out_of_budget())
        return {};

    const bool     or_node = pos.side_to_move() == us;
    const HASH_KEY key     = table_key(pos);
    const u64      before  = nodeCount;

    // 親が値を読んだ後に、別の手順で同じ局面が解けていることがある
    if (const auto known = table.probe(key, mode, d); known && known->solved())
        return *known;

    // 結果を置換表に書いて返す。moveは、ORノードを証明した手。
    const auto finish = [&](Numbers n, Move move = Move::none()) {
        table.store(key, mode, d, n, move.to_move16(), nodeCount - before);
        return n;
    };
    // ORノードは証明できた子が1つ、ANDノードは反証できた子が1つあれば、結果が決まる。
    const auto decides = [&](Numbers n) { return or_node ? n.proven() : n.disproven(); };

    // --- 展開

    const MoveList<LEGAL_ALL> moves(pos);
    if (moves.size() == 0)
        return finish(without_moves(or_node));

    auto& unsolved = children[usize(d)];
    unsolved.clear();
    Number candidates = 0;
    for (Move m : moves)
    {
        if (or_node && !allowed(pos, m))
            continue;
        ++candidates;
        pos.do_move(m);
        ++nodeCount;
        const Evaluation e = evaluate(pos, d - 1);
        pos.undo_move(m);
        if (decides(e.n))
            return finish(e.n, m);
        if (!e.n.solved())
            unsolved.push_back({e, m});
    }
    moveCounts[usize(d)] = candidates;
    if (options.ordering)
        std::stable_sort(unsolved.begin(), unsolved.end(), [&](const Child& a, const Child& b) {
            return or_node ? a.shortage < b.shortage : a.shortage > b.shortage;
        });

    // 残り3手のANDノードは、子(残り2手のORノード)をその場で確定させれば、結果が決まる
    if (options.direct && d == 3)
    {
        for (const Child& c : unsolved)
        {
            pos.do_move(c.move);
            ++nodeCount;
            const Numbers n = search_two_plies(pos);
            pos.undo_move(c.move);
            if (!n.solved())
                return {};  // 上限に達した
            if (n.disproven())
                return finish(n);
        }
        return finish(ProvenNumbers);
    }

    // --- 最も有望な子を選んで調べることを繰り返す

    for (;;)
    {
        // 残った子がなければ、ORノードは全部の手が反証され、ANDノードは全部の応手が証明されている
        if (unsolved.empty())
            return finish(or_node ? DisprovenNumbers : ProvenNumbers);

        // ORノード : 証明数は子の最小値、反証数は子の和。ANDノードはその逆。
        // df-wpnでは、和の代わりに「最大値 + (未解決の子の数 - 1)」を使う。
        const auto smaller = [&](const Numbers& n) { return or_node ? n.pn : n.dn; };
        const auto larger  = [&](const Numbers& n) { return or_node ? n.dn : n.pn; };
        usize      best    = 0;
        Number     first = Infinite, second = Infinite, sum = 0, greatest = 0;
        for (usize i = 0; i < unsolved.size(); ++i)
        {
            const Number v = smaller(unsolved[i].n);
            if (v < first)
            {
                second = first;
                first  = v;
                best   = i;
            }
            else
                second = std::min(second, v);
            sum      = add(sum, larger(unsolved[i].n));
            greatest = std::max(greatest, larger(unsolved[i].n));
        }
        const bool   weak     = uses_weak_sum(options.method);
        const Number others   = weak ? Number(unsolved.size() - 1) : sum - larger(unsolved[best].n);
        const Number combined = weak ? add(greatest, others) : sum;

        const Numbers total = or_node ? Numbers{first, combined} : Numbers{combined, first};
        if (total.pn >= limit.pn || total.dn >= limit.dn || aborted)
            return finish(total);

        // 子の閾値。最小値の側は、2番目の子を超えるまで。和の側は、この節の閾値から兄弟の分を引いた残り。
        const Number min_limit = std::min(or_node ? limit.pn : limit.dn, second + 1);
        const Number sum_limit = or_node ? limit.dn : limit.pn;
        const Number rest      = sum_limit >= Infinite ? Infinite : sum_limit - others;

        const Move move = unsolved[best].move;
        pos.do_move(move);
        ++nodeCount;
        const Numbers n = visit(pos, d - 1, or_node ? Numbers{min_limit, rest} : Numbers{rest, min_limit});
        pos.undo_move(move);

        if (decides(n))
            return finish(n, move);
        if (n.solved())
            unsolved.erase(unsolved.begin() + std::ptrdiff_t(best));
        else if (!aborted)
            unsolved[best].n = n;
    }
}

// 上限に達しないかぎり、posの結果を確定させる。posは、evaluate()で決まらない局面であること。
Numbers DfpnSolver::solve(Position& pos, int d) {
    if (options.direct && d == 2)
        return search_two_plies(pos);
    return visit(pos, d, {Infinite, Infinite});
}

SearchResult DfpnSolver::search(Position& root, Mode m, int d, const SearchLimits& l) {
    begin(root, m, d, l);

    SearchResult r;
    r.d      = d;
    r.filter = options.filter;
    // ルート局面そのものには、棋譜の千日手条件を適用しない(すでに現れている局面なので)
    Numbers n;
    if (rule.satisfied(root))
        n = ProvenNumbers;
    else if (d == 0 || pruned_by_bound(rule.shortage(root, us), d / 2))
        n = DisprovenNumbers;
    else if (const auto known = table.probe(table_key(root), mode, d); known && known->solved())
        n = *known;
    else
        n = solve(root, d);

    r.verdict      = n.proven() ? Verdict::Proven : n.disproven() ? Verdict::Disproven : Verdict::Unknown;
    r.nodes        = nodeCount;
    r.milliseconds = u64(now() - startTime);
    if (n.proven())
    {
        if (rule.satisfied(root))
        {
            r.d    = 0;
            r.move = Move::win();
        }
        else if (const auto at = table.proven_at(table_key(root), mode, d))
        {
            r.d    = at->d;
            r.move = root.to_move(at->move);
        }
    }
    return r;
}

SearchResult DfpnSolver::search_shortest(Position& root, Mode m, int d_max, const SearchLimits& l) {
    SearchResult total;
    for (int d = 0; d <= d_max; d += 2)
    {
        SearchLimits rest = l;
        if (l.nodes != 0)
            rest.nodes = l.nodes > total.nodes ? l.nodes - total.nodes : 1;
        if (l.milliseconds != 0)
            rest.milliseconds = l.milliseconds > total.milliseconds ? l.milliseconds - total.milliseconds : 1;

        const SearchResult r = search(root, m, d, rest);
        total.verdict        = r.verdict;
        total.filter         = r.filter;
        total.d              = r.d;
        total.move           = r.move;
        total.nodes += r.nodes;
        total.milliseconds += r.milliseconds;
        if (r.verdict != Verdict::Disproven)
            break;
    }
    return total;
}

// posは、残り手数d以内で証明できるORノードであること。
bool DfpnSolver::extract(Position& pos, int d, Proof& proof) {
    if (rule.satisfied(pos))
        return true;
    if (d < 2)
        return false;

    const std::string sfen = pos.sfen(-1);
    if (const auto it = proof.find(sfen); it != proof.end() && it->second.d <= d)
        return true;

    auto at = table.proven_at(table_key(pos), mode, d);
    if (!at)
    {
        // 置換表から失われているので、解き直す
        solve(pos, d);
        at = table.proven_at(table_key(pos), mode, d);
        if (!at)
            return false;
    }

    const Move move = pos.to_move(at->move);
    if (move == Move::none())
        return false;
    proof[sfen] = {to_usi_string(move), at->d};
    pos.do_move(move);
    bool ok = true;
    for (Move reply : MoveList<LEGAL_ALL>(pos))
    {
        pos.do_move(reply);
        ok = extract(pos, at->d - 2, proof);
        pos.undo_move(reply);
        if (!ok)
            break;
    }
    pos.undo_move(move);
    return ok;
}

bool DfpnSolver::extract_proof(Position& root, Mode m, int d, Proof& proof, const SearchLimits& l) {
    begin(root, m, d, l);
    proof.clear();
    return extract(root, d, proof);
}

}  // namespace YaneuraOu::Nyugyoku

#endif  // defined(USER_ENGINE)
