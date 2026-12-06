// TamerHost, macOS only: the offline-render property and the reset for a hosted Audio Unit. JUCE's Audio Unit hosting
// passes neither on (it never sets kAudioUnitProperty_OfflineRender, and the hosted instance keeps
// AudioProcessor::reset(), which does nothing), so TamerHost sends both to the Audio Unit itself.
// Kept apart from TamerHost.cpp so that the Audio Toolbox headers never meet JUCE's names there (CoreAudio's
// AudioBuffer and juce::AudioBuffer made every AudioBuffer in TamerHost.cpp ambiguous).
#include <AudioToolbox/AudioToolbox.h>

int tamerHostSetAudioUnitOffline (void* audioUnit, bool offline)
{
    const UInt32 value = offline ? 1 : 0;
    return (int) AudioUnitSetProperty (static_cast<AudioUnit> (audioUnit), kAudioUnitProperty_OfflineRender,
                                       kAudioUnitScope_Global, 0, &value, sizeof (value));
}

int tamerHostResetAudioUnit (void* audioUnit)
{
    return (int) AudioUnitReset (static_cast<AudioUnit> (audioUnit), kAudioUnitScope_Global, 0);
}
