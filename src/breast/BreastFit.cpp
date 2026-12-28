// BreastFit.cpp - where the breast's pieces sit on her skin
#include "BreastFit.h"

#include <algorithm>
#include <intrin.h>

namespace PpbBreast::BreastFit {

    namespace {
        struct D3 { double x, y, z; };
        D3    Of(const V3& a) { return { a[0], a[1], a[2] }; }
        V3    Out(const D3& a) { return { static_cast<float>(a.x), static_cast<float>(a.y), static_cast<float>(a.z) }; }
        D3    Sub(const D3& a, const D3& b) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
        D3    Add(const D3& a, const D3& b) { return { a.x + b.x, a.y + b.y, a.z + b.z }; }
        D3    Mul(const D3& a, double s) { return { a.x * s, a.y * s, a.z * s }; }
        double Dot(const D3& a, const D3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
        double Len(const D3& a) { return std::sqrt(Dot(a, a)); }
        D3    Unit(const D3& a) {
            const double L = Len(a);
            return L > 1e-9 ? D3{ a.x / L, a.y / L, a.z / L } : D3{ 0, 0, 0 };
        }

        void GridBegin(const PointGrid& g) {
            if (++g.stamp == 0u) {
                std::fill(g.mark.begin(), g.mark.end(), 0u);
                g.stamp = 1u;
            }
        }
        int GridCoord(const PointGrid& g, double v, int k) {
            const double f = std::floor((v - g.org[k]) / g.cell);
            if (!(f > 0.0)) return 0;
            return f >= static_cast<double>(g.n[k] - 1) ? g.n[k] - 1 : static_cast<int>(f);
        }

        void GridBall(const PointGrid& g, const D3& s, double hw) {
            const double lo[3] = { s.x - hw, s.y - hw, s.z - hw }, hi[3] = { s.x + hw, s.y + hw, s.z + hw };
            const double sc[3] = { s.x, s.y, s.z };
            const double r2 = hw * hw;
            int a[3], b[3];
            for (int k = 0; k < 3; ++k) {
                if (hi[k] < g.org[k] || lo[k] > g.org[k] + g.n[k] * static_cast<double>(g.cell)) return;
                a[k] = GridCoord(g, lo[k], k);
                b[k] = GridCoord(g, hi[k], k);
            }
            auto gap = [&](int a_k, int a_i) {
                const double c0 = g.org[a_k] + a_i * static_cast<double>(g.cell), c1 = c0 + g.cell;
                return sc[a_k] < c0 ? c0 - sc[a_k] : (sc[a_k] > c1 ? sc[a_k] - c1 : 0.0);
            };
            for (int z = a[2]; z <= b[2]; ++z) {
                const double dz = gap(2, z), dz2 = dz * dz;
                if (dz2 > r2) continue;
                for (int y = a[1]; y <= b[1]; ++y) {
                    const double dy = gap(1, y), dyz2 = dz2 + dy * dy;
                    if (dyz2 > r2) continue;
                    for (int x = a[0]; x <= b[0]; ++x) {
                        const double dx = gap(0, x);
                        if (dyz2 + dx * dx > r2) continue;
                        const std::size_t c = (static_cast<std::size_t>(z) * g.n[1] + static_cast<std::size_t>(y)) * g.n[0] + static_cast<std::size_t>(x);
                        if (g.mark[c] == g.stamp) continue;
                        g.mark[c] = g.stamp;
                        for (int j = g.start[c]; j < g.start[c + 1]; ++j) {
                            const unsigned i = static_cast<unsigned>(g.idx[static_cast<std::size_t>(j)]);
                            g.bits[i >> 6] |= std::uint64_t{ 1 } << (i & 63u);
                        }
                    }
                }
            }
        }

        void GridSeg(const PointGrid& g, const D3& A, const D3& B, double R) {
            const D3     AB = Sub(B, A);
            const double L  = Len(AB);
            if (!(L >= 0.0 && L < 1e5) || !(R >= 0.0 && R < 1e5)) {
                for (std::size_t i = 0; i < g.idx.size(); ++i) g.bits[i >> 6] |= std::uint64_t{ 1 } << (i & 63u);
                return;
            }
            const int    steps = L > 0.0 ? static_cast<int>(std::ceil(L / g.cell)) : 0;
            const double hw    = R + (steps > 0 ? 0.5 * (L / steps) : 0.0) + 1e-3;
            for (int i = 0; i <= steps; ++i) {
                const D3 s = steps > 0 ? Add(A, Mul(AB, static_cast<double>(i) / steps)) : A;
                GridBall(g, s, hw);
            }
        }

        void GridCollect(const PointGrid& g, std::vector<int>& out) {
            out.clear();
            for (std::size_t w = 0; w < g.bits.size(); ++w) {
                std::uint64_t b = g.bits[w];
                if (!b) continue;
                g.bits[w] = 0;
                while (b) {
                    unsigned long k = 0;
                    _BitScanForward64(&k, b);
                    out.push_back(static_cast<int>(w * 64 + k));
                    b &= b - 1;
                }
            }
        }

        D3 InwardNormal(const std::vector<V3>& a_pts, const D3& a_p, const D3& a_c0, const D3& a_fallback, bool& a_usedFallback,
                        const PointGrid* a_grid = nullptr, std::vector<int>* a_cand = nullptr) {
            if (a_grid && a_cand) {
                a_usedFallback = false;
                std::vector<int>& cand = *a_cand;
                for (float rad : kPcaRadii) {
                    GridBegin(*a_grid);
                    GridSeg(*a_grid, a_p, a_p, rad);
                    GridCollect(*a_grid, cand);
                    double m[3]{};
                    int    n = 0;
                    for (int i : cand) {
                        const auto& q = a_pts[static_cast<std::size_t>(i)];
                        const D3 d = Sub(Of(q), a_p);
                        if (Len(d) <= rad) { m[0] += q[0]; m[1] += q[1]; m[2] += q[2]; ++n; }
                    }
                    if (n < kPcaMinPts) continue;
                    for (double& x : m) x /= n;
                    double cov[3][3]{};
                    for (int i : cand) {
                        const auto& q = a_pts[static_cast<std::size_t>(i)];
                        if (Len(Sub(Of(q), a_p)) > rad) continue;
                        const double d[3] = { q[0] - m[0], q[1] - m[1], q[2] - m[2] };
                        for (int r = 0; r < 3; ++r)
                            for (int j = 0; j < 3; ++j) cov[r][j] += d[r] * d[j];
                    }
                    const V3 e = MinEigVec(cov);
                    D3 nrm = Unit(Of(e));
                    if (Len(nrm) < 0.5) continue;
                    if (Dot(nrm, Sub(a_c0, a_p)) < 0) nrm = Mul(nrm, -1.0);
                    return nrm;
                }
                a_usedFallback = true;
                return Unit(a_fallback);
            }
            a_usedFallback = false;
            for (float rad : kPcaRadii) {
                double m[3]{};
                int    n = 0;
                for (const auto& q : a_pts) {
                    const D3 d = Sub(Of(q), a_p);
                    if (Len(d) <= rad) { m[0] += q[0]; m[1] += q[1]; m[2] += q[2]; ++n; }
                }
                if (n < kPcaMinPts) continue;
                for (double& x : m) x /= n;
                double cov[3][3]{};
                for (const auto& q : a_pts) {
                    if (Len(Sub(Of(q), a_p)) > rad) continue;
                    const double d[3] = { q[0] - m[0], q[1] - m[1], q[2] - m[2] };
                    for (int i = 0; i < 3; ++i)
                        for (int j = 0; j < 3; ++j) cov[i][j] += d[i] * d[j];
                }
                const V3 e = MinEigVec(cov);
                D3 nrm = Unit(Of(e));
                if (Len(nrm) < 0.5) continue;
                if (Dot(nrm, Sub(a_c0, a_p)) < 0) nrm = Mul(nrm, -1.0);
                return nrm;
            }
            a_usedFallback = true;
            return Unit(a_fallback);
        }
    }

    V3 MinEigVec(const double a_c[3][3]) {
        double a[3][3], v[3][3] = { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 } };
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j) a[i][j] = a_c[i][j];
        constexpr int kPairs[3][2] = { { 0, 1 }, { 0, 2 }, { 1, 2 } };
        for (int sweep = 0; sweep < 12; ++sweep) {
            const double off = a[0][1] * a[0][1] + a[0][2] * a[0][2] + a[1][2] * a[1][2];
            if (off < 1e-18) break;
            for (const auto& pq : kPairs) {
                const int p = pq[0], q = pq[1];
                if (std::abs(a[p][q]) < 1e-12) continue;
                const double theta = (a[q][q] - a[p][p]) / (2.0 * a[p][q]);
                const double t     = (theta >= 0 ? 1.0 : -1.0) / (std::abs(theta) + std::sqrt(theta * theta + 1.0));
                const double cs    = 1.0 / std::sqrt(t * t + 1.0);
                const double sn    = t * cs;
                for (int k = 0; k < 3; ++k) {
                    const double akp = a[k][p], akq = a[k][q];
                    a[k][p] = cs * akp - sn * akq;
                    a[k][q] = sn * akp + cs * akq;
                }
                for (int k = 0; k < 3; ++k) {
                    const double apk = a[p][k], aqk = a[q][k];
                    a[p][k] = cs * apk - sn * aqk;
                    a[q][k] = sn * apk + cs * aqk;
                }
                for (int k = 0; k < 3; ++k) {
                    const double vkp = v[k][p], vkq = v[k][q];
                    v[k][p] = cs * vkp - sn * vkq;
                    v[k][q] = sn * vkp + cs * vkq;
                }
            }
        }
        int i = 0;
        for (int j = 1; j < 3; ++j)
            if (a[j][j] < a[i][i]) i = j;
        return { static_cast<float>(v[0][i]), static_cast<float>(v[1][i]), static_cast<float>(v[2][i]) };
    }

    namespace {

        int Project(const std::vector<V3>& a_pts, const D3& q, const D3& nk, double& a_perp) {
            int best = -1;
            a_perp = 0.0;
            for (float tube : kTubes) {
                for (int i = 0; i < static_cast<int>(a_pts.size()); ++i) {
                    const D3 d = Sub(Of(a_pts[i]), q);
                    const double t = Dot(d, nk);
                    if (t < kTMin || t > kTMax) continue;
                    const double perp = Len(Sub(d, Mul(nk, t)));
                    if (perp <= tube && (best < 0 || perp < a_perp)) { best = i; a_perp = perp; }
                }
                if (best >= 0) break;
            }
            return best;
        }

        int ProjectG(const std::vector<V3>& a_pts, const PointGrid& g, const D3& q, const D3& nk, double& a_perp, std::vector<int>& cand) {
            int best = -1;
            a_perp = 0.0;
            const D3 A = Add(q, Mul(nk, kTMin)), B = Add(q, Mul(nk, kTMax));
            for (float tube : kTubes) {
                GridBegin(g);
                GridSeg(g, A, B, tube);
                GridCollect(g, cand);
                for (int i : cand) {
                    const D3 d = Sub(Of(a_pts[static_cast<std::size_t>(i)]), q);
                    const double t = Dot(d, nk);
                    if (t < kTMin || t > kTMax) continue;
                    const double perp = Len(Sub(d, Mul(nk, t)));
                    if (perp <= tube && (best < 0 || perp < a_perp)) { best = i; a_perp = perp; }
                }
                if (best >= 0) break;
            }
            return best;
        }
    }

    bool PointGrid::Build(const std::vector<V3>& a_pts, float a_cell) {
        ok = false;
        start.clear();
        idx.clear();
        mark.clear();
        bits.clear();
        stamp = 0u;
        if (!(a_cell > 0.f) || a_pts.empty() || a_pts.size() > 0x3FFFFFFFull) return false;
        cell = a_cell;
        double lo[3] = { 1e300, 1e300, 1e300 }, hi[3] = { -1e300, -1e300, -1e300 };
        for (const auto& p : a_pts)
            for (int k = 0; k < 3; ++k) {
                if (!std::isfinite(p[k])) return false;
                lo[k] = (std::min)(lo[k], static_cast<double>(p[k]));
                hi[k] = (std::max)(hi[k], static_cast<double>(p[k]));
            }
        std::size_t cells = 1;
        for (int k = 0; k < 3; ++k) {
            org[k] = lo[k];
            const double span = std::floor((hi[k] - lo[k]) / cell);
            if (!(span >= 0.0 && span < 4096.0)) return false;
            n[k] = static_cast<int>(span) + 1;
            cells *= static_cast<std::size_t>(n[k]);
        }
        if (cells > (std::size_t{ 1 } << 22)) return false;
        start.assign(cells + 1, 0);
        std::vector<std::size_t> cellOf(a_pts.size());
        for (std::size_t i = 0; i < a_pts.size(); ++i) {
            int c3[3];
            for (int k = 0; k < 3; ++k) c3[k] = GridCoord(*this, static_cast<double>(a_pts[i][k]), k);
            const std::size_t c = (static_cast<std::size_t>(c3[2]) * n[1] + static_cast<std::size_t>(c3[1])) * n[0] + static_cast<std::size_t>(c3[0]);
            cellOf[i] = c;
            ++start[c + 1];
        }
        for (std::size_t c = 0; c < cells; ++c) start[c + 1] += start[c];
        idx.resize(a_pts.size());
        std::vector<int> fill(start.begin(), start.end() - 1);
        for (std::size_t i = 0; i < a_pts.size(); ++i) idx[static_cast<std::size_t>(fill[cellOf[i]]++)] = static_cast<int>(i);
        mark.assign(cells, 0u);
        bits.assign((a_pts.size() + 63) / 64, 0ull);
        ok = true;
        return true;
    }

    Base FindBase(const std::vector<V3>& a_pts, const V3& a_nipple, const std::array<V3, kStrands>& a_roots, float a_rise, const PointGrid* a_grid) {
        const PointGrid* g = a_grid && a_grid->ok && a_grid->idx.size() == a_pts.size() ? a_grid : nullptr;
        std::vector<int> cand;
        Base out;
        out.base = a_roots;
        if (!(a_rise > 0.f)) return out;
        D3 c0{ 0, 0, 0 };
        for (const auto& r : a_roots) c0 = Add(c0, Of(r));
        c0 = Mul(c0, 1.0 / kStrands);
        const D3 N  = Of(a_nipple);
        const double H = Len(Sub(N, c0));
        if (!(H >= 1.0)) return out;
        const D3 a = Unit(Sub(N, c0));

        double cov[3][3]{};
        for (const auto& r : a_roots) {
            const D3 d = Sub(Of(r), c0);
            const double dd[3] = { d.x, d.y, d.z };
            for (int i = 0; i < 3; ++i)
                for (int j = 0; j < 3; ++j) cov[i][j] += dd[i] * dd[j];
        }
        D3 n = Unit(Of(MinEigVec(cov)));
        if (Dot(n, Sub(N, c0)) < 0) n = Mul(n, -1.0);
        const double Hn = Dot(Sub(N, c0), n);
        for (int k = 0; k < kStrands; ++k) {
            const D3 rk = Of(a_roots[k]);
            const D3 v  = Sub(rk, c0);
            const double hk = Dot(v, a);
            const D3 radial = Sub(v, Mul(a, hk));
            const double rho = Len(radial);
            if (rho < 0.5) continue;
            const D3 uk = Mul(radial, 1.0 / rho);
            const D3 nk = Unit(Add(Mul(a, rho), Mul(uk, H - hk)));
            bool   haveH0 = false;
            double h0 = 0.0;
            for (int step = 0; step <= kBaseSteps; ++step) {
                const double f = kBaseStep * step;
                const D3 q = Add(rk, Mul(Sub(N, rk), f));
                double perp = 0.0;
                const int best = g ? ProjectG(a_pts, *g, q, nk, perp, cand) : Project(a_pts, q, nk, perp);
                if (best < 0) continue;
                const double h = Dot(Sub(Of(a_pts[best]), c0), n);
                if (!haveH0) { haveH0 = true; h0 = h; continue; }
                if (h >= h0 + a_rise * (Hn - h0)) {
                    out.base[k]  = a_pts[best];
                    out.f[k]     = static_cast<float>(f);
                    out.moved[k] = static_cast<float>(Len(Sub(Of(a_pts[best]), rk)));
                    break;
                }
            }
        }
        return out;
    }

    SkinFit FindSkinPoints(const std::vector<V3>& a_pts, const V3& a_nipple, const std::array<V3, kStrands>& a_roots,
                           const std::array<V3, kStrands>* a_starts, const PointGrid* a_grid) {
        const PointGrid* g = a_grid && a_grid->ok && a_grid->idx.size() == a_pts.size() ? a_grid : nullptr;
        std::vector<int> cand;
        SkinFit out;
        D3 c0{ 0, 0, 0 };
        for (const auto& r : a_roots) c0 = Add(c0, Of(r));
        c0 = Mul(c0, 1.0 / kStrands);
        const D3 N  = Of(a_nipple);
        const D3 ax = Sub(N, c0);
        const double H = Len(ax);
        out.c0 = Out(c0);
        out.H  = static_cast<float>(H);
        if (!(H >= 1.0)) {
            out.why = "the nipple is " + std::to_string(H) + " u from the base centre (< 1 u)";
            return out;
        }
        const D3 a = Unit(ax);
        out.axis   = Out(a);
        out.skin[0] = a_nipple;
        std::array<D3, kBodies> rays{};
        for (int k = 0; k < kStrands; ++k) {
            const D3 rk = Of(a_starts ? (*a_starts)[k] : a_roots[k]);
            const D3 v  = Sub(rk, c0);
            const double hk = Dot(v, a);
            const D3 radial = Sub(v, Mul(a, hk));
            const double rho = Len(radial);
            if (rho < 0.5) {
                out.why = "strand " + std::to_string(k + 1) + "'s start lies on the nipple axis";
                return out;
            }
            const D3 uk = Mul(radial, 1.0 / rho);
            const D3 nk = Unit(Add(Mul(a, rho), Mul(uk, H - hk)));
            for (int s = 0; s < kStages; ++s) {
                const D3 q = Add(rk, Mul(Sub(N, rk), kStageF[s]));
                int    best = -1;
                double bestPerp = 0.0;
                if (g) best = ProjectG(a_pts, *g, q, nk, bestPerp, cand);
                else
                for (float tube : kTubes) {
                    for (int i = 0; i < static_cast<int>(a_pts.size()); ++i) {
                        const D3 d = Sub(Of(a_pts[i]), q);
                        const double t = Dot(d, nk);
                        if (t < kTMin || t > kTMax) continue;
                        const double perp = Len(Sub(d, Mul(nk, t)));
                        if (perp <= tube && (best < 0 || perp < bestPerp)) { best = i; bestPerp = perp; }
                    }
                    if (best >= 0) break;
                }
                if (best < 0) {
                    out.why = "strand " + std::to_string(k + 1) + " stage " + std::to_string(s + 1) + ": no skin near its ray";
                    return out;
                }
                const int b = BodyIndex(k, s);
                out.skin[b]    = a_pts[best];
                out.rayPerp[b] = static_cast<float>(bestPerp);
                rays[b]        = nk;
            }
        }
        for (int i = 0; i < kBodies; ++i) {
            const D3 fb = i == 0 ? Mul(a, -1.0) : Mul(rays[i], -1.0);
            bool used = false;
            out.normal[i] = Out(InwardNormal(a_pts, Of(out.skin[i]), c0, fb, used, g, &cand));
            out.pcaFallbacks += used ? 1 : 0;
        }
        out.ok = true;
        return out;
    }

    float SegDist(const V3& a_p, const V3& a_c, const V3& a_axis, float a_half) {
        const D3 d  = Sub(Of(a_p), Of(a_c));
        const D3 ax = Of(a_axis);
        const double t = (std::max)(-static_cast<double>(a_half), (std::min)(static_cast<double>(a_half), Dot(d, ax)));
        return static_cast<float>(Len(Sub(d, Mul(ax, t))));
    }

    namespace {
        double SegDistD(const V3& a_p, const D3& c, const D3& ax, double h) {
            const D3 d = Sub(Of(a_p), c);
            const double t = (std::max)(-h, (std::min)(h, Dot(d, ax)));
            return Len(Sub(d, Mul(ax, t)));
        }
    }

    int Neighbours(int a_body, int (&a_out)[8]) {
        int n = 0;
        if (a_body == 0) {
            for (int k = 0; k < kStrands; ++k) a_out[n++] = BodyIndex(k, kStages - 1);
            return n;
        }
        const int k = (a_body - 1) / kStages, s = (a_body - 1) % kStages;
        a_out[n++] = BodyIndex((k + kStrands - 1) % kStrands, s);
        a_out[n++] = BodyIndex((k + 1) % kStrands, s);
        if (s > 0) a_out[n++] = BodyIndex(k, s - 1);
        a_out[n++] = s < kStages - 1 ? BodyIndex(k, s + 1) : 0;
        return n;
    }

    Shapes Layout(const std::array<V3, kBodies>& a_skin, const std::array<V3, kBodies>& a_normal, const std::array<V3, kStrands>& a_roots,
                  float a_shellR, float a_halfLen, const std::vector<V3>& a_pts, float a_coreFrac, float a_coreDFallback, float a_overlap,
                  float a_nippleScale) {
        Shapes out;

        std::array<double, kBodies> radii{};
        {
            const double hi = (std::min)(static_cast<double>(a_shellR), static_cast<double>(kCapR));
            const double lo = (std::min)(static_cast<double>(kMinR), hi);
            for (int i = 0; i < kBodies; ++i) {
                if (a_overlap > 0.f) {
                    int nb[8];
                    const int n = Neighbours(i, nb);
                    double farthest = 0.0;
                    for (int j = 0; j < n; ++j) farthest = (std::max)(farthest, Len(Sub(Of(a_skin[i]), Of(a_skin[nb[j]]))));
                    radii[i] = (std::min)((std::max)(a_overlap * farthest, lo), hi);
                } else {
                    radii[i] = (std::min)((std::max)(static_cast<double>(a_shellR), static_cast<double>(kMinR)), static_cast<double>(kCapR));
                }
            }

            radii[0] = (std::min)((std::max)(radii[0] * static_cast<double>(a_nippleScale), lo), hi);
        }

        D3 c0{ 0, 0, 0 };
        for (const auto& q : a_roots) c0 = Add(c0, Of(q));
        c0 = Mul(c0, 1.0 / kStrands);
        std::array<D3, kBodies> tan{};
        for (int k = 0; k < kStrands; ++k)
            for (int s = 0; s < kStages; ++s) {
                const int i = BodyIndex(k, s);
                const D3 prev = s == 0 ? Of(a_roots[k]) : Of(a_skin[BodyIndex(k, s - 1)]);
                const D3 next = s < kStages - 1 ? Of(a_skin[BodyIndex(k, s + 1)]) : Of(a_skin[0]);
                const D3 t = Unit(Sub(next, prev));
                const D3 n = Of(a_normal[i]);
                tan[i] = Unit(Sub(t, Mul(n, Dot(t, n))));
            }
        for (int i = 0; i < kBodies; ++i) {
            const double r  = radii[i];
            const double h  = i == 0 ? 0.0 : (std::max)(0.0, static_cast<double>(a_halfLen));
            const D3     ax = h > 0.0 ? tan[i] : D3{ 0, 0, 0 };
            const D3     n  = Of(a_normal[i]);
            D3 c = Add(Of(a_skin[i]), Mul(n, r));
            double poke = 0.0;
            if (!a_pts.empty()) {
                for (int it = 0; it < kPokeIters; ++it) {
                    double dmin = 1e30;
                    for (const auto& q : a_pts) dmin = (std::min)(dmin, SegDistD(q, c, ax, h));
                    poke = r - dmin;
                    if (poke <= 1e-4) break;
                    c = Add(c, Mul(n, poke));
                }
                double dmin = 1e30;
                for (const auto& q : a_pts) dmin = (std::min)(dmin, SegDistD(q, c, ax, h));
                poke = r - dmin;
            }
            out.centre[i] = Out(c);
            out.axis[i]   = Out(ax);
            out.radius[i] = static_cast<float>(r);
            out.half[i]   = static_cast<float>(h);
            out.poke[i]   = static_cast<float>(poke);
        }

        const D3 a  = Unit(Sub(Of(a_skin[0]), c0));
        const double Hn = Len(Sub(Of(a_skin[0]), c0));
        const D3 dn = Unit(Sub(D3{ 0, 0, -1 }, Mul(a, -a.z)));
        bool   have = false;
        double bestR = 0, bestD = 0, bestRoom = 0, bestT = 0, bestV = 0;
        D3     bestC{ 0, 0, 0 };
        for (int ti = 0; ti < kCoreTN; ++ti)
            for (int vi = 0; vi < kCoreVN; ++vi) {
                const double t = 0.05 * ti, v = 0.25 * vi;
                const D3 cc = Add(Add(c0, Mul(a, t * Hn)), Mul(dn, v));
                double d = a_coreDFallback;
                if (!a_pts.empty()) {
                    d = 1e30;
                    for (const auto& q : a_pts) d = (std::min)(d, Len(Sub(cc, Of(q))));
                }
                double room = 1e30;
                for (int i = 0; i < kBodies; ++i)
                    room = (std::min)(room, SegDistD(Out(cc), Of(out.centre[i]), Of(out.axis[i]), out.half[i]) - out.radius[i]);
                room -= kCoreGap;
                const double rc = (std::min)(a_coreFrac * d, room);
                if (!have || rc > bestR) { have = true; bestR = rc; bestD = d; bestRoom = room; bestT = t; bestV = v; bestC = cc; }
            }
        out.core     = Out(bestC);
        out.coreD    = static_cast<float>(bestD);
        out.coreRoom = static_cast<float>(bestRoom);
        out.coreT    = static_cast<float>(bestT);
        out.coreV    = static_cast<float>(bestV);
        out.coreR    = static_cast<float>((std::min)((std::max)(bestR, static_cast<double>(kMinR)), static_cast<double>(kCoreCap)));
        return out;
    }

    namespace {
        double AngDist(double a, double b) {
            const double d = std::fmod(std::fabs(a - b), 8.0);
            return (std::min)(d, 8.0 - d);
        }

        int RingList(const Topology& t, int a_ring, int (&a_out)[12]) {
            int n = 0;
            for (int i = 0; i < kTopoBodies && n < 12; ++i)
                if (t.ring[i] == a_ring) a_out[n++] = i;
            return n;
        }
        int NearestOf(const Topology& t, int a_ring, double a_sig) {
            int L[12];
            const int n = RingList(t, a_ring, L);
            int    best = -1;
            double bd   = 0.0;
            for (int k = 0; k < n; ++k) {
                const double d = AngDist(t.sig[L[k]], a_sig);
                if (best < 0 || d < bd) { best = L[k]; bd = d; }
            }
            return best;
        }

        struct Cyl {
            D3     c0{}, a{}, e1{}, e2{}, n{};
            double H{ 0 }, Hn{ 0 }, h[8]{}, rho[8]{}, phi[8]{}, dir{ 1 };
        };
        Cyl FrameOf(const std::array<V3, kStrands>& a_roots, const D3& N) {
            Cyl F;
            D3 c0{ 0, 0, 0 };
            for (const auto& r : a_roots) c0 = Add(c0, Of(r));
            c0   = Mul(c0, 1.0 / kStrands);
            F.c0 = c0;
            F.H  = Len(Sub(N, c0));
            F.a  = Unit(Sub(N, c0));
            double cov[3][3]{};
            for (const auto& r : a_roots) {
                const D3     d     = Sub(Of(r), c0);
                const double dd[3] = { d.x, d.y, d.z };
                for (int i = 0; i < 3; ++i)
                    for (int j = 0; j < 3; ++j) cov[i][j] += dd[i] * dd[j];
            }
            F.n = Unit(Of(MinEigVec(cov)));
            if (Dot(F.n, Sub(N, c0)) < 0) F.n = Mul(F.n, -1.0);
            F.Hn = Dot(Sub(N, c0), F.n);
            D3 r0 = Sub(Of(a_roots[0]), c0);
            r0    = Sub(r0, Mul(F.a, Dot(r0, F.a)));
            F.e1  = Unit(r0);
            F.e2  = { F.a.y * F.e1.z - F.a.z * F.e1.y, F.a.z * F.e1.x - F.a.x * F.e1.z, F.a.x * F.e1.y - F.a.y * F.e1.x };
            double prev = 0.0;
            for (int k = 0; k < kStrands; ++k) {
                const D3     v   = Sub(Of(a_roots[k]), c0);
                const double hk  = Dot(v, F.a);
                const D3     rad = Sub(v, Mul(F.a, hk));
                double       ph  = std::atan2(Dot(rad, F.e2), Dot(rad, F.e1));
                if (k) {
                    while (ph - prev > 3.141592653589793) ph -= 2.0 * 3.141592653589793;
                    while (ph - prev < -3.141592653589793) ph += 2.0 * 3.141592653589793;
                }
                F.h[k] = hk; F.rho[k] = Len(rad); F.phi[k] = ph; prev = ph;
            }
            F.dir = F.phi[1] > F.phi[0] ? 1.0 : -1.0;
            return F;
        }
        D3 RootAt(const Cyl& F, const std::array<V3, kStrands>& a_roots, double a_sig) {
            double s = std::fmod(a_sig, 8.0);
            if (s < 0.0) s += 8.0;
            const int    k  = static_cast<int>(std::floor(s));
            const double t  = s - k;
            const int    k1 = (k + 1) % 8;
            if (t == 0.0) return Of(a_roots[k]);
            const double p0 = F.phi[k], p1 = k1 ? F.phi[k1] : F.phi[0] + F.dir * 2.0 * 3.141592653589793;
            const double ph = p0 + t * (p1 - p0), rho = F.rho[k] + t * (F.rho[k1] - F.rho[k]), h = F.h[k] + t * (F.h[k1] - F.h[k]);
            return Add(Add(F.c0, Mul(F.a, h)), Add(Mul(F.e1, rho * std::cos(ph)), Mul(F.e2, rho * std::sin(ph))));
        }
    }

    Topology TopoB() {
        Topology t;
        for (int i = 0; i < kTopoBodies; ++i) { t.ring[i] = kRingNone; t.parent[i] = -1; }
        static const double sb[10] = { 0, 1, 2, 2.5, 3, 3.5, 4, 5, 6, 7 }, sm[8] = { 0, 1, 2, 3, 4, 5, 6, 7 },
                            stp[6] = { 0, 4.0 / 3, 8.0 / 3, 4, 16.0 / 3, 20.0 / 3 }, sk[4] = { 2.25, 2.75, 3.25, 3.75 };
        t.ring[0] = kRingNipple; t.sig[0] = 0.0; t.frac[0] = 1.0;
        for (int k = 0; k < 10; ++k) { t.ring[1 + k] = kRingBase; t.sig[1 + k] = sb[k]; t.frac[1 + k] = kStageF[0]; }
        for (int k = 0; k < 8; ++k) { t.ring[11 + k] = kRingMid; t.sig[11 + k] = sm[k]; t.frac[11 + k] = kStageF[1]; }
        for (int k = 0; k < 6; ++k) { t.ring[19 + k] = kRingTip; t.sig[19 + k] = stp[k]; t.frac[19 + k] = kStageF[2]; }
        for (int k = 0; k < 4; ++k) { t.ring[26 + k] = kRingSkirt; t.sig[26 + k] = sk[k]; t.frac[26 + k] = 0.08; }
        for (int i = 0; i < kTopoBodies; ++i)
            if (t.ring[i] == kRingMid || t.ring[i] == kRingTip) t.parent[i] = NearestOf(t, t.ring[i] - 1, t.sig[i]);
        return t;
    }

    int TopoNeighbours(const Topology& t, int a_b, int (&a_out)[12]) {
        int n = 0;
        if (!t.shell(a_b)) return 0;
        const int r = t.ring[a_b];
        if (r == kRingNipple) return RingList(t, kRingTip, a_out);
        int L[12];
        const int m = RingList(t, r, L);
        int       k = 0;
        for (; k < m; ++k)
            if (L[k] == a_b) break;
        if (r == kRingSkirt) {
            if (k > 0) a_out[n++] = L[k - 1];
            if (k + 1 < m) a_out[n++] = L[k + 1];
            a_out[n++] = NearestOf(t, kRingBase, t.sig[a_b]);
            return n;
        }
        a_out[n++] = L[(k + m - 1) % m];
        a_out[n++] = L[(k + 1) % m];
        if (r > kRingBase) a_out[n++] = NearestOf(t, r - 1, t.sig[a_b]);
        a_out[n++] = r < kRingTip ? NearestOf(t, r + 1, t.sig[a_b]) : 0;
        return n;
    }

    TopoFit FindSkinPointsTopo(const std::vector<V3>& a_pts, const V3& a_nipple, const std::array<V3, kStrands>& a_roots, const Topology& t, float a_rise) {
        TopoFit out;
        out.vtx.fill(-1);
        const D3  N = Of(a_nipple);
        const Cyl F = FrameOf(a_roots, N);
        out.c0 = Out(F.c0);
        out.H  = static_cast<float>(F.H);
        if (!(F.H >= 1.0)) {
            out.why = "the nipple is " + std::to_string(F.H) + " u from the base centre (< 1 u)";
            return out;
        }
        out.axis    = Out(F.a);
        out.skin[0] = a_nipple;
        std::array<D3, kTopoBodies> rays{};
        rays[0] = Mul(F.a, -1.0);
        const int order[5] = { kRingSkirt, kRingBase, kRingMid, kRingTip, kRingNone };
        for (int oi = 0; order[oi] != kRingNone; ++oi)
            for (int i = 0; i < kTopoBodies; ++i) {
                if (t.ring[i] != order[oi]) continue;
                const D3 r = RootAt(F, a_roots, t.sig[i]);
                out.root[i] = Out(r);

                D3 st = r;
                {
                    const D3     v      = Sub(r, F.c0);
                    const double hk     = Dot(v, F.a);
                    const D3     radial = Sub(v, Mul(F.a, hk));
                    const double rho    = Len(radial);
                    if (a_rise > 0.f && rho >= 0.5) {
                        const D3 uk = Mul(radial, 1.0 / rho);
                        const D3 nk = Unit(Add(Mul(F.a, rho), Mul(uk, F.H - hk)));
                        bool     have = false;
                        double   h0   = 0.0;
                        for (int step = 0; step <= kBaseSteps; ++step) {
                            const double f = kBaseStep * step;
                            const D3     q = Add(r, Mul(Sub(N, r), f));
                            double       perp = 0.0;
                            const int    b    = Project(a_pts, q, nk, perp);
                            if (b < 0) continue;
                            const double h = Dot(Sub(Of(a_pts[b]), F.c0), F.n);
                            if (!have) { have = true; h0 = h; continue; }
                            if (h >= h0 + static_cast<double>(a_rise) * (F.Hn - h0)) { st = Of(a_pts[b]); break; }
                        }
                    }
                }
                out.start[i] = Out(st);

                const D3     v      = Sub(st, F.c0);
                const double hk     = Dot(v, F.a);
                const D3     radial = Sub(v, Mul(F.a, hk));
                const double rho    = Len(radial);
                if (rho < 0.5) {
                    out.why = "body " + std::to_string(i) + "'s start lies on the nipple axis";
                    return out;
                }
                const D3 uk = Mul(radial, 1.0 / rho);
                const D3 nk = Unit(Add(Mul(F.a, rho), Mul(uk, F.H - hk)));
                const D3 q  = Add(st, Mul(Sub(N, st), t.frac[i]));
                double   perp = 0.0;
                const int b   = Project(a_pts, q, nk, perp);
                if (b < 0) {
                    out.why = "body " + std::to_string(i) + ": no skin near its ray";
                    return out;
                }
                out.skin[i] = a_pts[b];
                out.vtx[i]  = b;
                rays[i]     = nk;
            }
        for (int i = 0; i < kTopoBodies; ++i) {
            if (!t.shell(i)) continue;
            bool used = false;
            out.normal[i] = Out(InwardNormal(a_pts, Of(out.skin[i]), F.c0, Mul(rays[i], -1.0), used));
            out.pcaFallbacks += used ? 1 : 0;
        }
        out.ok = true;
        return out;
    }

    TopoShapes LayoutTopo(const TopoFit& a_f, const Topology& t, const std::vector<V3>& a_pts, float a_shellR, float a_overlap, float a_nippleScale,
                          const float a_out[5]) {
        TopoShapes out;
        const double hi = (std::min)(static_cast<double>(a_shellR), static_cast<double>(kCapR)), lo = (std::min)(static_cast<double>(kMinR), hi);
        for (int i = 0; i < kTopoBodies; ++i) {
            if (!t.shell(i)) continue;
            int       nb[12];
            const int n  = TopoNeighbours(t, i, nb);
            double    farD = 0.0;
            for (int j = 0; j < n; ++j) farD = (std::max)(farD, Len(Sub(Of(a_f.skin[i]), Of(a_f.skin[nb[j]]))));
            double r = (std::min)((std::max)(static_cast<double>(a_overlap) * farD, lo), hi);
            if (i == 0) r = (std::min)((std::max)(r * static_cast<double>(a_nippleScale), lo), hi);
            const D3 nrm = Of(a_f.normal[i]);
            D3       c   = Add(Of(a_f.skin[i]), Mul(nrm, r));
            for (int it = 0; it < kPokeIters; ++it) {
                double dmin = 1e300;
                for (const auto& p : a_pts) dmin = (std::min)(dmin, Len(Sub(Of(p), c)));
                const double poke = r - dmin;
                if (poke <= 1e-4) break;
                c = Add(c, Mul(nrm, poke));
            }
            const int    rr  = t.ring[i] == kRingBase ? 0 : t.ring[i] == kRingMid ? 1 : t.ring[i] == kRingTip ? 2 : t.ring[i] == kRingNipple ? 3 : 4;
            const double so  = a_out ? static_cast<double>(a_out[rr]) : 0.0;
            double       dmin = 1e300;
            for (const auto& p : a_pts) dmin = (std::min)(dmin, Len(Sub(Of(p), c)));
            if (so != 0.0)
                for (int it = 0; it < kPokeIters; ++it) {
                    const double err = (dmin - r) + so;
                    if (std::fabs(err) <= 1e-4) break;
                    c    = Add(c, Mul(nrm, -err));
                    dmin = 1e300;
                    for (const auto& p : a_pts) dmin = (std::min)(dmin, Len(Sub(Of(p), c)));
                }
            out.centre[i] = Out(c);
            out.radius[i] = static_cast<float>(r);
            out.gap[i]    = static_cast<float>(dmin - r);
        }
        return out;
    }

    void ClassicBlendOf(int a_ring, double a_sig, int& a_a, int& a_b, float& a_t) {
        const int st = a_ring == 1 ? 1 : a_ring == 2 ? 2 : 0;
        if (a_ring == 3) { a_a = a_b = 0; a_t = 0.f; return; }
        double s = std::fmod(a_sig, 8.0);
        if (s < 0.0) s += 8.0;
        const int k0 = static_cast<int>(std::floor(s)) % kStrands;
        a_t          = static_cast<float>(s - std::floor(s));
        a_a          = BodyIndex(k0, st);
        a_b          = BodyIndex((k0 + 1) % kStrands, st);
    }
    void BlendBone(const float a_Pa[12], const float a_Pb[12], const V3& a_ca, const V3& a_cb, const float a_rest[3], float a_t, float a_out[12]) {
        float pa[3], pb[3];
        for (int i = 0; i < 3; ++i) {
            const float da[3] = { a_rest[0] - a_ca[0], a_rest[1] - a_ca[1], a_rest[2] - a_ca[2] };
            const float db[3] = { a_rest[0] - a_cb[0], a_rest[1] - a_cb[1], a_rest[2] - a_cb[2] };
            pa[i] = a_Pa[9 + i] + (a_Pa[3 * i] * da[0] + a_Pa[3 * i + 1] * da[1] + a_Pa[3 * i + 2] * da[2]);
            pb[i] = a_Pb[9 + i] + (a_Pb[3 * i] * db[0] + a_Pb[3 * i + 1] * db[1] + a_Pb[3 * i + 2] * db[2]);
        }
        const float* R = a_t < 0.5f ? a_Pa : a_Pb;
        for (int i = 0; i < 9; ++i) a_out[i] = R[i];
        for (int i = 0; i < 3; ++i) a_out[9 + i] = (1.f - a_t) * pa[i] + a_t * pb[i];
    }

    int TopoRing(const Topology& t, int a_ring, int (&a_out)[12]) { return RingList(t, a_ring, a_out); }
    int TopoNearest(const Topology& t, int a_ring, double a_sig) { return NearestOf(t, a_ring, a_sig); }
    int TopoStage(const Topology& t, int a_b) {
        if (!t.shell(a_b)) return -1;
        const int r = t.ring[a_b];
        return r == kRingMid ? 1 : (r == kRingTip || r == kRingNipple) ? 2 : 0;
    }
    int TopoClassicTwin(const Topology& t, int a_b) {
        if (!t.shell(a_b) || t.ring[a_b] == kRingNipple) return 0;
        double s = std::fmod(t.sig[a_b], 8.0);
        if (s < 0.0) s += 8.0;
        int k = static_cast<int>(std::floor(s));
        if (s - k > 0.5) ++k;
        return BodyIndex(k % kStrands, TopoStage(t, a_b));
    }
    void TopoArcWeights(const Topology& t, float a_out[kTopoBodies]) {
        for (int i = 0; i < kTopoBodies; ++i) a_out[i] = 0.f;
        const int rings[3] = { kRingBase, kRingMid, kRingTip };
        for (int ri = 0; ri < 3; ++ri) {
            int       L[12];
            const int m = RingList(t, rings[ri], L);
            if (m < 2) continue;
            for (int k = 0; k < m; ++k) {
                double prev = t.sig[L[k]] - t.sig[L[(k + m - 1) % m]], next = t.sig[L[(k + 1) % m]] - t.sig[L[k]];
                if (prev <= 0.0) prev += 8.0;
                if (next <= 0.0) next += 8.0;
                a_out[L[k]] = static_cast<float>(0.5 * (prev + next) / 8.0);
            }
        }
    }
    float TopoDepthAt(const Topology& t, int a_b, const float a_dial[3][8]) {
        if (!t.shell(a_b) || t.ring[a_b] == kRingNipple) return 0.f;
        const int st = TopoStage(t, a_b);
        double    s  = std::fmod(t.sig[a_b], 8.0);
        if (s < 0.0) s += 8.0;
        const int    k  = static_cast<int>(std::floor(s)) % kStrands;
        const double tt = s - std::floor(s);
        if (tt == 0.0) return a_dial[st][k];
        return static_cast<float>((1.0 - tt) * a_dial[st][k] + tt * a_dial[st][(k + 1) % kStrands]);
    }
    int TopoRingRods(const Topology& t, int a_ringsOn, int a_a[32], int a_b[32]) {
        int       n  = 0;
        const int on = a_ringsOn < 0 ? 0 : (a_ringsOn > 3 ? 3 : a_ringsOn);
        const int rings[3] = { kRingBase, kRingMid, kRingTip };
        for (int st = 3 - on; st < 3; ++st) {
            int       L[12];
            const int m = RingList(t, rings[st], L);
            for (int k = 0; k < m && n < 32; ++k) { a_a[n] = L[k]; a_b[n] = L[(k + 1) % m]; ++n; }
        }
        if (on >= 3) {
            int       K[12];
            const int m = RingList(t, kRingSkirt, K);
            for (int k = 0; k + 1 < m && n < 32; ++k) { a_a[n] = K[k]; a_b[n] = K[k + 1]; ++n; }
            for (int k = 0; k < m && n < 32; ++k) { a_a[n] = K[k]; a_b[n] = NearestOf(t, kRingBase, t.sig[K[k]]); ++n; }
        }
        return n;
    }
    void TopoMasses(const Topology& t, const float a_up[kTopoBodies], float a_mass, float a_out[kTopoBodies]) {
        for (int i = 0; i < kTopoBodies; ++i) a_out[i] = 0.f;
        static constexpr float kShare[3] = { 0.40f, 0.35f, 0.225f };
        for (int st = 0; st < 3; ++st) {
            float fs = 0.f;
            for (int i = 0; i < kTopoBodies; ++i)
                if (t.shell(i) && t.ring[i] != kRingNipple && TopoStage(t, i) == st) fs += 1.f - 0.2f * a_up[i];
            if (!(fs > 0.f)) continue;
            for (int i = 0; i < kTopoBodies; ++i)
                if (t.shell(i) && t.ring[i] != kRingNipple && TopoStage(t, i) == st) a_out[i] = a_mass * kShare[st] * (1.f - 0.2f * a_up[i]) / fs;
        }
        if (t.shell(0)) a_out[0] = 0.025f * a_mass;
    }
    void TopoBlendOf(const Topology& t, int a_stage, double a_sig, int& a_a, int& a_b, float& a_tt) {
        const int ring = a_stage == 1 ? kRingMid : a_stage == 2 ? kRingTip : kRingBase;
        int       L[12];
        const int m = RingList(t, ring, L);
        a_a = a_b = 0;
        a_tt = 0.f;
        if (m < 1) return;
        double s = std::fmod(a_sig, 8.0);
        if (s < 0.0) s += 8.0;
        int k = m - 1;
        for (int q = 0; q < m; ++q)
            if (t.sig[L[q]] <= s) k = q;
        const int    k1  = (k + 1) % m;
        double       gap = t.sig[L[k1]] - t.sig[L[k]], off = s - t.sig[L[k]];
        if (gap <= 0.0) gap += 8.0;
        if (off < 0.0) off += 8.0;
        a_a  = L[k];
        a_b  = L[k1];
        a_tt = off == 0.0 ? 0.f : static_cast<float>(off / gap);
    }

}
