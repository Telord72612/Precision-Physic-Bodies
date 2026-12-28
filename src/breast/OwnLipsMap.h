// OwnLipsMap.h - rules and helpers without a Havok body of their own
#pragma once

#include "OwnSkinMap.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace PpbBreast::OwnLipsMap {

    inline constexpr int kLipBones = 12;
    inline constexpr int kGrid     = 2048;
    struct LipPt {
        std::uint16_t v;
        std::uint16_t u, w;
        std::uint8_t  n;
        std::uint8_t  b[3];
        double        x[3];
    };
    struct LipTopo {
        const char*  key;
        int          n, ntri;
        const LipPt* pts;
        int          count;
    };

    struct LipCheekPt {
        std::uint16_t v;
        std::uint16_t u, w;
        std::uint8_t  s;
        double        xU, xD;
    };

}

#include "OwnLipsTables.inc"
#include "OwnLipsTablesV2.inc"
#include "OwnLipsTablesV3.inc"
#include "OwnLipsTablesV4.inc"
#include "OwnLipsTablesV4C.inc"
#include "OwnLipsTablesV4O.inc"
#include "OwnLipsTablesV4T.inc"
#include "OwnLipsTablesV4F.inc"
#include "OwnLipsTablesV4Q.inc"
#include "OwnLipsTablesV4W1.inc"
#include "OwnLipsTablesV4W2.inc"
#include "OwnLipsTablesV4W2S.inc"
#include "OwnLipsTablesV4W3.inc"
#include "OwnLipsTablesV4W3S.inc"

namespace PpbBreast::OwnLipsMap {

    inline bool g_lipV2 = false;

    inline bool g_lipV3 = false;

    inline bool g_lipV4 = false;

    inline bool g_lipCorner = false;

    inline bool g_lipFade = false;

    inline int g_lipFadeW = 0;
    inline const float* Rest(int a_k) { return g_lipV4 ? TablesV4::kRest[a_k] : (g_lipV3 ? TablesV3::kRest[a_k] : (g_lipV2 ? TablesV2::kRest[a_k] : Tables::kRest[a_k])); }
    inline const LipTopo* Topos(int* a_n) {
        if (g_lipV4 && g_lipCorner && g_lipFade && g_lipFadeW == 3) { *a_n = static_cast<int>(sizeof(TablesV4W3::kTopos) / sizeof(TablesV4W3::kTopos[0])); return TablesV4W3::kTopos; }
        if (g_lipV4 && g_lipCorner && g_lipFade && g_lipFadeW == 2) { *a_n = static_cast<int>(sizeof(TablesV4W2::kTopos) / sizeof(TablesV4W2::kTopos[0])); return TablesV4W2::kTopos; }
        if (g_lipV4 && g_lipCorner && g_lipFade && g_lipFadeW == 1) { *a_n = static_cast<int>(sizeof(TablesV4W1::kTopos) / sizeof(TablesV4W1::kTopos[0])); return TablesV4W1::kTopos; }
        if (g_lipV4 && g_lipCorner && g_lipFade) { *a_n = static_cast<int>(sizeof(TablesV4F::kTopos) / sizeof(TablesV4F::kTopos[0])); return TablesV4F::kTopos; }
        if (g_lipV4 && g_lipCorner) { *a_n = static_cast<int>(sizeof(TablesV4C::kTopos) / sizeof(TablesV4C::kTopos[0])); return TablesV4C::kTopos; }
        if (g_lipV4) { *a_n = static_cast<int>(sizeof(TablesV4::kTopos) / sizeof(TablesV4::kTopos[0])); return TablesV4::kTopos; }
        if (g_lipV3) { *a_n = static_cast<int>(sizeof(TablesV3::kTopos) / sizeof(TablesV3::kTopos[0])); return TablesV3::kTopos; }
        if (g_lipV2) { *a_n = static_cast<int>(sizeof(TablesV2::kTopos) / sizeof(TablesV2::kTopos[0])); return TablesV2::kTopos; }
        *a_n = static_cast<int>(sizeof(Tables::kTopos) / sizeof(Tables::kTopos[0]));
        return Tables::kTopos;
    }

    inline const LipTopo* FindTopo(int a_n, const std::uint8_t* a_vdata, int a_stride, int a_uvOff, int* a_badUv) {
        if (a_badUv) *a_badUv = 0;
        if (!a_vdata || a_stride <= 0 || a_uvOff < 0 || a_uvOff + 4 > a_stride) return nullptr;
        int                  nt = 0;
        const LipTopo* const tt = Topos(&nt);
        for (int ti = 0; ti < nt; ++ti) {
            const LipTopo& t = tt[ti];
            if (t.n != a_n) continue;
            int bad = 0;
            for (int i = 0; i < t.count; ++i) {
                if (t.pts[i].v >= a_n) { ++bad; continue; }
                const std::uint8_t* p = a_vdata + static_cast<std::size_t>(t.pts[i].v) * a_stride + a_uvOff;
                std::uint16_t       u = 0, w = 0;
                std::memcpy(&u, p, 2);
                std::memcpy(&w, p + 2, 2);
                bad += (u != t.pts[i].u || w != t.pts[i].w) ? 1 : 0;
            }
            if (a_badUv) *a_badUv = bad;
            return bad == 0 ? &t : nullptr;
        }
        return nullptr;
    }

    struct LipStats {
        int    pts{ 0 };
        int    edited{ 0 };
        int    noHead{ 0 };
        int    withOthers{ 0 };
        int    maxInfl{ 0 };
        int    per[5]{};
        int    perBone[kLipBones]{};
        int    droppedTiny{ 0 };
        double gridErrMax{ 0.0 };
        double oldSumErrMax{ 0.0 };
        int    sumNot1{ 0 };
        double shareMax{ 0.0 }, shareMean{ 0.0 };
    };

    inline const char* CombineLips(const LipTopo& a_tp, const OwnSkinMap::Target& a_t, int a_head, std::uint8_t* a_scratch, std::uint8_t* a_edited, LipStats& st) {
        namespace SM = OwnSkinMap;
        st     = LipStats{};
        st.pts = a_tp.count;
        if (!a_t.vdata || !a_scratch || !a_edited || a_t.n <= 0 || a_t.stride <= 0 || a_t.skinOff < 0 || a_t.skinOff + 12 > a_t.stride) return "her vertex layout cannot hold a skin record";
        if (a_head < 0 || a_head >= a_t.nb) return "her skin has no NPC Head bone";
        if (a_t.nb + kLipBones > 255) return "her bones + 12 would pass 255 (a point names its bones with one byte)";
        std::memset(a_edited, 0, static_cast<std::size_t>(a_t.n));
        double shareSum = 0.0;
        int    shareN   = 0;
        for (int i = 0; i < a_tp.count; ++i) {
            const LipPt& p = a_tp.pts[i];
            if (p.v >= a_t.n) return "the lip table names a point past her points";
            if (p.n < 1 || p.n > 3) return "the lip table holds a point with no entry";
            const std::uint8_t* rec = a_t.vdata + static_cast<std::size_t>(p.v) * a_t.stride + a_t.skinOff;

            double h = 0.0, s0 = 0.0;
            int    id[8]{};
            double w[8]{};
            int    m = 0;
            for (int q = 0; q < 4; ++q) {
                std::uint16_t hb = 0;
                std::memcpy(&hb, rec + 2 * q, 2);
                const double hv = SM::HalfToDouble(hb);
                if (!(hv > 0.0)) continue;
                const int b = rec[8 + q];
                if (b >= a_t.nb) return "a lip point names a bone past her skin's";
                s0 += hv;
                if (b == a_head) { h += hv; continue; }
                bool merged = false;
                for (int j = 0; j < m && !merged; ++j)
                    if (id[j] == b) { w[j] += hv; merged = true; }
                if (!merged) { id[m] = b; w[m] = hv; ++m; }
            }
            st.oldSumErrMax = (std::max)(st.oldSumErrMax, std::fabs(s0 - 1.0));
            if (!(h > 0.0)) { ++st.noHead; continue; }
            if (m) ++st.withOthers;
            double share = 0.0;
            for (int j = 0; j < p.n; ++j) share += p.x[j];
            if (share > 1.0) share = 1.0;
            shareSum += share;
            ++shareN;
            st.shareMax = (std::max)(st.shareMax, share);

            const int nOther = m;
            if (h * (1.0 - share) > 0.0) { id[m] = a_head; w[m] = h * (1.0 - share); ++m; }
            for (int j = 0; j < p.n; ++j) {
                if (!(p.x[j] > 0.0)) continue;
                id[m] = a_t.nb + p.b[j];
                w[m]  = h * p.x[j];
                ++m;
            }
            (void)nOther;

            double tot = 0.0;
            for (int j = 0; j < m; ++j) tot += w[j];
            if (!(tot > 0.0)) return "a lip point's weights add to nothing";
            int    units[8]{};
            double frac[8]{};
            int    used = 0;
            for (int j = 0; j < m; ++j) {
                const double x = w[j] / tot * kGrid;
                units[j]       = static_cast<int>(std::floor(x));
                frac[j]        = x - units[j];
                used += units[j];
            }
            for (int left = kGrid - used; left > 0; --left) {
                int best = -1;
                for (int j = 0; j < m; ++j)
                    if (best < 0 || frac[j] > frac[best] || (frac[j] == frac[best] && id[j] < id[best])) best = j;
                ++units[best];
                frac[best] = -1.0;
            }
            struct E { int units, id; };
            E   e[8];
            int ne = 0;
            for (int j = 0; j < m; ++j) {
                st.gridErrMax = (std::max)(st.gridErrMax, std::fabs(static_cast<double>(units[j]) / kGrid - w[j]));
                if (units[j] <= 0) { ++st.droppedTiny; continue; }
                e[ne++] = { units[j], id[j] };
            }
            if (ne > 4) return "a lip point would carry more than 4 bones";
            std::stable_sort(e, e + ne, [](const E& a, const E& b) { return a.units > b.units || (a.units == b.units && a.id < b.id); });
            std::uint8_t out[12]{};
            int          sumU = 0;
            for (int j = 0; j < ne; ++j) {
                const std::uint16_t hb = SM::DoubleToHalf(static_cast<double>(e[j].units) / kGrid);
                if (SM::HalfToDouble(hb) * kGrid != static_cast<double>(e[j].units)) return "a gridded weight is not a half exactly (cannot happen)";
                std::memcpy(out + 2 * j, &hb, 2);
                out[8 + j] = static_cast<std::uint8_t>(e[j].id);
                sumU += e[j].units;
            }
            if (sumU != kGrid) ++st.sumNot1;
            std::uint8_t* dst = a_scratch + static_cast<std::size_t>(p.v) * a_t.stride + a_t.skinOff;
            if (std::memcmp(dst, out, 12) != 0) {
                std::memcpy(dst, out, 12);
                a_edited[p.v] = 1;
                ++st.edited;
            }
            st.maxInfl = (std::max)(st.maxInfl, ne);
            ++st.per[ne];
            for (int j = 0; j < ne; ++j)
                if (e[j].id >= a_t.nb) ++st.perBone[e[j].id - a_t.nb];
        }
        st.shareMean = shareN ? shareSum / shareN : 0.0;
        if (st.sumNot1) return "a written point's halves do not add to 1 (cannot happen)";
        return nullptr;
    }

    inline void LipBoneRecord(int a_k, const std::uint8_t a_headRec[0x70], std::uint8_t a_out[0x70]) {
        std::memcpy(a_out, a_headRec, 0x70);
        const float* r = Rest(a_k);
        float        t[3], c[3], x[3];
        std::memcpy(t, a_out + 0x24, 12);
        std::memcpy(c, a_out + 0x34, 12);
        std::memcpy(x, a_out + 0x44, 12);
        for (int i = 0; i < 3; ++i) {
            t[i] = static_cast<float>(static_cast<double>(t[i]) - r[i]);
            c[i] = static_cast<float>(static_cast<double>(c[i]) - r[i]);
            x[i] = static_cast<float>(static_cast<double>(x[i]) - r[i]);
        }
        std::memcpy(a_out + 0x24, t, 12);
        std::memcpy(a_out + 0x34, c, 12);
        std::memcpy(a_out + 0x44, x, 12);
        std::memset(a_out + 0x60, 0, 0x10);
    }

    struct LipCap {
        bool  ok{ false };
        float a[3]{}, b[3]{}, r{ 0.f };
    };

    inline constexpr int kLipSlots       = 16;
    inline constexpr int kLipSlotFinger0 = 0, kLipSlotMouth = 8, kLipSlotWand0 = 9, kLipSlotWeapon0 = 11, kLipSlotObject0 = 13;
    struct LipProbe {
        float a[3]{}, b[3]{}, r{ 0.f };
        int   src{ 0 };
        int   id{ -1 };
    };

    inline constexpr const char* kLipSlotName[kLipSlots] = { "R0", "R1", "R2", "R3", "L0", "L1", "L2", "L3", "mouth", "wand0", "wand1", "weaponR", "weaponL",
                                                             "objectR", "objectL", "slot15" };
    inline const char* LipSlotName(int a_s) { return (a_s >= 0 && a_s < kLipSlots) ? kLipSlotName[a_s] : "?"; }

    inline float SegSeg(const float p1[3], const float q1[3], const float p2[3], const float q2[3], float c1[3], float c2[3]) {
        double d1[3], d2[3], r[3];
        for (int i = 0; i < 3; ++i) { d1[i] = q1[i] - p1[i]; d2[i] = q2[i] - p2[i]; r[i] = p1[i] - p2[i]; }
        const double A = d1[0] * d1[0] + d1[1] * d1[1] + d1[2] * d1[2];
        const double E = d2[0] * d2[0] + d2[1] * d2[1] + d2[2] * d2[2];
        const double F = d2[0] * r[0] + d2[1] * r[1] + d2[2] * r[2];
        double       s = 0.0, t = 0.0;
        auto         cl = [](double v) { return v < 0.0 ? 0.0 : (v > 1.0 ? 1.0 : v); };
        if (A <= 1e-12 && E <= 1e-12) {
        } else if (A <= 1e-12) {
            t = cl(F / E);
        } else {
            const double C = d1[0] * r[0] + d1[1] * r[1] + d1[2] * r[2];
            if (E <= 1e-12) {
                s = cl(-C / A);
            } else {
                const double B   = d1[0] * d2[0] + d1[1] * d2[1] + d1[2] * d2[2];
                const double den = A * E - B * B;
                s                = den > 1e-12 ? cl((B * F - C * E) / den) : 0.0;
                t                = (B * s + F) / E;
                if (t < 0.0) { t = 0.0; s = cl(-C / A); }
                else if (t > 1.0) { t = 1.0; s = cl((B - C) / A); }
            }
        }
        double dd = 0.0;
        for (int i = 0; i < 3; ++i) {
            c1[i] = static_cast<float>(p1[i] + d1[i] * s);
            c2[i] = static_cast<float>(p2[i] + d2[i] * t);
            const double x = (p1[i] + d1[i] * s) - (p2[i] + d2[i] * t);
            dd += x * x;
        }
        return static_cast<float>(std::sqrt(dd));
    }

    inline void LipPush(const LipCap* a_caps, const LipProbe* a_pr, int a_np, float a_out[kLipBones][3], int a_src[kLipBones], float a_pen[kLipBones]) {
        for (int k = 0; k < kLipBones; ++k) {
            a_out[k][0] = a_out[k][1] = a_out[k][2] = 0.f;
            a_src[k] = -1;
            a_pen[k] = 0.f;
            const LipCap& c = a_caps[k];
            if (!c.ok) continue;
            const bool upper = Tables::kRow[k] == 0;
            float      best  = 0.f;
            for (int i = 0; i < a_np; ++i) {
                const LipProbe& p = a_pr[i];
                float           cc[3], cp[3];
                const float     d   = SegSeg(c.a, c.b, p.a, p.b, cc, cp);
                const float     pen = c.r + p.r - d;
                if (!(pen > 0.f)) continue;
                float u[3] = { 0.f, 0.f, upper ? 1.f : -1.f };
                if (d > 1e-5f)
                    for (int j = 0; j < 3; ++j) u[j] = (cc[j] - cp[j]) / d;
                float D[3] = { u[0] * pen, u[1] * pen, u[2] * pen };
                if (D[1] > 0.f) D[1] = 0.f;
                if (upper ? D[2] < 0.f : D[2] > 0.f) D[2] = 0.f;
                const float len = std::sqrt(D[0] * D[0] + D[1] * D[1] + D[2] * D[2]);
                if (len > best) {
                    best = len;
                    for (int j = 0; j < 3; ++j) a_out[k][j] = D[j];
                    a_src[k] = p.src;
                    a_pen[k] = pen;
                }
            }
        }
    }

    inline void LipEase(float a_cur[kLipBones][3], const float a_tgt[kLipBones][3], float a_dtS, float a_riseMs, float a_fallMs, bool a_rest[kLipBones]) {
        for (int k = 0; k < kLipBones; ++k) {
            const float* t   = a_tgt[k];
            float*       x   = a_cur[k];
            const float  lt  = t[0] * t[0] + t[1] * t[1] + t[2] * t[2];
            const float  lx  = x[0] * x[0] + x[1] * x[1] + x[2] * x[2];
            const float  tau = (lt > lx ? a_riseMs : a_fallMs) * 0.001f;
            const float  g   = (tau > 0.f && a_dtS > 0.f) ? 1.f - std::exp(-a_dtS / tau) : 1.f;
            for (int j = 0; j < 3; ++j) x[j] += (t[j] - x[j]) * g;
            const bool zero = t[0] == 0.f && t[1] == 0.f && t[2] == 0.f;
            if (zero && x[0] * x[0] + x[1] * x[1] + x[2] * x[2] < 1e-6f) x[0] = x[1] = x[2] = 0.f;
            a_rest[k] = x[0] == 0.f && x[1] == 0.f && x[2] == 0.f;
        }
    }

    struct LipDriveState {
        float cur[kLipBones][3]{};
        bool  off[kLipBones]{};
    };
    inline int LipDriveStep(LipDriveState& a_s, const LipCap* a_caps, const LipProbe* a_pr, int a_np, float a_dtS, float a_riseMs, float a_fallMs,
                            bool a_write[kLipBones], int a_src[kLipBones], float a_pen[kLipBones]) {
        float tgt[kLipBones][3];
        bool  rest[kLipBones];
        LipPush(a_caps, a_pr, a_np, tgt, a_src, a_pen);
        LipEase(a_s.cur, tgt, a_dtS, a_riseMs, a_fallMs, rest);
        int n = 0;
        for (int k = 0; k < kLipBones; ++k) {
            a_write[k]  = !rest[k] || a_s.off[k];
            a_s.off[k]  = !rest[k];
            n          += a_write[k] ? 1 : 0;
        }
        return n;
    }

    inline float LowerDown(const float a_cur[kLipBones][3]) {
        float d = 0.f;
        for (int k = 0; k < kLipBones; ++k)
            if (Tables::kRow[k] == 1 && -a_cur[k][2] > d) d = -a_cur[k][2];
        return d;
    }

    inline float OpenOf(float a_d, float a_halfU, float a_fullU) {
        if (!(a_d > 0.f)) return 0.f;
        const float h = a_halfU > 0.f ? a_halfU : 0.f;
        float       a = 1.f;
        if (h > 0.f && a_d < h) a = 0.5f * a_d / h;
        else if (a_fullU > h && a_d < a_fullU) a = 0.5f + 0.5f * (a_d - h) / (a_fullU - h);
        return a > 1.f ? 1.f : a;
    }

    inline float OpenHold(float a_prev, float a_want, bool a_hold) { return a_want >= a_prev ? a_want : (a_hold ? a_prev : a_want); }

    inline float OpenOfMorph(float a_oh, float a_aah, float a_ohMax, float a_aahMax) {
        float s = 0.f;
        int   n = 0;
        if (a_ohMax > 0.f) { s += a_oh / a_ohMax; ++n; }
        if (a_aahMax > 0.f) { s += a_aah / a_aahMax; ++n; }
        if (!n) return 0.f;
        const float a = s / static_cast<float>(n);
        return a > 1.f ? 1.f : (a > 0.f ? a : 0.f);
    }

    struct LipV2State {
        bool  inC[kLipBones]{};
        float ne[kLipBones][3]{};
        float c0[kLipBones][3]{};

        float rd0[kLipBones][3]{};
        bool  fol[kLipBones]{};

        bool  inP[kLipBones][kLipSlots]{};
        float neP[kLipBones][kLipSlots][3]{};
        float c0P[kLipBones][kLipSlots][3]{};
    };
    inline void LipPushV2(const LipCap* a_caps, const LipProbe* a_pr, int a_np, LipV2State& a_st, float a_fwd, float a_nb, float a_out[kLipBones][3], int a_src[kLipBones],
                          float a_pen[kLipBones]) {
        float m[kLipBones];
        for (int k = 0; k < kLipBones; ++k) {
            a_out[k][0] = a_out[k][1] = a_out[k][2] = 0.f;
            a_src[k] = -1;
            a_pen[k] = 0.f;
            m[k]     = 0.f;
            const LipCap& c = a_caps[k];
            if (!c.ok) { a_st.inC[k] = false; continue; }
            const bool upper = Tables::kRow[k] == 0;
            float      best = 0.f, bestN[3]{}, bestC[3]{};
            int        bestSrc = -1;
            bool       any = false;
            for (int i = 0; i < a_np; ++i) {
                const LipProbe& p = a_pr[i];
                float           cc[3], cp[3];
                const float     d    = SegSeg(c.a, c.b, p.a, p.b, cc, cp);
                const float     reach = c.r + p.r;
                float           v[3] = { cp[0] - cc[0], cp[1] - cc[1], cp[2] - cc[2] };
                float           depth = 0.f, nn[3];
                if (a_st.inC[k]) {
                    const float w0[3] = { cp[0] - a_st.c0[k][0], cp[1] - a_st.c0[k][1], cp[2] - a_st.c0[k][2] };
                    const float along = w0[0] * a_st.ne[k][0] + w0[1] * a_st.ne[k][1] + w0[2] * a_st.ne[k][2];
                    float       side[3] = { w0[0] - a_st.ne[k][0] * along, w0[1] - a_st.ne[k][1] * along, w0[2] - a_st.ne[k][2] * along };
                    const float sl = std::sqrt(side[0] * side[0] + side[1] * side[1] + side[2] * side[2]);
                    if (!(d < reach) && !(sl < reach && along < reach)) continue;
                    depth = reach - (along < -reach ? -reach : along);
                    for (int j = 0; j < 3; ++j) nn[j] = a_st.ne[k][j];
                } else {
                    if (!(d < reach)) continue;
                    depth = reach - d;
                    if (d > 1e-5f) for (int j = 0; j < 3; ++j) nn[j] = v[j] / d;
                    else { nn[0] = 0.f; nn[1] = 0.f; nn[2] = upper ? -1.f : 1.f; }
                }
                if (!(depth > 0.f)) continue;
                if (!any || depth > best) {
                    best    = depth;
                    bestSrc = p.src;
                    for (int j = 0; j < 3; ++j) { bestN[j] = nn[j]; bestC[j] = cc[j]; }
                    any = true;
                }
            }
            if (!any) { a_st.inC[k] = false; continue; }
            if (!a_st.inC[k]) {
                a_st.inC[k] = true;
                for (int j = 0; j < 3; ++j) { a_st.ne[k][j] = bestN[j]; a_st.c0[k][j] = bestC[j]; }
            }
            const float P[3] = { -a_st.ne[k][0] * best, -a_st.ne[k][1] * best, -a_st.ne[k][2] * best };
            const float open = upper ? (P[2] > 0.f ? P[2] : 0.f) : (P[2] < 0.f ? -P[2] : 0.f);
            m[k]      = std::sqrt(P[1] * P[1] + open * open);
            a_src[k]  = bestSrc;
            a_pen[k]  = best;
        }
        for (int k = 0; k < kLipBones; ++k) {
            float mk = m[k];
            const int lo = Tables::kRow[k] == 0 ? 0 : 6, hi = lo + 5;
            if (k > lo && a_nb * m[k - 1] > mk) mk = a_nb * m[k - 1];
            if (k < hi && a_nb * m[k + 1] > mk) mk = a_nb * m[k + 1];
            if (!(mk > 0.f)) continue;
            const bool upper = Tables::kRow[k] == 0;
            a_out[k][0] = 0.f;
            a_out[k][1] = a_fwd * mk;
            a_out[k][2] = upper ? mk : -mk;
        }
    }

    inline int LipDriveStepV2(LipDriveState& a_s, LipV2State& a_v, const LipCap* a_caps, const LipProbe* a_pr, int a_np, float a_dtS, float a_riseMs, float a_fallMs, float a_fwd,
                              float a_nb, bool a_write[kLipBones], int a_src[kLipBones], float a_pen[kLipBones]) {
        float tgt[kLipBones][3];
        bool  rest[kLipBones];
        LipPushV2(a_caps, a_pr, a_np, a_v, a_fwd, a_nb, tgt, a_src, a_pen);
        LipEase(a_s.cur, tgt, a_dtS, a_riseMs, a_fallMs, rest);
        int n = 0;
        for (int k = 0; k < kLipBones; ++k) {
            a_write[k]  = !rest[k] || a_s.off[k];
            a_s.off[k]  = !rest[k];
            n          += a_write[k] ? 1 : 0;
        }
        return n;
    }

    inline float ApproachD(const LipProbe* a_pr, int a_np, const float a_O[3], int a_skipSrc) {
        float best = 1e30f;
        for (int i = 0; i < a_np; ++i) {
            const LipProbe& p = a_pr[i];
            if (p.src == a_skipSrc) continue;
            float cp[3], co[3];
            const float d = SegSeg(p.a, p.b, a_O, a_O, cp, co);
            if (!(cp[1] >= a_O[1] - 3.f) || !(std::fabs(cp[0] - a_O[0]) <= 3.f) || !(std::fabs(cp[2] - a_O[2]) <= 2.f)) continue;
            const float s = d - p.r;
            if (s < best) best = s;
        }
        return best;
    }

    inline float ApproachOpen(float a_d, float a_far, float a_near, float a_open) {
        if (!(a_d < 1e29f)) return 0.f;
        if (!(a_far > a_near)) return a_d <= a_near ? a_open : 0.f;
        float x = (a_far - a_d) / (a_far - a_near);
        x       = x < 0.f ? 0.f : (x > 1.f ? 1.f : x);
        return a_open * x * x * (3.f - 2.f * x);
    }

    inline void CapRide(int a_k, float a_phon, float a_ohMax, float a_aahMax, float a_out[3]) {
        if (g_lipV4) {
            for (int j = 0; j < 3; ++j) a_out[j] = a_phon * (a_ohMax * TablesV4::kRideOh[a_k][j] + a_aahMax * TablesV4::kRideAah[a_k][j]);
            return;
        }
        if (g_lipV3) {
            for (int j = 0; j < 3; ++j) a_out[j] = a_phon * (a_ohMax * TablesV3::kRideOh[a_k][j] + a_aahMax * TablesV3::kRideAah[a_k][j]);
            return;
        }
        for (int j = 0; j < 3; ++j) a_out[j] = g_lipV2 ? a_phon * (a_ohMax * TablesV2::kRideOh[a_k][j] + a_aahMax * TablesV2::kRideAah[a_k][j]) : 0.f;
    }

    inline const float* CapA(int a_k) { return g_lipV4 ? TablesV4::kCapA[a_k] : (g_lipV3 ? TablesV3::kCapA[a_k] : TablesV2::kCapA[a_k]); }
    inline const float* CapB(int a_k) { return g_lipV4 ? TablesV4::kCapB[a_k] : (g_lipV3 ? TablesV3::kCapB[a_k] : TablesV2::kCapB[a_k]); }
    inline const float* MouthO() { return g_lipV4 ? TablesV4::kMouthO : (g_lipV3 ? TablesV3::kMouthO : TablesV2::kMouthO); }

    inline float SeamLineZ(int a_k, float a_phon, float a_ohMax, float a_aahMax) {
        const int col = a_k % 6, d = 6 + col;
        if (g_lipV4) return TablesV4::kSeamZ[col] + 0.5f * a_phon * (a_ohMax * TablesV4::kRideOh[d][2] + a_aahMax * TablesV4::kRideAah[d][2]);
        return TablesV3::kSeamZ[col] + 0.5f * a_phon * (a_ohMax * TablesV3::kRideOh[d][2] + a_aahMax * TablesV3::kRideAah[d][2]);
    }
    inline void LipPushV3(const LipCap* a_caps, const LipProbe* a_pr, int a_np, LipV2State& a_st, float a_up, float a_down, float a_nb, float a_phon, float a_ohMax,
                          float a_aahMax, float a_out[kLipBones][3], int a_src[kLipBones], float a_pen[kLipBones], int* a_seamDrop) {
        float m[kLipBones];
        int   drop = 0;
        for (int k = 0; k < kLipBones; ++k) {
            a_out[k][0] = a_out[k][1] = a_out[k][2] = 0.f;
            a_src[k] = -1;
            a_pen[k] = 0.f;
            m[k]     = 0.f;
            const LipCap& c = a_caps[k];
            if (!c.ok) { a_st.inC[k] = false; continue; }
            const bool  upper = Tables::kRow[k] == 0;
            const float line  = SeamLineZ(k, a_phon, a_ohMax, a_aahMax);
            float       best = 0.f, bestN[3]{}, bestC[3]{};
            int         bestSrc = -1;
            bool        any = false;
            for (int i = 0; i < a_np; ++i) {
                const LipProbe& p = a_pr[i];
                float           cc[3], cp[3];
                const float     d     = SegSeg(c.a, c.b, p.a, p.b, cc, cp);
                const float     reach = c.r + p.r;
                float           v[3]  = { cp[0] - cc[0], cp[1] - cc[1], cp[2] - cc[2] };
                float           depth = 0.f, nn[3];
                if (a_st.inC[k]) {
                    const float w0[3] = { cp[0] - a_st.c0[k][0], cp[1] - a_st.c0[k][1], cp[2] - a_st.c0[k][2] };
                    const float along = w0[0] * a_st.ne[k][0] + w0[1] * a_st.ne[k][1] + w0[2] * a_st.ne[k][2];
                    float       side[3] = { w0[0] - a_st.ne[k][0] * along, w0[1] - a_st.ne[k][1] * along, w0[2] - a_st.ne[k][2] * along };
                    const float sl = std::sqrt(side[0] * side[0] + side[1] * side[1] + side[2] * side[2]);
                    if (!(d < reach) && !(sl < reach && along < reach)) continue;
                    depth = reach - (along < -reach ? -reach : along);
                    for (int j = 0; j < 3; ++j) nn[j] = a_st.ne[k][j];
                } else {
                    if (!(d < reach)) continue;
                    depth = reach - d;
                    if (d > 1e-5f) for (int j = 0; j < 3; ++j) nn[j] = v[j] / d;
                    else { nn[0] = 0.f; nn[1] = 0.f; nn[2] = upper ? -1.f : 1.f; }
                }
                if (!(depth > 0.f)) continue;
                const float cz = cp[2] - nn[2] * p.r;
                if (upper ? !(cz >= line) : !(cz <= line)) { ++drop; continue; }
                if (!any || depth > best) {
                    best    = depth;
                    bestSrc = p.src;
                    for (int j = 0; j < 3; ++j) { bestN[j] = nn[j]; bestC[j] = cc[j]; }
                    any = true;
                }
            }
            if (!any) { a_st.inC[k] = false; continue; }
            if (!a_st.inC[k]) {
                a_st.inC[k] = true;
                for (int j = 0; j < 3; ++j) { a_st.ne[k][j] = bestN[j]; a_st.c0[k][j] = bestC[j]; }
            }
            const float Pz = -a_st.ne[k][2] * best;
            m[k]     = upper ? (Pz > 0.f ? a_up * Pz : 0.f) : (Pz < 0.f ? -a_down * Pz : 0.f);
            a_src[k] = bestSrc;
            a_pen[k] = best;
        }
        for (int k = 0; k < kLipBones; ++k) {
            float     mk = m[k];
            const int lo = Tables::kRow[k] == 0 ? 0 : 6, hi = lo + 5;
            if (k > lo && a_nb * m[k - 1] > mk) mk = a_nb * m[k - 1];
            if (k < hi && a_nb * m[k + 1] > mk) mk = a_nb * m[k + 1];
            if (!(mk > 0.f)) continue;
            a_out[k][2] = Tables::kRow[k] == 0 ? mk : -mk;
        }
        if (a_seamDrop) *a_seamDrop = drop;
    }

    inline int LipDriveStepV3(LipDriveState& a_s, LipV2State& a_v, const LipCap* a_caps, const LipProbe* a_pr, int a_np, float a_dtS, float a_riseMs, float a_fallMs, float a_up,
                              float a_down, float a_nb, float a_phon, float a_ohMax, float a_aahMax, bool a_write[kLipBones], int a_src[kLipBones], float a_pen[kLipBones],
                              int* a_seamDrop) {
        float tgt[kLipBones][3];
        bool  rest[kLipBones];
        LipPushV3(a_caps, a_pr, a_np, a_v, a_up, a_down, a_nb, a_phon, a_ohMax, a_aahMax, tgt, a_src, a_pen, a_seamDrop);
        LipEase(a_s.cur, tgt, a_dtS, a_riseMs, a_fallMs, rest);
        int n = 0;
        for (int k = 0; k < kLipBones; ++k) {
            a_write[k]  = !rest[k] || a_s.off[k];
            a_s.off[k]  = !rest[k];
            n          += a_write[k] ? 1 : 0;
        }
        return n;
    }

    inline bool IsCorner(int a_k) { return a_k == 0 || a_k == 5 || a_k == 6 || a_k == 11; }

    inline void CornerDir(int a_k, float a_deg, float a_e[3]) {
        const float r  = a_deg * 0.0174532925f;
        const float sx = TablesV4::kDir[a_k][0] < 0.f ? -1.f : 1.f;
        a_e[0] = sx * std::sin(r);
        a_e[1] = 0.f;
        a_e[2] = (Tables::kRow[a_k] == 0 ? 1.f : -1.f) * std::cos(r);
    }

    inline void CapRideCorner(int a_k, float a_phon, float a_ohMax, float a_aahMax, float a_out[3]) {
        const int c = a_k == 0 ? 0 : (a_k == 5 ? 1 : (a_k == 6 ? 2 : 3));
        for (int j = 0; j < 3; ++j) a_out[j] = a_phon * (a_ohMax * TablesV4O::kRideOhC[c][j] + a_aahMax * TablesV4O::kRideAahC[c][j]);
    }

    inline void SkinTangent(int a_k, float a_phon, float a_ohMax, float a_aahMax, float a_e[3]) {
        const int s = TablesV4::kDir[a_k][0] < 0.f ? 0 : 1;
        float     n[3];
        for (int j = 0; j < 3; ++j) n[j] = TablesV4T::kN0[s][j] + a_phon * (a_ohMax * TablesV4T::kNOh[s][j] + a_aahMax * TablesV4T::kNAah[s][j]);
        const float nl = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
        if (!(nl > 1e-6f)) return;
        for (float& x : n) x /= nl;
        const float d = a_e[0] * n[0] + a_e[1] * n[1] + a_e[2] * n[2];
        float       t[3] = { a_e[0] - d * n[0], a_e[1] - d * n[1], a_e[2] - d * n[2] };
        const float tl = std::sqrt(t[0] * t[0] + t[1] * t[1] + t[2] * t[2]);
        if (!(tl > 1e-6f)) return;
        for (int j = 0; j < 3; ++j) a_e[j] = t[j] / tl;
    }

    inline void OpenSide(int a_k, float a_open, float a_e[3]) {
        const float a  = a_open > 1.f ? 1.f : a_open;
        const float sx = TablesV4::kDir[a_k][0] < 0.f ? -1.f : 1.f;
        const float t[3] = { (1.f - a) * a_e[0] + a * sx, (1.f - a) * a_e[1], (1.f - a) * a_e[2] };
        const float l    = std::sqrt(t[0] * t[0] + t[1] * t[1] + t[2] * t[2]);
        if (!(l > 1e-6f)) return;
        for (int j = 0; j < 3; ++j) a_e[j] = t[j] / l;
    }

    inline bool IsONext(int a_k) { return a_k == 1 || a_k == 4 || a_k == 7 || a_k == 10; }

    inline constexpr float kOSideInSide = 0.83f, kOSideInFwd = 0.40f;
    inline void CapRideO(int a_k, float a_open, float a_upNext, float a_upEdge, float a_dnNext, float a_dnEdge, float a_io[3], float a_sideIn = 0.f) {
        const bool upper = Tables::kRow[a_k] == 0;
        if (IsCorner(a_k)) {
            const int c = a_k == 0 ? 0 : (a_k == 5 ? 1 : (a_k == 6 ? 2 : 3));
            a_io[0]     = a_open * TablesV4Q::kRideXY[c][0];
            a_io[1]     = a_open * TablesV4Q::kRideXY[c][1];
            a_io[2]     = -a_open * (upper ? a_upEdge : a_dnEdge);
            if (a_sideIn != 0.f) {
                const float sx = TablesV4::kDir[a_k][0] < 0.f ? -1.f : 1.f;
                a_io[0] -= sx * a_open * a_sideIn * kOSideInSide;
                a_io[1] += a_open * a_sideIn * kOSideInFwd;
            }
        } else if (IsONext(a_k))
            a_io[2] = -a_open * (upper ? a_upNext : a_dnNext);
    }

    struct LipWall {
        bool  ok{ false };
        float a[3]{}, b[3]{}, r{ 0.f };
    };

    struct LipWallRec {
        bool  valid[4]{}, stopped[4]{};
        float lBefore[4]{}, lAfter[4]{}, cut[4]{};
    };
    inline int CornerSlot(int a_k) { return a_k == 0 ? 0 : (a_k == 5 ? 1 : (a_k == 6 ? 2 : 3)); }
    inline int CornerSide(int a_k) { return TablesV4::kDir[a_k][0] < 0.f ? 0 : 1; }

    inline int CornerWall(int a_k, const LipWall& a_w, int a_mode, const float a_q[3], float a_t[3], float* a_L0 = nullptr, float* a_L1 = nullptr, float* a_cut = nullptr,
                          float* a_s = nullptr) {
        if (!IsCorner(a_k) || !a_w.ok || (a_mode != 1 && a_mode != 2)) return -1;
        double ax[3] = { static_cast<double>(a_w.b[0]) - a_w.a[0], static_cast<double>(a_w.b[1]) - a_w.a[1], static_cast<double>(a_w.b[2]) - a_w.a[2] };
        const double al = std::sqrt(ax[0] * ax[0] + ax[1] * ax[1] + ax[2] * ax[2]);
        if (!(al > 1e-6) || !(al < 1e6)) return -1;
        for (double& x : ax) x /= al;
        const double sx = TablesV4::kDir[a_k][0] < 0.f ? -1.0 : 1.0;
        double n[3] = { sx - sx * ax[0] * ax[0], -sx * ax[0] * ax[1], -sx * ax[0] * ax[2] };
        const double nl = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
        if (!(nl > 1e-6)) return -1;
        for (double& x : n) x /= nl;
        const double W = a_mode == 1 ? static_cast<double>(a_w.r) : 0.0;
        if (!(W >= 0.0) || !(W < 1e6)) return -1;
        const double Lq = (a_q[0] - static_cast<double>(a_w.a[0])) * n[0] + (a_q[1] - static_cast<double>(a_w.a[1])) * n[1] + (a_q[2] - static_cast<double>(a_w.a[2])) * n[2];
        const double tn = a_t[0] * n[0] + a_t[1] * n[1] + a_t[2] * n[2];
        if (!(Lq > -1e6 && Lq < 1e6) || !(tn > -1e6 && tn < 1e6)) return -1;
        const double L0 = Lq + tn;
        if (a_L0) *a_L0 = static_cast<float>(L0);
        if (a_L1) *a_L1 = static_cast<float>(L0);
        if (a_cut) *a_cut = 0.f;
        if (a_s) *a_s = 1.f;
        if (!(L0 > W) || !(tn > 0.0)) return 0;
        double s = (W - Lq) / tn;
        s = s < 0.0 ? 0.0 : (s > 1.0 ? 1.0 : s);
        const double before = std::sqrt(static_cast<double>(a_t[0]) * a_t[0] + static_cast<double>(a_t[1]) * a_t[1] + static_cast<double>(a_t[2]) * a_t[2]);
        for (int j = 0; j < 3; ++j) a_t[j] = static_cast<float>(a_t[j] * s);
        if (a_L1) *a_L1 = static_cast<float>(Lq + (a_t[0] * n[0] + a_t[1] * n[1] + a_t[2] * n[2]));
        if (a_cut) *a_cut = static_cast<float>(before * (1.0 - s));
        if (a_s) *a_s = static_cast<float>(s);
        return 1;
    }

    inline void LipPushV4(const LipCap* a_caps, const LipProbe* a_pr, int a_np, LipV2State& a_st, float a_up, float a_down, float a_nb, bool a_dir, bool a_share, float a_k,
                          float a_phon, float a_ohMax, float a_aahMax, float a_out[kLipBones][3], int a_src[kLipBones], float a_pen[kLipBones], int* a_seamDrop,
                          float (*a_own)[3], const float (*a_ride)[3] = nullptr, bool a_slide = false, float a_cornerDeg = 0.f, float a_cornerShare = 0.f,
                          bool a_cornerPair = false, bool a_cornerSkin = false, float a_open = -1.f, const LipWall* a_wall = nullptr, int a_wallMode = 0,
                          const float (*a_q)[3] = nullptr, LipWallRec* a_wallRec = nullptr, bool a_ownTouch = false) {
        float o[kLipBones][3], mag[kLipBones];
        int   drop = 0;
        for (int k = 0; k < kLipBones; ++k) {
            a_out[k][0] = a_out[k][1] = a_out[k][2] = 0.f;
            o[k][0] = o[k][1] = o[k][2] = 0.f;
            mag[k]   = 0.f;
            a_src[k] = -1;
            a_pen[k] = 0.f;
            const LipCap& c = a_caps[k];
            if (!c.ok) for (bool& b : a_st.inP[k]) b = false;
            if (!c.ok) { a_st.inC[k] = false; continue; }
            if (a_ride) {
                if (a_st.inC[k] && a_st.fol[k])
                    for (int j = 0; j < 3; ++j) a_st.c0[k][j] += a_ride[k][j] - a_st.rd0[k][j];
                if (a_ownTouch && a_st.fol[k])
                    for (int s = 0; s < kLipSlots; ++s)
                        if (a_st.inP[k][s])
                            for (int j = 0; j < 3; ++j) a_st.c0P[k][s][j] += a_ride[k][j] - a_st.rd0[k][j];
                for (int j = 0; j < 3; ++j) a_st.rd0[k][j] = a_ride[k][j];
                a_st.fol[k] = true;
            } else
                a_st.fol[k] = false;
            const bool  upper = Tables::kRow[k] == 0;
            const float line  = SeamLineZ(k, a_phon, a_ohMax, a_aahMax);
            float       best = 0.f, bestN[3]{}, bestC[3]{}, bestP[3]{}, bestQ[3]{};
            int         bestSrc = -1;
            bool        any = false;
            bool        cntP[kLipSlots]{};
            float       newN[kLipSlots][3]{}, newC[kLipSlots][3]{};
            for (int i = 0; i < a_np; ++i) {
                const LipProbe& p = a_pr[i];

                const int       slot = (a_ownTouch && p.id >= 0 && p.id < kLipSlots) ? p.id : -1;
                const bool      on   = a_ownTouch ? (slot >= 0 && a_st.inP[k][slot]) : a_st.inC[k];
                const float*    ne   = slot >= 0 ? a_st.neP[k][slot] : a_st.ne[k];
                const float*    e0   = slot >= 0 ? a_st.c0P[k][slot] : a_st.c0[k];
                float           cc[3], cp[3];
                const float     d     = SegSeg(c.a, c.b, p.a, p.b, cc, cp);
                const float     reach = c.r + p.r;
                float           v[3]  = { cp[0] - cc[0], cp[1] - cc[1], cp[2] - cc[2] };
                float           depth = 0.f, nn[3], pp[3], qq[3]{};
                if (on) {
                    const float w0[3] = { cp[0] - e0[0], cp[1] - e0[1], cp[2] - e0[2] };
                    const float along = w0[0] * ne[0] + w0[1] * ne[1] + w0[2] * ne[2];
                    float       side[3] = { w0[0] - ne[0] * along, w0[1] - ne[1] * along, w0[2] - ne[2] * along };
                    const float sl = std::sqrt(side[0] * side[0] + side[1] * side[1] + side[2] * side[2]);
                    if (!(d < reach) && !(sl < reach && along < reach)) continue;
                    depth = reach - (along < -reach ? -reach : along);
                    for (int j = 0; j < 3; ++j) nn[j] = ne[j];
                    for (int j = 0; j < 3; ++j) pp[j] = -nn[j] * depth;
                    if (a_slide && d > 1e-5f && v[0] * nn[0] + v[1] * nn[1] + v[2] * nn[2] > 0.f)
                        for (int j = 0; j < 3; ++j) qq[j] = -(v[j] / d) * depth;
                } else {
                    if (!(d < reach)) continue;
                    depth = reach - d;
                    if (d > 1e-5f) for (int j = 0; j < 3; ++j) nn[j] = v[j] / d;
                    else { nn[0] = 0.f; nn[1] = 0.f; nn[2] = upper ? -1.f : 1.f; }
                    for (int j = 0; j < 3; ++j) pp[j] = -nn[j] * depth;
                }
                if (!(depth > 0.f)) continue;
                const float cz = cp[2] - nn[2] * p.r;
                if (!((a_cornerPair || a_open > 0.f) && IsCorner(k)) && (upper ? !(cz >= line) : !(cz <= line))) { ++drop; continue; }
                if (slot >= 0) {
                    cntP[slot] = true;
                    if (!on)
                        for (int j = 0; j < 3; ++j) { newN[slot][j] = nn[j]; newC[slot][j] = cc[j]; }
                }
                if (!any || depth > best) {
                    best    = depth;
                    bestSrc = p.src;
                    for (int j = 0; j < 3; ++j) { bestN[j] = nn[j]; bestC[j] = cc[j]; bestP[j] = pp[j]; bestQ[j] = qq[j]; }
                    any = true;
                }
            }
            if (a_ownTouch) {
                for (int s = 0; s < kLipSlots; ++s) {
                    if (cntP[s] && !a_st.inP[k][s])
                        for (int j = 0; j < 3; ++j) { a_st.neP[k][s][j] = newN[s][j]; a_st.c0P[k][s][j] = newC[s][j]; }
                    a_st.inP[k][s] = cntP[s];
                }
                a_st.inC[k] = false;
            } else
                for (bool& b : a_st.inP[k]) b = false;
            if (!any) { a_st.inC[k] = false; continue; }
            if (!a_ownTouch && !a_st.inC[k]) {
                a_st.inC[k] = true;
                for (int j = 0; j < 3; ++j) { a_st.ne[k][j] = bestN[j]; a_st.c0[k][j] = bestC[j]; }
            }
            const float P[3] = { bestP[0], bestP[1], bestP[2] };
            float       e[3] = { 0.f, 0.f, upper ? 1.f : -1.f };
            if (a_dir) for (int j = 0; j < 3; ++j) e[j] = TablesV4::kDir[k][j];
            if (a_dir && a_cornerDeg > 0.f && IsCorner(k)) CornerDir(k, a_cornerDeg, e);
            const bool oc = a_open > 0.f && IsCorner(k);
            if (oc) OpenSide(k, a_open, e);
            float along = oc ? P[0] * e[0] + P[2] * e[2] : (upper && !a_dir ? P[2] : (!upper && !a_dir ? -P[2] : P[0] * e[0] + P[2] * e[2]));
            if (a_slide) {
                const float* Q  = bestQ;
                const float  aq = oc ? Q[0] * e[0] + Q[2] * e[2] : (upper && !a_dir ? Q[2] : (!upper && !a_dir ? -Q[2] : Q[0] * e[0] + Q[2] * e[2]));
                if (aq > along) along = aq;
            }
            mag[k]   = ((a_cornerShare > 0.f && IsCorner(k)) ? a_cornerShare : (upper ? a_up : a_down)) * (along > 0.f ? along : 0.f);
            if (a_cornerSkin && IsCorner(k)) {
                SkinTangent(k, a_phon, a_ohMax, a_aahMax, e);
                o[k][1] = mag[k] * e[1];
            }
            o[k][0]  = mag[k] * e[0];
            o[k][2]  = mag[k] * e[2];
            a_src[k] = bestSrc;
            a_pen[k] = best;
        }
        if (a_cornerPair)
            for (int s = 0; s < 2; ++s) {
                const int   ku = s == 0 ? 0 : 5, kd = s == 0 ? 6 : 11;
                const float m  = mag[ku] > mag[kd] ? mag[ku] : mag[kd];
                for (const int kk : { ku, kd }) {
                    if (!(m > mag[kk]) || !a_caps[kk].ok) continue;
                    float e[3] = { 0.f, 0.f, Tables::kRow[kk] == 0 ? 1.f : -1.f };
                    if (a_dir) for (int j = 0; j < 3; ++j) e[j] = TablesV4::kDir[kk][j];
                    if (a_dir && a_cornerDeg > 0.f) CornerDir(kk, a_cornerDeg, e);
                    if (a_open > 0.f) OpenSide(kk, a_open, e);
                    if (a_cornerSkin) {
                        SkinTangent(kk, a_phon, a_ohMax, a_aahMax, e);
                        o[kk][1] = m * e[1];
                    }
                    mag[kk]   = m;
                    o[kk][0]  = m * e[0];
                    o[kk][2]  = m * e[2];
                }
            }
        if (!a_cornerPair && a_open > 0.f)
            for (int s = 0; s < 2; ++s) {
                const int   ku = s == 0 ? 0 : 5, kd = s == 0 ? 6 : 11;
                const float m  = (a_open > 1.f ? 1.f : a_open) * (mag[ku] > mag[kd] ? mag[ku] : mag[kd]);
                for (const int kk : { ku, kd }) {
                    if (!(m > mag[kk]) || !a_caps[kk].ok) continue;
                    float e[3] = { 0.f, 0.f, Tables::kRow[kk] == 0 ? 1.f : -1.f };
                    if (a_dir) for (int j = 0; j < 3; ++j) e[j] = TablesV4::kDir[kk][j];
                    if (a_dir && a_cornerDeg > 0.f) CornerDir(kk, a_cornerDeg, e);
                    OpenSide(kk, a_open, e);
                    if (a_cornerSkin) {
                        SkinTangent(kk, a_phon, a_ohMax, a_aahMax, e);
                        o[kk][1] = m * e[1];
                    }
                    mag[kk]  = m;
                    o[kk][0] = m * e[0];
                    o[kk][2] = m * e[2];
                }
            }

        const bool wallOn = a_wall && a_q && (a_wallMode == 1 || a_wallMode == 2);
        if (wallOn)
            for (const int k : { 0, 5, 6, 11 }) {
                const int sl = CornerSlot(k);
                float     L0 = 0.f, L1 = 0.f, cut = 0.f, s = 1.f;
                const int st = CornerWall(k, a_wall[CornerSide(k)], a_wallMode, a_q[k], o[k], &L0, &L1, &cut, &s);
                if (st == 1) mag[k] *= s;
                if (a_wallRec) {
                    a_wallRec->valid[sl]   = st >= 0;
                    a_wallRec->stopped[sl] = st == 1;
                    a_wallRec->lBefore[sl] = st >= 0 ? L0 : 0.f;
                    a_wallRec->lAfter[sl]  = st >= 0 ? L1 : 0.f;
                    a_wallRec->cut[sl]     = st == 1 ? cut : 0.f;
                }
            }
        for (int k = 0; k < kLipBones; ++k) {
            if (a_own) for (int j = 0; j < 3; ++j) a_own[k][j] = o[k][j];
            const int  lo = Tables::kRow[k] == 0 ? 0 : 6, hi = lo + 5;
            const bool upper = Tables::kRow[k] == 0;
            if (!a_share) {
                float mk = mag[k];
                if (k > lo && a_nb * mag[k - 1] > mk) mk = a_nb * mag[k - 1];
                if (k < hi && a_nb * mag[k + 1] > mk) mk = a_nb * mag[k + 1];
                if (!(mk > 0.f)) continue;
                float e[3] = { 0.f, 0.f, upper ? 1.f : -1.f };
                if (a_dir) for (int j = 0; j < 3; ++j) e[j] = TablesV4::kDir[k][j];
                if (a_dir && a_cornerDeg > 0.f && IsCorner(k)) CornerDir(k, a_cornerDeg, e);
                if (a_open > 0.f && IsCorner(k)) OpenSide(k, a_open, e);
                if (a_cornerSkin && IsCorner(k)) {
                    SkinTangent(k, a_phon, a_ohMax, a_aahMax, e);
                    a_out[k][1] = mk * e[1];
                }
                a_out[k][0] = mk * e[0];
                a_out[k][2] = mk * e[2];
                continue;
            }
            int   j  = -1;
            float bj = 0.f;
            const auto sz2 = [&](int q) { return o[q][0] * o[q][0] + o[q][2] * o[q][2]; };
            if (k > lo && sz2(k - 1) > bj) { bj = sz2(k - 1); j = k - 1; }
            if (k < hi && sz2(k + 1) > bj) { bj = sz2(k + 1); j = k + 1; }
            float r0 = o[k][0], r2 = o[k][2];
            if (j >= 0) {
                const float s0 = a_k * o[j][0], s2 = a_k * o[j][2];
                const float sl = std::sqrt(s0 * s0 + s2 * s2);
                if (sl > 0.f) {
                    const float u0 = s0 / sl, u2 = s2 / sl;
                    const float own  = r0 * u0 + r2 * u2;
                    const float take = own > sl ? own : sl;
                    r0 += (take - own) * u0;
                    r2 += (take - own) * u2;
                }
            }
            a_out[k][0] = r0;
            a_out[k][2] = r2;
            if (a_cornerSkin && IsCorner(k)) a_out[k][1] = o[k][1];
        }
        if (wallOn)
            for (const int k : { 0, 5, 6, 11 }) {
                const int sl = CornerSlot(k);
                float     L0 = 0.f, L1 = 0.f, cut = 0.f;
                const int st = CornerWall(k, a_wall[CornerSide(k)], a_wallMode, a_q[k], a_out[k], &L0, &L1, &cut);
                if (a_wallRec && st >= 0) {
                    if (!a_wallRec->valid[sl]) a_wallRec->lBefore[sl] = L0;
                    a_wallRec->valid[sl]   = true;
                    a_wallRec->lAfter[sl]  = L1;
                    if (st == 1) { a_wallRec->stopped[sl] = true; a_wallRec->cut[sl] += cut; }
                }
            }
        if (a_seamDrop) *a_seamDrop = drop;
    }

    inline int LipDriveStepV4(LipDriveState& a_s, LipV2State& a_v, const LipCap* a_caps, const LipProbe* a_pr, int a_np, float a_dtS, float a_riseMs, float a_fallMs, float a_up,
                              float a_down, float a_nb, bool a_dir, bool a_share, float a_k, float a_phon, float a_ohMax, float a_aahMax, bool a_write[kLipBones],
                              int a_src[kLipBones], float a_pen[kLipBones], int* a_seamDrop, float (*a_own)[3], const float (*a_ride)[3] = nullptr, bool a_slide = false,
                              float a_cornerDeg = 0.f, float a_cornerShare = 0.f, bool a_cornerPair = false, bool a_cornerSkin = false, float a_open = -1.f,
                              const LipWall* a_wall = nullptr, int a_wallMode = 0, const float (*a_q)[3] = nullptr, LipWallRec* a_wallRec = nullptr,
                              bool a_ownTouch = false) {
        float tgt[kLipBones][3];
        bool  rest[kLipBones];
        LipPushV4(a_caps, a_pr, a_np, a_v, a_up, a_down, a_nb, a_dir, a_share, a_k, a_phon, a_ohMax, a_aahMax, tgt, a_src, a_pen, a_seamDrop, a_own, a_ride, a_slide,
                  a_cornerDeg, a_cornerShare, a_cornerPair, a_cornerSkin, a_open, a_wall, a_wallMode, a_q, a_wallRec, a_ownTouch);
        LipEase(a_s.cur, tgt, a_dtS, a_riseMs, a_fallMs, rest);
        int n = 0;
        for (int k = 0; k < kLipBones; ++k) {
            a_write[k]  = !rest[k] || a_s.off[k];
            a_s.off[k]  = !rest[k];
            n          += a_write[k] ? 1 : 0;
        }
        return n;
    }

    inline constexpr int         kCheekBones             = 2;
    inline constexpr const char* kCheekName[kCheekBones] = { "PPB_LipCL", "PPB_LipCR" };
    inline bool                  g_lipCheek              = false;
    inline int CheekU(int a_s) { return a_s == 0 ? 0 : 5; }
    inline int CheekD(int a_s) { return a_s == 0 ? 6 : 11; }

    inline int CornerPushMode(int a_wallMode) { return a_wallMode == 3 ? 1 : a_wallMode; }

    inline const LipCheekPt* CheekList(const LipTopo* a_tp, int* a_n) {
        *a_n = 0;
        if (g_lipCheek && a_tp && a_tp->pts == TablesV4W3::kHph) {
            *a_n = TablesV4W3S::kCheekHphN;
            return TablesV4W3S::kCheekHph;
        }
        if (!g_lipCheek || !a_tp || a_tp->pts != TablesV4W2::kHph) return nullptr;
        *a_n = TablesV4W2S::kCheekHphN;
        return TablesV4W2S::kCheekHph;
    }

    inline void CheekRest(int a_s, float a_r[3]) {
        const float* u = Rest(CheekU(a_s));
        const float* d = Rest(CheekD(a_s));
        for (int j = 0; j < 3; ++j) a_r[j] = 0.5f * (u[j] + d[j]);
    }

    inline void CheekBoneRecord(int a_s, const std::uint8_t a_headRec[0x70], std::uint8_t a_out[0x70]) {
        std::memcpy(a_out, a_headRec, 0x70);
        float r[3], t[3], c[3], x[3];
        CheekRest(a_s, r);
        std::memcpy(t, a_out + 0x24, 12);
        std::memcpy(c, a_out + 0x34, 12);
        std::memcpy(x, a_out + 0x44, 12);
        for (int i = 0; i < 3; ++i) {
            t[i] = static_cast<float>(static_cast<double>(t[i]) - r[i]);
            c[i] = static_cast<float>(static_cast<double>(c[i]) - r[i]);
            x[i] = static_cast<float>(static_cast<double>(x[i]) - r[i]);
        }
        std::memcpy(a_out + 0x24, t, 12);
        std::memcpy(a_out + 0x34, c, 12);
        std::memcpy(a_out + 0x44, x, 12);
        std::memset(a_out + 0x60, 0, 0x10);
    }
    struct CheekStats {
        int pts{ 0 };
        int split{ 0 };
        int equal{ 0 };
        int notBoth{ 0 };
        int perSide[2]{};
        int units[2]{};
        int maxInfl{ 0 };
        int per[5]{};
    };

    inline const char* CheekSplit(const LipCheekPt* a_pts, int a_n, const OwnSkinMap::Target& a_t, std::uint8_t* a_scratch, std::uint8_t* a_edited, CheekStats& st) {
        namespace SM = OwnSkinMap;
        st     = CheekStats{};
        st.pts = a_n;
        if (!a_pts || a_n <= 0) return nullptr;
        if (!a_scratch || !a_edited || a_t.n <= 0 || a_t.stride <= 0 || a_t.skinOff < 0 || a_t.skinOff + 12 > a_t.stride) return "her vertex layout cannot hold a skin record";
        if (a_t.nb + kLipBones + kCheekBones > 255) return "her bones + 14 would pass 255 (a point names its bones with one byte)";
        for (int i = 0; i < a_n; ++i) {
            const LipCheekPt& p = a_pts[i];
            if (p.v >= a_t.n) return "the cheek list names a point past her points";
            if (p.s > 1) return "the cheek list names a side past 1";
            std::uint8_t* rec = a_scratch + static_cast<std::size_t>(p.v) * a_t.stride + a_t.skinOff;
            const int     bU = a_t.nb + CheekU(p.s), bD = a_t.nb + CheekD(p.s), bC = a_t.nb + kLipBones + p.s;
            int           units[4]{}, id[4]{}, qU = -1, qD = -1, ne = 0, sum0 = 0;
            for (int q = 0; q < 4; ++q) {
                std::uint16_t hb = 0;
                std::memcpy(&hb, rec + 2 * q, 2);
                const double hv = SM::HalfToDouble(hb);
                if (!(hv > 0.0)) continue;
                const double x = hv * kGrid;
                if (x != std::floor(x) || x > kGrid) return "a listed point's weight is off the 1/2048 grid (CombineLips did not write it)";
                const int b = rec[8 + q];
                if (b == a_t.nb + kLipBones || b == a_t.nb + kLipBones + 1) return "a listed point already names a cheek bone";
                units[ne] = static_cast<int>(x);
                id[ne]    = b;
                sum0 += units[ne];
                if (b == bU) { if (qU >= 0) return "a listed point names its upper corner bone twice"; qU = ne; }
                if (b == bD) { if (qD >= 0) return "a listed point names its lower corner bone twice"; qD = ne; }
                ++ne;
            }
            if (qU < 0 || qD < 0) { ++st.notBoth; continue; }
            if (sum0 != kGrid) return "a listed point's units do not add to 2048 (CombineLips did not write it)";
            const int g = (std::min)(units[qU], units[qD]);
            struct En { int units, id; };
            En  e[5];
            int m = 0, sum1 = 0;
            for (int j = 0; j < ne; ++j) {
                const int u = (j == qU || j == qD) ? units[j] - g : units[j];
                if (u > 0) e[m++] = { u, id[j] };
            }
            e[m++] = { 2 * g, bC };
            if (m > 4) return "a split point would carry more than 4 bones (cannot happen: one of U / D goes to 0)";
            std::stable_sort(e, e + m, [](const En& a, const En& b) { return a.units > b.units || (a.units == b.units && a.id < b.id); });
            std::uint8_t out[12]{};
            for (int j = 0; j < m; ++j) {
                const std::uint16_t hb = SM::DoubleToHalf(static_cast<double>(e[j].units) / kGrid);
                if (SM::HalfToDouble(hb) * kGrid != static_cast<double>(e[j].units)) return "a gridded weight is not a half exactly (cannot happen)";
                std::memcpy(out + 2 * j, &hb, 2);
                out[8 + j] = static_cast<std::uint8_t>(e[j].id);
                sum1 += e[j].units;
            }
            if (sum1 != kGrid) return "a split point's units do not add to 2048 (cannot happen)";
            if (std::memcmp(rec, out, 12) != 0) {
                std::memcpy(rec, out, 12);
                a_edited[p.v] = 1;
            }
            ++st.split;
            st.equal += units[qU] == units[qD] ? 1 : 0;
            ++st.perSide[p.s];
            st.units[p.s] += 2 * g;
            st.maxInfl = (std::max)(st.maxInfl, m);
            ++st.per[m];
        }
        return nullptr;
    }

    struct CheekRec {
        bool  walled[kCheekBones]{};
        float before[kCheekBones][3]{};
        float after[kCheekBones][3]{};
    };
    inline void CheekOffset(int a_mode, const LipWall* a_wall, const float (*a_q)[3], const float a_cur[kLipBones][3], float a_out[kCheekBones][3], CheekRec* a_rec = nullptr) {
        for (int s = 0; s < kCheekBones; ++s) {
            const int ku = CheekU(s), kd = CheekD(s);
            float     tu[3] = { a_cur[ku][0], a_cur[ku][1], a_cur[ku][2] }, td[3] = { a_cur[kd][0], a_cur[kd][1], a_cur[kd][2] };
            bool      w = false;
            if (a_mode == 3 && a_wall && a_q) {
                const bool wu = CornerWall(ku, a_wall[CornerSide(ku)], 2, a_q[ku], tu) == 1;
                const bool wd = CornerWall(kd, a_wall[CornerSide(kd)], 2, a_q[kd], td) == 1;
                w             = wu || wd;
            }
            for (int j = 0; j < 3; ++j) a_out[s][j] = 0.5f * (tu[j] + td[j]);
            if (a_rec) {
                a_rec->walled[s] = w;
                for (int j = 0; j < 3; ++j) {
                    a_rec->before[s][j] = 0.5f * (a_cur[ku][j] + a_cur[kd][j]);
                    a_rec->after[s][j]  = a_out[s][j];
                }
            }
        }
    }

    inline bool CheekWrite(bool& a_off, const float a_o[3]) {
        const bool on = a_o[0] != 0.f || a_o[1] != 0.f || a_o[2] != 0.f;
        const bool w  = on || a_off;
        a_off         = on;
        return w;
    }

    inline float LipPart(const float a_cur[kLipBones][3]) {
        float p = 0.f;
        for (int j = 0; j < 6; ++j) {
            const float up = a_cur[j][2] > 0.f ? a_cur[j][2] : 0.f, dn = a_cur[6 + j][2] < 0.f ? -a_cur[6 + j][2] : 0.f;
            if (up + dn > p) p = up + dn;
        }
        return p;
    }

    inline bool ProbeWithin(const LipCap& a_c, const LipProbe* a_pr, int a_np, int a_skipSrc, float a_extra) {
        if (!a_c.ok) return false;
        for (int i = 0; i < a_np; ++i) {
            if (a_pr[i].src == a_skipSrc) continue;
            float c1[3], c2[3];
            if (SegSeg(a_c.a, a_c.b, a_pr[i].a, a_pr[i].b, c1, c2) < a_c.r + a_pr[i].r + a_extra) return true;
        }
        return false;
    }

    inline int SensorStage(int a_prev, float a_part, bool a_touch, bool a_near, float a_startU, float a_fullU, bool a_teethFirst = false) {
        const int want = a_teethFirst ? (a_part >= a_fullU ? 2 : ((a_part >= a_startU || a_touch) ? 1 : 0))
                                      : ((a_part >= a_fullU || a_touch) ? 2 : (a_part >= a_startU ? 1 : 0));
        return want >= a_prev ? want : (a_near ? a_prev : want);
    }

    struct LipContactNums {
        float depth = 0.f, along = 0.f, side = 0.f, reach = 0.f;
        bool  past = false, counts = false;
    };
    inline LipContactNums LipContactRead(const LipCap& a_c, const LipProbe& a_p, const float a_ne[3], const float a_e0[3]) {
        LipContactNums o;
        float          cc[3], cp[3];
        const float    d = SegSeg(a_c.a, a_c.b, a_p.a, a_p.b, cc, cp);
        o.reach          = a_c.r + a_p.r;
        const float w0[3] = { cp[0] - a_e0[0], cp[1] - a_e0[1], cp[2] - a_e0[2] };
        o.along           = w0[0] * a_ne[0] + w0[1] * a_ne[1] + w0[2] * a_ne[2];
        const float s[3]  = { w0[0] - a_ne[0] * o.along, w0[1] - a_ne[1] * o.along, w0[2] - a_ne[2] * o.along };
        o.side            = std::sqrt(s[0] * s[0] + s[1] * s[1] + s[2] * s[2]);
        o.counts          = (d < o.reach) || (o.side < o.reach && o.along < o.reach);
        o.depth           = o.reach - (o.along < -o.reach ? -o.reach : o.along);
        o.past            = o.along < -o.reach;
        return o;
    }

}
