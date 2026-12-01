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
constexpr int kMaxGrid = 512;
constexpr int kMaxChannels = 2;

enum NodeType { NodeBell = 0, NodeLowCut = 1, NodeHighCut = 2 };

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
    NodeParams nodes[kNumNodes];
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

/** Priority curve: product of node shapes, clipped to [0, 2]. Shared by engine and GUI. */
double nodeWeightAt (double freqHz, const NodeParams* nodes, int numNodes) noexcept;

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
    float redDb[kMaxGrid] {};    // applied reduction (dB >= 0), mean over channels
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
    void reset() noexcept;
    int getLatencySamples() const noexcept { return grid.N; }
    double getSampleRate() const noexcept { return grid.fs; }

    /** Real-time safe. Call at the start of every block. */
    void setParams (const EngineParams& p) noexcept;

    /** Real-time safe, in place. */
    void process (float* const* channels, int numChannels, int numSamples) noexcept;

    /** GUI thread: copies the latest analysis frame, returns false if nothing new. */
    bool fetchDisplay (DisplayFrame& out) noexcept;

    /** Current auto-gain amount in dB (estimated even while Auto Gain is off). */
    float getAutoGainDb() const noexcept { return agDisplayDb.load(); }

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
    void serviceKernels();
    void freeKernelSets();
    void updateCoefficients() noexcept;
    void recomputeCurves() noexcept;

    Grid grid;
    int numCh = 1;
    bool prepared = false;
    std::unique_ptr<juce::dsp::FFT> fft, cepFft;

    std::atomic<KernelSet*> current { nullptr };
    std::atomic<float> requestedQ { 50.0f };
    float builtQ = -1.0f;
    std::vector<std::pair<KernelSet*, double>> retired;   // builder thread only
    std::unique_ptr<Builder> builder;

    EngineParams params;
    float T = 3.25f, depth = 6.0f, aa = 0.0f, ar = 0.0f, detA = 0.0f;
    std::vector<float> W, floorDb;

    int fifoPos = 0, dryPos = 0;
    std::vector<float> inFifo[kMaxChannels], inBuf[kMaxChannels], outAcc[kMaxChannels],
                       outFifo[kMaxChannels], dryLine[kMaxChannels], fftBuf[kMaxChannels], P[kMaxChannels];
    std::vector<float> Pmean, Pg, tmpG, Sn, sw0, Snf, Sw, Rs, Rb, dispPg;
    std::vector<float> Rown[kMaxChannels], Rch[kMaxChannels];
    std::vector<float> cep, LP, taper;
    int cepK = 0, qmin = 0, qmax = 0;
    Detector shared, own[kMaxChannels];

    juce::SmoothedValue<float> sMix, sGain, sBypass, sDelta, sAuto;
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
