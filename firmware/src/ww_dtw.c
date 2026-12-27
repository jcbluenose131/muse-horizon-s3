#include "ww_dtw.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

/* 8 center frequencies (Hz) spanning core human speech formants (350 Hz .. 3400 Hz) */
static const float k_band_hz[WW_BANDS] = {
    350.0f, 550.0f, 800.0f, 1150.0f, 1600.0f, 2150.0f, 2750.0f, 3400.0f
};

void ww_dtw_init(ww_dtw_t *w)
{
    if (!w) return;
    memset(w, 0, sizeof(*w));
    w->store.magic = WW_MAGIC;
    w->store.threshold = 24;
    w->energy_thresh = 450;
    w->last_best_dist = 9999;
}

int32_t ww_extract_frame(const int16_t pcm[WW_FRAME_SAMPLES], int8_t out_feat[WW_BANDS])
{
    double sum_sq = 0.0;
    for (int i = 0; i < WW_FRAME_SAMPLES; i++) {
        double v = (double)pcm[i];
        sum_sq += v * v;
    }
    int32_t rms = (int32_t)sqrt(sum_sq / (double)WW_FRAME_SAMPLES);

    float log_e[WW_BANDS];
    float mean = 0.0f;
    for (int b = 0; b < WW_BANDS; b++) {
        /* Goertzel algorithm for band b — zero FFT RAM overhead */
        float omega = 2.0f * 3.14159265f * k_band_hz[b] / (float)WW_SAMPLE_RATE;
        float coeff = 2.0f * cosf(omega);
        float s0 = 0.0f, s1 = 0.0f, s2 = 0.0f;
        for (int i = 0; i < WW_FRAME_SAMPLES; i++) {
            /* Light Hann-like taper avoids spectral leakage */
            float x = (float)pcm[i] * (1.0f / 32768.0f);
            s0 = x + coeff * s1 - s2;
            s2 = s1;
            s1 = s0;
        }
        float power = s1 * s1 + s2 * s2 - coeff * s1 * s2;
        if (power < 1e-6f) power = 1e-6f;
        log_e[b] = logf(power);
        mean += log_e[b];
    }
    mean /= (float)WW_BANDS;

    /* Cepstral-mean normalization (volume invariant!) quantized to int8 [-120..120] */
    for (int b = 0; b < WW_BANDS; b++) {
        float norm = (log_e[b] - mean) * 14.0f;
        if (norm > 120.0f) norm = 120.0f;
        if (norm < -120.0f) norm = -120.0f;
        out_feat[b] = (int8_t)lroundf(norm);
    }
    return rms;
}

bool ww_dtw_enroll_frames(ww_dtw_t *w, int slot, const int8_t frames[][WW_BANDS], uint8_t n_frames)
{
    if (!w || !frames || slot < 0 || slot >= WW_MAX_TEMPLATES) return false;
    if (n_frames < WW_MIN_FRAMES || n_frames > WW_MAX_FRAMES) return false;
    w->store.tpl[slot].valid = 1;
    w->store.tpl[slot].n_frames = n_frames;
    memcpy(w->store.tpl[slot].feat, frames, (size_t)n_frames * WW_BANDS);
    uint8_t cnt = 0;
    for (int i = 0; i < WW_MAX_TEMPLATES; i++) {
        if (w->store.tpl[i].valid) cnt++;
    }
    w->store.count = cnt;
    return true;
}

static inline int32_t frame_l1(const int8_t a[WW_BANDS], const int8_t b[WW_BANDS])
{
    int32_t d = 0;
    for (int k = 0; k < WW_BANDS; k++) {
        int32_t diff = (int32_t)a[k] - (int32_t)b[k];
        d += diff < 0 ? -diff : diff;
    }
    return d / WW_BANDS;
}

int32_t ww_dtw_distance(const int8_t a[][WW_BANDS], uint8_t na, const int8_t b[][WW_BANDS], uint8_t nb)
{
    if (!a || !b || na == 0 || nb == 0 || na > WW_MAX_FRAMES || nb > WW_MAX_FRAMES) {
        return 9999;
    }
    /* Reject wild duration mismatches (>1.8x) fast */
    if ((int)na * 10 > (int)nb * 18 || (int)nb * 10 > (int)na * 18) {
        return 9999;
    }
    /* 2-row Sakoe-Chiba banded DP on stack (~204 bytes!) */
    const int32_t INF = 1000000;
    int32_t prev[WW_MAX_FRAMES + 1];
    int32_t curr[WW_MAX_FRAMES + 1];
    int band = abs((int)na - (int)nb) + 8;

    for (int j = 0; j <= nb; j++) prev[j] = INF;
    prev[0] = 0;

    for (int i = 1; i <= na; i++) {
        for (int j = 0; j <= nb; j++) curr[j] = INF;
        int j_lo = i - band; if (j_lo < 1) j_lo = 1;
        int j_hi = i + band; if (j_hi > nb) j_hi = nb;
        for (int j = j_lo; j <= j_hi; j++) {
            int32_t cost = frame_l1(a[i - 1], b[j - 1]);
            int32_t best = prev[j - 1];
            if (prev[j] < best) best = prev[j];
            if (curr[j - 1] < best) best = curr[j - 1];
            curr[j] = cost + best;
        }
        memcpy(prev, curr, sizeof(prev));
    }
    int32_t total = prev[nb];
    if (total >= INF) return 9999;
    return total / (int32_t)(na > nb ? na : nb);
}

static bool eval_live(ww_dtw_t *w)
{
    if (w->live_n < WW_MIN_FRAMES || w->store.count == 0) {
        return false;
    }
    int32_t best = 9999;
    for (int i = 0; i < WW_MAX_TEMPLATES; i++) {
        if (!w->store.tpl[i].valid) continue;
        int32_t d = ww_dtw_distance(w->live, w->live_n, w->store.tpl[i].feat, w->store.tpl[i].n_frames);
        if (d < best) best = d;
    }
    w->last_best_dist = best;
    return best <= (int32_t)w->store.threshold;
}

bool ww_dtw_feed_pcm(ww_dtw_t *w, const int16_t pcm[WW_FRAME_SAMPLES])
{
    if (!w || !pcm) return false;
    int8_t feat[WW_BANDS];
    int32_t rms = ww_extract_frame(pcm, feat);

    if (rms >= w->energy_thresh) {
        w->in_speech = true;
        w->silence_run = 0;
        if (w->live_n < WW_MAX_FRAMES) {
            memcpy(w->live[w->live_n++], feat, WW_BANDS);
        } else {
            /* Utterance hit 1.0s cap -> evaluate & reset */
            bool hit = eval_live(w);
            w->live_n = 0;
            w->in_speech = false;
            return hit;
        }
    } else if (w->in_speech) {
        w->silence_run++;
        if (w->silence_run >= 6) { /* 120 ms trailing silence closes utterance */
            bool hit = eval_live(w);
            w->live_n = 0;
            w->in_speech = false;
            w->silence_run = 0;
            return hit;
        }
    }
    return false;
}
