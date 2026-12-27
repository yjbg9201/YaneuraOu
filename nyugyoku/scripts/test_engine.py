#!/usr/bin/env python3
"""対局用エンジンの、USIのやり取りの検査。GUIの代わりに話しかけ、通常エンジンの代わりに fake_engine.py をつなぐ。

標準ライブラリだけで動く。使い方: test_engine.py [--engine 実行ファイル]
"""
import argparse, json, os, queue, re, subprocess, sys, tempfile, threading, time, traceback

HERE = os.path.dirname(os.path.abspath(__file__))
FAKE = os.path.join(HERE, "fake_engine.py")
START = "lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1"
# 今すぐ宣言できる / 厳格モードが2手で証明できる / 通常モードだけが2手で証明できる / 短い時間では解き終わらない
DECLARE = "+R+B5GK/1+P+P+P+P1SGS/9/9/9/9/9/9/4k4 b R5Pb2g2s4n4l9p 1"
STRICT2 = "+R+B5GK/2+P+P+P1SGS/9/9/9/9/9/9/4k4 b R6Pb2g2s4n4l9p 1"
HARD = "+R+B5GK/1+P+P+P+P1SGS/9/9/9/9/9/9/4k4 b R4Pb2g2s4n4l10p 1"
# 厳格モードは反証で、通常モードは1手で勝てる(相手の合法手をなくす)
MATE = "9/4K4/9/9/9/9/ppppppppp/llll+pgggg/ssssk+n+n+n+n b 2R2B8P 1"

checks, failures = 0, []


def expect(ok, what):
    global checks
    checks += 1
    if not ok:
        failures.append(what)
        print("  NG", what, flush=True)


class Gui:
    """エンジンを起動し、1行ずつやり取りする。"""

    def __init__(self, engine, folder, mode="normal", move="7g7f", normal=FAKE, **options):
        self.log = os.path.join(folder, f"fake{time.time_ns()}.log")
        env = dict(os.environ, FAKE_LOG=self.log, FAKE_MODE=mode, FAKE_MOVE=move)
        self.p = subprocess.Popen([engine], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True, bufsize=1, env=env, cwd=folder)
        self.lines, self.seen = queue.Queue(), []
        threading.Thread(target=self._read, daemon=True).start()
        self.send("usi")
        self.wait("usiok", 10)
        settings = {"NyugyokuTime": 300, "NyugyokuHash": 16, "Threads": 3, "USI_Hash": 77}
        if normal:
            settings["NormalEngine"] = normal
        settings.update(options)
        for k, v in settings.items():
            self.send(f"setoption name {k} value {v}")
        self.ready()

    def _read(self):
        for line in self.p.stdout:
            self.lines.put(line.rstrip("\n"))
        self.lines.put(None)

    def send(self, s):
        self.p.stdin.write(s + "\n")
        self.p.stdin.flush()

    def wait(self, word, seconds):
        """wordで始まる行が来るまで待つ。来なければNone。それまでの行はself.seenに残す。"""
        self.seen, limit = [], time.time() + seconds
        while time.time() < limit:
            try:
                line = self.lines.get(timeout=max(0.001, limit - time.time()))
            except queue.Empty:
                return None
            if line is None:
                return None
            self.seen.append(line)
            if line.startswith(word):
                return line
        return None

    def ready(self, game=True):
        self.send("isready")
        ok = self.wait("readyok", 15)
        if game:
            self.send("usinewgame")
        return ok

    def go(self, position, go="go btime 0 wtime 0 byoyomi 1000", seconds=8):
        self.send("position " + position)
        self.send(go)
        start = time.time()
        best = self.wait("bestmove", seconds)
        self.elapsed = time.time() - start
        return best.split()[1] if best else None

    def received(self):
        return open(self.log).read().splitlines() if os.path.exists(self.log) else []

    def quit(self):
        self.send("quit")
        try:
            code = self.p.wait(10)
        except subprocess.TimeoutExpired:
            self.p.kill()
            return None
        return code


def last_go(gui):
    line = [l for l in gui.received() if l.startswith("go")][-1]
    words = line.split()
    return line, {words[i]: int(words[i + 1]) for i in range(1, len(words) - 1) if re.fullmatch(r"-?\d+", words[i + 1])}


def test_handshake(engine, folder):
    g = Gui(engine, folder, NormalEngineOptions="EvalDir=my eval ; FV_SCALE = 24;Threads=5", MaxMovesToDraw=320)
    got = g.received()
    expect(got[:2] == ["<start>", "usi"], "起動して最初にusiを送る")
    for line in ("setoption name USI_Hash value 77", "setoption name EvalDir value my eval", "setoption name FV_SCALE value 24",
                 "setoption name MaxMovesToDraw value 320"):
        expect(line in got, "通常エンジンに渡す設定: " + line)
    threads = [l for l in got if "Threads" in l]
    expect(threads and threads[-1] == "setoption name Threads value 5", "個別の設定が、共通の設定より優先される")
    expect(got.index("isready") > max([i for i, l in enumerate(got) if l.startswith("setoption")], default=len(got)), "設定を送ってからisreadyを送る")
    # 次の対局。設定が同じなら、起動し直さずにisreadyとusinewgameだけを送る
    before = len(got)
    g.go("startpos")
    g.ready()
    g.go("startpos")
    rest = g.received()[before:]
    expect("<start>" not in rest and rest.count("isready") == 1 and rest.count("usinewgame") >= 1, "次の対局では起動し直さない")
    g.send("setoption name NormalEngineOptions value FV_SCALE=16")
    g.ready()
    g.go("startpos")
    expect(g.received().count("<start>") == 2 and "setoption name FV_SCALE value 16" in g.received(), "設定が変わったら起動し直す")
    expect(g.quit() == 0 and g.received()[-1] == "<end>", "quitで、通常エンジンも終わる")


def test_delegate(engine, folder):
    g = Gui(engine, folder)
    move = g.go("startpos moves 7g7f 3c3d", "go btime 60000 wtime 50000 byoyomi 1000")
    line, v = last_go(g)
    expect(move == "7g7f", "通常エンジンの手をそのまま返す")
    expect(any(l == "position sfen " + START + " moves 7g7f 3c3d" for l in g.received()), "棋譜を、初期局面からそのまま渡す")
    expect(v["btime"] <= 60000 and v["btime"] > 59900 and v["wtime"] == 50000 and v["byoyomi"] == 1000, "入玉前は、時間をほとんど使わない: " + line)
    expect("info depth 1 score cp 12 pv 7g7f" in g.seen, "通常エンジンのinfoを、そのまま出力する")
    expect(not any("ponder" in l for l in g.seen if l.startswith("bestmove")), "先読みの手は返さない")
    expect(not any("nyugyoku" in l for l in g.seen), "入口判定を満たさなければ、ソルバを使わない")

    # 玉が敵陣にいて証明できない局面では、使った時間を差し引いて渡す
    g.go("sfen " + HARD, "go btime 0 wtime 0 byoyomi 1000")
    line, v = last_go(g)
    expect(600 <= v["byoyomi"] <= 705 and v["btime"] == 0, "秒読みから、ソルバの時間(300ms)を差し引く: " + line)
    g.go("sfen " + HARD, "go btime 100 wtime 0 byoyomi 1000")
    line, v = last_go(g)
    expect(v["btime"] == 0 and 700 <= v["byoyomi"] <= 805, "持ち時間から先に引き、足りない分を秒読みから引く: " + line)
    g.go("sfen " + HARD, "go btime 60000 wtime 1000 binc 2000 winc 3000")
    line, v = last_go(g)
    expect(59600 <= v["btime"] <= 59705 and v["wtime"] == 1000 and v["binc"] == 2000 and v["winc"] == 3000, "フィッシャー: " + line)
    g.go("sfen " + HARD, "go movetime 1000")
    line, v = last_go(g)
    expect(600 <= v["movetime"] <= 705 and "btime" not in v, "movetime: " + line)
    g.go("sfen " + HARD, "go nodes 5000")
    line, v = last_go(g)
    expect(line == "go nodes 5000", "nodesはそのまま渡す: " + line)
    # 秒読みが短いときは、ソルバの時間をその半分までに抑える
    g.go("sfen " + HARD, "go btime 0 wtime 0 byoyomi 200")
    line, v = last_go(g)
    expect(95 - 60 <= v["byoyomi"] <= 105, "短い秒読みでは、半分までしか使わない: " + line)
    # 後手番でも、自分の持ち時間から引く
    flipped = "4K4/9/9/9/9/9/9/sgs1+p+p+p+p1/kg5+b+r w r3p11P4L4N2S2GB 1"  # HARDの先後を入れ替え、27点に1点足りなくしたもの
    g.go("sfen " + flipped, "go btime 1000 wtime 60000 binc 0 winc 0")
    line, v = last_go(g)
    expect(v["btime"] == 1000 and 59600 <= v["wtime"] <= 59705, "後手番: " + line)
    g.quit()


def test_solver(engine, folder):
    g = Gui(engine, folder)
    n = len([l for l in g.received() if l.startswith("go")])
    expect(g.go("sfen " + DECLARE) == "win", "今すぐ宣言できるなら宣言する")
    move = g.go("sfen " + STRICT2)
    expect(move not in (None, "7g7f", "resign", "win"), f"証明した手を指す({move})")
    expect(any(re.match(r"info depth 2 score mate 3 .* pv \S+ \S+ win$", l) for l in g.seen), "証明した読み筋を出力する")
    expect(len([l for l in g.received() if l.startswith("go")]) == n, "証明できたら、通常エンジンは使わない")
    g.quit()
    # 最大手数で引き分けになる規定。1手目の局面から2手で宣言できる証明は、3手目を指す前に引き分けになるなら成り立たない
    for limit, provable in ((2, False), (3, True)):
        g = Gui(engine, folder, MaxMovesToDraw=limit)
        expect((g.go("sfen " + STRICT2) != "7g7f") == provable, f"最大手数 {limit} のとき、証明した手を{'指す' if provable else '指さない'}")
        g.quit()


def test_stop(engine, folder):
    g = Gui(engine, folder, mode="wait", NyugyokuTime=5000)
    # ソルバの探索中
    g.send("position sfen " + HARD)
    g.send("go btime 0 wtime 0 byoyomi 20000")
    time.sleep(0.4)
    t = time.time()
    g.send("stop")
    best = g.wait("bestmove", 5)
    expect(best and time.time() - t < 1.0, "ソルバの探索中のstopで、すぐに手を返す")
    expect(last_go(g)[0] == "go nodes 1", "停止の指示の後は、通常エンジンに短く考えさせる")
    # 通常エンジンの思考中
    g.send("position startpos")
    g.send("go btime 0 wtime 0 byoyomi 20000")
    expect(g.wait("bestmove", 0.5) is None, "通常エンジンが考えている間は、手を返さない")
    g.send("stop")
    expect(g.wait("bestmove", 2) == "bestmove 7g7f", "通常エンジンの思考中のstop")
    # 無制限
    g.send("position sfen " + STRICT2)
    g.send("go infinite")
    expect(g.wait("bestmove", 0.7) is None, "go infiniteでは、証明できてもstopまで手を返さない")
    g.send("stop")
    expect(g.wait("bestmove", 2) is not None, "go infiniteのstop")
    # 先読み。ponderhitまでは手を返さず、そこから考え始める
    g.send("position sfen " + STRICT2)
    g.send("go ponder btime 0 wtime 0 byoyomi 1000")
    expect(g.wait("bestmove", 0.5) is None, "go ponderでは、ponderhitまで手を返さない")
    g.send("ponderhit")
    expect(g.wait("bestmove", 3) is not None, "ponderhitで手を返す")
    count = len(g.received())
    g.send("go ponder btime 0 wtime 0 byoyomi 1000")
    g.send("stop")
    expect(g.wait("bestmove", 1) is not None and len(g.received()) == count, "先読みがはずれたら、考えずにすぐ手を返す")
    g.send("go mate 1000")
    expect(g.wait("checkmate", 1) == "checkmate notimplemented", "詰将棋には対応しないことを返す")
    expect(g.quit() == 0, "正常に終わる")


def test_broken_engine(engine, folder):
    g = Gui(engine, folder, mode="crash_once")
    expect(g.go("startpos") == "7g7f" and g.received().count("<start>") == 2, "落ちたら1度だけ起動し直し、手を返す")
    g.quit()
    log = os.path.join(folder, "crash.jsonl")
    g = Gui(engine, folder, mode="crash", NyugyokuLog=log)
    move = g.go("startpos")
    expect(move is not None and re.fullmatch(r"[1-9][a-i][1-9][a-i]\+?", move), f"落ち続けても、合法手を返す({move})")
    expect(any("rror" in l for l in g.seen), "異常をinfoで知らせる")
    g.quit()
    record = json.loads(open(log).readline())
    expect(record["source"] == "fallback", "記録の出所はfallback")
    g = Gui(engine, folder, mode="no_usiok")
    expect(g.go("startpos") is not None, "通常エンジンが起動直後に終了しても、合法手を返す")
    expect(g.go("sfen " + STRICT2) not in (None, "resign"), "通常エンジンがなくても、証明した手は指す")
    g.quit()
    g = Gui(engine, folder, normal=os.path.join(folder, "no such file"))
    expect(g.go("startpos") is not None, "通常エンジンの実行ファイルがなくても、合法手を返す")
    g.quit()
    g = Gui(engine, folder, normal=None)
    expect(g.go("sfen " + DECLARE) == "win", "通常エンジンを設定しなくても、宣言はする")
    g.quit()
    g = Gui(engine, folder, mode="mute")
    g.send("position startpos")
    g.send("go infinite")
    time.sleep(0.2)
    g.send("stop")
    expect(g.wait("bestmove", 15) is not None, "stopに応答しない通常エンジンを見切って、手を返す")
    g.quit()


def test_record(engine, folder):
    log = os.path.join(folder, "game log.jsonl")
    g = Gui(engine, folder, NyugyokuLog=log)
    g.go("startpos moves 7g7f 3c3d")                 # 1局目 : 通常エンジンの手だけで終わる(その他)
    g.ready()
    g.go("sfen " + HARD, "go btime 0 wtime 0 byoyomi 100")  # 2局目 : 証明できない手のあと、宣言で終わる
    g.go("sfen " + DECLARE)
    g.ready()
    g.go("sfen " + STRICT2)                          # 3局目 : 証明した手を指したところで終わる(その他)
    for go in ("go infinite", "go ponder btime 0 wtime 0 byoyomi 1000"):  # 検討と、はずれた先読みは、記録に残さない
        g.send("position sfen " + HARD)
        g.send(go)
        time.sleep(0.2)
        g.send("stop")
        g.wait("bestmove", 5)
    g.quit()
    rows = [json.loads(l) for l in open(log, encoding="utf-8")]
    moves, games = [r for r in rows if r["type"] == "move"], [r for r in rows if r["type"] == "game"]
    expect([r["end"] for r in games] == ["other", "declaration", "other"], "終局の種類: " + str([r["end"] for r in games]))
    expect([r["source"] for r in moves] == ["engine", "engine", "declare", "strict"], "手の出所: " + str([r["source"] for r in moves]))
    expect(len({r["game"] for r in rows}) == 3 and [r["moves"] for r in games] == [1, 2, 1], "対局ごとに番号が変わり、手数が合う")
    if len(moves) == 4:
        a, b, c, d = moves
        expect(a["sfen"].endswith("b - 3") and a["ply"] == 3 and not a["entry"] and a["strict"] is None, "入玉前の記録")
        expect(b["entry"] and b["strict"]["result"] == "unknown" and b["normal"]["result"] == "unknown" and b["budget_ms"] == 50, "不明の記録")
        expect(c["move"] == "win" and c["proof_d"] == 0, "宣言の記録")
        expect(d["strict"]["result"] == "proven" and d["strict"]["d"] == 2 and d["proof_d"] == 2 and d["normal"] is None, "証明の記録")
        expect(all(r["policy"] == "A" and not r["mate"] for r in moves), "方針と詰みの欄")

    # 通常モードに落ちた回数と、その後に厳格モードへ戻れた回数
    log = os.path.join(folder, "fall.jsonl")
    g = Gui(engine, folder, NyugyokuLog=log)
    g.go("sfen " + MATE)                             # 方針A : 採用して、詰み勝ち
    g.send("setoption name NyugyokuPolicy value B")
    g.ready()
    for position in (MATE, MATE, HARD, MATE, STRICT2):  # 方針B : 採用しない。続いている間は1回と数える
        g.go("sfen " + position, "go btime 0 wtime 0 byoyomi 600")
    g.quit()
    rows = [json.loads(l) for l in open(log, encoding="utf-8")]
    moves, games = [r for r in rows if r["type"] == "move"], [r for r in rows if r["type"] == "game"]
    expect(len(games) == 2 and len(moves) == 6, "2局、6手番の記録")
    if len(games) == 2 and len(moves) == 6:
        a, b = games
        expect(moves[0]["source"] == "normal" and moves[0]["mate"] and a["end"] == "mate" and a["policy"] == "A", "方針Aは、通常モードの証明を採用する")
        expect((a["fell_to_normal"], a["returned_to_strict"]) == (1, 0), "方針Aの、落ちた回数と戻れた回数")
        expect([r["source"] for r in moves[1:]] == ["engine"] * 4 + ["strict"] and b["policy"] == "B", "方針Bは、通常モードの証明を採用しない")
        expect(moves[1]["normal"]["result"] == "proven", "方針Bでも、通常モードの結果は記録する")
        expect((b["fell_to_normal"], b["returned_to_strict"]) == (2, 1), f"方針Bの、落ちた回数と戻れた回数 {b['fell_to_normal'], b['returned_to_strict']}")


class SeekGui(Gui):
    """宣言を狙うエンジンもつないだGUI。wishとwish_scoreは、そのエンジンが返す手と評価値。"""

    def __init__(self, engine, folder, wish="1g1f", wish_score="cp 100", check="cp 5000", score="cp 5000", seek_mode="normal",
                 prefer=True, mode="normal", **options):
        self.seek_log = os.path.join(folder, f"seek{time.time_ns()}.log")
        # 実行ファイルしか指定できないので、環境変数を差し替えてから、にせのエンジンを動かすスクリプトを作る
        path = os.path.join(folder, f"seek engine {time.time_ns()}.py")
        with open(path, "w", encoding="utf-8") as f:
            f.write("#!/usr/bin/env python3\nimport os, sys\n")
            f.write(f"os.environ.update({dict(FAKE_LOG=self.seek_log, FAKE_MOVE=wish, FAKE_SCORE=wish_score, FAKE_MODE=seek_mode)!r})\n")
            if prefer:
                f.write("os.environ['FAKE_PREFER'] = '1'\n")
            f.write(f"os.execv(sys.executable, [sys.executable, {FAKE!r}])\n")
        os.chmod(path, 0o755)
        os.environ.update(FAKE_SCORE=score, FAKE_CHECK=check)
        try:
            super().__init__(engine, folder, mode=mode, move=NORMAL, **{"NyugyokuPolicy": "B", "SeekEngine": path, "NyugyokuTime": 20,
                                                                         "NyugyokuSeekMargin": 100, **options})
        finally:
            del os.environ["FAKE_SCORE"], os.environ["FAKE_CHECK"]

    def sought(self):
        return open(self.seek_log).read().splitlines() if os.path.exists(self.seek_log) else []

    def gos(self):
        """通常エンジンと、宣言を狙うエンジンが、それぞれ受け取ったgo"""
        return [l for l in self.received() if l.startswith("go")], [l for l in self.sought() if l.startswith("go")]


# HARDでの、通常エンジンの手と、宣言を狙うエンジンの手(どちらも合法手)
NORMAL, WISH = "P*5e", "P*4e"


def test_seek(engine, folder):
    log = os.path.join(folder, "seek.jsonl")
    nodes = "go nodes 1000"
    g = SeekGui(engine, folder, wish=WISH, NormalEngineOptions="FV_SCALE=24", SeekEngineOptions="DeclarationMateScore=100", MaxMovesToDraw=500,
                NyugyokuLog=log)
    got = g.sought()
    for line in ("setoption name Threads value 3", "setoption name USI_Hash value 77", "setoption name FV_SCALE value 24",
                 "setoption name MaxMovesToDraw value 500", "setoption name PreferDeclaration value true", "setoption name DeclarationMateScore value 100"):
        expect(line in got, "宣言を狙うエンジンに渡す設定: " + line)
    expect(not any("PreferDeclaration" in l for l in g.received()), "通常エンジンには、PreferDeclarationを渡さない")
    # 入玉前は使わない
    expect(g.go("startpos", nodes) == NORMAL and g.gos() == ([nodes], []), "入玉前は、宣言を狙わない")
    # 勝勢。狙い始める手番は、通常エンジンが1手分読んでから、40%ずつ
    expect(g.go("sfen " + HARD, nodes) == WISH, "勝勢なら、宣言を狙うエンジンの手を指す")
    expect(g.gos() == ([nodes, nodes, "go nodes 400 searchmoves " + WISH], ["go nodes 400"]), "狙い始める手番の探索: " + str(g.gos()))
    expect(not any("cp 100 " in l for l in g.seen), "宣言を狙うエンジンの評価値は出力しない")
    g.go("sfen " + HARD, nodes)
    expect(g.gos()[0][3:] == ["go nodes 400 searchmoves " + WISH] and len(g.gos()[1]) == 2, "狙っている手番では、1手分の探索を省く")
    g.go("startpos", nodes)
    expect(len(g.gos()[1]) == 3, "玉が一時的に敵陣の外に出ても、続けて狙う")
    g.send("position sfen " + HARD); g.send("go infinite"); time.sleep(0.3); g.send("stop"); g.wait("bestmove", 5)
    expect(len(g.gos()[1]) == 3, "狙っている最中でも、無制限の探索では、宣言を狙わない")
    # 対局が変わったら、前の対局の状態を持ち越さない
    g.ready()
    g.go("startpos", nodes)
    expect(len(g.gos()[1]) == 3, "次の対局の入玉前は、宣言を狙わない")
    expect(g.quit() == 0 and g.sought()[-1] == "<end>", "quitで、宣言を狙うエンジンも終わる")
    rows = [r for r in map(json.loads, open(log, encoding="utf-8")) if r["type"] == "move"]
    expect([r["source"] for r in rows] == ["engine", "seek", "seek", "seek", "engine"], "記録の出所: " + str([r["source"] for r in rows]))
    if len(rows) == 5:
        expect("seek" not in rows[0] and rows[1]["seek"] == {"usual": {"move": NORMAL, "score": 5000, "mate": False},
               "wish": {"move": WISH, "score": 100, "mate": False}, "check": {"move": WISH, "score": 5000, "mate": False}}, "記録の経過: " + str(rows[1].get("seek")))
        expect(rows[2]["seek"]["usual"] is None and rows[1]["normal"] is None, "採用しない通常モードの探索は省く")

    # 条件ごとの、指す手
    for what, expected, settings in (
            ("評価値が基準に届かない", NORMAL, dict(score="cp 2999")),
            ("詰みを読み切っていれば、勝勢とみなす", WISH, dict(score="mate 3")),
            ("負けを読み切っている", NORMAL, dict(score="mate -3")),
            ("基準は設定で変えられる", WISH, dict(score="cp 1500", check="cp 1500", NyugyokuSeekValue=1500)),
            ("読み直すと、勝勢を保てない", NORMAL, dict(check="cp 2999")),
            ("読み直すと、相手に詰まされる", NORMAL, dict(check="mate -5")),
            ("宣言勝ちを読み切ったら、読み直さない", WISH, dict(wish_score="mate 9", check="mate -5")),
            ("宣言を狙うエンジンが、負けを読み切った", NORMAL, dict(wish_score="mate -9")),
            ("宣言を狙うエンジンが投了する", NORMAL, dict(wish="resign")),
            ("方針A", NORMAL, dict(NyugyokuPolicy="A")),
            ("手数の上限が近い", NORMAL, dict(MaxMovesToDraw=31)),
            ("PreferDeclarationのないエンジン", NORMAL, dict(prefer=False)),
            ("宣言を狙うエンジンが起動しない", NORMAL, dict(seek_mode="no_usiok")),
            ("宣言を狙うエンジンが落ちる", NORMAL, dict(seek_mode="crash"))):
        g = SeekGui(engine, folder, **{"wish": WISH, **settings})
        expect(g.go("sfen " + HARD, nodes) == expected, what)
        if "prefer" in settings:
            expect(g.sought()[-1] == "<end>", "PreferDeclarationのないエンジンは、使わずに終わらせる")
        if settings.get("seek_mode") == "crash":
            expect(any("rror" in l for l in g.seen) and g.go("sfen " + HARD, nodes) == NORMAL and len(g.gos()[1]) == 1, "落ちたら知らせ、以後は使わない")
        g.quit()

    # 前に現れた局面に戻る手は指さない。竜の往復で、棋譜に同じ局面を作る
    back = "sfen " + HARD + " moves 9a9b 5i4i 9b9a 4i5i 9a9b 5i4i"
    for position, expected in ((back, NORMAL), ("sfen " + HARD + " moves 9a9b 5i4i", "9b9a")):
        g = SeekGui(engine, folder, wish="9b9a")
        expect(g.go(position, nodes) == expected, f"同じ局面に戻る手は{'指さない' if expected == NORMAL else '、戻らなければ指す'}")
        g.quit()


def test_seek_time(engine, folder):
    def times(g):
        return [int(re.search(r"movetime (\d+)", l)[1]) for l in g.gos()[0] + g.gos()[1] if "movetime" in l]

    # 時間の配分。(にせのエンジンはすぐに手を返すので、狙い始める手番でも時間が残る)
    g = SeekGui(engine, folder, wish=WISH)
    g.go("sfen " + HARD, "go btime 0 wtime 0 byoyomi 1000")
    first = times(g)
    expect(len(first) == 2 and all(330 <= t <= 360 for t in first), f"秒読み1秒、余裕100ミリ秒の、残りの40%ずつ: {first}")
    g.go("sfen " + HARD, "go btime 0 wtime 0 byoyomi 1000")
    expect(len(times(g)) == 4 and max(times(g)) <= 360, f"続けて狙う手番: {times(g)}")
    g.go("sfen " + HARD, "go btime 400000 wtime 0 binc 2000 winc 0")
    expect(4600 <= max(times(g)) <= 4800, f"持ち時間の40分の1と加算時間を、1手の目安にする: {times(g)}")
    g.go("sfen " + HARD, "go movetime 1000")
    expect(len(times(g)) == 8 and all(380 <= t <= 400 for t in times(g)[-1:]), f"movetime: {times(g)}")
    before = len(g.gos()[1])
    g.go("sfen " + HARD, "go btime 0 wtime 0 byoyomi 120")
    expect(len(g.gos()[1]) == before and g.gos()[0][-1].startswith("go btime"), "時間がなければ、通常エンジンだけで指す")
    g.quit()

    # 宣言を狙うエンジンが考えている間のstop
    g = SeekGui(engine, folder, wish=WISH, seek_mode="wait")
    g.send("position sfen " + HARD); g.send("go nodes 1000")
    expect(g.wait("bestmove", 0.6) is None, "宣言を狙うエンジンが考えている間は、手を返さない")
    t = time.time()
    g.send("stop")
    expect(g.wait("bestmove", 3) == "bestmove " + NORMAL and time.time() - t < 1, "停止の指示が来たら、確かめていない手は指さない")
    expect(g.gos() == (["go nodes 1000"], ["go nodes 400"]), "停止の指示の後は、新しい探索を始めない: " + str(g.gos()))
    g.quit()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--engine", default=os.path.join(HERE, "..", "build", "nyugyoku-engine"))
    ap.add_argument("--only")
    args = ap.parse_args()
    engine = os.path.abspath(args.engine)
    for name, test in list(globals().items()):
        if name.startswith("test_") and (not args.only or args.only in name):
            before, start = len(failures), time.time()
            with tempfile.TemporaryDirectory(prefix="nyugyoku 検査 ") as folder:
                try:
                    test(engine, folder)
                except Exception:  # 途中で止まった検査を、合格と取り違えない
                    expect(False, name + " が途中で止まった\n" + traceback.format_exc())
            print(f"  {name} : {'合格' if len(failures) == before else '不合格'} ({time.time() - start:.1f}秒)", flush=True)
    print("FAIL" if failures else "PASS", f"USIのやり取り : 検査 {checks} 件, 不一致 {len(failures)} 件")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
