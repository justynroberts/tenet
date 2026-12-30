// Bus effects: half-band decimator, chorus, delay, reverb.
#pragma once
#include "Dsp.h"
#include <array>
#include <cstring>
#include <vector>

namespace tenet {

// 2:1 decimator. 97-tap Kaiser-windowed half-band FIR; delay is 48 input samples (24 output samples).
struct Decimator {
    static constexpr int kTaps = 97, kHalf = 48, kLatencyOut = 24;
    float odd[kHalf / 2] = {};  // coefficients at centre offsets 1, 3, ... 47
    // The samples a tap can reach, split into the even and the odd ones: 48 of each from before, then the new ones.
    // Every tap but the centre lands on the other kind from the centre, so each output is a plain run along one array.
    static constexpr int kKeep = kHalf, kBlock = 16;
    float ev[2][kKeep + kBlock] = {}, od[2][kKeep + kBlock] = {};
    Decimator() {
        auto bessel = [](double x) { double s = 1, t = 1; for (int k = 1; k < 40; ++k) { t *= (x / (2.0 * k)) * (x / (2.0 * k)); s += t; } return s; };
        const double beta = 9.0, pi = 3.14159265358979323846;
        for (int j = 0; j < kHalf / 2; ++j) {
            const int m = 2 * j + 1;
            const double r = m / (double) kHalf, win = bessel(beta * std::sqrt(std::max(0.0, 1.0 - r * r))) / bessel(beta);
            odd[j] = (float) (std::sin(pi * m / 2.0) / (pi * m) * win);
        }
        // normalise DC gain to exactly 1: 0.5 (centre) + 2 * sum(odd) = 1
        double s = 0; for (float c : odd) s += c;
        const float fix = (float) (0.25 / s);
        for (float& c : odd) c *= fix;
    }
    void reset() { for (auto& c : ev) for (float& x : c) x = 0; for (auto& c : od) for (float& x : c) x = 0; }
    // in: 2n samples per channel, out: n samples per channel
    void process(const float* inL, const float* inR, float* outL, float* outR, int n) {
        for (int done = 0; done < n; done += kBlock) {
            const int m = std::min(kBlock, n - done);
            for (int c = 0; c < 2; ++c) {
                const float* in = (c == 0 ? inL : inR) + 2 * done; float* out = (c == 0 ? outL : outR) + done;
                float* e = ev[c]; float* o = od[c];
                for (int i = 0; i < m; ++i) { e[kKeep + i] = in[2 * i]; o[kKeep + i] = in[2 * i + 1]; }
                // The taps are added in the same order as ever for each output; the outputs do not wait for one another.
                // Always a whole block: outputs past m are worked out from stale samples and thrown away.
                float acc[kBlock];
                for (int i = 0; i < kBlock; i += 4) {
                    float s0 = 0.5f * o[i + kHalf / 2], s1 = 0.5f * o[i + 1 + kHalf / 2], s2 = 0.5f * o[i + 2 + kHalf / 2], s3 = 0.5f * o[i + 3 + kHalf / 2];
                    for (int j = 0; j < kHalf / 2; ++j) {
                        const float k = odd[j]; const float* a = e + i + kHalf / 2 - j; const float* b = e + i + kHalf / 2 + 1 + j;
                        s0 = mulAdd(k, a[0] + b[0], s0); s1 = mulAdd(k, a[1] + b[1], s1); s2 = mulAdd(k, a[2] + b[2], s2); s3 = mulAdd(k, a[3] + b[3], s3);
                    }
                    acc[i] = s0; acc[i + 1] = s1; acc[i + 2] = s2; acc[i + 3] = s3;
                }
                for (int i = 0; i < m; ++i) out[i] = acc[i];
                if (m == kBlock) for (int i = 0; i < kKeep; ++i) { e[i] = e[i + kBlock]; o[i] = o[i + kBlock]; } // the usual case, without a call
                else { std::memmove(e, e + m, sizeof(float) * kKeep); std::memmove(o, o + m, sizeof(float) * kKeep); }
            }
        }
    }
};

struct DelayLine {
    std::vector<float> b;
    uint32_t mask = 0, w = 0;
    void resize(int minSize) { uint32_t n = 1; while (n < (uint32_t) minSize) n <<= 1; b.assign((size_t) n, 0.0f); mask = n - 1; w = 0; }
    void clear() { std::fill(b.begin(), b.end(), 0.0f); }
    inline void push(float x) { b[(size_t) (w & mask)] = x; ++w; }
    inline float tap(float delay) const { // delay in samples behind the most recent push, >= 1
        const uint32_t d = (uint32_t) delay; const float f = delay - (float) d;
        const uint32_t i = w - 1u - d;
        return b[(size_t) (i & mask)] * (1.0f - f) + b[(size_t) ((i - 1u) & mask)] * f;
    }
    inline float tapInt(int delay) const { return b[(size_t) ((w - 1u - (uint32_t) delay) & mask)]; }
};

enum DistType { dtSoft, dtHard, dtFold, dtSine, dtCrush };
// Distortion on the oversampled bus. Soft is the first one Tenet had, and is still done in the engine.
struct Distortion {
    float held[2] = {}; int count = 0; Memo<> gridOf;
    void reset() { held[0] = held[1] = 0; count = 0; }
    void process(float* l, float* r, int n, int type, float drive, float mix) {
        const float pre = 1.0f + drive * drive * (type == dtHard ? 24.0f : 14.0f), post = 1.0f / std::sqrt(pre);
        const float gridArg = -7.0f + 5.0f * drive, grid = gridOf(gridArg, [gridArg] { return std::exp2(gridArg); }), perStep = 1.0f / grid; const int hold = 1 + (int) (drive * drive * 24.0f);
        auto shape = [&](float x) {
            const float t = x * pre;
            if (type == dtHard) return std::clamp(t, -1.0f, 1.0f) * post;
            if (type == dtSine) return std::sin(t) * post;
            const float u = 0.25f * t + 0.25f; return (4.0f * std::abs(u - std::round(u)) - 1.0f) * post; // turns back at the ceiling
        };
        for (int i = 0; i < n; ++i) {
            float wl, wr;
            if (type == dtCrush) {
                if (--count <= 0) { count = hold; held[0] = std::round(l[i] * perStep) * grid; held[1] = std::round(r[i] * perStep) * grid; }
                wl = held[0]; wr = held[1];
            } else { wl = shape(l[i]); wr = shape(r[i]); }
            l[i] += mix * (wl - l[i]); r[i] += mix * (wr - r[i]);
        }
    }
};

// Three bands, each pulled down when loud and lifted when quiet. At zero it is out of the path altogether.
struct Squash {
    static constexpr float kLowHz = 120.0f, kHighHz = 2500.0f;
    struct Channel { Svf lowLp[2], lowHp[2], midLp[2], midHp[2], align; };
    Channel ch[2];
    float env[3] = {}, gain[3] = {1, 1, 1}, sr = 48000, amt = 0, wet = 0;
    Memo<> easeOf; Memo<std::array<float, 4>> fixed;
    void prepare(float sampleRate) { *this = Squash(); sr = sampleRate; }
    static float target(float db) { // dB of gain for a band at this level
        if (db > -20.0f) return (-20.0f - db) * 0.7f;
        if (db < -32.0f) return std::min(18.0f, (-32.0f - db) * 0.6f) * std::clamp((db + 90.0f) / 25.0f, 0.0f, 1.0f); // silence stays silent
        return 0.0f;
    }
    void process(float* l, float* r, int n, float amount) {
        const bool on = amount > 0.0f;
        if (!on && wet <= 0.0f) return;
        if (wet <= 0.0f) { const float s = sr; prepare(s); }
        const float dt = (float) n / sr;
        const float easeArg = -dt / 0.02f;
        amt += (amount - amt) * (1.0f - easeOf(easeArg, [easeArg] { return std::exp(easeArg); }));
        const float rate = sr; // these four depend on the sample rate alone
        const auto& fx = fixed(rate, [rate] { return std::array<float, 4>{std::tan(kPi * kLowHz / rate), std::tan(kPi * std::min(kHighHz, rate * 0.45f) / rate), 1.0f - std::exp(-1.0f / (0.002f * rate)), 1.0f - std::exp(-1.0f / (0.12f * rate))}; });
        const float g1 = fx[0], g2 = fx[1], k = 1.41421356f;
        const float up = fx[2], down = fx[3], wetStep = (on ? 1.0f : -1.0f) / (0.01f * sr);
        float next[3];
        for (int b = 0; b < 3; ++b) next[b] = dbToGain(amt * (target(20.0f * std::log10(env[b] + 1e-7f)) + 4.0f));
        float g[3], dg[3]; for (int b = 0; b < 3; ++b) { g[b] = gain[b]; dg[b] = (next[b] - gain[b]) / (float) n; }
        // The running values are copied out for the block, so they sit in registers and not in memory.
        Channel chan[2] = {ch[0], ch[1]}; float lvl[3] = {env[0], env[1], env[2]}, mixed = wet;
        for (int i = 0; i < n; ++i) {
            float peak[3] = {}, out[2];
            for (int b = 0; b < 3; ++b) g[b] += dg[b];
            for (int c = 0; c < 2; ++c) {
                Channel& s = chan[c]; const float x = (c == 0 ? l : r)[i] + 1e-20f; float lp, bp, hp, low = x, rest = x, high;
                for (auto& f : s.lowLp) { f.tick(low, g1, k, lp, bp, hp); low = lp; }
                for (auto& f : s.lowHp) { f.tick(rest, g1, k, lp, bp, hp); rest = hp; }
                s.align.tick(low, g2, k, lp, bp, hp); low = lp - k * bp + hp; // turns with the upper split, so the bands add up flat
                float mid = rest; high = rest;
                for (auto& f : s.midLp) { f.tick(mid, g2, k, lp, bp, hp); mid = lp; }
                for (auto& f : s.midHp) { f.tick(high, g2, k, lp, bp, hp); high = hp; }
                peak[0] = std::max(peak[0], std::abs(low)); peak[1] = std::max(peak[1], std::abs(mid)); peak[2] = std::max(peak[2], std::abs(high));
                out[c] = low * g[0] + mid * g[1] + high * g[2];
            }
            for (int b = 0; b < 3; ++b) lvl[b] += (peak[b] - lvl[b]) * (peak[b] > lvl[b] ? up : down);
            mixed = std::clamp(mixed + wetStep, 0.0f, 1.0f);
            l[i] += mixed * (out[0] - l[i]); r[i] += mixed * (out[1] - r[i]);
        }
        ch[0] = chan[0]; ch[1] = chan[1]; for (int b = 0; b < 3; ++b) env[b] = lvl[b]; wet = mixed;
        for (int b = 0; b < 3; ++b) gain[b] = next[b];
    }
};

// Low and high shelves on the output.
struct Tone {
    float lp[2][2] = {}, low = 0, high = 0, sr = 48000;
    Memo<> lowOf, highOf; Memo<std::array<float, 3>> fixed;
    void prepare(float sampleRate) { *this = Tone(); sr = sampleRate; }
    void process(float* l, float* r, int n, float lowDb, float highDb) {
        const float lowT = lowOf(lowDb, [lowDb] { return dbToGain(lowDb); }) - 1.0f, highT = highOf(highDb, [highDb] { return dbToGain(highDb); }) - 1.0f;
        if (same(lowDb, 0.0f) && same(highDb, 0.0f) && std::abs(low) < 1e-5f && std::abs(high) < 1e-5f) { low = high = 0; return; }
        const float rate = sr;
        const auto& fx = fixed(rate, [rate] { return std::array<float, 3>{1.0f - std::exp(-1.0f / (0.01f * rate)), 1.0f - std::exp(-2 * kPi * 180.0f / rate), 1.0f - std::exp(-2 * kPi * std::min(4000.0f, rate * 0.3f) / rate)}; });
        const float s = fx[0], c1 = fx[1], c2 = fx[2];
        float lo = low, hi = high, st[2][2] = {{lp[0][0], lp[0][1]}, {lp[1][0], lp[1][1]}}; // in registers for the block
        for (int i = 0; i < n; ++i) {
            lo += (lowT - lo) * s; hi += (highT - hi) * s;
            for (int c = 0; c < 2; ++c) {
                float x = (c == 0 ? l : r)[i];
                st[c][0] += c1 * (x - st[c][0]) + 1e-20f; st[c][1] += c2 * (x - st[c][1]) + 1e-20f;
                x += lo * st[c][0] + hi * (x - st[c][1]);
                (c == 0 ? l : r)[i] = x;
            }
        }
        low = lo; high = hi; for (int c = 0; c < 2; ++c) for (int b = 0; b < 2; ++b) lp[c][b] = st[c][b];
    }
};

struct Chorus {
    DelayLine dl[2];
    float phase = 0, sr = 48000;
    void prepare(float sampleRate) { sr = sampleRate; for (auto& d : dl) d.resize((int) (sr * 0.05f)); phase = 0; }
    void process(float* l, float* r, int n, float rateHz, float depth, float mix) {
        const float inc = rateHz / sr, base1 = 0.007f * sr, base2 = 0.012f * sr, dep = depth * 0.004f * sr;
        for (int i = 0; i < n; ++i) {
            dl[0].push(l[i]); dl[1].push(r[i]);
            const float a = std::sin(2 * kPi * phase), b = std::sin(2 * kPi * (phase + 0.25f)), c = std::sin(2 * kPi * (phase + 0.5f)), d = std::sin(2 * kPi * (phase + 0.75f));
            const float wl = 0.5f * (dl[0].tap(base1 + dep * a) + dl[0].tap(base2 + dep * c));
            const float wr = 0.5f * (dl[1].tap(base1 + dep * b) + dl[1].tap(base2 + dep * d));
            l[i] += mix * (wl - 0.5f * l[i]);
            r[i] += mix * (wr - 0.5f * r[i]);
            phase += inc; if (phase >= 1.0f) phase -= 1.0f;
        }
    }
};

struct StereoDelay {
    DelayLine dl[2];
    float sr = 48000, cur = 0, lp[2] = {}; Memo<> coefOf;
    void prepare(float sampleRate) { sr = sampleRate; for (auto& d : dl) d.resize((int) (sr * 8.2f)); cur = 0; lp[0] = lp[1] = 0; }
    void process(float* l, float* r, int n, float timeSec, float feedback, bool ping, float tone, float mix) {
        const float target = std::clamp(timeSec * sr, 8.0f, sr * 8.0f);
        if (cur <= 0) cur = target;
        const float rate = sr, coef = coefOf(tone, rate, [tone, rate] { return 1.0f - std::exp(-2 * kPi * (300.0f * std::pow(60.0f, tone)) / rate); });
        float at = cur, st[2] = {lp[0], lp[1]}; // in registers for the block
        for (int i = 0; i < n; ++i) {
            at += (target - at) * 0.0005f; // slewed time change glides like tape
            const float dL = dl[0].tap(at), dR = dl[1].tap(at);
            st[0] += coef * (dL - st[0]); st[1] += coef * (dR - st[1]);
            if (ping) {
                dl[0].push(0.5f * (l[i] + r[i]) + feedback * st[1] + 1e-20f);
                dl[1].push(feedback * st[0]);
            } else {
                dl[0].push(l[i] + feedback * st[0] + 1e-20f);
                dl[1].push(r[i] + feedback * st[1] + 1e-20f);
            }
            l[i] += mix * dL; r[i] += mix * dR;
        }
        cur = at; lp[0] = st[0]; lp[1] = st[1];
    }
};

// 8-line feedback delay network with a Householder mixing matrix.
struct Reverb {
    static constexpr int kLines = 8;
    DelayLine line[kLines], ap[4];
    float damp[kLines] = {}, gain[kLines] = {}, sr = 48000;
    int len[kLines] = {}, apLen[4] = {};
    float lastSize = -1; Memo<> dampOf;
    void prepare(float sampleRate) {
        sr = sampleRate;
        const float ms[kLines] = {29.7f, 37.1f, 41.1f, 43.7f, 53.3f, 59.3f, 67.1f, 73.9f};
        const float apMs[4] = {4.7f, 7.3f, 5.9f, 8.3f};
        for (int i = 0; i < kLines; ++i) { len[i] = (int) (ms[i] * 0.001f * sr) | 1; line[i].resize(len[i] + 4); damp[i] = 0; }
        for (int i = 0; i < 4; ++i) { apLen[i] = (int) (apMs[i] * 0.001f * sr) | 1; ap[i].resize(apLen[i] + 4); }
        lastSize = -1;
    }
    void process(float* l, float* r, int n, float size, float damping, float mix) {
        if (!same(size, lastSize)) {
            const float t60 = 0.3f * std::pow(40.0f, size);
            for (int i = 0; i < kLines; ++i) gain[i] = std::pow(10.0f, -3.0f * (float) len[i] / (sr * t60));
            lastSize = size;
        }
        const float rate = sr, dc = dampOf(damping, rate, [damping, rate] { return 1.0f - std::exp(-2 * kPi * (16000.0f * std::pow(0.06f, damping)) / rate); });
        float dmp[kLines], gn[kLines]; // in registers for the block
        for (int k = 0; k < kLines; ++k) { dmp[k] = damp[k]; gn[k] = gain[k]; }
        for (int i = 0; i < n; ++i) {
            float inL = l[i], inR = r[i];
            for (int a = 0; a < 2; ++a) { // two series allpass diffusers per side
                float d = ap[a].tapInt(apLen[a] - 1); float v = inL + 0.6f * d; ap[a].push(v); inL = d - 0.6f * v;
                d = ap[a + 2].tapInt(apLen[a + 2] - 1); v = inR + 0.6f * d; ap[a + 2].push(v); inR = d - 0.6f * v;
            }
            float out[kLines], sum = 0;
            for (int k = 0; k < kLines; ++k) {
                const float y = line[k].tapInt(len[k] - 1);
                dmp[k] += dc * (y - dmp[k]);
                out[k] = dmp[k] * gn[k]; sum += out[k];
            }
            sum *= 2.0f / kLines;
            for (int k = 0; k < kLines; ++k) line[k].push((k & 1 ? inR : inL) * 0.5f + out[k] - sum + 1e-20f);
            const float wl = out[0] - out[2] + out[4] - out[6], wr = out[1] - out[3] + out[5] - out[7];
            l[i] += mix * (0.6f * wl - 0.35f * l[i]);
            r[i] += mix * (0.6f * wr - 0.35f * r[i]);
        }
        for (int k = 0; k < kLines; ++k) damp[k] = dmp[k];
    }
};

} // namespace tenet
