// Runs the plugin processor in real time against real Windows audio devices (no DAW).
//  Phase 1 (capture): plays a quiet 440 Hz tone on the default output, feeds a 1 kHz track input,
//                     checks output = input + captured 440 Hz.
//  Phase 2 (send):    sends a quiet 1 kHz track input to the default output device, and checks it
//                     with an independent loopback capture of that device.
#ifndef NOMINMAX
 #define NOMINMAX
#endif
#include <windows.h>
#include <mmsystem.h>
#include <mmdeviceapi.h>
#include <audiopolicy.h>
#include <endpointvolume.h>
#pragma comment(lib, "winmm.lib")

#include "PluginProcessor.h"
#include <chrono>
#include <cmath>
#include <cstdio>
#include <thread>

static constexpr double pi = 3.14159265358979;

static std::vector<char> makeToneWav (int rate, double seconds, double freq, float amp)
{
    const int frames = (int) (rate * seconds);
    const int dataBytes = frames * 2 * 2;
    std::vector<char> wav (44 + (size_t) dataBytes);
    auto put32 = [&] (size_t o, uint32_t v) { memcpy (&wav[o], &v, 4); };
    auto put16 = [&] (size_t o, uint16_t v) { memcpy (&wav[o], &v, 2); };
    memcpy (&wav[0], "RIFF", 4); put32 (4, 36 + dataBytes); memcpy (&wav[8], "WAVE", 4);
    memcpy (&wav[12], "fmt ", 4); put32 (16, 16); put16 (20, 1); put16 (22, 2);
    put32 (24, rate); put32 (28, rate * 4); put16 (32, 4); put16 (34, 16);
    memcpy (&wav[36], "data", 4); put32 (40, dataBytes);
    for (int i = 0; i < frames; ++i)
    {
        const auto s = (int16_t) (amp * 32767.0 * std::sin (2.0 * pi * freq * i / rate));
        put16 (44 + (size_t) i * 4, (uint16_t) s);
        put16 (46 + (size_t) i * 4, (uint16_t) s);
    }
    return wav;
}

struct Meter
{
    double sq = 0.0; long count = 0, crossings = 0; float prev = 0.0f;
    void add (float v) { sq += v * v; if ((prev < 0.0f) != (v < 0.0f)) ++crossings; prev = v; ++count; }
    double rms() const { return count ? std::sqrt (sq / count) : 0.0; }
    double freq (double rate) const { return count ? crossings / 2.0 / (count / rate) : 0.0; }
};

// Runs the processor in real time for `seconds`; calls perSample(in, outL, outR) after the first second.
template <typename Fn>
static void runRealtime (AblerouterProcessor& proc, double rate, int block, double seconds, float inAmp, Fn&& perSample,
                         std::function<void()> perSecond)
{
    juce::AudioBuffer<float> buf (2, block);
    juce::MidiBuffer midi;
    std::vector<float> in ((size_t) block);
    double phase = 0.0;
    const int blocksPerSecond = (int) (rate / block);
    auto next = std::chrono::steady_clock::now();

    for (int b = 0; b < (int) (blocksPerSecond * seconds); ++b)
    {
        next += std::chrono::microseconds ((long long) (1e6 * block / rate));
        std::this_thread::sleep_until (next);

        for (int i = 0; i < block; ++i)
        {
            in[(size_t) i] = inAmp * (float) std::sin (phase);
            phase += 2.0 * pi * 1000.0 / rate;
        }
        for (int ch = 0; ch < 2; ++ch)
            buf.copyFrom (ch, 0, in.data(), block);

        proc.processBlock (buf, midi);

        if (b >= blocksPerSecond)
            for (int i = 0; i < block; ++i)
                perSample (in[(size_t) i], buf.getSample (0, i), buf.getSample (1, i));

        if (b % blocksPerSecond == 0)
            perSecond();
    }
}

// --probe <device name substring> [--tone | --tone-into <output name>] [seconds]
// Captures that device (output via loopback, or input) and reports what actually arrives.
// --tone plays a quiet 440 Hz tone into the probed output device; --tone-into plays it into another output.
static int probe (const std::wstring& match, bool playTone, const std::wstring& toneInto, int seconds)
{
    auto devices = LoopbackCapture::listRenderDevices();
    const size_t numOutputs = devices.size();
    for (auto& d : LoopbackCapture::listInputDevices())
        devices.push_back (d);

    std::wstring toneId;
    if (! toneInto.empty())
        for (auto& o : LoopbackCapture::listRenderDevices())
            if (o.name.find (toneInto) != std::wstring::npos) { toneId = o.id; break; }

    for (size_t di = 0; di < devices.size(); ++di)
    {
        auto& d = devices[di];
        if (d.name.find (match) == std::wstring::npos)
            continue;

        const bool isOutput = di < numOutputs;
        if (playTone && isOutput)
            toneId = d.id;
        playTone = ! toneId.empty();

        std::wprintf (L"Probing %s: %s%s\n", isOutput ? L"output" : L"input", d.name.c_str(),
                      playTone ? L"  (+ playing a quiet 440 Hz tone)" : L"");
        LoopbackCapture cap;
        cap.setDevice (d.id);
        cap.start();

        // Optional: play a tone so we can tell "capture broken" from "nothing playing".
        DeviceRender tone;
        std::atomic<bool> toneRun { playTone };
        std::thread toneThread;
        if (playTone)
        {
            tone.setSource (48000.0, 480);
            tone.setTargetMs (40.0f);
            tone.setTarget (true, toneId);
            toneThread = std::thread ([&]
            {
                std::vector<float> l (480), r (480);
                double ph = 0.0;
                auto next = std::chrono::steady_clock::now();
                while (toneRun)
                {
                    next += std::chrono::milliseconds (10);
                    std::this_thread::sleep_until (next);
                    for (int i = 0; i < 480; ++i) { l[(size_t) i] = r[(size_t) i] = 0.05f * (float) std::sin (ph); ph += 2.0 * pi * 440.0 / 48000.0; }
                    tone.ring().write (l.data(), r.data(), 480);
                }
            });
        }

        std::this_thread::sleep_for (std::chrono::milliseconds (500));
        const uint64_t start = cap.ring().getWritten();
        std::this_thread::sleep_for (std::chrono::seconds (seconds));
        const uint64_t end = cap.ring().getWritten();

        if (playTone)
        {
            std::wprintf (L"  tone render: state=%d streaming=%d dropouts=%d  %s\n", (int) tone.getState(),
                          (int) tone.isStreaming(), tone.getUnderruns(), tone.getStatusText().c_str());
            toneRun = false;
            toneThread.join();
            tone.setTarget (false, {});
        }

        double sq = 0.0; float peak = 0.0f;
        for (uint64_t i = start; i < end; ++i)
        {
            const float l = cap.ring().l (i), r = cap.ring().r (i);
            sq += 0.5 * (l * l + r * r);
            peak = std::max (peak, std::max (std::abs (l), std::abs (r)));
        }
        const double frames = (double) (end - start);
        std::wprintf (L"  state=%d status=%s rate=%.0f ch=%d\n", (int) cap.getState(), cap.getStatusText().c_str(),
                      cap.getSampleRate(), cap.getChannels());
        std::printf ("  frames in %d s: %.0f (%.0f/s)\n", seconds, frames, frames / seconds);
        std::printf ("  peak = %.6f (%.1f dBFS), rms = %.6f\n", peak,
                     peak > 0 ? 20.0 * std::log10 (peak) : -999.0, frames > 0 ? std::sqrt (sq / frames) : 0.0);
        cap.stop();

        // Which apps have audio sessions on this endpoint?
        CoInitializeEx (nullptr, COINIT_MULTITHREADED);
        IMMDeviceEnumerator* en = nullptr; IMMDevice* dev = nullptr; IAudioSessionManager2* mgr = nullptr;
        IAudioSessionEnumerator* sessions = nullptr;
        if (SUCCEEDED (CoCreateInstance (__uuidof (MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS (&en)))
            && SUCCEEDED (en->GetDevice (d.id.c_str(), &dev)))
        {
            IAudioEndpointVolume* vol = nullptr;
            if (SUCCEEDED (dev->Activate (__uuidof (IAudioEndpointVolume), CLSCTX_ALL, nullptr, (void**) &vol)))
            {
                BOOL mute = FALSE; float scalar = 0.0f; DWORD hw = 0;
                vol->GetMute (&mute); vol->GetMasterVolumeLevelScalar (&scalar); vol->QueryHardwareSupport (&hw);
                std::printf ("  endpoint volume: %.0f%%  mute=%d  hw-volume=%d\n", scalar * 100.0f, (int) mute, (int) ((hw & 1) != 0));
                vol->Release();
            }
        }
        if (dev != nullptr
            && SUCCEEDED (dev->Activate (__uuidof (IAudioSessionManager2), CLSCTX_ALL, nullptr, (void**) &mgr))
            && SUCCEEDED (mgr->GetSessionEnumerator (&sessions)))
        {
            int count = 0;
            sessions->GetCount (&count);
            std::printf ("  audio sessions on this device: %d\n", count);
            for (int i = 0; i < count; ++i)
            {
                IAudioSessionControl* c = nullptr; IAudioSessionControl2* c2 = nullptr;
                if (FAILED (sessions->GetSession (i, &c)) || FAILED (c->QueryInterface (IID_PPV_ARGS (&c2)))) continue;
                DWORD pid = 0; AudioSessionState st = AudioSessionStateInactive;
                c2->GetProcessId (&pid); c2->GetState (&st);
                wchar_t exe[MAX_PATH] = L"?"; DWORD len = MAX_PATH;
                if (HANDLE h = OpenProcess (PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid))
                {
                    QueryFullProcessImageNameW (h, 0, exe, &len);
                    CloseHandle (h);
                }
                const wchar_t* name = wcsrchr (exe, L'\\') ? wcsrchr (exe, L'\\') + 1 : exe;
                std::wprintf (L"    pid %5lu  %-10s  %s\n", pid,
                              st == AudioSessionStateActive ? L"ACTIVE" : st == AudioSessionStateInactive ? L"inactive" : L"expired",
                              pid == 0 ? L"(system sounds)" : name);
                c2->Release(); c->Release();
            }
        }
        return 0;
    }

    std::printf ("No device matched\n");
    return 1;
}

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI juceInit;

    std::printf ("Render devices:\n");
    for (auto& d : LoopbackCapture::listRenderDevices())
        std::wprintf (L"  - %s\n", d.name.c_str());

    // --snapshot <out.png>: run the processor briefly (tone input, capture default output) and render the editor.
    if (argc >= 3 && std::string (argv[1]) == "--snapshot")
    {
        AblerouterProcessor proc;
        proc.setPlayConfigDetails (2, 2, 48000.0, 480);
        proc.prepareToPlay (48000.0, 480);
        proc.setSendDevice (AblerouterProcessor::sendDefault);
        auto wav = makeToneWav (48000, 1.0, 440.0, 0.05f);
        PlaySoundA (wav.data(), nullptr, SND_MEMORY | SND_ASYNC | SND_LOOP);

        std::unique_ptr<juce::AudioProcessorEditor> ed (proc.createEditor());
        ed->setVisible (true);

        juce::AudioBuffer<float> buf (2, 480);
        juce::MidiBuffer midi;
        double ph = 0.0;
        auto next = std::chrono::steady_clock::now();
        for (int b = 0; b < 300; ++b)
        {
            next += std::chrono::milliseconds (10);
            std::this_thread::sleep_until (next);
            for (int i = 0; i < 480; ++i, ph += 2.0 * pi * 1000.0 / 48000.0)
                buf.setSample (0, i, 0.3f * (float) std::sin (ph)), buf.setSample (1, i, 0.3f * (float) std::sin (ph));
            proc.processBlock (buf, midi);
            juce::MessageManager::getInstance()->runDispatchLoopUntil (1);
        }
        PlaySoundA (nullptr, nullptr, 0);

        auto img = ed->createComponentSnapshot (ed->getLocalBounds(), true, 1.0f);
        juce::File out (juce::File::getCurrentWorkingDirectory().getChildFile (argv[2]));
        out.deleteFile();
        juce::FileOutputStream os (out);
        juce::PNGImageFormat().writeImageToStream (img, os);
        std::printf ("snapshot written: %s\n", out.getFullPathName().toRawUTF8());
        ed.reset();
        return 0;
    }

    if (argc >= 3 && std::string (argv[1]) == "--probe")
    {
        bool playTone = false;
        std::wstring toneInto;
        int seconds = 3;
        for (int i = 3; i < argc; ++i)
        {
            if (std::string (argv[i]) == "--tone") playTone = true;
            else if (std::string (argv[i]) == "--tone-into" && i + 1 < argc) toneInto = juce::String (argv[++i]).toWideCharPointer();
            else seconds = juce::jlimit (1, 120, std::atoi (argv[i]));
        }
        return probe (juce::String (argv[2]).toWideCharPointer(), playTone, toneInto, seconds);
    }

    const double rate = 44100.0;   // deliberately different from the usual 48 kHz device rate
    const int block = 441;
    bool allOk = true;

    // ---------------- Phase 1: capture ----------------
    {
        std::printf ("\n[Phase 1] capture default output -> track\n");
        AblerouterProcessor proc;
        proc.setPlayConfigDetails (2, 2, rate, block);
        proc.prepareToPlay (rate, block);

        auto wav = makeToneWav (48000, 1.0, 440.0, 0.05f);
        PlaySoundA (wav.data(), nullptr, SND_MEMORY | SND_ASYNC | SND_LOOP);

        Meter ext;
        long lrMismatch = 0;
        runRealtime (proc, rate, block, 5.0, 0.1f,
            [&] (float in, float l, float r) { ext.add (l - in); if (std::abs (l - r) > 1e-4f) ++lrMismatch; },
            [&] { std::wprintf (L"  state=%d streaming=%d fill=%.1fms dropouts=%d  %s\n",
                                (int) proc.getCapture().getState(), (int) proc.streaming.load(), proc.fillMs.load(),
                                proc.underruns.load(), proc.getCapture().getStatusText().c_str()); });

        PlaySoundA (nullptr, nullptr, 0);

        const bool ok = ext.rms() > 0.002 && std::abs (ext.freq (rate) - 440.0) < 10.0;
        std::printf ("  captured RMS=%.4f freq=%.1f Hz (expect 440), L/R mismatches=%ld -> %s\n",
                     ext.rms(), ext.freq (rate), lrMismatch, ok ? "PASS" : "FAIL");
        allOk &= ok;
    }

    std::this_thread::sleep_for (std::chrono::milliseconds (500));

    // ---------------- Phase 2: send ----------------
    {
        std::printf ("\n[Phase 2] track input -> send to default output\n");
        AblerouterProcessor proc;
        proc.setPlayConfigDetails (2, 2, rate, block);
        proc.apvts.getParameter ("extOn")->setValueNotifyingHost (0.0f);   // don't mix the capture back in
        proc.prepareToPlay (rate, block);
        proc.setSendDevice (AblerouterProcessor::sendDefault);

        // Independent monitor: capture the default output and pull it at 48 kHz.
        LoopbackCapture monitor;
        monitor.start();
        DriftReader monReader;
        Meter mon;
        std::vector<float> ml (480), mr (480);
        std::atomic<bool> monRun { true };
        std::thread monThread ([&]
        {
            auto next = std::chrono::steady_clock::now();
            int t = 0;
            while (monRun)
            {
                next += std::chrono::milliseconds (10);
                std::this_thread::sleep_until (next);
                const double sr = monitor.getSampleRate();
                monReader.read (monitor.ring(), sr, 48000.0, 0.04 * sr, ml.data(), mr.data(), 480);
                if (++t > 150)  // skip the first 1.5 s
                    for (float v : ml) mon.add (v);
            }
        });

        Meter dry;
        runRealtime (proc, rate, block, 5.0, 0.05f,
            [&] (float in, float l, float) { dry.add (l - in); },
            [&] { auto& r = proc.getRender();
                  std::wprintf (L"  state=%d streaming=%d fill=%.1fms dropouts=%d  %s\n",
                                (int) r.getState(), (int) r.isStreaming(), r.getFillMs(), r.getUnderruns(),
                                r.getStatusText().c_str()); });

        monRun = false;
        monThread.join();
        monitor.stop();

        const bool ok = mon.rms() > 0.002 && std::abs (mon.freq (48000.0) - 1000.0) < 20.0;
        std::printf ("  heard on device RMS=%.4f freq=%.1f Hz (expect 1000) -> %s\n",
                     mon.rms(), mon.freq (48000.0), ok ? "PASS" : "FAIL");
        std::printf ("  track output unchanged by send: residual RMS=%.6f -> %s\n",
                     dry.rms(), dry.rms() < 1e-5 ? "PASS" : "FAIL");
        allOk &= ok && dry.rms() < 1e-5;
    }

    std::printf ("\n%s\n", allOk ? "ALL PASS" : "SOME FAILED");
    return allOk ? 0 : 1;
}
