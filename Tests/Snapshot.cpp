// Renders the plugin editor offscreen to a PNG: ContourSnapshot <audio file> <out.png> [correct]

#include "PluginEditor.h"

int main (int argc, char** argv)
{
    if (argc < 3)
        return 2;

    juce::ScopedJuceInitialiser_GUI gui;
    const auto cwd = juce::File::getCurrentWorkingDirectory();

    ContourProcessor proc;
    proc.prepareToPlay (48000.0, 512);
    std::unique_ptr<juce::AudioProcessorEditor> editor (proc.createEditor());

    proc.engine.loadFile (cwd.getChildFile (argv[1]));
    for (int i = 0, quiet = 0; i < 2000 && quiet < 4; ++i)
    {
        juce::Thread::sleep (25);
        quiet = proc.engine.isIdle() && ! proc.engine.isBusy() ? quiet + 1 : 0;
    }

    for (auto* child : editor->getChildren())
        if (auto* timeline = dynamic_cast<TimelineView*> (child))
        {
            if (argc > 3)
            {
                timeline->correctPitch();
                juce::Thread::sleep (300);
            }

            timeline->zoomToFit();
        }

    const auto image = editor->createComponentSnapshot (editor->getLocalBounds(), true, 2.0f);
    const auto out = cwd.getChildFile (argv[2]);
    out.deleteFile();
    juce::FileOutputStream stream (out);
    return stream.openedOk() && juce::PNGImageFormat().writeImageToStream (image, stream) ? 0 : 1;
}
