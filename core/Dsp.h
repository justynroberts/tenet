// Small DSP building blocks shared by the voice and the effects.
#pragma once
#include <cmath>
#include <cstdint>
#include <cstring>
#include <algorithm>
#if defined(__aarch64__) || defined(_M_ARM64)
 #include <arm_neon.h>
 #define TENET_NEON 1
#elif defined(__SSE2__) || defined(_M_X64)
 #include <emmintrin.h>
 #define TENET_SSE 1
#endif

namespace tenet {

constexpr float kPi = 3.14159265358979323846f;

// exact float comparison, spelled so it does not trip -Wfloat-equal
inline bool same(float a, float b) { return !(a < b) && !(a > b); }

inline float midiToHz(float note) { return 440.0f * std::exp2((note - 69.0f) / 12.0f); }
inline float dbToGain(float db) { return std::pow(10.0f, db / 20.0f); }

// Soft clip, close to tanh, cheap enough for per-sample use.
inline float softClip(float x) {
    x = std::clamp(x, -3.0f, 3.0f);
    return x * (27.0f + x * x) / (27.0f + 9.0f * x * x);
}

// a * b + c, rounded the way this build always has: in one step where the processor has one, in two elsewhere.
// Spelled out where it matters, because a compiler left to choose may do either, and not the same from one loop to the next.
#if defined(__aarch64__) || defined(_M_ARM64)
inline float mulAdd(float a, float b, float c) { return std::fma(a, b, c); }
#else
inline float mulAdd(float a, float b, float c) { return a * b + c; }
#endif

// Four floats worked on at once. Each place gets exactly the sum the one-at-a-time code makes: the same operations in the
// same order, and muladd() rounds as mulAdd() does. Only how many are done per instruction differs.
#if TENET_NEON
struct F4 {
    float32x4_t v;
    static F4 load(const float* p) { return {vld1q_f32(p)}; }
    static F4 all(float x) { return {vdupq_n_f32(x)}; }
    void store(float* p) const { vst1q_f32(p, v); }
    friend F4 operator+(F4 a, F4 b) { return {vaddq_f32(a.v, b.v)}; }
    friend F4 operator-(F4 a, F4 b) { return {vsubq_f32(a.v, b.v)}; }
    friend F4 operator*(F4 a, F4 b) { return {vmulq_f32(a.v, b.v)}; }
    friend F4 operator/(F4 a, F4 b) { return {vdivq_f32(a.v, b.v)}; }
    static F4 muladd(F4 a, F4 b, F4 c) { return {vfmaq_f32(c.v, a.v, b.v)}; } // a * b + c
    static F4 mulsub(F4 a, F4 b, F4 c) { return {vfmaq_f32(vnegq_f32(c.v), a.v, b.v)}; } // a * b - c
    static F4 submul(F4 c, F4 a, F4 b) { return {vfmsq_f32(c.v, a.v, b.v)}; } // c - a * b
    // Four rows of four become four columns: a ends up with the first float of each, b the second, and so on.
    static void transpose(F4& a, F4& b, F4& c, F4& d) {
        const float32x4_t t0 = vtrn1q_f32(a.v, b.v), t1 = vtrn2q_f32(a.v, b.v), t2 = vtrn1q_f32(c.v, d.v), t3 = vtrn2q_f32(c.v, d.v);
        a.v = vreinterpretq_f32_f64(vtrn1q_f64(vreinterpretq_f64_f32(t0), vreinterpretq_f64_f32(t2)));
        b.v = vreinterpretq_f32_f64(vtrn1q_f64(vreinterpretq_f64_f32(t1), vreinterpretq_f64_f32(t3)));
        c.v = vreinterpretq_f32_f64(vtrn2q_f64(vreinterpretq_f64_f32(t0), vreinterpretq_f64_f32(t2)));
        d.v = vreinterpretq_f32_f64(vtrn2q_f64(vreinterpretq_f64_f32(t1), vreinterpretq_f64_f32(t3)));
    }
};
#elif TENET_SSE
struct F4 {
    __m128 v;
    static F4 load(const float* p) { return {_mm_loadu_ps(p)}; }
    static F4 all(float x) { return {_mm_set1_ps(x)}; }
    void store(float* p) const { _mm_storeu_ps(p, v); }
    friend F4 operator+(F4 a, F4 b) { return {_mm_add_ps(a.v, b.v)}; }
    friend F4 operator-(F4 a, F4 b) { return {_mm_sub_ps(a.v, b.v)}; }
    friend F4 operator*(F4 a, F4 b) { return {_mm_mul_ps(a.v, b.v)}; }
    friend F4 operator/(F4 a, F4 b) { return {_mm_div_ps(a.v, b.v)}; }
    static F4 muladd(F4 a, F4 b, F4 c) { return {_mm_add_ps(_mm_mul_ps(a.v, b.v), c.v)}; }
    static F4 mulsub(F4 a, F4 b, F4 c) { return {_mm_sub_ps(_mm_mul_ps(a.v, b.v), c.v)}; }
    static F4 submul(F4 c, F4 a, F4 b) { return {_mm_sub_ps(c.v, _mm_mul_ps(a.v, b.v))}; }
    static void transpose(F4& a, F4& b, F4& c, F4& d) { _MM_TRANSPOSE4_PS(a.v, b.v, c.v, d.v); }
};
#else
struct F4 {
    float v[4];
    static F4 load(const float* p) { return {{p[0], p[1], p[2], p[3]}}; }
    static F4 all(float x) { return {{x, x, x, x}}; }
    void store(float* p) const { for (int i = 0; i < 4; ++i) p[i] = v[i]; }
    friend F4 operator+(F4 a, F4 b) { for (int i = 0; i < 4; ++i) a.v[i] = a.v[i] + b.v[i]; return a; }
    friend F4 operator-(F4 a, F4 b) { for (int i = 0; i < 4; ++i) a.v[i] = a.v[i] - b.v[i]; return a; }
    friend F4 operator*(F4 a, F4 b) { for (int i = 0; i < 4; ++i) a.v[i] = a.v[i] * b.v[i]; return a; }
    friend F4 operator/(F4 a, F4 b) { for (int i = 0; i < 4; ++i) a.v[i] = a.v[i] / b.v[i]; return a; }
    static F4 muladd(F4 a, F4 b, F4 c) { for (int i = 0; i < 4; ++i) a.v[i] = mulAdd(a.v[i], b.v[i], c.v[i]); return a; }
    static F4 mulsub(F4 a, F4 b, F4 c) { for (int i = 0; i < 4; ++i) a.v[i] = mulAdd(a.v[i], b.v[i], -c.v[i]); return a; }
    static F4 submul(F4 c, F4 a, F4 b) { for (int i = 0; i < 4; ++i) c.v[i] = mulAdd(-a.v[i], b.v[i], c.v[i]); return c; }
    static void transpose(F4& a, F4& b, F4& c, F4& d) { for (int i = 0; i < 4; ++i) for (int j = i + 1; j < 4; ++j) { F4* r[4] = {&a, &b, &c, &d}; std::swap(r[i]->v[j], r[j]->v[i]); } }
};
#endif

// The last answer of a costly sum, kept for as long as the question is the same bit for bit. The answer is then
// exactly what working it out again would give, and most settings sit still from one block to the next.
// The sum must depend on nothing but the one or two numbers asked with.
template <class Out = float> struct Memo {
    uint32_t a = 0, b = 0; bool set = false; Out out{};
    static uint32_t bits(float x) { uint32_t u; std::memcpy(&u, &x, 4); return u; }
    bool has(float x, float y = 0.0f) const { return set && bits(x) == a && bits(y) == b; }
    template <class F> const Out& operator()(float x, F&& sum) { return (*this)(x, 0.0f, sum); }
    template <class F> const Out& operator()(float x, float y, F&& sum) { if (!has(x, y)) { a = bits(x); b = bits(y); out = sum(); set = true; } return out; }
};

struct Rng {
    uint32_t s = 0x9E3779B9u;
    uint32_t next() { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return s; }
    float uni() { return (float) (next() >> 8) * (1.0f / 16777216.0f); }      // 0..1
    float bi() { return uni() * 2.0f - 1.0f; }                                 // -1..1
};

// Stateless hash to -1..1, used for sample-and-hold LFO steps.
inline float hashBipolar(uint32_t x) {
    x ^= x >> 16; x *= 0x7feb352du; x ^= x >> 15; x *= 0x846ca68bu; x ^= x >> 16;
    return (float) (x >> 8) * (2.0f / 16777216.0f) - 1.0f;
}

// ADSR with exponential segments. Attack reaches 1.0 in exactly `a` seconds;
// decay and release cover 99% of their distance in `d` and `r` seconds.
// `hold` keeps the top for that long; the shortest setting means none. `curve` bends every stage: above zero
// it moves early, below zero late, and those stages last exactly as long as they say. At zero nothing differs.
struct Envelope {
    enum Stage { Idle, Attack, Decay, Sustain, Release, Hold };
    static constexpr float kNoHold = 0.00051f;
    Stage stage = Idle;
    Memo<> stageExp, fallExp; // a stage asks for the same exponential block after block
    float ex(float x) { return stageExp(x, [x] { return std::exp(x); }); }
    float level = 0, held = 0, from = 1, pos = -1; // from: where the release began; pos: how far through a bent stage, -1 when not known
    void gate(bool on) { if (on || stage != Release) pos = -1; if (on) stage = Attack; else if (stage != Idle) { if (stage != Release) from = level; stage = Release; } }
    void reset() { stage = Idle; level = 0; }
    bool active() const { return stage != Idle; }
    // A bent stage falls from 1 to 0 along an exponential of strength k: 0 is a straight line, below it bulges.
    // It is timed by how far through the stage it is, not by the level, so the longest ones still end when they should.
    float fall(float x, float dt, float time, float k) {
        if (std::abs(k) < 0.05f) k = 0.05f;
        const float e = fallExp(-k, [k] { return std::exp(-k); });
        if (pos < 0.0f) pos = std::max(0.0f, -std::log(std::clamp(x, 0.0f, 1.0f) * (1.0f - e) + e) / k); // joins the curve at the present level
        pos += dt / time;
        return pos >= 1.0f ? 0.0f : (std::exp(-k * pos) - e) / (1.0f - e);
    }
    float advance(float dt, float a, float d, float s, float r, float hold = 0, float curve = 0) {
        const bool bent = !same(curve, 0.0f);
        if (!bent) pos = -1;
        const float k = 4.6f + curve * (curve > 0 ? 7.4f : 9.2f);
        switch (stage) {
            case Attack:
                if (bent) level = 1.0f - fall(1.0f - level, dt, a, 1.79f + 6.0f * curve);
                else level += (1.2f - level) * (1.0f - ex(-dt * 1.7917595f / a));
                if (level >= 1.0f) { level = 1.0f; held = 0; pos = -1; stage = hold > kNoHold ? Hold : Decay; }
                break;
            case Hold:
                held += dt;
                if (held >= hold) stage = Decay;
                break;
            case Decay:
                if (bent) {
                    const float span = 1.0f - s, x = span > 1e-3f ? (level - s) / span : 0.0f;
                    if (x <= 0.0f) { stage = Sustain; break; }
                    level = s + span * fall(x, dt, d, k);
                    if (level <= s) { level = s; stage = Sustain; }
                    break;
                }
                level += (s - level) * (1.0f - ex(-dt * 4.6051702f / d));
                if (std::abs(level - s) < 1e-4f) { level = s; stage = Sustain; }
                break;
            case Sustain:
                level += (s - level) * (1.0f - ex(-dt * 200.0f));
                break;
            case Release:
                if (bent) {
                    level = from > 1e-4f ? from * fall(level / from, dt, r, k) : 0.0f;
                    if (level <= 0.0f) { level = 0; stage = Idle; }
                    break;
                }
                level -= level * (1.0f - ex(-dt * 4.6051702f / r));
                if (level < 1e-4f) { level = 0; stage = Idle; }
                break;
            case Idle: break;
        }
        return level;
    }
};

// One stage of a topology-preserving state variable filter.
struct Svf {
    float ic1 = 0, ic2 = 0;
    void reset() { ic1 = ic2 = 0; }
    // Returns low, band, high through references; g = tan(pi fc / fs), k = 1/Q.
    inline void tick(float x, float g, float k, float& lp, float& bp, float& hp) {
        const float a1 = 1.0f / (1.0f + g * (g + k)), a2 = g * a1, a3 = g * a2;
        const float v3 = x - ic2, v1 = a1 * ic1 + a2 * v3, v2 = ic2 + a2 * ic1 + a3 * v3;
        ic1 = 2.0f * v1 - ic1; ic2 = 2.0f * v2 - ic2;
        lp = v2; bp = v1; hp = x - k * v1 - v2;
    }
    // The same step with the three factors worked out beforehand, once for every stage and channel that shares g and k.
    struct Coef { float a1, a2, a3; Coef(float g, float k) { a1 = 1.0f / (1.0f + g * (g + k)); a2 = g * a1; a3 = g * a2; } };
    inline void tick(float x, const Coef& c, float k, float& lp, float& bp, float& hp) {
        const float a1 = c.a1, a2 = c.a2, a3 = c.a3;
        const float v3 = x - ic2, v1 = a1 * ic1 + a2 * v3, v2 = ic2 + a2 * ic1 + a3 * v3;
        ic1 = 2.0f * v1 - ic1; ic2 = 2.0f * v2 - ic2;
        lp = v2; bp = v1; hp = x - k * v1 - v2;
    }
};

constexpr int kLfoPoints = 16;
enum LfoShape { lsSine, lsTriangle, lsSawUp, lsSawDown, lsSquare, lsHold, lsSmooth, lsDrawStep, lsDrawLine, lsDrawCurve };
inline bool lfoIsDrawn(int shape) { return shape >= lsDrawStep; }
// When each drawn point comes, 0..1 through the cycle. They start evenly spaced and can be moved.
inline float lfoGridTime(int point) { return (float) point / (float) kLfoPoints; }
// Puts the times in order (a point never comes before the one on its left) and says whether any has been moved.
inline bool lfoTimes(const float* raw, float* out) {
    bool moved = false; float before = 0.0f;
    for (int i = 0; i < kLfoPoints; ++i) { moved = moved || !same(raw[i], lfoGridTime(i)); before = out[i] = std::clamp(raw[i], before, 0.9999f); }
    return moved;
}
// Where a one-shot LFO stops: the end of its cycle, or the last drawn point. times: from lfoTimes(), when a point has been moved.
inline double lfoOncePhase(int shape, double phase, const float* times = nullptr) {
    return std::min(phase, lfoIsDrawn(shape) ? (times ? (double) times[kLfoPoints - 1] : (kLfoPoints - 1) / (double) kLfoPoints) : 0.99999);
}

// points: kLfoPoints levels, -1..1, for the drawn shapes. The last one leads back to the first.
// times: when each comes, from lfoTimes(); leave out while they are evenly spaced.
inline float lfoShape(int shape, double phaseTotal, uint32_t seed, const float* points = nullptr, const float* times = nullptr) {
    const double cyc = std::floor(phaseTotal);
    const float p = (float) (phaseTotal - cyc);
    switch (shape) {
        case 0: return std::sin(2.0f * kPi * p);
        case 1: return p < 0.25f ? 4.0f * p : p < 0.75f ? 2.0f - 4.0f * p : 4.0f * p - 4.0f;
        case 2: return 2.0f * p - 1.0f;
        case 3: return 1.0f - 2.0f * p;
        case 4: return p < 0.5f ? 1.0f : -1.0f;
        case 5: return hashBipolar(seed + (uint32_t) (int64_t) cyc * 2654435761u);
        case lsDrawStep: case lsDrawLine: case lsDrawCurve: {
            if (points == nullptr) return 0.0f;
            int i; float t;
            if (times == nullptr) { const float x = p * (float) kLfoPoints; i = std::min((int) x, kLfoPoints - 1); t = x - (float) i; }
            else { // the last point at or before here; before the first one, the stretch that leads back round to it
                i = kLfoPoints - 1; float q = p + 1.0f;
                for (int n = kLfoPoints - 1; n >= 0; --n) if (times[n] <= p) { i = n; q = p; break; }
                const float from = times[i], to = i < kLfoPoints - 1 ? times[i + 1] : times[0] + 1.0f, width = to - from;
                t = width > 1e-6f ? std::clamp((q - from) / width, 0.0f, 1.0f) : 0.0f;
            }
            const float y0 = points[i], y1 = points[(i + 1) % kLfoPoints];
            if (shape == lsDrawStep) return y0;
            if (shape == lsDrawLine) return y0 + (y1 - y0) * t;
            const float ym = points[(i + kLfoPoints - 1) % kLfoPoints], y2 = points[(i + 2) % kLfoPoints];
            return std::clamp(y0 + 0.5f * t * (y1 - ym + t * (2.0f * ym - 5.0f * y0 + 4.0f * y1 - y2 + t * (3.0f * (y0 - y1) + y2 - ym))), -1.0f, 1.0f);
        }
        default: {
            const float a = hashBipolar(seed + (uint32_t) (int64_t) cyc * 2654435761u);
            const float b = hashBipolar(seed + (uint32_t) ((int64_t) cyc + 1) * 2654435761u);
            const float t = p * p * (3.0f - 2.0f * p);
            return a + (b - a) * t;
        }
    }
}

} // namespace tenet
