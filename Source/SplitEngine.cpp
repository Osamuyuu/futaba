#include "SplitEngine.h"

#include <algorithm>
#include <cmath>

namespace fx
{

namespace
{
    // Coarse tunings per source: how long energy has to stay to count as tonal (ms), the width of the
    // frequency median (Hz), and a bias of the decision point in dB (positive = more goes to Tonal).
    struct Tuning { float persistMs, freqHz, biasDb; };
    const Tuning kTunings[16] = {
        {  55.0f, 400.0f,  0.0f },   // Full Mix
        {  70.0f, 600.0f, -3.0f },   // Drums
        {  85.0f, 300.0f, -3.0f },   // Kick
        {  65.0f, 800.0f, -3.0f },   // Snare
        {  60.0f, 500.0f, -2.0f },   // Electronic Beat
        {  80.0f, 250.0f,  2.0f },   // Bass
        {  50.0f, 350.0f,  0.0f },   // Acoustic Guitar
        {  60.0f, 300.0f,  3.0f },   // Distorted Guitar
        {  55.0f, 300.0f,  1.0f },   // Piano
        {  45.0f, 300.0f,  2.0f },   // Vocal
        {  50.0f, 250.0f,  3.0f },   // Strings
        {  45.0f, 300.0f,  2.0f },   // Synth Lead
        {  75.0f, 250.0f,  4.0f },   // Synth Pad
        {  45.0f, 300.0f,  2.0f },   // Horn
        {  50.0f, 300.0f,  3.0f },   // Horn Section
        {  45.0f, 250.0f,  3.0f },   // Woodwinds
    };
}

void SplitEngine::prepare (double sampleRate, int numChannels)
{
    sr = sampleRate;
    nCh = juce::jlimit (1, 2, numChannels);
    int mult = 1;
    while (sampleRate > 60000.0 * mult && mult < 8)
        mult *= 2;
    N = 2048 * mult;
    H = N / 8;
    nBins = N / 2 + 1;
    latency = N + kLookahead * H;

    int order = 0;
    while ((1 << order) < N) ++order;
    fft = std::make_unique<juce::dsp::FFT> (order);

    window.resize ((size_t) N);
    for (int i = 0; i < N; ++i)
        window[(size_t) i] = (float) std::sqrt (0.5 - 0.5 * std::cos (2.0 * juce::MathConstants<double>::pi * i / N));

    for (int c = 0; c < 2; ++c)
    {
        inRing[c].assign ((size_t) N, 0.0f);
        outRing[c].assign ((size_t) N, 0.0f);
        dryRing[c].assign ((size_t) latency, 0.0);
        spectra[c].assign ((size_t) ((kLookahead + 1) * 2 * N), 0.0f);
    }
    magHist.assign ((size_t) (kMaxTimeLen * nBins), 0.0f);
    sorted.assign ((size_t) (kMaxTimeLen * nBins), 0.0f);
    maskS.assign ((size_t) nBins, 0.0f);
    maskD.assign ((size_t) nBins, 0.0f);
    work.assign ((size_t) (2 * N), 0.0f);
    freqSorted.assign ((size_t) (2 * kMaxFreqHalf + 1), 0.0f);
    source = -1;
    reset();
}

void SplitEngine::reset()
{
    for (int c = 0; c < 2; ++c)
    {
        std::fill (inRing[c].begin(), inRing[c].end(), 0.0f);
        std::fill (outRing[c].begin(), outRing[c].end(), 0.0f);
        std::fill (dryRing[c].begin(), dryRing[c].end(), 0.0);
        std::fill (spectra[c].begin(), spectra[c].end(), 0.0f);
    }
    std::fill (magHist.begin(), magHist.end(), 0.0f);
    std::fill (sorted.begin(), sorted.end(), 0.0f);
    std::fill (maskS.begin(), maskS.end(), 0.0f);
    std::fill (maskD.begin(), maskD.end(), 0.0f);
    ringPos = hopCount = dryPos = frameIndex = 0;
}

void SplitEngine::rebuildTimeWindow (int newLen) noexcept
{
    timeLen = newLen;
    // the window is the newest timeLen frames; frame f lives in magHist row f % kMaxTimeLen
    for (int k = 0; k < nBins; ++k)
    {
        float* s = sorted.data() + (size_t) k * kMaxTimeLen;
        for (int j = 0; j < timeLen; ++j)
        {
            const int row = ((frameIndex - 1 - j) % kMaxTimeLen + kMaxTimeLen) % kMaxTimeLen;
            s[j] = magHist[(size_t) row * (size_t) nBins + (size_t) k];
        }
        std::sort (s, s + timeLen);
    }
}

void SplitEngine::setParams (int src, double separation, double decay, double smoothingMs) noexcept
{
    src = juce::jlimit (0, 15, src);
    const auto& t = kTunings[src];
    const double hopMs = 1000.0 * H / sr;
    if (src != source)
    {
        source = src;
        // energy counts as tonal once it has been there for persistMs: the median of a window twice as long
        const int persist = juce::jmax (kLookahead + 2, juce::roundToInt (t.persistMs / hopMs));
        const int len = juce::jlimit (9, kMaxTimeLen - 1, 2 * persist - 1);
        if (len != timeLen)
            rebuildTimeWindow (len);
        freqHalf = juce::jlimit (2, kMaxFreqHalf, juce::roundToInt (t.freqHz / (sr / N) * 0.5));
    }
    separation = juce::jlimit (0.0, 1.0, separation);
    decay = juce::jlimit (0.0, 1.0, decay);
    // decision point: -15 dB (more Transient) .. +15 dB (more Tonal); boundaries get sharper with the separation
    bias = (float) std::pow (10.0, -(t.biasDb + (separation - 0.5) * 30.0) / 20.0);
    expo = (float) (1.0 + 2.0 * separation);
    smoothCoef = smoothingMs <= 0.01 ? 1.0f : (float) (1.0 - std::exp (-hopMs / smoothingMs));
    const double decayMs = decay * decay * 500.0;
    decayCoef = decayMs <= 0.01 ? 0.0f : (float) std::exp (-hopMs / decayMs);
}

void SplitEngine::frame() noexcept
{
    const int slots = kLookahead + 1;
    const int slot = frameIndex % slots;
    const int row = frameIndex % kMaxTimeLen;
    const int oldRow = ((frameIndex - timeLen) % kMaxTimeLen + kMaxTimeLen) % kMaxTimeLen;
    float* mag = magHist.data() + (size_t) row * (size_t) nBins;
    const float* oldMag = magHist.data() + (size_t) oldRow * (size_t) nBins;

    // 1) analysis of the newest frame
    float* spec[2] = { nullptr, nullptr };
    for (int c = 0; c < nCh; ++c)
    {
        spec[c] = spectra[c].data() + (size_t) slot * (size_t) (2 * N);
        const float* in = inRing[c].data();
        for (int i = 0; i < N; ++i)
            spec[c][i] = in[(size_t) ((ringPos + i) % N)] * window[(size_t) i];
        std::fill (spec[c] + N, spec[c] + 2 * N, 0.0f);
        fft->performRealOnlyForwardTransform (spec[c], true);
    }

    // 2) combined magnitude into the history; keep each bin's window sorted (remove the oldest, insert the newest)
    for (int k = 0; k < nBins; ++k)
    {
        float p = spec[0][2 * k] * spec[0][2 * k] + spec[0][2 * k + 1] * spec[0][2 * k + 1];
        if (nCh > 1)
            p += spec[1][2 * k] * spec[1][2 * k] + spec[1][2 * k + 1] * spec[1][2 * k + 1];
        const float m = std::sqrt (p);
        const float old = oldMag[k];
        mag[k] = m;

        float* s = sorted.data() + (size_t) k * kMaxTimeLen;
        int i = (int) (std::lower_bound (s, s + timeLen, old) - s);
        if (i >= timeLen) i = timeLen - 1;
        // slide the gap from i to where m belongs
        while (i + 1 < timeLen && s[i + 1] < m) { s[i] = s[i + 1]; ++i; }
        while (i > 0 && s[i - 1] > m)           { s[i] = s[i - 1]; --i; }
        s[i] = m;
    }
    ++frameIndex;

    // 3) the frame kLookahead frames back gets its mask
    const int tFrame = frameIndex - 1 - kLookahead;
    const int tSlot = ((tFrame % slots) + slots) % slots;
    const int tRow = ((tFrame % kMaxTimeLen) + kMaxTimeLen) % kMaxTimeLen;
    const float* tm = magHist.data() + (size_t) tRow * (size_t) nBins;
    const int half = freqHalf, fl = 2 * half + 1;
    float* fs = freqSorted.data();

    // running median over frequency (edges repeat the outermost bin)
    auto at = [tm, this] (int k) { return tm[juce::jlimit (0, nBins - 1, k)]; };
    for (int j = 0; j < fl; ++j)
        fs[j] = at (j - half);
    std::sort (fs, fs + fl);

    const int mid = timeLen / 2, quart = fl / 4;
    for (int k = 0; k < nBins; ++k)
    {
        if (k > 0)
        {
            const float old = at (k - 1 - half), m = at (k + half);
            int i = (int) (std::lower_bound (fs, fs + fl, old) - fs);
            if (i >= fl) i = fl - 1;
            while (i + 1 < fl && fs[i + 1] < m) { fs[i] = fs[i + 1]; ++i; }
            while (i > 0 && fs[i - 1] > m)      { fs[i] = fs[i - 1]; --i; }
            fs[i] = m;
        }
        const float hMed = sorted[(size_t) k * kMaxTimeLen + (size_t) mid];   // stays over time: tonal
        // broad over frequency: transient. The lower quartile instead of the median, so the gaps between close
        // partials (which a 43 ms window cannot resolve) do not pass for broadband energy; x 1.55 makes the
        // quartile of noise read like its median, which leaves the decision point for noise where it was
        const float pMed = fs[quart] * 1.55f * bias;
        float mt = pMed > 0.0f ? 1.0f : 0.0f;
        if (hMed > 0.0f)
        {
            const float r = std::pow (pMed / hMed, expo);
            // (a loud frame after a level near the float floor, an EQ's dying tail for instance: r overflows to infinity,
            // and inf / inf would leave a NaN in the mask for good)
            mt = r < 1.0e30f ? r / (1.0f + r) : 1.0f;
        }
        // smoothing: slows the decision both ways; decay: holds Transient regions open
        maskS[(size_t) k] += (mt - maskS[(size_t) k]) * smoothCoef;
        maskD[(size_t) k] = juce::jmax (maskS[(size_t) k], maskD[(size_t) k] * decayCoef);
    }

    // 4) tonal = (1 - transient mask) * spectrum, back to time, overlap-add
    for (int c = 0; c < nCh; ++c)
    {
        const float* sp = spectra[c].data() + (size_t) tSlot * (size_t) (2 * N);
        float* w = work.data();
        for (int k = 0; k < nBins; ++k)
        {
            const float g = 1.0f - maskD[(size_t) k];
            w[2 * k] = sp[2 * k] * g;
            w[2 * k + 1] = sp[2 * k + 1] * g;
        }
        std::fill (w + 2 * nBins, w + 2 * N, 0.0f);
        fft->performRealOnlyInverseTransform (w);
        float* out = outRing[c].data();
        for (int i = 0; i < N; ++i)
            out[(size_t) ((ringPos + i) % N)] += w[i] * window[(size_t) i] * 0.25f;   // hop N/8: the windows add up to 4
    }
}

void SplitEngine::process (const double* const* in, double* const* tonal, double* const* delayed, int n) noexcept
{
    for (int i = 0; i < n; ++i)
    {
        // the slot about to take the new input sample holds the finished tonal sample of the input `latency` ago
        for (int c = 0; c < nCh; ++c)
        {
            tonal[c][i] = (double) outRing[c][(size_t) ringPos];
            outRing[c][(size_t) ringPos] = 0.0f;
            delayed[c][i] = dryRing[c][(size_t) dryPos];
            dryRing[c][(size_t) dryPos] = in[c][i];
            inRing[c][(size_t) ringPos] = (float) in[c][i];
        }
        dryPos = (dryPos + 1) % latency;
        ringPos = (ringPos + 1) % N;
        if (++hopCount >= H)
        {
            hopCount = 0;
            frame();
        }
    }
}

} // namespace fx
