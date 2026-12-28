// EpochRule.h - rules and helpers without a Havok body of their own
#pragma once

#include <cstdint>

namespace EpochRule {
    constexpr std::uint32_t kPlayerId    = 0x14;
    constexpr std::uint64_t kPlayerEpoch = 1;

    struct Keeper {
        const void*   root{ nullptr };
        const void*   rag{ nullptr };
        const void*   lastRoot{ nullptr };
        std::uint64_t epoch{ 0 };
    };

    enum SeeWhy : int { kSeeSame = 0, kSeeFirst = 1, kSeeNew3D = 2, kSeeReused3D = 3, kSeeNewRagdoll = 4 };
    struct SeeOut {
        std::uint64_t epoch{ 0 };
        SeeWhy        why{ kSeeSame };
        bool          adopt{ false };
        const void*   released{ nullptr };
    };

    inline SeeOut See(Keeper& k, const void* a_root, const void* a_rag, std::uint64_t& a_next) {
        SeeOut o{};
        if (!a_root) {
            o.epoch = k.epoch;
            return o;
        }
        if (k.root != a_root) {
            o.why      = k.epoch == 0 ? kSeeFirst : (a_root == k.lastRoot ? kSeeReused3D : kSeeNew3D);
            o.released = k.root;
            if (k.root) k.lastRoot = k.root;
            k.root  = a_root;
            k.rag   = a_rag;
            k.epoch = ++a_next;
            o.adopt = true;
            o.epoch = k.epoch;
            return o;
        }
        if (a_rag && k.rag && a_rag != k.rag) {
            k.rag   = a_rag;
            k.epoch = ++a_next;
            o.why   = kSeeNewRagdoll;
            o.epoch = k.epoch;
            return o;
        }
        if (a_rag && !k.rag) k.rag = a_rag;
        o.epoch = k.epoch;
        return o;
    }

    inline bool Drop(Keeper& k, const void* a_current) {
        if (!k.root || k.root == a_current) return false;
        k.lastRoot = k.root;
        k.root     = nullptr;
        k.rag      = nullptr;
        return true;
    }

    inline std::uint64_t Peek(const Keeper& k, const void* a_root) { return (a_root && k.root == a_root) ? k.epoch : 0; }

    enum Verdict : int { kSame = 0, kChanged = 1, kCaught = 2 };
    constexpr Verdict Judge(bool a_addrSame, std::uint64_t a_was, std::uint64_t a_now) {
        return !a_addrSame ? kChanged : (a_was == a_now ? kSame : kCaught);
    }
    constexpr bool Same(bool a_addrSame, std::uint64_t a_was, std::uint64_t a_now) { return Judge(a_addrSame, a_was, a_now) == kSame; }

    constexpr bool CaughtNote(bool a_addrSame, std::uint64_t a_was, std::uint64_t a_now) {
        return a_was != 0 && Judge(a_addrSame, a_was, a_now) == kCaught;
    }
}

#ifndef EPOCH_RULE_NO_GAME

namespace PpbEpoch {

    std::uint64_t Of(std::uint32_t a_id, const void* a_root3D, const void* a_ragdoll, const char* a_who);

    std::uint64_t Peek(std::uint32_t a_id, const void* a_root3D);

    void Caught(const char* a_test, std::uint32_t a_id, const void* a_addr, std::uint64_t a_was, std::uint64_t a_now);
    void Sweep();
    void ClearOnLoad();
}
#endif
