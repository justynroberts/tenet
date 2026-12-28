// Plugin-level tests: state round trip, program change, wavetable import, editor construction.
#include "../plugin/PluginEditor.h"
#include <cstdio>
using namespace tenet;

static int failures = 0, checks = 0;
#define CHECK(cond, ...) do { ++checks; if (!(cond)) { ++failures; std::printf("  FAIL: "); std::printf(__VA_ARGS__); std::printf("\n"); } } while (0)

static std::vector<float> render(TenetProcessor& p, int blocks) {
    p.setRateAndBufferSizeDetails(48000, 256); p.prepareToPlay(48000, 256);
    juce::AudioBuffer<float> buf(2, 256); std::vector<float> out;
    for (int b = 0; b < blocks; ++b) {
        juce::MidiBuffer midi;
        if (b == 0) { midi.addEvent(juce::MidiMessage::noteOn(1, 52, 0.8f), 0); midi.addEvent(juce::MidiMessage::noteOn(1, 59, 0.8f), 40); }
        if (b == blocks / 2) midi.addEvent(juce::MidiMessage::noteOff(1, 52), 10);
        buf.clear(); p.processBlock(buf, midi);
        out.insert(out.end(), buf.getReadPointer(0), buf.getReadPointer(0) + 256);
        out.insert(out.end(), buf.getReadPointer(1), buf.getReadPointer(1) + 256);
    }
    return out;
}

// With two numbers, checks one share of the patches: "tenet_plugin_tests 2 4" is the third of four. The rest runs in share 0.
int main(int argc, char** argv) {
    juce::ScopedJuceInitialiser_GUI gui;
    const int share = argc > 2 ? std::atoi(argv[1]) : 0, shares = argc > 2 ? std::max(1, std::atoi(argv[2])) : 1;
    std::printf("state: every factory patch saves, reloads and renders identically\n");
    int differing = 0, silent = 0;
    for (int i = share; i < (int) factoryPatches().size(); i += shares) {
        TenetProcessor a; a.setCurrentProgram(i);
        juce::MemoryBlock state; a.getStateInformation(state);
        const auto ra = render(a, 120);
        TenetProcessor b; b.setStateInformation(state.getData(), (int) state.getSize());
        const auto rb = render(b, 120);
        if (ra != rb) { ++differing; float md = 0; for (size_t k = 0; k < ra.size(); ++k) md = std::max(md, std::abs(ra[k] - rb[k])); std::printf("  patch %d (%s) differs, max difference %.3e\n", i, factoryPatches()[(size_t) i].name, md);
            for (int q = 0; q < kNumParams; ++q) if (!same(a.raw(q)->load(), b.raw(q)->load())) std::printf("    %s %.9g vs %.9g\n", paramDef(q).id.c_str(), a.raw(q)->load(), b.raw(q)->load()); }
        float pk = 0; for (float x : ra) pk = std::max(pk, std::abs(x));
        if (pk < 1e-4f && juce::String(factoryPatches()[(size_t) i].category) != "FX") ++silent;
        CHECK(b.patchName() == a.patchName(), "patch name lost for %d", i);
    }
    CHECK(differing == 0, "%d patches render differently after reload", differing);
    CHECK(silent == 0, "%d patches are silent", silent);
    if (share > 0) { std::printf("\n%d checks, %d failed\n", checks, failures); return failures ? 1 : 0; }

    std::printf("import: user wavetable survives a state round trip\n");
    {
        std::vector<float> frames(2048 * 3), z;
        for (int f = 0; f < 3; ++f) for (int i = 0; i < 2048; ++i) frames[(size_t) (f * 2048 + i)] = (float) std::sin(2 * 3.14159265358979 * (f + 1) * i / 2048.0) * 0.5f;
        std::vector<float> mono = frames;
        // 16-bit mono WAV
        juce::MemoryOutputStream wav; wav.write("RIFF", 4); wav.writeInt(36 + (int) mono.size() * 2); wav.write("WAVEfmt ", 8); wav.writeInt(16); wav.writeShort(1); wav.writeShort(1);
        wav.writeInt(44100); wav.writeInt(88200); wav.writeShort(2); wav.writeShort(16); wav.write("data", 4); wav.writeInt((int) mono.size() * 2);
        for (float v : mono) wav.writeShort((short) std::lrint(v * 32767.0f));
        const juce::File tmp = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("tenet_test_table.wav");
        tmp.replaceWithData(wav.getData(), wav.getDataSize());
        TenetProcessor a;
        const juce::String err = a.importWavetable(0, tmp);
        CHECK(err.isEmpty(), "import failed: %s", err.toRawUTF8());
        CHECK(a.tableIsUser(0) && a.displayTable(0) && a.displayTable(0)->numFrames == 3, "imported table has the wrong shape");
        CHECK(a.tableName(0) == "tenet_test_table", "table name is %s", a.tableName(0).toRawUTF8());
        juce::MemoryBlock state; a.getStateInformation(state);
        const auto ra = render(a, 80);
        tmp.deleteFile(); // the state must carry the table by itself
        TenetProcessor b; b.setStateInformation(state.getData(), (int) state.getSize());
        CHECK(b.tableIsUser(0) && b.displayTable(0) && b.displayTable(0)->numFrames == 3, "table not restored from state");
        CHECK(render(b, 80) == ra, "imported table renders differently after reload");
        CHECK(a.importWavetable(1, juce::File("/definitely/not/here.wav")).isNotEmpty(), "missing file did not report an error");
        a.stepTable(0, 1);
        CHECK(!a.tableIsUser(0), "stepping to a factory table left the user flag set");
    }

    std::printf("programs: MIDI program change and bad state\n");
    {
        TenetProcessor p;
        CHECK(p.getNumPrograms() == (int) factoryPatches().size(), "program count");
        p.setCurrentProgram(8);
        CHECK(p.getCurrentProgram() == 8 && p.patchName() == "Uplift Pluck", "program 8 is %s", p.patchName().toRawUTF8());
        const char junk[] = "this is not a state";
        p.setStateInformation(junk, (int) sizeof junk);
        CHECK(p.getCurrentProgram() == 8, "junk state changed the patch");
        CHECK(p.getLatencySamples() == Engine::latencySamples(), "latency not reported");
    }

    std::printf("patterns: separate from the sound\n");
    {
        auto grid = [](TenetProcessor& p) { std::vector<float> v; for (int i = 0; i < kNumParams; ++i) if (isPatternParam(i)) v.push_back(p.raw(i)->load()); return v; };
        for (int i = 0; i < (int) namedPatterns().size(); ++i) {
            TenetProcessor p; p.loadPattern(i);
            CHECK(p.patternIndex() == i, "pattern %d (%s) reads back as %s", i, namedPatterns()[(size_t) i].name, p.patternName().toRawUTF8());
        }
        TenetProcessor p; p.setCurrentProgram(1); const float cutoff = p.raw(pFltCutoff)->load();
        p.loadPattern(findPattern("Sunrise"));
        CHECK(same(cutoff, p.raw(pFltCutoff)->load()) && p.raw(pArpOn)->load() > 0.5f, "picking a pattern changed the sound");
        const auto before = grid(p);
        for (int i : {0, 8, 20, 33, 36, (int) factoryPatches().size() - 1}) { p.setCurrentProgram(i); CHECK(grid(p) == before, "sound %d changed the running pattern", i); }
        p.setParam(pArpOn, 0); const auto off = grid(p); p.setCurrentProgram(2);
        CHECK(grid(p) == off, "a plain sound wiped the grid of a switched-off pattern");
        for (int i : {33, 36}) { p.setCurrentProgram(i); CHECK(grid(p) == off, "sound %d brought its own pattern back after yours was switched off", i); }
        { juce::MemoryBlock m; p.getStateInformation(m); TenetProcessor r; r.setStateInformation(m.getData(), (int) m.getSize()); r.setCurrentProgram(33);
          CHECK(grid(r) == off, "a reloaded project forgot that the pattern was switched off"); }
        { TenetProcessor fresh; fresh.setCurrentProgram(33); CHECK(fresh.patternName() == "Roller" && fresh.raw(pArpOn)->load() > 0.5f, "a new Tenet did not get its first pattern from the sound"); }
        p.keepPattern.store(false); p.setCurrentProgram(33);
        CHECK(p.patternName() == "Roller" && p.raw(pArpOn)->load() > 0.5f, "Keep off: the patch did not bring its pattern (%s)", p.patternName().toRawUTF8());
        juce::MemoryBlock mb; p.getStateInformation(mb); TenetProcessor q; q.setStateInformation(mb.getData(), (int) mb.getSize());
        CHECK(!q.keepPattern.load() && grid(q) == grid(p), "pattern or Keep choice lost in the state");
    }
    std::printf("fixed sequences: apart from the sound and from your own grid\n");
    {
        TenetProcessor p; p.loadPattern(findPattern("Sunrise")); p.setParam(stepParam(3, tNote), 7); p.setParam(pPhraseKey, 3);
        std::vector<float> steps; for (int i = pStepBase; i < pPatternEnd; ++i) steps.push_back(p.raw(i)->load());
        p.loadPattern(findPattern("Long Thread"));
        CHECK(p.phrase() != nullptr && p.phrase()->steps.size() == 32 && p.patternName() == "Long Thread", "the sequence did not load");
        bool kept = true; for (int i = pStepBase; i < pPatternEnd; ++i) kept = kept && same(steps[(size_t) (i - pStepBase)], p.raw(i)->load());
        CHECK(kept && same(p.raw(pPhraseKey)->load(), 3), "a sequence wrote over the grid or the key");
        const int phrase = (int) p.raw(pPhrase)->load();
        for (int i : {0, 8, 33, 36}) { p.setCurrentProgram(i); CHECK((int) p.raw(pPhrase)->load() == phrase, "sound %d changed the running sequence", i); }
        juce::MemoryBlock mb; p.getStateInformation(mb); TenetProcessor q; q.setStateInformation(mb.getData(), (int) mb.getSize());
        CHECK(q.patternName() == "Long Thread" && same(q.raw(pPhraseKey)->load(), 3), "sequence or key lost in the state: %s", q.patternName().toRawUTF8());
        CHECK(render(p, 200) == render(q, 200), "a sequence sounds different after reload");
        p.setParam(pArpGate, 0.31f); CHECK(p.patternIndex() == -1, "an edited sequence still carries its name");
        p.loadPattern(findPattern("Roller")); CHECK(p.phrase() == nullptr && p.patternName() == "Roller", "a grid pattern left the sequence on");
    }
    std::printf("range: new projects are limited, saved patterns keep their notes\n");
    {
        auto without = [](TenetProcessor& p) { // the state as 0.7 wrote it
            juce::MemoryBlock mb; p.getStateInformation(mb);
            auto xml = juce::AudioProcessor::getXmlFromBinary(mb.getData(), (int) mb.getSize());
            for (auto* e = xml->getFirstChildElement(); e != nullptr; e = e->getNextElement()) if (e->getStringAttribute("id") == "arpReach") { xml->removeChildElement(e, true); break; }
            juce::MemoryBlock out; juce::AudioProcessor::copyXmlToBinary(*xml, out); return out;
        };
        TenetProcessor p; CHECK((int) p.raw(pReach)->load() == 2 && (int) p.raw(pPhraseKey)->load() == kKeyFromChord, "a new Tenet starts without a limit");
        { const auto m = without(p); TenetProcessor q; q.setStateInformation(m.getData(), (int) m.getSize()); CHECK((int) q.raw(pReach)->load() == 2, "an old project without a pattern lost the limit"); }
        p.loadPattern(findPattern("Music Box"));
        { const auto m = without(p); TenetProcessor q; q.setStateInformation(m.getData(), (int) m.getSize()); CHECK((int) q.raw(pReach)->load() == 0, "an old project's pattern would play different notes"); }
        p.setParam(pReach, 3); p.loadPattern(findPattern("Roller")); CHECK((int) p.raw(pReach)->load() == 3 && p.patternName() == "Roller", "a pattern changed the range");
        p.setCurrentProgram(33); CHECK((int) p.raw(pReach)->load() == 3, "a sound changed the range");
        juce::MemoryBlock mb; p.getStateInformation(mb); TenetProcessor q; q.setStateInformation(mb.getData(), (int) mb.getSize()); CHECK((int) q.raw(pReach)->load() == 3, "range lost in the state");
    }
    if (juce::SystemStats::getEnvironmentVariable("TENET_FULLSCREEN", "") == "1") { // covers the screen for a moment, so only on request
        std::printf("full screen: goes there and back\n");
        TenetProcessor p; p.setCurrentProgram(33);
        std::unique_ptr<TenetEditor> ed(dynamic_cast<TenetEditor*>(p.createEditor()));
        ed->addToDesktop(0); ed->setVisible(true);
        ed->setFullScreen(true); CHECK(ed->isFullScreen(), "did not go full screen");
        auto* k = juce::Desktop::getInstance().getKioskModeComponent(); CHECK(k != nullptr, "no full-screen window");
        if (k) {
            std::printf("  window %s\n", k->getScreenBounds().toString().toRawUTF8());
            juce::FileOutputStream fos(juce::File(juce::SystemStats::getEnvironmentVariable("TENET_SHOTS", "/tmp")).getChildFile("tenet-full.png"));
            juce::PNGImageFormat png; if (fos.openedOk()) { fos.setPosition(0); fos.truncate(); png.writeImageToStream(k->createComponentSnapshot(k->getLocalBounds()), fos); }
            k->keyPressed(juce::KeyPress(juce::KeyPress::escapeKey));
        }
        CHECK(!ed->isFullScreen() && juce::Desktop::getInstance().getKioskModeComponent() == nullptr, "Esc did not leave full screen");
        ed->setFullScreen(true); ed.reset(); // closing the plugin window while full screen
        CHECK(juce::Desktop::getInstance().getKioskModeComponent() == nullptr, "full-screen window left behind");
    }

    std::printf("oscillator C: older projects open with it off\n");
    {
        TenetProcessor p; p.setCurrentProgram(3); juce::MemoryBlock mb; p.getStateInformation(mb);
        auto xml = juce::AudioProcessor::getXmlFromBinary(mb.getData(), (int) mb.getSize());
        std::vector<juce::XmlElement*> gone; // a project from 0.4 has none of C's parameters
        for (auto* e : xml->getChildIterator()) if (const int id = findParam(e->getStringAttribute("id").toStdString()); id >= pOscCBase) gone.push_back(e);
        CHECK((int) gone.size() == kNumParams - pOscCBase, "%d of C's parameters in the state", (int) gone.size());
        for (auto* e : gone) xml->removeChildElement(e, true);
        juce::MemoryBlock old; juce::AudioProcessor::copyXmlToBinary(*xml, old);
        TenetProcessor q; q.setParam(oscParam(2, oOn), 1); q.setParam(pCPlays, 3); q.setStateInformation(old.getData(), (int) old.getSize());
        CHECK(q.raw(oscParam(2, oOn))->load() < 0.5f && q.raw(pCPlays)->load() < 0.5f, "C was left on");
        CHECK(render(q, 60) == render(p, 60), "an older project sounds different");
    }

    std::printf("editor: builds and paints in both themes\n");
    {
        TenetProcessor p; p.setCurrentProgram(34); render(p, 60);
        for (int theme = 0; theme < 2; ++theme) {
            p.uiTheme.store(theme);
            std::unique_ptr<juce::AudioProcessorEditor> ed(p.createEditor());
            CHECK(ed != nullptr && ed->getWidth() == 1180 && ed->getHeight() == 760, "editor size");
            if (ed) {
                const juce::Image img = ed->createComponentSnapshot(ed->getLocalBounds(), true, 1.0f);
                // set TENET_SHOTS to a folder to keep the screenshots
                const juce::String dir = juce::SystemStats::getEnvironmentVariable("TENET_SHOTS", juce::File::getSpecialLocation(juce::File::tempDirectory).getFullPathName());
                const juce::File out = juce::File(dir).getChildFile(theme == 0 ? "tenet-night.png" : "tenet-day.png");
                juce::PNGImageFormat png; juce::FileOutputStream fos(out);
                if (fos.openedOk()) { fos.setPosition(0); fos.truncate(); png.writeImageToStream(img, fos); }
                CHECK(img.isValid(), "snapshot");
                auto* content = ed->getChildComponent(0);
                // what is on show on this page: nothing may overlap, and nothing may leave the panel
                auto shown = [&] {
                    std::vector<juce::Component*> v;
                    auto take = [&](juce::Component* c) { if (c->isVisible() && c->getTitle() != "Page" && !c->getBounds().isEmpty()) v.push_back(c); };
                    for (auto* c : content->getChildren()) { if (c->getBounds() == content->getLocalBounds()) { if (c->isVisible()) for (auto* k : c->getChildren()) take(k); } else take(c); }
                    return v;
                };
                auto tidy = [&](const char* where) {
                    const auto v = shown();
                    for (size_t i = 0; i < v.size(); ++i) {
                        CHECK(content->getLocalBounds().contains(v[i]->getBounds()), "%s: %s leaves the panel", where, v[i]->getTitle().toRawUTF8());
                        for (size_t j = i + 1; j < v.size(); ++j) CHECK(!v[i]->getBounds().intersects(v[j]->getBounds()), "%s: %s overlaps %s", where, v[i]->getTitle().toRawUTF8(), v[j]->getTitle().toRawUTF8());
                    }
                };
                int ribbons = 0; for (auto* c : shown()) if (dynamic_cast<ui::RibbonView*>(c)) ++ribbons;
                CHECK(ribbons == 3, "%d oscillators on show", ribbons);
                tidy("sound page");
                ui::Tabs* tabs = nullptr; for (auto* c : content->getChildren()) if (auto* t = dynamic_cast<ui::Tabs*>(c)) if (t->getTitle() == "Page") tabs = t;
                CHECK(tabs != nullptr, "no page tabs");
                if (tabs) {
                    tabs->setCurrent(1, true);
                    bool grid = false, list = false; for (auto* c : shown()) { grid = grid || dynamic_cast<ui::StepGrid*>(c); list = list || dynamic_cast<ui::PatternList*>(c); }
                    CHECK(grid && list, "the pattern page has no grid or no list");
                    tidy("pattern page");
                    juce::FileOutputStream f2(juce::File(dir).getChildFile(theme == 0 ? "tenet-night-pattern.png" : "tenet-day-pattern.png"));
                    if (f2.openedOk()) { f2.setPosition(0); f2.truncate(); png.writeImageToStream(ed->createComponentSnapshot(ed->getLocalBounds(), true, 1.0f), f2); }
                    for (auto* c : shown()) if (auto* l = dynamic_cast<ui::PatternList*>(c)) { // a click in the list changes the pattern only
                        const float cutoff = p.raw(pFltCutoff)->load(); const juce::String sound = p.patchName();
                        l->selectRow(2); CHECK(p.patternIndex() >= 0 && p.patternName() == l->getNameForRow(2), "the list loaded %s", p.patternName().toRawUTF8());
                        CHECK(p.patchName() == sound && same(cutoff, p.raw(pFltCutoff)->load()), "the list changed the sound");
                    }
                    for (const char* name : {"Riff Long Way Round", "Long Thread", "Pairs Three Deep", "Acid Liquid", "Triplet Octaves", "Offbeat Pump"}) { // the drawing of fixed sequences
                        p.loadPattern(findPattern(name)); render(p, 20); ed.reset(); ed.reset(p.createEditor()); content = ed->getChildComponent(0);
                        for (auto* c : content->getChildren()) if (auto* t = dynamic_cast<ui::Tabs*>(c)) if (t->getTitle() == "Page") t->setCurrent(1, true);
                        const juce::Image shot = ed->createComponentSnapshot(ed->getLocalBounds(), true, 1.0f); CHECK(shot.isValid(), "no picture of %s", name);
                        for (auto* c : shown()) if (auto* l = dynamic_cast<ui::PatternList*>(c)) CHECK(l->getSelectedRow() >= 0 && l->getRowPosition(l->getSelectedRow(), true).intersects(l->getLocalBounds()), "%s is chosen but out of sight in the list", name);
                        juce::FileOutputStream f3(juce::File(dir).getChildFile("tenet-" + juce::String(theme) + "-" + juce::String(name).replaceCharacter(' ', '-') + ".png"));
                        if (f3.openedOk()) { f3.setPosition(0); f3.truncate(); png.writeImageToStream(shot, f3); }
                        for (auto* c : shown()) if (auto* g = dynamic_cast<ui::StepGrid*>(c)) { // clicking a fixed sequence changes nothing
                            const auto before = p.raw(stepParam(2, tNote))->load(); const auto src = juce::Desktop::getInstance().getMainMouseSource(); const juce::Point<float> at(200, 80);
                            const juce::MouseEvent e(src, at, juce::ModifierKeys::leftButtonModifier, 1, 0, 0, 0, 0, g, g, juce::Time(), at, juce::Time(), 1, false);
                            const bool fixed = p.phrase() != nullptr; if (fixed) { g->mouseDown(e); CHECK(same(before, p.raw(stepParam(2, tNote))->load()), "a click edited the hidden grid"); }
                        }
                    }
                    p.setCurrentProgram(34); p.uiPage.store(0);
                }
            }
        }
    }
    std::printf("\n%d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
