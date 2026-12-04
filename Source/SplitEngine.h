#pragma once

#include <juce_dsp/juce_dsp.h>

#include <vector>

namespace fx
{

/** Splits a signal into a Tonal part and (by subtraction, done by the caller) a Transient part.

    Method (published literature only): STFT, then for every bin compare
      - the median of the magnitude over time (energy that stays put = tonal; FitzGerald 2010), and
      - the median of the magnitude over frequency (broadband energy = transient),
    and turn the ratio into a soft mask with a separation factor (Driedger, Mueller, Disch 2014).
    The tonal signal is the inverse STFT of mask * spectrum; the caller subtracts it from the equally
    delayed input, so Transient + Tonal is the input exactly. One mask is shared by both channels
    (computed from the combined magnitude) so the stereo image of the two streams cannot wander, and it
    only depends on magnitude ratios, so the split does not depend on level. */
class SplitEngine
{
public:
    void prepare (double sampleRate, int numChannels);
    void reset();
    int getLatency() const noexcept { return latency; }

    /** source: index into kSourceNames; separation / decay 0..1; smoothing in ms. */
    void setParams (int source, double separation, double decay, double smoothingMs) noexcept;

    /** in[ch][n] -> tonal[ch][n] and delayed[ch][n] (the input delayed by getLatency()). */
    void process (const double* const* in, double* const* tonal, double* const* delayed, int n) noexcept;

private:
    void frame() noexcept;
    void rebuildTimeWindow (int newLen) noexcept;

    double sr = 48000.0;
    int nCh = 2, N = 2048, H = 256, nBins = 1025, latency = 0;
    static constexpr int kLookahead = 6;          // frames
    static constexpr int kMaxTimeLen = 48, kMaxFreqHalf = 40;

    std::unique_ptr<juce::dsp::FFT> fft;
    std::vector<float> window;                    // sqrt-Hann (analysis and synthesis)
    std::vector<float> inRing[2], outRing[2];     // N each
    std::vector<double> dryRing[2];               // latency each
    int ringPos = 0, hopCount = 0, dryPos = 0;

    std::vector<float> spectra[2];                // (kLookahead + 1) frames of 2N floats
    int frameIndex = 0;
    std::vector<float> magHist;                   // kMaxTimeLen frames x nBins, combined magnitude
    std::vector<float> sorted;                    // nBins x timeLen, the same values kept sorted
    int timeLen = 19;
    std::vector<float> maskS, maskD, work, freqSorted;

    // parameters
    int source = -1, freqHalf = 8;
    float bias = 1.0f, expo = 2.0f, smoothCoef = 1.0f, decayCoef = 0.0f;
};

} // namespace fx
