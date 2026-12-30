#pragma once
#include "Views.h"
#include "TableViews.h"

class TenetEditor : public juce::AudioProcessorEditor, private juce::Timer {
public:
    explicit TenetEditor(TenetProcessor&);
    ~TenetEditor() override;
    void resized() override;
    void paint(juce::Graphics&) override;
    void mouseDown(const juce::MouseEvent&) override { if (isFullScreen()) setFullScreen(false); }
    void setFullScreen(bool on);
    bool isFullScreen() const { return full != nullptr && content.getParentComponent() == full.get(); }

    // One fixed panel, scaled as a whole, with two pages under one header.
    // Sound has four bands: oscillators, mix and voice, shaping, routing. Pattern has the list, the grid and its settings.
    static constexpr int kW = 1180, kH = 760, kB1 = 44, kB2 = 302, kB3 = 414, kB4 = 580;
    static constexpr int kPatX = 268, kPatY = 564; // where the pattern page is ruled
    enum Page { kSound, kPattern, kBoth, kTable }; // the wavetable page is opened from an oscillator, not from the header
    void showPage(int index);
    void openTable(int osc);
    void refresh() { timerCallback(); } // what the timer does, now

private:
    struct Content : juce::Component, juce::DragAndDropContainer {
        TenetEditor& ed;
        explicit Content(TenetEditor& e) : ed(e) {}
        void paint(juce::Graphics& g) override { ed.paintContent(g); }
        bool keyPressed(const juce::KeyPress& k) override { if (k != juce::KeyPress::escapeKey || ed.page != kTable) return false; ed.pageTabs->setCurrent(kSound, true); return true; }
        void mouseDown(const juce::MouseEvent& e) override { 
            if (ed.patchNameArea.contains(e.getPosition())) ed.showPatchMenu();
            else if (ed.patternNameArea.contains(e.getPosition())) ed.showPatternMenu();
            else if (ed.page == kSound) for (int o = 0; o < tenet::kNumOscs; ++o) if (ed.osc[o].nameArea.contains(e.getPosition())) ed.showTableMenu(o);
        }
    };
    // Covers the display with the panel. The panel itself moves across, so nothing is built twice.
    struct FullScreen : juce::Component {
        TenetEditor& ed;
        juce::TooltipWindow tips{this, 700};
        explicit FullScreen(TenetEditor& e) : ed(e) { setOpaque(true); setWantsKeyboardFocus(true); setTitle("Tenet"); }
        void paint(juce::Graphics& g) override { g.fillAll(ed.look.pal.bg); }
        void resized() override { ed.fitContent(getLocalBounds()); }
        bool keyPressed(const juce::KeyPress& k) override { if (k != juce::KeyPress::escapeKey) return false; ed.setFullScreen(false); return true; }
    };
    void fitContent(juce::Rectangle<int> area);
    void paintContent(juce::Graphics&);
    void timerCallback() override;
    void build();
    void layout();
    void applyTheme();
    void showPatchMenu();
    void showPatternMenu();
    void showTableMenu(int osc);
    void showAbout();
    void savePatchDialog();
    void importTable(int osc);
    void exportTable(int osc);
    void showEnv(int index);
    void showLfo(int index);
    void newPattern();
    void route(int src, int dst);

    template <typename T, typename... Args> T* add(Args&&... args) { auto* c = new T(std::forward<Args>(args)...); owned.add(c); (building == kSound ? soundPage : building == kPattern ? patternPage : building == kTable ? tablePage : content).addAndMakeVisible(c); return c; }
    ui::Bar* bar(int param, const juce::String& label, ui::Role role = ui::Role::Text, int dest = 0, int labelW = 66, int valueW = 52) {
        auto* b = add<ui::Bar>(proc, param, label, role, dest, labelW, valueW); bars.add(b);
        b->onDrop = [this](int src, int dst) { route(src, dst); }; return b;
    }
    void caption(const juce::String& text, juce::Rectangle<int> area, bool heading = false) { captions.push_back({text, area, heading, building}); }
    void rule(juce::Rectangle<int> area) { rules.push_back({area, building}); }

    TenetProcessor& proc;
    ui::Look look;
    Content content{*this};
    juce::Component soundPage, patternPage, tablePage; // each covers the content, so everything is placed in its coordinates
    Page building = kBoth; int page = kSound;
    std::unique_ptr<FullScreen> full;
    juce::OwnedArray<juce::Component> owned;
    juce::Array<ui::Bar*> bars;
    juce::TooltipWindow tooltips{this, 700};
    std::unique_ptr<juce::FileChooser> chooser;

    ui::IconButton *patchPrev = nullptr, *patchNext = nullptr, *patchSave = nullptr, *generate = nullptr, *patternPrev = nullptr, *patternNext = nullptr, *fullButton = nullptr;
    ui::Brand* brand = nullptr; ui::Switch* keepPattern = nullptr;
    juce::Rectangle<int> patchNameArea, patternNameArea;
    ui::Tabs *themeTabs = nullptr, *pageTabs = nullptr; ui::PatternList* patterns = nullptr;
    ui::ScopeView* scope = nullptr; ui::FxOrderView* fxOrder = nullptr;
    struct OscUi { ui::Switch* on; ui::IconButton *prev, *next, *import, *edit; ui::Choice* warpMode; ui::RibbonView* view; ui::Bar* k[12]; juce::Rectangle<int> nameArea; juce::String shownName; } osc[tenet::kNumOscs] = {};
    ui::Choice* cPlays = nullptr; ui::Switch* cAlone = nullptr;
    ui::Switch *subOn = nullptr, *noiseOn = nullptr; ui::Choice *subShape = nullptr, *noiseType = nullptr, *voiceMode = nullptr;
    ui::Bar *mixK[8] = {}, *macro[tenet::kNumMacros] = {}, *master = nullptr;
    ui::Switch *arpOn = nullptr, *arpLatch = nullptr; ui::Choice *arpMode = nullptr, *arpRate = nullptr, *arpStyle = nullptr, *arpKey = nullptr, *arpReach = nullptr; ui::Bar* arpK[5] = {}; ui::StepGrid* grid = nullptr;
    ui::Switch* fltOn = nullptr; ui::Choice* fltType = nullptr; ui::FilterView* fltView = nullptr; ui::Bar* fltK[5] = {};
    ui::Tabs* fltTabs = nullptr; ui::Switch *flt2On = nullptr, *fltRoute = nullptr, *mpeSwitch = nullptr; ui::Choice* flt2Type = nullptr; ui::Bar* flt2K[4] = {};
    void showFilter(int index);
    ui::Tabs* envTabs = nullptr; ui::EnvView* envView = nullptr; ui::Bar* envK[tenet::kNumEnvs][6] = {};
    ui::Tabs* lfoTabs = nullptr; ui::LfoView* lfoView = nullptr;
    struct LfoUi { ui::Choice *shape, *div; ui::Bar* rate; ui::Switch *sync, *retrig, *once; } lfo[tenet::kNumLfos] = {};
    struct SlotUi { ui::Choice *src, *dst; ui::AmountBar* amt; } slot[tenet::kNumSlots] = {};
    ui::Switch *distOn = nullptr, *chOn = nullptr, *dlOn = nullptr, *rvOn = nullptr, *dlSync = nullptr, *dlPing = nullptr;
    ui::Choice *dlDiv = nullptr, *distType = nullptr; ui::Bar *squash = nullptr, *eqLow = nullptr, *eqHigh = nullptr; ui::Bar* fxK[11] = {}; ui::Bar* dlTime = nullptr;

    // ---- the wavetable page ----
    ui::TableSession table; std::vector<tenet::TableEdit> tableUndo; juce::String tableShownName; juce::Rectangle<int> tableNameArea, tableFrameArea;
    ui::Tabs* tableOsc = nullptr; ui::FrameStrip* frameStrip = nullptr; ui::WaveDraw* waveDraw = nullptr; ui::HarmonicBars* harmonicBars = nullptr;
    juce::Array<ui::WordButton*> tableWords; // in the order they are built: 4 for the table, 4 for frames, 8 for the wave
    ui::WordButton *tableUndoButton = nullptr, *frameRemove = nullptr, *frameAdd = nullptr, *frameBlend = nullptr;
    void loadTable(int osc);
    void tableStep(const std::function<void(tenet::TableEdit&, int)>& change); // one whole change: kept for Undo, made, and sent to the oscillator
    void tableChanged();

    juce::String shownPatch, shownPattern; bool shownArpOn = false; int dragging = 0; uint32_t matrixHash = 0, patternSeed = 1; int shownVoices = -1;
    struct Rule { juce::Rectangle<int> area; Page page; }; std::vector<Rule> rules; // hairlines between sections
    struct Caption { juce::String text; juce::Rectangle<int> area; bool heading; Page page; }; std::vector<Caption> captions;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(TenetEditor)
};
