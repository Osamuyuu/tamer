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

    const char* const kAmountTypeNames[] = { "Bell", "Low Cut", "High Cut" };
    const char* const kSensTypeNames[] = { "Bell", "Low Shelf", "High Shelf" };

    juce::String ko (const char* utf8) { return juce::String::fromUTF8 (utf8); }

    std::function<double()>& uiClock()
    {
        static std::function<double()> clock;
        return clock;
    }
}

float SpectrumView::testNodeRadius() { return kNodeRadius; }

double tamer::uiNowMs()
{
    const auto& clock = uiClock();
    return clock != nullptr ? clock() : juce::Time::getMillisecondCounterHiRes();
}

void tamer::setUiClockForTesting (std::function<double()> clock)
{
    uiClock() = std::move (clock);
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
    for (int i = 0; i < kNumSensNodes; ++i)
    {
        sensNodes[i].on    = proc.apvts.getParameter (pid::sensNode (i, "on"));
        sensNodes[i].type  = proc.apvts.getParameter (pid::sensNode (i, "type"));
        sensNodes[i].freq  = proc.apvts.getParameter (pid::sensNode (i, "freq"));
        sensNodes[i].amt   = proc.apvts.getParameter (pid::sensNode (i, "amt"));
        sensNodes[i].width = proc.apvts.getParameter (pid::sensNode (i, "width"));
    }
    threshP = proc.apvts.getParameter (pid::thresh);
    slopeP = proc.apvts.getParameter (pid::slope);
    bypassRaw = proc.apvts.getRawParameterValue (pid::bypass);
    spec.fill (kDbBottom);
    red.fill (0.0f);
    redMax.fill (0.0f);
    setOpaque (true);

    for (auto* b : { &amountButton, &sensButton })
    {
        b->setClickingTogglesState (false);
        addAndMakeVisible (*b);
    }
    // what the engine collected while no window was open is not this window's history
    {
        DisplayFrame stale;
        proc.engine.fetchDisplay (stale);
    }
    amountButton.onClick = [this] { setCurve (Curve::Amount); };
    sensButton.onClick = [this] { setCurve (Curve::Sens); };
    setCurve (proc.uiCurveMode == 1 ? Curve::Sens : Curve::Amount);
}

SpectrumView::~SpectrumView()
{
    stopDrag();
}

void SpectrumView::visibilityChanged()
{
    if (! isVisible())
        stopDrag();
}

// Ends a drag without a mouse-up: closes the parameter gestures it opened and lets go of Band Listen.
void SpectrumView::stopDrag()
{
    if (drag == Drag::Node && dragNode >= 0)
    {
        refs (curve, dragNode).freq->endChangeGesture();
        refs (curve, dragNode).amt->endChangeGesture();
    }
    else if (drag == Drag::Thresh)
    {
        threshP->endChangeGesture();
    }
    else if (drag == Drag::Audition)
    {
        proc.engine.clearAudition();
    }
    drag = Drag::None;
    dragNode = -1;
}

juce::String SpectrumView::getTooltip()
{
    if (mouseInside && drag == Drag::None && ! grLabelArea.isEmpty() && grLabelArea.contains (mousePos))
        return ko (u8"가장 많이 깎인 양과 그 주파수. 클릭하면 지우고 다시 기록");
    return {};
}

void SpectrumView::resetGrPeak()
{
    redMax.fill (0.0f);
    grPeakDb = grPeakHz = 0.0f;
    grLabelText.clear();
    grLabelArea = {};
    repaint();
}

int SpectrumView::nearestGrid (float hz) const
{
    int best = 0;
    for (int i = 1; i < G; ++i)
        if (std::abs (freq[(size_t) i] - hz) < std::abs (freq[(size_t) best] - hz))
            best = i;
    return best;
}

void SpectrumView::resized()
{
    header = getLocalBounds().removeFromTop (28);
    plot = getLocalBounds().toFloat().withTrimmedLeft (38.0f).withTrimmedBottom (20.0f)
                                     .withTrimmedTop (30.0f).withTrimmedRight (8.0f);
    const int x0 = juce::roundToInt (plot.getX());
    amountButton.setBounds (x0, 4, 72, 21);
    sensButton.setBounds (x0 + 74, 4, 92, 21);
}

void SpectrumView::setCurve (Curve c)
{
    if (drag == Drag::Node)
        stopDrag();   // the node being dragged belongs to the curve that is about to be put away
    curve = c;
    proc.uiCurveMode = c == Curve::Sens ? 1 : 0;
    amountButton.setToggleState (c == Curve::Amount, juce::dontSendNotification);
    sensButton.setToggleState (c == Curve::Sens, juce::dontSendNotification);
    hoverNode = -1;
    wheelNode = wheelHoldNode = -1;
    notice.clear();
    repaint();
}

void SpectrumView::setSidechainStatus (ScStatus s)
{
    if (s != scStatus)
    {
        scStatus = s;
        repaint (header);
    }
}

//==============================================================================
NodeParams SpectrumView::nodeParams (Curve c, int i) const
{
    const auto& r = refs (c, i);
    NodeParams n;
    n.on = plain (r.on) > 0.5f;
    n.type = juce::jlimit (0, 2, juce::roundToInt (plain (r.type)));
    n.freq = plain (r.freq);
    n.amt = plain (r.amt);
    n.width = plain (r.width);
    return n;
}

void SpectrumView::allNodeParams (Curve c, NodeParams* out) const
{
    for (int i = 0; i < numNodes (c); ++i)
        out[i] = nodeParams (c, i);
}

float SpectrumView::wToValue (Curve c, float w) noexcept
{
    return c == Curve::Amount ? juce::jlimit (0.0f, 200.0f, w * 100.0f)
                              : juce::jlimit (kSensOffsetMin, kSensOffsetMax, (w - 1.0f) * 100.0f);
}

// Where a node's handle sits relative to its frequency parameter. Bell: at the frequency.
// Amount cuts: at the corner where processing reaches 100 % (low cut: freq * 2^(w/2), high cut: freq * 2^(-w/2)).
// Sensitivity shelves: at the corner where the full offset is reached (low: freq * 2^(-w/2), high: freq * 2^(w/2)).
float SpectrumView::cornerFactor (Curve c, const NodeParams& n) noexcept
{
    if (n.type == 0)
        return 1.0f;
    const float half = std::pow (2.0f, juce::jmax (n.width, 0.05f) * 0.5f);
    const bool up = c == Curve::Amount ? n.type == NodeLowCut : n.type == SensHighShelf;
    return up ? half : 1.0f / half;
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
// The sensitivity curve uses the same axis: offset 0 on the 100 % line, +100 at the top, -100 at the bottom.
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

juce::Point<float> SpectrumView::nodePos (Curve c, int i) const
{
    const auto n = nodeParams (c, i);
    if (c == Curve::Amount && n.type != NodeBell)
        return { xForFreq (n.freq * cornerFactor (c, n)), yForW (1.0f) };
    return { xForFreq (n.freq * cornerFactor (c, n)), yForW (valueToW (c, n.amt)) };
}

int SpectrumView::hitNode (juce::Point<float> p) const
{
    int best = -1;
    float bestD = kNodeRadius + 5.0f;
    for (int i = 0; i < numNodes (curve); ++i)
    {
        if (plain (refs (curve, i).on) < 0.5f)
            continue;
        const float d = nodePos (curve, i).getDistanceFrom (p);
        if (d < bestD)
        {
            bestD = d;
            best = i;
        }
    }
    return best;
}

// The handle of a cut or shelf node sits at its corner and moves sideways when the width changes. The node the wheel
// started on stays the wheel's node until the pointer really moves away or onto another handle. (JUCE sends a mouse move
// after every wheel event, at the position the pointer had already: that is no move.)
int SpectrumView::nodeForPointer (juce::Point<float> p) const
{
    const int hit = hitNode (p);
    if (wheelHoldNode >= 0 && wheelHoldNode < numNodes (curve) && plain (refs (curve, wheelHoldNode).on) >= 0.5f)
    {
        const float d = p.getDistanceFrom (wheelHoldPos);
        if (d <= 2.0f || (hit < 0 && d < kNodeRadius + 5.0f))
            return wheelHoldNode;
    }
    return hit;
}

bool SpectrumView::nearThreshold (juce::Point<float> p) const
{
    return plot.contains (p) && std::abs (p.y - yForDb (plain (threshP))) < 7.0f;
}

//==============================================================================
void SpectrumView::tick()
{
    // Analysis frames arrive in bursts when the host processes large buffers: update the curves only when a new
    // frame arrived (falling by the time since the last update) and hold them in between; with no frames for a
    // while (transport stopped) they fall normally. Repaint every tick for mouse feedback.
    const double now = tamer::uiNowMs();
    if (drag == Drag::Audition)
        proc.engine.setAudition (audHz, audWidth);   // keep-alive: the engine lets go if this stops coming
    DisplayFrame f;
    const bool fresh = proc.engine.fetchDisplay (f);
    if (fresh)
        lastFrameMs = now;
    if (! fresh && now - lastFrameMs < 250.0)
    {
        repaint();
        return;
    }
    const float dt = lastUpdateMs > 0.0 ? (float) juce::jlimit (0.0, 0.5, (now - lastUpdateMs) / 1000.0) : 0.0f;
    lastUpdateMs = now;

    if (fresh)
    {
        if (f.G != G)
        {
            G = f.G;
            spec.fill (kDbBottom);
            red.fill (0.0f);
            redMax.fill (0.0f);
            grPeakDb = grPeakHz = 0.0f;
        }
        const bool counts = bypassRaw->load() < 0.5f;   // bypassed: nothing is cut, nothing to hold
        for (int i = 0; i < G; ++i)
        {
            freq[(size_t) i] = f.freq[i];
            spec[(size_t) i] = juce::jmax (f.specDb[i], spec[(size_t) i] - kSpecReleaseDbPerS * dt);
            red[(size_t) i] = juce::jmax (f.redDb[i], red[(size_t) i] - kRedReleaseDbPerS * dt);
            if (counts && f.redPeakDb[i] > redMax[(size_t) i])
            {
                redMax[(size_t) i] = f.redPeakDb[i];
                if (redMax[(size_t) i] > grPeakDb && f.freq[i] >= kFMin)
                {
                    grPeakDb = redMax[(size_t) i];
                    grPeakHz = f.freq[i];
                }
            }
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
void SpectrumView::drawCurve (juce::Graphics& g, Curve c, bool active) const
{
    const auto& p = pal();
    NodeParams np[kNumNodes];
    allNodeParams (c, np);

    if (! active && c == Curve::Sens)
    {
        bool any = false;
        for (int i = 0; i < kNumSensNodes; ++i)
            any = any || np[i].on;
        if (! any)
            return;   // flat sensitivity curve: nothing to show behind the amount curve
    }

    juce::Path cp;
    const int steps = juce::jmax (64, (int) plot.getWidth() / 3);
    for (int s = 0; s <= steps; ++s)
    {
        const float x = plot.getX() + plot.getWidth() * (float) s / (float) steps;
        const double f = freqForX (x);
        const float w = c == Curve::Amount ? (float) nodeWeightAt (f, np, kNumNodes)
                                           : 1.0f + (float) sensOffsetAt (f, np, kNumSensNodes) / 100.0f;
        const float y = yForW (w);
        if (s == 0) cp.startNewSubPath (x, y);
        else        cp.lineTo (x, y);
    }

    const auto colour = c == Curve::Amount ? p.curve : p.sensCurve;
    if (! active)
    {
        g.setColour (colour.withAlpha (0.3f));
        g.strokePath (cp, juce::PathStrokeType (1.2f));
        return;
    }

    g.setColour (colour.withAlpha (0.12f));
    g.drawHorizontalLine (juce::roundToInt (yForW (1.0f)), plot.getX(), plot.getRight());
    g.setColour (colour.withAlpha (0.85f));
    g.strokePath (cp, juce::PathStrokeType (1.4f));

    for (int i = 0; i < numNodes (c); ++i)
    {
        if (! np[i].on)
            continue;
        const auto pos = nodePos (c, i);
        const bool hot = (i == hoverNode) || (drag == Drag::Node && i == dragNode);
        g.setColour (c == Curve::Amount ? p.node (i) : p.sensCurve);
        g.fillEllipse (pos.x - kNodeRadius, pos.y - kNodeRadius, kNodeRadius * 2.0f, kNodeRadius * 2.0f);
        if (! p.nodeOutline.isTransparent())
        {
            g.setColour (p.nodeOutline);
            g.drawEllipse (pos.x - kNodeRadius, pos.y - kNodeRadius, kNodeRadius * 2.0f, kNodeRadius * 2.0f, 1.5f);
        }
        if (hot)
        {
            g.setColour (p.nodeRing);
            g.drawEllipse (pos.x - kNodeRadius - 3.0f, pos.y - kNodeRadius - 3.0f,
                           (kNodeRadius + 3.0f) * 2.0f, (kNodeRadius + 3.0f) * 2.0f, 1.5f);
        }
    }
}

void SpectrumView::paint (juce::Graphics& g)
{
    const auto& p = pal();
    g.fillAll (p.bg);

    // grid
    const float freqLines[] = { 20, 50, 100, 200, 500, 1000, 2000, 5000, 10000, 20000 };
    const char* freqText[] = { "20", "50", "100", "200", "500", "1k", "2k", "5k", "10k", "20k" };
    g.setFont (uiFont (11.0f));
    for (size_t k = 0; k < std::size (freqLines); ++k)
    {
        const float x = xForFreq (freqLines[k]);
        g.setColour (p.line.withAlpha (0.8f));
        g.drawVerticalLine (juce::roundToInt (x), plot.getY(), plot.getBottom());
        g.setColour (p.textDim);
        g.drawText (freqText[k], juce::Rectangle<float> (x - 20.0f, plot.getBottom() + 2.0f, 40.0f, 16.0f),
                    juce::Justification::centred);
    }
    for (int db = 0; db >= -120; db -= 20)
    {
        const float y = yForDb ((float) db);
        g.setColour (p.line.withAlpha (0.5f));
        g.drawHorizontalLine (juce::roundToInt (y), plot.getX(), plot.getRight());
        g.setColour (p.textDim);
        g.drawText (juce::String (db), juce::Rectangle<float> (0.0f, y - 8.0f, 34.0f, 16.0f),
                    juce::Justification::centredRight);
    }

    // sidechain status, in the header next to the curve buttons
    if (scStatus != ScStatus::Off)
    {
        juce::String txt;
        juce::Colour col = p.textDim;
        switch (scStatus)
        {
            case ScStatus::Active:       txt = ko (u8"사이드체인 신호로 감지 중"); break;
            case ScStatus::Listening:    txt = ko (u8"사이드체인 입력 듣는 중 (Listen)"); col = p.accentText; break;
            case ScStatus::NotConnected: txt = ko (u8"사이드체인 입력이 연결되지 않음 (DAW에서 사이드체인 연결)"); col = p.meterClip; break;
            case ScStatus::Silent:       txt = ko (u8"사이드체인 신호 없음 (연결 안 됨 또는 무음)"); col = p.meterClip; break;
            case ScStatus::Off:          break;
        }
        g.setFont (uiFont (12.0f));
        g.setColour (col);
        const int left = sensButton.getRight() + 12;
        g.drawText (txt, juce::Rectangle<int> (left, header.getY(), juce::jmax (0, (int) plot.getRight() - left), header.getHeight()),
                    juce::Justification::centred, true);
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
            g.setGradientFill (juce::ColourGradient (p.spectrumTop, 0.0f, plot.getY(),
                                                     p.spectrumBottom, 0.0f, plot.getBottom(), false));
            g.fillPath (sp);
        }
    }

    // threshold line
    {
        const float y = yForDb (plain (threshP));
        const float a = hoverThresh || drag == Drag::Thresh ? 1.0f : 0.8f;
        g.setColour (p.thresh.withAlpha (a));
        g.drawLine (plot.getX(), y, plot.getRight(), y, hoverThresh || drag == Drag::Thresh ? 2.0f : 1.4f);
        g.fillRoundedRectangle (plot.getCentreX() - 22.0f, y - 3.5f, 44.0f, 7.0f, 2.0f);
        g.setFont (uiFont (12.0f));
        g.setColour (p.threshText.withAlpha (a));
        g.drawText ("Threshold " + juce::String (plain (threshP), 1) + " dB",
                    juce::Rectangle<float> (plot.getCentreX() + 28.0f, y - 18.0f, 180.0f, 16.0f),
                    juce::Justification::centredLeft);
    }

    // applied reduction (hangs from a baseline near the top). The scale is short enough that "-18 dB" stays clear of
    // the 100 % line, where every cut-node handle sits (the High Cut one under the label at the right edge): at the
    // smallest window 20 px between them, at 0.40 of the height for 20 dB it was 6 px and the handle hid the label.
    {
        const float base = plot.getY() + plot.getHeight() * 0.07f;
        const float pxPerDb = plot.getHeight() * 0.35f / kRedRangeDb;
        g.setColour (p.reduction.withAlpha (0.25f));
        g.drawHorizontalLine (juce::roundToInt (base), plot.getX(), plot.getRight());
        g.setFont (uiFont (12.0f));
        g.setColour (p.reductionText);
        g.drawText ("GR", juce::Rectangle<float> (plot.getRight() - 40.0f, base - 17.0f, 36.0f, 15.0f),
                    juce::Justification::centredRight);
        for (int k = 0; k < 3; ++k)
        {
            const int d = 6 * (k + 1);
            grScaleArea[k] = juce::Rectangle<float> (plot.getRight() - 54.0f, base + (float) d * pxPerDb - 8.0f, 50.0f, 16.0f);
            g.drawText ("-" + juce::String (d) + " dB", grScaleArea[k], juce::Justification::centredRight);
        }

        // largest cut since the last reset: number next to "GR" (click it to reset), thin hold line below
        grLabelText.clear();
        grLabelArea = {};
        if (grPeakDb >= 0.1f)
        {
            grLabelText = "Max -" + juce::String (grPeakDb, 1) + " dB @ " + formatHz (grPeakHz);
            const float tw = (float) juce::GlyphArrangement::getStringWidthInt (uiFont (12.0f), grLabelText) + 8.0f;
            grLabelArea = juce::Rectangle<float> (plot.getRight() - 40.0f - tw, base - 17.0f, tw, 15.0f);
            if (grLabelArea.getX() >= plot.getX() + 44.0f)   // room next to the axis label, else leave it out
                g.drawText (grLabelText, grLabelArea, juce::Justification::centredRight);
            else
                grLabelArea = {};
        }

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
                g.setColour (p.reduction.withAlpha (0.28f));
                g.fillPath (rp);
                g.setColour (p.reduction);
                g.strokePath (outline, juce::PathStrokeType (1.4f));
            }

            if (grPeakDb >= 0.1f)
            {
                juce::Path hp;
                bool hs = false;
                for (int i = 0; i < G; ++i)
                {
                    const float f = freq[(size_t) i];
                    if (f < kFMin * 0.8f)
                        continue;
                    const float x = xForFreq (f);
                    const float y = base + juce::jmin (redMax[(size_t) i], kRedRangeDb * 1.2f) * pxPerDb;
                    if (! hs) { hp.startNewSubPath (x, y); hs = true; }
                    else      hp.lineTo (x, y);
                }
                g.setColour (p.reductionText.withAlpha (0.75f));
                g.strokePath (hp, juce::PathStrokeType (1.0f));
            }
        }
    }

    // Band Listen: the band that is being heard
    if (drag == Drag::Audition)
    {
        const float half = std::pow (2.0f, audWidth * 0.5f);
        const float x0 = xForFreq (audHz / half), x1 = xForFreq (audHz * half), xc = xForFreq (audHz);
        g.setColour (p.accent.withAlpha (0.16f));
        g.fillRect (juce::Rectangle<float> (x0, plot.getY(), juce::jmax (1.0f, x1 - x0), plot.getHeight()));
        g.setColour (p.accent.withAlpha (0.9f));
        g.drawVerticalLine (juce::roundToInt (xc), plot.getY(), plot.getBottom());
    }

    // curves: the one not being edited faintly behind, the edited one with its nodes on top
    const Curve other = curve == Curve::Amount ? Curve::Sens : Curve::Amount;
    drawCurve (g, other, false);
    drawCurve (g, curve, true);

    // axis of the edited curve, at the left edge of the plot
    {
        const auto col = (curve == Curve::Amount ? p.curve : p.sensCurve).withAlpha (0.75f);
        const char* const amountText[] = { "200%", "100%", "0%" };
        const char* const sensText[] = { "+100", "0", "-100" };
        const float ws[] = { 2.0f, 1.0f, 0.0f };
        const float dy[] = { 2.0f, -13.0f, -15.0f };   // top label under its line, clear of the GR baseline
        g.setFont (uiFont (10.5f));
        g.setColour (col);
        for (int k = 0; k < 3; ++k)
        {
            const float y = yForW (ws[k]);
            g.drawText (curve == Curve::Amount ? amountText[k] : sensText[k],
                        juce::Rectangle<float> (plot.getX() + 4.0f, y + dy[k], 40.0f, 12.0f),
                        juce::Justification::centredLeft);
        }
    }

    g.restoreState();

    // readout
    readoutText.clear();
    if (mouseInside || drag != Drag::None)
    {
        juce::String txt;
        const int ni = drag == Drag::Node ? dragNode : hoverNode;
        if (drag == Drag::Audition)
        {
            txt << "Listen " << formatHz (audHz) << "  " << juce::String (audWidth, 2) << " oct";
            if (proc.apvts.getRawParameterValue (pid::delta)->load() > 0.5f)
                txt << "  (Delta)";
        }
        else if (notice.isNotEmpty())
        {
            txt = notice;
        }
        else if (ni >= 0)
        {
            const auto n = nodeParams (curve, ni);
            if (curve == Curve::Amount)
            {
                txt << kAmountTypeNames[n.type] << "  " << formatHz (n.freq);
                if (n.type == NodeBell)
                    txt << "  " << juce::String (juce::roundToInt (n.amt)) << "%";
            }
            else
            {
                const int r = juce::roundToInt (n.amt);
                txt << "Sens " << kSensTypeNames[n.type] << "  " << formatHz (n.freq)
                    << "  " << (r > 0 ? "+" : "") << juce::String (r) << "%";
            }
            txt << "  " << juce::String (n.width, 2) << " oct";
        }
        else if (drag == Drag::Thresh || hoverThresh)
        {
            txt << "Threshold " << juce::String (plain (threshP), 1) << " dB";
        }
        else if (plot.contains (mousePos))
        {
            const float hz = freqForX (mousePos.x);
            txt << formatHz (hz) << "   " << juce::String (dbForY (mousePos.y), 1) << " dB";
            if (G > 2)
            {
                const float r = red[(size_t) nearestGrid (hz)];
                if (r >= 0.1f)
                    txt << "   GR -" << juce::String (r, 1) << " dB";
            }
        }
        readoutText = txt;
        if (txt.isNotEmpty())
        {
            g.setFont (uiFont (12.0f));
            const float w = (float) juce::GlyphArrangement::getStringWidthInt (uiFont (12.0f), txt) + 14.0f;
            auto box = juce::Rectangle<float> (mousePos.x + 14.0f, mousePos.y - 24.0f, w, 18.0f);
            if (box.getRight() > plot.getRight()) box.setX (mousePos.x - 14.0f - w);
            if (box.getY() < plot.getY()) box.setY (mousePos.y + 10.0f);
            g.setColour (p.readoutBg);
            g.fillRoundedRectangle (box, 3.0f);
            if (! p.readoutLine.isTransparent())
            {
                g.setColour (p.readoutLine);
                g.drawRoundedRectangle (box, 3.0f, 1.0f);
            }
            g.setColour (p.text);
            g.drawText (txt, box, juce::Justification::centred);
        }
    }
}

//==============================================================================
void SpectrumView::mouseMove (const juce::MouseEvent& e)
{
    mouseInside = true;
    mousePos = e.position;
    if (notice.isNotEmpty() && e.position.getDistanceFrom (noticePos) > 12.0f)
        notice.clear();
    hoverNode = nodeForPointer (e.position);
    if (hoverNode != wheelHoldNode)
        wheelHoldNode = -1;
    hoverThresh = hoverNode < 0 && nearThreshold (e.position);
    setMouseCursor (hoverNode >= 0 ? juce::MouseCursor::DraggingHandCursor
                  : hoverThresh   ? juce::MouseCursor::UpDownResizeCursor
                                  : juce::MouseCursor::NormalCursor);
}

void SpectrumView::mouseExit (const juce::MouseEvent&)
{
    mouseInside = false;
    hoverNode = wheelHoldNode = -1;
    hoverThresh = false;
    notice.clear();
}

void SpectrumView::mouseDown (const juce::MouseEvent& e)
{
    mousePos = e.position;
    notice.clear();
    wheelNode = wheelHoldNode = -1;
    if (drag != Drag::None)
        stopDrag();   // a press while something is still held (its mouse-up never arrived)
    const int ni = hitNode (e.position);
    const bool onLabel = ni < 0 && ! grLabelArea.isEmpty() && grLabelArea.contains (e.position);
    // A double-click arrives after its second press, and the first one has cleared the label by then: remember that
    // the click sequence began on the label, so the double-click does not add a node there.
    pressOnLabel = onLabel || (pressOnLabel && e.getNumberOfClicks() > 1);

    if (e.mods.isPopupMenu())
    {
        if (ni >= 0)
            showNodeMenu (ni);
        return;
    }

    if (e.mods.isAltDown())
    {
        // Band Listen: hear only the band under the mouse for as long as the button is held
        if (plot.contains (e.position))
        {
            drag = Drag::Audition;
            audHz = freqForX (e.position.x);
            proc.engine.setAudition (audHz, audWidth);
        }
        return;
    }

    if (ni >= 0)
    {
        drag = Drag::Node;
        dragNode = ni;
        refs (curve, ni).freq->beginChangeGesture();
        refs (curve, ni).amt->beginChangeGesture();
    }
    else if (onLabel)
    {
        resetGrPeak();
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
        const auto& n = refs (curve, dragNode);
        const auto np = nodeParams (curve, dragNode);
        if (curve == Curve::Amount)
        {
            if (np.type == NodeBell)
            {
                setPlain (n.freq, juce::jlimit (kFreqMin, kFreqMax, freqForX (e.position.x)));
                setPlain (n.amt, juce::jlimit (0.0f, 200.0f, wForY (e.position.y) * 100.0f));
            }
            else
            {
                setPlain (n.freq, juce::jlimit (kFreqMin, kFreqMax, freqForX (e.position.x) / cornerFactor (curve, np)));
            }
        }
        else
        {
            setPlain (n.freq, juce::jlimit (kFreqMin, kFreqMax, freqForX (e.position.x) / cornerFactor (curve, np)));
            setPlain (n.amt, wToValue (Curve::Sens, wForY (e.position.y)));
        }
    }
    else if (drag == Drag::Thresh)
    {
        setPlain (threshP, juce::jlimit (kThreshMin, kThreshMax, dbForY (e.position.y)));
    }
    else if (drag == Drag::Audition)
    {
        audHz = freqForX (e.position.x);
        proc.engine.setAudition (audHz, audWidth);
    }
}

void SpectrumView::mouseUp (const juce::MouseEvent&)
{
    stopDrag();
}

void SpectrumView::mouseDoubleClick (const juce::MouseEvent& e)
{
    // with Alt held the second press is Band Listen again: no node is removed or added
    if (e.mods.isAltDown())
        return;

    const int ni = hitNode (e.position);
    if (ni >= 0)
    {
        auto* on = refs (curve, ni).on;
        on->beginChangeGesture();
        setPlain (on, 0.0f);
        on->endChangeGesture();
        hoverNode = -1;
        return;
    }
    if (! plot.contains (e.position) || nearThreshold (e.position) || pressOnLabel
        || (! grLabelArea.isEmpty() && grLabelArea.contains (e.position)))
        return;

    for (int i = 0; i < numNodes (curve); ++i)
    {
        const auto& n = refs (curve, i);
        if (plain (n.on) > 0.5f)
            continue;
        for (auto* p : { n.type, n.freq, n.amt, n.width, n.on })
            p->beginChangeGesture();
        setPlain (n.type, 0.0f);   // Bell
        setPlain (n.freq, juce::jlimit (kFreqMin, kFreqMax, freqForX (e.position.x)));
        setPlain (n.amt, wToValue (curve, wForY (e.position.y)));
        setPlain (n.width, 1.0f);
        setPlain (n.on, 1.0f);
        for (auto* p : { n.type, n.freq, n.amt, n.width, n.on })
            p->endChangeGesture();
        return;
    }

    // every node of this curve is in use: say so instead of doing nothing
    notice = ko (u8"노드는 최대 ") + juce::String (numNodes (curve)) + ko (u8"개");
    noticePos = e.position;
    mousePos = e.position;
    repaint();
}

// How many 15 % steps a wheel event is worth: one wheel notch = one step.
//  - Windows: 120 units per notch (JUCE deltaY 0.234); high-resolution wheels and touchpads send parts of that
//    and move in proportion.
//  - macOS: events without precise deltas (a mouse wheel) come in another unit (JUCE scales them by 10 / 256),
//    so each of them is one step, as in 1.3; precise deltas (trackpad, Magic Mouse: isSmooth, many small events
//    per swipe) move in proportion.
//  - The momentum that continues after the fingers have left a trackpad (isInertial) and a sideways scroll
//    (deltaY 0) do nothing.
float SpectrumView::wheelSteps (const juce::MouseWheelDetails& w) noexcept
{
    if (w.deltaY == 0.0f || w.isInertial)
        return 0.0f;
    constexpr float notch = 0.5f * 120.0f / 256.0f;
   #if JUCE_MAC
    const float s = w.isSmooth ? w.deltaY / notch : (w.deltaY > 0.0f ? 1.0f : -1.0f);
   #else
    const float s = w.deltaY / notch;
   #endif
    return juce::jlimit (-1.0f, 1.0f, s) * (w.isReversed ? -1.0f : 1.0f);
}

void SpectrumView::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
{
    const float steps = wheelSteps (w);

    if (drag == Drag::Audition)
    {
        if (steps != 0.0f)
        {
            audWidth = juce::jlimit (0.1f, 4.0f, audWidth * std::pow (1.15f, -steps));
            proc.engine.setAudition (audHz, audWidth);
            repaint();
        }
        return;
    }

    const int ni = nodeForPointer (e.position);
    if (ni < 0)
    {
        Component::mouseWheelMove (e, w);
        return;
    }
    if (steps == 0.0f)
        return;
    if (ni != wheelHoldNode || e.position.getDistanceFrom (wheelHoldPos) > 2.0f)       // (the pointer followed its handle)
    {
        wheelHoldNode = ni;
        wheelHoldPos = e.position;
    }

    auto* p = refs (curve, ni).width;
    // a wheel turn has no mouse-down: it starts its own undo step, further turns on the same node join it
    const bool sameTurn = wheelNode == ni && wheelCurve == curve && wheelSerial == proc.getUndoSerial();
    {
        const juce::ScopedValueSetter<bool> join (proc.joinUndoStep, sameTurn);
        p->beginChangeGesture();
        setPlain (p, juce::jlimit (kWidthMin, kWidthMax, plain (p) * std::pow (1.15f, -steps)));
        p->endChangeGesture();
    }
    wheelNode = ni;
    wheelCurve = curve;
    wheelSerial = proc.getUndoSerial();
}

void SpectrumView::showNodeMenu (int i, juce::Component* parentForTesting)
{
    const Curve c = curve;
    const int type = juce::roundToInt (plain (refs (c, i).type));
    const auto* names = c == Curve::Amount ? kAmountTypeNames : kSensTypeNames;
    juce::PopupMenu m;
    for (int t = 0; t < 3; ++t)
        m.addItem (t + 1, names[t], true, type == t);
    m.addSeparator();
    m.addItem (4, ko (u8"노드 삭제"));
    m.setLookAndFeel (&getLookAndFeel());   // the menu is a window of its own: without this it comes up in JUCE's default look

    auto options = juce::PopupMenu::Options().withTargetComponent (this).withMousePosition();
    if (parentForTesting != nullptr)
        options = options.withParentComponent (parentForTesting);
    juce::Component::SafePointer<SpectrumView> safe (this);
    m.showMenuAsync (options,
                     [safe, c, i] (int r)
                     {
                         if (safe == nullptr || r == 0)
                             return;
                         const auto& n = safe->refs (c, i);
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
