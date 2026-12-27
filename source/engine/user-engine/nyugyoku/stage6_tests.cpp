#include "../../../config.h"

#if defined(USER_ENGINE)

#include "stage6_tests.h"

#include "seek.h"

namespace YaneuraOu::Nyugyoku {

namespace {

// 1手番の場面。エンジンの答えと、続けてよいかどうか。
struct Scene {
    bool       allowed;
    Evaluation full, rest;    // 通常エンジンの答え
    Evaluation wish, check;   // 宣言を狙うエンジンの答えと、それを読み直した結果
    bool       repeats;
    int        stop_after;    // この回数だけ探索したら、続けられなくなる
};

constexpr int Least = 3000;

std::string show(const Evaluation& e) { return e.move + ":" + (e.mate ? "mate " : "") + std::to_string(e.score); }

}  // namespace

// すべての場面を2手番続けて試し、満たすべき性質を確かめる。
bool test_seek(const Args&) {
    Checker check("詰みより宣言を選ぶ判断");

    // 通常エンジンの答え。Nは手の名前で、どの探索の答えかを区別できるようにする
    const auto usual = [](const std::string& move) {
        return std::vector<Evaluation>{{move, 2999, false}, {move, 3000, false}, {move, 5, true}, {move, -4, true}, {move, 0, true}, {"resign", 0, false}, {"", 0, false}};
    };
    const std::vector<Evaluation> wishes = {{"W", 500, false}, {"W", -20000, false}, {"W", 7, true}, {"W", -3, true}, {"W", 0, true}, {"resign", 0, false}, {"", 0, false}};
    const std::vector<Evaluation> checks = {{"W", 2999, false}, {"W", 3000, false}, {"W", 3, true}, {"W", -3, true}, {"X", 9000, false}, {"", 0, false}};

    std::vector<Scene> scenes;
    for (const bool allowed : {true, false})
        for (const auto& f : usual("F"))
            for (const auto& r : {Evaluation{"R", 2999, false}, Evaluation{"R", 1, true}})
                for (const auto& w : wishes)
                    for (const auto& c : checks)
                        for (const bool repeats : {false, true})
                            for (const int stop_after : {0, 1, 2, 9})
                                scenes.push_back({allowed, f, r, w, c, repeats, stop_after});

    int sought = 0, kept = 0;
    // 前の手番の後の状態。0 : 対局の始まり , 1 : 勝勢だが狙えなかった(時間切れ) , 2 : 宣言を狙う手を指した , 3 : 狙いをやめた
    for (int before = 0; before < 4; ++before)
        for (const Scene& s : scenes)
        {
            DeclarationSeeker seeker;
            seeker.set_least(Least);
            std::string order;
            int         searches = 0;
            const Scene* now     = nullptr;
            SeekActions  a;
            a.usual   = [&](Effort e) { ++searches; order += e == Effort::Full ? 'F' : 'R'; return e == Effort::Full ? now->full : now->rest; };
            a.choose  = [&] { ++searches; order += 'W'; return now->wish; };
            a.confirm = [&](const std::string& move) { ++searches; order += 'C'; check.expect(move == now->wish.move, "選んだ手と違う手を読み直した"); return now->check; };
            a.repeats = [&](const std::string&) { return now->repeats; };
            a.may_continue = [&](bool) { return searches < now->stop_after; };

            const Evaluation lead{"F", 4000, false}, good{"W", 4000, false};
            const Scene first[] = {{}, {true, lead, lead, {}, {}, false, 0}, {true, lead, lead, {"W", 1, false}, good, false, 9}, {false, lead, lead, good, good, false, 9}};
            if (before != 0)
            {
                now = &first[before];
                seeker.decide(a, now->allowed);
                check.expect(seeker.is_seeking() == (before == 2), "前の手番の後の状態");
            }
            now      = &s;
            searches = 0;
            order.clear();
            const SeekReport r = seeker.decide(a, s.allowed);

            const std::string where = "場面 " + std::to_string(before) + " 許可=" + std::to_string(s.allowed) + " F=" + show(s.full) + " R=" + show(s.rest)
                                    + " W=" + show(s.wish) + " C=" + show(s.check) + " 反復=" + std::to_string(s.repeats)
                                    + " 打ち切り=" + std::to_string(s.stop_after) + " 順序=" + order;
            // 答えの良し悪しを、実装とは別に書き下す
            const auto wins    = [](const Evaluation& e) { return e.mate ? e.score >= 1 : e.score > Least - 1; };
            const bool leading = s.allowed && (before == 1 || before == 2);  // 前の手番から勝勢
            const bool tries   = s.allowed && (leading || (wins(s.full) && s.stop_after > 1));
            const bool named   = s.wish.move == "W";
            const bool proved  = named && s.wish.mate && s.wish.score >= 1;
            const bool unclear = named && !s.wish.mate;
            const int  done    = leading ? 1 : 2;  // 宣言を狙うエンジンが選び終えたときの、探索の回数
            const bool checked = tries && unclear && s.stop_after > done;
            const bool take    = tries && (proved || (checked && s.check.move == "W" && wins(s.check) && !s.repeats));

            std::string expected = leading ? "" : "F";
            if (tries)
                expected += checked ? "WC" : "W";
            if (leading && !take)
                expected += "R";
            check.expect(order == expected, "探索の順序が違う(期待 " + expected + ") " + where);
            check.expect(r.sought == take && r.move == (take ? "W" : leading ? s.rest.move : s.full.move), "指す手が違う: " + r.move + " " + where);
            check.expect(seeker.is_seeking() == take, "狙っているかどうかの記憶が違う " + where);
            check.expect(r.wish.has_value() == tries && r.check.has_value() == checked && r.usual.has_value() == !(leading && take), "経過の記録が違う " + where);
            sought += take;
            kept += !take;

            // 次の手番。勝勢と分かっていれば、通常エンジンの1手分の探索を省いて、すぐに狙う
            const Scene next{true, lead, lead, good, good, false, 9};
            const bool  known = take || (leading ? wins(s.rest) : s.allowed && wins(s.full) && !tries);
            now      = &next;
            searches = 0;
            order.clear();
            seeker.decide(a, true);
            check.expect(order == (known ? "WC" : "FWC"), "次の手番の始め方が違う: " + order + " " + where);
            seeker.new_game();
            order.clear();
            searches = 0;
            seeker.decide(a, true);
            check.expect(order == "FWC", "対局が変わっても、前の対局の状態が残っている " + where);
        }
    sync_cout << "  宣言を狙う手を指した場面 " << sought << " , 通常エンジンの手を指した場面 " << kept << sync_endl;
    return check.report();
}

}  // namespace YaneuraOu::Nyugyoku

#endif  // defined(USER_ENGINE)
