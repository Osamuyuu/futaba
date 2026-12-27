#include "LookAndFeel.h"

namespace fx
{

juce::Rectangle<float> capitalOf (const juce::FontOptions& options)
{
    juce::GlyphArrangement letter;
    letter.addLineOfText (juce::Font (options.withPointHeight (100.0f)), "H", 0.0f, 0.0f);
    juce::Path outline;
    letter.createPath (outline);
    return outline.getBounds() / 100.0f;
}

juce::FontOptions centredOnCapitals (const juce::FontOptions& options, juce::Rectangle<float> capital)
{
    // (the middle of the letter as it is drawn, not half its height: the capitals of Apple SD Gothic Neo stand above the baseline)
    const juce::Font f (options.withPointHeight (100.0f));
    const float middle = -capital.getCentreY(), line = (f.getAscentInPoints() + f.getDescentInPoints()) / 100.0f;
    return options.withAscentOverride (0.5f * line + middle).withDescentOverride (0.5f * line - middle);
}
juce::FontOptions centredOnCapitals (const juce::FontOptions& options) { return centredOnCapitals (options, capitalOf (options)); }

juce::Font uiFont (float em, bool bold)
{
    auto options = [] (bool b) { return juce::FontOptions (uiTypefaceName(), kTextEm, b ? juce::Font::bold : juce::Font::plain); };
   #if JUCE_MAC
    // Apple SD Gothic Neo keeps its capitals and digits above the middle of the line: in buttons and boxes they sat too high
    static const juce::FontOptions centred[] { centredOnCapitals (options (false)), centredOnCapitals (options (true)) };
    return juce::Font (centred[bold ? 1 : 0].withPointHeight (em));
   #else
    return juce::Font (options (bold).withPointHeight (em));
   #endif
}

void drawLine (juce::Graphics& g, const juce::String& text, juce::Rectangle<float> area, juce::Justification j)
{
    const auto font = g.getCurrentFont();
    juce::GlyphArrangement a;
    a.addLineOfText (font, text, 0.0f, 0.0f);
    a.justifyGlyphs (0, a.getNumGlyphs(), area.getX(), area.getY(), area.getWidth(), area.getHeight(), j);
    a.draw (g);
}

juce::String fitted (const juce::Font& font, const juce::String& text, float room)
{
    if (textWidth (font, text) <= room)
        return text;
    const auto dots = juce::String::charToString ((juce::juce_wchar) 0x2026);
    for (int n = text.length() - 1; n > 0; --n)
        if (const auto t = text.substring (0, n).trimEnd() + dots; textWidth (font, t) <= room)
            return t;
    return dots;
}

namespace
{
    float fontHeightOf (const juce::Component& c, float usual)
    {
        const auto* own = c.getProperties().getVarPointer ("fontHeight");
        return own != nullptr ? (float) *own : usual;
    }
}

FxLookAndFeel::FxLookAndFeel()
{
    setDefaultSansSerifTypefaceName (uiTypefaceName());
    applyPalette (pal());
}

void FxLookAndFeel::applyPalette (const Palette& p)
{
    // start from JUCE's matching scheme so anything not themed below (caret, scrollbars ...) fits the background
    setColourScheme (p.light ? getLightColourScheme() : getDarkColourScheme());

    setColour (juce::ResizableWindow::backgroundColourId, p.bg);
    setColour (juce::Label::textColourId, p.text);
    setColour (juce::TextButton::buttonColourId, p.field);
    setColour (juce::TextButton::buttonOnColourId, p.buttonOn);
    setColour (juce::TextButton::textColourOffId, p.text);
    setColour (juce::TextButton::textColourOnId, p.buttonOnText);
    setColour (juce::ComboBox::backgroundColourId, p.field);
    setColour (juce::ComboBox::outlineColourId, p.line);
    setColour (juce::ComboBox::textColourId, p.text);
    setColour (juce::ComboBox::arrowColourId, p.textDim);
    setColour (juce::PopupMenu::backgroundColourId, p.popupBg);
    setColour (juce::PopupMenu::textColourId, p.text);
    setColour (juce::PopupMenu::headerTextColourId, p.textDim);
    setColour (juce::PopupMenu::highlightedBackgroundColourId, p.popupHighlight);
    setColour (juce::PopupMenu::highlightedTextColourId, p.popupHighlightText);
    setColour (juce::TextEditor::backgroundColourId, p.editorBg);
    setColour (juce::TextEditor::textColourId, p.text);
    setColour (juce::TextEditor::outlineColourId, p.line);
    setColour (juce::TextEditor::focusedOutlineColourId, p.accent);
    setColour (juce::Slider::thumbColourId, p.accent);
    setColour (juce::Slider::trackColourId, p.accent);
    setColour (juce::Slider::backgroundColourId, p.knobTrack);

    if (p.light)
    {
        // value boxes are edited in place (double-click): keep the editor readable on white
        setColour (juce::Label::textWhenEditingColourId, p.text);
        setColour (juce::Label::backgroundWhenEditingColourId, p.editorBg);
        setColour (juce::Label::outlineWhenEditingColourId, p.accent);
        setColour (juce::CaretComponent::caretColourId, p.text);
        setColour (juce::TextEditor::highlightColourId, p.accent.withAlpha (0.3f));
        setColour (juce::TextEditor::highlightedTextColourId, p.text);
    }
}

void FxLookAndFeel::drawRotarySlider (juce::Graphics& g, int x, int y, int width, int height, float pos,
                                         float startAngle, float endAngle, juce::Slider& slider)
{
    const auto& p = pal();
    const auto bounds = juce::Rectangle<float> ((float) x, (float) y, (float) width, (float) height).reduced (3.0f);
    const float radius = juce::jmin (bounds.getWidth(), bounds.getHeight()) * 0.5f;
    const float cx = bounds.getCentreX(), cy = bounds.getCentreY();
    const float arcR = radius - 3.0f;
    const float angle = startAngle + pos * (endAngle - startAngle);
    const bool bipolar = slider.getProperties()["bipolar"];

    juce::Path track;
    track.addCentredArc (cx, cy, arcR, arcR, 0.0f, startAngle, endAngle, true);
    g.setColour (p.knobTrack);
    g.strokePath (track, juce::PathStrokeType (4.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    const float from = bipolar ? (startAngle + endAngle) * 0.5f : startAngle;
    if (std::abs (angle - from) > 0.001f)
    {
        juce::Path value;
        value.addCentredArc (cx, cy, arcR, arcR, 0.0f, juce::jmin (from, angle), juce::jmax (from, angle), true);
        g.setColour (slider.isEnabled() ? p.accent : p.textDim);
        g.strokePath (value, juce::PathStrokeType (4.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }

    const float bodyR = radius - 9.0f;
    if (bodyR > 2.0f)
    {
        if (! p.knobShadow.isTransparent())
        {
            g.setColour (p.knobShadow);
            g.fillEllipse (cx - bodyR - 1.0f, cy - bodyR + 0.5f, (bodyR + 1.0f) * 2.0f, (bodyR + 1.0f) * 2.0f);
        }
        g.setGradientFill (juce::ColourGradient (p.knobTop, cx, cy - bodyR, p.knobBottom, cx, cy + bodyR, false));
        g.fillEllipse (cx - bodyR, cy - bodyR, bodyR * 2.0f, bodyR * 2.0f);
        g.setColour (p.knobRim);
        g.drawEllipse (cx - bodyR, cy - bodyR, bodyR * 2.0f, bodyR * 2.0f, 1.0f);

        juce::Path pointer;
        const float pw = 2.5f;
        pointer.addRoundedRectangle (-pw * 0.5f, -bodyR + 3.0f, pw, bodyR * 0.45f, 1.0f);
        g.setColour (p.knobPointer);
        g.fillPath (pointer, juce::AffineTransform::rotation (angle).translated (cx, cy));
    }
}

void FxLookAndFeel::drawLinearSlider (juce::Graphics& g, int x, int y, int width, int height, float sliderPos,
                                         float, float, juce::Slider::SliderStyle, juce::Slider&)
{
    const auto& p = pal();
    const float cy = (float) y + (float) height * 0.5f;
    g.setColour (p.knobTrack);
    g.fillRoundedRectangle ((float) x, cy - 2.0f, (float) width, 4.0f, 2.0f);
    g.setColour (p.accent);
    g.fillRoundedRectangle ((float) x, cy - 2.0f, sliderPos - (float) x, 4.0f, 2.0f);
    g.setColour (p.sliderThumb);
    g.fillEllipse (sliderPos - 6.0f, cy - 6.0f, 12.0f, 12.0f);
    if (! p.sliderThumbRim.isTransparent())
    {
        g.setColour (p.sliderThumbRim);
        g.drawEllipse (sliderPos - 6.0f, cy - 6.0f, 12.0f, 12.0f, 1.2f);
    }
}

juce::Colour buttonFill (juce::Colour c, bool over, bool down)
{
    const auto& p = pal();
    if (! over && ! down)
        return c;
    // a deep colour that carries white letters gets deeper: lighter, the letters would turn black under the mouse
    if (inkOn (c) == juce::Colours::white && contrastRatio (juce::Colours::white, c) < 7.5f)
        return c.darker (down ? 0.2f : 0.1f);
    // brightening does nothing to white buttons: tint towards the accent instead
    return p.light ? c.interpolatedWith (p.accent, down ? 0.28f : 0.14f) : c.brighter (down ? 0.15f : 0.07f);
}

void FxLookAndFeel::drawButtonBackground (juce::Graphics& g, juce::Button& b, const juce::Colour& bgColour,
                                             bool over, bool down)
{
    auto r = b.getLocalBounds().toFloat().reduced (0.5f);
    g.setColour (buttonFill (bgColour, over, down));
    g.fillRoundedRectangle (r, 3.0f);
    g.setColour (pal().line);
    g.drawRoundedRectangle (r, 3.0f, 1.0f);
}

// JUCE squeezes text sideways (down to 70 %) when it thinks it might not fit, which looks crushed with
// Malgun Gothic: buttons and labels draw their text at its true width instead
void FxLookAndFeel::drawButtonText (juce::Graphics& g, juce::TextButton& b, bool over, bool down)
{
    const bool on = b.getToggleState();
    const auto back = buttonFill (b.findColour (on ? juce::TextButton::buttonOnColourId : juce::TextButton::buttonColourId), over, down);
    const auto text = readableOn (back, b.findColour (on ? juce::TextButton::textColourOnId : juce::TextButton::textColourOffId));
    g.setFont (getTextButtonFont (b, b.getHeight()));
    g.setColour (b.isEnabled() ? text : faded (text, back));
    drawLine (g, b.getButtonText(), b.getLocalBounds(), juce::Justification::centred);
}

void FxLookAndFeel::drawLabel (juce::Graphics& g, juce::Label& label)
{
    g.fillAll (label.findColour (juce::Label::backgroundColourId));
    if (! label.isBeingEdited())
    {
        const float alpha = label.isEnabled() ? 1.0f : 0.5f;
        const auto text = label.findColour (juce::Label::textColourId);
        g.setColour (label.isEnabled() ? text : faded (text, pal().field));
        g.setFont (getLabelFont (label));
        const auto area = getLabelBorderSize (label).subtractedFrom (label.getLocalBounds());
        g.drawText (label.getText(), area, label.getJustificationType(), true);
        g.setColour (label.findColour (juce::Label::outlineColourId).withMultipliedAlpha (alpha));
    }
    else if (label.isEnabled())
    {
        g.setColour (label.findColour (juce::Label::outlineColourId));
    }
    g.drawRect (label.getLocalBounds());
}

void FxLookAndFeel::positionComboBoxText (juce::ComboBox& box, juce::Label& label)
{
    label.setBounds (1, 1, box.getWidth() - 20, box.getHeight() - 2);
    label.setFont (getComboBoxFont (box));
    label.setMinimumHorizontalScale (1.0f);
}

juce::Font FxLookAndFeel::getTextButtonFont (juce::TextButton& b, int) { return uiFont (fontHeightOf (b, kTextEm), true); }
juce::Font FxLookAndFeel::getComboBoxFont (juce::ComboBox& b) { return uiFont (fontHeightOf (b, kTextEm)); }
juce::Font FxLookAndFeel::getLabelFont (juce::Label& l) { return uiFont (l.getFont().getHeightInPoints(), l.getFont().isBold()); }
juce::Font FxLookAndFeel::getPopupMenuFont() { return uiFont (kTextEm); }

void FxLookAndFeel::drawComboBox (juce::Graphics& g, int width, int height, bool, int, int, int, int, juce::ComboBox& box)
{
    auto r = juce::Rectangle<float> (0.0f, 0.0f, (float) width, (float) height).reduced (0.5f);
    g.setColour (box.findColour (juce::ComboBox::backgroundColourId));
    g.fillRoundedRectangle (r, 3.0f);
    g.setColour (box.findColour (juce::ComboBox::outlineColourId));
    g.drawRoundedRectangle (r, 3.0f, 1.0f);

    const float ax = (float) width - 11.0f, ay = (float) height * 0.5f;
    juce::Path arrow;
    arrow.addTriangle (ax - 4.0f, ay - 2.0f, ax + 4.0f, ay - 2.0f, ax, ay + 3.0f);
    g.setColour (box.findColour (juce::ComboBox::arrowColourId));
    g.fillPath (arrow);
}

// (JUCE makes the text smaller to fit rows that are 1.3 times its height minus their border)
void FxLookAndFeel::getIdealPopupMenuItemSize (const juce::String& text, bool isSeparator, int standardHeight, int& width, int& height)
{
    LookAndFeel_V4::getIdealPopupMenuItemSize (text, isSeparator, 0, width, height);
    if (! isSeparator)
        height = juce::jmax (height + 3, standardHeight);
}

// JUCE draws an item that cannot be chosen (the version in the settings menu) at half strength: hard to read
void FxLookAndFeel::drawPopupMenuItem (juce::Graphics& g, const juce::Rectangle<int>& area, bool isSeparator, bool isActive, bool isHighlighted,
                                       bool isTicked, bool hasSubMenu, const juce::String& text, const juce::String& shortcutKeyText,
                                       const juce::Drawable* icon, const juce::Colour* textColour)
{
    const auto dim = pal().textDim;
    LookAndFeel_V4::drawPopupMenuItem (g, area, isSeparator, true, isActive && isHighlighted, isTicked, hasSubMenu, text, shortcutKeyText, icon,
                                       isActive ? textColour : &dim);
}

} // namespace fx
