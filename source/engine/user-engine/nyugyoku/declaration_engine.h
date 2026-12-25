#ifndef NYUGYOKU_DECLARATION_ENGINE_H_INCLUDED
#define NYUGYOKU_DECLARATION_ENGINE_H_INCLUDED

#include <memory>

#include "../../../engine.h"

namespace YaneuraOu::Nyugyoku {

// 宣言ソルバと通常エンジンを組み合わせた、対局用のUSIエンジン(仕様書5章・11章・13章)。
// 毎手番、まず宣言ソルバで調べ、証明できなければ、別プロセスの通常エンジンに任せる。
std::unique_ptr<IEngine> make_declaration_engine();

}  // namespace YaneuraOu::Nyugyoku

#endif  // NYUGYOKU_DECLARATION_ENGINE_H_INCLUDED
