// The filter types beyond the plain state variable ones: ladder, comb, vowel, phaser and peak, and from 0.11 the gentle
// 6 dB slopes, the morphing pair, the hollow comb, ring and reduce.
// filterMagnitude() is what the window draws, so the picture and the sound come from the same numbers.
#pragma once
#include "Dsp.h"
#include <complex>

namespace tenet {

enum FilterType { ftLp12, ftLp24, ftBp12, ftBp24, ftHp12, ftHp24, ftNotch, ftLadder, ftComb, ftVowel, ftPhaser, ftPeak,
                  ftLp6, ftHp6, ftMorph12, ftMorph24, ftCombNeg, ftRing, ftReduce, kNumFilterTypes };
inline bool isComb(int type) { return type == ftComb || type == ftCombNeg; }
inline bool isMorph(int type) { return type == ftMorph12 || type == ftMorph24; }
inline bool isClocked(int type) { return type == ftRing || type == ftReduce; } // the cutoff is a rate here, not a corner
// Types that Resonance does nothing to.
inline bool usesResonance(int type) { return type != ftLp6 && type != ftHp6 && type != ftReduce; }
// How much low, band and high a morphing filter lets through: low at 0, band in the middle, high at 1.
inline void morphWeights(float m, float& low, float& band, float& high) {
    const float x = std::clamp(m, 0.0f, 1.0f) * 2.0f;
    if (x < 1.0f) { low = 1.0f - x; band = x; high = 0.0f; } else { low = 0.0f; band = 2.0f - x; high = x - 1.0f; }
}
inline float morphDamping(int type, float res) { float q = 0.707f * std::pow(42.0f, res); if (type == ftMorph24) q = std::pow(q, 0.62f); return 1.0f / q; }

// First three formants, dark to bright: U O A E I. The cutoff moves through them.
struct Vowel { float hz[3]; };
inline Vowel vowelAt(float t) {
    static constexpr float f[5][3] = {{300, 870, 2240}, {570, 840, 2410}, {730, 1090, 2440}, {530, 1840, 2480}, {270, 2290, 3010}};
    const float x = std::clamp(t, 0.0f, 1.0f) * 4.0f; const int i = std::min((int) x, 3); const float w = x - (float) i;
    Vowel v; for (int k = 0; k < 3; ++k) v.hz[k] = f[i][k] * std::pow(f[i + 1][k] / f[i][k], w);
    return v;
}
constexpr float kVowelGain[3] = {1.0f, 0.7f, 0.45f};

// What the resonance knob means to each type.
inline float ladderFeedback(float res) { return 3.9f * res; }
inline float combFeedback(float res) { return 0.985f * std::sqrt(std::max(0.0f, res)); }
inline float combLevel(float fb) { return std::pow(1.0f - fb, 0.75f); }
inline float vowelDamping(float res) { return 1.0f / (4.0f * std::pow(6.0f, res)); }
inline float phaserFeedback(float res) { return 0.85f * res; }
inline float phaserLevel(float fb) { return std::sqrt(1.0f - fb); }
inline float peakBoost(float res) { return std::pow(10.0f, res * 24.0f / 20.0f) - 1.0f; }
inline float peakLevel(float boost) { return std::pow(1.0f + boost, -0.35f); }
constexpr float kPeakDamping = 0.5f;
inline float extraAmount(int type, float res) {
    switch (type) {
        case ftLadder: return ladderFeedback(res); case ftComb: case ftCombNeg: return combFeedback(res); case ftVowel: return vowelDamping(res); case ftPhaser: return phaserFeedback(res);
        case ftMorph12: case ftMorph24: return morphDamping(type, res);
        case ftRing: return std::clamp(res, 0.0f, 1.0f); // how much of the sound is turned over
        case ftLp6: case ftHp6: case ftReduce: return 0.0f;
        default: return peakBoost(res);
    }
}

// One channel of state for the types above. The comb's delay line belongs to the engine.
struct ExtraFilter {
    // Worked out from the cutoff (g = tan(pi fc / fs)) and the resonance, once for both channels.
    struct Coefs {
        float k = 0, i = 0, G = 0, solve = 0, a = 0, b = 0, level = 0, a1[3] = {}, a2[3] = {}, a3[3] = {};
        Coefs() = default;
        // knownLevel: the peak's level for this resonance, when the caller already has it
        // more: where a morphing filter sits, 0..1; for Ring and Reduce, cycles per sample
        Coefs(int type, float g, float res, const float* formants = nullptr, const float* knownLevel = nullptr, float more = 0.0f) : k(res) {
            i = 1.0f / (1.0f + g); G = g * i;
            auto svf = [&](int n, float gn, float damping) { a1[n] = 1.0f / (1.0f + gn * (gn + damping)); a2[n] = gn * a1[n]; a3[n] = gn * a2[n]; };
            if (type == ftLadder) { solve = 1.0f / (1.0f + k * G * G * G * G); level = 1.0f + 0.5f * k; }
            else if (type == ftVowel) for (int n = 0; n < 3; ++n) svf(n, formants[n], k);
            else if (type == ftPhaser) { a = 2.0f * G - 1.0f; b = 2.0f * (1.0f - G); solve = 1.0f / (1.0f - k * a * a * a * a * a * a); level = 0.5f * phaserLevel(k); }
            else if (type == ftLp6 || type == ftHp6) {}
            else if (isMorph(type)) { svf(0, g, k); morphWeights(more, a, b, level); }
            else if (type == ftRing) { a = std::cos(2.0f * kPi * more); b = std::sin(2.0f * kPi * more); }
            else if (type == ftReduce) a = std::min(1.0f, more);
            else { svf(0, g, kPeakDamping); level = knownLevel ? *knownLevel : peakLevel(k); }
        }
    };
    float s[6] = {}, ic1[3] = {}, ic2[3] = {};
    void reset() { *this = ExtraFilter(); }

    float ladder(float x, const Coefs& c) { // four one-pole stages, feedback solved without a delay, saturating at the input
        const float S = c.i * (((c.G * s[0] + s[1]) * c.G + s[2]) * c.G + s[3]);
        float y = softClip((x * c.level - c.k * S) * c.solve);
        for (int n = 0; n < 4; ++n) { const float v = (y - s[n]) * c.G; y = v + s[n]; s[n] = y + v; }
        return y;
    }
    float band(float x, const Coefs& c, int n) {
        const float v3 = x - ic2[n], v1 = c.a1[n] * ic1[n] + c.a2[n] * v3, v2 = ic2[n] + c.a2[n] * ic1[n] + c.a3[n] * v3;
        ic1[n] = 2.0f * v1 - ic1[n]; ic2[n] = 2.0f * v2 - ic2[n];
        return v1;
    }
    float vowel(float x, const Coefs& c) {
        return 1.8f * c.k * (kVowelGain[0] * band(x, c, 0) + kVowelGain[1] * band(x, c, 1) + kVowelGain[2] * band(x, c, 2));
    }
    float phaser(float x, const Coefs& c) { // six all-pass stages, feedback solved without a delay
        float S = 0; for (float z : s) S = c.a * S + c.b * z;
        const float a6 = c.a * c.a * c.a * c.a * c.a * c.a, in = x + c.k * softClip((a6 * x + S) * c.solve);
        float y = in;
        for (float& z : s) { const float v = (y - z) * c.G, lp = v + z; z = lp + v; y = 2.0f * lp - y; }
        return c.level * (in + y); // the feedback lifts what lies between the notches and leaves them deep
    }
    float peak(float x, const Coefs& c) { return c.level * (x + c.k * kPeakDamping * band(x, c, 0)); }
    float lp6(float x, const Coefs& c) { const float v = (x - s[0]) * c.G, y = v + s[0]; s[0] = y + v; return y; }
    float hp6(float x, const Coefs& c) { return x - lp6(x, c); }
    float morph(float x, const Coefs& c, int n) { // one state variable stage, with its three outputs mixed
        const float v3 = x - ic2[n], v1 = c.a1[0] * ic1[n] + c.a2[0] * v3, v2 = ic2[n] + c.a2[0] * ic1[n] + c.a3[0] * v3;
        ic1[n] = 2.0f * v1 - ic1[n]; ic2[n] = 2.0f * v2 - ic2[n];
        return c.a * v2 + c.b * v1 + c.level * (x - c.k * v1 - v2);
    }
    float morph12(float x, const Coefs& c) { return morph(x, c, 0); }
    float morph24(float x, const Coefs& c) { return morph(morph(x, c, 0), c, 1); }
    // Multiplies by a sine at the cutoff. The sine is a point going round a circle, nudged back onto it each sample.
    float ring(float x, const Coefs& c) {
        float co = s[0], si = s[1]; if (co == 0.0f && si == 0.0f) co = 1.0f;
        const float nc = co * c.a - si * c.b, ns = si * c.a + co * c.b, fix = 1.5f - 0.5f * (nc * nc + ns * ns);
        s[0] = nc * fix; s[1] = ns * fix;
        return x * (1.0f + c.k * (si - 1.0f));
    }
    // Takes a new sample of the sound only so often, and holds it in between.
    float reduce(float x, const Coefs& c) { s[0] -= c.a; if (s[0] < 0.0f) { s[0] += 1.0f; s[1] = x; } return s[1]; }
};

// Gain in dB at frequency f for a small signal. fc is the cutoff in Hz and cutoffNorm the same as 0..1.
inline float filterMagnitude(int type, float f, float fc, float cutoffNorm, float res, float morph = 0.0f) {
    using C = std::complex<float>;
    const C s(0.0f, f / fc); C h;
    const bool two = type == ftLp24 || type == ftBp24 || type == ftHp24;
    float q = 0.707f * std::pow(42.0f, res); if (two) q = std::pow(q, 0.62f);
    const C den = s * s + (1.0f / q) * s + 1.0f;
    const float amt = type >= ftLadder ? extraAmount(type, res) : 0.0f;
    switch (type) {
        case ftLp12: case ftLp24: h = 1.0f / den; break;
        case ftBp12: case ftBp24: h = s / den; break;
        case ftHp12: case ftHp24: h = s * s / den; break;
        case ftNotch: h = (s * s + 1.0f) / den; break;
        case ftLadder: { const C a = (1.0f + s) * (1.0f + s); h = (1.0f + 0.5f * amt) / (a * a + amt); break; }
        case ftComb: h = combLevel(amt) / (1.0f - amt * std::exp(C(0.0f, -2.0f * kPi * f / fc))); break;
        case ftVowel: { const Vowel v = vowelAt(cutoffNorm); h = 0; for (int n = 0; n < 3; ++n) { const C z(0.0f, f / v.hz[n]); h += 1.8f * kVowelGain[n] * amt * z / (z * z + amt * z + 1.0f); } break; }
        case ftPhaser: { const C a = (1.0f - s) / (1.0f + s), a6 = a * a * a * a * a * a; h = 0.5f * phaserLevel(amt) * (1.0f + a6) / (1.0f - amt * a6); break; }
        case ftLp6: h = 1.0f / (1.0f + s); break;
        case ftHp6: h = s / (1.0f + s); break;
        case ftMorph12: case ftMorph24: { float lo, bd, hi; morphWeights(morph, lo, bd, hi); h = (lo + bd * s + hi * s * s) / (s * s + amt * s + 1.0f); break; }
        case ftCombNeg: h = combLevel(amt) / (1.0f + amt * std::exp(C(0.0f, -kPi * f / fc))); break;
        case ftRing: case ftReduce: h = 1.0f; break; // these make new tones; they do not weigh the ones that are there
        default: h = peakLevel(amt) * (1.0f + amt * kPeakDamping * s / (s * s + kPeakDamping * s + 1.0f)); break;
    }
    const float db = 20.0f * std::log10(std::abs(h) + 1e-6f);
    return two || type == ftMorph24 ? 2.0f * db : db;
}

} // namespace tenet
