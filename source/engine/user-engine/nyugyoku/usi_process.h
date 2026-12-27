#ifndef NYUGYOKU_USI_PROCESS_H_INCLUDED
#define NYUGYOKU_USI_PROCESS_H_INCLUDED

#include <atomic>
#include <condition_variable>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <thread>
#include <vector>

// 別プロセスのUSIエンジンとのやり取り(仕様書13章の「通常エンジン」)

namespace YaneuraOu::Nyugyoku {

// 子プロセスと、行単位でやり取りする。
class ChildProcess {
   public:
    ChildProcess() = default;
    ~ChildProcess() { kill(); }
    ChildProcess(const ChildProcess&)            = delete;
    ChildProcess& operator=(const ChildProcess&) = delete;

    // 起動する。カレントディレクトリは、実行ファイルのある場所にする。(将棋のGUIと同じ)
    bool start(const std::string& path, std::string& error);
    bool send(const std::string& line);
    // 1行受け取る。timeout_msミリ秒の間に来なければnullopt。
    std::optional<std::string> receive(int timeout_ms);
    // 子プロセスが出力を閉じていて、受け取っていない行も残っていない。
    bool closed();
    // 終わるのをtimeout_msミリ秒まで待ち、終わらなければ強制終了する。
    void close(int timeout_ms);
    void kill() { close(0); }

   private:
    struct Handles;  // OSごとの実装
    struct HandlesDeleter {
        void operator()(Handles*) const;
    };
    void read_loop();

    std::unique_ptr<Handles, HandlesDeleter> handles;
    std::thread                              reader;
    std::mutex                               mutex;
    std::condition_variable                  arrived;
    std::deque<std::string>                  lines;
    bool                                     ended = true;
};

// USIエンジン
class UsiEngine {
   public:
    using Lines = std::function<void(const std::string&)>;

    // 起動し、usiokとreadyokを待つ。optionsは(名前, 値)の並び。失敗したらerrorに理由を入れてfalse。
    bool launch(const std::string& path, const std::vector<std::pair<std::string, std::string>>& options, std::string& error);
    // 対局の前に、isreadyを送ってreadyokを待つ
    bool ready(std::string& error);
    void new_game();

    // 考えさせて、bestmoveの手を返す。エンジンが応答しなくなったら空文字列。
    //  position, go : そのまま送るコマンド
    //  stop         : trueになったらstopを送る
    //  on_info      : infoの行を受け取る
    std::string think(const std::string& position, const std::string& go, const std::atomic<bool>& stop, const Lines& on_info);

    bool alive() { return process && !process->closed(); }
    // 起動したときに、この名前の設定があると答えた
    bool has_option(const std::string& name) const { return optionNames.count(name) != 0; }
    void quit();

   private:
    bool wait_for(const std::string& word, int timeout_ms, std::string& error);

    std::unique_ptr<ChildProcess> process;
    std::set<std::string>         optionNames;
};

}  // namespace YaneuraOu::Nyugyoku

#endif  // NYUGYOKU_USI_PROCESS_H_INCLUDED
