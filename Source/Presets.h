#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include <functional>
#include <map>

namespace fx
{

/** Factory presets (built in) + user presets (XML files in Documents/<Name>/Presets). */
class PresetManager
{
public:
    /** Which preset the settings came from: what the box shows and what Save writes over. A and B have one each. */
    struct Current
    {
        enum Origin { factory = 0, user, elsewhere };     // elsewhere: a file that is not in the user folder (Load...)
        juce::String name;
        Origin origin = user;
        bool operator== (const Current& o) const { return name == o.name && origin == o.origin; }
        bool operator!= (const Current& o) const { return ! (*this == o); }
    };

    explicit PresetManager (juce::AudioProcessorValueTreeState& state);

    void refresh();                               // rescan the user folder
    juce::StringArray getNames() const;           // factory first, then user
    int getNumFactory() const;
    int getCurrentIndex() const noexcept { return currentIndex; }      // -1: none of the list (a file from elsewhere, or gone)
    juce::String getCurrentName() const { return current.name; }
    const Current& getCurrent() const noexcept { return current; }
    void setCurrent (const Current&);
    Current findByName (const juce::String& name) const;      // sessions up to 1.1.1 say no more than the name
    /** Called after a preset has been loaded, with the one that was there before (for Undo). */
    std::function<void (const Current& before)> onLoaded;
    /** Goes up when a preset is written into the user folder by any instance: the lists of all windows are out of date. */
    static int getFolderChanges() noexcept;

    bool load (int index);                        // false: gone or damaged, everything stays as it is
    bool step (int delta);                        // the next one that can be loaded
    bool saveUser (const juce::String& name);     // writes over a preset of that name: ask first (the two below)
    bool isFactoryName (const juce::String& name) const;
    bool userPresetExists (const juce::String& name) const;
    bool saveToFile (const juce::File&);          // "Save as...": anywhere on disk
    bool loadFromFile (const juce::File&);        // "Load...": apply a preset file without copying it
    bool importFile (const juce::File&);          // "Import...": copy into the user folder, then load it. Never over a
                                                  // preset that is there: a name that is taken gets a number, "Lead (2)"

    static juce::File getUserDirectory();
    static void setUserDirectoryForTesting (const juce::File&);   // keeps the user's real presets untouched

private:
    using Values = std::map<juce::String, float>;            // plain values by parameter ID
    bool skip (const juce::String& id) const;
    void applyTree (const juce::ValueTree&);
    void apply (const Values&);
    int indexOf (const Current&) const;
    void loaded (const Current&);

    juce::AudioProcessorValueTreeState& state;
    juce::Array<juce::File> userFiles;
    int currentIndex = 0;
    Current current;
};

} // namespace fx
