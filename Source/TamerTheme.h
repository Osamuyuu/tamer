#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

namespace tamer
{

enum class ThemeId { Dark = 0, Sakura = 1 };

/** Every colour the editor draws with; one instance per theme. */
struct Palette
{
    bool light = false;

    juce::Colour bg;                   // display and knob row
    juce::Colour bar;                  // top and bottom bars
    juce::Colour field;                // value boxes, buttons, combo boxes
    juce::Colour line;                 // outlines, separators, grid
    juce::Colour text, textDim;
    juce::Colour title;                // "TAMER"
    juce::Colour accent;               // knob arcs, Link slider fill
    juce::Colour accentText;           // small text in the accent colour (Auto Gain readout)
    juce::Colour knobTrack, knobTop, knobBottom, knobRim, knobPointer, knobShadow;
    juce::Colour sliderThumb, sliderThumbRim;
    juce::Colour buttonOn, buttonOnText, bypassOn;
    juce::Colour popupBg, popupHighlight, popupHighlightText, editorBg;
    juce::Colour thresh, threshText;
    juce::Colour reduction, reductionText;
    juce::Colour curve, sensCurve, spectrumTop, spectrumBottom;
    juce::Colour nodeRing, nodeOutline;
    juce::Colour readoutBg, readoutLine;
    juce::Colour meterWell, meterLow, meterHigh, meterClip;
    juce::Colour overlayVeil, overlayBox;
    juce::Colour nodes[6];

    juce::Colour node (int i) const noexcept { return nodes[(i % 6 + 6) % 6]; }
};

const Palette& paletteFor (ThemeId) noexcept;
const char* themeName (ThemeId) noexcept;

/** The theme in effect for every Tamer editor in this process (message thread). */
ThemeId currentTheme() noexcept;
const Palette& pal() noexcept;

/** The saved theme choice, shared by all open editors through juce::SharedResourcePointer.
    The first editor to open loads the choice; setTheme() applies it to every open editor and saves it
    (Windows: %APPDATA%\Tamer\Tamer.settings, macOS: ~/Library/Application Support/Tamer/Tamer.settings). */
class ThemeManager : public juce::ChangeBroadcaster
{
public:
    ThemeManager();

    void setTheme (ThemeId);

    static ThemeId loadSaved();        // Dark when nothing (valid) is saved
    static juce::File getSettingsFile();
    static void setSettingsFileForTesting (const juce::File&);   // keeps the user's real settings untouched

private:
    JUCE_DECLARE_NON_COPYABLE (ThemeManager)
};

} // namespace tamer
