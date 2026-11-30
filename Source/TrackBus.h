#pragma once

#include <juce_core/juce_core.h>
#include "AudioCommon.h"

#include <array>
#include <map>
#include <memory>
#include <mutex>
#include <set>

// In-process routing between Ablerouter instances (one per Live track).
//
// Live loads every instance into the same process, so they share this singleton. Each instance
// owns a slot: it publishes its track input into the slot's ring every block, and reads the rings of
// the slots routed to it. Slots and rings are never freed while the plugin is loaded, so audio threads
// can read any slot without locks; routing is published to them as a 128-bit source mask per slot.
//
// An edge S -> R is asked for if R lists S in its FROM set, or S lists R in its TO set.
// Every instance sends its mixed output (which includes what it receives), so a loop would feed
// sound back endlessly: an asked-for edge that would close a loop is refused and reported as blocked.
class TrackBus
{
public:
    static constexpr int maxNodes = 128;
    static constexpr size_t ringFrames = (size_t) 1 << 15;

    struct Slot
    {
        std::atomic<bool> active { false };
        std::atomic<uint32_t> generation { 0 };       // bumped whenever the slot is (re)assigned
        std::atomic<uint64_t> sourceMask[2] { { 0 }, { 0 } };
        std::unique_ptr<FrameRing> ring;              // allocated on first use, never freed

        // Message-thread data, guarded by the bus mutex.
        uint64_t uid = 0;
        juce::String name;
        std::set<uint64_t> from, to;
    };

    struct PeerInfo
    {
        uint64_t uid = 0;
        juce::String name;
        bool iReceive = false;          // my FROM set has it
        bool peerSendsToMe = false;     // its TO set has me
        bool iSend = false;             // my TO set has it
        bool peerReceivesFromMe = false;// its FROM set has me
        bool blockedFromPeer = false;   // peer -> me was asked for but refused (would form a loop)
        bool blockedToPeer = false;     // me -> peer was asked for but refused (would form a loop)
    };

    static TrackBus& instance();

    // Message thread (or any non-audio thread).
    int registerNode (uint64_t uid, const juce::String& name);   // returns slot, -1 if full
    void unregisterNode (int slot);
    void update (int slot, uint64_t uid, const juce::String& name,
                 const std::set<uint64_t>& from, const std::set<uint64_t>& to);
    bool isUidUsedByOther (uint64_t uid, int exceptSlot) const;
    std::vector<PeerInfo> listPeers (int slot) const;
    uint32_t getVersion() const noexcept                { return version.load(); }

    // Audio thread.
    Slot& slot (int i) noexcept                         { return slots[(size_t) i]; }

private:
    TrackBus() = default;
    using Mask = std::array<uint64_t, 2>;

    void recomputeLocked();
    bool askedLocked (int s, int r) const;
    bool reachesLocked (int from, int to) const;         // along accepted edges

    std::array<Slot, maxNodes> slots;
    std::array<Mask, maxNodes> accepted {};              // accepted[s] = receivers of s
    std::array<Mask, maxNodes> blocked {};               // blocked[s]  = refused receivers of s

    // When each asked-for link (source uid, receiver uid) was first seen: older links are accepted
    // first, so a new link that would close a loop is the one refused, never an existing one.
    std::map<std::pair<uint64_t, uint64_t>, uint64_t> linkAge;
    uint64_t nextLinkAge = 0;
    mutable std::mutex lock;
    std::atomic<uint32_t> version { 0 };
};
