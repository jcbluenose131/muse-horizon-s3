# Muse Horizon S3 (`muse-horizon-s3`)

> **ESP32 × Meta Muse 獨立邊緣 AI 雙部曲（第一部）** — *零 PSRAM 裸機極限壓榨實戰（LilyGO T-Display-S3 改裝版）*
> *（第二部旗艦版：`muse-companion-p4` — ESP32-P4 + C6 雙晶片多模態終端，待硬體到貨後接續公開）*

[![Host CI](https://github.com/jcbluenose131/muse-horizon-s3/actions/workflows/host-ci.yml/badge.svg)](https://github.com/jcbluenose131/muse-horizon-s3/actions/workflows/host-ci.yml)
[![License: Apache-2.0](https://img.shields.io/badge/License-Apache--2.0-blue.svg)](LICENSE)

[English README](README.md) · [完整工程施作歷程 (ENGINEERING_LOG.md)](docs/ENGINEERING_LOG.md)

![T-Display-S3 320x170 目標預覽](assets/previews/s3_target_preview.png)

## 專案定位與核心突破

這是一台在 **0 B 可用 PSRAM、僅剩數十 KB 內部記憶體**的改裝礦機（`LilyGO T-Display-S3`，16 MiB Flash、320×170 ST7789 橫屏、雙實體橘鍵）上打造的 **100% 獨立自主 Meta Muse 桌面 AI 終端**——不依賴家中桌機中繼、不存放私密個資，並將繁重算力聰明轉嫁給 Meta Muse 免費雲端 VM：

1. **極限內部記憶體救活工程（`22 KB ➔ 100 KB`）**：透過快取調優、動態 Wi-Fi TX 緩衝、ROM Flash 驅動與 **互斥 `27.2 KiB` 視覺記憶體槽**，突破零 PSRAM 下 BLE 配對 OOM 瓶頸。
2. **256 色「吞吞」事件驅動動態首頁（反而多省 `6.6 KB` RAM）**：將 5 支 3D 動畫（`待機`、`醒來`、`工作`、`做東西`、`升級慶祝`）壓縮為 `140×140 @ 10 FPS` 256 色去背 RLE 資產包（`1.69 MiB`）存入閒置 `4 MiB` `files` 分區（`0xA30000`），0 膨脹主程式、依真實事件切換動畫。
3. **Muse 雲端空間／HTML 互動 App 雙軌上屏**：
   - **`horizon.canvas_rle`（HTML 視覺直投優先）**：搭配 `tools/muse_vm/html2rle.py`，讓 Muse VM 把任意 HTML Space 渲染成自訂 16 色盤 RLE 直投 320×170 螢幕，並綁定雙橘鍵點擊回傳觸發下一幀互動。
   - **`horizon.space`（原生效能退路與斷電記憶）**：僅吃 `~2.2 KB` 靜態 RAM＋NVS 記憶，原生繪製 `kpi`、`spark`、`bars`、`list` 四版面與隱私遮罩；行情支援 **TradingView Scanner（預設）＋ Yahoo / Frankfurter 自動備援**。
4. **語音優先零重工架構 ＋ `< 6 KB` 自錄個人喚醒詞（`MFCC + DTW`）**：錄音時自動釋放畫布騰出 `~73 KB` DMA RAM 給 PDM 麥克風；支援本機錄製個人專屬喚醒詞（如「吞吞」），避免與家中其他裝置的 `"Hey Muse"` 互相誤觸。
5. **現代化「實體橘鍵一鍵授權」智慧家電橋接（`horizon.bridge`）**：免硬編碼 IP，由 Muse 解析家電協議發起 `enroll`，小螢幕彈出授權卡按右上橘鍵存入 NVS 動態白名單（最多 6 台），底層硬封鎖路由器／NAS／SSH／SMB／RDP 埠口。

## 免責與授權

本專案採 Apache-2.0 開源授權，基於 Meta `muse-gadget-sdk`（固定提交 `7765e008`）開發；外部公開行情與氣象端點僅供個人研究與學習用途。
