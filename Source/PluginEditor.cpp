#include "PluginEditor.h"

#include "Params.h"

using namespace tamer;

namespace
{
    juce::String ko (const char* utf8) { return juce::String::fromUTF8 (utf8); }

    // window size at 100 %
    constexpr int kMinW = 900, kMinH = 560, kMaxW = 2400, kMaxH = 1500;

    constexpr int kHeaderH = 42, kKnobRowH = 132, kBarH = 36, kHintH = 30;
    constexpr float kTextPx = 14.0f, kHintPx = 15.0f;   // (text sizes: see pxFont)
    constexpr float kLargeValuePx = 21.0f, kLargeNamePx = 19.0f, kCaptionPx = 15.5f;   // Simple view
    constexpr float kMarkPx = 15.0f;                    // "LISTEN: DELTA", bold
    constexpr int kHostTitleH = 80;                     // what the DAW puts above the window: its title bar and its own controls

    juce::Font titleFont() { return pxFont (17.0f, true); }

    // what the hint bar shows while the mouse is over a component (or over a child that has no hint of its own)
    void setHint (juce::Component& c, const juce::String& text) { c.getProperties().set ("hint", text); }
}

//==============================================================================
FineSlider::FineSlider (TamerAudioProcessor& p) : proc (p)
{
    // not JUCE's own Ctrl + drag: it hides the mouse and puts it back somewhere else
    setVelocityModeParameters (1.0, 1, 0.0, false);
}

void FineSlider::mouseDown (const juce::MouseEvent& e)
{
    held = isEnabled() && ! isOtherButton (e.mods);
    if (! held)
        return;
    lastPos = fedPos = e.position;
    if (isHorizontal() && isFine (e.mods))
        fedPos.x = getPositionOfValue (getValue());   // the thumb does not go to the pointer first
    downPos = fedPos;
    downProportion = valueToProportionOfLength (getValue());
    juce::Slider::mouseDown (e.withNewPosition (fedPos));
}

// juce::Slider works the value out from the pointer's position. It is given one that follows the mouse, by a tenth of each
// movement while Shift, Ctrl or Cmd is held: pressing the key or letting it go in the middle of a drag changes the speed
// from there on, and nothing jumps. What went past the end stop is dropped before a fine movement: at a tenth of the speed
// the way back over it would be ten times as long.
void FineSlider::mouseDrag (const juce::MouseEvent& e)
{
    if (! held)
        return;
    const auto step = e.position - lastPos;
    lastPos = e.position;
    if (isFine (e.mods))
    {
        if (isHorizontal())
        {
            fedPos.x = juce::jlimit (getPositionOfValue (getMinimum()), getPositionOfValue (getMaximum()), fedPos.x);
        }
        else
        {
            const double range = getMouseDragSensitivity(), moved = (fedPos.x - downPos.x) + (downPos.y - fedPos.y);
            fedPos.y += (float) (moved - juce::jlimit (-downProportion * range, (1.0 - downProportion) * range, moved));
        }
        fedPos += step * kFineFactor;
    }
    else
    {
        fedPos += step;
    }
    juce::Slider::mouseDrag (e.withNewPosition (fedPos));
}

void FineSlider::mouseUp (const juce::MouseEvent& e)
{
    if (held)
        juce::Slider::mouseUp (e);
    held = false;
}

void FineSlider::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (! isOtherButton (e.mods))
        juce::Slider::mouseDoubleClick (e);
}

void FineSlider::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
{
    if (! isEnabled() || held || e.mods.isAnyMouseButtonDown())
        return;   // one thing at a time
    const bool sideways = std::abs (w.deltaX) > std::abs (w.deltaY) && ! e.mods.isShiftDown();   // turns it too, as juce::Slider has it
    float notches = wheelNotches (w, sideways ? -w.deltaX : wheelDelta (e.mods, w));
    if (notches == 0.0f || notchTwice (e, notches))
        return;
    if (isFine (e.mods))
        notches *= kFineFactor;

    const double now = uiNowMs();
    if (now - wheelMs >= kWheelPauseMs)
        wheelSerial = -1;
    // what is less than a step of the value is kept for the next message
    if (now - wheelMs >= kWheelPauseMs || getValue() != wheelValue)
        wheelPos = valueToProportionOfLength (getValue());
    wheelMs = now;
    constexpr double perNotch = 0.15 * 0.5 * 120.0 / 256.0;   // of the way from one end to the other, as juce::Slider has it
    wheelPos = juce::jlimit (0.0, 1.0, wheelPos + perNotch * notches);
    const double target = getNormalisableRange().snapToLegalValue (proportionOfLengthToValue (wheelPos));
    if (target != getValue())
    {
        // a turn of the wheel has no mouse-down: it starts its own undo step, and what follows without a pause joins it
        const juce::ScopedValueSetter<bool> join (proc.joinUndoStep, wheelSerial == proc.getUndoSerial());
        {
            ScopedDragNotification one (*this);
            setValue (target, juce::sendNotificationSync);
        }
        wheelSerial = proc.getUndoSerial();
    }
    wheelValue = getValue();
}

//==============================================================================
Knob::Knob (TamerAudioProcessor& p, const juce::String& paramID, const juce::String& title, bool bipolar)
    : param (p.apvts.getParameter (paramID)), slider (p)
{

    slider.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
    slider.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
    slider.setRotaryParameters (juce::MathConstants<float>::pi * 1.25f, juce::MathConstants<float>::pi * 2.75f, true);
    slider.getProperties().set ("bipolar", bipolar);
    addAndMakeVisible (slider);
    attachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (p.apvts, paramID, slider);
    slider.setDoubleClickReturnValue (true, param->convertFrom0to1 (param->getDefaultValue()));
    slider.onValueChange = [this] { refreshValue(); };

    valueLabel.setJustificationType (juce::Justification::centred);
    valueLabel.setFont (pxFont (kTextPx));
    valueLabel.setBorderSize ({ 1, 2, 1, 2 });
    applyThemeColours();
    valueLabel.setEditable (false, true, false);
    valueLabel.onTextChange = [this] { commitText(); };
    valueLabel.onEditorShow = [this]   // a number being typed stands where it stood
    {
        auto* ed = valueLabel.getCurrentTextEditor();
        ed->setJustification (juce::Justification::centred);
        ed->setIndents (2, 0);
    };
    addAndMakeVisible (valueLabel);

    nameLabel.setText (title, juce::dontSendNotification);
    nameLabel.setJustificationType (juce::Justification::centred);
    nameLabel.setFont (pxFont (kTextPx));
    nameLabel.setBorderSize ({ 0, 0, 0, 0 });
    addAndMakeVisible (nameLabel);

    caption.setJustificationType (juce::Justification::centred);
    caption.setFont (pxFont (kCaptionPx));
    caption.setBorderSize ({ 0, 0, 0, 0 });
    addChildComponent (caption);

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
    caption.setColour (juce::Label::textColourId, pal().textDim);
}

void Knob::setLarge (bool l)
{
    large = l;
    valueLabel.setFont (large ? pxFont (kLargeValuePx, true) : pxFont (kTextPx));
    nameLabel.setFont (large ? pxFont (kLargeNamePx, true) : pxFont (kTextPx));
    caption.setVisible (large);
    resized();
}

void Knob::resized()
{
    auto r = getLocalBounds();
    if (large)
    {
        valueLabel.setBounds (r.removeFromTop (34).withSizeKeepingCentre (juce::jmin (134, r.getWidth() - 12), 34));
        caption.setBounds (r.removeFromBottom (24));
        nameLabel.setBounds (r.removeFromBottom (28));
        slider.setBounds (r.withTrimmedTop (6).withTrimmedBottom (1));
        return;
    }
    valueLabel.setBounds (r.removeFromTop (24).reduced (4, 0));
    nameLabel.setBounds (r.removeFromBottom (22));
    slider.setBounds (r.withTrimmedTop (3));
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
    waiting = bursts.between (now, fresh);
    if (waiting)
        return;
    const float dt = lastUpdateMs > 0.0 ? (float) juce::jlimit (0.0, 0.5, (now - lastUpdateMs) / 1000.0) : 0.0f;
    lastUpdateMs = now;

    const float v[4] = { proc.inPeak[0].exchange (0.0f), proc.inPeak[1].exchange (0.0f),
                         proc.outPeak[0].exchange (0.0f), proc.outPeak[1].exchange (0.0f) };
    for (int i = 0; i < 4; ++i)
    {
        const float db = juce::Decibels::gainToDecibels (v[i], -100.0f);
        // (falling from the end of the scale, however far beyond it a peak was: a broken sample is told by the number)
        level[i] = juce::jmin (kTopDb, juce::jmax (db, level[i] - 24.0f * dt));
        if (fresh)
            peaks[i].add (now, db);
        const auto* peak = peaks[i].get (now);
        hold[i] = peak != nullptr ? peak->value : -100.0f;
    }
    repaint();
}

void MeterView::paint (juce::Graphics& g)
{
    const auto& p = pal();
    g.fillAll (p.bg);
    const bool stereo = proc.getTotalNumOutputChannels() > 1;
    // the bars are as high as the plot beside them; above them the peak and which side of the plug-in it is
    auto r = getLocalBounds().toFloat().reduced (2.0f, 0.0f);
    auto header = r.removeFromTop ((float) headerHeight);
    r.removeFromBottom ((float) SpectrumView::kAxisHeight);
    const float rowH = 19.0f;
    header.removeFromTop (header.getHeight() - 2.0f * rowH);
    g.setFont (pxFont (kTextPx));
    auto mapY = [&r] (float db) { return r.getBottom() - juce::jlimit (0.0f, 1.0f, (db - kBottomDb) / (kTopDb - kBottomDb)) * r.getHeight(); };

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
            g.setGradientFill (juce::ColourGradient (p.meterHigh, 0.0f, mapY (kTopDb),
                                                     p.meterLow, 0.0f, mapY (-40.0f), false));
            g.fillRect (bar.withTop (y));
            hmax = juce::jmax (hmax, hold[idx]);
        }
        const auto numberBox = juce::Rectangle<float> (col.getX() - 3.0f, header.getY(), col.getWidth() + 6.0f, rowH);
        const bool over = hmax >= 0.0f;   // 0 dBFS reached: impossible to overlook
        if (over)
        {
            g.setColour (p.meterClip);
            g.fillRoundedRectangle (numberBox, 3.0f);
        }
        g.setColour (over ? p.meterClipText : p.text);
        g.drawText (hmax <= -99.0f ? juce::String ("-inf") : fixedText (hmax, 1), numberBox, juce::Justification::centred, false);
        g.setColour (p.textDim);
        g.drawText (grp == 0 ? "IN" : "OUT", numberBox.translated (0.0f, rowH), juce::Justification::centred, false);
    }
    g.setColour (p.textDim);
    const float y0 = mapY (0.0f);
    g.drawHorizontalLine (juce::roundToInt (y0), r.getX(), r.getRight());
}

//==============================================================================
SaveOverlay::SaveOverlay (std::function<juce::String (const juce::String&)> onSave, std::function<void()> onCancel,
                          std::function<bool (const juce::String&)> nameExists)
    : save (std::move (onSave)), cancel (std::move (onCancel)), exists (std::move (nameExists))
{
    title.setText (ko (u8"프리셋 이름"), juce::dontSendNotification);
    title.setFont (pxFont (kTextPx, true));
    title.setBorderSize ({ 0, 0, 0, 0 });
    addAndMakeVisible (title);

    nameEditor.setFont (pxFont (15.0f));
    nameEditor.onReturnKey = [this] { trySave (nameEditor.getText()); };
    nameEditor.onEscapeKey = [this] { cancel(); };
    addAndMakeVisible (nameEditor);

    saveButton.setButtonText (ko (u8"저장"));
    cancelButton.setButtonText (ko (u8"취소"));
    saveButton.onClick = [this] { trySave (nameEditor.getText()); };
    cancelButton.onClick = [this] { cancel(); };
    addAndMakeVisible (saveButton);
    addAndMakeVisible (cancelButton);
    setHint (*this, ko (u8"프리셋 이름을 쓰고 Enter 또는 저장. 이름은 프리셋 목록의 구분선 아래에 나옵니다"));
    setHint (saveButton, ko (u8"저장 — 지금 설정을 이 이름으로 저장 (Enter와 같음)"));
    setHint (cancelButton, ko (u8"취소 — 저장하지 않고 닫기 (Esc와 같음)"));
}

void SaveOverlay::trySave (const juce::String& name)
{
    if (exists != nullptr && exists (name) && confirmedName != name)
    {
        confirmedName = name;
        title.setText (ko (u8"같은 이름이 있음. 저장을 한 번 더 누르면 덮어씀"), juce::dontSendNotification);
        return;
    }
    if (const auto why = save (name); why.isNotEmpty())
        title.setText (why, juce::dontSendNotification);
}

void SaveOverlay::paint (juce::Graphics& g)
{
    const auto& p = pal();
    g.fillAll (p.overlayVeil);
    auto box = getLocalBounds().withSizeKeepingCentre (kBoxW, kBoxH).toFloat();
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
    auto box = getLocalBounds().withSizeKeepingCentre (kBoxW, kBoxH).reduced (18, 14);
    title.setBounds (box.removeFromTop (24));
    box.removeFromTop (6);
    nameEditor.setBounds (box.removeFromTop (32));
    box.removeFromTop (14);
    auto row = box.removeFromTop (30);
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
    : AudioProcessorEditor (p), proc (p), spectrum (p), meters (p), linkSlider (p)
{
    setLookAndFeel (&lnf);
    addAndMakeVisible (content);

    // top bar
    gearButton.onClick = [this] { showSettingsMenu(); };
    content.addAndMakeVisible (gearButton);
    simpleButton.setConnectedEdges (juce::Button::ConnectedOnRight);
    fullButton.setConnectedEdges (juce::Button::ConnectedOnLeft);
    simpleButton.onClick = [this] { theme->setView (ViewId::Simple); };
    fullButton.onClick = [this] { theme->setView (ViewId::Full); };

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
    content.addAndMakeVisible (presetBox);

    prevButton.onClick = [this] { proc.presets.step (-1); };
    nextButton.onClick = [this] { proc.presets.step (+1); };
    saveButton.onClick = [this] { openSaveOverlay(); };
    undoButton.onClick = [this] { proc.undoManager.undo(); refreshUndoButtons(); };
    redoButton.onClick = [this] { proc.undoManager.redo(); refreshUndoButtons(); };

    aButton.setClickingTogglesState (false);
    bButton.setClickingTogglesState (false);
    aButton.onClick = [this] { proc.selectSlot (0); refreshUndoButtons(); };
    bButton.onClick = [this] { proc.selectSlot (1); refreshUndoButtons(); };
    copyButton.onClick = [this] { proc.copyActiveToOther(); refreshUndoButtons(); };

    deltaButton.setClickingTogglesState (true);
    bypassButton.setClickingTogglesState (true);
    deltaAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (proc.apvts, pid::delta, deltaButton);
    bypassAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (proc.apvts, pid::bypass, bypassButton);

    for (auto* b : { &prevButton, &nextButton, &saveButton, &undoButton, &redoButton, &aButton, &bButton,
                     &copyButton, &deltaButton, &bypassButton, &simpleButton, &fullButton })
        content.addAndMakeVisible (*b);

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
        knobs.push_back (std::make_unique<Knob> (proc, *d.id, d.name, d.bipolar));
        content.addAndMakeVisible (*knobs.back());
    }

    autoGainButton.setClickingTogglesState (true);
    autoGainAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (proc.apvts, pid::autogain, autoGainButton);
    content.addAndMakeVisible (autoGainButton);
    autoGainValue.setJustificationType (juce::Justification::centred);
    autoGainValue.setFont (pxFont (kTextPx));
    autoGainValue.setBorderSize ({ 1, 2, 1, 2 });
    content.addAndMakeVisible (autoGainValue);
    autoGainCaption.setJustificationType (juce::Justification::centred);
    autoGainCaption.setFont (pxFont (kCaptionPx));
    autoGainCaption.setBorderSize ({ 0, 0, 0, 0 });
    autoGainCaption.setText (ko (u8"줄어든 만큼\n자동으로 올리기"), juce::dontSendNotification);
    content.addChildComponent (autoGainCaption);
    knobs[0]->setCaption (ko (u8"얼마나 깎을지"));
    knobs[1]->setCaption (ko (u8"얼마나 예민하게 잡을지"));
    knobs[7]->setCaption (ko (u8"원음과 섞기"));
    knobs[8]->setCaption (ko (u8"나가는 크기"));

    content.addAndMakeVisible (spectrum);
    content.addAndMakeVisible (meters);

    listenMark.onClick = [this]
    {
        auto* p = proc.apvts.getParameter (listenButton.getToggleState() && scButton.getToggleState() ? pid::sclisten : pid::delta);
        p->beginChangeGesture();
        p->setValueNotifyingHost (0.0f);
        p->endChangeGesture();
    };
    listenMark.getProperties().set ("bold", true);   // (the look-and-feel reads it)
    content.addChildComponent (listenMark);

    // bottom bar
    stereoLabel.setText ("Stereo", juce::dontSendNotification);
    content.addAndMakeVisible (stereoLabel);
    stereoBox.addItemList ({ "L/R", "Mid/Side" }, 1);
    content.addAndMakeVisible (stereoBox);
    stereoAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (proc.apvts, pid::stmode, stereoBox);

    // which channel is cut: both, or only the first (L / Mid) or the second (R / Side)
    targetLabel.setText ("Process", juce::dontSendNotification);
    content.addAndMakeVisible (targetLabel);
    targetBox.addItemList ({ "Both", "Left", "Right" }, 1);
    content.addAndMakeVisible (targetBox);
    targetAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (proc.apvts, pid::target, targetBox);

    linkLabel.setText ("Link", juce::dontSendNotification);
    content.addAndMakeVisible (linkLabel);
    linkSlider.setSliderStyle (juce::Slider::LinearHorizontal);
    linkSlider.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
    content.addAndMakeVisible (linkSlider);
    linkAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (proc.apvts, pid::link, linkSlider);
    linkSlider.setDoubleClickReturnValue (true, 100.0);
    content.addAndMakeVisible (linkValue);
    linkSlider.onValueChange = [this] { linkValue.setText (juce::String (juce::roundToInt (linkSlider.getValue())) + " %", juce::dontSendNotification); };
    linkSlider.onValueChange();

    // sidechain: detect on the external input / listen to it
    scButton.setClickingTogglesState (true);
    listenButton.setClickingTogglesState (true);
    scAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (proc.apvts, pid::sidechain, scButton);
    listenAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (proc.apvts, pid::sclisten, listenButton);
    content.addAndMakeVisible (scButton);
    content.addAndMakeVisible (listenButton);

    latencyLabel.setJustificationType (juce::Justification::centredRight);
    content.addAndMakeVisible (latencyLabel);
    for (auto* l : { &stereoLabel, &targetLabel, &linkLabel, &linkValue, &latencyLabel })
    {
        l->setFont (pxFont (kTextPx));
        l->setBorderSize ({ 0, 0, 0, 0 });
    }

    // hint bar: what the mouse is over
    hintLabel.setFont (pxFont (kHintPx));
    versionLabel.setText (juce::String (JucePlugin_Name) + " " + JucePlugin_VersionString, juce::dontSendNotification);
    versionLabel.setFont (pxFont (kTextPx));
    versionLabel.setJustificationType (juce::Justification::centredRight);
    for (auto* l : { &hintLabel, &versionLabel })
    {
        l->setBorderSize ({ 0, 0, 0, 0 });
        content.addAndMakeVisible (*l);
    }
    setHints();
    refreshChannelControls();

    applyThemeColours();
    theme->addChangeListener (this);

    addMouseListener (this, true);   // begin a new undo transaction on every click

    setResizable (true, true);
    applyView (theme->getView());
    applyScale (theme->getScale());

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
    if (theme->getScale() != chosenScale)
        applyScale (theme->getScale());
    applyView (theme->getView());
}

// Shows the other set of controls in the same window. Nothing else changes: no parameter, no undo step, nothing in the session.
void TamerAudioProcessorEditor::applyView (ViewId v)
{
    viewWaits = v != view && (proc.getNumOpenGestures() > 0 || spectrum.isDragging());
    if (viewWaits || (v == view && simpleButton.getToggleState() != fullButton.getToggleState()))
        return;

    for (auto& k : knobs)
        k->finishTyping();
    for (auto* b : { &presetBox, &stereoBox, &targetBox })
        b->hidePopup();

    view = v;
    const bool simple = view == ViewId::Simple;
    simpleButton.setToggleState (simple, juce::dontSendNotification);
    fullButton.setToggleState (! simple, juce::dontSendNotification);
    for (auto* c : std::initializer_list<juce::Component*> { &saveButton, &aButton, &bButton, &copyButton, &stereoLabel, &stereoBox,
                                                             &targetLabel, &targetBox, &linkLabel, &linkSlider, &linkValue,
                                                             &scButton, &listenButton, &latencyLabel })
        c->setVisible (! simple);
    for (size_t i = 0; i < knobs.size(); ++i)
    {
        const bool inSimple = i < 2 || i > 6;   // Depth, Sensitivity, Mix, Output
        knobs[i]->setVisible (! simple || inSimple);
        knobs[i]->setLarge (simple);
    }
    autoGainValue.setFont (simple ? pxFont (kLargeValuePx, true) : pxFont (kTextPx));
    autoGainCaption.setVisible (simple);
    spectrum.setSimple (simple);
    meters.setHeaderHeight (spectrum.headerHeight() + 4);
    layoutContent();
    content.repaint();
}

juce::StringArray TamerAudioProcessorEditor::hiddenSettings() const
{
    juce::StringArray list;
    // the texts are compared, not the numbers: what reads like the default is the default
    auto text = [this] (const juce::String& id) { return proc.apvts.getParameter (id)->getCurrentValueAsText(); };
    auto changed = [this, &text] (const juce::String& id)
    {
        const auto* p = proc.apvts.getParameter (id);
        return text (id) != p->getText (p->getDefaultValue(), 0);
    };
    auto on = [this] (const juce::String& id) { return proc.apvts.getRawParameterValue (id)->load() > 0.5f; };

    for (auto* id : { &pid::q, &pid::attack, &pid::release, &pid::thresh, &pid::slope })
        if (changed (*id))
            list.add (proc.apvts.getParameter (*id)->getName (32) + " " + text (*id));

    int sensNodes = 0;
    for (int i = 0; i < kNumSensNodes; ++i)
        if (on (pid::sensNode (i, "on")) && std::abs (proc.apvts.getRawParameterValue (pid::sensNode (i, "amt"))->load()) >= 0.5f)
            ++sensNodes;
    if (sensNodes > 0)
        list.add (ko (u8"Sensitivity 곡선 (노드 ") + juce::String (sensNodes) + ko (u8"개)"));

    if (proc.getTotalNumOutputChannels() > 1)   // they do nothing on a mono track
    {
        const bool ms = on (pid::stmode);
        if (ms)
            list.add ("Stereo Mid/Side");
        const int target = juce::roundToInt (proc.apvts.getRawParameterValue (pid::target)->load());
        if (target != 0)
            list.add (juce::String ("Process ") + (target == 1 ? (ms ? "Mid" : "Left") : (ms ? "Side" : "Right")));
        if (changed (pid::link))
            list.add ("Link " + text (pid::link));
    }
    if (on (pid::sidechain))
    {
        list.add (ko (u8"SC 켜짐"));
        if (on (pid::sclisten))
            list.add (ko (u8"SC Listen 켜짐"));
    }
    return list;
}

// "Full (3)" in the Simple view: three settings one does not see there; the hint names them.
void TamerAudioProcessorEditor::refreshSwitch()
{
    const auto list = view == ViewId::Simple ? hiddenSettings() : juce::StringArray();
    fullButton.setColour (juce::TextButton::textColourOffId, list.isEmpty() ? pal().text : pal().accentText);
    if (list == hiddenShown && fullButton.getProperties().contains ("hint"))
        return;
    hiddenShown = list;
    fullButton.setButtonText (list.isEmpty() ? juce::String ("Full") : "Full (" + juce::String (list.size()) + ")");

    juce::String hint = ko (u8"Full — 모든 컨트롤 보기 (소리는 바뀌지 않습니다)");
    if (! list.isEmpty())
    {
        const auto head = ko (u8"Full에서 바꾼 설정 ") + juce::String (list.size()) + ko (u8"개: ");
        // as many of them as the bar has room for
        for (int shown = list.size(); shown > 0; --shown)
        {
            hint = head + list.joinIntoString (", ", 0, shown);
            if (shown < list.size())
                hint << ko (u8" 외 ") << (list.size() - shown) << ko (u8"개");
            if (textWidth (hintLabel.getFont(), hint) <= hintLabel.getWidth())
                break;
        }
    }
    setHint (fullButton, hint);
}

// What one hears is not the result: said in the Simple view in a place of its own, and a click ends it. (Bypass goes before
// all of it, and says so itself.)
void TamerAudioProcessorEditor::refreshListenMark()
{
    const bool sc = scButton.getToggleState() && listenButton.getToggleState();
    const bool shown = view == ViewId::Simple && ! bypassButton.getToggleState() && (sc || deltaButton.getToggleState());
    if (shown)
    {
        const auto text = ko (sc ? u8"LISTEN: 사이드체인 — 누르면 끕니다" : u8"LISTEN: DELTA — 누르면 끕니다");
        if (text != listenMark.getButtonText())
        {
            listenMark.setButtonText (text);
            listenMark.setSize (textWidth (pxFont (kMarkPx, true), text) + 30, 30);
            setHint (listenMark, ko (sc ? u8"사이드체인으로 들어온 소리를 듣는 중입니다. 누르면 이 트랙의 소리로 돌아갑니다"
                                        : u8"깎아 낸 소리만 듣는 중입니다. 누르면 원래대로 돌아갑니다"));
        }
        listenMark.setTopRightPosition (spectrum.getX() + spectrum.plotRight(), spectrum.getY() + 7);
        spectrum.setHeaderRoom (listenMark.getWidth() + 16);
    }
    else
    {
        spectrum.setHeaderRoom (0);
    }
    listenMark.setVisible (shown);
}

// The window grows or shrinks with the scale; what the session stores is its size at 100 %. It never comes up larger than
// the screen has room for: first its size gives way, then the scale. What was chosen stays, for a larger screen.
void TamerAudioProcessorEditor::applyScale (float s)
{
    const juce::ScopedValueSetter<bool> sizing (settingSize, true);
    chosenScale = s;
    scale = juce::jlimit (0.75f, 2.0f, s);
    int w = juce::jlimit (kMinW, kMaxW, proc.uiWidth), h = juce::jlimit (kMinH, kMaxH, proc.uiHeight);
    auto scaled = [this] (int v) { return juce::roundToInt ((float) v * scale); };
    fittedSize = {};
    const auto screen = screenArea (*this);
    const int roomW = screen.getWidth(), roomH = screen.getHeight() - kHostTitleH;
    if (roomW > 0 && roomH > 0 && (scaled (w) > roomW || scaled (h) > roomH))
    {
        const float most = juce::jmin ((float) roomW / (float) kMinW, (float) roomH / (float) kMinH);
        if (most < scale)
            scale = juce::jmax (0.5f, std::floor (most * 100.0f) / 100.0f);
        w = juce::jlimit (kMinW, w, (int) ((float) roomW / scale));
        h = juce::jlimit (kMinH, h, (int) ((float) roomH / scale));
        fittedSize = { scaled (w), scaled (h) };
    }
    else
    {
        proc.uiWidth = w;
        proc.uiHeight = h;
    }
    setResizeLimits (scaled (kMinW), scaled (kMinH), scaled (kMaxW), scaled (kMaxH));
    content.setTransform (juce::AffineTransform::scale (scale));
    setSize (scaled (w), scaled (h));
    resized();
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
    autoGainCaption.setColour (juce::Label::textColourId, p.textDim);
    listenMark.setColour (juce::TextButton::buttonColourId, p.listenOn);
    listenMark.setColour (juce::TextButton::textColourOffId, p.listenOnText);
    bypassButton.setColour (juce::TextButton::buttonOnColourId, p.bypassOn);
    bypassButton.setColour (juce::TextButton::textColourOnId, p.bypassOnText);
    for (auto* l : { &latencyLabel, &versionLabel })
        l->setColour (juce::Label::textColourId, p.textDim);
    const int slot = proc.getActiveSlot();
    aButton.setColour (juce::TextButton::buttonColourId, slot == 0 ? p.buttonOn : p.field);
    bButton.setColour (juce::TextButton::buttonColourId, slot == 1 ? p.buttonOn : p.field);
}

static constexpr int kScalePercent[] = { 75, 100, 125, 150, 200 };

juce::PopupMenu TamerAudioProcessorEditor::createSettingsMenu() const
{
    const auto cur = currentTheme();
    juce::PopupMenu m;
    m.addSectionHeader ("Theme");
    m.addItem (1, "Sakura", true, cur == ThemeId::Sakura);
    m.addItem (2, "Dark", true, cur == ThemeId::Dark);
    m.addSectionHeader (ko (u8"화면 배율 (UI Scale)"));
    for (int i = 0; i < (int) std::size (kScalePercent); ++i)
        m.addItem (10 + i, juce::String (kScalePercent[i]) + " %", true, juce::roundToInt (chosenScale * 100.0f) == kScalePercent[i]);
    if (scale < chosenScale)
        m.addItem (98, ko (u8"화면에 맞춰 ") + juce::String (juce::roundToInt (scale * 100.0f)) + ko (u8" %로 표시 중"), false, false);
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
    else if (result >= 10 && result < 10 + (int) std::size (kScalePercent))
        theme->setScale ((float) kScalePercent[result - 10] / 100.0f);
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

// The Process box names its channels after the stereo mode. On a mono track there is nothing to choose: Stereo, Process and
// Link are switched off, and say why.
void TamerAudioProcessorEditor::refreshChannelControls()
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
    const int channels = juce::jmin (2, proc.getTotalNumOutputChannels());
    if (channels == channelsShown)
        return;
    channelsShown = channels;
    const bool stereo = channels > 1;
    auto show = [stereo] (std::initializer_list<juce::Component*> parts, const char* inStereo, const char* inMono)
    {
        for (auto* c : parts)
        {
            c->setEnabled (stereo);
            setHint (*c, ko (stereo ? inStereo : inMono));
        }
    };
    show ({ &stereoLabel, &stereoBox }, u8"Stereo — 채널을 좌우 (L/R)로 다룰지, 가운데와 양옆 (Mid/Side)으로 다룰지",
          u8"Stereo — 모노 트랙이라 나눌 채널이 없어서 꺼져 있습니다");
    show ({ &targetLabel, &targetBox }, u8"Process — 스테레오 트랙에서 깎을 채널. Both = 둘 다, 나머지 = 그 채널만",
          u8"Process — 모노 트랙이라 고를 채널이 없어서 꺼져 있습니다");
    show ({ &linkLabel, &linkSlider, &linkValue }, u8"Link — 두 채널을 얼마나 똑같이 깎을지. 100 %면 좌우 이미지가 그대로입니다 (더블클릭 = 100 %)",
          u8"Link — 모노 트랙이라 맞출 채널이 없어서 꺼져 있습니다");
}

void TamerAudioProcessorEditor::refreshUndoButtons()
{
    undoButton.setEnabled (proc.undoManager.canUndo());
    redoButton.setEnabled (proc.undoManager.canRedo());
}

void TamerAudioProcessorEditor::setHints()
{
    setHint (presetBox, ko (u8"프리셋 — 위쪽은 기본 제공, 구분선 아래는 내가 저장한 것   * = 불러온 뒤에 값을 바꿈"));
    setHint (prevButton, ko (u8"이전 프리셋"));
    setHint (nextButton, ko (u8"다음 프리셋"));
    setHint (saveButton, ko (u8"Save — 지금 설정을 내 프리셋으로 저장"));
    setHint (undoButton, ko (u8"Undo — 마지막으로 바꾼 것 되돌리기"));
    setHint (redoButton, ko (u8"Redo — 되돌린 것 다시 적용"));
    setHint (aButton, ko (u8"A — 비교용 설정 A. A와 B에 서로 다른 설정을 두고 오가며 들어 봅니다"));
    setHint (bButton, ko (u8"B — 비교용 설정 B. A와 B에 서로 다른 설정을 두고 오가며 들어 봅니다"));
    setHint (copyButton, ko (u8"Copy — 지금 설정을 프리셋 이름까지 A/B의 다른 쪽에 복사 (Undo로 되돌리기)"));
    setHint (deltaButton, ko (u8"Delta — 깎아 낸 소리만 듣기. 확인한 뒤에 꼭 끄세요"));
    setHint (bypassButton, ko (u8"Bypass — 처리하지 않은 원음 듣기 (켜고 꺼도 타이밍은 밀리지 않습니다)"));
    setHint (simpleButton, ko (u8"Simple — 자주 쓰는 것만 크게 보기 (소리는 바뀌지 않습니다)"));
    setHint (gearButton, ko (u8"설정 — 테마 (Sakura / Dark), 화면 배율"));
    setHint (versionLabel, ko (u8"지금 설치된 버전"));

    // the default is told with the knob's own text, so the two cannot differ
    const char* const knobHints[] = {
        u8"Depth — 튀는 소리를 최대 몇 dB까지 깎을지 정합니다",
        u8"Sensitivity — 얼마나 작게 튀는 소리까지 잡을지. 높일수록 많이 잡습니다",
        u8"Q — 높이면 좁은 소리만 좁게, 낮추면 넓게 다듬습니다",
        u8"Attack — 소리가 튈 때 얼마나 빨리 깎기 시작할지",
        u8"Release — 튀는 소리가 지나간 뒤 얼마나 빨리 놓을지",
        u8"Threshold — 이보다 작은 소리는 건드리지 않습니다 (그래프의 가로선)",
        u8"Slope — Threshold 선의 기울기 (1 kHz 기준). 스펙트럼도 같이 기울어집니다",
        u8"Mix — 원음과 처리한 소리의 비율. 0 %면 원음 그대로입니다",
        u8"Output — 플러그인에서 나가는 소리의 크기",
    };
    jassert (std::size (knobHints) == knobs.size());
    for (size_t i = 0; i < knobs.size(); ++i)
        setHint (*knobs[i], ko (knobHints[i]) + ko (u8" (더블클릭 = ") + knobs[i]->getDefaultText() + ")");

    const auto autoGain = ko (u8"Auto Gain — 깎여서 줄어든 만큼 자동으로 올려 원음과 비슷한 크기로 맞춥니다");
    setHint (autoGainButton, autoGain);
    setHint (autoGainCaption, autoGain);
    setHint (autoGainValue, ko (u8"Auto Gain이 지금 올리는 양 (꺼져 있을 때는 켜면 올라갈 양)"));
    setHint (meters, ko (u8"IN / OUT — 들어오고 나가는 소리의 최근 1.5초 피크 (dBFS). 0 dBFS에 닿으면 숫자 칸이 빨개집니다"));

    setHint (scButton, ko (u8"SC — 어디를 깎을지를 사이드체인으로 들어온 소리로 정합니다 (깎이는 것은 이 트랙)"));
    setHint (listenButton, ko (u8"Listen — 사이드체인으로 들어온 소리 듣기 (SC가 켜져 있을 때만)"));
    setHint (latencyLabel, ko (u8"이 플러그인이 만드는 지연. DAW가 자동으로 맞춥니다"));

    setHint (spectrum.testCurveButton (SpectrumView::Curve::Amount), ko (u8"Amount — 주파수마다 얼마나 깎을지 정하는 곡선 (100 % = Depth만큼)"));
    setHint (spectrum.testCurveButton (SpectrumView::Curve::Sens), ko (u8"Sensitivity — 주파수마다 얼마나 예민하게 잡을지 정하는 곡선 (Sensitivity 노브에 더해짐)"));
}

juce::String TamerAudioProcessorEditor::hintFor (juce::Component* c) const
{
    for (auto* x = c; x != nullptr && x != &content; x = x->getParentComponent())
    {
        if (x == &spectrum)
        {
            const auto h = spectrum.getHint();
            return h.isNotEmpty() ? h : idleHint;
        }
        if (const auto* h = x->getProperties().getVarPointer ("hint"))
            return h->toString();
    }
    return idleHint;
}

// Shown whole: the longest of these that fits, never squeezed or cut.
juce::String TamerAudioProcessorEditor::idleHintThatFits() const
{
    if (view == ViewId::Simple)
        return ko (u8"귀에 거슬리게 튀는 소리(치찰음, 울림)를 찾아, 튀는 순간에 그 주파수만 깎습니다");

    // the key is called Option on a Mac keyboard
   #if JUCE_MAC
    const juce::String listen = "Option" + ko (u8"+누름: 대역 듣기");
   #else
    const juce::String listen = "Alt" + ko (u8"+누름: 대역 듣기");
   #endif
    const juce::String variants[] = {
        ko (u8"더블클릭: 노드 추가/삭제   드래그: 이동   휠: 폭   우클릭: 종류   Threshold 선: 끌기   ") + listen,
        ko (u8"더블클릭: 노드 추가/삭제   휠: 폭   우클릭: 종류   ") + listen,
        ko (u8"더블클릭: 노드   휠: 폭   ") + listen,
        listen,
    };
    for (auto& t : variants)
        if (textWidth (hintLabel.getFont(), t) <= hintLabel.getWidth())
            return t;
    return {};
}

void TamerAudioProcessorEditor::refreshHint()
{
    auto* under = testHintTarget != nullptr ? testHintTarget.getComponent()
                                            : juce::Desktop::getInstance().getMainMouseSource().getComponentUnderMouse();
    hintLabel.setText (hintFor (under != nullptr && content.isParentOf (under) ? under : nullptr), juce::dontSendNotification);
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
        [safe] (const juce::String& name) -> juce::String
        {
            if (safe == nullptr)
                return {};
            auto why = PresetManager::SaveError::None;
            if (! safe->proc.presets.saveUser (name, &why))
                return why == PresetManager::SaveError::NoName ? ko (u8"이름을 입력하세요 (? * / : 등은 이름에서 빠짐)")
                                                               : ko (u8"저장하지 못함: 프리셋 폴더에 쓸 수 없음");
            safe->refreshPresetBox();
            juce::MessageManager::callAsync ([safe] { if (safe != nullptr) safe->closeSaveOverlay(); });
            return {};
        },
        [safe]
        {
            juce::MessageManager::callAsync ([safe] { if (safe != nullptr) safe->closeSaveOverlay(); });
        },
        [safe] (const juce::String& name) { return safe != nullptr && safe->proc.presets.userPresetExists (name); });
    content.addAndMakeVisible (*saveOverlay);
    saveOverlay->setBounds (content.getLocalBounds());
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

    refreshUndoButtons();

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
        if (! meters.isBetweenBursts())              // (in between nothing new is known)
            scSilent = now - lastScSignalMs > 600.0;
        auto st = SpectrumView::ScStatus::Off;
        if (scOn)
        {
            // before the first block of audio only the bus itself says whether the host has connected something
            if (proc.scBlocks.load() == 0 ? ! proc.sidechainBusOn() : proc.scChannels.load() == 0)
                st = SpectrumView::ScStatus::NotConnected;
            else if (scSilent)
                st = SpectrumView::ScStatus::Silent;
            else
                st = listenButton.getToggleState() ? SpectrumView::ScStatus::Listening : SpectrumView::ScStatus::Active;
        }
        spectrum.setSidechainStatus (st);
    }

    if (proc.presets.getCurrentIndex() != lastPresetIndex || proc.presets.getCurrentName() != lastPresetName
        || proc.presets.isModified() != lastPresetModified)
        refreshPresetBox();
    refreshChannelControls();
    if (viewWaits)
        applyView (theme->getView());
    refreshSwitch();
    refreshListenMark();

    const int lat = proc.getLatencySamples();
    const double sr = proc.getSampleRate();
    latencyLabel.setText ("Latency " + juce::String (lat) + " smp"
                              + (sr > 0.0 ? " (" + juce::String (1000.0 * lat / sr, 1) + " ms)" : juce::String()),
                          juce::dontSendNotification);
    refreshHint();
}

void TamerAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.fillAll (pal().bg);
}

void TamerAudioProcessorEditor::paintContent (juce::Graphics& g)
{
    const auto& p = pal();
    const auto area = content.getLocalBounds();
    const float w = (float) area.getWidth();
    g.fillAll (p.bg);

    auto top = area.withHeight (kHeaderH);
    g.setColour (p.bar);
    g.fillRect (top);
    g.setColour (p.line);
    g.drawHorizontalLine (top.getBottom() - 1, 0.0f, w);

    if (showTitle)
    {
        g.setFont (titleFont());
        g.setColour (p.title);
        g.drawText ("TAMER", titleArea, juce::Justification::centred, false);
    }

    const bool full = view == ViewId::Full;
    auto bottom = area.withTop (area.getBottom() - kHintH - (full ? kBarH : 0));
    g.setColour (p.bar);
    g.fillRect (bottom);
    g.setColour (p.line);
    g.drawHorizontalLine (bottom.getY(), 0.0f, w);
    if (! full)
        return;
    g.drawHorizontalLine (area.getBottom() - kHintH, 0.0f, w);

    g.setColour (p.line);
    for (auto& s : groupSeparators)
        if (! s.isEmpty())
            g.fillRect (s);
}

void TamerAudioProcessorEditor::resized()
{
    const int w = juce::roundToInt ((float) getWidth() / scale), h = juce::roundToInt ((float) getHeight() / scale);
    // (a host that rounds may give back a pixel more or less than it was asked for)
    const bool fitted = std::abs (getWidth() - fittedSize.x) <= 2 && std::abs (getHeight() - fittedSize.y) <= 2;
    if (! fitted && ! settingSize)
    {
        proc.uiWidth = w;
        proc.uiHeight = h;
    }
    content.setBounds (0, 0, w, h);   // (lays itself out: layoutContent)
}

// Every button is as wide as its text in the system's font; what is left goes to the preset box and the title.
void TamerAudioProcessorEditor::layoutHeader (juce::Rectangle<int> top)
{
    const auto font = pxFont (kTextPx);
    const bool narrow = content.getWidth() < 1000;
    const int pad = narrow ? 7 : 11, gap = narrow ? 8 : 14, arrow = narrow ? 24 : 27;
    auto wide = [&font, pad] (const juce::Button& b) { return textWidth (font, b.getButtonText()) + 2 * pad; };

    // the switch has the same place in both views, and room for "Full (12)"
    const bool full = view == ViewId::Full;
    gearButton.setBounds (top.removeFromRight (30));
    top.removeFromRight (6);
    fullButton.setBounds (top.removeFromRight (textWidth (font, "Full (12)") + 14));
    simpleButton.setBounds (top.removeFromRight (narrow ? wide (simpleButton) : fullButton.getWidth()));
    top.removeFromRight (gap);
    bypassButton.setBounds (top.removeFromRight (wide (bypassButton)));
    top.removeFromRight (4);
    deltaButton.setBounds (top.removeFromRight (wide (deltaButton)));

    int fixed = 4 + arrow + 2 + arrow + gap + wide (undoButton) + 4 + wide (redoButton);
    if (full)
        fixed += 4 + wide (saveButton) + gap + arrow + 2 + arrow + 4 + wide (copyButton);
    const int title = textWidth (titleFont(), "TAMER") + 2 * gap;
    presetBox.setBounds (top.removeFromLeft (juce::jlimit (150, 240, top.getWidth() - fixed - title)));
    top.removeFromLeft (4);
    prevButton.setBounds (top.removeFromLeft (arrow));
    top.removeFromLeft (2);
    nextButton.setBounds (top.removeFromLeft (arrow));
    if (full)
    {
        top.removeFromLeft (4);
        saveButton.setBounds (top.removeFromLeft (wide (saveButton)));
    }
    top.removeFromLeft (gap);
    undoButton.setBounds (top.removeFromLeft (wide (undoButton)));
    top.removeFromLeft (4);
    redoButton.setBounds (top.removeFromLeft (wide (redoButton)));
    if (full)
    {
        top.removeFromLeft (gap);
        aButton.setBounds (top.removeFromLeft (arrow));
        top.removeFromLeft (2);
        bButton.setBounds (top.removeFromLeft (arrow));
        top.removeFromLeft (4);
        copyButton.setBounds (top.removeFromLeft (wide (copyButton)));
    }
    titleArea = { top.getX(), 0, juce::jmax (0, top.getWidth()), kHeaderH };
    showTitle = title <= titleArea.getWidth();
}

void TamerAudioProcessorEditor::layoutContent()
{
    auto r = content.getLocalBounds();
    layoutHeader (r.removeFromTop (kHeaderH).reduced (8, 6));

    // hint bar (the window's corner grip is at its right end)
    auto hint = r.removeFromBottom (kHintH).withTrimmedLeft (12).withTrimmedRight (22);
    versionLabel.setBounds (hint.removeFromRight (textWidth (versionLabel.getFont(), versionLabel.getText()) + 2));
    hint.removeFromRight (12);
    hintLabel.setBounds (hint);
    idleHint = idleHintThatFits();
    hiddenShown.clear();   // (the hint of "Full (3)" lists as many as there is room for)
    fullButton.getProperties().remove ("hint");
    refreshSwitch();

    if (view == ViewId::Full)
        layoutFull (r);
    else
        layoutSimple (r);

    if (saveOverlay != nullptr)
        saveOverlay->setBounds (content.getLocalBounds());
}

// Five columns of the same width: value, knob, name, a few words; at the right end Auto Gain with its button instead of a knob.
void TamerAudioProcessorEditor::layoutSimple (juce::Rectangle<int> r)
{
    const int rowH = juce::jlimit (196, 224, juce::roundToInt ((float) content.getHeight() * 0.318f));
    auto row = r.removeFromTop (rowH).withTrimmedTop (12);
    const int colW = juce::jmin (236, (row.getWidth() - 24) / 5);
    auto cols = row.withSizeKeepingCentre (5 * colW, row.getHeight());
    for (const int i : { 0, 1, 7, 8 })
        knobs[(size_t) i]->setBounds (cols.removeFromLeft (colW));

    auto col = cols.removeFromLeft (colW);
    autoGainValue.setBounds (col.removeFromTop (34).withSizeKeepingCentre (juce::jmin (134, colW - 12), 34));
    autoGainCaption.setBounds (col.removeFromBottom (24 + 28));   // two lines, where the other columns have name and words
    autoGainButton.setBounds (col.withTrimmedTop (6).withTrimmedBottom (1).withSizeKeepingCentre (juce::jmin (134, colW - 12), 46));

    layoutDisplay (r.withTrimmedTop (4));
}

void TamerAudioProcessorEditor::layoutFull (juce::Rectangle<int> r)
{
    // bottom bar
    auto bottom = r.removeFromBottom (kBarH).reduced (12, 5);
    const bool narrow = content.getWidth() < 1000;
    const int space = narrow ? 10 : 22;
    const auto font = pxFont (kTextPx);
    auto label = [&bottom] (juce::Label& l) { l.setBounds (bottom.removeFromLeft (textWidth (l.getFont(), l.getText()) + 8)); };
    auto box = [&bottom, &font] (juce::ComboBox& b, const char* widest) { b.setBounds (bottom.removeFromLeft (textWidth (font, widest) + 38)); };
    label (stereoLabel);
    box (stereoBox, "Mid/Side");
    bottom.removeFromLeft (space);
    label (targetLabel);
    box (targetBox, "Right");
    bottom.removeFromLeft (space);
    label (linkLabel);
    linkSlider.setBounds (bottom.removeFromLeft (narrow ? 84 : 130));
    bottom.removeFromLeft (6);
    linkValue.setBounds (bottom.removeFromLeft (textWidth (font, "100 %") + 4));
    bottom.removeFromLeft (space);
    for (auto* b : { &scButton, &listenButton })
    {
        b->setBounds (bottom.removeFromLeft (textWidth (font, b->getButtonText()) + 22));
        bottom.removeFromLeft (4);
    }
    latencyLabel.setBounds (bottom);

    // knob row: [Depth Sens Q Attack Release] | [Threshold Slope] | [Mix Output]
    knobRow = r.removeFromTop (kKnobRowH).reduced (10, 0).withTrimmedTop (7);
    const int n = (int) knobs.size();
    const int gap = 18;
    const int kw = juce::jmin (110, (knobRow.getWidth() - 2 * gap) / (n + 1));
    auto kr = knobRow.withSizeKeepingCentre ((n + 1) * kw + 2 * gap, knobRow.getHeight());
    for (int i = 0; i < n; ++i)
    {
        if (i == 5 || i == 7)
        {
            auto sep = kr.removeFromLeft (gap);
            groupSeparators[i == 5 ? 0 : 1] = sep.withSizeKeepingCentre (1, sep.getHeight() - 36);
        }
        knobs[(size_t) i]->setBounds (kr.removeFromLeft (kw));
    }
    {
        // Auto Gain column next to Output: readout box on top (like the knob value boxes), toggle below
        auto col = kr.removeFromLeft (kw);
        autoGainValue.setBounds (col.removeFromTop (24).reduced (4, 0));
        autoGainButton.setBounds (col.withSizeKeepingCentre (juce::jmin (kw, textWidth (font, autoGainButton.getButtonText()) + 24), 30)
                                      .translated (0, -10));
    }

    layoutDisplay (r);
}

void TamerAudioProcessorEditor::layoutDisplay (juce::Rectangle<int> r)
{
    r = r.withTrimmedLeft (8).withTrimmedRight (10).withTrimmedBottom (4);
    meters.setBounds (r.removeFromRight (2 * textWidth (pxFont (kTextPx), "-60.0") + 22));
    r.removeFromRight (4);
    spectrum.setBounds (r);
    refreshListenMark();   // it stands on the display's upper line
}
