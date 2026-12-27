#include "horizon_v2_rt.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdatomic.h>

#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_partition.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/portmacro.h"
#include "freertos/task.h"
#include "lvgl.h"
#include "noise_control.h"
#include "nvs.h"

/* External symbols from SDK & Horizon desk.h */
extern void muse_state_set_asleep(bool asleep);
extern void muse_state_poke(void);
extern const lv_font_t *hv2_caption_font(void);

/* Drawing helpers exported by runner.c (which includes desk.h) */
extern void hv2_i4_clear(void);
extern void hv2_i4_box(int x, int y, int w, int h, int color);
extern void hv2_i4_label(int x, int y, int sz, int color, const char *s);
extern void hv2_i4_line(int x0, int y0, int x1, int y1, int color);

static const char *V2TAG = "hv2";

static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static bool s_inited;

/* 1. TuanTuan 256-color Flash-Streamed Player (hardware DROM mmap — ZERO cache disable!) */
static const esp_partition_t *s_files_part;
static const void *s_tt_mmap;
static esp_partition_mmap_handle_t s_tt_mmap_handle;
static uint32_t s_tt_mmap_len;
static ttan_player_t s_tt;
static lv_obj_t *s_tt_root;
static lv_obj_t *s_tt_canvas[TTAN_STRIP_COUNT]; /* 4 strips x 140x35 (5.78 KiB each!) */
static lv_obj_t *s_tt_top_lbl;
static lv_obj_t *s_tt_time_lbl;
static lv_obj_t *s_tt_sec_lbl;
static lv_obj_t *s_tt_sub_lbl;
static lv_obj_t *s_tt_city_lbl;
static lv_obj_t *s_tt_hint_lbl;
static uint8_t *s_tt_i8[TTAN_STRIP_COUNT]; /* 1024 B palette + 4900 B pixels = 5,924 B per strip */
static int64_t s_tt_last_text_ms;

/* 2. HTML Visual Frame (horizon.canvas_rle) */
static canvas_rle_meta_t s_crle;
static uint8_t *s_crle_strips[CRLE_STRIP_COUNT]; /* bound to runner's 5 x 5,440 B I4 strips */
static atomic_bool s_crle_request_i4;
static atomic_int s_jump_page = ATOMIC_VAR_INIT(-1);
static bool s_crle_dirty;
static char s_crle_req_id[81];
static noise_ctrl_session_generation_t s_crle_gen;
static bool s_crle_await_btn;
static int s_crle_pending_choice; /* 1=top, 2=bot, 3=dismiss */

/* 3. Native Micro-Space Store (static ~2.2 KB + NVS) */
static space_store_t s_space;

/* 4. Voice Router & Custom Personal DTW Wakeword (<2 KB static) */
static voice_router_t s_vr;
static ww_dtw_t s_ww;

/* 5. Smart Home Bridge Allowlist (<1 KB static + NVS) */
static bridge_store_t s_bridge;
static bridge_enroll_t s_enroll;
static noise_ctrl_session_generation_t s_enroll_gen;
static int s_enroll_result; /* 0=none, 1=approved, 2=rejected, 3=expired */
static int s_bridge_cursor;
static atomic_bool s_bridge_http_busy;
static char s_bridge_last_status[48];

/* 6. Full-CJK LVGL Overlay for Pages 1(Chat), 2(Translate), 9(Space) & 10(Bridge) */
static lv_obj_t *s_lv_root;
static lv_obj_t *s_lv_bar;
static lv_obj_t *s_lv_hdr;
static lv_obj_t *s_lv_src;
static lv_obj_t *s_lv_body;
static lv_obj_t *s_lv_rows[SPACE_MAX_ITEMS];
static lv_obj_t *s_lv_row_lbl[SPACE_MAX_ITEMS];
static lv_obj_t *s_lv_foot_l;
static lv_obj_t *s_lv_foot_r;
static int s_lv_kind; /* 0=none, 1=space, 2=bridge, 3=chat, 4=translate */
static int64_t s_lv_last_ms;

/* 7. Muse Chat & Bilingual Translate State (<900 B static RAM, 0 heap) */
static char s_chat_user[96];
static char s_chat_reply[384];
static char s_chat_state[24] = "待命中";
static int  s_chat_offset;
static int  s_tr_pair; /* 0=中↔越, 1=中↔日, 2=中↔英 */
static char s_tr_src[128];
static char s_tr_dst[160];
static char s_tr_note[96];

static void str_copy_z(char *dst, size_t cap, const char *src)
{
    if (!dst || cap == 0) return;
    snprintf(dst, cap, "%s", src ? src : "");
}

static bool part_read_cb(uint32_t offset, void *dst, size_t len, void *ctx)
{
    if (s_tt_mmap) {
        if (offset > s_tt_mmap_len || len > s_tt_mmap_len - offset) return false;
        memcpy(dst, (const uint8_t *)s_tt_mmap + offset, len);
        return true;
    }
    const esp_partition_t *part = (const esp_partition_t *)ctx;
    if (!part || offset + len > part->size) return false;
    return esp_partition_read(part, offset, dst, len) == ESP_OK;
}

static void save_blob_nvs(const char *ns, const char *key, const void *data, size_t len)
{
    nvs_handle_t h;
    if (nvs_open(ns, NVS_READWRITE, &h) == ESP_OK) {
        if (nvs_set_blob(h, key, data, len) == ESP_OK) nvs_commit(h);
        nvs_close(h);
    }
}

static bool load_blob_nvs(const char *ns, const char *key, void *dst, size_t expected_len)
{
    nvs_handle_t h;
    if (nvs_open(ns, NVS_READONLY, &h) != ESP_OK) return false;
    size_t sz = expected_len;
    bool ok = (nvs_get_blob(h, key, dst, &sz) == ESP_OK && sz == expected_len);
    nvs_close(h);
    return ok;
}

void hv2_init_once(void)
{
    if (s_inited) return;
    s_inited = true;

    /* 1. Probe & DROM-mmap TTAN TuanTuan animation pack in unused 4 MiB `files` partition */
    s_files_part = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_LITTLEFS, "files");
    if (s_files_part) {
        ttan_header_t probe = {0};
        if (esp_partition_read(s_files_part, 0, &probe, sizeof(probe)) == ESP_OK &&
            probe.magic == TTAN_MAGIC && probe.total_size > sizeof(probe) &&
            probe.total_size <= s_files_part->size) {
            if (esp_partition_mmap(s_files_part, 0, probe.total_size, ESP_PARTITION_MMAP_DATA,
                                   &s_tt_mmap, &s_tt_mmap_handle) == ESP_OK) {
                s_tt_mmap_len = probe.total_size;
                ESP_LOGI(V2TAG, "TUANTUAN MMAP OK: %u B mapped to DROM (0 cache-disable)", (unsigned)s_tt_mmap_len);
            } else {
                ESP_LOGW(V2TAG, "TUANTUAN MMAP failed; skipping pack to avoid SPI cache lock");
            }
        }
        if (s_tt_mmap && ttan_init(&s_tt, part_read_cb, (void *)s_files_part, s_tt_mmap_len)) {
            int64_t now = esp_timer_get_time() / 1000;
            ttan_set_state(&s_tt, TT_STATE_WAKE, now, 3000, TT_STATE_IDLE);
            ESP_LOGI(V2TAG, "TUANTUAN PACK OK: %ux%u @ %ufps (%u B, CRC=%08x)",
                     s_tt.hdr.width, s_tt.hdr.height, s_tt.hdr.fps,
                     (unsigned)s_tt.hdr.total_size, (unsigned)s_tt.hdr.payload_crc32);
        } else {
            ESP_LOGW(V2TAG, "No valid TTAN pack in `files` partition; fallback to Horizon sunrise");
        }
    }

    /* 2. Load Space store from NVS */
    space_store_init(&s_space);
    space_store_t tmp_sp;
    if (load_blob_nvs("hor_space", "store", &tmp_sp, sizeof(tmp_sp)) && space_store_validate(&tmp_sp)) {
        s_space = tmp_sp;
        ESP_LOGI(V2TAG, "SPACE NVS LOADED (active=%u)", s_space.active_slot);
    }

    /* 3. Init Voice Router & Personal DTW Wakeword */
#if CONFIG_MUSE_TDS3_PDM
    vr_init(&s_vr, true);
#else
    vr_init(&s_vr, false);
#endif
    ww_dtw_init(&s_ww);
    ww_store_t tmp_ww;
    if (load_blob_nvs("ww_tpl", "dtw", &tmp_ww, sizeof(tmp_ww)) && tmp_ww.magic == WW_MAGIC) {
        s_ww.store = tmp_ww;
        ESP_LOGI(V2TAG, "WW_DTW LOADED (%u templates)", s_ww.store.count);
    }

    /* 4. Load Smart Home Bridge Allowlist from NVS */
    bridge_store_init(&s_bridge);
    bridge_store_t tmp_br;
    if (load_blob_nvs("bridge_wl", "devs", &tmp_br, sizeof(tmp_br)) && tmp_br.magic == BRIDGE_STORE_MAGIC) {
        s_bridge = tmp_br;
        ESP_LOGI(V2TAG, "BRIDGE NVS LOADED (%u devices)", s_bridge.count);
    }
}

bool hv2_has_tuantuan(void) { return s_tt.valid; }

void hv2_tt_event(tt_state_t st, int64_t duration_ms, tt_state_t fallback)
{
    if (!s_tt.valid) return;
    int64_t now = esp_timer_get_time() / 1000;
    portENTER_CRITICAL(&s_lock);
    ttan_set_state(&s_tt, st, now, duration_ms, fallback);
    portEXIT_CRITICAL(&s_lock);
}

void hv2_notify_muse_card(void) { hv2_tt_event(TT_STATE_WAKE, 2500, TT_STATE_IDLE); }
void hv2_notify_muse_done(void) { hv2_tt_event(TT_STATE_CELEBRATE, 4500, TT_STATE_IDLE); }

bool hv2_needs_ram_yield(void)
{
    return vr_needs_canvas_yield(&s_vr) || atomic_load(&s_bridge_http_busy);
}

/* Bind live_panel's 5 x 5,440 B I4 strips so horizon.canvas_rle writes with ZERO extra heap */
void hv2_bind_i4_strips(uint8_t *strips[CRLE_STRIP_COUNT])
{
    portENTER_CRITICAL(&s_lock);
    for (unsigned i = 0; i < CRLE_STRIP_COUNT; i++) {
        s_crle_strips[i] = strips ? strips[i] : NULL;
    }
    portEXIT_CRITICAL(&s_lock);
}

/* ---------- TuanTuan 256-Color Default Home (Page 0, 4x5.78 KiB Split I8 Strips) ---------- */

void hv2_tt_home_hide(void)
{
    if (s_tt_root) {
        lv_obj_delete(s_tt_root);
        s_tt_root = NULL;
        for (unsigned i = 0; i < TTAN_STRIP_COUNT; i++) s_tt_canvas[i] = NULL;
        s_tt_top_lbl = s_tt_time_lbl = s_tt_sec_lbl = s_tt_sub_lbl = s_tt_city_lbl = s_tt_hint_lbl = NULL;
    }
    for (unsigned i = 0; i < TTAN_STRIP_COUNT; i++) {
        if (s_tt_i8[i]) { free(s_tt_i8[i]); s_tt_i8[i] = NULL; }
    }
    s_tt.loaded_palette_anim = -1;
}

bool hv2_tt_home_tick(int64_t ms, time_t utc, int place, int temp_c, int humid, bool wx_fresh,
                      const char *city_name, bool focus_running, int64_t focus_left_ms, bool flag_due)
{
    if (!s_tt.valid) return false;
    if (hv2_needs_ram_yield()) {
        hv2_tt_home_hide();
        return false;
    }
    if (!s_tt_root) {
        size_t strip_sz = 1024 + TTAN_STRIP_PIXELS; /* 5,924 B per 140x35 strip (always fits!) */
        if (heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT) < strip_sz + 128 ||
            esp_get_free_heap_size() < 34000) {
            return false;
        }
        bool alloc_ok = true;
        for (unsigned i = 0; i < TTAN_STRIP_COUNT; i++) {
            s_tt_i8[i] = heap_caps_calloc(1, strip_sz, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
            if (!s_tt_i8[i]) { alloc_ok = false; break; }
        }
        if (!alloc_ok) {
            hv2_tt_home_hide();
            return false;
        }

        s_tt_root = lv_obj_create(lv_layer_top());
        if (!s_tt_root) {
            hv2_tt_home_hide();
            return false;
        }
        lv_obj_remove_style_all(s_tt_root);
        lv_obj_set_size(s_tt_root, 320, 170);
        lv_obj_set_pos(s_tt_root, 0, 0);
        lv_obj_set_style_bg_color(s_tt_root, lv_color_hex(0x0A1426), 0);
        lv_obj_set_style_bg_opa(s_tt_root, LV_OPA_COVER, 0);
        lv_obj_remove_flag(s_tt_root, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
        lv_obj_move_foreground(s_tt_root);

        const lv_font_t *cjk = hv2_caption_font();

        for (unsigned i = 0; i < TTAN_STRIP_COUNT; i++) {
            s_tt_canvas[i] = lv_canvas_create(s_tt_root);
            lv_canvas_set_buffer(s_tt_canvas[i], s_tt_i8[i], TTAN_W, TTAN_STRIP_ROWS, LV_COLOR_FORMAT_I8);
            lv_obj_set_pos(s_tt_canvas[i], 176, 15 + (int)(i * TTAN_STRIP_ROWS));
            lv_obj_remove_flag(s_tt_canvas[i], LV_OBJ_FLAG_CLICKABLE);
        }

        /* Left half typography */
        s_tt_top_lbl = lv_label_create(s_tt_root);
        lv_obj_set_pos(s_tt_top_lbl, 8, 8);
        lv_obj_set_style_text_font(s_tt_top_lbl, cjk, 0);
        lv_obj_set_style_text_color(s_tt_top_lbl, lv_color_hex(0x73ECD4), 0);

        s_tt_time_lbl = lv_label_create(s_tt_root);
        lv_obj_set_pos(s_tt_time_lbl, 8, 40);
        lv_obj_set_style_text_font(s_tt_time_lbl, &lv_font_montserrat_28, 0);
        lv_obj_set_style_text_color(s_tt_time_lbl, lv_color_hex(0xFFF7DE), 0);

        s_tt_sec_lbl = lv_label_create(s_tt_root);
        lv_obj_set_pos(s_tt_sec_lbl, 118, 48);
        lv_obj_set_style_text_font(s_tt_sec_lbl, cjk, 0);
        lv_obj_set_style_text_color(s_tt_sec_lbl, lv_color_hex(0xFFBE61), 0);

        s_tt_sub_lbl = lv_label_create(s_tt_root);
        lv_obj_set_pos(s_tt_sub_lbl, 8, 92);
        lv_obj_set_width(s_tt_sub_lbl, 166);
        lv_label_set_long_mode(s_tt_sub_lbl, LV_LABEL_LONG_MODE_CLIP);
        lv_obj_set_style_text_font(s_tt_sub_lbl, cjk, 0);
        lv_obj_set_style_text_color(s_tt_sub_lbl, lv_color_hex(0xA5CFF9), 0);

        s_tt_city_lbl = lv_label_create(s_tt_root);
        lv_obj_set_pos(s_tt_city_lbl, 8, 118);
        lv_obj_set_width(s_tt_city_lbl, 166);
        lv_label_set_long_mode(s_tt_city_lbl, LV_LABEL_LONG_MODE_CLIP);
        lv_obj_set_style_text_font(s_tt_city_lbl, cjk, 0);
        lv_obj_set_style_text_color(s_tt_city_lbl, lv_color_hex(0x88B2DC), 0);

        s_tt_hint_lbl = lv_label_create(s_tt_root);
        lv_obj_set_pos(s_tt_hint_lbl, 8, 146);
        lv_obj_set_style_text_font(s_tt_hint_lbl, cjk, 0);
        lv_obj_set_style_text_color(s_tt_hint_lbl, lv_color_hex(0x73ECD4), 0);

        s_tt.loaded_palette_anim = -1;
        s_tt.last_step_ms = 0;
        s_tt_last_text_ms = 0;
        ESP_LOGI(V2TAG, "TUANTUAN HOME 1 FREE=%u LARGEST=%u",
                 (unsigned)esp_get_free_heap_size(),
                 (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
    }

    /* Drive real state: if Pomodoro running and currently IDLE, show WORK */
    portENTER_CRITICAL(&s_lock);
    if (focus_running && s_tt.state == TT_STATE_IDLE) {
        ttan_set_state(&s_tt, TT_STATE_WORK, ms, 0, TT_STATE_IDLE);
    } else if (!focus_running && s_tt.state == TT_STATE_WORK && s_tt.state_until_ms == 0) {
        ttan_set_state(&s_tt, TT_STATE_IDLE, ms, 0, TT_STATE_IDLE);
    }
    bool step = ttan_tick(&s_tt, ms);
    portEXIT_CRITICAL(&s_lock);

    /* Keep USB desk clock awake (prevent 2-min auto-sleep blanking TuanTuan) */
    static int64_t last_poke_ms;
    if (ms - last_poke_ms >= 30000 || last_poke_ms == 0) {
        last_poke_ms = ms;
        muse_state_poke();
    }

    if (step) {
        bool pal_chg = false;
        uint8_t *px[TTAN_STRIP_COUNT];
        for (unsigned s = 0; s < TTAN_STRIP_COUNT; s++) px[s] = s_tt_i8[s] + 1024;
        if (ttan_decode_current_strips(&s_tt, px, &pal_chg)) {
            if (pal_chg) {
                for (int i = 0; i < 256; i++) {
                    lv_color32_t c = {
                        .red = s_tt.pal_rgb24[i * 3 + 0],
                        .green = s_tt.pal_rgb24[i * 3 + 1],
                        .blue = s_tt.pal_rgb24[i * 3 + 2],
                        .alpha = 255
                    };
                    for (unsigned s = 0; s < TTAN_STRIP_COUNT; s++) {
                        lv_canvas_set_palette(s_tt_canvas[s], i, c);
                    }
                }
                ESP_LOGI(V2TAG, "TUANTUAN PAL+FRAME OK anim=%d frame=%u", (int)s_tt.state, (unsigned)s_tt.cur_frame);
            }
            for (unsigned s = 0; s < TTAN_STRIP_COUNT; s++) {
                lv_obj_invalidate(s_tt_canvas[s]);
            }
        }
    }

    if (ms - s_tt_last_text_ms >= 500 || s_tt_last_text_ms == 0) {
        s_tt_last_text_ms = ms;
        bool synced = utc > 1700000000;
        char b[64];

        if (flag_due) {
            lv_label_set_text(s_tt_top_lbl, "提醒時間到! 上鍵清");
            lv_obj_set_style_text_color(s_tt_top_lbl, lv_color_hex(0xFFBE61), 0);
        } else if (focus_running) {
            int rem_m = (int)(focus_left_ms / 60000);
            int rem_s = (int)((focus_left_ms / 1000) % 60);
            snprintf(b, sizeof(b), "專注中 %02d:%02d", rem_m, rem_s);
            lv_label_set_text(s_tt_top_lbl, b);
            lv_obj_set_style_text_color(s_tt_top_lbl, lv_color_hex(0xFFBE61), 0);
        } else {
            snprintf(b, sizeof(b), "Muse在線 %s", city_name ? city_name : "");
            lv_label_set_text(s_tt_top_lbl, b);
            lv_obj_set_style_text_color(s_tt_top_lbl, lv_color_hex(0x73ECD4), 0);
        }

        if (synced) {
            time_t local = utc + (7 + place) * 3600;
            struct tm h;
            gmtime_r(&local, &h);
            snprintf(b, sizeof(b), "%02d:%02d", h.tm_hour, h.tm_min);
            lv_label_set_text(s_tt_time_lbl, b);
            snprintf(b, sizeof(b), "%02d", h.tm_sec);
            lv_label_set_text(s_tt_sec_lbl, b);
            if (wx_fresh) {
                snprintf(b, sizeof(b), "%02d/%02d %dC %d%%", h.tm_mon + 1, h.tm_mday, temp_c, humid);
            } else {
                snprintf(b, sizeof(b), "%02d/%02d 氣象更新中", h.tm_mon + 1, h.tm_mday);
            }
            lv_label_set_text(s_tt_sub_lbl, b);

            time_t t1 = utc + (7 + (place + 1) % 3) * 3600;
            time_t t2 = utc + (7 + (place + 2) % 3) * 3600;
            struct tm h1, h2;
            gmtime_r(&t1, &h1); gmtime_r(&t2, &h2);
            static const char *cn[3] = { "胡志明", "臺北", "東京" };
            snprintf(b, sizeof(b), "%s%02d:%02d %s%02d:%02d",
                     cn[(place + 1) % 3], h1.tm_hour, h1.tm_min,
                     cn[(place + 2) % 3], h2.tm_hour, h2.tm_min);
            lv_label_set_text(s_tt_city_lbl, b);
        } else {
            lv_label_set_text(s_tt_time_lbl, "--:--");
            lv_label_set_text(s_tt_sec_lbl, "");
            lv_label_set_text(s_tt_sub_lbl, "等待網路校時");
            lv_label_set_text(s_tt_city_lbl, "");
        }
        lv_label_set_text(s_tt_hint_lbl, "上鍵換城  下鍵換頁");
    }
    return true;
}

/* ---------- HTML Visual Frame (horizon.canvas_rle) ---------- */

bool hv2_crle_wants_screen(void)
{
    int64_t now = esp_timer_get_time() / 1000;
    portENTER_CRITICAL(&s_lock);
    if (s_crle.active && s_crle.expiry_ms > 0 && now >= s_crle.expiry_ms) {
        s_crle.active = false;
        s_crle.complete = false;
    }
    bool w = s_crle.active && s_crle.complete;
    portEXIT_CRITICAL(&s_lock);
    return w;
}

bool hv2_crle_wants_i4_bind(void)
{
    return atomic_load(&s_crle_request_i4) || hv2_crle_wants_screen();
}

int hv2_take_jump_page(void)
{
    return atomic_exchange(&s_jump_page, -1);
}

bool hv2_crle_render_into(uint8_t *fb_buf, uint32_t out_pal[16])
{
    if (!fb_buf || !out_pal) return false;
    portENTER_CRITICAL(&s_lock);
    bool ok = s_crle.active && s_crle.complete;
    if (ok) {
        memcpy(out_pal, s_crle.palette, sizeof(s_crle.palette));
        s_crle_dirty = false;
    }
    portEXIT_CRITICAL(&s_lock);
    return ok;
}

bool hv2_crle_handle_key(int cmd, int64_t ms)
{
    if (!hv2_crle_wants_screen()) return false;
    /* cmd: 1=bot short, 2=top short, 3=top long, 4=bot long */
    if (cmd == 4) {
        /* Bottom long press always exits HTML view back to Home */
        portENTER_CRITICAL(&s_lock);
        s_crle.active = false;
        s_crle.complete = false;
        if (s_crle_await_btn) s_crle_pending_choice = 3;
        portEXIT_CRITICAL(&s_lock);
        return true;
    }
    if ((cmd == 2 && s_crle.top_act[0]) || (cmd == 1 && s_crle.bot_act[0])) {
        portENTER_CRITICAL(&s_lock);
        if (s_crle_await_btn) {
            s_crle_pending_choice = (cmd == 2) ? 1 : 2;
        }
        portEXIT_CRITICAL(&s_lock);
        hv2_notify_muse_done();
        return true;
    }
    if (cmd == 1) {
        /* No bot_act -> bottom short press dismisses HTML frame to normal pages */
        portENTER_CRITICAL(&s_lock);
        s_crle.active = false;
        portEXIT_CRITICAL(&s_lock);
        return true;
    }
    return false;
}

/* ---------- Full-CJK LVGL Pages (Page 6: Muse Space, Page 7: Smart Home Bridge) ---------- */

void hv2_lv_page_hide(void)
{
    if (s_lv_root) {
        lv_obj_delete(s_lv_root);
        s_lv_root = NULL;
        s_lv_bar = s_lv_hdr = s_lv_src = s_lv_body = s_lv_foot_l = s_lv_foot_r = NULL;
        for (int i = 0; i < SPACE_MAX_ITEMS; i++) {
            s_lv_rows[i] = NULL;
            s_lv_row_lbl[i] = NULL;
        }
    }
    s_lv_kind = 0;
    s_lv_last_ms = 0;
}

static void lv_rows_set_visible(bool show_rows)
{
    if (!s_lv_root) return;
    if (show_rows) {
        lv_obj_add_flag(s_lv_body, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_remove_flag(s_lv_body, LV_OBJ_FLAG_HIDDEN);
        for (int i = 0; i < SPACE_MAX_ITEMS; i++) {
            if (s_lv_rows[i]) lv_obj_add_flag(s_lv_rows[i], LV_OBJ_FLAG_HIDDEN);
        }
    }
}

static void lv_page_set_footer(const char *left, const char *right)
{
    if (s_lv_foot_l) lv_label_set_text(s_lv_foot_l, left ? left : "");
    if (s_lv_foot_r) lv_label_set_text(s_lv_foot_r, right ? right : "");
}

static bool lv_page_ensure(int kind, uint32_t bar_hex)
{
    if (!s_lv_root) {
        s_lv_root = lv_obj_create(lv_layer_top());
        if (!s_lv_root) return false;
        lv_obj_remove_style_all(s_lv_root);
        lv_obj_set_size(s_lv_root, 320, 170);
        lv_obj_set_pos(s_lv_root, 0, 0);
        lv_obj_set_style_bg_color(s_lv_root, lv_color_hex(0x0A1426), 0);
        lv_obj_set_style_bg_opa(s_lv_root, LV_OPA_COVER, 0);
        lv_obj_remove_flag(s_lv_root, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
        lv_obj_move_foreground(s_lv_root);

        const lv_font_t *cjk = hv2_caption_font();

        s_lv_bar = lv_obj_create(s_lv_root);
        lv_obj_remove_style_all(s_lv_bar);
        lv_obj_set_size(s_lv_bar, 320, 26);
        lv_obj_set_pos(s_lv_bar, 0, 0);
        lv_obj_set_style_bg_opa(s_lv_bar, LV_OPA_COVER, 0);
        lv_obj_remove_flag(s_lv_bar, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);

        s_lv_hdr = lv_label_create(s_lv_bar);
        lv_obj_set_pos(s_lv_hdr, 8, 4);
        lv_obj_set_width(s_lv_hdr, 224);
        lv_label_set_long_mode(s_lv_hdr, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_style_text_font(s_lv_hdr, cjk, 0);
        lv_obj_set_style_text_color(s_lv_hdr, lv_color_hex(0xFFF7DE), 0);

        s_lv_src = lv_label_create(s_lv_bar);
        lv_obj_align(s_lv_src, LV_ALIGN_RIGHT_MID, -8, 0);
        lv_obj_set_style_text_font(s_lv_src, cjk, 0);
        lv_obj_set_style_text_color(s_lv_src, lv_color_hex(0xFFBE61), 0);

        s_lv_body = lv_label_create(s_lv_root);
        lv_obj_set_pos(s_lv_body, 10, 32);
        lv_obj_set_width(s_lv_body, 300);
        lv_label_set_long_mode(s_lv_body, LV_LABEL_LONG_MODE_WRAP);
        lv_obj_set_style_text_font(s_lv_body, cjk, 0);
        lv_obj_set_style_text_line_space(s_lv_body, 4, 0);
        lv_obj_set_style_text_color(s_lv_body, lv_color_hex(0xFFF7DE), 0);

        /* 4 dedicated single-line rows w/ auto-ellipsis (...) & active-row highlight for Muse Space */
        for (int i = 0; i < SPACE_MAX_ITEMS; i++) {
            s_lv_rows[i] = lv_obj_create(s_lv_root);
            lv_obj_remove_style_all(s_lv_rows[i]);
            lv_obj_set_size(s_lv_rows[i], 308, 25);
            lv_obj_set_pos(s_lv_rows[i], 6, 31 + i * 27);
            lv_obj_set_style_radius(s_lv_rows[i], 4, 0);
            lv_obj_set_style_bg_opa(s_lv_rows[i], LV_OPA_TRANSP, 0);
            lv_obj_remove_flag(s_lv_rows[i], LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
            lv_obj_add_flag(s_lv_rows[i], LV_OBJ_FLAG_HIDDEN);

            s_lv_row_lbl[i] = lv_label_create(s_lv_rows[i]);
            lv_obj_set_pos(s_lv_row_lbl[i], 5, 4);
            lv_obj_set_width(s_lv_row_lbl[i], 298);
            lv_label_set_long_mode(s_lv_row_lbl[i], LV_LABEL_LONG_MODE_DOTS);
            lv_obj_set_style_text_font(s_lv_row_lbl[i], cjk, 0);
            lv_obj_set_style_text_color(s_lv_row_lbl[i], lv_color_hex(0xFFF7DE), 0);
        }

        s_lv_foot_l = lv_label_create(s_lv_root);
        lv_obj_align(s_lv_foot_l, LV_ALIGN_BOTTOM_LEFT, 8, -4);
        lv_obj_set_style_text_font(s_lv_foot_l, cjk, 0);
        lv_obj_set_style_text_color(s_lv_foot_l, lv_color_hex(0x73ECD4), 0);

        s_lv_foot_r = lv_label_create(s_lv_root);
        lv_obj_align(s_lv_foot_r, LV_ALIGN_BOTTOM_RIGHT, -8, -4);
        lv_obj_set_style_text_font(s_lv_foot_r, cjk, 0);
        lv_obj_set_style_text_color(s_lv_foot_r, lv_color_hex(0xFFBE61), 0);
    }
    lv_obj_set_style_bg_color(s_lv_bar, lv_color_hex(bar_hex), 0);
    s_lv_kind = kind;
    return true;
}

bool hv2_lv_space_tick(int64_t ms, time_t utc, bool force)
{
    if (hv2_needs_ram_yield()) { hv2_lv_page_hide(); return false; }
    bool need_draw = force || !s_lv_root || s_lv_kind != 1 || (ms - s_lv_last_ms >= 1000);
    if (!need_draw) return true;
    s_lv_last_ms = ms;

    const space_slot_t *s = &s_space.slots[s_space.active_slot];
    bool stale = s->active && space_is_stale(s, (uint32_t)(utc > 0 ? utc : 0));
    uint32_t bar = s_space.privacy_cover ? 0x232853 : (stale ? 0x95465C : 0x145578);
    if (!lv_page_ensure(1, bar)) return false;

    char hdr[64], line[128];
    if (s_space.privacy_cover) {
        lv_rows_set_visible(false);
        snprintf(hdr, sizeof(hdr), "Muse 空間 (%u/3) 隱私遮罩", (unsigned)(s_space.active_slot + 1));
        lv_label_set_text(s_lv_hdr, hdr);
        lv_label_set_text(s_lv_src, "已隱藏");
        lv_label_set_text(s_lv_body, "\n已開啟隱私遮罩保護\n長按右上鍵即可解除顯示");
        lv_page_set_footer("長按右上:解除", "右下:下一頁");
        return true;
    }

    if (!s->active) {
        lv_rows_set_visible(false);
        snprintf(hdr, sizeof(hdr), "Muse 空間 (%u/3) 10/11", (unsigned)(s_space.active_slot + 1));
        lv_label_set_text(s_lv_hdr, hdr);
        lv_label_set_text(s_lv_src, "待推送");
        lv_label_set_text(s_lv_body,
                          "目前尚無看板資料\n"
                          "請在手機對 Muse 說「推看板到 S3」\n"
                          "支援：盯盤・進度條・清單・HTML投屏");
        lv_page_set_footer("右上:切槽/遮罩", "右下:下一頁");
        return true;
    }

    snprintf(hdr, sizeof(hdr), "%s%s", s->title, stale ? " [過期]" : "");
    lv_label_set_text(s_lv_hdr, hdr);
    lv_label_set_text(s_lv_src, s->source[0] ? s->source : "Muse");

    int n = s->item_count > SPACE_MAX_ITEMS ? SPACE_MAX_ITEMS : s->item_count;
    if (n == 0) {
        lv_rows_set_visible(false);
        lv_label_set_text(s_lv_body, "（無細項）");
    } else {
        lv_rows_set_visible(true);
        for (int i = 0; i < SPACE_MAX_ITEMS; i++) {
            if (i >= n) {
                lv_obj_add_flag(s_lv_rows[i], LV_OBJ_FLAG_HIDDEN);
                continue;
            }
            lv_obj_remove_flag(s_lv_rows[i], LV_OBJ_FLAG_HIDDEN);
            bool selected = (s->mode == SPACE_MODE_LIST && i == (int)s->cursor);
            if (selected) {
                lv_obj_set_style_bg_color(s_lv_rows[i], lv_color_hex(0x1E4D7B), 0);
                lv_obj_set_style_bg_opa(s_lv_rows[i], LV_OPA_COVER, 0);
            } else {
                lv_obj_set_style_bg_opa(s_lv_rows[i], LV_OPA_TRANSP, 0);
            }

            if (s->mode == SPACE_MODE_LIST) {
                const char *chk = s->items[i].checked ? "[" LV_SYMBOL_OK "]" : "[  ]";
                if (s->items[i].value[0]) {
                    snprintf(line, sizeof(line), "%s%s %s %s",
                             selected ? "> " : "  ", chk, s->items[i].label, s->items[i].value);
                } else {
                    snprintf(line, sizeof(line), "%s%s %s",
                             selected ? "> " : "  ", chk, s->items[i].label);
                }
                uint32_t col = selected ? 0xFFF7DE : (s->items[i].checked ? 0x73ECD4 : 0xD4E6F8);
                lv_obj_set_style_text_color(s_lv_row_lbl[i], lv_color_hex(col), 0);
            } else if (s->mode == SPACE_MODE_BARS) {
                snprintf(line, sizeof(line), "%s  %s (%u%%)",
                         s->items[i].label, s->items[i].value, (unsigned)s->items[i].pct);
                lv_obj_set_style_text_color(s_lv_row_lbl[i], lv_color_hex(0xFFF7DE), 0);
            } else {
                snprintf(line, sizeof(line), "%s  %s  %s",
                         s->items[i].label, s->items[i].value, s->items[i].delta);
                uint32_t col = s->items[i].color == SPACE_COL_MINT ? 0x73ECD4
                             : s->items[i].color == SPACE_COL_GOLD ? 0xFFBE61
                             : s->items[i].color == SPACE_COL_RED  ? 0xFF7950 : 0xFFF7DE;
                lv_obj_set_style_text_color(s_lv_row_lbl[i], lv_color_hex(col), 0);
            }
            lv_label_set_text(s_lv_row_lbl[i], line);
        }
    }

    if (s->mode == SPACE_MODE_LIST && n > 0) {
        bool at_last = ((int)s->cursor + 1 >= n);
        lv_page_set_footer("右上:勾選/遮罩", at_last ? "右下:下一頁" : "右下:下一項");
    } else {
        lv_page_set_footer("右上:切槽/遮罩", "右下:下一頁");
    }
    return true;
}

bool hv2_space_handle_bottom_short(void)
{
    if (space_list_next_or_exit(&s_space)) {
        save_blob_nvs("hor_space", "store", &s_space, sizeof(s_space));
        return true; /* stayed on list page, moved cursor down */
    }
    save_blob_nvs("hor_space", "store", &s_space, sizeof(s_space));
    return false; /* at last item or non-list mode -> let runner advance to next page */
}

bool hv2_space_key(int cmd)
{
    /* cmd: 2=top short, 3=top long */
    if (cmd == 3) {
        char act[32]; int idx = -1;
        space_handle_button(&s_space, 2, act, sizeof(act), &idx);
        save_blob_nvs("hor_space", "store", &s_space, sizeof(s_space));
        return true;
    }
    if (cmd == 2) {
        char act[32]; int idx = -1;
        if (space_handle_button(&s_space, 1, act, sizeof(act), &idx)) {
            save_blob_nvs("hor_space", "store", &s_space, sizeof(s_space));
            hv2_notify_muse_done();
            return true;
        }
        return space_next_slot(&s_space);
    }
    return false;
}

bool hv2_lv_bridge_tick(int64_t ms, bool force)
{
    if (hv2_needs_ram_yield()) { hv2_lv_page_hide(); return false; }
    bool need_draw = force || !s_lv_root || s_lv_kind != 2 || (ms - s_lv_last_ms >= 1000);
    if (!need_draw) return true;
    s_lv_last_ms = ms;

    if (!lv_page_ensure(2, 0x232853)) return false;
    lv_rows_set_visible(false);

    char hdr[64], body[320];
    snprintf(hdr, sizeof(hdr), "智慧家電橋接 (%u/%d) 11/11", s_bridge.count, BRIDGE_MAX_DEVICES);
    lv_label_set_text(s_lv_hdr, hdr);
    lv_label_set_text(s_lv_src, "實體授權");

    if (s_bridge.count == 0) {
        lv_label_set_text(s_lv_body,
                          "尚未授權任何區網家電\n"
                          "請對 Muse 說「申請註冊區網家電」\n"
                          "須按右上實體鍵同意後才寫入白名單");
    } else {
        size_t pos = 0;
        body[0] = 0;
        int shown = 0;
        for (int i = 0; i < BRIDGE_MAX_DEVICES && shown < 4 && pos + 2 < sizeof(body); i++) {
            if (!s_bridge.dev[i].active) continue;
            pos += (size_t)snprintf(body + pos, sizeof(body) - pos, "%s%s  %s:%u\n",
                                    i == s_bridge_cursor ? "> " : "  ",
                                    s_bridge.dev[i].name, s_bridge.dev[i].host, s_bridge.dev[i].port);
            shown++;
        }
        if (s_bridge_last_status[0] && pos + 2 < sizeof(body)) {
            snprintf(body + pos, sizeof(body) - pos, "狀態：%s", s_bridge_last_status);
        }
        lv_label_set_text(s_lv_body, body);
    }
    lv_page_set_footer("右上:切換/長按移除", "右下:下一頁");
    return true;
}

/* ---------- Page 1: Muse Chat Full-CJK Interface (horizon.chat + PDM Voice Ready) ---------- */

bool hv2_lv_chat_tick(int64_t ms, bool force)
{
    if (hv2_needs_ram_yield()) { hv2_lv_page_hide(); return false; }
    bool need_draw = force || !s_lv_root || s_lv_kind != 3 || (ms - s_lv_last_ms >= 1000);
    if (!need_draw) return true;
    s_lv_last_ms = ms;

    if (!lv_page_ensure(3, 0x1A3D6E)) return false;
    lv_rows_set_visible(false);
    lv_label_set_text(s_lv_hdr, "Muse 對話視窗  02/11");
    lv_label_set_text(s_lv_src, s_chat_state[0] ? s_chat_state : "待命中");

    char body[320];
    if (!s_chat_reply[0] && !s_chat_user[0]) {
        lv_label_set_text(s_lv_body,
                          "與 Meta Muse 雲端已連線\n"
                          "・手機對 Muse 下達指令可即時回顯於此\n"
                          "・接上 PDM 麥克風後：長按右上鍵說話");
        lv_page_set_footer("右上:續讀/長按說話", "右下:下一頁");
    } else {
        size_t rlen = strlen(s_chat_reply);
        if ((size_t)s_chat_offset >= rlen) s_chat_offset = 0;
        const char *slice = s_chat_reply + s_chat_offset;
        if (s_chat_user[0] && s_chat_offset == 0) {
            snprintf(body, sizeof(body), "你：%s\nMuse：%.190s", s_chat_user, slice);
        } else {
            snprintf(body, sizeof(body), "Muse (續)：%.230s", slice);
        }
        lv_label_set_text(s_lv_body, body);
        lv_page_set_footer(rlen > 180 ? "右上:續讀下一段" : "右上:重讀", "右下:下一頁");
    }
    return true;
}

bool hv2_chat_key(int cmd)
{
    if (cmd == 2) {
        size_t rlen = strlen(s_chat_reply);
        if (rlen > 180) {
            int nxt = s_chat_offset + 150;
            /* Advance safely to UTF-8 lead byte */
            while ((size_t)nxt < rlen && ((uint8_t)s_chat_reply[nxt] & 0xC0) == 0x80) nxt++;
            s_chat_offset = ((size_t)nxt < rlen) ? nxt : 0;
        } else {
            s_chat_offset = 0;
        }
        return true;
    }
    if (cmd == 3) {
        s_chat_offset = 0;
        return true;
    }
    return false;
}

/* ---------- Page 2: Bilingual Voice/Text Translate Interface (horizon.translate) ---------- */

static const char *tr_pair_label(int p)
{
    switch (p % 3) {
        case 1: return "中 ↔ 日";
        case 2: return "中 ↔ 英";
        default: return "中 ↔ 越";
    }
}

bool hv2_lv_translate_tick(int64_t ms, bool force)
{
    if (hv2_needs_ram_yield()) { hv2_lv_page_hide(); return false; }
    bool need_draw = force || !s_lv_root || s_lv_kind != 4 || (ms - s_lv_last_ms >= 1000);
    if (!need_draw) return true;
    s_lv_last_ms = ms;

    if (!lv_page_ensure(4, 0x165B50)) return false;
    lv_rows_set_visible(false);
    lv_label_set_text(s_lv_hdr, "即時雙向翻譯  03/11");
    lv_label_set_text(s_lv_src, tr_pair_label(s_tr_pair));

    char body[448];
    if (!s_tr_dst[0]) {
        snprintf(body, sizeof(body),
                 "目前語系：%s\n"
                 "・請對 Muse 說「把這句翻成越文推到 S3」\n"
                 "・麥克風到貨後：長按右上鍵開口即譯",
                 tr_pair_label(s_tr_pair));
        lv_label_set_text(s_lv_body, body);
    } else {
        if (s_tr_note[0]) {
            snprintf(body, sizeof(body), "原文：%s\n譯文：%s\n讀音：%s", s_tr_src, s_tr_dst, s_tr_note);
        } else {
            snprintf(body, sizeof(body), "原文：%s\n\n譯文：%s", s_tr_src, s_tr_dst);
        }
        lv_label_set_text(s_lv_body, body);
    }
    lv_page_set_footer("右上:切換語系", "右下:下一頁");
    return true;
}

bool hv2_translate_key(int cmd)
{
    if (cmd == 2) {
        s_tr_pair = (s_tr_pair + 1) % 3;
        return true;
    }
    if (cmd == 3) {
        s_tr_src[0] = s_tr_dst[0] = s_tr_note[0] = 0;
        return true;
    }
    return false;
}

bool hv2_bridge_key(int cmd)
{
    if (s_bridge.count == 0) return false;
    if (cmd == 2) {
        for (int k = 1; k <= BRIDGE_MAX_DEVICES; k++) {
            int nxt = (s_bridge_cursor + k) % BRIDGE_MAX_DEVICES;
            if (s_bridge.dev[nxt].active) { s_bridge_cursor = nxt; return true; }
        }
    } else if (cmd == 3) {
        if (bridge_remove_slot(&s_bridge, s_bridge_cursor)) {
            save_blob_nvs("bridge_wl", "devs", &s_bridge, sizeof(s_bridge));
            snprintf(s_bridge_last_status, sizeof(s_bridge_last_status), "已撤銷該設備授權");
            return true;
        }
    }
    return false;
}

bool hv2_enroll_active(char *out_card, size_t cap)
{
    int64_t now = esp_timer_get_time() / 1000;
    portENTER_CRITICAL(&s_lock);
    if (s_enroll.pending && now >= s_enroll.expiry_ms) {
        s_enroll.pending = false;
        s_enroll_result = 3;
    }
    bool act = s_enroll.pending;
    if (act && out_card && cap > 0) {
        snprintf(out_card, cap, "家電接入授權?\n%s\n%s:%u\n\n右上鍵 批准入庫\n右下鍵 拒絕",
                 s_enroll.candidate.name, s_enroll.candidate.host, s_enroll.candidate.port);
    }
    portEXIT_CRITICAL(&s_lock);
    return act;
}

unsigned hv2_enroll_keys(unsigned ev, bool allow)
{
    if (!allow) return ev;
    int64_t now = esp_timer_get_time() / 1000;
    portENTER_CRITICAL(&s_lock);
    if (!s_enroll.pending) { portEXIT_CRITICAL(&s_lock); return ev; }
    bool top = (ev & 1u) != 0; /* press */
    bool bot = (ev & 4u) != 0;
    if (top || bot) {
        int rc = bridge_confirm_physical(&s_bridge, &s_enroll, top, now);
        s_enroll_result = (rc >= 0) ? 1 : (rc == -2 ? 3 : 2);
        portEXIT_CRITICAL(&s_lock);
        if (rc >= 0) {
            save_blob_nvs("bridge_wl", "devs", &s_bridge, sizeof(s_bridge));
            hv2_notify_muse_done();
        }
        return ev & ~15u;
    }
    portEXIT_CRITICAL(&s_lock);
    return ev & ~15u;
}

void hv2_enroll_finish(void)
{
    /* 1. Finish bridge enrollment async reply */
    char rid[49] = {0}; noise_ctrl_session_generation_t gen = 0; int res = 0;
    portENTER_CRITICAL(&s_lock);
    if (s_enroll_result) {
        res = s_enroll_result; s_enroll_result = 0;
        str_copy_z(rid, sizeof(rid), s_enroll.req_id);
        gen = s_enroll_gen;
    }
    portEXIT_CRITICAL(&s_lock);
    if (res && gen && noise_ctrl_session_live() == noise_ctrl_session_live_of(gen)) {
        cJSON *w = cJSON_CreateObject();
        cJSON *p = w ? cJSON_AddObjectToObject(w, "payload") : NULL;
        if (p) {
            cJSON_AddBoolToObject(w, "ok", true);
            cJSON_AddStringToObject(p, "decision", res == 1 ? "approved" : res == 2 ? "rejected" : "expired");
            cJSON_AddNumberToObject(p, "enrolled_count", s_bridge.count);
            noise_ctrl_send_command_result(gen, rid, w);
        } else if (w) cJSON_Delete(w);
    }

    /* 2. Finish interactive horizon.canvas_rle button click-back */
    char crid[81] = {0}; noise_ctrl_session_generation_t cgen = 0; int cch = 0;
    char act_lbl[25] = {0}; char cid[41] = {0};
    portENTER_CRITICAL(&s_lock);
    if (s_crle_pending_choice) {
        cch = s_crle_pending_choice; s_crle_pending_choice = 0;
        s_crle_await_btn = false;
        str_copy_z(crid, sizeof(crid), s_crle_req_id);
        cgen = s_crle_gen;
        str_copy_z(cid, sizeof(cid), s_crle.id);
        str_copy_z(act_lbl, sizeof(act_lbl), cch == 1 ? s_crle.top_act : cch == 2 ? s_crle.bot_act : "dismissed");
    }
    portEXIT_CRITICAL(&s_lock);
    if (cch && cgen && noise_ctrl_session_live() == noise_ctrl_session_live_of(cgen)) {
        cJSON *w = cJSON_CreateObject();
        cJSON *p = w ? cJSON_AddObjectToObject(w, "payload") : NULL;
        if (p) {
            cJSON_AddBoolToObject(w, "ok", true);
            cJSON_AddStringToObject(p, "id", cid);
            cJSON_AddStringToObject(p, "pressed", cch == 1 ? "top" : cch == 2 ? "bottom" : "dismiss");
            cJSON_AddStringToObject(p, "action", act_lbl);
            noise_ctrl_send_command_result(cgen, crid, w);
        } else if (w) cJSON_Delete(w);
    }
}

/* ---------- Home Link Command Router ---------- */

static cJSON *mk_err(const char *code, const char *msg)
{
    cJSON *r = cJSON_CreateObject();
    if (!r) return NULL;
    cJSON_AddBoolToObject(r, "ok", false);
    cJSON *e = cJSON_AddObjectToObject(r, "error");
    if (e) { cJSON_AddStringToObject(e, "code", code); cJSON_AddStringToObject(e, "message", msg); }
    return r;
}

static cJSON *mk_ok_msg(const char *k, const char *v)
{
    cJSON *r = cJSON_CreateObject();
    if (!r) return NULL;
    cJSON_AddBoolToObject(r, "ok", true);
    cJSON *p = cJSON_AddObjectToObject(r, "payload");
    if (p && k && v) cJSON_AddStringToObject(p, k, v);
    return r;
}

cJSON *hv2_handle_command(const char *command, const cJSON *params,
                          const char *request_id, uint64_t session_generation)
{
    if (!command) return NULL;
    hv2_init_once();
    int64_t now_ms = esp_timer_get_time() / 1000;

    if (strcmp(command, "horizon.canvas_rle") == 0) {
        const char *id = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(params, "id"));
        const char *title = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(params, "title"));
        const char *pal = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(params, "pal"));
        const char *rle = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(params, "rle"));
        const char *top = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(params, "top_act"));
        const char *bot = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(params, "bot_act"));
        const cJSON *jb = cJSON_GetObjectItemCaseSensitive(params, "band");
        const cJSON *jt = cJSON_GetObjectItemCaseSensitive(params, "ttl_s");
        int band = cJSON_IsNumber(jb) ? (int)jb->valuedouble : -1;
        int ttl = cJSON_IsNumber(jt) ? (int)jt->valuedouble : 0;

        /* Automatically request LVGL task to swap TuanTuan I8 -> 5x5.37 KiB I4 strips if on Home */
        uint8_t *dst[CRLE_STRIP_COUNT] = {0};
        bool ready = false;
        atomic_store(&s_crle_request_i4, true);
        muse_state_set_asleep(false);
        muse_state_poke();
        for (int wait_i = 0; wait_i < 30; wait_i++) {
            ready = true;
            portENTER_CRITICAL(&s_lock);
            for (unsigned i = 0; i < CRLE_STRIP_COUNT; i++) {
                dst[i] = s_crle_strips[i];
                if (!dst[i]) ready = false;
            }
            portEXIT_CRITICAL(&s_lock);
            if (ready) break;
            vTaskDelay(pdMS_TO_TICKS(20));
        }
        if (!ready) {
            atomic_store(&s_crle_request_i4, false);
            return mk_err("busy", "I4 strip canvas unavailable right now");
        }
        bool ok = crle_apply_packet_strips(&s_crle, dst, id, title, pal, band, rle, top, bot, now_ms, ttl);
        if (s_crle.complete || !ok) atomic_store(&s_crle_request_i4, false);
        if (!ok) return mk_err("invalid_params", "bad RLE/palette/band");
        hv2_tt_event(TT_STATE_CRAFT, 2500, TT_STATE_IDLE);

        bool interactive = s_crle.complete && ((top && *top) || (bot && *bot));
        if (interactive && request_id && session_generation) {
            portENTER_CRITICAL(&s_lock);
            str_copy_z(s_crle_req_id, sizeof(s_crle_req_id), request_id);
            s_crle_gen = session_generation;
            s_crle_await_btn = true;
            s_crle_pending_choice = 0;
            portEXIT_CRITICAL(&s_lock);
            cJSON *p = cJSON_CreateObject();
            if (p) cJSON_AddBoolToObject(p, "_async", true);
            return p;
        }
        return mk_ok_msg("status", s_crle.complete ? "rendered" : "band_ok");
    }

    if (strcmp(command, "horizon.space") == 0) {
        const cJSON *js = cJSON_GetObjectItemCaseSensitive(params, "slot");
        int slot = cJSON_IsNumber(js) ? (int)js->valuedouble : 0;
        space_slot_t inc = {0};
        const char *mode = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(params, "mode"));
        inc.mode = (mode && !strcmp(mode, "spark")) ? SPACE_MODE_SPARK
                 : (mode && !strcmp(mode, "bars"))  ? SPACE_MODE_BARS
                 : (mode && !strcmp(mode, "list"))  ? SPACE_MODE_LIST
                 : SPACE_MODE_KPI;
        const char *mood = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(params, "mood"));
        inc.mood = (mood && !strcmp(mood, "wake")) ? 1
                 : (mood && !strcmp(mood, "work")) ? 2
                 : (mood && !strcmp(mood, "craft")) ? 3
                 : (mood && !strcmp(mood, "celebrate")) ? 4 : 0;
        const char *s_id = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(params, "id"));
        const char *s_ti = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(params, "title"));
        const char *s_sr = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(params, "source"));
        const char *s_ta = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(params, "top_act"));
        const char *s_ba = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(params, "bot_act"));
        if (s_id) str_copy_z(inc.id, sizeof(inc.id), s_id);
        if (s_ti) str_copy_z(inc.title, sizeof(inc.title), s_ti);
        if (s_sr) str_copy_z(inc.source, sizeof(inc.source), s_sr);
        if (s_ta) str_copy_z(inc.top_act, sizeof(inc.top_act), s_ta);
        if (s_ba) str_copy_z(inc.bot_act, sizeof(inc.bot_act), s_ba);
        const cJSON *ju = cJSON_GetObjectItemCaseSensitive(params, "updated_utc");
        const cJSON *jst = cJSON_GetObjectItemCaseSensitive(params, "stale_after_s");
        inc.updated_utc = cJSON_IsNumber(ju) ? (uint32_t)ju->valuedouble : (uint32_t)time(NULL);
        inc.stale_after_s = cJSON_IsNumber(jst) ? (uint32_t)jst->valuedouble : 3600u;

        const cJSON *items = cJSON_GetObjectItemCaseSensitive(params, "items");
        if (cJSON_IsArray(items)) {
            int n = cJSON_GetArraySize(items);
            if (n > SPACE_MAX_ITEMS) n = SPACE_MAX_ITEMS;
            inc.item_count = (uint8_t)n;
            for (int i = 0; i < n; i++) {
                const cJSON *it = cJSON_GetArrayItem(items, i);
                const char *lb = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(it, "label"));
                const char *vl = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(it, "value"));
                const char *dl = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(it, "delta"));
                const cJSON *co = cJSON_GetObjectItemCaseSensitive(it, "color");
                const cJSON *pc = cJSON_GetObjectItemCaseSensitive(it, "pct");
                const cJSON *ck = cJSON_GetObjectItemCaseSensitive(it, "checked");
                if (lb) str_copy_z(inc.items[i].label, sizeof(inc.items[i].label), lb);
                if (vl) str_copy_z(inc.items[i].value, sizeof(inc.items[i].value), vl);
                if (dl) str_copy_z(inc.items[i].delta, sizeof(inc.items[i].delta), dl);
                if (cJSON_IsNumber(co)) inc.items[i].color = (uint8_t)co->valuedouble;
                if (cJSON_IsNumber(pc)) inc.items[i].pct = (uint8_t)pc->valuedouble;
                if (cJSON_IsBool(ck)) inc.items[i].checked = cJSON_IsTrue(ck) ? 1 : 0;
            }
        }
        const cJSON *sp = cJSON_GetObjectItemCaseSensitive(params, "spark");
        if (cJSON_IsArray(sp)) {
            int n = cJSON_GetArraySize(sp);
            if (n > SPACE_MAX_SPARK) n = SPACE_MAX_SPARK;
            inc.spark_count = (uint8_t)n;
            for (int i = 0; i < n; i++) {
                const cJSON *pt = cJSON_GetArrayItem(sp, i);
                if (cJSON_IsNumber(pt)) inc.spark[i] = (uint8_t)pt->valuedouble;
            }
        }
        const cJSON *jfr = cJSON_GetObjectItemCaseSensitive(params, "force_reset");
        bool force_reset = cJSON_IsTrue(jfr);
        if (!space_upsert_ex(&s_space, slot, &inc, force_reset)) {
            return mk_err("invalid_params", "slot 0..2 and non-empty title required");
        }
        save_blob_nvs("hor_space", "store", &s_space, sizeof(s_space));
        atomic_store(&s_jump_page, 9);
        hv2_tt_event((tt_state_t)(inc.mood ? inc.mood : TT_STATE_CRAFT), 3500, TT_STATE_IDLE);
        muse_state_set_asleep(false);
        muse_state_poke();
        return mk_ok_msg("status", "space_saved");
    }

    if (strcmp(command, "horizon.space.get") == 0) {
        const cJSON *js = params ? cJSON_GetObjectItemCaseSensitive(params, "slot") : NULL;
        int want_slot = cJSON_IsNumber(js) ? (int)js->valuedouble : -1;
        cJSON *r = cJSON_CreateObject();
        cJSON_AddBoolToObject(r, "ok", true);
        cJSON *pl = cJSON_AddObjectToObject(r, "payload");
        cJSON_AddNumberToObject(pl, "active_slot", s_space.active_slot);
        cJSON_AddBoolToObject(pl, "privacy_cover", s_space.privacy_cover != 0);
        cJSON *arr = cJSON_AddArrayToObject(pl, "slots");
        static const char *mnames[4] = { "kpi", "spark", "bars", "list" };
        for (int i = 0; i < SPACE_MAX_SLOTS; i++) {
            if (want_slot >= 0 && i != want_slot) continue;
            const space_slot_t *s = &s_space.slots[i];
            if (!s->active) continue;
            cJSON *so = cJSON_CreateObject();
            cJSON_AddNumberToObject(so, "slot", i);
            cJSON_AddStringToObject(so, "id", s->id);
            cJSON_AddStringToObject(so, "title", s->title);
            cJSON_AddStringToObject(so, "mode", mnames[s->mode < 4 ? s->mode : 0]);
            cJSON_AddStringToObject(so, "source", s->source);
            cJSON_AddNumberToObject(so, "cursor", s->cursor);
            cJSON_AddNumberToObject(so, "updated_utc", s->updated_utc);
            cJSON *its = cJSON_AddArrayToObject(so, "items");
            for (int j = 0; j < s->item_count && j < SPACE_MAX_ITEMS; j++) {
                cJSON *io = cJSON_CreateObject();
                cJSON_AddStringToObject(io, "label", s->items[j].label);
                cJSON_AddStringToObject(io, "value", s->items[j].value);
                cJSON_AddStringToObject(io, "delta", s->items[j].delta);
                cJSON_AddNumberToObject(io, "pct", s->items[j].pct);
                cJSON_AddBoolToObject(io, "checked", s->items[j].checked != 0);
                cJSON_AddItemToArray(its, io);
            }
            cJSON_AddItemToArray(arr, so);
        }
        return r;
    }

    if (strcmp(command, "horizon.chat") == 0) {
        const char *u = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(params, "user"));
        const char *r = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(params, "reply"));
        const char *st = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(params, "state"));
        if (!r && !st) return mk_err("invalid_params", "reply or state required");
        portENTER_CRITICAL(&s_lock);
        if (u) str_copy_z(s_chat_user, sizeof(s_chat_user), u);
        if (r) { str_copy_z(s_chat_reply, sizeof(s_chat_reply), r); s_chat_offset = 0; }
        str_copy_z(s_chat_state, sizeof(s_chat_state), st ? st : "已回覆");
        portEXIT_CRITICAL(&s_lock);
        atomic_store(&s_jump_page, 1);
        hv2_tt_event(TT_STATE_WAKE, 3000, TT_STATE_IDLE);
        muse_state_set_asleep(false);
        muse_state_poke();
        return mk_ok_msg("status", "chat_displayed");
    }

    if (strcmp(command, "horizon.translate") == 0) {
        const char *pair = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(params, "pair"));
        const char *src = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(params, "src"));
        const char *dst = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(params, "dst"));
        const char *note = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(params, "note"));
        if (!dst || !*dst) return mk_err("invalid_params", "dst translation required");
        portENTER_CRITICAL(&s_lock);
        if (pair) {
            if (strstr(pair, "ja")) s_tr_pair = 1;
            else if (strstr(pair, "en")) s_tr_pair = 2;
            else s_tr_pair = 0;
        }
        str_copy_z(s_tr_src, sizeof(s_tr_src), src ? src : "");
        str_copy_z(s_tr_dst, sizeof(s_tr_dst), dst);
        str_copy_z(s_tr_note, sizeof(s_tr_note), note ? note : "");
        portEXIT_CRITICAL(&s_lock);
        atomic_store(&s_jump_page, 2);
        hv2_tt_event(TT_STATE_CRAFT, 3000, TT_STATE_IDLE);
        muse_state_set_asleep(false);
        muse_state_poke();
        return mk_ok_msg("status", "translate_displayed");
    }

    if (strcmp(command, "horizon.space.clear") == 0) {
        const cJSON *js = cJSON_GetObjectItemCaseSensitive(params, "slot");
        int slot = cJSON_IsNumber(js) ? (int)js->valuedouble : 0;
        if (!space_clear_slot(&s_space, slot)) return mk_err("invalid_params", "slot 0..2");
        save_blob_nvs("hor_space", "store", &s_space, sizeof(s_space));
        return mk_ok_msg("status", "cleared");
    }

    if (strcmp(command, "horizon.bridge.enroll") == 0) {
        const char *name = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(params, "name"));
        const char *host = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(params, "host"));
        const char *path = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(params, "default_path"));
        const cJSON *jp = cJSON_GetObjectItemCaseSensitive(params, "port");
        const char *proto = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(params, "proto"));
        uint16_t port = cJSON_IsNumber(jp) ? (uint16_t)jp->valuedouble : 80;
        uint8_t pr = (proto && !strcmp(proto, "http_post")) ? 1 : 0;

        portENTER_CRITICAL(&s_lock);
        bool ok = bridge_propose_enroll(&s_enroll, request_id ? request_id : "enr", name, host, port, pr, path, now_ms);
        if (ok) { s_enroll_gen = session_generation; s_enroll_result = 0; }
        portEXIT_CRITICAL(&s_lock);
        if (!ok) return mk_err("forbidden_or_busy", "target blocked by security denylist or enrollment busy");
        hv2_tt_event(TT_STATE_WAKE, 4000, TT_STATE_IDLE);
        muse_state_set_asleep(false);
        muse_state_poke();
        cJSON *p = cJSON_CreateObject();
        if (p) cJSON_AddBoolToObject(p, "_async", true);
        return p;
    }

    if (strcmp(command, "horizon.bridge.call") == 0) {
        const char *name = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(params, "name"));
        const char *path = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(params, "path"));
        const char *body = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(params, "body"));
        const bridge_dev_t *dev = bridge_authorize_call(&s_bridge, name, path ? path : "/");
        if (!dev) return mk_err("forbidden", "device not physically enrolled or unsafe path");

        char url[160];
        snprintf(url, sizeof(url), "http://%s:%u%s", dev->host, dev->port, path ? path : dev->default_path);
        atomic_store(&s_bridge_http_busy, true);
        esp_http_client_config_t cfg = {
            .url = url,
            .method = dev->proto ? HTTP_METHOD_POST : HTTP_METHOD_GET,
            .timeout_ms = 3000,
            .disable_auto_redirect = true,
            .buffer_size = 512,
            .buffer_size_tx = 512,
        };
        esp_http_client_handle_t c = esp_http_client_init(&cfg);
        int code = -1;
        esp_err_t err = ESP_FAIL;
        if (c) {
            if (dev->proto && body) esp_http_client_set_post_field(c, body, (int)strlen(body));
            err = esp_http_client_perform(c);
            code = esp_http_client_get_status_code(c);
            esp_http_client_cleanup(c);
        }
        atomic_store(&s_bridge_http_busy, false);
        snprintf(s_bridge_last_status, sizeof(s_bridge_last_status), "%s -> HTTP %d", dev->name, code);
        if (err != ESP_OK) return mk_err("unreachable", "local device HTTP timeout/error");
        hv2_notify_muse_done();
        cJSON *r = cJSON_CreateObject();
        cJSON_AddBoolToObject(r, "ok", true);
        cJSON *pl = cJSON_AddObjectToObject(r, "payload");
        if (pl) { cJSON_AddNumberToObject(pl, "http_status", code); cJSON_AddStringToObject(pl, "device", dev->name); }
        return r;
    }

    return NULL;
}

bool hv2_console_cmd(const char *line)
{
    if (!line) return false;
    if (!strncmp(line, "hv2.page=", 9)) {
        int pg = atoi(line + 9);
        if (pg >= 0 && pg < 11) {
            atomic_store(&s_jump_page, pg);
            muse_state_set_asleep(false);
            muse_state_poke();
            printf("HV2 JUMP_PAGE %d\n", pg); fflush(stdout);
        }
        return true;
    }
    if (!strcmp(line, "hv2.status")) {
        time_t now = time(NULL);
        printf("HV2 STATUS epoch=%lld synced=%d tt=%d free=%u largest=%u\n",
               (long long)now, (int)(now > 1700000000), (int)s_tt.valid,
               (unsigned)esp_get_free_heap_size(),
               (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
        fflush(stdout);
        return true;
    }
    if (!strcmp(line, "chat.demo")) {
        portENTER_CRITICAL(&s_lock);
        str_copy_z(s_chat_user, sizeof(s_chat_user), "台北明天需要帶傘嗎？");
        str_copy_z(s_chat_reply, sizeof(s_chat_reply), "要帶傘，午後降雨機率 70%，氣溫 19~24°C，建議帶折疊傘。");
        str_copy_z(s_chat_state, sizeof(s_chat_state), "已回覆");
        s_chat_offset = 0;
        portEXIT_CRITICAL(&s_lock);
        atomic_store(&s_jump_page, 1);
        printf("HV2 CHAT_DEMO OK\n"); fflush(stdout);
        return true;
    }
    if (!strcmp(line, "tr.demo")) {
        portENTER_CRITICAL(&s_lock);
        s_tr_pair = 0;
        str_copy_z(s_tr_src, sizeof(s_tr_src), "這碗河粉不要加香菜，謝謝");
        str_copy_z(s_tr_dst, sizeof(s_tr_dst), "Tô phở này không hành ngò, cảm ơn ạ.");
        str_copy_z(s_tr_note, sizeof(s_tr_note), "兜佛奈 空漢歐 感恩阿");
        portEXIT_CRITICAL(&s_lock);
        atomic_store(&s_jump_page, 2);
        printf("HV2 TR_DEMO OK\n"); fflush(stdout);
        return true;
    }
    if (!strcmp(line, "list.test")) {
        /* Non-destructive check of active Space list cursor + checked state + horizon.space.get JSON */
        cJSON *res = hv2_handle_command("horizon.space.get", NULL, NULL, 0);
        char *txt = res ? cJSON_PrintUnformatted(res) : NULL;
        printf("HV2 SPACE_GET %s\n", txt ? txt : "NULL"); fflush(stdout);
        if (txt) free(txt);
        if (res) cJSON_Delete(res);
        return true;
    }
    if (!strcmp(line, "hv2.clear_demo")) {
        portENTER_CRITICAL(&s_lock);
        s_chat_user[0] = s_chat_reply[0] = 0;
        str_copy_z(s_chat_state, sizeof(s_chat_state), "待命中");
        s_tr_src[0] = s_tr_dst[0] = s_tr_note[0] = 0;
        portEXIT_CRITICAL(&s_lock);
        atomic_store(&s_jump_page, 0);
        printf("HV2 DEMO_CLEARED\n"); fflush(stdout);
        return true;
    }
    if (!strncmp(line, "tt.state=", 9)) {
        int s = atoi(line + 9);
        hv2_tt_event((tt_state_t)s, 0, TT_STATE_IDLE);
        printf("HV2 TT STATE %d VALID %d\n", s, (int)s_tt.valid); fflush(stdout);
        return true;
    }
    if (!strcmp(line, "rle.clear")) {
        portENTER_CRITICAL(&s_lock);
        s_crle.active = false; s_crle.complete = false;
        portEXIT_CRITICAL(&s_lock);
        printf("HV2 RLE CLEARED\n"); fflush(stdout);
        return true;
    }
    if (!strcmp(line, "ww.status")) {
        printf("HV2 WW_DTW count=%u thresh=%u pdm=%d ram=%u\n",
               s_ww.store.count, s_ww.store.threshold, (int)s_vr.pdm_available, (unsigned)sizeof(s_ww));
        fflush(stdout);
        return true;
    }
    if (!strcmp(line, "bridge.list")) {
        printf("HV2 BRIDGE count=%u\n", s_bridge.count);
        for (int i = 0; i < BRIDGE_MAX_DEVICES; i++) {
            if (s_bridge.dev[i].active)
                printf("  [%d] %s %s:%u\n", i, s_bridge.dev[i].name, s_bridge.dev[i].host, s_bridge.dev[i].port);
        }
        fflush(stdout);
        return true;
    }
    return false;
}
