#include "Analysis.h"

#include <algorithm>

namespace contour
{

FrameAnalyzer::FrameAnalyzer (double sr) : sampleRate (sr)
{
    const int scale = sr > 100000.0 ? 4 : (sr > 50000.0 ? 2 : 1);
    hop = 256 * scale;
    core = 1024 * scale;
    window = 4096 * scale;

    auto orderOf = [] (int size)
    {
        int order = 0;
        while ((1 << order) < size)
            ++order;
        return order;
    };

    yinFft = std::make_unique<juce::dsp::FFT> (orderOf (window));
    fluxFft = std::make_unique<juce::dsp::FFT> (orderOf (core));

    a.assign ((size_t) window * 2, 0.0f);
    b.assign ((size_t) window * 2, 0.0f);
    fluxBuf.assign ((size_t) core * 2, 0.0f);
    energy.assign ((size_t) window + 1, 0.0);

    hann.resize ((size_t) core);
    for (int i = 0; i < core; ++i)
        hann[(size_t) i] = 0.5f - 0.5f * std::cos (juce::MathConstants<float>::twoPi * (float) i / (float) core);

    // Measure the forward+inverse gain so the correlation is scaled correctly
    // whichever FFT backend JUCE picked.
    a[0] = 1.0f;
    yinFft->performRealOnlyForwardTransform (a.data());
    yinFft->performRealOnlyInverseTransform (a.data());
    roundTrip = std::abs (a[0]) > 1.0e-9f ? 1.0f / a[0] : 1.0f;

    tauMin = std::max (2, (int) (sr / 1600.0));
    tauMax = std::min ((window - core) / 2 - 4, (int) (sr / 45.0));
    df.assign ((size_t) tauMax + 3, 1.0f);
}

void FrameAnalyzer::magnitudes (const float* x, std::vector<float>& mag)
{
    const float* src = x + (window - core) / 2;

    for (int i = 0; i < core; ++i)
        fluxBuf[(size_t) i] = src[i] * hann[(size_t) i];
    std::fill (fluxBuf.begin() + core, fluxBuf.end(), 0.0f);

    fluxFft->performRealOnlyForwardTransform (fluxBuf.data(), true);

    const int bins = numBins();
    mag.resize ((size_t) bins);
    const float norm = 4.0f / (float) core;
    for (int k = 0; k < bins; ++k)
        mag[(size_t) k] = norm * std::hypot (fluxBuf[(size_t) (2 * k)], fluxBuf[(size_t) (2 * k + 1)]);
}

void FrameAnalyzer::analyse (const float* x, const std::vector<float>& prevMag, std::vector<float>& mag, Frame& out)
{
    out = {};
    magnitudes (x, mag);

    const int bins = numBins();
    if ((int) prevMag.size() == bins)
    {
        float flux = 0;
        for (int k = 0; k < bins; ++k)
            flux += std::max (0.0f, std::log1p (1000.0f * mag[(size_t) k]) - std::log1p (1000.0f * prevMag[(size_t) k]));
        out.flux = flux;
    }

    const int n = window, w = core;
    const int p0 = (n - w) / 2; // where the core starts

    double e0 = 0;
    for (int i = 0; i < w; ++i)
        e0 += (double) x[p0 + i] * x[p0 + i];
    out.rms = (float) std::sqrt (e0 / w);

    {
        const float* h = x + n / 2;
        float lo = h[0], hi = h[0];
        for (int i = 1; i < hop; ++i)
        {
            lo = std::min (lo, h[i]);
            hi = std::max (hi, h[i]);
        }
        out.lo = lo;
        out.hi = hi;
    }

    // ---- YIN. The core is compared with itself shifted both later and earlier,
    // so the measurement is centred in time on the frame rather than lagging it.
    // Both directions come out of one FFT cross-correlation.
    double total = 0;
    energy[0] = 0.0;
    for (int i = 0; i < n; ++i)
    {
        total += (double) x[i] * x[i];
        energy[(size_t) i + 1] = total;
    }

    if (e0 < 1.0e-8 * w)
        return;

    std::copy (x + p0, x + p0 + w, a.begin());
    std::fill (a.begin() + w, a.end(), 0.0f);
    std::copy (x, x + n, b.begin());
    std::fill (b.begin() + n, b.end(), 0.0f);

    yinFft->performRealOnlyForwardTransform (a.data());
    yinFft->performRealOnlyForwardTransform (b.data());

    for (int k = 0; k < n; ++k)
    {
        const float ar = a[(size_t) (2 * k)], ai = a[(size_t) (2 * k + 1)];
        const float br = b[(size_t) (2 * k)], bi = b[(size_t) (2 * k + 1)];
        a[(size_t) (2 * k)] = ar * br + ai * bi;
        a[(size_t) (2 * k + 1)] = ar * bi - ai * br;
    }

    yinFft->performRealOnlyInverseTransform (a.data());

    // a[s] is now the correlation of the core with the window starting at s.
    auto difference = [&] (int s)
    {
        const double shifted = energy[(size_t) (s + w)] - energy[(size_t) s];
        return std::max (0.0, e0 + shifted - 2.0 * (double) (a[(size_t) s] * roundTrip));
    };

    double cum = 0;
    df[0] = 1.0f;
    for (int tau = 1; tau <= tauMax + 1; ++tau)
    {
        const double d = difference (p0 + tau) + difference (p0 - tau);
        cum += d;
        df[(size_t) tau] = cum > 0 ? (float) (d * tau / cum) : 1.0f;
    }

    int best = -1;
    for (int tau = tauMin; tau <= tauMax; ++tau)
    {
        if (df[(size_t) tau] < 0.15f)
        {
            while (tau + 1 <= tauMax && df[(size_t) tau + 1] < df[(size_t) tau])
                ++tau;
            best = tau;
            break;
        }
    }

    if (best < 0)
    {
        best = tauMin;
        for (int tau = tauMin; tau <= tauMax; ++tau)
            if (df[(size_t) tau] < df[(size_t) best])
                best = tau;
    }

    const float s0 = df[(size_t) best - 1], s1 = df[(size_t) best], s2 = df[(size_t) best + 1];
    const float denom = s0 - 2.0f * s1 + s2;
    const float shift = std::abs (denom) > 1.0e-12f ? juce::jlimit (-1.0f, 1.0f, 0.5f * (s0 - s2) / denom) : 0.0f;

    out.f0 = (float) (sampleRate / ((double) best + shift));
    out.conf = juce::jlimit (0.0f, 1.0f, 1.0f - s1);
}

//==============================================================================
std::vector<int> pickOnsets (const std::vector<Frame>& fr, double fps, float sensitivity)
{
    std::vector<int> onsets;
    const int n = (int) fr.size();
    if (n < 3)
        return onsets;

    const float s = juce::jlimit (0.0f, 1.0f, sensitivity);
    const float ratio = 1.3f + 2.5f * (1.0f - s);
    const float floor = 1.5f + 30.0f * (1.0f - s) * (1.0f - s);

    const int peakRadius = std::max (1, (int) std::lround (0.03 * fps));
    const int meanRadius = std::max (2, (int) std::lround (0.10 * fps));
    const int minGap = std::max (1, (int) std::lround (0.05 * fps));
    const int levelSpan = std::max (1, (int) std::lround (0.02 * fps));

    float maxRms = 0;
    for (auto& f : fr)
        if (f.captured)
            maxRms = std::max (maxRms, f.rms);
    const float gate = std::max (0.0015f, 0.03f * maxRms);

    std::vector<double> prefix ((size_t) n + 1, 0.0);
    for (int i = 0; i < n; ++i)
        prefix[(size_t) i + 1] = prefix[(size_t) i] + (fr[(size_t) i].captured ? fr[(size_t) i].flux : 0.0f);

    int last = -minGap;
    for (int i = 0; i < n; ++i)
    {
        const auto& f = fr[(size_t) i];
        if (! f.captured || f.flux < floor || i - last < minGap)
            continue;

        bool isPeak = true;
        for (int j = std::max (0, i - peakRadius); j <= std::min (n - 1, i + peakRadius) && isPeak; ++j)
            if (j != i && fr[(size_t) j].captured)
                isPeak = j < i ? fr[(size_t) j].flux < f.flux : fr[(size_t) j].flux <= f.flux;
        if (! isPeak)
            continue;

        // A transient starts something: ignore spectral splatter from a sound
        // ending (level falls across it) and blips down in the noise floor.
        const float before = fr[(size_t) std::max (0, i - levelSpan)].rms;
        const float after = fr[(size_t) std::min (n - 1, i + levelSpan)].rms;
        if (after < gate || after < 0.7f * before)
            continue;

        const int lo = std::max (0, i - meanRadius), hi = std::min (n, i + meanRadius + 1);
        const double mean = (prefix[(size_t) hi] - prefix[(size_t) lo]) / (hi - lo);
        if (f.flux > ratio * mean)
        {
            onsets.push_back (i);
            last = i;
        }
    }

    return onsets;
}

//==============================================================================
std::vector<Note> segmentNotes (const std::vector<Frame>& fr, const std::vector<int>& onsets, double fps,
                                const std::vector<int>& cuts)
{
    std::vector<Note> notes;
    const int n = (int) fr.size();
    if (n == 0)
        return notes;

    float maxRms = 0;
    for (auto& f : fr)
        if (f.captured)
            maxRms = std::max (maxRms, f.rms);
    const float gate = std::max (0.0015f, 0.03f * maxRms);

    auto voiced = [&] (int i)
    {
        const auto& f = fr[(size_t) i];
        return f.captured && f.f0 > 0 && f.conf >= voicedConfidence && f.rms >= gate;
    };

    const int minLen = std::max (2, (int) std::lround (0.045 * fps));
    const int maxGap = std::max (1, (int) std::lround (0.02 * fps));
    const int devFrames = std::max (2, (int) std::lround (0.03 * fps));
    const float devSemis = 0.8f;

    std::vector<uint8_t> isOnset ((size_t) n, 0);
    for (int o : onsets)
        if (o >= 0 && o < n)
            isOnset[(size_t) o] = 1;

    std::vector<uint8_t> isCut ((size_t) n, 0);
    for (int c : cuts)
        if (c >= 0 && c < n)
            isCut[(size_t) c] = 1;

    std::vector<float> scratch;
    int start = -1, lastVoiced = -1, devRun = 0, devStart = -1, count = 0;
    double sum = 0;
    bool startedByCut = false;

    // Pieces made with the knife are kept however short they are.
    auto close = [&] (int endExclusive, bool endsAtCut = false)
    {
        if (start >= 0 && endExclusive - start >= ((endsAtCut || startedByCut) ? 2 : minLen))
        {
            scratch.clear();
            double level = 0;
            for (int i = start; i < endExclusive; ++i)
            {
                level += fr[(size_t) i].rms;
                if (voiced (i))
                    scratch.push_back (hzToMidi (fr[(size_t) i].f0));
            }

            if (! scratch.empty())
            {
                auto mid = scratch.begin() + (std::ptrdiff_t) (scratch.size() / 2);
                std::nth_element (scratch.begin(), mid, scratch.end());
                notes.push_back ({ start, endExclusive, *mid, (float) (level / (endExclusive - start)) });
            }
        }

        start = -1;
        devRun = 0;
        startedByCut = endsAtCut;
    };

    for (int i = 0; i < n; ++i)
    {
        if (isCut[(size_t) i])
        {
            if (start >= 0)
                close (std::min (i, lastVoiced + 1), true);
            else
                startedByCut = true;
        }
        else if (start >= 0 && isOnset[(size_t) i] && i - start >= minLen)
        {
            close (std::min (i, lastVoiced + 1));
        }

        if (! voiced (i))
        {
            if (start >= 0 && i - lastVoiced > maxGap)
                close (lastVoiced + 1);
            if (start < 0 && i - lastVoiced > maxGap)
                startedByCut = false;
            continue;
        }

        const float m = hzToMidi (fr[(size_t) i].f0);

        if (start < 0)
        {
            start = i;
            sum = m;
            count = 1;
            devRun = 0;
        }
        else if (std::abs (m - (float) (sum / count)) > devSemis)
        {
            if (devRun == 0)
                devStart = i;

            if (++devRun >= devFrames)
            {
                close (devStart);
                start = devStart;
                sum = 0;
                count = 0;
                for (int j = devStart; j <= i; ++j)
                {
                    if (voiced (j))
                    {
                        sum += hzToMidi (fr[(size_t) j].f0);
                        ++count;
                    }
                }
            }
        }
        else
        {
            devRun = 0;
            sum += m;
            ++count;
        }

        lastVoiced = i;
    }

    if (start >= 0)
        close (lastVoiced + 1);

    return notes;
}

} // namespace contour
