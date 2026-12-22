#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include <map>

namespace fx
{

/** Factory presets (built in) + user presets (XML files in Documents/<Name>/Presets). */
class PresetManager
{
public:
    explicit PresetManager (juce::AudioProcessorValueTreeState& state);

    void refresh();                               // rescan the user folder
    juce::StringArray getNames() const;           // factory first, then user
    int getNumFactory() const;
    int getCurrentIndex() const noexcept { return currentIndex; }
    juce::String getCurrentName() const;
    void setCurrentFromState (const juce::String& name);

    void load (int index);
    void step (int delta);
    bool saveUser (const juce::String& name);     // writes over a preset of that name: ask first (the two below)
    bool isFactoryName (const juce::String& name) const;
    bool userPresetExists (const juce::String& name) const;
    bool saveToFile (const juce::File&);          // "Save as...": anywhere on disk
    bool loadFromFile (const juce::File&);        // "Load...": apply a preset file without copying it
    bool importFile (const juce::File&);          // "Import...": copy into the user folder, then load it

    static juce::File getUserDirectory();
    static void setUserDirectoryForTesting (const juce::File&);   // keeps the user's real presets untouched

private:
    using Values = std::map<juce::String, float>;            // plain values by parameter ID
    bool skip (const juce::String& id) const;
    void applyTree (const juce::ValueTree&);
    void apply (const Values&);

    juce::AudioProcessorValueTreeState& state;
    juce::Array<juce::File> userFiles;
    int currentIndex = 0;
    juce::String currentName;
};

} // namespace fx
