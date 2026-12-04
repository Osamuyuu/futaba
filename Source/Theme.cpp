#include "Theme.h"

#include <juce_audio_processors/juce_audio_processors.h>

#include <atomic>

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
        p.line = c (0xff1f2430);
        p.text = c (0xffc9ced8);
        p.textDim = c (0xff6b7280);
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
        p.buttonOnText = juce::Colours::white;
        p.bypassOn = c (0xff8a3b3b);
        p.popupBg = c (0xff151924);
        p.popupHighlight = c (0xff2a3040);
        p.popupHighlightText = juce::Colours::white;
        p.editorBg = c (0xff151924);
        p.thresh = c (0xfff5c518);
        p.threshText = c (0xfff5c518);
        p.reduction = c (0xff7bd88f);
        p.reductionText = c (0xff7bd88f).withAlpha (0.7f);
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
        p.meterClip = c (0xffe0483e);
        p.overlayVeil = juce::Colours::black.withAlpha (0.55f);
        p.overlayBox = c (0xff151924);
        const juce::uint32 n[] = { 0xff7ed957, 0xff5ec8e5, 0xffe58ce5, 0xff7aa8f0, 0xfff08a7a, 0xfff0d27a };
        for (int i = 0; i < 6; ++i)
            p.nodes[i] = c (n[i]);
        p.transient = c (0xff6fdc7a);
        p.tonal = c (0xff5aa9ff);
        p.both = c (0xfff0f0f0);
        p.mask = c (0xffff707a);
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
        p.line = c (0xffefd0dc);
        p.text = c (0xff5a3947);
        p.textDim = c (0xff9a7282);
        p.title = c (0xffd65a86);
        p.accent = c (0xffec85a6);
        p.accentText = c (0xffc54a78);
        p.knobTrack = c (0xfff6dde6);
        p.knobTop = c (0xffffffff);
        p.knobBottom = c (0xfff9e6ed);
        p.knobRim = c (0xffebc6d4);
        p.knobPointer = c (0xffc54a78);
        p.knobShadow = c (0x2a8c4766);
        p.sliderThumb = juce::Colours::white;
        p.sliderThumbRim = c (0xffe09ab4);
        p.buttonOn = c (0xfff8c6d6);
        p.buttonOnText = c (0xff6a2843);
        p.bypassOn = c (0xffef8396);   // clearly deeper than the other "on" buttons: bypass must not go unnoticed
        p.popupBg = c (0xfffff7fa);
        p.popupHighlight = c (0xfff9d6e2);
        p.popupHighlightText = c (0xff4a2633);
        p.editorBg = c (0xffffffff);
        p.thresh = c (0xffe2a71e);
        p.threshText = c (0xffa7720b);
        p.reduction = c (0xff5aaee6);       // sky blue
        p.reductionText = c (0xff2476b3);   // deeper sky blue for the small GR labels
        p.curve = c (0xff8c4766);
        p.sensCurve = c (0xff7a5cc8);       // violet: stays clear of the sky-blue reduction
        p.spectrumTop = c (0xb8f29cb7);
        p.spectrumBottom = c (0x4cf9c8d7);
        p.nodeRing = c (0xff8c4766);
        p.nodeOutline = juce::Colours::white;
        p.readoutBg = c (0xf5ffffff);
        p.readoutLine = c (0xffefd0dc);
        p.meterWell = c (0xfff8e7ee);
        p.meterLow = c (0xfff6b6c9);
        p.meterHigh = c (0xffd9466f);
        p.meterClip = c (0xffd23a5f);
        p.overlayVeil = c (0x4d3d2530);
        p.overlayBox = c (0xffffffff);
        const juce::uint32 n[] = { 0xff56b25e, 0xff38a2cf, 0xffcc62c0, 0xff6b86dc, 0xffea7161, 0xffdb9f17 };
        for (int i = 0; i < 6; ++i)
            p.nodes[i] = c (n[i]);
        p.transient = c (0xff3da352);       // green, as in the node palette
        p.tonal = c (0xff2b8fd6);           // blue
        p.both = c (0xff8c4766);            // plum: the curve colour
        p.mask = c (0xffee2848);
        p.maskLine = c (0xff7a1036);        // the reference spectrum: deep wine, drawn with a white halo
        const juce::uint32 a[] = { 0xffc79a00, 0xffe0559f, 0xffe87722, 0xff8a5fd0 };
        for (int i = 0; i < 4; ++i)
            p.assign[i] = c (a[i]);
        p.gainChange = c (0xffd9940f);      // amber: not to be mistaken for the Tonal blue
        return p;
    }
}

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

ThemeId ThemeManager::loadSaved()
{
    const auto file = getSettingsFile();
    if (! file.existsAsFile())
        return ThemeId::Sakura;
    juce::PropertiesFile props (file, settingsOptions());
    return props.getValue ("theme") == themeName (ThemeId::Dark) ? ThemeId::Dark : ThemeId::Sakura;
}

ThemeManager::ThemeManager()
{
    gTheme = (int) loadSaved();
    const auto file = getSettingsFile();
    if (file.existsAsFile())
    {
        juce::PropertiesFile props (file, settingsOptions());
        scale = juce::jlimit (0.75f, 2.0f, (float) props.getDoubleValue ("scale", 1.0));
    }
}

void ThemeManager::setScale (float s)
{
    scale = juce::jlimit (0.75f, 2.0f, s);
    {
        juce::PropertiesFile props (getSettingsFile(), settingsOptions());
        props.setValue ("scale", (double) scale);
        props.saveIfNeeded();
    }
    sendSynchronousChangeMessage();
}

void ThemeManager::setTheme (ThemeId id)
{
    gTheme = (int) id;
    {
        juce::PropertiesFile props (getSettingsFile(), settingsOptions());
        props.setValue ("theme", themeName (id));
        props.saveIfNeeded();
    }
    sendSynchronousChangeMessage();
}

} // namespace fx
