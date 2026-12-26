#pragma once

#include <atomic>
#include <cmath>

#include "EqBand.h"
#include "Masking.h"
#include "SplitEngine.h"

namespace fx
{

struct BandParams
{
    bool on = false;
    int type = Peak, slope = 1;
    double freq[2] { 1000.0, 1000.0 };            // per stream (numbered bands: the same value twice)
    double gain[2] { 0.0, 0.0 }, q[2] { 1.0, 1.0 };
    int notchSrc = SrcBoth, dyn = TriOff;
    double range[2] {}, thresh[2] { -30.0, -30.0 }, ratio[2] { 2.0, 2.0 }, attack[2] {}, release[2] {};   // times in ms, 0 = Auto
    int key = KeySplit, keyWidth = 0;
    int panMode = PanLR;
    double pan[2] {};                              // -1 .. +1
};

struct EngineParams
{
    int source = 0;
    double separation = 0.5, decay = 0.0, smoothing = 0.0;
    int solo = 0;                                  // 0 off, 1 Transient, 2 Tonal
    BandParams band[kNumBands];
    int gdOn = TriOff, gdKey = KeySplit;
    bool gdPost = false;
    double gdRange[2] {}, gdThresh[2] { -30.0, -30.0 }, gdKnee[2] { 6.0, 6.0 }, gdRatio[2] { 2.0, 2.0 }, gdAttack[2] {}, gdRelease[2] {};
    double outDb[2] {};
    bool phase = false, masterMs = false;
    double masterPan[2] {};                        // -1 .. +1
    double scale[2] { 1.0, 1.0 };
    bool bypass = false, eqBypass = false;
    bool delta = false;                            // only what the plug-in changes: output minus the (delayed) input, both as
                                                   // they are heard (with the solo and the inverted phase)
    int soloBand = -1, soloBandSrc = TriBoth;
};

/** Auto time constants (ms). Bands: attack = 8 periods of the band frequency (2..50 ms), release = 10 x that
    (40..400 ms); the Transient stream uses a quarter of the attack and half of the release.
    Global dynamics: Tonal 10 / 150 ms, Transient 1 / 60 ms. */
double autoBandAttackMs (double freq, int stream) noexcept;
double autoBandReleaseMs (double freq, int stream) noexcept;
double autoGlobalAttackMs (int stream) noexcept;
double autoGlobalReleaseMs (int stream) noexcept;

/** Gain change (dB) of a dynamics processor for a key level: over = level - thresh; compression (range < 0)
    takes over * (1 - 1/ratio) away, expansion (range > 0) adds over * (ratio - 1), both limited to |range|.
    knee (dB, centred on the threshold) rounds the corner. */
double dynamicsGainDb (double levelDb, double threshDb, double ratio, double rangeDb, double kneeDb) noexcept;

/** Single-writer ring the editor reads the newest samples from (analyzer). */
struct AnalysisRing
{
    static constexpr int kMaxOrder = 15, kSize = 1 << kMaxOrder;     // no FFT of what is read from here can be longer
    float buf[kSize] {};
    std::atomic<juce::uint32> writePos { 0 };

    void push (const double* a, const double* b, int n) noexcept;
    void read (float* dst, int n) const noexcept;      // the newest n samples, oldest first
};

enum RingId { RingPreAll = 0, RingPreT, RingPreN, RingPostT, RingPostN, RingPostAll, kNumRings };

class Engine
{
public:
    void prepare (double sampleRate, int numChannels);
    void reset();
    int getLatency() const noexcept { return split.getLatency(); }
    void setParams (const EngineParams&) noexcept;

    /** In place on io[ch][n]; sc may be null (nSc = 0). */
    void process (double* const* io, int n, const double* const* sc, int nSc) noexcept;

    /** Where to publish band levels for masking detection (null = nowhere). */
    void setPublishSlot (SharedSlot* s) noexcept { slot = s; }
    void setPublishing (bool on) noexcept
    {
        if (on && ! publishing)         // the analyzers still hold the audio from when they last ran
        {
            anPre.reset();
            anPost.reset();
            anSc.reset();
        }
        publishing = on;
    }

    // read by the editor
    std::atomic<float> peak[2] {}, rms[2] {};
    std::atomic<bool> clip[2] {};
    std::atomic<float> gdGainDb[2] {};
    /** K-weighted mean square (ITU-R BS.1770 weighting, the last 3 s or so) of the delayed input and of the processed
        output before Bypass and Delta: what Level Match compares. */
    std::atomic<float> loudIn { 0.0f }, loudOut { 0.0f };
    /** Written by Level Match after it moved the Output gains: the factor the output energy just changed by, so
        the reading is right at once instead of a second later (and a second click cannot correct twice). */
    std::atomic<float> loudOutRescale { 1.0f };
    std::atomic<float> bandDynDb[kNumBands][2] {};
    AnalysisRing rings[kNumRings];

private:
    static constexpr int kSlice = 256, kChunk = 16, kMorphChunks = 64;

    struct Smooth
    {
        double cur = 0.0, tgt = 0.0;
        void snap (double v) noexcept { cur = tgt = v; }
        void snap() noexcept { cur = tgt; }
        bool step (double a) noexcept
        {
            if (cur == tgt) return false;
            cur += (tgt - cur) * a;
            if (std::abs (tgt - cur) < 1.0e-5 * (1.0 + std::abs (tgt))) cur = tgt;
            return true;
        }
    };

    struct Filt2            // a biquad for two channels (key filters, solo)
    {
        Biquad c;
        double z1[2] {}, z2[2] {};
        void reset() noexcept { z1[0] = z1[1] = z2[0] = z2[1] = 0.0; }
        double tick (double x, int ch) noexcept
        {
            const double y = c.b0 * x + z1[ch];
            z1[ch] = c.b1 * x - c.a1 * y + z2[ch];
            z2[ch] = c.b2 * x - c.a2 * y;
            return y;
        }
    };

    struct BandStream
    {
        Smooth freq, gain, q, mix, w[2];        // freq and q in the log domain
        bool msWanted = false, ms = false, active = false, fresh = true, first = true;
        Biquad cur[2][kMaxSections], dl[2][kMaxSections];
        double scalar[2] { 1.0, 1.0 }, scalarD[2] {}, mixC[2] {}, mixD[2] {};
        double z1[2][kMaxSections] {}, z2[2][kMaxSections] {};
        int n = 0, morph = 0;       // morph: chunks left of a slow change after the type or slope changed
        // dynamics
        bool dynOn = false, keyFiltered = false;
        Filt2 keyF;
        double env = 0.0, dyn = 0.0, dynUsed = 0.0;
        int hold = 0;
    };

    struct Band
    {
        BandStream st[2];
        int type = -1, slope = -1;
        bool designDirty = true;
    };

    void processSlice (double* const* io, int n, const double* const* sc, int nSc) noexcept;
    void bandChunk (int b, int s, double* const* sig, int off, int len) noexcept;
    void globalDynChunk (int s, double* const* sig, int off, int len) noexcept;
    const double* const* keySignal (int key, int s) const noexcept;
    void fitBandsToGlobalDynOrder() noexcept;

    double sr = 48000.0;
    int nCh = 2;
    EngineParams p;
    SplitEngine split;
    Band bands[kNumBands];
    Smooth scale[2];

    // global dynamics
    double gdEnv[2] {}, gdDyn[2] {}, gdLin[2] { 1.0, 1.0 };
    int gdHold[2] {};
    bool gdWasPost = false;

    // master
    Smooth mtx[2][4], mute[2], soloMix, phaseG, bypassMix, deltaMix;
    double mtxPrev[2][4] {}, mutePrev[2] {}, soloPrev = 0.0, phasePrev = 1.0, bypassPrev = 0.0, deltaPrev = 0.0;
    Filt2 soloF;
    double msAcc[2] {};

    // level match: K-weighting (shelf, then high pass) for the input and the output
    Filt2 kIn[2], kOut[2];
    static constexpr int kLoudBlocks = 8;           // x 0.4 s: the last 3.2 s, and nothing older
    double loudRing[2][kLoudBlocks] {}, loudCur[2] {};
    int loudLen = 19200, loudCount = 0, loudIdx = 0, loudFilled = 0;

    // sidechain delay (aligns the external key with the delayed streams)
    std::vector<double> scRing[2];
    int scPos = 0, scCh = 2;    // channels of the external key: a mono track listens to both sides of a stereo sidechain

    // work buffers
    double inBuf[2][kSlice], delayed[2][kSlice], sT[2][kSlice], sN[2][kSlice], rawT[2][kSlice], rawN[2][kSlice],
           scD[2][kSlice];
    double* inP[2] { inBuf[0], inBuf[1] };
    double* delayedP[2] { delayed[0], delayed[1] };
    double* tP[2] { sT[0], sT[1] };
    double* nP[2] { sN[0], sN[1] };
    double* rawTP[2] { rawT[0], rawT[1] };
    double* rawNP[2] { rawN[0], rawN[1] };
    double* scP[2] { scD[0], scD[1] };

    double smoothA = 0.03, envRel = 0.999;
    int envHold = 384;

    SharedSlot* slot = nullptr;
    bool publishing = false;
    BandAnalyzer anPre, anPost, anSc;
};

} // namespace fx
