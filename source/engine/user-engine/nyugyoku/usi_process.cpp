#include "../../../config.h"

#if defined(USER_ENGINE)

#include "usi_process.h"

#include <chrono>
#include <filesystem>
#include <system_error>

#if defined(_WIN32)
    #if !defined(NOMINMAX)
        #define NOMINMAX
    #endif
    #include <windows.h>
#else
    #include <cerrno>
    #include <csignal>
    #include <cstring>
    #include <fcntl.h>
    #include <sys/wait.h>
    #include <unistd.h>
#endif

namespace YaneuraOu::Nyugyoku {

// ------------------------------------------------------------
//  OSごとの実装 : 起動 , 読み , 書き , 終了待ち , 強制終了
// ------------------------------------------------------------

#if defined(_WIN32)

struct ChildProcess::Handles {
    HANDLE process = nullptr, in = nullptr, out = nullptr;  // in : 子の標準入力へ書く側 , out : 子の標準出力を読む側

    ~Handles() {
        close_input();
        if (out)
            CloseHandle(out);
        if (process)
            CloseHandle(process);
    }
    void close_input() {
        if (in)
            CloseHandle(in);
        in = nullptr;
    }
    long read(char* buffer, unsigned long size) {
        DWORD n = 0;
        return ReadFile(out, buffer, size, &n, nullptr) ? long(n) : 0;
    }
    bool write(const char* data, std::size_t size) {
        while (size != 0)
        {
            DWORD n = 0;
            if (!in || !WriteFile(in, data, DWORD(size), &n, nullptr))
                return false;
            data += n;
            size -= n;
        }
        return true;
    }
    bool wait(int timeout_ms) { return WaitForSingleObject(process, DWORD(timeout_ms)) == WAIT_OBJECT_0; }
    void terminate() {
        TerminateProcess(process, 1);
        WaitForSingleObject(process, INFINITE);
    }

    static std::wstring wide(const std::string& s) {
        // 将棋のGUIから渡される文字列は、UTF-8のことも、システムの文字コードのこともある
        for (const UINT page : {UINT(CP_UTF8), UINT(CP_ACP)})
        {
            const DWORD flags = page == CP_UTF8 ? MB_ERR_INVALID_CHARS : 0;
            const int   n     = MultiByteToWideChar(page, flags, s.data(), int(s.size()), nullptr, 0);
            if (n > 0)
            {
                std::wstring w(std::size_t(n), L'\0');
                MultiByteToWideChar(page, flags, s.data(), int(s.size()), w.data(), n);
                return w;
            }
        }
        return {};
    }

    static Handles* spawn(const std::string& path, std::string& error) {
        std::error_code             ec;
        const std::filesystem::path file = std::filesystem::absolute(wide(path), ec);
        SECURITY_ATTRIBUTES         inherit{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
        HANDLE                      child_in = nullptr, child_out = nullptr;
        auto                        h = new Handles;
        if (!CreatePipe(&child_in, &h->in, &inherit, 0) || !CreatePipe(&h->out, &child_out, &inherit, 0))
        {
            error = "パイプを作れない";
            delete h;
            return nullptr;
        }
        // こちら側の端は、子に渡さない
        SetHandleInformation(h->in, HANDLE_FLAG_INHERIT, 0);
        SetHandleInformation(h->out, HANDLE_FLAG_INHERIT, 0);

        STARTUPINFOW startup{};
        startup.cb         = sizeof(startup);
        startup.dwFlags    = STARTF_USESTDHANDLES;
        startup.hStdInput  = child_in;
        startup.hStdOutput = child_out;
        startup.hStdError  = GetStdHandle(STD_ERROR_HANDLE);
        PROCESS_INFORMATION info{};
        std::wstring        command = L"\"" + file.wstring() + L"\"";
        const BOOL ok = CreateProcessW(nullptr, command.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr,
                                       file.parent_path().wstring().c_str(), &startup, &info);
        CloseHandle(child_in);
        CloseHandle(child_out);
        if (!ok)
        {
            error = "起動できない(エラー番号 " + std::to_string(GetLastError()) + "): " + path;
            delete h;
            return nullptr;
        }
        CloseHandle(info.hThread);
        h->process = info.hProcess;
        return h;
    }
};

#else

struct ChildProcess::Handles {
    pid_t pid = -1;
    int   in = -1, out = -1;  // in : 子の標準入力へ書く側 , out : 子の標準出力を読む側
    bool  reaped = false;

    ~Handles() {
        close_input();
        if (out >= 0)
            ::close(out);
    }
    void close_input() {
        if (in >= 0)
            ::close(in);
        in = -1;
    }
    long read(char* buffer, unsigned long size) {
        for (;;)
        {
            const ssize_t n = ::read(out, buffer, size);
            if (n >= 0 || errno != EINTR)
                return long(n);
        }
    }
    bool write(const char* data, std::size_t size) {
        while (size != 0)
        {
            const ssize_t n = in < 0 ? -1 : ::write(in, data, size);
            if (n < 0 && (in < 0 || errno != EINTR))
                return false;
            if (n > 0)
            {
                data += n;
                size -= std::size_t(n);
            }
        }
        return true;
    }
    bool wait(int timeout_ms) {
        for (int waited = 0; !reaped; waited += 5)
        {
            const pid_t p = ::waitpid(pid, nullptr, WNOHANG);
            reaped        = p == pid || (p < 0 && errno != EINTR);
            if (reaped || waited >= timeout_ms)
                break;
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        return reaped;
    }
    void terminate() {
        ::kill(pid, SIGKILL);
        while (::waitpid(pid, nullptr, 0) < 0 && errno == EINTR)
        {}
        reaped = true;
    }

    static Handles* spawn(const std::string& path, std::string& error) {
        // 子が先に終わったとき、書き込みでこちらまで終了しないようにする
        std::signal(SIGPIPE, SIG_IGN);

        std::error_code   ec;
        const std::string file = std::filesystem::absolute(path, ec).string();
        const std::string dir  = std::filesystem::path(file).parent_path().string();
        if (::access(file.c_str(), X_OK) != 0)
        {
            error = "実行できない(" + std::string(std::strerror(errno)) + "): " + file;
            return nullptr;
        }
        int to_child[2], from_child[2];
        // 後から起動する別の子に、この端が渡らないようにする
        const auto make_pipe = [](int(&p)[2]) {
            return ::pipe(p) == 0 && ::fcntl(p[0], F_SETFD, FD_CLOEXEC) == 0 && ::fcntl(p[1], F_SETFD, FD_CLOEXEC) == 0;
        };
        if (!make_pipe(to_child) || !make_pipe(from_child))
        {
            error = "パイプを作れない";
            return nullptr;
        }
        char* const argv[] = {const_cast<char*>(file.c_str()), nullptr};
        const pid_t pid    = ::fork();
        if (pid == 0)
        {
            // 子プロセス。ここでは、forkの後に呼んでよいことが保証された関数だけを使う。
            ::dup2(to_child[0], STDIN_FILENO);
            ::dup2(from_child[1], STDOUT_FILENO);
            ::signal(SIGPIPE, SIG_DFL);
            if (::chdir(dir.c_str()) == 0)
                ::execv(file.c_str(), argv);
            ::_exit(127);
        }
        ::close(to_child[0]);
        ::close(from_child[1]);
        if (pid < 0)
        {
            ::close(to_child[1]);
            ::close(from_child[0]);
            error = "子プロセスを作れない";
            return nullptr;
        }
        auto h = new Handles;
        h->pid = pid;
        h->in  = to_child[1];
        h->out = from_child[0];
        return h;
    }
};

#endif

void ChildProcess::HandlesDeleter::operator()(Handles* h) const { delete h; }

// ------------------------------------------------------------
//  行単位のやり取り
// ------------------------------------------------------------

bool ChildProcess::start(const std::string& path, std::string& error) {
    kill();
    handles.reset(Handles::spawn(path, error));
    if (!handles)
        return false;
    lines.clear();
    ended  = false;
    reader = std::thread([this] { read_loop(); });
    return true;
}

// 読み取り用のスレッド。届いた行をためておく。
void ChildProcess::read_loop() {
    std::string line;
    char        buffer[4096];
    for (;;)
    {
        const long n = handles->read(buffer, sizeof(buffer));
        if (n <= 0)
            break;
        std::lock_guard<std::mutex> lock(mutex);
        for (long i = 0; i < n; ++i)
            if (buffer[i] == '\n')
            {
                // Windowsの改行と、行末の空白を落とす
                while (!line.empty() && (line.back() == '\r' || line.back() == ' '))
                    line.pop_back();
                lines.push_back(line);
                line.clear();
            }
            else
                line += buffer[i];
        arrived.notify_all();
    }
    std::lock_guard<std::mutex> lock(mutex);
    ended = true;
    arrived.notify_all();
}

bool ChildProcess::send(const std::string& line) {
    const std::string data = line + "\n";
    return handles && handles->write(data.data(), data.size());
}

std::optional<std::string> ChildProcess::receive(int timeout_ms) {
    std::unique_lock<std::mutex> lock(mutex);
    arrived.wait_for(lock, std::chrono::milliseconds(timeout_ms), [this] { return !lines.empty() || ended; });
    if (lines.empty())
        return std::nullopt;
    std::string line = std::move(lines.front());
    lines.pop_front();
    return line;
}

bool ChildProcess::closed() {
    std::lock_guard<std::mutex> lock(mutex);
    return ended && lines.empty();
}

void ChildProcess::close(int timeout_ms) {
    if (!handles)
        return;
    handles->close_input();
    if (!handles->wait(timeout_ms))
        handles->terminate();
    // 子が終わると、読み取り用のスレッドも終わる
    if (reader.joinable())
        reader.join();
    handles.reset();
}

// ------------------------------------------------------------
//  USIエンジン
// ------------------------------------------------------------

bool UsiEngine::wait_for(const std::string& word, int timeout_ms, std::string& error) {
    const auto limit = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
    while (std::chrono::steady_clock::now() < limit)
    {
        if (const auto line = process->receive(100))
        {
            if (*line == word)
                return true;
            // "option name 名前 type …"
            const auto type = line->find(" type ");
            if (line->compare(0, 12, "option name ") == 0 && type != std::string::npos && type > 12)
                optionNames.insert(line->substr(12, type - 12));
        }
        else if (process->closed())
        {
            error = "エンジンが、" + word + "を返す前に終了した";
            return false;
        }
    }
    error = "エンジンが、" + word + "を返さない";
    return false;
}

bool UsiEngine::launch(const std::string& path, const std::vector<std::pair<std::string, std::string>>& options,
                       std::string& error) {
    quit();
    process = std::make_unique<ChildProcess>();
    if (!process->start(path, error))
    {
        process.reset();
        return false;
    }
    optionNames.clear();
    process->send("usi");
    const bool ok = wait_for("usiok", 30000, error);
    if (!ok)
    {
        process.reset();
        return false;
    }
    for (const auto& [name, value] : options)
        process->send("setoption name " + name + " value " + value);
    return ready(error);
}

bool UsiEngine::ready(std::string& error) {
    if (!alive())
    {
        error = "エンジンが動いていない";
        return false;
    }
    process->send("isready");
    // 評価関数や定跡の読み込みに時間がかかることがあるので、長めに待つ
    if (wait_for("readyok", 600000, error))
        return true;
    process.reset();
    return false;
}

void UsiEngine::new_game() {
    if (alive())
        process->send("usinewgame");
}

std::string UsiEngine::think(const std::string& position, const std::string& go, const std::atomic<bool>& stop,
                             const Lines& on_info) {
    if (!alive() || !process->send(position) || !process->send(go))
        return "";
    bool stopped = false;
    int  waited  = 0;  // stopを送ってからの時間(ミリ秒)
    while (!process->closed())
    {
        if (stop && !stopped)
        {
            process->send("stop");
            stopped = true;
        }
        const auto line = process->receive(10);
        if (!line)
        {
            // stopを送っても5秒の間bestmoveを返さないなら、応答しなくなったとみなす
            if (stopped && (waited += 10) > 5000)
                break;
            continue;
        }
        if (line->compare(0, 9, "bestmove ") == 0)
            return line->substr(9, line->find(' ', 9) - 9);
        if (line->compare(0, 5, "info ") == 0)
            on_info(*line);
    }
    process.reset();
    return "";
}

void UsiEngine::quit() {
    if (!process)
        return;
    process->send("quit");
    process->close(3000);
    process.reset();
}

}  // namespace YaneuraOu::Nyugyoku

#endif  // defined(USER_ENGINE)
