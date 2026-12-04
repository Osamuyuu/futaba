#pragma once

#include "BandRefs.h"

namespace fx
{

/** Popout with every control of the global dynamics. */
class GlobalDynPanel : public juce::Component
{
public:
    explicit GlobalDynPanel (FxAudioProcessor&);
    void paint (juce::Graphics&) override;
    void resized() override;
    static constexpr int kWidth = 268, kHeight = 232;

    ChoiceButton routing, key;
    PairField thresh, knee, ratio, attack, release;
};

/** Right-hand column: Transient / Tonal meters, master controls, the three bypasses. */
class MasterPanel : public juce::Component
{
public:
    explicit MasterPanel (FxAudioProcessor&);

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
    void tick (bool fresh, float dt, double nowMs);
    void refresh();

    juce::PopupMenu createGdMenu() const;
    void gdMenuChosen (int);

    juce::TextButton soloT { "Solo T" }, soloN { "Solo Tn" }, gdButton { "G" }, gdPopout, panModeButton { "PAN" };
    PairField output, range, pan, scale;
    ParamToggle phase, bypass, eqBypass;
    juce::TextButton tracking { "Tracking Bypass" };
    std::function<void()> onGdPopout;

    float testPeak (int s) const noexcept { return level[s]; }
    float testRms (int s) const noexcept { return rmsDb[s]; }
    bool testClip (int s) const noexcept { return clipped[s]; }
    juce::Rectangle<int> getClipArea (int s) const noexcept { return clipBox[s]; }

private:
    FxAudioProcessor& proc;
    juce::RangedAudioParameter* pSolo = nullptr;
    juce::RangedAudioParameter* pGdOn = nullptr;
    juce::RangedAudioParameter* pGdR[2] {};
    juce::RangedAudioParameter* pMpMode = nullptr;
    juce::RangedAudioParameter* pTrk = nullptr;
    float level[2] { -100.0f, -100.0f }, hold[2] { -100.0f, -100.0f }, rmsDb[2] { -100.0f, -100.0f }, gdDb[2] {};
    double holdUntil[2] {};
    bool clipped[2] {};
    juce::Rectangle<int> meterArea, clipBox[2], rows[8];
};

} // namespace fx
