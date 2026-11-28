#include "WasapiCommon.h"

#include <initguid.h>
#include <functiondiscoverykeys_devpkey.h>
#include <ksmedia.h>

#include <cstring>
#include <thread>

namespace wasapi
{
std::wstring hrText (const wchar_t* what, HRESULT hr)
{
    wchar_t buf[128];
    swprintf_s (buf, L"%s failed (0x%08X)", what, (unsigned) hr);
    return buf;
}

std::wstring friendlyName (IMMDevice* dev)
{
    std::wstring result;
    ComPtr<IPropertyStore> props;
    if (SUCCEEDED (dev->OpenPropertyStore (STGM_READ, &props)))
    {
        PROPVARIANT v;
        PropVariantInit (&v);
        if (SUCCEEDED (props->GetValue (PKEY_Device_FriendlyName, &v)) && v.vt == VT_LPWSTR && v.pwszVal != nullptr)
            result = v.pwszVal;
        PropVariantClear (&v);
    }
    return result;
}

bool parseFormat (const WAVEFORMATEX* f, Format& out)
{
    bool isFloat = f->wFormatTag == WAVE_FORMAT_IEEE_FLOAT;
    bool isPcm   = f->wFormatTag == WAVE_FORMAT_PCM;

    if (f->wFormatTag == WAVE_FORMAT_EXTENSIBLE)
    {
        auto* ext = reinterpret_cast<const WAVEFORMATEXTENSIBLE*> (f);
        isFloat = IsEqualGUID (ext->SubFormat, KSDATAFORMAT_SUBTYPE_IEEE_FLOAT) != 0;
        isPcm   = IsEqualGUID (ext->SubFormat, KSDATAFORMAT_SUBTYPE_PCM) != 0;
    }

    out.kind = SampleKind::Unsupported;
    if (isFloat && f->wBitsPerSample == 32) out.kind = SampleKind::Float32;
    if (isPcm && f->wBitsPerSample == 16)   out.kind = SampleKind::Int16;
    if (isPcm && f->wBitsPerSample == 24)   out.kind = SampleKind::Int24;
    if (isPcm && f->wBitsPerSample == 32)   out.kind = SampleKind::Int32;

    out.channels = (int) f->nChannels;
    out.bytesPerSample = f->wBitsPerSample / 8;
    out.frameBytes = (int) f->nBlockAlign;
    out.rate = (double) f->nSamplesPerSec;
    return out.kind != SampleKind::Unsupported && out.channels > 0;
}

float readSample (const BYTE* p, SampleKind k)
{
    switch (k)
    {
        case SampleKind::Float32: { float v; std::memcpy (&v, p, 4); return v; }
        case SampleKind::Int16:   { int16_t v; std::memcpy (&v, p, 2); return (float) v / 32768.0f; }
        case SampleKind::Int24:
        {
            const int32_t v = (int32_t) ((uint32_t) p[0] << 8 | (uint32_t) p[1] << 16 | (uint32_t) p[2] << 24);
            return (float) (v >> 8) / 8388608.0f;
        }
        case SampleKind::Int32:   { int32_t v; std::memcpy (&v, p, 4); return (float) ((double) v / 2147483648.0); }
        case SampleKind::Unsupported: default: return 0.0f;
    }
}

void writeSample (BYTE* p, SampleKind k, float v)
{
    const float c = std::clamp (v, -1.0f, 1.0f);

    switch (k)
    {
        case SampleKind::Float32: std::memcpy (p, &v, 4); break;
        case SampleKind::Int16:   { const auto s = (int16_t) std::lrint (c * 32767.0f); std::memcpy (p, &s, 2); break; }
        case SampleKind::Int24:
        {
            const auto s = (int32_t) std::lrint (c * 8388607.0f);
            p[0] = (BYTE) (s & 0xff); p[1] = (BYTE) ((s >> 8) & 0xff); p[2] = (BYTE) ((s >> 16) & 0xff);
            break;
        }
        case SampleKind::Int32:   { const auto s = (int32_t) std::llrint ((double) c * 2147483647.0); std::memcpy (p, &s, 4); break; }
        case SampleKind::Unsupported: default: break;
    }
}

HRESULT getRenderDevice (const std::wstring& id, ComPtr<IMMDevice>& out)
{
    ComPtr<IMMDeviceEnumerator> en;
    HRESULT hr = CoCreateInstance (__uuidof (MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS (&en));
    if (FAILED (hr))
        return hr;

    return id.empty() ? en->GetDefaultAudioEndpoint (eRender, eConsole, &out)
                      : en->GetDevice (id.c_str(), &out);
}

HRESULT getCaptureSource (const std::wstring& id, ComPtr<IMMDevice>& out, bool& isOutput)
{
    ComPtr<IMMDeviceEnumerator> en;
    HRESULT hr = CoCreateInstance (__uuidof (MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS (&en));
    if (FAILED (hr))
        return hr;

    if (id.empty())
        hr = en->GetDefaultAudioEndpoint (eRender, eConsole, &out);
    else if (id == defaultInputId)
        hr = en->GetDefaultAudioEndpoint (eCapture, eConsole, &out);
    else
        hr = en->GetDevice (id.c_str(), &out);

    if (FAILED (hr))
        return hr;

    ComPtr<IMMEndpoint> endpoint;
    EDataFlow flow = eRender;
    if (SUCCEEDED (out.As (&endpoint)))
        endpoint->GetDataFlow (&flow);

    isOutput = flow == eRender;
    return S_OK;
}

std::vector<RenderDeviceInfo> listDevices (bool inputs)
{
    std::vector<RenderDeviceInfo> out;

    // Run on a fresh thread so we never fight with the host's COM apartment.
    std::thread t ([&out, inputs]
    {
        const HRESULT co = CoInitializeEx (nullptr, COINIT_MULTITHREADED);

        {
            ComPtr<IMMDeviceEnumerator> en;
            ComPtr<IMMDeviceCollection> coll;

            if (SUCCEEDED (CoCreateInstance (__uuidof (MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS (&en)))
                && SUCCEEDED (en->EnumAudioEndpoints (inputs ? eCapture : eRender, DEVICE_STATE_ACTIVE, &coll)))
            {
                UINT count = 0;
                coll->GetCount (&count);

                for (UINT i = 0; i < count; ++i)
                {
                    ComPtr<IMMDevice> dev;
                    LPWSTR id = nullptr;

                    if (SUCCEEDED (coll->Item (i, &dev)) && SUCCEEDED (dev->GetId (&id)))
                    {
                        out.push_back ({ id, friendlyName (dev.Get()) });
                        CoTaskMemFree (id);
                    }
                }
            }
        }

        if (SUCCEEDED (co))
            CoUninitialize();
    });

    t.join();
    return out;
}
}
