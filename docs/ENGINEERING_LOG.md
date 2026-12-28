# Engineering Log — `muse-horizon-s3`

Chronological, evidence-first engineering ledger recording every milestone, memory measurement, hardware pitfall, and verification result.
Strict honesty rule: `Measured on Hardware` values are separated from `Host Tested` and `Estimated` values.

---

## Baseline (Pre-M1, Imported from Codex `#224` & `#225` Hardware Verification)

- **Date**: 2026-12-26 ~ 2026-12-27
- **Target Board**: Repurposed NerdMiner V2 (`LilyGO T-Display-S3`, ESP32-S3 rev 0.2, 16 MiB Flash, ST7789 320×170 8-bit i8080 LCD, dual orange physical buttons `GPIO14` top-right & `GPIO0` bottom-right).
- **Upstream Base**: `meta/muse-gadget-sdk` commit `7765e008f105eab11b27c8b041e99f8701c60d64` + `ESP-IDF v6.0.3`.
- **Critical Hardware Discovery (Zero-PSRAM Reality)**:
  - Although standard T-Display-S3 specs advertise 8 MiB Octal PSRAM, hardware probing on this miner board proved **Octal PSRAM fails init and Quad PSRAM yields 0 usable bytes**.
  - Full 16 MiB factory backup was dual-read (`16,777,216 B`, SHA-256 verified) and full restore `verify-flash` succeeded before feature development.
- **Internal RAM Optimization Breakthrough (`22.6 KiB` -> `100.3 KiB` -> `46.2 KiB` with live canvas)**:
  - Initial linked build left only `22,680 B` free internal RAM, causing BLE `provision` to fail with `no memory`.
  - Tuning S3 I/D caches (`16 KB` each), enabling dynamic Wi-Fi TX buffers, ROM SPI flash driver, and shrinking LVGL DMA strip lines raised pre-canvas free internal RAM to **`100,320 B`**, allowing live BLE pairing (`0A59F0`) to succeed cleanly.
  - With the live `320×170` 4-bit `I4` Horizon canvas (`27,264 B`) active and 3-city Open-Meteo weather synced (borrowing canvas RAM during the single HTTPS fetch), steady-state linked telemetry measured:
    - Binary (`ota_0` app @ `0x20000`): `3,018,752 B` (26% free in 4 MiB slot)
    - Steady-state free internal RAM: **`46,192 B`** (`CLOCK 1`, `WX 111`, `link Online`)
    - Verified live cloud-to-device roundtrip on `horizon.ask` (top button return + 45s expiry).
- **Golden Flashing Rule Established**: Once paired, NEVER wipe or overwrite `nvs` (`0x11000`); update application slot `0x20000` (and independent asset slot `0xA30000`) ONLY.

---

## M1 — Public Repository, CI & Formal Engineering Governance (2026-12-27)

- **Owner**: Antigravity (taking over `#225` while `#226` ESP32-P4 flagship awaits hardware delivery).
- **Actions**:
  - Initialized clean-room public repository `jcbluenose131/muse-horizon-s3` with Apache-2.0 license, strict `.gitignore`, `tools/secret_audit.py`, and `.github/workflows/host-ci.yml`.
  - Verified TuanTuan (`吞吞`) 5-animation MP4 compression benchmark:
    - `140×140 @ 10 FPS`, 256-color palette + white-key RLE = **`1,731.0 KiB` (`1.69 MiB`)** across 250 frames — fits effortlessly in the unused **`4,096 KiB` `files` partition (`0xA30000`)** with **`0 B`** added to `ota_0` and **`-6.6 KiB`** RAM delta (using a `20.6 KiB` `I8` buffer mutually exclusive with the `27.2 KiB` `I4` canvas).
  - Established 6 GitHub Milestones (`M1`–`M6`) and tracked Issues with dual-sync to Matrix `handoff_task_225.md`.

---

## M2–M5 — Full Feature Implementation, Host ASan/UBSan & Live Hardware Bring-Up (2026-12-27)

### 1. M2 — TuanTuan (`吞吞`) 256-Color Default Home Screen (`files` @ `0xA30000`)
- **Asset Pipeline (`tools/pack_tuantuan.py`)**:
  - Converted 5 TuanTuan MP4 animations (`idle / wake / work / craft / celebrate`) into a halo-free 256-color RLE pack using 2-ring flood-fill white-background removal + dark `#0A1426` premultiplied feathering.
  - **Measured Artifact**: `assets/tuantuan/tuantuan_pack.bin` = **`1,697,912 B` (`1,658.1 KiB` / `1.62 MiB`)**, 250 frames (`140×140 @ 10 FPS`), `CRC32 = 0x0ee4ecf8`, 100% lossless round-trip verified.
  - **Storage Protection**: Patched `main/owner_data.c` so `files` (`0xA30000`, `4 MiB`) is NOT wiped if its first 4 bytes equal `TTAN_MAGIC (0x4E415454u)`.
- **Zero-PSRAM RAM Discipline (`tuantuan_player.{h,c}` + `horizon_v2_rt.c`)**:
  - `20,624 B` LVGL `I8` canvas (`1024 B` palette + `19,600 B` pixels) is strictly mutually exclusive with the `27,264 B` `I4` Horizon canvas (`hv2_tt_home_hide()` always frees before I4 allocation or HTTPS weather fetch).
  - Left side renders Traditional Chinese clock (`lv_font_montserrat_28` + `hv2_caption_font()`), 3-city weather, and real Pomodoro/Muse status; right side streams 256-color TuanTuan directly from flash (`0 B` added to `ota_0`). Original Horizon sunrise clock is preserved on Page 1.

### 2. M3 — HTML Space Visual Casting (`horizon.canvas_rle`) + Native Micro-Space (`horizon.space`)
- **HTML Visual Casting FIRST (`canvas_rle.{h,c}` + `tools/muse_vm/html2rle.py`)**:
  - Offloads HTML/CSS/SVG rendering to Meta Muse's Cloud VM (`html2rle.py`), quantizing to a per-frame 16-color RGB24 palette + 4-bit RLE (`band=-1` inline or `band=0..3` horizontal bands, each Base64 payload `< 6 KiB` well under the `12 KiB` Noise frame cap).
  - Reuses the existing `27,200 B` `I4` framebuffer (`0 B` extra heap) and supports bidirectional physical button callbacks (`top_act` / `bot_act` -> async `noise_ctrl_send_command_result`).
- **Native Micro-Space (`space_engine.{h,c}` + `tools/muse_vm/market_feed.py`)**:
  - 3 NVS-persisted slots (`~2.2 KiB` static RAM), 4 layouts (`kpi` / `spark` / `bars` / `list`), Privacy Cover toggle, staleness indicator (`超過時效`), plus pluggable TradingView Scanner + Frankfurter FX helper for the user's own Muse VM.

### 3. M4 — Voice-First Zero-Rework (`voice_router.h`) + Personal Wake-Word (`ww_dtw.{h,c}`)
- `voice_router.h` ensures visual buffers (`I8` or `I4`) yield immediately (`+20~27 KiB` DMA RAM) when voice capture or local bridge HTTP starts.
- `ww_dtw.{h,c}` implements an ultra-lightweight 8-band Goertzel + Sakoe-Chiba DTW personal wake-word matcher (`sizeof(ww_dtw_t) = 1,628 B`, `< 2 KiB` RAM) so the user can record a custom wake word (e.g., "吞吞") once the PDM mic arrives without colliding with a future ESP32-P4 `"Hey Muse"` device.

### 4. M5 — Apple-Home-Style Hardware-Consent Smart Home Bridge (`bridge_allowlist.{h,c}`)
- Zero hardcoded LAN IPs in firmware. Muse proposes a local LAN IoT device via `horizon.bridge.enroll` -> S3 pops a physical consent overlay -> top-right orange button writes to the 6-slot NVS allowlist (`sizeof(bridge_store_t) = 572 B`).
- C core permanently blocks router `.1`, NAS `:5001`, SSH `:22`, SMB `:445`, RDP `:3389`, RTSP `:554`, OpenClaw/Matrix ports, loopback (`127.x`), Tailnet (`100.64.0.0/10`), public IPs, and path traversal / CRLF injection.

### 5. Host Verification (`Host Tested`, ASan + UBSan + Secret Audit)
- `bash tools/run_host_tests.sh` -> **ALL PASSED (0 warnings, 0 leaks, 0 UB)**:
  - `booktest`: PASS (360-char reading / paging / choices)
  - `test_tuantuan_rle`: PASS (real `tuantuan_pack.bin` `1,697,912 B` 5-state streaming decode + CRC32 + bounds)
  - `test_space_and_rle`: PASS (full + 4-band RLE, malformed guard, 3-slot Space, privacy, stale)
  - `test_ww_dtw`: PASS (`match_dist=14 <= 24`, `other_dist=48 > 24`, `RAM=1,628 B`)
  - `test_bridge_security`: PASS (denylist + path-guard + physical consent + allowlist, `RAM=572 B`)
  - `tools/muse_vm/html2rle.py`: PASS (`4` band packets, Base64 lengths `[4388, 5028, 4560, 3544]`)
  - `tools/secret_audit.py --strict`: PASS (`0 tokens, 0 credentials, 0 forbidden files`)

### 6. ESP-IDF v6.0.3 Build Pitfalls Resolved & Live Hardware Telemetry (`Measured on Hardware`, `COM4`)
- **Build Pitfall #1 (`-Werror=stringop-truncation`)**: Replaced raw `strncpy` calls in `horizon_v2_rt.c` with NUL-safe `str_copy_z()` (`snprintf`).
- **Build Pitfall #2 (`undefined reference to noise_ctrl_session_live_of` + 64-bit ABI)**: `noise_ctrl_session_live_of()` is `static inline` in `main/noise_control.h` and `noise_ctrl_session_generation_t` is **`uint64_t`** (NOT `uint32_t`). Including `noise_control.h` directly fixed both the link error and potential Xtensa 64-bit generation truncation on async command replies.
- **Measured Live Firmware Image (`build-muse-tds3-pdm`, `CONFIG_MUSE_TDS3_PDM` disabled)**:
  - Signed `muse-gadget.bin`: **`3,018,752 B` (`0x2e1000`, `28%` free in `4 MiB` `ota_0`)**
  - SHA-256: `04323705b025e48add3c457e5e58db8d9d372498ad6c02d5d6a77e328e8c7eb`
  - Flashed ONLY `0xA30000` (`tuantuan_pack.bin`, MD5 verified) and `0x20000` (`muse-gadget.bin`, MD5 verified) on `COM4` (`NVS @ 0x11000` untouched).
- **Verified PDM Mic Candidate Image (`build-225-pdm`, `CONFIG_MUSE_TDS3_PDM=y`, NOT flashed pending hardware)**:
  - Signed `muse-gadget.bin`: **`3,018,752 B` (`0x2e1000`, `28%` free in `4 MiB` `ota_0`)**
  - SHA-256: `52316260cda7a728369ffaedadce82465a6d183c339faae32cf93d60b56d8b64`
- **Measured Live Boot Telemetry (`COM4`, 2026-12-27)**:
  - `t=1.7s`: `hv2: TUANTUAN PACK OK: 140x140 @ 10fps (1697912 B, CRC=0ee4ecf8)`
  - `t=3.3s`: `link.noise_ctrl: sent link.register (4181 bytes)` -> `status=200`
  - `t=3.7s`: `link.app: OTA image validated (control WS up)`
  - `t=8.1s`: `link.noise_ctrl: link.register acked; tunnel may open` (all 5 new commands registered with Meta Muse VM)
  - `t=9.7s..12.3s`: TuanTuan home cleanly yielded RAM (`dma=37K/31K`) for 3-city weather (`HTTP 200 ERR 0`, `HORIZON WEATHER 3`), then restored cleanly:
    - **`hv2: TUANTUAN HOME 1 FREE=45412 LARGEST=15360`**
  - `t=16.6s`: Serial verification commands passed (`HV2 WW_DTW count=0 thresh=24 pdm=0 ram=1628`, `HV2 BRIDGE count=0`, `HV2 TT STATE 1 VALID 1`)
  - `t=16s..27s`: Steady-state heartbeats (`setup=done wifi=up ws=up ble=off int=44K/15K dma=36-37K/15K psram=0K`), **0 panics, 0 WDT resets, 0 memory drift**.
- **Pending Hardware (`blocked-hardware`)**:
  - PDM mic wiring & live voice capture (`Issue #9`) remains pending physical PDM mic delivery and 4-wire continuity verification.
  - 24-hour stability soak & `v1.0.0` release tag (`Issue #10`) remains open for user's live Muse cloud round-trip tests and 24h run.

---

## Live Hardware Post-Flash Hotfix — `Cache error` + Heap Fragmentation + Anti-MENU Hijack (2026-12-27)

Caught immediately during live desk visual inspection on `COM4` (`30:ed:a0:0a:59:f0`):
1. **Root Cause #1 (`Core 1 panic: Cache error`)**: Streaming `tuantuan_pack.bin` via `esp_partition_read()` disabled SPI Flash cache while Core 1 i8080 LCD DMA / LVGL flush was active, triggering a Cache error panic and safe-mode fallback.
   - **Fix**: Switched to one-shot hardware DROM **`esp_partition_mmap()`** (`TUANTUAN MMAP OK: 1697912 B mapped to DROM (0 cache-disable)`). All animation reads are now cache-coherent `memcpy()` with zero cache disable.
2. **Root Cause #2 (`15 KiB` Heap Fragmentation after TLS Handshake)**: Even with **`67 KiB`** total free internal RAM, `noise_ctrl` TLS fragmented the heap so the largest contiguous block was `15–16 KiB` — blocking both a single `20.6 KiB` TuanTuan `I8` canvas and a single `27.2 KiB` `I4` canvas, leaving the screen on `"Muse / 已連線"`.
   - **Fix (2-Strip Split Buffers)**: Split TuanTuan `140×140` into two seamless `140×70` `I8` canvases (**`10,824 B` / `10.5 KiB` each** via `ttan_decode_current_split`) and split Horizon `320×170` into two seamless `320×85` `I4` canvases (**`13,664 B` / `13.3 KiB` each** via `desk.h` `fb_bot` + `crle_apply_packet_split`). Both now allocate 100% reliably even under `14–15 KiB` fragmentation.
3. **Root Cause #3 (`Auto-sleep: 2 min` & Accidental Blue `MENU` Hijack)**: Default 2-minute auto-sleep blanked the USB desk clock, and a single bottom-right orange button press while `live_cover == false` fell through to Meta's `menu_button()`, opening the blue Settings `MENU` (which hides TuanTuan).
   - **Fix**: Added 30s `muse_state_poke()` keep-awake on active Horizon desktop, immediate `muse_state_set_asleep(false)` on any button press, `lv_obj_move_foreground()` Z-order guarantee, and gated Settings `MENU` behind pressing **both orange buttons together**.
4. **Measured Live Verification (`COM4`, 2026-12-27)**:
   - Live image (`0x20000` only, NVS untouched): `3,018,752 B` (28% free), SHA-256 `f50ff14f2a8944669a643aa8e6814d0dd1e1535348d6e8d973a66ab09bc76d1f`.
   - PDM candidate (`build-225-pdm`, NOT flashed): `3,018,752 B`, SHA-256 `26d62722f85d392a5d1617d0fa44b518f02496b0ae2aca8d7ec86daeb9646246`.
   - Live boot log: `TUANTUAN MMAP OK` ➔ `TUANTUAN PACK OK` ➔ `TUANTUAN HOME 1` ➔ `TUANTUAN PAL+FRAME OK anim=1 -> anim=0` ➔ `OTA image validated` ➔ `link.register acked` ➔ `HORIZON WEATHER 3` ➔ `TUANTUAN HOME 1 FREE=43860 LARGEST=14336` ➔ `TUANTUAN PAL+FRAME OK anim=0 frame=29` ➔ steady `int=43K/14K dma=35K/14K`, **0 panics**.
5. **Local CodeGraph & Cross-Platform Governance**:
   - Added `.codegraph/` to `.gitignore` and initialized local-only CodeGraph index (`46 files, 519 nodes, 1,075 edges`) for zero-token-waste AST navigation across C/Python modules.
   - Synced `docs/HARDWARE_GUIDE.md` with 2-strip architecture and dual-button Settings `MENU` gate.

---

## v2.3 UX, Full-CJK LVGL (Chat / Translate / Space / Bridge) & Charger-Power Wi-Fi Overhaul (2026-12-27)

Caught during Eric's 6-photo live UI review & external wall-charger test:
1. **Root Cause #1 (Missing CJK Glyphs: `請 Muse 間` / `未電` / `長按上鍵除`)**: `hv2_i4_label()` relied on `desk.h`'s ~200-glyph static bitmap font subset, silently dropping any unbaked Traditional Chinese character.
   - **Fix**: Rewrote `Muse 空間` (Page 9) & `智慧家電安全橋接` (Page 10) AND added dedicated **Muse 對話視窗** (`horizon.chat`, Page 1) & **即時雙向翻譯** (`horizon.translate`, Page 2) as native LVGL screens using `hv2_caption_font()` (full 3,500+ CJK font — 0 missing glyphs, +27 KiB extra free RAM).
2. **Root Cause #2 (Bloated Legacy Static Pages)**: Removed `出門清單`, `等待回覆/到貨`, `Muse A/B/C/D`, duplicate world clock, and static Vietnamese card while preserving **Stopwatch (`精準碼表`, Page 7)** -> streamlined to **11 purposeful desk pages**.
3. **Root Cause #3 (Always-On Screen & Wall-Charger `WIFI_NAP_MS` Kill)**: `muse_input.c` checks `muse_console_host()` (USB data host) — on a pure wall charger with no PC host, it assumed battery mode, entered `s_cpu_low`, and turned Wi-Fi OFF via `WIFI_NAP_MS`. Furthermore, 20 dBm TX bursts on thin wall-charger cables can droop the 3.3V LDO.
   - **Fix**: Patched `muse_input.c:sleep_refused()` -> `return true;` (true 24/7 always-on screen + Wi-Fi never naps on wall chargers) and capped Wi-Fi TX power at `17 dBm` (`esp_wifi_set_max_tx_power(68)`) in `wifi_mgr.c`.
4. **Meta Muse App Development & Interaction Contract**: Authored full ready-to-paste contract in `docs/MUSE_APP_DEV_SPEC.md` and embedded compact version in `firmware/src/guide_s3.md` (`device.guide`), covering all 8 Home Link commands, 320×170 display rules, 2-button grammar, and `html2rle.py` bidirectional HTML apps (shared baseline for flagship ESP32-P4 `#226`).

---

## v2.4 Zero-Fragmentation 5-Strip I4 / 4-Strip TTAN + Instant SNTP/HTTPS-Date Sync + Live 11/11 Automated Hardware Self-Test (2026-12-27)

Caught immediately during Eric's v2.3 desk check (only 6 screens visible + stuck on `等待網路校時`):
1. **Root Cause #1 (Pages 3..8 Dropped Silently to `"Muse / 已連線"` — Only 6 Screens Visible)**:
   - Even after splitting the I4 canvas into 2× `13.3 KiB` strips, post-TLS internal heap (`65 KiB` free, largest single block `15 KiB`) only had **one** contiguous `15 KiB` block; allocating the second `13.3 KiB` strip failed (`NULL`) and returned `false` on Pages 3..8!
   - **Fix (Universal `<= 5.8 KiB` Strip Budget)**: Split Horizon I4 (`320×170`) into **5 horizontal strips (`320×34` = `5,504 B` / `5.37 KiB` each)** via `desk.h` `fb_s[5]` + `crle_apply_packet_strips()`, and split TuanTuan I8 (`140×140`) into **4 horizontal strips (`140×35` = `5,924 B` / `5.78 KiB` each)** via `ttan_decode_current_strips()`. Every visual allocation in the entire firmware is now `<= 5.8 KiB`, eliminating fragmentation failures 100%.
2. **Root Cause #2 (`等待網路校時` Deadlock)**:
   - In linked mode (`live.inc`), nothing called `esp_netif_sntp_init()`, AND `wx225()` was gated on `time(NULL) > 1700000000` — creating a Catch-22 where neither NTP nor Open-Meteo weather ever ran!
   - **Fix**: Start `esp_netif_sntp_init("time.google.com")` immediately once Wi-Fi connects (`ensure_sntp_started()`), AND remove the clock gate on `wx225()` while parsing the HTTPS `Date:` header (`settimeofday()` fallback if UDP 123 is ever blocked) + fast 12s retry if `count == 0`.
3. **Automated 11-Page Hardware Self-Test (`>hv2.page=0..10`, `>hv2.status`, `>chat.demo`, `>tr.demo`)**:
   - Added serial console inspection commands + automated `flash_and_verify_11pages.py` harness so every build is machine-verified across **all 11/11 pages + SNTP clock + 3-city weather + CJK demos + round-trip heap returns** BEFORE user handoff.
4. **Measured Live Hardware Verification (`COM4`, 2026-12-27, 0 Panics)**:
   - Live image (`0x20000` only, NVS untouched): `3,018,752 B` (28% free), SHA-256 `2d8beaa3211b18aff7158db332c4a6aec7fa2ff539d1554e40d7a7a58efa9b8d`.
   - PDM candidate (`build-225-pdm`, NOT flashed): `3,018,752 B` (28% free), SHA-256 `7c21c8227e28cd6856e9f54d6b93511869f02f08e70b893bdbe6748da6d0b878`.
   - Boot telemetry: `HORIZON SNTP 1` in **`1.0s`** (`synced=1`), `HORIZON WEATHER 3 T=32,12,7` (Ho Chi Minh / Taipei / Tokyo), `link.register acked` (`5,016 B`), `OTA image validated`.
   - Live 11/11 Page Walkthrough (`0 -> 1..10 -> 0 -> 3 -> 7 -> 0 -> chat.demo -> tr.demo -> clear_demo -> 0`):
     - **11/11 pages rendered (`missing=[]`)**, `clock=1`, `wx=3`, `0` panics, `0` alloc failures!
     - `Page 00 (TT 4-strip)`: `free=40,396 B`, `largest=19,456 B`
     - `Pages 01/02/09/10 (Full-CJK LVGL)`: `free=65,868–66,016 B`, `largest=31,744 B`
     - `Pages 03..08 (5-strip I4)`: `free=38,460–38,584 B`, `largest=14,848 B` (`01/11`..`11/11` page counters aligned!)

---

## v2.5 List Mode Interaction Overhaul, Proportional Latin+CJK Font & Bidirectional `horizon.space.get` (2026-12-27)

Caught during Eric's live Muse-pushed checklist test (`恬恬追蹤清單` photo review):
1. **Proportional Latin (`lv_font_montserrat_14`) + Full-CJK Fallback (`hv2_caption_font`)**:
   - Replaced chunky 16px fixed-width `lv_font_unscii_16` Latin base with proportional `lv_font_montserrat_14` -> fallback to `caption_font()` (3,500+ CJK + Vietnamese accented Latin).
   - Latin words (`Messenger`, `eGPU`, `TradingView`) now take half the width, AND built-in `LV_SYMBOL_OK` renders a crisp vector checkmark (`✓`) — eliminating both missing-glyph `∩` boxes (`▶` / `✓`) and TuanTuan Home left-column overlap.
2. **Complete 2-Button Checklist Ergonomics (`SPACE_MODE_LIST`)**:
   - **Bottom-right short press (`hv2_space_handle_bottom_short`)**: Advances cursor row-by-row (`0 -> 1 -> ... -> N-1`); pressing once more on the last item resets cursor to `0` and naturally exits to Page 10! (`kpi`/`bars`/`spark` modes are NOT intercepted and exit immediately on bottom short press.)
   - **Top-right short/long press**: Short toggles `[✓]` / `[  ]` and persists to NVS immediately; long toggles Privacy Cover.
   - **4 Dedicated Single-Line Ellipsis Rows (`LV_LABEL_LONG_MODE_DOTS`)**: Selected row gets `#1E4D7B` highlight pill + `>` prefix; long labels truncate cleanly with `...` without wrapping or shifting indent.
   - **Split Left/Right Unclippable Footer**: Left-aligned `右上:勾選/遮罩` (no full-width brackets) + right-aligned dynamic `右下:下一項` (non-last item) vs `右下:下一頁` (last item).
3. **Bidirectional Check-State Sync (`horizon.space.get` + Smart Upsert Merge)**:
   - Added `horizon.space.get` Home Link read command so Meta Muse can inspect live locally toggled `checked` states & cursor across all 3 slots.
   - Upgraded `space_upsert_ex()` so re-pushing a checklist with matching `title` (or `id`) automatically preserves locally checked items by `label` (unless `"force_reset": true`), verified by ASan/UBSan host tests.
   - Updated `docs/MUSE_APP_DEV_SPEC.md` and `firmware/src/guide_s3.md`.
4. **Signed Binaries**:
   - Live (`build-muse-tds3-pdm`, `0x20000` only): `3,018,752 B` (28% free), SHA-256 `bf26a226a1104508425150ef008c8bcc7c4178592aafe6f5d4a45a4a1bac400d`.
   - PDM Mic Candidate (`build-225-pdm`): `3,018,752 B` (28% free), SHA-256 `2b880dbc716194590084c0076e653f8405dbbd7ce72ba7c74d83ee71980d69bb`.

---

## v3.0 Full FW-01..FW-14 Overhaul — Companion Marquee Home, 4-bpp Vietnamese 20px, Autonomous TradingView & 3-Slot Fix (2026-12-27)

Resolved all 14 items from Eric & Meta Muse's joint field-challenge audit (`Horizon_S3_韌體改進清單.md`, `FW-01`..`FW-14`) plus `html2rle.py` VM discovery:
1. **FW-01 / FW-02 / FW-03 (Navigation Ergonomics)**:
   - Added **global bottom-right double-click (`<= 280 ms`) = Previous Page** (and **Previous Item** inside `SPACE_MODE_LIST`).
   - Persisted list `cursor` across page exits (no more reset to item 0) + added **gold border (`#FFBE61`) exit warning** on the last list item.
   - Dynamically hides Page 10 (`智慧家電橋接`) from the rotation whenever `hv2_bridge_count() == 0` -> streamlined **10-page rotation** with the top 4 pages adjacent (`00 Home+Chat -> 01 Translate -> 02 Market -> 03 Space`).
2. **FW-04 / FW-06 / FW-07 / FW-08 (Space Engine v2 + Critical 3-Slot String Fix)**:
   - Root cause of **FW-08**: `noise_control.cpp` declared `slot` as string, so the gateway sent `"slot":"1"`, while `horizon_v2_rt.c` only checked `cJSON_IsNumber()` and fell back to `0`! Added universal `json_int()` / `json_u32()` / `json_bool()` accepting both JSON strings and numbers across all commands.
   - Root cause of **FW-06**: `space_item_t.label[25]` only held 8 Chinese UTF-8 characters before truncating prior to LVGL. Upgraded to `SPC2` (`label[64]`, `title[56]`, optional stable `id[17]` for **FW-04**) with automatic one-time `SPC1 -> SPC2` NVS migration (zero user data loss!).
3. **FW-05 / FW-14 (Unified Companion Home + Persistent TuanTuan Mood + Circular Marquee Chat)**:
   - Redesigned Page 0: Right `140×140` 256-color TuanTuan persistently reflects active Space `mood` / `horizon.chat` state (`聆聽中`/`工作中`/`創作中`/`慶祝中`); Left shows compact `YYYY/MM/DD 32C 43%` + big clock + live Muse card; Full-width `308 px` bottom bar runs smooth LVGL `LV_LABEL_LONG_MODE_SCROLL_CIRCULAR` marquee for Muse replies!
4. **FW-09 / FW-10 (Real Graphic Progress Bars & Sparkline Polyline)**:
   - Added real LVGL `lv_bar` progress bars per row in `bars` mode and real LVGL `lv_line` glowing sparkline polyline in `spark` mode + `spark[]` array readback in `horizon.space.get`.
5. **FW-11 (Autonomous Live TradingView Financial Page — Page 02)**:
   - Added background `mkt225()` HTTPS POST to `scanner.tradingview.com/global/scan` (269 B JSON) every 10 min + on-demand Top-Right refresh, displaying 4 live symbols (`TWSE:2330`, `TVC:GOLD`, `FX_IDC:USDTWD`, `BITSTAMP:BTCUSD`) with honest `TV HH:MM` timestamp & stale warning + `horizon.market.set` command to swap tickers via Muse!
6. **FW-12 / FW-13 (Full 4-bpp Vietnamese Tone Marks + 20px Large Translate View — Page 01)**:
   - Compiled `muse_font_vi_14.c` & `muse_font_vi_20.c` (134 Vietnamese accented letters, 4-bpp smooth Montserrat) into `hv2_caption_font()` and `hv2_translate_big_font()` (20px large translated target text on top, smaller pronunciation/source below; zero missing tone boxes, zero `↔` boxes!).
7. **Muse Cloud VM Discovery (`html2rle.py`)**:
   - Embedded direct GitHub raw download command (`https://raw.githubusercontent.com/jcbluenose131/muse-horizon-s3/main/tools/muse_vm/html2rle.py`) into both `firmware/src/guide_s3.md` and `docs/MUSE_APP_DEV_SPEC.md`.
8. **Measured Live Hardware Verification (`COM4`, 2026-12-27, 0 Panics)**:
   - Live (`build-muse-tds3-pdm`, `0x20000` only): `3,084,288 B` (**26% free**), SHA-256 `372f9685ff3faed05657bfdaf1a51f42898f2eec517ee388b2efa5d4cb533292`.
   - PDM Mic Candidate (`build-225-pdm`): `3,084,288 B` (**26% free**), SHA-256 `b800bcd0141a54975cb9cb363a6386925a8246159a8141916618bc7593dab681`.
   - Live `COM4` report: `0 Panics`, `TuanTuan 4-Strip PASS (MOOD=2)`, `Muse Cloud WS PASS`, `SNTP synced=1`, `3-City Weather wx=3`, `TradingView Market PASS`, **`FW-08/09/10 3-Slot PASS (slot 0+1+2 & spark[] verified + v1->v2 NVS migrated)`**, `All Pages 11/11 rendered`.

---

## v3.1 Zero-Missing-Glyph Audit, Bulletproof Global 2-Button State Machine & Live Market Refresh Feedback (2026-12-27)

Caught during Eric's v3.0 photo & tactile button check:
1. **Missing-Glyph Font Audit (`0` Missing Glyphs Across 245 Non-ASCII Chars)**:
   - Programmatically audited every non-ASCII codepoint in `horizon_v2_rt.c` against compiled `lv_font_montserrat_14` + `muse_font_vi_14` + `muse_font_cjk_noto_tc_16`.
   - Caught the only 2 missing glyphs (`·` `0xB7` causing `胡志明市 [] 工作中` and `°` `0xB0`); replaced with crisp ASCII `|` and `C` -> audit confirmed **`MISSING: []`**.
2. **Unified, Conflict-Free Global 2-Button State Machine (`h225_panel_keys`)**:
   - **Root cause of broken double-click**: v3.0 used a `280 ms` release-to-release timer that fired Single-Click *while the 2nd press was still held down*, eating the double-click and causing forward loops.
   - **Fix**: Single-click flush (`340 ms`) now pauses whenever `s_bot_down == true`; 2nd press-down within `420 ms` fires **Double-Click (`Prev Page` / `List Prev Item`) IMMEDIATELY on press-down** and swallows the 2nd release; holding Bottom-Right `>= 600 ms` fires **Instant Home (`Page 0`) while still held** (never sacrificed!).
   - Added **Top-Right Double-Click (`<= 400 ms`) on Page 3 (`Muse Space`)** to switch among active Slots `0/1/2` even when Slot 0 is a checklist (zero conflict with Top-Short checkmark or Top-Long privacy cover!).
3. **Guaranteed TradingView Manual Refresh (`hv2_market_key` + `TV HH:MM:SS`)**:
   - Root cause: `hv2_market_wants_fetch()` cleared `s_mkt_force_fetch` before checking heap, gave no `"更新中..."` visual cue, and displayed only `HH:MM`.
   - Fix: Peek-then-dispatch (`hv2_market_mark_dispatched()`), immediate `"更新中..."` / `"TradingView 重整中..."` feedback, lowered heap threshold to `46 KiB`, and upgraded timestamp to **`TV HH:MM:SS`** (with seconds).
4. **Measured Live Hardware Verification (`COM4`, 2026-12-27, 0 Panics)**:
   - Live (`build-muse-tds3-pdm`, `0x20000` only): `3,084,288 B` (26% free), SHA-256 `b5d2daf3107dbef4b1d8507ba8bafa5a6f649f2c73ad86bdf7817905ec04957d`.
   - PDM Mic Candidate (`build-225-pdm`): `3,084,288 B` (26% free), SHA-256 `9e0824ca12324b9059fefa3274d84d5de99d2573048a7a8a30323943f594a025`.
   - Live `COM4` verified: **`HORIZON MARKET MANUAL REFRESH -> HTTP 200 OK 4/4 seq=2` in `1.3s`**, `0 Panics`, `11/11 pages PASS`, `3-Slot + spark[] PASS`, user's `恬恬追蹤清單` + `cursor=3` + checkmarks preserved intact.

---

## v3.2 Overnight Soak Fix — Offline-Resilient Companion Mode (Survives Meta Cloud VM `HTTP 502` Hibernation, 2026-12-28)

Caught during Eric's first overnight soak test (Home screen disappeared and reverted to Meta's disconnected screen overnight):
1. **Root Cause (Live `COM4` No-Reset Capture)**:
   - Hardware, Wi-Fi (`wifi=up`), SNTP (`synced=1`), RAM (`135 KiB free`), and all 3 NVS Space slots were 100% healthy.
   - Meta's Cloud VM (`hatch.metaaivm.com`, `vm_id=51b66ce2-...`) hibernated overnight and rejected WebSocket upgrades with **`E link.noise_ctrl: upgrade rejected: status 502`**.
   - Both `muse_ui.c:5180` and `muse_input.c:2396` gated Horizon strictly on `muse_link_state() == MUSE_LINK_ONLINE` — immediately tearing down TuanTuan, Clock, Weather, TradingView, all 3 NVS Spaces, and both orange buttons whenever Meta's Cloud VM hiccupped or slept!
2. **Fix (`hv2_paired_run` Offline-Resilient Companion Mode)**:
   - Updated `muse_ui.c` and `muse_input.c` to keep the full Horizon Companion UI & both orange buttons 100% active across `MUSE_LINK_ONLINE`, `MUSE_LINK_CONNECTING`, and `MUSE_LINK_OFFLINE` (preserving Meta's native screens for `BOOT` / `UNPAIRED` / `PAIRING` / `CONFIRM` / `ERROR` / `MENU` / voice captions).
   - Exported `hv2_muse_is_online()` so Companion Home Page 0 shows a calm, honest status badge: `| 工作中` (online), `| 雲端休眠中` (gold, Wi-Fi OK while Meta VM is `502`/reconnecting in background), or `| 離線待命` (amber, Wi-Fi offline).
3. **Measured Live Hardware Verification During Active `HTTP 502` (`COM4`, 2026-12-28, 0 Panics)**:
   - Live (`build-muse-tds3-pdm`, `0x20000` only): `3,084,288 B` (26% free), SHA-256 `562a556171f84b2e8e936f9d1ba796bf113d0ecb62e387bc4ebd406a91801cf4`.
   - PDM Mic Candidate (`build-225-pdm`): `3,084,288 B` (26% free), SHA-256 `cd9e012e80cb44fe4836cd68f570d8262f5ea8981812a66323f9f0ba4d94258f`.
   - Live `COM4` report *while `hatch.metaaivm.com` was actively returning `status 502`*: `0 Panics`, `TuanTuan 4-Strip PASS`, `SNTP synced=1`, `3-City Weather wx=3`, `TradingView Boot PASS`, `Market Manual Refresh PASS (seq=2 in 1.3s)`, `All 3 User NVS Spaces INTACT`, `All 11/11 pages rendered`.

---

## v3.3 Zero-PSRAM Noise In-Place Fix — Eliminated `session buffer alloc failed` & Fake-Online Split-Brain (2026-12-28)

Caught immediately after Eric woke Meta's Cloud VM (`502 -> 101`) and observed *"Muse reports device offline while S3 desktop looks online"*:
1. **Two Interlocking Root Causes (Live `COM4` Capture)**:
   - **`E link.noise_ctrl: session buffer alloc failed` (+ `int=24K/7K min=2K`)**: On Zero-PSRAM `CONFIG_MUSE_BOARD_TDS3_PDM`, `main/noise_control.cpp` had `INBOUND_IN_PLACE = 0` and tried to dynamically allocate three `17 KiB` blocks (`rx_buf`, `tf_scratch`, `sr_scratch`) + `7K + 6K + 6K` = **`70 KiB`** on every WebSocket upgrade. With `v3.2` keeping TuanTuan's 4 strips (`23 KiB`) alive during boot/reconnect, `session buffer alloc` failed repeatedly, and even when it squeaked through during a market yield, internal RAM dropped to **`24K/7K (min=2K)`**, starving `link.register` / `cJSON`!
   - **False-Online Badge Split-Brain**: `announce_session_up()` set `MUSE_LINK_ONLINE` on `ws_connected` *before* `link.register` was acknowledged (`s_register_acked`), so the S3 badge could show `工作中` even when Meta's VM had not registered the device.
   - **Bonus Finding on Overnight VM Wake**: Live boot trace confirmed our board ALREADY calls `POST https://api.muse.ai/vm/wake` 14 ms after `HTTP 502`, but Meta's backend currently returns `HTTP 401` on `/vm/wake` for community device tokens (while accepting the same token with `HTTP 200` on `/fetch_vms`), logging `the API refused to wake the VM; opening the Muse app wakes it`.
2. **Fix (`integrate_v2.py` -> `main/noise_control.cpp` + `components/muse/muse_ui.c`)**:
   - Added `CONFIG_MUSE_BOARD_TDS3_PDM` to upstream Zero-PSRAM **`INBOUND_IN_PLACE 1`** + **`SR_SCRATCH (4 * 1024)`** + boot-time **`keep_session_buffers()`**: pre-reserves all 5 Noise buffers (`40 KiB` total instead of `70 KiB`, saving **`+30 KiB`** internal RAM) ONCE at `noise_ctrl_init()` before heap fragmentation.
   - Exported `noise_ctrl_is_registered()` (`return s_connected && s_register_acked;`) and gated `hv2_muse_is_online()` on `muse_link_state() == MUSE_LINK_ONLINE && noise_ctrl_is_registered()`.
3. **Measured Live Hardware Verification (`COM4`, 2026-12-28, 0 Panics)**:
   - Live (`build-muse-tds3-pdm`, `0x20000` only): `3,084,288 B` (26% free), SHA-256 `e867ad044add3a5b6f39e94500c86143b30cc3de71c581f200dd7d620a951a00`.
   - PDM Mic Candidate (`build-225-pdm`): `3,084,288 B` (26% free), SHA-256 `f00d24de849d406bbe73f4437b946ca33af9805282f2497ed8d4873d076b1c0c`.
   - **Before vs. After on Live `COM4` while `ws=up` + TuanTuan Active**:
     - `link.register`: **0 `session buffer alloc failed`**; `sent link.register (5683 B)` at `5.0s` -> **`link.register acked; tunnel may open`** at `9.4s` on the 1st attempt!
     - Steady-state free internal RAM (`ws=up` + TuanTuan): **`25K/7K (min=2K)` -> `65K/31K (min=34K)`** (**+40 KiB free**, **4.4× largest contiguous block**, **17× minimum floor**!).
     - LVGL pages (`ws=up`): **`87.8 KiB` free / `31.7 KiB` largest**; TradingView boot + manual refresh (`HTTP 200 4/4 seq=2 in 1.3s`) PASS while `ws=up`; all 11/11 pages PASS; all 3 user NVS Spaces INTACT.

---

## v3.4 Silicon-Level Root-Cause Fix — Eliminated ESP-IDF v6.0.3 `0x3C000000` NVS Assert & Codex `runner.c` Panic Trapdoor (2026-12-28)

Caught during a 2-hour continuous run (`t = 7085.7s`) where S3 suddenly reverted to Codex's old Sun-Horizon screen (`HORIZON FRAME 901`, no TuanTuan, no Muse):
1. **Two Exact Root Causes Proven Live on `COM4`**:
   - **Root Cause A (Upstream ESP-IDF v6.0.3 + `CONFIG_ESP32S3_DATA_CACHE_16KB` Silicon Trap)**:
     - With `DATA_CACHE_16KB=y`, `memory_layout.c:102` adds `16 KiB` at **`0x3C000000..0x3C004000`** (`SOC_DROM_LOW`) to the DRAM heap, while `cache_utils.c:59` (`esp_task_stack_is_sane_cache_disabled()`) checks `esp_ptr_in_dram(sp)` which **excludes `0x3C000000`**!
     - Whenever any dynamic FreeRTOS task (`vm_auth_rfsh`) had its stack allocated in `0x3C000000` (captured live: **`Backtrace: 0x40381ca1:0x3c002020`**), its very first NVS read/write immediately panicked with **`assert failed: spi_flash_disable_interrupts_caches_and_other_cpu cache_utils.c:126 (esp_task_stack_is_sane_cache_disabled())`**!
   - **Root Cause B (Codex Legacy `main/runner.c:108` Panic Trapdoor)**:
     - `horizon_boot()` explicitly skipped `config_setup_complete()` whenever `esp_reset_reason() == ESP_RST_PANIC || ESP_RST_TASK_WDT`, permanently booting Codex's pre-Muse standalone Sun-Horizon `desktop()` (no TuanTuan, no Muse, no TradingView, no Spaces) until power-cycled!
2. **Fixes (`horizon_v2_rt.{h,c}` + `integrate_v2.py` -> `app.c`, `runner.c`, `live.inc`, `sdkconfig`)**:
   - Switched **`CONFIG_ESP32S3_DATA_CACHE_16KB=y` -> `CONFIG_ESP32S3_DATA_CACHE_32KB=y`** (enforced in `integrate_v2.py` for both `build-muse-tds3-pdm` and `build-225-pdm`): completely removes the cursed `0x3C000000` heap block (making `cache_utils.c:126` mathematically impossible for every task) AND doubles Data Cache to `32 KiB`.
   - Removed the `ESP_RST_PANIC`/`ESP_RST_TASK_WDT` trapdoor in `main/runner.c:108` so a paired device ALWAYS recovers cleanly into Muse Horizon + TuanTuan.
   - Added `hv2_net_busy_enter()/leave()` around `vm_auth_refresh_task` (bumped stack `8192 -> 9216`) and `vm_wake_task` to yield heavy `23 KiB` canvas strips and prevent concurrent weather/market TLS collisions while keeping LVGL pages `1/2/3/10` uninterrupted; added `lv_image_set_src(canvas, NULL)` before canvas deletion (0 `lv_image_src_get_type` errors).
3. **Measured Live Hardware Verification (`COM4`, 2026-12-28, 0 Panics)**:
   - Live (`build-muse-tds3-pdm`, `0x20000` only): `3,084,288 B` (26% free), SHA-256 `4ab709a613d7e74f3396b3d09e67cdc708a7af7e49571c5f02f830fa8677ab34`.
   - PDM Mic Candidate (`build-225-pdm`): `3,084,288 B` (26% free), SHA-256 `78d64784a7cbb7963a0dde1c148a881c8f1206cd31a92bc4654cf57b4cbc2fdf`.
   - Live `COM4` verified: **`sent link.register (5683 B)` at `3.5s` -> `link.register acked` at `3.7s` (0.2s!)**, steady-state `ws=up` + TuanTuan **`int=50K/19K min=21K ret=23K/18K`**, LVGL pages `72.1 KiB / largest 34.8 KiB`, TradingView boot + manual refresh (`seq=2` in `1.3s`) PASS while `ws=up`, `11/11` pages PASS, 0 `0x3C000000` blocks, 0 `lv_image_src` errors, all 3 user NVS Spaces intact.
