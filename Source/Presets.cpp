#include "Presets.h"

#include <atomic>
#include <cmath>
#include <utility>
#include <vector>

#include "Params.h"

namespace fx
{

namespace
{
    struct FactoryPreset
    {
        const char* name;   // UTF-8
        std::vector<std::pair<const char*, double>> values;
    };

    // types: 0 low shelf, 1 peak, 2 notch, 3 high shelf, 4 tilt, 5 bandpass; dyn: 1 transient, 2 both, 3 tonal
    const std::vector<FactoryPreset>& factory()
    {
        static const std::vector<FactoryPreset> presets = {
            { u8"None", {} },
            { u8"Kick - 펀치 (어택만 올리기)", { { "source", 2 }, { "b1_on", 1 }, { "b1_type", 0 }, { "b1_freq", 70 }, { "b1_gT", 5 },
                                               { "b3_on", 1 }, { "b3_freq", 320 }, { "b3_gN", -4 }, { "b3_qN", 1.4f },
                                               { "b5_on", 1 }, { "b5_freq", 3500 }, { "b5_gT", 4 } } },
            { u8"Kick - 울림 줄이기", { { "source", 2 }, { "b2_on", 1 }, { "b2_freq", 110 }, { "b2_gN", -6 }, { "b2_qN", 1.2f },
                                        { "b0_on", 1 }, { "b0_freq", 28 }, { "b0_freq2", 28 } } },
            { u8"Snare - 스냅", { { "source", 3 }, { "b4_on", 1 }, { "b4_freq", 2200 }, { "b4_gT", 4 },
                                  { "b6_on", 1 }, { "b6_type", 3 }, { "b6_freq", 8000 }, { "b6_gT", 3 },
                                  { "b3_on", 1 }, { "b3_freq", 480 }, { "b3_gN", -3.5f } } },
            { u8"Snare - 링 제거", { { "source", 3 }, { "b3_on", 1 }, { "b3_freq", 620 }, { "b3_gN", -8 }, { "b3_qN", 6 }, { "b3_qT", 6 } } },
            { u8"Drum Bus - 어택 강조", { { "source", 1 }, { "b1_on", 1 }, { "b1_type", 0 }, { "b1_freq", 90 }, { "b1_gT", 3 },
                                          { "b5_on", 1 }, { "b5_freq", 4500 }, { "b5_gT", 3.5f }, { "b5_qT", 0.7f },
                                          { "b3_on", 1 }, { "b3_freq", 380 }, { "b3_gN", -2.5f } } },
            { u8"Drum Bus - 룸/심벌 정리", { { "source", 1 }, { "b6_on", 1 }, { "b6_type", 3 }, { "b6_freq", 7000 }, { "b6_gN", -5 },
                                             { "b2_on", 1 }, { "b2_freq", 250 }, { "b2_gN", -3 } } },
            { u8"Vocal - 치찰음 (다이내믹)", { { "source", 9 }, { "b5_on", 1 }, { "b5_freq", 6500 }, { "b5_qT", 1.6f }, { "b5_qN", 1.6f },
                                               { "b5_dyn", 2 }, { "b5_rT", -8 }, { "b5_rN", -4 }, { "b5_thT", -34 }, { "b5_thN", -34 },
                                               { "b5_raT", 4 }, { "b5_raN", 4 } } },
            { u8"Vocal - 선명하게", { { "source", 9 }, { "b0_on", 1 }, { "b0_freq", 80 }, { "b0_freq2", 80 },
                                      { "b2_on", 1 }, { "b2_freq", 260 }, { "b2_gN", -2.5f },
                                      { "b4_on", 1 }, { "b4_freq", 3200 }, { "b4_gN", 2.5f }, { "b4_qN", 0.8f },
                                      { "b6_on", 1 }, { "b6_type", 3 }, { "b6_freq", 10000 }, { "b6_gN", 2 }, { "b6_gT", 0 } } },
            { u8"Vocal - 파열음 줄이기", { { "source", 9 }, { "b1_on", 1 }, { "b1_type", 0 }, { "b1_freq", 140 }, { "b1_gT", -9 } } },
            { u8"Acoustic Guitar - 피킹 부드럽게", { { "source", 6 }, { "b5_on", 1 }, { "b5_freq", 4000 }, { "b5_gT", -5 }, { "b5_qT", 0.8f },
                                                     { "b2_on", 1 }, { "b2_freq", 200 }, { "b2_gN", -2 } } },
            { u8"Acoustic Guitar - 바디 살리기", { { "source", 6 }, { "b2_on", 1 }, { "b2_freq", 180 }, { "b2_gN", 3 },
                                                   { "b6_on", 1 }, { "b6_type", 3 }, { "b6_freq", 9000 }, { "b6_gT", 2.5f } } },
            { u8"Piano - 해머 줄이고 울림 살리기", { { "source", 8 }, { "b4_on", 1 }, { "b4_freq", 2500 }, { "b4_gT", -4 },
                                                     { "b2_on", 1 }, { "b2_freq", 300 }, { "b2_gN", 1.5f },
                                                     { "b6_on", 1 }, { "b6_type", 3 }, { "b6_freq", 8000 }, { "b6_gN", 2 } } },
            { u8"Bass - 핑거 노이즈 줄이기", { { "source", 5 }, { "b5_on", 1 }, { "b5_freq", 2800 }, { "b5_gT", -6 }, { "b5_qT", 0.9f },
                                               { "b1_on", 1 }, { "b1_type", 0 }, { "b1_freq", 90 }, { "b1_gN", 2.5f } } },
            { u8"Bass - 어택 또렷하게", { { "source", 5 }, { "b4_on", 1 }, { "b4_freq", 900 }, { "b4_gT", 4 },
                                          { "b2_on", 1 }, { "b2_freq", 220 }, { "b2_gN", -2.5f } } },
            { u8"Mix - 트랜지언트 넓게 (Side)", { { "b6_on", 1 }, { "b6_type", 3 }, { "b6_freq", 6000 }, { "b6_gT", 3 }, { "b6_gN", 0 },
                                                  { "b6_pmode", 5 } } },
            { u8"Mix - 저역 토널 정리 (Mid 유지)", { { "b1_on", 1 }, { "b1_type", 0 }, { "b1_freq", 120 }, { "b1_gN", -4 }, { "b1_gT", 0 },
                                                     { "b1_pmode", 5 } } },
        };
        return presets;
    }
}

PresetManager::PresetManager (juce::AudioProcessorValueTreeState& s) : state (s)
{
    current = { juce::String::fromUTF8 (factory()[0].name), Current::factory };
    refresh();
}

static juce::File& userDirectoryOverride()
{
    static juce::File dir;
    return dir;
}

juce::File PresetManager::getUserDirectory()
{
    if (userDirectoryOverride() != juce::File())
        return userDirectoryOverride();
    return juce::File::getSpecialLocation (juce::File::userDocumentsDirectory)
               .getChildFile (JucePlugin_Name).getChildFile ("Presets");
}

void PresetManager::setUserDirectoryForTesting (const juce::File& dir)
{
    userDirectoryOverride() = dir;
}

static std::atomic<int> folderChanges { 0 };
int PresetManager::getFolderChanges() noexcept { return folderChanges.load(); }

void PresetManager::refresh()
{
    userFiles.clear();
    auto dir = getUserDirectory();
    if (dir.isDirectory())
    {
        for (const auto& f : dir.findChildFiles (juce::File::findFiles, false, "*.xml"))
            userFiles.add (f);
        struct ByName
        {
            static int compareElements (const juce::File& a, const juce::File& b)
            {
                return a.getFileNameWithoutExtension().compareNatural (b.getFileNameWithoutExtension());
            }
        } cmp;
        userFiles.sort (cmp);
    }
    currentIndex = indexOf (current);      // (it can have moved, or be gone)
}

int PresetManager::getNumFactory() const { return (int) factory().size(); }

juce::StringArray PresetManager::getNames() const
{
    juce::StringArray names;
    for (auto& p : factory())
        names.add (juce::String::fromUTF8 (p.name));
    for (auto& f : userFiles)
        names.add (f.getFileNameWithoutExtension());
    return names;
}

int PresetManager::indexOf (const Current& c) const
{
    if (c.origin == Current::factory)
    {
        for (size_t i = 0; i < factory().size(); ++i)
            if (c.name == juce::String::fromUTF8 (factory()[i].name))
                return (int) i;
    }
    else if (c.origin == Current::user)
    {
        // (compared as files: upper and lower case are the same to Windows and macOS)
        const int i = userFiles.indexOf (getUserDirectory().getChildFile (c.name + ".xml"));
        if (i >= 0)
            return getNumFactory() + i;
    }
    return -1;
}

void PresetManager::setCurrent (const Current& c)
{
    current = c;
    currentIndex = indexOf (c);
}

PresetManager::Current PresetManager::findByName (const juce::String& name) const
{
    const Current f { name, Current::factory };
    return indexOf (f) >= 0 ? f : Current { name, Current::user };
}

void PresetManager::loaded (const Current& c)
{
    const auto before = current;
    setCurrent (c);
    if (onLoaded != nullptr && before != current)
        onLoaded (before);
}

// presets leave the view / bypass settings alone, and the Source too while Source Lock is on
bool PresetManager::skip (const juce::String& id) const
{
    if (pid::isGlobal (id))
        return true;
    return id == pid::source && state.getRawParameterValue (pid::srclock)->load() > 0.5f;
}

// Sets every sound parameter once, straight to the preset's value or else to its default, and leaves alone what is there
// already: a parameter that does not change sends the host nothing, and the audio never runs through a half-loaded preset.
void PresetManager::apply (const Values& values)
{
    for (auto* p : state.processor.getParameters())
    {
        auto* rp = dynamic_cast<juce::RangedAudioParameter*> (p);
        if (rp == nullptr || skip (rp->getParameterID()))
            continue;
        const auto given = values.find (rp->getParameterID());
        const float target = given != values.end() ? rp->convertTo0to1 (given->second) : rp->getDefaultValue();
        if (std::abs (rp->getValue() - target) < 1.0e-6f)      // (a value does not come back from the parameter to the last bit)
            continue;
        rp->beginChangeGesture();
        rp->setValueNotifyingHost (target);
        rp->endChangeGesture();
    }
}

void PresetManager::applyTree (const juce::ValueTree& tree)
{
    Values values;
    for (int i = 0; i < tree.getNumChildren(); ++i)
    {
        auto child = tree.getChild (i);
        const auto id = child.getProperty ("id").toString();
        const float v = (float) child.getProperty ("value");
        if (id.isNotEmpty() && child.hasProperty ("value") && std::isfinite (v))
            values[id] = v;
    }
    apply (values);
}

bool PresetManager::load (int index)
{
    const int nF = getNumFactory();
    if (index < 0 || index >= nF + userFiles.size())
        return false;
    if (index >= nF)
        return loadFromFile (userFiles[index - nF]);

    Values values;
    for (auto& kv : factory()[(size_t) index].values)
        values[kv.first] = (float) kv.second;
    apply (values);
    loaded ({ getNames()[index], Current::factory });
    return true;
}

bool PresetManager::step (int delta)
{
    refresh();                   // (another window can have saved one meanwhile)
    const int n = getNumFactory() + userFiles.size();
    int i = juce::jmax (0, currentIndex);
    for (int tries = 0; tries < n; ++tries)      // (past a file that cannot be loaded, not stuck in front of it)
    {
        i = (i + delta + n) % n;
        if (load (i))
            return true;
    }
    return false;
}

bool PresetManager::saveToFile (const juce::File& file)
{
    auto xml = state.copyState().createXml();
    if (xml == nullptr || ! file.getParentDirectory().createDirectory() || ! xml->writeTo (file))
        return false;
    ++folderChanges;             // (it may be the user folder)
    return true;
}

bool PresetManager::isFactoryName (const juce::String& name) const
{
    for (auto& p : factory())
    {
        const auto f = juce::String::fromUTF8 (p.name);
        if (f.equalsIgnoreCase (name.trim()) || juce::File::createLegalFileName (f).equalsIgnoreCase (juce::File::createLegalFileName (name.trim())))
            return true;
    }
    return false;
}

bool PresetManager::userPresetExists (const juce::String& name) const
{
    const auto legal = juce::File::createLegalFileName (name.trim());
    return legal.isNotEmpty() && getUserDirectory().getChildFile (legal + ".xml").existsAsFile();
}

bool PresetManager::saveUser (const juce::String& rawName)
{
    const auto name = juce::File::createLegalFileName (rawName.trim());
    if (name.isEmpty())
        return false;
    if (! saveToFile (getUserDirectory().getChildFile (name + ".xml")))
        return false;
    refresh();
    setCurrent ({ name, Current::user });
    return true;
}

bool PresetManager::loadFromFile (const juce::File& file)
{
    auto xml = juce::XmlDocument::parse (file);
    if (xml == nullptr)
        return false;
    auto tree = juce::ValueTree::fromXml (*xml);
    if (! tree.hasType (state.state.getType()))
        return false;
    applyTree (tree);
    // A file from anywhere else is none of the user's presets, also if one of them has the same name: Save would write
    // over that one.
    const bool own = file.hasFileExtension ("xml") && file.getParentDirectory() == getUserDirectory();
    if (own && ! userFiles.contains (file))
        refresh();
    loaded ({ file.getFileNameWithoutExtension(), own ? Current::user : Current::elsewhere });
    return true;
}

bool PresetManager::importFile (const juce::File& file)
{
    auto xml = juce::XmlDocument::parse (file);
    if (xml == nullptr || ! juce::ValueTree::fromXml (*xml).hasType (state.state.getType()))
        return false;
    auto dir = getUserDirectory();
    if (! dir.createDirectory())
        return false;
    const auto name = file.getFileNameWithoutExtension();
    auto dest = dir.getChildFile (name + ".xml");
    if (dest != file)
    {
        // Never over another preset, and not under a factory preset's name. (The same file once more is no other one.)
        for (int n = 2; isFactoryName (dest.getFileNameWithoutExtension()) || (dest.exists() && ! dest.hasIdenticalContentTo (file)); ++n)
            dest = dir.getChildFile (name + " (" + juce::String (n) + ").xml");
        if (! dest.exists() && ! file.copyFileTo (dest))
            return false;
        ++folderChanges;
    }
    refresh();
    return loadFromFile (dest);
}

} // namespace fx
