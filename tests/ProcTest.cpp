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
    /* pan from the page: mono->stereo instance, pushed through the hub like the browser does */
    auto m1 = std::make_unique<OtoMapSendProcessor>();
    m1->setPlayConfigDetails (1, 2, 48000, 512); m1->prepareToPlay (48000, 512);
    std::printf ("applyRemote=%d\n", (int) m1->getHub().applyRemote (m1->getSourceId(), "pan", -1.0f));
    for (int k = 0; k < 10; ++k) { juce::MessageManager::getInstance()->runDispatchLoopUntil (40); }
    juce::AudioBuffer<float> mb (2, 4800); juce::MidiBuffer mm;
    for (int i = 0; i < 4800; ++i) { mb.setSample (0, i, 0.5f); mb.setSample (1, i, 0.0f); }
    m1->processBlock (mb, mm);
    std::printf ("pan param=%.2f  ctl=%s  L=%.3f R=%.3f\n", m1->params.getRawParameterValue ("pan")->load(), m1->controlsJson().toRawUTF8(), mb.getSample (0, 4799), mb.getSample (1, 4799));
    m1.reset();

    juce::MemoryBlock st; a->getStateInformation (st);
    auto c = std::make_unique<OtoMapSendProcessor>(); c->setStateInformation (st.getData(), (int) st.getSize());
    std::printf ("restored name=%s group=%s\n", c->getDisplayName().toRawUTF8(), c->getGroupId().toRawUTF8());
    a.reset(); c.reset();
    std::printf ("done\n");
    return 0;
}
