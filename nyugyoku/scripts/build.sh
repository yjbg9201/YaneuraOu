#!/bin/bash
# 検証コマンド入りの USER_ENGINE をビルドする。生成物は nyugyoku/build/ に置き、source/ は汚さない。
# 環境変数 TARGET_CPU(既定 AVX2) と COMPILER(既定 clang++) で変更できる。
set -eu
cd "$(dirname "$0")/../../source"
out=../nyugyoku/build
mkdir -p "$out"
if make -j"$(nproc)" normal YANEURAOU_EDITION=USER_ENGINE TARGET_CPU="${TARGET_CPU:-AVX2}" \
    COMPILER="${COMPILER:-clang++}" PYTHON="${PYTHON:-python3}" \
    OBJDIR="$out/obj" TARGET="$out/nyugyoku-engine" > "$out/build.log" 2>&1
then echo "OK nyugyoku/build/nyugyoku-engine"
else grep -E "error|Error" "$out/build.log" | head -20; echo "ERROR ビルド失敗。詳細は nyugyoku/build/build.log"; exit 1
fi
