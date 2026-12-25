#ifndef NYUGYOKU_PROPOSITION_H_INCLUDED
#define NYUGYOKU_PROPOSITION_H_INCLUDED

#include <map>
#include <string>
#include <unordered_map>

// 証明する命題と、その結果を表す型。
// やねうら王のヘッダーを読み込まないので、検証専用の独立実装(ref_*)からも使える。

namespace YaneuraOu::Nyugyoku {

// 証明する命題(仕様書4章)
enum class Mode { Strict /* 厳格 */, Normal /* 通常 */ };

// 結果は3値(仕様書4章)
//  Proven    : 命題が成り立つ
//  Disproven : その手数制限内では成り立たない。「負け」でも「勝てない」でもない
//  Unknown   : 時間・ノード数の上限で打ち切った
// ⚠ DisprovenとUnknownを混同しないこと。Disprovenを負けのスコアとして通常探索に渡さないこと。
enum class Verdict { Proven, Disproven, Unknown };

// 宣言側の候補手の絞り込み(仕様書6章)。相手側の手は絞らない。
//  None       : 全合法手
//  CampTo     : 移動先が敵陣内の手。移動元は問わず、打つ手も含む
//  CampToPlus : CampToに、全ての駒取り・玉の移動・王手への応手を加えたもの
// 絞り込みで得た証明は、絞り込みなしでも正しい。反証は、その絞り込みの中だけで有効である。
enum class Filter { None, CampTo, CampToPlus };

// 実戦の棋譜に現れた局面と、その回数(仕様書7章)。キーは手数を除いたSFEN。
using History = std::map<std::string, int>;

// 証明木を、ORノードで指す手の表として表したもの。
// ANDノードは相手の全合法手を展開すれば復元できるので、持たない。今すぐ宣言できる局面も載せない。
// 局面だけで引けるので、対局では、相手の手の後の局面で引けば続きを指せる。
struct ProofStep {
    std::string move;  // USI形式
    int         d;     // この手を指す前の残り手数。この手数以内に、宣言か(通常モードなら)詰みに至る
};
using Proof = std::unordered_map<std::string /* 手数を除いたSFEN */, ProofStep>;

}  // namespace YaneuraOu::Nyugyoku

#endif  // NYUGYOKU_PROPOSITION_H_INCLUDED
