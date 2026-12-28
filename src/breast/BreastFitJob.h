// BreastFitJob.h - rules and helpers without a Havok body of their own
#pragma once

#include "BreastFit.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace PpbBreast::BreastFitJob {

    using BreastFit::kBodies;
    using BreastFit::kStrands;
    using BreastFit::V3;

    struct Placement {
        std::array<V3, kBodies> skin{}, normal{};
        std::array<V3, kStrands>    base{};
        std::array<float, kStrands> baseMoved{};
        bool baseLive{ false };
        float sizeSpread{ 0.f };
        float H{ 0.f }, uvErr{ 0.f };
        std::vector<V3> pts;
    };

    inline float Dist3(const float a[3], const float b[3]) {
        const float d[3] = { a[0] - b[0], a[1] - b[1], a[2] - b[2] };
        return std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    }
    inline float DistV(const V3& a, const V3& b) { return Dist3(a.data(), b.data()); }
    inline float SkinSpread(const std::array<V3, kBodies>& a_p) {
        V3 c{};
        for (const auto& x : a_p) for (int k = 0; k < 3; ++k) c[k] += x[k] / kBodies;
        double sum = 0.0;
        for (const auto& x : a_p) { const double d = DistV(x, c); sum += d * d; }
        return static_cast<float>(std::sqrt(sum / kBodies));
    }

    struct SideIn {
        bool                         live{ false };
        bool                         stUse{ false };
        std::vector<V3>              diskPts;
        V3                           diskNip{};
        std::vector<V3>              livePts;
        V3                           liveNip{};
        float                        uvErr{ 0.f };
        std::string                  preWhy;
        std::array<V3, kStrands>     roots{};
        std::array<V3, kBodies>      defRS{}, defSkin{}, defRSNormal{}, defNormal{};
        std::array<V3, kStrands>     defBase{};
        float                        defCoreD{ 0.f };
        bool                         cacheOk{ false };
        Placement                    cache;
    };
    struct JobIn {
        SideIn side[2];
        int    nSides{ 0 };
        bool   gridOn{ false };
        float  sbBaseRise{ 0.f }, sbLiveFit{ 0.f };
        float  sbShellRadius{ 0.f }, sbShellLength{ 0.f }, sbCoreFrac{ 0.f }, sbSphereOverlap{ 0.f }, sbNippleScale{ 1.f };

        bool   topoWant{ false };
        float  topoOut5[5]{};
    };

    struct PassRec {
        bool        ran{ false };
        double      us{ 0.0 };
        std::size_t nPts{ 0 };
        bool        grid{ false };
        int         gridN[3]{};
        std::string failWhy;
    };
    struct SideOut {
        int               src{ 2 };
        bool              fromDisk{ false };
        std::string       why;
        float             worst{ 0.f };
        Placement         place;
        bool              staleFit{ false };
        float             staleLiveS{ -1.f }, staleDiskS{ -1.f };
        PassRec           pass[2];
        BreastFit::Shapes shp;

        bool                  topoRan{ false };
        BreastFit::TopoFit    topoF;
        BreastFit::TopoShapes topoS;
    };
    struct JobOut {
        SideOut side[2];
    };

    inline void RunFit(const JobIn& a_in, JobOut& a_out) {
        using namespace BreastFit;
        for (int s = 0; s < a_in.nSides && s < 2; ++s) {
            const SideIn& si = a_in.side[s];
            SideOut&      so = a_out.side[s];
            so = SideOut{};
            std::string why;
            bool fitted = false;
            if (si.live) {
                for (int pass = si.stUse ? 0 : 1; pass < 2 && !fitted; ++pass) {
                    const bool              fromDisk = pass == 0;
                    const std::vector<V3>&  pts      = fromDisk ? si.diskPts : si.livePts;
                    const V3&               nip      = fromDisk ? si.diskNip : si.liveNip;
                    why.clear();
                    PassRec& pr = so.pass[pass];
                    pr.ran  = true;
                    pr.nPts = pts.size();
                    PointGrid        fitGrid;
                    const PointGrid* fitGp = (a_in.gridOn && fitGrid.Build(pts, 1.f)) ? &fitGrid : nullptr;
                    pr.grid = fitGp != nullptr;
                    if (fitGp) for (int k = 0; k < 3; ++k) pr.gridN[k] = fitGrid.n[k];
                    const auto fitT0 = std::chrono::steady_clock::now();
                    const auto bs    = FindBase(pts, nip, si.roots, a_in.sbBaseRise, fitGp);
                    const auto fit   = FindSkinPoints(pts, nip, si.roots, &bs.base, fitGp);
                    const auto fitRS = a_in.sbBaseRise > 0.f ? FindSkinPoints(pts, nip, si.roots, nullptr, fitGp) : fit;
                    pr.us = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - fitT0).count();
                    float worst = 0.f, farthest = 0.f;
                    bool finite = fit.ok && fitRS.ok;
                    for (int i = 0; i < kBodies && finite; ++i) {
                        for (float x : fit.skin[i]) finite &= std::isfinite(x);
                        for (float x : fit.normal[i]) finite &= std::isfinite(x);
                        for (float x : fitRS.skin[i]) finite &= std::isfinite(x);
                        worst = (std::max)(worst, DistV(fitRS.skin[i], si.defRS[i]));
                        farthest = (std::max)(farthest, (std::max)(DistV(fit.skin[i], V3{ 0.f, 0.f, 0.f }), DistV(fitRS.skin[i], V3{ 0.f, 0.f, 0.f })));
                    }
                    char b[160];
                    if (!fit.ok) why = "fit failed: " + fit.why;
                    else if (!fitRS.ok) why = "fit failed (root starts): " + fitRS.why;
                    else if (!finite) why = "not a number";
                    else if (farthest > 20.f) { std::snprintf(b, sizeof b, "a point sits %.2f u from her breast node (> 20 u)", farthest); why = b; }
                    else if (worst > 10.f) { std::snprintf(b, sizeof b, "a point sits %.2f u from the default body's (> 10 u)", worst); why = b; }
                    else if (fit.H < 1.5f || fit.H > 15.f) { std::snprintf(b, sizeof b, "nipple %.2f u from her chest wall (1.5-15 expected)", fit.H); why = b; }
                    else if (fit.axis[1] < 0.3f) { std::snprintf(b, sizeof b, "the breast does not point forward (axis y %.2f)", fit.axis[1]); why = b; }
                    else if (fit.pcaFallbacks > 5) { std::snprintf(b, sizeof b, "%d skin normals could not be measured", fit.pcaFallbacks); why = b; }
                    if (why.empty()) {
                        so.place.skin       = fit.skin;
                        so.place.base       = bs.base;
                        so.place.baseMoved  = bs.moved;
                        so.place.baseLive   = true;
                        so.place.sizeSpread = SkinSpread(fitRS.skin);
                        so.place.normal     = fit.normal;
                        so.place.H          = fit.H;
                        so.place.uvErr      = si.uvErr;
                        so.place.pts        = pts;
                        so.src      = 0;
                        so.fromDisk = fromDisk;
                        so.worst    = worst;
                        if (fromDisk) {
                            PointGrid        lgrid;
                            const PointGrid* lgp  = (a_in.gridOn && lgrid.Build(si.livePts, 1.f)) ? &lgrid : nullptr;
                            const auto       lbs  = FindBase(si.livePts, si.liveNip, si.roots, a_in.sbBaseRise, lgp);
                            const auto       lfit = FindSkinPoints(si.livePts, si.liveNip, si.roots, &lbs.base, lgp);
                            so.staleLiveS = lfit.ok && std::isfinite(lfit.H) ? lfit.H : -1.f;
                            so.staleDiskS = fit.H;
                            so.staleFit   = true;
                        }
                        fitted = true;
                        continue;
                    }
                    pr.failWhy = why;
                }
            } else {
                why = si.preWhy;
            }
            if (fitted) continue;
            so.why = why;
            if (a_in.sbLiveFit >= 0.5f && si.cacheOk) {
                so.src   = 1;
                so.place = si.cache;
            } else {

                const bool rs = !(a_in.sbBaseRise > 0.f);
                so.src              = 2;
                so.place.skin       = rs ? si.defRS : si.defSkin;
                so.place.normal     = rs ? si.defRSNormal : si.defNormal;
                so.place.base       = rs ? si.roots : si.defBase;
                for (int k = 0; k < kStrands; ++k) so.place.baseMoved[k] = DistV(so.place.base[k], si.roots[k]);
                so.place.baseLive   = false;
                so.place.sizeSpread = SkinSpread(si.defRS);
                so.place.pts.clear();
                so.place.H = DistV(si.defSkin[0], [&] { V3 c{}; for (const auto& r : si.roots) for (int k = 0; k < 3; ++k) c[k] += r[k] / kStrands; return c; }());
                so.place.uvErr = 0.f;
            }
        }
    }

    inline void RunLayout(const JobIn& a_in, JobOut& a_out) {
        for (int s = 0; s < a_in.nSides && s < 2; ++s) {
            const SideIn& si = a_in.side[s];
            SideOut&      so = a_out.side[s];

            const float coreFallback = si.defCoreD > 0.f ? si.defCoreD : 0.55f * so.place.H;
            so.shp = BreastFit::Layout(so.place.skin, so.place.normal, si.roots, a_in.sbShellRadius, 0.5f * a_in.sbShellLength, so.place.pts,
                                       a_in.sbCoreFrac, coreFallback, a_in.sbSphereOverlap, a_in.sbNippleScale);
        }
    }

    inline void RunTopo(const JobIn& a_in, JobOut& a_out) {
        if (!a_in.topoWant) return;
        const BreastFit::Topology t = BreastFit::TopoB();
        for (int s = 0; s < a_in.nSides && s < 2; ++s) {
            const SideIn& si = a_in.side[s];
            SideOut&      so = a_out.side[s];
            if (so.place.pts.empty()) continue;
            so.topoF = BreastFit::FindSkinPointsTopo(so.place.pts, so.place.skin[0], si.roots, t, a_in.sbBaseRise);
            if (so.topoF.ok) so.topoS = BreastFit::LayoutTopo(so.topoF, t, so.place.pts, a_in.sbShellRadius, a_in.sbSphereOverlap, a_in.sbNippleScale, a_in.topoOut5);
            so.topoRan = true;
        }
    }

    inline std::uint64_t HashTopo(const BreastFit::TopoFit& f, const BreastFit::TopoShapes& sh) {
        std::uint64_t h = 1469598103934665603ull;
        auto mix = [&](const void* d, std::size_t n) {
            const auto* c = static_cast<const unsigned char*>(d);
            for (std::size_t i = 0; i < n; ++i) { h ^= c[i]; h *= 1099511628211ull; }
        };
        const unsigned char ok = f.ok ? 1 : 0;
        mix(&ok, 1);
        mix(f.c0.data(), sizeof(float) * 3);
        mix(f.axis.data(), sizeof(float) * 3);
        mix(&f.H, sizeof(float));
        for (int i = 0; i < BreastFit::kTopoBodies; ++i) {
            mix(f.root[i].data(), sizeof(float) * 3);
            mix(f.start[i].data(), sizeof(float) * 3);
            mix(f.skin[i].data(), sizeof(float) * 3);
            mix(f.normal[i].data(), sizeof(float) * 3);
            mix(&f.vtx[i], sizeof(int));
            mix(sh.centre[i].data(), sizeof(float) * 3);
            mix(&sh.radius[i], sizeof(float));
            mix(&sh.gap[i], sizeof(float));
        }
        mix(&f.pcaFallbacks, sizeof(int));
        return h;
    }

    inline std::uint64_t Hash(const Placement& p, const BreastFit::Shapes& sh) {
        std::uint64_t h = 1469598103934665603ull;
        auto mix = [&](const void* d, std::size_t n) {
            const auto* c = static_cast<const unsigned char*>(d);
            for (std::size_t i = 0; i < n; ++i) { h ^= c[i]; h *= 1099511628211ull; }
        };
        for (const auto& v : p.skin) mix(v.data(), sizeof(float) * 3);
        for (const auto& v : p.normal) mix(v.data(), sizeof(float) * 3);
        for (const auto& v : p.base) mix(v.data(), sizeof(float) * 3);
        mix(p.baseMoved.data(), sizeof(float) * kStrands);
        const unsigned char bl = p.baseLive ? 1 : 0;
        mix(&bl, 1);
        mix(&p.sizeSpread, sizeof(float));
        mix(&p.H, sizeof(float));
        mix(&p.uvErr, sizeof(float));
        const std::uint64_t np = p.pts.size();
        mix(&np, sizeof np);
        for (const auto& v : p.pts) mix(v.data(), sizeof(float) * 3);
        for (const auto& v : sh.centre) mix(v.data(), sizeof(float) * 3);
        for (const auto& v : sh.axis) mix(v.data(), sizeof(float) * 3);
        mix(sh.radius.data(), sizeof(float) * kBodies);
        mix(sh.half.data(), sizeof(float) * kBodies);
        mix(sh.poke.data(), sizeof(float) * kBodies);
        mix(sh.core.data(), sizeof(float) * 3);
        mix(&sh.coreR, sizeof(float));
        mix(&sh.coreD, sizeof(float));
        mix(&sh.coreRoom, sizeof(float));
        mix(&sh.coreT, sizeof(float));
        mix(&sh.coreV, sizeof(float));
        return h;
    }

    enum InPart : int { kInSkin = 0, kInData = 1, kInCache = 2, kInTune = 3, kInMain = 4, kInBones = 5, kInCloth = 6, kInWc = 7, kInParts = 8 };
    inline const char* InPartName(int a_p) {
        static const char* const k[kInParts] = { "her live skin (points, nipples, the stale-skin pass)", "her breast data (roots, the default body)", "her fit cache",
                                                 "the fit keys", "the shape fitted (its read)", "the bones resolved", "her chest class", "her World Collider rows" };
        return (a_p >= 0 && a_p < kInParts) ? k[a_p] : "?";
    }
    struct InHash {
        bool          ok{ false };
        std::uint64_t part[kInParts]{};
    };
    struct Fnv {
        std::uint64_t h{ 1469598103934665603ull };
        void Mix(const void* d, std::size_t n) {
            const auto* c = static_cast<const unsigned char*>(d);
            for (std::size_t i = 0; i < n; ++i) { h ^= c[i]; h *= 1099511628211ull; }
        }
        void B(bool v) { const unsigned char x = v ? 1 : 0; Mix(&x, 1); }
        void I(std::int64_t v) { Mix(&v, sizeof v); }
        void U(std::uint64_t v) { Mix(&v, sizeof v); }
        void F(float v) { Mix(&v, sizeof v); }
        void V(const V3& v) { Mix(v.data(), sizeof(float) * 3); }
        void S(const std::string& s) { U(s.size()); Mix(s.data(), s.size()); }
        void P(const void* p) { U(static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(p))); }
        template <std::size_t N>
        void A(const std::array<V3, N>& a) { for (const auto& v : a) V(v); }
        template <std::size_t N>
        void A(const std::array<float, N>& a) { for (float v : a) F(v); }
        void L(const std::vector<V3>& a) { U(a.size()); for (const auto& v : a) V(v); }
    };
    inline void HashPlacement(Fnv& f, const Placement& p) {
        f.A(p.skin); f.A(p.normal); f.A(p.base); f.A(p.baseMoved); f.B(p.baseLive); f.F(p.sizeSpread); f.F(p.H); f.F(p.uvErr); f.L(p.pts);
    }

    inline std::uint64_t HashCache(const bool a_ok[2], const Placement* const a_p[2], int a_nSides) {
        Fnv f;
        f.I(a_nSides);
        for (int s = 0; s < a_nSides && s < 2; ++s) {
            f.B(a_ok[s]);
            if (a_ok[s] && a_p[s]) HashPlacement(f, *a_p[s]);
        }
        return f.h;
    }

    inline void HashJobIn(const JobIn& a_in, InHash& a_out) {
        Fnv              sk, da, tu;
        bool             ok[2]{};
        const Placement* pc[2]{};
        for (int s = 0; s < a_in.nSides && s < 2; ++s) {
            const SideIn& si = a_in.side[s];
            sk.B(si.live); sk.B(si.stUse); sk.L(si.diskPts); sk.V(si.diskNip); sk.L(si.livePts); sk.V(si.liveNip); sk.F(si.uvErr); sk.S(si.preWhy);
            da.A(si.roots); da.A(si.defRS); da.A(si.defSkin); da.A(si.defRSNormal); da.A(si.defNormal); da.A(si.defBase); da.F(si.defCoreD);
            ok[s] = si.cacheOk;
            pc[s] = &si.cache;
        }
        tu.I(a_in.nSides); tu.B(a_in.gridOn); tu.F(a_in.sbBaseRise); tu.F(a_in.sbLiveFit); tu.F(a_in.sbShellRadius); tu.F(a_in.sbShellLength); tu.F(a_in.sbCoreFrac);
        tu.F(a_in.sbSphereOverlap); tu.F(a_in.sbNippleScale); tu.B(a_in.topoWant);
        for (float v : a_in.topoOut5) tu.F(v);
        a_out.part[kInSkin]  = sk.h;
        a_out.part[kInData]  = da.h;
        a_out.part[kInCache] = HashCache(ok, pc, a_in.nSides);
        a_out.part[kInTune]  = tu.h;
    }

    inline bool WornSame(bool a_keyOn, bool a_wornOnly, bool a_refit, bool a_built, const InHash& a_standing, const InHash& a_now, std::uint32_t* a_diff) {
        std::uint32_t d = 0;
        for (int p = 0; p < kInParts; ++p)
            if (a_standing.part[p] != a_now.part[p]) d |= 1u << p;
        if (a_diff) *a_diff = d;
        return a_keyOn && a_wornOnly && a_refit && a_built && a_standing.ok && a_now.ok && d == 0;
    }

}
