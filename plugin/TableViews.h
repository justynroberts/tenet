// The wavetable page: the frames of one oscillator's table, the wave of the chosen frame to draw on, and its harmonics.
// All three look at one tenet::TableEdit that the editor owns.
#pragma once
#include "Ui.h"
#include "../core/TableEdit.h"

namespace ui {

// What the three views share. begin() is called before a change, changed() after each step of it, done() when it is over.
struct TableSession {
    tenet::TableEdit edit; int osc = 0, frame = 0;
    std::function<void()> begin, changed, done, picked;
    Role role() const { return oscRole(osc); }
};
inline juce::Colour roleColour(const Palette& pal, Role r) { return r == Role::A ? pal.a : r == Role::B ? pal.b : r == Role::C ? pal.c : pal.text; }

// A plain button with a word on it.
class WordButton : public juce::Button {
public:
    WordButton(const juce::String& word, const juce::String& tip) : juce::Button(word) { setTitle(word); setTooltip(tip); setWantsKeyboardFocus(true); }
    void paintButton(juce::Graphics& g, bool over, bool down) override {
        const auto& lk = Look::of(*this); const auto& pal = lk.pal; const auto r = getLocalBounds().toFloat();
        g.setColour(down ? pal.line : over ? pal.raised : pal.surface); g.fillRect(r); g.setColour(pal.muted); g.drawRect(r, 1.0f);
        g.setFont(lk.font(11.5f, 1)); g.setColour(pal.text.withAlpha(isEnabled() ? 1.0f : 0.4f)); g.drawText(getName(), r, juce::Justification::centred, false);
        focusRing(g, *this, r.reduced(0.5f));
    }
};

// Every frame of the table, small, in order. Click one to work on it; double-click to move the oscillator's Position there.
class FrameStrip : public juce::Component, public juce::SettableTooltipClient {
public:
    explicit FrameStrip(TableSession& s) : ses(s) { setTitle("Frames"); setWantsKeyboardFocus(true); setTooltip("Click a frame to work on it. Double-click to move the oscillator's Position to it"); }
    std::function<void(int)> onPosition; // a frame was double-clicked
    float playing = -1; // where the oscillator is reading, 0..1, or -1
    void paint(juce::Graphics& g) override {
        const auto& pal = Look::of(*this).pal; const auto r = getLocalBounds().toFloat(); const int n = ses.edit.count; const float w = cell();
        g.setColour(pal.surface); g.fillRect(r.withWidth(w * (float) n));
        for (int f = 0; f < n; ++f) {
            const juce::Rectangle<float> c(r.getX() + w * (float) f, r.getY(), w, r.getHeight()); const bool here = f == ses.frame;
            if (here) { g.setColour(pal.raised); g.fillRect(c); }
            const float* s = ses.edit.frame(f); const int points = juce::jlimit(2, 48, (int) w); juce::Path p;
            for (int i = 0; i < points; ++i) { // the tallest sample in each stretch, so a thin picture still shows the shape
                const int a = i * tenet::TableEdit::N / points, b = (i + 1) * tenet::TableEdit::N / points; float v = s[a];
                for (int k = a; k < b; k += 8) if (std::abs(s[k]) > std::abs(v)) v = s[k];
                const float x = c.getX() + 1.0f + (c.getWidth() - 2.0f) * (float) i / (float) (points - 1), y = c.getCentreY() - juce::jlimit(-1.0f, 1.0f, v) * (c.getHeight() * 0.5f - 4.0f);
                if (i == 0) p.startNewSubPath(x, y); else p.lineTo(x, y);
            }
            g.setColour(here ? roleColour(pal, ses.role()) : pal.muted); g.strokePath(p, juce::PathStrokeType(here ? 1.5f : 1.0f));
            if (w >= 6.0f && f > 0) { g.setColour(pal.bg); g.fillRect(c.getX(), c.getY(), 1.0f, c.getHeight()); }
            if (here) { g.setColour(roleColour(pal, ses.role())); g.fillRect(c.getX(), c.getBottom() - 2.0f, juce::jmax(2.0f, c.getWidth()), 2.0f); }
        }
        if (playing >= 0.0f) { const float x = r.getX() + w * (0.5f + playing * (float) (n - 1)); g.setColour(pal.mod); g.fillRect(x - 0.5f, r.getY(), 1.0f, r.getHeight() - 2.0f); }
        focusRing(g, *this, r.reduced(0.5f));
    }
    void mouseDown(const juce::MouseEvent& e) override { pick(at(e.position.x)); }
    void mouseDrag(const juce::MouseEvent& e) override { pick(at(e.position.x)); }
    void mouseDoubleClick(const juce::MouseEvent& e) override { pick(at(e.position.x)); if (onPosition) onPosition(ses.frame); }
    bool keyPressed(const juce::KeyPress& k) override {
        if (k == juce::KeyPress::leftKey) pick(ses.frame - 1); else if (k == juce::KeyPress::rightKey) pick(ses.frame + 1);
        else if (k == juce::KeyPress::returnKey) { if (onPosition) onPosition(ses.frame); }
        else return false;
        return true;
    }
    void focusGained(FocusChangeType) override { repaint(); }
    void focusLost(FocusChangeType) override { repaint(); }
private:
    float cell() const { return juce::jmin(72.0f, (float) getWidth() / (float) juce::jmax(1, ses.edit.count)); }
    int at(float x) const { return (int) std::floor(x / cell()); }
    void pick(int f) { f = juce::jlimit(0, ses.edit.count - 1, f); if (f != ses.frame) { ses.frame = f; if (ses.picked) ses.picked(); } }
    TableSession& ses;
};

// One cycle of the chosen frame. Drag across it to draw.
class WaveDraw : public juce::Component, public juce::SettableTooltipClient {
public:
    explicit WaveDraw(TableSession& s) : ses(s) { setTitle("Wave"); setMouseCursor(juce::MouseCursor::CrosshairCursor); setTooltip("Drag to draw the wave. The sound follows when you let go"); }
    void paint(juce::Graphics& g) override {
        const auto& lk = Look::of(*this); const auto& pal = lk.pal; const auto r = area();
        g.setColour(pal.surface); for (int q = 0; q < 4; q += 2) g.fillRect(r.getX() + r.getWidth() * (float) q / 4.0f, r.getY(), r.getWidth() / 4.0f, r.getHeight());
        g.setColour(pal.line); g.fillRect(r.getX(), r.getCentreY() - 0.5f, r.getWidth(), 1.0f);
        const float* s = ses.edit.frame(ses.frame); const int cols = juce::jmax(2, (int) r.getWidth()); juce::Path p;
        for (int i = 0; i < cols; ++i) { // down and back up through every sample under each pixel, so nothing drawn is hidden
            const int a = i * tenet::TableEdit::N / cols, b = juce::jmax(a + 1, (i + 1) * tenet::TableEdit::N / cols); float lo = s[a], hi = s[a];
            for (int k = a; k < b; ++k) { lo = juce::jmin(lo, s[k]); hi = juce::jmax(hi, s[k]); }
            const float x = r.getX() + (float) i;
            if (i == 0) p.startNewSubPath(x, Y(s[a])); else p.lineTo(x, Y(s[a]));
            if (hi - lo > 0.01f) { p.lineTo(x, Y(hi)); p.lineTo(x, Y(lo)); p.lineTo(x, Y(s[b - 1])); }
        }
        g.setColour(roleColour(pal, ses.role())); g.strokePath(p, juce::PathStrokeType(1.75f));
    }
    void mouseDown(const juce::MouseEvent& e) override { if (ses.begin) ses.begin(); last = e.position; stroke(e.position); }
    void mouseDrag(const juce::MouseEvent& e) override { stroke(e.position); }
    void mouseUp(const juce::MouseEvent&) override { if (ses.done) ses.done(); }
private:
    juce::Rectangle<float> area() const { return getLocalBounds().toFloat().reduced(0.0f, 6.0f); }
    float Y(float v) const { const auto r = area(); return r.getCentreY() - juce::jlimit(-1.0f, 1.0f, v) * r.getHeight() * 0.5f; }
    void stroke(juce::Point<float> to) {
        const auto r = area(); auto X = [&](float x) { return (x - r.getX()) / r.getWidth(); }; auto V = [&](float y) { return (r.getCentreY() - y) / (r.getHeight() * 0.5f); };
        ses.edit.draw(ses.frame, X(last.x), V(last.y), X(to.x), V(to.y)); last = to;
        if (ses.changed) ses.changed();
    }
    TableSession& ses; juce::Point<float> last;
};

// The first 64 harmonics of the chosen frame as bars. Drag across them to set them; the arrow keys choose one and change it.
class HarmonicBars : public juce::Component, public juce::SettableTooltipClient {
public:
    explicit HarmonicBars(TableSession& s) : ses(s) { setTitle("Harmonics"); setWantsKeyboardFocus(true); setMouseCursor(juce::MouseCursor::CrosshairCursor); setTooltip("Drag to set how strong each harmonic is. Double-click one to turn it off"); }
    void paint(juce::Graphics& g) override {
        const auto& lk = Look::of(*this); const auto& pal = lk.pal; const auto r = area(); const float w = r.getWidth() / (float) kBars;
        float h[kBars]; ses.edit.harmonics(ses.frame, h);
        g.setColour(pal.surface); for (int k = 0; k < kBars; k += 16) g.fillRect(r.getX() + w * (float) k, r.getY(), w * 8.0f, r.getHeight());
        g.setColour(pal.line); g.fillRect(r.getX(), r.getBottom() - 0.5f, r.getWidth(), 1.0f);
        for (int k = 0; k < kBars; ++k) {
            const float bar = tenet::TableEdit::barFor(h[k]) * r.getHeight(); const bool here = hasKeyboardFocus(false) && k == cursor;
            g.setColour(here ? pal.mod : roleColour(pal, ses.role())); g.fillRect(r.getX() + w * (float) k + 1.0f, r.getBottom() - bar, w - 2.0f, bar);
            if (here && bar < 2.0f) g.fillRect(r.getX() + w * (float) k + 1.0f, r.getBottom() - 2.0f, w - 2.0f, 2.0f);
        }
        g.setFont(lk.font(11.5f, 0)); g.setColour(pal.muted);
        for (int k : {1, 8, 16, 24, 32, 40, 48, 56, 64}) g.drawText(juce::String(k), (int) (r.getX() + w * (float) (k - 1)) - 12, getHeight() - 14, (int) w + 24, 12, juce::Justification::centred, false);
        focusRing(g, *this, getLocalBounds().toFloat().reduced(0.5f));
    }
    void mouseDown(const juce::MouseEvent& e) override { if (e.getNumberOfClicks() > 1) return; if (ses.begin) ses.begin(); last = -1; mouseDrag(e); }
    void mouseDrag(const juce::MouseEvent& e) override {
        if (e.getNumberOfClicks() > 1) return;
        const auto r = area(); const int k = juce::jlimit(0, kBars - 1, (int) std::floor((e.position.x - r.getX()) / (r.getWidth() / (float) kBars)));
        const float v = juce::jlimit(0.0f, 1.0f, (r.getBottom() - e.position.y) / r.getHeight());
        const int from = last < 0 ? k : last; const float was = last < 0 ? v : lastValue; // a fast drag still sets every bar it passes
        for (int i = from, step = k < from ? -1 : 1;; i += step) { ses.edit.setHarmonic(ses.frame, i + 1, tenet::TableEdit::ampFor(i == k ? v : was + (v - was) * (float) (i - from) / (float) (k - from))); if (i == k) break; }
        cursor = last = k; lastValue = v;
        if (ses.changed) ses.changed();
    }
    void mouseUp(const juce::MouseEvent& e) override { if (e.getNumberOfClicks() < 2 && ses.done) ses.done(); }
    void mouseDoubleClick(const juce::MouseEvent& e) override {
        const auto r = area(); cursor = juce::jlimit(0, kBars - 1, (int) std::floor((e.position.x - r.getX()) / (r.getWidth() / (float) kBars)));
        change(0.0f);
    }
    bool keyPressed(const juce::KeyPress& k) override {
        float h[kBars]; ses.edit.harmonics(ses.frame, h); const float bar = tenet::TableEdit::barFor(h[cursor]);
        if (k == juce::KeyPress::leftKey) cursor = (cursor + kBars - 1) % kBars;
        else if (k == juce::KeyPress::rightKey) cursor = (cursor + 1) % kBars;
        else if (k == juce::KeyPress::upKey) change(juce::jmin(1.0f, bar + 0.05f));
        else if (k == juce::KeyPress::downKey) change(juce::jmax(0.0f, bar - 0.05f));
        else if (k == juce::KeyPress::deleteKey || k == juce::KeyPress::backspaceKey) change(0.0f);
        else return false;
        repaint(); return true;
    }
    void focusGained(FocusChangeType) override { repaint(); }
    void focusLost(FocusChangeType) override { repaint(); }
private:
    static constexpr int kBars = tenet::TableEdit::kBars;
    juce::Rectangle<float> area() const { return getLocalBounds().toFloat().withTrimmedBottom(16.0f).withTrimmedTop(4.0f); }
    void change(float bar) { if (ses.begin) ses.begin(); ses.edit.setHarmonic(ses.frame, cursor + 1, tenet::TableEdit::ampFor(bar)); if (ses.changed) ses.changed(); if (ses.done) ses.done(); }
    TableSession& ses; int cursor = 0, last = -1; float lastValue = 0;
};

} // namespace ui
