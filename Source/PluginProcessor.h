#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "Params.h"
#include "Presets.h"
#include "TamerEngine.h"

class TamerAudioProcessor : public juce::AudioProcessor
{
public:
    TamerAudioProcessor();
    ~TamerAudioProcessor() override = default;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return JucePlugin_Name; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;
    juce::AudioProcessorParameter* getBypassParameter() const override;

    tamer::EngineParams readParams() const noexcept;

    // A/B comparison (message thread)
    int getActiveSlot() const noexcept { return abActive; }
    void selectSlot (int slot);
    void copyActiveToOther();

    juce::UndoManager undoManager;
    juce::AudioProcessorValueTreeState apvts;
    tamer::Engine engine;
    tamer::PresetManager presets;

    std::atomic<float> inPeak[2] {}, outPeak[2] {};
    std::atomic<float> scPeak { 0.0f };        // sidechain peak since the editor last read it
    std::atomic<int> scChannels { 0 };         // channels the host currently feeds to the sidechain bus
    std::atomic<int> scBlocks { 0 };           // processed blocks (lets the editor tell "no audio running")
    std::atomic<juce::uint32> blockCount { 0 };   // bumped after every block: the editor only moves its meters on new audio
    int uiWidth = 1120, uiHeight = 680;
    int uiCurveMode = 0;                       // editor: which curve is being edited (0 amount, 1 sensitivity)

private:
    struct NodeRaw
    {
        std::atomic<float>* on = nullptr;
        std::atomic<float>* type = nullptr;
        std::atomic<float>* freq = nullptr;
        std::atomic<float>* amt = nullptr;
        std::atomic<float>* width = nullptr;
    };

    std::atomic<float>* rawDepth = nullptr;
    std::atomic<float>* rawSens = nullptr;
    std::atomic<float>* rawQ = nullptr;
    std::atomic<float>* rawAttack = nullptr;
    std::atomic<float>* rawRelease = nullptr;
    std::atomic<float>* rawThresh = nullptr;
    std::atomic<float>* rawSlope = nullptr;
    std::atomic<float>* rawMix = nullptr;
    std::atomic<float>* rawOutput = nullptr;
    std::atomic<float>* rawLink = nullptr;
    std::atomic<float>* rawDelta = nullptr;
    std::atomic<float>* rawBypass = nullptr;
    std::atomic<float>* rawStMode = nullptr;
    std::atomic<float>* rawAutoGain = nullptr;
    std::atomic<float>* rawSidechain = nullptr;
    std::atomic<float>* rawScListen = nullptr;
    NodeRaw rawNodes[tamer::kNumNodes];
    NodeRaw rawSensNodes[tamer::kNumSensNodes];

    juce::ValueTree abSlot[2];
    int abActive = 0;
    juce::CriticalSection abLock;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (TamerAudioProcessor)
};
