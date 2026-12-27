#pragma once

#include <array>
#include <functional>

#include <juce_gui_basics/juce_gui_basics.h>

#include "PluginProcessor.h"
#include "UiHelpers.h"

namespace tamer
{
    /** The clock (ms) the editor goes by: meters and spectrum holding still between bursts of audio, the sidechain
        "no signal" message, the pause that ends a turn of the wheel. Time::getMillisecondCounterHiRes() unless a test has
        set its own clock (so a test does not depend on how fast the machine runs). */
    double uiNowMs();
    void setUiClockForTesting (std::function<double()> clock);   // nullptr: the real clock again
}

/** Main display: input spectrum, applied reduction (with a peak-hold line and the largest cut as a number),
    threshold line (drag), and two editable curves:
    Amount (0..200 %) and Sensitivity (offset to the Sensitivity knob, -100..+100 %).
    The curve being edited is picked with the two buttons above the plot; its nodes can be dragged,
    double-click adds / removes, wheel = width, right-click = type / delete. With Shift, Ctrl or Cmd a drag is fine.
    Alt (Option on a Mac) + press and hold anywhere in the plot = Band Listen (drag = frequency, wheel = width). */
class SpectrumView : public juce::Component
{
public:
    enum class Curve { Amount = 0, Sens = 1 };
    enum class ScStatus { Off, Active, Listening, NotConnected, Silent };

    explicit SpectrumView (TamerAudioProcessor&);
    ~SpectrumView() override;

    void paint (juce::Graphics&) override;
    void resized() override;
    void visibilityChanged() override;

    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

    /** Simple view: the Amount curve only, no hold line, the threshold only when it is in use, and above the plot the
        largest cut of this moment in large type. The curve that Full edits (saved with the session) stays as it is. */
    void setSimple (bool);
    /** Simple view: width at the right end of the line above the plot that something else stands on. */
    void setHeaderRoom (int px);

    /** What the hint bar says about the place the mouse is at. */
    juce::String getHint() const;
    int headerHeight() const noexcept { return simple ? 44 : 34; }   // curve buttons, sidechain state, largest cut
    static constexpr int kAxisHeight = 24;                           // frequencies under the plot
    int plotRight() const noexcept { return (int) plot.getRight(); }
    bool isDragging() const noexcept { return drag != Drag::None; }

    /** Called from the editor timer. */
    void tick();

    void setCurve (Curve);
    void cancelInteraction() { stopDrag(); }   // the editor is closing: end a drag / Band Listen in progress
    Curve getCurve() const noexcept { return curve; }
    void setSidechainStatus (ScStatus);
    ScStatus getSidechainStatus() const noexcept { return scStatus; }

    // geometry hooks for the automated UI test (tools/TamerUiShot.cpp)
    juce::Point<float> testNodePos (int i) const { return nodePos (Curve::Amount, i); }
    juce::Point<float> testSensNodePos (int i) const { return nodePos (Curve::Sens, i); }
    float testYForDb (float db) const { return yForDb (db); }
    float testXForFreq (float f) const { return xForFreq (f); }
    float testYForW (float w) const { return yForW (w); }
    float testYForSens (float offset) const { return yForW (1.0f + offset / 100.0f); }
    juce::Rectangle<float> testPlot() const { return plot; }
    juce::Button& testCurveButton (Curve c) { return c == Curve::Amount ? amountButton : sensButton; }
    float testSpecAt (float hz) const
    {
        int best = 0;
        for (int i = 1; i < G; ++i)
            if (std::abs (freq[(size_t) i] - hz) < std::abs (freq[(size_t) best] - hz))
                best = i;
        return spec[(size_t) best];
    }
    float testRedMaxAt (float hz) const { return G > 0 ? redMax[(size_t) nearestGrid (hz)] : 0.0f; }
    float testRedAt (float hz) const { return G > 0 ? red[(size_t) nearestGrid (hz)] : 0.0f; }
    float testGrPeakDb() const { return grPeakDb; }
    float testGrPeakHz() const { return grPeakHz; }
    juce::Rectangle<float> testGrLabelArea() const { return grLabelArea; }
    juce::Rectangle<float> testGrScaleArea (int i) const { return grScaleArea[i]; }   // 0..2: -6, -12, -18 dB
    juce::Rectangle<float> testThreshLabelArea() const { return threshLabelArea; }
    juce::Rectangle<float> testScArea() const { return scArea; }
    juce::Rectangle<float> testCurveScaleArea (int i) const { return curveScaleArea[i]; }   // top, middle, bottom; empty: left out
    float testCurveYAt (float x) const { return curveY (curve, x); }
    float testNowDb() const { return nowCut.db; }
    juce::String testNowText() const { return nowText; }
    bool testThresholdShown() const { return thresholdShown(); }
    static float testNodeRadius();
    juce::String testGrLabelText() const { return grLabelText; }
    void testResetGrPeak() { resetGrPeak(); }
    bool testAuditioning() const { return drag == Drag::Audition; }
    float testAuditionHz() const { return audHz; }
    float testAuditionWidth() const { return audWidth; }
    juce::String testReadoutText() const { return readoutText; }
    void testShowNodeMenu (int i, juce::Component* parent) { showNodeMenu (i, parent); }

private:
    struct Cut { float db = 0.0f, hz = 0.0f; };

    struct NodeRefs
    {
        juce::RangedAudioParameter* on = nullptr;
        juce::RangedAudioParameter* type = nullptr;
        juce::RangedAudioParameter* freq = nullptr;
        juce::RangedAudioParameter* amt = nullptr;
        juce::RangedAudioParameter* width = nullptr;
    };

    static float plain (const juce::RangedAudioParameter* p) { return p->convertFrom0to1 (p->getValue()); }
    static void setPlain (juce::RangedAudioParameter* p, float v) { p->setValueNotifyingHost (p->convertTo0to1 (v)); }

    static int numNodes (Curve c) noexcept { return c == Curve::Amount ? tamer::kNumNodes : tamer::kNumSensNodes; }
    const NodeRefs& refs (Curve c, int i) const noexcept { return c == Curve::Amount ? nodes[i] : sensNodes[i]; }
    tamer::NodeParams nodeParams (Curve, int i) const;
    void allNodeParams (Curve, tamer::NodeParams* out) const;

    // node value <-> the shared vertical "priority" axis (Amount 100 % and Sensitivity 0 sit on the same line)
    static float valueToW (Curve c, float amt) noexcept { return c == Curve::Amount ? amt / 100.0f : 1.0f + amt / 100.0f; }
    static float wToValue (Curve c, float w) noexcept;
    static float cornerFactor (Curve, const tamer::NodeParams&) noexcept;

    float xForFreq (float f) const;
    float freqForX (float x) const;
    float yForDb (float db) const;
    float dbForY (float y) const;
    float yForW (float w) const;
    float wForY (float y) const;
    float tiltDb (float f) const;
    juce::Point<float> nodePos (Curve, int i) const;
    int hitNode (juce::Point<float> p) const;   // on the curve being edited
    int nodeForPointer (juce::Point<float> p) const;   // the same, but keeps the node the wheel is turning
    bool nearThreshold (juce::Point<float> p) const;
    int nearestGrid (float hz) const;
    void takeHold (const juce::MouseEvent&);   // a drag of a node or of the threshold begins here
    void moveHeld (const juce::MouseEvent&);
    void stopDrag();              // ends whatever the mouse is doing (gestures, Band Listen)
    void resetGrPeak();
    void showNodeMenu (int i, juce::Component* parentForTesting = nullptr);
    void drawCurve (juce::Graphics&, Curve, bool active) const;
    void drawAxes (juce::Graphics&);
    void drawHeader (juce::Graphics&);
    float drawNow (juce::Graphics&);           // Simple: the largest cut of this moment; returns where it ends
    void trackNow (const tamer::DisplayFrame*, double ms);
    bool thresholdShown() const;
    float curveY (Curve, float x) const;
    bool curveRunsThrough (juce::Rectangle<float> box) const;   // the curve being edited, or one of its nodes
    void placeCurveScale();
    void placeThresholdLabel (float width);

    TamerAudioProcessor& proc;
    NodeRefs nodes[tamer::kNumNodes];
    NodeRefs sensNodes[tamer::kNumSensNodes];
    juce::RangedAudioParameter* threshP = nullptr;
    juce::RangedAudioParameter* slopeP = nullptr;

    tamer::PushButton amountButton { "Amount" }, sensButton { "Sensitivity" };
    Curve curve = Curve::Amount;
    bool simple = false;
    int headerRoom = 0;
    ScStatus scStatus = ScStatus::Off;

    juce::Rectangle<float> plot;
    juce::Rectangle<int> header;
    int G = 0;
    std::array<float, tamer::kMaxGrid> freq {}, spec {}, red {}, redMax {};
    double lastUpdateMs = 0.0;
    tamer::Bursts bursts;
    float grPeakDb = 0.0f, grPeakHz = 0.0f;   // largest cut since the last reset, and where
    Cut nowCut;                                 // largest cut of the last 1.5 s
    tamer::RecentPeak recentCuts { tamer::kPeakMs };
    juce::String nowText;
    juce::Rectangle<float> grLabelArea;         // "Max ..." text in the header: click = reset
    juce::Rectangle<float> scArea;              // what is said about the sidechain, in the header
    juce::Rectangle<float> threshLabelArea, curveScaleArea[3];   // where these texts are free of the curve and its nodes
    bool pressOnLabel = false;                  // the click sequence under way began on that text
    juce::Rectangle<float> grScaleArea[3];      // "-6 dB", "-12 dB", "-18 dB", right of the plot
    juce::String grLabelText, readoutText;

    enum class Drag { None, Node, Thresh, Audition };
    Drag drag = Drag::None;
    int dragNode = -1, hoverNode = -1;
    bool hoverThresh = false, mouseInside = false;
    juce::Point<float> mousePos;
    juce::Point<float> heldLast, heldMoved;     // the mouse, and how far what it holds has moved with it (fine: a tenth)
    float heldHz = 0.0f, heldY = 0.0f;          // where that was: a node's frequency and height, the threshold's height

    float audHz = 1000.0f, audWidth = 0.5f;    // Band Listen
    juce::String notice;                         // short message at the mouse (no free node)
    juce::Point<float> noticePos;
    tamer::NotchTwice notchTwice;
    int wheelNode = -1, wheelSerial = -1;        // one turn of the wheel on one node is one undo step
    double wheelMs = 0.0;
    float wheelWidth = 0.0f, wheelSet = 0.0f;    // the width it has come to, and what the parameter made of it
    int wheelHoldNode = -1;                      // the node the wheel is turning while the pointer stays where it is
    juce::Point<float> wheelHoldPos;
    Curve wheelCurve = Curve::Amount;
    std::atomic<float>* bypassRaw = nullptr;
};
