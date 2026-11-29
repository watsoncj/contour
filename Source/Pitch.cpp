#include "Pitch.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace contour
{

namespace
{
constexpr double pi = 3.14159265358979323846;

/** The lag near `period` at which the waveform around `m` best repeats. */
int bestLag (const float* x, int n, int m, float period)
{
    const int w = std::max (8, (int) std::lround (period));
    const int a = std::max (0, m - w / 2);
    const int lo = std::max (4, (int) std::floor (period * 0.8f));
    const int hi = (int) std::ceil (period * 1.25f);

    int best = (int) std::lround (period);
    double bestScore = -1.0e30;

    for (int lag = lo; lag <= hi; ++lag)
    {
        if (a + lag + w > n)
            break;

        double dot = 0, energy = 1.0e-12;
        for (int j = 0; j < w; ++j)
        {
            const double c = x[a + lag + j];
            dot += (double) x[a + j] * c;
            energy += c * c;
        }

        const double score = dot / std::sqrt (energy);
        if (score > bestScore)
        {
            bestScore = score;
            best = lag;
        }
    }

    return best;
}

/** The strongest peak roughly one period after `m`, to lock the marks onto a pulse. */
int nextPeak (const float* x, int n, int m, float period)
{
    const int lo = m + (int) (period * 0.5f), hi = std::min (n, m + (int) (period * 1.5f));
    int best = m + (int) std::lround (period);
    float bestValue = -1.0f;

    for (int i = lo; i < hi; ++i)
    {
        if (std::abs (x[i]) > bestValue)
        {
            bestValue = std::abs (x[i]);
            best = i;
        }
    }

    return best;
}
} // namespace

std::vector<float> psolaShift (const float* x, int n, double sr, const PitchQuery& query)
{
    std::vector<float> out ((size_t) std::max (0, n), 0.0f);
    if (n <= 0)
        return out;

    // ---- 1. pitch marks: one per period where voiced, every 4 ms elsewhere
    const int unvoicedStep = std::max (16, (int) (sr / 250.0));
    std::vector<int> marks;
    std::vector<uint8_t> voiced;
    bool wasVoiced = false;

    for (int m = 0; m < n;)
    {
        float period = 0, semis = 0;
        const bool v = query (m, period, semis) && period >= 8.0f && period < (float) n;
        marks.push_back (m);
        voiced.push_back (v ? 1 : 0);

        int next = m + unvoicedStep;
        if (v)
            next = wasVoiced ? m + bestLag (x, n, m, period) : nextPeak (x, n, m, period);

        wasVoiced = v;
        m = std::max (m + 8, next);
    }

    const int count = (int) marks.size();
    auto left = [&] (int k) { return k > 0 ? marks[(size_t) k] - marks[(size_t) k - 1] : (count > 1 ? marks[1] - marks[0] : unvoicedStep); };
    auto right = [&] (int k) { return k + 1 < count ? marks[(size_t) k + 1] - marks[(size_t) k] : left (k); };

    // ---- 2. overlap-add the grains at the new spacing
    double t = 0;
    int k = 0;

    while (t < (double) n)
    {
        while (k + 1 < count && std::abs (marks[(size_t) k + 1] - t) <= std::abs (marks[(size_t) k] - t))
            ++k;

        float period = 0, semis = 0;
        const bool shiftHere = query (std::min (n - 1, (int) t), period, semis) && voiced[(size_t) k] && semis != 0.0f;
        const double ratio = shiftHere ? std::pow (2.0, (double) semis / 12.0) : 1.0;
        const float gain = (float) (1.0 / std::sqrt (ratio));

        const int mark = marks[(size_t) k];
        const int l = left (k), r = right (k);

        // Grains go down at fractional positions (rounding them to whole samples
        // would jitter the pitch), reading the source between samples to match.
        for (int o = std::max (0, (int) std::ceil (t - l)); o < n; ++o)
        {
            const double u = (double) o - t; // position within the grain
            if (u >= (double) r)
                break;

            const double sp = (double) mark + u;
            const int i0 = (int) std::floor (sp);
            if (i0 < 0 || i0 + 1 >= n)
                continue;

            const double frac = sp - i0;
            const double sample = (1.0 - frac) * x[i0] + frac * x[i0 + 1];
            const double w = u < 0 ? 0.5 - 0.5 * std::cos (pi * (u + l) / l)
                                   : 0.5 + 0.5 * std::cos (pi * u / r);
            out[(size_t) o] += (float) (w * sample) * gain;
        }

        t += (double) r / ratio;

        // Where nothing is being shifted, drift back onto the original marks so
        // the output lines up with the source again by the end of the segment.
        if (! voiced[(size_t) k] && k + 1 < count)
            t += 0.25 * ((double) marks[(size_t) k + 1] - t);
    }

    return out;
}

} // namespace contour
