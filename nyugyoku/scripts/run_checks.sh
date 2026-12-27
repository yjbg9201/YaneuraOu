#!/bin/bash
# 段階1～6の検証をまとめて実行する。先に build.sh でビルドしておくこと。(所要時間は4コアでの目安)
#   run_checks.sh        段階1と段階2。d=0,2 まで(1分ほど)
#   run_checks.sh solver 段階3・4のソルバ。一部の局面で調べる(1分ほど)
#   run_checks.sh solver-full  段階3・4のソルバを、全局面・全方式で調べる(15分ほど)
#   run_checks.sh engine 段階5・6の対局用エンジン(1分ほど)
#   run_checks.sh engine-full  段階5・6の対局用エンジンを、全局面で調べる(4分ほど)
#   run_checks.sh deep   保存済みの正解データと同じ条件で d=4,6 も計算し直し、完全に一致するかを調べる(30分ほど)
#   run_checks.sh power  テスト局面が、わざと入れた誤りを検出できるかを測る(30秒ほど)
#   run_checks.sh measure  REPORT-stage4.md の性能の表を測り直す(25分ほど。ほかの処理を止めて実行する)
set -u
cd "$(dirname "$0")/.."
engine=build/nyugyoku-engine
data=testdata
[ -x "$engine" ] || { echo "ERROR 先に scripts/build.sh を実行する"; exit 1; }
log=build/checks.log
run() { printf 'user %s\n' "$@" quit | sed 's/^user quit$/quit/' | "./$engine" | grep -v '^UserEngine' | tee -a "$log"; }
: > "$log"

case "${1:-quick}" in
quick)
    echo "--- 段階1"
    run declaration "declaration_random n=400000" perft "crosscheck in=$data/positions.tsv playouts=2 plies=60"
    echo "--- 段階2"
    run "handmade in=$data/handmade.tsv" repetition "symmetry in=$data/positions.tsv" \
        "truth in=$data/positions.tsv out=build/truth_check.jsonl"
    python3 scripts/compare_truth.py "$data/truth.jsonl" build/truth_check.jsonl | tee -a "$log"
    ;;
deep)
    run "truth in=$data/positions.tsv out=build/truth_check.jsonl d4_nodes=1000000000 d4_independent_nodes=2000000 d6_nodes=20000000 d6_independent_nodes=200000"
    python3 scripts/compare_truth.py "$data/truth.jsonl" build/truth_check.jsonl | tee -a "$log"
    ;;
power)
    run "mutants in=$data/positions.tsv ids=HF d4_nodes=1000000"
    ;;
solver)
    echo "--- 段階3"
    run table proof_check limits \
        "dfpn in=$data/truth.jsonl method=dfpn step=4 order=cold" \
        "dfpn in=$data/truth.jsonl method=dfpn+ step=4 offset=1 order=warm" \
        "dfpn in=$data/truth.jsonl method=dfwpn step=4 offset=2 order=reverse" \
        "dfpn_conditions in=$data/truth.jsonl step=16"
    echo "--- 段階4"
    run "shortage in=$data/positions.tsv" "options in=$data/truth.jsonl step=32" \
        "filters in=$data/truth.jsonl ids=HF step=2 ref_nodes=1000000 independent_nodes=10000"
    ;;
solver-full)
    echo "--- 段階3"
    run table proof_check limits
    for method in dfpn dfpn+ dfwpn dfwpn+; do
        run "dfpn in=$data/truth.jsonl method=$method dmax=6 d6_nodes=2000000 order=cold" \
            "dfpn_conditions in=$data/truth.jsonl method=$method step=4"
    done
    run "dfpn in=$data/truth.jsonl order=warm" "dfpn in=$data/truth.jsonl order=reverse"
    echo "--- 段階4"
    run "shortage in=$data/positions.tsv n=1000000" "options in=$data/truth.jsonl step=1" \
        "options in=$data/truth.jsonl step=8 dmax=6" "filters in=$data/truth.jsonl step=1 independent_nodes=20000"
    ;;
engine)
    run seek "flow in=$data/truth.jsonl deep=$data/deep.tsv step=8" \
        "playout in=$data/truth.jsonl deep=$data/deep.tsv ids=M step=1 repeats=1 paths=1"
    python3 scripts/test_engine.py --engine "$engine" | tee -a "$log"
    ;;
engine-full)
    run seek "flow in=$data/truth.jsonl deep=$data/deep.tsv step=1" \
        "playout in=$data/truth.jsonl deep=$data/deep.tsv step=1 repeats=2 paths=1"
    python3 scripts/test_engine.py --engine "$engine" | tee -a "$log"
    ;;
measure)
    in="in=$data/positions.tsv"
    run "compare $in compare=one ids=HMSR d=6 nodes=2000000" \
        "compare $in compare=steps method=dfpn d=6 nodes=2000000 step=4" \
        "compare $in compare=methods d=8 shortest=1 nodes=5000000 mobility=0" \
        "compare $in compare=methods d=8 shortest=1 nodes=5000000" \
        "compare $in compare=methods d=8 shortest=1 nodes=20000000 step=16" \
        "compare $in compare=steps d=8 shortest=1 nodes=5000000 step=16 offset=4" \
        "compare $in compare=filters ids=S d=2 nodes=0" "compare $in compare=filters ids=S d=4 nodes=0" \
        "compare $in compare=filters ids=S d=6 nodes=20000000" \
        "compare $in compare=filters ids=S d=8 shortest=1 nodes=5000000" \
        "depth $in ids=S dmax=8 ms=10000" "depth $in ids=S step=8 dmax=10 ms=10000"
    ;;
*)
    echo "使い方: run_checks.sh [quick|solver|solver-full|engine|engine-full|deep|power|measure]"; exit 1
    ;;
esac

if grep -qE '^(FAIL|ERROR)' "$log"; then echo "=== 不合格あり"; exit 1; fi
echo "=== すべて合格"
