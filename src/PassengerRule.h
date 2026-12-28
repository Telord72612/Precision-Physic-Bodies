// PassengerRule.h - rules and helpers without a Havok body of their own
#pragma once

#include <cmath>
#include <cstdint>
#include <utility>

namespace PassengerRule {

    struct Look {
        bool loaded;
        bool ppbSkel;
        bool inRange;
        bool aiOn;
        bool down;
        int  bodies;
        int  inWorld;
        int  synced;
        bool anyDrive;
        bool herDrive;
        bool four;
    };
    enum Exit : int { kExitNone = 0, kExitNo3D, kExitNotPpb, kExitRange, kExitAiOff, kExitDown, kExitNoBody, kExitLeft, kExitPartOut, kExitDriven,
                      kExitPartSync, kExitNoView, kExitCount };
    constexpr const char* kExitName[kExitCount] = {
        "-", "her 3D is gone", "her skeleton changed group (PPB / not PPB)", "out of PLANCK's start range", "her AI is off", "she is down (ragdolled / dying / dead)",
        "no ragdoll body on her nodes", "her ragdoll LEFT the world", "part of her ragdoll left the world", "PLANCK DRIVES her (sync OFF on every body)",
        "some of her bodies are driven (sync partly OFF)",
        "her own drive ran with PLANCK's view NOT in the world (graph world / driver / ragdoll / first body world not all set)" };

    struct Verdict { bool view; bool on; int exit; };

    constexpr Verdict Judge(const Look& a_l, bool a_prevView, bool a_wasOn) {
        const bool view = a_l.herDrive ? a_l.four : a_prevView;
        int        exit = kExitNone;
        if (!a_l.loaded) exit = kExitNo3D;
        else if (!a_l.ppbSkel) exit = kExitNotPpb;
        else if (!a_l.inRange) exit = kExitRange;
        else if (!a_l.aiOn) exit = kExitAiOff;
        else if (a_l.down) exit = kExitDown;
        else if (a_l.bodies <= 0) exit = kExitNoBody;
        else if (a_l.inWorld <= 0) exit = kExitLeft;
        else if (a_l.inWorld < a_l.bodies) exit = kExitPartOut;
        else if (a_l.synced <= 0) exit = kExitDriven;
        else if (a_l.synced < a_l.bodies) exit = kExitPartSync;
        else if (!view) exit = kExitNoView;

        const bool on = exit == kExitNone && (a_l.herDrive || a_wasOn);
        return Verdict{ view, on, exit };
    }

    struct Edge { bool on; bool off; };
    constexpr Edge Step(bool a_wasOn, bool a_isOn) { return Edge{ !a_wasOn && a_isOn, a_wasOn && !a_isOn }; }

    struct PickFacts {
        bool keyOn;
        bool ready;
        bool planck;
        bool passenger;
        bool tried;
        bool player;
        bool ppbSkel;
        bool loaded;
        bool dead;
        bool ragdoll;
        int  knock;
        int  sit;
        bool swimming;
        bool killMove;
        bool aiOn;
        bool higgs;
        int  outside;

        bool fresh;
    };
    enum Why : int { kGo = 0, kNoKey, kNotReady, kNoPlanck, kNotPassenger, kTried, kPlayer, kNotPpb, kNotLoaded, kDead, kRagdoll, kKnock, kSeated,
                     kSwimming, kKillMove, kAiOff, kHiggs, kJointUnknown, kOutsideJoint, kNot3D, kNoGraph, kWhyCount };
    constexpr const char* kWhyName[kWhyCount] = {
        "go", "planckPickup is 0", "the game function is OFF (its prologue was not the game's bytes at install)", "PLANCK's interface did not answer",
        "not a passenger now", "this episode's one try is used", "the player", "not a PPB skeleton", "her 3D is not loaded", "she is dying / dead",
        "she is ragdolled", "her knock state is not normal", "she SITS (sit state not 0 - his no to seated)", "she swims", "a kill move",
        "her AI is off", "HIGGS holds her", "her joints were not counted at a drive since PPB's last look",
        "a joint that is not her ragdoll's own holds one of her bodies (HIGGS / VR Chains / AIHands - Havok would drop it with her body)",
        "her 3D is not the one PPB marked", "no animation graph manager" };
    constexpr int Pick(const PickFacts& f) {
        if (!f.keyOn) return kNoKey;
        if (!f.ready) return kNotReady;
        if (!f.planck) return kNoPlanck;
        if (!f.passenger) return kNotPassenger;
        if (f.tried) return kTried;
        if (f.player) return kPlayer;
        if (!f.ppbSkel) return kNotPpb;
        if (!f.loaded) return kNotLoaded;
        if (f.dead) return kDead;
        if (f.ragdoll) return kRagdoll;
        if (f.knock != 0) return kKnock;
        if (f.sit != 0) return kSeated;
        if (f.swimming) return kSwimming;
        if (f.killMove) return kKillMove;
        if (!f.aiOn) return kAiOff;
        if (f.higgs) return kHiggs;
        if (f.outside < 0 || !f.fresh) return kJointUnknown;
        if (f.outside > 0) return kOutsideJoint;
        return kGo;
    }

    enum Ver : int { kVerWait = 0, kVerRemoved, kVerAdopted, kVerStill, kVerNoJoints, kVerCount };
    constexpr const char* kVerName[kVerCount] = { "wait", "REMOVED (out of the world, sync ON) - PLANCK takes her on its next allowed frame",
                                                  "ADOPTED (sync OFF) - PLANCK drives her with her joints", "STILL A PASSENGER (in the world, sync ON)",
                                                  "her bodies are back WITHOUT joints (W3 E6: the step re-added them one by one)" };
    constexpr int Verify(int a_bodies, int a_inWorld, int a_synced, bool a_countAfterCall, int a_own) {
        if (a_bodies <= 0) return kVerWait;
        if (a_inWorld <= 0) return kVerRemoved;
        if (a_inWorld < a_bodies) return kVerWait;
        if (a_synced >= a_bodies) return kVerStill;
        if (a_synced > 0) return kVerWait;
        if (!a_countAfterCall || a_own < 0) return kVerWait;
        return a_own > 0 ? kVerAdopted : kVerNoJoints;
    }

    constexpr int VerPhase(int a_phase, int a_ver) {
        if (a_phase != 1 && a_phase != 2) return a_phase;
        if (a_ver == kVerRemoved) return 2;
        if (a_ver == kVerWait) return a_phase;
        return 3;
    }

    constexpr bool VerSay(int a_phase, int a_ver) { return VerPhase(a_phase, a_ver) != a_phase; }

    enum Census : int { kCensusNone = 0, kCensusOwn, kCensusOutside };
    constexpr int CensusOf(bool a_fromMaster, bool a_partnerIsHers) {
        if (a_partnerIsHers) return a_fromMaster ? kCensusOwn : kCensusNone;
        return kCensusOutside;
    }

    template <class Hold, class Defer>
    void RetireHold(Hold& a_hold, bool a_listOn, Defer&& a_defer) {
        if (!a_hold || !a_listOn) return;
        a_defer(std::move(a_hold));
    }

    constexpr bool SweepLetsGo(const void* a_held, const void* a_current) { return a_held != nullptr && a_held != a_current; }

    struct SpinQ { float x, y, z, w; };
    inline float SpinDot(const SpinQ& a, const SpinQ& b) { return a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w; }

    inline float SpinAngDeg(const SpinQ& a, const SpinQ& b) {
        const float d = std::fabs(SpinDot(a, b));
        return d >= 1.f ? 0.f : 2.f * std::acos(d) * 57.29578f;
    }

    inline SpinQ SpinNlerp(const SpinQ& a, SpinQ b, float t) {
        if (SpinDot(a, b) < 0.f) { b.x = -b.x; b.y = -b.y; b.z = -b.z; b.w = -b.w; }
        SpinQ r{ a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t, a.w + (b.w - a.w) * t };
        const float n = std::sqrt(SpinDot(r, r));
        if (!(n > 1e-6f)) return a;
        r.x /= n; r.y /= n; r.z /= n; r.w /= n;
        return r;
    }

    inline bool SpinRootRelQ(const float a_R[3][3], const float a_N[3][3], SpinQ& a_q) {
        float m[3][3];
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j) m[i][j] = a_R[0][i] * a_N[0][j] + a_R[1][i] * a_N[1][j] + a_R[2][i] * a_N[2][j];
        const float tr = m[0][0] + m[1][1] + m[2][2];
        SpinQ       q{};
        if (tr > 0.f) {
            const float s = std::sqrt(tr + 1.f) * 2.f;
            q = { (m[2][1] - m[1][2]) / s, (m[0][2] - m[2][0]) / s, (m[1][0] - m[0][1]) / s, 0.25f * s };
        } else if (m[0][0] > m[1][1] && m[0][0] > m[2][2]) {
            const float s = std::sqrt(1.f + m[0][0] - m[1][1] - m[2][2]) * 2.f;
            q = { 0.25f * s, (m[0][1] + m[1][0]) / s, (m[0][2] + m[2][0]) / s, (m[2][1] - m[1][2]) / s };
        } else if (m[1][1] > m[2][2]) {
            const float s = std::sqrt(1.f + m[1][1] - m[0][0] - m[2][2]) * 2.f;
            q = { (m[0][1] + m[1][0]) / s, 0.25f * s, (m[1][2] + m[2][1]) / s, (m[0][2] - m[2][0]) / s };
        } else {
            const float s = std::sqrt(1.f + m[2][2] - m[0][0] - m[1][1]) * 2.f;
            q = { (m[0][2] + m[2][0]) / s, (m[1][2] + m[2][1]) / s, 0.25f * s, (m[1][0] - m[0][1]) / s };
        }
        const float len = std::sqrt(SpinDot(q, q));
        if (!std::isfinite(len) || !(len > 1e-6f)) return false;
        a_q = { q.x / len, q.y / len, q.z / len, q.w / len };
        return true;
    }
    constexpr int         kSpinBones = 6;
    constexpr const char* kSpinShort[kSpinBones] = { "Rfoot", "Lfoot", "Rcalf", "Lcalf", "Rthigh", "Lthigh" };

    struct SpinOut {
        bool  ready{ false };
        int   kinkBones{ 0 };
        float worstKinkDeg{ 0.f };
        int   worstKinkBone{ -1 };
        float turnDeg[kSpinBones]{};
        float minTurnDeg{ 0.f };
        int   minTurnBone{ -1 };
        float maxTurnDeg{ 0.f };
        int   maxTurnBone{ -1 };
        bool  sig{ false };
        bool  feet{ false };
    };

    inline SpinOut SpinMeasure(const SpinQ a_q[kSpinBones][3], const bool a_ok[kSpinBones][3], float a_thrDeg) {
        SpinOut o{};
        for (int b = 0; b < kSpinBones; ++b)
            if (!(a_ok[b][0] && a_ok[b][1] && a_ok[b][2])) return o;
        o.ready = true;
        bool footKink = false;
        for (int b = 0; b < kSpinBones; ++b) {
            const float turn = SpinAngDeg(a_q[b][1], a_q[b][2]);
            o.turnDeg[b]     = turn;
            if (o.minTurnBone < 0 || turn < o.minTurnDeg) { o.minTurnDeg = turn; o.minTurnBone = b; }
            if (o.maxTurnBone < 0 || turn > o.maxTurnDeg) { o.maxTurnDeg = turn; o.maxTurnBone = b; }
            const float dd = SpinAngDeg(a_q[b][1], SpinNlerp(a_q[b][0], a_q[b][2], 0.5f));
            if (!(dd > a_thrDeg)) continue;
            ++o.kinkBones;
            if (b < 2) footKink = true;
            if (dd > o.worstKinkDeg) { o.worstKinkDeg = dd; o.worstKinkBone = b; }
        }
        o.sig = o.kinkBones >= 1 && o.minTurnDeg > a_thrDeg;
        o.feet = footKink && o.turnDeg[0] > a_thrDeg && o.turnDeg[1] > a_thrDeg;
        return o;
    }

    constexpr bool SpinDetectOn(int a_level) { return a_level >= 1; }
    constexpr bool SpinResetOn(int a_level) { return a_level >= 2; }

    constexpr bool SpinDetect(int a_level, bool a_on, bool a_ppb, bool a_down, bool a_sig) { return SpinDetectOn(a_level) && a_on && a_ppb && !a_down && a_sig; }

    struct SpinState { std::uint32_t seenEp{ 0 }; std::uint32_t looks{ 0 }; int waitWhy{ -1 }; std::uint32_t feetEp{ 0 }; std::uint32_t feetRun{ 0 }; };

    constexpr std::uint32_t kSpinFeetLooks = 3;
    constexpr bool SpinFeetStep(SpinState& a_s, bool a_feetNow, std::uint32_t a_episode) {
        if (a_s.feetEp != a_episode) {
            a_s.feetEp  = a_episode;
            a_s.feetRun = 0;
        }
        a_s.feetRun = a_feetNow ? a_s.feetRun + 1 : 0;
        return a_s.feetRun >= kSpinFeetLooks;
    }

    constexpr int SpinWhich(bool a_leg, bool a_feet) { return (a_leg ? 1 : 0) | (a_feet ? 2 : 0); }
    constexpr const char* kSpinWhich[4] = { "-", "THE WHOLE LEG", "THE FEET ALONE", "THE WHOLE LEG + THE FEET" };

    constexpr bool SpinNote(SpinState& a_s, bool a_detect, std::uint32_t a_episode) {
        if (!a_detect) return false;
        if (a_s.seenEp != a_episode) {
            a_s.seenEp  = a_episode;
            a_s.looks   = 1;
            a_s.waitWhy = -1;
            return true;
        }
        ++a_s.looks;
        return false;
    }

    constexpr bool SpinTryWanted(int a_level, bool a_on, const SpinState& a_s, std::uint32_t a_episode, bool a_tried) {
        return SpinResetOn(a_level) && a_on && a_episode != 0 && a_s.seenEp == a_episode && !a_tried;
    }

    constexpr int PickSpin(const PickFacts& a_f) {
        PickFacts g = a_f;
        g.sit       = 0;
        return Pick(g);
    }

    enum SpinOutcome : int { kSpinWatch = 0, kSpinFreed, kSpinNotFreed };
    constexpr int SpinOutcomeOf(int a_ver) {
        return a_ver == kVerAdopted ? kSpinFreed : ((a_ver == kVerStill || a_ver == kVerNoJoints) ? kSpinNotFreed : kSpinWatch);
    }
}
