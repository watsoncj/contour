#include "PluginEditor.h"

namespace
{
constexpr int toolbarH = 40;
const juce::Colour panel { 0xff1b1e25 };
const juce::Colour accent { 0xff35c9bd };
}

ContourEditor::ContourEditor (ContourProcessor& p)
    : AudioProcessorEditor (p), proc (p), timeline (p)
{
    look.setColour (juce::TextButton::buttonColourId, juce::Colour (0xff2a2e38));
    look.setColour (juce::TextButton::buttonOnColourId, accent.darker (0.3f));
    look.setColour (juce::TextButton::textColourOffId, juce::Colour (0xffc9ced8));
    look.setColour (juce::TextButton::textColourOnId, juce::Colours::white);
    look.setColour (juce::ComboBox::outlineColourId, juce::Colour (0xff3a3f4b));
    look.setColour (juce::Slider::thumbColourId, accent);
    look.setColour (juce::Slider::trackColourId, accent.darker (0.4f));
    look.setColour (juce::Slider::backgroundColourId, juce::Colour (0xff2a2e38));
    look.setColour (juce::Label::textColourId, juce::Colour (0xffaab2c0));
    setLookAndFeel (&look);

    captureButton.setClickingTogglesState (true);
    captureButton.setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xffd9453d));
    captureButton.setToggleState (proc.capture.load(), juce::dontSendNotification);
    captureButton.setTooltip ("Record incoming audio onto the timeline while the transport runs");
    captureButton.onClick = [this] { proc.capture = captureButton.getToggleState(); };

    followButton.setClickingTogglesState (true);
    followButton.setToggleState (true, juce::dontSendNotification);
    followButton.onClick = [this] { timeline.follow = followButton.getToggleState(); };

    loadButton.onClick = [this]
    {
        chooser = std::make_unique<juce::FileChooser> ("Analyse an audio file", juce::File(),
                                                       "*.wav;*.aif;*.aiff;*.flac;*.mp3;*.m4a;*.ogg");
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                              [this] (const juce::FileChooser& fc)
                              {
                                  if (fc.getResult().existsAsFile())
                                      loadFile (fc.getResult());
                              });
    };

    fitButton.onClick = [this] { timeline.zoomToFit(); };

    correctButton.setTooltip ("Snap the selected notes (or all notes) to the nearest semitone");
    correctButton.onClick = [this] { timeline.correctPitch(); };
    resetButton.setTooltip ("Return the selected notes (or all notes) to their recorded pitch");
    resetButton.onClick = [this] { timeline.resetPitch(); };
    undoButton.onClick = [this] { proc.engine.undo(); };
    redoButton.onClick = [this] { proc.engine.redo(); };
    clearButton.onClick = [this] { proc.clearAll(); };

    sensitivity.setSliderStyle (juce::Slider::LinearHorizontal);
    sensitivity.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
    sensitivity.setRange (0.0, 1.0);
    sensitivity.setValue (proc.engine.getSensitivity(), juce::dontSendNotification);
    sensitivity.onValueChange = [this] { proc.engine.setSensitivity ((float) sensitivity.getValue()); };

    sensitivityLabel.setText ("Transients", juce::dontSendNotification);
    sensitivityLabel.setJustificationType (juce::Justification::centredRight);
    status.setJustificationType (juce::Justification::centredRight);

    for (auto* c : std::initializer_list<juce::Component*> { &timeline, &captureButton, &followButton, &loadButton,
                                                             &fitButton, &clearButton, &correctButton,
                                                             &resetButton, &undoButton, &redoButton, &sensitivity,
                                                             &sensitivityLabel, &status })
        addAndMakeVisible (c);

    setResizable (true, true);
    setResizeLimits (940, 360, 2400, 1600);
    setSize (1080, 600);
    startTimerHz (5);
}

ContourEditor::~ContourEditor()
{
    setLookAndFeel (nullptr);
}

void ContourEditor::paint (juce::Graphics& g)
{
    g.fillAll (panel);
}

void ContourEditor::resized()
{
    auto area = getLocalBounds();
    auto bar = area.removeFromTop (toolbarH).reduced (8, 7);

    captureButton.setBounds (bar.removeFromLeft (78));
    bar.removeFromLeft (6);
    followButton.setBounds (bar.removeFromLeft (66));
    bar.removeFromLeft (6);
    loadButton.setBounds (bar.removeFromLeft (104));
    bar.removeFromLeft (6);
    fitButton.setBounds (bar.removeFromLeft (44));
    bar.removeFromLeft (6);
    clearButton.setBounds (bar.removeFromLeft (58));
    bar.removeFromLeft (16);
    correctButton.setBounds (bar.removeFromLeft (66));
    bar.removeFromLeft (6);
    resetButton.setBounds (bar.removeFromLeft (56));
    bar.removeFromLeft (6);
    undoButton.setBounds (bar.removeFromLeft (52));
    bar.removeFromLeft (6);
    redoButton.setBounds (bar.removeFromLeft (52));
    bar.removeFromLeft (10);
    sensitivityLabel.setBounds (bar.removeFromLeft (74));
    sensitivity.setBounds (bar.removeFromLeft (100));
    status.setBounds (bar);

    timeline.setBounds (area);
}

void ContourEditor::timerCallback()
{
    int notes = 0, onsets = 0;
    proc.engine.getCounts (notes, onsets);

    juce::String text;
    if (proc.engine.isBusy())
        text << "analysing...   ";
    text << notes << (notes == 1 ? " note" : " notes") << "  |  "
         << onsets << (onsets == 1 ? " transient" : " transients");
    status.setText (text, juce::dontSendNotification);

    undoButton.setEnabled (proc.engine.canUndo());
    redoButton.setEnabled (proc.engine.canRedo());

    if (captureButton.getToggleState() != proc.capture.load())
        captureButton.setToggleState (proc.capture.load(), juce::dontSendNotification);

    const auto s = (double) proc.engine.getSensitivity();
    if (! sensitivity.isMouseButtonDown() && std::abs (sensitivity.getValue() - s) > 1.0e-4)
        sensitivity.setValue (s, juce::dontSendNotification);
}

void ContourEditor::loadFile (const juce::File& f)
{
    // A loaded file replaces the timeline, so stop the transport from recording over it.
    proc.capture = false;
    proc.engine.loadFile (f);
    juce::Timer::callAfterDelay (600, [safe = juce::Component::SafePointer<ContourEditor> (this)]
    {
        if (safe != nullptr)
            safe->timeline.zoomToFit();
    });
}

void ContourEditor::filesDropped (const juce::StringArray& files, int, int)
{
    if (files.size() > 0)
        loadFile (juce::File (files[0]));
}
