#include "PluginProcessor.h"
#include "PluginEditor.h"

const juce::StringArray OtoMapSendProcessor::groupIds   { "auto", "drums", "bass", "vocal", "guitar", "keys", "other" };
const juce::StringArray OtoMapSendProcessor::groupNames {
    juce::String (juce::CharPointer_UTF8 ("自動 (名前から)")),
    juce::String (juce::CharPointer_UTF8 ("ドラム")),
    juce::String (juce::CharPointer_UTF8 ("ベース")),
    juce::String (juce::CharPointer_UTF8 ("ボーカル")),
    juce::String (juce::CharPointer_UTF8 ("ギター")),
    juce::String (juce::CharPointer_UTF8 ("鍵盤・シンセ")),
    juce::String (juce::CharPointer_UTF8 ("その他")) };

static juce::String makeId()
{
    juce::Random r;
    return juce::String::toHexString ((juce::int64) r.nextInt64()).substring (0, 10);
}

OtoMapSendProcessor::OtoMapSendProcessor()
    : AudioProcessor (BusesProperties().withInput ("Input", juce::AudioChannelSet::stereo(), true)
                                       .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      sourceId (makeId())
{
    hub->add (this);
}

OtoMapSendProcessor::~OtoMapSendProcessor()
{
    hub->remove (this);
}

void OtoMapSendProcessor::prepareToPlay (double sampleRate, int)
{
    analyzer.prepare (sampleRate);
}

bool OtoMapSendProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto in = layouts.getMainInputChannelSet(), out = layouts.getMainOutputChannelSet();
    if (in != out) return false;
    return in == juce::AudioChannelSet::mono() || in == juce::AudioChannelSet::stereo();
}

void OtoMapSendProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;
    const int n = buffer.getNumSamples(), ch = getTotalNumInputChannels();
    for (int i = ch; i < getTotalNumOutputChannels(); ++i) buffer.clear (i, 0, n);
    if (ch <= 0 || n <= 0) return;
    analyzer.push (buffer.getReadPointer (0), ch > 1 ? buffer.getReadPointer (1) : nullptr, n);
    // audio passes through unchanged
}

juce::AudioProcessorEditor* OtoMapSendProcessor::createEditor() { return new OtoMapSendEditor (*this); }

juce::String OtoMapSendProcessor::getDisplayName() const
{
    const juce::ScopedLock sl (nameLock);
    if (userName.isNotEmpty()) return userName;
    if (hostTrackName.isNotEmpty()) return hostTrackName;
    return "Track " + sourceId.substring (0, 4);
}

juce::String OtoMapSendProcessor::getGroupId() const { const juce::ScopedLock sl (nameLock); return groupId; }
juce::String OtoMapSendProcessor::getUserName() const { const juce::ScopedLock sl (nameLock); return userName; }
juce::String OtoMapSendProcessor::getHostTrackName() const { const juce::ScopedLock sl (nameLock); return hostTrackName; }
void OtoMapSendProcessor::setUserName (const juce::String& s) { const juce::ScopedLock sl (nameLock); userName = s.trim(); }

void OtoMapSendProcessor::setGroupId (const juce::String& g)
{
    const juce::ScopedLock sl (nameLock);
    groupId = groupIds.contains (g) ? g : "auto";
}

void OtoMapSendProcessor::updateTrackProperties (const TrackProperties& p)
{
    const juce::ScopedLock sl (nameLock);
    hostTrackName = p.name.trim();
}

void OtoMapSendProcessor::getStateInformation (juce::MemoryBlock& dest)
{
    juce::ValueTree v ("OtoMapSend");
    v.setProperty ("name", getUserName(), nullptr);
    v.setProperty ("group", getGroupId(), nullptr);
    if (auto xml = v.createXml()) copyXmlToBinary (*xml, dest);
}

void OtoMapSendProcessor::setStateInformation (const void* data, int size)
{
    if (auto xml = getXmlFromBinary (data, size))
    {
        const auto v = juce::ValueTree::fromXml (*xml);
        if (v.hasType ("OtoMapSend"))
        {
            setUserName (v.getProperty ("name").toString());
            setGroupId (v.getProperty ("group").toString());
        }
    }
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new OtoMapSendProcessor(); }
