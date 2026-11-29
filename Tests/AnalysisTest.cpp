#include "Engine.h"
#include "Scales.h"

#include <algorithm>
#include <cstdio>

using namespace contour;

namespace
{
struct Tone
{
    double start, length;
    int midi;
    double vibratoSemis;
};

void waitUntilIdle (Engine& e)
{
    int quiet = 0;
    for (int i = 0; i < 2000 && quiet < 4; ++i)
    {
        juce::Thread::sleep (25);
        quiet = e.isIdle() && ! e.isBusy() ? quiet + 1 : 0;
    }
}

void print (const Engine::View& v, double fps)
{
    std::printf ("%d notes, %d transients\n", (int) v.notes.size(), (int) v.onsets.size());
    for (auto& n : v.notes)
        std::printf ("  note  %7.3fs  len %4dms  midi %6.2f  level %.3f\n",
                     n.start / fps, (int) ((n.end - n.start) / fps * 1000), (double) n.pitch, (double) n.level);
    for (int o : v.onsets)
        std::printf ("  transient %7.3fs  flux %.1f\n", o / fps, (double) v.frames[(size_t) o].flux);
}

int runFile (const juce::File& f)
{
    Engine e;
    e.prepare (48000.0);
    e.loadFile (f);
    waitUntilIdle (e);

    Engine::View v;
    e.copyView (0, 1 << 30, v);
    print (v, e.getSampleRate() / e.getHop());

    // Snap every note to a semitone, play that back, and analyse the result.
    std::vector<Engine::NoteShift> edits;
    for (auto& n : v.notes)
        edits.push_back ({ n.start, n.end, std::round (n.pitch) - n.pitch });
    e.setShifts (edits);
    waitUntilIdle (e);

    std::vector<float> wet ((size_t) v.totalFrames * (size_t) e.getHop(), 0.0f);
    for (size_t pos = 0; pos < wet.size(); pos += 512)
    {
        float* channel = wet.data() + pos;
        e.mixEdits ((juce::int64) pos, &channel, 1, (int) std::min<size_t> (512, wet.size() - pos));
    }

    Engine second;
    second.prepare (48000.0);
    for (size_t pos = 0; pos < wet.size(); pos += 4096)
    {
        second.pushBlock ((juce::int64) pos, wet.data() + pos, (int) std::min<size_t> (4096, wet.size() - pos));
        juce::Thread::sleep (1);
    }
    waitUntilIdle (second);
    Engine::View sv;
    second.copyView (0, 1 << 30, sv);

    // Compare each steady note with the same note after correction (gliding
    // speech gets split differently once it has been edited, so skip those).
    std::vector<float> before, after;
    for (auto& n : v.notes)
    {
        if (n.end - n.start < 20)
            continue;

        for (auto& m : sv.notes)
        {
            if (std::abs (m.start - n.start) <= 3 && std::abs (m.end - n.end) <= 3)
            {
                before.push_back (std::abs (n.pitch - std::round (n.pitch)) * 100.0f);
                after.push_back (std::abs (m.pitch - std::round (n.pitch)) * 100.0f);
            }
        }
    }

    auto median = [] (std::vector<float> values)
    {
        std::sort (values.begin(), values.end());
        return values.empty() ? 0.0f : values[values.size() / 2];
    };

    std::printf ("%d steady notes: median %.1f ct from the semitone before correction, %.1f ct after; worst after %.1f ct\n",
                 (int) before.size(), (double) median (before), (double) median (after),
                 after.empty() ? 0.0 : (double) *std::max_element (after.begin(), after.end()));
    return 0;
}

int runSynthetic()
{
    const double sr = 48000.0;
    const std::vector<Tone> tones {
        { 0.50, 0.40, 57, 0.0 },   // separated notes
        { 1.00, 0.40, 60, 0.0 },
        { 1.50, 0.60, 64, 0.3 },   // with vibrato
        { 2.10, 0.30, 62, 0.0 },   // legato: no gap into the next two
        { 2.40, 0.30, 65, 0.0 },
        { 2.70, 0.50, 69, 0.0 },
        { 3.50, 0.50, 45, 0.0 },   // low
        { 4.20, 0.25, 81, 0.0 },   // high
    };

    std::vector<float> audio ((size_t) (sr * 5.0), 0.0f);
    juce::Random rng (7);
    for (auto& s : audio)
        s = (rng.nextFloat() - 0.5f) * 0.002f;

    for (auto& t : tones)
    {
        const int a = (int) (t.start * sr), len = (int) (t.length * sr);
        double phase = 0;
        for (int i = 0; i < len; ++i)
        {
            const double time = i / sr;
            const double midi = t.midi + t.vibratoSemis * std::sin (juce::MathConstants<double>::twoPi * 5.5 * time);
            phase += juce::MathConstants<double>::twoPi * 440.0 * std::pow (2.0, (midi - 69.0) / 12.0) / sr;
            const double env = std::min (1.0, i / (0.004 * sr)) * std::min (1.0, (len - i) / (0.01 * sr));
            double s = 0;
            for (int h = 1; h <= 6; ++h)
                s += std::sin (phase * h) / h;
            audio[(size_t) (a + i)] += (float) (0.25 * env * s);
        }
    }

    Engine e;
    e.prepare (sr);

    // Deliver it the way a host would: odd block sizes, in real-time-sized bursts.
    for (size_t pos = 0; pos < audio.size();)
    {
        const int n = (int) std::min<size_t> (audio.size() - pos, (size_t) (64 + rng.nextInt (700)));
        e.pushBlock ((juce::int64) pos, audio.data() + pos, n);
        pos += (size_t) n;
        if (rng.nextInt (8) == 0)
            juce::Thread::sleep (2);
    }

    waitUntilIdle (e);

    Engine::View v;
    e.copyView (0, 1 << 30, v);
    const double fps = e.getSampleRate() / e.getHop();
    print (v, fps);

    int failures = 0;
    auto check = [&] (bool ok, const juce::String& what)
    {
        if (! ok)
        {
            ++failures;
            std::printf ("FAIL: %s\n", what.toRawUTF8());
        }
    };

    check (v.notes.size() == tones.size(), "expected " + juce::String ((int) tones.size()) + " notes");

    for (auto& t : tones)
    {
        const Note* match = nullptr;
        for (auto& n : v.notes)
            if (std::abs (n.start / fps - t.start) < 0.04)
                match = &n;

        const juce::String name = "tone at " + juce::String (t.start, 2) + "s";
        check (match != nullptr, name + ": no note starts there");

        if (match != nullptr)
        {
            check (std::abs (match->pitch - (float) t.midi) < 0.15f, name + ": pitch " + juce::String (match->pitch, 2));
            check (std::abs ((match->end - match->start) / fps - t.length) < 0.06, name + ": wrong length");
        }

        bool onset = false;
        for (int o : v.onsets)
            onset = onset || std::abs (o / fps - t.start) < 0.03;
        check (onset, name + ": no transient");
    }

    check (v.onsets.size() <= tones.size() + 1, "spurious transients");

    // ---- pitch editing: move two notes, play the result back out, re-analyse it
    auto noteAt = [&] (const Engine::View& view, double seconds) -> const Note*
    {
        for (auto& n : view.notes)
            if (std::abs (n.start / fps - seconds) < 0.04)
                return &n;
        return nullptr;
    };

    auto playBack = [&] (Engine& engine)
    {
        std::vector<float> out (audio);
        for (size_t pos = 0; pos < out.size(); pos += 512)
        {
            float* channel = out.data() + pos;
            engine.mixEdits ((juce::int64) pos, &channel, 1, (int) std::min<size_t> (512, out.size() - pos));
        }
        return out;
    };

    auto analyse = [&] (const std::vector<float>& signal)
    {
        Engine second;
        second.prepare (sr);
        for (size_t pos = 0; pos < signal.size(); pos += 4096)
        {
            second.pushBlock ((juce::int64) pos, signal.data() + pos, (int) std::min<size_t> (4096, signal.size() - pos));
            juce::Thread::sleep (1);
        }
        waitUntilIdle (second);
        Engine::View view;
        second.copyView (0, 1 << 30, view);
        return view;
    };

    const std::vector<std::pair<double, float>> moves { { 0.50, 2.0f }, { 1.50, -1.0f }, { 3.50, 0.37f }, { 2.40, -3.0f } };
    {
        std::vector<Engine::NoteShift> edits;
        for (auto& [time, semis] : moves)
            if (auto* n = noteAt (v, time))
                edits.push_back ({ n->start, n->end, semis });

        check (edits.size() == moves.size(), "notes to edit not found");
        e.pushUndo();
        e.setShifts (edits);
        waitUntilIdle (e);

        const auto shifted = playBack (e);
        const auto sv = analyse (shifted);
        std::printf ("after editing:\n");
        print (sv, fps);
        check (sv.notes.size() == tones.size(), "editing changed the number of notes");

        for (auto& t : tones)
        {
            float want = (float) t.midi;
            for (auto& [time, semis] : moves)
                if (std::abs (time - t.start) < 0.01)
                    want += semis;

            const auto* n = noteAt (sv, t.start);
            const auto* before = noteAt (v, t.start);
            const juce::String name = "edited tone at " + juce::String (t.start, 2) + "s";
            check (n != nullptr, name + ": missing");

            if (n != nullptr && before != nullptr)
            {
                check (std::abs (n->pitch - want) < 0.12f, name + ": pitch " + juce::String (n->pitch, 2) + ", wanted " + juce::String (want, 2));
                check (std::abs (20.0f * std::log10 (n->level / before->level)) < 2.5f, name + ": level changed");
            }
        }

        // untouched material must come back bit for bit
        bool identical = true;
        for (auto i = (size_t) (1.05 * sr); i < (size_t) (1.35 * sr); ++i)
            identical = identical && juce::exactlyEqual (shifted[i], audio[i]);
        check (identical, "unedited audio was altered");

        // edits and audio survive a save/load, and undo removes them
        juce::MemoryOutputStream saved;
        e.saveState (saved);
        Engine reloaded;
        juce::MemoryInputStream savedIn (saved.getData(), saved.getDataSize(), false);
        reloaded.loadState (savedIn);
        waitUntilIdle (reloaded);
        const auto rv2 = analyse (playBack (reloaded));
        const auto* moved = noteAt (rv2, 0.50);
        check (moved != nullptr && std::abs (moved->pitch - 59.0f) < 0.12f, "edit lost in save/load");
        std::printf ("state with audio: %d bytes\n", (int) saved.getDataSize());

        e.undo();
        waitUntilIdle (e);
        check (playBack (e) == audio, "undo did not restore the original audio");
        e.redo();
        waitUntilIdle (e);
    }

    // ---- correction settings, the knife, and holding a note
    {
        Engine k;
        k.prepare (sr);
        for (size_t pos = 0; pos < audio.size(); pos += 4096)
        {
            k.pushBlock ((juce::int64) pos, audio.data() + pos, (int) std::min<size_t> (4096, audio.size() - pos));
            juce::Thread::sleep (1);
        }
        waitUntilIdle (k);
        Engine::View kv;
        k.copyView (0, 1 << 30, kv);

        auto spread = [&] (const Engine::View& view)
        {
            float lo = 1000.0f, hi = -1000.0f;
            for (int i = (int) (1.62 * fps); i < (int) (2.0 * fps); ++i)
            {
                const auto& f = view.frames[(size_t) i];
                if (f.f0 > 0 && f.conf > 0.75f)
                {
                    lo = std::min (lo, hzToMidi (f.f0));
                    hi = std::max (hi, hzToMidi (f.f0));
                }
            }
            return hi - lo;
        };

        const auto* vib = noteAt (kv, 1.50);
        check (vib != nullptr, "vibrato note missing");

        if (vib != nullptr)
        {
            const Note note = *vib;

            // flatten: the vibrato (0.6 semitones peak to peak) should be ironed out
            k.applyCorrection ({ { note.start, note.end, note.pitch, 0.0f } }, 1.0f);
            waitUntilIdle (k);
            const auto flat = analyse (playBack (k));
            std::printf ("vibrato spread: %.2f st before, %.2f st flattened\n", (double) spread (kv), (double) spread (flat));
            check (spread (kv) > 0.45f && spread (flat) < 0.15f, "flatten did not remove the vibrato");

            // knife: cut the note in two and move only the second half
            const int mid = (note.start + note.end) / 2;
            k.setShifts ({ { note.start, note.end, 0.0f } });
            k.addCut (mid);
            waitUntilIdle (k);
            Engine::View cv;
            k.copyView (0, 0, cv);
            check (cv.notes.size() == tones.size() + 1, "knife did not split the note");

            k.setShifts ({ { mid, note.end, 3.0f } }, true);
            waitUntilIdle (k);
            const auto split = analyse (playBack (k));
            const auto* firstHalf = noteAt (split, 1.50);
            const auto* secondHalf = noteAt (split, mid / fps);
            check (firstHalf != nullptr && std::abs (firstHalf->pitch - 64.0f) < 0.15f, "first half of the cut note moved");
            check (secondHalf != nullptr && std::abs (secondHalf->pitch - 67.0f) < 0.15f, "second half of the cut note not at +3");

            k.removeCut (mid);
            waitUntilIdle (k);
            k.copyView (0, 0, cv);
            check (cv.notes.size() == tones.size(), "removing the cut did not rejoin the note");
        }

        // holding a note: the A2... A3 at 0.5 s, held three semitones up
        if (const auto* held = noteAt (kv, 0.50))
        {
            std::vector<float> grain;
            float period = 0, midi = 0;
            check (k.grainForNote (held->start, held->end, grain, period, midi), "no grain for audition");

            auto audition = std::make_unique<Audition>();
            audition->setGrain (grain, period);
            audition->setTargetPeriod ((float) (sr / (440.0 * std::pow (2.0, (60.0 - 69.0) / 12.0))));
            audition->start();

            std::vector<float> heldOut ((size_t) (sr * 1.0), 0.0f);
            for (size_t pos = 0; pos < heldOut.size(); pos += 512)
            {
                if (pos > (size_t) (sr * 0.7))
                    audition->stop();
                float* channel = heldOut.data() + pos;
                audition->process (&channel, 1, 512 <= heldOut.size() - pos ? 512 : (int) (heldOut.size() - pos));
            }

            const auto hv = analyse (heldOut);
            check (hv.notes.size() == 1, "held note should be one note");
            if (hv.notes.size() != 1)
                print (hv, fps);
            if (! hv.notes.empty())
            {
                std::printf ("held note: midi %.2f, %d ms, level %.3f (source %.3f)\n", (double) hv.notes[0].pitch,
                             (int) ((hv.notes[0].end - hv.notes[0].start) / fps * 1000), (double) hv.notes[0].level, (double) held->level);
                check (std::abs (hv.notes[0].pitch - 60.0f) < 0.1f, "held note at the wrong pitch");
                check (std::abs (20.0f * std::log10 (hv.notes[0].level / held->level)) < 3.0f, "held note at the wrong level");
            }

            float tail = 0;
            for (auto i = (size_t) (sr * 0.9); i < heldOut.size(); ++i)
                tail = std::max (tail, std::abs (heldOut[i]));
            check (tail < 1.0e-3f, "held note did not stop");
        }
    }

    // State round trip keeps the picture.
    juce::MemoryOutputStream out;
    e.saveState (out);
    Engine restored;
    juce::MemoryInputStream in (out.getData(), out.getDataSize(), false);
    restored.loadState (in);
    Engine::View rv;
    restored.copyView (0, 1 << 30, rv);
    check (rv.notes.size() == v.notes.size() && rv.onsets.size() == v.onsets.size(), "state round trip");
    std::printf ("state: %d bytes\n", (int) out.getDataSize());

    std::printf (failures == 0 ? "PASS\n" : "%d FAILURES\n", failures);
    return failures == 0 ? 0 : 1;
}
} // namespace

int main (int argc, char** argv)
{
    // scale snapping: 61.4 is C#, which in C major rounds to D; in A minor pentatonic 66 goes to G or E
    if (! juce::exactlyEqual (snapToScale (61.4f, 0, 1), 62.0f) || ! juce::exactlyEqual (snapToScale (60.6f, 0, 1), 60.0f)
        || ! juce::exactlyEqual (snapToScale (65.8f, 9, 4), 67.0f) || ! juce::exactlyEqual (snapToScale (61.4f, 0, 0), 61.0f))
    {
        std::printf ("FAIL: scale snapping\n");
        return 1;
    }

    return argc > 1 ? runFile (juce::File::getCurrentWorkingDirectory().getChildFile (argv[1])) : runSynthetic();
}
