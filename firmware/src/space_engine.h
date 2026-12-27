/*
 * horizon.space — Native Declarative Micro-Space Engine (Zero-PSRAM ESP32-S3)
 *
 * ~2.2 KiB static memory, 3 NVS-persisted Space slots, 4 layouts (KPI, Sparkline,
 * Progress Bars, Interactive Checklist), TuanTuan mood coupling, staleness warning,
 * Privacy Cover mode, and dual orange button interactive action callbacks to Muse.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <time.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SPACE_MAX_SLOTS   3
#define SPACE_MAX_ITEMS   4
#define SPACE_MAX_SPARK   16

typedef enum {
    SPACE_MODE_KPI   = 0, /* 3 big-number KPI cards + delta color */
    SPACE_MODE_SPARK = 1, /* 1 headline KPI + 16-point sparkline */
    SPACE_MODE_BARS  = 2, /* up to 3 labeled progress bars (0..100%) */
    SPACE_MODE_LIST  = 3, /* up to 4 scrollable/checkable rows + TuanTuan mood */
} space_mode_t;

typedef enum {
    SPACE_COL_WHITE = 0,
    SPACE_COL_MINT  = 1, /* positive / ok */
    SPACE_COL_GOLD  = 2, /* warn / neutral */
    SPACE_COL_RED   = 3, /* alert / negative */
} space_color_t;

typedef struct {
    char id[17];      /* FW-04: optional stable item id for checkmark preservation */
    char label[64];   /* FW-06: full-width UTF-8 label (up to 21 CJK / 63 Latin chars) */
    char value[28];
    char delta[16];
    uint8_t color;    /* space_color_t */
    uint8_t pct;      /* 0..100 for SPACE_MODE_BARS */
    uint8_t checked;  /* 0 or 1 for SPACE_MODE_LIST */
} space_item_t;

typedef struct {
    uint8_t active;
    uint8_t mode;          /* space_mode_t */
    uint8_t mood;          /* 0..4 -> tt_state_t */
    uint8_t item_count;    /* 0..SPACE_MAX_ITEMS */
    uint8_t spark_count;   /* 0..SPACE_MAX_SPARK */
    uint8_t cursor;        /* active row index for LIST (persisted across page visits, FW-02) */
    char id[25];
    char title[56];        /* FW-06: up to 18 CJK chars */
    char source[25];       /* e.g. "TradingView", "Muse" */
    char top_act[25];
    char bot_act[25];
    uint32_t updated_utc;  /* epoch seconds when pushed */
    uint32_t stale_after_s;/* >0 marks data stale after N seconds */
    space_item_t items[SPACE_MAX_ITEMS];
    uint8_t spark[SPACE_MAX_SPARK]; /* 0..100 normalized points */
} space_slot_t;

typedef struct {
    uint32_t magic;        /* 0x53504332 "SPC2" */
    uint8_t active_slot;   /* 0..2 */
    uint8_t privacy_cover; /* 1 = hide Space details in public */
    uint16_t reserved;
    space_slot_t slots[SPACE_MAX_SLOTS];
} space_store_t;

#define SPACE_STORE_MAGIC_V1 0x53504331u
#define SPACE_STORE_MAGIC    0x53504332u

void space_store_init(space_store_t *st);
bool space_store_validate(const space_store_t *st);

/* Upsert a Space into slot (0..2). Preserves local LIST checkmarks by item.id (fallback label) & cursor. */
bool space_upsert(space_store_t *st, int slot_idx, const space_slot_t *incoming);
bool space_upsert_ex(space_store_t *st, int slot_idx, const space_slot_t *incoming, bool force_reset);
bool space_clear_slot(space_store_t *st, int slot_idx);

/* Cycle active slot to next active one (returns true if changed). */
bool space_next_slot(space_store_t *st);

/* Step cursor in active LIST slot (dir=+1 next, dir=-1 prev). Keeps cursor persisted on exit (FW-02).
 * Returns true if moved within list, false if at boundary so caller navigates next/prev page. */
bool space_list_step(space_store_t *st, int dir);
bool space_list_next_or_exit(space_store_t *st);

/* Handle orange button on active Space:
 * key_id: 1=top short, 2=top long, 3=bottom short.
 * Returns true if an interactive action should be reported back to Muse,
 * populating out_action and out_item_idx. */
bool space_handle_button(space_store_t *st, int key_id, char *out_action, size_t act_cap, int *out_item_idx);

/* Returns true if slot has updated_utc + stale_after_s < now_utc. */
bool space_is_stale(const space_slot_t *slot, uint32_t now_utc);

#ifdef __cplusplus
}
#endif
