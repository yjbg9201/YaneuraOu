#include "../../../config.h"

#if defined(USER_ENGINE)

#include "declaration_engine.h"

#include <algorithm>
#include <atomic>
#include <sstream>
#include <string>
#include <vector>

#include "../../../extra/generic_thread.h"
#include "../../../extra/generic_worker.h"
#include "../../../extra/tools.h"
#include "../../../misc.h"
#include "../../../movegen.h"
#include "../../../usi.h"
#include "command.h"
#include "game_record.h"
#include "player.h"
#include "proof_check.h"
#include "usi_process.h"

namespace YaneuraOu::Nyugyoku {

namespace {

const Declaration27 rule27;
const KingInCamp    king_in_camp;

void info(const std::string& message) { sync_cout << "info string " << message << sync_endl; }

// "position sfen … moves …" から、現在の局面と、棋譜に現れた全局面の回数を求める。
bool replay(const std::string& command, Position& pos, History& history) {
    std::istringstream is(command);
    std::string        token, sfen;
    is >> token >> token;  // "position sfen"
    while (is >> token && token != "moves")
        sfen += (sfen.empty() ? "" : " ") + token;
    pos.set(sfen);
    ++history[pos.sfen(-1)];
    while (is >> token)
    {
        const Move m = USIEngine::to_move(pos, token);
        if (!m.is_ok())
            return false;
        pos.do_move(m);
        ++history[pos.sfen(-1)];
    }
    return true;
}

// "名前=値;名前=値" を分ける。
std::vector<std::pair<std::string, std::string>> split_options(const std::string& text) {
    std::vector<std::pair<std::string, std::string>> list;
    std::istringstream                               is(text);
    for (std::string item; std::getline(is, item, ';');)
    {
        const auto trim = [](const std::string& s) {
            const auto a = s.find_first_not_of(" \t"), b = s.find_last_not_of(" \t");
            return a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
        };
        const auto eq = item.find('=');
        if (eq != std::string::npos && !trim(item.substr(0, eq)).empty())
            list.emplace_back(trim(item.substr(0, eq)), trim(item.substr(eq + 1)));
    }
    return list;
}

class DeclarationEngine;

class SearchWorker final: public Generic::Worker {
   public:
    explicit SearchWorker(DeclarationEngine& e) :
        engine(e) {}
    void start_searching() override;

   private:
    DeclarationEngine& engine;
};

class DeclarationEngine final: public Engine {
   public:
    ~DeclarationEngine() override {
        threads.shutdown();
        normal.quit();
    }

    std::string get_engine_name() const override { return "NyugyokuSolver"; }
    std::string get_engine_author() const override { return "NyugyokuSolver"; }

    void add_options() override {
        // 共通の設定。ThreadsとUSI_Hashは、通常エンジンにそのまま渡す。(宣言ソルバは1スレッドで動く)
        Engine::add_options();
        options.add("USI_Hash", Option(1024, 1, MaxHashMB));

        // 通常エンジンの実行ファイルと、"名前=値;名前=値"の形で渡す設定
        options.add("NormalEngine", Option(""));
        options.add("NormalEngineOptions", Option(""));

        // 通常モードの証明が得られたときの方針。A : 詰みも受け入れる , B : 宣言を狙い続ける
        options.add("NyugyokuPolicy", Option({"A", "B"}, "A"));
        // 残り手数dの上限(偶数。奇数なら1小さい値として扱う)
        options.add("NyugyokuMaxDepth", Option(8, 2, 30));
        // 1手あたり、宣言ソルバに使う時間の上限(ミリ秒)と、そのうち厳格モードに割り当てる割合(%)
        options.add("NyugyokuTime", Option(3000, 1, 3600000));
        options.add("NyugyokuStrictPercent", Option(70, 1, 99));
        // 宣言ソルバの置換表(MB)
        options.add("NyugyokuHash", Option(256, 1, MaxHashMB));
        // 実戦の記録(JSON Lines)の出力先。空なら記録しない
        options.add("NyugyokuLog", Option(""));
        // この手数で引き分けになる規定があるときの手数。0なら規定なし。通常エンジンにも渡す
        options.add("MaxMovesToDraw", Option(0, 0, 100000));
    }

    void isready() override {
        wait_for_search_finished();
        prepare_solver();
        std::string error;
        if (!prepare_normal_engine(error))
            info("Error! : " + error);
        if (!recorder.open(options["NyugyokuLog"]))
            info("Error! : cannot open NyugyokuLog");
        Engine::isready();
    }

    void usinewgame() override {
        wait_for_search_finished();
        prepare_solver();
        recorder.new_game();
        player->new_game();
        normal.new_game();
    }

    void go(Search::LimitsType& l) override {
        wait_for_search_finished();
        if (l.mate != 0)
        {
            // 詰将棋には対応しない(USIで決められた応答)
            sync_cout << "checkmate notimplemented" << sync_endl;
            return;
        }
        if (threads.num_threads() == 0)
            resize_threads();
        prepare_solver();
        limits    = l;
        pondering = l.ponderMode;
        command   = position_history_as_usi().value_or("position sfen " + StartSFEN);
        threads.start_thinking();
    }

    void stop() override { threads.stop = true; }
    void set_ponderhit(bool b) override { pondering = b; }
    void wait_for_search_finished() override { threads.wait_for_search_finished(); }

    Generic::ThreadPool*       get_generic_threads() override { return &threads; }
    const Generic::ThreadPool* get_generic_threads() const override { return &threads; }

    // 宣言ソルバは1スレッドで動く。"Threads"は通常エンジンに渡す。
    void resize_threads() override {
        if (threads.num_threads() == 1)
            return;
        threads.resize(1);
        threads.set_workers([this](std::size_t) { return std::make_unique<SearchWorker>(*this); });
    }

    // 検証コマンド。一覧は"user help"で出力する。
    void user(std::istringstream& is) override { user_command(is); }

    void search();

   private:
    void        prepare_solver();
    bool        prepare_normal_engine(std::string& error);
    u64         solver_budget(Color us) const;
    std::string go_command(Color us, i64 used) const;
    std::string ask_normal_engine(Position& root, TimePoint start, std::string& source);
    void        report(const Position& root, const Decision& d, u64 milliseconds) const;

    Generic::ThreadPool                threads;
    std::unique_ptr<DeclarationPlayer> player;
    usize                              playerHash = 0;
    UsiEngine                          normal;
    std::string                        normalKey;  // 起動したときの設定。変わっていたら起動し直す
    GameRecorder                       recorder;

    // 探索1回ごとの値
    Search::LimitsType limits;
    std::atomic_bool   pondering{false};
    std::string        command;  // 通常エンジンに渡すpositionコマンド
};

void SearchWorker::start_searching() { engine.search(); }

void DeclarationEngine::prepare_solver() {
    const usize megabytes = usize(i64(options["NyugyokuHash"]));
    if (!player || playerHash != megabytes)
    {
        player.reset();
        player     = std::make_unique<DeclarationPlayer>(rule27, king_in_camp, megabytes << 20);
        playerHash = megabytes;
    }
    PlayerOptions o;
    o.max_depth      = int(i64(options["NyugyokuMaxDepth"])) / 2 * 2;
    o.policy         = options["NyugyokuPolicy"] == "B" ? Policy::B : Policy::A;
    o.strict_percent = int(i64(options["NyugyokuStrictPercent"]));
    player->set_options(o);
}

bool DeclarationEngine::prepare_normal_engine(std::string& error) {
    const std::string path = options["NormalEngine"], extra = options["NormalEngineOptions"];
    if (path.empty())
    {
        error = "NormalEngine is not set. Moves without proof will be arbitrary legal moves.";
        return false;
    }
    std::vector<std::pair<std::string, std::string>> list = {
      {"Threads", std::to_string(i64(options["Threads"]))},
      {"USI_Hash", std::to_string(i64(options["USI_Hash"]))},
    };
    if (i64(options["MaxMovesToDraw"]) != 0)
        list.emplace_back("MaxMovesToDraw", std::to_string(i64(options["MaxMovesToDraw"])));
    // 個別の設定は後から送るので、上の値より優先される
    for (const auto& item : split_options(extra))
        list.push_back(item);

    std::string key = path;
    for (const auto& [name, value] : list)
        key += "\n" + name + "=" + value;
    if (normal.alive() && key == normalKey)
        return normal.ready(error);
    normalKey = key;
    return normal.launch(path, list, error);
}

// ソルバに使ってよい時間。設定した上限と、この1手に使える時間の目安の半分の、小さいほう。
u64 DeclarationEngine::solver_budget(Color us) const {
    const i64 upper = i64(options["NyugyokuTime"]);
    if (limits.movetime != 0)
        return u64(std::max<i64>(1, std::min<i64>(upper, limits.movetime / 2)));
    const i64 available = limits.byoyomi[us] + limits.inc[us] + limits.time[us] / 20;
    if (!limits.use_time_management() || available == 0)
        return u64(upper);
    return u64(std::max<i64>(1, std::min<i64>(upper, available / 2)));
}

// 通常エンジンに渡すgoコマンド。ソルバが使った時間を、持ち時間から差し引く。
std::string DeclarationEngine::go_command(Color us, i64 used) const {
    if (limits.infinite)
        return "go infinite";
    std::string s = "go";
    if (limits.depth != 0)
        s += " depth " + std::to_string(limits.depth);
    if (limits.nodes != 0)
        s += " nodes " + std::to_string(limits.nodes);
    if (limits.movetime != 0)
        s += " movetime " + std::to_string(std::max<i64>(1, limits.movetime - used));
    if (!limits.use_time_management())
        return s;

    // 持ち時間から先に引き、足りない分を秒読みから引く
    i64       time[COLOR_NB] = {limits.time[BLACK], limits.time[WHITE]};
    const i64 from_main      = std::min<i64>(time[us], used);
    time[us] -= from_main;
    s += " btime " + std::to_string(time[BLACK]) + " wtime " + std::to_string(time[WHITE]);
    if (limits.byoyomi[us] != 0)
        s += " byoyomi " + std::to_string(std::max<i64>(1, limits.byoyomi[us] - (used - from_main)));
    if (limits.inc[BLACK] != 0 || limits.inc[WHITE] != 0)
        s += " binc " + std::to_string(limits.inc[BLACK]) + " winc " + std::to_string(limits.inc[WHITE]);
    return s;
}

// 考えずに返す手。先読みがはずれたときと、通常エンジンが使えないときに使う。
std::string any_legal_move(const Position& pos) {
    const MoveList<LEGAL_ALL> moves(pos);
    return moves.size() == 0 ? "resign" : to_usi_string(*moves.begin());
}

// 通常エンジンの手。応答しなくなっていたら、1度だけ起動し直す。
// それでもだめなら、時間切れや反則にならないように、合法手を1つ返す。
std::string DeclarationEngine::ask_normal_engine(Position& root, TimePoint start, std::string& source) {
    const auto pass = [](const std::string& line) { sync_cout << line << sync_endl; };
    for (int attempt = 0; attempt < 2; ++attempt)
    {
        std::string error;
        if (!normal.alive() && !prepare_normal_engine(error))
        {
            info("Error! : " + error);
            break;
        }
        // すでに停止の指示が来ているときは、考えさせずにすぐ手を返させる
        const std::string go = threads.stop && !limits.infinite ? "go nodes 1" : go_command(root.side_to_move(), i64(now() - start));
        const std::string move = normal.think(command, go, threads.stop, pass);
        if (!move.empty())
            return move;
        info("Error! : the normal engine has stopped responding");
    }
    source = "fallback";
    return any_legal_move(root);
}

// 判断の内容を、infoで出力する。(将棋のGUIでの文字化けを避けるため、英数字だけを使う)
void DeclarationEngine::report(const Position& root, const Decision& d, u64 milliseconds) const {
    if (d.source == Source::Declare)
    {
        sync_cout << "info depth 0 score mate 1 pv win" << sync_endl;
        return;
    }
    if (!d.entered)
        return;
    const auto text = [](const ModeReport& r) {
        if (!r.searched)
            return std::string("-");
        return std::string(r.verdict == Verdict::Proven ? "proven" : r.verdict == Verdict::Disproven ? "disproven" : "unknown")
             + "(d=" + std::to_string(r.d) + ",nodes=" + std::to_string(r.nodes) + ",ms=" + std::to_string(r.milliseconds) + ")";
    };
    info("nyugyoku strict=" + text(d.strict) + " normal=" + text(d.normal) + " source=" + name(d.source)
         + (d.conflict ? " CONFLICT" : ""));
    if (d.source == Source::Engine)
        return;

    // 読み筋。宣言か詰みに至るまでの手数の上限を、詰みの手数の形で表示する。
    RefShogi::Board board;
    std::string     error, line;
    if (d.proof_saved && RefShogi::parse_sfen(root.sfen(-1), board, error))
        for (const auto& move : RefShogi::longest_line(board, player->saved_proof()))
            line += " " + move;
    else
        line = " " + to_usi_string(d.move);
    sync_cout << "info depth " << d.d << " score mate " << d.d + 1 << " nodes " << d.strict.nodes + d.normal.nodes << " time "
              << milliseconds << " pv" << line << sync_endl;
}

void DeclarationEngine::search() {
    updateContext.onStart();

    // 先読みはしない。ponderhitか停止の指示を待つだけにする。
    while (pondering && !threads.stop)
        Tools::sleep(1);
    const TimePoint start = limits.ponderMode ? now() : limits.startTime;

    auto    root = std::make_unique<Position>();
    History history;
    if (!replay(command, *root, history))
        info("Error! : cannot replay the game record");
    if (pondering)
    {
        // 先読みがはずれた。返した手は捨てられるので、考えもせず、記録にも残さない。
        updateContext.onBestmove(any_legal_move(*root), "");
        return;
    }
    const Color us  = root->side_to_move();
    const int   ply = root->game_ply();

    MoveRecord record;
    record.sfen   = root->sfen();
    record.ply    = ply;
    record.policy = player->get_options().policy;
    record.budget = solver_budget(us);

    // 規定の手数で引き分けになるなら、それまでに宣言できる証明だけを探す
    const int max_moves   = int(i64(options["MaxMovesToDraw"]));
    const int depth_limit = max_moves == 0 ? std::numeric_limits<int>::max() : std::max(0, max_moves - ply);

    record.decision = player->decide(*root, history, record.budget, depth_limit, &threads.stop);
    record.source   = name(record.decision.source);
    report(*root, record.decision, u64(now() - start));
    if (record.decision.source == Source::Engine)
        record.move = ask_normal_engine(*root, start, record.source);
    else
        record.move = record.decision.source == Source::Declare ? "win" : to_usi_string(record.decision.move);

    // 無制限の探索では、停止の指示が来るまで手を返してはならない
    while (limits.infinite && !threads.stop)
        Tools::sleep(1);
    record.milliseconds = u64(now() - start);

    if (const Move m = USIEngine::to_move(*root, record.move); m.is_ok())
    {
        root->do_move(m);
        record.mate = MoveList<LEGAL_ALL>(*root).size() == 0;
        root->undo_move(m);
    }
    // 対局ではない検討(無制限の探索)は、記録に含めない
    if (!limits.infinite)
        recorder.add(record);
    updateContext.onBestmove(record.move, "");
}

}  // namespace

std::unique_ptr<IEngine> make_declaration_engine() { return std::make_unique<DeclarationEngine>(); }

}  // namespace YaneuraOu::Nyugyoku

#endif  // defined(USER_ENGINE)
