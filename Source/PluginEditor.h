#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "PluginProcessor.h"
#include "SpectrumView.h"
#include "TamerLookAndFeel.h"

/** The knobs and the Link slider. Only the left button takes hold of them; with Shift, Ctrl or Cmd held they move a tenth
    as far. The wheel's messages add up however small they come (a touchpad), and one turn of it is one step for Undo. */
class FineSlider : public juce::Slider
{
public:
    explicit FineSlider (TamerAudioProcessor&);
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

private:
    TamerAudioProcessor& proc;
    bool held = false;
    juce::Point<float> downPos, lastPos, fedPos;   // the mouse (at the press, last), and the position juce::Slider is given
    double downProportion = 0.0;                   // where the value was at the press
    double wheelPos = 0.0, wheelValue = 0.0;       // where the wheel has come to (0..1), and what the value became by it
    double wheelMs = 0.0;
    int wheelSerial = -1;
    tamer::NotchTwice notchTwice;
};

/** Rotary knob with an editable value box above and a name below. The Simple view draws it larger, with a line under the
    name that says in a few words what it does. */
class Knob : public juce::Component
{
public:
    Knob (TamerAudioProcessor&, const juce::String& paramID, const juce::String& title, bool bipolar = false);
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
    FineSlider slider;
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
    bool isBetweenBursts() const noexcept { return waiting; }       // no audio since the last tick, and the next is still to come

private:
    static constexpr float kTopDb = 6.0f, kBottomDb = -60.0f;       // the scale

    int headerHeight = 38;
    TamerAudioProcessor& proc;
    float level[4] { -100.0f, -100.0f, -100.0f, -100.0f };
    float hold[4] { -100.0f, -100.0f, -100.0f, -100.0f };   // the numbers: the largest peak of the last 1.5 s
    tamer::RecentPeak peaks[4] { tamer::RecentPeak (tamer::kPeakMs), tamer::RecentPeak (tamer::kPeakMs),
                                 tamer::RecentPeak (tamer::kPeakMs), tamer::RecentPeak (tamer::kPeakMs) };
    tamer::Bursts bursts;
    bool waiting = false;
    double lastUpdateMs = 0.0;
    juce::uint32 lastBlocks = 0;
};

/** Small in-editor dialog for naming a user preset (no modal windows inside the host). */
class SaveOverlay : public juce::Component
{
public:
    /** onSave: returns why it was not saved, in words for the title line; empty when it was. */
    SaveOverlay (std::function<juce::String (const juce::String&)> onSave, std::function<void()> onCancel,
                 std::function<bool (const juce::String&)> nameExists);
    void paint (juce::Graphics&) override;
    void resized() override;
    void focus();
    void trySave (const juce::String& name);   // an existing name is only overwritten when asked a second time

private:
    static constexpr int kBoxW = 420, kBoxH = 144;

    juce::Label title;
    juce::TextEditor nameEditor;
    tamer::PushButton saveButton, cancelButton;
    std::function<juce::String (const juce::String&)> save;
    std::function<void()> cancel;
    std::function<bool (const juce::String&)> exists;
    juce::String confirmedName;
};

/** Settings (gear) button: opens the menu with the theme and the UI scale. */
class GearButton : public tamer::LeftClick<juce::Button>
{
public:
    GearButton() : tamer::LeftClick<juce::Button> ("Settings") {}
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
    void refreshChannelControls();
    void refreshUndoButtons();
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
    float scale = 1.0f;                 // what the window is drawn with; the chosen one, or less on a small screen
    float chosenScale = 1.0f;
    juce::Point<int> fittedSize;        // given to the window because the screen has no room for the stored size: not to be stored
    bool settingSize = false;           // in applyScale()
    tamer::ViewId view = tamer::ViewId::Full;
    bool viewWaits = false;   // chosen in the middle of a drag: it comes when the mouse lets go
    juce::StringArray hiddenShown;   // what "Full (3)" and its hint were last written for
    juce::String idleHint;           // hint bar while the mouse is over nothing that has a hint of its own

    GearButton gearButton;
    tamer::PushButton simpleButton { "Simple" }, fullButton { "Full" };
    juce::ComboBox presetBox;
    tamer::PushButton prevButton { "<" }, nextButton { ">" }, saveButton { "Save" };
    tamer::PushButton undoButton { "Undo" }, redoButton { "Redo" };
    tamer::PushButton aButton { "A" }, bButton { "B" }, copyButton { "Copy" };
    tamer::PushButton deltaButton { "Delta" }, bypassButton { "Bypass" };
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> deltaAttachment, bypassAttachment;

    std::vector<std::unique_ptr<Knob>> knobs;
    juce::Rectangle<int> knobRow, titleArea;

    tamer::PushButton autoGainButton { "Auto Gain" };
    juce::Label autoGainValue, autoGainCaption;
    tamer::PushButton listenMark;   // Simple view: "LISTEN: DELTA" while on; a click switches it off
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> autoGainAttachment;
    juce::Rectangle<int> groupSeparators[2];

    SpectrumView spectrum;
    MeterView meters;

    juce::Label stereoLabel, targetLabel, linkLabel, linkValue, latencyLabel, hintLabel, versionLabel;
    juce::ComboBox stereoBox, targetBox;
    FineSlider linkSlider;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> stereoAttachment, targetAttachment;
    int targetBoxMode = -1;   // which names the Process box shows: 0 L/R, 1 Mid/Side
    int channelsShown = 0;    // Stereo, Process and Link were last switched and explained for this many
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> linkAttachment;

    tamer::PushButton scButton { "SC" }, listenButton { "Listen" };
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> scAttachment, listenAttachment;
    double lastScSignalMs = 0.0;
    bool scSilent = true;

    std::unique_ptr<SaveOverlay> saveOverlay;
    int lastPresetIndex = -2;
    juce::String lastPresetName;
    bool lastPresetModified = false;
    bool showTitle = true;
    juce::Component::SafePointer<juce::Component> testHintTarget;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (TamerAudioProcessorEditor)
};
