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

    std::atomic<bool> capture { true };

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
