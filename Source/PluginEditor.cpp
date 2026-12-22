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
    applyThemeColours();
    valueLabel.setEditable (false, true, false);
    valueLabel.onTextChange = [this] { commitText(); };
    addAndMakeVisible (valueLabel);

    nameLabel.setText (title, juce::dontSendNotification);
    nameLabel.setJustificationType (juce::Justification::centred);
    nameLabel.setFont (uiFont (13.0f));
    addAndMakeVisible (nameLabel);

    refreshValue();
}

void Knob::refreshValue()
{
    // not while the box is being typed into: setting the text would close the editor (a knob that moves
    // with host automation would otherwise throw the user out in the middle of a number)
    if (! valueLabel.isBeingEdited())
        valueLabel.setText (param->getCurrentValueAsText(), juce::dontSendNotification);
}

// A number typed into the value box. Text without a number (empty box, letters) changes nothing.
void Knob::commitText()
{
    const auto text = valueLabel.getText();
    if (hasNumber (text))
    {
        float v = param->getValueForText (text);
        // a range that ends at 0 (Threshold, -120..0 dB): a number typed without its minus sign is meant negative
        if (param->getNormalisableRange().end <= 0.0f && parseNumber (text) > 0.0f)
            v = param->getValueForText ("-" + text);
        if (std::isfinite (v))
        {
            param->beginChangeGesture();
            param->setValueNotifyingHost (juce::jlimit (0.0f, 1.0f, v));
            param->endChangeGesture();
        }
    }
    valueLabel.setText (param->getCurrentValueAsText(), juce::dontSendNotification);
}

void Knob::applyThemeColours()
{
    valueLabel.setColour (juce::Label::backgroundColourId, pal().field);
    valueLabel.setColour (juce::Label::outlineColourId, pal().line);
    // the in-place editor (double-click) copies this; juce::Label sets it transparent, which on the white
    // Sakura boxes leaves the box being typed into without an edge until it has keyboard focus
    valueLabel.setColour (juce::TextEditor::outlineColourId, pal().line);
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
    // Hosts hand audio over in bursts (Studio One with a large buffer: several blocks at once, then nothing for
    // tens of ms). Move the meters only when new audio arrived, falling by the time since the last update;
    // between bursts keep what is shown. With no audio for a while (transport stopped) they fall normally.
    const double now = tamer::uiNowMs();
    const auto blocks = proc.blockCount.load();
    const bool fresh = blocks != lastBlocks;
    lastBlocks = blocks;
    if (fresh)
        lastFreshMs = now;
    else if (now - lastFreshMs < 250.0)
        return;
    const float dt = lastUpdateMs > 0.0 ? (float) juce::jlimit (0.0, 0.5, (now - lastUpdateMs) / 1000.0) : 0.0f;
    lastUpdateMs = now;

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
    const auto& p = pal();
    g.fillAll (p.bg);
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
            g.setColour (p.meterWell);
            g.fillRect (bar);
            const float y = mapY (level[idx]);
            g.setGradientFill (juce::ColourGradient (p.meterHigh, 0.0f, mapY (6.0f),
                                                     p.meterLow, 0.0f, mapY (-40.0f), false));
            g.fillRect (bar.withTop (y));
            hmax = juce::jmax (hmax, hold[idx]);
        }
        g.setColour (hmax > 0.0f ? p.meterClip : p.text);
        g.drawText (hmax <= -99.0f ? juce::String ("-inf") : juce::String (hmax, 1),
                    juce::Rectangle<float> (col.getX() - 4.0f, header.getY(), col.getWidth() + 8.0f, 16.0f),
                    juce::Justification::centred);
        g.setColour (p.textDim);
        g.drawText (grp == 0 ? "IN" : "OUT", juce::Rectangle<float> (col.getX() - 4.0f, header.getY() + 16.0f, col.getWidth() + 8.0f, 14.0f),
                    juce::Justification::centred);
    }
    g.setColour (p.line);
    const float y0 = mapY (0.0f);
    g.drawHorizontalLine (juce::roundToInt (y0), r.getX(), r.getRight());
}

//==============================================================================
SaveOverlay::SaveOverlay (std::function<void (const juce::String&)> onSave, std::function<void()> onCancel,
                          std::function<bool (const juce::String&)> nameExists)
    : save (std::move (onSave)), cancel (std::move (onCancel)), exists (std::move (nameExists))
{
    title.setText (ko (u8"프리셋 이름"), juce::dontSendNotification);
    title.setFont (uiFont (14.0f, true));
    addAndMakeVisible (title);

    nameEditor.setFont (uiFont (15.0f));
    nameEditor.onReturnKey = [this] { trySave (nameEditor.getText()); };
    nameEditor.onEscapeKey = [this] { cancel(); };
    addAndMakeVisible (nameEditor);

    saveButton.setButtonText (ko (u8"저장"));
    cancelButton.setButtonText (ko (u8"취소"));
    saveButton.onClick = [this] { trySave (nameEditor.getText()); };
    cancelButton.onClick = [this] { cancel(); };
    addAndMakeVisible (saveButton);
    addAndMakeVisible (cancelButton);
}

void SaveOverlay::trySave (const juce::String& name)
{
    if (exists != nullptr && exists (name) && confirmedName != name)
    {
        confirmedName = name;
        title.setText (ko (u8"같은 이름이 있음. 저장을 한 번 더 누르면 덮어씀"), juce::dontSendNotification);
        return;
    }
    save (name);
}

void SaveOverlay::paint (juce::Graphics& g)
{
    const auto& p = pal();
    g.fillAll (p.overlayVeil);
    auto box = getLocalBounds().withSizeKeepingCentre (360, 132).toFloat();
    g.setColour (p.overlayBox);
    g.fillRoundedRectangle (box, 6.0f);
    g.setColour (p.line);
    g.drawRoundedRectangle (box, 6.0f, 1.0f);
}

//==============================================================================
namespace
{
    juce::Path makeGear (float cx, float cy, float outerR)
    {
        juce::Path gear;
        const int teeth = 8;
        const float innerR = outerR * 0.74f, holeR = outerR * 0.36f;
        const float step = juce::MathConstants<float>::twoPi / (float) teeth;
        auto at = [cx, cy] (float r, float a) { return juce::Point<float> (cx + r * std::sin (a), cy - r * std::cos (a)); };
        for (int k = 0; k < teeth; ++k)
        {
            const float a = (float) k * step;
            const auto p0 = at (innerR, a - step * 0.30f);
            if (k == 0) gear.startNewSubPath (p0);
            else        gear.lineTo (p0);
            gear.lineTo (at (outerR, a - step * 0.17f));
            gear.lineTo (at (outerR, a + step * 0.17f));
            gear.lineTo (at (innerR, a + step * 0.30f));
        }
        gear.closeSubPath();
        gear.addEllipse (cx - holeR, cy - holeR, holeR * 2.0f, holeR * 2.0f);
        gear.setUsingNonZeroWinding (false);   // the hole is cut out
        return gear;
    }
}

void GearButton::paintButton (juce::Graphics& g, bool over, bool down)
{
    getLookAndFeel().drawButtonBackground (g, *this, findColour (juce::TextButton::buttonColourId), over, down);
    const auto r = getLocalBounds().toFloat();
    const float outerR = juce::jmin (r.getWidth(), r.getHeight()) * 0.31f;
    g.setColour (over || down ? pal().text : pal().textDim);
    g.fillPath (makeGear (r.getCentreX(), r.getCentreY(), outerR));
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
    gearButton.onClick = [this] { showSettingsMenu(); };
    addAndMakeVisible (gearButton);

    presetBox.setTextWhenNothingSelected ("-");
    presetBox.onChange = [this]
    {
        // also the preset that is already the current one: its box shows "name *" once the settings differ
        // from it, and picking it again loads it again
        const int id = presetBox.getSelectedId();
        if (id > 0)
        {
            proc.presets.load (id - 1);
            lastPresetIndex = -2;   // the next timer tick shows what is current now (also when nothing could be loaded)
        }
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
    copyButton.setTooltip (ko (u8"지금 세팅을 A/B의 다른 쪽에 복사"));

    deltaButton.setClickingTogglesState (true);
    bypassButton.setClickingTogglesState (true);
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
    autoGainButton.setTooltip (ko (u8"깎여서 줄어든 음량을 원음의 체감 음량에 천천히 맞춤"));
    autoGainAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (proc.apvts, pid::autogain, autoGainButton);
    addAndMakeVisible (autoGainButton);
    autoGainValue.setJustificationType (juce::Justification::centred);
    autoGainValue.setFont (uiFont (12.5f));
    addAndMakeVisible (autoGainValue);

    addAndMakeVisible (spectrum);
    addAndMakeVisible (meters);

    // bottom bar
    stereoLabel.setText ("Stereo", juce::dontSendNotification);
    stereoLabel.setFont (uiFont (13.0f));
    addAndMakeVisible (stereoLabel);
    stereoBox.addItemList ({ "L/R", "Mid/Side" }, 1);
    addAndMakeVisible (stereoBox);
    stereoAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (proc.apvts, pid::stmode, stereoBox);

    // which channel is cut: both, or only the first (L / Mid) or the second (R / Side)
    targetLabel.setText ("Process", juce::dontSendNotification);
    targetLabel.setFont (uiFont (13.0f));
    addAndMakeVisible (targetLabel);
    targetBox.addItemList ({ "Both", "Left", "Right" }, 1);
    targetBox.setTooltip (ko (u8"스테레오 트랙에서 깎을 채널. Both = 둘 다, 나머지 = 한 채널만 (L/R 또는 Mid/Side)"));
    addAndMakeVisible (targetBox);
    targetAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (proc.apvts, pid::target, targetBox);
    refreshTargetBox();

    linkLabel.setText ("Link", juce::dontSendNotification);
    linkLabel.setFont (uiFont (13.0f));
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

    // sidechain: detect on the external input / listen to it
    scButton.setClickingTogglesState (true);
    listenButton.setClickingTogglesState (true);
    scAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (proc.apvts, pid::sidechain, scButton);
    listenAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (proc.apvts, pid::sclisten, listenButton);
    addAndMakeVisible (scButton);
    addAndMakeVisible (listenButton);

    latencyLabel.setFont (uiFont (12.0f));
    latencyLabel.setJustificationType (juce::Justification::centredRight);
    addAndMakeVisible (latencyLabel);

    hintLabel.setFont (uiFont (12.0f));
    hintLabel.setJustificationType (juce::Justification::centred);
    addAndMakeVisible (hintLabel);

    applyThemeColours();
    theme->addChangeListener (this);

    addMouseListener (this, true);   // begin a new undo transaction on every click

    setResizable (true, true);
    setResizeLimits (900, 560, 2400, 1500);
    setSize (juce::jlimit (900, 2400, proc.uiWidth), juce::jlimit (560, 1500, proc.uiHeight));

    refreshPresetBox();

    // A clicked button or list must not keep the keyboard: Enter would click the button again (Bypass would flip back),
    // the arrow keys would step the list to another preset, and the DAW may have a use of its own for these keys.
    std::function<void (juce::Component&)> dropKeyboard = [&dropKeyboard] (juce::Component& c)
    {
        if (dynamic_cast<juce::Button*> (&c) != nullptr || dynamic_cast<juce::ComboBox*> (&c) != nullptr)
            c.setWantsKeyboardFocus (false);
        for (auto* child : c.getChildren())
            dropKeyboard (*child);
    };
    dropKeyboard (*this);

    // peaks gathered while no window was open are not what is happening now: the meters and the sidechain line start here
    for (int c = 0; c < 2; ++c)
    {
        proc.inPeak[c].store (0.0f);
        proc.outPeak[c].store (0.0f);
    }
    proc.scPeak.store (0.0f);

    startTimerHz (60);
}

TamerAudioProcessorEditor::~TamerAudioProcessorEditor()
{
    stopTimer();
    juce::PopupMenu::dismissAllActiveMenus();   // they are drawn with this window's look
    // closed in the middle of a drag: no mouse-up will come, so end what the drag started
    spectrum.cancelInteraction();   // node / threshold gestures, Band Listen
    proc.endOpenGestures();         // knobs and sliders
    proc.engine.clearAudition();
    theme->removeChangeListener (this);
    removeMouseListener (this);
    setLookAndFeel (nullptr);
}

void TamerAudioProcessorEditor::changeListenerCallback (juce::ChangeBroadcaster*)
{
    applyTheme();
}

void TamerAudioProcessorEditor::applyTheme()
{
    lnf.applyPalette (pal());
    applyThemeColours();
    sendLookAndFeelChange();
}

// Colours set directly on components (they override the look-and-feel, so they are re-set on a theme change).
void TamerAudioProcessorEditor::applyThemeColours()
{
    const auto& p = pal();
    for (auto& k : knobs)
        k->applyThemeColours();
    autoGainValue.setColour (juce::Label::backgroundColourId, p.field);
    autoGainValue.setColour (juce::Label::outlineColourId, p.line);
    autoGainValue.setColour (juce::Label::textColourId, autoGainButton.getToggleState() ? p.accentText : p.textDim);
    bypassButton.setColour (juce::TextButton::buttonOnColourId, p.bypassOn);
    for (auto* l : { &stereoLabel, &targetLabel, &linkLabel, &latencyLabel, &hintLabel })
        l->setColour (juce::Label::textColourId, p.textDim);
    const int slot = proc.getActiveSlot();
    aButton.setColour (juce::TextButton::buttonColourId, slot == 0 ? p.buttonOn : p.field);
    bButton.setColour (juce::TextButton::buttonColourId, slot == 1 ? p.buttonOn : p.field);
}

juce::PopupMenu TamerAudioProcessorEditor::createSettingsMenu() const
{
    const auto cur = currentTheme();
    juce::PopupMenu m;
    m.addSectionHeader ("Theme");
    m.addItem (1, "Sakura", true, cur == ThemeId::Sakura);
    m.addItem (2, "Dark", true, cur == ThemeId::Dark);
    m.addSeparator();
    m.addItem (99, juce::String (JucePlugin_Name) + " " + JucePlugin_VersionString, false, false);   // to read, not to choose
    return m;
}

void TamerAudioProcessorEditor::settingsMenuChosen (int result)
{
    if (result == 1)
        theme->setTheme (ThemeId::Sakura);
    else if (result == 2)
        theme->setTheme (ThemeId::Dark);
}

void TamerAudioProcessorEditor::showSettingsMenu (juce::Component* parentForTesting)
{
    juce::Component::SafePointer<TamerAudioProcessorEditor> safe (this);
    auto m = createSettingsMenu();
    m.setLookAndFeel (&getLookAndFeel());   // the menu is a window of its own: without this it comes up in JUCE's default look
    auto options = juce::PopupMenu::Options().withTargetComponent (&gearButton);
    if (parentForTesting != nullptr)
        options = options.withParentComponent (parentForTesting);
    m.showMenuAsync (options, [safe] (int r)
                              {
                                  if (safe != nullptr)
                                      safe->settingsMenuChosen (r);
                              });
}

void TamerAudioProcessorEditor::mouseDown (const juce::MouseEvent& e)
{
    proc.beginUndoStep();
    // the list opens after this: a preset saved in another window or in Explorer since then is in it
    if (e.eventComponent == &presetBox || presetBox.isParentOf (e.eventComponent))
        refreshPresetBox();
}

// The Process box names its channels after the stereo mode; on a mono track there is nothing to choose.
void TamerAudioProcessorEditor::refreshTargetBox()
{
    const int mode = proc.apvts.getRawParameterValue (pid::stmode)->load() > 0.5f ? 1 : 0;
    if (mode != targetBoxMode)
    {
        targetBoxMode = mode;
        const int selected = targetBox.getSelectedId();   // (before the names change: it is found by name)
        targetBox.changeItemText (2, mode == 1 ? "Mid" : "Left");
        targetBox.changeItemText (3, mode == 1 ? "Side" : "Right");
        targetBox.setSelectedId (selected, juce::dontSendNotification);   // shows the new name
    }
    const bool stereo = proc.getTotalNumOutputChannels() > 1;
    targetBox.setEnabled (stereo);
    targetLabel.setEnabled (stereo);
}

// The hint is shown whole or not at all: the longest of these that fits, never squeezed or cut.
void TamerAudioProcessorEditor::layoutHint()
{
    // the key is called Option on a Mac keyboard
   #if JUCE_MAC
    const juce::String listen = "Option" + ko (u8"+누름: 대역 듣기");
   #else
    const juce::String listen = "Alt" + ko (u8"+누름: 대역 듣기");
   #endif
    const juce::String variants[] = {
        ko (u8"더블클릭: 노드 추가/삭제   드래그: 이동   휠: 폭   우클릭: 종류   노란 선: Threshold   ") + listen,
        ko (u8"더블클릭: 노드 추가/삭제   휠: 폭   우클릭: 종류   ") + listen,
        ko (u8"더블클릭: 노드   휠: 폭   ") + listen,
        listen,
    };
    const int room = hintLabel.getWidth() - hintLabel.getBorderSize().getLeftAndRight();
    juce::String chosen;
    for (auto& t : variants)
    {
        if (juce::GlyphArrangement::getStringWidthInt (uiFont (12.0f), t) <= room)
        {
            chosen = t;
            break;
        }
    }
    hintLabel.setText (chosen, juce::dontSendNotification);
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
    const bool modified = proc.presets.isModified();
    if (cur >= 0 && ! modified)
    {
        presetBox.setSelectedId (cur + 1, juce::dontSendNotification);
    }
    else
    {
        // nothing selected, so picking the preset again reloads it; "*" = no longer what the preset set
        presetBox.setSelectedId (0, juce::dontSendNotification);
        presetBox.setText (proc.presets.getCurrentName() + (modified ? " *" : ""), juce::dontSendNotification);
    }
    lastPresetIndex = cur;
    lastPresetName = proc.presets.getCurrentName();
    lastPresetModified = modified;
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
        },
        [safe] (const juce::String& name) { return safe != nullptr && safe->proc.presets.userPresetExists (name); });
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

    const auto& p = pal();
    {
        const bool on = autoGainButton.getToggleState();
        const float db = proc.engine.getAutoGainDb();
        const auto number = fixedText (db, 1);
        autoGainValue.setText ((number.startsWithChar ('-') ? "" : "+") + number + " dB", juce::dontSendNotification);
        autoGainValue.setColour (juce::Label::textColourId, on ? p.accentText : p.textDim);
    }

    const int slot = proc.getActiveSlot();
    aButton.setColour (juce::TextButton::buttonColourId, slot == 0 ? p.buttonOn : p.field);
    bButton.setColour (juce::TextButton::buttonColourId, slot == 1 ? p.buttonOn : p.field);

    // sidechain state for the display: not connected / no signal / detecting / listening
    {
        const bool scOn = scButton.getToggleState();
        listenButton.setEnabled (scOn);
        const double now = tamer::uiNowMs();
        if (proc.scPeak.exchange (0.0f) > 1.0e-5f)   // above -100 dBFS
            lastScSignalMs = now;
        auto st = SpectrumView::ScStatus::Off;
        if (scOn)
        {
            if (proc.scChannels.load() == 0)
                st = SpectrumView::ScStatus::NotConnected;
            else if (now - lastScSignalMs > 600.0)
                st = SpectrumView::ScStatus::Silent;
            else
                st = listenButton.getToggleState() ? SpectrumView::ScStatus::Listening : SpectrumView::ScStatus::Active;
        }
        spectrum.setSidechainStatus (st);
    }

    if (proc.presets.getCurrentIndex() != lastPresetIndex || proc.presets.getCurrentName() != lastPresetName
        || proc.presets.isModified() != lastPresetModified)
        refreshPresetBox();
    refreshTargetBox();

    const int lat = proc.getLatencySamples();
    const double sr = proc.getSampleRate();
    latencyLabel.setText ("Latency " + juce::String (lat) + " smp"
                              + (sr > 0.0 ? " (" + juce::String (1000.0 * lat / sr, 1) + " ms)" : juce::String()),
                          juce::dontSendNotification);
}

void TamerAudioProcessorEditor::paint (juce::Graphics& g)
{
    const auto& p = pal();
    g.fillAll (p.bg);

    auto top = getLocalBounds().removeFromTop (40);
    g.setColour (p.bar);
    g.fillRect (top);
    g.setColour (p.line);
    g.drawHorizontalLine (top.getBottom() - 1, 0.0f, (float) getWidth());

    if (showTitle)
    {
        g.setFont (uiFont (22.0f, true));
        g.setColour (p.title);
        g.drawText ("TAMER", titleArea, juce::Justification::centred);
    }

    auto bottom = getLocalBounds().removeFromBottom (32);
    g.setColour (p.bar);
    g.fillRect (bottom);
    g.setColour (p.line);
    g.drawHorizontalLine (bottom.getY(), 0.0f, (float) getWidth());

    g.setColour (p.line);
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
    presetBox.setBounds (top.removeFromLeft (juce::jlimit (200, 240, getWidth() - 700)));   // narrower in a small window: room for the title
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
    gearButton.setBounds (top.removeFromRight (30));
    top.removeFromRight (6);
    bypassButton.setBounds (top.removeFromRight (72));
    top.removeFromRight (6);
    deltaButton.setBounds (top.removeFromRight (64));
    titleArea = juce::Rectangle<int> (copyButton.getRight() + 8, 0,
                                      juce::jmax (0, deltaButton.getX() - 8 - (copyButton.getRight() + 8)), 40);
    showTitle = juce::GlyphArrangement::getStringWidthInt (uiFont (22.0f, true), "TAMER") + 6 <= titleArea.getWidth();

    // bottom bar
    auto bottom = r.removeFromBottom (32).reduced (10, 5);
    const bool narrow = getWidth() < 1040;
    stereoLabel.setBounds (bottom.removeFromLeft (48));
    stereoBox.setBounds (bottom.removeFromLeft (104));
    bottom.removeFromLeft (narrow ? 6 : 12);
    targetLabel.setBounds (bottom.removeFromLeft (60));
    targetBox.setBounds (bottom.removeFromLeft (84));
    bottom.removeFromLeft (narrow ? 6 : 14);
    linkLabel.setBounds (bottom.removeFromLeft (34));
    linkSlider.setBounds (bottom.removeFromLeft (narrow ? 96 : 140));
    linkValue.setBounds (bottom.removeFromLeft (52));
    scButton.setBounds (bottom.removeFromLeft (38));
    bottom.removeFromLeft (4);
    listenButton.setBounds (bottom.removeFromLeft (56));
    bottom.removeFromLeft (8);
    latencyLabel.setBounds (bottom.removeFromRight (176));
    hintLabel.setBounds (bottom);
    layoutHint();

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
