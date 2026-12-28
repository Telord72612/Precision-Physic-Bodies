// StrandRule.h - rules and helpers without a Havok body of their own
#pragma once

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace StrandRule {

    struct Facts {
        bool there{ false };
        bool baseRace{ false };
        bool player{ false };
        bool child{ true };
        bool excluded{ true };
        bool werewolf{ true };
        bool dismembered{ true };
    };

    inline const char* Refuse(const Facts& a_her, const Facts& a_partner, bool a_part)
    {
        if (!a_her.there || !a_partner.there) return "an actor is missing";
        if (!a_her.baseRace || !a_partner.baseRace) return "an actor's record or race did not read";
        if (a_her.child || a_partner.child) return "a child (PPB's child guard) - never";
        if (a_her.excluded || a_partner.excluded) return "a child or a mannequin - never";
        if (a_her.player) return "the player is never the receiving side";
        if (a_her.werewolf || a_partner.werewolf) return "a werewolf";
        if (a_her.dismembered || a_partner.dismembered) return "a dismembered body";
        if (!a_part) return "PPB's own Havok part does not stand on her now";
        return nullptr;
    }

    enum Place : int { kVaginal = 0, kMouth = 1, kPlaces = 2 };
    enum Probe : int { kShaft = 0, kHandR = 1, kHandL = 2, kProbes = 3 };
    constexpr const char* PlaceName(int a_p) { return a_p == kMouth ? "mouth" : "vaginal"; }
    constexpr const char* ProbeName(int a_p) { return a_p == kShaft ? "shaft" : "finger"; }

    constexpr int kActOralFinger = 11;
    constexpr int ActOf(int a_probe, int a_place)
    {
        if (a_place == kVaginal) return a_probe == kShaft ? 0 : 5;
        if (a_place == kMouth) return a_probe == kShaft ? 2 : kActOralFinger;
        return -1;
    }

    struct Sight {
        std::uint32_t her{ 0 };
        int           place{ kVaginal };
        int           probe{ kShaft };
        bool          inside{ false };
        float         distU{ 1e30f };
    };
    struct Slot { std::uint32_t her{ 0 }; int place{ -1 }; };

    struct Pairs {
        Slot slot[kProbes];

        bool Any() const { for (const auto& s : slot) if (s.her) return true; return false; }
        void Forget() { for (int p = 0; p < kProbes; ++p) slot[p] = Slot{}; }

        static const Sight* Find(const Sight* a_s, int a_n, int a_probe, const Slot& a_at)
        {
            for (int i = 0; i < a_n; ++i)
                if (a_s[i].probe == a_probe && a_s[i].her == a_at.her && a_s[i].place == a_at.place) return &a_s[i];
            return nullptr;
        }
        template <class Port>
        void Step(const Sight* a_s, int a_n, float a_keepU, Port& a_port)
        {

            for (int p = 0; p < kProbes; ++p) {
                Slot& k = slot[p];
                if (!k.her) continue;
                const Sight* s   = Find(a_s, a_n, p, k);
                const char*  why = nullptr;
                if (!s) why = "it is gone (his shaft / hand, or her Havok part)";
                else if (!a_port.Gate(k.her, k.place)) why = "the actors no longer pass the gate";
                else if (!(s->inside || s->distU <= a_keepU)) why = "its tip is past the keep distance";
                if (!why) continue;
                a_port.Clear(p, k.her, k.place, why);
                k = Slot{};
            }

            for (int p = 0; p < kProbes; ++p) {
                Slot& k = slot[p];
                if (k.her) {
                    const Sight* own = Find(a_s, a_n, p, k);
                    if (own && own->inside) continue;
                }
                const Sight* best = nullptr;
                for (int i = 0; i < a_n; ++i) {
                    const Sight& s = a_s[i];
                    if (s.probe != p || !s.inside || !s.her) continue;
                    const int act = ActOf(p, s.place);
                    if (act < 0 || !a_port.Knows(act)) continue;
                    if (p != kShaft) {
                        const Slot& o = slot[p == kHandR ? kHandL : kHandR];
                        if (o.her == s.her && o.place == s.place) continue;
                    }
                    if (!best || s.distU < best->distU) best = &s;
                }
                if (!best) continue;
                const int act  = ActOf(p, best->place);
                auto      pass = a_port.Gate(best->her, best->place);
                if (!pass) continue;
                if (a_port.Set(p, pass, best->her, best->place, act)) k = Slot{ best->her, best->place };
            }
        }
    };

    struct Need { int deep{ 5 }, swipe{ 30 }; };

    inline int NeedOf(float a_v, int a_compiled)
    {
        if (!std::isfinite(a_v)) return a_compiled;
        return a_v < 0.5f ? 0 : (a_v > 1.0e6f ? 1000000 : static_cast<int>(a_v + 0.5f));
    }

    constexpr float kWindowS = 10.f;
    inline float WindowOf(float a_v) { return !std::isfinite(a_v) ? kWindowS : (a_v > 0.f ? a_v : 0.f); }

    struct SqSight {
        std::uint32_t her{ 0 };
        bool          tip{ false };
        bool          inCanal{ false };
        float         inU{ 0.f }, lenU{ 0.f };
        bool          clitTouch{ false };
        float         clitGapU{ 1e30f };
        char          clitHand{ '-' };
    };

    inline std::string SquirtText(bool a_deep, char a_hand, int a_count)
    {
        return a_deep ? "deep|shaft|-|" + std::to_string(a_count) : std::string("clitoris|fingers|") + (a_hand == 'R' || a_hand == 'L' ? a_hand : '-') + '|' + std::to_string(a_count);
    }
    struct Count {
        std::uint32_t her{ 0 };
        int           deep{ 0 }, swipe{ 0 };
        bool          atEnd{ false }, onClit{ false };
    };

    inline int CountStep(Count& c, const SqSight& s, float a_padU)
    {
        int ev = 0;
        if (c.atEnd) {
            if (!s.tip || !(s.inU >= s.lenU - a_padU)) c.atEnd = false;
        } else if (s.tip && s.inCanal && s.lenU > 0.f && s.inU >= s.lenU) {
            c.atEnd = true;
            ++c.deep;
            ev |= 1;
        }
        if (c.onClit) {
            if (!s.clitTouch && !(s.clitGapU <= a_padU)) c.onClit = false;
        } else if (s.clitTouch) {
            c.onClit = true;
            ++c.swipe;
            ev |= 2;
        }
        return ev;
    }

    struct Squirts {

        struct Rec : Count {
            std::vector<double> deepAt, swipeAt;

            void Slide(int a_ev, double a_nowS, float a_windowS)
            {
                if (!(a_windowS > 0.f)) {
                    deepAt.clear();
                    swipeAt.clear();
                    return;
                }
                const auto one = [&](std::vector<double>& a_at, bool a_add) {
                    if (a_add) a_at.push_back(a_nowS);
                    std::size_t old = 0;
                    while (old < a_at.size() && a_nowS - a_at[old] > static_cast<double>(a_windowS)) ++old;
                    a_at.erase(a_at.begin(), a_at.begin() + static_cast<std::ptrdiff_t>(old));
                    return static_cast<int>(a_at.size());
                };
                deep  = one(deepAt, (a_ev & 1) != 0);
                swipe = one(swipeAt, (a_ev & 2) != 0);
            }
        };
        std::vector<Rec> c;

        void Forget() { c.clear(); }
        Rec* Find(std::uint32_t a_her)
        {
            for (auto& v : c) if (v.her == a_her) return &v;
            return nullptr;
        }

        template <class Port>
        void Step(const SqSight& a_s, float a_padU, const Need& a_need, double a_nowS, float a_windowS, Port& a_port)
        {
            if (!a_s.her) return;
            Rec* k = Find(a_s.her);
            if (!k && !a_s.clitTouch && !(a_s.tip && a_s.inCanal)) return;
            auto pass = a_port.Gate(a_s.her, kVaginal);
            if (!pass) {
                if (k) c.erase(c.begin() + (k - c.data()));
                return;
            }
            if (!k) {
                c.emplace_back().her = a_s.her;
                k = &c.back();
            }
            const int ev = CountStep(*k, a_s, a_padU);
            if (!ev) return;
            k->Slide(ev, a_nowS, a_windowS);
            const bool fire = (a_need.deep > 0 && k->deep >= a_need.deep) || (a_need.swipe > 0 && k->swipe >= a_need.swipe);
            const int  d = k->deep, w = k->swipe;
            bool       sent = false;
            if (fire) {
                const bool byDeep = a_need.deep > 0 && d >= a_need.deep;
                sent = a_port.Squirt(pass, SquirtText(byDeep, a_s.clitTouch ? a_s.clitHand : '-', byDeep ? d : w));
                k->deep = k->swipe = 0;
                k->deepAt.clear();
                k->swipeAt.clear();
            }
            a_port.Counted(a_s.her, d, w, fire, sent);
        }
    };

    // ── geometry ──
    inline float SegPoint(const float a[3], const float b[3], const float p[3])
    {
        float ab[3], ap[3], d2 = 0.f, t = 0.f;
        for (int i = 0; i < 3; ++i) { ab[i] = b[i] - a[i]; ap[i] = p[i] - a[i]; d2 += ab[i] * ab[i]; t += ab[i] * ap[i]; }
        t = d2 > 1e-12f ? t / d2 : 0.f;
        t = t < 0.f ? 0.f : (t > 1.f ? 1.f : t);
        float s = 0.f;
        for (int i = 0; i < 3; ++i) { const float e = a[i] + ab[i] * t - p[i]; s += e * e; }
        return std::sqrt(s);
    }

    inline bool InMouth(const float a_e0[3], const float a_e1[3], float a_er, const float a_d0[3], const float a_d1[3], float a_dr, const float a_tip[3])
    {
        float m0[3], m1[3];
        for (int i = 0; i < 3; ++i) { m0[i] = 0.5f * (a_e0[i] + a_e1[i]); m1[i] = 0.5f * (a_d0[i] + a_d1[i]); }
        return SegPoint(a_e0, a_e1, a_tip) <= a_er || SegPoint(a_d0, a_d1, a_tip) <= a_dr || SegPoint(m0, m1, a_tip) <= (a_er < a_dr ? a_er : a_dr);
    }

    inline bool AtMouthBack(const float a_d0[3], const float a_d1[3], float a_dr, const float a_tip[3]) { return SegPoint(a_d0, a_d1, a_tip) <= a_dr; }

    inline float CapBoxGap(const float a[3], const float b[3], float r, const float c[3], const float R[9], const float h[3])
    {
        float best = 1e30f;
        for (int k = 0; k <= 8; ++k) {
            const float t = static_cast<float>(k) / 8.f;
            float       d[3], s = 0.f;
            for (int i = 0; i < 3; ++i) d[i] = a[i] + (b[i] - a[i]) * t - c[i];
            for (int j = 0; j < 3; ++j) {
                const float l = std::fabs(R[j] * d[0] + R[3 + j] * d[1] + R[6 + j] * d[2]) - h[j];
                if (l > 0.f) s += l * l;
            }
            const float g = std::sqrt(s) - r;
            if (g < best) best = g;
        }
        return best > 0.f ? best : 0.f;
    }
}
