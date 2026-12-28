// BreastFit.h - where the breast's pieces sit on her skin (declarations)
#pragma once

#include <array>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace PpbBreast::BreastFit {

    constexpr int   kStrands = 8, kStages = 3, kBodies = 1 + kStrands * kStages;
    constexpr float kStageF[kStages] = { 0.25f, 0.5f, 0.75f };
    constexpr float kTubes[3] = { 0.4f, 0.8f, 1.6f };
    constexpr float kTMin = -2.f, kTMax = 12.f;
    constexpr float kPcaRadii[3] = { 1.2f, 1.8f, 2.6f };
    constexpr int   kPcaMinPts = 8;
    constexpr float kMinR = 0.1f, kCapR = 3.5f;
    constexpr int   kPokeIters = 3;
    constexpr double kBaseStep = 0.025;
    constexpr int    kBaseSteps = 24;
    constexpr float kCoreCap = 5.f, kCoreGap = 0.05f;
    constexpr int   kCoreTN = 7, kCoreVN = 11;
    constexpr int   kCore = kBodies;
    constexpr int   kRigBodies = kBodies + 1;

    using V3 = std::array<float, 3>;
    inline int BodyIndex(int a_strand, int a_stage) { return 1 + a_strand * kStages + a_stage; }
    inline int StrandOf(int a_body) { return a_body <= 0 ? -1 : (a_body - 1) / kStages; }
    inline int StageOf(int a_body) { return a_body <= 0 ? -1 : (a_body - 1) % kStages; }

    struct PointGrid {
        bool        ok{ false };
        float       cell{ 1.f };
        double      org[3]{};
        int         n[3]{};
        std::vector<int> start;
        std::vector<int> idx;
        mutable std::vector<std::uint32_t> mark;
        mutable std::uint32_t stamp{ 0 };
        mutable std::vector<std::uint64_t> bits;
        bool Build(const std::vector<V3>& a_pts, float a_cell = 1.f);
    };

    struct SkinFit {
        bool        ok{ false };
        std::string why;
        V3          c0{}, axis{};
        float       H{ 0.f };
        std::array<V3, kBodies>    skin{}, normal{};
        std::array<float, kBodies> rayPerp{};
        int         pcaFallbacks{ 0 };
    };

    struct Base {
        std::array<V3, kStrands>    base{};
        std::array<float, kStrands> f{}, moved{};
    };
    Base FindBase(const std::vector<V3>& a_pts, const V3& a_nipple, const std::array<V3, kStrands>& a_roots, float a_rise,
                  const PointGrid* a_grid = nullptr);

    SkinFit FindSkinPoints(const std::vector<V3>& a_pts, const V3& a_nipple, const std::array<V3, kStrands>& a_roots,
                           const std::array<V3, kStrands>* a_starts = nullptr, const PointGrid* a_grid = nullptr);

    struct Shapes {
        std::array<V3, kBodies>    centre{}, axis{};
        std::array<float, kBodies> radius{}, half{}, poke{};
        V3    core{};
        float coreR{ 0.f }, coreD{ 0.f }, coreRoom{ 0.f }, coreT{ 0.f }, coreV{ 0.f };
    };

    Shapes Layout(const std::array<V3, kBodies>& a_skin, const std::array<V3, kBodies>& a_normal, const std::array<V3, kStrands>& a_roots,
                  float a_shellR, float a_halfLen, const std::vector<V3>& a_pts, float a_coreFrac, float a_coreDFallback, float a_overlap = 0.f,
                  float a_nippleScale = 1.f);

    int Neighbours(int a_body, int (&a_out)[8]);
    float SegDist(const V3& a_p, const V3& a_c, const V3& a_axis, float a_half);

    V3 MinEigVec(const double a_c[3][3]);

    constexpr int kTopoBodies = 30;
    enum TopoRing : int { kRingNone = -1, kRingBase = 0, kRingMid = 1, kRingTip = 2, kRingNipple = 3, kRingSkirt = 4 };
    struct Topology {
        int    ring[kTopoBodies]{};
        double sig[kTopoBodies]{};
        double frac[kTopoBodies]{};
        int    parent[kTopoBodies]{};
        bool   shell(int a_i) const { return a_i >= 0 && a_i < kTopoBodies && ring[a_i] != kRingNone; }
    };
    Topology TopoB();

    int TopoNeighbours(const Topology& a_t, int a_body, int (&a_out)[12]);
    struct TopoFit {
        bool        ok{ false };
        std::string why;
        V3          c0{}, axis{};
        float       H{ 0.f };
        std::array<V3, kTopoBodies>  root{}, start{}, skin{}, normal{};
        std::array<int, kTopoBodies> vtx{};
        int         pcaFallbacks{ 0 };
    };

    TopoFit FindSkinPointsTopo(const std::vector<V3>& a_pts, const V3& a_nipple, const std::array<V3, kStrands>& a_roots, const Topology& a_t, float a_rise);
    struct TopoShapes {
        std::array<V3, kTopoBodies>    centre{};
        std::array<float, kTopoBodies> radius{}, gap{};
    };

    TopoShapes LayoutTopo(const TopoFit& a_f, const Topology& a_t, const std::vector<V3>& a_pts, float a_shellR, float a_overlap, float a_nippleScale,
                          const float a_out[5]);

    void ClassicBlendOf(int a_ring, double a_sig, int& a_a, int& a_b, float& a_t);

    void BlendBone(const float a_Pa[12], const float a_Pb[12], const V3& a_ca, const V3& a_cb, const float a_rest[3], float a_t, float a_out[12]);

    int TopoRing(const Topology& a_t, int a_ring, int (&a_out)[12]);

    int TopoNearest(const Topology& a_t, int a_ring, double a_sig);

    int TopoStage(const Topology& a_t, int a_body);

    int TopoClassicTwin(const Topology& a_t, int a_body);

    void TopoArcWeights(const Topology& a_t, float a_out[kTopoBodies]);

    float TopoDepthAt(const Topology& a_t, int a_body, const float a_dial[3][8]);

    int TopoRingRods(const Topology& a_t, int a_ringsOn, int a_a[32], int a_b[32]);

    void TopoMasses(const Topology& a_t, const float a_up[kTopoBodies], float a_mass, float a_out[kTopoBodies]);

    void TopoBlendOf(const Topology& a_t, int a_stage, double a_sig, int& a_a, int& a_b, float& a_tt);

    constexpr std::uint32_t kTopoKeepHalf    = (1u << 0) | (1u << 25) | (1u << 1) | (1u << 3) | (1u << 5) | (1u << 7) | (1u << 9) | (1u << 12) | (1u << 14) |
                                               (1u << 16) | (1u << 18) | (1u << 19) | (1u << 21) | (1u << 23) | (1u << 27) | (1u << 29);
    constexpr std::uint32_t kTopoKeepQuarter = (1u << 0) | (1u << 25) | (1u << 3) | (1u << 9) | (1u << 11) | (1u << 15) | (1u << 21) | (1u << 23) | (1u << 28);

}
