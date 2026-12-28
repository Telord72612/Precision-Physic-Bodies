// BodyFollowRule.h - rules and helpers without a Havok body of their own
#pragma once

#include <cmath>
#include <cstdint>
#include <cstring>
#include "CapsuleDescriptor.h"

namespace BodyFollowRule {
    namespace CD = CapsuleDescriptor;

    enum Group : std::uint8_t { kThighTop = 0, kWaist = 1, kShoulder = 2, kGroupCount = 3 };
    inline constexpr const char* kGroupKey[kGroupCount]  = { "bodyFollowThighTop", "bodyFollowWaist", "bodyFollowShoulder" };
    inline constexpr const char* kGroupName[kGroupCount] = { "the thigh tops", "the waist", "the shoulder cap" };

    inline constexpr int kSrcCount = 13;
    inline constexpr int kEnds     = 3;

    struct EndW {
        std::int8_t src;
        float       w;
    };
    struct Row {
        CD::Role     role;
        std::uint8_t group;
        std::int8_t  slot;
        bool         left;
        EndW         a[kEnds];
        EndW         b[kEnds];
    };
    struct WcRow {
        const char* role;
        EndW        a[kEnds];
        EndW        b[kEnds];
    };
    struct FamilyRows {
        CD::Family    family;
        const char*   key;
        bool          ok;
        const char*   why;
        std::uint16_t count;
        const Row*    rows;
        std::uint16_t wcCount;
        const WcRow*  wc;
    };

    namespace Data {
#include "BodyFollowData.inc"
    }

    inline bool SrcBodiless(int a_s) {
        if (a_s < 0 || a_s >= kSrcCount || !Data::kSrcNames[a_s]) return false;
        const char* n = Data::kSrcNames[a_s];
        return std::strcmp(n, "NPC Pelvis [Pelv]") == 0 || std::strstr(n, " Clavicle [") != nullptr || std::strstr(n, " UpperarmTwist") != nullptr;
    }

    inline const FamilyRows* FamilyOf(CD::Family a_f) {
        for (const auto& f : Data::kFamilyRows)
            if (f.family == a_f) return &f;
        return nullptr;
    }

    inline const Row* RowOf(const FamilyRows* a_f, CD::Role a_role) {
        if (!a_f || !a_f->ok || !a_f->rows) return nullptr;
        for (std::uint16_t i = 0; i < a_f->count; ++i)
            if (a_f->rows[i].role == a_role) return &a_f->rows[i];
        return nullptr;
    }

    inline const WcRow* WcRowOf(const FamilyRows* a_f, const char* a_role) {
        if (!a_f || !a_f->ok || !a_f->wc || !a_role) return nullptr;
        for (std::uint16_t i = 0; i < a_f->wcCount; ++i)
            if (a_f->wc[i].role && std::strcmp(a_f->wc[i].role, a_role) == 0) return &a_f->wc[i];
        return nullptr;
    }

    inline bool OnOf(float a_v) { return !(a_v <= 0.5f); }

    inline float ShareOk(const EndW& a_e) { return (a_e.src >= 0 && a_e.src < kSrcCount && a_e.w >= 0.f && a_e.w <= 1.f) ? a_e.w : 0.f; }

    struct Aff {
        float R[9]{ 1.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 1.f };
        float t[3]{};
    };
    inline void Apply(const Aff& a_m, const float v[3], float o[3]) {
        for (int r = 0; r < 3; ++r) o[r] = a_m.R[r * 3 + 0] * v[0] + a_m.R[r * 3 + 1] * v[1] + a_m.R[r * 3 + 2] * v[2] + a_m.t[r];
    }
    inline Aff Compose(const Aff& a, const Aff& b) {
        Aff o;
        for (int r = 0; r < 3; ++r) {
            for (int c = 0; c < 3; ++c) o.R[r * 3 + c] = a.R[r * 3 + 0] * b.R[0 * 3 + c] + a.R[r * 3 + 1] * b.R[1 * 3 + c] + a.R[r * 3 + 2] * b.R[2 * 3 + c];
            o.t[r] = a.R[r * 3 + 0] * b.t[0] + a.R[r * 3 + 1] * b.t[1] + a.R[r * 3 + 2] * b.t[2] + a.t[r];
        }
        return o;
    }
    inline Aff Inverse(const Aff& a) {
        Aff o;
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 3; ++c) o.R[r * 3 + c] = a.R[c * 3 + r];
        for (int r = 0; r < 3; ++r) o.t[r] = -(o.R[r * 3 + 0] * a.t[0] + o.R[r * 3 + 1] * a.t[1] + o.R[r * 3 + 2] * a.t[2]);
        return o;
    }
    inline bool Finite(const Aff& a) {
        for (float x : a.R)
            if (!std::isfinite(x)) return false;
        return std::isfinite(a.t[0]) && std::isfinite(a.t[1]) && std::isfinite(a.t[2]);
    }

    inline void RotOfQuat(const float q[4], float R[9]) {
        float x = q[0], y = q[1], z = q[2], w = q[3];
        const float n = std::sqrt(x * x + y * y + z * z + w * w);
        if (n > 0.f) { x /= n; y /= n; z /= n; w /= n; }
        R[0] = 1 - 2 * (y * y + z * z); R[1] = 2 * (x * y - z * w);     R[2] = 2 * (x * z + y * w);
        R[3] = 2 * (x * y + z * w);     R[4] = 1 - 2 * (x * x + z * z); R[5] = 2 * (y * z - x * w);
        R[6] = 2 * (x * z - y * w);     R[7] = 2 * (y * z + x * w);     R[8] = 1 - 2 * (x * x + y * y);
    }
    inline float AngleDeg(const float R[9]) {
        float c = 0.5f * (R[0] + R[4] + R[8] - 1.f);
        c = c > 1.f ? 1.f : (c < -1.f ? -1.f : c);
        return std::acos(c) * 57.29577951f;
    }

    template <class F>
    inline bool RelOf(int a_body, int a_src, const std::int16_t* a_par, int a_n, F&& a_local, Aff& a_out) {
        if (!a_par || a_body < 0 || a_src < 0 || a_body >= a_n || a_src >= a_n) return false;
        int anc[64];
        int na = 0;
        for (int c = a_body; c >= 0 && na < 64; c = a_par[c]) {
            if (c >= a_n) return false;
            anc[na++] = c;
        }

        Aff S;
        int lca = -1, steps = 0;
        for (int c = a_src; c >= 0; c = a_par[c]) {
            if (c >= a_n || ++steps > 64) return false;
            bool isAnc = false;
            for (int i = 0; i < na; ++i)
                if (anc[i] == c) { isAnc = true; break; }
            if (isAnc) { lca = c; break; }
            Aff l;
            if (!a_local(c, l)) return false;
            S = Compose(l, S);
        }
        if (lca < 0) return false;

        Aff Bm;
        for (int i = 0; i < na && anc[i] != lca; ++i) {
            Aff l;
            if (!a_local(anc[i], l)) return false;
            Bm = Compose(l, Bm);
        }
        a_out = Compose(Inverse(Bm), S);
        return Finite(a_out);
    }

    inline bool MotionOf(const Aff& a_now, const Aff& a_ref, Aff& a_g) {
        a_g = Compose(a_now, Inverse(a_ref));
        return Finite(a_g);
    }

    inline bool BodyMotion(const Aff& a_g, const float a_aR[9], const float a_aT[3], float a_S, Aff& a_out) {
        if (!(a_S > 0.f) || !std::isfinite(a_S)) return false;
        float T1[9];
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 3; ++c) T1[r * 3 + c] = a_aR[0 * 3 + r] * a_g.R[0 * 3 + c] + a_aR[1 * 3 + r] * a_g.R[1 * 3 + c] + a_aR[2 * 3 + r] * a_g.R[2 * 3 + c];
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 3; ++c) a_out.R[r * 3 + c] = T1[r * 3 + 0] * a_aR[0 * 3 + c] + T1[r * 3 + 1] * a_aR[1 * 3 + c] + T1[r * 3 + 2] * a_aR[2 * 3 + c];
        float u[3];
        for (int r = 0; r < 3; ++r) u[r] = a_g.R[r * 3 + 0] * a_aT[0] + a_g.R[r * 3 + 1] * a_aT[1] + a_g.R[r * 3 + 2] * a_aT[2] + a_g.t[r] - a_aT[r];
        for (int r = 0; r < 3; ++r) a_out.t[r] = a_S * (a_aR[0 * 3 + r] * u[0] + a_aR[1 * 3 + r] * u[1] + a_aR[2 * 3 + r] * u[2]);
        return Finite(a_out);
    }

    inline void CarryEnd(const EndW a_e[kEnds], const Aff a_B[kSrcCount], const bool a_have[kSrcCount], const float p[3], float o[3]) {
        float acc[3] = { 0.f, 0.f, 0.f }, sw = 0.f;
        for (int k = 0; k < kEnds; ++k) {
            const float w = ShareOk(a_e[k]);
            if (!(w > 0.f) || !a_have[a_e[k].src]) continue;
            float q[3];
            Apply(a_B[a_e[k].src], p, q);
            for (int c = 0; c < 3; ++c) acc[c] += w * q[c];
            sw += w;
        }
        for (int c = 0; c < 3; ++c) o[c] = (1.f - sw) * p[c] + acc[c];
    }

    inline bool CarryCapsule(const Row& a_r, const Aff a_B[kSrcCount], const bool a_have[kSrcCount], const float a[3], const float b[3], float aOut[3], float bOut[3]) {
        CarryEnd(a_r.a, a_B, a_have, a, aOut);
        CarryEnd(a_r.b, a_B, a_have, b, bOut);
        float d2 = 0.f;
        for (int k = 0; k < 3; ++k) {
            if (!std::isfinite(aOut[k]) || !std::isfinite(bOut[k])) return false;
            const float d = aOut[k] - bOut[k];
            d2 += d * d;
        }
        return d2 >= 1.0e-4f;
    }

    inline bool Moves(const Row& a_r) {
        for (int k = 0; k < kEnds; ++k)
            if (ShareOk(a_r.a[k]) > 0.f || ShareOk(a_r.b[k]) > 0.f) return true;
        return false;
    }

    inline bool HeldIsMine(const float a_live[6], const float a_wrote[6], float a_tol) {
        for (int k = 0; k < 6; ++k)
            if (!(std::fabs(a_live[k] - a_wrote[k]) <= a_tol)) return false;
        return true;
    }
    inline constexpr float kHeldTolU = 0.001f;
}
