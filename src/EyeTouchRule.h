// EyeTouchRule.h - rules and helpers without a Havok body of their own
#pragma once

#include <cmath>
#include <cstdint>

namespace EyeTouchRule {

    constexpr std::uint32_t kBlinkLeft  = 0;
    constexpr std::uint32_t kBlinkRight = 1;
    constexpr float kOwnTol  = 0.02f;
    constexpr float kForeign = 0.02f;
    constexpr float kDt      = 1.f / 90.f;

    constexpr std::uint32_t ModifierOf(int a_side, bool a_swap) { return ((a_side == 0) != a_swap) ? kBlinkRight : kBlinkLeft; }

    struct Row { const char* name; float x, y, z, front; };
    constexpr Row kRowHumanF   = { "human F",  2.36f, 8.26f, 2.67f, 9.24f };
    constexpr Row kRowHumanM   = { "human M",  2.37f, 8.18f, 3.83f, 8.78f };
    constexpr Row kRowArgonian = { "argonian", 3.65f, 9.40f, 5.60f, 9.85f };
    constexpr Row kRowKhajiit  = { "khajiit",  2.88f, 10.25f, 4.59f, 10.74f };

    inline const Row* RowOf(int a_headFamily, bool a_female)
    {
        return a_headFamily == 1 ? &kRowKhajiit : (a_headFamily == 2 ? &kRowArgonian : (a_female ? &kRowHumanF : &kRowHumanM));
    }

    struct Rod { float out, r, halfW, dx, dy, dz; };
    inline void LocalRod(const Row& a_row, int a_side, const Rod& a_d, float a_A[3], float a_B[3])
    {
        const float sx = a_side == 0 ? 1.f : -1.f;
        const float cx = sx * (a_row.x + a_d.dx);
        const float y  = a_row.front + a_d.out + a_d.dy;
        const float z  = a_row.z + a_d.dz;
        a_A[0] = cx - a_d.halfW; a_A[1] = y; a_A[2] = z;
        a_B[0] = cx + a_d.halfW; a_B[1] = y; a_B[2] = z;
    }

    constexpr bool TouchOn(bool a_was, float a_d, float a_touchU, float a_exitU)
    {
        return a_was ? (a_d <= (a_exitU > a_touchU ? a_exitU : a_touchU)) : (a_d <= a_touchU);
    }

    inline float Ease(float a_w, float a_target, float a_closeRate, float a_openRate)
    {
        if (a_w < a_target)      { a_w += a_closeRate * kDt; if (a_w > a_target) a_w = a_target; }
        else if (a_w > a_target) { a_w -= a_openRate * kDt;  if (a_w < a_target) a_w = a_target; }
        return a_w;
    }

    enum Gate : int { kGateNone = 0, kGateScene, kGateWerewolf, kGateDying, kGateDead, kGateUnconscious, kGateReanimate, kGateRecycle, kGateEssentialDown,
                      kGateBleedout, kGateSleep, kGateBlinkHold, kGateCount };
    constexpr int GateOf(bool a_werewolf, int a_life, int a_sitSleep, int a_blinkStage, bool a_scene)
    {
        return a_scene ? kGateScene
             : a_werewolf ? kGateWerewolf
             : a_life == 1 ? kGateDying
             : a_life == 2 ? kGateDead
             : a_life == 3 ? kGateUnconscious
             : a_life == 4 ? kGateReanimate
             : a_life == 5 ? kGateRecycle
             : a_life == 7 ? kGateEssentialDown
             : a_life == 8 ? kGateBleedout
             : (a_sitSleep >= 5 && a_sitSleep <= 8) ? kGateSleep
             : (a_blinkStage == 4 || a_blinkStage == 5) ? kGateBlinkHold
             : kGateNone;
    }
    constexpr const char* kGateName[kGateCount] = { "none", "scene (OStim / SexLab)", "werewolf", "dying", "dead", "unconscious", "reanimated", "recycle",
                                                    "essential down", "bleedout", "sleep", "blink hold (the engine holds her eyes shut)" };

    struct Slot {
        std::uint32_t fid        = 0;
        int           side       = 0;
        std::uint32_t mod        = 0;
        float         w          = 0.f;
        float         written    = -1.f;
        bool          on         = false;
        bool          touchedNow = false;
        bool          sensedNow  = false;
        bool          yielded    = false;
        std::uint32_t reclaims   = 0;
    };

    struct Act {
        bool  write      = false;
        float value      = 0.f;
        bool  yieldStart = false;
        bool  yieldEnd   = false;
        bool  reclaim    = false;
        bool  free       = false;
        bool  take       = false;
    };

    inline Act Step(Slot& s, float a_cur, bool a_gated, float a_closeRate, float a_openRate, bool a_shut = true)
    {
        Act a;
        const bool owned = s.written >= 0.f && std::fabs(a_cur - s.written) <= kOwnTol;
        if (a_gated) {
            if (owned && s.written != 0.f) { a.write = true; a.value = 0.f; s.written = 0.f; }
            s.w    = 0.f;
            a.free = true;
            return a;
        }
        s.w = Ease(s.w, s.touchedNow && a_shut ? 1.f : 0.f, a_closeRate, a_openRate);
        if (!owned && a_cur > kForeign) {
            a.yieldStart = !s.yielded;
            s.yielded    = true;
            s.written    = -1.f;
        } else {
            if (s.yielded) { s.yielded = false; a.yieldEnd = true; }
            if (owned) {
                if (s.w != s.written) { a.write = true; a.value = s.w; }
            } else if (s.w > 0.f) {
                a.write = true; a.value = s.w;
                a.take  = true;
                if (s.written >= 0.f) { a.reclaim = true; ++s.reclaims; }
            }
            if (a.write) s.written = a.value;
        }
        if (!s.touchedNow && s.w == 0.f) a.free = true;
        return a;
    }

    constexpr bool WantsInstant(bool a_keyOn, const Act& a) { return a_keyOn && a.write && a.take; }

    constexpr std::int32_t kMfgSpeedOnlyMode = 4;

    constexpr float kShutFinal   = 0.95f;
    constexpr float kLagSmoothed = 0.05f;
    struct CloseMeter {
        bool  on = false, wShut = false, fShut = false, said = false;
        float wMs = -1.f, fMs = -1.f, askMs = -1.f, lastMs = 0.f;
        float lagMax = 0.f, finMax = 0.f;
        int   lagFrames = 0, frames = 0;
    };

    inline void MeterAdd(CloseMeter& m, float a_ms, float a_w, float a_prev, float a_fin)
    {
        if (!m.on) return;
        ++m.frames;
        m.lastMs = a_ms;
        if (!m.wShut && a_w >= 1.f) { m.wShut = true; m.wMs = a_ms; }
        if (!(a_fin >= 0.f)) return;
        if (a_fin > m.finMax) m.finMax = a_fin;
        if (!m.fShut && a_prev > 0.f && a_prev - a_fin > kLagSmoothed) {
            ++m.lagFrames;
            if (a_prev - a_fin > m.lagMax) m.lagMax = a_prev - a_fin;
        }
        if (!m.fShut && a_fin >= kShutFinal) { m.fShut = true; m.fMs = a_ms; }
    }
}
