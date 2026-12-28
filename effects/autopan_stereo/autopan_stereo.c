/* AutoPan Stereo (EQ group, own coprocessor program): equal-power stereo auto-pan with a
 * sine-to-square waveform morph. Based on Peppercorn sdk/effects/auto_pan (same coprocessor program).
 * Knobs: 0 Rate 0.1..10 Hz, 1 Amount 0..100 %, 2 Waveform 0..100 (0 = sine, 100 = square).
 * No VOL knob (the GP-50 has three physical knobs): centre is fixed at unity.
 *
 * LFO: shape(s) = tanh(k s) / tanh(k) with s = sin(2 pi phase). k near 0 is a sine, large k a
 * square. k is capped from the rate so a square edge always takes at least EDGE_SEC (no click at
 * any rate); the coprocessor additionally ramps the gains linearly inside each 64-sample block.
 * Pan law: gl = sqrt2 cos(theta), gr = sqrt2 sin(theta), theta = (pan + 1) pi/4. Equal power
 * (gl^2 + gr^2 = 2) and unity on both sides at centre, so Amount 0 sounds like bypass.
 * Amount and k are smoothed per block (~20 ms) so knob moves and preset loads do not step.
 *
 * Stereo survives only in the EQ slot: it runs last in the coprocessor chain, while stock ARM
 * effects after it (MOD, DLY) read only the left word and fold the image back to mono. */
#ifndef GP50_NATIVE_TEST
#include "gp50_effect.h"
#include "copro_cells.h"
#endif
#include "gp50_fmath.h"
#ifdef GP50_NATIVE_TEST
#undef GP50_INIT
#undef GP50_PROCESS
#define GP50_INIT
#define GP50_PROCESS
#endif
#ifndef PAN_CELL
#define PAN_CELL(i) ((volatile float *)(0x28000000u + 4u * (i)))
#endif
#define INLINE static __attribute__((always_inline)) inline

#define SQRT2     1.41421356f
#define K_MIN     0.01f    /* sharpness at Waveform 0: indistinguishable from a sine */
#define K_MAX     60.0f    /* sharpness at Waveform 100 before the rate cap */
#define EDGE_SEC  0.005f   /* shortest square edge (full swing) */
#define SMOOTH    0.07f    /* per-block one-pole: 1 - exp(-1 / (20 ms / 1.45 ms)) */
#define BLOCK_SEC (64.0f / 44100.0f)

static float phase, cur_l, cur_r, amount, sharp;

INLINE float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }
INLINE float sin_turn(float t) {               /* sin(2 pi t), t in [0, 1) */
 return t < 0.5f ? gp50_eq_sin(2 * GP50_EQ_PI * t) : -gp50_eq_sin(2 * GP50_EQ_PI * (t - 0.5f));
}
INLINE float tanh_r(float x) {                 /* rational tanh, exact +-1 and flat beyond |x| = 3 */
 float c = clampf(x, -3.0f, 3.0f), c2 = c * c;
 return c * (27.0f + c2) / (27.0f + 9.0f * c2);
}
INLINE float rate_hz(const float *p) { return clampf(p[0], 0.1f, 10.0f); }
/* tanh_r saturates at |k s| = 3, so a full swing spans ~3 / (pi f k) seconds; keep >= EDGE_SEC */
INLINE float sharp_cap(const float *p) { return 3.0f / (GP50_EQ_PI * rate_hz(p) * EDGE_SEC); }
INLINE float sharp_target(const float *p) {
 float w = clampf(p[2], 0, 100) * 0.01f, k = K_MIN + w * w * (K_MAX - K_MIN);   /* squared: more travel near sine */
 float cap = sharp_cap(p);
 return k < cap ? k : cap;
}
INLINE void targets(float *l, float *r) {
 float lfo = tanh_r(sharp * sin_turn(phase)) / tanh_r(sharp);        /* -1..1 */
 float pan = amount * lfo;
 float th = (pan + 1) * (GP50_EQ_PI / 4);
 *l = gp50_eq_sin(GP50_EQ_PI / 2 - th) * SQRT2;                      /* cos */
 *r = gp50_eq_sin(th) * SQRT2;
}
GP50_INIT void autopan_stereo_init(const float *p) {
 *(volatile uint32_t *)PAN_CELL(COPRO_CELL_ENABLE) = 0;
 phase = 0;
 amount = clampf(p[1], 0, 100) * 0.01f;
 sharp = sharp_target(p);
 cur_l = cur_r = 1.0f;                                               /* centre: unity */
 *PAN_CELL(COPRO_CELL_GL) = cur_l; *PAN_CELL(COPRO_CELL_GR) = cur_r;
 *PAN_CELL(COPRO_CELL_DGL) = 0; *PAN_CELL(COPRO_CELL_DGR) = 0;
}
GP50_PROCESS void autopan_stereo_process(float *samples, uint32_t frames, const float *p, uint32_t r3,
 const uint8_t *enable, const uint32_t *beat, void *r6) {
 (void)samples; (void)frames; (void)r3; (void)beat; (void)r6;
 phase += rate_hz(p) * BLOCK_SEC;
 if (phase >= 1.0f) phase -= 1.0f;
 amount += (clampf(p[1], 0, 100) * 0.01f - amount) * SMOOTH;
 sharp += (sharp_target(p) - sharp) * SMOOTH;
 { float cap = sharp_cap(p); if (sharp > cap) sharp = cap; }        /* a Rate jump never sharpens edges */
 float tl, tr;
 targets(&tl, &tr);
 *PAN_CELL(COPRO_CELL_GL) = cur_l; *PAN_CELL(COPRO_CELL_DGL) = (tl - cur_l) * (1.0f / 64);
 *PAN_CELL(COPRO_CELL_GR) = cur_r; *PAN_CELL(COPRO_CELL_DGR) = (tr - cur_r) * (1.0f / 64);
 cur_l = tl; cur_r = tr;
 *(volatile uint32_t *)PAN_CELL(COPRO_CELL_ENABLE) = *enable ? 1u : 0u;   /* last, as stock */
}
