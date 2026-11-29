#pragma once

#include <cmath>

namespace contour
{

struct Scale
{
    const char* name;
    int mask; // bit n set: n semitones above the key note belongs to the scale
};

inline constexpr Scale scales[] = {
    { "Chromatic", 0xfff },
    { "Major", 2741 },
    { "Minor", 1453 },
    { "Major pentatonic", 661 },
    { "Minor pentatonic", 1193 },
};

inline constexpr int numScales = (int) (sizeof (scales) / sizeof (scales[0]));

inline bool inScale (int midi, int key, int type)
{
    const int degree = (((midi - key) % 12) + 12) % 12;
    return (scales[type < 0 || type >= numScales ? 0 : type].mask >> degree) & 1;
}

/** The nearest pitch that belongs to the scale. */
inline float snapToScale (float pitch, int key, int type)
{
    const int centre = (int) std::lround (pitch);
    int best = centre;
    float bestDistance = 100.0f;

    for (int k = centre - 6; k <= centre + 6; ++k)
    {
        if (inScale (k, key, type) && std::abs ((float) k - pitch) < bestDistance)
        {
            bestDistance = std::abs ((float) k - pitch);
            best = k;
        }
    }

    return (float) best;
}

} // namespace contour
