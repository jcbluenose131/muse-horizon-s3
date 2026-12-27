# Muse Horizon S3 (`muse-horizon-s3`)

> **Act 1 of the Air-Gapped ESP32 × Meta Muse Portfolio** — *Extreme Bare-Metal Constraint Engineering on a 0-PSRAM ESP32-S3 (`T-Display-S3`)*
> *(Companion Act 2 Flagship: `muse-companion-p4` — Dual-Chip ESP32-P4 + C6 Multimodal Edge AI Terminal, coming next)*

[![Host CI](https://github.com/jcbluenose131/muse-horizon-s3/actions/workflows/host-ci.yml/badge.svg)](https://github.com/jcbluenose131/muse-horizon-s3/actions/workflows/host-ci.yml)
[![License: Apache-2.0](https://img.shields.io/badge/License-Apache--2.0-blue.svg)](LICENSE)

[繁體中文說明 (README_ZH.md)](README_ZH.md) · [Engineering Log](docs/ENGINEERING_LOG.md)

![Target 320x170 Preview](assets/previews/s3_target_preview.png)

## Why This Project Exists

Most ESP32 AI gadget firmwares assume **8–32 MiB of PSRAM**. This project deliberately pushes a **repurposed NerdMiner V2 (`LilyGO T-Display-S3`, 16 MiB Flash, 0 B usable PSRAM, 320×170 ST7789, 2 physical buttons)** to behave as a genuinely useful, air-gapped **Meta Muse** desktop AI companion — with **zero local PC relay**, **zero private data leakage**, and **strict internal RAM discipline**.

## Key Engineering Highlights

1. **Zero-PSRAM Memory Engineering (`22 KB -> 100 KB` Provisioning Rescue)**:
   - Reclaimed ~78 KiB of internal DMA-capable SRAM through cache sizing, dynamic Wi-Fi TX buffers, ROM SPI flash driver, and a **mutually exclusive `27.2 KiB` visual memory slot** (temporarily yielding canvas RAM during HTTPS fetches and voice uploads).
2. **256-Color Event-Driven Animated Mascot (`吞吞 / TuanTuan`) at Negative RAM Cost**:
   - Compresses 5 looping 3D mascot animations (`140×140 @ 10 FPS`, 250 frames) into a **`1.69 MiB` RLE Flash Pack** (`TTAN` + CRC32) stored in the unused `4 MiB` `files` partition (`0xA30000`).
   - Streams frames into a `20.6 KiB` `I8` buffer (saving `6.6 KiB` vs. the full `27.2 KiB` `I4` canvas!) driven strictly by real device events (`idle`, `wake`, `work`, `craft`, `celebrate`).
3. **Muse Cloud Offload for Spaces & HTML Interactive Apps**:
   - **`horizon.canvas_rle`**: Lets Meta Muse's cloud VM render **any HTML Space / chart** to a `320×170` 16-color custom-palette RLE frame (inline or 4-band streaming) directly into the existing `27.2 KiB` canvas — with **dual-button interactive click-back** to Muse (`tools/muse_vm/html2rle.py`).
   - **`horizon.space`**: Native declarative Micro-Space renderer (`~2.2 KiB` static RAM + NVS persistence across reboots) supporting `kpi`, `spark`, `bars`, and `list` layouts, privacy cover mode, and pluggable market feeds (TradingView Scanner + Yahoo/Frankfurter fallback).
4. **Voice-First Zero-Rework Architecture + `< 6 KB` Custom Personal Wake-Word (`MFCC + DTW`)**:
   - `voice_router` yields canvas memory (`~73 KB` free internal RAM) during PDM voice recording and displays paginated Traditional Chinese replies.
   - `ww_dtw` supports **user-recorded personal wake words** (3–5 local utterances in NVS, `< 6 KB` RAM, 0 B PSRAM) so multiple AI devices in the same home never collide on `"Hey Muse"`.
5. **Apple-Home-Style Hardware-Consent Smart Home Bridge (`horizon.bridge`)**:
   - Zero hardcoded IPs in firmware. Muse proposes an enrollment (`horizon.bridge.enroll`); the S3 requires a **physical top-right button press** to save the device to the NVS dynamic allowlist (max 6 devices), while permanently blocking router gateways, NAS, SSH, SMB, and RDP ports in C (`< 3 KB` RAM).

## Architecture & Repository Layout

- `firmware/src/` — Modular C/H firmware components & Traditional Chinese Noto Sans TC subset
- `firmware/patches/` — Clean diffs against pinned `meta/muse-gadget-sdk` (`7765e008`)
- `firmware/scripts/` — Reproducible build & app-only (`0x20000`) flashing pipeline
- `tools/pack_tuantuan.py` — MP4 -> halo-free 256-color RLE `TTAN` flash pack compiler
- `tools/muse_vm/html2rle.py` — Cloud VM helper for rendering HTML Spaces to `horizon.canvas_rle`
- `tools/secret_audit.py` — Strict CI clean-room secret & PII scanner
- `tests/` — Host-compiled `gcc -Wall -Werror -fsanitize=address,undefined` unit & security tests
- `docs/ENGINEERING_LOG.md` — Full chronological build, RAM, and hardware test ledger

## Disclaimer

External market/weather endpoints (including TradingView public scanner endpoints when selected by the user) are provided strictly for personal educational and non-commercial hobby research. See [LICENSE](LICENSE).
