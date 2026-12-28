// PelvisFollowRule.h - rules and helpers without a Havok body of their own
#pragma once

#include <cmath>
#include <cstdint>
#include <cstring>
#include "CapsuleDescriptor.h"

namespace PelvisFollowRule {
    namespace CD = CapsuleDescriptor;

    enum Mode : int { kOff = 0, kFull = 1, kMix = 2 };
    enum RowFlag : std::uint8_t { kFullByRule = 1u << 0 };

    struct Row {
        CD::Role      role;
        std::int8_t   bodySlot;
        const char*   sourceNode;
        float         wA, wB;
        std::uint8_t  flags;
    };
    struct FamilyRows {
        CD::Family    family;
        const char*   key;
        bool          ok;
        const char*   why;
        std::uint16_t count;
        const Row*    rows;
    };

    namespace Data {
#include "PelvisFollowData.inc"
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

    inline float ShareOf(int a_mode, const Row& a_r, bool a_endB) {
        if (a_mode == kFull) return 1.f;
        if (a_mode != kMix) return 0.f;
        if (a_r.flags & kFullByRule) return 1.f;
        const float w = a_endB ? a_r.wB : a_r.wA;
        return (w >= 0.f && w <= 1.f) ? w : 0.f;
    }

    inline int ModeOf(float a_v) { return !std::isfinite(a_v) ? kMix : (a_v < 0.5f ? kOff : (a_v < 1.5f ? kFull : kMix)); }

    inline void MulRR(const float A[9], const float B[9], float o[9]) {
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 3; ++c) o[r * 3 + c] = A[r * 3 + 0] * B[0 * 3 + c] + A[r * 3 + 1] * B[1 * 3 + c] + A[r * 3 + 2] * B[2 * 3 + c];
    }
    inline void MulTR(const float A[9], const float B[9], float o[9]) {
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 3; ++c) o[r * 3 + c] = A[0 * 3 + r] * B[0 * 3 + c] + A[1 * 3 + r] * B[1 * 3 + c] + A[2 * 3 + r] * B[2 * 3 + c];
    }
    inline void MulV(const float R[9], const float v[3], float o[3]) {
        for (int r = 0; r < 3; ++r) o[r] = R[r * 3 + 0] * v[0] + R[r * 3 + 1] * v[1] + R[r * 3 + 2] * v[2];
    }
    inline void MulTV(const float R[9], const float v[3], float o[3]) {
        for (int r = 0; r < 3; ++r) o[r] = R[0 * 3 + r] * v[0] + R[1 * 3 + r] * v[1] + R[2 * 3 + r] * v[2];
    }

    inline bool CleanRot(const float R[9], float a_tol) {
        for (int k = 0; k < 9; ++k)
            if (!std::isfinite(R[k])) return false;
        float P[9];
        MulTR(R, R, P);
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 3; ++c)
                if (std::fabs(P[r * 3 + c] - (r == c ? 1.f : 0.f)) > a_tol) return false;
        const float det = R[0] * (R[4] * R[8] - R[5] * R[7]) - R[1] * (R[3] * R[8] - R[5] * R[6]) + R[2] * (R[3] * R[7] - R[4] * R[6]);
        return det > 0.f;
    }
    inline float AngleDeg(const float R[9]) {
        float c = 0.5f * (R[0] + R[4] + R[8] - 1.f);
        c = c > 1.f ? 1.f : (c < -1.f ? -1.f : c);
        return std::acos(c) * 57.29577951f;
    }

    struct Turn {
        float R[9]{ 1.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 1.f };
        float O[3]{};
        float deg{ 0.f };
    };

    inline bool RelTurn(const float a_Rc[9], const float a_Rs[9], float a_Rrel[9]) {
        MulTR(a_Rc, a_Rs, a_Rrel);
        return CleanRot(a_Rrel, 1.0e-3f);
    }

    inline bool BodyTurn(const float a_Rrel[9], const float a_aR[9], const float a_aT[3], float a_S, Turn& a_out) {
        if (!(a_S > 0.f) || !std::isfinite(a_S)) return false;
        float T1[9];
        MulTR(a_aR, a_Rrel, T1);
        MulRR(T1, a_aR, a_out.R);
        float o[3];
        MulTV(a_aR, a_aT, o);
        for (int k = 0; k < 3; ++k) a_out.O[k] = -o[k] * a_S;
        a_out.deg = AngleDeg(a_out.R);
        for (int k = 0; k < 9; ++k)
            if (!std::isfinite(a_out.R[k])) return false;
        return std::isfinite(a_out.O[0]) && std::isfinite(a_out.O[1]) && std::isfinite(a_out.O[2]);
    }

    inline void Carry(const Turn& a_t, float a_w, const float p[3], float o[3]) {
        const float d[3] = { p[0] - a_t.O[0], p[1] - a_t.O[1], p[2] - a_t.O[2] };
        float r[3];
        MulV(a_t.R, d, r);
        for (int k = 0; k < 3; ++k) o[k] = (1.f - a_w) * p[k] + a_w * (a_t.O[k] + r[k]);
    }

    inline bool CarryCapsule(const Turn& a_t, float a_wA, float a_wB, const float a[3], const float b[3], float aOut[3], float bOut[3]) {
        Carry(a_t, a_wA, a, aOut);
        Carry(a_t, a_wB, b, bOut);
        float d2 = 0.f;
        for (int k = 0; k < 3; ++k) {
            if (!std::isfinite(aOut[k]) || !std::isfinite(bOut[k])) return false;
            const float d = aOut[k] - bOut[k];
            d2 += d * d;
        }
        return d2 >= 1.0e-4f;
    }

    inline bool HeldIsMine(const float a_live[6], const float a_wrote[6], float a_tol) {
        for (int k = 0; k < 6; ++k)
            if (!(std::fabs(a_live[k] - a_wrote[k]) <= a_tol)) return false;
        return true;
    }
    inline constexpr float kHeldTolU = 0.001f;

    inline void WorldMotion(const float a_Rc[9], const float a_Rs[9], const float a_c[3], float a_W[9], float a_tw[3]) {
        float RcT[9];
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 3; ++c) RcT[r * 3 + c] = a_Rc[c * 3 + r];
        MulRR(a_Rs, RcT, a_W);
        float wc[3];
        MulV(a_W, a_c, wc);
        for (int k = 0; k < 3; ++k) a_tw[k] = a_c[k] - wc[k];
    }
}
