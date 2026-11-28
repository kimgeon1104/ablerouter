#pragma once

#include "AudioCommon.h"

#include <mutex>
#include <thread>

// Plays audio written by the plugin's audio thread on a Windows output device (WASAPI shared mode),
// resampling from the host rate to the device rate with clock-drift control.
class DeviceRender
{
public:
    enum class State { Off, Opening, Running, Error };

    DeviceRender() = default;
    ~DeviceRender();

    // Message thread. enabled=false stops the device. Empty id = Windows default output.
    void setTarget (bool enabled, const std::wstring& deviceId);

    // Audio thread (prepareToPlay / processBlock).
    void setSource (double hostRate, int hostBlock)  { sourceRate = hostRate; sourceBlock = hostBlock; }
    void setTargetMs (float ms)                     { targetMs = ms; }
    bool isAcceptingAudio() const noexcept          { return enabled.load(); }
    FrameRing& ring() noexcept                      { return frames; }

    // Status for the UI.
    State getState() const noexcept                 { return state.load(); }
    std::wstring getStatusText() const;
    double getDeviceRate() const noexcept           { return deviceRate.load(); }
    int getDeviceChannels() const noexcept          { return deviceChannels.load(); }
    bool isStreaming() const noexcept               { return streaming.load(); }
    float getFillMs() const noexcept                { return fillMs.load(); }
    int getUnderruns() const noexcept               { return underruns.load(); }

private:
    void startThread();
    void stopThread();
    void threadMain();
    bool runSession (const std::wstring& id, std::wstring& error);
    void setStatus (State s, const std::wstring& text);

    FrameRing frames;
    std::thread thread;
    std::atomic<bool> enabled { false };
    std::atomic<bool> running { false };
    std::atomic<bool> restartRequested { false };

    std::atomic<double> sourceRate { 0.0 };
    std::atomic<int> sourceBlock { 512 };
    std::atomic<float> targetMs { 40.0f };

    std::atomic<State> state { State::Off };
    std::atomic<double> deviceRate { 0.0 };
    std::atomic<int> deviceChannels { 0 };
    std::atomic<bool> streaming { false };
    std::atomic<float> fillMs { 0.0f };
    std::atomic<int> underruns { 0 };

    std::mutex controlLock;   // serialises setTarget calls
    mutable std::mutex lock;
    std::wstring requestedId;
    std::wstring statusText;
};
