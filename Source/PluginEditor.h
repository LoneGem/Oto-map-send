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
    juce::Label nameLabel, groupLabel, panLabel, status;
    juce::Slider panSlider { juce::Slider::LinearHorizontal, juce::Slider::TextBoxRight };
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> panAttach;
    juce::TextEditor nameBox;
    juce::ComboBox groupBox;
    juce::LookAndFeel_V4 lnf;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (OtoMapSendEditor)
};
