#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

namespace tamer
{

namespace colours
{
    const juce::Colour bg         { 0xff0a0c12 };
    const juce::Colour panel      { 0xff10131b };
    const juce::Colour panelLine  { 0xff1f2430 };
    const juce::Colour text       { 0xffc9ced8 };
    const juce::Colour textDim    { 0xff6b7280 };
    const juce::Colour accent     { 0xfff2a93b };
    const juce::Colour knobTrack  { 0xff262b36 };
    const juce::Colour thresh     { 0xfff5c518 };
    const juce::Colour reduction  { 0xff7bd88f };
    const juce::Colour curve      { 0xffe6e6e6 };
    const juce::Colour spectrum   { 0xff474d5c };
    const juce::Colour buttonOn   { 0xff2f6f4a };
    const juce::Colour bypassOn   { 0xff8a3b3b };

    inline juce::Colour node (int i)
    {
        static const juce::uint32 c[] = { 0xff7ed957, 0xff5ec8e5, 0xffe58ce5, 0xff7aa8f0, 0xfff08a7a, 0xfff0d27a };
        return juce::Colour (c[(size_t) ((i % 6 + 6) % 6)]);
    }
}

/** A system font that has Hangul glyphs (preset names and hints are Korean). */
inline juce::String uiTypefaceName()
{
   #if JUCE_MAC || JUCE_IOS
    return "Apple SD Gothic Neo";
   #else
    return "Malgun Gothic";
   #endif
}

inline juce::Font uiFont (float height, bool bold = false)
{
    return juce::Font (juce::FontOptions (uiTypefaceName(), height, bold ? juce::Font::bold : juce::Font::plain));
}

class TamerLookAndFeel : public juce::LookAndFeel_V4
{
public:
    TamerLookAndFeel();

    void drawRotarySlider (juce::Graphics&, int x, int y, int width, int height, float sliderPos,
                           float rotaryStartAngle, float rotaryEndAngle, juce::Slider&) override;
    void drawLinearSlider (juce::Graphics&, int x, int y, int width, int height, float sliderPos,
                           float minSliderPos, float maxSliderPos, juce::Slider::SliderStyle, juce::Slider&) override;
    void drawButtonBackground (juce::Graphics&, juce::Button&, const juce::Colour& backgroundColour,
                               bool isMouseOverButton, bool isButtonDown) override;
    juce::Font getTextButtonFont (juce::TextButton&, int buttonHeight) override;
    juce::Font getComboBoxFont (juce::ComboBox&) override;
    juce::Font getLabelFont (juce::Label&) override;
    juce::Font getPopupMenuFont() override;
    void drawComboBox (juce::Graphics&, int width, int height, bool isButtonDown, int buttonX, int buttonY,
                       int buttonW, int buttonH, juce::ComboBox&) override;
};

} // namespace tamer
