// MouthShift.h - rules and helpers without a Havok body of their own
#pragma once

#include "../CapsuleDescriptor.h"

#include <cmath>

namespace MouthShift {

    inline constexpr float kHeadPoint[3] = { -0.0941987f, 8.6545072f, -2.8484803f };

    constexpr bool OnHeadFor(CapsuleDescriptor::Family a_f, bool a_woman)
    {
        using F = CapsuleDescriptor::Family;
        switch (a_f) {
        case F::HumanF: case F::ArgonianF: case F::KhajiitF: case F::LegacyHumanF: case F::LegacyArgonianF: case F::LegacyKhajiitF: case F::LegacyDraeneiF: case F::Unknown: return a_woman;
        default: return false;
        }
    }

    inline bool OnHead(const float a_R[9], const float a_t[3], float a_s, float o_p[3])
    {
        for (int i = 0; i < 3; ++i) o_p[i] = a_t[i] + a_s * (a_R[i * 3 + 0] * kHeadPoint[0] + a_R[i * 3 + 1] * kHeadPoint[1] + a_R[i * 3 + 2] * kHeadPoint[2]);
        return std::isfinite(o_p[0]) && std::isfinite(o_p[1]) && std::isfinite(o_p[2]);
    }

    inline const CapsuleDescriptor::PartCapsule* EntranceOf(const CapsuleDescriptor::FamilyDesc* a_f, const CapsuleDescriptor::PartDesc** o_part)
    {
        if (!a_f || !a_f->parts) return nullptr;
        for (int i = 0; i < static_cast<int>(a_f->partCount); ++i) {
            const CapsuleDescriptor::PartDesc& p = a_f->parts[i];
            if (p.part != CapsuleDescriptor::BodyPart::Mouth || !p.caps) continue;
            for (int k = 0; k < static_cast<int>(p.count); ++k)
                if (p.caps[k].role == CapsuleDescriptor::Role::MouthSensorEntrance) {
                    if (o_part) *o_part = &p;
                    return &p.caps[k];
                }
        }
        return nullptr;
    }

    constexpr CapsuleDescriptor::Family RefOf(char a_sex)
    {
        return a_sex == 'F' ? CapsuleDescriptor::Family::HumanF : a_sex == 'M' ? CapsuleDescriptor::Family::HumanM : CapsuleDescriptor::Family::Unknown;
    }

    inline void Delta(const float a_herA[3], const float a_herB[3], const float a_refA[3], const float a_refB[3], bool a_same, float o_d[3])
    {
        for (int i = 0; i < 3; ++i) o_d[i] = a_same ? 0.f : 0.5f * (a_herA[i] + a_herB[i]) - 0.5f * (a_refA[i] + a_refB[i]);
    }

    inline bool DeltaOf(const CapsuleDescriptor::FamilyDesc* a_her, const CapsuleDescriptor::FamilyDesc* a_ref, float o_d[3])
    {
        const CapsuleDescriptor::PartCapsule* h = EntranceOf(a_her, nullptr);
        const CapsuleDescriptor::PartCapsule* r = EntranceOf(a_ref, nullptr);
        if (!h || !r) return false;
        Delta(h->a, h->b, r->a, r->b, h == r, o_d);
        return true;
    }
    inline bool Zero(const float a_d[3]) { return a_d[0] == 0.f && a_d[1] == 0.f && a_d[2] == 0.f; }

    inline bool Apply(const float a_nodes[3], const float a_R[9], const float a_d[3], float a_s, float o_p[3])
    {
        for (int i = 0; i < 3; ++i) o_p[i] = a_nodes[i];
        if (Zero(a_d)) return true;
        if (!std::isfinite(a_s) || !(a_s > 0.f)) return false;
        float q[3];
        for (int i = 0; i < 3; ++i) q[i] = a_nodes[i] + (a_R[i * 3 + 0] * a_d[0] + a_R[i * 3 + 1] * a_d[1] + a_R[i * 3 + 2] * a_d[2]) * a_s;
        if (!std::isfinite(q[0]) || !std::isfinite(q[1]) || !std::isfinite(q[2])) return false;
        for (int i = 0; i < 3; ++i) o_p[i] = q[i];
        return true;
    }

    inline void Mid(const float a_a[3], const float a_b[3], float o_p[3])
    {
        for (int i = 0; i < 3; ++i) o_p[i] = 0.5f * (a_a[i] + a_b[i]);
    }
}
