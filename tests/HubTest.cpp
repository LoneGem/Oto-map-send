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

int main (int argc, char** argv)
{
    std::signal (SIGPIPE, SIG_IGN);
    const int seconds = argc > 1 ? juce::String (argv[1]).getIntValue() : 30;
    OtoHub hub;
    FakeTrack kick ("Kick", 60, -0.8f), bass ("Bass", 110, 0.0f), vox ("Lead Vocal", 900, 0.7f), pad ("Pad", 2500, 0.0f, 1), gtr ("Guitar (phase)", 400, 0.0f, 2);
    hub.add (&kick); hub.add (&bass); hub.add (&vox); hub.add (&pad); hub.add (&gtr);
    std::printf ("frame sample: %s\n", hub.buildFrame().substring (0, 300).toRawUTF8());
    const auto end = juce::Time::getMillisecondCounter() + (juce::uint32) seconds * 1000;
    while (juce::Time::getMillisecondCounter() < end)
    {
        kick.render (480); bass.render (480); vox.render (480); pad.render (480); gtr.render (480);
        juce::Thread::sleep (10);
    }
    hub.remove (&kick); hub.remove (&bass); hub.remove (&vox); hub.remove (&pad); hub.remove (&gtr);
    std::printf ("serving=%d clients=%d\n", (int) hub.isServing(), hub.getNumClients());
    return 0;
}
