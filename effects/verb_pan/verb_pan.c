/* Verb Pan: Cloud Verb (firmware/user_effects/clouds_verb, unchanged tank) followed by the AutoPan
 * equal-power auto-pan, in the RVB group. RVB is the last ARM stage and its two output words reach L and R
 * separately (checked on the pedal with Stereo Probe), so the pan is real stereo here, unlike in MOD/DLY.
 * The pan moves the whole output (dry + reverb), as an AutoPan placed after the reverb would.
 * Parameters: 0 Mix, 1 Decay, 2 Diffusion, 3 Damp, 4 Freeze 0/1 (as Cloud Verb), 5 Rate 0.1..10 Hz,
 * 6 Amount 0..100 %, 7 Waveform 0..100 (0 sine, 100 square with >= 5 ms edges). No VOL: unity at centre.
 * Pan gains are computed once per block (end-of-block targets) and ramped linearly per sample.
 *
 * Original code: Copyright 2014 Emilie Gillet (emilie.o.gillet@gmail.com).
 * Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated
 * documentation files (the "Software"), to deal in the Software without restriction, including without limitation
 * the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and
 * to permit persons to whom the Software is furnished to do so, subject to the following conditions:
 * The above copyright notice and this permission notice shall be included in all copies or substantial portions of
 * the Software.
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO
 * THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF
 * CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER
 * DEALINGS IN THE SOFTWARE. */
#ifndef GP50_NATIVE_TEST
#include "gp50_effect.h"
#endif
#include "gp50_fmath.h"
#ifndef GP50_TAIL_PTR
#define GP50_TAIL_PTR(address) ((uintptr_t)(address))
#endif
#define CV_INLINE static __attribute__((always_inline)) inline

/* Clouds lengths at 32 kHz x 22050/32000, rounded */
#define AP1 78u
#define AP2 112u
#define AP3 166u
#define AP4 275u
#define DAP1A 1139u
#define DAP1B 1404u
#define DAP2A 1318u
#define DAP2B 1146u
#define DEL1 2350u
#define DEL2 3295u
#define DEL2_TAP 3225u                     /* Clouds 4680 at 32 kHz */
#define MOD2 69u                           /* Clouds LFO depth 100 at 32 kHz */
#define TAIL_BASE 0x290d7580u              /* del1 then del2, int16, x 8192 */
#define TAIL_CELLS (DEL1 + DEL2)
#define CLEAR_PER_BLOCK 256u               /* tail RAM is ~0.2 ms per 1000 accesses: spread the clearing */

static struct {
    float ap1[AP1], ap2[AP2], ap3[AP3], ap4[AP4];
    float d1a[DAP1A], d1b[DAP1B], d2a[DAP2A], d2b[DAP2B];
    uint32_t q1, q2, q3, q4, q1a, q1b, q2a, q2b, w1, w2;   /* positions */
    uint32_t cleared;                                      /* tail cells cleared since loading */
    float lp1, lp2, half, last, now, freeze;
    uint32_t lfo;
    float pan_phase, pan_amount, pan_sharp, gl, gr;           /* AutoPan state, set up on the first enabled block */
    uint32_t pan_started;
} state;

CV_INLINE int16_t *cv_cell(uint32_t index) { return (int16_t *)GP50_TAIL_PTR(TAIL_BASE + 2u * index); }
CV_INLINE float cv_tail_read(uint32_t index) {   /* unsigned load + arithmetic sign (no ldrsh: interpreter) */
    const uint32_t u = *(volatile uint16_t *)cv_cell(index);
    return ((float)u - 65536.0f * (float)(u >> 15)) * (1.0f / 8192.0f);
}
CV_INLINE void cv_tail_write(uint32_t index, float x) {
    float v = x * 8192.0f;
    v = v > 32767.0f ? 32767.0f : v;
    v = v < -32767.0f ? -32767.0f : v;
    *(volatile int16_t *)cv_cell(index) = (int16_t)v;
}
CV_INLINE uint32_t cv_next(uint32_t p, uint32_t n) { return p + 1u == n ? 0u : p + 1u; }
/* allpass as in Clouds' FxEngine: read the tail * k, write acc, out = written * -k + tail */
CV_INLINE float cv_allpass(float *buf, uint32_t *pos, uint32_t n, float acc, float k) {
    const uint32_t p = *pos;
    const float d = buf[p];
    const float v = acc + d * k;
    buf[p] = v;
    *pos = cv_next(p, n);
    return d - v * k;
}
CV_INLINE float cv_sin(uint32_t phase) {
    const float half = (float)(phase >> 31);
    const float t = (float)(phase >> 8) * (1.0f / 16777216.0f) - 0.5f * half;
    return 16.0f * t * (0.5f - t) * (1.0f - 2.0f * half);
}


/* ---- AutoPan (same law and morph as my_effects/autopan_stereo) ---- */
#define VP_SQRT2    1.41421356f
#define VP_K_MIN    0.01f
#define VP_K_MAX    60.0f
#define VP_EDGE_SEC 0.005f
#define VP_SMOOTH   0.07f
CV_INLINE float vp_clamp(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }
CV_INLINE float vp_sin_turn(float t) {
    return t < 0.5f ? gp50_eq_sin(2 * GP50_EQ_PI * t) : -gp50_eq_sin(2 * GP50_EQ_PI * (t - 0.5f));
}
CV_INLINE float vp_tanh(float x) { const float c = vp_clamp(x, -3.0f, 3.0f), c2 = c * c; return c * (27.0f + c2) / (27.0f + 9.0f * c2); }
CV_INLINE float vp_rate(const float *p) { return vp_clamp(p[5], 0.1f, 10.0f); }
CV_INLINE float vp_cap(const float *p) { return 3.0f / (GP50_EQ_PI * vp_rate(p) * VP_EDGE_SEC); }
CV_INLINE float vp_sharp_target(const float *p) {
    const float w = vp_clamp(p[7], 0, 100) * 0.01f, k = VP_K_MIN + w * w * (VP_K_MAX - VP_K_MIN), cap = vp_cap(p);
    return k < cap ? k : cap;
}
/* Advance the LFO by one block and return this block's end gains. */
CV_INLINE void vp_targets(const float *p, uint32_t frames, float *l, float *r) {
    const float amount_target = vp_clamp(p[6], 0, 100) * 0.01f;
    if (!state.pan_started) {
        state.pan_started = 1u; state.pan_amount = amount_target; state.pan_sharp = vp_sharp_target(p);
        state.gl = 1.0f; state.gr = 1.0f;
    }
    state.pan_phase += vp_rate(p) * ((float)frames / GP50_SAMPLE_RATE);
    if (state.pan_phase >= 1.0f) state.pan_phase -= 1.0f;
    state.pan_amount += (amount_target - state.pan_amount) * VP_SMOOTH;
    state.pan_sharp += (vp_sharp_target(p) - state.pan_sharp) * VP_SMOOTH;
    const float cap = vp_cap(p);
    if (state.pan_sharp > cap) state.pan_sharp = cap;
    const float lfo = vp_tanh(state.pan_sharp * vp_sin_turn(state.pan_phase)) / vp_tanh(state.pan_sharp);
    const float th = (state.pan_amount * lfo + 1.0f) * (GP50_EQ_PI / 4);
    *l = gp50_eq_sin(GP50_EQ_PI / 2 - th) * VP_SQRT2;
    *r = gp50_eq_sin(th) * VP_SQRT2;
}

GP50_INIT void verb_pan_init(const float *params) {
    (void)params;   /* slot zeroed by the loader; the tail RAM is cleared progressively in process() */
}

GP50_PROCESS void verb_pan_process(float *samples, uint32_t frames, const float *params,
                                   uint32_t reserved_r3, const uint8_t *enable,
                                      const uint32_t *beat_period_ms, void *reserved_b18) {
    (void)reserved_r3; (void)beat_period_ms; (void)reserved_b18;
    /* clear the tail RAM first (also while bypassed): nothing old or random is ever heard */
    if (state.cleared < TAIL_CELLS) {
        uint32_t end = state.cleared + CLEAR_PER_BLOCK;
        end = end > TAIL_CELLS ? TAIL_CELLS : end;
        for (uint32_t c = state.cleared; c < end; c++) *(volatile int16_t *)cv_cell(c) = 0;
        state.cleared = end;
    }
    if (*enable == 0) return;
    const float amount = params[0] * 0.01f;
    const float n = frames ? (float)frames : 1.0f;
    float tl, tr;
    vp_targets(params, frames, &tl, &tr);                 /* first call starts the gains at centre */
    float gl = state.gl, gr = state.gr;
    const float dl = (tl - gl) / n, dr = (tr - gr) / n;
    if (state.cleared < TAIL_CELLS) {                     /* still clearing: dry only */
        for (uint32_t i = 0; i < frames; i++) {
            const float o = samples[2 * i] * (1.0f - amount);
            gl += dl; gr += dr;
            samples[2 * i] = o * gl; samples[2 * i + 1] = o * gr;
        }
        state.gl = tl; state.gr = tr;
        return;
    }
    state.freeze += ((params[4] >= 0.5f ? 1.0f : 0.0f) - state.freeze) * 0.5f;
    const float fr = state.freeze;
    const float krt = 0.5f + params[1] * 0.0048f;          /* 0.5 .. 0.98 */
    const float kr = krt + (1.0f - krt) * fr;
    const float kap = 0.4f + params[2] * 0.0035f;          /* 0.4 .. 0.75 (Clouds default 0.625) */
    const float klp_target = 1.0f - params[3] * 0.008f;     /* 1 open .. 0.2 dark (Clouds default 0.7) */
    const float klp = klp_target + (1.0f - klp_target) * fr;
    const float gain = 0.2f * (1.0f - fr);                  /* input gain (Clouds sets 0.2 in its graintable) */
    state.lfo += (uint32_t)(0.3f * (float)frames * (4294967296.0f / GP50_SAMPLE_RATE));
    const float mod = (float)DEL2_TAP + (float)MOD2 * cv_sin(state.lfo);
    const uint32_t mw = (uint32_t)mod;
    const float mf = mod - (float)mw;
    float last = state.last, now = state.now;
    for (uint32_t i = 0; i < frames; i++) {
        const float x = samples[2 * i];
        if ((i & 1u) == 0u) state.half = x;
        else {
            float acc = (state.half + x) * 0.5f * gain;
            acc = cv_allpass(state.ap1, &state.q1, AP1, acc, kap);
            acc = cv_allpass(state.ap2, &state.q2, AP2, acc, kap);
            acc = cv_allpass(state.ap3, &state.q3, AP3, acc, kap);
            acc = cv_allpass(state.ap4, &state.q4, AP4, acc, kap);
            const float apout = acc;
            /* half 1: modulated del2 -> lp -> dap1a, dap1b -> del1 */
            uint32_t a = state.w2 + DEL2 - mw; a = a >= DEL2 ? a - DEL2 : a;
            const uint32_t b = a == 0u ? DEL2 - 1u : a - 1u;
            const float ta = cv_tail_read(DEL1 + a);
            acc = apout + (ta + (cv_tail_read(DEL1 + b) - ta) * mf) * kr;
            state.lp1 += (acc - state.lp1) * klp; acc = state.lp1;
            acc = cv_allpass(state.d1a, &state.q1a, DAP1A, acc, -kap);
            acc = cv_allpass(state.d1b, &state.q1b, DAP1B, acc, kap);
            cv_tail_write(state.w1, acc);
            const float wet1 = acc * 2.0f;
            /* half 2: del1 (full length) -> lp -> dap2a, dap2b -> del2 */
            acc = apout + cv_tail_read(cv_next(state.w1, DEL1)) * kr;
            state.lp2 += (acc - state.lp2) * klp; acc = state.lp2;
            acc = cv_allpass(state.d2a, &state.q2a, DAP2A, acc, kap);
            acc = cv_allpass(state.d2b, &state.q2b, DAP2B, acc, -kap);
            cv_tail_write(DEL1 + state.w2, acc);
            const float wet2 = acc * 2.0f;
            state.w1 = cv_next(state.w1, DEL1); state.w2 = cv_next(state.w2, DEL2);
            last = now; now = (wet1 + wet2) * 0.5f;
        }
        const float wet = (i & 1u) ? now : (last + now) * 0.5f;
        const float o = x + (wet - x) * amount;             /* Clouds: in += (wet - in) * amount */
        gl += dl; gr += dr;
        samples[2 * i] = o * gl; samples[2 * i + 1] = o * gr;
    }
    state.last = last; state.now = now;
    state.gl = tl; state.gr = tr;                         /* exact targets: no drift across blocks */
}
