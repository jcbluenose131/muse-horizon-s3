/*
 * voice_router.h — Voice-First Zero-Rework State Machine & Canvas-Yield Coordinator
 *
 * Guarantees that whenever a PDM voice capture or Muse voice upload begins
 * (via physical top-right hold OR custom wakeword trigger), the UI layer
 * immediately yields the 20.6-27.2 KiB visual buffer (~73 KiB free internal RAM)
 * so 0-PSRAM ESP32-S3 never OOMs during audio DMA + TLS/Noise upload.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    VR_IDLE = 0,
    VR_WAKE_ARMED,      /* listening with low-RAM ww_dtw (<6 KB) or PSRAM ExecuTorch */
    VR_RECORDING,       /* PDM mic active, canvas yielded (+25 KB DMA RAM) */
    VR_UPLOADING,       /* sending audio to Muse, canvas yielded */
    VR_REPLY_PAGING,    /* displaying paginated Traditional Chinese caption */
    VR_ENROLLING_WAKE,  /* recording 3 personal wakeword samples into NVS */
} vr_state_t;

typedef struct {
    vr_state_t state;
    int64_t state_since_ms;
    int enroll_step;     /* 0..2 when VR_ENROLLING_WAKE */
    bool wake_enabled;   /* user opt-in toggle */
    bool pdm_available;  /* true once CONFIG_MUSE_TDS3_PDM is compiled & mic verified */
} voice_router_t;

static inline void vr_init(voice_router_t *vr, bool pdm_available)
{
    if (!vr) return;
    *vr = (voice_router_t){ .state = VR_IDLE, .pdm_available = pdm_available };
}

static inline bool vr_needs_canvas_yield(const voice_router_t *vr)
{
    if (!vr) return false;
    return vr->state == VR_RECORDING || vr->state == VR_UPLOADING || vr->state == VR_ENROLLING_WAKE;
}

static inline bool vr_trigger_wake(voice_router_t *vr, int64_t now_ms)
{
    if (!vr || !vr->pdm_available) return false;
    if (vr->state != VR_IDLE && vr->state != VR_WAKE_ARMED) return false;
    vr->state = VR_RECORDING;
    vr->state_since_ms = now_ms;
    return true;
}

static inline void vr_set_state(voice_router_t *vr, vr_state_t st, int64_t now_ms)
{
    if (!vr) return;
    vr->state = st;
    vr->state_since_ms = now_ms;
}

#ifdef __cplusplus
}
#endif
