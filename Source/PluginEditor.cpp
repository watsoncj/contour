#include "PluginEditor.h"

namespace
{
constexpr int rowH = 38;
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
    look.setColour (juce::ComboBox::backgroundColourId, juce::Colour (0xff2a2e38));
    look.setColour (juce::ComboBox::textColourId, juce::Colour (0xffc9ced8));
    look.setColour (juce::PopupMenu::backgroundColourId, juce::Colour (0xff23262e));
    look.setColour (juce::PopupMenu::highlightedBackgroundColourId, accent.darker (0.4f));
    look.setColour (juce::Slider::thumbColourId, accent);
    look.setColour (juce::Slider::trackColourId, accent.darker (0.4f));
    look.setColour (juce::Slider::backgroundColourId, juce::Colour (0xff2a2e38));
    look.setColour (juce::Slider::textBoxTextColourId, juce::Colour (0xffc9ced8));
    look.setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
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
    clearButton.onClick = [this] { proc.clearAll(); };
    undoButton.onClick = [this] { proc.engine.undo(); };
    redoButton.onClick = [this] { proc.engine.redo(); };

    correctButton.setTooltip ("Move the selected notes (or all notes) onto the scale, using the settings to the right. "
                              "Double-clicking a note does the same.");
    correctButton.onClick = [this] { timeline.correctPitch(); };
    resetButton.setTooltip ("Return the selected notes (or all notes) to their recorded pitch");
    resetButton.onClick = [this] { timeline.resetPitch(); };

    knifeButton.setClickingTogglesState (true);
    knifeButton.setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xffa594ff).darker (0.2f));
    knifeButton.setTooltip ("Click a note to split it there into pieces that move separately. "
                            "Option-click a cut to remove it.");
    knifeButton.onClick = [this] { timeline.setKnife (knifeButton.getToggleState()); };

    // Every slider goes back to its default on a double-click.
    setUpSlider (sensitivity, sensitivityLabel, "Transients", 0.0, 100.0, 1.0,
                 ContourProcessor::defaultSensitivity * 100.0, " %");
    sensitivity.setValue (proc.engine.getSensitivity() * 100.0, juce::dontSendNotification);
    sensitivity.onValueChange = [this] { proc.engine.setSensitivity ((float) sensitivity.getValue() / 100.0f); };

    setUpSlider (amount, amountLabel, "Amount", 0.0, 100.0, 1.0, ContourProcessor::defaultAmount * 100.0, " %");
    amount.setTooltip ("How far Correct moves a note towards the nearest scale note");
    amount.setValue (proc.correctAmount.load() * 100.0, juce::dontSendNotification);
    amount.onValueChange = [this] { proc.correctAmount = (float) amount.getValue() / 100.0f; };

    setUpSlider (flatten, flattenLabel, "Flatten", 0.0, 100.0, 1.0, ContourProcessor::defaultFlatten * 100.0, " %");
    flatten.setTooltip ("How much of a note's drift and vibrato Correct irons out");
    flatten.setValue (proc.correctFlatten.load() * 100.0, juce::dontSendNotification);
    flatten.onValueChange = [this] { proc.correctFlatten = (float) flatten.getValue() / 100.0f; };

    setUpSlider (tuning, tuningLabel, "A4", 415.0, 466.0, 0.1, ContourProcessor::defaultA4, " Hz");
    tuning.setTooltip ("Reference tuning: the pitch grid, and everything that snaps to it, follows this");
    tuning.setValue (proc.tuningA4.load(), juce::dontSendNotification);
    tuning.onValueChange = [this]
    {
        proc.tuningA4 = (float) tuning.getValue();
        timeline.repaint();
    };

    static const char* keys[] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
    for (int i = 0; i < 12; ++i)
        keyBox.addItem (keys[i], i + 1);
    keyBox.setSelectedId (proc.scaleKey.load() + 1, juce::dontSendNotification);
    keyBox.onChange = [this]
    {
        proc.scaleKey = keyBox.getSelectedId() - 1;
        timeline.repaint();
    };

    for (int i = 0; i < contour::numScales; ++i)
        scaleBox.addItem (contour::scales[i].name, i + 1);
    scaleBox.setSelectedId (proc.scaleType.load() + 1, juce::dontSendNotification);
    scaleBox.setTooltip ("Notes snap to this scale when corrected or dragged");
    scaleBox.onChange = [this]
    {
        proc.scaleType = scaleBox.getSelectedId() - 1;
        timeline.repaint();
    };

    scaleLabel.setText ("Scale", juce::dontSendNotification);
    scaleLabel.setJustificationType (juce::Justification::centredRight);
    status.setJustificationType (juce::Justification::centredRight);

    for (auto* c : std::initializer_list<juce::Component*> { &timeline, &captureButton, &followButton, &loadButton,
                                                             &fitButton, &clearButton, &undoButton, &redoButton,
                                                             &correctButton, &resetButton, &knifeButton, &keyBox,
                                                             &scaleBox, &scaleLabel, &status })
        addAndMakeVisible (c);

    setResizable (true, true);
    setResizeLimits (1060, 400, 2400, 1600);
    setSize (1100, 640);
    startTimerHz (5);
}

ContourEditor::~ContourEditor()
{
    setLookAndFeel (nullptr);
}

void ContourEditor::setUpSlider (juce::Slider& s, juce::Label& label, const juce::String& name, double min,
                                 double max, double step, double defaultValue, const juce::String& suffix)
{
    s.setSliderStyle (juce::Slider::LinearHorizontal);
    s.setTextBoxStyle (juce::Slider::TextBoxRight, false, 62, 20);
    s.setRange (min, max, step);
    s.setTextValueSuffix (suffix);
    s.setDoubleClickReturnValue (true, defaultValue);
    s.setColour (juce::Slider::textBoxOutlineColourId, juce::Colour (0xff3a3f4b));
    s.setColour (juce::Slider::textBoxTextColourId, juce::Colour (0xffc9ced8));
    label.setText (name, juce::dontSendNotification);
    label.setJustificationType (juce::Justification::centredRight);
    addAndMakeVisible (s);
    addAndMakeVisible (label);
}

void ContourEditor::paint (juce::Graphics& g)
{
    g.fillAll (panel);
    g.setColour (juce::Colour (0xff2a2e38));
    g.fillRect (0, rowH, getWidth(), 1);
}

void ContourEditor::resized()
{
    auto area = getLocalBounds();

    auto place = [] (juce::Rectangle<int>& row, juce::Component& c, int width, int gapAfter = 6)
    {
        c.setBounds (row.removeFromLeft (width));
        row.removeFromLeft (gapAfter);
    };

    auto top = area.removeFromTop (rowH).reduced (8, 6);
    place (top, captureButton, 78);
    place (top, followButton, 66);
    place (top, loadButton, 104);
    place (top, fitButton, 44);
    place (top, clearButton, 58, 16);
    place (top, undoButton, 52);
    place (top, redoButton, 52, 10);
    place (top, sensitivityLabel, 74, 0);
    place (top, sensitivity, 180);
    status.setBounds (top);

    auto edit = area.removeFromTop (rowH).reduced (8, 6);
    place (edit, correctButton, 70);
    place (edit, resetButton, 58);
    place (edit, knifeButton, 58, 10);
    place (edit, amountLabel, 58, 0);
    place (edit, amount, 150);
    place (edit, flattenLabel, 54, 0);
    place (edit, flatten, 150);
    place (edit, scaleLabel, 44, 4);
    place (edit, keyBox, 60);
    place (edit, scaleBox, 130, 10);
    place (edit, tuningLabel, 26, 0);
    tuning.setBounds (edit.removeFromLeft (juce::jmin (200, edit.getWidth())));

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

    const auto s = (double) proc.engine.getSensitivity() * 100.0;
    if (! sensitivity.isMouseButtonDown() && std::abs (sensitivity.getValue() - s) > 0.6)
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
