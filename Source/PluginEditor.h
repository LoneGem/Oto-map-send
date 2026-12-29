#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "PluginProcessor.h"

class OtoMapSendEditor : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    explicit OtoMapSendEditor (OtoMapSendProcessor&);
    ~OtoMapSendEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    void timerCallback() override;
    static juce::String jp (const char* utf8) { return juce::String (juce::CharPointer_UTF8 (utf8)); }

    OtoMapSendProcessor& proc;
    juce::Label nameLabel, groupLabel, panLabel, gainLabel, status, codeLabel, codeValue;
    juce::TextButton newCode, copyCode;
    int copiedTicks = 0;   // timer ticks left to show "copied"
    juce::Slider panSlider { juce::Slider::LinearHorizontal, juce::Slider::TextBoxRight };
    juce::Slider gainSlider { juce::Slider::LinearHorizontal, juce::Slider::TextBoxRight };
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> panAttach, gainAttach;
    juce::TextEditor nameBox;
    juce::ComboBox groupBox;
    juce::LookAndFeel_V4 lnf;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (OtoMapSendEditor)
};
