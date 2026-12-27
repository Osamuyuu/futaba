#include "Theme.h"

#include <juce_audio_processors/juce_audio_processors.h>

#include <atomic>
#include <cmath>

namespace fx
{

namespace
{
    std::atomic<int> gTheme { (int) ThemeId::Sakura };

    juce::File& settingsFileOverride()
    {
        static juce::File f;
        return f;
    }

    juce::PropertiesFile::Options settingsOptions()
    {
        juce::PropertiesFile::Options o;
        o.applicationName = JucePlugin_Name;
        o.filenameSuffix = ".settings";
        o.folderName = JucePlugin_Name;
        o.osxLibrarySubFolder = "Application Support";
        o.storageFormat = juce::PropertiesFile::storeAsXML;
        o.millisecondsBeforeSaving = -1;   // saved explicitly in setTheme()
        return o;
    }

    juce::Colour c (juce::uint32 argb) { return juce::Colour (argb); }

    // The original Tamer look; the alternative to Sakura since 1.3.1.
    Palette makeDark()
    {
        Palette p;
        p.light = false;
        p.bg = c (0xff0a0c12);
        p.bar = c (0xff10131b);
        p.field = c (0xff10131b);
        p.line = c (0xff3a404e);
        p.grid = c (0xff232936);
        p.text = c (0xffe2e6ee);
        p.textDim = c (0xffa0a8b6);
        p.title = c (0xfff2a93b);
        p.accent = c (0xfff2a93b);
        p.accentText = c (0xfff2a93b);
        p.knobTrack = c (0xff262b36);
        p.knobTop = c (0xff2c313d);
        p.knobBottom = c (0xff14171e);
        p.knobRim = c (0xff3a404d);
        p.knobPointer = juce::Colours::white.withAlpha (0.9f);
        p.knobShadow = juce::Colours::transparentBlack;
        p.sliderThumb = juce::Colours::white;
        p.sliderThumbRim = juce::Colours::transparentBlack;
        p.buttonOn = c (0xff2f6f4a);
        p.chosen = c (0xff2f6f4a);
        p.chosenLine = c (0xff58a77b);
        p.buttonOnText = juce::Colours::white;
        p.bypassOn = c (0xffb04343);
        p.listenOn = c (0xffb3322a);
        p.popupBg = c (0xff151924);
        p.popupHighlight = c (0xff2a3040);
        p.popupHighlightText = juce::Colours::white;
        p.editorBg = c (0xff151924);
        p.thresh = c (0xfff5c518);
        p.threshText = c (0xfff5c518);
        p.reduction = c (0xff7bd88f);
        p.reductionText = c (0xff7bd88f);
        p.curve = c (0xffe6e6e6);
        p.sensCurve = c (0xff6cc6ff);
        p.spectrumTop = c (0xff474d5c).withAlpha (0.85f);
        p.spectrumBottom = c (0xff474d5c).withAlpha (0.25f);
        p.nodeRing = juce::Colours::white;
        p.nodeOutline = juce::Colours::transparentBlack;
        p.readoutBg = c (0xe0151924);
        p.readoutLine = juce::Colours::transparentBlack;
        p.meterWell = c (0xff10131b);
        p.meterLow = c (0xff3fbf5f);
        p.meterHigh = c (0xffe0483e);
        p.meterClip = c (0xffff5a4f);
        p.overlayVeil = juce::Colours::black.withAlpha (0.55f);
        p.overlayBox = c (0xff151924);
        const juce::uint32 n[] = { 0xff7ed957, 0xff5ec8e5, 0xffe58ce5, 0xff7aa8f0, 0xfff08a7a, 0xfff0d27a };
        for (int i = 0; i < 6; ++i)
            p.nodes[i] = c (n[i]);
        p.transient = c (0xff6fdc7a);
        p.tonal = c (0xff6eb4ff);
        p.both = c (0xfff0f0f0);
        p.transientText = p.transient;
        p.tonalText = p.tonal;
        p.peakBar[0] = c (0xff3a7346);
        p.peakBar[1] = c (0xff42689a);
        p.rmsBar[0] = p.transient;
        p.rmsBar[1] = c (0xff8ec7ff);
        p.maskLine = c (0xffffd98a);        // the reference spectrum: pale amber, clear of the purple-to-red bands
        const juce::uint32 a[] = { 0xfff0d24a, 0xffff7fc0, 0xffff9a3c, 0xffb78cff };
        for (int i = 0; i < 4; ++i)
            p.assign[i] = c (a[i]);
        p.gainChange = c (0xfff5c518);
        return p;
    }

    // White and cherry-blossom pink, the default since 1.3.1. The threshold stays gold as in Dark; the gain reduction
    // is sky blue (green in Dark) and the sensitivity curve violet, deepened so they read on a light background.
    Palette makeSakura()
    {
        Palette p;
        p.light = true;
        p.bg = c (0xfffffafc);
        p.bar = c (0xfffbe4ec);
        p.field = c (0xffffffff);
        p.line = c (0xffe4bfcd);
        p.grid = c (0xfff0d8e1);
        p.text = c (0xff4a2633);
        p.textDim = c (0xff785060);
        p.title = c (0xffb5356a);
        p.accent = c (0xffec85a6);
        p.accentText = c (0xffb5356a);
        p.knobTrack = c (0xfff6dde6);
        p.knobTop = c (0xffffffff);
        p.knobBottom = c (0xfff9e6ed);
        p.knobRim = c (0xffebc6d4);
        p.knobPointer = c (0xffc54a78);
        p.knobShadow = c (0x2a8c4766);
        p.sliderThumb = juce::Colours::white;
        p.sliderThumbRim = c (0xffe09ab4);
        p.buttonOn = c (0xfff8c6d6);
        p.chosen = c (0xfff6b6cc);
        p.chosenLine = c (0xffd95583);
        p.buttonOnText = c (0xff6a2843);
        p.bypassOn = c (0xffd23a5f);   // clearly deeper than the other "on" buttons: bypass must not go unnoticed
        p.listenOn = c (0xffc22c4a);
        p.popupBg = c (0xfffff7fa);
        p.popupHighlight = c (0xfff9d6e2);
        p.popupHighlightText = c (0xff4a2633);
        p.editorBg = c (0xffffffff);
        p.thresh = c (0xffe2a71e);
        p.threshText = c (0xff8a5c00);
        p.reduction = c (0xff2f86c4);       // sky blue
        p.reductionText = c (0xff1f6aa3);   // deeper sky blue for the small GR labels
        p.curve = c (0xff8c4766);
        p.sensCurve = c (0xff7a5cc8);       // violet: stays clear of the sky-blue reduction
        p.spectrumTop = c (0xb8f29cb7);
        p.spectrumBottom = c (0x4cf9c8d7);
        p.nodeRing = c (0xff8c4766);
        p.nodeOutline = juce::Colours::white;
        p.readoutBg = c (0xf5ffffff);
        p.readoutLine = c (0xffe4bfcd);
        p.meterWell = c (0xfff8e7ee);
        p.meterLow = c (0xfff6b6c9);
        p.meterHigh = c (0xffd9466f);
        p.meterClip = c (0xffc8264f);
        p.overlayVeil = c (0x4d3d2530);
        p.overlayBox = c (0xffffffff);
        const juce::uint32 n[] = { 0xff56b25e, 0xff38a2cf, 0xffcc62c0, 0xff6b86dc, 0xffea7161, 0xffdb9f17 };
        for (int i = 0; i < 6; ++i)
            p.nodes[i] = c (n[i]);
        p.transient = c (0xff207d3a);       // green and blue, deep enough to stand out from white
        p.tonal = c (0xff1a6eb9);
        p.both = c (0xff8c4766);            // plum: the curve colour
        p.transientText = c (0xff1d7535);
        p.tonalText = c (0xff1f6aa3);
        p.peakBar[0] = c (0xff3f9657);
        p.peakBar[1] = c (0xff3f88c9);
        p.rmsBar[0] = c (0xff0b401c);
        p.rmsBar[1] = c (0xff0b3663);
        p.maskLine = c (0xff7a1036);        // the reference spectrum: deep wine, drawn with a white halo
        const juce::uint32 a[] = { 0xff9a7400, 0xffcf3f8c, 0xffc95f0c, 0xff8a5fd0 };
        for (int i = 0; i < 4; ++i)
            p.assign[i] = c (a[i]);
        p.gainChange = c (0xffb87700);      // amber: not to be mistaken for the Tonal blue
        return p;
    }
}

//==============================================================================
static float luminance (juce::Colour colour) noexcept
{
    auto linear = [] (float v) { return v <= 0.04045f ? v / 12.92f : std::pow ((v + 0.055f) / 1.055f, 2.4f); };
    return 0.2126f * linear (colour.getFloatRed()) + 0.7152f * linear (colour.getFloatGreen()) + 0.0722f * linear (colour.getFloatBlue());
}

float contrastRatio (juce::Colour a, juce::Colour b) noexcept
{
    const float la = luminance (a), lb = luminance (b);
    return (juce::jmax (la, lb) + 0.05f) / (juce::jmin (la, lb) + 0.05f);
}

juce::Colour inkOn (juce::Colour background) noexcept
{
    return contrastRatio (juce::Colours::white, background) >= contrastRatio (juce::Colours::black, background) ? juce::Colours::white
                                                                                                                 : juce::Colours::black;
}

juce::Colour readableOn (juce::Colour background, juce::Colour preferred) noexcept
{
    return contrastRatio (preferred, background) >= 4.5f ? preferred : inkOn (background);
}

juce::Colour faded (juce::Colour colour, juce::Colour background) noexcept
{
    float lo = 0.0f, hi = 1.0f;         // how far towards the background
    for (int i = 0; i < 8; ++i)
    {
        const float mid = 0.5f * (lo + hi);
        (contrastRatio (colour.interpolatedWith (background, mid), background) >= 3.3f ? lo : hi) = mid;
    }
    return colour.interpolatedWith (background, lo);
}

//==============================================================================
const Palette& paletteFor (ThemeId id) noexcept
{
    static const Palette dark = makeDark();
    static const Palette sakura = makeSakura();
    return id == ThemeId::Sakura ? sakura : dark;
}

const char* themeName (ThemeId id) noexcept
{
    return id == ThemeId::Sakura ? "Sakura" : "Dark";
}

ThemeId currentTheme() noexcept
{
    return gTheme.load() == (int) ThemeId::Sakura ? ThemeId::Sakura : ThemeId::Dark;
}

const Palette& pal() noexcept
{
    return paletteFor (currentTheme());
}

//==============================================================================
juce::File ThemeManager::getSettingsFile()
{
    if (settingsFileOverride() != juce::File())
        return settingsFileOverride();
    return settingsOptions().getDefaultFile();
}

void ThemeManager::setSettingsFileForTesting (const juce::File& f)
{
    settingsFileOverride() = f;
}

ThemeManager::ThemeManager()
{
    // Sakura, 100 % and Simple unless something else was picked
    gTheme = (int) ThemeId::Sakura;
    const auto file = getSettingsFile();
    if (! file.existsAsFile())
        return;
    // (somebody else may be writing it just now)
    for (int tries = 0; tries < 5; ++tries)
    {
        juce::PropertiesFile props (file, settingsOptions());
        if (props.isValidFile())
        {
            if (props.getValue ("theme") == themeName (ThemeId::Dark))
                gTheme = (int) ThemeId::Dark;
            const double s = props.getDoubleValue ("scale", 1.0);
            scale = std::isfinite (s) && s > 0.0 ? (float) juce::jlimit (0.75, 2.0, s) : 1.0f;
            simple = props.getValue ("view") != "full";
            return;
        }
        juce::Thread::sleep (10);
    }
}

// Only what was picked: the others in the file can be from another program with this plug-in open. If the file cannot be read
// they are written as they are here, so that none is lost.
void ThemeManager::save (const char* what)
{
    juce::PropertiesFile props (getSettingsFile(), settingsOptions());
    auto wanted = [&] (const char* key) { return ! props.isValidFile() || juce::String (what) == key; };
    const bool theme = wanted ("theme"), size = wanted ("scale"), view = wanted ("view");
    if (theme) props.setValue ("theme", themeName (currentTheme()));
    if (size)  props.setValue ("scale", (double) scale);
    if (view)  props.setValue ("view", simple ? "simple" : "full");
    props.saveIfNeeded();
}

void ThemeManager::setSimple (bool s)
{
    simple = s;
    save ("view");
    sendSynchronousChangeMessage();
}

void ThemeManager::setScale (float s)
{
    scale = juce::jlimit (0.75f, 2.0f, s);
    save ("scale");
    sendSynchronousChangeMessage();
}

void ThemeManager::setTheme (ThemeId id)
{
    gTheme = (int) id;
    save ("theme");
    sendSynchronousChangeMessage();
}

} // namespace fx
