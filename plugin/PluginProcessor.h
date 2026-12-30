#pragma once
#include <juce_audio_utils/juce_audio_utils.h>
#include "../core/Engine.h"
#include "../core/Presets.h"
#include "../core/TableEdit.h"

// One oscillator's wavetable. The message thread owns it; the audio thread only ever sees `live`.
struct TableSlot {
    std::atomic<const tenet::Wavetable*> live{nullptr};
    std::unique_ptr<tenet::Wavetable> owned;
    bool user = false;
    juce::String name;
    std::vector<float> userFrames; // source frames of an imported table, kept so it can be saved with the state
    int userFrameCount = 0;
    int factoryIndex = -1;
    int generation = 0;
};

class TenetProcessor : public juce::AudioProcessor, private juce::Timer {
public:
    TenetProcessor();
    ~TenetProcessor() override;

    void prepareToPlay(double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported(const BusesLayout& layouts) const override;
    void processBlock(juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const juce::String getName() const override { return "Tenet"; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 12.0; }

    int getNumPrograms() override { return (int) tenet::factoryPatches().size(); }
    int getCurrentProgram() override { return currentProgram; }
    void setCurrentProgram(int index) override;
    const juce::String getProgramName(int index) override;
    void changeProgramName(int, const juce::String&) override {}

    void getStateInformation(juce::MemoryBlock& destData) override;
    void setStateInformation(const void* data, int sizeInBytes) override;

    // ---- used by the editor (message thread) ----
    juce::AudioProcessorValueTreeState apvts;
    tenet::Engine engine;
    // Tables are only ever freed on the message thread, so a pointer read there stays valid for the whole paint.
    const tenet::Wavetable* displayTable(int osc) const { const juce::ScopedLock sl(stateLock); return slots[osc].owned.get(); }
    juce::String tableName(int osc) const { const juce::ScopedLock sl(stateLock); return slots[osc].name; }
    bool tableIsUser(int osc) const { const juce::ScopedLock sl(stateLock); return slots[osc].user; }
    juce::String importWavetable(int osc, const juce::File& file); // returns an error message, empty on success
    juce::String exportWavetable(int osc, const juce::File& file) const; // the same: empty on success
    void stepTable(int osc, int delta);
    // For the wavetable page: the frames of an oscillator's table to work on, and the worked-on frames put in its place.
    tenet::TableEdit tableForEdit(int osc) const;
    void setEditedTable(int osc, const tenet::TableEdit& edit);
    juce::String patchName() const { const juce::ScopedLock sl(stateLock); return currentPatchName; }
    juce::StringArray userPatchNames() const;
    static juce::File userPatchFolder();
    juce::String saveUserPatch(const juce::String& name);
    bool loadUserPatch(const juce::String& name);
    void stepPatch(int delta);
    // Patterns are picked on their own. With keepPattern on, a sound only brings its pattern while there is none yet:
    // once one has run or been edited it stays as it is, on or off, whatever sound is chosen.
    void loadPattern(int index);
    void stepPattern(int delta);
    int patternIndex() const;           // -1 once the grid or its settings have been edited
    juce::String patternName() const;
    // The fixed sequence that is playing instead of the grid, or null.
    const tenet::Phrase* phrase() const { const auto& all = tenet::phrases(); const int i = (int) rawParams[(size_t) tenet::pPhrase]->load(); return i >= 1 && i <= (int) all.size() ? &all[(size_t) (i - 1)] : nullptr; }
    void selectTable(int osc, int index);
    std::atomic<bool> keepPattern{true}; // saved with the state
    // MPE: one note per MIDI channel, each with its own bend (48 semitones, as controllers send it), pressure and slide.
    // Saved with the state, and not changed by choosing a sound.
    std::atomic<bool> mpe{false};
    static constexpr float kMpeBendRange = 48.0f;
    bool supportsMPE() const override { return true; }
    tenet::ImportNote lastImport; // how the last imported file was read (message thread)
    std::atomic<bool> patternOwned{false}; // a pattern has run or been edited here; saved with the state
    std::atomic<int> uiPage{0};            // 0 sound, 1 pattern; lasts while the plugin is loaded
    std::atomic<float>* raw(int paramId) const { return rawParams[(size_t) paramId]; }
    juce::RangedAudioParameter* param(int paramId) const { return ranged[(size_t) paramId]; }
    void setParam(int paramId, float realValue);
    // The matrix, one routing at a time. addRoute gives the slot it used, the one already there for the pair, or -1 when all are taken.
    int addRoute(int src, int dst);
    void removeRoute(int slot);
    int findRoute(int src, int dst) const; // src msNone finds the last routing to dst; -1 when there is none

    // scope and meters, written by the audio thread
    static constexpr int kScopeSize = 4096;
    float scope[kScopeSize] = {};
    std::atomic<int> scopeWrite{0};
    std::atomic<float> meterL{0}, meterR{0};
    std::atomic<int> uiTheme{0}; // 0 night, 1 day; saved with the state

    static juce::AudioProcessorValueTreeState::ParameterLayout createLayout();

private:
    void timerCallback() override;
    bool holdsPattern() const { return keepPattern.load() && (patternOwned.load() || rawParams[(size_t) tenet::pArpOn]->load() > 0.5f); }
    void install(int osc, std::unique_ptr<tenet::Wavetable> wt, bool user, const juce::String& name, int factoryIndex);
    void installFactorySync(int osc, int index);
    void requestFactory(int osc, int index);
    void collectGarbage(bool force);
    juce::ValueTree buildState();
    void applyState(const juce::ValueTree& state);

    TableSlot slots[tenet::kNumOscs];
    std::vector<std::atomic<float>*> rawParams;
    std::vector<juce::RangedAudioParameter*> ranged;
    int currentProgram = 0, lastPattern = 0;
    juce::String currentPatchName{"Init"};
    std::atomic<int> pendingProgram{-1};
    bool mpeWas = false; // audio thread

    struct Retired { std::unique_ptr<tenet::Wavetable> wt; uint32_t block; };
    std::vector<Retired> retired;
    std::atomic<uint32_t> blockCounter{0}, lastBlockMs{0};

    struct Ready { int osc, generation, factoryIndex; std::unique_ptr<tenet::Wavetable> wt; };
    // Hosts may call setStateInformation off the message thread; this guards the table slots and patch name.
    // The audio thread never takes it.
    juce::CriticalSection stateLock;
    juce::CriticalSection readyLock;
    std::vector<Ready> ready;
    juce::ThreadPool pool{1};
    bool restoring = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(TenetProcessor)
};
