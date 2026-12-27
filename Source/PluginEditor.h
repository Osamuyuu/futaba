#pragma once

#include "BandEditor.h"
#include "EqPlot.h"
#include "HiddenSettings.h"
#include "MasterPanel.h"
#include "SimpleStrip.h"

namespace fx
{

/** Everything inside the plug-in window (the editor scales this as a whole for the UI scale setting). There are two views
    of it: Simple, with the graph, one row for the chosen band and the two outputs, and Full, with every control. */
class MainView : public juce::Component,
                 private juce::Timer,
                 private juce::ChangeListener
{
public:
    explicit MainView (FxAudioProcessor&);
    ~MainView() override;

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;

    // menus: public so the UI test can build and answer them without opening a window
    juce::PopupMenu createSettingsMenu() const;
    void settingsMenuChosen (int);
    juce::PopupMenu createAnalyzerMenu() const;
    void analyzerMenuChosen (int);
    juce::PopupMenu createZoomMenu() const;
    void zoomMenuChosen (int);
    juce::PopupMenu createSaveMenu() const;
    void saveMenuChosen (int);
    void fileChosen (int what, const juce::File&);    // 3 save to it, 4 load it, 5 import it
    juce::String hintFor (juce::Component*) const;
    void runTimerNow() { timerCallback(); }
    SaveOverlay* getSaveOverlay() noexcept { return saveOverlay.get(); }

    EqPlot plot;
    MasterPanel master;
    BandEditor bands;
    GlobalDynPanel gdPanel;
    SimpleStrip strip;
    ViewSwitch viewSwitch;
    ListenMark listenMark;
    ParamToggle bypassButton;                         // Simple: the plug-in bypass, which Full has in the right column
    PresetBox presetBox;
    PlainButton prevButton { "<" }, nextButton { ">" }, saveButton { "Save" };
    PlainButton undoButton { "Undo" }, redoButton { "Redo" };
    PlainButton aButton { "A" }, bButton { "B" }, copyButton { "Copy" };
    ParamToggle analyzerButton, maskButton;
    PlainButton analyzerMenu, zoomButton { "Zoom" }, zoomMenu;
    GearButton gearButton;
    ChoiceButton sourceButton;
    ParamToggle lockButton;
    ValueField sepField, decayField, smoothField;
    TextLabel splitLabel, sourceLabel, sourceCaption, sepLabel, decayLabel, smoothLabel, hintLabel, latencyLabel, versionLabel;
    std::function<void (float)> onScaleChanged;

    static constexpr int kHeaderH = 54, kHintH = 34, kSwitchW = 146, kGearW = 36, kSplitH = 38;

private:
    void timerCallback() override;
    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    void applyTheme();
    void applyView();
    void layoutSimple();
    void layoutFull();
    int cornerWidth() const;
    void showHidden();
    void placeListenMark();
    void refreshPresetBox();
    void refreshHistory();                            // Undo and Redo: lit while there is something to take back
    void tell (const juce::String&);                  // something that went wrong: in the hint bar for some seconds
    void openSaveOverlay();
    void closeSaveOverlay();
    void chooseFile (int what);

    FxAudioProcessor& proc;
    juce::SharedResourcePointer<ThemeManager> theme;
    bool simple = true;
    juce::StringArray hidden;                         // what only the Full view shows and is in use ...
    int hiddenRoom = -1;                              // ... and the room its list had in the hint bar
    juce::Rectangle<int> titleArea;
    std::unique_ptr<SaveOverlay> saveOverlay;
    std::unique_ptr<juce::FileChooser> chooser;
    int lastPresetIndex = -2, lastBandHeight = -1;
    juce::String lastPresetName, notice;
    juce::uint32 lastBlocks = 0;
    double lastFreshMs = 0.0, lastTickMs = 0.0, usualGapMs = 0.0, noticeUntilMs = 0.0;
    float lastScale = 0.0f;
};

} // namespace fx

class FxAudioProcessorEditor : public juce::AudioProcessorEditor
{
public:
    explicit FxAudioProcessorEditor (FxAudioProcessor&);
    ~FxAudioProcessorEditor() override;

    void resized() override;
    void paint (juce::Graphics&) override;
    fx::MainView& getView() { return view; }
    void applyScale (float scale);
    float getScaleUsed() const noexcept { return scale; }

    static constexpr int kMinW = 1120, kMinH = 700, kMaxW = 2600, kMaxH = 1700;

    /** A window larger than the screen has parts nobody can reach. What is asked for (the size of the view at 100 %, the
        scale) comes back as large as it fits into this area: first the size gives way, then the scale. */
    struct Fit { int w, h; float scale; };
    static Fit fitInto (juce::Rectangle<int> area, int w, int h, float scale) noexcept;
    /** The tests decide themselves how large the screen is (empty: the real one). */
    static juce::Rectangle<int>& screenForTesting();

private:
    juce::Rectangle<int> roomOnScreen() const;               // the display's work area less the title bar of the DAW's window
    FxAudioProcessor& proc;
    juce::SharedResourcePointer<fx::ThemeManager> theme;   // before lnf: loads the saved theme first
    fx::FxLookAndFeel lnf;
    fx::MainView view;
    float scale = 1.0f;                                      // the one in use: the chosen one, or less on a small screen
    juce::Point<int> given;                                  // the size the window got here: any other one is the user's choice
    bool fitting = false;                                    // it is being given now

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (FxAudioProcessorEditor)
};
