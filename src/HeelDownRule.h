// HeelDownRule.h - rules and helpers without a Havok body of their own
#pragma once

#include <cmath>
#include <cstdint>

namespace HeelDownRule {

    constexpr int kOffEnabled = 0xC6, kOffPowered = 0xC7, kOffRigid = 0xC8, kOffPoseUsed = 0xCA, kOffAllKeyed = 0xCB, kOffWfmMode = 0x56;
    struct Drv { bool enabled; bool powered; bool rigid; bool poseUsed; bool allKeyed; };

    constexpr bool FromBodies(const Drv& d) { return d.enabled && (d.powered || d.rigid) && !d.allKeyed; }

    constexpr bool Free(const Drv& d) { return FromBodies(d) && !d.rigid; }

    constexpr std::uint64_t kNone = ~0ull;

    constexpr std::uint64_t FileDown(bool a_saysDown, std::uint64_t a_frame) { return a_saysDown ? a_frame : kNone; }

    constexpr bool SaidDown(std::uint64_t a_downFrame, std::uint64_t a_fn) { return a_downFrame != kNone && a_downFrame + 1 >= a_fn; }

    constexpr bool AboutToGetUp(int a_knock) { return a_knock == 5; }

    enum Act : int { kToday = 0, kNothing, kTake };

    inline Act Judge(bool a_key, bool a_saidDown, const Drv& d, bool a_wasFree, int a_knock, bool a_followed, float a_z, float a_extra) {
        if (!a_key || !a_saidDown) return kToday;
        if (!a_followed || !std::isfinite(a_z + a_extra) || !FromBodies(d)) return kNothing;
        if (!d.rigid || (a_wasFree && AboutToGetUp(a_knock))) return kTake;
        return kNothing;
    }

    constexpr bool FlagStops(bool a_key, bool a_flagNow, bool a_halfAArmed) { return a_flagNow && !(a_key && a_halfAArmed); }
}
