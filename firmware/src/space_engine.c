#include "space_engine.h"
#include <string.h>

void space_store_init(space_store_t *st)
{
    if (!st) return;
    memset(st, 0, sizeof(*st));
    st->magic = SPACE_STORE_MAGIC;
}

bool space_store_validate(const space_store_t *st)
{
    if (!st || st->magic != SPACE_STORE_MAGIC) return false;
    if (st->active_slot >= SPACE_MAX_SLOTS) return false;
    for (int i = 0; i < SPACE_MAX_SLOTS; i++) {
        const space_slot_t *s = &st->slots[i];
        if (!s->active) continue;
        if (s->mode > SPACE_MODE_LIST || s->mood > 4) return false;
        if (s->item_count > SPACE_MAX_ITEMS || s->spark_count > SPACE_MAX_SPARK) return false;
        if (s->cursor >= SPACE_MAX_ITEMS) return false;
    }
    return true;
}

bool space_upsert_ex(space_store_t *st, int slot_idx, const space_slot_t *incoming, bool force_reset)
{
    if (!st || !incoming || slot_idx < 0 || slot_idx >= SPACE_MAX_SLOTS) return false;
    if (incoming->mode > SPACE_MODE_LIST || incoming->mood > 4) return false;
    if (incoming->item_count > SPACE_MAX_ITEMS || incoming->spark_count > SPACE_MAX_SPARK) return false;
    if (!incoming->title[0]) return false;

    const space_slot_t *prev = &st->slots[slot_idx];
    space_slot_t copy = *incoming;
    copy.active = 1;
    if (copy.cursor >= SPACE_MAX_ITEMS) copy.cursor = 0;

    /* Preserve user's locally toggled checkmarks (match stable id first, fallback label) & cursor */
    bool same_list = (!force_reset && prev->active && prev->mode == SPACE_MODE_LIST &&
                      copy.mode == SPACE_MODE_LIST &&
                      ((prev->id[0] && copy.id[0] && strcmp(prev->id, copy.id) == 0) ||
                       strcmp(prev->title, copy.title) == 0));
    if (same_list) {
        if (copy.item_count > 0) {
            copy.cursor = prev->cursor < copy.item_count ? prev->cursor : (uint8_t)(copy.item_count - 1);
        }
        for (int i = 0; i < copy.item_count; i++) {
            bool matched = false;
            if (copy.items[i].id[0]) {
                for (int j = 0; j < prev->item_count; j++) {
                    if (prev->items[j].id[0] && strcmp(copy.items[i].id, prev->items[j].id) == 0) {
                        copy.items[i].checked = prev->items[j].checked;
                        matched = true;
                        break;
                    }
                }
            }
            if (!matched && copy.items[i].label[0]) {
                for (int j = 0; j < prev->item_count; j++) {
                    if (prev->items[j].label[0] && strcmp(copy.items[i].label, prev->items[j].label) == 0) {
                        copy.items[i].checked = prev->items[j].checked;
                        break;
                    }
                }
            }
        }
    }

    for (int i = 0; i < copy.item_count; i++) {
        if (copy.items[i].pct > 100) copy.items[i].pct = 100;
        if (copy.items[i].color > SPACE_COL_RED) copy.items[i].color = SPACE_COL_WHITE;
    }
    for (int i = 0; i < copy.spark_count; i++) {
        if (copy.spark[i] > 100) copy.spark[i] = 100;
    }
    st->slots[slot_idx] = copy;
    st->active_slot = (uint8_t)slot_idx;
    return true;
}

bool space_upsert(space_store_t *st, int slot_idx, const space_slot_t *incoming)
{
    return space_upsert_ex(st, slot_idx, incoming, false);
}

bool space_list_step(space_store_t *st, int dir)
{
    if (!st || st->privacy_cover) return false;
    space_slot_t *s = &st->slots[st->active_slot];
    if (!s->active || s->mode != SPACE_MODE_LIST || s->item_count <= 1) return false;
    if (dir > 0) {
        if (s->cursor + 1u < s->item_count) {
            s->cursor++;
            return true; /* moved down */
        }
        return false; /* at last item: keep cursor (FW-02), let caller advance page */
    }
    if (dir < 0) {
        if (s->cursor > 0) {
            s->cursor--;
            return true; /* moved up */
        }
        return false; /* at first item: let caller go to prev page */
    }
    return false;
}

bool space_list_next_or_exit(space_store_t *st)
{
    return space_list_step(st, +1);
}

bool space_clear_slot(space_store_t *st, int slot_idx)
{
    if (!st || slot_idx < 0 || slot_idx >= SPACE_MAX_SLOTS) return false;
    memset(&st->slots[slot_idx], 0, sizeof(space_slot_t));
    return true;
}

bool space_next_slot(space_store_t *st)
{
    if (!st) return false;
    for (int step = 1; step <= SPACE_MAX_SLOTS; step++) {
        int idx = (st->active_slot + step) % SPACE_MAX_SLOTS;
        if (st->slots[idx].active) {
            bool chg = (idx != st->active_slot);
            st->active_slot = (uint8_t)idx;
            return chg;
        }
    }
    return false;
}

bool space_handle_button(space_store_t *st, int key_id, char *out_action, size_t act_cap, int *out_item_idx)
{
    if (!st || !out_action || act_cap == 0 || !out_item_idx) return false;
    out_action[0] = 0;
    *out_item_idx = -1;
    if (st->privacy_cover) {
        /* Top long press toggles privacy cover off; other keys ignored while covered */
        if (key_id == 2) st->privacy_cover = 0;
        return false;
    }
    space_slot_t *s = &st->slots[st->active_slot];
    if (!s->active) return false;

    if (key_id == 2) {
        /* Top long press: toggle privacy cover in public */
        st->privacy_cover = 1;
        return false;
    }
    if (s->mode == SPACE_MODE_LIST && s->item_count > 0) {
        if (key_id == 1) {
            /* Top short press: toggle check on cursor item and report to Muse */
            s->items[s->cursor].checked ^= 1u;
            *out_item_idx = (int)s->cursor;
            const char *act = s->top_act[0] ? s->top_act : "toggle_item";
            strncpy(out_action, act, act_cap - 1);
            out_action[act_cap - 1] = 0;
            return true;
        }
        if (key_id == 3) {
            /* Bottom short press: advance cursor in list */
            s->cursor = (uint8_t)((s->cursor + 1u) % s->item_count);
            return false;
        }
    } else {
        if (key_id == 1 && s->top_act[0]) {
            strncpy(out_action, s->top_act, act_cap - 1);
            out_action[act_cap - 1] = 0;
            return true;
        }
        if (key_id == 3 && s->bot_act[0]) {
            strncpy(out_action, s->bot_act, act_cap - 1);
            out_action[act_cap - 1] = 0;
            return true;
        }
    }
    return false;
}

bool space_is_stale(const space_slot_t *slot, uint32_t now_utc)
{
    if (!slot || !slot->active || slot->updated_utc == 0 || slot->stale_after_s == 0) {
        return false;
    }
    if (now_utc < 1700000000u) return false;
    return now_utc > slot->updated_utc + slot->stale_after_s;
}
