// Lifecycle test: several processors share one hub; removing them must be safe while a client streams.
#include "../Source/PluginProcessor.h"
#include <csignal>
int main()
{
    std::signal (SIGPIPE, SIG_IGN);
    juce::ScopedJuceInitialiser_GUI init;
    auto a = std::make_unique<OtoMapSendProcessor>(), b = std::make_unique<OtoMapSendProcessor>();
    a->setUserName ("Kick"); b->setGroupId ("vocal");
    juce::AudioProcessor::TrackProperties tp; tp.name = "Lead Vox"; b->updateTrackProperties (tp);
    for (auto* p : { a.get(), b.get() }) { p->setPlayConfigDetails (2, 2, 48000, 512); p->prepareToPlay (48000, 512); }
    juce::AudioBuffer<float> buf (2, 512); juce::MidiBuffer m; double ph = 0;
    const auto end = juce::Time::getMillisecondCounter() + 4000;
    int blocks = 0;
    while (juce::Time::getMillisecondCounter() < end)
    {
        for (int i = 0; i < 512; ++i) { float s = 0.5f * (float) std::sin (ph); ph += 0.02; buf.setSample (0, i, s); buf.setSample (1, i, s * 0.3f); }
        auto copy = buf; a->processBlock (buf, m); if (b) b->processBlock (copy, m);
        if (buf.getSample (0, 10) != copy.getSample (0, 10)) std::printf ("passthrough mismatch\n");
        if (++blocks == 200) { b.reset(); std::printf ("removed b while streaming\n"); std::fflush (stdout); }
        juce::Thread::sleep (10);
    }
    juce::MemoryBlock st; a->getStateInformation (st);
    auto c = std::make_unique<OtoMapSendProcessor>(); c->setStateInformation (st.getData(), (int) st.getSize());
    std::printf ("restored name=%s group=%s\n", c->getDisplayName().toRawUTF8(), c->getGroupId().toRawUTF8());
    a.reset(); c.reset();
    std::printf ("done\n");
    return 0;
}
