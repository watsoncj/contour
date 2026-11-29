#pragma once

#include <juce_dsp/juce_dsp.h>
#include <cmath>
#include <cstdint>
#include <memory>
#include <vector>

namespace contour
{

/** Everything we know about one analysis hop of the timeline. */
struct Frame
{
    float f0 = 0;          // Hz; 0 when there is no pitch candidate
    float conf = 0;        // 0..1 periodicity of the candidate
    float rms = 0;
    float flux = 0;        // spectral flux against the previous frame (transient strength)
    float lo = 0, hi = 0;  // waveform extremes over this hop
    uint8_t captured = 0;
};

/** A detected note: a run of frames with a stable pitch. `end` is exclusive. */
struct Note
{
    int start = 0, end = 0;
    float pitch = 0;       // MIDI note number, fractional
    float level = 0;       // mean rms
    float shift = 0;       // semitones the user has moved it by
};

inline float hzToMidi (float hz) { return 69.0f + 12.0f * std::log2 (hz / 440.0f); }

inline constexpr float voicedConfidence = 0.75f;

/** Per-frame feature extraction: YIN pitch, spectral flux, level. Not thread safe. */
class FrameAnalyzer
{
public:
    explicit FrameAnalyzer (double sampleRate);

    double sampleRate;
    int hop = 256;
    int window = 4096;   // samples the caller supplies per frame, centred on it
    int core = 1024;     // the middle part that level, spectrum and pitch are measured on

    int numBins() const { return core / 2 + 1; }

    /** Magnitude spectrum of the middle `core` samples of a `window`-sample block. */
    void magnitudes (const float* x, std::vector<float>& mag);

    /** Analyses a `window`-sample block centred on the frame. `prevMag` is the
        spectrum of the frame before it; `mag` receives this frame's spectrum. */
    void analyse (const float* x, const std::vector<float>& prevMag, std::vector<float>& mag, Frame& out);

private:
    std::unique_ptr<juce::dsp::FFT> yinFft, fluxFft;
    std::vector<float> a, b, df, fluxBuf, hann;
    std::vector<double> energy;
    float roundTrip = 1.0f;
    int tauMin = 2, tauMax = 2;
};

/** Transient positions (frame indices). `sensitivity` is 0..1. */
std::vector<int> pickOnsets (const std::vector<Frame>&, double framesPerSecond, float sensitivity);

/** Groups voiced frames into notes, splitting at silences, transients and pitch jumps,
    and always at the frames in `cuts` (the user's knife). */
std::vector<Note> segmentNotes (const std::vector<Frame>&, const std::vector<int>& onsets, double framesPerSecond,
                                const std::vector<int>& cuts = {});

} // namespace contour
