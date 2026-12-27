#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "canvas_rle.c"
#include "space_engine.c"

static void encode_rle_test(const uint8_t *src, size_t n, uint8_t *dst, size_t *out_len)
{
    size_t i = 0, o = 0;
    while (i < n) {
        size_t j = i + 1;
        while (j < n && src[j] == src[i] && (j - i) < 128) j++;
        if (j - i >= 3) {
            dst[o++] = (uint8_t)(0x80u | ((j - i) - 1));
            dst[o++] = src[i];
            i = j;
        } else {
            size_t s = i++;
            while (i < n && (i - s) < 128) {
                if (i + 2 < n && src[i] == src[i + 1] && src[i] == src[i + 2]) break;
                i++;
            }
            dst[o++] = (uint8_t)((i - s) - 1);
            memcpy(dst + o, src + s, i - s);
            o += (i - s);
        }
    }
    *out_len = o;
}

static void b64_encode_test(const uint8_t *in, size_t n, char *out)
{
    static const char tbl[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    size_t o = 0;
    for (size_t i = 0; i < n; i += 3) {
        uint32_t v = ((uint32_t)in[i]) << 16;
        if (i + 1 < n) v |= ((uint32_t)in[i + 1]) << 8;
        if (i + 2 < n) v |= in[i + 2];
        out[o++] = tbl[(v >> 18) & 63];
        out[o++] = tbl[(v >> 12) & 63];
        out[o++] = (i + 1 < n) ? tbl[(v >> 6) & 63] : '=';
        out[o++] = (i + 2 < n) ? tbl[v & 63] : '=';
    }
    out[o] = 0;
}

int main(void)
{
    /* === 1. horizon.canvas_rle tests (full frame + 4-band + malformed rejection) === */
    uint8_t fb[CRLE_FRAME_BYTES];
    uint8_t src[CRLE_FRAME_BYTES];
    for (size_t i = 0; i < sizeof(src); i++) src[i] = (uint8_t)((i / 160) & 0x0F) * 0x11u;

    uint8_t rle[CRLE_FRAME_BYTES * 2];
    size_t rle_len = 0;
    encode_rle_test(src, sizeof(src), rle, &rle_len);
    char *b64 = malloc(rle_len * 2 + 16);
    assert(b64);
    b64_encode_test(rle, rle_len, b64);

    const char *pal96 =
        "0a1426142846233c6439527873ecd4ffbe61fff7dea5cff9"
        "ef51452244663355774466885577996688aa7799bbffffff";
    canvas_rle_meta_t meta = {0};
    memset(fb, 0, sizeof(fb));
    assert(crle_apply_packet(&meta, fb, sizeof(fb), "html_01", "HTML看板", pal96, -1, b64, "重整", "下頁", 1000, 300));
    assert(meta.active && meta.complete && meta.palette[0] == 0x0a1426 && meta.palette[15] == 0xffffff);
    assert(memcmp(fb, src, sizeof(src)) == 0);
    free(b64);

    /* 4-band streaming test */
    canvas_rle_meta_t meta4 = {0};
    memset(fb, 0, sizeof(fb));
    for (int b = 0; b < 4; b++) {
        size_t off = 0, len = 0;
        assert(crle_band_range(b, &off, &len));
        encode_rle_test(src + off, len, rle, &rle_len);
        char *bb = malloc(rle_len * 2 + 16);
        b64_encode_test(rle, rle_len, bb);
        assert(crle_apply_packet(&meta4, fb, sizeof(fb), "html_4band", "分帶HTML", b == 0 ? pal96 : NULL, b, bb, "A", "B", 2000 + b, 0));
        assert(meta4.complete == (b == 3));
        free(bb);
    }
    assert(memcmp(fb, src, sizeof(src)) == 0);

    /* 5-strip zero-fragmentation streaming test (5 x 5,440 B) */
    canvas_rle_meta_t meta5 = {0};
    uint8_t sbuf[CRLE_STRIP_COUNT][CRLE_STRIP_BYTES];
    uint8_t *sptrs[CRLE_STRIP_COUNT] = { sbuf[0], sbuf[1], sbuf[2], sbuf[3], sbuf[4] };
    memset(sbuf, 0, sizeof(sbuf));
    for (int b = 0; b < 4; b++) {
        size_t off = 0, len = 0;
        assert(crle_band_range(b, &off, &len));
        encode_rle_test(src + off, len, rle, &rle_len);
        char *bb = malloc(rle_len * 2 + 16);
        b64_encode_test(rle, rle_len, bb);
        assert(crle_apply_packet_strips(&meta5, sptrs, "html_5strip", "5帶HTML", b == 0 ? pal96 : NULL, b, bb, "A", "B", 2500 + b, 0));
        assert(meta5.complete == (b == 3));
        free(bb);
    }
    for (unsigned s = 0; s < CRLE_STRIP_COUNT; s++) {
        assert(memcmp(sbuf[s], src + s * CRLE_STRIP_BYTES, CRLE_STRIP_BYTES) == 0);
    }

    /* Reject malformed palette / bad Base64 / overflow RLE */
    assert(!crle_apply_packet(&meta, fb, sizeof(fb), "bad", "x", "zzzz", -1, "AAAA", "", "", 3000, 0));
    assert(!crle_apply_packet(&meta, fb, sizeof(fb), "bad", "x", pal96, -1, "!!!", "", "", 3000, 0));
    assert(!crle_apply_packet(&meta, fb, sizeof(fb), "bad", "x", pal96, 5, "AAAA", "", "", 3000, 0));

    /* === 2. horizon.space tests (3 slots, list cursor, privacy cover, staleness) === */
    space_store_t st;
    space_store_init(&st);
    assert(space_store_validate(&st));

    space_slot_t kpi = {
        .mode = SPACE_MODE_KPI, .mood = 2, .item_count = 3, .spark_count = 4,
        .id = "fx", .title = "外匯金價", .source = "TradingView",
        .top_act = "refresh", .bot_act = "next",
        .updated_utc = 1798000000u, .stale_after_s = 1800u,
    };
    strcpy(kpi.items[0].label, "USD/TWD"); strcpy(kpi.items[0].value, "32.48");
    kpi.spark[0] = 20; kpi.spark[1] = 40; kpi.spark[2] = 60; kpi.spark[3] = 80;
    assert(space_upsert(&st, 0, &kpi));
    assert(!space_is_stale(&st.slots[0], 1798001000u));
    assert(space_is_stale(&st.slots[0], 1798002500u));

    space_slot_t lst = {
        .mode = SPACE_MODE_LIST, .mood = 4, .item_count = 2,
        .id = "trip", .title = "出門清單", .source = "Muse",
        .top_act = "check_item",
    };
    strcpy(lst.items[0].id, "passport"); strcpy(lst.items[0].label, "護照・待確認");
    strcpy(lst.items[1].id, "charger");  strcpy(lst.items[1].label, "超長中文標籤測試不應該在八個字就被切斷");
    assert(space_upsert(&st, 1, &lst));

    char act[32]; int item_idx = -1;
    assert(space_handle_button(&st, 1, act, sizeof(act), &item_idx));
    assert(strcmp(act, "check_item") == 0 && item_idx == 0 && st.slots[1].items[0].checked == 1);

    /* FW-04: Re-push same checklist with changed label text -> stable item.id MUST preserve checkmark! */
    strcpy(lst.items[0].label, "護照・已更新狀態");
    assert(space_upsert(&st, 1, &lst));
    assert(st.slots[1].items[0].checked == 1);
    assert(space_upsert_ex(&st, 1, &lst, true));
    assert(st.slots[1].items[0].checked == 0);
    assert(space_handle_button(&st, 1, act, sizeof(act), &item_idx)); /* re-check item 0 */

    /* FW-01 + FW-02: Bottom single-click moves down, exits at last item KEEPING cursor; double-click moves UP! */
    assert(space_list_step(&st, +1) == true && st.slots[1].cursor == 1);
    assert(space_list_step(&st, +1) == false && st.slots[1].cursor == 1); /* cursor persisted! */
    assert(space_list_step(&st, -1) == true && st.slots[1].cursor == 0);
    assert(space_list_step(&st, -1) == false && st.slots[1].cursor == 0); /* at first -> prev page */

    assert(!space_handle_button(&st, 3, act, sizeof(act), &item_idx));
    assert(st.slots[1].cursor == 1);

    /* Privacy cover toggle via top long press (key_id=2) */
    assert(!space_handle_button(&st, 2, act, sizeof(act), &item_idx));
    assert(st.privacy_cover == 1);
    assert(!space_handle_button(&st, 1, act, sizeof(act), &item_idx)); /* blocked while covered */
    assert(!space_handle_button(&st, 2, act, sizeof(act), &item_idx)); /* uncovered */
    assert(st.privacy_cover == 0);

    assert(space_next_slot(&st) && st.active_slot == 0);
    assert(space_clear_slot(&st, 1) && !st.slots[1].active);
    assert(space_store_validate(&st));

    printf("PASS space_and_rle: full+4band RLE / malformed guard / 3-slot Space / privacy / stale\n");
    return 0;
}
