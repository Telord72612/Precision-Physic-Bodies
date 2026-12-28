// MassModel.h - the firm breast
#pragma once

#include <cmath>

namespace PpbBreast::MassModel {

    constexpr float kTwoPi = 6.2831853f;

    inline float SpringV(float a_dt, float a_u, float a_e, float a_w, float a_z) {
        return (a_u - a_dt * a_w * a_w * a_e) / (1.f + 2.f * a_z * a_w * a_dt + a_w * a_w * a_dt * a_dt);
    }
    inline float Dot3(const float* a, const float* b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

    struct LinIn {
        float dt{ 0.f };
        float e[3]{}, u[3]{};
        float ax[3][3]{};
        float upHz{ 1.8f }, downHz{ 5.f }, sideHz{ 2.2f }, outHz{ 2.8f }, inHz{ 5.f }, inMult{ 1.1f };
        float jmS{ 1.f };
        float firmMS{ 0.f };
        float zSoft{ 0.25f }, zStiff{ 0.1f };
        float zTouch{ 0.f };
        bool  touched{ false };
        bool  weight{ false };
        float g[3]{};
        float gs[3]{};
    };
    struct LinOut {
        float dv[3]{};
        float w[3]{}, z[3]{};
        int   branch[3]{};
    };
    inline void MassLinear(const LinIn& a, LinOut& o) {
        for (int k = 0; k < 3; ++k) o.dv[k] = 0.f;
        for (int q = 0; q < 3; ++q) {
            const float e = Dot3(a.e, a.ax[q]), u = Dot3(a.u, a.ax[q]);
            float hz, z;
            int   br = 0;
            if (q == 0) { if (e >= 0.f) { hz = a.upHz; z = a.zSoft; } else { hz = a.downHz; z = a.zStiff; br = 1; } }
            else if (q == 1) { hz = a.sideHz; z = a.zSoft; }
            else { if (e >= 0.f) { hz = a.outHz; z = a.zSoft; } else { hz = a.inHz * a.inMult; z = a.zStiff; br = 1; } }
            const float firm = a.firmMS > 0.f ? std::sqrt(1.f + (e / a.firmMS) * (e / a.firmMS)) : 1.f;
            const float zb   = (a.zTouch > 0.f && a.touched) ? (z > a.zTouch ? z : a.zTouch) : z;
            const float wb   = kTwoPi * hz * a.jmS * firm;
            float       u2   = SpringV(a.dt, u, e, wb, zb);
            if (a.weight && wb > 0.f) u2 -= a.dt * Dot3(a.gs, a.ax[q]);
            for (int k = 0; k < 3; ++k) o.dv[k] += u2 * a.ax[q][k];
            o.w[q] = wb; o.z[q] = zb; o.branch[q] = br;
        }
        if (a.weight)
            for (int k = 0; k < 3; ++k) o.dv[k] += a.g[k] * a.dt;
    }

    inline void MassAngular(float a_dt, const float a_wNow[3], const float a_wt[3], const float a_ea[3], float a_w, float a_z, float a_out[3]) {
        for (int k = 0; k < 3; ++k) a_out[k] = a_w > 0.f ? a_wt[k] + SpringV(a_dt, a_wNow[k] - a_wt[k], a_ea[k], a_w, a_z) : a_wt[k];
    }

    inline void ShellLinear(const float a_v[3], const float a_vs[3], const float a_vsPrev[3], bool a_prevOk, float a_out[3]) {
        for (int k = 0; k < 3; ++k) a_out[k] = a_v[k] + (a_prevOk ? a_vs[k] - a_vsPrev[k] : 0.f);
    }
    inline void CarriedVel(const float a_vMass[3], const float a_wMass[3], const float a_r[3], float a_out[3]) {
        a_out[0] = a_vMass[0] + a_wMass[1] * a_r[2] - a_wMass[2] * a_r[1];
        a_out[1] = a_vMass[1] + a_wMass[2] * a_r[0] - a_wMass[0] * a_r[2];
        a_out[2] = a_vMass[2] + a_wMass[0] * a_r[1] - a_wMass[1] * a_r[0];
    }

    constexpr float kFreeS    = 10.f;
    constexpr float kNipTanS  = 3.f;
    struct LeashKeys { float outS{ 0.3f }, inS{ 0.7f }, tanS{ 0.5f }, nipInS{ 0.3f }; };

    inline void LeashRows(float a_S, bool a_nipple, const LeashKeys& a_k, float a_lo[3], float a_hi[3]) {
        auto row = [&](float a_s) { return a_s > 0.f ? a_s * a_S : kFreeS * a_S; };
        a_lo[0] = -(a_nipple ? row(a_k.nipInS) : row(a_k.inS));
        a_hi[0] = row(a_k.outS);
        const float t = a_nipple ? kNipTanS * a_S : row(a_k.tanS);
        a_lo[1] = a_lo[2] = -t;
        a_hi[1] = a_hi[2] = t;
    }
    struct BoxKeys { float sideS{ 0.5f }, upS{ 0.3f }, downS{ 0.6f }, outS{ 0.6f }, inS{ 0.3f }, light{ 0.4f }, clothing{ 0.7f }; };

    inline float BoxClothFactor(int a_cloth, const BoxKeys& a_k) { return a_cloth == 1 ? a_k.clothing : (a_cloth >= 2 ? a_k.light : 1.f); }

    inline bool BoxRows(float a_S, int a_cloth, const BoxKeys& a_k, float a_lo[3], float a_hi[3]) {
        const float bm = BoxClothFactor(a_cloth, a_k);
        auto row = [&](float a_s, float a_f) { return a_s > 0.f ? a_s * a_S * a_f : kFreeS * a_S; };
        a_lo[0] = -row(a_k.sideS, bm); a_hi[0] = row(a_k.sideS, bm);
        a_lo[1] = -row(a_k.downS, bm); a_hi[1] = row(a_k.upS, bm);
        a_lo[2] = -row(a_k.inS, 1.f);  a_hi[2] = row(a_k.outS, bm);
        return a_k.sideS > 0.f || a_k.upS > 0.f || a_k.downS > 0.f || a_k.outS > 0.f || a_k.inS > 0.f;
    }

    inline float PinchForceN(float a_k, float a_massKg, float a_inHz, float a_jmS, float a_boxInS, float a_S, float a_clothBox) {
        if (!(a_k > 0.f) || !(a_boxInS > 0.f)) return 0.f;
        const float wIn = kTwoPi * a_inHz * a_jmS;
        const float f   = a_k * a_massKg * wIn * wIn * a_boxInS * a_S * a_clothBox;
        return std::isfinite(f) && f > 0.f ? f : 0.f;
    }

    struct Tally {
        int  tiesWant{ 0 }, tiesMade{ 0 }, leashWant{ 0 }, leashMade{ 0 }, boxWant{ 0 }, boxMade{ 0 };
        bool forced{ false };
        int  rootWant{ 0 }, rootMade{ 0 };
        int  backWant{ 0 }, backMade{ 0 };
    };
    inline bool Whole(const Tally& a_t) {
        return a_t.tiesWant > 0 && a_t.tiesMade == a_t.tiesWant && a_t.leashMade == a_t.leashWant && a_t.boxMade == a_t.boxWant && !a_t.forced &&
               a_t.rootMade == a_t.rootWant && a_t.backMade == a_t.backWant;
    }

    inline bool WholeLayB(const Tally& a_t, int a_shells, int a_base, bool a_rooted) {
        return Whole(a_t) && a_t.tiesMade == a_shells && a_t.leashMade == a_shells && a_t.backMade == a_base && (!a_rooted || a_t.rootMade >= a_base);
    }

    inline float TieWant(float a_key) { return !(a_key >= 0.01f) ? 0.01f : (a_key > 1.f ? 1.f : a_key); }
    inline float RootWant(float a_key, bool a_touchOff, bool a_touched) {
        if (!(a_key > 0.f) || (a_touchOff && a_touched)) return 0.f;
        return a_key > 1.f ? 1.f : a_key;
    }

    inline float ClassicTieWant(bool a_touched, float a_tie, float a_free) {
        const float v = a_touched ? a_tie : a_free;
        return !(v > 0.f) ? 0.f : (v > 1.f ? 1.f : v);
    }
    inline float ClassicZeta(float a_base, bool a_tied, float a_z) { return (a_tied && a_z > a_base) ? a_z : a_base; }
    inline bool  ClassicWhole(const Tally& a_t) { return a_t.tiesMade == a_t.tiesWant && a_t.boxMade == a_t.boxWant && !a_t.forced; }

    inline void ScaleBall(float a_c[3], float& a_r, const float a_org[3], float a_scale, float a_rscale, float a_minR) {
        for (int k = 0; k < 3; ++k) a_c[k] = a_org[k] + a_scale * (a_c[k] - a_org[k]);
        const float r = a_r * a_scale * a_rscale;
        a_r = r > a_minR ? r : a_minR;
    }

}
