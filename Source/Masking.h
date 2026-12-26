#pragma once

#include <juce_dsp/juce_dsp.h>

#include <atomic>
#include <vector>

namespace fx
{

constexpr int kMaskBands = 72;        // third-Bark bands, -0.2 .. 23.8 Bark (about 25 Hz .. 19 kHz)
constexpr int kMaxInstances = 32;
enum MaskSignal { MaskPre = 0, MaskPost, MaskSidechain, kNumMaskSignals };

double barkToHz (double z) noexcept;
double hzToBark (double f) noexcept;
double maskBandCentreHz (int band) noexcept;
double maskBandEdgeHz (int edge) noexcept;      // edge 0..kMaskBands

/** What one plug-in instance publishes for the others: band levels (dB re a full-scale sine) of its input
    (pre EQ), output (post EQ) and sidechain input, and how tonal each of them is (0 noise .. 1 tone).
    Written by that instance's audio thread, read by anyone; plain atomics, no locks. */
struct SharedSlot
{
    std::atomic<bool> used { false };
    std::atomic<juce::uint32> serial { 0 };                 // changes when the slot is given to a new instance
    std::atomic<float> level[kNumMaskSignals][kMaskBands];
    std::atomic<float> average[kNumMaskSignals][kMaskBands];   // the same, power-averaged over about 0.4 s
    std::atomic<float> tonality[kNumMaskSignals];
    std::atomic<juce::uint32> frames { 0 };                 // bumped with every published frame
    std::atomic<bool> maskingOn { false };
    std::atomic<bool> hasSidechain { false };
};

struct TrackingListener
{
    virtual ~TrackingListener() = default;
    virtual void trackingBypassChanged (bool on) = 0;       // message thread
};

/** Process-wide table of the plug-in's instances (all instances in one DAW process share the plug-in
    module, hence this object). Slots live for the life of the process, so a reader can never hold a
    dangling pointer; an instance going away only clears `used`.
    The slots are what masking detection reads, and there are kMaxInstances of them. Tracking bypass does not go
    by them: every instance is on the list of listeners, however many there are. */
class Registry
{
public:
    static Registry& get();

    int acquire();                                          // slot index, -1 if the table is full
    void release (int slot);
    void addListener (TrackingListener*);                   // every instance, from its constructor to its destructor
    void removeListener (TrackingListener*);
    int getNumInstances() const;
    SharedSlot& slot (int i) noexcept { return slots[juce::jlimit (0, kMaxInstances - 1, i)]; }

    void setName (int slot, const juce::String& name);
    juce::String getPlainName (int slot) const;
    juce::String getName (int slot) const;                             // to choose from: the second "Bass" is "Bass (2)"
    int findByName (const juce::String& name, int exceptSlot) const;   // -1 unless exactly one match

    // Names need not be unique (a duplicated track, two tracks called "Bass"), an instance's id is.
    bool claimId (int slot, const juce::String& id);                   // false: another instance has it
    juce::String getId (int slot) const;
    int findById (const juce::String& id, int exceptSlot) const;       // -1: not there (yet)

    bool anyMaskingOn() const noexcept;

    bool isTrackingBypassed() const noexcept { return tracking.load (std::memory_order_relaxed); }
    void setTrackingFlag (bool on) noexcept { tracking.store (on); }     // any thread: audio switches at once
    void broadcastTracking (bool on);                                   // message thread: every instance follows

private:
    Registry();
    SharedSlot slots[kMaxInstances];
    juce::String names[kMaxInstances], ids[kMaxInstances];
    std::vector<TrackingListener*> listeners;
    juce::uint32 nextSerial = 1;
    std::atomic<bool> tracking { false };
    juce::CriticalSection lock;
};

/** Turns a signal into third-Bark band levels; runs on the audio thread of the publishing instance. */
class BandAnalyzer
{
public:
    void prepare (double sampleRate);
    void reset();
    /** Feeds n samples (mono, or the mean of two channels); publishes into dst when a frame is complete. */
    void push (const double* a, const double* b, int n, std::atomic<float>* dstLevels, std::atomic<float>* dstAverage,
               std::atomic<float>& dstTonality, std::atomic<juce::uint32>* frameCounter) noexcept;

private:
    std::unique_ptr<juce::dsp::FFT> fft;
    std::vector<float> ring, window, work;
    std::vector<juce::dsp::Complex<float>> workComplex;     // only for the sizes above juce's own work space
    std::vector<int> binBand;
    int N = 4096, hop = 2048, pos = 0, count = 0;
    float norm = 1.0f, tonSmooth = 0.5f;
    float avgPower[kMaskBands] {};
};

/** How much of the maskee is covered by the masker, per band, 0 (clear) .. 1 (masked).
    Model: band levels -> excitation with a level-dependent spreading function (Terhardt 1979 slopes),
    masking threshold = excitation - masking index (Johnston 1988: 14.5 + z dB for tones, 5.5 dB for noise,
    blended by how tone-like the masker is), absolute threshold in quiet (Terhardt), full scale = 96 dB SPL.
    A band only counts where the maskee itself is audible, and counts for less the weaker the maskee is there
    next to its own strongest band (full weight down to -18 dB, none below -36 dB). */
void computeMasking (const float* maskerDb, float maskerTonality, const float* maskeeDb, float sensitivity01,
                     float* amountOut) noexcept;

/** Reads a slot's levels (silence if the slot has stopped publishing is the caller's business). */
void readSlot (const SharedSlot&, int signal, float* levels, float& tonality, bool averaged = false) noexcept;

} // namespace fx
