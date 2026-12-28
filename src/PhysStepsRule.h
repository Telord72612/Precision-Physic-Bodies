// PhysStepsRule.h - rules and helpers without a Havok body of their own
#pragma once

#include <cstdint>
#include <cstring>

namespace PhysStepsRule {

    constexpr std::uintptr_t kRvaCap     = 0x1EC8418;
    constexpr std::uintptr_t kRvaCapCplx = 0x1EC8430;
    constexpr std::uintptr_t kRvaHook    = 0x5BBAEF;
    constexpr std::uintptr_t kRvaEntry   = 0xDFB3C0;
    constexpr std::uint8_t   kHookJmp    = 0xE9;
    constexpr std::uint8_t   kHookCall   = 0xE8;
    constexpr std::uint8_t   kEntry[6]   = { 0x0F, 0x28, 0xD8, 0x0F, 0x57, 0xD2 };
    constexpr unsigned int   kMinBuild   = 1100400;
    constexpr const char*    kKeyLine    = "minPhysicsFrameRate";
    constexpr const char*    kKeyMult    = "HavokMaxTimeComplexMultiplier";
    constexpr const char*    kKeyFix     = "EnableHavokFix";
    constexpr double         kLineStd    = 1000.0;
    constexpr std::uint32_t  kCapStd     = 2;

    constexpr std::uintptr_t kRvaTimerCall = 0x5BBAB9;
    constexpr std::uintptr_t kRvaTimerFn   = 0xC42520;
    constexpr std::uintptr_t kRvaGameTime  = 0x30C3A0C;
    constexpr std::uint32_t  kCapThree     = 3;

    constexpr double         kLineTolS     = 1e-6;

    inline std::uint32_t ThreeCap(float a_g, float a_fps)
    {
        return (a_fps > 0.f && static_cast<double>(a_g) > 1.0 / static_cast<double>(a_fps) + kLineTolS) ? kCapThree : kCapStd;
    }

    struct Probe {
        bool          higgs  = false;
        unsigned int  build  = 0;
        bool          fixOk  = false;
        double        fix    = -1.0;
        std::uint8_t  hook   = 0;
        std::uint8_t  entry[6] = {};
        std::uint32_t cap    = 0;
        std::uint32_t capC   = 0;
        bool          lineOk = false;
        double        line   = 0.0;
        bool          multOk = false;
        double        mult   = 0.0;
    };

    inline const char* PreCheckFail(const Probe& a_p)
    {
        if (!a_p.higgs) return "HIGGS is absent: no interface";
        if (a_p.build < kMinBuild) return "HIGGS's build is older than 1.10.4: no settings API (slots 38 / 39)";
        if (!a_p.fixOk) return "HIGGS does not know EnableHavokFix";
        if (a_p.fix != 1.0) return "HIGGS's EnableHavokFix is not 1: its step hook is not installed";
        if (a_p.hook != kHookJmp)
            return a_p.hook == kHookCall ? "0x5BBAEF holds the game's own CALL (E8): HIGGS's step hook is not there"
                                         : "0x5BBAEF does not hold HIGGS's branch (E9): something else is there";
        if (std::memcmp(a_p.entry, kEntry, sizeof kEntry) != 0) return "0xDFB3C0's first 6 bytes differ: another mod patched the frame-time function";
        if (a_p.cap < 1 || a_p.cap > 8 || a_p.capC < 1 || a_p.capC > 8) return "a step cap reads outside 1..8";
        if (!a_p.lineOk) return "HIGGS's minPhysicsFrameRate cannot be read";
        if (!a_p.multOk) return "HIGGS's HavokMaxTimeComplexMultiplier cannot be read";
        return nullptr;
    }

    inline int PrivateSteps(float a_dt, float a_oneAboveFps, float a_threeBelowFps = 0.f)
    {
        if (a_oneAboveFps > 0.f && a_dt <= 1.f / a_oneAboveFps) return 1;
        return ThreeCap(a_dt, a_threeBelowFps) == kCapThree ? 3 : 2;
    }

    struct Port {
        virtual ~Port() = default;
        virtual std::uint32_t Cap(int a_k) = 0;
        virtual void          SetCap(int a_k, std::uint32_t a_v) = 0;
        virtual bool          Get(const char* a_key, double& a_v) = 0;
        virtual bool          Set(const char* a_key, double a_v) = 0;
    };
    struct Own {
        std::uint32_t cap  = 0;
        std::uint32_t capC = 0;
        double        line = 0.0;
        double        mult = 1.0;
    };
    struct OnOut {
        bool          ok      = false;
        const char*   fail    = nullptr;
        std::uint32_t cap0 = 0, capC0 = 0, cap1 = 0, capC1 = 0;
        bool          multSet = false;
        bool          multOk  = true;
        bool          lineOk  = false;
        bool          rbLine  = false, rbMult = false;
        double        line1 = 0.0, mult1 = 0.0;
    };

    inline OnOut TurnOn(Port& a_port, double a_line, double a_multNow)
    {
        OnOut o;
        o.cap0  = a_port.Cap(0);
        o.capC0 = a_port.Cap(1);
        a_port.SetCap(0, kCapStd);
        a_port.SetCap(1, kCapStd);
        if (a_multNow != 1.0) {
            o.multSet = true;
            o.multOk  = a_port.Set(kKeyMult, 1.0);
        }
        o.lineOk = a_port.Set(kKeyLine, a_line);
        o.cap1   = a_port.Cap(0);
        o.capC1  = a_port.Cap(1);
        o.rbLine = a_port.Get(kKeyLine, o.line1);
        o.rbMult = a_port.Get(kKeyMult, o.mult1);
        if (o.cap1 != kCapStd || o.capC1 != kCapStd) o.fail = "a step cap did not read 2 after it was written";
        else if (!o.multOk) o.fail = "HIGGS refused HavokMaxTimeComplexMultiplier 1.0";
        else if (!o.lineOk) o.fail = "HIGGS refused the new minPhysicsFrameRate";
        else if (!o.rbLine || static_cast<float>(o.line1) != static_cast<float>(a_line)) o.fail = "HIGGS's minPhysicsFrameRate did not read back as set";
        else if (!o.rbMult || o.mult1 != 1.0) o.fail = "HIGGS's HavokMaxTimeComplexMultiplier did not read back 1.0";
        o.ok = o.fail == nullptr;
        return o;
    }
    struct OffOut {
        double        line0 = 0.0;
        bool          rb0 = false;
        bool          lineOk = false, multOk = true;
        bool          multSet = false;
        std::uint32_t cap0 = 0, capC0 = 0, cap1 = 0, capC1 = 0;
        bool          capBack = false, capCBack = false;
        bool          rbLine = false, rbMult = false;
        double        line1 = 0.0, mult1 = 0.0;
    };

    inline OffOut TurnOff(Port& a_port, const Own& a_own, bool a_multSet)
    {
        OffOut b;
        b.rb0    = a_port.Get(kKeyLine, b.line0);
        b.lineOk = a_port.Set(kKeyLine, a_own.line);
        if (a_multSet) {
            b.multSet = true;
            b.multOk  = a_port.Set(kKeyMult, a_own.mult);
        }
        b.cap0  = a_port.Cap(0);
        b.capC0 = a_port.Cap(1);
        if (b.cap0 == kCapStd) {
            a_port.SetCap(0, a_own.cap);
            b.capBack = true;
        }
        if (b.capC0 == kCapStd) {
            a_port.SetCap(1, a_own.capC);
            b.capCBack = true;
        }
        b.cap1   = a_port.Cap(0);
        b.capC1  = a_port.Cap(1);
        b.rbLine = a_port.Get(kKeyLine, b.line1);
        b.rbMult = a_port.Get(kKeyMult, b.mult1);
        return b;
    }

    using TakeKeyFn = double (*)(double a_lineInHiggs);
    struct Edge {
        const char* fail   = nullptr;
        bool        pre    = false;
        bool        backed = false;
        OnOut       on;
        OffOut      back;
    };
    inline Edge EdgeOn(const Probe& a_p, Port& a_port, double a_line, Own& a_own, bool& a_haveOwn, TakeKeyFn a_takeKey)
    {
        Edge e;
        if (const char* why = PreCheckFail(a_p)) {
            e.fail = why;
            e.pre  = true;
            return e;
        }
        const double ownLine = a_takeKey(a_p.line);
        if (!a_haveOwn) {
            a_own.cap  = a_p.cap;
            a_own.capC = a_p.capC;
            a_own.line = ownLine;
            a_own.mult = a_p.mult;
            a_haveOwn  = true;
        }
        e.on = TurnOn(a_port, a_line, a_p.mult);
        if (!e.on.ok) {
            e.fail   = e.on.fail;
            e.back   = TurnOff(a_port, a_own, e.on.multSet);
            e.backed = true;
        }
        return e;
    }

    struct Window {
        std::uint32_t frames = 0;
        std::uint32_t b[5] = {};
        std::uint32_t largest = 0;
        std::uint32_t unequal = 0;
        std::uint32_t steps = 0;
        std::uint64_t dtUs = 0;
        std::uint32_t minBits = 0xFFFFFFFFu, maxBits = 0;
        std::uint32_t priv2 = 0, privOther = 0, privNone = 0;
        std::uint32_t priv3 = 0;
        std::uint32_t c3Set3 = 0, c3Set2 = 0, c3Flips = 0, c3Match = 0, c3Frames = 0;

        void Frame(std::uint32_t a_steps, std::uint32_t a_minBits, std::uint32_t a_maxBits, std::uint64_t a_dtUs, int a_priv)
        {
            ++frames;
            ++b[a_steps < 4 ? a_steps : 4];
            if (a_steps >= 4 && a_steps > largest) largest = a_steps;
            if (a_steps == 2 && a_minBits != a_maxBits) ++unequal;
            steps += a_steps;
            dtUs += a_dtUs;
            if (a_steps) {
                if (a_minBits < minBits) minBits = a_minBits;
                if (a_maxBits > maxBits) maxBits = a_maxBits;
            }
            if (a_priv & 2) ++privOther;
            else if (a_priv & 4) ++priv3;
            else if (a_priv & 1) ++priv2;
            else ++privNone;
        }

        void C3(std::uint32_t a_cap, std::uint32_t a_prev, std::uint32_t a_steps)
        {
            if (!a_cap) return;
            ++c3Frames;
            ++(a_cap == kCapThree ? c3Set3 : c3Set2);
            if (a_prev && a_prev != a_cap) ++c3Flips;
            if (a_steps == a_cap) ++c3Match;
        }
    };
}
