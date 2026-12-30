// Tenet parameter table. Every parameter is defined once here; the JUCE layout,
// the modulation destinations and the factory patches are all derived from it.
#pragma once
#include <array>
#include <cmath>
#include <string>
#include <vector>
#include <algorithm>
#include "Dsp.h"
#include "Phrases.h"

namespace tenet {

constexpr int kNumOscs = 3;
constexpr int kNumEnvs = 3;
constexpr int kNumLfos = 4;
constexpr int kNumMacros = 4;
constexpr int kNumSlots = 16;
constexpr int kMaxUnison = 16; // 8 until 0.11
constexpr int kMaxVoices = 16;
constexpr int kArpSteps = 16;
constexpr int kArpRungs = 8;

// ---- parameter ids -------------------------------------------------------
enum OscParam { oOn, oTable, oPos, oOct, oSemi, oFine, oUni, oDetune, oBlend, oWidth, oPhaseRand,
                oWarpMode, oWarp, oLevel, oPan, kOscParamCount };
enum EnvParam { eA, eD, eS, eR, kEnvParamCount };
enum LfoParam { lShape, lRate, lSync, lDiv, lRetrig, kLfoParamCount };
enum SlotParam { sSrc, sDst, sAmt, kSlotParamCount };
enum StepParam { tNote, tAccent, tTie, kStepParamCount };

enum ParamId : int {
    pOscBase = 0,
    // room for A and B here; C came later and sits at the end
    pSubOn = pOscBase + 2 * kOscParamCount, pSubShape, pSubOct, pSubLevel,
    pNoiseOn, pNoiseColor, pNoiseLevel,
    pFltOn, pFltType, pFltCutoff, pFltRes, pFltDrive, pFltKey,
    pEnvBase,
    pLfoBase = pEnvBase + kNumEnvs * kEnvParamCount,
    pMacroBase = pLfoBase + kNumLfos * kLfoParamCount,
    pVoiceMode = pMacroBase + kNumMacros, pGlide, pBendRange, pAmpLevel, pAmpPan,
    pDistOn, pDistDrive, pDistMix,
    pChOn, pChRate, pChDepth, pChMix,
    pDlOn, pDlSync, pDlTime, pDlDiv, pDlFeedback, pDlPing, pDlTone, pDlMix,
    pRvOn, pRvSize, pRvDamp, pRvMix,
    pMaster,
    pSlotBase,
    pArpOn = pSlotBase + kNumSlots * kSlotParamCount, pArpLatch, pArpMode, pArpRate, pArpStyle, pArpGate, pArpSwing, pArpOct, pArpLen, pArpRise,
    pStepBase,
    pPatternEnd = pStepBase + kArpSteps * kStepParamCount, // the pattern is pArpOn up to here
    // Added in 0.5. New parameters go at the end, so hosts keep the order they know.
    pOscCBase = pPatternEnd,
    pCPlays = pOscCBase + kOscParamCount, pCAlone,
    // Added in 0.7: a fixed sequence instead of the grid (0 is the grid), and the key it plays in.
    pPhrase, pPhraseKey,
    // Added in 0.8: how far above your lowest note a pattern may climb.
    pReach,
    // Added in 0.10: envelope hold and curve, one-shot and drawn LFOs, distortion types, multiband squash and tone.
    pEnvXBase,
    pLfoXBase = pEnvXBase + kNumEnvs * 2,
    pDistType = pLfoXBase + kNumLfos * (1 + kLfoPoints), pSquash, pEqLow, pEqHigh, pNoiseType, pFxOrder,
    // Added in 0.11: where a morphing filter sits between low, band and high, and when each drawn LFO point comes.
    pFltMorph,
    pLfoTimeBase,
    // Added in 0.12: a second filter, after the first or beside it.
    pFlt2On = pLfoTimeBase + kNumLfos * kLfoPoints, pFlt2Type, pFlt2Cutoff, pFlt2Res, pFlt2Key, pFlt2Morph, pFltRoute,
    kNumParams
};

inline int oscParam(int osc, int which) { return (osc < 2 ? pOscBase + osc * kOscParamCount : pOscCBase) + which; }
inline int envParam(int env, int which) { return pEnvBase + env * kEnvParamCount + which; }
inline int lfoParam(int lfo, int which) { return pLfoBase + lfo * kLfoParamCount + which; }
inline int envHoldParam(int env) { return pEnvXBase + env * 2; }
inline int envCurveParam(int env) { return pEnvXBase + env * 2 + 1; }
inline int lfoOnceParam(int lfo) { return pLfoXBase + lfo * (1 + kLfoPoints); }
inline int lfoPointParam(int lfo, int point) { return lfoOnceParam(lfo) + 1 + point; } // the points of one LFO sit side by side
inline int lfoTimeParam(int lfo, int point) { return pLfoTimeBase + lfo * kLfoPoints + point; }
inline int slotParam(int slot, int which) { return pSlotBase + slot * kSlotParamCount + which; }
inline int stepParam(int step, int which) { return pStepBase + step * kStepParamCount + which; }

// ---- modulation sources and destinations --------------------------------
enum ModSource { msNone, msEnv1, msEnv2, msEnv3, msLfo1, msLfo2, msLfo3, msLfo4, msVelocity, msKeyTrack,
                 msRandom, msModWheel, msAftertouch, msPitchBend, msMacro1, msMacro2, msMacro3, msMacro4,
                 msSlide, // 0.12: controller 74, per note with MPE
                 kNumModSources };
inline bool isGlobalSource(int s) { return s >= msModWheel || (s >= msLfo1 && s <= msLfo4); }

enum ModDest { mdNone,
               mdAPitch, mdAPos, mdAWarp, mdALevel, mdAPan, mdADetune, mdABlend,
               mdBPitch, mdBPos, mdBWarp, mdBLevel, mdBPan, mdBDetune, mdBBlend,
               mdSubLevel, mdNoiseLevel, mdCutoff, mdRes, mdDrive, mdAmpLevel, mdAmpPan,
               mdLfo1Rate, mdLfo2Rate, mdLfo3Rate, mdLfo4Rate,
               mdFirstGlobal,
               mdDistDrive = mdFirstGlobal, mdChMix, mdDlMix, mdDlFeedback, mdRvMix,
               mdCPitch, mdCPos, mdCWarp, mdCLevel, mdCPan, mdCDetune, mdCBlend, // per voice, like A and B; at the end so saved routings keep their number
               mdMorph, // 0.11
               mdCutoff2, mdRes2, // 0.12
               kNumModDests };
constexpr int kOscDestCount = 7; // per-oscillator destinations, in the order above
inline int oscDest(int osc) { return osc == 0 ? mdAPitch : osc == 1 ? mdBPitch : mdCPitch; }
inline bool isGlobalDest(int d) { return d >= mdFirstGlobal && d <= mdRvMix; }
// The effects are shared by all the notes, so nothing that differs from note to note can move them.
inline bool canRoute(int src, int dst) { return src > msNone && src < kNumModSources && dst > mdNone && dst < kNumModDests && (isGlobalSource(src) || !isGlobalDest(dst)); }
constexpr float kPitchModRange = 48.0f; // semitones at 100%

// ---- choice lists --------------------------------------------------------
enum WarpMode { wOff, wBend, wSync, wFm1, wFm2, wRing1, wRing2, wBendOut, wSqueeze, wSkew, wMirror, wStepped, wSoftSync };
inline const std::vector<std::string>& warpModeNames(int osc) {
    static const std::vector<std::string> v[kNumOscs] = {{"Off", "Bend", "Sync", "FM B", "FM C", "Ring B", "Ring C", "Bend out", "Squeeze", "Skew", "Mirror", "Stepped", "Soft sync"},
                                                         {"Off", "Bend", "Sync", "FM A", "FM C", "Ring A", "Ring C", "Bend out", "Squeeze", "Skew", "Mirror", "Stepped", "Soft sync"},
                                                         {"Off", "Bend", "Sync", "FM A", "FM B", "Ring A", "Ring B", "Bend out", "Squeeze", "Skew", "Mirror", "Stepped", "Soft sync"}};
    return v[osc];
}
// The oscillator that modulates this one in a given warp mode, or -1.
inline int modulatorOf(int osc, int warpMode) {
    if (warpMode < wFm1 || warpMode > wRing2) return -1;
    const bool second = warpMode == wFm2 || warpMode == wRing2;
    return second ? (osc == 2 ? 1 : 2) : (osc == 0 ? 1 : 0);
}
// Reads the cycle at another place: phase in and out are 0..1, w is the warp amount. Shared with the window.
// k is warpCurve() of the same amount: the slow part, worked out once for all the unison voices.
inline float warpCurve(int mode, float w) { return mode == wBend ? std::exp2(3.0f * w) : mode == wBendOut ? std::exp2(-3.0f * w) : mode == wStepped ? std::exp2(7.0f - 5.0f * w) : 0.0f; }
inline float warpPhase(int mode, float p, float w, float k) {
    switch (mode) {
        case wBend: case wBendOut: return p / (p + k * (1.0f - p));
        case wSync: case wSoftSync: p *= 1.0f + 7.0f * w; return p - (float) (int) p;
        case wSqueeze: return std::min(1.0f, p / (1.0f - 0.875f * w));                                          // the whole cycle early, then rest
        case wSkew: { const float b = 0.5f * (1.0f - 0.875f * w); return p < b ? 0.5f * p / b : 0.5f + 0.5f * (p - b) / (1.0f - b); } // first half short, second long
        case wMirror: { const float m = 0.5f + 0.375f * w; return p < m ? p / m : (1.0f - p) / (1.0f - m); }    // there and back; warp moves the turn
        case wStepped: return w < 0.001f ? p : std::floor(p * k) / k;
        default: return p;
    }
}
inline float warpPhase(int mode, float p, float w) { return warpPhase(mode, p, w, warpCurve(mode, w)); }
// Soft sync fades each cycle at its ends, so the restart does not click.
inline float warpLevel(int mode, float p, float w) { return mode == wSoftSync ? 1.0f - std::min(1.0f, 4.0f * w) * (1.0f - 4.0f * p * (1.0f - p)) : 1.0f; }
// How much brighter a warp makes the cycle, which picks a duller mip for it.
inline double warpBandwidth(int mode, float w) {
    switch (mode) {
        case wSync: case wSoftSync: return 1.0 + 7.0 * w;
        case wBend: case wBendOut: return std::exp2(3.0 * w);
        case wSqueeze: case wSkew: return 1.0 / (1.0 - 0.875 * (double) w);
        case wMirror: return 1.0 / (0.5 - 0.375 * (double) w);
        default: return 1.0;
    }
}
// Which of the pattern's notes oscillator C joins.
enum CPlays { cpEvery, cpAccents, cpNotAccents, cpOffbeats, cpThirds, cpTresillo, cpRests };
inline const std::vector<std::string>& cPlaysNames() { static const std::vector<std::string> v{"Every note", "Accents", "Not accents", "Off-beats", "Every 3rd", "3-3-2", "In the rests"}; return v; }
inline const std::vector<std::string>& subShapeNames() { static const std::vector<std::string> v{"Sine", "Triangle", "Square"}; return v; }
inline const std::vector<std::string>& filterRouteNames() { static const std::vector<std::string> v{"Series", "Parallel"}; return v; }
inline const std::vector<std::string>& filterTypeNames() { static const std::vector<std::string> v{"LP 12", "LP 24", "BP 12", "BP 24", "HP 12", "HP 24", "Notch", "Ladder", "Comb", "Vowel", "Phaser", "Peak",
                                                                                                              "LP 6", "HP 6", "Morph 12", "Morph 24", "Comb -", "Ring", "Reduce"}; return v; }
inline const std::vector<std::string>& lfoShapeNames() { static const std::vector<std::string> v{"Sine", "Triangle", "Saw up", "Saw down", "Square", "S&H", "Smooth", "Draw step", "Draw line", "Draw curve"}; return v; }
// The effects after the distortion, in any order. An order is a number: 0 is the one Tenet always had.
enum FxUnit { fxChorus, fxSquash, fxDelay, fxReverb, kNumFx };
inline const char* fxName(int unit) { static const char* n[] = {"Chorus", "Squash", "Delay", "Reverb"}; return n[unit]; }
using FxOrder = std::array<int, kNumFx>;
inline FxOrder fxOrderAt(int index) {
    int left[kNumFx] = {0, 1, 2, 3}, block = 6; FxOrder o{}; index = std::clamp(index, 0, 23);
    for (int i = 0; i < kNumFx; ++i) {
        const int k = index / block; index %= block; o[(size_t) i] = left[k];
        for (int j = k; j < kNumFx - 1 - i; ++j) left[j] = left[j + 1];
        if (i < kNumFx - 1) block /= std::max(1, kNumFx - 1 - i);
    }
    return o;
}
inline int fxOrderIndex(const FxOrder& o) { for (int i = 0; i < 24; ++i) if (fxOrderAt(i) == o) return i; return 0; }
inline const std::vector<std::string>& fxOrderNames() {
    static const std::vector<std::string> v = [] { std::vector<std::string> n; for (int i = 0; i < 24; ++i) { std::string s; for (int u : fxOrderAt(i)) s += (s.empty() ? "" : ", ") + std::string(fxName(u)); n.push_back(s); } return n; }();
    return v;
}
enum NoiseType { ntWhite, ntCrackle, ntDigital, ntWind };
inline const std::vector<std::string>& noiseTypeNames() { static const std::vector<std::string> v{"White", "Crackle", "Digital", "Wind"}; return v; }
inline const std::vector<std::string>& distTypeNames() { static const std::vector<std::string> v{"Soft", "Hard", "Fold", "Sine", "Crush"}; return v; }
inline const std::vector<std::string>& voiceModeNames() { static const std::vector<std::string> v{"Poly", "Mono", "Legato"}; return v; }
inline const std::vector<std::string>& divisionNames() {
    static const std::vector<std::string> v{"8 bars", "4 bars", "2 bars", "1 bar", "1/2", "1/2 D", "1/2 T", "1/4", "1/4 D", "1/4 T",
                                            "1/8", "1/8 D", "1/8 T", "1/16", "1/16 D", "1/16 T", "1/32"};
    return v;
}
inline float divisionBeats(int i) {
    static const float b[] = {32, 16, 8, 4, 2, 3, 4.0f / 3, 1, 1.5f, 2.0f / 3, 0.5f, 0.75f, 1.0f / 3, 0.25f, 0.375f, 1.0f / 6, 0.125f};
    return b[std::clamp(i, 0, 16)];
}
inline const std::vector<std::string>& arpModeNames() { static const std::vector<std::string> v{"Up", "Down", "Up-down", "Played", "Random", "Chord", "Pattern"}; return v; }
enum ArpMode { amUp, amDown, amUpDown, amPlayed, amRandom, amChord, amPattern };
inline const std::vector<std::string>& phraseKeyNames() { static const std::vector<std::string> v{"As written", "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B", "Your chord"}; return v; }
inline const std::vector<std::string>& reachNames() { static const std::vector<std::string> v{"No limit", "1 octave", "1.5 octaves", "2 octaves", "3 octaves"}; return v; }
inline int reachSemitones(int i) { static const int s[] = {0, 12, 19, 24, 36}; return s[std::clamp(i, 0, 4)]; }
inline const std::vector<std::string>& arpRateNames() { static const std::vector<std::string> v{"1/4", "1/8", "1/8 T", "1/16", "1/16 T", "1/32"}; return v; }
inline float arpRateBeats(int i) { static const float b[] = {1.0f, 0.5f, 1.0f / 3, 0.25f, 1.0f / 6, 0.125f}; return b[std::clamp(i, 0, 5)]; }
inline const std::vector<std::string>& arpStyleNames() { static const std::vector<std::string> v{"Rolling", "Anthem", "Pluck", "Offbeat", "Gated", "Random",
                                                                                                                   "Triplet", "Psy bass", "Stabs", "Call", "Climb", "Euclid"}; return v; }
inline bool arpStyleIsChord(int style) { return style == 4 || style == 8; } // these write a rhythm for the whole chord
constexpr int kFirstWaveEdit = 74;
constexpr int kDrawnTables = 9; // the first tables are computed, the rest are sampled
inline const std::vector<std::string>& tableNames() {
    static const std::vector<std::string> v{"Basic shapes", "PWM", "Harmonic sweep", "Formant", "FM bell", "Sync sweep",
                                            "Organ", "Digital", "Spectral",
                                            // sampled single cycles, core/Waves.inc
                                            "Piano", "Electric piano", "Clavinet", "Drawbars", "Acoustic guitar", "Electric guitar", "Distorted",
                                            "Bass guitar", "Cello", "Violin", "Flute", "Clarinet", "Saxophone", "Voice", "Theremin", "FM synth",
                                            "Overtones", "Chip", "Arcade", "Granular", "Hand drawn", "Birds",
                                            "Oboe", "Double bass", "Plucked string", "String box", "Bit crushed", "Sine harmonics", "Symmetric", "Raw",
                                            "Linear", "Snippets", "C604", "Console", "Wide set", "Blended analogue", "Gapped saw", "Bright saw",
                                            "Soft square", "Soft triangle", "Pulse set",
                                            // core/MoreWaves.inc: recorded instruments, then WaveEdit tables
                                            "Harmonica", "Recorder", "Ocarina", "Pipe organ", "Chamber organ", "Didgeridoo", "Tenor sax", "Harp", "Zither",
                                            "Harpsichord", "Bowed psaltery", "Strumstick", "Grand piano", "Upright piano", "Glass rim", "Kalimba", "Marimba", "Vibraphone",
                                            "Hand chimes", "Tubular bells", "Glockenspiel", "Gong", "Balafon", "Timpani", "Shuffled sine", "Rough square", "Ring shaper",
                                            "Growl", "Fourier one", "Fourier two", "Phase sweep", "Complex FM", "Bowed metal", "Bent saw", "Width saw", "Talking"}; // add to the end only: projects refer to tables by number
    return v;
}
// The menu a table sits in.
inline const char* tableGroup(int i) {
    if (i < kDrawnTables) return "Drawn";
    if (i >= 50) return i < kFirstWaveEdit ? "Recorded" : "Shaped";
    if (i <= 23 || (i >= 31 && i <= 34)) return "Instruments";
    return i >= 44 ? "Analogue" : "Digital";
}
inline const std::vector<std::string>& modSourceNames() {
    static const std::vector<std::string> v{"None", "Env 1", "Env 2", "Env 3", "LFO 1", "LFO 2", "LFO 3", "LFO 4", "Velocity", "Key track",
                                            "Random", "Mod wheel", "Aftertouch", "Pitch bend", "Macro 1", "Macro 2", "Macro 3", "Macro 4", "Slide"};
    return v;
}
inline const std::vector<std::string>& modDestNames() {
    static const std::vector<std::string> v{"None",
        "A pitch", "A position", "A warp", "A level", "A pan", "A detune", "A blend",
        "B pitch", "B position", "B warp", "B level", "B pan", "B detune", "B blend",
        "Sub level", "Noise level", "Cutoff", "Resonance", "Drive", "Amp level", "Amp pan",
        "LFO 1 rate", "LFO 2 rate", "LFO 3 rate", "LFO 4 rate",
        "Dist drive", "Chorus mix", "Delay mix", "Delay feedback", "Reverb mix",
        "C pitch", "C position", "C warp", "C level", "C pan", "C detune", "C blend", "Filter morph",
        "Filter 2 cutoff", "Filter 2 resonance"};
    return v;
}

// ---- definitions ---------------------------------------------------------
enum class Kind { Float, Int, Bool, Choice };
enum class Skew { Linear, Log };

struct ParamDef {
    std::string id, name, unit;
    Kind kind = Kind::Float;
    Skew skew = Skew::Linear;
    float min = 0, max = 1, def = 0;
    const std::vector<std::string>* choices = nullptr;

    float toNorm(float v) const {
        v = std::clamp(v, min, max);
        if (skew == Skew::Log) return std::log(v / min) / std::log(max / min);
        return max > min ? (v - min) / (max - min) : 0.0f;
    }
    // Results are snapped to a fine decimal grid so that fromNorm(toNorm(v)) == v exactly.
    // Without that, a value drifts by one float step each time a host or a saved state round-trips it.
    float fromNorm(float n) const {
        n = std::clamp(n, 0.0f, 1.0f);
        if (skew == Skew::Log) {
            const double v = (double) min * std::pow((double) max / (double) min, (double) n);
            const double mag = std::pow(10.0, 5.0 - std::floor(std::log10(v)));
            return std::clamp((float) (std::round(v * mag) / mag), min, max);
        }
        if (kind != Kind::Float) return std::round(min + n * (max - min));
        const double step = ((double) max - (double) min) * 1e-6;
        return std::clamp((float) (std::round(((double) min + (double) n * ((double) max - (double) min)) / step) * step), min, max);
    }
};

namespace detail {
inline ParamDef F(std::string id, std::string name, float mn, float mx, float df, std::string unit = "", Skew sk = Skew::Linear) {
    ParamDef p; p.id = std::move(id); p.name = std::move(name); p.min = mn; p.max = mx; p.def = df; p.unit = std::move(unit); p.skew = sk; return p;
}
inline ParamDef I(std::string id, std::string name, int mn, int mx, int df, std::string unit = "") {
    ParamDef p = F(std::move(id), std::move(name), (float) mn, (float) mx, (float) df, std::move(unit)); p.kind = Kind::Int; return p;
}
inline ParamDef B(std::string id, std::string name, bool df) {
    ParamDef p = F(std::move(id), std::move(name), 0, 1, df ? 1.0f : 0.0f); p.kind = Kind::Bool; return p;
}
inline ParamDef C(std::string id, std::string name, const std::vector<std::string>& ch, int df) {
    ParamDef p = F(std::move(id), std::move(name), 0, (float) (ch.size() - 1), (float) df); p.kind = Kind::Choice; p.choices = &ch; return p;
}
inline std::vector<ParamDef> build() {
    std::vector<ParamDef> d((size_t) kNumParams);
    for (int o = 0; o < kNumOscs; ++o) {
        const std::string k = o == 0 ? "a" : o == 1 ? "b" : "c", n = o == 0 ? "Osc A " : o == 1 ? "Osc B " : "Osc C ";
        auto set = [&](int w, ParamDef p) { d[(size_t) oscParam(o, w)] = std::move(p); };
        set(oOn, B(k + "On", n + "on", o == 0));
        set(oTable, C(k + "Table", n + "table", tableNames(), 0));
        set(oPos, F(k + "Pos", n + "position", 0, 1, 0.5f, "%"));
        set(oOct, I(k + "Oct", n + "octave", -3, 3, 0, "oct"));
        set(oSemi, I(k + "Semi", n + "semitone", -12, 12, 0, "st"));
        set(oFine, F(k + "Fine", n + "fine", -100, 100, 0, "ct"));
        set(oUni, I(k + "Uni", n + "unison", 1, kMaxUnison, 1));
        set(oDetune, F(k + "Detune", n + "detune", 0, 1, 0.25f, "%"));
        set(oBlend, F(k + "Blend", n + "blend", 0, 1, 0.5f, "%"));
        set(oWidth, F(k + "Width", n + "width", 0, 1, 0.8f, "%"));
        set(oPhaseRand, F(k + "PhaseRand", n + "phase random", 0, 1, 1.0f, "%"));
        set(oWarpMode, C(k + "WarpMode", n + "warp mode", warpModeNames(o), 0));
        set(oWarp, F(k + "Warp", n + "warp", 0, 1, 0, "%"));
        set(oLevel, F(k + "Level", n + "level", 0, 1, 0.7f, "%"));
        set(oPan, F(k + "Pan", n + "pan", -1, 1, 0));
    }
    d[pCPlays] = C("cPlays", "Osc C plays", cPlaysNames(), cpEvery);
    d[pCAlone] = B("cAlone", "Osc C alone", false);
    d[pSubOn] = B("subOn", "Sub on", false);
    d[pSubShape] = C("subShape", "Sub shape", subShapeNames(), 0);
    d[pSubOct] = I("subOct", "Sub octave", -2, 0, -1, "oct");
    d[pSubLevel] = F("subLevel", "Sub level", 0, 1, 0.6f, "%");
    d[pNoiseOn] = B("noiseOn", "Noise on", false);
    d[pNoiseColor] = F("noiseColor", "Noise colour", 0, 1, 0.5f, "%");
    d[pNoiseLevel] = F("noiseLevel", "Noise level", 0, 1, 0.3f, "%");
    d[pFltOn] = B("fltOn", "Filter on", true);
    d[pFltType] = C("fltType", "Filter type", filterTypeNames(), 1);
    d[pFltCutoff] = F("fltCutoff", "Filter cutoff", 20, 20000, 20000, "Hz", Skew::Log);
    d[pFltRes] = F("fltRes", "Filter resonance", 0, 1, 0.1f, "%");
    d[pFltDrive] = F("fltDrive", "Filter drive", 0, 1, 0, "%");
    d[pFltKey] = F("fltKey", "Filter key track", 0, 1, 0, "%");
    for (int e = 0; e < kNumEnvs; ++e) {
        const std::string k = "env" + std::to_string(e + 1), n = "Env " + std::to_string(e + 1) + " ";
        d[(size_t) envParam(e, eA)] = F(k + "A", n + "attack", 0.0005f, 20, e == 0 ? 0.002f : 0.01f, "s", Skew::Log);
        d[(size_t) envParam(e, eD)] = F(k + "D", n + "decay", 0.0005f, 20, 0.3f, "s", Skew::Log);
        d[(size_t) envParam(e, eS)] = F(k + "S", n + "sustain", 0, 1, e == 0 ? 0.8f : 0.0f, "%");
        d[(size_t) envParam(e, eR)] = F(k + "R", n + "release", 0.0005f, 20, 0.2f, "s", Skew::Log);
    }
    for (int l = 0; l < kNumLfos; ++l) {
        const std::string k = "lfo" + std::to_string(l + 1), n = "LFO " + std::to_string(l + 1) + " ";
        d[(size_t) lfoParam(l, lShape)] = C(k + "Shape", n + "shape", lfoShapeNames(), 0);
        d[(size_t) lfoParam(l, lRate)] = F(k + "Rate", n + "rate", 0.01f, 30, 2.0f, "Hz", Skew::Log);
        d[(size_t) lfoParam(l, lSync)] = B(k + "Sync", n + "sync", false);
        d[(size_t) lfoParam(l, lDiv)] = C(k + "Div", n + "division", divisionNames(), 7);
        d[(size_t) lfoParam(l, lRetrig)] = B(k + "Retrig", n + "retrigger", true);
    }
    for (int m = 0; m < kNumMacros; ++m)
        d[(size_t) (pMacroBase + m)] = F("macro" + std::to_string(m + 1), "Macro " + std::to_string(m + 1), 0, 1, 0, "%");
    d[pVoiceMode] = C("voiceMode", "Voice mode", voiceModeNames(), 0);
    d[pGlide] = F("glide", "Glide", 0, 2, 0, "s");
    d[pBendRange] = I("bendRange", "Bend range", 0, 24, 2, "st");
    d[pAmpLevel] = F("ampLevel", "Amp level", 0, 1, 0.7f, "%");
    d[pAmpPan] = F("ampPan", "Amp pan", -1, 1, 0);
    d[pDistOn] = B("distOn", "Distortion on", false);
    d[pDistDrive] = F("distDrive", "Distortion drive", 0, 1, 0.3f, "%");
    d[pDistMix] = F("distMix", "Distortion mix", 0, 1, 1.0f, "%");
    d[pChOn] = B("chOn", "Chorus on", false);
    d[pChRate] = F("chRate", "Chorus rate", 0.05f, 8, 0.6f, "Hz", Skew::Log);
    d[pChDepth] = F("chDepth", "Chorus depth", 0, 1, 0.5f, "%");
    d[pChMix] = F("chMix", "Chorus mix", 0, 1, 0.4f, "%");
    d[pDlOn] = B("dlOn", "Delay on", false);
    d[pDlSync] = B("dlSync", "Delay sync", true);
    d[pDlTime] = F("dlTime", "Delay time", 1, 2000, 375, "ms", Skew::Log);
    d[pDlDiv] = C("dlDiv", "Delay division", divisionNames(), 11);
    d[pDlFeedback] = F("dlFeedback", "Delay feedback", 0, 0.95f, 0.4f, "%");
    d[pDlPing] = B("dlPing", "Delay ping-pong", true);
    d[pDlTone] = F("dlTone", "Delay tone", 0, 1, 0.6f, "%");
    d[pDlMix] = F("dlMix", "Delay mix", 0, 1, 0.25f, "%");
    d[pRvOn] = B("rvOn", "Reverb on", false);
    d[pRvSize] = F("rvSize", "Reverb size", 0, 1, 0.5f, "%");
    d[pRvDamp] = F("rvDamp", "Reverb damping", 0, 1, 0.4f, "%");
    d[pRvMix] = F("rvMix", "Reverb mix", 0, 1, 0.25f, "%");
    d[pMaster] = F("master", "Master", -24, 6, -6, "dB");
    for (int s = 0; s < kNumSlots; ++s) {
        const std::string k = "mm" + std::to_string(s + 1), n = "Matrix " + std::to_string(s + 1) + " ";
        d[(size_t) slotParam(s, sSrc)] = C(k + "Src", n + "source", modSourceNames(), 0);
        d[(size_t) slotParam(s, sDst)] = C(k + "Dst", n + "destination", modDestNames(), 0);
        d[(size_t) slotParam(s, sAmt)] = F(k + "Amt", n + "amount", -1, 1, 0);
    }
    d[pArpOn] = B("arpOn", "Pattern on", false);
    d[pArpLatch] = B("arpLatch", "Pattern latch", false);
    d[pArpMode] = C("arpMode", "Pattern mode", arpModeNames(), amPattern);
    d[pArpRate] = C("arpRate", "Pattern rate", arpRateNames(), 3);
    d[pArpStyle] = C("arpStyle", "Pattern style", arpStyleNames(), 0);
    d[pArpGate] = F("arpGate", "Pattern gate", 0.05f, 1, 0.6f, "%");
    d[pArpSwing] = F("arpSwing", "Pattern swing", 0, 0.75f, 0, "%");
    d[pArpOct] = I("arpOct", "Pattern octaves", 1, 4, 1, "oct");
    d[pArpLen] = I("arpLen", "Pattern length", 1, kArpSteps, kArpSteps, "steps");
    d[pArpRise] = I("arpRise", "Pattern rise", 0, 8, 0, "bars");
    d[pPhrase] = I("arpPhrase", "Pattern sequence", 0, kMaxPhrases, 0);
    d[pPhraseKey] = C("arpPhraseKey", "Pattern key", phraseKeyNames(), kKeyFromChord);
    for (int e = 0; e < kNumEnvs; ++e) {
        const std::string k = "env" + std::to_string(e + 1), n = "Env " + std::to_string(e + 1) + " ";
        d[(size_t) envHoldParam(e)] = F(k + "H", n + "hold", 0.0005f, 20, 0.0005f, "s", Skew::Log);
        d[(size_t) envCurveParam(e)] = F(k + "C", n + "curve", -1, 1, 0);
    }
    for (int l = 0; l < kNumLfos; ++l) {
        const std::string k = "lfo" + std::to_string(l + 1), n = "LFO " + std::to_string(l + 1) + " ";
        d[(size_t) lfoOnceParam(l)] = B(k + "Once", n + "once", false);
        for (int i = 0; i < kLfoPoints; ++i) // a drawing starts out as a sine
            d[(size_t) lfoPointParam(l, i)] = F(k + "P" + std::to_string(i + 1), n + "point " + std::to_string(i + 1), -1, 1, std::round(100.0f * std::sin(2.0f * kPi * (float) i / (float) kLfoPoints)) / 100.0f);
    }
    d[pFltMorph] = F("fltMorph", "Filter morph", 0, 1, 0, "%");
    d[pFlt2On] = B("flt2On", "Filter 2 on", false);
    d[pFlt2Type] = C("flt2Type", "Filter 2 type", filterTypeNames(), 4);
    d[pFlt2Cutoff] = F("flt2Cutoff", "Filter 2 cutoff", 20, 20000, 200, "Hz", Skew::Log);
    d[pFlt2Res] = F("flt2Res", "Filter 2 resonance", 0, 1, 0.1f, "%");
    d[pFlt2Key] = F("flt2Key", "Filter 2 key track", 0, 1, 0, "%");
    d[pFlt2Morph] = F("flt2Morph", "Filter 2 morph", 0, 1, 0, "%");
    d[pFltRoute] = C("fltRoute", "Filter routing", filterRouteNames(), 0);
    for (int l = 0; l < kNumLfos; ++l) for (int i = 0; i < kLfoPoints; ++i)
        d[(size_t) lfoTimeParam(l, i)] = F("lfo" + std::to_string(l + 1) + "T" + std::to_string(i + 1), "LFO " + std::to_string(l + 1) + " point " + std::to_string(i + 1) + " time", 0, 1, lfoGridTime(i));
    d[pDistType] = C("distType", "Distortion type", distTypeNames(), 0);
    d[pNoiseType] = C("noiseType", "Noise type", noiseTypeNames(), 0);
    d[pFxOrder] = C("fxOrder", "Effect order", fxOrderNames(), 0);
    d[pSquash] = F("squash", "Squash", 0, 1, 0, "%");
    d[pEqLow] = F("eqLow", "Low tone", -12, 12, 0, "dB");
    d[pEqHigh] = F("eqHigh", "High tone", -12, 12, 0, "dB");
    d[pReach] = C("arpReach", "Pattern range", reachNames(), 2);
    // default grid: a rolling 16th figure over the held chord, accent on each beat
    static const int roll[kArpSteps] = {1, 3, 2, 3, 1, 4, 2, 4, 1, 3, 2, 3, 2, 5, 3, 4};
    for (int t = 0; t < kArpSteps; ++t) {
        const std::string k = "step" + std::to_string(t + 1), n = "Step " + std::to_string(t + 1) + " ";
        d[(size_t) stepParam(t, tNote)] = I(k + "Note", n + "note", 0, kArpRungs, roll[t]);
        d[(size_t) stepParam(t, tAccent)] = B(k + "Accent", n + "accent", t % 4 == 0);
        d[(size_t) stepParam(t, tTie)] = B(k + "Tie", n + "tie", false);
    }
    return d;
}
} // namespace detail

inline const std::vector<ParamDef>& paramDefs() { static const std::vector<ParamDef> d = detail::build(); return d; }
inline const ParamDef& paramDef(int id) { return paramDefs()[(size_t) id]; }
inline int findParam(const std::string& id) {
    const auto& d = paramDefs();
    for (int i = 0; i < kNumParams; ++i) if (d[(size_t) i].id == id) return i;
    return -1;
}

// The parameter that provides the base value for a destination, or -1 (pitch has no single base).
inline int destParam(int dest) {
    if ((dest >= mdAPitch && dest <= mdBBlend) || (dest >= mdCPitch && dest <= mdCBlend)) {
        const int o = dest >= mdCPitch ? 2 : (dest - mdAPitch) / kOscDestCount, w = dest - oscDest(o);
        static const int map[kOscDestCount] = {-1, oPos, oWarp, oLevel, oPan, oDetune, oBlend};
        return map[w] < 0 ? -1 : oscParam(o, map[w]);
    }
    switch (dest) {
        case mdSubLevel: return pSubLevel;   case mdNoiseLevel: return pNoiseLevel;
        case mdCutoff: return pFltCutoff;    case mdRes: return pFltRes;       case mdDrive: return pFltDrive;
        case mdAmpLevel: return pAmpLevel;   case mdAmpPan: return pAmpPan;
        case mdLfo1Rate: return lfoParam(0, lRate); case mdLfo2Rate: return lfoParam(1, lRate);
        case mdLfo3Rate: return lfoParam(2, lRate); case mdLfo4Rate: return lfoParam(3, lRate);
        case mdDistDrive: return pDistDrive; case mdChMix: return pChMix;      case mdDlMix: return pDlMix;
        case mdDlFeedback: return pDlFeedback; case mdRvMix: return pRvMix;
        case mdMorph: return pFltMorph;
        case mdCutoff2: return pFlt2Cutoff;  case mdRes2: return pFlt2Res;
        default: return -1;
    }
}

} // namespace tenet
