#pragma once

#include "TimelineView.h"

class ContourEditor : public juce::AudioProcessorEditor,
                      public juce::FileDragAndDropTarget,
                      private juce::Timer
{
public:
    explicit ContourEditor (ContourProcessor&);
    ~ContourEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;

    bool isInterestedInFileDrag (const juce::StringArray&) override { return true; }
    void filesDropped (const juce::StringArray&, int, int) override;

private:
    void timerCallback() override;
    void loadFile (const juce::File&);

    ContourProcessor& proc;
    juce::LookAndFeel_V4 look;
    TimelineView timeline;

    juce::TextButton captureButton { "Capture" }, followButton { "Follow" },
                     loadButton { "Load audio..." }, fitButton { "Fit" }, clearButton { "Clear" },
                     correctButton { "Correct" }, resetButton { "Reset" }, undoButton { "Undo" }, redoButton { "Redo" };
    juce::Slider sensitivity;
    juce::Label sensitivityLabel, status;
    std::unique_ptr<juce::FileChooser> chooser;
};
