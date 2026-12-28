// ButtModel.h - rules and helpers without a Havok body of their own
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <utility>
#include <vector>

#include "../breast/MassModel.h"

namespace PpbButt::Model {

    constexpr int   kShells    = 19;
    constexpr int   kMaxRings  = 3 * kShells;
    constexpr float kU2M       = 0.0142875f;
    constexpr float kPi        = 3.14159265f;

    struct Cap { float a[3], b[3], r; };

    struct Params {
        float massKg{ 14.f }, coreShare{ 0.8f };
        float hzUp{ 3.f }, hzDn{ 6.3f }, hzSide{ 3.5f }, hzOut{ 4.f }, hzIn{ 7.f };
        float zeta{ 0.3f }, zeta45{ 0.6f };
        float hzRot{ 3.f }, zetaRot{ 0.4f };
        float cone{ 0.35f }, twist{ 0.17f }, tau{ 0.8f };
        float ring{ 0.2f };
        float shapeHz{ 12.f }, shapeZeta{ 0.7f };
        float shellGrav{ 0.1f }, friction{ 0.5f };
        float squash{ 0.3f };

        float byE{ 1.f };

        float hzLat{ 0.f }, hzMed{ 0.f };

        float firmM{ 0.f };
    };

    struct GroupFit {
        float k{ 1.f };
        bool  cOk{ false };
        float c[3]{};
        bool  tOk{ false };
        float T[3]{};
        float sx{ 1.f };
        float K[4]{ 1.f, 1.f, 1.f, 1.f };
    };

    inline void GroupPoint(const GroupFit& g, const float a_p[3], float a_q[3]) {
        a_q[0] = a_p[0];
        a_q[1] = a_p[1];
        a_q[2] = a_p[2];
        if (g.cOk && g.k != 1.f)
            for (int ax = 0; ax < 3; ++ax) a_q[ax] = g.c[ax] + (a_q[ax] - g.c[ax]) * g.k;
        if (g.tOk) {
            a_q[0] += g.T[0] * g.sx;
            a_q[1] += g.T[1];
            a_q[2] += g.T[2];
        }
    }
    inline void ScalePoint(const GroupFit& g, const float a_q[3], float a_out[3]) {
        for (int ax = 0; ax < 3; ++ax) a_out[ax] = a_q[ax] * g.K[ax];
    }
    inline void SizePoint(const GroupFit& g, const float a_p[3], float a_out[3]) {
        float q[3];
        GroupPoint(g, a_p, q);
        ScalePoint(g, q, a_out);
    }
    inline float GroupRadius(const GroupFit& g, float a_r) { return a_r * g.k; }
    inline float SizeRadius(const GroupFit& g, float a_r) { return a_r * g.k * g.K[3]; }

    inline float Dot(const float a[3], const float b[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
    inline float Len(const float a[3]) { return std::sqrt(Dot(a, a)); }
    inline void  Sub(const float a[3], const float b[3], float o[3]) { for (int k = 0; k < 3; ++k) o[k] = a[k] - b[k]; }
    inline void  Cross(const float a[3], const float b[3], float o[3]) {
        o[0] = a[1] * b[2] - a[2] * b[1];
        o[1] = a[2] * b[0] - a[0] * b[2];
        o[2] = a[0] * b[1] - a[1] * b[0];
    }
    inline void MulV(const float m[9], const float v[3], float o[3]) {
        for (int i = 0; i < 3; ++i) o[i] = m[i * 3 + 0] * v[0] + m[i * 3 + 1] * v[1] + m[i * 3 + 2] * v[2];
    }
    inline void MulVT(const float m[9], const float v[3], float o[3]) {
        for (int i = 0; i < 3; ++i) o[i] = m[0 * 3 + i] * v[0] + m[1 * 3 + i] * v[1] + m[2 * 3 + i] * v[2];
    }
    inline void MulM(const float a[9], const float b[9], float o[9]) {
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j) o[i * 3 + j] = a[i * 3 + 0] * b[0 * 3 + j] + a[i * 3 + 1] * b[1 * 3 + j] + a[i * 3 + 2] * b[2 * 3 + j];
    }
    inline void MulMT(const float a[9], const float b[9], float o[9]) {
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j) o[i * 3 + j] = a[0 * 3 + i] * b[0 * 3 + j] + a[1 * 3 + i] * b[1 * 3 + j] + a[2 * 3 + i] * b[2 * 3 + j];
    }
    inline void MulMMT(const float a[9], const float b[9], float o[9]) {
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j) o[i * 3 + j] = a[i * 3 + 0] * b[j * 3 + 0] + a[i * 3 + 1] * b[j * 3 + 1] + a[i * 3 + 2] * b[j * 3 + 2];
    }
    inline bool Finite3(const float a[3]) { return std::isfinite(a[0]) && std::isfinite(a[1]) && std::isfinite(a[2]); }

    inline void Perp(const float t[3], float o[3]) {
        const float a[3] = { std::fabs(t[0]) < 0.9f ? 1.f : 0.f, std::fabs(t[0]) < 0.9f ? 0.f : 1.f, 0.f };
        Cross(t, a, o);
        const float l = Len(o);
        if (l > 1e-9f) for (int k = 0; k < 3; ++k) o[k] /= l;
        else { o[0] = 0.f; o[1] = 0.f; o[2] = 1.f; }
    }

    inline void RotVec(const float R[9], float o[3]) {
        const float tr = R[0] + R[4] + R[8];
        float c = (tr - 1.f) * 0.5f;
        c = c > 1.f ? 1.f : (c < -1.f ? -1.f : c);
        const float ang = std::acos(c);
        const float v[3] = { R[7] - R[5], R[2] - R[6], R[3] - R[1] };
        const float s = std::sin(ang);
        if (s > 1e-5f) {
            const float f = ang / (2.f * s);
            for (int k = 0; k < 3; ++k) o[k] = v[k] * f;
            return;
        }
        if (ang < 1e-3f) {
            for (int k = 0; k < 3; ++k) o[k] = v[k] * 0.5f;
            return;
        }

        int i = 0;
        if (R[4] > R[0]) i = 1;
        if (R[8] > R[i * 4]) i = 2;
        const int   j = (i + 1) % 3, k2 = (i + 2) % 3;
        float       ax[3];
        ax[i]  = std::sqrt((std::max)(0.f, (R[i * 4] + 1.f) * 0.5f));
        const float d = ax[i] > 1e-6f ? 1.f / (2.f * ax[i]) : 0.f;
        ax[j]  = (R[i * 3 + j] + R[j * 3 + i]) * d;
        ax[k2] = (R[i * 3 + k2] + R[k2 * 3 + i]) * d;
        for (int k = 0; k < 3; ++k) o[k] = ax[k] * ang;
    }

    inline void RotFromVec(const float v[3], float R[9]) {
        const float ang = Len(v);
        if (!(ang > 1e-9f)) {
            for (int k = 0; k < 9; ++k) R[k] = (k == 0 || k == 4 || k == 8) ? 1.f : 0.f;
            return;
        }
        const float x = v[0] / ang, y = v[1] / ang, z = v[2] / ang, c = std::cos(ang), s = std::sin(ang), t = 1.f - c;
        R[0] = t * x * x + c;     R[1] = t * x * y - s * z; R[2] = t * x * z + s * y;
        R[3] = t * x * y + s * z; R[4] = t * y * y + c;     R[5] = t * y * z - s * x;
        R[6] = t * x * z - s * y; R[7] = t * y * z + s * x; R[8] = t * z * z + c;
    }

    inline float AngleDeg(const float R[9]) {
        float c = (R[0] + R[4] + R[8] - 1.f) * 0.5f;
        c = c > 1.f ? 1.f : (c < -1.f ? -1.f : c);
        return std::acos(c) * 180.f / kPi;
    }

    inline const float* SurfEnd(const Cap& c) { return c.a[1] <= c.b[1] ? c.a : c.b; }

    inline int ChoosePads(const Cap* a_rows, int a_rowsN, int a_n, int a_out[kShells]) {
        if (!a_rows || a_rowsN < 1 || a_rowsN > kShells) return 0;
        const int n = a_n < 1 ? 1 : (a_n > a_rowsN ? a_rowsN : a_n);
        float m[3] = { 0.f, 0.f, 0.f };
        for (int i = 0; i < a_rowsN; ++i)
            for (int k = 0; k < 3; ++k) m[k] += SurfEnd(a_rows[i])[k];
        for (int k = 0; k < 3; ++k) m[k] /= static_cast<float>(a_rowsN);
        bool  taken[kShells]{};
        float dmin[kShells];
        int   first = 0;
        float bd    = 1e30f;
        for (int i = 0; i < a_rowsN; ++i) {
            float v[3];
            Sub(SurfEnd(a_rows[i]), m, v);
            const float d = Len(v);
            if (d < bd) { bd = d; first = i; }
        }
        a_out[0]     = first;
        taken[first] = true;
        for (int i = 0; i < a_rowsN; ++i) {
            float v[3];
            Sub(SurfEnd(a_rows[i]), SurfEnd(a_rows[first]), v);
            dmin[i] = Len(v);
        }
        for (int c = 1; c < n; ++c) {
            int   best = -1;
            float bv   = -1.f;
            for (int i = 0; i < a_rowsN; ++i)
                if (!taken[i] && dmin[i] > bv) { bv = dmin[i]; best = i; }
            if (best < 0) return c;
            a_out[c]    = best;
            taken[best] = true;
            for (int i = 0; i < a_rowsN; ++i) {
                float v[3];
                Sub(SurfEnd(a_rows[i]), SurfEnd(a_rows[best]), v);
                dmin[i] = (std::min)(dmin[i], Len(v));
            }
        }
        return n;
    }

    inline int ChoosePads2(const Cap* a_rows, int a_rowsN, int a_n, float a_sx, int a_rule, int a_out[kShells]) {
        if (a_rule != 1) return ChoosePads(a_rows, a_rowsN, a_n, a_out);
        if (!a_rows || a_rowsN < 1 || a_rowsN > kShells) return 0;
        const int n = a_n < 1 ? 1 : (a_n > a_rowsN ? a_rowsN : a_n);
        float m[3] = { 0.f, 0.f, 0.f };
        for (int i = 0; i < a_rowsN; ++i)
            for (int k = 0; k < 3; ++k) m[k] += SurfEnd(a_rows[i])[k];
        for (int k = 0; k < 3; ++k) m[k] /= static_cast<float>(a_rowsN);
        bool  taken[kShells]{}, isDown[kShells]{};
        float dmin[kShells], lat[kShells];
        int   nDownRows = 0;
        for (int i = 0; i < a_rowsN; ++i) {
            const float* s  = SurfEnd(a_rows[i]);
            const float* dp = (s == a_rows[i].a) ? a_rows[i].b : a_rows[i].a;
            float ax[3];
            Sub(s, dp, ax);
            const float L = Len(ax);
            isDown[i] = L > 0.f && ax[2] / L < -0.5f;
            lat[i]    = L > 0.f ? ax[0] / L * (a_sx < 0.f ? -1.f : 1.f) : -2.f;
            nDownRows += isDown[i] ? 1 : 0;
        }
        int   first = 0;
        float bd    = 1e30f;
        for (int i = 0; i < a_rowsN; ++i) {
            float v[3];
            Sub(SurfEnd(a_rows[i]), m, v);
            const float d = Len(v);
            if (d < bd) { bd = d; first = i; }
        }
        a_out[0]     = first;
        taken[first] = true;
        for (int i = 0; i < a_rowsN; ++i) {
            float v[3];
            Sub(SurfEnd(a_rows[i]), SurfEnd(a_rows[first]), v);
            dmin[i] = Len(v);
        }
        const int nDown = (std::min)(nDownRows, (std::max)(0, n - 3));
        int       c     = 1, gotDown = 0;
        bool      hipDone = false, cleftDone = false;
        while (c < n) {
            int       best = -1;
            const int step = gotDown < nDown ? 2 : (!hipDone ? 3 : (!cleftDone ? 5 : 4));
            if (step == 2) {
                float bv = -1.f;
                for (int i = 0; i < a_rowsN; ++i)
                    if (!taken[i] && isDown[i] && dmin[i] > bv) { bv = dmin[i]; best = i; }
                ++gotDown;
            } else if (step == 3) {
                hipDone  = true;
                float bv = -3.f;
                for (int i = 0; i < a_rowsN; ++i)
                    if (!taken[i] && lat[i] > bv) { bv = lat[i]; best = i; }
            } else if (step == 5) {
                cleftDone = true;
                float bv  = -3.f;
                for (int i = 0; i < a_rowsN; ++i)
                    if (!taken[i] && SurfEnd(a_rows[i])[2] <= m[2] && -lat[i] > bv) { bv = -lat[i]; best = i; }
            } else {
                float bv = -1.f;
                for (int i = 0; i < a_rowsN; ++i)
                    if (!taken[i] && dmin[i] > bv) { bv = dmin[i]; best = i; }
            }
            if (best < 0) {
                if (step == 4) return c;
                continue;
            }
            a_out[c]    = best;
            taken[best] = true;
            for (int i = 0; i < a_rowsN; ++i) {
                float v[3];
                Sub(SurfEnd(a_rows[i]), SurfEnd(a_rows[best]), v);
                dmin[i] = (std::min)(dmin[i], Len(v));
            }
            ++c;
        }
        return n;
    }

    struct Outline {
        const void* ctx{ nullptr };
        float (*at)(const void* a_ctx, const float a_p[3]){ nullptr };
    };
    constexpr float kMapLoU = -4.f, kMapHiU = 6.f, kMapStepU = 0.05f;

    inline bool MapAlong(const Outline& a_o, const float a_surf[3], const float a_ax[3], float a_r, float a_outU, float& a_t) {
        a_t = 0.f;
        if (!a_o.at || !Finite3(a_surf) || !Finite3(a_ax) || !std::isfinite(a_r) || !std::isfinite(a_outU)) return false;
        auto f = [&](float t) {
            const float p[3] = { a_surf[0] + (t + a_r) * a_ax[0], a_surf[1] + (t + a_r) * a_ax[1], a_surf[2] + (t + a_r) * a_ax[2] };
            return a_o.at(a_o.ctx, p) - a_outU;
        };
        float tPrev = kMapLoU, fPrev = f(tPrev);
        if (!std::isfinite(fPrev) || !(fPrev < 0.f)) return false;
        const int nStep = static_cast<int>((kMapHiU - kMapLoU) / kMapStepU + 0.5f);
        for (int s = 1; s <= nStep; ++s) {
            const float t  = kMapLoU + kMapStepU * static_cast<float>(s);
            const float fv = f(t);
            if (!std::isfinite(fv)) return false;
            if (fv >= 0.f) {
                float lo = tPrev, hi = t;
                for (int h = 0; h < 24; ++h) {
                    const float mid = 0.5f * (lo + hi), fm = f(mid);
                    if (!std::isfinite(fm)) return false;
                    if (fm >= 0.f) hi = mid;
                    else lo = mid;
                }
                a_t = hi;
                return std::isfinite(a_t);
            }
            tPrev = t;
            fPrev = fv;
        }
        return false;
    }

    struct Plan {
        bool        ok{ false };
        const char* why{ nullptr };
        float       c[3]{};
        float       mA[3]{}, mB[3]{}, mR{ 0.f };
        int         nPad{ 0 };
        int         row[kShells]{};
        bool        mapped[kShells]{};
        float       mapT[kShells]{};
        int         nMapped{ 0 };
        bool        down[kShells]{};
        int         nDown{ 0 };
        float       sC[kShells][3]{};
        float       sAx[kShells][3]{};
        float       sHl[kShells]{}, sR[kShells]{};
        float       pivS[kShells][3]{};
        float       pivM[kShells][3]{};
        float       rest[kShells][3]{};
        int         swapped{ 0 };
        int         nRing{ 0 };
        int         ringA[kMaxRings]{}, ringB[kMaxRings]{};
        float       ringL[kMaxRings]{};
        float       massKg{ 0.f }, shellKg{ 0.f };
        float       massI{ 0.f };
        float       shellI[kShells]{};
        float       rRef{ 1.f };

        bool        meta{ false };
        int         cls[kShells]{};
        bool        hip[kShells]{}, top[kShells]{}, rim[kShells]{};
        float       grad[kShells]{};
        char        band[kShells][4]{};
    };

    inline bool BuildPlan(const Cap a_outer[kShells], const Cap a_inner[kShells], const GroupFit& a_g, const Params& a_p, int a_nPad, const Outline* a_outline,
                          float a_outU, Plan& o, int a_padRule = 0) {
        o = Plan{};
        float ia[kShells][3], ib[kShells][3], ir[kShells];
        for (int i = 0; i < kShells; ++i) {
            SizePoint(a_g, a_inner[i].a, ia[i]);
            SizePoint(a_g, a_inner[i].b, ib[i]);
            ir[i] = SizeRadius(a_g, a_inner[i].r);
            float oa[3], ob[3];
            SizePoint(a_g, a_outer[i].a, oa);
            SizePoint(a_g, a_outer[i].b, ob);
            const float orr = SizeRadius(a_g, a_outer[i].r);
            if (!Finite3(ia[i]) || !Finite3(ib[i]) || !Finite3(oa) || !Finite3(ob) || !(ir[i] > 0.05f && ir[i] < 40.f) || !(orr > 0.05f && orr < 40.f)) {
                o.why = "a capsule of his sculpt is not a number or its radius is out of 0.05 - 40 u";
                return false;
            }
        }

        float cm[3] = { 0.f, 0.f, 0.f };
        for (int i = 0; i < kShells; ++i)
            for (int k = 0; k < 3; ++k) cm[k] += (ia[i][k] + ib[i][k]) * 0.5f;
        for (int k = 0; k < 3; ++k) cm[k] /= static_cast<float>(kShells);
        if (!(Len(cm) < 80.f)) { o.why = "the mass centre is not within 80 u of her COM"; return false; }
        float spread = 0.f, bestD = 1e30f;
        int   bestI  = 0;
        for (int i = 0; i < kShells; ++i) {
            float mid[3], d[3];
            for (int k = 0; k < 3; ++k) mid[k] = (ia[i][k] + ib[i][k]) * 0.5f;
            Sub(mid, cm, d);
            const float dd = Dot(d, d);
            spread += dd;
            if (dd < bestD) { bestD = dd; bestI = i; }
        }
        spread /= static_cast<float>(kShells);
        for (int k = 0; k < 3; ++k) {
            o.c[k]  = cm[k];
            o.mA[k] = ia[bestI][k] - cm[k];
            o.mB[k] = ib[bestI][k] - cm[k];
        }
        o.mR = ir[bestI];

        o.nPad = a_padRule == 1 ? ChoosePads2(a_outer, kShells, a_nPad, a_g.sx, 1, o.row) : ChoosePads(a_outer, kShells, a_nPad, o.row);
        if (o.nPad < 1) { o.why = "no pad could be chosen"; return false; }
        float rSum = 0.f;
        for (int i = 0; i < o.nPad; ++i) {
            const Cap& rc = a_outer[o.row[i]];
            float      ga[3], gb[3];
            GroupPoint(a_g, rc.a, ga);
            GroupPoint(a_g, rc.b, gb);
            const float  gr   = GroupRadius(a_g, rc.r);
            const bool   swap = gb[1] > ga[1];
            float*       deep = swap ? gb : ga;
            float*       surf = swap ? ga : gb;
            if (swap) ++o.swapped;
            float gax[3];
            Sub(surf, deep, gax);
            const float gL = Len(gax);
            if (!(gL > 0.01f)) { o.why = "a pad is shorter than 0.01 u"; return false; }
            for (int k = 0; k < 3; ++k) gax[k] /= gL;
            if (a_outline && a_outline->at) {
                float t = 0.f;
                if (MapAlong(*a_outline, surf, gax, gr, a_outU, t)) {
                    for (int k = 0; k < 3; ++k) {
                        deep[k] += t * gax[k];
                        surf[k] += t * gax[k];
                    }
                    o.mapped[i] = true;
                    o.mapT[i]   = t;
                    ++o.nMapped;
                }
            }
            float dp[3], sp[3], ax[3];
            ScalePoint(a_g, deep, dp);
            ScalePoint(a_g, surf, sp);
            const float orr = gr * a_g.K[3];
            Sub(sp, dp, ax);
            const float L = Len(ax);
            if (!Finite3(dp) || !Finite3(sp) || !(L > 0.01f) || !(orr > 0.05f && orr < 40.f)) { o.why = "a pad is not a number / shorter than 0.01 u after its mapping"; return false; }
            for (int k = 0; k < 3; ++k) {
                ax[k] /= L;
                o.sC[i][k]   = (dp[k] + sp[k]) * 0.5f;
                o.sAx[i][k]  = ax[k];
                o.pivS[i][k] = dp[k] - o.sC[i][k];
                o.pivM[i][k] = dp[k] - cm[k];
                o.rest[i][k] = o.sC[i][k] - cm[k];
            }
            if (!(Len(o.sC[i]) < 80.f)) { o.why = "a pad is not within 80 u of her COM"; return false; }
            o.sHl[i] = L * 0.5f;
            o.sR[i]  = orr;
            rSum += orr;
            o.down[i] = ax[2] < -0.5f;
            o.nDown += o.down[i] ? 1 : 0;
        }
        if (o.nDown == 0) {
            int lo = 0;
            for (int i = 1; i < o.nPad; ++i) if (o.sAx[i][2] < o.sAx[lo][2]) lo = i;
            o.down[lo] = true;
            o.nDown    = 1;
        }
        o.rRef = rSum / static_cast<float>(o.nPad);

        const float share = a_p.coreShare;
        if (!(a_p.massKg > 0.01f) || !(share > 0.f && share < 1.f)) { o.why = "hbMassKg / hbCoreShare out of range (mass > 0.01 kg, 0 < share < 1)"; return false; }
        o.massKg  = a_p.massKg * share;
        o.shellKg = a_p.massKg * (1.f - share) / static_cast<float>(o.nPad);
        const float rOwn = 2.2f * a_g.k * a_g.K[3];
        o.massI   = o.massKg * (spread + rOwn * rOwn) * kU2M * kU2M * 0.66f;
        for (int i = 0; i < o.nPad; ++i) {
            const float L = (2.f * o.sHl[i] + 2.f * o.sR[i]) * kU2M, rr = o.sR[i] * kU2M;
            o.shellI[i] = (std::max)(o.shellKg * (L * L / 12.f + rr * rr / 4.f), o.shellKg * rr * rr * 0.4f);
        }

        if (a_p.ring > 0.f && o.nPad >= 2) {
            float sEnd[kShells][3];
            for (int i = 0; i < o.nPad; ++i)
                for (int k = 0; k < 3; ++k) sEnd[i][k] = o.sC[i][k] + o.sAx[i][k] * o.sHl[i];
            for (int i = 0; i < o.nPad; ++i) {
                std::pair<float, int> d[kShells - 1];
                int                   n = 0;
                for (int j = 0; j < o.nPad; ++j) {
                    if (j == i) continue;
                    float v[3];
                    Sub(sEnd[i], sEnd[j], v);
                    d[n++] = { Len(v), j };
                }
                std::sort(d, d + n);
                for (int q = 0; q < 3 && q < n; ++q) {
                    const int a = (std::min)(i, d[q].second), b = (std::max)(i, d[q].second);
                    bool      have = false;
                    for (int r = 0; r < o.nRing; ++r) have = have || (o.ringA[r] == a && o.ringB[r] == b);
                    if (have || o.nRing >= kMaxRings) continue;
                    float v[3];
                    Sub(o.sC[a], o.sC[b], v);
                    o.ringA[o.nRing] = a;
                    o.ringB[o.nRing] = b;
                    o.ringL[o.nRing] = Len(v);
                    ++o.nRing;
                }
            }
            if (o.nRing <= 0) { o.why = "no ring rod could be planned"; return false; }
        }
        o.ok = true;
        return true;
    }

    inline float Spring(float u, float e, float hz, float zeta, float dt) {
        const float w = 2.f * kPi * hz;
        return (u - dt * w * w * e) / (1.f + 2.f * zeta * w * dt + w * w * dt * dt);
    }

    inline float ZetaAt(float a_zeta, float a_zeta45, float a_dt) {
        if (!(a_zeta45 >= 0.f)) return a_zeta;
        float t = (a_dt - 1.f / 90.f) / (1.f / 45.f - 1.f / 90.f);
        t = t < 0.f ? 0.f : (t > 1.f ? 1.f : t);
        return a_zeta + (a_zeta45 - a_zeta) * t;
    }
    struct MassIn {
        float RA[9];
        float pRestM[3];
        float vRestMS[3];
        float wAnchor[3];
        float gW[3];
        float pM[3], vM[3], wM[3], RM[9];
        float dt;
        float sx{ 1.f };

        float duckY{ 0.f };
    };
    struct MassOut {
        float v[3]{}, w[3]{};
        float eU[3]{};
        bool  below{ false };

        float e[3]{};
        float firm{ 1.f };
    };

    inline void DriveMass(const MassIn& a, const Params& p, MassOut& o) {
        float gA[3], d[3], dM[3], rel[3];
        MulVT(a.RA, a.gW, gA);
        Sub(a.pM, a.pRestM, dM);
        MulVT(a.RA, dM, d);
        const float tw = 2.f * kPi;

        const float hzL = p.hzLat > 0.f ? p.hzLat : p.hzSide, hzM = p.hzMed > 0.f ? p.hzMed : p.hzSide;
        const float lat = a.sx < 0.f ? -1.f : 1.f;
        const float wO = tw * p.hzOut, wI = tw * p.hzIn, wU = tw * p.hzUp, wD = tw * p.hzDn;

        const float wbX = tw * (lat * gA[0] > 0.f ? hzL : hzM);
        const float wbY = gA[1] < 0.f ? wO : wI, wbZ = gA[2] < 0.f ? wD : wU;
        const float bal[3] = { -gA[0] / (wbX * wbX), -gA[1] / (wbY * wbY), -gA[2] / (wbZ * wbZ) };
        float e[3];
        for (int k = 0; k < 3; ++k) e[k] = d[k] - bal[k];

        const float firm = p.firmM > 0.f ? std::sqrt(1.f + (e[0] * e[0] + e[1] * e[1] + e[2] * e[2]) / (p.firmM * p.firmM)) : 1.f;
        for (int k = 0; k < 3; ++k) o.e[k] = e[k];
        o.firm = firm;

        if (a.duckY != 0.f) e[1] -= a.duckY;
        float dv[3];
        Sub(a.vM, a.vRestMS, dv);
        MulVT(a.RA, dv, rel);
        for (int k = 0; k < 3; ++k) rel[k] += gA[k] * a.dt;
        const float z  = ZetaAt(p.zeta, p.zeta45, a.dt);

        const bool  byE = p.byE >= 0.5f;
        const float sX = byE ? e[0] : d[0], sY = byE ? e[1] : d[1];
        o.below        = byE ? e[2] < 0.f : d[2] < 0.f;
        const float un[3] = { Spring(rel[0], e[0], (lat * sX > 0.f ? hzL : hzM) * firm, z, a.dt), Spring(rel[1], e[1], (sY < 0.f ? p.hzOut : p.hzIn) * firm, z, a.dt),
                              Spring(rel[2], e[2], (o.below ? p.hzDn : p.hzUp) * firm, z, a.dt) };
        float vw[3];
        MulV(a.RA, un, vw);
        for (int k = 0; k < 3; ++k) {
            o.v[k]  = a.vRestMS[k] + vw[k];
            o.eU[k] = d[k] / kU2M;
        }

        float Rr[9], th[3], wr[3], ww[3];
        MulMT(a.RA, a.RM, Rr);
        RotVec(Rr, th);
        Sub(a.wM, a.wAnchor, ww);
        MulVT(a.RA, ww, wr);
        const float wn[3] = { Spring(wr[0], th[0], p.hzRot, p.zetaRot, a.dt), Spring(wr[1], th[1], p.hzRot, p.zetaRot, a.dt),
                              Spring(wr[2], th[2], p.hzRot, p.zetaRot, a.dt) };
        MulV(a.RA, wn, ww);
        for (int k = 0; k < 3; ++k) o.w[k] = a.wAnchor[k] + ww[k];
    }

    inline void DriveShell(const float a_pM[3], const float a_RM[9], const float a_vM[3], const float a_wM[3], const float a_restM[3], const float a_pS[3],
                           const float a_vS[3], const Params& p, float a_dt, float a_out[3]) {
        float rl[3], tv[3], cw[3];
        MulV(a_RM, a_restM, rl);
        Cross(a_wM, rl, cw);
        for (int k = 0; k < 3; ++k) tv[k] = a_vM[k] + cw[k];
        for (int k = 0; k < 3; ++k) {
            const float es = a_pS[k] - (a_pM[k] + rl[k]);
            const float us = a_vS[k] - tv[k];
            a_out[k]       = tv[k] + Spring(us, es, p.shapeHz, p.shapeZeta, a_dt);
        }
    }

    inline float SpinBrakeK(float a_hz, float a_dt) { return a_hz > 0.f ? 1.f / (1.f + 2.f * (2.f * kPi * a_hz) * a_dt) : 1.f; }

    inline void SpinBrake(const float a_wParent[3], const float a_w[3], float a_k, float a_out[3]) {
        for (int k = 0; k < 3; ++k) a_out[k] = a_wParent[k] + (a_w[k] - a_wParent[k]) * a_k;
    }

    inline float DuckOf(float a_d, float a_rho, float a_share, float a_cap) {
        if (!(a_d > 0.f) || !std::isfinite(a_d) || !(a_rho > 0.f) || !(a_share > 0.f) || !(a_cap > 0.f)) return 0.f;
        const float dMax = 0.8f * a_rho;
        float dk;
        if (a_d <= dMax) dk = a_rho - std::sqrt(a_rho * a_rho - a_d * a_d);
        else {
            const float s = std::sqrt(a_rho * a_rho - dMax * dMax);
            dk = (a_rho - s) + (a_d - dMax) * (dMax / s);
        }
        dk *= a_share;
        return std::isfinite(dk) && dk > 0.f ? (std::min)(dk, a_cap) : 0.f;
    }

    inline float HandGate(float a_h, float a_b) {
        if (!(a_b > 0.f) || !std::isfinite(a_h)) return 0.f;
        const float g = (a_h + a_b) / (2.f * a_b);
        return std::isfinite(g) ? (g < 0.f ? 0.f : (g > 1.f ? 1.f : g)) : 0.f;
    }

    inline float SideErr(const float a_off[3], const float a_n[3]) {
        const float eo = Dot(a_off, a_n);
        const float es[3] = { a_off[0] - eo * a_n[0], a_off[1] - eo * a_n[1], a_off[2] - eo * a_n[2] };
        return Len(es);
    }

    inline float CheekDepthU(const Plan& a_pl) {
        if (a_pl.nPad < 1) return 0.f;
        float s = 0.f;
        for (int i = 0; i < a_pl.nPad; ++i) {
            float tip[3];
            for (int k = 0; k < 3; ++k) tip[k] = a_pl.rest[i][k] + a_pl.sAx[i][k] * (a_pl.sHl[i] + a_pl.sR[i]);
            s += Len(tip);
        }
        s /= static_cast<float>(a_pl.nPad);
        return std::isfinite(s) ? s : 0.f;
    }

    inline float CheekReachU(const Plan& a_pl) {
        float m = 0.f;
        for (int i = 0; i < a_pl.nPad; ++i) {
            float tip[3];
            for (int k = 0; k < 3; ++k) tip[k] = a_pl.rest[i][k] + a_pl.sAx[i][k] * (a_pl.sHl[i] + a_pl.sR[i]);
            m = (std::max)(m, Len(tip));
        }
        return std::isfinite(m) ? m : 0.f;
    }

    inline float PieceOutside(const float a_Rrel[9], const float a_pRest[3], const float a_pM2[3], const float a_tipRest[3], const float a_tipNow[3], const float a_n[3]) {
        float d[3], t[3], c[3];
        Sub(a_tipRest, a_pRest, d);
        MulV(a_Rrel, d, t);
        for (int k = 0; k < 3; ++k) c[k] = a_tipNow[k] - (a_pM2[k] + t[k]);
        return Dot(c, a_n);
    }

    struct Core {
        bool        ok{ false };
        const char* why{ nullptr };
        int         n{ 0 };
        float       a[kShells][3]{}, b[kShells][3]{}, r[kShells]{};
        float       t[kShells]{};
        float       gapU[kShells]{};
        int         inner[kShells]{};
        float       pairU{ 0.f };
    };
    inline bool CorePlan(const Cap a_outer[kShells], const Cap a_inner[kShells], const GroupFit& a_g, const Plan& a_pl, const float a_gapU[kShells], Core& o) {
        o = Core{};
        if (a_pl.nPad != kShells) { o.why = "the core needs all 19 shells (hbOwnPads 19)"; return false; }
        bool taken[kShells]{};
        for (int i = 0; i < a_pl.nPad; ++i) {
            const int row = a_pl.row[i];
            if (row < 0 || row >= kShells) { o.why = "a pad's row is not one of his 19"; return false; }
            const float gap = a_gapU[i];
            if (!std::isfinite(gap) || gap < 0.f) { o.why = "a gap is not a number / below 0"; return false; }

            float om[3], oax[3];
            for (int k = 0; k < 3; ++k) { om[k] = 0.5f * (a_outer[row].a[k] + a_outer[row].b[k]); oax[k] = a_outer[row].b[k] - a_outer[row].a[k]; }
            int   j  = -1;
            float jd = 0.f;
            for (int q = 0; q < kShells; ++q) {
                float im[3], d[3];
                for (int k = 0; k < 3; ++k) im[k] = 0.5f * (a_inner[q].a[k] + a_inner[q].b[k]);
                Sub(im, om, d);
                const float dd = Len(d);
                if (std::isfinite(dd) && (j < 0 || dd < jd)) { j = q; jd = dd; }
            }
            if (j < 0 || taken[j]) { o.why = "an outer row's nearest inner capsule is taken by another row (no one-to-one pairing)"; return false; }
            {
                float iax[3];
                for (int k = 0; k < 3; ++k) iax[k] = a_inner[j].b[k] - a_inner[j].a[k];
                const float li = Len(iax), lo = Len(oax);
                const float cp = (li > 0.f && lo > 0.f) ? std::fabs(Dot(iax, oax)) / (li * lo) : 0.f;
                if (!(cp > 0.9f)) { o.why = "an outer row's nearest inner capsule is not parallel to it (cos at most 0.9)"; return false; }
            }
            taken[j]    = true;
            o.inner[i]  = j;
            o.pairU     = (std::max)(o.pairU, jd);
            float ea[3], eb[3];
            SizePoint(a_g, a_inner[j].a, ea);
            SizePoint(a_g, a_inner[j].b, eb);
            const float rr = SizeRadius(a_g, a_inner[j].r);
            const bool  sw = eb[1] > ea[1];
            const float* deep = sw ? eb : ea;
            const float* surf = sw ? ea : eb;
            float ax[3];
            Sub(surf, deep, ax);
            const float L = Len(ax);
            if (!(L > 0.01f) || !(rr > 0.05f && rr < 40.f) || !Finite3(deep) || !Finite3(surf)) { o.why = "an inner capsule is not a number / too short / its radius out of 0.05 - 40 u"; return false; }
            for (int k = 0; k < 3; ++k) ax[k] /= L;
            float padTip[3], tip0[3], dv[3];
            for (int k = 0; k < 3; ++k) {
                padTip[k] = a_pl.sC[i][k] + a_pl.sAx[i][k] * (a_pl.sHl[i] + a_pl.sR[i]);
                tip0[k]   = surf[k] + ax[k] * rr;
            }
            const float cs = Dot(ax, a_pl.sAx[i]);
            if (!(cs > 0.3f)) { o.why = "an inner capsule lies nearly across (or against) its pad's axis"; return false; }
            Sub(tip0, padTip, dv);
            const float t = (-gap - Dot(dv, a_pl.sAx[i])) / cs;
            if (!std::isfinite(t)) { o.why = "a member's move is not a number"; return false; }
            for (int k = 0; k < 3; ++k) {
                o.a[i][k] = deep[k] + t * ax[k] - a_pl.c[k];
                o.b[i][k] = surf[k] + t * ax[k] - a_pl.c[k];
            }
            if (!Finite3(o.a[i]) || !Finite3(o.b[i]) || !(Len(o.a[i]) < 80.f) || !(Len(o.b[i]) < 80.f)) { o.why = "a member is not within 80 u of the mass"; return false; }
            o.r[i]    = rr;
            o.t[i]    = t;
            o.gapU[i] = gap;
        }
        o.n  = a_pl.nPad;
        o.ok = true;
        return true;
    }

    inline float Dent(const float a_tipU[3], const float a_restTipU[3], const float a_nW[3]) {
        float v[3];
        Sub(a_restTipU, a_tipU, v);
        return Dot(v, a_nW);
    }
    inline float DownOf(const float a_nW[3], const float a_gDir[3]) {
        const float d = Dot(a_nW, a_gDir);
        return d > 0.f ? (d < 1.f ? d : 1.f) : 0.f;
    }
    inline float SquashOf(const float* a_dent, const float* a_down, int a_n, float a_rRef, float a_k) {
        if (!(a_k > 0.f) || !(a_rRef > 0.f)) return 1.f;
        float d = 0.f;
        for (int i = 0; i < a_n; ++i) {
            const float x = a_down[i] * (a_dent[i] > 0.f ? a_dent[i] : 0.f);
            if (x > d) d = x;
        }
        const float s = 1.f / (1.f + a_k * d / a_rRef);
        return std::isfinite(s) ? s : 1.f;
    }

    inline bool BoneLocal(const float a_RP[9], const float a_TP[3], float a_SP, const float a_Rrest[9], const float a_Trest[3], float a_Srest,
                          const float a_Rrel[9], const float a_pRestU[3], const float a_pMU[3], float a_squash, float a_R[9], float a_T[3], float* a_S) {
        float Rw[9], Tw[3], t[3], Rn[9], Tn[3], d[3];
        MulM(a_RP, a_Rrest, Rw);
        MulV(a_RP, a_Trest, t);
        for (int k = 0; k < 3; ++k) Tw[k] = a_TP[k] + a_SP * t[k];
        Sub(Tw, a_pRestU, d);
        MulV(a_Rrel, d, t);
        for (int k = 0; k < 3; ++k) Tn[k] = a_pMU[k] + t[k];
        MulM(a_Rrel, Rw, Rn);
        MulMT(a_RP, Rn, a_R);
        Sub(Tn, a_TP, d);
        MulVT(a_RP, d, a_T);
        const float inv = a_SP > 1e-6f ? 1.f / a_SP : 1.f;
        for (int k = 0; k < 3; ++k) a_T[k] *= inv;
        *a_S = a_Srest * a_squash;
        bool ok = std::isfinite(*a_S) && *a_S > 0.f && Finite3(a_T);
        for (int k = 0; k < 9; ++k) ok = ok && std::isfinite(a_R[k]);
        return ok;
    }

    inline void GainMotion(const float a_Rrel[9], const float a_pRestU[3], const float a_pMU[3], float a_squash, float a_g, float a_RrelG[9], float a_pMUG[3],
                           float* a_squashG) {
        const float g = (std::isfinite(a_g) && a_g >= 0.f) ? a_g : 1.f;
        if (g == 1.f) {
            for (int k = 0; k < 9; ++k) a_RrelG[k] = a_Rrel[k];
            for (int k = 0; k < 3; ++k) a_pMUG[k] = a_pMU[k];
            *a_squashG = a_squash;
            return;
        }
        float v[3];
        RotVec(a_Rrel, v);
        for (int k = 0; k < 3; ++k) v[k] *= g;
        RotFromVec(v, a_RrelG);
        for (int k = 0; k < 3; ++k) a_pMUG[k] = a_pRestU[k] + g * (a_pMU[k] - a_pRestU[k]);
        const float s = (a_squash > 0.f && std::isfinite(a_squash)) ? std::pow(a_squash, g) : 1.f;
        *a_squashG = (std::isfinite(s) && s > 0.f) ? s : 1.f;
    }

    inline void GainMotion2(const float a_Rrel[9], const float a_pRestU[3], const float a_pMU[3], float a_squash, float a_g, float a_gt, float a_RrelG[9],
                            float a_pMUG[3], float* a_squashG) {
        const float g  = (std::isfinite(a_g) && a_g >= 0.f) ? a_g : 1.f;
        const float gt = (std::isfinite(a_gt) && a_gt >= 0.f) ? a_gt : 1.f;
        if (g == 1.f && gt == 1.f) {
            for (int k = 0; k < 9; ++k) a_RrelG[k] = a_Rrel[k];
            for (int k = 0; k < 3; ++k) a_pMUG[k] = a_pMU[k];
            *a_squashG = a_squash;
            return;
        }
        if (gt == 1.f) {
            for (int k = 0; k < 9; ++k) a_RrelG[k] = a_Rrel[k];
        } else {
            float v[3];
            RotVec(a_Rrel, v);
            for (int k = 0; k < 3; ++k) v[k] *= gt;
            RotFromVec(v, a_RrelG);
        }
        for (int k = 0; k < 3; ++k) a_pMUG[k] = a_pRestU[k] + g * (a_pMU[k] - a_pRestU[k]);
        const float s = (a_squash > 0.f && std::isfinite(a_squash)) ? std::pow(a_squash, g) : 1.f;
        *a_squashG = (std::isfinite(s) && s > 0.f) ? s : 1.f;
    }

    inline void GainMotion3(const float a_RA[9], const float a_Rrel[9], const float a_pRestU[3], const float a_pMU[3], float a_squash, float a_g, float a_gt,
                            float a_gl, float a_RrelG[9], float a_pMUG[3], float* a_squashG) {
        const float g  = (std::isfinite(a_g) && a_g >= 0.f) ? a_g : 1.f;
        const float gl = (std::isfinite(a_gl) && a_gl >= 0.f) ? a_gl : g;
        GainMotion2(a_Rrel, a_pRestU, a_pMU, a_squash, a_g, a_gt, a_RrelG, a_pMUG, a_squashG);
        if (gl == g) return;
        float d[3], dA[3], w[3];
        Sub(a_pMU, a_pRestU, d);
        MulVT(a_RA, d, dA);
        dA[0] *= gl;
        dA[1] *= g;
        dA[2] *= g;
        MulV(a_RA, dA, w);
        for (int k = 0; k < 3; ++k) a_pMUG[k] = a_pRestU[k] + w[k];
    }

    inline void OffsetSwap(const float aR[9], const float aP[3], const float fromR[9], const float fromP[3], const float toR[9], const float toP[3],
                           float oR[9], float oP[3]) {
        float Rf[9], d[3], t[3];
        MulMT(fromR, toR, Rf);
        Sub(toP, fromP, d);
        MulVT(fromR, d, t);
        MulM(aR, Rf, oR);
        MulV(aR, t, oP);
        for (int k = 0; k < 3; ++k) oP[k] += aP[k];
    }

    inline void CarryOf(const float AR[9], const float AP[3], const float A2R[9], const float A2P[3], float Rc[9], float tc[3]) {
        float t[3];
        MulMMT(AR, A2R, Rc);
        MulV(Rc, A2P, t);
        for (int k = 0; k < 3; ++k) tc[k] = AP[k] - t[k];
    }

    inline bool LOf(const float TR[9], const float TP[3], const float RA[9], const float PA[3], float LR[9], float LP[3]) {
        float d[3];
        MulMT(TR, RA, LR);
        Sub(PA, TP, d);
        MulVT(TR, d, LP);
        bool ok = Finite3(LP);
        for (int k = 0; k < 9; ++k) ok = ok && std::isfinite(LR[k]);
        return ok;
    }

    struct CarryIn {
        float RA[9]{}, PA[3]{};
        bool  prevOk{ false };
        float prevRA[9]{}, prevPA[3]{};
        bool  offOn{ false }, offOk{ false }, prevOffOk{ false };
        float offR[9]{}, offP[3]{}, prevOffR[9]{}, prevOffP[3]{};
        bool  idleOn{ false }, lOk{ false }, prevLOk{ false };
        float LR[9]{}, LP[3]{}, prevLR[9]{}, prevLP[3]{};
        bool  fullOn{ false };
    };
    struct CarryOut {
        int   kind{ 0 };
        float Rc[9]{}, tc[3]{};
        float prevRA[9]{}, prevPA[3]{};
        float moveU{ 0.f }, turnDeg{ 0.f };
    };

    inline int FrameCarry(const CarryIn& a, CarryOut& o) {
        o.kind = 0;
        if (!a.prevOk) return 0;
        if (a.fullOn) {
            float Rc[9], t[3], d[3];
            MulMMT(a.RA, a.prevRA, Rc);
            MulV(Rc, a.prevPA, t);
            float tc[3];
            for (int k = 0; k < 3; ++k) tc[k] = a.PA[k] - t[k];
            bool ok = Finite3(tc) && Finite3(a.PA);
            for (int k = 0; k < 9; ++k) ok = ok && std::isfinite(Rc[k]) && std::isfinite(a.RA[k]);
            if (!ok) return 0;
            std::memcpy(o.Rc, Rc, sizeof Rc);
            std::memcpy(o.tc, tc, sizeof tc);
            std::memcpy(o.prevRA, a.RA, sizeof o.prevRA);
            std::memcpy(o.prevPA, a.PA, sizeof o.prevPA);
            Sub(a.PA, a.prevPA, d);
            o.moveU   = Len(d);
            o.turnDeg = AngleDeg(Rc);
            o.kind    = 3;
            return 3;
        }
        const float *nR = nullptr, *nP = nullptr, *pR = nullptr, *pP = nullptr;
        int kind = 0;
        if (a.idleOn && a.lOk && a.prevLOk && (std::memcmp(a.LR, a.prevLR, sizeof a.LR) != 0 || std::memcmp(a.LP, a.prevLP, sizeof a.LP) != 0)) {
            kind = 2; nR = a.LR; nP = a.LP; pR = a.prevLR; pP = a.prevLP;
        } else if (a.offOn && a.offOk && a.prevOffOk &&
                   (std::memcmp(a.offR, a.prevOffR, sizeof a.offR) != 0 || std::memcmp(a.offP, a.prevOffP, sizeof a.offP) != 0)) {
            kind = 1; nR = a.offR; nP = a.offP; pR = a.prevOffR; pP = a.prevOffP;
        }
        if (!kind) return 0;
        float A2R[9], A2P[3];
        OffsetSwap(a.RA, a.PA, nR, nP, pR, pP, A2R, A2P);
        CarryOf(a.RA, a.PA, A2R, A2P, o.Rc, o.tc);
        OffsetSwap(a.prevRA, a.prevPA, pR, pP, nR, nP, o.prevRA, o.prevPA);
        bool ok = Finite3(o.tc) && Finite3(o.prevPA);
        for (int k = 0; k < 9; ++k) ok = ok && std::isfinite(o.Rc[k]) && std::isfinite(o.prevRA[k]);
        if (!ok) return 0;
        float d[3];
        Sub(a.PA, A2P, d);
        o.moveU   = Len(d);
        o.turnDeg = AngleDeg(o.Rc);
        o.kind    = kind;
        return kind;
    }

    inline bool StumblePop(bool& a_pending, bool a_newEpoch, bool a_rotOk, const float a_TR[9], bool a_prevTROk, const float a_prevTR[9]) {
        if (a_newEpoch) a_pending = true;
        if (!a_pending || !a_rotOk || !a_prevTROk) return false;
        if (std::memcmp(a_TR, a_prevTR, 9 * sizeof(float)) == 0) return false;
        a_pending = false;
        return true;
    }

    inline bool SweepSphere(const float a_p[3], const float a_d[3], float a_rho, const Cap& a_c, double& t0, double& t1) {
        const double R = static_cast<double>(a_c.r) + static_cast<double>(a_rho);
        double       lo = 1e300, hi = -1e300;
        bool         any = false;
        const double p[3] = { a_p[0], a_p[1], a_p[2] }, d[3] = { a_d[0], a_d[1], a_d[2] };
        const double A[3] = { a_c.a[0], a_c.a[1], a_c.a[2] }, B[3] = { a_c.b[0], a_c.b[1], a_c.b[2] };
        auto dot = [](const double* x, const double* y) { return x[0] * y[0] + x[1] * y[1] + x[2] * y[2]; };
        auto add = [&](double s0, double s1) { if (s0 <= s1) { lo = (std::min)(lo, s0); hi = (std::max)(hi, s1); any = true; } };
        auto sphere = [&](const double* c) {
            const double oc[3] = { p[0] - c[0], p[1] - c[1], p[2] - c[2] };
            const double bq = dot(d, oc), cq = dot(oc, oc) - R * R, h = bq * bq - cq;
            if (h >= 0.0) add(-bq - std::sqrt(h), -bq + std::sqrt(h));
        };
        sphere(A);
        sphere(B);
        const double ba[3] = { B[0] - A[0], B[1] - A[1], B[2] - A[2] }, oa[3] = { p[0] - A[0], p[1] - A[1], p[2] - A[2] };
        const double baba = dot(ba, ba);
        if (baba > 1e-12) {
            const double bard = dot(ba, d), baoa = dot(ba, oa);
            const double e[3] = { d[0] - bard / baba * ba[0], d[1] - bard / baba * ba[1], d[2] - bard / baba * ba[2] };
            const double f[3] = { oa[0] - baoa / baba * ba[0], oa[1] - baoa / baba * ba[1], oa[2] - baoa / baba * ba[2] };
            const double ee = dot(e, e), ef = dot(e, f), ff = dot(f, f);
            double c0, c1;
            bool   cyl = true;
            if (ee < 1e-14) { cyl = ff <= R * R; c0 = -1e300; c1 = 1e300; }
            else {
                const double h = ef * ef - ee * (ff - R * R);
                if (h < 0.0) cyl = false;
                else { c0 = (-ef - std::sqrt(h)) / ee; c1 = (-ef + std::sqrt(h)) / ee; }
            }
            if (cyl) {
                double s0 = -1e300, s1 = 1e300;
                if (std::fabs(bard) < 1e-14) { if (baoa < 0.0 || baoa > baba) cyl = false; }
                else {
                    const double u0 = -baoa / bard, u1 = (baba - baoa) / bard;
                    s0 = (std::min)(u0, u1);
                    s1 = (std::max)(u0, u1);
                }
                if (cyl) add((std::max)(c0, s0), (std::min)(c1, s1));
            }
        }
        if (!any || !std::isfinite(lo) || !std::isfinite(hi)) return false;
        t0 = lo;
        t1 = hi;
        return true;
    }

    constexpr float kHandNone = 1e9f;
    inline float HandFirstHit(const Cap* a_caps, int a_n, const float a_at[3], const float a_d[3], int a_hand) {
        float dn[3] = { a_d[0], a_d[1], a_d[2] };
        const float l = Len(dn);
        if (!(l > 1e-9f)) return kHandNone;
        for (int k = 0; k < 3; ++k) dn[k] /= l;
        const float ref[3] = { std::fabs(dn[2]) < 0.9f ? 0.f : 1.f, 0.f, std::fabs(dn[2]) < 0.9f ? 1.f : 0.f };
        float u[3], v[3];
        Cross(dn, ref, u);
        const float lu = Len(u);
        for (int k = 0; k < 3; ++k) u[k] /= lu;
        Cross(u, dn, v);
        const int   n    = a_hand == 0 ? 8 : 0;
        const float half = a_hand == 0 ? 4.f : 0.f, rho = a_hand == 0 ? 0.75f : 0.7f;
        double      best = 1e300;
        for (int i = -n; i <= n; ++i)
            for (int j = -n; j <= n; ++j) {
                float q[3];
                for (int k = 0; k < 3; ++k)
                    q[k] = a_at[k] + u[k] * (n ? half * static_cast<float>(i) / static_cast<float>(n) : 0.f) + v[k] * (n ? half * static_cast<float>(j) / static_cast<float>(n) : 0.f) +
                           (a_hand == 1 ? dn[k] : 0.f);
                for (int c = 0; c < a_n; ++c) {
                    double t0, t1;
                    if (!SweepSphere(q, dn, rho, a_caps[c], t0, t1)) continue;
                    if (t1 < -25.0 || t0 > 25.0) continue;
                    best = (std::min)(best, (std::max)(-25.0, t0));
                }
            }
        return best < 1e299 ? static_cast<float>(best) : kHandNone;
    }

    constexpr int   kFitProbes = 2;
    constexpr float kFitProbe[kFitProbes][4] = { { -0.590f, -2.939f, -2.378f, 0.f },
                                                 { -0.590f, -1.039f, -2.378f, 1.f } };
    struct FitOut {
        float dx{ 0.f };
        int   used{ 0 };
        float tPad[kFitProbes]{}, tUp[kFitProbes]{}, tOther[kFitProbes]{};
        float roomBefore[kFitProbes]{}, roomAfter[kFitProbes]{};
        bool  use[kFitProbes]{};
    };

    inline bool BlockerFit(const Plan& a_pl, const Cap a_blk[3], float a_sx, const float a_S[3], float a_roomU, FitOut& o) {
        o = FitOut{};
        if (!a_pl.ok || a_pl.nPad < 1 || !std::isfinite(a_roomU) || !Finite3(a_S) || !(a_sx == 1.f || a_sx == -1.f)) return false;
        for (int q = 0; q < 3; ++q)
            if (!Finite3(a_blk[q].a) || !Finite3(a_blk[q].b) || !std::isfinite(a_blk[q].r)) return false;
        Cap pads[kShells];
        for (int i = 0; i < a_pl.nPad; ++i) {
            for (int k = 0; k < 3; ++k) {
                pads[i].a[k] = a_pl.sC[i][k] - a_pl.sAx[i][k] * a_pl.sHl[i];
                pads[i].b[k] = a_pl.sC[i][k] + a_pl.sAx[i][k] * a_pl.sHl[i];
            }
            pads[i].r = a_pl.sR[i];
        }
        const Cap other[2] = { a_blk[1], a_blk[2] };
        float     need = 0.f;
        for (int q = 0; q < kFitProbes; ++q) {
            const float at[3] = { a_pl.c[0] + a_sx * kFitProbe[q][0] * a_S[0], a_pl.c[1] + kFitProbe[q][1] * a_S[1], a_pl.c[2] + kFitProbe[q][2] * a_S[2] };
            const float d[3]  = { a_sx, 0.f, 0.f };
            const int   hand  = kFitProbe[q][3] > 0.5f ? 1 : 0;
            o.tPad[q]   = HandFirstHit(pads, a_pl.nPad, at, d, hand);
            o.tUp[q]    = HandFirstHit(&a_blk[0], 1, at, d, hand);
            o.tOther[q] = HandFirstHit(other, 2, at, d, hand);
            const float tb = (std::min)(o.tUp[q], o.tOther[q]);
            o.roomBefore[q] = (o.tPad[q] < kHandNone && tb < kHandNone) ? tb - o.tPad[q] : kHandNone;
            if (!(o.tPad[q] < kHandNone) || !(o.tOther[q] > o.tPad[q])) continue;
            o.use[q] = true;
            ++o.used;
            if (!(o.tUp[q] < kHandNone)) continue;
            const float want = (std::min)(o.tPad[q] + a_roomU, o.tOther[q]);
            need = (std::max)(need, want - o.tUp[q]);
        }
        o.dx = (std::max)(0.f, need);
        if (!std::isfinite(o.dx)) return false;
        for (int q = 0; q < kFitProbes; ++q) {
            const float tUp2 = o.tUp[q] < kHandNone ? o.tUp[q] + o.dx : kHandNone, tb = (std::min)(tUp2, o.tOther[q]);
            o.roomAfter[q] = (o.tPad[q] < kHandNone && tb < kHandNone) ? tb - o.tPad[q] : kHandNone;
        }
        return true;
    }

    inline bool RearLocal(const float a_RP[9], float a_SP, const float a_restT[3], const float a_dW[3], float a_g, float a_T[3]) {
        const float g = (std::isfinite(a_g) && a_g >= 0.f) ? a_g : 1.f;
        const float d[3] = { a_dW[0] * g, a_dW[1] * g, a_dW[2] * g };
        float       l[3];
        MulVT(a_RP, d, l);
        const float inv = a_SP > 1e-6f ? 1.f / a_SP : 1.f;
        for (int k = 0; k < 3; ++k) a_T[k] = a_restT[k] + l[k] * inv;
        return Finite3(a_T);
    }

    inline void RidePoint(const float a_Q[9], const float a_x[3], const float a_c[3], float a_s, const float a_p[3], float a_out[3]) {
        float d[3], t[3];
        Sub(a_p, a_c, d);
        MulV(a_Q, d, t);
        for (int k = 0; k < 3; ++k) a_out[k] = a_x[k] + a_s * t[k];
    }

    constexpr int kClassSoft = 0, kClassMed = 1, kClassFirm = 2;

    constexpr int kRowClass[kShells] = { kClassSoft, kClassMed, kClassSoft, kClassFirm, kClassFirm, kClassSoft, kClassSoft, kClassSoft, kClassSoft, kClassSoft,
                                         kClassSoft, kClassMed, kClassFirm, kClassFirm, kClassMed, kClassMed, kClassMed, kClassFirm, kClassFirm };

    constexpr const char* kRowBand[kShells] = { "B2", "B3", "B1", "L4", "M4", "L3", "L2", "L1", "M1", "M2", "M3", "U4", "U5", "T3", "U3", "U2", "U1", "T1", "T2" };
    inline int  ClassOf(int a_row) { return (a_row >= 0 && a_row < kShells) ? kRowClass[a_row] : kClassFirm; }
    inline bool OuterColumn(int a_row) { return a_row == 1 || a_row == 3 || a_row == 4 || a_row == 12 || a_row == 13; }
    inline bool TopBand(int a_row) { return a_row == 13 || a_row == 17 || a_row == 18; }

    inline int         PadClass(const Plan& a_pl, int a_i) { return a_pl.meta ? a_pl.cls[a_i] : ClassOf(a_pl.row[a_i]); }
    inline bool        PadHip(const Plan& a_pl, int a_i) { return a_pl.meta ? a_pl.hip[a_i] : OuterColumn(a_pl.row[a_i]); }
    inline bool        PadTop(const Plan& a_pl, int a_i) { return a_pl.meta ? a_pl.top[a_i] : TopBand(a_pl.row[a_i]); }
    inline bool        PadRim(const Plan& a_pl, int a_i) { return a_pl.meta && a_pl.rim[a_i]; }
    inline const char* PadBand(const Plan& a_pl, int a_i) {
        return a_pl.meta ? a_pl.band[a_i] : ((a_pl.row[a_i] >= 0 && a_pl.row[a_i] < kShells) ? kRowBand[a_pl.row[a_i]] : "?");
    }

    inline bool PadMotion(const float a_RA[9], const float a_restU[3], const float a_RM[9], const float a_pM[3], bool a_has, const float a_RS[9], const float a_pS[3],
                          const float a_rest[3], float a_g, float a_gl, float a_gt, float a_Rrel[9], float a_pRest[3], float a_pM2[3], float a_turn = 1.f,
                          const float* a_tip = nullptr) {
        float o[3];
        MulV(a_RA, a_rest, o);
        for (int k = 0; k < 3; ++k) a_pRest[k] = a_restU[k] + o[k];

        float RL[9] = { 1.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 1.f }, LP[3] = { a_pRest[0], a_pRest[1], a_pRest[2] };
        if (a_has && a_tip && a_turn < 1.f) {
            const float t = a_turn > 0.f ? a_turn : 0.f;
            float       Rq[9], d[3], tq[3], tr[3], q[3], dp[3], rv[3], Rt[9], RAt[9], rt[3], w[3], w2[3];
            MulMT(a_RM, a_RS, Rq);
            Sub(a_pS, a_pM, d);
            MulVT(a_RM, d, tq);
            Sub(a_tip, a_rest, tr);
            MulV(Rq, tr, q);
            for (int k = 0; k < 3; ++k) dp[k] = q[k] + tq[k] - a_tip[k];
            RotVec(Rq, rv);
            for (int k = 0; k < 3; ++k) rv[k] *= t;
            RotFromVec(rv, Rt);
            MulM(a_RA, Rt, RAt);
            MulMMT(RAt, a_RA, RL);
            Sub(a_rest, a_tip, rt);
            MulV(Rt, rt, w);
            for (int k = 0; k < 3; ++k) w[k] += a_tip[k] + dp[k];
            MulV(a_RA, w, w2);
            for (int k = 0; k < 3; ++k) LP[k] = a_restU[k] + w2[k];
        } else if (a_has) {
            float Rq[9], RAq[9], d[3], tq[3], t2[3];
            MulMT(a_RM, a_RS, Rq);
            MulM(a_RA, Rq, RAq);
            MulMMT(RAq, a_RA, RL);
            Sub(a_pS, a_pM, d);
            MulVT(a_RM, d, tq);
            MulV(a_RA, tq, t2);
            for (int k = 0; k < 3; ++k) LP[k] = a_restU[k] + t2[k];
        }

        float Rrel[9], RrelG[9], pMG[3], sq = 1.f;
        MulMMT(a_RM, a_RA, Rrel);
        GainMotion3(a_RA, Rrel, a_restU, a_pM, 1.f, a_g, a_gt, a_gl, RrelG, pMG, &sq);

        float d[3], t[3];
        MulM(RrelG, RL, a_Rrel);
        Sub(LP, a_restU, d);
        MulV(RrelG, d, t);
        for (int k = 0; k < 3; ++k) a_pM2[k] = pMG[k] + t[k];
        bool ok = Finite3(a_pM2) && Finite3(a_pRest);
        for (int k = 0; k < 9; ++k) ok = ok && std::isfinite(a_Rrel[k]);
        return ok;
    }

    struct FitRec {
        float before[kShells]{}, after[kShells]{};
        bool  moved[kShells]{};
        int   n{ 0 };
    };
    inline bool PadFit(Plan& a_pl, const float a_patch[kShells][3], const bool a_have[kShells], FitRec& a_o) {
        a_o     = FitRec{};
        Plan p2 = a_pl;
        for (int i = 0; i < p2.nPad && i < kShells; ++i) {
            float tip[3], dv[3];
            for (int k = 0; k < 3; ++k) tip[k] = p2.sC[i][k] + p2.sAx[i][k] * (p2.sHl[i] + p2.sR[i]);
            Sub(a_patch[i], tip, dv);
            a_o.before[i] = Finite3(dv) ? Len(dv) : -1.f;
            if (!a_have[i] || !Finite3(dv)) {
                a_o.after[i] = a_o.before[i];
                continue;
            }
            for (int k = 0; k < 3; ++k) {
                p2.sC[i][k] += dv[k];
                p2.pivM[i][k] += dv[k];
                p2.rest[i][k] += dv[k];
            }
            if (!Finite3(p2.sC[i]) || !(Len(p2.sC[i]) < 80.f)) return false;
            for (int k = 0; k < 3; ++k) tip[k] = p2.sC[i][k] + p2.sAx[i][k] * (p2.sHl[i] + p2.sR[i]);
            Sub(a_patch[i], tip, dv);
            a_o.after[i] = Len(dv);
            a_o.moved[i] = true;
            ++a_o.n;
        }
        for (int q = 0; q < p2.nRing; ++q) {
            float v[3];
            Sub(p2.sC[p2.ringA[q]], p2.sC[p2.ringB[q]], v);
            p2.ringL[q] = Len(v);
            if (!std::isfinite(p2.ringL[q])) return false;
        }
        a_pl = p2;
        return true;
    }

    constexpr int kMaxNet = 3 * kShells;
    struct Net {
        int   n{ 0 }, nRow{ 0 }, nCol{ 0 }, nEdge{ 0 }, nSkip{ 0 };
        int   a[kMaxNet]{}, b[kMaxNet]{};
        float L[kMaxNet]{};
        bool  edge[kMaxNet]{};
    };
    inline int NetBandOf(int a_row) {
        if (a_row < 0 || a_row >= kShells) return -1;
        switch (kRowBand[a_row][0]) {
        case 'B': return 0;
        case 'L': return 1;
        case 'M': return 2;
        case 'U': return 3;
        case 'T': return 4;
        default: return -1;
        }
    }
    inline int  NetNumOf(int a_row) { return (a_row >= 0 && a_row < kShells) ? kRowBand[a_row][1] - '0' : -1; }

    inline int NetBandOfName(const char* a_b) {
        if (!a_b) return -1;
        switch (a_b[0]) {
        case 'B': return 0;
        case 'L': return 1;
        case 'M': return 2;
        case 'U': return 3;
        case 'T': return 4;
        default: return -1;
        }
    }
    inline bool NetPlan(const Plan& a_pl, Net& o) {
        o = Net{};
        if (a_pl.nPad < 2 || a_pl.nPad > kShells) return false;
        int at[5][10];
        for (auto& rr : at)
            for (int& x : rr) x = -1;
        int top[5] = { 0, 0, 0, 0, 0 };
        if (a_pl.meta)
            for (int i = 0; i < a_pl.nPad; ++i) {
                const int bd = NetBandOfName(a_pl.band[i]), nm = a_pl.band[i][1] - '0';
                if (bd >= 0 && nm > top[bd]) top[bd] = nm;
            }
        else
            for (int r = 0; r < kShells; ++r) {
                const int bd = NetBandOf(r), nm = NetNumOf(r);
                if (bd >= 0 && nm > top[bd]) top[bd] = nm;
            }
        float sEnd[kShells][3];
        for (int i = 0; i < a_pl.nPad; ++i) {
            const int bd = a_pl.meta ? NetBandOfName(a_pl.band[i]) : NetBandOf(a_pl.row[i]), nm = a_pl.meta ? a_pl.band[i][1] - '0' : NetNumOf(a_pl.row[i]);
            if (bd < 0 || nm < 1 || nm > 9) return false;
            at[bd][nm] = i;
            for (int k = 0; k < 3; ++k) sEnd[i][k] = a_pl.sC[i][k] + a_pl.sAx[i][k] * a_pl.sHl[i];
            if (!Finite3(sEnd[i]) || !Finite3(a_pl.sC[i])) return false;
        }
        const auto add = [&](int x, int y, bool col) -> bool {
            const int a = (std::min)(x, y), b = (std::max)(x, y);
            for (int r = 0; r < o.n; ++r)
                if (o.a[r] == a && o.b[r] == b) return true;
            if (o.n >= kMaxNet) return false;
            float v[3];
            Sub(a_pl.sC[a], a_pl.sC[b], v);
            const float L = Len(v);
            if (!std::isfinite(L)) return false;
            o.a[o.n]    = a;
            o.b[o.n]    = b;
            o.L[o.n]    = L;
            o.edge[o.n] = PadClass(a_pl, a) != PadClass(a_pl, b);
            o.nEdge += o.edge[o.n] ? 1 : 0;
            ++(col ? o.nCol : o.nRow);
            ++o.n;
            return true;
        };
        for (int bd = 0; bd < 5; ++bd)
            for (int nm = 1; nm < top[bd]; ++nm) {
                const int x = at[bd][nm], y = at[bd][nm + 1];
                if (x < 0 || y < 0) {
                    ++o.nSkip;
                    continue;
                }
                if (!add(x, y, false)) return false;
            }
        for (int bd = 0; bd + 1 < 5; ++bd)
            for (int dir = 0; dir < 2; ++dir) {
                const int from = dir ? bd + 1 : bd, to = dir ? bd : bd + 1;
                for (int nm = 1; nm < 10; ++nm) {
                    const int x = at[from][nm];
                    if (x < 0) continue;
                    int   best  = -1;
                    float bestD = 0.f;
                    for (int m2 = 1; m2 < 10; ++m2) {
                        const int y = at[to][m2];
                        if (y < 0) continue;
                        float v[3];
                        Sub(sEnd[x], sEnd[y], v);
                        const float d = Dot(v, v);
                        if (best < 0 || d < bestD) {
                            best  = y;
                            bestD = d;
                        }
                    }
                    if (best >= 0 && !add(x, best, true)) return false;
                }
            }
        return o.n > 0;
    }

    constexpr float kLeashOutU = 0.3f, kLeashTanU = 0.5f;
    inline bool LeashWindow(float a_inU, float a_size, float a_lo[3], float a_hi[3]) {
        const float in = a_inU * a_size;
        a_lo[0] = -in * kU2M;
        a_hi[0] = kLeashOutU * kU2M;
        a_lo[1] = a_lo[2] = -kLeashTanU * kU2M;
        a_hi[1] = a_hi[2] = kLeashTanU * kU2M;
        bool ok = true;
        for (int k = 0; k < 3; ++k) ok = ok && std::isfinite(a_lo[k]) && std::isfinite(a_hi[k]) && a_lo[k] < a_hi[k];
        return ok;
    }
    inline void LeashBasis(const float a_ax[3], float a_b[3][3]) {
        float t1[3], t2[3];
        Perp(a_ax, t1);
        Cross(a_ax, t1, t2);
        for (int k = 0; k < 3; ++k) {
            a_b[0][k] = a_ax[k];
            a_b[1][k] = t1[k];
            a_b[2][k] = t2[k];
        }
    }

    inline float CoreFingerN(float a_n) { return (a_n > 0.f && std::isfinite(a_n)) ? a_n : 0.f; }

    inline float CorePinchN(float a_k, float a_massKg, float a_hzIn, float a_sbM) {
        if (!(a_sbM > 0.f)) return 0.f;
        return PpbBreast::MassModel::PinchForceN(a_k, a_massKg, a_hzIn, 1.f, PpbBreast::MassModel::BoxKeys{}.inS, a_sbM, 1.f);
    }

    inline void TouchZeta(Params& a_p, bool a_touched, float a_tz) {
        if (!a_touched || !(a_tz > 0.f)) return;
        a_p.zeta   = (std::max)(a_p.zeta, a_tz);
        a_p.zeta45 = (std::max)(a_p.zeta45, a_tz);
    }

    inline bool RootEdge(int a_row) {
        if (a_row < 0 || a_row >= kShells) return false;
        const char* b = kRowBand[a_row];
        return b[0] == 'B' || b[0] == 'T' || b[1] == '1' || OuterColumn(a_row);
    }

    inline bool CoreBox(float a_sbM, float a_lo[3], float a_hi[3], float a_ax[3][3]) {
        if (!(a_sbM > 0.f) || !std::isfinite(a_sbM)) return false;
        if (!PpbBreast::MassModel::BoxRows(a_sbM, 0, PpbBreast::MassModel::BoxKeys{}, a_lo, a_hi)) return false;
        static constexpr float kAx[3][3] = { { 1.f, 0.f, 0.f }, { 0.f, 0.f, 1.f }, { 0.f, -1.f, 0.f } };
        bool ok = true;
        for (int k = 0; k < 3; ++k) {
            for (int q = 0; q < 3; ++q) a_ax[k][q] = kAx[k][q];
            ok = ok && std::isfinite(a_lo[k]) && std::isfinite(a_hi[k]) && a_lo[k] < a_hi[k];
        }
        return ok;
    }

    constexpr float kTetherBigU = 50.f;

    inline float TetherL(float a_g, float a_size, float a_u, float a_loS) {
        if (!std::isfinite(a_u) || !(a_u > 0.f) || !std::isfinite(a_size) || !(a_size > 0.f)) return 0.f;
        const float g = std::isfinite(a_g) ? (a_g < 0.f ? 0.f : (a_g > 1.f ? 1.f : a_g)) : 0.f;
        const float s = std::isfinite(a_loS) ? (a_loS < 0.f ? 0.f : (a_loS > 1.f ? 1.f : a_loS)) : 0.f;
        const float L = a_u * a_size * (s + (1.f - s) * g);
        return (std::isfinite(L) && L > 0.f) ? L : 0.f;
    }

    inline bool TetherBasis(const float a_ax[3], const float a_up[3], float a_b[3][3]) {
        if (!Finite3(a_ax) || !Finite3(a_up)) return false;
        const float la = Len(a_ax);
        if (!(la > 1e-9f)) return false;
        float x[3], u[3], t[3];
        for (int k = 0; k < 3; ++k) x[k] = a_ax[k] * (1.f / la);
        const float d = Dot(a_up, x);
        for (int k = 0; k < 3; ++k) u[k] = a_up[k] - x[k] * d;
        if (!(Len(u) >= 0.3f)) Perp(x, u);
        const float lu = Len(u);
        if (!(lu > 1e-9f)) return false;
        for (int k = 0; k < 3; ++k) u[k] = u[k] * (1.f / lu);
        Cross(x, u, t);
        for (int k = 0; k < 3; ++k) {
            a_b[0][k] = x[k];
            a_b[1][k] = u[k];
            a_b[2][k] = t[k];
        }
        return Finite3(x) && Finite3(u) && Finite3(t);
    }

    inline bool TetherWindow(float a_LM, float a_lo[3], float a_hi[3]) {
        if (!std::isfinite(a_LM) || !(a_LM > 0.f)) return false;
        const float big = kTetherBigU * kU2M;
        a_lo[0] = -big;
        a_hi[0] = a_LM;
        a_lo[1] = a_lo[2] = -big;
        a_hi[1] = a_hi[2] = big;
        return true;
    }

    inline bool TetherBox(float a_lcM, float a_lo[3], float a_hi[3], float a_ax[3][3]) {
        if (!std::isfinite(a_lcM) || !(a_lcM > 0.f)) return false;
        static constexpr float kAx[3][3] = { { 1.f, 0.f, 0.f }, { 0.f, 0.f, 1.f }, { 0.f, -1.f, 0.f } };
        const float big = kTetherBigU * kU2M;
        a_lo[0] = -a_lcM;
        a_hi[0] = a_lcM;
        a_lo[1] = -a_lcM;
        a_hi[1] = a_lcM;
        a_lo[2] = -big;
        a_hi[2] = a_lcM;
        bool ok = true;
        for (int k = 0; k < 3; ++k) {
            for (int q = 0; q < 3; ++q) a_ax[k][q] = kAx[k][q];
            ok = ok && std::isfinite(a_lo[k]) && std::isfinite(a_hi[k]) && a_lo[k] < a_hi[k];
        }
        return ok;
    }

    inline bool LeashWindowT(float a_inU, float a_size, float a_outU, float a_tanU, float a_lo[3], float a_hi[3]) {
        const float in = a_inU * a_size;
        a_lo[0] = -in * kU2M;
        a_hi[0] = a_outU * kU2M;
        a_lo[1] = a_lo[2] = -a_tanU * kU2M;
        a_hi[1] = a_hi[2] = a_tanU * kU2M;
        bool ok = true;
        for (int k = 0; k < 3; ++k) ok = ok && std::isfinite(a_lo[k]) && std::isfinite(a_hi[k]) && a_lo[k] < a_hi[k];
        return ok;
    }

    inline bool PadMotionAxial(int a_mode, const float a_RA[9], const float a_restU[3], const float a_RM[9], const float a_pM[3], const float a_RS[9], const float a_pS[3],
                               const float a_rest[3], const float a_ax[3], float a_ext, float a_inU, float a_outU, const float* a_RI, const float* a_pI, const float* a_iRest,
                               const float* a_oRestI, float a_iInU, float a_iOutU, float a_g, float a_gl, float a_gt, float a_Rrel[9], float a_pRest[3], float a_pM2[3],
                               float* a_aOut, float* a_bOut) {
        float tipW[3], axW[3], d[3], q[3], a = 0.f, b = 0.f;
        MulV(a_RS, a_ax, axW);
        for (int k = 0; k < 3; ++k) tipW[k] = a_pS[k] + axW[k] * a_ext;
        if (a_mode == 2 && a_RI && a_pI && a_iRest && a_oRestI) {
            Sub(tipW, a_pI, d);
            MulVT(a_RI, d, q);
            for (int k = 0; k < 3; ++k) q[k] -= a_oRestI[k] + a_ax[k] * a_ext;
            a = Dot(q, a_ax);
            Sub(a_pI, a_pM, d);
            MulVT(a_RM, d, q);
            for (int k = 0; k < 3; ++k) q[k] -= a_iRest[k];
            b = Dot(q, a_ax);
            b = b < -a_iInU ? -a_iInU : (b > a_iOutU ? a_iOutU : b);
        } else {
            Sub(tipW, a_pM, d);
            MulVT(a_RM, d, q);
            for (int k = 0; k < 3; ++k) q[k] -= a_rest[k] + a_ax[k] * a_ext;
            a = Dot(q, a_ax);
        }
        a = a < -a_inU ? -a_inU : (a > a_outU ? a_outU : a);
        if (!std::isfinite(a) || !std::isfinite(b)) return false;
        float s[3], sp[3], tip[3];
        for (int k = 0; k < 3; ++k) {
            s[k]   = a_rest[k] + a_ax[k] * (a + b);
            tip[k] = a_rest[k] + a_ax[k] * a_ext;
        }
        MulV(a_RM, s, sp);
        for (int k = 0; k < 3; ++k) sp[k] += a_pM[k];
        if (a_aOut) *a_aOut = a;
        if (a_bOut) *a_bOut = b;
        return PadMotion(a_RA, a_restU, a_RM, a_pM, true, a_RM, sp, a_rest, a_g, a_gl, a_gt, a_Rrel, a_pRest, a_pM2, 0.f, tip);
    }

    inline void NeighbourShare(const Net& a_net, int a_n, const float* a_own, float a_share, float* a_out, int* a_by) {
        for (int i = 0; i < a_n; ++i) {
            a_out[i] = a_own[i];
            if (a_by) a_by[i] = -1;
        }
        if (!(a_share > 0.f)) return;
        for (int q = 0; q < a_net.n; ++q) {
            const int a = a_net.a[q], b = a_net.b[q];
            if (a < 0 || b < 0 || a >= a_n || b >= a_n) continue;
            const float va = a_share * a_own[b], vb = a_share * a_own[a];
            if (va > a_out[a]) { a_out[a] = va; if (a_by) a_by[a] = b; }
            if (vb > a_out[b]) { a_out[b] = vb; if (a_by) a_by[b] = a; }
        }
    }

    inline bool SkinNormalAt(const float a_x[3], const float (*a_p)[3], const float (*a_n)[3], const bool* a_ok, int a_cnt, float a_sig, float a_out[3]) {
        if (!(a_sig > 0.f) || !Finite3(a_x)) return false;
        double       s[3] = { 0.0, 0.0, 0.0 };
        const double k    = 1.0 / (2.0 * static_cast<double>(a_sig) * a_sig);
        for (int i = 0; i < a_cnt; ++i) {
            if (!a_ok[i]) continue;
            const double dx = a_x[0] - a_p[i][0], dy = a_x[1] - a_p[i][1], dz = a_x[2] - a_p[i][2];
            const double nl = std::sqrt(static_cast<double>(a_n[i][0]) * a_n[i][0] + static_cast<double>(a_n[i][1]) * a_n[i][1] + static_cast<double>(a_n[i][2]) * a_n[i][2]);
            if (!(nl > 1e-9)) continue;
            const double w = std::exp(-(dx * dx + dy * dy + dz * dz) * k) / nl;
            for (int j = 0; j < 3; ++j) s[j] += w * a_n[i][j];
        }
        const double l = std::sqrt(s[0] * s[0] + s[1] * s[1] + s[2] * s[2]);
        if (!(l > 1e-12) || !std::isfinite(l)) return false;
        for (int j = 0; j < 3; ++j) a_out[j] = static_cast<float>(s[j] / l);
        return Finite3(a_out);
    }

    inline float SegSegB(const float p1[3], const float q1[3], const float p2[3], const float q2[3], float c1[3], float c2[3]) {
        double d1[3], d2[3], r[3];
        for (int i = 0; i < 3; ++i) { d1[i] = q1[i] - p1[i]; d2[i] = q2[i] - p2[i]; r[i] = p1[i] - p2[i]; }
        const double A = d1[0] * d1[0] + d1[1] * d1[1] + d1[2] * d1[2], E = d2[0] * d2[0] + d2[1] * d2[1] + d2[2] * d2[2], F = d2[0] * r[0] + d2[1] * r[1] + d2[2] * r[2];
        double       s = 0.0, t = 0.0;
        auto         cl = [](double v) { return v < 0.0 ? 0.0 : (v > 1.0 ? 1.0 : v); };
        if (A <= 1e-12 && E <= 1e-12) {
        } else if (A <= 1e-12) {
            t = cl(F / E);
        } else {
            const double C = d1[0] * r[0] + d1[1] * r[1] + d1[2] * r[2];
            if (E <= 1e-12) s = cl(-C / A);
            else {
                const double B = d1[0] * d2[0] + d1[1] * d2[1] + d1[2] * d2[2], den = A * E - B * B;
                s = den > 1e-12 ? cl((B * F - C * E) / den) : 0.0;
                t = (B * s + F) / E;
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

    inline bool FingerOnSkin(const float a_pa[3], const float a_pb[3], float a_pr, const float a_c[3], const float a_ax[3], float a_hl, float a_r, float a_reach,
                             const float (*a_anc)[3], const float (*a_ancN)[3], const bool* a_ok, int a_cnt, float a_sig, float a_p0, float a_p1, float a_nIn[3],
                             float* a_depth, float* a_cos) {
        float s0[3], s1[3], cs[3], cp[3];
        for (int k = 0; k < 3; ++k) { s0[k] = a_c[k] - a_ax[k] * a_hl; s1[k] = a_c[k] + a_ax[k] * a_hl; }
        const float d = SegSegB(s0, s1, a_pa, a_pb, cs, cp);
        if (!std::isfinite(d) || !(d < a_r + a_pr + a_reach)) return false;
        float u[3];
        if (d > 1e-5f) for (int k = 0; k < 3; ++k) u[k] = (cp[k] - cs[k]) / d;
        else for (int k = 0; k < 3; ++k) u[k] = a_ax[k];
        float x[3], n[3];
        for (int k = 0; k < 3; ++k) x[k] = cs[k] + u[k] * a_r;
        if (!SkinNormalAt(x, a_anc, a_ancN, a_ok, a_cnt, a_sig, n)) for (int k = 0; k < 3; ++k) n[k] = u[k];
        const float sup  = (std::max)(Dot(s0, n), Dot(s1, n)) + a_r;
        const float pin  = (std::min)(Dot(a_pa, n), Dot(a_pb, n)) - a_pr;
        float       dep  = sup - pin;
        float       v[3] = { cp[0] - cs[0], cp[1] - cs[1], cp[2] - cs[2] };
        const float al   = Dot(v, n);
        float       side[3] = { v[0] - n[0] * al, v[1] - n[1] * al, v[2] - n[2] * al };
        const float sl   = Len(side), R = a_r + a_pr;

        const float p1 = a_p1 < R ? a_p1 : R, p0 = a_p0 < p1 ? a_p0 : p1;
        if (!(dep > 0.f) || !(sl < p1) || !std::isfinite(dep)) return false;
        float w = 1.f;
        if (sl > p0 && p1 > p0) {
            const float x = 1.f - (sl - p0) / (p1 - p0);
            w             = x <= 0.f ? 0.f : (x >= 1.f ? 1.f : x * x * (3.f - 2.f * x));
        }
        dep *= w;
        if (!(dep > 0.f)) return false;
        for (int k = 0; k < 3; ++k) a_nIn[k] = -n[k];
        *a_depth = dep;
        if (a_cos) *a_cos = Dot(u, n);
        return true;
    }

    inline bool PadMotionSurface(int a_mode, const float a_RA[9], const float a_restU[3], const float a_RM[9], const float a_pM[3], const float a_RS[9], const float a_pS[3],
                                 const float a_rest[3], const float a_ax[3], float a_ext, float a_inU, float a_outU, const float* a_RI, const float* a_pI, const float* a_iRest,
                                 const float* a_oRestI, float a_iInU, float a_iOutU, float a_g, float a_gl, float a_gt, bool a_touch, const float a_nIn[3], float a_fDepth,
                                 float a_budget, float a_Rrel[9], float a_pRest[3], float a_pM2[3], float* a_aOut, float* a_bOut, float* a_sOut) {
        float a = 0.f, b = 0.f;
        if (a_sOut) *a_sOut = 0.f;
        if (!PadMotionAxial(a_mode, a_RA, a_restU, a_RM, a_pM, a_RS, a_pS, a_rest, a_ax, a_ext, a_inU, a_outU, a_RI, a_pI, a_iRest, a_oRestI, a_iInU, a_iOutU, a_g, a_gl, a_gt,
                            a_Rrel, a_pRest, a_pM2, &a, &b)) return false;
        if (a_aOut) *a_aOut = a;
        if (a_bOut) *a_bOut = b;
        if (!a_touch) return true;
        const float in0 = (a + b) * Dot(a_ax, a_nIn);
        float       up  = a_fDepth > in0 ? a_fDepth - in0 : 0.f;
        if (in0 + up > a_budget) up = a_budget > in0 ? a_budget - in0 : 0.f;
        if (!std::isfinite(up)) return false;
        if (!(up > 0.f)) return true;
        float s[3], sp[3], tip[3];
        for (int k = 0; k < 3; ++k) {
            s[k]   = a_rest[k] + a_ax[k] * (a + b) + a_nIn[k] * up;
            tip[k] = a_rest[k] + a_ax[k] * a_ext;
        }
        MulV(a_RM, s, sp);
        for (int k = 0; k < 3; ++k) sp[k] += a_pM[k];
        if (a_sOut) *a_sOut = up;
        return PadMotion(a_RA, a_restU, a_RM, a_pM, true, a_RM, sp, a_rest, a_g, a_gl, a_gt, a_Rrel, a_pRest, a_pM2, 0.f, tip);
    }

    inline bool PlaceOnSkin(float a_d[3], float a_s[3], float a_r, const float a_hp[3], const float a_hn[3], float a_gap, float* a_before, float* a_after) {
        float n[3] = { a_hn[0], a_hn[1], a_hn[2] }, ax[3];
        const float nl = Len(n);
        if (!(nl > 1e-6f) || !std::isfinite(a_gap)) return false;
        for (int k = 0; k < 3; ++k) { n[k] /= nl; ax[k] = a_s[k] - a_d[k]; }
        const float al = Len(ax);
        if (!(al > 1e-6f)) return false;
        for (int k = 0; k < 3; ++k) ax[k] /= al;
        const float h0 = (std::max)(Dot(a_d, n), Dot(a_s, n)) + a_r - Dot(a_hp, n);
        const float c  = Dot(ax, n);
        float       mv[3];
        if (c >= 0.25f) for (int k = 0; k < 3; ++k) mv[k] = ax[k] * (a_gap - h0) / c;
        else for (int k = 0; k < 3; ++k) mv[k] = n[k] * (a_gap - h0);
        float d2[3], s2[3];
        for (int k = 0; k < 3; ++k) { d2[k] = a_d[k] + mv[k]; s2[k] = a_s[k] + mv[k]; }
        if (!Finite3(d2) || !Finite3(s2)) return false;
        for (int k = 0; k < 3; ++k) { a_d[k] = d2[k]; a_s[k] = s2[k]; }
        if (a_before) *a_before = h0;
        if (a_after) *a_after = (std::max)(Dot(a_d, n), Dot(a_s, n)) + a_r - Dot(a_hp, n);
        return true;
    }

    constexpr float kGradZ0 = 68.f, kGradZ1 = 74.5f, kGradX0 = 6.f, kGradX1 = 11.f;
    inline float Smooth01(float a_x) {
        const float x = a_x < 0.f ? 0.f : (a_x > 1.f ? 1.f : a_x);
        return x * x * (3.f - 2.f * x);
    }
    inline float GradOf(const float a_bind[3]) {
        if (!Finite3(a_bind)) return 0.f;
        const float h = Smooth01((a_bind[2] - kGradZ0) / (kGradZ1 - kGradZ0)), l = Smooth01((std::fabs(a_bind[0]) - kGradX0) / (kGradX1 - kGradX0));
        const float g = (1.f - h) * (1.f - l);
        return std::isfinite(g) ? (g < 0.f ? 0.f : (g > 1.f ? 1.f : g)) : 0.f;
    }

    inline float DentMaxU(float a_size, float a_lo, float a_hi) {
        if (!std::isfinite(a_lo) || !(a_lo > 0.f)) return 0.f;
        const float hi = (std::isfinite(a_hi) && a_hi >= a_lo) ? a_hi : a_lo;
        const float v  = a_lo * a_size;
        return std::isfinite(v) ? (v < a_lo ? a_lo : (v > hi ? hi : v)) : a_lo;
    }

    inline float DentBudgetU(float a_g, float a_dentMax, float a_topS) {
        const float t = std::isfinite(a_topS) ? (a_topS < 0.f ? 0.f : (a_topS > 1.f ? 1.f : a_topS)) : 0.f;
        const float g = std::isfinite(a_g) ? (a_g < 0.f ? 0.f : (a_g > 1.f ? 1.f : a_g)) : 0.f;
        const float v = a_dentMax * (t + (1.f - t) * g);
        return std::isfinite(v) && v > 0.f ? v : 0.f;
    }

    inline bool RotAToB(const float a_a[3], const float a_b[3], float a_R[9]) {
        const float la = Len(a_a), lb = Len(a_b);
        if (!(la > 1e-6f) || !(lb > 1e-6f)) return false;
        float a[3], b[3], v[3];
        for (int k = 0; k < 3; ++k) { a[k] = a_a[k] / la; b[k] = a_b[k] / lb; }
        Cross(a, b, v);
        const float c = Dot(a, b);
        if (!(c > -0.999f)) return false;
        const float f = 1.f / (1.f + c);
        const float vx[9] = { 0.f, -v[2], v[1], v[2], 0.f, -v[0], -v[1], v[0], 0.f };
        float vx2[9];
        MulM(vx, vx, vx2);
        for (int k = 0; k < 9; ++k) a_R[k] = ((k == 0 || k == 4 || k == 8) ? 1.f : 0.f) + vx[k] + vx2[k] * f;
        bool ok = true;
        for (int k = 0; k < 9; ++k) ok = ok && std::isfinite(a_R[k]);
        return ok;
    }
    inline bool PlaceCarried(const float a_herPt[3], const float a_herN[3], const float a_refN[3], float a_size, const float a_dRel[3], const float a_sRel[3], float a_r,
                             float a_dOut[3], float a_sOut[3], float& a_rOut) {
        float R[9];
        if (!Finite3(a_herPt) || !Finite3(a_dRel) || !Finite3(a_sRel) || !std::isfinite(a_size) || !(a_size > 0.f) || !RotAToB(a_refN, a_herN, R)) return false;
        float d[3], s[3], td[3], ts[3];
        for (int k = 0; k < 3; ++k) { d[k] = a_dRel[k] * a_size; s[k] = a_sRel[k] * a_size; }
        MulV(R, d, td);
        MulV(R, s, ts);
        for (int k = 0; k < 3; ++k) { a_dOut[k] = a_herPt[k] + td[k]; a_sOut[k] = a_herPt[k] + ts[k]; }
        a_rOut = a_r * a_size;
        return Finite3(a_dOut) && Finite3(a_sOut) && std::isfinite(a_rOut) && a_rOut > 0.05f && a_rOut < 40.f;
    }

    struct RowMeta {
        int   cls{ kClassFirm };
        bool  hip{ false }, top{ false }, rim{ false };
        float grad{ 0.f };
        char  band[4]{};
    };
    inline bool PlanCarried(const Plan& a_base, int a_n, const float a_deep[][3], const float a_surf[][3], const float* a_r, const RowMeta* a_meta, const Params& a_p,
                            Plan& o) {
        o = a_base;
        o.ok  = false;
        o.why = nullptr;
        if (!a_base.ok || a_n < 1 || a_n > kShells) { o.why = "the carried plan has no base / no row"; return false; }
        o.nPad    = a_n;
        o.nMapped = 0;
        o.nDown   = 0;
        o.swapped = 0;
        o.nRing   = 0;
        o.meta    = true;
        o.shellKg = a_base.massKg > 0.f ? a_p.massKg * (1.f - a_p.coreShare) / static_cast<float>(a_n) : a_base.shellKg;
        float rSum = 0.f;
        for (int i = 0; i < a_n; ++i) {
            float ax[3];
            Sub(a_surf[i], a_deep[i], ax);
            const float L = Len(ax);
            if (!Finite3(a_deep[i]) || !Finite3(a_surf[i]) || !(L > 0.01f) || !(a_r[i] > 0.05f && a_r[i] < 40.f)) { o.why = "a carried capsule is not a number / shorter than 0.01 u / its radius out of 0.05 - 40 u"; return false; }
            o.row[i]    = i;
            o.mapped[i] = true;
            o.mapT[i]   = 0.f;
            ++o.nMapped;
            for (int k = 0; k < 3; ++k) {
                ax[k] /= L;
                o.sC[i][k]   = (a_deep[i][k] + a_surf[i][k]) * 0.5f;
                o.sAx[i][k]  = ax[k];
                o.pivS[i][k] = a_deep[i][k] - o.sC[i][k];
                o.pivM[i][k] = a_deep[i][k] - o.c[k];
                o.rest[i][k] = o.sC[i][k] - o.c[k];
            }
            if (!(Len(o.sC[i]) < 80.f)) { o.why = "a carried capsule is not within 80 u of her COM"; return false; }
            o.sHl[i] = L * 0.5f;
            o.sR[i]  = a_r[i];
            rSum += a_r[i];
            o.down[i] = ax[2] < -0.5f;
            o.nDown += o.down[i] ? 1 : 0;
            o.cls[i]  = a_meta[i].cls;
            o.hip[i]  = a_meta[i].hip;
            o.top[i]  = a_meta[i].top;
            o.rim[i]  = a_meta[i].rim;
            o.grad[i] = a_meta[i].grad;
            for (int k = 0; k < 4; ++k) o.band[i][k] = a_meta[i].band[k];
            o.band[i][3] = '\0';
        }
        if (o.nDown == 0) {
            int lo = 0;
            for (int i = 1; i < a_n; ++i) if (o.sAx[i][2] < o.sAx[lo][2]) lo = i;
            o.down[lo] = true;
            o.nDown    = 1;
        }
        o.rRef = rSum / static_cast<float>(a_n);
        for (int i = 0; i < a_n; ++i) {
            const float L = (2.f * o.sHl[i] + 2.f * o.sR[i]) * kU2M, rr = o.sR[i] * kU2M;
            o.shellI[i] = (std::max)(o.shellKg * (L * L / 12.f + rr * rr / 4.f), o.shellKg * rr * rr * 0.4f);
        }
        if (a_p.ring > 0.f && a_n >= 2) {
            float sEnd[kShells][3];
            for (int i = 0; i < a_n; ++i)
                for (int k = 0; k < 3; ++k) sEnd[i][k] = o.sC[i][k] + o.sAx[i][k] * o.sHl[i];
            for (int i = 0; i < a_n; ++i) {
                std::pair<float, int> d[kShells - 1];
                int                   n = 0;
                for (int j = 0; j < a_n; ++j) {
                    if (j == i) continue;
                    float v[3];
                    Sub(sEnd[i], sEnd[j], v);
                    d[n++] = { Len(v), j };
                }
                std::sort(d, d + n);
                for (int q = 0; q < 3 && q < n; ++q) {
                    const int a = (std::min)(i, d[q].second), b = (std::max)(i, d[q].second);
                    bool      have = false;
                    for (int r = 0; r < o.nRing; ++r) have = have || (o.ringA[r] == a && o.ringB[r] == b);
                    if (have || o.nRing >= kMaxRings) continue;
                    float v[3];
                    Sub(o.sC[a], o.sC[b], v);
                    o.ringA[o.nRing] = a;
                    o.ringB[o.nRing] = b;
                    o.ringL[o.nRing] = Len(v);
                    ++o.nRing;
                }
            }
            if (o.nRing <= 0) { o.why = "no ring rod could be planned"; return false; }
        }
        o.ok = true;
        return true;
    }

    constexpr float kInnerRU      = 2.16804f;
    constexpr float kInnerOutU    = 0.3f;
    constexpr int   kMaxInnerRing = 6 * kShells;
    struct Inner {
        bool        ok{ false };
        const char* why{ nullptr };
        int         n{ 0 };
        float       iC[kShells][3]{}, iAx[kShells][3]{}, iHl[kShells]{}, iR[kShells]{};
        float       iPivS[kShells][3]{}, iPivM[kShells][3]{}, iRest[kShells][3]{};
        float       oPivI[kShells][3]{}, oRestI[kShells][3]{};
        float       gapU[kShells]{};
        float       massKg{ 0.f }, inKg{ 0.f }, outKg{ 0.f }, massI{ 0.f };
        float       iI[kShells]{}, oI[kShells]{};
        int         nRing{ 0 };
        int         ringI[kMaxInnerRing]{}, ringO[kMaxInnerRing]{};
        float       ringL[kMaxInnerRing]{};
    };
    inline float RodInertia(float a_kg, float a_hl, float a_r) {
        const float L = (2.f * a_hl + 2.f * a_r) * kU2M, rr = a_r * kU2M;
        return (std::max)(a_kg * (L * L / 12.f + rr * rr / 4.f), a_kg * rr * rr * 0.4f);
    }
    inline bool InnerPlan(const Plan& a_pl, const float a_gapU[kShells], float a_rI, float a_massKg, float a_massShare, float a_innerShare, const int* a_pairA,
                          const int* a_pairB, int a_nPair, Inner& o) {
        o = Inner{};
        if (!a_pl.ok || a_pl.nPad < 1 || a_pl.nPad > kShells) { o.why = "the plan has no pad"; return false; }
        if (!(a_massKg > 0.01f) || !(a_massShare > 0.f) || !(a_innerShare > 0.f) || !(a_massShare + a_innerShare < 1.f)) {
            o.why = "hbInnerMassShare / hbInnerShare out of range (each above 0, together below 1)";
            return false;
        }
        if (!(a_rI > 0.05f && a_rI < 40.f)) { o.why = "the inner radius is out of 0.05 - 40 u"; return false; }
        const int n = a_pl.nPad;
        o.n      = n;
        o.massKg = a_massKg * a_massShare;
        o.inKg   = a_massKg * a_innerShare / static_cast<float>(n);
        o.outKg  = a_massKg * (1.f - a_massShare - a_innerShare) / static_cast<float>(n);
        o.massI  = a_pl.massKg > 0.f ? a_pl.massI * (o.massKg / a_pl.massKg) : a_pl.massI;
        for (int i = 0; i < n; ++i) {
            const float gap = a_gapU[i], hl = a_pl.sHl[i];
            if (!std::isfinite(gap) || gap < 0.f) { o.why = "an inner's gap is not a number / below 0"; return false; }
            float tipO[3], tipI[3], ic[3];
            for (int k = 0; k < 3; ++k) {
                const float ax = a_pl.sAx[i][k];
                tipO[k] = a_pl.sC[i][k] + ax * (hl + a_pl.sR[i]);
                tipI[k] = tipO[k] - ax * gap;
                ic[k]   = tipI[k] - ax * (hl + a_rI);
            }
            for (int k = 0; k < 3; ++k) {
                const float ax = a_pl.sAx[i][k];
                o.iC[i][k]     = ic[k];
                o.iAx[i][k]    = ax;
                o.iPivS[i][k]  = -ax * hl;
                o.iPivM[i][k]  = ic[k] - ax * hl - a_pl.c[k];
                o.iRest[i][k]  = ic[k] - a_pl.c[k];
                o.oPivI[i][k]  = a_pl.sC[i][k] + a_pl.pivS[i][k] - ic[k];
                o.oRestI[i][k] = a_pl.sC[i][k] - ic[k];
            }
            if (!Finite3(o.iC[i]) || !(Len(o.iC[i]) < 80.f)) { o.why = "an inner is not a number / not within 80 u of her COM"; return false; }
            o.iHl[i]  = hl;
            o.iR[i]   = a_rI;
            o.gapU[i] = gap;
            o.iI[i]   = RodInertia(o.inKg, hl, a_rI);
            o.oI[i]   = RodInertia(o.outKg, hl, a_pl.sR[i]);
        }
        for (int q = 0; q < a_nPair; ++q) {
            const int a = a_pairA[q], b = a_pairB[q];
            if (a < 0 || b < 0 || a >= n || b >= n || a == b) { o.why = "a ring pair is not two pads of the plan"; return false; }
            const auto add = [&](int in, int out) -> bool {
                if (PadClass(a_pl, out) == kClassFirm) return true;
                if (o.nRing >= kMaxInnerRing) return false;
                float v[3];
                Sub(o.iC[in], a_pl.sC[out], v);
                o.ringI[o.nRing] = in;
                o.ringO[o.nRing] = out;
                o.ringL[o.nRing] = Len(v);
                ++o.nRing;
                return std::isfinite(o.ringL[o.nRing - 1]);
            };
            if (!add(a, b) || !add(b, a)) { o.why = "a ring rod is not a number / too many ring rods"; return false; }
        }
        o.ok = true;
        return true;
    }

    inline float SegDist(const float a_p[3], const float a_a[3], const float a_b[3]) {
        float ab[3], ap[3];
        Sub(a_b, a_a, ab);
        Sub(a_p, a_a, ap);
        const float L2 = Dot(ab, ab);
        float       t  = L2 > 1e-12f ? Dot(ap, ab) / L2 : 0.f;
        t              = t < 0.f ? 0.f : (t > 1.f ? 1.f : t);
        float d[3];
        for (int k = 0; k < 3; ++k) d[k] = a_p[k] - (a_a[k] + t * ab[k]);
        return Len(d);
    }
    constexpr int kEdgeMaxPts = 48;
    struct EdgeOut {
        float d{ 0.f }, before{ 0.f }, after{ 0.f }, target{ 0.f };
        int   n{ 0 };
    };
    inline float EdgeP25(const float (*a_pts)[3], int a_n, const Cap* a_blk, int a_nBlk, const float a_dir[3], const int* a_end, float a_d) {
        float v[kEdgeMaxPts];
        int   n = 0;
        for (int i = 0; i < a_n && n < kEdgeMaxPts; ++i) {
            float best = 1e30f;
            for (int q = 0; q < a_nBlk; ++q) {
                Cap c = a_blk[q];
                for (int k = 0; k < 3; ++k) {
                    if (a_end[q] != 1) c.a[k] += a_dir[k] * a_d;
                    if (a_end[q] != 0) c.b[k] += a_dir[k] * a_d;
                }
                best = (std::min)(best, SegDist(a_pts[i], c.a, c.b) - c.r);
            }
            if (!std::isfinite(best)) return std::nanf("");
            int j = n++;
            while (j > 0 && v[j - 1] > best) { v[j] = v[j - 1]; --j; }
            v[j] = best;
        }
        if (n < 1) return std::nanf("");
        return v[(n - 1) / 4];
    }
    inline bool EdgeSolve(const float (*a_pts)[3], int a_n, const Cap* a_blk, int a_nBlk, const float a_dir[3], const int* a_end, float a_target, EdgeOut& o) {
        o        = EdgeOut{};
        o.target = a_target;
        o.n      = a_n < kEdgeMaxPts ? a_n : kEdgeMaxPts;
        if (a_n < 4 || a_nBlk < 1 || !Finite3(a_dir) || !std::isfinite(a_target)) return false;
        const float f0 = EdgeP25(a_pts, a_n, a_blk, a_nBlk, a_dir, a_end, 0.f);
        if (!std::isfinite(f0)) return false;
        o.before = o.after = f0;
        if (!(f0 > a_target)) return true;
        float lo = 0.f, hi = 1.f;
        for (int k = 0; k < 6; ++k) {
            const float fh = EdgeP25(a_pts, a_n, a_blk, a_nBlk, a_dir, a_end, hi);
            if (!std::isfinite(fh)) return false;
            if (!(fh > a_target)) break;
            lo = hi;
            hi *= 2.f;
        }
        {
            const float fh = EdgeP25(a_pts, a_n, a_blk, a_nBlk, a_dir, a_end, hi);
            if (!std::isfinite(fh) || fh > a_target) return false;
        }
        for (int h = 0; h < 24 && hi - lo > 1e-4f; ++h) {
            const float mid = 0.5f * (lo + hi), fm = EdgeP25(a_pts, a_n, a_blk, a_nBlk, a_dir, a_end, mid);
            if (!std::isfinite(fm)) return false;
            if (fm > a_target) lo = mid;
            else hi = mid;
        }
        o.d     = hi;
        o.after = EdgeP25(a_pts, a_n, a_blk, a_nBlk, a_dir, a_end, hi);
        return std::isfinite(o.d) && std::isfinite(o.after);
    }

    struct DeepIn {
        float tip[3], in[3];
        float budget;
        int   side;
    };
    struct DeepOut {
        bool        ok[2]{};
        float       dy[2]{};
        int         n[2]{};
        float       before[2]{}, after[2]{};
        int         evals{ 0 };
        const char* why[2]{};
    };
    constexpr int   kDeepMax   = 2 * kShells;
    constexpr float kDeepMissU = 1000.f;
    inline double DeepRoomOne(const DeepIn& a_s, const Cap& a_c) {
        double t0, t1;
        if (!SweepSphere(a_s.tip, a_s.in, 0.f, a_c, t0, t1) || t1 < 0.0) return -1.0;
        return t0 > 0.0 ? t0 : 0.0;
    }

    inline float DeepStat(const DeepIn* a_s, const int* a_mem, int a_nm, const Cap (*a_blk)[3], int a_q, float a_dy, int a_mode) {
        float v[kDeepMax];
        int   n = 0;
        for (int j = 0; j < a_nm && n < kDeepMax; ++j) {
            const DeepIn& s = a_s[a_mem[j]];
            Cap           c = a_blk[s.side][a_q];
            c.a[1] += a_dy;
            c.b[1] += a_dy;
            const double rm = DeepRoomOne(s, c);
            const float  x  = (rm < 0.0 ? kDeepMissU : static_cast<float>(rm)) - s.budget;
            int          k  = n++;
            while (k > 0 && v[k - 1] > x) { v[k] = v[k - 1]; --k; }
            v[k] = x;
        }
        if (n < 1) return std::nanf("");
        return a_mode == 2 ? v[n - 1] : 0.5f * (v[(n - 1) / 2] + v[n / 2]);
    }
    inline void DeepSolve(const DeepIn* a_s, int a_n, const Cap (*a_blk)[3], int a_mode, float a_loU, float a_hiU, float a_stepU, DeepOut& o) {
        o = DeepOut{};
        int mem[2][kDeepMax], nm[2] = { 0, 0 };
        for (int i = 0; i < a_n && i < kDeepMax; ++i) {
            const DeepIn& s = a_s[i];
            if (s.side < 0 || s.side > 1 || !Finite3(s.tip) || !Finite3(s.in) || !std::isfinite(s.budget)) continue;
            double best = 1e300;
            int    who  = -1;
            for (int q = 0; q < 3; ++q) {
                const double rm = DeepRoomOne(s, a_blk[s.side][q]);
                if (rm >= 0.0 && rm < best) { best = rm; who = q; }
            }
            if (who == 1 || who == 2) mem[who - 1][nm[who - 1]++] = i;
        }
        if (!(a_stepU > 0.f) || !(a_hiU > a_loU) || !std::isfinite(a_loU) || !std::isfinite(a_hiU) || (a_mode != 1 && a_mode != 2)) {
            o.why[0] = o.why[1] = "no window";
            return;
        }
        for (int b = 0; b < 2; ++b) {
            const int q = b + 1;
            o.n[b]      = nm[b];
            if (nm[b] < 1) { o.why[b] = "no shell meets it first"; continue; }
            const auto f = [&](float a_dy) { ++o.evals; return DeepStat(a_s, mem[b], nm[b], a_blk, q, a_dy, a_mode); };
            o.before[b]  = f(0.f);
            float fx     = f(a_hiU);
            if (!std::isfinite(fx)) { o.why[b] = "not a number"; continue; }
            if (!(fx > 0.f)) { o.why[b] = "the rule is met even at the deep end of the window"; continue; }
            float hi = a_hiU, lo = a_hiU;
            bool  found = false;
            while (lo - a_stepU >= a_loU - 1e-4f) {
                lo -= a_stepU;
                fx = f(lo);
                if (!std::isfinite(fx)) break;
                if (!(fx > 0.f)) { found = true; break; }
                hi = lo;
            }
            if (!found) { o.why[b] = "met nowhere in the window"; continue; }
            for (int h = 0; h < 24 && hi - lo > 1e-4f; ++h) {
                const float mid = 0.5f * (lo + hi), fm = f(mid);
                if (!std::isfinite(fm)) break;
                if (fm > 0.f) hi = mid;
                else lo = mid;
            }
            o.dy[b]    = lo;
            o.after[b] = f(lo);
            o.ok[b]    = std::isfinite(o.dy[b]) && std::isfinite(o.after[b]);
            if (!o.ok[b]) o.why[b] = "not a number";
        }
    }

}
