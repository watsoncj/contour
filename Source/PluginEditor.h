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
    void setUpSlider (juce::Slider&, juce::Label&, const juce::String& name, double min, double max,
                      double step, double defaultValue, const juce::String& suffix);

    ContourProcessor& proc;
    juce::LookAndFeel_V4 look;
    juce::TooltipWindow tooltips { this, 600 };
    TimelineView timeline;

    juce::TextButton captureButton { "Capture" }, followButton { "Follow" },
                     loadButton { "Load audio..." }, fitButton { "Fit" }, clearButton { "Clear" },
                     undoButton { "Undo" }, redoButton { "Redo" },
                     correctButton { "Correct" }, resetButton { "Reset" }, knifeButton { "Knife" };
    juce::Slider sensitivity, amount, flatten, tuning;
    juce::Label sensitivityLabel, amountLabel, flattenLabel, tuningLabel, scaleLabel, status;
    juce::ComboBox keyBox, scaleBox;
    std::unique_ptr<juce::FileChooser> chooser;
};
