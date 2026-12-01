#include "PluginProcessor.h"
#include "PluginEditor.h"

using namespace tamer;

TamerAudioProcessor::TamerAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput ("Input", juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, &undoManager, "TAMER", createParameterLayout()),
      presets (apvts)
{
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

    for (int i = 0; i < kNumNodes; ++i)
    {
        rawNodes[i].on    = apvts.getRawParameterValue (pid::node (i, "on"));
        rawNodes[i].type  = apvts.getRawParameterValue (pid::node (i, "type"));
        rawNodes[i].freq  = apvts.getRawParameterValue (pid::node (i, "freq"));
        rawNodes[i].amt   = apvts.getRawParameterValue (pid::node (i, "amt"));
        rawNodes[i].width = apvts.getRawParameterValue (pid::node (i, "width"));
    }
}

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

    for (int i = 0; i < kNumNodes; ++i)
    {
        p.nodes[i].on    = rawNodes[i].on->load() > 0.5f;
        p.nodes[i].type  = juce::jlimit (0, 2, juce::roundToInt (rawNodes[i].type->load()));
        p.nodes[i].freq  = rawNodes[i].freq->load();
        p.nodes[i].amt   = rawNodes[i].amt->load();
        p.nodes[i].width = rawNodes[i].width->load();
    }
    return p;
}

void TamerAudioProcessor::prepareToPlay (double sampleRate, int)
{
    const int nCh = juce::jlimit (1, 2, getTotalNumOutputChannels());
    engine.prepare (sampleRate, nCh, readParams());
    setLatencySamples (engine.getLatencySamples());
}

bool TamerAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto in = layouts.getMainInputChannelSet();
    const auto out = layouts.getMainOutputChannelSet();
    if (in != out)
        return false;
    return out == juce::AudioChannelSet::mono() || out == juce::AudioChannelSet::stereo();
}

static void storeMax (std::atomic<float>& slot, float v) noexcept
{
    float cur = slot.load();
    while (v > cur && ! slot.compare_exchange_weak (cur, v)) {}
}

void TamerAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;

    const int nIn = getTotalNumInputChannels();
    const int nOut = getTotalNumOutputChannels();
    const int n = buffer.getNumSamples();
    for (int c = nIn; c < nOut; ++c)
        buffer.clear (c, 0, n);

    const int nCh = juce::jmin (2, nOut, buffer.getNumChannels());
    if (nCh <= 0 || n <= 0)
        return;

    for (int c = 0; c < nCh; ++c)
        storeMax (inPeak[c], buffer.getMagnitude (c, 0, n));

    engine.setParams (readParams());
    engine.process (buffer.getArrayOfWritePointers(), nCh, n);

    for (int c = 0; c < nCh; ++c)
        storeMax (outPeak[c], buffer.getMagnitude (c, 0, n));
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
    const juce::ScopedLock sl (abLock);
    if (slot == abActive)
        return;
    abSlot[abActive] = apvts.copyState();
    if (abSlot[slot].isValid())
        apvts.replaceState (abSlot[slot].createCopy());
    abActive = slot;
}

void TamerAudioProcessor::copyActiveToOther()
{
    const juce::ScopedLock sl (abLock);
    abSlot[1 - abActive] = apvts.copyState();
}

void TamerAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    juce::XmlElement root ("TamerState");
    root.setAttribute ("version", 1);
    root.setAttribute ("presetName", presets.getCurrentName());
    root.setAttribute ("uiW", uiWidth);
    root.setAttribute ("uiH", uiHeight);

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
                    holder->addChildElement (xml.release());
                }
            }
        }
    }
    copyXmlToBinary (root, destData);
}

void TamerAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    auto xml = getXmlFromBinary (data, sizeInBytes);
    if (xml == nullptr)
        return;

    if (xml->hasTagName ("TamerState"))
    {
        if (auto* st = xml->getChildByName (apvts.state.getType()))
            apvts.replaceState (juce::ValueTree::fromXml (*st));

        presets.setCurrentFromState (xml->getStringAttribute ("presetName"));
        uiWidth = xml->getIntAttribute ("uiW", uiWidth);
        uiHeight = xml->getIntAttribute ("uiH", uiHeight);

        const juce::ScopedLock sl (abLock);
        abActive = juce::jlimit (0, 1, xml->getIntAttribute ("abActive", 0));
        for (int s = 0; s < 2; ++s)
        {
            abSlot[s] = {};
            if (auto* holder = xml->getChildByName ("AB" + juce::String (s)))
                if (auto* inner = holder->getFirstChildElement())
                    abSlot[s] = juce::ValueTree::fromXml (*inner);
        }
    }
    else if (xml->hasTagName (apvts.state.getType()))
    {
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
    }
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new TamerAudioProcessor();
}
