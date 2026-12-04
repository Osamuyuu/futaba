#pragma once

#include "PluginProcessor.h"
#include "Widgets.h"

namespace fx
{

/** The parameters of one band, looked up once (null where a band has no such control). */
struct BandRefs
{
    int band = 0;
    juce::RangedAudioParameter* on = nullptr;
    juce::RangedAudioParameter* type = nullptr;
    juce::RangedAudioParameter* slope = nullptr;
    juce::RangedAudioParameter* freq[2] {};     // numbered bands: the same parameter twice
    juce::RangedAudioParameter* g[2] {};
    juce::RangedAudioParameter* q[2] {};
    juce::RangedAudioParameter* r[2] {};
    juce::RangedAudioParameter* pan[2] {};
    juce::RangedAudioParameter* nsrc = nullptr;
    juce::RangedAudioParameter* dyn = nullptr;
    juce::RangedAudioParameter* pmode = nullptr;

    void init (juce::AudioProcessorValueTreeState& s, int b)
    {
        band = b;
        auto p = [&s, b] (const char* w) { return s.getParameter (pid::band (b, w)); };
        on = p ("on"); type = p ("type"); slope = p ("slope");
        freq[0] = p ("freq"); freq[1] = isNumbered (b) ? freq[0] : p ("freq2");
        g[0] = p ("gT"); g[1] = p ("gN"); q[0] = p ("qT"); q[1] = p ("qN"); r[0] = p ("rT"); r[1] = p ("rN");
        pan[0] = p ("pT"); pan[1] = p ("pN");
        nsrc = p ("nsrc"); dyn = p ("dyn"); pmode = p ("pmode");
    }

    bool isOn() const { return on->getValue() > 0.5f; }
    int typeIndex() const { return band == kBandHP ? (int) HighPass : band == kBandLP ? (int) LowPass : juce::roundToInt (plainValue (type)); }
    int slopeIndex() const { return juce::roundToInt (plainValue (slope)); }
    bool hasGain() const { return typeHasGain (typeIndex()); }
    float gain (int s) const { return hasGain() ? plainValue (g[s]) : 0.0f; }
    int dynMode() const { return dyn != nullptr ? juce::roundToInt (plainValue (dyn)) : (int) TriOff; }
    bool dynFor (int s) const
    {
        const int d = dynMode();
        return hasGain() && (d == TriBoth || (d == TriTransient && s == kT) || (d == TriTonal && s == kN));
    }
    int panMode() const { return juce::roundToInt (plainValue (pmode)); }
    /** Transient and Tonal differ in what the plot shows as the handle position. */
    bool isSplit() const
    {
        if (isNumbered (band))
            return hasGain() && std::abs (plainValue (g[0]) - plainValue (g[1])) > 0.049f;
        return std::abs (std::log (plainValue (freq[0]) / plainValue (freq[1]))) > 0.004f;
    }
};

} // namespace fx
