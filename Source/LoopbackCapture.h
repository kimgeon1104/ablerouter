#pragma once

#include "AudioCommon.h"

#include <mutex>
#include <thread>

// Captures audio from a Windows device:
//  - output (render) device: what it is playing, via WASAPI loopback
//  - input (recording) device: what it records, via a normal shared-mode capture stream
class LoopbackCapture
{
public:
    enum class State { Stopped, Opening, Running, Error };

    LoopbackCapture() = default;
    ~LoopbackCapture();

    void start();
    void stop();

    // "" = Windows default output, defaultInputId() = Windows default input, else any endpoint id.
    void setDevice (const std::wstring& deviceId);
    std::wstring getDeviceId() const;

    static std::vector<RenderDeviceInfo> listRenderDevices();
    static std::vector<RenderDeviceInfo> listInputDevices();
    static const wchar_t* defaultInputId();

    bool isSourceOutput() const noexcept       { return sourceIsOutput.load(); }

    // Peak of the raw captured signal since the last call (UI meter).
    float takePeak() noexcept                  { return peak.exchange (0.0f); }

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
    std::atomic<bool> sourceIsOutput { true };
    std::atomic<float> peak { 0.0f };

    mutable std::mutex lock;
    std::wstring requestedId;
    std::wstring statusText;
};
