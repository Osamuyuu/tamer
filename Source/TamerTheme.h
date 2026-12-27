#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

namespace tamer
{

enum class ThemeId { Dark = 0, Sakura = 1 };
enum class ViewId { Simple = 0, Full = 1 };   // the controls one needs, large, or all of them

/** Every colour the editor draws with; one instance per theme. */
struct Palette
{
    bool light = false;

    juce::Colour bg;                   // display and knob row
    juce::Colour bar;                  // top and bottom bars
    juce::Colour field;                // value boxes, buttons, combo boxes
    juce::Colour line;                 // outlines, separators
    juce::Colour grid;                 // grid of the display
    juce::Colour text, textDim;
    juce::Colour textOff;              // text on a control that is switched off
    juce::Colour title;                // "TAMER"
    juce::Colour accent;               // knob arcs, Link slider fill
    juce::Colour accentText;           // small text in the accent colour (Auto Gain readout)
    juce::Colour knobTrack, knobTop, knobBottom, knobRim, knobPointer, knobShadow;
    juce::Colour sliderThumb, sliderThumbRim;
    juce::Colour buttonOn, buttonOnText, bypassOn, bypassOnText;
    juce::Colour listenOn, listenOnText;   // Simple view: "LISTEN: ..." while one hears something else than the result
    juce::Colour popupBg, popupHighlight, popupHighlightText, editorBg;
    juce::Colour thresh, threshText;
    juce::Colour reduction, reductionText;
    juce::Colour curve, sensCurve, spectrumTop, spectrumBottom, spectrumLine;
    juce::Colour nodeRing, nodeOutline;
    juce::Colour readoutBg, readoutLine;
    juce::Colour meterWell, meterLow, meterHigh;
    juce::Colour meterClip;            // warnings, and the box around a peak above 0 dB
    juce::Colour meterClipText;        // the number in that box
    juce::Colour overlayVeil, overlayBox;
    juce::Colour nodes[6];

    juce::Colour node (int i) const noexcept { return nodes[(i % 6 + 6) % 6]; }
};

const Palette& paletteFor (ThemeId) noexcept;
const char* themeName (ThemeId) noexcept;

/** The theme in effect for every Tamer editor in this process (message thread). */
ThemeId currentTheme() noexcept;
const Palette& pal() noexcept;

/** What there is room for on the window's screen (without the taskbar); before the window shows, on the screen the mouse is on.
    Empty: not known. */
juce::Rectangle<int> screenArea (const juce::Component& window);
void setScreenAreaForTesting (juce::Rectangle<int>);   // empty: the real one again

/** What is remembered about the window per computer, not per project: theme, UI scale and view. Shared by all open
    editors through juce::SharedResourcePointer: the first editor to open loads it, a change goes to every open editor and is
    saved (Windows: %APPDATA%\Tamer\Tamer.settings, macOS: ~/Library/Application Support/Tamer/Tamer.settings).
    A file that is there but cannot be read changes nothing: what this process showed last stays. When another program holds
    it while the first window of a process opens, it is read again every second until it can be. */
class ThemeManager : public juce::ChangeBroadcaster,
                     private juce::Timer
{
public:
    ThemeManager();

    void setTheme (ThemeId);
    void setScale (float);             // 0.75 .. 2.0
    float getScale() const noexcept { return scale; }
    void setView (ViewId);
    ViewId getView() const noexcept { return view; }

    void readAgain();                  // (what the timer does)

    static ThemeId loadSaved();        // Sakura unless Dark was picked
    static float loadSavedScale();     // 1.0 unless another scale was picked
    static ViewId loadSavedView();     // Simple unless Full was picked
    static juce::File getSettingsFile();
    static void setSettingsFileForTesting (const juce::File&);   // keeps the user's real settings untouched

private:
    void timerCallback() override { readAgain(); }
    bool load();
    void save (const juce::String& key, const juce::var& value);

    float scale = 1.0f;
    ViewId view = ViewId::Simple;

    JUCE_DECLARE_NON_COPYABLE (ThemeManager)
};

} // namespace tamer
