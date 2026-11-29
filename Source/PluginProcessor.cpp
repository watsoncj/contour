#include "PluginProcessor.h"
#include "PluginEditor.h"

static constexpr juce::int32 settingsMagic = 0x43534554; // 'CSET'

ContourProcessor::ContourProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput ("Input", juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true))
{
}

void ContourProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    engine.prepare (sampleRate);
    mono.assign ((size_t) juce::jmax (samplesPerBlock, 4096), 0.0f);
}

bool ContourProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& out = layouts.getMainOutputChannelSet();
    return (out == juce::AudioChannelSet::mono() || out == juce::AudioChannelSet::stereo())
        && out == layouts.getMainInputChannelSet();
}

void ContourProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;

    const int numIn = getTotalNumInputChannels();
    const int n = buffer.getNumSamples();

    for (int c = numIn; c < getTotalNumOutputChannels(); ++c)
        buffer.clear (c, 0, n);

    bool isPlaying = false, haveHostTime = false;
    juce::int64 pos = 0;

    if (auto* ph = getPlayHead())
    {
        if (const auto info = ph->getPosition())
        {
            isPlaying = info->getIsPlaying();

            if (const auto t = info->getTimeInSamples())
            {
                pos = *t;
                haveHostTime = true;
            }
            else if (const auto secs = info->getTimeInSeconds())
            {
                pos = (juce::int64) std::llround (*secs * getSampleRate());
                haveHostTime = true;
            }

            const auto tempo = info->getBpm();
            const auto ppq = info->getPpqPosition();

            if (haveHostTime && tempo && ppq && *tempo > 1.0)
            {
                bpm = *tempo;
                beatOriginSample = (double) pos - *ppq * 60.0 / *tempo * getSampleRate();

                if (const auto sig = info->getTimeSignature(); sig && sig->denominator > 0 && sig->numerator > 0)
                {
                    beatQuarters = 4.0 / sig->denominator;
                    barQuarters = sig->numerator * 4.0 / sig->denominator;
                }
            }
        }
    }

    if (resetFreeRun.exchange (false))
        freeRunPos = 0;

    const bool wantCapture = capture.load();

    if (! haveHostTime)
    {
        // No host timeline (standalone): record end to end while Capture is on.
        pos = freeRunPos;
        isPlaying = wantCapture;
    }

    if (wantCapture && isPlaying && numIn > 0 && n > 0)
    {
        const int chunkMax = (int) mono.size();

        for (int offset = 0; offset < n; offset += chunkMax)
        {
            const int len = juce::jmin (chunkMax, n - offset);
            juce::FloatVectorOperations::copy (mono.data(), buffer.getReadPointer (0, offset), len);

            for (int c = 1; c < numIn; ++c)
                juce::FloatVectorOperations::add (mono.data(), buffer.getReadPointer (c, offset), len);

            if (numIn > 1)
                juce::FloatVectorOperations::multiply (mono.data(), 1.0f / (float) numIn, len);

            engine.pushBlock (pos + offset, mono.data(), len);
        }
    }

    // Edited notes play back from the pitch-shifted render; everything else is the input.
    if (haveHostTime && isPlaying && n > 0)
        engine.mixEdits (pos, buffer.getArrayOfWritePointers(), juce::jmin (numIn, buffer.getNumChannels()), n);

    if (! haveHostTime && isPlaying)
        freeRunPos += n;

    audition.process (buffer.getArrayOfWritePointers(), buffer.getNumChannels(), n);

    hostTransport = haveHostTime;
    playing = isPlaying;
    playheadSample = (double) (haveHostTime ? pos : freeRunPos);
}

void ContourProcessor::clearAll()
{
    engine.clear();
    resetFreeRun = true;
}

void ContourProcessor::getStateInformation (juce::MemoryBlock& dest)
{
    juce::MemoryOutputStream out (dest, false);
    out.writeBool (capture.load());
    engine.saveState (out);

    out.writeInt (settingsMagic);
    out.writeFloat (correctAmount.load());
    out.writeFloat (correctFlatten.load());
    out.writeInt (scaleKey.load());
    out.writeInt (scaleType.load());
    out.writeFloat (tuningA4.load());
}

void ContourProcessor::setStateInformation (const void* data, int size)
{
    if (size < 1)
        return;

    juce::MemoryInputStream in (data, (size_t) size, false);
    capture = in.readBool();
    engine.loadState (in);

    if (! in.isExhausted() && in.readInt() == settingsMagic)
    {
        correctAmount = juce::jlimit (0.0f, 1.0f, in.readFloat());
        correctFlatten = juce::jlimit (0.0f, 1.0f, in.readFloat());
        scaleKey = juce::jlimit (0, 11, in.readInt());
        scaleType = juce::jlimit (0, 4, in.readInt());
        tuningA4 = juce::jlimit (400.0f, 480.0f, in.readFloat());
    }
}

juce::AudioProcessorEditor* ContourProcessor::createEditor()
{
    return new ContourEditor (*this);
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new ContourProcessor();
}
