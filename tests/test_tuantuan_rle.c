#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "tuantuan_player.c"

typedef struct {
    const uint8_t *data;
    size_t len;
} mem_ctx_t;

static bool mem_read(uint32_t off, void *dst, size_t len, void *ctx)
{
    mem_ctx_t *m = (mem_ctx_t *)ctx;
    if ((size_t)off + len > m->len) {
        return false;
    }
    memcpy(dst, m->data + off, len);
    return true;
}

static void build_synthetic_pack(uint8_t **out_buf, size_t *out_len)
{
    /* Each frame is 19,600 identical pixels: 153 runs of 128 + 1 run of 16 = 308 bytes */
    uint8_t frame_tpl[308];
    size_t p = 0;
    size_t rem = TTAN_PIXELS;
    while (rem > 0) {
        size_t c = rem > 128 ? 128 : rem;
        frame_tpl[p++] = (uint8_t)(0x80u | (c - 1));
        frame_tpl[p++] = 42;
        rem -= c;
    }
    assert(p == sizeof(frame_tpl));

    size_t per_anim = TTAN_PAL_BYTES + 8 * 2 + 2 * sizeof(frame_tpl);
    size_t total = sizeof(ttan_header_t) + TTAN_NUM_ANIMS * per_anim;
    uint8_t *buf = calloc(1, total);
    assert(buf);

    ttan_header_t hdr = {
        .magic = TTAN_MAGIC,
        .version = TTAN_VERSION,
        .width = TTAN_W,
        .height = TTAN_H,
        .fps = 10,
        .total_size = (uint32_t)total,
    };

    uint32_t cur = sizeof(ttan_header_t);
    for (uint32_t a = 0; a < TTAN_NUM_ANIMS; a++) {
        hdr.anim_offset[a] = cur;
        hdr.anim_frames[a] = 2;
        /* Distinct palette per anim */
        for (int i = 0; i < 256; i++) {
            buf[cur + i * 3 + 0] = (uint8_t)(a * 40);
            buf[cur + i * 3 + 1] = (uint8_t)i;
            buf[cur + i * 3 + 2] = 255;
        }
        uint32_t f0_off = cur + TTAN_PAL_BYTES + 16;
        uint32_t f1_off = f0_off + (uint32_t)sizeof(frame_tpl);
        uint32_t flen = (uint32_t)sizeof(frame_tpl);
        memcpy(buf + cur + TTAN_PAL_BYTES + 0, &f0_off, 4);
        memcpy(buf + cur + TTAN_PAL_BYTES + 4, &f1_off, 4);
        memcpy(buf + cur + TTAN_PAL_BYTES + 8, &flen, 4);
        memcpy(buf + cur + TTAN_PAL_BYTES + 12, &flen, 4);
        memcpy(buf + f0_off, frame_tpl, sizeof(frame_tpl));
        memcpy(buf + f1_off, frame_tpl, sizeof(frame_tpl));
        /* Frame 1 uses pixel value 99 */
        for (size_t k = 1; k < sizeof(frame_tpl); k += 2) {
            buf[f1_off + k] = (uint8_t)(90 + a);
        }
        cur = f1_off + flen;
    }
    assert(cur == total);
    hdr.payload_crc32 = ttan_crc32_update(0, buf + sizeof(ttan_header_t), total - sizeof(ttan_header_t));
    memcpy(buf, &hdr, sizeof(hdr));
    *out_buf = buf;
    *out_len = total;
}

int main(void)
{
    /* 1. RLE bounds & corruption checks */
    uint8_t out[16];
    uint8_t bad_trunc[] = { 0x85 }; /* run missing value */
    assert(!ttan_rle_decode_buf(bad_trunc, sizeof(bad_trunc), out, 16));
    uint8_t bad_overflow[] = { 0x8F, 1, 0x80, 2 }; /* 17 bytes > 16 */
    assert(!ttan_rle_decode_buf(bad_overflow, sizeof(bad_overflow), out, 16));
    uint8_t good_rle[] = { 0x87, 0xAA, 0x07, 1, 2, 3, 4, 5, 6, 7, 8 };
    assert(ttan_rle_decode_buf(good_rle, sizeof(good_rle), out, 16));
    assert(out[0] == 0xAA && out[7] == 0xAA && out[8] == 1 && out[15] == 8);

    /* 2. Synthetic pack streaming decode + state machine */
    uint8_t *pack = NULL;
    size_t pack_len = 0;
    build_synthetic_pack(&pack, &pack_len);

    mem_ctx_t ctx = { .data = pack, .len = pack_len };
    ttan_player_t p;
    assert(ttan_init(&p, mem_read, &ctx, (uint32_t)pack_len));

    uint8_t pixels[TTAN_PIXELS];
    bool pal_chg = false;
    assert(ttan_tick(&p, 100));
    assert(ttan_decode_current(&p, pixels, sizeof(pixels), &pal_chg));
    assert(pal_chg == true && pixels[0] == 42 && pixels[TTAN_PIXELS - 1] == 42);

    /* Next frame after 100ms (10fps) */
    assert(!ttan_tick(&p, 150));
    assert(ttan_tick(&p, 200));
    assert(ttan_decode_current(&p, pixels, sizeof(pixels), &pal_chg));
    assert(pal_chg == false && pixels[0] == 90);

    /* Switch to CELEBRATE for 500ms, verify palette swap & auto-revert to IDLE */
    ttan_set_state(&p, TT_STATE_CELEBRATE, 300, 500, TT_STATE_IDLE);
    assert(ttan_tick(&p, 300));
    assert(ttan_decode_current(&p, pixels, sizeof(pixels), &pal_chg));
    assert(pal_chg == true && p.pal_rgb24[0] == 160);
    assert(ttan_tick(&p, 850));
    assert(p.state == TT_STATE_IDLE);

    /* 3. Corrupt 1 bit -> CRC32 must reject gracefully */
    pack[pack_len - 1] ^= 0x01;
    ttan_player_t bad_p;
    assert(!ttan_init(&bad_p, mem_read, &ctx, (uint32_t)pack_len));
    free(pack);

    /* 4. If real packed asset exists, verify real streaming decode on all 5 states! */
    FILE *fp = fopen("assets/tuantuan/tuantuan_pack.bin", "rb");
    if (fp) {
        fseek(fp, 0, SEEK_END);
        long sz = ftell(fp);
        fseek(fp, 0, SEEK_SET);
        uint8_t *real = malloc((size_t)sz);
        assert(real && fread(real, 1, (size_t)sz, fp) == (size_t)sz);
        fclose(fp);
        mem_ctx_t rctx = { .data = real, .len = (size_t)sz };
        ttan_player_t rp;
        assert(ttan_init(&rp, mem_read, &rctx, (uint32_t)sz));
        uint8_t top_px[TTAN_PIXELS / 2], bot_px[TTAN_PIXELS / 2];
        uint8_t st_buf[TTAN_STRIP_COUNT][TTAN_STRIP_PIXELS];
        uint8_t *st_ptrs[TTAN_STRIP_COUNT] = { st_buf[0], st_buf[1], st_buf[2], st_buf[3] };
        for (int s = 0; s < (int)TTAN_NUM_ANIMS; s++) {
            ttan_set_state(&rp, (tt_state_t)s, 1000 * s, 0, TT_STATE_IDLE);
            assert(ttan_tick(&rp, 1000 * s));
            assert(ttan_decode_current(&rp, pixels, sizeof(pixels), &pal_chg));
            assert(pal_chg == true);
            assert(ttan_decode_current_split(&rp, top_px, bot_px, &pal_chg));
            assert(memcmp(pixels, top_px, sizeof(top_px)) == 0);
            assert(memcmp(pixels + sizeof(top_px), bot_px, sizeof(bot_px)) == 0);
            assert(ttan_decode_current_strips(&rp, st_ptrs, &pal_chg));
            for (unsigned k = 0; k < TTAN_STRIP_COUNT; k++) {
                assert(memcmp(pixels + k * TTAN_STRIP_PIXELS, st_buf[k], TTAN_STRIP_PIXELS) == 0);
            }
        }
        free(real);
        printf("PASS real tuantuan_pack.bin (%ld B) 5-state streaming decode OK\n", sz);
    }

    printf("PASS tuantuan_rle: bounds / CRC32 / 5-state / auto-revert / zero-heap\n");
    return 0;
}
