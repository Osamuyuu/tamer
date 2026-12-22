#include "TamerEngine.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace tamer
{

namespace
{
    constexpr double kPi = 3.14159265358979323846;
    constexpr int    kCepN = 2048;          // HG_NCEP
    constexpr double kHgFmax = 4000.0;      // HG_FMAX
    constexpr double kHgF0Min = 60.0;
    constexpr double kHgF0Max = 1000.0;
    constexpr float  kHgK = 0.42f;
    constexpr float  kHgThr = 0.055f;
    constexpr float  kValleyDb = 3.0f;
    constexpr float  kRampDb = 6.0f;
    constexpr float  kFloorRampDb = 12.0f;
    constexpr double kDetTauMs = 10.0;
    constexpr float  kOlaNorm = 1.0f / 1.5f;
    constexpr float  kEps = 1e-20f;

    constexpr int    kAgBlock = 256;
    constexpr double kAgTauS = 2.0;
    constexpr double kAgGateLufs = -60.0;
    constexpr double kAgMaxDb = 12.0;

    /** K-weighting as in tamer_ref.k_weighting: RBJ high shelf +4 dB @1.5 kHz (Q 0.7071), high pass 38 Hz (Q 0.5). */
    void kWeighting (double fs, Biquad& shelf, Biquad& hp) noexcept
    {
        {
            const double A = std::pow (10.0, 4.0 / 40.0);
            const double w0 = 2.0 * kPi * 1500.0 / fs;
            const double alpha = std::sin (w0) / (2.0 * (1.0 / std::sqrt (2.0)));
            const double cw = std::cos (w0), sA = std::sqrt (A);
            const double a0 = (A + 1) - (A - 1) * cw + 2 * sA * alpha;
            shelf.b0 = A * ((A + 1) + (A - 1) * cw + 2 * sA * alpha) / a0;
            shelf.b1 = -2 * A * ((A - 1) + (A + 1) * cw) / a0;
            shelf.b2 = A * ((A + 1) + (A - 1) * cw - 2 * sA * alpha) / a0;
            shelf.a1 = 2 * ((A - 1) - (A + 1) * cw) / a0;
            shelf.a2 = ((A + 1) - (A - 1) * cw - 2 * sA * alpha) / a0;
        }
        {
            const double w0 = 2.0 * kPi * 38.0 / fs;
            const double alpha = std::sin (w0) / (2.0 * 0.5);
            const double cw = std::cos (w0);
            const double a0 = 1 + alpha;
            hp.b0 = (1 + cw) / 2 / a0;
            hp.b1 = -(1 + cw) / a0;
            hp.b2 = (1 + cw) / 2 / a0;
            hp.a1 = -2 * cw / a0;
            hp.a2 = (1 - alpha) / a0;
        }
    }
}

//==============================================================================
double nodeWeightAt (double freqHz, const NodeParams* nodes, int numNodes) noexcept
{
    double W = 1.0;
    const double gg = std::max (freqHz, 1.0);

    for (int i = 0; i < numNodes; ++i)
    {
        const auto& n = nodes[i];
        if (! n.on)
            continue;

        const double w = std::max ((double) n.width, 0.05);
        const double x = std::log2 (gg / (double) n.freq);

        if (n.type == NodeLowCut)
        {
            const double a = std::min (std::max ((x + w / 2.0) / w, 0.0), 1.0);
            W *= 0.5 * (1.0 - std::cos (kPi * a));
        }
        else if (n.type == NodeHighCut)
        {
            const double a = std::min (std::max ((x + w / 2.0) / w, 0.0), 1.0);
            W *= 0.5 * (1.0 + std::cos (kPi * a));
        }
        else
        {
            const double s = w / 2.3548;
            W *= 1.0 + ((double) n.amt / 100.0 - 1.0) * std::exp (-0.5 * (x / s) * (x / s));
        }
    }
    return std::min (std::max (W, 0.0), 2.0);
}

double sensOffsetAt (double freqHz, const NodeParams* nodes, int numNodes) noexcept
{
    double off = 0.0;
    const double gg = std::max (freqHz, 1.0);

    for (int i = 0; i < numNodes; ++i)
    {
        const auto& n = nodes[i];
        if (! n.on)
            continue;

        const double w = std::max ((double) n.width, 0.05);
        const double x = std::log2 (gg / (double) n.freq);
        double shape;

        if (n.type == SensLowShelf)
        {
            const double a = std::min (std::max ((x + w / 2.0) / w, 0.0), 1.0);
            shape = 0.5 * (1.0 + std::cos (kPi * a));   // full below, none above
        }
        else if (n.type == SensHighShelf)
        {
            const double a = std::min (std::max ((x + w / 2.0) / w, 0.0), 1.0);
            shape = 0.5 * (1.0 - std::cos (kPi * a));   // none below, full above
        }
        else
        {
            const double s = w / 2.3548;
            shape = std::exp (-0.5 * (x / s) * (x / s));
        }
        off += (double) n.amt * shape;
    }
    return std::min (std::max (off, -100.0), 100.0);
}

//==============================================================================
class Engine::Builder : public juce::Thread
{
public:
    explicit Builder (Engine& e) : juce::Thread ("Tamer kernel builder"), engine (e) {}

    void run() override
    {
        while (! threadShouldExit())
        {
            engine.serviceKernels ([this] { return threadShouldExit(); });
            wait (30);
        }
    }

private:
    Engine& engine;
};

Engine::Engine() = default;

Engine::~Engine()
{
    stopBuilder();
    freeKernelSets();
}

// Waits until the builder has ended, however long that takes. With a time limit JUCE ends a thread by force when the
// time is up, and a thread that is killed while it starts or exits leaves Windows' loader lock behind, locked: no thread
// of the host can start or end from then on, and the host hangs. The wait is short: the builder is woken from its pause,
// looks at the request between two banks of a set (about 1 ms each) and runs at normal priority, so a busy computer does
// not keep it from getting there. (At the lowest priority it did: starting playback and closing a project took seconds.)
// kernelLock must not be held here.
void Engine::stopBuilder()
{
    if (builder != nullptr)
        builder->stopThread (-1);
    builder.reset();
}

void Engine::freeKernelSets()
{
    delete current.exchange (nullptr);
    for (auto& r : retired)
        delete r.set;
    retired.clear();
}

// Puts the set built for q in use; returns the set it replaced. kernelLock must be held.
KernelSet* Engine::swapInKernels (std::unique_ptr<KernelSet> ks, float q)
{
    kernelBuilds.fetch_add (1);
    builtQ = q;
    return current.exchange (ks.release(), std::memory_order_acq_rel);
}

float Engine::getKernelQ() const
{
    const juce::ScopedLock sl (kernelLock);
    return builtQ;
}

int Engine::getRetiredKernelSets() const
{
    const juce::ScopedLock sl (kernelLock);
    return (int) retired.size();
}

// Background builder (every 30 ms): builds the Q setParams asked for in real time. The wanted Q is read under the lock,
// so a Q that an offline setParams has replaced in the meantime is never built. shouldStop ends a build half way: then
// everything stays as it is.
void Engine::serviceKernels (const std::function<bool()>& shouldStop)
{
    const juce::ScopedLock sl (kernelLock);
    const float q = requestedQ.load();
    if (q != builtQ)
    {
        auto ks = makeKernels (grid, q, shouldStop);
        if (ks == nullptr)
            return;
        if (auto* old = swapInKernels (std::move (ks), q))   // a frame may be using it right now
            retired.push_back ({ old, framesDone.load (std::memory_order_acquire), juce::Time::getMillisecondCounterHiRes() });
    }

    // The audio thread only uses a set inside one frame and counts the frame when it is done with it. So once the count
    // has moved on since a set was replaced, the frame that may have been using it is over. With no audio running the
    // count stands still: then after a second, as before. (Keeping each set for a second held about 30 of them, over
    // 100 MB, while Q was automated in real time.)
    const double now = juce::Time::getMillisecondCounterHiRes();
    const juce::uint32 frames = framesDone.load (std::memory_order_acquire);
    for (auto it = retired.begin(); it != retired.end();)
    {
        if (it->frames != frames || now - it->ms > 1000.0)
        {
            delete it->set;
            it = retired.erase (it);
        }
        else
        {
            ++it;
        }
    }
}

//==============================================================================
void Engine::prepare (double sampleRate, int numChannels, const EngineParams& initial)
{
    stopBuilder();
    freeKernelSets();

    if (! (sampleRate > 0.0))   // a host that prepares before it knows the rate
        sampleRate = 44100.0;
    grid = makeGrid (sampleRate);
    numCh = juce::jlimit (1, kMaxChannels, numChannels);

    const int N = grid.N, H = grid.H, nb = grid.nb, G = grid.G;
    jassert (G <= kMaxGrid);

    int order = 0;
    while ((1 << order) < N)
        ++order;
    fft = std::make_unique<juce::dsp::FFT> (order);
    cepFft = std::make_unique<juce::dsp::FFT> (11);   // 2048

    for (int c = 0; c < kMaxChannels; ++c)
    {
        inFifo[c].assign ((size_t) H, 0.0f);
        inBuf[c].assign ((size_t) N, 0.0f);
        outAcc[c].assign ((size_t) N, 0.0f);
        outFifo[c].assign ((size_t) H, 0.0f);
        dryLine[c].assign ((size_t) N, 0.0f);
        fftBuf[c].assign ((size_t) (2 * N), 0.0f);
        P[c].assign ((size_t) nb, 0.0f);
        Rown[c].assign ((size_t) G, 0.0f);
        Rch[c].assign ((size_t) G, 0.0f);
        own[c].s.assign ((size_t) nb, 0.0f);
        own[c].r.assign ((size_t) G, 0.0f);
        scFifo[c].assign ((size_t) H, 0.0f);
        scInBuf[c].assign ((size_t) N, 0.0f);
        scLine[c].assign ((size_t) N, 0.0f);
        audBuf[c].assign ((size_t) (2 * N), 0.0f);
        audAcc[c].assign ((size_t) N, 0.0f);
        audFifo[c].assign ((size_t) H, 0.0f);
    }
    audMask.assign ((size_t) nb, 0.0f);
    audMaskFreq = audMaskWidth = -1.0f;
    scFft.assign ((size_t) (2 * N), 0.0f);
    shared.s.assign ((size_t) nb, 0.0f);
    shared.r.assign ((size_t) G, 0.0f);

    for (auto* v : { &Pmean, &Rb })
        v->assign ((size_t) nb, 0.0f);
    for (auto* v : { &Pg, &tmpG, &Sn, &sw0, &Snf, &Sw, &Rs, &dispPg, &W, &floorDb, &Tg })
        v->assign ((size_t) G, 0.0f);

    // harmonic guard (cepstrum) constants, as in tamer_dsp.harmonic_spacing
    // (never past the spectrum or the cepstrum buffer: below 8 kHz sample rate 4 kHz is above Nyquist)
    cepK = juce::jlimit (1, std::min (nb - 1, kCepN), (int) (kHgFmax / grid.df));
    LP.assign ((size_t) cepK, 0.0f);
    taper.resize ((size_t) cepK);
    for (int k = 0; k < cepK; ++k)
    {
        const double c = std::cos (0.5 * kPi * k / cepK);
        taper[(size_t) k] = (float) (c * c);
    }
    cep.assign ((size_t) (2 * kCepN), 0.0f);
    qmin = (int) std::floor (kCepN * grid.df / kHgF0Max);
    qmax = std::min ((int) std::ceil (kCepN * grid.df / kHgF0Min), kCepN / 2 - 1);

    params = initial;
    requestedQ.store (initial.q);
    current.store (makeKernels (grid, initial.q).release());
    kernelBuilds.store (0);   // counts the sets built after this first one
    {
        const juce::ScopedLock sl (kernelLock);
        builtQ = initial.q;
    }

    updateCoefficients();
    recomputeCurves();

    sMix.reset (sampleRate, 0.02);
    sGain.reset (sampleRate, 0.02);
    sBypass.reset (sampleRate, 0.02);
    sDelta.reset (sampleRate, 0.02);
    sAuto.reset (sampleRate, 0.05);
    sListen.reset (sampleRate, 0.02);
    sAud.reset (sampleRate, 0.02);
    sAud.setCurrentAndTargetValue (0.0f);
    sMix.setCurrentAndTargetValue (juce::jlimit (0.0f, 100.0f, initial.mix) / 100.0f);
    sGain.setCurrentAndTargetValue (juce::Decibels::decibelsToGain (initial.outputDb));
    sBypass.setCurrentAndTargetValue (initial.bypass ? 1.0f : 0.0f);
    sDelta.setCurrentAndTargetValue (initial.delta ? 1.0f : 0.0f);
    sAuto.setCurrentAndTargetValue (initial.autoGain ? 1.0f : 0.0f);
    sListen.setCurrentAndTargetValue (initial.sidechain && initial.scListen ? 1.0f : 0.0f);

    for (int c = 0; c < kMaxChannels; ++c)
    {
        kWeighting (sampleRate, agShelfD[c], agHpD[c]);
        agShelfM[c] = agShelfD[c];
        agHpM[c] = agHpD[c];
    }
    agA = 1.0 - std::exp (-(double) kAgBlock / (sampleRate * kAgTauS));

    prepared = true;
    reset();

    builder = std::make_unique<Builder> (*this);
    builder->startThread (juce::Thread::Priority::normal);   // (it sleeps unless Q has changed; see stopBuilder())
}

void Engine::reset() noexcept
{
    if (! prepared)
        return;

    for (int c = 0; c < kMaxChannels; ++c)
    {
        std::fill (inFifo[c].begin(), inFifo[c].end(), 0.0f);
        std::fill (inBuf[c].begin(), inBuf[c].end(), 0.0f);
        std::fill (outAcc[c].begin(), outAcc[c].end(), 0.0f);
        std::fill (outFifo[c].begin(), outFifo[c].end(), 0.0f);
        std::fill (dryLine[c].begin(), dryLine[c].end(), 0.0f);
        std::fill (scFifo[c].begin(), scFifo[c].end(), 0.0f);
        std::fill (scInBuf[c].begin(), scInBuf[c].end(), 0.0f);
        std::fill (scLine[c].begin(), scLine[c].end(), 0.0f);
        std::fill (own[c].r.begin(), own[c].r.end(), 0.0f);
        own[c].init = false;
        std::fill (audAcc[c].begin(), audAcc[c].end(), 0.0f);
        std::fill (audFifo[c].begin(), audFifo[c].end(), 0.0f);
    }
    std::fill (shared.r.begin(), shared.r.end(), 0.0f);
    shared.init = false;
    ownActive = false;
    anyFrame = false;
    audRunning = false;
    std::fill (redPeakAcc, redPeakAcc + kMaxGrid, 0.0f);
    fifoPos = 0;
    dryPos = 0;
    samplesSinceBuild = kLongSinceBuild;   // an offline Q change right after this lands on its block
    resetAutoGain();

    // nothing is left to fade from: the switches start where they are set
    for (auto* s : { &sMix, &sGain, &sBypass, &sDelta, &sAuto, &sListen })
        s->setCurrentAndTargetValue (s->getTargetValue());
    sAud.setCurrentAndTargetValue (0.0f);
    resetPending.store (false);
}

void Engine::resetAutoGain() noexcept
{
    for (int c = 0; c < kMaxChannels; ++c)
    {
        agShelfD[c].reset();
        agHpD[c].reset();
        agShelfM[c].reset();
        agHpM[c].reset();
    }
    agAccD = agAccM = agPD = agPM = 0.0;
    agGain = 1.0;
    agStep = 0.0;
    agTgtDb = 0.0;
    agCount = 0;
    agValid = false;
    agDisplayDb.store (0.0f);
}

void Engine::updateAutoGain() noexcept
{
    const double msD = agAccD / kAgBlock, msM = agAccM / kAgBlock;
    agAccD = agAccM = 0.0;
    agCount = 0;

    if (-0.691 + 10.0 * std::log10 (msD + 1e-30) > kAgGateLufs)   // ignore silence / room tone
    {
        agPD += agA * (msD - agPD);
        agPM += agA * (msM - agPM);
        agValid = true;
    }
    if (agValid && agPM > 0.0)
        agTgtDb = juce::jlimit (0.0, kAgMaxDb, 10.0 * std::log10 (agPD / agPM));

    agStep = (std::pow (10.0, agTgtDb / 20.0) - agGain) / kAgBlock;
    agDisplayDb.store ((float) (20.0 * std::log10 (agGain)));
}

void Engine::updateCoefficients() noexcept
{
    const double hopS = (double) grid.H / grid.fs;
    aa = (float) (1.0 - std::exp (-hopS / std::max ((double) params.attack, 0.01) * 1000.0));
    ar = (float) (1.0 - std::exp (-hopS / std::max ((double) params.release, 0.01) * 1000.0));
    detA = (float) std::exp (-hopS / kDetTauMs * 1000.0);
    depth = std::max (params.depth, 0.0f);
}

void Engine::recomputeCurves() noexcept
{
    for (int i = 0; i < grid.G; ++i)
    {
        const double f = grid.g[(size_t) i];
        W[(size_t) i] = (float) nodeWeightAt (f, params.nodes, kNumNodes);
        floorDb[(size_t) i] = (float) (params.thresh - params.slope * std::log2 (std::max (f, 20.0) / 1000.0));
        Tg[(size_t) i] = thresholdFromSensitivity ((float) ((double) params.sens
                                                             + sensOffsetAt (f, params.sensNodes, kNumSensNodes)));
    }
}

void Engine::setAudition (float freqHz, float widthOct) noexcept
{
    audFreq.store (juce::jlimit (20.0f, 20000.0f, freqHz));
    audWidth.store (juce::jlimit (0.1f, 4.0f, widthOct));
    audStampMs.store (juce::Time::getMillisecondCounter());
    audOn.store (true);
}

// Band-pass weights per FFT bin: 1 around the centre, raised-cosine skirts on a log-frequency axis,
// half amplitude at +- widthOct / 2.
void Engine::updateAuditionMask (float freqHz, float widthOct) noexcept
{
    audMaskFreq = freqHz;
    audMaskWidth = widthOct;
    const double h = 0.5 * (double) widthOct;
    for (int k = 0; k < grid.nb; ++k)
    {
        const double f = (double) k * grid.df;
        float m = 0.0f;
        if (f > 0.0)
        {
            const double x = std::abs (std::log2 (f / (double) freqHz));
            if (x <= 0.5 * h)
                m = 1.0f;
            else if (x < 1.5 * h)
                m = (float) (0.5 * (1.0 + std::cos (kPi * (x - 0.5 * h) / h)));
        }
        audMask[(size_t) k] = m;
    }
}

void Engine::setParams (const EngineParams& p, bool offline)
{
    bool coef = p.attack != params.attack || p.release != params.release || p.depth != params.depth;
    bool curves = p.thresh != params.thresh || p.slope != params.slope || p.sens != params.sens;
    for (int i = 0; i < kNumNodes; ++i)
        curves = curves || ! (p.nodes[i] == params.nodes[i]);
    for (int i = 0; i < kNumSensNodes; ++i)
        curves = curves || ! (p.sensNodes[i] == params.sensNodes[i]);

    if (offline && prepared)
    {
        // Non-realtime render: a new Q is built here, between two blocks (may allocate and wait for the builder: fine
        // offline), so where it lands depends on the audio alone and the same render twice is the same file. While Q
        // keeps moving (automation), a set is built at most once per latency of audio, with the newest value: about as
        // often as the background builder in real time (one set per 30 ms plus the build), and a fast bounce does not
        // spend most of its time building sets. The replaced set is freed at once: frames run inside process(), on
        // this thread, so none is using it.
        const juce::ScopedLock sl (kernelLock);
        if (p.q != builtQ && samplesSinceBuild >= grid.N)
        {
            delete swapInKernels (makeKernels (grid, p.q), p.q);
            samplesSinceBuild = 0;
        }
        requestedQ.store (builtQ);   // nothing for the background builder to do
    }
    else
    {
        requestedQ.store (p.q);      // the background builder picks it up
    }

    params = p;

    if (coef)
        updateCoefficients();
    if (curves)
        recomputeCurves();

    sMix.setTargetValue (juce::jlimit (0.0f, 100.0f, p.mix) / 100.0f);
    sGain.setTargetValue (juce::Decibels::decibelsToGain (p.outputDb));
    sBypass.setTargetValue (p.bypass ? 1.0f : 0.0f);
    sDelta.setTargetValue (p.delta ? 1.0f : 0.0f);
    sAuto.setTargetValue (p.autoGain ? 1.0f : 0.0f);
    sListen.setTargetValue (p.sidechain && p.scListen ? 1.0f : 0.0f);
}

//==============================================================================
void Engine::process (float* const* ch, int numChannels, int numSamples,
                      const float* const* sc, int numScChannels) noexcept
{
    if (! prepared || numChannels <= 0)
        return;

    const int H = grid.H, N = grid.N;
    const int nC = std::min (numChannels, numCh);
    const bool stereo = numCh == 2;
    const int nSc = sc != nullptr ? std::min (numScChannels, kMaxChannels) : 0;

    if (resetPending.exchange (false))
        reset();
    samplesSinceBuild = (int) std::min<juce::int64> ((juce::int64) samplesSinceBuild + numSamples, kLongSinceBuild);

    // Band Listen: on while the editor keeps asking for it
    {
        const juce::uint32 stamp = audStampMs.load();              // read before the clock: now >= stamp
        const juce::uint32 now = juce::Time::getMillisecondCounter();
        audWanted = audOn.load() && (now - stamp) < 300u;
    }
    sAud.setTargetValue (audWanted ? 1.0f : 0.0f);

    for (int i = 0; i < numSamples; ++i)
    {
        const float a = ch[0][i];
        const float b = stereo ? (nC > 1 ? ch[1][i] : a) : 0.0f;

        // the frames work on L/R or Mid/Side (see processFrame); everything outside them stays L/R,
        // so switching the stereo mode while audio runs cannot leave half-converted samples behind
        inFifo[0][(size_t) fifoPos] = a;
        if (stereo)
            inFifo[1][(size_t) fifoPos] = b;

        // sidechain mapped onto the main layout (mono into stereo feeds both, stereo into mono is summed)
        float s0 = 0.0f, s1 = 0.0f;
        if (nSc > 0)
        {
            const float sa = sc[0][i];
            const float sb = nSc > 1 ? sc[1][i] : sa;
            if (stereo)
            {
                s0 = sa;
                s1 = sb;
            }
            else
            {
                s0 = nSc > 1 ? 0.5f * (sa + sb) : sa;
            }
        }
        scFifo[0][(size_t) fifoPos] = s0;
        if (stereo)
            scFifo[1][(size_t) fifoPos] = s1;

        const float w0 = outFifo[0][(size_t) fifoPos];
        const float w1 = stereo ? outFifo[1][(size_t) fifoPos] : 0.0f;
        const float u0 = audFifo[0][(size_t) fifoPos];
        const float u1 = stereo ? audFifo[1][(size_t) fifoPos] : 0.0f;

        const float d0 = dryLine[0][(size_t) dryPos];
        const float d1 = stereo ? dryLine[1][(size_t) dryPos] : 0.0f;
        dryLine[0][(size_t) dryPos] = a;
        if (stereo)
            dryLine[1][(size_t) dryPos] = b;
        const float l0 = scLine[0][(size_t) dryPos];   // sidechain delayed like the dry path (Listen)
        const float l1 = stereo ? scLine[1][(size_t) dryPos] : 0.0f;
        scLine[0][(size_t) dryPos] = s0;
        if (stereo)
            scLine[1][(size_t) dryPos] = s1;
        if (++dryPos == N)
            dryPos = 0;

        const float mix = sMix.getNextValue();
        const float gain = sGain.getNextValue();
        const float byp = sBypass.getNextValue();
        const float del = sDelta.getNextValue();
        const float autoBlend = sAuto.getNextValue();
        const float lis = sListen.getNextValue();
        const float aud = sAud.getNextValue();

        const float m0 = (1.0f - mix) * d0 + mix * w0;
        const float m1 = stereo ? (1.0f - mix) * d1 + mix * w1 : 0.0f;

        // auto-gain estimator (always running, so switching it on is immediately right)
        {
            const double kd0 = agHpD[0].process (agShelfD[0].process ((double) d0));
            const double km0 = agHpM[0].process (agShelfM[0].process ((double) m0));
            agAccD += kd0 * kd0;
            agAccM += km0 * km0;
            if (stereo)
            {
                const double kd1 = agHpD[1].process (agShelfD[1].process ((double) d1));
                const double km1 = agHpM[1].process (agShelfM[1].process ((double) m1));
                agAccD += kd1 * kd1;
                agAccM += km1 * km1;
            }
        }
        const float agNow = (float) agGain;
        agGain += agStep;
        if (++agCount == kAgBlock)
            updateAutoGain();
        const float ag = 1.0f + (agNow - 1.0f) * autoBlend;

        // Band Listen with Delta on is the band of what Delta plays (the removed part, scaled by Mix like Delta)
        const float audGain = gain * (1.0f + (mix - 1.0f) * del);

        auto combine = [&] (float d, float w, float m, float l, float u) noexcept
        {
            const float normal = m * ag * gain;
            const float removed = mix * (d - w) * gain;
            float o = normal + (removed - normal) * del;
            o += (l - o) * lis;              // sidechain Listen
            o += (u * audGain - o) * aud;    // Band Listen
            return o + (d - o) * byp;        // bypass wins over everything
        };

        ch[0][i] = combine (d0, w0, m0, l0, u0);
        if (nC > 1)
            ch[1][i] = combine (d1, w1, m1, l1, u1);

        if (++fifoPos == H)
        {
            fifoPos = 0;
            processFrame();
        }
    }
}

void Engine::processFrame() noexcept
{
    const KernelSet* ks = current.load (std::memory_order_acquire);
    if (ks == nullptr)
        return;

    const int N = grid.N, H = grid.H, nb = grid.nb, G = grid.G;
    const float ps = (float) grid.pscale;
    const bool useSc = params.sidechain;
    // Mid/Side is applied to the windowed frame here and undone after the inverse transform, so every
    // frame is converted and converted back with the same setting and the buffers around it stay L/R
    const bool ms = params.midSide && numCh == 2;

    for (int c = 0; c < numCh; ++c)
    {
        float* ib = inBuf[c].data();
        std::memmove (ib, ib + H, sizeof (float) * (size_t) (N - H));
        std::memcpy (ib + (N - H), inFifo[c].data(), sizeof (float) * (size_t) H);
        float* sb = scInBuf[c].data();
        std::memmove (sb, sb + H, sizeof (float) * (size_t) (N - H));
        std::memcpy (sb + (N - H), scFifo[c].data(), sizeof (float) * (size_t) H);
    }

    for (int c = 0; c < numCh; ++c)
    {
        float* fb = fftBuf[c].data();
        if (ms)
        {
            const float* l = inBuf[0].data();
            const float* r = inBuf[1].data();
            const float sign = c == 0 ? 1.0f : -1.0f;
            for (int k = 0; k < N; ++k)
                fb[k] = 0.5f * (l[k] + sign * r[k]) * grid.win[(size_t) k];
        }
        else
        {
            const float* ib = inBuf[c].data();
            for (int k = 0; k < N; ++k)
                fb[k] = ib[k] * grid.win[(size_t) k];
        }
        std::fill (fb + N, fb + 2 * N, 0.0f);
        fft->performRealOnlyForwardTransform (fb, true);

        // detection input: this channel, or the sidechain's matching channel
        const float* src = fb;
        if (useSc)
        {
            float* tb = scFft.data();
            if (ms)
            {
                const float* l = scInBuf[0].data();
                const float* r = scInBuf[1].data();
                const float sign = c == 0 ? 1.0f : -1.0f;
                for (int k = 0; k < N; ++k)
                    tb[k] = 0.5f * (l[k] + sign * r[k]) * grid.win[(size_t) k];
            }
            else
            {
                const float* sb = scInBuf[c].data();
                for (int k = 0; k < N; ++k)
                    tb[k] = sb[k] * grid.win[(size_t) k];
            }
            std::fill (tb + N, tb + 2 * N, 0.0f);
            fft->performRealOnlyForwardTransform (tb, true);
            src = tb;
        }

        float* Pc = P[c].data();
        for (int k = 0; k < nb; ++k)
        {
            const float re = src[2 * k], im = src[2 * k + 1];
            Pc[k] = (re * re + im * im) * ps;
        }
    }

    if (numCh == 1)
        std::copy (P[0].begin(), P[0].end(), Pmean.begin());
    else
        for (int k = 0; k < nb; ++k)
            Pmean[(size_t) k] = 0.5f * (P[0][(size_t) k] + P[1][(size_t) k]);

    detect (shared, Pmean.data(), Rs.data(), *ks);
    std::copy (Pg.begin(), Pg.end(), dispPg.begin());

    const float link = juce::jlimit (0.0f, 100.0f, params.link) / 100.0f;
    const bool useOwn = numCh == 2 && link < 1.0f;

    // Link lowered from 100 % while audio runs: the per-channel detectors take over from where the shared
    // one is now (they were not running, what they last held belongs to some earlier passage).
    // From the very first frame they simply start on their own channel, like the shared one.
    if (useOwn && ! ownActive && anyFrame)
    {
        for (int c = 0; c < numCh; ++c)
        {
            own[c].s = shared.s;      // same sizes: no allocation
            own[c].r = shared.r;
            own[c].init = shared.init;
        }
    }
    const bool seeded = useOwn && ! ownActive && anyFrame;
    ownActive = useOwn;
    anyFrame = true;

    for (int c = 0; c < numCh; ++c)
    {
        if (useOwn && ! seeded)
        {
            detect (own[c], P[c].data(), Rown[c].data(), *ks);
            for (int i = 0; i < G; ++i)
                Rch[c][(size_t) i] = link * Rs[(size_t) i] + (1.0f - link) * Rown[c][(size_t) i];
        }
        else
        {
            std::copy (Rs.begin(), Rs.end(), Rch[c].begin());
        }
    }

    // Process: only one channel is cut, the other passes through the same transform untouched
    const int target = numCh == 2 ? juce::jlimit (0, 2, params.target) : 0;
    if (target != 0)
        std::fill (Rch[(size_t) (2 - target)].begin(), Rch[(size_t) (2 - target)].end(), 0.0f);

    // Band Listen: a second output made from the same frames, the normal output is computed as always
    const bool audNow = audWanted || sAud.getCurrentValue() > 0.0f;
    if (audNow)
    {
        const float af = audFreq.load(), aw = audWidth.load();
        if (af != audMaskFreq || aw != audMaskWidth)
            updateAuditionMask (af, aw);
    }
    else if (audRunning)
    {
        for (int c = 0; c < numCh; ++c)
        {
            std::fill (audAcc[c].begin(), audAcc[c].end(), 0.0f);
            std::fill (audFifo[c].begin(), audFifo[c].end(), 0.0f);
        }
    }
    audRunning = audNow;
    const bool audRemoved = params.delta;

    constexpr float dbToNep = 0.11512925464970229f;   // ln(10) / 20
    for (int c = 0; c < numCh; ++c)
    {
        grid.B.mul (Rch[c].data(), Rb.data());
        float* fb = fftBuf[c].data();
        float* ab = audBuf[c].data();
        if (audNow)
        {
            for (int k = 0; k < nb; ++k)
            {
                const float g = std::exp (-Rb[(size_t) k] * dbToNep);
                const float m = audMask[(size_t) k] * (audRemoved ? 1.0f - g : 1.0f);
                ab[2 * k] = fb[2 * k] * m;
                ab[2 * k + 1] = fb[2 * k + 1] * m;
                fb[2 * k] *= g;
                fb[2 * k + 1] *= g;
            }
            fft->performRealOnlyInverseTransform (ab);
        }
        else
        {
            for (int k = 0; k < nb; ++k)
            {
                const float g = std::exp (-Rb[(size_t) k] * dbToNep);
                fb[2 * k] *= g;
                fb[2 * k + 1] *= g;
            }
        }
        fft->performRealOnlyInverseTransform (fb);
    }

    if (ms)
    {
        auto decode = [N] (float* m, float* s) noexcept
        {
            for (int k = 0; k < N; ++k)
            {
                const float l = m[k] + s[k], r = m[k] - s[k];
                m[k] = l;
                s[k] = r;
            }
        };
        decode (fftBuf[0].data(), fftBuf[1].data());
        if (audNow)
            decode (audBuf[0].data(), audBuf[1].data());
    }

    auto overlapAdd = [this, N, H] (const float* frame, std::vector<float>& accV, std::vector<float>& fifo) noexcept
    {
        float* acc = accV.data();
        for (int k = 0; k < N; ++k)
            acc[k] += frame[k] * grid.win[(size_t) k];
        for (int k = 0; k < H; ++k)
            fifo[(size_t) k] = acc[k] * kOlaNorm;
        std::memmove (acc, acc + H, sizeof (float) * (size_t) (N - H));
        std::fill (acc + (N - H), acc + N, 0.0f);
    };
    for (int c = 0; c < numCh; ++c)
    {
        overlapAdd (fftBuf[c].data(), outAcc[c], outFifo[c]);
        if (audNow)
            overlapAdd (audBuf[c].data(), audAcc[c], audFifo[c]);
    }

    // display: spectrum, reduction now, and the largest reduction of every frame since the GUI last looked
    // (the GUI only ever sees the newest frame, short cuts between two of its ticks would be lost). The sum starts
    // again only when the GUI has fetched the newest frame: if it fetched an older one, the frames after that one
    // stay in (a frame may be counted twice, which a maximum does not mind, but none is dropped).
    if (fetchedSeq.load (std::memory_order_acquire) == publishedSeq)
        std::fill (redPeakAcc, redPeakAcc + kMaxGrid, 0.0f);
    auto& f = disp.writeSlot();
    f.G = G;
    for (int i = 0; i < G; ++i)
    {
        f.freq[i] = (float) grid.g[(size_t) i];
        f.specDb[i] = 10.0f * std::log10 (dispPg[(size_t) i] + kEps);
        float r;
        if (target != 0)
            r = Rch[(size_t) (target - 1)][(size_t) i];
        else if (numCh == 2)
            r = std::max (Rch[0][(size_t) i], Rch[1][(size_t) i]);   // with Link below 100 % the channels differ
        else
            r = Rch[0][(size_t) i];
        f.redDb[i] = r;
        redPeakAcc[i] = std::max (redPeakAcc[i], r);
        f.redPeakDb[i] = redPeakAcc[i];
    }
    f.seq = ++publishedSeq;
    disp.publish();

    framesDone.fetch_add (1, std::memory_order_release);   // done with ks (see serviceKernels)
}

int Engine::bankIndex (const float* Pin, const KernelSet& ks) noexcept
{
    const int K = cepK;
    double sum = 0.0;
    for (int k = 0; k < K; ++k)
    {
        const float v = std::log (Pin[k + 1] + 1e-12f);
        LP[(size_t) k] = v;
        sum += v;
    }
    const float mean = (float) (sum / K);

    std::fill (cep.begin(), cep.end(), 0.0f);
    for (int k = 0; k < K; ++k)
        cep[(size_t) (2 * k)] = (LP[(size_t) k] - mean) * taper[(size_t) k];
    cepFft->performRealOnlyInverseTransform (cep.data());

    int best = qmin;
    float pk = cep[(size_t) qmin];
    for (int q = qmin + 1; q <= qmax; ++q)
    {
        if (cep[(size_t) q] > pk)
        {
            pk = cep[(size_t) q];
            best = q;
        }
    }

    float need = 0.0f;
    if (pk > kHgThr)
        need = kHgK * (float) (kCepN * grid.df / (double) std::max (best, 1));

    const int nBank = (int) ks.sigBank.size();
    int idx = 0;
    while (idx < nBank && ks.sigBank[(size_t) idx] < (double) need)
        ++idx;
    return std::min (idx, nBank - 1);
}

void Engine::detect (Detector& d, const float* Pin, float* Rout, const KernelSet& ks) noexcept
{
    const int nb = grid.nb, G = grid.G;

    if (! d.init)
    {
        std::copy (Pin, Pin + nb, d.s.begin());
        d.init = true;
    }
    else
    {
        for (int k = 0; k < nb; ++k)
            d.s[(size_t) k] = detA * d.s[(size_t) k] + (1.0f - detA) * Pin[k];
    }

    const int b = bankIndex (Pin, ks);

    grid.A.mul (d.s.data(), Pg.data());
    ks.Kn[(size_t) b].mul (Pg.data(), tmpG.data());
    for (int i = 0; i < G; ++i)
        Sn[(size_t) i] = 10.0f * std::log10 (tmpG[(size_t) i] + kEps);
    ks.Kw[(size_t) b].mul (Sn.data(), sw0.data());
    for (int i = 0; i < G; ++i)
        Snf[(size_t) i] = std::max (Sn[(size_t) i], sw0[(size_t) i] - kValleyDb);
    ks.Kw[(size_t) b].mul (Snf.data(), Sw.data());

    for (int i = 0; i < G; ++i)
    {
        const float E = Sn[(size_t) i] - Sw[(size_t) i];
        const float Epos = std::max (E, 0.0f);
        const float u = juce::jlimit (0.0f, 1.0f, (E - Tg[(size_t) i]) / kRampDb);
        float R = std::min (depth * u * u * (3.0f - 2.0f * u), Epos);
        float fl = juce::jlimit (0.0f, 1.0f, (Sn[(size_t) i] - floorDb[(size_t) i]) / kFloorRampDb);
        fl = fl * fl * (3.0f - 2.0f * fl);
        R = std::min (R * W[(size_t) i] * fl, Epos);

        float& r = d.r[(size_t) i];
        r += (R - r) * (R > r ? aa : ar);
        Rout[i] = r;
    }
}

bool Engine::fetchDisplay (DisplayFrame& out) noexcept
{
    if (! disp.fetch())
        return false;
    out = disp.readSlot();
    fetchedSeq.store (out.seq, std::memory_order_release);   // the frames up to this one have been seen
    return true;
}

} // namespace tamer
