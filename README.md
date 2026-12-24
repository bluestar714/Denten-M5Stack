# でんてん (Denten)

電車と天気を表示しておく、M5Stack 用の小さな掲示板です。最寄駅の次の電車が「あと何分」かと、自宅周辺の天気・気温を常に表示します。

| 時刻表モード | リアルタイムモード |
|---|---|
| ![時刻表モード](docs/timetable.png) | ![リアルタイムモード](docs/live.png) |

(画面はサンプルです。電車の内容は架空のものです)

- 次の電車4本を、残り分数つきで表示。ボタンで最大3駅を切り替え
- 平日/土休日ダイヤを祝日も含めて自動判定
- [公共交通オープンデータセンター](https://www.odpt.org/)(ODPT)のトークンがあれば、列車ごとの遅れと運行情報も表示(実データでの動作は未確認)
- 通信できないときやトークンの期限後は、手入力の時刻表に自動で切り替え

## 必要なもの

- M5Stack Basic / Gray / Fire
- 2.4GHz の Wi-Fi
- [PlatformIO](https://platformio.org/)

## 使い方

```sh
mkdir -p data && cp -R examples/. data/  # 設定の見本をコピー
```

1. `data/config.json` に Wi-Fi と、天気を表示する場所の座標を書く
2. `data/stations.json` に駅と路線を書く(最大3駅)
3. `data/tt/*.txt` に時刻表を入力する
4. M5Stack を USB でつないで書き込む

```sh
pio run -t upload      # プログラム
pio run -t uploadfs    # data/ の設定と時刻表(変更したらこれだけ再実行)
```

左・中・右のボタンで駅を切り替え、どれかを長押しすると情報画面(エラー・出典)を表示します。

`data/` には Wi-Fi パスワードや最寄駅が入るため、git の管理対象外です。

## 時刻表の書式

```
dest: 大船            # 行き先を省略した電車の既定の行き先
[weekday]
5: 02 14 25/快速・蒲田 # 5:02 大船行、5:14 大船行、5:25 快速・蒲田行
0: 10                 # 0〜3時は前日の深夜として扱う
[holiday]             # 土曜・休日ダイヤ
5: 11
```

時刻表のデータは同梱していません。ダイヤ改正のたびに更新が必要です。
1つの時刻表に複数の路線をまとめた場合、残りの路線の `timetable` は空文字にします。

祝日は自動判定。年末年始など土休日ダイヤで動く日は `data/stations.json` の `holidayScheduleDates` で指定。

## データの切り替え

| 状態 | 表示 |
|---|---|
| `odpt.token` が空 | 手入力の時刻表 |
| トークンあり・`odpt.until` 当日まで | ODPT の時刻表 + 列車ごとの遅れ + 運行情報 |
| 上記で取得に失敗 | 時刻表が未取得の路線は手入力の時刻表。遅れだけ取れない場合は遅れなしで表示 |
| `odpt.until` の翌日以降 | 取得済みの ODPT データを消し、手入力の時刻表 |

トークンを `data/config.json` の `odpt.token` に書き、次を実行:

```sh
python3 tools/check_odpt.py   # 路線・駅・方面 ID が実データと合うか確認
pio run -t uploadfs
```

`examples/stations.json` の ODPT の ID は推定値です。必ず上のスクリプトで確認してください。

JR東日本のデータは「公共交通オープンデータチャレンジ2026」限定です。利用条件は[ライセンス](https://developer.odpt.org/challenge_license)を確認してください。

トークンと Wi-Fi パスワードは本体のフラッシュに平文で保存されます。譲渡・廃棄の前に `pio run -t erase` で消去してください。

## 開発

```sh
pio test -e native                                          # ロジックのテスト
pio run -e sim && mkdir -p out && .pio/build/sim/program out  # 画面を PNG に描画
```

## 出典

公共交通事業者により提供されたデータを元にしていますが、正確性・完全性は保証されません。表示内容を事業者へ問い合わせないでください。

- 天気: [Open-Meteo.com](https://open-meteo.com/) (CC BY 4.0)
- 鉄道: 公共交通オープンデータセンター(「公共交通オープンデータチャレンジ2026」限定データ。期間は 2027-03-12 まで)
