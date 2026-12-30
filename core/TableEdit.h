// Editing a wavetable: the frames as plain samples, and the things the editor page can do to them.
// No JUCE here, so the tests can run it. The window keeps one of these and hands the result to buildWavetable().
#pragma once
#include "Wavetable.h"

namespace tenet {

struct TableEdit {
    static constexpr int N = Wavetable::kFrameSize;
    static constexpr int kBars = 64;         // harmonics the editor shows and sets
    static constexpr float kFloorDb = -60.0f; // the bottom of a harmonic bar; below it a harmonic is off
    enum Shape { Sine, Triangle, Saw, Square, kNumShapes };

    std::vector<float> frames; // count * N samples, one cycle per frame
    int count = 1;

    TableEdit() : frames((size_t) N, 0.0f) { shape(0, Sine); }
    // The full-bandwidth frames of a table that is already playing.
    explicit TableEdit(const Wavetable& t) : frames((size_t) t.numFrames * (size_t) N), count(t.numFrames) {
        for (int f = 0; f < count; ++f) std::copy(t.frame(0, f), t.frame(0, f) + N, frame(f));
    }
    float* frame(int f) { return frames.data() + (size_t) f * (size_t) N; }
    const float* frame(int f) const { return frames.data() + (size_t) f * (size_t) N; }
    bool has(int f) const { return f >= 0 && f < count; }

    // A straight stroke of the pen from (x0, y0) to (x1, y1): x is 0..1 through the cycle, y is -1..1.
    void draw(int f, float x0, float y0, float x1, float y1) {
        if (!has(f)) return;
        if (x1 < x0) { std::swap(x0, x1); std::swap(y0, y1); }
        const int a = std::clamp((int) std::floor(x0 * (float) N), 0, N - 1), b = std::clamp((int) std::floor(x1 * (float) N), 0, N - 1);
        float* s = frame(f);
        for (int i = a; i <= b; ++i) s[i] = std::clamp(b > a ? y0 + (y1 - y0) * (float) (i - a) / (float) (b - a) : y1, -1.0f, 1.0f);
    }

    void shape(int f, int which) {
        if (!has(f)) return;
        float* s = frame(f);
        for (int i = 0; i < N; ++i) {
            const float p = ((float) i + 0.5f) / (float) N;
            s[i] = which == Sine ? std::sin(2.0f * kPi * p) : which == Triangle ? (p < 0.25f ? 4.0f * p : p < 0.75f ? 2.0f - 4.0f * p : 4.0f * p - 4.0f)
                 : which == Saw ? 1.0f - 2.0f * p : (p < 0.5f ? 1.0f : -1.0f);
        }
    }
    void invert(int f) { if (has(f)) for (int i = 0; i < N; ++i) frame(f)[i] = -frame(f)[i]; }
    void reverse(int f) { if (has(f)) std::reverse(frame(f), frame(f) + N); }
    // Takes the edge off: each harmonic is turned down a little more than the one below it.
    void smooth(int f) {
        if (!has(f)) return;
        auto s = spectrum(f);
        for (int k = 1; k < N / 2; ++k) { const double g = 1.0 / (1.0 + (double) k * (double) k / (48.0 * 48.0)); s[(size_t) k] *= g; s[(size_t) (N - k)] *= g; }
        put(f, s);
    }
    // Brings the loudest point of the frame to full scale.
    void normalise(int f) {
        if (!has(f)) return;
        float peak = 0; for (int i = 0; i < N; ++i) peak = std::max(peak, std::abs(frame(f)[i]));
        if (peak > 1e-6f) for (int i = 0; i < N; ++i) frame(f)[i] /= peak;
    }

    // How strong harmonics 1..n are, where 1 is a full-scale sine. out[0] is harmonic 1.
    void harmonics(int f, float* out, int n = kBars) const {
        if (!has(f)) { std::fill(out, out + n, 0.0f); return; }
        const auto s = spectrum(f);
        for (int k = 1; k <= n; ++k) out[k - 1] = k < N / 2 ? (float) (std::abs(s[(size_t) k]) * 2.0 / (double) N) : 0.0f;
    }
    // Sets one harmonic's strength and leaves where it sits in the cycle alone. One that was silent comes in as a sine.
    void setHarmonic(int f, int harmonic, float amp) {
        if (!has(f) || harmonic < 1 || harmonic >= N / 2) return;
        auto s = spectrum(f);
        const size_t k = (size_t) harmonic; const double was = std::abs(s[k]), want = (double) std::max(0.0f, amp) * 0.5 * (double) N;
        s[k] = was > 1e-4 * 0.5 * (double) N ? s[k] * (want / was) : std::complex<double>(0.0, -want); // under -80 dB there is no phase worth keeping
        s[(size_t) N - k] = std::conj(s[k]);
        put(f, s);
    }
    // A bar's height, 0..1, for a strength and back again. The bottom of the bar is silence.
    static float barFor(float amp) { return amp <= 0.0f ? 0.0f : std::clamp(1.0f - 20.0f * std::log10(amp) / kFloorDb, 0.0f, 1.0f); }
    static float ampFor(float bar) { return bar <= 0.0f ? 0.0f : std::pow(10.0f, (1.0f - std::min(bar, 1.0f)) * kFloorDb / 20.0f); }

    // A copy of frame f placed after it. Gives the new frame's number, or -1 when the table is full.
    int addFrame(int f) {
        if (!has(f) || count >= Wavetable::kMaxFrames) return -1;
        const std::vector<float> copy(frame(f), frame(f) + N);
        frames.insert(frames.begin() + (std::ptrdiff_t) (f + 1) * N, copy.begin(), copy.end());
        ++count; return f + 1;
    }
    bool removeFrame(int f) {
        if (!has(f) || count <= 1) return false;
        frames.erase(frames.begin() + (std::ptrdiff_t) f * N, frames.begin() + (std::ptrdiff_t) (f + 1) * N);
        --count; return true;
    }
    // Makes every frame between two others a step on the way from one to the other.
    void blend(int from, int to) {
        if (!has(from) || !has(to) || to - from < 2) return;
        for (int f = from + 1; f < to; ++f) {
            const float w = (float) (f - from) / (float) (to - from);
            for (int i = 0; i < N; ++i) frame(f)[i] = frame(from)[i] + (frame(to)[i] - frame(from)[i]) * w;
        }
    }
    // Changes how many frames there are by reading across the old ones, so the sweep keeps its shape.
    void resize(int frameCount) {
        frameCount = std::clamp(frameCount, 1, (int) Wavetable::kMaxFrames);
        if (frameCount == count) return;
        std::vector<float> out((size_t) frameCount * (size_t) N);
        for (int f = 0; f < frameCount; ++f) {
            const float at = frameCount > 1 ? (float) f * (float) (count - 1) / (float) (frameCount - 1) : 0.0f;
            const int a = std::min((int) at, count - 1), b = std::min(a + 1, count - 1); const float w = at - (float) a;
            for (int i = 0; i < N; ++i) out[(size_t) f * (size_t) N + (size_t) i] = frame(a)[i] + (frame(b)[i] - frame(a)[i]) * w;
        }
        frames = std::move(out); count = frameCount;
    }

    std::unique_ptr<Wavetable> build(std::string name) const { return buildWavetable(frames, count, std::move(name)); }

private:
    std::vector<std::complex<double>> spectrum(int f) const {
        std::vector<std::complex<double>> s((size_t) N);
        for (int i = 0; i < N; ++i) s[(size_t) i] = frame(f)[i];
        fft(s, false);
        return s;
    }
    void put(int f, std::vector<std::complex<double>>& s) {
        fft(s, true);
        for (int i = 0; i < N; ++i) frame(f)[i] = (float) s[(size_t) i].real();
    }
};

} // namespace tenet
