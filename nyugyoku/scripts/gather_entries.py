#!/usr/bin/env python3
"""エンジンどうしの自己対局を平手の初期局面から行い、自然に入玉した局面を集める。match.py の開始局面に使う。

どちらかの玉が初めて敵陣に入った、その側の手番の局面を、初期局面からの手順つきで書き出す。選り好みはしない。
対局が偏らないように、序盤だけは、評価値の差が小さい候補手から乱数で選ぶ。必要なもの: pip install cshogi

使い方: gather_entries.py --engine YaneuraOu --options "EvalDir=eval;FV_SCALE=24" --out starts.tsv [--seconds 60] [--workers 4]
"""
import argparse, collections, multiprocessing as mp, os, random, subprocess, time

import cshogi


class Engine:
    def __init__(self, path, options):
        self.p = subprocess.Popen([path], stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True, bufsize=1,
                                  cwd=os.path.dirname(path))
        self.send("usi"); self.wait("usiok")
        settings = [("Threads", 1), ("USI_Hash", 32), ("USI_OwnBook", "false"), ("BookFile", "no_book"), ("NetworkDelay", 0), ("NetworkDelay2", 0), ("PvInterval", 0)]
        for name, value in settings + [tuple(x.strip() for x in item.split("=", 1)) for item in options.split(";") if "=" in item]:
            self.send(f"setoption name {name} value {value}")
        self.send("isready"); self.wait("readyok")
        self.multipv = 1

    def send(self, s):
        self.p.stdin.write(s + "\n"); self.p.stdin.flush()

    def wait(self, word):
        lines = []
        while True:
            line = self.p.stdout.readline()
            if not line:
                raise RuntimeError("エンジンが終了した")
            if line.startswith(word):
                return line.strip(), lines
            lines.append(line)

    def go(self, moves, nodes, multipv=1):
        if multipv != self.multipv:
            self.send(f"setoption name MultiPV value {multipv}"); self.multipv = multipv
        self.send("position startpos" + (" moves " + " ".join(moves) if moves else "")); self.send(f"go nodes {nodes}")
        best, lines = self.wait("bestmove")
        return best.split()[1], lines

    def opening_move(self, moves, rng):
        """最善手との評価値の差が150点以内の候補から、乱数で選ぶ。"""
        best, lines = self.go(moves, 1500, 6)
        found = {}
        for line in lines:
            words = line.split()
            if "multipv" in words and "cp" in words and " pv " in line:
                found[words[words.index("multipv") + 1]] = (int(words[words.index("cp") + 1]), line.split(" pv ")[1].split()[0])
        top = max((score for score, _ in found.values()), default=0)
        choices = [move for score, move in found.values() if score >= top - 150]
        return rng.choice(choices) if choices else best


def king_in_camp(board):
    black = board.turn == cshogi.BLACK
    for sq in range(81):
        piece = board.piece(sq)
        if piece & 15 == cshogi.KING and (piece < 16) == black:
            return sq % 9 <= 2 if black else sq % 9 >= 6


def worker(index, args, queue):
    rng, engine, start = random.Random(args.seed * 1000 + index), Engine(os.path.abspath(args.engine), args.options), time.time()
    while time.time() - start < args.seconds:
        board, moves, result = cshogi.Board(), [], "手数上限"
        opening, nodes, seen = rng.randrange(12, 30), rng.choice((3000, 6000, 12000)), collections.Counter()
        for ply in range(400):
            seen[board.sfen().rsplit(" ", 1)[0]] += 1
            if max(seen.values()) >= 4:
                result = "千日手"; break
            if not list(board.legal_moves):
                result = "詰み"; break
            if king_in_camp(board):
                result = "入玉"; break
            move = engine.opening_move(moves, rng) if ply < opening else engine.go(moves, nodes)[0]
            if move in ("resign", "win"):
                result = {"resign": "投了", "win": "宣言"}[move]; break
            board.push_usi(move); moves.append(move)
        queue.put((result, moves))
    engine.send("quit")
    queue.put(None)


def main():
    ap = argparse.ArgumentParser(formatter_class=argparse.RawDescriptionHelpFormatter, description=__doc__)
    ap.add_argument("--engine", required=True); ap.add_argument("--options", default=""); ap.add_argument("--out", required=True)
    ap.add_argument("--seconds", type=float, default=60); ap.add_argument("--workers", type=int, default=4)
    ap.add_argument("--seed", type=int, default=1); ap.add_argument("--prefix", default="N")
    args = ap.parse_args()
    queue = mp.Queue()
    for i in range(args.workers):
        mp.Process(target=worker, args=(i, args, queue)).start()
    running, counts, found = args.workers, collections.Counter(), set()
    with open(args.out, "w", encoding="utf-8") as f:
        while running:
            item = queue.get()
            if item is None:
                running -= 1
                continue
            result, moves = item
            counts[result] += 1
            if result == "入玉" and tuple(moves) not in found:
                found.add(tuple(moves))
                f.write(f"{args.prefix}{len(found):03d}\tstartpos moves {' '.join(moves)}\n"); f.flush()
    print("自己対局", sum(counts.values()), "局", dict(counts))


if __name__ == "__main__":
    main()
