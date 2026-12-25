# 宣言ソルバ（段階1〜段階4）

入玉宣言ソルバの仕様書（初稿、2026-12-25）のうち、段階1（基盤の確認）、段階2（参照実装と正解データ）、段階3（df-pnと置換表）、段階4（3方式、下限による枝刈り、絞り込み）の実装。
結果は [REPORT.md](REPORT.md)（段階1・2）、[REPORT-stage3.md](REPORT-stage3.md)、[REPORT-stage4.md](REPORT-stage4.md) にまとめた。やねうら王のコミット `78a977e` を土台にしている。

## 使い方

必要なもの: clang++（または g++）、make、Python 3。確認した環境は Ubuntu 24.04、clang 18。

```bash
nyugyoku/scripts/build.sh
```

```bash
nyugyoku/scripts/run_checks.sh
```

`run_checks.sh` は段階1と段階2の検証をまとめて実行し（4コアで1分ほど）、最後に「すべて合格」または「不合格あり」を出力する。
引数で、ほかの検証も選べる。

| 引数 | 内容 | 目安 |
|---|---|---|
| なし | 段階1・2。d=0,2 まで | 1分 |
| `solver` | 段階3・4のソルバを、一部の局面で調べる | 1分 |
| `solver-full` | 段階3・4のソルバを、全局面・全方式で調べる | 15分 |
| `deep` | 参照実装で d=4,6 の正解データを計算し直す | 30分 |
| `power` | テスト局面の検出力を測る | 30秒 |
| `measure` | 段階4の性能の表を測り直す。ほかの処理を止めて実行する | 25分 |

1局面を解くには、次のようにする。厳格モード、通常モードの順に最小の残り手数を求め、証明できれば読み筋を出して、証明木を独立した検査器にかける。
`d` は残り手数の上限、`ms` は1モードあたりの制限時間（ミリ秒）。

```bash
echo 'user solve d=6 ms=10000 R3R2BB/G2SGSSGG/4K4/4p4/9/pppp1pppp/2nn1nn2/ll2s2ll/4k4 b 9p 1' | nyugyoku/build/nyugyoku-engine
```

`by=reference` を付けると、ソルバの代わりに参照実装（単純な全幅探索）で解く。コマンドの一覧は、エンジンを起動して `user help` と入力すると出る。

ソルバの設定は、次の引数で変えられる。どの設定でも、確定した結果は変わらない。ただし、絞り込みを使ったときの反証は、その絞り込みの中だけのものである。

| 引数 | 内容 | 既定 |
|---|---|---|
| `method` | 方式。`dfpn`、`dfpn+`、`dfwpn`、`dfwpn+`（後の2つの組み合わせ） | `dfwpn` |
| `filter` | 宣言側の候補手の絞り込み。`none`、`camp_to`、`camp_to_plus` | `none` |
| `bound` | 下限による枝刈り（厳格モードだけに働く） | `1` |
| `direct` | 残り2手の直接探索 | `1` |
| `mobility` | 未展開ノードの初期値に手の数を使う | `1` |
| `ordering` | 不足分による手の順序付け | `1` |
| `weights` | 不足分の重み。枚数、点数、玉の段数の順 | `1,1,1` |

第三者ライブラリとの照合だけは、追加のパッケージが必要になる。

```bash
pip install cshogi python-shogi
```

```bash
python3 nyugyoku/scripts/crosscheck_thirdparty.py nyugyoku/testdata/truth.jsonl
```

## 構成

実装は、仕様書13章のとおり `source/engine/user-engine/` の下に置いた。

| ファイル（`source/engine/user-engine/nyugyoku/`） | 役割 |
|---|---|
| **ソルバ本体** | |
| `dfpn.h/.cpp` | 探索の本体と設定（`SolverOptions`）。3方式、下限による枝刈り、絞り込み、証明木の取り出し |
| `transposition.h/.cpp` | 専用の置換表。仕様書8章の流用規則 |
| `declaration_rule.h` | `DeclarationRule` と27点法。判定は `DeclarationWin()`。不足分と下限もここで計算する |
| `proposition.h` | モード、3値の結果、絞り込みの種類、証明木の型 |
| **検証** | |
| `ref_shogi.h/.cpp` | 検証専用の将棋の実装。**やねうら王のヘッダーを一切読み込まない** |
| `ref_search.h/.cpp` | 参照実装（独立版）。`ref_shogi` の上だけで動く単純な全幅探索 |
| `position_search.h/.cpp` | 参照実装（Position版）。手生成と局面更新はやねうら王、宣言条件は3章を独立に書いたもの |
| `proof_check.h/.cpp` | 証明木の検査器。`ref_shogi` の上だけで動く |
| `stage1_tests.*` | perft、独立実装との照合、宣言条件の単体テスト |
| `stage2_truth.*` | 手作り局面・千日手・反転の検査と、正解データの作成 |
| `stage3_tests.*` | 置換表・検査器・上限の単体テスト、正解データとの照合、誤りが出やすい状況の検査 |
| `stage4_tests.*` | 下限の根拠、設定の全組み合わせ、絞り込みの検査 |
| `stage4_compare.*` | 設定ごとの性能比較と、制限時間ごとに届く深さの測定 |
| `solve_command.*` | 1局面を解いて、結果・読み筋・証明木を出力する |
| `mutants.*` | テスト局面の検出力の測定と、局面の収集 |
| `random_position.*`、`test_util.h`、`solver_test_util.h`、`solver_args.h`、`command.*` | 局面のランダム生成、共通の道具、`user` コマンドの窓口 |

やねうら王の既存ファイルで変更したのは、次の3つだけ。どれも `USER_ENGINE` にだけ影響する。

- `source/Makefile`: `USER_ENGINE` のソース一覧への追加
- `source/config.h`: `USER_ENGINE` の局面ハッシュキーを128bitにする設定
- `source/engine/user-engine/user-search.cpp`: `user` コマンドの呼び出し先

Visual Studio のプロジェクトファイル（`YaneuraOu.vcxproj`）には、まだ追加していない。

## テストデータ（`nyugyoku/testdata/`）

| ファイル | 内容 |
|---|---|
| `positions.tsv` | 全テスト局面。IDの頭文字で由来を区別する（先頭のコメントを参照） |
| `handmade.tsv` | 手作り局面。局面ごとの狙いと、探索の実行前に読みだけで決めた期待値 |
| `truth.jsonl` | 正解データ。1行1局面 |

`truth.jsonl` の項目:

| 項目 | 意味 |
|---|---|
| `id`、`sfen` | 局面。手番側が宣言側 |
| `in_check`、`pieces`、`points` | 宣言側が王手されているか、敵陣の枚数、点数 |
| `legal_moves`、`perft2` | 合法手の数、2手先までの局面数 |
| `strict`、`normal` | 厳格モード、通常モードの結果 |
| 　`d0`、`d2`、`d4`、`d6` | その残り手数での結果。`proven`（証明）、`disproven`（反証）、`unknown`（不明） |
| 　`d2_moves` | d=2 で証明につながる初手のすべて。今すぐ宣言できる局面では空 |
| 　`d4_nodes`、`d6_nodes` | Position版が訪れたノード数 |
| 　`d4_confirmed`、`d6_confirmed` | 独立版でも同じ結果を確かめたか。`false` は、独立版がノード数の上限で打ち切ったことを示す |

d=0 と d=2 は、全局面を両方の参照実装で確かめてある。`unknown` は d=6 で上限（2,000万ノード）を超えたものだけで、反証ではない。

絞り込みありの正解は、ファイルには持たない。`user filters` が、検査のたびに参照実装で計算する。

## テスト局面の作り方

自己対局から集めた局面は、次の手順で作った。自己対局は時間で区切るため、同じ局面集は再現されない。成果物は `positions.tsv` のほうである。

1. 無改造のやねうら王を `YANEURAOU_ENGINE_MATERIAL` でビルドする
2. `scripts/selfplay.py` で、玉が敵陣に入った局面を集める（2回目以降は `--seeds` で宣言に近い局面から指し継ぐ）
3. `user truth` で結果を求め、`scripts/select_positions.py` で結果の種類が偏らないように選ぶ
