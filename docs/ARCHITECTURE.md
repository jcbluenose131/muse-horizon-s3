# Architecture — `muse-horizon-s3` (Zero-PSRAM ESP32-S3)

## 1. Memory Map & Mutually Exclusive Visual Buffer Design

The repurposed NerdMiner V2 (`LilyGO T-Display-S3`) ships with **16 MiB Flash** and **0 B usable PSRAM**.
To keep Wi-Fi, Noise encryption, LVGL 9, and BLE provisioning rock-solid with `>= 46–52 KiB` free internal SRAM, the UI strictly enforces a **single mutually exclusive visual memory slot**:

| Mode | Active Allocation | Internal Heap Free | Notes |
| :--- | :---: | :---: | :--- |
| **Page 0: TuanTuan 256-Color Home** | `20,624 B` (`140×140` `I8` + `1 KiB` LUT) | `~52 KiB` | Streams 512 B RLE chunks from `files` partition (`0xA30000`) |
| **Pages 1–14 / `horizon.canvas_rle`** | `27,264 B` (`320×170` `I4` + `64 B` LUT) | `~46 KiB` | TuanTuan `I8` freed BEFORE allocating `I4` |
| **Voice Recording / Weather / Bridge HTTP** | **`0 B`** (both slots yielded) | **`~73 KiB`** | Guarantees DMA/TLS headroom for PDM mic + HTTPS |

## 2. Flash Partition Layout (`partitions_muse.csv`, 16 MiB)

| Partition | Offset | Size | Purpose |
| :--- | :---: | :---: | :--- |
| `nvs` | `0x11000` | `48 KiB` | Paired Muse tokens, Wi-Fi, `hor_space`, `bridge_wl`, `ww_tpl`, `deskflags` (**NEVER wipe on app updates**) |
| `ota_0` | `0x20000` | `4 MiB` | Active firmware image (`~3.05 MiB`) |
| `ota_1` | `0x420000` | `4 MiB` | Secondary OTA slot |
| `apps` | `0x830000` | `2 MiB` | Reserved (unused on 0-PSRAM S3) |
| `files` | `0xA30000` | `4 MiB` | **`tuantuan_pack.bin` (`1.62 MiB`, `TTAN` + CRC32)**; protected from accidental wipe by `TTAN` magic check |
| `mg_queue` | `0xE30000` | `1.85 MiB` | Reserved |

## 3. Cloud Offload Protocols (`device.guide`)

1. **`horizon.canvas_rle`**: Meta Muse Cloud VM renders any HTML Space (`320×170`) via `tools/muse_vm/html2rle.py` into a custom 16-color palette + 4-bit RLE (inline `band=-1` or 4-band `band=0..3`) and streams directly into the `27.2 KiB` `I4` canvas with dual orange button click-back.
2. **`horizon.space` / `horizon.space.clear`**: Native declarative Micro-Space engine (`~2.2 KiB` static RAM + NVS persistence, 3 slots, `kpi`/`spark`/`bars`/`list`, staleness badge, Privacy Cover, and pluggable TradingView/Frankfurter feed).
3. **`voice_router` + `ww_dtw`**: Zero-rework voice canvas-yield engine + `< 2 KiB` RAM personal self-recorded 8-band Goertzel + Sakoe-Chiba DTW wake-word engine (prevents collision with spouse's ESP32-P4 `"Hey Muse"`).
4. **`horizon.bridge.enroll` / `call`**: Zero hardcoded IPs; Apple-Home-style top-right orange button physical consent writes to 6-slot NVS allowlist while C core permanently blocks router gateways (`.1`), NAS (`:5001`), SSH (`:22`), SMB (`:445`), RDP (`:3389`), RTSP (`:554`), and public/Tailnet IPs.
