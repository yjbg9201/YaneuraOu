#!/usr/bin/env python3
"""PreferDeclaration(詰みより宣言勝ちを優先する設定)の動作を確認する。

使い方: python3 tools/tests/engine/prefer_declaration_smoke.py path/to/engine
評価関数ファイルの要らない YANEURAOU_ENGINE_MATERIAL でよい。
"""
import re
import subprocess
import sys
import threading

# 1手詰めと、少し先の宣言勝ちの両方がある局面(先手と後手)
BOTH = [
    '2+R1B2KG/pGL1+L4/1S+Np1+P1p1/Gp1n5/1kp2p3/n4+r2P/1PP3s1S/2+p5p/1+l1g4L b BSN2P4p 1',
    '2+R2G2+B/+BL4G1L/4+R2PK/p2p5/3n1P1S1/PkS1s2nP/6P2/1+p+p5L/L+p2gg1N1 b SN8P 1',
    'ln6+S/1g1+L2+L+P1/1pp1p1+P1+S/p4N3/5PG2/1PP1P4/P4+ppk1/L+b1K3+p1/s2b1+n2g w P2rgsn3p 1',
    '3+LG2n1/4B4/4P4/1p1S1+r3/N1P1g1p2/PPK5P/r4p1pg/1s1G2+pkl/1+p2bS+n+l1 w N3Psl4p 1',
]
# 3手詰めの局面と、その最初の手。指した後の局面では、相手が詰まされる
MATE_IN_3 = [
    ('+P4+LSG+P/3G+P2+N1/lp+S2+PrK+L/p1n4p1/1kpp2+PG1/1+b2S2P1/3P5/4+l2s1/9 b RBGN5Pnp 1', '4c3c'),
    ('+N+B3+P+S1+N/p1G5K/1p1k1gNPG/2pp5/2PlPS3/9/1+p1+l3L1/4+n1+p2/+l+r+s1+sb3 b R8Pg 1', 'R*6a'),
    ('ln1rg3+S/1g2S1+L+P1/1ppl+N3+S/p2s1KP2/6G2/1P2PP3/P3+b+p2+p/+br3p1k+p/1N2+n3g w l5p 1', 'P*2g'),
    ('+B+P1+N+PK3/2PPP+P1s1/6+b2/2p6/4g4/9/+p+p1k3+p+l/+r4+s1s+p/1+l7 w R3gs3n2l7p 1', 'G*3a'),
]
# 詰みはあるが、探索の届く範囲に宣言勝ちがない局面
MATE_ONLY = [
    '1+P+P2k1B1/1+PPP1+n3/+pGKNPP+B2/1PS+R2+p2/3+l5/9/3+p1+l1g1/3+l5/1+s2+r4 b GS2N4Pgsl3p 1',
    '4+s4/1+p1+r5/+P8/g8/7+p1/3G5/1+P+s1g1+p1K/+n+p+r2+s+p+B1/1k+p1+n+p1+p+p w BGS4L6P2np 1',
    'lns4ns/4r+L1g1/+N1p1p1L1p/3p2PP1/1G3p2K/PPP6/2kPP1+p+r+b/7s+l/1sg2g3 w 4Pbnp 1',
    '6+L2/1S5+P1/2+P6/1P6+L/Pp1G1RPGP/L6L1/p1pr3+p1/+pbg3+b2/+nk2K4 w 3S3N7Pg 1',
    '4k4/9/4P4/9/9/9/9/9/4K4 b G2r2b3g4s4n4l17p 1',
    '3k5/9/3P5/9/9/9/9/9/4K4 b 2G2r2b2g4s4n4l17p 1',
    '4k4/9/9/4P4/9/9/9/9/4K4 b 2GR2S2br2g2s4n4l17p 1',
    '7nk/9/7S1/9/9/9/9/9/4K4 b RG2br3g3s3n4l18p 1',
    '4k4/9/9/9/9/4p4/9/9/4K4 w 2gr2sr2b2g2s4n4l17p 1',
]
# 手数の上限の直前で、静止探索の中に詰みが現れる局面
MATE_AT_LIMIT = [
    '+P2+P+S2p1/1p2+L1p2/7Gn/5+S3/pL2b2N1/s1n+rr4/n1pkpp1gp/sg1p1gl+P1/7Kb w l6p 1',
    '8G/1P2P2P1/NN1K2NB1/2Ps1R2P/1L3+PL2/4B1G+PS/P1S5G/SG3P3/2RP+N1PLk b L7P 1',
]


def winning_mates(lines):
    """探索の途中経過を含めて、手番側の勝ちとして読んだ手数の一覧"""
    return [int(n) for x in lines for n in re.findall(r' score mate \+?(\d+) ', x)]


class Engine:
    def __init__(self, path, *options):
        self.process = subprocess.Popen([path], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                        stderr=subprocess.STDOUT, text=True, bufsize=1)
        # 応答しなくなったら、強制終了して失敗させる
        self.timer = threading.Timer(120, self.process.kill)
        self.timer.daemon = True
        self.timer.start()
        self.send('usi')
        self.usi = self.wait_for('usiok')
        for name, value in (('USI_Hash', 16), ('Threads', 1), ('BookFile', 'no_book'), ('PvInterval', 0)) + options:
            self.send(f'setoption name {name} value {value}')
        self.send('isready')
        self.wait_for('readyok')

    def send(self, command):
        self.process.stdin.write(command + '\n')
        self.process.stdin.flush()

    def wait_for(self, prefix):
        lines = []
        for line in self.process.stdout:
            lines.append(line.rstrip())
            if line.startswith(prefix):
                return lines
        raise AssertionError(f'engine exited while waiting for {prefix}')

    def search(self, position, new_game=True):
        """最善手と、最後の評価値(種類, 値)と、時間を除いた探索の出力の全行を返す。"""
        if new_game:
            self.send('usinewgame')
            self.send('isready')
            self.wait_for('readyok')
        self.send('position ' + position)
        self.send('go nodes 30000')
        lines = [re.sub(r' (nps|time) \d+', '', x) for x in self.wait_for('bestmove ')
                 if x.startswith(('info depth', 'bestmove'))]
        scores = [m for m in (re.search(r' score (cp|mate) (-?\d+).* pv ', x) for x in lines) if m]
        score = (scores[-1][1], int(scores[-1][2])) if scores else None
        return lines[-1].split()[1], score, lines

    def quit(self):
        self.send('quit')
        self.process.wait(timeout=20)
        self.timer.cancel()


def check(condition, message):
    if not condition:
        raise AssertionError(message)


def main():
    engines = []
    try:
        for options in ((), (('PreferDeclaration', 'true'),)):
            engines.append(Engine(sys.argv[1], *options))
        run(*engines)
        for engine in engines:
            engine.quit()
        print('PreferDeclaration smoke test passed')
    finally:
        for engine in engines:
            engine.process.kill()


def run(off, on):
    check(any('PreferDeclaration type check default false' in x for x in off.usi), 'PreferDeclaration must be off by default')

    for sfen in BOTH:
        _, score, plain = off.search('sfen ' + sfen)
        check(score == ('mate', 1), f'expected mate in 1: {score} {sfen}')
        # 宣言勝ちは、これまでどおり勝ちの点数になる
        _, score, _ = on.search('sfen ' + sfen)
        check(score[0] == 'mate' and score[1] > 1, f'expected a declaration: {score} {sfen}')

        # 最後の許容手で詰ませるしかない局面。詰みには勝ちの点数を与えないが、引き分けよりは良いので指す
        for engine, wins in ((off, True), (on, False)):
            engine.send('setoption name MaxMovesToDraw value 1')
            _, score, lines = engine.search('sfen ' + sfen)
            engine.send('setoption name MaxMovesToDraw value 0')
            check(score[1] > 0 and bool(winning_mates(lines)) == wins, f'wrong score at the move limit: {score} {sfen}')

        # 点数制でない入玉ルールでは、何も変わらない
        for rule in ('NoEnteringKing', 'TryRule'):
            results = []
            for engine in (off, on):
                engine.send('setoption name EnteringKingRule value ' + rule)
                results.append(engine.search('sfen ' + sfen)[2])
                engine.send('setoption name EnteringKingRule value CSARule27')
            check(results[0] == results[1], f'{rule} must not be affected: {sfen}')

        # 途中で設定を切れば、置換表に古い点数を残さず、元の動作に戻る
        on.search('sfen ' + sfen)
        on.send('setoption name PreferDeclaration value false')
        _, score, _ = on.search('sfen ' + sfen, new_game=False)
        check(score == ('mate', 1), f'stale scores after turning the option off: {score} {sfen}')
        check(on.search('sfen ' + sfen)[2] == plain, f'the search must be identical when the option is off: {sfen}')
        on.send('setoption name PreferDeclaration value true')

    # 相手を詰ませても、探索のどこでも勝ちの点数にならない
    for sfen in MATE_ONLY:
        check(winning_mates(off.search('sfen ' + sfen)[2]), f'expected a mate: {sfen}')
        lines = on.search('sfen ' + sfen)[2]
        check(not winning_mates(lines), f'mates must not be scored as wins: {winning_mates(lines)} {sfen}')

    for engine in (off, on):
        engine.send('setoption name MaxMovesToDraw value 3')
    for sfen in MATE_AT_LIMIT:
        check(winning_mates(off.search('sfen ' + sfen)[2]), f'expected a mate at the move limit: {sfen}')
        check(not winning_mates(on.search('sfen ' + sfen)[2]), f'mates at the move limit must not be wins: {sfen}')
    for engine in (off, on):
        engine.send('setoption name MaxMovesToDraw value 0')

    for sfen, move in MATE_IN_3:
        _, score, _ = off.search('sfen ' + sfen)
        check(score == ('mate', 3), f'expected mate in 3: {score} {sfen}')
        # 詰まされる側の点数は変わらない。直前に反対側の手番で探索していても同じ
        mated = f'sfen {sfen} moves {move}'
        check(off.search(mated)[1] == ('mate', -2), f'expected to be mated in 2: {mated}')
        check(on.search(mated)[1] == ('mate', -2), f'being mated must keep its score: {mated}')
        on.search('sfen ' + sfen)
        check(on.search(mated, new_game=False)[1] == ('mate', -2), f'stale scores from the other side: {mated}')

    # 宣言までの不足は、手番側の減点になる。平手の初期局面の不足は、敵陣の駒10枚、玉6段、駒点28点(後手は27点)
    for position in ('startpos', 'startpos moves 7g7f'):
        check(abs(off.search(position)[1][1]) < 1000, f'unexpected material score: {position}')
        check(on.search(position)[1][1] < -4000, f'the shortage must be subtracted: {position}')
        on.send('setoption name DeclarationShortagePenalty value 0')
        check(abs(on.search(position)[1][1]) < 1000, f'no penalty expected: {position}')
        on.send('setoption name DeclarationShortagePenalty value 200')

    # 合法手のない局面
    on.send('position sfen 4k4/3GGG3/3GRG3/9/9/9/9/9/4K4 w - 1')
    on.send('go nodes 1000')
    check(on.wait_for('bestmove ')[-1] == 'bestmove resign', 'a mated position must resign')


if __name__ == '__main__':
    main()
