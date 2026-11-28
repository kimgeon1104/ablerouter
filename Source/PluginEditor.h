#pragma once

#include <juce_audio_utils/juce_audio_utils.h>
#include "PluginProcessor.h"

// Vertical peak meter (-60..+6 dBFS) with peak hold.
class LevelMeter : public juce::Component
{
public:
    void push (float peak);
    float getHold() const noexcept      { return hold; }
    void paint (juce::Graphics&) override;

private:
    float level = 0.0f, hold = 0.0f;
    int holdTicks = 0;
};

class AblerouterEditor : public juce::AudioProcessorEditor,
                         private juce::Timer
{
public:
    explicit AblerouterEditor (AblerouterProcessor&);
    ~AblerouterEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    void timerCallback() override;
    void refreshDevices();
    void updateWarning();
    void updateCaptureStatus();
    void updateSendStatus();

    using SliderAttachment = juce::AudioProcessorValueTreeState::SliderAttachment;
    using ButtonAttachment = juce::AudioProcessorValueTreeState::ButtonAttachment;

    struct Strip
    {
        juce::Label title;
        LevelMeter meter;
        juce::Label value;
        juce::Slider knob;
        bool hasMeter = true, hasKnob = true;
    };

    AblerouterProcessor& proc;

    // Routing rows
    juce::Label captureLabel { {}, "CAPTURE   device  ->  this track" };
    juce::ComboBox captureBox;
    juce::TextButton refreshButton { "Refresh" };
    juce::TextButton captureButton;
    juce::Label captureStatus;

    juce::Label sendLabel { {}, "SEND   this track  ->  device" };
    juce::ComboBox sendBox;
    juce::TextButton sendButton;
    juce::Label sendStatus;

    // Mixer
    Strip track, captured, send, output, buffer;

    juce::Label warning;

    std::unique_ptr<SliderAttachment> trackAtt, captureAtt, sendAtt, bufferAtt;
    std::unique_ptr<ButtonAttachment> captureOnAtt, sendOnAtt;

    juce::StringArray captureIds;   // index = combo item id - 1
    juce::StringArray sendValues;   // index = combo item id - 1

    juce::Rectangle<int> captureArea, sendArea, mixerArea;
    int silentTicks = 0;
    int statusTick = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (AblerouterEditor)
};
