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
static void runRealtime (LoopbackMixerProcessor& proc, double rate, int block, double seconds, float inAmp, Fn&& perSample,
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

int main()
{
    juce::ScopedJuceInitialiser_GUI juceInit;

    std::printf ("Render devices:\n");
    for (auto& d : LoopbackCapture::listRenderDevices())
        std::wprintf (L"  - %s\n", d.name.c_str());

    const double rate = 44100.0;   // deliberately different from the usual 48 kHz device rate
    const int block = 441;
    bool allOk = true;

    // ---------------- Phase 1: capture ----------------
    {
        std::printf ("\n[Phase 1] capture default output -> track\n");
        LoopbackMixerProcessor proc;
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
        LoopbackMixerProcessor proc;
        proc.setPlayConfigDetails (2, 2, rate, block);
        proc.apvts.getParameter ("extOn")->setValueNotifyingHost (0.0f);   // don't mix the capture back in
        proc.prepareToPlay (rate, block);
        proc.setSendDevice (LoopbackMixerProcessor::sendDefault);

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
