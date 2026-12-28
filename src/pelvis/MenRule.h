// MenRule.h - rules and helpers without a Havok body of their own
#pragma once

#include <cmath>
#include <cstdint>
#include <unordered_map>
#include <vector>

#include "../CapsuleDescriptor.h"
namespace PpbPelvis::Men {
    constexpr const char* kPad    = "3BA_AnusRim";
    constexpr const char* kCanal  = "3BA_Anus";
    constexpr const char* kFile   = "textures\\actors\\character\\male\\Anatomica\\anatomica_rim.dds";
    constexpr int         kBones  = 4;
    constexpr const char* kBoneName[kBones] = { "NPC LT Anus2", "NPC RT Anus2", "NPC LB Anus2", "NPC RB Anus2" };
    constexpr std::uint32_t kMask = 0x3FFu << 15;

    constexpr float kRoot[10][3]    = { { -1.18094f, 1.45640f, 0.04000f },
                                        { -1.75274f, -0.15942f, 0.56862f },
                                        { -1.17194f, -1.37842f, 0.36509f },
                                        { 1.17194f, -1.37842f, 0.36509f },
                                        { 1.75274f, -0.15942f, 0.56862f },
                                        { 1.18094f, 1.45640f, 0.04000f },
                                        { 0.00000f, 0.83500f, 2.55000f },
                                        { 0.83500f, 0.00000f, 2.55000f },
                                        { -0.00000f, -0.83500f, 2.55000f },
                                        { -0.83500f, 0.00000f, 2.55000f } };
    constexpr float kTip[10][3]     = { { -0.37500f, 0.64952f, 0.00000f },
                                       { -0.75000f, 0.00000f, 0.00000f },
                                       { -0.37500f, -0.64952f, 0.00000f },
                                       { 0.37500f, -0.64952f, 0.00000f },
                                       { 0.75000f, 0.00000f, 0.00000f },
                                       { 0.37500f, 0.64952f, 0.00000f },
                                       { 0.00000f, 0.83500f, 1.30000f },
                                       { 0.83500f, 0.00000f, 1.30000f },
                                       { -0.00000f, -0.83500f, 1.30000f },
                                       { -0.83500f, 0.00000f, 1.30000f } };
    constexpr float kRimR = 0.75f, kEntR = 0.835f, kDeepR = 0.394f;
    constexpr float kDeepA[4][3] = { { 0.00000f, 0.39400f, 5.50000f }, { 0.39400f, 0.00000f, 5.50000f }, { -0.00000f, -0.39400f, 5.50000f }, { -0.39400f, 0.00000f, 5.50000f } };
    constexpr float kDeepB[4][3] = { { 0.00000f, 0.39400f, 3.90000f }, { 0.39400f, 0.00000f, 3.90000f }, { -0.00000f, -0.39400f, 3.90000f }, { -0.39400f, 0.00000f, 3.90000f } };

    constexpr float kMix[kBones][6] = { { 0.76240f, -0.13899f, -0.06228f, -0.06228f, -0.13899f, 0.76240f },
                                     { -0.10316f, -0.05722f, 0.72151f, 0.72151f, -0.05722f, -0.10316f },
                                     { 0.31403f, 0.99538f, 0.19723f, -0.14859f, 0.02962f, -0.26540f },
                                     { -0.26540f, 0.02962f, -0.14859f, 0.19723f, 0.99538f, 0.31403f } };

    struct Who { bool key{ false }, file{ false }, youOk{ false }, actor{ false }, player{ true }, disabled{ true }, excluded{ true }, child{ true }, female{ true }, manFamily{ false }; };
    enum No : int { kYes = 0, kKeyOff, kNoFile, kYou, kNobody, kPlayer, kDisabled, kExcluded, kChild, kWoman, kFamily };
    constexpr No Gate(const Who& w) {
        if (!w.key) return kKeyOff;
        if (!w.file) return kNoFile;
        if (!w.youOk) return kYou;
        if (!w.actor) return kNobody;
        if (w.player) return kPlayer;
        if (w.disabled) return kDisabled;
        if (w.excluded) return kExcluded;
        if (w.child) return kChild;
        if (w.female) return kWoman;
        if (!w.manFamily) return kFamily;

        return kYes;
    }

    constexpr bool ManFamily(CapsuleDescriptor::Family a_f)
    {
        using F = CapsuleDescriptor::Family;
        return a_f == F::HumanM || a_f == F::ArgonianM || a_f == F::KhajiitM;
    }

    struct Hole { bool ok{ false }; float c[3]{}, x[3]{}, right[3]{}, front[3]{}; float r{ 0.f }; int ring{ 0 }; const char* why{ "" }; };
    inline Hole FindHole(const float (*pad)[3], int nPad, const float (*can)[3], int nCan) {
        Hole h;
        if (!pad || !can || nPad < 100 || nCan < 100) { h.why = "a shape is missing or too small"; return h; }
        constexpr float kTol = 0.03f;
        auto key = [](const float* p, int dx, int dy, int dz) { const auto q = [](float v) { return static_cast<std::int64_t>(std::floor(v / 0.03f)) & 0x1FFFFF; }; return static_cast<std::uint64_t>(((q(p[0]) + dx) & 0x1FFFFF) | (((q(p[1]) + dy) & 0x1FFFFF) << 21) | (((q(p[2]) + dz) & 0x1FFFFF) << 42)); };
        std::unordered_multimap<std::uint64_t, int> grid;
        grid.reserve(static_cast<std::size_t>(nPad));
        for (int i = 0; i < nPad; ++i) {
            for (int j = 0; j < 3; ++j) if (!std::isfinite(pad[i][j]) || std::fabs(pad[i][j]) > 1.0e4f) { h.why = "a point is not a number"; return h; }
            grid.emplace(key(pad[i], 0, 0, 0), i);
        }
        std::vector<int> ring;
        for (int i = 0; i < nCan; ++i) {
            for (int j = 0; j < 3; ++j) if (!std::isfinite(can[i][j]) || std::fabs(can[i][j]) > 1.0e4f) { h.why = "a point is not a number"; return h; }
            bool hit = false;
            for (int a = -1; a <= 1 && !hit; ++a) for (int b = -1; b <= 1 && !hit; ++b) for (int c = -1; c <= 1 && !hit; ++c) {
                const auto e = grid.equal_range(key(can[i], a, b, c));
                for (auto it = e.first; it != e.second && !hit; ++it) { const float* p = pad[it->second]; const float d[3] = { p[0] - can[i][0], p[1] - can[i][1], p[2] - can[i][2] }; hit = d[0] * d[0] + d[1] * d[1] + d[2] * d[2] < kTol * kTol; }
            }
            if (hit) ring.push_back(i);
        }
        h.ring = static_cast<int>(ring.size());
        if (h.ring < 8) { h.why = "the two shapes share no ring"; return h; }
        for (int i : ring) for (int j = 0; j < 3; ++j) h.c[j] += can[i][j] / static_cast<float>(h.ring);
        double m[3]{}; int n = 0;
        for (int i = 0; i < nCan; ++i) { const float d[3] = { can[i][0] - h.c[0], can[i][1] - h.c[1], can[i][2] - h.c[2] }; const float l = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]); if (l < 1.f || l > 4.f) continue; for (int j = 0; j < 3; ++j) m[j] += d[j]; ++n; }
        if (n < 20) { h.why = "no canal behind the ring"; return h; }
        const double ml = std::sqrt(m[0] * m[0] + m[1] * m[1] + m[2] * m[2]) / n;
        if (!(ml > 1.0)) { h.why = "the canal has no direction"; return h; }
        for (int j = 0; j < 3; ++j) h.x[j] = static_cast<float>(m[j] / n / ml);
        const float k = h.x[0]; float rt[3] = { 1.f - k * h.x[0], -k * h.x[1], -k * h.x[2] }; const float rl = std::sqrt(rt[0] * rt[0] + rt[1] * rt[1] + rt[2] * rt[2]);
        if (!(rl > 0.5f)) { h.why = "the canal runs sideways"; return h; }
        for (int j = 0; j < 3; ++j) h.right[j] = rt[j] / rl;
        h.front[0] = h.x[1] * h.right[2] - h.x[2] * h.right[1]; h.front[1] = h.x[2] * h.right[0] - h.x[0] * h.right[2]; h.front[2] = h.x[0] * h.right[1] - h.x[1] * h.right[0];
        for (int i : ring) { const float d[3] = { can[i][0] - h.c[0], can[i][1] - h.c[1], can[i][2] - h.c[2] }; const float t = d[0] * h.x[0] + d[1] * h.x[1] + d[2] * h.x[2]; h.r += std::sqrt(std::fmax(0.f, d[0] * d[0] + d[1] * d[1] + d[2] * d[2] - t * t)) / static_cast<float>(h.ring); }
        h.ok = std::isfinite(h.r); if (!h.ok) h.why = "a number is not finite"; return h;
    }

    inline void ToPelvis(const Hole& h, const float a_q[3], float a_open, float a_out[3]) {
        const float l = std::sqrt(a_q[0] * a_q[0] + a_q[1] * a_q[1]), k = l > 1e-4f ? (l + a_open) / l : 1.f;
        for (int j = 0; j < 3; ++j) a_out[j] = h.c[j] + k * a_q[0] * h.right[j] + k * a_q[1] * h.front[j] + a_q[2] * h.x[j];
    }
    inline float Radius(int a_i) { return a_i < 6 ? kRimR : kEntR; }
    inline void BoneMove(const float (*a_off)[3], float a_out[kBones][3]) {
        for (int b = 0; b < kBones; ++b) for (int j = 0; j < 3; ++j) { a_out[b][j] = 0.f; for (int k = 0; k < 6; ++k) a_out[b][j] += kMix[b][k] * a_off[k][j]; }
    }

    struct Pose { float v[13]{}; };
    inline bool Same(const Pose& a, const Pose& b, float tol) { for (int i = 0; i < 13; ++i) if (!(std::fabs(a.v[i] - b.v[i]) <= tol)) return false; return true; }
    struct Turn { bool wrote[kBones]{}; Pose last[kBones]{}; bool other{ false }; };
    inline bool MayWrite(Turn& t, const Pose (&rest)[kBones], const Pose (&now)[kBones]) {
        bool free = true;
        for (int b = 0; b < kBones; ++b) free = free && (Same(now[b], rest[b], 1e-3f) || (t.wrote[b] && !t.other && Same(now[b], t.last[b], 0.f)));
        if (!free) for (bool& w : t.wrote) w = false;
        t.other = !free;
        return free;
    }
    constexpr bool MixOk() {
        for (int b = 0; b < kBones; ++b) { double s = 0, a = 0; for (int k = 0; k < 6; ++k) { s += kMix[b][k]; a += kMix[b][k] < 0 ? -kMix[b][k] : kMix[b][k]; } if (s < 1.112 || s > 1.132 || a > 2.0) return false; }
        return true;
    }
    static_assert(MixOk(), "the men's mix");
}
