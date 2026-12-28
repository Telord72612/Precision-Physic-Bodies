// MouthGateRule.h - rules and helpers without a Havok body of their own
#pragma once

namespace MouthGateRule {

    enum Src : int { kSrcWeapon = 1, kSrcObject = 2 };

    enum Kind : int { kKindUnknown = 0, kKindWeapon = 1, kKindAlchemy = 2, kKindIngredient = 3, kKindOther = 4 };

    enum Crit : int { kCritNone = 0, kCritWeapon = 1, kCritFood = 2, kCritSize = 3, kCritGateOff = 4 };

    enum Why : int { kWhyNone = 0, kWhyNoBox = 1, kWhyTooBig = 2, kWhyNotAWeapon = 3 };
    struct Out {
        bool  accept = false;
        int   crit   = kCritNone;
        int   why    = kWhyNone;
        float avgU   = -1.f;
    };

    constexpr bool BoxRead(bool a_boxOk, const float a_bh[3]) {
        return a_boxOk && a_bh && a_bh[0] > 0.f && a_bh[1] > 0.f && a_bh[2] > 0.f && a_bh[0] < 3.0e38f && a_bh[1] < 3.0e38f && a_bh[2] < 3.0e38f;
    }

    constexpr float AvgFull(const float a_bh[3]) { return (2.f * a_bh[0] + 2.f * a_bh[1] + 2.f * a_bh[2]) / 3.f; }
    constexpr Out Decide(bool a_gateOn, float a_sizeU, int a_src, int a_kind, bool a_boxOk, const float a_bh[3]) {
        Out o;
        const bool box = BoxRead(a_boxOk, a_bh);
        if (box) o.avgU = AvgFull(a_bh);
        if (!a_gateOn) { o.accept = true; o.crit = kCritGateOff; return o; }

        if ((a_src == kSrcWeapon || a_src == kSrcObject) && a_kind == kKindWeapon) { o.accept = true; o.crit = kCritWeapon; return o; }

        if (a_src == kSrcObject && (a_kind == kKindAlchemy || a_kind == kKindIngredient)) { o.accept = true; o.crit = kCritFood; return o; }

        if (a_src == kSrcObject && box && o.avgU <= a_sizeU) { o.accept = true; o.crit = kCritSize; return o; }

        o.why = a_src == kSrcWeapon ? kWhyNotAWeapon : (!box ? kWhyNoBox : kWhyTooBig);
        return o;
    }
    constexpr const char* CritName(int c) {
        return c == kCritWeapon ? "(c) a weapon in your hand" : c == kCritFood ? "(b) food / drink / potion / ingredient"
             : c == kCritSize ? "(a) its collision box's average size fits" : c == kCritGateOff ? "mouthGate 0: the gate is off" : "-";
    }
    constexpr const char* WhyName(int w) {
        return w == kWhyNoBox ? "its collision box was not read (no held body / an unreadable or implausible shape) and it is no weapon / food / ingredient"
             : w == kWhyTooBig ? "its collision box's average size is above mouthGateSizeU and it is no weapon / food / ingredient"
             : w == kWhyNotAWeapon ? "the thing drawn in that hand is no weapon (a shield / torch / spell: no box is read for it)" : "-";
    }

    constexpr int kSubMouthOpening = 4, kSubInMouth = 5, kSubInMouthDeep = 6, kSubMouthWall = 7;
    constexpr int kAreaMouth = 3;
    constexpr bool IsMouthPlace(int a_sub, int a_area) {
        return a_sub == kSubMouthOpening || a_sub == kSubInMouth || a_sub == kSubInMouthDeep || a_sub == kSubMouthWall || a_area == kAreaMouth;
    }

    constexpr bool MayRace(bool a_accept, bool a_mouthPlace) { return a_accept || !a_mouthPlace; }

    struct Said {
        unsigned int actor = 0, form = 0;
        int          src = 0, crit = -1, why = -1;
    };
    constexpr bool SayNow(const Said& a_last, unsigned int a_actor, int a_src, unsigned int a_form, const Out& a_o) {
        return a_last.actor != a_actor || a_last.src != a_src || a_last.form != a_form || a_last.crit != a_o.crit || a_last.why != a_o.why;
    }
}
