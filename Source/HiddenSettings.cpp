#include "HiddenSettings.h"

namespace fx
{

namespace
{
    bool isAway (juce::RangedAudioParameter* p)      // from its default
    {
        return p != nullptr && std::abs (p->getValue() - p->getDefaultValue()) > 1.0e-4f;
    }

    juce::String textOf (juce::RangedAudioParameter* p) { return p->getCurrentValueAsText(); }

    // "-6.0 dB", or both where Transient and Tonal differ
    juce::String pairText (juce::RangedAudioParameter* t, juce::RangedAudioParameter* n)
    {
        const auto a = textOf (t), b = textOf (n);
        return a == b ? a : "T " + a + " / Tn " + b;
    }

    juce::String triName (int tri) { return tri == TriTransient ? "Transient" : tri == TriTonal ? "Tonal" : "Both"; }
    bool touches (int tri, int stream) { return tri == TriBoth || tri == (stream == kT ? (int) TriTransient : (int) TriTonal); }
}

juce::StringArray hiddenSettings (FxAudioProcessor& proc)
{
    juce::StringArray list;
    auto par = [&proc] (const juce::String& id) { return proc.apvts.getParameter (id); };
    const bool stereo = proc.isStereo();
    bool anyOn = false;

    for (int b = 0; b < kNumBands; ++b)
    {
        BandRefs r;
        r.init (proc.apvts, b);
        if (! r.isOn())
            continue;
        anyOn = true;
        juce::StringArray what;
        if ((r.dynFor (kT) && isAway (r.r[kT])) || (r.dynFor (kN) && isAway (r.r[kN])))
            what.add ("Dynamics " + triName (r.dynMode()) + ", Range "
                      + (r.dynMode() == TriBoth ? pairText (r.r[kT], r.r[kN]) : textOf (r.r[r.dynMode() == TriTransient ? kT : kN])));
        if (stereo)
        {
            const int mode = r.panMode();
            if (mode != PanLR && mode != WidthMS)
                what.add (kPanModeNames[mode]);
            else if (isAway (r.pan[kT]) || isAway (r.pan[kN]))
                what.add ((mode == PanLR ? "Pan " : "Width ") + pairText (r.pan[kT], r.pan[kN]));
        }
        if (isNumbered (b) && isAway (r.slope))
            what.add ("Slope " + textOf (r.slope));
        if (r.typeIndex() == Notch && isAway (r.nsrc))
            what.add ("Notch Source " + textOf (r.nsrc));
        if (! what.isEmpty())
            list.add ("Band " + bandLabel (b) + ": " + what.joinIntoString (", "));
    }

    const int gd = juce::roundToInt (plainValue (par (pid::gdOn)));
    auto* gdT = par (pid::gd ("r", kT));
    auto* gdN = par (pid::gd ("r", kN));
    if (gd != TriOff && ((touches (gd, kT) && isAway (gdT)) || (touches (gd, kN) && isAway (gdN))))
        list.add ("Global Dynamics " + triName (gd) + ", Range " + (gd == TriBoth ? pairText (gdT, gdN) : textOf (gd == TriTransient ? gdT : gdN)));
    if (stereo && (isAway (par (pid::mpT)) || isAway (par (pid::mpN))))
        list.add ((plainValue (par (pid::mpmode)) > 0.5f ? "M/S " : "Pan ") + pairText (par (pid::mpT), par (pid::mpN)));
    if (anyOn && (isAway (par (pid::sclT)) || isAway (par (pid::sclN))))
        list.add ("Scale " + pairText (par (pid::sclT), par (pid::sclN)));
    if (isAway (par (pid::phase)))
        list.add ("Phase Invert");
    if (isAway (par (pid::delta)))
        list.add ("Listen Delta");
    if (proc.soloBand.load() >= 0)
        list.add ("Band " + bandLabel (proc.soloBand.load()) + " Solo " + triName (proc.soloBandSrc.load()));
    if (anyOn && isAway (par (pid::eqbyp)))
        list.add ("EQ Bypass");
    if (Registry::get().isTrackingBypassed())
        list.add ("Tracking Bypass");
    if (isAway (par (pid::sep)))     list.add ("Transient Separation " + textOf (par (pid::sep)));
    if (isAway (par (pid::decay)))   list.add ("Transient Decay " + textOf (par (pid::decay)));
    if (isAway (par (pid::smooth)))  list.add ("Smoothing " + textOf (par (pid::smooth)));
    if (isAway (par (pid::srclock))) list.add ("Source Lock");

    // the spectrum behind the curves is not the usual one
    if (isAway (par (pid::anOn)))
        list.add ("Analyzer Off");
    else
    {
        juce::StringArray an;
        if (isAway (par (pid::anSrc)))    an.add ("Source " + textOf (par (pid::anSrc)));
        if (isAway (par (pid::anRoute)))  an.add (textOf (par (pid::anRoute)));
        if (isAway (par (pid::anRes)))    an.add ("Resolution " + textOf (par (pid::anRes)));
        if (isAway (par (pid::anDecay)))  an.add ("Decay " + textOf (par (pid::anDecay)));
        if (isAway (par (pid::anFreeze))) an.add ("Freeze");
        if (! an.isEmpty())
            list.add ("Analyzer: " + an.joinIntoString (", "));
    }
    return list;
}

juce::StringArray listeningModes (FxAudioProcessor& proc)
{
    juce::StringArray list;
    auto value = [&proc] (const juce::String& id) { return juce::roundToInt (plainValue (proc.apvts.getParameter (id))); };
    if (Registry::get().isTrackingBypassed()) list.add ("TRACKING BYPASS");
    if (value (pid::eqbyp) != 0)              list.add ("EQ BYPASS");
    if (value (pid::delta) != 0)              list.add ("LISTEN: DELTA");
    if (value (pid::solo) != 0)               list.add (value (pid::solo) == 1 ? "LISTEN: TRANSIENT" : "LISTEN: TONAL");
    if (proc.soloBand.load() >= 0)            list.add ("LISTEN: BAND " + bandLabel (proc.soloBand.load()));
    return list;
}

void endListening (FxAudioProcessor& proc)
{
    if (Registry::get().isTrackingBypassed())
        proc.setTrackingBypass (false);
    for (const auto& id : { pid::eqbyp, pid::delta, pid::solo })
        if (auto* p = proc.apvts.getParameter (id); plainValue (p) > 0.5f)
            setPlainGesture (p, 0.0f);
    proc.soloBand.store (-1);
}

} // namespace fx
