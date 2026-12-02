#pragma once

#include <array>

#include <juce_gui_basics/juce_gui_basics.h>

#include "PluginProcessor.h"

/** Main display: input spectrum, applied reduction, threshold line (drag), and two editable curves:
    Amount (priority, 0..200 %) and Sensitivity (offset to the Sensitivity knob, -100..+100 %).
    The curve being edited is picked with the two buttons above the plot; its nodes can be dragged,
    double-click adds / removes, wheel = width, right-click = type / delete. */
class SpectrumView : public juce::Component
{
public:
    enum class Curve { Amount = 0, Sens = 1 };
    enum class ScStatus { Off, Active, Listening, NotConnected, Silent };

    explicit SpectrumView (TamerAudioProcessor&);

    void paint (juce::Graphics&) override;
    void resized() override;

    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

    /** Called from the editor timer. */
    void tick();

    void setCurve (Curve);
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

private:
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
    bool nearThreshold (juce::Point<float> p) const;
    void showNodeMenu (int i);
    void drawCurve (juce::Graphics&, Curve, bool active) const;

    TamerAudioProcessor& proc;
    NodeRefs nodes[tamer::kNumNodes];
    NodeRefs sensNodes[tamer::kNumSensNodes];
    juce::RangedAudioParameter* threshP = nullptr;
    juce::RangedAudioParameter* slopeP = nullptr;

    juce::TextButton amountButton { "Amount" }, sensButton { "Sensitivity" };
    Curve curve = Curve::Amount;
    ScStatus scStatus = ScStatus::Off;

    juce::Rectangle<float> plot;
    juce::Rectangle<int> header;
    int G = 0;
    std::array<float, tamer::kMaxGrid> freq {}, spec {}, red {};
    double lastUpdateMs = 0.0, lastFrameMs = 0.0;

    enum class Drag { None, Node, Thresh };
    Drag drag = Drag::None;
    int dragNode = -1, hoverNode = -1;
    bool hoverThresh = false, mouseInside = false;
    juce::Point<float> mousePos;
};
