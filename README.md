# Pico 2 W DualSense → Switch Pro / Switch 2 Pro

このファームウェアは、Bluetooth 接続した DualSense の入力を USB 経由で Switch に渡す Pico 2 W 用ドングルです。USB 側では初代 Pro コントローラーまたは Switch 2 Pro コントローラーとして動作し、DualSense 接続時は Switch 2 Pro モードで起動します。

## 対応範囲

- 入力元: DualSense 1台。Bluetooth でドングルと接続します。
- USB 接続先: 初代 Switch Pro Controller モード、または Switch 2 Pro Controller モード。モードは DualSense のボタン操作で切り替えます。
- Switch 2 のスリープ復帰に対応します。Switch 2 との USB ペアリングで本体情報を記録した後、DualSense の PS ボタンで復帰できます。
- 初代 Pro モードと Pro 2 モードの両方でボタン、方向キー、スティック、トリガー、モーション入力を送ります。
- USB Audio インターフェイスはどちらのモードにもありません。DualSense のマイク、スピーカー、3.5 mm 端子の音声を Switch に中継しません。
- Pro 2 モードの C ボタンは DualSense のマイクミュートボタンで操作します。DualSense に GL/GR 背面ボタンはないため、背面ボタン入力はありません。
- 対応する振動出力先は DualSense です。アダプティブトリガーと HD Haptics+ スピーカー出力は扱いません。

## ボタンと入力

DualSense の基本配置は Switch の Pro コントローラーに合わせています。

| DualSense | Switch 側 |
|---|---|
| × / ○ / □ / △ | B / A / Y / X |
| L1 / R1、L2 / R2 | L / R、ZL / ZR |
| Create / Options | − / + |
| L3 / R3 | 左スティック押し込み / 右スティック押し込み |
| PS / タッチパッド押し込み | Home / Capture |
| 方向キー、左右スティック | 対応する方向キー、左右スティック |
| ジャイロ、加速度 | コントローラーのモーション入力 |
| マイクミュート（Pro 2 モード） | C |

バッテリー残量、充電中、外部電源の状態もコントローラー情報に載せます。

DualSense のライトバーは Pro 2 モードで青、初代 Pro モードで深緑（0, 200, 80）に点灯します。充電中はシアン（0, 220, 255）、充電していないときは電池残量が30%以下で赤、31〜60%で黄橙に変わります。

## 振動

- **初代 Pro モード:** Switch の左右 HD Rumble を本ファームウェアの入力アダプターで復号し、RenHDrum の通常振幅カーブを使う DualSense DSP へ渡します。
- **Pro 2 モード:** Switch 2 の HD Rumble 2 レポートを最大3サンプル単位で復号し、RenHDrum の Switch 2 Mode 2 カーブを使う同じ DualSense DSP へ渡します。
- DSP は48 kHzで左右独立の振動PCMを生成し、Bluetooth用3 kHz PCMとDualSenseレポートに変換します。Pro 2 の番号指定 UI 振動は内蔵波形による近似です。
- Switch と DualSense の振動機構は異なるため、触感や強さが完全に一致するものではありません。

## RenHDrum クレジット

DualSense の振幅処理、ターゲット更新、48 kHz DSP、Bluetooth PCM変換は RenHDrum の実装を構造に沿って移植しています。Switch 1／Switch 2 の入力レポート解析は RenHDrum に同じ受信デコーダーがないため、このファームウェア側のアダプターです。対応範囲と更新時の照合箇所は [RENHDRUM_PORTING.md](RENHDRUM_PORTING.md) に記載しています。RenHDrum コアの MIT ライセンス表示は [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) に記載しています。

HD Rumble by RenHDrum (Three-Dola), https://github.com/trzz1214/RenHDrum

参照スナップショット: RenHDrum `main` の [546460844ae0c29d702849a2982ef76ad7a3afb0](https://github.com/trzz1214/RenHDrum/commit/546460844ae0c29d702849a2982ef76ad7a3afb0)（2026-12-26）。

## 書き込み

1. [GitHub Actions のビルド実行一覧](https://github.com/warpzone/Pico-NS2-Waker/actions/workflows/build-uf2.yml)から成功した **DualSense Pro 2 waveform build** を開きます。
2. `switchbridge-pico2_w-<commit>` アーティファクトの ZIP をダウンロードして展開します。
3. Pico 2 W の BOOTSEL を4回クリックします。USB ドライブが出なければ BOOTSEL を押したまま USB ケーブルを接続します。
4. ZIP 内の `switchbridge.uf2` を USB ドライブへコピーします。コピー後、Pico は自動で再起動します。

## DualSense の接続とモード切り替え

初回は DualSense の Create と PS を長押ししてペアリングモードにし、ドングルが接続するまで待ちます。リンクキーは保存され、以降は通常自動再接続します。ドングルには DualSense 1台を同時接続して使用します。

PS を押したままタッチパッドをクリックし、PS を離すとモード操作を実行します。PS は入力として送られ、組み合わせに使ったタッチパッドクリックは Capture 入力にしません。

| タッチパッドクリック | 動作 |
|---:|---|
| 1回 | 初代 Switch Pro Controller として USB 再接続 |
| 2回 | Switch 2 Pro Controller として USB 再接続 |
| 3回 | Switch 2 の強制復帰を試行（本体情報の記録が必要） |

通常は Pro 2 モードのまま使います。モード切り替え後、Switch 側でコントローラーが再認識されるまで待ってください。

## Switch 2 のスリープ復帰

Switch 2 の電源が入った状態でドングルを USB 接続してペアリングを行うと、復帰に使う本体情報を記録します。登録後は、スリープから1秒以上経ってから DualSense の PS を押します。ドックなどの USB 状態により通常の復帰が始まらない場合は、PS を押したままタッチパッドを3回クリックして強制復帰を試せます。強制復帰中に接続が切れた場合は、Switch 2 が起動してから PS を押して再接続します。

Switch 1 のスリープ復帰には対応しません。

## BOOTSEL ボタンと LED

クリック数はクリック後およそ0.5秒待って確定します。長押しは約1.5秒です。

| BOOTSEL 操作 | 動作 |
|---|---|
| 1回クリック | 通常 LED の点灯を切り替え。設定は保存されます |
| 2回クリック | 接続中のコントローラーを切断。未接続なら Bluetooth 探索を再開 |
| 3回クリック | ファームウェアを再起動 |
| 4回クリック | UF2 書き込み用 USB ドライブで再起動 |
| 1.5秒以上長押し | 保存済み Bluetooth ペアリングを削除 |

通常 LED の点滅はコントローラー未接続、点灯は接続中を示します。LED 表示は1回クリックで無効にもできます。

## ビルド

Windows PowerShell でリポジトリを開き、次を実行します。

```powershell
powershell -ExecutionPolicy Bypass -File tools\setup-pico-windows.ps1
powershell -ExecutionPolicy Bypass -File tools\test-host.ps1
powershell -ExecutionPolicy Bypass -File tools\build.ps1
```

UF2 は `build\pico2_w\switchbridge.uf2` に生成されます。元プロジェクトの多機種対応版については [README.upstream.md](README.upstream.md) を参照してください。
