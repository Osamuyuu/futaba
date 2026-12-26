#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <algorithm>
#include <cmath>

using namespace fx;

namespace
{
    juce::String diagnosticsDir()
    {
        return juce::SystemStats::getEnvironmentVariable (juce::String (JucePlugin_Name).toUpperCase() + "_DIAG_DIR", {});
    }

    // The preset a slot's settings came from. Up to 1.1.1 there was one name for both slots, and nothing about where it is from.
    const char* const kPresetFrom[] = { "factory", "user", "file" };

    void writePreset (juce::XmlElement& e, const PresetManager::Current& c)
    {
        e.setAttribute ("presetName", c.name);
        e.setAttribute ("presetFrom", kPresetFrom[c.origin]);
    }

    PresetManager::Current readPreset (const juce::XmlElement& e, const PresetManager& presets)
    {
        auto c = presets.findByName (e.getStringAttribute ("presetName"));
        for (auto o : { PresetManager::Current::factory, PresetManager::Current::user, PresetManager::Current::elsewhere })
            if (e.getStringAttribute ("presetFrom") == kPresetFrom[o])
                c.origin = o;
        return c;
    }
}

//==============================================================================
/** One step of the undo history or a part of one: parameters with the value before and after. It is made when the
    edit has already happened, so the first perform() (UndoManager calls it when the action is added) does nothing. */
class FxAudioProcessor::Edits : public juce::UndoableAction
{
public:
    Edits (FxAudioProcessor& p, std::vector<Edit> e) : owner (p), edits (std::move (e)) {}
    bool perform() override
    {
        if (std::exchange (done, true))
            owner.applyEdits (edits, true);
        return true;
    }
    bool undo() override
    {
        owner.applyEdits (edits, false);
        return true;
    }

private:
    FxAudioProcessor& owner;
    std::vector<Edit> edits;
    bool done = false;
};

/** The part of a preset load that is no parameter: which preset the box shows and Save writes over. */
class FxAudioProcessor::PresetStep : public juce::UndoableAction
{
public:
    PresetStep (FxAudioProcessor& p, const PresetManager::Current& b, const PresetManager::Current& a) : owner (p), before (b), after (a) {}
    bool perform() override { owner.presets.setCurrent (after); return true; }
    bool undo() override    { owner.presets.setCurrent (before); return true; }

private:
    FxAudioProcessor& owner;
    const PresetManager::Current before, after;
};

/** Copy to the other slot. What is overwritten there (settings, preset name, its own history) is kept in here and
    changes places with the copy on every Undo and Redo, so nothing done in either of them gets lost. */
class FxAudioProcessor::CopyStep : public juce::UndoableAction
{
public:
    explicit CopyStep (FxAudioProcessor& p) : owner (p), slot (1 - p.abActive), state (p.apvts.copyState()), preset (p.presets.getCurrent()) {}
    bool perform() override { exchange(); return true; }
    bool undo() override    { exchange(); return true; }

private:
    void exchange()
    {
        {
            const juce::ScopedLock sl (owner.abLock);
            std::swap (owner.abSlot[slot], state);
            std::swap (owner.abPreset[slot], preset);
        }
        std::swap (owner.history[slot], history);
        owner.slotStateChanged();
    }

    FxAudioProcessor& owner;
    const int slot;
    juce::ValueTree state;
    PresetManager::Current preset;
    std::unique_ptr<juce::UndoManager> history { std::make_unique<juce::UndoManager>() };
};

//==============================================================================
FxAudioProcessor::FxAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput ("Input", juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)
                          .withInput ("Sidechain", juce::AudioChannelSet::stereo(), false)),
      apvts (*this, nullptr, "STATE", createParameterLayout()),      // (no UndoManager: it would record the host's changes too)
      presets (apvts)
{
    auto raw = [this] (const juce::String& id) { return apvts.getRawParameterValue (id); };
    for (int b = 0; b < kNumBands; ++b)
    {
        auto& r = rawBand[b];
        auto id = [b] (const char* w) { return pid::band (b, w); };
        r.on = raw (id ("on"));       r.type = raw (id ("type"));   r.slope = raw (id ("slope"));
        r.freq = raw (id ("freq"));   r.freq2 = raw (id ("freq2"));
        r.g[0] = raw (id ("gT"));     r.g[1] = raw (id ("gN"));     r.q[0] = raw (id ("qT"));     r.q[1] = raw (id ("qN"));
        r.r[0] = raw (id ("rT"));     r.r[1] = raw (id ("rN"));     r.th[0] = raw (id ("thT"));   r.th[1] = raw (id ("thN"));
        r.ra[0] = raw (id ("raT"));   r.ra[1] = raw (id ("raN"));   r.at[0] = raw (id ("atT"));   r.at[1] = raw (id ("atN"));
        r.rl[0] = raw (id ("rlT"));   r.rl[1] = raw (id ("rlN"));   r.pan[0] = raw (id ("pT"));   r.pan[1] = raw (id ("pN"));
        r.nsrc = raw (id ("nsrc"));   r.dyn = raw (id ("dyn"));     r.key = raw (id ("key"));     r.kw = raw (id ("kw"));
        r.pmode = raw (id ("pmode"));
    }
    rSource = raw (pid::source); rSep = raw (pid::sep); rDecay = raw (pid::decay); rSmooth = raw (pid::smooth); rSolo = raw (pid::solo);
    rGdOn = raw (pid::gdOn); rGdPre = raw (pid::gdPre); rGdKey = raw (pid::gdKey);
    const char* gdNames[6] = { "r", "th", "kn", "ra", "at", "rl" };
    for (int k = 0; k < 6; ++k)
        for (int s = 0; s < 2; ++s)
            rGd[k][s] = raw (pid::gd (gdNames[k], s));
    rOut[0] = raw (pid::outT); rOut[1] = raw (pid::outN); rPhase = raw (pid::phase); rMpMode = raw (pid::mpmode);
    rMp[0] = raw (pid::mpT); rMp[1] = raw (pid::mpN); rScl[0] = raw (pid::sclT); rScl[1] = raw (pid::sclN);
    rBypass = raw (pid::bypass); rEqByp = raw (pid::eqbyp); rMaskRef = raw (pid::maskRef); rDelta = raw (pid::delta);

    auto& reg = Registry::get();
    reg.addListener (this);
    slotIndex = reg.acquire();
    instanceName = juce::String (JucePlugin_Name) + " " + juce::String (slotIndex >= 0 ? slotIndex + 1 : reg.getNumInstances());
    publishName();
    reg.claimId (slotIndex, instanceId);
    alwaysPublish = diagnosticsDir().isNotEmpty();
    if (slotIndex >= 0)
        engine.setPublishSlot (&reg.slot (slotIndex));

    apvts.addParameterListener (pid::trkbyp, this);
    apvts.addParameterListener (pid::maskOn, this);
    if (reg.isTrackingBypassed())
        if (auto* p = apvts.getParameter (pid::trkbyp))
            p->setValueNotifyingHost (1.0f);
    for (auto* p : getParameters())
        p->addListener (this);
    presets.onLoaded = [this] (const PresetManager::Current& before)
    {
        history[abActive]->perform (new PresetStep (*this, before, presets.getCurrent()));
    };
}

FxAudioProcessor::~FxAudioProcessor()
{
    Registry::get().removeListener (this);
    for (auto* p : getParameters())
        p->removeListener (this);
    cancelPendingUpdate();
    apvts.removeParameterListener (pid::trkbyp, this);
    apvts.removeParameterListener (pid::maskOn, this);
    Registry::get().release (slotIndex);
}

//==============================================================================
EngineParams FxAudioProcessor::readParams() const noexcept
{
    auto f = [] (const std::atomic<float>* a, double def = 0.0) { return a != nullptr ? (double) a->load (std::memory_order_relaxed) : def; };
    auto i = [] (const std::atomic<float>* a, int def = 0) { return a != nullptr ? juce::roundToInt (a->load (std::memory_order_relaxed)) : def; };

    EngineParams p;
    p.source = i (rSource);
    p.separation = f (rSep) * 0.01;
    p.decay = f (rDecay) * 0.01;
    p.smoothing = f (rSmooth);
    p.solo = i (rSolo);
    for (int b = 0; b < kNumBands; ++b)
    {
        const auto& r = rawBand[b];
        auto& B = p.band[b];
        B.on = f (r.on) > 0.5;
        B.type = i (r.type, Peak);
        B.slope = i (r.slope, 1);
        B.freq[0] = f (r.freq, 1000.0);
        B.freq[1] = r.freq2 != nullptr ? f (r.freq2) : B.freq[0];
        for (int s = 0; s < 2; ++s)
        {
            B.gain[s] = f (r.g[s]);
            B.q[s] = f (r.q[s], 1.0);
            B.range[s] = f (r.r[s]);
            B.thresh[s] = f (r.th[s], -30.0);
            B.ratio[s] = f (r.ra[s], 2.0);
            B.attack[s] = f (r.at[s]);
            B.release[s] = f (r.rl[s]);
            B.pan[s] = f (r.pan[s]) * 0.01;
        }
        B.notchSrc = i (r.nsrc, SrcBoth);
        B.dyn = i (r.dyn);
        B.key = i (r.key);
        B.keyWidth = i (r.kw);
        B.panMode = i (r.pmode);
    }
    p.gdOn = i (rGdOn);
    p.gdPost = i (rGdPre) == 1;
    p.gdKey = i (rGdKey);
    for (int s = 0; s < 2; ++s)
    {
        p.gdRange[s] = f (rGd[0][s]);   p.gdThresh[s] = f (rGd[1][s]);  p.gdKnee[s] = f (rGd[2][s]);
        p.gdRatio[s] = f (rGd[3][s]);   p.gdAttack[s] = f (rGd[4][s]);  p.gdRelease[s] = f (rGd[5][s]);
        p.outDb[s] = f (rOut[s]);
        p.masterPan[s] = f (rMp[s]) * 0.01;
        p.scale[s] = f (rScl[s]) * 0.01;
    }
    p.phase = f (rPhase) > 0.5;
    p.masterMs = i (rMpMode) == 1;
    p.bypass = f (rBypass) > 0.5;
    p.eqBypass = f (rEqByp) > 0.5;
    p.delta = f (rDelta) > 0.5;
    p.soloBand = soloBand.load (std::memory_order_relaxed);
    p.soloBandSrc = soloBandSrc.load (std::memory_order_relaxed);
    return p;
}

void FxAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    const int nCh = juce::jlimit (1, 2, getTotalNumOutputChannels());
    engine.prepare (sampleRate, nCh);
    engine.setParams (readParams());
    engine.reset();
    for (auto& w : work)
        w.assign ((size_t) juce::jmax (4096, samplesPerBlock), 0.0);
    const bool tracking = Registry::get().isTrackingBypassed();
    track = tracking ? Track::on : Track::off;
    trackPos = 0;
    trackFade = juce::jmax (1, juce::roundToInt (sampleRate * 0.005));
    setLatencySamples (tracking ? 0 : engine.getLatency());
}

void FxAudioProcessor::releaseResources()
{
    writeDiagnostics();
}

// Hosts call this to say "what comes next has nothing to do with what came before" (AU Reset, VST3 when
// processing stops). The look-ahead and the filters are emptied by the audio thread before its next block.
void FxAudioProcessor::reset()
{
    resetPending.store (true);
}

bool FxAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto in = layouts.getMainInputChannelSet();
    const auto out = layouts.getMainOutputChannelSet();
    if (in != out)
        return false;
    if (out != juce::AudioChannelSet::mono() && out != juce::AudioChannelSet::stereo())
        return false;
    if (layouts.inputBuses.size() > 1)
    {
        const auto sc = layouts.getChannelSet (true, 1);
        if (! sc.isDisabled() && sc != juce::AudioChannelSet::mono() && sc != juce::AudioChannelSet::stereo())
            return false;
    }
    return true;
}

template <typename Float>
void FxAudioProcessor::processAny (juce::AudioBuffer<Float>& buffer)
{
    juce::ScopedNoDenormals noDenormals;

    const int n = buffer.getNumSamples();
    auto mainIn = getBusBuffer (buffer, true, 0);
    auto main = getBusBuffer (buffer, false, 0);
    for (int c = mainIn.getNumChannels(); c < main.getNumChannels(); ++c)
        main.clear (c, 0, n);
    const int nCh = juce::jmin (2, main.getNumChannels());
    if (nCh <= 0 || n <= 0)
        return;
    if (work[0].empty())        // not prepared: the input goes through as it is
        return;

    // Tracking bypass: every instance passes its input straight through, with no latency. Going there, the processed
    // signal fades into the input over 5 ms. Coming back, the input fades out while the signal fades into the empty
    // engine, where it comes out again one latency later. (The displays get no new audio meanwhile: they fall.)
    if (Registry::get().isTrackingBypassed())
    {
        if (track == Track::on)
            return;
        if (track != Track::goingOn)
        {
            track = Track::goingOn;
            trackPos = 0;
        }
    }
    else if (track == Track::on || track == Track::goingOn)
    {
        track = Track::comingBack;
        trackPos = 0;
        engine.reset();
    }
    if (resetPending.exchange (false))
        engine.reset();

    int nSc = 0;
    juce::AudioBuffer<Float> scBuf;
    if (auto* bus = getBus (true, 1); bus != nullptr && bus->isEnabled())
    {
        scBuf = getBusBuffer (buffer, true, 1);
        nSc = juce::jmin (2, scBuf.getNumChannels());
    }
    scChannels.store (nSc, std::memory_order_relaxed);
    if (slotIndex >= 0)
        Registry::get().slot (slotIndex).hasSidechain.store (nSc > 0, std::memory_order_relaxed);

    engine.setParams (readParams());
    engine.setPublishing (Registry::get().anyMaskingOn());

    // One NaN or infinity would stay in the split's history and in every filter for good, and a value beyond
    // any real signal overflows the single-precision spectrum the same way: such samples are taken as silence
    // or held to +-1e6 (120 dB over full scale) before anything else sees them.
    auto clean = [] (Float v) noexcept
    {
        const double d = (double) v;
        return std::isfinite (d) ? juce::jlimit (-1.0e6, 1.0e6, d) : 0.0;
    };

    // how far the tracking bypass fade is at sample k from trackPos: 0..1, without a corner at either end
    auto faded = [this] (int k) noexcept
    {
        const double x = juce::jmin (1.0, (double) (trackPos + k) / trackFade);
        return x * x * (3.0 - 2.0 * x);
    };

    const int cap = (int) work[0].size();
    for (int pos = 0; pos < n; pos += cap)
    {
        const int len = juce::jmin (cap, n - pos);
        double* io[2] = { work[0].data(), work[1].data() };
        const double* sc[2] = { work[2].data(), work[3].data() };
        for (int c = 0; c < nCh; ++c)
        {
            const Float* src = main.getReadPointer (c) + pos;
            for (int k = 0; k < len; ++k)
                io[c][k] = clean (src[k]);
            if (track == Track::comingBack)
                for (int k = 0; k < len && trackPos + k < trackFade; ++k)
                    io[c][k] *= faded (k);
        }
        for (int c = 0; c < nSc; ++c)
        {
            const Float* src = scBuf.getReadPointer (c) + pos;
            for (int k = 0; k < len; ++k)
                work[2 + c][(size_t) k] = clean (src[k]);
        }
        engine.process (io, len, sc, nSc);

        // Nothing in the engine should be able to make a NaN out of a clean input. If something does (a value that is
        // no number in a damaged session, say), it must not stay in the filters: silence and a fresh start.
        bool finite = true;
        for (int c = 0; c < nCh; ++c)
            for (int k = 0; k < len; ++k)
                finite = finite && std::isfinite (io[c][k]);
        if (! finite)
        {
            engine.reset();
            for (int c = 0; c < nCh; ++c)
                std::fill (io[c], io[c] + len, 0.0);
        }

        for (int c = 0; c < nCh; ++c)
        {
            Float* dst = main.getWritePointer (c) + pos;     // (still holds the input)
            if (track == Track::off)
            {
                for (int k = 0; k < len; ++k)
                    dst[k] = (Float) io[c][k];
            }
            else
            {
                for (int k = 0; k < len; ++k)
                {
                    const double g = faded (k);
                    if (track == Track::goingOn)
                    {
                        if (g < 1.0)
                            dst[k] = (Float) (io[c][k] * (1.0 - g) + clean (dst[k]) * g);
                    }
                    else
                    {
                        dst[k] = (Float) (g < 1.0 ? io[c][k] + clean (dst[k]) * (1.0 - g) : io[c][k]);
                    }
                }
            }
        }
        if (track != Track::off)
        {
            trackPos += len;
            if (trackPos >= trackFade)
            {
                if (track == Track::goingOn)
                {
                    track = Track::on;       // the rest of this block is the input already
                    break;
                }
                track = Track::off;
            }
        }
    }
    blockCount.fetch_add (1);
}

void FxAudioProcessor::processBlock (juce::AudioBuffer<float>& b, juce::MidiBuffer&)  { processAny (b); }
void FxAudioProcessor::processBlock (juce::AudioBuffer<double>& b, juce::MidiBuffer&) { processAny (b); }

juce::AudioProcessorParameter* FxAudioProcessor::getBypassParameter() const
{
    return apvts.getParameter (pid::bypass);
}

juce::AudioProcessorEditor* FxAudioProcessor::createEditor()
{
    return new FxAudioProcessorEditor (*this);
}

//==============================================================================
void FxAudioProcessor::parameterChanged (const juce::String& id, float value)
{
    if (id == pid::trkbyp)
    {
        Registry::get().setTrackingFlag (value > 0.5f);    // audio follows at once
        triggerAsyncUpdate();                              // latency + the other instances on the message thread
    }
    else if (id == pid::maskOn)
    {
        maskParamOn.store (value > 0.5f);
        updateMaskingFlag();
    }
}

// One instance with Masking on makes every instance analyse its audio. Masking is saved with the session: without an
// editor to show it in, that work would go on in every instance for nobody.
void FxAudioProcessor::updateMaskingFlag()
{
    if (slotIndex >= 0)
        Registry::get().slot (slotIndex).maskingOn.store (maskParamOn.load() && (alwaysPublish || editorsOpen.load() > 0));
}

void FxAudioProcessor::editorOpened (bool open)
{
    editorsOpen.fetch_add (open ? 1 : -1);
    updateMaskingFlag();
}

void FxAudioProcessor::handleAsyncUpdate()
{
    Registry::get().broadcastTracking (Registry::get().isTrackingBypassed());
}

void FxAudioProcessor::setTrackingBypass (bool on)
{
    Registry::get().broadcastTracking (on);
}

void FxAudioProcessor::trackingBypassChanged (bool on)
{
    if (auto* p = apvts.getParameter (pid::trkbyp))
        if ((p->getValue() > 0.5f) != on)
            p->setValueNotifyingHost (on ? 1.0f : 0.0f);
    setLatencySamples (on ? 0 : engine.getLatency());
}

//==============================================================================
void FxAudioProcessor::publishName()
{
    Registry::get().setName (slotIndex, getDisplayName());
}

juce::String FxAudioProcessor::getDisplayName() const
{
    return trackName.isNotEmpty() ? trackName : instanceName;
}

void FxAudioProcessor::setInstanceName (const juce::String& n)
{
    const auto t = n.trim();
    if (t.isNotEmpty())
    {
        instanceName = t;
        publishName();
    }
}

void FxAudioProcessor::updateTrackProperties (const TrackProperties& props)
{
    if (props.name.has_value())
    {
        trackName = props.name->trim();
        publishName();
    }
}

void FxAudioProcessor::resolvePendingReference()
{
    if (pendingRefName.isEmpty())
        return;
    const auto& reg = Registry::get();
    const int found = pendingRefId.isNotEmpty() ? reg.findById (pendingRefId, slotIndex) : reg.findByName (pendingRefName, slotIndex);
    if (found >= 0)
    {
        if (auto* p = apvts.getParameter (pid::maskRef))
            p->setValueNotifyingHost (p->convertTo0to1 ((float) (found + 2)));
        referencePicked();
    }
}

//==============================================================================
bool FxAudioProcessor::getLoudnessChange (float& db) const noexcept
{
    // (a Level Match the audio thread has not seen yet is already counted)
    const float in = engine.loudIn.load (std::memory_order_relaxed);
    const float out = engine.loudOut.load (std::memory_order_relaxed) * engine.loudOutRescale.load (std::memory_order_relaxed);
    db = 0.0f;
    if (in < 1.0e-7f || out < 1.0e-9f)       // input below about -70 dB, or nothing coming out: nothing to compare
        return false;
    db = 10.0f * std::log10 (out / in);
    return true;
}

bool FxAudioProcessor::applyLevelMatch()
{
    float change = 0.0f;
    auto* t = apvts.getParameter (pid::outT);
    auto* n = apvts.getParameter (pid::outN);
    if (t == nullptr || n == nullptr || Registry::get().isTrackingBypassed() || ! getLoudnessChange (change))
        return false;            // (tracking bypass: the reading is from before it)
    // both streams move by the same amount (their balance stays), as far as the +-30 dB of Output allows
    const float vT = t->convertFrom0to1 (t->getValue()), vN = n->convertFrom0to1 (n->getValue());
    const float d = juce::jlimit (-30.0f - juce::jmin (vT, vN), 30.0f - juce::jmax (vT, vN), -change);
    if (std::abs (d) < 0.005f)
        return false;
    for (auto* p : { t, n })
    {
        p->beginChangeGesture();
        p->setValueNotifyingHost (p->convertTo0to1 (p->convertFrom0to1 (p->getValue()) + d));
        p->endChangeGesture();
    }
    engine.loudOutRescale.store (engine.loudOutRescale.load() * std::pow (10.0f, d / 10.0f));
    return true;
}

bool FxAudioProcessor::getMaskingInputs (float* ownPre, float& tonPre, float* ownPost, float& tonPost, float* ref, float& tonRef,
                                         bool averaged) const
{
    if (slotIndex < 0 || rMaskRef == nullptr)
        return false;
    auto& reg = Registry::get();
    const auto& own = reg.slot (slotIndex);
    readSlot (own, MaskPre, ownPre, tonPre, averaged);
    readSlot (own, MaskPost, ownPost, tonPost, averaged);
    const int r = juce::roundToInt (rMaskRef->load());
    if (r == 1)
    {
        if (! own.hasSidechain.load())
            return false;
        readSlot (own, MaskSidechain, ref, tonRef, averaged);
        return true;
    }
    if (r >= 2 && r - 2 < kMaxInstances && r - 2 != slotIndex)
    {
        const auto& other = reg.slot (r - 2);
        if (! other.used.load())
            return false;
        readSlot (other, MaskPost, ref, tonRef, averaged);
        return true;
    }
    return false;
}

// Test hook: with the environment variable <NAME>_DIAG_DIR set, releaseResources() writes what masking
// detection sees (levels averaged over about 0.4 s) to <dir>/diag_<slot>.txt, so a host test can check it without the editor.
void FxAudioProcessor::writeDiagnostics()
{
    const auto dir = diagnosticsDir();
    if (dir.isEmpty() || slotIndex < 0)
        return;
    float pre[kMaskBands], post[kMaskBands], ref[kMaskBands], a[kMaskBands];
    float tPre = 0.0f, tPost = 0.0f, tRef = 0.0f;
    juce::String out;
    out << "slot " << slotIndex << "\nname " << getDisplayName() << "\nlatency " << getLatencySamples()
        << "\ntracking " << (Registry::get().isTrackingBypassed() ? 1 : 0) << "\n";
    const bool ok = getMaskingInputs (pre, tPre, post, tPost, ref, tRef, true);    // averaged levels: steady numbers
    out << "reference " << (ok ? 1 : 0) << "\n";
    {
        float change = 0.0f;
        const bool valid = getLoudnessChange (change);
        out << "loudness " << (valid ? 1 : 0) << " " << juce::String (10.0f * std::log10 (engine.loudIn.load() + 1.0e-30f), 3)
            << " " << juce::String (10.0f * std::log10 (engine.loudOut.load() + 1.0e-30f), 3) << " " << juce::String (change, 3) << "\n";
    }
    auto line = [&out] (const char* name, const float* v)
    {
        out << name;
        for (int b = 0; b < kMaskBands; ++b)
            out << " " << juce::String (v[b], 3);
        out << "\n";
    };
    out << "centres";
    for (int b = 0; b < kMaskBands; ++b)
        out << " " << juce::String (maskBandCentreHz (b), 1);
    out << "\n";
    if (ok)
    {
        const float sens = apvts.getRawParameterValue (pid::maskSens)->load() * 0.01f;
        line ("pre", pre); line ("post", post); line ("ref", ref);
        out << "tonality " << tPre << " " << tPost << " " << tRef << "\n";
        computeMasking (pre, tPre, ref, sens, a);   line ("this_masks_ref_pre", a);
        computeMasking (post, tPost, ref, sens, a); line ("this_masks_ref_post", a);
        computeMasking (ref, tRef, pre, sens, a);   line ("ref_masks_this_pre", a);
        computeMasking (ref, tRef, post, sens, a);  line ("ref_masks_this_post", a);
    }
    juce::File (dir).getChildFile ("diag_" + juce::String (slotIndex) + ".txt").replaceWithText (out);
}

//==============================================================================
void FxAudioProcessor::beginUserAction()
{
    history[abActive]->beginNewTransaction();
    ++userActions;
}

void FxAudioProcessor::beginUserActionEarly()
{
    beginUserAction();
    earlyBegun = true;
}

void fx::beginEarlyUserAction (juce::AudioProcessor& p)
{
    if (auto* f = dynamic_cast<FxAudioProcessor*> (&p))
        f->beginUserActionEarly();
}

void FxAudioProcessor::undo() { history[abActive]->undo(); }
void FxAudioProcessor::redo() { history[abActive]->redo(); }

void FxAudioProcessor::parameterGestureChanged (int index, bool starting)
{
    if (applyingHistory || ! juce::MessageManager::existsAndIsCurrentThread())
        return;
    auto* p = dynamic_cast<juce::RangedAudioParameter*> (getParameters()[index]);
    if (p == nullptr || pid::isGlobal (p->getParameterID()))
        return;
    auto open = std::find_if (openEdits.begin(), openEdits.end(), [p] (const Edit& e) { return e.param == p; });
    if (starting)
    {
        if (open == openEdits.end())
            openEdits.push_back ({ p, p->getValue(), 0.0f });
        ++openGestures;
        return;
    }
    if (open == openEdits.end())
        return;                       // begun before a session was loaded
    if (--openGestures > 0)
        return;
    // the last open gesture has ended (a handle or a link grip moves several parameters at once): write it down
    std::vector<Edit> changed;
    for (auto& e : openEdits)
    {
        e.after = e.param->getValue();
        if (e.after != e.before)
            changed.push_back (e);
    }
    openEdits.clear();
    openGestures = 0;
    if (! changed.empty())
        history[abActive]->perform (new Edits (*this, std::move (changed)));
}

void FxAudioProcessor::applyEdits (const std::vector<Edit>& edits, bool forward)
{
    applyingHistory = true;
    for (size_t k = 0; k < edits.size(); ++k)
    {
        const auto& e = edits[forward ? k : edits.size() - 1 - k];
        e.param->beginChangeGesture();
        e.param->setValueNotifyingHost (forward ? e.after : e.before);
        e.param->endChangeGesture();
    }
    applyingHistory = false;
}

// The A/B slots are saved with the session but are no parameters: the host learns of a change to them only from here.
void FxAudioProcessor::slotStateChanged()
{
    updateHostDisplay (ChangeDetails().withNonParameterStateChanged (true));
}

//==============================================================================
void FxAudioProcessor::selectSlot (int slot)
{
    slot = juce::jlimit (0, 1, slot);
    if (slot == abActive)
        return;
    {
        const juce::ScopedLock sl (abLock);
        abSlot[abActive] = apvts.copyState();
        abPreset[abActive] = presets.getCurrent();
        if (abSlot[slot].isValid())
        {
            // A and B are two sound settings. What presets leave alone (bypasses, solo, Delta, the analyzer and masking
            // view) stays as it is now: a slot stored earlier, or in another session, must not switch the whole
            // session's tracking bypass or change which track masking detection looks at.
            auto tree = abSlot[slot].createCopy();
            for (int i = 0; i < tree.getNumChildren(); ++i)
            {
                auto c = tree.getChild (i);
                const auto id = c.getProperty ("id").toString();
                if (pid::isGlobal (id))
                    if (auto* p = apvts.getParameter (id))
                        c.setProperty ("value", p->convertFrom0to1 (p->getValue()), nullptr);
            }
            apvts.replaceState (tree);
            presets.setCurrent (abPreset[slot]);
        }
        abActive = slot;
    }
    history[slot]->beginNewTransaction();
    slotStateChanged();
}

bool FxAudioProcessor::soundsLike (const juce::ValueTree& slot) const
{
    for (auto* p : getParameters())
    {
        auto* rp = dynamic_cast<juce::RangedAudioParameter*> (p);
        if (rp == nullptr || pid::isGlobal (rp->getParameterID()))
            continue;
        const auto c = slot.getChildWithProperty ("id", rp->getParameterID());
        if (! c.isValid() || std::abs (rp->convertTo0to1 ((float) c.getProperty ("value")) - rp->getValue()) > 1.0e-6f)
            return false;
    }
    return true;
}

void FxAudioProcessor::copyActiveToOther()
{
    const int other = 1 - abActive;
    if (abSlot[other].isValid())
    {
        if (soundsLike (abSlot[other]) && abPreset[other] == presets.getCurrent())
            return;
        history[abActive]->beginNewTransaction();
        history[abActive]->perform (new CopyStep (*this));
        history[abActive]->beginNewTransaction();
        return;
    }
    // the other slot has not been used yet and would have started out with these settings: nothing is overwritten
    {
        const juce::ScopedLock sl (abLock);
        abSlot[other] = apvts.copyState();
        abPreset[other] = presets.getCurrent();
    }
    slotStateChanged();
}

void FxAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    juce::XmlElement root ("PluginState");
    root.setAttribute ("version", 1);
    writePreset (root, presets.getCurrent());
    root.setAttribute ("uiW", uiWidth);
    root.setAttribute ("uiH", uiHeight);
    root.setAttribute ("uiZoom", uiZoom);
    root.setAttribute ("uiPanel", uiPanel);
    root.setAttribute ("uiCollapsed", uiCollapsed);
    root.setAttribute ("uiDynOpen", uiDynOpen);
    root.setAttribute ("uiGdOpen", uiGdOpen);
    root.setAttribute ("uiCurveGroup", uiCurveGroup);
    root.setAttribute ("instanceName", instanceName);
    {
        // the reference is remembered by name: slot numbers do not survive a reload. If there are several instances of
        // that name, its id says which of them.
        auto& reg = Registry::get();
        auto refName = pendingRefName, refId = pendingRefId;
        const int r = rMaskRef != nullptr ? juce::roundToInt (rMaskRef->load()) : 0;
        if (r >= 2 && reg.slot (r - 2).used.load())
        {
            refName = reg.getPlainName (r - 2);
            refId = reg.findByName (refName, slotIndex) < 0 ? reg.getId (r - 2) : juce::String();
        }
        root.setAttribute ("instanceId", instanceId);
        root.setAttribute ("maskRefName", refName);
        if (refId.isNotEmpty())
            root.setAttribute ("maskRefId", refId);
    }

    if (auto xml = apvts.copyState().createXml())
        root.addChildElement (xml.release());

    {
        const juce::ScopedLock sl (abLock);
        root.setAttribute ("abActive", abActive);
        for (int s = 0; s < 2; ++s)
            if (abSlot[s].isValid())
                if (auto xml = abSlot[s].createXml())
                {
                    auto* holder = root.createNewChildElement ("AB" + juce::String (s));
                    if (s != abActive)
                        writePreset (*holder, abPreset[s]);
                    holder->addChildElement (xml.release());
                }
    }
    copyXmlToBinary (root, destData);
}

void FxAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    auto xml = getXmlFromBinary (data, sizeInBytes);
    if (xml == nullptr || ! xml->hasTagName ("PluginState"))
        return;

    // a value that is not a number (a damaged session) would be taken over as it is and saved again
    auto useDefaultForNaN = [this] (juce::ValueTree c)
    {
        if (! std::isfinite ((float) c.getProperty ("value")))
            if (auto* p = apvts.getParameter (c.getProperty ("id").toString()))
                c.setProperty ("value", p->convertFrom0to1 (p->getDefaultValue()), nullptr);
    };

    if (auto* st = xml->getChildByName (apvts.state.getType()))
    {
        auto tree = juce::ValueTree::fromXml (*st);
        // replaceState keeps the current value of parameters the saved state does not have: give those their defaults
        juce::StringArray have;
        for (int i = 0; i < tree.getNumChildren(); ++i)
            have.add (tree.getChild (i).getProperty ("id").toString());
        for (auto* p : getParameters())
            if (auto* rp = dynamic_cast<juce::RangedAudioParameter*> (p))
                if (! have.contains (rp->getParameterID()))
                {
                    juce::ValueTree c ("PARAM");
                    c.setProperty ("id", rp->getParameterID(), nullptr);
                    c.setProperty ("value", rp->convertFrom0to1 (rp->getDefaultValue()), nullptr);
                    tree.appendChild (c, nullptr);
                }
        // not restored from a session: tracking bypass belongs to the process, the reference slot is looked up by name
        for (int i = 0; i < tree.getNumChildren(); ++i)
        {
            auto c = tree.getChild (i);
            const auto id = c.getProperty ("id").toString();
            useDefaultForNaN (c);
            if (id == pid::trkbyp)  c.setProperty ("value", Registry::get().isTrackingBypassed() ? 1.0f : 0.0f, nullptr);
            if (id == pid::maskRef && (float) c.getProperty ("value") >= 2.0f) c.setProperty ("value", 0.0f, nullptr);
        }
        apvts.replaceState (tree);
    }
    history[0]->clearUndoHistory();
    history[1]->clearUndoHistory();
    openEdits.clear();
    openGestures = 0;

    presets.setCurrent (readPreset (*xml, presets));
    uiWidth = xml->getIntAttribute ("uiW", uiWidth);
    uiHeight = xml->getIntAttribute ("uiH", uiHeight);
    uiZoom = xml->getIntAttribute ("uiZoom", uiZoom);
    uiPanel = xml->getIntAttribute ("uiPanel", uiPanel);
    uiCollapsed = xml->getBoolAttribute ("uiCollapsed", uiCollapsed);
    uiDynOpen = xml->getIntAttribute ("uiDynOpen", uiDynOpen);
    uiGdOpen = xml->getBoolAttribute ("uiGdOpen", uiGdOpen);
    uiCurveGroup = xml->getIntAttribute ("uiCurveGroup", uiCurveGroup);
    if (xml->hasAttribute ("instanceName"))
        setInstanceName (xml->getStringAttribute ("instanceName"));
    // (an id that is taken: this is a copy of a track that is still there, and it keeps the id it has)
    const auto id = xml->getStringAttribute ("instanceId");
    if (id.isNotEmpty() && Registry::get().claimId (slotIndex, id))
        instanceId = id;
    pendingRefName = xml->getStringAttribute ("maskRefName");
    pendingRefId = xml->getStringAttribute ("maskRefId");
    resolvePendingReference();

    const juce::ScopedLock sl (abLock);
    abActive = juce::jlimit (0, 1, xml->getIntAttribute ("abActive", 0));
    for (int s = 0; s < 2; ++s)
    {
        abSlot[s] = {};
        abPreset[s] = presets.getCurrent();
        if (auto* holder = xml->getChildByName ("AB" + juce::String (s)))
            if (auto* inner = holder->getFirstChildElement())
            {
                if (holder->hasAttribute ("presetName"))
                    abPreset[s] = readPreset (*holder, presets);
                abSlot[s] = juce::ValueTree::fromXml (*inner);
                for (int i = 0; i < abSlot[s].getNumChildren(); ++i)
                    useDefaultForNaN (abSlot[s].getChild (i));
            }
    }
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new FxAudioProcessor();
}
