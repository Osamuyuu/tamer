#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "PluginProcessor.h"
#include "SpectrumView.h"
#include "TamerLookAndFeel.h"

/** Rotary knob with an editable value box above and a name below. The Simple view draws it larger, with a line under the
    name that says in a few words what it does. */
class Knob : public juce::Component
{
public:
    Knob (juce::AudioProcessorValueTreeState& state, const juce::String& paramID, const juce::String& title,
          bool bipolar = false);
    void resized() override;
    void applyThemeColours();
    void setLarge (bool);
    void setCaption (const juce::String& text) { caption.setText (text, juce::dontSendNotification); }
    void finishTyping() { valueLabel.hideEditor (false); }   // what has been typed so far counts
    juce::String getDefaultText() const { return param->getText (param->getDefaultValue(), 0); }

private:
    void refreshValue();
    void commitText();

    juce::RangedAudioParameter* param = nullptr;
    juce::Slider slider;
    juce::Label valueLabel, nameLabel, caption;
    bool large = false;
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
    void setHeaderHeight (int h) { headerHeight = h; repaint(); }   // numbers above the bars: as high as what is above the plot

private:
    int headerHeight = 38;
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
    static constexpr int kBoxW = 420, kBoxH = 144;

    juce::Label title;
    juce::TextEditor nameEditor;
    juce::TextButton saveButton, cancelButton;
    std::function<void (const juce::String&)> save;
    std::function<void()> cancel;
    std::function<bool (const juce::String&)> exists;
    juce::String confirmedName;
};

/** Settings (gear) button: opens the menu with the theme and the UI scale. */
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

    /** Everything in the window, laid out at 100 %; the UI scale is a transform on this component. */
    juce::Component& getContent() noexcept { return content; }

    // Gear-button menu. Public so the UI test can build and answer it without opening a window.
    juce::PopupMenu createSettingsMenu() const;
    void settingsMenuChosen (int result);
    // The gear button opens the menu as a window of its own. The UI test gives a component that is on no screen: the
    // menu is then its child, and nothing is shown on the desktop.
    void showSettingsMenu (juce::Component* parentForTesting = nullptr);

    /** UI test: one tick of the editor's timer right now (meters, spectrum, sidechain status, preset box). */
    void testTick() { timerCallback(); }
    /** Settings that only the Full view shows, are not at their default and have an effect now: "Attack 1.0 ms", ... */
    juce::StringArray hiddenSettings() const;
    tamer::ViewId getView() const noexcept { return view; }

    /** UI test: the hint bar behaves as if the mouse were over this component. */
    void testHintFor (juce::Component* c) { testHintTarget = c; }

private:
    struct Content : public juce::Component
    {
        explicit Content (TamerAudioProcessorEditor& e) : editor (e) {}
        void paint (juce::Graphics& g) override { editor.paintContent (g); }
        void resized() override { editor.layoutContent(); }
        TamerAudioProcessorEditor& editor;
    };

    void timerCallback() override;
    void changeListenerCallback (juce::ChangeBroadcaster*) override;   // theme, scale or view changed (any Tamer window)
    void applyScale (float);
    void applyView (tamer::ViewId);
    void refreshSwitch();
    void refreshListenMark();
    void paintContent (juce::Graphics&);
    void layoutContent();
    void layoutHeader (juce::Rectangle<int>);
    void layoutSimple (juce::Rectangle<int>);
    void layoutFull (juce::Rectangle<int>);
    void layoutDisplay (juce::Rectangle<int>);
    void applyTheme();
    void applyThemeColours();
    void refreshPresetBox();
    void refreshTargetBox();
    void setHints();
    void refreshHint();
    juce::String hintFor (juce::Component* under) const;
    juce::String idleHintThatFits() const;
    void openSaveOverlay();
    void closeSaveOverlay();

    TamerAudioProcessor& proc;
    juce::SharedResourcePointer<tamer::ThemeManager> theme;   // before lnf: loads the saved theme first
    tamer::TamerLookAndFeel lnf;
    Content content { *this };
    float scale = 1.0f;
    tamer::ViewId view = tamer::ViewId::Full;
    bool viewWaits = false;   // chosen in the middle of a drag: it comes when the mouse lets go
    juce::StringArray hiddenShown;   // what "Full (3)" and its hint were last written for
    juce::String idleHint;           // hint bar while the mouse is over nothing that has a hint of its own

    GearButton gearButton;
    juce::TextButton simpleButton { "Simple" }, fullButton { "Full" };
    juce::ComboBox presetBox;
    juce::TextButton prevButton { "<" }, nextButton { ">" }, saveButton { "Save" };
    juce::TextButton undoButton { "Undo" }, redoButton { "Redo" };
    juce::TextButton aButton { "A" }, bButton { "B" }, copyButton { "Copy" };
    juce::TextButton deltaButton { "Delta" }, bypassButton { "Bypass" };
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> deltaAttachment, bypassAttachment;

    std::vector<std::unique_ptr<Knob>> knobs;
    juce::Rectangle<int> knobRow, titleArea;

    juce::TextButton autoGainButton { "Auto Gain" };
    juce::Label autoGainValue, autoGainCaption;
    juce::TextButton listenMark;   // Simple view: "LISTEN: DELTA" while on; a click switches it off
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> autoGainAttachment;
    juce::Rectangle<int> groupSeparators[2];

    SpectrumView spectrum;
    MeterView meters;

    juce::Label stereoLabel, targetLabel, linkLabel, linkValue, latencyLabel, hintLabel, versionLabel;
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
    juce::Component::SafePointer<juce::Component> testHintTarget;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (TamerAudioProcessorEditor)
};
