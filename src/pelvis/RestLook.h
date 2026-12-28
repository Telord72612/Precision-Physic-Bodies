// RestLook.h - rules and helpers without a Havok body of their own
#pragma once

#include <algorithm>
#include <cmath>
#include <vector>

namespace PpbPelvis::RestLook {

    inline constexpr int         kOld            = 5;
    inline constexpr const char* kOldName[kOld]  = { "NPC L Pussy02", "NPC R Pussy02", "VaginaB1", "Clitoral1", "VaginaDeep1" };
    inline constexpr int         kStillFrames    = 180;
    inline constexpr int         kLookEvery      = 90;
    inline constexpr float       kMoveU          = 0.1f;
    inline constexpr int         kNum            = 5 + kOld;

    inline float Median(std::vector<float>& a_v) {
        const std::size_t n = a_v.size(), m = n / 2;
        std::nth_element(a_v.begin(), a_v.begin() + static_cast<std::ptrdiff_t>(m), a_v.end());
        const float hi = a_v[m];
        if (n & 1u) return hi;
        return 0.5f * (hi + *std::max_element(a_v.begin(), a_v.begin() + static_cast<std::ptrdiff_t>(m)));
    }

    inline bool RingGap(const std::vector<float>& a_p, float& o_widest) {
        const std::size_t n = a_p.size() / 3;
        o_widest            = -1.f;
        if (n < 4) return false;
        std::vector<float> xs;
        float              y0 = 1e30f, y1 = -1e30f;
        for (std::size_t i = 0; i < n; ++i) {
            const float x = a_p[3 * i], y = a_p[3 * i + 1];
            if (!std::isfinite(x) || !std::isfinite(y)) return false;
            xs.push_back(x);
            y0 = (std::min)(y0, y);
            y1 = (std::max)(y1, y);
        }
        const float cx = Median(xs), mid = 0.5f * (y0 + y1), half = 0.5f * (y1 - y0) * 0.6f;
        for (int s = 0; s < 13; ++s) {
            const float        y = mid - half + 2.f * half * static_cast<float>(s) / 12.f;
            std::vector<float> l, r;
            for (std::size_t i = 0; i < n; ++i) {
                if (!(std::fabs(a_p[3 * i + 1] - y) < 0.35f)) continue;
                const float x = a_p[3 * i];
                if (x < cx) l.push_back(x);
                else if (x > cx) r.push_back(x);
            }
            if (l.empty() || r.empty()) continue;
            o_widest = (std::max)(o_widest, Median(r) - Median(l));
        }
        return o_widest >= 0.f;
    }

    inline bool BoneRest(const float a_bone13[13], const float a_pel13[13], float o_p[3]) {
        const float s = a_bone13[12];
        if (!(s > 1e-6f)) return false;
        float m[3];
        for (int j = 0; j < 3; ++j) m[j] = -(a_bone13[j] * a_bone13[9] + a_bone13[3 + j] * a_bone13[10] + a_bone13[6 + j] * a_bone13[11]) / s;
        for (int i = 0; i < 3; ++i) o_p[i] = a_pel13[12] * (m[0] * a_pel13[3 * i] + m[1] * a_pel13[3 * i + 1] + m[2] * a_pel13[3 * i + 2]) + a_pel13[9 + i];
        return std::isfinite(o_p[0]) && std::isfinite(o_p[1]) && std::isfinite(o_p[2]);
    }

    struct Seen {
        float       live[2]{ -1.f, -1.f }, disk[2]{ -1.f, -1.f };
        float       oldRest[kOld][3]{};
        bool        oldOk[kOld]{};
        const char* why{ "" };
    };

    struct Still {
        int   frames{ 0 };
        bool  said{ false };
        float last[kNum]{};
    };
    inline bool Due(Still& a_s, bool a_touched) {
        if (a_touched) { a_s.frames = 0; return false; }
        ++a_s.frames;
        if (a_s.frames < kStillFrames) return false;
        if (a_s.frames >= kStillFrames + kLookEvery) a_s.frames = kStillFrames;
        return a_s.frames == kStillFrames;
    }
    inline bool Say(Still& a_s, const float a_now[kNum]) {
        bool say = !a_s.said;
        for (int i = 0; i < kNum; ++i) say = say || !(std::fabs(a_now[i] - a_s.last[i]) <= kMoveU);
        if (!say) return false;
        for (int i = 0; i < kNum; ++i) a_s.last[i] = a_now[i];
        a_s.said = true;
        return true;
    }
}
