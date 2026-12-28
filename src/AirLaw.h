// AirLaw.h - how that air pushes a physics piece
#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace PpbAirLaw {

    enum : std::uint32_t {
        kKindOther = 0, kKindMissile = 1, kKindArrow = 2, kKindFlame = 3, kKindCone = 4, kKindBeam = 5, kKindLobber = 6, kKindBarrier = 7,
        kKindBlast = 8,
        kKindSplash = 9,
        kKindCount = 10
    };

    enum : std::uint32_t {
        kShapeNone = 0,
        kShapeTube = 1,
        kShapeStream = 2,
        kShapeBurst = 3
    };

    enum : std::uint32_t {
        kFlagAir          = 1u << 0,
        kFlagNew          = 1u << 1,
        kFlagGone         = 1u << 2,
        kFlagStuck        = 1u << 3,
        kFlagUi           = 1u << 4,
        kFlagJump         = 1u << 5,
        kFlagEmitter      = 1u << 6,
        kFlagDirFacing    = 1u << 7,
        kFlagExtended     = 1u << 8,
        kFlagDragon       = 1u << 9,
        kFlagShock        = 1u << 10,
        kFlagHitActor     = 1u << 11,
        kFlagShooterActor = 1u << 12,
        kFlagNotFinite    = 1u << 13,
        kFlagKindNoAir    = 1u << 14,
        kFlagReachHit     = 1u << 15,

        kFlagClassNoAir   = 1u << 16,
        kFlagShout        = 1u << 17,
        kFlagPush         = 1u << 18,

        kFlagHairOnly     = 1u << 19
    };
    enum : std::uint32_t { kElemNone = 0, kElemFire = 1, kElemFrost = 2, kElemShock = 3 };

    enum : std::uint32_t {
        kClassUnknown  = 0,
        kClassFire     = 1,
        kClassFrost    = 2,
        kClassShock    = 3,
        kClassPush     = 4,
        kClassShout    = 5,
        kClassHarm     = 6,
        kClassNoHarm   = 7,
        kClassPhysical = 8,
        kClassNoSpell  = 9,
        kClassCount    = 10
    };

    struct Mover {
        std::uint32_t id;
        std::uint32_t kind;
        std::uint32_t shape;
        std::uint32_t flags;
        std::uint32_t projFormId;
        std::uint32_t shooterFormId;
        std::uint32_t hitFormId;
        std::uint32_t element;
        std::uint32_t explosionFormId;
        std::uint32_t airClass;
        float a[3];
        float b[3];
        float dir[3];
        float ownU;
        float growTan;
        float sizeMult;
        float reachU;
        float frontU0;
        float frontU1;
        float airU;
        float radialFrac;
        float exposureS;
        float catchS;
        float dtS;
        float speedU;
        float bc[3];
        float bR;
        float ageS;
        float movedU;
        float recSpeedU;
        float recRadiusU;
        float reserved1;
    };
    static_assert(sizeof(Mover) == 160, "the Mover is 160 bytes: 10 x 4-byte words + 30 floats");
    static_assert(offsetof(Mover, airClass) == 36 && offsetof(Mover, a) == 40 && offsetof(Mover, bc) == 124 && offsetof(Mover, bR) == 136 &&
                      offsetof(Mover, reserved1) == 156,
                  "the Mover's layout");

    inline bool  Fin(float a_x) { return std::isfinite(a_x); }
    inline bool  Fin3(const float a_v[3]) { return std::isfinite(a_v[0]) && std::isfinite(a_v[1]) && std::isfinite(a_v[2]); }
    inline float Dot(const float a_a[3], const float a_b[3]) { return a_a[0] * a_b[0] + a_a[1] * a_b[1] + a_a[2] * a_b[2]; }
    inline float Len(const float a_v[3]) { return std::sqrt(Dot(a_v, a_v)); }

    inline float Fade(float a_d, float a_core, float a_edge) {
        if (!(a_d < a_edge)) return 0.f;
        if (a_d <= a_core || !(a_edge > a_core)) return 1.f;
        const float x = 1.f - (a_d - a_core) / (a_edge - a_core);
        return x * x * (3.f - 2.f * x);
    }

    inline bool UnitOf(const float a_a[3], const float a_b[3], float a_s, float a_out[3]) {
        for (int c = 0; c < 3; ++c) a_out[c] = a_a[c] + a_s * a_b[c];
        const float n = Len(a_out);
        if (!(n > 1e-6f) || !Fin(n)) return false;
        for (int c = 0; c < 3; ++c) a_out[c] /= n;
        return true;
    }

    inline bool AirAt(const Mover& a_m, const float a_p[3], float a_pr, float& a_fade, float& a_expo, float a_u[3], float& a_dist) {
        a_fade = a_expo = a_dist = 0.f;
        const float pr = (a_pr > 0.f && Fin(a_pr)) ? a_pr : 0.f;
        if (a_m.shape == kShapeTube) {
            float d[3] = { a_m.b[0] - a_m.a[0], a_m.b[1] - a_m.a[1], a_m.b[2] - a_m.a[2] };
            const float L = Len(d);
            if (L > 1e-3f) for (float& x : d) x /= L;
            else for (int c = 0; c < 3; ++c) d[c] = a_m.dir[c];
            const float w[3] = { a_p[0] - a_m.a[0], a_p[1] - a_m.a[1], a_p[2] - a_m.a[2] };
            const float s0   = Dot(w, d);
            const float q[3] = { w[0] - s0 * d[0], w[1] - s0 * d[1], w[2] - s0 * d[2] };
            const float rho  = Len(q);
            const float re   = (std::max)(0.f, rho - pr);
            const float edge = a_m.ownU * a_m.sizeMult;
            if (!(re < edge)) return false;
            a_fade = Fade(re, a_m.ownU, edge);
            if (!(a_fade > 0.f)) return false;
            const float h = std::sqrt((std::max)(0.f, edge * edge - re * re));
            if (L > 1e-3f) {
                const float lo = (std::max)(s0 - h, 0.f), hi = (std::min)(s0 + h, L);
                a_expo = hi > lo ? (hi - lo) / L * a_m.dtS : 0.f;
            } else {
                const float e[3] = { a_p[0] - a_m.b[0], a_p[1] - a_m.b[1], a_p[2] - a_m.b[2] };
                a_expo = (Len(e) - pr) < edge ? a_m.dtS : 0.f;
            }
            if (!(a_expo > 0.f)) return false;
            float rh[3] = { 0.f, 0.f, 0.f };
            if (rho > 1e-4f) for (int c = 0; c < 3; ++c) rh[c] = q[c] / rho;
            if (!UnitOf(d, rh, a_m.radialFrac, a_u)) return false;
            a_dist = re;
            return true;
        }
        if (a_m.shape == kShapeStream) {
            const float w[3] = { a_p[0] - a_m.a[0], a_p[1] - a_m.a[1], a_p[2] - a_m.a[2] };
            const float s    = Dot(w, a_m.dir);
            if (s < -pr) return false;
            const float reach = (std::max)(0.f, a_m.reachU);
            const float sc    = s < 0.f ? 0.f : (s > reach ? reach : s);
            const float own   = a_m.ownU + sc * (std::max)(0.f, a_m.growTan);
            const float edge  = own * a_m.sizeMult;
            const float q[3]  = { w[0] - s * a_m.dir[0], w[1] - s * a_m.dir[1], w[2] - s * a_m.dir[2] };
            const float rho   = Len(q);
            const float past  = s > reach ? s - reach : 0.f;
            const float re    = (std::max)(0.f, std::sqrt(rho * rho + past * past) - pr);
            a_fade = Fade(re, own, edge);
            if (!(a_fade > 0.f)) return false;
            a_expo = a_m.exposureS;
            if (!(a_expo > 0.f)) return false;
            float rh[3] = { 0.f, 0.f, 0.f };
            if (rho > 1e-4f) for (int c = 0; c < 3; ++c) rh[c] = q[c] / rho;
            if (!UnitOf(a_m.dir, rh, a_m.radialFrac, a_u)) return false;
            a_dist = re;
            return true;
        }
        if (a_m.shape == kShapeBurst) {
            const float w[3] = { a_p[0] - a_m.a[0], a_p[1] - a_m.a[1], a_p[2] - a_m.a[2] };
            const float d    = Len(w);
            const float re   = (std::max)(0.f, d - pr);
            a_fade = Fade(re, a_m.ownU, a_m.reachU);
            if (!(a_fade > 0.f)) return false;
            if (a_m.exposureS > 0.f)
                a_expo = a_m.exposureS;
            else {
                const float c = a_m.speedU;
                if (!(c > 0.f) || !(a_m.frontU1 > re)) return false;
                a_expo = a_m.frontU0 >= re ? (a_m.frontU1 - a_m.frontU0) / c : (a_m.frontU1 - re) / c;
            }
            if (!(a_expo > 0.f)) return false;
            float rh[3] = { 0.f, 0.f, 1.f };
            if (d > 1e-4f) for (int c = 0; c < 3; ++c) rh[c] = w[c] / d;
            if (!UnitOf(rh, a_m.dir, 1.f, a_u) && !UnitOf(rh, a_m.dir, 0.f, a_u)) return false;
            a_dist = re;
            return true;
        }
        return false;
    }

    inline float AirDv(const Mover& a_m, const float a_p[3], const float a_v[3], float a_pr, float a_share, float a_out[3], float* a_dist = nullptr) {
        a_out[0] = a_out[1] = a_out[2] = 0.f;
        if (!(a_m.flags & kFlagAir) || !(a_m.airU > 0.f) || !(a_share > 0.f) || !(a_m.catchS > 0.f)) return 0.f;
        if (!Fin3(a_p) || !Fin3(a_v) || !Fin(a_share) || !Fin(a_m.airU)) return 0.f;
        float fade = 0.f, expo = 0.f, u[3]{}, dist = 0.f;
        if (!AirAt(a_m, a_p, a_pr, fade, expo, u, dist)) return 0.f;
        const double x = static_cast<double>(a_share) * expo / a_m.catchS;
        if (!(x > 0.0) || !std::isfinite(x)) return 0.f;
        const float k   = static_cast<float>(-std::expm1(-x));
        const float A   = a_m.airU * fade;
        const float gap = A - Dot(a_v, u);
        if (!(k > 0.f) || !(gap > 0.f) || !Fin(k) || !Fin(gap)) return 0.f;
        for (int c = 0; c < 3; ++c) a_out[c] = k * gap * u[c];
        if (!Fin3(a_out)) {
            a_out[0] = a_out[1] = a_out[2] = 0.f;
            return 0.f;
        }
        if (a_dist) *a_dist = dist;
        return k;
    }

    inline bool UiFingerprint(bool a_shooterIsActor, bool a_isArrowKind, float a_recRadius, float a_engineMoved) {
        return !a_shooterIsActor && a_isArrowKind && a_recRadius == 0.f && a_engineMoved == 0.f;
    }

    inline bool Jump(float a_segU, float a_recSpeed, float a_dt, float a_reachU) {
        return Fin(a_segU) && a_segU > 2.f * (std::max)(0.f, a_recSpeed) * (std::max)(0.f, a_dt) + (std::max)(0.f, a_reachU);
    }

    inline std::uint32_t ClassOf(std::uint32_t a_elem, bool a_push, bool a_voice, bool a_harm, bool a_arrowKind, bool a_hasSpell, bool a_readFault) {
        if (a_arrowKind) return kClassPhysical;
        if (a_readFault) return kClassUnknown;
        if (!a_hasSpell) return kClassNoSpell;
        if (a_elem == kElemShock) return kClassShock;
        if (a_elem == kElemFire) return kClassFire;
        if (a_elem == kElemFrost) return kClassFrost;
        if (a_push) return kClassPush;
        if (a_voice) return kClassShout;
        if (a_harm) return kClassHarm;
        return kClassNoHarm;
    }

    inline void FacingDir(float a_ax, float a_az, float a_out[3]) {
        const float cx = std::cos(a_ax);
        a_out[0] = std::sin(a_az) * cx;
        a_out[1] = std::cos(a_az) * cx;
        a_out[2] = -std::sin(a_ax);
    }

    inline float ConeOwn(float a_birthR, float a_moved, float a_tanField, float a_spreadDeg) {
        const float t = (a_tanField > 0.f && Fin(a_tanField)) ? a_tanField : std::tan((std::max)(0.f, a_spreadDeg) * 0.0174532925f);
        return (std::max)(0.f, a_birthR) + (std::max)(0.f, a_moved) * (Fin(t) ? t : 0.f);
    }

    inline void GoneEnd(const float a_last[3], const float a_dir[3], float a_step, bool a_hasHit, const float a_hit[3], float a_out[3]) {
        if (a_hasHit && Fin3(a_hit)) {
            const float w[3] = { a_hit[0] - a_last[0], a_hit[1] - a_last[1], a_hit[2] - a_last[2] };
            const float s    = Dot(w, a_dir);
            if (s > 0.f && s <= 2.f * a_step + 1.f) {
                for (int c = 0; c < 3; ++c) a_out[c] = a_hit[c];
                return;
            }
        }
        for (int c = 0; c < 3; ++c) a_out[c] = a_last[c] + a_dir[c] * a_step;
    }

    inline float AngleDeg(const float a_a[3], const float a_b[3]) {
        const float na = Len(a_a), nb = Len(a_b);
        if (!(na > 1e-6f) || !(nb > 1e-6f)) return -1.f;
        float c = Dot(a_a, a_b) / (na * nb);
        c = c > 1.f ? 1.f : (c < -1.f ? -1.f : c);
        return std::acos(c) * 57.2957795f;
    }
}
