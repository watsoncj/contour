#pragma once

#include "Analysis.h"
#include <juce_audio_formats/juce_audio_formats.h>
#include <atomic>

namespace contour
{

/** Owns the captured timeline and analyses it on a background thread.

    The audio thread pushes blocks tagged with their host timeline position;
    the worker writes them into the timeline, re-analyses the frames they touch
    and republishes notes and transients for the UI. */
class Engine : private juce::Thread
{
public:
    Engine();
    ~Engine() override;

    void prepare (double sampleRate);

    /** Audio thread. Lock free; drops the block if the worker has fallen behind. */
    void pushBlock (juce::int64 timelineSample, const float* mono, int numSamples) noexcept;

    void clear();
    void loadFile (const juce::File&);

    void setSensitivity (float s)   { sensitivity = s; idle = false; }
    float getSensitivity() const    { return sensitivity; }

    double getSampleRate() const    { return sampleRate; }
    int getHop() const              { return hop; }
    juce::uint32 getVersion() const { return version; }
    bool isBusy() const             { return busy; }
    bool isIdle() const             { return idle; }

    struct View
    {
        std::vector<Frame> frames;   // frames [firstFrame, firstFrame + frames.size())
        int firstFrame = 0;
        int totalFrames = 0;
        std::vector<Note> notes;     // all notes
        std::vector<int> onsets;     // all transients
        float peakRms = 0;
    };

    void copyView (int fromFrame, int toFrame, View&) const;
    void getCounts (int& numNotes, int& numOnsets) const;

    void saveState (juce::OutputStream&);
    void loadState (juce::InputStream&);

private:
    struct Header
    {
        juce::int64 pos = 0;
        int n = 0;
    };

    void run() override;
    bool iterate();
    void resetData();
    void readFile (const juce::File&);
    bool drainFifo (bool discard);
    void writeAudio (juce::int64 pos, const float* data, int n);
    void ensureFrames (int n);
    void markDirty (int lo, int hiInclusive);
    void fetchWindow (int frame, float* dst) const;
    int analyseDirty (int maxFrames);
    void resegment();

    static constexpr double maxSeconds = 20.0 * 60.0;

    // audio thread -> worker
    juce::AbstractFifo sampleFifo { 1 << 18 };
    juce::AbstractFifo headerFifo { 4096 };
    std::vector<float> fifoSamples;
    std::vector<Header> fifoHeaders;

    // worker state, guarded by workLock
    juce::CriticalSection workLock;
    std::unique_ptr<FrameAnalyzer> analyzer;
    std::vector<float> audio, scratch, windowBuf;
    std::vector<float> prevMag, curMag;
    std::vector<uint8_t> dirty;
    int dirtyLo = 0, dirtyHi = 0; // [lo, hi), empty when lo >= hi
    float appliedSensitivity = -1.0f;
    std::vector<std::pair<int, Frame>> results;

    // shared with the UI, guarded by dataLock (only the worker writes)
    mutable juce::CriticalSection dataLock;
    std::vector<Frame> frames;
    std::vector<Note> notes;
    std::vector<int> onsets;
    float peakRms = 0;
    juce::File pendingFile;

    std::atomic<double> sampleRate { 44100.0 };
    std::atomic<int> hop { 256 };
    std::atomic<float> sensitivity { 0.6f };
    std::atomic<juce::uint32> version { 0 };
    std::atomic<bool> clearRequested { false }, busy { false }, idle { true };
};

} // namespace contour
