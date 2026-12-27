#!/usr/bin/env python3
"""Compile 5 TuanTuan MP4 animations into a single TTAN v1 256-color RLE flash pack.

Output format (target: unused 4 MiB `files` partition @ 0xA30000 on ESP32-S3):
  - 52-byte header with magic "TTAN", dimensions (140x140), fps (10), CRC32
  - 5 animations in fixed order:
      0: IDLE      (待機動畫.mp4)
      1: WAKE      (醒來動畫.mp4)
      2: WORK      (工作動畫.mp4)
      3: CRAFT     (做東西動畫.mp4)
      4: CELEBRATE (升級慶祝動畫.mp4)
  - Each animation has its own 256-color RGB24 palette (768 B) + frame offset/len tables
    + byte RLE frames. Zero extra RAM needed on ESP32-S3 (streams into 20.6 KiB I8 canvas).
"""
import argparse
import os
import struct
import subprocess
import sys
import tempfile
import zlib
import numpy as np
from PIL import Image

TTAN_MAGIC = 0x4E415454  # "TTAN"
TTAN_VERSION = 1
BG_RGB = (10, 20, 38)    # #0A1426 dark navy home backdrop

ANIM_ORDER = [
    ("IDLE",      "待機動畫.mp4"),
    ("WAKE",      "醒來動畫.mp4"),
    ("WORK",      "工作動畫.mp4"),
    ("CRAFT",     "做東西動畫.mp4"),
    ("CELEBRATE", "升級慶祝動畫.mp4"),
]


def matte_white_to_dark(im: Image.Image, bg_rgb=BG_RGB) -> Image.Image:
    """Flood-fill exterior white background and feather 2 edge rings onto bg_rgb."""
    arr = np.array(im.convert("RGB"), dtype=np.float32)
    lum_min = arr.min(axis=2)
    h, w = lum_min.shape
    visited = np.zeros((h, w), dtype=bool)
    is_bg = np.zeros((h, w), dtype=bool)
    stack = []
    for x in range(w):
        for y in (0, h - 1):
            if lum_min[y, x] > 235:
                stack.append((y, x))
                visited[y, x] = True
    for y in range(h):
        for x in (0, w - 1):
            if lum_min[y, x] > 235 and not visited[y, x]:
                stack.append((y, x))
                visited[y, x] = True
    while stack:
        cy, cx = stack.pop()
        is_bg[cy, cx] = True
        for ny, nx in ((cy - 1, cx), (cy + 1, cx), (cy, cx - 1), (cy, cx + 1)):
            if 0 <= ny < h and 0 <= nx < w and not visited[ny, nx]:
                if lum_min[ny, nx] > 224:
                    visited[ny, nx] = True
                    stack.append((ny, nx))
    # Ring 1: absorb bright anti-aliased white halo pixels directly into bg
    pad1 = np.pad(is_bg, 1, constant_values=True)
    ring1 = (~is_bg) & (pad1[:-2, 1:-1] | pad1[2:, 1:-1] | pad1[1:-1, :-2] | pad1[1:-1, 2:])
    is_bg = is_bg | (ring1 & (lum_min > 175))
    # Ring 2: soft premultiplied feathering against dark navy
    pad2 = np.pad(is_bg, 1, constant_values=True)
    near_bg = (~is_bg) & (pad2[:-2, 1:-1] | pad2[2:, 1:-1] | pad2[1:-1, :-2] | pad2[1:-1, 2:])
    bg = np.array(bg_rgb, dtype=np.float32)
    arr[is_bg] = bg
    edge_alpha = np.clip((220.0 - lum_min) / 140.0, 0.0, 1.0)
    for c in range(3):
        arr[:, :, c] = np.where(
            near_bg & (lum_min > 110),
            arr[:, :, c] * edge_alpha + bg[c] * (1.0 - edge_alpha),
            arr[:, :, c],
        )
    return Image.fromarray(arr.astype(np.uint8))


def rle_encode(pixels: bytes) -> bytes:
    """Encode byte stream: bit7=1 -> (len-1) run + 1 val; bit7=0 -> (len-1) literals."""
    out = bytearray()
    n = len(pixels)
    i = 0
    while i < n:
        j = i + 1
        while j < n and pixels[j] == pixels[i] and (j - i) < 128:
            j += 1
        if j - i >= 3:
            out.append(0x80 | ((j - i) - 1))
            out.append(pixels[i])
            i = j
        else:
            start = i
            i += 1
            while i < n and (i - start) < 128:
                if i + 2 < n and pixels[i] == pixels[i + 1] == pixels[i + 2]:
                    break
                i += 1
            out.append((i - start) - 1)
            out.extend(pixels[start:i])
    return bytes(out)


def rle_decode(src: bytes, expected_len: int) -> bytes:
    out = bytearray()
    i = 0
    n = len(src)
    while i < n:
        cmd = src[i]
        i += 1
        cnt = (cmd & 0x7F) + 1
        if cmd & 0x80:
            if i >= n:
                raise ValueError("Truncated RLE run")
            out.extend(bytes([src[i]]) * cnt)
            i += 1
        else:
            if i + cnt > n:
                raise ValueError("Truncated RLE literal")
            out.extend(src[i : i + cnt])
            i += cnt
    if len(out) != expected_len:
        raise ValueError(f"Decoded length mismatch: {len(out)} != {expected_len}")
    return bytes(out)


def verify_pack(pack_path: str) -> None:
    data = open(pack_path, "rb").read()
    hdr_fmt = "<IHHHHII5I5HH"
    hdr_sz = struct.calcsize(hdr_fmt)
    assert hdr_sz == 52, f"Unexpected header size {hdr_sz}"
    unpacked = struct.unpack_from(hdr_fmt, data, 0)
    magic, ver, w, h, fps, total_size, crc = unpacked[:7]
    offsets = unpacked[7:12]
    counts = unpacked[12:17]
    assert magic == TTAN_MAGIC, f"Bad magic {hex(magic)}"
    assert ver == TTAN_VERSION, f"Bad version {ver}"
    assert total_size == len(data), f"Size mismatch {total_size} != {len(data)}"
    calc_crc = zlib.crc32(data[hdr_sz:]) & 0xFFFFFFFF
    assert calc_crc == crc, f"CRC mismatch {hex(calc_crc)} != {hex(crc)}"
    for a in range(5):
        off = offsets[a]
        fc = counts[a]
        assert fc > 0
        foffs = struct.unpack_from(f"<{fc}I", data, off + 768)
        flens = struct.unpack_from(f"<{fc}I", data, off + 768 + 4 * fc)
        for f in range(fc):
            dec = rle_decode(data[foffs[f] : foffs[f] + flens[f]], w * h)
            assert len(dec) == w * h
    print(f"VERIFY PASS: {pack_path} ({len(data)/1024:.1f} KiB, {w}x{h}@{fps}fps, CRC32={crc:#010x}, all {sum(counts)} frames lossless RLE OK)")


def build_pack(src_dir: str, out_path: str, preview_path: str | None, size: int, fps: int) -> None:
    hdr_fmt = "<IHHHHII5I5HH"
    hdr_sz = struct.calcsize(hdr_fmt)
    assert hdr_sz == 52

    anim_blobs = []
    anim_counts = []
    preview_tiles = []

    for label, fname in ANIM_ORDER:
        mp4 = os.path.join(src_dir, fname)
        if not os.path.exists(mp4):
            raise FileNotFoundError(f"Missing animation MP4: {mp4}")
        with tempfile.TemporaryDirectory() as td:
            subprocess.run(
                [
                    "ffmpeg", "-y", "-v", "error", "-i", mp4,
                    "-vf", f"fps={fps},scale={size}:{size}:flags=lanczos",
                    os.path.join(td, "f_%03d.png"),
                ],
                check=True,
            )
            frame_files = sorted(
                os.path.join(td, x) for x in os.listdir(td) if x.endswith(".png")
            )
            matted = [matte_white_to_dark(Image.open(fp)) for fp in frame_files]

            # Build shared 255-color palette + index 255 fixed to exact BG_RGB
            sample_idx = np.linspace(0, len(matted) - 1, min(10, len(matted)), dtype=int)
            strip = Image.new("RGB", (size * len(sample_idx), size))
            for k, si in enumerate(sample_idx):
                strip.paste(matted[si], (k * size, 0))
            pal_img = strip.quantize(colors=255, method=Image.Quantize.MEDIANCUT)
            raw_pal = list(pal_img.getpalette()[: 255 * 3])
            while len(raw_pal) < 255 * 3:
                raw_pal.append(0)
            raw_pal.extend(BG_RGB)  # index 255 = exact BG_RGB
            pal_bytes = bytes(raw_pal)

            rle_frames = []
            for idx_f, im in enumerate(matted):
                arr = np.array(im)
                bg_mask = (
                    (arr[:, :, 0] == BG_RGB[0])
                    & (arr[:, :, 1] == BG_RGB[1])
                    & (arr[:, :, 2] == BG_RGB[2])
                )
                q = im.quantize(palette=pal_img, dither=Image.Dither.NONE)
                qa = np.array(q, dtype=np.uint8)
                qa[bg_mask] = 255
                rle_frames.append(rle_encode(qa.tobytes()))
                if idx_f == len(matted) // 2:
                    # Reconstruct preview tile from quantized palette
                    lut = np.array(raw_pal, dtype=np.uint8).reshape(256, 3)
                    preview_tiles.append(Image.fromarray(lut[qa]))

            anim_blobs.append((pal_bytes, rle_frames))
            anim_counts.append(len(rle_frames))
            tot_a = 768 + 8 * len(rle_frames) + sum(len(x) for x in rle_frames)
            print(f"  [{label:9s}] {len(rle_frames)} frames -> {tot_a/1024:.1f} KiB")

    # Assemble binary layout with absolute frame offsets
    body = bytearray()
    anim_offsets = []
    cur = hdr_sz
    for pal_bytes, rle_frames in anim_blobs:
        anim_offsets.append(cur)
        fc = len(rle_frames)
        table_sz = 768 + 8 * fc
        data_start = cur + table_sz
        foffs = []
        flens = []
        fcur = data_start
        for rf in rle_frames:
            foffs.append(fcur)
            flens.append(len(rf))
            fcur += len(rf)
        body.extend(pal_bytes)
        body.extend(struct.pack(f"<{fc}I", *foffs))
        body.extend(struct.pack(f"<{fc}I", *flens))
        for rf in rle_frames:
            body.extend(rf)
        cur = fcur

    total_size = hdr_sz + len(body)
    assert total_size <= 4 * 1024 * 1024, f"Pack exceeds 4 MiB files partition: {total_size}"
    crc = zlib.crc32(body) & 0xFFFFFFFF
    header = struct.pack(
        hdr_fmt,
        TTAN_MAGIC, TTAN_VERSION, size, size, fps, total_size, crc,
        *anim_offsets, *anim_counts, 0,
    )
    os.makedirs(os.path.dirname(os.path.abspath(out_path)), exist_ok=True)
    with open(out_path, "wb") as fh:
        fh.write(header)
        fh.write(body)

    if preview_path and preview_tiles:
        sheet = Image.new("RGB", (size * len(preview_tiles), size), BG_RGB)
        for i, tile in enumerate(preview_tiles):
            sheet.paste(tile, (i * size, 0))
        os.makedirs(os.path.dirname(os.path.abspath(preview_path)), exist_ok=True)
        sheet.save(preview_path)
        print(f"Saved quantized 5-state strip: {preview_path}")

    verify_pack(out_path)


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--src", default="assets/tuantuan")
    ap.add_argument("--out", default="assets/tuantuan/tuantuan_pack.bin")
    ap.add_argument("--preview", default="assets/previews/tuantuan_5states_quantized.png")
    ap.add_argument("--size", type=int, default=140)
    ap.add_argument("--fps", type=int, default=10)
    ap.add_argument("--verify-only", action="store_true")
    args = ap.parse_args()
    if args.verify_only:
        verify_pack(args.out)
        return 0
    build_pack(args.src, args.out, args.preview, args.size, args.fps)
    return 0


if __name__ == "__main__":
    sys.exit(main())
