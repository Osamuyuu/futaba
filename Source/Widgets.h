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
    std::function<void()> onUserChange;                       // after a drag step, a typed value or a reset

private:
    void closeEditor (bool apply);

    juce::RangedAudioParameter* param = nullptr;
    juce::ParameterAttachment attachment;
    Tint tint;
    bool compact = false, dimmed = false, boxed = true, dragging = false;
    float startNorm = 0.0f;
    std::unique_ptr<juce::TextEditor> editor;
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
    juce::Rectangle<int> grip;
    float startT = 0.0f, startN = 0.0f;
    bool linking = false;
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

/** Small in-editor dialog for naming a user preset (no modal windows inside the host). */
class SaveOverlay : public juce::Component
{
public:
    SaveOverlay (std::function<void (const juce::String&)> onSave, std::function<void()> onCancel);
    void paint (juce::Graphics&) override;
    void resized() override;
    void focus();

private:
    juce::Label title;
    juce::TextEditor nameEditor;
    juce::TextButton saveButton, cancelButton;
    std::function<void (const juce::String&)> save;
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
