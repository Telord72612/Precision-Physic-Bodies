// PelvisRule.h - rules and helpers without a Havok body of their own
#pragma once

#include <cmath>
#include <cstdint>
#include <cstring>

#include "../lips/LipRule.h"
#include "../shlong/CanalEndVeto.h"

#if defined(_MSC_VER)
#define PELVRULE_INLINE __forceinline
#else
#define PELVRULE_INLINE inline
#endif

namespace PpbPelvis::Rule {

    constexpr int kBodies     = 29;
    constexpr int kSlots      = 15;
    constexpr int kAnchorBody = kBodies;
    constexpr int kShaftBody  = kBodies + 1;
    static_assert(kShaftBody < 32, "every body of a woman stays inside her slot's 32 groups");
    enum Group : int { kGLabia = 0, kGClit = 1, kGEntrance = 2, kGRim = 3, kGAnalEnt = 4, kGInner = 5, kGroups = 6 };

    constexpr int kGroupOf[kBodies] = { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 2, 2, 2, 2, 3, 3, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5 };

    constexpr std::uint32_t kSetBit[kGroups] = { 1u, 4u, 2u, 8u, 16u, 2u };
    constexpr const char*   kGroupName[kGroups] = { "labia", "clitoris", "vaginal entrance", "anal rim", "anal entrance", "inner ring" };

    constexpr int           OpeningOf(int a_k) { return (a_k >= 0 && a_k < kBodies && (kGroupOf[a_k] == kGRim || kGroupOf[a_k] == kGAnalEnt)) ? 1 : 0; }

    constexpr const char* kRole[kBodies] = { "VagLipFrontL", "VagLipFrontMiddleL", "VagLipMiddleL", "VagLipBackMiddleL", "VagLipBackL",
                                             "VagLipFrontR", "VagLipFrontMiddleR", "VagLipMiddleR", "VagLipBackMiddleR", "VagLipBackR",
                                             "Clitoris",
                                             "VagEntranceRingF", "VagEntranceRingR", "VagEntranceRingB", "VagEntranceRingL",
                                             "AnalRimFrontL", "AnalRimL", "AnalRimBackL", "AnalRimBackR", "AnalRimR", "AnalRimFrontR",
                                             "AnalEntranceRingF", "AnalEntranceRingR", "AnalEntranceRingB", "AnalEntranceRingL",
                                             nullptr, nullptr, nullptr, nullptr };

    constexpr const char* kBone[kBodies] = { "PPB_VgL1", "PPB_VgL2", "PPB_VgL3", "PPB_VgL4", "PPB_VgL5", "PPB_VgR1", "PPB_VgR2", "PPB_VgR3", "PPB_VgR4", "PPB_VgR5",
                                             "PPB_VgC", "PPB_VgIL3", "PPB_VgIL4", "PPB_VgIR3", "PPB_VgIR4",
                                             "PPB_AnR1", "PPB_AnR2", "PPB_AnR3", "PPB_AnR4", "PPB_AnR5", "PPB_AnR6",
                                             "PPB_AnEF", "PPB_AnER", "PPB_AnEB", "PPB_AnEL",
                                             "PPB_VgIL1", "PPB_VgIL2", "PPB_VgIR1", "PPB_VgIR2" };

    constexpr const char* kBoneBar[4] = { "PPB_VgEF", "PPB_VgER", "PPB_VgEB", "PPB_VgEL" };

    constexpr bool OuterBone(int a_k) { return a_k >= 0 && a_k < kBodies && (kGroupOf[a_k] == kGLabia || kGroupOf[a_k] == kGClit || kGroupOf[a_k] == kGRim); }
    constexpr int  kOuterBones = 17;

    constexpr char kGtRingSide[4] = { 'F', 'R', 'B', 'L' };
    constexpr int  kFirstEntrance = 11, kFirstAnalEnt = 21, kFirstRim = 15;

    constexpr float kTipToPelvisZ = 4.78051f;

    constexpr std::uint32_t kLayer      = 56;
    constexpr std::uint32_t kPart       = 29;
    constexpr std::uint32_t kGroupBase  = 0xFE00;
    constexpr std::uint32_t kPcwOneMark = 0x80u;
    constexpr std::uint32_t GroupOf(int a_slot, int a_body) { return kGroupBase + static_cast<std::uint32_t>(a_slot) * 32u + static_cast<std::uint32_t>(a_body); }
    constexpr std::uint32_t Word(int a_slot, int a_body) { return kLayer | (kPart << 8) | (GroupOf(a_slot, a_body) << 16); }
    PELVRULE_INLINE constexpr bool IsPelvWord(std::uint32_t a_w) {
        if ((a_w & 0x7Fu) != kLayer || ((a_w >> 8) & 0x1Fu) != kPart) return false;
        const std::uint32_t g = a_w >> 16;
        return g >= kGroupBase && g < kGroupBase + static_cast<std::uint32_t>(kSlots) * 32u;
    }
    PELVRULE_INLINE constexpr int SlotOfWord(std::uint32_t a_w) { return static_cast<int>(((a_w >> 16) - kGroupBase) >> 5); }
    PELVRULE_INLINE constexpr int BodyOfWord(std::uint32_t a_w) { return static_cast<int>(((a_w >> 16) - kGroupBase) & 31u); }

    struct SlotState {
        bool          live{ false };
        bool          host{ false };
        std::uint32_t owner{ 0 };
        std::uint32_t hands{ 0 };
        std::uint32_t dark{ 0 };
        bool          shaft{ false };
    };
    struct Global {
        std::uint32_t partWand{ 9 }, partHead{ 10 };
        std::uint32_t heldWord[2]{};
        std::uint32_t refusedParts{ 0 };
        bool          herHands{ false };
    };
    constexpr std::uint32_t kOtherHands = (1u << 7) | (1u << 13);

    PELVRULE_INLINE constexpr int RuleOther(const SlotState& a_s, const Global& a_g, std::uint32_t a_o) {
        if (a_o & 0x4000u) return 2;
        if (!a_s.live) return 2;
        const std::uint32_t layer = a_o & 0x7Fu;
        const std::uint32_t part  = (a_o >> 8) & 0x1Fu;
        switch (layer) {
        case 56:
            if (part >= 2u && part <= 6u) return ((a_g.refusedParts >> part) & 1u) ? 2 : 1;

            if (part != 0u && part == a_g.partWand) return a_s.shaft ? 2 : 1;
            if (part != 0u && part == a_g.partHead) return 1;
            return 2;
        case 4: case 5: case 10: case 19: case 20: case 26: case 28:
            if ((layer == 4u || layer == 5u || layer == 10u) && (a_o & 0x8000u)) return 2;
            if (a_o != 0u && (a_o == a_g.heldWord[0] || a_o == a_g.heldWord[1])) return 1;
            return 2;
        case 8: case 32: case 33: {
            if (a_s.owner == 0) return 2;
            if ((a_o >> 16) == a_s.owner) return (a_g.herHands && ((a_s.hands >> part) & 1u)) ? 1 : 2;
            return ((kOtherHands >> part) & 1u) ? 1 : 2;
        }
        default:
            return 2;
        }
    }

    PELVRULE_INLINE constexpr int DecideSelf(std::uint32_t a_self, std::uint32_t a_other, bool a_levelTwo, const SlotState& a_s, const Global& a_g) {
        const int body = BodyOfWord(a_self);
        if (body >= kBodies) return 2;
        if ((a_s.dark >> static_cast<std::uint32_t>(OpeningOf(body))) & 1u) return 2;
        if (a_levelTwo) {
            if (a_other & kPcwOneMark) return RuleOther(a_s, a_g, a_other & ~kPcwOneMark);
            if (a_s.host) return RuleOther(a_s, a_g, a_other);
            return 2;
        }
        return RuleOther(a_s, a_g, a_other);
    }

    PELVRULE_INLINE constexpr int PagePair(std::uint32_t a_wordA, std::uint32_t a_wordB, const SlotState* a_slots) {
        if ((a_wordA | a_wordB) & 0x4000u) return 2;
        const int sa = SlotOfWord(a_wordA);
        if (sa != SlotOfWord(a_wordB) || sa < 0 || sa >= kSlots) return 2;
        const SlotState& s = a_slots[sa];
        if (!s.live || !s.shaft) return 2;
        const int ba = BodyOfWord(a_wordA), bb = BodyOfWord(a_wordB);
        const int body = (ba < kBodies && bb == kShaftBody) ? ba : (bb < kBodies && ba == kShaftBody) ? bb : -1;
        if (body < 0) return 2;
        return ((s.dark >> static_cast<std::uint32_t>(OpeningOf(body))) & 1u) ? 2 : 1;
    }

    PELVRULE_INLINE constexpr int Decide(bool a_any, const SlotState* a_slots, const Global& a_g, std::uint32_t a_wordA, std::uint32_t a_wordB, bool a_levelTwo) {
        if (!a_any) return 0;
        const bool pa = IsPelvWord(a_wordA), pb = IsPelvWord(a_wordB);
        if (!pa && !pb) return 0;
        if (pa && pb) return PagePair(a_wordA, a_wordB, a_slots);
        const std::uint32_t self = pa ? a_wordA : a_wordB, other = pa ? a_wordB : a_wordA;
        const int           slot = SlotOfWord(self);
        if (slot < 0 || slot >= kSlots) return 2;
        return DecideSelf(self, other, a_levelTwo, a_slots[slot], a_g);
    }

    enum Partner : int { kPFinger = 0, kPHiggsR = 1, kPHiggsL = 2, kPHiggsOther = 3, kPWand = 4, kPHead = 5, kPHeld = 6, kPHerHand = 7, kPNpcHand = 8, kPShaft = 9,
                         kPOther = 10, kPartners = 11 };
    PELVRULE_INLINE constexpr int PartnerOf(std::uint32_t a_o, std::uint32_t a_owner, std::uint32_t a_partWand, std::uint32_t a_partHead) {
        const std::uint32_t w = a_o & ~kPcwOneMark, layer = w & 0x7Fu, part = (w >> 8) & 0x1Fu;
        if (layer == 56u) {
            if (part == 4u) return kPFinger;
            if (part == 3u) return kPHiggsR;
            if (part == 5u) return kPHiggsL;
            if (part == 2u || part == 6u) return kPHiggsOther;
            if (part != 0u && part == a_partWand) return kPWand;
            if (part != 0u && part == a_partHead) return kPHead;
            if (part == kPart && IsPelvWord(w) && BodyOfWord(w) == kShaftBody) return kPShaft;
            return kPOther;
        }
        if (layer == 4u || layer == 5u || layer == 10u || layer == 19u || layer == 20u || layer == 26u || layer == 28u) return kPHeld;
        if (layer == 8u || layer == 32u || layer == 33u) return (a_owner != 0u && (w >> 16) == a_owner) ? kPHerHand : kPNpcHand;
        return kPOther;
    }
    constexpr const char* PartnerName(int a_p) {
        return a_p == kPFinger ? "his finger box" : a_p == kPHiggsR ? "his right HIGGS hand" : a_p == kPHiggsL ? "his left HIGGS hand" : a_p == kPHiggsOther ? "a HIGGS hand body"
             : a_p == kPWand ? "his wand / Havok shaft (stand-in)" : a_p == kPHead ? "his head box" : a_p == kPHeld ? "his held object" : a_p == kPHerHand ? "her own hand"
             : a_p == kPNpcHand ? "another NPC's hand" : a_p == kPShaft ? "his Havok shaft" : a_p == kPOther ? "another body" : "-";
    }
    constexpr const char* PartnerShort(int a_p) {
        return a_p == kPFinger ? "finger" : a_p == kPHiggsR ? "higgsR" : a_p == kPHiggsL ? "higgsL" : a_p == kPHiggsOther ? "higgs" : a_p == kPWand ? "wand"
             : a_p == kPHead ? "head" : a_p == kPHeld ? "held" : a_p == kPHerHand ? "herHand" : a_p == kPNpcHand ? "npcHand" : a_p == kPShaft ? "shaft" : "other";
    }

    struct Axes { float vagO[3]{}, vagX[3]{}, anaO[3]{}, anaX[3]{}, rimC[3]{}; };
    inline float Dot3(const float a[3], const float b[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
    inline float Len3(const float a[3]) { return std::sqrt(Dot3(a, a)); }
    inline bool  Norm3(float a[3]) {
        const float l = Len3(a);
        if (!(l > 1e-9f) || !std::isfinite(l)) return false;
        for (int k = 0; k < 3; ++k) a[k] /= l;
        return true;
    }
    inline void Cross3(const float a[3], const float b[3], float o[3]) { o[0] = a[1] * b[2] - a[2] * b[1]; o[1] = a[2] * b[0] - a[0] * b[2]; o[2] = a[0] * b[1] - a[1] * b[0]; }
    inline void RingCentre(const float (*a_A)[3], const float (*a_B)[3], int a_n, float a_c[3]) {
        a_c[0] = a_c[1] = a_c[2] = 0.f;
        for (int i = 0; i < a_n; ++i)
            for (int j = 0; j < 3; ++j) a_c[j] += 0.5f * (a_A[i][j] + a_B[i][j]) / static_cast<float>(a_n);
    }

    inline bool MakeAxes(const float a_vEntA[4][3], const float a_vEntB[4][3], const float a_vDeepA[4][3], const float a_vDeepB[4][3], const float a_aEntA[4][3],
                         const float a_aEntB[4][3], const float a_aDeepA[4][3], const float a_aDeepB[4][3], const float a_rimB[6][3], Axes& a_out) {
        float e[3], d[3];
        RingCentre(a_vEntA, a_vEntB, 4, e);
        RingCentre(a_vDeepA, a_vDeepB, 4, d);
        for (int j = 0; j < 3; ++j) { a_out.vagO[j] = e[j]; a_out.vagX[j] = d[j] - e[j]; }
        if (!Norm3(a_out.vagX)) return false;
        RingCentre(a_aEntA, a_aEntB, 4, e);
        RingCentre(a_aDeepA, a_aDeepB, 4, d);
        for (int j = 0; j < 3; ++j) { a_out.anaO[j] = e[j]; a_out.anaX[j] = d[j] - e[j]; }
        if (!Norm3(a_out.anaX)) return false;
        for (int j = 0; j < 3; ++j) {
            a_out.rimC[j] = 0.f;
            for (int i = 0; i < 6; ++i) a_out.rimC[j] += a_rimB[i][j] / 6.f;
        }
        return true;
    }

    constexpr int kCanalMax = 3;
    struct Canal {
        float o[3]{}, x[3]{};
        int   levels{ 0 };
        float lo[kCanalMax]{}, hi[kCanalMax]{};
        float wall{ 0.f }, mouth{ 0.f }, end{ 0.f };
    };
    inline bool MakeCanal(const float a_o[3], const float a_x[3], int a_levels, const float (*a_A)[4][3], const float (*a_B)[4][3], const float (*a_r)[4], Canal& a_out) {
        a_out = Canal{};
        if (a_levels < 1 || a_levels > kCanalMax) return false;
        for (int j = 0; j < 3; ++j) { a_out.o[j] = a_o[j]; a_out.x[j] = a_x[j]; }
        if (!Norm3(a_out.x)) return false;
        a_out.levels = a_levels;
        float rLast  = 0.f;
        for (int l = 0; l < a_levels; ++l) {
            a_out.lo[l] = 1e30f;
            a_out.hi[l] = -1e30f;
            for (int i = 0; i < 4; ++i)
                for (int e = 0; e < 2; ++e) {
                    const float* p    = e ? a_B[l][i] : a_A[l][i];
                    const float  v[3] = { p[0] - a_out.o[0], p[1] - a_out.o[1], p[2] - a_out.o[2] };
                    const float  d    = Dot3(v, a_out.x);
                    const float  w[3] = { v[0] - d * a_out.x[0], v[1] - d * a_out.x[1], v[2] - d * a_out.x[2] };
                    const float  wl   = Len3(w) + a_r[l][i];
                    if (d < a_out.lo[l]) a_out.lo[l] = d;
                    if (d > a_out.hi[l]) a_out.hi[l] = d;
                    if (wl > a_out.wall) a_out.wall = wl;
                    if (l == a_levels - 1 && a_r[l][i] > rLast) rLast = a_r[l][i];
                }
        }
        a_out.mouth = a_out.lo[0];
        a_out.end   = a_out.hi[a_levels - 1] + rLast;
        return std::isfinite(a_out.mouth) && std::isfinite(a_out.end) && std::isfinite(a_out.wall) && a_out.end > a_out.mouth && a_out.wall > 0.f;
    }

    inline int CanalPoint(const Canal& a_c, const float a_p[3], float& a_in, float& a_radial) {
        const float v[3] = { a_p[0] - a_c.o[0], a_p[1] - a_c.o[1], a_p[2] - a_c.o[2] };
        const float d    = Dot3(v, a_c.x);
        const float w[3] = { v[0] - d * a_c.x[0], v[1] - d * a_c.x[1], v[2] - d * a_c.x[2] };
        a_in             = d - a_c.mouth;
        a_radial         = Len3(w);
        if (!(a_in >= 0.f) || !(a_radial <= a_c.wall) || !(d <= a_c.end + a_c.wall)) return 0;
        int lvl = 0;
        for (int l = 0; l < a_c.levels; ++l)
            if (d >= a_c.lo[l]) lvl = l + 1;
        return lvl;
    }

    inline int CanalPick(const Canal* a_c, const bool* a_ok, int a_n, const float a_p[3], int& a_lvl, float& a_in, float& a_radial) {
        int best = -1;
        a_lvl    = 0;
        a_in     = 0.f;
        a_radial = 0.f;
        for (int c = 0; c < a_n; ++c) {
            if (!a_ok[c]) continue;
            float     in = 0.f, rad = 0.f;
            const int lvl = CanalPoint(a_c[c], a_p, in, rad);
            if (!lvl || (best >= 0 && !(rad < a_radial))) continue;
            best     = c;
            a_lvl    = lvl;
            a_in     = in;
            a_radial = rad;
        }
        return best;
    }

    struct HisLine {
        int   lvl{ 0 };
        float in{ 0.f }, radial{ 0.f }, cross{ 0.f };
    };

    inline bool LineOn(const Canal& a_c, const float a_base[3], const float a_tip[3], CanalEndVeto::Line& o) {
        const float h[3] = { std::fabs(a_c.x[0]) < 0.7f ? 1.f : 0.f, std::fabs(a_c.x[0]) < 0.7f ? 0.f : 1.f, 0.f };
        float       s1[3], s2[3];
        Cross3(a_c.x, h, s1);
        if (!Norm3(s1)) return false;
        Cross3(a_c.x, s1, s2);
        for (int e = 0; e < 2; ++e) {
            const float* q    = e ? a_tip : a_base;
            const float  v[3] = { q[0] - a_c.o[0], q[1] - a_c.o[1], q[2] - a_c.o[2] };
            (e ? o.inTip : o.inBase) = Dot3(v, a_c.x) - a_c.mouth;
            float* off = e ? o.offTip : o.offBase;
            off[0]     = Dot3(v, s1);
            off[1]     = Dot3(v, s2);
        }
        return true;
    }

    inline bool LineAtWall(const Canal a_c[2], const float a_base[3], const float a_tip[3], float o[2]) {
        float n[3], m[2][3], s[3], b[3], d[3];
        for (int j = 0; j < 3; ++j) n[j] = a_c[0].x[j] + a_c[1].x[j];
        if (!Norm3(n)) return false;
        for (int k = 0; k < 2; ++k)
            for (int j = 0; j < 3; ++j) m[k][j] = a_c[k].o[j] + a_c[k].x[j] * a_c[k].mouth;
        for (int j = 0; j < 3; ++j) { s[j] = 0.5f * (m[0][j] + m[1][j]); b[j] = a_base[j] - s[j]; d[j] = a_tip[j] - a_base[j]; }
        const float h0 = Dot3(b, n), h1 = h0 + Dot3(d, n);
        if (!(h0 < 0.f) || !(h1 > 0.f)) return false;
        const float t = -h0 / (h1 - h0);
        for (int k = 0; k < 2; ++k) {
            const float g[3] = { s[0] - m[k][0], s[1] - m[k][1], s[2] - m[k][2] }, u = Dot3(a_c[k].x, n);
            if (!(u > 0.1f)) return false;
            const float a = Dot3(g, n) / u;
            const float e[3] = { b[0] + t * d[0] + g[0] - a * a_c[k].x[0], b[1] + t * d[1] + g[1] - a * a_c[k].x[1], b[2] + t * d[2] + g[2] - a * a_c[k].x[2] };
            o[k] = Len3(e);
        }
        return std::isfinite(o[0]) && std::isfinite(o[1]);
    }
    inline float OffAxis(const Canal& a_c, const float a_p[3]) {
        const float v[3] = { a_p[0] - a_c.o[0], a_p[1] - a_c.o[1], a_p[2] - a_c.o[2] }, d = Dot3(v, a_c.x);
        const float w[3] = { v[0] - d * a_c.x[0], v[1] - d * a_c.x[1], v[2] - d * a_c.x[2] };
        return Len3(w);
    }

    inline int HisPick(const Canal a_c[2], const bool a_ok[2], const float a_base[3], const float a_tip[3], int a_was, HisLine& o) {
        CanalEndVeto::Line l[2];
        float              x[2] = { -1.f, -1.f };
        bool               in[2]{};
        o = HisLine{};
        for (int c = 0; c < 2; ++c) {
            if (!a_ok[c] || !LineOn(a_c[c], a_base, a_tip, l[c]) || !(l[c].inTip >= 0.f)) continue;
            x[c]  = CanalEndVeto::CrossU(l[c]);
            in[c] = x[c] >= 0.f && x[c] <= (c == a_was ? CanalEndVeto::kStayWall : 1.f) * a_c[c].wall;
        }
        if (a_c[0].levels > 0 && a_c[1].levels > 0) {
            float      w[2];
            const bool up = LineAtWall(a_c, a_base, a_tip, w);
            for (int c = 0; c < 2 && !up; ++c) w[c] = OffAxis(a_c[c], a_tip);
            for (int c = 0; c < 2; ++c)
                in[c] = in[c] && w[c] <= w[1 - c] && (w[c] <= a_c[c].wall || (c == a_was && (up || w[c] <= CanalEndVeto::kStayWall * a_c[c].wall)));
        }
        if (!in[0] && !in[1]) return -1;
        const int best = in[0] && in[1] ? (x[1] < x[0] ? 1 : 0) : (in[0] ? 0 : 1);
        o.cross  = x[best];
        o.in     = l[best].inTip;
        o.radial = std::sqrt(l[best].offTip[0] * l[best].offTip[0] + l[best].offTip[1] * l[best].offTip[1]);
        o.lvl    = 1;
        for (int r = 1; r < a_c[best].levels; ++r)
            if (o.in + a_c[best].mouth >= a_c[best].lo[r]) o.lvl = r + 1;
        return best;
    }

    struct WinKeys {
        float lipOut{ 3.2f }, entOut{ 3.8f }, rimOut{ 2.4f }, aentOut{ 3.0f }, clitU{ 0.8f };
        float inU{ 0.4f }, sideU{ 0.8f }, alongU{ 0.8f };
    };
    struct Window { float ax[3][3]{}; float lo[3]{}, hi[3]{}; float radRest{ 0.f }; };

    struct Slit { bool ok{ false }; float cx{ 0.f }, y0{ 0.f }, y1{ 0.f }; };
    inline bool MakeWindowG(int a_g, const float a_A[3], const float a_B[3], const Axes& a_x, const WinKeys& a_w, const Slit* a_slit, Window& a_out);
    inline bool MakeWindow(int a_k, const float a_A[3], const float a_B[3], const Axes& a_x, const WinKeys& a_w, Window& a_out) {
        if (a_k < 0 || a_k >= kBodies) return false;
        return MakeWindowG(kGroupOf[a_k], a_A, a_B, a_x, a_w, nullptr, a_out);
    }

    inline bool MakeWindowG(int a_g, const float a_A[3], const float a_B[3], const Axes& a_x, const WinKeys& a_w, const Slit* a_slit, Window& a_out) {
        if (a_g < 0 || a_g >= kGroups) return false;
        const int g = a_g;
        float     out[3];
        if (g == kGClit) {
            float al[3] = { a_A[0] - a_B[0], a_A[1] - a_B[1], a_A[2] - a_B[2] };
            if (!Norm3(al)) return false;
            out[0] = 0.f; out[1] = 1.f; out[2] = 0.f;
            float a1[3], a2[3];
            Cross3(al, out, a1);
            if (!Norm3(a1)) return false;
            Cross3(out, a1, a2);
            if (!Norm3(a2)) return false;
            for (int j = 0; j < 3; ++j) { a_out.ax[0][j] = out[j]; a_out.ax[1][j] = a1[j]; a_out.ax[2][j] = a2[j]; }
            const float c = (std::isfinite(a_w.clitU) && a_w.clitU > 0.f) ? a_w.clitU : 0.8f;
            for (int i = 0; i < 3; ++i) { a_out.lo[i] = -c; a_out.hi[i] = c; }
            a_out.radRest = 0.f;
            return true;
        }
        const bool   anal = g == kGRim || g == kGAnalEnt;
        const float* X    = anal ? a_x.anaX : a_x.vagX;
        if (g == kGLabia) {
            out[0] = a_B[0] < 0.f ? -1.f : 1.f;
            out[1] = out[2] = 0.f;
            a_out.radRest = std::fabs(a_B[0]);
        } else if (g == kGInner && a_slit && a_slit->ok) {
            const float yy = a_B[1] < a_slit->y0 ? a_slit->y0 : (a_B[1] > a_slit->y1 ? a_slit->y1 : a_B[1]);
            out[0]         = a_B[0] - a_slit->cx;
            out[1]         = a_B[1] - yy;
            out[2]         = 0.f;
            a_out.radRest  = Len3(out);
            if (a_out.radRest < 1e-3f) { out[0] = a_B[0] < a_slit->cx ? -1.f : 1.f; out[1] = out[2] = 0.f; }
        } else {
            const float* O = g == kGRim ? a_x.rimC : (g == kGAnalEnt ? a_x.anaO : a_x.vagO);
            const float  d[3] = { a_B[0] - O[0], a_B[1] - O[1], a_B[2] - O[2] };
            const float  t = Dot3(d, X);
            for (int j = 0; j < 3; ++j) out[j] = d[j] - t * X[j];
            a_out.radRest = Len3(out);
            if (a_out.radRest < 1e-3f) { out[0] = a_B[0] < 0.f ? -1.f : 1.f; out[1] = out[2] = 0.f; }
        }
        if (!Norm3(out)) return false;
        float a2[3] = { X[0], X[1], X[2] };
        const float k = Dot3(a2, out);
        for (int j = 0; j < 3; ++j) a2[j] -= k * out[j];
        if (!Norm3(a2)) return false;
        float a1[3];
        Cross3(a2, out, a1);
        if (!Norm3(a1)) return false;
        for (int j = 0; j < 3; ++j) { a_out.ax[0][j] = out[j]; a_out.ax[1][j] = a1[j]; a_out.ax[2][j] = a2[j]; }
        const float o  = g == kGLabia ? a_w.lipOut : (g == kGEntrance || g == kGInner) ? a_w.entOut : g == kGRim ? a_w.rimOut : a_w.aentOut;
        const float od = g == kGLabia ? 3.2f : (g == kGEntrance || g == kGInner) ? 3.8f : g == kGRim ? 2.4f : 3.0f;
        const float in = (std::isfinite(a_w.inU) && a_w.inU > 0.f) ? a_w.inU : 0.4f;
        const float sd = (std::isfinite(a_w.sideU) && a_w.sideU > 0.f) ? a_w.sideU : 0.8f;
        const float al = (std::isfinite(a_w.alongU) && a_w.alongU > 0.f) ? a_w.alongU : 0.8f;
        a_out.lo[0] = -in;
        a_out.hi[0] = (std::isfinite(o) && o > 0.f) ? o : od;
        a_out.lo[1] = -sd;
        a_out.hi[1] = sd;
        a_out.lo[2] = -al;
        a_out.hi[2] = al;
        return true;
    }

    inline float Along(const Window& a_w, int a_i, const float a_off[3]) { return a_off[0] * a_w.ax[a_i][0] + a_off[1] * a_w.ax[a_i][1] + a_off[2] * a_w.ax[a_i][2]; }
    inline bool  AtStop(const Window& a_w, const float a_off[3], float a_tolU) {
        for (int i = 0; i < 3; ++i) {
            const float d = Along(a_w, i, a_off);
            if (d >= a_w.hi[i] - a_tolU || d <= a_w.lo[i] + a_tolU) return true;
        }
        return false;
    }

    constexpr int kTies = 24;
    constexpr int kTieA[kTies] = { 0, 1, 2, 3, 5, 6, 7, 8, 0, 4, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24 };
    constexpr int kTieB[kTies] = { 1, 2, 3, 4, 6, 7, 8, 9, 5, 9, 12, 13, 14, 11, 16, 17, 18, 19, 20, 15, 22, 23, 24, 21 };
    inline float TieStrength(float a_key) {
        if (!(a_key > 0.f) || !std::isfinite(a_key)) return 0.f;
        return a_key > 1.f ? 1.f : a_key;
    }

    using PpbLips::Rule::DriveAxis;
    using PpbLips::Rule::SpringV;
    constexpr float kTwoPi = 6.28318531f;
    constexpr float kAngHz = 6.f, kZeta = 1.f;

    constexpr float kHoldU   = 0.05f;
    constexpr float kSnapU   = 0.02f;
    constexpr float kReseatU = 4.f;

    inline bool RestSnap(const float a_off[kBodies][3], std::uint32_t a_mask, bool a_overlap) {
        if (a_overlap) return false;
        for (int k = 0; k < kBodies; ++k)
            if (((a_mask >> k) & 1u) && !(Len3(a_off[k]) < kSnapU)) return false;
        return true;
    }
    inline bool NeedReseat(const float a_off[kBodies][3], std::uint32_t a_mask) {
        for (int k = 0; k < kBodies; ++k) {
            if (!((a_mask >> k) & 1u)) continue;
            const float l = Len3(a_off[k]);
            if (!std::isfinite(l) || l > kReseatU) return true;
        }
        return false;
    }

    inline float OpenShare(const float a_off[kBodies][3], const Window* a_win, std::uint32_t a_mask, int a_opening) {
        const int g1 = a_opening == 0 ? kGEntrance : kGAnalEnt, g2 = a_opening == 0 ? kGLabia : kGRim;
        for (int pass = 0; pass < 2; ++pass) {
            const int g   = pass == 0 ? g1 : g2;
            bool      any = false;
            float     a   = 0.f;
            for (int k = 0; k < kBodies; ++k) {
                const int gk = kGroupOf[k] == kGInner ? kGEntrance : kGroupOf[k];
                if (gk != g || !((a_mask >> k) & 1u)) continue;
                any = true;
                const float o = Along(a_win[k], 0, a_off[k]);
                if (a_win[k].hi[0] > 1e-6f && o > 0.f) {
                    const float r = o / a_win[k].hi[0];
                    if (r > a) a = r;
                }
            }
            if (any) return a > 1.f ? 1.f : (a > 0.f ? a : 0.f);
        }
        return 0.f;
    }

    inline bool  KeyOn(float a_v, float a_compiled) { return (std::isfinite(a_v) ? a_v : a_compiled) >= 0.5f; }
    inline float KeyPos(float a_v, float a_compiled) { return (std::isfinite(a_v) && a_v > 0.f) ? a_v : a_compiled; }

    inline std::uint32_t BodyMask(float a_set) {
        const float v = std::isfinite(a_set) ? a_set : 31.f;
        const std::uint32_t s = v > 0.f ? static_cast<std::uint32_t>(v > 255.f ? 255.f : v) : 0u;
        std::uint32_t m = 0;
        for (int k = 0; k < kBodies; ++k)
            if (s & kSetBit[kGroupOf[k]]) m |= 1u << k;
        return m;
    }

    inline const char* PlainName(const char* a_nm) {
        if (!a_nm || !*a_nm) return a_nm;
        if (const char* ar = std::strstr(a_nm, "AutoRename_"))
            if (const char* sp = std::strchr(ar, ' '); sp && sp[1]) return sp + 1;
        if (a_nm[0] == 'h' && a_nm[1] == 'd' && a_nm[2] == 't' && (a_nm[3] == 'A' || a_nm[3] == 'H') && a_nm[4] == '_') {
            const char* p = a_nm + 5;
            int         n = 0;
            while (n < 8 && ((p[n] >= '0' && p[n] <= '9') || (p[n] >= 'A' && p[n] <= 'F') || (p[n] >= 'a' && p[n] <= 'f'))) ++n;
            if (n == 8 && p[8] == '_' && p[9]) return p + 9;
        }
        return a_nm;
    }
    constexpr const char* kPelvisName = "NPC Pelvis [Pelv]";
    inline bool IsPelvisName(const char* a_nm) { const char* p = PlainName(a_nm); return p && std::strcmp(p, kPelvisName) == 0; }

    inline bool HasNoCase(const char* a_s, const char* a_w) {
        if (!a_s || !a_w || !*a_w) return false;
        for (const char* s = a_s; *s; ++s) {
            const char* x = s;
            const char* w = a_w;
            while (*x && *w && (*x == *w || (*x >= 'A' && *x <= 'Z' && *x - 'A' + 'a' == *w))) { ++x; ++w; }
            if (!*w) return true;
        }
        return false;
    }

    inline int BoneOfName(const char* a_nm) {
        const char* p = PlainName(a_nm);
        if (!p || std::strncmp(p, "PPB_", 4) != 0) return -1;
        for (int k = 0; k < kBodies; ++k)
            if (std::strcmp(p, kBone[k]) == 0) return k;
        for (int i = 0; i < 4; ++i)
            if (std::strcmp(p, kBoneBar[i]) == 0) return kFirstEntrance + i;
        return -1;
    }
    inline bool GenitalName(const char* a_nm) {
        const char* p = PlainName(a_nm);
        if (!p || !*p) return false;
        if (BoneOfName(p) >= 0) return true;
        static constexpr const char* kW[] = { "pussy", "vagina", "clitoral", "labia", "anus", "genital" };
        for (const char* w : kW)
            if (HasNoCase(p, w)) return true;
        return false;
    }
    inline bool InnerShapeName(const char* a_nm) { return a_nm && (HasNoCase(a_nm, "vagina") || HasNoCase(a_nm, "anus")) && !HasNoCase(a_nm, "out"); }

    inline int ChooseAnchor(const int* a_k, const int* a_parent, int a_n, const bool* a_pelv, int a_nParents) {
        int best = -1, bestN = 0;
        for (int p = 0; p < a_nParents; ++p) {
            if (!a_pelv[p]) continue;
            std::uint32_t seen = 0;
            for (int i = 0; i < a_n; ++i)
                if (a_parent[i] == p && a_k[i] >= 0 && a_k[i] < kBodies) seen |= 1u << a_k[i];
            int n = 0;
            for (int k = 0; k < kBodies; ++k) n += (seen >> k) & 1u;
            if (n > bestN) { best = p; bestN = n; }
        }
        return best;
    }

    enum Recheck : int { kKept = 0, kRebind = 1, kNone = 2 };
    inline int RecheckVerdict(std::uintptr_t a_pelOld, std::uintptr_t a_pelNew, const std::uintptr_t* a_old, const bool* a_skOld, const std::uintptr_t* a_new,
                              const bool* a_skNew, int a_nNodes, int a_outsNew) {
        if (a_outsNew <= 0) return kNone;
        if (a_pelOld != a_pelNew) return kRebind;
        for (int i = 0; i < a_nNodes; ++i)
            if (a_old[i] != a_new[i] || a_skOld[i] != a_skNew[i]) return kRebind;
        return kKept;
    }

    constexpr float kHoldTolU = 0.05f;
    constexpr float kHoldGapU = 0.01f;
    constexpr std::uint32_t PartnerBit(int a_p) { return (a_p >= 0 && a_p < kPartners) ? (1u << static_cast<std::uint32_t>(a_p)) : 0u; }
    struct Hold {
        bool          held{ false };
        bool          off{ false };
        std::uint32_t by{ 0 };
        int           first{ -1 };
        int           side[3]{};
        float         lo[3]{}, hi[3]{};
    };
    inline void HoldInit(Hold& a_h, const Window& a_w) {
        a_h = Hold{};
        for (int i = 0; i < 3; ++i) { a_h.lo[i] = a_w.lo[i]; a_h.hi[i] = a_w.hi[i]; }
    }

    inline std::uint32_t PresentMask(int a_opening, const bool* a_real, const int* a_partner, std::uint32_t a_mask, std::uint32_t a_tips) {
        std::uint32_t m = a_tips;
        for (int k = 0; k < kBodies; ++k)
            if (((a_mask >> k) & 1u) && OpeningOf(k) == a_opening && a_real[k]) m |= PartnerBit(a_partner[k]);
        return m;
    }
    struct HoldIn {
        bool          on{ false };
        bool          real{ false };
        int           partner{ -1 };
        std::uint32_t present{ 0 };
        bool          release{ false };
    };
    enum HoldEvent : int { kHoldNone = 0, kHoldOn = 1, kHoldStays = 2, kHoldOff = 3, kHoldRefused = 4 };
    struct HoldCount { int writes{ 0 }, fails{ 0 }; };

    template <class W>
    inline int HoldStep(Hold& a_h, const Window& a_w, const float a_off[3], const HoldIn& a_in, W&& a_write, HoldCount& a_n) {
        int  ev   = kHoldNone;
        bool hold = false;
        if (!a_h.off && a_in.on && !a_in.release) {
            if (a_h.held) {
                if (a_in.real) a_h.by |= PartnerBit(a_in.partner);
                hold = (a_h.by & a_in.present) != 0u;
                ev   = hold ? kHoldStays : kHoldOff;
            } else if (a_in.real && PartnerBit(a_in.partner) && AtStop(a_w, a_off, kHoldTolU)) {
                hold      = true;
                ev        = kHoldOn;
                a_h.by    = PartnerBit(a_in.partner);
                a_h.first = a_in.partner;
                for (int i = 0; i < 3; ++i) a_h.side[i] = Along(a_w, i, a_off) >= 0.f ? 1 : -1;
            }
        } else if (a_h.held)
            ev = kHoldOff;
        float lo[3], hi[3];
        for (int i = 0; i < 3; ++i) {
            lo[i] = a_w.lo[i];
            hi[i] = a_w.hi[i];
            if (!hold) continue;
            const float d = Along(a_w, i, a_off);
            if (a_h.side[i] > 0) {
                const float c = d < a_w.hi[i] - kHoldGapU ? d : a_w.hi[i] - kHoldGapU;
                lo[i]         = (std::isfinite(c) && c > a_h.lo[i]) ? c : a_h.lo[i];
            } else {
                const float c = d > a_w.lo[i] + kHoldGapU ? d : a_w.lo[i] + kHoldGapU;
                hi[i]         = (std::isfinite(c) && c < a_h.hi[i]) ? c : a_h.hi[i];
            }
        }
        bool fail = false;
        for (int i = 0; i < 3; ++i) {
            if (lo[i] == a_h.lo[i] && hi[i] == a_h.hi[i]) continue;
            if (!(lo[i] < hi[i]) || !a_write(i, lo[i], hi[i])) { ++a_n.fails; fail = true; continue; }
            ++a_n.writes;
            a_h.lo[i] = lo[i];
            a_h.hi[i] = hi[i];
        }
        if (fail && !a_h.off) {
            a_h.off = true;
            ev      = kHoldRefused;
            hold    = false;
            for (int i = 0; i < 3; ++i) {
                if (a_h.lo[i] == a_w.lo[i] && a_h.hi[i] == a_w.hi[i]) continue;
                if (a_write(i, a_w.lo[i], a_w.hi[i])) { ++a_n.writes; a_h.lo[i] = a_w.lo[i]; a_h.hi[i] = a_w.hi[i]; }
                else ++a_n.fails;
            }
        }
        a_h.held = hold;
        if (!hold) a_h.by = 0u;
        return ev;
    }

    enum HoldSide : int { kSideL = 0, kSideR = 1, kSideF = 2, kSideB = 3, kSides = 4, kHoldGroups = 8 };

    constexpr int kHoldGroupOf[kBodies] = { 0, 0, 0, 0, 0, 1, 1, 1, 1, 1, 2, 2, 1, 3, 0, 4, 4, 4, 5, 5, 5, 6, 5, 7, 4, 0, 0, 1, 1 };
    constexpr int HoldGroup(int a_k) { return (a_k >= 0 && a_k < kBodies) ? kHoldGroupOf[a_k] : -1; }
    constexpr bool HoldGroupsOk() {
        for (int k = 0; k < kBodies; ++k)
            if (kHoldGroupOf[k] < 0 || kHoldGroupOf[k] >= kHoldGroups || kHoldGroupOf[k] / kSides != OpeningOf(k)) return false;
        return true;
    }
    static_assert(HoldGroupsOk(), "each hold group lies inside ONE opening");
    constexpr const char* kHoldGroupName[kHoldGroups] = { "her LEFT side (labia L1-L5 + the left entrance bar)", "her RIGHT side (labia R1-R5 + the right entrance bar)",
                                                          "her FRONT (the clitoris + the front entrance bar)", "her BACK (the back entrance bar)",
                                                          "her anal LEFT side (rim AnR1-AnR3 + the left anal entrance bar)", "her anal RIGHT side (rim AnR4-AnR6 + the right anal entrance bar)",
                                                          "her anal FRONT (the front anal entrance bar)", "her anal BACK (the back anal entrance bar)" };

    inline int HoldScopeOf(float a_v) {
        const float v = std::isfinite(a_v) ? a_v : 1.f;
        return v < 0.5f ? 0 : (v < 1.5f ? 1 : 2);
    }

    inline std::uint32_t PresentMaskGroup(int a_group, const bool* a_real, const int* a_partner, std::uint32_t a_mask, const int* a_hg = kHoldGroupOf) {
        std::uint32_t m = 0;
        for (int k = 0; k < kBodies; ++k)
            if (((a_mask >> k) & 1u) && a_hg[k] == a_group && a_real[k]) m |= PartnerBit(a_partner[k]);
        return m;
    }

    inline void PresentByScope(int a_scope, const bool* a_real, const int* a_partner, std::uint32_t a_mask, const std::uint32_t a_tips[2], std::uint32_t a_out[kBodies],
                               const int* a_hg = kHoldGroupOf) {
        std::uint32_t op[2] = { 0u, 0u }, grp[kHoldGroups]{};
        if (a_scope <= 0)
            for (int o = 0; o < 2; ++o) op[o] = PresentMask(o, a_real, a_partner, a_mask, a_tips[o]);
        else if (a_scope == 1)
            for (int g = 0; g < kHoldGroups; ++g) grp[g] = PresentMaskGroup(g, a_real, a_partner, a_mask, a_hg);
        for (int k = 0; k < kBodies; ++k) {
            if (!((a_mask >> k) & 1u)) { a_out[k] = 0u; continue; }
            a_out[k] = a_scope <= 0 ? op[OpeningOf(k)] : (a_scope == 1 ? grp[a_hg[k]] : (a_real[k] ? PartnerBit(a_partner[k]) : 0u));
        }
    }

    constexpr int kLips = 10, kLipPairs = 8;
    inline float LipTeeth(const float a_off[kBodies][3], const Window* a_win, std::uint32_t a_mask, float a_out[kLips], int& a_a, int& a_b) {
        for (int k = 0; k < kLips; ++k) a_out[k] = ((a_mask >> k) & 1u) ? Along(a_win[k], 0, a_off[k]) : 0.f;
        float best = 0.f;
        a_a = a_b = -1;
        for (int i = 0; i < kLipPairs; ++i) {
            const int x = kTieA[i], y = kTieB[i];
            if (!((a_mask >> x) & 1u) || !((a_mask >> y) & 1u)) continue;
            const float d = std::fabs(a_out[x] - a_out[y]);
            if (d > best) { best = d; a_a = x; a_b = y; }
        }
        return best;
    }

    constexpr int         kInner             = 8;
    constexpr int         kInnerBody[kInner] = { 25, 26, 11, 12, 27, 28, 13, 14 };
    constexpr const char* kInnerName[kInner] = { "inner L1", "inner L2", "inner L3", "inner L4", "inner R1", "inner R2", "inner R3", "inner R4" };
    constexpr float       kInnerA[kInner][3] = { { -0.928131f, 1.517022f, -2.602059f }, { -1.884555f, 0.300572f, -2.580019f }, { -2.138114f, -0.939569f, -2.788389f },
                                                 { -0.834958f, -2.744632f, -2.428098f }, { 0.928131f, 1.517022f, -2.602059f }, { 1.884555f, 0.300572f, -2.580019f },
                                                 { 2.138114f, -0.939569f, -2.788389f }, { 0.834958f, -2.744632f, -2.428098f } };
    constexpr float       kInnerB[kInner][3] = { { -0.450540f, 0.462776f, -2.980689f }, { -0.866755f, -0.105155f, -3.111313f }, { -0.990752f, -0.829069f, -3.180232f },
                                                 { -0.421197f, -1.711168f, -2.921673f }, { 0.450540f, 0.462776f, -2.980689f }, { 0.866755f, -0.105155f, -3.111313f },
                                                 { 0.990752f, -0.829069f, -3.180232f }, { 0.421197f, -1.711168f, -2.921673f } };
    constexpr float       kInnerR[kInner]    = { 0.835471f, 0.835483f, 0.835572f, 0.835501f, 0.835471f, 0.835483f, 0.835572f, 0.835501f };
    constexpr int InnerOf(int a_k) {
        for (int i = 0; i < kInner; ++i)
            if (kInnerBody[i] == a_k) return i;
        return -1;
    }
    constexpr std::uint32_t kInnerMask = (1u << 11) | (1u << 12) | (1u << 13) | (1u << 14) | (1u << 25) | (1u << 26) | (1u << 27) | (1u << 28);
    constexpr std::uint32_t kB106Mask  = (1u << 25) - 1u;

    inline void GroupsOf(bool a_inner, int a_out[kBodies]) {
        for (int k = 0; k < kBodies; ++k) a_out[k] = (a_inner && InnerOf(k) >= 0) ? kGInner : kGroupOf[k];
    }

    inline const char* BoneNameOf(int a_k, bool a_inner) {
        if (a_k < 0 || a_k >= kBodies) return "-";
        return (!a_inner && a_k >= kFirstEntrance && a_k < kFirstEntrance + 4) ? kBoneBar[a_k - kFirstEntrance] : kBone[a_k];
    }

    constexpr int kHoldGroupOfInner[kBodies] = { 0, 0, 0, 0, 0, 1, 1, 1, 1, 1, 2, 0, 0, 1, 1, 4, 4, 4, 5, 5, 5, 6, 5, 7, 4, 0, 0, 1, 1 };
    constexpr bool HoldGroupsOkT(const int* a_t) {
        for (int k = 0; k < kBodies; ++k)
            if (a_t[k] < 0 || a_t[k] >= kHoldGroups || a_t[k] / kSides != OpeningOf(k)) return false;
        return true;
    }
    static_assert(HoldGroupsOkT(kHoldGroupOfInner), "each inner hold group lies inside ONE opening");
    constexpr const char* kHoldGroupNameInner[kHoldGroups] = { "her LEFT side (labia L1-L5 + the inner ring L1-L4)", "her RIGHT side (labia R1-R5 + the inner ring R1-R4)",
                                                               "her FRONT (the clitoris)", "her BACK (no body of the inner ring)",
                                                               "her anal LEFT side (rim AnR1-AnR3 + the left anal entrance bar)", "her anal RIGHT side (rim AnR4-AnR6 + the right anal entrance bar)",
                                                               "her anal FRONT (the front anal entrance bar)", "her anal BACK (the back anal entrance bar)" };

    constexpr int kTiesInner             = 8;
    constexpr int kTieInA[kTiesInner]    = { 25, 26, 11, 12, 14, 13, 28, 27 };
    constexpr int kTieInB[kTiesInner]    = { 26, 11, 12, 14, 13, 28, 27, 25 };
    constexpr bool TieOfBars(int a_i) { return a_i >= 10 && a_i < 14; }

    inline bool MakeAxesInner(const float a_i4A[4][3], const float a_i4B[4][3], const float a_vMidA[4][3], const float a_vMidB[4][3], const float a_vDeepA[4][3],
                              const float a_vDeepB[4][3], const float a_aEntA[4][3], const float a_aEntB[4][3], const float a_aDeepA[4][3], const float a_aDeepB[4][3],
                              const float a_rimB[6][3], Axes& a_out) {
        if (!MakeAxes(a_vMidA, a_vMidB, a_vDeepA, a_vDeepB, a_aEntA, a_aEntB, a_aDeepA, a_aDeepB, a_rimB, a_out)) return false;
        RingCentre(a_i4A, a_i4B, 4, a_out.vagO);
        return std::isfinite(a_out.vagO[0]) && std::isfinite(a_out.vagO[1]) && std::isfinite(a_out.vagO[2]);
    }

    struct Carry { int n{ 0 }; int src[2]{ -1, -1 }; float cs[2]{}; };
    inline void CarryPairs(const Window* a_win, const float a_B[kBodies][3], std::uint32_t a_mask, const int a_grp[kBodies], Carry a_out[kBodies]) {
        for (int k = 0; k < kBodies; ++k) {
            a_out[k] = Carry{};
            if (!((a_mask >> k) & 1u) || (a_grp[k] != kGLabia && a_grp[k] != kGRim)) continue;
            const int pg = a_grp[k] == kGLabia ? kGInner : kGAnalEnt;
            float     bd[2] = { 1e30f, 1e30f };
            for (int j = 0; j < kBodies; ++j) {
                if (!((a_mask >> j) & 1u) || a_grp[j] != pg) continue;
                const float c = Dot3(a_win[j].ax[0], a_win[k].ax[0]);
                if (!(c > 0.f)) continue;
                const float d3[3] = { a_B[j][0] - a_B[k][0], a_B[j][1] - a_B[k][1], a_B[j][2] - a_B[k][2] };
                const float d     = Len3(d3);
                if (!std::isfinite(d)) continue;
                if (d < bd[0]) {
                    bd[1] = bd[0]; a_out[k].src[1] = a_out[k].src[0]; a_out[k].cs[1] = a_out[k].cs[0];
                    bd[0] = d; a_out[k].src[0] = j; a_out[k].cs[0] = c;
                } else if (d < bd[1]) {
                    bd[1] = d; a_out[k].src[1] = j; a_out[k].cs[1] = c;
                }
            }
            a_out[k].n = a_out[k].src[1] >= 0 ? 2 : (a_out[k].src[0] >= 0 ? 1 : 0);
        }
    }

    inline float CarryTarget(const Carry& a_c, const Window* a_win, const float a_off[kBodies][3], float a_room, float a_hi, int* a_by = nullptr) {
        float io = 0.f;
        int   by = -1;
        for (int i = 0; i < a_c.n && i < 2; ++i) {
            const int j = a_c.src[i];
            if (j < 0 || j >= kBodies) continue;
            const float o = Along(a_win[j], 0, a_off[j]);
            const float v = (o > 0.f ? o : 0.f) * a_c.cs[i];
            if (std::isfinite(v) && v > io) { io = v; by = j; }
        }
        if (a_by) *a_by = by;
        const float rm = (std::isfinite(a_room) && a_room > 0.f) ? a_room : 0.f;
        float       t  = io - rm;
        if (!(t > 0.f)) return 0.f;
        if (std::isfinite(a_hi) && a_hi > 0.f && t > a_hi) t = a_hi;
        return t;
    }

    inline float FrontDraw(const float a_off[3], const float a_n[3], float a_out[3]) {
        const float d = Dot3(a_off, a_n);
        for (int j = 0; j < 3; ++j) a_out[j] = a_off[j];
        if (!(d > 0.f) || !std::isfinite(d)) return 0.f;
        for (int j = 0; j < 3; ++j) a_out[j] -= d * a_n[j];
        return d;
    }

    constexpr bool FrontBody(int a_k, bool a_inner) { return a_k == 10 || a_k == 0 || a_k == 5 || (a_inner ? (a_k >= 25 && a_k <= 28) : a_k == kFirstEntrance); }

    constexpr int         kGenital                = 4;
    constexpr const char* kGenitalName[kGenital]  = { "NPC L Pussy02", "NPC R Pussy02", "VaginaB1", "Clitoral1" };
    inline bool GenitalMixOk(const float a_mix[kGenital][kBodies]) {
        for (int g = 0; g < kGenital; ++g) {
            double s = 0.0;
            for (int k = 0; k < kBodies; ++k) {
                const float w = a_mix[g][k];
                if (!std::isfinite(w) || w < 0.f) return false;
                s += w;
            }
            if (s > 1.0 + 1e-3) return false;
        }
        return true;
    }
    inline void GenitalMove(const float a_mix[kGenital][kBodies], const float a_off[kBodies][3], std::uint32_t a_mask, float a_out[kGenital][3]) {
        for (int g = 0; g < kGenital; ++g) {
            a_out[g][0] = a_out[g][1] = a_out[g][2] = 0.f;
            for (int k = 0; k < kBodies; ++k) {
                if (!((a_mask >> k) & 1u) || !(a_mix[g][k] > 0.f)) continue;
                for (int j = 0; j < 3; ++j) a_out[g][j] += a_mix[g][k] * a_off[k][j];
            }
        }
    }

    constexpr int BarOfNode(int a_k) {
        return (a_k == 25 || a_k == 27) ? 11 : (a_k == 28 || a_k == 13) ? 12 : (a_k == 12 || a_k == 14) ? 13 : (a_k == 26 || a_k == 11) ? 14 : a_k;
    }

    constexpr float kFrontRoomU = 2.2f;
    constexpr bool  FrontPushBody(int a_k) { return a_k == 0 || a_k == 5 || a_k == 25 || a_k == 27; }

    inline int ForwardAxis(const Window& a_w, float& a_s) {
        for (int i = 0; i < 3; ++i)
            if (std::fabs(a_w.ax[i][1]) > 0.7071f) { a_s = a_w.ax[i][1] > 0.f ? 1.f : -1.f; return i; }
        a_s = 0.f;
        return -1;
    }

    inline bool FrontWindow(int a_k, float a_side, const Axes& a_x, Window& a_w) {
        if (a_k != 25 && a_k != 27) return false;
        const float out[3] = { 0.f, 1.f, 0.f };
        float       a2[3]  = { a_x.vagX[0], a_x.vagX[1], a_x.vagX[2] }, a1[3];
        const float k      = Dot3(a2, out);
        for (int j = 0; j < 3; ++j) a2[j] -= k * out[j];
        if (!Norm3(a2)) return false;
        Cross3(a2, out, a1);
        if (!Norm3(a1)) return false;
        for (int j = 0; j < 3; ++j) { a_w.ax[0][j] = out[j]; a_w.ax[1][j] = a1[j]; a_w.ax[2][j] = a2[j]; }
        if (a1[0] * a_side > 0.f) a_w.lo[1] = -(std::fmin)(-a_w.lo[0], -a_w.lo[1]);
        else a_w.hi[1] = (std::fmin)(-a_w.lo[0], a_w.hi[1]);
        return true;
    }

    struct FrontPush { bool on{ false }; float lo[3]{}, hi[3]{}; };
    inline Window FrontPushWindow(FrontPush& a_p, const Window& a_w, const float a_off[3], bool a_touch, bool a_side) {
        Window      o = a_w;
        float       s = 0.f;
        const int   f = ForwardAxis(a_w, s);
        if (f < 0) { a_p.on = false; return o; }
        const float fwd  = s * Along(a_w, f, a_off);
        const float own  = s > 0.f ? a_w.hi[f] : -a_w.lo[f];
        float       side = 0.f;
        for (int i = 0; i < 3; ++i)
            if (i != f) side = (std::fmax)(side, std::fabs(Along(a_w, i, a_off)));
        if (a_p.on && (!a_side || !(fwd > kSnapU))) a_p.on = false;
        if (!a_p.on && a_touch && fwd > kHoldU && fwd >= side) {
            a_p.on = true;
            for (int i = 0; i < 3; ++i) {
                const float d = Along(a_w, i, a_off);
                a_p.lo[i] = a_w.lo[i];
                a_p.hi[i] = a_w.hi[i];
                if (i == f) continue;
                if (d >= 0.f) a_p.hi[i] = d < kHoldGapU ? kHoldGapU : (d < a_w.hi[i] ? d : a_w.hi[i]);
                else a_p.lo[i] = d > -kHoldGapU ? -kHoldGapU : (d > a_w.lo[i] ? d : a_w.lo[i]);
            }
        }
        float stop = own;
        if (a_p.on) {
            for (int i = 0; i < 3; ++i)
                if (i != f) { o.lo[i] = a_p.lo[i]; o.hi[i] = a_p.hi[i]; }
            stop = own > kFrontRoomU ? own : kFrontRoomU;
        } else if (std::isfinite(fwd) && fwd > own)
            stop = fwd < kFrontRoomU ? fwd : (own > kFrontRoomU ? own : kFrontRoomU);
        if (s > 0.f) o.hi[f] = stop;
        else o.lo[f] = -stop;
        return o;
    }

    inline void FrontPushFit(FrontPush& a_p, const Window& a_w, const float a_off[3], Window* a_we) {
        if (!a_p.on) return;
        for (int i = 0; i < 3; ++i) {
            const float d = Along(a_w, i, a_off);
            if (d > a_p.hi[i] + kHoldTolU) {
                a_p.hi[i] = d < a_w.hi[i] ? d : a_w.hi[i];
                if (a_we && a_we->hi[i] < a_p.hi[i]) a_we->hi[i] = a_p.hi[i];
            } else if (d < a_p.lo[i] - kHoldTolU) {
                a_p.lo[i] = d > a_w.lo[i] ? d : a_w.lo[i];
                if (a_we && a_we->lo[i] > a_p.lo[i]) a_we->lo[i] = a_p.lo[i];
            }
        }
    }

    constexpr float kTouchTolU = 0.02f;
    constexpr float kSideInU   = 3.f * kHoldU;

    struct Piece { bool box{ false }; float a[3]{}, b[3]{}, r{ 0.f }; float c[3]{}, ax[3][3]{}, h[3]{}; };
    constexpr int kThingPieces = 32, kThings = 9;
    struct Thing {
        int   kind{ -1 }, who{ 0 };
        int   n{ 0 };
        Piece p[kThingPieces];
        float tip[3]{}, r{ 0.f };
    };
    inline float PointBoxDist(const Piece& a_q, const float a_p[3]) {
        const float d[3] = { a_p[0] - a_q.c[0], a_p[1] - a_q.c[1], a_p[2] - a_q.c[2] };
        float       s    = 0.f;
        for (int i = 0; i < 3; ++i) {
            const float l = std::fabs(Dot3(a_q.ax[i], d)) - a_q.h[i];
            if (l > 0.f) s += l * l;
        }
        return std::sqrt(s);
    }
    inline float SegBoxDist(const Piece& a_q, const float a_A[3], const float a_B[3]) {
        auto  f  = [&](float t) { const float p[3] = { a_A[0] + t * (a_B[0] - a_A[0]), a_A[1] + t * (a_B[1] - a_A[1]), a_A[2] + t * (a_B[2] - a_A[2]) }; return PointBoxDist(a_q, p); };
        float lo = 0.f, hi = 1.f, x1 = 0.381966f, x2 = 0.618034f, f1 = f(x1), f2 = f(x2), best = (std::fmin)((std::fmin)(f(0.f), f(1.f)), (std::fmin)(f1, f2));
        for (int i = 0; i < 12 && best > 0.f; ++i) {
            if (f1 <= f2) { hi = x2; x2 = x1; f2 = f1; x1 = hi - 0.618034f * (hi - lo); f1 = f(x1); }
            else { lo = x1; x1 = x2; f1 = f2; x2 = lo + 0.618034f * (hi - lo); f2 = f(x2); }
            best = (std::fmin)(best, (std::fmin)(f1, f2));
        }
        return best;
    }
    inline float SegSegDist(const float a_p1[3], const float a_q1[3], const float a_p2[3], const float a_q2[3]) {
        float d1[3], d2[3], r[3];
        for (int i = 0; i < 3; ++i) { d1[i] = a_q1[i] - a_p1[i]; d2[i] = a_q2[i] - a_p2[i]; r[i] = a_p1[i] - a_p2[i]; }
        const float a = Dot3(d1, d1), e = Dot3(d2, d2), f = Dot3(d2, r);
        float       s = 0.f, t = 0.f;
        auto        cl = [](float v) { return v < 0.f ? 0.f : (v > 1.f ? 1.f : v); };
        if (a <= 1e-9f && e <= 1e-9f) {
        } else if (a <= 1e-9f) t = cl(f / e);
        else {
            const float c = Dot3(d1, r);
            if (e <= 1e-9f) s = cl(-c / a);
            else {
                const float b = Dot3(d1, d2), den = a * e - b * b;
                s = den > 1e-9f ? cl((b * f - c * e) / den) : 0.f;
                t = (b * s + f) / e;
                if (t < 0.f) { t = 0.f; s = cl(-c / a); }
                else if (t > 1.f) { t = 1.f; s = cl((b - c) / a); }
            }
        }
        float dd = 0.f;
        for (int i = 0; i < 3; ++i) { const float x = (a_p1[i] + d1[i] * s) - (a_p2[i] + d2[i] * t); dd += x * x; }
        return std::sqrt(dd);
    }

    inline float ThingDist(const Thing& a_t, const float a_A[3], const float a_B[3]) {
        float best = 1e30f;
        for (int i = 0; i < a_t.n; ++i) {
            const Piece& q = a_t.p[i];
            if (q.box && best < 1e29f) {
                const float m[3] = { 0.5f * (a_A[0] + a_B[0]), 0.5f * (a_A[1] + a_B[1]), 0.5f * (a_A[2] + a_B[2]) }, e[3] = { a_B[0] - a_A[0], a_B[1] - a_A[1], a_B[2] - a_A[2] };
                if (PointBoxDist(q, m) - 0.5f * Len3(e) > best + 1e-3f) continue;
            }
            const float  d = q.box ? SegBoxDist(q, a_A, a_B) : SegSegDist(a_A, a_B, q.a, q.b) - q.r;
            if (d < best) best = d;
        }
        return best;
    }

    struct Place { float deep{ 0.f }, end{ 0.f }, mid{ 0.f }, dist{ 0.f }; };
    inline Place PlaceOf(const Thing& a_t, const float a_B[3], const float a_X[3], const float a_out[3]) {
        Place o;
        float d[3] = { a_t.tip[0] - a_B[0], a_t.tip[1] - a_B[1], a_t.tip[2] - a_B[2] };
        o.deep     = Dot3(d, a_X);
        o.end      = Dot3(d, a_out);
        if (o.deep > 0.f) {
            for (int i = 0; i < a_t.n; ++i) {
                const Piece& q = a_t.p[i];
                float        a[3], b[3];
                for (int j = 0; j < 3; ++j) { a[j] = q.a[j] - a_B[j]; b[j] = q.b[j] - a_B[j]; }
                const float ha = Dot3(a, a_X), hb = Dot3(b, a_X);
                float       u  = 1.f;
                if (hb <= 0.f) u = ha > 0.f ? ha / (ha - hb) : 0.f;
                for (int j = 0; j < 3; ++j) d[j] = a[j] + u * (b[j] - a[j]);
                if (hb <= 0.f) break;
            }
        }
        o.mid = Dot3(d, a_out);
        o.dist = Len3(d);
        return o;
    }

    constexpr int   kHullMax = 128, kHullSlices = 8;
    constexpr float kHeldNearU = 12.f;
    struct HeldGeo {
        float c[3]{}, R[9]{}, h[3]{};
        int   n{ 0 };
        float v[kHullMax][3]{};
        float rad{ 0.f };
    };

    struct HeldEnd { std::uint32_t id{ 0 }; int ax{ -1 }; float sg{ 1.f }; };
    inline void HeldEndStep(HeldEnd& a_e, std::uint32_t a_id, const float a_h[3], const float a_d[3]) {
        if (a_e.id != a_id) a_e = HeldEnd{};
        a_e.id = a_id;
        int   b = 0;
        float m = a_h[0], l = a_h[0];
        for (int i = 1; i < 3; ++i) {
            if (a_h[i] * std::fabs(a_d[i]) > a_h[b] * std::fabs(a_d[b])) b = i;
            if (a_h[i] < m) m = a_h[i];
            if (a_h[i] > l) l = a_h[i];
        }
        if (m < 0.15f * l) m = 0.15f * l;
        if (a_e.ax >= 0 && !(a_h[b] * std::fabs(a_d[b]) > a_e.sg * a_h[a_e.ax] * a_d[a_e.ax] + m)) return;
        a_e.ax = b;
        a_e.sg = a_d[b] < 0.f ? -1.f : 1.f;
    }

    inline int HeldSlices(const HeldGeo& a_g, const HeldEnd& a_e, float a_c[kHullSlices][3], float a_h[kHullSlices][3]) {
        const int ax = a_e.ax, u[2] = { (ax + 1) % 3, (ax + 2) % 3 };
        if (a_g.n < 4) {
            for (int j = 0; j < 3; ++j) { a_c[0][j] = 0.f; a_h[0][j] = a_g.h[j]; }
            return 1;
        }
        const float H = a_g.h[ax], dz = 2.f * H / static_cast<float>(kHullSlices), rad = a_g.rad;
        float       top = -1e30f, bot = 1e30f;
        for (int i = 0; i < a_g.n; ++i) { const float z = a_e.sg * a_g.v[i][ax]; top = z > top ? z : top; bot = z < bot ? z : bot; }
        float pl[kHullSlices + 1][4];
        for (int s = 0; s <= kHullSlices; ++s) {
            float z = H - dz * static_cast<float>(s);
            z       = z > top ? top : (z < bot ? bot : z);
            for (int j = 0; j < 2; ++j) { pl[s][2 * j] = 1e30f; pl[s][2 * j + 1] = -1e30f; }
            auto add = [&](float x, float y) {
                pl[s][0] = x < pl[s][0] ? x : pl[s][0]; pl[s][1] = x > pl[s][1] ? x : pl[s][1];
                pl[s][2] = y < pl[s][2] ? y : pl[s][2]; pl[s][3] = y > pl[s][3] ? y : pl[s][3];
            };
            for (int i = 0; i < a_g.n; ++i) {
                const float zi = a_e.sg * a_g.v[i][ax];
                if (std::fabs(zi - z) < 1e-3f) add(a_g.v[i][u[0]], a_g.v[i][u[1]]);
                if (!(zi > z)) continue;
                for (int k = 0; k < a_g.n; ++k) {
                    const float zk = a_e.sg * a_g.v[k][ax];
                    if (!(zk < z)) continue;
                    const float t = (zi - z) / (zi - zk);
                    add(a_g.v[i][u[0]] + t * (a_g.v[k][u[0]] - a_g.v[i][u[0]]), a_g.v[i][u[1]] + t * (a_g.v[k][u[1]] - a_g.v[i][u[1]]));
                }
            }
        }
        for (int s = 0; s < kHullSlices; ++s) {
            const float z0 = H - dz * static_cast<float>(s), z1 = z0 - dz;
            float       e[4];
            for (int j = 0; j < 2; ++j) {
                e[2 * j]     = pl[s][2 * j] < pl[s + 1][2 * j] ? pl[s][2 * j] : pl[s + 1][2 * j];
                e[2 * j + 1] = pl[s][2 * j + 1] > pl[s + 1][2 * j + 1] ? pl[s][2 * j + 1] : pl[s + 1][2 * j + 1];
            }
            for (int i = 0; i < a_g.n; ++i) {
                const float z = a_e.sg * a_g.v[i][ax];
                if (z > z0 || z < z1) continue;
                for (int j = 0; j < 2; ++j) {
                    const float x = a_g.v[i][u[j]];
                    e[2 * j]      = x < e[2 * j] ? x : e[2 * j];
                    e[2 * j + 1]  = x > e[2 * j + 1] ? x : e[2 * j + 1];
                }
            }
            float       q = rad;
            const float f = z1 > top ? z1 - top : (z0 < bot ? bot - z0 : 0.f);
            if (f > 0.f) q = f < rad ? std::sqrt(rad * rad - f * f) : 0.f;
            a_c[s][ax] = a_e.sg * 0.5f * (z0 + z1);
            a_h[s][ax] = 0.5f * dz;
            for (int j = 0; j < 2; ++j) {
                a_c[s][u[j]]  = 0.5f * (e[2 * j] + e[2 * j + 1]);
                const float w = 0.5f * (e[2 * j + 1] - e[2 * j]) + q;
                a_h[s][u[j]]  = w > 0.01f ? w : 0.01f;
            }
        }
        return kHullSlices;
    }

    inline float SideClear(const Thing* a_t, int a_n, std::uint32_t a_which, const float a_A[3], const float a_B[3], float a_rc, const float a_off[3], const float a_out[3], float a_hi) {
        const float now  = Dot3(a_off, a_out);
        auto        over = [&](float a_o) {
            float A[3], B[3];
            for (int j = 0; j < 3; ++j) { const float t = a_off[j] + (a_o - now) * a_out[j]; A[j] = a_A[j] + t; B[j] = a_B[j] + t; }
            for (int i = 0; i < a_n; ++i)
                if (((a_which >> i) & 1u) && ThingDist(a_t[i], A, B) < a_rc - kTouchTolU) return true;
            return false;
        };
        if (!(now < a_hi)) return now;
        if (over(a_hi)) return a_hi;
        for (int i = 7; i >= 0; --i) {
            float lo = now + (a_hi - now) * static_cast<float>(i) / 8.f;
            if (!over(lo)) continue;
            float hi = now + (a_hi - now) * static_cast<float>(i + 1) / 8.f;
            for (int k = 0; k < 12; ++k) { const float m = 0.5f * (lo + hi); if (over(m)) lo = m; else hi = m; }
            return hi;
        }
        return now;
    }

    inline float RowSide(int a_k, bool a_inner, const float (*a_B)[3], const float* a_r, float a_cx, const float a_tip[3]) {
        constexpr int kRow[4][5] = { { 0, 1, 2, 3, 4 }, { 5, 6, 7, 8, 9 }, { 25, 26, 11, 12, -1 }, { 27, 28, 13, 14, -1 } };
        for (int q = 0; q < (a_inner ? 4 : 2); ++q) {
            const int n   = q < 2 ? 5 : 4;
            bool      mine = false;
            for (int i = 0; i < n; ++i) mine = mine || kRow[q][i] == a_k;
            if (!mine) continue;
            const float s  = (q & 1) ? 1.f : -1.f, y = a_tip[1];
            const int   f  = kRow[q][0], l = kRow[q][n - 1];
            auto        w  = [&](int i) { return s * (a_B[kRow[q][i]][0] - a_cx); };
            auto        yy = [&](int i) { return a_B[kRow[q][i]][1]; };
            if (!(y <= a_B[f][1] + a_r[a_k]) || !(y >= a_B[l][1] - a_r[a_k])) return 1.f;
            float edge = w(n - 1);
            if (y >= yy(0)) edge = w(0);
            else if (y > yy(n - 1))
                for (int i = 1; i < n; ++i)
                    if (y >= yy(i)) { edge = w(i) + (y - yy(i)) / (yy(i - 1) - yy(i)) * (w(i - 1) - w(i)); break; }
            return s * (a_tip[0] - a_cx) - edge;
        }
        return 1.f;
    }

    constexpr bool SideBody(int a_k) { return a_k != 10 && a_k != 25 && a_k != 27; }
    struct Side {
        bool          on{ false };
        std::uint32_t by{ 0 };
        float         at{ 0.f }, v{ 0.f };
        float         o[2]{}, u[2]{};
        float         tg[3]{};
        bool          tgOn{ false };

        float         from{ 0.f }, t{ 0.f };
        bool          round{ false };

        int           who{ -1 };
        float         tip[3]{};
        float         deep[16]{};

        int           way{ 0 };
        bool          home{ false };
        float         most{ 0.f };
        float         was{ -1e30f };
        float         dr[3]{};
    };
    struct SideIn {
        const Thing*  th{ nullptr };
        int           n{ 0 };
        const float*  row{ nullptr };
        const float  *A{ nullptr }, *B{ nullptr }, *X{ nullptr }, *off{ nullptr };
        float         rc{ 0.f }, dt{ 0.f }, hz{ 2.3f };
        bool          real{ false };
        std::uint32_t present{ 0 };
        std::uint32_t* wide{ nullptr };
        bool          room{ false };
        bool          near1{ false };
        std::uint32_t here{ 0 };
    };

    constexpr bool SizeKind(int a_kind) { return a_kind == kPHeld || a_kind == kPHiggsR || a_kind == kPHiggsL; }
    enum SideEvent : int { kSideNone = 0, kSideOn = 1, kSideDone = 2, kSideLeft = 3 };

    constexpr float kRoomU = 3.8f;
    constexpr float kSnapBackU = 0.3f;

    inline void RoomPlaces(const SideIn& a_i, std::uint32_t a_which, const Window& a_w, float& a_o, float& a_n) {
        const float in[3] = { -a_w.ax[0][0], -a_w.ax[0][1], -a_w.ax[0][2] };
        float       r[3]{};
        for (int i = 1; i < 3; ++i) {
            const float d = Along(a_w, i, a_i.off), m = a_w.hi[i] - 3.f * kHoldTolU, g = d > m ? m : (d < -m ? -m : d);
            for (int j = 0; j < 3; ++j) r[j] += g * a_w.ax[i][j];
        }
        a_o = SideClear(a_i.th, a_i.n, a_which, a_i.A, a_i.B, a_i.rc, r, a_w.ax[0], kRoomU);
        a_n = SideClear(a_i.th, a_i.n, a_which, a_i.A, a_i.B, a_i.rc, r, in, kRoomU);
    }

    inline int RoomWay(const Window& a_w, float a_o, float a_n, float a_out, bool a_short) {
        const bool o = a_o < kRoomU, n = a_n < kRoomU && -a_n < a_w.lo[0] - kHoldU;
        if (a_short && o && n) return a_out + a_n < a_o - a_out ? -1 : 1;
        return o ? 1 : (n ? -1 : 0);
    }
    constexpr float kBuriedU = 0.25f;
    inline float NowDist(const SideIn& a_i, std::uint32_t a_which) {
        float A[3], B[3], m = 1e30f;
        for (int j = 0; j < 3; ++j) { A[j] = a_i.A[j] + a_i.off[j]; B[j] = a_i.B[j] + a_i.off[j]; }
        for (int i = 0; i < a_i.n; ++i)
            if ((a_which >> i) & 1u) { const float d = ThingDist(a_i.th[i], A, B); m = d < m ? d : m; }
        return m;
    }

    inline bool Buried(const SideIn& a_i, std::uint32_t a_which) { return NowDist(a_i, a_which) < a_i.rc - kBuriedU; }

    constexpr float kStillUs = 1.f;
    inline bool Stuck(const SideIn& a_i, std::uint32_t a_which, float& a_was) {
        const float d = NowDist(a_i, a_which), v = d - a_was;
        a_was         = d;
        return d < a_i.rc - kBuriedU && std::fabs(v) < kStillUs * a_i.dt;
    }

    inline void RoomRide(Side& a_s, const Window& a_w, const SideIn& a_i, float a_c, Window& a_we, HoldIn& a_hold) {
        const float w  = kTwoPi * a_i.hz;
        a_hold.release = true;
        a_s.t += a_i.dt;
        a_s.v = SpringV(a_i.dt, a_s.v, a_s.at - a_c, w, 1.f);
        a_s.at += a_s.v * a_i.dt;
        const float at = a_s.at < -kRoomU ? -kRoomU : (a_s.at > kRoomU ? kRoomU : a_s.at);
        const bool in  = std::fabs(a_c - at) > kHoldU ? a_c < at : a_s.way != 1;
        a_we.lo[0]     = in ? at - kHoldU : at - kHoldGapU;
        a_we.hi[0]     = in ? at + kHoldGapU : at + kHoldU;
        for (int j = 0; j < 3; ++j) a_s.tg[j] = at * a_w.ax[0][j];
        a_s.tgOn = true;
        for (int i = 0; i < 2; ++i) {
            const float m = a_w.hi[i + 1] - 3.f * kHoldTolU, g = a_s.home || a_s.way == 2 ? 0.f : (a_s.o[i] > m ? m : (a_s.o[i] < -m ? -m : a_s.o[i]));
            if (a_s.o[i] == g) a_s.u[i] = 0.f;
            else { a_s.u[i] = SpringV(a_i.dt, a_s.u[i], a_s.o[i] - g, w, 1.f); a_s.o[i] += a_s.u[i] * a_i.dt; }
            a_we.lo[i + 1] = a_s.o[i] - kHoldGapU;
            a_we.hi[i + 1] = a_s.o[i] + kHoldGapU;
            for (int j = 0; j < 3; ++j) a_s.tg[j] += a_s.o[i] * a_w.ax[i + 1][j];
        }
    }

    inline void RoomBegin(Side& a_s, const Window& a_w, const SideIn& a_i, int a_way) {
        a_s     = Side{};
        a_s.on  = true;
        a_s.way = a_way;
        a_s.at = a_s.from = Along(a_w, 0, a_i.off);
        for (int i = 0; i < 2; ++i) a_s.o[i] = Along(a_w, i + 1, a_i.off);
    }

    inline bool RoomHome(Side& a_s, const Window& a_w, const SideIn& a_i, Window& a_we, HoldIn& a_hold) {
        a_s.home = true;
        RoomRide(a_s, a_w, a_i, 0.f, a_we, a_hold);
        for (float& v : a_s.dr) v -= v * (1.f - std::exp(-kTwoPi * a_i.hz * a_i.dt));
        return a_s.way == 2 ? std::fabs(a_s.at) < kHoldTolU : a_s.at > a_w.lo[0] && a_s.at < a_w.hi[0];
    }

    inline float CrossDist(const Thing& a_t, const float a_o[3], const float a_X[3], float& a_deep) {
        const Place p = PlaceOf(a_t, a_o, a_X, a_X);
        a_deep        = p.deep;
        if (p.deep > 0.f || a_t.n < 1) return p.dist;
        float d[3] = { a_t.p[0].a[0] - a_t.p[0].b[0], a_t.p[0].a[1] - a_t.p[0].b[1], a_t.p[0].a[2] - a_t.p[0].b[2] };
        if (!Norm3(d)) return p.dist;
        const float k = Dot3(d, a_X);
        if (!(k > 0.2f)) return p.dist;
        const float q[3] = { a_t.tip[0] - p.deep / k * d[0] - a_o[0], a_t.tip[1] - p.deep / k * d[1] - a_o[1], a_t.tip[2] - p.deep / k * d[2] - a_o[2] };
        return Len3(q);
    }
    inline int OpeningAt(const Thing& a_t, const Axes& a_x, float a_back) {
        float       v = 0.f, a = 0.f;
        const float dv = CrossDist(a_t, a_x.vagO, a_x.vagX, v), da = CrossDist(a_t, a_x.rimC, a_x.anaX, a);
        const int   op = dv <= da ? 0 : 1;
        if (!((op ? da : dv) <= kRoomU + a_t.r)) return -1;
        return (op ? a : v) > -a_back ? op : -1;
    }

    constexpr int   kWallBody = 21;

    inline bool WallStep(Side& a_s, const Window& a_w, const Axes& a_x, const SideIn& a_i, Window& a_we, HoldIn& a_hold) {
        std::uint32_t mine = 0, other = 0, by = 0;
        const float   zero[3] = { 0.f, 0.f, 0.f }, in[3] = { -a_w.ax[0][0], -a_w.ax[0][1], -a_w.ax[0][2] };
        float         need = 0.f;
        for (int i = 0; i < a_i.n; ++i) {
            const bool my = a_s.way == 2 && ((a_s.by >> static_cast<std::uint32_t>(a_i.th[i].who)) & 1u) != 0u;
            const int  o  = OpeningAt(a_i.th[i], a_x, my ? a_i.th[i].r : 0.f);
            if (o == 1) mine |= 1u << i;
            if (o != 0) continue;
            if (!my && !(SideClear(a_i.th, a_i.n, 1u << i, a_i.A, a_i.B, a_i.rc, zero, in, kRoomU) > -a_w.lo[0])) continue;
            other |= 1u << i;
            by |= 1u << static_cast<std::uint32_t>(a_i.th[i].who);
        }
        if (other) need = SideClear(a_i.th, a_i.n, other, a_i.A, a_i.B, a_i.rc, zero, in, kRoomU);
        if (a_s.way != 2) {
            if (!(need > -a_w.lo[0]) || !(need < kRoomU)) return false;
            bool finger = true;
            for (int i = 0; i < a_i.n; ++i) finger = finger && (!((other >> i) & 1u) || a_i.th[i].kind == kPFinger);
            if (finger && !Buried(a_i, other)) return false;
            const bool was = a_s.on;
            const float v = a_s.v;
            RoomBegin(a_s, a_w, a_i, 2);
            if (was) a_s.v = v;
            for (int j = 0; j < 3; ++j) a_s.dr[j] = a_i.off[j];
        }
        a_s.by = by;
        if (!other) return !RoomHome(a_s, a_w, a_i, a_we, a_hold) || (a_s = Side{}, true);
        a_s.home = false;
        need += need > 0.f ? kHoldTolU : 0.f;
        if (need > a_s.most && need < kRoomU) a_s.most = need;
        float c = -a_s.most, show = 0.f;
        if (mine) {
            const float far3[3] = { c * a_w.ax[0][0], c * a_w.ax[0][1], c * a_w.ax[0][2] };
            const float o       = SideClear(a_i.th, a_i.n, mine, a_i.A, a_i.B, a_i.rc, far3, a_w.ax[0], a_w.hi[0]);
            if (o > c) { c = o < a_w.hi[0] ? o : 0.f; show = c < a_w.lo[0] ? a_w.lo[0] : c; }
        }
        RoomRide(a_s, a_w, a_i, c, a_we, a_hold);
        const float k = 1.f - std::exp(-kTwoPi * a_i.hz * a_i.dt);
        for (int j = 0; j < 3; ++j) a_s.dr[j] += (show * a_w.ax[0][j] - a_s.dr[j]) * k;
        return true;
    }

    constexpr float kReseatSlackU = 0.25f, kReseatLine = 0.87f;
    inline bool BlownUp(const float a_off[kBodies][3], std::uint32_t a_mask, const Window* a_win, const Side* a_side, const float* a_line, bool a_room) {
        if (!NeedReseat(a_off, a_mask)) return false;
        if (!a_room) return true;
        for (int k = 0; k < kBodies; ++k) {
            if (!((a_mask >> k) & 1u)) continue;
            const float l = Len3(a_off[k]);
            if (!std::isfinite(l)) return true;
            if (!(l > kReseatU)) continue;
            if (!(a_line[k] >= kReseatLine)) return true;
            for (int i = 0; i < 3; ++i) {
                const float d  = Along(a_win[k], i, a_off[k]);
                const float r  = i == 0 && a_side[k].way ? kRoomU : 0.f;
                const float lo = (std::fmin)(a_win[k].lo[i], -r), hi = (std::fmax)(a_win[k].hi[i], r);
                if (!(d >= lo - kReseatSlackU && d <= hi + kReseatSlackU)) return true;
            }
        }
        return false;
    }
    inline void RoomDraw(const Side& a_s, const Window& a_w, float a_d[3]) {
        if (!a_s.way) return;
        if (a_s.way == 2) { for (int j = 0; j < 3; ++j) a_d[j] = a_s.dr[j]; return; }
        const float o = Along(a_w, 0, a_d), c = o < a_w.lo[0] ? a_w.lo[0] : (o > a_w.hi[0] ? a_w.hi[0] : o);
        for (int j = 0; j < 3; ++j) a_d[j] += (c - o) * a_w.ax[0][j];
    }

    inline int SideStep(Side& a_s, const Window& a_w, const SideIn& a_i, const Hold& a_h, Window& a_we, HoldIn& a_hold, bool& a_front) {
        a_front  = false;
        a_s.tgOn = false;
        if (a_s.home) {
            if (RoomHome(a_s, a_w, a_i, a_we, a_hold)) a_s = Side{};
            return kSideNone;
        }
        const float   out = Along(a_w, 0, a_i.off), need = a_w.hi[0] + a_i.rc;
        std::uint32_t in = 0, stay = 0, late = 0;
        float         dist[kThings]{};
        bool          rests = false;
        for (int i = 0; i < a_i.n; ++i) {
            const Thing& t  = a_i.th[i];
            const bool   my = ((a_s.by >> static_cast<std::uint32_t>(t.who)) & 1u) != 0u;
            const Place  p  = PlaceOf(t, a_i.B, a_i.X, a_w.ax[0]);
            if (!(p.dist <= need + t.r)) continue;
            dist[i] = p.dist;
            if (my && t.who < 16) {
                float& m = a_s.deep[t.who];
                if (p.deep > m) m = p.deep;
                rests = rests || !(p.deep < m - t.r);
            }
            if (my && p.deep >= -t.r) stay |= 1u << i;
            if ((a_i.present & PartnerBit(t.kind)) && p.deep > 0.f && ((std::fmin)(p.mid, p.end) < 0.f || (a_i.row && a_i.row[i] < 0.f))) in |= 1u << i;
            else if (((a_i.here >> i) & 1u) && (a_i.present & PartnerBit(t.kind)) && p.deep > 0.f) late |= 1u << i;
        }
        if (a_s.way) rests = true;
        int ev = kSideNone;

        if (!stay || (!a_i.present && !rests)) {
            if (a_s.on) ev = kSideLeft;
            if (a_s.on && a_s.way) {
                if (RoomHome(a_s, a_w, a_i, a_we, a_hold)) a_s = Side{};
                return ev;
            }
            if (a_s.on || a_s.round) a_s = Side{};
        }
        const bool locked = a_h.held && a_h.side[0] < 0;
        if (!a_s.on) {

            const std::uint32_t all = in | late;
            const bool stuck = a_i.room && all && (a_h.held || out < a_w.lo[0] + kHoldTolU) && Stuck(a_i, all, a_s.was);
            if (stuck) in = all;
            if (!in || !(out < 0.f || locked || stuck)) return ev;
            for (int i = 0; i < a_i.n; ++i) {
                if (!((in >> i) & 1u) || !SizeKind(a_i.th[i].kind) || SideClear(a_i.th, a_i.n, 1u << i, a_i.A, a_i.B, a_i.rc, a_i.off, a_w.ax[0], a_w.hi[0]) < a_w.hi[0]) continue;
                in &= ~(1u << i);
                if (a_i.wide) *a_i.wide |= 1u << static_cast<std::uint32_t>(a_i.th[i].who);
            }
            if (!in) return ev;
            const float cr = SideClear(a_i.th, a_i.n, in, a_i.A, a_i.B, a_i.rc, a_i.off, a_w.ax[0], a_w.hi[0]);
            a_front        = cr > out + kSideInU || (stuck && !(cr < a_w.hi[0]));
            if (!a_front) {
                if (out < 0.f) a_hold.release = true;
                return ev;
            }

            if (a_s.round) {
                bool same = false;
                for (int i = 0; i < a_i.n; ++i) {
                    const Thing&        t = a_i.th[i];
                    const std::uint32_t b = 1u << static_cast<std::uint32_t>(t.who);
                    if (((in >> i) & 1u) && !(a_s.by & b)) { same = false; break; }
                    if (t.who != a_s.who) continue;
                    const float mv[3] = { t.tip[0] - a_s.tip[0], t.tip[1] - a_s.tip[1], t.tip[2] - a_s.tip[2] };
                    if (Len3(mv) > t.r) break;
                    same = true;
                }
                if (same) {
                    if (out < 0.f) a_hold.release = true;
                    return ev;
                }
            }
            int way = 0;
            if (a_i.room && !(cr < a_w.hi[0]) && stuck) {
                float o = 0.f, n = 0.f;
                RoomPlaces(a_i, in, a_w, o, n);
                way = RoomWay(a_w, o, n, out, a_i.near1);
            }
            if (!way && (!(cr < a_w.hi[0]) || !(locked || stuck || (a_i.real && out < -kHoldU)))) return ev;
            const bool again = a_s.round;
            a_s              = Side{};
            a_s.on = true;
            a_s.at = a_s.from = out;
            a_s.round         = again;
            a_s.way           = way;
            for (int i = 0; i < a_i.n; ++i)
                if ((in >> i) & 1u) a_s.by |= 1u << static_cast<std::uint32_t>(a_i.th[i].who);
            for (int i = 0; i < 2; ++i) {
                const float d = Along(a_w, i + 1, a_i.off);
                a_s.o[i]      = d < a_we.lo[i + 1] ? a_we.lo[i + 1] : (d > a_we.hi[i + 1] ? a_we.hi[i + 1] : d);
            }
            stay = in;
            ev   = kSideOn;
        }

        const float cr = SideClear(a_i.th, a_i.n, stay, a_i.A, a_i.B, a_i.rc, a_i.off, a_w.ax[0], a_w.hi[0]), c = cr > 0.f ? cr : 0.f;
        a_front        = true;

        if (a_i.room && (a_s.way || !(cr < a_w.hi[0]))) {
            float o = 0.f, n = 0.f;
            RoomPlaces(a_i, stay, a_w, o, n);
            if (a_s.way == 0) a_s.way = Stuck(a_i, stay, a_s.was) && !(out > a_w.lo[0] + kHoldTolU && out < a_w.hi[0] - kHoldTolU) ? RoomWay(a_w, o, n, out, a_i.near1) : 0;
            else if (a_s.way < 0 && o < a_w.hi[0] - kSnapBackU) a_s.way = 1;
            else if (a_s.way > 0 && !(o < kRoomU) && Buried(a_i, stay)) a_s.way = RoomWay(a_w, o, n, out, a_i.near1);
            const float to = a_s.way > 0 ? (o < kRoomU ? o : a_s.at) : (n < kRoomU ? -n : a_s.at);
            if (a_s.way > 0 && to < a_w.hi[0] && a_s.at > a_w.lo[0] && a_s.at < a_w.hi[0] - kTouchTolU) a_s.way = 0;
            else if (a_s.way < 0 && !(to < a_w.lo[0]) && a_s.at > a_w.lo[0]) { a_s = Side{}; return kSideDone; }
            else if (a_s.way) { RoomRide(a_s, a_w, a_i, to, a_we, a_hold); return ev; }
        }
        a_hold.release = true;
        a_s.t += a_i.dt;
        const float w  = kTwoPi * a_i.hz;
        a_s.v          = SpringV(a_i.dt, a_s.v, a_s.at - c, w, 1.f);
        a_s.at += a_s.v * a_i.dt;
        const float at = a_s.at < a_w.lo[0] ? a_w.lo[0] : (a_s.at > a_w.hi[0] - kTouchTolU ? a_w.hi[0] - kTouchTolU : a_s.at);
        a_we.lo[0]     = at;
        a_we.hi[0]     = at + kHoldU < a_w.hi[0] ? at + kHoldU : a_w.hi[0];
        for (int j = 0; j < 3; ++j) a_s.tg[j] = at * a_w.ax[0][j];
        a_s.tgOn = true;
        bool off = true;
        for (int i = 0; i < 2; ++i) {
            const float m = a_w.hi[i + 1] - 3.f * kHoldTolU, g = a_s.o[i] > m ? m : (a_s.o[i] < -m ? -m : a_s.o[i]);
            if (a_s.o[i] == g) a_s.u[i] = 0.f;
            else { a_s.u[i] = SpringV(a_i.dt, a_s.u[i], a_s.o[i] - g, w, 1.f); a_s.o[i] += a_s.u[i] * a_i.dt; }
            a_we.lo[i + 1] = a_s.o[i] - kHoldGapU;
            a_we.hi[i + 1] = a_s.o[i] + kHoldGapU;
            for (int j = 0; j < 3; ++j) a_s.tg[j] += a_s.o[i] * a_w.ax[i + 1][j];
            off = off && std::fabs(a_s.o[i]) < a_w.hi[i + 1] - 2.f * kHoldTolU;
        }
        if (at >= c - kHoldU && off) {
            a_s.on    = false;
            a_s.round = true;
            int nr = -1;
            for (int i = 0; i < a_i.n; ++i)
                if (((stay >> i) & 1u) && (nr < 0 || dist[i] < dist[nr])) nr = i;
            if (nr >= 0) {
                a_s.who = a_i.th[nr].who;
                for (int j = 0; j < 3; ++j) a_s.tip[j] = a_i.th[nr].tip[j];
            }
            return kSideDone;
        }
        return ev;
    }

    inline void HoldFit(Hold& a_h, const Window& a_w) {
        if (!a_h.held) return;
        for (int i = 0; i < 3; ++i) {
            if (a_h.side[i] > 0) { if (a_h.lo[i] > a_w.hi[i] - kHoldGapU) a_h.lo[i] = a_w.hi[i] - kHoldGapU - 1e-4f; }
            else if (a_h.hi[i] < a_w.lo[i] + kHoldGapU) a_h.hi[i] = a_w.lo[i] + kHoldGapU + 1e-4f;
        }
    }
}
