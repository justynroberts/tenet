// Live displays: wavetable ribbon, pattern grid, filter response over the output spectrum, envelope, LFO, scope.
#pragma once
#include <array>
#include "Ui.h"

namespace ui {

// The wavetable as a flat ribbon: position runs left to right, harmonics bottom to top, brightness is level.
// A marker shows the frame being played and the single cycle at that point is drawn at the right.
class RibbonView : public juce::Component {
public:
    RibbonView(TenetProcessor& p, int oscIndex) : proc(p), osc(oscIndex) { setTitle(juce::String("Osc ") + "ABC"[oscIndex] + " wavetable"); setMouseCursor(juce::MouseCursor::LeftRightResizeCursor); }

    void tick() {
        const bool swapped = syncTable();
        const float pos = proc.engine.dispVoices.load() > 0 ? proc.engine.dispPos[osc].load() : proc.raw(tenet::oscParam(osc, tenet::oPos))->load();
        const float warp = proc.raw(tenet::oscParam(osc, tenet::oWarp))->load();
        const int mode = (int) proc.raw(tenet::oscParam(osc, tenet::oWarpMode))->load();
        const bool on = proc.raw(tenet::oscParam(osc, tenet::oOn))->load() > 0.5f;
        if (swapped || std::abs(pos - shownPos) > 0.0005f || !tenet::same(warp, shownWarp) || mode != shownMode || on != shownOn) {
            shownPos = pos; shownWarp = warp; shownMode = mode; shownOn = on; repaint();
        }
    }
    void themeChanged() { cache = {}; repaint(); }
    void resized() override { cache = {}; }

    void paint(juce::Graphics& g) override {
        const auto& lk = Look::of(*this); const auto& pal = lk.pal;
        syncTable(); // a patch change since the last tick may have freed the table we were showing
        if (table == nullptr) return;
        const juce::Colour dye = lk.role(oscRole(osc));
        const auto map = mapArea(), wave = waveArea();
        if (cache.isNull()) renderMap(pal, dye);
        g.setOpacity(shownOn ? 1.0f : 0.35f);
        g.drawImage(cache, map.toFloat());
        g.setOpacity(1.0f);
        // playing frame
        const float px = (float) map.getX() + shownPos * (float) (map.getWidth() - 1);
        g.setColour(pal.text.withAlpha(shownOn ? 1.0f : 0.4f));
        g.fillRect(px - 0.75f, (float) map.getY() - 3.0f, 1.5f, (float) map.getHeight() + 6.0f);
        g.fillRect(px - 3.0f, (float) map.getY() - 3.0f, 6.0f, 3.0f);
        g.setFont(lk.font(10.5f, 0)); g.setColour(pal.muted);
        const int F = table->numFrames;
        const float fp = shownPos * (float) (F - 1);
        const juce::String frameText = juce::String(juce::roundToInt(fp) + 1) + "/" + juce::String(F);
        const juce::Rectangle<int> tag(map.getX(), map.getBottom() - 13, 8 + 7 * frameText.length(), 13);
        g.setColour(pal.bg.withAlpha(0.8f)); g.fillRect(tag);
        g.setColour(pal.text.withAlpha(shownOn ? 0.9f : 0.5f)); g.drawText(frameText, tag, juce::Justification::centred, false);
        // single cycle at the marker, warped by the engine's own function
        const int f0 = F > 1 ? juce::jmin((int) fp, F - 2) : 0;
        const float w = F > 1 ? fp - (float) f0 : 0.0f;
        const float* a = table->frame(3, f0); const float* b = F > 1 ? table->frame(3, f0 + 1) : a;
        const auto wr = wave.toFloat().reduced(0.0f, 6.0f);
        g.setColour(pal.line); g.fillRect(wr.getX(), wr.getCentreY() - 0.5f, wr.getWidth(), 1.0f);
        juce::Path line;
        for (int i = 0; i <= 96; ++i) {
            float ph = (float) i / 96.0f;
            const float level = tenet::warpLevel(shownMode, ph, shownWarp);
            ph = tenet::warpPhase(shownMode, ph, shownWarp);
            const int idx = juce::jmin((int) (ph * 2048.0f), 2047);
            const float s = level * (a[idx] + w * (b[idx] - a[idx]));
            const float x = wr.getX() + wr.getWidth() * (float) i / 96.0f, y = wr.getCentreY() - s * wr.getHeight() * 0.5f;
            if (i == 0) line.startNewSubPath(x, y); else line.lineTo(x, y);
        }
        g.setColour(dye.withAlpha(shownOn ? 1.0f : 0.4f)); g.strokePath(line, juce::PathStrokeType(1.5f));
    }

    void mouseDown(const juce::MouseEvent& e) override { proc.param(tenet::oscParam(osc, tenet::oPos))->beginChangeGesture(); mouseDrag(e); }
    void mouseDrag(const juce::MouseEvent& e) override {
        const auto map = mapArea();
        proc.param(tenet::oscParam(osc, tenet::oPos))->setValueNotifyingHost(juce::jlimit(0.0f, 1.0f, (float) (e.x - map.getX()) / (float) juce::jmax(1, map.getWidth() - 1)));
    }
    void mouseUp(const juce::MouseEvent&) override { proc.param(tenet::oscParam(osc, tenet::oPos))->endChangeGesture(); }

private:
    static constexpr int kHarm = 96; // harmonics shown, log-spaced rows
    juce::Rectangle<int> mapArea() const { return getLocalBounds().withTrimmedRight(96).reduced(0, 3); }
    juce::Rectangle<int> waveArea() const { return getLocalBounds().removeFromRight(84); }
    // Pick up the current table. The pointer is only good until control returns to the message loop.
    bool syncTable() {
        const auto* t = proc.displayTable(osc);
        if (t == table) return false;
        table = t; analyse(); cache = {};
        return true;
    }
    void analyse() { // magnitude of each harmonic in each frame, in dB
        spectra.clear();
        if (table == nullptr) return;
        const int F = table->numFrames, N = tenet::Wavetable::kFrameSize;
        spectra.assign((size_t) F * kHarm, -120.0f);
        std::vector<std::complex<double>> a((size_t) N);
        for (int f = 0; f < F; ++f) {
            const float* s = table->frame(0, f);
            for (int i = 0; i < N; ++i) a[(size_t) i] = s[i];
            tenet::fft(a, false);
            for (int h = 1; h <= kHarm; ++h) spectra[(size_t) f * kHarm + (size_t) (h - 1)] = (float) (20.0 * std::log10(std::abs(a[(size_t) h]) / (N * 0.5) + 1e-9));
        }
    }
    void renderMap(const Palette& pal, juce::Colour dye) {
        const auto map = mapArea();
        const int W = juce::jmax(1, map.getWidth()), H = juce::jmax(1, map.getHeight()), F = table->numFrames;
        cache = juce::Image(juce::Image::RGB, W, H, true);
        juce::Image::BitmapData bits(cache, juce::Image::BitmapData::writeOnly);
        for (int y = 0; y < H; ++y) {
            // rows are log-spaced: the bottom row is the fundamental, the top row harmonic 96
            const float hf = std::pow((float) kHarm, 1.0f - ((float) y + 0.5f) / (float) H);
            const int h0 = juce::jlimit(0, kHarm - 1, (int) hf - 1), h1 = juce::jmin(kHarm - 1, h0 + 1);
            const float hw = juce::jlimit(0.0f, 1.0f, hf - (float) (h0 + 1));
            for (int x = 0; x < W; ++x) {
                const float fp = (float) x / (float) juce::jmax(1, W - 1) * (float) (F - 1);
                const int f0 = F > 1 ? juce::jmin((int) fp, F - 2) : 0, f1 = F > 1 ? f0 + 1 : 0;
                const float fw = fp - (float) f0;
                auto at = [&](int f, int h) { return spectra[(size_t) f * kHarm + (size_t) h]; };
                const float d0 = at(f0, h0) + hw * (at(f0, h1) - at(f0, h0)), d1 = at(f1, h0) + hw * (at(f1, h1) - at(f1, h0));
                const float db = d0 + fw * (d1 - d0);
                const float lv = std::pow(juce::jlimit(0.0f, 1.0f, (db + 66.0f) / 60.0f), 1.6f);
                bits.setPixelColour(x, y, pal.surface.interpolatedWith(dye, lv));
            }
        }
    }
    TenetProcessor& proc; int osc;
    const tenet::Wavetable* table = nullptr;
    std::vector<float> spectra;
    juce::Image cache;
    float shownPos = -1, shownWarp = -1; int shownMode = -1; bool shownOn = true;
};

// The 16-step pattern: eight rungs of the held chord per step, with accent and tie lanes underneath.
// A fixed sequence is drawn as notes instead, and cannot be edited.
// Click a cell to place a note, click it again for a rest. Arrow keys move and change the focused step.
class StepGrid : public juce::Component {
public:
    explicit StepGrid(TenetProcessor& p) : proc(p) { setTitle("Pattern grid"); setWantsKeyboardFocus(true); }
    void tick() {
        uint32_t h = 2166136261u;
        for (int t = 0; t < tenet::kArpSteps; ++t) for (int k = 0; k < 3; ++k) h = (h ^ (uint32_t) (int) proc.raw(tenet::stepParam(t, k))->load()) * 16777619u;
        h = (h ^ (uint32_t) (int) proc.raw(tenet::pArpLen)->load()) * 16777619u;
        h = (h ^ (uint32_t) (proc.raw(tenet::pArpOn)->load() > 0.5f)) * 16777619u;
        h = (h ^ (uint32_t) (int) proc.raw(tenet::pArpMode)->load()) * 16777619u;
        h = (h ^ (uint32_t) (int) proc.raw(tenet::pPhrase)->load()) * 16777619u;
        h = (h ^ (uint32_t) (int) proc.raw(tenet::pPhraseKey)->load()) * 16777619u;
        h = (h ^ (uint32_t) (int) proc.raw(tenet::pReach)->load()) * 16777619u;
        const int step = proc.engine.dispArpStep.load();
        if (h != hash || step != shownStep) { hash = h; shownStep = step; repaint(); }
    }
    void paint(juce::Graphics& g) override {
        if (const auto* ph = proc.phrase()) { paintPhrase(g, *ph); return; }
        const auto& lk = Look::of(*this); const auto& pal = lk.pal;
        const bool on = proc.raw(tenet::pArpOn)->load() > 0.5f;
        const bool pitched = (int) proc.raw(tenet::pArpMode)->load() == tenet::amPattern;
        const int len = (int) proc.raw(tenet::pArpLen)->load();
        const float dim = on ? 1.0f : 0.45f;
        const int kRow = rowH();
        g.setFont(lk.font(11.5f, 0));
        for (int r = 0; r < tenet::kArpRungs; ++r) { g.setColour(pal.muted.withAlpha(dim)); g.drawText(juce::String(tenet::kArpRungs - r), 0, rowY(r), kGutter - 8, kRow, juce::Justification::centredRight, false); }
        g.setColour(pal.muted.withAlpha(dim));
        g.drawText("acc", 0, laneY(0), kGutter - 8, kRow, juce::Justification::centredRight, false);
        g.drawText("tie", 0, laneY(1), kGutter - 8, kRow, juce::Justification::centredRight, false);
        int prevRung = 0;
        for (int t = 0; t < tenet::kArpSteps; ++t) {
            const float x = colX(t), w = colW();
            const int rung = (int) proc.raw(tenet::stepParam(t, tenet::tNote))->load();
            const bool accent = proc.raw(tenet::stepParam(t, tenet::tAccent))->load() > 0.5f, tie = proc.raw(tenet::stepParam(t, tenet::tTie))->load() > 0.5f;
            const float a = dim * (t < len ? 1.0f : 0.3f);
            // the beat's first step sits on a lifted ground; the playing step is lifted further
            if (t % 4 == 0) { g.setColour(pal.surface); g.fillRect(x, (float) rowY(0), w - 1.0f, (float) (laneY(1) + kRow - rowY(0))); }
            if (t == shownStep && on) { g.setColour(pal.raised); g.fillRect(x, (float) rowY(0), w - 1.0f, (float) (laneY(1) + kRow - rowY(0))); g.setColour(pal.mod); g.fillRect(x, 2.0f, w - 1.0f, 3.0f); }
            g.setFont(lk.font(11.5f, t % 4 == 0 ? 2 : 0)); g.setColour((t % 4 == 0 ? pal.text : pal.muted).withAlpha(a));
            g.drawText(juce::String(t + 1), (int) x, 6, (int) w - 1, 12, juce::Justification::centred, false);
            for (int r = 0; r < tenet::kArpRungs; ++r) { g.setColour(pal.line.withAlpha(0.55f * a)); g.fillRect(x + 3.0f, (float) rowY(r) + (float) kRow - 1.0f, w - 7.0f, 1.0f); }
            const int sounding = tie ? prevRung : rung;
            if (sounding > 0) {
                const float y = (float) rowY(tenet::kArpRungs - sounding);
                const juce::Colour c = pitched ? pal.mod : pal.text;
                if (tie) { g.setColour(c.withAlpha(0.45f * a)); g.fillRect(x - 1.0f, y + 4.0f, w, (float) kRow - 9.0f); }
                else { g.setColour(c.withAlpha((accent ? 1.0f : 0.62f) * a)); g.fillRect(x + 2.0f, y + 2.0f, w - 5.0f, (float) kRow - 5.0f); }
            }
            prevRung = sounding;
            auto lane = [&](int which, bool set) {
                const float side = juce::jlimit(8.0f, 14.0f, (float) kRow * 0.3f);
                const juce::Rectangle<float> box(x + (w - 1.0f - side) * 0.5f, (float) laneY(which) + ((float) kRow - side) * 0.5f, side, side);
                g.setColour((set ? pal.text : pal.line).withAlpha(a));
                if (set) g.fillRect(box); else g.drawRect(box, 1.0f);
            };
            lane(0, accent); lane(1, tie);
            if (hasKeyboardFocus(false) && t == cursor) { g.setColour(pal.mod); g.drawRect(juce::Rectangle<float>(x, (float) rowY(0), w - 1.0f, (float) (laneY(1) + kRow - rowY(0))), 1.5f); }
        }
    }
    void mouseDown(const juce::MouseEvent& e) override { paintNote = -1; edit(e, true); }
    void mouseDrag(const juce::MouseEvent& e) override { edit(e, false); }
    bool keyPressed(const juce::KeyPress& k) override {
        if (proc.phrase() != nullptr) return false;
        const int rung = (int) proc.raw(tenet::stepParam(cursor, tenet::tNote))->load();
        if (k == juce::KeyPress::leftKey) cursor = (cursor + tenet::kArpSteps - 1) % tenet::kArpSteps;
        else if (k == juce::KeyPress::rightKey) cursor = (cursor + 1) % tenet::kArpSteps;
        else if (k == juce::KeyPress::upKey) proc.setParam(tenet::stepParam(cursor, tenet::tNote), (float) juce::jmin(tenet::kArpRungs, rung + 1));
        else if (k == juce::KeyPress::downKey) proc.setParam(tenet::stepParam(cursor, tenet::tNote), (float) juce::jmax(0, rung - 1));
        else if (k.getTextCharacter() == 'a') toggle(cursor, tenet::tAccent);
        else if (k.getTextCharacter() == 't') toggle(cursor, tenet::tTie);
        else return false;
        repaint(); return true;
    }
    void focusGained(FocusChangeType) override { repaint(); }
    void focusLost(FocusChangeType) override { repaint(); }

private:
    static constexpr int kGutter = 34, kTop = 20;
    // Every note of a fixed sequence at its pitch, as an A minor chord would play it. The notes come from the engine's own function.
    void paintPhrase(juce::Graphics& g, const tenet::Phrase& ph) {
        const auto& lk = Look::of(*this); const auto& pal = lk.pal;
        const bool on = proc.raw(tenet::pArpOn)->load() > 0.5f;
        const float dim = on ? 1.0f : 0.45f;
        const int count = (int) ph.steps.size(), perBeat = juce::jmax(2, juce::roundToInt(1.0f / tenet::arpRateBeats((int) proc.raw(tenet::pArpRate)->load())));
        const int key = (int) proc.raw(tenet::pPhraseKey)->load(), chord[4] = {57, 60, 64, 69};
        const int limit = tenet::patternTop(chord[0], chord[3], tenet::reachSemitones((int) proc.raw(tenet::pReach)->load()), 0);
        std::vector<std::array<int, 16>> notes((size_t) count); std::vector<int> n((size_t) count);
        int lo = 127, hi = 0;
        for (int t = 0; t < count; ++t) {
            n[(size_t) t] = tenet::phraseNotes(ph, ph.steps[(size_t) t], chord, chord, 4, key, 0, notes[(size_t) t].data(), 16, limit);
            for (int i = 0; i < n[(size_t) t]; ++i) { lo = juce::jmin(lo, notes[(size_t) t][(size_t) i]); hi = juce::jmax(hi, notes[(size_t) t][(size_t) i]); }
        }
        if (hi < lo) return;
        while (hi - lo < 14) { ++hi; if (hi - lo < 14) --lo; } // a few notes should not fill the height
        const float top = (float) kTop, bottom = (float) laneY(0) - 6.0f, w = (float) (getWidth() - kGutter) / (float) count, noteH = (bottom - top) / (float) (hi - lo + 1), bar = juce::jmax(4.0f, noteH - 2.0f);
        auto yOf = [&](int note) { return top + (float) (hi - note) * noteH + (noteH - bar) * 0.5f; };
        for (int t = 0; t < count; ++t) {
            const float x = (float) kGutter + w * (float) t; const bool beat = t % perBeat == 0;
            if (beat) { g.setColour(pal.surface); g.fillRect(x, top, w - 1.0f, bottom - top); }
            if (t == shownStep && on) { g.setColour(pal.raised); g.fillRect(x, top, w - 1.0f, bottom - top); g.setColour(pal.mod); g.fillRect(x, 2.0f, juce::jmax(2.0f, w - 1.0f), 3.0f); }
            if (beat || count <= 16) { g.setFont(lk.font(11.5f, beat ? 2 : 0)); g.setColour((beat ? pal.text : pal.muted).withAlpha(dim)); g.drawText(juce::String(t + 1), juce::Rectangle<float>(x + (w - 24.0f) * 0.5f, 6.0f, 24.0f, 12.0f), juce::Justification::centred, false); }
        }
        for (int c = (lo + 11) / 12 * 12; c <= hi; c += 12) { // each C, named the way Live does
            g.setColour(pal.line.withAlpha(0.8f * dim)); g.fillRect((float) kGutter, yOf(c) + bar * 0.5f, (float) (getWidth() - kGutter), 1.0f);
            g.setFont(lk.font(11.5f, 0)); g.setColour(pal.muted.withAlpha(dim)); g.drawText("C" + juce::String(c / 12 - 2), 0, (int) (yOf(c) + bar * 0.5f) - 8, kGutter - 8, 16, juce::Justification::centredRight, false);
        }
        int from = -1; // the step whose notes are still sounding
        for (int t = 0; t < count; ++t) {
            const auto& s = ph.steps[(size_t) t]; const float x = (float) kGutter + w * (float) t;
            if (s.kind == tenet::pkSilent) { from = -1; continue; }
            if (s.kind == tenet::pkHold) { if (from >= 0) for (int i = 0; i < n[(size_t) from]; ++i) { g.setColour(pal.mod.withAlpha(0.4f * dim)); g.fillRect(x - 2.0f, yOf(notes[(size_t) from][(size_t) i]), w, bar); } continue; }
            if (s.slide && from >= 0 && n[(size_t) from] > 0 && n[(size_t) t] > 0) {
                g.setColour(pal.text.withAlpha(0.8f * dim)); g.drawLine(x - w * 0.35f, yOf(notes[(size_t) from][0]) + bar * 0.5f, x + 3.0f, yOf(notes[(size_t) t][0]) + bar * 0.5f, 1.5f);
            }
            const float loud = juce::jmap((float) juce::jlimit(45, 115, s.velocity), 45.0f, 115.0f, 0.4f, 1.0f);
            for (int i = 0; i < n[(size_t) t]; ++i) { g.setColour(pal.mod.withAlpha(loud * dim)); g.fillRect(x + 1.0f, yOf(notes[(size_t) t][(size_t) i]), juce::jmax(2.0f, w - 3.0f), bar); }
            from = t;
        }
        g.setFont(lk.font(11.5f, 0)); g.setColour(pal.muted.withAlpha(dim));
        g.drawText("Fixed steps, drawn for an A minor chord. Press New pattern to go back to a grid you can edit.", kGutter, laneY(0), getWidth() - kGutter, rowH(), juce::Justification::centredLeft, false);
    }
    int rowH() const { return juce::jmax(8, (getHeight() - kTop - 5) / (tenet::kArpRungs + 2)); }
    float colW() const { return (float) (getWidth() - kGutter) / (float) tenet::kArpSteps; }
    float colX(int t) const { return (float) kGutter + colW() * (float) t; }
    int rowY(int r) const { return kTop + r * rowH(); }
    int laneY(int which) const { return kTop + tenet::kArpRungs * rowH() + 5 + which * rowH(); }
    void toggle(int step, int which) { proc.setParam(tenet::stepParam(step, which), proc.raw(tenet::stepParam(step, which))->load() > 0.5f ? 0.0f : 1.0f); }
    void edit(const juce::MouseEvent& e, bool first) {
        if (e.x < kGutter || proc.phrase() != nullptr) return;
        const int t = juce::jlimit(0, tenet::kArpSteps - 1, (int) ((float) (e.x - kGutter) / colW()));
        cursor = t;
        if (e.y >= laneY(0)) { if (first) toggle(t, e.y >= laneY(1) ? tenet::tTie : tenet::tAccent); return; }
        const int r = juce::jlimit(0, tenet::kArpRungs - 1, (e.y - kTop) / rowH()), rung = tenet::kArpRungs - r;
        const int cur = (int) proc.raw(tenet::stepParam(t, tenet::tNote))->load();
        if (first) paintNote = cur == rung ? 0 : 1; // first click decides whether this drag writes notes or rests
        const int want = paintNote == 0 ? (cur == rung ? 0 : cur) : rung;
        if (want != cur) proc.setParam(tenet::stepParam(t, tenet::tNote), (float) want);
        if (paintNote == 1 && proc.raw(tenet::stepParam(t, tenet::tTie))->load() > 0.5f) proc.setParam(tenet::stepParam(t, tenet::tTie), 0.0f);
    }
    TenetProcessor& proc; uint32_t hash = 0; int shownStep = -2, cursor = 0, paintNote = -1;
};

// Every named pattern under its group. One click plays it; the sound is left alone.
class PatternList : public juce::ListBox, private juce::ListBoxModel {
public:
    explicit PatternList(TenetProcessor& p) : proc(p) {
        setTitle("Patterns"); setModel(this); setRowHeight(20); setWantsKeyboardFocus(true);
        setColour(juce::ListBox::backgroundColourId, juce::Colours::transparentBlack);
        const auto& all = tenet::namedPatterns();
        juce::StringArray groups; for (const auto& n : all) groups.addIfNotAlreadyThere(n.group);
        for (const auto& grp : groups) {
            rows.push_back({-1, grp});
            for (int i = 0; i < (int) all.size(); ++i) if (grp == all[(size_t) i].group) rows.push_back({i, all[(size_t) i].name});
        }
        updateContent();
    }
    void themeChanged() { getVerticalScrollBar().setColour(juce::ScrollBar::thumbColourId, Look::of(*this).pal.line); repaint(); }
    // Follows a pattern chosen anywhere else, and shows nothing chosen once the grid has been edited.
    void tick() {
        const int now = proc.patternIndex();
        if (now == shown) return;
        shown = now;
        int row = -1; for (int r = 0; r < (int) rows.size(); ++r) if (now >= 0 && rows[(size_t) r].index == now) row = r;
        const juce::ScopedValueSetter<bool> quiet(following, true);
        if (row < 0) deselectAllRows(); else if (row != getSelectedRow()) selectRow(row);
    }
    // The pattern is chosen before the list has a size when the window opens on this page.
    void resized() override { juce::ListBox::resized(); if (getSelectedRow() >= 0) scrollToEnsureRowIsOnscreen(getSelectedRow()); }
    int getNumRows() override { return (int) rows.size(); }
    juce::String getNameForRow(int r) override { return juce::isPositiveAndBelow(r, (int) rows.size()) ? rows[(size_t) r].name : juce::String(); }
    void paintListBoxItem(int r, juce::Graphics& g, int w, int h, bool selected) override {
        if (!juce::isPositiveAndBelow(r, (int) rows.size())) return;
        const auto& lk = Look::of(*this); const auto& pal = lk.pal; const Row& row = rows[(size_t) r];
        if (row.index < 0) { g.setFont(lk.font(12.5f, 2)); g.setColour(pal.text); g.drawText(row.name, 0, 0, w, h, juce::Justification::centredLeft, true); return; }
        if (selected) { g.setColour(pal.raised); g.fillRect(0, 0, w, h); g.setColour(pal.mod); g.fillRect(0, 0, 3, h); }
        g.setFont(lk.font(11.5f, selected ? 1 : 0)); g.setColour(selected ? pal.text : pal.muted);
        g.drawText(row.name, 12, 0, w - 12, h, juce::Justification::centredLeft, true);
    }
    void selectedRowsChanged(int r) override {
        if (following || !juce::isPositiveAndBelow(r, (int) rows.size()) || rows[(size_t) r].index < 0) return;
        shown = rows[(size_t) r].index; proc.loadPattern(shown);
    }
    void paintOverChildren(juce::Graphics& g) override { focusRing(g, *this, getLocalBounds().toFloat().reduced(0.5f)); }
private:
    struct Row { int index; juce::String name; };
    TenetProcessor& proc; std::vector<Row> rows; int shown = -2; bool following = false;
};

// Filter response drawn over the live output spectrum. Drag: left-right cutoff, up-down resonance.
class FilterView : public juce::Component {
public:
    explicit FilterView(TenetProcessor& p) : proc(p) { for (auto& b : bands) b = -120.0f; setTitle("Filter response"); setMouseCursor(juce::MouseCursor::CrosshairCursor); }
    void tick() {
        // spectrum of the last 2048 output samples
        const int N = 2048, w = proc.scopeWrite.load();
        std::vector<std::complex<double>> a((size_t) N);
        for (int i = 0; i < N; ++i) {
            const double win = 0.5 - 0.5 * std::cos(2.0 * juce::MathConstants<double>::pi * i / (N - 1));
            a[(size_t) i] = proc.scope[(w - N + i) & (TenetProcessor::kScopeSize - 1)] * win;
        }
        tenet::fft(a, false);
        const double sr = proc.getSampleRate() > 0 ? proc.getSampleRate() : 48000.0;
        for (int b = 0; b < kBands; ++b) {
            const double f0 = 20.0 * std::pow(1000.0, (double) b / kBands), f1 = 20.0 * std::pow(1000.0, (double) (b + 1) / kBands);
            const int i0 = juce::jlimit(1, N / 2 - 1, (int) (f0 / sr * N)), i1 = juce::jlimit(i0 + 1, N / 2, (int) std::ceil(f1 / sr * N));
            double m = 0; for (int i = i0; i < i1; ++i) m = std::max(m, std::abs(a[(size_t) i]));
            const float db = (float) (20.0 * std::log10(m / (N * 0.25) + 1e-9));
            bands[b] = juce::jmax(db, bands[b] - 2.5f);
        }
        repaint();
    }
    void paint(juce::Graphics& g) override {
        const auto& lk = Look::of(*this); const auto& pal = lk.pal;
        const auto r = getLocalBounds().toFloat();
        g.setColour(pal.line);
        for (float f : {100.0f, 1000.0f, 10000.0f}) g.fillRect(xFor(f), r.getY(), 1.0f, r.getHeight());
        g.setFont(lk.font(11.5f, 0)); g.setColour(pal.muted);
        g.drawText("100", (int) xFor(100.0f) + 4, getHeight() - 15, 40, 12, juce::Justification::centredLeft, false);
        g.drawText("1k", (int) xFor(1000.0f) + 4, getHeight() - 15, 40, 12, juce::Justification::centredLeft, false);
        g.drawText("10k", (int) xFor(10000.0f) + 4, getHeight() - 15, 40, 12, juce::Justification::centredLeft, false);
        juce::Path sp; sp.startNewSubPath(r.getX(), r.getBottom());
        for (int b = 0; b < kBands; ++b) sp.lineTo(r.getX() + r.getWidth() * ((float) b + 0.5f) / kBands, r.getBottom() - r.getHeight() * juce::jlimit(0.0f, 1.0f, (bands[b] + 84.0f) / 84.0f));
        sp.lineTo(r.getRight(), r.getBottom()); sp.closeSubPath();
        g.setColour(pal.muted.withAlpha(0.22f)); g.fillPath(sp);

        // the filter being looked at in full, and the other one, when it is on, faint behind it
        for (int pass = 0; pass < 2; ++pass) {
            const int f = pass == 0 ? 1 - which : which; const bool shown = f == which;
            const bool on = proc.raw(f == 0 ? tenet::pFltOn : tenet::pFlt2On)->load() > 0.5f;
            if (!shown && !on) continue;
            const int type = (int) proc.raw(f == 0 ? tenet::pFltType : tenet::pFlt2Type)->load(), cutId = f == 0 ? tenet::pFltCutoff : tenet::pFlt2Cutoff;
            const float cutN = f == 0 && proc.engine.dispVoices.load() > 0 ? proc.engine.dispCutoff.load() : tenet::paramDef(cutId).toNorm(proc.raw(cutId)->load());
            const float fc = tenet::paramDef(cutId).fromNorm(cutN);
            const float res = proc.raw(f == 0 ? tenet::pFltRes : tenet::pFlt2Res)->load();
            juce::Path curve;
            const int points = tenet::isComb(type) ? 596 : 160; // a comb's teeth crowd together towards the top
            const float morph = proc.raw(f == 0 ? tenet::pFltMorph : tenet::pFlt2Morph)->load();
            for (int i = 0; i <= points; ++i) {
                const float t = (float) i / (float) points, db = tenet::filterMagnitude(type, 20.0f * std::pow(1000.0f, t), fc, cutN, res, morph);
                const float y = r.getY() + r.getHeight() * juce::jlimit(0.0f, 1.0f, (30.0f - db) / 78.0f);
                if (i == 0) curve.startNewSubPath(r.getX(), y); else curve.lineTo(r.getX() + r.getWidth() * t, y);
            }
            if (!shown) { g.setColour(pal.muted.withAlpha(0.7f)); g.strokePath(curve, juce::PathStrokeType(1.0f, juce::PathStrokeType::curved)); continue; }
            g.setColour(pal.text.withAlpha(on ? 1.0f : 0.3f)); g.strokePath(curve, juce::PathStrokeType(tenet::isComb(type) ? 1.25f : 2.0f, juce::PathStrokeType::curved));
            g.setColour(pal.mod.withAlpha(on ? 0.9f : 0.3f)); g.fillRect(xFor(fc) - 0.5f, r.getY(), 1.0f, r.getHeight());
        }
    }
    int which = 0; // 0: the first filter is the one drawn in full and moved by dragging, 1: the second
    int cutId() const { return which == 0 ? tenet::pFltCutoff : tenet::pFlt2Cutoff; }
    int resId() const { return which == 0 ? tenet::pFltRes : tenet::pFlt2Res; }
    void mouseDown(const juce::MouseEvent& e) override { held[0] = cutId(); held[1] = resId(); proc.param(held[0])->beginChangeGesture(); proc.param(held[1])->beginChangeGesture(); mouseDrag(e); }
    void mouseDrag(const juce::MouseEvent& e) override {
        proc.param(held[0])->setValueNotifyingHost(juce::jlimit(0.0f, 1.0f, (float) e.x / (float) getWidth()));
        proc.param(held[1])->setValueNotifyingHost(juce::jlimit(0.0f, 1.0f, 1.0f - (float) e.y / (float) getHeight()));
    }
    void mouseUp(const juce::MouseEvent&) override { proc.param(held[0])->endChangeGesture(); proc.param(held[1])->endChangeGesture(); }
private:
    int held[2] = {tenet::pFltCutoff, tenet::pFltRes};
    static constexpr int kBands = 72;
    float xFor(float hz) const { return (float) getWidth() * std::log(hz / 20.0f) / std::log(1000.0f); }
    TenetProcessor& proc; float bands[kBands] = {};
};

// Drawn by running the engine's own envelope, with each stage given a width that keeps short ones visible.
class EnvView : public juce::Component {
public:
    explicit EnvView(TenetProcessor& p) : proc(p) { setTitle("Envelope shape"); }
    int env = 0;
    void tick() {
        const int ids[6] = {tenet::envParam(env, 0), tenet::envParam(env, 1), tenet::envParam(env, 2), tenet::envParam(env, 3), tenet::envHoldParam(env), tenet::envCurveParam(env)};
        bool ch = shownEnv != env;
        for (int i = 0; i < 7; ++i) { const float v = i < 6 ? proc.raw(ids[i])->load() : proc.engine.dispEnv[env].load(); if (std::abs(v - shown[i]) > 1e-4f) { ch = true; shown[i] = v; } }
        shownEnv = env; if (ch) repaint();
    }
    void paint(juce::Graphics& g) override {
        const auto& lk = Look::of(*this); const auto& pal = lk.pal;
        const auto r = getLocalBounds().toFloat().reduced(8.0f, 4.0f);
        const float s = shown[2], curve = shown[5]; const bool holds = shown[4] > tenet::Envelope::kNoHold;
        auto wid = [](float t) { return std::pow(t, 0.3f); };
        const float wa = wid(shown[0]), wh = holds ? wid(shown[4]) : 0.0f, wd = wid(shown[1]), wr = wid(shown[3]), rest = 0.9f, total = wa + wh + wd + wr + rest;
        auto X = [&](float u) { return r.getX() + r.getWidth() * u / total; };
        auto Y = [&](float lv) { return r.getBottom() - r.getHeight() * lv; };
        juce::Path p; p.startNewSubPath(r.getX(), r.getBottom());
        tenet::Envelope e; constexpr int n = 32; constexpr float dt = 1.0f / (float) n; // every stage lasts one unit here
        auto stage = [&](float from, float width) { for (int i = 1; i <= n; ++i) p.lineTo(X(from + width * (float) i * dt), Y(e.advance(dt, 1, 1, s, 1, 0, curve))); };
        e.gate(true); stage(0, wa); e.level = 1; e.stage = tenet::Envelope::Decay; e.pos = -1;
        p.lineTo(X(wa), Y(1)); p.lineTo(X(wa + wh), Y(1)); stage(wa + wh, wd);
        p.lineTo(X(wa + wh + wd + rest), Y(s)); e.level = s; e.gate(false); stage(wa + wh + wd + rest, wr);
        juce::Path fill = p; fill.lineTo(r.getRight(), r.getBottom()); fill.closeSubPath();
        g.setColour(pal.mod.withAlpha(0.10f)); g.fillPath(fill);
        g.setColour(pal.line); for (float u : {wa, wa + wh, wa + wh + wd, wa + wh + wd + rest}) g.fillRect(X(u), r.getY(), 1.0f, r.getHeight());
        g.setColour(pal.text); g.strokePath(p, juce::PathStrokeType(2.0f, juce::PathStrokeType::curved));
        // live level of the newest voice
        const float lv = shown[6];
        if (lv > 0.001f) { g.setColour(pal.mod); g.fillRect(r.getX(), Y(lv) - 0.5f, r.getWidth(), 1.0f); g.fillRect(r.getRight() - 3.0f, Y(lv) - 3.0f, 6.0f, 6.0f); }
    }
private:
    TenetProcessor& proc; float shown[7] = {-1, -1, -1, -1, -1, -9, -1}; int shownEnv = -1;
};

// The LFO's cycle. With a Draw shape, drag across it to draw its 16 points; the arrow keys move and change one.
// Shift-drag takes hold of the nearest point and moves it in time as well, as far as its neighbours.
class LfoView : public juce::Component, public juce::SettableTooltipClient {
public:
    explicit LfoView(TenetProcessor& p) : proc(p) { setTitle("LFO shape"); setWantsKeyboardFocus(true); }
    int lfo = 0;
    void tick() {
        const bool d = drawn();
        if (d != wasDrawn) { wasDrawn = d; setMouseCursor(d ? juce::MouseCursor::CrosshairCursor : juce::MouseCursor::NormalCursor); setTooltip(d ? "Drag to draw. Shift-drag a point to move it earlier or later. Double-click puts a point back" : "Choose a Draw shape to make your own"); }
        repaint();
    }
    void paint(juce::Graphics& g) override {
        const auto& lk = Look::of(*this); const auto& pal = lk.pal;
        const auto r = area();
        const int shape = (int) proc.raw(tenet::lfoParam(lfo, tenet::lShape))->load(); const bool d = drawn();
        const bool once = proc.raw(tenet::lfoOnceParam(lfo))->load() > 0.5f && proc.raw(tenet::lfoParam(lfo, tenet::lRetrig))->load() > 0.5f;
        float pts[tenet::kLfoPoints]; for (int i = 0; i < tenet::kLfoPoints; ++i) pts[i] = proc.raw(tenet::lfoPointParam(lfo, i))->load();
        float ts[tenet::kLfoPoints]; const bool moved = times(ts); const float* when = moved ? ts : nullptr;
        const double phase = proc.engine.dispLfoPhase[lfo].load(), cyc = std::floor(phase);
        auto at = [&](double t) { return tenet::lfoShape(shape, cyc + (once ? tenet::lfoOncePhase(shape, t, when) : t), 77u + (uint32_t) lfo, pts, when); };
        auto Y = [&](float v) { return r.getCentreY() - v * r.getHeight() * 0.5f; };
        if (d) { g.setColour(pal.surface); for (int i = 0; i < tenet::kLfoPoints; i += 4) g.fillRect(colX(i), r.getY(), colW() - 1.0f, r.getHeight()); }
        g.setColour(pal.line); g.fillRect(r.getX(), r.getCentreY() - 0.5f, r.getWidth(), 1.0f);
        juce::Path p;
        for (int i = 0; i <= 200; ++i) { const float x = r.getX() + r.getWidth() * (float) i / 200.0f, y = Y(at((double) i / 200.0 * 0.9999)); if (i == 0) p.startNewSubPath(x, y); else p.lineTo(x, y); }
        g.setColour(pal.text); g.strokePath(p, juce::PathStrokeType(2.0f));
        if (d) for (int i = 0; i < tenet::kLfoPoints; ++i) {
            const bool here = hasKeyboardFocus(false) && i == cursor; const float side = here ? 7.0f : 4.0f;
            g.setColour(here ? pal.mod : pal.text); g.fillRect(juce::Rectangle<float>(side, side).withCentre({moved ? r.getX() + r.getWidth() * ts[i] : colX(i) + (shape == tenet::lsDrawStep ? colW() * 0.5f : 0.0f), Y(pts[i])}));
        }
        const float fr = (float) (phase - cyc), x = r.getX() + r.getWidth() * fr, y = Y(at(fr));
        g.setColour(pal.mod); g.fillRect(x - 0.5f, r.getY(), 1.0f, r.getHeight()); g.fillRect(x - 3.5f, y - 3.5f, 7.0f, 7.0f);
        focusRing(g, *this, getLocalBounds().toFloat().reduced(0.5f));
    }
    void mouseDown(const juce::MouseEvent& e) override {
        last = -1; held = -1;
        if (drawn() && e.mods.isShiftDown()) { // take hold of the nearest point
            float ts[tenet::kLfoPoints]; times(ts); float best = 1e9f;
            for (int i = 0; i < tenet::kLfoPoints; ++i) { const float d = e.position.getDistanceFrom({area().getX() + area().getWidth() * ts[i], area().getCentreY() - proc.raw(tenet::lfoPointParam(lfo, i))->load() * area().getHeight() * 0.5f}); if (d < best) { best = d; held = i; } }
            cursor = held;
        }
        if (e.getNumberOfClicks() < 2) mouseDrag(e);
    }
    void mouseDrag(const juce::MouseEvent& e) override {
        if (!drawn() || e.getNumberOfClicks() > 1) return;
        if (held >= 0) { // one point, up and down and along
            set(held, juce::jlimit(-1.0f, 1.0f, (area().getCentreY() - e.position.y) / (area().getHeight() * 0.5f)));
            setTime(held, (e.position.x - area().getX()) / area().getWidth());
            return;
        }
        const int i = pointAt(e.position.x); const float v = juce::jlimit(-1.0f, 1.0f, (area().getCentreY() - e.position.y) / (area().getHeight() * 0.5f));
        const int from = last < 0 ? i : last; const float was = last < 0 ? v : lastValue; // a fast drag still fills every point it passes
        for (int k = from, step = i < from ? -1 : 1;; k += step) { set(k, k == i ? v : was + (v - was) * (float) (k - from) / (float) (i - from)); if (k == i) break; }
        cursor = last = i; lastValue = v;
    }
    void mouseDoubleClick(const juce::MouseEvent& e) override { if (drawn()) { const int i = pointAt(e.position.x); set(i, 0.0f); setTime(i, tenet::lfoGridTime(i)); } }
    bool keyPressed(const juce::KeyPress& k) override {
        if (!drawn()) return false;
        const float v = proc.raw(tenet::lfoPointParam(lfo, cursor))->load();
        if (k.getModifiers().isShiftDown() && (k.isKeyCode(juce::KeyPress::leftKey) || k.isKeyCode(juce::KeyPress::rightKey))) { float ts[tenet::kLfoPoints]; times(ts); setTime(cursor, ts[cursor] + (k.isKeyCode(juce::KeyPress::leftKey) ? -1.0f : 1.0f) / 64.0f); }
        else if (k == juce::KeyPress::leftKey) cursor = (cursor + tenet::kLfoPoints - 1) % tenet::kLfoPoints;
        else if (k == juce::KeyPress::rightKey) cursor = (cursor + 1) % tenet::kLfoPoints;
        else if (k == juce::KeyPress::upKey) set(cursor, juce::jmin(1.0f, v + 0.1f));
        else if (k == juce::KeyPress::downKey) set(cursor, juce::jmax(-1.0f, v - 0.1f));
        else return false;
        repaint(); return true;
    }
    void focusGained(FocusChangeType) override { repaint(); }
    void focusLost(FocusChangeType) override { repaint(); }
private:
    bool drawn() const { return tenet::lfoIsDrawn((int) proc.raw(tenet::lfoParam(lfo, tenet::lShape))->load()); }
    juce::Rectangle<float> area() const { return getLocalBounds().toFloat().reduced(8.0f, 6.0f); }
    float colW() const { return area().getWidth() / (float) tenet::kLfoPoints; }
    float colX(int i) const { return area().getX() + colW() * (float) i; }
    // When each point comes, in order. True if any has been moved off the even spacing.
    bool times(float* out) const { float raw[tenet::kLfoPoints]; for (int i = 0; i < tenet::kLfoPoints; ++i) raw[i] = proc.raw(tenet::lfoTimeParam(lfo, i))->load(); return tenet::lfoTimes(raw, out); }
    // A point stays between its neighbours.
    void setTime(int i, float t) {
        float ts[tenet::kLfoPoints]; times(ts);
        const float v = juce::jlimit(i > 0 ? ts[i - 1] : 0.0f, i < tenet::kLfoPoints - 1 ? ts[i + 1] : 0.9999f, t);
        if (!tenet::same(proc.raw(tenet::lfoTimeParam(lfo, i))->load(), v)) proc.setParam(tenet::lfoTimeParam(lfo, i), v);
    }
    // Steps are picked by their column, joined points by the nearest one.
    int pointAt(float x) const {
        const bool steps = (int) proc.raw(tenet::lfoParam(lfo, tenet::lShape))->load() == tenet::lsDrawStep; float ts[tenet::kLfoPoints];
        if (!times(ts)) return juce::jlimit(0, tenet::kLfoPoints - 1, (int) std::floor((x - area().getX()) / colW() + (steps ? 0.0f : 0.5f)));
        const float t = (x - area().getX()) / area().getWidth(); int best = 0;
        for (int i = 0; i < tenet::kLfoPoints; ++i) if (steps ? ts[i] <= t : std::abs(ts[i] - t) < std::abs(ts[best] - t)) best = i;
        return best;
    }
    void set(int i, float v) { if (!tenet::same(proc.raw(tenet::lfoPointParam(lfo, i))->load(), v)) proc.setParam(tenet::lfoPointParam(lfo, i), v); }
    TenetProcessor& proc; int cursor = 0, last = -1, held = -1; float lastValue = 0; bool wasDrawn = false;
};

// The effects in the order the sound meets them. Drag a name along to move it; the arrow keys choose one and move it.
class FxOrderView : public juce::Component, public juce::SettableTooltipClient {
public:
    explicit FxOrderView(TenetProcessor& p) : proc(p) { setTitle("Effect order"); setWantsKeyboardFocus(true); setMouseCursor(juce::MouseCursor::DraggingHandCursor); setTooltip("Drag a name to change the order of the effects. Distortion always comes first"); }
    void tick() {
        const int now = (int) proc.raw(tenet::pFxOrder)->load(); const uint32_t on = lit();
        if (now != shown || on != shownOn) { shown = now; shownOn = on; repaint(); }
    }
    void paint(juce::Graphics& g) override {
        const auto& lk = Look::of(*this); const auto& pal = lk.pal; const auto order = current(); const uint32_t on = lit();
        g.setFont(lk.font(11.5f, 0)); g.setColour(pal.muted); g.drawText("Order", 0, 0, kLabel, getHeight(), juce::Justification::centredLeft, false);
        for (int i = 0; i < tenet::kNumFx; ++i) {
            const auto r = cell(i); const int unit = order[(size_t) i]; const bool picked = held == unit || (held < 0 && hasKeyboardFocus(false) && i == cursor);
            if (picked) { g.setColour(pal.raised); g.fillRect(r); }
            g.setFont(lk.font(11.5f, 1)); g.setColour(on >> unit & 1u ? pal.text : pal.muted.withAlpha(0.7f)); g.drawText(tenet::fxName(unit), r, juce::Justification::centred, false);
            if (i > 0) { g.setColour(pal.line); g.fillRect(r.getX(), 3, 1, getHeight() - 6); }
        }
        focusRing(g, *this, getLocalBounds().toFloat().reduced(0.5f));
    }
    void mouseDown(const juce::MouseEvent& e) override { if (e.x < kLabel) return; cursor = at(e.x); held = current()[(size_t) cursor]; repaint(); }
    void mouseDrag(const juce::MouseEvent& e) override { if (held >= 0) move(cursor, at(e.x)); }
    void mouseUp(const juce::MouseEvent&) override { held = -1; repaint(); }
    bool keyPressed(const juce::KeyPress& k) override {
        const int by = k.isKeyCode(juce::KeyPress::leftKey) ? -1 : k.isKeyCode(juce::KeyPress::rightKey) ? 1 : 0;
        if (by == 0) return false;
        const int to = juce::jlimit(0, tenet::kNumFx - 1, cursor + by);
        if (k.getModifiers().isShiftDown()) move(cursor, to); else cursor = to;
        repaint(); return true;
    }
    void focusGained(FocusChangeType) override { repaint(); }
    void focusLost(FocusChangeType) override { repaint(); }
private:
    static constexpr int kLabel = 42;
    tenet::FxOrder current() const { return tenet::fxOrderAt((int) proc.raw(tenet::pFxOrder)->load()); }
    uint32_t lit() const { auto on = [&](int p) { return proc.raw(p)->load() > 0.0f ? 1u : 0u; }; return on(tenet::pChOn) | on(tenet::pSquash) << 1 | on(tenet::pDlOn) << 2 | on(tenet::pRvOn) << 3; }
    juce::Rectangle<int> cell(int i) const { const int w = (getWidth() - kLabel) / tenet::kNumFx; return {kLabel + i * w, 0, w, getHeight()}; }
    int at(int x) const { return juce::jlimit(0, tenet::kNumFx - 1, (x - kLabel) / juce::jmax(1, (getWidth() - kLabel) / tenet::kNumFx)); }
    void move(int from, int to) {
        if (from == to) return;
        auto o = current(); const int unit = o[(size_t) from];
        for (int i = from; i != to; i += to > from ? 1 : -1) o[(size_t) i] = o[(size_t) (i + (to > from ? 1 : -1))];
        o[(size_t) to] = unit; cursor = to; proc.setParam(tenet::pFxOrder, (float) tenet::fxOrderIndex(o)); repaint();
    }
    TenetProcessor& proc; int cursor = 0, held = -1, shown = -1; uint32_t shownOn = 99;
};

// Output waveform and peak meters for the header.
class ScopeView : public juce::Component {
public:
    explicit ScopeView(TenetProcessor& p) : proc(p) { setTitle("Output"); }
    void tick() { repaint(); }
    void paint(juce::Graphics& g) override {
        const auto& pal = Look::of(*this).pal;
        auto r = getLocalBounds().toFloat();
        auto meters = r.removeFromRight(14.0f); r.removeFromRight(8.0f);
        const int mask = TenetProcessor::kScopeSize - 1, n = 600, w = proc.scopeWrite.load();
        int start = w - n - 1;
        for (int back = 0; back < 1400; ++back) { // steady picture: start on a rising zero crossing
            const int i = w - n - 1 - back;
            if (proc.scope[(i - 1) & mask] <= 0.0f && proc.scope[i & mask] > 0.0f) { start = i; break; }
        }
        g.setColour(pal.line); g.fillRect(r.getX(), r.getCentreY() - 0.5f, r.getWidth(), 1.0f);
        juce::Path p;
        for (int i = 0; i < n; ++i) {
            const float x = r.getX() + r.getWidth() * (float) i / (float) (n - 1), y = r.getCentreY() - juce::jlimit(-1.0f, 1.0f, proc.scope[(start + i) & mask] * 1.6f) * r.getHeight() * 0.5f;
            if (i == 0) p.startNewSubPath(x, y); else p.lineTo(x, y);
        }
        g.setColour(pal.text); g.strokePath(p, juce::PathStrokeType(1.25f));
        for (int c = 0; c < 2; ++c) {
            const float lv = (c == 0 ? proc.meterL : proc.meterR).load(), db = 20.0f * std::log10(lv + 1e-6f), h = juce::jlimit(0.0f, 1.0f, (db + 48.0f) / 48.0f);
            const juce::Rectangle<float> bar(meters.getX() + (float) c * 8.0f, meters.getY(), 6.0f, meters.getHeight());
            g.setColour(pal.line); g.fillRect(bar);
            g.setColour(lv >= 1.0f ? pal.a : pal.text); g.fillRect(bar.withTop(bar.getBottom() - bar.getHeight() * h));
        }
    }
private:
    TenetProcessor& proc;
};

} // namespace ui
