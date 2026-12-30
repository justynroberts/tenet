// Plugin-level tests: state round trip, program change, wavetable import, editor construction.
#include "../plugin/PluginEditor.h"
#include <cstdio>
#include <complex>
using namespace tenet;

#ifdef _MSC_VER
 #pragma comment(linker, "/STACK:33554432") // main() holds dozens of whole processors as locals: more than Windows' 1 MB
#endif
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

    std::printf("0.10: new settings are saved, exported tables come back, drawing works\n");
    {
        TenetProcessor p; p.setCurrentProgram(1);
        p.setParam(lfoParam(1, lShape), lsDrawLine); p.setParam(lfoPointParam(1, 5), -0.37f); p.setParam(lfoOnceParam(1), 1); p.setParam(envHoldParam(0), 0.2f); p.setParam(envCurveParam(0), -0.6f);
        p.setParam(pDistOn, 1); p.setParam(pDistType, dtFold); p.setParam(pSquash, 0.7f); p.setParam(pEqLow, 3); p.setParam(pEqHigh, -4); p.setParam(pFltType, ftVowel); p.setParam(oscParam(0, oWarpMode), wSoftSync);
        juce::MemoryBlock mb; p.getStateInformation(mb); TenetProcessor q; q.setStateInformation(mb.getData(), (int) mb.getSize());
        for (int i = 0; i < kNumParams; ++i) CHECK(same(p.raw(i)->load(), q.raw(i)->load()), "%s changed on reload", paramDef(i).id.c_str());
        CHECK(render(p, 120) == render(q, 120), "the new settings sound different after reload");
        auto xml = juce::AudioProcessor::getXmlFromBinary(mb.getData(), (int) mb.getSize()); std::vector<juce::XmlElement*> gone; // as 0.9 wrote it
        for (auto* e : xml->getChildIterator()) if (findParam(e->getStringAttribute("id").toStdString()) >= pEnvXBase) gone.push_back(e);
        for (auto* e : gone) xml->removeChildElement(e, true);
        juce::MemoryBlock old; juce::AudioProcessor::copyXmlToBinary(*xml, old); q.setStateInformation(old.getData(), (int) old.getSize());
        for (int i = pEnvXBase; i < kNumParams; ++i) CHECK(same(q.raw(i)->load(), paramDef(i).def), "%s is not at its default in a 0.9 project", paramDef(i).id.c_str());

        const juce::File wav = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("tenet_export_test.wav");
        CHECK(p.exportWavetable(0, wav).isEmpty(), "export failed"); CHECK(q.importWavetable(1, wav).isEmpty() && q.displayTable(1)->numFrames == p.displayTable(0)->numFrames, "the exported table did not import"); wav.deleteFile();
        CHECK(p.exportWavetable(0, juce::File("/not/a/folder/x.wav")).isNotEmpty(), "a failed export said nothing");

        std::unique_ptr<juce::AudioProcessorEditor> ed(p.createEditor()); ui::LfoView* view = nullptr;
        for (auto* page : ed->getChildComponent(0)->getChildren()) for (auto* c : page->getChildren()) if (auto* v = dynamic_cast<ui::LfoView*>(c)) view = v;
        CHECK(view != nullptr, "no LFO view");
        if (view) {
            auto mouse = [&](float x, float y) { const juce::Point<float> at(x, y); return juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(), at, juce::ModifierKeys::leftButtonModifier, 1, 0, 0, 0, 0, view, view, juce::Time(), at, juce::Time(), 1, true); };
            const float before = p.raw(lfoPointParam(0, 3))->load(), W = (float) view->getWidth(), H = (float) view->getHeight();
            view->mouseDown(mouse(W * 0.2f, 2)); CHECK(same(before, p.raw(lfoPointParam(0, 3))->load()), "drawing on a sine changed the points");
            p.setParam(lfoParam(0, lShape), lsDrawStep); view->mouseDown(mouse(9, 0)); view->mouseDrag(mouse(W - 9, H));
            CHECK(p.raw(lfoPointParam(0, 0))->load() > 0.99f && p.raw(lfoPointParam(0, 15))->load() < -0.99f, "the ends of a drag"); 
            for (int i = 1; i < kLfoPoints; ++i) CHECK(p.raw(lfoPointParam(0, i))->load() < p.raw(lfoPointParam(0, i - 1))->load(), "a fast drag skipped point %d", i);
            view->keyPressed(juce::KeyPress(juce::KeyPress::leftKey)); const float k = p.raw(lfoPointParam(0, 14))->load(); view->keyPressed(juce::KeyPress(juce::KeyPress::upKey)); CHECK(p.raw(lfoPointParam(0, 14))->load() > k + 0.05f, "the arrow keys do not move a point");
        }
        { // the effect order, dragged and by keyboard
            TenetProcessor m; std::unique_ptr<juce::AudioProcessorEditor> win(m.createEditor()); ui::FxOrderView* v = nullptr;
            for (auto* page : win->getChildComponent(0)->getChildren()) for (auto* c : page->getChildren()) if (auto* f = dynamic_cast<ui::FxOrderView*>(c)) v = f;
            CHECK(v != nullptr, "no effect order on show");
            if (v) {
                auto mouse = [&](float x) { const juce::Point<float> at(x, 5); return juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(), at, juce::ModifierKeys::leftButtonModifier, 1, 0, 0, 0, 0, v, v, juce::Time(), at, juce::Time(), 1, true); };
                auto name = [&] { return m.param(pFxOrder)->getCurrentValueAsText(); };
                v->mouseDown(mouse(60)); v->mouseDrag(mouse(120)); v->mouseDrag(mouse(230)); v->mouseUp(mouse(230)); CHECK(name() == "Squash, Delay, Reverb, Chorus", "dragging Chorus to the end gave %s", name().toRawUTF8());
                v->mouseDown(mouse(230)); v->mouseDrag(mouse(45)); v->mouseUp(mouse(45)); CHECK(name() == "Chorus, Squash, Delay, Reverb", "dragging it back gave %s", name().toRawUTF8());
                v->mouseDown(mouse(10)); v->mouseDrag(mouse(230)); v->mouseUp(mouse(230)); CHECK(name() == "Chorus, Squash, Delay, Reverb", "dragging the word Order moved something");
                v->keyPressed(juce::KeyPress(juce::KeyPress::rightKey)); v->keyPressed(juce::KeyPress(juce::KeyPress::rightKey, juce::ModifierKeys::shiftModifier, 0)); CHECK(name() == "Chorus, Delay, Squash, Reverb", "Shift and right gave %s", name().toRawUTF8());
                juce::MemoryBlock mb2; m.getStateInformation(mb2); TenetProcessor r; r.setStateInformation(mb2.getData(), (int) mb2.getSize()); CHECK(same(r.raw(pFxOrder)->load(), m.raw(pFxOrder)->load()), "the order was not saved");
            }
        }
        // modulation by dragging: what the drop does, without a real mouse
        {
            TenetProcessor m; m.setCurrentProgram(0); std::unique_ptr<juce::AudioProcessorEditor> win(m.createEditor()); std::vector<ui::Bar*> rows; ui::Tabs* lfos = nullptr;
            for (auto* page : win->getChildComponent(0)->getChildren()) for (auto* c : page->getChildren()) { if (auto* b = dynamic_cast<ui::Bar*>(c)) rows.push_back(b); if (auto* t = dynamic_cast<ui::Tabs*>(c)) if (t->getTitle() == "LFO") lfos = t; }
            CHECK(lfos != nullptr && juce::DragAndDropContainer::findParentDragContainerFor(lfos) != nullptr && lfos->firstSource == msLfo1, "the LFO names cannot be dragged");
            auto row = [&](int dst) -> ui::Bar* { for (auto* b : rows) if (b->destination() == dst) return b; return nullptr; };
            auto drop = [&](int src, int dst) { auto* b = row(dst); const juce::DragAndDropTarget::SourceDetails d(juce::var(src), lfos, {}); const bool takes = b->isInterestedInDragSource(d); if (takes) b->itemDropped(d); return takes; };
            for (int d = 1; d < kNumModDests; ++d) CHECK(row(d) != nullptr || d == mdAPitch || d == mdBPitch || d == mdCPitch, "no row for %s", modDestNames()[(size_t) d].c_str());
            CHECK(drop(msLfo2, mdCutoff) && m.findRoute(msLfo2, mdCutoff) == 0 && same(m.raw(slotParam(0, sAmt))->load(), 0.25f), "dropping LFO 2 on Cutoff"); m.setParam(slotParam(0, sAmt), -0.6f);
            CHECK(drop(msLfo2, mdCutoff) && same(m.raw(slotParam(0, sAmt))->load(), -0.6f) && m.findRoute(msNone, mdNone) < 0, "dropping it again changed the routing");
            CHECK(!drop(msEnv2, mdRvMix) && !drop(msVelocity, mdDlMix) && drop(msLfo1, mdRvMix) && drop(msMacro3, mdDlMix), "which sources the effects take");
            CHECK(!row(mdCutoff)->isInterestedInDragSource({juce::var("text"), lfos, {}}), "a row takes anything");
            auto* cut = row(mdCutoff); const float value = m.raw(pFltCutoff)->load(), W = (float) cut->getWidth();
            auto mouse = [&](float x, float down) { const juce::Point<float> at(x, 5), from(down, 5); return juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(), at, juce::ModifierKeys(juce::ModifierKeys::leftButtonModifier | juce::ModifierKeys::altModifier), 1, 0, 0, 0, 0, cut, cut, juce::Time(), from, juce::Time(), 1, true); };
            cut->mouseDown(mouse(100, 100)); cut->mouseDrag(mouse(210, 100)); cut->mouseUp(mouse(210, 100)); CHECK(std::abs(m.raw(slotParam(0, sAmt))->load() + 0.1f) < 0.01f && same(value, m.raw(pFltCutoff)->load()) && W > 200, "Alt-drag set the amount to %.2f", m.raw(slotParam(0, sAmt))->load());
            m.setParam(slotParam(5, sSrc), msVelocity); // half filled: left alone
            for (int d = 1; d < kNumModDests; ++d) m.addRoute(msLfo3, d); CHECK((int) m.raw(slotParam(5, sDst))->load() == mdNone && m.addRoute(msLfo4, mdAWarp) == -1, "a full matrix took another routing");
            m.removeRoute(0); CHECK(m.findRoute(msLfo2, mdCutoff) < 0 && m.addRoute(msLfo4, mdAWarp) == 0, "a removed routing did not free its slot");
            for (auto* b : rows) b->setOffer(msEnv2); row(mdCutoff)->itemDragEnter({juce::var((int) msEnv2), lfos, {}});
            const juce::File out = juce::File(juce::SystemStats::getEnvironmentVariable("TENET_SHOTS", juce::File::getSpecialLocation(juce::File::tempDirectory).getFullPathName())).getChildFile("tenet-drag.png"); juce::FileOutputStream f(out); juce::PNGImageFormat png2;
            if (f.openedOk()) { f.setPosition(0); f.truncate(); png2.writeImageToStream(win->createComponentSnapshot(win->getLocalBounds(), true, 2.0f), f); }
        }
        // pictures of the sound page with the new settings showing
        const juce::File dir(juce::SystemStats::getEnvironmentVariable("TENET_SHOTS", juce::File::getSpecialLocation(juce::File::tempDirectory).getFullPathName())); juce::PNGImageFormat png;
        struct Shot { int flt, lfo, warp, dist; float curve, hold; } shots[] = {{ftVowel, lsDrawStep, wSoftSync, dtFold, 0.8f, 0.0005f}, {ftComb, lsDrawCurve, wMirror, dtCrush, -0.8f, 0.3f}, {ftPhaser, lsDrawLine, wBendOut, dtHard, 0, 0.1f}, {ftLadder, lsSine, wSqueeze, dtSine, 0, 0.0005f}};
        for (int s = 0; s < 4; ++s) {
            p.uiTheme.store(s % 2); p.setParam(pFltType, (float) shots[s].flt); p.setParam(pFltCutoff, 700); p.setParam(pFltRes, 0.6f); p.setParam(lfoParam(0, lShape), (float) shots[s].lfo); for (int o = 0; o < kNumOscs; ++o) { p.setParam(oscParam(o, oWarpMode), (float) shots[s].warp); p.setParam(oscParam(o, oWarp), 0.4f); }
            for (int i = 0; i < kLfoPoints; ++i) p.setParam(lfoPointParam(0, i), hashBipolar((uint32_t) i + 40)); p.setParam(pDistType, (float) shots[s].dist); p.setParam(envCurveParam(0), shots[s].curve); p.setParam(envHoldParam(0), shots[s].hold); render(p, 40);
            ed.reset(p.createEditor()); juce::FileOutputStream f(dir.getChildFile("tenet-new-" + juce::String(s) + ".png")); if (f.openedOk()) { f.setPosition(0); f.truncate(); png.writeImageToStream(ed->createComponentSnapshot(ed->getLocalBounds(), true, 2.0f), f); }
        }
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
    std::printf("0.11: the wavetable page, moved LFO points, morphing filter, 16 voices\n");
    {
        const juce::File dir(juce::SystemStats::getEnvironmentVariable("TENET_SHOTS", juce::File::getSpecialLocation(juce::File::tempDirectory).getFullPathName())); juce::PNGImageFormat png;
        auto shoot = [&](juce::AudioProcessorEditor& e, const juce::String& name) { juce::FileOutputStream f(dir.getChildFile(name)); if (f.openedOk()) { f.setPosition(0); f.truncate(); png.writeImageToStream(e.createComponentSnapshot(e.getLocalBounds(), true, 2.0f), f); } };
        { // the new settings are saved and come back sounding the same; a project from before them opens with them off
            TenetProcessor p, q, old; p.setCurrentProgram(12); p.setParam(pFltOn, 1); p.setParam(pFltType, ftMorph24); p.setParam(pFltMorph, 0.7f); p.setParam(oscParam(0, oUni), 16); p.setParam(lfoParam(0, lShape), lsDrawLine);
            p.setParam(lfoTimeParam(0, 5), 0.33f); p.setParam(slotParam(15, sSrc), msLfo1); p.setParam(slotParam(15, sDst), mdMorph); p.setParam(slotParam(15, sAmt), 0.4f);
            juce::MemoryBlock mb; p.getStateInformation(mb); q.setStateInformation(mb.getData(), (int) mb.getSize());
            CHECK(same(q.raw(pFltMorph)->load(), 0.7f) && same(q.raw(oscParam(0, oUni))->load(), 16.0f) && same(q.raw(lfoTimeParam(0, 5))->load(), 0.33f) && (int) q.raw(pFltType)->load() == ftMorph24 && (int) q.raw(slotParam(15, sDst))->load() == mdMorph, "the new settings did not come back");
            TenetProcessor a, b; a.setStateInformation(mb.getData(), (int) mb.getSize()); b.setStateInformation(mb.getData(), (int) mb.getSize()); CHECK(render(a, 60) == render(b, 60), "the new settings do not sound the same twice");
            if (auto xml = juce::AudioProcessor::getXmlFromBinary(mb.getData(), (int) mb.getSize())) {
                int removed = 0; for (auto* e = xml->getFirstChildElement(); e != nullptr;) { auto* next = e->getNextElement(); const juce::String id = e->getStringAttribute("id"); if (id == "fltMorph" || (id.startsWith("lfo") && id.fromFirstOccurrenceOf("lfo", false, false).substring(1, 2) == "T")) { xml->removeChildElement(e, true); ++removed; } e = next; }
                juce::MemoryBlock cut; juce::AudioProcessor::copyXmlToBinary(*xml, cut); old.setParam(pFltMorph, 0.9f); old.setParam(lfoTimeParam(0, 5), 0.9f); old.setStateInformation(cut.getData(), (int) cut.getSize());
                CHECK(removed == 1 + kNumLfos * kLfoPoints, "%d new settings found in the saved state", removed);
                CHECK(same(old.raw(pFltMorph)->load(), 0.0f) && same(old.raw(lfoTimeParam(0, 5))->load(), lfoGridTime(5)), "an older project opens with morph %.2f and point 6 at %.3f", old.raw(pFltMorph)->load(), old.raw(lfoTimeParam(0, 5))->load());
            } else CHECK(false, "the state is not readable");
        }
        TenetProcessor p; p.setCurrentProgram(0); std::unique_ptr<juce::AudioProcessorEditor> ed(p.createEditor()); auto* te = dynamic_cast<TenetEditor*>(ed.get()); CHECK(te != nullptr, "not a Tenet editor");
        if (te) {
            auto* content = ed->getChildComponent(0);
            auto find = [&](auto*& out) { out = nullptr; for (auto* page : content->getChildren()) for (auto* c : page->getChildren()) if (auto* v = dynamic_cast<std::remove_reference_t<decltype(out)>>(c)) out = v; };
            auto event = [&](juce::Component* on, float x, float y, bool shift = false, int clicks = 1) { const juce::Point<float> at(x, y); return juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(), at, shift ? juce::ModifierKeys(juce::ModifierKeys::leftButtonModifier | juce::ModifierKeys::shiftModifier) : juce::ModifierKeys(juce::ModifierKeys::leftButtonModifier), 1, 0, 0, 0, 0, on, on, juce::Time(), at, juce::Time(), clicks, true); };
            // a drawn LFO point taken hold of with Shift and moved along
            ui::LfoView* lv; find(lv); CHECK(lv != nullptr, "no LFO view");
            if (lv) {
                p.setParam(lfoParam(0, lShape), lsDrawLine); const float W = (float) lv->getWidth(), H = (float) lv->getHeight(), x8 = 8 + (W - 16) * 0.5f;
                lv->mouseDown(event(lv, x8, H * 0.5f, true)); lv->mouseDrag(event(lv, x8 + (W - 16) * 0.03f, 10, true));
                CHECK(std::abs(p.raw(lfoTimeParam(0, 8))->load() - 0.53f) < 0.01f && p.raw(lfoPointParam(0, 8))->load() > 0.8f, "point 9 went to time %.3f, level %.2f", p.raw(lfoTimeParam(0, 8))->load(), p.raw(lfoPointParam(0, 8))->load());
                lv->mouseDrag(event(lv, W, 10, true)); CHECK(same(p.raw(lfoTimeParam(0, 8))->load(), lfoGridTime(9)), "a point was dragged past its neighbour, to %.3f", p.raw(lfoTimeParam(0, 8))->load());
                for (int i = 0; i < kLfoPoints; ++i) if (i != 8) CHECK(same(p.raw(lfoTimeParam(0, i))->load(), lfoGridTime(i)), "moving one point moved point %d", i + 1);
                lv->keyPressed(juce::KeyPress(juce::KeyPress::leftKey, juce::ModifierKeys::shiftModifier, 0)); CHECK(std::abs(p.raw(lfoTimeParam(0, 8))->load() - (lfoGridTime(9) - 1.0f / 64.0f)) < 1e-4f, "Shift and an arrow did not move the point");
                lv->mouseDown(event(lv, 8 + (W - 16) * 0.2f, 3)); CHECK(std::abs(p.raw(lfoTimeParam(0, 8))->load() - (lfoGridTime(9) - 1.0f / 64.0f)) < 1e-4f, "plain drawing moved a point in time");
                p.setParam(lfoTimeParam(0, 3), 0.21f); p.setParam(lfoTimeParam(0, 12), 0.9f); p.setParam(pFltType, ftMorph12); p.setParam(pFltMorph, 0.35f); p.setParam(pFltCutoff, 900); p.setParam(pFltRes, 0.5f); p.setParam(oscParam(0, oUni), 16);
            }
            ui::Bar* morph = nullptr; for (auto* page : content->getChildren()) for (auto* c : page->getChildren()) if (auto* b = dynamic_cast<ui::Bar*>(c)) if (b->getTitle() == "Filter morph") morph = b;
            CHECK(morph != nullptr, "no Morph row");
            for (int i = 0; i < 3; ++i) te->refresh();
            if (morph) { CHECK(morph->isEnabled(), "Morph is off for a Morph filter"); p.setParam(pFltType, ftLp24); te->refresh(); CHECK(!morph->isEnabled(), "Morph is on for a filter that does not use it"); p.setParam(pFltType, ftMorph12); te->refresh(); }
            shoot(*ed, "tenet-011-sound.png");

            // the wavetable page
            const int framesBefore = p.displayTable(0)->numFrames; const juce::String nameBefore = p.tableName(0);
            te->openTable(0);
            ui::WaveDraw* wave; ui::HarmonicBars* bars; ui::FrameStrip* strip; find(wave); find(bars); find(strip);
            auto onShow = [](juce::Component* c) { return c != nullptr && c->isVisible() && c->getParentComponent()->isVisible(); }; // there is no window here, so isShowing() is never true
            CHECK(onShow(wave) && onShow(bars) && onShow(strip), "the wavetable page is not on show");
            if (wave && bars && strip) {
                std::vector<juce::Component*> shown; for (auto* page : content->getChildren()) if (page->isVisible() && page->getBounds() == content->getLocalBounds()) for (auto* c : page->getChildren()) if (c->isVisible()) shown.push_back(c);
                CHECK(shown.size() == 20, "%d things on the wavetable page", (int) shown.size());
                for (size_t i = 0; i < shown.size(); ++i) { CHECK(content->getLocalBounds().withTrimmedTop(44).contains(shown[i]->getBounds()), "%s leaves the page", shown[i]->getTitle().toRawUTF8()); CHECK(shown[i]->getTitle().isNotEmpty(), "something on the page has no name");
                    for (size_t j = i + 1; j < shown.size(); ++j) CHECK(!shown[i]->getBounds().intersects(shown[j]->getBounds()), "%s overlaps %s", shown[i]->getTitle().toRawUTF8(), shown[j]->getTitle().toRawUTF8()); }
                auto press = [&](const char* word) { for (auto* c : shown) if (auto* b = dynamic_cast<ui::WordButton*>(c)) if (b->getName() == word) { CHECK(b->isEnabled(), "%s is off", word); b->onClick(); return; } CHECK(false, "no %s button", word); };
                auto sample = [&](int frame, int i) { return p.displayTable(0)->frame(0, frame)[i]; };
                CHECK(!p.tableIsUser(0), "opening the page changed the table");
                const int fr = (int) std::lround(p.raw(oscParam(0, oPos))->load() * (float) (framesBefore - 1)); // the page opens on the frame the oscillator is set to
                const float W = (float) wave->getWidth(), H = (float) wave->getHeight(), was = sample(fr, 1024);
                wave->mouseDown(event(wave, W * 0.4f, H * 0.5f - 60)); wave->mouseDrag(event(wave, W * 0.6f, H * 0.5f - 60)); CHECK(same(sample(fr, 1024), was), "the sound changed before the pen was lifted"); wave->mouseUp(event(wave, W * 0.6f, H * 0.5f - 60));
                CHECK(p.tableIsUser(0) && p.tableName(0) == nameBefore + " (edited)" && p.displayTable(0)->numFrames == framesBefore, "after drawing: %s, %d frames", p.tableName(0).toRawUTF8(), p.displayTable(0)->numFrames);
                CHECK(sample(fr, 1024) > was + 0.1f && std::abs(sample(fr, 900) - sample(fr, 1100)) < 0.02f, "the drawn stretch plays as %.3f (was %.3f)", sample(fr, 1024), was);
                press("Undo"); CHECK(std::abs(sample(fr, 1024) - was) < 0.01f, "Undo left %.3f where %.3f was", sample(fr, 1024), was);
                press("Saw"); const float sawTop = sample(fr, 4); CHECK(sawTop > 0.8f, "Saw gives %.3f at the start", sawTop);
                const float BW = (float) bars->getWidth(), BH = (float) bars->getHeight(); // harmonic 2 pulled right down: the saw loses it
                bars->mouseDown(event(bars, BW * 1.5f / 64.0f, BH - 17)); bars->mouseUp(event(bars, BW * 1.5f / 64.0f, BH - 17)); { TableEdit now(*p.displayTable(0)); float h[TableEdit::kBars]; now.harmonics(fr, h); CHECK(h[1] < 0.01f * h[0] && h[2] > 0.2f * h[0], "after pulling harmonic 2 down: %.4f %.4f %.4f", h[0], h[1], h[2]); }
                bars->keyPressed(juce::KeyPress(juce::KeyPress::rightKey)); bars->keyPressed(juce::KeyPress(juce::KeyPress::deleteKey)); { TableEdit now(*p.displayTable(0)); float h[TableEdit::kBars]; now.harmonics(fr, h); CHECK(h[2] < 0.01f * h[0], "the keyboard did not turn harmonic 3 off (%.4f)", h[2]); }
                press("Spread to 16"); CHECK(p.displayTable(0)->numFrames == 16, "%d frames after Spread to 16", p.displayTable(0)->numFrames);
                strip->mouseDown(event(strip, 71.0f * 15.5f, 10)); press("Square"); press("Blend first to last"); CHECK(std::abs(sample(8, 1500)) > 0.05f && std::abs(sample(15, 1500) + sample(15, 500)) < 0.1f, "the blend or the last frame is wrong");
                press("Add a copy"); CHECK(p.displayTable(0)->numFrames == 17, "%d frames after adding one", p.displayTable(0)->numFrames); press("Remove"); CHECK(p.displayTable(0)->numFrames == 16, "%d frames after removing one", p.displayTable(0)->numFrames);
                strip->mouseDoubleClick(event(strip, 71.0f * 7.5f, 10, false, 2)); CHECK(std::abs(p.raw(oscParam(0, oPos))->load() - 7.0f / 15.0f) < 1e-4f, "double-clicking frame 8 put Position at %.3f", p.raw(oscParam(0, oPos))->load());
                press("Smooth"); press("Invert"); press("Reverse"); press("Full level"); press("Sine"); press("Triangle");
                const std::vector<float> made(p.displayTable(0)->frame(0, 0), p.displayTable(0)->frame(0, 0) + 16 * Wavetable::kStride);
                // an edited table travels with the project
                juce::MemoryBlock mb; p.getStateInformation(mb); TenetProcessor q; q.setStateInformation(mb.getData(), (int) mb.getSize());
                CHECK(q.tableIsUser(0) && q.displayTable(0)->numFrames == 16 && q.tableName(0) == p.tableName(0), "the edited table did not come back with the project"); { TenetProcessor a, b; a.setStateInformation(mb.getData(), (int) mb.getSize()); b.setStateInformation(mb.getData(), (int) mb.getSize()); CHECK(render(a, 40) == render(b, 40) && !render(a, 4).empty(), "an edited table does not sound the same twice"); }
                for (int theme = 0; theme < 2; ++theme) { p.uiTheme.store(theme); for (int i = 0; i < 2; ++i) te->refresh(); shoot(*ed, theme == 0 ? "tenet-011-table-night.png" : "tenet-011-table-day.png"); }
                // choosing another sound from the header while the page is open starts afresh on its table
                p.setCurrentProgram(40); te->refresh();
                CHECK(!p.tableIsUser(0), "choosing a factory table left the edited one"); for (auto* c : shown) if (auto* b = dynamic_cast<ui::WordButton*>(c)) if (b->getName() == "Undo") CHECK(!b->isEnabled(), "Undo reaches back into a table that has gone");
                CHECK(content->keyPressed(juce::KeyPress(juce::KeyPress::escapeKey)) && !onShow(wave), "Esc does not leave the wavetable page"); ui::RibbonView* rib; find(rib); CHECK(onShow(rib), "leaving the wavetable page does not show the sound");
            }
        }
        { // the largest table the page can make, and the smallest window
            TenetProcessor pb; std::unique_ptr<juce::AudioProcessorEditor> big(pb.createEditor()); TableEdit e; e.shape(0, TableEdit::Saw); e.resize(Wavetable::kMaxFrames); for (int f = 0; f < e.count; ++f) e.setHarmonic(f, 1 + f % 40, 0.8f); pb.setEditedTable(2, e);
            if (auto* tb = dynamic_cast<TenetEditor*>(big.get())) { tb->openTable(2); big->setSize(826, 532); shoot(*big, "tenet-011-table-256-small.png"); CHECK(pb.displayTable(2)->numFrames == 256, "the full table has %d frames", pb.displayTable(2)->numFrames); }
        }
    }
    std::printf("0.12: a second filter, MPE, and recordings as wavetables\n");
    {
        const juce::File shots(juce::SystemStats::getEnvironmentVariable("TENET_SHOTS", juce::File::getSpecialLocation(juce::File::tempDirectory).getFullPathName())); juce::PNGImageFormat pngOut;
        auto snap = [&](juce::AudioProcessorEditor& e, const juce::String& name) { juce::FileOutputStream f(shots.getChildFile(name)); if (f.openedOk()) { f.setPosition(0); f.truncate(); pngOut.writeImageToStream(e.createComponentSnapshot(e.getLocalBounds(), true, 2.0f), f); } };
        // how loud one pitch is in what came out (left channel of render()'s interleaved blocks)
        auto level = [](const std::vector<float>& out, double note) { const double hz = 440.0 * std::pow(2.0, (note - 69) / 12.0); std::complex<double> s = 0; size_t n = 0;
            for (size_t b = out.size() / 512 / 2; b < out.size() / 512; ++b) for (size_t k = 0; k < 256; ++k, ++n) s += (double) out[b * 512 + k] * std::polar(1.0, -2 * 3.14159265358979 * hz * (double) n / 48000.0);
            return 20 * std::log10(2 * std::abs(s) / (double) n + 1e-12); };
        auto play = [](TenetProcessor& p, const std::vector<std::pair<int, juce::MidiMessage>>& events, int blocks) { p.setRateAndBufferSizeDetails(48000, 256); p.prepareToPlay(48000, 256); juce::AudioBuffer<float> buf(2, 256); std::vector<float> out;
            for (int b = 0; b < blocks; ++b) { juce::MidiBuffer midi; for (const auto& e : events) if (e.first == b) midi.addEvent(e.second, 0); buf.clear(); p.processBlock(buf, midi);
                out.insert(out.end(), buf.getReadPointer(0), buf.getReadPointer(0) + 256); out.insert(out.end(), buf.getReadPointer(1), buf.getReadPointer(1) + 256); }
            return out; };
        { // saved and brought back; an older project opens with the second filter off and MPE off
            TenetProcessor p, q, old; p.setCurrentProgram(12); p.setParam(pFlt2On, 1); p.setParam(pFlt2Type, ftBp12); p.setParam(pFlt2Cutoff, 1234); p.setParam(pFlt2Res, 0.6f); p.setParam(pFlt2Key, 0.5f); p.setParam(pFlt2Morph, 0.25f); p.setParam(pFltRoute, 1);
            p.setParam(slotParam(15, sSrc), msSlide); p.setParam(slotParam(15, sDst), mdCutoff2); p.setParam(slotParam(15, sAmt), 0.4f); p.mpe.store(true);
            juce::MemoryBlock mb; p.getStateInformation(mb); q.setStateInformation(mb.getData(), (int) mb.getSize());
            CHECK(q.raw(pFlt2On)->load() > 0.5f && (int) q.raw(pFlt2Type)->load() == ftBp12 && std::abs(q.raw(pFlt2Cutoff)->load() - 1234) < 0.5f && same(q.raw(pFlt2Res)->load(), 0.6f) && same(q.raw(pFlt2Key)->load(), 0.5f) && same(q.raw(pFlt2Morph)->load(), 0.25f) && (int) q.raw(pFltRoute)->load() == 1, "the second filter did not come back");
            CHECK((int) q.raw(slotParam(15, sSrc))->load() == msSlide && (int) q.raw(slotParam(15, sDst))->load() == mdCutoff2 && q.mpe.load(), "Slide, its routing or MPE did not come back");
            { TenetProcessor a, b; a.setStateInformation(mb.getData(), (int) mb.getSize()); b.setStateInformation(mb.getData(), (int) mb.getSize()); const auto ra = render(a, 60); CHECK(ra == render(b, 60), "two filters do not sound the same twice"); TenetProcessor one; one.setStateInformation(mb.getData(), (int) mb.getSize()); one.setParam(pFlt2On, 0); CHECK(ra != render(one, 60), "the second filter makes no difference"); }
            q.setCurrentProgram(30); CHECK(q.mpe.load() && q.raw(pFlt2On)->load() < 0.5f, "choosing a sound changed MPE, or left the second filter on");
            if (auto xml = juce::AudioProcessor::getXmlFromBinary(mb.getData(), (int) mb.getSize())) {
                int removed = 0; for (auto* e = xml->getFirstChildElement(); e != nullptr;) { auto* next = e->getNextElement(); const juce::String id = e->getStringAttribute("id"); if (id.startsWith("flt2") || id == "fltRoute") { xml->removeChildElement(e, true); ++removed; } e = next; }
                xml->removeAttribute("mpe"); xml->setAttribute(juce::String(paramDef(slotParam(15, sSrc)).id), 0);
                juce::MemoryBlock cut; juce::AudioProcessor::copyXmlToBinary(*xml, cut); old.setParam(pFlt2On, 1); old.setParam(pFltRoute, 1); old.mpe.store(true); old.setStateInformation(cut.getData(), (int) cut.getSize());
                CHECK(removed == 7, "%d second-filter settings found in the saved state", removed);
                CHECK(old.raw(pFlt2On)->load() < 0.5f && (int) old.raw(pFltRoute)->load() == 0 && !old.mpe.load(), "an older project opens with the second filter %s and MPE %s", old.raw(pFlt2On)->load() > 0.5f ? "on" : "off", old.mpe.load() ? "on" : "off");
            } else CHECK(false, "the state is not readable");
        }
        { // MIDI: one bend for one note with MPE, for all of them without
            using M = juce::MidiMessage; const int wheel = 8192 + (int) std::lround(8191.0 * 2.0 / 48.0); // two semitones of the 48 a channel's wheel covers
            const std::vector<std::pair<int, M>> events = {{0, M::noteOn(2, 60, 0.8f)}, {0, M::noteOn(3, 67, 0.8f)}, {2, M::pitchWheel(3, wheel)}};
            TenetProcessor on; on.setCurrentProgram(0); on.setParam(oscParam(0, oPos), 0); on.setParam(pFltOn, 0); on.mpe.store(true); const auto a = play(on, events, 200);
            std::printf("  MPE on, channel 3 bent two semitones: note 60 %.1f dB, 62 %.1f dB, 67 %.1f dB, 69 %.1f dB\n", level(a, 60), level(a, 62), level(a, 67), level(a, 69));
            CHECK(level(a, 69) > level(a, 67) + 25 && level(a, 60) > level(a, 62) + 25, "with MPE on the bend did not move note 67 alone");
            TenetProcessor off; off.setCurrentProgram(0); off.setParam(oscParam(0, oPos), 0); off.setParam(pFltOn, 0); const auto b = play(off, events, 200);
            const double nudge = 2.0 * 2.0 / 48.0; // the same wheel is everybody's, over the two semitones of Bend
            CHECK(level(b, 67 + nudge) > level(b, 69) + 25 && level(b, 60 + nudge) > level(b, 62) + 25, "with MPE off a wheel on channel 3 did not nudge both notes: 67 %.1f dB, 60 %.1f dB, 69 %.1f dB", level(b, 67 + nudge), level(b, 60 + nudge), level(b, 69));
            // pressure on a channel, pressure on a key, and controller 74 all arrive
            auto louder = [&](bool mpe, const M& msg, int source) { TenetProcessor p; p.setCurrentProgram(0); p.setParam(oscParam(0, oPos), 0); p.setParam(pFltOn, 0); p.setParam(pAmpLevel, 0.4f); p.mpe.store(mpe);
                p.setParam(slotParam(0, sSrc), (float) source); p.setParam(slotParam(0, sDst), mdAmpLevel); p.setParam(slotParam(0, sAmt), 0.6f);
                const auto out = play(p, {{0, M::noteOn(2, 60, 0.8f)}, {0, M::noteOn(3, 67, 0.8f)}, {2, msg}}, 200); return level(out, 67) - level(out, 60); };
            const double chan = louder(true, M::channelPressureChange(3, 127), msAftertouch), key = louder(false, M::aftertouchChange(1, 67, 127), msAftertouch), slideOne = louder(true, M::controllerEvent(3, 74, 127), msSlide), slideAll = louder(false, M::controllerEvent(3, 74, 127), msSlide);
            std::printf("  note 67 against note 60: channel pressure %+.1f dB, key pressure %+.1f dB, slide with MPE %+.1f dB, slide without %+.1f dB\n", chan, key, slideOne, slideAll);
            CHECK(chan > 6 && key > 6 && slideOne > 6 && std::abs(slideAll) < 1.5, "pressure or slide did not reach the right notes");
        }
        { // recordings: a WAV that is not a table, another format, and something that is not sound
            const juce::File dir = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("tenet-test-" + juce::String(share) + "-" + juce::String(juce::Time::getMillisecondCounter())); dir.createDirectory();
            std::vector<float> note(48000); for (size_t k = 0; k < note.size(); ++k) { const double ph = 2 * 3.14159265358979 * 196.0 * (double) k / 48000.0; note[k] = (float) (0.5 * std::sin(ph) + 0.3 * std::sin(2 * ph) * (1.0 - (double) k / 48000.0)); }
            const auto bytes = encodeWav16(note, note, 48000); const juce::File wav = dir.getChildFile("bowed note.wav"); wav.replaceWithData(bytes.data(), bytes.size());
            TenetProcessor p; p.setCurrentProgram(0); juce::String err = p.importWavetable(0, wav);
            CHECK(err.isEmpty() && p.tableIsUser(0) && p.lastImport.fromAudio && p.lastImport.pitched && std::abs(p.lastImport.hz - 196) < 1.5f && p.displayTable(0)->numFrames > 8, "the recording came in as %d frames at %.1f Hz: %s", p.displayTable(0)->numFrames, p.lastImport.hz, err.toRawUTF8());
            CHECK(p.tableName(0) == "bowed note", "the table is called %s", p.tableName(0).toRawUTF8());
            const int made = p.displayTable(0)->numFrames; juce::MemoryBlock mb; p.getStateInformation(mb); TenetProcessor q; q.setStateInformation(mb.getData(), (int) mb.getSize());
            CHECK(q.tableIsUser(0) && q.displayTable(0)->numFrames == made, "the table made from a recording did not come back with the project"); { const auto ra = render(p, 40); CHECK(ra == render(q, 40), "and does not sound the same"); float pk = 0; for (float x : ra) pk = std::max(pk, std::abs(x)); CHECK(pk > 0.01f, "and is silent"); }
            { // AIFF, which only the system's reader knows
                const juce::File aif = dir.getChildFile("flute.aiff"); juce::MemoryOutputStream aiff; const int frames = (int) note.size(); // written by hand: 16 bit, mono, 48 kHz
                aiff.write("FORM", 4); aiff.writeIntBigEndian(4 + 8 + 18 + 8 + 8 + frames * 2); aiff.write("AIFF", 4);
                aiff.write("COMM", 4); aiff.writeIntBigEndian(18); aiff.writeShortBigEndian(1); aiff.writeIntBigEndian(frames); aiff.writeShortBigEndian(16);
                { const unsigned char rate[10] = {0x40, 0x0E, 0xBB, 0x80, 0, 0, 0, 0, 0, 0}; aiff.write(rate, 10); } // 48000 as an 80-bit number
                aiff.write("SSND", 4); aiff.writeIntBigEndian(8 + frames * 2); aiff.writeIntBigEndian(0); aiff.writeIntBigEndian(0);
                for (float x : note) aiff.writeShortBigEndian((short) std::lround(x * 32767.0f));
                CHECK(aif.replaceWithData(aiff.getData(), aiff.getDataSize()), "could not write the test AIFF");
                err = p.importWavetable(1, aif); CHECK(err.isEmpty() && p.tableIsUser(1) && p.lastImport.fromAudio && std::abs(p.lastImport.hz - 196) < 1.5f, "the AIFF did not come in: %s", err.toRawUTF8());
            }
            const juce::File junk = dir.getChildFile("notes.wav"); junk.replaceWithText("this is not sound"); const juce::String before = p.tableName(2); err = p.importWavetable(2, junk);
            CHECK(err.isNotEmpty() && p.tableName(2) == before && !p.tableIsUser(2), "something that is not sound was taken: %s", err.toRawUTF8());
            dir.deleteRecursively();
        }
        { // the window: Filter 1 and Filter 2 share the panel, and MPE sits by the voice mode
            TenetProcessor p; p.setCurrentProgram(0); std::unique_ptr<juce::AudioProcessorEditor> ed(p.createEditor()); auto* te = dynamic_cast<TenetEditor*>(ed.get()); CHECK(te != nullptr, "not a Tenet editor");
            if (te) {
                auto* content = ed->getChildComponent(0);
                auto titled = [&](const juce::String& title) { juce::Component* found = nullptr; for (auto* pg : content->getChildren()) for (auto* c : pg->getChildren()) if (c->getTitle() == title) found = c; return found; };
                auto at = [&](juce::Component* on, float x, float y) { const juce::Point<float> pt(x, y); return juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(), pt, juce::ModifierKeys(juce::ModifierKeys::leftButtonModifier), 1.0f, 0, 0, 0, 0, on, on, juce::Time::getCurrentTime(), pt, juce::Time::getCurrentTime(), 1, false); };
                auto* tabs = dynamic_cast<ui::Tabs*>(titled("Filter")); auto* view = dynamic_cast<ui::FilterView*>(titled("Filter response"));
                const char* first[] = {"Filter on", "Filter type", "Filter cutoff", "Filter resonance", "Filter morph", "Filter drive", "Filter key track"};
                const char* second[] = {"Filter 2 on", "Filter 2 type", "Filter 2 cutoff", "Filter 2 resonance", "Filter 2 morph", "Filter routing", "Filter 2 key track"};
                CHECK(tabs && view, "no filter tabs or picture"); for (auto* n : first) CHECK(titled(n) != nullptr, "no %s", n); for (auto* n : second) CHECK(titled(n) != nullptr, "no %s", n);
                if (tabs && view) {
                    for (auto* n : first) CHECK(titled(n) && titled(n)->isVisible(), "%s is hidden on the first tab", n); for (auto* n : second) CHECK(titled(n) && !titled(n)->isVisible(), "%s shows on the first tab", n);
                    tabs->setCurrent(1, true);
                    for (auto* n : first) CHECK(titled(n) && !titled(n)->isVisible(), "%s shows on the second tab", n);
                    const juce::Rectangle<int> panel(16, 0, 298, 2000); std::vector<juce::Component*> seen{tabs, view};
                    for (auto* n : second) { auto* c = titled(n); CHECK(c && c->isVisible() && panel.contains(c->getBounds().withY(10).withHeight(10)), "%s is hidden or leaves the panel", n); if (c) seen.push_back(c); }
                    for (size_t x = 0; x < seen.size(); ++x) for (size_t y = x + 1; y < seen.size(); ++y) CHECK(!seen[x]->getBounds().intersects(seen[y]->getBounds()), "%s and %s overlap", seen[x]->getTitle().toRawUTF8(), seen[y]->getTitle().toRawUTF8());
                    const float cut1 = p.raw(pFltCutoff)->load(); view->mouseDown(at(view, (float) view->getWidth() * 0.5f, (float) view->getHeight() * 0.25f)); view->mouseUp(at(view, (float) view->getWidth() * 0.5f, (float) view->getHeight() * 0.25f));
                    CHECK(same(p.raw(pFltCutoff)->load(), cut1) && std::abs(p.raw(pFlt2Cutoff)->load() - 632.5f) < 8 && std::abs(p.raw(pFlt2Res)->load() - 0.75f) < 0.01f, "dragging the picture on the second tab set cutoff 2 to %.0f and left cutoff 1 at %.0f", p.raw(pFlt2Cutoff)->load(), p.raw(pFltCutoff)->load());
                    if (auto* sw = dynamic_cast<juce::Button*>(titled("Filter 2 on"))) { sw->setToggleState(true, juce::sendNotificationSync); CHECK(p.raw(pFlt2On)->load() > 0.5f, "the switch did not turn the second filter on"); }
                    if (auto* sw = dynamic_cast<juce::Button*>(titled("Filter routing"))) { sw->setToggleState(true, juce::sendNotificationSync); CHECK((int) p.raw(pFltRoute)->load() == 1, "the switch did not put the filters side by side"); sw->setToggleState(false, juce::sendNotificationSync); CHECK((int) p.raw(pFltRoute)->load() == 0, "nor back in a row"); }
                    p.setParam(pFlt2Type, ftMorph24); p.setParam(pFlt2Morph, 0.8f); p.setParam(pFltType, ftLp24); p.setParam(pFltCutoff, 3000); for (int k = 0; k < 3; ++k) te->refresh();
                    if (auto* m = titled("Filter 2 morph")) { CHECK(m->isEnabled(), "Morph is off for a Morph filter in the second place"); p.setParam(pFlt2Type, ftHp12); te->refresh(); CHECK(!m->isEnabled(), "and on for one that does not use it"); p.setParam(pFlt2Type, ftMorph24); te->refresh(); }
                    snap(*ed, "tenet-012-filter2.png");
                    tabs->setCurrent(0, true); te->refresh(); for (auto* n : first) CHECK(titled(n) && titled(n)->isVisible(), "%s did not come back", n);
                }
                auto* mpe = dynamic_cast<juce::Button*>(titled("MPE")); CHECK(mpe != nullptr && mpe->isVisible(), "no MPE switch");
                if (mpe) {
                    CHECK(!mpe->getToggleState(), "MPE starts on"); mpe->setToggleState(true, juce::sendNotificationSync); CHECK(p.mpe.load(), "the switch did not turn MPE on");
                    p.mpe.store(false); te->refresh(); CHECK(!mpe->getToggleState(), "the switch does not follow a project that has MPE off"); mpe->setToggleState(true, juce::sendNotificationSync);
                    if (auto* mode = titled("Voice mode")) CHECK(!mode->getBounds().intersects(mpe->getBounds()), "MPE sits on the voice mode");
                }
                for (int theme = 0; theme < 2; ++theme) { p.uiTheme.store(theme); for (int k = 0; k < 2; ++k) te->refresh(); snap(*ed, theme == 0 ? "tenet-012-sound-night.png" : "tenet-012-sound-day.png"); }
                ed->setSize(826, 532); snap(*ed, "tenet-012-sound-small.png");
            }
        }
    }
    std::printf("\n%d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
