// Runs the hub with three fake tracks (kick left, bass centre, vocal right)
// so the SSE stream and the web page can be tested without a DAW.
#include <juce_core/juce_core.h>
#include <juce_dsp/juce_dsp.h>
#include "../Source/OtoHub.h"
#include "../Source/Analyzer.h"
#include <csignal>

struct FakeTrack : OtoHub::Source
{
    FakeTrack (juce::String n, double f, float panIn, int modeIn = 0) : name (n), freq (f), pan (panIn), mode (modeIn) { an.prepare (48000); }
    juce::String getSourceId() const override { return "fake-" + name; }
    juce::String getDisplayName() const override { return name; }
    juce::String getGroupId() const override { return "auto"; }
    juce::String analyseToJson() override { return an.analyseToJson(); }
    juce::String controlsJson() override { return "{\"pan\":" + juce::String (pan.load(), 3) + ",\"gain\":" + juce::String (gain.load(), 1) + "}"; }
    void remoteSet (const juce::String& k, float v) override { if (k == "pan") pan = v; if (k == "gain") gain = v; }
    void render (int n)
    {
        juce::HeapBlock<float> l (n), r (n);
        for (int i = 0; i < n; ++i)
        {
            const float pn = pan.load(); const float s = juce::Decibels::decibelsToGain (gain.load()) * 0.4f * (float) std::sin (phase); phase += juce::MathConstants<double>::twoPi * freq / 48000.0;
            l[i] = s * juce::jlimit (0.0f, 1.0f, 1.0f - pn);
            r[i] = s * juce::jlimit (0.0f, 1.0f, 1.0f + pn);
            if (mode == 1) r[i] = 0.4f * (float) std::sin (phase * 1.37 + 1.0);   // wide: unrelated right side
            if (mode == 2) r[i] = -l[i];                                          // out of phase
        }
        an.push (l, r, n);
    }
    juce::String name; double freq; std::atomic<float> pan; std::atomic<float> gain { 0.0f }; double phase = 0; int mode = 0; Analyzer an;
};


/* A keyboard part playing a progression in E: ii V iii I, then C#7 (secondary dominant to ii), ii V, G (borrowed bIII), I.
   Lets the page's key and chord detection be tested with real chord tones. */
struct ChordTrack : OtoHub::Source
{
    ChordTrack() { an.prepare (48000); }
    juce::String getSourceId() const override { return "fake-keys"; }
    juce::String getDisplayName() const override { return "Keys"; }
    juce::String getGroupId() const override { return "auto"; }
    juce::String analyseToJson() override { return an.analyseToJson(); }
    juce::String controlsJson() override { return "{\"pan\":0,\"gain\":0}"; }
    void remoteSet (const juce::String&, float) override {}
    void render (int n)
    {
        static const int prog[][5] = { { 42, 54, 57, 61, 64 }, { 47, 59, 63, 66, 69 }, { 44, 56, 59, 63, 66 }, { 40, 52, 56, 59, 63 },
                                       { 49, 61, 65, 68, 71 }, { 42, 54, 57, 61, 64 }, { 47, 59, 63, 66, 69 }, { 43, 55, 59, 62, 67 }, { 40, 52, 56, 59, 63 } };
        static const char* names[] = { "F#m7", "B7", "G#m7", "Emaj7", "C#7", "F#m7", "B7", "G", "Emaj7" };
        constexpr int numChords = 9, chordSamples = 48000 * 3 / 2;
        juce::HeapBlock<float> l (n), r (n);
        for (int i = 0; i < n; ++i, ++pos)
        {
            const int c = (int) (pos / chordSamples) % numChords;
            if (c != lastChord) { lastChord = c; std::printf ("chord %s\n", names[c]); std::fflush (stdout); }
            double v = 0;
            for (int j = 0; j < 5; ++j)
            {
                const double f = 440.0 * std::pow (2.0, (prog[c][j] - 69) / 12.0);
                ph[j] += juce::MathConstants<double>::twoPi * f / 48000.0;
                v += std::sin (ph[j]) * (j == 0 ? 0.25 : 0.12);
            }
            l[i] = r[i] = (float) v;
        }
        an.push (l, r, n);
    }
    long long pos = 0; double ph[5] = {}; int lastChord = -1; Analyzer an;
};

int main (int argc, char** argv)
{
    std::signal (SIGPIPE, SIG_IGN);
    const int seconds = argc > 1 ? juce::String (argv[1]).getIntValue() : 30;
    OtoHub hub;
    FakeTrack kick ("Kick", 60, -0.8f), bass ("Bass", 110, 0.0f), vox ("Lead Vocal", 900, 0.7f), pad ("Pad", 2500, 0.0f, 1), gtr ("Guitar (phase)", 400, 0.0f, 2);
    ChordTrack keys;
    hub.add (&kick); hub.add (&bass); hub.add (&keys); hub.add (&vox); hub.add (&pad); hub.add (&gtr);
    std::printf ("code: %s\n", hub.getPairingCode().toRawUTF8()); std::fflush (stdout);
    const auto end = juce::Time::getMillisecondCounter() + (juce::uint32) seconds * 1000;
    while (juce::Time::getMillisecondCounter() < end)
    {
        kick.render (480); bass.render (480); keys.render (480); vox.render (480); pad.render (480); gtr.render (480);
        juce::Thread::sleep (10);
    }
    hub.remove (&kick); hub.remove (&bass); hub.remove (&keys); hub.remove (&vox); hub.remove (&pad); hub.remove (&gtr);
    std::printf ("serving=%d clients=%d\n", (int) hub.isServing(), hub.getNumClients());
    return 0;
}
