#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "LookAndFeel.h"
#include "Params.h"

namespace fx
{

inline juce::String ko (const char* utf8) { return juce::String::fromUTF8 (utf8); }

/** The text shown in the hint bar while the mouse is over a component (looked up through its parents). */
inline void setHint (juce::Component& c, const juce::String& text) { c.getProperties().set ("hint", text); }

/** The hint texts name the Windows keys; on a Mac the same modifiers are Cmd and Option. */
inline juce::String keyNames (const juce::String& text, bool mac)
{
    return mac ? text.replace ("Ctrl", "Cmd").replace ("Alt", "Option") : text;
}

inline float plainValue (juce::RangedAudioParameter* p) { return p != nullptr ? p->convertFrom0to1 (p->getValue()) : 0.0f; }
inline void setPlainValue (juce::RangedAudioParameter* p, float v)
{
    if (p != nullptr)
        p->setValueNotifyingHost (p->convertTo0to1 (v));
}
/** One complete change (its own undo step for the host). */
inline void setPlainGesture (juce::RangedAudioParameter* p, float v)
{
    if (p == nullptr) return;
    p->beginChangeGesture();
    p->setValueNotifyingHost (p->convertTo0to1 (v));
    p->endChangeGesture();
}

/** Begins an undo step from inside a component's mouseDown that makes an edit at once (see
    FxAudioProcessor::beginUserActionEarly(), which this calls: these widgets only know the parameters). */
void beginEarlyUserAction (juce::AudioProcessor&);

/** Opens a pop-up menu at the target (or at the mouse) in the target's look. A menu is a window of its own: shown the
    plain way it comes up in JUCE's default colours and font. */
void showMenu (juce::PopupMenu, juce::Component& target, std::function<void (int)> chosen, bool atMouse = false);
/** The UI test: menus open inside this component, which is on no screen, instead of on the desktop. */
juce::Component*& menuParentForTesting();

/** Buttons and lists do not take the keyboard: a clicked button would answer Enter with another click, a list the arrow
    keys with another choice, and the DAW may have a use of its own for these keys. Goes through all children. */
void dropKeyboardFocus (juce::Component&);

enum class Tint { Neutral, Transient, Tonal, Both };
juce::Colour tintColour (Tint) noexcept;

/** A value shown as text that is dragged like a slider.
    Drag up / right to raise, Ctrl-drag for fine steps, double-click to type, Alt-click to reset. */
class ValueField : public juce::Component
{
public:
    ValueField (juce::AudioProcessorValueTreeState&, const juce::String& paramID, Tint tint = Tint::Neutral);
    ~ValueField() override;

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;

    juce::RangedAudioParameter* getParameter() const noexcept { return param; }
    juce::String getShownText() const;
    void setCompact (bool c) { compact = c; repaint(); }      // drop the unit to fit narrow columns
    void setDimmed (bool d) { if (dimmed != d) { dimmed = d; repaint(); } }
    void setBoxed (bool b) { boxed = b; repaint(); }
    void showEditor();
    void commitText (const juce::String&);                    // what typing a value does (used by the UI test too)
    bool isEditing() const noexcept { return editor != nullptr; }
    juce::TextEditor* getEditor() const noexcept { return editor.get(); }
    /** A click somewhere else ends typing (called for every click in the editor; most of what can be clicked does not
        take the keyboard, so the text box would not notice by itself). */
    static void clickedOn (const juce::Component*);
    std::function<void()> onUserChange;                       // after a drag step, a typed value or a reset

private:
    void closeEditor (bool apply);

    juce::RangedAudioParameter* param = nullptr;
    juce::AudioProcessor& processor;
    juce::ParameterAttachment attachment;
    Tint tint;
    bool compact = false, dimmed = false, boxed = true, dragging = false;
    float startNorm = 0.0f, startPx = 0.0f, lastPx = 0.0f;    // of the drag since Ctrl was last pressed or let go
    bool dragFine = false;
    std::unique_ptr<juce::TextEditor> editor;
    juce::String textShown;                                   // what the text box opened with
};

/** Transient | link grip | Tonal. Dragging the grip moves both by the same amount on their scale, which keeps
    the offset of linear values (gain, range, threshold, pan) and the ratio of logarithmic ones (Q, ratio, times). */
class PairField : public juce::Component
{
public:
    PairField (juce::AudioProcessorValueTreeState&, const juce::String& idT, const juce::String& idN);
    ~PairField() override { endLinked(); }                    // closed in the middle of a drag: the gesture still ends

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;

    ValueField t, n;
    void setCompact (bool c) { t.setCompact (c); n.setCompact (c); }
    void setDimmed (bool d) { t.setDimmed (d); n.setDimmed (d); }
    void describe (const juce::String& what);                 // hint bar text: what this pair controls
    juce::Rectangle<int> getGripBounds() const noexcept { return grip; }
    void dragLinked (float deltaNorm);                        // from the values at the last beginLinked()
    void beginLinked();
    void endLinked();
    std::function<void()> onUserChange;

private:
    juce::AudioProcessor& processor;
    juce::Rectangle<int> grip;
    float startT = 0.0f, startN = 0.0f, startPx = 0.0f, lastPx = 0.0f;
    bool linking = false, dragFine = false;
};

/** Button showing the current item of a choice parameter; a click opens the list. */
class ChoiceButton : public juce::Button
{
public:
    ChoiceButton (juce::AudioProcessorValueTreeState&, const juce::String& paramID, juce::StringArray shortNames = {});
    void paintButton (juce::Graphics&, bool over, bool down) override;
    void clicked() override;
    int getIndex() const;
    void setIndex (int);
    juce::PopupMenu createMenu() const;
    std::function<juce::Colour (int)> colourFor;              // optional text colour per item
    std::function<bool (int)> itemEnabled;                    // optional
    std::function<void()> onUserChange;

private:
    juce::AudioParameterChoice* param = nullptr;
    juce::ParameterAttachment attachment;
    juce::StringArray shortNames;
};

/** Toggle button bound to a bool parameter. */
class ParamToggle : public juce::TextButton
{
public:
    ParamToggle (juce::AudioProcessorValueTreeState&, const juce::String& paramID, const juce::String& text);
private:
    juce::AudioProcessorValueTreeState::ButtonAttachment attachment;
};

/** Settings (gear) button. */
class GearButton : public juce::Button
{
public:
    GearButton() : juce::Button ("Settings") {}
    void paintButton (juce::Graphics&, bool isMouseOver, bool isButtonDown) override;
};

/** Small in-editor dialog for naming a user preset (no modal windows inside the host). A name that is taken is not
    written over at once: the dialog says so and asks for a second press. */
class SaveOverlay : public juce::Component
{
public:
    enum class Result { saved, factoryName, exists, failed };
    SaveOverlay (std::function<Result (const juce::String& name, bool overwrite)> onSave, std::function<void()> onCancel);
    void paint (juce::Graphics&) override;
    void resized() override;
    void focus();
    void pressSave();                                         // the button, or Enter in the name

    juce::TextEditor& getNameEditor() noexcept { return nameEditor; }     // UI test
    juce::String getTitle() const { return title.getText(); }
    juce::String getButtonText() const { return saveButton.getButtonText(); }

private:
    void ask (const juce::String& titleText, const juce::String& buttonText);

    juce::Label title;
    juce::TextEditor nameEditor;
    juce::TextButton saveButton, cancelButton;
    juce::String askedFor;                                    // the taken name the dialog has asked about
    std::function<Result (const juce::String&, bool)> save;
    std::function<void()> cancel;
};

/** Plain text, drawn at its true width in the theme's colours. */
class TextLabel : public juce::Component
{
public:
    TextLabel (const juce::String& t = {}, float size = 12.5f, bool bold = true, juce::Justification j = juce::Justification::centredLeft)
        : text (t), fontSize (size), isBold (bold), just (j) { setInterceptsMouseClicks (false, false); }
    void paint (juce::Graphics&) override;
    void setText (const juce::String& t) { if (t != text) { text = t; repaint(); } }
    const juce::String& getText() const noexcept { return text; }
    std::function<juce::Colour()> colour;                     // default: dim text

private:
    juce::String text;
    float fontSize;
    bool isBold;
    juce::Justification just;
};

} // namespace fx
