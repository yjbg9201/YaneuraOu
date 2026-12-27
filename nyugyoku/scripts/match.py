#!/usr/bin/env python3
"""宣言ソルバを組み込んだエンジンと、無改造のやねうら王を対局させ、記録を集める。(仕様書11章)

必要なもの: pip install cshogi (審判に使う。合法手・詰み・宣言条件を、エンジンとは別の実装で判定する)

使い方の例:
  match.py --normal YaneuraOu-by-gcc --normal-options "EvalDir=eval;FV_SCALE=24" --starts starts.tsv --out resultA --policy A
  match.py (同じ引数) --starts resultA/fallen.tsv --out resultB --policy B
  match.py (同じ引数) --starts starts.tsv --out resultS --policy B --seek 改造版のやねうら王 (方針Bで、詰みより宣言を選ぶ)

--starts : 開始局面(タブ区切り)。1列目が番号、2列目がUSIのpositionコマンドの中身("startpos moves …" か "sfen … moves …")。
           手番側を、宣言ソルバを組み込んだエンジンが持つ。
出力(--out の中):
  games.jsonl   対局ごとの結果。審判が判定した終局の種類と、エンジンの記録(毎手番)を含む
  engine*.jsonl エンジンが書いた記録(NyugyokuLog)そのもの
  fallen.tsv    通常モードに落ちた局面。そのまま --starts に渡せば、同じ局面からB(またはA)で指し継げる
"""
import argparse, json, multiprocessing as mp, os, queue, subprocess, sys, threading, time

import cshogi

HERE = os.path.dirname(os.path.abspath(__file__))


class Usi:
    def __init__(self, path, options, folder):
        self.path = path
        self.p = subprocess.Popen([path], stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True, bufsize=1, cwd=folder)
        self.lines = queue.Queue()
        threading.Thread(target=self._read, daemon=True).start()
        self.send("usi"); self.wait("usiok", 60)
        for name, value in options:
            self.send(f"setoption name {name} value {value}")

    def _read(self):
        for line in self.p.stdout:
            self.lines.put(line.rstrip("\n"))
        self.lines.put(None)

    def send(self, s):
        self.p.stdin.write(s + "\n"); self.p.stdin.flush()

    def wait(self, word, seconds):
        limit = time.time() + seconds
        while True:
            line = self.lines.get(timeout=max(0.001, limit - time.time()))
            if line is None:
                raise RuntimeError(self.path + " が終了した")
            if line.startswith(word):
                return line

    def new_game(self):
        self.send("isready"); self.wait("readyok", 600); self.send("usinewgame")

    def sync(self):
        """それまでに送った命令の処理が終わるまで待つ。"""
        self.send("isready"); self.wait("readyok", 600)

    def go(self, position, go):
        self.send("position " + position)
        start = time.time()
        self.send(go)
        move = self.wait("bestmove", 600).split()[1]
        return move, time.time() - start

    def quit(self):
        try:
            self.send("quit"); self.p.wait(timeout=10)
        except Exception:
            self.p.kill()


def pairs(text):
    return [tuple(x.strip() for x in item.split("=", 1)) for item in text.split(";") if "=" in item]


def play(us, them, start, args):
    """1局を指し、結果を返す。審判はcshogi。"""
    board, words = cshogi.Board(), start.split()
    if words[0] == "sfen":
        board.set_sfen(" ".join(words[1:5]))
    moves = words[words.index("moves") + 1:] if "moves" in words else []
    head = start.split(" moves ")[0]
    seen, checks = {}, []  # 局面ごとの出現した手数と、その局面で手番側が王手されていたか

    def visit():
        key = board.sfen().rsplit(" ", 1)[0]
        checks.append(board.is_check())
        seen.setdefault(key, []).append(len(checks) - 1)
        return seen[key]

    visit()
    for m in moves:
        if not board.is_legal(board.move_from_usi(m)):
            raise RuntimeError("開始局面の手順に、合法手でない手がある: " + m)
        board.push_usi(m); visit()
    first, our_color, spent, slowest = len(moves), board.turn, [0.0, 0.0], [0.0, 0.0]
    line, refused = list(moves), 0

    def result(end, winner):
        return {"end": end, "winner": winner, "plies": len(line) - first, "position": head + (" moves " + " ".join(line) if line else ""),
                "refused_resigns": refused, "seconds": [round(s, 2) for s in spent], "slowest": [round(s, 3) for s in slowest]}

    while True:
        ours = board.turn == our_color
        legal = list(board.legal_moves)
        if not legal:
            return result("mate", "them" if ours else "us")
        here = seen[board.sfen().rsplit(" ", 1)[0]]
        if len(here) >= 4:
            # 1回目から4回目までの間、片方の手がすべて王手なら、その側の負け
            span = checks[here[0]:here[3] + 1]
            if all(span[0::2]) and span[0]:
                return result("perpetual_check", "us" if ours else "them")
            if all(span[1::2]):
                return result("perpetual_check", "them" if ours else "us")
            return result("repetition", "draw")
        if len(line) >= args.max_moves:
            return result("max_moves", "draw")
        position = head + (" moves " + " ".join(line) if line else "")
        move, seconds = (us if ours else them).go(position, args.go)
        spent[0 if ours else 1] += seconds
        slowest[0 if ours else 1] = max(slowest[0 if ours else 1], seconds)
        if move == "win":
            if not board.is_nyugyoku():
                return result("illegal", "them" if ours else "us")
            return result("declaration", "us" if ours else "them")
        if move == "resign":
            if ours:
                return result("resign", "them")
            # 計測中は、相手の投了を認めない(仕様書11章)。最初の合法手を代わりに指して続ける
            refused += 1
            move = cshogi.move_to_usi(legal[0])
        if not any(cshogi.move_to_usi(m) == move for m in legal):
            return result("illegal", "them" if ours else "us")
        board.push_usi(move); line.append(move); visit()


def worker(index, args, jobs, results):
    normal = os.path.abspath(args.normal)
    common = [("Threads", 1), ("USI_Hash", args.hash)] + pairs(args.normal_options)
    log = os.path.join(os.path.abspath(args.out), f"engine{index}.jsonl")
    open(log, "a").close()
    if args.policy == "none":  # 比較の基準。宣言ソルバを使わず、通常エンジンどうしで指す
        us = Usi(normal, common + [("ResignValue", 99999)], os.path.dirname(normal))
    else:
        us = Usi(os.path.abspath(args.engine),
                 [("Threads", 1), ("USI_Hash", args.hash), ("NormalEngine", normal), ("NormalEngineOptions", args.normal_options),
                  ("NyugyokuPolicy", args.policy), ("NyugyokuTime", args.solver_ms), ("NyugyokuHash", args.solver_hash),
                  ("NyugyokuMaxDepth", args.max_depth), ("NyugyokuLog", log)]
                 + ([("SeekEngine", os.path.abspath(args.seek)), ("SeekEngineOptions", args.seek_options)] if args.seek else [])
                 + pairs(args.engine_options), args.out)
    them = Usi(normal, common + [("ResignValue", 99999)], os.path.dirname(normal))
    reader = open(log, encoding="utf-8")
    reader.seek(0, os.SEEK_END)
    while True:
        job = jobs.get()
        if job is None:
            break
        ident, start = job
        try:
            us.new_game(); them.new_game()
            reader.read()  # 前の対局の終わりの記録を読み飛ばす
            r = play(us, them, start, args)
            us.new_game(); us.sync()  # 終局の記録を書かせ、書き終わるまで待つ
            rows = [json.loads(l) for l in reader.read().splitlines()]
            r.update(id=ident, start=start, policy=args.policy, moves=[x for x in rows if x["type"] == "move"],
                     game=next((x for x in rows if x["type"] == "game"), None))
        except Exception as e:
            r = {"id": ident, "start": start, "policy": args.policy, "end": "error", "winner": "none", "error": repr(e), "moves": [], "game": None}
            results.put(r)
            break
        results.put(r)
    us.quit(); them.quit()
    results.put(None)


def fell(row):
    """通常モードに落ちた手番か。(厳格モードで証明できず、通常モードで証明できた)"""
    return row["source"] in ("normal", "saved_normal") or (row["source"] == "engine" and (row["normal"] or {}).get("result") == "proven")


def main():
    ap = argparse.ArgumentParser(formatter_class=argparse.RawDescriptionHelpFormatter, description=__doc__)
    ap.add_argument("--engine", default=os.path.join(HERE, "..", "build", "nyugyoku-engine"))
    ap.add_argument("--normal", required=True, help="通常エンジン(無改造のやねうら王)の実行ファイル")
    ap.add_argument("--normal-options", default="", help="通常エンジンの設定。名前=値;名前=値")
    ap.add_argument("--engine-options", default="", help="宣言ソルバを組み込んだエンジンの、追加の設定")
    ap.add_argument("--seek", default="", help="方針Bで宣言を狙うエンジン(PreferDeclarationのあるやねうら王)の実行ファイル")
    ap.add_argument("--seek-options", default="", help="宣言を狙うエンジンだけに渡す設定。通常エンジンの設定に加えて渡す")
    ap.add_argument("--starts", required=True); ap.add_argument("--out", required=True)
    ap.add_argument("--policy", choices=("A", "B", "none"), default="A", help="noneなら、宣言ソルバを使わない(比較の基準)")
    ap.add_argument("--go", default="go btime 0 wtime 0 byoyomi 1000", help="毎手番に送るgoコマンド")
    ap.add_argument("--solver-ms", type=int, default=1000); ap.add_argument("--max-depth", type=int, default=8)
    ap.add_argument("--solver-hash", type=int, default=128); ap.add_argument("--hash", type=int, default=64)
    ap.add_argument("--max-moves", type=int, default=512); ap.add_argument("--workers", type=int, default=2)
    ap.add_argument("--seconds", type=float, default=0, help="この時間が過ぎたら、新しい対局を始めない。0なら全部")
    args = ap.parse_args()
    os.makedirs(args.out, exist_ok=True)

    path, done = os.path.join(args.out, "games.jsonl"), set()
    if os.path.exists(path):  # 途中から再開できる
        done = {json.loads(l)["id"] for l in open(path, encoding="utf-8")}
    starts = [l.rstrip("\n").split("\t")[:2] for l in open(args.starts, encoding="utf-8") if l.strip() and not l.startswith("#")]
    todo = [s for s in starts if s[0] not in done]
    print(f"開始局面 {len(starts)} , 済み {len(starts) - len(todo)}", flush=True)

    jobs, results = mp.Queue(), mp.Queue()
    procs = [mp.Process(target=worker, args=(i, args, jobs, results)) for i in range(args.workers)]
    for p in procs:
        p.start()
    limit, sent, count, alive = time.time() + args.seconds, 0, 0, args.workers
    for s in todo[:args.workers * 2]:
        jobs.put(s); sent += 1
    with open(path, "a", encoding="utf-8") as games, open(os.path.join(args.out, "fallen.tsv"), "a", encoding="utf-8") as fallen:
        while alive:
            r = results.get()
            if r is None:
                alive -= 1
                continue
            count += 1
            games.write(json.dumps(r, ensure_ascii=False) + "\n"); games.flush()
            for row in r["moves"]:
                if fell(row):
                    head, _, line = r["position"].partition(" moves ")
                    # 開始局面の手順を含めて、その手番までの手順を取り出す
                    first = len(r["start"].partition(" moves ")[2].split())
                    n = first + 2 * r["moves"].index(row)
                    fallen.write(f"{r['id']}\t{head}{' moves ' + ' '.join(line.split()[:n]) if n else ''}\n"); fallen.flush()
                    break
            print(f"  {r['id']} : {r['end']} {r['winner']} {r.get('plies', '')} {r.get('error', '')}", flush=True)
            if sent < len(todo) and (args.seconds == 0 or time.time() < limit):
                jobs.put(todo[sent]); sent += 1
            elif count >= sent:
                for _ in procs:
                    jobs.put(None)
    for p in procs:
        p.join()
    print(f"対局 {count} 局 , 残り {len(todo) - count} 局")
    return 0


if __name__ == "__main__":
    sys.exit(main())
