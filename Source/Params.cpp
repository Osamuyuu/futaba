#include "Params.h"

#include <cmath>
#include <memory>
#include <string>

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

    // Text typed into a value: with the Korean input mode on, the unit letters arrive as the Hangul on the same keys
    // ("2.5k" as 2.5 and a vowel), and other input methods send full-width digits. Both are read as the keys pressed. So
    // are the minus sign and the dashes of a printed text (the hints and the manual have them) and the blanks in one.
    juce::String asTypedKeys (const juce::String& s)
    {
        static const char* const lead[19] = { "r", "R", "s", "e", "E", "f", "a", "q", "Q", "t", "T", "d", "w", "W", "c", "z", "x", "v", "g" };
        static const char* const vowel[21] = { "k", "o", "i", "O", "j", "p", "u", "P", "h", "hk", "ho", "hl", "y", "n", "nj", "np", "nl", "b", "m", "ml", "l" };
        static const char* const tail[28] = { "", "r", "R", "rt", "s", "sw", "sg", "e", "f", "fr", "fa", "fq", "ft", "fx", "fv", "fg", "a", "q", "qt", "t", "T",
                                              "d", "w", "c", "z", "x", "v", "g" };
        static const char* const single[30] = { "r", "R", "rt", "s", "sw", "sg", "e", "E", "f", "fr", "fa", "fq", "ft", "fx", "fv", "fg", "a", "q", "Q", "qt",
                                                "t", "T", "d", "w", "W", "c", "z", "x", "v", "g" };
        juce::String out;
        for (auto p = s.getCharPointer(); ! p.isEmpty();)
        {
            const auto c = (juce::uint32) p.getAndAdvance();
            if (c >= 0xff01 && c <= 0xff5e)             // full-width ASCII
                out += (juce::juce_wchar) (c - 0xfee0);
            else if (c == 0x2212 || (c >= 0x2010 && c <= 0x2015))
                out += '-';
            else if (c == 0x00a0 || (c >= 0x2000 && c <= 0x200a) || c == 0x202f || c == 0x3000)
                out += ' ';
            else if (c >= 0x3131 && c <= 0x314e)        // a consonant on its own
                out += single[c - 0x3131];
            else if (c >= 0x314f && c <= 0x3163)        // a vowel on its own
                out += vowel[c - 0x314f];
            else if (c >= 0xac00 && c <= 0xd7a3)        // a syllable the input method has put together
            {
                const auto k = c - 0xac00;
                out << lead[k / 588] << vowel[(k % 588) / 28] << tail[k % 28];
            }
            else
                out += (juce::juce_wchar) c;
        }
        return out;
    }

    // The first number in the text ("4:1" is 4, "1/3" is 1). A comma is the decimal point ("3,5", "0,125"), unless it can
    // only separate thousands ("1,200.5") or is followed by three digits where the control goes that far: "1,200" in a
    // frequency. top is the control's highest value in the unit that was typed. "1 200" is read like "1,200".
    float num (const juce::String& s, float top = 0.0f)
    {
        std::string t, n;
        for (auto p = s.getCharPointer(); ! p.isEmpty();)
        {
            const auto c = p.getAndAdvance();
            t += c < 128 ? (char) c : '?';
        }
        auto digit = [&t] (size_t i) { return i < t.size() && t[i] >= '0' && t[i] <= '9'; };
        auto point = [&t, digit] (size_t i) { return i < t.size() && (t[i] == '.' || t[i] == ',') && digit (i + 1); };

        size_t i = 0;
        while (i < t.size() && ! digit (i) && ! point (i))
            ++i;
        auto before = i;
        while (before > 0 && t[before - 1] == ' ')
            --before;
        if (before > 0 && t[before - 1] == '-')
            n = "-";

        const auto first = i;
        bool zero = true;
        for (; digit (i); ++i)
        {
            zero = zero && t[i] == '0';
            n += t[i];
        }
        if (i > first && i - first <= 3 && ! zero && i < t.size() && (t[i] == ',' || t[i] == ' ' || t[i] == '\''))
        {
            auto end = i;
            while (end < t.size() && t[end] == t[i] && digit (end + 1) && digit (end + 2) && digit (end + 3) && ! digit (end + 4))
                end += 4;
            if (end > i && (top >= 1000.0f || end > i + 4 || (end < t.size() && t[end] == '.' && digit (end + 1))))
                for (; i < end; ++i)
                    if (digit (i))
                        n += t[i];
        }
        if (point (i))
            for (n += '.', ++i; digit (i); ++i)
                n += t[i];
        return juce::String (n).getFloatValue();
    }

    // "-0.0": a value that rounds to zero is written without the minus sign
    juce::String noMinusZero (const juce::String& s) { return s.startsWithChar ('-') && ! s.containsAnyOf ("123456789") ? s.substring (1) : s; }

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

    // The value texts end in their unit. The parameters get no unit label besides: a host that prints the text and the
    // label (VST3: the units field) would show the unit twice. (JUCE's Audio Unit wrapper never reads the label.)
    FloatAttr fmt (juce::String unit, int decimals)
    {
        return FloatAttr()
            .withStringFromValueFunction ([unit, decimals] (float v, int) { return noMinusZero (juce::String (v, decimals)) + (unit.isEmpty() ? "" : " " + unit); })
            .withValueFromStringFunction ([] (const juce::String& s) { return num (s); });
    }

    FloatAttr fmtHz()
    {
        return FloatAttr()
            .withStringFromValueFunction ([] (float v, int) { return formatHz (v); })
            .withValueFromStringFunction ([] (const juce::String& s)
                                          {
                                              const bool k = s.containsIgnoreCase ("k");
                                              return num (s, k ? 20.0f : 20000.0f) * (k ? 1000.0f : 1.0f);
                                          });
    }

    // dB value where 0 reads "-" (dynamics range: off)
    FloatAttr fmtRange()
    {
        return FloatAttr()
            .withStringFromValueFunction ([] (float v, int) { return std::abs (v) < 0.05f ? juce::String ("-") : juce::String (v, 1) + " dB"; })
            .withValueFromStringFunction ([] (const juce::String& s) { return num (s); });
    }

    FloatAttr fmtRatio()
    {
        return FloatAttr()
            .withStringFromValueFunction ([] (float v, int) { return juce::String (v, v < 10.0f ? 2 : 1) + ":1"; })
            .withValueFromStringFunction ([] (const juce::String& s) { return num (s.upToFirstOccurrenceOf (":", false, false)); });
    }

    // 0 = Auto, otherwise lo..hi; a shorter time typed in is the shortest there is, not Auto
    FloatAttr fmtAutoTime (float lo, float hi)
    {
        return FloatAttr()
            .withStringFromValueFunction ([] (float v, int)
                                          {
                                              if (v <= 0.0f) return juce::String ("Auto");
                                              if (v >= 999.5f) return juce::String (v / 1000.0f, 2) + " s";
                                              // (juce::String (v, 0) would not round: it writes the float out in full)
                                              return (v < 9.95f ? juce::String (v, 1) : juce::String (juce::roundToInt (v))) + " ms";
                                          })
            .withValueFromStringFunction ([lo, hi] (const juce::String& s)
                                          {
                                              if (s.containsIgnoreCase ("a")) return 0.0f;
                                              const bool sec = s.containsIgnoreCase ("s") && ! s.containsIgnoreCase ("ms");
                                              const float unit = sec ? 1000.0f : 1.0f;
                                              const float v = num (s, hi / unit) * unit;
                                              return v > 0.0f ? juce::jmax (lo, v) : 0.0f;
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

    // Every typed text, in the editor or in a host's own field, passes through here first. Text without a number is
    // accepted only if it is the start of what the parameter itself shows for it ("Auto", "C", "-"); otherwise the value
    // stays where it is (it used to become 0: 0 dB of Thresh, 20 Hz). The function is made before its parameter, so it
    // reaches the parameter through a holder that is filled in once that exists.
    void addFloat (Layout& l, const juce::String& id, const juce::String& name, Range range, float def, FloatAttr attr,
                   bool automatable = true)
    {
        auto self = std::make_shared<juce::AudioParameterFloat*> (nullptr);
        const auto parse = attr.getValueFromStringFunction();
        const auto show = attr.getStringFromValueFunction();
        attr = attr.withValueFromStringFunction ([self, def, parse, show] (const juce::String& text)
        {
            const auto t = asTypedKeys (text).trim();
            const float v = parse (t);
            if (t.containsAnyOf ("0123456789") || (t.isNotEmpty() && show (v, 64).startsWithIgnoreCase (t)))
                return v;
            return *self != nullptr ? (*self)->get() : def;
        });
        auto p = std::make_unique<juce::AudioParameterFloat> (juce::ParameterID { id, 1 }, name, range, def, attr.withAutomatable (automatable));
        *self = p.get();
        l.add (std::move (p));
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
                addFloat (l, id ("at"), n + "Attack" + sn, autoLogRange (0.5f, 500.0f), 0.0f, fmtAutoTime (0.5f, 500.0f));
                addFloat (l, id ("rl"), n + "Release" + sn, autoLogRange (5.0f, 5000.0f), 0.0f, fmtAutoTime (5.0f, 5000.0f));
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
        addFloat (l, pid::gd ("at", s), "Global Dyn Attack" + sn, autoLogRange (0.5f, 500.0f), 0.0f, fmtAutoTime (0.5f, 500.0f));
        addFloat (l, pid::gd ("rl", s), "Global Dyn Release" + sn, autoLogRange (5.0f, 5000.0f), 0.0f, fmtAutoTime (5.0f, 5000.0f));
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
