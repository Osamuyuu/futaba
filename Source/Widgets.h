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
/** The wheel over one control. What a trackpad or a high-resolution wheel sends in many small messages adds up until it is a
    whole notch: every step is one of an ordinary wheel, and none is lost. A pause of 0.7 s ends a run of steps. */
struct WheelRun
{
    /** Whole notches to go now, upwards positive (0: nothing yet). Nothing by the momentum after the fingers have left a
        trackpad, and nothing while a mouse button is down. */
    int take (const juce::MouseEvent&, const juce::MouseWheelDetails&);

    int lastAction = -1;             // the undo step this run belongs to
private:
    float sum = 0.0f;
    double lastMs = 0.0;
};
/** An edit made with the wheel. There is no mouse click to begin an undo step: a run of wheel steps on one control is one
    of its own. */
void wheelEdit (juce::AudioProcessor&, WheelRun&, const std::function<void()>& edit);

/** Ctrl, Cmd or Shift: the movement goes in fine steps. */
inline bool isFine (const juce::ModifierKeys& m) noexcept { return m.isCommandDown() || m.isCtrlDown() || m.isShiftDown(); }
/** The right or the middle mouse button: nothing is moved or pressed with these. */
inline bool otherButton (const juce::ModifierKeys& m) noexcept { return m.isRightButtonDown() || m.isMiddleButtonDown(); }

/** JUCE's buttons answer every mouse button; these the left one only. */
template <typename Base>
class LeftOnly : public Base
{
public:
    using Base::Base;
    void mouseDown (const juce::MouseEvent& e) override
    {
        pressed = ! otherButton (e.mods) && ! e.mods.isPopupMenu();
        if (pressed) Base::mouseDown (e);
    }
    void mouseDrag (const juce::MouseEvent& e) override { if (pressed) Base::mouseDrag (e); }
    void mouseUp (const juce::MouseEvent& e) override
    {
        if (std::exchange (pressed, false)) Base::mouseUp (e);
    }

private:
    bool pressed = false;
};
using PlainButton = LeftOnly<juce::TextButton>;

/** A place that is drawn and is no control, a name, a meter, a lamp: it has a hint, and hands clicks on to its parent. */
class HintArea : public juce::Component
{
public:
    void mouseDown (const juce::MouseEvent& e) override { if (auto* p = getParentComponent()) p->mouseDown (e.getEventRelativeTo (p)); }
};

/** A name or a caption says what the control says that it belongs to. */
void copyHint (juce::Component& to, const juce::Component& from);

/** Opens a pop-up menu at the target (or at the mouse) in the target's look. A menu is a window of its own: shown the
    plain way it comes up in JUCE's default colours and font. */
void showMenu (juce::PopupMenu, juce::Component& target, std::function<void (int)> chosen, bool atMouse = false);
/** The UI test: menus open inside this component, which is on no screen, instead of on the desktop. */
juce::Component*& menuParentForTesting();

/** Buttons and lists do not take the keyboard: a clicked button would answer Enter with another click, a list the arrow
    keys with another choice, and the DAW may have a use of its own for these keys. Goes through all children. */
void dropKeyboardFocus (juce::Component&);

enum class Tint { Neutral, Transient, Tonal };
juce::Colour tintText (Tint) noexcept;

/** A value shown as text that is dragged like a slider.
    Drag up / right or turn the wheel to raise, with Ctrl or Shift in fine steps, double-click to type, Alt-click to reset.
    With a partner the field stands for two parameters (the same setting of Transient and Tonal): both move by the same
    amount on their scale, a typed value goes to both, and "1.40 / 0.70" is shown while they differ. */
class ValueField : public juce::Component
{
public:
    ValueField (juce::AudioProcessorValueTreeState&, const juce::String& paramID, Tint tint = Tint::Neutral, const juce::String& partnerID = {});
    ~ValueField() override;

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

    juce::RangedAudioParameter* getParameter() const noexcept { return param; }
    juce::RangedAudioParameter* getPartner() const noexcept { return partner; }
    juce::String getShownText() const;
    void setCompact (bool c) { compact = c; repaint(); }      // drop the unit to fit narrow columns
    void setDimmed (bool d) { if (dimmed != d) { dimmed = d; repaint(); } }
    bool isDimmed() const noexcept { return dimmed; }
    void setFontHeight (float h) { fontHeight = h; repaint(); }
    void showEditor();
    void endDrag();                                           // the control goes away under the mouse
    void commitText (const juce::String&);                    // what typing a value does (used by the UI test too)
    bool isEditing() const noexcept { return editor != nullptr; }
    juce::TextEditor* getEditor() const noexcept { return editor.get(); }
    /** A click somewhere else ends typing (called for every click in the editor; most of what can be clicked does not
        take the keyboard, so the text box would not notice by itself). */
    static void clickedOn (const juce::Component*);
    std::function<void()> onUserChange;                       // after a drag step, a typed value or a reset

private:
    void closeEditor (bool apply);
    void beginGesture();
    void moveFrom (float norm, float partnerNorm, float delta);        // inside a gesture
    void setBoth (float value, float partnerValue);                    // a complete change
    juce::Font getFont() const { return uiFont (fontHeight, tint != Tint::Neutral || fontHeight > 15.0f); }
    bool isTwo() const;                                                // the partner has another value

    juce::RangedAudioParameter* param = nullptr;
    juce::RangedAudioParameter* partner = nullptr;
    juce::AudioProcessor& processor;
    juce::ParameterAttachment attachment;
    std::unique_ptr<juce::ParameterAttachment> partnerAttachment;
    Tint tint;
    bool compact = false, dimmed = false, dragging = false;
    float fontHeight = kTextEm;
    float startNorm = 0.0f, startPartner = 0.0f, startPx = 0.0f, lastPx = 0.0f;    // of the drag since Ctrl was last pressed or let go
    bool dragFine = false;
    WheelRun wheel;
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
    void setFontHeight (float h) { t.setFontHeight (h); n.setFontHeight (h); }
    void setGripWidth (int w) { gripWidth = w; resized(); }   // 0: by the width of the whole
    void describe (const juce::String& what);                 // hint bar text: what this pair controls
    const juce::String& getDescription() const noexcept { return description; }
    juce::Rectangle<int> getGripBounds() const noexcept { return grip; }
    void dragLinked (float deltaNorm);                        // from the values at the last beginLinked()
    void beginLinked();
    void endLinked();
    std::function<void()> onUserChange;

private:
    juce::AudioProcessor& processor;
    juce::String description;
    juce::Rectangle<int> grip;
    int gripWidth = 0;
    float startT = 0.0f, startN = 0.0f, startPx = 0.0f, lastPx = 0.0f;
    bool linking = false, dragFine = false;
};

/** Button showing the current item of a choice parameter; a click opens the list. A short name can have several forms,
    "High Shelf|Hi Shelf": the first one that fits is shown. */
class ChoiceButton : public LeftOnly<juce::Button>
{
public:
    ChoiceButton (juce::AudioProcessorValueTreeState&, const juce::String& paramID, juce::StringArray shortNames = {});
    void paintButton (juce::Graphics&, bool over, bool down) override;
    void clicked() override;
    int getIndex() const;
    void setIndex (int);
    juce::PopupMenu createMenu() const;
    juce::String getShownText() const;
    void setValueFont (float height, bool bold) { fontHeight = height; isBold = bold; repaint(); }
    void setDimmed (bool d) { if (dimmed != d) { dimmed = d; repaint(); } }
    bool isDimmed() const noexcept { return dimmed; }
    std::function<juce::Colour (int)> colourFor;              // optional text colour per item
    std::function<bool (int)> itemEnabled;                    // optional
    std::function<void()> onUserChange;

private:
    juce::AudioParameterChoice* param = nullptr;
    juce::ParameterAttachment attachment;
    juce::StringArray shortNames;
    float fontHeight = kTextEm;
    bool isBold = false, dimmed = false;

    int textRoom() const { return getWidth() - 6 - (hasArrow() ? juce::roundToInt (fontHeight) : 0); }
    bool hasArrow() const { return getWidth() >= 64; }
};

/** Toggle button bound to a bool parameter. */
class ParamToggle : public PlainButton
{
public:
    ParamToggle (juce::AudioProcessorValueTreeState&, const juce::String& paramID, const juce::String& text);
private:
    juce::AudioProcessorValueTreeState::ButtonAttachment attachment;
};

/** Simple | Full: one button in two halves, the view in use lit. While something is set that only the Full view shows, its
    half says how many settings that are: "Full (3)". */
class ViewSwitch : public juce::Component
{
public:
    ViewSwitch();
    void resized() override;
    void setState (bool simpleView, int hiddenSettings);
    std::function<void (bool simple)> onChoose;

    struct Half : public LeftOnly<juce::Button>
    {
        explicit Half (bool leftHalf) : LeftOnly (leftHalf ? "Simple" : "Full"), isLeft (leftHalf), text (getName()) {}
        void paintButton (juce::Graphics&, bool over, bool down) override;
        const bool isLeft;
        juce::String text;
        bool marked = false;                                  // the count is there: in the accent colour
    };
    Half simple { true }, full { false };
};

/** Settings (gear) button. */
class GearButton : public LeftOnly<juce::Button>
{
public:
    GearButton() : LeftOnly ("Settings") {}
    void paintButton (juce::Graphics&, bool isMouseOver, bool isButtonDown) override;
};

/** The list of presets. JUCE's box says nothing when the item that is shown is picked once more, and shows a new name before
    anybody knows whether it can be loaded: here the owner hears of every choice, and what is shown is up to him. */
class PresetBox : public juce::ComboBox
{
public:
    void showPopup() override;
    void mouseDown (const juce::MouseEvent& e) override { if (! otherButton (e.mods)) juce::ComboBox::mouseDown (e); }
    std::function<void()> onOpen;                             // the list is about to be shown
    std::function<void (int id)> onChoose;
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
    PlainButton saveButton, cancelButton;
    juce::String askedFor;                                    // the taken name the dialog has asked about
    std::function<Result (const juce::String&, bool)> save;
    std::function<void()> cancel;
};

/** Plain text, drawn at its true width in the theme's colours. */
class TextLabel : public juce::Component
{
public:
    TextLabel (const juce::String& t = {}, float size = kTextEm, bool bold = true, juce::Justification j = juce::Justification::centredLeft)
        : text (t), fontSize (size), isBold (bold), just (j) {}
    void paint (juce::Graphics&) override;
    void setText (const juce::String& t) { if (t != text) { text = t; repaint(); } }
    void setFontSize (float size, bool bold) { fontSize = size; isBold = bold; repaint(); }
    juce::Font getFont() const { return uiFont (fontSize, isBold); }
    const juce::String& getText() const noexcept { return text; }
    std::function<juce::Colour()> colour;                     // default: dim text

private:
    juce::String text;
    float fontSize;
    bool isBold;
    juce::Justification just;
};

} // namespace fx
