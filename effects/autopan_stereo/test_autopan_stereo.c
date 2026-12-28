/* Native: the ARM side writes the cells into a host array and the coprocessor's per-sample ramp
 * (program.py: gl += DGL, gr += DGR) is replayed in C. Checks: equal power at every block end,
 * unity at centre (Amount 0 = bypass level), full L/R swing, sine at Waveform 0, no gain jump at
 * Waveform 100 across the whole Rate range, smoothed knob jumps, continuity across blocks and
 * the bypass flag. Optional: argv[1] writes a WAV demo (noise, Waveform swept 0 -> 100).
 * clang -std=c11 -Wall -Wextra -Werror -I sdk/sdk/include -I effects/autopan_stereo \
 *   effects/autopan_stereo/test_autopan_stereo.c -o /tmp/autopan_check -lm */
#include <assert.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#define GP50_NATIVE_TEST
#include "gp50_effect.h"
enum { COPRO_CELL_ENABLE = 0, COPRO_CELL_GL, COPRO_CELL_DGL, COPRO_CELL_GR, COPRO_CELL_DGR };
static union { float f; uint32_t u; } cells[5];
#define PAN_CELL(i) (&cells[(i)].f)
#include "autopan_stereo.c"

static const uint8_t on = 1, off = 0;
static float gl, gr;   /* coprocessor's running gains */

/* One block: run the ARM, then ramp like the coprocessor. Returns the largest per-sample step. */
static float block(const float *p, const uint8_t *en, float *L, float *R, const float *in) {
    autopan_stereo_process(0, 64, p, 0, en, 0, 0);
    float a = cells[COPRO_CELL_GL].f, b = cells[COPRO_CELL_GR].f, step = 0;
    assert(fabsf(a - gl) < 1e-5f && fabsf(b - gr) < 1e-5f);   /* starts where the last block ended */
    for (int n = 0; n < 64; n++) {
        float na = a + cells[COPRO_CELL_DGL].f, nb = b + cells[COPRO_CELL_DGR].f;
        float d = fmaxf(fabsf(na - a), fabsf(nb - b)); if (d > step) step = d;
        a = na; b = nb;
        if (L) { L[n] = in[n] * a; R[n] = in[n] * b; }
    }
    gl = a; gr = b;
    return step;
}
static void start(const float *p) { autopan_stereo_init(p); gl = cells[COPRO_CELL_GL].f; gr = cells[COPRO_CELL_GR].f; }

static void wav(const char *path) {
    FILE *f = fopen(path, "wb"); assert(f);
    const uint32_t frames = 44100u * 12u, bytes = frames * 4u;
    uint32_t h32[] = {36 + bytes, 16, 44100, 44100 * 4};
    fwrite("RIFF", 1, 4, f); fwrite(&h32[0], 4, 1, f); fwrite("WAVEfmt ", 1, 8, f); fwrite(&h32[1], 4, 1, f);
    uint16_t fmt[] = {1, 2}; fwrite(fmt, 2, 2, f); fwrite(&h32[2], 4, 1, f); fwrite(&h32[3], 4, 1, f);
    uint16_t al[] = {4, 16}; fwrite(al, 2, 2, f); fwrite("data", 1, 4, f); fwrite(&bytes, 4, 1, f);
    float p[8] = {1.5f, 100, 0, 0, 0, 0, 0, 0}, in[64], L[64], R[64], lp = 0; uint32_t seed = 1;
    start(p);
    for (uint32_t b = 0; b < frames / 64; b++) {
        p[2] = floorf(100.0f * b / (frames / 64));
        for (int n = 0; n < 64; n++) { seed = seed * 1664525u + 1013904223u; lp = 0.97f * lp + 0.03f * ((seed >> 9) * (1.0f / 8388608.0f) - 1.0f); in[n] = 2.0f * lp; }
        block(p, &on, L, R, in);
        for (int n = 0; n < 64; n++) { int16_t s[2] = {(int16_t)lrintf(fmaxf(-1, fminf(1, L[n])) * 32767), (int16_t)lrintf(fmaxf(-1, fminf(1, R[n])) * 32767)}; fwrite(s, 2, 2, f); }
    }
    fclose(f); printf("wrote %s\n", path);
}

int main(int argc, char **argv) {
    /* equal power and continuity over many settings; both sides reach silence at Amount 100 */
    const float rates[] = {0.1f, 0.5f, 2.0f, 5.0f, 10.0f}, waves[] = {0, 30, 70, 100};
    for (int i = 0; i < 5; i++) for (int j = 0; j < 4; j++) {
        float p[8] = {rates[i], 100, waves[j], 0, 0, 0, 0, 0}, vol = 1, lo_l = 9, lo_r = 9;
        start(p);
        int blocks = (int)(44100.0f / 64 * 1.2f / rates[i]) + 20;   /* > one LFO cycle */
        for (int b = 0; b < blocks; b++) {
            block(p, &on, 0, 0, 0);
            assert(fabsf(gl * gl + gr * gr - 2 * vol * vol) < 2e-4f * fmaxf(1, vol * vol));
            lo_l = fminf(lo_l, gl); lo_r = fminf(lo_r, gr);
        }
        assert(lo_l < 0.02f * vol && lo_r < 0.02f * vol);
    }
    puts("ok: equal power at every block end, full L/R swing, continuous across blocks");

    /* Amount 0: unity on both sides, same level as bypass */
    { float p[8] = {5, 0, 100}; start(p);
      for (int b = 0; b < 2000; b++) { block(p, &on, 0, 0, 0); assert(fabsf(gl - 1) < 1e-5f && fabsf(gr - 1) < 1e-5f); } }
    puts("ok: Amount 0 = unity both sides");

    /* Waveform 0 follows a sine pan */
    { float p[8] = {1, 100, 0}; start(p); float err = 0;
      for (int b = 1; b <= 700; b++) {
          block(p, &on, 0, 0, 0);
          float ph = fmodf(b * 64.0f / 44100.0f, 1.0f), th = (sinf(6.2831853f * ph) + 1) * 0.78539816f;
          err = fmaxf(err, fabsf(gl - 1.41421356f * cosf(th)));
      }
      printf("   sine max error %.2e\n", err); assert(err < 1e-3f); }
    puts("ok: Waveform 0 = sine");

    /* Waveform 100 is square-ish (long dwell near the extremes) yet never jumps */
    { float worst = 0;
      for (int i = 0; i < 5; i++) {
          float p[8] = {rates[i], 100, 100}; start(p); int dwell = 0, n = 0;
          int blocks = (int)(44100.0f / 64 * 3 / rates[i]) + 20;
          for (int b = 0; b < blocks; b++) {
              worst = fmaxf(worst, block(p, &on, 0, 0, 0));
              n++; if (gl < 0.1f || gr < 0.1f) dwell++;
          }
          printf("   %.1f Hz: %.0f%% of the time at an extreme\n", rates[i], 100.0f * dwell / n);
          if (rates[i] <= 2.0f) assert(dwell > 0.75f * n);
      }
      /* a hard square would step sqrt2 in one sample; 5 ms edge = 220 samples */
      printf("   largest gain step per sample at Waveform 100: %.5f\n", worst); assert(worst < 0.02f); }
    puts("ok: Waveform 100 = square without clicks at any rate");

    /* knob jumps (Amount, Waveform, Rate) are smoothed */
    { float p[8] = {0.5f, 0, 0}; start(p); float worst = 0;
      for (int b = 0; b < 3000; b++) {
          if (b == 300) { p[1] = 100; p[2] = 100; }
          if (b == 1500) p[0] = 10;
          if (b == 2200) { p[1] = 0; p[0] = 0.1f; }
          worst = fmaxf(worst, block(p, &on, 0, 0, 0));
      }
      printf("   largest step with knob jumps: %.5f\n", worst); assert(worst < 0.02f); }
    puts("ok: knob jumps smoothed");

    /* bypass: flag cleared (the coprocessor copies input to both outputs), state keeps running */
    { float p[8] = {2, 80, 50}; start(p);
      for (int b = 0; b < 10; b++) { block(p, (b & 1) ? &on : &off, 0, 0, 0); assert(cells[COPRO_CELL_ENABLE].u == (uint32_t)(b & 1)); } }
    puts("ok: bypass flag");

    if (argc > 1) wav(argv[1]);
    puts("all passed");
    return 0;
}
