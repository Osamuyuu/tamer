#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "TamerTheme.h"

namespace tamer
{

/** A system font that has Hangul glyphs (preset names and hints are Korean). */
inline juce::String uiTypefaceName()
{
   #if JUCE_MAC || JUCE_IOS
    return "Apple SD Gothic Neo";
   #else
    return "Malgun Gothic";
   #endif
}

/** The same font with the middle of its capital letters and digits in the middle of the line. (JUCE centres a line by the
    font's ascent and descent, and not every font has its letters halfway between them.) The size of the letters stays. */
juce::FontOptions centredOnCapitals (const juce::FontOptions&, juce::Rectangle<float> capital);
/** Where a font draws an H, in the size of its letters: the baseline is 0, above it is negative. */
juce::Rectangle<float> capitalOf (const juce::FontOptions&);

juce::Font uiFont (float height, bool bold = false);

/** A font by the size its letters have, in px (em). uiFont() takes JUCE's height, ascent + descent: 1.33 em in Malgun Gothic,
    1.2 em in Apple SD Gothic Neo, so the same number would give two sizes. */
inline juce::Font pxFont (float px, bool bold = false) { return uiFont (px, bold).withPointHeight (px); }

/** Width of a text in whole px, with what the system's fonts may add to the last letter. */
inline int textWidth (const juce::Font& f, const juce::String& t) { return juce::GlyphArrangement::getStringWidthInt (f, t) + 1; }

class TamerLookAndFeel : public juce::LookAndFeel_V4
{
public:
    TamerLookAndFeel();

    /** Re-colours everything drawn through this look-and-feel (call sendLookAndFeelChange() afterwards). */
    void applyPalette (const Palette&);

    void drawRotarySlider (juce::Graphics&, int x, int y, int width, int height, float sliderPos,
                           float rotaryStartAngle, float rotaryEndAngle, juce::Slider&) override;
    void drawLinearSlider (juce::Graphics&, int x, int y, int width, int height, float sliderPos,
                           float minSliderPos, float maxSliderPos, juce::Slider::SliderStyle, juce::Slider&) override;
    void drawButtonBackground (juce::Graphics&, juce::Button&, const juce::Colour& backgroundColour,
                               bool isMouseOverButton, bool isButtonDown) override;
    void drawButtonText (juce::Graphics&, juce::TextButton&, bool isMouseOverButton, bool isButtonDown) override;
    void drawLabel (juce::Graphics&, juce::Label&) override;
    void drawPopupMenuItem (juce::Graphics&, const juce::Rectangle<int>& area, bool isSeparator, bool isActive,
                            bool isHighlighted, bool isTicked, bool hasSubMenu, const juce::String& text,
                            const juce::String& shortcutKeyText, const juce::Drawable* icon,
                            const juce::Colour* textColour) override;
    juce::Font getTextButtonFont (juce::TextButton&, int buttonHeight) override;
    juce::Font getComboBoxFont (juce::ComboBox&) override;
    void positionComboBoxText (juce::ComboBox&, juce::Label&) override;
    juce::Font getLabelFont (juce::Label&) override;
    juce::Font getPopupMenuFont() override;
    void drawComboBox (juce::Graphics&, int width, int height, bool isButtonDown, int buttonX, int buttonY,
                       int buttonW, int buttonH, juce::ComboBox&) override;
};

} // namespace tamer
