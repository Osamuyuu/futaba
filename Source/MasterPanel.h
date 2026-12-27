#pragma once

#include <deque>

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
    static constexpr int kWidth = 284, kHeight = 236;

    ChoiceButton routing, key;
    PairField thresh, knee, ratio, attack, release;

private:
    static constexpr int kTop = 32, kRow = 28;
    HintArea nameHints[7];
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
    void setSimple (bool);                           // the Simple view: meters, solo and output, larger

    juce::PopupMenu createGdMenu() const;
    void gdMenuChosen (int);

    PlainButton soloT { "Solo T" }, soloN { "Solo Tn" }, gdButton { "G" }, gdPopout, panModeButton { "PAN" };
    PairField output, range, pan, scale;
    ParamToggle phase, delta, bypass, eqBypass;
    PlainButton tracking { "Tracking Bypass" }, matchButton;
    std::function<void()> onGdPopout;

    float testPeak (int s) const noexcept { return level[s]; }
    float testRms (int s) const noexcept { return rmsDb[s]; }
    bool testClip (int s) const noexcept { return clipped[s]; }
    bool testMatchValid() const noexcept { return matchValid; }
    float testMatchDb() const noexcept { return matchDb; }
    juce::Rectangle<int> getClipArea (int s) const noexcept { return clipBox[s]; }
    juce::Rectangle<int> getMeterArea() const noexcept { return meterArea; }

private:
    void drawMeters (juce::Graphics&);
    void layoutSimple();
    void layoutFull();

    FxAudioProcessor& proc;
    bool simple = false;
    juce::RangedAudioParameter* pSolo = nullptr;
    juce::RangedAudioParameter* pGdOn = nullptr;
    juce::RangedAudioParameter* pGdR[2] {};
    juce::RangedAudioParameter* pMpMode = nullptr;
    float level[2] { -100.0f, -100.0f }, hold[2] { -100.0f, -100.0f }, rmsDb[2] { -100.0f, -100.0f }, gdDb[2] {};
    struct Peak { double at; float db; };
    std::deque<Peak> peaks[2];                       // of the last 1.5 s, each lower than the one before it: the first is the highest
    bool clipped[2] {}, matchValid = false;
    float matchDb = 0.0f;
    juce::Rectangle<int> meterArea, clipBox[2], rows[9], simpleNames[2];
    HintArea meterHint, lampHints[2], nameHints[5];
};

} // namespace fx
