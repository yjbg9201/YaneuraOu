#ifndef NYUGYOKU_SOLVER_ARGS_H_INCLUDED
#define NYUGYOKU_SOLVER_ARGS_H_INCLUDED

#include <string>

#include "dfpn.h"
#include "test_util.h"

// コマンドの引数と、ソルバの設定の変換

namespace YaneuraOu::Nyugyoku {

constexpr const char* MethodNames[] = {"dfpn", "dfpn+", "dfwpn", "dfwpn+"};
constexpr const char* FilterNames[] = {"none", "camp_to", "camp_to_plus"};
constexpr const char* SolverOptionsHelp =
  "[method=dfpn|dfpn+|dfwpn|dfwpn+] [filter=none|camp_to|camp_to_plus] [direct=0|1] [bound=0|1] [ordering=0|1] [mobility=0|1] [weights=枚数,点数,玉]";

// 指定のない項目は、oの値のままにする。不正な指定があれば、内容を出力してfalseを返す。
inline bool parse_solver_options(const Args& args, SolverOptions& o) {
    const auto choose = [&](const char* key, const char* const* names, int count, int current) {
        const std::string value = args.str(key, names[current]);
        for (int i = 0; i < count; ++i)
            if (value == names[i])
                return i;
        sync_cout << "FAIL " << key << " の指定が不正: " << value << sync_endl;
        return -1;
    };
    const int method = choose("method", MethodNames, 4, int(o.method)), filter = choose("filter", FilterNames, 3, int(o.filter));
    if (method < 0 || filter < 0)
        return false;
    o.method      = Method(method);
    o.filter      = Filter(filter);
    o.direct      = args.num("direct", o.direct) != 0;
    o.lower_bound = args.num("bound", o.lower_bound) != 0;
    o.ordering    = args.num("ordering", o.ordering) != 0;
    o.mobility    = args.num("mobility", o.mobility) != 0;

    const std::string weights = args.str("weights");
    if (!weights.empty())
    {
        std::istringstream is(weights);
        char               comma1 = 0, comma2 = 0;
        is >> o.weight_pieces >> comma1 >> o.weight_points >> comma2 >> o.weight_king;
        if (!is || comma1 != ',' || comma2 != ',' || std::min({o.weight_pieces, o.weight_points, o.weight_king}) < 0)
        {
            sync_cout << "FAIL weights は 1,1,1 のように、0以上の整数を3つ指定する" << sync_endl;
            return false;
        }
    }
    return true;
}

inline std::string describe(const SolverOptions& o) {
    return std::string(MethodNames[int(o.method)]) + " direct=" + std::to_string(o.direct) + " bound=" + std::to_string(o.lower_bound)
         + " ordering=" + std::to_string(o.ordering) + " mobility=" + std::to_string(o.mobility)
         + " filter=" + FilterNames[int(o.filter)];
}

}  // namespace YaneuraOu::Nyugyoku

#endif  // NYUGYOKU_SOLVER_ARGS_H_INCLUDED
