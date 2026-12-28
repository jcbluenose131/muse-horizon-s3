#include "horizon_v2_rt.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdatomic.h>

#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_partition.h"
#include "esp_timer.h"
#include "esp_wifi.h"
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
extern const lv_font_t *hv2_translate_big_font(void);
extern bool hv2_muse_is_online(void);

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
static lv_obj_t *s_tt_chat_box;
static lv_obj_t *s_tt_city_lbl;
static lv_obj_t *s_tt_hint_lbl;
static uint8_t *s_tt_i8[TTAN_STRIP_COUNT]; /* 1024 B palette + 4900 B pixels = 5,924 B per strip */
static int64_t s_tt_last_text_ms;
static char s_tt_last_marquee[420];
static tt_state_t s_tt_space_mood = TT_STATE_IDLE; /* FW-05: persisted active Space/Chat mood */
static bool s_tt_mood_announce;                    /* FW-05: trigger visible pulse when returning to Home */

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
static atomic_int  s_hv2_net_busy;

void hv2_net_busy_enter(void) { atomic_fetch_add(&s_hv2_net_busy, 1); }
void hv2_net_busy_leave(void) {
    int prev = atomic_fetch_sub(&s_hv2_net_busy, 1);
    if (prev <= 0) atomic_store(&s_hv2_net_busy, 0);
}
bool hv2_net_is_busy(void) { return atomic_load(&s_hv2_net_busy) > 0; }
static char s_bridge_last_status[48];

/* 6. Full-CJK + Vietnamese LVGL Overlay for Pages 1(Translate), 2(Market), 3(Space) & 10(Bridge) */
static lv_obj_t *s_lv_root;
static lv_obj_t *s_lv_bar;
static lv_obj_t *s_lv_hdr;
static lv_obj_t *s_lv_src;
static lv_obj_t *s_lv_body;
static lv_obj_t *s_lv_tr_big;
static lv_obj_t *s_lv_tr_sub;
static lv_obj_t *s_lv_rows[SPACE_MAX_ITEMS];
static lv_obj_t *s_lv_row_lbl[SPACE_MAX_ITEMS];
static lv_obj_t *s_lv_row_bar[SPACE_MAX_ITEMS];   /* FW-09: real visual progress bar per row */
static lv_obj_t *s_lv_row_pct[SPACE_MAX_ITEMS];   /* FW-09: right-aligned percentage label */
static lv_obj_t *s_lv_spark_box;                  /* FW-10: real sparkline chart container */
static lv_obj_t *s_lv_spark_line;                 /* FW-10: real LVGL lv_line polyline */
static lv_point_precise_t s_lv_spark_pts[SPACE_MAX_SPARK];
static lv_obj_t *s_lv_foot_l;
static lv_obj_t *s_lv_foot_r;
static int s_lv_kind; /* 0=none, 1=space, 2=bridge, 3=chat, 4=translate, 5=market */
static int64_t s_lv_last_ms;

/* 7. Muse Chat & Bilingual Translate State (<900 B static RAM, 0 heap) */
static char s_chat_user[96];
static char s_chat_reply[384];
static char s_chat_state[24] = "待命中";
static int  s_chat_offset;
static int  s_tr_pair; /* 0=中/越, 1=中/日, 2=中/英 */
static char s_tr_src[128];
static char s_tr_dst[160];
static char s_tr_note[96];

/* 8. Autonomous TradingView Live Financial Market Store (FW-11, NVS-persisted symbols) */
#define MKT_MAX_ITEMS 4
#define MKT_MAGIC     0x4D4B5431u
typedef struct {
    char ticker[28];  /* e.g. TWSE:2330, TVC:GOLD, FX_IDC:USDTWD, BITSTAMP:BTCUSD */
    char label[24];   /* e.g. 台積電 2330, 黃金 GOLD */
    char price[20];
    char delta[14];
    int8_t dir;       /* +1 up, -1 down, 0 flat */
    uint8_t valid;
} mkt_row_t;

typedef struct {
    uint32_t magic;
    uint8_t count;
    uint8_t reserved[3];
    mkt_row_t rows[MKT_MAX_ITEMS];
} mkt_cfg_t;

static mkt_cfg_t s_mkt;
static time_t s_mkt_updated_utc;
static int64_t s_mkt_next_fetch_ms = 14000;
static atomic_bool s_mkt_force_fetch;
static atomic_bool s_mkt_fetching;
static uint32_t s_mkt_fetch_seq;
static char s_mkt_err[32];

/* FW-08 CRITICAL: Parse BOTH JSON numbers AND JSON strings ("0", "1", "2", "true", etc.) */
static int json_int(const cJSON *j, int def)
{
    if (!j) return def;
    if (cJSON_IsNumber(j)) return (int)j->valuedouble;
    if (cJSON_IsString(j) && j->valuestring && j->valuestring[0]) {
        char *end = NULL;
        long v = strtol(j->valuestring, &end, 10);
        if (end && end != j->valuestring) return (int)v;
    }
    return def;
}

static uint32_t json_u32(const cJSON *j, uint32_t def)
{
    if (!j) return def;
    if (cJSON_IsNumber(j)) return (uint32_t)j->valuedouble;
    if (cJSON_IsString(j) && j->valuestring && j->valuestring[0]) {
        char *end = NULL;
        unsigned long v = strtoul(j->valuestring, &end, 10);
        if (end && end != j->valuestring) return (uint32_t)v;
    }
    return def;
}

static bool json_bool(const cJSON *j, bool def)
{
    if (!j) return def;
    if (cJSON_IsBool(j)) return cJSON_IsTrue(j);
    if (cJSON_IsNumber(j)) return j->valuedouble != 0;
    if (cJSON_IsString(j) && j->valuestring) {
        if (!strcasecmp(j->valuestring, "true") || !strcmp(j->valuestring, "1")) return true;
        if (!strcasecmp(j->valuestring, "false") || !strcmp(j->valuestring, "0")) return false;
    }
    return def;
}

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

    /* 2. Load Space store from NVS (supports seamless v1 SPC1 -> v2 SPC2 auto-migration!) */
    space_store_init(&s_space);
    space_store_t tmp_sp;
    if (load_blob_nvs("hor_space", "store2", &tmp_sp, sizeof(tmp_sp)) && space_store_validate(&tmp_sp)) {
        s_space = tmp_sp;
        ESP_LOGI(V2TAG, "SPACE v2 NVS LOADED (active=%u)", s_space.active_slot);
    } else {
        /* Try one-time migration from v1 struct layout */
        typedef struct { char label[25]; char value[19]; char delta[13]; uint8_t color, pct, checked; } sp_item_v1_t;
        typedef struct {
            uint8_t active, mode, mood, item_count, spark_count, cursor;
            char id[25], title[37], source[25], top_act[25], bot_act[25];
            uint32_t updated_utc, stale_after_s;
            sp_item_v1_t items[SPACE_MAX_ITEMS];
            uint8_t spark[SPACE_MAX_SPARK];
        } sp_slot_v1_t;
        typedef struct {
            uint32_t magic; uint8_t active_slot, privacy_cover; uint16_t reserved;
            sp_slot_v1_t slots[SPACE_MAX_SLOTS];
        } sp_store_v1_t;
        sp_store_v1_t *v1 = calloc(1, sizeof(sp_store_v1_t));
        if (v1) {
            if (load_blob_nvs("hor_space", "store", v1, sizeof(sp_store_v1_t)) && v1->magic == SPACE_STORE_MAGIC_V1) {
                s_space.active_slot = v1->active_slot < SPACE_MAX_SLOTS ? v1->active_slot : 0;
                s_space.privacy_cover = v1->privacy_cover ? 1 : 0;
                for (int i = 0; i < SPACE_MAX_SLOTS; i++) {
                    if (!v1->slots[i].active) continue;
                    space_slot_t *d = &s_space.slots[i];
                    d->active = 1; d->mode = v1->slots[i].mode; d->mood = v1->slots[i].mood;
                    d->item_count = v1->slots[i].item_count <= SPACE_MAX_ITEMS ? v1->slots[i].item_count : SPACE_MAX_ITEMS;
                    d->spark_count = v1->slots[i].spark_count <= SPACE_MAX_SPARK ? v1->slots[i].spark_count : SPACE_MAX_SPARK;
                    d->cursor = v1->slots[i].cursor < SPACE_MAX_ITEMS ? v1->slots[i].cursor : 0;
                    str_copy_z(d->id, sizeof(d->id), v1->slots[i].id);
                    str_copy_z(d->title, sizeof(d->title), v1->slots[i].title);
                    str_copy_z(d->source, sizeof(d->source), v1->slots[i].source);
                    str_copy_z(d->top_act, sizeof(d->top_act), v1->slots[i].top_act);
                    str_copy_z(d->bot_act, sizeof(d->bot_act), v1->slots[i].bot_act);
                    d->updated_utc = v1->slots[i].updated_utc;
                    d->stale_after_s = v1->slots[i].stale_after_s;
                    for (int j = 0; j < d->item_count; j++) {
                        str_copy_z(d->items[j].label, sizeof(d->items[j].label), v1->slots[i].items[j].label);
                        str_copy_z(d->items[j].value, sizeof(d->items[j].value), v1->slots[i].items[j].value);
                        str_copy_z(d->items[j].delta, sizeof(d->items[j].delta), v1->slots[i].items[j].delta);
                        d->items[j].color = v1->slots[i].items[j].color;
                        d->items[j].pct = v1->slots[i].items[j].pct;
                        d->items[j].checked = v1->slots[i].items[j].checked;
                    }
                    memcpy(d->spark, v1->slots[i].spark, sizeof(d->spark));
                }
                save_blob_nvs("hor_space", "store2", &s_space, sizeof(s_space));
                ESP_LOGI(V2TAG, "SPACE v1->v2 NVS MIGRATED OK (active=%u)", s_space.active_slot);
            }
            free(v1);
        }
    }
    if (s_space.slots[s_space.active_slot].active && s_space.slots[s_space.active_slot].mood <= 4) {
        s_tt_space_mood = (tt_state_t)s_space.slots[s_space.active_slot].mood;
    }

    /* 2b. Load TradingView Market watchlist from NVS (or seed default 4 symbols) */
    memset(&s_mkt, 0, sizeof(s_mkt));
    if (!load_blob_nvs("hor_mkt", "cfg", &s_mkt, sizeof(s_mkt)) || s_mkt.magic != MKT_MAGIC || s_mkt.count == 0) {
        s_mkt.magic = MKT_MAGIC;
        s_mkt.count = 4;
        const char *def_tk[4] = { "TWSE:2330", "TVC:GOLD", "FX_IDC:USDTWD", "BITSTAMP:BTCUSD" };
        const char *def_lb[4] = { "台積電 2330", "黃金 GOLD", "美元台幣", "比特幣 BTC" };
        for (int i = 0; i < 4; i++) {
            str_copy_z(s_mkt.rows[i].ticker, sizeof(s_mkt.rows[i].ticker), def_tk[i]);
            str_copy_z(s_mkt.rows[i].label, sizeof(s_mkt.rows[i].label), def_lb[i]);
        }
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

/* ---------- TuanTuan 256-Color Companion Home (Page 0, FW-05 + FW-14: Info + Animation + Marquee Chat!) ---------- */

static const char *tt_mood_zh(tt_state_t st)
{
    switch (st) {
        case TT_STATE_WAKE:      return "聆聽中";
        case TT_STATE_WORK:      return "工作中";
        case TT_STATE_CRAFT:     return "創作中";
        case TT_STATE_CELEBRATE: return "慶祝中";
        default:                 return "在線";
    }
}

void hv2_tt_home_hide(void)
{
    if (s_tt_root) {
        for (unsigned i = 0; i < TTAN_STRIP_COUNT; i++) {
            if (s_tt_canvas[i]) {
                lv_image_set_src(s_tt_canvas[i], NULL);
                s_tt_canvas[i] = NULL;
            }
        }
        lv_obj_delete(s_tt_root);
        s_tt_root = NULL;
        s_tt_top_lbl = s_tt_time_lbl = s_tt_sec_lbl = s_tt_sub_lbl = s_tt_chat_box = s_tt_city_lbl = s_tt_hint_lbl = NULL;
    }
    for (unsigned i = 0; i < TTAN_STRIP_COUNT; i++) {
        if (s_tt_i8[i]) { free(s_tt_i8[i]); s_tt_i8[i] = NULL; }
    }
    s_tt.loaded_palette_anim = -1;
    s_tt_last_marquee[0] = 0;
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

        /* Right: 140x140 256-color TuanTuan animation (y=2..142) */
        for (unsigned i = 0; i < TTAN_STRIP_COUNT; i++) {
            s_tt_canvas[i] = lv_canvas_create(s_tt_root);
            if (!s_tt_canvas[i]) {
                hv2_tt_home_hide();
                return false;
            }
            lv_canvas_set_buffer(s_tt_canvas[i], s_tt_i8[i], TTAN_W, TTAN_STRIP_ROWS, LV_COLOR_FORMAT_I8);
            lv_obj_set_pos(s_tt_canvas[i], 176, 2 + (int)(i * TTAN_STRIP_ROWS));
            lv_obj_remove_flag(s_tt_canvas[i], LV_OBJ_FLAG_CLICKABLE);
        }

        /* Left top compact single-row: YYYY/MM/DD  32C  43% (FW-14) */
        s_tt_top_lbl = lv_label_create(s_tt_root);
        lv_obj_set_pos(s_tt_top_lbl, 6, 4);
        lv_obj_set_width(s_tt_top_lbl, 168);
        lv_label_set_long_mode(s_tt_top_lbl, LV_LABEL_LONG_MODE_CLIP);
        lv_obj_set_style_text_font(s_tt_top_lbl, cjk, 0);
        lv_obj_set_style_text_color(s_tt_top_lbl, lv_color_hex(0x73ECD4), 0);

        /* Left big clock HH:MM + SS */
        s_tt_time_lbl = lv_label_create(s_tt_root);
        lv_obj_set_pos(s_tt_time_lbl, 6, 23);
        lv_obj_set_style_text_font(s_tt_time_lbl, &lv_font_montserrat_28, 0);
        lv_obj_set_style_text_color(s_tt_time_lbl, lv_color_hex(0xFFF7DE), 0);

        s_tt_sec_lbl = lv_label_create(s_tt_root);
        lv_obj_set_pos(s_tt_sec_lbl, 94, 33);
        lv_obj_set_style_text_font(s_tt_sec_lbl, cjk, 0);
        lv_obj_set_style_text_color(s_tt_sec_lbl, lv_color_hex(0xFFBE61), 0);

        /* Left city + mood / Pomodoro / reminder status row */
        s_tt_sub_lbl = lv_label_create(s_tt_root);
        lv_obj_set_pos(s_tt_sub_lbl, 6, 56);
        lv_obj_set_width(s_tt_sub_lbl, 168);
        lv_label_set_long_mode(s_tt_sub_lbl, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_style_text_font(s_tt_sub_lbl, cjk, 0);
        lv_obj_set_style_text_color(s_tt_sub_lbl, lv_color_hex(0xA5CFF9), 0);

        /* Left live Muse companion card (FW-14: shows latest Muse chat or 2-city clock) */
        s_tt_chat_box = lv_obj_create(s_tt_root);
        lv_obj_remove_style_all(s_tt_chat_box);
        lv_obj_set_pos(s_tt_chat_box, 6, 76);
        lv_obj_set_size(s_tt_chat_box, 166, 64);
        lv_obj_set_style_radius(s_tt_chat_box, 6, 0);
        lv_obj_set_style_bg_color(s_tt_chat_box, lv_color_hex(0x10223D), 0);
        lv_obj_set_style_bg_opa(s_tt_chat_box, LV_OPA_COVER, 0);
        lv_obj_remove_flag(s_tt_chat_box, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);

        s_tt_city_lbl = lv_label_create(s_tt_chat_box);
        lv_obj_set_pos(s_tt_city_lbl, 5, 4);
        lv_obj_set_size(s_tt_city_lbl, 156, 56);
        lv_label_set_long_mode(s_tt_city_lbl, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_style_text_font(s_tt_city_lbl, cjk, 0);
        lv_obj_set_style_text_line_space(s_tt_city_lbl, 3, 0);
        lv_obj_set_style_text_color(s_tt_city_lbl, lv_color_hex(0xD4E6F8), 0);

        /* Full-width bottom circular marquee ticker (FW-14: Muse reply marquee right below TuanTuan!) */
        s_tt_hint_lbl = lv_label_create(s_tt_root);
        lv_obj_set_pos(s_tt_hint_lbl, 6, 146);
        lv_obj_set_width(s_tt_hint_lbl, 308);
        lv_label_set_long_mode(s_tt_hint_lbl, LV_LABEL_LONG_MODE_SCROLL_CIRCULAR);
        lv_obj_set_style_anim_duration(s_tt_hint_lbl, 14000, 0);
        lv_obj_set_style_text_font(s_tt_hint_lbl, cjk, 0);
        lv_obj_set_style_text_color(s_tt_hint_lbl, lv_color_hex(0x73ECD4), 0);

        s_tt.loaded_palette_anim = -1;
        s_tt.last_step_ms = 0;
        s_tt_last_text_ms = 0;
        s_tt_last_marquee[0] = 0;
        /* FW-05: If Muse changed mood while user was on another page, visibly play it now! */
        if (s_tt_mood_announce) {
            s_tt_mood_announce = false;
            portENTER_CRITICAL(&s_lock);
            ttan_set_state(&s_tt, s_tt_space_mood, ms, 0, s_tt_space_mood);
            portEXIT_CRITICAL(&s_lock);
        }
        ESP_LOGI(V2TAG, "TUANTUAN HOME 1 FREE=%u LARGEST=%u MOOD=%d",
                 (unsigned)esp_get_free_heap_size(),
                 (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
                 (int)s_tt_space_mood);
    }

    /* Drive real persistent state (FW-05): Pomodoro -> WORK, else active Space/Chat mood */
    portENTER_CRITICAL(&s_lock);
    tt_state_t base_mood = focus_running ? TT_STATE_WORK : s_tt_space_mood;
    if (s_tt.state_until_ms == 0 && s_tt.state != base_mood) {
        ttan_set_state(&s_tt, base_mood, ms, 0, base_mood);
    }
    bool step = ttan_tick(&s_tt, ms);
    tt_state_t cur_st = s_tt.state;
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
        char b[96], box_txt[256], mq[420];

        if (synced) {
            time_t local = utc + (7 + place) * 3600;
            struct tm h;
            gmtime_r(&local, &h);
            if (wx_fresh) {
                snprintf(b, sizeof(b), "%04d/%02d/%02d %dC %d%%",
                         h.tm_year + 1900, h.tm_mon + 1, h.tm_mday, temp_c, humid);
            } else {
                snprintf(b, sizeof(b), "%04d/%02d/%02d 氣象更新",
                         h.tm_year + 1900, h.tm_mon + 1, h.tm_mday);
            }
            lv_label_set_text(s_tt_top_lbl, b);

            snprintf(b, sizeof(b), "%02d:%02d", h.tm_hour, h.tm_min);
            lv_label_set_text(s_tt_time_lbl, b);
            snprintf(b, sizeof(b), ":%02d", h.tm_sec);
            lv_label_set_text(s_tt_sec_lbl, b);

            if (flag_due) {
                lv_label_set_text(s_tt_sub_lbl, "提醒時間到! 上鍵清");
                lv_obj_set_style_text_color(s_tt_sub_lbl, lv_color_hex(0xFFBE61), 0);
            } else if (focus_running) {
                int rem_m = (int)(focus_left_ms / 60000);
                int rem_s = (int)((focus_left_ms / 1000) % 60);
                snprintf(b, sizeof(b), "專注中 %02d:%02d", rem_m, rem_s);
                lv_label_set_text(s_tt_sub_lbl, b);
                lv_obj_set_style_text_color(s_tt_sub_lbl, lv_color_hex(0xFFBE61), 0);
            } else {
                bool cloud_ok = hv2_muse_is_online();
                wifi_ap_record_t ap_tmp;
                bool wifi_ok = (esp_wifi_sta_get_ap_info(&ap_tmp) == ESP_OK);
                if (cloud_ok) {
                    snprintf(b, sizeof(b), "%s | %s", city_name ? city_name : "", tt_mood_zh(cur_st));
                    lv_obj_set_style_text_color(s_tt_sub_lbl, lv_color_hex(0xA5CFF9), 0);
                } else if (wifi_ok) {
                    snprintf(b, sizeof(b), "%s | 雲端休眠中", city_name ? city_name : "");
                    lv_obj_set_style_text_color(s_tt_sub_lbl, lv_color_hex(0xFFBE61), 0);
                } else {
                    snprintf(b, sizeof(b), "%s | 離線待命", city_name ? city_name : "");
                    lv_obj_set_style_text_color(s_tt_sub_lbl, lv_color_hex(0xFF7950), 0);
                }
                lv_label_set_text(s_tt_sub_lbl, b);
            }

            if (s_chat_reply[0] || s_chat_user[0]) {
                if (s_chat_user[0]) {
                    snprintf(box_txt, sizeof(box_txt), "你: %.42s\nMuse: %.96s", s_chat_user, s_chat_reply);
                } else {
                    snprintf(box_txt, sizeof(box_txt), "Muse (%s):\n%.120s", s_chat_state, s_chat_reply);
                }
                lv_label_set_text(s_tt_city_lbl, box_txt);
                snprintf(mq, sizeof(mq), "Muse(%s): %s   ", s_chat_state, s_chat_reply[0] ? s_chat_reply : s_chat_user);
                lv_obj_set_style_text_color(s_tt_hint_lbl, lv_color_hex(0xFFBE61), 0);
            } else {
                time_t t1 = utc + (7 + (place + 1) % 3) * 3600;
                time_t t2 = utc + (7 + (place + 2) % 3) * 3600;
                struct tm h1, h2;
                gmtime_r(&t1, &h1); gmtime_r(&t2, &h2);
                static const char *cn[3] = { "胡志明", "臺北", "東京" };
                snprintf(box_txt, sizeof(box_txt), "%s %02d:%02d\n%s %02d:%02d\nMuse 對話待機中",
                         cn[(place + 1) % 3], h1.tm_hour, h1.tm_min,
                         cn[(place + 2) % 3], h2.tm_hour, h2.tm_min);
                lv_label_set_text(s_tt_city_lbl, box_txt);
                snprintf(mq, sizeof(mq), "右上:換城/長按空間  右下:換頁/雙擊上頁/長按回首頁");
                lv_obj_set_style_text_color(s_tt_hint_lbl, lv_color_hex(0x73ECD4), 0);
            }
        } else {
            lv_label_set_text(s_tt_top_lbl, "等待網路校時");
            lv_label_set_text(s_tt_time_lbl, "--:--");
            lv_label_set_text(s_tt_sec_lbl, "");
            lv_label_set_text(s_tt_sub_lbl, "連線中...");
            lv_label_set_text(s_tt_city_lbl, "同步時間與氣象中");
            snprintf(mq, sizeof(mq), "右上:換城/長按空間  右下:換頁/雙擊上頁/長按回首頁");
        }
        /* Only touch circular marquee text when changed so scroll animation never stutters! */
        if (strcmp(mq, s_tt_last_marquee) != 0) {
            str_copy_z(s_tt_last_marquee, sizeof(s_tt_last_marquee), mq);
            lv_label_set_text(s_tt_hint_lbl, s_tt_last_marquee);
        }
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

/* ---------- Full-CJK + Vietnamese LVGL Pages (Translate, Market, Space, Bridge) ---------- */

void hv2_lv_page_hide(void)
{
    if (s_lv_root) {
        lv_obj_delete(s_lv_root);
        s_lv_root = NULL;
        s_lv_bar = s_lv_hdr = s_lv_src = s_lv_body = s_lv_tr_big = s_lv_tr_sub = NULL;
        s_lv_spark_box = s_lv_spark_line = s_lv_foot_l = s_lv_foot_r = NULL;
        for (int i = 0; i < SPACE_MAX_ITEMS; i++) {
            s_lv_rows[i] = NULL;
            s_lv_row_lbl[i] = NULL;
            s_lv_row_bar[i] = NULL;
            s_lv_row_pct[i] = NULL;
        }
    }
    s_lv_kind = 0;
    s_lv_last_ms = 0;
}

static void lv_hide_all_modes(void)
{
    if (!s_lv_root) return;
    lv_obj_add_flag(s_lv_body, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(s_lv_tr_big, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(s_lv_tr_sub, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(s_lv_spark_box, LV_OBJ_FLAG_HIDDEN);
    for (int i = 0; i < SPACE_MAX_ITEMS; i++) {
        if (s_lv_rows[i]) lv_obj_add_flag(s_lv_rows[i], LV_OBJ_FLAG_HIDDEN);
        if (s_lv_row_bar[i]) lv_obj_add_flag(s_lv_row_bar[i], LV_OBJ_FLAG_HIDDEN);
        if (s_lv_row_pct[i]) lv_obj_add_flag(s_lv_row_pct[i], LV_OBJ_FLAG_HIDDEN);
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
        const lv_font_t *big = hv2_translate_big_font();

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

        /* FW-12 + FW-13: 20px LARGE smooth Vietnamese/CJK translated target text + smaller reference below */
        s_lv_tr_big = lv_label_create(s_lv_root);
        lv_obj_set_pos(s_lv_tr_big, 8, 30);
        lv_obj_set_size(s_lv_tr_big, 304, 72);
        lv_label_set_long_mode(s_lv_tr_big, LV_LABEL_LONG_MODE_WRAP);
        lv_obj_set_style_text_font(s_lv_tr_big, big, 0);
        lv_obj_set_style_text_line_space(s_lv_tr_big, 3, 0);
        lv_obj_set_style_text_color(s_lv_tr_big, lv_color_hex(0xFFF7DE), 0);
        lv_obj_add_flag(s_lv_tr_big, LV_OBJ_FLAG_HIDDEN);

        s_lv_tr_sub = lv_label_create(s_lv_root);
        lv_obj_set_pos(s_lv_tr_sub, 8, 104);
        lv_obj_set_size(s_lv_tr_sub, 304, 38);
        lv_label_set_long_mode(s_lv_tr_sub, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_style_text_font(s_lv_tr_sub, cjk, 0);
        lv_obj_set_style_text_line_space(s_lv_tr_sub, 2, 0);
        lv_obj_set_style_text_color(s_lv_tr_sub, lv_color_hex(0xA5CFF9), 0);
        lv_obj_add_flag(s_lv_tr_sub, LV_OBJ_FLAG_HIDDEN);

        /* 4 dedicated full-width single-line rows w/ auto-ellipsis (...) + real LVGL progress bars (FW-06/FW-09) */
        for (int i = 0; i < SPACE_MAX_ITEMS; i++) {
            s_lv_rows[i] = lv_obj_create(s_lv_root);
            lv_obj_remove_style_all(s_lv_rows[i]);
            lv_obj_set_size(s_lv_rows[i], 308, 25);
            lv_obj_set_pos(s_lv_rows[i], 6, 31 + i * 27);
            lv_obj_set_style_radius(s_lv_rows[i], 4, 0);
            lv_obj_set_style_bg_opa(s_lv_rows[i], LV_OPA_TRANSP, 0);
            lv_obj_set_style_border_width(s_lv_rows[i], 0, 0);
            lv_obj_remove_flag(s_lv_rows[i], LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
            lv_obj_add_flag(s_lv_rows[i], LV_OBJ_FLAG_HIDDEN);

            s_lv_row_lbl[i] = lv_label_create(s_lv_rows[i]);
            lv_obj_set_pos(s_lv_row_lbl[i], 4, 4);
            lv_obj_set_width(s_lv_row_lbl[i], 300);
            lv_label_set_long_mode(s_lv_row_lbl[i], LV_LABEL_LONG_MODE_DOTS);
            lv_obj_set_style_text_font(s_lv_row_lbl[i], cjk, 0);
            lv_obj_set_style_text_color(s_lv_row_lbl[i], lv_color_hex(0xFFF7DE), 0);

            /* FW-09: Real visual progress bar + percentage (shown only in BARS mode) */
            s_lv_row_bar[i] = lv_bar_create(s_lv_rows[i]);
            lv_obj_set_pos(s_lv_row_bar[i], 146, 8);
            lv_obj_set_size(s_lv_row_bar[i], 112, 10);
            lv_bar_set_range(s_lv_row_bar[i], 0, 100);
            lv_obj_set_style_radius(s_lv_row_bar[i], 4, LV_PART_MAIN);
            lv_obj_set_style_bg_color(s_lv_row_bar[i], lv_color_hex(0x1B314E), LV_PART_MAIN);
            lv_obj_set_style_bg_opa(s_lv_row_bar[i], LV_OPA_COVER, LV_PART_MAIN);
            lv_obj_set_style_radius(s_lv_row_bar[i], 4, LV_PART_INDICATOR);
            lv_obj_set_style_bg_opa(s_lv_row_bar[i], LV_OPA_COVER, LV_PART_INDICATOR);
            lv_obj_add_flag(s_lv_row_bar[i], LV_OBJ_FLAG_HIDDEN);

            s_lv_row_pct[i] = lv_label_create(s_lv_rows[i]);
            lv_obj_align(s_lv_row_pct[i], LV_ALIGN_RIGHT_MID, -4, 0);
            lv_obj_set_style_text_font(s_lv_row_pct[i], cjk, 0);
            lv_obj_set_style_text_color(s_lv_row_pct[i], lv_color_hex(0xFFBE61), 0);
            lv_obj_add_flag(s_lv_row_pct[i], LV_OBJ_FLAG_HIDDEN);
        }

        /* FW-10: Real LVGL sparkline container & polyline (shown only in SPARK mode) */
        s_lv_spark_box = lv_obj_create(s_lv_root);
        lv_obj_remove_style_all(s_lv_spark_box);
        lv_obj_set_pos(s_lv_spark_box, 10, 66);
        lv_obj_set_size(s_lv_spark_box, 300, 70);
        lv_obj_set_style_radius(s_lv_spark_box, 6, 0);
        lv_obj_set_style_bg_color(s_lv_spark_box, lv_color_hex(0x10223D), 0);
        lv_obj_set_style_bg_opa(s_lv_spark_box, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(s_lv_spark_box, 1, 0);
        lv_obj_set_style_border_color(s_lv_spark_box, lv_color_hex(0x27405C), 0);
        lv_obj_remove_flag(s_lv_spark_box, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_flag(s_lv_spark_box, LV_OBJ_FLAG_HIDDEN);

        s_lv_spark_line = lv_line_create(s_lv_spark_box);
        lv_obj_set_pos(s_lv_spark_line, 0, 0);
        lv_obj_set_style_line_width(s_lv_spark_line, 3, 0);
        lv_obj_set_style_line_color(s_lv_spark_line, lv_color_hex(0x73ECD4), 0);
        lv_obj_set_style_line_rounded(s_lv_spark_line, true, 0);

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
    lv_hide_all_modes();

    char hdr[80], line[160], pct_s[16];
    if (s_space.privacy_cover) {
        lv_obj_remove_flag(s_lv_body, LV_OBJ_FLAG_HIDDEN);
        snprintf(hdr, sizeof(hdr), "Muse 空間 (%u/3) 隱私遮罩", (unsigned)(s_space.active_slot + 1));
        lv_label_set_text(s_lv_hdr, hdr);
        lv_label_set_text(s_lv_src, "已隱藏");
        lv_label_set_text(s_lv_body, "\n已開啟隱私遮罩保護\n長按右上鍵即可解除顯示");
        lv_page_set_footer("長按右上:解除", "右下:下一頁");
        return true;
    }

    if (!s->active) {
        lv_obj_remove_flag(s_lv_body, LV_OBJ_FLAG_HIDDEN);
        snprintf(hdr, sizeof(hdr), "Muse 空間 (%u/3) 04/10", (unsigned)(s_space.active_slot + 1));
        lv_label_set_text(s_lv_hdr, hdr);
        lv_label_set_text(s_lv_src, "待推送");
        lv_label_set_text(s_lv_body,
                          "目前尚無看板資料\n"
                          "請在手機對 Muse 說「推看板到 S3」\n"
                          "支援：清單・進度條・折線・KPI・HTML投屏");
        lv_page_set_footer("右上:切槽/遮罩", "右下:下一頁");
        return true;
    }

    snprintf(hdr, sizeof(hdr), "%s%s", s->title, stale ? " [過期]" : "");
    lv_label_set_text(s_lv_hdr, hdr);
    lv_label_set_text(s_lv_src, s->source[0] ? s->source : "Muse");

    int n = s->item_count > SPACE_MAX_ITEMS ? SPACE_MAX_ITEMS : s->item_count;
    if (s->mode == SPACE_MODE_SPARK) {
        /* FW-10: Headline row 0 + real LVGL sparkline polyline! */
        if (n > 0) {
            lv_obj_remove_flag(s_lv_rows[0], LV_OBJ_FLAG_HIDDEN);
            lv_obj_set_style_bg_opa(s_lv_rows[0], LV_OPA_TRANSP, 0);
            lv_obj_set_style_border_width(s_lv_rows[0], 0, 0);
            lv_obj_set_width(s_lv_row_lbl[0], 300);
            snprintf(line, sizeof(line), "%s  %s  %s",
                     s->items[0].label, s->items[0].value, s->items[0].delta);
            uint32_t col = s->items[0].color == SPACE_COL_MINT ? 0x73ECD4
                         : s->items[0].color == SPACE_COL_GOLD ? 0xFFBE61
                         : s->items[0].color == SPACE_COL_RED  ? 0xFF7950 : 0xFFF7DE;
            lv_obj_set_style_text_color(s_lv_row_lbl[0], lv_color_hex(col), 0);
            lv_label_set_text(s_lv_row_lbl[0], line);
        }
        lv_obj_remove_flag(s_lv_spark_box, LV_OBJ_FLAG_HIDDEN);
        int sc = s->spark_count > SPACE_MAX_SPARK ? SPACE_MAX_SPARK : s->spark_count;
        if (sc >= 2) {
            for (int i = 0; i < sc; i++) {
                int v = s->spark[i] > 100 ? 100 : s->spark[i];
                s_lv_spark_pts[i].x = (lv_value_precise_t)(10 + (i * 280) / (sc - 1));
                s_lv_spark_pts[i].y = (lv_value_precise_t)(60 - (v * 50) / 100);
            }
            lv_line_set_points(s_lv_spark_line, s_lv_spark_pts, (uint32_t)sc);
            uint32_t lcol = (s->spark[sc - 1] >= s->spark[0]) ? 0x73ECD4 : 0xFF7950;
            lv_obj_set_style_line_color(s_lv_spark_line, lv_color_hex(lcol), 0);
        } else {
            s_lv_spark_pts[0].x = 10; s_lv_spark_pts[0].y = 35;
            s_lv_spark_pts[1].x = 290; s_lv_spark_pts[1].y = 35;
            lv_line_set_points(s_lv_spark_line, s_lv_spark_pts, 2);
        }
        lv_page_set_footer("右上:切槽/遮罩", "右下:下一頁");
        return true;
    }

    if (n == 0) {
        lv_obj_remove_flag(s_lv_body, LV_OBJ_FLAG_HIDDEN);
        lv_label_set_text(s_lv_body, "（無細項）");
    } else {
        for (int i = 0; i < n; i++) {
            lv_obj_remove_flag(s_lv_rows[i], LV_OBJ_FLAG_HIDDEN);
            bool selected = (s->mode == SPACE_MODE_LIST && i == (int)s->cursor);
            bool is_last = (s->mode == SPACE_MODE_LIST && i + 1 == n);
            if (selected) {
                lv_obj_set_style_bg_color(s_lv_rows[i], lv_color_hex(0x1E4D7B), 0);
                lv_obj_set_style_bg_opa(s_lv_rows[i], LV_OPA_COVER, 0);
                /* FW-03: Gold border cue on last item so user sees next click exits page! */
                lv_obj_set_style_border_width(s_lv_rows[i], is_last ? 1 : 0, 0);
                lv_obj_set_style_border_color(s_lv_rows[i], lv_color_hex(0xFFBE61), 0);
            } else {
                lv_obj_set_style_bg_opa(s_lv_rows[i], LV_OPA_TRANSP, 0);
                lv_obj_set_style_border_width(s_lv_rows[i], 0, 0);
            }

            if (s->mode == SPACE_MODE_LIST) {
                lv_obj_set_width(s_lv_row_lbl[i], 300);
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
                lv_label_set_text(s_lv_row_lbl[i], line);
            } else if (s->mode == SPACE_MODE_BARS) {
                /* FW-09: Label (138px) + Real visual progress bar (112px) + pct% right-aligned! */
                lv_obj_set_width(s_lv_row_lbl[i], 138);
                lv_obj_set_style_text_color(s_lv_row_lbl[i], lv_color_hex(0xFFF7DE), 0);
                lv_label_set_text(s_lv_row_lbl[i], s->items[i].label);

                uint8_t p = s->items[i].pct > 100 ? 100 : s->items[i].pct;
                uint32_t bcol = (p >= 100) ? 0x73ECD4 : (p > 0 ? 0xFFBE61 : 0x4A6280);
                lv_obj_remove_flag(s_lv_row_bar[i], LV_OBJ_FLAG_HIDDEN);
                lv_obj_set_style_bg_color(s_lv_row_bar[i], lv_color_hex(bcol), LV_PART_INDICATOR);
                lv_bar_set_value(s_lv_row_bar[i], p, LV_ANIM_OFF);

                lv_obj_remove_flag(s_lv_row_pct[i], LV_OBJ_FLAG_HIDDEN);
                snprintf(pct_s, sizeof(pct_s), "%u%%", (unsigned)p);
                lv_obj_set_style_text_color(s_lv_row_pct[i], lv_color_hex(bcol), 0);
                lv_label_set_text(s_lv_row_pct[i], pct_s);
            } else {
                lv_obj_set_width(s_lv_row_lbl[i], 300);
                snprintf(line, sizeof(line), "%s  %s  %s",
                         s->items[i].label, s->items[i].value, s->items[i].delta);
                uint32_t col = s->items[i].color == SPACE_COL_MINT ? 0x73ECD4
                             : s->items[i].color == SPACE_COL_GOLD ? 0xFFBE61
                             : s->items[i].color == SPACE_COL_RED  ? 0xFF7950 : 0xFFF7DE;
                lv_obj_set_style_text_color(s_lv_row_lbl[i], lv_color_hex(col), 0);
                lv_label_set_text(s_lv_row_lbl[i], line);
            }
        }
    }

    if (s->mode == SPACE_MODE_LIST && n > 0) {
        bool at_last = ((int)s->cursor + 1 >= n);
        lv_page_set_footer(hv2_space_has_multi_slots() ? "右上:勾選/雙擊切槽" : "右上:勾選/長按遮罩",
                           at_last ? "右下:下一頁/雙擊上" : "右下:下一項/雙擊上");
    } else {
        char lf[40];
        snprintf(lf, sizeof(lf), "右上:%s/遮罩", s->top_act[0] ? s->top_act : "切槽");
        lv_page_set_footer(lf, "右下:下一頁/雙擊上");
    }
    return true;
}

bool hv2_space_has_multi_slots(void)
{
    int cnt = 0;
    for (int i = 0; i < SPACE_MAX_SLOTS; i++) if (s_space.slots[i].active) cnt++;
    return cnt > 1;
}

bool hv2_space_step_bottom(int dir)
{
    bool stayed = space_list_step(&s_space, dir);
    save_blob_nvs("hor_space", "store2", &s_space, sizeof(s_space));
    return stayed;
}

bool hv2_space_handle_bottom_short(void)
{
    return hv2_space_step_bottom(+1);
}

bool hv2_space_key(int cmd)
{
    /* cmd: 2=top short, 3=top long, 6=top double-click (always switch slot!) */
    if (cmd == 6) {
        if (space_next_slot(&s_space)) {
            save_blob_nvs("hor_space", "store2", &s_space, sizeof(s_space));
            return true;
        }
        return false;
    }
    if (cmd == 3) {
        char act[32]; int idx = -1;
        space_handle_button(&s_space, 2, act, sizeof(act), &idx);
        save_blob_nvs("hor_space", "store2", &s_space, sizeof(s_space));
        return true;
    }
    if (cmd == 2) {
        char act[32]; int idx = -1;
        if (space_handle_button(&s_space, 1, act, sizeof(act), &idx)) {
            save_blob_nvs("hor_space", "store2", &s_space, sizeof(s_space));
            hv2_notify_muse_done();
            return true;
        }
        return space_next_slot(&s_space);
    }
    return false;
}

int hv2_bridge_count(void) { return (int)s_bridge.count; }

bool hv2_lv_bridge_tick(int64_t ms, bool force)
{
    if (hv2_needs_ram_yield()) { hv2_lv_page_hide(); return false; }
    bool need_draw = force || !s_lv_root || s_lv_kind != 2 || (ms - s_lv_last_ms >= 1000);
    if (!need_draw) return true;
    s_lv_last_ms = ms;

    if (!lv_page_ensure(2, 0x232853)) return false;
    lv_hide_all_modes();
    lv_obj_remove_flag(s_lv_body, LV_OBJ_FLAG_HIDDEN);

    char hdr[64], body[320];
    snprintf(hdr, sizeof(hdr), "智慧家電橋接 (%u/%d)", s_bridge.count, BRIDGE_MAX_DEVICES);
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

/* ---------- Autonomous TradingView Live Financial Market Page (Page 02, FW-11) ---------- */

bool hv2_market_wants_fetch(int64_t ms)
{
    /* Peek only! Caller calls hv2_market_mark_dispatched() ONLY once task starts (never drops user clicks!) */
    if (atomic_load(&s_mkt_force_fetch)) return true;
    return ms >= s_mkt_next_fetch_ms;
}

void hv2_market_mark_dispatched(void)
{
    atomic_store(&s_mkt_force_fetch, false);
    atomic_store(&s_mkt_fetching, true);
}

typedef struct { char *buf; size_t used, cap; } mkt_http_ctx_t;

static esp_err_t mkt_http_ev(esp_http_client_event_t *e)
{
    mkt_http_ctx_t *c = (mkt_http_ctx_t *)e->user_data;
    if (e->event_id == HTTP_EVENT_ON_DATA && c && c->buf && c->used + (size_t)e->data_len < c->cap) {
        memcpy(c->buf + c->used, e->data, (size_t)e->data_len);
        c->used += (size_t)e->data_len;
        c->buf[c->used] = 0;
    }
    return ESP_OK;
}

void hv2_market_fetch_sync(void)
{
    int64_t now_ms = esp_timer_get_time() / 1000;
    s_mkt_next_fetch_ms = now_ms + 600000; /* 10-minute polite cadence */

    char *resp = malloc(2048);
    if (!resp) { str_copy_z(s_mkt_err, sizeof(s_mkt_err), "RAM不足"); return; }
    resp[0] = 0;

    char req_body[320];
    size_t pos = (size_t)snprintf(req_body, sizeof(req_body), "{\"symbols\":{\"tickers\":[");
    int cnt = s_mkt.count > MKT_MAX_ITEMS ? MKT_MAX_ITEMS : s_mkt.count;
    for (int i = 0; i < cnt && pos + 40 < sizeof(req_body); i++) {
        pos += (size_t)snprintf(req_body + pos, sizeof(req_body) - pos, "%s\"%s\"",
                                i ? "," : "", s_mkt.rows[i].ticker);
    }
    snprintf(req_body + pos, sizeof(req_body) - pos, "]},\"columns\":[\"name\",\"close\",\"change\"]}");

    mkt_http_ctx_t hctx = { .buf = resp, .used = 0, .cap = 2048 };
    esp_http_client_config_t cfg = {
        .url = "https://scanner.tradingview.com/global/scan",
        .method = HTTP_METHOD_POST,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .event_handler = mkt_http_ev,
        .user_data = &hctx,
        .timeout_ms = 6000,
        .disable_auto_redirect = true,
        .buffer_size = 768,
        .buffer_size_tx = 512,
    };
    esp_http_client_handle_t cl = esp_http_client_init(&cfg);
    int parsed = 0;
    if (cl) {
        esp_http_client_set_header(cl, "Content-Type", "application/json");
        esp_http_client_set_header(cl, "User-Agent", "muse-horizon-s3/3.0");
        esp_http_client_set_post_field(cl, req_body, (int)strlen(req_body));
        esp_err_t err = esp_http_client_perform(cl);
        int code = esp_http_client_get_status_code(cl);
        esp_http_client_cleanup(cl);
        ESP_LOGI(V2TAG, "HORIZON MARKET HTTP %d ERR %d LEN %u", code, (int)err, (unsigned)hctx.used);
        if (err == ESP_OK && code == 200 && hctx.used > 10) {
            cJSON *root = cJSON_Parse(resp);
            const cJSON *data = root ? cJSON_GetObjectItemCaseSensitive(root, "data") : NULL;
            if (cJSON_IsArray(data)) {
                int dn = cJSON_GetArraySize(data);
                for (int i = 0; i < dn; i++) {
                    const cJSON *row = cJSON_GetArrayItem(data, i);
                    const char *sym = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(row, "s"));
                    const cJSON *d = cJSON_GetObjectItemCaseSensitive(row, "d");
                    if (!sym || !cJSON_IsArray(d) || cJSON_GetArraySize(d) < 3) continue;
                    const cJSON *jcl = cJSON_GetArrayItem(d, 1);
                    const cJSON *jch = cJSON_GetArrayItem(d, 2);
                    if (!cJSON_IsNumber(jcl)) continue;
                    double clv = jcl->valuedouble;
                    double chv = cJSON_IsNumber(jch) ? jch->valuedouble : 0.0;
                    for (int k = 0; k < cnt; k++) {
                        if (strcasecmp(s_mkt.rows[k].ticker, sym) == 0) {
                            portENTER_CRITICAL(&s_lock);
                            if (clv >= 10000.0) snprintf(s_mkt.rows[k].price, sizeof(s_mkt.rows[k].price), "%.0f", clv);
                            else if (clv >= 100.0) snprintf(s_mkt.rows[k].price, sizeof(s_mkt.rows[k].price), "%.1f", clv);
                            else snprintf(s_mkt.rows[k].price, sizeof(s_mkt.rows[k].price), "%.2f", clv);
                            snprintf(s_mkt.rows[k].delta, sizeof(s_mkt.rows[k].delta), "%+.2f%%", chv);
                            s_mkt.rows[k].dir = chv > 0.005 ? 1 : (chv < -0.005 ? -1 : 0);
                            s_mkt.rows[k].valid = 1;
                            portEXIT_CRITICAL(&s_lock);
                            parsed++;
                            break;
                        }
                    }
                }
            }
            if (root) cJSON_Delete(root);
        } else {
            snprintf(s_mkt_err, sizeof(s_mkt_err), "HTTP %d", code);
        }
    }
    free(resp);
    atomic_store(&s_mkt_fetching, false);
    if (parsed > 0) {
        s_mkt_updated_utc = time(NULL);
        s_mkt_fetch_seq++;
        s_mkt_err[0] = 0;
        ESP_LOGI(V2TAG, "HORIZON MARKET OK %d/%d seq=%u", parsed, cnt, (unsigned)s_mkt_fetch_seq);
    } else {
        s_mkt_next_fetch_ms = now_ms + 30000; /* retry in 30s if transient fail */
    }
}

bool hv2_lv_market_tick(int64_t ms, time_t utc, bool force)
{
    if (hv2_needs_ram_yield()) { hv2_lv_page_hide(); return false; }
    bool fetching = atomic_load(&s_mkt_fetching) || atomic_load(&s_mkt_force_fetch);
    bool need_draw = force || fetching || !s_lv_root || s_lv_kind != 5 || (ms - s_lv_last_ms >= 1000);
    if (!need_draw) return true;
    s_lv_last_ms = ms;

    bool stale = (s_mkt_updated_utc > 0 && utc > 1700000000 && utc > s_mkt_updated_utc + 1800);
    if (!lv_page_ensure(5, fetching ? 0x1E4D7B : (stale ? 0x95465C : 0x163A5F))) return false;
    lv_hide_all_modes();

    char hdr[64], src[32], line[128];
    snprintf(hdr, sizeof(hdr), "全球財經行情%s 03/10", stale ? " [過期]" : "");
    lv_label_set_text(s_lv_hdr, hdr);
    if (fetching) {
        snprintf(src, sizeof(src), "更新中...");
    } else if (s_mkt_updated_utc > 1700000000) {
        time_t loc = s_mkt_updated_utc + 7 * 3600;
        struct tm h; gmtime_r(&loc, &h);
        snprintf(src, sizeof(src), "TV %02d:%02d:%02d", h.tm_hour, h.tm_min, h.tm_sec);
    } else if (s_mkt_err[0]) {
        snprintf(src, sizeof(src), "%s", s_mkt_err);
    } else {
        snprintf(src, sizeof(src), "TradingView");
    }
    lv_label_set_text(s_lv_src, src);

    int cnt = s_mkt.count > MKT_MAX_ITEMS ? MKT_MAX_ITEMS : s_mkt.count;
    for (int i = 0; i < cnt; i++) {
        lv_obj_remove_flag(s_lv_rows[i], LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_style_bg_opa(s_lv_rows[i], LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(s_lv_rows[i], 0, 0);
        lv_obj_set_width(s_lv_row_lbl[i], 300);
        if (s_mkt.rows[i].valid) {
            snprintf(line, sizeof(line), "%s   %s   %s",
                     s_mkt.rows[i].label, s_mkt.rows[i].price, s_mkt.rows[i].delta);
            uint32_t col = s_mkt.rows[i].dir > 0 ? 0x73ECD4 : (s_mkt.rows[i].dir < 0 ? 0xFF7950 : 0xFFF7DE);
            lv_obj_set_style_text_color(s_lv_row_lbl[i], lv_color_hex(col), 0);
        } else {
            snprintf(line, sizeof(line), "%s   報價載入中...", s_mkt.rows[i].label);
            lv_obj_set_style_text_color(s_lv_row_lbl[i], lv_color_hex(0xA5CFF9), 0);
        }
        lv_label_set_text(s_lv_row_lbl[i], line);
    }
    lv_page_set_footer(fetching ? "TradingView 重整中..." : "右上:重整報價", "右下:下一頁/雙擊上");
    return true;
}

bool hv2_market_key(int cmd)
{
    if (cmd == 2) {
        atomic_store(&s_mkt_fetching, true);
        atomic_store(&s_mkt_force_fetch, true);
        ESP_LOGI(V2TAG, "HORIZON MARKET MANUAL REFRESH REQUESTED");
        return true;
    }
    return false;
}

/* ---------- Legacy Chat Helper (Now Unified Directly into Home Page 0!) ---------- */

bool hv2_lv_chat_tick(int64_t ms, bool force)
{
    if (hv2_needs_ram_yield()) { hv2_lv_page_hide(); return false; }
    bool need_draw = force || !s_lv_root || s_lv_kind != 3 || (ms - s_lv_last_ms >= 1000);
    if (!need_draw) return true;
    s_lv_last_ms = ms;

    if (!lv_page_ensure(3, 0x1A3D6E)) return false;
    lv_hide_all_modes();
    lv_obj_remove_flag(s_lv_body, LV_OBJ_FLAG_HIDDEN);
    lv_label_set_text(s_lv_hdr, "Muse 對話視窗");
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

/* ---------- Page 01: Bilingual Translate (FW-12 Full Vietnamese Tones + FW-13 20px Large Target!) ---------- */

static const char *tr_pair_label(int p)
{
    switch (p % 3) {
        case 1: return "中 / 日";
        case 2: return "中 / 英";
        default: return "中 / 越";
    }
}

bool hv2_lv_translate_tick(int64_t ms, bool force)
{
    if (hv2_needs_ram_yield()) { hv2_lv_page_hide(); return false; }
    bool need_draw = force || !s_lv_root || s_lv_kind != 4 || (ms - s_lv_last_ms >= 1000);
    if (!need_draw) return true;
    s_lv_last_ms = ms;

    if (!lv_page_ensure(4, 0x165B50)) return false;
    lv_hide_all_modes();
    lv_label_set_text(s_lv_hdr, "即時翻譯  02/10");
    lv_label_set_text(s_lv_src, tr_pair_label(s_tr_pair));

    if (!s_tr_dst[0]) {
        lv_obj_remove_flag(s_lv_body, LV_OBJ_FLAG_HIDDEN);
        char body[256];
        snprintf(body, sizeof(body),
                 "目前語系：%s（全聲調大字顯示）\n"
                 "・對 Muse 說「把這句翻成越文推到 S3」\n"
                 "・麥克風到貨後：長按右上鍵開口即譯",
                 tr_pair_label(s_tr_pair));
        lv_label_set_text(s_lv_body, body);
    } else {
        /* FW-13: Large 20px target translation on top for showing directly to staff; small ref below! */
        lv_obj_remove_flag(s_lv_tr_big, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(s_lv_tr_sub, LV_OBJ_FLAG_HIDDEN);
        lv_label_set_text(s_lv_tr_big, s_tr_dst);
        char sub[280];
        if (s_tr_note[0] && s_tr_src[0]) {
            snprintf(sub, sizeof(sub), "讀音: %s\n原文: %s", s_tr_note, s_tr_src);
        } else if (s_tr_note[0]) {
            snprintf(sub, sizeof(sub), "讀音: %s", s_tr_note);
        } else {
            snprintf(sub, sizeof(sub), "原文: %s", s_tr_src);
        }
        lv_label_set_text(s_lv_tr_sub, sub);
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
        int band = json_int(cJSON_GetObjectItemCaseSensitive(params, "band"), -1);
        int ttl = json_int(cJSON_GetObjectItemCaseSensitive(params, "ttl_s"), 0);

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
        /* FW-08 CRITICAL FIX: accept slot as EITHER JSON integer OR string ("0", "1", "2")! */
        int slot = json_int(cJSON_GetObjectItemCaseSensitive(params, "slot"), 0);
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
        inc.updated_utc = json_u32(cJSON_GetObjectItemCaseSensitive(params, "updated_utc"), (uint32_t)time(NULL));
        inc.stale_after_s = json_u32(cJSON_GetObjectItemCaseSensitive(params, "stale_after_s"), 3600u);

        const cJSON *items = cJSON_GetObjectItemCaseSensitive(params, "items");
        cJSON *parsed_items = NULL;
        if (cJSON_IsString(items) && items->valuestring) {
            parsed_items = cJSON_Parse(items->valuestring);
            if (parsed_items) items = parsed_items;
        }
        if (cJSON_IsArray(items)) {
            int n = cJSON_GetArraySize(items);
            if (n > SPACE_MAX_ITEMS) n = SPACE_MAX_ITEMS;
            inc.item_count = (uint8_t)n;
            for (int i = 0; i < n; i++) {
                const cJSON *it = cJSON_GetArrayItem(items, i);
                const char *iid = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(it, "id"));
                const char *lb = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(it, "label"));
                const char *vl = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(it, "value"));
                const char *dl = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(it, "delta"));
                if (iid) str_copy_z(inc.items[i].id, sizeof(inc.items[i].id), iid);
                if (lb) str_copy_z(inc.items[i].label, sizeof(inc.items[i].label), lb);
                if (vl) str_copy_z(inc.items[i].value, sizeof(inc.items[i].value), vl);
                if (dl) str_copy_z(inc.items[i].delta, sizeof(inc.items[i].delta), dl);
                inc.items[i].color = (uint8_t)json_int(cJSON_GetObjectItemCaseSensitive(it, "color"), 0);
                inc.items[i].pct = (uint8_t)json_int(cJSON_GetObjectItemCaseSensitive(it, "pct"), 0);
                inc.items[i].checked = json_bool(cJSON_GetObjectItemCaseSensitive(it, "checked"), false) ? 1 : 0;
            }
        }
        if (parsed_items) cJSON_Delete(parsed_items);

        const cJSON *sp = cJSON_GetObjectItemCaseSensitive(params, "spark");
        cJSON *parsed_sp = NULL;
        if (cJSON_IsString(sp) && sp->valuestring) {
            parsed_sp = cJSON_Parse(sp->valuestring);
            if (parsed_sp) sp = parsed_sp;
        }
        if (cJSON_IsArray(sp)) {
            int n = cJSON_GetArraySize(sp);
            if (n > SPACE_MAX_SPARK) n = SPACE_MAX_SPARK;
            inc.spark_count = (uint8_t)n;
            for (int i = 0; i < n; i++) {
                const cJSON *pt = cJSON_GetArrayItem(sp, i);
                int v = json_int(pt, 0);
                if (v < 0) v = 0;
                if (v > 100) v = 100;
                inc.spark[i] = (uint8_t)v;
            }
        }
        if (parsed_sp) cJSON_Delete(parsed_sp);

        bool force_reset = json_bool(cJSON_GetObjectItemCaseSensitive(params, "force_reset"), false);
        if (!space_upsert_ex(&s_space, slot, &inc, force_reset)) {
            return mk_err("invalid_params", "slot 0..2 and non-empty title required");
        }
        save_blob_nvs("hor_space", "store2", &s_space, sizeof(s_space));
        /* FW-05: Persist mood & mark for visible playback when returning to Home! */
        s_tt_space_mood = (tt_state_t)(inc.mood <= 4 ? inc.mood : 0);
        s_tt_mood_announce = true;
        atomic_store(&s_jump_page, 3); /* Page 3 = Muse Space */
        hv2_tt_event(s_tt_space_mood, 0, s_tt_space_mood);
        muse_state_set_asleep(false);
        muse_state_poke();
        cJSON *res = mk_ok_msg("status", "space_saved");
        cJSON *pl = res ? cJSON_GetObjectItemCaseSensitive(res, "payload") : NULL;
        if (pl) cJSON_AddNumberToObject(pl, "slot", slot);
        return res;
    }

    if (strcmp(command, "horizon.space.get") == 0) {
        const cJSON *js = params ? cJSON_GetObjectItemCaseSensitive(params, "slot") : NULL;
        int want_slot = js ? json_int(js, -1) : -1;
        cJSON *r = cJSON_CreateObject();
        cJSON_AddBoolToObject(r, "ok", true);
        cJSON *pl = cJSON_AddObjectToObject(r, "payload");
        cJSON_AddNumberToObject(pl, "active_slot", s_space.active_slot);
        cJSON_AddBoolToObject(pl, "privacy_cover", s_space.privacy_cover != 0);
        cJSON *arr = cJSON_AddArrayToObject(pl, "slots");
        static const char *mnames[4] = { "kpi", "spark", "bars", "list" };
        static const char *moods[5] = { "idle", "wake", "work", "craft", "celebrate" };
        for (int i = 0; i < SPACE_MAX_SLOTS; i++) {
            if (want_slot >= 0 && i != want_slot) continue;
            const space_slot_t *s = &s_space.slots[i];
            if (!s->active) continue;
            cJSON *so = cJSON_CreateObject();
            cJSON_AddNumberToObject(so, "slot", i);
            cJSON_AddStringToObject(so, "id", s->id);
            cJSON_AddStringToObject(so, "title", s->title);
            cJSON_AddStringToObject(so, "mode", mnames[s->mode < 4 ? s->mode : 0]);
            cJSON_AddStringToObject(so, "mood", moods[s->mood <= 4 ? s->mood : 0]);
            cJSON_AddStringToObject(so, "source", s->source);
            cJSON_AddNumberToObject(so, "cursor", s->cursor);
            cJSON_AddNumberToObject(so, "updated_utc", s->updated_utc);
            cJSON_AddNumberToObject(so, "stale_after_s", s->stale_after_s);
            cJSON *its = cJSON_AddArrayToObject(so, "items");
            for (int j = 0; j < s->item_count && j < SPACE_MAX_ITEMS; j++) {
                cJSON *io = cJSON_CreateObject();
                if (s->items[j].id[0]) cJSON_AddStringToObject(io, "id", s->items[j].id);
                cJSON_AddStringToObject(io, "label", s->items[j].label);
                cJSON_AddStringToObject(io, "value", s->items[j].value);
                cJSON_AddStringToObject(io, "delta", s->items[j].delta);
                cJSON_AddNumberToObject(io, "pct", s->items[j].pct);
                cJSON_AddBoolToObject(io, "checked", s->items[j].checked != 0);
                cJSON_AddItemToArray(its, io);
            }
            /* FW-10: Include spark array in horizon.space.get readback! */
            cJSON *spa = cJSON_AddArrayToObject(so, "spark");
            for (int j = 0; j < s->spark_count && j < SPACE_MAX_SPARK; j++) {
                cJSON_AddItemToArray(spa, cJSON_CreateNumber(s->spark[j]));
            }
            cJSON_AddItemToArray(arr, so);
        }
        return r;
    }

    if (strcmp(command, "horizon.market.set") == 0) {
        /* FW-11: Let Muse swap up to 4 live TradingView tickers + Chinese labels, persisted in NVS! */
        const cJSON *jtk = cJSON_GetObjectItemCaseSensitive(params, "tickers");
        const cJSON *jlb = cJSON_GetObjectItemCaseSensitive(params, "labels");
        mkt_cfg_t nc = { .magic = MKT_MAGIC, .count = 0 };
        if (cJSON_IsArray(jtk)) {
            int n = cJSON_GetArraySize(jtk);
            if (n > MKT_MAX_ITEMS) n = MKT_MAX_ITEMS;
            for (int i = 0; i < n; i++) {
                const char *tk = cJSON_GetStringValue(cJSON_GetArrayItem(jtk, i));
                if (!tk || !*tk) continue;
                str_copy_z(nc.rows[nc.count].ticker, sizeof(nc.rows[nc.count].ticker), tk);
                const char *lb = (cJSON_IsArray(jlb) && i < cJSON_GetArraySize(jlb))
                               ? cJSON_GetStringValue(cJSON_GetArrayItem(jlb, i)) : NULL;
                const char *colon = strchr(tk, ':');
                str_copy_z(nc.rows[nc.count].label, sizeof(nc.rows[nc.count].label),
                           (lb && *lb) ? lb : (colon ? colon + 1 : tk));
                nc.count++;
            }
        } else if (cJSON_IsString(jtk) && jtk->valuestring) {
            char buf[160]; str_copy_z(buf, sizeof(buf), jtk->valuestring);
            char lbuf[128] = {0};
            if (cJSON_IsString(jlb) && jlb->valuestring) str_copy_z(lbuf, sizeof(lbuf), jlb->valuestring);
            char *sp1 = NULL, *sp2 = NULL;
            char *tok = strtok_r(buf, ",", &sp1);
            char *ltok = lbuf[0] ? strtok_r(lbuf, ",", &sp2) : NULL;
            while (tok && nc.count < MKT_MAX_ITEMS) {
                while (*tok == ' ') tok++;
                if (*tok) {
                    str_copy_z(nc.rows[nc.count].ticker, sizeof(nc.rows[nc.count].ticker), tok);
                    const char *colon = strchr(tok, ':');
                    if (ltok) { while (*ltok == ' ') ltok++; }
                    str_copy_z(nc.rows[nc.count].label, sizeof(nc.rows[nc.count].label),
                               (ltok && *ltok) ? ltok : (colon ? colon + 1 : tok));
                    nc.count++;
                }
                tok = strtok_r(NULL, ",", &sp1);
                if (ltok) ltok = strtok_r(NULL, ",", &sp2);
            }
        }
        if (nc.count == 0) return mk_err("invalid_params", "provide 1..4 TradingView tickers e.g. TWSE:2330,TVC:GOLD");
        portENTER_CRITICAL(&s_lock);
        s_mkt = nc;
        s_mkt_updated_utc = 0;
        portEXIT_CRITICAL(&s_lock);
        save_blob_nvs("hor_mkt", "cfg", &s_mkt, sizeof(s_mkt));
        atomic_store(&s_mkt_force_fetch, true);
        atomic_store(&s_jump_page, 2); /* Page 2 = Live Market */
        muse_state_set_asleep(false);
        muse_state_poke();
        return mk_ok_msg("status", "market_updated");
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
        /* FW-14 + FW-05: Jump directly to Companion Home (Page 0) with marquee + animated TuanTuan! */
        tt_state_t mst = TT_STATE_CELEBRATE;
        if (st && strstr(st, "聆聽")) mst = TT_STATE_WAKE;
        else if (st && strstr(st, "思考")) mst = TT_STATE_WORK;
        else if (st && strstr(st, "待命")) mst = TT_STATE_IDLE;
        s_tt_space_mood = (mst == TT_STATE_CELEBRATE) ? TT_STATE_IDLE : mst;
        s_tt_mood_announce = true;
        atomic_store(&s_jump_page, 0);
        hv2_tt_event(mst, mst == TT_STATE_CELEBRATE ? 8000 : 0, s_tt_space_mood);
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
        atomic_store(&s_jump_page, 1); /* Page 1 = Translate */
        hv2_tt_event(TT_STATE_CRAFT, 4000, s_tt_space_mood);
        muse_state_set_asleep(false);
        muse_state_poke();
        return mk_ok_msg("status", "translate_displayed");
    }

    if (strcmp(command, "horizon.space.clear") == 0) {
        const cJSON *js = cJSON_GetObjectItemCaseSensitive(params, "slot");
        int slot = json_int(js, -1);
        if (!space_clear_slot(&s_space, slot)) return mk_err("invalid_params", "slot 0..2 required");
        save_blob_nvs("hor_space", "store2", &s_space, sizeof(s_space));
        return mk_ok_msg("status", "cleared");
    }

    if (strcmp(command, "horizon.bridge.enroll") == 0) {
        const char *name = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(params, "name"));
        const char *host = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(params, "host"));
        const char *path = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(params, "default_path"));
        uint16_t port = (uint16_t)json_int(cJSON_GetObjectItemCaseSensitive(params, "port"), 80);
        const char *proto = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(params, "proto"));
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
        str_copy_z(s_chat_reply, sizeof(s_chat_reply), "要帶傘，午後降雨機率 70%，氣溫 19~24C，建議帶折疊傘。");
        str_copy_z(s_chat_state, sizeof(s_chat_state), "已回覆");
        s_chat_offset = 0;
        portEXIT_CRITICAL(&s_lock);
        atomic_store(&s_jump_page, 0);
        printf("HV2 CHAT_DEMO OK\n"); fflush(stdout);
        return true;
    }
    if (!strcmp(line, "tr.demo")) {
        portENTER_CRITICAL(&s_lock);
        s_tr_pair = 0;
        str_copy_z(s_tr_src, sizeof(s_tr_src), "請問可以帶15公斤的狗坐在戶外嗎？");
        str_copy_z(s_tr_dst, sizeof(s_tr_dst), "Cho tôi hỏi, tôi có thể mang theo chó 15kg ngồi ngoài trời không?");
        str_copy_z(s_tr_note, sizeof(s_tr_note), "cho toy hoy, toy co the mang theo cho...");
        portEXIT_CRITICAL(&s_lock);
        atomic_store(&s_jump_page, 1);
        printf("HV2 TR_DEMO OK\n"); fflush(stdout);
        return true;
    }
    if (!strcmp(line, "slot.test")) {
        /* FW-08/FW-09/FW-10 live self-test: write string slot:"1" (bars) + slot:"2" (spark), verify slot 0 untouched, then clear 1 & 2! */
        cJSON *p1 = cJSON_Parse("{\"slot\":\"1\",\"mode\":\"bars\",\"title\":\"進度條自測\",\"items\":[{\"label\":\"階段A\",\"pct\":100},{\"label\":\"階段B\",\"pct\":50},{\"label\":\"階段C\",\"pct\":0}]}");
        cJSON *p2 = cJSON_Parse("{\"slot\":\"2\",\"mode\":\"spark\",\"title\":\"折線圖自測\",\"items\":[{\"label\":\"GOLD\",\"value\":\"3636\",\"delta\":\"+0.3%\",\"color\":1}],\"spark\":[20,35,30,55,70,85,90]}");
        cJSON *r1 = hv2_handle_command("horizon.space", p1, NULL, 0);
        cJSON *r2 = hv2_handle_command("horizon.space", p2, NULL, 0);
        cJSON *g1 = hv2_handle_command("horizon.space.get", NULL, NULL, 0);
        char *txt = g1 ? cJSON_PrintUnformatted(g1) : NULL;
        printf("HV2 SLOT_TEST %s\n", txt ? txt : "NULL"); fflush(stdout);
        if (txt) free(txt);
        /* Clean up test slots 1 & 2 so user's slot 0 stays active & untouched */
        cJSON *c1 = cJSON_Parse("{\"slot\":\"1\"}");
        cJSON *c2 = cJSON_Parse("{\"slot\":\"2\"}");
        cJSON *rc1 = hv2_handle_command("horizon.space.clear", c1, NULL, 0);
        cJSON *rc2 = hv2_handle_command("horizon.space.clear", c2, NULL, 0);
        s_space.active_slot = 0;
        save_blob_nvs("hor_space", "store2", &s_space, sizeof(s_space));
        if (p1) cJSON_Delete(p1);
        if (p2) cJSON_Delete(p2);
        if (r1) cJSON_Delete(r1);
        if (r2) cJSON_Delete(r2);
        if (g1) cJSON_Delete(g1);
        if (c1) cJSON_Delete(c1);
        if (c2) cJSON_Delete(c2);
        if (rc1) cJSON_Delete(rc1);
        if (rc2) cJSON_Delete(rc2);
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
    if (!strcmp(line, "mkt.refresh")) {
        hv2_market_key(2);
        printf("HV2 MKT_REFRESH ARMED seq=%u\n", (unsigned)s_mkt_fetch_seq); fflush(stdout);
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
