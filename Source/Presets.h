#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include <functional>
#include <map>
#include <vector>

namespace tamer
{

/** Factory presets (built in) + user presets (XML files in Documents/Tamer/Presets). */
class PresetManager
{
public:
    explicit PresetManager (juce::AudioProcessorValueTreeState& state);

    void refresh();                               // rescan the user folder (keeps pointing at the current preset)
    juce::StringArray getNames() const;           // factory first, then user
    int getNumFactory() const;
    int getCurrentIndex() const noexcept { return currentIndex; }   // -1: the current preset is not in the list
    juce::String getCurrentName() const;
    bool isCurrentUser() const noexcept { return currentIsUser; }   // a user preset (it may share a factory name)
    /** savedAsUser: 1 user preset, 0 factory preset, -1 not saved (sessions from before 1.4.0). */
    void setCurrentFromState (const juce::String& name, bool modified, int savedAsUser);

    /** True when the settings no longer are what the current preset set (edited, undone, other A/B slot). */
    bool isModified() const;

    bool load (int index);                        // false: nothing was loaded (missing or unreadable file)
    void step (int delta);
    bool saveUser (const juce::String& name);
    bool userPresetExists (const juce::String& name) const;

    /** Called around a load, which sets many parameters (the processor makes it one undo step). */
    std::function<void()> onBeginLoad, onEndLoad;
    /** Called after a load or a save: the current preset's name is part of the session, but no parameter. */
    std::function<void()> onCurrentChanged;

    static juce::File getUserDirectory();
    static void setUserDirectoryForTesting (const juce::File&);   // keeps the user's real presets untouched

private:
    void apply (const std::map<juce::String, float>& plainValues);
    int indexOfUser (const juce::String& name) const;
    void takeSnapshot();
    std::vector<float> currentValues() const;

    juce::AudioProcessorValueTreeState& state;
    juce::Array<juce::File> userFiles;
    int currentIndex = 0;
    bool currentIsUser = false;
    juce::String currentName;
    std::vector<float> snapshot;   // values right after the current preset was loaded / saved
    bool modifiedOnLoad = false;   // restored session: the settings had already been changed
};

} // namespace tamer
