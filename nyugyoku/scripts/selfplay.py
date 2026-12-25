#!/usr/bin/env python3
"""無改造のやねうら王どうしの高速な自己対局から、手番側の玉が敵陣にいる局面を集める。

テスト局面の素材を作るための道具で、棋力は求めない。必要なもの: pip install cshogi
駒得評価だけでは宣言の間際まで進む将棋が少ないので、玉が敵陣に入った側は --push の確率(%)で、
エンジンの手の代わりに「敵陣の枚数と点数を最も増やす手」を指す。相手側は常にエンジンが指す。
--seeds に以前の出力を渡すと、初期局面ではなく、その中の宣言に近い局面から指し継ぐ。
どちらの場合も、集まるのは平手の初期局面から合法手だけで到達できる局面である。
使い方: selfplay.py --engine <YANEURAOU_ENGINE_MATERIALの実行ファイル> --out raw.tsv [--seconds 50] [--workers 4]
出力(タブ区切り): sfen, 対局番号, 手数, 敵陣の枚数, 点数, 終局の種類
"""
import argparse, multiprocessing as mp, random, subprocess, time

import cshogi

REPETITION = {cshogi.REPETITION_DRAW: "千日手", cshogi.REPETITION_WIN: "連続王手の千日手", cshogi.REPETITION_LOSE: "連続王手の千日手"}


class Engine:
    def __init__(self, path):
        self.p = subprocess.Popen([path], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True, bufsize=1)
        self.send("usi"); self.wait("usiok")
        for name, value in (("Threads", 1), ("USI_Hash", 16), ("USI_OwnBook", "false"), ("BookFile", "no_book"),
                            ("NetworkDelay", 0), ("NetworkDelay2", 0), ("GenerateAllLegalMoves", "true"),
                            ("EnteringKingRule", "CSARule27")):
            self.send(f"setoption name {name} value {value}")
        self.send("isready"); self.wait("readyok")

    def send(self, s):
        self.p.stdin.write(s + "\n"); self.p.stdin.flush()

    def wait(self, word):
        while True:
            line = self.p.stdout.readline()
            if not line:
                raise RuntimeError("エンジンが終了した")
            if line.startswith(word):
                return line.strip()

    def bestmove(self, sfen, nodes):
        self.send("position sfen " + sfen); self.send(f"go nodes {nodes}")
        return self.wait("bestmove").split()[1]

    def quit(self):
        self.send("quit"); self.p.wait(timeout=10)


def camp_status(board, color):
    """color側の(玉が敵陣にいるか, 敵陣の枚数, 点数)"""
    black = color == cshogi.BLACK
    king_in, pieces, points = False, 0, 0
    for sq in range(81):
        pc = board.piece(sq)
        if pc == 0 or (pc < 16) != black:
            continue
        rank, kind = sq % 9, pc & 15
        if not (rank <= 2 if black else rank >= 6):
            continue
        if kind == cshogi.KING:
            king_in = True
        else:
            pieces += 1
            points += 5 if kind in (cshogi.BISHOP, cshogi.ROOK, cshogi.PROM_BISHOP, cshogi.PROM_ROOK) else 1
    hand = board.pieces_in_hand[color]  # 歩香桂銀金角飛
    points += sum(hand[:5]) + 5 * sum(hand[5:])
    return king_in, pieces, points


def pushing_move(board, moves, rng):
    """宣言条件に最も近づく手。枚数は10枚を超えても、点数と同じ重みで数える。"""
    color, best, choice = board.turn, None, None
    for m in moves:
        board.push(m)
        king_in, pieces, points = camp_status(board, color)
        board.pop()
        score = (king_in, pieces + points, rng.random())
        if best is None or score > best:
            best, choice = score, m
    return choice


def load_seeds(path):
    """宣言に近いものほど選ばれやすい重みを付ける。"""
    seeds, weights = [], []
    for line in open(path, encoding="utf-8"):
        sfen, _, _, pieces, points, _ = line.rstrip("\n").split("\t")
        lack = max(0, 10 - int(pieces)) + max(0, 28 - int(points)) / 5
        if lack <= 6:
            seeds.append(sfen); weights.append(1 / (1 + lack))
    return seeds, weights


def worker(index, args, queue):
    rng = random.Random(args.seed * 1000 + index)
    seeds, weights = load_seeds(args.seeds) if args.seeds else ([], [])
    engine, limit, game = Engine(args.engine), time.time() + args.seconds, 0
    while time.time() < limit:
        game += 1
        board, rows, result = cshogi.Board(), [], "手数上限"
        if seeds:
            board.set_sfen(rng.choices(seeds, weights)[0])
        nodes = [rng.choice((400, 1500, 4000)), rng.choice((400, 1500, 4000))]
        opening = 0 if seeds else rng.randrange(6, 24)
        for ply in range(args.max_ply):
            moves = list(board.legal_moves)
            if not moves:
                result = "詰み"; break
            draw = board.is_draw()
            if draw in REPETITION:
                result = REPETITION[draw]; break
            king_in, pieces, points = camp_status(board, board.turn)
            if king_in:
                rows.append((board.sfen(), pieces, points, board.move_number))
            if ply < opening or rng.random() < 0.03:
                board.push(rng.choice(moves)); continue
            if king_in and not board.is_check() and rng.random() * 100 < args.push:
                if board.is_nyugyoku():
                    result = "宣言勝ち"; break
                board.push(pushing_move(board, moves, rng)); continue
            move = engine.bestmove(board.sfen(), nodes[board.turn])
            if move == "win":
                result = "宣言勝ち"; break
            if move == "resign":
                result = "投了"; break
            board.push_usi(move)
        queue.put([(s, f"g{index}-{game}", ply, n, p, result) for s, n, p, ply in rows] or [(None, "", 0, 0, 0, result)])
    engine.quit()
    queue.put(None)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--engine", required=True); ap.add_argument("--out", required=True)
    ap.add_argument("--seconds", type=float, default=50); ap.add_argument("--workers", type=int, default=4)
    ap.add_argument("--max-ply", type=int, default=600); ap.add_argument("--seed", type=int, default=1)
    ap.add_argument("--push", type=int, default=50); ap.add_argument("--seeds")
    args = ap.parse_args()
    queue = mp.Queue()
    procs = [mp.Process(target=worker, args=(i, args, queue)) for i in range(args.workers)]
    for p in procs: p.start()
    alive, games, results, count = len(procs), 0, {}, 0
    with open(args.out, "w", encoding="utf-8") as f:
        while alive:
            rows = queue.get()
            if rows is None:
                alive -= 1; continue
            games += 1
            results[rows[0][5]] = results.get(rows[0][5], 0) + 1
            for r in rows:
                if r[0]:
                    count += 1; print(*r, sep="\t", file=f)
    for p in procs: p.join()
    print(f"対局 {games} , 集めた局面 {count} , 終局 {results}")


if __name__ == "__main__":
    main()
