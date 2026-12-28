// AutoPan Stereo
// ---------------------------------------------------------------------------
// Parametros (todos normalizados 0..1, como num knob):
//   Rate     : velocidade do LFO, 0.05 Hz .. 10 Hz (curva exponencial)
//   Amount   : profundidade do pan, 0 = parado no centro, 1 = vai de L total a R total
//   Waveform : morph continuo, 0 = seno, 1 = quadrada (bordas suavizadas)
//
// Detalhes:
//  - Lei de pan equal-power (cos/sin). No centro o ganho e 1.0 em cada canal,
//    entao com Amount = 0 o sinal passa intacto. gL^2 + gR^2 = 2 sempre.
//  - Morph seno->quadrada via tanh(k*sin)/tanh(k). k pequeno = seno, k grande =
//    quadrada. k e limitado pela Rate para que a transicao nunca dure menos que
//    kMinEdgeSec (evita clique mesmo em Waveform = 1).
//  - Todos os parametros passam por smoothing de um polo (sem "zipper noise").
//  - Sem alocacao, sem dependencias: so <cmath>. Seguro para tempo real.
// ---------------------------------------------------------------------------
#pragma once
#include <cmath>
#include <cstdint>

class AutoPan {
public:
    // Faixas e constantes
    static constexpr float kRateMinHz  = 0.05f;
    static constexpr float kRateMaxHz  = 10.0f;
    static constexpr float kMaxSharp   = 60.0f;   // k maximo (quadrada "pura")
    static constexpr float kMinEdgeSec = 0.003f;  // transicao minima ~3 ms
    static constexpr float kSmoothSec  = 0.020f;  // smoothing dos parametros

    void init(float sampleRate) {
        fs_ = sampleRate > 0.f ? sampleRate : 48000.f;
        smoothCoef_ = 1.f - std::exp(-1.f / (kSmoothSec * fs_));
        phase_ = 0.f;
        rateHz_ = targetRateHz_;
        amount_ = targetAmount_;
        sharp_  = targetSharp_;
    }

    void reset() { phase_ = 0.f; }

    // --- Parametros normalizados 0..1 ---------------------------------------
    void setRate(float v)     { rateNorm_ = clamp01(v); targetRateHz_ = rateFromNorm(rateNorm_); updateSharpTarget(); }
    void setAmount(float v)   { targetAmount_ = clamp01(v); }
    void setWaveform(float v) { waveNorm_ = clamp01(v); updateSharpTarget(); }

    // Rate direta em Hz (ex.: para tempo-sync externo)
    void setRateHz(float hz) {
        targetRateHz_ = std::fmin(std::fmax(hz, kRateMinHz), kRateMaxHz);
        updateSharpTarget();
    }

    // --- Processamento --------------------------------------------------------
    // Estereo, in-place permitido (inL == outL etc.)
    void process(const float* inL, const float* inR, float* outL, float* outR, int n) {
        for (int i = 0; i < n; ++i) {
            float gL, gR;
            tick(gL, gR);
            outL[i] = inL[i] * gL;
            outR[i] = inR[i] * gR;
        }
    }

    // Mono -> estereo
    void processMono(const float* in, float* outL, float* outR, int n) {
        for (int i = 0; i < n; ++i) {
            float gL, gR;
            tick(gL, gR);
            const float x = in[i];
            outL[i] = x * gL;
            outR[i] = x * gR;
        }
    }

    // Exposto para testes: calcula ganhos do proximo sample.
    void tick(float& gL, float& gR) {
        // smoothing
        rateHz_ += smoothCoef_ * (targetRateHz_ - rateHz_);
        amount_ += smoothCoef_ * (targetAmount_ - amount_);
        sharp_  += smoothCoef_ * (targetSharp_  - sharp_);

        // LFO
        const float s = std::sin(kTwoPi * phase_);
        const float lfo = shape(s, sharp_);           // -1..1
        phase_ += rateHz_ / fs_;
        if (phase_ >= 1.f) phase_ -= 1.f;

        // pan equal-power: p em -1..1 -> theta em 0..pi/2
        const float p = amount_ * lfo;
        const float theta = (p + 1.f) * kQuarterPi;
        gL = kSqrt2 * std::cos(theta);
        gR = kSqrt2 * std::sin(theta);
    }

    float lastPhase() const { return phase_; }

private:
    static constexpr float kTwoPi     = 6.28318530717958647692f;
    static constexpr float kQuarterPi = 0.78539816339744830962f;
    static constexpr float kSqrt2     = 1.41421356237309504880f;
    static constexpr float kPi        = 3.14159265358979323846f;

    static float clamp01(float v) { return v < 0.f ? 0.f : (v > 1.f ? 1.f : v); }

    static float rateFromNorm(float v) {
        // exponencial: 0 -> 0.05 Hz, 1 -> 10 Hz
        return kRateMinHz * std::pow(kRateMaxHz / kRateMinHz, v);
    }

    // seno -> quadrada suave. k ~ 0 devolve o proprio seno (normalizado).
    static float shape(float s, float k) {
        if (k < 1e-3f) return s;
        return std::tanh(k * s) / std::tanh(k);
    }

    void updateSharpTarget() {
        // curva do knob: mais resolucao perto do seno
        const float w = waveNorm_ * waveNorm_;
        float k = w * kMaxSharp;
        // Limite anti-clique: meia-largura da transicao ~ 1/(pi*k*rate) segundos.
        // Garante >= kMinEdgeSec.
        const float kMax = 1.f / (kPi * targetRateHz_ * kMinEdgeSec);
        if (k > kMax) k = kMax;
        targetSharp_ = k;
    }

    float fs_ = 48000.f;
    float smoothCoef_ = 0.f;
    float phase_ = 0.f;

    float rateNorm_ = 0.5f, waveNorm_ = 0.f;
    float targetRateHz_ = 0.7071f, targetAmount_ = 1.f, targetSharp_ = 0.f;
    float rateHz_ = 0.7071f, amount_ = 1.f, sharp_ = 0.f;
};
