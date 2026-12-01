#include "SpectrumView.h"

#include <cmath>
#include <iterator>

#include "Params.h"
#include "TamerLookAndFeel.h"

using namespace tamer;

namespace
{
    constexpr float kFMin = 20.0f, kFMax = 20000.0f;
    constexpr float kDbTop = 0.0f, kDbBottom = -120.0f;
    constexpr float kRedRangeDb = 20.0f;
    constexpr float kSpecReleaseDbPerS = 40.0f;
    constexpr float kRedReleaseDbPerS = 30.0f;
    constexpr float kNodeRadius = 6.5f;

    const char* const kTypeNames[] = { "Bell", "Low Cut", "High Cut" };
}

SpectrumView::SpectrumView (TamerAudioProcessor& p) : proc (p)
{
    for (int i = 0; i < kNumNodes; ++i)
    {
        nodes[i].on    = proc.apvts.getParameter (pid::node (i, "on"));
        nodes[i].type  = proc.apvts.getParameter (pid::node (i, "type"));
        nodes[i].freq  = proc.apvts.getParameter (pid::node (i, "freq"));
        nodes[i].amt   = proc.apvts.getParameter (pid::node (i, "amt"));
        nodes[i].width = proc.apvts.getParameter (pid::node (i, "width"));
    }
    threshP = proc.apvts.getParameter (pid::thresh);
    slopeP = proc.apvts.getParameter (pid::slope);
    spec.fill (kDbBottom);
    red.fill (0.0f);
    setOpaque (true);
}

void SpectrumView::resized()
{
    plot = getLocalBounds().toFloat().withTrimmedLeft (38.0f).withTrimmedBottom (20.0f)
                                     .withTrimmedTop (8.0f).withTrimmedRight (8.0f);
}

//==============================================================================
NodeParams SpectrumView::nodeParams (int i) const
{
    NodeParams n;
    n.on = plain (nodes[i].on) > 0.5f;
    n.type = juce::jlimit (0, 2, juce::roundToInt (plain (nodes[i].type)));
    n.freq = plain (nodes[i].freq);
    n.amt = plain (nodes[i].amt);
    n.width = plain (nodes[i].width);
    return n;
}

void SpectrumView::allNodeParams (NodeParams* out) const
{
    for (int i = 0; i < kNumNodes; ++i)
        out[i] = nodeParams (i);
}

float SpectrumView::xForFreq (float f) const
{
    const float t = std::log (juce::jlimit (kFMin, kFMax, f) / kFMin) / std::log (kFMax / kFMin);
    return plot.getX() + t * plot.getWidth();
}

float SpectrumView::freqForX (float x) const
{
    const float t = juce::jlimit (0.0f, 1.0f, (x - plot.getX()) / plot.getWidth());
    return kFMin * std::pow (kFMax / kFMin, t);
}

float SpectrumView::yForDb (float db) const
{
    return plot.getY() + (kDbTop - db) / (kDbTop - kDbBottom) * plot.getHeight();
}

float SpectrumView::dbForY (float y) const
{
    return kDbTop - (y - plot.getY()) / plot.getHeight() * (kDbTop - kDbBottom);
}

// Priority axis: 0 % at 97 % of the height, 100 % at 45 %, 200 % at 8 % (piecewise linear),
// so the 100 % line and the cut-node handles stay clear of the usual threshold range (-90..-60 dB).
static constexpr float kW0 = 0.97f, kW1 = 0.45f, kW2 = 0.08f;

float SpectrumView::yForW (float w) const
{
    const float t = w <= 1.0f ? kW0 + (kW1 - kW0) * w : kW1 + (kW2 - kW1) * (w - 1.0f);
    return plot.getY() + t * plot.getHeight();
}

float SpectrumView::wForY (float y) const
{
    const float t = (y - plot.getY()) / plot.getHeight();
    return t >= kW1 ? (kW0 - t) / (kW0 - kW1) : 1.0f + (kW1 - t) / (kW1 - kW2);
}

float SpectrumView::tiltDb (float f) const
{
    return plain (slopeP) * std::log2 (juce::jmax (f, 20.0f) / 1000.0f);
}

// Bell: at its amount. Cuts: at the corner where processing reaches 100 %
// (low cut: freq * 2^(w/2), high cut: freq * 2^(-w/2)).
static float cutCornerFactor (const NodeParams& n)
{
    const float half = std::pow (2.0f, juce::jmax (n.width, 0.05f) * 0.5f);
    return n.type == NodeLowCut ? half : 1.0f / half;
}

juce::Point<float> SpectrumView::nodePos (int i) const
{
    const auto n = nodeParams (i);
    if (n.type == NodeBell)
        return { xForFreq (n.freq), yForW (n.amt / 100.0f) };
    return { xForFreq (n.freq * cutCornerFactor (n)), yForW (1.0f) };
}

int SpectrumView::hitNode (juce::Point<float> p) const
{
    int best = -1;
    float bestD = kNodeRadius + 5.0f;
    for (int i = 0; i < kNumNodes; ++i)
    {
        if (plain (nodes[i].on) < 0.5f)
            continue;
        const float d = nodePos (i).getDistanceFrom (p);
        if (d < bestD)
        {
            bestD = d;
            best = i;
        }
    }
    return best;
}

bool SpectrumView::nearThreshold (juce::Point<float> p) const
{
    return plot.contains (p) && std::abs (p.y - yForDb (plain (threshP))) < 7.0f;
}

//==============================================================================
void SpectrumView::tick()
{
    const double now = juce::Time::getMillisecondCounterHiRes();
    const float dt = lastTickMs > 0.0 ? (float) juce::jlimit (0.0, 0.2, (now - lastTickMs) / 1000.0) : 0.0f;
    lastTickMs = now;

    DisplayFrame f;
    const bool fresh = proc.engine.fetchDisplay (f);
    if (fresh)
    {
        if (f.G != G)
        {
            G = f.G;
            spec.fill (kDbBottom);
            red.fill (0.0f);
        }
        for (int i = 0; i < G; ++i)
        {
            freq[(size_t) i] = f.freq[i];
            spec[(size_t) i] = juce::jmax (f.specDb[i], spec[(size_t) i] - kSpecReleaseDbPerS * dt);
            red[(size_t) i] = juce::jmax (f.redDb[i], red[(size_t) i] - kRedReleaseDbPerS * dt);
        }
    }
    else
    {
        for (int i = 0; i < G; ++i)
        {
            spec[(size_t) i] = juce::jmax (kDbBottom, spec[(size_t) i] - kSpecReleaseDbPerS * dt);
            red[(size_t) i] = juce::jmax (0.0f, red[(size_t) i] - kRedReleaseDbPerS * dt);
        }
    }
    repaint();
}

//==============================================================================
void SpectrumView::paint (juce::Graphics& g)
{
    g.fillAll (colours::bg);

    // grid
    const float freqLines[] = { 20, 50, 100, 200, 500, 1000, 2000, 5000, 10000, 20000 };
    const char* freqText[] = { "20", "50", "100", "200", "500", "1k", "2k", "5k", "10k", "20k" };
    g.setFont (uiFont (11.0f));
    for (size_t k = 0; k < std::size (freqLines); ++k)
    {
        const float x = xForFreq (freqLines[k]);
        g.setColour (colours::panelLine.withAlpha (0.8f));
        g.drawVerticalLine (juce::roundToInt (x), plot.getY(), plot.getBottom());
        g.setColour (colours::textDim);
        g.drawText (freqText[k], juce::Rectangle<float> (x - 20.0f, plot.getBottom() + 2.0f, 40.0f, 16.0f),
                    juce::Justification::centred);
    }
    for (int db = 0; db >= -120; db -= 20)
    {
        const float y = yForDb ((float) db);
        g.setColour (colours::panelLine.withAlpha (0.5f));
        g.drawHorizontalLine (juce::roundToInt (y), plot.getX(), plot.getRight());
        g.setColour (colours::textDim);
        g.drawText (juce::String (db), juce::Rectangle<float> (0.0f, y - 8.0f, 34.0f, 16.0f),
                    juce::Justification::centredRight);
    }

    g.saveState();
    g.reduceClipRegion (plot.toNearestInt());

    // input spectrum (display tilted by Slope, so the threshold reads as a flat line)
    if (G > 2)
    {
        juce::Path sp;
        bool started = false;
        for (int i = 0; i < G; ++i)
        {
            const float f = freq[(size_t) i];
            if (f < kFMin * 0.8f)
                continue;
            const float x = xForFreq (f);
            const float y = juce::jmin (plot.getBottom(), yForDb (spec[(size_t) i] + tiltDb (f)));
            if (! started) { sp.startNewSubPath (x, plot.getBottom()); sp.lineTo (x, y); started = true; }
            else           sp.lineTo (x, y);
        }
        if (started)
        {
            sp.lineTo (plot.getRight(), plot.getBottom());
            sp.closeSubPath();
            g.setGradientFill (juce::ColourGradient (colours::spectrum.withAlpha (0.85f), 0.0f, plot.getY(),
                                                     colours::spectrum.withAlpha (0.25f), 0.0f, plot.getBottom(), false));
            g.fillPath (sp);
        }
    }

    // threshold line
    {
        const float y = yForDb (plain (threshP));
        g.setColour (colours::thresh.withAlpha (hoverThresh || drag == Drag::Thresh ? 1.0f : 0.8f));
        g.drawLine (plot.getX(), y, plot.getRight(), y, hoverThresh || drag == Drag::Thresh ? 2.0f : 1.4f);
        g.fillRoundedRectangle (plot.getCentreX() - 22.0f, y - 3.5f, 44.0f, 7.0f, 2.0f);
        g.setFont (uiFont (12.0f));
        g.drawText ("Threshold " + juce::String (plain (threshP), 1) + " dB",
                    juce::Rectangle<float> (plot.getCentreX() + 28.0f, y - 18.0f, 180.0f, 16.0f),
                    juce::Justification::centredLeft);
    }

    // applied reduction (hangs from a baseline near the top)
    {
        const float base = plot.getY() + plot.getHeight() * 0.07f;
        const float pxPerDb = plot.getHeight() * 0.40f / kRedRangeDb;
        g.setColour (colours::reduction.withAlpha (0.25f));
        g.drawHorizontalLine (juce::roundToInt (base), plot.getX(), plot.getRight());
        g.setFont (uiFont (10.5f));
        g.setColour (colours::reduction.withAlpha (0.7f));
        g.drawText ("GR", juce::Rectangle<float> (plot.getRight() - 40.0f, base - 15.0f, 36.0f, 13.0f),
                    juce::Justification::centredRight);
        for (int d : { 6, 12, 18 })
            g.drawText ("-" + juce::String (d) + " dB",
                        juce::Rectangle<float> (plot.getRight() - 48.0f, base + (float) d * pxPerDb - 7.0f, 44.0f, 14.0f),
                        juce::Justification::centredRight);

        if (G > 2)
        {
            juce::Path rp;
            bool started = false;
            for (int i = 0; i < G; ++i)
            {
                const float f = freq[(size_t) i];
                if (f < kFMin * 0.8f)
                    continue;
                const float x = xForFreq (f);
                const float y = base + juce::jmin (red[(size_t) i], kRedRangeDb * 1.2f) * pxPerDb;
                if (! started) { rp.startNewSubPath (x, base); rp.lineTo (x, y); started = true; }
                else           rp.lineTo (x, y);
            }
            if (started)
            {
                juce::Path outline (rp);
                rp.lineTo (plot.getRight(), base);
                rp.closeSubPath();
                g.setColour (colours::reduction.withAlpha (0.28f));
                g.fillPath (rp);
                g.setColour (colours::reduction);
                g.strokePath (outline, juce::PathStrokeType (1.4f));
            }
        }
    }

    // priority curve
    NodeParams np[kNumNodes];
    allNodeParams (np);
    {
        juce::Path cp;
        const int steps = juce::jmax (64, (int) plot.getWidth() / 3);
        for (int s = 0; s <= steps; ++s)
        {
            const float x = plot.getX() + plot.getWidth() * (float) s / (float) steps;
            const float w = (float) nodeWeightAt (freqForX (x), np, kNumNodes);
            const float y = yForW (w);
            if (s == 0) cp.startNewSubPath (x, y);
            else        cp.lineTo (x, y);
        }
        g.setColour (colours::curve.withAlpha (0.12f));
        g.drawHorizontalLine (juce::roundToInt (yForW (1.0f)), plot.getX(), plot.getRight());
        g.setColour (colours::curve.withAlpha (0.85f));
        g.strokePath (cp, juce::PathStrokeType (1.4f));
    }

    // nodes
    for (int i = 0; i < kNumNodes; ++i)
    {
        if (! np[i].on)
            continue;
        const auto pos = nodePos (i);
        const bool hot = (i == hoverNode) || (drag == Drag::Node && i == dragNode);
        g.setColour (colours::node (i));
        g.fillEllipse (pos.x - kNodeRadius, pos.y - kNodeRadius, kNodeRadius * 2.0f, kNodeRadius * 2.0f);
        if (hot)
        {
            g.setColour (juce::Colours::white);
            g.drawEllipse (pos.x - kNodeRadius - 3.0f, pos.y - kNodeRadius - 3.0f,
                           (kNodeRadius + 3.0f) * 2.0f, (kNodeRadius + 3.0f) * 2.0f, 1.5f);
        }
    }

    g.restoreState();

    // readout
    if (mouseInside || drag != Drag::None)
    {
        juce::String txt;
        const int ni = drag == Drag::Node ? dragNode : hoverNode;
        if (ni >= 0)
        {
            const auto& n = np[ni];
            txt << kTypeNames[n.type] << "  " << formatHz (n.freq);
            if (n.type == NodeBell)
                txt << "  " << juce::String (juce::roundToInt (n.amt)) << "%";
            txt << "  " << juce::String (n.width, 2) << " oct";
        }
        else if (drag == Drag::Thresh || hoverThresh)
        {
            txt << "Threshold " << juce::String (plain (threshP), 1) << " dB";
        }
        else if (plot.contains (mousePos))
        {
            txt << formatHz (freqForX (mousePos.x)) << "   " << juce::String (dbForY (mousePos.y), 1) << " dB";
        }
        if (txt.isNotEmpty())
        {
            g.setFont (uiFont (12.0f));
            const float w = (float) juce::GlyphArrangement::getStringWidthInt (uiFont (12.0f), txt) + 14.0f;
            auto box = juce::Rectangle<float> (mousePos.x + 14.0f, mousePos.y - 24.0f, w, 18.0f);
            if (box.getRight() > plot.getRight()) box.setX (mousePos.x - 14.0f - w);
            if (box.getY() < plot.getY()) box.setY (mousePos.y + 10.0f);
            g.setColour (juce::Colour (0xe0151924));
            g.fillRoundedRectangle (box, 3.0f);
            g.setColour (colours::text);
            g.drawText (txt, box, juce::Justification::centred);
        }
    }
}

//==============================================================================
void SpectrumView::mouseMove (const juce::MouseEvent& e)
{
    mouseInside = true;
    mousePos = e.position;
    hoverNode = hitNode (e.position);
    hoverThresh = hoverNode < 0 && nearThreshold (e.position);
    setMouseCursor (hoverNode >= 0 ? juce::MouseCursor::DraggingHandCursor
                  : hoverThresh   ? juce::MouseCursor::UpDownResizeCursor
                                  : juce::MouseCursor::NormalCursor);
}

void SpectrumView::mouseExit (const juce::MouseEvent&)
{
    mouseInside = false;
    hoverNode = -1;
    hoverThresh = false;
}

void SpectrumView::mouseDown (const juce::MouseEvent& e)
{
    mousePos = e.position;
    const int ni = hitNode (e.position);

    if (e.mods.isPopupMenu())
    {
        if (ni >= 0)
            showNodeMenu (ni);
        return;
    }

    if (ni >= 0)
    {
        drag = Drag::Node;
        dragNode = ni;
        nodes[ni].freq->beginChangeGesture();
        nodes[ni].amt->beginChangeGesture();
    }
    else if (nearThreshold (e.position))
    {
        drag = Drag::Thresh;
        threshP->beginChangeGesture();
    }
}

void SpectrumView::mouseDrag (const juce::MouseEvent& e)
{
    mousePos = e.position;
    if (drag == Drag::Node && dragNode >= 0)
    {
        auto& n = nodes[dragNode];
        const auto np = nodeParams (dragNode);
        if (np.type == NodeBell)
        {
            setPlain (n.freq, juce::jlimit (kFreqMin, kFreqMax, freqForX (e.position.x)));
            setPlain (n.amt, juce::jlimit (0.0f, 200.0f, wForY (e.position.y) * 100.0f));
        }
        else
        {
            setPlain (n.freq, juce::jlimit (kFreqMin, kFreqMax, freqForX (e.position.x) / cutCornerFactor (np)));
        }
    }
    else if (drag == Drag::Thresh)
    {
        setPlain (threshP, juce::jlimit (kThreshMin, kThreshMax, dbForY (e.position.y)));
    }
}

void SpectrumView::mouseUp (const juce::MouseEvent&)
{
    if (drag == Drag::Node && dragNode >= 0)
    {
        nodes[dragNode].freq->endChangeGesture();
        nodes[dragNode].amt->endChangeGesture();
    }
    else if (drag == Drag::Thresh)
    {
        threshP->endChangeGesture();
    }
    drag = Drag::None;
    dragNode = -1;
}

void SpectrumView::mouseDoubleClick (const juce::MouseEvent& e)
{
    const int ni = hitNode (e.position);
    if (ni >= 0)
    {
        nodes[ni].on->beginChangeGesture();
        setPlain (nodes[ni].on, 0.0f);
        nodes[ni].on->endChangeGesture();
        hoverNode = -1;
        return;
    }
    if (! plot.contains (e.position) || nearThreshold (e.position))
        return;

    for (int i = 0; i < kNumNodes; ++i)
    {
        if (plain (nodes[i].on) > 0.5f)
            continue;
        auto& n = nodes[i];
        for (auto* p : { n.type, n.freq, n.amt, n.width, n.on })
            p->beginChangeGesture();
        setPlain (n.type, (float) NodeBell);
        setPlain (n.freq, juce::jlimit (kFreqMin, kFreqMax, freqForX (e.position.x)));
        setPlain (n.amt, juce::jlimit (0.0f, 200.0f, wForY (e.position.y) * 100.0f));
        setPlain (n.width, 1.0f);
        setPlain (n.on, 1.0f);
        for (auto* p : { n.type, n.freq, n.amt, n.width, n.on })
            p->endChangeGesture();
        return;
    }
}

void SpectrumView::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
{
    const int ni = hitNode (e.position);
    if (ni < 0)
    {
        Component::mouseWheelMove (e, w);
        return;
    }
    auto* p = nodes[ni].width;
    const float factor = std::pow (1.15f, (w.deltaY > 0 ? -1.0f : 1.0f) * (w.isReversed ? -1.0f : 1.0f));
    p->beginChangeGesture();
    setPlain (p, juce::jlimit (kWidthMin, kWidthMax, plain (p) * factor));
    p->endChangeGesture();
}

void SpectrumView::showNodeMenu (int i)
{
    const int type = juce::roundToInt (plain (nodes[i].type));
    juce::PopupMenu m;
    m.addItem (1, "Bell", true, type == NodeBell);
    m.addItem (2, "Low Cut", true, type == NodeLowCut);
    m.addItem (3, "High Cut", true, type == NodeHighCut);
    m.addSeparator();
    m.addItem (4, juce::String::fromUTF8 (u8"노드 삭제"));

    juce::Component::SafePointer<SpectrumView> safe (this);
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withMousePosition(),
                     [safe, i] (int r)
                     {
                         if (safe == nullptr || r == 0)
                             return;
                         auto& n = safe->nodes[i];
                         if (r >= 1 && r <= 3)
                         {
                             n.type->beginChangeGesture();
                             setPlain (n.type, (float) (r - 1));
                             n.type->endChangeGesture();
                         }
                         else if (r == 4)
                         {
                             n.on->beginChangeGesture();
                             setPlain (n.on, 0.0f);
                             n.on->endChangeGesture();
                         }
                     });
}
