// TouchSurface.h - what a hand can touch: the live physics parts first, the fixed capsules where none stands (declarations)
#pragma once

#include <cstdint>

#include "TouchReaders.h"

namespace CapsuleDescriptor { struct FamilyDesc; }

namespace TouchSurface {
    struct Piece {
        int   slot, child;
        float a[3], b[3], r;
        bool  live;
    };

    struct Near {
        int         n = 0;
        float     (*gap)(const void* a_ctx, int a_i, const float a_a[3], const float a_b[3]) = nullptr;
        const void* ctx = nullptr;
        float       reachU = 0.f;
    };
    struct Set {
        static constexpr int kMax = 224;
        Piece         p[kMax];
        int           n = 0;
        int           from[12]{}, cnt[12]{};
        int           genFrom = 0, genCnt = 0;
        int           tailFrom = 0, tailCnt = 0;
        std::uint32_t live = 0;
        std::uint32_t stands = 0;
        std::uint8_t  breastUp[2]{}, buttUp[2]{};
        bool          shaftUp = false;
    };
    inline constexpr std::uint32_t kLiveEyesBit = 1u << 7;

    void Collect(RE::Actor* a_actor, const CapsuleDescriptor::FamilyDesc* a_nf, const Near& a_near, Set& o);

    bool ReadAddressU(RE::Actor* a_actor, const CapsuleDescriptor::FamilyDesc* a_nf, int a_slot, bool a_left, int a_child, const Near* a_near, float a_a[3], float a_b[3], float* a_r);
    std::uint32_t LiveParts(RE::Actor* a_actor);
    bool LiveOn();

    bool AddressOf(const CapsuleDescriptor::FamilyDesc* a_nf, int a_role, int& a_slot, int& a_child);
}
