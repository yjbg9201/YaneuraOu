#!/usr/bin/env python3
"""正解データを、第三者の将棋ライブラリだけで計算し直して照合する。

やねうら王のコードも、独立実装(ref_shogi)も使わない。必要なもの: pip install cshogi python-shogi
使い方: crosscheck_thirdparty.py truth.jsonl [--workers 4] [--python-shogi 40]

cshogi       : 全局面について、合法手の数、perft(2)、王手、宣言条件(is_nyugyoku)、
               両モードの d=0, d=2 の結果と、d=2 で証明につながる初手の集合を比べる。
python-shogi : 全局面の合法手の数と、先頭から指定した数の局面の perft(2) を比べる。
"""
import argparse, json, multiprocessing as mp

import cshogi
import shogi


def solve_with_cshogi(sfen):
    b = cshogi.Board(sfen)
    declared = b.is_nyugyoku()
    moves = {"strict": [], "normal": []}
    root_moves, perft2 = list(b.legal_moves), 0
    for m in root_moves:
        b.push(m)
        replies = list(b.legal_moves)
        perft2 += len(replies)
        if b.is_nyugyoku():  # 相手側が宣言できる → 反証
            proven = {"strict": False, "normal": False}
        elif not replies:  # 相手側の合法手がない → 厳格は反証、通常は証明
            proven = {"strict": False, "normal": True}
        else:
            ok = True
            for r in replies:
                b.push(r)
                ok = b.is_nyugyoku()
                b.pop()
                if not ok:
                    break
            proven = {"strict": ok, "normal": ok}
        b.pop()
        for mode in moves:
            if proven[mode]:
                moves[mode].append(cshogi.move_to_usi(m))
    return {"legal_moves": len(root_moves), "perft2": perft2, "in_check": b.is_check(), "declared": declared,
            "moves": {k: sorted(v) for k, v in moves.items()}}


def check(job):
    row, deep = job
    errors, checks, got = [], 0, solve_with_cshogi(row["sfen"])

    def same(name, a, b):
        nonlocal checks
        checks += 1
        if a != b:
            errors.append(f"{row['id']} {name}: 正解データ {b} / 第三者 {a}")

    for key in ("legal_moves", "perft2", "in_check"):
        same("cshogi " + key, got[key], row[key])
    word = {True: "proven", False: "disproven"}
    for mode in ("strict", "normal"):
        same(f"cshogi {mode} d0", word[got["declared"]], row[mode]["d0"])
        same(f"cshogi {mode} d2", word[got["declared"] or bool(got["moves"][mode])], row[mode]["d2"])
        same(f"cshogi {mode} d2_moves", [] if got["declared"] else got["moves"][mode], row[mode]["d2_moves"])

    p = shogi.Board(row["sfen"])
    moves = list(p.legal_moves)
    same("python-shogi legal_moves", len(moves), row["legal_moves"])
    if deep:
        n = 0
        for m in moves:
            p.push(m); n += sum(1 for _ in p.legal_moves); p.pop()
        same("python-shogi perft2", n, row["perft2"])
    return checks, errors


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("truth"); ap.add_argument("--workers", type=int, default=4)
    ap.add_argument("--python-shogi", type=int, default=40)
    args = ap.parse_args()
    rows = [json.loads(l) for l in open(args.truth, encoding="utf-8")]
    step = max(1, len(rows) // max(1, args.python_shogi))
    with mp.Pool(args.workers) as pool:
        results = pool.map(check, [(r, i % step == 0) for i, r in enumerate(rows)], chunksize=4)
    errors = [e for _, es in results for e in es]
    for e in errors[:20]:
        print("  NG", e)
    print("PASS" if not errors else "FAIL", f"第三者ライブラリとの照合 : 局面 {len(rows)} , 検査 {sum(c for c, _ in results)} 件, 不一致 {len(errors)} 件")


if __name__ == "__main__":
    main()
