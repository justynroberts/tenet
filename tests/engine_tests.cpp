// Engine acceptance tests. Plain C++, no host needed: build and run.
#include "../core/Engine.h"
#include "../core/Patterns.h"
#include "../core/Presets.h"
#include "../core/TableEdit.h"
#include <cstdlib>
#include <iterator>
#include <cstdio>
#include <chrono>
#include <limits>
#include <thread>
#include <atomic>
#include <array>
#include <functional>
#include <memory>
using namespace tenet;

static int failures = 0, checks = 0;
#define CHECK(cond, ...) do { ++checks; if (!(cond)) { ++failures; std::printf("  FAIL: "); std::printf(__VA_ARGS__); std::printf("\n"); } } while (0)

static const double SR = 48000.0;
static std::unique_ptr<Wavetable> gTables[128];
static const Wavetable* table(int i) { if (!gTables[i]) gTables[i] = makeFactoryTable(i); return gTables[i].get(); }

struct Rig {
    Engine e;
    Rig() {
        e.prepare(SR); e.setWavetable(0, table(0)); e.setWavetable(1, table(0)); e.setWavetable(2, table(0)); e.params[oscParam(2, oPhaseRand)] = 0;
        e.params[oscParam(0, oPhaseRand)] = 0; e.params[oscParam(1, oPhaseRand)] = 0;
        e.params[pFltOn] = 0; e.params[pMaster] = 0;
    }
    std::vector<float> l, r;
    void render(double seconds, int block = 512) {
        const size_t n = (size_t) (seconds * SR), at = l.size();
        l.resize(at + n); r.resize(at + n);
        for (size_t i = 0; i < n; i += (size_t) block) e.process(l.data() + at + i, r.data() + at + i, (int) std::min((size_t) block, n - i));
    }
    bool finite(float bound) const { for (size_t i = 0; i < l.size(); ++i) if (!(std::abs(l[i]) < bound) || !(std::abs(r[i]) < bound)) return false; return true; }
};

static double blackmanHarris(size_t i, size_t n) {
    const double x = 2 * 3.14159265358979323846 * (double) i / (double) (n - 1);
    return 0.35875 - 0.48829 * std::cos(x) + 0.14128 * std::cos(2 * x) - 0.01168 * std::cos(3 * x);
}
static std::vector<double> spectrum(const float* x, size_t n) {
    std::vector<std::complex<double>> a(n);
    for (size_t i = 0; i < n; ++i) a[i] = x[i] * blackmanHarris(i, n);
    fft(a, false);
    std::vector<double> m(n / 2);
    for (size_t i = 0; i < n / 2; ++i) m[i] = std::abs(a[i]);
    return m;
}
// Windowed amplitude of a partial at an exact frequency.
static double partial(const float* x, size_t n, double hz) {
    std::complex<double> s = 0; double wsum = 0;
    for (size_t i = 0; i < n; ++i) { const double w = blackmanHarris(i, n); s += x[i] * w * std::polar(1.0, -2 * 3.14159265358979323846 * hz * (double) i / SR); wsum += w; }
    return 2.0 * std::abs(s) / wsum;
}
static float noteForHz(double hz) { return (float) (69.0 + 12.0 * std::log2(hz / 440.0)); }

static void testAliasing() {
    std::printf("aliasing: saw frame, C1 to C8, measured below 20 kHz\n");
    double worst = -999;
    for (int note = 24; note <= 108; note += 7) {
        Rig g; g.e.params[oscParam(0, oPos)] = 2.0f / 3.0f;
        g.e.noteOn(note, 1.0f); g.render(2.0);
        const size_t N = 65536;
        auto m = spectrum(g.l.data() + g.l.size() - N, N);
        const double f0 = midiToHz((float) note), binHz = SR / (double) N;
        const double fund = m[(size_t) std::llround(f0 / binHz)];
        double spur = 0;
        for (size_t b = (size_t) (30.0 / binHz); b < (size_t) (20000.0 / binHz); ++b) {
            const double hz = (double) b * binHz, k = std::round(hz / f0);
            if (k >= 1 && std::abs(hz - k * f0) < 8 * binHz) continue;
            spur = std::max(spur, m[b]);
        }
        const double db = 20 * std::log10(spur / fund + 1e-30);
        worst = std::max(worst, db);
        std::printf("  note %3d  %8.1f Hz  spurious %7.1f dB\n", note, f0, db);
    }
    CHECK(worst < -80.0, "worst inharmonic component %.1f dB, want under -80", worst);
}

static void testTuning() {
    std::printf("tuning: A4 on a sine frame\n");
    Rig g; g.e.params[oscParam(0, oPos)] = 0;
    g.e.noteOn(69, 1.0f); g.render(4.0);
    double first = -1, last = -1; int n = 0;
    for (size_t i = 48000; i + 1 < g.l.size(); ++i)
        if (g.l[i] <= 0 && g.l[i + 1] > 0) { const double t = (double) i + g.l[i] / (double) (g.l[i] - g.l[i + 1]); if (first < 0) first = t; last = t; ++n; }
    const double hz = (n - 1) / ((last - first) / SR), cents = 1200 * std::log2(hz / 440.0);
    std::printf("  measured %.5f Hz (%+.4f cents)\n", hz, cents);
    CHECK(std::abs(cents) < 0.1, "A4 is %.4f cents off", cents);
}

static void testMipBoundaries() {
    std::printf("mip switching: audible partials either side of each level boundary\n");
    double worst = -999;
    for (int lvl = 0; lvl < Wavetable::kLevels - 1; ++lvl) {
        const double fsw = SR / Wavetable::harmonics(lvl);
        if (fsw < 20 || fsw > 12000) continue;
        double amp[2][64] = {}; double f[2] = {fsw * 0.9995, fsw * 1.0005};
        int count = 0;
        for (int side = 0; side < 2; ++side) {
            Rig g; g.e.params[oscParam(0, oPos)] = 2.0f / 3.0f;
            g.e.params[oscParam(0, oFine)] = 0;
            const float note = noteForHz(f[side]);
            g.e.params[oscParam(0, oFine)] = (note - std::floor(note)) * 100.0f;
            g.e.noteOn((int) std::floor(note), 1.0f); g.render(1.5);
            const size_t N = 32768; const float* x = g.l.data() + g.l.size() - N;
            count = 0;
            for (int k = 1; k < 64 && k * f[side] < 20000; k += (k < 8 ? 1 : 7)) amp[side][count++] = partial(x, N, k * f[side]);
        }
        double d = 0;
        for (int i = 0; i < count; ++i) d = std::max(d, std::abs(amp[0][i] - amp[1][i]) / amp[0][0]);
        const double db = 20 * std::log10(d + 1e-30);
        worst = std::max(worst, db);
        std::printf("  level %2d > %2d at %8.1f Hz  partial change %7.1f dB\n", lvl, lvl + 1, fsw, db);
    }
    CHECK(worst < -90.0, "partials change by %.1f dB across a mip boundary, want under -90", worst);
}

static void testFilter() {
    std::printf("filter: full-resonance sweeps, every type\n");
    for (int type = 0; type < kNumFilterTypes; ++type) {
        Rig g; g.e.params[pFltOn] = 1; g.e.params[pFltType] = (float) type; g.e.params[pFltRes] = 1; g.e.params[pFltDrive] = 0;
        g.e.params[oscParam(0, oPos)] = 2.0f / 3.0f; g.e.params[oscParam(0, oUni)] = 4;
        for (int n : {36, 48, 55, 64}) g.e.noteOn(n, 1.0f);
        std::vector<float> l(64), r(64); bool ok = true; float peak = 0;
        for (int b = 0; b < 6000; ++b) {
            const float t = (float) b / 1500.0f, tri = std::abs(2.0f * (t - std::floor(t + 0.5f)));
            g.e.params[pFltCutoff] = 20.0f * std::pow(1000.0f, b % 97 == 0 ? (float) (b % 2) : tri); // sweeps plus hard jumps
            g.e.process(l.data(), r.data(), 64);
            for (int i = 0; i < 64; ++i) { if (!std::isfinite(l[i]) || !std::isfinite(r[i])) ok = false; peak = std::max(peak, std::abs(l[i])); }
        }
        std::printf("  %-6s peak %.2f\n", filterTypeNames()[(size_t) type].c_str(), peak);
        CHECK(ok && peak < 40.0f, "filter type %d unstable (peak %.1f)", type, peak);
    }
}

static void testEnvelope() {
    std::printf("envelopes: stage times\n");
    const float dt = 16.0f / (float) SR;
    for (float a : {0.02f, 0.25f, 2.0f}) {
        Envelope e; e.gate(true); float t = 0;
        while (e.stage == Envelope::Attack && t < 30) { e.advance(dt, a, 1, 0.5f, 1); t += dt; }
        std::printf("  attack %.3f s measured %.4f s\n", a, t);
        CHECK(std::abs(t - a) / a < 0.05, "attack %.3f measured %.4f", a, t);
    }
    for (float d : {0.05f, 0.5f, 3.0f}) {
        Envelope e; e.stage = Envelope::Decay; e.level = 1; float t = 0;
        while (e.level - 0.5f > 0.005f && t < 30) { e.advance(dt, 0.01f, d, 0.5f, 1); t += dt; }
        std::printf("  decay  %.3f s measured %.4f s\n", d, t);
        CHECK(std::abs(t - d) / d < 0.05, "decay %.3f measured %.4f", d, t);
        Envelope r; r.stage = Envelope::Release; r.level = 0.5f; t = 0;
        while (r.level > 0.005f && t < 30) { r.advance(dt, 0.01f, 1, 0.5f, d); t += dt; }
        CHECK(std::abs(t - d) / d < 0.05, "release %.3f measured %.4f", d, t);
    }
}

static void testVoices() {
    std::printf("voices: 64 notes into 16 voices, then silence\n");
    Rig g; g.e.params[oscParam(0, oUni)] = 3;
    int maxV = 0;
    for (int i = 0; i < 64; ++i) { g.e.noteOn(30 + i, 0.8f); g.render(0.01, 64); maxV = std::max(maxV, g.e.activeVoices()); }
    CHECK(maxV == kMaxVoices, "peak voice count %d", maxV);
    for (int i = 0; i < 64; ++i) g.e.noteOff(30 + i);
    g.l.clear(); g.r.clear(); g.render(4.0);
    float tail = 0; for (size_t i = g.l.size() - 4800; i < g.l.size(); ++i) tail = std::max(tail, std::abs(g.l[i]));
    std::printf("  voices left %d, tail peak %.2e\n", g.e.activeVoices(), tail);
    CHECK(g.e.activeVoices() == 0, "%d voices still active", g.e.activeVoices());
    CHECK(tail < 1e-6f, "tail not silent: %.2e", tail);

    for (int mode = 1; mode <= 2; ++mode) { // mono and legato: note stack returns to the held note
        Rig m; m.e.params[pVoiceMode] = (float) mode; m.e.params[pGlide] = 0.05f;
        m.render(0.01); m.e.noteOn(60, 1); m.render(0.1); m.e.noteOn(67, 1); m.render(0.1);
        CHECK(m.e.activeVoices() == 1, "mode %d uses %d voices", mode, m.e.activeVoices());
        m.e.noteOff(67); m.render(0.3);
        CHECK(m.e.activeVoices() == 1, "mode %d dropped the held note", mode);
        m.e.noteOff(60); m.render(3.0);
        CHECK(m.e.activeVoices() == 0, "mode %d stuck note", mode);
    }
    Rig p; p.e.noteOn(60, 1); p.e.sustainPedal(true); p.e.noteOff(60); p.render(1.0);
    CHECK(p.e.activeVoices() == 1, "sustain pedal did not hold");
    p.e.sustainPedal(false); p.render(3.0);
    CHECK(p.e.activeVoices() == 0, "sustain pedal did not release");
}

static void testMatrix() {
    std::printf("matrix: every source into every destination at +100%% and -100%%\n");
    int bad = 0; float peak = 0;
    for (int src = 1; src < kNumModSources; ++src)
        for (int dst = 1; dst < kNumModDests; ++dst)
            for (float amt : {1.0f, -1.0f}) {
                Rig g;
                for (int o = 0; o < kNumOscs; ++o) { static const int warps[] = {wBend, wFm1, wRing2}; g.e.params[oscParam(o, oOn)] = 1; g.e.params[oscParam(o, oTable)] = 0; g.e.params[oscParam(o, oUni)] = 3; g.e.params[oscParam(o, oWarpMode)] = (float) warps[o]; g.e.params[oscParam(o, oWarp)] = 0.5f; }
                g.e.params[pSubOn] = 1; g.e.params[pNoiseOn] = 1; g.e.params[pFltOn] = 1; g.e.params[pFltCutoff] = 2000; g.e.params[pFltRes] = 0.5f;
                g.e.params[pDistOn] = g.e.params[pChOn] = g.e.params[pDlOn] = g.e.params[pRvOn] = 1;
                for (int l = 0; l < kNumLfos; ++l) g.e.params[lfoParam(l, lRate)] = 9.0f + (float) l;
                for (int m = 0; m < kNumMacros; ++m) g.e.params[pMacroBase + m] = 1;
                g.e.modWheel(1); g.e.aftertouch(1); g.e.pitchBend(1);
                g.e.params[slotParam(0, sSrc)] = (float) src; g.e.params[slotParam(0, sDst)] = (float) dst; g.e.params[slotParam(0, sAmt)] = amt;
                g.e.noteOn(48, 1); g.e.noteOn(67, 0.6f); g.render(0.15, 96);
                g.e.noteOff(48); g.render(0.05, 96);
                if (!g.finite(8.0f)) ++bad;
                for (float x : g.l) if (std::isfinite(x)) peak = std::max(peak, std::abs(x));
            }
    std::printf("  %d routings, peak %.2f\n", (kNumModSources - 1) * (kNumModDests - 1) * 2, peak);
    CHECK(bad == 0, "%d routings produced non-finite or runaway output", bad);
}

static std::vector<uint8_t> makeWav(const std::vector<float>& x, int bits, bool isFloat, int clm) {
    std::vector<uint8_t> o; auto p32 = [&](uint32_t v) { for (int i = 0; i < 4; ++i) o.push_back((uint8_t) (v >> (8 * i))); };
    auto p16 = [&](uint32_t v) { o.push_back((uint8_t) v); o.push_back((uint8_t) (v >> 8)); };
    auto tag = [&](const char* t) { o.insert(o.end(), t, t + 4); };
    tag("RIFF"); p32(0); tag("WAVE"); tag("fmt "); p32(16); p16(isFloat ? 3 : 1); p16(1); p32(44100); p32(44100u * (uint32_t) bits / 8); p16((uint32_t) bits / 8); p16((uint32_t) bits);
    if (clm) { const std::string s = "<!>" + std::to_string(clm) + " 10000000 wavetable (test)"; tag("clm "); p32((uint32_t) s.size()); o.insert(o.end(), s.begin(), s.end()); if (s.size() & 1) o.push_back(0); }
    tag("data"); p32((uint32_t) (x.size() * (size_t) bits / 8));
    for (float v : x) {
        if (isFloat) { uint32_t u; std::memcpy(&u, &v, 4); p32(u); }
        else if (bits == 16) p16((uint32_t) (int32_t) std::lrint(v * 32767.0f));
        else if (bits == 24) { const int32_t q = (int32_t) std::lrint(v * 8388607.0f); o.push_back((uint8_t) q); o.push_back((uint8_t) (q >> 8)); o.push_back((uint8_t) (q >> 16)); }
        else p32((uint32_t) (int32_t) std::lrint((double) v * 2147483647.0));
    }
    return o;
}

static void testImport() {
    std::printf("import: WAV wavetables\n");
    const int frames = 5, N = 2048;
    std::vector<float> src((size_t) frames * N);
    for (int f = 0; f < frames; ++f) for (int i = 0; i < N; ++i) { const double x = 2 * 3.14159265358979 * i / N; src[(size_t) f * N + (size_t) i] = (float) (0.6 * std::sin(x) + 0.3 * std::sin((f + 2) * x)); }
    struct Fmt { int bits; bool fl; int clm; } fmts[] = {{16, false, 0}, {16, false, 2048}, {24, false, 2048}, {32, false, 0}, {32, true, 2048}, {32, true, 0}};
    for (auto& fm : fmts) {
        auto bytes = makeWav(src, fm.bits, fm.fl, fm.clm);
        WavData w; std::string err;
        const bool ok = parseWav(bytes.data(), bytes.size(), w, err);
        CHECK(ok, "parse failed: %s", err.c_str());
        std::vector<float> fr; const int count = ok ? framesFromSamples(w, fr) : 0;
        double maxErr = 0; for (size_t i = 0; i < fr.size() && i < src.size(); ++i) maxErr = std::max(maxErr, (double) std::abs(fr[i] - src[i]));
        std::printf("  %2d-bit %s clm %-4d frames %d max error %.2e\n", fm.bits, fm.fl ? "float" : "pcm  ", fm.clm, count, maxErr);
        CHECK(count == frames, "frame count %d", count);
        CHECK(maxErr < (fm.bits == 16 ? 1e-4 : 1e-6), "content error %.2e", maxErr);
        std::string e2; auto wt = wavetableFromWav(bytes.data(), bytes.size(), "t", e2);
        CHECK(wt && wt->numFrames == frames, "table build failed");
    }
    std::vector<float> one(600); for (size_t i = 0; i < one.size(); ++i) one[i] = (float) std::sin(2 * 3.14159265358979 * (double) i / 600.0);
    auto bytes = makeWav(one, 16, false, 0); std::string err; auto wt = wavetableFromWav(bytes.data(), bytes.size(), "single", err);
    CHECK(wt && wt->numFrames == 1, "single-cycle import");
    if (wt) { double e = 0; for (int i = 0; i < N; ++i) e = std::max(e, std::abs((double) wt->frame(0, 0)[i] - std::sin(2 * 3.14159265358979 * i / N))); CHECK(e < 0.01, "single-cycle resample error %.3f", e); }
    uint8_t junk[64] = {1, 2, 3}; CHECK(wavetableFromWav(junk, sizeof junk, "j", err) == nullptr, "junk accepted as WAV");
}

static void testDeterminism() {
    std::printf("determinism: two engines, same input\n");
    auto run = [](int block) { Rig g; for (int o = 0; o < 2; ++o) { g.e.params[oscParam(o, oOn)] = 1; g.e.params[oscParam(o, oUni)] = 5; g.e.params[oscParam(o, oPhaseRand)] = 1; }
        g.e.params[pFltOn] = 1; g.e.params[pFltCutoff] = 1800; g.e.params[pRvOn] = 1; g.e.params[pDlOn] = 1;
        g.e.params[slotParam(0, sSrc)] = msLfo1; g.e.params[slotParam(0, sDst)] = mdCutoff; g.e.params[slotParam(0, sAmt)] = 0.3f;
        g.e.noteOn(50, 1); g.e.noteOn(62, 0.7f); g.render(1.0, block); return g.l; };
    auto a = run(256), b = run(256), c = run(37);
    CHECK(a == b, "same block size gives different audio");
    double ea = 0, ec = 0; for (float x : a) ea += x * x; for (float x : c) ec += x * x;
    const double db = 10 * std::log10(ec / ea);
    std::printf("  level difference between 256 and 37 sample blocks: %.3f dB\n", db);
    CHECK(std::abs(db) < 0.5, "block size changes level by %.2f dB", db);
}

static void testTables() {
    std::printf("factory tables\n");
    for (int i = 0; i < (int) tableNames().size(); ++i) {
        const Wavetable* t = table(i); float pk = 0; double dc = 0; bool ok = true;
        for (int f = 0; f < t->numFrames; ++f) for (int s = 0; s < Wavetable::kFrameSize; ++s) { const float x = t->frame(0, f)[s]; pk = std::max(pk, std::abs(x)); dc += x; ok = ok && std::isfinite(x); }
        std::printf("  %-15s %3d frames  peak %.3f\n", t->name.c_str(), t->numFrames, pk);
        CHECK(ok && std::abs(pk - 1.0f) < 1e-3f && std::abs(dc / (t->numFrames * 2048.0)) < 1e-4, "table %d malformed", i);
    }
}

static void testPattern() {
    std::printf("pattern generator and arp\n");
    auto rig = [](int mode) { auto g = std::make_unique<Rig>(); g->e.setTempo(120); g->e.params[pArpOn] = 1; g->e.params[pArpMode] = (float) mode; g->e.params[pArpRate] = 3; return g; };
    auto notes = [](Rig& g, int from, int count) { std::vector<int> v; for (int i = from; i < from + count; ++i) v.push_back(g.e.arpLog[i & 63].note); return v; };
    { // the default grid over a C major triad, 16ths at 120 bpm: one bar is two seconds
        auto g = rig(amPattern); g->render(0.01); for (int n : {64, 60, 67}) g->e.noteOn(n, 0.8f); g->render(1.99);
        const std::vector<int> want{60, 67, 64, 67, 60, 72, 64, 72, 60, 67, 64, 67, 64, 76, 67, 72};
        CHECK(g->e.arpLogCount.load() == 16, "one bar played %u notes", g->e.arpLogCount.load());
        CHECK(notes(*g, 0, 16) == want, "default grid played the wrong notes");
        bool stepsOk = true; for (int i = 0; i < 16; ++i) stepsOk = stepsOk && g->e.arpLog[i].step == i;
        CHECK(stepsOk, "steps out of order");
        CHECK(g->e.arpLog[0].velocity > g->e.arpLog[1].velocity, "accent is not louder");
        for (int n : {64, 60, 67}) g->e.noteOff(n);
        g->render(3.0);
        CHECK(g->e.activeVoices() == 0, "stuck notes after release: %d", g->e.activeVoices());
    }
    { // rests and ties
        auto g = rig(amPattern); g->e.params[stepParam(1, tNote)] = 0; g->e.params[stepParam(2, tTie)] = 1; g->e.params[stepParam(3, tTie)] = 1;
        g->e.noteOn(60, 0.8f); g->render(0.5); // four steps: note, rest, tie (nothing to tie to, so silent), tie
        CHECK(g->e.arpLogCount.load() == 1, "rest and tie steps played %u notes", g->e.arpLogCount.load());
        auto h = rig(amPattern); h->e.params[stepParam(1, tTie)] = 1; h->e.params[pArpGate] = 0.3f;
        h->e.noteOn(60, 0.8f); h->render(0.2); // well past the first step's gate, inside the tied step
        CHECK(h->e.arpLogCount.load() == 1 && h->e.activeVoices() == 1, "tie did not hold the note");
    }
    { // classic modes over two octaves
        auto up = rig(amUp); up->e.params[pArpOct] = 2; for (int n : {60, 64, 67}) up->e.noteOn(n, 0.8f); up->render(0.99);
        CHECK(notes(*up, 0, 8) == (std::vector<int>{60, 64, 67, 72, 76, 79, 60, 64}), "up mode");
        auto dn = rig(amDown); for (int n : {60, 64, 67}) dn->e.noteOn(n, 0.8f); dn->render(0.49);
        CHECK(notes(*dn, 0, 4) == (std::vector<int>{67, 64, 60, 67}), "down mode");
        auto ud = rig(amUpDown); for (int n : {60, 64, 67}) ud->e.noteOn(n, 0.8f); ud->render(0.74);
        CHECK(notes(*ud, 0, 6) == (std::vector<int>{60, 64, 67, 64, 60, 64}), "up-down mode");
        auto pl = rig(amPlayed); for (int n : {67, 60, 64}) pl->e.noteOn(n, 0.8f); pl->render(0.49);
        CHECK(notes(*pl, 0, 4) == (std::vector<int>{67, 60, 64, 67}), "played-order mode");
        auto ch = rig(amChord); for (int n : {60, 64, 67}) ch->e.noteOn(n, 0.8f); ch->render(0.12);
        CHECK(ch->e.arpLogCount.load() == 3 && ch->e.activeVoices() == 3, "chord mode played %u notes", ch->e.arpLogCount.load());
    }
    { // latch keeps going after the keys come up; rise lifts the figure each bar
        auto g = rig(amPattern); g->e.params[pArpLatch] = 1; g->e.noteOn(60, 0.8f); g->e.noteOn(64, 0.8f); g->render(0.1); g->e.noteOff(60); g->e.noteOff(64); g->render(1.0);
        CHECK(g->e.arpLogCount.load() >= 8, "latch stopped after release");
        g->e.allNotesOff(); g->render(3.0);
        CHECK(g->e.activeVoices() == 0, "latch did not stop on all notes off");
        auto r = rig(amPattern); r->e.params[pArpRise] = 4; for (int n : {60, 64, 67}) r->e.noteOn(n, 0.8f); r->render(2.1);
        CHECK(r->e.arpLog[0].note == 60 && r->e.arpLog[16].note == 64, "rise: bar 2 starts on %d", r->e.arpLog[16].note);
    }
    { // host transport: steps follow song position, and switching the pattern off releases everything
        auto g = rig(amPattern); g->e.noteOn(60, 0.8f);
        std::vector<float> l(256), r(256); double ppq = 2.3;
        for (int b = 0; b < 200; ++b) { g->e.setTransport(true, ppq); g->e.process(l.data(), r.data(), 256); ppq += 256.0 / SR * 2.0; }
        CHECK(g->e.arpLog[0].step == 9, "first synced step is %d, want 9", g->e.arpLog[0].step);
        bool consecutive = true; const uint32_t c = g->e.arpLogCount.load();
        for (uint32_t i = 1; i < c && i < 16; ++i) { const int d = (g->e.arpLog[i].step - g->e.arpLog[i - 1].step + 16) % 16; consecutive = consecutive && d >= 1 && d <= 4; }
        CHECK(c >= 8 && consecutive, "synced steps skipped or repeated");
        g->e.params[pArpOn] = 0; g->render(3.0);
        CHECK(g->e.activeVoices() == 0, "switching the pattern off left notes sounding");
    }
    { // generator: repeatable, varied, well formed
        int distinct = 0, malformed = 0;
        for (int style = 0; style < (int) arpStyleNames().size(); ++style) {
            ArpStep prev[kArpSteps]; generatePattern(style, 1, prev);
            ArpStep again[kArpSteps]; generatePattern(style, 1, again);
            bool same = true; for (int i = 0; i < kArpSteps; ++i) same = same && prev[i].rung == again[i].rung && prev[i].accent == again[i].accent && prev[i].tie == again[i].tie;
            CHECK(same, "style %d is not repeatable", style);
            for (uint32_t seed = 2; seed < 40; ++seed) {
                ArpStep p[kArpSteps]; generatePattern(style, seed, p);
                int count = 0; bool diff = false;
                for (int i = 0; i < kArpSteps; ++i) {
                    if (p[i].rung < 0 || p[i].rung > kArpRungs) ++malformed;
                    if (p[i].tie && (i == 0 || p[i - 1].rung == 0)) ++malformed;
                    count += p[i].rung > 0 && !p[i].tie; diff = diff || p[i].rung != prev[i].rung || p[i].tie != prev[i].tie;
                }
                if (count == 0) ++malformed;
                distinct += diff; std::copy(p, p + kArpSteps, prev);
            }
        }
        std::printf("  %d of 456 consecutive seeds gave a new grid\n", distinct);
        CHECK(malformed == 0, "%d malformed generated steps", malformed);
        CHECK(distinct > 300, "generator repeats itself: %d distinct", distinct);
    }
}

// How much of the last stretch sits at one frequency.
static double toneAt(const Rig& g, size_t from, size_t n, double hz) { return partial(g.l.data() + from, n, hz); }

static void testOscC() {
    std::printf("oscillator C: modulation and its share of the pattern\n");
    // C is an octave up on a sine, so 130.8 Hz is everything else and 261.6 Hz is C
    auto rig = [](int plays, bool alone) {
        auto g = std::make_unique<Rig>(); auto& p = g->e.params; g->e.setTempo(120);
        for (int o : {0, 2}) { p[oscParam(o, oOn)] = 1; p[oscParam(o, oPos)] = 0; }
        p[oscParam(2, oOct)] = 1; p[pArpOn] = 1; p[pArpMode] = amPattern; p[pArpRate] = 3; p[pArpGate] = 0.9f; p[pCPlays] = (float) plays; p[pCAlone] = alone;
        p[envParam(0, eR)] = 0.001f; p[envParam(0, eS)] = 1;
        for (int t = 0; t < kArpSteps; ++t) { p[stepParam(t, tNote)] = 1; p[stepParam(t, tAccent)] = t == 1 || t == 7; p[stepParam(t, tTie)] = 0; }
        return g;
    };
    auto shares = [](Rig& g, std::string& c, std::string& rest) { // one letter per step: x heard, . silent
        g.e.noteOn(48, 0.8f); g.render(2.0);
        for (int s = 0; s < 16; ++s) { const size_t at = (size_t) (s * 6000 + 1200), n = 3670; c += toneAt(g, at, n, 261.6256) > 0.02 ? 'x' : '.'; rest += toneAt(g, at, n, 130.8128) > 0.02 ? 'x' : '.'; }
    };
    struct Want { int plays; bool alone; const char *c, *rest; } wants[] = {
        {cpEvery, false, "xxxxxxxxxxxxxxxx", "xxxxxxxxxxxxxxxx"}, {cpEvery, true, "xxxxxxxxxxxxxxxx", "xxxxxxxxxxxxxxxx"},
        {cpAccents, false, ".x.....x........", "xxxxxxxxxxxxxxxx"}, {cpAccents, true, ".x.....x........", "x.xxxxx.xxxxxxxx"},
        {cpNotAccents, false, "x.xxxxx.xxxxxxxx", "xxxxxxxxxxxxxxxx"}, {cpOffbeats, true, "..x...x...x...x.", "xx.xxx.xxx.xxx.x"},
        {cpThirds, true, "x..x..x..x..x..x", ".xx.xx.xx.xx.xx."}, {cpTresillo, false, "x..x..x.x..x..x.", "xxxxxxxxxxxxxxxx"}};
    for (const auto& w : wants) {
        auto g = rig(w.plays, w.alone); std::string c, rest; shares(*g, c, rest);
        CHECK(c == w.c && rest == w.rest, "%s%s: C %s rest %s, want %s and %s", cPlaysNames()[(size_t) w.plays].c_str(), w.alone ? " alone" : "", c.c_str(), rest.c_str(), w.c, w.rest);
    }
    { // C fills the rests, and the walking modes carry on as if it had not
        auto g = rig(cpRests, false); for (int t : {2, 3, 9}) g->e.params[stepParam(t, tNote)] = 0;
        std::string c, rest; shares(*g, c, rest);
        CHECK(c == "..xx.....x......" && rest == "xx..xxxxx.xxxxxx", "in the rests: C %s rest %s", c.c_str(), rest.c_str());
        auto run = [&](int plays) { auto h = rig(plays, false); h->e.params[pArpMode] = amUp; for (int t : {2, 5}) h->e.params[stepParam(t, tNote)] = 0; for (int n : {48, 52, 55}) h->e.noteOn(n, 0.8f); h->render(1.99);
            std::vector<int> v; for (uint32_t i = 0; i < h->e.arpLogCount.load(); ++i) if (const int s = h->e.arpLog[i].step; s != 2 && s != 5) v.push_back(h->e.arpLog[i].note); return v; };
        CHECK(run(cpRests) == run(cpEvery), "filling the rests moved the walk along");
    }
    { // every rate has an off-beat, every third runs over the bar line, and nothing is left sounding
        for (int rate = 0; rate < 6; ++rate) { auto g = rig(cpOffbeats, true); g->e.params[pArpRate] = (float) rate; g->e.noteOn(48, 0.8f); g->render(2.0); CHECK(toneAt(*g, 0, 96000, 261.6256) > 0.005 && toneAt(*g, 0, 96000, 130.8128) > 0.005, "rate %d has no off-beat", rate); g->e.noteOff(48); g->render(1.0); CHECK(g->e.activeVoices() == 0, "stuck note at rate %d", rate); }
        auto g = rig(cpThirds, true); std::string c, rest; shares(*g, c, rest); g->l.clear(); g->r.clear(); g->render(2.0);
        std::string next; for (int s = 0; s < 6; ++s) next += toneAt(*g, (size_t) (s * 6000 + 1200), 3670, 261.6256) > 0.02 ? 'x' : '.';
        CHECK(next == "..x..x", "the second bar starts %s", next.c_str());
    }
    { // played by hand, C joins every note whatever Plays says
        auto g = rig(cpRests, true); g->e.params[pArpOn] = 0; g->e.noteOn(48, 0.8f); g->render(0.5);
        CHECK(toneAt(*g, 12000, 9000, 261.6256) > 0.02 && toneAt(*g, 12000, 9000, 130.8128) > 0.02, "without a pattern C or the rest went missing");
    }
    { // each modulator reaches its target with the modulator silent in the mix, and an oscillator that is off modulates nothing
        for (int o = 0; o < kNumOscs; ++o) for (int mode = wFm1; mode <= wRing2; ++mode) {
            const int from = modulatorOf(o, mode); CHECK(from >= 0 && from != o, "osc %d mode %d is modulated by %d", o, mode, from);
            auto run = [&](bool on, bool warp) { Rig g; g.e.params[oscParam(0, oOn)] = 0; for (int q : {o, from}) { g.e.params[oscParam(q, oOn)] = 1; g.e.params[oscParam(q, oPos)] = 0; }
                g.e.params[oscParam(from, oOn)] = on; g.e.params[oscParam(from, oLevel)] = 0; g.e.params[oscParam(from, oSemi)] = 7; g.e.params[oscParam(o, oWarpMode)] = (float) mode; g.e.params[oscParam(o, oWarp)] = warp ? 0.5f : 0.0f; g.e.noteOn(48, 1); g.render(1.0); return g.l; };
            const auto plain = run(true, false), moved = run(true, true), off = run(false, true);
            double d = 0, e = 0, f = 0; for (size_t i = 24000; i < plain.size(); ++i) { d += (moved[i] - plain[i]) * (moved[i] - plain[i]); e += plain[i] * plain[i]; f += off[i] * off[i]; }
            CHECK(d > 0.05 * e, "%s on osc %c changes nothing", warpModeNames(o)[(size_t) mode].c_str(), "ABC"[o]);
            CHECK(e > 1 && (mode < wRing1 ? std::abs(f / e - 1) < 0.01 : f < e), "%s on osc %c with the modulator off", warpModeNames(o)[(size_t) mode].c_str(), "ABC"[o]);
        }
    }
    { // one voice passing between the two halves must not click: compare the steepest step with steady notes
        auto g = rig(cpThirds, true); g->e.params[pVoiceMode] = 2; g->e.params[pArpGate] = 1; g->e.noteOn(48, 0.8f); g->render(2.0);
        float jump = 0; for (size_t i = 4801; i < g->l.size(); ++i) jump = std::max(jump, std::abs(g->l[i] - g->l[i - 1]));
        auto s = rig(cpEvery, false); s->e.params[pVoiceMode] = 2; s->e.params[pArpGate] = 1; s->e.noteOn(48, 0.8f); s->render(2.0);
        float steady = 0; for (size_t i = 4801; i < s->l.size(); ++i) steady = std::max(steady, std::abs(s->l[i] - s->l[i - 1]));
        std::printf("  steepest step when C takes over %.4f, on steady notes %.4f\n", jump, steady);
        CHECK(jump < steady * 1.3f, "handing a held voice to C clicks");
    }
}

// Every named pattern over several chords, counted with the oscillators off so it takes a second and not minutes.
static void testReach() {
    std::printf("range: patterns stay near the hand and in the chord's scale\n");
    struct Seen { int highest = 0, notes = 0, outside = 0; };
    auto play = [](const NamedPattern& np, const std::vector<int>& keys, int reach, int key, float octave = 0, int rise = 0) {
        Engine e; e.prepare(8000); for (int i = 0; i < kNumParams; ++i) e.params[i] = paramDef(i).def;
        std::vector<float> v((size_t) kNumParams, 0.0f); applyNamedPattern(np, v.data());
        for (int i = 0; i < kNumParams; ++i) if (np.sets(i)) e.params[i] = v[(size_t) i];
        for (int o = 0; o < kNumOscs; ++o) { e.params[oscParam(o, oOn)] = octave != 0 && o == 0; e.setWavetable(o, table(0)); }
        e.params[oscParam(0, oOct)] = octave; e.params[pFltOn] = 0; e.params[pReach] = (float) reach; e.params[pPhraseKey] = (float) key; if (rise) e.params[pArpRise] = (float) rise;
        e.setTempo(240); for (int k : keys) e.noteOn(k, 0.8f);
        const ChordKey ck = chordKey(keys.data(), (int) keys.size()); bool in[12] = {};
        for (int d : {0, 2, 4, 5, 7, 9, 11}) if (ck.third != 3) in[(ck.root + d) % 12] = true;
        for (int d : {0, 2, 3, 5, 7, 8, 10, 11}) if (ck.third != 4) in[(ck.root + d) % 12] = true;
        Seen s; float l[32], r[32]; uint32_t at = 0;
        for (int b = 0; b < (octave != 0 ? 250 : 1000); ++b) { e.process(l, r, 32); for (const uint32_t n = e.arpLogCount.load(); at < n; ++at) { const int k = e.arpLog[at & 63u].note; s.highest = std::max(s.highest, k); ++s.notes; s.outside += !in[k % 12]; } }
        return s;
    };
    const std::vector<std::vector<int>> chords{{60}, {72}, {60, 64, 67}, {57, 60, 64}, {52, 55, 59, 62}};
    for (const auto& c : chords) for (const auto& np : namedPatterns()) {
        const Seen s = play(np, c, 2, kKeyFromChord);
        CHECK(s.notes > 0 && s.highest <= std::max(c.back(), std::min(c.front() + 19, kTopNote)), "%s over %d climbs to %d", np.name, c.front(), s.highest);
        CHECK(s.outside == 0, "%s over %d plays %d notes outside the scale", np.name, c.front(), s.outside);
    }
    const auto& music = namedPatterns()[(size_t) findPattern("Music Box")];
    CHECK(play(music, {60}, 0, 0).highest > 100, "no limit should leave the old notes alone");
    CHECK(play(music, {60, 64, 67}, 2, 0, 1).highest <= 72, "a sound an octave up should get an octave less");
    CHECK(play(music, {96, 100, 103}, 2, 0).highest == 103, "keys held above the limit were moved");
    CHECK(play(music, {60, 64, 67}, 2, 0, 0, 8).highest <= 79, "rise climbed past the limit");
    { const int am7[] = {57, 60, 64, 67}, cInv[] = {52, 55, 60}, fifth[] = {48, 55};
      const ChordKey a = chordKey(am7, 4), c = chordKey(cInv, 3), f = chordKey(fifth, 2);
      CHECK(a.root == 9 && a.third == 3 && c.root == 0 && c.third == 4 && f.root == 0 && f.third == 0, "chord read as %d/%d, %d/%d, %d/%d", a.root, a.third, c.root, c.third, f.root, f.third); }
}

static void testPhrases() {
    std::printf("fixed sequences: every one reads, sounds and lets go\n");
    auto rig = [](int phrase) { auto g = std::make_unique<Rig>(); g->e.setTempo(120); g->e.params[pArpOn] = 1; g->e.params[pPhrase] = (float) phrase; g->e.params[pArpRate] = 3; return g; };
    auto indexOf = [](const char* name) { for (int i = 0; i < (int) phrases().size(); ++i) if (std::string(name) == phrases()[(size_t) i].name) return i + 1; return 0; };
    CHECK(phrases().size() == 105, "%d sequences", (int) phrases().size());
    CHECK((int) phrases().size() <= kMaxPhrases, "more sequences than the parameter can hold");
    std::vector<PhraseStep> junk;
    for (const char* bad : {"", "5", "1o", "1@0", "1@200", "x", "1 2q", "~"}) CHECK(!parsePhrase(bad, junk), "'%s' was accepted", bad);
    for (int i = 0; i < (int) phrases().size(); ++i) {
        const Phrase& ph = phrases()[(size_t) i];
        CHECK(!ph.steps.empty(), "%s cannot be read", ph.name);
        auto g = rig(i + 1); g->e.params[pArpRate] = 5; g->e.params[pArpGate] = ph.gate; // 1/32, so even 64 steps are quick
        for (int n : {57, 60, 64}) g->e.noteOn(n, 0.8f);
        g->render(0.1 + (double) ph.steps.size() / 16.0);
        CHECK(g->e.arpLogCount.load() > 0 && g->finite(4.0f), "%s is silent or runs away", ph.name);
        for (int n : {57, 60, 64}) g->e.noteOff(n);
        g->render(1.0);
        CHECK(g->e.activeVoices() == 0, "%s leaves %d voices sounding", ph.name, g->e.activeVoices());
    }
    { // more keys than a chord step can hold, one key, and the ends of the keyboard
        for (int count : {1, 2, 16}) for (int from : {0, 60, 112}) for (const char* name : {"Pairs Three Deep", "Riff Long Way Round", "Falling over Deep Bass", "Any Note Major"}) {
            auto g = rig(indexOf(name)); g->e.params[pArpRise] = 8; for (int i = 0; i < count; ++i) g->e.noteOn(std::min(127, from + i), 0.8f);
            g->render(1.2); bool ok = true; for (uint32_t i = 0; i < std::min(64u, g->e.arpLogCount.load()); ++i) ok = ok && g->e.arpLog[i].note >= 0 && g->e.arpLog[i].note <= 127;
            CHECK(ok && g->finite(8.0f), "%s with %d keys from %d", name, count, from);
            g->e.params[pArpOn] = 0; g->render(1.0); CHECK(g->e.activeVoices() == 0, "%s with %d keys from %d leaves notes on", name, count, from);
        }
    }
    { // the key moves the fixed notes, not the held ones
        auto notes = [&](int key) { auto g = rig(indexOf("Minor Call")); g->e.params[pPhraseKey] = (float) key; g->e.noteOn(60, 0.8f); g->render(1.9); std::vector<int> v; for (uint32_t i = 0; i < g->e.arpLogCount.load(); ++i) v.push_back(g->e.arpLog[i].note); return v; };
        const auto written = notes(0), inA = notes(10), inC = notes(1);
        CHECK(written.size() == 6 && written[0] == 53 && written == inA, "written in A: starts on %d", written.empty() ? -1 : written[0]);
        bool up = inC.size() == written.size(); for (size_t i = 0; up && i < inC.size(); ++i) up = inC[i] == written[i] + 3;
        CHECK(up, "the key did not move the sequence up to C");
        auto held = [&](int key) { auto g = rig(indexOf("Octave Pulse")); g->e.params[pPhraseKey] = (float) key; g->e.noteOn(61, 0.8f); g->render(0.05); return g->e.arpLog[0].note; };
        CHECK(held(0) == 61 && held(1) == 61, "a held note was moved into the key");
    }
    { // a slide runs into its note without starting it again in the legato voice mode
        auto g = rig(indexOf("Acid Switch")); g->e.params[pVoiceMode] = 2; g->e.params[pArpGate] = 0.2f; g->e.noteOn(48, 0.8f);
        g->render(0.125 * 6.9); // step 6 slides into step 7
        CHECK(g->e.arpLog[g->e.arpLogCount.load() - 1].step == 6 && g->e.activeVoices() == 1, "the slide broke off");
    }
    { // picking a sequence that does not exist falls back to the grid; changing while it runs leaves nothing behind
        auto g = rig(kMaxPhrases); g->e.noteOn(60, 0.8f); g->render(0.3); CHECK(g->e.arpLogCount.load() > 0, "an unknown sequence is silent");
        for (int i = 1; i <= (int) phrases().size(); i += 7) { g->e.params[pPhrase] = (float) i; g->render(0.13); g->e.params[pPhrase] = 0; g->render(0.05); }
        g->e.noteOff(60); g->render(1.0); CHECK(g->e.activeVoices() == 0 && g->finite(4.0f), "switching sequences left notes on");
    }
    { // joining in the middle of a 64-step sequence
        auto g = rig(indexOf("Riff Long Way Round")); g->e.noteOn(60, 0.8f); g->e.setTransport(true, 11.0); g->render(0.02);
        CHECK(g->e.arpLog[0].step == 44, "beat 11 plays step %d, want 44", g->e.arpLog[0].step);
    }
}

// ---- added in 0.10 ----
static double toDb(double x) { return 20 * std::log10(x + 1e-12); }
static void testDrawnFilters() {
    std::printf("filters: the curve in the window is what the sound gets\n");
    const size_t N = 65536; const float fs = 96000;
    for (int type : {ftLadder, ftVowel, ftPhaser, ftPeak}) for (float cut : {0.35f, 0.6f, 0.8f}) for (float res : {0.0f, 0.5f, 0.9f}) {
        const float fc = paramDef(pFltCutoff).fromNorm(cut), g = std::tan(kPi * fc / fs), k = extraAmount(type, res); float vg[3];
        const Vowel v = vowelAt(cut); for (int n = 0; n < 3; ++n) vg[n] = std::tan(kPi * v.hz[n] / fs);
        const ExtraFilter::Coefs q(type, g, k, vg); ExtraFilter x; std::vector<std::complex<double>> a(N); const float in = 1e-3f;
        for (size_t i = 0; i < N; ++i) { const float s = i == 0 ? in : 0.0f; a[i] = (type == ftLadder ? x.ladder(s, q) : type == ftVowel ? x.vowel(s, q) : type == ftPhaser ? x.phaser(s, q) : x.peak(s, q)) / in; }
        fft(a, false); double worst = 0, at = 0;
        for (double f = 40; f < 6000; f *= 1.07) { const size_t b = (size_t) std::lround(f / fs * N); const double fb = (double) b * fs / N, want = filterMagnitude(type, (float) fb, fc, cut, res), got = toDb(std::abs(a[b])); if (want > -40 && std::abs(want - got) > worst) { worst = std::abs(want - got); at = fb; } }
        CHECK(worst < 2.5, "%s cutoff %.0f res %.1f is %.1f dB off at %.0f Hz", filterTypeNames()[(size_t) type].c_str(), fc, res, worst, at);
    }
    for (float res : {0.0f, 0.6f, 1.0f}) { float lo = 99, hi = -99; for (float f = 60; f < 12000; f *= 1.002f) { const float d = filterMagnitude(ftPhaser, f, 700, 0.5f, res); lo = std::min(lo, d); hi = std::max(hi, d); } CHECK(lo < -20 && hi > -1, "phaser at resonance %.1f only runs from %.0f to %.0f dB", res, lo, hi); }
    { // the comb rings at the cutoff, in tune
        Rig g; g.e.params[oscParam(0, oOn)] = 0; g.e.params[pNoiseOn] = 1; g.e.params[pNoiseColor] = 0.5f; g.e.params[pFltOn] = 1; g.e.params[pFltType] = ftComb; g.e.params[pFltCutoff] = 440; g.e.params[pFltRes] = 0.95f;
        g.e.noteOn(60, 1); g.render(3.0); const size_t n = 65536; const auto m = spectrum(g.l.data() + g.l.size() - n, n);
        size_t best = 0; for (size_t i = 200; i < 900; ++i) if (m[i] > m[best]) best = i;
        const double hz = (double) best * SR / (double) n; std::printf("  comb set to 440 Hz rings at %.1f Hz\n", hz); CHECK(std::abs(hz - 440) < 4, "comb rings at %.1f Hz", hz);
    }
    for (double rate : {192000.0, 44100.0, 96000.0, 22050.0}) for (int type = 0; type < kNumFilterTypes; ++type) { // the same engine moved between sample rates, type changed under held notes
        static Rig g; g.e.prepare(rate); g.e.params[pFltOn] = 1; g.e.params[pFltCutoff] = type % 2 ? 20.0f : 20000.0f; g.e.params[pFltRes] = 1; g.e.params[pFltDrive] = 0.5f; g.l.clear(); g.r.clear();
        g.e.noteOn(40, 1); g.e.params[pFltType] = (float) type; g.render(0.05, 61); g.e.params[pFltType] = (float) ((type + 5) % kNumFilterTypes); g.e.params[pFltCutoff] = 700; g.render(0.05, 61);
        CHECK(g.finite(20.0f), "filter %d at %.0f Hz", type, rate);
    }
}
static void testBentEnvelope() {
    std::printf("envelopes: hold and curve\n");
    const float dt = 16.0f / (float) SR;
    for (float c : {-1.0f, -0.5f, 0.3f, 1.0f}) for (float T : {0.05f, 0.5f, 2.0f}) {
        Envelope e; e.gate(true); float t = 0, last = 0, half = 0; bool steady = true;
        while (e.stage == Envelope::Attack && t < 9) { const float v = e.advance(dt, T, T, 0.4f, T, 0, c); steady = steady && v >= last - 1e-5f && v <= 1.0f; last = v; t += dt; if (t < T * 0.5f) half = v; }
        CHECK(std::abs(t - T) < T * 0.03f + dt && steady, "curve %.1f attack %.2f took %.3f", c, T, t);
        CHECK(c > 0 ? half > 0.6f : c < -0.6f ? half < 0.2f : true, "curve %.1f is at %.2f halfway up", c, half);
        t = 0; steady = true; while (e.stage == Envelope::Decay && t < 9) { const float v = e.advance(dt, T, T, 0.4f, T, 0, c); steady = steady && v <= last + 1e-5f && v >= 0.4f - 1e-5f; last = v; t += dt; }
        CHECK(std::abs(t - T) < T * 0.03f + dt && steady, "curve %.1f decay %.2f took %.3f", c, T, t);
        e.gate(false); t = 0; steady = true; while (e.active() && t < 9) { const float v = e.advance(dt, T, T, 0.4f, T, 0, c); steady = steady && v <= last + 1e-5f && v >= 0; last = v; t += dt; }
        CHECK(std::abs(t - T) < T * 0.03f + dt && steady, "curve %.1f release %.2f took %.3f", c, T, t);
    }
    Envelope e; e.gate(true); float t = 0; while (e.advance(dt, 0.01f, 0.1f, 0, 0.1f, 0.25f) >= 0.0f && e.stage != Envelope::Decay && t < 2) t += dt;
    CHECK(std::abs(t - 0.26f) < 0.005f, "hold of 0.25 s after 0.01 s ended at %.3f", t);
    for (float c : {-1.0f, 0.0f, 1.0f}) { Envelope r; r.gate(true); float was = 0, jump = 0; Rng rng; for (int i = 0; i < 60000; ++i) { if (rng.uni() < 0.01f) r.gate(rng.uni() < 0.5f); const float v = r.advance(dt, 0.05f, 0.2f, 0.5f, 0.3f, 0.02f, c); jump = std::max(jump, std::abs(v - was)); was = v; } CHECK(jump < 0.06f && std::isfinite(was), "curve %.0f jumps by %.3f when keys are played again", c, jump); }
}
static void testDrawnLfo() {
    std::printf("LFOs: drawn shapes and once\n");
    float p[kLfoPoints]; for (int i = 0; i < kLfoPoints; ++i) p[i] = hashBipolar((uint32_t) i + 5);
    for (int s : {lsDrawStep, lsDrawLine, lsDrawCurve}) {
        for (int i = 0; i < kLfoPoints; ++i) CHECK(std::abs(lfoShape(s, 3.0 + (i + 1e-6) / 16.0, 0, p) - p[i]) < 1e-3, "shape %d misses point %d", s, i);
        float most = 0; for (int i = 0; i < 10000; ++i) most = std::max(most, std::abs(lfoShape(s, i / 10000.0, 0, p))); CHECK(most <= 1.0f, "shape %d reaches %.3f", s, most);
    }
    CHECK(std::abs(lfoShape(lsDrawLine, 15.5 / 16, 0, p) - 0.5f * (p[15] + p[0])) < 1e-4, "the last line does not lead back to the first point");
    auto cut = [&](bool once) { Rig g; g.e.params[lfoParam(0, lShape)] = lsDrawLine; g.e.params[lfoParam(0, lRate)] = 4; g.e.params[lfoOnceParam(0)] = once; for (int i = 0; i < kLfoPoints; ++i) g.e.params[lfoPointParam(0, i)] = (float) i / 7.5f - 1.0f;
        g.e.params[slotParam(0, sSrc)] = msLfo1; g.e.params[slotParam(0, sDst)] = mdAPos; g.e.params[slotParam(0, sAmt)] = 0.5f; g.e.noteOn(60, 1); float lo = 9, hi = -9; g.render(0.3, 64); for (int i = 0; i < 100; ++i) { g.render(0.005, 64); lo = std::min(lo, g.e.dispPos[0].load()); hi = std::max(hi, g.e.dispPos[0].load()); } return std::make_pair(lo, hi); };
    const auto one = cut(true), round = cut(false); CHECK(one.first > 0.999f, "a one-shot LFO moved on after its end: %.3f", one.first); CHECK(round.first < 0.1f && round.second > 0.9f, "a drawn LFO does not repeat (%.2f to %.2f)", round.first, round.second);
}
static void testNewWarps() {
    std::printf("warps: range, starting point and brightness\n");
    for (int m = wBendOut; m <= wSoftSync; ++m) {
        bool ok = true; float off = 0;
        for (int i = 0; i <= 1000; ++i) for (float w : {0.0f, 0.01f, 0.3f, 0.7f, 1.0f}) { const float p = (float) i / 1000.0f, q = warpPhase(m, p, w); ok = ok && q >= 0 && q <= 1; if (same(w, 0) && i < 1000) off = std::max(off, std::abs(q - p)); }
        CHECK(ok, "warp %d leaves the cycle", m); if (m != wMirror) CHECK(off < 1e-5f, "warp %d changes the wave at zero", m);
        for (int note : {36, 84, 120}) { Rig g; g.e.params[oscParam(0, oPos)] = 0.667f; g.e.params[oscParam(0, oWarpMode)] = (float) m; g.e.params[oscParam(0, oWarp)] = 1; g.e.params[oscParam(0, oUni)] = 5; g.e.noteOn(note, 1); g.render(0.2); double e = 0; for (float x : g.l) e += x * x; CHECK(g.finite(4) && e > 1, "warp %d at note %d", m, note); }
    }
    for (int m = wBendOut; m <= wSoftSync; ++m) for (float w : {0.4f, 1.0f}) { Rig g; g.e.params[oscParam(0, oPos)] = 0.667f; g.e.params[oscParam(0, oWarpMode)] = (float) m; g.e.params[oscParam(0, oWarp)] = w; g.e.noteOn(57, 1); g.render(1.5); double sum = 0, e = 0; for (size_t i = 24000; i < g.l.size(); ++i) { sum += g.l[i]; e += g.l[i] * g.l[i]; } const double n = (double) g.l.size() - 24000; CHECK(std::abs(sum / n) < 0.02 * std::sqrt(e / n), "warp %d at %.1f sits %.3f off centre", m, w, sum / n); }
    auto dirt = [](int m) { Rig g; g.e.params[oscParam(0, oPos)] = 0.667f; g.e.params[oscParam(0, oWarpMode)] = (float) m; g.e.params[oscParam(0, oWarp)] = 0.37f; g.e.noteOn(84, 1); g.render(2.0); const size_t n = 65536; const auto s = spectrum(g.l.data() + 20000, n);
        const double f0 = midiToHz(84) * n / SR; double in = 0, out = 0; for (size_t i = 20; i < (size_t) (n * 0.4); ++i) { const double h = i / f0; (std::abs(h - std::round(h)) * f0 < 6 ? in : out) += s[i] * s[i]; } return 10 * std::log10(out / in); };
    std::printf("  aliasing at C6, dB below the note: sync %.0f, bend %.0f", dirt(wSync), dirt(wBend)); for (int m = wBendOut; m <= wSoftSync; ++m) std::printf(", %s %.0f", warpModeNames(0)[(size_t) m].c_str(), dirt(m)); std::printf("\n");
    CHECK(dirt(wSoftSync) < dirt(wSync), "soft sync is no cleaner than sync"); CHECK(dirt(wBendOut) < dirt(wBend) + 1 && dirt(wSkew) < dirt(wBend) + 1, "a smooth warp aliases more than Bend (%.0f)", dirt(wBend));
}
static void testNewEffects() {
    std::printf("effects: distortion types, squash and tone\n");
    auto rms = [](const std::vector<float>& v, size_t from) { double e = 0; for (size_t i = from; i < v.size(); ++i) e += v[i] * v[i]; return 10 * std::log10(e / (double) (v.size() - from) + 1e-20); };
    double soft = 0;
    for (int t = 0; t < (int) distTypeNames().size(); ++t) for (float d : {0.0f, 0.3f, 1.0f}) { Rig g; g.e.params[pDistOn] = 1; g.e.params[pDistType] = (float) t; g.e.params[pDistDrive] = d; g.e.params[oscParam(0, oPos)] = 0.667f; for (int n : {48, 55, 60}) g.e.noteOn(n, 0.8f); g.render(0.5); const double v = rms(g.l, 4800); if (t == 0) soft = d > 0.2f && d < 0.5f ? v : soft; if (d > 0.2f && d < 0.5f) std::printf("  %-5s at 30%% drive: %+.1f dB against Soft\n", distTypeNames()[(size_t) t].c_str(), v - soft); CHECK(g.finite(3) && v > -45, "distortion %d at %.1f: %.1f dB", t, d, v); }
    auto tone = [&](float hz, float db, float amt, float lo, float hi) { Squash q; q.prepare(48000); Tone e; e.prepare(48000); std::vector<float> l(96000), r; const float a = dbToGain(db); for (size_t i = 0; i < l.size(); ++i) l[i] = a * std::sin(2 * kPi * std::fmod(hz * (float) i / 48000.0f, 1.0f)); r = l; const double was = rms(l, 48000); for (size_t i = 0; i < l.size(); i += 16) { q.process(&l[i], &r[i], 16, amt); e.process(&l[i], &r[i], 16, lo, hi); } return rms(l, 48000) - was; };
    for (float hz : {30.0f, 120.0f, 500.0f, 2500.0f, 9000.0f}) CHECK(std::abs(tone(hz, -25, 1e-4f, 0, 0)) < 0.15, "the three bands do not add up at %.0f Hz: %.2f dB", hz, tone(hz, -25, 1e-4f, 0, 0));
    for (float hz : {60.0f, 600.0f, 6000.0f}) CHECK(tone(hz, -6, 1, 0, 0) < -3 && tone(hz, -45, 1, 0, 0) > 8, "squash at %.0f Hz: loud %+.1f, quiet %+.1f dB", hz, tone(hz, -6, 1, 0, 0), tone(hz, -45, 1, 0, 0));
    CHECK(tone(600, -110, 1, 0, 0) < 5, "squash lifts silence by %.1f dB", tone(600, -110, 1, 0, 0));
    CHECK(tone(30, -20, 0, 12, 0) > 10.5 && tone(30, -20, 0, -12, 0) < -9 && std::abs(tone(12000, -20, 0, 12, 0)) < 0.5, "low tone"); CHECK(tone(16000, -20, 0, 0, 12) > 9 && std::abs(tone(100, -20, 0, 0, 12)) < 0.5, "high tone");
    { Rig g; g.e.params[pSquash] = 1; for (int i = 0; i < 4; ++i) g.e.noteOn(48 + i * 5, 1); g.render(0.5); g.e.allNotesOff(); g.render(4); float tail = 0; for (size_t i = g.l.size() - 4800; i < g.l.size(); ++i) tail = std::max(tail, std::abs(g.l[i])); CHECK(tail < 1e-5f, "squash leaves %.1e after the note", tail); }
}
static void testFxOrder() {
    std::printf("effect order\n");
    std::vector<std::string> seen; for (int i = 0; i < 24; ++i) { const auto o = fxOrderAt(i); unsigned all = 0; for (int u : o) all |= 1u << u; CHECK(all == 15u && fxOrderIndex(o) == i, "order %d", i); seen.push_back(fxOrderNames()[(size_t) i]); }
    std::sort(seen.begin(), seen.end()); CHECK(std::unique(seen.begin(), seen.end()) == seen.end(), "two orders are the same"); CHECK(fxOrderAt(0) == (FxOrder{fxChorus, fxSquash, fxDelay, fxReverb}), "the first order is not the old one");
    auto rig = [](int order) { auto g = std::make_unique<Rig>(); for (int p : {pChOn, pDlOn, pRvOn}) g->e.params[p] = 1; g->e.params[pSquash] = 0.8f; g->e.params[pRvMix] = 0.5f; g->e.params[pFxOrder] = (float) order; g->e.noteOn(60, 1); return g; };
    const auto first = rig(0), last = rig(23); first->render(1.0); last->render(1.0); CHECK(first->l != last->l, "the order makes no difference");
    { // changing it under a held note: finite, no click, and it does take effect
        auto g = rig(0); g->e.params[oscParam(0, oPos)] = 0; g->render(1.0, 64); auto step = [&](size_t from) { float s = 0; for (size_t i = from + 1; i < g->l.size(); ++i) s = std::max(s, std::abs(g->l[i] - g->l[i - 1])); return s; };
        const float usual = step(24000); const size_t at = g->l.size(); for (int i = 0; i < 24; ++i) { g->e.params[pFxOrder] = (float) ((i * 7 + 3) % 24); g->render(0.03, 64); }
        CHECK(g->finite(4) && step(at) < usual * 2.5f, "changing the order clicks: a step of %.3f against %.3f", step(at), usual); std::printf("  largest step while changing %.3f, before %.3f\n", step(at), usual);
    }
}
static void testNoiseTypes() {
    std::printf("noise types\n");
    double white = 0;
    for (int t = 0; t < (int) noiseTypeNames().size(); ++t) for (double rate : {48000.0, 96000.0}) for (int note : {36, 60, 96}) {
        Rig g; g.e.prepare(rate); g.e.params[oscParam(0, oOn)] = 0; g.e.params[pNoiseOn] = 1; g.e.params[pNoiseLevel] = 0.7f; g.e.params[pNoiseColor] = 0.5f; g.e.params[pNoiseType] = (float) t; g.e.noteOn(note, 1); g.render(2.0);
        double e = 0, sum = 0; for (float x : g.l) { e += x * x; sum += x; } const double n = (double) g.l.size(), db = 10 * std::log10(e / n + 1e-20); if (t == 0 && note == 60 && rate < 50000) white = db;
        if (note == 60) std::printf("  %-8s at %.0f Hz %6.1f dB\n", noiseTypeNames()[(size_t) t].c_str(), rate, db);
        CHECK(g.finite(3) && (t == ntWhite || std::abs(db - white) < 9), "noise %d at note %d: %.1f dB, white is %.1f", t, note, db, white); CHECK(std::abs(sum / n) < 0.15 * std::sqrt(e / n), "noise %d has an offset", t);
    }
}
static void testExport() {
    std::printf("export: a table written as WAV reads back the same\n");
    for (int i : {0, 8, 40, 85}) { const auto bytes = encodeWavetable(*table(i)); WavData w; std::string err; CHECK(parseWav(bytes.data(), bytes.size(), w, err) && w.clmFrameSize == 2048, "table %d: %s", i, err.c_str()); std::vector<float> fr; const int n = framesFromSamples(w, fr); bool eq = n == table(i)->numFrames; for (int f = 0; eq && f < n; ++f) eq = std::equal(fr.begin() + f * 2048, fr.begin() + (f + 1) * 2048, table(i)->frame(0, f)); CHECK(eq, "table %d came back different", i);
        const uint32_t riff = (uint32_t) bytes[4] | (uint32_t) bytes[5] << 8 | (uint32_t) bytes[6] << 16 | (uint32_t) bytes[7] << 24; CHECK(riff + 8 == bytes.size(), "RIFF size is wrong"); }
}
static void testMoreFilters() {
    std::printf("filters: 6 dB, morphing, hollow comb, ring and reduce\n");
    const size_t N = 65536; const float fs = 96000;
    for (int type : {ftLp6, ftHp6, ftMorph12, ftMorph24}) for (float cut : {0.35f, 0.6f, 0.8f}) for (float res : {0.0f, 0.5f, 0.9f}) for (float morph : {0.0f, 0.25f, 0.5f, 0.8f, 1.0f}) {
        if (!isMorph(type) && morph > 0) continue;
        const float fc = paramDef(pFltCutoff).fromNorm(cut), g = std::tan(kPi * fc / fs), k = extraAmount(type, res);
        const ExtraFilter::Coefs q(type, g, k, nullptr, nullptr, morph); ExtraFilter x; std::vector<std::complex<double>> a(N); const float in = 1e-3f;
        for (size_t i = 0; i < N; ++i) { const float s = i == 0 ? in : 0.0f; a[i] = (type == ftLp6 ? x.lp6(s, q) : type == ftHp6 ? x.hp6(s, q) : type == ftMorph12 ? x.morph12(s, q) : x.morph24(s, q)) / in; }
        fft(a, false); double worst = 0, at = 0;
        for (double f = 40; f < 6000; f *= 1.07) { const size_t b = (size_t) std::lround(f / fs * N); const double fb = (double) b * fs / N, want = filterMagnitude(type, (float) fb, fc, cut, res, morph), got = toDb(std::abs(a[b])); if (want > -40 && std::abs(want - got) > worst) { worst = std::abs(want - got); at = fb; } }
        CHECK(worst < 2.5, "%s cutoff %.0f res %.1f morph %.2f is %.1f dB off at %.0f Hz", filterTypeNames()[(size_t) type].c_str(), fc, res, morph, worst, at);
    }
    for (float f : {100.0f, 1000.0f, 8000.0f}) for (float res : {0.1f, 0.7f}) { // the ends and the middle of a morph are the plain filters
        CHECK(std::abs(filterMagnitude(ftMorph12, f, 1000, 0.5f, res, 0.0f) - filterMagnitude(ftLp12, f, 1000, 0.5f, res)) < 0.01f, "morph at 0 is not the low pass at %.0f Hz", f);
        CHECK(std::abs(filterMagnitude(ftMorph12, f, 1000, 0.5f, res, 0.5f) - filterMagnitude(ftBp12, f, 1000, 0.5f, res)) < 0.01f, "morph at half is not the band pass at %.0f Hz", f);
        CHECK(std::abs(filterMagnitude(ftMorph24, f, 1000, 0.5f, res, 1.0f) - filterMagnitude(ftHp24, f, 1000, 0.5f, res)) < 0.01f, "morph 24 at 1 is not the high pass at %.0f Hz", f);
    }
    { // in the engine, Morph moves the weight from the bottom to the top, and a routing can move it
        auto tilt = [](float morph, float routed) { Rig g; g.e.params[oscParam(0, oPos)] = 0.667f; g.e.params[pFltOn] = 1; g.e.params[pFltType] = ftMorph12; g.e.params[pFltCutoff] = 1000; g.e.params[pFltMorph] = morph;
            if (routed != 0) { g.e.params[pMacroBase] = 1; g.e.params[slotParam(0, sSrc)] = msMacro1; g.e.params[slotParam(0, sDst)] = mdMorph; g.e.params[slotParam(0, sAmt)] = routed; }
            g.e.noteOn(45, 1); g.render(1.5); const size_t n = 32768; const auto m = spectrum(g.l.data() + g.l.size() - n, n); double lo = 0, hi = 0;
            for (size_t i = 20; i < n / 2; ++i) { const double hz = (double) i * SR / (double) n; (hz < 500 ? lo : hz > 3000 ? hi : lo) += hz < 500 || hz > 3000 ? m[i] * m[i] : 0.0; }
            return toDb(std::sqrt(hi / (lo + 1e-30))); };
        const double low = tilt(0, 0), high = tilt(1, 0), moved = tilt(0, 1); std::printf("  morph: highs against lows %.1f dB at 0, %.1f dB at 1, %.1f dB when a macro moves it\n", low, high, moved);
        CHECK(high > low + 30, "morph does not move from low to high (%.1f to %.1f dB)", low, high); CHECK(std::abs(moved - high) < 1.0, "a routing to Filter morph gives %.1f dB, the knob %.1f", moved, high);
    }
    { // the hollow comb rings at the cutoff and its odd multiples, and is quiet at the even ones
        Rig g; g.e.params[oscParam(0, oOn)] = 0; g.e.params[pNoiseOn] = 1; g.e.params[pNoiseColor] = 0.5f; g.e.params[pFltOn] = 1; g.e.params[pFltType] = ftCombNeg; g.e.params[pFltCutoff] = 440; g.e.params[pFltRes] = 0.95f;
        g.e.noteOn(60, 1); g.render(3.0); const size_t n = 65536; const auto m = spectrum(g.l.data() + g.l.size() - n, n);
        size_t best = 0; for (size_t i = 200; i < 900; ++i) if (m[i] > m[best]) best = i;
        auto around = [&](double hz) { double s = 0; for (size_t i = (size_t) ((hz - 15) * n / SR); i < (size_t) ((hz + 15) * n / SR); ++i) s += m[i] * m[i]; return toDb(std::sqrt(s)); };
        const double hz = (double) best * SR / (double) n, odd = around(1320), even = around(880); std::printf("  hollow comb set to 440 Hz rings at %.1f Hz; 1320 Hz is %.0f dB above 880 Hz\n", hz, odd - even);
        CHECK(std::abs(hz - 440) < 4, "hollow comb rings at %.1f Hz", hz); CHECK(odd > even + 12, "hollow comb: odd multiple only %.1f dB above the even one", odd - even);
        for (float f : {440.0f, 880.0f, 1320.0f}) CHECK((filterMagnitude(ftCombNeg, f, 440, 0.5f, 0.9f) > 0) == (f != 880.0f), "the drawn hollow comb is wrong at %.0f Hz", f);
    }
    { // ring: a steady sine that keeps its size and its pitch
        const float inc = 1000.0f / 96000.0f; const ExtraFilter::Coefs q(ftRing, 0.1f, 1.0f, nullptr, nullptr, inc); ExtraFilter x; float lo = 9, hi = -9, last = 0; int ups = 0; const int n = 960000;
        for (int i = 0; i < n; ++i) { const float y = x.ring(1.0f, q); if (i > n - 9600) { lo = std::min(lo, y); hi = std::max(hi, y); } if (last < 0 && y >= 0) ++ups; last = y; }
        std::printf("  ring: after 10 s the sine runs %.4f to %.4f, %d cycles\n", lo, hi, ups); CHECK(std::abs(hi - 1) < 0.002f && std::abs(lo + 1) < 0.002f, "ring's sine drifted to %.4f..%.4f", lo, hi); CHECK(std::abs(ups - 10000) <= 2, "ring made %d cycles in 10 s at 1 kHz", ups);
        const ExtraFilter::Coefs dry(ftRing, 0.1f, 0.0f, nullptr, nullptr, inc); ExtraFilter d; bool same1 = true; for (int i = 0; i < 100; ++i) same1 = same1 && d.ring(0.3f, dry) == 0.3f; CHECK(same1, "ring with resonance at 0 changes the sound");
    }
    { // reduce: a new value only every so often
        const ExtraFilter::Coefs q(ftReduce, 0.1f, 0.0f, nullptr, nullptr, 0.125f); ExtraFilter x; int changes = 0; float last = -1;
        for (int i = 0; i < 800; ++i) { const float y = x.reduce((float) i, q); if (y != last) { ++changes; last = y; } } CHECK(changes == 100, "reduce at an eighth of the rate changed %d times in 800 samples", changes);
        ExtraFilter z; CHECK(z.reduce(0.7f, q) == 0.7f, "reduce is silent at the start of a note");
    }
    for (int type = ftLp6; type < kNumFilterTypes; ++type) { // each one passes sound, stays in bounds and is different from the filter being off
        Rig g; g.e.params[oscParam(0, oPos)] = 0.667f; g.e.params[pFltOn] = 1; g.e.params[pFltType] = (float) type; g.e.params[pFltCutoff] = 900; g.e.params[pFltRes] = 0.6f; g.e.params[pFltMorph] = 0.5f; g.e.noteOn(48, 1); g.render(0.5);
        Rig off; off.e.params[oscParam(0, oPos)] = 0.667f; off.e.noteOn(48, 1); off.render(0.5); double e = 0, d = 0; for (size_t i = 0; i < g.l.size(); ++i) { e += g.l[i] * g.l[i]; d += (g.l[i] - off.l[i]) * (g.l[i] - off.l[i]); }
        CHECK(g.finite(4.0f) && e > 1e-3 && d > 1e-3, "%s: energy %.4f, difference from no filter %.4f", filterTypeNames()[(size_t) type].c_str(), e, d);
    }
    CHECK((int) filterTypeNames().size() == kNumFilterTypes, "%d filter names for %d types", (int) filterTypeNames().size(), (int) kNumFilterTypes);
    CHECK((int) modDestNames().size() == kNumModDests, "%d destination names for %d destinations", (int) modDestNames().size(), (int) kNumModDests);
}
static void testFreeLfo() {
    std::printf("LFOs: drawn points moved in time\n");
    float p[kLfoPoints], grid[kLfoPoints], raw[kLfoPoints], t[kLfoPoints]; for (int i = 0; i < kLfoPoints; ++i) { p[i] = hashBipolar((uint32_t) i + 5); grid[i] = lfoGridTime(i); raw[i] = (float) (i * i) / 256.0f; }
    CHECK(!lfoTimes(grid, t), "evenly spaced points count as moved");
    for (int s : {lsDrawStep, lsDrawLine, lsDrawCurve}) { float worst = 0; for (int i = 0; i < 4000; ++i) worst = std::max(worst, std::abs(lfoShape(s, i / 4000.0, 0, p) - lfoShape(s, i / 4000.0, 0, p, grid))); CHECK(worst < 1e-4f, "shape %d differs by %.5f when its even spacing is spelled out", s, worst); }
    CHECK(lfoTimes(raw, t), "moved points count as evenly spaced");
    for (int s : {lsDrawStep, lsDrawLine, lsDrawCurve}) {
        for (int i = 0; i < kLfoPoints; ++i) CHECK(std::abs(lfoShape(s, 2.0 + t[i] + 1e-6, 0, p, t) - p[i]) < 2e-3, "shape %d misses moved point %d", s, i);
        float most = 0; for (int i = 0; i < 10000; ++i) most = std::max(most, std::abs(lfoShape(s, i / 10000.0, 0, p, t))); CHECK(most <= 1.0f, "shape %d reaches %.3f", s, most);
    }
    CHECK(std::abs(lfoShape(lsDrawLine, 0.5 * (t[9] + t[10]), 0, p, t) - 0.5f * (p[9] + p[10])) < 1e-4, "halfway between two moved points is not halfway between their levels");
    CHECK(std::abs(lfoShape(lsDrawLine, 0.5 * (t[15] + 1.0), 0, p, t) - 0.5f * (p[15] + p[0])) < 1e-4, "the last moved line does not lead back to the first point");
    CHECK(lfoShape(lsDrawStep, 0.5 * (t[9] + t[10]), 0, p, t) == p[9], "a moved step does not hold its level");
    { float late[kLfoPoints], o[kLfoPoints]; for (int i = 0; i < kLfoPoints; ++i) late[i] = 0.25f + lfoGridTime(i) * 0.5f; lfoTimes(late, o); // nothing sits at the start: the stretch before the first point belongs to the last
        CHECK(std::abs(lfoShape(lsDrawLine, 0.125, 0, p, o) - (p[15] + (p[0] - p[15]) * ((1.125f - o[15]) / (o[0] + 1.0f - o[15])))) < 1e-4, "before the first point is not on the way round from the last"); }
    { float mess[kLfoPoints] = {0.5f, 0.2f, 0.9f, 0.1f, 2.0f, -1.0f, 0.95f, 0.3f, 0.3f, 0.3f, 0.99f, 0.5f, 1.0f, 1.0f, 0.0f, 0.7f}, o[kLfoPoints]; lfoTimes(mess, o); bool ordered = true; for (int i = 1; i < kLfoPoints; ++i) ordered = ordered && o[i] >= o[i - 1] && o[i] < 1.0f;
        CHECK(ordered, "times out of order stay out of order"); bool ok = true; for (int s : {lsDrawStep, lsDrawLine, lsDrawCurve}) for (int i = 0; i < 5000; ++i) { const float y = lfoShape(s, i / 5000.0, 0, p, o); ok = ok && std::isfinite(y) && std::abs(y) <= 1.0f; } CHECK(ok, "points on top of each other give a value out of range"); }
    CHECK(lfoOncePhase(lsDrawLine, 0.99, t) == (double) t[15] && lfoOncePhase(lsDrawLine, 0.99) == 15.0 / 16.0, "a one-shot does not stop at its last point");
    auto swing = [&](bool moved) { Rig g; g.e.params[lfoParam(0, lShape)] = lsDrawStep; g.e.params[lfoParam(0, lRate)] = 2; for (int i = 0; i < kLfoPoints; ++i) { g.e.params[lfoPointParam(0, i)] = i < 8 ? -1.0f : 1.0f; if (moved) g.e.params[lfoTimeParam(0, i)] = i < 8 ? (float) i / 64.0f : 0.875f + (float) (i - 8) / 64.0f; }
        g.e.params[slotParam(0, sSrc)] = msLfo1; g.e.params[slotParam(0, sDst)] = mdAPos; g.e.params[slotParam(0, sAmt)] = 0.5f; g.e.noteOn(60, 1); int low = 0; for (int i = 0; i < 400; ++i) { g.render(0.005, 64); low += g.e.dispPos[0].load() < 0.5f; } return low / 400.0; };
    const double even = swing(false), late = swing(true); std::printf("  low for %.0f%% of the cycle evenly spaced, %.0f%% with the rise moved late\n", even * 100, late * 100);
    CHECK(std::abs(even - 0.5) < 0.06 && late > 0.72, "moving points in time changed the low share from %.2f to %.2f", even, late);
}
static void testUnison16() {
    std::printf("unison: up to 16 voices\n");
    auto level = [](int uni) { Rig g; g.e.params[oscParam(0, oPos)] = 0.667f; g.e.params[oscParam(0, oUni)] = (float) uni; g.e.params[oscParam(0, oDetune)] = 0.4f; g.e.params[oscParam(0, oWidth)] = 1; g.e.params[oscParam(0, oPhaseRand)] = 1; g.e.noteOn(57, 1); g.render(2.0);
        double e = 0, side = 0; for (size_t i = g.l.size() / 2; i < g.l.size(); ++i) { e += g.l[i] * g.l[i] + g.r[i] * g.r[i]; side += (g.l[i] - g.r[i]) * (g.l[i] - g.r[i]); } CHECK(g.finite(2.0f), "%d voices ran out of bounds", uni); return std::make_pair(toDb(std::sqrt(e)), side / e); };
    const auto one = level(1), eight = level(8), sixteen = level(16); std::printf("  level against one voice: 8 voices %+.1f dB, 16 voices %+.1f dB; stereo share %.2f and %.2f\n", eight.first - one.first, sixteen.first - one.first, eight.second, sixteen.second);
    CHECK(std::abs(sixteen.first - eight.first) < 1.5, "16 voices are %.1f dB from 8", sixteen.first - eight.first); CHECK(sixteen.second > 0.1, "16 voices are not spread (%.3f)", sixteen.second);
    { // sixteen separate pitches
        Rig g; g.e.params[oscParam(0, oTable)] = 0; g.e.params[oscParam(0, oPos)] = 0; g.e.params[oscParam(0, oUni)] = 16; g.e.params[oscParam(0, oDetune)] = 1; g.e.params[oscParam(0, oBlend)] = 0.5f; g.e.noteOn(81, 1); g.render(6.0);
        const size_t n = 262144; const auto m = spectrum(g.l.data() + g.l.size() - n, n); double top = 0; for (size_t i = 0; i < n / 2; ++i) top = std::max(top, m[i]); int peaks = 0;
        for (size_t i = (size_t) (800.0 * n / SR); i < (size_t) (960.0 * n / SR); ++i) if (m[i] > 0.05 * top && m[i] > m[i - 1] && m[i] >= m[i + 1] && m[i] > m[i - 2] && m[i] >= m[i + 2]) ++peaks;
        std::printf("  %d separate pitches around the note\n", peaks); CHECK(peaks == 16, "%d pitches from 16 voices", peaks);
    }
    CHECK(paramDef(oscParam(0, oUni)).max == 16.0f && paramDef(oscParam(2, oUni)).max == 16.0f, "the unison row stops at %.0f", paramDef(oscParam(0, oUni)).max);
}
static void testTableEdit() {
    std::printf("wavetable editing\n");
    const int N = TableEdit::N; TableEdit e; float h[TableEdit::kBars];
    CHECK(e.count == 1, "a new table has %d frames", e.count);
    e.harmonics(0, h); CHECK(std::abs(h[0] - 1) < 1e-3f && h[1] < 1e-4f && h[7] < 1e-4f, "a new table is not a sine: %.4f %.5f", h[0], h[1]);
    e.shape(0, TableEdit::Saw); e.harmonics(0, h); for (int k : {1, 2, 5, 20, 64}) CHECK(std::abs(h[k - 1] - 2.0f / (kPi * (float) k)) < 0.004f, "saw harmonic %d is %.4f", k, h[k - 1]);
    e.shape(0, TableEdit::Square); e.harmonics(0, h); CHECK(std::abs(h[0] - 4.0f / kPi) < 0.004f && h[1] < 1e-3f && std::abs(h[2] - 4.0f / (3 * kPi)) < 0.004f, "square harmonics %.4f %.4f %.4f", h[0], h[1], h[2]);
    e.shape(0, TableEdit::Triangle); e.harmonics(0, h); CHECK(std::abs(h[0] - 8.0f / (kPi * kPi)) < 0.004f && h[1] < 1e-3f, "triangle harmonics %.4f %.4f", h[0], h[1]);
    // one harmonic at a time: the others stay, and it keeps its place in the cycle
    e.shape(0, TableEdit::Saw); float before[TableEdit::kBars]; e.harmonics(0, before); const std::vector<float> saw(e.frame(0), e.frame(0) + N);
    e.setHarmonic(0, 3, 0.5f); e.harmonics(0, h); float off = 0; for (int k = 1; k <= TableEdit::kBars; ++k) if (k != 3) off = std::max(off, std::abs(h[k - 1] - before[k - 1]));
    CHECK(std::abs(h[2] - 0.5f) < 1e-4f && off < 1e-4f, "setting harmonic 3 gave %.4f and moved another by %.5f", h[2], off);
    e.setHarmonic(0, 3, before[2]); float back = 0; for (int i = 0; i < N; ++i) back = std::max(back, std::abs(e.frame(0)[i] - saw[(size_t) i])); CHECK(back < 1e-4f, "putting a harmonic back leaves the wave %.5f out", back);
    e.setHarmonic(0, 3, 0); e.harmonics(0, h); CHECK(h[2] < 1e-5f, "a harmonic set to nothing is %.5f", h[2]);
    e.setHarmonic(0, 3, 0.25f); e.harmonics(0, h); CHECK(std::abs(h[2] - 0.25f) < 1e-4f, "a silent harmonic brought back is %.4f", h[2]);
    { TableEdit s; s.setHarmonic(0, 1, 0); s.setHarmonic(0, 4, 1); CHECK(std::abs(s.frame(0)[N / 16] - 1) < 0.01f && std::abs(s.frame(0)[0]) < 0.01f, "a harmonic from silence is not a sine (%.3f at its crest)", s.frame(0)[N / 16]); }
    for (float bar : {0.0f, 0.1f, 0.5f, 0.9f, 1.0f}) CHECK(std::abs(TableEdit::barFor(TableEdit::ampFor(bar)) - bar) < 1e-4f, "bar height %.2f does not come back", bar);
    CHECK(TableEdit::ampFor(1) == 1.0f && TableEdit::ampFor(0) == 0.0f && std::abs(TableEdit::ampFor(0.5f) - 0.0316f) < 1e-3f, "bar heights mean the wrong levels");
    // drawing
    TableEdit d; d.draw(0, 0.25f, -1, 0.75f, 1); CHECK(std::abs(d.frame(0)[N / 2]) < 0.01f && std::abs(d.frame(0)[N / 4] + 1) < 0.01f && std::abs(d.frame(0)[3 * N / 4] - 1) < 0.01f, "a stroke misses its ends or its middle");
    CHECK(std::abs(d.frame(0)[N / 8] - std::sin(2 * kPi * (N / 8 + 0.5f) / N)) < 1e-4f, "a stroke changed samples outside it");
    d.draw(0, 0.9f, 0.5f, 0.6f, 0.5f); CHECK(std::abs(d.frame(0)[(int) (0.8f * N)] - 0.5f) < 1e-6f, "a stroke drawn right to left is lost");
    d.draw(0, -3, 9, 7, -9); bool in = true; for (int i = 0; i < N; ++i) in = in && std::abs(d.frame(0)[i]) <= 1.0f; CHECK(in, "a stroke off the edges leaves samples out of range");
    d.draw(5, 0, 0, 1, 1); d.shape(-1, 0); d.setHarmonic(3, 1, 1); d.smooth(9); CHECK(d.count == 1, "an edit to a frame that is not there did something");
    // whole-frame tools
    TableEdit w; w.shape(0, TableEdit::Saw); const float first = w.frame(0)[10]; w.invert(0); CHECK(std::abs(w.frame(0)[10] + first) < 1e-6f, "invert"); w.reverse(0); CHECK(std::abs(w.frame(0)[N - 11] + first) < 1e-6f, "reverse");
    w.shape(0, TableEdit::Square); w.harmonics(0, before); w.smooth(0); w.harmonics(0, h); CHECK(h[0] > 0.99f * before[0] && h[62] < 0.5f * before[62], "smooth: harmonic 1 %.3f of what it was, harmonic 63 %.3f", h[0] / before[0], h[62] / before[62]);
    for (int i = 0; i < N; ++i) w.frame(0)[i] *= 0.2f; w.normalise(0); float pk = 0; for (int i = 0; i < N; ++i) pk = std::max(pk, std::abs(w.frame(0)[i])); CHECK(std::abs(pk - 1) < 1e-5f, "normalise leaves the peak at %.3f", pk);
    // frames
    TableEdit f; f.shape(0, TableEdit::Sine); CHECK(f.addFrame(0) == 1 && f.count == 2, "a frame was not added"); f.shape(1, TableEdit::Saw); CHECK(f.addFrame(0) == 1 && f.count == 3 && std::abs(f.frame(2)[100] - (1 - 2 * 100.5f / N)) < 1e-5f, "a frame added in the middle moved the wrong ones");
    f.addFrame(1); f.addFrame(1); f.blend(0, 4); for (int i : {100, 700, 1500}) CHECK(std::abs(f.frame(2)[i] - 0.5f * (f.frame(0)[i] + f.frame(4)[i])) < 1e-5f, "the middle of a blend is not halfway at sample %d", i);
    CHECK(f.removeFrame(1) && f.count == 4, "a frame was not removed"); TableEdit one; CHECK(!one.removeFrame(0) && one.count == 1, "the last frame can be removed");
    { TableEdit full; full.resize(Wavetable::kMaxFrames); CHECK(full.count == Wavetable::kMaxFrames && full.addFrame(3) == -1 && full.count == Wavetable::kMaxFrames, "a full table takes another frame"); }
    { TableEdit r; r.addFrame(0); r.shape(1, TableEdit::Saw); r.resize(9); CHECK(r.count == 9 && std::abs(r.frame(4)[300] - 0.5f * (r.frame(0)[300] + r.frame(8)[300])) < 1e-5f && std::abs(r.frame(8)[300] - (1 - 2 * 300.5f / N)) < 1e-5f, "more frames do not keep the sweep"); r.resize(2); CHECK(r.count == 2 && std::abs(r.frame(1)[300] - (1 - 2 * 300.5f / N)) < 1e-5f, "fewer frames lose the last one"); }
    // what plays is what was edited: through a table and back, and through the engine
    { TableEdit a; a.addFrame(0); a.shape(1, TableEdit::Triangle); a.setHarmonic(1, 5, 0.3f); a.normalise(1); const auto t = a.build("made"); CHECK(t->numFrames == 2 && t->name == "made", "the built table has %d frames", t->numFrames);
      TableEdit b(*t); float worst = 0; for (int i = 0; i < 2 * N; ++i) worst = std::max(worst, std::abs(a.frames[(size_t) i] - b.frames[(size_t) i])); CHECK(b.count == 2 && worst < 0.01f, "a table read back for editing is %.4f out", worst);
      TableEdit only; for (int k = 1; k <= 12; ++k) only.setHarmonic(0, k, k == 7 ? 1.0f : 0.0f); const auto seven = only.build("seven"); Rig g; g.e.setWavetable(0, seven.get()); g.e.noteOn(45, 1); g.render(1.0);
      const size_t n = 32768; const double f7 = partial(g.l.data() + g.l.size() - n, n, 110.0 * 7), f1 = partial(g.l.data() + g.l.size() - n, n, 110.0), f6 = partial(g.l.data() + g.l.size() - n, n, 110.0 * 6);
      std::printf("  a table with only harmonic 7: 770 Hz is %.0f dB above 110 Hz and %.0f dB above 660 Hz\n", toDb(f7) - toDb(f1), toDb(f7) - toDb(f6)); CHECK(toDb(f7) > toDb(f1) + 60 && toDb(f7) > toDb(f6) + 60, "the edited table does not play as drawn"); }
}
// The factory patches go through finishPatch() after they are written. That must leave each one sounding as written
// until a control is moved, and leave no macro, no mod wheel and no aftertouch without something to do.
static void testPatchControls() {
    std::printf("factory patches: every macro, the mod wheel, aftertouch and slide\n");
    static std::vector<std::unique_ptr<Wavetable>> tabs; if (tabs.empty()) for (int i = 0; i < (int) tableNames().size(); ++i) tabs.push_back(makeFactoryTable(i));
    auto play = [](const float* params, double seconds, const float* macro, float wheel, float touch, float slide = 0) {
        auto e = std::make_unique<Engine>(); e->prepare(48000); std::copy(params, params + kNumParams, e->params); for (int m = 0; m < kNumMacros; ++m) e->params[pMacroBase + m] = macro[m];
        for (int o = 0; o < kNumOscs; ++o) e->setWavetable(o, tabs[(size_t) e->params[oscParam(o, oTable)]].get());
        e->setTempo(120); e->modWheel(wheel); e->aftertouch(touch); e->slide(slide); const int n = (int) (48000 * seconds); std::vector<float> out((size_t) n * 2);
        e->noteOn(48, 0.8f); e->noteOn(55, 0.8f);
        for (int at = 0; at < n; at += 128) { if (at == (n * 3 / 4) / 128 * 128) { e->noteOff(48); e->noteOff(55); } e->process(out.data() + at, out.data() + n + at, std::min(128, n - at)); }
        return out;
    };
    const auto& fin = factoryPatches(); const auto& raw = writtenPatches(); const int count = (int) fin.size();
    std::vector<float> restDiff((size_t) count, 0.0f); std::vector<std::array<double, 7>> moved((size_t) count); std::atomic<int> next{0};
    auto work = [&] { for (int i; (i = next++) < count;) {
        float a[kNumParams], b[kNumParams]; const float none[kNumMacros] = {}; patchParams(raw[(size_t) i], a); patchParams(fin[(size_t) i], b); a[pMaster] = b[pMaster] = -6;
        const auto x = play(a, 1.5, none, 0, 0), y = play(b, 1.5, none, 0, 0); for (size_t k = 0; k < x.size(); ++k) restDiff[(size_t) i] = std::max(restDiff[(size_t) i], std::abs(x[k] - y[k]));
        const auto base = play(b, 2.5, none, 0, 0); double energy = 1e-30; for (float s : base) energy += (double) s * s;
        for (int c = 0; c < 7; ++c) { float m[kNumMacros] = {}; if (c < kNumMacros) m[c] = 1; const auto z = play(b, 2.5, m, c == 4 ? 1.0f : 0.0f, c == 5 ? 1.0f : 0.0f, c == 6 ? 1.0f : 0.0f); double d = 0; for (size_t k = 0; k < z.size(); ++k) d += (double) (z[k] - base[k]) * (z[k] - base[k]); moved[(size_t) i][(size_t) c] = d / energy; }
    } };
    std::vector<std::thread> pool; for (unsigned t = 0; t < std::max(2u, std::min(6u, std::thread::hardware_concurrency())); ++t) pool.emplace_back(work); for (auto& t : pool) t.join();
    static const char* names[7] = {"macro 1", "macro 2", "macro 3", "macro 4", "the mod wheel", "aftertouch", "slide"}; int changed = 0, dead = 0; double least = 1e30;
    for (int i = 0; i < count; ++i) {
        CHECK(restDiff[(size_t) i] == 0.0f, "%s: finishing changed it at rest by %.2e", fin[(size_t) i].name, restDiff[(size_t) i]); changed += restDiff[(size_t) i] != 0.0f;
        if (std::string(fin[(size_t) i].category) == "Init") continue;
        for (int c = 0; c < 7; ++c) { const double d = moved[(size_t) i][(size_t) c]; CHECK(d > 1e-4, "%s: %s does nothing (%.1e of the sound)", fin[(size_t) i].name, names[c], d); dead += d <= 1e-4; least = std::min(least, d); }
    }
    std::printf("  %d patches: %d changed at rest, %d controls doing nothing, the weakest moves %.1f dB of the sound\n", count, changed, dead, 10 * std::log10(least));
}

// ---- added in 0.12 ----
static void testTwoFilters() {
    std::printf("two filters: one after the other, and side by side\n");
    struct Set { int on1, type1; float cut1; int on2, type2; float cut2; int route; };
    auto play = [](const Set& s, float macroToCut2 = 0) { auto g = std::make_unique<Rig>(); auto& p = g->e.params; p[oscParam(0, oPos)] = 0.667f;
        p[pFltOn] = (float) s.on1; p[pFltType] = (float) s.type1; p[pFltCutoff] = s.cut1; p[pFlt2On] = (float) s.on2; p[pFlt2Type] = (float) s.type2; p[pFlt2Cutoff] = s.cut2; p[pFltRoute] = (float) s.route;
        if (macroToCut2 != 0) { p[pMacroBase] = 1; p[slotParam(0, sSrc)] = msMacro1; p[slotParam(0, sDst)] = mdCutoff2; p[slotParam(0, sAmt)] = macroToCut2; }
        g->e.noteOn(45, 1); g->render(1.5); return g; };
    const size_t n = 32768; auto part = [&](const std::unique_ptr<Rig>& g, double hz) { return toDb(partial(g->l.data() + g->l.size() - n, n, hz)); };
    const auto dry = play({0, 0, 0, 0, 0, 0, 0}), lowOnly = play({1, ftLp24, 2000, 0, 0, 0, 0}), highOnly = play({1, ftHp24, 500, 0, 0, 0, 0});
    { // in a row: what the second does to each harmonic comes on top of what the first did
        const auto both = play({1, ftLp24, 2000, 1, ftHp24, 500, 0});
        for (double hz : {110.0, 330.0, 1100.0, 3300.0}) { const double want = part(lowOnly, hz) + part(highOnly, hz) - part(dry, hz), got = part(both, hz); CHECK(std::abs(want - got) < 1.0, "in a row, %.0f Hz is %.1f dB and should be %.1f", hz, got, want); }
        std::printf("  in a row, low pass 2 kHz then high pass 500 Hz: 110 Hz %.1f dB, 1100 Hz %.1f dB, 5500 Hz %.1f dB against the plain wave\n", part(both, 110) - part(dry, 110), part(both, 1100) - part(dry, 1100), part(both, 5500) - part(dry, 5500));
    }
    { // side by side: the bottom comes from one, the top from the other, and the middle is gone
        const auto lo = play({1, ftLp24, 300, 0, 0, 0, 0}), hi = play({1, ftHp24, 4000, 0, 0, 0, 0}), both = play({1, ftLp24, 300, 1, ftHp24, 4000, 1});
        CHECK(std::abs(part(both, 110) - part(lo, 110)) < 1.0, "side by side, the bottom is %.1f dB off", part(both, 110) - part(lo, 110));
        CHECK(std::abs(part(both, 8800) - part(hi, 8800)) < 1.0, "side by side, the top is %.1f dB off", part(both, 8800) - part(hi, 8800));
        CHECK(part(both, 1100) < part(dry, 1100) - 18, "side by side, the middle is only %.1f dB down", part(dry, 1100) - part(both, 1100));
        std::printf("  side by side, low pass 300 Hz with high pass 4 kHz: 110 Hz %.1f dB, 1100 Hz %.1f dB, 8800 Hz %.1f dB against the plain wave\n", part(both, 110) - part(dry, 110), part(both, 1100) - part(dry, 1100), part(both, 8800) - part(dry, 8800));
    }
    { // the second alone is the same filter as the first alone, whichever way they are joined
        for (int route : {0, 1}) for (int type : {(int) ftLp24, (int) ftBp12, (int) ftNotch, (int) ftLadder, (int) ftMorph12}) {
            const auto one = play({1, type, 900, 0, 0, 0, 0}), two = play({0, 0, 0, 1, type, 900, route}); float worst = 0; for (size_t i = 0; i < one->l.size(); ++i) worst = std::max(worst, std::abs(one->l[i] - two->l[i]));
            CHECK(worst < 2e-4f, "%s alone in the second place differs by %.2e", filterTypeNames()[(size_t) type].c_str(), worst);
        }
    }
    { // a routing reaches the second filter's cutoff
        const auto shut = play({0, 0, 0, 1, ftLp24, 300, 0}), opened = play({0, 0, 0, 1, ftLp24, 300, 0}, 0.6f);
        CHECK(part(opened, 3300) > part(shut, 3300) + 20, "a macro on the second cutoff moved 3300 Hz by %.1f dB", part(opened, 3300) - part(shut, 3300));
    }
    // every type in both places at once, chords, both ways round: finite, audible, and two combs ring at their own pitches
    for (int route : {0, 1}) for (int t1 = 0; t1 < kNumFilterTypes; ++t1) for (int t2 = (t1 * 7) % 3; t2 < kNumFilterTypes; t2 += 3) {
        Rig g; auto& p = g.e.params; p[oscParam(0, oPos)] = 0.667f; p[oscParam(0, oUni)] = 3; p[pFltOn] = 1; p[pFltType] = (float) t1; p[pFltCutoff] = 700; p[pFltRes] = 0.6f; p[pFltDrive] = 0.3f; p[pFltKey] = 0.5f;
        p[pFlt2On] = 1; p[pFlt2Type] = (float) t2; p[pFlt2Cutoff] = 1800; p[pFlt2Res] = 0.7f; p[pFlt2Key] = 1; p[pFlt2Morph] = 0.5f; p[pFltRoute] = (float) route;
        p[slotParam(0, sSrc)] = msLfo1; p[slotParam(0, sDst)] = mdCutoff2; p[slotParam(0, sAmt)] = 0.3f; p[slotParam(1, sSrc)] = msEnv2; p[slotParam(1, sDst)] = mdRes2; p[slotParam(1, sAmt)] = 0.3f;
        for (int k : {40, 52, 59, 64, 71}) g.e.noteOn(k, 0.9f); g.render(0.4); for (int k : {40, 52}) g.e.noteOff(k); g.render(0.2);
        double e = 0; for (float s : g.l) e += (double) s * s;
        CHECK(g.finite(100.0f), "%s into %s, route %d, is not finite or runs away", filterTypeNames()[(size_t) t1].c_str(), filterTypeNames()[(size_t) t2].c_str(), route);
        if (!(t1 == ftHp24 || t2 == ftHp24 || t1 == ftHp12 || t2 == ftHp12 || t1 == ftBp24 || t2 == ftBp24 || route == 0)) CHECK(e > 1e-4, "%s beside %s is silent", filterTypeNames()[(size_t) t1].c_str(), filterTypeNames()[(size_t) t2].c_str());
    }
    {
        Rig g; auto& p = g.e.params; p[oscParam(0, oOn)] = 0; p[pNoiseOn] = 1; p[pNoiseLevel] = 1; p[pFltOn] = 1; p[pFltType] = ftComb; p[pFltCutoff] = 440; p[pFltRes] = 0.97f; p[pFlt2On] = 1; p[pFlt2Type] = ftComb; p[pFlt2Cutoff] = 587; p[pFlt2Res] = 0.97f; p[pFltRoute] = 1;
        g.e.noteOn(60, 1); g.render(1.5); const auto m = spectrum(g.l.data() + g.l.size() - n, n); auto level = [&](double hz) { double e = 0; const size_t b = (size_t) (hz / SR * n); for (size_t i = b - 3; i <= b + 3; ++i) e = std::max(e, m[i]); return toDb(e); };
        const double a = level(440), b = level(587), between = level(510); std::printf("  two combs side by side: 440 Hz %.1f dB, 587 Hz %.1f dB, 510 Hz between them %.1f dB\n", a, b, between);
        CHECK(a > between + 12 && b > between + 12, "two combs do not ring apart: %.1f %.1f against %.1f", a, b, between);
    }
}

static void testPerNote() {
    std::printf("per-note bend, pressure and slide (MPE)\n");
    const size_t n = 32768; auto hzOf = [](double note) { return 440.0 * std::pow(2.0, (note - 69) / 12.0); };
    auto rig = [] { auto g = std::make_unique<Rig>(); g->e.params[oscParam(0, oPos)] = 0; g->e.params[pAmpLevel] = 0.5f; g->e.params[envParam(0, eS)] = 1; return g; };
    auto part = [&](const std::unique_ptr<Rig>& g, double note) { const size_t m = std::min(n, g->l.size()); return toDb(partial(g->l.data() + g->l.size() - m, m, hzOf(note))); }; // no more than was rendered
    { // bend one note of two
        auto g = rig(); g->e.noteOn(60, 0.8f, 2); g->e.noteOn(67, 0.8f, 3); g->e.channelBend(2, 1.0f); g->render(1.2);
        const double bent = part(g, 61), stayed = part(g, 60), other = part(g, 67), otherBent = part(g, 68); std::printf("  bend on one channel: its note at the new pitch %.1f dB, at the old %.1f dB; the other note %.1f dB, moved %.1f dB\n", bent, stayed, other, otherBent);
        CHECK(bent > stayed + 40 && other > otherBent + 40 && std::abs(bent - other) < 1.0, "a channel's bend moved the wrong notes");
    }
    { // pressure and slide on one note of two
        for (int src : {(int) msAftertouch, (int) msSlide}) {
            auto g = rig(); auto& p = g->e.params; p[slotParam(0, sSrc)] = (float) src; p[slotParam(0, sDst)] = mdAmpLevel; p[slotParam(0, sAmt)] = 0.5f;
            g->e.noteOn(60, 0.8f, 2); g->e.noteOn(67, 0.8f, 3); g->render(0.3); const double before = part(g, 67) - part(g, 60);
            if (src == msAftertouch) g->e.channelPressure(3, 1.0f); else g->e.channelSlide(3, 1.0f);
            g->render(1.2); const double pressed = part(g, 67), other = part(g, 60);
            CHECK(std::abs(before) < 1.0 && pressed > other + 10, "%s on one channel: its note %.1f dB, the other %.1f dB", modSourceNames()[(size_t) src].c_str(), pressed, other);
        }
    }
    { // pressure on one key, without channels
        auto g = rig(); auto& p = g->e.params; p[slotParam(0, sSrc)] = msAftertouch; p[slotParam(0, sDst)] = mdAmpLevel; p[slotParam(0, sAmt)] = 0.5f;
        g->e.noteOn(60, 0.8f); g->e.noteOn(67, 0.8f); g->render(0.2); g->e.keyPressure(67, 1.0f); g->render(1.2);
        CHECK(part(g, 67) > part(g, 60) + 10, "pressure on one key: %.1f dB against %.1f dB", part(g, 67), part(g, 60));
    }
    { // a ringing note keeps its bend when its channel goes to a new note
        auto g = rig(); g->e.params[envParam(0, eR)] = 6; g->e.noteOn(60, 0.8f, 2); g->e.channelBend(2, 1.0f); g->render(0.3); g->e.noteOff(60); g->e.channelBend(2, 0.0f); g->e.noteOn(72, 0.8f, 2); g->render(1.0);
        CHECK(part(g, 61) > part(g, 60) + 30, "the ringing note lost its bend: %.1f dB at the bent pitch, %.1f dB at the plain one", part(g, 61), part(g, 60));
        CHECK(part(g, 72) > part(g, 73) + 30, "the new note took the old bend");
    }
    { // the pattern's notes have no channel: they hear the hardest press
        auto level = [&](float press) { auto g = rig(); auto& p = g->e.params; p[pArpOn] = 1; p[slotParam(0, sSrc)] = msAftertouch; p[slotParam(0, sDst)] = mdAmpLevel; p[slotParam(0, sAmt)] = 0.5f;
            g->e.noteOn(60, 0.8f, 2); g->e.channelPressure(2, press); g->render(2.0); double e = 0; for (float s : g->l) e += (double) s * s; return toDb(std::sqrt(e / (double) g->l.size())); };
        const double soft = level(0), hard = level(1); CHECK(hard > soft + 6, "pressure with the pattern on: %.1f dB against %.1f dB", hard, soft);
    }
    { // with nothing arriving on channels, nothing changes
        auto a = rig(), b = rig(); a->e.noteOn(60, 0.8f); a->e.pitchBend(0.5f); a->e.aftertouch(0.7f); b->e.noteOn(60, 0.8f, 1); b->e.pitchBend(0.5f); b->e.aftertouch(0.7f); b->e.channelBend(1, 5.0f); a->render(0.3); b->render(0.3);
        CHECK(a->l == b->l, "a note on channel 1 is not played as a plain note");
    }
}

static void testAudioTable() {
    std::printf("a recording as a wavetable\n");
    const double pi = 3.14159265358979323846, sr = 44100, hz = 220.3; const int N = 2048, len = (int) (sr * 2.0), lead = 4410;
    // a note that changes as it goes: the second harmonic dies away, the third grows, and it wavers a little in pitch
    std::vector<float> note((size_t) (lead + len + 3000), 0.0f); double ph = 0;
    for (int i = 0; i < len; ++i) { const double t = (double) i / len; ph += 2 * pi * hz * (1 + 0.003 * std::sin(2 * pi * 5 * i / sr)) / sr; note[(size_t) (lead + i)] = (float) (0.5 * (std::sin(ph) + 0.8 * (1 - t) * std::sin(2 * ph + 1.0) + 0.6 * t * std::sin(3 * ph + 2.0))); }
    const AudioTable t = tableFromAudio(note.data(), (int) note.size(), sr);
    std::printf("  a 2 s note at %.1f Hz: read as %.1f Hz, %d frames\n", hz, t.hz, t.count);
    CHECK(t.pitched && std::abs(t.hz / hz - 1) < 0.005, "pitch read as %.2f Hz", t.hz);
    CHECK(t.count == 64, "%d frames", t.count);
    if (t.count > 1) {
        auto harmonic = [&](int frame, int h) { std::complex<double> s = 0; for (int i = 0; i < N; ++i) s += (double) t.frames[(size_t) frame * N + (size_t) i] * std::polar(1.0, -2 * pi * h * i / N); return s * (2.0 / N); };
        const double a2 = std::abs(harmonic(1, 2)) / std::abs(harmonic(1, 1)), a3 = std::abs(harmonic(1, 3)) / std::abs(harmonic(1, 1)), z2 = std::abs(harmonic(t.count - 2, 2)) / std::abs(harmonic(t.count - 2, 1)), z3 = std::abs(harmonic(t.count - 2, 3)) / std::abs(harmonic(t.count - 2, 1));
        std::printf("  second and third harmonics against the first: %.2f and %.2f near the start, %.2f and %.2f near the end\n", a2, a3, z2, z3);
        CHECK(std::abs(a2 - 0.78) < 0.06 && a3 < 0.06 && z2 < 0.06 && std::abs(z3 - 0.58) < 0.06, "the harmonics are not the recording's");
        double stray = 0, turn = 0; for (int f = 0; f < t.count; ++f) { for (int h = 4; h < 40; ++h) stray = std::max(stray, std::abs(harmonic(f, h)) / std::abs(harmonic(f, 1))); const auto c = harmonic(f, 1); turn = std::max(turn, std::abs(std::arg(c * std::complex<double>(0, 1)))); }
        CHECK(stray < 0.02, "a harmonic that is not in the recording reads %.3f", stray);
        CHECK(turn < 0.02, "the frames' fundamentals are %.3f radians apart", turn);
        float peak = 0; for (float s : t.frames) peak = std::max(peak, std::abs(s)); CHECK(peak <= 1.0001f && peak > 0.99f, "peak %.3f", peak);
        // played: the table at its first frame sounds like the start of the note
        auto wt = buildWavetable(t.frames, t.count, "note"); Rig g; g.e.setWavetable(0, wt.get()); g.e.params[oscParam(0, oPos)] = 1.0f / 63.0f; g.e.noteOn(57, 1); g.render(1.0); const size_t n = 32768;
        const double played = partial(g.l.data() + g.l.size() - n, n, 440) / partial(g.l.data() + g.l.size() - n, n, 220); CHECK(std::abs(played - a2) < 0.03, "played back, the second harmonic is %.2f, in the table %.2f", played, a2);
    }
    { // through the file reader: a long recording is resynthesised, a ready table and a short cycle are taken as they are
        std::vector<float> sine(100000); for (size_t i = 0; i < sine.size(); ++i) sine[i] = (float) (0.7 * std::sin(2 * pi * 441.0 * (double) i / 44100.0));
        auto bytes = makeWav(sine, 16, false, 0); WavData w; std::string err; ImportNote how; std::vector<float> fr; CHECK(parseWav(bytes.data(), bytes.size(), w, err), "%s", err.c_str());
        const int count = framesFromSamples(w, fr, &how); CHECK(how.fromAudio && how.pitched && std::abs(how.hz - 441) < 2 && count > 8, "a long sine came in as %d frames, from audio %d, %.1f Hz", count, (int) how.fromAudio, how.hz);
        std::vector<float> ready((size_t) 5 * N, 0.25f); bytes = makeWav(ready, 16, false, 0); CHECK(parseWav(bytes.data(), bytes.size(), w, err) && framesFromSamples(w, fr, &how) == 5 && !how.fromAudio, "a ready table was resynthesised");
        std::vector<float> one(600, 0.1f); bytes = makeWav(one, 16, false, 0); CHECK(parseWav(bytes.data(), bytes.size(), w, err) && framesFromSamples(w, fr, &how) == 1 && !how.fromAudio, "a short cycle was resynthesised");
    }
    { // no pitch: still a table, and its frames differ
        Rng rng{12345u}; std::vector<float> hiss(48000); for (auto& s : hiss) s = rng.bi() * 0.5f;
        const AudioTable h = tableFromAudio(hiss.data(), (int) hiss.size(), 48000); double differ = 0; if (h.count > 1) for (int i = 0; i < N; ++i) differ += std::abs(h.frames[(size_t) i] - h.frames[(size_t) N + (size_t) i]);
        bool finite = true; for (float s : h.frames) finite = finite && std::isfinite(s);
        CHECK(!h.pitched && h.count > 4 && differ > 10 && finite, "noise: pitched %d, %d frames", (int) h.pitched, h.count);
    }
    { // nothing to work with
        std::vector<float> quiet(50000, 0.0f); CHECK(tableFromAudio(quiet.data(), (int) quiet.size(), 48000).count == 0, "silence made a table"); CHECK(tableFromAudio(nullptr, 0, 48000).count == 0, "nothing made a table");
        std::vector<float> bad(20000, std::numeric_limits<float>::quiet_NaN()); CHECK(tableFromAudio(bad.data(), (int) bad.size(), 48000).count == 0, "not-a-number made a table");
        std::vector<float> click(20000, 0.0f); click[10000] = 1; const AudioTable c = tableFromAudio(click.data(), (int) click.size(), 48000); bool finite = true; for (float s : c.frames) finite = finite && std::isfinite(s); CHECK(finite, "a click gave something that is not a number");
    }
    { // a long file does not take long
        std::vector<float> longNote((size_t) (48000 * 20)); for (size_t i = 0; i < longNote.size(); ++i) longNote[i] = (float) (0.5 * std::sin(2 * pi * 110.0 * (double) i / 48000.0) + 0.2 * std::sin(2 * pi * 330.0 * (double) i / 48000.0));
        const auto t0 = std::chrono::steady_clock::now(); const AudioTable l = tableFromAudio(longNote.data(), (int) longNote.size(), 48000); const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        std::printf("  20 s of audio: %d frames in %.0f ms\n", l.count, ms); CHECK(l.count == 64 && ms < 1500, "20 s took %.0f ms for %d frames", ms, l.count);
    }
}

static void testRandomSettings() {
    std::printf("random settings: every parameter anywhere, at four sample rates\n");
    Rng rng; Rig g; int bad = 0; float peak = 0; const double rates[] = {48000, 192000, 44100, 96000};
    for (int run = 0; run < 240; ++run) {
        if (run % 60 == 0) g.e.prepare(rates[run / 60]);
        for (int i = 0; i < kNumParams; ++i) if (i != pMaster) g.e.params[i] = paramDef(i).fromNorm(rng.uni());
        for (int o = 0; o < kNumOscs; ++o) g.e.setWavetable(o, table((int) g.e.params[oscParam(o, oTable)]));
        g.l.clear(); g.r.clear(); for (int n = 0; n < 4; ++n) { g.e.noteOn(24 + (int) (rng.next() % 80), rng.uni()); g.render(0.04, 1 + (int) (rng.next() % 300)); } g.e.allNotesOff(); g.render(0.05);
        if (!g.finite(60)) { ++bad; g.e.prepare(rates[run / 60]); } for (float x : g.l) if (std::isfinite(x)) peak = std::max(peak, std::abs(x));
    }
    std::printf("  240 runs, peak %.1f\n", peak); CHECK(bad == 0, "%d random settings ran away", bad);
}

int main(int argc, char** argv) {
    // With two numbers, runs one share of the tests: "tenet_engine_tests 1 3" is the second of three.
    const int share = argc > 2 ? std::atoi(argv[1]) : 0, shares = argc > 2 ? std::max(1, std::atoi(argv[2])) : 1;
    void (*const all[])() = {testOscC, testPattern, testPhrases, testReach, testTables, testTuning, testAliasing, testMipBoundaries, testFilter, testEnvelope, testVoices, testImport, testDeterminism, testMatrix,
        testDrawnFilters, testBentEnvelope, testDrawnLfo, testNewWarps, testNewEffects, testNoiseTypes, testFxOrder, testExport, testRandomSettings, testPatchControls, testTwoFilters, testPerNote, testAudioTable, testMoreFilters, testFreeLfo, testUnison16, testTableEdit};
    for (int i = 0; i < (int) std::size(all); ++i) if (i % shares == share) all[i]();
    std::printf("\n%d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
