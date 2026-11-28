#include "WasapiCommon.h"
#include "LoopbackCapture.h"

#include <avrt.h>
#include <chrono>

using namespace wasapi;

LoopbackCapture::~LoopbackCapture()
{
    stop();
}

void LoopbackCapture::start()
{
    if (running.exchange (true))
        return;

    thread = std::thread ([this] { threadMain(); });
}

void LoopbackCapture::stop()
{
    running = false;
    if (thread.joinable())
        thread.join();
    setStatus (State::Stopped, L"Stopped");
}

void LoopbackCapture::setDevice (const std::wstring& deviceId)
{
    {
        std::lock_guard<std::mutex> g (lock);
        if (deviceId == requestedId)
            return;
        requestedId = deviceId;
    }
    restartRequested = true;
}

std::wstring LoopbackCapture::getDeviceId() const
{
    std::lock_guard<std::mutex> g (lock);
    return requestedId;
}

std::wstring LoopbackCapture::getStatusText() const
{
    std::lock_guard<std::mutex> g (lock);
    return statusText;
}

void LoopbackCapture::setStatus (State s, const std::wstring& text)
{
    {
        std::lock_guard<std::mutex> g (lock);
        statusText = text;
    }
    state = s;
}

std::vector<RenderDeviceInfo> LoopbackCapture::listRenderDevices()
{
    return wasapi::listDevices (false);
}

std::vector<RenderDeviceInfo> LoopbackCapture::listInputDevices()
{
    return wasapi::listDevices (true);
}

const wchar_t* LoopbackCapture::defaultInputId()
{
    return wasapi::defaultInputId;
}

void LoopbackCapture::threadMain()
{
    const HRESULT co = CoInitializeEx (nullptr, COINIT_MULTITHREADED);
    DWORD taskIndex = 0;
    HANDLE mmcss = AvSetMmThreadCharacteristicsW (L"Pro Audio", &taskIndex);

    while (running)
    {
        restartRequested = false;
        const std::wstring id = getDeviceId();

        if (id == L"off")
        {
            // Capture switched off: no device open until the choice changes.
            sampleRate = 0.0;
            setStatus (State::Stopped, L"Off");
            while (running && ! restartRequested)
                std::this_thread::sleep_for (std::chrono::milliseconds (50));
            continue;
        }

        std::wstring error;
        if (! runSession (id, error))
        {
            sampleRate = 0.0;
            setStatus (State::Error, error);

            // Retry after a second, unless the device choice changes first.
            for (int i = 0; i < 20 && running && ! restartRequested; ++i)
                std::this_thread::sleep_for (std::chrono::milliseconds (50));
        }
    }

    sampleRate = 0.0;

    if (mmcss != nullptr)
        AvRevertMmThreadCharacteristics (mmcss);

    if (SUCCEEDED (co))
        CoUninitialize();
}

bool LoopbackCapture::runSession (const std::wstring& id, std::wstring& error)
{
    setStatus (State::Opening, L"Opening device...");

    ComPtr<IMMDevice> dev;
    bool isOutput = true;
    HRESULT hr = getCaptureSource (id, dev, isOutput);
    if (FAILED (hr)) { error = L"Selected device is not available"; return false; }

    const std::wstring name = friendlyName (dev.Get());

    ComPtr<IAudioClient> client;
    hr = dev->Activate (__uuidof (IAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void**> (client.GetAddressOf()));
    if (FAILED (hr)) { error = hrText (L"Activate", hr); return false; }

    CoTaskFormat mix;
    hr = client->GetMixFormat (&mix.f);
    if (FAILED (hr)) { error = hrText (L"GetMixFormat", hr); return false; }

    Format fmt;
    if (! parseFormat (mix.f, fmt)) { error = L"Unsupported device sample format"; return false; }

    // 200 ms shared-mode buffer: loopback for output devices, plain capture for input devices.
    hr = client->Initialize (AUDCLNT_SHAREMODE_SHARED, isOutput ? AUDCLNT_STREAMFLAGS_LOOPBACK : 0u,
                             2000000, 0, mix.f, nullptr);
    if (FAILED (hr)) { error = hrText (isOutput ? L"Initialize loopback" : L"Initialize capture", hr); return false; }

    ComPtr<IAudioCaptureClient> cap;
    hr = client->GetService (IID_PPV_ARGS (&cap));
    if (FAILED (hr)) { error = hrText (L"GetService", hr); return false; }

    hr = client->Start();
    if (FAILED (hr)) { error = hrText (L"Start", hr); return false; }

    sampleRate = fmt.rate;
    channels = fmt.channels;
    sourceIsOutput = isOutput;
    peak = 0.0f;
    ++generation;
    setStatus (State::Running, name.empty() ? std::wstring (L"(unnamed device)") : name);

    std::vector<float> tmp;
    bool ok = true;

    while (running && ! restartRequested)
    {
        UINT32 packet = 0;
        hr = cap->GetNextPacketSize (&packet);
        if (FAILED (hr)) { ok = false; break; }

        while (packet > 0)
        {
            BYTE* data = nullptr;
            UINT32 numFrames = 0;
            DWORD flags = 0;

            hr = cap->GetBuffer (&data, &numFrames, &flags, nullptr, nullptr);
            if (FAILED (hr)) { ok = false; break; }

            tmp.resize ((size_t) numFrames * 2);

            if ((flags & AUDCLNT_BUFFERFLAGS_SILENT) != 0 || data == nullptr)
            {
                std::fill (tmp.begin(), tmp.end(), 0.0f);
            }
            else
            {
                float packetPeak = 0.0f;
                for (UINT32 f = 0; f < numFrames; ++f)
                {
                    const BYTE* frame = data + (size_t) f * (size_t) fmt.frameBytes;
                    const float a = readSample (frame, fmt.kind);
                    const float b = fmt.channels > 1 ? readSample (frame + fmt.bytesPerSample, fmt.kind) : a;
                    tmp[2 * f]     = a;
                    tmp[2 * f + 1] = b;
                    packetPeak = std::max (packetPeak, std::max (std::abs (a), std::abs (b)));
                }

                if (packetPeak > peak.load (std::memory_order_relaxed))
                    peak.store (packetPeak, std::memory_order_relaxed);
            }

            frames.writeInterleavedStereo (tmp.data(), numFrames);
            cap->ReleaseBuffer (numFrames);

            hr = cap->GetNextPacketSize (&packet);
            if (FAILED (hr)) { ok = false; break; }
        }

        if (! ok)
            break;

        std::this_thread::sleep_for (std::chrono::milliseconds (3));
    }

    client->Stop();
    sampleRate = 0.0;

    if (! ok)
    {
        error = (hr == AUDCLNT_E_DEVICE_INVALIDATED) ? L"Device was removed or changed - retrying"
                                                     : hrText (L"Capture", hr);
        return false;
    }

    return true;
}
