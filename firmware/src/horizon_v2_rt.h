#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <time.h>

#include "cJSON.h"
#include "tuantuan_player.h"
#include "canvas_rle.h"
#include "space_engine.h"
#include "voice_router.h"
#include "ww_dtw.h"
#include "bridge_allowlist.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Initialize TuanTuan flash pack (files partition), NVS Space/Bridge/WW stores. Safe to call once. */
void hv2_init_once(void);

/* True when TuanTuan TTAN pack is valid in flash. */
bool hv2_has_tuantuan(void);

/* Trigger a real-event TuanTuan animation state (safe from any task). */
void hv2_tt_event(tt_state_t st, int64_t duration_ms, tt_state_t fallback);

/* Check if voice router, bridge HTTP, or SDK cloud auth/wake currently needs visual buffers yielded (+23 KB DMA RAM). */
bool hv2_needs_ram_yield(void);
void hv2_net_busy_enter(void);
void hv2_net_busy_leave(void);
bool hv2_net_is_busy(void);

/* Home Link command dispatcher for horizon.canvas_rle / horizon.space / horizon.space.clear /
 * horizon.bridge.enroll / horizon.bridge.call. Returns cJSON* if handled, NULL if unknown. */
cJSON *hv2_handle_command(const char *command, const cJSON *params,
                          const char *request_id, uint64_t session_generation);

/* Physical enrollment / RLE interactive prompt overlay hook (called from muse_ui.c / muse_input.c). */
bool hv2_enroll_active(char *out_card, size_t cap);
unsigned hv2_enroll_keys(unsigned ev, bool allow);
void hv2_enroll_finish(void);

/* Check whether an active completed or incoming horizon.canvas_rle frame wants the I4 canvas. */
void hv2_bind_i4_strips(uint8_t *strips[CRLE_STRIP_COUNT]);
bool hv2_crle_wants_screen(void);
bool hv2_crle_wants_i4_bind(void);
int  hv2_take_jump_page(void); /* -1 none, else target v2_page (1=Chat, 2=Translate, 9=Space) */
bool hv2_crle_render_into(uint8_t *fb_buf, uint32_t out_pal[16]);
bool hv2_crle_handle_key(int cmd, int64_t ms); /* returns true if consumed */

/* Full-CJK + Vietnamese LVGL pages (v3.0 streamlined layout):
 *   Page 0: Unified Companion Home (TuanTuan + compact info + live chat marquee)
 *   Page 1: Bilingual Translate (20px large Vietnamese/Japanese/English target)
 *   Page 2: Live TradingView Financial Market (autonomous + Muse-customizable tickers)
 *   Page 3: Muse Space (3 independent NVS slots: kpi/bars/spark/list)
 *   Page 10: Smart Home Bridge (dynamically hidden from cycle when 0 devices enrolled)
 */
void hv2_lv_page_hide(void);
bool hv2_lv_chat_tick(int64_t ms, bool force);
bool hv2_chat_key(int cmd);
bool hv2_lv_translate_tick(int64_t ms, bool force);
bool hv2_translate_key(int cmd);
bool hv2_lv_market_tick(int64_t ms, time_t utc, bool force);
bool hv2_market_key(int cmd);
bool hv2_market_wants_fetch(int64_t ms);
void hv2_market_mark_dispatched(void);
void hv2_market_fetch_sync(void);
bool hv2_lv_space_tick(int64_t ms, time_t utc, bool force);
bool hv2_space_key(int cmd);
bool hv2_space_has_multi_slots(void);
bool hv2_space_step_bottom(int dir); /* +1 single-click next, -1 double-click prev */
bool hv2_space_handle_bottom_short(void);
bool hv2_lv_bridge_tick(int64_t ms, bool force);
bool hv2_bridge_key(int cmd);
int  hv2_bridge_count(void);

/* TuanTuan 256-color default home screen (Page 0): manages its own 20.6 KiB I8 canvas + LVGL labels.
 * Must NEVER coexist with live_panel (I4 canvas). Call hv2_tt_home_hide() before allocating I4! */
bool hv2_tt_home_tick(int64_t ms, time_t utc, int place, int temp_c, int humid, bool wx_fresh,
                      const char *city_name, bool focus_running, int64_t focus_left_ms, bool flag_due);
void hv2_tt_home_hide(void);

/* Serial debug commands (>tt.state=N, >rle.clear, >space.demo, >ww.status, >bridge.list). */
bool hv2_console_cmd(const char *line);

/* Notify HV2 that a card/focus/weather event occurred to drive real TuanTuan animations. */
void hv2_notify_muse_card(void);
void hv2_notify_muse_done(void);

#ifdef __cplusplus
}
#endif
