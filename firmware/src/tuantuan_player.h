/*
 * TuanTuan (吞吞) 256-Color RLE Flash-Streamed Mascot Engine (Zero-PSRAM ESP32-S3)
 *
 * Reads TTAN v1 binary pack from the unused 4 MiB `files` partition (0xA30000)
 * in 512-byte stack chunks directly into a mutually exclusive 140x140 I8 buffer
 * (20,624 bytes total including 1 KiB LVGL palette — saving 6.6 KiB vs 27.2 KiB I4).
 *
 * Pure portable C core so Host ASan/UBSan tests verify every decoder & state path.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define TTAN_MAGIC       0x4E415454u /* "TTAN" */
#define TTAN_VERSION     1u
#define TTAN_NUM_ANIMS   5u
#define TTAN_W           140u
#define TTAN_H           140u
#define TTAN_PIXELS      (TTAN_W * TTAN_H) /* 19,600 bytes */
#define TTAN_PAL_BYTES   (256u * 3u)       /* 768 bytes RGB24 in flash */

typedef enum {
    TT_STATE_IDLE      = 0, /* 待機動畫: Muse online standby */
    TT_STATE_WAKE      = 1, /* 醒來動畫: Boot, wake, or new Muse card arrival */
    TT_STATE_WORK      = 2, /* 工作動畫: Pomodoro running, HTTP/weather fetch, or voice recording */
    TT_STATE_CRAFT     = 3, /* 做東西動畫: Muse pushing Space/HTML frame or reminder flag */
    TT_STATE_CELEBRATE = 4, /* 升級慶祝動畫: Timer done, task confirmed, celebration */
} tt_state_t;

typedef struct __attribute__((packed)) {
    uint32_t magic;
    uint16_t version;
    uint16_t width;
    uint16_t height;
    uint16_t fps;
    uint32_t total_size;
    uint32_t payload_crc32;
    uint32_t anim_offset[TTAN_NUM_ANIMS];
    uint16_t anim_frames[TTAN_NUM_ANIMS];
    uint16_t reserved;
} ttan_header_t;

typedef bool (*ttan_read_fn)(uint32_t offset, void *dst, size_t len, void *ctx);

typedef struct {
    ttan_read_fn read_fn;
    void *ctx;
    uint32_t partition_size;
    ttan_header_t hdr;
    bool valid;
    tt_state_t state;
    tt_state_t fallback_state;
    int64_t state_until_ms; /* 0 = loop indefinitely; >0 = revert to fallback_state after ms */
    uint16_t cur_frame;
    int loaded_palette_anim; /* -1 if none loaded */
    uint8_t pal_rgb24[TTAN_PAL_BYTES];
    int64_t last_step_ms;
} ttan_player_t;

/* Compute IEEE 802.3 CRC32 (matches Python zlib.crc32). */
uint32_t ttan_crc32_update(uint32_t crc, const uint8_t *buf, size_t len);

/* Initialize player, validate TTAN magic, header bounds, and full payload CRC32. */
bool ttan_init(ttan_player_t *p, ttan_read_fn read_fn, void *ctx, uint32_t partition_size);

/* Set active state. If duration_ms > 0, auto-reverts to fallback after duration_ms. */
void ttan_set_state(ttan_player_t *p, tt_state_t st, int64_t now_ms, int64_t duration_ms, tt_state_t fallback);

/* Advance animation timeline; returns true when a new frame should be decoded. */
bool ttan_tick(ttan_player_t *p, int64_t now_ms);

/* Stream-decode current frame into dst_pixels[TTAN_PIXELS]. Zero heap allocation. */
bool ttan_decode_current(ttan_player_t *p, uint8_t *dst_pixels, size_t dst_cap, bool *palette_changed);

/* Split-strip decode for zero-fragmentation heap (two 140x70 = 9,800 B buffers, 10.5 KiB each). */
bool ttan_decode_current_split(ttan_player_t *p, uint8_t *top_pixels, uint8_t *bot_pixels, bool *palette_changed);

/* Ultra-fragmentation-proof 4-strip decode (four 140x35 = 4,900 B buffers; 5.78 KiB each w/ palette). */
#define TTAN_STRIP_COUNT  4u
#define TTAN_STRIP_ROWS   35u /* 35 * 4 = 140 exact */
#define TTAN_STRIP_PIXELS (TTAN_W * TTAN_STRIP_ROWS) /* 4,900 B */
bool ttan_decode_current_strips(ttan_player_t *p, uint8_t *strips[TTAN_STRIP_COUNT], bool *palette_changed);

/* Pure in-memory RLE decoder helper with strict bounds checks. */
bool ttan_rle_decode_buf(const uint8_t *src, size_t src_len, uint8_t *dst, size_t expected_len);

#ifdef __cplusplus
}
#endif
