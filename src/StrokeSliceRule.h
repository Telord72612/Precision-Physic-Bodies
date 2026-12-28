// StrokeSliceRule.h - rules and helpers without a Havok body of their own
#pragma once

#include "StrandRule.h"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace StrokeSliceRule {

    constexpr float kSliceS    = 5.f;
    constexpr float kSliceMinS = 0.25f;
    constexpr float kSliceMaxS = 3600.f;

    inline bool  OnOf(float a_v) { return std::isfinite(a_v) ? a_v >= 0.5f : true; }
    inline float SliceOf(float a_v) { return !std::isfinite(a_v) ? kSliceS : (a_v < kSliceMinS ? kSliceMinS : (a_v > kSliceMaxS ? kSliceMaxS : a_v)); }

    inline double DtOf(float a_dt) { return std::isfinite(a_dt) && a_dt > 0.f ? static_cast<double>(a_dt) : 0.0; }

    inline char HandOf(int a_ev, char a_clitHand)
    {
        if (a_ev & 2) return a_clitHand == 'R' || a_clitHand == 'L' ? a_clitHand : '-';
        return '-';
    }

    inline std::string Text(int a_clit, int a_deep, char a_hand)
    {
        return std::to_string(a_clit) + '|' + std::to_string(a_deep) + '|' + (a_hand == 'R' || a_hand == 'L' ? a_hand : '-');
    }

    struct Slice {
        std::uint32_t her{ 0 };
        int           clit{ 0 }, deep{ 0 };
        char          hand{ '-' };
        double        openS{ 0.0 };
    };
    struct Book {
        std::vector<Slice> s;

        bool   Any() const { return !s.empty(); }
        int    Open() const { return static_cast<int>(s.size()); }
        void   Forget() { s.clear(); }
        Slice* Find(std::uint32_t a_her)
        {
            for (auto& v : s) if (v.her == a_her) return &v;
            return nullptr;
        }

        bool Take(std::uint32_t a_her, Slice& a_out)
        {
            for (std::size_t i = 0; i < s.size(); ++i)
                if (s[i].her == a_her) {
                    a_out = s[i];
                    s.erase(s.begin() + static_cast<std::ptrdiff_t>(i));
                    return true;
                }
            return false;
        }

        bool Add(std::uint32_t a_her, int a_ev, char a_clitHand, double a_nowS)
        {
            if (!a_her || !(a_ev & 3)) return false;
            Slice*     k      = Find(a_her);
            const bool opened = k == nullptr;
            if (opened) {
                s.push_back(Slice{ a_her, 0, 0, '-', a_nowS });
                k = &s.back();
            }
            if (a_ev & 2) ++k->clit;
            if (a_ev & 1) ++k->deep;
            k->hand = HandOf(a_ev, a_clitHand);
            return opened;
        }

        template <class F>
        int Due(double a_nowS, double a_lenS, F&& a_tell)
        {
            int n = 0;
            for (std::size_t i = 0; i < s.size();) {
                if (a_nowS - s[i].openS >= a_lenS) {
                    const Slice v = s[i];
                    s.erase(s.begin() + static_cast<std::ptrdiff_t>(i));
                    ++n;
                    if (v.clit + v.deep > 0) a_tell(v);
                } else
                    ++i;
            }
            return n;
        }
    };

    struct Strokes {
        std::vector<StrandRule::Count> c;
        Book                           book;

        bool Any() const { return !c.empty() || book.Any(); }
        void Forget()
        {
            c.clear();
            book.Forget();
        }
        StrandRule::Count* Find(std::uint32_t a_her)
        {
            for (auto& v : c) if (v.her == a_her) return &v;
            return nullptr;
        }

        template <class Port>
        void Step(const StrandRule::SqSight& a_s, float a_padU, double a_nowS, Port& a_port)
        {
            if (!a_s.her) return;
            StrandRule::Count* k = Find(a_s.her);
            if (!k && !a_s.clitTouch && !(a_s.tip && a_s.inCanal)) return;
            if (!a_port.Gate(a_s.her)) {
                if (k) c.erase(c.begin() + (k - c.data()));
                Slice v;
                if (book.Take(a_s.her, v)) a_port.Dropped(v, "the squirt's gate refused her (the child guard, her record or race, a werewolf, a dismembered body, her Havok opening)");
                return;
            }
            if (!k) {
                c.push_back(StrandRule::Count{ a_s.her });
                k = &c.back();
            }
            const int ev = StrandRule::CountStep(*k, a_s, a_padU);
            if (!ev) return;
            const bool opened = book.Add(a_s.her, ev, a_s.clitHand, a_nowS);
            a_port.Counted(a_s.her, ev, *book.Find(a_s.her), opened);
        }
    };
}
