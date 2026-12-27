#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include <vector>

#include "Params.h"
#include "Presets.h"
#include "TamerEngine.h"

class TamerAudioProcessor : public juce::AudioProcessor,
                            private juce::AudioProcessorListener
{
public:
    TamerAudioProcessor();
    ~TamerAudioProcessor() override;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    void reset() override;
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
    const juce::String getProgramName (int) override { return "Default"; }   // (the one entry a host may list)
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;
    juce::AudioProcessorParameter* getBypassParameter() const override;

    tamer::EngineParams readParams() const noexcept;

    /** The first reset() within this time (ms) after Bypass was switched on belongs to that switch and is not passed
        on to the engine (see reset()). */
    static constexpr double kBypassResetWindowMs = 250.0;

    // A/B comparison (message thread). The slots hold the settings; the monitoring / routing switches
    // (pid::isGlobal: Bypass, Delta, Auto Gain, SC, Listen) stay as they are, like with presets. Each slot has the name of the
    // preset its settings came from.
    int getActiveSlot() const noexcept { return abActive; }
    void selectSlot (int slot);
    void copyActiveToOther();

    //==============================================================================
    // Undo / Redo (message thread). Every change the user makes in the editor is wrapped in a parameter
    // gesture; the step is recorded when the gesture ends, with the values from before and after it.
    // Host automation is not a gesture and is never recorded.
    juce::UndoManager undoManager;

    /** Starts a new undo step (the editor calls this on every mouse click). */
    void beginUndoStep();
    /** Changes for which this returns the same number belong to one undo step. */
    int getUndoSerial() const noexcept { return undoSerial; }
    /** While set, gestures join the current undo step instead of starting one (wheel turns on one node). */
    bool joinUndoStep = false;
    /** Ends every gesture that is still open (the editor is closing in the middle of a drag). */
    void endOpenGestures();
    int getNumOpenGestures() const noexcept { return openGestures; }

    juce::AudioProcessorValueTreeState apvts;
    tamer::Engine engine;
    tamer::PresetManager presets;

    std::atomic<float> inPeak[2] {}, outPeak[2] {};
    std::atomic<float> scPeak { 0.0f };        // sidechain peak since the editor last read it
    std::atomic<int> scChannels { 0 };         // channels the host currently feeds to the sidechain bus
    std::atomic<int> scBlocks { 0 };           // blocks since prepareToPlay: before the first one scChannels says nothing
    /** The host has switched the sidechain bus on. */
    bool sidechainBusOn() const { const auto* b = getBus (true, 1); return b != nullptr && b->isEnabled(); }
    std::atomic<juce::uint32> blockCount { 0 };   // bumped after every block: the editor only moves its meters on new audio
    std::atomic<int> badSamples { 0 };         // NaN / Inf / absurdly large input samples replaced by silence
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

    class ParamAction;
    class PresetAction;
    class SlotAction;
    class CopyAction;

    void audioProcessorParameterChanged (juce::AudioProcessor*, int parameterIndex, float newValue) override;
    void audioProcessorChanged (juce::AudioProcessor*, const juce::AudioProcessorListener::ChangeDetails&) override {}
    void audioProcessorParameterChangeGestureBegin (juce::AudioProcessor*, int parameterIndex) override;
    void audioProcessorParameterChangeGestureEnd (juce::AudioProcessor*, int parameterIndex) override;

    void switchSlot (int slot);
    void savedStateChanged();   // tells the host about a change to what is saved that is no parameter
    void applySettings (const juce::ValueTree& tree);   // everything except the pid::isGlobal switches
    std::vector<float> settingsIn (const juce::ValueTree& tree) const;   // the same settings, as PresetManager::currentValues()
    void completeState (juce::ValueTree& tree) const;   // parameters a saved state lacks get their defaults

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
    std::atomic<float>* rawTarget = nullptr;
    NodeRaw rawNodes[tamer::kNumNodes];
    NodeRaw rawSensNodes[tamer::kNumSensNodes];

    // (what belongs to the active slot is in apvts and presets; its entries here are from when it was left last)
    juce::ValueTree abSlot[2];
    tamer::PresetManager::Current abPreset[2];
    int abActive = 0;
    juce::CriticalSection abLock;
    tamer::PresetManager::Current presetBeforeLoad;

    std::vector<int> gestureDepth;
    std::vector<float> gestureStart;
    int openGestures = 0, undoBatch = 0, undoSerial = 0;

    // Bypass switched on: when, and whether a reset() since then is still to be let pass (see reset()). Written by
    // whichever thread changes the parameter (host, editor, the audio thread for VST3 automation).
    int bypassIndex = -1;
    std::atomic<bool> bypassResetArmed { false };
    std::atomic<double> bypassOnMs { 0.0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (TamerAudioProcessor)
};
