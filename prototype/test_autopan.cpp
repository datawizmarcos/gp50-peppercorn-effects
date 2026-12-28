// Testes + render de demo do AutoPan.
// g++ -O2 -std=c++17 test_autopan.cpp -o test_autopan && ./test_autopan
#include "AutoPan.h"
#include <cstdio>
#include <cmath>
#include <vector>
#include <cstring>

static int fails = 0;
#define CHECK(c, msg) do { if (!(c)) { std::printf("FALHOU: %s\n", msg); ++fails; } else std::printf("ok: %s\n", msg); } while (0)

static void writeWav(const char* path, const std::vector<float>& L, const std::vector<float>& R, int fs) {
    FILE* f = std::fopen(path, "wb");
    if (!f) return;
    const uint32_t n = (uint32_t)L.size(), dataBytes = n * 2 * 2;
    auto w32 = [&](uint32_t v) { std::fwrite(&v, 4, 1, f); };
    auto w16 = [&](uint16_t v) { std::fwrite(&v, 2, 1, f); };
    std::fwrite("RIFF", 1, 4, f); w32(36 + dataBytes); std::fwrite("WAVEfmt ", 1, 8, f);
    w32(16); w16(1); w16(2); w32(fs); w32(fs * 4); w16(4); w16(16);
    std::fwrite("data", 1, 4, f); w32(dataBytes);
    for (uint32_t i = 0; i < n; ++i) {
        for (float x : {L[i], R[i]}) {
            float c = std::fmax(-1.f, std::fmin(1.f, x));
            int16_t s = (int16_t)std::lrint(c * 32767.f);
            std::fwrite(&s, 2, 1, f);
        }
    }
    std::fclose(f);
}

int main() {
    const float fs = 48000.f;

    // 1) equal-power: gL^2 + gR^2 == 2 em qualquer configuracao
    {
        AutoPan ap; ap.setRate(0.8f); ap.setAmount(1.f); ap.setWaveform(0.6f); ap.init(fs);
        float maxErr = 0.f;
        for (int i = 0; i < 200000; ++i) { float l, r; ap.tick(l, r); maxErr = std::fmax(maxErr, std::fabs(l*l + r*r - 2.f)); }
        CHECK(maxErr < 1e-4f, "equal-power: gL^2+gR^2 = 2 constante");
    }
    // 2) Amount = 0 -> passa intacto (ganho 1 nos dois canais)
    {
        AutoPan ap; ap.setAmount(0.f); ap.setWaveform(1.f); ap.init(fs);
        float maxDev = 0.f;
        for (int i = 0; i < 100000; ++i) { float l, r; ap.tick(l, r); maxDev = std::fmax(maxDev, std::fmax(std::fabs(l-1.f), std::fabs(r-1.f))); }
        CHECK(maxDev < 1e-5f, "Amount=0 => ganho unitario (bypass transparente)");
    }
    // 3) Amount = 1 atinge os extremos (L total / R total)
    {
        AutoPan ap; ap.setAmount(1.f); ap.setWaveform(0.f); ap.setRate(1.f); ap.init(fs);
        float minL = 9, minR = 9;
        for (int i = 0; i < 48000; ++i) { float l, r; ap.tick(l, r); minL = std::fmin(minL, l); minR = std::fmin(minR, r); }
        CHECK(minL < 1e-3f && minR < 1e-3f, "Amount=1 => pan vai de L total a R total");
    }
    // 4) Anti-clique: maior salto de ganho por sample, Waveform=1, em todas as rates
    {
        float worst = 0.f;
        for (float rate : {0.f, 0.25f, 0.5f, 0.75f, 1.f}) {
            AutoPan ap; ap.setRate(rate); ap.setAmount(1.f); ap.setWaveform(1.f); ap.init(fs);
            float pl, pr; ap.tick(pl, pr);
            for (int i = 0; i < 48000 * 25; ++i) {
                float l, r; ap.tick(l, r);
                worst = std::fmax(worst, std::fmax(std::fabs(l - pl), std::fabs(r - pr)));
                pl = l; pr = r;
            }
        }
        // Quadrada dura saltaria sqrt(2) ~ 1.414 num unico sample.
        std::printf("   maior salto de ganho/sample (quadrada, 10 Hz no pior caso): %.5f\n", worst);
        CHECK(worst < 0.02f, "Waveform=1 sem saltos (transicao >= ~3 ms)");
    }
    // 5) Waveform=0 e seno puro: compara com pan teorico
    {
        AutoPan ap; ap.setRate(0.5f); ap.setAmount(1.f); ap.setWaveform(0.f); ap.init(fs);
        const float hz = 0.05f * std::pow(200.f, 0.5f);
        float maxErr = 0.f;
        for (int i = 0; i < 48000; ++i) {
            float l, r; ap.tick(l, r);
            float p = std::sin(6.2831853f * hz * i / fs);
            float expL = 1.41421356f * std::cos((p + 1.f) * 0.78539816f);
            maxErr = std::fmax(maxErr, std::fabs(l - expL));
        }
        CHECK(maxErr < 1e-3f, "Waveform=0 => LFO senoidal");
    }
    // 6) Mudanca brusca de parametro sem degrau
    {
        AutoPan ap; ap.setRate(0.6f); ap.setAmount(1.f); ap.setWaveform(0.f); ap.init(fs);
        float pl, pr; ap.tick(pl, pr); float worst = 0;
        for (int i = 0; i < 96000; ++i) {
            if (i == 20000) { ap.setAmount(0.f); ap.setWaveform(1.f); }
            if (i == 50000) { ap.setAmount(1.f); ap.setRate(1.f); }
            float l, r; ap.tick(l, r);
            worst = std::fmax(worst, std::fmax(std::fabs(l - pl), std::fabs(r - pr)));
            pl = l; pr = r;
        }
        std::printf("   salto max: %.5f\n", worst); CHECK(worst < 0.02f, "mudanca brusca de knobs suavizada (sem zipper)");
    }

    // Demo: ruido rosa-ish mono, 12 s, morph do Waveform de 0 -> 1
    {
        const int n = (int)fs * 12;
        std::vector<float> in(n), L(n), R(n);
        uint32_t seed = 1; float b = 0;
        for (int i = 0; i < n; ++i) {
            seed = seed * 1664525u + 1013904223u;
            float w = ((seed >> 9) * (1.f / 8388608.f)) - 1.f;
            b = 0.97f * b + 0.03f * w;
            in[i] = 2.5f * b;
        }
        AutoPan ap; ap.setRate(0.55f); ap.setAmount(1.f); ap.setWaveform(0.f); ap.init(fs);
        const int blk = 64;
        for (int i = 0; i < n; i += blk) {
            ap.setWaveform((float)i / n);
            int m = std::min(blk, n - i);
            ap.processMono(&in[i], &L[i], &R[i], m);
        }
        writeWav("autopan_demo.wav", L, R, (int)fs);
        std::printf("demo gravado: autopan_demo.wav (Rate ~1.3 Hz, Waveform 0->1 em 12 s)\n");
    }

    std::printf(fails ? "\n%d teste(s) falharam\n" : "\nTodos os testes passaram\n", fails);
    return fails ? 1 : 0;
}
