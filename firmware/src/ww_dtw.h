/*
 * ww_dtw.h — Ultra-Lightweight Personal Self-Recorded Wake-Word Engine (<6 KB RAM, 0 B PSRAM)
 *
 * Uses 8-band Goertzel log-spectral features (20 ms frames @ 16 kHz) + Sakoe-Chiba
 * banded Dynamic Time Warping (DTW) against 3 user-recorded templates stored in NVS.
 * Designed so the user's personal wake word (e.g. "吞吞") never collides with a
 * spouse's ESP32-P4 flagship listening for "Hey Muse".
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define WW_SAMPLE_RATE    16000
#define WW_FRAME_SAMPLES  320    /* 20 ms @ 16 kHz */
#define WW_BANDS          8      /* 8 log-spaced speech bands: 300..3600 Hz */
#define WW_MAX_FRAMES     50     /* 1.0 s max wakeword duration */
#define WW_MIN_FRAMES     12     /* 240 ms min wakeword duration */
#define WW_MAX_TEMPLATES  3      /* 3 personal recordings in NVS */
#define WW_MAGIC          0x57574431u /* "WWD1" */

typedef struct {
    uint8_t valid;
    uint8_t n_frames; /* WW_MIN_FRAMES .. WW_MAX_FRAMES */
    int8_t feat[WW_MAX_FRAMES][WW_BANDS]; /* mean-normalized log band energies */
} ww_template_t; /* ~402 bytes */

typedef struct {
    uint32_t magic;
    uint8_t count;
    uint8_t threshold; /* max average L1 band distance per frame to accept (default 26) */
    uint16_t reserved;
    ww_template_t tpl[WW_MAX_TEMPLATES];
} ww_store_t; /* ~1,216 bytes (fits easily in NVS) */

typedef struct {
    ww_store_t store;
    /* Live utterance capture ring */
    int8_t live[WW_MAX_FRAMES][WW_BANDS];
    uint8_t live_n;
    bool in_speech;
    uint8_t silence_run;
    int32_t energy_thresh;
    int32_t last_best_dist;
} ww_dtw_t; /* Total RAM < 2.2 KiB (far below 6 KiB budget!) */

void ww_dtw_init(ww_dtw_t *w);

/* Extract 8-band normalized log-energy feature vector from one 20 ms (320-sample) PCM frame.
 * Returns frame RMS energy. */
int32_t ww_extract_frame(const int16_t pcm[WW_FRAME_SAMPLES], int8_t out_feat[WW_BANDS]);

/* Enroll a complete utterance (array of feature frames) into template slot (0..2). */
bool ww_dtw_enroll_frames(ww_dtw_t *w, int slot, const int8_t frames[][WW_BANDS], uint8_t n_frames);

/* Compute Sakoe-Chiba banded DTW average per-frame distance between two feature sequences. */
int32_t ww_dtw_distance(const int8_t a[][WW_BANDS], uint8_t na, const int8_t b[][WW_BANDS], uint8_t nb);

/* Feed one 20 ms PCM frame during live listening. Returns true ONLY when personal wakeword matches. */
bool ww_dtw_feed_pcm(ww_dtw_t *w, const int16_t pcm[WW_FRAME_SAMPLES]);

#ifdef __cplusplus
}
#endif
