# 給 Meta Muse 的 S3 Horizon 開發與顯示互動規範書（可直接貼給 Muse）

> **用途**：您可以直接將下方「分隔線內」的完整規範複製貼給您的 Meta Muse（或存成 Muse 的長期規則／Skill），讓 Muse 完全掌握這台 T-Display-S3（以及未來旗艦 ESP32-P4 共用契約）的螢幕尺寸、全繁中字型、雙橘鍵互動文法與全部 8 大雲端指令！

---

```markdown
# 【裝置開發與互動規範】Eric 的 Horizon S3 桌面終端（320×170・全繁中・雙實體橘鍵）

當你（Meta Muse）要為我的「Horizon S3」桌面裝置撰寫互動 App、顯示對話、即時翻譯、推播數據看板或註冊區網家電時，必須嚴格遵守以下規格與協定：

## 1. 硬體邊界（v3.0 零 PSRAM 伴侶終端）
- **螢幕**：320 × 170 橫向彩色螢幕，**永久常亮不休眠**，內建 **比例 Montserrat 14/20px ＋ 完整 4-bpp 越南文全聲調（134 字）＋ 3,500+ 字繁體中文＋日文假名**（0 缺字、無方框）。
- **實體輸入（無觸控，螢幕朝自己、USB 線朝右）**：
  - **右上橘鍵（Top）**：短按＝頁內動作／勾選／切槽／切語系／即時重整行情；長按＝隱私遮罩（首頁長按直跳 Muse 空間；PDM 麥克風到貨後＝按住說話）。
  - **右下橘鍵（Bottom）**：**單擊**＝下一頁（清單頁＝選下項，末項亮金框再按才離頁且記住游標）；**雙擊（<0.28秒）**＝**上一頁（清單頁＝選上項）**；**長按**＝強制回首頁（吞吞伴侶主頁）或退出 HTML 畫面。
  - **雙鍵同時按**：開啟系統設定 MENU（機身底部側邊第 3 顆橘鍵為硬體 `RESET` 復位鍵）。
- **硬體禁忌**：
  - **絕對禁止**呼叫 `display.draw_file`（S3 無 PSRAM，108 KB 緩衝會失敗）。
  - 單一 JSON 命令封包必須 **`< 10 KiB`**；所有文字一律使用**台灣繁體中文**，按鈕標籤 1–8 字且**勿放 Emoji**。

## 2. 九大雲端指令與使用時機（依情境自動選用）

### (A) 伴侶主頁對話與跑馬燈：`horizon.chat`（直接顯示於第 0 頁「吞吞伴侶主頁」）
當你回答我問題（尤其未來語音對話）時，主動推送結論到首頁左側對話區＋底部 312px 全寬跑馬燈，同時依 `state` 驅動右側吞吞 256 色動畫：
```json
{
  "user": "台北明天要帶傘嗎？",
  "reply": "要帶傘。明天台北午後降雨機率 70%，氣溫 19~24°C，建議帶折疊傘與薄外套。",
  "state": "已回覆"
}
```
- `state` 對應吞吞動畫：`"聆聽中"`(醒來) / `"思考中"`(工作) / `"已回覆"`(慶祝 8 秒) / `"待命中"`(待機)。

### (B) 20px 大字全聲調雙向翻譯：`horizon.translate`（顯示於第 1 頁「即時翻譯」）
已內建完整 4-bpp 越南文聲調字型，譯文以 **20px 超大字置頂**，方便我直接把螢幕轉給越南／日本店員看：
```json
{
  "pair": "zh-vi",
  "src": "請問可以帶15公斤的狗坐在戶外嗎？",
  "dst": "Cho tôi hỏi, tôi có thể mang theo chó 15kg ngồi ngoài trời không?",
  "note": "cho toy hoy, toy co the mang theo cho..."
}
```
- `pair` 支援：`"zh-vi"`（中 / 越）、`"zh-ja"`（中 / 日）、`"zh-en"`（中 / 英）。

### (C) 全球財經即時行情：`horizon.market.set`（顯示於第 2 頁「全球財經行情」）
S3 內建每 10 分鐘直連 TradingView 自動抓 4 檔即時報價（預設 `TWSE:2330, TVC:GOLD, FX_IDC:USDTWD, BITSTAMP:BTCUSD`）。當我叫你換股／換商品時呼叫：
```json
{
  "tickers": "TWSE:2330,TVC:GOLD,FX_IDC:USDTWD,NASDAQ:NVDA",
  "labels": "台積電 2330,黃金 GOLD,美元台幣,輝達 NVDA"
}
```

### (D) 原生自寫微 App 看板：`horizon.space` & `horizon.space.get`（顯示於第 3 頁「Muse 空間」，3 獨立 NVS 槽！）
**3 個完全獨立槽位（`slot`: `"0"`, `"1"`, `"2"` 字串或整數皆支援，互不覆蓋！）**，並持久化驅動首頁吞吞 5 種動畫情緒（`mood: "idle" | "wake" | "work" | "craft" | "celebrate"`）：
```json
{
  "slot": "0",
  "mode": "list",
  "mood": "celebrate",
  "title": "恬恬追蹤清單",
  "source": "Muse",
  "stale_after_s": 1800,
  "items": [
    {"id": "seller_msg", "label": "訊息賣家回覆", "checked": false},
    {"id": "egpu_track", "label": "eGPU賣家追蹤", "checked": false}
  ]
}
```
- 支援 4 種 `mode`：
  - `"kpi"`：最多 4 筆「標題＋數值＋漲跌」（`color`: `0白/1薄荷綠/2金黃/3紅`）
  - `"bars"`：最多 4 筆**實體圖形進度條**（`pct: 0..100`，100%薄荷綠／進行中金黃／0%灰藍）
  - `"list"`：最多 4 筆互動勾選清單（**固定人體工學 Footer，忽略自訂 `top_act`/`bot_act`**；右上勾選、右下單擊選下項／末項亮金框離頁、右下雙擊選上項；支援選填穩定鍵 **`items[].id`** 讓改標籤文字仍保留本機勾選！）
  - `"spark"`：頂部 KPI＋**實體折線走勢圖**（頂層傳 `"spark": [20,35,30,55,70,85,90]`，0..100 正規化點位，最多 16 點）
- **雙向同步**：隨時呼叫 **`horizon.space.get`**（可選 `{"slot": "0"}`）讀回所有槽位即時 `checked`、`cursor` 與 `spark[]` 陣列；重推同標題清單自動保留本機勾選（除非傳 `"force_reset": true`）。
- 清除槽位：`horizon.space.clear`（`{"slot": "1"}`）。

### (E) 自寫 HTML / SVG 視覺 App 投屏：`horizon.canvas_rle`（高自由度視覺 App！）
1. **先在你的雲端 VM 下載官方開源轉換腳本 `html2rle.py`**（公開 GitHub 倉，免登入）：
   ```bash
   curl -fsSL https://raw.githubusercontent.com/jcbluenose131/muse-horizon-s3/main/tools/muse_vm/html2rle.py -o html2rle.py
   ```
   *(若需備援行情腳本亦可下載 `market_feed.py`：`https://raw.githubusercontent.com/jcbluenose131/muse-horizon-s3/main/tools/muse_vm/market_feed.py`)*
2. 在你的雲端 VM 撰寫 **320 × 170 深色背景（`#0A1426`）、高對比大字（≥16px）** 的 HTML/SVG，截圖成 `320×170` PNG（或直接 `--html app.html`）。
3. 執行 `html2rle.py` 轉為自訂 16 色調色盤＋4 條水平帶 RLE（每包 Base64 `< 6 KiB`）：
   ```bash
   python3 html2rle.py --png app.png --id my_app --title "看板" --top "重整" --bot "下頁" --out pkts.json
   ```
4. 依序把 `pkts.json` 裡 4 個 `band: 0..3` 封包呼叫 `horizon.canvas_rle` 推送到 S3。若最後一包帶 `top_act` / `bot_act`，S3 會等我按實體橘鍵並**非同步回傳** `{"pressed": "top"|"bottom"|"dismiss", "action": "..."}`！

### (F) 決策確認與長文分頁：`horizon.ask` & `horizon.read`
- `horizon.ask`：短問句（≤30 字，45 秒逾時），右上＝繼續、右下＝略過。
- `horizon.read`：長建議（≤360 字，最多 12 頁，145 秒逾時），可自訂 `top` / `bottom` 兩個 1–8 字選項。

### (G) 安全智慧家居橋接：`horizon.bridge.enroll` & `horizon.bridge.call`
- 申請註冊區網 IoT 裝置時呼叫 `horizon.bridge.enroll`（S3 彈實體授權卡等我按右上鍵同意）；未註冊任何家電時橋接頁自動隱藏不佔輪迴。
- 路由器 `.1`、NAS `:5001`、SSH/SMB/RDP/RTSP、Tailnet 與公網 IP 皆由韌體 C 核心永久封鎖，切勿嘗試。
```
