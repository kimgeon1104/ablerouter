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

    // --- Capture: external device -> mixed into the track.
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

    // --- Mix: TRACK + CAPTURE + TRK FROM -> this track's output.
    // The scaled capture part is kept in extL/extR so Send can leave it out (see below).
    float pTrack = 0.0f, pExt = 0.0f, pFrom = 0.0f, pOut = 0.0f;
    const bool stereo = numOut >= 2;
    float* outL = numOut > 0 ? buffer.getWritePointer (0) : nullptr;
    float* outR = stereo ? buffer.getWritePointer (1) : outL;

    for (int i = 0; outL != nullptr && i < n; ++i)
    {
        const auto k = (size_t) i;
        const float gi = inGainSmoothed.getNextValue();
        const float ge = extGainSmoothed.getNextValue();
        const float gf = trkFromGainSmoothed.getNextValue();

        float tl = outL[i] * gi, tr = stereo ? outR[i] * gi : tl;
        float el = extL[k] * ge, er = extR[k] * ge;
        float fl = trkL[k] * gf, fr = trkR[k] * gf;
        if (! stereo) { el = er = 0.5f * (el + er); fl = fr = 0.5f * (fl + fr); }

        outL[i] = tl + el + fl;
        if (stereo) outR[i] = tr + er + fr;
        extL[k] = el; extR[k] = er;

        pTrack = std::max (pTrack, std::max (std::abs (tl), std::abs (tr)));
        pExt   = std::max (pExt,   std::max (std::abs (el), std::abs (er)));
        pFrom  = std::max (pFrom,  std::max (std::abs (fl), std::abs (fr)));
        pOut   = std::max (pOut,   std::max (std::abs (outL[i]), std::abs (outR[i])));
    }

    updatePeak (meterTrack, pTrack);
    updatePeak (meterCapture, pExt);
    updatePeak (meterTrkFrom, pFrom);
    updatePeak (meterOut, pOut);

    // --- Send: the mixed output -> external output device.
    // "Send On" fades to silence but keeps the stream running, so toggling never glitches the device.
    // When Send and Capture use the same device, the captured part is left out of what we send:
    // otherwise it would be captured again, sent again, and build up endlessly.
    const bool sendOn = sendOnParam->load() >= 0.5f;
    sendGainSmoothed.setTargetValue (sendOn ? dbToGain (sendGainParam->load()) : 0.0f);
    const bool dropCapture = sendIsCaptureDevice.load (std::memory_order_relaxed);

    if (render.isAcceptingAudio() && outL != nullptr)
    {
        float peak = 0.0f;
        for (int i = 0; i < n; ++i)
        {
            const auto k = (size_t) i;
            const float g = sendGainSmoothed.getNextValue();
            sendL[k] = (outL[i] - (dropCapture ? extL[k] : 0.0f)) * g;
            sendR[k] = (outR[i] - (dropCapture ? extR[k] : 0.0f)) * g;
            peak = std::max (peak, std::max (std::abs (sendL[k]), std::abs (sendR[k])));
        }

        render.setTargetMs (bufferMsParam->load());
        render.ring().write (sendL.data(), sendR.data(), (size_t) n);
        updatePeak (meterSend, peak);
    }
    else
    {
        sendGainSmoothed.skip (n);
    }

    // --- Tracks TO: the mixed output -> other Ablerouter instances.
    // Always written (silence when off) so receivers stay in sync. Loops are refused by the bus.
    if (busSlot >= 0)
    {
        const bool toOn = trkToOnParam->load() >= 0.5f;
        trkToGainSmoothed.setTargetValue (toOn ? dbToGain (trkToGainParam->load()) : 0.0f);

        float peak = 0.0f;
        for (int i = 0; i < n; ++i)
        {
            const auto k = (size_t) i;
            const float g = trkToGainSmoothed.getNextValue();
            pubL[k] = outL != nullptr ? outL[i] * g : 0.0f;
            pubR[k] = outR != nullptr ? outR[i] * g : 0.0f;
            peak = std::max (peak, std::max (std::abs (pubL[k]), std::abs (pubR[k])));
        }

        TrackBus::instance().slot (busSlot).ring->write (pubL.data(), pubR.data(), (size_t) n);
        updatePeak (meterTrkTo, peak);
    }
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
    updateSameDevice();
}

bool AblerouterProcessor::sendUsesCaptureDevice() const
{
    const auto sendValue = getSendDevice();
    const auto cap = getCaptureDeviceId();
    if (sendValue.isEmpty() || cap == captureOff)
        return false;
    const auto sendId = sendValue == sendDefault ? juce::String() : sendValue;
    return sendId == cap;
}

void AblerouterProcessor::updateSameDevice()
{
    sendIsCaptureDevice = sendUsesCaptureDevice();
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
    updateSameDevice();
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

int AblerouterProcessor::getBlockedLinkCount() const
{
    int count = 0;
    for (const auto& p : getPeers())
        count += (p.blockedFromPeer ? 1 : 0) + (p.blockedToPeer ? 1 : 0);
    return count;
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
