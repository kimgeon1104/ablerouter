#pragma once

#include "AudioCommon.h"

#include <mutex>
#include <thread>

// Captures what a Windows render (output) device is playing, using WASAPI loopback.
class LoopbackCapture
{
public:
    enum class State { Stopped, Opening, Running, Error };

    LoopbackCapture() = default;
    ~LoopbackCapture();

    void start();
    void stop();

    // Empty id = Windows default output device.
    void setDevice (const std::wstring& deviceId);
    std::wstring getDeviceId() const;

    static std::vector<RenderDeviceInfo> listRenderDevices();

    FrameRing& ring() noexcept                 { return frames; }
    double getSampleRate() const noexcept      { return sampleRate.load(); }
    int getChannels() const noexcept           { return channels.load(); }
    uint32_t getGeneration() const noexcept    { return generation.load(); }
    State getState() const noexcept            { return state.load(); }
    std::wstring getStatusText() const;        // device name, or error message

private:
    void threadMain();
    bool runSession (const std::wstring& id, std::wstring& error);
    void setStatus (State s, const std::wstring& text);

    FrameRing frames;
    std::thread thread;
    std::atomic<bool> running { false };
    std::atomic<bool> restartRequested { false };
    std::atomic<double> sampleRate { 0.0 };
    std::atomic<int> channels { 0 };
    std::atomic<uint32_t> generation { 0 };
    std::atomic<State> state { State::Stopped };

    mutable std::mutex lock;
    std::wstring requestedId;
    std::wstring statusText;
};
