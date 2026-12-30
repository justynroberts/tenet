// The Tenet synth engine: voices, modulation matrix, oversampled bus, effects.
// No JUCE, no allocation after prepare(), safe to call from an audio thread.
#pragma once
#include "Arp.h"
#include "Dsp.h"
#include "Filters.h"
#include "Fx.h"
#include "Params.h"
#include "Wavetable.h"
#include <array>
#include <atomic>
#include <type_traits>

namespace tenet {

constexpr int kChunk = 16;            // control block, in host samples
constexpr int kChunkOS = kChunk * 2;  // the same block at the oversampled rate
constexpr int kFmDelay = kChunkOS;    // fixed modulator delay for oscillator FM, in oversampled samples

struct OscState {
    double phase[kMaxUnison] = {};
    float gL[kMaxUnison] = {}, gR[kMaxUnison] = {};
    float ratio[kMaxUnison] = {};
    // Answers that hold until the settings they came from move (see Memo).
    float panCos[kMaxUnison] = {}, panSin[kMaxUnison] = {};
    uint32_t ratioKey = 0, panKey = 0, widthKey = 0; int ratioU = 0, panU = 0;
    Memo<> hzOf, curveOf; Memo<double> bandOf;
    double inc = 0;
    float pos = 0, warp = 0;
    float hist[64] = {}, dc[3] = {}; // dc: the offset a lopsided warp leaves, taken out again
    uint32_t histW = 0;
    bool idle = true; // oscillator C while it is switched off
    int quiet = 0;    // how many samples of plain silence the end of hist holds, up to all 64
};

// Everything one filter remembers for one note. A voice is one of these, for the first filter, and holds another for the second.
struct FilterPart {
    Svf svf[2][2];
    ExtraFilter extra[2]; float combDelay = 0, vowelG[3] = {}; int lastFilter = -1; uint32_t combW = 0; bool combDirty = false;
    float g = 0, k = 2, drive = 0, more = 0;
    Memo<> cutOf, keyOf, qOf, tanOf, amountOf, combOf, peakOf; Memo<std::array<float, 3>> vowelOf;
};

struct Voice : FilterPart {
    bool active = false, gate = false, sustained = false, fresh = true;
    int note = 60;
    float velocity = 1, pitch = 60, pitchTarget = 60, random = 0;
    uint64_t age = 0;
    Envelope env[kNumEnvs];
    double lfoPhase[kNumLfos] = {};
    uint32_t seed = 1;
    OscState osc[kNumOscs];
    double subPhase = 0;
    Rng noise;
    float noiseLp = 0, noiseHeld = 0, windHz = 600, windTo = 600; double noisePhase = 0; Svf wind;
    float ampL = 0, ampR = 0, subLevel = 0, noiseLevel = 0;
    float src[kNumModSources] = {};
    Memo<> valOf[kNumModDests], subHzOf; Memo<std::array<float, 2>> ampOf;
    FilterPart second; // the second filter
    // What the player is doing to this note alone: the MIDI channel it came in on (0: none), and where its bend,
    // pressure and slide have got to. A note keeps its last values when its channel goes to a newer note.
    int channel = 0; float noteBend = 0, notePressure = 0, noteSlide = 0, keyPressure = 0;
    // Which halves of the sound this note plays: C, and everything else. The pattern decides at note start.
    bool playC = true, playRest = true;
    float mixC = 1, mixRest = 1;
};

class Engine {
public:
    float params[kNumParams];
    // Written once per block for the editor.
    std::atomic<float> dispPos[kNumOscs], dispEnv[kNumEnvs], dispLfo[kNumLfos], dispCutoff{1.0f};
    std::atomic<int> dispVoices{0};
    std::atomic<double> dispLfoPhase[kNumLfos];
    std::atomic<int> dispArpStep{-1};
    // The last notes the pattern generator played, for tests and the editor.
    struct ArpEvent { int step, note; float velocity; };
    ArpEvent arpLog[64] = {};
    std::atomic<uint32_t> arpLogCount{0};

    Engine() {
        for (int i = 0; i < kNumParams; ++i) params[i] = paramDef(i).def;
        destParamOf[0] = -1; for (int d = 1; d < kNumModDests; ++d) destParamOf[d] = destParam(d);
        for (auto& a : dispPos) a = 0.0f;
        for (auto& a : dispEnv) a = 0.0f;
        for (auto& a : dispLfo) a = 0.0f;
        for (auto& a : dispLfoPhase) a = 0.0;
    }

    void prepare(double sampleRate) {
        sr = (float) sampleRate; srOS = sr * 2.0f;
        chorus.prepare(sr); delay.prepare(sr); reverb.prepare(sr); decim.reset();
        fxOrder = -1; fxDip = 1; distortion.reset(); squash.prepare(sr); tone.prepare(sr);
        combSize = 1024; while ((float) combSize < srOS / 16.0f + 8.0f) combSize *= 2;
        combBuf.assign((size_t) combSize * 2 * kMaxVoices, 0.0f); combBuf2.assign((size_t) combSize * 2 * kMaxVoices, 0.0f); combBase = combBuf.data();
        for (auto& v : voices) v = Voice();
        for (size_t i = 0; i < voices.size(); ++i) { voices[i].noise.s = 0x1234567u + (uint32_t) i * 7919u; voices[i].seed = 0xABCDu + (uint32_t) i * 104729u; }
        stackSize = 0; smoothInit = false; masterGain = 0; lastMode = -1;
        heldCount = keysDown = arpNoteCount = 0; arpPos = 0; arpLastStep = kNoStep; arpGateOff = 1e300; arpWasOn = false; arpSeq = 0; arpLastRung = 1; nextC = nextRest = true;
        for (auto& p : gLfoPhase) p = 0;
    }
    static int latencySamples() { return Decimator::kLatencyOut; }

    void setWavetable(int osc, const Wavetable* wt) { tables[osc] = wt; }
    const Wavetable* wavetable(int osc) const { return tables[osc]; }
    void setTempo(double bpm) { tempo = bpm > 20 ? (float) bpm : 120.0f; }
    // Call once per host block: when the transport runs the pattern locks to the song position.
    void setTransport(bool playing, double ppq) { if (playing != hostPlaying) arpLastStep = kNoStep; hostPlaying = playing; if (playing) arpPos = ppq; }
    void pitchBend(float v) { bend = std::clamp(v, -1.0f, 1.0f); }
    void modWheel(float v) { wheel = std::clamp(v, 0.0f, 1.0f); }
    void aftertouch(float v) { pressure = std::clamp(v, 0.0f, 1.0f); }
    void slide(float v) { slideAll = std::clamp(v, 0.0f, 1.0f); }
    // Pressure on one key (polyphonic aftertouch).
    void keyPressure(int note, float v) { for (auto& x : voices) if (x.active && x.note == note) x.keyPressure = std::clamp(v, 0.0f, 1.0f); }
    // MPE: each note arrives on a channel of its own (2 to 16), and that channel's bend, pressure and slide are its alone.
    // noteOn() is told the channel; 0 or 1 is no channel. The pattern's own notes have none.
    void channelBend(int ch, float semitones) { if (ch >= 2 && ch <= 16) chBend[ch] = semitones; }
    void channelPressure(int ch, float v) { if (ch >= 2 && ch <= 16) chPressure[ch] = std::clamp(v, 0.0f, 1.0f); }
    void channelSlide(int ch, float v) { if (ch >= 2 && ch <= 16) chSlide[ch] = std::clamp(v, 0.0f, 1.0f); }
    void clearChannels() { nextChannel = 0; for (int c = 0; c < 17; ++c) chBend[c] = chPressure[c] = chSlide[c] = 0.0f; for (auto& x : voices) x.channel = 0; }
    void sustainPedal(bool down) {
        pedal = down;
        if (!down) for (auto& v : voices) if (v.sustained) { v.sustained = false; release(v); }
    }
    void allNotesOff() { heldCount = keysDown = arpNoteCount = 0; stackSize = 0; for (auto& v : voices) { v.sustained = false; release(v); } }
    void panic() { heldCount = keysDown = arpNoteCount = 0; stackSize = 0; for (auto& v : voices) { v.active = v.gate = v.sustained = false; for (auto& e : v.env) e.reset(); } }
    int activeVoices() const { int n = 0; for (auto& v : voices) n += v.active; return n; }

    void noteOn(int note, float vel, int channel = 0) {
        nextChannel = 0;
        if (params[pArpOn] > 0.5f) {
            if (keysDown == 0 && (params[pArpLatch] > 0.5f || heldCount == 0)) { heldCount = 0; arpSeq = 0; if (!hostPlaying) { arpPos = 0; arpLastStep = kNoStep; } }
            ++keysDown;
            for (int i = 0; i < heldCount; ++i) if (held[i].note == note) { held[i].velocity = vel; return; }
            if (heldCount < kHeld) held[heldCount++] = {note, vel};
            return;
        }
        nextChannel = channel >= 2 && channel <= 16 ? channel : 0;
        playOn(note, vel);
        nextChannel = 0;
    }
    void noteOff(int note) {
        if (params[pArpOn] > 0.5f) {
            keysDown = std::max(0, keysDown - 1);
            if (params[pArpLatch] > 0.5f) return;
            for (int i = 0; i < heldCount; ++i) if (held[i].note == note) { for (int j = i; j < heldCount - 1; ++j) held[j] = held[j + 1]; --heldCount; break; }
            return;
        }
        playOff(note);
    }

private:
    void playOn(int note, float vel) {
        const int mode = (int) params[pVoiceMode];
        if (mode == 0) {
            Voice* v = nullptr;
            for (auto& c : voices) if (c.active && c.note == note) { v = &c; break; }
            if (!v) for (auto& c : voices) if (!c.active) { v = &c; break; }
            if (!v) { // steal: oldest released voice, else oldest
                for (auto& c : voices) if (!c.gate && (!v || c.age < v->age)) v = &c;
                if (!v) for (auto& c : voices) if (!v || c.age < v->age) v = &c;
            }
            start(*v, note, vel, false);
            return;
        }
        for (int i = 0; i < stackSize; ++i) if (stack[i] == note) { for (int j = i; j < stackSize - 1; ++j) stack[j] = stack[j + 1]; --stackSize; break; }
        if (stackSize == kStack) { for (int j = 0; j < kStack - 1; ++j) stack[j] = stack[j + 1]; --stackSize; }
        stack[stackSize++] = note;
        Voice& v = voices[0];
        const bool overlapping = v.active && v.gate;
        if (mode == 2 && overlapping) { v.note = note; v.pitchTarget = (float) note; v.velocity = vel; v.playC = nextC; v.playRest = nextRest; v.channel = nextChannel; return; }
        start(v, note, vel, v.active && (mode == 1 || overlapping));
    }

    void playOff(int note) {
        const int mode = (int) params[pVoiceMode];
        if (mode == 0) {
            for (auto& v : voices) if (v.active && v.gate && v.note == note) { if (pedal) v.sustained = true; else release(v); }
            return;
        }
        for (int i = 0; i < stackSize; ++i) if (stack[i] == note) { for (int j = i; j < stackSize - 1; ++j) stack[j] = stack[j + 1]; --stackSize; break; }
        Voice& v = voices[0];
        if (!v.active || !v.gate) return;
        if (stackSize == 0) { if (pedal) v.sustained = true; else release(v); return; }
        const int back = stack[stackSize - 1];
        if (back != v.note) {
            v.note = back; v.pitchTarget = (float) back;
            if (mode == 1) for (auto& e : v.env) e.gate(true);
        }
    }

public:
    // Renders n samples. MIDI is applied by the caller between calls.
    void process(float* outL, float* outR, int n) {
        const int mode = (int) params[pVoiceMode];
        if (mode != lastMode) { if (lastMode >= 0) allNotesOff(); lastMode = mode; }
        int done = 0;
        while (done < n) {
            const int m = std::min(kChunk, n - done);
            chunk(outL + done, outR + done, m);
            done += m;
        }
        dispVoices.store(activeVoices(), std::memory_order_relaxed);
    }

private:
    static constexpr int kStack = 16;
    float sr = 48000, srOS = 96000, tempo = 120, bend = 0, wheel = 0, pressure = 0, slideAll = 0;
    float chBend[17] = {}, chPressure[17] = {}, chSlide[17] = {}; int nextChannel = 0;
    bool pedal = false;
    const Wavetable* tables[kNumOscs] = {};
    std::array<Voice, kMaxVoices> voices;
    int stack[kStack] = {}, stackSize = 0, lastMode = -1;
    uint64_t ageCounter = 0;
    Rng rng, rngC; // C draws its own numbers, so it cannot shift the ones older patches get
    Rng rngMore{0x51ED270Bu}; // and so do unison voices 9 to 16
    double gLfoPhase[kNumLfos] = {};
    Decimator decim;
    Chorus chorus; StereoDelay delay; Reverb reverb; Distortion distortion; Squash squash; Tone tone;
    std::vector<float> combBuf, combBuf2; int combSize = 0; // one delay line per voice and channel, for the comb filter; the second filter has its own
    float* combBase = nullptr; // whichever of the two is in use
    Memo<> normOf[kNumModDests], gvalOf[kNumModDests], masterOf, glideOf, noiseOf, fadeOf;
    float masterGain = 0, fxDip = 1; int fxOrder = -1; FxOrder fxUnits{};
    bool smoothInit = false;
    float baseNorm[kNumModDests] = {};  // smoothed, normalised base value per destination
    float macroSm[kNumMacros] = {};
    // per-chunk scratch
    struct Slot { int src, dst; float amt; };
    Slot slots[kNumSlots]; int numSlots = 0; uint32_t usedSources = 0;
    int destParamOf[kNumModDests]; // destParam(), looked up once
    float lfoTimeBuf[kNumLfos][kLfoPoints] = {}; const float* lfoTime[kNumLfos] = {}; // when each drawn point comes, if any has been moved
    float busL[kChunkOS] = {}, busR[kChunkOS] = {}, tmpL[kChunkOS] = {}, tmpR[kChunkOS] = {}, fmBuf[kNumOscs][kChunkOS] = {};
    // pattern generator state
    static constexpr int kHeld = 16;
    static constexpr long long kNoStep = -(1LL << 62);
    struct Held { int note; float velocity; };
    Held held[kHeld] = {};
    int heldCount = 0, keysDown = 0, arpNotes[kHeld] = {}, arpNoteCount = 0, arpSeq = 0;
    double arpPos = 0, arpGateOff = 1e300;
    long long arpLastStep = kNoStep;
    bool hostPlaying = false, arpWasOn = false;
    int arpLastRung = 1, arpLastPhraseStep = 0;
    const std::vector<Phrase>& phraseList = phrases(); // built here, so the audio thread never has to

    const Phrase* currentPhrase() const {
        const int i = (int) params[pPhrase];
        return i >= 1 && i <= (int) phraseList.size() && !phraseList[(size_t) (i - 1)].steps.empty() ? &phraseList[(size_t) (i - 1)] : nullptr;
    }
    bool nextC = true, nextRest = true;

    void arpRelease() { for (int i = 0; i < arpNoteCount; ++i) playOff(arpNotes[i]); arpNoteCount = 0; }

    // Runs once per control block, before the voices render.
    void arpAdvance(int m) {
        const bool on = params[pArpOn] > 0.5f;
        if (on != arpWasOn) {
            if (on) { stackSize = 0; for (auto& v : voices) { v.sustained = false; release(v); } }
            else { arpRelease(); heldCount = keysDown = 0; }
            arpWasOn = on; arpLastStep = kNoStep; dispArpStep.store(-1, std::memory_order_relaxed);
        }
        if (!on) return;
        const double advance = (double) m * (double) tempo / 60.0 / (double) sr;
        if (heldCount == 0) {
            if (arpNoteCount > 0) arpRelease();
            arpLastStep = kNoStep; arpGateOff = 1e300; dispArpStep.store(-1, std::memory_order_relaxed);
            arpPos += advance;
            return;
        }
        const double S = (double) arpRateBeats((int) params[pArpRate]);
        const double swing = (double) params[pArpSwing] * 0.5 * S; // late 16ths, up to 3/8 of a step
        long long k = (long long) std::floor(arpPos / S);
        if ((k & 1) && arpPos < (double) k * S + swing) --k;
        const Phrase* ph = currentPhrase();
        const int len = ph ? (int) ph->steps.size() : std::clamp((int) params[pArpLen], 1, kArpSteps);
        if (k != arpLastStep) {
            const int step = (int) (((k % len) + len) % len);
            const PhraseStep* ps = ph ? &ph->steps[(size_t) step] : nullptr;
            const int rung = ps ? (ps->kind == pkSilent ? 0 : 1) : (int) params[stepParam(step, tNote)];
            const bool accent = ps ? ps->velocity >= 104 : params[stepParam(step, tAccent)] > 0.5f, tie = ps ? ps->kind == pkHold : params[stepParam(step, tTie)] > 0.5f;
            const float gate = params[pArpGate];
            if (!(tie && arpNoteCount > 0)) {
                int old[kHeld]; const int oldCount = arpNoteCount;
                std::copy(arpNotes, arpNotes + oldCount, old);
                const bool legato = gate >= 0.995f || (ps && ps->slide); // full gate overlaps notes, which glides in the legato voice mode
                if (!legato) arpRelease();
                arpNoteCount = 0;
                if (rung > 0 && !tie) { splitNote(k, accent); if (ph) phraseTrigger(*ph, step, step, k); else arpTrigger(step, rung, accent); arpLastRung = rung; arpLastPhraseStep = step; }
                else if (rung == 0 && params[oscParam(2, oOn)] > 0.5f && (int) params[pCPlays] == cpRests) {
                    // C fills the gap with the note before it. The walking modes do not move on.
                    const int seq = arpSeq; arpSeq = std::max(0, arpSeq - 1);
                    nextC = true; nextRest = false;
                    if (ph) phraseTrigger(*ph, step, std::min(arpLastPhraseStep, len - 1), k); else arpTrigger(step, arpLastRung, accent);
                    arpSeq = seq;
                }
                nextC = nextRest = true;
                if (legato) for (int i = 0; i < oldCount; ++i) { bool keep = false; for (int j = 0; j < arpNoteCount; ++j) keep = keep || arpNotes[j] == old[i]; if (!keep) playOff(old[i]); }
            }
            const double start = (double) k * S + ((k & 1) ? swing : 0.0);
            const int next = (step + 1) % len;
            const bool nextTies = ph ? ph->steps[(size_t) next].kind == pkHold || ph->steps[(size_t) next].slide : params[stepParam(next, tTie)] > 0.5f;
            arpGateOff = (gate >= 0.995f || nextTies) ? 1e300 : start + (double) gate * S;
            arpLastStep = k;
            dispArpStep.store(step, std::memory_order_relaxed);
        }
        if (arpPos >= arpGateOff) { arpRelease(); arpGateOff = 1e300; }
        arpPos += advance;
    }

    // Shares a pattern note between C and the rest of the sound. k counts steps from the start of the song,
    // so the every-third rhythm runs across the bar line.
    void splitNote(long long k, bool accent) {
        nextC = nextRest = true;
        if (params[oscParam(2, oOn)] < 0.5f) return;
        const int plays = (int) params[pCPlays];
        auto mod = [k](long long n) { return ((k % n) + n) % n; };
        switch (plays) {
            case cpAccents: nextC = accent; break;
            case cpNotAccents: nextC = !accent; break;
            case cpOffbeats: { const long long perBeat = std::max(2LL, std::llround(1.0 / (double) arpRateBeats((int) params[pArpRate]))); nextC = mod(perBeat) == (perBeat + 1) / 2; break; }
            case cpThirds: nextC = mod(3) == 0; break;
            case cpTresillo: { const long long s = mod(8); nextC = s == 0 || s == 3 || s == 6; break; }
            case cpRests: nextC = false; break;
            default: return;
        }
        if (nextC && params[pCAlone] > 0.5f) nextRest = false;
    }

    // rise: the whole figure climbs one chord tone per bar, then starts again
    int riseLift() const { const int bars = (int) params[pArpRise]; return bars > 0 ? (int) (((long long) std::floor(arpPos / 4.0) % bars + bars) % bars) : 0; }

    // The highest note the pattern may play over the held keys. A sound that plays an octave above its keys gets that much less room.
    int arpTop(int octaves = 1) const {
        int lowest = 127, highest = 0, up = 3;
        for (int i = 0; i < heldCount; ++i) { lowest = std::min(lowest, held[i].note); highest = std::max(highest, held[i].note); }
        for (int o = 0; o < 2; ++o) if (params[oscParam(o, oOn)] > 0.5f && params[oscParam(o, oLevel)] > 0.01f) up = std::min(up, (int) params[oscParam(o, oOct)]);
        const int span = reachSemitones((int) params[pReach]);
        if (span > 0 && octaves > 1) return std::max(highest, lowest + std::max(span, 12 * octaves)); // more octaves were asked for
        return patternTop(lowest, highest, span, up == 3 ? 0 : std::max(0, up));
    }

    // Plays step `from` of a fixed sequence; `step` is where the pattern is, for the display.
    void phraseTrigger(const Phrase& ph, int step, int from, long long k) {
        const PhraseStep& s = ph.steps[(size_t) from];
        int played[kHeld], low[kHeld], out[kHeld];
        float base = 0;
        for (int i = 0; i < heldCount; ++i) { played[i] = low[i] = held[i].note; base += held[i].velocity; }
        std::sort(low, low + heldCount);
        float amount = (float) s.velocity;
        if (ph.humanise > 0) { Rng r; r.s = ((uint32_t) k + 1u) * 2654435761u | 1u; r.next(); r.next(); amount += r.bi() * (float) ph.humanise; } // the same every time the song plays
        const float vel = std::clamp(base / (float) heldCount * 0.78f * amount / 96.0f, 0.01f, 1.0f); // 96 is as loud as a plain grid step
        const int n = phraseNotes(ph, s, low, played, heldCount, (int) params[pPhraseKey], riseLift(), out, kHeld, arpTop());
        for (int i = 0; i < n; ++i) sound(step, out[i], vel);
    }

    void sound(int step, int note, float vel) {
        if (arpNoteCount < kHeld) arpNotes[arpNoteCount++] = note;
        playOn(note, vel);
        const uint32_t c = arpLogCount.load(std::memory_order_relaxed);
        arpLog[c & 63u] = {step, note, vel};
        arpLogCount.store(c + 1, std::memory_order_relaxed);
    }

    void arpTrigger(int step, int rung, bool accent) {
        const int n = heldCount, mode = (int) params[pArpMode], oct = std::clamp((int) params[pArpOct], 1, 4), total = n * oct;
        Held sorted[kHeld]; std::copy(held, held + n, sorted);
        std::sort(sorted, sorted + n, [](const Held& a, const Held& b) { return a.note < b.note; });
        float base = 0; for (int i = 0; i < n; ++i) base += held[i].velocity; base /= (float) n;
        const float vel = accent ? std::min(1.0f, base * 1.25f) : base * 0.78f;
        const int lift = riseLift(), top = arpTop(mode < amChord ? oct : 1);
        auto ladder = [&](const Held* src, int r) { return src[r % n].note + 12 * (r / n); };
        auto play = [&](int note) { sound(step, std::clamp(foldUnder(note, top), 0, 127), vel); };
        switch (mode) {
            case amChord: for (int i = 0; i < n; ++i) play(sorted[i].note); break;
            case amPattern: play(ladder(sorted, rung - 1 + lift)); break;
            case amDown: play(ladder(sorted, total - 1 - (arpSeq % total) + lift)); break;
            case amUpDown: { const int period = std::max(1, 2 * total - 2), p = arpSeq % period; play(ladder(sorted, (p < total ? p : period - p) + lift)); break; }
            case amPlayed: play(ladder(held, (arpSeq % total) + lift)); break;
            case amRandom: play(ladder(sorted, (int) (rng.next() % (uint32_t) total) + lift)); break;
            default: play(ladder(sorted, (arpSeq % total) + lift)); break;
        }
        ++arpSeq;
    }


    void release(Voice& v) { if (v.active && v.gate) { v.gate = false; for (auto& e : v.env) e.gate(false); } }

    void start(Voice& v, int note, float vel, bool glideFromCurrent) {
        const bool wasActive = v.active;
        v.note = note; v.velocity = vel; v.pitchTarget = (float) note;
        if (!(glideFromCurrent && params[pGlide] > 0.0005f)) v.pitch = (float) note;
        v.random = rng.bi();
        v.age = ++ageCounter;
        v.gate = true; v.sustained = false; v.active = true;
        v.playC = nextC; v.playRest = nextRest;
        // the channel belongs to the newest note on it: an older one, still ringing, keeps what it last had
        if (nextChannel) for (auto& other : voices) if (&other != &v && other.channel == nextChannel) other.channel = 0;
        v.channel = nextChannel; v.keyPressure = 0;
        v.noteBend = nextChannel ? chBend[nextChannel] : 0.0f; v.notePressure = nextChannel ? chPressure[nextChannel] : 0.0f; v.noteSlide = nextChannel ? chSlide[nextChannel] : 0.0f;
        for (auto& e : v.env) e.gate(true);
        if (!wasActive) {
            v.fresh = true;
            for (int o = 0; o < kNumOscs; ++o) {
                const float pr = params[oscParam(o, oPhaseRand)];
                for (int u = 0; u < 8; ++u) v.osc[o].phase[u] = (double) ((o == 2 ? rngC : rng).uni() * pr);
                // voices 9 to 16 came later and draw from their own source, so everything older starts where it always did
                for (int u = 8; u < kMaxUnison; ++u) v.osc[o].phase[u] = (double) (rngMore.uni() * pr);
                std::fill(std::begin(v.osc[o].hist), std::end(v.osc[o].hist), 0.0f); std::fill(std::begin(v.osc[o].dc), std::end(v.osc[o].dc), 0.0f);
            }
            v.subPhase = 0; v.noiseLp = 0; v.noiseHeld = 0; v.noisePhase = 1; v.wind.reset();
            for (auto& ch : v.svf) for (auto& s : ch) s.reset();
            for (auto& x : v.extra) x.reset();
            v.lastFilter = -1;
            for (auto& ch : v.second.svf) for (auto& s : ch) s.reset();
            for (auto& x : v.second.extra) x.reset();
            v.second.lastFilter = -1;
            for (auto& e : v.env) { e.level = 0; e.held = 0; e.pos = -1; }
            for (auto& p : v.lfoPhase) p = 0;
            v.seed = rng.next();
        }
    }

    float lfoRateHz(int l, float rateParamValue) const {
        if (params[lfoParam(l, lSync)] > 0.5f) return tempo / 60.0f / divisionBeats((int) params[lfoParam(l, lDiv)]);
        return rateParamValue;
    }

    void chunk(float* outL, float* outR, int m) {
        arpAdvance(m);
        const int nOS = m * 2;
        const float dt = (float) m / sr;
        // ---- smoothed base values ----
        const float sm = smoothInit ? 1.0f - std::exp(-dt / 0.010f) : 1.0f;
        for (int d = 1; d < kNumModDests; ++d) {
            const int p = destParamOf[d];
            if (p < 0) continue;
            const float raw = params[p], t = normOf[d](raw, [&] { return paramDef(p).toNorm(raw); });
            baseNorm[d] += (t - baseNorm[d]) * sm;
        }
        for (int i = 0; i < kNumMacros; ++i) macroSm[i] += (params[pMacroBase + i] - macroSm[i]) * sm;
        smoothInit = true;
        // ---- active matrix slots ----
        numSlots = 0;
        for (int s = 0; s < kNumSlots; ++s) {
            const int src = (int) params[slotParam(s, sSrc)], dst = (int) params[slotParam(s, sDst)];
            const float amt = params[slotParam(s, sAmt)];
            if (src > msNone && src < kNumModSources && dst > mdNone && dst < kNumModDests && !same(amt, 0.0f)) slots[numSlots++] = {src, dst, amt};
        }
        usedSources = 0; for (int s = 0; s < numSlots; ++s) usedSources |= 1u << slots[s].src;
        // ---- global sources and destinations ----
        float gsrc[kNumModSources] = {};
        for (int l = 0; l < kNumLfos; ++l) {
            // a drawn shape whose points have been moved off their even spacing
            lfoTime[l] = lfoIsDrawn((int) params[lfoParam(l, lShape)]) && lfoTimes(&params[lfoTimeParam(l, 0)], lfoTimeBuf[l]) ? lfoTimeBuf[l] : nullptr;
            gsrc[msLfo1 + l] = lfoShape((int) params[lfoParam(l, lShape)], gLfoPhase[l], 77u + (uint32_t) l, &params[lfoPointParam(l, 0)], lfoTime[l]);
            gLfoPhase[l] += (double) (lfoRateHz(l, params[lfoParam(l, lRate)]) * dt);
            dispLfo[l].store(gsrc[msLfo1 + l], std::memory_order_relaxed);
            dispLfoPhase[l].store(gLfoPhase[l], std::memory_order_relaxed);
        }
        gsrc[msModWheel] = wheel; gsrc[msAftertouch] = pressure; gsrc[msPitchBend] = bend;
        // A note with no channel of its own (the pattern's notes, or MPE off) hears the hardest press and the furthest slide.
        gsrc[msSlide] = slideAll;
        for (int c = 2; c < 17; ++c) { gsrc[msAftertouch] = std::max(gsrc[msAftertouch], chPressure[c]); gsrc[msSlide] = std::max(gsrc[msSlide], chSlide[c]); }
        for (int i = 0; i < kNumMacros; ++i) gsrc[msMacro1 + i] = macroSm[i];
        float gacc[kNumModDests] = {};
        for (int s = 0; s < numSlots; ++s)
            if (isGlobalDest(slots[s].dst) && isGlobalSource(slots[s].src)) gacc[slots[s].dst] += slots[s].amt * gsrc[slots[s].src];
        auto gval = [&](int d) { const float n = std::clamp(baseNorm[d] + gacc[d], 0.0f, 1.0f); return gvalOf[d](n, [&] { return paramDef(destParam(d)).fromNorm(n); }); };

        // ---- voices ----
        std::fill(busL, busL + nOS, 0.0f); std::fill(busR, busR + nOS, 0.0f);
        const Voice* newest = nullptr;
        for (auto& v : voices) {
            if (!v.active) continue;
            renderVoice(v, gsrc, nOS, dt);
            if (v.active && (!newest || v.age > newest->age)) newest = &v;
        }
        finishWaiting(nOS); // the last few notes' filters, and into the mix
        // a one-shot LFO is shown where the newest note has got to
        if (newest) for (int l = 0; l < kNumLfos; ++l) if (params[lfoOnceParam(l)] > 0.5f && params[lfoParam(l, lRetrig)] > 0.5f) dispLfoPhase[l].store(lfoOncePhase((int) params[lfoParam(l, lShape)], newest->lfoPhase[l], lfoTime[l]), std::memory_order_relaxed);
        if (newest) {
            for (int o = 0; o < kNumOscs; ++o) dispPos[o].store(newest->osc[o].pos, std::memory_order_relaxed);
            for (int e = 0; e < kNumEnvs; ++e) dispEnv[e].store(newest->env[e].level, std::memory_order_relaxed);
        } else {
            for (int o = 0; o < kNumOscs; ++o) dispPos[o].store(baseNorm[oscDest(o) + 1], std::memory_order_relaxed);
            for (int e = 0; e < kNumEnvs; ++e) dispEnv[e].store(0.0f, std::memory_order_relaxed);
        }

        // ---- distortion on the oversampled bus, then down to the host rate ----
        if (params[pDistOn] > 0.5f) {
            const float drv = gval(mdDistDrive);
            if (const int type = (int) params[pDistType]; type != dtSoft) distortion.process(busL, busR, nOS, type, drv, params[pDistMix]);
            else {
            const float pre = 1.0f + drv * drv * 24.0f, post = 1.0f / std::sqrt(pre), mix = params[pDistMix];
            for (int i = 0; i < nOS; ++i) {
                busL[i] += mix * (softClip(busL[i] * pre) * post - busL[i]);
                busR[i] += mix * (softClip(busR[i] * pre) * post - busR[i]);
            }
            }
        }
        decim.process(busL, busR, outL, outR, m);
        // A new order is taken up in a dip of a few milliseconds. What goes into each effect dips too:
        // otherwise the delay and the reverb record the jump and play it back later.
        const int wanted = (int) params[pFxOrder];
        if (fxOrder < 0) { fxOrder = wanted; fxUnits = fxOrderAt(wanted); }
        else if (wanted != fxOrder && fxDip <= 0.0f) { fxOrder = wanted; fxUnits = fxOrderAt(wanted); }
        const bool dipping = wanted != fxOrder || fxDip < 1.0f;
        float dip[kChunk];
        if (dipping) { const float by = (wanted != fxOrder ? -1.0f : 1.0f) / (0.005f * sr); for (int i = 0; i < m; ++i) dip[i] = fxDip = std::clamp(fxDip + by, 0.0f, 1.0f); }
        auto applyDip = [&] { if (dipping) for (int i = 0; i < m; ++i) { outL[i] *= dip[i]; outR[i] *= dip[i]; } };
        for (int unit : fxUnits) { applyDip(); switch (unit) {
            case fxChorus: if (params[pChOn] > 0.5f) chorus.process(outL, outR, m, params[pChRate], params[pChDepth], gval(mdChMix)); break;
            case fxSquash: squash.process(outL, outR, m, params[pSquash]); break;
            case fxDelay:
                if (params[pDlOn] > 0.5f) {
                    const float t = params[pDlSync] > 0.5f ? 60.0f / tempo * divisionBeats((int) params[pDlDiv]) : params[pDlTime] * 0.001f;
                    delay.process(outL, outR, m, t, gval(mdDlFeedback), params[pDlPing] > 0.5f, params[pDlTone], gval(mdDlMix));
                }
                break;
            default: if (params[pRvOn] > 0.5f) reverb.process(outL, outR, m, params[pRvSize], params[pRvDamp], gval(mdRvMix)); break;
        } }
        applyDip();
        tone.process(outL, outR, m, params[pEqLow], params[pEqHigh]);
        const float masterDb = params[pMaster], mg = masterOf(masterDb, [masterDb] { return dbToGain(masterDb); }), step = (mg - masterGain) / (float) m;
        for (int i = 0; i < m; ++i) { masterGain += step; outL[i] *= masterGain; outR[i] *= masterGain; }
    }

    // What an oscillator's unison voices share over one block.
    // The arrays are filled out to a multiple of four samples with copies of the last one.
    struct OscShared { float curve[kChunkOS], amount[kChunkOS], between[kChunkOS], fm[kChunkOS]; int frameAt[kChunkOS]; int nextFrame; };

    // Phases and gain ramps for a block. Each is a chain of sums that cannot be hurried, but no two of them depend on one
    // another, so L advance side by side: all of a note's oscillators and their unison voices.
    struct Lanes {
        static constexpr int kMost = kNumOscs * kMaxUnison;
        double ph[kMost] = {}, inc[kMost] = {}, dInc[kMost] = {}; float gl[kMost] = {}, gr[kMost] = {}, dgl[kMost] = {}, dgr[kMost] = {}; int count = 0;
        float phs[kMost][kChunkOS], gls[kMost][kChunkOS], grs[kMost][kChunkOS]; // what each sample of the block gets
    };
    template <int L> static void phaseRun(Lanes& a, int first, int count, int nOS) {
        // All L are read and written every time, so the copies are a few moves and not a call. The places past count hold
        // whatever an earlier block left there, which is harmless: nothing reads what they turn into.
        double ph[L], inc[L], dInc[L]; float gl[L], gr[L], dgl[L], dgr[L];
        for (int l = 0; l < L; ++l) { const int n = first + l; ph[l] = a.ph[n]; inc[l] = a.inc[n]; dInc[l] = a.dInc[n]; gl[l] = a.gl[n]; gr[l] = a.gr[n]; dgl[l] = a.dgl[n]; dgr[l] = a.dgr[n]; }
        float (*phs)[kChunkOS] = a.phs + first; float (*gls)[kChunkOS] = a.gls + first; float (*grs)[kChunkOS] = a.grs + first;
        // A gain that is not moving is the same number every sample. (Minus zero would turn into zero, so it takes the long way.)
        bool ramps = false;
        for (int l = 0; l < count; ++l) ramps = ramps || dgl[l] != 0.0f || dgr[l] != 0.0f || std::signbit(gl[l]) || std::signbit(gr[l]);
        if (ramps) {
            for (int i = 0; i < nOS; ++i)
                for (int l = 0; l < L; ++l) {
                    phs[l][i] = (float) ph[l]; gls[l][i] = gl[l]; grs[l][i] = gr[l];
                    gl[l] += dgl[l]; gr[l] += dgr[l];
                    ph[l] += inc[l]; inc[l] += dInc[l];
                    if (ph[l] >= 1.0) ph[l] -= 1.0;
                }
        } else {
            for (int l = 0; l < count; ++l) { std::fill(gls[l], gls[l] + kChunkOS, gl[l]); std::fill(grs[l], grs[l] + kChunkOS, gr[l]); }
            for (int i = 0; i < nOS; ++i)
                for (int l = 0; l < L; ++l) {
                    phs[l][i] = (float) ph[l];
                    ph[l] += inc[l]; inc[l] += dInc[l];
                    if (ph[l] >= 1.0) ph[l] -= 1.0;
                }
        }
        for (int l = 0; l < L; ++l) a.ph[first + l] = ph[l];
    }
    // What one oscillator needs between working out its settings and making its sound.
    struct OscJob {
        bool live = false, run = false, settles = false, feedsFm = false;
        int U = 1, warpMode = 0, lane = 0;
        double incT = 0, bw = 1;
        float posT = 0, warpT = 0, tgL[kMaxUnison], tgR[kMaxUnison], gM[kMaxUnison];
        OscShared sh;
    };
    Lanes laneScratch;

    // One oscillator's unison voices for a block, added into oL, oR and mono. Every sum is the one the plain loop made,
    // in the same order, so the result is the same to the last bit; the work is laid out so that most of it has no
    // need to wait for the sample before, and the compiler can do four samples at a time.
    template <int M> static void unisonBlock(OscState& os, const Wavetable* wt, int U, int nOS, double incT, double bw,
                                             const float* tgL, const float* tgR, const float* gM, const OscShared& sh,
                                             float (*phs)[kChunkOS], float (*gls)[kChunkOS], float (*grs)[kChunkOS], // from phaseRun
                                             float* __restrict oL, float* __restrict oR, float* __restrict mono) {
        // The loops below take four samples at a time, so a block that is not a multiple of four is filled out with
        // copies of its last sample. What those extra places give is never read.
        const int n4 = (nOS + 3) & ~3;
        const float* amount = sh.amount; const float* between = sh.between; const int* frameAt = sh.frameAt; // filled out by the caller
        float post[kChunkOS];
        for (int u = 0; u < U; ++u) for (int i = nOS; i < n4; ++i) { phs[u][i] = phs[u][nOS - 1]; gls[u][i] = gls[u][nOS - 1]; grs[u][i] = grs[u][nOS - 1]; }
        for (int i = nOS; i < n4; ++i) oL[i] = oR[i] = mono[i] = 0.0f;
        // ring modulation scales every voice alike
        if constexpr (M == wRing1) for (int i = 0; i < n4; ++i) post[i] = mulAdd(amount[i], mulAdd(1.4f, sh.fm[i], -1.0f), 1.0f);
        const F4 half = F4::all(0.5f);
        const F4 k01 = F4::all(0.45868970870461956f), k02 = F4::all(0.04131401926395584f), k11 = F4::all(0.48068024766578432f), k12 = F4::all(0.17577925564495955f);
        const F4 k21 = F4::all(-0.246185007019907091f), k22 = F4::all(0.24614027139700284f), k31 = F4::all(-0.36030925263849456f), k32 = F4::all(0.10174985775982505f);
        // One voice at a time: where in the table each sample falls, the values around it, and the curve through them.
        for (int u = 0; u < U; ++u) {
            const double r = os.ratio[u];
            const int lvl = Wavetable::levelFor(0.5 / (std::max(os.inc, incT) * r * bw));
            const float* base = wt->frame(lvl, 0) - 1; // one before the sample: the curve wants the value on that side too
            const float* phase = phs[u]; const float* gl = gls[u]; const float* gr = grs[u]; const F4 gm = F4::all(gM[u]);
            float fr[kChunkOS]; int at[kChunkOS];
            for (int i = 0; i < n4; ++i) {
                float p = phase[i];
                if constexpr (M == wBend) p = p / mulAdd(sh.curve[i], 1.0f - p, p);
                else if constexpr (M == wSync) { p *= mulAdd(7.0f, amount[i], 1.0f); p -= (float) (int) p; }
                else if constexpr (M == wFm1) { p = mulAdd(amount[i] * amount[i] * 2.0f, sh.fm[i], p); p -= std::floor(p); }
                else if constexpr (M >= wBendOut) p = warpPhase(M, p, amount[i], sh.curve[i]);
                const float x = p * (float) Wavetable::kFrameSize;
                const int i0 = (int) x; fr[i] = x - (float) i0; at[i] = frameAt[i] + i0;
                if constexpr (M == wSoftSync) post[i] = warpLevel(M, phase[i], amount[i]);
            }
            for (int i = 0; i < n4; i += 4) {
                // four values from this frame and four from the next for each sample, blended by how far between the frames it is
                const float* p0 = base + at[i]; const float* p1 = base + at[i + 1]; const float* p2 = base + at[i + 2]; const float* p3 = base + at[i + 3];
                F4 a = F4::load(p0), b = F4::load(p1), c = F4::load(p2), d = F4::load(p3);
                a = F4::muladd(F4::all(between[i]), F4::load(p0 + sh.nextFrame) - a, a); b = F4::muladd(F4::all(between[i + 1]), F4::load(p1 + sh.nextFrame) - b, b);
                c = F4::muladd(F4::all(between[i + 2]), F4::load(p2 + sh.nextFrame) - c, c); d = F4::muladd(F4::all(between[i + 3]), F4::load(p3 + sh.nextFrame) - d, d);
                F4::transpose(a, b, c, d); // now a holds the value before each of the four samples, b the one at it, c and d the two after
                // 4-point, 3rd-order interpolator optimised for 2x-oversampled data (Niemitalo).
                // Every mip level in use holds at most a quarter-band of harmonics, which is what it expects.
                const F4 z = F4::load(fr + i) - half, e1 = c + b, o1 = c - b, e2 = d + a, o2 = d - a;
                const F4 c0 = F4::muladd(e1, k01, e2 * k02), c1 = F4::muladd(o1, k11, o2 * k12), c2 = F4::muladd(e1, k21, e2 * k22), c3 = F4::muladd(o1, k31, o2 * k32);
                F4 s = F4::muladd(F4::muladd(F4::muladd(c3, z, c2), z, c1), z, c0);
                if constexpr (M == wRing1 || M == wSoftSync) s = s * F4::load(post + i);
                F4::muladd(s, F4::load(gl + i), F4::load(oL + i)).store(oL + i); F4::muladd(s, F4::load(gr + i), F4::load(oR + i)).store(oR + i); F4::muladd(s, gm, F4::load(mono + i)).store(mono + i);
            }
            os.gL[u] = tgL[u]; os.gR[u] = tgR[u];
        }
    }

    // One block of the state variable filter, in place on tmpL and tmpR. Everything that changes from sample to sample
    // is a local here, so it lives in registers, and which output is wanted is settled before the loop.
    template <class Pick> void svfBlock(Voice& v, int nOS, bool two, bool driven, float g, float k, float drv, float dg, float dk, float dd, Pick pick) {
        Svf l0 = v.svf[0][0], l1 = v.svf[0][1], r0 = v.svf[1][0], r1 = v.svf[1][1];
        float inL[kChunkOS], inR[kChunkOS];
        std::copy(tmpL, tmpL + kChunkOS, inL); std::copy(tmpR, tmpR + kChunkOS, inR); // the whole block every time: a few moves, not a call
        for (int i = 0; i < nOS; ++i) {
            float xl = inL[i] + 1e-18f, xr = inR[i] + 1e-18f;
            if (driven) { const float pre = 1.0f + drv * 8.0f, post = 1.0f / (1.0f + drv * 1.6f); xl = softClip(xl * pre) * post; xr = softClip(xr * pre) * post; }
            const Svf::Coef q(g, k); // one division for both channels and both stages
            float lp, bp, hp;
            l0.tick(xl, q, k, lp, bp, hp); xl = pick(lp, bp, hp); r0.tick(xr, q, k, lp, bp, hp); xr = pick(lp, bp, hp);
            if (two) { l1.tick(xl, q, k, lp, bp, hp); xl = pick(lp, bp, hp); r1.tick(xr, q, k, lp, bp, hp); xr = pick(lp, bp, hp); }
            inL[i] = xl; inR[i] = xr;
            g += dg; k += dk; drv += dd;
        }
        std::copy(inL, inL + kChunkOS, tmpL); std::copy(inR, inR + kChunkOS, tmpR);
        v.svf[0][0] = l0; v.svf[0][1] = l1; v.svf[1][0] = r0; v.svf[1][1] = r1;
    }
    // The other filters the same way. Each sample waits a long time for the one before, so left and right go through
    // side by side: neither has to wait for the other.
    template <class Step> void extraBlock(ExtraFilter* state, int nOS, const ExtraFilter::Coefs* q, int hold, Step step) {
        ExtraFilter xl = state[0], xr = state[1]; float bl[kChunkOS], br[kChunkOS];
        std::copy(tmpL, tmpL + kChunkOS, bl); std::copy(tmpR, tmpR + kChunkOS, br);
        for (int i = 0, b = 0; i < nOS; i += hold, ++b) {
            const int end = std::min(nOS, i + hold); const ExtraFilter::Coefs c = q[b];
            for (int s = i; s < end; ++s) { bl[s] = step(xl, bl[s] + 1e-18f, c); br[s] = step(xr, br[s] + 1e-18f, c); }
        }
        std::copy(bl, bl + kChunkOS, tmpL); std::copy(br, br + kChunkOS, tmpR); state[0] = xl; state[1] = xr;
    }

    // Every type past the plain state variable ones, in place on tmpL and tmpR. morph: where a morphing type sits.
    void extraFilter(Voice& v, int type, float fc, float res, float drvT, float morph, int nOS, bool fresh) {
        const float tanArg = kPi * fc / srOS, rate = srOS;
        const float invN = 1.0f / (float) nOS, gT = v.tanOf(tanArg, [tanArg] { return std::tan(tanArg); }), kT = v.amountOf(res, (float) type, [res, type] { return extraAmount(type, res); }), dT = std::clamp(srOS / (type == ftCombNeg ? 2.0f * fc : fc), 4.0f, (float) combSize - 4.0f); // the hollow comb rings an octave below its length
        const float mT = isMorph(type) ? morph : isClocked(type) ? fc / srOS : 0.0f;
        float vT[3] = {};
        if (type == ftVowel) {
            const auto& formants = v.vowelOf(fc, rate, [fc, rate] { std::array<float, 3> t{}; const Vowel w = vowelAt(paramDef(pFltCutoff).toNorm(fc)); for (int n = 0; n < 3; ++n) t[(size_t) n] = std::tan(kPi * std::min(w.hz[n], rate * 0.45f) / rate); return t; });
            for (int n = 0; n < 3; ++n) vT[n] = formants[(size_t) n];
        }
        float* line = combBase + (size_t) (&v - voices.data()) * 2 * (size_t) combSize;
        if (fresh || v.lastFilter != type) {
            v.g = gT; v.k = kT; v.combDelay = dT; v.more = mT; std::copy(vT, vT + 3, v.vowelG);
            if (fresh || v.lastFilter < ftLadder) v.drive = drvT;
            for (auto& x : v.extra) x.reset();
            if (v.combDirty) { std::fill(line, line + 2 * combSize, 0.0f); v.combDirty = false; }
            v.lastFilter = type;
        }
        if (isComb(type)) v.combDirty = true;
        float g = v.g, k = v.k, drv = v.drive, d = v.combDelay, vg[3] = {v.vowelG[0], v.vowelG[1], v.vowelG[2]};
        const float dg = (gT - g) * invN, dk = (kT - k) * invN, dd = (drvT - drv) * invN, ddl = (dT - d) * invN, dv[3] = {(vT[0] - vg[0]) * invN, (vT[1] - vg[1]) * invN, (vT[2] - vg[2]) * invN};
        const bool driven = drvT > 0.0f || v.drive > 0.0f;
        const uint32_t mask = (uint32_t) combSize - 1u;
        const float kWas = v.k; // usually what the block before ended on, so its answer is still to hand
        const float level0 = !isComb(type) ? 1.0f : v.combOf.has(kWas) ? v.combOf.out : combLevel(kWas), level1 = !isComb(type) ? 1.0f : v.combOf(kT, [kT] { return combLevel(kT); });
        float level = level0; const float dl = (level1 - level0) * invN;
        if (driven) for (int i = 0; i < nOS; ++i) {
            const float at = drv + dd * (float) i, pre = 1.0f + at * 8.0f, post = 1.0f / (1.0f + at * 1.6f);
            tmpL[i] = softClip(tmpL[i] * pre) * post; tmpR[i] = softClip(tmpR[i] * pre) * post;
        }
        if (type == ftCombNeg) { // the same line with what comes back turned over: every other harmonic, a hollow sound
            float* bl = line; float* br = line + combSize;
            uint32_t w = v.combW;
            for (int i = 0; i < nOS; ++i) {
                const uint32_t n = (uint32_t) d, at = w - n; const float f = d - (float) n;
                const float yl = tmpL[i] + 1e-18f - k * (bl[at & mask] * (1.0f - f) + bl[(at - 1u) & mask] * f), yr = tmpR[i] + 1e-18f - k * (br[at & mask] * (1.0f - f) + br[(at - 1u) & mask] * f);
                bl[w & mask] = yl; br[w & mask] = yr; tmpL[i] = level * yl; tmpR[i] = level * yr;
                ++w; k += dk; d += ddl; level += dl;
            }
            v.combW = w;
        } else if (type == ftComb) {
            float* bl = line; float* br = line + combSize;
            uint32_t w = v.combW;
            for (int i = 0; i < nOS; ++i) {
                const uint32_t n = (uint32_t) d, at = w - n; const float f = d - (float) n;
                const float yl = tmpL[i] + 1e-18f + k * (bl[at & mask] * (1.0f - f) + bl[(at - 1u) & mask] * f), yr = tmpR[i] + 1e-18f + k * (br[at & mask] * (1.0f - f) + br[(at - 1u) & mask] * f);
                bl[w & mask] = yl; br[w & mask] = yr; tmpL[i] = level * yl; tmpR[i] = level * yr;
                ++w; k += dk; d += ddl; level += dl;
            }
            v.combW = w;
        } else {
            constexpr int kHold = 4; // the settings move every fourth oversampled sample, and serve both channels
            ExtraFilter::Coefs q[kChunkOS / kHold]; int steps = 0;
            float m = v.more; const float dm = (mT - m) * invN;
            for (int i = 0; i < nOS; i += kHold) {
                const int end = std::min(nOS, i + kHold);
                float peak = 0; if (type == ftPeak) peak = v.peakOf(k, [k] { return peakLevel(k); });
                if (type == ftRing && steps > 0 && dm == 0.0f) { q[steps] = q[steps - 1]; q[steps].k = k; ++steps; } // the same turn as last time
                else q[steps++] = ExtraFilter::Coefs(type, g, k, vg, type == ftPeak ? &peak : nullptr, m);
                const float by = (float) (end - i); g += dg * by; k += dk * by; m += dm * by; for (int n = 0; n < 3; ++n) vg[n] += dv[n] * by;
            }
            switch (type) {
                case ftLadder: extraBlock(v.extra, nOS, q, kHold, [](ExtraFilter& x, float in, const ExtraFilter::Coefs& c) { return x.ladder(in, c); }); break;
                case ftVowel: extraBlock(v.extra, nOS, q, kHold, [](ExtraFilter& x, float in, const ExtraFilter::Coefs& c) { return x.vowel(in, c); }); break;
                case ftPhaser: extraBlock(v.extra, nOS, q, kHold, [](ExtraFilter& x, float in, const ExtraFilter::Coefs& c) { return x.phaser(in, c); }); break;
                case ftLp6: extraBlock(v.extra, nOS, q, kHold, [](ExtraFilter& x, float in, const ExtraFilter::Coefs& c) { return x.lp6(in, c); }); break;
                case ftHp6: extraBlock(v.extra, nOS, q, kHold, [](ExtraFilter& x, float in, const ExtraFilter::Coefs& c) { return x.hp6(in, c); }); break;
                case ftMorph12: extraBlock(v.extra, nOS, q, kHold, [](ExtraFilter& x, float in, const ExtraFilter::Coefs& c) { return x.morph12(in, c); }); break;
                case ftMorph24: extraBlock(v.extra, nOS, q, kHold, [](ExtraFilter& x, float in, const ExtraFilter::Coefs& c) { return x.morph24(in, c); }); break;
                case ftRing: extraBlock(v.extra, nOS, q, kHold, [](ExtraFilter& x, float in, const ExtraFilter::Coefs& c) { return x.ring(in, c); }); break;
                case ftReduce: extraBlock(v.extra, nOS, q, kHold, [](ExtraFilter& x, float in, const ExtraFilter::Coefs& c) { return x.reduce(in, c); }); break;
                default: extraBlock(v.extra, nOS, q, kHold, [](ExtraFilter& x, float in, const ExtraFilter::Coefs& c) { return x.peak(in, c); }); break;
            }
        }
        v.g = gT; v.k = kT; v.drive = drvT; v.combDelay = dT; v.more = mT; std::copy(vT, vT + 3, v.vowelG);
    }

    // One filter of either kind, run at once, in place on tmpL and tmpR.
    void filterNow(Voice& v, int type, float fc, float res, float drvT, float morph, int nOS, bool fresh) {
        if (type >= ftLadder) { extraFilter(v, type, fc, res, drvT, morph, nOS, fresh); return; }
        const bool cold = fresh || v.lastFilter < 0 || v.lastFilter >= ftLadder; v.lastFilter = type;
        const bool two = type == 1 || type == 3 || type == 5; const float invN = 1.0f / (float) nOS;
        const float q = v.qOf(res, two ? 1.0f : 0.0f, [res, two] { float sharp = 0.707f * std::pow(42.0f, res); if (two) sharp = std::pow(sharp, 0.62f); return sharp; });
        const float tanArg = kPi * fc / srOS, gT = v.tanOf(tanArg, [tanArg] { return std::tan(tanArg); }), kT = 1.0f / q;
        if (cold) { v.g = gT; v.k = kT; v.drive = drvT; }
        const float g = v.g, k = v.k, drv = v.drive, dg = (gT - g) * invN, dk = (kT - k) * invN, dd = (drvT - drv) * invN;
        const bool driven = drvT > 0.0f || v.drive > 0.0f;
        switch (type) {
            case 0: case 1: svfBlock(v, nOS, two, driven, g, k, drv, dg, dk, dd, [](float lp, float, float) { return lp; }); break;
            case 2: case 3: svfBlock(v, nOS, two, driven, g, k, drv, dg, dk, dd, [](float, float bp, float) { return bp; }); break;
            case 4: case 5: svfBlock(v, nOS, two, driven, g, k, drv, dg, dk, dd, [](float lp, float, float hp) { (void) lp; return hp; }); break;
            default: svfBlock(v, nOS, two, driven, g, k, drv, dg, dk, dd, [](float lp, float, float hp) { return lp + hp; }); break;
        }
        v.g = gT; v.k = kT; v.drive = drvT;
    }

    void renderVoice(Voice& v, const float* gsrc, int nOS, float dt) {
        // ---- sources ----
        float a[kNumEnvs];
        for (int e = 0; e < kNumEnvs; ++e)
            a[e] = v.env[e].advance(dt, params[envParam(e, eA)], params[envParam(e, eD)], params[envParam(e, eS)], params[envParam(e, eR)], params[envHoldParam(e)], params[envCurveParam(e)]);
        float* src = v.src;
        std::copy(gsrc, gsrc + kNumModSources, src);
        src[msEnv1] = a[0]; src[msEnv2] = a[1]; src[msEnv3] = a[2];
        for (int l = 0; l < kNumLfos; ++l)
            if (params[lfoParam(l, lRetrig)] > 0.5f && (usedSources >> (msLfo1 + l) & 1u)) { // nothing reads one that is not routed anywhere
                const int shape = (int) params[lfoParam(l, lShape)];
                src[msLfo1 + l] = lfoShape(shape, params[lfoOnceParam(l)] > 0.5f ? lfoOncePhase(shape, v.lfoPhase[l], lfoTime[l]) : v.lfoPhase[l], v.seed + (uint32_t) l, &params[lfoPointParam(l, 0)], lfoTime[l]);
            }
        src[msVelocity] = v.velocity;
        src[msKeyTrack] = std::clamp(((float) v.note - 60.0f) / 60.0f, -1.0f, 1.0f);
        src[msRandom] = v.random;
        if (v.channel) { v.noteBend = chBend[v.channel]; v.notePressure = chPressure[v.channel]; v.noteSlide = chSlide[v.channel]; }
        if (v.channel || v.notePressure > 0.0f || v.noteSlide > 0.0f) { // its own, not everybody's
            src[msAftertouch] = std::max({pressure, v.notePressure, v.keyPressure}); src[msSlide] = std::max(slideAll, v.noteSlide);
        } else if (v.keyPressure > 0.0f) src[msAftertouch] = std::max(src[msAftertouch], v.keyPressure);
        // ---- matrix ----
        float acc[kNumModDests] = {};
        for (int s = 0; s < numSlots; ++s) acc[slots[s].dst] += slots[s].amt * src[slots[s].src];
        auto val = [&](int d) { const float n = std::clamp(baseNorm[d] + acc[d], 0.0f, 1.0f); return v.valOf[d](n, [&] { return paramDef(destParam(d)).fromNorm(n); }); };
        auto norm = [&](int d) { return std::clamp(baseNorm[d] + acc[d], 0.0f, 1.0f); };
        for (int l = 0; l < kNumLfos; ++l) v.lfoPhase[l] += (double) (lfoRateHz(l, val(mdLfo1Rate + l)) * dt);

        // ---- pitch ----
        const float glide = params[pGlide];
        if (glide > 0.0005f) { const float x = -dt * 4.0f / glide; v.pitch += (v.pitchTarget - v.pitch) * (1.0f - glideOf(x, [x] { return std::exp(x); })); } else v.pitch = v.pitchTarget;
        const float wheelPitch = v.pitch + bend * params[pBendRange];
        const float basePitch = v.noteBend != 0.0f ? wheelPitch + v.noteBend : wheelPitch;

        std::fill(tmpL, tmpL + nOS, 0.0f); std::fill(tmpR, tmpR + nOS, 0.0f);
        const bool fresh = v.fresh;
        // a voice that moves from one half of the sound to the other crosses over in a few milliseconds
        auto follow = [&](float& mix, bool on) { const float t = on ? 1.0f : 0.0f; if (fresh || std::abs(t - mix) < 1e-3f) mix = t; else mix += (t - mix) * (1.0f - std::exp(-dt / 0.003f)); };
        follow(v.mixC, v.playC); follow(v.mixRest, v.playRest);
        // FM modulators are read with a fixed delay so the result does not depend on the host block size.
        for (int o = 0; o < kNumOscs; ++o) {
            const int from = modulatorOf(o, (int) params[oscParam(o, oWarpMode)]);
            if (from < 0) continue;
            const OscState& other = v.osc[from];
            for (int i = 0; i < nOS; ++i) fmBuf[o][i] = other.hist[(other.histW + (uint32_t) i - (uint32_t) kFmDelay) & 63u];
        }
        // First every oscillator's settings, then all their phases in one go, then their sound. They do not read one another
        // within a block (FM comes from the block before), so the order they are worked out in makes no difference.
        OscJob jobs[kNumOscs]; Lanes& lanes = laneScratch; lanes.count = 0;
        for (int o = 0; o < kNumOscs; ++o) {
            OscState& os = v.osc[o]; OscJob& job = jobs[o];
            const Wavetable* wt = tables[o];
            const int dB = oscDest(o);
            const bool on = params[oscParam(o, oOn)] > 0.5f && wt != nullptr;
            if (o == 2 && !on) { // costs next to nothing while it is off
                if (!os.idle) { os.idle = true; std::fill(std::begin(os.hist), std::end(os.hist), 0.0f); std::fill(std::begin(os.gL), std::end(os.gL), 0.0f); std::fill(std::begin(os.gR), std::end(os.gR), 0.0f); }
                os.pos = norm(dB + 1);
                continue;
            }
            const float part = o == 2 ? v.mixC : v.mixRest;
            const float pitch = basePitch + params[oscParam(o, oOct)] * 12.0f + params[oscParam(o, oSemi)] + params[oscParam(o, oFine)] * 0.01f + acc[dB] * kPitchModRange;
            const double incT = (double) std::min(os.hzOf(pitch, [pitch] { return midiToHz(pitch); }), sr * 0.45f) / (double) srOS;
            const float posT = norm(dB + 1), warpT = norm(dB + 2), level = norm(dB + 3), pan = val(dB + 4), det = norm(dB + 5), blend = norm(dB + 6);
            const int U = std::clamp((int) params[oscParam(o, oUni)], 1, kMaxUnison);
            // unison spread, gains and pans
            float* const tgL = job.tgL; float* const tgR = job.tgR; float* const gM = job.gM; float sumSq = 0, gU[kMaxUnison];
            const float width = params[oscParam(o, oWidth)];
            const float gC = blend <= 0.5f ? 1.0f : 2.0f * (1.0f - blend), gS = std::min(1.0f, 2.0f * blend);
            // the detune ratios move only when Detune or Unison does
            if (const uint32_t key = Memo<>::bits(det); os.ratioU != U || os.ratioKey != key) {
                const float spreadCents = std::pow(det, 1.5f) * 50.0f;
                for (int u = 0; u < U; ++u) {
                    const float d = U > 1 ? 2.0f * (float) u / (float) (U - 1) - 1.0f : 0.0f;
                    os.ratio[u] = std::exp2(d * spreadCents / 1200.0f);
                }
                os.ratioU = U; os.ratioKey = key;
            }
            for (int u = 0; u < U; ++u) {
                const float d = U > 1 ? 2.0f * (float) u / (float) (U - 1) - 1.0f : 0.0f;
                const bool centre = U == 1 || std::abs(d) < (U % 2 ? 0.01f : 1.0f / (float) (U - 1) + 0.01f);
                gU[u] = centre ? gC : gS; sumSq = mulAdd(gU[u], gU[u], sumSq);
            }
            const float rootSum = std::sqrt(sumSq);
            const float normG = level * level * (sumSq > 1e-9f ? 1.0f / rootSum : 0.0f) * (on ? 1.0f : 0.0f) * part;
            // and the places across the stereo field only when Pan, Width or Unison does
            if (const uint32_t pk = Memo<>::bits(pan), wk = Memo<>::bits(width); os.panU != U || os.panKey != pk || os.widthKey != wk) {
                for (int u = 0; u < U; ++u) {
                    const float d = U > 1 ? 2.0f * (float) u / (float) (U - 1) - 1.0f : 0.0f;
                    const float p = std::clamp(pan + d * width * ((u & 1) ? -1.0f : 1.0f), -1.0f, 1.0f), ang = (p + 1.0f) * 0.25f * kPi;
                    os.panCos[u] = std::cos(ang); os.panSin[u] = std::sin(ang);
                }
                os.panU = U; os.panKey = pk; os.widthKey = wk;
            }
            for (int u = 0; u < U; ++u) { tgL[u] = gU[u] * normG * os.panCos[u] * 1.41421356f; tgR[u] = gU[u] * normG * os.panSin[u] * 1.41421356f; }
            if (fresh) { os.inc = incT; os.pos = posT; os.warp = warpT; for (int u = 0; u < U; ++u) { os.gL[u] = tgL[u]; os.gR[u] = tgR[u]; } }
            else if (o == 2 && os.idle) { os.inc = incT; os.pos = posT; os.warp = warpT; }
            os.idle = false;
            const int warpMode = (int) params[oscParam(o, oWarpMode)];
            float prevSum = 0;
            for (int u = 0; u < U; ++u) { prevSum += os.gL[u] + os.gR[u]; gM[u] = sumSq > 1e-9f ? gU[u] / rootSum : 0.0f; if (o == 2) gM[u] *= v.mixC; } // so C bites only on its own notes
            // an oscillator that is silent in the mix still runs when another one uses it as a modulator
            bool feedsFm = false;
            for (int p = 0; p < kNumOscs; ++p) feedsFm = feedsFm || (p != o && params[oscParam(p, oOn)] > 0.5f && modulatorOf(p, (int) params[oscParam(p, oWarpMode)]) == o);
            job.live = true; job.U = U; job.warpMode = warpMode; job.incT = incT; job.posT = posT; job.warpT = warpT; job.feedsFm = feedsFm;
            job.settles = warpMode >= wBendOut; // these warps leave an offset, which is taken out below
            if (on && (normG > 0.0f || prevSum > 0.0f || feedsFm)) {
                job.run = true;
                const int F = wt->numFrames;
                const float posScale = (float) (F - 1), inv = 1.0f / (float) nOS;
                const float posStep = (posT - os.pos) * inv, warpStep = (warpT - os.warp) * inv;
                const double incStep = (incT - os.inc) * (double) inv;
                // sync and bend raise the effective bandwidth, so pick a duller mip for them
                const float wMax = std::max(os.warp, warpT);
                job.bw = os.bandOf(wMax, (float) warpMode, [&]() -> double { return warpMode == 2 ? 1.0 + 7.0 * wMax : warpMode == 1 ? std::exp2(3.0 * wMax) : warpBandwidth(warpMode, wMax); });
                // Everything the unison voices share is worked out once per sample. While Warp or Position is not
                // moving every sample gets the same answer, so the first one is copied along.
                OscShared& sh = job.sh; sh.nextFrame = F > 1 ? Wavetable::kStride : 0;
                const int n4 = (nOS + 3) & ~3; // filled out to whole fours with copies of the last sample
                const bool curved = warpMode == wBend || warpMode == wBendOut || warpMode == wStepped;
                const int warps = warpStep == 0.0f ? 1 : nOS, places = posStep == 0.0f ? 1 : nOS;
                for (int i = 0; i < warps; ++i) {
                    const float w = sh.amount[i] = os.warp + warpStep * (float) i;
                    sh.curve[i] = curved ? os.curveOf(w, (float) warpMode, [&] { return warpCurve(warpMode, w); }) : 0.0f;
                }
                if (warps == 1) { std::fill(sh.amount + 1, sh.amount + kChunkOS, sh.amount[0]); std::fill(sh.curve + 1, sh.curve + kChunkOS, sh.curve[0]); }
                else for (int i = nOS; i < n4; ++i) { sh.amount[i] = sh.amount[nOS - 1]; sh.curve[i] = sh.curve[nOS - 1]; }
                for (int i = 0; i < places; ++i) {
                    const float fp = (os.pos + posStep * (float) i) * posScale;
                    const int f0 = F > 1 ? std::min((int) fp, F - 2) : 0;
                    sh.between[i] = F > 1 ? fp - (float) f0 : 0.0f; sh.frameAt[i] = f0 * Wavetable::kStride;
                }
                if (places == 1) { std::fill(sh.between + 1, sh.between + kChunkOS, sh.between[0]); std::fill(sh.frameAt + 1, sh.frameAt + kChunkOS, sh.frameAt[0]); }
                else for (int i = nOS; i < n4; ++i) { sh.between[i] = sh.between[nOS - 1]; sh.frameAt[i] = sh.frameAt[nOS - 1]; }
                if (modulatorOf(o, warpMode) >= 0) { std::copy(fmBuf[o], fmBuf[o] + kChunkOS, sh.fm); for (int i = nOS; i < n4; ++i) sh.fm[i] = sh.fm[nOS - 1]; }
                // its unison voices join the queue for the phase run
                job.lane = lanes.count;
                for (int u = 0; u < U; ++u) {
                    const int n = lanes.count++; const double r = os.ratio[u];
                    lanes.ph[n] = os.phase[u]; lanes.inc[n] = os.inc * r; lanes.dInc[n] = incStep * r;
                    lanes.gl[n] = os.gL[u]; lanes.gr[n] = os.gR[u]; lanes.dgl[n] = (tgL[u] - lanes.gl[n]) * inv; lanes.dgr[n] = (tgR[u] - lanes.gr[n]) * inv;
                }
            }
        }
        for (int first = 0; first < lanes.count;) {
            const int left = lanes.count - first;
            if (left > 4) { phaseRun<8>(lanes, first, std::min(8, left), nOS); first += 8; } else { phaseRun<4>(lanes, first, left, nOS); first += 4; }
        }
        for (int o = 0; o < kNumOscs; ++o) {
            const OscJob& job = jobs[o];
            if (!job.live) continue;
            OscState& os = v.osc[o];
            const Wavetable* wt = tables[o];
            const int U = job.U, warpMode = job.warpMode; const double incT = job.incT, bw = job.bw; const float posT = job.posT, warpT = job.warpT;
            const bool settles = job.settles, feedsFm = job.feedsFm;
            const float* tgL = job.tgL; const float* tgR = job.tgR; const float* gM = job.gM; const OscShared& sh = job.sh;
            float oL[kChunkOS], oR[kChunkOS], mono[kChunkOS];
            bool nothing = false; // true when all three are known to be silence, and so are not even filled in
            if (job.run) {
                std::fill(oL, oL + nOS, 0.0f); std::fill(oR, oR + nOS, 0.0f); std::fill(mono, mono + nOS, 0.0f);
                float (*phs)[kChunkOS] = lanes.phs + job.lane; float (*gls)[kChunkOS] = lanes.gls + job.lane; float (*grs)[kChunkOS] = lanes.grs + job.lane;
                switch (warpMode) { // the warp is fixed inside each of these, so their loops have no choices left to make
                    case wBend: unisonBlock<wBend>(os, wt, U, nOS, incT, bw, tgL, tgR, gM, sh, phs, gls, grs, oL, oR, mono); break;
                    case wSync: unisonBlock<wSync>(os, wt, U, nOS, incT, bw, tgL, tgR, gM, sh, phs, gls, grs, oL, oR, mono); break;
                    case wFm1: case wFm2: unisonBlock<wFm1>(os, wt, U, nOS, incT, bw, tgL, tgR, gM, sh, phs, gls, grs, oL, oR, mono); break;
                    case wRing1: case wRing2: unisonBlock<wRing1>(os, wt, U, nOS, incT, bw, tgL, tgR, gM, sh, phs, gls, grs, oL, oR, mono); break;
                    case wBendOut: unisonBlock<wBendOut>(os, wt, U, nOS, incT, bw, tgL, tgR, gM, sh, phs, gls, grs, oL, oR, mono); break;
                    case wSqueeze: unisonBlock<wSqueeze>(os, wt, U, nOS, incT, bw, tgL, tgR, gM, sh, phs, gls, grs, oL, oR, mono); break;
                    case wSkew: unisonBlock<wSkew>(os, wt, U, nOS, incT, bw, tgL, tgR, gM, sh, phs, gls, grs, oL, oR, mono); break;
                    case wMirror: unisonBlock<wMirror>(os, wt, U, nOS, incT, bw, tgL, tgR, gM, sh, phs, gls, grs, oL, oR, mono); break;
                    case wStepped: unisonBlock<wStepped>(os, wt, U, nOS, incT, bw, tgL, tgR, gM, sh, phs, gls, grs, oL, oR, mono); break;
                    case wSoftSync: unisonBlock<wSoftSync>(os, wt, U, nOS, incT, bw, tgL, tgR, gM, sh, phs, gls, grs, oL, oR, mono); break;
                    default: unisonBlock<wOff>(os, wt, U, nOS, incT, bw, tgL, tgR, gM, sh, phs, gls, grs, oL, oR, mono); break;
                }
                for (int u = 0; u < U; ++u) os.phase[u] = lanes.ph[job.lane + u];
            } else {
                // keep phases moving so an oscillator switched on mid-note is not phase-locked to note start
                for (int u = 0; u < U; ++u) { double ph = os.phase[u] + incT * os.ratio[u] * nOS; os.phase[u] = ph - std::floor(ph); os.gL[u] = tgL[u]; os.gR[u] = tgR[u]; }
                // It adds silence, unless the offset remover still has something to let go of.
                nothing = !settles || (os.dc[0] == 0.0f && os.dc[1] == 0.0f);
                if (!nothing) { std::fill(oL, oL + nOS, 0.0f); std::fill(oR, oR + nOS, 0.0f); std::fill(mono, mono + nOS, 0.0f); }
            }
            os.inc = incT; os.pos = posT; os.warp = warpT;
            if (nothing) {
                // Adding silence to the mix changes nothing. The record the other oscillators read for FM needs it written
                // only until the whole record is silence.
                if (os.quiet < 64) { for (int i = 0; i < nOS; ++i) os.hist[(os.histW + (uint32_t) i) & 63u] = 0.0f; os.quiet += nOS; }
            } else {
                if (settles) {
                    const float c = 2.0f * kPi * 12.0f / srOS; float* const out[3] = {oL, oR, mono};
                    for (int b = 0; b < (feedsFm ? 3 : 2); ++b) { float z = os.dc[b]; for (int i = 0; i < nOS; ++i) { z += c * (out[b][i] - z); out[b][i] -= z; } os.dc[b] = z; }
                }
                for (int i = 0; i < nOS; ++i) os.hist[(os.histW + (uint32_t) i) & 63u] = mono[i];
                for (int i = 0; i < nOS; ++i) { tmpL[i] += oL[i]; tmpR[i] += oR[i]; }
                os.quiet = 0;
            }
            os.histW += (uint32_t) nOS;
        }

        // ---- sub and noise ----
        const float subT = params[pSubOn] > 0.5f ? norm(mdSubLevel) * v.mixRest : 0.0f, noiseT = params[pNoiseOn] > 0.5f ? norm(mdNoiseLevel) * v.mixRest : 0.0f;
        if (fresh) { v.subLevel = subT * subT; v.noiseLevel = noiseT * noiseT; }
        const float invN = 1.0f / (float) nOS;
        if (subT > 0.0f || v.subLevel > 0.0f) {
            const float subNote = basePitch + params[pSubOct] * 12.0f;
            const double inc = (double) v.subHzOf(subNote, [subNote] { return midiToHz(subNote); }) / (double) srOS;
            const int shape = (int) params[pSubShape];
            float lv = v.subLevel; const float dl = (subT * subT - lv) * invN;
            double ph = v.subPhase;
            for (int i = 0; i < nOS; ++i) {
                const float p = (float) ph;
                float s;
                if (shape == 0) s = std::sin(2.0f * kPi * p);
                else if (shape == 1) s = p < 0.25f ? 4.0f * p : p < 0.75f ? 2.0f - 4.0f * p : 4.0f * p - 4.0f;
                else {
                    s = p < 0.5f ? 1.0f : -1.0f;
                    auto blep = [&](float t) { const float d = (float) inc; if (t < d) { t /= d; return t + t - t * t - 1.0f; } if (t > 1.0f - d) { t = (t - 1.0f) / d; return t * t + t + t + 1.0f; } return 0.0f; };
                    s += blep(p); float q = p + 0.5f; if (q >= 1.0f) q -= 1.0f; s -= blep(q);
                    s *= 0.7f;
                }
                tmpL[i] += s * lv; tmpR[i] += s * lv; lv += dl;
                ph += inc; if (ph >= 1.0) ph -= 1.0;
            }
            v.subPhase = ph; v.subLevel = subT * subT;
        }
        if (noiseT > 0.0f || v.noiseLevel > 0.0f) {
            const float col = params[pNoiseColor];
            const float rate = srOS;
            const float c = noiseOf(col, rate, [col, rate] { return 1.0f - std::exp(-2.0f * kPi * (200.0f * std::pow(100.0f, std::min(1.0f, col * 2.0f))) / rate); }), hpMix = std::max(0.0f, col * 2.0f - 1.0f);
            float lv = v.noiseLevel; const float dl = (noiseT * noiseT - lv) * invN;
            const int kind = (int) params[pNoiseType];
            // each kind's own numbers are worked out only when that kind is playing
            const float chance = 90.0f / srOS, fade = kind == ntCrackle ? fadeOf(rate, [rate] { return std::exp(-1.0f / (0.0005f * rate)); }) : 0.0f; // crackle: about 90 ticks a second, each half a millisecond
            const double hop = kind == ntDigital ? std::min(1.0, (double) midiToHz(basePitch) * 16.0 / (double) srOS) : 0.0;  // digital: a new level 16 times per cycle of the note
            if (kind == ntWind) { if (v.noise.uni() < dt * 3.0f) v.windTo = 250.0f * std::pow(6.0f, v.noise.uni()); v.windHz += (v.windTo - v.windHz) * (1.0f - std::exp(-dt / 0.35f)); }
            const float gw = kind == ntWind ? std::tan(kPi * v.windHz / srOS) : 0.0f, windGain = kind == ntWind ? std::sqrt(srOS / v.windHz) * 0.33f : 0.0f;
            // the running values stay in registers for the length of the block
            Rng draw = v.noise; Svf wind = v.wind; float kept = v.noiseHeld, low = v.noiseLp; double phase = v.noisePhase;
            auto next = [&]() -> float {
                switch (kind) {
                    case ntCrackle: kept *= fade; if (draw.uni() < chance) kept += 2.5f * draw.bi(); return kept;
                    case ntDigital: phase += hop; if (phase >= 1.0) { phase -= std::floor(phase); kept = draw.bi(); } return kept;
                    case ntWind: { float lp, bp, hp; wind.tick(draw.bi(), gw, 0.35f, lp, bp, hp); return bp * 0.35f * windGain; }
                    default: return draw.bi();
                }
            };
            for (int i = 0; i < nOS; ++i) {
                const float wn = next();
                low += c * (wn - low);
                const float s = low + hpMix * (wn - 2.0f * low);
                tmpL[i] += s * lv; tmpR[i] += s * lv; lv += dl;
            }
            v.noise = draw; v.wind = wind; v.noiseHeld = kept; v.noiseLp = low; v.noisePhase = phase;
            v.noiseLevel = noiseT * noiseT;
        }

        // ---- filter ----
        const float cutN = norm(mdCutoff);
        bool waits = false; Waiting& job = waiting[numWaiting];
        if (params[pFlt2On] > 0.5f) {
            // Two filters. Nothing waits here: each note goes through its first filter and then its second (or through
            // both from the same sound, added together) before the next note starts.
            const bool first = params[pFltOn] > 0.5f, beside = (int) params[pFltRoute] == 1 && first;
            float inL[kChunkOS], inR[kChunkOS];
            if (beside) { std::copy(tmpL, tmpL + kChunkOS, inL); std::copy(tmpR, tmpR + kChunkOS, inR); }
            if (first) {
                const float keyArg = params[pFltKey] * (v.pitch - 60.0f) / 12.0f;
                const float fc = std::clamp(v.cutOf(cutN, [&] { return paramDef(pFltCutoff).fromNorm(cutN); }) * v.keyOf(keyArg, [keyArg] { return std::exp2(keyArg); }), 16.0f, std::min(22000.0f, srOS * 0.45f));
                const int type = (int) params[pFltType];
                filterNow(v, type, fc, norm(mdRes), norm(mdDrive), isMorph(type) ? norm(mdMorph) : 0.0f, nOS, fresh);
            }
            if (beside) for (int i = 0; i < kChunkOS; ++i) { std::swap(tmpL[i], inL[i]); std::swap(tmpR[i], inR[i]); } // the first filter's answer is put by
            {
                const float cut2N = norm(mdCutoff2), res2 = norm(mdRes2), keyArg = params[pFlt2Key] * (v.pitch - 60.0f) / 12.0f;
                const int type = (int) params[pFlt2Type];
                std::swap(static_cast<FilterPart&>(v), v.second); combBase = combBuf2.data(); // the same code, on the second filter's memory
                const float fc = std::clamp(v.cutOf(cut2N, [&] { return paramDef(pFlt2Cutoff).fromNorm(cut2N); }) * v.keyOf(keyArg, [keyArg] { return std::exp2(keyArg); }), 16.0f, std::min(22000.0f, srOS * 0.45f));
                filterNow(v, type, fc, res2, 0.0f, isMorph(type) ? params[pFlt2Morph] : 0.0f, nOS, fresh);
                std::swap(static_cast<FilterPart&>(v), v.second); combBase = combBuf.data();
            }
            if (beside) for (int i = 0; i < nOS; ++i) { tmpL[i] += inL[i]; tmpR[i] += inR[i]; }
        } else if (params[pFltOn] > 0.5f) {
            const float keyArg = params[pFltKey] * (v.pitch - 60.0f) / 12.0f;
            const float fc = std::clamp(v.cutOf(cutN, [&] { return paramDef(pFltCutoff).fromNorm(cutN); }) * v.keyOf(keyArg, [keyArg] { return std::exp2(keyArg); }), 16.0f, std::min(22000.0f, srOS * 0.45f));
            const int type = (int) params[pFltType];
            if (type >= ftLadder) extraFilter(v, type, fc, norm(mdRes), norm(mdDrive), isMorph(type) ? norm(mdMorph) : 0.0f, nOS, fresh);
            else {
            const bool cold = fresh || v.lastFilter >= ftLadder; v.lastFilter = type; // the other kind left numbers that mean something else
            const bool two = type == 1 || type == 3 || type == 5;
            const float res = norm(mdRes);
            const float q = v.qOf(res, two ? 1.0f : 0.0f, [res, two] { float sharp = 0.707f * std::pow(42.0f, res); if (two) sharp = std::pow(sharp, 0.62f); return sharp; });
            const float tanArg = kPi * fc / srOS, gT = v.tanOf(tanArg, [tanArg] { return std::tan(tanArg); }), kT = 1.0f / q, drvT = norm(mdDrive);
            if (cold) { v.g = gT; v.k = kT; v.drive = drvT; }
            float g = v.g, k = v.k, drv = v.drive;
            const float dg = (gT - g) * invN, dk = (kT - k) * invN, dd = (drvT - drv) * invN;
            const bool driven = drvT > 0.0f || v.drive > 0.0f;
            // This filter is not run here. The note waits, and up to four of them go through it together.
            waits = true; job.type = type; job.driven = driven; job.g = g; job.k = k; job.drv = drv; job.dg = dg; job.dk = dk; job.dd = dd;
            v.g = gT; v.k = kT; v.drive = drvT;
            }
        }
        if (&v == &voices[0] || v.age == ageCounter) dispCutoff.store(cutN, std::memory_order_relaxed);

        // ---- amp ----
        const float lvl = norm(mdAmpLevel), pan = val(mdAmpPan), ang = (pan + 1.0f) * 0.25f * kPi;
        const float gain = a[0] * (0.25f + 0.75f * v.velocity) * lvl * lvl;
        const auto& turn = v.ampOf(ang, [ang] { return std::array<float, 2>{std::cos(ang), std::sin(ang)}; });
        const float tL = gain * turn[0] * 1.41421356f, tR = gain * turn[1] * 1.41421356f;
        if (fresh) { v.ampL = 0; v.ampR = 0; }
        float gl = v.ampL, gr = v.ampR;
        const float dgl = (tL - gl) * invN, dgr = (tR - gr) * invN;
        if (waits) {
            if (numWaiting > 0 && waiting[0].type != job.type) finishWaiting(nOS); // one kind of filter at a time (it is the same for every note, so this never happens)
            Waiting& w = waiting[numWaiting++]; if (&w != &job) w = job;
            w.voice = &v; w.gl = gl; w.gr = gr; w.dgl = dgl; w.dgr = dgr;
            std::copy(tmpL, tmpL + kChunkOS, w.l); std::copy(tmpR, tmpR + kChunkOS, w.r);
            if (numWaiting == kWaiting) finishWaiting(nOS);
        } else {
            finishWaiting(nOS); // the notes before this one reach the mix first, as they always have
            toMix(tmpL, tmpR, gl, gr, dgl, dgr, nOS);
        }
        v.ampL = tL; v.ampR = tR;
        v.fresh = false;
        if (!v.env[0].active()) { v.active = false; v.gate = false; }
    }

    // A note's block into the mix, with its gain moving from where it was to where it should be.
    void toMix(const float* l, const float* r, float gl, float gr, float dgl, float dgr, int nOS) {
        if (dgl == 0.0f && dgr == 0.0f && !std::signbit(gl) && !std::signbit(gr)) {
            // Not moving: the same gain for every sample, so four at a time. (Past the end of an odd block it mixes
            // samples nobody reads.)
            const F4 L = F4::all(gl), R = F4::all(gr);
            for (int i = 0; i < nOS; i += 4) { F4::muladd(F4::load(l + i), L, F4::load(busL + i)).store(busL + i); F4::muladd(F4::load(r + i), R, F4::load(busR + i)).store(busR + i); }
            return;
        }
        for (int i = 0; i < nOS; ++i) { busL[i] = mulAdd(l[i], gl, busL[i]); busR[i] = mulAdd(r[i], gr, busR[i]); gl += dgl; gr += dgr; }
    }

    // A note whose filter has not run yet: what goes in, the filter's settings across the block, and its gain into the mix.
    static constexpr int kWaiting = 4;
    struct Waiting { Voice* voice = nullptr; int type = 0; bool driven = false; float g = 0, k = 0, drv = 0, dg = 0, dk = 0, dd = 0, gl = 0, gr = 0, dgl = 0, dgr = 0, l[kChunkOS] = {}, r[kChunkOS] = {}; };
    Waiting waiting[kWaiting]; int numWaiting = 0;

    // Filters the waiting notes and mixes them in, in the order they came. Every sample of a filter waits for the one
    // before it, which leaves the processor idle most of the time. Several notes side by side fill that time: each gets
    // exactly the sums it would get alone.
    void finishWaiting(int nOS) {
        const int n = numWaiting; numWaiting = 0;
        if (n == 0) return;
        const int type = waiting[0].type; const bool two = type == 1 || type == 3 || type == 5;
        if (n == 1) { // nobody to share with
            Waiting& w = waiting[0];
            std::copy(w.l, w.l + kChunkOS, tmpL); std::copy(w.r, w.r + kChunkOS, tmpR);
            switch (type) {
                case 0: case 1: svfBlock(*w.voice, nOS, two, w.driven, w.g, w.k, w.drv, w.dg, w.dk, w.dd, [](float lp, float, float) { return lp; }); break;
                case 2: case 3: svfBlock(*w.voice, nOS, two, w.driven, w.g, w.k, w.drv, w.dg, w.dk, w.dd, [](float, float bp, float) { return bp; }); break;
                case 4: case 5: svfBlock(*w.voice, nOS, two, w.driven, w.g, w.k, w.drv, w.dg, w.dk, w.dd, [](float lp, float, float hp) { (void) lp; return hp; }); break;
                default: svfBlock(*w.voice, nOS, two, w.driven, w.g, w.k, w.drv, w.dg, w.dk, w.dd, [](float lp, float, float hp) { return lp + hp; }); break;
            }
            toMix(tmpL, tmpR, w.gl, w.gr, w.dgl, w.dgr, nOS);
            return;
        }
        const int pick = type <= 1 ? 0 : type <= 3 ? 1 : type <= 5 ? 2 : 3;
        if (n <= 2) { switch (pick) { case 0: svfGroup<1, 0>(n, nOS, two); break; case 1: svfGroup<1, 1>(n, nOS, two); break; case 2: svfGroup<1, 2>(n, nOS, two); break; default: svfGroup<1, 3>(n, nOS, two); break; } }
        else { switch (pick) { case 0: svfGroup<2, 0>(n, nOS, two); break; case 1: svfGroup<2, 1>(n, nOS, two); break; case 2: svfGroup<2, 2>(n, nOS, two); break; default: svfGroup<2, 3>(n, nOS, two); break; } }
        for (int s = 0; s < n; ++s) { const Waiting& w = waiting[s]; toMix(w.l, w.r, w.gl, w.gr, w.dgl, w.dgr, nOS); }
    }

    // The state variable filter for up to 2 * NV notes at once. Each note's left and right take two places in a row of four.
    // Pick: 0 low, 1 band, 2 high, 3 notch.
    template <int NV, int Pick> void svfGroup(int n, int nOS, bool two) {
        constexpr int W = 4 * NV;
        float x[kChunkOS][W];
        float g[W] = {}, k[W] = {}, dg[W] = {}, dk[W] = {}, s1[W] = {}, s2[W] = {}, s3[W] = {}, s4[W] = {};
        if (2 * n < W) for (int i = 0; i < nOS; ++i) for (int c = 2 * n; c < W; ++c) x[i][c] = 0.0f; // spare places filter silence
        for (int s = 0; s < n; ++s) {
            const Waiting& w = waiting[s]; const Voice& v = *w.voice; const int a = 2 * s, b = a + 1;
            g[a] = g[b] = w.g; k[a] = k[b] = w.k; dg[a] = dg[b] = w.dg; dk[a] = dk[b] = w.dk;
            s1[a] = v.svf[0][0].ic1; s2[a] = v.svf[0][0].ic2; s3[a] = v.svf[0][1].ic1; s4[a] = v.svf[0][1].ic2;
            s1[b] = v.svf[1][0].ic1; s2[b] = v.svf[1][0].ic2; s3[b] = v.svf[1][1].ic1; s4[b] = v.svf[1][1].ic2;
            // drive comes before the filter and has nothing to wait for, so it is done here, a note at a time
            float drv = w.drv;
            for (int i = 0; i < nOS; ++i) {
                float xl = w.l[i] + 1e-18f, xr = w.r[i] + 1e-18f;
                if (w.driven) { const float pre = 1.0f + drv * 8.0f, post = 1.0f / (1.0f + drv * 1.6f); xl = softClip(xl * pre) * post; xr = softClip(xr * pre) * post; }
                x[i][a] = xl; x[i][b] = xr;
                drv += w.dd;
            }
        }
        F4 G[NV], K[NV], DG[NV], DK[NV], A[NV], B[NV], C[NV], D[NV];
        for (int j = 0; j < NV; ++j) { G[j] = F4::load(g + 4 * j); K[j] = F4::load(k + 4 * j); DG[j] = F4::load(dg + 4 * j); DK[j] = F4::load(dk + 4 * j); A[j] = F4::load(s1 + 4 * j); B[j] = F4::load(s2 + 4 * j); C[j] = F4::load(s3 + 4 * j); D[j] = F4::load(s4 + 4 * j); }
        const F4 one = F4::all(1.0f), twice = F4::all(2.0f);
        // One stage, as Svf::tick does it: ic1 and ic2 are the stage's memory, and what comes back is the output asked for.
        auto stage = [&](F4 in, F4 a1, F4 a2, F4 a3, F4 kk, F4& ic1, F4& ic2) {
            const F4 v3 = in - ic2, v1 = F4::muladd(a1, ic1, a2 * v3), v2 = F4::muladd(a3, v3, F4::muladd(a2, ic1, ic2));
            ic1 = F4::mulsub(twice, v1, ic1); ic2 = F4::mulsub(twice, v2, ic2);
            if constexpr (Pick == 0) return v2;
            else if constexpr (Pick == 1) return v1;
            else { const F4 hp = F4::submul(in, kk, v1) - v2; if constexpr (Pick == 2) return hp; else return v2 + hp; }
        };
        for (int i = 0; i < nOS; ++i)
            for (int j = 0; j < NV; ++j) {
                const F4 a1 = one / F4::muladd(G[j], G[j] + K[j], one), a2 = G[j] * a1, a3 = G[j] * a2;
                F4 y = stage(F4::load(x[i] + 4 * j), a1, a2, a3, K[j], A[j], B[j]);
                if (two) y = stage(y, a1, a2, a3, K[j], C[j], D[j]);
                y.store(x[i] + 4 * j);
                G[j] = G[j] + DG[j]; K[j] = K[j] + DK[j];
            }
        for (int j = 0; j < NV; ++j) { A[j].store(s1 + 4 * j); B[j].store(s2 + 4 * j); C[j].store(s3 + 4 * j); D[j].store(s4 + 4 * j); }
        for (int s = 0; s < n; ++s) {
            Waiting& w = waiting[s]; Voice& v = *w.voice; const int a = 2 * s, b = a + 1;
            v.svf[0][0].ic1 = s1[a]; v.svf[0][0].ic2 = s2[a]; v.svf[0][1].ic1 = s3[a]; v.svf[0][1].ic2 = s4[a];
            v.svf[1][0].ic1 = s1[b]; v.svf[1][0].ic2 = s2[b]; v.svf[1][1].ic1 = s3[b]; v.svf[1][1].ic2 = s4[b];
            for (int i = 0; i < nOS; ++i) { w.l[i] = x[i][a]; w.r[i] = x[i][b]; }
        }
    }
};

} // namespace tenet
