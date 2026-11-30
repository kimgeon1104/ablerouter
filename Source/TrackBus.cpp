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

bool TrackBus::askedLocked (int s, int r) const
{
    if (s == r)
        return false;
    const auto& S = slots[(size_t) s];
    const auto& R = slots[(size_t) r];
    if (! S.active.load() || ! R.active.load())
        return false;
    return R.from.count (S.uid) > 0 || S.to.count (R.uid) > 0;
}

namespace
{
    bool hasBit (const std::array<uint64_t, 2>& m, int i)   { return (m[(size_t) (i / 64)] >> (i % 64)) & 1u; }
    void setBit (std::array<uint64_t, 2>& m, int i)         { m[(size_t) (i / 64)] |= (uint64_t) 1 << (i % 64); }
}

bool TrackBus::reachesLocked (int from, int to) const
{
    if (from == to)
        return true;

    std::array<bool, maxNodes> seen {};
    std::vector<int> stack { from };
    seen[(size_t) from] = true;

    while (! stack.empty())
    {
        const int s = stack.back();
        stack.pop_back();

        for (int r = 0; r < maxNodes; ++r)
        {
            if (! hasBit (accepted[(size_t) s], r) || seen[(size_t) r])
                continue;
            if (r == to)
                return true;
            seen[(size_t) r] = true;
            stack.push_back (r);
        }
    }

    return false;
}

void TrackBus::recomputeLocked()
{
    accepted = {};
    blocked = {};

    // Gather asked-for edges with their age (first time seen); forget links nobody asks for any more.
    struct Edge { uint64_t age; int s, r; };
    std::vector<Edge> edges;
    std::map<std::pair<uint64_t, uint64_t>, uint64_t> stillAsked;

    for (int s = 0; s < maxNodes; ++s)
        for (int r = 0; r < maxNodes; ++r)
            if (askedLocked (s, r))
            {
                const auto key = std::make_pair (slots[(size_t) s].uid, slots[(size_t) r].uid);
                auto it = linkAge.find (key);
                const uint64_t age = it != linkAge.end() ? it->second : nextLinkAge++;
                stillAsked[key] = age;
                edges.push_back ({ age, s, r });
            }

    linkAge = std::move (stillAsked);
    std::sort (edges.begin(), edges.end(), [] (const Edge& a, const Edge& b) { return a.age < b.age; });

    // Accept oldest first; refuse any edge that would close a loop (r already reaches s).
    for (const auto& e : edges)
    {
        if (reachesLocked (e.r, e.s))
            setBit (blocked[(size_t) e.s], e.r);
        else
            setBit (accepted[(size_t) e.s], e.r);
    }

    for (int r = 0; r < maxNodes; ++r)
    {
        Mask m {};
        for (int s = 0; s < maxNodes; ++s)
            if (hasBit (accepted[(size_t) s], r))
                setBit (m, s);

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
        info.blockedFromPeer = hasBit (blocked[(size_t) i], index);
        info.blockedToPeer = hasBit (blocked[(size_t) index], i);
        out.push_back (info);
    }

    std::sort (out.begin(), out.end(), [] (const PeerInfo& a, const PeerInfo& b)
               { return a.name.compareNatural (b.name) < 0; });
    return out;
}
