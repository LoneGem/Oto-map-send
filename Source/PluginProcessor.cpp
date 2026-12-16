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

juce::AudioProcessorValueTreeState::ParameterLayout OtoMapSendProcessor::createLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout l;
    l.add (std::make_unique<juce::AudioParameterFloat> (juce::ParameterID { "pan", 1 }, "Pan",
            juce::NormalisableRange<float> (-1.0f, 1.0f, 0.001f), 0.0f,
            juce::AudioParameterFloatAttributes().withStringFromValueFunction ([] (float v, int)
            {
                const int a = juce::roundToInt (std::abs (v) * 100.0f);
                return a == 0 ? juce::String ("C") : (v < 0 ? "L" : "R") + juce::String (a);
            })));
    l.add (std::make_unique<juce::AudioParameterFloat> (juce::ParameterID { "gain", 1 }, "Volume",
            juce::NormalisableRange<float> (-24.0f, 12.0f, 0.1f), 0.0f,
            juce::AudioParameterFloatAttributes().withLabel ("dB")));
    return l;
}

OtoMapSendProcessor::OtoMapSendProcessor()
    : AudioProcessor (BusesProperties().withInput ("Input", juce::AudioChannelSet::stereo(), true)
                                       .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      params (*this, nullptr, "PARAMS", createLayout()),
      sourceId (makeId())
{
    panParam = params.getRawParameterValue ("pan");
    gainParam = params.getRawParameterValue ("gain");
    hub->add (this);
    startTimerHz (30);
}

OtoMapSendProcessor::~OtoMapSendProcessor()
{
    stopTimer();
    hub->remove (this);
}

juce::String OtoMapSendProcessor::controlsJson()
{
    return "{\"pan\":" + juce::String (panParam->load(), 3) + ",\"gain\":" + juce::String (gainParam->load(), 1) + "}";
}

void OtoMapSendProcessor::remoteSet (const juce::String& key, float v)
{
    if (! std::isfinite (v)) return;
    if (key == "pan")  pendingPan.store (juce::jlimit (-1.0f, 1.0f, v));
    if (key == "gain") pendingGain.store (juce::jlimit (-24.0f, 12.0f, v));
}

void OtoMapSendProcessor::timerCallback()
{
    /* page changes arrive on the hub thread; hand them to the host from the message thread */
    const auto apply = [this] (const char* id, std::atomic<float>& pending)
    {
        const float v = pending.exchange (std::numeric_limits<float>::quiet_NaN());
        if (std::isnan (v)) return;
        if (auto* p = params.getParameter (id))
        {
            p->beginChangeGesture();
            p->setValueNotifyingHost (p->convertTo0to1 (v));
            p->endChangeGesture();
        }
    };
    apply ("pan", pendingPan);
    apply ("gain", pendingGain);
}

void OtoMapSendProcessor::prepareToPlay (double sampleRate, int)
{
    analyzer.prepare (sampleRate);
    panSmooth.reset (sampleRate, 0.03);
    panSmooth.setCurrentAndTargetValue (panParam->load());
    gainSmooth.reset (sampleRate, 0.03);
    gainSmooth.setCurrentAndTargetValue (juce::Decibels::decibelsToGain (gainParam->load()));
}

bool OtoMapSendProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    /* stereo out only, so a mono track can be panned too (mono -> stereo) */
    const auto in = layouts.getMainInputChannelSet(), out = layouts.getMainOutputChannelSet();
    if (out != juce::AudioChannelSet::stereo()) return false;
    return in == juce::AudioChannelSet::mono() || in == juce::AudioChannelSet::stereo();
}

void OtoMapSendProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;
    const int n = buffer.getNumSamples(), inCh = getTotalNumInputChannels(), outCh = getTotalNumOutputChannels();
    if (n <= 0 || outCh < 2) return;
    if (inCh <= 0) { buffer.clear(); return; }
    auto* L = buffer.getWritePointer (0);
    auto* R = buffer.getWritePointer (1);
    panSmooth.setTargetValue (panParam->load());
    gainSmooth.setTargetValue (juce::Decibels::decibelsToGain (gainParam->load()));
    const bool monoIn = inCh == 1;
    for (int i = 0; i < n; ++i)
    {
        const float p = panSmooth.getNextValue(), gn = gainSmooth.getNextValue();
        if (monoIn)
        {
            /* constant-power pan of a mono source into stereo */
            const float th = (p + 1.0f) * juce::MathConstants<float>::pi * 0.25f, s = L[i];
            L[i] = s * std::cos (th) * gn;
            R[i] = s * std::sin (th) * gn;
        }
        else
        {
            /* balance for a stereo source: centre leaves it untouched */
            L[i] *= (p > 0.0f ? 1.0f - p : 1.0f) * gn;
            R[i] *= (p < 0.0f ? 1.0f + p : 1.0f) * gn;
        }
    }
    analyzer.push (L, R, n);   // measure what is actually heard, after the pan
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
    v.appendChild (params.copyState(), nullptr);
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
            const auto ps = v.getChildWithName (params.state.getType());
            if (ps.isValid()) params.replaceState (ps);
        }
    }
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new OtoMapSendProcessor(); }
