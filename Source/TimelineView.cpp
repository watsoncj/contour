#include "TimelineView.h"

using contour::hzToMidi;

namespace
{
namespace col
{
    const juce::Colour bg { 0xff14161b };
    const juce::Colour rowLight { 0xff1b1e25 };
    const juce::Colour rowDark { 0xff15171d };
    const juce::Colour octaveLine { 0xff343a47 };
    const juce::Colour gridMajor { 0xff323743 };
    const juce::Colour gridMinor { 0xff22262f };
    const juce::Colour lane { 0xff0f1115 };
    const juce::Colour wave { 0xff7d8799 };
    const juce::Colour transient { 0xffffb454 };
    const juce::Colour note { 0xff35c9bd };
    const juce::Colour edited { 0xffa594ff };
    const juce::Colour curve { 0xfff2fffd };
    const juce::Colour text { 0xffaab2c0 };
    const juce::Colour playhead { 0xffffffff };
}

bool isBlackKey (int midi)
{
    const int pc = ((midi % 12) + 12) % 12;
    return pc == 1 || pc == 3 || pc == 6 || pc == 8 || pc == 10;
}

// Ableton's convention: MIDI 60 is C3.
juce::String noteName (int midi)
{
    static const char* names[] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
    const int pc = ((midi % 12) + 12) % 12;
    return juce::String (names[pc]) + juce::String ((midi - pc) / 12 - 2);
}

juce::String formatSeconds (double s, double step)
{
    if (step >= 1.0)
    {
        const int total = (int) std::llround (s);
        return juce::String (total / 60) + ":" + juce::String (total % 60).paddedLeft ('0', 2);
    }

    return juce::String (s, step >= 0.1 ? 1 : 2) + "s";
}
} // namespace

TimelineView::TimelineView (ContourProcessor& p) : proc (p), engine (p.engine)
{
    setOpaque (true);
    startTimerHz (30);
}

//==============================================================================
void TimelineView::timerCallback()
{
    const auto v = engine.getVersion();
    const double ph = proc.playheadSample.load();
    const double tempo = proc.bpm.load(), origin = proc.beatOriginSample.load();
    const double sr = engine.getSampleRate();

    bool dirty = ! juce::exactlyEqual (ph, lastPlayhead) || ! juce::exactlyEqual (tempo, lastBpm)
              || ! juce::exactlyEqual (origin, lastOrigin);

    if (v != lastVersion)
    {
        lastVersion = v;
        engine.copyView (0, 0, view);
        centrePitchOnNotes (false);
        dirty = true;
    }

    if (follow && proc.playing.load() && ! isMouseButtonDown())
    {
        const double phSec = ph / sr, viewSec = gridW() / pxPerSec;

        if (phSec < scrollSec || phSec > scrollSec + viewSec * 0.9)
        {
            scrollSec = phSec - viewSec * 0.1;
            clampView();
        }
    }

    lastPlayhead = ph;
    lastBpm = tempo;
    lastOrigin = origin;

    if (dirty)
        repaint();
}

void TimelineView::centrePitchOnNotes (bool force)
{
    if (view.notes.empty() || (userMovedPitch && ! force))
        return;

    std::vector<float> pitches;
    for (auto& n : view.notes)
        pitches.push_back (disp (n));

    auto mid = pitches.begin() + (std::ptrdiff_t) (pitches.size() / 2);
    std::nth_element (pitches.begin(), mid, pitches.end());

    const float visible = (float) gridH() / pxPerSemi;
    const float bottom = topMidi - visible;

    if (force || *mid > topMidi - visible * 0.15f || *mid < bottom + visible * 0.15f)
    {
        topMidi = *mid + visible * 0.5f;
        clampView();
    }
}

void TimelineView::clampView()
{
    pxPerSec = juce::jlimit (2.0, 4000.0, pxPerSec);
    pxPerSemi = juce::jlimit (5.0f, 60.0f, pxPerSemi);
    scrollSec = juce::jmax (-20.0 / pxPerSec, scrollSec);

    const float visible = (float) gridH() / pxPerSemi;
    topMidi = juce::jlimit (juce::jmin (127.5f, 11.5f + visible), 127.5f, topMidi);
}

void TimelineView::zoomTime (double factor, float anchorX)
{
    const double anchorSec = secForX (anchorX);
    pxPerSec = juce::jlimit (2.0, 4000.0, pxPerSec * factor);
    scrollSec = anchorSec - (anchorX - gutterW) / pxPerSec;
    clampView();
    repaint();
}

void TimelineView::zoomToFit()
{
    engine.copyView (0, 0, view);

    int last = 0;
    for (auto& n : view.notes)
        last = juce::jmax (last, n.end);
    for (int o : view.onsets)
        last = juce::jmax (last, o);

    const double fps = engine.getSampleRate() / engine.getHop();
    const double seconds = juce::jmax (1.0, juce::jmax (last, view.totalFrames) / fps);

    pxPerSec = (gridW() - 40) / seconds;
    scrollSec = 0.0;
    clampView();
    scrollSec = -20.0 / pxPerSec;

    if (! view.notes.empty())
    {
        float lo = 200.0f, hi = -200.0f;
        for (auto& n : view.notes)
        {
            lo = juce::jmin (lo, disp (n));
            hi = juce::jmax (hi, disp (n));
        }

        pxPerSemi = juce::jlimit (8.0f, 22.0f, (float) gridH() / (hi - lo + 6.0f));
        topMidi = (hi + lo) * 0.5f + (float) gridH() / pxPerSemi * 0.5f;
        userMovedPitch = true;
        clampView();
    }

    repaint();
}

//==============================================================================
float TimelineView::tuneOffset() const
{
    return 12.0f * std::log2 (proc.tuningA4.load() / 440.0f);
}

float TimelineView::disp (const contour::Note& n) const
{
    return n.pitch + n.shift - tuneOffset();
}

float TimelineView::snap (float displayPitch) const
{
    return contour::snapToScale (displayPitch, proc.scaleKey.load(), proc.scaleType.load());
}

void TimelineView::setKnife (bool on)
{
    knife = on;
    setMouseCursor (on ? juce::MouseCursor::CrosshairCursor : juce::MouseCursor::NormalCursor);
    repaint();
}

int TimelineView::noteAt (juce::Point<float> p) const
{
    if (p.x < (float) gutterW || p.y < (float) gridY)
        return -1;

    const double frame = secForX (p.x) * engine.getSampleRate() / engine.getHop();
    const float midi = midiForY (p.y);

    for (int i = 0; i < (int) view.notes.size(); ++i)
    {
        const auto& n = view.notes[(size_t) i];
        if (frame >= n.start && frame < n.end && std::abs (midi - disp (n)) < 0.6f)
            return i;
    }

    return -1;
}

std::vector<contour::Note> TimelineView::editTargets() const
{
    if (selected.empty())
        return view.notes;

    std::vector<contour::Note> targets;
    for (auto& n : view.notes)
        if (selected.count (n.start) > 0)
            targets.push_back (n);
    return targets;
}

void TimelineView::correctPitch()
{
    engine.copyView (0, 0, view);
    const float amount = proc.correctAmount.load();

    std::vector<contour::Engine::Correction> corrections;
    for (auto& n : editTargets())
    {
        const float current = disp (n);
        corrections.push_back ({ n.start, n.end, n.pitch, n.shift + (snap (current) - current) * amount });
    }

    if (! corrections.empty())
    {
        engine.pushUndo();
        engine.applyCorrection (corrections, proc.correctFlatten.load());
    }
}

void TimelineView::resetPitch()
{
    engine.copyView (0, 0, view);
    std::vector<contour::Engine::NoteShift> edits;
    for (auto& n : editTargets())
        edits.push_back ({ n.start, n.end, 0.0f });

    if (! edits.empty())
    {
        engine.pushUndo();
        engine.setShifts (edits);
    }
}

void TimelineView::startAudition (const contour::Note& n)
{
    std::vector<float> grain;
    float period = 0, midi = 0;

    if (engine.grainForNote (n.start, n.end, grain, period, midi))
    {
        proc.audition.setGrain (grain, period);
        setAuditionPitch (n.pitch + n.shift);
        proc.audition.start();
    }
}

void TimelineView::setAuditionPitch (float midi)
{
    const double hz = 440.0 * std::pow (2.0, ((double) midi - 69.0) / 12.0);
    proc.audition.setTargetPeriod ((float) (engine.getSampleRate() / hz));
}

void TimelineView::mouseDown (const juce::MouseEvent& e)
{
    dragStart = e.position;
    dragScrollSec = scrollSec;
    dragTopMidi = topMidi;
    movingNotes = dragEdited = selecting = panning = false;

    const int hit = noteAt (e.position);
    const double fps = engine.getSampleRate() / engine.getHop();

    if (knife)
    {
        if (e.mods.isAltDown())
        {
            for (int c : view.cuts)
            {
                if (std::abs (xForSec (c / fps) - e.position.x) < 5.0f)
                {
                    engine.pushUndo();
                    engine.removeCut (c);
                    break;
                }
            }
        }
        else if (hit >= 0)
        {
            const auto& n = view.notes[(size_t) hit];
            const int frame = (int) std::lround (secForX (e.position.x) * fps);

            if (frame > n.start + 1 && frame < n.end - 1)
            {
                engine.pushUndo();
                engine.addCut (frame);
            }
        }

        return;
    }

    if (hit >= 0)
    {
        const int key = view.notes[(size_t) hit].start;

        if (e.mods.isShiftDown())
        {
            if (selected.erase (key) == 0)
                selected.insert (key);
        }
        else if (selected.count (key) == 0)
        {
            selected = { key };
        }

        dragNotes.clear();
        dragHit = -1;
        for (auto& n : view.notes)
        {
            if (selected.count (n.start) > 0)
            {
                if (n.start == key)
                    dragHit = (int) dragNotes.size();
                dragNotes.push_back (n);
            }
        }

        dragApplied.assign (dragNotes.size(), 0.0f);
        movingNotes = ! dragNotes.empty();

        // hold the note for as long as the mouse is down on it
        startAudition (view.notes[(size_t) hit]);
    }
    else if (e.position.y >= (float) gridY && e.position.x >= (float) gutterW)
    {
        selecting = true;
        baseSelection = e.mods.isShiftDown() ? selected : std::set<int>();
        selected = baseSelection;
        marquee = {};
    }
    else
    {
        panning = true;
    }

    repaint();
}

void TimelineView::mouseDrag (const juce::MouseEvent& e)
{
    if (knife)
        return;

    if (movingNotes)
    {
        const float dy = e.position.y - dragStart.y;
        if (! dragEdited && std::abs (dy) < 3.0f)
            return;

        if (! dragEdited)
        {
            engine.pushUndo();
            dragEdited = true;
        }

        // Notes land on the scale; hold Option to place them freely.
        std::vector<contour::Engine::NoteShift> edits;
        for (size_t i = 0; i < dragNotes.size(); ++i)
        {
            const auto& n = dragNotes[i];
            const float current = disp (n);
            float target = current - dy / pxPerSemi;
            if (! e.mods.isAltDown())
                target = snap (target);

            const float delta = target - current;
            edits.push_back ({ n.start, n.end, delta - dragApplied[i] });
            dragApplied[i] = delta;

            if ((int) i == dragHit)
                setAuditionPitch (n.pitch + n.shift + delta);
        }

        engine.setShifts (edits, true);
        return;
    }

    if (selecting)
    {
        marquee = juce::Rectangle<float> (dragStart, e.position);
        const double fps = engine.getSampleRate() / engine.getHop();
        const double f0 = secForX (marquee.getX()) * fps, f1 = secForX (marquee.getRight()) * fps;
        const float hi = midiForY (marquee.getY()) + 0.5f, lo = midiForY (marquee.getBottom()) - 0.5f;

        selected = baseSelection;
        for (auto& n : view.notes)
            if (n.end > f0 && n.start < f1 && disp (n) > lo && disp (n) < hi)
                selected.insert (n.start);

        repaint();
        return;
    }

    if (panning)
    {
        scrollSec = dragScrollSec - (e.position.x - dragStart.x) / pxPerSec;
        clampView();
        repaint();
    }
}

void TimelineView::mouseUp (const juce::MouseEvent&)
{
    proc.audition.stop();
    movingNotes = selecting = panning = false;
    marquee = {};
    repaint();
}

void TimelineView::mouseMove (const juce::MouseEvent& e)
{
    const int found = noteAt (e.position);

    if (found != hoverNote || knife)
    {
        hoverNote = found;
        knifeX = e.position.x;
        repaint();
    }
}

void TimelineView::mouseExit (const juce::MouseEvent&)
{
    if (hoverNote >= 0)
    {
        hoverNote = -1;
        repaint();
    }
}

void TimelineView::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (knife)
        return;

    if (noteAt (e.position) >= 0)
        correctPitch(); // mouseDown has already selected it
    else
        zoomToFit();
}

void TimelineView::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
{
    if (e.mods.isCommandDown() || e.mods.isCtrlDown())
    {
        zoomTime (std::exp (w.deltaY * 2.0), e.position.x);
        return;
    }

    if (e.mods.isAltDown())
    {
        const float anchor = midiForY (e.position.y);
        pxPerSemi = juce::jlimit (5.0f, 60.0f, pxPerSemi * std::exp (w.deltaY * 2.0f));
        topMidi = anchor + (e.position.y - (float) gridY) / pxPerSemi;
        userMovedPitch = true;
    }
    else
    {
        float dx = w.deltaX, dy = w.deltaY;
        if (e.mods.isShiftDown() && juce::exactlyEqual (dx, 0.0f))
            std::swap (dx, dy);

        scrollSec -= dx * 300.0 / pxPerSec;

        if (! juce::exactlyEqual (dy, 0.0f))
        {
            topMidi += dy * 300.0f / pxPerSemi;
            userMovedPitch = true;
        }
    }

    clampView();
    repaint();
}

void TimelineView::mouseMagnify (const juce::MouseEvent& e, float scale)
{
    zoomTime (scale, e.position.x);
}

//==============================================================================
void TimelineView::buildTicks (std::vector<Tick>& ticks, double sr) const
{
    ticks.clear();
    const double endSec = scrollSec + gridW() / pxPerSec;
    const double tempo = proc.bpm.load();

    if (tempo > 1.0 && proc.hostTransport.load())
    {
        const double quarter = 60.0 / tempo;
        const double origin = proc.beatOriginSample.load() / sr;
        const double barSec = proc.barQuarters.load() * quarter;
        const double beatSec = proc.beatQuarters.load() * quarter;

        juce::int64 barStep = 1;
        while (barSec * pxPerSec * (double) barStep < 64.0)
            barStep *= 2;

        const bool showBeats = barStep == 1 && beatSec * pxPerSec >= 14.0;
        const int beatsPerBar = juce::jmax (1, (int) std::lround (barSec / beatSec));

        auto bar = (juce::int64) std::floor ((scrollSec - origin) / barSec);
        bar -= ((bar % barStep) + barStep) % barStep;

        for (; origin + (double) bar * barSec <= endSec; bar += barStep)
        {
            const double t = origin + (double) bar * barSec;
            ticks.push_back ({ xForSec (t), true, juce::String (bar + 1) });

            if (showBeats)
                for (int b = 1; b < beatsPerBar; ++b)
                    ticks.push_back ({ xForSec (t + b * beatSec), false, {} });
        }

        return;
    }

    static const double steps[] = { 0.05, 0.1, 0.2, 0.5, 1, 2, 5, 10, 15, 30, 60, 120, 300 };
    double step = steps[std::size (steps) - 1];
    for (double s : steps)
    {
        if (s * pxPerSec >= 70.0)
        {
            step = s;
            break;
        }
    }

    const double minor = step / 5.0;
    const bool showMinor = minor * pxPerSec >= 10.0;

    for (auto k = (juce::int64) std::floor (scrollSec / step); (double) k * step <= endSec; ++k)
    {
        const double t = (double) k * step;
        if (t >= -1.0e-9)
            ticks.push_back ({ xForSec (t), true, formatSeconds (t, step) });

        if (showMinor)
            for (int m = 1; m < 5; ++m)
                if (t + m * minor >= 0.0)
                    ticks.push_back ({ xForSec (t + m * minor), false, {} });
    }
}

void TimelineView::paint (juce::Graphics& g)
{
    const double sr = engine.getSampleRate();
    const int hop = engine.getHop();
    const double fps = sr / hop;
    const int w = getWidth(), h = getHeight();
    const float left = (float) gutterW, top = (float) gridY;
    const double viewSec = gridW() / pxPerSec;

    engine.copyView ((int) std::floor (scrollSec * fps) - 2,
                     (int) std::ceil ((scrollSec + viewSec) * fps) + 2, view);

    const int viewEnd = view.firstFrame + (int) view.frames.size();
    const float off = tuneOffset();
    const int key = proc.scaleKey.load(), scaleType = proc.scaleType.load();
    auto xForFrame = [&] (double frame) { return xForSec (frame / fps); };

    std::vector<Tick> ticks;
    buildTicks (ticks, sr);

    g.fillAll (col::bg);

    // ---- pitch grid ---------------------------------------------------------
    {
        juce::Graphics::ScopedSaveState save (g);
        g.reduceClipRegion (gutterW, gridY, gridW(), gridH());

        const int kHi = (int) std::ceil (topMidi) + 1;
        const int kLo = (int) std::floor (midiForY ((float) h)) - 1;

        for (int k = kLo; k <= kHi; ++k)
        {
            const float y = yForMidi ((float) k + 0.5f);
            // with a scale chosen, the lit rows are the notes that belong to it
            const bool dark = scaleType == 0 ? isBlackKey (k) : ! contour::inScale (k, key, scaleType);
            g.setColour (dark ? col::rowDark : col::rowLight);
            g.fillRect (left, y, (float) gridW(), pxPerSemi);

            if (((k % 12) + 12) % 12 == 0)
            {
                g.setColour (col::octaveLine);
                g.fillRect (left, y + pxPerSemi - 0.5f, (float) gridW(), 1.0f);
            }
        }

        for (auto& t : ticks)
        {
            g.setColour (t.major ? col::gridMajor : col::gridMinor);
            g.fillRect (t.x, top, 1.0f, (float) gridH());
        }

        // transients, running down through the notes
        g.setColour (col::transient.withAlpha (0.22f));
        for (int o : view.onsets)
        {
            const float x = xForFrame (o);
            if (x >= left && x <= (float) w)
                g.fillRect (x, top, 1.0f, (float) gridH());
        }

        // notes
        const float maxHalf = juce::jmax (3.0f, pxPerSemi * 0.46f);
        const float peak = juce::jmax (1.0e-6f, view.peakRms);

        for (int ni = 0; ni < (int) view.notes.size(); ++ni)
        {
            const auto& n = view.notes[(size_t) ni];
            const float x0 = xForFrame (n.start), x1 = xForFrame (n.end);
            if (x1 < left || x0 > (float) w)
                continue;

            const float yc = yForMidi (disp (n));
            const int a = juce::jmax (n.start, view.firstFrame), b = juce::jmin (n.end, viewEnd);
            const bool hovered = ni == hoverNote, isSelected = selected.count (n.start) > 0;
            const bool moved = std::abs (n.shift) > 0.005f;
            const auto base = moved ? col::edited : col::note;
            const auto fill = hovered ? base.brighter (0.35f) : base;

            if (moved)
            {
                // where it was recorded
                g.setColour (col::note.withAlpha (0.45f));
                g.drawRoundedRectangle (x0, yForMidi (n.pitch - off) - maxHalf * 0.7f, juce::jmax (2.0f, x1 - x0),
                                        maxHalf * 1.4f, 3.0f, 1.0f);
            }

            if (b - a < 3 || x1 - x0 < 5.0f)
            {
                g.setColour (fill.withAlpha (0.85f));
                g.fillRoundedRectangle (x0, yc - maxHalf * 0.6f, juce::jmax (2.0f, x1 - x0), maxHalf * 1.2f, 1.5f);
                continue;
            }

            const int stride = juce::jmax (1, (int) ((float) (b - a) / juce::jmax (1.0f, (x1 - x0) * 0.5f)));

            const float xa = xForFrame (a), xb = xForFrame (b);
            juce::Path blob;
            std::vector<juce::Point<float>> pts;
            for (int i = a; i < b; i += stride)
            {
                const auto& f = view.frames[(size_t) (i - view.firstFrame)];
                const float env = std::sqrt (juce::jlimit (0.0f, 1.0f, f.rms / peak));
                const float x = xForFrame (i);
                // round the ends off so a note reads as a blob rather than a box
                const float taper = std::sqrt (juce::jlimit (0.0f, 1.0f, (juce::jmin (x - xa, xb - x) + 1.0f) / 7.0f));
                pts.emplace_back (x, juce::jmax (1.5f, env * taper * maxHalf));
            }

            blob.startNewSubPath (xa, yc);
            for (auto& p : pts)
                blob.lineTo (p.x, yc - p.y);
            blob.lineTo (xb, yc);
            for (auto it = pts.rbegin(); it != pts.rend(); ++it)
                blob.lineTo (it->x, yc + it->y);
            blob.closeSubPath();

            g.setColour (fill.withAlpha (0.78f));
            g.fillPath (blob);
            g.setColour (isSelected ? juce::Colours::white : fill.brighter (0.5f));
            g.strokePath (blob, juce::PathStrokeType (isSelected ? 1.8f : 1.0f));

            // pitch curve
            juce::Path curve;
            bool open = false;
            for (int i = a; i < b; i += stride)
            {
                const auto& f = view.frames[(size_t) (i - view.firstFrame)];
                const float m = f.f0 > 0 ? hzToMidi (f.f0) : 0.0f;

                if (f.f0 > 0 && f.conf >= contour::voicedConfidence && std::abs (m - n.pitch) < 3.0f)
                {
                    const juce::Point<float> p (xForFrame (i), yForMidi (m + view.shifts[(size_t) (i - view.firstFrame)] - off));
                    if (open)
                        curve.lineTo (p);
                    else
                        curve.startNewSubPath (p);
                    open = true;
                }
                else
                {
                    open = false;
                }
            }

            g.setColour (col::curve.withAlpha (0.9f));
            g.strokePath (curve, juce::PathStrokeType (1.2f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

            if (knife && hovered && knifeX > x0 && knifeX < x1)
            {
                g.setColour (juce::Colours::white);
                g.fillRect (knifeX - 0.5f, yc - maxHalf - 5.0f, 1.5f, maxHalf * 2.0f + 10.0f);
            }

            if (x1 - x0 > 40.0f && pxPerSemi >= 12.0f)
            {
                g.setColour (col::text.withAlpha (0.85f));
                g.setFont (juce::FontOptions (10.0f));
                g.drawText (noteName ((int) std::lround (disp (n))),
                            juce::Rectangle<float> (juce::jmax (x0, left) + 3.0f, yc - maxHalf - 12.0f, 36.0f, 11.0f),
                            juce::Justification::centredLeft, false);
            }
        }

        if (selecting && ! marquee.isEmpty())
        {
            g.setColour (juce::Colours::white.withAlpha (0.07f));
            g.fillRect (marquee);
            g.setColour (juce::Colours::white.withAlpha (0.55f));
            g.drawRect (marquee, 1.0f);
        }

        if (view.totalFrames == 0)
        {
            g.setColour (col::text.withAlpha (0.7f));
            g.setFont (juce::FontOptions (15.0f));
            g.drawFittedText (proc.hostTransport.load()
                                  ? "Press play in Live with Capture on, or drop an audio file here.\nThen drag notes up or down to change their pitch."
                                  : "Turn Capture on to record the input, or drop an audio file here.",
                              juce::Rectangle<int> (gutterW, gridY, gridW(), gridH()).reduced (20),
                              juce::Justification::centred, 3);
        }
    }

    // ---- waveform lane with transient markers ------------------------------
    {
        juce::Graphics::ScopedSaveState save (g);
        const juce::Rectangle<int> lane (gutterW, rulerH, gridW(), waveH);
        g.reduceClipRegion (lane);
        g.setColour (col::lane);
        g.fillRect (lane);

        const float mid = (float) lane.getCentreY(), halfH = waveH * 0.5f - 3.0f;
        const float gain = 1.0f / juce::jmax (0.05f, juce::jmin (1.0f, view.peakRms * 3.0f));

        g.setColour (col::wave);
        int column = std::numeric_limits<int>::min();
        float lo = 0, hi = 0;
        bool any = false;

        auto flush = [&]
        {
            if (any)
            {
                const float y0 = mid - juce::jlimit (-1.0f, 1.0f, hi * gain) * halfH;
                const float y1 = mid - juce::jlimit (-1.0f, 1.0f, lo * gain) * halfH;
                g.fillRect ((float) column, y0, 1.0f, juce::jmax (1.0f, y1 - y0));
            }
            any = false;
        };

        const float framePx = (float) (pxPerSec / fps);

        for (int i = 0; i < (int) view.frames.size(); ++i)
        {
            const auto& f = view.frames[(size_t) i];
            if (! f.captured)
                continue;

            const float x = xForFrame (view.firstFrame + i);

            if (framePx > 1.5f)
            {
                const float y0 = mid - juce::jlimit (-1.0f, 1.0f, f.hi * gain) * halfH;
                const float y1 = mid - juce::jlimit (-1.0f, 1.0f, f.lo * gain) * halfH;
                g.fillRect (x, y0, framePx + 0.5f, juce::jmax (1.0f, y1 - y0));
                continue;
            }

            const int c = (int) std::floor (x);
            if (c != column)
            {
                flush();
                column = c;
                lo = f.lo;
                hi = f.hi;
            }
            else
            {
                lo = juce::jmin (lo, f.lo);
                hi = juce::jmax (hi, f.hi);
            }
            any = true;
        }
        flush();

        g.setColour (col::transient);
        for (int o : view.onsets)
        {
            const float x = xForFrame (o);
            if (x < left - 6.0f || x > (float) w + 6.0f)
                continue;

            g.fillRect (x, (float) rulerH, 1.0f, (float) waveH);
            juce::Path flag;
            flag.addTriangle (x - 4.0f, (float) rulerH, x + 4.0f, (float) rulerH, x, (float) rulerH + 6.0f);
            g.fillPath (flag);
        }
    }

    // ---- ruler --------------------------------------------------------------
    {
        juce::Graphics::ScopedSaveState save (g);
        g.reduceClipRegion (gutterW, 0, gridW(), rulerH);
        g.setColour (col::rowLight);
        g.fillRect (gutterW, 0, gridW(), rulerH);
        g.setFont (juce::FontOptions (11.0f));

        for (auto& t : ticks)
        {
            g.setColour (col::octaveLine);
            g.fillRect (t.x, t.major ? 0.0f : (float) rulerH - 5.0f, 1.0f, (float) rulerH);

            if (t.major)
            {
                g.setColour (col::text);
                g.drawText (t.label, juce::Rectangle<float> (t.x + 4.0f, 0.0f, 80.0f, (float) rulerH),
                            juce::Justification::centredLeft, false);
            }
        }
    }

    // ---- playhead -----------------------------------------------------------
    {
        const float x = xForSec (proc.playheadSample.load() / sr);
        if (x >= left && x <= (float) w)
        {
            g.setColour (col::playhead.withAlpha (0.85f));
            g.fillRect (x, 0.0f, 1.0f, (float) h);
        }
    }

    // ---- keyboard gutter ----------------------------------------------------
    {
        juce::Graphics::ScopedSaveState save (g);
        g.setColour (col::bg);
        g.fillRect (0, 0, gutterW, h);
        g.reduceClipRegion (0, gridY, gutterW, gridH());
        g.setFont (juce::FontOptions (juce::jlimit (8.0f, 11.0f, pxPerSemi - 2.0f)));

        const int kHi = (int) std::ceil (topMidi) + 1;
        const int kLo = (int) std::floor (midiForY ((float) h)) - 1;

        for (int k = kLo; k <= kHi; ++k)
        {
            const float y = yForMidi ((float) k + 0.5f);
            const bool black = isBlackKey (k);
            g.setColour (black ? juce::Colour (0xff23262e) : juce::Colour (0xffc9ced8));
            g.fillRect (0.0f, y + 0.5f, black ? gutterW * 0.62f : (float) gutterW - 1.0f, pxPerSemi - 1.0f);

            const bool isC = ((k % 12) + 12) % 12 == 0;
            if (! black && (isC || pxPerSemi >= 15.0f))
            {
                g.setColour (juce::Colour (0xff3a3f4b));
                g.drawText (noteName (k), juce::Rectangle<float> (0.0f, y, (float) gutterW - 5.0f, pxPerSemi),
                            juce::Justification::centredRight, false);
            }
        }
    }

    g.setColour (col::octaveLine);
    g.fillRect (0, gridY - 1, w, 1);
    g.fillRect (gutterW - 1, 0, 1, h);

    // ---- hover readout ------------------------------------------------------
    if (hoverNote >= 0 && hoverNote < (int) view.notes.size())
    {
        const auto& n = view.notes[(size_t) hoverNote];
        const int nearest = (int) std::lround (disp (n));
        const int cents = (int) std::lround ((disp (n) - (float) nearest) * 100.0f);
        const int movedCents = (int) std::lround (n.shift * 100.0f);

        juce::String text = noteName (nearest) + (cents >= 0 ? "  +" : "  ") + juce::String (cents) + " ct"
                          + "     start " + juce::String (n.start / fps, 2) + " s"
                          + "     length " + juce::String ((int) std::lround ((n.end - n.start) / fps * 1000.0)) + " ms";
        if (movedCents != 0)
            text << "     moved " << (movedCents > 0 ? "+" : "") << movedCents << " ct";

        const float boxW = movedCents != 0 ? 420.0f : 310.0f;
        const juce::Rectangle<float> box ((float) w - boxW - 8.0f, top + 8.0f, boxW, 24.0f);
        g.setColour (col::lane.withAlpha (0.92f));
        g.fillRoundedRectangle (box, 5.0f);
        g.setColour (col::note);
        g.drawRoundedRectangle (box, 5.0f, 1.0f);
        g.setColour (col::curve);
        g.setFont (juce::FontOptions (12.5f));
        g.drawText (text, box.reduced (8.0f, 0.0f), juce::Justification::centredLeft, false);
    }
}
