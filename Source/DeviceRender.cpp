#include "WasapiCommon.h"
#include "DeviceRender.h"

#include <avrt.h>
#include <chrono>

using namespace wasapi;

DeviceRender::~DeviceRender()
{
    std::lock_guard<std::mutex> g (controlLock);
    stopThread();
}

void DeviceRender::setTarget (bool shouldBeEnabled, const std::wstring& deviceId)
{
    std::lock_guard<std::mutex> g (controlLock);

    bool idChanged = false;
    {
        std::lock_guard<std::mutex> l (lock);
        idChanged = deviceId != requestedId;
        requestedId = deviceId;
    }

    if (! shouldBeEnabled)
    {
        stopThread();
        return;
    }

    if (! running)
        startThread();
    else if (idChanged)
        restartRequested = true;
}

void DeviceRender::startThread()
{
    running = true;
    enabled = true;
    thread = std::thread ([this] { threadMain(); });
}

void DeviceRender::stopThread()
{
    enabled = false;
    running = false;
    if (thread.joinable())
        thread.join();
    streaming = false;
    deviceRate = 0.0;
    setStatus (State::Off, L"Off");
}

std::wstring DeviceRender::getStatusText() const
{
    std::lock_guard<std::mutex> g (lock);
    return statusText;
}

void DeviceRender::setStatus (State s, const std::wstring& text)
{
    {
        std::lock_guard<std::mutex> g (lock);
        statusText = text;
    }
    state = s;
}

void DeviceRender::threadMain()
{
    const HRESULT co = CoInitializeEx (nullptr, COINIT_MULTITHREADED);
    DWORD taskIndex = 0;
    HANDLE mmcss = AvSetMmThreadCharacteristicsW (L"Pro Audio", &taskIndex);

    while (running)
    {
        restartRequested = false;
        std::wstring id;
        {
            std::lock_guard<std::mutex> g (lock);
            id = requestedId;
        }

        std::wstring error;
        if (! runSession (id, error))
        {
            streaming = false;
            deviceRate = 0.0;
            setStatus (State::Error, error);

            for (int i = 0; i < 20 && running && ! restartRequested; ++i)
                std::this_thread::sleep_for (std::chrono::milliseconds (50));
        }
    }

    if (mmcss != nullptr)
        AvRevertMmThreadCharacteristics (mmcss);

    if (SUCCEEDED (co))
        CoUninitialize();
}

bool DeviceRender::runSession (const std::wstring& id, std::wstring& error)
{
    setStatus (State::Opening, L"Opening device...");

    ComPtr<IMMDevice> dev;
    HRESULT hr = getRenderDevice (id, dev);
    if (FAILED (hr)) { error = L"Selected output device is not available"; return false; }

    const std::wstring name = friendlyName (dev.Get());

    ComPtr<IAudioClient> client;
    hr = dev->Activate (__uuidof (IAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void**> (client.GetAddressOf()));
    if (FAILED (hr)) { error = hrText (L"Activate", hr); return false; }

    CoTaskFormat mix;
    hr = client->GetMixFormat (&mix.f);
    if (FAILED (hr)) { error = hrText (L"GetMixFormat", hr); return false; }

    Format fmt;
    if (! parseFormat (mix.f, fmt)) { error = L"Unsupported device sample format"; return false; }

    // 100 ms shared-mode buffer; we only keep ~20 ms of it filled to limit latency.
    hr = client->Initialize (AUDCLNT_SHAREMODE_SHARED, 0, 1000000, 0, mix.f, nullptr);
    if (FAILED (hr)) { error = hrText (L"Initialize render", hr); return false; }

    UINT32 bufferFrames = 0;
    hr = client->GetBufferSize (&bufferFrames);
    if (FAILED (hr)) { error = hrText (L"GetBufferSize", hr); return false; }

    ComPtr<IAudioRenderClient> renderClient;
    hr = client->GetService (IID_PPV_ARGS (&renderClient));
    if (FAILED (hr)) { error = hrText (L"GetService", hr); return false; }

    const UINT32 keepFilled = std::min (bufferFrames, (UINT32) (fmt.rate * 0.02));

    // Prime with silence so the device starts cleanly.
    BYTE* data = nullptr;
    if (SUCCEEDED (renderClient->GetBuffer (keepFilled, &data)))
        renderClient->ReleaseBuffer (keepFilled, AUDCLNT_BUFFERFLAGS_SILENT);

    hr = client->Start();
    if (FAILED (hr)) { error = hrText (L"Start", hr); return false; }

    deviceRate = fmt.rate;
    deviceChannels = fmt.channels;
    setStatus (State::Running, name.empty() ? std::wstring (L"(unnamed device)") : name);

    DriftReader reader;
    reader.reset (frames);
    std::vector<float> L, R;
    bool ok = true;

    while (running && ! restartRequested)
    {
        UINT32 padding = 0;
        hr = client->GetCurrentPadding (&padding);
        if (FAILED (hr)) { ok = false; break; }

        if (padding < keepFilled)
        {
            const UINT32 n = keepFilled - padding;
            L.resize (n);
            R.resize (n);

            const double src = sourceRate.load();
            const double target = targetMs.load() * 0.001 * src + (double) sourceBlock.load();
            reader.read (frames, src, fmt.rate, target, L.data(), R.data(), (int) n);

            hr = renderClient->GetBuffer (n, &data);
            if (FAILED (hr)) { ok = false; break; }

            for (UINT32 f = 0; f < n; ++f)
            {
                BYTE* frame = data + (size_t) f * (size_t) fmt.frameBytes;

                if (fmt.channels == 1)
                {
                    writeSample (frame, fmt.kind, 0.5f * (L[f] + R[f]));
                    continue;
                }

                writeSample (frame, fmt.kind, L[f]);
                writeSample (frame + fmt.bytesPerSample, fmt.kind, R[f]);

                for (int ch = 2; ch < fmt.channels; ++ch)
                    writeSample (frame + (size_t) ch * (size_t) fmt.bytesPerSample, fmt.kind, 0.0f);
            }

            renderClient->ReleaseBuffer (n, 0);

            streaming = reader.isStreaming();
            fillMs = reader.getFillMs();
            underruns = reader.getUnderruns();
        }

        std::this_thread::sleep_for (std::chrono::milliseconds (2));
    }

    client->Stop();

    if (! ok)
    {
        error = (hr == AUDCLNT_E_DEVICE_INVALIDATED) ? L"Device was removed or changed - retrying"
                                                     : hrText (L"Render", hr);
        return false;
    }

    return true;
}
