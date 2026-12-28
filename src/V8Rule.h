// V8Rule.h - rules and helpers without a Havok body of their own
#pragma once

#include <cmath>
#include <cstdint>
#include <cstring>

namespace V8Rule {

    constexpr std::uint32_t kClsPelvis = 1, kClsButt = 2, kClsWaist = 4, kClsWaistSide = 8, kClsThighTop = 16, kClsSpine2SideBack = 32, kClsSpine2Centre = 64,
                            kClsBreast = 128;
    constexpr std::uint32_t kClsSpine1 = 256, kClsNeck = 512, kClsHead = 1024, kClsUpperArm = 2048, kClsForearm = 4096, kClsHand = 8192, kClsThighLow = 16384,
                            kClsCalf = 32768, kClsFoot = 65536, kClsTail = 131072, kClsShlong = 262144;

    constexpr int kOwnerNone = 0, kOwnerBreast = 1, kOwnerButt = 2, kOwnerTail = 3, kOwnerShlong = 4, kOwnerOther = 5;

    constexpr std::uint32_t HugClassOf(int a_slot, int a_owner, char a_side, bool a_growShare, int a_thighRank, bool a_child) {
        if (a_child) return 0u;
        if (a_owner == kOwnerBreast) return kClsBreast;
        if (a_owner == kOwnerButt) return kClsButt;
        if (a_owner == kOwnerTail) return kClsTail;
        if (a_owner == kOwnerShlong) return kClsShlong;
        if (a_owner != kOwnerNone) return 0u;
        if (a_slot == 11) return kClsPelvis;
        if (a_slot == 4) return (a_growShare && (a_side == 'R' || a_side == 'L')) ? kClsWaistSide : kClsWaist;
        if (a_slot == 8) return (a_thighRank >= 0 && a_thighRank <= 2) ? kClsThighTop : a_thighRank >= 3 ? kClsThighLow : 0u;
        if (a_slot == 6) return (a_side == 'R' || a_side == 'L') ? kClsSpine2SideBack : kClsSpine2Centre;

        if (a_slot == 5) return kClsSpine1;
        if (a_slot == 7) return kClsNeck;
        if (a_slot == 3) return kClsHead;
        if (a_slot == 2) return kClsUpperArm;
        if (a_slot == 1) return kClsForearm;
        if (a_slot == 0) return kClsHand;
        if (a_slot == 9) return kClsCalf;
        if (a_slot == 10) return kClsFoot;
        return 0u;
    }

    inline const char* ClassName(std::uint32_t a_cls) {
        switch (a_cls) {
        case kClsPelvis:         return "pelvis";
        case kClsButt:           return "butt";
        case kClsWaist:          return "waist";
        case kClsWaistSide:      return "waist side";
        case kClsThighTop:       return "thigh-top";
        case kClsSpine2SideBack: return "Spine2 side-back";
        case kClsSpine2Centre:   return "Spine2 centre";
        case kClsBreast:         return "breast";
        case kClsSpine1:         return "Spine1";
        case kClsNeck:           return "neck";
        case kClsHead:           return "head";
        case kClsUpperArm:       return "upper arm";
        case kClsForearm:        return "forearm";
        case kClsHand:           return "hand";
        case kClsThighLow:       return "thigh-low";
        case kClsCalf:           return "calf";
        case kClsFoot:           return "foot";
        case kClsTail:           return "tail";
        case kClsShlong:         return "shlong";
        default:                 return "not a hug row";
        }
    }

    constexpr int kHipSlotPelvis = 6, kHipSlotWaistFront = 7, kHipSlotThigh3R = 8, kHipSlotThigh3L = 9, kHipSlots = 10;
    constexpr bool HipSlotIsFront(int a_slot) { return a_slot == kHipSlotPelvis || a_slot == kHipSlotWaistFront; }
    constexpr bool HipSlotIsNew(int a_slot) { return a_slot >= kHipSlotPelvis && a_slot < kHipSlots; }

    constexpr int NamedHipSlot(std::uint32_t a_cls, char a_side, int a_hipSlot, int a_waistSlot, int a_thighRank) {
        if (a_cls == kClsPelvis) return a_side == 'C' ? kHipSlotPelvis : -1;
        if (a_cls == kClsWaist) return a_side == 'C' ? kHipSlotWaistFront : -1;
        if (a_cls == kClsWaistSide) return a_waistSlot;
        if (a_cls == kClsThighTop) {
            if (a_hipSlot >= 0 && a_hipSlot <= 3) return a_hipSlot;
            if (a_thighRank == 2) return a_side == 'L' ? kHipSlotThigh3L : a_side == 'R' ? kHipSlotThigh3R : -1;
        }
        return -1;
    }

    constexpr int kNameBytes = 24;
    inline bool NameOk(const char* a_n) { return a_n && a_n[0] != 0 && std::memchr(a_n, 0, kNameBytes) != nullptr; }
    inline bool NameIs(const char* a_name24, const char* a_roleId) { return a_name24 && a_roleId && std::strncmp(a_name24, a_roleId, kNameBytes) == 0; }

    inline float InsetOf(float a_v) { return std::isfinite(a_v) ? a_v : 0.f; }

    constexpr float Deepest(float a_x, float a_y) { return a_x > a_y ? a_x : a_y; }

    inline float OutUOf(float a_inset) { return -InsetOf(a_inset); }

    constexpr bool FitAllowed(int a_level, int a_hipSlot, bool a_butt) {
        if (a_level <= 0) return false;
        if (a_butt) return true;
        if (a_hipSlot < 0) return false;
        return HipSlotIsNew(a_hipSlot) ? a_level >= 2 : true;
    }

    constexpr int kTakenKept = 0, kTakenFitted = 1, kTakenFitting = 2;

    constexpr int TakenOf(std::uint32_t a_cls, int a_hipSlot, bool a_fit, bool a_hipFitted, bool a_hipPending, bool a_buttFitted, bool a_buttPending, bool a_skin = false,
                          bool a_skinFitted = false, bool a_skinPending = false) {
        if (a_skin) return a_skinFitted ? kTakenFitted : a_skinPending ? kTakenFitting : kTakenKept;
        if (a_cls == kClsButt && a_fit) return a_buttFitted ? kTakenFitted : a_buttPending ? kTakenFitting : kTakenKept;
        if (a_fit && a_hipSlot >= 0) return a_hipFitted ? kTakenFitted : a_hipPending ? kTakenFitting : kTakenKept;
        return kTakenKept;
    }

    constexpr int kSkinNone = 0, kSkinTrunkNear = 1, kSkinTrunkFront = 2, kSkinTrunkSide = 3, kSkinArm = 4, kSkinLeg = 5, kSkinHand = 6, kSkinFoot = 7, kSkinHead = 8,
                  kSkinNeck = 9;
    constexpr int SkinKindOf(std::uint32_t a_cls, bool a_male) {
        switch (a_cls) {
        case kClsSpine1: case kClsSpine2SideBack: case kClsSpine2Centre: case kClsBreast: return kSkinTrunkNear;
        case kClsNeck:     return kSkinNeck;
        case kClsHead:     return kSkinHead;
        case kClsUpperArm: case kClsForearm: return kSkinArm;
        case kClsThighLow: case kClsCalf:    return kSkinLeg;
        case kClsHand:     return kSkinHand;
        case kClsFoot:     return kSkinFoot;
        case kClsPelvis: case kClsWaist:        return a_male ? kSkinTrunkFront : kSkinNone;
        case kClsWaistSide: case kClsThighTop:  return a_male ? kSkinTrunkSide : kSkinNone;
        default:           return kSkinNone;
        }
    }

    constexpr bool SkinFitAllowed(int a_level) { return a_level >= 3; }

    constexpr bool SkinOwnSide(std::uint32_t a_cls) {
        return a_cls == kClsWaistSide || a_cls == kClsBreast || a_cls == kClsSpine2SideBack || a_cls == kClsButt || a_cls == kClsThighTop;
    }

}
