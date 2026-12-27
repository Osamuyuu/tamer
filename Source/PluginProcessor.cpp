#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <cmath>
#include <cstring>
#include <utility>

using namespace tamer;

//==============================================================================
// Undo steps. A step holds parameter values, so undoing it does not depend on when the value tree was
// last synchronised.
class TamerAudioProcessor::ParamAction : public juce::UndoableAction
{
public:
    ParamAction (TamerAudioProcessor& p, int index, float beforeValue, float afterValue)
        : proc (p), paramIndex (index), before (beforeValue), after (afterValue) {}

    bool perform() override
    {
        if (done)
            set (after);
        done = true;   // the first call records a change that has already been made
        return true;
    }
    bool undo() override { set (before); return true; }

private:
    void set (float v)
    {
        if (auto* p = proc.getParameters()[paramIndex])
            p->setValueNotifyingHost (v);
    }

    TamerAudioProcessor& proc;
    const int paramIndex;
    const float before, after;
    bool done = false;
};

// A preset load: the name in the preset box, in one step with the parameters the load changed.
class TamerAudioProcessor::PresetAction : public juce::UndoableAction
{
public:
    PresetAction (TamerAudioProcessor& p, PresetManager::Current presetBefore, PresetManager::Current presetAfter)
        : proc (p), before (std::move (presetBefore)), after (std::move (presetAfter)) {}

    bool perform() override
    {
        if (done)
            set (after);
        done = true;   // the first call records a load that has already been made
        return true;
    }
    bool undo() override { set (before); return true; }

private:
    void set (const PresetManager::Current& c)
    {
        proc.presets.setCurrent (c);
        proc.savedStateChanged();
    }

    TamerAudioProcessor& proc;
    const PresetManager::Current before, after;
    bool done = false;
};

class TamerAudioProcessor::SlotAction : public juce::UndoableAction
{
public:
    SlotAction (TamerAudioProcessor& p, int fromSlot, int toSlot) : proc (p), from (fromSlot), to (toSlot) {}
    bool perform() override { proc.switchSlot (to); return true; }
    bool undo() override    { proc.switchSlot (from); return true; }

private:
    TamerAudioProcessor& proc;
    const int from, to;
};

class TamerAudioProcessor::CopyAction : public juce::UndoableAction
{
public:
    explicit CopyAction (TamerAudioProcessor& p) : proc (p), slot (1 - p.abActive) {}
    bool perform() override
    {
        {
            const juce::ScopedLock sl (proc.abLock);
            previous = proc.abSlot[slot];
            previousPreset = proc.abPreset[slot];
            proc.abSlot[slot] = proc.apvts.copyState();
            proc.abPreset[slot] = proc.presets.getCurrent();
        }
        proc.savedStateChanged();
        return true;
    }
    bool undo() override
    {
        {
            const juce::ScopedLock sl (proc.abLock);
            proc.abSlot[slot] = previous;
            proc.abPreset[slot] = previousPreset;
        }
        proc.savedStateChanged();
        return true;
    }

private:
    TamerAudioProcessor& proc;
    const int slot;
    juce::ValueTree previous;
    PresetManager::Current previousPreset;
};

//==============================================================================

TamerAudioProcessor::TamerAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput ("Input", juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)
                          .withInput ("Sidechain", juce::AudioChannelSet::stereo(), false)),
      apvts (*this, nullptr, "TAMER", createParameterLayout()),
      presets (apvts)
{
    gestureDepth.assign ((size_t) getParameters().size(), 0);
    gestureStart.assign ((size_t) getParameters().size(), 0.0f);
    bypassIndex = apvts.getParameter (pid::bypass)->getParameterIndex();
    addListener (this);
    // loading a preset sets many parameters and the name in the preset box: one undo step
    presets.onBeginLoad = [this] { beginUndoStep(); ++undoBatch; presetBeforeLoad = presets.getCurrent(); };
    presets.onEndLoad = [this]
    {
        --undoBatch;
        const auto loaded = presets.getCurrent();
        if (! (loaded == presetBeforeLoad))
            undoManager.perform (new PresetAction (*this, presetBeforeLoad, loaded));
    };
    presets.onCurrentChanged = [this] { savedStateChanged(); };

    rawDepth   = apvts.getRawParameterValue (pid::depth);
    rawSens    = apvts.getRawParameterValue (pid::sens);
    rawQ       = apvts.getRawParameterValue (pid::q);
    rawAttack  = apvts.getRawParameterValue (pid::attack);
    rawRelease = apvts.getRawParameterValue (pid::release);
    rawThresh  = apvts.getRawParameterValue (pid::thresh);
    rawSlope   = apvts.getRawParameterValue (pid::slope);
    rawMix     = apvts.getRawParameterValue (pid::mix);
    rawOutput  = apvts.getRawParameterValue (pid::output);
    rawLink    = apvts.getRawParameterValue (pid::link);
    rawDelta   = apvts.getRawParameterValue (pid::delta);
    rawBypass  = apvts.getRawParameterValue (pid::bypass);
    rawStMode  = apvts.getRawParameterValue (pid::stmode);
    rawAutoGain = apvts.getRawParameterValue (pid::autogain);
    rawSidechain = apvts.getRawParameterValue (pid::sidechain);
    rawScListen = apvts.getRawParameterValue (pid::sclisten);
    rawTarget = apvts.getRawParameterValue (pid::target);

    for (int i = 0; i < kNumNodes; ++i)
    {
        rawNodes[i].on    = apvts.getRawParameterValue (pid::node (i, "on"));
        rawNodes[i].type  = apvts.getRawParameterValue (pid::node (i, "type"));
        rawNodes[i].freq  = apvts.getRawParameterValue (pid::node (i, "freq"));
        rawNodes[i].amt   = apvts.getRawParameterValue (pid::node (i, "amt"));
        rawNodes[i].width = apvts.getRawParameterValue (pid::node (i, "width"));
    }
    for (int i = 0; i < kNumSensNodes; ++i)
    {
        rawSensNodes[i].on    = apvts.getRawParameterValue (pid::sensNode (i, "on"));
        rawSensNodes[i].type  = apvts.getRawParameterValue (pid::sensNode (i, "type"));
        rawSensNodes[i].freq  = apvts.getRawParameterValue (pid::sensNode (i, "freq"));
        rawSensNodes[i].amt   = apvts.getRawParameterValue (pid::sensNode (i, "amt"));
        rawSensNodes[i].width = apvts.getRawParameterValue (pid::sensNode (i, "width"));
    }
}

TamerAudioProcessor::~TamerAudioProcessor()
{
    removeListener (this);
}

//==============================================================================
void TamerAudioProcessor::beginUndoStep()
{
    undoManager.beginNewTransaction();
    ++undoSerial;
}

void TamerAudioProcessor::audioProcessorParameterChangeGestureBegin (juce::AudioProcessor*, int index)
{
    if (! juce::MessageManager::existsAndIsCurrentThread() || ! juce::isPositiveAndBelow (index, (int) gestureDepth.size()))
        return;
    if (gestureDepth[(size_t) index]++ > 0)
        return;
    gestureStart[(size_t) index] = getParameters()[index]->getValue();
    if (openGestures++ == 0 && undoBatch == 0 && ! joinUndoStep)
        beginUndoStep();
}

void TamerAudioProcessor::audioProcessorParameterChangeGestureEnd (juce::AudioProcessor*, int index)
{
    if (! juce::MessageManager::existsAndIsCurrentThread() || ! juce::isPositiveAndBelow (index, (int) gestureDepth.size()))
        return;
    if (gestureDepth[(size_t) index] <= 0 || --gestureDepth[(size_t) index] > 0)
        return;
    --openGestures;
    const float before = gestureStart[(size_t) index];
    const float after = getParameters()[index]->getValue();
    if (after != before)
        undoManager.perform (new ParamAction (*this, index, before, after));
}

void TamerAudioProcessor::endOpenGestures()
{
    const auto& ps = getParameters();
    for (int i = 0; i < ps.size(); ++i)
    {
        if (gestureDepth[(size_t) i] > 0)
        {
            gestureDepth[(size_t) i] = 1;   // one begin reached the host, one end closes it
            ps[i]->endChangeGesture();
        }
    }
}

//==============================================================================
EngineParams TamerAudioProcessor::readParams() const noexcept
{
    EngineParams p;
    p.depth    = rawDepth->load();
    p.sens     = rawSens->load();
    p.q        = rawQ->load();
    p.attack   = rawAttack->load();
    p.release  = rawRelease->load();
    p.thresh   = rawThresh->load();
    p.slope    = rawSlope->load();
    p.mix      = rawMix->load();
    p.outputDb = rawOutput->load();
    p.link     = rawLink->load();
    p.delta    = rawDelta->load() > 0.5f;
    p.bypass   = rawBypass->load() > 0.5f;
    p.midSide  = rawStMode->load() > 0.5f;
    p.autoGain = rawAutoGain->load() > 0.5f;
    p.sidechain = rawSidechain->load() > 0.5f;
    p.scListen = rawScListen->load() > 0.5f;
    p.target   = juce::jlimit (0, 2, juce::roundToInt (rawTarget->load()));

    for (int i = 0; i < kNumNodes; ++i)
    {
        p.nodes[i].on    = rawNodes[i].on->load() > 0.5f;
        p.nodes[i].type  = juce::jlimit (0, 2, juce::roundToInt (rawNodes[i].type->load()));
        p.nodes[i].freq  = rawNodes[i].freq->load();
        p.nodes[i].amt   = rawNodes[i].amt->load();
        p.nodes[i].width = rawNodes[i].width->load();
    }
    for (int i = 0; i < kNumSensNodes; ++i)
    {
        p.sensNodes[i].on    = rawSensNodes[i].on->load() > 0.5f;
        p.sensNodes[i].type  = juce::jlimit (0, 2, juce::roundToInt (rawSensNodes[i].type->load()));
        p.sensNodes[i].freq  = rawSensNodes[i].freq->load();
        p.sensNodes[i].amt   = rawSensNodes[i].amt->load();
        p.sensNodes[i].width = rawSensNodes[i].width->load();
    }
    return p;
}

void TamerAudioProcessor::prepareToPlay (double sampleRate, int)
{
    const int nCh = juce::jlimit (1, 2, getTotalNumOutputChannels());
    engine.prepare (sampleRate, nCh, readParams());
    setLatencySamples (engine.getLatencySamples());
    scBlocks.store (0);   // what the host feeds now is not known before the next block
}

// The host's "start again from nothing" (Audio Unit Reset, VST3 setProcessing (false)): the engine clears
// its delay lines and analysis at the start of the next block, on the audio thread.
// Not the first reset within kBypassResetWindowMs after Bypass was switched on: when the host switches an Audio
// Unit's bypass property on, JUCE's wrapper sets the Bypass parameter and then calls Reset
// (juce_audio_plugin_client_AU_1.mm, kAudioUnitProperty_BypassEffect). Clearing there would also clear the delayed
// dry signal that Bypass plays: a gap as long as the latency. The decision is made here, when the reset is asked
// for, so it does not matter how much audio runs between the two calls or what the block running meanwhile read.
void TamerAudioProcessor::reset()
{
    if (bypassResetArmed.exchange (false) && rawBypass->load() > 0.5f
        && juce::Time::getMillisecondCounterHiRes() - bypassOnMs.load() < kBypassResetWindowMs)
        return;
    engine.requestReset();
}

void TamerAudioProcessor::audioProcessorParameterChanged (juce::AudioProcessor*, int index, float newValue)
{
    if (index != bypassIndex)
        return;
    if (newValue >= 0.5f)
    {
        bypassOnMs.store (juce::Time::getMillisecondCounterHiRes());
        bypassResetArmed.store (true);
    }
    else
    {
        bypassResetArmed.store (false);
    }
}

bool TamerAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto in = layouts.getMainInputChannelSet();
    const auto out = layouts.getMainOutputChannelSet();
    if (in != out)
        return false;
    if (out != juce::AudioChannelSet::mono() && out != juce::AudioChannelSet::stereo())
        return false;

    // sidechain: off, mono or stereo, whatever the main layout is
    if (layouts.inputBuses.size() > 1)
    {
        const auto sc = layouts.getChannelSet (true, 1);
        if (! sc.isDisabled() && sc != juce::AudioChannelSet::mono() && sc != juce::AudioChannelSet::stereo())
            return false;
    }
    return true;
}

static void storeMax (std::atomic<float>& slot, float v) noexcept
{
    float cur = slot.load();
    while (v > cur && ! slot.compare_exchange_weak (cur, v)) {}
}

// NaN, Inf and absurdly large samples (2^24 = +144 dBFS and above) become silence. One of them in the
// analysis would otherwise stay in the smoothed spectrum and the gain reduction for good.
static int silenceBadSamples (float* d, int n) noexcept
{
    int bad = 0;
    for (int i = 0; i < n; ++i)
    {
        juce::uint32 bits;
        std::memcpy (&bits, d + i, sizeof (bits));
        if ((bits & 0x7f800000u) >= 0x4b800000u)   // exponent >= 24, which includes Inf and NaN
        {
            d[i] = 0.0f;
            ++bad;
        }
    }
    return bad;
}

void TamerAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;

    const int n = buffer.getNumSamples();
    {
        int bad = 0;
        for (int c = 0; c < buffer.getNumChannels(); ++c)   // main input and sidechain
            bad += silenceBadSamples (buffer.getWritePointer (c), n);
        if (bad > 0)
            badSamples.fetch_add (bad);
    }
    auto mainIn = getBusBuffer (buffer, true, 0);
    auto main = getBusBuffer (buffer, false, 0);   // processed in place (same channels as the main input)
    for (int c = mainIn.getNumChannels(); c < main.getNumChannels(); ++c)
        main.clear (c, 0, n);

    const int nCh = juce::jmin (2, main.getNumChannels());
    if (nCh <= 0 || n <= 0)
        return;

    // sidechain bus: only when the host has it switched on
    const float* sc[2] = { nullptr, nullptr };
    int nSc = 0;
    if (auto* bus = getBus (true, 1); bus != nullptr && bus->isEnabled())
    {
        auto scBuf = getBusBuffer (buffer, true, 1);
        nSc = juce::jmin (2, scBuf.getNumChannels());
        float peak = 0.0f;
        for (int c = 0; c < nSc; ++c)
        {
            sc[c] = scBuf.getReadPointer (c);
            peak = juce::jmax (peak, scBuf.getMagnitude (c, 0, n));
        }
        storeMax (scPeak, peak);
    }
    scChannels.store (nSc);
    scBlocks.fetch_add (1);

    for (int c = 0; c < nCh; ++c)
        storeMax (inPeak[c], main.getMagnitude (c, 0, n));

    engine.setParams (readParams(), isNonRealtime());
    engine.process (main.getArrayOfWritePointers(), nCh, n, sc, nSc);

    for (int c = 0; c < nCh; ++c)
        storeMax (outPeak[c], main.getMagnitude (c, 0, n));
    blockCount.fetch_add (1);
}

juce::AudioProcessorParameter* TamerAudioProcessor::getBypassParameter() const
{
    return apvts.getParameter (pid::bypass);
}

juce::AudioProcessorEditor* TamerAudioProcessor::createEditor()
{
    return new TamerAudioProcessorEditor (*this);
}

//==============================================================================
void TamerAudioProcessor::selectSlot (int slot)
{
    slot = juce::jlimit (0, 1, slot);
    if (slot == abActive)
        return;
    beginUndoStep();   // the switch is an undo step of its own, the history before it stays
    undoManager.perform (new SlotAction (*this, abActive, slot));
}

void TamerAudioProcessor::switchSlot (int slot)
{
    juce::ValueTree incoming;
    PresetManager::Current incomingPreset;
    {
        const juce::ScopedLock sl (abLock);
        if (slot == abActive)
            return;
        abSlot[abActive] = apvts.copyState();
        abPreset[abActive] = presets.getCurrent();
        incoming = abSlot[slot];
        incomingPreset = abPreset[slot];
        abActive = slot;
    }
    if (incoming.isValid())   // a slot never visited starts as a copy of the other one
    {
        applySettings (incoming);
        presets.setCurrent (incomingPreset);
    }
    savedStateChanged();
}

// The A/B slots, which of them is active and the presets' names are saved with the project but are no parameters: the host
// learns of a change to them only from here, and may otherwise close the project without offering to save it.
// Message thread, not with abLock held (this calls into the host).
void TamerAudioProcessor::savedStateChanged()
{
    updateHostDisplay (juce::AudioProcessor::ChangeDetails().withNonParameterStateChanged (true));
}

void TamerAudioProcessor::copyActiveToOther()
{
    {
        // the other slot is the same already: nothing to do, and no undo step that changes nothing
        const juce::ScopedLock sl (abLock);
        const int other = 1 - abActive;
        if (abSlot[other].isValid() && abPreset[other] == presets.getCurrent()
            && PresetManager::sameValues (settingsIn (abSlot[other]), presets.currentValues()))
            return;
    }
    beginUndoStep();
    undoManager.perform (new CopyAction (*this));
}

// The normalised value a slot has for a parameter. Not in the slot (saved by an older version) or unreadable: the default.
static float valueInSlot (const juce::ValueTree& tree, const juce::RangedAudioParameter& rp)
{
    const auto child = tree.getChildWithProperty ("id", rp.getParameterID());
    if (child.isValid() && child.hasProperty ("value"))
    {
        const float v = (float) child.getProperty ("value");
        if (std::isfinite (v))
            return rp.convertTo0to1 (v);
    }
    return rp.getDefaultValue();
}

void TamerAudioProcessor::applySettings (const juce::ValueTree& tree)
{
    for (auto* p : getParameters())
    {
        auto* rp = dynamic_cast<juce::RangedAudioParameter*> (p);
        if (rp == nullptr || pid::isGlobal (rp->getParameterID()))
            continue;
        const float target = valueInSlot (tree, *rp);
        if (! (std::abs (rp->getValue() - target) < 1.0e-6f))   // (a value does not come back from the slot to the last bit)
            rp->setValueNotifyingHost (target);
    }
}

std::vector<float> TamerAudioProcessor::settingsIn (const juce::ValueTree& tree) const
{
    std::vector<float> v;
    for (auto* p : getParameters())
        if (auto* rp = dynamic_cast<juce::RangedAudioParameter*> (p); rp != nullptr && ! pid::isGlobal (rp->getParameterID()))
            v.push_back (valueInSlot (tree, *rp));
    return v;
}

// Makes a saved state complete before it is handed to JUCE: a parameter the state has no entry for (saved by
// an older version) gets its default written out, and so does a value that is not a number ("nan" in a
// damaged or hand-edited state would otherwise become a NaN parameter).
void TamerAudioProcessor::completeState (juce::ValueTree& tree) const
{
    for (auto* p : getParameters())
    {
        auto* rp = dynamic_cast<juce::RangedAudioParameter*> (p);
        if (rp == nullptr)
            continue;
        const float def = rp->convertFrom0to1 (rp->getDefaultValue());
        auto child = tree.getChildWithProperty ("id", rp->getParameterID());
        if (! child.isValid())
        {
            child = juce::ValueTree ("PARAM");
            child.setProperty ("id", rp->getParameterID(), nullptr);
            child.setProperty ("value", def, nullptr);
            tree.appendChild (child, nullptr);
        }
        else if (! child.hasProperty ("value") || ! std::isfinite ((float) child.getProperty ("value")))
        {
            child.setProperty ("value", def, nullptr);
        }
    }
}

void TamerAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    juce::XmlElement root ("TamerState");
    root.setAttribute ("version", 1);
    root.setAttribute ("presetName", presets.getCurrentName());
    root.setAttribute ("uiW", uiWidth);
    root.setAttribute ("uiH", uiHeight);
    root.setAttribute ("uiKept", 1);      // (the size is one the window was given, see setStateInformation)
    root.setAttribute ("uiCurve", uiCurveMode);
    root.setAttribute ("presetModified", presets.isModified() ? 1 : 0);
    root.setAttribute ("presetUser", presets.isCurrentUser() ? 1 : 0);

    if (auto xml = apvts.copyState().createXml())
        root.addChildElement (xml.release());

    {
        const juce::ScopedLock sl (abLock);
        root.setAttribute ("abActive", abActive);
        for (int s = 0; s < 2; ++s)
        {
            if (abSlot[s].isValid())
            {
                if (auto xml = abSlot[s].createXml())
                {
                    auto* holder = root.createNewChildElement ("AB" + juce::String (s));
                    holder->setAttribute ("presetName", abPreset[s].name);
                    holder->setAttribute ("presetModified", PresetManager::isModified (abPreset[s], settingsIn (abSlot[s])) ? 1 : 0);
                    holder->setAttribute ("presetUser", abPreset[s].isUser ? 1 : 0);
                    holder->addChildElement (xml.release());
                }
            }
        }
    }
    copyXmlToBinary (root, destData);
}

// the preset an element of a saved session names (the root: of the active slot, AB0 / AB1: of that slot)
static PresetManager::Current savedPreset (const juce::XmlElement& e, const PresetManager& presets, std::vector<float> settings)
{
    return presets.fromState (e.getStringAttribute ("presetName"),
                              e.getIntAttribute ("presetModified", 0) != 0,
                              e.getIntAttribute ("presetUser", -1), std::move (settings));
}

void TamerAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    auto xml = getXmlFromBinary (data, sizeInBytes);
    if (xml == nullptr)
        return;

    if (xml->hasTagName ("TamerState"))
    {
        if (auto* st = xml->getChildByName (apvts.state.getType()))
        {
            auto tree = juce::ValueTree::fromXml (*st);
            if (tree.hasType (apvts.state.getType()))
            {
                completeState (tree);
                apvts.replaceState (tree);
            }
        }
        undoManager.clearUndoHistory();   // the steps belonged to the settings that were just replaced

        presets.setCurrent (savedPreset (*xml, presets, presets.currentValues()));
        // up to 1.4.1 every window went to its smallest size by itself and that size was saved: nobody chose it
        const bool shrunk = ! xml->hasAttribute ("uiKept") && xml->getIntAttribute ("uiW") == 900 && xml->getIntAttribute ("uiH") == 560;
        uiWidth = shrunk ? 1120 : xml->getIntAttribute ("uiW", uiWidth);
        uiHeight = shrunk ? 680 : xml->getIntAttribute ("uiH", uiHeight);
        uiCurveMode = juce::jlimit (0, 1, xml->getIntAttribute ("uiCurve", 0));

        const juce::ScopedLock sl (abLock);
        abActive = juce::jlimit (0, 1, xml->getIntAttribute ("abActive", 0));
        for (int s = 0; s < 2; ++s)
        {
            abSlot[s] = {};
            abPreset[s] = presets.getCurrent();   // (an older session has one name for both slots)
            if (auto* holder = xml->getChildByName ("AB" + juce::String (s)))
            {
                if (auto* inner = holder->getFirstChildElement())
                    abSlot[s] = juce::ValueTree::fromXml (*inner);
                if (holder->hasAttribute ("presetName"))
                    abPreset[s] = savedPreset (*holder, presets, settingsIn (abSlot[s]));
            }
        }
    }
    else if (xml->hasTagName (apvts.state.getType()))
    {
        auto tree = juce::ValueTree::fromXml (*xml);
        if (tree.hasType (apvts.state.getType()))
        {
            completeState (tree);
            apvts.replaceState (tree);
            undoManager.clearUndoHistory();
        }
    }
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new TamerAudioProcessor();
}
