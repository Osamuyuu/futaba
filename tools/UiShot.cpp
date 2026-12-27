// Renders the real editor (same sources as the plug-in) to PNG while feeding audio to two instances, and runs
// interaction tests on it, so the GUI can be checked without a DAW.
// usage: UiShot out_prefix [settle ms]
// Settings and presets go to a temporary folder; the user's real files are never touched.
#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <cmath>
#include <iostream>
#include <limits>
#include <string>
#include <vector>

#include "../Source/PluginEditor.h"
#include "../Source/PluginProcessor.h"
#include "TextProbe.h"

using namespace juce;
using namespace fx;

static void say (const String& s) { std::cout << s.toStdString() << std::endl; }

#if JUCE_WINDOWS
std::vector<std::string> toolArguments();     // tools/HostArgs.cpp: the command line as UTF-8 (main()'s argv is in the system code page)
#endif

static StringArray commandLine ([[maybe_unused]] int argc, [[maybe_unused]] char* argv[])
{
    StringArray a;
   #if JUCE_WINDOWS
    for (const auto& s : toolArguments())
        a.add (String::fromUTF8 (s.c_str()));
   #else
    for (int i = 0; i < argc; ++i)
        a.add (String::fromUTF8 (argv[i]));
   #endif
    return a;
}

/** The theme in the settings file. */
static ThemeId savedTheme()
{
    return ThemeManager::getSettingsFile().loadFileAsString().contains ("val=\"" + String (themeName (ThemeId::Dark)) + "\"") ? ThemeId::Dark : ThemeId::Sakura;
}

constexpr float kMacWider = 1.12f;           // how much wider a text may be in the font of another system

static int picturesNotWritten = 0;
static void savePng (Component& c, const File& f, float scale = 1.0f)
{
    auto img = c.createComponentSnapshot (c.getLocalBounds(), true, scale);
    f.deleteFile();
    FileOutputStream os (f);
    PNGImageFormat png;
    const bool written = os.openedOk() && png.writeImageToStream (img, os);
    os.flush();
    if (! written || os.getStatus().failed())
    {
        ++picturesNotWritten;
        say ("CANNOT WRITE " + f.getFullPathName());
        return;
    }
    say ("wrote " + f.getFullPathName() + " (" + String (img.getWidth()) + "x" + String (img.getHeight()) + ")");
}

// Track A: a drum loop like signal (kick thumps, noise hits) over a held bass note.
static AudioBuffer<float> makeDrums (double sr, double seconds)
{
    const int n = (int) (sr * seconds);
    AudioBuffer<float> b (2, n);
    Random rng (7);
    double ph = 0.0, kph = 0.0;
    for (int i = 0; i < n; ++i)
    {
        const double t = i / sr;
        const double beat = std::fmod (t, 0.5);
        const double kf = 50.0 + 90.0 * std::exp (-beat / 0.03);
        kph += 2.0 * MathConstants<double>::pi * kf / sr;
        const double kick = 0.6 * std::sin (kph) * std::exp (-beat / 0.12);
        const double hb = std::fmod (t + 0.25, 0.5);
        const double snare = 0.35 * (rng.nextDouble() * 2.0 - 1.0) * std::exp (-hb / 0.05);
        const double hat = 0.08 * (rng.nextDouble() * 2.0 - 1.0) * std::exp (-std::fmod (t, 0.125) / 0.012);
        ph += 2.0 * MathConstants<double>::pi * 110.0 / sr;
        const double bass = 0.18 * (std::sin (ph) + 0.4 * std::sin (2.0 * ph) + 0.2 * std::sin (3.0 * ph));
        b.setSample (0, i, (float) (kick + snare + hat + bass));
        b.setSample (1, i, (float) (kick + snare * 0.8 + hat * 1.2 + bass));
    }
    return b;
}

// Track B: a held chord with slow vibrato (a pad / vocal like, tonal signal) centred in the low mids.
static AudioBuffer<float> makePad (double sr, double seconds)
{
    const int n = (int) (sr * seconds);
    AudioBuffer<float> b (2, n);
    const double notes[] = { 196.0, 246.9, 293.7, 392.0 };
    double ph[4] {};
    for (int i = 0; i < n; ++i)
    {
        const double t = i / sr;
        double v = 0.0;
        for (int k = 0; k < 4; ++k)
        {
            ph[k] += 2.0 * MathConstants<double>::pi * notes[k] * (1.0 + 0.004 * std::sin (2.0 * MathConstants<double>::pi * 5.0 * t + k)) / sr;
            for (int h = 1; h <= 10; ++h)
                v += std::sin (h * ph[k]) / (h * 1.3);
        }
        const float s = (float) (0.07 * v);
        b.setSample (0, i, s);
        b.setSample (1, i, s * 0.92f);
    }
    return b;
}

// counts the parameter gestures a wrapper would pass on to the host
struct GestureLog : AudioProcessorParameter::Listener
{
    std::vector<int> begun, ended;
    void parameterValueChanged (int, float) override {}
    void parameterGestureChanged (int index, bool starting) override { (starting ? begun : ended).push_back (index); }
};

struct HostSide : AudioProcessorListener
{
    int stateChanged = 0;
    void audioProcessorParameterChanged (AudioProcessor*, int, float) override {}
    void audioProcessorChanged (AudioProcessor*, const ChangeDetails& d) override { stateChanged += d.nonParameterStateChanged ? 1 : 0; }
};

//======================================================================================================================
// The two views: the switch, the controls of the Simple view, what "Full (3)" counts, and the numbers both views have to
// reach: how large and how clear every text is, that nothing is cut off or over something else, what redraws at rest.
struct ViewTests
{
    const String prefix;
    const File testRoot;
    const AudioBuffer<float>& signal;
    Component& stage;                                 // where the menus open
    int fails = 0;

    void check (const String& what, float got, float want, float tol)
    {
        const bool ok = std::abs (got - want) <= tol;
        if (! ok) ++fails;
        say (String (ok ? "  PASS " : "  FAIL ") + what + ": got " + String (got, 3) + ", want " + String (want, 3));
    }
    void check1 (const String& what, bool ok) { check (what, ok ? 1.0f : 0.0f, 1.0f, 0.0f); }

    static void wait (int ms) { MessageManager::getInstance()->runDispatchLoopUntil (ms); }
    /** Held for as long as the statement it is used in: without an open window nothing else keeps it (what is set is in the
        settings file then, where the next window finds it). */
    static SharedResourcePointer<ThemeManager> theme() { return {}; }

    //------------------------------------------------------------------------------------------------ an instance and its window
    struct Window
    {
        explicit Window (int channels = 2)
        {
            proc.setPlayConfigDetails (channels, channels, 48000.0, 512);
            proc.prepareToPlay (48000.0, 512);
            open();
        }
        void open() { editor.reset (proc.createEditor()); view().runTimerNow(); }
        FxAudioProcessorEditor& ed() { return *dynamic_cast<FxAudioProcessorEditor*> (editor.get()); }
        MainView& view() { return ed().getView(); }
        EqPlot& plot() { return view().plot; }
        SimpleStrip::Controls& strip() { return view().strip.getControls (view().strip.getBand()); }
        RangedAudioParameter* param (const String& id) { return proc.apvts.getParameter (id); }
        void set (const String& id, float v) { auto* p = param (id); p->setValueNotifyingHost (p->convertTo0to1 (v)); }
        void set (int b, const char* what, float v) { set (pid::band (b, what), v); }
        float get (const String& id) { auto* p = param (id); return p->convertFrom0to1 (p->getValue()); }
        float get (int b, const char* what) { return get (pid::band (b, what)); }
        void tick() { wait (5); view().runTimerNow(); }
        std::vector<float> values()
        {
            std::vector<float> v;
            for (auto* p : proc.getParameters()) v.push_back (p->getValue());
            return v;
        }
        void play (const AudioBuffer<float>& signal, double seconds, float gain = 1.0f)
        {
            AudioBuffer<float> buf (2, 512);
            MidiBuffer midi;
            for (int k = 0; k < (int) (seconds * 48000.0 / 512.0); ++k)
            {
                position = position + 1024 > signal.getNumSamples() ? 0 : position + 512;
                for (int c = 0; c < 2; ++c) buf.copyFrom (c, 0, signal.getReadPointer (c, position), 512, gain);
                proc.processBlock (buf, midi);
                if (k % 8 == 7) { wait (10); view().runTimerNow(); }
            }
            tick();
        }

        std::unique_ptr<FxAudioProcessor> owner = std::make_unique<FxAudioProcessor>();
        FxAudioProcessor& proc = *owner;
        std::unique_ptr<AudioProcessorEditor> editor;
        int position = 0;
    };

    //------------------------------------------------------------------------------------------------ the mouse
    static MouseEvent at (Component& c, Point<float> pos, Point<float> down, int clicks, bool dragged, int mods = ModifierKeys::leftButtonModifier)
    {
        return MouseEvent (Desktop::getInstance().getMainMouseSource(), pos, ModifierKeys (mods), MouseInputSource::defaultPressure,
                           MouseInputSource::defaultOrientation, MouseInputSource::defaultRotation, MouseInputSource::defaultTiltX, MouseInputSource::defaultTiltY,
                           &c, &c, Time::getCurrentTime(), down, Time::getCurrentTime(), clicks, dragged);
    }
    static void drag (Window& w, Component& c, Point<float> a, Point<float> b, int mods = ModifierKeys::leftButtonModifier)
    {
        c.mouseDown (at (c, a, a, 1, false, mods));
        w.view().mouseDown (at (c, a, a, 1, false, mods));
        for (int s = 1; s <= 6; ++s)
            c.mouseDrag (at (c, a + (b - a) * ((float) s / 6.0f), a, 1, true, mods));
        c.mouseUp (at (c, b, a, 1, a != b, mods));
        w.view().mouseUp (at (c, b, a, 1, a != b, mods));
        w.tick();
    }
    static void click (Window& w, Component& c, Point<float> a, int mods = ModifierKeys::leftButtonModifier) { drag (w, c, a, a, mods); }
    static void press (Window& w, Button& b)
    {
        const Point<float> c0 (2.0f, 2.0f);
        w.view().mouseDown (at (b, c0, c0, 1, false));
        b.triggerClick();
        wait (5);
        w.view().mouseUp (at (b, c0, c0, 1, false));
        w.tick();
    }
    Component* openMenu()
    {
        for (auto* c : stage.getChildren())
            if (c->getName() == "menu") return c;
        return nullptr;
    }

    //------------------------------------------------------------------------------------------------ a setting that shows a lot
    static void showcase (Window& w)
    {
        w.proc.presets.load (0);
        w.set (pid::source, 1.0f);
        w.set (0, "on", 1.0f); w.set (0, "freq", 35.0f); w.set (0, "freq2", 35.0f); w.set (0, "slope", 2.0f);
        w.set (1, "on", 1.0f); w.set (1, "freq", 75.0f); w.set (1, "gT", 6.0f);
        w.set (2, "on", 1.0f); w.set (2, "freq", 320.0f); w.set (2, "gT", -1.0f); w.set (2, "gN", -5.5f); w.set (2, "qT", 1.4f); w.set (2, "qN", 1.4f);
        w.set (4, "on", 1.0f); w.set (4, "freq", 2600.0f); w.set (4, "gT", 4.5f); w.set (4, "gN", 4.5f); w.set (4, "qT", 0.9f); w.set (4, "qN", 0.9f);
        w.set (6, "on", 1.0f); w.set (6, "freq", 9000.0f); w.set (6, "gT", 5.0f); w.set (6, "gN", -2.0f);
        w.plot().choose (2);
        w.tick();
    }
    // the longest texts there are, and everything lit that can be lit
    static void crowded (Window& w, int chosen)
    {
        for (int b = 0; b < kNumBands; ++b)
        {
            w.set (b, "on", 1.0f);
            w.set (b, "freq", b == kBandHP ? 33.3f : b == kBandLP ? 17800.0f : 110.0f * std::pow (2.6f, (float) (b - 1)));
            w.set (b, "qT", 12.55f); w.set (b, "qN", b == 3 ? 0.55f : 12.55f);
            if (isNumbered (b)) { w.set (b, "gT", b % 2 == 0 ? -18.5f : 12.5f); w.set (b, "gN", b % 2 == 0 ? 12.5f : -18.5f); w.set (b, "slope", 4.0f); }
        }
        w.set (0, "freq2", 188.8f); w.set (kBandLP, "freq2", 12500.0f); w.set (0, "slope", 4.0f);
        w.set (1, "type", (float) Notch); w.set (5, "type", (float) Bandpass);
        w.set (3, "dyn", (float) TriBoth); w.set (3, "rT", -18.5f); w.set (3, "rN", -24.0f); w.set (3, "pT", -100.0f); w.set (3, "pN", 100.0f);
        w.set (pid::outT, -18.5f); w.set (pid::outN, -18.5f);
        w.set (pid::bypass, 1.0f); w.set (pid::solo, 1.0f); w.set (pid::delta, 1.0f); w.set (pid::phase, 1.0f); w.set (pid::eqbyp, 1.0f);
        w.set (pid::sclT, 55.0f); w.set (pid::sclN, 155.0f); w.set (pid::mpT, -100.0f); w.set (pid::mpN, 100.0f);
        w.plot().choose (chosen);
        w.tick();
    }

    //------------------------------------------------------------------------------------------------ 1) the switch
    void theSwitch()
    {
        say ("the two views: the switch");
        const auto file = testRoot.getChildFile ("view.settings");
        ThemeManager::setSettingsFileForTesting (file);
        {
            Window a, b;
            auto &v = a.view();
            check1 ("no settings file yet: the Simple view", theme()->isSimple() && v.strip.isVisible() && ! v.bands.isVisible() && ! file.existsAsFile());
            const auto place = v.viewSwitch.getBounds(), gear = v.gearButton.getBounds(), size = a.ed().getBounds();
            check1 ("  the switch is directly left of the gear", place.getRight() < gear.getX() && gear.getX() - place.getRight() < 12 && place.getY() == gear.getY());

            HostSide host;
            GestureLog log;
            a.proc.addListener (&host);
            for (auto* p : a.proc.getParameters()) p->addListener (&log);
            MemoryBlock before, after;
            a.proc.getStateInformation (before);
            const auto values = a.values();
            press (a, v.viewSwitch.full);
            check1 ("Full clicked: every control is there", ! v.strip.isVisible() && v.bands.isVisible() && v.maskButton.isVisible() && v.master.delta.isVisible() && ! theme()->isSimple());
            check1 ("  the switch, the gear and the window are where they were", v.viewSwitch.getBounds() == place && v.gearButton.getBounds() == gear && a.ed().getBounds() == size);
            check1 ("  the other open window followed", ! b.view().strip.isVisible() && b.view().bands.isVisible());
            check1 ("  saved", file.loadFileAsString().contains ("full"));
            press (b, b.view().viewSwitch.simple);
            check1 ("Simple clicked in the other window: this one follows", v.strip.isVisible() && ! v.bands.isVisible() && v.viewSwitch.getBounds() == place && a.ed().getBounds() == size);
            press (a, v.viewSwitch.full);
            wait (30);
            a.proc.getStateInformation (after);
            check1 ("switching moves no parameter and opens no gesture", a.values() == values && log.begun.empty());
            check1 ("  ... makes no undo step", ! a.proc.canUndo());
            check1 ("  ... tells the host of no change, and the session is the same to the byte", host.stateChanged == 0 && before == after);
            a.proc.removeListener (&host);
            for (auto* p : a.proc.getParameters()) p->removeListener (&log);
        }
        {
            Window a;
            check1 ("every window closed, one opened: the Full view is remembered", ! theme()->isSimple() && a.view().bands.isVisible());
            theme()->setTheme (ThemeId::Dark);
            theme()->setScale (1.25f);
            theme()->setSimple (true);
        }
        {
            Window a;
            check1 ("the view, the theme and the scale are kept beside each other", theme()->isSimple() && currentTheme() == ThemeId::Dark && std::abs (theme()->getScale() - 1.25f) < 0.001f);
            theme()->setTheme (ThemeId::Sakura);
            theme()->setScale (1.0f);
        }
        for (const auto* text : { "", "<PROPERTIES><VALUE name=\"view\" va", "\x01\x02 no settings at all", "<PROPERTIES><VALUE name=\"view\" val=\"sideways\"/></PROPERTIES>" })
        {
            file.replaceWithText (String::fromUTF8 (text));
            Window a;
            const bool simple = theme()->isSimple() && a.view().strip.isVisible();
            press (a, a.view().viewSwitch.full);
            check1 ("damaged settings file (" + String (String::fromUTF8 (text).length()) + " characters): Simple; a click on Full is saved over it",
                    simple && a.view().bands.isVisible() && file.loadFileAsString().contains ("\"full\""));
        }
        {
            Window a;
            file.setReadOnly (true);
            theme()->setSimple (true);
            check1 ("a settings file that cannot be written: the view changes all the same", a.view().strip.isVisible());
            file.setReadOnly (false);
            theme()->setSimple (true);
        }
    }

    //------------------------------------------------------------------------------------------------ 2) switching with something in hand
    void inHand()
    {
        say ("the two views: switched with something in hand");
        auto w = std::make_unique<Window>();
        theme()->setSimple (true);
        showcase (*w);
        GestureLog log;
        for (auto* p : w->proc.getParameters()) p->addListener (&log);
        auto closed = [&] { return ! log.begun.empty() && log.begun.size() == log.ended.size(); };
        auto clear = [&] { log.begun.clear(); log.ended.clear(); };
        const Point<float> p0 (5.0f, 5.0f), p1 (5.0f, -20.0f);
        {
            auto& f = *w->strip().freq;
            f.showEditor();
            if (auto* te = f.getEditor()) te->setText ("2k", false);
            theme()->setSimple (false);
            check1 ("a value being typed: taken over, the text box is gone", ! f.isEditing() && std::abs (w->get (2, "freq") - 2000.0f) < 1.0f && closed());
            clear();
            auto& f2 = w->view().bands.getColumn (2).gain->t;
            f2.showEditor();
            if (auto* te = f2.getEditor()) te->setText ("-7", false);
            theme()->setSimple (true);
            check1 ("  the same the other way round", ! f2.isEditing() && std::abs (w->get (2, "gT") + 7.0f) < 0.01f && closed());
            clear();
        }
        {
            auto& f = w->strip().streams->t;
            f.mouseDown (at (f, p0, p0, 1, false));
            w->view().mouseDown (at (f, p0, p0, 1, false));
            f.mouseDrag (at (f, p1, p0, 1, true));
            const float moved = w->get (2, "gT");
            theme()->setSimple (false);
            check1 ("a value being dragged: the drag ends, its gesture is closed", closed() && moved > -7.0f);
            f.mouseDrag (at (f, p1 + p1, p0, 1, true));
            f.mouseUp (at (f, p1 + p1, p0, 1, true));
            w->view().mouseUp (at (f, p1 + p1, p0, 1, true));
            check1 ("  the mouse, still down, moves nothing any more", std::abs (w->get (2, "gT") - moved) < 0.001f && closed());
            clear();
        }
        {
            auto& pair = *w->view().bands.getColumn (2).gain;
            const auto grip = pair.getGripBounds().getCentre().toFloat();
            pair.mouseDown (at (pair, grip, grip, 1, false));
            pair.mouseDrag (at (pair, grip.translated (0.0f, -20.0f), grip, 1, true));
            theme()->setSimple (true);
            pair.mouseUp (at (pair, grip.translated (0.0f, -20.0f), grip, 1, true));
            check1 ("a link grip being dragged: the same", closed());
            clear();
        }
        {
            auto& plot = w->plot();
            const auto h = plot.handlePos (6, kT);
            plot.mouseDown (at (plot, h, h, 1, false));
            plot.mouseDrag (at (plot, h.translated (20.0f, -30.0f), h, 1, true));
            theme()->setSimple (false);
            const float g = w->get (6, "gT");
            const bool ended = closed();
            plot.mouseDrag (at (plot, h.translated (20.0f, -90.0f), h, 1, true));
            plot.mouseUp (at (plot, h.translated (20.0f, -90.0f), h, 1, true));
            check1 ("a band being dragged in the graph: the same", ended && closed() && std::abs (w->get (6, "gT") - g) < 0.001f);
            clear();
        }
        {
            theme()->setSimple (true);
            w->view().sourceButton.clicked();
            const bool open = openMenu() != nullptr;
            theme()->setSimple (false);
            wait (30);
            check1 ("a list that is open: closed", open && openMenu() == nullptr);
        }
        {
            const double t0 = Time::getMillisecondCounterHiRes();
            for (int i = 0; i < 40; ++i)
                theme()->setSimple (i % 2 == 0);
            const double each = (Time::getMillisecondCounterHiRes() - t0) / 40.0;
            check1 ("switched 40 times in a row (" + String (each, 1) + " ms each, with the settings file written)", w->view().bands.isVisible() && ! w->view().strip.isVisible());
            theme()->setSimple (true);
            auto& f = *w->strip().q;
            f.showEditor();
            if (auto* te = f.getEditor()) te->setText ("3", false);
            auto& n = w->strip().streams->n;
            n.mouseDown (at (n, p0, p0, 1, false));
            n.mouseDrag (at (n, p1, p0, 1, true));
            theme()->setSimple (false);
            theme()->setSimple (true);
            for (auto* p : w->proc.getParameters()) p->removeListener (&log);
            w->editor.reset();                        // (nothing may be left that comes back to it)
            wait (30);
            check1 ("  and the window closed right after it: no gesture is left open", closed());
            w->open();
            check1 ("  a window opened again is in order", w->view().strip.isVisible() && ! w->view().bands.isVisible());
        }
        theme()->setSimple (true);
    }

    //------------------------------------------------------------------------------------------------ 3) the Simple view's controls
    void field (Window& w, const String& name, ValueField& f, const StringArray& ids, const char* typed, float typedValue, float tolerance)
    {
        w.set (ids[0], typedValue * 0.5f);
        for (int i = 1; i < ids.size(); ++i) w.set (ids[i], typedValue * 0.5f);
        w.tick();
        auto all = [&] (std::function<bool (float value, int i)> ok)
        {
            for (int i = 0; i < ids.size(); ++i) if (! ok (w.get (ids[i]), i)) return false;
            return true;
        };
        std::vector<float> from;
        auto note = [&] { from.clear(); for (auto& id : ids) from.push_back (w.get (id)); };
        auto undone = [&] { w.proc.undo(); w.tick(); return all ([&] (float v, int i) { return std::abs (v - from[(size_t) i]) <= std::abs (from[(size_t) i]) * 0.002f + 0.002f; }); };
        const Point<float> p0 (8.0f, 8.0f);
        String bad;
        note();
        drag (w, f, p0, p0.translated (0.0f, -30.0f));
        if (! all ([&] (float v, int i) { return v > from[(size_t) i]; })) bad << " drag";
        if (! undone()) bad << " undo-of-drag";
        MouseWheelDetails wheel {};
        wheel.deltaY = 0.25f;
        f.mouseWheelMove (at (f, p0, p0, 0, false, 0), wheel);
        if (! all ([&] (float v, int i) { return v > from[(size_t) i]; })) bad << " wheel";
        if (! undone()) bad << " undo-of-wheel";
        f.mouseDoubleClick (at (f, p0, p0, 2, false));
        if (! f.isEditing()) bad << " double-click";
        else
        {
            f.getEditor()->setText (typed, false);
            f.getEditor()->onReturnKey();
            if (f.isEditing() || ! all ([&] (float v, int) { return std::abs (v - typedValue) <= tolerance; })) bad << " typing";
        }
        click (w, f, p0, ModifierKeys::leftButtonModifier | ModifierKeys::altModifier);
        if (! all ([&] (float v, int i) { auto* p = w.param (ids[i]); return std::abs (v - p->convertFrom0to1 (p->getDefaultValue())) <= 0.01f; })) bad << " Alt-click";
        // moved by automation: shown without anybody touching the control
        for (auto& id : ids) w.set (id, typedValue);
        w.tick();
        const auto s = probe::shoot (w.ed());
        const auto area = w.ed().getLocalArea (&f, f.getLocalBounds()).toFloat();
        const auto shown = s.in (area);
        if (shown.size() != 1 || shown[0]->text.trim() != f.getShownText() || ! w.param (ids[0])->getCurrentValueAsText().startsWith (f.getShownText())) bad << " display";
        check1 (name + ": drag, wheel, double-click, typing, Alt-click, Undo, and the display follows" + (bad.isEmpty() ? String() : " - NOT:" + bad), bad.isEmpty());
    }

    void simpleControls()
    {
        say ("the Simple view: its controls");
        Window w;
        theme()->setSimple (true);
        w.play (signal, 0.5);
        auto& v = w.view();
        auto& plot = w.plot();
        auto id = [] (int b, const char* what) { return pid::band (b, what); };

        check1 ("nothing on: the graph says how to begin", probe::shoot (w.ed()).has (ko (u8"그래프를 클릭하면")));
        click (w, plot, { plot.xForFreq (1000.0f), plot.yForGain (6.0f) });
        const int made = plot.getChosen();
        check1 ("a click there makes a band, and its settings are the ones shown (band " + bandLabel (made) + ")",
                w.get (made, "on") > 0.5f && v.strip.getBand() == made && std::abs (w.get (made, "gT") - 6.0f) < 0.2f && std::abs (w.get (made, "freq") - 1000.0f) < 15.0f
                    && w.strip().freq->isVisible() && ! probe::shoot (w.ed()).has (ko (u8"그래프를 클릭하면 그 자리에")));
        w.proc.undo();
        w.tick();
        check1 ("  one Undo takes it back", w.get (made, "on") < 0.5f);
        check ("  it is a Peak: it moves what is under the mouse", w.get (made, "type"), (float) Peak, 0.0f);
        String order;
        for (const float hz : { 100.0f, 260.0f, 680.0f, 1800.0f, 4600.0f, 40.0f })      // (each beside the curves of those before)
        {
            click (w, plot, { plot.xForFreq (hz), plot.yForGain (10.0f) });
            order << plot.getChosen();
        }
        check1 ("  one click after the other: the shelves come last (" + order + ")", order == "234561");

        showcase (w);
        // which band: the graph and the row are one
        const auto h6 = plot.handlePos (6, kN);
        click (w, plot, h6);
        check1 ("band 6 clicked in the graph: chosen in the row", v.strip.getBand() == 6 && w.strip().streams->isVisible() && w.strip().streams->n.getParameter() == w.param (id (6, "gN")));
        press (w, v.strip.getChip (1));
        check1 ("chip 1 clicked: chosen in the graph too, and still on", plot.getChosen() == 1 && v.strip.getBand() == 1 && w.get (1, "on") > 0.5f);
        press (w, v.strip.getChip (1));
        check1 ("  clicked again: off", w.get (1, "on") < 0.5f && v.strip.getBand() == 1);
        press (w, v.strip.getChip (1));
        check1 ("  and on again", w.get (1, "on") > 0.5f);
        press (w, v.strip.onButton);
        check1 ("On clicked: off, the button says so", w.get (1, "on") < 0.5f && v.strip.onButton.getButtonText() == "Off" && w.strip().freq->isDimmed());
        press (w, v.strip.onButton);
        check1 ("  and on", w.get (1, "on") > 0.5f && v.strip.onButton.getButtonText() == "On" && ! w.strip().freq->isDimmed());
        press (w, v.strip.getChip (3));
        check1 ("a chip of a band that is off: chosen, not switched on", v.strip.getBand() == 3 && w.get (3, "on") < 0.5f);
        drag (w, *w.strip().freq, { 8.0f, 8.0f }, { 8.0f, -20.0f });
        check1 ("  its frequency moved: it goes on", w.get (3, "on") > 0.5f);
        w.proc.undo();
        w.tick();
        check1 ("  one Undo takes back both", w.get (3, "on") < 0.5f && std::abs (w.get (3, "freq") - w.param (id (3, "freq"))->convertFrom0to1 (w.param (id (3, "freq"))->getDefaultValue())) < 1.0f);
        click (w, *w.strip().freq, { 8.0f, 8.0f }, ModifierKeys::leftButtonModifier | ModifierKeys::altModifier);
        check1 ("  Alt-click (a reset) leaves it off", w.get (3, "on") < 0.5f);

        // every value, by every way there is
        press (w, v.strip.getChip (2));
        field (w, "Freq", *w.strip().freq, { id (2, "freq") }, "800", 800.0f, 0.5f);
        field (w, "Transient", w.strip().streams->t, { id (2, "gT") }, "7.5", 7.5f, 0.01f);
        field (w, "Tonal", w.strip().streams->n, { id (2, "gN") }, "7.5", 7.5f, 0.01f);
        field (w, "Q (both streams)", *w.strip().q, { id (2, "qT"), id (2, "qN") }, "2.5", 2.5f, 0.01f);
        press (w, v.strip.getChip (0));
        field (w, "HP Freq (both streams)", *w.strip().freq, { id (0, "freq"), id (0, "freq2") }, "120", 120.0f, 0.2f);
        field (w, "HP Transient", w.strip().streams->t, { id (0, "freq") }, "120", 120.0f, 0.2f);
        field (w, "HP Tonal", w.strip().streams->n, { id (0, "freq2") }, "120", 120.0f, 0.2f);
        press (w, v.strip.getChip (7));
        field (w, "LP Freq (both streams)", *w.strip().freq, { id (7, "freq"), id (7, "freq2") }, "8k", 8000.0f, 5.0f);
        field (w, "Output Transient", v.master.output.t, { pid::outT }, "6", 6.0f, 0.01f);
        field (w, "Output Tonal", v.master.output.n, { pid::outN }, "6", 6.0f, 0.01f);
        w.set (0, "freq", 40.0f); w.set (0, "freq2", 80.0f);
        press (w, v.strip.getChip (0));
        check1 ("HP with two cutoffs reads \"" + w.strip().freq->getShownText() + "\"", w.strip().freq->getShownText() == "40 / 80");
        w.strip().freq->commitText ("30/60");
        check1 ("  30/60 typed: one each", std::abs (w.get (0, "freq") - 30.0f) < 0.1f && std::abs (w.get (0, "freq2") - 60.0f) < 0.1f);
        w.strip().freq->commitText ("50");
        check1 ("  50 typed: both", std::abs (w.get (0, "freq") - 50.0f) < 0.1f && std::abs (w.get (0, "freq2") - 50.0f) < 0.1f);

        // lists and buttons
        auto list = [&] (const String& name, ChoiceButton& c, const String& param, int item)
        {
            press (w, c);
            const bool open = openMenu() != nullptr;
            PopupMenu::dismissAllActiveMenus();
            wait (20);
            c.setIndex (item);
            const bool set2 = roundToInt (w.get (param)) == item;
            w.set (param, (float) (item + 1));
            w.tick();
            const auto s = probe::shoot (w.ed());
            check1 (name + ": a click opens the list, a choice sets it, the display follows",
                    open && set2 && c.getIndex() == item + 1 && s.in (w.ed().getLocalArea (&c, c.getLocalBounds()).toFloat()).size() == 1
                        && s.in (w.ed().getLocalArea (&c, c.getLocalBounds()).toFloat())[0]->text.trim() == c.getShownText());
        };
        list ("Slope (HP)", *w.strip().shape, id (0, "slope"), 2);
        press (w, v.strip.getChip (2));
        list ("Type", *w.strip().shape, id (2, "type"), (int) Notch);
        list ("Source", v.sourceButton, pid::source, 2);
        w.set (2, "type", (float) Notch);
        w.tick();
        check1 ("Notch: the gains, which it does not use, are off", ! w.strip().streams->isEnabled());
        w.set (2, "type", (float) Peak);
        w.tick();
        check1 ("  Peak: they are back", w.strip().streams->isEnabled());
        press (w, v.master.soloT);
        check ("Solo (Transient)", w.get (pid::solo), 1.0f, 0.0f);
        press (w, v.master.soloN);
        check ("Solo (Tonal)", w.get (pid::solo), 2.0f, 0.0f);
        press (w, v.master.soloN);
        check ("  off", w.get (pid::solo), 0.0f, 0.0f);
        press (w, v.bypassButton);
        check1 ("Bypass", w.get (pid::bypass) > 0.5f && v.bypassButton.getToggleState());
        w.set (pid::bypass, 0.0f);
        wait (30);
        check1 ("  switched off by automation: the button follows", ! v.bypassButton.getToggleState());
        press (w, v.nextButton);
        press (w, v.nextButton);
        const int preset = w.proc.presets.getCurrentIndex();
        check1 ("the next preset twice: its first band that is on is chosen (\"" + v.presetBox.getText() + "\", band " + bandLabel (plot.getChosen()) + ")",
                preset == 2 && w.get (plot.getChosen(), "on") > 0.5f && v.strip.getBand() == plot.getChosen());
        press (w, v.prevButton);
        check ("  the one before", (float) w.proc.presets.getCurrentIndex(), 1.0f, 0.0f);
        press (w, v.undoButton);
        check1 ("  Undo and Redo", v.redoButton.isEnabled());
        press (w, v.redoButton);

        // the range of the graph follows what is in it
        showcase (w);
        w.set (pid::source, 0.0f);
        const int zoom = w.proc.uiZoom;
        check ("the graph's range with gains up to 6 dB", plot.rangeDb(), 12.0f, 0.0f);
        w.set (1, "gT", 15.0f);
        w.tick();
        check ("  15 dB", plot.rangeDb(), 18.0f, 0.0f);
        w.set (1, "gT", 24.0f);
        w.tick();
        check ("  24 dB", plot.rangeDb(), 30.0f, 0.0f);
        w.set (1, "gT", 3.0f);
        w.tick();
        check1 ("  3 dB: back, and the Full view's Zoom was not touched", plot.rangeDb() == 12.0f && w.proc.uiZoom == zoom);
    }

    //------------------------------------------------------------------------------------------------ 4) what "Full (n)" counts
    void hiddenCount()
    {
        say ("the Simple view: what the switch says about the Full one");
        Window w;
        theme()->setSimple (true);
        auto& v = w.view();
        using Set = std::vector<std::pair<String, float>>;
        auto id = [] (int b, const char* what) { return pid::band (b, what); };
        auto hint = [&] { return v.hintFor (&v.viewSwitch.full); };
        auto base = [&] { w.proc.presets.load (0); w.set (4, "on", 1.0f); w.set (4, "gT", 3.0f); w.tick(); };
        struct Case { const char* name; Set set; String text; };
        const Case counted[] = {
            { "a band's dynamics", { { id (4, "dyn"), (float) TriBoth }, { id (4, "rT"), -6.0f }, { id (4, "rN"), -6.0f } }, "Band 4: Dynamics Both, Range -6.0 dB" },
            { "dynamics of one stream", { { id (4, "dyn"), (float) TriTonal }, { id (4, "rN"), 4.0f } }, "Band 4: Dynamics Tonal, Range 4.0 dB" },
            { "a band's Pan", { { id (4, "pT"), -50.0f } }, "Band 4: Pan T L50 / Tn C" },
            { "a band for one channel", { { id (4, "pmode"), (float) AssignSide } }, "Band 4: " + String (kPanModeNames[AssignSide]) },
            { "the slope of a numbered band", { { id (4, "slope"), 3.0f } }, "Band 4: Slope 36 dB/oct" },
            { "Notch Source", { { id (4, "type"), (float) Notch }, { id (4, "nsrc"), 2.0f } }, "Band 4: Notch Source" },
            { "Global Dynamics", { { pid::gdOn, (float) TriBoth }, { pid::gd ("r", kT), -4.0f }, { pid::gd ("r", kN), -4.0f } }, "Global Dynamics Both, Range -4.0 dB" },
            { "Pan of the whole", { { pid::mpT, -20.0f } }, "Pan T L20 / Tn C" },
            { "Scale", { { pid::sclT, 80.0f }, { pid::sclN, 80.0f } }, "Scale 80" },
            { "Phase", { { pid::phase, 1.0f } }, "Phase Invert" },
            { "Delta", { { pid::delta, 1.0f } }, "Listen Delta" },
            { "EQ Bypass", { { pid::eqbyp, 1.0f } }, "EQ Bypass" },
            { "Transient Separation", { { pid::sep, 70.0f } }, "Transient Separation 70" },
            { "Transient Decay", { { pid::decay, 30.0f } }, "Transient Decay 30" },
            { "Smoothing", { { pid::smooth, 5.0f } }, "Smoothing 5" },
            { "Source Lock", { { pid::srclock, 1.0f } }, "Source Lock" },
            { "the analyzer off", { { pid::anOn, 0.0f } }, "Analyzer Off" },
            { "the analyzer's settings", { { pid::anSrc, 0.0f }, { pid::anFreeze, 1.0f } }, "Analyzer: Source" } };
        String wrong, stays;
        int right = 0;
        for (auto& c : counted)
        {
            base();
            const bool none = v.viewSwitch.full.text == "Full";
            std::vector<float> was;
            for (auto& s : c.set) { was.push_back (w.get (s.first)); w.set (s.first, s.second); }
            w.tick();
            const bool one = v.viewSwitch.full.text == "Full (1)" && hint().contains (ko (u8"설정 1개: ") + c.text);
            if (none && one) ++right;
            else wrong << "\n    " << c.name << ": \"" << v.viewSwitch.full.text << "\", " << hint();
            for (size_t i = 0; i < c.set.size(); ++i) w.set (c.set[i].first, was[i]);
            w.tick();
            if (v.viewSwitch.full.text != "Full" || hint().contains (ko (u8"바꾼 설정"))) stays << " " << c.name;
        }
        check ("settings of the Full view: counted, and named with their value" + wrong, (float) right, (float) numElementsInArray (counted), 0.0f);
        check1 ("  back at the default: gone" + stays, stays.isEmpty());

        const Case idle[] = {
            { "dynamics with no range", { { id (4, "dyn"), (float) TriBoth } }, {} },
            { "dynamics and Pan of a band that is off", { { id (3, "dyn"), (float) TriBoth }, { id (3, "rT"), -6.0f }, { id (3, "pT"), -50.0f } }, {} },
            { "dynamics of a band without gain", { { id (4, "dyn"), (float) TriBoth }, { id (4, "rT"), -6.0f }, { id (4, "type"), (float) Bandpass } }, {} },
            { "a notch source on a Peak", { { id (4, "nsrc"), 2.0f } }, {} },
            { "global dynamics with no range", { { pid::gdOn, (float) TriBoth } }, {} },
            { "Masking (changes no sound)", { { pid::maskOn, 1.0f } }, {} },
            { "what the Simple view shows itself", { { id (4, "gN"), -5.0f }, { id (4, "qT"), 3.0f }, { id (4, "type"), 3.0f }, { pid::outT, 3.0f }, { pid::source, 2.0f }, { pid::solo, 1.0f },
                                                     { pid::bypass, 1.0f }, { id (0, "on"), 1.0f }, { id (0, "slope"), 3.0f }, { id (0, "freq2"), 80.0f } }, {} } };
        String counted0;
        for (auto& c : idle)
        {
            base();
            std::vector<float> was;
            for (auto& s : c.set) { was.push_back (w.get (s.first)); w.set (s.first, s.second); }
            w.tick();
            if (v.viewSwitch.full.text != "Full") counted0 << "\n    " << c.name << ": " << hint();
            for (size_t i = 0; i < c.set.size(); ++i) w.set (c.set[i].first, was[i]);
        }
        check1 ("not counted: what has no effect now, and what is in sight" + counted0, counted0.isEmpty());
        w.proc.presets.load (0);
        w.set (pid::sclT, 50.0f); w.set (pid::eqbyp, 1.0f);
        w.tick();
        check1 ("  Scale and EQ Bypass with no band on", v.viewSwitch.full.text == "Full");
        w.set (pid::sclT, 100.0f); w.set (pid::eqbyp, 0.0f);

        // on one channel there is nothing to pan
        {
            Window mono (1);
            mono.set (4, "on", 1.0f); mono.set (4, "pT", -50.0f); mono.set (pid::mpT, -20.0f);
            mono.tick();
            check1 ("  Pan on a mono track", mono.view().viewSwitch.full.text == "Full");
        }

        // many at once: the number is all of them, the list what fits, and it says how many more there are
        w.ed().setSize (FxAudioProcessorEditor::kMinW, FxAudioProcessorEditor::kMinH);
        base();
        for (int b = 1; b <= 6; ++b) { w.set (b, "on", 1.0f); w.set (b, "gT", 2.0f); w.set (b, "pT", -50.0f); w.set (b, "slope", 3.0f); }
        w.set (pid::phase, 1.0f); w.set (pid::sclT, 80.0f); w.set (pid::sep, 70.0f); w.set (pid::delta, 1.0f);
        w.tick();
        check1 ("ten at once: \"" + v.viewSwitch.full.text + "\"", v.viewSwitch.full.text == "Full (10)");
        check1 ("  the list fits the hint bar of the smallest window and ends in how many more: " + hint(),
                textWidth (v.hintLabel.getFont(), hint()) <= (float) v.hintLabel.getWidth() && hint().contains (ko (u8"외 ")) && hint().endsWith (ko (u8"개")));
        const int fewer = hint().fromLastOccurrenceOf (ko (u8"외 "), false, false).getIntValue();
        w.ed().setSize (1900, 1000);
        w.tick();
        check1 ("  more of it in a larger window", hint().fromLastOccurrenceOf (ko (u8"외 "), false, false).getIntValue() < fewer);
        w.ed().setSize (1240, 780);
        press (w, v.viewSwitch.full);
        check1 ("in the Full view, which shows it all: no number", v.viewSwitch.full.text == "Full");
        press (w, v.viewSwitch.simple);
        check1 ("  back in Simple: there it is", v.viewSwitch.full.text == "Full (10)");

        // something else than the normal output is heard: a lit mark, one click ends it
        base();
        w.set (pid::phase, 0.0f); w.set (pid::sclT, 100.0f); w.set (pid::sep, 50.0f); w.set (pid::delta, 0.0f);
        w.tick();
        check1 ("normal output: no mark, the name is there", ! v.listenMark.isVisible() && probe::shoot (w.ed()).find ("FUTABA") != nullptr);
        struct Mode { const char* text; std::function<void()> on; std::function<bool()> isOn; };
        const Mode modes[] = {
            { "LISTEN: DELTA", [&] { w.set (pid::delta, 1.0f); }, [&] { return w.get (pid::delta) > 0.5f; } },
            { "LISTEN: TRANSIENT", [&] { w.set (pid::solo, 1.0f); }, [&] { return w.get (pid::solo) > 0.5f; } },
            { "LISTEN: TONAL", [&] { w.set (pid::solo, 2.0f); }, [&] { return w.get (pid::solo) > 0.5f; } },
            { "LISTEN: BAND 4", [&] { w.proc.soloBand.store (4); }, [&] { return w.proc.soloBand.load() >= 0; } },
            { "EQ BYPASS", [&] { w.set (pid::eqbyp, 1.0f); }, [&] { return w.get (pid::eqbyp) > 0.5f; } },
            { "TRACKING BYPASS", [&] { w.proc.setTrackingBypass (true); }, [&] { return Registry::get().isTrackingBypassed(); } } };
        String notShown;
        for (auto& m : modes)
        {
            m.on();
            wait (20);
            w.tick();
            const auto s = probe::shoot (w.ed());
            const bool shown = v.listenMark.isVisible() && s.has (m.text) && s.has (ko (u8"누르면 끕니다")) && m.isOn();
            press (w, v.listenMark);
            wait (20);
            w.tick();
            if (! shown || m.isOn() || v.listenMark.isVisible()) notShown << " " << m.text;
        }
        check1 ("Delta, Solo, band solo, EQ Bypass, Tracking Bypass: each lights a mark, a click on it ends it" + notShown, notShown.isEmpty());
        for (auto& m : modes) m.on();
        wait (20);
        w.tick();
        const auto all = v.listenMark.getShownText();
        press (w, v.listenMark);
        wait (20);
        w.tick();
        check1 ("  all of them at once: \"" + all + "\", one click ends them all", all == "TRACKING BYPASS +4" && listeningModes (w.proc).isEmpty() && ! v.listenMark.isVisible());
    }

    //------------------------------------------------------------------------------------------------ 5) what was reported of the window
    /** Opens the list of presets and picks one there. */
    void pick (Window& w, int index)
    {
        auto& box = w.view().presetBox;
        const int lit = box.getSelectedId() - 1, n = w.proc.presets.getNames().size();
        box.showPopup();
        wait (10);
        if (auto* menu = openMenu())
        {
            for (int i = lit; i != index; i = (i + 1) % n) menu->keyPressed (KeyPress (KeyPress::downKey));
            menu->keyPressed (KeyPress (KeyPress::returnKey));
        }
        wait (30);
        PopupMenu::dismissAllActiveMenus();
        w.tick();
    }
    int indexOf (Window& w, const String& preset) { w.proc.presets.refresh(); return w.proc.presets.getNames().indexOf (preset); }
    static int coloured (Window& w, Component& c, Rectangle<int> area, Colour a, Colour b)      // pixels
    {
        const auto img = w.ed().createComponentSnapshot (w.ed().getLocalArea (&c, area), true, 1.0f, SoftwareImageType());
        int n = 0;
        for (int y = 0; y < img.getHeight(); ++y)
            for (int x = 0; x < img.getWidth(); ++x)
                for (auto want : { a, b })
                {
                    const auto got = img.getPixelAt (x, y);
                    n += std::abs (got.getRed() - want.getRed()) + std::abs (got.getGreen() - want.getGreen()) + std::abs (got.getBlue() - want.getBlue()) <= 6 ? 1 : 0;
                }
        return n;
    }

    void findings()
    {
        say ("what was reported of the window:");
        {
            Window w;
            auto& plot = w.plot();
            auto none = [&] { w.proc.presets.load (0); w.set (pid::source, 0.0f); w.set (pid::sclT, 100.0f); w.set (pid::sclN, 100.0f); };
            auto both = [&] (int b, const char* t, const char* n, float v) { w.set (b, t, v); w.set (b, n, v); };
            auto peak = [&] (int b, float hz, float db) { w.set (b, "on", 1.0f); w.set (b, "type", (float) Peak); w.set (b, "freq", hz); both (b, "gT", "gN", db); };
            struct Case { const char* name; std::function<void()> set; bool below; };
            const Case cases[] = {
                { "+10 dB with Scale at 200 %", [&] { peak (2, 1000.0f, 10.0f); w.set (pid::sclT, 200.0f); w.set (pid::sclN, 200.0f); }, false },
                { "-10 dB with Scale at 200 %", [&] { peak (2, 1000.0f, -10.0f); w.set (pid::sclT, 200.0f); w.set (pid::sclN, 200.0f); }, true },
                { "+30 dB with Scale at 200 %", [&] { peak (2, 1000.0f, 30.0f); w.set (pid::sclT, 200.0f); w.set (pid::sclN, 200.0f); }, false },
                { "two bands of +10 dB on one frequency", [&] { peak (2, 1000.0f, 10.0f); peak (3, 1000.0f, 10.0f); }, false },
                { "HP, 12 dB/oct, Q 10", [&] { w.set (0, "on", 1.0f); w.set (0, "slope", 1.0f); both (0, "freq", "freq2", 100.0f); both (0, "qT", "qN", 10.0f); }, false } };
            for (const bool simple : { true, false })
            {
                theme()->setSimple (simple);
                for (auto& c : cases)
                {
                    if (! simple && String (c.name).startsWith ("+30"))
                        continue;                          // (the Full view's largest range is 30 dB)
                    none();
                    c.set();
                    if (! simple) { w.proc.uiZoom = 0; w.tick(); w.view().zoomButton.onClick(); }
                    w.tick(); w.tick();
                    float top = 0.0f;
                    for (int s = 0; s < 2; ++s)
                        for (float hz = 20.5f; hz < 19900.0f; hz *= 1.005f) top = jmax (top, (c.below ? -1.0f : 1.0f) * plot.testCurveDb (s, hz));
                    check1 ((simple ? "F5 " : "F5 Full, Zoom: ") + String (c.name) + ": the curve (" + String (top, 1) + " dB) is inside the graph (" + String (plot.rangeDb(), 0) + " dB)", top <= plot.rangeDb());
                }
            }
            theme()->setSimple (true);
            none();
            w.set (0, "on", 1.0f); w.set (0, "slope", 4.0f); both (0, "freq", "freq2", 300.0f);
            w.tick(); w.tick();
            check ("  a low cut going down to nothing is no reason for a larger range", plot.rangeDb(), 12.0f, 0.0f);
        }
        {
            const auto dir = PresetManager::getUserDirectory();
            dir.createDirectory();
            dir.getChildFile ("Zz Broken.xml").replaceWithText ("<nothing");
            const auto stray = testRoot.getChildFile ("stray.xml");
            stray.replaceWithText ("no preset");
            Window w;
            theme()->setSimple (true);
            auto& v = w.view();
            w.proc.presets.load (2);
            w.tick();
            const auto name = v.presetBox.getText();
            const auto was = w.values();
            pick (w, indexOf (w, "Zz Broken"));
            check1 ("F8 a preset that cannot be read, picked from the list: the box says what is loaded (\"" + v.presetBox.getText() + "\"), the bar that it was not", v.presetBox.getText() == name
                        && w.values() == was && v.hintLabel.getText().contains (ko (u8"못했습니다")));
            v.hintLabel.setText ({});
            v.fileChosen (4, stray);
            w.tick();
            check1 ("  a file that is no preset, Load: \"" + v.hintLabel.getText() + "\"", v.presetBox.getText() == name && v.hintLabel.getText().contains (ko (u8"못했습니다")));
            v.hintLabel.setText ({});
            v.fileChosen (5, stray);
            w.tick();
            check1 ("  ... Import", v.presetBox.getText() == name && v.hintLabel.getText().contains (ko (u8"못했습니다")));
            v.hintLabel.setText ({});
            v.fileChosen (3, dir.getChildFile ("Zz Broken.xml").getChildFile ("no folder").getChildFile ("x.xml"));
            w.tick();
            check1 ("  ... a file that cannot be written", v.hintLabel.getText().contains (ko (u8"못했습니다")));
            dir.getChildFile ("Zz Broken.xml").deleteFile();
        }
        {
            Window w;
            theme()->setSimple (false);
            auto& side = w.view().bands.getColumn (2).panMode;
            w.set (2, "on", 1.0f);
            w.tick();
            side.setIndex (AssignSide);
            w.tick();
            check ("F9 a band given to Side here: the curves of Side come forward", (float) w.proc.uiCurveGroup, 2.0f, 0.0f);
            w.proc.uiCurveGroup = 5;
            press (w, w.view().bButton);
            press (w, w.view().aButton);
            check ("  A/B leaves View All as it is", (float) w.proc.uiCurveGroup, 5.0f, 0.0f);
            MemoryBlock session;
            w.proc.getStateInformation (session);
            w.proc.presets.load (0);
            w.tick();
            w.proc.setStateInformation (session.getData(), (int) session.getSize());
            w.tick();
            check ("  so does a session loaded into the open window", (float) w.proc.uiCurveGroup, 5.0f, 0.0f);
            w.set (2, "pmode", (float) AssignLeft);
            w.tick();
            check ("  and automation", (float) w.proc.uiCurveGroup, 5.0f, 0.0f);
        }
        {
            Window w;
            theme()->setSimple (false);
            w.proc.uiDynOpen = 1 << 3;
            w.set (3, "on", 1.0f); w.set (3, "type", (float) Peak); w.set (3, "freq", 200.0f); w.set (3, "dyn", (float) TriBoth);
            w.set (3, "rT", -24.0f); w.set (3, "rN", -24.0f); w.set (3, "thT", -80.0f); w.set (3, "thN", -80.0f);
            w.play (signal, 0.6);
            auto& col = w.view().bands.getColumn (3);
            auto lit = [&] { return coloured (w, col, col.getDynMeterArea(), pal().rmsBar[0], pal().rmsBar[1]); };
            const int working = lit();
            w.set (3, "on", 0.0f);
            w.play (signal, 0.3);
            const int off = lit();
            w.set (3, "on", 1.0f);
            w.play (signal, 0.3);
            w.set (pid::eqbyp, 1.0f);
            w.play (signal, 0.3);
            check1 ("F10 GAIN CHANGE of a band that is off, or behind EQ Bypass, is empty (" + String (working) + " pixels at work, " + String (off) + " off, " + String (lit()) + " bypassed)",
                    working > 50 && off == 0 && lit() == 0);
        }
        {
            Window w;
            theme()->setSimple (true);
            w.proc.presets.load (3);
            w.tick();
            const auto of = w.values();
            w.view().bands.resetAll();
            w.tick();
            const bool changed = w.values() != of;
            pick (w, 3);
            check1 ("F11 the preset whose name is shown, picked again after changes: loaded again", changed && w.values() == of);
        }
        {
            Window a, b;
            a.view().fileChosen (3, PresetManager::getUserDirectory().getChildFile ("Zz Fresh.xml"));
            b.view().presetBox.showPopup();
            wait (10);
            auto* menu = openMenu();
            const bool there = menu != nullptr && probe::shoot (*menu).has ("Zz Fresh");
            PopupMenu::dismissAllActiveMenus();
            wait (20);
            check1 ("F12 a preset saved in one window is in the other's list", there);
            PresetManager::getUserDirectory().getChildFile ("Zz Fresh.xml").deleteFile();
        }
        {
            Window a, b;
            b.proc.presets.load (b.proc.presets.getNames().size() - 1);
            b.tick();
            a.view().fileChosen (3, PresetManager::getUserDirectory().getChildFile ("Zz Fresh.xml"));
            press (b, b.view().nextButton);
            check1 ("  and the arrow in the other window comes to it, without its list having been opened (\"" + b.proc.presets.getCurrentName() + "\")",
                    b.proc.presets.getCurrentName() == "Zz Fresh");
            PresetManager::getUserDirectory().getChildFile ("Zz Fresh.xml").deleteFile();
        }
        {
            Window w;
            theme()->setSimple (false);
            showcase (w);
            w.proc.soloBandSrc.store (TriTonal);
            w.proc.soloBand.store (2);
            const auto h = w.plot().handlePos (4, kT);
            const int mods = ModifierKeys::leftButtonModifier | ModifierKeys::commandModifier | ModifierKeys::altModifier;
            w.plot().mouseDown (at (w.plot(), h, h, 1, false, mods));
            const int during = w.proc.soloBand.load();
            w.plot().mouseUp (at (w.plot(), h, h, 1, false, mods));
            check1 ("F13 [S] on band 2, then band 4 heard with Ctrl+Alt: band 2 afterwards (band " + String (w.proc.soloBand.load()) + ")",
                    during == 4 && w.proc.soloBand.load() == 2 && w.proc.soloBandSrc.load() == TriTonal);
            w.proc.soloBand.store (-1);
        }
        {
            Window w;
            theme()->setSimple (false);
            auto& bands = w.view().bands;
            auto& col = bands.getColumn (2);
            const int usual = col.typeButton->getWidth();
            const bool there = col.popoutButton.isVisible();
            press (w, bands.panButton);
            const bool gone = ! col.popoutButton.isVisible() && col.typeButton->getWidth() > usual;
            press (w, bands.eqButton);
            press (w, bands.collapseButton);
            const bool goneToo = ! col.popoutButton.isVisible() && col.typeButton->getWidth() > usual;
            press (w, bands.collapseButton);
            check1 ("F14 the button for the details is there where it opens them, and nowhere else", there && gone && goneToo && col.popoutButton.isVisible() && col.typeButton->getWidth() == usual);
        }
        {
            Window w, other;
            theme()->setSimple (false);
            const String longName ("Drums / Overheads Left+Right (parallel)");
            other.proc.setInstanceName (longName);
            w.ed().setSize (FxAudioProcessorEditor::kMinW, FxAudioProcessorEditor::kMinH);
            w.set (pid::maskOn, 1.0f);
            w.tick();
            w.plot().referenceMenuChosen (3 + other.proc.getSlotIndex());
            w.tick();
            auto& b = w.plot().getMaskRefButton();
            const auto cut = static_cast<TextButton&> (b).getButtonText();
            check1 ("F15 the name of a reference that is too long ends in ... (\"" + cut + "\"), the hint has all of it",
                    cut.endsWith (String::fromUTF8 (u8"\u2026")) && longName.startsWith (cut.dropLastCharacters (1)) && cut.length() > 8
                        && textWidth (w.view().getLookAndFeel().getTextButtonFont (static_cast<TextButton&> (b), b.getHeight()), cut) <= (float) b.getWidth() - 6.0f
                        && w.view().hintFor (&b).contains (longName));
        }
        {
            Window w;
            String over;
            for (const bool simple : { true, false })
                for (const float scale : { 0.75f, 1.0f, 2.0f })
                {
                    theme()->setSimple (simple);
                    theme()->setScale (scale);
                    w.ed().setSize (roundToInt (FxAudioProcessorEditor::kMinW * scale), roundToInt (FxAudioProcessorEditor::kMinH * scale));
                    w.tick();
                    auto& last = simple ? w.view().versionLabel : w.view().latencyLabel;
                    const int end = w.ed().getLocalArea (&last, last.getLocalBounds()).getRight();
                    for (auto* c : w.ed().getChildren())
                        if (auto* grip = dynamic_cast<ResizableCornerComponent*> (c))
                            if (end > grip->getX()) over << (simple ? " Simple" : " Full") << " " << String (scale) << " by " << String (end - grip->getX());
                }
            theme()->setScale (1.0f);
            check1 ("F16 the corner that resizes the window lies on no text" + over, over.isEmpty());
        }
        {
            Window w;
            theme()->setSimple (false);
            w.proc.setRateAndBufferSizeDetails (384000.0, 512);
            w.proc.prepareToPlay (384000.0, 512);
            w.set (pid::anRes, 3.0f);
            w.set (pid::maskOn, 1.0f);
            w.tick();
            AudioBuffer<float> buf (2, 512);
            MidiBuffer midi;
            for (int k = 0; k < 4; ++k) { buf.clear(); w.proc.processBlock (buf, midi); }
            w.tick();
            check1 ("S2 at 384 kHz the spectrum reads no more than its memory holds (2^" + String (w.plot().testFftOrder()) + ")", w.plot().testFftOrder() <= AnalysisRing::kMaxOrder);
            w.set (pid::maskOn, 0.0f);
        }
        {
            // a window larger than the screen (D5)
            using Editor = FxAudioProcessorEditor;
            struct Case { Rectangle<int> area; int w, h; float scale; Editor::Fit want; };
            const Case cases[] = { { { 0, 0, 1920, 960 }, 1240, 780, 1.0f, { 1240, 780, 1.0f } },         // it fits: as it is
                                   { { 0, 0, 1920, 960 }, 1240, 780, 1.25f, { 1240, 768, 1.25f } },       // the size gives way
                                   { { 0, 0, 1920, 960 }, 2600, 1700, 1.0f, { 1920, 960, 1.0f } },
                                   { { 0, 0, 1920, 960 }, 1240, 780, 2.0f, { 1240, 700, 960.0f / 700.0f } },      // then the scale
                                   { { 0, 0, 1366, 648 }, 1240, 780, 1.0f, { 1240, 700, 648.0f / 700.0f } },
                                   { { 0, 0, 1024, 688 }, 1240, 780, 1.0f, { 1120, 752, 1024.0f / 1120.0f } },
                                   { {}, 2600, 1700, 2.0f, { 2600, 1700, 2.0f } } };
            String wrong;
            for (auto& x : cases)
            {
                const auto f = Editor::fitInto (x.area, x.w, x.h, x.scale);
                if (std::abs (f.w - x.want.w) > 1 || std::abs (f.h - x.want.h) > 1 || std::abs (f.scale - x.want.scale) > 0.001f)
                    wrong << " [" << x.area.toString() << ": " << f.w << " x " << f.h << " at " << String (f.scale, 3) << "]";
            }
            check1 ("D5 what does not fit the screen: first the size gives way, then the scale" + wrong, wrong.isEmpty());

            const auto usual = Editor::screenForTesting();
            const auto file = testRoot.getChildFile ("screen.settings"), before = ThemeManager::getSettingsFile();
            ThemeManager::setSettingsFileForTesting (file);
            auto p = std::make_unique<FxAudioProcessor>();
            p->setPlayConfigDetails (2, 2, 48000.0, 512);
            p->uiWidth = 1500; p->uiHeight = 900;
            Editor::screenForTesting() = { 0, 0, 1366, 728 };
            {
                std::unique_ptr<AudioProcessorEditor> ed (p->createEditor());
                theme()->setScale (2.0f);
                const bool small = ed->getWidth() <= 1366 && ed->getHeight() <= 648 && ed->getHeight() > 600;
                check1 ("  a small screen: " + String (ed->getWidth()) + " x " + String (ed->getHeight()) + ", the stored size and the picked scale stay",
                        small && p->uiWidth == 1500 && p->uiHeight == 900 && std::abs (theme()->getScale() - 2.0f) < 0.001f);
            }
            Editor::screenForTesting() = { 0, 0, 5000, 5000 };
            {
                std::unique_ptr<AudioProcessorEditor> ed (p->createEditor());
                check1 ("  on a large one they count again: " + String (ed->getWidth()) + " x " + String (ed->getHeight()), ed->getWidth() == 3000 && ed->getHeight() == 1800);
                theme()->setScale (1.0f);
            }
            Editor::screenForTesting() = { 0, 0, 1366, 728 };
            {
                std::unique_ptr<AudioProcessorEditor> ed (p->createEditor());
                ed->setSize (1200, 640);
                check1 ("  resized there by hand: that is the size from now on", p->uiWidth < 1500 && p->uiHeight < 900);
            }
            Editor::screenForTesting() = usual;
            ThemeManager::setSettingsFileForTesting (before);
            file.deleteFile();
        }
        theme()->setSimple (true);
    }

    //------------------------------------------------------------------------------------------------ 6) habits every window of the family has
    template <typename Type> static void collect (Component& c, std::vector<Type*>& found)
    {
        for (auto* k : c.getChildren())
            if (k->isVisible())
            {
                if (auto* f = dynamic_cast<Type*> (k)) found.push_back (f);
                collect (*k, found);
            }
    }
    static MouseWheelDetails turn (float notches, bool smooth = false)
    {
        MouseWheelDetails d {};
        d.deltaY = 0.5f * 120.0f / 256.0f * notches;
        d.isSmooth = smooth;
        return d;
    }
    /** What a stretch of audio with these peaks looks like to the window. */
    static void arrives (Window& w, float peakT, float peakN)
    {
        w.proc.engine.peak[kT].store (peakT);
        w.proc.engine.peak[kN].store (peakN);
        w.proc.blockCount.fetch_add (1);
    }

    void habits()
    {
        say ("habits every window of the family has:");
        const Point<float> p0 (6.0f, 6.0f);
        for (const bool simple : { true, false })
        {
            Window w;
            theme()->setSimple (simple);
            const String view (simple ? "Simple: " : "Full: ");
            for (int b = 0; b < kNumBands; ++b) w.set (b, "on", 1.0f);
            for (int b = 1; b <= 6; ++b) { w.set (b, "type", (float) Peak); w.set (b, "dyn", (float) TriBoth); }
            w.set (pid::gdOn, (float) TriBoth);
            w.proc.uiDynOpen = 0x7e;
            w.proc.uiGdOpen = true;
            w.set (pid::maskOn, 1.0f);
            w.view().bands.refresh();
            w.tick();
            if (! simple) w.ed().setSize (1400, 1000);
            w.tick();

            // ---- the wheel
            std::vector<ValueField*> fields;
            collect (w.view(), fields);
            String apart, early, stuck, coarse, held, other;
            int looked = 0;
            for (auto* f : fields)
            {
                auto* p = f->getParameter();
                if (! f->isEnabled())
                    continue;
                ++looked;
                const auto name = " " + p->getName (40);
                auto wheel = [&] (float notches, int times, int mods = 0) { for (int i = 0; i < times; ++i) f->mouseWheelMove (at (*f, p0, p0, 0, false, mods), turn (notches, std::abs (notches) < 1.0f)); };
                for (const float from : { p->getDefaultValue(), 0.4f })
                {
                    auto back = [&] { p->setValueNotifyingHost (from); wait (1); f->mouseWheelMove (at (*f, p0, p0, 0, false, 0), turn (-1.0f)); p->setValueNotifyingHost (from); };
                    back();
                    const float v0 = p->getValue();
                    wheel (1.0f, 1);
                    const float one = p->getValue();
                    wheel (1.0f, 9);
                    const float ten = p->getValue();
                    back();
                    wheel (0.05f, 4);
                    if (std::abs (p->getValue() - v0) > 1.0f / 119.0f) early << name;           // a fifth of a notch
                    wheel (0.05f, 16);
                    if (std::abs (p->getValue() - one) > 1.0e-4f) apart << name;
                    wheel (0.05f, 180);
                    if (std::abs (p->getValue() - ten) > 1.0e-4f) stuck << name;
                }
                p->setValueNotifyingHost (0.4f);
                const float v0 = p->getValue();
                auto moved = [&] (int mods) { p->setValueNotifyingHost (0.4f); if (auto* other = f->getPartner()) other->setValueNotifyingHost (0.4f); drag (w, *f, p0, p0.translated (0.0f, -66.0f), ModifierKeys::leftButtonModifier | mods); return std::abs (p->getValue() - v0); };
                const float plain = moved (0), shift = moved (ModifierKeys::shiftModifier), ctrl = moved (ModifierKeys::commandModifier);
                if (plain < 0.2f || shift > plain * 0.3f || std::abs (shift - ctrl) > 1.0e-4f || shift < 0.01f) coarse << name;
                p->setValueNotifyingHost (0.4f);
                f->mouseDown (at (*f, p0, p0, 1, false));
                wheel (1.0f, 3, ModifierKeys::leftButtonModifier);
                f->mouseUp (at (*f, p0, p0, 1, false));
                wheel (1.0f, 3, ModifierKeys::rightButtonModifier);
                if (std::abs (p->getValue() - v0) > 1.0e-6f) held << name;
                for (const int button : { ModifierKeys::rightButtonModifier, ModifierKeys::middleButtonModifier })
                {
                    drag (w, *f, p0, p0.translated (0.0f, -40.0f), button);
                    f->mouseDoubleClick (at (*f, p0, p0, 2, false, button));
                    drag (w, *f, p0, p0, button | ModifierKeys::altModifier);
                    if (std::abs (p->getValue() - v0) > 1.0e-6f || f->isEditing()) other << name;
                    ValueField::clickedOn (nullptr);
                }
            }
            say ("    (" + view + String (looked) + " number boxes)");
            check1 (view + "small wheel messages add up to a notch" + apart, looked > 4 && apart.isEmpty());
            check1 ("  a fifth of a notch does not run away" + early, early.isEmpty());
            check1 ("  two hundred of them are ten notches: no box stands still" + stuck, stuck.isEmpty());
            check1 (view + "Shift moves a number as finely as Ctrl" + coarse, coarse.isEmpty());
            check1 (view + "the wheel does nothing while a mouse button is down" + held, held.isEmpty());
            check1 (view + "the right and the middle button change no number" + other, other.isEmpty());

            // ---- the other buttons on everything that can be pressed
            std::vector<Button*> buttons;
            collect (w.view(), buttons);
            std::vector<PairField*> pairs;
            collect (w.view(), pairs);
            w.set (2, "gN", -3.0f);
            w.tick();
            const auto values = w.values();
            // Straight to the button, without the drag of click(): as soon as it is dragged JUCE asks where the real mouse is,
            // which off screen is nowhere, and lets the button go. The left one first: it has to press, or nothing is shown here.
            auto pressWith = [&] (Component& b, int mods)
            {
                const auto c = b.getLocalBounds().getCentre().toFloat();
                b.mouseDown (at (b, c, c, 1, false, mods));
                b.mouseUp (at (b, c, c, 1, false, mods));
                wait (15);
            };
            pressWith (w.view().master.soloT, ModifierKeys::leftButtonModifier);
            const bool leftDoes = w.values() != values;
            pressWith (w.view().master.soloT, ModifierKeys::leftButtonModifier);
            check1 (view + "the left button presses a button, and once more lets it go", leftDoes && w.values() == values);
            String changed;
            int pressed = 0;
            for (const int button : { ModifierKeys::rightButtonModifier, ModifierKeys::middleButtonModifier })
            {
                for (auto* b : buttons)
                {
                    if (! b->isEnabled() || b->getWidth() == 0)
                        continue;
                    const int panel = w.proc.uiPanel, zoom = w.proc.uiZoom, slot = w.proc.getActiveSlot(), chosen = w.plot().getChosen(), preset = w.proc.presets.getCurrentIndex(), open = w.proc.uiDynOpen;
                    pressWith (*b, button);
                    if (w.values() != values || openMenu() != nullptr || panel != w.proc.uiPanel || zoom != w.proc.uiZoom || slot != w.proc.getActiveSlot() || chosen != w.plot().getChosen()
                        || preset != w.proc.presets.getCurrentIndex() || open != w.proc.uiDynOpen || theme()->isSimple() != simple)
                    {
                        changed << " " << (b->getButtonText().isNotEmpty() ? b->getButtonText() : b->getName());
                        PopupMenu::dismissAllActiveMenus();
                        theme()->setSimple (simple);
                    }
                    ++pressed;
                }
                for (auto* pf : pairs)
                {
                    const auto g = pf->getGripBounds().getCentre().toFloat();
                    drag (w, *pf, g, g.translated (0.0f, -40.0f), button);
                    pf->mouseDoubleClick (at (*pf, g, g, 2, false, button));
                    if (w.values() != values) changed << " grip:" << pf->t.getParameter()->getName (40);
                    pressed++;
                }
            }
            check1 (view + "the right and the middle button press nothing (of " + String (pressed) + "):" + changed, pressed > 20 && changed.isEmpty());
        }
        {
            Window w;
            theme()->setSimple (false);
            showcase (w);
            auto& plot = w.plot();
            const auto empty = Point<float> (plot.xForFreq (900.0f), plot.yForGain (10.0f));
            const auto values = w.values();
            for (auto a : { empty, plot.handlePos (4, kT), plot.handlePos (2, kT) })
            {
                drag (w, plot, a, a.translated (30.0f, -30.0f), ModifierKeys::middleButtonModifier);
                drag (w, plot, a, a, ModifierKeys::middleButtonModifier | ModifierKeys::altModifier);
                plot.mouseDoubleClick (at (plot, a, a, 2, false, ModifierKeys::middleButtonModifier));
                plot.mouseDoubleClick (at (plot, a, a, 2, false, ModifierKeys::rightButtonModifier));
                plot.mouseWheelMove (at (plot, a, a, 0, false, ModifierKeys::leftButtonModifier), turn (1.0f));
            }
            check1 ("the graph: the middle button moves, makes and joins nothing, the wheel nothing while a button is down", w.values() == values);
            const auto h = plot.handlePos (4, kT);
            const float q = w.get (4, "qT");
            for (int i = 0; i < 40; ++i) plot.mouseWheelMove (at (plot, h, h, 0, false, 0), turn (0.025f, true));
            check ("  its wheel in small messages: Q x 1.15 a notch", w.get (4, "qT") / q, 1.15f, 0.01f);
            w.set (4, "dyn", (float) TriBoth); w.set (4, "rT", -6.0f); w.set (4, "rN", 3.0f);
            w.tick();
            auto far = [&] (int mods)
            {
                w.set (4, "rT", -6.0f);
                w.tick();
                const auto r = plot.rangeHandlePos (4, kT);
                drag (w, plot, r, r.translated (0.0f, 50.0f), ModifierKeys::leftButtonModifier | mods);
                return std::abs (w.get (4, "rT") + 6.0f);
            };
            const float plain = far (0), ctrl = far (ModifierKeys::commandModifier), shift = far (ModifierKeys::shiftModifier);
            check1 ("  a Range handle with Ctrl and with Shift: a fifth of the way (" + String (plain, 2) + ", " + String (ctrl, 2) + ", " + String (shift, 2) + " dB)",
                    plain > 1.0f && ctrl < plain * 0.3f && std::abs (ctrl - shift) < 0.02f && shift > 0.1f);
        }

        // ---- a pause ends a run of wheel steps
        {
            Window w;
            theme()->setSimple (true);
            showcase (w);
            auto& f = w.strip().streams->t;
            auto& plot = w.plot();
            const auto h = plot.handlePos (4, kT);
            struct Wheel { const char* name; std::function<void()> step; String id; };
            const Wheel wheels[] = { { "a number", [&] { f.mouseWheelMove (at (f, p0, p0, 0, false, 0), turn (1.0f)); }, pid::band (2, "gT") },
                                     { "the Q in the graph", [&] { plot.mouseWheelMove (at (plot, h, h, 0, false, 0), turn (1.0f)); }, pid::band (4, "qT") } };
            for (auto& x : wheels)
            {
                const float v0 = w.get (x.id);
                x.step(); x.step();
                const float v1 = w.get (x.id);
                wait (800);
                x.step(); x.step();
                w.proc.undo();
                const float back = w.get (x.id);
                w.proc.undo();
                check1 (String ("the wheel on ") + x.name + ": a pause of 0.8 s begins a new Undo step", v1 > v0 && std::abs (back - v1) < 1.0e-4f && std::abs (w.get (x.id) - v0) < 1.0e-4f);
            }
        }

        // ---- the meters
        {
            Window w;
            theme()->setSimple (true);
            auto shown = [&]
            {
                const auto s = probe::shoot (w.view().master);
                String numbers;
                for (auto& t : s.texts) if (t.box.getBottom() < (float) w.view().master.getClipArea (kT).getBottom()) numbers << t.text.trim() << " ";
                return numbers;
            };
            String first, second, third;
            bool heldUp = true;
            for (int attempt = 0; attempt < 4 && heldUp; ++attempt)       // (again when the machine itself stood still in between: then it was not this)
            {
                const double t0 = Time::getMillisecondCounterHiRes();
                auto since = [t0] { return Time::getMillisecondCounterHiRes() - t0; };
                auto run = [&] (double until) { while (since() < until) { arrives (w, 0.01f, 0.01f); wait (25); w.view().runTimerNow(); } };
                arrives (w, 0.5f, 0.5f); w.view().runTimerNow();
                run (1000.0);
                arrives (w, 0.25f, 0.25f); w.view().runTimerNow();
                const double at1 = since();
                first = shown();
                run (at1 + 700.0);
                const double at2 = since();
                second = shown();
                run (at1 + 1900.0);
                third = shown();
                heldUp = at1 > 1400.0 || at2 > at1 + 1400.0;
            }
            check1 ("the peak numbers: the highest of the last 1.5 s (-6 dB at 0 s, -12 dB at 1 s; at 1 s \"" + first + "\", at 1.7 s \"" + second + "\", at 2.9 s \"" + third + "\")",
                    first.contains ("-6.0") && second.contains ("-12.0") && ! third.contains ("-12.0") && third.contains ("-40"));
        }
        {
            Window w;
            theme()->setSimple (false);
            for (const double gap : { 380.0, 750.0 })
            {
                float lowest = 0.0f;
                bool live = true, heldUp = true;
                for (int attempt = 0; attempt < 4 && heldUp; ++attempt)   // (again when the machine itself stood still: the gap was a longer one then)
                {
                    lowest = 0.0f;
                    live = true;
                    heldUp = false;
                    for (int burst = 0; burst < 5; ++burst)
                    {
                        arrives (w, 0.5f, 0.5f);
                        w.view().runTimerNow();
                        const double t0 = Time::getMillisecondCounterHiRes();
                        while (Time::getMillisecondCounterHiRes() - t0 < gap)
                        {
                            wait (30);
                            w.view().runTimerNow();
                            if (burst >= 2) { lowest = jmin (lowest, w.view().master.testPeak (kT)); live = live && w.proc.displayLive; }
                        }
                        heldUp = heldUp || Time::getMillisecondCounterHiRes() - t0 > 1.3 * gap;
                    }
                }
                check1 ("audio in bursts " + String (gap, 0) + " ms apart: the displays stay up between them (lowest " + String (lowest, 1) + " dB, of -6.0)", live && lowest > -6.5f);
            }
            const double t0 = Time::getMillisecondCounterHiRes();
            while (Time::getMillisecondCounterHiRes() - t0 < 2500.0) { wait (30); w.view().runTimerNow(); }
            check1 ("  and fall when nothing more comes (" + String (w.view().master.testPeak (kT), 1) + " dB)", ! w.proc.displayLive && w.view().master.testPeak (kT) < -20.0f);
        }
        {
            // the lamps: also when it is the two streams together that go over, or the input behind Bypass
            for (const bool bypassed : { false, true })
            {
                Window w;
                auto& m = w.view().master;
                theme()->setSimple (true);
                w.set (pid::bypass, bypassed ? 1.0f : 0.0f);
                if (bypassed) { w.set (pid::outT, -30.0f); w.set (pid::outN, -30.0f); }
                auto play = [&] (float level)
                {
                    AudioBuffer<float> buf (2, 512);
                    MidiBuffer midi;
                    float most = 0.0f;
                    double ph = 0.0;
                    for (int k = 0; k < 90; ++k)
                    {
                        for (int i = 0; i < 512; ++i, ph += MathConstants<double>::twoPi * 997.0 / 48000.0)
                            for (int c = 0; c < 2; ++c) buf.setSample (c, i, level * (float) std::sin (ph));
                        w.proc.processBlock (buf, midi);
                        most = jmax (most, buf.getMagnitude (0, 512));
                    }
                    w.tick();
                    return most;
                };
                const float quiet = play (0.97f);
                const bool dark = ! m.testClip (kT) && ! m.testClip (kN);
                const float loud = play (1.0001f);
                check1 (String (bypassed ? "in Bypass" : "at work") + ": the lamps are dark below 0 dBFS (" + String (quiet, 3) + ") and lit when the output reaches it (" + String (loud, 4) + ")",
                        dark && loud >= 1.0f && m.testClip (kT) && m.testClip (kN));
                m.mouseDown (at (m, m.getClipArea (kT).getCentre().toFloat(), {}, 1, false, ModifierKeys::rightButtonModifier));
                const bool still = m.testClip (kT);
                m.mouseDown (at (m, m.getClipArea (kT).getCentre().toFloat(), {}, 1, false));
                check1 ("  a click puts them out, the right button does not", still && ! m.testClip (kT));
            }
        }

        // ---- the settings file
        {
            const auto file = testRoot.getChildFile ("habits.settings");
            const auto usual = ThemeManager::getSettingsFile();
            ThemeManager::setSettingsFileForTesting (file);
            {
                Window w;
                theme()->setTheme (ThemeId::Dark);
                theme()->setScale (1.25f);
                theme()->setSimple (false);
                file.replaceWithText ("<PROPERTIES><VALUE name=\"th");              // somebody else is writing it
                theme()->setSimple (true);
                check1 ("a settings file that could not be read for once: nothing changes on the screen", currentTheme() == ThemeId::Dark && std::abs (theme()->getScale() - 1.25f) < 0.001f);
            }
            {
                Window w;
                check1 ("  and the next choice does not lose the others", theme()->isSimple() && currentTheme() == ThemeId::Dark && std::abs (theme()->getScale() - 1.25f) < 0.001f);
            }
            for (const auto* text : { "nan", "inf", "-1", "nonsense", "1e30" })
            {
                file.replaceWithText ("<PROPERTIES><VALUE name=\"scale\" val=\"" + String (text) + "\"/></PROPERTIES>");
                Window w;
                check1 ("  a scale of \"" + String (text) + "\" in it: " + String (theme()->getScale(), 2) + ", " + String (w.ed().getWidth()) + " x " + String (w.ed().getHeight()),
                        std::isfinite (theme()->getScale()) && theme()->getScale() >= 0.75f && theme()->getScale() <= 2.0f && w.ed().getWidth() >= 800 && w.ed().getWidth() <= 2 * 1240);
            }
            ThemeManager::setSettingsFileForTesting (usual);
            file.deleteFile();
        }

        // ---- Copy
        {
            Window w;
            theme()->setTheme (ThemeId::Sakura);
            theme()->setScale (1.0f);
            theme()->setSimple (false);
            auto& v = w.view();
            v.bButton.onClick();                      // (into a slot that was never used nothing is copied that Undo could take back)
            w.set (2, "on", 1.0f);
            v.aButton.onClick();
            w.tick();
            const bool before = v.undoButton.isEnabled();
            v.copyButton.onClick();
            check1 ("Copy: its hint names Undo, and the Undo button is lit at once", ! before && v.undoButton.isEnabled() && v.hintFor (&v.copyButton).contains ("Undo"));
            v.undoButton.onClick();
            check1 ("  Undo: Redo is lit at once", ! v.undoButton.isEnabled() && v.redoButton.isEnabled());
        }

        // ---- hints
        for (const bool simple : { true, false })
        {
            Window w;
            theme()->setSimple (simple);
            w.proc.uiDynOpen = 1 << 3;
            w.proc.uiGdOpen = true;
            w.set (pid::maskOn, 1.0f);
            w.play (signal, 0.3);
            auto& v = w.view();
            const auto usual = v.hintFor (nullptr);
            StringArray none;
            int seen = 0;
            auto look = [&] (const String& what, Point<int> place)
            {
                auto* under = v.getComponentAt (place);
                ++seen;
                if (under == &v || under == nullptr || v.hintFor (under) == usual || v.hintFor (under).isEmpty()) none.addIfNotAlreadyThere (what.trim());
            };
            auto s = probe::shoot (v);
            for (auto& t : s.texts)
            {
                const auto place = t.box.getCentre().toInt();
                if (! v.plot.getBounds().contains (place) && ! v.hintLabel.getBounds().contains (place) && t.text.trim() != "FUTABA") look (t.text, place);
            }
            std::vector<Button*> buttons;
            collect (v, buttons);
            for (auto* b : buttons) look (b->getName(), v.getLocalArea (b, b->getLocalBounds()).getCentre());
            for (int k = 0; k < 2; ++k)
            {
                const auto place = v.master.getPosition();
                look ("lamp", v.master.getClipArea (k).getCentre() + place);
                look ("meter", Point<int> (v.master.getClipArea (k).getCentreX(), v.master.getMeterArea().getCentreY()) + place);
            }
            if (! simple)
                for (auto* c : v.plot.getMaskStrip().getChildren())
                    if (c->isVisible()) look ("mask strip " + String (c->getParentComponent()->getIndexOfChildComponent (c)), v.getLocalArea (c, c->getLocalBounds()).getCentre());
            check1 (String (simple ? "Simple" : "Full") + ": every control, caption, lamp and meter says what it is (" + String (seen) + "). Without a hint: " + none.joinIntoString (", "), seen > 20 && none.isEmpty());
        }
        theme()->setSimple (true);
    }

    //------------------------------------------------------------------------------------------------ 5) the numbers
    static bool isKorean (const String& s)
    {
        for (auto p = s.getCharPointer(); ! p.isEmpty();) { const auto c = p.getAndAdvance(); if ((c >= 0xac00 && c <= 0xd7a3) || (c >= 0x3131 && c <= 0x318e)) return true; }
        return false;
    }

    /** Every text of the window: large enough for what it is (in em px at 100 %), and clear enough against what is behind it.
        Simple: names of controls 18 bold, values 20 bold, captions and the bar at the bottom 15, everything else 13.
        Full: names and values 14, the bar 15, the values of the band table and everything else 12.5. */
    void measure (Window& w, const String& name)
    {
        auto& v = w.view();
        const bool simple = v.strip.isVisible();
        auto s = probe::shoot (w.ed());
        if (v.gdPanel.isVisible())                    // floats over the others: what it lies on is not to be read now
        {
            const auto panel = v.gdPanel.getBounds().toFloat();
            s.texts.erase (std::remove_if (s.texts.begin(), s.texts.end(), [&] (const probe::Text& t) { return panel.intersects (t.box) && ! panel.contains (t.box); }), s.texts.end());
        }
        float smallest = 99.0f, smallestValue = 99.0f, smallestName = 99.0f;
        double lowest = 99.0, lowestGrey = 99.0;
        int greyed = 0;
        StringArray bad;
        for (auto& t : s.texts)
        {
            const auto place = t.box.getCentre().toInt();
            auto* c = v.getComponentAt (place);
            auto* f = dynamic_cast<ValueField*> (c);
            auto* list = dynamic_cast<ChoiceButton*> (c);
            const bool grey = c != nullptr && (! c->isEnabled() || (f != nullptr && f->isDimmed()) || (list != nullptr && list->isDimmed()));
            const bool elsewhere = v.plot.getBounds().contains (place) || v.presetBox.getBounds().contains (place) || v.versionLabel.getBounds().contains (place)
                                || t.text.containsOnly ("+-.0123456789<>");
            const bool headerButton = place.getY() < MainView::kHeaderH && dynamic_cast<Button*> (c) != nullptr && list == nullptr;
            float height = simple ? 13.0f : 12.5f;
            bool bold = false;
            if (v.listenMark.isVisible() && v.listenMark.getBounds().contains (place)) { height = 15.0f; bold = true; }
            else if (v.hintLabel.getBounds().contains (place)) height = 15.0f;
            else if (f != nullptr || list != nullptr)
            {
                height = simple ? 20.0f : v.bands.getBounds().contains (place) ? 12.5f : 14.0f;
                bold = simple;
                smallestValue = jmin (smallestValue, t.height);
            }
            else if (simple && ! elsewhere && ! headerButton)
            {
                const bool caption = isKorean (t.text);
                height = caption ? 15.0f : 18.0f;
                bold = ! caption;
                if (! caption) smallestName = jmin (smallestName, t.height);
            }
            else if (! simple && ! elsewhere && t.text != "GAIN CHANGE" && ! v.latencyLabel.getBounds().contains (place))
            {
                height = 14.0f;
                smallestName = jmin (smallestName, t.height);
            }
            smallest = jmin (smallest, t.height);
            (grey ? lowestGrey : lowest) = jmin (grey ? lowestGrey : lowest, t.contrast);
            greyed += grey ? 1 : 0;
            if (t.height < height - 0.01f || (bold && ! t.bold)) bad.add ("small: " + probe::describe (t));
            if (t.contrast < (grey ? 3.0 : 4.5))                 bad.add ("faint: " + probe::describe (t));
        }
        const auto over = probe::collisions (s);
        say ("    " + name + ": " + String ((int) s.texts.size()) + " texts, smallest " + String (smallest, 1) + " em px (values " + String (smallestValue, 1)
             + ", names " + String (smallestName, 1) + "), lowest contrast " + String (lowest, 2) + ":1, of the " + String (greyed)
             + " greyed ones " + String (lowestGrey, 2) + ":1");
        for (auto& b : bad) say ("      " + b);
        for (auto& b : over) say ("      " + b);
        check (name + ": texts too small or too faint", (float) bad.size(), 0.0f, 0.0f);
        check ("  over each other, cut off or painted over", (float) over.size(), 0.0f, 0.0f);
    }

    /** What says something without letters: curves, handles, meters, the lit and the chosen, 3:1 against what is around it. */
    void shapes (Window& w, const String& name)
    {
        auto& v = w.view();
        auto& plot = v.plot;
        const auto img = w.ed().createComponentSnapshot (w.ed().getLocalBounds(), true, 2.0f, SoftwareImageType());
        auto colour = [&] (Component& c, Point<float> p) { const auto q = w.ed().getLocalPoint (&c, p) * 2.0f; return img.getPixelAt (roundToInt (q.x), roundToInt (q.y)).withAlpha (1.0f); };
        String text;
        double lowest = 99.0;
        auto note = [&] (const String& what, double ratio) { text << (text.isEmpty() ? "" : ", ") << what << " " << String (ratio, 1); lowest = jmin (lowest, ratio); };
        for (int s = 0; s < 2; ++s)
        {
            double worst = 99.0;
            for (float hz : { 60.0f, 150.0f, 500.0f, 5000.0f, 15000.0f })
            {
                const Point<float> on (plot.xForFreq (hz), plot.yForGain (plot.testCurveDb (s, hz)));
                if (std::abs (on.y - plot.yForGain (plot.testCurveDb (1 - s, hz))) < 14.0f || ! plot.getGraphArea().reduced (0.0f, 14.0f).contains (on))
                    continue;                          // (drawn as one there, or outside)
                // against what is there next to it: the ground, the fill of the analyzer (the middle one: not a thin line)
                std::vector<double> around;
                for (float dx = -8.0f; dx <= 8.0f; dx += 1.0f)
                    for (float away : { -13.0f, -11.0f, -9.0f, 9.0f, 11.0f, 13.0f })
                        around.push_back (probe::contrast (colour (plot, on), colour (plot, on.translated (dx, away))));
                std::sort (around.begin(), around.end());
                worst = jmin (worst, around[around.size() / 2]);
            }
            note (s == kT ? "Transient curve" : "Tonal curve", worst);
            const auto lamp = v.master.getClipArea (s).toFloat(), meter = v.master.getMeterArea().toFloat();
            const auto bar = colour (v.master, { lamp.getX() + 4.0f, meter.getBottom() - 8.0f });
            note ("peak bar", probe::contrast (bar, colour (v.master, { lamp.getX() + 4.0f, meter.getY() + 5.0f })));
            note ("RMS in it", probe::contrast (colour (v.master, { lamp.getCentreX(), meter.getBottom() - 8.0f }), bar));
        }
        check1 (name + ": curves and meters at least 3:1 (" + text + ")", lowest >= 3.0);
    }

    /** The letters of a button at rest, under the mouse and pressed: one ink, not white and black in turn, and always 4.5:1. */
    void underTheMouse()
    {
        say ("buttons at rest, under the mouse and pressed:");
        Window w;
        for (const bool simple : { true, false })
            for (const auto id : { ThemeId::Sakura, ThemeId::Dark })
            {
                theme()->setSimple (simple);
                theme()->setTheme (id);
                w.proc.presets.load (0);
                StringArray bad;
                double lowest = 99.0;
                int looked = 0;
                for (const int lit : { 0, 1, 2 })          // nothing lit; everything, with either stream soloed
                {
                    for (auto* p : { &pid::bypass, &pid::eqbyp, &pid::delta, &pid::phase }) w.set (*p, lit > 0 ? 1.0f : 0.0f);
                    w.set (pid::solo, (float) lit);
                    Registry::get().broadcastTracking (lit > 0);
                    w.tick();
                    std::vector<Button*> buttons;
                    collect (w.view(), buttons);
                    std::map<std::pair<Component*, String>, bool> white;
                    for (const auto state : { Button::buttonNormal, Button::buttonOver, Button::buttonDown })
                    {
                        for (auto* b : buttons)
                            if (b->isEnabled()) b->setState (state);
                        const auto s = probe::shoot (w.ed());
                        for (auto& t : s.texts)
                        {
                            auto* c = w.view().getComponentAt (t.box.getCentre().toInt());
                            auto* b = dynamic_cast<Button*> (c);
                            auto* list = dynamic_cast<ChoiceButton*> (c);
                            if (b == nullptr || ! b->isEnabled() || (list != nullptr && list->isDimmed()))
                                continue;
                            const bool light = t.colour.getPerceivedBrightness() > 0.5f;
                            const String where = t.text + (state == Button::buttonNormal ? " (at rest)" : state == Button::buttonOver ? " (under the mouse)" : " (pressed)");
                            if (state == Button::buttonNormal) white[{ c, t.text }] = light;
                            else if (white.count ({ c, t.text }) > 0 && white[{ c, t.text }] != light) bad.addIfNotAlreadyThere (where + " turns " + (light ? "white" : "black"));
                            if (t.contrast < 4.5) bad.addIfNotAlreadyThere (where + " " + String (t.contrast, 2) + ":1");
                            lowest = jmin (lowest, t.contrast);
                            ++looked;
                        }
                    }
                }
                Registry::get().broadcastTracking (false);
                check1 (String (simple ? "Simple, " : "Full, ") + (id == ThemeId::Dark ? "Dark" : "Sakura") + ": one ink, at least 4.5:1 (" + String (looked) + " looked at, lowest "
                            + String (lowest, 2) + ":1) " + bad.joinIntoString (", "),
                        looked > 60 && bad.isEmpty());
            }
        theme()->setTheme (ThemeId::Sakura);
    }

    /** Which half of Simple | Full one is in can be seen at a glance: the outline of the chosen half goes all the way round it. */
    void theChosenHalf()
    {
        say ("the chosen half of Simple | Full:");
        Window w;
        for (const bool simple : { true, false })
            for (const auto id : { ThemeId::Sakura, ThemeId::Dark })
            {
                theme()->setSimple (simple);
                theme()->setTheme (id);
                w.tick();
                auto& sw = w.view().viewSwitch;
                const auto line = pal().chosenLine;
                auto around = [&] (Component& half)       // how much of the four edges has the colour of the outline
                {
                    const auto r = w.ed().getLocalArea (&half, half.getLocalBounds());
                    const auto img = w.ed().createComponentSnapshot (r, true, 1.0f, SoftwareImageType());
                    int hit = 0, all = 0;
                    auto look = [&] (int x, int y) { ++all; hit += img.getPixelAt (x, y).getARGB() == line.getARGB() ? 1 : 0; };
                    for (int x = 6; x < img.getWidth() - 6; ++x) { look (x, 0); look (x, img.getHeight() - 1); }
                    for (int y = 6; y < img.getHeight() - 6; ++y) { look (0, y); look (img.getWidth() - 1, y); }
                    return (float) hit / (float) jmax (1, all);
                };
                auto &on = simple ? sw.simple : sw.full, &off = simple ? sw.full : sw.simple;
                const auto contrast = contrastRatio (line, pal().field);
                check1 (String (simple ? "Simple, " : "Full, ") + (id == ThemeId::Dark ? "Dark" : "Sakura") + ": " + String (roundToInt (100.0f * around (on))) + " % of its edge, "
                            + String (roundToInt (100.0f * around (off))) + " % of the other's, " + String (contrast, 2) + ":1 against the other half",
                        around (on) > 0.99f && around (off) < 0.01f && contrast >= 3.0f);
            }
        theme()->setTheme (ThemeId::Sakura);
        theme()->setSimple (true);
    }

    void numbers()
    {
        say ("the numbers, at 100 %:");
        Window w;
        for (const bool simple : { true, false })
            for (const auto id : { ThemeId::Sakura, ThemeId::Dark })
            {
                const String name = String (simple ? "Simple, " : "Full, ") + (id == ThemeId::Dark ? "Dark" : "Sakura");
                theme()->setSimple (simple);
                theme()->setTheme (id);
                w.proc.presets.load (0);
                for (auto* reset : { &pid::bypass, &pid::solo, &pid::delta, &pid::phase, &pid::eqbyp, &pid::outT, &pid::outN, &pid::mpT, &pid::mpN }) w.set (*reset, 0.0f);
                w.set (pid::sclT, 100.0f); w.set (pid::sclN, 100.0f);
                w.play (signal, 0.7, 0.5f);
                measure (w, name + ", as it opens");
                showcase (w);
                w.play (signal, 0.7, 0.5f);
                measure (w, name + ", in use");
                shapes (w, name);
                if (! simple)
                {
                    w.proc.uiGdOpen = true;
                    w.view().bands.getColumn (3).popoutButton.onClick();
                }
                crowded (w, 3);
                w.play (signal, 0.5, 6.0f);
                measure (w, name + ", everything lit" + (simple ? "" : ", panels open"));
                if (! simple)
                {
                    w.view().bands.collapseDynamics();
                    press (w, w.view().bands.panButton);
                    w.set (pid::maskOn, 1.0f);
                    w.play (signal, 0.3);
                    measure (w, name + ", Pan and Masking");
                    w.set (pid::maskOn, 0.0f);
                    press (w, w.view().bands.eqButton);
                    w.proc.uiGdOpen = false;
                }
                w.view().master.mouseDown (at (w.view().master, w.view().master.getClipArea (kT).getCentre().toFloat(), {}, 1, false));

                // the lists that open
                struct Opener { const char* name; std::function<void()> open; };
                const Opener openers[] = { { "Settings", [&] { w.view().gearButton.onClick(); } }, { "Source", [&] { w.view().sourceButton.clicked(); } },
                                           { "Presets", [&] { w.view().presetBox.showPopup(); } } };
                StringArray bad;
                int texts = 0;
                for (auto& o : openers)
                {
                    o.open();
                    if (auto* m = openMenu())
                    {
                        const auto s = probe::shoot (*m);
                        for (auto& t : s.texts)
                        {
                            ++texts;
                            if (t.height < 13.99f || t.contrast < 4.5) bad.add (o.name + (" " + probe::describe (t)));
                        }
                        for (auto& b : probe::collisions (s)) bad.add (o.name + (" " + b));
                    }
                    else bad.add (String (o.name) + " did not open");
                    PopupMenu::dismissAllActiveMenus();
                    wait (20);
                }
                for (auto& b : bad) say ("      " + b);
                check (name + ": its lists, texts too small, too faint or cut off (of " + String (texts) + ")", (float) bad.size(), 0.0f, 0.0f);
            }
        theme()->setTheme (ThemeId::Sakura);
    }

    //------------------------------------------------------------------------------------------------ 5b) every size
    void everySize()
    {
        say ("nothing over each other or cut off:");
        Window w;
        const Point<int> sizes[] = { { FxAudioProcessorEditor::kMinW, FxAudioProcessorEditor::kMinH }, { 1240, 780 }, { FxAudioProcessorEditor::kMaxW, FxAudioProcessorEditor::kMaxH } };
        for (const bool simple : { true, false })
        {
            theme()->setSimple (simple);
            StringArray bad;
            int looked = 0;
            for (const float scale : { 0.75f, 1.0f, 1.25f, 1.5f, 2.0f })
                for (const auto size : sizes)
                {
                    if (size.x > 1240 && scale != 1.0f)
                        continue;
                    theme()->setScale (scale);
                    w.ed().setSize (roundToInt ((float) size.x * scale), roundToInt ((float) size.y * scale));
                    crowded (w, 3);
                    for (auto& b : probe::collisions (probe::shoot (w.ed(), 1.0f, scale)))
                        bad.add (String (size.x) + "x" + String (size.y) + " at " + String (roundToInt (scale * 100.0f)) + " %: " + b);
                    ++looked;
                }
            theme()->setScale (1.0f);
            w.ed().setSize (sizes[0].x, sizes[0].y);
            if (simple)
                for (int b = 0; b < kNumBands; ++b)
                {
                    crowded (w, b);
                    for (auto& x : probe::collisions (probe::shoot (w.ed()))) bad.add ("band " + bandLabel (b) + ": " + x);
                    ++looked;
                }
            for (int i = 0; i < w.proc.presets.getNumFactory(); ++i)
            {
                w.proc.presets.load (i);
                w.tick();
                for (auto& x : probe::collisions (probe::shoot (w.ed()))) bad.add (w.proc.presets.getCurrentName() + ": " + x);
                ++looked;
            }
            for (auto& b : bad) say ("      " + b);
            check (String (simple ? "Simple" : "Full") + ": in " + String (looked) + " windows (all UI scales, the smallest, usual and largest size, every preset)", (float) bad.size(), 0.0f, 0.0f);
        }

        // the hint bar has room for every hint, in the view where it is shown
        for (const bool simple : { true, false })
        {
            theme()->setSimple (simple);
            w.ed().setSize (sizes[0].x, sizes[0].y);
            showcase (w);
            auto& v = w.view();
            const auto font = v.hintLabel.getFont();
            const float room = (float) v.hintLabel.getWidth();
            int tooLong = 0, seen = 0;
            float widest = 0.0f;
            auto look = [&] (const String& t)
            {
                ++seen;
                const float width = kMacWider * jmax (textWidth (font, keyNames (t, true)), textWidth (font, t));
                widest = jmax (widest, width);
                if (width > room) { ++tooLong; say ("    too long (" + String (width, 0) + " of " + String (room, 0) + " px): " + t); }
            };
            std::function<void (Component&, bool)> walk = [&] (Component& c, bool all)
            {
                if (c.getProperties().contains ("hint")) look (c.getProperties()["hint"].toString());
                for (auto* k : c.getChildren()) if (all || k->isVisible()) walk (*k, all || k == &v.strip);
            };
            walk (v, ! simple);
            auto& plot = v.plot;
            w.set (4, "dyn", (float) TriBoth); w.set (4, "rT", -6.0f); w.set (4, "rN", -6.0f);
            w.tick();
            for (const auto& p : { plot.handlePos (4, kT), plot.tabPos (4, kT), plot.tabPos (4, kN), plot.rangeHandlePos (4, kT), plot.handlePos (2, kT), plot.handlePos (2, kN),
                                   Point<float> (plot.xForFreq (9000.0f), plot.yForGain (2.0f)), Point<float> (plot.xForFreq (700.0f), plot.yForGain (9.0f)) })
            {
                plot.mouseMove (at (plot, p, p, 0, false, 0));
                look (plot.getHint());
            }
            plot.mouseExit (at (plot, {}, {}, 0, false, 0));
            look (v.hintFor (nullptr));
            check (String (simple ? "Simple" : "Full") + ": hints wider than the bar of the smallest window, in a font 12 % wider (of " + String (seen) + ", the widest " + String (widest, 0) + " of "
                       + String (room, 0) + " px)", (float) tooLong, 0.0f, 0.0f);
        }
    }

    /** The font of the window: as large as it says, its capital letters in the middle of the line. */
    void theFont()
    {
        for (const bool bold : { false, true })
        {
            auto middle = [] (const Font& font, float lift = 0.0f)        // of a capital letter, off the middle of its line, in font sizes
            {
                Image im (Image::ARGB, 200, 200, true, SoftwareImageType());
                {
                    Graphics g (im);
                    g.setColour (Colours::white);
                    g.setFont (font);
                    g.addTransform (AffineTransform::translation (0.0f, -lift * font.getHeightInPoints()));
                    drawLine (g, "H", juce::Rectangle<float> (0.0f, 0.0f, 200.0f, 200.0f), Justification::centred);
                }
                const Image::BitmapData px (im, Image::BitmapData::readOnly);
                int top = 200, bottom = 0;
                for (int y = 0; y < 200; ++y)
                    for (int x = 0; x < 200; ++x)
                        if (px.getPixelColour (x, y).getAlpha() > 127) { top = jmin (top, y); bottom = jmax (bottom, y + 1); }
                return (0.5f * (float) (top + bottom) - 100.0f) / font.getHeightInPoints();
            };
            const Font used (uiFont (100.0f, bold));
            const FontOptions plainOnes (uiTypefaceName(), 100.0f, bold ? Font::bold : Font::plain);
            const Font centred (centredOnCapitals (plainOnes).withPointHeight (100.0f));
            check (String (bold ? "bold" : "plain") + ": uiFont (100) has 100 em px", used.getHeightInPoints(), 100.0f, 0.01f);
            check ("  centred on its capital letters: their middle off the middle of the line (as it comes: " + String (middle (used), 3) + ")", middle (centred), 0.0f, 0.012f);
            check ("  and as large as before", centred.getHeightInPoints(), 100.0f, 0.01f);
            // the same letters drawn higher over their baseline, as Apple SD Gothic Neo has them (0.04 em), and lower
            for (const float lift : { 0.04f, -0.04f })
                check ("  the same with capitals that stand " + String (lift, 2) + " em over the baseline",
                       middle (Font (centredOnCapitals (plainOnes, capitalOf (plainOnes).translated (0.0f, -lift)).withPointHeight (100.0f)), lift), 0.0f, 0.012f);
           #if JUCE_MAC
            check ("  the window's font", middle (used), 0.0f, 0.012f);
           #endif
        }
    }

    //------------------------------------------------------------------------------------------------ 6) at rest
    void atRest()
    {
        Window w;
        for (const bool simple : { true, false })
        {
            theme()->setSimple (simple);
            showcase (w);
            w.play (signal, 0.3);
            wait (300);
            for (int i = 0; i < 5; ++i) w.tick();
            auto* log = new probe::RepaintLog (w.view());
            w.view().setCachedComponentImage (log);
            log->areas.clear();                       // (it begins with everything)
            for (int i = 0; i < 20; ++i) { wait (12); w.view().runTimerNow(); }
            // the graph and the meters have always been drawn anew 30 times a second; nothing else may join them
            const auto graph = w.plot().getBounds(), meters = w.view().master.getBounds();
            int others = 0, meterRows = 0;
            Rectangle<int> what;
            for (auto& a : log->areas)
                if (! graph.contains (a))
                {
                    if (meters.contains (a) && a.getHeight() < meters.getHeight() - 60) meterRows = jmax (meterRows, a.getHeight());
                    else { ++others; what = what.getUnion (a); }
                }
            w.view().setCachedComponentImage (nullptr);
            check (String (simple ? "Simple" : "Full") + " at rest: redraws besides the graph and the meters" + (others > 0 ? " (" + what.toString() + ")" : String()), (float) others, 0.0f, 0.0f);
            const double t0 = Time::getMillisecondCounterHiRes();
            for (int i = 0; i < 10; ++i) probe::shoot (w.plot());
            say ("    (drawing the graph " + String ((Time::getMillisecondCounterHiRes() - t0) / 20.0, 1) + " ms)");
        }
        theme()->setSimple (true);
    }

    //------------------------------------------------------------------------------------------------ 7) pictures
    void pictures()
    {
        Window w;
        for (const auto id : { ThemeId::Sakura, ThemeId::Dark })
        {
            const String name = id == ThemeId::Dark ? "dark" : "sakura";
            theme()->setTheme (id);
            theme()->setSimple (true);
            {
                Window fresh;                          // what somebody sees who has just put it on a track
                fresh.play (signal, 2.0, 0.5f);
                savePng (fresh.ed(), File (prefix + "_simple_first_" + name + ".png"));
            }
            for (const bool simple : { true, false })
            {
                theme()->setSimple (simple);
                showcase (w);
                w.play (signal, 3.0, 0.5f);
                for (const float scale : { 1.0f, 2.0f })
                    savePng (w.ed(), File (prefix + (simple ? "_simple_" : "_full_") + name + (scale > 1.0f ? "_200" : "") + ".png"), scale);
            }
            // the Simple view while something is set, and heard, that only the Full one shows
            theme()->setSimple (true);
            w.set (4, "dyn", (float) TriBoth); w.set (4, "rT", -6.0f); w.set (4, "rN", -6.0f);
            w.set (pid::sclT, 80.0f); w.set (pid::sclN, 80.0f); w.set (pid::delta, 1.0f);
            w.play (signal, 1.0, 0.5f);
            w.view().hintLabel.setText (w.view().hintFor (&w.view().viewSwitch.full));
            savePng (w.ed(), File (prefix + "_simple_hidden_" + name + ".png"));
            w.set (pid::delta, 0.0f); w.set (pid::sclT, 100.0f); w.set (pid::sclN, 100.0f);
            const auto size = w.ed().getBounds();
            w.ed().setSize (FxAudioProcessorEditor::kMinW, FxAudioProcessorEditor::kMinH);
            for (const bool simple : { true, false })
            {
                theme()->setSimple (simple);
                w.play (signal, 1.0, 0.5f);
                savePng (w.ed(), File (prefix + (simple ? "_simple_smallest_" : "_full_smallest_") + name + ".png"));
            }
            {
                Window saving;
                saving.view().saveMenuChosen (2);
                savePng (saving.ed(), File (prefix + "_save_as_" + name + ".png"));
            }
            w.ed().setSize (size.getWidth(), size.getHeight());
        }
        theme()->setTheme (ThemeId::Sakura);
        theme()->setSimple (true);
    }

    int run()
    {
        theSwitch();
        inHand();
        simpleControls();
        hiddenCount();
        findings();
        habits();
        numbers();
        underTheMouse();
        theChosenHalf();
        theFont();
        everySize();
        atRest();
        pictures();
        return fails;
    }
};
static int coreChecks (const File& testRoot);     // at the end of this file

int main (int mainArgc, char* mainArgv[])
{
    ScopedJuceInitialiser_GUI init;
    const auto args = commandLine (mainArgc, mainArgv);
    if (args.size() < 2) { say ("usage: UiShot out_prefix [settle ms]"); return 1; }
    const String prefix (args[1]);

    // menus open inside this component, which is on no screen: nothing is shown on the desktop of whoever runs this
    Component stage;
    stage.setSize (1240, 780);
    menuParentForTesting() = &stage;
    FxAudioProcessorEditor::screenForTesting() = { 0, 0, 20000, 20000 };      // (whatever the machine this runs on has)

    say ("real settings file (not touched): " + ThemeManager::getSettingsFile().getFullPathName());
    say ("real preset folder (not touched): " + PresetManager::getUserDirectory().getFullPathName());
    const File testRoot = File::getSpecialLocation (File::tempDirectory)
                              .getChildFile ("UiShot_" + String::toHexString (Random::getSystemRandom().nextInt64()));
    testRoot.createDirectory();
    ThemeManager::setSettingsFileForTesting (testRoot.getChildFile ("test.settings"));
    PresetManager::setUserDirectoryForTesting (testRoot.getChildFile ("Presets"));

    const double sr = 48000.0;
    const int block = 512;
    auto sigA = makeDrums (sr, 8.0), sigB = makePad (sr, 8.0);
    const int len = sigA.getNumSamples();

    auto procA = std::make_unique<FxAudioProcessor>();
    auto procB = std::make_unique<FxAudioProcessor>();
    for (auto* p : { procA.get(), procB.get() })
    {
        p->setPlayConfigDetails (2, 2, sr, block);
        p->prepareToPlay (sr, block);
    }
    say ("latency: " + String (procA->getLatencySamples()) + " samples; instances: \"" + procA->getDisplayName() + "\", \"" + procB->getDisplayName() + "\"");

    std::unique_ptr<AudioProcessorEditor> edOwner (procA->createEditor());
    auto* ed = dynamic_cast<FxAudioProcessorEditor*> (edOwner.get());
    auto& view = ed->getView();
    auto& plot = view.plot;
    { SharedResourcePointer<ThemeManager>()->setSimple (false); }      // everything down to "the two views" is about the Full one

    int audioPos = 0;
    auto runAudio = [&] (double seconds, FxAudioProcessor* second = nullptr, float gainA = 1.0f)
    {
        AudioBuffer<float> buf (2, block);
        MidiBuffer midi;
        const int total = (int) (seconds * sr);
        for (int done = 0; done < total; done += block)
        {
            if (audioPos + block > len) audioPos = 0;
            for (int c = 0; c < 2; ++c) buf.copyFrom (c, 0, sigA, c, audioPos, block);
            buf.applyGain (gainA);
            procA->processBlock (buf, midi);
            if (second != nullptr)
            {
                for (int c = 0; c < 2; ++c) buf.copyFrom (c, 0, sigB, c, audioPos, block);
                second->processBlock (buf, midi);
            }
            audioPos += block;
            MessageManager::getInstance()->runDispatchLoopUntil (block * 1000 / (int) sr);
        }
    };
    // how long the message loop runs after each action; "UiShot prefix 1" squeezes it to show that nothing
    // depends on timers having had time to fire (a slow or busy machine)
    const int settleMs = args.size() > 2 ? jmax (1, args[2].getIntValue()) : 60;
    auto settle = [&] { MessageManager::getInstance()->runDispatchLoopUntil (settleMs); view.runTimerNow(); };
    auto param = [&] (const String& id) { return procA->apvts.getParameter (id); };
    auto setP = [&] (const String& id, float v) { auto* p = param (id); p->setValueNotifyingHost (p->convertTo0to1 (v)); };
    auto get = [&] (const String& id) { auto* p = param (id); return p->convertFrom0to1 (p->getValue()); };
    auto bp = [] (int b, const char* w) { return pid::band (b, w); };

    int fails = 0;
    auto check = [&] (const String& what, float got, float want, float tol)
    {
        const bool ok = std::abs (got - want) <= tol;
        if (! ok) ++fails;
        say (String (ok ? "  PASS " : "  FAIL ") + what + ": got " + String (got, 3) + ", want " + String (want, 3));
    };
    auto check1 = [&] (const String& what, bool ok) { check (what, ok ? 1.0f : 0.0f, 1.0f, 0.0f); };
    auto sameColour = [] (Colour a, Colour b)
    {
        return std::abs ((int) a.getRed() - (int) b.getRed()) <= 1 && std::abs ((int) a.getGreen() - (int) b.getGreen()) <= 1
            && std::abs ((int) a.getBlue() - (int) b.getBlue()) <= 1;
    };

    auto src = Desktop::getInstance().getMainMouseSource();
    auto mk = [&] (Component& c, Point<float> pos, Point<float> down, int clicks, bool dragged, ModifierKeys mods)
    {
        return MouseEvent (src, pos, mods, MouseInputSource::defaultPressure, MouseInputSource::defaultOrientation,
                           MouseInputSource::defaultRotation, MouseInputSource::defaultTiltX, MouseInputSource::defaultTiltY,
                           &c, &c, Time::getCurrentTime(), down, Time::getCurrentTime(), clicks, dragged);
    };
    const ModifierKeys left (ModifierKeys::leftButtonModifier);
    auto withMods = [] (int extra) { return ModifierKeys (ModifierKeys::leftButtonModifier | extra); };
    auto dragOn = [&] (Component& c, Point<float> a, Point<float> b, ModifierKeys mods = ModifierKeys (ModifierKeys::leftButtonModifier),
                       std::function<void()> during = nullptr)
    {
        // the events go straight to the component, and to the editor's own mouse listener after that: JUCE's order
        // (juce_Component.cpp, internalMouseDown / internalMouseUp)
        c.mouseDown (mk (c, a, a, 1, false, mods));
        view.mouseDown (mk (c, a, a, 1, false, mods));
        for (int s = 1; s <= 8; ++s)
            c.mouseDrag (mk (c, a + (b - a) * ((float) s / 8.0f), a, 1, true, mods));
        if (during) during();
        c.mouseUp (mk (c, b, a, 1, true, mods));
        view.mouseUp (mk (c, b, a, 1, true, mods));
        settle();
    };
    auto clickOn = [&] (Component& c, Point<float> a, ModifierKeys mods = ModifierKeys (ModifierKeys::leftButtonModifier))
    {
        c.mouseDown (mk (c, a, a, 1, false, mods));
        view.mouseDown (mk (c, a, a, 1, false, mods));
        c.mouseUp (mk (c, a, a, 1, false, mods));
        view.mouseUp (mk (c, a, a, 1, false, mods));
        settle();
    };
    auto press = [&] (Button& b) { b.triggerClick(); settle(); };
    // a click on a button with everything that belongs to it: the mouse listener begins an undo step, the click follows
    auto clickButton = [&] (Button& b)
    {
        const Point<float> c0 (2.0f, 2.0f);
        view.mouseDown (mk (b, c0, c0, 1, false, ModifierKeys (ModifierKeys::leftButtonModifier)));
        b.triggerClick();
        MessageManager::getInstance()->runDispatchLoopUntil (settleMs);
        view.mouseUp (mk (b, c0, c0, 1, false, ModifierKeys (ModifierKeys::leftButtonModifier)));
        settle();
    };
    auto at = [&] (float hz, float db) { return Point<float> (plot.xForFreq (hz), plot.yForGain (db)); };

    // ================================================================ 1) first open
    runAudio (1.0);
    settle();
    savePng (*ed, File (prefix + "_first_open.png"));
    say ("interaction tests (editor " + String (ed->getWidth()) + "x" + String (ed->getHeight()) + ", graph " + plot.getGraphArea().toString() + "):");
    {
        int on = 0;
        for (int b = 0; b < kNumBands; ++b)
            on += get (bp (b, "on")) > 0.5f ? 1 : 0;
        check ("first open: bands switched on", (float) on, 0.0f, 0.0f);
        const auto img = ed->createComponentSnapshot (ed->getLocalBounds(), true, 1.0f);
        check1 ("first open: Sakura theme drawn", currentTheme() == ThemeId::Sakura && sameColour (img.getPixelAt (4, 4), paletteFor (ThemeId::Sakura).bar));
        check1 ("first open: preset reads None", view.presetBox.getText() == "None");
        check1 ("hint bar: default text", view.hintLabel.getText().isNotEmpty());
        check1 ("hint bar: a control's text", view.hintFor (&view.sepField).contains ("Transient Separation"));
        check1 ("latency shown: \"" + view.latencyLabel.getText() + "\", its hint has the samples", view.latencyLabel.getText() == "Latency 74.7 ms" && view.hintFor (&view.latencyLabel).contains ("3584"));
    }

    // ================================================================ 2) plot: create, move, split, join
    clickOn (plot, at (1000.0f, 6.0f));
    check ("click on an empty spot: band 1 on", get (bp (1, "on")), 1.0f, 0.0f);
    check ("  at the clicked frequency", get (bp (1, "freq")), 1000.0f, 15.0f);
    check ("  Transient gain = clicked level", get (bp (1, "gT")), 6.0f, 0.15f);
    check ("  Tonal gain = clicked level", get (bp (1, "gN")), 6.0f, 0.15f);
    setP (bp (1, "type"), (float) Peak);
    settle();
    check1 ("  one Both handle (not split)", ! plot.isSplit (1));

    dragOn (plot, plot.handlePos (1, kT), at (2000.0f, -4.0f));
    check ("drag the Both handle: frequency", get (bp (1, "freq")), 2000.0f, 30.0f);
    check ("  Transient gain", get (bp (1, "gT")), -4.0f, 0.15f);
    check ("  Tonal gain", get (bp (1, "gN")), -4.0f, 0.15f);

    {
        const auto tab = plot.tabPos (1, kT);
        const float gnBefore = get (bp (1, "gN")), gtBefore = get (bp (1, "gT"));
        dragOn (plot, tab, tab + Point<float> (0.0f, plot.yForGain (6.0f) - plot.yForGain (0.0f)));
        check ("drag the green tab up 6 dB: Transient gain", get (bp (1, "gT")) - gtBefore, 6.0f, 0.1f);
        check ("  Tonal gain stays", get (bp (1, "gN")), gnBefore, 0.001f);
        check1 ("  the handle is split in two", plot.isSplit (1));
        int hb = -1;
        check1 ("  the Transient handle is where the mouse is", plot.hitTest (plot.handlePos (1, kT), hb) == EqPlot::PartT && hb == 1);
        check1 ("  the Tonal handle too", plot.hitTest (plot.handlePos (1, kN), hb) == EqPlot::PartN && hb == 1);
    }
    {
        // somewhere inside the band's shaded area, away from the handles: both move, offset kept
        const Point<float> a (plot.xForFreq (2000.0f) + 40.0f, plot.yForGain (-0.8f));
        int hb = -1;
        const auto part = plot.hitTest (a, hb);
        check1 ("the band's shaded area is found", part == EqPlot::PartArea && hb == 1);
        dragOn (plot, a, a + Point<float> (0.0f, plot.yForGain (3.0f) - plot.yForGain (0.0f)));
        check ("drag the area up 3 dB: Transient gain", get (bp (1, "gT")), 5.0f, 0.25f);
        check ("  Tonal gain (offset 6 dB kept)", get (bp (1, "gN")), -1.0f, 0.25f);
    }
    {
        const auto hN = plot.handlePos (1, kN);
        dragOn (plot, hN, hN + Point<float> (0.0f, plot.yForGain (-5.0f) - plot.yForGain (0.0f)));
        check ("drag the Tonal handle down 5 dB: Tonal gain", get (bp (1, "gN")), -6.0f, 0.25f);
        check ("  Transient gain stays", get (bp (1, "gT")), 5.0f, 0.25f);
    }
    {
        const float q0 = get (bp (1, "qT"));
        const auto h = plot.handlePos (1, kT);
        dragOn (plot, h, h + Point<float> (0.0f, -50.0f), withMods (ModifierKeys::shiftModifier));
        check ("Shift-drag up 50 px on the Transient handle: its Q doubles", get (bp (1, "qT")) / q0, 2.0f, 0.05f);
        check ("  gain untouched", get (bp (1, "gT")), 5.0f, 0.25f);
        check ("  Tonal Q untouched", get (bp (1, "qN")), 1.0f, 0.01f);
        MouseWheelDetails wheel;
        wheel.deltaX = 0.0f; wheel.deltaY = 0.5f * 120.0f / 256.0f; wheel.isReversed = false; wheel.isSmooth = false; wheel.isInertial = false;
        const float qn0 = get (bp (1, "qN"));
        plot.mouseWheelMove (mk (plot, plot.handlePos (1, kN), plot.handlePos (1, kN), 0, false, ModifierKeys()), wheel);
        settle();
        check ("wheel up on the Tonal handle, one notch: Q x 1.15", get (bp (1, "qN")) / qn0, 1.15f, 0.01f);
        // a touch pad sends the same movement as many small messages
        wheel.deltaY = 0.5f * 12.0f / 256.0f; wheel.isSmooth = true;
        const float qn1 = get (bp (1, "qN"));
        for (int k = 0; k < 10; ++k)
            plot.mouseWheelMove (mk (plot, plot.handlePos (1, kN), plot.handlePos (1, kN), 0, false, ModifierKeys()), wheel);
        settle();
        check ("ten messages of a tenth of a notch (touch pad): Q x 1.15 as well", get (bp (1, "qN")) / qn1, 1.15f, 0.01f);
    }
    {
        const float g0 = get (bp (1, "gT"));
        const auto h = plot.handlePos (1, kT);
        dragOn (plot, h, h + Point<float> (0.0f, plot.yForGain (-5.0f) - plot.yForGain (0.0f)), withMods (ModifierKeys::commandModifier));
        check ("Ctrl-drag 5 dB worth of pixels: moves 1 dB", get (bp (1, "gT")) - g0, -1.0f, 0.1f);
    }
    {
        int soloDuring = -2;
        const auto h = plot.handlePos (1, kT);
        dragOn (plot, h, h + Point<float> (3.0f, 0.0f), withMods (ModifierKeys::commandModifier | ModifierKeys::altModifier),
                [&] { soloDuring = procA->soloBand.load(); });
        check ("Ctrl+Alt-drag: band soloed while the mouse is down", (float) soloDuring, 1.0f, 0.0f);
        check ("  solo released afterwards", (float) procA->soloBand.load(), -1.0f, 0.0f);
    }
    savePng (*ed, File (prefix + "_split_band.png"));
    {
        const auto h = plot.handlePos (1, kT);
        plot.mouseDoubleClick (mk (plot, h, h, 2, false, left));
        settle();
        check ("double-click the Transient handle: Tonal gain snaps to it", get (bp (1, "gN")), get (bp (1, "gT")), 0.001f);
        check ("  Tonal Q too", get (bp (1, "qN")), get (bp (1, "qT")), 0.001f);
        check1 ("  one handle again", ! plot.isSplit (1));
    }
    {
        // Undo / Redo through the editor's buttons, right after the edits with no time for any timer in between:
        // one drag = one step, and the step before it (the join) is a step of its own
        const float joined = get (bp (1, "gT"));
        dragOn (plot, plot.handlePos (1, kT), plot.handlePos (1, kT) + Point<float> (0.0f, 30.0f));
        const float dragged = get (bp (1, "gT"));
        check1 ("drag changed the gain", std::abs (dragged - joined) > 0.5f);
        view.runTimerNow();
        check1 ("Undo button enabled straight after the drag", view.undoButton.isEnabled());
        view.undoButton.onClick();
        check ("Undo puts the gain back", get (bp (1, "gT")), joined, 0.001f);
        check ("  the Tonal gain too (the handle moved both)", get (bp (1, "gN")), joined, 0.001f);
        check1 ("  the step before it (the join) is untouched: still one handle", ! plot.isSplit (1));
        view.redoButton.onClick();
        check ("Redo applies the drag again", get (bp (1, "gT")), dragged, 0.001f);
        check ("  Tonal too", get (bp (1, "gN")), dragged, 0.001f);
        // two drags, two steps
        dragOn (plot, plot.handlePos (1, kT), plot.handlePos (1, kT) + Point<float> (0.0f, -20.0f));
        const float second = get (bp (1, "gT"));
        view.undoButton.onClick();
        check ("second drag, Undo once: back to after the first drag", get (bp (1, "gT")), dragged, 0.001f);
        view.undoButton.onClick();
        check ("Undo twice: back to before the first drag", get (bp (1, "gT")), joined, 0.001f);
        view.redoButton.onClick();
        view.redoButton.onClick();
        check ("Redo twice: both drags back", get (bp (1, "gT")), second, 0.001f);
        // a typed value and a menu choice are steps as well
        auto& f2 = view.bands.getColumn (1).gain->t;
        const float beforeType = get (bp (1, "gT"));
        view.mouseDown (mk (f2, { 5.0f, 5.0f }, { 5.0f, 5.0f }, 2, false, left));      // the double click that opens the text box
        view.mouseUp (mk (f2, { 5.0f, 5.0f }, { 5.0f, 5.0f }, 2, false, left));
        f2.commitText ("-9");
        view.undoButton.onClick();
        check ("typed value, Undo", get (bp (1, "gT")), beforeType, 0.001f);
        view.redoButton.onClick();
        check ("typed value, Redo", get (bp (1, "gT")), -9.0f, 0.001f);
        view.undoButton.onClick();
        settle();
    }

    // right-click menu
    {
        auto menu = plot.createBandMenu (1);
        StringArray items;
        for (PopupMenu::MenuItemIterator it (menu, true); it.next();)
            items.add (it.getItem().text);
        check1 ("band menu: Enable Dynamics / Convert to Dynamic Gain / Type / Slope / Band Off",
                items.contains ("Enable Dynamics") && items.contains ("Convert to Dynamic Gain") && items.contains ("Tilt Shelf")
                    && items.contains ("48 dB/oct") && items.contains ("Band Off"));
        plot.bandMenuChosen (1, 1);
        settle();
        check ("menu Enable Dynamics: dynamics on (Both)", get (bp (1, "dyn")), (float) TriBoth, 0.0f);
        int hb = -1;
        const auto rh = plot.rangeHandlePos (1, kT);
        check1 ("  a Range handle appears", (plot.hitTest (rh, hb) == EqPlot::PartRangeT || plot.hitTest (rh, hb) == EqPlot::PartRangeN) && hb == 1);
        const float r0 = get (bp (1, "rT"));
        dragOn (plot, rh, rh + Point<float> (0.0f, plot.yForGain (-4.0f) - plot.yForGain (0.0f)));
        check ("drag the Range handle down 4 dB: Transient range", get (bp (1, "rT")) - r0, -4.0f, 0.3f);
        check ("  Tonal range moves with it (handles coincide)", get (bp (1, "rN")), get (bp (1, "rT")), 0.01f);
        setP (bp (1, "gT"), 7.0f); setP (bp (1, "gN"), -3.0f);
        plot.bandMenuChosen (1, 2);
        settle();
        check ("menu Convert to Dynamic Gain: Transient range = old gain", get (bp (1, "rT")), 7.0f, 0.01f);
        check ("  Tonal range = old gain", get (bp (1, "rN")), -3.0f, 0.01f);
        check ("  gains go to 0", std::abs (get (bp (1, "gT"))) + std::abs (get (bp (1, "gN"))), 0.0f, 0.001f);
        plot.bandMenuChosen (1, 10 + HighShelf);
        settle();
        check ("menu Type: High Shelf", get (bp (1, "type")), (float) HighShelf, 0.0f);
        plot.bandMenuChosen (1, 20 + 3);
        check ("menu Slope: 36 dB/oct", get (bp (1, "slope")), 3.0f, 0.0f);
        plot.bandMenuChosen (1, 41);
        settle();
        check ("menu Reset Band: off again", get (bp (1, "on")), 0.0f, 0.0f);
        check ("  type back to its default", get (bp (1, "type")), (float) LowShelf, 0.0f);
    }
    {
        clickOn (plot, at (500.0f, 3.0f));
        check ("click again: band 1 back on", get (bp (1, "on")), 1.0f, 0.0f);
        clickOn (plot, plot.handlePos (1, kT), withMods (ModifierKeys::altModifier));
        check ("Alt-click on the handle: band off", get (bp (1, "on")), 0.0f, 0.0f);
    }
    {
        // HP: separate cutoffs through the tabs
        setP (bp (0, "on"), 1.0f); setP (bp (0, "freq"), 60.0f); setP (bp (0, "freq2"), 60.0f);
        settle();
        const auto tab = plot.tabPos (0, kT);
        dragOn (plot, tab, tab + Point<float> (plot.xForFreq (240.0f) - plot.xForFreq (60.0f), 0.0f));
        check ("HP: drag the green tab right: Transient cutoff", get (bp (0, "freq")), 240.0f, 6.0f);
        check ("  Tonal cutoff stays", get (bp (0, "freq2")), 60.0f, 0.5f);
        setP (bp (0, "on"), 0.0f);
    }

    // ================================================================ 3) band editor
    auto& col2 = view.bands.getColumn (2);
    {
        press (col2.activeButton);
        settle();
        check ("band editor: Active button switches band 2 on", get (bp (2, "on")), 1.0f, 0.0f);
        col2.freqField->commitText ("500");
        check ("  typing 500 into Freq", get (bp (2, "freq")), 500.0f, 0.5f);
        col2.freqField->commitText ("2.5k");
        check ("  typing 2.5k into Freq", get (bp (2, "freq")), 2500.0f, 2.0f);
        setP (bp (2, "gT"), 6.0f); setP (bp (2, "gN"), 2.0f);
        col2.gain->beginLinked();
        col2.gain->dragLinked (-3.0f / 60.0f);
        col2.gain->endLinked();
        check ("  Gain link grip -3 dB: Transient", get (bp (2, "gT")), 3.0f, 0.02f);
        check ("  Gain link grip: Tonal (offset 4 dB kept)", get (bp (2, "gN")), -1.0f, 0.02f);
        setP (bp (2, "qT"), 2.0f); setP (bp (2, "qN"), 0.5f);
        col2.q.beginLinked();
        col2.q.dragLinked (0.1f);
        col2.q.endLinked();
        check ("  Q link grip: ratio 4:1 kept", get (bp (2, "qT")) / get (bp (2, "qN")), 4.0f, 0.02f);
        check1 ("  Q link grip: both rose", get (bp (2, "qT")) > 2.5f);
        auto& tf = col2.gain->t;
        clickOn (tf, { 5.0f, 5.0f }, withMods (ModifierKeys::altModifier));
        check ("  Alt-click on a value: back to default", get (bp (2, "gT")), 0.0f, 0.001f);
        const float before = get (bp (2, "gN"));
        tf.mouseDown (mk (tf, { 5.0f, 5.0f }, { 5.0f, 5.0f }, 1, false, left));
        tf.mouseDrag (mk (tf, { 5.0f, -17.0f }, { 5.0f, 5.0f }, 1, true, left));
        tf.mouseUp (mk (tf, { 5.0f, -17.0f }, { 5.0f, 5.0f }, 1, true, left));
        check ("  dragging the Transient value 22 px: +6 dB", get (bp (2, "gT")), 6.0f, 0.05f);
        check ("  the Tonal value stays", get (bp (2, "gN")), before, 0.001f);
        tf.mouseDown (mk (tf, { 5.0f, 5.0f }, { 5.0f, 5.0f }, 1, false, withMods (ModifierKeys::commandModifier)));
        tf.mouseDrag (mk (tf, { 5.0f, -145.0f }, { 5.0f, 5.0f }, 1, true, withMods (ModifierKeys::commandModifier)));
        tf.mouseUp (mk (tf, { 5.0f, -145.0f }, { 5.0f, 5.0f }, 1, true, withMods (ModifierKeys::commandModifier)));
        check ("  Ctrl-dragging it 150 px: +6 dB (fine)", get (bp (2, "gT")), 12.0f, 0.05f);

        check ("  dynamics off to begin with", get (bp (2, "dyn")), (float) TriOff, 0.0f);
        auto& rf = col2.range->t;
        rf.mouseDown (mk (rf, { 5.0f, 5.0f }, { 5.0f, 5.0f }, 1, false, left));
        rf.mouseDrag (mk (rf, { 5.0f, 27.0f }, { 5.0f, 5.0f }, 1, true, left));
        rf.mouseUp (mk (rf, { 5.0f, 27.0f }, { 5.0f, 5.0f }, 1, true, left));
        check ("  dragging Range off \"-\": range", get (bp (2, "rT")), -6.0f, 0.05f);
        check ("  ... switches the dynamics on (Both)", get (bp (2, "dyn")), (float) TriBoth, 0.0f);
        check1 ("  Range reads \"-\" at 0", col2.range->n.getShownText() == "-");
        col2.dynMenuChosen (4);
        check ("  Dyn menu: Tonal", get (bp (2, "dyn")), (float) TriTonal, 0.0f);
        col2.typeButton->setIndex (Notch);
        settle();
        check1 ("  Type Notch: the Gain pair makes way for the Notch Source", col2.notchSource->isVisible() && ! col2.gain->isVisible());
        col2.typeButton->setIndex (Peak);
        col2.dynMenuChosen (3);
        settle();
        col2.soloMenuChosen (4);
        check ("  Solo menu Tonal: band soloed", (float) procA->soloBand.load(), 2.0f, 0.0f);
        check ("  ... on the Tonal stream", (float) procA->soloBandSrc.load(), (float) TriTonal, 0.0f);
        col2.soloMenuChosen (1);
        check ("  Solo Off", (float) procA->soloBand.load(), -1.0f, 0.0f);

        const int h0 = view.bands.getHeight(), plotH0 = plot.getHeight();
        press (col2.popoutButton);
        settle();
        check1 ("  popout: the editor grows, the plot gives way", view.bands.getHeight() > h0 + 100 && plot.getHeight() < plotH0 - 100);
        check1 ("  popout: Thresh / Ratio / Attack / Release / Key / Width shown for band 2",
                col2.thresh->isVisible() && col2.ratio->isVisible() && col2.attack->isVisible() && col2.release->isVisible()
                    && col2.keyButton->isVisible() && col2.widthButton->isVisible());
        check1 ("  ... and not for band 3", ! view.bands.getColumn (3).thresh->isVisible());
        check1 ("  Attack reads Auto", col2.attack->t.getShownText() == "Auto");
        col2.attack->t.commitText ("25 ms");
        check ("  typing 25 ms into Attack", get (bp (2, "atT")), 25.0f, 0.1f);
        col2.release->n.commitText ("1.5 s");
        check ("  typing 1.5 s into Release", get (bp (2, "rlN")), 1500.0f, 2.0f);
        col2.keyButton->setIndex (KeyExternal);
        check ("  Key: External", get (bp (2, "key")), (float) KeyExternal, 0.0f);
        col2.keyButton->setIndex (KeySplit);
        setP (bp (2, "thT"), -45.0f); setP (bp (2, "thN"), -45.0f); setP (bp (2, "rN"), -9.0f); setP (bp (2, "gT"), 4.0f); setP (bp (2, "gN"), 4.0f);
        setP (bp (2, "freq"), 110.0f); setP (bp (2, "qT"), 1.2f); setP (bp (2, "qN"), 1.2f);
        setP (pid::gdOn, (float) TriBoth); setP (pid::gd ("r", kT), -8.0f); setP (pid::gd ("r", kN), -4.0f);
        setP (pid::gd ("th", kT), -30.0f); setP (pid::gd ("th", kN), -30.0f);
        view.master.onGdPopout();
        runAudio (2.0);
        settle();
        check1 ("  dynamics at work: gain change reported for band 2", std::abs (procA->engine.bandDynDb[2][kN].load()) > 0.5f);
        check1 ("  global dynamics popout shown", view.gdPanel.isVisible());
        check1 ("  global dynamics at work", std::abs (procA->engine.gdGainDb[kT].load()) > 0.3f);
        savePng (*ed, File (prefix + "_dynamics.png"));
        view.master.onGdPopout();
        press (view.bands.dynCloseButton);
        settle();
        check ("  Collapse Dynamics: editor back to its height", (float) view.bands.getHeight(), (float) h0, 0.0f);
        setP (pid::gdOn, (float) TriOff); setP (pid::gd ("r", kT), 0.0f); setP (pid::gd ("r", kN), 0.0f);

        press (view.bands.collapseButton);
        settle();
        check1 ("  collapse: only the header row stays", view.bands.getHeight() < 40 && ! col2.q.isVisible());
        press (view.bands.collapseButton);
        settle();
        check ("  expand: back", (float) view.bands.getHeight(), (float) h0, 0.0f);
    }

    // ================================================================ 4) pan panel, channel assignment, curve groups
    {
        press (view.bands.panButton);
        settle();
        check1 ("Pan panel: mode and pan shown, EQ rows hidden", col2.panMode.isVisible() && col2.pan.isVisible() && ! col2.q.isVisible());
        check1 ("  no curve group selector while nothing is assigned", ! plot.getGroupBar().isVisible());
        col2.panMode.setIndex (AssignSide);
        settle();
        check1 ("  band 2 -> Side: curve group selector appears", plot.getGroupBar().isVisible());
        check ("  ... focused on Side", (float) procA->uiCurveGroup, 2.0f, 0.0f);
        check1 ("  Pan values not editable for an assigned band", ! col2.pan.isEnabled());
        setP (bp (4, "on"), 1.0f); setP (bp (4, "freq"), 3000.0f); setP (bp (4, "gT"), 5.0f); setP (bp (4, "gN"), -2.0f);
        setP (bp (5, "on"), 1.0f); setP (bp (5, "freq"), 9000.0f); setP (bp (5, "gT"), 4.0f); setP (bp (5, "gN"), 4.0f);
        view.bands.getColumn (5).panMode.setIndex (AssignLeft);
        setP (bp (4, "pT"), -40.0f);
        settle();
        press (plot.getGroupButton (5));
        settle();
        check ("  View All", (float) procA->uiCurveGroup, 5.0f, 0.0f);
        runAudio (1.0);
        settle();
        savePng (*ed, File (prefix + "_pan.png"));
        press (plot.getGroupButton (0));
        settle();
        check ("  Main", (float) procA->uiCurveGroup, 0.0f, 0.0f);
        col2.panMode.setIndex (PanLR);
        view.bands.getColumn (5).panMode.setIndex (PanLR);
        settle();
        check1 ("  nothing assigned: selector gone", ! plot.getGroupBar().isVisible());
        press (view.bands.eqButton);
        settle();
        check1 ("EQ panel back", col2.q.isVisible() && ! col2.panMode.isVisible());
        press (view.bands.resetButton);
        settle();
        int on = 0;
        for (int b = 0; b < kNumBands; ++b)
            on += get (bp (b, "on")) > 0.5f ? 1 : 0;
        check ("Reset All: bands on", (float) on, 0.0f, 0.0f);
        check ("  band 4 gain back to 0", get (bp (4, "gT")), 0.0f, 0.0f);
    }

    // ================================================================ 5) curves follow the EQ, analyzer
    {
        setP (bp (3, "on"), 1.0f); setP (bp (3, "freq"), 1000.0f); setP (bp (3, "gT"), 9.0f); setP (bp (3, "gN"), -6.0f);
        settle();
        check ("curve: Transient at 1 kHz", plot.testCurveDb (kT, 1000.0f), 9.0f, 0.15f);
        check ("curve: Tonal at 1 kHz", plot.testCurveDb (kN, 1000.0f), -6.0f, 0.15f);
        setP (pid::sclT, 50.0f);
        settle();
        check ("curve: Transient with Scale 50 %", plot.testCurveDb (kT, 1000.0f), 4.5f, 0.15f);
        setP (pid::sclT, 100.0f);
        setP (bp (3, "on"), 0.0f); setP (bp (3, "gT"), 0.0f); setP (bp (3, "gN"), 0.0f);

        view.analyzerMenuChosen (100);       // Source All
        view.analyzerMenuChosen (112);       // Pre + Post
        runAudio (1.5);
        settle();
        check1 ("analyzer All, Pre + Post: both traces show the bass note", plot.testTrace (RingPreAll, 110.0f) > -40.0f && plot.testTrace (RingPostAll, 110.0f) > -40.0f);
        view.analyzerMenuChosen (101);       // Split
        check ("  choosing Split takes Pre + Post back to Post", get (pid::anRoute), 1.0f, 0.0f);
        runAudio (1.5);
        settle();
        const float tn = plot.testTrace (RingPostN, 110.0f), tt = plot.testTrace (RingPostT, 110.0f);
        check1 ("analyzer Split: the held bass note sits in Tonal, well above Transient", tn > -40.0f && tn - tt > 12.0f);
        press (view.analyzerButton);
        runAudio (0.3);
        settle();
        check1 ("analyzer off: nothing drawn", plot.testTrace (RingPostN, 110.0f) < -150.0f);
        press (view.analyzerButton);
        view.analyzerMenuChosen (140);
        check ("analyzer Freeze", get (pid::anFreeze), 1.0f, 0.0f);
        view.analyzerMenuChosen (140);
        view.zoomMenuChosen (10);
        check ("zoom list: +-6 dB", plot.rangeDb(), 6.0f, 0.0f);
        setP (bp (3, "on"), 1.0f); setP (bp (3, "gT"), 14.0f);
        press (view.zoomButton);
        check ("zoom fit with a +14 dB band: +-18 dB", plot.rangeDb(), 18.0f, 0.0f);
        setP (bp (3, "on"), 0.0f); setP (bp (3, "gT"), 0.0f);
    }

    // ================================================================ 6) masking detection against instance B
    {
        // this track: drums with a boost in the low mids, so it covers the pad on the other track there
        procA->presets.load (0);
        setP (bp (2, "on"), 1.0f); setP (bp (2, "freq"), 300.0f); setP (bp (2, "gT"), 0.0f); setP (bp (2, "gN"), 0.0f);
        const int plotH = plot.getGraphArea().toNearestInt().getHeight();
        press (view.maskButton);
        settle();
        check ("Masking button: masking on", get (pid::maskOn), 1.0f, 0.0f);
        check1 ("  control row comes down above the graph", plot.getMaskStrip().isVisible() && plot.getGraphArea().toNearestInt().getHeight() < plotH - 20);
        auto menu = plot.createReferenceMenu();
        StringArray items;
        for (PopupMenu::MenuItemIterator it (menu, true); it.next();)
            items.add (it.getItem().text);
        check1 ("  Reference list has the other instance by name", items.contains (procB->getDisplayName()) && ! items.contains (procA->getDisplayName()));
        runAudio (1.0, procB.get());
        settle();
        float sum = 0.0f;
        for (int b = 0; b < kMaskBands; ++b) sum += plot.testMaskRealtime (1, b);
        check ("  nothing shown before a Reference is chosen", sum, 0.0f, 0.0f);
        plot.referenceMenuChosen (3 + procB->getSlotIndex());
        check ("  choosing it sets the reference", get (pid::maskRef), (float) (procB->getSlotIndex() + 2), 0.0f);
        plot.getMaskTypeButton().setIndex (2);
        setP (pid::maskSens, 60.0f);
        runAudio (4.0, procB.get(), 2.0f);
        settle();
        auto bandAt = [] (float hz) { int best = 0; for (int b = 0; b < kMaskBands; ++b) if (std::abs (maskBandCentreHz (b) - hz) < std::abs (maskBandCentreHz (best) - hz)) best = b; return best; };
        auto meanIn = [&] (int post, float lo, float hi, bool hist)
        {
            float s = 0.0f; int n = 0;
            for (int b = bandAt (lo); b <= bandAt (hi); ++b, ++n)
                s += hist ? plot.testMaskHistogram (post, b) : plot.testMaskRealtime (post, b);
            return s / (float) jmax (1, n);
        };
        say ("  masking amounts (this masks reference), histogram pre EQ: 100-200 Hz " + String (meanIn (0, 100, 200, true), 2)
             + ", 200-600 Hz " + String (meanIn (0, 200, 600, true), 2) + ", 6-12 kHz " + String (meanIn (0, 6000, 12000, true), 2));
        const float preLowMid = meanIn (0, 200.0f, 600.0f, true);
        check1 ("  this track (drums + bass, +6 dB) masks the pad in the low mids: histogram", preLowMid > 0.2f);
        check1 ("  ... and right now too (realtime)", meanIn (1, 200.0f, 600.0f, false) > 0.1f);
        check ("  none where the pad has nothing (6-12 kHz)", meanIn (0, 6000.0f, 12000.0f, true), 0.0f, 0.02f);
        savePng (*ed, File (prefix + "_masking.png"));

        // the display: one row of colour, a column per pixel, stretched over the height of the graph
        {
            const auto& img = plot.testMaskImage();
            const auto& cols = plot.testMaskColumns (1);
            const int gw = roundToInt (plot.getGraphArea().getWidth());
            check1 ("  display: one colour per column over the whole height (a 1-pixel-high row, graph width)",
                    img.isValid() && img.getHeight() == 1 && img.getWidth() == gw && (int) cols.size() == gw);
            auto colAt = [&] (float hz) { return jlimit (0, gw - 1, roundToInt (plot.xForFreq (hz) - plot.getGraphArea().getX())); };
            // no band edges: neighbouring columns differ by a small fraction of what neighbouring bands differ by
            float maxColStep = 0.0f, maxBandStep = 0.0f;
            for (int x = 1; x < gw; ++x) maxColStep = jmax (maxColStep, std::abs (cols[(size_t) x] - cols[(size_t) x - 1]));
            for (int b = 1; b < kMaskBands; ++b) maxBandStep = jmax (maxBandStep, std::abs (plot.testMaskHistogram (1, b) - plot.testMaskHistogram (1, b - 1)));
            say ("  largest step between neighbouring bands " + String (maxBandStep, 3) + ", between neighbouring columns " + String (maxColStep, 3));
            check1 ("  display: no band edges (column steps under a fifth of the band steps)", maxBandStep > 0.1f && maxColStep < maxBandStep * 0.2f);
            // colour follows the amount: nothing where there is none, redder and more opaque where there is more
            int strongest = 0;
            for (int x = 0; x < gw; ++x) if (cols[(size_t) x] > cols[(size_t) strongest]) strongest = x;
            const auto hot = img.getPixelAt (strongest, 0), none = img.getPixelAt (colAt (9000.0f), 0);
            say ("  strongest column: amount " + String (cols[(size_t) strongest], 2) + ", colour " + hot.toDisplayString (true) + "; at 9 kHz: " + none.toDisplayString (true));
            check ("  display: no colour where nothing is masked (9 kHz, alpha)", none.getFloatAlpha(), 0.0f, 0.001f);
            check1 ("  display: the most masked column is a see-through red-pink (alpha 0.25 .. 0.55)",
                    hot.getFloatAlpha() > 0.25f && hot.getFloatAlpha() < 0.55f && hot.getRed() > hot.getBlue() && hot.getRed() > hot.getGreen() + 60);
            float topAlpha = 0.0f, topSat = 0.0f;
            for (int light = 0; light < 2; ++light)
            {
                topAlpha = jmax (topAlpha, EqPlot::maskColour (1.0f, light != 0).getFloatAlpha());
                topSat = jmax (topSat, EqPlot::maskColour (1.0f, light != 0).getSaturation());
            }
            say ("  strongest possible colour: alpha " + String (topAlpha, 2) + ", saturation " + String (topSat, 2));
            check1 ("  colour ramp: never more than about half opaque (max alpha <= 0.55), hot end toned down (saturation <= 0.65)",
                    topAlpha <= 0.55f && topAlpha >= 0.4f && topSat <= 0.65f);
            check1 ("  colour ramp: little and much still read apart (alpha at 1.0 at least twice that at 0.15)",
                    EqPlot::maskColour (1.0f, false).getFloatAlpha() >= 2.0f * EqPlot::maskColour (0.15f, false).getFloatAlpha()
                        && EqPlot::maskColour (1.0f, true).getFloatAlpha() >= 2.0f * EqPlot::maskColour (0.15f, true).getFloatAlpha());
            bool rampOk = EqPlot::maskColour (0.0f, false).getAlpha() == 0 && EqPlot::maskColour (0.0f, true).getAlpha() == 0;
            for (int light = 0; light < 2; ++light)
                for (float v = 0.05f; v <= 1.0f; v += 0.05f)
                {
                    const auto c0 = EqPlot::maskColour (v - 0.05f, light != 0), c1 = EqPlot::maskColour (v, light != 0);
                    rampOk = rampOk && c1.getAlpha() >= c0.getAlpha() && (v < 0.2f || c1.getRed() >= c0.getRed());
                }
            const auto lowC = EqPlot::maskColour (0.2f, false), highC = EqPlot::maskColour (1.0f, false);
            check1 ("  colour ramp: transparent at 0, then indigo -> magenta -> pink / red, growing steadily (both themes)",
                    rampOk && lowC.getBlue() > lowC.getRed() && highC.getRed() > highC.getBlue());
            // in the rendered editor the colour reaches from the top to the bottom of the graph in that column
            const auto shot = ed->createComponentSnapshot (ed->getLocalBounds(), true, 1.0f);
            const auto origin = ed->getLocalPoint (&plot, plot.getGraphArea().getPosition()).toInt();
            const int sx = origin.x + strongest, sx0 = origin.x + colAt (9000.0f);
            const int yTop = origin.y + 3, yBot = origin.y + roundToInt (plot.getGraphArea().getHeight()) - 4;
            const auto bg = paletteFor (currentTheme()).bg;
            auto tinted = [&] (Colour c) { return std::abs ((int) c.getRed() - (int) bg.getRed()) + std::abs ((int) c.getGreen() - (int) bg.getGreen()) + std::abs ((int) c.getBlue() - (int) bg.getBlue()) > 60; };
            say ("  rendered pixels: masked column top " + shot.getPixelAt (sx, yTop).toDisplayString (false) + ", bottom " + shot.getPixelAt (sx, yBot).toDisplayString (false)
                 + "; 9 kHz top " + shot.getPixelAt (sx0, yTop).toDisplayString (false) + "; background " + bg.toDisplayString (false));
            check1 ("  rendered: the masked column is coloured at the very top and at the very bottom of the graph", tinted (shot.getPixelAt (sx, yTop)) && tinted (shot.getPixelAt (sx, yBot)));
            check1 ("  rendered: the top of an unmasked column (9 kHz) is plain background", ! tinted (shot.getPixelAt (sx0, yTop)));
        }

        // the reference spectrum line: one smooth curve, no plateaus, steps or vertical jumps
        {
            const auto& rc = plot.testRefCurve();
            const float bottom = plot.testAnalyzerY (-96.0f);
            std::vector<float> ys;          // pixel heights of the visible part
            int first = -1;
            for (int i = 0; i < (int) rc.size(); ++i)
                if (rc[(size_t) i] > -96.0f) { if (first < 0) first = i; ys.push_back (plot.testAnalyzerY (rc[(size_t) i])); }
                else if (first >= 0) break;
            float maxStep = 0.0f, maxBend = 0.0f;
            int flat = 0, longestFlat = 0;
            for (size_t i = 1; i < ys.size(); ++i)
            {
                const float d = ys[i] - ys[i - 1];
                maxStep = jmax (maxStep, std::abs (d));
                if (i >= 2) maxBend = jmax (maxBend, std::abs (d - (ys[i - 1] - ys[i - 2])));
                flat = std::abs (d) < 0.02f ? flat + 1 : 0;
                longestFlat = jmax (longestFlat, flat);
            }
            float span = 0.0f;
            for (float y : ys) span = jmax (span, bottom - y);
            say ("  reference line: " + String ((int) ys.size()) + " visible points, height span " + String (span, 0) + " px, largest step between neighbouring points "
                 + String (maxStep, 2) + " px, largest change of slope " + String (maxBend, 2) + " px, longest level run " + String (longestFlat) + " points");
            check1 ("  reference line drawn over a good part of the graph", (int) rc.size() > 100 && (int) ys.size() > 100 && span > 100.0f);
            check1 ("  reference line: no vertical jumps (under 12 px between points 2 px apart)", maxStep < 12.0f);
            check1 ("  reference line: no corners (slope changes by under 2 px from one point to the next)", maxBend < 2.0f);
            check1 ("  reference line: no plateaus (never level for more than 8 points)", longestFlat <= 8);
        }

        // cut this track where they collide: post EQ masking drops below pre EQ, and what the EQ took away shows pale
        setP (bp (2, "gT"), -12.0f); setP (bp (2, "gN"), -12.0f); setP (bp (2, "qT"), 0.6f); setP (bp (2, "qN"), 0.6f);
        runAudio (5.0, procB.get(), 2.0f);
        settle();
        const float pre2 = meanIn (0, 200.0f, 600.0f, true), post2 = meanIn (1, 200.0f, 600.0f, true);
        say ("  after a -12 dB cut at 300 Hz: pre EQ " + String (pre2, 2) + ", post EQ " + String (post2, 2));
        check1 ("  after a -12 dB cut at 300 Hz: post EQ masking well below pre EQ", pre2 > 0.2f && post2 < pre2 * 0.6f);
        savePng (*ed, File (prefix + "_masking_cut.png"));
        {
            const auto& img = plot.testMaskImage();
            const auto& post = plot.testMaskColumns (1);
            const auto& pre = plot.testMaskColumns (0);
            int x = 0;      // the column where the EQ removed the most masking
            for (int k = 0; k < (int) post.size(); ++k) if (pre[(size_t) k] - post[(size_t) k] > pre[(size_t) x] - post[(size_t) x]) x = k;
            const auto c = img.getPixelAt (x, 0);
            say ("  column where the EQ removed the most: pre " + String (pre[(size_t) x], 2) + ", post " + String (post[(size_t) x], 2) + ", colour " + c.toDisplayString (true));
            check1 ("  display: what the EQ took away is still shown, pale (low saturation) instead of in the ramp colour",
                    pre[(size_t) x] - post[(size_t) x] > 0.2f && c.getFloatAlpha() > 0.15f
                        && c.getSaturation() < EqPlot::maskColour (pre[(size_t) x], true).getSaturation() * 0.75f);
        }

        press (plot.getMaskDirButton());
        check ("  direction button: Reference masks this track", get (pid::maskDir), 1.0f, 0.0f);
        runAudio (4.0, procB.get(), 2.0f);
        settle();
        const float revPre = meanIn (0, 200.0f, 600.0f, true);
        say ("  reference masks this: histogram pre EQ 200-600 Hz " + String (revPre, 2) + ", post EQ " + String (meanIn (1, 200, 600, true), 2));
        check1 ("  ... this louder track is masked far less by the pad than it masks the pad (pre EQ)", revPre < pre2 * 0.6f);
        press (plot.getMaskDirButton());

        plot.getMaskTypeButton().setIndex (0);
        runAudio (1.0, procB.get(), 2.0f);
        settle();
        check1 ("  Realtime: colour bands from the current amounts", plot.testMaskImage().isValid());
        plot.getMaskTypeButton().setIndex (1);
        runAudio (1.0, procB.get(), 2.0f);
        settle();
        check1 ("  Histogram: colour bands from the averaged amounts", plot.testMaskImage().isValid());
        plot.getMaskTypeButton().setIndex (2);

        setP (pid::maskSens, 1.0f);
        runAudio (3.0, procB.get(), 2.0f);
        settle();
        const float lowSens = meanIn (0, 200.0f, 600.0f, true);
        check1 ("  Sensitivity 1 %: far less shown than at 60 %", lowSens < pre2 * 0.5f);
        setP (pid::maskSens, 60.0f);

        // the reference track stops (transport stopped / deleted): the display empties, nothing breaks
        runAudio (1.5);
        settle();
        check ("  reference stops playing: realtime display empties", meanIn (1, 200.0f, 600.0f, false), 0.0f, 0.02f);
        const String nameB = procB->getDisplayName();
        procB.reset();
        runAudio (0.5);
        settle();
        check1 ("  reference instance deleted: no reference, editor still running", plot.getMaskRefButton().getButtonText() != nameB);
        check1 ("  ... and no colour bands", ! plot.testMaskImage().isValid());
        procB = std::make_unique<FxAudioProcessor>();
        procB->setPlayConfigDetails (2, 2, sr, block);
        procB->prepareToPlay (sr, block);
        procB->setInstanceName ("Pad Bus");
        runAudio (2.0, procB.get(), 2.0f);
        settle();
        check1 ("  a new instance in its place is picked up under its own name", plot.getMaskRefButton().getButtonText() == "Pad Bus");
        check1 ("  ... and masking shows again", meanIn (1, 200.0f, 600.0f, false) + meanIn (0, 200.0f, 600.0f, false) > 0.05f);

        // session reload: the reference is found again by name
        MemoryBlock mb;
        procA->getStateInformation (mb);
        setP (pid::maskRef, 0.0f);
        procA->setStateInformation (mb.getData(), (int) mb.getSize());
        check ("  state reload: reference found again by its name", get (pid::maskRef), (float) (procB->getSlotIndex() + 2), 0.0f);

        press (view.maskButton);
        settle();
        check1 ("Masking off: control row gone", ! plot.getMaskStrip().isVisible());
        procA->presets.load (0);
    }

    // ================================================================ 7) master: meters, clip, solo, tracking bypass
    {
        for (int k = 0; k < 2; ++k)
        {
            const auto c0 = view.master.getClipArea (k).getCentre().toFloat();
            view.master.mouseDown (mk (view.master, c0, c0, 1, false, left));     // clear what the louder masking runs left
        }
        runAudio (1.0, procB.get());
        settle();
        check1 ("meters: Transient and Tonal both show level", view.master.testPeak (kT) > -40.0f && view.master.testPeak (kN) > -40.0f);
        check1 ("  RMS below peak", view.master.testRms (kT) < view.master.testPeak (kT) + 0.5f);
        check1 ("  no clip", ! view.master.testClip (kT) && ! view.master.testClip (kN));
        setP (pid::outT, 24.0f);
        runAudio (1.0);
        settle();
        check1 ("  +24 dB on Transient: clip indicator lights", view.master.testClip (kT));
        setP (pid::outT, 0.0f);
        runAudio (1.0);
        settle();
        check1 ("  ... and stays lit", view.master.testClip (kT));
        const auto cb = view.master.getClipArea (kT).getCentre().toFloat();
        view.master.mouseDown (mk (view.master, cb, cb, 1, false, left));
        runAudio (0.3);
        settle();
        check1 ("  a click clears it", ! view.master.testClip (kT));

        press (view.master.soloT);
        check ("Solo T button", get (pid::solo), 1.0f, 0.0f);
        press (view.master.soloN);
        check ("Solo Tn button", get (pid::solo), 2.0f, 0.0f);
        press (view.master.soloN);
        check ("  again: off", get (pid::solo), 0.0f, 0.0f);
        press (view.master.panModeButton);
        check ("PAN label button: M/S", get (pid::mpmode), 1.0f, 0.0f);
        press (view.master.panModeButton);
        view.master.gdMenuChosen (2);
        check ("Global Dyn menu: Transient", get (pid::gdOn), (float) TriTransient, 0.0f);
        view.master.gdMenuChosen (1);

        const int lat = procA->getLatencySamples();
        runAudio (4.0);
        settle();
        const float rmsBefore = view.master.testRms (0);
        check1 ("before Tracking Bypass: meters and Match read the audio", rmsBefore > -60.0f && view.master.matchButton.isEnabled());
        press (view.master.tracking);
        settle();
        check ("Tracking Bypass button: this instance reports latency", (float) procA->getLatencySamples(), 0.0f, 0.0f);
        check ("  the other instance too", (float) procB->getLatencySamples(), 0.0f, 0.0f);
        check ("  the other instance's parameter follows", procB->apvts.getParameter (pid::trkbyp)->getValue(), 1.0f, 0.0f);
        {
            AudioBuffer<float> buf (2, block), ref (2, block);
            MidiBuffer midi;
            for (int c = 0; c < 2; ++c) buf.copyFrom (c, 0, sigA, c, 3584, block);
            procB->processBlock (buf, midi);          // the 5 ms fade from the processed signal to the input
            for (int c = 0; c < 2; ++c) buf.copyFrom (c, 0, sigA, c, 4096, block);
            ref.makeCopyOf (buf);
            procB->processBlock (buf, midi);
            float diff = 0.0f;
            for (int c = 0; c < 2; ++c)
                for (int i = 0; i < block; ++i)
                    diff = jmax (diff, std::abs (buf.getSample (c, i) - ref.getSample (c, i)));
            check ("  the other instance passes audio through untouched", diff, 0.0f, 0.0f);
        }
        check1 ("  latency label says so", view.latencyLabel.getText().contains ("Tracking Bypass"));
        // audio goes on through the bypassed instance: nothing is processed, so nothing may be shown as if it were
        {
            const float outBefore = get (pid::outT);
            runAudio (1.0);
            settle();
            check1 ("  with audio running: Match has nothing to compare, its button is off", ! view.master.matchButton.isEnabled() && view.master.matchButton.getButtonText() == "-");
            view.master.matchButton.onClick();
            check ("  ... and does nothing", get (pid::outT), outBefore, 0.0f);
            check1 ("  ... the meters have fallen (" + String (view.master.testRms (0), 1) + " dB)", view.master.testRms (0) < rmsBefore - 10.0f);
        }
        press (view.master.tracking);
        settle();
        check ("  again: latency back on this instance", (float) procA->getLatencySamples(), (float) lat, 0.0f);
        check ("  and on the other", (float) procB->getLatencySamples(), (float) lat, 0.0f);
    }

    // ================================================================ 8) presets, A/B, state
    {
        const auto names = procA->presets.getNames();
        check1 ("presets: None first, 10-20 factory presets", names[0] == "None" && procA->presets.getNumFactory() >= 10 && procA->presets.getNumFactory() <= 21);
        procA->presets.load (1);
        settle();
        check ("factory preset 2 (Kick): Source = Kick", get (pid::source), 2.0f, 0.0f);
        check ("  band 1 on with +5 dB on Transient only", get (bp (1, "gT")) - get (bp (1, "gN")), 5.0f, 0.01f);
        check1 ("  preset box shows it", view.presetBox.getText() == names[1]);
        setP (pid::srclock, 1.0f);
        procA->presets.load (7);
        check ("Source Lock: loading a Vocal preset keeps Source = Kick", get (pid::source), 2.0f, 0.0f);
        setP (pid::srclock, 0.0f);
        setP (pid::maskOn, 1.0f); setP (pid::eqbyp, 1.0f);
        procA->presets.load (0);
        check ("None: bands off again", get (bp (1, "on")), 0.0f, 0.0f);
        check ("  presets leave Masking / EQ Bypass alone", get (pid::maskOn) + get (pid::eqbyp), 2.0f, 0.0f);
        setP (pid::maskOn, 0.0f); setP (pid::eqbyp, 0.0f);

        setP (bp (3, "on"), 1.0f); setP (bp (3, "gT"), 4.5f); setP (pid::sep, 66.0f);
        check1 ("save a user preset (temp folder)", procA->presets.saveUser ("UiShot test") && testRoot.getChildFile ("Presets/UiShot test.xml").existsAsFile());
        procA->presets.load (0);
        procA->presets.load (procA->presets.getNames().indexOf ("UiShot test"));
        check ("  loading it back: band 3 Transient gain", get (bp (3, "gT")), 4.5f, 0.001f);
        check ("  Separation", get (pid::sep), 66.0f, 0.01f);
        const File exported = testRoot.getChildFile ("exported.xml");
        check1 ("Save to file / Load from file", procA->presets.saveToFile (exported) && (procA->presets.load (0), procA->presets.loadFromFile (exported)) && std::abs (get (bp (3, "gT")) - 4.5f) < 0.001f);
        testRoot.getChildFile ("Presets/UiShot test.xml").deleteFile();
        check1 ("Import copies into the user folder and loads", procA->presets.importFile (exported) && testRoot.getChildFile ("Presets/exported.xml").existsAsFile());
        auto sm = view.createSaveMenu();
        int nItems = 0;
        for (PopupMenu::MenuItemIterator it (sm, true); it.next();) ++nItems;
        check1 ("Save menu: Save / Save as / Save to file / Load / Import", nItems >= 5);

        procA->presets.load (0);
        settle();
        setP (bp (3, "on"), 1.0f); setP (bp (3, "gT"), 3.0f);
        press (view.copyButton);          // A -> B
        setP (bp (3, "gT"), -7.0f);              // A now differs
        press (view.bButton);
        settle();
        check ("A/B: B holds the copied setting", get (bp (3, "gT")), 3.0f, 0.001f);
        press (view.aButton);
        settle();
        check ("  A holds its own", get (bp (3, "gT")), -7.0f, 0.001f);

        // state round trip into a fresh instance, including what the editor keeps
        setP (pid::source, 9.0f); setP (bp (3, "atN"), 40.0f); setP (pid::gd ("kn", kT), 21.0f); setP (pid::anSrc, 3.0f);
        procA->uiZoom = 1; procA->uiPanel = 1; procA->uiDynOpen = 8;
        procA->setInstanceName ("Drum Bus");
        MemoryBlock mb;
        procA->getStateInformation (mb);
        auto procC = std::make_unique<FxAudioProcessor>();
        procC->setStateInformation (mb.getData(), (int) mb.getSize());
        int mism = 0;
        for (auto* p : procA->getParameters())
            if (auto* rp = dynamic_cast<RangedAudioParameter*> (p))
                if (rp->getParameterID() != pid::maskRef
                    && std::abs (rp->getValue() - procC->apvts.getParameter (rp->getParameterID())->getValue()) > 1.0e-6f)
                    ++mism;
        check ("state round trip: parameter mismatches", (float) mism, 0.0f, 0.0f);
        check1 ("  zoom, panel, open popouts, instance name restored",
                procC->uiZoom == 1 && procC->uiPanel == 1 && procC->uiDynOpen == 8 && procC->getInstanceName() == "Drum Bus");

        // a state from an older version without some parameters: those load at their defaults, not at what
        // the instance happened to have
        auto xml = AudioProcessor::getXmlFromBinary (mb.getData(), (int) mb.getSize());
        int removed = 0;
        if (xml != nullptr)
            if (auto* st = xml->getChildByName (procA->apvts.state.getType()))
                for (auto* id : { "b3_atN", "gd_knT" })
                    for (auto* e = st->getFirstChildElement(); e != nullptr; e = e->getNextElement())
                        if (e->getStringAttribute ("id") == id) { st->removeChildElement (e, true); ++removed; break; }
        MemoryBlock old;
        if (xml != nullptr)
            AudioProcessor::copyXmlToBinary (*xml, old);
        procC->setStateInformation (old.getData(), (int) old.getSize());
        auto getC = [&] (const String& id) { auto* p = procC->apvts.getParameter (id); return p->convertFrom0to1 (p->getValue()); };
        check ("state without two parameters (removed)", (float) removed, 2.0f, 0.0f);
        check ("  missing Attack loads as Auto", getC ("b3_atN"), 0.0f, 0.0f);
        check ("  missing Knee loads as 6 dB", getC ("gd_knT"), 6.0f, 0.001f);
        check ("  the rest loads", getC (pid::source), 9.0f, 0.0f);
        procC.reset();
        procA->uiZoom = 1; procA->uiPanel = 0; procA->uiDynOpen = 0;
        procA->presets.load (0);
        setP (pid::anSrc, 1.0f);
    }

    // ================================================================ band solo: only the band's range is heard
    {
        procA->presets.load (0);
        setP (bp (3, "on"), 1.0f); setP (bp (3, "freq"), 1000.0f); setP (bp (3, "qT"), 4.0f); setP (bp (3, "qN"), 4.0f);
        const int n = (int) sr * 2;
        auto level = [&] (bool solo, double hz)
        {
            procA->soloBand.store (solo ? 3 : -1);
            procA->soloBandSrc.store (TriBoth);
            procA->prepareToPlay (sr, block);
            AudioBuffer<float> buf (2, block);
            MidiBuffer midi;
            double re = 0.0, im = 0.0;
            int count = 0;
            for (int pos = 0; pos + block <= n; pos += block)
            {
                for (int i = 0; i < block; ++i)
                {
                    const double t = (pos + i) / sr;
                    const float v = (float) (0.2 * std::sin (2.0 * MathConstants<double>::pi * 100.0 * t) + 0.2 * std::sin (2.0 * MathConstants<double>::pi * 1000.0 * t));
                    buf.setSample (0, i, v);
                    buf.setSample (1, i, v);
                }
                procA->processBlock (buf, midi);
                if (pos > (int) sr)
                    for (int i = 0; i < block; ++i, ++count)
                    {
                        const double t = (pos + i) / sr;
                        re += buf.getSample (0, i) * std::cos (2.0 * MathConstants<double>::pi * hz * t);
                        im += buf.getSample (0, i) * std::sin (2.0 * MathConstants<double>::pi * hz * t);
                    }
            }
            return (float) (20.0 * std::log10 (2.0 * std::sqrt (re * re + im * im) / count + 1.0e-12));
        };
        const float in1k = level (false, 1000.0), in100 = level (false, 100.0);
        const float so1k = level (true, 1000.0), so100 = level (true, 100.0);
        check ("band solo at 1 kHz (Q 4): the 1 kHz tone passes", so1k - in1k, 0.0f, 0.3f);
        check1 ("  the 100 Hz tone is cut by more than 30 dB (" + String (so100 - in100, 1) + " dB)", so100 - in100 < -30.0f);
        procA->soloBand.store (-1);
        procA->presets.load (0);
        procA->prepareToPlay (sr, block);
    }

    // ================================================================ 9) bursty host: displays hold still between bursts
    {
        const int n = (int) (sr * 4.0);
        AudioBuffer<float> tone (2, n);
        for (int i = 0; i < n; ++i)
            for (int c = 0; c < 2; ++c)
                tone.setSample (c, i, 0.25f * (float) std::sin (2.0 * MathConstants<double>::pi * 1000.0 * i / sr));
        std::vector<float> meterSeen, specSeen;
        AudioBuffer<float> buf (2, block);
        MidiBuffer midi;
        const int burstMs = (int) (4.0 * block * 1000.0 / sr);
        int pos = 0, burst = 0;
        while (pos + 4 * block <= n)
        {
            for (int b = 0; b < 4; ++b, pos += block)
            {
                for (int c = 0; c < 2; ++c) buf.copyFrom (c, 0, tone, c, pos, block);
                procA->processBlock (buf, midi);
            }
            // several display frames pass before the next burst arrives
            for (int f = 0; f < 3; ++f)
            {
                MessageManager::getInstance()->runDispatchLoopUntil (burstMs / 3);
                if (++burst > 40 * 3)
                {
                    meterSeen.push_back (view.master.testPeak (kN));
                    specSeen.push_back (plot.testTrace (RingPostN, 1000.0f));
                }
            }
        }
        auto range = [] (const std::vector<float>& v) { return v.empty() ? 99.0f : *std::max_element (v.begin(), v.end()) - *std::min_element (v.begin(), v.end()); };
        check ("bursty host: Tonal meter holds still (range dB)", range (meterSeen), 0.0f, 0.3f);
        check ("bursty host: spectrum at the tone holds still (range dB)", range (specSeen), 0.0f, 0.8f);
    }

    // ================================================================ 10) themes, UI scale
    {
        auto& gear = view.gearButton;
        check1 ("gear button at the top right", gear.isVisible() && gear.getRight() > view.getWidth() - 20 && gear.getY() < 12);
        auto menu = view.createSettingsMenu();
        StringArray items;
        for (PopupMenu::MenuItemIterator it (menu, true); it.next();)
            items.add (it.getItem().text);
        check1 ("settings menu: Sakura, Dark, scales", items.contains ("Sakura") && items.contains ("Dark") && items.contains ("125 %"));

        // a second editor (another instance's window) must follow
        std::unique_ptr<AudioProcessorEditor> edB (procB->createEditor());
        view.settingsMenuChosen (2);
        settle();
        auto img = ed->createComponentSnapshot (ed->getLocalBounds(), true, 1.0f);
        auto imgB = edB->createComponentSnapshot (edB->getLocalBounds(), true, 1.0f);
        check1 ("Dark: this window redrawn", sameColour (img.getPixelAt (4, 4), paletteFor (ThemeId::Dark).bar));
        check1 ("  the other open window too", sameColour (imgB.getPixelAt (4, 4), paletteFor (ThemeId::Dark).bar));
        check1 ("  saved (temp settings file)", savedTheme() == ThemeId::Dark && testRoot.getChildFile ("test.settings").existsAsFile());

        const int w0 = ed->getWidth(), h0 = ed->getHeight();
        view.settingsMenuChosen (12);     // 125 %
        settle();
        check ("UI scale 125 %: window width", (float) ed->getWidth(), (float) w0 * 1.25f, 1.0f);
        check ("  window height", (float) ed->getHeight(), (float) h0 * 1.25f, 1.0f);
        check ("  the other window too", (float) edB->getWidth(), (float) w0 * 1.25f, 1.0f);
        savePng (*ed, File (prefix + "_scale125_dark.png"));
        view.settingsMenuChosen (11);     // 100 %
        settle();
        check ("  100 % again", (float) ed->getWidth(), (float) w0, 1.0f);
        edB.reset();

        ed->setSize (FxAudioProcessorEditor::kMinW, FxAudioProcessorEditor::kMinH);
        settle();
        runAudio (0.5);
        savePng (*ed, File (prefix + "_min_size_dark.png"));
        ed->setSize (w0, h0);
        settle();
    }

    // ================================================================ 11) pictures for the documentation
    auto showcase = [&]
    {
        procA->presets.load (0);
        plot.mouseExit (mk (plot, {}, {}, 0, false, ModifierKeys()));
        setP (pid::source, 1.0f);
        setP (bp (0, "on"), 1.0f); setP (bp (0, "freq"), 35.0f); setP (bp (0, "freq2"), 35.0f); setP (bp (0, "slope"), 2.0f);
        setP (bp (1, "on"), 1.0f); setP (bp (1, "freq"), 75.0f); setP (bp (1, "gT"), 6.0f); setP (bp (1, "gN"), 0.0f);
        setP (bp (2, "on"), 1.0f); setP (bp (2, "freq"), 320.0f); setP (bp (2, "gT"), -1.0f); setP (bp (2, "gN"), -5.5f); setP (bp (2, "qT"), 1.4f); setP (bp (2, "qN"), 1.4f);
        setP (bp (4, "on"), 1.0f); setP (bp (4, "freq"), 2600.0f); setP (bp (4, "gT"), 4.5f); setP (bp (4, "gN"), 4.5f); setP (bp (4, "qT"), 0.9f); setP (bp (4, "qN"), 0.9f);
        setP (bp (4, "dyn"), (float) TriBoth); setP (bp (4, "rT"), -6.0f); setP (bp (4, "rN"), -6.0f); setP (bp (4, "thT"), -40.0f); setP (bp (4, "thN"), -40.0f);
        setP (bp (6, "on"), 1.0f); setP (bp (6, "freq"), 9000.0f); setP (bp (6, "gT"), 5.0f); setP (bp (6, "gN"), -2.0f);
        setP (pid::anSrc, 1.0f); setP (pid::anRoute, 1.0f);
        procA->uiZoom = 1;
    };
    // (at a level that does not go over, and with the clip lamps of the tests before put out)
    auto calm = [&] (double seconds)
    {
        for (int s = 0; s < 2; ++s) clickOn (view.master, view.master.getClipArea (s).getCentre().toFloat());
        runAudio (0.3, procB.get(), 0.5f);
        for (int s = 0; s < 2; ++s) clickOn (view.master, view.master.getClipArea (s).getCentre().toFloat());
        runAudio (seconds, procB.get(), 0.5f);
        settle();
    };
    showcase();
    calm (3.0);
    savePng (*ed, File (prefix + "_dark.png"), 2.0f);
    check ("curve: HP at 35 Hz, 24 dB/oct reads -19.4 dB at 20 Hz (Tonal)", plot.testCurveDb (kN, 20.0f), -19.4f, 0.6f);

    // masking pictures: this track (drums + bass, with a cut in the low mids) against the pad, three analysis types
    auto maskingPictures = [&] (const String& theme)
    {
        showcase();
        setP (pid::maskOn, 1.0f); setP (pid::maskRef, (float) (procB->getSlotIndex() + 2)); setP (pid::maskSens, 60.0f); setP (pid::maskDir, 0.0f);
        setP (bp (2, "gT"), -8.0f); setP (bp (2, "gN"), -8.0f); setP (bp (2, "qT"), 0.7f); setP (bp (2, "qN"), 0.7f);
        const char* names[3] = { "realtime", "histogram", "both" };
        for (int t = 0; t < 3; ++t)
        {
            setP (pid::maskType, (float) t);
            runAudio (t == 0 ? 5.0 : 1.5, procB.get(), 2.0f);
            settle();
            savePng (*ed, File (prefix + "_masking_" + theme + "_" + names[t] + ".png"), 2.0f);
        }
        setP (pid::maskOn, 0.0f);
        showcase();
    };
    maskingPictures ("dark");
    view.settingsMenuChosen (1);
    settle();
    {
        auto img = ed->createComponentSnapshot (ed->getLocalBounds(), true, 1.0f);
        check1 ("Sakura again: redrawn and saved", sameColour (img.getPixelAt (4, 4), paletteFor (ThemeId::Sakura).bar) && savedTheme() == ThemeId::Sakura);
    }
    calm (2.0);
    savePng (*ed, File (prefix + "_sakura.png"), 2.0f);

    // the 1.1.0 listening aids in one picture: Delta on (its button lit), the Match reading under OUTPUT
    press (view.master.delta);
    view.master.delta.setState (Button::buttonNormal);          // (as it looks once the mouse has left it)
    calm (4.0);
    savePng (*ed, File (prefix + "_delta.png"), 2.0f);
    check1 ("picture with Delta on: the Match reading is shown", get (pid::delta) > 0.5f && view.master.testMatchValid());
    press (view.master.delta);
    check ("  Delta off again afterwards", get (pid::delta), 0.0f, 0.0f);

    maskingPictures ("sakura");

    // ================================================================ 1.1.0: regressions found in review
    {
        MidiBuffer midi;
        auto fresh = [&]
        {
            auto p = std::make_unique<FxAudioProcessor>();
            p->setPlayConfigDetails (2, 2, sr, block);
            p->prepareToPlay (sr, block);
            return p;
        };
        auto feed = [&] (FxAudioProcessor& p, AudioBuffer<float>& buf, int from)
        {
            for (int c = 0; c < 2; ++c) buf.copyFrom (c, 0, sigA, c, from, block);
            p.processBlock (buf, midi);
        };
        auto peakOf = [] (const AudioBuffer<float>& b)
        {
            float pk = 0.0f;
            for (int c = 0; c < b.getNumChannels(); ++c)
                for (int i = 0; i < b.getNumSamples(); ++i)
                {
                    const float v = b.getSample (c, i);
                    pk = std::isfinite (v) ? jmax (pk, std::abs (v)) : 1.0e9f;
                }
            return pk;
        };

        // one NaN / Inf sample from the plug-in before this one must not silence the track for good
        {
            auto p = fresh();
            AudioBuffer<float> buf (2, block);
            for (int k = 0; k < 40; ++k)
            {
                for (int c = 0; c < 2; ++c) buf.copyFrom (c, 0, sigA, c, k * block, block);
                if (k == 10) { buf.setSample (0, 7, std::numeric_limits<float>::quiet_NaN()); buf.setSample (1, 9, std::numeric_limits<float>::infinity()); buf.setSample (0, 20, 1.0e30f); }
                p->processBlock (buf, midi);
            }
            float worst = 0.0f;
            for (int k = 40; k < 60; ++k)
            {
                feed (*p, buf, k * block);
                worst = jmax (worst, peakOf (buf));
            }
            check1 ("a NaN and an Inf input sample: the output is finite and audible again afterwards", worst > 0.01f && worst < 4.0f);
        }

        // reset() (what an Audio Unit host calls when the transport restarts) empties the look-ahead and the filters
        {
            auto p = fresh();
            p->apvts.getParameter (bp (3, "on"))->setValueNotifyingHost (1.0f);
            AudioBuffer<float> buf (2, block);
            for (int k = 0; k < 30; ++k)
                feed (*p, buf, k * block);
            p->reset();
            buf.clear();
            p->processBlock (buf, midi);
            check ("reset(): nothing of the audio before it comes out afterwards (peak)", peakOf (buf), 0.0f, 1.0e-9f);
        }

        // A/B compares the sound settings; bypass, solo, the analyzer and masking view stay as they are
        {
            auto p = fresh();
            auto setQ = [&] (const String& id, float v) { auto* q = p->apvts.getParameter (id); q->setValueNotifyingHost (q->convertTo0to1 (v)); };
            auto getQ = [&] (const String& id) { auto* q = p->apvts.getParameter (id); return q->convertFrom0to1 (q->getValue()); };
            setQ (bp (3, "gT"), 3.0f);
            p->copyActiveToOther();
            setQ (bp (3, "gT"), -7.0f);
            setQ (pid::bypass, 1.0f); setQ (pid::anSrc, 3.0f); setQ (pid::maskOn, 1.0f); setQ (pid::solo, 2.0f);
            setQ (pid::maskRef, (float) (procB->getSlotIndex() + 2));
            p->setTrackingBypass (true);
            MessageManager::getInstance()->runDispatchLoopUntil (20);
            p->selectSlot (1);
            MessageManager::getInstance()->runDispatchLoopUntil (20);
            check ("A/B with view settings changed: B has its sound setting", getQ (bp (3, "gT")), 3.0f, 0.001f);
            check1 ("  Bypass, Solo, Analyzer source, Masking and its reference are left alone",
                    getQ (pid::bypass) > 0.5f && roundToInt (getQ (pid::anSrc)) == 3 && getQ (pid::maskOn) > 0.5f && roundToInt (getQ (pid::solo)) == 2
                        && roundToInt (getQ (pid::maskRef)) == procB->getSlotIndex() + 2);
            check1 ("  Tracking Bypass of the session is not switched off by pressing B", Registry::get().isTrackingBypassed());
            p->selectSlot (0);
            check ("  back to A: its sound setting", getQ (bp (3, "gT")), -7.0f, 0.001f);
            p->setTrackingBypass (false);
            MessageManager::getInstance()->runDispatchLoopUntil (20);
            check1 ("  (tracking bypass off again for the rest of the tests)", ! Registry::get().isTrackingBypassed() && procA->getLatencySamples() > 0);
        }

        // closing the editor in the middle of a Ctrl+Alt (solo) drag must not leave the band solo on
        {
            auto p = fresh();
            p->apvts.getParameter (bp (3, "on"))->setValueNotifyingHost (1.0f);
            {
                std::unique_ptr<AudioProcessorEditor> e2 (p->createEditor());
                auto& v2 = dynamic_cast<FxAudioProcessorEditor*> (e2.get())->getView();
                v2.runTimerNow();
                const auto h = v2.plot.handlePos (3, kT);
                v2.plot.mouseDown (mk (v2.plot, h, h, 1, false, withMods (ModifierKeys::commandModifier | ModifierKeys::altModifier)));
                check ("solo drag: band 3 soloed while the mouse is down", (float) p->soloBand.load(), 3.0f, 0.0f);
            }
            check ("  editor closed mid-drag: the solo is released", (float) p->soloBand.load(), -1.0f, 0.0f);
        }

        // the mouse wheel is its own undo step (it used to be added to the step before it)
        {
            procA->presets.load (0);
            settle();
            clickOn (plot, at (1000.0f, 3.0f));
            int nb = -1;
            for (int b = 1; b <= 6 && nb < 0; ++b)
                if (get (bp (b, "on")) > 0.5f) nb = b;
            const float q0 = nb > 0 ? get (bp (nb, "qT")) : 0.0f;
            MouseWheelDetails wheel;
            wheel.deltaX = 0.0f; wheel.deltaY = 1.0f; wheel.isReversed = false; wheel.isSmooth = false; wheel.isInertial = false;
            if (nb > 0)
            {
                const auto h = plot.handlePos (nb, kT);
                plot.mouseWheelMove (mk (plot, h, h, 0, false, ModifierKeys()), wheel);
                plot.mouseWheelMove (mk (plot, h, h, 0, false, ModifierKeys()), wheel);
            }
            const float q1 = nb > 0 ? get (bp (nb, "qT")) : 0.0f;
            view.undoButton.onClick();
            settle();
            check1 ("click creates a band, wheel changes its Q", nb > 0 && q1 > q0 * 1.2f);
            check1 ("  Undo takes back the wheel only: Q as before, the band still there",
                    nb > 0 && std::abs (get (bp (nb, "qT")) - q0) < 0.001f && get (bp (nb, "on")) > 0.5f);
            view.undoButton.onClick();
            settle();
            check1 ("  Undo again: the band is gone", nb > 0 && get (bp (nb, "on")) < 0.5f);
            procA->presets.load (0);
            settle();
        }

        // the Global Dynamics popout is kept with the session like the band popouts
        {
            auto p = fresh();
            p->uiGdOpen = true;
            MemoryBlock mb;
            p->getStateInformation (mb);
            auto q = fresh();
            q->setStateInformation (mb.getData(), (int) mb.getSize());
            check1 ("state: the Global Dynamics popout is restored", q->uiGdOpen);
        }

        // a reference picked by hand is not replaced later by the one the session remembered by name
        {
            MemoryBlock mb;
            procA->getStateInformation (mb);
            auto xml = AudioProcessor::getXmlFromBinary (mb.getData(), (int) mb.getSize());
            MemoryBlock named;
            if (xml != nullptr)
            {
                xml->setAttribute ("maskRefName", "Ghost Track");
                AudioProcessor::copyXmlToBinary (*xml, named);
                procA->setStateInformation (named.getData(), (int) named.getSize());
            }
            plot.referenceMenuChosen (3 + procB->getSlotIndex());
            auto ghost = fresh();
            ghost->setInstanceName ("Ghost Track");
            procA->resolvePendingReference();
            check ("reference picked by hand stays when the track the session named shows up later",
                   get (pid::maskRef), (float) (procB->getSlotIndex() + 2), 0.0f);
            setP (pid::maskRef, 0.0f);
        }

        // ---------------------------------------------------------------- 1.1.0 features
        // Delta: the button drives the parameter, presets and A/B leave it alone, an older session loads it off
        {
            procA->presets.load (0);
            settle();
            press (view.master.delta);
            check ("Delta button switches the Delta parameter on", get (pid::delta), 1.0f, 0.0f);
            check1 ("  hint bar explains it", view.hintFor (&view.master.delta).contains ("Delta"));
            procA->presets.load (1);
            check ("  loading a preset leaves Delta as it is", get (pid::delta), 1.0f, 0.0f);
            MemoryBlock mb;
            procA->getStateInformation (mb);
            auto q = fresh();
            q->setStateInformation (mb.getData(), (int) mb.getSize());
            check ("  state round trip: Delta restored", q->apvts.getParameter (pid::delta)->getValue(), 1.0f, 0.0f);
            // the same state as 1.0.0 wrote it: no Delta parameter, no Global Dynamics popout attribute
            auto xml = AudioProcessor::getXmlFromBinary (mb.getData(), (int) mb.getSize());
            int removed = 0;
            if (xml != nullptr)
            {
                xml->removeAttribute ("uiGdOpen");
                if (auto* st = xml->getChildByName (procA->apvts.state.getType()))
                    for (auto* e = st->getFirstChildElement(); e != nullptr; e = e->getNextElement())
                        if (e->getStringAttribute ("id") == "delta") { st->removeChildElement (e, true); ++removed; break; }
                MemoryBlock old;
                AudioProcessor::copyXmlToBinary (*xml, old);
                q->setStateInformation (old.getData(), (int) old.getSize());
            }
            check1 ("  a 1.0.0 state (no Delta in it) loads with Delta off and every other value as saved",
                    removed == 1 && q->apvts.getParameter (pid::delta)->getValue() < 0.5f
                        && std::abs (q->apvts.getParameter (bp (1, "gT"))->getValue() - param (bp (1, "gT"))->getValue()) < 1.0e-6f);
            press (view.master.delta);
            check ("  second press: off again", get (pid::delta), 0.0f, 0.0f);
            procA->presets.load (0);
            settle();
        }

        // Level Match: the button shows what the EQ does to the loudness and takes it out of the Output gains
        {
            procA->presets.load (0);
            setP (bp (1, "on"), 1.0f); setP (bp (1, "freq"), 300.0f); setP (bp (1, "gT"), 9.0f); setP (bp (1, "gN"), 9.0f);   // low shelf
            setP (pid::outT, 2.0f); setP (pid::outN, -1.0f);
            settle();
            runAudio (8.0);
            settle();
            const float shown = view.master.testMatchDb();
            check1 ("Level Match: reading while audio runs (a +9 dB low shelf and unequal outputs make it louder)",
                    view.master.testMatchValid() && view.master.matchButton.isEnabled() && shown > 1.0f);
            check1 ("  the button text is that value", view.master.matchButton.getButtonText().contains (String (shown, 1)));
            view.mouseDown (mk (view.master.matchButton, { 5.0f, 5.0f }, { 5.0f, 5.0f }, 1, false, left));      // a click: its own undo step
            view.master.matchButton.onClick();
            view.mouseUp (mk (view.master.matchButton, { 5.0f, 5.0f }, { 5.0f, 5.0f }, 1, false, left));
            settle();
            check ("  pressed: Output T moved by minus the reading", get (pid::outT), 2.0f - shown, 0.02f);
            check ("  Output Tn moved by the same amount (the balance stays)", get (pid::outN), -1.0f - shown, 0.02f);
            view.master.matchButton.onClick();
            check ("  a second press straight away does not correct twice", get (pid::outT), 2.0f - shown, 0.15f);
            runAudio (6.0);
            settle();
            check ("  afterwards the loudness before and after is the same (a drum loop: within a quarter dB)", view.master.testMatchDb(), 0.0f, 0.25f);
            view.undoButton.onClick();
            settle();
            check ("  Undo puts the Output gains back", get (pid::outT), 2.0f, 0.001f);
            setP (pid::solo, 1.0f);
            runAudio (0.3);
            settle();
            check1 ("  with a stream soloed there is nothing to match: button off", ! view.master.matchButton.isEnabled());
            setP (pid::solo, 0.0f);
            check1 ("  hint bar explains it", view.hintFor (&view.master.matchButton).contains ("Match"));
            procA->presets.load (0);
            settle();
        }

        // Swap Transient and Tonal (band menu)
        {
            procA->presets.load (0);
            setP (bp (2, "on"), 1.0f); setP (bp (2, "gT"), 5.0f); setP (bp (2, "gN"), -3.0f); setP (bp (2, "qT"), 2.0f); setP (bp (2, "qN"), 0.5f);
            setP (bp (2, "dyn"), (float) TriTransient); setP (bp (2, "rT"), -6.0f); setP (bp (2, "thT"), -40.0f); setP (bp (2, "atN"), 30.0f);
            setP (bp (2, "pT"), -50.0f);
            setP (bp (0, "on"), 1.0f); setP (bp (0, "freq"), 40.0f); setP (bp (0, "freq2"), 120.0f);
            bool listed = false;
            const auto bandMenu = plot.createBandMenu (2);
            for (PopupMenu::MenuItemIterator it (bandMenu, true); it.next();)
                listed = listed || it.getItem().itemID == 31;
            check1 ("band menu lists Swap Transient and Tonal", listed);
            plot.bandMenuChosen (2, 31);
            check1 ("  gains and Q change places", std::abs (get (bp (2, "gT")) + 3.0f) < 0.01f && std::abs (get (bp (2, "gN")) - 5.0f) < 0.01f
                                                  && std::abs (get (bp (2, "qT")) - 0.5f) < 0.01f && std::abs (get (bp (2, "qN")) - 2.0f) < 0.01f);
            check1 ("  so do the dynamics (now on Tonal), Range, Thresh, Attack and Pan",
                    roundToInt (get (bp (2, "dyn"))) == (int) TriTonal && std::abs (get (bp (2, "rN")) + 6.0f) < 0.01f && std::abs (get (bp (2, "rT"))) < 0.01f
                        && std::abs (get (bp (2, "thN")) + 40.0f) < 0.01f && std::abs (get (bp (2, "atT")) - 30.0f) < 0.2f && std::abs (get (bp (2, "pN")) + 50.0f) < 0.1f);
            plot.bandMenuChosen (0, 31);
            check1 ("  HP: the two cutoffs change places", std::abs (get (bp (0, "freq")) - 120.0f) < 0.1f && std::abs (get (bp (0, "freq2")) - 40.0f) < 0.1f);
            plot.bandMenuChosen (2, 31);
            check1 ("  twice = as before", std::abs (get (bp (2, "gT")) - 5.0f) < 0.01f && roundToInt (get (bp (2, "dyn"))) == (int) TriTransient);
            setP (bp (2, "gN"), 5.0f); setP (bp (2, "qN"), 2.0f);
            settle();
            const auto h = plot.handlePos (2, kT);
            plot.mouseMove (mk (plot, h, h, 0, false, ModifierKeys()));
            check1 ("  hint bar of a handle mentions it", plot.getHint().contains (ko (u8"맞바꾸기")));
            plot.mouseExit (mk (plot, h, h, 0, false, ModifierKeys()));
            procA->presets.load (0);
            settle();
        }

        // hint bar: Mac key names, and every hint fits the bar at the smallest window (nothing cut off)
        {
            check1 ("hints name Cmd / Option on a Mac", keyNames ("Ctrl+Alt+drag", true) == "Cmd+Option+drag" && keyNames ("Ctrl+Alt+drag", false) == "Ctrl+Alt+drag");
            const float room = (float) (view.hintLabel.getWidth() - view.getWidth() + FxAudioProcessorEditor::kMinW);
            const auto font = view.hintLabel.getFont();
            int tooLong = 0, seen = 0;
            std::function<void (Component&)> walk = [&] (Component& c)
            {
                if (c.getProperties().contains ("hint"))
                {
                    ++seen;
                    const auto t = c.getProperties()["hint"].toString();
                    const float w = kMacWider * jmax (textWidth (font, keyNames (t, true)), textWidth (font, t));
                    if (w > room) { ++tooLong; say ("    too long (" + String (w, 0) + " of " + String (room, 0) + " px): " + t); }
                }
                for (auto* k : c.getChildren())
                    walk (*k);
            };
            walk (view);
            check ("hint texts wider than the bar at the smallest window size (of " + String (seen) + ")", (float) tooLong, 0.0f, 0.0f);
        }

        // a host that processes before it prepares gets its audio back untouched instead of a crash
        {
            auto p = std::make_unique<FxAudioProcessor>();
            p->setPlayConfigDetails (2, 2, sr, block);
            AudioBuffer<float> buf (2, block);
            for (int c = 0; c < 2; ++c) buf.copyFrom (c, 0, sigA, c, 0, block);
            p->processBlock (buf, midi);
            check ("processBlock before prepareToPlay: passes the input through", buf.getSample (0, 100), sigA.getSample (0, 100), 0.0f);
        }
    }

    // mono instance: pan controls are not offered
    {
        auto mono = std::make_unique<FxAudioProcessor>();
        mono->setPlayConfigDetails (1, 1, sr, block);
        mono->prepareToPlay (sr, block);
        std::unique_ptr<AudioProcessorEditor> em (mono->createEditor());
        auto* fe = dynamic_cast<FxAudioProcessorEditor*> (em.get());
        fe->getView().runTimerNow();
        check1 ("mono instance: Pan panel button disabled", ! fe->getView().bands.panButton.isEnabled());
        check1 ("  master Pan disabled", ! fe->getView().master.pan.isEnabled());
        AudioBuffer<float> buf (1, block);
        MidiBuffer midi;
        buf.copyFrom (0, 0, sigA, 0, 0, block);
        mono->processBlock (buf, midi);
        MessageManager::getInstance()->runDispatchLoopUntil (50);
        savePng (*em, File (prefix + "_mono.png"));
    }


    // ================================================================ 1.1.1
    say ("1.1.1:");
    // ---------------------------------------------------------------- Undo holds what was done in the editor, sound settings only
    {
        procA->presets.load (0);
        settle();
        MemoryBlock clean;
        procA->getStateInformation (clean);
        procA->setStateInformation (clean.getData(), (int) clean.getSize());      // a loaded session has no history
        view.runTimerNow();
        check1 ("a loaded session: nothing to undo", ! view.undoButton.isEnabled() && ! view.redoButton.isEnabled());
        setP (bp (3, "gT"), 6.0f);
        settle();
        check1 ("the host moves a parameter: still nothing to undo", ! view.undoButton.isEnabled());
        setP (bp (3, "gT"), 0.0f);

        clickOn (plot, at (1000.0f, 3.0f));
        int nb = -1;
        for (int b = 1; b <= 6 && nb < 0; ++b)
            if (get (bp (b, "on")) > 0.5f) nb = b;
        check1 ("  (a click switched a band on)", nb > 0);
        if (nb > 0)
        {
            clickButton (view.master.delta);
            clickButton (view.master.delta);
            clickButton (view.master.bypass);
            setP (bp (5, "gN"), -4.0f);                                             // automation meanwhile
            check1 ("Delta on and off, Bypass on: no undo steps", get (pid::delta) < 0.5f && get (pid::bypass) > 0.5f);
            view.undoButton.onClick();
            check ("  Undo: the band is gone", get (bp (nb, "on")), 0.0f, 0.0f);
            check1 ("  ... Delta still off, Bypass still on", get (pid::delta) < 0.5f && get (pid::bypass) > 0.5f);
            check ("  ... what the host moved stays", get (bp (5, "gN")), -4.0f, 0.001f);
            setP (bp (5, "gN"), -5.0f);
            view.runTimerNow();
            check1 ("  the host moves on: Redo still there", view.redoButton.isEnabled());
            view.redoButton.onClick();
            check ("  Redo: the band is back", get (bp (nb, "on")), 1.0f, 0.0f);
            check1 ("  ... the switches and the host's value untouched", get (pid::bypass) > 0.5f && std::abs (get (bp (5, "gN")) + 5.0f) < 0.001f);
            clickButton (view.master.bypass);
            setP (bp (5, "gN"), 0.0f);

            // another instance's Tracking Bypass is not this one's edit
            dragOn (plot, plot.handlePos (nb, kT), plot.handlePos (nb, kT) + Point<float> (0.0f, -20.0f));
            const float g1 = get (bp (nb, "gT"));
            procB->setTrackingBypass (true);
            settle();
            dragOn (plot, plot.handlePos (nb, kT), plot.handlePos (nb, kT) + Point<float> (0.0f, 30.0f));
            procB->setTrackingBypass (false);
            settle();
            view.undoButton.onClick();
            settle();
            check ("Tracking Bypass on and off from the other instance, Undo: the drag is taken back", get (bp (nb, "gT")), g1, 0.001f);
            check1 ("  ... and the session is not bypassed again", ! Registry::get().isTrackingBypassed() && procB->getLatencySamples() > 0 && procA->getLatencySamples() > 0);

            // a click in the graph is a step of its own (JUCE tells the graph before it tells the editor)
            procA->presets.load (0);
            settle();
            clickButton (view.master.phase);
            clickOn (plot, at (700.0f, 5.0f));
            view.undoButton.onClick();
            int on = 0;
            for (int b = 0; b < kNumBands; ++b) on += get (bp (b, "on")) > 0.5f ? 1 : 0;
            check1 ("Phase, then a click that makes a band, Undo: only the band goes", on == 0 && get (pid::phase) > 0.5f);
            view.undoButton.onClick();
            check ("  Undo again: Phase off", get (pid::phase), 0.0f, 0.0f);
            dragOn (plot, at (700.0f, 5.0f), at (900.0f, -3.0f));
            on = 0;
            for (int b = 0; b < kNumBands; ++b) on += get (bp (b, "on")) > 0.5f ? 1 : 0;
            view.undoButton.onClick();
            int left2 = 0;
            for (int b = 0; b < kNumBands; ++b) left2 += get (bp (b, "on")) > 0.5f ? 1 : 0;
            check1 ("a band made and dragged in one go: one Undo takes it away", on == 1 && left2 == 0);

            // the same for a reset with Alt-click
            clickButton (view.master.phase);
            setP (bp (2, "gT"), 5.0f); setP (bp (2, "gN"), 2.0f);
            auto& pair = *view.bands.getColumn (2).gain;
            const auto grip = pair.getGripBounds().getCentre().toFloat();
            clickOn (pair, grip, withMods (ModifierKeys::altModifier));
            check ("Alt-click on the link grip: both at their default", std::abs (get (bp (2, "gT"))) + std::abs (get (bp (2, "gN"))), 0.0f, 0.001f);
            view.undoButton.onClick();
            check1 ("  Undo: both back, Phase (the step before) still on",
                    std::abs (get (bp (2, "gT")) - 5.0f) < 0.001f && std::abs (get (bp (2, "gN")) - 2.0f) < 0.001f && get (pid::phase) > 0.5f);
            view.undoButton.onClick();
            check ("  Undo again: Phase off", get (pid::phase), 0.0f, 0.0f);

            // a preset is one step, and sends nothing for what it does not change
            GestureLog log;
            for (auto* p : procA->getParameters()) p->addListener (&log);
            view.mouseDown (mk (view.presetBox, { 5.0f, 5.0f }, { 5.0f, 5.0f }, 1, false, left));
            const float gBefore = get (bp (2, "gT"));
            procA->presets.load (1);
            const auto first = log.begun.size();
            check1 ("loading a preset: only the parameters it changes are touched (" + String ((int) first) + " of " + String (procA->getParameters().size()) + ")",
                    first >= 5 && first <= 20 && log.begun.size() == log.ended.size());
            procA->presets.load (1);
            check ("  the same preset again: nothing", (float) (log.begun.size() - first), 0.0f, 0.0f);
            for (auto* p : procA->getParameters()) p->removeListener (&log);
            view.undoButton.onClick();
            check1 ("  one Undo takes the preset back", std::abs (get (bp (2, "gT")) - gBefore) < 0.001f && get (bp (1, "on")) < 0.5f && roundToInt (get (pid::source)) == 0);
        }
        procA->presets.load (0);
        setP (pid::phase, 0.0f);
        settle();
    }

    // ---------------------------------------------------------------- A and B: a history each, and the host is told
    {
        HostSide host;
        MemoryBlock clean;
        procA->getStateInformation (clean);
        procA->setStateInformation (clean.getData(), (int) clean.getSize());
        procA->addListener (&host);
        auto& field = view.bands.getColumn (3).gain->t;
        auto type = [&] (const String& v)
        {
            view.mouseDown (mk (field, { 5.0f, 5.0f }, { 5.0f, 5.0f }, 2, false, left));
            view.mouseUp (mk (field, { 5.0f, 5.0f }, { 5.0f, 5.0f }, 2, false, left));
            field.commitText (v);
        };
        const int slot0 = procA->getActiveSlot();
        auto& here = slot0 == 0 ? view.aButton : view.bButton;
        auto& other = slot0 == 0 ? view.bButton : view.aButton;
        type ("4");
        type ("7");
        int told = host.stateChanged;
        clickButton (view.copyButton);
        check1 ("Copy: the host is told that what is saved has changed", host.stateChanged > told);
        told = host.stateChanged;
        clickButton (other);
        check1 ("A/B switch: the host is told", host.stateChanged > told);
        check1 ("  the other slot has no history yet", ! view.undoButton.isEnabled());
        type ("-2");
        clickButton (here);
        check ("back: this slot's value", get (bp (3, "gT")), 7.0f, 0.001f);
        check1 ("  its history is still there", view.undoButton.isEnabled());
        view.undoButton.onClick();        // the Copy
        view.undoButton.onClick();
        check ("  Undo takes back the edit made before the comparison", get (bp (3, "gT")), 4.0f, 0.001f);
        view.redoButton.onClick();
        view.redoButton.onClick();
        clickButton (other);
        check ("  the other slot kept its own edit", get (bp (3, "gT")), -2.0f, 0.001f);
        view.undoButton.onClick();
        check ("  and undoes that one", get (bp (3, "gT")), 7.0f, 0.001f);
        view.redoButton.onClick();
        std::vector<float> v0, v1;
        for (auto* p : procA->getParameters()) v0.push_back (p->getValue());
        clickButton (here);
        clickButton (other);
        for (auto* p : procA->getParameters()) v1.push_back (p->getValue());
        check1 ("there and back again: every parameter bit for bit where it was", v0 == v1);
        clickButton (here);
        procA->removeListener (&host);
        procA->presets.load (0);
        settle();
    }

    // ---------------------------------------------------------------- a modifier pressed or let go in the middle of a drag
    {
        setP (bp (2, "on"), 1.0f); setP (bp (2, "type"), (float) Peak); setP (bp (2, "freq"), 1000.0f);
        setP (bp (2, "gT"), 0.0f); setP (bp (2, "gN"), 0.0f); setP (bp (2, "qT"), 1.0f); setP (bp (2, "qN"), 1.0f);
        settle();
        const auto ctrl = withMods (ModifierKeys::commandModifier), shift = withMods (ModifierKeys::shiftModifier);
        auto& tf = view.bands.getColumn (2).gain->t;
        const Point<float> p0 (5.0f, 5.0f);
        auto dragTo = [&] (Component& c, Point<float> from, float up, ModifierKeys m) { c.mouseDrag (mk (c, from + Point<float> (0.0f, -up), from, 1, true, m)); };
        tf.mouseDown (mk (tf, p0, p0, 1, false, ctrl));
        dragTo (tf, p0, 75.0f, ctrl);
        check ("value field, Ctrl-drag 75 px: +3 dB", get (bp (2, "gT")), 3.0f, 0.02f);
        dragTo (tf, p0, 75.0f, left);
        check ("  Ctrl let go, mouse not moved: stays (+20 dB before)", get (bp (2, "gT")), 3.0f, 0.02f);
        dragTo (tf, p0, 86.0f, left);
        check ("  11 px more without Ctrl: +3 dB", get (bp (2, "gT")), 6.0f, 0.02f);
        dragTo (tf, p0, 86.0f, ctrl);
        check ("  Ctrl pressed again: stays", get (bp (2, "gT")), 6.0f, 0.02f);
        tf.mouseUp (mk (tf, p0 + Point<float> (0.0f, -86.0f), p0, 1, true, ctrl));

        auto& pair = *view.bands.getColumn (2).gain;
        const auto g0 = pair.getGripBounds().getCentre().toFloat();
        setP (bp (2, "gT"), 0.0f); setP (bp (2, "gN"), -4.0f);
        pair.mouseDown (mk (pair, g0, g0, 1, false, ctrl));
        dragTo (pair, g0, 75.0f, ctrl);
        dragTo (pair, g0, 75.0f, left);
        check ("link grip, Ctrl-drag 75 px, Ctrl let go: Transient +3 dB", get (bp (2, "gT")), 3.0f, 0.02f);
        check ("  Tonal too", get (bp (2, "gN")), -1.0f, 0.02f);
        pair.mouseUp (mk (pair, g0 + Point<float> (0.0f, -75.0f), g0, 1, true, left));

        setP (bp (2, "gT"), 0.0f); setP (bp (2, "gN"), 0.0f);
        settle();
        const auto h = plot.handlePos (2, kT);
        const float px = plot.yForGain (0.0f) - plot.yForGain (5.0f);                // 5 dB in pixels
        plot.mouseDown (mk (plot, h, h, 1, false, ctrl));
        dragTo (plot, h, px, ctrl);
        check ("graph, Ctrl-drag by 5 dB worth of pixels: 1 dB", get (bp (2, "gT")), 1.0f, 0.05f);
        dragTo (plot, h, px, left);
        check ("  Ctrl let go: stays (5 dB before)", get (bp (2, "gT")), 1.0f, 0.05f);
        dragTo (plot, h, px, shift);
        check ("  Shift pressed: gain stays", get (bp (2, "gT")), 1.0f, 0.05f);
        check ("  ... and Q does not jump", get (bp (2, "qT")), 1.0f, 0.02f);
        dragTo (plot, h, px + 50.0f, shift);
        check ("  50 px up with Shift: Q doubles", get (bp (2, "qT")), 2.0f, 0.05f);
        dragTo (plot, h, px + 50.0f, left);
        check ("  Shift let go: gain and Q stay", get (bp (2, "gT")) * 10.0f + get (bp (2, "qT")), 12.0f, 0.5f);
        plot.mouseUp (mk (plot, h + Point<float> (0.0f, -px - 50.0f), h, 1, true, left));
        settle();
    }

    // ---------------------------------------------------------------- what a drag in the graph tells the host
    {
        setP (bp (2, "gT"), 0.0f); setP (bp (2, "gN"), 0.0f);
        settle();
        const auto h = plot.handlePos (2, kT);
        const float dx0 = h.x - plot.xForFreq (get (bp (2, "freq")));
        GestureLog log;
        for (auto* p : procA->getParameters()) p->addListener (&log);
        clickOn (plot, h);
        check1 ("a click on a handle that does not move it: no gesture", log.begun.empty() && log.ended.empty());
        dragOn (plot, h, h + Point<float> (0.0f, -20.0f));
        auto has = [&] (const std::vector<int>& v, const String& id) { return std::count (v.begin(), v.end(), param (id)->getParameterIndex()) == 1; };
        check1 ("a handle dragged straight up: a gesture for the two gains and for nothing else (" + String ((int) log.begun.size()) + ")",
                log.begun.size() == 2 && log.ended.size() == 2 && has (log.begun, bp (2, "gT")) && has (log.ended, bp (2, "gN")) && std::abs (dx0) < 2.0f);
        log.begun.clear(); log.ended.clear();
        {
            const auto h2 = plot.handlePos (2, kT);
            plot.mouseDown (mk (plot, h2, h2, 1, false, left));
            plot.mouseDrag (mk (plot, h2 + Point<float> (15.0f, 10.0f), h2, 1, true, left));
            check1 ("dragged sideways as well: frequency and both gains", log.begun.size() == 3 && log.ended.empty());
            plot.mouseUp (mk (plot, h2 + Point<float> (15.0f, 10.0f), h2, 1, true, left));
            check1 ("  all closed at the end", log.ended.size() == 3);
        }
        for (auto* p : procA->getParameters()) p->removeListener (&log);
        procA->presets.load (0);
        settle();
    }

    // ---------------------------------------------------------------- the keyboard
    {
        std::function<int (Component&)> wanting = [&] (Component& c)
        {
            int n = (dynamic_cast<Button*> (&c) != nullptr || dynamic_cast<ComboBox*> (&c) != nullptr) && c.getWantsKeyboardFocus() ? 1 : 0;
            for (auto* ch : c.getChildren()) n += wanting (*ch);
            return n;
        };
        check ("buttons and lists that take the keyboard", (float) wanting (view), 0.0f, 0.0f);
        check1 ("  the view itself does (and leaves every key to the DAW)", view.getWantsKeyboardFocus());
        // a click elsewhere ends typing, also in the same panel, where nothing takes the keyboard away from the text box
        auto& col = view.bands.getColumn (3);
        auto& f = *col.freqField;
        setP (bp (3, "freq"), 1000.0f);
        f.showEditor();
        check1 ("a value's text box is open", f.isEditing());
        if (auto* te = f.getEditor()) te->setText ("2k", false);
        view.mouseDown (mk (*f.getEditor(), { 2.0f, 2.0f }, { 2.0f, 2.0f }, 1, false, left));
        check1 ("  a click inside it leaves it open", f.isEditing());
        view.mouseDown (mk (col.slopeButton, { 2.0f, 2.0f }, { 2.0f, 2.0f }, 1, false, left));
        check1 ("  a click on a button beside it closes it", ! f.isEditing());
        check ("  ... and takes the value", get (bp (3, "freq")), 2000.0f, 2.0f);
        view.mouseUp (mk (col.slopeButton, { 2.0f, 2.0f }, { 2.0f, 2.0f }, 1, false, left));
        // the click that ends the typing edits something itself, right in its mouse-down: the typed value is a step of its
        // own, before the click's, and what the click moves starts from it
        {
            procA->presets.load (0);
            settle();
            const Point<float> p0 (2.0f, 2.0f);
            auto type = [&] (ValueField& vf, const char* text)
            {
                clickOn (vf, p0);
                vf.showEditor();
                if (auto* te = vf.getEditor()) te->setText (text, false);
            };
            auto on = [&] (int b) { return get (bp (b, "on")) >= 0.5f; };
            const float g0 = get (bp (3, "gT"));
            type (col.gain->t, "6");
            int fresh = 0;
            for (int b = 1; b <= 6 && fresh == 0; ++b)
                if (! on (b)) fresh = b;
            clickOn (plot, at (3000.0f, 9.0f));
            check1 ("6 typed, then a click on the empty graph: the value is taken and a band made (" + String (fresh) + ")",
                    fresh > 0 && on (fresh) && std::abs (get (bp (3, "gT")) - 6.0f) < 0.01f);
            view.undoButton.onClick();
            check1 ("  Undo takes back the band ...", fresh > 0 && ! on (fresh));
            check ("  ... and not the typed value", get (bp (3, "gT")), 6.0f, 0.01f);
            view.undoButton.onClick();
            check ("  the next Undo takes back the typed value", get (bp (3, "gT")), g0, 0.01f);

            type (col.gain->n, "4");
            const float freq0 = get (bp (3, "freq"));
            dragOn (*col.freqField, p0, p0 + Point<float> (0.0f, -40.0f));
            check1 ("4 typed, then another field dragged: both", std::abs (get (bp (3, "gN")) - 4.0f) < 0.01f && get (bp (3, "freq")) > freq0 * 1.05f);
            view.undoButton.onClick();
            check1 ("  Undo takes back the drag only", std::abs (get (bp (3, "gN")) - 4.0f) < 0.01f && std::abs (get (bp (3, "freq")) - freq0) < freq0 * 0.001f);
            view.undoButton.onClick();

            type (col.gain->t, "6");
            const float n0 = get (bp (3, "gN"));
            auto& pair = *col.gain;
            const auto grip = pair.getLocalBounds().getCentre().toFloat();
            dragOn (pair, grip, grip + Point<float> (0.0f, -11.0f));      // 1/20 of the 60 dB
            check ("6 typed, then its pair's link grip dragged 3 dB up: from 6", get (bp (3, "gT")), 9.0f, 0.05f);
            check ("  ... the other half by the same", get (bp (3, "gN")), n0 + 3.0f, 0.05f);
            procA->presets.load (0);
            settle();
        }
        // opened and left as it was: nothing is set (the text shows fewer digits than the value has)
        auto& gf = col.gain->t;
        setP (bp (3, "gT"), 3.04f);
        view.mouseDown (mk (gf, { 2.0f, 2.0f }, { 2.0f, 2.0f }, 2, false, left));
        GestureLog log;
        param (bp (3, "gT"))->addListener (&log);
        gf.showEditor();
        view.mouseDown (mk (col.slopeButton, { 2.0f, 2.0f }, { 2.0f, 2.0f }, 1, false, left));
        check1 ("a text box opened and left: the value keeps its digits, no edit", std::abs (get (bp (3, "gT")) - 3.04f) < 0.0005f && log.begun.empty());
        param (bp (3, "gT"))->removeListener (&log);
        settle();
    }

    // ---------------------------------------------------------------- typed values
    {
        auto typed = [&] (const String& id, const String& t) { auto* p = param (id); return p->convertFrom0to1 (p->getValueForText (t)); };
        auto shown = [&] (const String& id, float v) { auto* p = param (id); return p->getText (p->convertTo0to1 (v), 64); };
        setP (bp (3, "thT"), -30.0f);
        for (const auto* t : { "abc", "", "-", "dB" })
            check (String ("Thresh at -30 dB, \"") + t + "\" typed: stays", typed (bp (3, "thT"), t), -30.0f, 0.001f);
        setP (bp (3, "rlT"), 200.0f);
        check ("Release \"3\" is the shortest time, not Auto", typed (bp (3, "rlT"), "3"), 5.0f, 0.01f);
        check ("Release \"0\" is Auto", typed (bp (3, "rlT"), "0"), 0.0f, 0.0f);
        check ("Release \"auto\" too", typed (bp (3, "rlT"), "auto"), 0.0f, 0.0f);
        check ("Release \"x\": stays", typed (bp (3, "rlT"), "x"), 200.0f, 0.1f);
        check ("Attack \"0.3\" is the shortest time", typed (bp (3, "atT"), "0.3"), 0.5f, 0.001f);
        check ("Pan \"c\" is the centre", (setP (bp (3, "pT"), 40.0f), typed (bp (3, "pT"), "c")), 0.0f, 0.001f);
        check ("Range \"-\" is off", (setP (bp (3, "rT"), -6.0f), typed (bp (3, "rT"), "-")), 0.0f, 0.001f);
        check ("Gain \"-3,5\" (decimal comma)", typed (bp (3, "gT"), "-3,5"), -3.5f, 0.001f);
        check ("Freq \"1,000\" (thousands)", typed (bp (3, "freq"), "1,000"), 1000.0f, 0.5f);
        check ("Freq \"2,5k\"", typed (bp (3, "freq"), "2,5k"), 2500.0f, 1.0f);
        // the unit letters with the Korean input mode left on: the Hangul on the same keys
        auto u = [] (const char* s) { return String::fromUTF8 (s); };
        check ("Freq 2.5k typed with Korean input", typed (bp (3, "freq"), u ("2.5\xe3\x85\x8f")), 2500.0f, 1.0f);
        check ("Release 1.5 s with Korean input", typed (bp (3, "rlT"), u ("1.5 \xe3\x84\xb4")), 1500.0f, 1.0f);
        check ("Release 25 ms with Korean input", typed (bp (3, "rlT"), u ("25 \xe3\x85\xa1\xe3\x84\xb4")), 25.0f, 0.1f);
        check ("Release auto with Korean input (two syllables)", typed (bp (3, "rlT"), u ("\xeb\xa9\xb0\xec\x83\x88")), 0.0f, 0.0f);
        check ("Pan L50 with Korean input", typed (bp (3, "pT"), u ("\xe3\x85\xa3" "50")), -50.0f, 0.1f);
        check ("Pan R50 with Korean input", typed (bp (3, "pT"), u ("\xe3\x84\xb1" "50")), 50.0f, 0.1f);
        check ("full-width digits", typed (bp (3, "gT"), u ("\xef\xbc\x8d\xef\xbc\x94")), -4.0f, 0.001f);
        auto text = [&] (const String& what, const String& got, const String& want2) { check1 (what + ": \"" + got + "\"", got == want2); };
        text ("Release 13.6921 ms reads", shown (bp (3, "rlT"), 13.6921f), "14 ms");
        text ("Release 243.484 ms reads", shown (bp (3, "rlT"), 243.484f), "243 ms");
        text ("Attack 1.234 ms reads", shown (bp (3, "atT"), 1.234f), "1.2 ms");
        text ("Release 999.8 ms reads", shown (bp (3, "rlT"), 999.8f), "1.00 s");
        text ("Gain -0.03 dB reads", shown (bp (3, "gT"), -0.03f), "0.0 dB");
        int twice = 0;
        for (auto* p : procA->getParameters())
            if (p->getLabel().isNotEmpty() && p->getText (0.5f, 64).trimEnd().endsWith (p->getLabel()))
                ++twice;
        check ("parameters that report their unit twice (text and label)", (float) twice, 0.0f, 0.0f);
        procA->presets.load (0);
        settle();
    }

    // ---------------------------------------------------------------- menus in the theme's look
    {
        auto menuIn = [&]() -> Component*
        {
            for (auto* c : stage.getChildren())
                if (c->getName() == "menu") return c;
            return nullptr;
        };
        auto& c2 = view.bands.getColumn (2);
        setP (bp (2, "on"), 1.0f);
        settle();
        struct Opener { const char* name; std::function<void()> open; };
        const Opener openers[] = {
            { "Save", [&] { view.saveButton.onClick(); } }, { "Analyzer", [&] { view.analyzerMenu.onClick(); } }, { "Zoom", [&] { view.zoomMenu.onClick(); } },
            { "Settings", [&] { view.gearButton.onClick(); } }, { "Source", [&] { view.sourceButton.clicked(); } }, { "Band solo", [&] { c2.soloButton.onClick(); } },
            { "Band dynamics", [&] { c2.dynButton.onClick(); } }, { "Global Dynamics", [&] { view.master.gdButton.onClick(); } },
            { "Masking reference", [&] { static_cast<TextButton&> (plot.getMaskRefButton()).onClick(); } },
            { "Band (right click)", [&] { const auto h = plot.handlePos (2, kT); plot.mouseDown (mk (plot, h, h, 1, false, ModifierKeys (ModifierKeys::rightButtonModifier))); } } };
        int opened = 0, themed = 0;
        String bad;
        for (auto& o : openers)
        {
            o.open();
            if (auto* m = menuIn())
            {
                ++opened;
                if (sameColour (m->findColour (PopupMenu::backgroundColourId), pal().popupBg)) ++themed;
                else bad << " " << o.name;
            }
            else bad << " (" << o.name << " did not open)";
            PopupMenu::dismissAllActiveMenus();
            MessageManager::getInstance()->runDispatchLoopUntil (20);
        }
        check ("pop-up menus opened", (float) opened, 10.0f, 0.0f);
        check1 ("  in the theme's colours" + bad, themed == 10);
        String last;
        bool off = false;
        const auto sm = view.createSettingsMenu();
        for (PopupMenu::MenuItemIterator it (sm, true); it.next();) { last = it.getItem().text; off = ! it.getItem().isEnabled; }
        check1 ("settings menu: the last line is the version, not to be chosen (" + last + ")", last == "Futaba " JucePlugin_VersionString && off);
        procA->presets.load (0);
        settle();
    }

    // ---------------------------------------------------------------- Save as: a taken name is asked about once
    {
        const auto file = PresetManager::getUserDirectory().getChildFile ("Taken.xml");
        setP (bp (3, "gT"), 1.0f);
        check1 ("(a preset named Taken is there)", procA->presets.saveUser ("Taken") && file.existsAsFile());
        const auto before = file.loadFileAsString();
        procA->presets.load (0);
        setP (bp (3, "gT"), 2.0f);
        view.saveMenuChosen (2);
        auto* o = view.getSaveOverlay();
        check1 ("Save as opens the name dialog", o != nullptr);
        if (o != nullptr)
        {
            const auto title0 = o->getTitle();
            o->getNameEditor().setText ("taken", true);
            MessageManager::getInstance()->runDispatchLoopUntil (20);
            o->pressSave();
            check1 ("  a taken name: asked, nothing written", file.loadFileAsString() == before && o->getTitle() != title0 && o->getButtonText() == ko (u8"덮어쓰기"));
            o->getNameEditor().setText ("None", true);
            MessageManager::getInstance()->runDispatchLoopUntil (20);
            check1 ("  another name typed: the question is gone", o->getTitle() == title0 && o->getButtonText() == ko (u8"저장"));
            o->pressSave();
            check1 ("  a factory preset's name: refused", o->getTitle() != title0 && ! PresetManager::getUserDirectory().getChildFile ("None.xml").existsAsFile());
            o->getNameEditor().setText ("taken", true);
            MessageManager::getInstance()->runDispatchLoopUntil (20);
            o->pressSave();
            o->pressSave();
            settle();
            check1 ("  asked and pressed again: written, the dialog is closed", file.loadFileAsString() != before && view.getSaveOverlay() == nullptr);
        }
        procA->presets.load (0);
        settle();
    }

    // ---------------------------------------------------------------- Masking analyses only while an editor can show it
    {
        auto p = std::make_unique<FxAudioProcessor>();
        p->apvts.getParameter (pid::maskOn)->setValueNotifyingHost (1.0f);
        setP (pid::maskOn, 0.0f);
        check1 ("Masking on in an instance without an editor: nobody analyses", ! Registry::get().anyMaskingOn());
        {
            std::unique_ptr<AudioProcessorEditor> e (p->createEditor());
            check1 ("  its editor opens: now they do", Registry::get().anyMaskingOn());
        }
        check1 ("  closed again: no more", ! Registry::get().anyMaskingOn());
    }

    // ---------------------------------------------------------------- a window opened after loud audio
    {
        auto p = std::make_unique<FxAudioProcessor>();
        p->setPlayConfigDetails (2, 2, sr, block);
        p->prepareToPlay (sr, block);
        AudioBuffer<float> buf (2, block);
        MidiBuffer midi;
        for (int k = 0; k < 40; ++k)
        {
            for (int c = 0; c < 2; ++c) buf.copyFrom (c, 0, sigA, c, k * block, block);
            p->processBlock (buf, midi);
        }
        check1 ("(peaks were gathered with no window open)", p->engine.peak[0].load() > 0.01f);
        std::unique_ptr<AudioProcessorEditor> e (p->createEditor());
        auto& v = dynamic_cast<FxAudioProcessorEditor*> (e.get())->getView();
        v.runTimerNow();
        check1 ("  a window opened now shows none of them (" + String (v.master.testPeak (0), 1) + " dB)", v.master.testPeak (0) < -90.0f);
    }

    // ---------------------------------------------------------------- more instances than masking detection has places for
    {
        std::vector<std::unique_ptr<FxAudioProcessor>> many;
        for (int k = 0; k < 34; ++k)
        {
            many.push_back (std::make_unique<FxAudioProcessor>());
            many.back()->setPlayConfigDetails (2, 2, sr, block);
            many.back()->prepareToPlay (sr, block);
        }
        auto& last = *many.back();
        auto wrong = [&] (int want2) { int n = 0; for (auto& p : many) n += p->getLatencySamples() == want2 ? 0 : 1; return (float) n; };
        check1 ("36 instances: the last one has no place in masking detection, but a name (" + last.getDisplayName() + ")",
                last.getSlotIndex() < 0 && last.getDisplayName() != "Futaba 0");
        procA->setTrackingBypass (true);
        MessageManager::getInstance()->runDispatchLoopUntil (20);
        check ("  Tracking Bypass on: instances that do not report latency 0", wrong (0), 0.0f, 0.0f);
        last.setTrackingBypass (false);
        MessageManager::getInstance()->runDispatchLoopUntil (20);
        check ("  switched off from the last one: instances that do not report their latency", wrong (3584), 0.0f, 0.0f);
        last.apvts.getParameter (pid::maskOn)->setValueNotifyingHost (1.0f);
        std::unique_ptr<AudioProcessorEditor> e (last.createEditor());
        auto& v = dynamic_cast<FxAudioProcessorEditor*> (e.get())->getView();
        v.runTimerNow();
        check1 ("  its Masking strip says that it is not available here", v.plot.getMaskFullLabel().isVisible() && ! v.plot.getMaskRefButton().isVisible());
        press (v.master.tracking);
        check1 ("  its Tracking Bypass button works both ways", Registry::get().isTrackingBypassed() && procA->getLatencySamples() == 0);
        press (v.master.tracking);
        check1 ("  ... and off", ! Registry::get().isTrackingBypassed() && procA->getLatencySamples() == 3584);
    }

    edOwner.reset();
    procA.reset();
    procB.reset();

    // tracking bypass ends with the last instance: the next project in the same process does not start bypassed
    {
        auto p = std::make_unique<FxAudioProcessor>();
        p->setPlayConfigDetails (2, 2, sr, block);
        p->prepareToPlay (sr, block);
        p->setTrackingBypass (true);
        MessageManager::getInstance()->runDispatchLoopUntil (20);
        const bool on = Registry::get().isTrackingBypassed() && p->getLatencySamples() == 0;
        p.reset();
        auto q = std::make_unique<FxAudioProcessor>();
        q->setPlayConfigDetails (2, 2, sr, block);
        q->prepareToPlay (sr, block);
        check1 ("tracking bypass on, every instance closed, a new one opened: not bypassed, latency reported",
                on && ! Registry::get().isTrackingBypassed() && q->getLatencySamples() > 0
                    && q->apvts.getParameter (pid::trkbyp)->getValue() < 0.5f);
    }

    fails += ViewTests { prefix, testRoot, sigA, stage }.run();
    fails += coreChecks (testRoot);

    check ("pictures that could not be written", (float) picturesNotWritten, 0.0f, 0.0f);
    check ("windows on the desktop at the end", (float) Desktop::getInstance().getNumComponents(), 0.0f, 0.0f);
    say (fails == 0 ? "INTERACTION TESTS: ALL PASS" : "INTERACTION TESTS: " + String (fails) + " FAILED");
    testRoot.deleteRecursively();
    say ("test data folder removed: " + String (testRoot.exists() ? "NO" : "yes"));
    return fails == 0 ? 0 : 4;
}

// ================================================================ presets, A/B, masking reference: what the processor keeps
// Without a window, and with no other instance around.
static int coreChecks (const File& testRoot)
{
    say ("--- presets, A/B and masking reference, without a window");
    int fails = 0;
    auto check = [&] (const String& what, bool ok)
    {
        say ((ok ? "  ok    " : "  FAIL  ") + what);
        fails += ok ? 0 : 1;
    };
    const String gain = pid::band (3, "gT");               // its value tells the settings apart
    auto get = [&] (FxAudioProcessor& p) { auto* q = p.apvts.getParameter (gain); return roundToInt (q->convertFrom0to1 (q->getValue())); };
    auto edit = [&] (FxAudioProcessor& p, int v)           // as the window does it: a step for Undo
    {
        auto* q = p.apvts.getParameter (gain);
        p.beginUserAction();
        q->beginChangeGesture();
        q->setValueNotifyingHost (q->convertTo0to1 ((float) v));
        q->endChangeGesture();
    };
    auto load = [] (FxAudioProcessor& p, const String& name) { p.beginUserAction(); p.presets.load (p.presets.getNames().indexOf (name)); };
    auto shown = [&] (FxAudioProcessor& p) { return p.presets.getCurrentName() + " " + String (get (p)); };
    // the preset Save writes over without asking: the one shown, if it is in the user's folder
    auto saves = [] (FxAudioProcessor& p) { return p.presets.getCurrentIndex() >= p.presets.getNumFactory() ? p.presets.getCurrentName() : String ("nothing"); };
    auto restore = [] (FxAudioProcessor& p, const MemoryBlock& m) { p.setStateInformation (m.getData(), (int) m.getSize()); };
    auto stateOf = [] (FxAudioProcessor& p) { MemoryBlock m; p.getStateInformation (m); return m; };

    const File own = PresetManager::getUserDirectory(), elsewhere = testRoot.getChildFile ("elsewhere");
    elsewhere.createDirectory();
    auto a = std::make_unique<FxAudioProcessor>(), b = std::make_unique<FxAudioProcessor>();
    check ("the program the host asks for has a name (" + a->getProgramName (0) + ")", a->getProgramName (0) == "Default");
    edit (*a, 3);
    a->presets.saveUser ("Kick Mine");
    edit (*a, -6);
    a->presets.saveUser ("Vocal Mine");
    edit (*a, 9);
    for (auto* n : { "Kick Mine.xml", "Vocal Mine.xml" })
        a->presets.saveToFile (elsewhere.getChildFile (n));

    // ---- the preset's name belongs to its slot
    load (*a, "Kick Mine");
    a->selectSlot (1);
    load (*a, "Vocal Mine");
    a->selectSlot (0);
    check ("A: Kick Mine, B: Vocal Mine, back on A: shown " + shown (*a) + ", Save writes over " + saves (*a), shown (*a) == "Kick Mine 3" && saves (*a) == "Kick Mine");
    restore (*b, stateOf (*a));
    const auto reloadedA = shown (*b);
    b->selectSlot (1);
    check ("  the session loaded again: A " + reloadedA + ", B " + shown (*b), reloadedA == "Kick Mine 3" && shown (*b) == "Vocal Mine -6");
    {
        // up to 1.1.1 a session had one name for both
        auto xml = AudioProcessor::getXmlFromBinary (stateOf (*a).getData(), (int) stateOf (*a).getSize());
        xml->removeAttribute ("presetFrom");
        for (auto* s : { "AB0", "AB1" })
            if (auto* e = xml->getChildByName (s))
                e->removeAllAttributes();
        MemoryBlock old;
        AudioProcessor::copyXmlToBinary (*xml, old);
        restore (*b, old);
        b->presets.refresh();                              // (the window does that when the name changes)
        const auto first = shown (*b) + ", Save writes over " + saves (*b);
        b->selectSlot (1);
        check ("  a session of 1.1.1: A " + first + ", B " + shown (*b), first == "Kick Mine 3, Save writes over Kick Mine" && shown (*b) == "Kick Mine -6");
    }

    // ---- and goes with Undo
    b = std::make_unique<FxAudioProcessor>();
    load (*b, "Kick Mine");
    load (*b, "Vocal Mine");
    b->undo();
    check ("a preset loaded over another, Undo: shown " + shown (*b) + ", Save writes over " + saves (*b), shown (*b) == "Kick Mine 3" && saves (*b) == "Kick Mine");
    b->undo();
    check ("  Undo once more: " + shown (*b), shown (*b) == "None 0" && ! b->canUndo());
    b->redo();
    b->redo();
    check ("  Redo, Redo: " + shown (*b), shown (*b) == "Vocal Mine -6" && ! b->canRedo());

    // ---- Copy is a step of the slot it is pressed in
    b = std::make_unique<FxAudioProcessor>();
    b->selectSlot (1);
    load (*b, "Vocal Mine");
    edit (*b, -7);
    b->selectSlot (0);
    load (*b, "Kick Mine");
    edit (*b, 4);
    b->copyActiveToOther();
    edit (*b, 5);
    auto otherSlot = [&] { b->selectSlot (1); const auto s = shown (*b) + (b->canUndo() ? " with a history" : ""); b->selectSlot (0); return s; };
    check ("Copy A to B: B is " + otherSlot(), otherSlot() == "Kick Mine 4");
    b->undo();
    const auto one = shown (*b) + " / " + otherSlot();
    b->undo();
    const auto two = shown (*b) + " / " + otherSlot();
    check ("  Undo takes back the edit after it (" + one + "), then the copy (" + two + ")", one == "Kick Mine 4 / Kick Mine 4" && two == "Kick Mine 4 / Vocal Mine -7 with a history");
    b->selectSlot (1);
    b->undo();
    check ("  B can undo what was done in it before: " + shown (*b), shown (*b) == "Vocal Mine -6");
    b->redo();
    b->selectSlot (0);
    b->redo();
    check ("  Redo copies again: B is " + otherSlot(), otherSlot() == "Kick Mine 4");
    b->copyActiveToOther();
    b->undo();
    check ("  a copy that changes nothing is no step: Undo takes back the one before it, B is " + otherSlot(), otherSlot() == "Vocal Mine -7 with a history");

    // ---- files that are not in the user's folder never replace one that is
    const auto kick = own.getChildFile ("Kick Mine.xml").loadFileAsString();
    a->presets.importFile (elsewhere.getChildFile ("Kick Mine.xml"));
    check ("another Kick Mine imported: the user's own is untouched, shown " + shown (*a), own.getChildFile ("Kick Mine.xml").loadFileAsString() == kick && shown (*a) == "Kick Mine (2) 9");
    const int files = own.getNumberOfChildFiles (File::findFiles);
    a->presets.importFile (elsewhere.getChildFile ("Kick Mine.xml"));
    check ("  the same file once more: no second copy, shown " + shown (*a), own.getNumberOfChildFiles (File::findFiles) == files && shown (*a) == "Kick Mine (2) 9");
    const auto factoryName = a->presets.getNames()[1];
    const auto namesake = elsewhere.getChildFile (factoryName + ".xml");
    a->presets.saveToFile (namesake);
    a->presets.load (0);
    a->presets.importFile (namesake);
    check ("a file called like a factory preset imported: its own sound, shown " + shown (*a), shown (*a) == factoryName + " (2) 9" && saves (*a) == a->presets.getCurrentName());
    a->presets.loadFromFile (elsewhere.getChildFile ("Vocal Mine.xml"));
    restore (*b, stateOf (*a));
    check ("another Vocal Mine loaded from its file: shown " + shown (*a) + ", Save writes over " + saves (*a) + ", in the reloaded session over " + saves (*b),
           shown (*a) == "Vocal Mine 9" && saves (*a) == "nothing" && saves (*b) == "nothing");

    // ---- a preset file that cannot be read
    own.getChildFile ("Zed.xml").replaceWithText ("<STATE><PARAM");
    a->presets.refresh();
    load (*a, "Vocal Mine");
    const bool worked = a->presets.load (a->presets.getNames().indexOf ("Zed"));
    check ("a damaged preset chosen: " + String (worked ? "loaded" : "refused") + ", shown " + shown (*a) + ", Save writes over " + saves (*a),
           ! worked && shown (*a) == "Vocal Mine -6" && saves (*a) == "Vocal Mine");
    a->presets.step (1);
    check ("  the arrow goes past it: " + shown (*a), shown (*a) == "None 0");

    const int changes = PresetManager::getFolderChanges();
    b->presets.saveUser ("Saved by another");
    check ("a preset saved by another instance: every window can tell", PresetManager::getFolderChanges() != changes);
    a.reset();
    b.reset();

    // ---- two tracks with the same name as masking reference
    {
        auto& reg = Registry::get();
        auto track = [] { return std::make_unique<FxAudioProcessor>(); };
        auto listener = track(), first = track(), second = track();
        restore (*second, stateOf (*first));               // the host duplicated the track
        const auto n1 = reg.getName (first->getSlotIndex()), n2 = reg.getName (second->getSlotIndex());
        check ("a duplicated track in the list of references: \"" + n1 + "\", \"" + n2 + "\"", n1 == "Futaba 2" && n2 == "Futaba 2 (2)");
        auto third = track();
        third->setInstanceName ("Futaba 2 (2)");
        check ("  one that is really called that: \"" + reg.getName (second->getSlotIndex()) + "\", \"" + reg.getName (third->getSlotIndex()) + "\"",
               reg.getName (second->getSlotIndex()) == "Futaba 2 (3)" && reg.getName (third->getSlotIndex()) == "Futaba 2 (2)");
        third.reset();

        auto ref = [&] (FxAudioProcessor& p) { return roundToInt (p.apvts.getRawParameterValue (pid::maskRef)->load()) - 2; };
        auto choose = [&] (FxAudioProcessor& p, int slot) { auto* q = p.apvts.getParameter (pid::maskRef); q->setValueNotifyingHost (q->convertTo0to1 ((float) slot + 2.0f)); };
        choose (*listener, second->getSlotIndex());
        const auto sl = stateOf (*listener), s1 = stateOf (*first), s2 = stateOf (*second);
        for (int order = 0; order < 2; ++order)
        {
            listener.reset(); first.reset(); second.reset();
            if (order == 0) { listener = track(); restore (*listener, sl); }
            first = track(); restore (*first, s1);
            if (order == 1) { listener = track(); restore (*listener, sl); }
            const int early = ref (*listener);
            second = track(); restore (*second, s2);
            listener->resolvePendingReference();
            check ("  the second chosen, the session loaded again (" + String (order == 0 ? "the listening track first" : "in between") + "): slot "
                       + String (ref (*listener)) + ", the second is in " + String (second->getSlotIndex()),
                   early < 0 && ref (*listener) == second->getSlotIndex());
        }
    }

    // ---- masking detection at 384 kHz hears what it hears at 48
    {
        std::vector<float> levels[2];
        for (int k = 0; k < 2; ++k)
        {
            const double rate = k == 0 ? 48000.0 : 384000.0;
            auto analyzer = std::make_unique<BandAnalyzer>();
            std::vector<std::atomic<float>> now ((size_t) kMaskBands), average ((size_t) kMaskBands);
            std::atomic<float> tonality { 0.0f };
            std::vector<double> tone ((size_t) rate);
            for (size_t i = 0; i < tone.size(); ++i)
                tone[i] = 0.5 * std::sin (2.0 * MathConstants<double>::pi * 1000.0 * (double) i / rate) + 0.1 * std::sin (2.0 * MathConstants<double>::pi * 90.0 * (double) i / rate);
            analyzer->prepare (rate);
            analyzer->push (tone.data(), nullptr, (int) tone.size(), now.data(), average.data(), tonality, nullptr);
            for (auto& v : now)
                levels[k].push_back (v.load());
        }
        float worst = 0.0f, loudest = -200.0f;
        for (size_t i = 0; i < levels[0].size(); ++i)
        {
            loudest = jmax (loudest, levels[1][i]);
            if (levels[0][i] > -50.0f)
                worst = jmax (worst, std::abs (levels[0][i] - levels[1][i]));
        }
        check ("masking levels of two tones at 384 kHz and at 48 kHz: " + String (worst, 3) + " dB apart, the louder tone reads " + String (loudest, 1) + " dB",
               worst < 0.1f && loudest > -8.0f && loudest < -5.0f);
    }
    return fails;
}
