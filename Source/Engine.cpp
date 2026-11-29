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

        if (! worked)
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

    if (analysed > 0 || ! juce::exactlyEqual (s, appliedSensitivity))
    {
        appliedSensitivity = s;
        resegment();
        worked = true;
    }

    busy = dirtyLo < dirtyHi;
    return worked;
}

void Engine::resetData()
{
    drainFifo (true);
    audio.clear();
    dirty.clear();
    dirtyLo = dirtyHi = 0;

    {
        const juce::ScopedLock sl (dataLock);
        frames.clear();
        notes.clear();
        onsets.clear();
        peakRms = 0;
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

    if ((juce::int64) audio.size() < end)
        audio.resize ((size_t) end, 0.0f);

    std::copy (data, data + (end - pos), audio.begin() + pos);

    const int h = analyzer->hop, half = analyzer->window / 2;
    const int capLo = (int) (pos / h), capHi = (int) ((end - 1) / h);
    const int lo = (int) std::max<juce::int64> (0, (pos - half) / h);
    const int hi = (int) ((end + half - 1) / h);

    ensureFrames (hi + 1);

    {
        const juce::ScopedLock sl (dataLock);
        for (int i = capLo; i <= capHi; ++i)
            frames[(size_t) i].captured = 1;
    }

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
        for (auto& [idx, f] : results)
        {
            const auto captured = frames[(size_t) idx].captured;
            frames[(size_t) idx] = f;
            frames[(size_t) idx].captured = captured;
        }
    }

    return (int) results.size();
}

void Engine::resegment()
{
    // Only this thread mutates `frames`, so reading it here without the lock is safe.
    const double fps = sampleRate.load() / hop.load();
    auto newOnsets = pickOnsets (frames, fps, appliedSensitivity);
    auto newNotes = segmentNotes (frames, newOnsets, fps);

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
void Engine::saveState (juce::OutputStream& out)
{
    const juce::ScopedLock wl (workLock);
    const juce::ScopedLock sl (dataLock);

    int n = (int) frames.size();
    while (n > 0 && ! frames[(size_t) n - 1].captured)
        --n;

    out.writeInt (stateMagic);
    out.writeInt (1);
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
        }
    }

    out.writeInt ((int) packed.getDataSize());
    out.write (packed.getData(), packed.getDataSize());
}

void Engine::loadState (juce::InputStream& in)
{
    if (in.readInt() != stateMagic || in.readInt() != 1)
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
    {
        juce::MemoryInputStream mem (packed, false);
        juce::GZIPDecompressorInputStream gz (mem);
        for (auto& f : loaded)
        {
            f.f0 = gz.readFloat();
            f.conf = gz.readFloat();
            f.rms = gz.readFloat();
            f.flux = gz.readFloat();
            f.lo = gz.readFloat();
            f.hi = gz.readFloat();
            f.captured = (uint8_t) gz.readByte();
        }
    }

    const juce::ScopedLock wl (workLock);
    resetData();

    analyzer = std::make_unique<FrameAnalyzer> (sr);
    windowBuf.resize ((size_t) analyzer->window);
    sampleRate = sr;
    hop = analyzer->hop;
    sensitivity = juce::jlimit (0.0f, 1.0f, sens);
    appliedSensitivity = sensitivity.load();

    dirty.assign ((size_t) n, 0);
    {
        const juce::ScopedLock sl (dataLock);
        frames = std::move (loaded);
    }

    resegment();
}

} // namespace contour
