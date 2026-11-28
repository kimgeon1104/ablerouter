#pragma once

#ifndef NOMINMAX
 #define NOMINMAX
#endif
#include <windows.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <wrl/client.h>

#include "AudioCommon.h"

namespace wasapi
{
    using Microsoft::WRL::ComPtr;

    enum class SampleKind { Float32, Int16, Int24, Int32, Unsupported };

    struct Format
    {
        SampleKind kind = SampleKind::Unsupported;
        int channels = 0;
        int bytesPerSample = 0;
        int frameBytes = 0;
        double rate = 0.0;
    };

    struct CoTaskFormat
    {
        WAVEFORMATEX* f = nullptr;
        ~CoTaskFormat() { if (f != nullptr) CoTaskMemFree (f); }
    };

    std::wstring hrText (const wchar_t* what, HRESULT hr);
    std::wstring friendlyName (IMMDevice* dev);
    bool parseFormat (const WAVEFORMATEX* f, Format& out);
    float readSample (const BYTE* p, SampleKind k);
    void writeSample (BYTE* p, SampleKind k, float v);

    // Empty id = Windows default output device.
    HRESULT getRenderDevice (const std::wstring& id, ComPtr<IMMDevice>& out);
    std::vector<RenderDeviceInfo> listRenderDevices();
}
