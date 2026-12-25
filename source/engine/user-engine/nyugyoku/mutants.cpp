#include "../../../config.h"

#if defined(USER_ENGINE)

#include "mutants.h"

#include <algorithm>
#include <memory>

#include "../../../movegen.h"
#include "../../../position.h"
#include "../../../usi.h"
#include "declaration_rule.h"
#include "position_search.h"
#include "random_position.h"
#include "ref_search.h"

namespace YaneuraOu::Nyugyoku {

using RefShogi::Mode;

namespace {

const Declaration27 rule27;

enum Mutant {
    None,
    Pieces9, Pieces11, KingPoint, Sente27, Gote28, IgnoreCheck, IgnoreKingPlace, OutsidePoints, OutsidePieces,
    NoHandPoints, PromotedBig1, DeclareEarly,
    StrictMateProven, NormalMateDisproven, StalemateDisproven, NoOpponentDeclaration,
    OrSkipsNonPromotion, AndSkipsNonPromotion, OrAllowsDropMate, AndAllowsDropMate, KingStaysInCamp, AndSkipsDrops,
    MovesBeforeDeclaration,
    FilterOpponent, PlusNoEvasions, PlusNoCaptures, PlusNoKingMoves, CampNoDrops,
    BoundInNormal, BoundTooHigh, BoundFivePoints,
    MutantCount
};

struct MutantInfo {
    const char* name;
    const char* text;
    Filter      base = Filter::None;  // どの絞り込みの結果と比べるか
};

const MutantInfo Infos[MutantCount] = {
  {"none", "誤りなし"},
  {"pieces9", "必要枚数を9枚にする(玉を枚数に数える誤りと同じ)"},
  {"pieces11", "必要枚数を11枚にする"},
  {"king_point", "玉を1点と数える"},
  {"sente27", "先手も27点で宣言できることにする"},
  {"gote28", "後手にも28点を求める"},
  {"ignore_check", "王手されていても宣言できることにする"},
  {"ignore_king_place", "玉が敵陣の外でも宣言できることにする"},
  {"outside_points", "敵陣の外の駒も点数に数える"},
  {"outside_pieces", "敵陣の外の駒も枚数に数える"},
  {"no_hand_points", "持ち駒を点数に数えない"},
  {"promoted_big1", "竜と馬を1点と数える"},
  {"declare_early", "宣言側の手の直後に条件を満たせば、相手の応手を待たずに証明とする"},
  {"strict_mate_proven", "厳格モードで詰みを証明とする"},
  {"normal_mate_disproven", "通常モードで詰みを反証とする"},
  {"stalemate_disproven", "通常モードで、王手でない合法手なしを反証とする"},
  {"no_opponent_declaration", "相手側の宣言を見落とす"},
  {"or_skips_nonpromotion", "宣言側の不成を省く(MoveList<LEGAL>)"},
  {"and_skips_nonpromotion", "相手側の不成を省く(MoveList<LEGAL>)"},
  {"or_allows_drop_mate", "宣言側の打ち歩詰めを許す"},
  {"and_allows_drop_mate", "相手側の打ち歩詰めを許す"},
  {"king_stays_in_camp", "宣言側の玉が敵陣の外に出る手を省く"},
  {"and_skips_drops", "相手側の駒を打つ手を省く"},
  {"moves_before_declaration", "合法手がないことを、宣言条件より先に判定する"},
  {"filter_opponent", "camp_to_plusで、相手側の手も絞り込む", Filter::CampToPlus},
  {"plus_no_evasions", "camp_to_plusで、王手への応手を忘れる", Filter::CampToPlus},
  {"plus_no_captures", "camp_to_plusで、駒取りを忘れる", Filter::CampToPlus},
  {"plus_no_king_moves", "camp_to_plusで、玉の移動を忘れる", Filter::CampToPlus},
  {"camp_no_drops", "camp_toで、打つ手を忘れる", Filter::CampTo},
  {"bound_in_normal", "下限による枝刈りを、通常モードでも使う"},
  {"bound_too_high", "下限が2以上のとき、1大きく見積もる"},
  {"bound_five_points", "下限の計算で、点数は1手で5点までしか増えないとする"},
};

int find_mutant(const std::string& name) {
    for (int i = 0; i < MutantCount; ++i)
        if (name == Infos[i].name)
            return i;
    return -1;
}

// color側が宣言条件を満たすか。誤りの種類に応じて判定を変える。
bool declared(const Position& pos, Color us, Mutant mu) {
    bool king_in_camp = false;
    int  pieces = 0, points = 0;
    for (int sq = 0; sq < SQ_NB; ++sq)
    {
        const Piece pc = pos.piece_on(Square(sq));
        if (pc == NO_PIECE || color_of(pc) != us)
            continue;
        const Rank      r    = relative_rank(us, rank_of(Square(sq)));
        const PieceType pt   = type_of(pc);
        const bool      camp = r <= RANK_3;
        if (pt == KING)
        {
            king_in_camp = camp || mu == IgnoreKingPlace;
            points += mu == KingPoint && camp;
            continue;
        }
        const bool big = pt == BISHOP || pt == ROOK || ((pt == HORSE || pt == DRAGON) && mu != PromotedBig1);
        if (camp || mu == OutsidePieces)
            ++pieces;
        if (camp || mu == OutsidePoints)
            points += big ? 5 : 1;
    }
    if (mu != NoHandPoints)
    {
        const Hand h = pos.hand_of(us);
        for (PieceType pt : {PAWN, LANCE, KNIGHT, SILVER, GOLD, BISHOP, ROOK})
            points += hand_count(h, pt) * (pt == BISHOP || pt == ROOK ? 5 : 1);
    }
    const bool checked     = bool(pos.attackers_to(~us, pos.square<KING>(us)));
    const int  need_pieces = mu == Pieces9 ? 9 : mu == Pieces11 ? 11 : 10;
    const int  need_points = us == BLACK ? (mu == Sente27 ? 27 : 28) : (mu == Gote28 ? 28 : 27);
    return king_in_camp && (!checked || mu == IgnoreCheck) && pieces >= need_pieces && points >= need_points;
}

class MutantSearch {
   public:
    MutantSearch(Color us_, Mode mode_, Mutant mu_, Filter filter_, u64 limit_ = 0) :
        us(us_), mode(mode_), mu(mu_), filter(filter_), limit(limit_) {}

    bool or_node(Position& pos, int d) {
        ++nodes;
        if (mu == MovesBeforeDeclaration && MoveList<LEGAL_ALL>(pos).size() == 0)
            return false;
        if (declared(pos, us, mu))
            return true;
        if (d == 0 || over() || pruned(pos, d))
            return false;
        for (Move m : moves(pos, mu == OrSkipsNonPromotion, mu == OrAllowsDropMate, false))
        {
            if (!passes(pos, m))
                continue;
            if (mu == KingStaysInCamp && !m.is_drop() && type_of(pos.piece_on(m.from_sq())) == KING
                && relative_rank(us, rank_of(m.to_sq())) > RANK_3)
                continue;
            pos.do_move(m);
            const bool ok = and_node(pos, d - 1);
            pos.undo_move(m);
            if (ok)
                return true;
            if (aborted)
                return false;
        }
        return false;
    }

    bool aborted = false;
    u64  nodes   = 0;

   private:
    bool over() {
        aborted |= limit != 0 && nodes > limit;
        return aborted;
    }

    bool and_node(Position& pos, int d) {
        ++nodes;
        if (mu == DeclareEarly && declared(pos, us, mu))
            return true;
        if (mu == MovesBeforeDeclaration && MoveList<LEGAL_ALL>(pos).size() == 0)
            return mode == Mode::Normal;
        if (mu != NoOpponentDeclaration && declared(pos, ~us, mu))
            return false;
        const auto list = moves(pos, mu == AndSkipsNonPromotion, mu == AndAllowsDropMate, mu == AndSkipsDrops);
        if (list.empty())
        {
            if (mode == Mode::Strict)
                return mu == StrictMateProven;
            return mu != NormalMateDisproven && !(mu == StalemateDisproven && !pos.checkers());
        }
        for (Move m : list)
        {
            if (mu == FilterOpponent && !passes(pos, m))
                continue;
            pos.do_move(m);
            const bool ok = or_node(pos, d - 1);
            pos.undo_move(m);
            if (!ok)
                return false;
        }
        return true;
    }

    // 絞り込みに入る手か
    bool passes(const Position& pos, Move m) const {
        const bool to_camp = relative_rank(us, rank_of(m.to_sq())) <= RANK_3;
        if (filter == Filter::None || (to_camp && !(mu == CampNoDrops && m.is_drop())))
            return true;
        if (filter == Filter::CampTo)
            return false;
        const bool king = !m.is_drop() && type_of(pos.piece_on(m.from_sq())) == KING;
        return (pos.checkers() && mu != PlusNoEvasions) || (pos.piece_on(m.to_sq()) != NO_PIECE && mu != PlusNoCaptures)
            || (king && mu != PlusNoKingMoves);
    }

    // 誤った下限による枝刈り
    bool pruned(const Position& pos, int d) const {
        if (mu != BoundInNormal && mu != BoundTooHigh && mu != BoundFivePoints)
            return false;
        if (mode == Mode::Normal && mu != BoundInNormal)
            return false;
        const Shortage s    = rule27.shortage(pos, us);
        const int      need = mu == BoundFivePoints ? std::max(s.pieces + s.king, (s.points + 4) / 5)
                                                    : s.min_moves() + (mu == BoundTooHigh && s.min_moves() >= 2);
        return d / 2 < need;
    }

    static std::vector<Move> moves(const Position& pos, bool skip_nonpromotion, bool allow_drop_mate, bool skip_drops) {
        std::vector<Move> v;
        if (skip_nonpromotion)
            for (Move m : MoveList<LEGAL>(pos))
                v.push_back(m);
        else
            for (Move m : MoveList<LEGAL_ALL>(pos))
                v.push_back(m);
        if (allow_drop_mate)
        {
            // 打ち歩詰めとして除かれた手は、王手が残らず二歩でもない歩打ちのうち、合法手にないもの
            RefShogi::Board b;
            std::string     err;
            RefShogi::parse_sfen(pos.sfen(-1), b, err);
            for (const auto& m : RefShogi::pawn_drop_mates(b))
                v.push_back(make_move_drop(PAWN, File(8 - m.to_col) | Rank(m.to_row), pos.side_to_move()));
        }
        if (skip_drops)
            v.erase(std::remove_if(v.begin(), v.end(), [](Move m) { return m.is_drop(); }), v.end());
        return v;
    }

    Color  us;
    Mode   mode;
    Mutant mu;
    Filter filter;
    u64    limit;
};

enum Answer { Disproven, Proven, Unknown };

Answer solve(Position& pos, Mode mode, Mutant mu, int d, u64 limit, Filter filter = Filter::None) {
    MutantSearch s(pos.side_to_move(), mode, mu, filter, limit);
    const bool   ok = s.or_node(pos, d);
    return ok ? Proven : s.aborted ? Unknown : Disproven;
}

bool prepare(const std::string& sfen, Position& pos) {
    RefShogi::Board b;
    std::string     err;
    if (!RefShogi::parse_sfen(sfen, b, err) || !RefShogi::validate(b).empty())
        return false;
    pos.set(RefShogi::to_sfen(b) + " 1");
    rule27.prepare(pos);
    return true;
}

}  // namespace

bool measure_mutants(const Args& args) {
    std::vector<std::vector<std::string>> rows;
    if (!read_tsv(args.str("in"), rows))
        return false;
    const int threads = int(args.num("threads", 4));
    const u64 limit4  = u64(args.num("d4_nodes", 0));    // 0ならd = 4を調べない
    const int only    = find_mutant(args.str("only"));  // 1種類だけを調べるとき

    // ids=HF なら、番号がHかFで始まる局面だけを使う
    const std::string ids = args.str("ids");
    if (!ids.empty())
        rows.erase(std::remove_if(rows.begin(), rows.end(), [&](const auto& r) { return ids.find(r[0][0]) == std::string::npos; }),
                   rows.end());

    Checker          check("誤りなしの変異は参照実装と一致する");
    std::mutex       mtx;
    std::atomic<int> count[MutantCount][3] = {};
    std::string      sample[MutantCount][3];

    parallel_for(rows.size(), threads, [&](usize i, int) {
        auto pos = std::make_unique<Position>();
        if (!check.expect(prepare(rows[i][1], *pos), rows[i][0] + " 局面が不正"))
            return;
        for (int di = 0; di < (limit4 ? 3 : 2); ++di)
        {
            const int d     = di * 2;
            const u64 limit = d == 4 ? limit4 : 0;
            Answer    truth[3][2];  // [絞り込み][モード]
            for (int f = 0; f < 3; ++f)
                for (int k = 0; k < 2; ++k)
                {
                    truth[f][k] = solve(*pos, Mode(k), None, d, limit, Filter(f));
                    PositionReferenceSearch ref(pos->side_to_move(), Mode(k), rule27);
                    ref.set_filter(Filter(f));
                    ref.set_node_limit(limit);
                    const bool proven = ref.prove(*pos, d);
                    check.expect(truth[f][k] == (proven ? Proven : ref.aborted() ? Unknown : Disproven), rows[i][0]);
                }
            for (int mu = 1; mu < MutantCount; ++mu)
            {
                if (only > 0 && mu != only)
                    continue;
                bool         detected = false;
                const Filter base     = Infos[mu].base;
                for (int k = 0; k < 2 && !detected; ++k)
                    if (truth[int(base)][k] != Unknown)
                    {
                        const Answer a = solve(*pos, Mode(k), Mutant(mu), d, limit * 4, base);
                        detected       = a != Unknown && a != truth[int(base)][k];
                    }
                if (!detected)
                    continue;
                ++count[mu][di];
                std::lock_guard<std::mutex> lock(mtx);
                if (sample[mu][di].empty() || rows[i][0] < sample[mu][di])
                    sample[mu][di] = rows[i][0];
            }
        }
    });
    sync_cout << "  入れた誤り : 検出できる局面数 d=0 / d=2 / d=4 (例)" << sync_endl;
    int missed = 0;
    for (int mu = 1; mu < MutantCount; ++mu)
    {
        if (only > 0 && mu != only)
            continue;
        std::string s = std::string("  ") + Infos[mu].name + " : ";
        for (int di = 0; di < 3; ++di)
            s += (di ? " / " : "") + (di == 2 && !limit4 ? std::string("-") : std::to_string(count[mu][di]))
               + (sample[mu][di].empty() ? "" : " (" + sample[mu][di] + ")");
        const bool any = count[mu][0] + count[mu][1] + count[mu][2] > 0;
        missed += !any;
        sync_cout << s << "  " << Infos[mu].text << (any ? "" : "  ← 検出できない") << sync_endl;
    }
    if (only <= 0)
        sync_cout << (missed ? "FAIL " : "PASS ") << "誤りの検出 : " << (MutantCount - 1 - missed) << " / "
                  << (MutantCount - 1) << " 種類" << sync_endl;
    return check.report() && missed == 0;
}

bool find_positions(const Args& args) {
    const usize count   = usize(args.num("n", 10000));
    const usize want    = usize(args.num("want", 100));
    const int   threads = int(args.num("threads", 4));
    const u64   seed    = u64(args.num("seed", 1));
    const int   d       = int(args.num("d", 2));
    const u64   limit   = u64(args.num("nodes", 3000000));
    const auto  prefix  = args.str("prefix", "r");
    // 集める条件。変異の名前なら「その誤りで結果が変わる局面」。
    // proven = 厳格モードで証明, split = 厳格は反証で通常は証明, any = すべて
    const std::string what   = args.str("what", "any");
    const int         mutant = find_mutant(what);
    if (mutant < 0 && what != "any" && what != "proven" && what != "split")
    {
        sync_cout << "whatが不正: " << what << sync_endl;
        return false;
    }
    RandomPositionOptions opt;
    opt.king_in_camp = true;
    opt.king_outside = args.num("king_outside", 0) != 0;
    opt.few_moves    = args.num("few_moves", 0) != 0;
    const bool in_check = args.num("in_check", 0) != 0;  // 手番側が王手されている局面だけを調べる

    std::vector<std::string> found(count);
    std::atomic<usize>       hits{0};
    parallel_for(count, threads, [&](usize i, int) {
        if (hits >= want)
            return;
        Rng             rng(seed * 1000003 + i);
        RefShogi::Board b;
        if (!random_position(rng, b, opt))
            return;
        thread_local auto pos = std::make_unique<Position>();
        if (in_check && !RefShogi::in_check(b, b.turn))
            return;
        pos->set(RefShogi::to_sfen(b) + " 1");
        rule27.prepare(*pos);

        bool ok = what == "any";
        if (mutant > 0)
            for (int k = 0; k < 2 && !ok; ++k)
            {
                const Filter base  = Infos[mutant].base;
                const Answer wrong = solve(*pos, Mode(k), Mutant(mutant), d, limit, base);
                if (wrong == Unknown)
                    continue;
                const Answer truth = solve(*pos, Mode(k), None, d, limit, base);
                ok                 = truth != Unknown && truth != wrong;
            }
        else if (what != "any")
        {
            // d-2 では証明できず、dで初めて証明できるものを選ぶ
            const Mode mode = what == "proven" ? Mode::Strict : Mode::Normal;
            ok = solve(*pos, mode, None, d, limit) == Proven && solve(*pos, mode, None, d - 2, limit) == Disproven
              && (what == "proven" || solve(*pos, Mode::Strict, None, d, limit) == Disproven);
        }
        if (ok)
        {
            found[i] = RefShogi::to_sfen(b) + " 1";
            ++hits;
        }
    });

    std::ofstream os(args.str("out"), std::ios::binary);
    usize         n = 0;
    for (const auto& s : found)
        if (!s.empty() && n < want)
        {
            const std::string number = std::to_string(++n);
            os << prefix << std::string(number.size() < 3 ? 3 - number.size() : 0, '0') << number << "\t" << s << "\n";
        }
    sync_cout << "  " << what << " d=" << d << " : " << n << " 局面" << sync_endl;
    return bool(os);
}

}  // namespace YaneuraOu::Nyugyoku

#endif  // defined(USER_ENGINE)
