#pragma once

#include <array>

#include <juce_gui_basics/juce_gui_basics.h>

#include "PluginProcessor.h"

/** Main display: input spectrum, applied reduction, threshold line (drag),
    priority curve with draggable nodes (double-click add/remove, wheel = width, right-click = type). */
class SpectrumView : public juce::Component
{
public:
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

    // geometry hooks for the automated UI test (tools/TamerUiShot.cpp)
    juce::Point<float> testNodePos (int i) const { return nodePos (i); }
    float testYForDb (float db) const { return yForDb (db); }
    float testXForFreq (float f) const { return xForFreq (f); }
    float testYForW (float w) const { return yForW (w); }
    juce::Rectangle<float> testPlot() const { return plot; }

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

    tamer::NodeParams nodeParams (int i) const;
    void allNodeParams (tamer::NodeParams* out) const;

    float xForFreq (float f) const;
    float freqForX (float x) const;
    float yForDb (float db) const;
    float dbForY (float y) const;
    float yForW (float w) const;
    float wForY (float y) const;
    float tiltDb (float f) const;
    juce::Point<float> nodePos (int i) const;
    int hitNode (juce::Point<float> p) const;
    bool nearThreshold (juce::Point<float> p) const;
    void showNodeMenu (int i);

    TamerAudioProcessor& proc;
    NodeRefs nodes[tamer::kNumNodes];
    juce::RangedAudioParameter* threshP = nullptr;
    juce::RangedAudioParameter* slopeP = nullptr;

    juce::Rectangle<float> plot;
    int G = 0;
    std::array<float, tamer::kMaxGrid> freq {}, spec {}, red {};
    double lastTickMs = 0.0;

    enum class Drag { None, Node, Thresh };
    Drag drag = Drag::None;
    int dragNode = -1, hoverNode = -1;
    bool hoverThresh = false, mouseInside = false;
    juce::Point<float> mousePos;
};
