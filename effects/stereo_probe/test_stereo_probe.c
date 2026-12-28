/* Native: L-only, R-only, centre stages in order; no step larger than the ramp; bypass untouched. */
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include "gp50_effect.h"
#undef GP50_INIT
#undef GP50_PROCESS
#define GP50_INIT
#define GP50_PROCESS
#include "stereo_probe.c"
int main(void) {
    float p[8] = {1}, buf[128], pl = 1, pr = 0; const uint8_t on = 1, off = 0;
    stereo_probe_init(p);
    int seen[3] = {0};
    for (int b = 0; b < 3 * 690 + 50; b++) {
        for (int f = 0; f < 64; f++) buf[2 * f] = buf[2 * f + 1] = 1.0f;
        stereo_probe_process(buf, 64, p, 0, &on, 0, 0);
        for (int f = 0; f < 64; f++) {
            float l = buf[2 * f], r = buf[2 * f + 1];
            assert(fabsf(l - pl) < 0.003f && fabsf(r - pr) < 0.003f); pl = l; pr = r;
            if (l == 1 && r == 0) seen[0] = 1; if (l == 0 && r == 1) seen[1] = 1; if (l == 1 && r == 1) seen[2] = 1;
        }
    }
    assert(seen[0] && seen[1] && seen[2]);
    for (int f = 0; f < 128; f++) buf[f] = 0.25f;
    stereo_probe_process(buf, 64, p, 0, &off, 0, 0);
    for (int f = 0; f < 128; f++) assert(buf[f] == 0.25f);
    puts("all passed"); return 0;
}
