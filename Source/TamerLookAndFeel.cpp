#include "TamerLookAndFeel.h"

namespace tamer
{

TamerLookAndFeel::TamerLookAndFeel()
{
    setDefaultSansSerifTypefaceName (uiTypefaceName());
    applyPalette (pal());
}

void TamerLookAndFeel::applyPalette (const Palette& p)
{
    // start from JUCE's matching scheme so anything not themed below (caret, scrollbars ...) fits the background
    setColourScheme (p.light ? getLightColourScheme() : getDarkColourScheme());

    setColour (juce::ResizableWindow::backgroundColourId, p.bg);
    setColour (juce::Label::textColourId, p.text);
    setColour (juce::TextButton::buttonColourId, p.field);
    setColour (juce::TextButton::buttonOnColourId, p.buttonOn);
    setColour (juce::TextButton::textColourOffId, p.text);
    setColour (juce::TextButton::textColourOnId, p.buttonOnText);
    setColour (juce::ComboBox::backgroundColourId, p.field);
    setColour (juce::ComboBox::outlineColourId, p.line);
    setColour (juce::ComboBox::textColourId, p.text);
    setColour (juce::ComboBox::arrowColourId, p.textDim);
    setColour (juce::PopupMenu::backgroundColourId, p.popupBg);
    setColour (juce::PopupMenu::textColourId, p.text);
    setColour (juce::PopupMenu::headerTextColourId, p.textDim);
    setColour (juce::PopupMenu::highlightedBackgroundColourId, p.popupHighlight);
    setColour (juce::PopupMenu::highlightedTextColourId, p.popupHighlightText);
    setColour (juce::TextEditor::backgroundColourId, p.editorBg);
    setColour (juce::TextEditor::textColourId, p.text);
    setColour (juce::TextEditor::outlineColourId, p.line);
    setColour (juce::TextEditor::focusedOutlineColourId, p.accent);
    setColour (juce::Slider::thumbColourId, p.accent);
    setColour (juce::Slider::trackColourId, p.accent);
    setColour (juce::Slider::backgroundColourId, p.knobTrack);

    // value boxes are edited in place (double-click). Set for both themes: a colour set here stays when the
    // theme is switched while the window is open (white box with white text after Sakura -> Dark otherwise)
    setColour (juce::Label::textWhenEditingColourId, p.text);
    setColour (juce::Label::backgroundWhenEditingColourId, p.editorBg);
    setColour (juce::Label::outlineWhenEditingColourId, p.accent);

    if (p.light)
    {
        // keep the editor readable on white
        setColour (juce::CaretComponent::caretColourId, p.text);
        setColour (juce::TextEditor::highlightColourId, p.accent.withAlpha (0.3f));
        setColour (juce::TextEditor::highlightedTextColourId, p.text);
    }
}

void TamerLookAndFeel::drawRotarySlider (juce::Graphics& g, int x, int y, int width, int height, float pos,
                                         float startAngle, float endAngle, juce::Slider& slider)
{
    const auto& p = pal();
    const auto bounds = juce::Rectangle<float> ((float) x, (float) y, (float) width, (float) height).reduced (3.0f);
    const float radius = juce::jmin (bounds.getWidth(), bounds.getHeight()) * 0.5f;
    const float cx = bounds.getCentreX(), cy = bounds.getCentreY();
    const float arcR = radius - 3.0f;
    const float angle = startAngle + pos * (endAngle - startAngle);
    const bool bipolar = slider.getProperties()["bipolar"];

    juce::Path track;
    track.addCentredArc (cx, cy, arcR, arcR, 0.0f, startAngle, endAngle, true);
    g.setColour (p.knobTrack);
    g.strokePath (track, juce::PathStrokeType (4.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    const float from = bipolar ? (startAngle + endAngle) * 0.5f : startAngle;
    if (std::abs (angle - from) > 0.001f)
    {
        juce::Path value;
        value.addCentredArc (cx, cy, arcR, arcR, 0.0f, juce::jmin (from, angle), juce::jmax (from, angle), true);
        g.setColour (slider.isEnabled() ? p.accent : p.textDim);
        g.strokePath (value, juce::PathStrokeType (4.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }

    const float bodyR = radius - 9.0f;
    if (bodyR > 2.0f)
    {
        if (! p.knobShadow.isTransparent())
        {
            g.setColour (p.knobShadow);
            g.fillEllipse (cx - bodyR - 1.0f, cy - bodyR + 0.5f, (bodyR + 1.0f) * 2.0f, (bodyR + 1.0f) * 2.0f);
        }
        g.setGradientFill (juce::ColourGradient (p.knobTop, cx, cy - bodyR, p.knobBottom, cx, cy + bodyR, false));
        g.fillEllipse (cx - bodyR, cy - bodyR, bodyR * 2.0f, bodyR * 2.0f);
        g.setColour (p.knobRim);
        g.drawEllipse (cx - bodyR, cy - bodyR, bodyR * 2.0f, bodyR * 2.0f, 1.0f);

        juce::Path pointer;
        const float pw = 2.5f;
        pointer.addRoundedRectangle (-pw * 0.5f, -bodyR + 3.0f, pw, bodyR * 0.45f, 1.0f);
        g.setColour (p.knobPointer);
        g.fillPath (pointer, juce::AffineTransform::rotation (angle).translated (cx, cy));
    }
}

void TamerLookAndFeel::drawLinearSlider (juce::Graphics& g, int x, int y, int width, int height, float sliderPos,
                                         float, float, juce::Slider::SliderStyle, juce::Slider&)
{
    const auto& p = pal();
    const float cy = (float) y + (float) height * 0.5f;
    g.setColour (p.knobTrack);
    g.fillRoundedRectangle ((float) x, cy - 2.0f, (float) width, 4.0f, 2.0f);
    g.setColour (p.accent);
    g.fillRoundedRectangle ((float) x, cy - 2.0f, sliderPos - (float) x, 4.0f, 2.0f);
    g.setColour (p.sliderThumb);
    g.fillEllipse (sliderPos - 6.0f, cy - 6.0f, 12.0f, 12.0f);
    if (! p.sliderThumbRim.isTransparent())
    {
        g.setColour (p.sliderThumbRim);
        g.drawEllipse (sliderPos - 6.0f, cy - 6.0f, 12.0f, 12.0f, 1.2f);
    }
}

void TamerLookAndFeel::drawButtonBackground (juce::Graphics& g, juce::Button& b, const juce::Colour& bgColour,
                                             bool over, bool down)
{
    const auto& p = pal();
    auto r = b.getLocalBounds().toFloat().reduced (0.5f);
    auto c = bgColour;
    if (p.light)
    {
        // brightening does nothing to white buttons: tint towards the accent instead
        if (down)       c = c.interpolatedWith (p.accent, 0.28f);
        else if (over)  c = c.interpolatedWith (p.accent, 0.14f);
    }
    else
    {
        if (down)       c = c.brighter (0.15f);
        else if (over)  c = c.brighter (0.07f);
    }
    g.setColour (c);
    g.fillRoundedRectangle (r, 3.0f);
    g.setColour (p.line);
    g.drawRoundedRectangle (r, 3.0f, 1.0f);
}

juce::Font TamerLookAndFeel::getTextButtonFont (juce::TextButton&, int h) { return uiFont (juce::jmin (14.0f, (float) h * 0.55f)); }
juce::Font TamerLookAndFeel::getComboBoxFont (juce::ComboBox&) { return uiFont (14.0f); }
juce::Font TamerLookAndFeel::getLabelFont (juce::Label& l) { return uiFont (l.getFont().getHeight()); }
juce::Font TamerLookAndFeel::getPopupMenuFont() { return uiFont (15.0f); }

void TamerLookAndFeel::drawComboBox (juce::Graphics& g, int width, int height, bool, int, int, int, int, juce::ComboBox& box)
{
    auto r = juce::Rectangle<float> (0.0f, 0.0f, (float) width, (float) height).reduced (0.5f);
    g.setColour (box.findColour (juce::ComboBox::backgroundColourId));
    g.fillRoundedRectangle (r, 3.0f);
    g.setColour (box.findColour (juce::ComboBox::outlineColourId));
    g.drawRoundedRectangle (r, 3.0f, 1.0f);

    const float ax = (float) width - 14.0f, ay = (float) height * 0.5f;
    juce::Path arrow;
    arrow.addTriangle (ax - 4.0f, ay - 2.0f, ax + 4.0f, ay - 2.0f, ax, ay + 3.0f);
    g.setColour (box.findColour (juce::ComboBox::arrowColourId));
    g.fillPath (arrow);
}

} // namespace tamer
