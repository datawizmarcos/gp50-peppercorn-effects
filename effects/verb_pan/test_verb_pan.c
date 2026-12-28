/* Native: Cloud Verb behaviour kept (clearing, decay, freeze, bounds, bypass), plus the pan: Mix 0 and
 * Amount 0 is unity on both sides, Amount 100 swings fully L and R with equal power and no gain steps,
 * Waveform 100 dwells at the sides, and the reverb tail is panned too. */
#include <assert.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
static int16_t tail[83264];
static uintptr_t map(uint32_t a) { assert(a >= 0x290d7580u && a < 0x290d7580u + 2u * 83264u); return (uintptr_t)tail + (a - 0x290d7580u); }
#define GP50_TAIL_PTR(a) map((uint32_t)(a))
#include "gp50_effect.h"
#undef GP50_INIT
#undef GP50_PROCESS
#define GP50_INIT
#define GP50_PROCESS
#define GP50_NATIVE_TEST
#include "verb_pan.c"
static float buf[128];
static const uint8_t on = 1, off = 0;
static void reset(void) { memset(&state, 0, sizeof state); for (int i = 0; i < 83264; i++) tail[i] = (int16_t)(i * 7919); }
static float block(float *p, float in) {   /* RMS over both channels */
    for (int f = 0; f < 64; f++) buf[2 * f] = buf[2 * f + 1] = in;
    verb_pan_process(buf, 64, p, 0, &on, 0, 0);
    float e = 0; for (int f = 0; f < 128; f++) { assert(isfinite(buf[f])); e += buf[f] * buf[f]; }
    return sqrtf(e / 128);
}
static float window(float *p, float in, int n) { double e = 0; for (int b = 0; b < n; b++) { float r = block(p, in); e += (double)r * r; } return (float)sqrt(e / n); }
static float decay_db(float decay) {
    reset();
    float p[8] = {100, decay, 62, 30, 0, 1, 0, 0};
    verb_pan_init(p);
    for (int b = 0; b < 40; b++) assert(block(p, 0) == 0.0f);
    assert(state.cleared == TAIL_CELLS);
    for (int b = 0; b < 4; b++) block(p, 0.3f);
    float early = window(p, 0, 20), late = (window(p, 0, 340), window(p, 0, 20));
    return 20.0f * log10f(late / early + 1e-12f);
}
int main(void) {
    float s = decay_db(10), l = decay_db(90);
    printf("~0.5 s later: decay 10 -> %.1f dB, decay 90 -> %.1f dB\n", s, l);
    assert(s < l - 5.0f && s < -6.0f);
    for (int i = TAIL_CELLS; i < 83264; i++) assert(tail[i] == (int16_t)(i * 7919));
    { float p[8] = {100, 60, 62, 30, 0, 1, 0, 0};             /* freeze */
      block(p, 0.3f); block(p, 0.3f); window(p, 0, 10);
      p[4] = 1; window(p, 0, 50);
      float h1 = window(p, 0, 200), h2 = window(p, 0, 200);
      printf("frozen %.4f -> %.4f\n", h1, h2); assert(h2 > h1 * 0.7f && h2 < h1 * 1.3f); }
    { unsigned r = 1; float mx = 0, p[8] = {100, 100, 62, 30, 0, 10, 100, 100};   /* full-scale noise, pan on */
      for (int b = 0; b < 2000; b++) {
          for (int f = 0; f < 64; f++) { r = r * 1103515245u + 12345u; buf[2 * f] = buf[2 * f + 1] = ((r >> 9) & 0xffff) / 32768.0f - 1.0f; }
          verb_pan_process(buf, 64, p, 0, &on, 0, 0);
          for (int f = 0; f < 128; f++) { assert(isfinite(buf[f])); if (fabsf(buf[f]) > mx) mx = fabsf(buf[f]); }
      }
      printf("full-scale peak %.2f, slot state %zu bytes\n", mx, sizeof state); assert(mx < 8.5f); }
    /* pan on a constant dry input (Mix 0): gains are the output */
    { reset(); float p[8] = {0, 60, 62, 30, 0, 2, 0, 0};
      verb_pan_init(p); for (int b = 0; b < 50; b++) block(p, 1);
      for (int b = 0; b < 200; b++) { block(p, 1); for (int f = 0; f < 128; f++) assert(fabsf(buf[f] - 1) < 1e-4f); } }
    puts("ok: Mix 0 + Amount 0 = unity both sides");
    const float rates[] = {0.1f, 1, 5, 10};
    for (int i = 0; i < 4; i++) for (int w = 0; w <= 100; w += 100) {
        reset(); float p[8] = {0, 60, 62, 30, 0, rates[i], 100, (float)w}, lo_l = 9, lo_r = 9, step = 0, pl = 1, pr = 1; int side = 0, n = 0;
        verb_pan_init(p); for (int b = 0; b < 50; b++) block(p, 1);
        pl = buf[126]; pr = buf[127];
        int blocks = (int)(44100.0f / 64 * 1.5f / rates[i]) + 20;
        for (int b = 0; b < blocks; b++) {
            block(p, 1);
            for (int f = 0; f < 64; f++) {
                float L = buf[2 * f], R = buf[2 * f + 1];
                step = fmaxf(step, fmaxf(fabsf(L - pl), fabsf(R - pr))); pl = L; pr = R;
                lo_l = fminf(lo_l, L); lo_r = fminf(lo_r, R); n++; if (L < 0.1f || R < 0.1f) side++;
            }
            assert(fabsf(buf[126] * buf[126] + buf[127] * buf[127] - 2) < 2e-4f);   /* equal power at block end */
        }
        printf("   %4.1f Hz wave %3d: min L %.3f R %.3f, max step %.4f, at a side %.0f%%\n", rates[i], w, lo_l, lo_r, step, 100.0f * side / n);
        assert(lo_l < 0.02f && lo_r < 0.02f && step < 0.02f);
        if (w == 100 && rates[i] <= 5) assert(side > 0.75f * n);
    }
    puts("ok: full swing, equal power, no clicks, square dwell");
    /* the reverb tail is panned: after an impulse, L and R tails differ */
    { reset(); float p[8] = {100, 80, 62, 30, 0, 2, 100, 100}; double el = 0, er = 0;
      verb_pan_init(p); for (int b = 0; b < 50; b++) block(p, 0);
      block(p, 0.5f);
      for (int b = 0; b < 200; b++) { block(p, 0); for (int f = 0; f < 64; f++) { el += buf[2*f] * buf[2*f]; er += buf[2*f+1] * buf[2*f+1]; } }
      printf("   tail energy L %.4f R %.4f\n", el, er); assert(el > 0 && er > 0 && fabs(el - er) > 0.05 * (el + er)); }
    puts("ok: reverb tail panned");
    for (int f = 0; f < 128; f++) buf[f] = 0.3f;
    verb_pan_process(buf, 64, (float[8]){35, 60, 62, 30, 0, 1, 70, 0}, 0, &off, 0, 0);
    for (int f = 0; f < 128; f++) assert(buf[f] == 0.3f);
    puts("all passed");
    return 0;
}
