#include "canvas_rle.h"
#include <string.h>

static int hex_val(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

bool crle_band_range(int band, size_t *out_off, size_t *out_len)
{
    if (!out_off || !out_len) {
        return false;
    }
    if (band == -1) {
        *out_off = 0;
        *out_len = CRLE_FRAME_BYTES;
        return true;
    }
    /* 43 + 43 + 42 + 42 = 170 rows */
    static const uint16_t row_start[4] = { 0, 43, 86, 128 };
    static const uint16_t row_count[4] = { 43, 43, 42, 42 };
    if (band < 0 || band >= (int)CRLE_NUM_BANDS) {
        return false;
    }
    *out_off = (size_t)row_start[band] * CRLE_STRIDE;
    *out_len = (size_t)row_count[band] * CRLE_STRIDE;
    return true;
}

bool crle_parse_palette_hex(const char *hex, uint32_t palette[16])
{
    if (!hex || !palette || strlen(hex) != 96) {
        return false;
    }
    for (int i = 0; i < 16; i++) {
        uint32_t rgb = 0;
        for (int k = 0; k < 6; k++) {
            int v = hex_val(hex[i * 6 + k]);
            if (v < 0) {
                return false;
            }
            rgb = (rgb << 4) | (uint32_t)v;
        }
        palette[i] = rgb;
    }
    return true;
}

static int b64_val(unsigned char c)
{
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
}

int crle_b64_decode(const char *b64, uint8_t *dst, size_t dst_cap)
{
    if (!b64 || !dst) {
        return -1;
    }
    size_t len = strlen(b64);
    if (len == 0 || (len % 4) != 0) {
        return -1;
    }
    size_t out_n = 0;
    for (size_t i = 0; i < len; i += 4) {
        int a = b64_val((unsigned char)b64[i]);
        int b = b64_val((unsigned char)b64[i + 1]);
        bool pad_c = (b64[i + 2] == '=');
        bool pad_d = (b64[i + 3] == '=');
        if (a < 0 || b < 0 || (pad_c && !pad_d)) {
            return -1;
        }
        if ((pad_c || pad_d) && (i + 4 != len)) {
            return -1;
        }
        int c = pad_c ? 0 : b64_val((unsigned char)b64[i + 2]);
        int d = pad_d ? 0 : b64_val((unsigned char)b64[i + 3]);
        if (c < 0 || d < 0) {
            return -1;
        }
        uint32_t tri = ((uint32_t)a << 18) | ((uint32_t)b << 12) | ((uint32_t)c << 6) | (uint32_t)d;
        if (out_n >= dst_cap) return -1;
        dst[out_n++] = (uint8_t)((tri >> 16) & 0xFF);
        if (!pad_c) {
            if (out_n >= dst_cap) return -1;
            dst[out_n++] = (uint8_t)((tri >> 8) & 0xFF);
        }
        if (!pad_d) {
            if (out_n >= dst_cap) return -1;
            dst[out_n++] = (uint8_t)(tri & 0xFF);
        }
    }
    return (int)out_n;
}

bool crle_rle_decode_into(const uint8_t *src, size_t src_len, uint8_t *fb_slice, size_t expected_len)
{
    if (!src || !fb_slice || src_len == 0) {
        return false;
    }
    size_t si = 0, di = 0;
    while (si < src_len) {
        uint8_t cmd = src[si++];
        size_t cnt = (size_t)(cmd & 0x7Fu) + 1u;
        if (di + cnt > expected_len) {
            return false;
        }
        if (cmd & 0x80u) {
            if (si >= src_len) {
                return false;
            }
            memset(fb_slice + di, src[si++], cnt);
            di += cnt;
        } else {
            if (si + cnt > src_len) {
                return false;
            }
            memcpy(fb_slice + di, src + si, cnt);
            si += cnt;
            di += cnt;
        }
    }
    return di == expected_len;
}

static void copy_str(char *dst, size_t cap, const char *src)
{
    if (!dst || cap == 0) return;
    if (!src) { dst[0] = 0; return; }
    size_t n = strlen(src);
    if (n >= cap) n = cap - 1;
    memcpy(dst, src, n);
    dst[n] = 0;
}

/* Streaming Base64->RLE directly into fb_slice without allocating a large intermediate buffer! */
typedef struct {
    const char *b64;
    size_t len;
    size_t pos;
    uint8_t pending[3];
    int p_idx;
    int p_cnt;
    bool err;
} b64_stream_t;

static bool b64_next_byte(b64_stream_t *s, uint8_t *out)
{
    if (s->err) return false;
    if (s->p_idx < s->p_cnt) {
        *out = s->pending[s->p_idx++];
        return true;
    }
    if (s->pos >= s->len) {
        return false;
    }
    if (s->pos + 4 > s->len) {
        s->err = true;
        return false;
    }
    int a = b64_val((unsigned char)s->b64[s->pos]);
    int b = b64_val((unsigned char)s->b64[s->pos + 1]);
    bool pad_c = (s->b64[s->pos + 2] == '=');
    bool pad_d = (s->b64[s->pos + 3] == '=');
    if (a < 0 || b < 0 || (pad_c && !pad_d) || ((pad_c || pad_d) && (s->pos + 4 != s->len))) {
        s->err = true;
        return false;
    }
    int c = pad_c ? 0 : b64_val((unsigned char)s->b64[s->pos + 2]);
    int d = pad_d ? 0 : b64_val((unsigned char)s->b64[s->pos + 3]);
    if (c < 0 || d < 0) {
        s->err = true;
        return false;
    }
    s->pos += 4;
    uint32_t tri = ((uint32_t)a << 18) | ((uint32_t)b << 12) | ((uint32_t)c << 6) | (uint32_t)d;
    s->pending[0] = (uint8_t)((tri >> 16) & 0xFF);
    s->p_cnt = 1;
    if (!pad_c) s->pending[s->p_cnt++] = (uint8_t)((tri >> 8) & 0xFF);
    if (!pad_d) s->pending[s->p_cnt++] = (uint8_t)(tri & 0xFF);
    s->p_idx = 1;
    *out = s->pending[0];
    return true;
}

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
    int ttl_s)
{
    if (!meta || !fb || fb_cap < CRLE_FRAME_BYTES || !id || !*id || !rle_b64 || !*rle_b64) {
        return false;
    }
    size_t off = 0, expected = 0;
    if (!crle_band_range(band, &off, &expected)) {
        return false;
    }
    uint32_t parsed_pal[16];
    bool has_pal = (pal_hex && *pal_hex);
    if (has_pal && !crle_parse_palette_hex(pal_hex, parsed_pal)) {
        return false;
    }

    /* Decode Base64->RLE directly into fb[off .. off + expected] with ZERO heap! */
    size_t b64_len = strlen(rle_b64);
    if (b64_len == 0 || (b64_len % 4) != 0) {
        return false;
    }
    b64_stream_t st = { .b64 = rle_b64, .len = b64_len };
    size_t di = 0;
    uint8_t cmd = 0;
    while (b64_next_byte(&st, &cmd)) {
        size_t cnt = (size_t)(cmd & 0x7Fu) + 1u;
        if (di + cnt > expected) {
            return false;
        }
        if (cmd & 0x80u) {
            uint8_t val = 0;
            if (!b64_next_byte(&st, &val)) {
                return false;
            }
            memset(fb + off + di, val, cnt);
            di += cnt;
        } else {
            for (size_t k = 0; k < cnt; k++) {
                uint8_t b = 0;
                if (!b64_next_byte(&st, &b)) {
                    return false;
                }
                fb[off + di++] = b;
            }
        }
    }
    if (st.err || di != expected) {
        return false;
    }

    /* Update metadata atomically only after full decode succeeds */
    bool new_frame = !meta->active || strcmp(meta->id, id) != 0 || band == -1;
    if (new_frame) {
        meta->band_mask = 0;
        copy_str(meta->id, sizeof(meta->id), id);
    }
    if (has_pal) {
        memcpy(meta->palette, parsed_pal, sizeof(parsed_pal));
    }
    if (title && *title) copy_str(meta->title, sizeof(meta->title), title);
    if (top_act) copy_str(meta->top_act, sizeof(meta->top_act), top_act);
    if (bot_act) copy_str(meta->bot_act, sizeof(meta->bot_act), bot_act);

    if (band == -1) {
        meta->band_mask = 0x0Fu;
    } else {
        meta->band_mask |= (uint8_t)(1u << band);
    }
    meta->active = true;
    meta->complete = (meta->band_mask == 0x0Fu);
    meta->received_ms = now_ms;
    meta->expiry_ms = ttl_s > 0 ? (now_ms + (int64_t)ttl_s * 1000LL) : 0;
    return true;
}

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
    int ttl_s)
{
    if (!meta || !fb_top || !fb_bot || !id || !*id || !rle_b64 || !*rle_b64) return false;
    size_t off = 0, expected = 0;
    if (!crle_band_range(band, &off, &expected)) return false;
    uint32_t parsed_pal[16];
    bool has_pal = (pal_hex && *pal_hex);
    if (has_pal && !crle_parse_palette_hex(pal_hex, parsed_pal)) return false;

    size_t b64_len = strlen(rle_b64);
    if (b64_len == 0 || (b64_len % 4) != 0) return false;
    b64_stream_t st = { .b64 = rle_b64, .len = b64_len };
    size_t di = 0;
    const size_t half = CRLE_FRAME_BYTES / 2; /* 13,600 bytes */
    uint8_t cmd = 0;
    while (b64_next_byte(&st, &cmd)) {
        size_t cnt = (size_t)(cmd & 0x7Fu) + 1u;
        if (di + cnt > expected) return false;
        if (cmd & 0x80u) {
            uint8_t val = 0;
            if (!b64_next_byte(&st, &val)) return false;
            for (size_t k = 0; k < cnt; k++, di++) {
                size_t p = off + di;
                if (p < half) fb_top[p] = val;
                else fb_bot[p - half] = val;
            }
        } else {
            for (size_t k = 0; k < cnt; k++, di++) {
                uint8_t b = 0;
                if (!b64_next_byte(&st, &b)) return false;
                size_t p = off + di;
                if (p < half) fb_top[p] = b;
                else fb_bot[p - half] = b;
            }
        }
    }
    if (st.err || di != expected) return false;

    bool new_frame = !meta->active || strcmp(meta->id, id) != 0 || band == -1;
    if (new_frame) {
        meta->band_mask = 0;
        copy_str(meta->id, sizeof(meta->id), id);
    }
    if (has_pal) memcpy(meta->palette, parsed_pal, sizeof(parsed_pal));
    if (title && *title) copy_str(meta->title, sizeof(meta->title), title);
    if (top_act) copy_str(meta->top_act, sizeof(meta->top_act), top_act);
    if (bot_act) copy_str(meta->bot_act, sizeof(meta->bot_act), bot_act);
    if (band == -1) meta->band_mask = 0x0Fu;
    else meta->band_mask |= (uint8_t)(1u << band);
    meta->active = true;
    meta->complete = (meta->band_mask == 0x0Fu);
    meta->received_ms = now_ms;
    meta->expiry_ms = ttl_s > 0 ? (now_ms + (int64_t)ttl_s * 1000LL) : 0;
    return true;
}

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
    int ttl_s)
{
    if (!meta || !strips || !id || !*id || !rle_b64 || !*rle_b64) return false;
    for (unsigned s = 0; s < CRLE_STRIP_COUNT; s++) {
        if (!strips[s]) return false;
    }
    size_t off = 0, expected = 0;
    if (!crle_band_range(band, &off, &expected)) return false;
    uint32_t parsed_pal[16];
    bool has_pal = (pal_hex && *pal_hex);
    if (has_pal && !crle_parse_palette_hex(pal_hex, parsed_pal)) return false;

    size_t b64_len = strlen(rle_b64);
    if (b64_len == 0 || (b64_len % 4) != 0) return false;
    b64_stream_t st = { .b64 = rle_b64, .len = b64_len };
    size_t di = 0;
    uint8_t cmd = 0;
    while (b64_next_byte(&st, &cmd)) {
        size_t cnt = (size_t)(cmd & 0x7Fu) + 1u;
        if (di + cnt > expected) return false;
        if (cmd & 0x80u) {
            uint8_t val = 0;
            if (!b64_next_byte(&st, &val)) return false;
            for (size_t k = 0; k < cnt; k++, di++) {
                size_t p = off + di;
                strips[p / CRLE_STRIP_BYTES][p % CRLE_STRIP_BYTES] = val;
            }
        } else {
            for (size_t k = 0; k < cnt; k++, di++) {
                uint8_t b = 0;
                if (!b64_next_byte(&st, &b)) return false;
                size_t p = off + di;
                strips[p / CRLE_STRIP_BYTES][p % CRLE_STRIP_BYTES] = b;
            }
        }
    }
    if (st.err || di != expected) return false;

    bool new_frame = !meta->active || strcmp(meta->id, id) != 0 || band == -1;
    if (new_frame) {
        meta->band_mask = 0;
        copy_str(meta->id, sizeof(meta->id), id);
    }
    if (has_pal) memcpy(meta->palette, parsed_pal, sizeof(parsed_pal));
    if (title && *title) copy_str(meta->title, sizeof(meta->title), title);
    if (top_act) copy_str(meta->top_act, sizeof(meta->top_act), top_act);
    if (bot_act) copy_str(meta->bot_act, sizeof(meta->bot_act), bot_act);
    if (band == -1) meta->band_mask = 0x0Fu;
    else meta->band_mask |= (uint8_t)(1u << band);
    meta->active = true;
    meta->complete = (meta->band_mask == 0x0Fu);
    meta->received_ms = now_ms;
    meta->expiry_ms = ttl_s > 0 ? (now_ms + (int64_t)ttl_s * 1000LL) : 0;
    return true;
}
