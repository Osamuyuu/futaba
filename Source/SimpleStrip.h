#pragma once

#include "BandRefs.h"

namespace fx
{

/** The Simple view's row under the graph: the eight bands to choose from and the settings of the chosen one. The settings
    are the band table's own controls, only larger; HP and LP have a slope in place of the type, and their two cutoffs
    where the other bands have their gains. */
class SimpleStrip : public juce::Component
{
public:
    explicit SimpleStrip (FxAudioProcessor&);

    void paint (juce::Graphics&) override;
    void resized() override;
    void refresh();                                  // every timer tick: what is on, what the type can do
    void show (int band);
    int getBand() const noexcept { return shown; }
    std::function<void (int)> onChoose;              // a band was picked here

    struct Chip : public LeftOnly<juce::Button>
    {
        explicit Chip (int b) : LeftOnly (bandLabel (b)), band (b) {}
        void paintButton (juce::Graphics&, bool over, bool down) override;
        const int band;
        bool on = false, chosen = false;
    };
    struct Controls
    {
        std::unique_ptr<ChoiceButton> shape;         // the type; HP and LP: the slope
        std::unique_ptr<ValueField> freq, q;
        std::unique_ptr<PairField> streams;          // the gains; HP and LP: the cutoffs
    };
    Chip& getChip (int band) { return *chips[(size_t) band]; }
    Controls& getControls (int band) { return controls[(size_t) band]; }
    PlainButton onButton;

    static constexpr int kHeight = 116;

private:
    struct Label { juce::Rectangle<int> area; juce::String name, caption; int tint; };      // tint: 0 none, 1 Transient, 2 Tonal
    void toggle (int band);

    FxAudioProcessor& proc;
    BandRefs refs[kNumBands];
    std::vector<std::unique_ptr<Chip>> chips;
    std::vector<Controls> controls;
    std::vector<Label> labels;
    int shown = 1;
    bool hasGain = true;
};

/** Lit in the title bar while something else than the normal output is heard; a click ends it. */
class ListenMark : public LeftOnly<juce::Button>
{
public:
    ListenMark() : LeftOnly ("Listen") {}
    void setModes (const juce::StringArray& names);
    const juce::String& getShownText() const noexcept { return text; }
    void paintButton (juce::Graphics&, bool over, bool down) override;

private:
    juce::String text;
};

} // namespace fx
