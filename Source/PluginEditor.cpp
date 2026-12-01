#include "PluginEditor.h"

#include "Params.h"

using namespace tamer;

namespace
{
    juce::String ko (const char* utf8) { return juce::String::fromUTF8 (utf8); }
}

//==============================================================================
Knob::Knob (juce::AudioProcessorValueTreeState& state, const juce::String& paramID, const juce::String& title,
            bool bipolar)
{
    param = state.getParameter (paramID);

    slider.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
    slider.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
    slider.setRotaryParameters (juce::MathConstants<float>::pi * 1.25f, juce::MathConstants<float>::pi * 2.75f, true);
    slider.getProperties().set ("bipolar", bipolar);
    addAndMakeVisible (slider);
    attachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (state, paramID, slider);
    slider.setDoubleClickReturnValue (true, param->convertFrom0to1 (param->getDefaultValue()));
    slider.onValueChange = [this] { refreshValue(); };

    valueLabel.setJustificationType (juce::Justification::centred);
    valueLabel.setFont (uiFont (12.5f));
    valueLabel.setColour (juce::Label::backgroundColourId, colours::panel);
    valueLabel.setColour (juce::Label::outlineColourId, colours::panelLine);
    valueLabel.setEditable (false, true, false);
    valueLabel.onTextChange = [this]
    {
        param->beginChangeGesture();
        param->setValueNotifyingHost (param->getValueForText (valueLabel.getText()));
        param->endChangeGesture();
        refreshValue();
    };
    addAndMakeVisible (valueLabel);

    nameLabel.setText (title, juce::dontSendNotification);
    nameLabel.setJustificationType (juce::Justification::centred);
    nameLabel.setFont (uiFont (13.0f));
    addAndMakeVisible (nameLabel);

    refreshValue();
}

void Knob::refreshValue()
{
    valueLabel.setText (param->getCurrentValueAsText(), juce::dontSendNotification);
}

void Knob::resized()
{
    auto r = getLocalBounds();
    valueLabel.setBounds (r.removeFromTop (20).reduced (6, 0));
    nameLabel.setBounds (r.removeFromBottom (18));
    slider.setBounds (r.reduced (2));
}

//==============================================================================
void MeterView::tick()
{
    const double now = juce::Time::getMillisecondCounterHiRes();
    const float dt = lastMs > 0.0 ? (float) juce::jlimit (0.0, 0.2, (now - lastMs) / 1000.0) : 0.0f;
    lastMs = now;

    const float v[4] = { proc.inPeak[0].exchange (0.0f), proc.inPeak[1].exchange (0.0f),
                         proc.outPeak[0].exchange (0.0f), proc.outPeak[1].exchange (0.0f) };
    for (int i = 0; i < 4; ++i)
    {
        const float db = juce::Decibels::gainToDecibels (v[i], -100.0f);
        level[i] = juce::jmax (db, level[i] - 24.0f * dt);
        if (db >= hold[i] || now > holdUntil[i])
        {
            hold[i] = juce::jmax (db, level[i]);
            holdUntil[i] = now + 1500.0;
        }
    }
    repaint();
}

void MeterView::paint (juce::Graphics& g)
{
    g.fillAll (colours::bg);
    const bool stereo = proc.getTotalNumOutputChannels() > 1;
    auto r = getLocalBounds().toFloat().reduced (4.0f, 6.0f);

    auto header = r.removeFromTop (34.0f);
    g.setFont (uiFont (10.5f));
    auto mapY = [&r] (float db) { return r.getBottom() - juce::jlimit (0.0f, 1.0f, (db + 60.0f) / 66.0f) * r.getHeight(); };

    const float colW = r.getWidth() / 2.0f;
    for (int grp = 0; grp < 2; ++grp)
    {
        auto col = juce::Rectangle<float> (r.getX() + colW * (float) grp, r.getY(), colW, r.getHeight()).reduced (3.0f, 0.0f);
        const int nBars = stereo ? 2 : 1;
        const float bw = (col.getWidth() - 2.0f * (float) (nBars - 1)) / (float) nBars;
        float hmax = -100.0f;
        for (int b = 0; b < nBars; ++b)
        {
            const int idx = grp * 2 + b;
            auto bar = juce::Rectangle<float> (col.getX() + (bw + 2.0f) * (float) b, col.getY(), bw, col.getHeight());
            g.setColour (colours::panel);
            g.fillRect (bar);
            const float y = mapY (level[idx]);
            g.setGradientFill (juce::ColourGradient (juce::Colour (0xffe0483e), 0.0f, mapY (6.0f),
                                                     juce::Colour (0xff3fbf5f), 0.0f, mapY (-40.0f), false));
            g.fillRect (bar.withTop (y));
            hmax = juce::jmax (hmax, hold[idx]);
        }
        g.setColour (hmax > 0.0f ? juce::Colour (0xffe0483e) : colours::text);
        g.drawText (hmax <= -99.0f ? juce::String ("-inf") : juce::String (hmax, 1),
                    juce::Rectangle<float> (col.getX() - 4.0f, header.getY(), col.getWidth() + 8.0f, 16.0f),
                    juce::Justification::centred);
        g.setColour (colours::textDim);
        g.drawText (grp == 0 ? "IN" : "OUT", juce::Rectangle<float> (col.getX() - 4.0f, header.getY() + 16.0f, col.getWidth() + 8.0f, 14.0f),
                    juce::Justification::centred);
    }
    g.setColour (colours::panelLine);
    const float y0 = mapY (0.0f);
    g.drawHorizontalLine (juce::roundToInt (y0), r.getX(), r.getRight());
}

//==============================================================================
SaveOverlay::SaveOverlay (std::function<void (const juce::String&)> onSave, std::function<void()> onCancel)
    : save (std::move (onSave)), cancel (std::move (onCancel))
{
    title.setText (ko (u8"프리셋 이름"), juce::dontSendNotification);
    title.setFont (uiFont (14.0f, true));
    addAndMakeVisible (title);

    nameEditor.setFont (uiFont (15.0f));
    nameEditor.onReturnKey = [this] { save (nameEditor.getText()); };
    nameEditor.onEscapeKey = [this] { cancel(); };
    addAndMakeVisible (nameEditor);

    saveButton.setButtonText (ko (u8"저장"));
    cancelButton.setButtonText (ko (u8"취소"));
    saveButton.onClick = [this] { save (nameEditor.getText()); };
    cancelButton.onClick = [this] { cancel(); };
    addAndMakeVisible (saveButton);
    addAndMakeVisible (cancelButton);
}

void SaveOverlay::paint (juce::Graphics& g)
{
    g.fillAll (juce::Colours::black.withAlpha (0.55f));
    auto box = getLocalBounds().withSizeKeepingCentre (360, 132).toFloat();
    g.setColour (juce::Colour (0xff151924));
    g.fillRoundedRectangle (box, 6.0f);
    g.setColour (colours::panelLine);
    g.drawRoundedRectangle (box, 6.0f, 1.0f);
}

void SaveOverlay::resized()
{
    auto box = getLocalBounds().withSizeKeepingCentre (360, 132).reduced (16, 12);
    title.setBounds (box.removeFromTop (24));
    box.removeFromTop (6);
    nameEditor.setBounds (box.removeFromTop (30));
    box.removeFromTop (12);
    auto row = box.removeFromTop (28);
    cancelButton.setBounds (row.removeFromRight (80));
    row.removeFromRight (8);
    saveButton.setBounds (row.removeFromRight (80));
}

void SaveOverlay::focus()
{
    nameEditor.grabKeyboardFocus();
}

//==============================================================================
TamerAudioProcessorEditor::TamerAudioProcessorEditor (TamerAudioProcessor& p)
    : AudioProcessorEditor (p), proc (p), spectrum (p), meters (p)
{
    setLookAndFeel (&lnf);

    // top bar
    presetBox.setTextWhenNothingSelected ("-");
    presetBox.onChange = [this]
    {
        const int id = presetBox.getSelectedId();
        if (id > 0 && id - 1 != proc.presets.getCurrentIndex())
            proc.presets.load (id - 1);
    };
    addAndMakeVisible (presetBox);

    prevButton.onClick = [this] { proc.presets.step (-1); };
    nextButton.onClick = [this] { proc.presets.step (+1); };
    saveButton.onClick = [this] { openSaveOverlay(); };
    undoButton.onClick = [this] { proc.undoManager.undo(); };
    redoButton.onClick = [this] { proc.undoManager.redo(); };

    aButton.setClickingTogglesState (false);
    bButton.setClickingTogglesState (false);
    aButton.onClick = [this] { proc.selectSlot (0); };
    bButton.onClick = [this] { proc.selectSlot (1); };
    copyButton.onClick = [this] { proc.copyActiveToOther(); };
    copyButton.setTooltip ("Copy current settings to the other A/B slot");

    deltaButton.setClickingTogglesState (true);
    bypassButton.setClickingTogglesState (true);
    bypassButton.setColour (juce::TextButton::buttonOnColourId, colours::bypassOn);
    deltaAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (proc.apvts, pid::delta, deltaButton);
    bypassAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (proc.apvts, pid::bypass, bypassButton);

    for (auto* b : { &prevButton, &nextButton, &saveButton, &undoButton, &redoButton, &aButton, &bButton,
                     &copyButton, &deltaButton, &bypassButton })
        addAndMakeVisible (*b);

    // knobs
    struct K { const juce::String* id; const char* name; bool bipolar; };
    const K defs[] = {
        { &pid::depth,   "Depth",       false },
        { &pid::sens,    "Sensitivity", false },
        { &pid::q,       "Q",           false },
        { &pid::attack,  "Attack",      false },
        { &pid::release, "Release",     false },
        { &pid::thresh,  "Threshold",   false },
        { &pid::slope,   "Slope",       false },
        { &pid::mix,     "Mix",         false },
        { &pid::output,  "Output",      true  },
    };
    for (auto& d : defs)
    {
        knobs.push_back (std::make_unique<Knob> (proc.apvts, *d.id, d.name, d.bipolar));
        addAndMakeVisible (*knobs.back());
    }

    autoGainButton.setClickingTogglesState (true);
    autoGainButton.setTooltip ("Slowly matches the output loudness (K-weighted) to the input");
    autoGainAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (proc.apvts, pid::autogain, autoGainButton);
    addAndMakeVisible (autoGainButton);
    autoGainValue.setJustificationType (juce::Justification::centred);
    autoGainValue.setFont (uiFont (12.5f));
    autoGainValue.setColour (juce::Label::backgroundColourId, colours::panel);
    autoGainValue.setColour (juce::Label::outlineColourId, colours::panelLine);
    addAndMakeVisible (autoGainValue);

    addAndMakeVisible (spectrum);
    addAndMakeVisible (meters);

    // bottom bar
    stereoLabel.setText ("Stereo", juce::dontSendNotification);
    stereoLabel.setFont (uiFont (13.0f));
    stereoLabel.setColour (juce::Label::textColourId, colours::textDim);
    addAndMakeVisible (stereoLabel);
    stereoBox.addItemList ({ "L/R", "Mid/Side" }, 1);
    addAndMakeVisible (stereoBox);
    stereoAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (proc.apvts, pid::stmode, stereoBox);

    linkLabel.setText ("Link", juce::dontSendNotification);
    linkLabel.setFont (uiFont (13.0f));
    linkLabel.setColour (juce::Label::textColourId, colours::textDim);
    addAndMakeVisible (linkLabel);
    linkSlider.setSliderStyle (juce::Slider::LinearHorizontal);
    linkSlider.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
    addAndMakeVisible (linkSlider);
    linkAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (proc.apvts, pid::link, linkSlider);
    linkSlider.setDoubleClickReturnValue (true, 100.0);
    linkValue.setFont (uiFont (13.0f));
    addAndMakeVisible (linkValue);
    linkSlider.onValueChange = [this] { linkValue.setText (juce::String (juce::roundToInt (linkSlider.getValue())) + " %", juce::dontSendNotification); };
    linkSlider.onValueChange();

    latencyLabel.setFont (uiFont (12.0f));
    latencyLabel.setColour (juce::Label::textColourId, colours::textDim);
    latencyLabel.setJustificationType (juce::Justification::centredRight);
    addAndMakeVisible (latencyLabel);

    hintLabel.setText (ko (u8"더블클릭: 노드 추가/삭제   드래그: 이동   휠: 폭(Q)   우클릭: 타입   노란 선: Threshold"),
                       juce::dontSendNotification);
    hintLabel.setFont (uiFont (12.0f));
    hintLabel.setColour (juce::Label::textColourId, colours::textDim);
    hintLabel.setJustificationType (juce::Justification::centred);
    addAndMakeVisible (hintLabel);

    addMouseListener (this, true);   // begin a new undo transaction on every click

    setResizable (true, true);
    setResizeLimits (900, 560, 2400, 1500);
    setSize (juce::jlimit (900, 2400, proc.uiWidth), juce::jlimit (560, 1500, proc.uiHeight));

    refreshPresetBox();
    startTimerHz (60);
}

TamerAudioProcessorEditor::~TamerAudioProcessorEditor()
{
    stopTimer();
    removeMouseListener (this);
    setLookAndFeel (nullptr);
}

void TamerAudioProcessorEditor::mouseDown (const juce::MouseEvent&)
{
    proc.undoManager.beginNewTransaction();
}

void TamerAudioProcessorEditor::refreshPresetBox()
{
    proc.presets.refresh();
    presetBox.clear (juce::dontSendNotification);
    const auto names = proc.presets.getNames();
    const int nF = proc.presets.getNumFactory();
    for (int i = 0; i < names.size(); ++i)
    {
        if (i == nF && nF < names.size())
            presetBox.addSeparator();
        presetBox.addItem (names[i], i + 1);
    }
    const int cur = proc.presets.getCurrentIndex();
    if (cur >= 0)
        presetBox.setSelectedId (cur + 1, juce::dontSendNotification);
    else
        presetBox.setText (proc.presets.getCurrentName(), juce::dontSendNotification);
    lastPresetIndex = cur;
    lastPresetName = proc.presets.getCurrentName();
}

void TamerAudioProcessorEditor::openSaveOverlay()
{
    juce::Component::SafePointer<TamerAudioProcessorEditor> safe (this);
    saveOverlay = std::make_unique<SaveOverlay> (
        [safe] (const juce::String& name)
        {
            if (safe == nullptr)
                return;
            if (safe->proc.presets.saveUser (name))
            {
                safe->refreshPresetBox();
                juce::MessageManager::callAsync ([safe] { if (safe != nullptr) safe->closeSaveOverlay(); });
            }
        },
        [safe]
        {
            juce::MessageManager::callAsync ([safe] { if (safe != nullptr) safe->closeSaveOverlay(); });
        });
    addAndMakeVisible (*saveOverlay);
    saveOverlay->setBounds (getLocalBounds());
    saveOverlay->focus();
}

void TamerAudioProcessorEditor::closeSaveOverlay()
{
    saveOverlay.reset();
}

void TamerAudioProcessorEditor::timerCallback()
{
    spectrum.tick();
    meters.tick();

    undoButton.setEnabled (proc.undoManager.canUndo());
    redoButton.setEnabled (proc.undoManager.canRedo());

    {
        const bool on = autoGainButton.getToggleState();
        const float db = proc.engine.getAutoGainDb();
        autoGainValue.setText ((db >= 0.0f ? "+" : "") + juce::String (db, 1) + " dB", juce::dontSendNotification);
        autoGainValue.setColour (juce::Label::textColourId, on ? colours::accent : colours::textDim);
    }

    const int slot = proc.getActiveSlot();
    aButton.setColour (juce::TextButton::buttonColourId, slot == 0 ? colours::buttonOn : colours::panel);
    bButton.setColour (juce::TextButton::buttonColourId, slot == 1 ? colours::buttonOn : colours::panel);

    if (proc.presets.getCurrentIndex() != lastPresetIndex || proc.presets.getCurrentName() != lastPresetName)
        refreshPresetBox();

    const int lat = proc.getLatencySamples();
    const double sr = proc.getSampleRate();
    latencyLabel.setText ("Latency " + juce::String (lat) + " smp"
                              + (sr > 0.0 ? " (" + juce::String (1000.0 * lat / sr, 1) + " ms)" : juce::String()),
                          juce::dontSendNotification);
}

void TamerAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.fillAll (colours::bg);

    auto top = getLocalBounds().removeFromTop (40);
    g.setColour (colours::panel);
    g.fillRect (top);
    g.setColour (colours::panelLine);
    g.drawHorizontalLine (top.getBottom() - 1, 0.0f, (float) getWidth());

    if (titleArea.getWidth() > 120)
    {
        const auto big = uiFont (22.0f, true), small = uiFont (11.0f);
        const float wBig = juce::GlyphArrangement::getStringWidth (big, "TAMER");
        const float wSmall = juce::GlyphArrangement::getStringWidth (small, "by RPLAY");
        const float x0 = (float) titleArea.getCentreX() - (wBig + 8.0f + wSmall) * 0.5f;
        const float cy = (float) titleArea.getCentreY();
        g.setFont (big);
        g.setColour (colours::accent);
        g.drawText ("TAMER", juce::Rectangle<float> (x0, cy - 15.0f, wBig + 2.0f, 30.0f), juce::Justification::centredLeft);
        g.setFont (small);
        g.setColour (colours::textDim);
        g.drawText ("by RPLAY", juce::Rectangle<float> (x0 + wBig + 8.0f, cy - 7.0f, wSmall + 4.0f, 18.0f),
                    juce::Justification::centredLeft);
    }

    auto bottom = getLocalBounds().removeFromBottom (32);
    g.setColour (colours::panel);
    g.fillRect (bottom);
    g.setColour (colours::panelLine);
    g.drawHorizontalLine (bottom.getY(), 0.0f, (float) getWidth());

    g.setColour (colours::panelLine);
    for (auto& s : groupSeparators)
        if (! s.isEmpty())
            g.fillRect (s);
}

void TamerAudioProcessorEditor::resized()
{
    proc.uiWidth = getWidth();
    proc.uiHeight = getHeight();

    auto r = getLocalBounds();

    // top bar
    auto top = r.removeFromTop (40).reduced (8, 6);
    presetBox.setBounds (top.removeFromLeft (240));
    top.removeFromLeft (4);
    prevButton.setBounds (top.removeFromLeft (26));
    top.removeFromLeft (2);
    nextButton.setBounds (top.removeFromLeft (26));
    top.removeFromLeft (4);
    saveButton.setBounds (top.removeFromLeft (52));
    top.removeFromLeft (14);
    undoButton.setBounds (top.removeFromLeft (54));
    top.removeFromLeft (4);
    redoButton.setBounds (top.removeFromLeft (54));
    top.removeFromLeft (14);
    aButton.setBounds (top.removeFromLeft (30));
    top.removeFromLeft (2);
    bButton.setBounds (top.removeFromLeft (30));
    top.removeFromLeft (4);
    copyButton.setBounds (top.removeFromLeft (52));
    bypassButton.setBounds (top.removeFromRight (72));
    top.removeFromRight (6);
    deltaButton.setBounds (top.removeFromRight (64));
    titleArea = juce::Rectangle<int> (copyButton.getRight() + 8, 0,
                                      juce::jmax (0, deltaButton.getX() - 8 - (copyButton.getRight() + 8)), 40);

    // bottom bar
    auto bottom = r.removeFromBottom (32).reduced (10, 5);
    stereoLabel.setBounds (bottom.removeFromLeft (48));
    stereoBox.setBounds (bottom.removeFromLeft (100));
    bottom.removeFromLeft (18);
    linkLabel.setBounds (bottom.removeFromLeft (34));
    linkSlider.setBounds (bottom.removeFromLeft (140));
    linkValue.setBounds (bottom.removeFromLeft (56));
    latencyLabel.setBounds (bottom.removeFromRight (200));
    hintLabel.setBounds (bottom);

    // knob row: [Depth Sens Q Attack Release] | [Threshold Slope] | [Mix Output]
    knobRow = r.removeFromTop (124).reduced (10, 6);
    const int n = (int) knobs.size();
    const int gap = 18;
    const int kw = juce::jmin (110, (knobRow.getWidth() - 2 * gap) / (n + 1));
    auto kr = knobRow.withSizeKeepingCentre ((n + 1) * kw + 2 * gap, knobRow.getHeight());
    for (int i = 0; i < n; ++i)
    {
        if (i == 5 || i == 7)
        {
            auto sep = kr.removeFromLeft (gap);
            groupSeparators[i == 5 ? 0 : 1] = sep.withSizeKeepingCentre (1, sep.getHeight() - 30);
        }
        knobs[(size_t) i]->setBounds (kr.removeFromLeft (kw));
    }
    {
        // Auto Gain column next to Output: readout box on top (like the knob value boxes), toggle below
        auto col = kr.removeFromLeft (kw);
        autoGainValue.setBounds (col.removeFromTop (20).reduced (6, 0));
        autoGainButton.setBounds (col.withSizeKeepingCentre (juce::jmin (kw - 8, 92), 28).translated (0, -8));
    }

    // display + meters
    r.reduce (8, 4);
    meters.setBounds (r.removeFromRight (64));
    r.removeFromRight (6);
    spectrum.setBounds (r);

    if (saveOverlay != nullptr)
        saveOverlay->setBounds (getLocalBounds());
}
