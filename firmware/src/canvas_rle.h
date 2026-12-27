/*
 * horizon.canvas_rle — 320x170 16-Color Custom-Palette HTML Visual Casting Engine
 *
 * Decodes inline or 4-band streamed 4-bit RLE frames directly into the existing
 * 27,200-byte I4 framebuffer (ZERO extra heap allocation!) with per-frame 16-color
 * RGB24 palette and dual orange button interactive callbacks back to Meta Muse.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define CRLE_W           320u
#define CRLE_H           170u
#define CRLE_STRIDE      (CRLE_W / 2u)            /* 160 bytes/row (2 pixels per byte, high nibble = even x) */
#define CRLE_FRAME_BYTES (CRLE_STRIDE * CRLE_H)   /* 27,200 bytes */
#define CRLE_NUM_BANDS   4u
#define CRLE_STRIP_COUNT 5u
#define CRLE_STRIP_ROWS  34u                      /* 34 * 5 = 170 rows exact */
#define CRLE_STRIP_BYTES (CRLE_STRIDE * CRLE_STRIP_ROWS) /* 5,440 bytes per strip (5.37 KiB w/ palette) */

typedef struct {
    bool active;
    bool complete;             /* true once full frame (-1) or all 4 bands received */
    uint8_t band_mask;         /* bits 0..3 for 4-band streaming */
    char id[41];
    char title[37];
    char top_act[25];          /* optional top-right orange button label */
    char bot_act[25];          /* optional bottom-right orange button label */
    uint32_t palette[16];      /* custom 0xRRGGBB palette for this HTML frame */
    int64_t received_ms;
    int64_t expiry_ms;         /* 0 = sticky until dismissed or replaced */
} canvas_rle_meta_t;

/* Compute exact byte offset and byte length for band (-1 = full, 0..3 = 4 bands). */
bool crle_band_range(int band, size_t *out_off, size_t *out_len);

/* Parse 96-hex-char (48-byte) RGB24 palette string into palette[16]. */
bool crle_parse_palette_hex(const char *hex, uint32_t palette[16]);

/* Decode standard Base64 into dst; returns decoded byte count, or -1 on invalid input/overflow. */
int crle_b64_decode(const char *b64, uint8_t *dst, size_t dst_cap);

/* Decode byte-RLE stream directly into fb[out_off .. out_off + expected_len]. */
bool crle_rle_decode_into(const uint8_t *src, size_t src_len, uint8_t *fb_slice, size_t expected_len);

/* Apply an incoming horizon.canvas_rle packet directly into fb[27200]. Zero heap allocation. */
bool crle_apply_packet(
    canvas_rle_meta_t *meta,
    uint8_t *fb,
    size_t fb_cap,
    const char *id,
    const char *title,
    const char *pal_hex,
    int band,
    const char *rle_b64,
    const char *top_act,
    const char *bot_act,
    int64_t now_ms,
    int ttl_s
);

/* Zero-fragmentation split-strip variant (fb_top = bytes 0..13599, fb_bot = bytes 13600..27199). */
bool crle_apply_packet_split(
    canvas_rle_meta_t *meta,
    uint8_t *fb_top,
    uint8_t *fb_bot,
    const char *id,
    const char *title,
    const char *pal_hex,
    int band,
    const char *rle_b64,
    const char *top_act,
    const char *bot_act,
    int64_t now_ms,
    int ttl_s
);

/* Zero-fragmentation 5-strip variant (5 x 5,440 B = 320x34 I4 each; always fits fragmented heap!). */
bool crle_apply_packet_strips(
    canvas_rle_meta_t *meta,
    uint8_t *strips[CRLE_STRIP_COUNT],
    const char *id,
    const char *title,
    const char *pal_hex,
    int band,
    const char *rle_b64,
    const char *top_act,
    const char *bot_act,
    int64_t now_ms,
    int ttl_s
);

#ifdef __cplusplus
}
#endif
