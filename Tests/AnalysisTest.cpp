#include "Engine.h"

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
    return argc > 1 ? runFile (juce::File::getCurrentWorkingDirectory().getChildFile (argv[1])) : runSynthetic();
}
