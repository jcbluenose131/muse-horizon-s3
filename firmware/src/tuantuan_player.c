#include "tuantuan_player.h"
#include <string.h>

uint32_t ttan_crc32_update(uint32_t crc, const uint8_t *buf, size_t len)
{
    uint32_t c = ~crc;
    for (size_t i = 0; i < len; i++) {
        c ^= buf[i];
        for (int b = 0; b < 8; b++) {
            c = (c >> 1) ^ (0xEDB88320u & -(c & 1u));
        }
    }
    return ~c;
}

bool ttan_init(ttan_player_t *p, ttan_read_fn read_fn, void *ctx, uint32_t partition_size)
{
    if (!p || !read_fn || partition_size < sizeof(ttan_header_t)) {
        return false;
    }
    memset(p, 0, sizeof(*p));
    p->read_fn = read_fn;
    p->ctx = ctx;
    p->partition_size = partition_size;
    p->loaded_palette_anim = -1;

    if (!read_fn(0, &p->hdr, sizeof(p->hdr), ctx)) {
        return false;
    }
    if (p->hdr.magic != TTAN_MAGIC || p->hdr.version != TTAN_VERSION) {
        return false;
    }
    if (p->hdr.width != TTAN_W || p->hdr.height != TTAN_H || p->hdr.fps == 0 || p->hdr.fps > 30) {
        return false;
    }
    if (p->hdr.total_size <= sizeof(ttan_header_t) || p->hdr.total_size > partition_size) {
        return false;
    }
    for (uint32_t a = 0; a < TTAN_NUM_ANIMS; a++) {
        if (p->hdr.anim_frames[a] == 0 || p->hdr.anim_frames[a] > 300) {
            return false;
        }
        uint32_t table_end = p->hdr.anim_offset[a] + TTAN_PAL_BYTES + 8u * p->hdr.anim_frames[a];
        if (p->hdr.anim_offset[a] < sizeof(ttan_header_t) || table_end > p->hdr.total_size) {
            return false;
        }
    }

    /* Streaming CRC32 verification using a tiny 512 B stack buffer (0 heap). */
    uint8_t chunk[512];
    uint32_t crc = 0;
    uint32_t pos = sizeof(ttan_header_t);
    while (pos < p->hdr.total_size) {
        uint32_t n = p->hdr.total_size - pos;
        if (n > sizeof(chunk)) {
            n = sizeof(chunk);
        }
        if (!read_fn(pos, chunk, n, ctx)) {
            return false;
        }
        crc = ttan_crc32_update(crc, chunk, n);
        pos += n;
    }
    if (crc != p->hdr.payload_crc32) {
        return false;
    }

    p->valid = true;
    p->state = TT_STATE_IDLE;
    p->fallback_state = TT_STATE_IDLE;
    return true;
}

void ttan_set_state(ttan_player_t *p, tt_state_t st, int64_t now_ms, int64_t duration_ms, tt_state_t fallback)
{
    if (!p || !p->valid) {
        return;
    }
    if ((unsigned)st >= TTAN_NUM_ANIMS) {
        st = TT_STATE_IDLE;
    }
    if ((unsigned)fallback >= TTAN_NUM_ANIMS) {
        fallback = TT_STATE_IDLE;
    }
    if (p->state != st) {
        p->state = st;
        p->cur_frame = 0;
        p->last_step_ms = 0; /* force immediate decode on next tick */
    }
    p->fallback_state = fallback;
    p->state_until_ms = duration_ms > 0 ? (now_ms + duration_ms) : 0;
}

bool ttan_tick(ttan_player_t *p, int64_t now_ms)
{
    if (!p || !p->valid) {
        return false;
    }
    if (p->state_until_ms > 0 && now_ms >= p->state_until_ms) {
        p->state = p->fallback_state;
        p->state_until_ms = 0;
        p->cur_frame = 0;
        p->last_step_ms = now_ms;
        return true;
    }
    int64_t frame_ms = 1000 / p->hdr.fps;
    if (p->last_step_ms == 0) {
        p->last_step_ms = now_ms;
        return true;
    }
    if (now_ms - p->last_step_ms < frame_ms) {
        return false;
    }
    p->last_step_ms = now_ms;
    uint16_t fc = p->hdr.anim_frames[p->state];
    p->cur_frame = (uint16_t)((p->cur_frame + 1u) % fc);
    return true;
}

bool ttan_rle_decode_buf(const uint8_t *src, size_t src_len, uint8_t *dst, size_t expected_len)
{
    if (!src || !dst) {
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
            memset(dst + di, src[si++], cnt);
            di += cnt;
        } else {
            if (si + cnt > src_len) {
                return false;
            }
            memcpy(dst + di, src + si, cnt);
            si += cnt;
            di += cnt;
        }
    }
    return di == expected_len;
}

typedef struct {
    ttan_read_fn read_fn;
    void *ctx;
    uint32_t base_off;
    uint32_t total_len;
    uint32_t consumed;
    uint8_t buf[512];
    size_t pos;
    size_t fill;
} rle_stream_t;

static bool stream_byte(rle_stream_t *s, uint8_t *out)
{
    if (s->pos >= s->fill) {
        if (s->consumed >= s->total_len) {
            return false;
        }
        uint32_t rem = s->total_len - s->consumed;
        size_t want = rem > sizeof(s->buf) ? sizeof(s->buf) : rem;
        if (!s->read_fn(s->base_off + s->consumed, s->buf, want, s->ctx)) {
            return false;
        }
        s->consumed += (uint32_t)want;
        s->pos = 0;
        s->fill = want;
    }
    *out = s->buf[s->pos++];
    return true;
}

bool ttan_decode_current(ttan_player_t *p, uint8_t *dst_pixels, size_t dst_cap, bool *palette_changed)
{
    if (palette_changed) {
        *palette_changed = false;
    }
    if (!p || !p->valid || !dst_pixels || dst_cap < TTAN_PIXELS) {
        return false;
    }
    unsigned a = (unsigned)p->state;
    uint16_t fc = p->hdr.anim_frames[a];
    if (p->cur_frame >= fc) {
        p->cur_frame = 0;
    }

    uint32_t aoff = p->hdr.anim_offset[a];
    if (p->loaded_palette_anim != (int)a) {
        if (!p->read_fn(aoff, p->pal_rgb24, TTAN_PAL_BYTES, p->ctx)) {
            return false;
        }
        p->loaded_palette_anim = (int)a;
        if (palette_changed) {
            *palette_changed = true;
        }
    }

    uint32_t foff = 0, flen = 0;
    uint32_t off_pos = aoff + TTAN_PAL_BYTES + 4u * p->cur_frame;
    uint32_t len_pos = aoff + TTAN_PAL_BYTES + 4u * fc + 4u * p->cur_frame;
    if (!p->read_fn(off_pos, &foff, 4, p->ctx) || !p->read_fn(len_pos, &flen, 4, p->ctx)) {
        return false;
    }
    if (flen == 0 || foff < sizeof(ttan_header_t) || foff + flen > p->hdr.total_size) {
        return false;
    }

    rle_stream_t st = {
        .read_fn = p->read_fn,
        .ctx = p->ctx,
        .base_off = foff,
        .total_len = flen,
    };

    size_t di = 0;
    while (st.consumed < st.total_len || st.pos < st.fill) {
        uint8_t cmd = 0;
        if (!stream_byte(&st, &cmd)) {
            return false;
        }
        size_t cnt = (size_t)(cmd & 0x7Fu) + 1u;
        if (di + cnt > TTAN_PIXELS) {
            return false;
        }
        if (cmd & 0x80u) {
            uint8_t val = 0;
            if (!stream_byte(&st, &val)) {
                return false;
            }
            memset(dst_pixels + di, val, cnt);
            di += cnt;
        } else {
            for (size_t k = 0; k < cnt; k++) {
                uint8_t b = 0;
                if (!stream_byte(&st, &b)) {
                    return false;
                }
                dst_pixels[di++] = b;
            }
        }
    }
    return di == TTAN_PIXELS;
}

bool ttan_decode_current_split(ttan_player_t *p, uint8_t *top_pixels, uint8_t *bot_pixels, bool *palette_changed)
{
    if (palette_changed) *palette_changed = false;
    if (!p || !p->valid || !top_pixels || !bot_pixels) return false;

    unsigned a = (unsigned)p->state;
    uint16_t fc = p->hdr.anim_frames[a];
    if (p->cur_frame >= fc) p->cur_frame = 0;

    uint32_t aoff = p->hdr.anim_offset[a];
    if (p->loaded_palette_anim != (int)a) {
        if (!p->read_fn(aoff, p->pal_rgb24, TTAN_PAL_BYTES, p->ctx)) return false;
        p->loaded_palette_anim = (int)a;
        if (palette_changed) *palette_changed = true;
    }

    uint32_t foff = 0, flen = 0;
    uint32_t off_pos = aoff + TTAN_PAL_BYTES + 4u * p->cur_frame;
    uint32_t len_pos = aoff + TTAN_PAL_BYTES + 4u * fc + 4u * p->cur_frame;
    if (!p->read_fn(off_pos, &foff, 4, p->ctx) || !p->read_fn(len_pos, &flen, 4, p->ctx)) return false;
    if (flen == 0 || foff < sizeof(ttan_header_t) || foff + flen > p->hdr.total_size) return false;

    rle_stream_t st = { .read_fn = p->read_fn, .ctx = p->ctx, .base_off = foff, .total_len = flen };
    const size_t half = TTAN_PIXELS / 2; /* 9,800 bytes = 70 rows */
    size_t di = 0;
    while (st.consumed < st.total_len || st.pos < st.fill) {
        uint8_t cmd = 0;
        if (!stream_byte(&st, &cmd)) return false;
        size_t cnt = (size_t)(cmd & 0x7Fu) + 1u;
        if (di + cnt > TTAN_PIXELS) return false;
        if (cmd & 0x80u) {
            uint8_t val = 0;
            if (!stream_byte(&st, &val)) return false;
            for (size_t k = 0; k < cnt; k++, di++) {
                if (di < half) top_pixels[di] = val;
                else bot_pixels[di - half] = val;
            }
        } else {
            for (size_t k = 0; k < cnt; k++, di++) {
                uint8_t b = 0;
                if (!stream_byte(&st, &b)) return false;
                if (di < half) top_pixels[di] = b;
                else bot_pixels[di - half] = b;
            }
        }
    }
    return di == TTAN_PIXELS;
}

bool ttan_decode_current_strips(ttan_player_t *p, uint8_t *strips[TTAN_STRIP_COUNT], bool *palette_changed)
{
    if (palette_changed) *palette_changed = false;
    if (!p || !p->valid || !strips) return false;
    for (unsigned s = 0; s < TTAN_STRIP_COUNT; s++) {
        if (!strips[s]) return false;
    }

    unsigned a = (unsigned)p->state;
    uint16_t fc = p->hdr.anim_frames[a];
    if (p->cur_frame >= fc) p->cur_frame = 0;

    uint32_t aoff = p->hdr.anim_offset[a];
    if (p->loaded_palette_anim != (int)a) {
        if (!p->read_fn(aoff, p->pal_rgb24, TTAN_PAL_BYTES, p->ctx)) return false;
        p->loaded_palette_anim = (int)a;
        if (palette_changed) *palette_changed = true;
    }

    uint32_t foff = 0, flen = 0;
    uint32_t off_pos = aoff + TTAN_PAL_BYTES + 4u * p->cur_frame;
    uint32_t len_pos = aoff + TTAN_PAL_BYTES + 4u * fc + 4u * p->cur_frame;
    if (!p->read_fn(off_pos, &foff, 4, p->ctx) || !p->read_fn(len_pos, &flen, 4, p->ctx)) return false;
    if (flen == 0 || foff < sizeof(ttan_header_t) || foff + flen > p->hdr.total_size) return false;

    rle_stream_t st = { .read_fn = p->read_fn, .ctx = p->ctx, .base_off = foff, .total_len = flen };
    size_t di = 0;
    while (st.consumed < st.total_len || st.pos < st.fill) {
        uint8_t cmd = 0;
        if (!stream_byte(&st, &cmd)) return false;
        size_t cnt = (size_t)(cmd & 0x7Fu) + 1u;
        if (di + cnt > TTAN_PIXELS) return false;
        if (cmd & 0x80u) {
            uint8_t val = 0;
            if (!stream_byte(&st, &val)) return false;
            for (size_t k = 0; k < cnt; k++, di++) {
                strips[di / TTAN_STRIP_PIXELS][di % TTAN_STRIP_PIXELS] = val;
            }
        } else {
            for (size_t k = 0; k < cnt; k++, di++) {
                uint8_t b = 0;
                if (!stream_byte(&st, &b)) return false;
                strips[di / TTAN_STRIP_PIXELS][di % TTAN_STRIP_PIXELS] = b;
            }
        }
    }
    return di == TTAN_PIXELS;
}
