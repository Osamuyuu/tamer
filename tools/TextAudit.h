// What a window looks like, in numbers: every text it draws (what it says, how large its letters are, its colour, where it
// stands), and the same window without its texts, so that a contrast is measured against what is really behind them.
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <memory>
#include <unordered_map>
#include <vector>

struct DrawnText
{
    juce::String text;                      // '?' for a glyph that belongs to no single character
    int letters = 0;                        // without the spaces
    float px = 0.0f;                        // size of the letters (em) at 100 %
    bool bold = false;
    bool squeezed = false;                  // letters made narrower to fit
    bool cut = false;                       // reaches out of the area that may be drawn on
    juce::Colour colour;
    juce::Rectangle<float> ink;             // what the letters cover, in pixels of the picture
    juce::Component* where = nullptr;       // the component it stands on
    float contrast = 0.0f;                  // 95 % of what is behind it is at least this far away
};

inline float luminance (juce::Colour c)
{
    auto lin = [] (float v) { return v <= 0.04045f ? v / 12.92f : std::pow ((v + 0.055f) / 1.055f, 2.4f); };
    return 0.2126f * lin (c.getFloatRed()) + 0.7152f * lin (c.getFloatGreen()) + 0.0722f * lin (c.getFloatBlue());
}

/** Contrast as WCAG 2 defines it: 1 (the same) to 21 (black on white). */
inline float contrastOf (juce::Colour a, juce::Colour b)
{
    const float la = luminance (a), lb = luminance (b);
    return (std::max (la, lb) + 0.05f) / (std::min (la, lb) + 0.05f);
}

/** Draws into an image as always, except for the texts: it writes them down instead. */
class TextRecorder : public juce::LowLevelGraphicsSoftwareRenderer
{
public:
    using Base = juce::LowLevelGraphicsSoftwareRenderer;

    TextRecorder (const juce::Image& im, float uiScale) : Base (im), scale (uiScale) { states.push_back ({}); }

    std::vector<DrawnText> texts;

    void setOrigin (juce::Point<int> o) override                 { concat (juce::AffineTransform::translation (o)); Base::setOrigin (o); }
    void addTransform (const juce::AffineTransform& t) override  { concat (t); Base::addTransform (t); }
    void saveState() override                                    { states.push_back (states.back()); Base::saveState(); }
    void restoreState() override                                 { pop(); Base::restoreState(); }
    void beginTransparencyLayer (float o) override               { states.push_back (states.back()); states.back().layer *= o; Base::beginTransparencyLayer (o); }
    void endTransparencyLayer() override                         { pop(); Base::endTransparencyLayer(); }
    void setFill (const juce::FillType& f) override              { states.back().colour = f.colour; Base::setFill (f); }
    void setOpacity (float o) override                           { states.back().colour = states.back().colour.withAlpha (o); Base::setOpacity (o); }

    void drawGlyphs (juce::Span<const uint16_t> glyphs, juce::Span<const juce::Point<float>> at, const juce::AffineTransform& t) override
    {
        const auto& state = states.back();
        const auto font = getFont();
        const auto face = font.getTypefacePtr();
        const float em = font.getHeightInPoints();
        const auto full = t.followedBy (state.transform);
        const auto clip = getClipBounds().toFloat().transformedBy (state.transform);

        DrawnText line;
        float baseline = 0.0f;
        auto finish = [&]
        {
            line.text = line.text.trimEnd();
            if (line.letters > 0)
            {
                line.cut = ! clip.expanded (0.75f).contains (line.ink);
                texts.push_back (line);
            }
            line = {};
        };
        for (size_t i = 0; i < glyphs.size(); ++i)
        {
            if (i > 0 && std::abs (at[i].y - baseline) > 0.3f * em)
                finish();   // the next line of the same text
            baseline = at[i].y;
            line.px = em * std::sqrt (std::abs (full.getDeterminant())) / scale;
            line.bold = font.isBold();
            line.squeezed = line.squeezed || font.getHorizontalScale() < 0.995f;
            line.colour = state.colour.withMultipliedAlpha (state.layer);

            const auto ink = face->getGlyphBounds ((int) glyphs[i]);
            if (ink.isEmpty())
            {
                line.text << " ";
                continue;
            }
            ++line.letters;
            line.text << juce::String::charToString (characterOf (*face, glyphs[i]));
            const auto box = ink.transformedBy (juce::AffineTransform::scale (em * font.getHorizontalScale(), em).translated (at[i]).followedBy (full));
            line.ink = line.letters == 1 ? box : line.ink.getUnion (box);
        }
        finish();
    }

private:
    struct State
    {
        juce::AffineTransform transform;
        juce::Colour colour;
        float layer = 1.0f;
    };

    void concat (const juce::AffineTransform& t) { states.back().transform = t.followedBy (states.back().transform); }
    void pop() { if (states.size() > 1) states.pop_back(); }

    // the other way round than fonts are made: from the glyph to the character
    static juce::juce_wchar characterOf (juce::Typeface& face, uint16_t glyph)
    {
        static std::map<juce::String, std::unordered_map<uint32_t, juce::juce_wchar>> tables;
        auto& table = tables[face.getName() + "/" + face.getStyle()];
        if (table.empty())
        {
            auto add = [&] (juce::juce_wchar from, juce::juce_wchar to)
            {
                for (auto c = from; c <= to; ++c)
                    if (const auto g = face.getNominalGlyphForCodepoint (c); g.has_value() && *g != 0)
                        table.emplace (*g, c);
            };
            add (0x21, 0x7e);        // ASCII
            add (0xb7, 0xb7);        // middle dot
            add (0x2010, 0x2026);    // dashes, ellipsis
            add (0xac00, 0xd7a3);    // Hangul
        }
        const auto it = table.find (glyph);
        return it != table.end() ? it->second : (juce::juce_wchar) '?';
    }

    float scale;
    std::vector<State> states;
};

/** One look at a window. */
struct WindowLook
{
    std::vector<DrawnText> texts;
    juce::Image behind;      // the window without its texts
    float scale = 1.0f;
};

/** scale: the UI scale the window is drawn at. The window has to be visible (not on the desktop, only its flag). */
inline WindowLook lookAt (juce::Component& window, float scale)
{
    WindowLook look;
    look.scale = scale;
    look.behind = juce::Image (juce::Image::RGB, window.getWidth(), window.getHeight(), true, juce::SoftwareImageType());
    {
        TextRecorder recorder (look.behind, scale);
        juce::Graphics g (recorder);
        window.paintEntireComponent (g, true);
        look.texts = std::move (recorder.texts);
    }

    const juce::Image::BitmapData pixels (look.behind, juce::Image::BitmapData::readOnly);
    std::vector<float> behind;
    for (auto& t : look.texts)
    {
        t.where = window.getComponentAt (t.ink.getCentre());
        const auto area = t.ink.getSmallestIntegerContainer().getIntersection (look.behind.getBounds());
        behind.clear();
        for (int y = area.getY(); y < area.getBottom(); ++y)
            for (int x = area.getX(); x < area.getRight(); ++x)
            {
                const auto under = pixels.getPixelColour (x, y);
                behind.push_back (contrastOf (under.overlaidWith (t.colour), under));
            }
        if (! behind.empty())
        {
            const auto nth = behind.begin() + (std::ptrdiff_t) (behind.size() / 20);
            std::nth_element (behind.begin(), nth, behind.end());
            t.contrast = *nth;
        }
    }
    return look;
}

/** A line of this colour that crosses the column x between two heights (pixels of the picture): how thick it is and how far
    it stands out from what is above and below it. Nothing found: 0. */
struct LineLook { float thickness = 0.0f, contrast = 0.0f; };

inline LineLook lineAt (const WindowLook& look, juce::Colour colour, int x, int top, int bottom)
{
    auto distance = [] (juce::Colour a, juce::Colour b)
    {
        return std::abs (a.getRed() - b.getRed()) + std::abs (a.getGreen() - b.getGreen()) + std::abs (a.getBlue() - b.getBlue());
    };
    const auto area = look.behind.getBounds();
    if (x < 0 || x >= area.getWidth())
        return {};
    int best = -1, bestDistance = 60;
    for (int y = juce::jmax (0, top); y < juce::jmin (bottom, area.getHeight()); ++y)
        if (const int d = distance (look.behind.getPixelAt (x, y), colour); d < bestDistance)
        {
            bestDistance = d;
            best = y;
        }
    if (best < 0)
        return {};

    const int away = juce::roundToInt (6.0f * look.scale);
    const auto line = look.behind.getPixelAt (x, best);
    const auto above = look.behind.getPixelAt (x, juce::jmax (0, best - away)), below = look.behind.getPixelAt (x, juce::jmin (area.getHeight() - 1, best + away));
    LineLook l;
    l.contrast = std::min (contrastOf (line, above), contrastOf (line, below));
    // rows at its edges count as much as they are covered
    for (int y = best - away; y <= best + away; ++y)
    {
        if (y < 0 || y >= area.getHeight())
            continue;
        const auto side = y < best ? above : below;
        const float whole = (float) juce::jmax (1, distance (line, side));
        const float part = 1.0f - (float) distance (look.behind.getPixelAt (x, y), line) / whole;
        l.thickness += juce::jlimit (0.0f, 1.0f, part);
    }
    l.thickness /= look.scale;
    return l;
}
