#pragma once

#include <juce_core/juce_core.h>
#include "AudioCommon.h"

#include <array>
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
// An edge S -> R exists if R lists S in its FROM set, or S lists R in its TO set.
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
    };

    static TrackBus& instance();

    // Message thread (or any non-audio thread).
    int registerNode (uint64_t uid, const juce::String& name);   // returns slot, -1 if full
    void unregisterNode (int slot);
    void update (int slot, uint64_t uid, const juce::String& name,
                 const std::set<uint64_t>& from, const std::set<uint64_t>& to);
    bool isUidUsedByOther (uint64_t uid, int exceptSlot) const;
    std::vector<PeerInfo> listPeers (int slot) const;
    bool isInCycle (int slot) const;                    // feedback loop through this node?
    uint32_t getVersion() const noexcept                { return version.load(); }

    // Audio thread.
    Slot& slot (int i) noexcept                         { return slots[(size_t) i]; }

private:
    TrackBus() = default;
    void recomputeLocked();
    bool edgeLocked (int s, int r) const;

    std::array<Slot, maxNodes> slots;
    mutable std::mutex lock;
    std::atomic<uint32_t> version { 0 };
};
