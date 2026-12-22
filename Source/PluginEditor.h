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
    void applyThemeColours();

private:
    void refreshValue();
    void commitText();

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
    float testLevel (int i) const noexcept { return level[i]; }   // UI test
    float testHold (int i) const noexcept { return hold[i]; }

private:
    TamerAudioProcessor& proc;
    float level[4] { -100.0f, -100.0f, -100.0f, -100.0f };
    float hold[4] { -100.0f, -100.0f, -100.0f, -100.0f };
    double holdUntil[4] {};
    double lastUpdateMs = 0.0, lastFreshMs = 0.0;
    juce::uint32 lastBlocks = 0;
};

/** Small in-editor dialog for naming a user preset (no modal windows inside the host). */
class SaveOverlay : public juce::Component
{
public:
    SaveOverlay (std::function<void (const juce::String&)> onSave, std::function<void()> onCancel,
                 std::function<bool (const juce::String&)> nameExists);
    void paint (juce::Graphics&) override;
    void resized() override;
    void focus();
    void trySave (const juce::String& name);   // an existing name is only overwritten when asked a second time

private:
    juce::Label title;
    juce::TextEditor nameEditor;
    juce::TextButton saveButton, cancelButton;
    std::function<void (const juce::String&)> save;
    std::function<void()> cancel;
    std::function<bool (const juce::String&)> exists;
    juce::String confirmedName;
};

/** Settings (gear) button: opens the theme menu. */
class GearButton : public juce::Button
{
public:
    GearButton() : juce::Button ("Settings") {}
    void paintButton (juce::Graphics&, bool isMouseOver, bool isButtonDown) override;
};

class TamerAudioProcessorEditor : public juce::AudioProcessorEditor,
                                  private juce::Timer,
                                  private juce::ChangeListener
{
public:
    explicit TamerAudioProcessorEditor (TamerAudioProcessor&);
    ~TamerAudioProcessorEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;

    // Gear-button menu. Public so the UI test can build and answer it without opening a window.
    juce::PopupMenu createSettingsMenu() const;
    void settingsMenuChosen (int result);
    // The gear button opens the menu as a window of its own. The UI test gives a component that is on no screen: the
    // menu is then its child, and nothing is shown on the desktop.
    void showSettingsMenu (juce::Component* parentForTesting = nullptr);

    /** UI test: one tick of the editor's timer right now (meters, spectrum, sidechain status, preset box). */
    void testTick() { timerCallback(); }

private:
    void timerCallback() override;
    void changeListenerCallback (juce::ChangeBroadcaster*) override;   // theme changed (any Tamer window)
    void applyTheme();
    void applyThemeColours();
    void refreshPresetBox();
    void refreshTargetBox();
    void layoutHint();
    void openSaveOverlay();
    void closeSaveOverlay();

    TamerAudioProcessor& proc;
    juce::SharedResourcePointer<tamer::ThemeManager> theme;   // before lnf: loads the saved theme first
    tamer::TamerLookAndFeel lnf;

    GearButton gearButton;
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

    juce::Label stereoLabel, targetLabel, linkLabel, linkValue, latencyLabel, hintLabel;
    juce::ComboBox stereoBox, targetBox;
    juce::Slider linkSlider;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> stereoAttachment, targetAttachment;
    int targetBoxMode = -1;   // which names the Process box shows: 0 L/R, 1 Mid/Side
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> linkAttachment;

    juce::TextButton scButton { "SC" }, listenButton { "Listen" };
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> scAttachment, listenAttachment;
    double lastScSignalMs = 0.0;

    std::unique_ptr<SaveOverlay> saveOverlay;
    int lastPresetIndex = -2;
    juce::String lastPresetName;
    bool lastPresetModified = false;
    bool showTitle = true;

    juce::TooltipWindow tooltipWindow { this, 600 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (TamerAudioProcessorEditor)
};
