#include "../../../config.h"

#if defined(USER_ENGINE)

#include "declaration_engine.h"

#include <algorithm>
#include <atomic>
#include <functional>
#include <limits>
#include <sstream>
#include <string>
#include <utility>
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
#include "seek.h"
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

// infoの行から、最善の読み筋の評価値を読む。読み筋のない行と、2番目以降の候補手の行は使わない。
void read_score(const std::string& line, Evaluation& e) {
    std::istringstream is(line);
    std::string        token, kind;
    int                rank = 1, value = 0;
    bool               pv = false;
    while (is >> token && token != "pv" && token != "string")
        if (token == "multipv")
            is >> rank;
        else if (token == "score")
            is >> kind >> value;
    pv = token == "pv";
    if (!pv || rank != 1 || (kind != "cp" && kind != "mate"))
        return;
    e.score = value;
    e.mate  = kind == "mate";
}

// 宣言を狙うときの、1回の探索量の割合(%)。合わせて1手分になる。
constexpr int SeekPart = 40, SeekRest = 20;
// 1回の探索に最低限必要な時間(ミリ秒)。取れなければ、宣言を狙わない。
constexpr i64 SeekMinimum = 20;
// 手数の上限があるとき、宣言をあきらめて詰ませるために残す手数
constexpr int SeekReserve = 30;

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
        normal.engine.quit();
        seek.engine.quit();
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

        // 方針Bで、宣言を狙うエンジン。詰みより宣言を優先する設定(PreferDeclaration)のある、やねうら王の実行ファイル。
        // 空なら使わない。設定は、通常エンジンと同じものを渡した後に、SeekEngineOptionsを渡す。
        options.add("SeekEngine", Option(""));
        options.add("SeekEngineOptions", Option(""));
        // 通常エンジンの評価値がこれ以上なら、勝勢とみなして宣言を狙う
        options.add("NyugyokuSeekValue", Option(3000, 0, 30000));
        // 時間を指定された対局で、宣言を狙う手番に、通信の遅れなどのために残す時間(ミリ秒)
        options.add("NyugyokuSeekMargin", Option(1200, 0, 10000));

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
        if (!prepare_seek_engine(error))
            info("Error! : SeekEngine is not used. " + error);
        if (!recorder.open(options["NyugyokuLog"]))
            info("Error! : cannot open NyugyokuLog");
        Engine::isready();
    }

    void usinewgame() override {
        wait_for_search_finished();
        prepare_solver();
        recorder.new_game();
        player->new_game();
        seeker.new_game();
        normal.engine.new_game();
        seek.engine.new_game();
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
    // 別プロセスのエンジン
    struct Child {
        UsiEngine   engine;
        std::string key;  // 起動したときの設定。変わっていたら起動し直す
    };
    using EngineOptions = std::vector<std::pair<std::string, std::string>>;

    void          prepare_solver();
    EngineOptions common_options() const;
    bool          prepare(Child& child, const std::string& path, const EngineOptions& list, std::string& error);
    bool          prepare_normal_engine(std::string& error);
    bool          prepare_seek_engine(std::string& error);
    bool          use_seek_engine() const { return options["NyugyokuPolicy"] == "B" && !std::string(options["SeekEngine"]).empty(); }
    i64           seek_time(Color us, i64 used, bool started) const;
    std::string   part_command(Color us, i64 used, bool started, int percent) const;
    SeekReport    seek_declaration(Position& root, const History& history, TimePoint start, std::string& source);

    u64         solver_budget(Color us) const;
    std::string go_command(Color us, i64 used) const;
    // go : 渡すgoコマンドを作る。起動し直したときは、その分の時間を引いて作り直す
    std::string ask_normal_engine(Position& root, const std::function<std::string()>& go, std::string& source,
                                  const UsiEngine::Lines& on_info);
    void        report(const Position& root, const Decision& d, u64 milliseconds) const;

    Generic::ThreadPool                threads;
    std::unique_ptr<DeclarationPlayer> player;
    usize                              playerHash = 0;
    Child                              normal;  // 通常エンジン
    Child                              seek;    // 宣言を狙うエンジン
    DeclarationSeeker                  seeker;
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
    o.skip_unused    = use_seek_engine();
    player->set_options(o);
    seeker.set_least(int(i64(options["NyugyokuSeekValue"])));
}

// 通常エンジンと、宣言を狙うエンジンに、共通して渡す設定
DeclarationEngine::EngineOptions DeclarationEngine::common_options() const {
    EngineOptions list = {
      {"Threads", std::to_string(i64(options["Threads"]))},
      {"USI_Hash", std::to_string(i64(options["USI_Hash"]))},
    };
    if (i64(options["MaxMovesToDraw"]) != 0)
        list.emplace_back("MaxMovesToDraw", std::to_string(i64(options["MaxMovesToDraw"])));
    // 個別の設定は後から送るので、上の値より優先される
    for (const auto& item : split_options(options["NormalEngineOptions"]))
        list.push_back(item);
    return list;
}

// 動いていないか、設定が変わっていたら、起動する。
bool DeclarationEngine::prepare(Child& child, const std::string& path, const EngineOptions& list, std::string& error) {
    std::string key = path;
    for (const auto& [name, value] : list)
        key += "\n" + name + "=" + value;
    if (child.engine.alive() && key == child.key)
        return child.engine.ready(error);
    child.key = key;
    return child.engine.launch(path, list, error);
}

bool DeclarationEngine::prepare_normal_engine(std::string& error) {
    const std::string path = options["NormalEngine"];
    if (path.empty())
    {
        error = "NormalEngine is not set. Moves without proof will be arbitrary legal moves.";
        return false;
    }
    return prepare(normal, path, common_options(), error);
}

// 使わない設定ならtrue。
bool DeclarationEngine::prepare_seek_engine(std::string& error) {
    if (!use_seek_engine())
    {
        seek.engine.quit();
        return true;
    }
    EngineOptions list = common_options();
    list.emplace_back("PreferDeclaration", "true");
    for (const auto& item : split_options(options["SeekEngineOptions"]))
        list.push_back(item);
    if (!prepare(seek, options["SeekEngine"], list, error))
        return false;
    // 無改造のやねうら王を指定すると、詰みで勝つ手を「宣言を狙う手」と取り違えてしまう
    if (!seek.engine.has_option("PreferDeclaration"))
    {
        seek.engine.quit();
        error = "It does not have the option PreferDeclaration.";
        return false;
    }
    return true;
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

// 宣言を狙う手番で、使ってよい時間(ミリ秒)。時間を指定されていなければ、上限なし。
//  used    : この手番で、すでに使った時間
//  started : この手番で狙い始めた。(usedの大部分は通常エンジンの1手分なので、目安からは引かない)
i64 DeclarationEngine::seek_time(Color us, i64 used, bool started) const {
    if (limits.movetime != 0)
        return limits.movetime - used;
    if (!limits.use_time_management())
        return std::numeric_limits<i64>::max();
    const i64 bonus  = limits.byoyomi[us] + limits.inc[us];
    const i64 remain = limits.time[us] + bonus - used - i64(options["NyugyokuSeekMargin"]);  // これを超えると時間切れになる
    const i64 target = limits.time[us] / 40 + bonus - (started ? 0 : used);                  // 1手に使う目安
    return std::min(remain, target);
}

// 1手分のうち、percent%の量だけ考えさせるgoコマンド
std::string DeclarationEngine::part_command(Color us, i64 used, bool started, int percent) const {
    std::string s = "go";
    if (limits.depth != 0)
        s += " depth " + std::to_string(limits.depth);
    if (limits.nodes != 0)
        s += " nodes " + std::to_string(std::max<u64>(1, u64(limits.nodes) * u64(percent) / 100));
    if (limits.movetime != 0 || limits.use_time_management())
        s += " movetime " + std::to_string(std::max<i64>(1, seek_time(us, used, started) * percent / 100));
    return s;
}

// 考えずに返す手。先読みがはずれたときと、通常エンジンが使えないときに使う。
std::string any_legal_move(const Position& pos) {
    const MoveList<LEGAL_ALL> moves(pos);
    return moves.size() == 0 ? "resign" : to_usi_string(*moves.begin());
}

// 通常エンジンの手。応答しなくなっていたら、1度だけ起動し直す。
// それでもだめなら、時間切れや反則にならないように、合法手を1つ返す。
std::string DeclarationEngine::ask_normal_engine(Position& root, const std::function<std::string()>& go, std::string& source,
                                                 const UsiEngine::Lines& on_info) {
    for (int attempt = 0; attempt < 2; ++attempt)
    {
        std::string error;
        if (!normal.engine.alive() && !prepare_normal_engine(error))
        {
            info("Error! : " + error);
            break;
        }
        // すでに停止の指示が来ているときは、考えさせずにすぐ手を返させる
        const std::string move = normal.engine.think(command, threads.stop && !limits.infinite ? "go nodes 1" : go(), threads.stop, on_info);
        if (!move.empty())
            return move;
        info("Error! : the normal engine has stopped responding");
    }
    source = "fallback";
    return any_legal_move(root);
}

// 詰みより宣言を選びながら、手を決める。(seek.h)
SeekReport DeclarationEngine::seek_declaration(Position& root, const History& history, TimePoint start, std::string& source) {
    const Color us    = root.side_to_move();
    const auto  used  = [&] { return i64(now() - start); };
    // 通常エンジンのinfoは、そのまま出力する。宣言を狙うエンジンの評価値には減点が入っているので、出力しない。
    const auto  pass  = [](const std::string& line) { sync_cout << line << sync_endl; };
    // 40%・40%・20%の配分のもとになる時間は、宣言を狙うと決めた時点で1度だけ求める。
    i64         spent = used();  // その時点で、すでに使っていた時間
    bool        begun = false;   // この手番で狙い始めた
    const auto  part  = [&](int percent) { return part_command(us, spent, begun, percent); };

    // 手数の上限が近いときは狙わない。詰ませるための手数を残しておく。
    const int  max_moves = int(i64(options["MaxMovesToDraw"]));
    const bool in_time   = max_moves == 0 || max_moves - root.game_ply() >= 2 * rule27.shortage(root, us).min_moves() + SeekReserve;

    SeekActions actions;
    actions.usual = [&](Effort effort) {
        Evaluation e;
        e.move = ask_normal_engine(root, [&] { return effort == Effort::Full ? go_command(us, used()) : part(SeekRest); }, source,
                                   [&](const std::string& line) { pass(line); read_score(line, e); });
        return e;
    };
    actions.choose = [&] {
        Evaluation  e;
        std::string last;
        e.move = seek.engine.think(command, part(SeekPart), threads.stop, [&](const std::string& line) {
            read_score(line, e);
            if (line.find(" pv ") != std::string::npos)
                last = line;
        });
        if (e.move.empty())
            info("Error! : SeekEngine has stopped responding. It is not used until the next isready.");
        // 宣言勝ちを読み切ったときだけ、読み筋を出力する
        if (e.playable() && e.mate && e.score > 0)
            pass(last);
        return e;
    };
    actions.confirm = [&](const std::string& move) {
        Evaluation e;
        e.move = ask_normal_engine(root, [&] { return part(SeekPart) + " searchmoves " + move; }, source,
                                   [&](const std::string& line) { pass(line); read_score(line, e); });
        return e;
    };
    actions.repeats = [&](const std::string& move) {
        const Move m = USIEngine::to_move(root, move);
        if (!m.is_ok())
            return false;
        root.do_move(m);
        const bool again = history.count(root.sfen(-1)) != 0;
        root.undo_move(m);
        return again;
    };
    actions.may_continue = [&](bool started) {
        if (started && !begun)
        {
            begun = true;
            spent = used();
        }
        return !threads.stop && seek_time(us, used(), begun) >= SeekMinimum * 100 / SeekPart;
    };
    // 前の手番から狙っているときに、時間がなければ、通常エンジンだけで指す
    const bool enough = seek_time(us, spent, false) >= SeekMinimum * 100 / SeekRest;

    const SeekReport r = seeker.decide(actions, in_time && enough);
    if (r.sought)
        source = "seek";
    return r;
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
    if (record.decision.source == Source::Engine && !limits.infinite && seek.engine.alive()
        && (record.decision.entered || seeker.is_seeking()))
    {
        record.seek = seek_declaration(*root, history, start, record.source);
        record.move = record.seek->move;
    }
    else if (record.decision.source == Source::Engine)
        record.move = ask_normal_engine(*root, [&] { return go_command(us, i64(now() - start)); }, record.source,
                                        [](const std::string& line) { sync_cout << line << sync_endl; });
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
