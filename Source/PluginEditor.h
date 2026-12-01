#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "PluginProcessor.h"
#include "SpectrumView.h"
#include "TamerLookAndFeel.h"

/** Rotary knob with an editable value box above and a name below. */
class Knob : public juce::Component
{
public:
    Knob (juce::AudioProcessorValueTreeState& state, const juce::String& paramID, const juce::String& title,
          bool bipolar = false);
    void resized() override;

private:
    void refreshValue();

    juce::RangedAudioParameter* param = nullptr;
    juce::Slider slider;
    juce::Label valueLabel, nameLabel;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attachment;
};

/** In/Out peak meters. */
class MeterView : public juce::Component
{
public:
    explicit MeterView (TamerAudioProcessor& p) : proc (p) {}
    void tick();
    void paint (juce::Graphics&) override;

private:
    TamerAudioProcessor& proc;
    float level[4] { -100.0f, -100.0f, -100.0f, -100.0f };
    float hold[4] { -100.0f, -100.0f, -100.0f, -100.0f };
    double holdUntil[4] {};
    double lastMs = 0.0;
};

/** Small in-editor dialog for naming a user preset (no modal windows inside the host). */
class SaveOverlay : public juce::Component
{
public:
    SaveOverlay (std::function<void (const juce::String&)> onSave, std::function<void()> onCancel);
    void paint (juce::Graphics&) override;
    void resized() override;
    void focus();

private:
    juce::Label title;
    juce::TextEditor nameEditor;
    juce::TextButton saveButton, cancelButton;
    std::function<void (const juce::String&)> save;
    std::function<void()> cancel;
};

class TamerAudioProcessorEditor : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    explicit TamerAudioProcessorEditor (TamerAudioProcessor&);
    ~TamerAudioProcessorEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;

private:
    void timerCallback() override;
    void refreshPresetBox();
    void openSaveOverlay();
    void closeSaveOverlay();

    TamerAudioProcessor& proc;
    tamer::TamerLookAndFeel lnf;

    juce::ComboBox presetBox;
    juce::TextButton prevButton { "<" }, nextButton { ">" }, saveButton { "Save" };
    juce::TextButton undoButton { "Undo" }, redoButton { "Redo" };
    juce::TextButton aButton { "A" }, bButton { "B" }, copyButton { "Copy" };
    juce::TextButton deltaButton { "Delta" }, bypassButton { "Bypass" };
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> deltaAttachment, bypassAttachment;

    std::vector<std::unique_ptr<Knob>> knobs;
    juce::Rectangle<int> knobRow, titleArea;

    juce::TextButton autoGainButton { "Auto Gain" };
    juce::Label autoGainValue;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> autoGainAttachment;
    juce::Rectangle<int> groupSeparators[2];

    SpectrumView spectrum;
    MeterView meters;

    juce::Label stereoLabel, linkLabel, linkValue, latencyLabel, hintLabel;
    juce::ComboBox stereoBox;
    juce::Slider linkSlider;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> stereoAttachment;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> linkAttachment;

    std::unique_ptr<SaveOverlay> saveOverlay;
    int lastPresetIndex = -2;
    juce::String lastPresetName;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (TamerAudioProcessorEditor)
};
