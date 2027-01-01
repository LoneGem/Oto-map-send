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
    gainLabel.setText (jp ("音量"), juce::dontSendNotification);
    codeLabel.setText (jp ("接続コード"), juce::dontSendNotification);
    for (auto* l : { &nameLabel, &groupLabel, &panLabel, &gainLabel, &status, &codeLabel }) { l->setColour (juce::Label::textColourId, muted); addAndMakeVisible (*l); }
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

    for (auto* sl : { &panSlider, &gainSlider })
    {
        sl->setColour (juce::Slider::trackColourId, accent);
        sl->setColour (juce::Slider::thumbColourId, ink);
        sl->setColour (juce::Slider::backgroundColourId, line);
        sl->setColour (juce::Slider::textBoxTextColourId, ink);
        sl->setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
        sl->setTextBoxStyle (juce::Slider::TextBoxRight, false, 64, 22);
        sl->setDoubleClickReturnValue (true, 0.0);
        addAndMakeVisible (*sl);
    }
    panAttach  = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (proc.params, "pan", panSlider);
    gainAttach = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (proc.params, "gain", gainSlider);

    codeValue.setFont (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 20.0f, juce::Font::bold));
    codeValue.setColour (juce::Label::textColourId, accent);
    codeValue.setText (proc.getHub().getPairingCode(), juce::dontSendNotification);
    codeValue.setTooltip (jp ("Oto-map のページで「プラグイン受信」を押したら、このコードを入れてください"));
    addAndMakeVisible (codeValue);
    newCode.setButtonText (jp ("新しいコード"));
    newCode.setTooltip (jp ("コードを作り直します。今つながっているページは切断され、新しいコードの入力が必要になります"));
    newCode.onClick = [this] { proc.getHub().newPairingCode(); codeValue.setText (proc.getHub().getPairingCode(), juce::dontSendNotification); };
    addAndMakeVisible (newCode);
    copyCode.setButtonText (jp ("コピー"));
    copyCode.setTooltip (jp ("接続コードをコピーします。Oto-map のページの入力欄に貼り付けてください"));
    copyCode.onClick = [this]
    {
        juce::SystemClipboard::copyTextToClipboard (proc.getHub().getPairingCode());
        copyCode.setButtonText (jp ("コピー済み"));
        copiedTicks = 6;   // about 1.5 s at 4 Hz
    };
    addAndMakeVisible (copyCode);

    setSize (390, 308);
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
    g.drawText ("v0.7.1  //  127.0.0.1:" + juce::String (OtoHub::port), getLocalBounds().reduced (14).removeFromTop (24), juce::Justification::centredRight);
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
    auto d = row(); gainLabel.setBounds (d.removeFromLeft (80)); gainSlider.setBounds (d);
    auto e = row(); codeLabel.setBounds (e.removeFromLeft (80)); newCode.setBounds (e.removeFromRight (96)); e.removeFromRight (6); copyCode.setBounds (e.removeFromRight (76)); codeValue.setBounds (e);
    status.setBounds (r);
}

void OtoMapSendEditor::timerCallback()
{
    auto& hub = proc.getHub();
    juce::String s;
    if (copiedTicks > 0 && --copiedTicks == 0) copyCode.setButtonText (jp ("コピー"));
    codeValue.setText (hub.getPairingCode(), juce::dontSendNotification);   // another instance may have made a new one
    if (! hub.isServing())      s = jp ("待機中: ポートを開けていません");
    else if (hub.isLockedOut()) s = jp ("コードの間違いが続いたので、しばらく接続を止めています");
    else if (hub.getNumClients() == 0) s = jp ("送信準備OK / Oto-map のページで「プラグイン受信」を押して、接続コードを入れてください");
    else                         s = jp ("Oto-map に送信中 ●  ページ ") + juce::String (hub.getNumClients());
    status.setText (s, juce::dontSendNotification);
    status.setColour (juce::Label::textColourId, hub.getNumClients() > 0 ? accent : muted);
    status.setJustificationType (juce::Justification::topLeft);
    status.setMinimumHorizontalScale (1.0f);
}
