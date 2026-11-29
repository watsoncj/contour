#pragma once

#include "Analysis.h"
#include "Pitch.h"
#include "Audition.h"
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
        std::vector<float> shifts;   // semitone shift of each frame in `frames`
        std::vector<int> cuts;       // frames where the knife has split a note
        float peakRms = 0;
    };

    void copyView (int fromFrame, int toFrame, View&) const;
    void getCounts (int& numNotes, int& numOnsets) const;

    //==============================================================================
    // Pitch edits. A shift is stored per analysis frame, so it survives the notes
    // being re-detected; editing a note sets the shift for the frames it covers.
    struct NoteShift
    {
        int start = 0, end = 0;
        float semitones = 0;
    };

    /** Sets the shift over each range, or adds to what is there when `relative`. */
    void setShifts (const std::vector<NoteShift>&, bool relative = false);

    struct Correction
    {
        int start = 0, end = 0;
        float pitch = 0;        // the note's own pitch, as a MIDI number
        float centreShift = 0;  // how far to move the note as a whole
    };

    /** Moves each note by its centreShift and, with `flatten` above 0, irons out
        that much of the drift and vibrato around the note's pitch. */
    void applyCorrection (const std::vector<Correction>&, float flatten);

    /** Cuts a windowed two-period grain from the middle of a note, for auditioning.
        Returns false when there is no audio or no pitch to work from. */
    bool grainForNote (int start, int end, std::vector<float>& grain, float& periodSamples, float& midi);

    /** The knife: notes are always split at a cut frame. */
    void addCut (int frame);
    void removeCut (int frame);

    void pushUndo();
    void undo();
    void redo();
    bool canUndo() const;
    bool canRedo() const;

    /** Audio thread: replaces the stretches of this block that have been edited
        with the pitch-shifted render, crossfading at the edges. */
    void mixEdits (juce::int64 timelineSample, float* const* channels, int numChannels, int numSamples) noexcept;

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
    bool renderEdits();
    const juce::MemoryBlock& encodedAudio();

    struct Segment
    {
        juce::int64 start = 0;      // timeline sample of out[0]
        std::vector<float> out;
        int firstFrame = 0, lastFrame = 0;
        std::vector<float> shifts;  // the edit it was rendered from
        juce::uint32 gen = 0;
    };

    using SegmentList = std::vector<std::shared_ptr<const Segment>>;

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
    std::vector<juce::uint32> frameGen;   // generation in which each frame last changed
    juce::uint32 genCounter = 1, renderedEditVersion = 0;
    bool renderDirty = false;
    SegmentList segments;                 // the worker's copy of what is live
    juce::MemoryBlock audioCache;
    juce::uint32 audioGen = 1, audioCacheGen = 0;

    // worker -> audio thread: the audio thread only ever try-locks this
    juce::SpinLock renderLock;
    std::shared_ptr<const SegmentList> liveSegments;

    // shared with the UI, guarded by dataLock (only the worker writes)
    mutable juce::CriticalSection dataLock;
    std::vector<Frame> frames;
    std::vector<Note> notes;
    std::vector<int> onsets;
    float peakRms = 0;
    juce::File pendingFile;
    std::vector<float> shift;             // semitones per frame; may be shorter than frames
    std::vector<int> cuts;                // sorted
    struct EditState
    {
        std::vector<float> shift;
        std::vector<int> cuts;
    };
    std::vector<EditState> undoStack, redoStack;

    std::atomic<double> sampleRate { 44100.0 };
    std::atomic<int> hop { 256 };
    std::atomic<float> sensitivity { 0.6f };
    std::atomic<juce::uint32> version { 0 }, editVersion { 0 }, cutsVersion { 0 };
    juce::uint32 appliedCutsVersion = 0;
    std::atomic<bool> clearRequested { false }, busy { false }, idle { true };
};

} // namespace contour
