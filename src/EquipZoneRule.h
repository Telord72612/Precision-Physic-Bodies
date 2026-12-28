// EquipZoneRule.h - rules and helpers without a Havok body of their own
#pragma once

#include <cstdint>

namespace EquipZoneRule {

    constexpr int kVaginal  = 1 << 0;
    constexpr int kAnal     = 1 << 1;
    constexpr int kMouth    = 1 << 2;
    constexpr int kWrist    = 1 << 3;
    constexpr int kAnkle    = 1 << 4;
    constexpr int kNeck     = 1 << 5;
    constexpr int kHead     = 1 << 6;
    constexpr int kEyes     = 1 << 7;
    constexpr int kChest    = 1 << 8;
    constexpr int kNipple   = 1 << 9;
    constexpr int kWaist    = 1 << 10;
    constexpr int kHands    = 1 << 11;
    constexpr int kFinger   = 1 << 12;
    constexpr int kFeet     = 1 << 13;
    constexpr int kTorso    = 1 << 14;
    constexpr int kShoulder = 1 << 15;
    constexpr int kOpenings = kVaginal | kAnal;

    enum Slot : int { kHand = 0, kForearm = 1, kUpperArm = 2, kHeadSlot = 3, kSpine0 = 4, kSpine1 = 5, kSpine2 = 6, kNeckSlot = 7,
                      kThigh = 8, kCalf = 9, kFoot = 10, kCom = 11 };

    constexpr int ExtraZone(int a_slot)
    {
        switch (a_slot) {
        case kUpperArm: return kShoulder;
        case kHeadSlot: return kShoulder;
        case kNeckSlot: return kEyes | kShoulder | kTorso;
        case kSpine2:   return kShoulder | kWaist;
        case kThigh:    return kTorso;
        case kCom:      return kChest | kTorso;
        default:        return 0;
        }
    }

    constexpr int GenericReading(int a_mask, std::uint32_t a_slots, bool a_plugName)
    {
        if (a_plugName) return a_mask;
        int m = a_mask;
        if (a_slots & (1u << (57 - 30))) { m &= ~kVaginal; m |= kShoulder; }
        if (a_slots & (1u << (48 - 30))) { m &= ~kAnal;    m |= kTorso | kWaist; }
        return m;
    }

    inline bool NameSaysPlug(const char* a_name)
    {
        if (!a_name) return false;
        const auto lower = [](char c) -> char { return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c; };
        const auto has = [&](const char* w) -> bool {
            for (const char* p = a_name; *p; ++p) {
                const char* q = p;
                const char* k = w;
                while (*k && *q && lower(*q) == *k) { ++q; ++k; }
                if (!*k) return true;
            }
            return false;
        };
        return has("plug") || has("pierc");
    }

    constexpr const char* PartWord(int a_slot)
    {
        switch (a_slot) {
        case kHand:     return "hand";
        case kForearm:  return "forearm";
        case kUpperArm: return "upper arm";
        case kHeadSlot: return "head";
        case kSpine0:   return "waist";
        case kSpine1:   return "belly";
        case kSpine2:   return "chest";
        case kNeckSlot: return "neck";
        case kThigh:    return "thigh";
        case kCalf:     return "calf";
        case kFoot:     return "foot";
        case kCom:      return "hips";
        default:        return "body";
        }
    }

    constexpr int RemovalPrimary(int a_slot)
    {
        switch (a_slot) {
        case kHand:     return kHands | kFinger;
        case kForearm:  return kWrist;
        case kUpperArm: return kShoulder;
        case kHeadSlot: return kHead | kEyes | kMouth;
        case kNeckSlot: return kNeck;
        case kSpine2:   return kChest | kTorso | kNipple | kShoulder;
        case kSpine1:
        case kSpine0:   return kWaist | kChest | kTorso;
        case kCom:      return kWaist;
        case kThigh:    return kAnkle | kFeet;
        case kCalf:     return kAnkle | kFeet;
        case kFoot:     return kFeet | kAnkle;
        default:        return 0;
        }
    }
    constexpr int RemovalAdjacent(int a_slot)
    {
        switch (a_slot) {
        case kHand:     return kWrist;
        case kForearm:  return kHands | kFinger;
        case kUpperArm: return kChest | kWrist | kHands;
        case kHeadSlot: return kNeck | kShoulder;
        case kNeckSlot: return kHead | kMouth | kEyes | kChest | kTorso | kShoulder;
        case kSpine2:   return kNeck | kWaist;
        case kCom:      return kChest | kTorso;
        case kThigh:    return kWaist | kTorso;
        default:        return 0;
        }
    }

    constexpr int kPriority[32] = { 44, 55, 30, 31, 41, 42, 43,   45, 35,   57,   33, 36, 34, 59,   37, 38, 53, 54,
                                    51, 46, 47, 56, 58, 48,   49, 52,   32,   39, 40, 50, 60, 61 };

    template <class SitesAt>
    inline int RemovalPick(int a_slot, const int* a_today, int a_nToday, SitesAt&& a_sitesAt)
    {
        const auto inToday = [&](int b) -> bool {
            for (int i = 0; i < a_nToday; ++i)
                if (a_today[i] == b) return true;
            return false;
        };
        const auto add = [&](int sites) -> int {
            if (!sites) return 0;
            for (const int b : kPriority) {
                if (inToday(b)) continue;
                const int s = a_sitesAt(b);
                if (s >= 0 && (s & sites)) return b;
            }
            return 0;
        };
        const int prim = RemovalPrimary(a_slot);
        bool primDone = false;
        if (a_slot == kUpperArm) {
            primDone = true;
            if (const int b = add(prim)) return b;
        }
        for (int i = 0; i < a_nToday; ++i) {
            const int b = a_today[i];
            if (b == 32 && !primDone) {
                primDone = true;
                if (const int p = add(prim)) return p;
            }
            if (b >= 30 && b <= 61 && a_sitesAt(b) >= 0) return b;
        }
        if (!primDone)
            if (const int p = add(prim)) return p;
        return add(RemovalAdjacent(a_slot));
    }
}
