#ifndef NYUGYOKU_SOLVER_TEST_UTIL_H_INCLUDED
#define NYUGYOKU_SOLVER_TEST_UTIL_H_INCLUDED

#include <algorithm>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

#include "declaration_rule.h"
#include "dfpn.h"
#include "ref_shogi.h"
#include "test_util.h"

// 段階3と段階4の検査で共通に使う道具

namespace YaneuraOu::Nyugyoku {

inline const Declaration27 rule27;
constexpr Mode             Modes[]  = {Mode::Strict, Mode::Normal};
constexpr int              Depths[] = {0, 2, 4, 6};

inline const char* name(Mode m) { return m == Mode::Strict ? "厳格" : "通常"; }
inline const char* name(Verdict v) { return v == Verdict::Proven ? "証明" : v == Verdict::Disproven ? "反証" : "不明"; }

inline std::string label(const std::string& id, Mode m, int d) { return id + " " + name(m) + " d=" + std::to_string(d); }

// ------------------------------------------------------------
//  正解データの読み込み
// ------------------------------------------------------------

struct Truth {
    std::string              id, sfen;
    Verdict                  verdict[2][4];  // [モード][d = 0, 2, 4, 6]
    std::vector<std::string> d2_moves[2];
};

// sの中の "key":" に続く文字列。なければ空。
inline std::string text_value(const std::string& s, const std::string& key) {
    const auto at = s.find("\"" + key + "\":\"");
    if (at == std::string::npos)
        return "";
    const auto begin = at + key.size() + 4;
    return s.substr(begin, s.find('"', begin) - begin);
}

// "user truth" の出力を読む。(項目の並びが決まっている前提の、簡単な読み取り)
inline bool read_truth(const std::string& path, std::vector<Truth>& rows) {
    std::ifstream is(path, std::ios::binary);
    std::string   line;
    while (std::getline(is, line))
    {
        Truth t;
        t.id   = text_value(line, "id");
        t.sfen = text_value(line, "sfen");
        for (int k = 0; k < 2; ++k)
        {
            const auto        begin = line.find(k == 0 ? "\"strict\":{" : "\"normal\":{");
            const std::string part  = begin == std::string::npos ? "" : line.substr(begin, line.find('}', begin) - begin);
            for (int i = 0; i < 4; ++i)
            {
                const std::string v = text_value(part, "d" + std::to_string(Depths[i]));
                t.verdict[k][i]     = v == "proven" ? Verdict::Proven : v == "disproven" ? Verdict::Disproven : Verdict::Unknown;
            }
            const auto list = part.find("\"d2_moves\":[");
            for (auto at = part.find('"', list + 12); at != std::string::npos && at < part.find(']', list);)
            {
                const auto close = part.find('"', at + 1);
                t.d2_moves[k].push_back(part.substr(at + 1, close - at - 1));
                at = part.find('"', close + 1);
            }
        }
        if (t.id.empty() || t.sfen.empty())
        {
            sync_cout << "FAIL 正解データを読めない行がある" << sync_endl;
            return false;
        }
        rows.push_back(t);
    }
    if (rows.empty())
        sync_cout << "FAIL 正解データを読めない: " << path << sync_endl;
    return !rows.empty();
}

// 正解データを読み、引数で選んだ局面だけを返す。
//  ids    : 番号の先頭の文字。ids=HF なら、HかFで始まる局面だけを使う。省略すると全部
//  step   : 何局面おきに使うか
//  offset : 何局面目から使うか
inline bool choose_truth(const Args& args, usize default_step, std::vector<Truth>& chosen) {
    std::vector<Truth> rows;
    if (!read_truth(args.str("in"), rows))
        return false;
    const std::string ids = args.str("ids");
    if (!ids.empty())
        rows.erase(std::remove_if(rows.begin(), rows.end(), [&](const Truth& r) { return ids.find(r.id[0]) == std::string::npos; }),
                   rows.end());
    for (usize i = usize(args.num("offset", 0)); i < rows.size(); i += usize(args.num("step", long(default_step))))
        chosen.push_back(rows[i]);
    if (chosen.empty())
        sync_cout << "FAIL 対象の局面がない" << sync_endl;
    return !chosen.empty();
}

// 検査に使う1スレッド分の道具
struct Bench {
    explicit Bench(usize table_bytes, const SolverOptions& options = {}, const DeclarationRule& rule = rule27) :
        solver(rule, table_bytes, options) {}
    DfpnSolver                solver;
    std::unique_ptr<Position> pos = std::make_unique<Position>();
};

inline RefShogi::Board board_of(const std::string& sfen) {
    RefShogi::Board b;
    std::string     err;
    RefShogi::parse_sfen(sfen, b, err);
    return b;
}

// 設定の組み合わせの番号から、設定を作る。重みは、結果に影響しないことを確かめるために乱数で決める。
constexpr int OptionPatterns = 64;
inline SolverOptions options_of(int index, Rng& rng) {
    SolverOptions o;
    o.method        = Method(index & 3);
    o.direct        = (index >> 2 & 1) != 0;
    o.lower_bound   = (index >> 3 & 1) != 0;
    o.ordering      = (index >> 4 & 1) != 0;
    o.mobility      = (index >> 5 & 1) != 0;
    o.weight_pieces = rng.below(6);
    o.weight_points = rng.below(6);
    o.weight_king   = rng.below(6);
    return o;
}

inline std::string percentiles(std::vector<u64> v) {
    if (v.empty())
        return "-";
    std::sort(v.begin(), v.end());
    const auto at = [&](usize percent) { return std::to_string(v[(v.size() - 1) * percent / 100]); };
    return "中央値 " + at(50) + " , 90% " + at(90) + " , 最大 " + at(100);
}

}  // namespace YaneuraOu::Nyugyoku

#endif  // NYUGYOKU_SOLVER_TEST_UTIL_H_INCLUDED
