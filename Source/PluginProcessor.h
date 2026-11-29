#pragma once

#include "Engine.h"
#include <juce_audio_processors/juce_audio_processors.h>

class ContourProcessor : public juce::AudioProcessor
{
public:
    ContourProcessor();

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout&) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override                        { return true; }

    const juce::String getName() const override            { return "Contour"; }
    bool acceptsMidi() const override                      { return false; }
    bool producesMidi() const override                     { return false; }
    double getTailLengthSeconds() const override           { return 0.0; }

    int getNumPrograms() override                          { return 1; }
    int getCurrentProgram() override                       { return 0; }
    void setCurrentProgram (int) override                  {}
    const juce::String getProgramName (int) override       { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;

    void clearAll();

    contour::Engine engine;

    contour::Audition audition;

    std::atomic<bool> capture { true };

    // What "Correct" does.
    std::atomic<float> correctAmount { 1.0f };   // 0..1: how far towards the target pitch
    std::atomic<float> correctFlatten { 0.0f };  // 0..1: how much drift and vibrato to iron out
    std::atomic<int> scaleKey { 0 };             // 0 = C
    std::atomic<int> scaleType { 0 };            // index into contour::scales
    std::atomic<float> tuningA4 { 440.0f };

    static constexpr float defaultAmount = 1.0f, defaultFlatten = 0.0f, defaultA4 = 440.0f, defaultSensitivity = 0.6f;

    // Transport, published by the audio thread for the editor.
    std::atomic<double> playheadSample { 0.0 };
    std::atomic<bool> playing { false };
    std::atomic<bool> hostTransport { false };   // false: free-running (standalone)
    std::atomic<double> bpm { 0.0 };
    std::atomic<double> beatOriginSample { 0.0 }; // timeline sample of quarter-note 0
    std::atomic<double> barQuarters { 4.0 }, beatQuarters { 1.0 };

private:
    std::vector<float> mono;
    juce::int64 freeRunPos = 0;
    std::atomic<bool> resetFreeRun { false };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ContourProcessor)
};
