#pragma once

#include "BandRefs.h"

namespace fx
{

/** One column of the band editors: HP, 1..6 or LP. */
class BandColumn : public juce::Component
{
public:
    BandColumn (FxAudioProcessor&, int band);

    void paint (juce::Graphics&) override;
    void resized() override;
    void refresh();                                  // every timer tick: what is enabled / shown
    void setLayout (bool panPanel, bool collapsed, bool dynRows, bool dynOpen);

    int band;
    BandRefs refs;
    PlainButton activeButton, soloButton, dynButton, popoutButton;
    std::unique_ptr<ChoiceButton> typeButton, notchSource, keyButton, widthButton;
    ChoiceButton slopeButton, panMode;
    std::unique_ptr<ValueField> freqField;           // numbered bands
    std::unique_ptr<PairField> freqPair;             // HP / LP: separate cutoffs
    std::unique_ptr<PairField> gain, range, thresh, ratio, attack, release;
    PairField q, pan;
    std::function<void()> onPopout, onAssigned;      // the details opened or closed; another Pan mode picked here

    juce::PopupMenu createSoloMenu() const;
    void soloMenuChosen (int);
    juce::PopupMenu createDynMenu() const;
    void dynMenuChosen (int);
    juce::Rectangle<int> getDynMeterArea() const noexcept { return dynMeter; }

private:
    FxAudioProcessor& proc;
    bool panPanel = false, collapsed = false, dynRows = false, dynOpen = false;
    juce::Rectangle<int> dynMeter;
    HintArea dynMeterHint;
};

/** The strip under the plot: left margin with row names and panel buttons, eight band columns. */
class BandEditor : public juce::Component
{
public:
    explicit BandEditor (FxAudioProcessor&);

    void paint (juce::Graphics&) override;
    void resized() override;
    void refresh();
    int getWantedHeight() const;
    void resetAll();
    void collapseDynamics();
    BandColumn& getColumn (int band) { return *columns[(size_t) band]; }

    PlainButton eqButton { "EQ" }, panButton { "Pan" }, resetButton { "Reset" }, dynCloseButton { "Dyn x" }, collapseButton;
    std::function<void()> onLayoutChanged;
    std::function<void (int band)> onAssigned;

    static constexpr int kHeaderH = 30, kRowH = 27, kMargin = 114, kMeterH = 20;

private:
    void layoutChanged();
    void nameRows();

    FxAudioProcessor& proc;
    std::vector<std::unique_ptr<BandColumn>> columns;
    struct Row { juce::String name; bool display; };         // display: something to read, not to set
    std::vector<Row> rowNames;
    int rowsFor = -1;                                        // which of the layouts they are for
    HintArea rowHints[10];
};

} // namespace fx
