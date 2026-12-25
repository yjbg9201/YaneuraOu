#!/usr/bin/env python3
"""候補局面と、その d=0,2 の結果から、結果の種類が偏らないようにテスト局面を選ぶ。

使い方: select_positions.py --raw raw.tsv --truth cand.jsonl [--truth …] --prefix S --out selected.tsv
  raw.tsv    selfplay.py の出力(対局番号を使い、同じ対局からは --per-game 局面までにする)
  cand.jsonl "user truth" の出力
"""
import argparse, collections, json, random

# 結果の種類(厳格d0, 厳格d2, 通常d2) → 選ぶ数。pは証明、dは反証。
QUOTA = {"ppp": 40, "dpp": 130, "ddp": 60, "near": 90, "far": 80}


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--raw", required=True); ap.add_argument("--truth", action="append", required=True)
    ap.add_argument("--prefix", required=True); ap.add_argument("--out", required=True)
    ap.add_argument("--per-game", type=int, default=2); ap.add_argument("--seed", type=int, default=1)
    args = ap.parse_args()

    game = {}
    for line in open(args.raw, encoding="utf-8"):
        f = line.rstrip("\n").split("\t")
        game[" ".join(f[0].split()[:3])] = f[1]
    rows = [json.loads(l) for path in args.truth for l in open(path, encoding="utf-8")]
    random.Random(args.seed).shuffle(rows)

    used, taken, chosen = collections.Counter(), collections.Counter(), []
    for r in rows:
        kind = r["strict"]["d0"][0] + r["strict"]["d2"][0] + r["normal"]["d2"][0]
        if kind == "ddd":
            kind = "near" if r["pieces"] >= 9 and r["points"] >= 26 else "far"
        g = game[" ".join(r["sfen"].split()[:3])]
        if taken[kind] < QUOTA[kind] and used[g] < args.per_game:
            taken[kind] += 1; used[g] += 1; chosen.append(r["sfen"])
    with open(args.out, "w", encoding="utf-8") as f:
        for i, sfen in enumerate(chosen, 1):
            print(f"{args.prefix}{i:03d}", sfen, sep="\t", file=f)
    print(dict(taken), "合計", len(chosen))


if __name__ == "__main__":
    main()
