#include "PluginProcessor.h"
#include "PluginEditor.h"

namespace
{
    constexpr float minDb = -60.0f;

    float dbToGain (float db)
    {
        return db <= minDb ? 0.0f : juce::Decibels::decibelsToGain (db);
    }
}

juce::AudioProcessorValueTreeState::ParameterLayout AblerouterProcessor::createLayout()
{
    using namespace juce;
    AudioProcessorValueTreeState::ParameterLayout layout;

    auto dbAttr = AudioParameterFloatAttributes().withLabel ("dB")
                    .withStringFromValueFunction ([] (float v, int) { return v <= minDb ? String ("-inf") : String (v, 1); });

    // Names are what Live shows in its device panel (Configure mode) and automation lanes.
    layout.add (std::make_unique<AudioParameterFloat> (ParameterID { "inGain", 1 }, "Track Level",
                                                       NormalisableRange<float> (minDb, 12.0f, 0.1f, 2.5f), 0.0f, dbAttr));
    layout.add (std::make_unique<AudioParameterBool> (ParameterID { "extOn", 1 }, "Capture On", true));
    layout.add (std::make_unique<AudioParameterFloat> (ParameterID { "extGain", 1 }, "Capture Level",
                                                       NormalisableRange<float> (minDb, 12.0f, 0.1f, 2.5f), 0.0f, dbAttr));
    layout.add (std::make_unique<AudioParameterBool> (ParameterID { "sendOn", 1 }, "Send On", true));
    layout.add (std::make_unique<AudioParameterFloat> (ParameterID { "sendGain", 1 }, "Send Level",
                                                       NormalisableRange<float> (minDb, 12.0f, 0.1f, 2.5f), 0.0f, dbAttr));
    layout.add (std::make_unique<AudioParameterFloat> (ParameterID { "bufferMs", 1 }, "Buffer",
                                                       NormalisableRange<float> (10.0f, 200.0f, 1.0f), 40.0f,
                                                       AudioParameterFloatAttributes().withLabel ("ms")));
    return layout;
}

AblerouterProcessor::AblerouterProcessor()
    : AudioProcessor (BusesProperties()
                        .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                        .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "Ablerouter", createLayout())
{
    extGainParam  = apvts.getRawParameterValue ("extGain");
    inGainParam   = apvts.getRawParameterValue ("inGain");
    extOnParam    = apvts.getRawParameterValue ("extOn");
    bufferMsParam = apvts.getRawParameterValue ("bufferMs");
    sendGainParam = apvts.getRawParameterValue ("sendGain");
    sendOnParam   = apvts.getRawParameterValue ("sendOn");

    apvts.state.setProperty ("deviceId", juce::String(), nullptr);
    apvts.state.setProperty ("sendDevice", juce::String(), nullptr);
}

AblerouterProcessor::~AblerouterProcessor()
{
    render.setTarget (false, {});
    capture.stop();
}

bool AblerouterProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto out = layouts.getMainOutputChannelSet();
    if (out != juce::AudioChannelSet::mono() && out != juce::AudioChannelSet::stereo())
        return false;
    return layouts.getMainInputChannelSet() == out;
}

void AblerouterProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    hostRate = sampleRate;
    const size_t size = (size_t) juce::jmax (samplesPerBlock, 1) * 2;
    for (auto* v : { &extL, &extR, &sendL, &sendR })
        v->assign (size, 0.0f);

    for (auto* s : { &extGainSmoothed, &inGainSmoothed, &sendGainSmoothed })
        s->reset (sampleRate, 0.02);
    extGainSmoothed.setCurrentAndTargetValue (dbToGain (extGainParam->load()));
    inGainSmoothed.setCurrentAndTargetValue (dbToGain (inGainParam->load()));
    sendGainSmoothed.setCurrentAndTargetValue (dbToGain (sendGainParam->load()));

    captureReader.reset (capture.ring());
    lastGeneration = capture.getGeneration();
    render.setSource (sampleRate, samplesPerBlock);

    capture.start();
}

void AblerouterProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;

    const int n = buffer.getNumSamples();
    const int numIn = getTotalNumInputChannels();
    const int numOut = getTotalNumOutputChannels();

    for (int ch = numIn; ch < numOut; ++ch)
        buffer.clear (ch, 0, n);

    if ((size_t) n > extL.size())
    {
        // Host sent a bigger block than announced; grow once (rare).
        for (auto* v : { &extL, &extR, &sendL, &sendR })
            v->resize ((size_t) n);
    }

    const float* inL = numIn > 0 ? buffer.getReadPointer (0) : nullptr;
    const float* inR = numIn > 1 ? buffer.getReadPointer (1) : inL;

    // --- Send: track input -> external output device (before our own mixing).
    // "Send On" fades to silence but keeps the stream running, so toggling never glitches the device.
    const bool sendOn = sendOnParam->load() >= 0.5f;
    sendGainSmoothed.setTargetValue (sendOn ? dbToGain (sendGainParam->load()) : 0.0f);

    if (render.isAcceptingAudio() && inL != nullptr)
    {
        float peak = 0.0f;
        for (int i = 0; i < n; ++i)
        {
            const float g = sendGainSmoothed.getNextValue();
            sendL[(size_t) i] = inL[i] * g;
            sendR[(size_t) i] = inR[i] * g;
            peak = std::max (peak, std::max (std::abs (sendL[(size_t) i]), std::abs (sendR[(size_t) i])));
        }

        render.setTargetMs (bufferMsParam->load());
        render.ring().write (sendL.data(), sendR.data(), (size_t) n);
        updatePeak (meterSend, peak);
    }
    else
    {
        sendGainSmoothed.skip (n);
    }

    // --- Capture: external output device -> mixed into the track.
    const double srcRate = capture.getSampleRate();
    if (capture.getGeneration() != lastGeneration)
    {
        lastGeneration = capture.getGeneration();
        captureReader.reset (capture.ring());
    }

    const double target = bufferMsParam->load() * 0.001 * srcRate + n * srcRate / hostRate;
    captureReader.read (capture.ring(), srcRate, hostRate, target, extL.data(), extR.data(), n);
    streaming = captureReader.isStreaming();
    fillMs = captureReader.getFillMs();
    underruns = captureReader.getUnderruns();

    const bool extOn = extOnParam->load() >= 0.5f;
    extGainSmoothed.setTargetValue (extOn ? dbToGain (extGainParam->load()) : 0.0f);
    inGainSmoothed.setTargetValue (dbToGain (inGainParam->load()));

    float pTrack = 0.0f, pExt = 0.0f, pOut = 0.0f;

    if (numOut >= 2)
    {
        float* outL = buffer.getWritePointer (0);
        float* outR = buffer.getWritePointer (1);

        for (int i = 0; i < n; ++i)
        {
            const float gi = inGainSmoothed.getNextValue();
            const float ge = extGainSmoothed.getNextValue();
            const float tl = outL[i] * gi, tr = outR[i] * gi;
            const float el = extL[(size_t) i] * ge, er = extR[(size_t) i] * ge;
            outL[i] = tl + el;
            outR[i] = tr + er;
            pTrack = std::max (pTrack, std::max (std::abs (tl), std::abs (tr)));
            pExt   = std::max (pExt,   std::max (std::abs (el), std::abs (er)));
            pOut   = std::max (pOut,   std::max (std::abs (outL[i]), std::abs (outR[i])));
        }
    }
    else if (numOut == 1)
    {
        float* out = buffer.getWritePointer (0);

        for (int i = 0; i < n; ++i)
        {
            const float gi = inGainSmoothed.getNextValue();
            const float ge = extGainSmoothed.getNextValue();
            const float t = out[i] * gi;
            const float e = 0.5f * (extL[(size_t) i] + extR[(size_t) i]) * ge;
            out[i] = t + e;
            pTrack = std::max (pTrack, std::abs (t));
            pExt   = std::max (pExt, std::abs (e));
            pOut   = std::max (pOut, std::abs (out[i]));
        }
    }

    updatePeak (meterTrack, pTrack);
    updatePeak (meterCapture, pExt);
    updatePeak (meterOut, pOut);
}

void AblerouterProcessor::setCaptureDeviceId (const juce::String& id)
{
    apvts.state.setProperty ("deviceId", id, nullptr);
    capture.setDevice (id.toWideCharPointer());
}

juce::String AblerouterProcessor::getCaptureDeviceId() const
{
    return apvts.state.getProperty ("deviceId").toString();
}

void AblerouterProcessor::setSendDevice (const juce::String& value)
{
    apvts.state.setProperty ("sendDevice", value, nullptr);
    applySendDevice();
}

juce::String AblerouterProcessor::getSendDevice() const
{
    return apvts.state.getProperty ("sendDevice").toString();
}

void AblerouterProcessor::applySendDevice()
{
    const auto value = getSendDevice();
    const bool enabled = value.isNotEmpty();
    const juce::String id = value == sendDefault ? juce::String() : value;
    render.setTarget (enabled, id.toWideCharPointer());
}

void AblerouterProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    if (auto xml = state.createXml())
        copyXmlToBinary (*xml, destData);
}

void AblerouterProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    if (auto xml = getXmlFromBinary (data, sizeInBytes))
    {
        if (xml->hasTagName (apvts.state.getType()))
        {
            apvts.replaceState (juce::ValueTree::fromXml (*xml));
            capture.setDevice (getCaptureDeviceId().toWideCharPointer());
            applySendDevice();
        }
    }
}

juce::AudioProcessorEditor* AblerouterProcessor::createEditor()
{
    return new AblerouterEditor (*this);
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new AblerouterProcessor();
}
