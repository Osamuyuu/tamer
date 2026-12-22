// Frequency grid + sparse smoothing kernels. Line-by-line port of proto/tamer_dsp.py
// (make_grid, lin_to_grid_matrix, grid_to_lin_matrix, gauss_smooth_matrix(_warped), sigma bank).
#pragma once

#include <functional>
#include <memory>
#include <vector>

namespace tamer
{

struct CSR
{
    int rows = 0, cols = 0;
    std::vector<int> start;   // rows + 1
    std::vector<int> col;
    std::vector<float> val;

    void mul (const float* x, float* y) const noexcept
    {
        for (int r = 0; r < rows; ++r)
        {
            double acc = 0.0;
            for (int k = start[(size_t) r]; k < start[(size_t) r + 1]; ++k)
                acc += (double) val[(size_t) k] * (double) x[col[(size_t) k]];
            y[r] = (float) acc;
        }
    }
};

struct Grid
{
    double fs = 0.0, df = 0.0, pscale = 0.0;
    int N = 0, H = 0, nb = 0, G = 0;
    std::vector<double> binF, g;
    std::vector<float> win;          // periodic Hann
    CSR A;                           // bins -> grid (cell average)
    CSR B;                           // grid -> bins (linear interpolation)
};

struct KernelSet
{
    float q = 0.0f;
    std::vector<double> sigBank;     // narrow-sigma floors (Hz), harmonic guard banks
    std::vector<CSR> Kn, Kw;         // narrow (Hz Gaussian) / wide (log-frequency Gaussian)
};

int fftSizeFor (double fs) noexcept;
Grid makeGrid (double fs);
/** A set takes 5 to 20 ms. shouldStop is asked before each of its 5 to 15 banks; when it says yes, nullptr comes back. */
std::unique_ptr<KernelSet> makeKernels (const Grid& grid, float q, const std::function<bool()>& shouldStop = {});

} // namespace tamer
