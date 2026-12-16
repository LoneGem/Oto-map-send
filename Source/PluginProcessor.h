#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include "Analyzer.h"
#include "OtoHub.h"

/*  Passes audio through untouched; only measures it and hands the numbers to
    the shared hub, which serves them to the Oto-map web page.  */
class OtoMapSendProcessor : public juce::AudioProcessor, public OtoHub::Source, private juce::Timer
{
public:
    OtoMapSendProcessor();
    ~OtoMapSendProcessor() override;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout&) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return "Oto-map Send"; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;
    void updateTrackProperties (const TrackProperties&) override;

    // OtoHub::Source
    juce::String getSourceId() const override { return sourceId; }
    juce::String getDisplayName() const override;
    juce::String getGroupId() const override;
    juce::String analyseToJson() override { return analyzer.analyseToJson(); }
    juce::String controlsJson() override;
    void remoteSet (const juce::String& key, float v) override;

    juce::AudioProcessorValueTreeState params;
    static juce::AudioProcessorValueTreeState::ParameterLayout createLayout();

    void setUserName (const juce::String&);
    juce::String getUserName() const;
    juce::String getHostTrackName() const;
    void setGroupId (const juce::String&);
    OtoHub& getHub() { return *hub; }

    static const juce::StringArray groupIds, groupNames;

private:
    void timerCallback() override;

    Analyzer analyzer;
    std::atomic<float>* panParam = nullptr;
    std::atomic<float>* gainParam = nullptr;
    std::atomic<float> pendingPan { std::numeric_limits<float>::quiet_NaN() };
    std::atomic<float> pendingGain { std::numeric_limits<float>::quiet_NaN() };
    juce::SmoothedValue<float> panSmooth;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Multiplicative> gainSmooth;
    juce::SharedResourcePointer<OtoHub> hub;
    const juce::String sourceId;
    mutable juce::CriticalSection nameLock;
    juce::String userName, hostTrackName, groupId { "auto" };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (OtoMapSendProcessor)
};
