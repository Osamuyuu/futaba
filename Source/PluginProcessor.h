#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include <memory>
#include <utility>

#include "Engine.h"
#include "Masking.h"
#include "Params.h"
#include "Presets.h"

class FxAudioProcessor : public juce::AudioProcessor,
                         private fx::TrackingListener,
                         private juce::AudioProcessorValueTreeState::Listener,
                         private juce::AudioProcessorParameter::Listener,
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
    const juce::String getProgramName (int) override { return "Default"; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;
    juce::AudioProcessorParameter* getBypassParameter() const override;
    void updateTrackProperties (const TrackProperties&) override;

    fx::EngineParams readParams() const noexcept;
    bool isStereo() const noexcept { return getTotalNumOutputChannels() > 1; }

    // Undo history (message thread). It holds what the editor did to the sound settings and nothing else: every edit
    // of the editor is a parameter gesture and is written down the moment the gesture ends; what the host moves
    // (automation, a controller) has no gesture here. The switches presets and A/B leave alone (pid::isGlobal:
    // bypasses, solo, Delta, view settings) are left alone by Undo as well. A and B have a history each. The preset's
    // name goes with its settings; Copy is a step of the slot it is pressed in.
    void beginUserAction();          // on mouse down: the edits from here on are a new undo step
    void beginUserActionEarly();     // the same, from a component whose own mouseDown makes an edit: JUCE calls that
                                     // before the editor's mouse listener, which then does not begin another step
    bool takeEarlyBegin() noexcept { return std::exchange (earlyBegun, false); }
    int getUserActionCount() const noexcept { return userActions; }   // goes up with every beginUserAction()
    void endUserAction() noexcept { earlyBegun = false; }             // on mouse up
    bool canUndo() const { return history[abActive]->canUndo(); }
    bool canRedo() const { return history[abActive]->canRedo(); }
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
    void referencePicked() { pendingRefName = pendingRefId = {}; }   // the user chose one by hand: stop looking for the saved name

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

    // Masking detection analyses only while somebody can see it: the editor reports itself here.
    void editorOpened (bool open);

    /** What a band's dynamics are doing now, for the display (message thread): 0 while no audio is coming in, while the
        band is off and while the EQ is bypassed, when the engine's last value just stays where it was. displayLive is kept
        by the editor's timer. */
    float getShownBandDyn (int band, int stream) const noexcept
    {
        const bool working = displayLive && rawBand[band].on->load() > 0.5f && rEqByp->load() < 0.5f;
        return working ? engine.bandDynDb[band][stream].load (std::memory_order_relaxed) : 0.0f;
    }
    bool displayLive = true;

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
    void parameterValueChanged (int, float) override {}
    void parameterGestureChanged (int parameterIndex, bool starting) override;
    void handleAsyncUpdate() override;
    void updateMaskingFlag();
    void slotStateChanged();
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
    juce::String instanceName, trackName, pendingRefName, pendingRefId;
    juce::String instanceId { juce::Uuid().toString() };     // saved with the session
    std::atomic<bool> resetPending { false };

    // Tracking bypass on the audio thread: 5 ms fades instead of a jump in the middle of the audio
    enum class Track { off, goingOn, on, comingBack };
    Track track = Track::off;
    int trackPos = 0, trackFade = 240;

    // Undo: the parameters whose gesture is open, with the value they had when it began
    struct Edit { juce::AudioProcessorParameter* param; float before, after; };
    class Edits;
    class PresetStep;
    class CopyStep;
    void applyEdits (const std::vector<Edit>&, bool forward);
    std::unique_ptr<juce::UndoManager> history[2] { std::make_unique<juce::UndoManager>(), std::make_unique<juce::UndoManager>() };   // one per A/B slot
    std::vector<Edit> openEdits;
    int openGestures = 0, userActions = 0;
    bool applyingHistory = false, earlyBegun = false;

    std::atomic<bool> maskParamOn { false };
    std::atomic<int> editorsOpen { 0 };
    bool alwaysPublish = false;                   // the test hook reads masking detection without an editor
    std::vector<double> work[4];

    bool soundsLike (const juce::ValueTree& slot) const;
    juce::ValueTree abSlot[2];
    fx::PresetManager::Current abPreset[2];       // of the slot that is not active (the active one's: presets.getCurrent())
    int abActive = 0;
    juce::CriticalSection abLock;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (FxAudioProcessor)
};
