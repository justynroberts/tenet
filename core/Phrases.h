// Fixed sequences: patterns that need more than the 16-step grid can hold. Up to 64 steps, with octaves, stacked keys,
// chords, slides, scale steps, notes in a fixed key and a velocity for every step.
//
// One token per step:
//   .  silence      _  hold the note before      ~  before a note: slide into it from the note before
//   1 to 4  held keys, together if there are several (13)      *  every held key      r  the root of the key, whatever is held
//   +2 -1  steps up or down the sequence's scale      oabcdef  octaves, a = two down, c = as held, f = three up (obc plays two)
//   @112  velocity, 96 if it is left out
#pragma once
#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

namespace tenet {

enum KeyOrder { koLow, koHigh, koPlayed };                                     // which held key counts as 1
enum StepScale { skSemitones, skChord, skMajor, skMinor, skHarmonicMinor };    // what a step up or down means
enum PhraseKind { pkSilent, pkHold, pkNote };
constexpr int kMaxPhraseSteps = 64;
constexpr int kMaxPhrases = 511; // the range of the parameter, with room to add

struct PhraseStep { PhraseKind kind = pkSilent; bool slide = false, chord = false, fixedRoot = false; uint8_t keys = 0, octaves = 4; int shift = 0, velocity = 96; };

struct Phrase {
    const char* name; const char* group;
    int rate; float gate;
    KeyOrder order; StepScale scale;
    int root;        // MIDI note of the key it was written in
    int humanise;    // random velocity, plus or minus
    const char* grid;
    std::vector<PhraseStep> steps = {};
    bool usesKey() const { if (scale >= skMajor) return true; for (const auto& s : steps) if (s.fixedRoot) return true; return false; }
};

// False if any token cannot be read.
inline bool parsePhrase(const char* grid, std::vector<PhraseStep>& out) {
    out.clear();
    for (const char* c = grid; *c;) {
        if (*c == ' ') { ++c; continue; }
        PhraseStep s;
        if (*c == '.') ++c;
        else if (*c == '_') { s.kind = pkHold; ++c; }
        else {
            s.kind = pkNote;
            if (*c == '~') { s.slide = true; ++c; }
            if (*c == '*') { s.chord = true; ++c; }
            else if (*c == 'r') { s.fixedRoot = true; ++c; }
            else while (*c >= '1' && *c <= '4') s.keys = (uint8_t) (s.keys | (1 << (*c++ - '1')));
            if (!s.chord && !s.fixedRoot && s.keys == 0) return false;
            auto number = [&] { int v = 0; while (*c >= '0' && *c <= '9') v = v * 10 + (*c++ - '0'); return v; };
            if (*c == '+' || *c == '-') { const int sign = *c++ == '-' ? -1 : 1; s.shift = sign * number(); }
            if (*c == 'o') { ++c; s.octaves = 0; while (*c >= 'a' && *c <= 'f') s.octaves = (uint8_t) (s.octaves | (1 << (*c++ - 'a'))); if (s.octaves == 0) return false; }
            if (*c == '@') { ++c; s.velocity = number(); if (s.velocity < 1 || s.velocity > 127) return false; }
        }
        if (*c != ' ' && *c != 0) return false;
        out.push_back(s);
    }
    return !out.empty() && (int) out.size() <= kMaxPhraseSteps;
}

// Projects store a sequence by its place in this list, so add to the end only.
inline const std::vector<Phrase>& phrases() {
    static const std::vector<Phrase> all = [] {
        std::vector<Phrase> p = {
            {"Riff Climb", "Runs", 3, 0.9f, koLow, skSemitones, 57, 0, "1 2 3 4  2 3 4 1od  3 4 1od 2od  4 1od 2od 3od"},
            {"Riff Descent", "Runs", 3, 0.9f, koLow, skSemitones, 57, 0, "4od 3od 2od 1od  3od 2od 1od 4  2od 1od 4 3  1od 4 3 2"},
            {"Riff There and Back", "Runs", 3, 0.9f, koLow, skSemitones, 57, 0, "1 2 3 4  2 3 4 1od  3 4 1od 2od  4 1od 2od 3od  3od 2od 1od 4  2od 1od 4 3  1od 4 3 2  4 3 2 1"},
            {"Riff Long Way Round", "Runs", 3, 0.9f, koLow, skSemitones, 57, 0, "1 2 3 4  2 3 4 1od  3 4 1od 2od  4 1od 2od 3od  1od 2od 3od 4od  2od 3od 4od 1oe  3od 4od 1oe 2oe  4od 1oe 2oe 3oe  4oe 3oe 2oe 1oe  3oe 2oe 1oe 4od  2oe 1oe 4od 3od  1oe 4od 3od 2od  4od 3od 2od 1od  3od 2od 1od 4  2od 1od 4 3  1od 4 3 2"},
            {"Broken Thirds Climb", "Runs", 3, 0.9f, koLow, skSemitones, 57, 0, "1 2 3 2  3 1od 3 1od  2od 1od 2od 3od  2od 3od 1oe 3od  1oe 2oe 1oe 2oe  3oe 2oe 3oe 1of  3oe 1of 2of 1of  2of 3of 2of 3of"},
            {"Broken Thirds Return", "Runs", 3, 0.9f, koLow, skSemitones, 57, 0, "1 2 3 2  3 1od 3 1od  2od 1od 2od 3od  2od 3od 1oe 3od  1oe 2oe 3oe 2oe  1oe 2oe 1oe 3od  1oe 3od 2od 3od  2od 1od 2od 1od"},
            {"Broken Thirds Long Way", "Runs", 3, 0.9f, koLow, skSemitones, 57, 0, "1 2 3 2  3 1od 3 1od  2od 1od 2od 3od  2od 3od 1oe 3od  1oe 2oe 1oe 2oe  3oe 2oe 3oe 1of  3oe 1of 2of 1of  2of 3of 2of 3of  3of 2of 1of 2of  1of 3oe 1of 3oe  2oe 3oe 2oe 1oe  2oe 1oe 3od 1oe  3od 2od 3od 2od  1od 2od 1od 3  1od 3 2 3  2 1 2 1"},
            {"Thunder Pedal", "Runs", 3, 0.78f, koLow, skSemitones, 57, 0, "2 3ob 1 3ob  2 3ob 1 3ob"},
            {"Classic Gate Wide", "Chords", 3, 0.33f, koLow, skSemitones, 57, 0, "*obc *obc *obc _  *obc *obc *obc _"},
            {"Classic Gate Full", "Chords", 3, 0.95f, koLow, skSemitones, 57, 0, "*obc *obc *obc _  *obc *obc *obc _"},
            {"Dancefloor Push", "Chords", 3, 0.74f, koLow, skSemitones, 57, 0, "* . . *obc  . . * .  . *obc . .  * . *obc ."},
            {"Dancefloor Push Wide", "Chords", 3, 0.74f, koLow, skSemitones, 57, 0, "*oabc . . *oabc  . . *oabc .  . *oabc . .  *oabc . *oabc ."},
            {"Dancefloor Push Held", "Chords", 3, 0.52f, koLow, skSemitones, 57, 0, "*oabc _ _ *oabc  _ _ *oabc _  _ *oabc _ _  *oabc _ *oabc _"},
            {"Dancefloor Answer Wide", "Chords", 3, 0.74f, koLow, skSemitones, 57, 0, ". . *obc .  * * 1obc .  * . 1obc *  . . *obc ."},
            {"Pairs and Bass", "Chords", 3, 0.5f, koLow, skSemitones, 57, 0, "*obc *obc 1ob *obc  *obc . *obc *obc  . *obc *obc .  *obc . *obc ."},
            {"Pairs Three Deep", "Chords", 3, 0.5f, koLow, skSemitones, 57, 0, "*oabc *obc 1oab *obc  *oabc . *oabc *obc  . *obc *oabc .  *oabc . *oabc ."},
            {"Five Then Eighths Deep", "Chords", 3, 0.5f, koLow, skSemitones, 57, 0, "*obc * *oabc *  *obc . *oabc .  *obc . *oabc .  *obc . *oabc ."},
            {"Pumped Eighths", "Chords", 3, 0.8f, koLow, skSemitones, 57, 0, "*@112 . *oabc .  * . *oabc .  *@112 . *oabc .  * . *oabc ."},
            {"Pumped Eighths Wide", "Chords", 3, 0.8f, koLow, skSemitones, 57, 0, "*oabc@112 . *oabc .  *oabc . *oabc .  *oabc@112 . *oabc .  *oabc . *oabc ."},
            {"Pumped Eighths Held", "Chords", 3, 0.8f, koLow, skSemitones, 57, 0, "*oabc@112 _ *oabc _  *oabc _ *oabc _  *oabc@112 _ *oabc _  *oabc _ *oabc _"},
            {"Iron Arp", "Arps", 3, 0.5f, koHigh, skSemitones, 57, 0, "3ob 2 1 3ob  2 1 3ob 2  1 3ob 1 3ob  2 1 3ob 2"},
            {"Low Anchor", "Arps", 3, 0.58f, koLow, skSemitones, 57, 0, "1ob . 3 1ob  1 2 1ob 3"},
            {"Low Anchor Turn", "Arps", 3, 0.58f, koLow, skSemitones, 57, 0, "1ob 3 2 1ob  1 1ob 2 3"},
            {"Two Key Answer", "Arps", 3, 0.58f, koLow, skSemitones, 57, 0, "1 _ 1ob .  1ob . 1 _  2 _ 1ob .  1 _ 1ob 1+1"},
            {"Two Key Weave", "Arps", 3, 0.58f, koLow, skSemitones, 57, 0, "2 1ob 1 3  1ob 1 3 1  2 1ob 1 3  1ob 1 3 1ob"},
            {"Mirage", "Arps", 3, 0.56f, koLow, skSemitones, 57, 0, "1 2 * 2"},
            {"Opening Titles", "Arps", 3, 0.5f, koLow, skSemitones, 57, 0, "1ob 2 3 1ob  3 2 3 4  1ob 4 3 1ob  1 2 1ob 3"},
            {"Pedal Thirty-Two", "Arps", 3, 0.61f, koLow, skSemitones, 57, 0, "1 1ob 2 1ob  3 1ob 1 1ob  2 1ob 3 1ob  1 1ob 2 1ob  3 1ob 1 1ob  2 1ob 3 1ob  1 1ob 2 1ob  3 1ob 3 2"},
            {"Signal", "Arps", 3, 0.9f, koLow, skSemitones, 57, 0, "1ob _ 2 _  1ob 2 _ 1ob  2 _ 1ob 2  _ 1ob 2 _"},
            {"Signal Three Deep", "Arps", 3, 0.8f, koLow, skSemitones, 57, 0, "1oa 1ob 2 1oa  1ob 2 1oa 1ob  2 1oa 1ob 2  1oa 1ob 2 1ob"},
            {"One Fine Day", "Arps", 3, 0.61f, koLow, skSemitones, 57, 0, "2 1oa 1ob 3  1oa 1ob 3 1ob  2 1oa 1ob 3  1ob 1oa 3 1ob"},
            {"Deep Stagger", "Arps", 3, 0.53f, koLow, skSemitones, 57, 0, "3 1oa 2 1oa  2 1oa 1ob 3  1oa 1ob 2 1oa  2 1oa 1ob 1oa"},
            {"Loose Wire", "Arps", 3, 0.95f, koLow, skSemitones, 57, 0, "1ob@112 2@80 1ob@64 4ob  2@80 _ 3ob@127 1ob  _ 2@80 1ob _  2@112 1ob 3@80 1ob@112"},
            {"Stage Two", "Arps", 3, 0.65f, koLow, skSemitones, 57, 0, "13ob . 12ob .  1ob 2 1ob 3  1ob 2 1ob .  1ob 2 1ob 2"},
            {"Stage Two Deep", "Arps", 3, 0.66f, koLow, skSemitones, 57, 0, "3 1ob 2 1oa  1ob 2 1oa 3  1ob 2 1oa 1ob  2 2 1oa 2"},
            {"Piano Eighths", "Arps", 1, 0.82f, koLow, skMinor, 57, 0, "1ob 1 2 3  1ob 1 2 3+1"},
            {"Daylight", "Arps", 3, 0.7f, koHigh, skMinor, 69, 0, ". r+4 . .  r+6 . r+4 .  1 . . 1  . . r+6 ."},
            {"Daylight Deep", "Arps", 3, 0.7f, koLow, skMinor, 69, 0, "1ob r+4 1oa 1ob  r+6 1oa r+4 1ob  2 1oa 1ob 2  1oa 1ob r+6 1oa"},
            {"Dust Trail", "Arps", 3, 0.8f, koLow, skSemitones, 57, 0, "1@64 3 2 1  1ob . 3 ."},
            {"Minor Steps One", "Scales", 3, 0.8f, koLow, skMinor, 57, 0, ". 2+2 2+3@100 .  2+5 2+4 . 2@97  2+2@97 . 2@97 2+2@97  . 2+1@92 . 2@100"},
            {"Minor Steps One with Bass", "Scales", 3, 0.7f, koLow, skMinor, 57, 0, "1ob@92 2+2 2+3@100 1ob  2+5 2+4 1ob@97 2@97  2+2@97 1ob@97 2@97 2+2@97  1ob@95 2+1@92 1ob@92 2@100"},
            {"Minor Steps Two", "Scales", 3, 0.74f, koLow, skMinor, 57, 0, "1 . 2+5@97 .  2+5 1@94 . 2+4  . 1 2+5 .  2+7 . 1 2+4"},
            {"Minor Steps Two with Bass", "Scales", 3, 0.74f, koLow, skMinor, 57, 0, "1ob 1ob 2+5@97 1ob  2+5 1ob@94 1ob 2+4  1ob@100 1ob 2+5 1ob  2+7 1ob@94 1ob 2+4"},
            {"Minor Steps Three", "Scales", 3, 0.74f, koLow, skMinor, 57, 0, ". 1 2+2 .  2+6 . 2+5 1  . 2 . 1  2+5 . 1 2"},
            {"Minor Steps Three with Bass", "Scales", 3, 0.74f, koLow, skMinor, 57, 0, "1ob 1 2+2 1ob  2+6 1ob 2+5 1  1ob 2 1ob 1  2+5 1ob 1 2"},
            {"Minor Call", "Scales", 3, 0.9f, koLow, skMinor, 45, 0, "r+5 . . .  r+3 . r+4 .  . . r .  r+3 . r+4 ."},
            {"Minor Call Long", "Scales", 3, 0.9f, koLow, skSemitones, 45, 0, "r-2 . r .  r+3 . . .  r . r+5 .  r+3 . . .  r-2 . r .  r+3 . r .  . . r-2 .  r . . ."},
            {"Octave Pulse", "Scales", 3, 0.63f, koLow, skSemitones, 57, 0, "1 _ _ .  1 . 1 _  1od . 1od _  1 . 1+1od ."},
            {"Minor Steps Four", "Scales", 3, 0.74f, koLow, skMinor, 57, 0, "1 . 1+2 .  1 . 2+3 .  . . 2+4 .  2+2 . . ."},
            {"Shifting Sands", "Scales", 3, 0.73f, koLow, skMinor, 57, 0, "3+1@81 . 3+2@91 2@102  . 2-2@91 . 3+1@95  . . 3+2@105 .  2@91 . 2-2@95 .  3+1 3+2 . 2-2@92  . 2-2@98 2 2-2  3+1@91 . 3+2@93 2-2@78  . 2@97 . 2-2@102"},
            {"Shifting Sands with Bass", "Scales", 3, 0.73f, koLow, skMinor, 57, 0, "3+1@81 1ob@93 3+2@91 2@102  1ob@78 2-2@91 1ob@78 3+1@95  1ob@68 1ob@83 3+2@105 1ob@106  2@91 1ob@106 2-2@95 1ob@83  3+1 3+2 1ob@103 2-2@92  1ob@101 2-2@98 2 2-2  3+1@91 1ob@91 3+2@93 2-2@78  1ob@98 2@97 1ob@94 2-2@102"},
            {"Twelve Turn", "Scales", 3, 0.69f, koLow, skMinor, 57, 0, "r+4 r+5 r+4@82 r+2  r 1@108 r+4 r+5@107  r+4 r+2@101 r 1@83"},
            {"Long Thread", "Scales", 3, 0.81f, koLow, skMinor, 48, 0, "r+2@63 . r+4@82 .  . r@78 . r-2@77  r-1@83 . r+5@66 .  . r@83 . r+4@83  . . r+5@62 .  r@62 . r-1@81 .  r+5@80 r+2@59 . r-2@82  . r-2@82 r@68 r-1@83"},
            {"Picked Strings", "Scales", 3, 0.9f, koLow, skMinor, 57, 0, "1@93 . 2@81 .  1@94 . 2@115 .  1@80 . 2-1@98 .  2 . 3+2@107 ."},
            {"Picked Eighths", "Scales", 1, 0.5f, koLow, skMinor, 45, 0, "1@68 2od@83 r+4@77 1@56  r 2od@72 1@63 1od@86  2od@87 1@58 r+4@81 2od@73  1@59 r+4@81 _ 1@77"},
            {"Long Road", "Scales", 3, 0.9f, koLow, skMinor, 48, 0, "r+2@92 . r+4@99 .  1@92 . 1@92 .  r@78 . r+5@77 .  1@81 . . r+4@89  r@97 . r+5@83 .  r@92 . 1@98 .  r+5@93 . 1@93 .  . r-2@91 1@82 ."},
            {"Long Road with Bass", "Scales", 3, 0.9f, koLow, skMinor, 48, 0, "r+2@92 1ob@63 r+4@95 1ob@52  1@77 1ob@49 1@73 1ob@57  r@93 1ob@54 r+5@91 1ob@49  1@78 1ob@59 1ob@71 r+4@99  r@91 1ob@53 r+5@83 1ob@48  r@91 1ob@51 1@87 1ob@50  r+5@93 1ob@45 1@69 1ob@51  1ob@63 r-2@98 1@86 1ob@58"},
            {"Small Bells", "Arps", 1, 0.31f, koLow, skSemitones, 57, 0, "3 1 2 1@80  3 1 2 1@80"},
            {"Soft Bells Rising", "Arps", 1, 0.77f, koLow, skSemitones, 57, 0, "1ob 1 2 3  1ob 1 2 1od"},
            {"Soft Bells Leaping", "Arps", 1, 0.66f, koLow, skSemitones, 57, 0, "1ob 1od 1 2  1ob 1od 1 3"},
            {"Acid Switch", "Bass", 3, 0.72f, koLow, skSemitones, 57, 0, "1ob . 1ob .  . 1ob ~1 .  1 1ob . 1  . 1ob ~1+1 ."},
            {"Acid Slide", "Bass", 3, 0.66f, koLow, skSemitones, 57, 0, "1ob . . 1ob  . . 1 ~1+7ob  . 1ob ~2ob .  1ob _ 1 ~2ob"},
            {"Acid Liquid", "Bass", 3, 0.58f, koLow, skSemitones, 57, 0, "1 1ob 1 ~1od  1ob 1 ~2 ~1  1ob ~1 1 ~2  1ob _ 1ob 2"},
            {"Acid Ladder", "Bass", 3, 0.58f, koLow, skSemitones, 57, 0, "1 1od ~1 1ob  2 ~1 1ob ~1  1 ~2 1ob 1  1ob 2 1+1 1ob"},
            {"Octave Hop", "Bass", 3, 0.64f, koLow, skSemitones, 57, 0, "1 _ 1od 1od"},
            {"Octave Gallop", "Bass", 3, 0.72f, koLow, skSemitones, 57, 0, "1 1 1od 1od"},
            {"Octave Halves", "Bass", 3, 0.72f, koLow, skSemitones, 57, 0, "1 _ 1od _"},
            {"Techno Thirty-Two", "Bass", 3, 0.72f, koLow, skSemitones, 57, 0, ". . 1 .  . . 1 .  . . 1 .  . . 1 .  . . 1 .  . . 1 .  . . 1 .  . 1 . 1"},
            {"Burst", "Bass", 3, 0.65f, koLow, skSemitones, 57, 10, "1@112 1 1 1@80  1 1 1@112 1  . . . .  . . . ."},
            {"Neon City", "Bass", 3, 0.7f, koLow, skSemitones, 57, 15, "1 1 . 1  1 . 1 1  1 1 . 1  1 . 1 1"},
            {"House Roll", "Bass", 3, 0.9f, koLow, skSemitones, 57, 15, "1 . . 1  . . 1 .  . 1 . .  1 . 1 1  1 . . 1  . . 1 .  . 1 . .  1 . 1 ."},
            {"Eighties Eighths", "Bass", 1, 0.68f, koLow, skSemitones, 57, 23, "1 1 1 1  1 1 1 1"},
            {"Dancefloor Bass", "Bass", 3, 0.9f, koLow, skSemitones, 57, 21, "1 _ . .  1 _ . 1  _ 1 2 .  1 . 1@112 ."},
            {"Triple Cross", "Bass", 3, 0.74f, koLow, skSemitones, 57, 0, "1@93 . . 1@110  . . 1@88 .  . 1@111 . .  1 . . 1@113  . . 1 .  . 1@108 . .  1 . . 1@98  . . 1@111 ."},
            {"Trance Octaves", "Bass", 3, 0.67f, koLow, skSemitones, 57, 0, ". 1od 1 1od  . 1 1od 1"},
            {"Trance Drive", "Bass", 3, 0.5f, koPlayed, skSemitones, 57, 0, "2od _ 1od 1od  1 _ 1od 1  1od _ 1od 1od  1 _ 1od 1"},
            {"Night Shift", "Bass", 3, 0.9f, koLow, skSemitones, 57, 0, "1 _ 1@111 1od  _ . 1@112 _  . 1 _ .  1@110 . 1od ."},
            {"Night Shift Loose", "Bass", 3, 0.9f, koLow, skSemitones, 57, 0, "1@78 . 1@100 .  1@79 . 1od@95 1@107  . 1 1@95 .  . 1 . 1od@107"},
            {"Night Shift Offset", "Bass", 3, 0.9f, koLow, skSemitones, 57, 0, ". 1@100 . 1@108  . . 1@88 1od  . 1 . 1  . . 1od@80 ."},
            {"Triplet Octaves", "Bass", 4, 0.66f, koLow, skSemitones, 57, 10, "1 . 1  1od . 1od  1 . 1  1od 1 1od"},
            {"Triplet Pump", "Bass", 4, 0.66f, koLow, skSemitones, 57, 0, "1 1 1  1od 1 1od"},
            {"Triplet Lift", "Bass", 4, 0.62f, koLow, skSemitones, 57, 8, "1 1 1od  1 1 1od"},
            {"Eighths with a Turn", "Bass", 3, 0.93f, koPlayed, skSemitones, 57, 0, "1 . 1 .  1 . 1 .  1 . 1 .  2 . 1 ."},
            {"Octave Skip", "Bass", 3, 0.81f, koLow, skSemitones, 57, 0, "1 . 1 .  1od _ . 1  . . 1 .  1od _ 1 ."},
            {"Octave Strut", "Bass", 3, 0.84f, koLow, skSemitones, 57, 0, "1 . 1 1  1od . 1 .  1od . 1 .  1od . 1 ."},
            {"Octave Runaway", "Bass", 3, 0.76f, koLow, skSemitones, 57, 0, "1 . 1od .  1 1od . 1  1od . 1 1od  . 1 1od .  1 1od 1oe 1  1od 1oe 1 1od  1oe 1 1od 1oe  1 1od 1oe 1od"},
            {"Scale Weave", "Scales", 3, 0.46f, koLow, skMinor, 57, 0, "1ob . 1+2 .  1+4 . 1+3 1  . 1+2 . 1ob  1+3 . . 1+4"},
            {"Scale Skip", "Scales", 3, 0.66f, koLow, skMinor, 57, 0, "1 _ 1ob 1+2  1ob 1ob 1+4 _"},
            {"Scale Gaps", "Scales", 3, 0.71f, koLow, skMinor, 57, 0, ". 1 . 1+2  . 1+4 . .  1 1+2 . .  1 1+2 . 1+3"},
            {"Scale and Bass", "Scales", 3, 1.0f, koLow, skMinor, 57, 0, "1ob 2 . 1ob  1+6 . 1ob 2  . 1ob 2+5 .  1ob 2+4 . 1"},
            {"Overtones One", "Riffs", 3, 0.67f, koLow, skSemitones, 57, 0, "1 _ 1 2  1ob 1ob 1+7 _"},
            {"Overtones Two", "Riffs", 3, 0.67f, koLow, skSemitones, 57, 0, "1ob 2 1+7 2+5  1ob 1+7 2+5 1"},
            {"Overtones Three", "Riffs", 3, 0.71f, koLow, skSemitones, 57, 0, "1ob 2 1+7 2+7  1 1ob 2 1+7"},
            {"Overtones Four", "Riffs", 3, 0.66f, koLow, skSemitones, 57, 0, "1 1ob 2 1+7  1ob 2 1ob 1ob"},
            {"Any Note Minor", "Scales", 3, 0.9f, koPlayed, skHarmonicMinor, 57, 9, "1+5 2ob 2ob 1+3  2ob 2ob 1+4 2ob  2ob 1+2 2ob 2ob  1+4 2ob 1+2 2ob"},
            {"Any Note Minor Held", "Scales", 3, 0.9f, koPlayed, skHarmonicMinor, 57, 0, "1+5 _ 2ob 1+3  _ 2 1+4 _  2 1+2 _ 2  1+4 2ob 1+2 2ob"},
            {"Any Note Major", "Scales", 3, 0.9f, koPlayed, skMajor, 48, 9, "1+7 2ob 2ob 1+2  2ob 2ob 1+4 2ob  2ob 1+2 2ob 2ob  1+4 2ob 1+2 2ob"},
            {"Any Note Major Held", "Scales", 3, 0.9f, koPlayed, skMajor, 48, 9, "1+7 _ 2ob 1+2  _ 2ob 1+4 _  2ob 1+2 _ 2ob  1+4 2ob 1+2 2ob"},
            {"Chord Line", "Scales", 3, 0.9f, koLow, skChord, 57, 0, "1+1 1ob 1+2 1ob  1+4 1ob 1ob 1+2  1ob 1ob 1+1 1ob  1+6 1ob 1ob 1ob"},
            {"Chord Line Four Keys", "Runs", 3, 0.9f, koLow, skSemitones, 57, 0, "2 1ob 3 1ob  4 1ob 1ob 3  1ob 1ob 2 1ob  4 1ob 1ob 1ob"},
            {"Falling over Bass", "Runs", 3, 0.9f, koHigh, skSemitones, 57, 0, "1 3ob 3ob 2  3ob 3ob 1 3ob  3ob 2 3ob 3ob  1 3ob 2 3ob"},
            {"Falling over Deep Bass", "Runs", 3, 0.9f, koHigh, skSemitones, 57, 0, "1 3oa 3ob 2  3oa 3ob 1 3oa  3ob 2 3oa 3ob  1 3ob 2 3oa"},
            {"Chord Ladder", "Scales", 3, 0.9f, koLow, skChord, 57, 0, "1 1ob 1+1 1ob  1+2 1ob 1+3 1ob  1+4 1ob 1+5 1ob  1+6 1ob 1+7 1ob"},
            {"Minor Ladder", "Scales", 3, 0.9f, koLow, skMinor, 57, 0, "1 1ob 1+1 1ob  1+2 1ob 1+3 1ob  1+4 1ob 1+5 1ob  1+6 1ob 1+7 1ob"},
            {"Major Ladder", "Scales", 3, 0.9f, koLow, skMajor, 57, 0, "1 1ob 1+1 1ob  1+2 1ob 1+3 1ob  1+4 1ob 1+5 1ob  1+6 1ob 1+7 1ob"},
        };
        for (auto& x : p) if (!parsePhrase(x.grid, x.steps)) x.steps.clear(); // a test looks for these
        return p;
    }();
    return all;
}

// A note moved by scale steps. key is the scale's root as a pitch class.
inline int scaleShift(int note, int steps, StepScale scale, int key) {
    if (steps == 0 || scale < skMajor) return note + steps;
    static const int maj[7] = {0, 2, 4, 5, 7, 9, 11}, min[7] = {0, 2, 3, 5, 7, 8, 10}, harm[7] = {0, 2, 3, 5, 7, 8, 11};
    const int* deg = scale == skMajor ? maj : scale == skMinor ? min : harm;
    const int rel = ((note - key) % 12 + 12) % 12, base = note - rel;
    int d = 6; while (d > 0 && deg[d] > rel) --d; // a note outside the scale counts from the one below it
    d += steps;
    const int oct = (d >= 0 ? d : d - 6) / 7;
    return base + 12 * oct + deg[d - 7 * oct];
}

// ---- how high a pattern may go ----
// The rungs past the top of a chord carry on an octave up, so a high rung over one or two keys used to land octaves above the hand.
// span: semitones above the lowest held note, 0 for no limit. octaveUp: how far the sound itself plays above its keys.
// The notes you hold are never moved, so the limit is at least the highest of them.
constexpr int kTopNote = 84; // C6
inline int patternTop(int lowest, int highest, int span, int octaveUp) { return span <= 0 ? 127 : std::max(highest, std::min(lowest + span, kTopNote - 12 * octaveUp)); }
inline int foldUnder(int note, int top) { while (note > top) note -= 12; return note; } // down by octaves, so it stays in the chord

// ---- the key a sequence plays in ----
constexpr int kKeyFromChord = 13; // after "As written" and the twelve names
struct ChordKey { int root; int third; }; // pitch class; 3 minor, 4 major, 0 when the chord does not say
inline ChordKey chordKey(const int* low, int n) {
    bool pc[12] = {}; for (int i = 0; i < n; ++i) pc[((low[i] % 12) + 12) % 12] = true;
    const int bottom = ((low[0] % 12) + 12) % 12;
    int best = bottom, bestScore = -1;
    for (int r = 0; r < 12; ++r) {
        if (!pc[r]) continue;
        const int score = (pc[(r + 7) % 12] ? 3 : 0) + (pc[(r + 3) % 12] || pc[(r + 4) % 12] ? 2 : 0) + (r == bottom ? 1 : 0);
        if (score > bestScore) { best = r; bestScore = score; }
    }
    const bool minor = pc[(best + 3) % 12], major = pc[(best + 4) % 12];
    return {best, minor == major ? 0 : minor ? 3 : 4};
}

// The notes one step plays, written to out. Shared by the engine and the picture of the pattern, so they cannot disagree.
// low: the held notes from the bottom up. played: the same notes in the order they were pressed.
// key: 0 plays it in the key it was written in, 1 to 12 moves that key to C, C# and so on, 13 takes the key from the held chord.
// lift: chord tones to climb. top: the highest note allowed, from patternTop.
inline int phraseNotes(const Phrase& ph, const PhraseStep& s, const int* low, const int* played, int n, int key, int lift, int* out, int maxOut, int top = 127) {
    if (s.kind != pkNote || n < 1) return 0;
    int root = ph.root;
    StepScale scale = ph.scale;
    const bool follow = key == kKeyFromChord;
    if (follow) {
        const ChordKey c = chordKey(low, n);
        key = c.root + 1;
        if (scale != skChord && c.third == 4) scale = skMajor;
        else if (scale == skSemitones || (scale == skMajor && c.third == 3)) scale = skMinor;
    }
    if (key > 0) root += ((key - 1 - root) % 12 + 18) % 12 - 6; // the nearest note of that name
    int count = 0;
    auto put = [&](int note) {
        for (int o = 0; o < 6; ++o) {
            if (!(s.octaves & (1 << o))) continue;
            int v = note + 12 * (o - 2);
            v = foldUnder(v, std::min(top, 127));
            while (v < 0) v += 12;
            bool have = false; for (int i = 0; i < count; ++i) have = have || out[i] == v;
            if (!have && count < maxOut) out[count++] = v;
        }
    };
    auto onLadder = [&](const int* src, int i) { const int oct = (i >= 0 ? i : i - n + 1) / n; return src[i - n * oct] + 12 * oct; }; // past the top of the chord: an octave up
    auto shifted = [&](int note) {
        if (!follow || ph.scale != skSemitones || s.shift == 0) return scaleShift(note, s.shift, scale, root % 12);
        const int v = note + s.shift; // written in semitones: a note outside the scale moves up to the next one inside it
        static const int maj[12] = {0, 1, 0, 1, 0, 0, 1, 0, 1, 0, 1, 0}, min[12] = {0, 1, 0, 0, 1, 0, 1, 0, 0, 1, 0, 1};
        return v + (scale == skMajor ? maj : min)[((v - root) % 12 + 12) % 12];
    };
    if (s.fixedRoot) { put(shifted(root)); return count; }
    const int walk = ph.scale == skChord ? s.shift : 0;
    auto keyNote = [&](int i) {
        const int v = ph.order == koPlayed ? onLadder(played, i + lift + walk) : onLadder(low, (ph.order == koHigh ? n - 1 - i : i) + lift + walk);
        return walk != 0 || ph.scale == skChord ? v : shifted(v);
    };
    if (s.chord) { for (int i = 0; i < n; ++i) put(ph.scale == skChord ? low[i] : shifted(low[i])); return count; }
    for (int k = 0; k < 4; ++k) if (s.keys & (1 << k)) put(keyNote(k));
    return count;
}

} // namespace tenet
