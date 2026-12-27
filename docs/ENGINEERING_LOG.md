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
