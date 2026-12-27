#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "voice_router.h"
#include "ww_dtw.c"

static void synth_word(int16_t *pcm_frames, int n_frames, float f1, float f2, float amp, unsigned seed)
{
    unsigned st = seed;
    for (int f = 0; f < n_frames; f++) {
        float freq = (f < n_frames / 2) ? f1 : f2;
        for (int i = 0; i < WW_FRAME_SAMPLES; i++) {
            int t = f * WW_FRAME_SAMPLES + i;
            st = st * 1103515245u + 12345u;
            float noise = ((float)((st >> 16) & 0x7FFF) / 32768.0f - 0.5f) * 350.0f;
            float s = sinf(2.0f * 3.14159265f * freq * (float)t / (float)WW_SAMPLE_RATE) * amp + noise;
            if (s > 32000.0f) s = 32000.0f;
            if (s < -32000.0f) s = -32000.0f;
            pcm_frames[t] = (int16_t)s;
        }
    }
}

int main(void)
{
    /* 1. Hard RAM budget assertion: ww_dtw_t MUST stay well below 6 KB! */
    assert(sizeof(ww_dtw_t) < 6144);
    printf("INFO sizeof(ww_dtw_t) = %zu bytes (budget < 6144 B)\n", sizeof(ww_dtw_t));

    /* 2. Voice-router canvas-yield state transitions */
    voice_router_t vr;
    vr_init(&vr, true);
    assert(!vr_needs_canvas_yield(&vr));
    assert(vr_trigger_wake(&vr, 1000));
    assert(vr.state == VR_RECORDING && vr_needs_canvas_yield(&vr));
    vr_set_state(&vr, VR_UPLOADING, 2000);
    assert(vr_needs_canvas_yield(&vr));
    vr_set_state(&vr, VR_REPLY_PAGING, 3000);
    assert(!vr_needs_canvas_yield(&vr));

    /* 3. Enroll personal wakeword ("吞吞" synthetic formant 550Hz -> 2150Hz) */
    ww_dtw_t ww;
    ww_dtw_init(&ww);
    int16_t wake_pcm[24 * WW_FRAME_SAMPLES];
    int8_t tpl_feat[24][WW_BANDS];
    synth_word(wake_pcm, 24, 550.0f, 2150.0f, 9000.0f, 1);
    for (int f = 0; f < 24; f++) {
        ww_extract_frame(&wake_pcm[f * WW_FRAME_SAMPLES], tpl_feat[f]);
    }
    assert(ww_dtw_enroll_frames(&ww, 0, tpl_feat, 24));
    assert(ww.store.count == 1);

    /* 4. Feed matching personal wakeword at DIFFERENT speed (20 frames) & volume (5500 amp) -> MUST trigger! */
    int16_t test_match[20 * WW_FRAME_SAMPLES];
    int16_t silence[WW_FRAME_SAMPLES] = {0};
    synth_word(test_match, 20, 550.0f, 2150.0f, 5500.0f, 7);
    bool triggered = false;
    for (int f = 0; f < 20; f++) {
        if (ww_dtw_feed_pcm(&ww, &test_match[f * WW_FRAME_SAMPLES])) triggered = true;
    }
    for (int s = 0; s < 8; s++) {
        if (ww_dtw_feed_pcm(&ww, silence)) triggered = true;
    }
    assert(triggered == true);
    int32_t match_dist = ww.last_best_dist;

    /* 5. Feed completely different phrase (e.g. wife's "Hey Muse" 1150Hz -> 3400Hz) -> MUST NOT trigger! */
    int16_t test_other[22 * WW_FRAME_SAMPLES];
    synth_word(test_other, 22, 1150.0f, 3400.0f, 8000.0f, 99);
    bool false_trig = false;
    for (int f = 0; f < 22; f++) {
        if (ww_dtw_feed_pcm(&ww, &test_other[f * WW_FRAME_SAMPLES])) false_trig = true;
    }
    for (int s = 0; s < 8; s++) {
        if (ww_dtw_feed_pcm(&ww, silence)) false_trig = true;
    }
    assert(false_trig == false);
    printf("PASS ww_dtw: match_dist=%d <= %u, other_dist=%d > %u (0 false wake, RAM=%zu B)\n",
           match_dist, ww.store.threshold, ww.last_best_dist, ww.store.threshold, sizeof(ww_dtw_t));
    return 0;
}
