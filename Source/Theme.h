#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

namespace fx
{

enum class ThemeId { Dark = 0, Sakura = 1 };

/** Every colour the editor draws with; one instance per theme. */
struct Palette
{
    bool light = false;

    juce::Colour bg;                   // display and knob row
    juce::Colour bar;                  // top and bottom bars
    juce::Colour field;                // value boxes, buttons, combo boxes
    juce::Colour line;                 // outlines, separators
    juce::Colour grid;                 // the lines behind the curves
    juce::Colour text, textDim;
    juce::Colour title;                // the plug-in name
    juce::Colour accent;               // knob arcs, Link slider fill
    juce::Colour accentText;           // small text in the accent colour (Auto Gain readout)
    juce::Colour knobTrack, knobTop, knobBottom, knobRim, knobPointer, knobShadow;
    juce::Colour sliderThumb, sliderThumbRim;
    juce::Colour buttonOn, buttonOnText, bypassOn;
    juce::Colour chosen, chosenLine;   // the half of Simple | Full one is in: fill and outline
    juce::Colour listenOn;             // "LISTEN: DELTA": red under white letters in both themes
    juce::Colour popupBg, popupHighlight, popupHighlightText, editorBg;
    juce::Colour thresh, threshText;
    juce::Colour reduction, reductionText;
    juce::Colour curve, sensCurve, spectrumTop, spectrumBottom;
    juce::Colour nodeRing, nodeOutline;
    juce::Colour readoutBg, readoutLine;
    juce::Colour meterWell, meterLow, meterHigh, meterClip;
    juce::Colour overlayVeil, overlayBox;
    juce::Colour nodes[6];
    juce::Colour transient, tonal, both;        // the two streams and "same for both": curves, handles
    juce::Colour transientText, tonalText;      // the same as text on bars and boxes
    juce::Colour peakBar[2], rmsBar[2];         // the meters of the two streams
    juce::Colour maskLine;                      // masking detection: the reference spectrum, the title
    juce::Colour assign[4];                     // curves of bands assigned to Left, Right, Mid, Side
    juce::Colour gainChange;                    // dynamics gain-change meters

    juce::Colour node (int i) const noexcept { return nodes[(i % 6 + 6) % 6]; }
};

/** Contrast of two opaque colours as WCAG counts it, 1 .. 21. Text wants 4.5, a switched-off value or a line 3. */
float contrastRatio (juce::Colour, juce::Colour) noexcept;
/** Black or white, whichever reads better on a filled shape (it is never less than 4.5). */
juce::Colour inkOn (juce::Colour background) noexcept;
/** The preferred text colour where it can be read on this background, otherwise black or white. */
juce::Colour readableOn (juce::Colour background, juce::Colour preferred) noexcept;
/** For what is switched off: the colour taken towards its background, but not so far that it can no longer be read. */
juce::Colour faded (juce::Colour, juce::Colour background) noexcept;

const Palette& paletteFor (ThemeId) noexcept;
const char* themeName (ThemeId) noexcept;

/** The theme in effect for every editor in this process (message thread). */
ThemeId currentTheme() noexcept;
const Palette& pal() noexcept;

/** The saved choices of theme, UI scale and view, shared by all open editors through juce::SharedResourcePointer.
    The first editor to open loads them; each setter applies its choice to every open editor and saves it
    (Windows: %APPDATA%\<Name>\<Name>.settings, macOS: ~/Library/Application Support/<Name>/<Name>.settings). */
class ThemeManager : public juce::ChangeBroadcaster
{
public:
    ThemeManager();

    void setTheme (ThemeId);
    void setScale (float);                 // UI scale, 0.75 .. 2
    float getScale() const noexcept { return scale; }
    void setSimple (bool);                 // the Simple view or the Full one
    bool isSimple() const noexcept { return simple; }

    static juce::File getSettingsFile();
    static void setSettingsFileForTesting (const juce::File&);   // keeps the user's real settings untouched

private:
    void save (const char* what);
    float scale = 1.0f;
    bool simple = true;                // unless Full was picked
    JUCE_DECLARE_NON_COPYABLE (ThemeManager)
};

} // namespace fx
