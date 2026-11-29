#include "Engine.h"

namespace contour
{

static constexpr juce::int32 stateMagic = 0x434e5452; // 'CNTR'

Engine::Engine() : juce::Thread ("Contour analysis")
{
    fifoSamples.resize ((size_t) sampleFifo.getTotalSize());
    fifoHeaders.resize ((size_t) headerFifo.getTotalSize());
    analyzer = std::make_unique<FrameAnalyzer> (sampleRate.load());
    hop = analyzer->hop;
    windowBuf.resize ((size_t) analyzer->window);
    startThread();
}

Engine::~Engine()
{
    stopThread (4000);
}

void Engine::prepare (double sr)
{
    const juce::ScopedLock wl (workLock);

    if (sr <= 0 || juce::approximatelyEqual (sr, sampleRate.load()))
        return;

    // The timeline is measured in samples, so a rate change invalidates it.
    resetData();
    analyzer = std::make_unique<FrameAnalyzer> (sr);
    windowBuf.resize ((size_t) analyzer->window);
    sampleRate = sr;
    hop = analyzer->hop;
}

void Engine::pushBlock (juce::int64 pos, const float* mono, int n) noexcept
{
    if (n <= 0 || sampleFifo.getFreeSpace() < n || headerFifo.getFreeSpace() < 1)
        return;

    {
        const auto w = sampleFifo.write (n);
        std::copy (mono, mono + w.blockSize1, fifoSamples.begin() + w.startIndex1);
        std::copy (mono + w.blockSize1, mono + w.blockSize1 + w.blockSize2, fifoSamples.begin() + w.startIndex2);
    }

    {
        const auto w = headerFifo.write (1);
        fifoHeaders[(size_t) (w.blockSize1 > 0 ? w.startIndex1 : w.startIndex2)] = { pos, n };
    }

    idle = false;
}

void Engine::clear()
{
    clearRequested = true;
    idle = false;
}

void Engine::loadFile (const juce::File& f)
{
    {
        const juce::ScopedLock sl (dataLock);
        pendingFile = f;
    }

    busy = true;
    idle = false;
}

void Engine::copyView (int from, int to, View& v) const
{
    const juce::ScopedLock sl (dataLock);
    const int total = (int) frames.size();
    from = juce::jlimit (0, total, from);
    to = juce::jlimit (from, total, to);

    v.frames.assign (frames.begin() + from, frames.begin() + to);
    v.firstFrame = from;
    v.totalFrames = total;
    v.notes = notes;
    for (auto& n : v.notes)
    {
        const int b = juce::jmin (n.end, (int) shift.size());
        double sum = 0;
        for (int i = n.start; i < b; ++i)
            sum += shift[(size_t) i];
        n.shift = n.end > n.start ? (float) (sum / (n.end - n.start)) : 0.0f;
    }

    v.cuts = cuts;
    v.shifts.assign ((size_t) (to - from), 0.0f);
    for (int i = from; i < juce::jmin (to, (int) shift.size()); ++i)
        v.shifts[(size_t) (i - from)] = shift[(size_t) i];
    v.onsets = onsets;
    v.peakRms = peakRms;
}

void Engine::getCounts (int& numNotes, int& numOnsets) const
{
    const juce::ScopedLock sl (dataLock);
    numNotes = (int) notes.size();
    numOnsets = (int) onsets.size();
}

//==============================================================================
void Engine::run()
{
    while (! threadShouldExit())
    {
        bool worked = false;

        {
            const juce::ScopedLock wl (workLock);
            worked = iterate();
        }

        if (worked)
        {
            idle = false;
        }
        else
        {
            if (headerFifo.getNumReady() == 0)
                idle = true;
            wait (25);
        }
    }
}

bool Engine::iterate()
{
    bool worked = false;

    if (clearRequested.exchange (false))
    {
        resetData();
        worked = true;
    }

    juce::File file;
    {
        const juce::ScopedLock sl (dataLock);
        std::swap (file, pendingFile);
    }

    if (file != juce::File())
    {
        resetData();
        readFile (file);
        worked = true;
    }

    worked |= drainFifo (false);

    const int analysed = analyseDirty (512);
    const float s = sensitivity.load();

    const auto wantedCuts = cutsVersion.load();

    if (analysed > 0 || ! juce::exactlyEqual (s, appliedSensitivity) || wantedCuts != appliedCutsVersion)
    {
        appliedSensitivity = s;
        appliedCutsVersion = wantedCuts;
        resegment();
        worked = true;
    }

    worked |= renderEdits();

    busy = dirtyLo < dirtyHi;
    return worked;
}

void Engine::resetData()
{
    drainFifo (true);
    audio.clear();
    dirty.clear();
    frameGen.clear();
    dirtyLo = dirtyHi = 0;
    ++audioGen;
    renderDirty = true;

    {
        const juce::ScopedLock sl (dataLock);
        frames.clear();
        notes.clear();
        onsets.clear();
        peakRms = 0;
        shift.clear();
        cuts.clear();
        undoStack.clear();
        redoStack.clear();
    }

    ++version;
}

bool Engine::drainFifo (bool discard)
{
    bool any = false;

    while (headerFifo.getNumReady() > 0)
    {
        Header h;
        {
            const auto r = headerFifo.read (1);
            h = fifoHeaders[(size_t) (r.blockSize1 > 0 ? r.startIndex1 : r.startIndex2)];
        }

        scratch.resize ((size_t) h.n);
        {
            const auto r = sampleFifo.read (h.n);
            std::copy_n (fifoSamples.begin() + r.startIndex1, r.blockSize1, scratch.begin());
            std::copy_n (fifoSamples.begin() + r.startIndex2, r.blockSize2, scratch.begin() + r.blockSize1);
        }

        if (! discard)
            writeAudio (h.pos, scratch.data(), h.n);

        any = true;
    }

    return any;
}

void Engine::ensureFrames (int n)
{
    if (n <= (int) dirty.size())
        return;

    dirty.resize ((size_t) n, 0);
    frameGen.resize ((size_t) n, 0);
    const juce::ScopedLock sl (dataLock);
    frames.resize ((size_t) n);
}

void Engine::markDirty (int lo, int hiInclusive)
{
    lo = std::max (0, lo);
    hiInclusive = std::min (hiInclusive, (int) dirty.size() - 1);
    if (lo > hiInclusive)
        return;

    std::fill (dirty.begin() + lo, dirty.begin() + hiInclusive + 1, (uint8_t) 1);

    if (dirtyLo >= dirtyHi)
    {
        dirtyLo = lo;
        dirtyHi = hiInclusive + 1;
    }
    else
    {
        dirtyLo = std::min (dirtyLo, lo);
        dirtyHi = std::max (dirtyHi, hiInclusive + 1);
    }
}

void Engine::writeAudio (juce::int64 pos, const float* data, int n)
{
    const auto maxSamples = (juce::int64) (maxSeconds * sampleRate.load());

    if (pos < 0)
    {
        if (pos + n <= 0)
            return;
        data -= pos;
        n += (int) pos;
        pos = 0;
    }

    const auto end = std::min (pos + n, maxSamples);
    if (end <= pos)
        return;

    const int h = analyzer->hop, half = analyzer->window / 2;
    const int capLo = (int) (pos / h), capHi = (int) ((end - 1) / h);
    const int lo = (int) std::max<juce::int64> (0, (pos - half) / h);
    const int hi = (int) ((end + half - 1) / h);

    // Playing the same material through again is the common case: nothing to redo.
    const bool same = (juce::int64) audio.size() >= end
                   && std::equal (data, data + (end - pos), audio.begin() + pos);

    if (! same)
    {
        if ((juce::int64) audio.size() < end)
            audio.resize ((size_t) end, 0.0f);

        std::copy (data, data + (end - pos), audio.begin() + pos);
        ++audioGen;
    }

    ensureFrames (hi + 1);
    bool newlyCaptured = false;

    {
        const juce::ScopedLock sl (dataLock);
        for (int i = capLo; i <= capHi; ++i)
        {
            newlyCaptured |= frames[(size_t) i].captured == 0;
            frames[(size_t) i].captured = 1;
        }
    }

    if (! same || newlyCaptured)
        markDirty (lo, hi);
}

void Engine::fetchWindow (int frame, float* dst) const
{
    const int w = analyzer->window;
    const juce::int64 start = (juce::int64) frame * analyzer->hop - w / 2;
    const auto size = (juce::int64) audio.size();

    for (int i = 0; i < w; ++i)
    {
        const auto idx = start + i;
        dst[i] = (idx >= 0 && idx < size) ? audio[(size_t) idx] : 0.0f;
    }
}

int Engine::analyseDirty (int maxFrames)
{
    if (dirtyLo >= dirtyHi)
        return 0;

    results.clear();
    int last = -2, i = dirtyLo;

    for (; i < dirtyHi && (int) results.size() < maxFrames; ++i)
    {
        if (! dirty[(size_t) i])
            continue;

        if (i != last + 1)
        {
            if (i > 0)
            {
                fetchWindow (i - 1, windowBuf.data());
                analyzer->magnitudes (windowBuf.data(), prevMag);
            }
            else
            {
                prevMag.assign ((size_t) analyzer->numBins(), 0.0f);
            }
        }

        fetchWindow (i, windowBuf.data());
        Frame f;
        analyzer->analyse (windowBuf.data(), prevMag, curMag, f);
        std::swap (prevMag, curMag);

        results.emplace_back (i, f);
        dirty[(size_t) i] = 0;
        last = i;
    }

    dirtyLo = i;
    if (dirtyLo >= dirtyHi)
        dirtyLo = dirtyHi = 0;

    {
        const juce::ScopedLock sl (dataLock);
        ++genCounter;
        for (auto& [idx, f] : results)
        {
            const auto captured = frames[(size_t) idx].captured;
            frames[(size_t) idx] = f;
            frames[(size_t) idx].captured = captured;
            frameGen[(size_t) idx] = genCounter;
        }
    }

    renderDirty = true;

    return (int) results.size();
}

void Engine::resegment()
{
    // Only this thread mutates `frames`, so reading it here without the lock is safe.
    const double fps = sampleRate.load() / hop.load();
    std::vector<int> localCuts;
    {
        const juce::ScopedLock sl (dataLock);
        localCuts = cuts;
    }

    auto newOnsets = pickOnsets (frames, fps, appliedSensitivity);
    auto newNotes = segmentNotes (frames, newOnsets, fps, localCuts);

    float peak = 0;
    for (auto& f : frames)
        if (f.captured)
            peak = std::max (peak, f.rms);

    {
        const juce::ScopedLock sl (dataLock);
        notes.swap (newNotes);
        onsets.swap (newOnsets);
        peakRms = peak;
    }

    ++version;
}

//==============================================================================
void Engine::setShifts (const std::vector<NoteShift>& edits, bool relative)
{
    {
        const juce::ScopedLock sl (dataLock);
        if (shift.size() < frames.size())
            shift.resize (frames.size(), 0.0f);

        for (auto& e : edits)
        {
            const int a = juce::jlimit (0, (int) shift.size(), e.start), b = juce::jlimit (a, (int) shift.size(), e.end);
            for (int i = a; i < b; ++i)
                shift[(size_t) i] = juce::jlimit (-24.0f, 24.0f, relative ? shift[(size_t) i] + e.semitones : e.semitones);
        }
    }

    ++editVersion;
    ++version;
    idle = false;
}

void Engine::applyCorrection (const std::vector<Correction>& corrections, float flatten)
{
    {
        const juce::ScopedLock sl (dataLock);
        if (shift.size() < frames.size())
            shift.resize (frames.size(), 0.0f);

        for (auto& c : corrections)
        {
            const int a = juce::jlimit (0, (int) shift.size(), c.start), b = juce::jlimit (a, (int) shift.size(), c.end);
            for (int i = a; i < b; ++i)
            {
                const auto& f = frames[(size_t) i];
                float deviation = 0;
                if (f.f0 > 0 && f.conf >= voicedConfidence)
                    deviation = juce::jlimit (-2.0f, 2.0f, hzToMidi (f.f0) - c.pitch);

                shift[(size_t) i] = juce::jlimit (-24.0f, 24.0f, c.centreShift - flatten * deviation);
            }
        }
    }

    ++editVersion;
    ++version;
    idle = false;
}

bool Engine::grainForNote (int start, int end, std::vector<float>& grain, float& periodSamples, float& midi)
{
    const juce::ScopedLock wl (workLock);
    start = juce::jmax (0, start);
    end = juce::jmin (end, (int) frames.size());
    if (end <= start || audio.empty())
        return false;

    // the steadiest, loudest frame in the middle of the note
    const int third = (end - start) / 3;
    int best = -1;
    float bestScore = 0;
    for (int pass = 0; pass < 2 && best < 0; ++pass)
    {
        for (int i = start + (pass == 0 ? third : 0); i < end - (pass == 0 ? third : 0); ++i)
        {
            const auto& f = frames[(size_t) i];
            if (f.f0 > 0 && f.conf >= 0.6f && f.conf * f.rms > bestScore)
            {
                bestScore = f.conf * f.rms;
                best = i;
            }
        }
    }

    if (best < 0)
        return false;

    const double sr = sampleRate.load();
    const float f0 = frames[(size_t) best].f0;
    const int period = (int) std::lround (sr / f0);
    const auto size = (juce::int64) audio.size();
    auto centre = (juce::int64) best * analyzer->hop;

    if (period < 4 || 2 * period > Audition::maxGrain || centre - 2 * period < 0 || centre + 2 * period >= size)
        return false;

    // sit the grain on a pulse so its energy is in the middle of the window
    auto peak = centre;
    for (auto i = centre - period / 2; i <= centre + period / 2; ++i)
        if (std::abs (audio[(size_t) i]) > std::abs (audio[(size_t) peak]))
            peak = i;
    centre = peak;

    grain.resize ((size_t) (2 * period));
    for (int j = 0; j < 2 * period; ++j)
    {
        const float w = 0.5f - 0.5f * std::cos (juce::MathConstants<float>::twoPi * (float) j / (float) (2 * period));
        grain[(size_t) j] = w * audio[(size_t) (centre - period + j)];
    }

    periodSamples = (float) (sr / f0);
    midi = hzToMidi (f0);
    return true;
}

void Engine::addCut (int frame)
{
    {
        const juce::ScopedLock sl (dataLock);
        const auto it = std::lower_bound (cuts.begin(), cuts.end(), frame);
        if (it != cuts.end() && *it == frame)
            return;
        cuts.insert (it, frame);
    }

    ++cutsVersion;
    idle = false;
}

void Engine::removeCut (int frame)
{
    {
        const juce::ScopedLock sl (dataLock);
        const auto it = std::lower_bound (cuts.begin(), cuts.end(), frame);
        if (it == cuts.end() || *it != frame)
            return;
        cuts.erase (it);
    }

    ++cutsVersion;
    idle = false;
}

void Engine::pushUndo()
{
    const juce::ScopedLock sl (dataLock);
    undoStack.push_back ({ shift, cuts });
    if (undoStack.size() > 64)
        undoStack.erase (undoStack.begin());
    redoStack.clear();
}

void Engine::undo()
{
    {
        const juce::ScopedLock sl (dataLock);
        if (undoStack.empty())
            return;
        redoStack.push_back ({ std::move (shift), std::move (cuts) });
        shift = std::move (undoStack.back().shift);
        cuts = std::move (undoStack.back().cuts);
        undoStack.pop_back();
    }

    ++editVersion;
    ++cutsVersion;
    ++version;
    idle = false;
}

void Engine::redo()
{
    {
        const juce::ScopedLock sl (dataLock);
        if (redoStack.empty())
            return;
        undoStack.push_back ({ std::move (shift), std::move (cuts) });
        shift = std::move (redoStack.back().shift);
        cuts = std::move (redoStack.back().cuts);
        redoStack.pop_back();
    }

    ++editVersion;
    ++cutsVersion;
    ++version;
    idle = false;
}

bool Engine::canUndo() const
{
    const juce::ScopedLock sl (dataLock);
    return ! undoStack.empty();
}

bool Engine::canRedo() const
{
    const juce::ScopedLock sl (dataLock);
    return ! redoStack.empty();
}

bool Engine::renderEdits()
{
    const auto wanted = editVersion.load();
    if (dirtyLo < dirtyHi || (! renderDirty && wanted == renderedEditVersion))
        return false;

    renderDirty = false;
    renderedEditVersion = wanted;

    std::vector<float> local;
    {
        const juce::ScopedLock sl (dataLock);
        local = shift;
    }
    local.resize (frames.size(), 0.0f);

    const int h = analyzer->hop;
    const int padFrames = 8, pad = padFrames * h, mergeGap = 2 * padFrames + 4;
    const int total = (int) local.size();
    const double sr = sampleRate.load();

    SegmentList next;

    for (int i = 0; i < total;)
    {
        if (juce::exactlyEqual (local[(size_t) i], 0.0f))
        {
            ++i;
            continue;
        }

        // one run of edited frames, swallowing gaps too short to fade out and back in
        int first = i, last = i + 1, gap = 0;
        for (int j = i + 1; j < total && gap <= mergeGap; ++j)
        {
            if (juce::exactlyEqual (local[(size_t) j], 0.0f))
            {
                ++gap;
            }
            else
            {
                gap = 0;
                last = j + 1;
            }
        }
        i = last;

        const auto s0 = std::max<juce::int64> (0, (juce::int64) first * h - pad);
        const auto s1 = std::min<juce::int64> ((juce::int64) audio.size(), (juce::int64) last * h + pad);
        if (s1 - s0 < 4 * h)
            continue; // no audio behind this edit (e.g. restored from an old session)

        juce::uint32 newest = 0;
        for (int f = std::max (0, first - padFrames - 8); f < std::min (total, last + padFrames + 8); ++f)
            newest = std::max (newest, frameGen[(size_t) f]);

        std::vector<float> key (local.begin() + first, local.begin() + last);
        std::shared_ptr<const Segment> reuse;
        for (auto& old : segments)
            if (old->firstFrame == first && old->lastFrame == last && old->gen >= newest
                && old->start == s0 && (juce::int64) old->out.size() == s1 - s0 && old->shifts == key)
                reuse = old;

        if (reuse == nullptr)
        {
            auto seg = std::make_shared<Segment>();
            seg->start = s0;
            seg->firstFrame = first;
            seg->lastFrame = last;
            seg->gen = genCounter;
            seg->shifts = std::move (key);
            seg->out = psolaShift (audio.data() + s0, (int) (s1 - s0), sr,
                                   [&] (int sample, float& period, float& semis)
                                   {
                                       const auto f = (size_t) ((s0 + sample + h / 2) / h);
                                       if (f >= frames.size())
                                           return false;

                                       const auto& fr = frames[f];
                                       semis = local[f];
                                       if (! fr.captured || fr.f0 <= 0 || fr.conf < 0.6f)
                                           return false;

                                       period = (float) (sr / fr.f0);
                                       return true;
                                   });
            reuse = seg;
        }

        next.push_back (reuse);
    }

    segments = next;
    auto published = std::make_shared<const SegmentList> (std::move (next));

    {
        const juce::SpinLock::ScopedLockType sl (renderLock);
        std::swap (liveSegments, published);
    }

    return true; // `published` now holds the old list and frees it here, off the audio thread
}

void Engine::mixEdits (juce::int64 pos, float* const* channels, int numChannels, int n) noexcept
{
    const juce::SpinLock::ScopedTryLockType sl (renderLock);
    if (! sl.isLocked() || liveSegments == nullptr || liveSegments->empty())
        return;

    const auto& list = *liveSegments;
    const auto end = pos + n;
    const float fade = (float) hop.load();

    auto it = std::lower_bound (list.begin(), list.end(), pos,
                                [] (const std::shared_ptr<const Segment>& s, juce::int64 p)
                                { return s->start + (juce::int64) s->out.size() <= p; });

    for (; it != list.end() && (*it)->start < end; ++it)
    {
        const auto& seg = **it;
        const auto len = (juce::int64) seg.out.size();
        const auto from = std::max (pos, seg.start), to = std::min (end, seg.start + len);

        for (auto t = from; t < to; ++t)
        {
            const auto idx = t - seg.start;
            const float g = juce::jlimit (0.0f, 1.0f, (float) std::min (idx, len - 1 - idx) / fade);
            const float wet = seg.out[(size_t) idx] * g;

            for (int c = 0; c < numChannels; ++c)
                channels[c][t - pos] = channels[c][t - pos] * (1.0f - g) + wet;
        }
    }
}

void Engine::readFile (const juce::File& file)
{
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();

    std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file));
    if (reader == nullptr || reader->sampleRate <= 0 || reader->numChannels == 0)
        return;

    const auto srcLen = (int) std::min<juce::int64> (reader->lengthInSamples, (juce::int64) (maxSeconds * reader->sampleRate));
    if (srcLen <= 0)
        return;

    juce::AudioBuffer<float> buf ((int) reader->numChannels, srcLen + 16);
    buf.clear();
    reader->read (&buf, 0, srcLen, 0, true, true);

    for (int c = 1; c < buf.getNumChannels(); ++c)
        buf.addFrom (0, 0, buf, c, 0, srcLen);
    buf.applyGain (0, 0, srcLen, 1.0f / (float) buf.getNumChannels());

    const double ratio = reader->sampleRate / sampleRate.load();
    std::vector<float> mono;

    if (std::abs (ratio - 1.0) < 1.0e-9)
    {
        mono.assign (buf.getReadPointer (0), buf.getReadPointer (0) + srcLen);
    }
    else
    {
        const int outLen = (int) ((srcLen - 8) / ratio);
        if (outLen <= 0)
            return;
        mono.resize ((size_t) outLen);
        juce::LagrangeInterpolator interp;
        interp.process (ratio, buf.getReadPointer (0), mono.data(), outLen);
    }

    writeAudio (0, mono.data(), (int) mono.size());
}

//==============================================================================
const juce::MemoryBlock& Engine::encodedAudio()
{
    if (audioCacheGen == audioGen)
        return audioCache;

    audioCache.reset();
    audioCacheGen = audioGen;

    if (! audio.empty())
    {
        // The Live set carries the captured audio so edits still play after a reload.
        std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::MemoryOutputStream> (audioCache, false);
        juce::FlacAudioFormat flac;
        auto writer = flac.createWriterFor (stream, juce::AudioFormatWriterOptions()
                                                        .withSampleRate (sampleRate.load())
                                                        .withNumChannels (1)
                                                        .withBitsPerSample (16));
        if (writer != nullptr)
        {
            const float* channel = audio.data();
            writer->writeFromFloatArrays (&channel, 1, (int) audio.size());
            writer.reset();
        }

        stream.reset();
    }

    return audioCache;
}

void Engine::saveState (juce::OutputStream& out)
{
    const juce::ScopedLock wl (workLock);
    const auto& flac = encodedAudio();
    const juce::ScopedLock sl (dataLock);

    int n = (int) frames.size();
    while (n > 0 && ! frames[(size_t) n - 1].captured)
        --n;

    out.writeInt (stateMagic);
    out.writeInt (3);
    out.writeDouble (sampleRate.load());
    out.writeFloat (sensitivity.load());
    out.writeInt (n);

    juce::MemoryOutputStream packed;
    {
        juce::GZIPCompressorOutputStream gz (packed);
        for (int i = 0; i < n; ++i)
        {
            const auto& f = frames[(size_t) i];
            gz.writeFloat (f.f0);
            gz.writeFloat (f.conf);
            gz.writeFloat (f.rms);
            gz.writeFloat (f.flux);
            gz.writeFloat (f.lo);
            gz.writeFloat (f.hi);
            gz.writeByte ((char) f.captured);
            gz.writeFloat ((size_t) i < shift.size() ? shift[(size_t) i] : 0.0f);
        }
    }

    out.writeInt ((int) packed.getDataSize());
    out.write (packed.getData(), packed.getDataSize());
    out.writeInt ((int) flac.getSize());
    out.write (flac.getData(), flac.getSize());

    out.writeInt ((int) cuts.size());
    for (int c : cuts)
        out.writeInt (c);
}

void Engine::loadState (juce::InputStream& in)
{
    if (in.readInt() != stateMagic)
        return;

    const int format = in.readInt();
    if (format < 1 || format > 3)
        return;

    const double sr = in.readDouble();
    const float sens = in.readFloat();
    const int n = in.readInt();
    const int packedSize = in.readInt();

    if (sr < 8000.0 || sr > 400000.0 || n < 0 || n > 4000000 || packedSize < 0)
        return;

    juce::MemoryBlock packed;
    if (in.readIntoMemoryBlock (packed, packedSize) != (size_t) packedSize)
        return;

    std::vector<Frame> loaded ((size_t) n);
    std::vector<float> loadedShift ((size_t) n, 0.0f);
    {
        juce::MemoryInputStream mem (packed, false);
        juce::GZIPDecompressorInputStream gz (mem);
        for (size_t i = 0; i < loaded.size(); ++i)
        {
            auto& f = loaded[i];
            f.f0 = gz.readFloat();
            f.conf = gz.readFloat();
            f.rms = gz.readFloat();
            f.flux = gz.readFloat();
            f.lo = gz.readFloat();
            f.hi = gz.readFloat();
            f.captured = (uint8_t) gz.readByte();
            if (format >= 2)
                loadedShift[i] = juce::jlimit (-24.0f, 24.0f, gz.readFloat());
        }
    }

    std::vector<float> loadedAudio;
    if (format >= 2)
    {
        const int flacSize = in.readInt();
        juce::MemoryBlock flacData;
        if (flacSize > 0 && in.readIntoMemoryBlock (flacData, flacSize) == (size_t) flacSize)
        {
            juce::FlacAudioFormat flac;
            std::unique_ptr<juce::AudioFormatReader> reader (
                flac.createReaderFor (new juce::MemoryInputStream (flacData, false), true));

            if (reader != nullptr && reader->lengthInSamples > 0
                && reader->lengthInSamples <= (juce::int64) (maxSeconds * sr) + 1)
            {
                loadedAudio.resize ((size_t) reader->lengthInSamples);
                float* channel = loadedAudio.data();
                reader->read (&channel, 1, 0, (int) loadedAudio.size());
            }
        }
    }

    std::vector<int> loadedCuts;
    if (format >= 3)
    {
        const int numCuts = in.readInt();
        for (int i = 0; i < numCuts && i < 100000 && ! in.isExhausted(); ++i)
            loadedCuts.push_back (in.readInt());
        std::sort (loadedCuts.begin(), loadedCuts.end());
    }

    const juce::ScopedLock wl (workLock);
    resetData();

    analyzer = std::make_unique<FrameAnalyzer> (sr);
    windowBuf.resize ((size_t) analyzer->window);
    sampleRate = sr;
    hop = analyzer->hop;
    sensitivity = juce::jlimit (0.0f, 1.0f, sens);
    appliedSensitivity = sensitivity.load();

    audio = std::move (loadedAudio);
    ++audioGen;
    dirty.assign ((size_t) n, 0);
    frameGen.assign ((size_t) n, 0);
    {
        const juce::ScopedLock sl (dataLock);
        frames = std::move (loaded);
        shift = std::move (loadedShift);
        cuts = std::move (loadedCuts);
    }

    resegment();
    renderDirty = true;
    ++editVersion;
    idle = false;
}

} // namespace contour
