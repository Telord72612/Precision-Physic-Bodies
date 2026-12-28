// WcEpFit.h - rules and helpers without a Havok body of their own
#pragma once

#include "BodyDiskCore.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <memory>
#include <vector>

namespace WcEpFit
{

    struct Pool;
    struct Skin {
        std::vector<float>                   x, y, z;
        std::uint32_t                        sig{ 0 };
        mutable std::shared_ptr<const Pool>  pool;
    };
    inline void BuildSkin(const BodyDiskCore::VertexSet& a_vs, Skin& out)
    {
        out = Skin{};
        std::vector<std::uint8_t> arm(static_cast<std::size_t>(a_vs.maxG) + 1, 0);
        for (int g = 0; g <= a_vs.maxG && static_cast<std::size_t>(g) < a_vs.boneName.size(); ++g)
            arm[static_cast<std::size_t>(g)] = BodyDiskCore::RingArmBone(a_vs.boneName[static_cast<std::size_t>(g)].c_str()) ? 1 : 0;
        std::uint32_t sig = 2166136261u;
        const auto    fnv = [&sig](float f) {
            std::uint32_t u;
            std::memcpy(&u, &f, 4);
            for (int k = 0; k < 4; ++k) { sig ^= (u >> (8 * k)) & 0xFFu; sig *= 16777619u; }
        };
        out.x.reserve(static_cast<std::size_t>(a_vs.n));
        out.y.reserve(static_cast<std::size_t>(a_vs.n));
        out.z.reserve(static_cast<std::size_t>(a_vs.n));
        for (int i = 0; i < a_vs.n; ++i) {
            const BodyDiskCore::Vtx& v = a_vs.v[static_cast<std::size_t>(i)];
            int dom = 0;
            for (int k = 1; k < 4; ++k) if (v.w[k] > v.w[dom]) dom = k;
            const int g = v.g[dom];
            if (g >= 0 && g <= a_vs.maxG && arm[static_cast<std::size_t>(g)]) continue;
            if (!std::isfinite(v.x) || !std::isfinite(v.y) || !std::isfinite(v.z)) continue;
            out.x.push_back(v.x); out.y.push_back(v.y); out.z.push_back(v.z);
            fnv(v.x); fnv(v.y); fnv(v.z);
        }
        out.sig = sig;
    }
    inline bool SkinSame(const Skin& a, const Skin& b) { return a.sig == b.sig && a.x == b.x && a.y == b.y && a.z == b.z; }

    struct Cap { float a[3]{}, b[3]{}, r{ 0.f }; };
    inline double SegD(const double p[3], const float a[3], const float b[3])
    {
        const double ab[3] = { (double)b[0] - a[0], (double)b[1] - a[1], (double)b[2] - a[2] };
        const double l2 = ab[0] * ab[0] + ab[1] * ab[1] + ab[2] * ab[2];
        double t = l2 > 1e-12 ? ((p[0] - a[0]) * ab[0] + (p[1] - a[1]) * ab[1] + (p[2] - a[2]) * ab[2]) / l2 : 0.0;
        t = t < 0 ? 0 : (t > 1 ? 1 : t);
        const double d[3] = { p[0] - a[0] - t * ab[0], p[1] - a[1] - t * ab[1], p[2] - a[2] - t * ab[2] };
        return std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    }

    constexpr double kZ0 = 40.03891, kSlab = 0.5, kSampleU = 0.5, kWin = 0.75;
    constexpr int    kNSlab = 121;
    struct Pool {
        std::vector<double> x, y, z, nx, ny;
        std::vector<double> ex, ey, eoff;
        int                 eFirst[kNSlab]{}, eCount[kNSlab]{};
        int                 nAll{ 0 }, nBridge{ 0 };
    };

    inline double DepthIn(const Pool& P, const double c[3])
    {
        const int k = (int)std::lround((c[2] - kZ0) / kSlab);
        if (k < 0 || k >= kNSlab || P.eCount[k] <= 0) return std::nan("");
        double m = -1e30;
        for (int e = P.eFirst[k]; e < P.eFirst[k] + P.eCount[k]; ++e) m = (std::max)(m, P.ex[(size_t)e] * c[0] + P.ey[(size_t)e] * c[1] - P.eoff[(size_t)e]);
        return -m;
    }

    inline void BuildTrunk(const Skin& s, Pool& P, bool a_hashed = true)
    {
        P = Pool{};
        constexpr double z0 = kZ0, sl = kSlab, su = kSampleU, win = kWin;
        const int        ns = kNSlab;
        struct P2 { double x, y; };
        std::vector<std::vector<P2>> slab(ns);
        const int reach = (int)std::ceil(win / sl) + 1;
        const std::size_t nv = s.x.size();
        for (std::size_t i = 0; i < nv; ++i) {
            const double vz = s.z[i];
            const int kc = (int)std::floor((vz - z0) / sl + 0.5);
            for (int k = kc - reach; k <= kc + reach; ++k) {
                if (k < 0 || k >= ns) continue;
                if (std::fabs(vz - (z0 + sl * k)) <= win) slab[(size_t)k].push_back({ (double)s.x[i], (double)s.y[i] });
            }
        }
        auto key = [](int ix, int iy, int iz) { return ((long long)(ix + 512) << 40) ^ ((long long)(iy + 512) << 20) ^ (long long)(iz + 512); };
        std::vector<std::pair<long long, int>> grid;
        grid.reserve(nv);
        for (std::size_t i = 0; i < nv; ++i)
            grid.push_back({ key((int)std::floor((double)s.x[i]), (int)std::floor((double)s.y[i]), (int)std::floor((double)s.z[i])), (int)i });
        std::sort(grid.begin(), grid.end());

        int gx0 = 0, gy0 = 0, gz0 = 0, gnx = 0, gny = 0, gnz = 0;
        std::vector<int> cellFirst;
        if (a_hashed && nv > 0) {
            int mn[3] = { 1 << 30, 1 << 30, 1 << 30 }, mx[3] = { -(1 << 30), -(1 << 30), -(1 << 30) };
            for (std::size_t i = 0; i < nv; ++i) {
                const int c[3] = { (int)std::floor((double)s.x[i]), (int)std::floor((double)s.y[i]), (int)std::floor((double)s.z[i]) };
                for (int q = 0; q < 3; ++q) { mn[q] = (std::min)(mn[q], c[q]); mx[q] = (std::max)(mx[q], c[q]); }
            }
            gx0 = mn[0]; gy0 = mn[1]; gz0 = mn[2]; gnx = mx[0] - mn[0] + 1; gny = mx[1] - mn[1] + 1; gnz = mx[2] - mn[2] + 1;
            const long long cells = (long long)gnx * gny * gnz;
            if (cells > 0 && cells <= 8000000) {
                std::vector<int> cnt((std::size_t)cells, 0);
                std::vector<int> ci(nv);
                for (std::size_t i = 0; i < nv; ++i) {
                    const int c = (((int)std::floor((double)s.z[i]) - gz0) * gny + ((int)std::floor((double)s.y[i]) - gy0)) * gnx + ((int)std::floor((double)s.x[i]) - gx0);
                    ci[i] = c; ++cnt[(std::size_t)c];
                }
                cellFirst.assign((std::size_t)cells + 1, 0);
                for (long long c = 0; c < cells; ++c) cellFirst[(std::size_t)c + 1] = cellFirst[(std::size_t)c] + cnt[(std::size_t)c];
                std::vector<int> fill(cellFirst.begin(), cellFirst.end() - 1);
                std::vector<int> order(nv);
                for (std::size_t i = 0; i < nv; ++i) order[(std::size_t)fill[(std::size_t)ci[i]]++] = (int)i;
                grid.clear();
                for (std::size_t i = 0; i < nv; ++i) grid.push_back({ 0, order[i] });
            }
        }
        auto nearSkin = [&](double x, double y, double z) {
            const int ix = (int)std::floor(x), iy = (int)std::floor(y), iz = (int)std::floor(z);

            static constexpr int kOff[27][3] = { { 0, 0, 0 }, { -1, 0, 0 }, { 1, 0, 0 }, { 0, -1, 0 }, { 0, 1, 0 }, { 0, 0, -1 }, { 0, 0, 1 }, { -1, -1, 0 }, { -1, 1, 0 },
                                                 { 1, -1, 0 }, { 1, 1, 0 }, { -1, 0, -1 }, { -1, 0, 1 }, { 1, 0, -1 }, { 1, 0, 1 }, { 0, -1, -1 }, { 0, -1, 1 }, { 0, 1, -1 },
                                                 { 0, 1, 1 }, { -1, -1, -1 }, { -1, -1, 1 }, { -1, 1, -1 }, { -1, 1, 1 }, { 1, -1, -1 }, { 1, -1, 1 }, { 1, 1, -1 }, { 1, 1, 1 } };
            for (const auto& off : kOff) {
                const int dx = off[0], dy = off[1], dz = off[2];
                const long long k = key(ix + dx, iy + dy, iz + dz);
                std::size_t f = 0, e = 0;
                if (!cellFirst.empty()) {
                    const int cx = ix + dx - gx0, cy = iy + dy - gy0, cz = iz + dz - gz0;
                    if (cx < 0 || cy < 0 || cz < 0 || cx >= gnx || cy >= gny || cz >= gnz) continue;
                    const std::size_t c = (std::size_t)(((long long)cz * gny + cy) * gnx + cx);
                    f = (std::size_t)cellFirst[c]; e = (std::size_t)cellFirst[c + 1];
                } else {
                    auto it = std::lower_bound(grid.begin(), grid.end(), std::make_pair(k, -1));
                    f = (std::size_t)(it - grid.begin()); e = f;
                    while (e < grid.size() && grid[e].first == k) ++e;
                }
                for (std::size_t q = f; q < e; ++q) {
                    const std::size_t vi = (std::size_t)grid[q].second;
                    const double vx = s.x[vi], vy = s.y[vi], vz = s.z[vi];
                    if (std::fabs(vz - z) <= win && (vx - x) * (vx - x) + (vy - y) * (vy - y) <= 1.0) return true;
                }
            }
            return false;
        };
        auto cross = [](const P2& o, const P2& a, const P2& b) { return (a.x - o.x) * (b.y - o.y) - (a.y - o.y) * (b.x - o.x); };
        std::vector<P2> H;
        for (int k = 0; k < ns; ++k) {
            auto& Pp = slab[(size_t)k];
            if (Pp.size() < 8) continue;
            std::sort(Pp.begin(), Pp.end(), [](const P2& p, const P2& q) { return p.x < q.x || (p.x == q.x && p.y < q.y); });
            Pp.erase(std::unique(Pp.begin(), Pp.end(), [](const P2& p, const P2& q) { return p.x == q.x && p.y == q.y; }), Pp.end());
            if (Pp.size() < 3) continue;
            H.assign(2 * Pp.size(), P2{ 0, 0 });
            size_t m = 0;
            for (size_t i = 0; i < Pp.size(); ++i) { while (m >= 2 && cross(H[m - 2], H[m - 1], Pp[i]) <= 0.0) --m; H[m++] = Pp[i]; }
            for (size_t i = Pp.size() - 1, t = m + 1; i-- > 0;) { while (m >= t && cross(H[m - 2], H[m - 1], Pp[i]) <= 0.0) --m; H[m++] = Pp[i]; }
            H.resize(m - 1);
            if (H.size() < 3) continue;
            const double zc = z0 + sl * k;
            P.eFirst[k] = (int)P.ex.size();
            for (size_t i = 0; i < H.size(); ++i) {
                const P2& a = H[i]; const P2& b = H[(i + 1) % H.size()];
                const double Ex = b.x - a.x, Ey = b.y - a.y, L = std::sqrt(Ex * Ex + Ey * Ey);
                if (!(L > 1e-9)) continue;
                const double Nx = Ey / L, Ny = -Ex / L;
                P.ex.push_back(Nx); P.ey.push_back(Ny); P.eoff.push_back(Nx * a.x + Ny * a.y);
                const int n = (std::max)(1, (int)std::ceil(L / su));
                for (int j = 0; j < n; ++j) {
                    const double t = (double)j / n, px = a.x + t * Ex, py = a.y + t * Ey;
                    ++P.nAll;
                    if (!nearSkin(px, py, zc)) { ++P.nBridge; continue; }
                    P.x.push_back(px); P.y.push_back(py); P.z.push_back(zc); P.nx.push_back(Nx); P.ny.push_back(Ny);
                }
            }
            P.eCount[k] = (int)P.ex.size() - P.eFirst[k];
        }
    }

    inline void MirrorPool(const Pool& Pf, Pool& S)
    {
        S = Pool{};
        for (size_t i = 0; i < Pf.x.size(); ++i) {
            const bool r = Pf.x[i] >= 0;
            S.x.push_back(r ? Pf.x[i] : -Pf.x[i]); S.y.push_back(Pf.y[i]); S.z.push_back(Pf.z[i]); S.nx.push_back(r ? Pf.nx[i] : -Pf.nx[i]); S.ny.push_back(Pf.ny[i]);
        }
        S.ex = Pf.ex; S.ey = Pf.ey; S.eoff = Pf.eoff; std::memcpy(S.eFirst, Pf.eFirst, sizeof S.eFirst); std::memcpy(S.eCount, Pf.eCount, sizeof S.eCount);
        S.nAll = Pf.nAll; S.nBridge = Pf.nBridge;
    }

    struct St { int n{ 0 }; double avg{ 0 }, p10{ 0 }, p90{ 0 }, mx{ 0 }, inBand{ 0 }, cov{ 0 }, poke{ 0 }; };
    inline St Stats(std::vector<double>& s)
    {
        St o; o.n = (int)s.size();
        if (s.empty()) return o;
        std::sort(s.begin(), s.end());
        double sum = 0; int ib = 0, cv = 0;
        for (double v : s) { sum += v; if (v >= 0 && v <= 0.5) ++ib; if (v >= 0) ++cv; }
        o.avg = sum / s.size(); o.p10 = s[(size_t)(0.10 * (s.size() - 1))]; o.p90 = s[(size_t)(0.90 * (s.size() - 1))]; o.mx = s.back();
        o.inBand = 100.0 * ib / s.size(); o.cov = 100.0 * cv / s.size(); o.poke = s.front() < 0 ? -s.front() : 0;
        return o;
    }

    constexpr double kReachU = 6.0;
    struct ZRange { double lo, hi; };
    inline void Ranges(const std::vector<Cap>& C, std::vector<ZRange>& R)
    {
        R.resize(C.size());
        for (size_t k = 0; k < C.size(); ++k) {
            const double zl = (std::min)(C[k].a[2], C[k].b[2]), zh = (std::max)(C[k].a[2], C[k].b[2]), m = (double)C[k].r + kReachU;
            R[k] = { zl - m, zh + m };
        }
    }

    inline void OwnFit(const Pool& P, const std::vector<Cap>& C, double zlo, double zhi, std::vector<int>& own, bool a_all)
    {
        own.assign(P.x.size(), -1);
        std::vector<ZRange> R;
        if (!a_all) Ranges(C, R);
        for (size_t i = 0; i < P.x.size(); ++i) {
            if (P.z[i] < zlo || P.z[i] > zhi) continue;
            const double p[3] = { P.x[i], P.y[i], P.z[i] };
            double best = 1e30;
            if (!a_all) {
                for (size_t k = 0; k < C.size(); ++k) {
                    if (p[2] < R[k].lo || p[2] > R[k].hi) continue;
                    const double v = SegD(p, C[k].a, C[k].b) - C[k].r;
                    if (v < best) { best = v; own[i] = (int)k; }
                }
                if (best <= kReachU) continue;
                best = 1e30; own[i] = -1;
            }
            for (size_t k = 0; k < C.size(); ++k) {
                const double v = SegD(p, C[k].a, C[k].b) - C[k].r;
                if (v < best) { best = v; own[i] = (int)k; }
            }
        }
    }

    inline void OwnMeasure(const Pool& P, const std::vector<Cap>& C, double zlo, double zhi, std::vector<int>& own, std::vector<double>& smax, bool a_all)
    {
        own.assign(P.x.size(), -1); smax.assign(P.x.size(), -1e9);
        std::vector<ZRange> R;
        if (!a_all) Ranges(C, R);
        for (size_t i = 0; i < P.x.size(); ++i) {
            if (P.z[i] < zlo || P.z[i] > zhi) continue;
            const double p[3] = { P.x[i], P.y[i], P.z[i] };
            if (!a_all) {
                for (size_t k = 0; k < C.size(); ++k) {
                    if (p[2] < R[k].lo || p[2] > R[k].hi) continue;
                    const double s = C[k].r - SegD(p, C[k].a, C[k].b);
                    if (s > smax[i]) { smax[i] = s; own[i] = (int)k; }
                }
                if (smax[i] >= -kReachU) continue;
                smax[i] = -1e9; own[i] = -1;
            }
            for (size_t k = 0; k < C.size(); ++k) {
                const double s = C[k].r - SegD(p, C[k].a, C[k].b);
                if (s > smax[i]) { smax[i] = s; own[i] = (int)k; }
            }
        }
    }

    enum Kind { kNone = -1, kSide = 0, kCentreV = 1, kCentreBar = 2, kButt = 3 };
    struct Opt {
        double wW{ 1.0 }, wG{ 1.0 }, wA{ 1.0 }, wZ{ 1.0 };
        double avgT{ 0.25 }, topT{ 0.5 };
        double inset{ 0.0 };
        int    centreZ{ 1 };
        int    passes{ 2 };
        int    searchPts{ 256 };
        bool   ownAll{ false };
        bool   hashed{ true };
        bool   twinMirrorStart{ true };
        int    ringGuard{ 1 };

        double zlo{ 50.0 }, zhi{ 92.0 };
    };
    struct OneOut { Cap c; int nT{ 0 }, nW{ 0 }, evals{ 0 }; double cost{ 0 }; };

    inline double SolveR(const std::vector<double>& dT, const std::vector<double>& dW, const std::vector<double>& dG, const Opt& o, double& J,
                         const std::vector<double>* a_dK = nullptr, const std::vector<double>* a_kK = nullptr)
    {
        const double nT = (double)dT.size(), nW = dW.empty() ? 1.0 : (double)dW.size();
        double mT = 0; for (double d : dT) mT += d; mT /= nT;
        const double aT = o.avgT - o.inset, tT = o.topT - o.inset;
        double r = mT + aT;
        for (int it = 0; it < 30; ++it) {
            double g = 0, h = 0;
            g += (r - mT - aT); h += 1.0;
            int na = 0; double gw = 0;
            for (double d : dW) if (r - d - tT > 0) { gw += (r - d - tT); ++na; }
            g += o.wW * gw / nW; h += o.wW * na / nW;
            {
                double gg = 0; int ng = 0;
                for (double d : dG) if (r - d - tT > 0) { gg += (r - d - tT); ++ng; }
                if (!dG.empty()) { g += o.wG * gg / dG.size(); h += o.wG * ng / (double)dG.size(); }
            }
            if (a_dK && !a_dK->empty()) {
                double gg = 0, hh = 0;
                for (size_t q = 0; q < a_dK->size(); ++q) { const double k = (*a_kK)[q], e = k * r - (*a_dK)[q] - tT; if (e > 0) { gg += k * e; hh += k * k; } }
                g += o.wG * gg / a_dK->size(); h += o.wG * hh / (double)a_dK->size();
            }
            if (h < 1e-9) h = 1e-9;
            const double dr = -g / h;
            r += dr;
            if (std::fabs(dr) < 1e-7) break;
        }
        J = 0;
        for (double d : dT) { const double s = r - d; J += (s - aT) * (s - aT); }
        J /= nT;
        double jw = 0; for (double d : dW) { const double e = r - d - tT; if (e > 0) jw += e * e; }
        J += o.wW * jw / nW;
        double jg = 0; for (double d : dG) { const double e = r - d - tT; if (e > 0) jg += e * e; }
        if (!dG.empty()) J += o.wG * jg / dG.size();
        if (a_dK && !a_dK->empty()) {
            double jk = 0;
            for (size_t q = 0; q < a_dK->size(); ++q) { const double e = (*a_kK)[q] * r - (*a_dK)[q] - tT; if (e > 0) jk += e * e; }
            J += o.wG * jk / a_dK->size();
        }
        return r;
    }

    inline OneOut FitOne(const Pool& P, const std::vector<int>& own, int self, const Cap& start, int kind, const Opt& o, int sideSign)
    {
        OneOut out; out.c = start;
        std::vector<double> T, W;
        for (size_t i = 0; i < P.x.size(); ++i) {
            const double p[3] = { P.x[i], P.y[i], P.z[i] };
            if (own[i] == self) { T.insert(T.end(), { p[0], p[1], p[2] }); continue; }
            if (SegD(p, start.a, start.b) < 2.0 * start.r) W.insert(W.end(), { p[0], p[1], p[2] });
        }
        auto sub = [](const std::vector<double>& S, std::vector<double>& D, size_t kmax) {
            const size_t n = S.size() / 3, step = (std::max)((size_t)1, (n + kmax - 1) / kmax);
            D.clear(); for (size_t i = 0; i < n; i += step) D.insert(D.end(), { S[3 * i], S[3 * i + 1], S[3 * i + 2] });
        };
        const size_t kmax = (size_t)(std::max)(16, o.searchPts);
        std::vector<double> Ts, Ws; sub(T, Ts, kmax); sub(W, Ws, kmax);
        out.nT = (int)T.size() / 3; out.nW = (int)W.size() / 3;
        if (out.nT < 50) return out;
        const double ax[3] = { (double)start.a[0] - start.b[0], (double)start.a[1] - start.b[1], (double)start.a[2] - start.b[2] };
        double L = std::sqrt(ax[0] * ax[0] + ax[1] * ax[1] + ax[2] * ax[2]); double u[3] = { 0, 0, 1 };
        if (L > 1e-6) for (int k = 0; k < 3; ++k) u[k] = ax[k] / L;
        double e1[3] = { -u[1], u[0], 0 }; { double l = std::sqrt(e1[0] * e1[0] + e1[1] * e1[1]); if (l < 1e-6) { e1[0] = 1; e1[1] = 0; l = 1; } e1[0] /= l; e1[1] /= l; }
        const double e2[3] = { u[1] * e1[2] - u[2] * e1[1], u[2] * e1[0] - u[0] * e1[2], u[0] * e1[1] - u[1] * e1[0] };

        int nd = 0;
        switch (kind) { case kSide: nd = 4; break; case kCentreV: nd = o.centreZ ? 4 : 2; break; case kCentreBar: nd = 3; break; default: nd = 5; }
        auto geo = [&](const double* x, Cap& c) {
            c = start;
            if (kind == kSide) { for (int k = 0; k < 3; ++k) { c.a[k] += (float)(x[0] * e1[k] + x[1] * e2[k] + x[4] * u[k]); c.b[k] += (float)(x[2] * e1[k] + x[3] * e2[k] + x[5] * u[k]); } }
            else if (kind == kCentreV) { c.a[1] += (float)x[0]; c.b[1] += (float)x[1]; c.a[0] = 0.f; c.b[0] = 0.f; if (o.centreZ) { c.a[2] += (float)x[2]; c.b[2] += (float)x[3]; } }
            else if (kind == kCentreBar) { for (int k = 0; k < 3; ++k) c.a[k] += (float)x[k]; c.b[0] = -c.a[0]; c.b[1] = c.a[1]; c.b[2] = c.a[2]; }
            else { for (int k = 0; k < 3; ++k) { c.b[k] += (float)x[k]; c.a[k] += (float)(x[3] * e1[k] + x[4] * e2[k]); } }
        };
        std::vector<double> dT(Ts.size() / 3), dW(Ws.size() / 3), dG, dK, kK;
        const bool ring = o.ringGuard == 1 || (o.ringGuard == 2 && kind == kCentreBar);
        auto cost = [&](const double* x, double& r) {
            Cap c; geo(x, c); ++out.evals;
            if (sideSign != 0 && (c.a[0] * sideSign < 0.f || c.b[0] * sideSign < 0.f)) return 1e300;
            for (size_t i = 0; i < dT.size(); ++i) dT[i] = SegD(&Ts[3 * i], c.a, c.b);
            for (size_t i = 0; i < dW.size(); ++i) dW[i] = SegD(&Ws[3 * i], c.a, c.b);
            dG.clear();
            for (int q = 0; q <= 8; ++q) {
                const double t = q / 8.0, c3[3] = { c.a[0] + t * (c.b[0] - c.a[0]), c.a[1] + t * (c.b[1] - c.a[1]), c.a[2] + t * (c.b[2] - c.a[2]) };
                const double dep = DepthIn(P, c3);
                if (std::isfinite(dep)) dG.push_back(dep);
            }
            if (ring) {
                dK.clear(); kK.clear();
                static constexpr double kF[4] = { -0.85, -0.5, 0.5, 0.85 };
                for (int q = 0; q <= 8; ++q) {
                    const double t = q / 8.0, c3[3] = { c.a[0] + t * (c.b[0] - c.a[0]), c.a[1] + t * (c.b[1] - c.a[1]), c.a[2] + t * (c.b[2] - c.a[2]) };
                    for (double f : kF) {
                        const double c4[3] = { c3[0], c3[1], c3[2] + f * start.r };
                        const double dep = DepthIn(P, c4);
                        if (std::isfinite(dep)) { dK.push_back(dep); kK.push_back(std::sqrt(1.0 - f * f)); }
                    }
                }
            }
            double J; r = SolveR(dT, dW, dG, o, J, ring ? &dK : nullptr, ring ? &kK : nullptr);
            if (kind == kButt) J += o.wA * (x[3] * x[3] + x[4] * x[4]) / ((double)start.r * start.r);
            if (kind == kCentreV && o.centreZ) J += o.wZ * (x[2] * x[2] + x[3] * x[3]) / ((double)start.r * start.r);
            return (r > 0.3 && std::isfinite(J)) ? J : 1e300;
        };
        double x[6] = { 0, 0, 0, 0, 0, 0 }, r = start.r;
        double cc = cost(x, r);
        double step = 0.25 * start.r;
        for (int round = 0; round < 6; ++round) {
            for (int d = 0; d < nd; ++d)
                for (int sg = 1; sg >= -1; sg -= 2)
                    for (int k = 0; k < 16; ++k) {
                        double x2[6]; std::memcpy(x2, x, sizeof x); x2[d] += sg * step;
                        double r2; const double c2 = cost(x2, r2);
                        if (c2 < cc - 1e-12) { std::memcpy(x, x2, sizeof x); cc = c2; r = r2; } else break;
                    }
            step *= 0.5;
        }
        geo(x, out.c); cost(x, r); out.c.r = (float)r; out.cost = cc;
        return out;
    }
    inline Cap Mirror(const Cap& c) { Cap m = c; m.a[0] = -c.a[0]; m.b[0] = -c.b[0]; return m; }

    struct Row {
        Cap   c;
        int   kind{ kNone };
        int   twin{ -1 };
        float inset{ 0.f };
    };
    struct RowOut {
        bool   fitted{ false };
        Cap    c;
        int    nT{ 0 }, nW{ 0 }, evals{ 0 };
        double moveA{ 0 }, moveB{ 0 };
        St     own;
        double lr{ 0 };
    };
    struct Result {
        std::vector<RowOut> rows;
        bool   ok{ false };
        int    nFit{ 0 }, evals{ 0 }, skin{ 0 }, samples{ 0 }, bridges{ 0 };
        double usPool{ 0 }, usFit{ 0 }, usMeasure{ 0 };
        bool   poolCached{ false };
        St     cloth;
        double lrMax{ 0 };
        const char* why{ "not run" };
    };
    inline double Dist3(const float* p, const float* q) { return std::sqrt(((double)p[0] - q[0]) * ((double)p[0] - q[0]) + ((double)p[1] - q[1]) * ((double)p[1] - q[1]) + ((double)p[2] - q[2]) * ((double)p[2] - q[2])); }
    inline double LrOf(const Cap& R, const Cap& Lc)
    {
        return (std::max)({ std::fabs((double)R.a[0] + Lc.a[0]), std::fabs((double)R.a[1] - Lc.a[1]), std::fabs((double)R.a[2] - Lc.a[2]), std::fabs((double)R.b[0] + Lc.b[0]),
                            std::fabs((double)R.b[1] - Lc.b[1]), std::fabs((double)R.b[2] - Lc.b[2]), std::fabs((double)R.r - Lc.r) });
    }

    inline bool Run(const Skin& a_skin, const std::vector<Row>& a_set, const Opt& a_o, Result& o, bool a_measure = true)
    {
        using clk = std::chrono::steady_clock;
        o = Result{};
        o.rows.resize(a_set.size());
        for (size_t k = 0; k < a_set.size(); ++k) o.rows[k].c = a_set[k].c;
        o.skin = (int)a_skin.x.size();
        if (a_skin.x.size() < 500) { o.why = "her skin has too few vertices"; return false; }
        auto t0 = clk::now();
        std::shared_ptr<const Pool> pool = a_skin.pool;
        o.poolCached = (bool)pool;
        if (!pool) {
            auto p = std::make_shared<Pool>();
            BuildTrunk(a_skin, *p, a_o.hashed);
            pool = p;
            a_skin.pool = pool;
        }
        const Pool& P = *pool;
        o.samples = (int)P.x.size(); o.bridges = P.nBridge;
        Pool S; MirrorPool(P, S);
        o.usPool = std::chrono::duration<double, std::micro>(clk::now() - t0).count();
        if (P.x.size() < 200) { o.why = "her trunk outline has too few skin samples"; return false; }
        auto t1 = clk::now();
        std::vector<Cap> CN(a_set.size());
        for (size_t k = 0; k < a_set.size(); ++k) CN[k] = a_set[k].c;

        for (size_t k = 0; k < a_set.size() && a_o.twinMirrorStart; ++k)
            if (a_set[k].kind != kNone && a_set[k].twin >= 0 && (size_t)a_set[k].twin < CN.size()) CN[(size_t)a_set[k].twin] = Mirror(CN[k]);
        for (int pass = 0; pass < a_o.passes; ++pass) {
            std::vector<int> own; OwnFit(S, CN, a_o.zlo, a_o.zhi, own, a_o.ownAll);
            std::vector<Cap> next = CN;
            for (size_t k = 0; k < a_set.size(); ++k) {
                const Row& rw = a_set[k];
                if (rw.kind == kNone) continue;
                Opt oo = a_o; oo.inset = rw.inset;
                const OneOut e = FitOne(S, own, (int)k, CN[k], rw.kind, oo, rw.twin >= 0 ? 1 : 0);
                o.evals += e.evals;
                o.rows[k].nT = e.nT; o.rows[k].nW = e.nW; o.rows[k].evals += e.evals;
                if (e.nT < 50) continue;
                next[k] = e.c;
                if (rw.twin >= 0 && (size_t)rw.twin < next.size()) next[(size_t)rw.twin] = Mirror(e.c);
            }
            CN = next;
        }
        o.usFit = std::chrono::duration<double, std::micro>(clk::now() - t1).count();
        bool fin = true;
        for (size_t k = 0; k < a_set.size(); ++k) {
            const Row& rw = a_set[k];
            if (rw.kind == kNone) continue;
            bool f = o.rows[k].nT >= 50 && std::isfinite(CN[k].r) && CN[k].r > 0.3f;
            for (int q = 0; q < 3; ++q) f = f && std::isfinite(CN[k].a[q]) && std::isfinite(CN[k].b[q]);
            if (!f) { fin = fin && o.rows[k].nT < 50; continue; }
            o.rows[k].fitted = true;
            o.rows[k].c = CN[k];
            o.rows[k].moveA = Dist3(CN[k].a, a_set[k].c.a);
            o.rows[k].moveB = Dist3(CN[k].b, a_set[k].c.b);
            ++o.nFit;
            if (rw.twin >= 0 && (size_t)rw.twin < CN.size()) {
                RowOut& t = o.rows[(size_t)rw.twin];
                t.fitted = true;
                t.c = CN[(size_t)rw.twin];
                t.nT = o.rows[k].nT; t.nW = o.rows[k].nW;
                t.moveA = Dist3(t.c.a, a_set[(size_t)rw.twin].c.a);
                t.moveB = Dist3(t.c.b, a_set[(size_t)rw.twin].c.b);
                o.rows[k].lr = t.lr = LrOf(CN[k], t.c);
                o.lrMax = (std::max)(o.lrMax, o.rows[k].lr);
            }
        }
        if (!fin) { o.why = "a fit that is not a number"; return false; }
        if (o.nFit == 0) { o.why = "no capsule owned 50 of her skin samples"; return false; }
        if (a_measure) {
            auto t2 = clk::now();
            std::vector<int> own; std::vector<double> sm; OwnMeasure(P, CN, a_o.zlo, a_o.zhi, own, sm, a_o.ownAll);
            for (size_t k = 0; k < a_set.size(); ++k) {
                if (!o.rows[k].fitted) continue;
                std::vector<double> s;
                for (size_t i = 0; i < P.x.size(); ++i)
                    if (own[i] == (int)k) { const double p[3] = { P.x[i], P.y[i], P.z[i] }; s.push_back(CN[k].r - SegD(p, CN[k].a, CN[k].b)); }
                o.rows[k].own = Stats(s);
            }
            std::vector<double> zz;
            for (size_t i = 0; i < P.x.size(); ++i) if (P.z[i] >= 58 && P.z[i] <= 88 && own[i] >= 0) zz.push_back(sm[i]);
            o.cloth = Stats(zz);
            o.usMeasure = std::chrono::duration<double, std::micro>(clk::now() - t2).count();
        }
        o.ok = true;
        o.why = "fitted";
        return true;
    }
}
