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
    constexpr float kNodeRadius = 7.5f;
    constexpr float kTextPx = 14.0f;           // axes, scales, labels in the plot
    constexpr float kTextH = 18.0f;            // the height of a line of it
    constexpr float kGrBase = 0.07f;           // the reduction hangs from this part of the height
    constexpr float kGrRange = 0.35f;          // and this part of the height is kRedRangeDb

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

void SpectrumView::setSimple (bool s)
{
    if (s == simple)
        return;
    stopDrag();
    simple = s;
    curve = ! simple && proc.uiCurveMode == 1 ? Curve::Sens : Curve::Amount;
    amountButton.setToggleState (curve == Curve::Amount, juce::dontSendNotification);
    sensButton.setToggleState (curve == Curve::Sens, juce::dontSendNotification);
    amountButton.setVisible (! simple);
    sensButton.setVisible (! simple);
    hoverNode = wheelNode = wheelHoldNode = -1;
    hoverThresh = false;
    notice.clear();
    resized();
    repaint();
}

void SpectrumView::setHeaderRoom (int px)
{
    if (px != headerRoom)
    {
        headerRoom = px;
        repaint (header);
    }
}

// In the Simple view the line is there when it does something: Threshold or Slope moved away from the default.
bool SpectrumView::thresholdShown() const
{
    auto atDefault = [] (const juce::RangedAudioParameter* p) { return p->getCurrentValueAsText() == p->getText (p->getDefaultValue(), 0); };
    return ! simple || ! atDefault (threshP) || ! atDefault (slopeP);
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

juce::String SpectrumView::getHint() const
{
    if (drag == Drag::Audition)
        return ko (u8"대역 듣기 — 이 대역만 들립니다   좌우로 끌기: 주파수   휠: 폭   버튼을 놓으면 끝");
    if (drag == Drag::Node || (mouseInside && hoverNode >= 0))
    {
        const auto n = nodeParams (curve, drag == Drag::Node ? dragNode : hoverNode);
        if (curve == Curve::Sens)
            return ko (u8"노드 — 끌기: 주파수와 민감도 (위 = 더 예민하게)   휠: 폭   우클릭: 종류   더블클릭: 삭제");
        return n.type == NodeBell ? ko (u8"노드 — 끌기: 주파수와 깎는 비율 (위 = 더 많이)   휠: 폭   우클릭: 종류   더블클릭: 삭제")
                                  : ko (u8"노드 — 끌기: 어디까지 깎을지   휠: 기울기   우클릭: 종류   더블클릭: 삭제");
    }
    if (drag == Drag::Thresh || (mouseInside && hoverThresh))
        return ko (u8"Threshold — 이 선보다 작은 소리는 건드리지 않습니다   위아래로 끌기: 조절 (Shift: 미세하게)");
    if (mouseInside && ! scArea.isEmpty() && scArea.contains (mousePos))
    {
        switch (scStatus)
        {
            case ScStatus::Active:       return ko (u8"사이드체인으로 들어온 소리로 어디를 깎을지 정하는 중입니다");
            case ScStatus::Listening:    return ko (u8"사이드체인으로 들어온 소리가 들립니다. Listen을 끄면 이 트랙의 소리로 돌아갑니다");
            case ScStatus::NotConnected: return ko (u8"SC가 켜져 있지만 연결된 것이 없습니다. DAW에서 이 플러그인의 사이드체인에 트랙을 보내세요");
            case ScStatus::Silent:       return ko (u8"SC가 켜져 있지만 사이드체인으로 들어오는 소리가 없습니다");
            case ScStatus::Off:          break;
        }
    }
    if (mouseInside && ! grLabelArea.isEmpty() && grLabelArea.contains (mousePos))
        return ko (u8"가장 많이 깎인 양과 그 주파수 — 클릭하면 지우고 다시 기록");
    if (simple && mouseInside && plot.contains (mousePos))
        return pal().light ? ko (u8"분홍 = 들어온 소리   파랑 = 깎는 양   선 = 어디를 깎을지 (점: 끌어서 이동, 더블클릭: 추가·삭제)")
                           : ko (u8"회색 = 들어온 소리   초록 = 깎는 양   흰 선 = 어디를 깎을지 (점: 끌어서 이동, 더블클릭: 추가·삭제)");
    if (simple && mouseInside && header.toFloat().contains (mousePos))
        return ko (u8"최근 1.5초 동안 가장 많이 깎은 양과 그 주파수");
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
    // the room beside the plot follows the widths of the numbers in it: every system has its own font
    header = getLocalBounds().removeFromTop (headerHeight());
    const auto font = pxFont (kTextPx);
    plot = getLocalBounds().toFloat().withTrimmedTop ((float) headerHeight() + 4.0f).withTrimmedBottom ((float) kAxisHeight)
                                     .withTrimmedLeft ((float) textWidth (font, "-120") + 10.0f)
                                     .withTrimmedRight ((float) juce::jmax (textWidth (font, "-18 dB"), textWidth (font, ko (u8"깎는 양"))) + 12.0f);
    int x = juce::roundToInt (plot.getX());
    for (auto* b : { &amountButton, &sensButton })
    {
        b->setBounds (x, 3, textWidth (font, b->getButtonText()) + 26, 27);
        x = b->getRight() + 2;
    }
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
    return thresholdShown() && plot.contains (p) && std::abs (p.y - yForDb (plain (threshP))) < 7.0f;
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
    trackNow (fresh ? &f : nullptr, now);
    if (bursts.between (now, fresh))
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

// The largest cut of the last moment: a larger one shows at once, a smaller one when the larger is 1.5 s old, so that the
// number can be read. With no new audio it goes out after the same time.
void SpectrumView::trackNow (const DisplayFrame* f, double ms)
{
    if (f != nullptr && bypassRaw->load() < 0.5f)
    {
        Cut most;
        for (int i = 0; i < f->G; ++i)
            if (f->freq[i] >= kFMin && f->redPeakDb[i] > most.db)
                most = { f->redPeakDb[i], f->freq[i] };
        recentCuts.add (ms, most.db, most.hz);
    }
    const auto* p = recentCuts.get (ms);
    nowCut = p != nullptr ? Cut { p->value, p->extra } : Cut();
}

//==============================================================================
float SpectrumView::curveY (Curve c, float x) const
{
    NodeParams np[kNumNodes];
    allNodeParams (c, np);
    const double f = freqForX (x);
    return yForW (c == Curve::Amount ? (float) nodeWeightAt (f, np, kNumNodes)
                                     : 1.0f + (float) sensOffsetAt (f, np, kNumSensNodes) / 100.0f);
}

bool SpectrumView::curveRunsThrough (juce::Rectangle<float> box) const
{
    const auto b = box.expanded (4.0f, 2.0f);
    float lo = 1.0e9f, hi = -1.0e9f;
    for (float x = juce::jmax (plot.getX(), b.getX()); x <= juce::jmin (plot.getRight(), b.getRight()) + 3.0f; x += 4.0f)
    {
        const float y = curveY (curve, x);
        lo = juce::jmin (lo, y);
        hi = juce::jmax (hi, y);
    }
    if (hi >= b.getY() && lo <= b.getBottom())
        return true;
    for (int i = 0; i < numNodes (curve); ++i)
    {
        if (plain (refs (curve, i).on) < 0.5f)
            continue;
        const auto pos = nodePos (curve, i);
        if (pos.getDistanceFrom (box.getConstrainedPoint (pos)) < kNodeRadius + 4.0f)
            return true;
    }
    return false;
}

// The scale of the curve being edited, at the left edge of the plot: each number above its line or below it, where neither
// the curve nor another line runs through it, else it is left out.
void SpectrumView::placeCurveScale()
{
    const float ws[] = { 2.0f, 1.0f, 0.0f };
    const float w = (float) textWidth (pxFont (kTextPx), curve == Curve::Amount ? "200 %" : "+100");
    const float base = plot.getY() + plot.getHeight() * kGrBase, ty = yForDb (plain (threshP));
    for (int k = 0; k < 3; ++k)
    {
        curveScaleArea[k] = {};
        const float y = yForW (ws[k]);
        for (const float top : { y - kTextH - 3.0f, y + 3.0f })
        {
            const juce::Rectangle<float> box (plot.getX() + 5.0f, top, w, kTextH);
            auto through = [&box] (float line) { return line > box.getY() - 1.0f && line < box.getBottom() + 1.0f; };
            if (plot.contains (box) && ! through (base) && ! (thresholdShown() && through (ty)) && ! curveRunsThrough (box))
            {
                curveScaleArea[k] = box;
                break;
            }
        }
    }
}

// "Threshold -90.0 dB" next to the grip in the middle of its line, or as near to it as there is a free place.
void SpectrumView::placeThresholdLabel (float w)
{
    const float y = yForDb (plain (threshP)), cx = plot.getCentreX();
    const float base = plot.getY() + plot.getHeight() * kGrBase;
    const auto area = plot.reduced (4.0f, 1.0f);
    for (float off = 28.0f; off < plot.getWidth() * 0.5f; off += 10.0f)
    {
        for (const float x : { cx + off, cx - off - w })
        {
            // above the line, below it, or (near 0 dB) below the line the cut hangs from
            for (const float top : { y - kTextH - 2.0f, y + 3.0f, y < base ? base + 3.0f : y + 3.0f })
            {
                const juce::Rectangle<float> box (x, top, w, kTextH);
                bool free = area.contains (box) && (base < box.getY() - 1.0f || base > box.getBottom() + 1.0f);
                for (auto& s : curveScaleArea)
                    free = free && ! s.expanded (6.0f, 0.0f).intersects (box);
                if (free && ! curveRunsThrough (box))
                {
                    threshLabelArea = box;
                    return;
                }
            }
        }
    }
    threshLabelArea = { cx + 28.0f, y - kTextH - 2.0f > plot.getY() ? y - kTextH - 2.0f : y + 3.0f, w, kTextH };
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
        g.setColour (colour.withAlpha (0.35f));
        g.strokePath (cp, juce::PathStrokeType (1.5f));
        return;
    }

    g.setColour (colour.withAlpha (0.18f));
    g.drawHorizontalLine (juce::roundToInt (yForW (1.0f)), plot.getX(), plot.getRight());
    g.setColour (colour);
    g.strokePath (cp, juce::PathStrokeType (2.0f));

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
                           (kNodeRadius + 3.0f) * 2.0f, (kNodeRadius + 3.0f) * 2.0f, 2.0f);
        }
    }
}

// The numbers around the plot: frequencies below, the spectrum's level at the left, the reduction's scale at the right.
void SpectrumView::drawAxes (juce::Graphics& g)
{
    const auto& p = pal();
    const auto font = pxFont (kTextPx);
    g.setFont (font);

    const float freqLines[] = { 20, 50, 100, 200, 500, 1000, 2000, 5000, 10000, 20000 };
    const char* freqText[] = { "20", "50", "100", "200", "500", "1k", "2k", "5k", "10k", "20k" };
    for (size_t k = 0; k < std::size (freqLines); ++k)
    {
        const float x = xForFreq (freqLines[k]);
        g.setColour (p.grid);
        g.drawVerticalLine (juce::roundToInt (x), plot.getY(), plot.getBottom());
        // the first and the last number stay within the plot's width, clear of the level scale beside it
        const float w = (float) textWidth (font, freqText[k]);
        const float left = k == 0 ? plot.getX() : k + 1 == std::size (freqLines) ? plot.getRight() - w : x - w * 0.5f;
        g.setColour (p.textDim);
        g.drawText (freqText[k], juce::Rectangle<float> (left, plot.getBottom() + 4.0f, w, kTextH), juce::Justification::centred, false);
    }
    for (int db = 0; db >= -120; db -= 20)
    {
        const float y = yForDb ((float) db);
        g.setColour (p.grid);
        g.drawHorizontalLine (juce::roundToInt (y), plot.getX(), plot.getRight());
        g.setColour (p.textDim);
        g.drawText (juce::String (db), juce::Rectangle<float> (0.0f, y - kTextH * 0.5f, plot.getX() - 7.0f, kTextH),
                    juce::Justification::centredRight, false);
    }

    const float base = plot.getY() + plot.getHeight() * kGrBase;
    const float pxPerDb = plot.getHeight() * kGrRange / kRedRangeDb;
    g.setColour (p.reductionText);
    for (int k = 0; k <= 3; ++k)
    {
        const float y = base + (float) (6 * k) * pxPerDb;
        const juce::Rectangle<float> box (plot.getRight() + 9.0f, y - kTextH * 0.5f, (float) getWidth() - plot.getRight() - 9.0f, kTextH);
        g.fillRect (juce::Rectangle<float> (plot.getRight() + 1.0f, y - 0.75f, 5.0f, 1.5f));
        g.drawText (k > 0 ? "-" + juce::String (6 * k) + " dB" : simple ? ko (u8"깎는 양") : juce::String ("GR"), box,
                    juce::Justification::centredLeft, false);
        if (k > 0)
            grScaleArea[k - 1] = box;
    }
}

// "지금 최대 -6.0 dB · 10.4 kHz", the largest thing in the window besides the knobs' values.
float SpectrumView::drawNow (juce::Graphics& g)
{
    const auto& p = pal();
    struct Part { juce::String text; juce::Font font; juce::Colour colour; };
    std::vector<Part> parts;
    if (bypassRaw->load() >= 0.5f)
        parts.push_back ({ ko (u8"Bypass 켜짐 — 원음이 그대로 나갑니다"), pxFont (17.0f, true), p.accentText });
    else if (nowCut.db < 0.1f)
        parts.push_back ({ ko (u8"지금은 깎는 소리 없음"), pxFont (17.0f), p.textDim });
    else
    {
        parts.push_back ({ ko (u8"지금 최대"), pxFont (17.0f), p.textDim });
        parts.push_back ({ "-" + juce::String (nowCut.db, 1) + " dB", pxFont (24.0f, true), p.reductionText });
        parts.push_back ({ ko (u8"· ") + formatHz (nowCut.hz), pxFont (20.0f, true), p.reductionText });
    }
    nowText.clear();
    float x = plot.getX();
    const float baseline = (float) headerHeight() - 13.0f;
    for (auto& part : parts)
    {
        nowText << (nowText.isEmpty() ? "" : " ") << part.text;
        const float w = (float) textWidth (part.font, part.text);
        g.setFont (part.font);
        g.setColour (part.colour);
        g.drawText (part.text, juce::Rectangle<float> (x, baseline - part.font.getAscent(), w, part.font.getHeight()),
                    juce::Justification::topLeft, false);
        x += w + 8.0f;
    }
    return x;
}

// The line above the plot: at the right the largest cut since the last reset (click it to reset), between it and the curve
// buttons what the sidechain is doing.
void SpectrumView::drawHeader (juce::Graphics& g)
{
    const auto& p = pal();
    float left = (float) sensButton.getRight() + 14.0f, right = plot.getRight();

    grLabelText.clear();
    grLabelArea = {};
    if (simple)
    {
        left = drawNow (g) + 20.0f;
        right -= (float) headerRoom;
    }
    else if (grPeakDb >= 0.1f)
    {
        const auto font = pxFont (17.0f, true);
        grLabelText = "Max -" + juce::String (grPeakDb, 1) + " dB @ " + formatHz (grPeakHz);
        const float w = (float) textWidth (font, grLabelText);
        grLabelArea = { right - w, 4.0f, w, 25.0f };
        g.setFont (font);
        g.setColour (p.reductionText);
        g.drawText (grLabelText, grLabelArea, juce::Justification::centredRight, false);
        right = grLabelArea.getX() - 14.0f;
    }

    scArea = {};
    if (scStatus == ScStatus::Off || (simple && scStatus == ScStatus::Listening))   // (there the lit mark says it)
        return;
    juce::StringArray texts;   // the longest that fits
    juce::Colour col = p.meterClip;
    switch (scStatus)
    {
        case ScStatus::Active:       texts.add (ko (u8"사이드체인 신호로 감지 중"));
                                     texts.add (ko (u8"사이드체인 감지 중")); col = p.textDim; break;
        case ScStatus::Listening:    texts.add (ko (u8"사이드체인 입력 듣는 중 (Listen)"));
                                     texts.add (ko (u8"사이드체인 듣는 중")); col = p.accentText; break;
        case ScStatus::NotConnected: texts.add (ko (u8"사이드체인 입력이 연결되지 않음 (DAW에서 사이드체인 연결)"));
                                     texts.add (ko (u8"사이드체인 입력이 연결되지 않음"));
                                     texts.add (ko (u8"사이드체인 연결 안 됨")); break;
        case ScStatus::Silent:       texts.add (ko (u8"사이드체인 신호 없음 (연결 안 됨 또는 무음)"));
                                     texts.add (ko (u8"사이드체인 신호 없음")); break;
        case ScStatus::Off:          break;
    }
    const auto font = pxFont (simple ? 15.0f : kTextPx, simple && col == p.meterClip);
    for (auto& t : texts)
    {
        const float w = (float) textWidth (font, t);
        if (w <= right - left)
        {
            scArea = { simple ? right - w : (left + right - w) * 0.5f, simple ? 9.0f : 4.0f, w, 25.0f };
            g.setFont (font);
            g.setColour (col);
            g.drawText (t, scArea, simple ? juce::Justification::centredRight : juce::Justification::centred, false);
            break;
        }
    }
}

void SpectrumView::paint (juce::Graphics& g)
{
    const auto& p = pal();
    g.fillAll (p.bg);
    drawAxes (g);
    drawHeader (g);
    placeCurveScale();

    g.saveState();
    g.reduceClipRegion (plot.toNearestInt());

    // input spectrum (display tilted by Slope, so the threshold reads as a flat line)
    if (G > 2)
    {
        juce::Path sp, top;
        bool started = false;
        for (int i = 0; i < G; ++i)
        {
            const float f = freq[(size_t) i];
            if (f < kFMin * 0.8f)
                continue;
            const float x = xForFreq (f);
            const float y = juce::jmin (plot.getBottom(), yForDb (spec[(size_t) i] + tiltDb (f)));
            if (! started) { sp.startNewSubPath (x, plot.getBottom()); sp.lineTo (x, y); top.startNewSubPath (x, y); started = true; }
            else           { sp.lineTo (x, y); if (f <= kFMax) top.lineTo (x, y); }
        }
        if (started)
        {
            sp.lineTo (plot.getRight(), plot.getBottom());
            sp.closeSubPath();
            g.setGradientFill (juce::ColourGradient (p.spectrumTop, 0.0f, plot.getY(),
                                                     p.spectrumBottom, 0.0f, plot.getBottom(), false));
            g.fillPath (sp);
            g.setColour (p.spectrumLine);
            g.strokePath (top, juce::PathStrokeType (1.2f));
        }
    }

    // applied reduction (hangs from a baseline near the top)
    {
        const float base = plot.getY() + plot.getHeight() * kGrBase;
        const float pxPerDb = plot.getHeight() * kGrRange / kRedRangeDb;
        g.setColour (p.reduction.withAlpha (0.35f));
        g.drawHorizontalLine (juce::roundToInt (base), plot.getX(), plot.getRight());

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
                g.strokePath (outline, juce::PathStrokeType (2.0f));
            }

            if (grPeakDb >= 0.1f && ! simple)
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
                g.setColour (p.reductionText);
                g.strokePath (hp, juce::PathStrokeType (1.2f));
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

    // threshold line, its number on a plate of the background's colour
    threshLabelArea = {};
    if (thresholdShown())
    {
        const float y = yForDb (plain (threshP));
        const bool hot = hoverThresh || drag == Drag::Thresh;
        g.setColour (p.thresh);
        g.drawLine (plot.getX(), y, plot.getRight(), y, hot ? 3.0f : 2.0f);
        g.fillRoundedRectangle (plot.getCentreX() - 22.0f, y - 4.0f, 44.0f, 8.0f, 2.0f);
        const auto font = pxFont (kTextPx);
        const auto text = "Threshold " + juce::String (plain (threshP), 1) + " dB";
        placeThresholdLabel ((float) textWidth (font, text) + 8.0f);
        g.setColour (p.bg.withAlpha (0.75f));
        g.fillRoundedRectangle (threshLabelArea, 3.0f);
        g.setFont (font);
        g.setColour (p.threshText);
        g.drawText (text, threshLabelArea, juce::Justification::centred, false);
    }

    // curves: the one not being edited faintly behind, the edited one with its nodes on top
    const Curve other = curve == Curve::Amount ? Curve::Sens : Curve::Amount;
    if (! simple)
        drawCurve (g, other, false);
    drawCurve (g, curve, true);

    // axis of the edited curve, at the left edge of the plot
    {
        const char* const amountText[] = { "200 %", "100 %", "0 %" };
        const char* const sensText[] = { "+100", "0", "-100" };
        g.setFont (pxFont (kTextPx));
        g.setColour (curve == Curve::Amount ? p.curve : p.sensCurve);
        for (int k = 0; k < 3; ++k)
            if (! curveScaleArea[k].isEmpty())
                g.drawText (curve == Curve::Amount ? amountText[k] : sensText[k], curveScaleArea[k],
                            juce::Justification::centredLeft, false);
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
            const auto font = pxFont (kTextPx);
            g.setFont (font);
            const float w = (float) textWidth (font, txt) + 16.0f;
            auto box = juce::Rectangle<float> (mousePos.x + 14.0f, mousePos.y - 30.0f, w, 24.0f);
            if (box.getRight() > plot.getRight()) box.setX (mousePos.x - 14.0f - w);
            if (box.getY() < plot.getY()) box.setY (mousePos.y + 12.0f);
            g.setColour (p.readoutBg);
            g.fillRoundedRectangle (box, 3.0f);
            if (! p.readoutLine.isTransparent())
            {
                g.setColour (p.readoutLine);
                g.drawRoundedRectangle (box, 3.0f, 1.0f);
            }
            g.setColour (p.text);
            g.drawText (txt, box, juce::Justification::centred, false);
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

    if (ni >= 0 && e.mods.isPopupMenu())
    {
        showNodeMenu (ni);
        return;
    }
    if (isOtherButton (e.mods))
        return;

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
        takeHold (e);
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
        takeHold (e);
        threshP->beginChangeGesture();
    }
}

// What is dragged keeps its distance to the pointer: nothing jumps on the first pixel, also when it was taken beside its
// middle or stands at the edge of the plot because its corner lies outside.
void SpectrumView::takeHold (const juce::MouseEvent& e)
{
    heldLast = e.position;
    heldMoved = {};
    heldY = yForDb (plain (threshP));
    if (drag == Drag::Node)
    {
        const auto n = nodeParams (curve, dragNode);
        heldHz = n.freq;
        heldY = yForW (valueToW (curve, n.amt));
    }
}

// Follows the mouse, with Shift, Ctrl or Cmd by a tenth of each movement: pressing the key or letting it go in the middle
// of a drag changes the speed from there on. What went past the end of the range is dropped before a fine movement: at a
// tenth of the speed the way back over it would be ten times as long.
void SpectrumView::moveHeld (const juce::MouseEvent& e)
{
    const auto step = e.position - heldLast;
    heldLast = e.position;
    if (! isFine (e.mods))
    {
        heldMoved += step;
        return;
    }
    const bool node = drag == Drag::Node;
    const float top = node ? yForW (2.0f) : yForDb (kThreshMax), bottom = node ? yForW (0.0f) : yForDb (kThreshMin);
    heldMoved.y = juce::jlimit (top - heldY, bottom - heldY, heldMoved.y);
    if (node)
    {
        const float perOct = plot.getWidth() / std::log2 (kFMax / kFMin);
        heldMoved.x = juce::jlimit (perOct * std::log2 (kFreqMin / heldHz), perOct * std::log2 (kFreqMax / heldHz), heldMoved.x);
    }
    heldMoved += step * kFineFactor;
}

void SpectrumView::mouseDrag (const juce::MouseEvent& e)
{
    mousePos = e.position;
    if (drag == Drag::Node && dragNode >= 0)
    {
        moveHeld (e);
        const auto& n = refs (curve, dragNode);
        if (heldMoved.x != 0.0f || plain (n.freq) != heldHz)
            setPlain (n.freq, juce::jlimit (kFreqMin, kFreqMax, heldHz * std::pow (kFMax / kFMin, heldMoved.x / plot.getWidth())));
        if (curve == Curve::Sens || nodeParams (curve, dragNode).type == NodeBell)
            setPlain (n.amt, wToValue (curve, wForY (heldY + heldMoved.y)));
    }
    else if (drag == Drag::Thresh)
    {
        moveHeld (e);
        setPlain (threshP, juce::jlimit (kThreshMin, kThreshMax, dbForY (heldY + heldMoved.y)));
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
    if (e.mods.isAltDown() || isOtherButton (e.mods))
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

// One notch of the wheel is one step of 15 % (with Shift, Ctrl or Cmd a tenth of it); a sideways scroll does nothing.
void SpectrumView::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
{
    const float turned = wheelNotches (w, wheelDelta (e.mods, w));
    const float steps = notchTwice (e, turned) ? 0.0f : juce::jlimit (-1.0f, 1.0f, turned) * (isFine (e.mods) ? kFineFactor : 1.0f);

    if (drag == Drag::Node || drag == Drag::Thresh)
        return;   // one thing at a time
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
    const double now = tamer::uiNowMs();
    const bool sameNode = wheelNode == ni && wheelCurve == curve && now - wheelMs < kWheelPauseMs;
    wheelMs = now;
    // a wheel turn has no mouse-down: it starts its own undo step; what follows on the same node without a pause joins it
    const bool sameTurn = sameNode && wheelSerial == proc.getUndoSerial();
    // what is less than a step of the parameter is kept for the next message (a touchpad sends many small ones)
    if (! sameNode || plain (p) != wheelSet)
        wheelWidth = plain (p);
    wheelWidth = juce::jlimit (kWidthMin, kWidthMax, wheelWidth * std::pow (1.15f, -steps));
    if (! sameTurn)
        wheelSerial = -1;
    if (p->convertFrom0to1 (p->convertTo0to1 (wheelWidth)) != plain (p))
    {
        const juce::ScopedValueSetter<bool> join (proc.joinUndoStep, sameTurn);
        p->beginChangeGesture();
        setPlain (p, wheelWidth);
        p->endChangeGesture();
        wheelSerial = proc.getUndoSerial();
    }
    wheelSet = plain (p);
    wheelNode = ni;
    wheelCurve = curve;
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
