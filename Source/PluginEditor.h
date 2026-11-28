#pragma once

#include <juce_audio_utils/juce_audio_utils.h>
#include "PluginProcessor.h"

class LoopbackMixerEditor : public juce::AudioProcessorEditor,
                            private juce::Timer
{
public:
    explicit LoopbackMixerEditor (LoopbackMixerProcessor&);
    ~LoopbackMixerEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    void timerCallback() override;
    void refreshDevices();
    void updateWarning();

    using SliderAttachment = juce::AudioProcessorValueTreeState::SliderAttachment;
    using ButtonAttachment = juce::AudioProcessorValueTreeState::ButtonAttachment;

    LoopbackMixerProcessor& proc;

    // Capture section
    juce::Label captureLabel { {}, "Capture from output device  ->  mixed into this track" };
    juce::ComboBox captureBox;
    juce::TextButton refreshButton { "Refresh" };
    juce::Slider extGain, inGain, bufferMs;
    juce::Label extLabel { {}, "External" }, inLabel { {}, "Track Input" }, bufLabel { {}, "Buffer" };
    juce::ToggleButton extOn { "External on" };
    juce::Label captureStatus;

    // Send section
    juce::Label sendLabel { {}, "Send this track's input  ->  output device" };
    juce::ComboBox sendBox;
    juce::Slider sendGain;
    juce::Label sendGainLabel { {}, "Send" };
    juce::Label sendStatus;

    juce::Label warning;

    std::unique_ptr<SliderAttachment> extAtt, inAtt, bufAtt, sendAtt;
    std::unique_ptr<ButtonAttachment> extOnAtt;

    juce::StringArray captureIds;   // index = combo item id - 1
    juce::StringArray sendValues;   // index = combo item id - 1

    juce::Rectangle<int> captureArea, sendArea;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (LoopbackMixerEditor)
};
