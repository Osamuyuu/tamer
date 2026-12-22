#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "TamerEngine.h"

namespace tamer
{

namespace pid
{
    inline const juce::String depth   { "depth" };
    inline const juce::String sens    { "sens" };
    inline const juce::String q       { "q" };
    inline const juce::String attack  { "attack" };
    inline const juce::String release { "release" };
    inline const juce::String thresh  { "thresh" };
    inline const juce::String slope   { "slope" };
    inline const juce::String mix     { "mix" };
    inline const juce::String output  { "output" };
    inline const juce::String delta   { "delta" };
    inline const juce::String bypass  { "bypass" };
    inline const juce::String stmode  { "stmode" };
    inline const juce::String link    { "link" };
    inline const juce::String autogain { "autogain" };
    inline const juce::String sidechain { "sc" };
    inline const juce::String sclisten  { "sclisten" };
    inline const juce::String target    { "target" };

    /** Monitoring / gain-staging / routing switches that presets never change. */
    inline bool isGlobal (const juce::String& id)
    {
        return id == bypass || id == delta || id == autogain || id == sidechain || id == sclisten;
    }

    inline juce::String node (int index, const char* field) { return "n" + juce::String (index) + "_" + field; }
    inline juce::String sensNode (int index, const char* field) { return "s" + juce::String (index) + "_" + field; }
}

struct NodeDefault
{
    bool on;
    int type;
    float freq, amt, width;
};

/** Default node set == the approved range (low edge half at 1.2 kHz over 1 octave,
    full up to 16 kHz, zero at 20.16 kHz). */
extern const NodeDefault kNodeDefaults[kNumNodes];

/** Sensitivity curve nodes: all off by default (flat curve = the Sensitivity knob everywhere). */
extern const NodeDefault kSensNodeDefaults[kNumSensNodes];
constexpr float kSensOffsetMin = -100.0f, kSensOffsetMax = 100.0f;

constexpr float kFreqMin = 20.0f, kFreqMax = 20000.0f;
constexpr float kWidthMin = 0.1f, kWidthMax = 4.0f;
constexpr float kThreshMin = -120.0f, kThreshMax = 0.0f;

juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

/** Pretty frequency text: "850 Hz", "1.20 kHz", "12.5 kHz". */
/** The number with so many decimals; one that rounds to zero has no minus sign ("0.0", not "-0.0"). */
juce::String fixedText (float v, int decimals);
juce::String formatHz (float hz);

/** Typed numbers: full-width digits and signs become ASCII, a decimal comma becomes a point. */
juce::String normaliseNumberText (const juce::String& text);
bool hasNumber (const juce::String& text);
float parseNumber (const juce::String& text);

} // namespace tamer
