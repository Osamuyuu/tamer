#include "TamerLookAndFeel.h"

namespace tamer
{

juce::Rectangle<float> capitalOf (const juce::FontOptions& options)
{
    const juce::Font f (options.withHeight (100.0f));
    juce::GlyphArrangement letter;
    letter.addLineOfText (f, "H", 0.0f, 0.0f);
    juce::Path outline;
    letter.createPath (outline);
    return outline.getBounds() / f.getHeightInPoints();
}

juce::FontOptions centredOnCapitals (const juce::FontOptions& options, juce::Rectangle<float> capital)
{
    // (all in the size of the letters' square; ascent + descent stays, or the letters would change their size. The middle of
    // the letter as it is drawn, not half of how far it reaches up: the capitals of Apple SD Gothic Neo stand above the baseline)
    const juce::Font f (options.withHeight (100.0f));
    const float line = (f.getAscentInPoints() + f.getDescentInPoints()) / f.getHeightInPoints(), middle = -capital.getCentreY();
    return options.withAscentOverride (0.5f * line + middle).withDescentOverride (0.5f * line - middle);
}

juce::Font uiFont (float height, bool bold)
{
    auto options = [] (float h, bool b) { return juce::FontOptions (uiTypefaceName(), h, b ? juce::Font::bold : juce::Font::plain); };
   #if JUCE_MAC
    // Apple SD Gothic Neo keeps its capitals and digits above the middle of the line: in buttons and boxes they sat too high
    auto centre = [] (const juce::FontOptions& o) { return centredOnCapitals (o, capitalOf (o)); };
    static const juce::FontOptions centred[] { centre (options (100.0f, false)), centre (options (100.0f, true)) };
    return juce::Font (centred[bold ? 1 : 0].withHeight (height));
   #else
    return juce::Font (options (height, bold));
   #endif
}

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
    const float arcW = juce::jmax (4.0f, radius * 0.11f);   // a larger knob gets a wider arc and pointer
    const float arcR = radius - 1.0f - arcW * 0.5f;
    const float angle = startAngle + pos * (endAngle - startAngle);
    const bool bipolar = slider.getProperties()["bipolar"];

    juce::Path track;
    track.addCentredArc (cx, cy, arcR, arcR, 0.0f, startAngle, endAngle, true);
    g.setColour (p.knobTrack);
    g.strokePath (track, juce::PathStrokeType (arcW, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    const float from = bipolar ? (startAngle + endAngle) * 0.5f : startAngle;
    if (std::abs (angle - from) > 0.001f)
    {
        juce::Path value;
        value.addCentredArc (cx, cy, arcR, arcR, 0.0f, juce::jmin (from, angle), juce::jmax (from, angle), true);
        g.setColour (slider.isEnabled() ? p.accent : p.textDim);
        g.strokePath (value, juce::PathStrokeType (arcW, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }

    const float bodyR = radius - 5.0f - arcW;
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
        const float pw = juce::jmax (3.0f, bodyR * 0.11f);
        pointer.addRoundedRectangle (-pw * 0.5f, -bodyR + 3.0f, pw, bodyR * 0.45f, 1.0f);
        g.setColour (p.knobPointer);
        g.fillPath (pointer, juce::AffineTransform::rotation (angle).translated (cx, cy));
    }
}

void TamerLookAndFeel::drawLinearSlider (juce::Graphics& g, int x, int y, int width, int height, float sliderPos,
                                         float, float, juce::Slider::SliderStyle, juce::Slider& s)
{
    const auto& p = pal();
    const float cy = (float) y + (float) height * 0.5f;
    if (! s.isEnabled())   // no value to read or to change: only its track and a dim thumb
    {
        g.setColour (p.line);
        g.fillRoundedRectangle ((float) x, cy - 2.5f, (float) width, 5.0f, 2.5f);
        g.setColour (p.textOff);
        g.fillEllipse (sliderPos - 5.0f, cy - 5.0f, 10.0f, 10.0f);
        return;
    }
    g.setColour (p.knobTrack);
    g.fillRoundedRectangle ((float) x, cy - 2.5f, (float) width, 5.0f, 2.5f);
    g.setColour (p.accent);
    g.fillRoundedRectangle ((float) x, cy - 2.5f, sliderPos - (float) x, 5.0f, 2.5f);
    g.setColour (p.sliderThumb);
    g.fillEllipse (sliderPos - 6.0f, cy - 6.0f, 12.0f, 12.0f);
    if (! p.sliderThumbRim.isTransparent())
    {
        g.setColour (p.sliderThumbRim);
        g.drawEllipse (sliderPos - 6.0f, cy - 6.0f, 12.0f, 12.0f, 1.6f);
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
    // halves of a two-part button: the edge they share is straight
    const bool l = ! b.isConnectedOnLeft(), rr = ! b.isConnectedOnRight();
    juce::Path shape;
    shape.addRoundedRectangle (r.getX(), r.getY(), r.getWidth(), r.getHeight(), 4.0f, 4.0f, l, rr, l, rr);
    g.setColour (c);
    g.fillPath (shape);
    g.setColour (b.getToggleState() && p.light ? p.accent : p.line);
    g.strokePath (shape, juce::PathStrokeType (1.0f));
}

// Like JUCE's, but the text is never squeezed, and on a button that is switched off it keeps a readable contrast.
void TamerLookAndFeel::drawButtonText (juce::Graphics& g, juce::TextButton& b, bool, bool)
{
    g.setFont (getTextButtonFont (b, b.getHeight()));
    g.setColour (! b.isEnabled() ? pal().textOff
                                 : b.findColour (b.getToggleState() ? juce::TextButton::textColourOnId : juce::TextButton::textColourOffId));
    g.drawText (b.getButtonText(), b.getLocalBounds(), juce::Justification::centred, false);
}

void TamerLookAndFeel::drawLabel (juce::Graphics& g, juce::Label& l)
{
    g.fillAll (l.findColour (juce::Label::backgroundColourId));
    if (! l.isBeingEdited())
    {
        g.setFont (getLabelFont (l));
        g.setColour (l.isEnabled() ? l.findColour (juce::Label::textColourId) : pal().textOff);
        const auto area = getLabelBorderSize (l).subtractedFrom (l.getLocalBounds());
        if (l.getText().containsChar ('\n'))
            g.drawFittedText (l.getText(), area, l.getJustificationType(), 2, 1.0f);
        else
            g.drawText (l.getText(), area, l.getJustificationType(), true);
    }
    if (l.isEnabled() || ! l.isBeingEdited())
        g.setColour (l.findColour (juce::Label::outlineColourId));
    g.drawRect (l.getLocalBounds());
}

// An entry that is only there to be read (the version) is quieter than the others, not half invisible.
void TamerLookAndFeel::drawPopupMenuItem (juce::Graphics& g, const juce::Rectangle<int>& area, bool isSeparator, bool isActive,
                                          bool isHighlighted, bool isTicked, bool hasSubMenu, const juce::String& text,
                                          const juce::String& shortcutKeyText, const juce::Drawable* icon,
                                          const juce::Colour* textColour)
{
    const auto dim = pal().textDim;
    LookAndFeel_V4::drawPopupMenuItem (g, area, isSeparator, true, isHighlighted && isActive, isTicked, hasSubMenu, text,
                                       shortcutKeyText, icon, isActive ? textColour : &dim);
}

juce::Font TamerLookAndFeel::getTextButtonFont (juce::TextButton& b, int h)
{
    return h > 36 ? pxFont (18.0f, true) : b.getProperties().contains ("bold") ? pxFont (15.0f, true) : pxFont (14.0f);
}
juce::Font TamerLookAndFeel::getComboBoxFont (juce::ComboBox&) { return pxFont (14.0f); }
juce::Font TamerLookAndFeel::getLabelFont (juce::Label& l) { return uiFont (l.getFont().getHeight(), l.getFont().isBold()); }
juce::Font TamerLookAndFeel::getPopupMenuFont() { return pxFont (14.0f); }

// the text gets all the room up to the arrow
void TamerLookAndFeel::positionComboBoxText (juce::ComboBox& box, juce::Label& label)
{
    label.setBorderSize ({ 0, 6, 0, 2 });
    label.setBounds (1, 1, box.getWidth() - 22, box.getHeight() - 2);
    label.setFont (getComboBoxFont (box));
}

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
