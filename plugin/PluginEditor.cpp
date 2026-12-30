#include "PluginEditor.h"

using namespace tenet;
using ui::Role;

TenetEditor::TenetEditor(TenetProcessor& p) : juce::AudioProcessorEditor(&p), proc(p) {
    setLookAndFeel(&look);
    look.setNight(proc.uiTheme.load() == 0);
    addAndMakeVisible(content);
    for (auto* pg : {&soundPage, &patternPage, &tablePage}) { pg->setInterceptsMouseClicks(false, true); pg->setBounds(0, 0, kW, kH); content.addAndMakeVisible(pg); }
    build();
    layout();
    applyTheme();
    setResizable(true, true);
    setResizeLimits(kW * 7 / 10, kH * 7 / 10, kW * 2, kH * 2);
    getConstrainer()->setFixedAspectRatio((double) kW / (double) kH);
    setSize(kW, kH);
    timerCallback(); // first paint shows real state
    startTimerHz(30);
}

TenetEditor::~TenetEditor() {
    stopTimer();
    if (full != nullptr) {
        if (juce::Desktop::getInstance().getKioskModeComponent() == full.get()) juce::Desktop::getInstance().setKioskModeComponent(nullptr);
        full->removeChildComponent(&content);
        full->setLookAndFeel(nullptr);
        full.reset();
    }
    owned.clear();
    setLookAndFeel(nullptr);
}

void TenetEditor::build() {
    // ---- header: each tab carries its own browser, so sound and pattern are always picked apart ----
    building = kBoth;
    pageTabs = add<ui::Tabs>(juce::StringArray{"Sound", "Pattern"}, "Page"); pageTabs->labelWidth = 60;
    pageTabs->onChange = [this](int i) { showPage(i); };
    brand = add<ui::Brand>(); brand->onClick = [this] { showAbout(); };
    fullButton = add<ui::IconButton>(BinaryData::fullscreen_svg, BinaryData::fullscreen_svgSize, "Full screen (Esc to leave)");
    fullButton->onClick = [this] { setFullScreen(!isFullScreen()); };
    patchPrev = add<ui::IconButton>(BinaryData::arrowleft_svg, BinaryData::arrowleft_svgSize, "Previous sound");
    patchNext = add<ui::IconButton>(BinaryData::arrowright_svg, BinaryData::arrowright_svgSize, "Next sound");
    patchSave = add<ui::IconButton>(BinaryData::save_svg, BinaryData::save_svgSize, "Save sound");
    patchPrev->onClick = [this] { proc.stepPatch(-1); };
    patchNext->onClick = [this] { proc.stepPatch(1); };
    patchSave->onClick = [this] { savePatchDialog(); };
    themeTabs = add<ui::Tabs>(juce::StringArray{"Night", "Day"}, "Theme");
    themeTabs->setCurrent(proc.uiTheme.load(), false);
    themeTabs->onChange = [this](int i) { proc.uiTheme.store(i); look.setNight(i == 0); applyTheme(); };
    arpOn = add<ui::Switch>(proc, pArpOn, "On"); arpOn->setTooltip("Play the pattern, or hold plain notes");
    arpOn->onClick = [this] { proc.patternOwned.store(true); };
    patternPrev = add<ui::IconButton>(BinaryData::arrowleft_svg, BinaryData::arrowleft_svgSize, "Previous pattern");
    patternNext = add<ui::IconButton>(BinaryData::arrowright_svg, BinaryData::arrowright_svgSize, "Next pattern");
    patternPrev->onClick = [this] { proc.stepPattern(-1); };
    patternNext->onClick = [this] { proc.stepPattern(1); };

    // ---- sources ----
    building = kSound;
    for (int o = 0; o < kNumOscs; ++o) {
        const Role r = ui::oscRole(o);
        const int d = oscDest(o);
        OscUi& u = osc[o];
        u.on = add<ui::Switch>(proc, oscParam(o, oOn), juce::String("Osc ") + "ABC"[o], true);
        u.prev = add<ui::IconButton>(BinaryData::arrowleft_svg, BinaryData::arrowleft_svgSize, "Previous wavetable");
        u.next = add<ui::IconButton>(BinaryData::arrowright_svg, BinaryData::arrowright_svgSize, "Next wavetable");
        u.import = add<ui::IconButton>(BinaryData::folder_svg, BinaryData::folder_svgSize, "Import a wavetable");
        u.prev->onClick = [this, o] { proc.stepTable(o, -1); };
        u.next->onClick = [this, o] { proc.stepTable(o, 1); };
        u.import->onClick = [this, o] { importTable(o); };
        u.edit = add<ui::IconButton>(BinaryData::edit_svg, BinaryData::edit_svgSize, "Edit this wavetable"); u.edit->onClick = [this, o] { openTable(o); };
        u.warpMode = add<ui::Choice>(proc, oscParam(o, oWarpMode));
        u.view = add<ui::RibbonView>(proc, o);
        u.k[0] = bar(oscParam(o, oPos), "Position", r, d + 1); u.k[1] = bar(oscParam(o, oWarp), "Warp", r, d + 2);
        u.k[2] = bar(oscParam(o, oLevel), "Level", r, d + 3);  u.k[3] = bar(oscParam(o, oPan), "Pan", r, d + 4);
        u.k[4] = bar(oscParam(o, oOct), "Octave", r);          u.k[5] = bar(oscParam(o, oSemi), "Semi", r);
        u.k[6] = bar(oscParam(o, oFine), "Fine", r);           u.k[7] = bar(oscParam(o, oUni), "Unison", r);
        u.k[8] = bar(oscParam(o, oDetune), "Detune", r, d + 5); u.k[9] = bar(oscParam(o, oBlend), "Blend", r, d + 6);
        u.k[10] = bar(oscParam(o, oWidth), "Width", r);        u.k[11] = bar(oscParam(o, oPhaseRand), "Phase", r);
    }
    cPlays = add<ui::Choice>(proc, pCPlays); cPlays->setTooltip("Which of the pattern's notes C joins. In the rests: C fills the gaps with the note before");
    cAlone = add<ui::Switch>(proc, pCAlone, "On its own"); cAlone->setTooltip("A, B, sub and noise drop out on the notes C plays");
    subOn = add<ui::Switch>(proc, pSubOn, "Sub", true); subShape = add<ui::Choice>(proc, pSubShape);
    mixK[0] = bar(pSubOct, "Octave", Role::Text, 0, 54, 44); mixK[1] = bar(pSubLevel, "Level", Role::Text, mdSubLevel, 54, 44);
    noiseOn = add<ui::Switch>(proc, pNoiseOn, "Noise", true); noiseType = add<ui::Choice>(proc, pNoiseType);
    mixK[2] = bar(pNoiseColor, "Colour", Role::Text, 0, 54, 44); mixK[3] = bar(pNoiseLevel, "Level", Role::Text, mdNoiseLevel, 54, 44);
    voiceMode = add<ui::Choice>(proc, pVoiceMode);
    mpeSwitch = add<ui::Switch>("MPE", "For keyboards that send each note on its own channel: every note gets its own bend (48 semitones), pressure and slide. Saved with the project, and not changed by choosing a sound.");
    mpeSwitch->setToggleState(proc.mpe.load(), juce::dontSendNotification);
    mpeSwitch->onClick = [this] { proc.mpe.store(mpeSwitch->getToggleState()); };
    mixK[4] = bar(pGlide, "Glide", Role::Text, 0, 54, 50); mixK[5] = bar(pBendRange, "Bend", Role::Text, 0, 54, 50);
    mixK[6] = bar(pAmpLevel, "Amp", Role::Text, mdAmpLevel, 54, 50); mixK[7] = bar(pAmpPan, "Pan", Role::Text, mdAmpPan, 54, 50);
    for (int m = 0; m < kNumMacros; ++m) macro[m] = bar(pMacroBase + m, "Macro " + juce::String(m + 1), Role::Mod, 0, 60, 44);
#if JUCE_MAC
    const juce::String how = "Drag the name onto a row to modulate it. Option-drag that row to set how much";
#else
    const juce::String how = "Drag the name onto a row to modulate it. Alt-drag that row to set how much";
#endif
    for (int m = 0; m < kNumMacros; ++m) { macro[m]->source = msMacro1 + m; macro[m]->setTooltip(how); }

    // ---- pattern ----
    building = kPattern;
    patterns = add<ui::PatternList>(proc);
    arpLatch = add<ui::Switch>(proc, pArpLatch, "Latch");
    arpMode = add<ui::Choice>(proc, pArpMode); arpRate = add<ui::Choice>(proc, pArpRate); arpStyle = add<ui::Choice>(proc, pArpStyle);
    arpKey = add<ui::Choice>(proc, pPhraseKey); arpKey->setTooltip("For patterns written in a key. Your chord: they follow the chord you hold. A note name: they stay in that key.");
    arpReach = add<ui::Choice>(proc, pReach); arpReach->setTooltip("How far above your lowest note the pattern may climb. Higher notes drop by octaves, and nothing goes above C6 unless you play it.");
    keepPattern = add<ui::Switch>("Keep pattern", "On: choosing a sound never changes your pattern. Off: sounds bring their own pattern.");
    keepPattern->setToggleState(proc.keepPattern.load(), juce::dontSendNotification);
    keepPattern->onClick = [this] { proc.keepPattern.store(keepPattern->getToggleState()); content.repaint(); };
    generate = add<ui::IconButton>(BinaryData::shuffle_svg, BinaryData::shuffle_svgSize, "Write a new pattern in this style", "New pattern");
    generate->onClick = [this] { newPattern(); };
    arpK[0] = bar(pArpGate, "Gate", Role::Mod, 0, 62, 40);  arpK[1] = bar(pArpSwing, "Swing", Role::Mod, 0, 62, 40);
    arpK[2] = bar(pArpOct, "Octaves", Role::Mod, 0, 62, 40); arpK[3] = bar(pArpLen, "Length", Role::Mod, 0, 62, 40);
    arpK[4] = bar(pArpRise, "Rise", Role::Mod, 0, 62, 40);
    grid = add<ui::StepGrid>(proc);
    patternSeed = (uint32_t) juce::Time::getMillisecondCounter() | 1u;

    // ---- the wavetable page ----
    building = kTable;
    tableOsc = add<ui::Tabs>(juce::StringArray{"Osc A", "Osc B", "Osc C"}, "Oscillator"); tableOsc->onChange = [this](int i) { loadTable(i); };
    auto word = [this](const char* text, const char* tip, std::function<void()> click) { auto* b = add<ui::WordButton>(text, tip); b->onClick = std::move(click); return b; };
    tableWords.add(word("Back to sound", "Leave the wavetable page (Esc)", [this] { pageTabs->setCurrent(kSound, true); }));
    tableWords.add(tableUndoButton = word("Undo", "Take back the last change", [this] { if (tableUndo.empty()) return; table.edit = std::move(tableUndo.back()); tableUndo.pop_back(); table.frame = juce::jlimit(0, table.edit.count - 1, table.frame); proc.setEditedTable(table.osc, table.edit); tableShownName = proc.tableName(table.osc); tableChanged(); }));
    tableWords.add(word("Export", "Save this wavetable as a WAV file", [this] { exportTable(table.osc); }));
    tableWords.add(word("Import", "Load a wavetable from a WAV file", [this] { importTable(table.osc); }));
    tableWords.add(frameAdd = word("Add a copy", "Put a copy of this frame after it", [this] { tableStep([this](TableEdit& e, int f) { const int n = e.addFrame(f); if (n >= 0) table.frame = n; }); }));
    tableWords.add(frameRemove = word("Remove", "Take this frame out of the table", [this] { tableStep([this](TableEdit& e, int f) { if (e.removeFrame(f)) table.frame = juce::jmin(f, e.count - 1); }); }));
    tableWords.add(frameBlend = word("Blend first to last", "Turn every frame between the first and the last into a step from one to the other", [this] { tableStep([](TableEdit& e, int) { e.blend(0, e.count - 1); }); }));
    tableWords.add(word("Spread to 16", "Sixteen frames, read across the ones there are now", [this] { tableStep([this](TableEdit& e, int f) { const int was = e.count; e.resize(16); table.frame = was > 1 ? (int) std::lround((float) f * 15.0f / (float) (was - 1)) : 0; }); }));
    static const char* shapeNames[TableEdit::kNumShapes] = {"Sine", "Triangle", "Saw", "Square"};
    for (int s = 0; s < TableEdit::kNumShapes; ++s) tableWords.add(word(shapeNames[s], "Replace this frame", [this, s] { tableStep([s](TableEdit& e, int f) { e.shape(f, s); }); }));
    tableWords.add(word("Smooth", "Turn the higher harmonics down a little", [this] { tableStep([](TableEdit& e, int f) { e.smooth(f); }); }));
    tableWords.add(word("Invert", "Turn the wave upside down", [this] { tableStep([](TableEdit& e, int f) { e.invert(f); }); }));
    tableWords.add(word("Reverse", "Play the cycle backwards", [this] { tableStep([](TableEdit& e, int f) { e.reverse(f); }); }));
    tableWords.add(word("Full level", "Bring the loudest point of this frame to the top", [this] { tableStep([](TableEdit& e, int f) { e.normalise(f); }); }));
    frameStrip = add<ui::FrameStrip>(table); waveDraw = add<ui::WaveDraw>(table); harmonicBars = add<ui::HarmonicBars>(table);
    frameStrip->onPosition = [this](int f) { proc.setParam(oscParam(table.osc, oPos), table.edit.count > 1 ? (float) f / (float) (table.edit.count - 1) : 0.0f); };
    table.begin = [this] { tableUndo.push_back(table.edit); const size_t keep = table.edit.count > 64 ? 4 : 16; if (tableUndo.size() > keep) tableUndo.erase(tableUndo.begin()); };
    table.changed = [this] { tableChanged(); };
    table.done = [this] { proc.setEditedTable(table.osc, table.edit); tableShownName = proc.tableName(table.osc); tableChanged(); };
    table.picked = [this] { tableChanged(); };

    // ---- shaping ----
    building = kSound;
    fltTabs = add<ui::Tabs>(juce::StringArray{"Filter 1", "Filter 2"}, "Filter");
    fltOn = add<ui::Switch>(proc, pFltOn, "On"); fltType = add<ui::Choice>(proc, pFltType); fltView = add<ui::FilterView>(proc);
    flt2On = add<ui::Switch>(proc, pFlt2On, "On"); flt2Type = add<ui::Choice>(proc, pFlt2Type);
    flt2K[0] = bar(pFlt2Cutoff, "Cutoff", Role::Text, mdCutoff2, 76, 60); flt2K[1] = bar(pFlt2Res, "Resonance", Role::Text, mdRes2, 76, 60);
    flt2K[2] = bar(pFlt2Morph, "Morph", Role::Text, 0, 76, 60); flt2K[2]->setTooltip("For the Morph filters: low pass at the left, band pass in the middle, high pass at the right");
    flt2K[3] = bar(pFlt2Key, "Key track", Role::Text, 0, 76, 60);
    fltRoute = add<ui::Switch>(proc, pFltRoute, "Side by side with filter 1"); fltRoute->setTooltip("Off: filter 1 feeds filter 2. On: both filters hear the oscillators, and what comes out of them is added.");
    fltTabs->onChange = [this](int i) { showFilter(i); };
    fltK[0] = bar(pFltCutoff, "Cutoff", Role::Text, mdCutoff, 76, 60); fltK[1] = bar(pFltRes, "Resonance", Role::Text, mdRes, 76, 60);
    fltK[2] = bar(pFltDrive, "Drive", Role::Text, mdDrive, 76, 60);    fltK[3] = bar(pFltKey, "Key track", Role::Text, 0, 76, 60);
    fltK[4] = bar(pFltMorph, "Morph", Role::Text, mdMorph, 76, 60); fltK[4]->setTooltip("For the Morph filters: low pass at the left, band pass in the middle, high pass at the right");
    envTabs = add<ui::Tabs>(juce::StringArray{"Env 1", "Env 2", "Env 3"}, "Envelope"); envView = add<ui::EnvView>(proc); envTabs->firstSource = msEnv1; envTabs->setTooltip(how);
    const char* envNames[6] = {"Attack", "Hold", "Decay", "Sustain", "Release", "Curve"};
    for (int e = 0; e < kNumEnvs; ++e) {
        const int ids[6] = {envParam(e, eA), envHoldParam(e), envParam(e, eD), envParam(e, eS), envParam(e, eR), envCurveParam(e)};
        for (int i = 0; i < 6; ++i) envK[e][i] = bar(ids[i], envNames[i], Role::Mod, 0, 60, 56);
        envK[e][5]->setTooltip("Right of centre the stages move early, left of centre they hold back and move late");
    }
    envTabs->onChange = [this](int i) { showEnv(i); };
    lfoTabs = add<ui::Tabs>(juce::StringArray{"LFO 1", "LFO 2", "LFO 3", "LFO 4"}, "LFO"); lfoView = add<ui::LfoView>(proc); lfoTabs->firstSource = msLfo1; lfoTabs->setTooltip(how);
    for (int l = 0; l < kNumLfos; ++l) {
        lfo[l].shape = add<ui::Choice>(proc, lfoParam(l, lShape)); lfo[l].rate = bar(lfoParam(l, lRate), "Rate", Role::Mod, mdLfo1Rate + l, 60, 56);
        lfo[l].sync = add<ui::Switch>(proc, lfoParam(l, lSync), "Sync"); lfo[l].div = add<ui::Choice>(proc, lfoParam(l, lDiv));
        lfo[l].retrig = add<ui::Switch>(proc, lfoParam(l, lRetrig), "Retrigger");
        lfo[l].once = add<ui::Switch>(proc, lfoOnceParam(l), "Once"); lfo[l].once->setTooltip("Runs through once from the start of each note, then stays. Needs Retrigger.");
    }
    lfoTabs->onChange = [this](int i) { showLfo(i); };
    distOn = add<ui::Switch>(proc, pDistOn, "Distortion", true); distType = add<ui::Choice>(proc, pDistType); fxK[0] = bar(pDistDrive, "Drive", Role::Text, mdDistDrive); fxK[1] = bar(pDistMix, "Mix");
    chOn = add<ui::Switch>(proc, pChOn, "Chorus", true); fxK[2] = bar(pChRate, "Rate"); fxK[3] = bar(pChDepth, "Depth"); fxK[4] = bar(pChMix, "Mix", Role::Text, mdChMix);

    // ---- routing ----
    for (int s = 0; s < kNumSlots; ++s) {
        slot[s].src = add<ui::Choice>(proc, slotParam(s, sSrc)); slot[s].dst = add<ui::Choice>(proc, slotParam(s, sDst)); slot[s].amt = add<ui::AmountBar>(proc, slotParam(s, sAmt));
    }
    dlOn = add<ui::Switch>(proc, pDlOn, "Delay", true); dlSync = add<ui::Switch>(proc, pDlSync, "Sync"); dlPing = add<ui::Switch>(proc, pDlPing, "Ping-pong"); dlDiv = add<ui::Choice>(proc, pDlDiv);
    dlTime = bar(pDlTime, "Time"); fxK[5] = bar(pDlFeedback, "Feedback", Role::Text, mdDlFeedback); fxK[6] = bar(pDlTone, "Tone"); fxK[7] = bar(pDlMix, "Mix", Role::Text, mdDlMix);
    rvOn = add<ui::Switch>(proc, pRvOn, "Reverb", true); fxK[8] = bar(pRvSize, "Size"); fxK[9] = bar(pRvDamp, "Damping"); fxK[10] = bar(pRvMix, "Mix", Role::Text, mdRvMix);
    fxOrder = add<ui::FxOrderView>(proc); scope = add<ui::ScopeView>(proc); master = bar(pMaster, "Master", Role::Text, 0, 60, 60);
    squash = bar(pSquash, "Squash", Role::Text, 0, 60, 60); squash->setTooltip("Three-band compression: loud parts come down, quiet parts come up. Order, under Reverb, sets what it acts on");
    eqLow = bar(pEqLow, "Low", Role::Text, 0, 60, 60); eqHigh = bar(pEqHigh, "High", Role::Text, 0, 60, 60);
    showEnv(0); showLfo(0); showFilter(0);
    pageTabs->setCurrent(proc.uiPage.load(), false); showPage(pageTabs->current());
}

void TenetEditor::showPage(int index) {
    page = index; if (index != kTable) proc.uiPage.store(index);
    soundPage.setVisible(index == kSound); patternPage.setVisible(index == kPattern); tablePage.setVisible(index == kTable);
    if (index == kTable) pageTabs->setNone(); // so either tab in the header leads away from here
    if (index == kPattern) { grid->tick(); patterns->tick(); }
    content.repaint();
}

void TenetEditor::showFilter(int index) {
    fltView->which = index;
    const bool one = index == 0;
    fltOn->setVisible(one); fltType->setVisible(one); for (auto* k : fltK) k->setVisible(one);
    flt2On->setVisible(!one); flt2Type->setVisible(!one); for (auto* k : flt2K) k->setVisible(!one); fltRoute->setVisible(!one);
}
void TenetEditor::showEnv(int index) {
    envView->env = index;
    for (int e = 0; e < kNumEnvs; ++e) for (auto* k : envK[e]) k->setVisible(e == index);
}
void TenetEditor::showLfo(int index) {
    lfoView->lfo = index;
    for (int l = 0; l < kNumLfos; ++l) { const bool v = l == index; lfo[l].shape->setVisible(v); lfo[l].rate->setVisible(v); lfo[l].sync->setVisible(v); lfo[l].div->setVisible(v); lfo[l].retrig->setVisible(v); lfo[l].once->setVisible(v); }
}

void TenetEditor::newPattern() {
    // each press writes the next grid in the chosen style; Gated wants whole chords, the rest want pitched steps
    const int style = (int) proc.raw(pArpStyle)->load();
    ArpStep steps[kArpSteps];
    generatePattern(style, ++patternSeed, steps);
    for (int t = 0; t < kArpSteps; ++t) {
        proc.setParam(stepParam(t, tNote), (float) steps[t].rung);
        proc.setParam(stepParam(t, tAccent), steps[t].accent ? 1.0f : 0.0f);
        proc.setParam(stepParam(t, tTie), steps[t].tie ? 1.0f : 0.0f);
    }
    proc.setParam(pPhrase, 0); // back from a fixed sequence to the grid
    proc.setParam(pArpMode, (float) (arpStyleIsChord(style) ? amChord : amPattern));
    if (proc.raw(pArpOn)->load() < 0.5f) proc.setParam(pArpOn, 1.0f);
}

void TenetEditor::route(int src, int dst) {
    if (proc.addRoute(src, dst) < 0) juce::AlertWindow::showMessageBoxAsync(juce::MessageBoxIconType::WarningIcon, "The matrix is full", "All 16 slots are in use. Set one to None, or right-click a row to remove a routing.");
}

void TenetEditor::layout() {
    rules.clear(); captions.clear();
    const int RH = 15, B1 = kB1, B2 = kB2, B3 = kB3, B4 = kB4;
    auto rows = [&](std::initializer_list<ui::Bar*> list, int x, int y, int w, int pitch = 15) { int i = 0; for (auto* b : list) b->setBounds(x, y + (i++) * pitch, w, RH); };
    // header: name | sound and its browser | pattern and its browser | full screen, theme
    building = kBoth;
    const int sx = 164, px = 584;
    brand->setBounds(16, 4, 126, 36); pageTabs->setBounds(sx, 2, 840, 40);
    patchPrev->setBounds(sx + 62, 11, 22, 22); patchNext->setBounds(sx + 84, 11, 22, 22);
    patchNameArea = {sx + 114, 4, 262, 36}; patchSave->setBounds(sx + 380, 11, 22, 22);
    arpOn->setBounds(px + 72, 12, 40, 20); patternPrev->setBounds(px + 116, 11, 22, 22); patternNext->setBounds(px + 138, 11, 22, 22);
    patternNameArea = {px + 168, 4, 240, 36};
    fullButton->setBounds(1030, 11, 22, 22); themeTabs->setBounds(1064, 10, 100, 24);
    rule({0, B1, kW, 1});

    // ---- sources: three equal panels; C gives up some of its ribbon for the row on sharing the pattern ----
    building = kSound;
    for (int y : {B2, B3, B4}) rule({0, y, kW, 1});
    for (int o = 0; o < kNumOscs; ++o) {
        OscUi& u = osc[o]; const int x = 16 + o * 394, w = 360, col = 172;
        u.on->setBounds(x, B1 + 8, 72, 20);
        u.prev->setBounds(x + 74, B1 + 8, 22, 20); u.next->setBounds(x + 96, B1 + 8, 22, 20);
        u.nameArea = {x + 124, B1 + 8, 104, 20}; u.import->setBounds(x + 230, B1 + 8, 22, 20); u.edit->setBounds(x + 252, B1 + 8, 22, 20);
        u.warpMode->setBounds(x + w - 84, B1 + 8, 84, 20);
        u.view->setBounds(x, B1 + 34, w, o == 2 ? 92 : 118);
        rows({u.k[0], u.k[1], u.k[2], u.k[3], u.k[4], u.k[5]}, x, B1 + 161, col);
        rows({u.k[6], u.k[7], u.k[8], u.k[9], u.k[10], u.k[11]}, x + w - col, B1 + 161, col);
        if (o > 0) rule({x - 17, B1, 1, B2 - B1});
    }
    const int c3 = 16 + 2 * 394;
    caption("Plays", {c3, B1 + 133, 60, 20}); cPlays->setBounds(c3 + 66, B1 + 133, 106, 20); cAlone->setBounds(c3 + 188, B1 + 133, 110, 20);

    // ---- mix, voice and macros ----
    const int mw = 263, m2 = 311, m3 = 606, m4 = 901;
    for (int x : {295, 590, 885}) rule({x, B2, 1, B3 - B2});
    subOn->setBounds(16, B2 + 8, 60, 20); subShape->setBounds(16 + mw - 90, B2 + 8, 90, 20);
    rows({mixK[0], mixK[1]}, 16, B2 + 36, mw, 18);
    noiseOn->setBounds(m2, B2 + 8, 80, 20); noiseType->setBounds(m2 + mw - 90, B2 + 8, 90, 20); rows({mixK[2], mixK[3]}, m2, B2 + 36, mw, 18);
    caption("Voice", {m3, B2 + 8, 60, 20}, true); voiceMode->setBounds(m3 + mw - 90, B2 + 8, 90, 20); mpeSwitch->setBounds(m3 + 70, B2 + 8, 56, 20);
    rows({mixK[4], mixK[5], mixK[6], mixK[7]}, m3, B2 + 36, mw, 18);
    caption("Macros", {m4, B2 + 8, 80, 20}, true);
    rows({macro[0], macro[1], macro[2], macro[3]}, m4, B2 + 36, mw, 18);

    // ---- pattern page ----
    building = kPattern;
    rule({kPatX, B1, 1, kH - B1}); rule({kPatX, kPatY, kW - kPatX, 1});
    rule({496, kPatY, 1, kH - kPatY}); rule({784, kPatY, 1, kH - kPatY});
    patterns->setBounds(16, B1 + 10, kPatX - 24, kH - B1 - 20);
    grid->setBounds(kPatX + 4, B1 + 10, kW - kPatX - 20, kPatY - B1 - 20);
    caption("Play", {284, kPatY + 10, 80, 20}, true);
    caption("Mode", {284, kPatY + 42, 56, 20}); arpMode->setBounds(344, kPatY + 42, 136, 20);
    caption("Rate", {284, kPatY + 70, 56, 20}); arpRate->setBounds(344, kPatY + 70, 136, 20);
    caption("Key", {284, kPatY + 98, 56, 20}); arpKey->setBounds(344, kPatY + 98, 136, 20);
    caption("Range", {284, kPatY + 126, 56, 20}); arpReach->setBounds(344, kPatY + 126, 136, 20);
    arpLatch->setBounds(284, kPatY + 154, 80, 20);
    caption("Feel", {512, kPatY + 10, 80, 20}, true);
    rows({arpK[0], arpK[1], arpK[3], arpK[2], arpK[4]}, 512, kPatY + 44, 256, 24);
    caption("Write a new one", {800, kPatY + 10, 160, 20}, true);
    caption("Style", {800, kPatY + 42, 56, 20}); arpStyle->setBounds(860, kPatY + 42, 136, 20); generate->setBounds(1012, kPatY + 41, 114, 22);
    keepPattern->setBounds(800, kPatY + 98, 140, 20);

    // ---- the wavetable page: frames, the wave, its harmonics ----
    building = kTable;
    caption("Wavetable", {16, B1 + 10, 90, 20}, true); tableOsc->setBounds(112, B1 + 8, 204, 22); tableNameArea = {336, B1 + 9, 300, 20};
    { int x = kW - 16; for (int i = 0; i < 4; ++i) { const int w = i == 0 ? 112 : 70; x -= w; tableWords[i]->setBounds(x, B1 + 8, w, 22); x -= 8; } }
    caption("Frames", {16, B1 + 44, 70, 20}, true); tableFrameArea = {92, B1 + 44, 160, 20};
    { int x = kW - 16; const int ws[4] = {96, 78, 150, 104}; for (int i : {3, 2, 1, 0}) { x -= ws[i]; tableWords[4 + i]->setBounds(x, B1 + 43, ws[i], 22); x -= 8; } }
    frameStrip->setBounds(16, B1 + 72, kW - 32, 60);
    rule({0, B1 + 142, kW, 1});
    caption("Wave", {16, B1 + 152, 70, 20}, true);
    { int x = kW - 16; const int ws[8] = {56, 78, 50, 64, 70, 62, 72, 84}; for (int i = 7; i >= 0; --i) { x -= ws[i]; tableWords[8 + i]->setBounds(x, B1 + 151, ws[i], 22); x -= i == 4 ? 24 : 8; } }
    waveDraw->setBounds(16, B1 + 180, kW - 32, 292);
    rule({0, B1 + 482, kW, 1});
    caption("Harmonics", {16, B1 + 492, 90, 20}, true); caption("1 to 64, the bottom of a bar is silence", {112, B1 + 492, 320, 20});
    harmonicBars->setBounds(16, B1 + 518, kW - 32, 186);

    // ---- shaping ----
    building = kSound;
    fltTabs->setBounds(16, B3 + 6, 144, 22);
    for (auto* s : {fltOn, flt2On}) s->setBounds(172, B3 + 8, 44, 20);
    for (auto* c : {fltType, flt2Type}) c->setBounds(16 + 298 - 78, B3 + 8, 78, 20);
    rows({flt2K[0], flt2K[1], flt2K[2]}, 16, B3 + 87, 298); fltRoute->setBounds(16, B3 + 87 + 3 * 15, 220, RH); flt2K[3]->setBounds(16, B3 + 87 + 4 * 15, 298, RH);
    fltView->setBounds(16, B3 + 32, 298, 51);
    rows({fltK[0], fltK[1], fltK[4], fltK[2], fltK[3]}, 16, B3 + 87, 298);
    rule({330, B3, 1, B4 - B3});
    envTabs->setBounds(346, B3 + 6, 186, 22); envView->setBounds(346, B3 + 32, 248, 39);
    for (int e = 0; e < kNumEnvs; ++e) rows({envK[e][0], envK[e][1], envK[e][2], envK[e][3], envK[e][4], envK[e][5]}, 346, B3 + 74, 248);
    rule({610, B3, 1, B4 - B3});
    lfoTabs->setBounds(626, B3 + 6, 248, 22); lfoView->setBounds(626, B3 + 32, 248, 66);
    caption("Shape", {626, B3 + 102, 56, 20});
    for (int l = 0; l < kNumLfos; ++l) {
        lfo[l].shape->setBounds(672, B3 + 102, 100, 20); lfo[l].retrig->setBounds(784, B3 + 102, 90, 20);
        lfo[l].rate->setBounds(626, B3 + 126, 248, RH);
        lfo[l].sync->setBounds(626, B3 + 143, 56, 20); lfo[l].div->setBounds(686, B3 + 143, 84, 20); lfo[l].once->setBounds(784, B3 + 143, 90, 20);
    }
    rule({890, B3, 1, B4 - B3});
    distOn->setBounds(906, B3 + 8, 120, 20); distType->setBounds(906 + 258 - 78, B3 + 8, 78, 20); rows({fxK[0], fxK[1]}, 906, B3 + 32, 258);
    chOn->setBounds(906, B3 + 78, 120, 20); rows({fxK[2], fxK[3], fxK[4]}, 906, B3 + 104, 258);

    // ---- routing ----
    caption("Matrix", {16, B4 + 6, 80, 20}, true);
    for (int s = 0; s < kNumSlots; ++s) {
        const int cx = 16 + (s / 8) * 310, y = B4 + 30 + (s % 8) * 18;
        slot[s].src->setBounds(cx + 22, y, 86, 17); slot[s].dst->setBounds(cx + 114, y, 92, 17); slot[s].amt->setBounds(cx + 214, y, 84, 17);
    }
    rule({640, B4, 1, kH - B4});
    dlOn->setBounds(656, B4 + 8, 70, 20); dlSync->setBounds(742, B4 + 8, 54, 20); dlPing->setBounds(806, B4 + 8, 88, 20);
    caption("Time", {656, B4 + 32, 60, 18}); dlDiv->setBounds(722, B4 + 31, 84, 18); dlTime->setBounds(656, B4 + 33, 238, RH);
    rows({fxK[5], fxK[6], fxK[7]}, 656, B4 + 52, 238);
    rule({910, B4, 1, 104});
    rvOn->setBounds(926, B4 + 8, 90, 20); rows({fxK[8], fxK[9], fxK[10]}, 926, B4 + 34, 238);
    fxOrder->setBounds(926, B4 + 83, 238, 18);
    rule({640, B4 + 104, kW - 640, 1});
    caption("Output", {656, B4 + 112, 80, 20}, true); rows({master, squash, eqLow, eqHigh}, 926, B4 + 113, 238);
    scope->setBounds(656, B4 + 136, 238, 36);
}

void TenetEditor::applyTheme() {
    for (int o = 0; o < kNumOscs; ++o) osc[o].view->themeChanged();
    sendLookAndFeelChange();
    patterns->themeChanged();
    repaint(); content.repaint();
}

void TenetEditor::fitContent(juce::Rectangle<int> area) {
    const float s = juce::jmin((float) area.getWidth() / (float) kW, (float) area.getHeight() / (float) kH);
    content.setBounds(0, 0, kW, kH);
    content.setTransform(juce::AffineTransform::scale(s).translated(((float) area.getWidth() - s * (float) kW) * 0.5f, ((float) area.getHeight() - s * (float) kH) * 0.5f));
}

void TenetEditor::resized() { if (!isFullScreen()) fitContent(getLocalBounds()); }

void TenetEditor::paint(juce::Graphics& g) {
    g.fillAll(look.pal.bg);
    if (!isFullScreen()) return;
    g.setColour(look.pal.muted); g.setFont(look.font(13.5f, 0));
    g.drawText("Tenet is full screen. Click here to bring it back.", getLocalBounds(), juce::Justification::centred, true);
}

void TenetEditor::setFullScreen(bool on) {
    if (on == isFullScreen()) return;
    auto& desktop = juce::Desktop::getInstance();
    if (on) {
        const auto* display = desktop.getDisplays().getDisplayForRect(getScreenBounds());
        if (display == nullptr) return;
        if (full == nullptr) full = std::make_unique<FullScreen>(*this);
        full->setLookAndFeel(&look);
        full->setBounds(display->totalArea);
        full->addAndMakeVisible(content);
        full->addToDesktop(0);
        full->setVisible(true);
        desktop.setKioskModeComponent(full.get(), false); // hides the menu bar and Dock while it is up
        full->resized();
        full->toFront(true);
        full->grabKeyboardFocus();
    } else {
        if (desktop.getKioskModeComponent() == full.get()) desktop.setKioskModeComponent(nullptr);
        addAndMakeVisible(content);
        full->setVisible(false);
        full->removeFromDesktop(); // kept, not deleted: this can be called from one of its own key or button handlers
        fitContent(getLocalBounds());
    }
    repaint();
}

void TenetEditor::showAbout() {
    juce::PopupMenu menu; menu.setLookAndFeel(&look);
    menu.addSectionHeader("Tenet " + juce::String(JucePlugin_VersionString));
    menu.addItem(1, "Made by FintonLabs");
    menu.addItem(2, "Source code");
    menu.addItem(3, "Sampled wavetables: Adventure Kid Waveforms, CC0");
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(brand), [](int r) {
        if (r == 1) juce::URL("https://fintonlabs.com").launchInDefaultBrowser();
        if (r == 2) juce::URL("https://github.com/justynroberts/tenet").launchInDefaultBrowser();
        if (r == 3) juce::URL("https://github.com/KristofferKarlAxelEkstrand/AKWF-FREE").launchInDefaultBrowser();
    });
}

void TenetEditor::showPatternMenu() {
    juce::PopupMenu menu; menu.setLookAndFeel(&look);
    const auto& all = namedPatterns(); const int now = proc.patternIndex();
    juce::StringArray groups; for (const auto& p : all) groups.addIfNotAlreadyThere(p.group);
    for (const auto& grp : groups) {
        juce::PopupMenu sub;
        for (int i = 0; i < (int) all.size(); ++i) if (grp == all[(size_t) i].group) sub.addItem(1 + i, all[(size_t) i].name, true, i == now);
        menu.addSubMenu(grp, sub);
    }
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetScreenArea(content.localAreaToGlobal(patternNameArea)), [this](int r) { if (r > 0) proc.loadPattern(r - 1); });
}

void TenetEditor::showTableMenu(int o) {
    juce::PopupMenu menu; menu.setLookAndFeel(&look);
    const int now = proc.tableIsUser(o) ? -1 : (int) proc.raw(oscParam(o, oTable))->load();
    for (const char* grp : {"Drawn", "Instruments", "Recorded", "Digital", "Shaped", "Analogue"}) {
        juce::PopupMenu sub; bool here = false;
        for (int i = 0; i < (int) tableNames().size(); ++i)
            if (juce::String(tableGroup(i)) == grp) { sub.addItem(1 + i, tableNames()[(size_t) i], true, i == now); here = here || i == now; }
        menu.addSubMenu(grp, sub, true, nullptr, here);
    }
    menu.addSeparator(); menu.addItem(5000, "Export this wavetable as WAV");
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetScreenArea(content.localAreaToGlobal(osc[o].nameArea)), [this, o](int r) { if (r == 5000) exportTable(o); else if (r > 0) proc.selectTable(o, r - 1); });
}

void TenetEditor::paintContent(juce::Graphics& g) {
    const auto& pal = look.pal;
    g.fillAll(pal.bg);
    g.setColour(pal.line); for (const auto& r : rules) if (r.page == kBoth || r.page == page) g.fillRect(r.area);
    // the sound, with how many voices it is playing
    g.setFont(look.font(13.5f, 2)); g.setColour(pal.text);
    const int nameW = juce::jmin(180, (int) std::ceil(juce::GlyphArrangement::getStringWidth(look.font(13.5f, 2), shownPatch)) + 4);
    g.drawText(shownPatch, patchNameArea.withWidth(nameW), juce::Justification::centredLeft, true);
    g.setFont(look.font(11.5f, 0)); g.setColour(pal.muted);
    g.drawText(juce::String(juce::jmax(0, shownVoices)) + (shownVoices == 1 ? " voice" : " voices"), patchNameArea.withTrimmedLeft(nameW + 12), juce::Justification::centredLeft, false);
    if (page == kSound) for (int o = 0; o < kNumOscs; ++o) {
        g.setFont(look.font(11.5f, 1)); g.setColour(pal.text);
        g.drawText(osc[o].shownName, osc[o].nameArea, juce::Justification::centredLeft, true);
    }
    g.setFont(look.font(13.5f, 2)); g.setColour(proc.raw(pArpOn)->load() > 0.5f ? pal.text : pal.muted);
    g.drawText(shownPattern, patternNameArea, juce::Justification::centredLeft, true);
    for (const auto& c : captions) {
        if (c.page != kBoth && c.page != page) continue;
        g.setFont(look.font(c.heading ? 12.5f : 11.5f, c.heading ? 2 : 0)); g.setColour(c.heading ? pal.text : pal.muted);
        g.drawText(c.text, c.area, juce::Justification::centredLeft, false);
    }
    g.setFont(look.font(11.5f, 0)); g.setColour(pal.muted);
    if (page == kTable) {
        g.setFont(look.font(12.5f, 1)); g.setColour(pal.text); g.drawText(tableShownName, tableNameArea, juce::Justification::centredLeft, true);
        g.setFont(look.font(11.5f, 0)); g.setColour(pal.muted); g.drawText("Frame " + juce::String(table.frame + 1) + " of " + juce::String(table.edit.count), tableFrameArea, juce::Justification::centredLeft, false);
        return;
    }
    if (page == kPattern) { g.drawText(proc.keepPattern.load() ? "Choosing a sound leaves this pattern alone." : "Choosing a sound brings its own pattern.", 800, kPatY + 122, 364, 18, juce::Justification::centredLeft, false); return; }
    g.setFont(look.font(11.0f, 0));
    for (int s = 0; s < kNumSlots; ++s) g.drawText(juce::String(s + 1), 16 + (s / 8) * 310, kB4 + 30 + (s % 8) * 18, 18, 17, juce::Justification::centredLeft, false);
}

void TenetEditor::timerCallback() {
    for (int o = 0; o < kNumOscs; ++o) {
        osc[o].view->tick();
        const juce::String n = proc.tableName(o);
        if (n != osc[o].shownName) { osc[o].shownName = n; content.repaint(osc[o].nameArea); }
    }
    { // sharing notes out needs a pattern to share, and there is nothing to drop out of when C plays them all or only the rests
        const bool pattern = proc.raw(pArpOn)->load() > 0.5f; const int plays = (int) proc.raw(pCPlays)->load();
        const bool alone = pattern && plays != cpEvery && plays != cpRests;
        if (cPlays->isEnabled() != pattern) { cPlays->setEnabled(pattern); cPlays->setAlpha(pattern ? 1.0f : 0.4f); }
        if (cAlone->isEnabled() != alone) { cAlone->setEnabled(alone); cAlone->setAlpha(alone ? 1.0f : 0.4f); }
    }
    if (page == kPattern) { grid->tick(); patterns->tick(); }
    if (page == kTable) {
        if (proc.tableName(table.osc) != tableShownName) loadTable(table.osc); // another table was chosen or imported under the page
        const float at = proc.engine.dispVoices.load() > 0 ? proc.engine.dispPos[table.osc].load() : proc.raw(oscParam(table.osc, oPos))->load();
        if (!same(at, frameStrip->playing)) { frameStrip->playing = at; frameStrip->repaint(); }
    }
    fltView->tick(); envView->tick(); lfoView->tick(); scope->tick(); fxOrder->tick();
    const juce::String name = proc.patchName(); const int voices = proc.engine.dispVoices.load();
    if (name != shownPatch || voices != shownVoices) { shownPatch = name; shownVoices = voices; content.repaint(patchNameArea); }
    const juce::String pat = proc.patternName() ;
    if (const bool on = proc.raw(pArpOn)->load() > 0.5f; pat != shownPattern || on != shownArpOn) { shownPattern = pat; shownArpOn = on; content.repaint(patternNameArea); }
    if (keepPattern->getToggleState() != proc.keepPattern.load()) keepPattern->setToggleState(proc.keepPattern.load(), juce::dontSendNotification), content.repaint();
    // while a source is being dragged, the rows that would take it are lifted
    const int held = content.isDragAndDropActive() ? (int) content.getCurrentDragDescription() : 0;
    if (held != dragging) { dragging = held; for (auto* b : bars) b->setOffer(held); }
    // rows show the matrix ranges, so redraw them when a routing changes
    uint32_t h = 2166136261u;
    for (int s = 0; s < kNumSlots; ++s) for (int k = 0; k < 3; ++k) { float v = proc.raw(slotParam(s, k))->load(); uint32_t u; std::memcpy(&u, &v, 4); h = (h ^ u) * 16777619u; }
    if (h != matrixHash) { matrixHash = h; for (auto* b : bars) b->repaint(); }
    for (int l = 0; l < kNumLfos; ++l) { const bool sync = proc.raw(lfoParam(l, lSync))->load() > 0.5f; lfo[l].rate->setEnabled(!sync); lfo[l].div->setEnabled(sync); lfo[l].div->setAlpha(sync ? 1.0f : 0.4f);
        const bool can = proc.raw(lfoParam(l, lRetrig))->load() > 0.5f; if (lfo[l].once->isEnabled() != can) { lfo[l].once->setEnabled(can); lfo[l].once->setAlpha(can ? 1.0f : 0.4f); } }
    const bool dsync = proc.raw(pDlSync)->load() > 0.5f;
    if (dlTime->isVisible() == dsync) { dlTime->setVisible(!dsync); dlDiv->setVisible(dsync); content.repaint(656, kB4 + 30, 240, 20); }
    captions.erase(std::remove_if(captions.begin(), captions.end(), [](const Caption& c) { return c.text == "Time"; }), captions.end());
    building = kSound;
    if (dsync) caption("Time", {656, kB4 + 31, 60, 18});
    // the pitched lanes only matter in Pattern mode; octaves only in the classic modes
    const int mode = (int) proc.raw(pArpMode)->load();
    // a fixed sequence brings its own notes and length, so only its timing, gate, swing and rise are left to set
    const auto* ph = proc.phrase();
    auto usable = [](juce::Component* c, bool on) { if (c->isEnabled() != on) { c->setEnabled(on); c->setAlpha(on ? 1.0f : 0.4f); } };
    { const int ft = (int) proc.raw(pFltType)->load(); usable(fltK[4], isMorph(ft)); usable(fltK[1], usesResonance(ft)); } // rows the chosen filter does not use
    { const int ft = (int) proc.raw(pFlt2Type)->load(); usable(flt2K[2], isMorph(ft)); usable(flt2K[1], usesResonance(ft)); usable(fltRoute, proc.raw(pFltOn)->load() > 0.5f); }
    { // the filter you are not looking at is underlined while it is on
        const auto& pal = look.pal; const bool on1 = proc.raw(pFltOn)->load() > 0.5f, on2 = proc.raw(pFlt2On)->load() > 0.5f;
        fltTabs->setMarks({on1 ? pal.muted : juce::Colours::transparentBlack, on2 ? pal.muted : juce::Colours::transparentBlack});
    }
    if (mpeSwitch->getToggleState() != proc.mpe.load()) mpeSwitch->setToggleState(proc.mpe.load(), juce::dontSendNotification);
    usable(arpMode, ph == nullptr); usable(arpK[3], ph == nullptr); usable(arpKey, ph != nullptr && ph->usesKey());
    arpK[2]->setEnabled(ph == nullptr && mode != amPattern && mode != amChord);
    if (themeTabs->current() != proc.uiTheme.load()) { themeTabs->setCurrent(proc.uiTheme.load(), false); look.setNight(proc.uiTheme.load() == 0); applyTheme(); }
}

void TenetEditor::showPatchMenu() {
    juce::PopupMenu menu;
    const auto& patches = factoryPatches();
    juce::StringArray cats;
    for (const auto& p : patches) cats.addIfNotAlreadyThere(p.category);
    for (const auto& c : cats) {
        juce::PopupMenu sub;
        for (int i = 0; i < (int) patches.size(); ++i) if (c == patches[(size_t) i].category) sub.addItem(1 + i, patches[(size_t) i].name, true, proc.patchName() == patches[(size_t) i].name);
        menu.addSubMenu(c, sub);
    }
    const juce::StringArray user = proc.userPatchNames();
    if (!user.isEmpty()) { juce::PopupMenu sub; for (int i = 0; i < user.size(); ++i) sub.addItem(1000 + i, user[i], true, proc.patchName() == user[i]); menu.addSubMenu("User", sub); }
    menu.addSeparator();
    menu.addItem(5000, "Save sound as");
    menu.addItem(5001, "Show the patch folder");
    menu.setLookAndFeel(&look);
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetScreenArea(content.localAreaToGlobal(patchNameArea)), [this, user](int r) {
        if (r >= 1 && r < 1000) proc.setCurrentProgram(r - 1);
        else if (r >= 1000 && r < 5000) proc.loadUserPatch(user[r - 1000]);
        else if (r == 5000) savePatchDialog();
        else if (r == 5001) { auto d = TenetProcessor::userPatchFolder(); d.createDirectory(); d.revealToUser(); }
    });
}

void TenetEditor::savePatchDialog() {
    auto* w = new juce::AlertWindow("Save sound", "Name this sound. It is saved to your Tenet patch folder.", juce::MessageBoxIconType::NoIcon, this);
    w->setLookAndFeel(&look);
    w->addTextEditor("name", proc.patchName(), "Sound name");
    w->addButton("Save sound", 1, juce::KeyPress(juce::KeyPress::returnKey));
    w->addButton("Cancel", 0, juce::KeyPress(juce::KeyPress::escapeKey));
    juce::Component::SafePointer<TenetEditor> safe(this);
    w->enterModalState(true, juce::ModalCallbackFunction::create([safe, w](int result) {
        if (result == 1 && safe != nullptr) {
            const juce::String err = safe->proc.saveUserPatch(w->getTextEditorContents("name"));
            if (err.isNotEmpty()) juce::AlertWindow::showMessageBoxAsync(juce::MessageBoxIconType::WarningIcon, "The patch was not saved", err);
        }
    }), true);
}

void TenetEditor::openTable(int o) { loadTable(o); showPage(kTable); frameStrip->grabKeyboardFocus(); }

// Reads the oscillator's table afresh. What was done to another table cannot be undone into this one.
void TenetEditor::loadTable(int o) {
    table.osc = o; table.edit = proc.tableForEdit(o); tableUndo.clear(); tableShownName = proc.tableName(o);
    table.frame = juce::jlimit(0, table.edit.count - 1, (int) std::lround(proc.raw(oscParam(o, oPos))->load() * (float) (table.edit.count - 1)));
    tableOsc->setCurrent(o, false);
    tableChanged();
}

void TenetEditor::tableStep(const std::function<void(TableEdit&, int)>& change) {
    table.begin(); change(table.edit, table.frame); table.frame = juce::jlimit(0, table.edit.count - 1, table.frame); table.done();
}

void TenetEditor::tableChanged() {
    tableUndoButton->setEnabled(!tableUndo.empty()); frameRemove->setEnabled(table.edit.count > 1); frameAdd->setEnabled(table.edit.count < Wavetable::kMaxFrames); frameBlend->setEnabled(table.edit.count > 2);
    frameStrip->repaint(); waveDraw->repaint(); harmonicBars->repaint(); content.repaint(tableNameArea); content.repaint(tableFrameArea);
}

void TenetEditor::importTable(int o) {
    chooser = std::make_unique<juce::FileChooser>("Import a wavetable, or any recording to make one from", juce::File(), "*.wav;*.aif;*.aiff;*.flac;*.mp3;*.ogg");
    juce::Component::SafePointer<TenetEditor> safe(this);
    chooser->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [safe, o](const juce::FileChooser& fc) {
        const juce::File f = fc.getResult();
        if (safe == nullptr || !f.existsAsFile()) return;
        const juce::String err = safe->proc.importWavetable(o, f);
        if (err.isNotEmpty()) juce::AlertWindow::showMessageBoxAsync(juce::MessageBoxIconType::WarningIcon, "The wavetable was not imported", err + ". Tenet reads WAV files at 16, 24 or 32 bit, and AIFF, FLAC, MP3 and Ogg recordings.");
    });
}

void TenetEditor::exportTable(int o) {
    chooser = std::make_unique<juce::FileChooser>("Export the wavetable (WAV, 2048 samples per frame)", juce::File::getSpecialLocation(juce::File::userDocumentsDirectory).getChildFile(juce::File::createLegalFileName(proc.tableName(o)) + ".wav"), "*.wav");
    juce::Component::SafePointer<TenetEditor> safe(this);
    chooser->launchAsync(juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles | juce::FileBrowserComponent::warnAboutOverwriting, [safe, o](const juce::FileChooser& fc) {
        const juce::File f = fc.getResult();
        if (safe == nullptr || f == juce::File()) return;
        const juce::String err = safe->proc.exportWavetable(o, f.withFileExtension("wav"));
        if (err.isNotEmpty()) juce::AlertWindow::showMessageBoxAsync(juce::MessageBoxIconType::WarningIcon, "The wavetable was not exported", err);
    });
}
