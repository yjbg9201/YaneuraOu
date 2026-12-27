#include "../../../config.h"

#if defined(USER_ENGINE)

#include "seek.h"

namespace YaneuraOu::Nyugyoku {

SeekReport DeclarationSeeker::decide(const SeekActions& actions, bool allowed) {
    SeekReport r;
    seeking = false;

    const bool started = !leading || !allowed;
    if (started)
    {
        // 勝勢でない間は、1手分をすべて使って通常エンジンに読ませる。(宣言を狙わないときと同じ強さになる)
        r.usual = actions.usual(Effort::Full);
        r.move  = r.usual->move;
        leading = allowed && r.usual->winning(least);
        // 時間が残っていなければ、次の手番から狙う
        if (!leading || !actions.may_continue(true))
            return r;
        leading = false;
    }

    r.wish = actions.choose();
    if (r.wish->playable() && !(r.wish->mate && r.wish->score <= 0))
    {
        // このエンジンは詰みを勝ちとして扱わないので、勝ちを読み切ったなら宣言勝ちである。
        bool good = r.wish->mate;
        // それ以外の評価値には、宣言までの不足の減点が入っている。安全かどうかは、通常エンジンで確かめる。
        if (!good && actions.may_continue(started))
        {
            r.check = actions.confirm(r.wish->move);
            good    = r.check->move == r.wish->move && r.check->winning(least) && !actions.repeats(r.wish->move);
        }
        if (good)
        {
            r.move   = r.wish->move;
            r.sought = seeking = leading = true;
            return r;
        }
    }

    if (!started)
    {
        r.usual = actions.usual(Effort::Rest);
        r.move  = r.usual->move;
        leading = r.usual->winning(least);
    }
    return r;
}

}  // namespace YaneuraOu::Nyugyoku

#endif  // defined(USER_ENGINE)
