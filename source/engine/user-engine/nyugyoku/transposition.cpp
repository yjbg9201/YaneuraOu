#include "../../../config.h"

#if defined(USER_ENGINE)

#include "transposition.h"

#include <algorithm>

#include "../../../misc.h"

namespace YaneuraOu::Nyugyoku {

namespace {
constexpr int Strict = int(Mode::Strict), Normal = int(Mode::Normal);
}

TranspositionTable::TranspositionTable(usize bytes) :
    entries(std::max<usize>(1, bytes / (sizeof(Entry) * BucketSize)) * BucketSize) {
    clear();
}

void TranspositionTable::clear() {
    std::fill(entries.begin(), entries.end(), Entry{});
    contradictionCount = 0;
}

usize TranspositionTable::bucket_of(const HASH_KEY& key) const {
    return usize(mul_hi64(key.extract64<1>(), entries.size() / BucketSize)) * BucketSize;
}

const TranspositionTable::Entry* TranspositionTable::find(const HASH_KEY& key) const {
    const Entry* const bucket = &entries[bucket_of(key)];
    for (usize i = 0; i < BucketSize; ++i)
        if (bucket[i].effort != 0 && bucket[i].key == key)
            return &bucket[i];
    return nullptr;
}

// ------------------------------------------------------------
//  確定した結果の流用規則(仕様書8章の表)。流用はこの2つの関数だけで行う。
// ------------------------------------------------------------

// 証明できた最小のd。dでの証明は、d以上でも証明になる。
// 厳格モードの証明は、通常モードの証明にもなる。逆は成り立たない。
int TranspositionTable::proven_depth(const Entry& e, Mode mode) {
    return mode == Mode::Strict ? e.provenDepth[Strict] : std::min(e.provenDepth[Strict], e.provenDepth[Normal]);
}

// 反証できた最大のd + 1。dでの反証は、d以下でも反証になる。
// 通常モードの反証は、厳格モードの反証にもなる。逆は成り立たない。
int TranspositionTable::disproven_limit(const Entry& e, Mode mode) {
    return mode == Mode::Normal ? e.disprovenLimit[Normal] : std::max(e.disprovenLimit[Strict], e.disprovenLimit[Normal]);
}

// ------------------------------------------------------------

std::optional<Numbers> TranspositionTable::probe(const HASH_KEY& key, Mode mode, int d) const {
    const Entry* const e = find(key);
    if (e == nullptr)
        return std::nullopt;
    if (d >= proven_depth(*e, mode))
        return ProvenNumbers;
    if (d < disproven_limit(*e, mode))
        return DisprovenNumbers;
    if (d == e->workDepth[int(mode)])
        return Numbers{e->pn[int(mode)], e->dn[int(mode)]};
    return std::nullopt;
}

std::optional<TranspositionTable::ProvenAt> TranspositionTable::proven_at(const HASH_KEY& key, Mode mode, int d) const {
    const Entry* const e = find(key);
    if (e == nullptr || d < proven_depth(*e, mode))
        return std::nullopt;
    const int from = mode == Mode::Normal && e->provenDepth[Normal] <= e->provenDepth[Strict] ? Normal : Strict;
    return ProvenAt{e->provenDepth[from], Move16(e->move[from])};
}

void TranspositionTable::store(const HASH_KEY& key, Mode mode, int d, Numbers n, Move16 move, u64 effort) {
    Entry* e = const_cast<Entry*>(find(key));
    if (e == nullptr)
    {
        // 空き、古い探索のもの、かけた手間の少ないものの順に上書きする
        Entry* const bucket = &entries[bucket_of(key)];
        const auto   worth  = [&](const Entry& x) {
            return x.effort == 0 ? 0 : (u64(x.generation == generation) << 32) + x.effort;
        };
        e = std::min_element(bucket, bucket + BucketSize,
                             [&](const Entry& a, const Entry& b) { return worth(a) < worth(b); });
        *e     = Entry{};
        e->key = key;
    }
    e->generation = generation;
    e->effort     = u32(std::min<u64>(0xffffffffu, u64(e->effort) + std::max<u64>(1, effort)));

    const int m = int(mode);
    if (n.proven())
    {
        if (d < e->provenDepth[m])
        {
            e->provenDepth[m] = u8(d);
            e->move[m]        = move.to_u16();
        }
    }
    else if (n.disproven())
        e->disprovenLimit[m] = std::max(e->disprovenLimit[m], u8(d + 1));
    else
    {
        e->workDepth[m] = u8(d);
        e->pn[m]        = n.pn;
        e->dn[m]        = n.dn;
    }

    // 反証できた最大のd(disproven_limit - 1)は、証明できた最小のdより小さいはず
    for (const Mode x : {Mode::Strict, Mode::Normal})
        contradictionCount += disproven_limit(*e, x) > proven_depth(*e, x);
}

}  // namespace YaneuraOu::Nyugyoku

#endif  // defined(USER_ENGINE)
