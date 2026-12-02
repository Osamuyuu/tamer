#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

namespace tamer
{

/** Factory presets (built in) + user presets (XML files in Documents/Tamer/Presets). */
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
    bool saveUser (const juce::String& name);

    static juce::File getUserDirectory();
    static void setUserDirectoryForTesting (const juce::File&);   // keeps the user's real presets untouched

private:
    void resetToDefaults();
    void setPlain (const juce::String& id, float value);

    juce::AudioProcessorValueTreeState& state;
    juce::Array<juce::File> userFiles;
    int currentIndex = 0;
    juce::String currentName;
};

} // namespace tamer
