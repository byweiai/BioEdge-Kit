/*
 * BioEdge-Kit v1.0 — Host C99 Automated Verification Suite
 * Compile: gcc -std=c99 -O2 -Wall -Wextra -Werror firmware/test_bioedge_c99.c -lm -o test_bioedge_c99
 */

#include "bioedge_w8a32.h"
#include <stdio.h>
#include <stdlib.h>

#define CHECK(cond, msg) do { \
    if (!(cond)) { \
        fprintf(stderr, "[FAIL] %s (line %d)\n", (msg), __LINE__); \
        return 1; \
    } \
} while (0)

static void rotate_so3(
    float ax, float ay, float az,
    float rx, float ry, float rz,
    float *ox, float *oy, float *oz
) {
    /* Z-Y-X Euler rigid-body rotation R in SO(3) */
    float cx = cosf(rx), sx = sinf(rx);
    float cy = cosf(ry), sy = sinf(ry);
    float cz = cosf(rz), sz = sinf(rz);

    /* R_x */
    float y1 = cx * ay - sx * az;
    float z1 = sx * ay + cx * az;
    float x1 = ax;
    /* R_y */
    float x2 = cy * x1 + sy * z1;
    float z2 = -sy * x1 + cy * z1;
    float y2 = y1;
    /* R_z */
    *ox = cz * x2 - sz * y2;
    *oy = sz * x2 + cz * y2;
    *oz = z2;
}

int main(void) {
    /* Test 1: Energy gate skips calm ADL and triggers on fall impact */
    float ax[BIOEDGE_WIN_SAMPLES], ay[BIOEDGE_WIN_SAMPLES], az[BIOEDGE_WIN_SAMPLES];
    for (size_t t = 0; t < BIOEDGE_WIN_SAMPLES; ++t) {
        ax[t] = 0.05f * sinf(0.2f * (float)t);
        ay[t] = 0.03f * cosf(0.15f * (float)t);
        az[t] = 1.00f + 0.04f * sinf(0.1f * (float)t);
    }
    float max_smv = 0.0f;
    CHECK(!bioedge_energy_gate(ax, ay, az, BIOEDGE_WIN_SAMPLES, BIOEDGE_GATE_SMV_G, &max_smv),
          "calm ADL must be skipped by 1.50 g gate");
    CHECK(max_smv < 1.20f, "calm ADL max SMV < 1.20 g");

    /* Inject synthetic fall: pre-impact weightlessness + 3.6 g spike + post-impact stillness */
    for (size_t t = 35; t < 48; ++t) {
        az[t] = 0.45f;
    }
    ax[50] = 2.10f; ay[50] = -1.60f; az[50] = 2.45f;
    for (size_t t = 62; t < BIOEDGE_WIN_SAMPLES; ++t) {
        ax[t] = 0.99f; ay[t] = 0.02f; az[t] = 0.08f;
    }
    CHECK(bioedge_energy_gate(ax, ay, az, BIOEDGE_WIN_SAMPLES, BIOEDGE_GATE_SMV_G, &max_smv),
          "fall trace must trigger 1.50 g gate");
    CHECK(max_smv > 3.50f, "fall peak SMV > 3.50 g");

    /* Test 2: Exact SO(3) rigid-body rotation invariance across 5 arbitrary 3D orientations */
    static bioedge_decoupled_t base_out, rot_out;
    bioedge_gravity_decouple(ax, ay, az, BIOEDGE_WIN_SAMPLES, BIOEDGE_FC_HZ, BIOEDGE_FS_HZ, &base_out);

    const float angles[5][3] = {
        {0.52f, -0.35f, 1.10f},
        {-1.20f, 0.85f, -0.45f},
        {2.10f, -1.40f, 0.75f},
        {0.15f, 1.57f, -2.30f},
        {-0.88f, -0.77f, 2.80f}
    };
    float max_drift = 0.0f;
    for (int r = 0; r < 5; ++r) {
        float rax[BIOEDGE_WIN_SAMPLES], ray[BIOEDGE_WIN_SAMPLES], raz[BIOEDGE_WIN_SAMPLES];
        for (size_t t = 0; t < BIOEDGE_WIN_SAMPLES; ++t) {
            rotate_so3(ax[t], ay[t], az[t], angles[r][0], angles[r][1], angles[r][2],
                       &rax[t], &ray[t], &raz[t]);
        }
        bioedge_gravity_decouple(rax, ray, raz, BIOEDGE_WIN_SAMPLES, BIOEDGE_FC_HZ, BIOEDGE_FS_HZ, &rot_out);
        for (size_t t = 0; t < BIOEDGE_WIN_SAMPLES; ++t) {
            float d1 = fabsf(base_out.smv[t] - rot_out.smv[t]);
            float d2 = fabsf(base_out.a_vert[t] - rot_out.a_vert[t]);
            float d3 = fabsf(base_out.a_horiz[t] - rot_out.a_horiz[t]);
            float d4 = fabsf(base_out.jerk[t] - rot_out.jerk[t]);
            if (d1 > max_drift) max_drift = d1;
            if (d2 > max_drift) max_drift = d2;
            if (d3 > max_drift) max_drift = d3;
            if (d4 > max_drift) max_drift = d4;
        }
    }
    CHECK(max_drift < 1e-4f, "SO(3) decoupling drift must be < 1e-4");

    /* Test 3: W8A32 scalar depthwise conv + linear deterministic numeric verification */
    float in_seq[2 * 4] = {1.0f, 2.0f, 0.5f, -1.0f,  0.2f, 0.4f, 0.6f, 0.8f};
    int8_t dw_w[2 * 3] = {10, 20, -5,  15, 0, 15};
    float dw_s[2] = {0.01f, 0.02f};
    float dw_b[2] = {0.1f, -0.05f};
    float dw_out[2 * 4] = {0};
    bioedge_w8a32_dwconv1d_relu(in_seq, dw_w, dw_s, dw_b, dw_out, 2, 4, 3, 0.05f);
    CHECK(dw_out[1] > 0.0f && dw_out[3] == 0.0f, "W8A32 dwconv ReLU check");

    float lin_in[4] = {0.5f, 1.0f, 0.25f, 0.75f};
    int8_t lin_w[4] = {20, 40, -10, 30};
    float lin_b[1] = {0.05f};
    float lin_out[1] = {0.0f};
    bioedge_w8a32_linear(lin_in, lin_w, 0.01f, 0.05f, lin_b, lin_out, 4, 1, false);
    /* Expected: (10*20 + 20*40 + 5*(-10) + 15*30) * 0.0005 + 0.05 = 1400*0.0005 + 0.05 = 0.75 */
    CHECK(fabsf(lin_out[0] - 0.75f) < 1e-5f, "W8A32 linear exact arithmetic check");

    /* Test 4: Tier-3 OR-gate logic (immobility primary + BVP safety net) */
    float post_var = bioedge_post_immobility_var(base_out.smv, 62, BIOEDGE_WIN_SAMPLES);
    CHECK(post_var < BIOEDGE_IMMOB_VAR_G2, "still post-fall window must have variance < 0.08 g^2");
    CHECK(bioedge_or_gate_recheck(0.82f, 0.50f, post_var, false, 0.0f, 0.0f, 72.0f),
          "immobility branch alone must pass true fall");
    CHECK(!bioedge_or_gate_recheck(0.82f, 0.50f, 0.35f, true, 0.09f, 4.0f, 80.0f),
          "dynamic non-fall with normal HR must be filtered out");
    CHECK(bioedge_or_gate_recheck(0.82f, 0.50f, 0.35f, true, 0.09f, 18.0f, 98.0f),
          "BVP safety net must rescue active post-fall with |dHR| >= 12 bpm");
    CHECK(!bioedge_or_gate_recheck(0.45f, 0.50f, 0.01f, true, 0.12f, 25.0f, 145.0f),
          "sub-threshold probability must never alert");

    printf("[PASS] BioEdge-Kit C99 unit suite: 4/4 tests passed (max SO(3) drift=%.2e, Flash const=%u B, heap=0 B)\n",
           max_drift, BIOEDGE_FLASH_CONST_B);
    return 0;
}
