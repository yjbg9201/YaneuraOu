#!/usr/bin/env python3
"""実戦の記録を集計する。(仕様書11章。標準ライブラリだけで動く)

使い方:
  summarize.py 記録…              詰み勝ちの頻度、通常モードに落ちた回数、厳格モードの結果の内訳など
  summarize.py --compare A B      同じ局面から指し継いだ、方針Aと方針Bの結果を突き合わせる

記録は、次のどちらでもよい。
  - エンジンの記録(NyugyokuLogで指定したファイル)。GUIでの対局や、大会での対局の記録に使う。
    負けと引き分けは、エンジンからは区別できないので「その他」になる
  - match.py の games.jsonl。審判が判定した勝敗を含む
"""
import argparse, collections, json, sys

ENDS = {"declaration": "宣言", "mate": "詰み", "perpetual_check": "連続王手の千日手", "illegal": "反則", "resign": "投了",
        "repetition": "千日手", "max_moves": "手数上限", "other": "その他(勝敗は不明)", "error": "エラー"}
WINNERS = {"us": "勝ち", "them": "負け", "draw": "引き分け", "unknown": "", "none": ""}
SOURCES = {"declare": "宣言", "strict": "厳格モードの証明", "normal": "通常モードの証明", "saved_strict": "保存した証明木(厳格)",
           "saved_normal": "保存した証明木(通常)", "engine": "通常エンジン", "seek": "宣言を狙うエンジン", "fallback": "異常時の代わりの手"}


def load(paths):
    games = []
    for path in paths:
        open_games = {}
        for line in open(path, encoding="utf-8"):
            r = json.loads(line)
            if "winner" in r:  # match.py の結果
                games.append(r)
            elif r["type"] == "move":
                open_games.setdefault(r["game"], []).append(r)
            else:
                games.append({"id": r["game"], "policy": r["policy"], "end": r["end"], "moves": open_games.pop(r["game"], []), "game": r,
                              "winner": "us" if r["end"] in ("declaration", "mate") else "unknown"})
        if open_games:
            print(f"  (対局の終わりの記録がない対局を {len(open_games)} 局、集計から除いた: {path})")
    return games


def label(g):
    return (ENDS.get(g["end"], g["end"]) + WINNERS[g["winner"]]) if g["winner"] in ("us", "them") else ENDS.get(g["end"], g["end"])


def percent(a, b):
    return f"{a} / {b} ({100 * a / b:.1f}%)" if b else f"{a} / {b}"


def broken_promise(g):
    """証明した手を採用した後、証明どおりの手数と種類で勝てたかを調べる。守られていなければ理由を返す。"""
    rows = g["moves"]
    for i, m in enumerate(rows):
        if m.get("conflict"):
            return "証明と反証の矛盾"
        if m["source"] in ("strict", "saved_strict", "normal", "saved_normal"):
            if g["winner"] == "unknown" or g["end"] == "error":
                return None  # 途中で終わった対局は、確かめられない
            strict = "strict" in m["source"]
            # 通常モードの証明を採用した後で厳格モードに戻ると、残り手数が増えることがある。そのときは、戻った手番から数える
            if not strict and any("strict" in r["source"] for r in rows[i + 1:]):
                continue
            left = len(rows) - 1 - i  # この手の後に、こちらが指した手の数(宣言を含む)
            if g["winner"] != "us" or left > m["proof_d"] // 2:
                return f"残り{m['proof_d']}手の証明を採用したのに、{label(g)}(その後 {left} 手)"
            if strict and g["end"] != "declaration":
                return "厳格モードの証明を採用したのに、宣言で終わっていない: " + label(g)
    return None


def summarize(games):
    n = len(games)
    print(f"対局 {n} 局" + "".join(f" , 方針{p} {c} 局" for p, c in sorted(collections.Counter(g["policy"] for g in games).items())))
    if not n:
        return 0
    print("\n[終局の種類]")
    for name, c in collections.Counter(label(g) for g in games).most_common():
        print(f"  {name:<14} {percent(c, n)}")

    wins = [g for g in games if g["winner"] == "us"]
    mates, declared = [g for g in wins if g["end"] == "mate"], [g for g in wins if g["end"] == "declaration"]
    print("\n[詰み勝ちの頻度]")
    print("  勝ちのうち詰み勝ち     ", percent(len(mates), len(wins)))
    print("  全対局のうち詰み勝ち   ", percent(len(mates), n))
    for title, group in (("詰み勝ち", mates), ("宣言勝ち", declared)):
        # 勝ちを決めたのが、ソルバの証明か、通常エンジンの指し手か。(最後の手の前に採用していた証明で分ける)
        def decided(g):
            before = [m["source"] for m in g["moves"] if m["source"] != "declare"]
            last = before[-1] if before else ""
            return {"strict": "厳格モードの証明", "saved_strict": "厳格モードの証明", "normal": "通常モードの証明",
                    "saved_normal": "通常モードの証明", "seek": "宣言を狙うエンジンの指し手"}.get(last, "通常エンジンの指し手")
        for name, c in collections.Counter(map(decided, group)).most_common():
            print(f"  {title}の決め手: {name:<12} {percent(c, len(group))}")

    stats = [g["game"] for g in games if g.get("game")]
    fell, back = [s for s in stats if s["fell_to_normal"]], sum(s["returned_to_strict"] for s in stats)
    print("\n[通常モード]")
    print("  通常モードに落ちた対局 ", percent(len(fell), len(stats)))
    print("  落ちた回数の合計        ", sum(s["fell_to_normal"] for s in stats), ", その後に厳格モードへ戻れた回数 ", back)

    moves = [m for g in games for m in g["moves"]]
    entered = [m for m in moves if m["entry"] and m["source"] != "declare"]
    print("\n[手の出所]  全", len(moves), "手番")
    for name, c in collections.Counter(m["source"] for m in moves).most_common():
        print(f"  {SOURCES.get(name, name):<14} {percent(c, len(moves))}")
    tried = [m for m in moves if (m.get("seek") or {}).get("wish")]
    if tried:
        taken = sum(m["source"] == "seek" for m in tried)
        checked = [m["seek"]["check"] for m in tried if m["seek"]["check"]]
        print("\n[詰みより宣言を選ぶ]  宣言を狙うエンジンに選ばせた手番", len(tried))
        print("  その手を指した手番      ", percent(taken, len(tried)))
        print("  読み直しで、相手に勝ちがあると分かった手 ", percent(sum(c["mate"] and c["score"] <= 0 for c in checked), len(checked)))
        began = [g for g in games if any(m["source"] == "seek" for m in g["moves"])]
        print("  狙い始めた対局 ", len(began), "の終局: " + " , ".join(f"{k} {c}" for k, c in collections.Counter(label(g) for g in began).most_common()))
    print("\n[モードごとの結果]  入口判定を満たし、今すぐは宣言できない手番", len(entered))
    for mode, name in (("strict", "厳格"), ("normal", "通常")):
        searched = [m[mode] for m in entered if m[mode]]
        c = collections.Counter(r["result"] for r in searched)
        print(f"  {name}: 証明 {percent(c['proven'], len(searched))} , 反証 {percent(c['disproven'], len(searched))} , 不明 {percent(c['unknown'], len(searched))}")
        if mode == "strict" and searched:
            far = sum(r["result"] == "disproven" and r["nodes"] == 0 for r in searched)
            print(f"    反証のうち、下限だけで分かったもの(宣言まで遠い局面) {percent(far, c['disproven'])}")
        unknown = collections.Counter(r["d"] for r in searched if r["result"] == "unknown")
        if unknown:
            print("    調べ切れなかった残り手数: " + " , ".join(f"d={d} が {k} 回" for d, k in sorted(unknown.items())))
    if entered:
        used = sorted((m["strict"] or {}).get("ms", 0) + (m["normal"] or {}).get("ms", 0) for m in entered)
        print(f"  ソルバの時間(ms): 平均 {sum(used) / len(used):.0f} , 中央値 {used[len(used) // 2]} , 90% {used[int((len(used) - 1) * .9)]} , 最大 {used[-1]}")

    adopted = [g for g in games if any(m["source"] in ("strict", "saved_strict", "normal", "saved_normal") for m in g["moves"])]
    broken = [(g["id"], why) for g in games for why in [broken_promise(g)] if why]
    print("\n[証明どおりに勝てたか]  証明した手を採用した対局", len(adopted), ", 証明と食い違った対局", len(broken))
    for ident, why in broken[:10]:
        print("  NG", ident, why)
    errors = [g for g in games if g["end"] in ("error", "illegal") or any(m["source"] == "fallback" for m in g["moves"])]
    if errors:
        print("  注意: エラー・反則・異常時の代わりの手があった対局", len(errors), [g["id"] for g in errors[:10]])
    return len(broken) + len(errors)


def compare(path_a, path_b):
    a, b = ({g["id"]: g for g in load([p])} for p in (path_a, path_b))
    both = sorted(a.keys() & b.keys())
    print(f"両方にある局面 {len(both)} (Aだけ {len(a) - len(both)} , Bだけ {len(b) - len(both)})")
    table = collections.Counter((label(a[i]), label(b[i])) for i in both)
    print("\n  方針A             方針B             局面数")
    for (x, y), c in table.most_common():
        print(f"  {x:<14}  {y:<14}  {c}")
    for name, side in (("A", a), ("B", b)):
        won = [side[i] for i in both if side[i]["winner"] == "us"]
        print(f"\n  方針{name}: 勝ち {percent(len(won), len(both))} , 宣言勝ち {percent(sum(g['end'] == 'declaration' for g in won), len(both))}"
              f" , 詰み勝ち {percent(sum(g['end'] == 'mate' for g in won), len(both))}")
    return 0


def main():
    ap = argparse.ArgumentParser(formatter_class=argparse.RawDescriptionHelpFormatter, description=__doc__)
    ap.add_argument("files", nargs="*"); ap.add_argument("--compare", nargs=2, metavar=("A", "B"))
    args = ap.parse_args()
    if args.compare:
        return compare(*args.compare)
    if not args.files:
        ap.error("記録のファイルを指定する")
    return 1 if summarize(load(args.files)) else 0


if __name__ == "__main__":
    sys.exit(main())
