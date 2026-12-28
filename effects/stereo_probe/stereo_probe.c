/* Stereo Probe (RVB group): a test that shows whether the RVB slot's two output words reach the
 * outputs as separate channels. Every Step seconds it cycles L only -> R only -> both, with a
 * 10 ms ramp on each change so there are no clicks. Heard in stereo: left, right, centre.
 * If both sides always sound the same, the path after RVB is mono.
 * Parameter: 0 Step 0.5..3 s. Mono in (word 0). Bypass leaves the buffer untouched. */
#include "gp50_effect.h"

#define RAMP 0.0023f   /* per-sample step: about 10 ms for a full swing */

static struct { float t, gl, gr; uint32_t stage; } state;

GP50_INIT void stereo_probe_init(const float *params) {
    (void)params;
    state.t = 0.0f; state.gl = 1.0f; state.gr = 0.0f; state.stage = 0u;
}

GP50_PROCESS void stereo_probe_process(float *samples, uint32_t frames, const float *params,
                                       uint32_t reserved_r3, const uint8_t *enable,
                                       const uint32_t *beat_period_ms, void *reserved_b18) {
    (void)reserved_r3; (void)beat_period_ms; (void)reserved_b18;
    if (*enable == 0) return;
    const float step = params[0] >= 0.5f && params[0] <= 3.0f ? params[0] : 1.0f;
    float t = state.t, gl = state.gl, gr = state.gr;
    uint32_t stage = state.stage;
    for (uint32_t i = 0; i < frames; i++) {
        t += 1.0f / GP50_SAMPLE_RATE;
        if (t >= step) { t -= step; stage = stage == 2u ? 0u : stage + 1u; }
        const float tl = stage == 1u ? 0.0f : 1.0f, tr = stage == 0u ? 0.0f : 1.0f;
        gl = gl < tl ? (gl + RAMP > tl ? tl : gl + RAMP) : (gl - RAMP < tl ? tl : gl - RAMP);
        gr = gr < tr ? (gr + RAMP > tr ? tr : gr + RAMP) : (gr - RAMP < tr ? tr : gr - RAMP);
        const float x = samples[2 * i];
        samples[2 * i] = x * gl;
        samples[2 * i + 1] = x * gr;
    }
    state.t = t; state.gl = gl; state.gr = gr; state.stage = stage;
}
