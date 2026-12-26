#pragma once

#include "BandEditor.h"
#include "EqPlot.h"
#include "MasterPanel.h"

namespace fx
{

/** Everything inside the plug-in window (the editor scales this as a whole for the UI scale setting). */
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
    juce::String hintFor (juce::Component*) const;
    void runTimerNow() { timerCallback(); }
    SaveOverlay* getSaveOverlay() noexcept { return saveOverlay.get(); }

    EqPlot plot;
    MasterPanel master;
    BandEditor bands;
    GlobalDynPanel gdPanel;
    juce::ComboBox presetBox;
    juce::TextButton prevButton { "<" }, nextButton { ">" }, saveButton { "Save" };
    juce::TextButton undoButton { "Undo" }, redoButton { "Redo" };
    juce::TextButton aButton { "A" }, bButton { "B" }, copyButton { "Copy" };
    ParamToggle analyzerButton, maskButton;
    juce::TextButton analyzerMenu, zoomButton { "Zoom" }, zoomMenu;
    GearButton gearButton;
    ChoiceButton sourceButton;
    ParamToggle lockButton;
    ValueField sepField, decayField, smoothField;
    TextLabel splitLabel, sourceLabel, sepLabel, decayLabel, smoothLabel, hintLabel, latencyLabel;
    std::function<void (float)> onScaleChanged;

    static constexpr int kHeaderH = 46, kHintH = 30;

private:
    void timerCallback() override;
    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    void applyTheme();
    void refreshPresetBox();
    void openSaveOverlay();
    void closeSaveOverlay();
    void chooseFile (int what);

    FxAudioProcessor& proc;
    juce::SharedResourcePointer<ThemeManager> theme;
    juce::Rectangle<int> titleArea;
    std::unique_ptr<SaveOverlay> saveOverlay;
    std::unique_ptr<juce::FileChooser> chooser;
    int lastPresetIndex = -2, lastBandHeight = -1;
    juce::String lastPresetName;
    juce::uint32 lastBlocks = 0;
    double lastFreshMs = 0.0, lastTickMs = 0.0;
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

    static constexpr int kMinW = 1120, kMinH = 700, kMaxW = 2600, kMaxH = 1700;

private:
    FxAudioProcessor& proc;
    juce::SharedResourcePointer<fx::ThemeManager> theme;   // before lnf: loads the saved theme first
    fx::FxLookAndFeel lnf;
    fx::MainView view;
    float scale = 1.0f;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (FxAudioProcessorEditor)
};
