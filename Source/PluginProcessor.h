#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include "LoopbackCapture.h"
#include "DeviceRender.h"

// Two directions:
//  - Capture: what an output device is playing (WASAPI loopback) is mixed into the track.
//  - Send:    the track's input is also played on another output device.
class AblerouterProcessor : public juce::AudioProcessor
{
public:
    AblerouterProcessor();
    ~AblerouterProcessor() override;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override                     { return true; }

    const juce::String getName() const override         { return "Ablerouter"; }
    bool acceptsMidi() const override                   { return false; }
    bool producesMidi() const override                  { return false; }
    bool isMidiEffect() const override                  { return false; }
    double getTailLengthSeconds() const override        { return 0.0; }

    int getNumPrograms() override                       { return 1; }
    int getCurrentProgram() override                    { return 0; }
    void setCurrentProgram (int) override               {}
    const juce::String getProgramName (int) override    { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    // Message-thread API used by the editor.
    // Capture device: "" = Windows default output.
    void setCaptureDeviceId (const juce::String& id);
    juce::String getCaptureDeviceId() const;

    // Send device: "" = off, "default" = Windows default output, otherwise a device id.
    static constexpr const char* sendDefault = "default";
    void setSendDevice (const juce::String& value);
    juce::String getSendDevice() const;

    LoopbackCapture& getCapture() noexcept              { return capture; }
    DeviceRender& getRender() noexcept                  { return render; }

    juce::AudioProcessorValueTreeState apvts;

    // Capture status read by the editor.
    std::atomic<float> fillMs { 0.0f };
    std::atomic<bool> streaming { false };
    std::atomic<int> underruns { 0 };

    // Peak meters (post-gain), max since the editor last read them.
    std::atomic<float> meterTrack { 0.0f }, meterCapture { 0.0f }, meterSend { 0.0f }, meterOut { 0.0f };
    static float takePeak (std::atomic<float>& m) noexcept      { return m.exchange (0.0f); }

    // Capture device value that closes the capture device.
    static constexpr const char* captureOff = "off";

    static juce::AudioProcessorValueTreeState::ParameterLayout createLayout();

private:
    void applySendDevice();

    static void updatePeak (std::atomic<float>& m, float v) noexcept
    {
        if (v > m.load (std::memory_order_relaxed))
            m.store (v, std::memory_order_relaxed);
    }

    std::atomic<float>* sendOnParam = nullptr;

    LoopbackCapture capture;
    DeviceRender render;
    DriftReader captureReader;

    std::atomic<float>* extGainParam = nullptr;
    std::atomic<float>* inGainParam = nullptr;
    std::atomic<float>* extOnParam = nullptr;
    std::atomic<float>* bufferMsParam = nullptr;
    std::atomic<float>* sendGainParam = nullptr;

    juce::SmoothedValue<float> extGainSmoothed, inGainSmoothed, sendGainSmoothed;
    std::vector<float> extL, extR, sendL, sendR;

    double hostRate = 44100.0;
    uint32_t lastGeneration = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (AblerouterProcessor)
};
