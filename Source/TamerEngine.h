// Real-time engine. Port of proto/tamer_ref.py (streaming model, latency = N samples).
#pragma once

#include <juce_core/juce_core.h>
#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_dsp/juce_dsp.h>

#include <atomic>
#include <memory>
#include <vector>

#include "DspKernels.h"

namespace tamer
{

constexpr int kNumNodes = 6;
constexpr int kNumSensNodes = 4;
constexpr int kMaxGrid = 512;
constexpr int kMaxChannels = 2;

enum NodeType { NodeBell = 0, NodeLowCut = 1, NodeHighCut = 2 };
enum SensNodeType { SensBell = 0, SensLowShelf = 1, SensHighShelf = 2 };

struct NodeParams
{
    bool on = false;
    int type = NodeBell;
    float freq = 1000.0f, amt = 100.0f, width = 1.0f;

    bool operator== (const NodeParams& o) const noexcept
    {
        return on == o.on && type == o.type && freq == o.freq && amt == o.amt && width == o.width;
    }
};

struct EngineParams
{
    float depth = 6.0f, sens = 50.0f, q = 50.0f, attack = 5.0f, release = 80.0f;
    float thresh = -90.0f, slope = 0.0f, mix = 100.0f, outputDb = 0.0f, link = 100.0f;
    bool delta = false, bypass = false, midSide = false, autoGain = false;
    bool sidechain = false;   // detect on the sidechain input, cut the main input
    bool scListen = false;    // output the sidechain input (only while sidechain is on)
    int target = 0;           // which channel is cut: 0 both, 1 first (L / Mid), 2 second (R / Side); stereo only
    NodeParams nodes[kNumNodes];
    NodeParams sensNodes[kNumSensNodes];   // type: SensNodeType, amt: sensitivity offset in % (-100..100)
};

/** RBJ biquad, transposed direct form II, double precision (same structure as scipy lfilter). */
struct Biquad
{
    double b0 = 1.0, b1 = 0.0, b2 = 0.0, a1 = 0.0, a2 = 0.0, z1 = 0.0, z2 = 0.0;
    double process (double x) noexcept
    {
        const double y = b0 * x + z1;
        z1 = b1 * x - a1 * y + z2;
        z2 = b2 * x - a2 * y;
        return y;
    }
    void reset() noexcept { z1 = z2 = 0.0; }
};

/** Amount curve: product of node shapes, clipped to [0, 2]. Shared by engine and GUI. */
double nodeWeightAt (double freqHz, const NodeParams* nodes, int numNodes) noexcept;

/** Sensitivity curve: sum of the node offsets in % (Bell / Low Shelf / High Shelf), clipped to [-100, 100].
    The Sensitivity knob plus this offset (clipped to 0..100) sets the detection threshold per frequency. */
double sensOffsetAt (double freqHz, const NodeParams* nodes, int numNodes) noexcept;

/** Threshold (excess above the spectral envelope, dB) where cutting starts. */
inline float thresholdFromSensitivity (float sens) noexcept
{
    return 0.5f + 5.5f * (1.0f - juce::jlimit (0.0f, 100.0f, sens) / 100.0f);
}

struct DisplayFrame
{
    int G = 0;
    float freq[kMaxGrid] {};
    float specDb[kMaxGrid] {};   // input level per grid point (dB)
    float redDb[kMaxGrid] {};    // applied reduction (dB >= 0), the larger of the two channels (or the Process channel)
    float redPeakDb[kMaxGrid] {};   // largest redDb of every frame the display has not seen yet (at least)
    juce::uint32 seq = 0;           // counts the published frames
};

/** Lock-free single-producer / single-consumer "latest value" buffer. */
template <typename T>
class TripleBuffer
{
public:
    T& writeSlot() noexcept { return buf[w]; }
    void publish() noexcept { w = mid.exchange (w | 4, std::memory_order_acq_rel) & 3; }
    bool fetch() noexcept
    {
        if ((mid.load (std::memory_order_acquire) & 4) == 0)
            return false;
        r = mid.exchange (r, std::memory_order_acq_rel) & 3;
        return true;
    }
    const T& readSlot() const noexcept { return buf[r]; }

private:
    T buf[3];
    int w = 0, r = 1;
    std::atomic<int> mid { 2 };
};

class Engine
{
public:
    Engine();
    ~Engine();

    /** Not real-time safe (allocates, builds kernels). Call from prepareToPlay. */
    void prepare (double sampleRate, int numChannels, const EngineParams& initial);

    /** Clears delay lines, analysis and auto-gain state. Audio thread (or while no audio is running). */
    void reset() noexcept;

    /** Any thread: the next process() call starts with a reset(). */
    void requestReset() noexcept { resetPending.store (true); }
    int getLatencySamples() const noexcept { return grid.N; }
    double getSampleRate() const noexcept { return grid.fs; }

    /** Call at the start of every block. Real-time safe unless offline is true. In real time a changed Q is built by a
        background thread. An offline (non-realtime) render builds it right here, so where it lands depends on the audio
        alone (the same render twice is the same file): on this block, and while Q keeps moving at most once per
        latency of audio (see setParams). */
    void setParams (const EngineParams& p, bool offline = false);

    /** Band Listen (GUI thread): while active the output is only the band around freqHz (widthOct wide at the
        half-amplitude points) of the input, or of what Delta plays while Delta is on. A monitor state,
        not a parameter. Has to be called again at least every 300 ms, otherwise the engine lets go by itself. */
    void setAudition (float freqHz, float widthOct) noexcept;
    void clearAudition() noexcept { audOn.store (false); }
    bool isAuditioning() const noexcept { return audOn.load(); }

    /** Real-time safe, in place. sidechain: optional detection input (1 or 2 channels, same length);
        a stereo sidechain feeding a mono main is summed, a mono one feeding a stereo main feeds both. */
    void process (float* const* channels, int numChannels, int numSamples,
                  const float* const* sidechain = nullptr, int numSidechainChannels = 0) noexcept;

    /** GUI thread: copies the latest analysis frame, returns false if nothing new. */
    bool fetchDisplay (DisplayFrame& out) noexcept;

    /** Current auto-gain amount in dB (estimated even while Auto Gain is off). */
    float getAutoGainDb() const noexcept { return agDisplayDb.load(); }

    // For tests (tools/TamerUiShot.cpp). The kernel ones take the kernel lock: not for the audio thread in real time.
    float getKernelQ() const;               // the Q the kernels in use were built for
    int getKernelBuilds() const noexcept { return kernelBuilds.load(); }   // kernel sets built since prepare()
    int getRetiredKernelSets() const;       // replaced sets that are not freed yet
    int getHarmonicGuardBins() const noexcept { return cepK; }   // spectrum bins the harmonic guard reads

private:
    struct Detector
    {
        std::vector<float> s, r;
        bool init = false;
    };
    class Builder;

    void processFrame() noexcept;
    void detect (Detector& d, const float* P, float* Rout, const KernelSet& ks) noexcept;
    int bankIndex (const float* P, const KernelSet& ks) noexcept;
    void serviceKernels (const std::function<bool()>& shouldStop);
    void stopBuilder();
    KernelSet* swapInKernels (std::unique_ptr<KernelSet>, float q);
    void freeKernelSets();
    void updateAuditionMask (float freqHz, float widthOct) noexcept;
    void updateCoefficients() noexcept;
    void recomputeCurves() noexcept;

    Grid grid;
    int numCh = 1;
    bool prepared = false;
    std::unique_ptr<juce::dsp::FFT> fft, cepFft;

    std::atomic<KernelSet*> current { nullptr };
    std::atomic<float> requestedQ { 50.0f };              // what the background builder builds next
    juce::CriticalSection kernelLock;                     // builds and swaps, builtQ, retired (builder, offline audio thread)
    float builtQ = -1.0f;
    std::atomic<int> kernelBuilds { 0 };
    struct Retired { KernelSet* set; juce::uint32 frames; double ms; };   // replaced set, frame count and time then
    std::vector<Retired> retired;
    std::atomic<juce::uint32> framesDone { 0 };           // audio thread: frames finished (see serviceKernels)
    static constexpr int kLongSinceBuild = 1 << 30;
    int samplesSinceBuild = kLongSinceBuild;              // audio thread: samples since the last offline build
    std::atomic<bool> resetPending { false };
    std::unique_ptr<Builder> builder;

    EngineParams params;
    float depth = 6.0f, aa = 0.0f, ar = 0.0f, detA = 0.0f;
    std::vector<float> W, floorDb, Tg;   // per grid point: priority weight, level floor, detection threshold

    int fifoPos = 0, dryPos = 0;
    std::vector<float> inFifo[kMaxChannels], inBuf[kMaxChannels], outAcc[kMaxChannels],
                       outFifo[kMaxChannels], dryLine[kMaxChannels], fftBuf[kMaxChannels], P[kMaxChannels];
    // sidechain: always buffered (so switching it on has full history), analysed only while on
    std::vector<float> scFifo[kMaxChannels], scInBuf[kMaxChannels], scLine[kMaxChannels], scFft;
    std::vector<float> Pmean, Pg, tmpG, Sn, sw0, Snf, Sw, Rs, Rb, dispPg;
    std::vector<float> Rown[kMaxChannels], Rch[kMaxChannels];
    std::vector<float> cep, LP, taper;
    int cepK = 0, qmin = 0, qmax = 0;
    Detector shared, own[kMaxChannels];
    bool ownActive = false;        // the per-channel detectors ran in the previous frame
    bool anyFrame = false;         // a frame was analysed since the last reset

    // GR peak hold for the display: the largest reduction per grid point since the frame the display fetched last.
    // Cleared only once the display has fetched the newest published frame, so no frame between two fetches is lost.
    float redPeakAcc[kMaxGrid] {};
    juce::uint32 publishedSeq = 0;                  // audio thread
    std::atomic<juce::uint32> fetchedSeq { 0 };     // seq of the frame the display fetched last

    // Band Listen
    std::atomic<bool> audOn { false };
    std::atomic<float> audFreq { 1000.0f }, audWidth { 0.5f };
    std::atomic<juce::uint32> audStampMs { 0 };
    bool audWanted = false, audRunning = false;
    float audMaskFreq = -1.0f, audMaskWidth = -1.0f;
    std::vector<float> audMask, audBuf[kMaxChannels], audAcc[kMaxChannels], audFifo[kMaxChannels];

    juce::SmoothedValue<float> sMix, sGain, sBypass, sDelta, sAuto, sListen, sAud;
    TripleBuffer<DisplayFrame> disp;

    // auto gain: slow K-weighted loudness match of the mixed output to the dry input (see tamer_ref.auto_gain)
    void resetAutoGain() noexcept;
    void updateAutoGain() noexcept;
    Biquad agShelfD[kMaxChannels], agHpD[kMaxChannels], agShelfM[kMaxChannels], agHpM[kMaxChannels];
    double agAccD = 0.0, agAccM = 0.0, agPD = 0.0, agPM = 0.0, agGain = 1.0, agStep = 0.0, agTgtDb = 0.0, agA = 0.0;
    int agCount = 0;
    bool agValid = false;
    std::atomic<float> agDisplayDb { 0.0f };
};

} // namespace tamer
