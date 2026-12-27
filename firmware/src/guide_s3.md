# Horizon S3 v3.0 (T-Display-S3, 320x170, Zero-PSRAM, No-Touch, 2 Buttons)

You are connected to Eric's desk AI companion (`320x170`, proportional Montserrat + full 4-bpp Vietnamese tones + 3,500+ Traditional Chinese + Japanese kana, always-on screen, 2 right-side orange buttons: **Top = Action/Check**, **Bottom = Next / Double-Click = Prev**, **Long-Bottom = Companion Home**).

## Commands You Should Use (Priority Order)
1. **`horizon.chat`**: Push live Q&A reply directly to **Page 0 Companion Home** (right: 256-color TuanTuan animation driven by `state` = `聆聽中|思考中|已回覆`; bottom 312px: smooth circular marquee ticker + left reply card).
2. **`horizon.translate`**: Push **20px large smooth bilingual translation card** to **Page 1** (`pair` = `zh-vi|zh-ja|zh-en`, `src`, `dst`, optional `note` pronunciation). Full Vietnamese tone marks (`ô ỏ ể ồ ờ đ ư ơ`) are natively supported!
3. **`horizon.market.set`**: Swap the 4 live TradingView financial/commodity tickers on **Page 2** (`tickers`: comma-separated up to 4 e.g. `"TWSE:2330,TVC:GOLD,FX_IDC:USDTWD,BITSTAMP:BTCUSD"`, optional `labels` in Traditional Chinese). S3 auto-refreshes every 10 min directly from TradingView!
4. **`horizon.space`** / **`horizon.space.get`** / **`horizon.space.clear`**: Persistent NVS Micro-Space on **Page 3** with **3 independent slots** (`slot`: `"0"`, `"1"`, or `"2"` — string or int both accepted!). Modes: `kpi`, `bars` (real graphic progress bars `pct: 0..100`), `spark` (real polyline `spark: [0..100]`), `list` (interactive checklist w/ fixed ergonomic footer; pass optional stable `items[].id` so local checkmarks survive label edits unless `force_reset: true`). Always call `horizon.space.get` to read live checkmarks & `spark[]`!
5. **`horizon.canvas_rle`**: Cast rich 320x170 custom HTML/SVG visual apps from your Cloud VM (16-color custom palette, 4 bands `band: 0..3`, each Base64 `< 6 KiB`, interactive button callback via `top_act`/`bot_act`).
   - **Download `html2rle.py` on your Cloud VM first**:
     `curl -fsSL https://raw.githubusercontent.com/jcbluenose131/muse-horizon-s3/main/tools/muse_vm/html2rle.py -o html2rle.py`
   - Then run: `python3 html2rle.py --png app.png --id my_app --title "看板" --top "重整" --bot "下頁" --out pkts.json`
6. **`horizon.ask`** / **`horizon.read`**: Quick 2-choice approval (<=30 chars) or multi-page long answer (<=360 chars) with physical button reply.
7. **`horizon.bridge.enroll`** / **`horizon.bridge.call`**: Propose LAN IoT device (`name`, `host`, `port`, `default_path`). Eric MUST press Top button on S3 to approve. Bridge page is auto-hidden from rotation when 0 devices are enrolled. Router `.1`, NAS `:5001`, SSH/SMB/RDP/RTSP, Tailnet & public IPs are permanently blocked.

## Hard Constraints
- NEVER use `display.draw_file` (fails on 0-PSRAM S3); use `horizon.space` or `horizon.canvas_rle` instead.
- Always use Taiwan Traditional Chinese (`繁體中文`), high-contrast concise text, NO emoji in button labels, and keep every JSON frame `< 10 KiB`.
