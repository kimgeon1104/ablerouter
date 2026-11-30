#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include "LoopbackCapture.h"
#include "DeviceRender.h"
#include "TrackBus.h"

// Routing for one Live track:
//  - Capture:     an output device's playback (loopback) or an input device is mixed into the track.
//  - Send:        the track's input is also played on another output device.
//  - Track FROM:  the inputs of other Ablerouter instances (other tracks) are mixed into this track.
//  - Track TO:    this track's input is offered to other Ablerouter instances.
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
    void updateTrackProperties (const TrackProperties& properties) override;

    // --- Track routing (message thread)
    juce::String getNodeName() const;                    // what other instances see
    juce::String getCustomName() const;
    void setCustomName (const juce::String& name);       // "" = use Live's track name
    std::vector<TrackBus::PeerInfo> getPeers() const;
    void setReceiveFrom (uint64_t peerUid, bool shouldReceive);
    void setSendTo (uint64_t peerUid, bool shouldSend);
    int getBlockedLinkCount() const;                     // links refused because they'd form a loop
    bool sendUsesCaptureDevice() const;                  // Send leaves the captured part out then
    int getBusSlot() const noexcept                      { return busSlot; }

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
    std::atomic<float> meterTrack { 0.0f }, meterCapture { 0.0f }, meterSend { 0.0f }, meterOut { 0.0f },
                       meterTrkFrom { 0.0f }, meterTrkTo { 0.0f };
    std::atomic<int> trkSources { 0 };   // how many tracks are routed in
    static float takePeak (std::atomic<float>& m) noexcept      { return m.exchange (0.0f); }

    // Capture device value that closes the capture device.
    static constexpr const char* captureOff = "off";

    static juce::AudioProcessorValueTreeState::ParameterLayout createLayout();

private:
    void applySendDevice();
    void publishNode();                                  // push name/uid/routing to the bus
    void updateSameDevice();
    std::atomic<bool> sendIsCaptureDevice { false };
    void receiveTracks (int numSamples);                 // audio thread
    static std::set<uint64_t> parseUids (const juce::String&);
    static juce::String formatUids (const std::set<uint64_t>&);

    // Track routing state (message thread); persisted in apvts.state.
    mutable std::mutex nodeLock;
    uint64_t nodeUid = 0;
    juce::String trackName, customName;
    std::set<uint64_t> fromSet, toSet;
    int busSlot = -1;

    // Audio-thread state per source slot.
    std::array<int64_t, TrackBus::maxNodes> srcReadPos {};
    std::array<uint32_t, TrackBus::maxNodes> srcGeneration {};
    uint64_t lastMask[2] { 0, 0 };
    std::vector<float> trkL, trkR, pubL, pubR;
    std::atomic<float>* trkFromOnParam = nullptr;
    std::atomic<float>* trkFromGainParam = nullptr;
    std::atomic<float>* trkToOnParam = nullptr;
    std::atomic<float>* trkToGainParam = nullptr;
    juce::SmoothedValue<float> trkFromGainSmoothed, trkToGainSmoothed;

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
