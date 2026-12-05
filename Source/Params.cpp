#include "Params.h"

#include <cmath>

namespace fx
{

const int kSlopeValues[5] = { 6, 12, 24, 36, 48 };
const juce::StringArray kTypeNames { "Low Shelf", "Peak", "Notch", "High Shelf", "Tilt Shelf", "Bandpass" };
const juce::StringArray kSlopeNames { "6 dB/oct", "12 dB/oct", "24 dB/oct", "36 dB/oct", "48 dB/oct" };
const juce::StringArray kSourceNames { "Full Mix", "Drums", "Kick", "Snare", "Electronic Beat", "Bass", "Acoustic Guitar",
                                       "Distorted Guitar", "Piano", "Vocal", "Strings", "Synth Lead", "Synth Pad",
                                       "Horn", "Horn Section", "Woodwinds" };
const juce::StringArray kPanModeNames { "Pan (L/R)", "Width (M/S)", "Left", "Right", "Mid", "Side" };

const BandDefault kBandDefaults[kNumBands] = {
    { HighPass, 30.0f }, { LowShelf, 100.0f }, { Peak, 250.0f }, { Peak, 700.0f },
    { Peak, 2000.0f }, { Peak, 5000.0f }, { HighShelf, 10000.0f }, { LowPass, 18000.0f },
};

juce::String formatHz (float hz)
{
    if (hz >= 10000.0f) return juce::String (hz / 1000.0f, 1) + " kHz";
    if (hz >= 1000.0f)  return juce::String (hz / 1000.0f, 2) + " kHz";
    if (hz >= 100.0f)   return juce::String (juce::roundToInt (hz)) + " Hz";
    return juce::String (hz, 1) + " Hz";
}

juce::String bandLabel (int b)
{
    return b == kBandHP ? "HP" : b == kBandLP ? "LP" : juce::String (b);
}

namespace pid
{
    juce::String band (int b, const char* what) { return "b" + juce::String (b) + "_" + what; }
    juce::String gd (const char* what, int stream) { return juce::String ("gd_") + what + (stream == kT ? "T" : "N"); }

    const juce::String source ("source"), srclock ("srclock"), sep ("sep"), decay ("decay"), smooth ("smooth"), solo ("solo");
    const juce::String gdOn ("gd_on"), gdPre ("gd_pre"), gdKey ("gd_key");
    const juce::String outT ("outT"), outN ("outN"), phase ("phase"), mpmode ("mpmode"), mpT ("mpT"), mpN ("mpN"),
                       sclT ("sclT"), sclN ("sclN"), bypass ("bypass"), eqbyp ("eqbyp"), trkbyp ("trkbyp"), delta ("delta");
    const juce::String maskOn ("mask_on"), maskType ("mask_type"), maskSens ("mask_sens"), maskDir ("mask_dir"), maskRef ("mask_ref");
    const juce::String anOn ("an_on"), anSrc ("an_src"), anRoute ("an_route"), anRes ("an_res"), anDecay ("an_decay"), anFreeze ("an_freeze");

    bool isGlobal (const juce::String& id)
    {
        return id == bypass || id == eqbyp || id == trkbyp || id == srclock || id == solo || id == delta
            || id.startsWith ("mask_") || id.startsWith ("an_");
    }
}

namespace
{
    using Range = juce::NormalisableRange<float>;
    using FloatAttr = juce::AudioParameterFloatAttributes;
    using Layout = juce::AudioProcessorValueTreeState::ParameterLayout;

    float num (const juce::String& s) { return s.retainCharacters ("-0123456789.").getFloatValue(); }

    Range logRange (float lo, float hi)
    {
        return Range (lo, hi,
                      [] (float s, float e, float n) { return s * std::pow (e / s, n); },
                      [] (float s, float e, float v) { return std::log (juce::jlimit (s, e, v) / s) / std::log (e / s); },
                      [] (float s, float e, float v) { return juce::jlimit (s, e, v); });
    }

    // 0 = Auto, otherwise lo..hi on a log scale (Auto takes the bottom 4 % of the travel)
    Range autoLogRange (float lo, float hi)
    {
        return Range (0.0f, hi,
                      [lo] (float, float e, float n) { return n < 0.04f ? 0.0f : lo * std::pow (e / lo, (n - 0.04f) / 0.96f); },
                      [lo] (float, float e, float v) { return v < lo ? 0.0f : 0.04f + 0.96f * std::log (juce::jmin (v, e) / lo) / std::log (e / lo); },
                      [lo] (float, float e, float v) { return v < lo * 0.999f ? 0.0f : juce::jmin (v, e); });
    }

    FloatAttr fmt (juce::String unit, int decimals)
    {
        return FloatAttr()
            .withLabel (unit)
            .withStringFromValueFunction ([unit, decimals] (float v, int) { return juce::String (v, decimals) + (unit.isEmpty() ? "" : " " + unit); })
            .withValueFromStringFunction ([] (const juce::String& s) { return num (s); });
    }

    FloatAttr fmtHz()
    {
        return FloatAttr()
            .withLabel ("Hz")
            .withStringFromValueFunction ([] (float v, int) { return formatHz (v); })
            .withValueFromStringFunction ([] (const juce::String& s)
                                          { return num (s) * (s.containsIgnoreCase ("k") ? 1000.0f : 1.0f); });
    }

    // dB value where 0 reads "-" (dynamics range: off)
    FloatAttr fmtRange()
    {
        return FloatAttr()
            .withLabel ("dB")
            .withStringFromValueFunction ([] (float v, int) { return std::abs (v) < 0.05f ? juce::String ("-") : juce::String (v, 1) + " dB"; })
            .withValueFromStringFunction ([] (const juce::String& s) { return num (s); });
    }

    FloatAttr fmtRatio()
    {
        return FloatAttr()
            .withStringFromValueFunction ([] (float v, int) { return juce::String (v, v < 10.0f ? 2 : 1) + ":1"; })
            .withValueFromStringFunction ([] (const juce::String& s) { return num (s.upToFirstOccurrenceOf (":", false, false)); });
    }

    FloatAttr fmtAutoTime()
    {
        return FloatAttr()
            .withStringFromValueFunction ([] (float v, int)
                                          {
                                              if (v <= 0.0f) return juce::String ("Auto");
                                              if (v >= 1000.0f) return juce::String (v / 1000.0f, 2) + " s";
                                              return juce::String (v, v < 10.0f ? 1 : 0) + " ms";
                                          })
            .withValueFromStringFunction ([] (const juce::String& s)
                                          {
                                              if (s.containsIgnoreCase ("a")) return 0.0f;
                                              const bool sec = s.containsIgnoreCase ("s") && ! s.containsIgnoreCase ("ms");
                                              return num (s) * (sec ? 1000.0f : 1.0f);
                                          });
    }

    // pan: -100 (L / mid only) .. +100 (R / side only)
    FloatAttr fmtPan()
    {
        return FloatAttr()
            .withStringFromValueFunction ([] (float v, int)
                                          {
                                              const int i = juce::roundToInt (v);
                                              return i == 0 ? juce::String ("C") : (i < 0 ? "L" + juce::String (-i) : "R" + juce::String (i));
                                          })
            .withValueFromStringFunction ([] (const juce::String& s)
                                          {
                                              const float v = std::abs (num (s));
                                              return s.containsIgnoreCase ("l") || s.contains ("-") ? -v : v;
                                          });
    }

    void addFloat (Layout& l, const juce::String& id, const juce::String& name, Range range, float def, FloatAttr attr,
                   bool automatable = true)
    {
        l.add (std::make_unique<juce::AudioParameterFloat> (juce::ParameterID { id, 1 }, name, range, def,
                                                            attr.withAutomatable (automatable)));
    }
    void addChoice (Layout& l, const juce::String& id, const juce::String& name, const juce::StringArray& items, int def,
                    bool automatable = true)
    {
        l.add (std::make_unique<juce::AudioParameterChoice> (juce::ParameterID { id, 1 }, name, items, def,
                                                             juce::AudioParameterChoiceAttributes().withAutomatable (automatable)));
    }
    void addBool (Layout& l, const juce::String& id, const juce::String& name, bool def, bool automatable = true, int versionHint = 1)
    {
        l.add (std::make_unique<juce::AudioParameterBool> (juce::ParameterID { id, versionHint }, name, def,
                                                           juce::AudioParameterBoolAttributes().withAutomatable (automatable)));
    }
}

juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout()
{
    Layout l;
    const juce::StringArray tri { "Off", "Transient", "Both", "Tonal" };
    const juce::StringArray keys { "Split", "All", "External" };

    // split
    addChoice (l, pid::source, "Source", kSourceNames, 0);
    addBool (l, pid::srclock, "Source Lock", false, false);
    addFloat (l, pid::sep, "Transient Separation", Range (0.0f, 100.0f, 0.1f), 50.0f, fmt ("%", 0));
    addFloat (l, pid::decay, "Transient Decay", Range (0.0f, 100.0f, 0.1f), 0.0f, fmt ("%", 0));
    addFloat (l, pid::smooth, "Smoothing", Range (0.0f, 50.0f, 0.1f), 0.0f, fmt ("ms", 1));
    addChoice (l, pid::solo, "Solo", { "Off", "Transient", "Tonal" }, 0);

    // bands
    for (int b = 0; b < kNumBands; ++b)
    {
        const juce::String n = (isNumbered (b) ? "B" : "") + bandLabel (b) + " ";
        const bool numbered = isNumbered (b);
        addBool (l, pid::band (b, "on"), n + "Active", false);
        if (numbered)
            addChoice (l, pid::band (b, "type"), n + "Type", kTypeNames, kBandDefaults[b].type);
        addChoice (l, pid::band (b, "slope"), n + "Slope", kSlopeNames, 1);
        addFloat (l, pid::band (b, "freq"), n + (numbered ? "Freq" : "Freq T"), logRange (20.0f, 20000.0f), kBandDefaults[b].freq, fmtHz());
        if (! numbered)
            addFloat (l, pid::band (b, "freq2"), n + "Freq Tn", logRange (20.0f, 20000.0f), kBandDefaults[b].freq, fmtHz());
        for (int s = 0; s < 2; ++s)
        {
            const juce::String sn = s == kT ? " T" : " Tn";
            const char* sx = s == kT ? "T" : "N";
            auto id = [b, sx] (const char* w) { return pid::band (b, (juce::String (w) + sx).toRawUTF8()); };
            if (numbered)
                addFloat (l, id ("g"), n + "Gain" + sn, Range (-30.0f, 30.0f, 0.01f), 0.0f, fmt ("dB", 1));
            addFloat (l, id ("q"), n + "Q" + sn, logRange (0.1f, 20.0f), 1.0f, fmt ("", 2));
            if (numbered)
            {
                addFloat (l, id ("r"), n + "Range" + sn, Range (-30.0f, 30.0f, 0.01f), 0.0f, fmtRange());
                addFloat (l, id ("th"), n + "Thresh" + sn, Range (-90.0f, 0.0f, 0.01f), -30.0f, fmt ("dB", 1));
                addFloat (l, id ("ra"), n + "Ratio" + sn, logRange (1.0f, 20.0f), 2.0f, fmtRatio());
                addFloat (l, id ("at"), n + "Attack" + sn, autoLogRange (0.5f, 500.0f), 0.0f, fmtAutoTime());
                addFloat (l, id ("rl"), n + "Release" + sn, autoLogRange (5.0f, 5000.0f), 0.0f, fmtAutoTime());
            }
            addFloat (l, id ("p"), n + "Pan" + sn, Range (-100.0f, 100.0f, 0.1f), 0.0f, fmtPan());
        }
        if (numbered)
        {
            addChoice (l, pid::band (b, "nsrc"), n + "Notch Source", { "Transient", "Both", "Tonal" }, 1);
            addChoice (l, pid::band (b, "dyn"), n + "Dynamics", tri, 0);
            addChoice (l, pid::band (b, "key"), n + "Key Source", keys, 0);
            addChoice (l, pid::band (b, "kw"), n + "Key Width", { "Band", "Full Spectrum" }, 0);
        }
        addChoice (l, pid::band (b, "pmode"), n + "Pan Mode", kPanModeNames, 0);
    }

    // global dynamics
    addChoice (l, pid::gdOn, "Global Dyn", tri, 0);
    addChoice (l, pid::gdPre, "Global Dyn Routing", { "Pre", "Post" }, 0);
    addChoice (l, pid::gdKey, "Global Dyn Key", keys, 0);
    for (int s = 0; s < 2; ++s)
    {
        const juce::String sn = s == kT ? " T" : " Tn";
        addFloat (l, pid::gd ("r", s), "Global Dyn Range" + sn, Range (-30.0f, 30.0f, 0.01f), 0.0f, fmtRange());
        addFloat (l, pid::gd ("th", s), "Global Dyn Thresh" + sn, Range (-90.0f, 0.0f, 0.01f), -30.0f, fmt ("dB", 1));
        addFloat (l, pid::gd ("kn", s), "Global Dyn Knee" + sn, Range (0.0f, 30.0f, 0.01f), 6.0f, fmt ("dB", 1));
        addFloat (l, pid::gd ("ra", s), "Global Dyn Ratio" + sn, logRange (1.0f, 20.0f), 2.0f, fmtRatio());
        addFloat (l, pid::gd ("at", s), "Global Dyn Attack" + sn, autoLogRange (0.5f, 500.0f), 0.0f, fmtAutoTime());
        addFloat (l, pid::gd ("rl", s), "Global Dyn Release" + sn, autoLogRange (5.0f, 5000.0f), 0.0f, fmtAutoTime());
    }

    // master
    addFloat (l, pid::outT, "Output T", Range (-30.0f, 30.0f, 0.01f), 0.0f, fmt ("dB", 1));
    addFloat (l, pid::outN, "Output Tn", Range (-30.0f, 30.0f, 0.01f), 0.0f, fmt ("dB", 1));
    addBool (l, pid::phase, "Phase Invert", false);
    addChoice (l, pid::mpmode, "Master Pan Mode", { "Pan", "M/S" }, 0);
    addFloat (l, pid::mpT, "Master Pan T", Range (-100.0f, 100.0f, 0.1f), 0.0f, fmtPan());
    addFloat (l, pid::mpN, "Master Pan Tn", Range (-100.0f, 100.0f, 0.1f), 0.0f, fmtPan());
    addFloat (l, pid::sclT, "EQ Scale T", Range (0.0f, 200.0f, 0.1f), 100.0f, fmt ("%", 0));
    addFloat (l, pid::sclN, "EQ Scale Tn", Range (0.0f, 200.0f, 0.1f), 100.0f, fmt ("%", 0));
    addBool (l, pid::bypass, "Bypass", false);
    addBool (l, pid::eqbyp, "EQ Bypass", false);
    addBool (l, pid::trkbyp, "Tracking Bypass", false, false);

    // masking detection / analyzer (view settings)
    addBool (l, pid::maskOn, "Masking", false, false);
    addChoice (l, pid::maskType, "Masking Type", { "Realtime", "Histogram", "Both" }, 2, false);
    addFloat (l, pid::maskSens, "Masking Sensitivity", Range (1.0f, 100.0f, 1.0f), 50.0f, fmt ("%", 0), false);
    addBool (l, pid::maskDir, "Masking Direction", false, false);   // off: this masks reference, on: reference masks this
    {
        juce::StringArray refs { "None", "Sidechain" };
        for (int i = 0; i < kMaxMaskRefs - 2; ++i)
            refs.add ("Instance " + juce::String (i + 1));
        addChoice (l, pid::maskRef, "Masking Reference", refs, 0, false);
    }
    addBool (l, pid::anOn, "Analyzer", true, false);
    addChoice (l, pid::anSrc, "Analyzer Source", { "All", "Split", "Transient", "Tonal" }, 1, false);
    addChoice (l, pid::anRoute, "Analyzer Routing", { "Pre", "Post", "Pre + Post" }, 1, false);
    addChoice (l, pid::anRes, "Analyzer Resolution", { "Best for Time", "Better for Time", "Better for Frequency", "Best for Frequency" }, 2, false);
    addChoice (l, pid::anDecay, "Analyzer Decay", { "Very Fast", "Fast", "Medium", "Slow" }, 2, false);
    addBool (l, pid::anFreeze, "Analyzer Freeze", false, false);

    // added in 1.1.0 (version hint 2: after the parameters above for hosts that go by position)
    addBool (l, pid::delta, "Delta", false, true, 2);

    return l;
}

} // namespace fx
