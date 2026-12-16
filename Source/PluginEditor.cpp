#include "PluginEditor.h"

namespace
{
    const juce::Colour bg (0xff140a04), panel (0xff24130a), ink (0xfff7e8d2), muted (0xffcfa983), accent (0xffff8a3d), line (0x44ffa85c);
}

OtoMapSendEditor::OtoMapSendEditor (OtoMapSendProcessor& p) : AudioProcessorEditor (p), proc (p)
{
    lnf.setColourScheme ({ bg, panel, panel, line, ink, accent, juce::Colours::black, panel, ink });
    setLookAndFeel (&lnf);

    nameLabel.setText (jp ("名前"), juce::dontSendNotification);
    groupLabel.setText (jp ("系統 (色)"), juce::dontSendNotification);
    panLabel.setText (jp ("パン"), juce::dontSendNotification);
    for (auto* l : { &nameLabel, &groupLabel, &panLabel, &status }) { l->setColour (juce::Label::textColourId, muted); addAndMakeVisible (*l); }
    status.setFont (juce::FontOptions (12.0f));

    nameBox.setText (proc.getUserName(), false);
    nameBox.setTextToShowWhenEmpty (proc.getHostTrackName().isNotEmpty() ? proc.getHostTrackName() : jp ("例: Kick, Bass, Vocal"), muted.withAlpha (0.6f));
    nameBox.onTextChange = [this] { proc.setUserName (nameBox.getText()); };
    nameBox.setColour (juce::TextEditor::backgroundColourId, panel);
    nameBox.setColour (juce::TextEditor::textColourId, ink);
    nameBox.setColour (juce::TextEditor::outlineColourId, line);
    nameBox.setColour (juce::TextEditor::focusedOutlineColourId, accent);
    addAndMakeVisible (nameBox);

    for (int i = 0; i < OtoMapSendProcessor::groupNames.size(); ++i) groupBox.addItem (OtoMapSendProcessor::groupNames[i], i + 1);
    groupBox.setSelectedItemIndex (juce::jmax (0, OtoMapSendProcessor::groupIds.indexOf (proc.getGroupId())), juce::dontSendNotification);
    groupBox.onChange = [this] { proc.setGroupId (OtoMapSendProcessor::groupIds[groupBox.getSelectedItemIndex()]); };
    addAndMakeVisible (groupBox);

    panSlider.setColour (juce::Slider::trackColourId, accent);
    panSlider.setColour (juce::Slider::thumbColourId, ink);
    panSlider.setColour (juce::Slider::backgroundColourId, line);
    panSlider.setColour (juce::Slider::textBoxTextColourId, ink);
    panSlider.setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
    panSlider.setTextBoxStyle (juce::Slider::TextBoxRight, false, 52, 22);
    panSlider.setDoubleClickReturnValue (true, 0.0);
    addAndMakeVisible (panSlider);
    panAttach = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (proc.params, "pan", panSlider);

    setSize (340, 232);
    startTimerHz (4);
    timerCallback();
}

OtoMapSendEditor::~OtoMapSendEditor() { setLookAndFeel (nullptr); }

void OtoMapSendEditor::paint (juce::Graphics& g)
{
    g.fillAll (bg);
    auto r = getLocalBounds().reduced (14);
    g.setColour (accent);
    g.setFont (juce::FontOptions (18.0f, juce::Font::bold));
    g.drawText ("OTO-MAP SEND", r.removeFromTop (24), juce::Justification::centredLeft);
    g.setColour (muted);
    g.setFont (juce::FontOptions (11.0f));
    g.drawText ("v0.2  //  127.0.0.1:" + juce::String (OtoHub::port), getLocalBounds().reduced (14).removeFromTop (24), juce::Justification::centredRight);
    g.setColour (line);
    g.drawHorizontalLine (44, 14.0f, (float) getWidth() - 14.0f);
}

void OtoMapSendEditor::resized()
{
    auto r = getLocalBounds().reduced (14);
    r.removeFromTop (40);
    auto row = [&r] { auto x = r.removeFromTop (28); r.removeFromTop (8); return x; };
    auto a = row(); nameLabel.setBounds (a.removeFromLeft (80)); nameBox.setBounds (a);
    auto b = row(); groupLabel.setBounds (b.removeFromLeft (80)); groupBox.setBounds (b);
    auto c = row(); panLabel.setBounds (c.removeFromLeft (80)); panSlider.setBounds (c);
    status.setBounds (r);
}

void OtoMapSendEditor::timerCallback()
{
    auto& hub = proc.getHub();
    juce::String s;
    if (! hub.isServing())      s = jp ("待機中: ポートを開けていません");
    else if (hub.getNumClients() == 0) s = jp ("送信準備OK / Oto-map のページで「プラグイン受信」を押してください");
    else                         s = jp ("Oto-map に送信中 ●  ページ ") + juce::String (hub.getNumClients());
    status.setText (s, juce::dontSendNotification);
    status.setColour (juce::Label::textColourId, hub.getNumClients() > 0 ? accent : muted);
    status.setJustificationType (juce::Justification::topLeft);
    status.setMinimumHorizontalScale (1.0f);
}
