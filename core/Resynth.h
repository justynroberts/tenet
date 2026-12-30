// Any recording as a wavetable. Runs when a file is imported, never on the audio thread. No JUCE.
//
// A sound with a pitch is followed cycle by cycle: at each of a row of places through the recording, four cycles are
// measured for the strength and timing of every harmonic, and that becomes one frame. Each frame is turned so its
// fundamental starts in the same place, so moving Position glides from one to the next without the level dipping.
// A sound with no pitch (a drum, noise, speech across words) is cut into stretches of 4096 samples the same way.
#pragma once
#include "Fft.h"
#include <algorithm>
#include <cmath>
#include <complex>
#include <vector>

namespace tenet {

struct AudioTable {
    std::vector<float> frames; // count * 2048 samples
    int count = 0;
    bool pitched = false;
    float hz = 0;              // the pitch found, when there is one
};

namespace resynth {
constexpr int kN = 2048;

// The period at one place, in samples, by how well the sound matches itself moved along. clarity: 1 is a perfect match.
inline double periodAt(const float* x, int n, double centre, double sr, double& clarity) {
    const int W = 4096;
    const int from = (int) std::clamp(centre - W / 2, 0.0, (double) std::max(0, n - W)), len = std::min(W, n - from);
    clarity = 0;
    if (len < 256) return 0;
    const int minLag = std::max(8, (int) (sr / 2000.0)), maxLag = std::min(len / 2, (int) (sr / 25.0));
    if (maxLag <= minLag + 2) return 0;
    // autocorrelation through the spectrum
    size_t size = 1; while (size < (size_t) len * 2) size <<= 1;
    std::vector<std::complex<double>> a(size);
    double mean = 0; for (int i = 0; i < len; ++i) mean += x[from + i]; mean /= len;
    for (int i = 0; i < len; ++i) a[(size_t) i] = x[from + i] - mean;
    fft(a, false); for (auto& c : a) c = std::norm(c); fft(a, true);
    // normalised by the energy of the two stretches that are compared (McLeod's measure)
    std::vector<double> sq((size_t) len + 1, 0.0); for (int i = 0; i < len; ++i) sq[(size_t) i + 1] = sq[(size_t) i] + (double) (x[from + i] - mean) * (x[from + i] - mean);
    std::vector<double> m((size_t) maxLag + 2);
    for (int lag = 0; lag <= maxLag + 1; ++lag) { const double e = sq[(size_t) (len - lag)] + (sq[(size_t) len] - sq[(size_t) lag]); m[(size_t) lag] = e > 1e-12 ? 2.0 * a[(size_t) lag].real() / e : 0.0; }
    double best = 0; for (int lag = minLag; lag <= maxLag; ++lag) if (m[(size_t) lag] > m[(size_t) lag - 1] && m[(size_t) lag] >= m[(size_t) lag + 1]) best = std::max(best, m[(size_t) lag]);
    if (best <= 0) return 0;
    for (int lag = minLag; lag <= maxLag; ++lag) { // the first peak nearly as good as the best: the shortest period, not a multiple of it
        const double y0 = m[(size_t) lag - 1], y1 = m[(size_t) lag], y2 = m[(size_t) lag + 1];
        if (!(y1 > y0 && y1 >= y2 && y1 >= 0.9 * best)) continue;
        const double den = y0 - 2 * y1 + y2, off = std::abs(den) > 1e-12 ? 0.5 * (y0 - y2) / den : 0.0;
        clarity = y1; return (double) lag + std::clamp(off, -0.5, 0.5);
    }
    return 0;
}

// The sound at a place between samples.
inline double at(const float* x, int n, double pos) {
    const int i = (int) std::floor(pos); const double f = pos - i;
    auto s = [&](int k) { return k < 0 || k >= n ? 0.0 : (double) x[k]; };
    const double a = s(i - 1), b = s(i), c = s(i + 1), d = s(i + 2);
    return b + 0.5 * f * (c - a + f * (2 * a - 5 * b + 4 * c - d + f * (3 * (b - c) + d - a)));
}

// One frame from `cycles` periods centred on a place. turn: line its fundamental up with the others.
inline bool frameAt(const float* x, int n, double centre, double period, int cycles, bool turn, float* out) {
    const int size = kN * cycles; std::vector<std::complex<double>> a((size_t) size);
    const double span = period * cycles, start = std::clamp(centre - span / 2, 0.0, std::max(0.0, (double) n - span));
    const double pi = 3.14159265358979323846;
    for (int i = 0; i < size; ++i) a[(size_t) i] = at(x, n, start + span * i / size) * (0.5 - 0.5 * std::cos(2 * pi * i / size));
    fft(a, false);
    const int top = std::min(kN / 2 - 1, (int) (period / 2)); // nothing the recording could not hold
    std::vector<std::complex<double>> f((size_t) kN, 0.0);
    double angle = 0;
    if (turn) angle = std::arg(a[(size_t) cycles]) + pi / 2; // the fundamental becomes a sine that starts at nought
    for (int h = 1; h <= top; ++h) {
        const std::complex<double> c = a[(size_t) (h * cycles)] * std::polar(1.0, -angle * h);
        f[(size_t) h] = c; f[(size_t) (kN - h)] = std::conj(c);
    }
    fft(f, true);
    double peak = 0; for (int i = 0; i < kN; ++i) peak = std::max(peak, std::abs(f[(size_t) i].real()));
    if (peak < 1e-9) return false;
    for (int i = 0; i < kN; ++i) out[i] = (float) (f[(size_t) i].real() / peak);
    return true;
}
} // namespace resynth

// wantFrames: 0 picks a number that suits the length, up to 64.
inline AudioTable tableFromAudio(const float* in, int total, double sr, int wantFrames = 0) {
    using namespace resynth;
    AudioTable t;
    if (!in || total < 64 || !(sr > 1000)) return t;
    // the part that is not silence
    float peak = 0; for (int i = 0; i < total; ++i) if (std::isfinite(in[i])) peak = std::max(peak, std::abs(in[i]));
    if (peak < 1e-6f) return t;
    int first = 0, last = total - 1; const float floor = peak * 0.003f;
    while (first < last && !(std::abs(in[first]) > floor)) ++first;
    while (last > first && !(std::abs(in[last]) > floor)) --last;
    std::vector<float> x((size_t) (last - first + 1)); for (size_t i = 0; i < x.size(); ++i) { const float s = in[(size_t) first + i]; x[i] = std::isfinite(s) ? s : 0.0f; }
    const int n = (int) x.size();
    if (n < 64) return t;
    // its pitch, asked at nine places: the middle answer, if most of them are sure
    std::vector<double> periods; int sure = 0; const int asks = 9;
    for (int i = 0; i < asks; ++i) { double c; const double p = periodAt(x.data(), n, n * (i + 0.5) / asks, sr, c); if (p > 0 && c > 0.8) { ++sure; periods.push_back(p); } }
    double period = 0;
    if (sure * 2 > asks) { std::sort(periods.begin(), periods.end()); period = periods[periods.size() / 2]; }
    t.pitched = period > 0;
    if (t.pitched) t.hz = (float) (sr / period); else period = std::min(4096.0, (double) n);
    const int cycles = t.pitched ? (n >= period * 4 ? 4 : n >= period * 2 ? 2 : 1) : 1;
    const double span = period * cycles, room = std::max(0.0, (double) n - span);
    int count = wantFrames > 0 ? wantFrames : (int) std::clamp(room / (span * 0.5) + 1.0, 1.0, 64.0);
    count = std::clamp(count, 1, 256);
    if (room <= 0) count = 1;
    t.frames.assign((size_t) count * kN, 0.0f);
    int made = 0;
    for (int f = 0; f < count; ++f) {
        const double centre = span / 2 + (count > 1 ? room * f / (count - 1) : room / 2);
        double here = period;
        if (t.pitched) { double c; const double p = periodAt(x.data(), n, centre, sr, c); if (p > 0 && c > 0.8 && std::abs(p / period - 1) < 0.06) here = p; } // follow a drifting note
        float* out = t.frames.data() + (size_t) f * kN;
        if (frameAt(x.data(), n, centre, here, cycles, t.pitched, out)) ++made;
        else if (f > 0) std::copy(out - kN, out, out); // a silent stretch repeats the frame before it
    }
    t.count = made > 0 ? count : 0;
    if (!t.count) t.frames.clear();
    return t;
}

} // namespace tenet
