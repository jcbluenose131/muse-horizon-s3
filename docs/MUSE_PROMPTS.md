# Meta Muse 互動提示詞手冊（`muse-horizon-s3`）

以下提示詞可直接貼給已配對主帳號（尾碼 `0A59F0`）的 Meta Muse 實測五大核心功能。

---

## 1. HTML 互動空間視覺直投（`horizon.canvas_rle` — 優先測試）

請 Muse 用它自己的免費雲端 VM 執行倉庫內的 `tools/muse_vm/html2rle.py`（或自行用 Pillow / Playwright 產出 320×170 16 色 RLE）並投屏互動：

> 請先呼叫 `device.guide` 確認我的桌面裝置支援 `horizon.canvas_rle`。接著請用你雲端 VM 的 Python 生成一張 `320x170` 深色高對比看板（顯示今日 USD/TWD、黃金與 NVDA 摘要），轉為 16 色自訂調色盤＋4-bit RLE（單包或 `band=0..3` 分帶），透過 `horizon.canvas_rle` 推送到我的桌面裝置，並設定 `top_act="重整"`、`bot_act="下頁"`。等我按下實體橘鍵後，把收到的回傳 JSON 告訴我。

---

## 2. 原生微空間看板（`horizon.space` — 零延遲＋斷電 NVS 記憶）

### A. 全球行情 KPI ＋ 走勢折線（TradingView 預設 ＋ 自動備援）
> 請用 `horizon.space` 將以下數據寫入槽位 `slot=0`：`title="全球行情看板"`、`mode="kpi"`、`mood="work"`、`source="TradingView"`、`stale_after_s=1800`，放入 3 筆最新 `USD/TWD`、`GOLD`、`NVDA` 的即時報價與漲跌幅（`color`: 漲=1 綠、跌=3 紅），並附上 12 點近一週走勢 `spark`（0..100）。

### B. 南越禮貌越文大字櫃檯卡 / 互動清單
> 請幫我把「請問可以停在前面十字路口嗎？（南越禮貌說法）」翻譯成越南文，透過 `horizon.space` 寫入 `slot=1`、`mode="list"`、`mood="wake"`、`title="南越禮貌溝通卡"`、`source="Muse"`，並把越文原句與中文意思分列在 `items` 中。

---

## 3. 仿 Apple Home 實體鍵授權智慧家電橋接（`horizon.bridge`）

> 請透過 `horizon.bridge.enroll` 提出將我的區網智慧插座（範例 `name="客廳立燈"`、`host="192.168.1.50"`、`port=80`、`proto="http_get"`、`default_path="/relay/0?turn=toggle"`）接入桌面裝置。我會在小螢幕上按右上橘鍵授權，授權成功後請告訴我回傳結果。

*(註：路由器 `.1`、NAS `:5001`、SSH `:22`、SMB `:445`、RDP `:3389` 與 RTSP `:554` 均在韌體底層永久硬封鎖，就算誤送提案也會被直接拒絕。)*

---

## 4. 長文分頁決策（`horizon.read`）與時間表插旗（`horizon.flag`）

* **長文分頁**：`請用 horizon.read 把明天行程建議整理成約 80 字繁體中文（結論放第一句），top="提早出發"，bottom="照原計畫"，mode="manual"，等我按橘鍵後回報選擇。`
* **提醒插旗**：`請用 horizon.flag 先查 entry="list" 找空位，以裝置 now 加 120 秒設定本機視覺提醒並告訴我代號。`
