#pragma once

#include "PluginProcessor.h"
#include "Scales.h"
#include <juce_gui_basics/juce_gui_basics.h>
#include <set>

/** Piano-roll timeline: waveform lane with transients on top, detected notes
    and their pitch curves below. */
class TimelineView : public juce::Component,
                     private juce::Timer
{
public:
    explicit TimelineView (ContourProcessor&);

    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
    void mouseMagnify (const juce::MouseEvent&, float scale) override;

    void zoomToFit();

    /** Snap the selected notes (or all of them, with nothing selected) to the nearest semitone. */
    void correctPitch();
    /** Put the selected notes (or all of them) back where they were recorded. */
    void resetPitch();

    /** Knife mode: clicking a note splits it there; Option-click removes a cut. */
    void setKnife (bool);

    bool follow = true;

private:
    struct Tick
    {
        float x = 0;
        bool major = false;
        juce::String label;
    };

    void timerCallback() override;
    void buildTicks (std::vector<Tick>&, double sr) const;
    void zoomTime (double factor, float anchorX);
    void clampView();
    void centrePitchOnNotes (bool force);
    int noteAt (juce::Point<float>) const;
    std::vector<contour::Note> editTargets() const;
    float tuneOffset() const;
    float disp (const contour::Note&) const;   // pitch as drawn: edited, on the tuned grid
    float snap (float displayPitch) const;
    void startAudition (const contour::Note&);
    void setAuditionPitch (float midi);

    int gridW() const { return juce::jmax (1, getWidth() - gutterW); }
    int gridH() const { return juce::jmax (1, getHeight() - gridY); }
    float xForSec (double s) const { return (float) (gutterW + (s - scrollSec) * pxPerSec); }
    double secForX (float x) const { return scrollSec + (x - gutterW) / pxPerSec; }
    float yForMidi (float m) const { return (float) gridY + (topMidi - m) * pxPerSemi; }
    float midiForY (float y) const { return topMidi - (y - (float) gridY) / pxPerSemi; }

    static constexpr int gutterW = 52, rulerH = 22, waveH = 58, gridY = rulerH + waveH;

    ContourProcessor& proc;
    contour::Engine& engine;
    contour::Engine::View view;

    double pxPerSec = 120.0, scrollSec = 0.0;
    float pxPerSemi = 16.0f, topMidi = 79.0f;
    bool userMovedPitch = false;

    juce::uint32 lastVersion = 0;
    double lastPlayhead = -1.0, lastBpm = -1.0, lastOrigin = 0.0;
    juce::Point<float> dragStart;
    double dragScrollSec = 0.0;
    float dragTopMidi = 0.0f;
    int hoverNote = -1;

    std::set<int> selected;               // notes, by start frame
    std::vector<contour::Note> dragNotes; // the selection as it was when the drag began
    std::vector<float> dragApplied;       // how far each has been moved so far
    int dragHit = -1;                     // which of dragNotes is under the pointer
    bool movingNotes = false, dragEdited = false, selecting = false, panning = false, knife = false;
    std::set<int> baseSelection;
    juce::Rectangle<float> marquee;
    float knifeX = 0;
};
