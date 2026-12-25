#!/usr/bin/env python3
"""2つの正解データを比べる。新しい側にある項目が、保存済みの側とすべて同じかを調べる。

使い方: compare_truth.py 保存済み.jsonl 新しい.jsonl
"""
import json, sys


def load(path):
    return {r["id"]: r for r in (json.loads(l) for l in open(path, encoding="utf-8"))}


def differences(old, new, where=""):
    for key, value in new.items():
        if isinstance(value, dict):
            yield from differences(old.get(key, {}), value, f"{where}{key}.")
        elif old.get(key) != value:
            yield f"{where}{key}: 保存済み {old.get(key)} / 新しい {value}"


def main():
    old, new = load(sys.argv[1]), load(sys.argv[2])
    errors = [f"{i}: 片方にしかない" for i in sorted(old.keys() ^ new.keys())]
    for i in sorted(old.keys() & new.keys()):
        errors += [f"{i} {d}" for d in differences(old[i], new[i])]
    for e in errors[:20]:
        print("  NG", e)
    print("FAIL" if errors else "PASS", f"保存済みの正解データとの照合 : 局面 {len(new)} , 違い {len(errors)} 件")
    return 1 if errors else 0


if __name__ == "__main__":
    sys.exit(main())
