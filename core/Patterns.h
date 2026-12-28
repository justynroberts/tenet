// Named patterns, separate from the sounds. A pattern is the grid plus how it is played; picking one leaves the sound alone.
// Grid: one token per step: "." rest, "1".."8" rung, "_" tie, "!" after a rung for an accent.
#pragma once
#include "Params.h"

namespace tenet {

inline bool isPatternParam(int id) { return (id >= pArpOn && id < pPatternEnd) || id == pPhrase || id == pPhraseKey || id == pReach; }

struct NamedPattern {
    const char* name;
    const char* group;
    const char* grid;
    int mode = amPattern, rate = 3;
    float gate = 0.55f, swing = 0;
    int length = 16, rise = 0;
    int phrase = 0; // 1 and up: a fixed sequence from Phrases.h, and the grid is not used
    // Latch, the key and the range stay as the player has them. A fixed sequence leaves the grid and its settings alone too.
    bool sets(int id) const {
        if (!isPatternParam(id) || id == pArpLatch || id == pArpStyle || id == pPhraseKey || id == pReach) return false;
        return phrase == 0 || id == pArpOn || id == pArpRate || id == pArpGate || id == pArpSwing || id == pArpRise || id == pPhrase;
    }
};

inline const std::vector<NamedPattern>& namedPatterns() {
    static const std::vector<NamedPattern> all = [] {
    std::vector<NamedPattern> p = {
        // ---- rolling 16ths ----
        {"Roller", "Rolling", "1! 3 2 3  1! 4 2 4  1! 3 2 3  2! 5 3 4"},
        {"Sky Climber", "Rolling", "1! 2 3 2  1! 3 4 3  2! 3 4 3  2! 4 5 4", amPattern, 3, 0.5f, 0, 16, 4},
        {"Night Drive", "Rolling", "1! 2 4 2  3! 2 4 2  1! 2 5 2  3! 2 4 3"},
        {"Pinwheel", "Rolling", "5! 3 1 3  4! 3 1 3  5! 3 1 3  6! 4 2 4"},
        {"Tide", "Rolling", "1! 2 3 4  5! 4 3 2  1! 2 3 4  6! 5 4 3"},
        {"Glider", "Rolling", "3! 1 2 4  3! 1 2 5  3! 1 2 4  6! 5 4 2"},
        {"Slipstream", "Rolling", "1! 4 3 4  2! 4 3 5  1! 4 3 4  2! 6 5 4", amPattern, 3, 0.45f},
        {"Palindrome", "Rolling", "1! 2 3 5  4! 2 3 6  6! 3 2 4  5! 3 2 1"},
        {"Afterglow", "Rolling", "1! 5 3 5  2! 5 3 5  1! 5 4 5  2! 6 4 6"},
        {"Coastline", "Rolling", "1! 2 3 5  2! 3 5 6  3! 5 6 5  3! 2 1 2"},
        {"Fast Lane", "Rolling", "1! 1 3 1  4! 1 3 1  1! 1 5 1  4! 1 3 2"},
        {"Helix", "Rolling", "1! 4 2 5  3! 6 4 7  5! 3 6 4  2! 5 3 1"},
        {"Northbound", "Rolling", "3! 3 1 3  4! 4 1 4  3! 3 1 3  5! 5 2 5"},
        {"Slow Climb", "Rolling", "1! 3 2 4  1! 3 2 4  2! 4 3 5  2! 4 3 5", amPattern, 3, 0.55f, 0, 16, 8},
        {"Silver Thread", "Rolling", "6! 5 3 5  6! 4 2 4  6! 5 3 5  7! 4 2 1"},
        {"Undulate", "Rolling", "1! 2 4 5  4! 2 1 2  1! 3 5 6  5! 3 1 3"},
        // ---- melodies ----
        {"Anthem Line", "Melody", "3! _ .  4 _ .  3 _  5! _ .  4 _ .  3 _", amPattern, 3, 0.9f},
        {"Sunrise", "Melody", "1! _ _  2 _ _  3 _  4! _ _  5 _ _  6 _", amPattern, 3, 0.9f},
        {"Homecoming", "Melody", "5! _ _  4 _ _  3 _  4! _ _  3 _  2 _ _", amPattern, 3, 0.92f},
        {"Lighthouse", "Melody", "4! _ _ .  4 _ 5 _  6! _ _ .  5 _ 3 _", amPattern, 3, 0.9f},
        {"Letter Home", "Melody", "2! _ 3 _  5 _ _ .  4! _ 3 _  2 _ 1 _", amPattern, 3, 0.88f},
        {"Long Goodbye", "Melody", "6! _ _ _  5 _ _ _  4! _ _ _  3 _ 2 _", amPattern, 3, 0.96f},
        {"Skip Rope", "Melody", "3! . 3 5  . 4 . 3  2! . 2 4  . 3 . 1", amPattern, 3, 0.6f},
        {"Two Voices", "Melody", "1! . 5 .  2 . 6 .  1! . 5 .  3 . 7 _", amPattern, 3, 0.7f},
        {"Horizon Call", "Melody", "5! _ _ _  _ _ 6 _  5! _ _ 4  _ _ 3 _", amPattern, 3, 0.94f},
        {"First Light", "Melody", "1! _ 3 _  4 _ 5 _  6! _ _ _  _ _ 5 _", amPattern, 3, 0.92f},
        {"Falling Leaves", "Melody", "6! _ 5 .  4 _ 3 .  5! _ 4 .  3 _ 2 .", amPattern, 3, 0.85f},
        {"Question", "Melody", "3! _ 4 _  6 _ _ _  . . 3 _  4! _ 7 _", amPattern, 3, 0.9f},
        {"Answer", "Melody", "7! _ 6 _  4 _ _ _  . . 6 _  4! _ 3 _", amPattern, 3, 0.9f},
        {"Half Moon", "Melody", "4! _ _ 3  _ _ 4 _  5! _ _ 4  _ _ 2 _", amPattern, 3, 0.9f},
        {"Runaway", "Melody", "5! . 5 6  . 5 4 .  3! . 3 4  . 5 . 6", amPattern, 3, 0.65f},
        {"Carillon", "Melody", "8! _ 7 _  5 _ 6 _  8! _ 5 _  4 _ 3 _", amPattern, 1, 0.8f},
        // ---- plucks ----
        {"Dotted Steps", "Pluck", "1! . . 2  . . 3 .  . 4! . .  5 . . .", amPattern, 3, 0.5f},
        {"Raindrops", "Pluck", "5! . . 3  . . 6 .  . 4 . .  2! . 3 .", amPattern, 3, 0.4f},
        {"Stepping Stones", "Pluck", "1! . 2 .  . 3 . 4  . . 5! .  4 . 2 .", amPattern, 3, 0.45f},
        {"Ping", "Pluck", "4! . . .  . . 6 .  . . . 5!  . . . .", amPattern, 3, 0.35f},
        {"Music Box", "Pluck", "5! 6 7 .  6 5 . 3  5! 6 7 .  8 7 . 5", amPattern, 3, 0.4f},
        {"Marimba Walk", "Pluck", "1! . 3 4  . 3 . 2  1! . 3 5  . 4 3 .", amPattern, 3, 0.4f},
        {"Crystals", "Pluck", "8! . 6 .  7 . 5 .  6! . 4 .  5 . 3 .", amPattern, 5, 0.5f},
        {"Fireflies", "Pluck", "8! . . 5  . 7 . .  6! . . 8  . 5 . .", amPattern, 3, 0.35f},
        {"Cobbles", "Pluck", "1! . 3 1  . 4 . 3  1! . 5 .  3 . 4 2", amPattern, 3, 0.4f},
        {"Moth", "Pluck", ". 5! . 3  . 5 6 .  . 4! . 2  . 4 5 .", amPattern, 3, 0.35f},
        {"Dripping Tap", "Pluck", "6! . . .  . 6 . .  . . 3! .  . . . 5", amPattern, 3, 0.3f},
        {"Call Box", "Pluck", "5! 5 . 7  7 . 5 .  4! 4 . 6  6 . 4 .", amPattern, 3, 0.4f},
        {"Hopscotch", "Pluck", "1! . 4 .  2 5 . 3  . 6! . 4  2 . 5 .", amPattern, 3, 0.45f},
        {"Wind Chime", "Pluck", "8! . 7 6  . 8 . 5  7! . 6 .  8 . 4 .", amPattern, 5, 0.5f},
        {"Late Checkout", "Pluck", "3! . . 4  . . 6 .  3! . . 5  . 4 . .", amPattern, 3, 0.5f, 0.25f},
        // ---- threes ----
        {"Three Over Four", "Threes", "1! 2 3  1! 2 3  1! 2 4  1! 2 4  1! 3 5  4!"},
        {"Waltz Engine", "Threes", "1! 3 5  3 5 3  1! 4 6  4 6 4", amPattern, 3, 0.55f, 0, 12},
        {"Triplet Rush", "Threes", "1! 2 3  2! 3 4  3! 4 5  4! 3 2", amPattern, 4, 0.55f, 0, 12},
        {"Five Alive", "Threes", "1! 3 2 4 3  1! 3 2 5 4", amPattern, 3, 0.5f, 0, 10},
        {"Seven Bridges", "Threes", "1! 3 5 4  2! 4 3  1! 3 5 6  4! 3 2", amPattern, 3, 0.5f, 0, 14},
        {"Tresillo Run", "Threes", "1! 3 5  2! 4 6  3! 5  1! 3 5  2! 4 6  7! 5"},
        {"Six Eight", "Threes", "1! _ 3 4 _ 3  2! _ 4 5 _ 4", amPattern, 3, 0.75f, 0, 12},
        {"Nine Lives", "Threes", "1! 3 5  2! 4 6  3! 5 7", amPattern, 3, 0.5f, 0, 9},
        {"Eleven", "Threes", "1! 4 3 5  2! 4 3  1! 5 3 4", amPattern, 3, 0.5f, 0, 11},
        {"Triplet Fall", "Threes", "6! 5 4  5! 4 3  4! 3 2  3! 2 1", amPattern, 4, 0.55f, 0, 12},
        {"Thirteen Steps", "Threes", "1! 3 2 4  1! 3 2 5  1! 4 3  2! 5", amPattern, 3, 0.5f, 0, 13},
        // ---- bass ----
        {"Offbeat Pump", "Bass", ". . 1! .  . . 1! .  . . 1! .  . . 1! 1", amPattern, 3, 0.8f},
        {"Psy Gallop", "Bass", ". 1! 1 1  . 1! 1 1  . 1! 1 1  . 1! 1 1", amPattern, 3, 0.5f},
        {"Psy Turn", "Bass", ". 1! 1 1  . 1! 1 2  . 1! 1 1  . 1! 2 3", amPattern, 3, 0.5f},
        {"Acid Runner", "Bass", "1! 1 2 _  1 . 3! 1  1 2! _ 1  . 1 4! 2", amPattern, 3, 0.7f},
        {"Acid Rain", "Bass", "1! . 1 3  _ 1 . 2!  1 1 . 4!  _ 1 2 .", amPattern, 3, 0.75f},
        {"Octave Bounce", "Bass", "1! . 2 .  1! . 2 .  1! . 2 .  1! 1 2 1", amPattern, 3, 0.45f},
        {"Undertow", "Bass", "1! _ . 1  . . 1! _  . 1 . .  1! . 2 .", amPattern, 3, 0.75f},
        {"Heavy Boots", "Bass", "1! _ _ .  . . 1 .  1! _ . .  2 _ 1 .", amPattern, 3, 0.8f},
        {"Night Bus", "Bass", "1! . . 1  . . 1! .  . 1 . .  2! . 1 .", amPattern, 3, 0.6f},
        {"Rolling Low", "Bass", ". 1! 1 2  . 1! 1 1  . 1! 1 2  . 1! 3 1", amPattern, 3, 0.55f},
        {"Triplet Gallop", "Bass", "1! 1 1  . 1 1  1! 1 1  . 1 2", amPattern, 4, 0.5f, 0, 12},
        {"Acid Kink", "Bass", "1! _ 1 4  . 1 _ 1  3! . 1 1  _ 5 . 1", amPattern, 3, 0.75f},
        {"Acid Drip", "Bass", ". 1! . 1  2 _ . 1  . 1! 3 _  . 1 . 4", amPattern, 3, 0.7f},
        {"Half Step", "Bass", "1! _ _ _  _ . . .  . . 1! _  _ . 2 .", amPattern, 3, 0.9f},
        {"Garage Skip", "Bass", "1! . . 1  . . . 2!  . . 1 .  . 3 . .", amPattern, 3, 0.55f, 0.35f},
        {"Machine Room", "Bass", "1! 1 1 1  1 1 2! 1  1 1 1 1  1 3! 1 1", amPattern, 3, 0.4f},
        // ---- chords ----
        {"Trance Gate", "Chords", "1! . 1 1  1! . 1 1  1! . 1 1  1! . 1 .", amChord, 3, 0.6f},
        {"Broken Gate", "Chords", "1! . 1 1  . 1 1 .  1! . 1 .  1 1 . 1", amChord, 3, 0.55f},
        {"Strobe", "Chords", "1! 1 1 1  1! 1 1 1  1! 1 1 1  1! 1 1 1", amChord, 3, 0.35f},
        {"Three Three Two", "Chords", "1! _ .  1 _ .  1 _  1! _ .  1 _ .  1 _", amChord, 3, 0.8f},
        {"House Stabs", "Chords", ". . 1! .  . 1 . .  . . 1! .  1 . . .", amChord, 3, 0.45f, 0.15f},
        {"Rave Piano", "Chords", "1! . . 1  . . 1! .  . 1 . 1!  . . 1 .", amChord, 3, 0.6f},
        {"Big Chords", "Chords", "1! _ _ _  _ _ . .  1! _ _ _  1 _ _ .", amChord, 3, 0.95f},
        {"Dub Skank", "Chords", ". . . .  1! . . .  . . . .  1! . . 1", amChord, 3, 0.35f, 0.2f},
        {"Offbeat Chords", "Chords", ". . 1! .  . . 1! .  . . 1! .  . . 1! .", amChord, 3, 0.7f},
        {"Gate Runner", "Chords", "1! 1 . 1  1 . 1! .  1 1 . 1  . 1! 1 .", amChord, 3, 0.5f},
        {"Long Short", "Chords", "1! _ _ .  1 . 1! _  _ . 1 .  1! _ . 1", amChord, 3, 0.8f},
        {"Triplet Gate", "Chords", "1! . 1  1! . 1  1! . 1  1! 1 1", amChord, 4, 0.55f, 0, 12},
        {"Garage Chords", "Chords", "1! . . 1  . . . .  . 1! . .  1 . . .", amChord, 3, 0.4f, 0.35f},
        {"Stutter", "Chords", "1! 1 1 .  . . 1! 1  1 . . .  1! . 1 1", amChord, 5, 0.5f},
        {"Clave Chords", "Chords", "1! . . 1  . . 1! .  . . 1! .  1 . . .", amChord, 3, 0.5f},
        // ---- walking modes: the grid is only the rhythm ----
        {"Up", "Walk", "1! 1 1 1  1! 1 1 1  1! 1 1 1  1! 1 1 1", amUp},
        {"Down", "Walk", "1! 1 1 1  1! 1 1 1  1! 1 1 1  1! 1 1 1", amDown},
        {"Up and Down", "Walk", "1! 1 1 1  1! 1 1 1  1! 1 1 1  1! 1 1 1", amUpDown},
        {"Up in Threes", "Walk", "1! 1 .  1! 1 .  1! 1 .  1! 1 .  1! 1  1! .", amUp},
        {"Shuffle Walk", "Walk", "1! 1 1 1  1! . 1 1  1! 1 1 1  1! . 1 .", amUpDown, 3, 0.5f, 0.35f},
        {"Dice", "Walk", "1! . 1 1  . 1 1! .  1 1 . 1  1! . 1 1", amRandom, 3, 0.5f},
        {"Down in Threes", "Walk", "1! 1 .  1! 1 .  1! 1 .  1! 1 .  1! 1  1! .", amDown},
        {"As Played", "Walk", "1! 1 1 1  1! 1 1 1  1! 1 1 1  1! 1 1 1", amPlayed},
        {"Played with Gaps", "Walk", "1! . 1 1  . 1 . 1  1! . 1 1  . 1 1 .", amPlayed, 3, 0.45f},
        {"Triplet Walk", "Walk", "1! 1 1  1! 1 1  1! 1 1  1! 1 1", amUpDown, 4, 0.5f, 0, 12},
        {"Loose Change", "Walk", "1! 1 . 1  . 1! . 1  1 . 1! .  1 . 1 .", amRandom, 5, 0.45f},
        // ---- added in 0.7 ----
        {"Straight Sixteens", "Bass", "1 1 1 1  1 1 1 1  1 1 1 1  1 1 1 1", amPattern, 3, 0.9f, 0, 16},
        {"Four Up", "Runs", "1 2 3 4  1 2 3 4  1 2 3 4  1 2 3 4", amPattern, 3, 0.5f, 0, 16},
        {"Four Down", "Runs", "4 3 2 1  4 3 2 1  4 3 2 1  4 3 2 1", amPattern, 3, 0.5f, 0, 16},
        {"Three Up", "Runs", "1 2 3 1  2 3 1 2  3 1 2 3  1 2 3 2", amPattern, 3, 0.5f, 0, 16},
        {"Three Down", "Runs", "3 2 1 3  2 1 3 2  1 3 2 1  3 2 1 2", amPattern, 3, 0.5f, 0, 16},
        {"Three Up and Down", "Runs", "1 2 3 2  1 2 3 2  1 2 3 2  1 2 3 2", amPattern, 3, 0.5f, 0, 16},
        {"Classic Gate", "Chords", "1 1 1 _  1 1 1 _", amChord, 3, 0.33f, 0, 8},
        {"Dancefloor Answer", "Chords", ". . 1 .  1 1 . .  1 . . 1  . . 1 .", amChord, 3, 0.74f, 0, 16},
        {"Pairs", "Chords", "1 1 . 1  1 . 1 1  . 1 1 .  1 . 1 .", amChord, 3, 0.5f, 0, 16},
        {"Five Then Eighths", "Chords", "1 1 1 1  1 . 1 .  1 . 1 .  1 . 1 .", amChord, 3, 0.5f, 0, 16},
        {"Small Bells Falling", "Arps", "3 2 1 3  2 1 3 2", amPattern, 1, 0.31f, 0, 8},
        {"Offbeat Short", "Bass", ". . 1 .", amPattern, 3, 0.72f, 0, 4},
        {"Offbeat Double", "Bass", ". . 1 1", amPattern, 3, 0.72f, 0, 4},
        {"Drift", "Bass", ". . . 1  . . 1 _", amPattern, 3, 1.0f, 0, 8},
        {"Drift Three", "Bass", ". 1 . 1  . . 1 _", amPattern, 3, 0.95f, 0, 8},
        {"Techno Pairs", "Bass", "1 1 . 1  1 . 1 1  . 1 1 .  1 . 1 .", amPattern, 3, 0.72f, 0, 16},
        {"Techno Push", "Bass", "1 1 1 1  1 . 1 .  1 . 1 .  1 . 2 .", amPattern, 3, 0.79f, 0, 16},
        {"Trance Step", "Bass", ". . 1 1  . . 1 .", amPattern, 3, 0.77f, 0, 8},
    };
    for (int i = 0; i < (int) phrases().size(); ++i) { const Phrase& f = phrases()[(size_t) i]; p.push_back({f.name, f.group, "", amPattern, f.rate, f.gate, 0, (int) f.steps.size(), 0, i + 1}); }
    return p;
    }();
    return all;
}

// Writes every pattern parameter; only the ones np.sets() names are meant to be used.
inline void applyNamedPattern(const NamedPattern& np, float* params) {
    params[pArpOn] = 1; params[pArpMode] = (float) np.mode; params[pArpRate] = (float) np.rate;
    params[pArpGate] = np.gate; params[pArpSwing] = np.swing; params[pArpOct] = 1; params[pArpLen] = (float) std::min(np.length, kArpSteps); params[pArpRise] = (float) np.rise; params[pPhrase] = (float) np.phrase;
    int step = 0;
    for (const char* c = np.grid; *c && step < kArpSteps; ++c) {
        if (*c == ' ') continue;
        const bool accent = c[1] == '!';
        params[stepParam(step, tNote)] = *c >= '1' && *c <= '8' ? (float) (*c - '0') : 0.0f;
        params[stepParam(step, tTie)] = *c == '_' ? 1.0f : 0.0f;
        params[stepParam(step, tAccent)] = accent ? 1.0f : 0.0f;
        if (accent) ++c;
        ++step;
    }
    for (; step < kArpSteps; ++step) for (int k = 0; k < kStepParamCount; ++k) params[stepParam(step, k)] = 0;
}

inline int findPattern(const std::string& name) {
    const auto& all = namedPatterns();
    for (int i = 0; i < (int) all.size(); ++i) if (name == all[(size_t) i].name) return i;
    return -1;
}

// The named pattern these parameter values amount to, or -1 once anything has been edited.
inline int matchPattern(const float* params) {
    std::vector<float> want((size_t) kNumParams);
    const auto& all = namedPatterns();
    for (int i = 0; i < (int) all.size(); ++i) {
        if ((int) params[pPhrase] != all[(size_t) i].phrase) continue;
        applyNamedPattern(all[(size_t) i], want.data());
        bool same = true;
        for (int id = pArpMode; id < pPatternEnd && same; ++id)
            if (all[(size_t) i].sets(id)) same = std::abs(params[id] - want[(size_t) id]) < 0.002f;
        if (same) return i;
    }
    return -1;
}

} // namespace tenet
