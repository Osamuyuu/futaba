#include "Masking.h"

#include <algorithm>
#include <cmath>

namespace fx
{

double barkToHz (double z) noexcept { return 1960.0 * (z + 0.53) / (26.28 - z); }      // Traunmueller 1990
double hzToBark (double f) noexcept { return 26.81 * f / (1960.0 + f) - 0.53; }
double maskBandEdgeHz (int e) noexcept { return barkToHz (-0.2 + e / 3.0); }
double maskBandCentreHz (int b) noexcept { return barkToHz (-0.2 + (b + 0.5) / 3.0); }

//==============================================================================
Registry::Registry()
{
    for (auto& s : slots)
    {
        for (auto& sig : s.level)
            for (auto& l : sig)
                l.store (-200.0f);
        for (auto& sig : s.average)
            for (auto& l : sig)
                l.store (-200.0f);
        for (auto& t : s.tonality)
            t.store (0.0f);
    }
}

Registry& Registry::get()
{
    static Registry r;
    return r;
}

int Registry::acquire()
{
    const juce::ScopedLock sl (lock);
    for (int i = 0; i < kMaxInstances; ++i)
    {
        if (! slots[i].used.load())
        {
            auto& s = slots[i];
            for (auto& sig : s.level)
                for (auto& l : sig)
                    l.store (-200.0f);
            for (auto& sig : s.average)
                for (auto& l : sig)
                    l.store (-200.0f);
            s.frames.store (0);
            s.maskingOn.store (false);
            s.hasSidechain.store (false);
            s.serial.store (nextSerial++);
            names[i] = ids[i] = {};
            s.used.store (true);
            return i;
        }
    }
    return -1;
}

void Registry::release (int i)
{
    if (i < 0 || i >= kMaxInstances)
        return;
    const juce::ScopedLock sl (lock);
    slots[i].used.store (false);
    slots[i].maskingOn.store (false);
    names[i] = ids[i] = {};
}

void Registry::addListener (TrackingListener* l)
{
    const juce::ScopedLock sl (lock);
    listeners.push_back (l);
}

void Registry::removeListener (TrackingListener* l)
{
    const juce::ScopedLock sl (lock);
    listeners.erase (std::remove (listeners.begin(), listeners.end(), l), listeners.end());
    // tracking bypass belongs to the instances that are there: with the last one gone (project closed) it is over,
    // so the next project in the same host process does not start out bypassed
    if (listeners.empty())
        tracking.store (false);
}

int Registry::getNumInstances() const
{
    const juce::ScopedLock sl (lock);
    return (int) listeners.size();
}

void Registry::setName (int i, const juce::String& name)
{
    if (i < 0 || i >= kMaxInstances)
        return;
    const juce::ScopedLock sl (lock);
    names[i] = name;
}

juce::String Registry::getPlainName (int i) const
{
    if (i < 0 || i >= kMaxInstances)
        return {};
    const juce::ScopedLock sl (lock);
    return names[i];
}

juce::String Registry::getName (int i) const
{
    if (i < 0 || i >= kMaxInstances)
        return {};
    const juce::ScopedLock sl (lock);
    auto isTaken = [this] (const juce::String& text)
    {
        for (int k = 0; k < kMaxInstances; ++k)
            if (slots[k].used.load() && names[k] == text)
                return true;
        return false;
    };
    auto text = names[i];
    int number = 1;
    for (int k = 0; k < i; ++k)
    {
        if (! slots[k].used.load() || names[k] != names[i])
            continue;
        do text = names[i] + " (" + juce::String (++number) + ")";
        while (isTaken (text));          // (somebody is really called that)
    }
    return text;
}

bool Registry::claimId (int i, const juce::String& id)
{
    const juce::ScopedLock sl (lock);
    for (int k = 0; k < kMaxInstances; ++k)
        if (k != i && slots[k].used.load() && ids[k] == id)
            return false;
    if (i >= 0 && i < kMaxInstances)
        ids[i] = id;
    return true;
}

juce::String Registry::getId (int i) const
{
    if (i < 0 || i >= kMaxInstances)
        return {};
    const juce::ScopedLock sl (lock);
    return ids[i];
}

int Registry::findById (const juce::String& id, int except) const
{
    const juce::ScopedLock sl (lock);
    for (int i = 0; i < kMaxInstances; ++i)
        if (i != except && slots[i].used.load() && ids[i] == id)
            return i;
    return -1;
}

int Registry::findByName (const juce::String& name, int except) const
{
    const juce::ScopedLock sl (lock);
    int found = -1;
    for (int i = 0; i < kMaxInstances; ++i)
    {
        if (i != except && slots[i].used.load() && names[i] == name)
        {
            if (found >= 0)
                return -1;
            found = i;
        }
    }
    return found;
}

bool Registry::anyMaskingOn() const noexcept
{
    for (auto& s : slots)
        if (s.maskingOn.load (std::memory_order_relaxed) && s.used.load (std::memory_order_relaxed))
            return true;
    return false;
}

void Registry::broadcastTracking (bool on)
{
    tracking.store (on);
    const juce::ScopedLock sl (lock);
    for (size_t i = 0; i < listeners.size(); ++i)
        listeners[i]->trackingBypassChanged (on);
}

//==============================================================================
void BandAnalyzer::prepare (double sr)
{
    int mult = 1;
    while (sr > 60000.0 * mult && mult < 8)
        mult *= 2;
    N = 4096 * mult;
    hop = N / 2;
    int order = 0;
    while ((1 << order) < N) ++order;
    fft = std::make_unique<juce::dsp::FFT> (order);
    ring.assign ((size_t) N, 0.0f);
    work.assign ((size_t) (2 * N), 0.0f);
    // performRealOnlyForwardTransform() takes its work space from the stack, but above 16384 points (sample rates over
    // 240 kHz) from the heap: nothing for the audio thread. There push() does the same transform with this one.
    workComplex.assign (N > 16384 ? (size_t) N : (size_t) 0, juce::dsp::Complex<float>());
    window.resize ((size_t) N);
    double sumSq = 0.0;
    for (int i = 0; i < N; ++i)
    {
        const double w = 0.5 - 0.5 * std::cos (2.0 * juce::MathConstants<double>::pi * i / N);
        window[(size_t) i] = (float) w;
        sumSq += w * w;
    }
    norm = (float) (4.0 / ((double) N * sumSq));   // a full-scale sine reads 0 dB
    binBand.assign ((size_t) (N / 2 + 1), -1);
    for (int k = 1; k <= N / 2; ++k)
    {
        const double z = hzToBark (k * sr / N);
        const int b = (int) std::floor ((z + 0.2) * 3.0);
        if (b >= 0 && b < kMaskBands)
            binBand[(size_t) k] = b;
    }
    reset();
}

void BandAnalyzer::reset()
{
    std::fill (ring.begin(), ring.end(), 0.0f);
    pos = count = 0;
    tonSmooth = 0.5f;
    for (auto& v : avgPower) v = 0.0f;
}

void BandAnalyzer::push (const double* a, const double* b, int n, std::atomic<float>* dst, std::atomic<float>* dstAvg,
                         std::atomic<float>& dstTonality, std::atomic<juce::uint32>* frameCounter) noexcept
{
    for (int i = 0; i < n; ++i)
    {
        ring[(size_t) pos] = (float) (b != nullptr ? 0.5 * (a[i] + b[i]) : a[i]);
        pos = (pos + 1) % N;
        if (++count < hop)
            continue;
        count = 0;

        float* w = work.data();
        for (int j = 0; j < N; ++j)
            w[j] = ring[(size_t) ((pos + j) % N)] * window[(size_t) j];
        std::fill (w + N, w + 2 * N, 0.0f);
        if (workComplex.empty())
        {
            fft->performRealOnlyForwardTransform (w, true);
        }
        else
        {
            for (int j = 0; j < N; ++j)
                workComplex[(size_t) j] = { w[j], 0.0f };
            fft->perform (workComplex.data(), reinterpret_cast<juce::dsp::Complex<float>*> (w), false);
        }

        float bands[kMaskBands] {}, peaks[kMaskBands] {};
        int counts[kMaskBands] {};
        for (int k = 1; k <= N / 2; ++k)
        {
            const int band = binBand[(size_t) k];
            if (band < 0)
                continue;
            const float p = (w[2 * k] * w[2 * k] + w[2 * k + 1] * w[2 * k + 1]) * norm;
            bands[band] += p;
            peaks[band] = juce::jmax (peaks[band], p);
            ++counts[band];
        }
        for (int j = 0; j < kMaskBands; ++j)
        {
            dst[j].store (10.0f * std::log10 (bands[j] + 1.0e-20f), std::memory_order_relaxed);
            avgPower[j] += (bands[j] - avgPower[j]) * 0.1f;
            dstAvg[j].store (10.0f * std::log10 (avgPower[j] + 1.0e-20f), std::memory_order_relaxed);
        }

        // tonality: how much of a band's power sits in its strongest bin, against what noise would give
        // (expected maximum of n exponential variables), power-weighted over the bands wide enough to tell.
        // 0 = noise-like, 1 = a single tone; 0.5 when only narrow (low) bands carry the signal.
        double num = 0.0, den = 0.0;
        for (int j = 0; j < kMaskBands; ++j)
        {
            const int nb = counts[j];
            if (nb < 6 || bands[j] <= 1.0e-18f)
                continue;
            const double ne = nb / 1.5;                                   // Hann-windowed bins are correlated
            const double noise = (std::log (ne) + 0.577) / ne;           // about the 90th percentile for noise
            const double crest = (double) peaks[j] / (double) bands[j];
            num += (double) bands[j] * juce::jlimit (0.0, 1.0, (crest - noise) / (0.55 - noise));
            den += (double) bands[j];
        }
        tonSmooth += ((den > 0.0 ? (float) (num / den) : 0.5f) - tonSmooth) * 0.3f;
        const float ton = tonSmooth;
        dstTonality.store (ton, std::memory_order_relaxed);
        if (frameCounter != nullptr)
            frameCounter->fetch_add (1, std::memory_order_relaxed);
    }
}

//==============================================================================
void readSlot (const SharedSlot& s, int signal, float* levels, float& tonality, bool averaged) noexcept
{
    for (int b = 0; b < kMaskBands; ++b)
        levels[b] = (averaged ? s.average : s.level)[signal][b].load (std::memory_order_relaxed);
    tonality = s.tonality[signal].load (std::memory_order_relaxed);
}

namespace
{
    constexpr float kFullScaleSpl = 96.0f;

    struct BandTable
    {
        float z[kMaskBands], hz[kMaskBands], quiet[kMaskBands];
        BandTable()
        {
            for (int b = 0; b < kMaskBands; ++b)
            {
                z[b] = -0.2f + ((float) b + 0.5f) / 3.0f;
                hz[b] = (float) maskBandCentreHz (b);
                const double k = hz[b] / 1000.0;
                quiet[b] = (float) (3.64 * std::pow (k, -0.8) - 6.5 * std::exp (-0.6 * (k - 3.3) * (k - 3.3))
                                    + 1.0e-3 * std::pow (k, 4.0));
            }
        }
    };
    const BandTable& table()
    {
        static const BandTable t;
        return t;
    }
}

void computeMasking (const float* maskerDb, float tonality, const float* maskeeDb, float sens, float* amount) noexcept
{
    const auto& t = table();

    // masker excitation (power sum of every band's spread)
    float exc[kMaskBands];
    for (int b = 0; b < kMaskBands; ++b)
        exc[b] = 0.0f;
    for (int k = 0; k < kMaskBands; ++k)
    {
        const float L = maskerDb[k] + kFullScaleSpl;
        if (L < -10.0f)
            continue;
        const float up = juce::jmax (5.0f, 24.0f + 230.0f / t.hz[k] - 0.2f * L);   // dB per Bark towards higher bands
        for (int b = 0; b < kMaskBands; ++b)
        {
            const float dz = t.z[b] - t.z[k];
            // flat inside the critical band (+-0.5 Bark), then the slopes
            const float att = dz >= 0.0f ? up * juce::jmax (0.0f, dz - 0.5f) : 27.0f * juce::jmax (0.0f, -dz - 0.5f);
            if (att < 80.0f)
                exc[b] += std::pow (10.0f, (L - att) * 0.1f);
        }
    }

    // maskee: level in about one critical band (the band and its two neighbours)
    float sig[kMaskBands], sigMax = -300.0f;
    for (int b = 0; b < kMaskBands; ++b)
    {
        float p = 0.0f;
        for (int j = juce::jmax (0, b - 1); j <= juce::jmin (kMaskBands - 1, b + 1); ++j)
            p += std::pow (10.0f, (maskeeDb[j] + kFullScaleSpl) * 0.1f);
        sig[b] = 10.0f * std::log10 (p + 1.0e-20f);
        sigMax = juce::jmax (sigMax, sig[b]);
    }

    const float reach = -3.0f + 27.0f * juce::jlimit (0.0f, 1.0f, sens);   // how far below the threshold still shows
    for (int b = 0; b < kMaskBands; ++b)
    {
        amount[b] = 0.0f;
        if (exc[b] <= 0.0f || sig[b] < t.quiet[b] + 3.0f || sig[b] < sigMax - 36.0f)
            continue;
        const float index = tonality * (14.5f + t.z[b]) + (1.0f - tonality) * 5.5f;
        const float threshold = 10.0f * std::log10 (exc[b]) - index;
        if (threshold < t.quiet[b])
            continue;
        // bands where the maskee is weak next to its own strongest band count for less (-18 dB: fully, -36 dB: not at all)
        const float weight = juce::jlimit (0.0f, 1.0f, (sig[b] - (sigMax - 36.0f)) / 18.0f);
        amount[b] = weight * juce::jlimit (0.0f, 1.0f, (threshold - sig[b] + reach) / 12.0f);
    }
}

} // namespace fx
