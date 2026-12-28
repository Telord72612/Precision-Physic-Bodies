// FluidRule.h - rules and helpers without a Havok body of their own
#pragma once

#include <cmath>
#include <cstdint>

namespace FluidRule {
    inline constexpr std::uint64_t kKeepMs = 1500;

    struct Place {
        std::uint32_t her    = 0;
        int           area   = 0;
        char          side   = 'C';
        bool          inside = false;
    };
    struct Life {
        bool          live = false;
        bool          told = false;
        Place         at;
        std::uint64_t no = 0;
        std::uint64_t fire = 0;
        int           spurt = 0;
        std::uint64_t bornMs = 0, toldMs = 0;
    };

    template <class T, int N>
    T* Land(T (&t)[N], const Place& a_at, std::uint64_t a_fire, int a_spurt, std::uint64_t a_now, std::uint64_t& a_no)
    {
        int n = N;
        while (n > 0 && !t[n - 1].live) --n;
        if (n == N) return nullptr;
        T& l     = t[n];
        l        = T{};
        l.live   = true;
        l.at     = a_at;
        l.no     = ++a_no;
        l.fire   = a_fire;
        l.spurt  = a_spurt;
        l.bornMs = a_now;
        return &l;
    }
    template <class T, int N>
    void Pack(T (&t)[N])
    {
        int n = 0;
        for (int i = 0; i < N; ++i) {
            if (!t[i].live) continue;
            if (i != n) { t[n] = t[i]; t[i] = T{}; }
            ++n;
        }
    }

    enum Act : int { kNothing = 0, kStart, kContinue, kEnd, kForget };
    struct Now {
        bool          adult = false;
        bool          on    = false;
        bool          here  = false;
        std::uint64_t ms    = 0;
    };
    inline Act Step(Life& l, const Now& n, const char*& o_why)
    {
        o_why = "";
        if (!l.live) return kNothing;
        if (!n.adult) o_why = "age";
        else if (!n.on) o_why = "off";
        else if (!n.here) o_why = "gone";
        else if (l.told && n.ms - l.toldMs >= kKeepMs) o_why = "done";
        if (*o_why) {
            l.live = false;
            return l.told ? kEnd : kForget;
        }
        if (l.told) return kContinue;
        l.told   = true;
        l.toldMs = n.ms;
        return kStart;
    }

    inline bool AreaFits(int a_event, int a_capsule) { return a_event == a_capsule || (a_event == 4 && a_capsule == 5); }
    struct Choice {
        int   area = 0;
        int   side = 0;
        bool  opening = false;
        float best[2] = { 1e30f, 1e30f };
        bool  any[2]  = { false, false };
        bool See(float a_gap, int a_area, int a_side, bool a_openPlace, bool a_inner, int& o_tier)
        {
            if (!std::isfinite(a_gap) || a_inner || (a_openPlace && !opening)) return false;
            const bool in = AreaFits(area, a_area) && (side == 0 || a_side == side);
            if (!in && side != 0 && a_side != 0 && a_side != side) return false;
            o_tier = in ? 0 : 1;
            if (!(a_gap < best[o_tier])) return false;
            best[o_tier] = a_gap;
            any[o_tier]  = true;
            return true;
        }
        int Tier() const { return any[0] ? 0 : any[1] ? 1 : -1; }
    };
}
