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

juce::AudioProcessorValueTreeState::ParameterLayout LoopbackMixerProcessor::createLayout()
{
    using namespace juce;
    AudioProcessorValueTreeState::ParameterLayout layout;

    auto dbAttr = AudioParameterFloatAttributes().withLabel ("dB")
                    .withStringFromValueFunction ([] (float v, int) { return v <= minDb ? String ("-inf") : String (v, 1); });

    layout.add (std::make_unique<AudioParameterFloat> (ParameterID { "extGain", 1 }, "External Gain",
                                                       NormalisableRange<float> (minDb, 12.0f, 0.1f, 2.5f), 0.0f, dbAttr));
    layout.add (std::make_unique<AudioParameterFloat> (ParameterID { "inGain", 1 }, "Input Gain",
                                                       NormalisableRange<float> (minDb, 12.0f, 0.1f, 2.5f), 0.0f, dbAttr));
    layout.add (std::make_unique<AudioParameterBool> (ParameterID { "extOn", 1 }, "External On", true));
    layout.add (std::make_unique<AudioParameterFloat> (ParameterID { "bufferMs", 1 }, "Buffer",
                                                       NormalisableRange<float> (10.0f, 200.0f, 1.0f), 40.0f,
                                                       AudioParameterFloatAttributes().withLabel ("ms")));
    layout.add (std::make_unique<AudioParameterFloat> (ParameterID { "sendGain", 1 }, "Send Gain",
                                                       NormalisableRange<float> (minDb, 12.0f, 0.1f, 2.5f), 0.0f, dbAttr));
    return layout;
}

LoopbackMixerProcessor::LoopbackMixerProcessor()
    : AudioProcessor (BusesProperties()
                        .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                        .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "LoopbackMixer", createLayout())
{
    extGainParam  = apvts.getRawParameterValue ("extGain");
    inGainParam   = apvts.getRawParameterValue ("inGain");
    extOnParam    = apvts.getRawParameterValue ("extOn");
    bufferMsParam = apvts.getRawParameterValue ("bufferMs");
    sendGainParam = apvts.getRawParameterValue ("sendGain");

    apvts.state.setProperty ("deviceId", juce::String(), nullptr);
    apvts.state.setProperty ("sendDevice", juce::String(), nullptr);
}

LoopbackMixerProcessor::~LoopbackMixerProcessor()
{
    render.setTarget (false, {});
    capture.stop();
}

bool LoopbackMixerProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto out = layouts.getMainOutputChannelSet();
    if (out != juce::AudioChannelSet::mono() && out != juce::AudioChannelSet::stereo())
        return false;
    return layouts.getMainInputChannelSet() == out;
}

void LoopbackMixerProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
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

void LoopbackMixerProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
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
    sendGainSmoothed.setTargetValue (dbToGain (sendGainParam->load()));

    if (render.isAcceptingAudio() && inL != nullptr)
    {
        for (int i = 0; i < n; ++i)
        {
            const float g = sendGainSmoothed.getNextValue();
            sendL[(size_t) i] = inL[i] * g;
            sendR[(size_t) i] = inR[i] * g;
        }

        render.setTargetMs (bufferMsParam->load());
        render.ring().write (sendL.data(), sendR.data(), (size_t) n);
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

    if (numOut >= 2)
    {
        float* outL = buffer.getWritePointer (0);
        float* outR = buffer.getWritePointer (1);

        for (int i = 0; i < n; ++i)
        {
            const float gi = inGainSmoothed.getNextValue();
            const float ge = extGainSmoothed.getNextValue();
            outL[i] = outL[i] * gi + extL[(size_t) i] * ge;
            outR[i] = outR[i] * gi + extR[(size_t) i] * ge;
        }
    }
    else if (numOut == 1)
    {
        float* out = buffer.getWritePointer (0);

        for (int i = 0; i < n; ++i)
        {
            const float gi = inGainSmoothed.getNextValue();
            const float ge = extGainSmoothed.getNextValue();
            out[i] = out[i] * gi + 0.5f * (extL[(size_t) i] + extR[(size_t) i]) * ge;
        }
    }
}

void LoopbackMixerProcessor::setCaptureDeviceId (const juce::String& id)
{
    apvts.state.setProperty ("deviceId", id, nullptr);
    capture.setDevice (id.toWideCharPointer());
}

juce::String LoopbackMixerProcessor::getCaptureDeviceId() const
{
    return apvts.state.getProperty ("deviceId").toString();
}

void LoopbackMixerProcessor::setSendDevice (const juce::String& value)
{
    apvts.state.setProperty ("sendDevice", value, nullptr);
    applySendDevice();
}

juce::String LoopbackMixerProcessor::getSendDevice() const
{
    return apvts.state.getProperty ("sendDevice").toString();
}

void LoopbackMixerProcessor::applySendDevice()
{
    const auto value = getSendDevice();
    const bool enabled = value.isNotEmpty();
    const juce::String id = value == sendDefault ? juce::String() : value;
    render.setTarget (enabled, id.toWideCharPointer());
}

void LoopbackMixerProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    if (auto xml = state.createXml())
        copyXmlToBinary (*xml, destData);
}

void LoopbackMixerProcessor::setStateInformation (const void* data, int sizeInBytes)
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

juce::AudioProcessorEditor* LoopbackMixerProcessor::createEditor()
{
    return new LoopbackMixerEditor (*this);
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new LoopbackMixerProcessor();
}
