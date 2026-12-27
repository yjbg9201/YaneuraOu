#!/usr/bin/env python3
"""検査用の、にせのUSIエンジン。test_engine.py が、通常エンジンの代わりに使う。

受け取った行をすべて FAKE_LOG に書き、goには FAKE_MOVE をそのまま返す。FAKE_MODE で異常な動きをさせる。
  normal     : すぐに手を返す
  wait       : stopが来るまで返さない
  crash_once : 最初のgoで落ちる(起動し直された2回目からは正常)
  crash      : goのたびに落ちる
  mute       : stopにも応答しない
  no_usiok   : 起動してすぐに終了する
評価値は FAKE_SCORE("cp 12" や "mate 3")。"go … searchmoves 手" には、その手と FAKE_CHECK の評価値を返す。
FAKE_PREFER があれば、設定 PreferDeclaration を持つやねうら王のふりをする。
"""
import os, sys

log = open(os.environ["FAKE_LOG"], "a", buffering=1)
mode, move = os.environ.get("FAKE_MODE", "normal"), os.environ.get("FAKE_MOVE", "7g7f")


def say(s):
    print(s, flush=True)


score = os.environ.get("FAKE_SCORE", "cp 12")
log.write("<start>\n")
if mode == "no_usiok":
    sys.exit(1)
crashed_before = open(os.environ["FAKE_LOG"]).read().count("<crash>")
for line in sys.stdin:
    line = line.rstrip("\n")
    log.write(line + "\n")
    word = line.split()[0] if line.split() else ""
    if word == "usi":
        say("id name fake"); say("option name Threads type spin default 1 min 1 max 64")
        if "FAKE_PREFER" in os.environ:
            say("option name PreferDeclaration type check default false")
        say("usiok")
    elif word == "isready":
        say("readyok")
    elif word == "go":
        if mode == "crash" or (mode == "crash_once" and not crashed_before):
            log.write("<crash>\n")
            os._exit(3)
        only = line.partition(" searchmoves ")[2]
        say(f"info depth 1 score {os.environ.get('FAKE_CHECK', score) if only else score} pv {only or move}")
        # 評価値として読んではいけない行
        say("info depth 1 multipv 2 score cp -9999 pv 1a1b")
        say("info string score cp -9999 pv 1a1b")
        if mode not in ("wait", "mute") and "infinite" not in line:
            say(f"bestmove {only or move} ponder 3c3d")
    elif word == "stop" and mode != "mute":
        if mode == "wait" or mode == "normal":
            say(f"bestmove {move}")
    elif word == "quit":
        break
log.write("<end>\n")
