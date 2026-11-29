#pragma once

#include <juce_core/juce_core.h>
#include <array>
#include <atomic>
#include <cmath>
#include <vector>

namespace contour
{

/** Sounds a note and holds it for as long as the mouse is down on it.

    It is handed one windowed, two-period grain cut from the note and lays copies
    of it down one target period apart: a frozen slice of the note's own sound,
    at whatever pitch the pointer is on, with its formants where they were. */
class Audition
{
public:
    static constexpr int maxGrain = 16384;

    /** Message thread. */
    void setGrain (const std::vector<float>& g, float sourcePeriodSamples)
    {
        const juce::SpinLock::ScopedLockType sl (lock);
        pendingLen = juce::jmin ((int) g.size(), maxGrain);
        std::copy_n (g.begin(), pendingLen, pending.begin());
        pendingPeriod = sourcePeriodSamples;
        hasPending = true;
    }

    void setTargetPeriod (float samples)    { target = samples; }
    void start()                            { on = true; }
    void stop()                             { on = false; }

    /** Audio thread: adds the held note to every channel. */
    void process (float* const* channels, int numChannels, int numSamples) noexcept
    {
        {
            const juce::SpinLock::ScopedTryLockType sl (lock);
            if (sl.isLocked() && hasPending)
            {
                std::copy_n (pending.begin(), pendingLen, grain.begin());
                grainLen = pendingLen;
                sourcePeriod = pendingPeriod;
                hasPending = false;
                countdown = 0;
            }
        }

        const bool wanted = on.load() && grainLen > 0 && sourcePeriod >= 4.0f;

        if (! wanted && ! sounding)
            return;

        if (wanted && ! sounding)
        {
            sounding = true;
            countdown = 0;
        }

        for (int i = 0; i < numSamples; ++i)
        {
            env += ((wanted ? 1.0f : 0.0f) - env) * 0.003f;

            if (wanted && countdown < 1.0)
            {
                float period = target.load();
                if (period < 4.0f)
                    period = sourcePeriod;

                // more pulses per second carry more power: keep the level steady
                const float gain = std::sqrt (period / sourcePeriod);

                // the grain is due `late` of a sample after this one: start it exactly
                // there, so that grains are spaced one period apart to the fraction
                const auto late = (float) juce::jlimit (0.0, 1.0, countdown);
                float previous = 0.0f;
                for (int j = 0; j <= grainLen; ++j)
                {
                    const float current = j < grainLen ? grain[(size_t) j] : 0.0f;
                    ola[(size_t) ((pos + j) & mask)] += (current * (1.0f - late) + previous * late) * gain;
                    previous = current;
                }

                countdown += period;
            }

            countdown -= 1.0;

            const float s = ola[(size_t) pos] * env;
            ola[(size_t) pos] = 0.0f;
            pos = (pos + 1) & mask;

            for (int c = 0; c < numChannels; ++c)
                channels[c][i] += s;
        }

        if (! wanted && env < 1.0e-4f)
        {
            sounding = false;
            env = 0.0f;
            ola.fill (0.0f);
        }
    }

private:
    static constexpr int olaSize = 32768, mask = olaSize - 1;

    juce::SpinLock lock;
    std::array<float, maxGrain> pending {};
    int pendingLen = 0;
    float pendingPeriod = 0;
    bool hasPending = false;

    std::array<float, maxGrain> grain {};
    std::array<float, olaSize> ola {};
    int grainLen = 0, pos = 0;
    float sourcePeriod = 0, env = 0;
    double countdown = 0;
    bool sounding = false;

    std::atomic<float> target { 0.0f };
    std::atomic<bool> on { false };
};

} // namespace contour
