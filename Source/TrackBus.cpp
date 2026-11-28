#include "TrackBus.h"

TrackBus& TrackBus::instance()
{
    static TrackBus bus;
    return bus;
}

int TrackBus::registerNode (uint64_t uid, const juce::String& name)
{
    std::lock_guard<std::mutex> g (lock);

    for (int i = 0; i < maxNodes; ++i)
    {
        auto& s = slots[(size_t) i];
        if (s.active.load())
            continue;

        if (s.ring == nullptr)
            s.ring = std::make_unique<FrameRing> (ringFrames);

        s.uid = uid;
        s.name = name;
        s.from.clear();
        s.to.clear();
        s.sourceMask[0] = 0;
        s.sourceMask[1] = 0;
        ++s.generation;
        s.active = true;

        recomputeLocked();
        return i;
    }

    return -1;
}

void TrackBus::unregisterNode (int index)
{
    if (! juce::isPositiveAndBelow (index, maxNodes))
        return;

    std::lock_guard<std::mutex> g (lock);
    auto& s = slots[(size_t) index];
    s.active = false;
    s.uid = 0;
    s.from.clear();
    s.to.clear();
    s.sourceMask[0] = 0;
    s.sourceMask[1] = 0;
    recomputeLocked();
}

void TrackBus::update (int index, uint64_t uid, const juce::String& name,
                       const std::set<uint64_t>& from, const std::set<uint64_t>& to)
{
    if (! juce::isPositiveAndBelow (index, maxNodes))
        return;

    std::lock_guard<std::mutex> g (lock);
    auto& s = slots[(size_t) index];
    s.uid = uid;
    s.name = name;
    s.from = from;
    s.to = to;
    recomputeLocked();
}

bool TrackBus::isUidUsedByOther (uint64_t uid, int exceptSlot) const
{
    std::lock_guard<std::mutex> g (lock);
    for (int i = 0; i < maxNodes; ++i)
        if (i != exceptSlot && slots[(size_t) i].active.load() && slots[(size_t) i].uid == uid)
            return true;
    return false;
}

bool TrackBus::edgeLocked (int s, int r) const
{
    if (s == r)
        return false;
    const auto& S = slots[(size_t) s];
    const auto& R = slots[(size_t) r];
    if (! S.active.load() || ! R.active.load())
        return false;
    return R.from.count (S.uid) > 0 || S.to.count (R.uid) > 0;
}

void TrackBus::recomputeLocked()
{
    for (int r = 0; r < maxNodes; ++r)
    {
        uint64_t m[2] = { 0, 0 };

        if (slots[(size_t) r].active.load())
            for (int s = 0; s < maxNodes; ++s)
                if (edgeLocked (s, r))
                    m[s / 64] |= (uint64_t) 1 << (s % 64);

        slots[(size_t) r].sourceMask[0].store (m[0], std::memory_order_release);
        slots[(size_t) r].sourceMask[1].store (m[1], std::memory_order_release);
    }

    ++version;
}

std::vector<TrackBus::PeerInfo> TrackBus::listPeers (int index) const
{
    std::vector<PeerInfo> out;
    if (! juce::isPositiveAndBelow (index, maxNodes))
        return out;

    std::lock_guard<std::mutex> g (lock);
    const auto& me = slots[(size_t) index];

    for (int i = 0; i < maxNodes; ++i)
    {
        const auto& p = slots[(size_t) i];
        if (i == index || ! p.active.load())
            continue;

        PeerInfo info;
        info.uid = p.uid;
        info.name = p.name;
        info.iReceive = me.from.count (p.uid) > 0;
        info.peerSendsToMe = p.to.count (me.uid) > 0;
        info.iSend = me.to.count (p.uid) > 0;
        info.peerReceivesFromMe = p.from.count (me.uid) > 0;
        out.push_back (info);
    }

    std::sort (out.begin(), out.end(), [] (const PeerInfo& a, const PeerInfo& b)
               { return a.name.compareNatural (b.name) < 0; });
    return out;
}

bool TrackBus::isInCycle (int index) const
{
    if (! juce::isPositiveAndBelow (index, maxNodes))
        return false;

    std::lock_guard<std::mutex> g (lock);

    // DFS from this node along outgoing edges; a cycle exists if we can get back to it.
    std::array<bool, maxNodes> seen {};
    std::vector<int> stack { index };

    while (! stack.empty())
    {
        const int s = stack.back();
        stack.pop_back();

        for (int r = 0; r < maxNodes; ++r)
        {
            if (! edgeLocked (s, r))
                continue;
            if (r == index)
                return true;
            if (! seen[(size_t) r])
            {
                seen[(size_t) r] = true;
                stack.push_back (r);
            }
        }
    }

    return false;
}
