#include "DspKernels.h"

#include <algorithm>
#include <cmath>

namespace tamer
{

static constexpr double kPi = 3.14159265358979323846;

int fftSizeFor (double fs) noexcept
{
    if (fs <= 50000.0)  return 2048;
    if (fs <= 100000.0) return 4096;
    return 8192;
}

static std::vector<double> makeGridFreqs (double fs, int N, int octRes = 48)
{
    const double df = fs / N, nyq = fs / 2.0;
    const double stepRatio = std::pow (2.0, 1.0 / octRes) - 1.0;
    std::vector<double> f { 0.0 };

    for (;;)
    {
        const double nxt = f.back() + std::max (df, f.back() * stepRatio);
        if (nxt >= nyq - 0.5 * df)
            break;
        f.push_back (nxt);
    }

    f.push_back (nyq);
    return f;
}

static std::vector<double> cellEdges (const std::vector<double>& g)
{
    std::vector<double> e (g.size() + 1);
    e[0] = g[0];
    for (size_t i = 1; i < g.size(); ++i)
        e[i] = 0.5 * (g[i] + g[i - 1]);
    e[g.size()] = g.back();
    return e;
}

static int lowerIdx (const std::vector<double>& a, double v)   // numpy searchsorted side="left"
{
    return (int) (std::lower_bound (a.begin(), a.end(), v) - a.begin());
}

static int upperIdx (const std::vector<double>& a, double v)   // numpy searchsorted side="right"
{
    return (int) (std::upper_bound (a.begin(), a.end(), v) - a.begin());
}

struct Triplets
{
    std::vector<std::vector<std::pair<int, double>>> rows;

    CSR toCSR (int nCols) const
    {
        CSR m;
        m.rows = (int) rows.size();
        m.cols = nCols;
        m.start.assign ((size_t) m.rows + 1, 0);
        for (int r = 0; r < m.rows; ++r)
        {
            m.start[(size_t) r + 1] = m.start[(size_t) r] + (int) rows[(size_t) r].size();
            for (auto& e : rows[(size_t) r])
            {
                m.col.push_back (e.first);
                m.val.push_back ((float) e.second);
            }
        }
        return m;
    }
};

static CSR linToGrid (const std::vector<double>& binF, const std::vector<double>& g)
{
    const auto e = cellEdges (g);
    const int G = (int) g.size(), nb = (int) binF.size();
    Triplets t;
    t.rows.resize ((size_t) G);

    for (int i = 0; i < G; ++i)
    {
        const double lo = e[(size_t) i], hi = e[(size_t) i + 1];
        std::vector<int> sel;
        for (int k = 0; k < nb; ++k)
        {
            const double f = binF[(size_t) k];
            const bool inside = (i == G - 1) ? (f >= lo && f <= hi) : (f >= lo && f < hi);
            if (inside)
                sel.push_back (k);
        }
        if (sel.empty())
        {
            int best = 0;
            double bd = std::abs (binF[0] - g[(size_t) i]);
            for (int k = 1; k < nb; ++k)
            {
                const double d = std::abs (binF[(size_t) k] - g[(size_t) i]);
                if (d < bd) { bd = d; best = k; }
            }
            sel.push_back (best);
        }
        for (int k : sel)
            t.rows[(size_t) i].push_back ({ k, 1.0 / (double) sel.size() });
    }
    return t.toCSR (nb);
}

static CSR gridToLin (const std::vector<double>& binF, const std::vector<double>& g)
{
    const int G = (int) g.size();
    Triplets t;
    t.rows.resize (binF.size());

    for (size_t k = 0; k < binF.size(); ++k)
    {
        const double f = binF[k];
        int j = upperIdx (g, f) - 1;
        j = std::min (std::max (j, 0), G - 2);
        double tt = (f - g[(size_t) j]) / (g[(size_t) j + 1] - g[(size_t) j]);
        tt = std::min (std::max (tt, 0.0), 1.0);
        t.rows[k].push_back ({ j, 1.0 - tt });
        t.rows[k].push_back ({ j + 1, tt });
    }
    return t.toCSR (G);
}

static CSR gaussHz (const std::vector<double>& g, const std::vector<double>& sig)
{
    const auto e = cellEdges (g);
    const int G = (int) g.size();
    std::vector<double> width ((size_t) G);
    for (int i = 0; i < G; ++i)
    {
        width[(size_t) i] = e[(size_t) i + 1] - e[(size_t) i];
        if (width[(size_t) i] <= 0.0)
            width[(size_t) i] = 1e-9;
    }

    Triplets t;
    t.rows.resize ((size_t) G);
    for (int i = 0; i < G; ++i)
    {
        const double s = sig[(size_t) i];
        const int j0 = lowerIdx (g, g[(size_t) i] - 3.0 * s);
        const int j1 = upperIdx (g, g[(size_t) i] + 3.0 * s);
        double sum = 0.0;
        std::vector<std::pair<int, double>> row;
        for (int j = j0; j < j1; ++j)
        {
            const double d = (g[(size_t) j] - g[(size_t) i]) / s;
            const double w = std::exp (-0.5 * d * d) * width[(size_t) j];
            row.push_back ({ j, w });
            sum += w;
        }
        for (auto& r : row)
            r.second /= sum;
        t.rows[(size_t) i] = std::move (row);
    }
    return t.toCSR (G);
}

static constexpr double kWarpHz = 50.0;

static CSR gaussWarped (const std::vector<double>& g, const std::vector<double>& sig)
{
    const int G = (int) g.size();
    std::vector<double> z ((size_t) G), sz ((size_t) G);
    for (int i = 0; i < G; ++i)
    {
        z[(size_t) i] = std::log2 (g[(size_t) i] + kWarpHz);
        sz[(size_t) i] = sig[(size_t) i] / ((g[(size_t) i] + kWarpHz) * std::log (2.0));
    }
    const auto e = cellEdges (z);
    std::vector<double> width ((size_t) G);
    for (int i = 0; i < G; ++i)
    {
        width[(size_t) i] = e[(size_t) i + 1] - e[(size_t) i];
        if (width[(size_t) i] <= 0.0)
            width[(size_t) i] = 1e-12;
    }

    Triplets t;
    t.rows.resize ((size_t) G);
    for (int i = 0; i < G; ++i)
    {
        const int j0 = lowerIdx (z, z[(size_t) i] - 3.0 * sz[(size_t) i]);
        const int j1 = upperIdx (z, z[(size_t) i] + 3.0 * sz[(size_t) i]);
        double sum = 0.0;
        std::vector<std::pair<int, double>> row;
        for (int j = j0; j < j1; ++j)
        {
            const double d = (z[(size_t) j] - z[(size_t) i]) / sz[(size_t) i];
            const double w = std::exp (-0.5 * d * d) * width[(size_t) j];
            row.push_back ({ j, w });
            sum += w;
        }
        for (auto& r : row)
            r.second /= sum;
        t.rows[(size_t) i] = std::move (row);
    }
    return t.toCSR (G);
}

Grid makeGrid (double fs)
{
    Grid gr;
    gr.fs = fs;
    gr.N = fftSizeFor (fs);
    gr.H = gr.N / 4;
    gr.nb = gr.N / 2 + 1;
    gr.df = fs / gr.N;

    gr.binF.resize ((size_t) gr.nb);
    for (int k = 0; k < gr.nb; ++k)
        gr.binF[(size_t) k] = k * fs / gr.N;

    gr.win.resize ((size_t) gr.N);
    double wsum = 0.0;
    for (int n = 0; n < gr.N; ++n)
    {
        const double w = 0.5 - 0.5 * std::cos (2.0 * kPi * n / gr.N);
        gr.win[(size_t) n] = (float) w;
        wsum += w;
    }
    gr.pscale = (2.0 / wsum) * (2.0 / wsum);

    gr.g = makeGridFreqs (fs, gr.N);
    gr.G = (int) gr.g.size();
    gr.A = linToGrid (gr.binF, gr.g);
    gr.B = gridToLin (gr.binF, gr.g);
    return gr;
}

std::unique_ptr<KernelSet> makeKernels (const Grid& grid, float q, const std::function<bool()>& shouldStop)
{
    auto ks = std::make_unique<KernelSet>();
    ks->q = q;
    const double s = std::min (std::max ((double) q, 0.0), 100.0) / 100.0;

    // sigma bank (harmonic guard): base * 1.2^k until >= 450 Hz
    ks->sigBank.push_back (250.0 * std::pow (0.16, s));
    while (ks->sigBank.back() < 450.0)
        ks->sigBank.push_back (ks->sigBank.back() * 1.2);

    const double b = (1.0 / 3.0) * std::pow (1.0 / 8.0, s);     // narrow FWHM (octaves)
    const double bw = std::pow (2.0, b / 2.0) - std::pow (2.0, -b / 2.0);
    const double ww = std::pow (2.0, 0.5) - std::pow (2.0, -0.5);
    const size_t G = (size_t) grid.G;

    for (double sfl : ks->sigBank)
    {
        if (shouldStop != nullptr && shouldStop())
            return nullptr;
        std::vector<double> sn (G), sw (G);
        for (size_t i = 0; i < G; ++i)
        {
            const double f = std::max (grid.g[i], 1.0);
            sn[i] = std::max (f * bw / 2.3548, sfl);
            sw[i] = std::max (f * ww / 2.3548, 2.5 * sn[i]);
        }
        ks->Kn.push_back (gaussHz (grid.g, sn));
        ks->Kw.push_back (gaussWarped (grid.g, sw));
    }
    return ks;
}

} // namespace tamer
