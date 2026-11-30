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

// Scrollable multi-select list of other Ablerouter instances.
class PeerList : public juce::Component
{
public:
    PeerList();

    // isFromList: rows mean "receive from"; otherwise "send to".
    void setPeers (const std::vector<TrackBus::PeerInfo>& peers, bool isFromList);
    std::function<void (uint64_t uid, bool on)> onToggle;

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    juce::Viewport viewport;
    juce::Component content;
    std::vector<std::unique_ptr<juce::ToggleButton>> rows;
    juce::Label empty;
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
    void refreshPeers();
    void updateWarning();
    void updateCaptureStatus();
    void updateSendStatus();
    void updateTrackStatus();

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

    // Device rows
    juce::Label captureLabel { {}, "CAPTURE   device -> this track" };
    juce::ComboBox captureBox;
    juce::TextButton refreshButton { "Refresh" };
    juce::TextButton captureButton;
    juce::Label captureStatus;

    juce::Label sendLabel { {}, "SEND   this track's mix -> device" };
    juce::ComboBox sendBox;
    juce::TextButton sendButton;
    juce::Label sendStatus;

    // Track routing
    juce::Label tracksLabel { {}, "TRACKS   between Ablerouter plugins" };
    juce::Label nameLabel { {}, "This plugin's name:" };
    juce::TextEditor nameEditor;
    juce::Label fromLabel { {}, "FROM   receive these tracks into this one" };
    juce::Label toLabel { {}, "TO   send this track's mix to" };
    juce::TextButton trkFromButton, trkToButton;
    PeerList fromList, toList;
    juce::Label trackStatus;

    // Mixer
    Strip track, captured, trkFrom, send, trkTo, output, buffer;

    juce::Label warning;

    std::unique_ptr<SliderAttachment> trackAtt, captureAtt, sendAtt, bufferAtt, trkFromAtt, trkToAtt;
    std::unique_ptr<ButtonAttachment> captureOnAtt, sendOnAtt, trkFromOnAtt, trkToOnAtt;

    juce::StringArray captureIds;   // index = combo item id - 1
    juce::StringArray sendValues;   // index = combo item id - 1

    juce::Rectangle<int> captureArea, sendArea, tracksArea, mixerArea;
    int silentTicks = 0;
    int statusTick = 0;
    uint32_t peerVersion = 0xffffffff;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (AblerouterEditor)
};
