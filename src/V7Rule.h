// V7Rule.h - rules and helpers without a Havok body of their own
#pragma once

#include <cmath>
#include <cstdint>

namespace V7Rule {

    constexpr std::uint32_t kPartArmsB   = 16;
    constexpr std::uint32_t kPartTorsoB  = 17;

    constexpr std::uint32_t kPartLegsB   = 1;
    constexpr std::uint32_t kPartLegs    = 12;
    constexpr std::uint32_t kPartTorso   = 21;
    constexpr std::uint32_t kPartWeapon  = 27;
    constexpr std::uint32_t kPartWeaponB = 31;
    constexpr std::uint32_t kLayer56     = 56;

    constexpr std::uint32_t kOwnPartsV7  = (1u << kPartArmsB) | (1u << kPartTorsoB) | (1u << kPartWeaponB) | (1u << kPartLegsB);

    constexpr std::uint32_t kHugTorso    = 1u << 2;
    constexpr std::uint32_t kHugLegs     = 1u << 5;
    constexpr std::uint32_t kHugHips     = 1u << 8;
    constexpr std::uint32_t kHugThighs   = 1u << 9;
    constexpr std::uint32_t kHugCalves   = 1u << 10;
    constexpr std::uint32_t kHugWaist    = 1u << 11;
    constexpr std::uint32_t kHugButt     = 1u << 12;
    constexpr std::uint32_t kHugKnown    = 0x1F7Fu;
    constexpr std::uint32_t HugBitOfRegion(int a_region) { return (a_region >= 0 && a_region <= 6) ? (1u << a_region) : 0u; }

    constexpr bool HugCoversCore(std::uint32_t a_mask, int a_region, int a_slot) {
        if (a_mask & HugBitOfRegion(a_region)) return true;
        if (a_region != 2) return false;
        return (a_slot == 11) ? (a_mask & kHugButt) != 0u : (a_mask & kHugWaist) != 0u;
    }

    constexpr bool HugCoversLimb(std::uint32_t a_mask, int a_region, int a_slot) {
        if (a_mask & HugBitOfRegion(a_region)) return true;
        if (a_region != 5) return false;
        return (a_slot == 8) ? (a_mask & kHugThighs) != 0u : (a_slot == 9) ? (a_mask & kHugCalves) != 0u : false;
    }

    constexpr std::uint32_t kPreStepRefused = 0, kPreStepStored = 1, kPreStepLive = 2;

    constexpr std::uint32_t kHipPelvis = 1, kHipWaistPair = 2, kHipButt = 4, kHipWaistFront = 8, kHipThighTop = 16, kHipThigh2 = 32;
    constexpr std::uint32_t kHipCore   = 0x0Fu;
    constexpr std::uint32_t kHipLimb   = 0x30u;
    constexpr std::uint32_t kHipBuilt  = 0x3Fu;
    constexpr std::uint32_t HipClass(int a_slot, int a_owner, bool a_growShare, char a_side, int a_hipRank) {
        if (a_slot == 11) return a_owner == 0 ? kHipPelvis : a_owner == 2 ? kHipButt : 0u;
        if (a_slot == 4 && a_owner == 0) return (a_growShare && (a_side == 'R' || a_side == 'L')) ? kHipWaistPair : kHipWaistFront;
        if (a_slot == 8 && a_owner == 0) return a_hipRank == 0 ? kHipThighTop : a_hipRank == 1 ? kHipThigh2 : 0u;
        return 0u;
    }

    constexpr std::uint32_t HipPart(bool a_thigh, bool a_tagged) { return a_thigh ? (a_tagged ? kPartLegsB : kPartLegs) : (a_tagged ? kPartTorsoB : kPartTorso); }

    constexpr int SplitKind(std::uint32_t a_m, int a_n) {
        if (a_n < 1 || a_n > 32) return 0;
        const std::uint32_t all = a_n >= 32 ? ~0u : ((1u << a_n) - 1u);
        const std::uint32_t m   = a_m & all;
        return m == 0u ? 0 : m == all ? 1 : 2;
    }

    inline int TakeList(std::uint32_t a_take, int a_n, int* a_out) {
        int m = 0;
        for (int i = 0; i < a_n && i < 32; ++i)
            if ((a_take >> i) & 1u) a_out[m++] = i;
        return m;
    }

    constexpr std::uint32_t Word56(std::uint32_t a_part, std::uint32_t a_group) { return kLayer56 | ((a_part & 0x1Fu) << 8) | ((a_group & 0xFFFFu) << 16); }
    constexpr std::uint32_t PartOfWord(std::uint32_t w) { return (w >> 8) & 0x1Fu; }
    constexpr std::uint32_t LayerOfWord(std::uint32_t w) { return w & 0x7Fu; }

    constexpr std::uint32_t LimbPart(std::uint32_t a_rowPart, int a_row, int a_slot, bool a_tagged) {
        return (a_tagged && a_row == 0 && (a_slot == 0 || a_slot == 1)) ? kPartArmsB : a_rowPart;
    }

    enum LabelClass : int {
        kLcNone = 0, kLcCore, kLcLegSet, kLcBreast, kLcNeck, kLcHead, kLcLegs, kLcArm  , kLcUpperArm, kLcPlayerHand,
        kLcPlayerBox, kLcPlayerWeapon, kLcHeldObject, kLcMirror, kLcWcArms, kLcWcLegs, kLcWcFeet, kLcFloor,
    };
    enum Role : std::uint32_t {
        kRoleNone = 0, kRoleHead = 1, kRoleNeck = 2, kRoleUpperBody = 3, kRoleTorso = 4, kRoleUpperArm = 5, kRoleForearm = 6, kRoleHand = 7,
        kRoleThigh = 8, kRoleCalf = 9, kRoleFoot = 10, kRoleWeaponLong = 11, kRoleWeaponHook = 12, kRolePlayer = 13, kRoleFloor = 14,
    };
    constexpr std::uint32_t kTagA = 1, kTagB = 2;
    constexpr std::uint32_t TagValue(std::uint32_t a_tag, std::uint32_t a_role, bool a_left) { return (a_tag & 3u) | ((a_role & 0xFFu) << 8) | (a_left ? (1u << 16) : 0u); }

    constexpr std::uint32_t StandInTag(int a_class, std::uint32_t a_word) {
        const std::uint32_t part = PartOfWord(a_word);
        switch (a_class) {
        case kLcCore:         return part == kPartTorsoB ? TagValue(kTagB, kRoleTorso, false)
                                                     : TagValue(kTagA, part == 19u ? kRoleHead : part == 22u ? kRoleNeck : part == 20u ? kRoleUpperBody : kRoleTorso, false);
        case kLcLegSet:       return TagValue(kTagA, kRoleNone, false);
        case kLcBreast:       return TagValue(kTagA, kRoleUpperBody, false);
        case kLcNeck:         return TagValue(kTagA, kRoleNeck, false);
        case kLcHead:         return TagValue(kTagA, kRoleHead, false);
        case kLcLegs:         return TagValue(kTagA, kRoleNone, false);
        case kLcArm:          return TagValue(kTagB, kRoleForearm, false);
        case kLcUpperArm:     return TagValue(kTagA, kRoleUpperArm, false);
        case kLcPlayerHand:
        case kLcPlayerBox:
        case kLcPlayerWeapon:
        case kLcHeldObject:   return TagValue(kTagA, kRolePlayer, false);
        case kLcMirror:       return TagValue(kTagA, kRoleNone, false);
        case kLcWcArms:       return part == kPartArmsB ? TagValue(kTagB, kRoleForearm, false) : TagValue(kTagA, kRoleUpperArm, false);
        case kLcWcLegs:       return part == kPartLegsB ? TagValue(kTagB, kRoleThigh, false) : TagValue(kTagA, kRoleNone, false);
        case kLcWcFeet:       return TagValue(kTagA, kRoleFoot, false);
        case kLcFloor:        return TagValue(kTagA, kRoleFloor, false);
        default:              return 0u;
        }
    }

    inline std::uint64_t HookMask(int a_n, const float (*a_a)[3], const float (*a_b)[3], const float* a_r, const float a_P[3], float a_frac) {
        if (a_n < 2 || a_n > 64 || !(a_frac > 0.f)) return 0;
        float farD[64], midD[64];
        float L = 0.f;
        for (int i = 0; i < a_n; ++i) {
            float da = 0.f, db = 0.f, dm = 0.f;
            for (int k = 0; k < 3; ++k) {
                const float x = a_a[i][k] - a_P[k], y = a_b[i][k] - a_P[k], c = 0.5f * (a_a[i][k] + a_b[i][k]) - a_P[k];
                da += x * x;
                db += y * y;
                dm += c * c;
            }
            const float r = a_r[i];
            if (!std::isfinite(da) || !std::isfinite(db) || !std::isfinite(dm) || !std::isfinite(r) || r < 0.f) return 0;
            da     = std::sqrt(da);
            db     = std::sqrt(db);
            farD[i] = (da > db ? da : db) + r;
            midD[i] = std::sqrt(dm);
            if (farD[i] > L) L = farD[i];
        }
        if (!(L > 0.f)) return 0;
        const float   zone = a_frac * L;
        std::uint64_t m    = 0;
        for (int i = 0; i < a_n; ++i)
            if (farD[i] <= zone) m |= 1ull << i;
        int wide = 0;
        for (int i = 1; i < a_n; ++i)
            if (a_r[i] > a_r[wide]) wide = i;
        if (midD[wide] <= zone) m |= 1ull << wide;
        const std::uint64_t all = (a_n >= 64) ? ~0ull : ((1ull << a_n) - 1ull);
        if (m == 0 || m == all) return 0;
        return m;
    }

}
