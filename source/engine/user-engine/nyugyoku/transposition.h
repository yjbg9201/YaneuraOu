#ifndef NYUGYOKU_TRANSPOSITION_H_INCLUDED
#define NYUGYOKU_TRANSPOSITION_H_INCLUDED

#include <optional>
#include <vector>

#include "../../../extra/key128.h"
#include "../../../types.h"
#include "proposition.h"

namespace YaneuraOu::Nyugyoku {

// 別の局面を同じ局面と取り違えると、誤った証明になる。64bitでは足りないので128bitを要求する。
static_assert(HASH_KEY_BITS >= 128, "HASH_KEY_BITS must be 128 or more (see USER_ENGINE in config.h)");

// 証明数・反証数
using Number                = u32;
constexpr Number Infinite   = 1u << 30;
constexpr Number MaxUnsolved = Infinite - 1;  // 未解決のノードの値は、ここで頭打ちにする

struct Numbers {
    Number pn = 1, dn = 1;  // 未展開ノードの、基準の値(仕様書9章)
    bool   proven() const { return pn == 0; }
    bool   disproven() const { return dn == 0; }
    bool   solved() const { return proven() || disproven(); }
};
constexpr Numbers ProvenNumbers{0, Infinite}, DisprovenNumbers{Infinite, 0};

// 宣言ソルバ専用の置換表(仕様書8章)
//
// 1つの要素が1つの局面に対応し、2種類の情報を分けて持つ。
//
//  確定した結果 : モードごとの「証明できた最小のd」と「反証できた最大のd」。
//    8章の表にある流用(大きいd・小さいd・もう一方のモード)は、読み出すときに、この値だけから導く。
//  途中の証明数・反証数 : 書き込んだときと、モードもdも同じときだけ返す。
//    別のモードや別のdの確定結果として使われることはない。
//
// キーには、局面のほかに、結果を左右する条件(宣言側・棋譜の千日手条件・絞り込み設定)を
// 混ぜておくこと。混ぜるのは呼び出し側の責任である。
//
// 要素は上書きで失われることがある。失われても探索し直すだけで、結果は変わらない。
class TranspositionTable {
   public:
    explicit TranspositionTable(usize bytes);

    void clear();

    // 新しい探索を始める。古い探索の要素から先に上書きされるようになる。
    void new_search() { ++generation; }

    // 確定した結果か、途中の値を返す。どちらもなければ(未展開なら)nullopt。
    std::optional<Numbers> probe(const HASH_KEY& key, Mode mode, int d) const;

    // 残り手数d以内で証明できているなら、その最小のdと、そのとき指す手。
    // ANDノードと、手を記録していない証明では、手はMove16::none()になる。
    struct ProvenAt {
        int    d;
        Move16 move;
    };
    std::optional<ProvenAt> proven_at(const HASH_KEY& key, Mode mode, int d) const;

    // 結果か途中の値を書き込む。moveは、ORノードを証明した手。effortは、かけた手間(ノード数)。
    void store(const HASH_KEY& key, Mode mode, int d, Numbers n, Move16 move, u64 effort);

    // 同じ局面に、両立しない確定結果(dで証明、d以上で反証)が書き込まれた回数。
    // 0でなければ、探索か流用規則に誤りがある。
    u64 contradictions() const { return contradictionCount; }

    usize capacity() const { return entries.size(); }

   private:
    static constexpr int NoDepth = 255;  // 「なし」を表すd

    struct Entry {
        HASH_KEY key               = HASH_KEY(0);
        Number   pn[2]             = {}, dn[2] = {};        // 途中の値。[モード]
        u32      effort            = 0;                     // 0なら空き
        u16      generation        = 0;
        u8       workDepth[2]      = {NoDepth, NoDepth};    // pn, dnを書き込んだときのd
        u8       provenDepth[2]    = {NoDepth, NoDepth};    // 証明できた最小のd
        u8       disprovenLimit[2] = {};                    // 反証できた最大のd + 1。0なら、なし
        u16      move[2]           = {};                    // provenDepthの証明で指す手
    };
    static constexpr usize BucketSize = 4;

    const Entry* find(const HASH_KEY& key) const;
    usize        bucket_of(const HASH_KEY& key) const;
    static int   proven_depth(const Entry& e, Mode mode);
    static int   disproven_limit(const Entry& e, Mode mode);

    std::vector<Entry> entries;
    u16                generation         = 0;
    u64                contradictionCount = 0;
};

}  // namespace YaneuraOu::Nyugyoku

#endif  // NYUGYOKU_TRANSPOSITION_H_INCLUDED
