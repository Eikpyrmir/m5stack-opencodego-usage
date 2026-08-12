# M5Stack OpenCode Usage Monitor

M5Stack Basic (ESP32) 用の OpenCode API 利用量モニターです。ローリング / 週間 / 月間の利用量パーセントを横棒グラフとリセットまでの残り時間で表示します。

## 画面表示

3 段構成 (320x240):

```
ローリング利用量  82%     ← バー色: 緑 <70% / 黄 70-89% / 赤 ≥90%
[████████████████]
リセットまで 5時間30分
週間利用量   2%
[███]
リセットまで 4日12時間
月間利用量   0%
[ ]
リセットまで 2日3時間
```

- 最下行にステータス表示 (更新 OK / エラー内容)
- ボタン A で手動更新
- スプライト描画でちらつき防止

## 必要なもの

- M5Stack Basic (ESP32, 4MB flash)
- [arduino-cli](https://arduino.github.io/arduino-cli/) (1.5.1 で動作確認)
- OpenCode API キー (`OPENCODE_API_KEY`)

## セットアップ

```bash
# 1. ESP32 コアを追加・インストール
arduino-cli config add board_manager.additional_urls https://espressif.github.io/arduino-esp32/package_esp32_index.json
arduino-cli core update-index
arduino-cli core install esp32:esp32

# 2. ライブラリ
arduino-cli lib install M5Unified M5GFX ArduinoJson

# 3. 設定 (WiFi / APIキー / 更新間隔) を記入
#    opencode_usage/data/config.json を編集してから:
powershell -ExecutionPolicy Bypass -File scripts/flash-littlefs.ps1 -Port COM13

# 4. ビルド & 書き込み
arduino-cli compile opencode_usage
arduino-cli upload -p COM13 opencode_usage
```

## 設定ファイル (`opencode_usage/data/config.json`)

```json
{
  "ssid": "WiFiのSSID",
  "password": "WiFiのパスワード",
  "api_key": "OpenCodeのAPIキー",
  "interval_s": 300
}
```

- 設定は LittleFS に保存され、`scripts/flash-littlefs.ps1` で焼き込みます (パーティション `no_ota` の SPIFFS 領域 `0x210000` に書き込み)
- 更新間隔は秒単位 (既定 300 = 5分)
- **APIキーが含まれるため、config.json をリポジトリにコミットしないでください**
- config.json が無い・壊れている場合は、シリアルモニタからの設定入力フォールバックが動作します

## トラブルシューティング

- **画面が真っ黒**: 起動ログの `[dbg] draw mode=` を確認。`1` なら 8bpp スプライト (RAM 制約による正常なフォールバック)
- **`arduino-cli board list` が `Unknown`**: M5Stack は USB ブリッジ (CP210x) しか見えないため正常。FQBN は `opencode_usage/sketch.yaml` で手動設定済み
- **シリアルに `ets Jun 8 2016` が無限出力**: リセット時に GPIO0 が Low のまま (ダウンロードモード)。`esptool run` で復帰
- **起動時の brownout リセット**: USB 給電の電圧降下対策として、ファームウェア側で検出器を無効化済み

## ライセンス

MIT — [LICENSE](LICENSE)
