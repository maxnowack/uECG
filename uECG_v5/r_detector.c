// r_detector.c — invariant-compatible drop-in implementation
// Keeps the exact timing/age semantics your pipeline expects while tightening
// a few edges. Works on NRF52 @ 976 Hz with bounded O(1) per-sample work.

#include "r_detector.h"
#include "ecg_processor.h"
#include "leds.h"
#include "time_base.h"
#include "mcp3911.h"
#include <stddef.h>

// ----------------------------------------------------------------------------
// Config
// ----------------------------------------------------------------------------
#ifndef ECG_FS_HZ
#define ECG_FS_HZ 976
#endif

// Confirmation delay ~30 ms after the instantaneous detection edge
#ifndef CONFIRM_DELAY_SAMP
#define CONFIRM_DELAY_SAMP 30  // samples (≈ 30.7 ms @ 976 Hz)
#endif

// Artifact gate (touch, electrode movement, ADC clipping).
// A slope lobe this many times larger than the typical R lobe is treated as an artifact.
#ifndef ARTIFACT_RATIO
#define ARTIFACT_RATIO 5.0f
#endif
// Detection stays blocked this long after the last artifact sample.
#ifndef ARTIFACT_HOLD_MS
#define ARTIFACT_HOLD_MS 300
#endif
// Gate active for longer than this without clipping: relearn the beat size.
#ifndef ARTIFACT_RELEARN_MS
#define ARTIFACT_RELEARN_MS 3000
#endif
// Raw samples beyond this level mean the ADC clips.
#ifndef ARTIFACT_SAT_LEVEL
#define ARTIFACT_SAT_LEVEL (0.95f * (float)MCP_ECG_FULL_SCALE)
#endif

// Human vs. Lemur tuning (kept for drop-in parity)
static const uint8_t use_lemur_variant = 0;

// ----------------------------------------------------------------------------
// Globals
// ----------------------------------------------------------------------------
sRdetector r_detector;

// ----------------------------------------------------------------------------
// Helpers
// ----------------------------------------------------------------------------
static inline int MS_TO_SAMPLES(int ms) {
    // Rounded conversion
    return (int)((((int64_t)ms) * ECG_FS_HZ + 500) / 1000);
}

static float r_fit_coeff(void)
{
    // Phase-dependent threshold shaping (unchanged from your implementation)
    uint32_t ms = millis();
    int dt = (int)(ms - r_detector.cur_peak_time);
    int prev_rr = (int)(r_detector.cur_peak_time - r_detector.prev_peak_time);
    float fit_c = (float)dt / (float)(prev_rr + 1.0f); // avoid div0
    float dd = fit_c - 1.0f;
    dd *= dd * 10.0f;
    dd = 0.6f + dd; // 0.6 at expected RR, up to ~1.0 outside 0.8..1.2
    if (dd > 1.3f) dd = 1.3f;
    if (use_lemur_variant && dd > 1.0f) dd = 1.0f;
    return dd;
}

// ----------------------------------------------------------------------------
// API
// ----------------------------------------------------------------------------
void r_detector_init(void)
{
    // Zero the public struct deterministically
    for (size_t i = 0; i < sizeof(r_detector); ++i) ((volatile char*)&r_detector)[i] = 0;

    // Decimation defaults (BLE downsample)
    r_detector.dec_l = 8;  // keep your original default
    r_detector.dec_p = 0;
    r_detector.v_dec_avg = 0.0f;
    r_detector.v_dec = 0.0f;

    // Explicitly clear ms timestamps
    r_detector.prev_peak_time = 0;
    r_detector.cur_peak_time  = 0;
}

void r_detector_step(float vraw)
{
    // ---------------------------------------------------------------------------------
    // 1) High-pass via slow single-pole LP then subtract (same behaviour as original)
    // ---------------------------------------------------------------------------------
    static float lp_filtered_v = 0.0f;
    if (use_lemur_variant) {
        lp_filtered_v = lp_filtered_v * 0.98f + 0.02f * vraw;
    } else {
        lp_filtered_v = lp_filtered_v * 0.99f + 0.01f * vraw;
    }
    float v = vraw - lp_filtered_v;

    // ---------------------------------------------------------------------------------
    // 2) Short/long EMAs and slope proxy dv = avg_s - avg_l
    // ---------------------------------------------------------------------------------
    if (use_lemur_variant) {
        r_detector.avg_s = r_detector.avg_s * 0.7f + 0.3f * v;
        r_detector.avg_l = r_detector.avg_l * 0.85f + 0.15f * v;
    } else {
        r_detector.avg_s = r_detector.avg_s * 0.8f + 0.2f * v;
        r_detector.avg_l = r_detector.avg_l * 0.9f + 0.1f * v;
    }
    float dv = r_detector.avg_s - r_detector.avg_l;

    // Fast, one-sided EMAs of |dv| in each polarity
    if (use_lemur_variant) {
        r_detector.avg_dv_p *= 0.8f; r_detector.avg_dv_n *= 0.8f;
        if (dv > 0) r_detector.avg_dv_p += 0.2f * dv; else r_detector.avg_dv_n -= 0.2f * dv;
    } else {
        r_detector.avg_dv_p *= 0.9f; r_detector.avg_dv_n *= 0.9f;
        if (dv > 0) r_detector.avg_dv_p += 0.1f * dv; else r_detector.avg_dv_n -= 0.1f * dv;
    }

    // ---------------------------------------------------------------------------------
    // 3) Peak trackers: leak down slowly so next real peak exceeds the decayed peak
    // ---------------------------------------------------------------------------------
    if (use_lemur_variant) {
        r_detector.dv_p_peak *= 0.997f; r_detector.dv_n_peak *= 0.997f;
    } else {
        r_detector.dv_p_peak *= 0.9992f; r_detector.dv_n_peak *= 0.9992f;
    }

    // Default: assume no R this sample (edge-like flag)
    r_detector.R_detected = 0;

    // ---------------------------------------------------------------------------------
    // 4) Polarity-agnostic pairing: detect a strong lobe, then check the opposite
    //    lobe arrived within a tight window and with comparable magnitude.
    //    NOTE: *_time fields are **ages** in samples; reset to 0 at event, ++ each step.
    // ---------------------------------------------------------------------------------
    uint32_t ms = millis();
    float fit_coeff = r_fit_coeff();
    static uint32_t last_p_triggered = 0;
    static uint32_t last_n_triggered = 0;

    float fit_coeff_p = fit_coeff;
    float fit_coeff_n = fit_coeff;

    // Short guard to avoid re-triggering same lobe immediately
    if (ms - last_p_triggered < (uint32_t)(100 - 70 * use_lemur_variant)) fit_coeff_p = 1.01f;
    if (ms - last_n_triggered < (uint32_t)(100 - 70 * use_lemur_variant)) fit_coeff_n = 1.01f;

    int max_peak_width = use_lemur_variant ? 20 : 40; // samples

    // --- Artifact gate ---
    // Without it, a touch artifact (a) pairs its own lobes into false R peaks and (b) raises
    // dv_*_peak so far that real beats stay below threshold for seconds while it decays.
    static float r_amp = 0.0f;           // typical R lobe size, learned from confirmed beats
    static uint32_t artifact_until = 0;  // ms
    static uint8_t in_artifact = 0;
    static uint8_t rr_invalid = 1;       // next RR spans a gap or artifact: don't report it
    static uint32_t artifact_start = 0;  // ms
    {
        float lobe = r_detector.avg_dv_p > r_detector.avg_dv_n ? r_detector.avg_dv_p : r_detector.avg_dv_n;
        int clipped = vraw > ARTIFACT_SAT_LEVEL || vraw < -ARTIFACT_SAT_LEVEL;
        if (in_artifact && !clipped && (int32_t)(ms - artifact_start) > ARTIFACT_RELEARN_MS) {
            // "artifact" that never ends: the signal itself got larger (e.g. electrodes settled),
            // so forget the learned beat size and let the gate relearn it
            r_amp = 0.0f;
        }
        if (clipped || (r_amp > 0.0f && lobe > ARTIFACT_RATIO * r_amp)) {
            if (!in_artifact) artifact_start = ms;
            artifact_until = ms + ARTIFACT_HOLD_MS;
            in_artifact = 1;
            rr_invalid = 1;
            r_detector.R_time = CONFIRM_DELAY_SAMP + 1; // drop a pending, unconfirmed detection
        } else if (in_artifact && (int32_t)(ms - artifact_until) >= 0) {
            // artifact over: restart the peak trackers near the learned beat size instead of
            // waiting for the artifact-sized peaks to leak down
            in_artifact = 0;
            if (r_amp > 0.0f) {
                r_detector.dv_p_peak = 0.6f * r_amp;
                r_detector.dv_n_peak = 0.6f * r_amp;
            }
        }
    }

    // --- Positive lobe update ---
    if (!in_artifact && r_detector.avg_dv_p > r_detector.dv_p_peak * fit_coeff_p) {
        last_p_triggered = ms;
        r_detector.dv_p_peak_time = 0;          // age reset (samples)
        r_detector.dv_p_peak = r_detector.avg_dv_p;
        r_detector.p_peak_v   = r_detector.avg_dv_p;
        r_detector.p_peak_vraw = vraw;

        // Pair with recent negative lobe
        if (r_detector.dv_n_peak_time < max_peak_width &&
            r_detector.p_peak_v >  r_detector.n_peak_v / 3.0f &&
            r_detector.p_peak_v <  3.0f * r_detector.n_peak_v) {
            r_detector.R_detected = 1;
            r_detector.R_time = 0; // age reset for confirmation gate
        }
    }

    // --- Negative lobe update ---
    if (!in_artifact && r_detector.avg_dv_n > r_detector.dv_n_peak * fit_coeff_n) {
        last_n_triggered = ms;
        r_detector.dv_n_peak_time = 0;          // age reset (samples)
        r_detector.dv_n_peak = r_detector.avg_dv_n;
        r_detector.n_peak_v   = r_detector.avg_dv_n;
        r_detector.n_peak_vraw = vraw;

        // Pair with recent positive lobe (symmetry fix)
        if (r_detector.dv_p_peak_time < max_peak_width &&
            r_detector.p_peak_v >  r_detector.n_peak_v / 3.0f &&
            r_detector.p_peak_v <  3.0f * r_detector.n_peak_v) {
            r_detector.R_detected = 1;
            r_detector.R_time = 0; // age reset for confirmation gate
        }
    }

    // ---------------------------------------------------------------------------------
    // 5) ~30 ms post-detect confirmation -> RR, LED, dedupe by ms
    // ---------------------------------------------------------------------------------
    if (r_detector.R_time == CONFIRM_DELAY_SAMP && !in_artifact) {
        int time_threshold_ms = use_lemur_variant ? 60 : 150;
        if ((int)(ms - r_detector.cur_peak_time) > time_threshold_ms) {
            r_detector.prev_peak_time = r_detector.cur_peak_time;
            // Stamp the beat where the larger of the two paired slope lobes peaked. R_time
            // restarts on every pairing, so stamping CONFIRM_DELAY_SAMP before confirmation
            // put the beat on whichever lobe paired last: about 32 samples late, beat by
            // beat, whenever the upstroke after a deep S also paired (workspace
            // plans/SERVER_ANALYSIS.md, 2026-12-16). The larger lobe is the main QRS slope
            // in nearly every beat; R or S amplitude would flip between beats.
            int lobe_age = r_detector.n_peak_v >= r_detector.p_peak_v ? r_detector.dv_n_peak_time : r_detector.dv_p_peak_time;
            r_detector.cur_peak_time  = ms - (uint32_t)(lobe_age * 1000 / 976);
            push_beat(lobe_age);
            uint32_t RR = r_detector.cur_peak_time - r_detector.prev_peak_time;
            if (RR < 2000U && !rr_invalid) {
                push_RR(RR);
            }
            rr_invalid = 0;
            // learn the typical lobe size from plausible beats (first beat seeds it)
            float beat_lobe = 0.5f * (r_detector.p_peak_v + r_detector.n_peak_v);
            if (r_amp <= 0.0f) r_amp = beat_lobe;
            else if (RR > 250U && RR < 2000U) r_amp = 0.9f * r_amp + 0.1f * beat_lobe;
            if (ecg_params.led_enabled) {
                leds_pulse_default(32);
            }
        }
    }

    // ---------------------------------------------------------------------------------
    // 6) Age counters (samples)
    // ---------------------------------------------------------------------------------
    r_detector.dv_n_peak_time++;
    r_detector.dv_p_peak_time++;
    r_detector.R_time++;

    // ---------------------------------------------------------------------------------
    // 7) BLE-friendly decimation with peak injection within the window
    // ---------------------------------------------------------------------------------
    r_detector.dec_p++;
    r_detector.v_dec_avg += vraw;
    if (r_detector.dec_p >= r_detector.dec_l) {
        r_detector.dec_p = 0;
        r_detector.v_dec = r_detector.v_dec_avg / (float)r_detector.dec_l; // default average
        r_detector.v_dec_avg = 0.0f;
        // If a peak fell within this decimation window, publish the raw peak value
        if (r_detector.dv_n_peak_time <= r_detector.dec_l) {
            r_detector.v_dec = r_detector.n_peak_vraw;
        }
        if (r_detector.dv_p_peak_time <= r_detector.dec_l) {
            r_detector.v_dec = r_detector.p_peak_vraw;
        }
    }
}
