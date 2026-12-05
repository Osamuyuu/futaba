#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "Engine.h"
#include "Masking.h"
#include "Params.h"
#include "Presets.h"

class FxAudioProcessor : public juce::AudioProcessor,
                         private fx::TrackingListener,
                         private juce::AudioProcessorValueTreeState::Listener,
                         private juce::AsyncUpdater
{
public:
    FxAudioProcessor();
    ~FxAudioProcessor() override;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;
    void reset() override;
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    void processBlock (juce::AudioBuffer<double>&, juce::MidiBuffer&) override;
    bool supportsDoublePrecisionProcessing() const override { return true; }

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return JucePlugin_Name; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;
    juce::AudioProcessorParameter* getBypassParameter() const override;
    void updateTrackProperties (const TrackProperties&) override;

    fx::EngineParams readParams() const noexcept;
    bool isStereo() const noexcept { return getTotalNumOutputChannels() > 1; }

    // Undo history (message thread). The state tree, and with it the undo history, only learns of parameter
    // changes when JUCE's timer copies them over (every 20 to 500 ms). These write them down at once, so an
    // edit is in the history the moment it ends and cannot slip into the next step or be missed by Undo.
    void flushEdits();
    void beginUserAction();          // on mouse down: finish what is pending, start a new undo step
    int getUserActionCount() const noexcept { return userActions; }   // goes up with every beginUserAction()
    void endUserAction();            // on mouse up: the edit just made is now undoable
    void undo();
    void redo();

    // A/B comparison (message thread)
    int getActiveSlot() const noexcept { return abActive; }
    void selectSlot (int slot);
    void copyActiveToOther();

    // masking detection: this instance in the process-wide table
    int getSlotIndex() const noexcept { return slotIndex; }
    juce::String getDisplayName() const;                 // the host's track name if it gave one, else the instance name
    juce::String getInstanceName() const { return instanceName; }
    bool hasTrackName() const { return trackName.isNotEmpty(); }
    void setInstanceName (const juce::String&);
    void resolvePendingReference();                      // message thread: a saved reference name -> slot
    void referencePicked() { pendingRefName = {}; }      // the user chose one by hand: stop looking for the saved name

    /** Level Match: what the plug-in does to the loudness right now (dB, K-weighted, the last 3 s or so), and whether
        there is enough signal to tell. applyLevelMatch() moves both Output gains by the opposite amount. */
    bool getLoudnessChange (float& db) const noexcept;
    bool applyLevelMatch();
    /** Reads what masking detection compares: own pre / post levels and the reference's levels.
        False if no (live) reference is selected. */
    bool getMaskingInputs (float* ownPre, float& tonPre, float* ownPost, float& tonPost, float* ref, float& tonRef,
                           bool averaged = false) const;

    // tracking bypass (all instances in the process)
    void setTrackingBypass (bool on);

    juce::UndoManager undoManager;
    juce::AudioProcessorValueTreeState apvts;
    fx::Engine engine;
    fx::PresetManager presets;

    std::atomic<int> soloBand { -1 }, soloBandSrc { fx::TriBoth };
    std::atomic<juce::uint32> blockCount { 0 };
    std::atomic<int> scChannels { 0 };

    // editor state kept with the session
    int uiWidth = 1240, uiHeight = 780;
    int uiZoom = 1;                 // plot range: 0..3 = +-6 / 12 / 18 / 30 dB
    int uiPanel = 0;                // 0 EQ, 1 Pan
    bool uiCollapsed = false;
    int uiDynOpen = 0;              // bit per band: dynamics popout open
    bool uiGdOpen = false;
    int uiCurveGroup = 5;           // 0 Main, 1 Mid, 2 Side, 3 Left, 4 Right, 5 View All

private:
    template <typename Float> void processAny (juce::AudioBuffer<Float>&);
    void trackingBypassChanged (bool on) override;
    void parameterChanged (const juce::String& id, float value) override;
    void handleAsyncUpdate() override;
    void publishName();
    void writeDiagnostics();

    struct BandRaw
    {
        std::atomic<float>* on = nullptr; std::atomic<float>* type = nullptr; std::atomic<float>* slope = nullptr;
        std::atomic<float>* freq = nullptr; std::atomic<float>* freq2 = nullptr;
        std::atomic<float>* g[2] {}; std::atomic<float>* q[2] {}; std::atomic<float>* r[2] {}; std::atomic<float>* th[2] {};
        std::atomic<float>* ra[2] {}; std::atomic<float>* at[2] {}; std::atomic<float>* rl[2] {}; std::atomic<float>* pan[2] {};
        std::atomic<float>* nsrc = nullptr; std::atomic<float>* dyn = nullptr; std::atomic<float>* key = nullptr;
        std::atomic<float>* kw = nullptr; std::atomic<float>* pmode = nullptr;
    };
    BandRaw rawBand[fx::kNumBands];
    std::atomic<float>* rSource = nullptr; std::atomic<float>* rSep = nullptr; std::atomic<float>* rDecay = nullptr;
    std::atomic<float>* rSmooth = nullptr; std::atomic<float>* rSolo = nullptr;
    std::atomic<float>* rGdOn = nullptr; std::atomic<float>* rGdPre = nullptr; std::atomic<float>* rGdKey = nullptr;
    std::atomic<float>* rGd[6][2] {};      // r th kn ra at rl
    std::atomic<float>* rOut[2] {}; std::atomic<float>* rPhase = nullptr; std::atomic<float>* rMpMode = nullptr;
    std::atomic<float>* rMp[2] {}; std::atomic<float>* rScl[2] {};
    std::atomic<float>* rBypass = nullptr; std::atomic<float>* rEqByp = nullptr; std::atomic<float>* rDelta = nullptr;
    std::atomic<float>* rMaskRef = nullptr;

    int slotIndex = -1;
    juce::String instanceName, trackName, pendingRefName;
    std::atomic<bool> wasTracking { false }, resetPending { false };
    int userActions = 0;
    std::vector<double> work[4];

    juce::ValueTree abSlot[2];
    int abActive = 0;
    juce::CriticalSection abLock;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (FxAudioProcessor)
};
