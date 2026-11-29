#pragma once

#include <functional>
#include <vector>

namespace contour
{

/** Tells the shifter about one sample position: returns true when it is voiced,
    filling in the pitch period in samples and the wanted shift in semitones. */
using PitchQuery = std::function<bool (int sample, float& period, float& semitones)>;

/** Pitch-shifts `x` without changing its length or its formants (TD-PSOLA):
    the signal is cut into pitch-synchronous grains which are laid back down
    closer together or further apart. Unvoiced stretches, and voiced ones with
    no shift, come back unchanged. */
std::vector<float> psolaShift (const float* x, int numSamples, double sampleRate, const PitchQuery&);

} // namespace contour
