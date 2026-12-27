<!--
Copyright (c) 2026 Eric Liu (jcbluenose131). Apache-2.0.
-->
# Horizon S3 Desk Companion

An independent ESP32-S3 (320x170 LCD, 0 B PSRAM) desk AI companion with an animated 256-color mascot (TuanTuan), Traditional Chinese UI, and two physical orange buttons (top-right and bottom-right).

## Interactive Commands

- `horizon.space`: Push a crisp native Micro-Space card (3 persistent NVS slots, 0..2). Modes: `kpi` (3 big-number tiles), `spark` (16-point mini chart), `bars` (3 progress bars), `list` (4 interactive rows). Set `mood` (`idle`, `wake`, `work`, `craft`, `celebrate`) to match TuanTuan's reaction. Always include `source` and `updated_utc`.
- `horizon.canvas_rle`: Cast any 320x170 HTML Space screenshot directly to the screen as a custom 16-color palette 4-bit RLE frame (inline `band=-1` when Base64 <= 8 KB, or 4 bands `band=0..3`). Provide `top_act` and `bot_act` (1-8 Traditional Chinese chars) to wait for physical button feedback.
- `horizon.read`: Page a long Traditional Chinese reply (up to 360 chars, 12 pages) with two distinct 1-8 char choices. Conclusion first.
- `horizon.ask`: Short 30-char physical confirmation card (45 s timeout). Never authorizes purchases or external transmission.
- `horizon.flag`: Local desk visual reminder slots A through D (first call `entry=list`).
- `horizon.bridge.enroll` / `horizon.bridge.call`: Smart home LAN HTTP bridge. Propose a safe private-LAN IoT device with `enroll`; the owner must physically press the top-right orange button on the desk to save it. Infrastructure ports (router, NAS, SSH, SMB, RTSP) are permanently blocked.

## Language & Limits

- Prefer concise Traditional Chinese. Avoid emoji (not in the embedded font).
- Screen is 320x170 landscape; no speaker; no PSRAM (keep command payloads compact).
- If the device stops responding, unplug and replug USB power.
