/*
 * BioEdge-Kit v1.0 — Single-Header Zero-Heap C99 Reference Kernel
 * Target: FPU-free RISC-V32IMC (ESP32-C3 @ 160 MHz) & ARM Cortex-M4/M33 MCUs
 * License: MIT (Double-Blind Review Copy)
 *
 * Implements the four-layer BioEdge-Fall on-device sensing primitives:
 *   1. Tier-1 Energy Gate: max_t SMV(t) >= 1.50 g over 5 s (125 samples @ 25 Hz)
 *   2. Gravity-Vector Decoupling (Eq. 1-2):
 *        g_hat(t) = (1 - alpha) * g_hat(t-1) + alpha * a(t), alpha = 1 - exp(-2*pi*fc/fs)
 *        a_vert(t) = d(t)^T u_g(t), a_horiz(t) = ||d(t) - a_vert(t)*u_g(t)||_2
 *        J(t) = fs * ||a(t) - a(t-1)||_2, J(0) = 0
 *      Strictly invariant under static rigid-body SO(3) mounting rotations.
 *   3. W8A32 Weight-Quantized Scalar Kernel Primitives (INT8 weights + int32 MAC):
 *      - Matches the 25Hz_3Axis_INT8 topology (3-stage DSConv: k=7,5,5; c=24,32,32;
 *        22-dim bio branch -> 24-dim; fused head; 4,092 B INT8 weights + 964 B bias/norm
 *        = 4.94 KB Flash constants; 0 B dynamic heap allocation).
 *   4. Tier-3 OR-Gated Immobility & 64 Hz BVP Safety-Net Recheck (Eq. 3).
 */

#ifndef BIOEDGE_W8A32_H
#define BIOEDGE_W8A32_H

#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Canonical 25 Hz triaxial window & architecture constants */
#define BIOEDGE_FS_HZ            25.0f
#define BIOEDGE_WIN_SAMPLES      125     /* 5.0 s @ 25 Hz */
#define BIOEDGE_FC_HZ            0.50f
#define BIOEDGE_EPS              1e-6f
#define BIOEDGE_GATE_SMV_G       1.50f
#define BIOEDGE_IMMOB_VAR_G2     0.08f
#define BIOEDGE_BVP_SQI_MIN      0.055f
#define BIOEDGE_BVP_DHR_BPM      12.0f
#define BIOEDGE_BVP_HR_LO        48.0f
#define BIOEDGE_BVP_HR_HI        135.0f

/* Verified Flash constant footprint for 25Hz_3Axis_INT8 (total 5,056 B = 4.94 KB) */
#define BIOEDGE_WEIGHTS_INT8_B   4092u
#define BIOEDGE_BIAS_NORM_B      964u
#define BIOEDGE_FLASH_CONST_B    (BIOEDGE_WEIGHTS_INT8_B + BIOEDGE_BIAS_NORM_B)
#define BIOEDGE_KM_MACS          109.2f

/* Static caller-allocated workspace (zero malloc/free) */
typedef struct {
    float smv[BIOEDGE_WIN_SAMPLES];
    float a_vert[BIOEDGE_WIN_SAMPLES];
    float a_horiz[BIOEDGE_WIN_SAMPLES];
    float jerk[BIOEDGE_WIN_SAMPLES];
} bioedge_decoupled_t;

typedef struct {
    bool  gate_triggered;
    float max_smv;
    float post_immob_var;
    float prob_fall;
    bool  alert_fired;
} bioedge_result_t;

/* Compute exact exponential smoothing factor alpha = 1 - exp(-2*pi*fc/fs) */
static inline float bioedge_gravity_alpha(float fc_hz, float fs_hz) {
    const float two_pi = 6.28318530717958647692f;
    return 1.0f - expf(-two_pi * fc_hz / fs_hz);
}

/* Tier 1: Ultra-low-power energy gate (returns true iff max SMV >= gate_g) */
static inline bool bioedge_energy_gate(
    const float *ax, const float *ay, const float *az,
    size_t n, float gate_g, float *out_max_smv
) {
    float max_sq = 0.0f;
    for (size_t i = 0; i < n; ++i) {
        float sq = ax[i] * ax[i] + ay[i] * ay[i] + az[i] * az[i];
        if (sq > max_sq) {
            max_sq = sq;
        }
    }
    float max_smv = sqrtf(max_sq);
    if (out_max_smv) {
        *out_max_smv = max_smv;
    }
    return max_smv >= gate_g;
}

/* Gravity-vector decoupling (Eq. 1-2): SO(3)-invariant under static rigid-body rotation */
static inline void bioedge_gravity_decouple(
    const float *ax, const float *ay, const float *az,
    size_t n, float fc_hz, float fs_hz,
    bioedge_decoupled_t *out
) {
    if (n == 0 || n > BIOEDGE_WIN_SAMPLES) {
        return;
    }
    const float alpha = bioedge_gravity_alpha(fc_hz, fs_hz);
    const float one_m = 1.0f - alpha;
    float gx = ax[0], gy = ay[0], gz = az[0];

    for (size_t t = 0; t < n; ++t) {
        if (t > 0) {
            gx = one_m * gx + alpha * ax[t];
            gy = one_m * gy + alpha * ay[t];
            gz = one_m * gz + alpha * az[t];
        }
        float smv = sqrtf(ax[t] * ax[t] + ay[t] * ay[t] + az[t] * az[t]);
        out->smv[t] = smv;

        float dx = ax[t] - gx;
        float dy = ay[t] - gy;
        float dz = az[t] - gz;

        float g_norm = sqrtf(gx * gx + gy * gy + gz * gz) + BIOEDGE_EPS;
        float ux = gx / g_norm;
        float uy = gy / g_norm;
        float uz = gz / g_norm;

        float av = dx * ux + dy * uy + dz * uz;
        float hx = dx - av * ux;
        float hy = dy - av * uy;
        float hz = dz - av * uz;
        float ah = sqrtf(hx * hx + hy * hy + hz * hz);

        out->a_vert[t] = av;
        out->a_horiz[t] = ah;

        if (t == 0) {
            out->jerk[t] = 0.0f;
        } else {
            float jx = ax[t] - ax[t - 1];
            float jy = ay[t] - ay[t - 1];
            float jz = az[t] - az[t - 1];
            out->jerk[t] = fs_hz * sqrtf(jx * jx + jy * jy + jz * jz);
        }
    }
}

/*
 * W8A32 scalar depthwise 1D convolution primitive:
 *   INT8 weights, int32 accumulation on quantized activations, FP32 scale + bias + ReLU.
 *   Zero dynamic memory allocation; deterministic O(C * T * K) cycle count.
 */
static inline void bioedge_w8a32_dwconv1d_relu(
    const float *in_ch_major,   /* [C, T] */
    const int8_t *w_int8,       /* [C, K] */
    const float *w_scale,       /* [C] or single per-tensor scale broadcast */
    const float *bias,          /* [C] */
    float *out_ch_major,        /* [C, T] */
    size_t C, size_t T, size_t K,
    float act_scale
) {
    const int pad = (int)(K / 2);
    const float inv_act = (act_scale > 1e-12f) ? (1.0f / act_scale) : 1.0f;
    for (size_t c = 0; c < C; ++c) {
        const float *x = in_ch_major + c * T;
        const int8_t *wc = w_int8 + c * K;
        float *y = out_ch_major + c * T;
        const float comb_scale = w_scale[c] * act_scale;
        const float b = bias[c];
        for (size_t t = 0; t < T; ++t) {
            int32_t acc = 0;
            for (size_t k = 0; k < K; ++k) {
                int idx = (int)t + (int)k - pad;
                if (idx >= 0 && idx < (int)T) {
                    int32_t qx = (int32_t)lrintf(x[idx] * inv_act);
                    acc += qx * (int32_t)wc[k];
                }
            }
            float val = (float)acc * comb_scale + b;
            y[t] = (val > 0.0f) ? val : 0.0f;
        }
    }
}

/*
 * W8A32 scalar pointwise / linear projection primitive:
 *   y[o] = (sum_i qx[i] * w_int8[o, i]) * (w_scale * act_scale) + bias[o]
 */
static inline void bioedge_w8a32_linear(
    const float *x, const int8_t *w_int8,
    float w_scale, float act_scale,
    const float *bias, float *y,
    size_t in_dim, size_t out_dim, bool apply_relu
) {
    const float inv_act = (act_scale > 1e-12f) ? (1.0f / act_scale) : 1.0f;
    const float comb_scale = w_scale * act_scale;
    for (size_t o = 0; o < out_dim; ++o) {
        const int8_t *wo = w_int8 + o * in_dim;
        int32_t acc = 0;
        for (size_t i = 0; i < in_dim; ++i) {
            int32_t qx = (int32_t)lrintf(x[i] * inv_act);
            acc += qx * (int32_t)wo[i];
        }
        float val = (float)acc * comb_scale + bias[o];
        if (apply_relu && val < 0.0f) {
            val = 0.0f;
        }
        y[o] = val;
    }
}

/* Post-impact immobility variance over [start_idx, end_idx) */
static inline float bioedge_post_immobility_var(const float *smv, size_t start_idx, size_t end_idx) {
    if (end_idx <= start_idx) {
        return 0.0f;
    }
    size_t cnt = end_idx - start_idx;
    float mean = 0.0f;
    for (size_t i = start_idx; i < end_idx; ++i) {
        mean += smv[i];
    }
    mean /= (float)cnt;
    float var = 0.0f;
    for (size_t i = start_idx; i < end_idx; ++i) {
        float d = smv[i] - mean;
        var += d * d;
    }
    return var / (float)cnt;
}

/* Tier 3: OR-gated immobility & 64 Hz BVP safety-net verification (Eq. 3) */
static inline bool bioedge_or_gate_recheck(
    float prob_fall, float tau,
    float post_immob_var,
    bool bvp_enabled, float bvp_sqi, float abs_delta_hr, float hr_post
) {
    if (prob_fall < tau) {
        return false;
    }
    bool immob_pass = (post_immob_var < BIOEDGE_IMMOB_VAR_G2);
    bool bvp_pass = false;
    if (bvp_enabled) {
        bool hr_anom = (abs_delta_hr >= BIOEDGE_BVP_DHR_BPM) ||
                       (hr_post <= BIOEDGE_BVP_HR_LO) ||
                       (hr_post >= BIOEDGE_BVP_HR_HI);
        bvp_pass = (bvp_sqi >= BIOEDGE_BVP_SQI_MIN) && hr_anom;
    }
    return immob_pass || bvp_pass;
}

#ifdef __cplusplus
}
#endif

#endif /* BIOEDGE_W8A32_H */
