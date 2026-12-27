# 宣言ソルバ

入玉宣言ソルバの仕様書（初稿、2026-12-25）の段階1〜5と、その後に加えた段階6の実装。やねうら王のコミット `78a977e` を土台にしている。

| 段階 | 内容 | 結果 |
|---|---|---|
| 1・2 | 基盤の確認、参照実装と正解データ | [REPORT.md](REPORT.md) |
| 3 | df-pnと置換表 | [REPORT-stage3.md](REPORT-stage3.md) |
| 4 | 3方式、下限による枝刈り、絞り込み | [REPORT-stage4.md](REPORT-stage4.md) |
| 5 | 通常エンジンとの連携、方針A/B、実戦の記録 | [REPORT-stage5.md](REPORT-stage5.md) |
| 検討 | 通常エンジンに、詰みより宣言を選ばせる試作 | [STUDY-prefer-declaration.md](STUDY-prefer-declaration.md) |
| 6 | 方針Bで、詰みより宣言を選ぶ仕組み（検討の結果を採用） | [REPORT-stage6.md](REPORT-stage6.md) |

## 対局で使う

ビルドしてできる `nyugyoku/build/nyugyoku-engine` は、対局用のUSIエンジンである。毎手番、宣言ソルバで調べ、証明できなければ、別プロセスの通常エンジン（無改造のやねうら王）に任せる。

将棋のGUIに登録し、少なくとも `NormalEngine` に通常エンジンの実行ファイルを指定する。

| 設定 | 内容 | 既定 |
|---|---|---|
| `NormalEngine` | 通常エンジンの実行ファイル | なし |
| `NormalEngineOptions` | 通常エンジンに渡す設定。`EvalDir=eval;FV_SCALE=24` のように `;` で区切る | なし |
| `Threads`、`USI_Hash` | 通常エンジンにそのまま渡す。宣言ソルバは1スレッドで動く | 4、1024 |
| `NyugyokuPolicy` | 方針。`A` は通常モードの証明を採用して詰みも受け入れ、`B` は採用せず宣言を狙い続ける。`B` は `SeekEngine` と組み合わせて使う | `A` |
| `NyugyokuMaxDepth` | 残り手数 d の上限 | 8 |
| `NyugyokuTime` | 1手あたり、ソルバに使う時間の上限（ミリ秒）。1手に使える時間の目安の半分も超えない | 3000 |
| `NyugyokuStrictPercent` | そのうち、厳格モードに割り当てる割合（%） | 70 |
| `NyugyokuHash` | ソルバの置換表（MB） | 256 |
| `NyugyokuLog` | 記録（JSON Lines）の出力先 | なし |
| `MaxMovesToDraw` | この手数で引き分けになる規定があるときの手数。0なら規定なし。通常エンジンにも渡す | 0 |
| `SeekEngine` | 方針Bで宣言を狙うエンジンの実行ファイル。空なら使わない。下の「詰みより宣言を選ぶ」を参照 | なし |
| `SeekEngineOptions` | `SeekEngine` だけに渡す設定。`NormalEngineOptions` に加えて渡す | なし |
| `NyugyokuSeekValue` | 通常エンジンの評価値がこれ以上なら、勝勢とみなして宣言を狙う。評価関数を変えたら調整する | 3000 |
| `NyugyokuSeekMargin` | 時間を指定された対局で、宣言を狙う手番に残しておく時間（ミリ秒）。秒読みがこれ以下だと、宣言を狙わない | 1200 |

- ソルバが使った時間は、通常エンジンに渡す持ち時間から差し引く。
- 通常エンジンが落ちたら、1度だけ起動し直す。それでも動かなければ、合法手を1つ返す（記録の出所は `fallback`）。
- d=8 以上では、先に宣言側の手を `camp_to_plus` に絞って探し、証明できなければ、絞らずに調べ直す。
- 先読み（ponder）はしない。

### 詰みより宣言を選ぶ

通常エンジンは詰みと宣言を区別しないので、方針Bにしただけでは、ほとんどの勝ちが詰みになる。宣言で勝たせるには、詰みより宣言を優先する設定 `PreferDeclaration` のあるやねうら王を `SeekEngine` に指定する。この設定は、ブランチ `claude/prefer-declaration` にある。

1. ブランチ `claude/prefer-declaration` のやねうら王を、通常エンジンと同じ構成（評価関数の種類とCPU）でビルドする。標準のHalfKPの評価関数なら、そのブランチの `source/` で `make normal YANEURAOU_EDITION=YANEURAOU_ENGINE_NNUE TARGET_CPU=AVX2 COMPILER=clang++`
2. `SeekEngine` に、その実行ファイルを指定する。評価関数などの設定は、`NormalEngineOptions` と同じものが自動で渡る
3. `NyugyokuPolicy` を `B` にする

通常エンジンには、無改造のやねうら王をそのまま使う。このブランチのやねうら王は、設定がオフなら無改造と同じ動きをするので、両方に同じ実行ファイルを指定してもよい。

- 通常エンジンが勝勢と見るまでは、通常エンジンの手を指す。勝勢になったら、`SeekEngine` に手を選ばせ、通常エンジンで読み直して、勝勢が保たれるときだけ指す。指せなければ、通常エンジンの手（詰みを含む）を指す。
- 秒読みだけの対局で、通常エンジンが時間を使い切ったときは、次の手番から狙い始める。
- `MaxMovesToDraw` を指定した対局では、上限が近づくと狙うのをやめて、詰みで勝ちにいく。
- `SeekEngine` を使うときは、採用しない通常モードの探索を省く。記録の `normal` は `null` になる。
- `SeekEngine` が落ちたら、次の対局の準備（`isready`）までは使わず、通常エンジンだけで指す。
- 評価関数と置換表のメモリが、`SeekEngine` の分も必要になる。

### 記録と集計

`NyugyokuLog` のファイルを渡すと、詰み勝ちの頻度などを集計する。

```bash
python3 nyugyoku/scripts/summarize.py 記録.jsonl
```

審判つきで対局させ、開始局面の一覧から記録を集めるには、次のようにする（`pip install cshogi` が必要）。`--policy B` に変え、`--starts` に `resultA/fallen.tsv` を渡すと、通常モードに落ちた局面から方針Bで指し継ぐ。`--policy none` なら、比較の基準として、宣言ソルバを使わずに指す。`--policy B --seek 実行ファイル` なら、詰みより宣言を選ぶ。

```bash
python3 nyugyoku/scripts/match.py --normal ./YaneuraOu --normal-options "EvalDir=eval;FV_SCALE=24" --starts nyugyoku/testdata/starts_natural.tsv --out resultA --policy A
```

```bash
python3 nyugyoku/scripts/summarize.py --compare resultA/games.jsonl resultB/games.jsonl
```

開始局面の一覧は、`scripts/gather_entries.py` で、手元のエンジンの自己対局からも集められる。

記録の項目:

| 項目 | 意味 |
|---|---|
| `type` | `move` は毎手番、`game` は対局ごとの記録 |
| `game`、`ply`、`sfen` | 対局の番号、何手目か、指す前の局面 |
| `entry` | 入口判定を満たしたか |
| `strict`、`normal` | 厳格・通常モードの結果。`result` は `proven`（証明）・`disproven`（反証）・`unknown`（不明）。`d`、`nodes`、`ms` は残り手数、ノード数、時間。調べていなければ `null` |
| `move`、`source` | 指した手と出所。`declare`（宣言）、`strict`、`normal`、`saved_strict`・`saved_normal`（保存した証明木）、`engine`（通常エンジン）、`seek`（`SeekEngine` が選んだ手） |
| `proof_d`、`mate` | 採用した証明の残り手数、指した手で相手の合法手がなくなったか |
| `seek` | `SeekEngine` を使った手番だけにある。`usual` は通常エンジン、`wish` は `SeekEngine`、`check` は読み直しの、それぞれの手と評価値。探索しなかったものは `null` |
| `end`（対局ごと） | 終局の種類。`declaration`（宣言勝ち）、`mate`（詰み勝ち）、`other`（その他） |
| `fell_to_normal`、`returned_to_strict`（対局ごと） | 通常モードに落ちた回数と、その後に厳格モードへ戻れた回数 |

## ビルドと検証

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
| `engine` | 段階5・6の対局用エンジンを調べる | 1分 |
| `engine-full` | 段階5・6の対局用エンジンを、全局面で調べる | 4分 |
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
| **対局用エンジン** | |
| `player.h/.cpp` | 1手ごとの判断。仕様書5章の流れ、方針A/B、証明木の保存と続行 |
| `seek.h/.cpp` | 方針Bで、詰みより宣言を選ぶ判断 |
| `entry_condition.h` | 入口判定 `EntryCondition` |
| `declaration_engine.h/.cpp` | USIエンジン。時間の配分、通常エンジンとのやり取り |
| `usi_process.h/.cpp` | 別プロセスのUSIエンジンの起動と通信（Linux・macOS・Windows） |
| `game_record.h/.cpp` | 実戦の記録（仕様書11章） |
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
| `stage5_tests.*` | 場面ごとの判断と、証明した勝ちを最後まで実現できることの検査 |
| `stage6_tests.*` | 詰みより宣言を選ぶ判断の検査 |
| `solve_command.*` | 1局面を解いて、結果・読み筋・証明木を出力する |
| `mutants.*` | テスト局面の検出力の測定と、局面の収集 |
| `random_position.*`、`test_util.h`、`solver_test_util.h`、`solver_args.h`、`command.*` | 局面のランダム生成、共通の道具、`user` コマンドの窓口 |

やねうら王の既存ファイルで変更したのは、次の3つだけ。どれも `USER_ENGINE` にだけ影響する。

- `source/Makefile`: `USER_ENGINE` のソース一覧への追加
- `source/config.h`: `USER_ENGINE` の局面ハッシュキーを128bitにする設定
- `source/engine/user-engine/user-search.cpp`: 生成するエンジンを、サンプルから対局用エンジンに差し替え

Visual Studio のプロジェクトファイル（`YaneuraOu.vcxproj`）には、まだ追加していない。

## テストデータ（`nyugyoku/testdata/`）

| ファイル | 内容 |
|---|---|
| `positions.tsv` | 全テスト局面。IDの頭文字で由来を区別する（先頭のコメントを参照） |
| `handmade.tsv` | 手作り局面。局面ごとの狙いと、探索の実行前に読みだけで決めた期待値 |
| `truth.jsonl` | 正解データ。1行1局面 |
| `deep.tsv` | 自己対局の局面のうち、d=8 で初めて証明できるもの |
| `starts_natural.tsv` | 自然な入玉の開始局面。自己対局（やねうら王、水匠5）で、どちらかの玉が初めて敵陣に入った341局面 |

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
