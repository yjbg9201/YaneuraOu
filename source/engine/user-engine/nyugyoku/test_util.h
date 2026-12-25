#ifndef NYUGYOKU_TEST_UTIL_H_INCLUDED
#define NYUGYOKU_TEST_UTIL_H_INCLUDED

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <fstream>
#include <map>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "../../../misc.h"
#include "../../../types.h"

// 検証コマンドで共通に使う小さな道具

namespace YaneuraOu::Nyugyoku {

// "key=value"を空白区切りで並べた引数。"="を含まない語は、空白でつなげてrest()で返す。(SFENに使う)
class Args {
   public:
    explicit Args(std::istringstream& is) {
        std::string token;
        while (is >> token)
        {
            const auto eq = token.find('=');
            if (eq == std::string::npos)
                positional += (positional.empty() ? "" : " ") + token;
            else
                values[token.substr(0, eq)] = token.substr(eq + 1);
        }
    }
    const std::string& rest() const { return positional; }
    std::string        str(const std::string& key, const std::string& def = "") const {
        const auto it = values.find(key);
        return it == values.end() ? def : it->second;
    }
    long long num(const std::string& key, long long def) const {
        const auto it = values.find(key);
        return it == values.end() ? def : std::atoll(it->second.c_str());
    }

   private:
    std::map<std::string, std::string> values;
    std::string                        positional;
};

// f(index, thread)を、index = 0 … n-1 について複数スレッドで実行する。
template<typename F>
void parallel_for(usize n, int threads, F f) {
    std::atomic<usize>       next{0};
    std::vector<std::thread> pool;
    for (int t = 0; t < std::max(1, threads); ++t)
        pool.emplace_back([&, t] {
            for (usize i = next++; i < n; i = next++)
                f(i, t);
        });
    for (auto& th : pool)
        th.join();
}

// 検査の回数と失敗を数える。失敗は最初の数件だけ内容を出力する。
class Checker {
   public:
    explicit Checker(std::string name_) :
        name(std::move(name_)) {}

    bool expect(bool ok, const std::string& message) {
        ++checks;
        if (!ok && failures++ < 10)
            sync_cout << "  NG [" << name << "] " << message << sync_endl;
        return ok;
    }
    u64  checked() const { return checks; }
    u64  failed() const { return failures; }
    bool report() const {
        sync_cout << (failures == 0 ? "PASS " : "FAIL ") << name << " : 検査 " << checks << " 件, 不一致 "
                  << failures << " 件" << sync_endl;
        return failures == 0;
    }

   private:
    std::string      name;
    std::atomic<u64> checks{0};
    std::atomic<u64> failures{0};
};

// タブ区切りのファイルを読む。空行と、#で始まる行は飛ばす。
inline bool read_tsv(const std::string& path, std::vector<std::vector<std::string>>& rows) {
    std::ifstream is(path, std::ios::binary);
    if (!is)
    {
        sync_cout << "FAIL ファイルを開けない: " << path << sync_endl;
        return false;
    }
    std::string line;
    while (std::getline(is, line))
    {
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        if (line.empty() || line[0] == '#')
            continue;
        std::vector<std::string> row;
        std::size_t              begin = 0;
        for (;;)
        {
            const std::size_t tab = line.find('\t', begin);
            row.push_back(line.substr(begin, tab - begin));
            if (tab == std::string::npos)
                break;
            begin = tab + 1;
        }
        rows.push_back(row);
    }
    return true;
}

// 手順を固定した乱数。(環境が違っても同じ列になるよう、標準ライブラリの分布は使わない)
// SplitMix64は状態を一定量ずつ進めるので、連番のシードをそのまま状態にすると、隣のシードと
// 1つずれただけの同じ列になる。シードは必ずかき混ぜてから使う。
class Rng {
   public:
    explicit Rng(u64 seed) :
        state(mix(mix(seed + 0x9E3779B97F4A7C15ULL) ^ 0xD1B54A32D192ED03ULL)) {}
    u64 next() { return mix(state += 0x9E3779B97F4A7C15ULL); }
    // 0以上n未満
    int  below(int n) { return int(next() % u64(n)); }
    bool chance(int percent) { return below(100) < percent; }

   private:
    static u64 mix(u64 z) {
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
        return z ^ (z >> 31);
    }
    u64 state;
};

}  // namespace YaneuraOu::Nyugyoku

#endif  // NYUGYOKU_TEST_UTIL_H_INCLUDED
