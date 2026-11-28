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
    layout.add (std::make_unique<AudioParameterBool> (ParameterID { "trkFromOn", 1 }, "Tracks In On", true));
    layout.add (std::make_unique<AudioParameterFloat> (ParameterID { "trkFromGain", 1 }, "Tracks In Level",
                                                       NormalisableRange<float> (minDb, 12.0f, 0.1f, 2.5f), 0.0f, dbAttr));
    layout.add (std::make_unique<AudioParameterBool> (ParameterID { "trkToOn", 1 }, "Tracks Out On", true));
    layout.add (std::make_unique<AudioParameterFloat> (ParameterID { "trkToGain", 1 }, "Tracks Out Level",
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
    trkFromOnParam   = apvts.getRawParameterValue ("trkFromOn");
    trkFromGainParam = apvts.getRawParameterValue ("trkFromGain");
    trkToOnParam     = apvts.getRawParameterValue ("trkToOn");
    trkToGainParam   = apvts.getRawParameterValue ("trkToGain");

    apvts.state.setProperty ("deviceId", juce::String(), nullptr);
    apvts.state.setProperty ("sendDevice", juce::String(), nullptr);

    auto& bus = TrackBus::instance();
    do
        nodeUid = (uint64_t) juce::Random::getSystemRandom().nextInt64();
    while (nodeUid == 0 || bus.isUidUsedByOther (nodeUid, -1));

    busSlot = bus.registerNode (nodeUid, {});
    publishNode();
}

AblerouterProcessor::~AblerouterProcessor()
{
    TrackBus::instance().unregisterNode (busSlot);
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
    for (auto* v : { &extL, &extR, &sendL, &sendR, &trkL, &trkR, &pubL, &pubR })
        v->assign (size, 0.0f);

    for (auto* s : { &extGainSmoothed, &inGainSmoothed, &sendGainSmoothed, &trkFromGainSmoothed, &trkToGainSmoothed })
        s->reset (sampleRate, 0.02);
    extGainSmoothed.setCurrentAndTargetValue (dbToGain (extGainParam->load()));
    inGainSmoothed.setCurrentAndTargetValue (dbToGain (inGainParam->load()));
    sendGainSmoothed.setCurrentAndTargetValue (dbToGain (sendGainParam->load()));
    trkFromGainSmoothed.setCurrentAndTargetValue (dbToGain (trkFromGainParam->load()));
    trkToGainSmoothed.setCurrentAndTargetValue (dbToGain (trkToGainParam->load()));
    lastMask[0] = lastMask[1] = 0;   // forces every track source to resync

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
        for (auto* v : { &extL, &extR, &sendL, &sendR, &trkL, &trkR, &pubL, &pubR })
            v->resize ((size_t) n);
    }

    const float* inL = numIn > 0 ? buffer.getReadPointer (0) : nullptr;
    const float* inR = numIn > 1 ? buffer.getReadPointer (1) : inL;

    // --- Tracks TO: publish this track's input for other Ablerouter instances.
    // Always written (silence when off) so receivers stay in sync.
    if (busSlot >= 0)
    {
        const bool toOn = trkToOnParam->load() >= 0.5f;
        trkToGainSmoothed.setTargetValue (toOn ? dbToGain (trkToGainParam->load()) : 0.0f);

        float peak = 0.0f;
        for (int i = 0; i < n; ++i)
        {
            const float g = trkToGainSmoothed.getNextValue();
            pubL[(size_t) i] = inL != nullptr ? inL[i] * g : 0.0f;
            pubR[(size_t) i] = inR != nullptr ? inR[i] * g : 0.0f;
            peak = std::max (peak, std::max (std::abs (pubL[(size_t) i]), std::abs (pubR[(size_t) i])));
        }

        TrackBus::instance().slot (busSlot).ring->write (pubL.data(), pubR.data(), (size_t) n);
        updatePeak (meterTrkTo, peak);
    }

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

    // --- Tracks FROM: other Ablerouter instances -> mixed into this track.
    receiveTracks (n);

    const bool extOn = extOnParam->load() >= 0.5f;
    extGainSmoothed.setTargetValue (extOn ? dbToGain (extGainParam->load()) : 0.0f);
    inGainSmoothed.setTargetValue (dbToGain (inGainParam->load()));
    const bool fromOn = trkFromOnParam->load() >= 0.5f;
    trkFromGainSmoothed.setTargetValue (fromOn ? dbToGain (trkFromGainParam->load()) : 0.0f);

    float pTrack = 0.0f, pExt = 0.0f, pFrom = 0.0f, pOut = 0.0f;

    if (numOut >= 2)
    {
        float* outL = buffer.getWritePointer (0);
        float* outR = buffer.getWritePointer (1);

        for (int i = 0; i < n; ++i)
        {
            const auto k = (size_t) i;
            const float gi = inGainSmoothed.getNextValue();
            const float ge = extGainSmoothed.getNextValue();
            const float gf = trkFromGainSmoothed.getNextValue();
            const float tl = outL[i] * gi, tr = outR[i] * gi;
            const float el = extL[k] * ge, er = extR[k] * ge;
            const float fl = trkL[k] * gf, fr = trkR[k] * gf;
            outL[i] = tl + el + fl;
            outR[i] = tr + er + fr;
            pTrack = std::max (pTrack, std::max (std::abs (tl), std::abs (tr)));
            pExt   = std::max (pExt,   std::max (std::abs (el), std::abs (er)));
            pFrom  = std::max (pFrom,  std::max (std::abs (fl), std::abs (fr)));
            pOut   = std::max (pOut,   std::max (std::abs (outL[i]), std::abs (outR[i])));
        }
    }
    else if (numOut == 1)
    {
        float* out = buffer.getWritePointer (0);

        for (int i = 0; i < n; ++i)
        {
            const auto k = (size_t) i;
            const float gi = inGainSmoothed.getNextValue();
            const float ge = extGainSmoothed.getNextValue();
            const float gf = trkFromGainSmoothed.getNextValue();
            const float t = out[i] * gi;
            const float e = 0.5f * (extL[k] + extR[k]) * ge;
            const float f = 0.5f * (trkL[k] + trkR[k]) * gf;
            out[i] = t + e + f;
            pTrack = std::max (pTrack, std::abs (t));
            pExt   = std::max (pExt, std::abs (e));
            pFrom  = std::max (pFrom, std::abs (f));
            pOut   = std::max (pOut, std::abs (out[i]));
        }
    }

    updatePeak (meterTrack, pTrack);
    updatePeak (meterCapture, pExt);
    updatePeak (meterTrkFrom, pFrom);
    updatePeak (meterOut, pOut);
}

void AblerouterProcessor::receiveTracks (int n)
{
    std::fill (trkL.begin(), trkL.begin() + n, 0.0f);
    std::fill (trkR.begin(), trkR.begin() + n, 0.0f);

    if (busSlot < 0)
        return;

    auto& bus = TrackBus::instance();
    auto& me = bus.slot (busSlot);
    const uint64_t mask[2] = { me.sourceMask[0].load (std::memory_order_acquire),
                               me.sourceMask[1].load (std::memory_order_acquire) };
    int sources = 0;

    // Same audio clock for every track, so no resampling: read each source with a fixed lag of
    // two blocks. Live may run the source track before or after this one in a cycle, so one block
    // of lag can be either side of zero; two blocks always has a full block available.
    const int64_t lag = 2 * (int64_t) n;

    for (int s = 0; s < TrackBus::maxNodes; ++s)
    {
        const uint64_t bit = (uint64_t) 1 << (s % 64);
        if ((mask[s / 64] & bit) == 0)
            continue;

        auto& src = bus.slot (s);
        if (! src.active.load (std::memory_order_acquire) || src.ring == nullptr)
            continue;

        ++sources;
        const auto& ring = *src.ring;
        const int64_t w = (int64_t) ring.getWritten();
        const uint32_t gen = src.generation.load (std::memory_order_acquire);
        auto& pos = srcReadPos[(size_t) s];

        const bool newlyRouted = (lastMask[s / 64] & bit) == 0;
        if (newlyRouted || gen != srcGeneration[(size_t) s])
        {
            srcGeneration[(size_t) s] = gen;
            pos = w - lag;
        }

        int64_t avail = w - pos;

        // Source stalled then resumed (track deactivated, etc.) or we fell behind: resync.
        if (avail > 4 * (int64_t) n || avail > (int64_t) ring.capacity() / 2)
        {
            pos = w - lag;
            avail = lag;
        }

        // Source not running (track off / frozen): stay silent, don't advance.
        if (avail < n || pos < 0)
            continue;

        for (int i = 0; i < n; ++i)
        {
            const auto idx = (uint64_t) (pos + i);
            trkL[(size_t) i] += ring.l (idx);
            trkR[(size_t) i] += ring.r (idx);
        }

        pos += n;
    }

    lastMask[0] = mask[0];
    lastMask[1] = mask[1];
    trkSources = sources;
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
    {
        std::lock_guard<std::mutex> g (nodeLock);
        state.setProperty ("nodeUid", juce::String::toHexString ((juce::int64) nodeUid), nullptr);
        state.setProperty ("nodeName", customName, nullptr);
        state.setProperty ("trkFrom", formatUids (fromSet), nullptr);
        state.setProperty ("trkTo", formatUids (toSet), nullptr);
    }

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

            {
                std::lock_guard<std::mutex> g (nodeLock);
                const auto savedUid = (uint64_t) apvts.state.getProperty ("nodeUid").toString().getHexValue64();

                // Keep the saved identity so other tracks' routings still point here - unless another live
                // instance already has it (this one is a copy/paste duplicate), then keep our fresh uid.
                if (savedUid != 0 && ! TrackBus::instance().isUidUsedByOther (savedUid, busSlot))
                    nodeUid = savedUid;

                customName = apvts.state.getProperty ("nodeName").toString();
                fromSet = parseUids (apvts.state.getProperty ("trkFrom").toString());
                toSet = parseUids (apvts.state.getProperty ("trkTo").toString());
                fromSet.erase (nodeUid);
                toSet.erase (nodeUid);
            }

            publishNode();
        }
    }
}

void AblerouterProcessor::updateTrackProperties (const TrackProperties& properties)
{
    {
        std::lock_guard<std::mutex> g (nodeLock);
        trackName = properties.name;
    }
    publishNode();
}

juce::String AblerouterProcessor::getNodeName() const
{
    std::lock_guard<std::mutex> g (nodeLock);
    if (customName.isNotEmpty()) return customName;
    if (trackName.isNotEmpty())  return trackName;
    return "Ablerouter " + juce::String (busSlot + 1);
}

juce::String AblerouterProcessor::getCustomName() const
{
    std::lock_guard<std::mutex> g (nodeLock);
    return customName;
}

void AblerouterProcessor::setCustomName (const juce::String& name)
{
    {
        std::lock_guard<std::mutex> g (nodeLock);
        customName = name.trim();
    }
    publishNode();
}

void AblerouterProcessor::publishNode()
{
    if (busSlot < 0)
        return;

    const auto name = getNodeName();
    std::lock_guard<std::mutex> g (nodeLock);
    TrackBus::instance().update (busSlot, nodeUid, name, fromSet, toSet);
}

std::vector<TrackBus::PeerInfo> AblerouterProcessor::getPeers() const
{
    return TrackBus::instance().listPeers (busSlot);
}

void AblerouterProcessor::setReceiveFrom (uint64_t peerUid, bool shouldReceive)
{
    {
        std::lock_guard<std::mutex> g (nodeLock);
        if (shouldReceive) fromSet.insert (peerUid); else fromSet.erase (peerUid);
    }
    publishNode();
}

void AblerouterProcessor::setSendTo (uint64_t peerUid, bool shouldSend)
{
    {
        std::lock_guard<std::mutex> g (nodeLock);
        if (shouldSend) toSet.insert (peerUid); else toSet.erase (peerUid);
    }
    publishNode();
}

bool AblerouterProcessor::isInFeedbackLoop() const
{
    return TrackBus::instance().isInCycle (busSlot);
}

std::set<uint64_t> AblerouterProcessor::parseUids (const juce::String& text)
{
    std::set<uint64_t> out;
    for (const auto& token : juce::StringArray::fromTokens (text, ",", {}))
        if (const auto v = (uint64_t) token.trim().getHexValue64(); v != 0)
            out.insert (v);
    return out;
}

juce::String AblerouterProcessor::formatUids (const std::set<uint64_t>& uids)
{
    juce::StringArray parts;
    for (auto v : uids)
        parts.add (juce::String::toHexString ((juce::int64) v));
    return parts.joinIntoString (",");
}

juce::AudioProcessorEditor* AblerouterProcessor::createEditor()
{
    return new AblerouterEditor (*this);
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new AblerouterProcessor();
}
