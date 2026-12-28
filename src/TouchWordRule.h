// TouchWordRule.h - rules and helpers without a Havok body of their own
#pragma once

#include <cmath>
#include <cstdint>
#include <limits>

#include "PpbTouchAPI.h"

namespace TouchWordRule {

    enum Joint : int {
        kJHead = 0, kJNeck, kJSpine2, kJSpine1, kJSpine0, kJCom, kJThighR, kJThighL, kJUpperArmR, kJUpperArmL,
        kJForearmR, kJForearmL, kJHandR, kJHandL, kJCalfR, kJCalfL, kJFootR, kJFootL, kJoints
    };
    inline constexpr int         kJointKey[kJoints]  = { 3, 7, 6, 5, 4, 11, 8, 108, 2, 102, 1, 101, 0, 100, 9, 109, 10, 110 };
    inline constexpr const char* kJointName[kJoints] = { "her head", "her neck", "her spine2 (chest)", "her spine1", "her spine0", "her COM (pelvis)", "her right thigh",
                                                         "her left thigh", "her right upper arm", "her left upper arm", "her right forearm", "her left forearm", "her right hand",
                                                         "her left hand", "her right calf", "her left calf", "her right foot", "her left foot" };
    inline constexpr int         kLimbFirst = kJUpperArmR;

    enum Havok : int { kHNone = -1, kHBreastR = 0, kHBreastL, kHButtR, kHButtL, kHavoks };
    inline constexpr const char* kHavokName[kHavoks] = { "her right breast's shells", "her left breast's shells", "her right cheek's pads", "her left cheek's pads" };
    inline constexpr int         kMaxPiece = 30;

    enum Group : int { kGNone = 0, kGHead, kGChest, kGTrunk, kGOpening, kGBreast, kGButt, kGThigh, kGUpperArm, kGCalf, kGForearm, kGFoot, kGHand, kGEye, kGroups };
    inline constexpr const char* kGroupName[kGroups] = { "none", "head", "chest", "trunk", "opening", "breast", "butt", "thigh", "upper arm", "calf", "forearm", "foot", "hand", "eye" };

    inline constexpr float       kGentleU[kGroups]   = { 0.f, 0.75f, 1.5f, 1.f, 1.f, 1.f, 1.f, 1.5f, 2.f, 2.f, 2.5f, 2.5f, 4.f, 0.3f };

    inline constexpr float       kFirmU[kGroups]     = { 0.f, 2.f, 3.5f, 3.f, 3.f, 4.f, 2.f, 4.f, 6.f, 6.f, 8.f, 8.f, 12.f, 0.3f };
    inline constexpr float       kFirmX   = 4.f;
    inline constexpr float       kGentleS = 0.5f;
    inline constexpr float       kJumpU   = 15.f;
    inline constexpr float       kSwingU      = 1.f;
    inline constexpr float       kSwingFirmU  = 1.2f;
    inline constexpr float       kDentFirmU   = 4.f;
    inline constexpr float       kEyeU        = 0.3f;

    inline constexpr float       kGentleU124[kGroups] = { 0.f, 0.5f, 1.5f, 0.75f, 0.75f, 1.f, 0.75f, 1.f, 1.5f, 1.5f, 2.f, 2.f, 3.f, 0.f };
    inline constexpr float       kGentleS124 = 1.f;

    struct What { int group = kGNone; int joint = -1; int havok = kHNone; };
    constexpr What Mk(int a_g, int a_j, int a_h = kHNone) { What w; w.group = a_g; w.joint = a_j; w.havok = a_h; return w; }

    constexpr int LimbJoint(int a_slot, bool a_left)
    {
        switch (a_slot) {
        case 0:  return a_left ? kJHandL : kJHandR;
        case 1:  return a_left ? kJForearmL : kJForearmR;
        case 2:  return a_left ? kJUpperArmL : kJUpperArmR;
        case 8:  return a_left ? kJThighL : kJThighR;
        case 9:  return a_left ? kJCalfL : kJCalfR;
        case 10: return a_left ? kJFootL : kJFootR;
        }
        return -1;
    }
    constexpr int TrunkJointOfSlot(int a_slot)
    {
        switch (a_slot) {
        case 3:  return kJHead;
        case 7:  return kJNeck;
        case 6:  return kJSpine2;
        case 5:  return kJSpine1;
        case 4:  return kJSpine0;
        case 11: return kJCom;
        }
        return -1;
    }
    constexpr int GroupOfJoint(int a_j)
    {
        switch (a_j) {
        case kJHead: case kJNeck:                    return kGHead;
        case kJSpine2:                               return kGChest;
        case kJSpine1: case kJSpine0: case kJCom:    return kGTrunk;
        case kJThighR: case kJThighL:                return kGThigh;
        case kJUpperArmR: case kJUpperArmL:          return kGUpperArm;
        case kJForearmR: case kJForearmL:            return kGForearm;
        case kJHandR: case kJHandL:                  return kGHand;
        case kJCalfR: case kJCalfL:                  return kGCalf;
        case kJFootR: case kJFootL:                  return kGFoot;
        }
        return kGNone;
    }

    constexpr What WhatOf(int a_slot, bool a_left, int a_side, int a_area, int a_sub, int a_part, bool a_eye = false)
    {
        using namespace PPBAPI;
        if (a_slot < 0 || a_slot > 11) return What{};
        if (a_part == kPartEye && a_eye) return Mk(kGEye, kJHead);
        if (a_part == kPartEye || a_part == kPartTail || a_part == kPartShaft || a_part == kPartScrotum || a_area == kAreaTail || a_area == kAreaPenis ||
            a_area == kAreaScrotum || a_sub == kSubHair || a_sub == kSubTailBase || a_sub == kSubTailMid || a_sub == kSubTailTip || a_sub == kSubPenis || a_sub == kSubScrotum)
            return What{};
        const bool herLeft = a_side == kSideLeft || (a_side == kSideCentre && a_left);

        if (a_area == kAreaBreast || a_part == kPartBreast || a_part == kPartAreola || a_part == kPartNipple || (a_area == kAreaNone && a_sub == kSubBreast))
            return Mk(kGBreast, kJSpine2, herLeft ? kHBreastL : kHBreastR);

        if (a_area == kAreaButt || a_part == kPartButt || a_part == kPartButtCleft || (a_area == kAreaNone && a_sub == kSubGlute))
            return Mk(kGButt, kJCom, herLeft ? kHButtL : kHButtR);

        if (a_area == kAreaVagina || a_area == kAreaAnus || a_part == kPartClitoris || a_part == kPartLabia || a_part == kPartInVagina || a_part == kPartAnalRim ||
            a_part == kPartInAnus || a_sub == kSubIntimateExternal || a_sub == kSubVaginalOpening || a_sub == kSubVaginalDeep || a_sub == kSubVaginalDeepest ||
            a_sub == kSubAnalOpening || a_sub == kSubAnalDeep || a_sub == kSubOrificeRing)
            return Mk(kGOpening, kJCom);

        if (a_area == kAreaNeck || a_area == kAreaThroat || a_sub == kSubNeck) return Mk(kGHead, kJNeck);

        if (a_area == kAreaMouth || a_area == kAreaHead || a_area == kAreaFace || (a_part >= kPartLips && a_part <= kPartAntler) || (a_sub >= kSubHead && a_sub <= kSubMouthWall))
            return Mk(kGHead, kJHead);

        if (a_area == kAreaFrontChest || a_area == kAreaUpperBack) return Mk(kGChest, kJSpine2);

        if (a_area == kAreaBelly || a_area == kAreaLowerBack || a_area == kAreaWaist || a_area == kAreaHip || a_area == kAreaGroin) {
            int j = TrunkJointOfSlot(a_slot);
            if (j < 0 || j == kJHead || j == kJNeck)
                j = a_area == kAreaBelly ? kJSpine1 : ((a_area == kAreaHip || a_area == kAreaGroin) ? kJCom : kJSpine0);
            return Mk(kGTrunk, j);
        }

        if (const int lj = LimbJoint(a_slot, a_left); lj >= 0) return Mk(GroupOfJoint(lj), lj);

        if (const int tj = TrunkJointOfSlot(a_slot); tj >= 0) return Mk(GroupOfJoint(tj), tj);
        return What{};
    }

    struct Shot {
        std::uint32_t  jOk = 0;
        float          j[kJoints][3]{};
        std::uint32_t  pOk[kHavoks]{};
        std::uintptr_t epoch[kHavoks]{};
        float          p[kHavoks][kMaxPiece][3]{};
        bool           posOk = false;
        float          pos[3]{};
    };
    inline float Dist3(const float a[3], const float b[3])
    {
        const float x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2];
        return std::sqrt(x * x + y * y + z * z);
    }

    inline bool Disp(const Shot& a_now, const Shot& a_zero, const What& a_w, float& a_u, bool* a_havok = nullptr, float* a_mean = nullptr)
    {
        if (a_mean) *a_mean = std::numeric_limits<float>::quiet_NaN();
        if (a_w.havok >= 0 && a_w.havok < kHavoks && a_now.epoch[a_w.havok] != 0 && a_now.epoch[a_w.havok] == a_zero.epoch[a_w.havok]) {
            const std::uint32_t both = a_now.pOk[a_w.havok] & a_zero.pOk[a_w.havok];
            if (both) {
                float m = 0.f, sum = 0.f;
                int   n = 0;
                for (int i = 0; i < kMaxPiece; ++i)
                    if ((both >> i) & 1u) {
                        const float d = Dist3(a_now.p[a_w.havok][i], a_zero.p[a_w.havok][i]);
                        if (!(d <= m)) m = d;
                        if (std::isfinite(d)) { sum += d; ++n; }
                    }
                if (std::isfinite(m)) {
                    a_u = m;
                    if (a_havok) *a_havok = true;
                    if (a_mean && n > 0) *a_mean = sum / static_cast<float>(n);
                    return true;
                }
            }
        }
        if (a_w.joint < 0 || a_w.joint >= kJoints || !((a_now.jOk >> a_w.joint) & 1u) || !((a_zero.jOk >> a_w.joint) & 1u)) return false;
        const float d = Dist3(a_now.j[a_w.joint], a_zero.j[a_w.joint]);
        if (!std::isfinite(d)) return false;
        a_u = d;
        if (a_havok) *a_havok = false;
        return true;
    }

    inline bool Rezero(Shot& a_zero, const Shot& a_now, const What& a_w)
    {
        bool took = false;
        if (a_w.havok >= 0 && a_w.havok < kHavoks && a_now.epoch[a_w.havok] != 0 && a_now.pOk[a_w.havok] != 0u &&
            (a_zero.epoch[a_w.havok] != a_now.epoch[a_w.havok] || (a_zero.pOk[a_w.havok] & a_now.pOk[a_w.havok]) == 0u)) {
            a_zero.epoch[a_w.havok] = a_now.epoch[a_w.havok];
            a_zero.pOk[a_w.havok]   = a_now.pOk[a_w.havok];
            for (int i = 0; i < kMaxPiece; ++i)
                for (int k = 0; k < 3; ++k) a_zero.p[a_w.havok][i][k] = a_now.p[a_w.havok][i][k];
            took = true;
        }
        if (a_w.joint >= 0 && a_w.joint < kJoints && ((a_now.jOk >> a_w.joint) & 1u) && !((a_zero.jOk >> a_w.joint) & 1u)) {
            a_zero.jOk |= 1u << a_w.joint;
            for (int k = 0; k < 3; ++k) a_zero.j[a_w.joint][k] = a_now.j[a_w.joint][k];
            took = true;
        }
        return took;
    }

    inline bool Jumped(const Shot& a_now, const Shot& a_prev, const What& a_w, float a_jumpU)
    {
        if (a_now.posOk && a_prev.posOk && !(Dist3(a_now.pos, a_prev.pos) <= a_jumpU)) return true;
        float u = 0.f;
        return Disp(a_now, a_prev, a_w, u) && u > a_jumpU;
    }

    constexpr What HavokOnly(const What& a_w) { What w = a_w; w.joint = -1; return w; }

    constexpr bool SourceGets(int a_kind)
    {
        return a_kind == PPBAPI::kSourceFinger || a_kind == PPBAPI::kSourcePalm || a_kind == PPBAPI::kSourceFist || a_kind == PPBAPI::kSourceHand ||
               a_kind == PPBAPI::kSourceObject || a_kind == PPBAPI::kSourceGenital || a_kind == PPBAPI::kSourceHead;
    }
    constexpr bool SourceSpoils(int a_kind) { return a_kind == PPBAPI::kSourceGrab || a_kind == PPBAPI::kSourceWeapon; }

    constexpr bool SourceGetsOn(int a_kind, int a_group) { return a_group == kGEye ? a_kind == PPBAPI::kSourceFinger : SourceGets(a_kind); }

    enum Why : int {
        kOk = 0, kWhySource, kWhyPart, kWhyRead, kWhyJump,
        kWhyMoving,
        kWhyRagdoll, kWhyKnocked, kWhySwim, kWhyKillMove, kWhySeated, kWhyScene, kWhyLoose, kWhyHeld,
        kWhyFurniture,
        kWhySeatMove,
        kWhys
    };
    inline constexpr const char* kWhyName[kWhys] = { "-", "not a source with a word", "a part with no word", "the part did not read", "a jump (reseat / teleport)",
                                                     "she moves by herself", "ragdolled", "knocked down / getting up", "swimming", "a killmove", "seated / lying / in furniture",
                                                     "in a scene", "her AI is off (loosened)", "HIGGS holds her", "in furniture: a joint does not read there",
                                                     "she sat down / stood up during it (another posture)" };
    constexpr bool Freezes(int a_why) { return (a_why >= kWhyRagdoll && a_why < kWhyFurniture) || a_why == kWhySeatMove; }
    enum Zero : int { kZeroNone = 0, kZeroEngine, kZeroTick, kZeroLate };
    inline constexpr const char* kZeroName[4] = { "-", "engine", "tick", "late" };

    enum React : int { kReactNone = 0, kReactPush, kReactShove, kReactDropped, kReactSweeped, kReacts };
    inline constexpr const char* kReactName[kReacts] = { "-", "push", "shove", "dropped", "sweeped" };

    constexpr int SeatWhy(int a_sit, bool a_mount, bool a_furnBusy)
    {
        if (a_mount && a_sit != 0) return kWhySeated;
        if (a_sit == 1 || a_sit == 2 || a_sit == 4 || a_sit == 5 || a_sit == 6 || a_sit == 8) return kWhySeatMove;
        if (a_sit == 3 || a_sit == 7 || a_furnBusy) return kWhyFurniture;
        return a_sit != 0 ? kWhySeatMove : kOk;
    }

    struct Params {
        float gentle[kGroups]{};
        float firm[kGroups]{};
        float firmX   = kFirmX;
        float gentleS = kGentleS;
        float jumpU   = kJumpU;

        bool  swing      = true;
        float swingU     = kSwingU;
        float swingFirmU = kSwingFirmU;
        float dentFirmU  = kDentFirmU;
        bool  runCarry   = true;
        bool  tapGentle  = true;
        bool  pushFirm   = true;
        bool  eye        = true;
    };
    inline Params Compiled()
    {
        Params p;
        for (int g = 0; g < kGroups; ++g) { p.gentle[g] = kGentleU[g]; p.firm[g] = kFirmU[g]; }
        return p;
    }

    inline Params B124()
    {
        Params p;
        for (int g = 0; g < kGroups; ++g) { p.gentle[g] = kGentleU124[g]; p.firm[g] = std::numeric_limits<float>::quiet_NaN(); }
        p.gentleS  = kGentleS124;
        p.swing    = false;
        p.runCarry = false;
        p.tapGentle = false;
        p.pushFirm = false;
        p.eye      = false;
        return p;
    }

    inline float Knob(float a_v, float a_lo, float a_hi, float a_compiled)
    {
        if (!std::isfinite(a_v)) return a_compiled;
        if (!(a_v > a_lo)) return a_lo;
        return a_v > a_hi ? a_hi : a_v;
    }

    inline float FirmKnob(float a_v, float a_lo, float a_hi)
    {
        if (!(a_v > 0.f) || !std::isfinite(a_v)) return std::numeric_limits<float>::quiet_NaN();
        if (!(a_v > a_lo)) return a_lo;
        return a_v > a_hi ? a_hi : a_v;
    }

    struct Touch {
        int    zero      = kZeroNone;
        bool   carried   = false;
        bool   spoiled   = false;
        bool   frozen    = false;
        bool   firm      = false;
        bool   noGentle  = false;
        float  peakR     = 0.f;
        float  peakU     = 0.f;
        int    peakGroup = kGNone;
        bool   peakHavok = false;
        int    peakJoint = -1, peakHav = kHNone;
        double runS      = -1.0;
        double judgedS   = 0.0;
        int    nNot = 0, lastWhy = kOk, nJump = 0, nJudged = 0;

        bool   peakSwing = false;
        bool   runCarried = false;
        bool   tapped    = false;
        int    react     = kReactNone;
        float  swingMaxU = 0.f;
        float  dentMaxU  = 0.f;
        int    nFurn     = 0;
        double firstS    = -1.0;
        double lastS     = -1.0;
    };
    inline void Begin(Touch& t, int a_zero)
    {
        t      = Touch{};
        t.zero = a_zero;
        if (a_zero == kZeroLate) t.noGentle = true;
    }

    inline void Carry(Touch& t, Shot& a_zero, const Touch& a_from, const Shot& a_fromZero, bool a_runCarry = false)
    {
        Begin(t, a_from.zero);
        if (a_from.zero == kZeroNone) return;
        a_zero     = a_fromZero;
        t.carried  = true;
        t.noGentle = t.noGentle || a_from.noGentle;
        t.spoiled  = a_from.spoiled;
        t.frozen   = a_from.frozen;
        if (a_runCarry && a_from.runS >= 0.0 && a_from.peakR < 1.f && !a_from.firm) {
            t.runS       = a_from.runS;
            t.runCarried = true;
        }
    }

    inline void BornZero(Touch& t, Shot& a_zero, bool a_goesOn, const Touch& a_from, const Shot& a_fromZero, int a_freshKind, const Shot& a_fresh, bool a_runCarry = false)
    {
        if (a_goesOn) {
            Carry(t, a_zero, a_from, a_fromZero, a_runCarry);
            return;
        }
        Begin(t, a_freshKind);
        a_zero = a_fresh;
    }

    inline void React(Touch& t, int a_kind)
    {
        if (t.zero == kZeroNone || a_kind <= kReactNone || a_kind >= kReacts) return;
        t.react = a_kind;
        t.firm  = true;
    }

    inline void Fold(Touch& t, const Params& a_p, int a_kind, int a_why, const What& a_w, bool a_read, float a_u, bool a_havok, bool a_jump, double a_nowS, float a_mean = -1.f)
    {
        if (t.firstS < 0.0) t.firstS = a_nowS;
        t.lastS = a_nowS;
        if (SourceSpoils(a_kind)) t.spoiled = true;
        if (t.spoiled || t.frozen) return;
        int why = !SourceGetsOn(a_kind, a_w.group) ? kWhySource : a_why;
        if ((why == kOk || why == kWhyFurniture) && (a_w.group <= kGNone || a_w.group >= kGroups)) why = kWhyPart;
        if (why == kWhyFurniture && a_read && a_havok) why = kOk;
        const bool furn = why == kOk && a_why == kWhyFurniture;
        if (why == kOk && a_jump) why = kWhyJump;
        if (why == kOk && !a_read) why = kWhyRead;
        if (why != kOk) {
            ++t.nNot;
            t.lastWhy = why;
            t.runS    = -1.0;
            if (why == kWhyJump) { ++t.nJump; t.noGentle = true; }
            if (Freezes(why)) t.frozen = true;
            return;
        }

        const bool  sw  = a_p.swing && a_havok && a_w.group == kGBreast && a_mean >= 0.f && std::isfinite(a_mean);
        const float num = sw ? a_mean : a_u;
        const float g   = sw ? (a_p.swingU > 0.f ? a_p.swingU : kSwingU) : (a_p.gentle[a_w.group] > 0.f ? a_p.gentle[a_w.group] : kGentleU[a_w.group]);
        const float r   = num / g;
        ++t.nJudged;
        if (furn) ++t.nFurn;
        if (a_havok) {
            if (a_mean >= 0.f && a_mean > t.swingMaxU) t.swingMaxU = a_mean;
            if (a_u > t.dentMaxU) t.dentMaxU = a_u;
        }
        if (r > t.peakR) {
            t.peakR     = r;
            t.peakU     = num;
            t.peakGroup = a_w.group;
            t.peakHavok = a_havok;
            t.peakJoint = a_w.joint;
            t.peakHav   = a_havok ? a_w.havok : kHNone;
            t.peakSwing = sw;
        }
        const float fb = sw ? (a_p.swingFirmU > 0.f ? a_p.swingFirmU : kSwingFirmU) : a_p.firm[a_w.group];
        if (sw)
            { if (num >= fb || (a_p.dentFirmU > 0.f && a_u >= a_p.dentFirmU)) t.firm = true; }
        else if (!(fb > 0.f))
            { if (r >= a_p.firmX) t.firm = true; }
        else if (num >= fb)
            t.firm = true;
        if (t.runS < 0.0) t.runS = a_nowS;
        if (a_nowS - t.runS > t.judgedS) t.judgedS = a_nowS - t.runS;
    }
    inline int WordOf(const Touch& t, const Params& a_p, double a_nowS)
    {
        if (t.spoiled) return PPBAPI::kTouchNoWord;
        if (t.firm) return PPBAPI::kTouchFirm;
        if (t.frozen || t.noGentle || t.runS < 0.0 || !(t.peakR < 1.f)) return PPBAPI::kTouchNoWord;
        return a_nowS - t.runS >= static_cast<double>(a_p.gentleS) ? PPBAPI::kTouchGentle : PPBAPI::kTouchNoWord;
    }

    inline bool Tap(const Touch& t, const Params& a_p)
    {
        return !t.spoiled && !t.firm && !t.frozen && !t.noGentle && t.nJudged >= 1 && t.peakR < 1.f && t.firstS >= 0.0 && t.lastS >= t.firstS &&
               t.lastS - t.firstS < static_cast<double>(a_p.gentleS);
    }

    inline int EndWord(const Touch& t, const Params& a_p, int a_word)
    {
        if (a_word != PPBAPI::kTouchNoWord || !a_p.tapGentle) return a_word;
        return Tap(t, a_p) ? PPBAPI::kTouchGentle : a_word;
    }

    constexpr unsigned char ByteOf(int a_word, bool a_childByte, bool a_excluded, bool a_on)
    {
        return (!a_on || a_childByte || a_excluded || a_word < PPBAPI::kTouchNoWord || a_word > PPBAPI::kTouchFirm) ? static_cast<unsigned char>(0) : static_cast<unsigned char>(a_word);
    }
    inline const char* WordName(int a_word) { return a_word == PPBAPI::kTouchGentle ? "gentle" : a_word == PPBAPI::kTouchFirm ? "firm" : "none"; }
}
