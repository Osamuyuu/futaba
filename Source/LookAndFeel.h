#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "Theme.h"

namespace fx
{

/** A system font that has Hangul glyphs (preset names and hints are Korean). */
inline juce::String uiTypefaceName()
{
   #if JUCE_MAC || JUCE_IOS
    return "Apple SD Gothic Neo";
   #else
    return "Malgun Gothic";
   #endif
}

/** A font by the size of its letters in em px: what a text program calls "15 px". (JUCE's own font height is ascent +
    descent, 1.33 em in Malgun Gothic and something else in the Mac's font: one number would give letters of two sizes.) */
juce::Font uiFont (float em, bool bold = false);
/** The same font with the middle of its capital letters and digits in the middle of the line (JUCE centres a line by the
    font's ascent and descent, and not every font has its letters halfway between them). The size of the letters stays. */
juce::FontOptions centredOnCapitals (const juce::FontOptions&);
juce::FontOptions centredOnCapitals (const juce::FontOptions&, juce::Rectangle<float> capital);
/** Where an H is drawn, in em: the baseline is 0, above it is negative. */
juce::Rectangle<float> capitalOf (const juce::FontOptions&);

/** Names, values, buttons and lists, where nothing else is said. */
constexpr float kTextEm = 14.0f;

/** One line of text at its true width. (Graphics::drawText leaves out the letters that do not fit, without a word: here
    they are drawn, and the window test finds them outside of their place.) */
void drawLine (juce::Graphics&, const juce::String&, juce::Rectangle<float> area, juce::Justification);
inline void drawLine (juce::Graphics& g, const juce::String& t, juce::Rectangle<int> area, juce::Justification j) { drawLine (g, t, area.toFloat(), j); }
inline float textWidth (const juce::Font& f, const juce::String& t) { return juce::GlyphArrangement::getStringWidth (f, t); }
/** The text where there is room for it, otherwise as much of it as there is, ending in "...". */
juce::String fitted (const juce::Font&, const juce::String& text, float room);

/** The size of the letters of a button or list (em px), where it is not the usual one. */
inline void setFontHeight (juce::Component& c, float em) { c.getProperties().set ("fontHeight", em); }

/** The colour of a button under the mouse, or pressed. */
juce::Colour buttonFill (juce::Colour, bool over, bool down);

class FxLookAndFeel : public juce::LookAndFeel_V4
{
public:
    FxLookAndFeel();

    /** Re-colours everything drawn through this look-and-feel (call sendLookAndFeelChange() afterwards). */
    void applyPalette (const Palette&);

    void drawRotarySlider (juce::Graphics&, int x, int y, int width, int height, float sliderPos,
                           float rotaryStartAngle, float rotaryEndAngle, juce::Slider&) override;
    void drawLinearSlider (juce::Graphics&, int x, int y, int width, int height, float sliderPos,
                           float minSliderPos, float maxSliderPos, juce::Slider::SliderStyle, juce::Slider&) override;
    void drawButtonBackground (juce::Graphics&, juce::Button&, const juce::Colour& backgroundColour,
                               bool isMouseOverButton, bool isButtonDown) override;
    void drawButtonText (juce::Graphics&, juce::TextButton&, bool, bool) override;
    void drawLabel (juce::Graphics&, juce::Label&) override;
    void positionComboBoxText (juce::ComboBox&, juce::Label&) override;
    juce::Font getTextButtonFont (juce::TextButton&, int buttonHeight) override;
    juce::Font getComboBoxFont (juce::ComboBox&) override;
    juce::Font getLabelFont (juce::Label&) override;
    juce::Font getPopupMenuFont() override;
    void getIdealPopupMenuItemSize (const juce::String& text, bool isSeparator, int standardHeight, int& width, int& height) override;
    void drawComboBox (juce::Graphics&, int width, int height, bool isButtonDown, int buttonX, int buttonY,
                       int buttonW, int buttonH, juce::ComboBox&) override;
    void drawPopupMenuItem (juce::Graphics&, const juce::Rectangle<int>& area, bool isSeparator, bool isActive, bool isHighlighted,
                            bool isTicked, bool hasSubMenu, const juce::String& text, const juce::String& shortcutKeyText,
                            const juce::Drawable* icon, const juce::Colour* textColour) override;
};

} // namespace fx
