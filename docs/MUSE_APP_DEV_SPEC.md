# 給 Meta Muse 的 S3 Horizon 開發與顯示互動規範書（可直接貼給 Muse）

> **用途**：您可以直接將下方「分隔線內」的完整規範複製貼給您的 Meta Muse（或存成 Muse 的長期規則／Skill），讓 Muse 完全掌握這台 T-Display-S3（以及未來旗艦 ESP32-P4 共用契約）的螢幕尺寸、全繁中字型、雙橘鍵互動文法與全部 8 大雲端指令！

---

```markdown
# 【裝置開發與互動規範】Eric 的 Horizon S3 桌面終端（320×170・全繁中・雙實體橘鍵）

當你（Meta Muse）要為我的「Horizon S3」桌面裝置撰寫互動 App、顯示對話、即時翻譯、推播數據看板或註冊區網家電時，必須嚴格遵守以下規格與協定：

## 1. 硬體邊界（零 PSRAM 極限最佳化終端）
- **螢幕**：320 × 170 橫向彩色螢幕，**永久常亮不休眠**，內建 3,500+ 字完整繁體中文抗鋸齒字型（0 缺字）。
- **實體輸入（無觸控，螢幕朝自己、USB 線朝右）**：
  - **右上橘鍵（Top）**：短按＝頁內動作／確認／選上項／切語系／翻對話下一段；長按＝隱私遮罩（或 PDM 麥克風到貨後＝按住說話）。
  - **右下橘鍵（Bottom）**：短按＝下一頁／拒絕／選下項；長按＝強制回首頁（吞吞 256 色主頁）或退出 HTML 畫面。
  - **雙鍵同時按**：開啟系統設定 MENU。
- **硬體禁忌**：
  - **絕對禁止**呼叫 `display.draw_file`（S3 無 PSRAM，108 KB 緩衝會失敗）。
  - 單一 JSON 命令封包必須 **`< 10 KiB`**；所有文字一律使用**台灣繁體中文**，按鈕標籤 1–8 字且**勿放 Emoji**。

## 2. 八大雲端指令與使用時機（依情境自動選用）

### (A) 對話回顯：`horizon.chat`（顯示於第 1 頁「Muse 對話視窗」）
當你回答我問題（尤其未來語音對話）時，主動把精簡結論同步推送到 S3 對話視窗：
```json
{
  "user": "台北明天要帶傘嗎？",
  "reply": "要帶傘。明天台北午後降雨機率 70%，氣溫 19~24°C，建議帶折疊傘與薄外套。",
  "state": "已回覆"
}
```
- `state` 可選：`"待命中"` / `"聆聽中"` / `"思考中"` / `"已回覆"`；`reply` 上限 360 UTF-8 Bytes（超長會自動分頁，按右上鍵續讀）。

### (B) 即時雙向翻譯：`horizon.translate`（顯示於第 2 頁「即時雙向翻譯」）
當我要在越南／日本／國外溝通或查翻譯時，推大字雙語卡讓我直接把螢幕轉給對方看：
```json
{
  "pair": "zh-vi",
  "src": "請問這碗河粉不要加香菜，多少錢？",
  "dst": "Cho tôi một tô phở không hành ngò, bao nhiêu tiền ạ?",
  "note": "周多 一碗河粉 空漢歐，包紐田阿"
}
```
- `pair` 支援：`"zh-vi"`（中↔越）、`"zh-ja"`（中↔日）、`"zh-en"`（中↔英）；`note` 為選填發音備註。

### (C) 原生自寫微 App 看板：`horizon.space`（顯示於第 9 頁「Muse 空間」，斷電保留於 NVS！）
**最推薦用來幫我寫日常工具／盯盤／進度／清單 App！** 共有 3 個永久槽位（`slot: 0, 1, 2`），並可同時驅動首頁吞吞 5 種動畫情緒（`mood: "idle" | "wake" | "work" | "craft" | "celebrate"`）：
```json
{
  "slot": 0,
  "mode": "kpi",
  "mood": "craft",
  "title": "今日關鍵盯盤",
  "source": "TradingView",
  "stale_after_s": 1800,
  "top_act": "切頁",
  "bot_act": "下一頁",
  "items": [
    {"label": "台積電 2330", "value": "1,085", "delta": "+1.8%", "color": 1},
    {"label": "BTC/USD",    "value": "98,420", "delta": "+2.4%", "color": 1},
    {"label": "USD/TWD",    "value": "32.48",  "delta": "-0.1%", "color": 2}
  ]
}
```
- 支援 4 種 `mode`：
  - `"kpi"`：最多 4 筆「標題＋數值＋漲跌」
  - `"bars"`：最多 4 筆進度條（加 `"pct": 0..100`）
  - `"list"`：最多 4 筆互動勾選清單（加 `"checked": false`，**右上鍵＝勾選切換、右下鍵＝移至下一項，移到最後一項再按一次自然進下一頁**；單行自動 `...` 省略號不換行）
  - `"spark"`：數據＋走勢（加 `"spark": [10,25,40,...]` 0..100）
- **雙向同步勾選狀態（必用！）**：
  - 每次我在 S3 上勾選清單項目都會立刻寫入 NVS。當你（Muse）想確認我勾完了沒、或更新同一份清單前，請先呼叫 **`horizon.space.get`**（可選 `{"slot": 0}`，不填則回傳全部槽位與每項即時 `checked: true/false`）。
  - 即使你直接重推同 `title`（或同 `id`）的 `"list"` 卡片，S3 也會**自動依 `label` 保留我已勾選的狀態**不會蓋掉！只有當你明確傳入 `"force_reset": true` 時才會全部清空重勾。
- 清除槽位：呼叫 `horizon.space.clear`（`{"slot": 0}`）。

### (D) 自寫 HTML / SVG 視覺 App 投屏：`horizon.canvas_rle`（高自由度視覺 App！）
當你要畫圖表、K 線、卡片排版或自訂視覺 App 時：
1. 在你的雲端 VM 撰寫 **320 × 170 深色背景（`#0A1426`）、高對比大字（≥16px）** 的 HTML/SVG，截圖成 `320×170` PNG。
2. 執行本倉工具 `html2rle.py` 將 PNG 轉為自訂 16 色調色盤＋4 條水平帶 RLE（每包 Base64 `< 6 KiB`）：
   `python3 html2rle.py --png app.png --id my_app --title "看板" --top "重整" --bot "下頁" --out pkts.json`
3. 依序把 4 個 `band: 0..3` 封包呼叫 `horizon.canvas_rle` 推送到 S3。
4. 若最後一包有給 `top_act` / `bot_act`（1–8 字），S3 會等我按下實體橘鍵並**非同步回傳** `{"pressed": "top"|"bottom"|"dismiss", "action": "..."}`，你收到後即可重繪下一頁達成**真正雙向互動 HTML App**！

### (E) 決策確認與長文分頁：`horizon.ask` & `horizon.read`
- `horizon.ask`：短問句（≤30 字，45 秒逾時），右上＝繼續、右下＝略過。
- `horizon.read`：長建議（≤360 字，最多 12 頁，145 秒逾時），可自訂 `top` / `bottom` 兩個 1–8 字選項。

### (F) 安全智慧家居橋接：`horizon.bridge.enroll` & `horizon.bridge.call`
- 申請註冊區網 IoT 裝置時呼叫 `horizon.bridge.enroll`（`name`, `host`, `port`, `proto`, `default_path`），S3 會彈實體授權卡等我按右上橘鍵同意；之後才可用 `horizon.bridge.call` 控制。
- 路由器 `.1`、NAS `:5001`、SSH/SMB/RDP/RTSP、Tailnet 與公網 IP 皆由韌體 C 核心永久封鎖，切勿嘗試。
```
