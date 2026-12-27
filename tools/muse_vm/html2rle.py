#!/usr/bin/env python3
"""Meta Muse Cloud VM Helper: Convert any HTML page or PNG image into horizon.canvas_rle JSON.

Offloads 100% of HTML/CSS/JS rendering & 16-color quantization to Meta Muse's free cloud VM
so a 0-PSRAM ESP32-S3 (320x170 ST7789) can display arbitrary Muse Spaces with 0 extra heap!

Usage on Muse VM:
  python3 html2rle.py --png dashboard.png --id space_fx --title "外匯看板" --top "重整" --bot "下頁"
  python3 html2rle.py --html space.html --id space_html --out packets.json
"""
import argparse
import base64
import json
import os
import subprocess
import sys
import tempfile
import numpy as np
from PIL import Image

W, H = 320, 170
STRIDE = W // 2  # 160 bytes/row
BAND_ROWS = [(0, 43), (43, 86), (86, 128), (128, 170)]


def rle_encode(data: bytes) -> bytes:
    out = bytearray()
    n = len(data)
    i = 0
    while i < n:
        j = i + 1
        while j < n and data[j] == data[i] and (j - i) < 128:
            j += 1
        if j - i >= 3:
            out.append(0x80 | ((j - i) - 1))
            out.append(data[i])
            i = j
        else:
            start = i
            i += 1
            while i < n and (i - start) < 128:
                if i + 2 < n and data[i] == data[i + 1] == data[i + 2]:
                    break
                i += 1
            out.append((i - start) - 1)
            out.extend(data[start:i])
    return bytes(out)


def render_html_to_png(html_path: str, png_out: str) -> None:
    """Render an HTML file at exact 320x170 viewport using Playwright or headless Chrome."""
    try:
        from playwright.sync_api import sync_playwright
        with sync_playwright() as pw:
            br = pw.chromium.launch()
            pg = br.new_page(viewport={"width": W, "height": H})
            url = html_path if html_path.startswith(("http://", "https://", "file://")) else f"file://{os.path.abspath(html_path)}"
            pg.goto(url, wait_until="networkidle")
            pg.screenshot(path=png_out)
            br.close()
            return
    except Exception:
        pass
    for chrome in ("chromium", "google-chrome", "chromium-browser"):
        try:
            subprocess.run(
                [chrome, "--headless=new", "--disable-gpu", f"--window-size={W},{H}", f"--screenshot={png_out}", html_path],
                check=True,
                stdout=subprocess.DEVNULL,
                stderr=subprocess.DEVNULL,
            )
            return
        except Exception:
            continue
    raise RuntimeError("Neither playwright nor headless chromium found; pass --png instead.")


def image_to_packets(img: Image.Image, space_id: str, title: str, top_act: str, bot_act: str, ttl_s: int, inline_limit_b64: int = 8192):
    im = img.convert("RGB").resize((W, H), Image.Resampling.LANCZOS)
    q = im.quantize(colors=16, method=Image.Quantize.MEDIANCUT, dither=Image.Dither.FLOYDSTEINBERG)
    pal = list(q.getpalette()[: 16 * 3])
    while len(pal) < 48:
        pal.append(0)
    pal_hex = "".join(f"{b:02x}" for b in pal)

    idx = np.array(q, dtype=np.uint8)  # (170, 320) values 0..15
    packed = ((idx[:, 0::2] << 4) | (idx[:, 1::2] & 0x0F)).astype(np.uint8)  # (170, 160)

    full_rle = rle_encode(packed.tobytes())
    full_b64 = base64.b64encode(full_rle).decode("ascii")
    if len(full_b64) <= inline_limit_b64:
        return [
            {
                "command": "horizon.canvas_rle",
                "params": {
                    "id": space_id,
                    "title": title,
                    "pal": pal_hex,
                    "band": -1,
                    "rle": full_b64,
                    "top_act": top_act,
                    "bot_act": bot_act,
                    "ttl_s": ttl_s,
                },
            }
        ]

    # Split cleanly into 4 horizontal bands so every packet fits well under WS_RX_BUF_SIZE
    packets = []
    for b_idx, (r0, r1) in enumerate(BAND_ROWS):
        band_rle = rle_encode(packed[r0:r1, :].tobytes())
        band_b64 = base64.b64encode(band_rle).decode("ascii")
        pkt = {
            "command": "horizon.canvas_rle",
            "params": {
                "id": space_id,
                "band": b_idx,
                "rle": band_b64,
            },
        }
        if b_idx == 0:
            pkt["params"]["pal"] = pal_hex
            pkt["params"]["title"] = title
            pkt["params"]["top_act"] = top_act
            pkt["params"]["bot_act"] = bot_act
            pkt["params"]["ttl_s"] = ttl_s
        packets.append(pkt)
    return packets


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--png")
    ap.add_argument("--html")
    ap.add_argument("--id", default="space_html_1")
    ap.add_argument("--title", default="Muse Space")
    ap.add_argument("--top", default="")
    ap.add_argument("--bot", default="")
    ap.add_argument("--ttl", type=int, default=0)
    ap.add_argument("--out", default="-")
    args = ap.parse_args()

    if args.html:
        with tempfile.TemporaryDirectory() as td:
            tmp_png = os.path.join(td, "page.png")
            render_html_to_png(args.html, tmp_png)
            img = Image.open(tmp_png)
            pkts = image_to_packets(img, args.id, args.title, args.top, args.bot, args.ttl)
    elif args.png:
        img = Image.open(args.png)
        pkts = image_to_packets(img, args.id, args.title, args.top, args.bot, args.ttl)
    else:
        ap.error("Provide --png or --html")

    payload = json.dumps(pkts, ensure_ascii=False, indent=2)
    if args.out == "-":
        print(payload)
    else:
        open(args.out, "w", encoding="utf-8").write(payload)
        print(f"Wrote {len(pkts)} packet(s) to {args.out}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
