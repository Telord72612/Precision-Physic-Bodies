// WeaponSwing.cpp - sheathed and held weapons as solid objects
#include "WeaponSwing.h"

#include "breast/Engine.h"
#include "breast/BreastTuning.h"
#include "Tuning.h"
#include "CapFix.h"
#include "PpbApi.h"
#include "FrameLanes.h"
#include "RigWorld.h"
#include "V7Rule.h"

#ifndef NOMINMAX
#   define NOMINMAX
#endif
#include <Windows.h>
#include <cctype>
#include <string_view>
#include <mutex>
#include <chrono>

namespace PpbWeapon {
namespace {

    namespace E = PpbBreast::Engine;

    constexpr float         kToHavok  = 0.0142875f;
    constexpr std::uint32_t kLayerWpn = 56;
    constexpr std::uint32_t kPart     = 27;

    constexpr float kFullCover = 0.6f;
    constexpr float kFullDeg   = 15.f;
    constexpr const char* kClassName[4] = { "sword", "dagger", "war axe", "mace" };

    inline float Dot3(const float a[3], const float b[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

    inline void MulR(const float a[9], const float b[9], float o[9]) {
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 3; ++c) o[3 * r + c] = a[3 * r] * b[c] + a[3 * r + 1] * b[3 + c] + a[3 * r + 2] * b[6 + c];
    }
    inline void MulV(const float m[9], const float v[3], float o[3]) {
        for (int r = 0; r < 3; ++r) o[r] = m[3 * r] * v[0] + m[3 * r + 1] * v[1] + m[3 * r + 2] * v[2];
    }

    struct Fit {
        bool  ok{ false };
        int   n{ 0 };
        float mean[3]{}, axis[3]{ 0.f, 1.f, 0.f };
        float tMin{ 0.f }, tMax{ 0.f };
        float r90{ 0.f };
    };

    Fit FitLine(const std::vector<float>& a_xyz) {
        Fit f;
        const int n = static_cast<int>(a_xyz.size() / 3);
        if (n < 4) return f;
        double m[3]{};
        for (int i = 0; i < n; ++i)
            for (int k = 0; k < 3; ++k) m[k] += a_xyz[3 * i + k];
        for (double& v : m) v /= n;
        double C[3][3]{};
        for (int i = 0; i < n; ++i) {
            const double d[3] = { a_xyz[3 * i] - m[0], a_xyz[3 * i + 1] - m[1], a_xyz[3 * i + 2] - m[2] };
            for (int r = 0; r < 3; ++r)
                for (int c = 0; c < 3; ++c) C[r][c] += d[r] * d[c];
        }

        int big = 1;
        if (C[0][0] > C[big][big]) big = 0;
        if (C[2][2] > C[big][big]) big = 2;
        double v[3] = { C[0][big], C[1][big], C[2][big] };
        {
            const double l0 = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
            if (l0 > 1e-12) for (double& x : v) x /= l0;
            else { v[0] = 0.0; v[1] = 1.0; v[2] = 0.0; }
        }
        for (int it = 0; it < 64; ++it) {
            const double w[3] = { C[0][0] * v[0] + C[0][1] * v[1] + C[0][2] * v[2], C[1][0] * v[0] + C[1][1] * v[1] + C[1][2] * v[2],
                                  C[2][0] * v[0] + C[2][1] * v[1] + C[2][2] * v[2] };
            const double l = std::sqrt(w[0] * w[0] + w[1] * w[1] + w[2] * w[2]);
            if (!(l > 1e-12)) break;
            for (int k = 0; k < 3; ++k) v[k] = w[k] / l;
        }
        if (v[1] < 0.0) for (double& x : v) x = -x;
        for (int k = 0; k < 3; ++k) { f.mean[k] = static_cast<float>(m[k]); f.axis[k] = static_cast<float>(v[k]); }
        std::vector<float> dist(static_cast<std::size_t>(n));
        f.tMin = 1e30f;
        f.tMax = -1e30f;
        for (int i = 0; i < n; ++i) {
            const float d[3] = { a_xyz[3 * i] - f.mean[0], a_xyz[3 * i + 1] - f.mean[1], a_xyz[3 * i + 2] - f.mean[2] };
            const float t = Dot3(d, f.axis);
            f.tMin = (std::min)(f.tMin, t);
            f.tMax = (std::max)(f.tMax, t);
            const float p[3] = { d[0] - t * f.axis[0], d[1] - t * f.axis[1], d[2] - t * f.axis[2] };
            dist[static_cast<std::size_t>(i)] = std::sqrt(Dot3(p, p));
        }
        const std::size_t k90 = static_cast<std::size_t>(n - 1) * 9u / 10u;
        std::nth_element(dist.begin(), dist.begin() + static_cast<std::ptrdiff_t>(k90), dist.end());
        f.r90 = dist[k90];
        f.n   = n;
        f.ok  = std::isfinite(f.tMin) && std::isfinite(f.tMax) && std::isfinite(f.r90) && f.tMax > f.tMin;
        return f;
    }

    struct Cap { float a[3]{}, b[3]{}; float r{ 0.f }; };

    Cap InsetCap(const float p0[3], const float p1[3], float a_r) {
        Cap c;
        c.r = a_r;
        const float d[3] = { p1[0] - p0[0], p1[1] - p0[1], p1[2] - p0[2] };
        const float L = std::sqrt(Dot3(d, d));
        const float u[3] = { L > 1e-6f ? d[0] / L : 0.f, L > 1e-6f ? d[1] / L : 1.f, L > 1e-6f ? d[2] / L : 0.f };
        if (L > 2.f * a_r + 0.07f) {
            for (int i = 0; i < 3; ++i) { c.a[i] = p0[i] + a_r * u[i]; c.b[i] = p1[i] - a_r * u[i]; }
        } else {
            for (int i = 0; i < 3; ++i) {
                const float mid = (p0[i] + p1[i]) * 0.5f;
                c.a[i] = mid - 0.035f * u[i];
                c.b[i] = mid + 0.035f * u[i];
            }
        }
        return c;
    }

    constexpr int   kSlices       = 24;
    constexpr float kPieceKeep    = 0.9f;
    constexpr int   kCapsPerCloud = 16;
    constexpr int   kMaxCaps      = 2 * kCapsPerCloud;
    constexpr float kEdgeStepU    = 1.f;
    struct PieceFit {
        std::vector<Cap> caps;
        int pieces{ 0 }, flat{ 0 };
        int cutLanes{ 0 };
        int uncut{ 0 };
    };
    float P90(std::vector<float>& a_v) {
        if (a_v.empty()) return 0.f;
        const std::size_t k = (a_v.size() - 1) * 9u / 10u;
        std::nth_element(a_v.begin(), a_v.begin() + static_cast<std::ptrdiff_t>(k), a_v.end());
        return a_v[k];
    }
    void PerpUnit(const float a_t[3], float a_out[3]) {
        const float ref[3] = { std::abs(a_t[0]) < 0.9f ? 1.f : 0.f, 0.f, std::abs(a_t[0]) < 0.9f ? 0.f : 1.f };
        const float d = Dot3(ref, a_t);
        float p[3] = { ref[0] - d * a_t[0], ref[1] - d * a_t[1], ref[2] - d * a_t[2] };
        const float n = std::sqrt(Dot3(p, p));
        for (int k = 0; k < 3; ++k) a_out[k] = n > 1e-6f ? p[k] / n : (k == 2 ? 1.f : 0.f);
    }

    PieceFit Pieces(const std::vector<float>& a_xyz, const std::vector<float>* a_edge = nullptr, bool a_runs = true) {
        PieceFit pf;
        const Fit f = FitLine(a_xyz);
        if (!f.ok) return pf;
        const int n = static_cast<int>(a_xyz.size() / 3);
        std::vector<float> t(static_cast<std::size_t>(n)), e(static_cast<std::size_t>(n) * 3u), r(static_cast<std::size_t>(n));
        for (int i = 0; i < n; ++i) {
            const float d[3] = { a_xyz[3 * i] - f.mean[0], a_xyz[3 * i + 1] - f.mean[1], a_xyz[3 * i + 2] - f.mean[2] };
            t[i] = Dot3(d, f.axis);
            for (int k = 0; k < 3; ++k) e[3 * i + k] = d[k] - t[i] * f.axis[k];
            r[i] = std::sqrt(Dot3(&e[3 * i], &e[3 * i]));
        }
        float cut[kSlices + 1];
        for (int j = 0; j <= kSlices; ++j) cut[j] = f.tMin + (f.tMax - f.tMin) * static_cast<float>(j) / static_cast<float>(kSlices);
        auto inPiece = [&](int i, int a, int b) { return t[i] >= cut[a] && (b == kSlices ? t[i] <= cut[b] : t[i] < cut[b]); };
        std::vector<double> cost(static_cast<std::size_t>((kSlices + 1) * (kSlices + 1)), 1e30);
        std::vector<float>  rr;
        for (int a = 0; a < kSlices; ++a)
            for (int b = a + 1; b <= kSlices; ++b) {
                rr.clear();
                for (int i = 0; i < n; ++i)
                    if (inPiece(i, a, b)) rr.push_back(r[i]);
                if (rr.size() < 4) continue;
                const float q = P90(rr);
                cost[static_cast<std::size_t>(a * (kSlices + 1) + b)] = static_cast<double>(cut[b] - cut[a] + 2.f * q) * q * q;
            }
        double best[4][kSlices + 1];
        int    from[4][kSlices + 1];
        for (int k = 0; k < 4; ++k)
            for (int j = 0; j <= kSlices; ++j) { best[k][j] = 1e30; from[k][j] = -1; }
        for (int j = 1; j <= kSlices; ++j) { best[1][j] = cost[static_cast<std::size_t>(j)]; from[1][j] = 0; }
        for (int k = 2; k <= 3; ++k)
            for (int j = k; j <= kSlices; ++j)
                for (int i = k - 1; i < j; ++i) {
                    if (!(best[k - 1][i] < 1e30)) continue;
                    const double c = best[k - 1][i] + cost[static_cast<std::size_t>(i * (kSlices + 1) + j)];
                    if (c < best[k][j]) { best[k][j] = c; from[k][j] = i; }
                }
        int    K  = 1;
        double bc = best[1][kSlices];
        if (!(bc < 1e30)) return pf;
        for (int k = 2; k <= 3; ++k)
            if (best[k][kSlices] < static_cast<double>(kPieceKeep) * bc) { K = k; bc = best[k][kSlices]; }
        int bnd[4] = { 0, 0, 0, 0 };
        bnd[K] = kSlices;
        for (int k = K; k >= 1; --k) bnd[k - 1] = from[k][bnd[k]];

        float u1[3], u2[3];
        PerpUnit(f.axis, u1);
        u2[0] = f.axis[1] * u1[2] - f.axis[2] * u1[1];
        u2[1] = f.axis[2] * u1[0] - f.axis[0] * u1[2];
        u2[2] = f.axis[0] * u1[1] - f.axis[1] * u1[0];
        std::vector<float> uu, zz, dd, dk[3], tt, eT, eU, eZ;
        std::vector<int>   ln;
        for (int p = 0; p < K; ++p) {
            const int a = bnd[p], b = bnd[p + 1];
            double cs[3]{};
            int    m = 0;
            for (int i = 0; i < n; ++i)
                if (inPiece(i, a, b)) { ++m; for (int k = 0; k < 3; ++k) cs[k] += e[3 * i + k]; }
            if (m < 2) continue;
            const float c[3] = { static_cast<float>(cs[0] / m), static_cast<float>(cs[1] / m), static_cast<float>(cs[2] / m) };
            double cxx = 0.0, cyy = 0.0, cxy = 0.0;
            for (int i = 0; i < n; ++i) {
                if (!inPiece(i, a, b)) continue;
                const float D[3] = { e[3 * i] - c[0], e[3 * i + 1] - c[1], e[3 * i + 2] - c[2] };
                const double x = Dot3(D, u1), y = Dot3(D, u2);
                cxx += x * x; cyy += y * y; cxy += x * y;
            }
            const double th = 0.5 * std::atan2(2.0 * cxy, cxx - cyy);
            const float  ct = static_cast<float>(std::cos(th)), st = static_cast<float>(std::sin(th));
            const float  e2[3] = { ct * u1[0] + st * u2[0], ct * u1[1] + st * u2[1], ct * u1[2] + st * u2[2] };
            const float  e3[3] = { -st * u1[0] + ct * u2[0], -st * u1[1] + ct * u2[1], -st * u1[2] + ct * u2[2] };
            uu.clear(); zz.clear(); dd.clear(); tt.clear();
            for (int i = 0; i < n; ++i) {
                if (!inPiece(i, a, b)) continue;
                const float D[3] = { e[3 * i] - c[0], e[3 * i + 1] - c[1], e[3 * i + 2] - c[2] };
                uu.push_back(Dot3(D, e2));
                zz.push_back(Dot3(D, e3));
                dd.push_back(std::sqrt(Dot3(D, D)));
                tt.push_back(t[i]);
            }
            std::vector<float> au(uu.size()), az(zz.size());
            for (std::size_t i = 0; i < uu.size(); ++i) { au[i] = std::fabs(uu[i]); az[i] = std::fabs(zz[i]); }
            const float w2 = P90(au), w3 = P90(az);
            auto lineCap = [&](const float a_off[3], float a_rad) {
                float p0[3], p1[3];
                for (int k = 0; k < 3; ++k) {
                    p0[k] = f.mean[k] + a_off[k] + cut[a] * f.axis[k];
                    p1[k] = f.mean[k] + a_off[k] + cut[b] * f.axis[k];
                }
                pf.caps.push_back(InsetCap(p0, p1, a_rad));
            };
            auto lineCapT = [&](const float a_off[3], float a_rad, float a_t0, float a_t1) {
                float p0[3], p1[3];
                for (int k = 0; k < 3; ++k) {
                    p0[k] = f.mean[k] + a_off[k] + a_t0 * f.axis[k];
                    p1[k] = f.mean[k] + a_off[k] + a_t1 * f.axis[k];
                }
                pf.caps.push_back(InsetCap(p0, p1, a_rad));
            };
            if (!(w2 > 2.f * w3)) {
                lineCap(c, P90(dd));
                continue;
            }
            ++pf.flat;
            const float offs[3] = { -2.f * w2 / 3.f, 0.f, 2.f * w2 / 3.f };
            for (auto& v : dk) v.clear();
            auto laneOf = [&](float a_u) {
                int   kk = 0;
                float bd = std::fabs(a_u - offs[0]);
                for (int q = 1; q < 3; ++q)
                    if (std::fabs(a_u - offs[q]) < bd) { bd = std::fabs(a_u - offs[q]); kk = q; }
                return kk;
            };
            ln.clear();
            for (std::size_t i = 0; i < uu.size(); ++i) {
                const int   kk = laneOf(uu[i]);
                const float du = uu[i] - offs[kk];
                dk[kk].push_back(std::sqrt(du * du + zz[i] * zz[i]));
                ln.push_back(kk);
            }
            if (!a_edge || !a_runs) {
                for (int q = 0; q < 3; ++q) {
                    const float off[3] = { c[0] + offs[q] * e2[0], c[1] + offs[q] * e2[1], c[2] + offs[q] * e2[2] };
                    lineCap(off, (std::max)(w3, P90(dk[q])));
                }
                continue;
            }

            auto sliceOf = [&](float a_t) {
                const int s = static_cast<int>(std::floor((a_t - f.tMin) / (f.tMax - f.tMin) * static_cast<float>(kSlices)));
                return std::clamp(s, a, b - 1);
            };
            const float rc = (std::max)(w3, P90(dk[1]));
            eT.clear(); eU.clear(); eZ.clear();
            for (std::size_t i = 0; i + 2 < a_edge->size(); i += 3) {
                const float* q3 = a_edge->data() + i;
                const float  d[3] = { q3[0] - f.mean[0], q3[1] - f.mean[1], q3[2] - f.mean[2] };
                const float  te = Dot3(d, f.axis);
                if (!(te >= cut[a] && te <= cut[b])) continue;
                const float E[3] = { d[0] - te * f.axis[0] - c[0], d[1] - te * f.axis[1] - c[1], d[2] - te * f.axis[2] - c[2] };
                eT.push_back(te);
                eU.push_back(Dot3(E, e2));
                eZ.push_back(Dot3(E, e3));
            }
            for (int q = 0; q < 3; ++q) {
                const float off[3] = { c[0] + offs[q] * e2[0], c[1] + offs[q] * e2[1], c[2] + offs[q] * e2[2] };
                if (q == 1) { lineCap(off, rc); continue; }
                bool need[kSlices]{}, has[kSlices]{}, on[kSlices]{};
                for (std::size_t i = 0; i < uu.size(); ++i) {
                    const int s = sliceOf(tt[i]);
                    if (uu[i] * offs[q] > 0.f) has[s] = true;
                    if (ln[i] == q && std::sqrt(uu[i] * uu[i] + zz[i] * zz[i]) > rc) need[s] = true;
                }
                for (std::size_t i = 0; i < eT.size(); ++i) {
                    const int s = sliceOf(eT[i]);
                    if (eU[i] * offs[q] > 0.f) has[s] = true;
                    if (laneOf(eU[i]) == q && std::sqrt(eU[i] * eU[i] + eZ[i] * eZ[i]) > rc) need[s] = true;
                }
                for (int s = a; s < b; ++s) {
                    on[s] = need[s];
                    if (has[s]) continue;
                    int L = s - 1, R = s + 1;
                    while (L >= a && !has[L]) --L;
                    while (R < b && !has[R]) ++R;
                    on[s] = (L < a || need[L]) && (R >= b || need[R]) && (L >= a || R < b);
                }
                for (int s = a; s < b;) {
                    if (!on[s]) { ++s; continue; }
                    int s1 = s;
                    while (s1 + 1 < b && on[s1 + 1]) ++s1;
                    rr.clear();
                    for (std::size_t i = 0; i < uu.size(); ++i) {
                        const int si = sliceOf(tt[i]);
                        if (ln[i] != q || si < s || si > s1) continue;
                        const float du = uu[i] - offs[q];
                        rr.push_back(std::sqrt(du * du + zz[i] * zz[i]));
                    }
                    lineCapT(off, (std::max)(w3, P90(rr)), cut[s], cut[s1 + 1]);
                    if (s != a || s1 != b - 1) ++pf.cutLanes;
                    s = s1 + 1;
                }
            }
        }
        pf.pieces = K;
        return pf;
    }

    PieceFit PiecesOf(const std::vector<float>& a_xyz, const std::vector<float>* a_edge) {
        PieceFit pf = Pieces(a_xyz, a_edge, true);
        if (static_cast<int>(pf.caps.size()) > kCapsPerCloud) {
            const int would = static_cast<int>(pf.caps.size());
            pf = Pieces(a_xyz, a_edge, false);
            pf.uncut = would;
        }
        return pf;
    }

    void EdgeSamples(const float* a_v, std::size_t a_n, const std::vector<std::uint16_t>& a_tri, float a_step, std::vector<float>& a_out) {
        std::vector<std::uint32_t> keys;
        keys.reserve(a_tri.size());
        for (std::size_t i = 0; i + 2 < a_tri.size(); i += 3)
            for (int k = 0; k < 3; ++k) {
                const std::uint32_t x = a_tri[i + k], y = a_tri[i + (k + 1) % 3];
                if (x == y || x >= a_n || y >= a_n) continue;
                keys.push_back(x < y ? (x << 16) | y : (y << 16) | x);
            }
        std::sort(keys.begin(), keys.end());
        keys.erase(std::unique(keys.begin(), keys.end()), keys.end());
        for (const std::uint32_t kk : keys) {
            const float* p = a_v + 3u * (kk >> 16);
            const float* q = a_v + 3u * (kk & 0xFFFFu);
            const float  d[3] = { q[0] - p[0], q[1] - p[1], q[2] - p[2] };
            const float  L = std::sqrt(Dot3(d, d));
            const int    m = static_cast<int>(std::ceil(L / a_step));
            for (int s = 1; s < m; ++s) {
                const float w = static_cast<float>(s) / static_cast<float>(m);
                a_out.insert(a_out.end(), { p[0] + w * d[0], p[1] + w * d[1], p[2] + w * d[2] });
            }
        }
    }

    struct Plan {
        int   verdict{ 0 };
        Fit   w, s;
        float angDeg{ 0.f }, cover{ 0.f };
        Cap   scb, whole;
        bool  hasHilt{ false };
        float h0[3]{}, h1[3]{};
        float hiltLen{ 0.f };

        float w0[3]{}, w1[3]{}, s0[3]{}, s1[3]{};
        std::vector<float> hiltPts;
        PieceFit wP, sP, hP;
        bool  realW{ false }, realS{ false };
    };

    Plan PlanWeapon(const std::vector<float>& a_model, const std::vector<float>& a_scb, bool a_realW, bool a_realS,
                    const std::vector<float>* a_mE = nullptr, const std::vector<float>* a_sE = nullptr) {
        Plan p;
        p.realW = a_realW;
        p.realS = a_realS;
        p.w = FitLine(a_model);
        if (!p.w.ok) return p;
        p.s = FitLine(a_scb);
        const float wl = p.w.tMax - p.w.tMin;
        if (p.s.ok) {
            const float c = std::fabs(Dot3(p.s.axis, p.w.axis));
            p.angDeg = std::acos((std::min)(1.f, c)) * 57.2957795f;
            p.cover  = wl > 1e-3f ? (p.s.tMax - p.s.tMin) / wl : 0.f;
        }
        const bool full = p.s.ok && p.angDeg <= kFullDeg && p.cover >= kFullCover;
        p.verdict = full ? 1 : (p.s.ok ? 2 : 3);
        float w0[3], w1[3];
        for (int k = 0; k < 3; ++k) { w0[k] = p.w.mean[k] + p.w.tMin * p.w.axis[k]; w1[k] = p.w.mean[k] + p.w.tMax * p.w.axis[k]; }
        std::memcpy(p.w0, w0, sizeof(w0));
        std::memcpy(p.w1, w1, sizeof(w1));
        p.whole = InsetCap(w0, w1, p.w.r90);
        if (!full) {
            if (a_realW) p.wP = PiecesOf(a_model, a_mE);
            return p;
        }
        float s0[3], s1[3];
        for (int k = 0; k < 3; ++k) { s0[k] = p.s.mean[k] + p.s.tMin * p.s.axis[k]; s1[k] = p.s.mean[k] + p.s.tMax * p.s.axis[k]; }
        std::memcpy(p.s0, s0, sizeof(s0));
        std::memcpy(p.s1, s1, sizeof(s1));
        p.scb = InsetCap(s0, s1, p.s.r90);
        if (a_realS) p.sP = PiecesOf(a_scb, a_sE);

        float sMin = 1e30f, sMax = -1e30f;
        for (std::size_t i = 0; i + 2 < a_scb.size(); i += 3) {
            const float d[3] = { a_scb[i] - p.w.mean[0], a_scb[i + 1] - p.w.mean[1], a_scb[i + 2] - p.w.mean[2] };
            const float t = Dot3(d, p.w.axis);
            sMin = (std::min)(sMin, t);
            sMax = (std::max)(sMax, t);
        }
        int lo = 0, hi = 0;
        double cLo[3]{}, cHi[3]{};
        for (std::size_t i = 0; i + 2 < a_model.size(); i += 3) {
            const float d[3] = { a_model[i] - p.w.mean[0], a_model[i + 1] - p.w.mean[1], a_model[i + 2] - p.w.mean[2] };
            const float t = Dot3(d, p.w.axis);
            const float q[3] = { d[0] - t * p.w.axis[0], d[1] - t * p.w.axis[1], d[2] - t * p.w.axis[2] };
            if (t < sMin - 0.5f) { ++lo; for (int k = 0; k < 3; ++k) cLo[k] += q[k]; }
            else if (t > sMax + 0.5f) { ++hi; for (int k = 0; k < 3; ++k) cHi[k] += q[k]; }
        }
        if (lo == 0 && hi == 0) return p;
        const bool  low   = lo > hi;
        const int   nh    = low ? lo : hi;
        const float mouth = low ? sMin : sMax, tip = low ? p.w.tMin : p.w.tMax;
        for (int k = 0; k < 3; ++k) {
            const float off = static_cast<float>((low ? cLo[k] : cHi[k]) / nh);
            p.h0[k] = p.w.mean[k] + off + mouth * p.w.axis[k];
            p.h1[k] = p.w.mean[k] + off + tip * p.w.axis[k];
        }
        p.hiltLen = std::fabs(tip - mouth);
        p.hasHilt = p.hiltLen >= 1.f;
        if (p.hasHilt && a_realW) {
            for (std::size_t i = 0; i + 2 < a_model.size(); i += 3) {
                const float d[3] = { a_model[i] - p.w.mean[0], a_model[i + 1] - p.w.mean[1], a_model[i + 2] - p.w.mean[2] };
                const float t = Dot3(d, p.w.axis);
                if (low ? t < sMin - 0.5f : t > sMax + 0.5f) p.hiltPts.insert(p.hiltPts.end(), { a_model[i], a_model[i + 1], a_model[i + 2] });
            }
            std::vector<float> hiltE;
            if (a_mE)
                for (std::size_t i = 0; i + 2 < a_mE->size(); i += 3) {
                    const float* q = a_mE->data() + i;
                    const float  d[3] = { q[0] - p.w.mean[0], q[1] - p.w.mean[1], q[2] - p.w.mean[2] };
                    const float  t = Dot3(d, p.w.axis);
                    if (low ? t < sMin - 0.5f : t > sMax + 0.5f) hiltE.insert(hiltE.end(), { q[0], q[1], q[2] });
                }
            p.hP = PiecesOf(p.hiltPts, a_mE ? &hiltE : nullptr);
        }
        return p;
    }

    int CapsOf(const Plan& a_p, int a_variant, float a_thinR, float a_hiltR, Cap* a_out, int a_max) {
        int n = 0;
        auto put = [&](const Cap& a_c) { if (n < a_max) a_out[n++] = a_c; };
        if (a_p.verdict == 0) return 0;
        if (a_p.verdict != 1) {
            if (a_variant != 1) return 0;
            if (!a_p.realW) put(InsetCap(a_p.w0, a_p.w1, a_thinR));
            else if (!a_p.wP.caps.empty()) for (const Cap& c : a_p.wP.caps) put(c);
            else put(a_p.whole);
            return n;
        }
        if (!a_p.realS) put(InsetCap(a_p.s0, a_p.s1, a_thinR));
        else if (!a_p.sP.caps.empty()) for (const Cap& c : a_p.sP.caps) put(c);
        else put(a_p.scb);
        if (a_variant != 1 || !a_p.hasHilt) return n;
        if (a_p.realW && !a_p.hP.caps.empty()) for (const Cap& c : a_p.hP.caps) put(c);
        else put(InsetCap(a_p.h0, a_p.h1, a_hiltR));
        return n;
    }

    std::string CapsText(const Cap* a_c, int a_n) {
        std::string s;
        for (int i = 0; i < a_n; ++i) {
            const float d[3] = { a_c[i].b[0] - a_c[i].a[0], a_c[i].b[1] - a_c[i].a[1], a_c[i].b[2] - a_c[i].a[2] };
            s += fmt::format("{}{:.1f} u r {:.2f}", i ? " + " : "", std::sqrt(Dot3(d, d)) + 2.f * a_c[i].r, a_c[i].r);
        }
        return s;
    }

    float AxisNearest(const float a_a0[3], const float a_ax[3], const float a_p[3], float a_tMin, float a_tMax) {
        if (!(a_tMax >= a_tMin)) return a_tMin;
        const float L2 = Dot3(a_ax, a_ax);
        if (!(L2 > 1e-12f)) return std::clamp(0.f, a_tMin, a_tMax);
        const float d[3] = { a_p[0] - a_a0[0], a_p[1] - a_a0[1], a_p[2] - a_a0[2] };
        return std::clamp(Dot3(d, a_ax) / L2, a_tMin, a_tMax);
    }

    struct DiskShape {
        std::string        name;
        float              bound[4]{};
        int                nv{ 0 };
        std::vector<float> xyz;
        std::string        why;
        std::vector<std::uint16_t> tri;
    };
    std::string ParseNifShapes(const std::uint8_t* a_d, std::size_t a_n, std::vector<DiskShape>& a_out) {
        a_out.clear();
        auto u32 = [&](std::size_t o) { std::uint32_t v; std::memcpy(&v, a_d + o, 4); return v; };
        auto u16 = [&](std::size_t o) { std::uint16_t v; std::memcpy(&v, a_d + o, 2); return v; };
        std::size_t o = 0;
        while (o < a_n && a_d[o] != 0x0A) ++o;
        if (o + 20 > a_n) return "not a NIF (no header line)";
        ++o;
        const std::uint32_t ver = u32(o);
        o += 4;
        if (ver != 0x14020007u) return fmt::format("NIF version 0x{:08X}, not 20.2.0.7", ver);
        o += 1 + 4;
        const std::uint32_t nblocks = u32(o);
        o += 4;
        const std::uint32_t bsver = u32(o);
        o += 4;
        if (bsver != 100u) return fmt::format("BS version {}, not Skyrim SE's 100 ({})", bsver, bsver < 100u ? "an old LE mesh" : "a newer game's mesh");
        if (nblocks == 0 || nblocks > 65535u) return fmt::format("block count {}", nblocks);
        for (int k = 0; k < 3; ++k) {
            if (o >= a_n) return "truncated header (export strings)";
            o += 1u + a_d[o];
        }
        if (o + 2 > a_n) return "truncated header (types)";
        const std::uint16_t ntypes = u16(o);
        o += 2;
        std::vector<char> isShape(ntypes, 0), isDyn(ntypes, 0);
        for (int ti = 0; ti < ntypes; ++ti) {
            if (o + 4 > a_n) return "truncated header (type length)";
            const std::uint32_t ln = u32(o);
            o += 4;
            if (ln > 256u || o + ln > a_n) return "truncated header (type name)";
            const std::string_view nm(reinterpret_cast<const char*>(a_d + o), ln);
            isShape[ti] = nm == "BSTriShape" || nm == "BSLODTriShape" || nm == "BSMeshLODTriShape" || nm == "BSDynamicTriShape";
            isDyn[ti]   = nm == "BSDynamicTriShape";
            o += ln;
        }
        if (o + 6ull * nblocks > a_n) return "truncated header (block tables)";
        const std::size_t tidx = o;
        o += 2ull * nblocks;
        const std::size_t bsz = o;
        o += 4ull * nblocks;
        if (o + 8 > a_n) return "truncated header (strings)";
        const std::uint32_t nstr = u32(o);
        o += 8;
        if (nstr > 65535u) return fmt::format("string count {}", nstr);
        std::vector<std::string> strs;
        strs.reserve(nstr);
        for (std::uint32_t k = 0; k < nstr; ++k) {
            if (o + 4 > a_n) return "truncated header (string length)";
            const std::uint32_t ln = u32(o);
            o += 4;
            if (o + ln > a_n) return "truncated header (string)";
            strs.emplace_back(reinterpret_cast<const char*>(a_d + o), ln);
            o += ln;
        }
        if (o + 4 > a_n) return "truncated header (groups)";
        const std::uint32_t ng = u32(o);
        o += 4 + 4ull * ng;
        if (o > a_n) return "truncated header (groups)";
        std::size_t boff = o;
        for (std::uint32_t bi = 0; bi < nblocks; ++bi) {
            const std::uint32_t size = u32(bsz + 4ull * bi);
            const std::size_t   b0   = boff;
            boff += size;
            if (boff > a_n) return fmt::format("block {} runs past the end of the file", bi);
            const std::uint16_t ti = u16(tidx + 2ull * bi);
            if (ti >= ntypes) return fmt::format("block {} has type index {} of {}", bi, ti, ntypes);
            if (!isShape[ti]) continue;
            DiskShape&        s   = a_out.emplace_back();
            std::size_t       p   = b0;
            const std::size_t end = b0 + size;
            if (p + 8 > end) { s.why = "its block is too short"; continue; }
            std::int32_t si;
            std::memcpy(&si, a_d + p, 4);
            p += 4;
            if (si >= 0 && static_cast<std::size_t>(si) < strs.size()) s.name = strs[static_cast<std::size_t>(si)];
            const std::uint32_t nx = u32(p);
            p += 4;
            if (nx > 4096u || p + 4ull * nx + 4 > end) { s.why = "its extra data list does not fit its block"; continue; }
            p += 4ull * nx + 4;
            p += 4 + 12 + 36 + 4 + 4;
            if (p + 16 + 12 + 8 + 2 + 2 + 4 > end) { s.why = "its block is too short"; continue; }
            std::memcpy(s.bound, a_d + p, 16);
            p += 16;
            std::int32_t skin;
            std::memcpy(&skin, a_d + p, 4);
            p += 4 + 8;
            std::uint64_t desc;
            std::memcpy(&desc, a_d + p, 8);
            p += 8;
            const std::uint16_t ntri = u16(p);
            p += 2;
            const std::uint16_t nv = u16(p);
            p += 2;
            const std::uint32_t dsz = u32(p);
            p += 4;
            s.nv = nv;
            const std::uint64_t stride = (desc & 0xFull) * 4ull;
            const std::uint64_t attrs  = (desc >> 44) & 0xFFFull;
            if (skin != -1 || (attrs & 0x40ull)) { s.why = "skinned (its vertices are in its skin partition)"; continue; }
            if (isDyn[ti]) { s.why = "a dynamic shape (its positions are in its dynamic tail)"; continue; }
            if (!(attrs & 0x1ull)) { s.why = "no vertex positions in it"; continue; }
            if (dsz == 0 || nv < 3) { s.why = fmt::format("no vertex data in it ({} vertices, data size {})", nv, dsz); continue; }
            if (stride < 16 || static_cast<std::uint64_t>(dsz) != stride * nv + 6ull * ntri || p + dsz > end) {
                s.why = fmt::format("its vertex data does not add up (stride {} x {} + 6 x {} triangles != {})", stride, nv, ntri, dsz);
                continue;
            }
            s.xyz.resize(static_cast<std::size_t>(nv) * 3u);
            int bad = 0;
            for (std::uint32_t i = 0; i < nv; ++i) {
                float v[3];
                std::memcpy(v, a_d + p + static_cast<std::size_t>(i) * stride, 12);
                if (!std::isfinite(v[0]) || !std::isfinite(v[1]) || !std::isfinite(v[2])) { ++bad; continue; }
                std::memcpy(&s.xyz[3u * i], v, 12);
            }
            if (bad) { s.why = fmt::format("{} of its {} vertices are not numbers", bad, nv); s.xyz.clear(); }
            else {

                const std::size_t tp = p + static_cast<std::size_t>(stride) * nv;
                s.tri.resize(3ull * ntri);
                for (std::size_t k = 0; k < 3ull * ntri; ++k) {
                    s.tri[k] = u16(tp + 2 * k);
                    if (s.tri[k] >= nv) { s.tri.clear(); break; }
                }
            }
        }
        return std::string();
    }

    struct MovRest { float T[3]; float R[9]; };
    constexpr MovRest kMovRest[5] = {
        { { -0.5f, 0.f, 0.f }, { 1.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 1.f } },
        { { 0.f, -4.f, 7.5f }, { 0.988413393f, -0.0345161557f, 0.147809401f, -0.00716942642f, 0.962098002f, 0.272609711f,
                                 -0.151616573f, -0.270510823f, 0.950703084f } },
        { { -2.f, 2.f, 0.f }, { 1.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 1.f } },
        { { -0.200000003f, -1.f, 0.200000003f }, { 1.f, 0.f, 0.f, 0.f, 0.965925813f, 0.258819044f, 0.f, -0.258819044f, 0.965925813f } },
        { { 3.1500001f, 2.6500001f, -4.30000019f }, { 0.528628409f, 0.845982313f, -0.0697564706f, -0.82183069f, 0.530638695f, 0.207405239f,
                                                      0.212476641f, -0.0523122922f, 0.97576493f } },
    };

    float AngleDeg(const float a[9], const float b[9]) {
        float tr = 0.f;
        for (int i = 0; i < 9; ++i) tr += a[i] * b[i];
        const float c = std::clamp((tr - 1.f) * 0.5f, -1.f, 1.f);
        return std::acos(c) * 57.2957795f;
    }

    int RestOfMov(const float a_T[3], const float a_Rlive[9], float a_Rout[9], float& a_ang) {
        a_ang = 0.f;
        for (const auto& e : kMovRest) {
            if (std::fabs(e.T[0] - a_T[0]) > 0.01f || std::fabs(e.T[1] - a_T[1]) > 0.01f || std::fabs(e.T[2] - a_T[2]) > 0.01f) continue;
            a_ang = AngleDeg(e.R, a_Rlive);
            if (!(a_ang <= 45.f)) return -1;
            for (int i = 0; i < 9; ++i) a_Rout[i] = e.R[i];
            return 1;
        }
        return 0;
    }

    void MovLocalFrom(const float a_Rrel[9], const float a_d[3], const float a_d0[3], const float a_Rm0[9], const float a_tm0[3], float a_sC,
                      float a_Rm[9], float a_tm[3]) {
        float rd0[3], rt0[3];
        MulR(a_Rrel, a_Rm0, a_Rm);
        MulV(a_Rrel, a_d0, rd0);
        MulV(a_Rrel, a_tm0, rt0);
        const float toU = 1.f / (kToHavok * (a_sC > 1e-4f ? a_sC : 1.f));
        for (int k = 0; k < 3; ++k) a_tm[k] = rt0[k] + (a_d[k] - rd0[k]) * toU;
    }

    struct SleepState { bool asleep{ false }; bool want{ false }; int n{ 0 }; };
    bool SleepStep(SleepState& a_s, float a_dist, float a_sleepU, float a_wakeU) {
        const float wakeU = (std::min)(a_wakeU, a_sleepU);
        const bool  want  = a_s.asleep ? !(a_dist < wakeU) : (a_dist > a_sleepU);
        if (want == a_s.asleep) { a_s.n = 0; return false; }
        if (want == a_s.want) ++a_s.n;
        else { a_s.want = want; a_s.n = 1; }
        if (a_s.n < 3) return false;
        a_s.n = 0;
        a_s.asleep = want;
        return true;
    }

    int DecidePair(std::uint32_t a_wpn, std::uint32_t a_other, std::uint32_t a_herMask, std::uint32_t a_wand, std::uint32_t a_head, int& a_kind) {
        a_kind = -1;
        if (a_other & 0x4000u) return 2;
        const std::uint32_t layer = a_other & 0x7Fu, part = (a_other >> 8) & 0x1Fu;
        const std::uint32_t grp = a_other >> 16, mine = a_wpn >> 16;
        switch (layer) {
        case 1: case 2: case 3: case 4: case 5: case 9: case 10: case 13: case 14: case 19: case 20: case 26: case 28:
            a_kind = 0;
            return 1;
        case 17:
            if (grp != 1u) return 2;
            a_kind = 0;
            return 1;
        case 8: case 32: case 33:
            if (grp == mine) {
                if (a_herMask == 0 || ((a_herMask >> part) & 1u)) return 2;
                a_kind = 1;
                return 1;
            }
            a_kind = 2;
            return 1;
        case 56:
            if (part >= 2 && part <= 6) { a_kind = 3; return 1; }
            if (part != 0 && (part == a_wand || part == a_head)) { a_kind = 4; return 1; }
            if (part == 23) { a_kind = 5; return 1; }
            if (part == 26) { a_kind = 6; return 1; }
            if (part == kPart) {
                if (grp == mine) return 2;
                a_kind = 7;
                return 1;
            }
            return 2;
        default:
            return 2;
        }
    }

    struct ReadCount {
        int         cpu{ 0 }, disk{ 0 }, byBound{ 0 }, bound{ 0 };

        int         cpuNotTaken{ 0 };
        int         rv[9]{};

        int         dk[6]{};

        std::string fileWhy;
    };
    std::string SrcText(const ReadCount& a_c) {
        static constexpr const char* kRv[9] = { "", "not a BSTriShape", "skinned", "no renderer data", "no CPU copy", "a vertex count out of range",
                                                "its buffer not readable", "not numbers under 500 u", "no extent" };
        std::string s;
        auto add = [&](const std::string& a_t) { s += (s.empty() ? "" : ", ") + a_t; };
        if (a_c.disk) add(fmt::format("the file on disk {}{}", a_c.disk, a_c.byBound ? fmt::format(" ({} by its bound alone)", a_c.byBound) : std::string()));
        if (a_c.cpuNotTaken) add(fmt::format("the game's copy {} read but not taken (the file holds that shape)", a_c.cpuNotTaken));
        if (a_c.cpu) add(fmt::format("the game's copy {}", a_c.cpu));
        if (a_c.bound) add(fmt::format("bounds only {}", a_c.bound));
        if (s.empty()) s = "no drawn shape";
        std::string why;
        for (int i = 1; i < 9; ++i)
            if (a_c.rv[i]) why += fmt::format("{}{} {}", why.empty() ? "" : ", ", kRv[i], a_c.rv[i]);
        if (!why.empty()) s += "; the game's copy refused: " + why;
        if (a_c.bound) {
            std::string fw;
            auto addf = [&](const std::string& a_t) { fw += (fw.empty() ? "" : ", ") + a_t; };
            if (a_c.dk[1]) addf("no model path");
            if (a_c.dk[2]) addf("the file: " + a_c.fileWhy);
            if (a_c.dk[3]) addf(fmt::format("not in the file {}", a_c.dk[3]));
            if (a_c.dk[4]) addf(fmt::format("not readable in the file {}", a_c.dk[4]));
            if (a_c.dk[5]) addf(fmt::format("over 500 u {}", a_c.dk[5]));
            if (!fw.empty()) s += "; why bounds: " + fw;
        }
        return s;
    }

    std::string PartsText(std::uint32_t a_mask) {
        static constexpr const char* kName[17] = { "neck", "head", "COM / Spine0", "Spine1", "Spine2", "upper arm L", "forearm L", "hand L",
                                                   "thigh L", "calf L", "foot L", "upper arm R", "forearm R", "hand R", "thigh R", "calf R",
                                                   "foot R" };
        std::string s;
        for (int i = 0; i < 32; ++i)
            if ((a_mask >> i) & 1u) s += fmt::format("{}{}", s.empty() ? "" : ", ", i < 17 ? std::string(kName[i]) : fmt::format("part {}", i));
        return s;
    }

    std::string PlanText(const Plan& a_p, float a_thinR, float a_hiltR, const char* a_thinKey, const char* a_srcW, const char* a_srcS) {
        if (a_p.verdict == 0) return std::string("NOT MEASURED - no readable shape on the weapon model");
        const float wl = a_p.w.tMax - a_p.w.tMin;
        std::string s = fmt::format("weapon {:.1f} u long, p90 {:.1f} u ({} points; {})", wl, a_p.w.r90, a_p.w.n, a_srcW);
        if (a_p.s.ok)
            s += fmt::format(" | Scb {:.1f} u at {:.0f} deg, covers {:.0f} % ({} points; {})", a_p.s.tMax - a_p.s.tMin, a_p.angDeg,
                             a_p.cover * 100.f, a_p.s.n, a_srcS);
        else
            s += " | no Scb";
        auto cloud = [&](bool a_real, const PieceFit& a_pf, const Cap& a_one, const float* a_e0, const float* a_e1, float a_thin, const char* a_key) {
            if (!a_real) {
                const Cap c = InsetCap(a_e0, a_e1, a_thin);
                return fmt::format("ONE capsule {} - THIN ({} {:.2f}: its shapes were not read)", CapsText(&c, 1), a_key, a_thin);
            }
            if (a_pf.caps.empty()) return fmt::format("ONE capsule {} (its p90: too few points for pieces)", CapsText(&a_one, 1));
            return fmt::format("{} capsule{} {} ({} piece{}{})", a_pf.caps.size(), a_pf.caps.size() == 1 ? "" : "s",
                               CapsText(a_pf.caps.data(), static_cast<int>(a_pf.caps.size())), a_pf.pieces, a_pf.pieces == 1 ? "" : "s",
                               a_pf.flat ? fmt::format(", {} flat: a raft of three", a_pf.flat) : std::string()) +
                   (a_pf.cutLanes ? fmt::format(" ({} side capsule{} cut to the mesh)", a_pf.cutLanes, a_pf.cutLanes == 1 ? "" : "s") : std::string()) +
                   (a_pf.uncut ? fmt::format(" (its rafts NOT cut: {} capsules would pass {})", a_pf.uncut, kCapsPerCloud) : std::string());
        };
        if (a_p.verdict == 1) {
            s += " -> FULL scabbard: the scabbard " + cloud(a_p.realS, a_p.sP, a_p.scb, a_p.s0, a_p.s1, a_thinR, a_thinKey);
            if (!a_p.hasHilt) s += ", nothing beyond its mouth (sheathed and drawn)";
            else {
                Cap hc = InsetCap(a_p.h0, a_p.h1, a_hiltR);
                s += " + the hilt " + ((a_p.realW && !a_p.hP.caps.empty()) ? cloud(true, a_p.hP, hc, a_p.h0, a_p.h1, a_hiltR, "wpnHiltR")
                                                                           : fmt::format("ONE capsule {}{}", CapsText(&hc, 1),
                                                                                         a_p.realW ? std::string(" (wpnHiltR: too few points for pieces)")
                                                                                                   : fmt::format(" - THIN (wpnHiltR {:.2f}: its shapes were not read)", a_hiltR)));
                s += " (sheathed), the scabbard alone (drawn)";
            }
        } else
            s += fmt::format(" -> {}: {} for the whole weapon (sheathed), nothing on her hip (drawn)",
                             a_p.verdict == 2 ? "no FULL scabbard (a ring or a short piece)" : "no scabbard",
                             cloud(a_p.realW, a_p.wP, a_p.whole, a_p.w0, a_p.w1, a_thinR, a_thinKey));
        return s;
    }

    inline void MulVT(const float m[9], const float v[3], float o[3]) {
        for (int c = 0; c < 3; ++c) o[c] = m[c] * v[0] + m[3 + c] * v[1] + m[6 + c] * v[2];
    }

    float SegSegDistM(const float p1[3], const float q1[3], const float p2[3], const float q2[3]) {
        const float d1[3]{ q1[0] - p1[0], q1[1] - p1[1], q1[2] - p1[2] }, d2[3]{ q2[0] - p2[0], q2[1] - p2[1], q2[2] - p2[2] };
        const float r[3]{ p1[0] - p2[0], p1[1] - p2[1], p1[2] - p2[2] };
        const float a = Dot3(d1, d1), e = Dot3(d2, d2), f = Dot3(d2, r);
        constexpr float kEps = 1e-12f;
        float s = 0.f, t = 0.f;
        if (a <= kEps && e <= kEps) { s = t = 0.f; }
        else if (a <= kEps) { s = 0.f; t = std::clamp(f / e, 0.f, 1.f); }
        else {
            const float c = Dot3(d1, r);
            if (e <= kEps) { t = 0.f; s = std::clamp(-c / a, 0.f, 1.f); }
            else {
                const float b = Dot3(d1, d2), den = a * e - b * b;
                s = den > kEps ? std::clamp((b * f - c * e) / den, 0.f, 1.f) : 0.f;
                t = (b * s + f) / e;
                if (t < 0.f) { t = 0.f; s = std::clamp(-c / a, 0.f, 1.f); }
                else if (t > 1.f) { t = 1.f; s = std::clamp((b - c) / a, 0.f, 1.f); }
            }
        }
        const float c1[3]{ p1[0] + d1[0] * s, p1[1] + d1[1] * s, p1[2] + d1[2] * s }, c2[3]{ p2[0] + d2[0] * t, p2[1] + d2[1] * t, p2[2] + d2[2] * t };
        const float d[3]{ c1[0] - c2[0], c1[1] - c2[1], c1[2] - c2[2] };
        return std::sqrt(Dot3(d, d));
    }

    float SegBoxDistM(const float a_p[3], const float a_q[3], const float a_h[3]) {
        auto d2 = [&](float t) {
            float s = 0.f;
            for (int k = 0; k < 3; ++k) {
                const float x = a_p[k] + (a_q[k] - a_p[k]) * t;
                const float e = (std::max)(0.f, std::fabs(x) - a_h[k]);
                s += e * e;
            }
            return s;
        };
        float lo = 0.f, hi = 1.f;
        for (int it = 0; it < 40; ++it) {
            const float m1 = lo + (hi - lo) / 3.f, m2 = hi - (hi - lo) / 3.f;
            if (d2(m1) <= d2(m2)) hi = m2;
            else lo = m1;
        }
        return std::sqrt((std::min)(d2(0.5f * (lo + hi)), (std::min)(d2(0.f), d2(1.f))));
    }

    float GapToParts(const float a_a[3], const float a_b[3], float a_r, int a_kind, int a_n, const float (*a_ca)[3], const float (*a_cb)[3],
                     const float* a_cr, const float a_c[3], const float a_h[3], const float a_R[9], const float a_P[3]) {
        float best = 1e30f;
        if (a_kind == 2) {
            for (int i = 0; i < a_n; ++i) {
                float pa[3], pb[3];
                MulV(a_R, a_ca[i], pa);
                MulV(a_R, a_cb[i], pb);
                for (int k = 0; k < 3; ++k) { pa[k] += a_P[k]; pb[k] += a_P[k]; }
                best = (std::min)(best, SegSegDistM(a_a, a_b, pa, pb) - a_cr[i] - a_r);
            }
        } else if (a_kind == 1) {
            float cw[3];
            MulV(a_R, a_c, cw);
            const float da[3]{ a_a[0] - a_P[0] - cw[0], a_a[1] - a_P[1] - cw[1], a_a[2] - a_P[2] - cw[2] };
            const float db[3]{ a_b[0] - a_P[0] - cw[0], a_b[1] - a_P[1] - cw[1], a_b[2] - a_P[2] - cw[2] };
            float la[3], lb[3];
            MulVT(a_R, da, la);
            MulVT(a_R, db, lb);
            best = SegBoxDistM(la, lb, a_h) - a_r;
        }
        return std::isfinite(best) ? best : 1e30f;
    }

    constexpr int         kKinds = 10;
    constexpr const char* kKindName[kKinds] = { "carried item", "greatsword", "battleaxe / warhammer", "bow", "crossbow", "quiver", "staff",
                                                "shield", "torch", "one-handed weapon" };
    int CensusKind(int a_obj, int a_weapType, bool a_isLight, bool a_isAmmo, bool a_isShield) {
        if (a_isLight) return 8;
        if (a_isAmmo) return 5;
        if (a_isShield) return 7;
        switch (a_weapType) {
        case 1: case 2: case 3: case 4: return 9;
        case 5: return 1;
        case 6: return 2;
        case 7: return 3;
        case 8: return 6;
        case 9: return 4;
        default: break;
        }
        switch (a_obj) {
        case 37: return 1;
        case 38: return 3;
        case 39: return 6;
        case 40: return 4;
        case 41: return 5;
        case 9: return 7;
        default: return 0;
        }
    }

    std::string MovStyle(const std::string& a_mov, const std::string& a_node) {
        std::string s = a_mov.rfind("MOV ", 0) == 0 ? a_mov.substr(4) : a_mov;
        if (!a_node.empty() && s.size() > a_node.size() && s.compare(0, a_node.size(), a_node) == 0) return s.substr(a_node.size());
        return s.empty() ? std::string("-") : s;
    }

    void AxisAngle(const float a_R[9], float& a_deg, float a_ax[3]) {
        const float c = std::clamp((a_R[0] + a_R[4] + a_R[8] - 1.f) * 0.5f, -1.f, 1.f);
        a_deg = std::acos(c) * 57.2957795f;
        float v[3]{ a_R[7] - a_R[5], a_R[2] - a_R[6], a_R[3] - a_R[1] };
        const float l = std::sqrt(Dot3(v, v));
        if (l > 1e-6f) for (int k = 0; k < 3; ++k) a_ax[k] = v[k] / l;
        else { a_ax[0] = 0.f; a_ax[1] = 0.f; a_ax[2] = 1.f; }
    }

    int FillSkinnedShapes(const std::uint8_t* a_d, std::size_t a_n, std::vector<DiskShape>& a_shapes) {
        auto u32 = [&](std::size_t o) { std::uint32_t v; std::memcpy(&v, a_d + o, 4); return v; };
        auto u16 = [&](std::size_t o) { std::uint16_t v; std::memcpy(&v, a_d + o, 2); return v; };
        auto i32 = [&](std::size_t o) { std::int32_t v; std::memcpy(&v, a_d + o, 4); return v; };
        std::size_t o = 0;
        while (o < a_n && a_d[o] != 0x0A) ++o;
        if (o + 20 > a_n) return 0;
        ++o;
        if (u32(o) != 0x14020007u) return 0;
        o += 4 + 1 + 4;
        const std::uint32_t nblocks = u32(o);
        o += 4;
        if (u32(o) != 100u || nblocks == 0 || nblocks > 65535u) return 0;
        o += 4;
        for (int k = 0; k < 3; ++k) {
            if (o >= a_n) return 0;
            o += 1u + a_d[o];
        }
        if (o + 2 > a_n) return 0;
        const std::uint16_t ntypes = u16(o);
        o += 2;
        std::vector<int> tk(ntypes, 0);
        for (int ti = 0; ti < ntypes; ++ti) {
            if (o + 4 > a_n) return 0;
            const std::uint32_t ln = u32(o);
            o += 4;
            if (ln > 256u || o + ln > a_n) return 0;
            const std::string_view nm(reinterpret_cast<const char*>(a_d + o), ln);
            tk[ti] = (nm == "BSTriShape" || nm == "BSLODTriShape" || nm == "BSMeshLODTriShape" || nm == "BSDynamicTriShape") ? 1
                   : (nm == "NiSkinInstance" || nm == "BSDismemberSkinInstance")                                         ? 2
                   : nm == "NiSkinPartition"                                                                              ? 3
                                                                                                                          : 0;
            o += ln;
        }
        if (o + 6ull * nblocks > a_n) return 0;
        const std::size_t tidx = o;
        o += 2ull * nblocks;
        const std::size_t bsz = o;
        o += 4ull * nblocks;
        if (o + 8 > a_n) return 0;
        const std::uint32_t nstr = u32(o);
        o += 8;
        if (nstr > 65535u) return 0;
        for (std::uint32_t k = 0; k < nstr; ++k) {
            if (o + 4 > a_n) return 0;
            const std::uint32_t ln = u32(o);
            o += 4;
            if (o + ln > a_n) return 0;
            o += ln;
        }
        if (o + 4 > a_n) return 0;
        const std::uint32_t ng = u32(o);
        o += 4 + 4ull * ng;
        if (o > a_n) return 0;
        std::vector<std::size_t> b0(nblocks), bs(nblocks);
        std::vector<int>         bk(nblocks, 0);
        for (std::uint32_t bi = 0; bi < nblocks; ++bi) {
            bs[bi] = u32(bsz + 4ull * bi);
            b0[bi] = o;
            o += bs[bi];
            if (o > a_n) return 0;
            const std::uint16_t ti = u16(tidx + 2ull * bi);
            if (ti >= ntypes) return 0;
            bk[bi] = tk[ti];
        }
        int         filled = 0;
        std::size_t si     = 0;
        for (std::uint32_t bi = 0; bi < nblocks; ++bi) {
            if (bk[bi] != 1) continue;
            const std::size_t k = si++;
            if (k >= a_shapes.size()) break;
            DiskShape& s = a_shapes[k];
            if (!s.xyz.empty() || s.why.rfind("skinned", 0) != 0) continue;
            std::size_t       p   = b0[bi];
            const std::size_t end = b0[bi] + bs[bi];
            if (p + 8 > end) continue;
            p += 4;
            const std::uint32_t nx = u32(p);
            p += 4;
            if (nx > 4096u || p + 4ull * nx + 4 > end) continue;
            p += 4ull * nx + 4;
            p += 4 + 12 + 36 + 4 + 4;
            if (p + 16 + 4 > end) continue;
            p += 16;
            const std::int32_t skin = i32(p);
            if (skin < 0 || static_cast<std::uint32_t>(skin) >= nblocks || bk[static_cast<std::size_t>(skin)] != 2 || bs[static_cast<std::size_t>(skin)] < 8) {
                s.why = "skinned, and no skin instance block found for it";
                continue;
            }
            const std::int32_t part = i32(b0[static_cast<std::size_t>(skin)] + 4);
            if (part < 0 || static_cast<std::uint32_t>(part) >= nblocks || bk[static_cast<std::size_t>(part)] != 3 || bs[static_cast<std::size_t>(part)] < 20) {
                s.why = "skinned, and no skin partition block found for it";
                continue;
            }
            const std::size_t   q   = b0[static_cast<std::size_t>(part)];
            const std::uint32_t dsz = u32(q + 4), vsz = u32(q + 8);
            std::uint64_t desc;
            std::memcpy(&desc, a_d + q + 12, 8);
            const std::uint64_t attrs = (desc >> 44) & 0xFFFull;
            if (!(attrs & 0x1ull) || vsz < 12u || vsz > 256u || dsz == 0u || dsz % vsz != 0u || 20ull + dsz > bs[static_cast<std::size_t>(part)]) {
                s.why = fmt::format("skinned, and its skin partition's vertex data does not add up (data size {}, vertex size {})", dsz, vsz);
                continue;
            }
            const std::uint32_t nv = dsz / vsz;
            if (nv < 3u || nv > 65535u) {
                s.why = fmt::format("skinned, and its skin partition holds {} vertices", nv);
                continue;
            }
            std::vector<float> xyz(static_cast<std::size_t>(nv) * 3u);
            bool               ok = true;
            for (std::uint32_t i = 0; ok && i < nv; ++i) {
                float v[3];
                std::memcpy(v, a_d + q + 20 + static_cast<std::size_t>(i) * vsz, 12);
                ok = std::isfinite(v[0]) && std::isfinite(v[1]) && std::isfinite(v[2]);
                std::memcpy(&xyz[3u * i], v, 12);
            }
            if (!ok) {
                s.why = "skinned, and a vertex of its skin partition is not a number";
                continue;
            }
            s.xyz = std::move(xyz);
            s.nv  = static_cast<int>(nv);
            s.why.clear();
            ++filled;
        }
        return filled;
    }

    static_assert(kToHavok == E::kSkyrimToHavok, "the pure block's metre factor is Engine.h's");

    constexpr const char* kSheathName[4] = { "WeaponSword", "WeaponDagger", "WeaponAxe", "WeaponMace" };

    constexpr const char* kThinKey[4] = { "wpnBoundRSword", "wpnBoundRDagger", "wpnBoundRAxe", "wpnBoundRMace" };
    constexpr int   kComSlot = 11;

    constexpr std::uint32_t kLegsDefault  = (1u << 8) | (1u << 9) | (1u << 10) | (1u << 14) | (1u << 15) | (1u << 16);
    constexpr std::uint32_t kLowLegsDefault = (1u << 9) | (1u << 10) | (1u << 15) | (1u << 16);
    constexpr float         kFriction     = 0.3f;

    constexpr float         kHiddenOfHer  = 0.1f;

    std::uint32_t WordOf(std::uint16_t a_grp) { return kLayerWpn | (kPart << 8) | (static_cast<std::uint32_t>(a_grp) << 16); }
    std::uint32_t AnchorWord(std::uint16_t a_grp) { return E::kLayerNonCollidable | (static_cast<std::uint32_t>(a_grp) << 16); }

    struct Variant {
        void* bhk{ nullptr };
        void* joint{ nullptr };
        float d0[3]{};
        float massKg{ 0.f };
        int   nCaps{ 0 };

        float sR[9]{}, sP[3]{}, tip[3]{};
    };
    struct Rig {
        std::uint32_t                 actorId{ 0 };
        std::string                   actorName;
        int                           cls{ -1 };
        const void*                   root3D{ nullptr };
        std::uintptr_t                model{ 0 };
        RE::NiPointer<RE::NiAVObject> rootHold;
        RE::NiPointer<RE::NiAVObject> sheath, mov, cme;
        RE::NiPointer<RE::NiAVObject> comNode;
        RE::NiPointer<RE::bhkWorld>   world;
        float                         buildScale{ 1.f };
        std::string                   modelPath;
        bool                          prepared{ false };
        Plan                          plan;
        std::string                   srcW, srcS;
        float                         rm0[9]{}, tm0[3]{};
        int                           restHow{ 0 };
        float                         restAng{ 0.f };
        std::uint64_t                 sig{ 0 };
        bool                          sheathed{ true };

        bool                          built{ false }, gaveUp{ false };
        void*                         anchor{ nullptr };
        Variant                       full, scb;
        int                           active{ 0 };
        std::uint16_t                 group{ 0 };
        std::uint32_t                 mask{ 0 };
        SleepState                    sleep;
        float                         lastPos[3]{};
        float                         wrote[12]{};
        bool                          wroteOk{ false };
        bool                          handed{ false };
        int                           overFrames{ 0 }, quietRounds{ 0 };
        std::string                   lastWait;
        bool                          seen{ false };

        float                         swingMax{ 0.f }, offMax{ 0.f }, cbpcDeg{ 0.f }, cbpcU{ 0.f };
        int                           foreign{ 0 }, draws{ 0 }, sheathes{ 0 };
        float                         offAt[3]{}, swingNow{ 0.f }, offNow{ 0.f };

        bool                          builtInWindow{ false };

        const void*                   splitFor{ nullptr };
        std::uint64_t                 splitSig{ 0 };
        void*                         splitLong{ nullptr };
        void*                         splitLongHk{ nullptr };
        void*                         splitHook{ nullptr };
        void*                         splitHookHk{ nullptr };
        bool                          splitOffered{ false }, splitNone{ false };
    };
    std::vector<std::unique_ptr<Rig>> g_rigs;
    int           g_level  = -1;
    std::uint64_t g_frame  = 0;
    std::uint64_t g_leaked = 0;
    std::string   g_jointDefaults;
    std::unordered_map<std::string, std::pair<Plan, std::pair<std::string, std::string>>> g_fit;

    std::atomic<int>           g_live{ 0 };
    std::atomic<std::uint32_t> g_mask[65536]{};
    bool                       g_maskUsed = false;
    std::atomic<std::uint32_t> g_wand{ 9 }, g_head{ 10 };
    std::atomic<std::uint32_t> g_pair[8]{};

    std::atomic<std::uint32_t> g_herPart[65536]{}, g_herCount[65536]{};

    struct DiskFile {
        std::string            why;
        std::vector<DiskShape> shapes;
        std::size_t            bytes{ 0 };
    };
    std::unordered_map<std::string, DiskFile> g_disk;
    int g_filesThisScan = 0, g_filesPerScan = 2;

    std::unordered_map<std::string, std::vector<float>> g_cloud;
    struct ContactSet { std::uint64_t ver{ 0 }, nameKey{ 0 }; std::vector<float> xyz; };
    std::mutex                                    g_contactMx;
    std::unordered_map<std::uint64_t, ContactSet> g_contact;
    std::uint64_t                                 g_contactVer = 0;
    int SheathClassOf(const RE::NiAVObject* a_n) {
        static constexpr const char* kCf[4] = { "WeaponSword", "WeaponDagger", "WeaponMace", "WeaponAxe" };
        const char* nm = a_n && a_n->name.c_str() ? a_n->name.c_str() : "";
        for (int c = 0; c < 4; ++c)
            if (std::strcmp(nm, kCf[c]) == 0) return c;
        return -1;
    }

    struct Job {
        RE::FormID       actorId{ 0 };
        bool             stop{ true };
        std::string      node;
        std::uint64_t    sentFrame{ 0 };
        std::atomic<int> state{ 0 };
    };
    std::vector<std::shared_ptr<Job>> g_jobs;
    std::set<std::pair<RE::FormID, std::string>> g_stopped;
    class JobCallback final : public RE::BSScript::IStackCallbackFunctor {
    public:
        explicit JobCallback(std::shared_ptr<Job> a_job) : _job(std::move(a_job)) {}
        void operator()(RE::BSScript::Variable) override { _job->state.store(2, std::memory_order_release); }
        void SetObject(const RE::BSTSmartPointer<RE::BSScript::Object>&) override {}

    private:
        std::shared_ptr<Job> _job;
    };
    void QueueCbpc(RE::FormID a_actor, const std::string& a_node, bool a_stop) {
        auto j = std::make_shared<Job>();
        j->actorId = a_actor;
        j->stop    = a_stop;
        j->node    = a_node;
        g_jobs.push_back(std::move(j));
        if (a_stop) g_stopped.insert({ a_actor, a_node });
        else g_stopped.erase({ a_actor, a_node });
    }
    bool JobsPendingFor(RE::FormID a_actor) {
        for (auto& j : g_jobs)
            if (j->actorId == a_actor) return true;
        return false;
    }

    bool CbpcInstalled() {
        static int s_known = -1;
        if (s_known >= 0) return s_known == 1;
        auto* vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
        if (!vm) return false;
        RE::BSTSmartPointer<RE::BSScript::ObjectTypeInfo> ti;
        s_known = (vm->GetScriptObjectType1(RE::BSFixedString("CBPCPluginScript"), ti) && ti) ? 1 : 0;
        if (s_known == 0)
            logger::warn("WPN: the Papyrus script 'CBPCPluginScript' is not installed - PPB never calls it (nothing to stop: PPB alone writes "
                         "a weapon's MOV socket)");
        return s_known == 1;
    }
    std::string ActorName(RE::FormID a_id) {
        auto* a = RE::TESForm::LookupByID<RE::Actor>(a_id);
        return a && a->GetName() ? std::string(a->GetName()) : std::string("?");
    }
    void PumpJobs() {
        if (g_jobs.empty()) return;
        auto* vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
        std::unordered_set<RE::FormID> busy;
        for (auto it = g_jobs.begin(); it != g_jobs.end();) {
            auto& j = **it;
            if (busy.count(j.actorId)) { ++it; continue; }
            const int   st   = j.state.load(std::memory_order_acquire);
            const char* what = j.stop ? "StopPhysics" : "StartPhysics";
            bool        done = false;
            if (st == 0) {
                auto* actor = RE::TESForm::LookupByID<RE::Actor>(j.actorId);
                if (!actor || !vm) {
                    logger::info("WPN CBPC {:08X}: {}('{}') not sent - {}", j.actorId, what, j.node, actor ? "no Papyrus VM" : "she is gone");
                    done = true;
                } else if (!CbpcInstalled()) {
                    done = true;
                } else {
                    RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> cb(new JobCallback(*it));
                    j.state.store(1, std::memory_order_release);
                    j.sentFrame = g_frame;
                    auto* args = RE::MakeFunctionArguments(static_cast<RE::Actor*>(actor), RE::BSFixedString(j.node.c_str()));
                    if (!vm->DispatchStaticCall("CBPCPluginScript", what, args, cb)) {
                        logger::warn("WPN CBPC {:08X} '{}': CBPCPluginScript.{}('{}') could not be called", j.actorId,
                                     actor->GetName() ? actor->GetName() : "?", what, j.node);
                        done = true;
                    }
                }
            } else if (st >= 2) {
                logger::info("WPN CBPC {:08X} '{}': {}('{}') done - CBPC {} this socket on her", j.actorId, ActorName(j.actorId), what, j.node,
                             j.stop ? "no longer moves" : "moves again");
                done = true;
            } else if (g_frame - j.sentFrame > 900) {
                logger::warn("WPN CBPC {:08X}: {}('{}') never answered (900 frames) - dropped", j.actorId, what, j.node);
                done = true;
            }
            if (done) it = g_jobs.erase(it);
            else { busy.insert(j.actorId); ++it; }
        }
    }

    void HmdPos(float a_out[3]) {
        a_out[0] = a_out[1] = a_out[2] = 0.f;
        auto* pl = RE::PlayerCharacter::GetSingleton();
        auto* vr = pl ? pl->GetVRNodeData() : nullptr;
        if (auto* hmd = vr ? vr->UprightHmdNode.get() : nullptr) {
            a_out[0] = hmd->world.translate.x; a_out[1] = hmd->world.translate.y; a_out[2] = hmd->world.translate.z;
        } else if (pl) {
            const auto pp = pl->GetPosition();
            a_out[0] = pp.x; a_out[1] = pp.y; a_out[2] = pp.z + 120.f;
        }
    }
    float Dist3(const float a[3], const float b[3]) {
        const float d[3] = { a[0] - b[0], a[1] - b[1], a[2] - b[2] };
        return std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    }
    bool IsInside(const RE::NiAVObject* a_obj, const void* a_root) {
        for (auto* p = a_obj; p; p = p->parent)
            if (p == a_root) return true;
        return false;
    }
    bool StartsWith(const RE::NiAVObject* a_o, const char* a_pre) {
        const char* n = a_o ? a_o->name.c_str() : nullptr;
        return n && std::strncmp(n, a_pre, std::strlen(a_pre)) == 0;
    }
    std::uint32_t WordOfHk(const void* a_hk) {
        return a_hk ? static_cast<const RE::hkpRigidBody*>(a_hk)->collidable.broadPhaseHandle.collisionFilterInfo.filter : 0u;
    }
    std::uint32_t WordOfNode(RE::NiAVObject* a_node) {
        auto* col = a_node ? a_node->collisionObject.get() : nullptr;
        auto* ni  = col ? col->AsBhkNiCollisionObject() : nullptr;
        auto* wo  = ni ? ni->body.get() : nullptr;
        return WordOfHk(wo ? E::HkOf(wo) : nullptr);
    }
    void PerpOf(const float a_t[3], float a_out[3]) {
        const float ref[3] = { std::abs(a_t[0]) < 0.9f ? 1.f : 0.f, 0.f, std::abs(a_t[0]) < 0.9f ? 0.f : 1.f };
        const float d = Dot3(ref, a_t);
        float p[3] = { ref[0] - d * a_t[0], ref[1] - d * a_t[1], ref[2] - d * a_t[2] };
        const float n = std::sqrt(Dot3(p, p));
        for (int k = 0; k < 3; ++k) a_out[k] = n > 1e-6f ? p[k] / n : (k == 2 ? 1.f : 0.f);
    }

    bool BakedCom(RE::Actor* a_actor, std::uint32_t& a_word) {
        auto* hk = static_cast<RE::hkpRigidBody*>(GrabDiag::SlotBodyRaw(a_actor, kComSlot, false));
        auto* col = hk ? hk->GetCollidableRW() : nullptr;
        const RE::hkpShape* sh = col ? col->shape : nullptr;
        if (!sh || sh->type != RE::hkpShapeType::kList) return false;
        a_word = WordOfHk(hk);
        const std::uint32_t layer = a_word & 0x7Fu;
        return (layer == 8 || layer == 32 || layer == 33) && (a_word >> 16) != 0;
    }

    std::uint32_t PartsOf(RE::Actor* a_actor, std::uint16_t a_grp, int a_legsLvl, int a_cls, std::string& a_how) {
        auto partOf = [&](int a_slot, bool a_left, int& a_got) -> std::uint32_t {
            const std::uint32_t w = WordOfHk(GrabDiag::SlotBodyRaw(a_actor, a_slot, a_left));
            const std::uint32_t layer = w & 0x7Fu;
            if (!w || !(layer == 8 || layer == 32 || layer == 33) || (w >> 16) != a_grp) return 0u;
            ++a_got;
            return 1u << ((w >> 8) & 0x1Fu);
        };
        int gl = 0;
        std::uint32_t legs = 0, low = 0;
        for (int s = 0; s < 2; ++s) {
            const std::uint32_t lo = partOf(9, s == 1, gl) | partOf(10, s == 1, gl);
            legs |= partOf(8, s == 1, gl) | lo;
            low |= lo;
        }
        if (gl < 6) { legs = kLegsDefault; low = kLowLegsDefault; }
        if (a_legsLvl == 3) {
            a_how = fmt::format("all of her but her calves and feet - calves + feet {} ({}, they MEET it: wpnOwnLegs 3), her thighs pass through it",
                                low, gl == 6 ? "hers" : "default");
            return ~low;
        }
        const bool meet = a_legsLvl == 1 || (a_legsLvl == 2 && a_cls != 2);
        a_how = meet ? fmt::format("all of her but her legs - legs {} ({}, they MEET it: wpnOwnLegs {})", legs, gl == 6 ? "hers" : "default", a_legsLvl)
                     : fmt::format("all of her - her legs pass through it too (wpnOwnLegs {}{})", a_legsLvl, a_legsLvl == 2 ? ": a war axe" : "");
        return meet ? ~legs : 0xFFFFFFFFu;
    }

    std::string ScaleChainText(const RE::NiAVObject* a_node, const RE::NiAVObject* a_root, float& a_of) {
        const float herS = a_root && a_root->world.scale > 1e-6f ? a_root->world.scale : 1.f;
        a_of = a_node ? a_node->world.scale / herS : 0.f;
        std::string s;
        int depth = 0;
        for (const RE::NiAVObject* o = a_node; o && o != a_root && depth < 64; o = o->parent, ++depth)
            if (std::fabs(o->local.scale - 1.f) > 0.001f)
                s += fmt::format("{}'{}' x{:.4f}", s.empty() ? "" : ", ", o->name.c_str() ? o->name.c_str() : "?", o->local.scale);
        return s.empty() ? std::string("no node on its chain is scaled") : "scaled on its chain: " + s;
    }

    struct Xf { float R[9]{ 1.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 1.f }; float t[3]{}; float s{ 1.f }; };
    Xf LocalOf(const RE::NiAVObject* a_o) {
        Xf x;
        E::RotFromNi(a_o->local.rotate, x.R);
        x.t[0] = a_o->local.translate.x; x.t[1] = a_o->local.translate.y; x.t[2] = a_o->local.translate.z;
        x.s = a_o->local.scale;
        return x;
    }
    Xf Compose(const Xf& a, const Xf& b) {
        Xf o;
        MulR(a.R, b.R, o.R);
        float rb[3];
        MulV(a.R, b.t, rb);
        for (int k = 0; k < 3; ++k) o.t[k] = a.s * rb[k] + a.t[k];
        o.s = a.s * b.s;
        return o;
    }
    void Apply(const Xf& x, const float p[3], float o[3]) {
        float r[3];
        MulV(x.R, p, r);
        for (int k = 0; k < 3; ++k) o[k] = x.s * r[k] + x.t[k];
    }

    bool ChainTo(const RE::NiAVObject* a_obj, const RE::NiAVObject* a_top, Xf& a_out) {
        Xf acc;
        int depth = 0;
        const RE::NiAVObject* o = a_obj;
        for (; o && o != a_top; o = o->parent) {
            acc = Compose(LocalOf(o), acc);
            if (++depth > 64) return false;
        }
        a_out = acc;
        return o == a_top;
    }
    float HalfToFloat(std::uint16_t h) {
        const std::uint32_t s = (h & 0x8000u) << 16;
        std::uint32_t e = (h >> 10) & 0x1Fu, m = h & 0x3FFu, f;
        if (e == 0) {
            if (!m) f = s;
            else { e = 113; while (!(m & 0x400u)) { m <<= 1; --e; } m &= 0x3FFu; f = s | (e << 23) | (m << 13); }
        } else if (e == 31) f = s | 0x7F800000u | (m << 13);
        else f = s | ((e + 112u) << 23) | (m << 13);
        float out;
        std::memcpy(&out, &f, 4);
        return out;
    }
    bool ExtentReadable(const void* a_base, std::size_t a_bytes) {
        if (!a_base || a_bytes == 0) return false;
        auto addr = reinterpret_cast<const std::uint8_t*>(a_base);
        std::size_t covered = 0;
        while (covered < a_bytes) {
            MEMORY_BASIC_INFORMATION mbi{};
            if (::VirtualQuery(addr + covered, &mbi, sizeof(mbi)) != sizeof(mbi)) return false;
            if (mbi.State != MEM_COMMIT) return false;
            constexpr DWORD kNoRead = PAGE_NOACCESS | PAGE_GUARD;
            if (mbi.Protect == 0 || (mbi.Protect & kNoRead)) return false;
            const auto regionEnd = reinterpret_cast<const std::uint8_t*>(mbi.BaseAddress) + mbi.RegionSize;
            const std::size_t adv = static_cast<std::size_t>(regionEnd - (addr + covered));
            if (adv == 0) return false;
            covered += adv;
        }
        return true;
    }

    int ReadVerts(RE::BSGeometry* a_g, std::vector<float>& a_out) {
        a_out.clear();
        if (a_g->GetType().get() != RE::BSGeometry::Type::kTriShape) return 1;
        auto& gr = a_g->GetGeometryRuntimeData();
        if (gr.skinInstance) return 2;
        auto* rd = gr.rendererData;
        if (!rd) return 3;
        if (!rd->rawVertexData) return 4;
        const std::uint32_t vc = static_cast<RE::BSTriShape*>(a_g)->GetTrishapeRuntimeData().vertexCount;
        if (vc < 3 || vc > 65535) return 5;
        const int  strides[2] = { static_cast<int>(rd->vertexDesc.GetSize()), static_cast<int>(gr.vertexDesc.GetSize()) };
        const bool declHalf   = !rd->vertexDesc.HasFlag(RE::BSGraphics::Vertex::VF_FULLPREC);
        int why = 6;
        for (int si = 0; si < 2; ++si) {
            const int st = strides[si];
            if (st <= 0 || st > 96 || (si == 1 && st == strides[0])) continue;
            if (!ExtentReadable(rd->rawVertexData, static_cast<std::size_t>(vc) * static_cast<std::size_t>(st))) continue;
            why = 7;
            for (int hp = 0; hp < 2; ++hp) {
                const bool half = hp == 0 ? declHalf : !declHalf;
                if (st < (half ? 6 : 12)) continue;
                a_out.resize(static_cast<std::size_t>(vc) * 3u);
                float lo[3] = { 1e30f, 1e30f, 1e30f }, hi[3] = { -1e30f, -1e30f, -1e30f };
                bool  ok = true;
                for (std::uint32_t i = 0; ok && i < vc; ++i) {
                    const std::uint8_t* p = rd->rawVertexData + static_cast<std::size_t>(i) * static_cast<std::size_t>(st);
                    float v[3];
                    if (half) {
                        std::uint16_t h[3];
                        std::memcpy(h, p, sizeof(h));
                        v[0] = HalfToFloat(h[0]); v[1] = HalfToFloat(h[1]); v[2] = HalfToFloat(h[2]);
                    } else std::memcpy(v, p, sizeof(v));
                    for (int k = 0; k < 3; ++k) {
                        if (!std::isfinite(v[k]) || v[k] < -500.f || v[k] > 500.f) { ok = false; break; }
                        lo[k] = (std::min)(lo[k], v[k]);
                        hi[k] = (std::max)(hi[k], v[k]);
                        a_out[3u * i + static_cast<std::uint32_t>(k)] = v[k];
                    }
                }
                if (ok) {
                    if ((std::max)({ hi[0] - lo[0], hi[1] - lo[1], hi[2] - lo[2] }) > 0.5f) return 0;
                    why = 8;
                }
            }
        }
        a_out.clear();
        return why;
    }
    template <class F>
    void WalkShapes(RE::NiAVObject* a_obj, int a_depth, F&& a_fn) {
        if (!a_obj || a_depth > 40) return;
        if (auto* g = a_obj->AsGeometry()) { a_fn(g); return; }
        if (auto* n = a_obj->AsNode())
            for (auto& c : n->GetChildren())
                if (c) WalkShapes(c.get(), a_depth + 1, a_fn);
    }

    DiskFile ReadDiskFile(const std::string& a_modelPath) {
        DiskFile f;
        std::string path = a_modelPath;
        if (!(path.size() > 7 && (_strnicmp(path.c_str(), "meshes\\", 7) == 0 || _strnicmp(path.c_str(), "meshes/", 7) == 0))) path = "meshes\\" + path;
        RE::BSResourceNiBinaryStream in(path);
        if (!in.good()) { f.why = "not found (loose and BSA)"; return f; }
        std::vector<std::uint8_t> buf, chunk(65536);
        for (;;) {
            const std::uint32_t before = in.tell();
            const bool          ok     = in.read(chunk.data(), static_cast<std::uint32_t>(chunk.size()));
            const std::uint32_t got    = in.tell() - before;
            if (got) buf.insert(buf.end(), chunk.begin(), chunk.begin() + static_cast<std::ptrdiff_t>(got));
            if (!ok || got == 0) break;
        }
        f.bytes = buf.size();
        f.why   = ParseNifShapes(buf.data(), buf.size(), f.shapes);
        if (PpbBreast::Tuning::Get().log >= 1.f) {
            int nRead = 0;
            for (const auto& s : f.shapes) nRead += s.xyz.empty() ? 0 : 1;
            logger::info("WPN FILE '{}': {} bytes, {} shape block(s), {} with vertices{}", path, f.bytes, f.shapes.size(), nRead,
                         f.why.empty() ? std::string() : " - NOT walked: " + f.why);
        }
        return f;
    }

    void Collect(RE::NiAVObject* a_piece, const RE::NiAVObject* a_top, const float a_axis[3], std::vector<float>& a_out, ReadCount& a_c,
                 const DiskFile* a_disk, std::vector<float>* a_edge = nullptr) {
        std::vector<float> loc;
        WalkShapes(a_piece, 0, [&](RE::BSGeometry* g) {
            if (!g->GetGeometryRuntimeData().shaderProperty.get()) return;
            Xf x;
            if (g != a_top && !ChainTo(g, a_top, x)) return;
            const int rv = ReadVerts(g, loc);

            if (rv != 0) ++a_c.rv[rv];
            const auto& b = g->GetModelData().modelBound;
            int dk = 0;
            if (!a_disk) dk = 1;
            else if (!a_disk->why.empty()) dk = 2;
            else {
                const char* nm = g->name.c_str() ? g->name.c_str() : "";
                auto sameBound = [&](const DiskShape& s) {
                    return std::fabs(s.bound[0] - b.center.x) <= 0.01f && std::fabs(s.bound[1] - b.center.y) <= 0.01f &&
                           std::fabs(s.bound[2] - b.center.z) <= 0.01f && std::fabs(s.bound[3] - b.radius) <= 0.01f;
                };
                const DiskShape* ds = nullptr;
                bool             byBound = false;
                for (const auto& s : a_disk->shapes)
                    if (_stricmp(s.name.c_str(), nm) == 0 && sameBound(s)) { ds = &s; break; }
                if (!ds)
                    for (const auto& s : a_disk->shapes)
                        if (sameBound(s)) { ds = &s; byBound = true; break; }
                if (!ds) dk = 3;
                else if (ds->xyz.empty()) dk = 4;
                else {
                    const std::size_t at = a_out.size();
                    bool              in = true;
                    for (std::size_t i = 0; in && i + 2 < ds->xyz.size(); i += 3) {
                        float o[3];
                        Apply(x, &ds->xyz[i], o);
                        for (const float v : o) in = in && std::isfinite(v) && v >= -500.f && v <= 500.f;
                        if (in) a_out.insert(a_out.end(), { o[0], o[1], o[2] });
                    }
                    if (in) {
                        ++a_c.disk;
                        a_c.byBound += byBound ? 1 : 0;
                        a_c.cpuNotTaken += rv == 0 ? 1 : 0;
                        if (a_edge && !ds->tri.empty()) EdgeSamples(a_out.data() + at, ds->xyz.size() / 3, ds->tri, kEdgeStepU, *a_edge);
                        return;
                    }
                    a_out.resize(at);
                    dk = 5;
                }
            }
            if (rv == 0) {
                for (std::size_t i = 0; i + 2 < loc.size(); i += 3) {
                    float o[3];
                    Apply(x, &loc[i], o);
                    a_out.insert(a_out.end(), { o[0], o[1], o[2] });
                }
                ++a_c.cpu;
                return;
            }
            ++a_c.dk[dk];
            if (dk == 2 && a_c.fileWhy.empty()) a_c.fileWhy = a_disk->why;
            const float c[3] = { b.center.x, b.center.y, b.center.z };
            float cN[3];
            Apply(x, c, cN);
            const float r = b.radius * x.s;
            if (!(r > 0.f) || !std::isfinite(r)) return;
            for (const float k : { -1.f, -0.5f, 0.5f, 1.f })
                a_out.insert(a_out.end(), { cN[0] + k * r * a_axis[0], cN[1] + k * r * a_axis[1], cN[2] + k * r * a_axis[2] });
            ++a_c.bound;
        });
    }

    std::uint64_t BuildSig() {
        std::uint64_t h = 1469598103934665603ull;
        auto mix = [&h](float v) { std::uint32_t b = 0; std::memcpy(&b, &v, sizeof(b)); h ^= b; h *= 1099511628211ull; };
        for (int c = 0; c < 4; ++c) mix(ObjectHold::WpnMassKg(c));
        mix(ObjectHold::WpnMassScbKg());
        mix(ObjectHold::WpnConeRad());
        mix(ObjectHold::WpnTwistRad());
        mix(ObjectHold::WpnHiltRU());
        mix(static_cast<float>(ObjectHold::WpnOwnLegsLevel()));
        for (int c = 0; c < 4; ++c) mix(ObjectHold::WpnBoundRU(c));
        return h;
    }

    void Wait(Rig& r, const std::string& a_why) {
        if (a_why == r.lastWait) return;
        r.lastWait = a_why;
        if (PpbBreast::Tuning::Get().log >= 1.f) logger::info("WPN WAIT {:08X} '{}' {}: {}", r.actorId, r.actorName, kClassName[r.cls], a_why);
    }
    bool Prepare(Rig& r, RE::NiAVObject* a_root, RE::NiAVObject* a_model, std::string& a_why) {
        static const RE::BSFixedString s_scb("Scb");
        static const std::array<RE::BSFixedString, 4> s_sheath = { RE::BSFixedString(kSheathName[0]), RE::BSFixedString(kSheathName[1]),
                                                                   RE::BSFixedString(kSheathName[2]), RE::BSFixedString(kSheathName[3]) };

        RE::NiAVObject* N = nullptr;
        RE::NiAVObject* par = a_model->parent;
        for (int c = 0; c < 4 && !N; ++c)
            if (par && par->name == s_sheath[c]) N = par;
        if (!N) {
            RE::NiAVObject* cand = a_root->GetObjectByName(s_sheath[r.cls]);
            if (auto* cn = cand ? cand->AsNode() : nullptr)
                for (auto& ch : cn->GetChildren())
                    if (ch && ch->name == s_scb) { N = cand; break; }
            if (!N) {
                a_why = fmt::format("her {} hangs under '{}' (drawn, or another node) and leaves nothing on a hip node - looked at again at the next "
                                    "scan", kClassName[r.cls], par && par->name.c_str() ? par->name.c_str() : "?");
                return false;
            }
        }

        RE::NiAVObject* mov = nullptr;
        RE::NiAVObject* p = N->parent;
        for (int k = 0; p && k < 8; ++k, p = p->parent)
            if (StartsWith(p, "MOV ")) { mov = p; break; }
        if (!mov) {
            a_why = fmt::format("no `MOV ` socket above '{}' (not an XP32 weapon chain: a werewolf or another skeleton) - CBPC as today", N->name.c_str());
            return false;
        }
        RE::NiAVObject* cme = mov->parent;
        if (!cme || !StartsWith(cme, "CME Weapon")) {
            a_why = fmt::format("'{}' hangs under '{}', not a `CME Weapon` node - CBPC as today", mov->name.c_str(),
                                cme && cme->name.c_str() ? cme->name.c_str() : "nothing");
            return false;
        }
        RE::NiAVObject* scb = nullptr;
        if (auto* nn = N->AsNode())
            for (auto& ch : nn->GetChildren())
                if (ch && ch->name == s_scb) { scb = ch.get(); break; }

        const std::string key = r.modelPath + (scb ? "#scb" : "#-");
        auto it = g_fit.find(r.modelPath.empty() ? std::string() : key);
        if (r.modelPath.empty() || it == g_fit.end()) {

            const DiskFile* df = nullptr;
            if (!r.modelPath.empty()) {
                std::string low = r.modelPath;
                for (char& ch : low) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
                auto dit = g_disk.find(low);
                if (dit == g_disk.end()) {
                    if (g_filesThisScan >= g_filesPerScan) {
                        a_why = fmt::format("her weapon's file is read at a later scan ({} new file(s) per scan: sbBuildsPerScan, the breast's spread)",
                                            g_filesPerScan);
                        return false;
                    }
                    ++g_filesThisScan;
                    dit = g_disk.emplace(low, ReadDiskFile(r.modelPath)).first;
                }
                df = &dit->second;
            }
            const float yAxis[3] = { 0.f, 1.f, 0.f };
            std::vector<float> mv, sv, mvE, svE;
            ReadCount cW, cS;
            Collect(a_model, a_model, yAxis, mv, cW, df, &mvE);
            if (scb) Collect(scb, N, yAxis, sv, cS, df, &svE);

            const bool realW = cW.bound == 0 && cW.cpu + cW.disk > 0, realS = cS.bound == 0 && cS.cpu + cS.disk > 0;
            Plan pl = PlanWeapon(mv, sv, realW, realS, &mvE, &svE);

            if (!r.modelPath.empty() && realW) {
                std::vector<float> all(mv);
                if (scb && realS && r.cls <= 1) all.insert(all.end(), sv.begin(), sv.end());
                const std::size_t np = all.size() / 3, step = (np + kContactMax - 1) / kContactMax;
                std::vector<float> th;
                for (std::size_t i = 0; step && i < np; i += step) th.insert(th.end(), { all[3 * i], all[3 * i + 1], all[3 * i + 2] });
                g_cloud[key] = std::move(th);
            }
            auto val = std::make_pair(pl, std::make_pair(SrcText(cW), scb ? SrcText(cS) : std::string("none")));
            if (!r.modelPath.empty()) it = g_fit.emplace(key, std::move(val)).first;
            else { r.plan = val.first; r.srcW = val.second.first; r.srcS = val.second.second; }
        }
        if (it != g_fit.end()) { r.plan = it->second.first; r.srcW = it->second.second.first; r.srcS = it->second.second.second; }
        if (r.plan.verdict == 0) { a_why = "no readable shape on her weapon model (WPN MEASURE says why) - CBPC as today"; return false; }

        float Rl[9];
        E::RotFromNi(mov->local.rotate, Rl);
        r.tm0[0] = mov->local.translate.x; r.tm0[1] = mov->local.translate.y; r.tm0[2] = mov->local.translate.z;
        r.restHow = RestOfMov(r.tm0, Rl, r.rm0, r.restAng);
        if (r.restHow != 1) std::memcpy(r.rm0, Rl, sizeof(Rl));
        r.sheath.reset(N);
        r.mov.reset(mov);
        r.cme.reset(cme);
        r.sheathed = par == N;
        r.prepared = true;
        r.lastWait.clear();

        {
            const int cf  = SheathClassOf(N);
            const auto cit = g_cloud.find(r.modelPath.empty() ? std::string() : key);
            Xf toMov;
            if (cf >= 0 && cit != g_cloud.end() && ChainTo(N, mov, toMov)) {
                Xf rest;
                std::memcpy(rest.R, r.rm0, sizeof(rest.R));
                std::memcpy(rest.t, r.tm0, sizeof(rest.t));
                rest.s = mov->local.scale;
                const Xf toCme = Compose(rest, toMov);
                ContactSet cs;
                cs.nameKey = ContactNameKey(a_model->name.c_str());
                cs.xyz.resize(cit->second.size());
                for (std::size_t i = 0; i + 2 < cit->second.size(); i += 3) Apply(toCme, &cit->second[i], &cs.xyz[i]);
                std::lock_guard<std::mutex> lk(g_contactMx);
                cs.ver = ++g_contactVer;
                g_contact[(static_cast<std::uint64_t>(r.actorId) << 2) | static_cast<std::uint64_t>(cf)] = std::move(cs);
            }
        }
        if (PpbBreast::Tuning::Get().log >= 1.f)
        {
            float of = 1.f;
            const std::string chain = ScaleChainText(N, a_root, of);
            logger::info("WPN MEASURE {:08X} '{}' {} '{}' on '{}' (MOV '{}', CME '{}'): {} | {} | drawn at {:.4f} of her size ({}) | MOV rest: {}",
                         r.actorId, r.actorName, kClassName[r.cls], r.modelPath, N->name.c_str(), mov->name.c_str(), cme->name.c_str(),
                         PlanText(r.plan, ObjectHold::WpnBoundRU(r.cls), ObjectHold::WpnHiltRU(), kThinKey[r.cls], r.srcW.c_str(), r.srcS.c_str()),
                         r.sheathed ? "sheathed now" : "drawn now", of, chain,
                         r.restHow == 1 ? fmt::format("the skeleton file's rotation (her live one {:.1f} deg from it: CBPC's swing now)", r.restAng)
                         : r.restHow == 0 ? std::string("its translation is no skeleton table entry - her live rotation is taken (CBPC may be mid-swing)")
                                          : fmt::format("her live rotation is {:.1f} deg from the skeleton table's - the live one is taken", r.restAng));
        }
        return true;
    }
    void WriteRest(Rig& r) {
        auto* m = r.mov.get();
        if (!m) return;
        m->local.translate = RE::NiPoint3(r.tm0[0], r.tm0[1], r.tm0[2]);
        E::NiFromRot(r.rm0, m->local.rotate);
        std::memcpy(r.wrote, r.rm0, sizeof(r.rm0));
        std::memcpy(r.wrote + 9, r.tm0, sizeof(r.tm0));
        r.wroteOk = true;
        RE::NiUpdateData ud{};
        m->UpdateDownwardPass(ud, 0);
    }
    void Retire(Rig& r) {
        if (!FrameLanes::HeldListOn()) return;
        FrameLanes::HeldTree t;
        t.root = std::move(r.rootHold);
        t.Take(r.sheath);
        t.Take(r.mov);
        t.Take(r.cme);
        t.Take(r.comNode);
        if (!t.Empty()) FrameLanes::DeferRelease(std::move(t));
    }

    void RestPose(const Rig& r, const Variant& v, float a_P[3], float a_q[4]) {
        float NR[9];
        E::RotFromNi(r.cme->world.rotate, NR);
        E::QuatFromRot(NR, a_q);
        float o[3];
        MulV(NR, v.d0, o);
        const auto& t = r.cme->world.translate;
        a_P[0] = t.x * kToHavok + o[0]; a_P[1] = t.y * kToHavok + o[1]; a_P[2] = t.z * kToHavok + o[2];
    }
    Variant* VariantOf(Rig& r, int a_v) { return a_v == 1 ? &r.full : (a_v == 2 ? &r.scb : nullptr); }
    int WantVariant(const Rig& r) { return r.sheathed ? 1 : (r.plan.verdict == 1 ? 2 : 0); }

    void Down(Rig& r, const char* a_why, bool a_keepHandOver) {
        std::size_t n = 0;
        if (r.built && r.world) {
            E::WorldWriteLock lock(r.world.get());
            for (Variant* v : { &r.full, &r.scb }) {
                if (v->joint) { E::DestroyJointLocked(v->joint, v->bhk, r.anchor); v->joint = nullptr; }
                if (v->bhk) { E::RemoveBodyLocked(v->bhk, r.world.get()); ++n; }
                v->bhk = nullptr;
            }
            if (r.anchor) { E::RemoveBodyLocked(r.anchor, r.world.get()); ++n; }
            r.anchor = nullptr;
        }
        const bool was = r.built;
        if (was) {
            g_leaked += n;
            if (r.group) {
                g_mask[r.group].store(0u, std::memory_order_relaxed);
                g_herPart[r.group].store(0u, std::memory_order_relaxed);
                g_herCount[r.group].store(0u, std::memory_order_relaxed);
            }
            g_live.fetch_sub(1, std::memory_order_relaxed);
            if (r.handed || r.active != 0) WriteRest(r);
        }
        const bool gaveBack = !a_keepHandOver && r.handed;
        if (gaveBack) { QueueCbpc(r.actorId, std::string(r.mov ? r.mov->name.c_str() : ""), false); r.handed = false; }
        if (was && PpbBreast::Tuning::Get().log >= 1.f)
            logger::info("WPN DOWN {:08X} '{}' {}: {} ({} bodies out of the world; {} left unfreed on purpose so far){}", r.actorId, r.actorName,
                         kClassName[r.cls], a_why, n, g_leaked,
                         gaveBack ? fmt::format(" - CBPC gets '{}' back (StartPhysics; its socket at rest first)", r.mov ? r.mov->name.c_str() : "?")
                                  : (r.handed ? std::string(" - CBPC stays off it (rebuilt at once)") : std::string()));
        r.built = false;
        r.active = 0;
        r.sleep = SleepState{};
        r.overFrames = r.quietRounds = 0;
        r.full = Variant{};
        r.scb  = Variant{};
    }

    bool HiddenWhy(const Rig& r, RE::Actor* a_actor, std::string& a_why) {
        float drawnOf = 1.f;
        const std::string chain = ScaleChainText(r.sheath.get(), a_actor->Get3D(false), drawnOf);
        if (drawnOf >= kHiddenOfHer) return false;
        a_why = fmt::format("her {} is drawn at {:.2f} % of her size ({}): hidden by another mod - not built, CBPC as today", kClassName[r.cls],
                            drawnOf * 100.f, chain);
        return true;
    }
    bool Build(Rig& r, RE::Actor* a_actor, std::string& a_why) {
        float drawnOf = 1.f;
        const std::string scaleChain = ScaleChainText(r.sheath.get(), a_actor->Get3D(false), drawnOf);
        auto* cell = a_actor->GetParentCell();
        RE::bhkWorld* world = cell ? cell->GetbhkWorld() : nullptr;
        if (!world) { a_why = "she is in no physics world"; return false; }
        std::uint32_t comWord = 0;
        if (!BakedCom(a_actor, comWord)) { a_why = "her COM ragdoll body is not PPB's list now (her 3D mid-load?)"; return false; }
        const auto grp = static_cast<std::uint16_t>(comWord >> 16);
        std::string partsHow;
        const int legsLvl = ObjectHold::WpnOwnLegsLevel();
        const std::uint32_t mask = PartsOf(a_actor, grp, legsLvl, r.cls, partsHow);

        float tiltDeg = 0.f, tiltU = 0.f;
        {
            float Rl[9];
            E::RotFromNi(r.mov->local.rotate, Rl);
            tiltDeg = AngleDeg(Rl, r.rm0);
            const auto& t = r.mov->local.translate;
            const float dt3[3] = { t.x - r.tm0[0], t.y - r.tm0[1], t.z - r.tm0[2] };
            tiltU = std::sqrt(Dot3(dt3, dt3));
        }
        WriteRest(r);
        const float k = kToHavok;

        float RC[9], RN[9], qC[4];
        E::RotFromNi(r.cme->world.rotate, RC);
        E::RotFromNi(r.sheath->world.rotate, RN);
        E::QuatFromRot(RC, qC);
        const float tC[3] = { r.cme->world.translate.x, r.cme->world.translate.y, r.cme->world.translate.z };
        const float tN[3] = { r.sheath->world.translate.x, r.sheath->world.translate.y, r.sheath->world.translate.z };
        const float sN = r.sheath->world.scale;
        const float hiltR = ObjectHold::WpnHiltRU();

        static_assert(kMaxCaps <= E::kMaxListChildren, "a weapon body's capsules fit ONE bhkListShape (Engine.h)");
        const float thinR = ObjectHold::WpnBoundRU(r.cls);
        Cap capsF[kMaxCaps], capsS[kMaxCaps];
        const int nF = CapsOf(r.plan, 1, thinR, hiltR, capsF, kMaxCaps);
        const int nS = r.plan.verdict == 1 ? CapsOf(r.plan, 2, thinR, hiltR, capsS, kMaxCaps) : 0;
        if (nF < 1) { a_why = "her weapon's plan gives no capsule"; return false; }

        float axW[3];
        MulV(RN, r.plan.w.axis, axW);

        struct Geo { float a[kMaxCaps][3]{}, b[kMaxCaps][3]{}, rM[kMaxCaps]{}; float com[3]{}; float spanU{ 0.f }, rU{ 0.f }, lenU{ 0.f }; };
        auto geoOf = [&](const Cap* a_c, int a_n, Geo& g) {
            float aw[kMaxCaps][3], bw[kMaxCaps][3], wsum = 0.f, acc[3]{}, lo = 1e30f, hi = -1e30f;
            for (int i = 0; i < a_n; ++i) {
                float ta[3], tb[3];
                MulV(RN, a_c[i].a, ta);
                MulV(RN, a_c[i].b, tb);
                for (int q = 0; q < 3; ++q) { aw[i][q] = sN * ta[q] + tN[q]; bw[i][q] = sN * tb[q] + tN[q]; }
                const float d[3] = { bw[i][0] - aw[i][0], bw[i][1] - aw[i][1], bw[i][2] - aw[i][2] };
                const float L = std::sqrt(Dot3(d, d)) + 2.f * a_c[i].r * sN;
                for (int q = 0; q < 3; ++q) acc[q] += L * 0.5f * (aw[i][q] + bw[i][q]);
                wsum += L;
                g.rU = (std::max)(g.rU, a_c[i].r * sN);
                lo = (std::min)({ lo, Dot3(aw[i], axW), Dot3(bw[i], axW) });
                hi = (std::max)({ hi, Dot3(aw[i], axW), Dot3(bw[i], axW) });
            }
            g.spanU = (hi - lo) + 2.f * g.rU;
            g.lenU  = wsum;
            for (int q = 0; q < 3; ++q) g.com[q] = acc[q] / (wsum > 1e-6f ? wsum : 1.f);
            for (int i = 0; i < a_n; ++i) {
                const float da[3] = { (aw[i][0] - g.com[0]) * k, (aw[i][1] - g.com[1]) * k, (aw[i][2] - g.com[2]) * k };
                const float db[3] = { (bw[i][0] - g.com[0]) * k, (bw[i][1] - g.com[1]) * k, (bw[i][2] - g.com[2]) * k };
                E::MulVecT(RC, da, g.a[i]);
                E::MulVecT(RC, db, g.b[i]);
                g.rM[i] = a_c[i].r * sN * k;
            }
        };
        Geo gF, gS;
        geoOf(capsF, nF, gF);
        if (nS) geoOf(capsS, nS, gS);
        const float mF = ObjectHold::WpnMassKg(r.cls), mS = ObjectHold::WpnMassScbKg();
        const std::uint32_t word = WordOf(grp), aword = AnchorWord(grp);
        auto descOf = [&](const Geo& g, int a_n, float a_m, E::BodyDesc& d, float exA[][3], float exB[][3], float exR[]) {
            d.posM[0] = g.com[0] * k; d.posM[1] = g.com[1] * k; d.posM[2] = g.com[2] * k;
            std::memcpy(d.quat, qC, sizeof(qC));
            d.customEnds = true;
            std::memcpy(d.endA, g.a[0], sizeof(d.endA));
            std::memcpy(d.endB, g.b[0], sizeof(d.endB));
            d.radiusM = g.rM[0];
            if (a_n > 1) {
                for (int i = 1; i < a_n; ++i) {
                    std::memcpy(exA[i - 1], g.a[i], sizeof(float) * 3);
                    std::memcpy(exB[i - 1], g.b[i], sizeof(float) * 3);
                    exR[i - 1] = g.rM[i];
                }
                d.nExtra = a_n - 1;
                d.extraA = exA;
                d.extraB = exB;
                d.extraR = exR;
            }
            d.comAtOrigin = true;
            d.massKg = a_m;
            const float Lm = g.spanU * k, rm = g.rU * k;
            d.inertiaIsoKgM2 = (std::max)(a_m * (Lm * Lm / 12.f + rm * rm / 4.f), 1e-6f);
            d.inertiaMult = 1.f;
            d.linearDamping = 0.f;
            d.angularDamping = 0.f;
            d.gravityFactor = 0.f;
            d.friction = kFriction;
            d.restitution = 0.f;
            d.filterInfo = word;
            d.keyframed = false;
        };
        float exAF[kMaxCaps][3]{}, exBF[kMaxCaps][3]{}, exRF[kMaxCaps]{}, exAS[kMaxCaps][3]{}, exBS[kMaxCaps][3]{}, exRS[kMaxCaps]{};
        E::BodyDesc dF, dS, dA;
        descOf(gF, nF, mF, dF, exAF, exBF, exRF);
        if (nS) descOf(gS, nS, mS, dS, exAS, exBS, exRS);
        dA.posM[0] = tC[0] * k; dA.posM[1] = tC[1] * k; dA.posM[2] = tC[2] * k;
        std::memcpy(dA.quat, qC, sizeof(qC));
        dA.lengthM = 0.05f * k;
        dA.radiusM = 0.5f * k;
        dA.massKg = 1.f;
        dA.keyframed = true;
        dA.filterInfo = aword;

        float pv[3] = { tN[0], tN[1], tN[2] };
        float pivotUp = 0.f;
        if (r.cls == 2) {
            float a0[3], ax[3];
            MulV(RN, r.plan.w.mean, a0);
            for (int q = 0; q < 3; ++q) { a0[q] = sN * a0[q] + tN[q]; ax[q] = sN * axW[q]; }
            const auto& mt = r.mov->world.translate;
            const float mw[3] = { mt.x, mt.y, mt.z };
            const float t  = AxisNearest(a0, ax, mw, r.plan.w.tMin, r.plan.w.tMax);
            const float t0 = -Dot3(r.plan.w.mean, r.plan.w.axis);
            for (int q = 0; q < 3; ++q) pv[q] = a0[q] + t * ax[q];
            pivotUp = (t - t0) * sN;
        }
        auto jointOf = [&](const Geo& g, E::JointDesc& j) {
            const float pc[3] = { (pv[0] - g.com[0]) * k, (pv[1] - g.com[1]) * k, (pv[2] - g.com[2]) * k };
            const float pa[3] = { (pv[0] - tC[0]) * k, (pv[1] - tC[1]) * k, (pv[2] - tC[2]) * k };
            E::MulVecT(RC, pc, j.pivotA);
            E::MulVecT(RC, pa, j.pivotB);
            float tw[3] = { -j.pivotA[0], -j.pivotA[1], -j.pivotA[2] };
            const float tl = std::sqrt(Dot3(tw, tw));
            if (tl > 1e-5f) for (float& x : tw) x /= tl;
            else { tw[0] = 0.f; tw[1] = 0.f; tw[2] = -1.f; }
            float pl[3];
            PerpOf(tw, pl);
            std::memcpy(j.twistA, tw, sizeof(tw)); std::memcpy(j.twistB, tw, sizeof(tw));
            std::memcpy(j.planeA, pl, sizeof(pl)); std::memcpy(j.planeB, pl, sizeof(pl));
            j.twistLo = -ObjectHold::WpnTwistRad();
            j.twistHi = ObjectHold::WpnTwistRad();
            j.cone = ObjectHold::WpnConeRad();

        };
        int wantB = 1 + 1 + (nS ? 1 : 0), madeB = 0, wantJ = 1 + (nS ? 1 : 0), madeJ = 0;

        float me[3];
        HmdPos(me);
        const float distNow = Dist3(me, tC);
        const bool  asleepNow = distNow > ObjectHold::WpnSleepU();
        const int   want = asleepNow ? 0 : WantVariant(r);

        r.built = true;
        r.group = grp;
        g_live.fetch_add(1, std::memory_order_relaxed);
        r.mask = mask;
        g_mask[grp].store(mask, std::memory_order_relaxed);
        g_maskUsed = true;
        {
            E::WorldWriteLock lock(world);
            r.anchor = E::CreateCapsuleBodyLocked(world, dA);
            madeB += r.anchor ? 1 : 0;
            if (r.anchor) {
                r.full.bhk = E::CreateCapsuleBodyLocked(world, dF);
                madeB += r.full.bhk ? 1 : 0;
                if (nS) { r.scb.bhk = E::CreateCapsuleBodyLocked(world, dS); madeB += r.scb.bhk ? 1 : 0; }
            }
            auto addJ = [&](Variant& v, const Geo& g) {
                if (!v.bhk) return;
                E::JointDesc j;
                jointOf(g, j);
                void* w = E::MakeRagdollJoint(E::HkOf(v.bhk), E::HkOf(r.anchor), j, grp, &g_jointDefaults);
                if (!w) return;
                E::AddJointLocked(world, w, v.bhk, r.anchor);
                v.joint = w;
                ++madeJ;
            };
            if (r.anchor) { addJ(r.full, gF); if (nS) addJ(r.scb, gS); }

            for (int v = 1; v <= 2; ++v) {
                Variant* x = VariantOf(r, v);
                if (!x->bhk || v == want) continue;
                E::ZeroVelocity(E::HkOf(x->bhk));
                E::SetFilterWord(E::HkOf(x->bhk), aword);
                E::SetMotionTypeLocked(x->bhk, E::kMotionTypeFixed);
            }
        }
        const E::ListShapeReport lr = E::TakeListShapeReport();
        r.world.reset(world);
        {
            static const RE::BSFixedString s_com("NPC COM [COM ]");
            auto* root = a_actor->Get3D(false);
            r.comNode.reset(root ? root->GetObjectByName(s_com) : nullptr);
        }
        r.buildScale = r.sheath->world.scale;
        for (int q = 0; q < 3; ++q) {
            r.full.d0[q] = 0.f; r.scb.d0[q] = 0.f;
        }
        {
            const float dfw[3] = { (gF.com[0] - tC[0]) * k, (gF.com[1] - tC[1]) * k, (gF.com[2] - tC[2]) * k };
            E::MulVecT(RC, dfw, r.full.d0);
            if (nS) {
                const float dsw[3] = { (gS.com[0] - tC[0]) * k, (gS.com[1] - tC[1]) * k, (gS.com[2] - tC[2]) * k };
                E::MulVecT(RC, dsw, r.scb.d0);
            }
        }
        r.full.massKg = mF; r.full.nCaps = nF;
        r.scb.massKg = mS;  r.scb.nCaps = nS;

        auto relOf = [&](const Cap* a_c, int a_n, const Geo& g, Variant& v) {
            E::MulRotT(RC, RN, v.sR);
            const float dn[3] = { tN[0] - g.com[0], tN[1] - g.com[1], tN[2] - g.com[2] };
            E::MulVecT(RC, dn, v.sP);
            float best = -1.f;
            for (int i = 0; i < a_n; ++i)
                for (const float* e : { a_c[i].a, a_c[i].b }) {
                    float w[3];
                    MulV(RN, e, w);
                    const float d[3] = { sN * w[0] + tN[0] - pv[0], sN * w[1] + tN[1] - pv[1], sN * w[2] + tN[2] - pv[2] };
                    if (Dot3(d, d) > best) { best = Dot3(d, d); std::memcpy(v.tip, e, sizeof(v.tip)); }
                }
        };
        relOf(capsF, nF, gF, r.full);
        if (nS) relOf(capsS, nS, gS, r.scb);
        if (madeB != wantB || madeJ != wantJ) {
            const std::string what = fmt::format("only {} of {} bodies and {} of {} joints were made", madeB, wantB, madeJ, wantJ);
            Down(r, what.c_str(), false);
            r.gaveUp = true;
            logger::error("WPN GAVE UP {:08X} '{}': the build failed inside Havok ({}) - not retried until her 3D or her weapon changes", r.actorId,
                          r.actorName, what);
            a_why = "the build failed inside Havok";
            return false;
        }
        r.active = want;
        r.sig = BuildSig();
        r.sleep = SleepState{};
        r.sleep.asleep = r.sleep.want = asleepNow;
        std::memcpy(r.lastPos, tC, sizeof(tC));

        r.swingMax = r.offMax = 0.f;
        r.offAt[0] = r.offAt[1] = r.offAt[2] = 0.f;
        r.builtInWindow = true;

        const std::string movName(r.mov->name.c_str());
        std::string cbpc;
        if (asleepNow && ObjectHold::WpnSleepCbpcOn() && !g_stopped.count({ r.actorId, movName })) {
            r.wroteOk = false;
            cbpc = fmt::format("left swinging it - she is built ASLEEP ({:.0f} u from your headset, beyond {:.0f}): stopped at her first wake", distNow,
                               ObjectHold::WpnSleepU());
        } else {
            WriteRest(r);
            if (g_stopped.count({ r.actorId, movName })) { r.handed = true; cbpc = "already stopped on her (rebuilt in place)"; }
            else if (CbpcInstalled()) { QueueCbpc(r.actorId, movName, true); r.handed = true; cbpc = fmt::format("StopPhysics('{}') sent", movName); }
            else cbpc = "not installed - nothing to stop";
        }
        if (PpbBreast::Tuning::Get().log >= 1.f)
            logger::info("WPN BUILD {:08X} '{}' {}: {} + 1 joint each at {} (cone {:.0f} deg, twist +-{:.0f} deg), {:.2f} kg{} | spring {:.2f} Hz, "
                         "damping {:.2f} | word layer 56 part 27 group {:04X}; her parts it never meets: {} | drawn at {:.4f} of her size ({}), its "
                         "capsules {:.1f} u in all, pivot to centre {:.2f} u | her MOV socket stood {:.1f} deg / {:.2f} u off its rest: put at "
                         "its rest before the capsules were placed | now: {} | CBPC: {}{}", r.actorId,
                         r.actorName, kClassName[r.cls],
                         nS ? fmt::format("2 bodies (sheathed: scabbard + hilt, {} capsule(s) / drawn: the scabbard alone, {})", nF, nS)
                            : fmt::format("1 body ({} capsule(s))", nF),
                         r.cls == 2 ? fmt::format("the point of its axis nearest '{}' ({:.1f} u from its root along it: its belt end)", r.mov->name.c_str(), pivotUp)
                                    : fmt::format("'{}'", r.sheath->name.c_str()),
                         ObjectHold::WpnConeRad() * 57.2957795f, ObjectHold::WpnTwistRad() * 57.2957795f, mF,
                         nS ? fmt::format(" ({:.2f} kg the scabbard alone)", mS) : std::string(), ObjectHold::WpnHz(), ObjectHold::WpnDamping(), grp,
                         partsHow, drawnOf, scaleChain, gF.lenU,
                         std::sqrt((pv[0] - gF.com[0]) * (pv[0] - gF.com[0]) + (pv[1] - gF.com[1]) * (pv[1] - gF.com[1]) + (pv[2] - gF.com[2]) * (pv[2] - gF.com[2])),
                         tiltDeg, tiltU,
                         asleepNow ? "ASLEEP (frozen at rest)" : (want == 1 ? "sheathed - swinging" : (want == 2 ? "drawn - the scabbard swings alone" : "drawn - nothing on her hip")),
                         cbpc, lr.fellBack ? fmt::format(" | *** its capsule list FELL BACK to its first capsule alone: {}", lr.lastFailure)
                                           : std::string());
        return true;
    }

    void Swap(Rig& r) {
        const int in = WantVariant(r), out = r.active;
        if (in == out) return;
        Variant* vi = VariantOf(r, in);
        Variant* vo = VariantOf(r, out);
        {
            E::WorldWriteLock lock(r.world.get());
            float RO[9]{}, PO[3]{}, VO[3]{}, WO[3]{};
            const bool from = vo && E::BodyTransform(E::HkOf(vo->bhk), RO, PO) && E::GetVelocity(E::HkOf(vo->bhk), VO, WO);
            if (vi) {
                void* hk = E::HkOf(vi->bhk);
                float P[3], q[4], V[3]{}, W[3]{};
                if (from) {
                    const float dd[3] = { vi->d0[0] - vo->d0[0], vi->d0[1] - vo->d0[1], vi->d0[2] - vo->d0[2] };
                    float o[3];
                    MulV(RO, dd, o);
                    for (int q2 = 0; q2 < 3; ++q2) P[q2] = PO[q2] + o[q2];
                    E::QuatFromRot(RO, q);
                    const float wx[3] = { WO[1] * o[2] - WO[2] * o[1], WO[2] * o[0] - WO[0] * o[2], WO[0] * o[1] - WO[1] * o[0] };
                    for (int q2 = 0; q2 < 3; ++q2) { V[q2] = VO[q2] + wx[q2]; W[q2] = WO[q2]; }
                } else {
                    float PA[3], qa[4];
                    const Variant va{};
                    RestPose(r, va, PA, qa);
                    E::SetPose(E::HkOf(r.anchor), PA, qa);
                    E::ZeroVelocity(E::HkOf(r.anchor));
                    RestPose(r, *vi, P, q);
                }
                E::SetFilterWord(hk, WordOf(r.group));
                E::SetMotionTypeLocked(vi->bhk, E::kMotionTypeDynamic);
                E::SetPose(hk, P, q);
                E::SetVelocity(hk, V, W);
            }
            if (vo) {
                void* hk = E::HkOf(vo->bhk);
                E::ZeroVelocity(hk);
                E::SetFilterWord(hk, AnchorWord(r.group));
                E::SetMotionTypeLocked(vo->bhk, E::kMotionTypeFixed);
            }
        }
        r.active = in;
        if (!vi) WriteRest(r);
    }
    void FallAsleep(Rig& r, float a_dist) {
        if (Variant* v = VariantOf(r, r.active)) {
            E::WorldWriteLock lock(r.world.get());
            void* hk = E::HkOf(v->bhk);
            E::ZeroVelocity(hk);
            E::SetFilterWord(hk, AnchorWord(r.group));
            E::SetMotionTypeLocked(v->bhk, E::kMotionTypeFixed);
        }
        r.active = 0;
        WriteRest(r);
        const bool toCbpc = ObjectHold::WpnSleepCbpcOn() && r.handed;
        if (toCbpc) { QueueCbpc(r.actorId, std::string(r.mov->name.c_str()), false); r.handed = false; }
        if (PpbBreast::Tuning::Get().log >= 1.f)
            logger::info("WPN SLEEP {:08X} '{}': {:.0f} u from your headset (beyond {:.0f}) - frozen at rest{}", r.actorId, r.actorName, a_dist,
                         ObjectHold::WpnSleepU(),
                         toCbpc ? " - CBPC swings it meanwhile (StartPhysics)" : (ObjectHold::WpnSleepCbpcOn() ? "" : " - it hangs still (wpnSleepCbpc 0)"));
    }
    void Wake(Rig& r, float a_dist) {
        const std::string movName(r.mov->name.c_str());
        bool stopped = false;
        if (!r.handed && CbpcInstalled()) {
            if (!g_stopped.count({ r.actorId, movName })) { QueueCbpc(r.actorId, movName, true); stopped = true; }
            r.handed = true;
        }
        const int want = WantVariant(r);
        {
            E::WorldWriteLock lock(r.world.get());
            float P[3], q[4];
            const Variant va{};
            RestPose(r, va, P, q);
            E::SetPose(E::HkOf(r.anchor), P, q);
            E::ZeroVelocity(E::HkOf(r.anchor));
            if (Variant* v = VariantOf(r, want)) {
                void* hk = E::HkOf(v->bhk);
                RestPose(r, *v, P, q);
                E::SetFilterWord(hk, WordOf(r.group));
                E::SetMotionTypeLocked(v->bhk, E::kMotionTypeDynamic);
                E::SetPose(hk, P, q);
                E::ZeroVelocity(hk);
            }
        }
        r.active = want;
        WriteRest(r);
        const auto& t = r.cme->world.translate;
        r.lastPos[0] = t.x; r.lastPos[1] = t.y; r.lastPos[2] = t.z;
        if (PpbBreast::Tuning::Get().log >= 1.f)
            logger::info("WPN WAKE {:08X} '{}': {:.0f} u from your headset (inside {:.0f}) - PPB swings it again{}", r.actorId, r.actorName, a_dist,
                         (std::min)(ObjectHold::WpnWakeU(), ObjectHold::WpnSleepU()),
                         stopped ? " (StopPhysics)" : "");
    }
    void Reseat(Rig& r, const std::string& a_why) {
        {
            E::WorldWriteLock lock(r.world.get());
            float P[3], q[4];
            const Variant va{};
            RestPose(r, va, P, q);
            E::SetPose(E::HkOf(r.anchor), P, q);
            E::ZeroVelocity(E::HkOf(r.anchor));
            if (Variant* v = VariantOf(r, r.active)) {
                RestPose(r, *v, P, q);
                E::SetPose(E::HkOf(v->bhk), P, q);
                E::ZeroVelocity(E::HkOf(v->bhk));
            }
        }
        WriteRest(r);
        const auto& t = r.cme->world.translate;
        r.lastPos[0] = t.x; r.lastPos[1] = t.y; r.lastPos[2] = t.z;
        if (PpbBreast::Tuning::Get().log >= 1.f) logger::info("WPN RESEAT {:08X}: {} - the weapon put back at rest on her", r.actorId, a_why);
    }

    void Regroup(Rig& r, std::uint16_t a_grp) {
        g_mask[a_grp].store(r.mask, std::memory_order_relaxed);
        {
            E::WorldWriteLock lock(r.world.get());
            for (int v = 1; v <= 2; ++v) {
                Variant* x = VariantOf(r, v);
                if (!x->bhk) continue;
                E::SetFilterWord(E::HkOf(x->bhk), v == r.active ? WordOf(a_grp) : AnchorWord(a_grp));
                E::RefilterLocked(r.world.get(), x->bhk);
            }
            E::SetFilterWord(E::HkOf(r.anchor), AnchorWord(a_grp));
        }
        g_mask[r.group].store(0u, std::memory_order_relaxed);
        g_herPart[r.group].store(0u, std::memory_order_relaxed);
        g_herCount[r.group].store(0u, std::memory_order_relaxed);
        if (PpbBreast::Tuning::Get().log >= 1.f)
            logger::info("WPN {:08X} '{}': her ragdoll group is now {:04X} (was {:04X}) - her weapon re-labelled and re-filtered", r.actorId, r.actorName,
                         a_grp, r.group);
        r.group = a_grp;
    }

    bool WriteBack(Rig& r) {
        Variant* v = VariantOf(r, r.active);
        if (!v) return true;
        float AR[9], AP[3], BR[9], BP[3];
        {
            E::WorldReadLock lock(r.world.get());
            if (!E::BodyTransform(E::HkOf(r.anchor), AR, AP) || !E::BodyTransform(E::HkOf(v->bhk), BR, BP)) return false;
        }
        float Rrel[9], d[3];
        E::MulRotT(AR, BR, Rrel);
        const float dp[3] = { BP[0] - AP[0], BP[1] - AP[1], BP[2] - AP[2] };
        E::MulVecT(AR, dp, d);
        float Rm[9], tm[3];
        MovLocalFrom(Rrel, d, v->d0, r.rm0, r.tm0, r.cme->world.scale, Rm, tm);
        for (int i = 0; i < 9; ++i) if (!std::isfinite(Rm[i])) return false;
        for (int i = 0; i < 3; ++i) if (!std::isfinite(tm[i])) return false;
        auto* m = r.mov.get();
        if (r.wroteOk) {
            const auto& l = m->local;
            const bool moved = std::abs(l.translate.x - r.wrote[9]) + std::abs(l.translate.y - r.wrote[10]) + std::abs(l.translate.z - r.wrote[11]) > 0.01f ||
                               std::abs(l.rotate.entry[0][0] - r.wrote[0]) + std::abs(l.rotate.entry[1][0] - r.wrote[3]) +
                                       std::abs(l.rotate.entry[2][0] - r.wrote[6]) > 0.002f;
            if (moved) { ++r.overFrames; ++r.foreign; }
        }
        m->local.translate = RE::NiPoint3(tm[0], tm[1], tm[2]);
        E::NiFromRot(Rm, m->local.rotate);
        std::memcpy(r.wrote, Rm, sizeof(Rm));
        std::memcpy(r.wrote + 9, tm, sizeof(tm));
        r.wroteOk = true;
        RE::NiUpdateData ud{};
        m->UpdateDownwardPass(ud, 0);
        float qr[4], rv[3];
        E::QuatFromRot(Rrel, qr);
        E::QuatRotVec(qr, rv);
        r.swingNow = std::sqrt(Dot3(rv, rv)) * 57.2957795f;
        r.swingMax = (std::max)(r.swingMax, r.swingNow);
        const float off[3] = { d[0] - v->d0[0], d[1] - v->d0[1], d[2] - v->d0[2] };
        r.offNow = std::sqrt(Dot3(off, off)) / kToHavok;
        if (r.offNow > r.offMax)
            for (int q = 0; q < 3; ++q) r.offAt[q] = off[q] / kToHavok;
        r.offMax = (std::max)(r.offMax, r.offNow);
        return true;
    }

    bool Drive(Rig& r, float a_dt) {
        Variant* v = VariantOf(r, r.active);
        if (!v || !(a_dt > 1e-4f)) return true;
        const float w = 6.2831853f * ObjectHold::WpnHz(), z = ObjectHold::WpnDamping(), inv = 1.f / a_dt;
        auto spring = [a_dt](float a_u, float a_e, float a_w, float a_z) {
            return (a_u - a_dt * a_w * a_w * a_e) / (1.f + 2.f * a_z * a_w * a_dt + a_w * a_w * a_dt * a_dt);
        };
        E::WorldWriteLock lock(r.world.get());
        float NR[9], Nq[4];
        E::RotFromNi(r.cme->world.rotate, NR);
        E::QuatFromRot(NR, Nq);
        const auto& nt = r.cme->world.translate;
        const float NP[3] = { nt.x * kToHavok, nt.y * kToHavok, nt.z * kToHavok };
        float AR[9], AP[3], Aq[4];
        if (!E::BodyTransform(E::HkOf(r.anchor), AR, AP)) return false;
        E::QuatFromRot(AR, Aq);
        const float AqInv[4] = { -Aq[0], -Aq[1], -Aq[2], Aq[3] };
        float dq[4], ws[3];
        E::QuatMul(Nq, AqInv, dq);
        E::QuatRotVec(dq, ws);
        void* hk = E::HkOf(v->bhk);
        float R[9], P[3], V[3], W[3], Q[4];
        if (!E::BodyTransform(hk, R, P) || !E::GetVelocity(hk, V, W)) return false;
        E::QuatFromRot(R, Q);
        float oc[3], on[3], eq[4], ea[3];
        E::MulVec(AR, v->d0, oc);
        E::MulVec(NR, v->d0, on);
        E::QuatMul(Q, AqInv, eq);
        E::QuatRotVec(eq, ea);
        float nv[3], nw[3];
        for (int q = 0; q < 3; ++q) {
            const float XC = AP[q] + oc[q];
            const float VS = (NP[q] + on[q] - XC) * inv;
            const float wt = ws[q] * inv;
            nv[q] = VS + spring(V[q] - VS, P[q] - XC, w, z);
            nw[q] = wt + spring(W[q] - wt, ea[q], w, z);
            if (!std::isfinite(nv[q]) || !std::isfinite(nw[q])) return false;
        }
        E::SetVelocity(hk, nv, nw);
        E::KeyframeTo(E::HkOf(r.anchor), NP, Nq, inv);
        return true;
    }

    bool StillValid(Rig& r, RE::Actor*& a_actor, RE::NiAVObject*& a_model, const char*& a_why) {
        a_actor = RE::TESForm::LookupByID<RE::Actor>(r.actorId);
        if (!a_actor) { a_why = "she is gone"; return false; }
        auto* root = a_actor->Get3D(false);
        if (root != r.root3D) { a_why = "her 3D changed"; return false; }
        auto* b = a_actor->GetBiped(false).get();
        a_model = b ? b->objects[33 + r.cls].partClone.get() : nullptr;
        if (!a_model || reinterpret_cast<std::uintptr_t>(a_model) != r.model) { a_why = "her weapon changed or went (unequipped, dropped, disarmed)"; return false; }
        if (!r.prepared) return true;
        if (!IsInside(r.sheath.get(), root) || !IsInside(r.mov.get(), root) || !IsInside(r.cme.get(), root)) { a_why = "her weapon nodes left her 3D"; return false; }
        if (!r.built) return true;
        auto* cell = a_actor->GetParentCell();
        if (!cell || cell->GetbhkWorld() != r.world.get()) { a_why = "she moved to another physics world"; return false; }
        if (!E::InWorld(r.anchor, r.world.get())) { a_why = "the bodies left the world"; return false; }
        if (std::abs(r.sheath->world.scale - r.buildScale) > 0.01f * r.buildScale) { a_why = "her scale changed"; return false; }
        return true;
    }
    void Tick(Rig& r, int a_lvl, float a_dt) {
        if (r.gaveUp && !r.built) return;
        RE::Actor* actor = nullptr;
        RE::NiAVObject* model = nullptr;
        const char* why = nullptr;
        if (!StillValid(r, actor, model, why)) {
            if (r.built) Down(r, why, true);
            r.prepared = false;
            r.model = 0;
            return;
        }
        if (!r.prepared) return;

        const bool sheathedNow = model->parent == r.sheath.get();
        if (sheathedNow != r.sheathed) {
            r.sheathed = sheathedNow;
            ++(sheathedNow ? r.sheathes : r.draws);
            const auto ws = actor->AsActorState() ? static_cast<int>(actor->AsActorState()->GetWeaponState()) : -1;
            if (r.built && !r.sleep.asleep) Swap(r);
            if (PpbBreast::Tuning::Get().log >= 1.f)
                logger::info("WPN {} {:08X} '{}' {}: the model {} '{}' (weaponState {}) - {}", sheathedNow ? "SHEATHED" : "DRAWN", r.actorId, r.actorName,
                             kClassName[r.cls], sheathedNow ? "is back on" : "left", r.sheath->name.c_str(), ws,
                             a_lvl < 2 ? std::string("MEASURE ONLY: nothing built")
                             : !r.built ? std::string("not built")
                             : r.sleep.asleep ? std::string("asleep: changed at its wake")
                             : sheathedNow ? std::string(r.plan.verdict == 1 && r.plan.hasHilt ? "the scabbard + hilt swing" : "the weapon capsule swings")
                                           : std::string(r.plan.verdict == 1 ? "the hilt capsule is OFF: the scabbard swings alone" : "nothing left on her hip"));
        }
        if (a_lvl < 2 || !r.built) {

            float Rl[9];
            E::RotFromNi(r.mov->local.rotate, Rl);
            r.cbpcDeg = (std::max)(r.cbpcDeg, AngleDeg(Rl, r.rm0));
            const auto& t = r.mov->local.translate;
            const float dt3[3] = { t.x - r.tm0[0], t.y - r.tm0[1], t.z - r.tm0[2] };
            r.cbpcU = (std::max)(r.cbpcU, std::sqrt(Dot3(dt3, dt3)));
            return;
        }

        if (const std::uint32_t w = WordOfNode(r.comNode.get()); w) {
            const std::uint32_t layer = w & 0x7Fu;
            const auto g = static_cast<std::uint16_t>(w >> 16);
            if ((layer == 8 || layer == 32 || layer == 33) && g && g != r.group) Regroup(r, g);
        }

        float me[3];
        HmdPos(me);
        const auto& ct = r.cme->world.translate;
        const float pos[3] = { ct.x, ct.y, ct.z };
        const float dist = Dist3(me, pos);
        if (SleepStep(r.sleep, dist, ObjectHold::WpnSleepU(), ObjectHold::WpnWakeU())) {
            if (r.sleep.asleep) FallAsleep(r, dist);
            else Wake(r, dist);
        }
        if (r.sleep.asleep || r.active == 0) { std::memcpy(r.lastPos, pos, sizeof(pos)); return; }

        const float jump = Dist3(pos, r.lastPos);
        if (jump > PpbBreast::Tuning::Get().snapDistU) { Reseat(r, fmt::format("her weapon node jumped {:.0f} u in one frame", jump)); return; }
        if (a_dt > 0.1f) { Reseat(r, fmt::format("a {:.2f} s frame", a_dt)); return; }
        if (!WriteBack(r)) { Reseat(r, "a body pose was not a number"); return; }
        if (!Drive(r, a_dt)) { Reseat(r, "an anchor or weapon pose / speed was not a number"); return; }
        std::memcpy(r.lastPos, pos, sizeof(pos));
    }

    void Watch(Rig& r, int a_scanFrames) {
        if (!r.handed || JobsPendingFor(r.actorId)) { r.overFrames = 0; return; }
        if (r.overFrames * 2 >= a_scanFrames) {
            if (++r.quietRounds > 3) {
                logger::warn("WPN GAVE UP {:08X} '{}': '{}' keeps being moved by something CBPC's StopPhysics does not stop ({} of the last {} frames) - "
                             "PPB lets go of it on this 3D: CBPC as today", r.actorId, r.actorName, r.mov->name.c_str(), r.overFrames, a_scanFrames);
                Down(r, "its socket keeps being moved by someone else", false);
                r.gaveUp = true;
            } else {
                logger::info("WPN CBPC {:08X} '{}': '{}' was moved by someone else ({} of the last {} frames) - stopping CBPC on it again (round {} of 3)",
                             r.actorId, r.actorName, r.mov->name.c_str(), r.overFrames, a_scanFrames, r.quietRounds);
                QueueCbpc(r.actorId, std::string(r.mov->name.c_str()), true);
            }
        } else if (r.overFrames == 0) r.quietRounds = 0;
        r.overFrames = 0;
    }

    Rig* FindRig(std::uint32_t a_id) {
        for (auto& r : g_rigs)
            if (r->actorId == a_id) return r.get();
        return nullptr;
    }

    void GiveBackOrphans() {
        std::vector<std::pair<RE::FormID, std::string>> back;
        for (const auto& e : g_stopped) {
            Rig* r = FindRig(e.first);
            const bool same = r && r->mov && e.second == r->mov->name.c_str();
            if (same && r->built && r->handed) continue;
            if (same) r->handed = false;
            back.push_back(e);
        }
        for (const auto& e : back) QueueCbpc(e.first, e.second, false);
    }

    void Scan(int a_lvl, int a_scanFrames) {
        auto* pl = RE::ProcessLists::GetSingleton();
        if (!pl) return;
        const auto& bt = PpbBreast::Tuning::Get();
        float me[3];
        HmdPos(me);
        struct Cand {
            RE::NiPointer<RE::Actor> actor;
            RE::NiAVObject*          root{ nullptr };
            RE::NiAVObject*          model{ nullptr };
            int                      cls{ -1 };
            std::string              path;
            float                    dist{ 0.f };
        };
        static const std::array<RE::BSFixedString, 4> s_sheath = { RE::BSFixedString(kSheathName[0]), RE::BSFixedString(kSheathName[1]),
                                                                   RE::BSFixedString(kSheathName[2]), RE::BSFixedString(kSheathName[3]) };
        std::vector<Cand> cands;
        for (auto& h : pl->highActorHandles) {
            auto  ap = h.get();
            auto* a  = ap.get();
            if (!a || a->IsPlayerRef() || a->IsDisabled()) continue;
            auto* root = a->Get3D(false);
            if (!root || PpbApi::IsExcludedActor(a)) continue;
            const auto p = a->GetPosition();
            const float pa[3] = { p.x, p.y, p.z };
            const float dist = Dist3(me, pa);

            if (!(dist <= ObjectHold::WpnSleepU() * (FindRig(a->GetFormID()) ? 1.1f : 1.f))) continue;
            std::uint32_t w = 0;
            if (!BakedCom(a, w)) continue;
            auto* b = a->GetBiped(false).get();
            if (!b) continue;
            Cand c;
            for (int pass = 0; pass < 2 && c.cls < 0; ++pass)
                for (int k = 0; k < 4; ++k) {
                    auto& o = b->objects[33 + k];
                    auto* pc = o.partClone.get();
                    if (!pc) continue;
                    bool onHip = false;
                    for (const auto& s : s_sheath) onHip |= pc->parent && pc->parent->name == s;
                    if (pass == 0 && !onHip) continue;
                    c.cls   = k;
                    c.model = pc;
                    c.path  = o.part && o.part->GetModel() ? o.part->GetModel() : "";
                    break;
                }
            if (c.cls < 0) continue;
            c.actor = ap;
            c.root  = root;
            c.dist  = dist;
            cands.push_back(std::move(c));
        }
        std::stable_sort(cands.begin(), cands.end(), [](const Cand& x, const Cand& y) { return x.dist < y.dist; });
        const int maxBuilds = bt.sbBuildsPerScan >= 0.5f ? static_cast<int>(bt.sbBuildsPerScan + 0.5f) : (1 << 30);
        int builds = 0;
        g_filesThisScan = 0;
        g_filesPerScan  = maxBuilds;
        for (auto& r : g_rigs) r->seen = false;
        for (auto& c : cands) {
            RE::Actor* a = c.actor.get();
            Rig* r = FindRig(a->GetFormID());
            if (r && (r->root3D != c.root || r->cls != c.cls || (r->model && r->model != reinterpret_cast<std::uintptr_t>(c.model)))) {
                Down(*r, r->root3D != c.root ? "her 3D changed" : "her weapon changed", true);
                Retire(*r);
                std::erase_if(g_rigs, [&](auto& x) { return x.get() == r; });
                r = nullptr;
            }
            if (!r) {
                auto nr = std::make_unique<Rig>();
                nr->actorId   = a->GetFormID();
                nr->actorName = a->GetName() ? a->GetName() : "";
                nr->cls       = c.cls;
                nr->root3D    = c.root;
                nr->rootHold.reset(c.root);
                r = nr.get();
                g_rigs.push_back(std::move(nr));
            }
            r->seen = true;
            if (!r->prepared) {
                r->model = reinterpret_cast<std::uintptr_t>(c.model);
                r->modelPath = c.path;
                std::string why;
                if (!Prepare(*r, c.root, c.model, why)) { Wait(*r, why); continue; }
            }
            if (a_lvl < 2) continue;
            if (r->built && r->sig != BuildSig()) Down(*r, "a build knob changed (wpnMass* / wpnConeDeg / wpnTwistDeg / wpnHiltR / wpnOwnLegs) - built again now", true);
            if (!r->built && !r->gaveUp) {
                std::string why;
                if (HiddenWhy(*r, a, why)) { Wait(*r, why); continue; }
                if (builds >= maxBuilds) continue;
                ++builds;
                if (!Build(*r, a, why)) Wait(*r, why);
            }
            if (r->built) Watch(*r, a_scanFrames);
        }
        for (auto it = g_rigs.begin(); it != g_rigs.end();) {
            if ((*it)->seen) { ++it; continue; }
            Down(**it, "she left, moved away, or her weapon is no hip weapon now", false);
            Retire(**it);
            it = g_rigs.erase(it);
        }
        GiveBackOrphans();
    }

    std::string LevelText(int a_lvl) {
        return a_lvl == 0 ? std::string("OFF - every weapon PPB swings goes back to CBPC (its MOV socket at rest first)")
             : a_lvl == 1 ? std::string("MEASURE ONLY - each covered NPC's hip weapon is measured (WPN MEASURE) and its draw / sheathe watched; CBPC "
                                        "keeps swinging it")
                          : fmt::format("SWING - a covered NPC's hip weapon swings as a PPB body (CBPC let go of its MOV socket on her): asleep "
                                        "beyond {:.0f} u from your headset (wpnSleepU), awake inside {:.0f} u (wpnWakeU)", ObjectHold::WpnSleepU(),
                                        (std::min)(ObjectHold::WpnWakeU(), ObjectHold::WpnSleepU()));
    }
    void Stats(int a_lvl) {
        int built = 0, awake = 0, asleep = 0, none = 0, waiting = 0, foreign = 0, draws = 0, sheathes = 0;
        float swing = 0.f, off = 0.f, cDeg = 0.f, cU = 0.f;
        for (auto& r : g_rigs) {

            if (a_lvl >= 2 && r->built) {
                const std::uint32_t pm = r->group ? g_herPart[r->group].exchange(0u, std::memory_order_relaxed) : 0u;
                const std::uint32_t pc = r->group ? g_herCount[r->group].exchange(0u, std::memory_order_relaxed) : 0u;
                const Variant*      av = VariantOf(*r, r->active);

                std::string meshOff = "-";
                if (av && av->bhk && !r->sleep.asleep && r->sheath) {
                    float BR[9], BP[3];
                    bool  ok = false;
                    {
                        E::WorldReadLock lock(r->world.get());
                        ok = E::BodyTransform(E::HkOf(av->bhk), BR, BP);
                    }
                    if (ok) {
                        float RNn[9], rb[9], p1[3], p2[3], ps[3];
                        E::RotFromNi(r->sheath->world.rotate, RNn);
                        MulR(BR, av->sR, rb);
                        MulV(RNn, av->tip, p1);
                        MulV(rb, av->tip, p2);
                        MulV(BR, av->sP, ps);
                        const auto& tn = r->sheath->world.translate;
                        const float sNow = r->sheath->world.scale, sB = r->buildScale;
                        const float dm[3] = { sNow * p1[0] + tn.x - (sB * p2[0] + BP[0] / kToHavok + ps[0]),
                                              sNow * p1[1] + tn.y - (sB * p2[1] + BP[1] / kToHavok + ps[1]),
                                              sNow * p1[2] + tn.z - (sB * p2[2] + BP[2] / kToHavok + ps[2]) };
                        meshOff = fmt::format("{:.2f} u", std::sqrt(Dot3(dm, dm)));
                    }
                }
                logger::info("WPN RIG {:08X} '{}' {}: {}, {} capsule(s) | swing max {:.1f} deg, centre of mass off its rest max {:.2f} u toward x {:+.1f} "
                             "(her right) y {:+.1f} (her front) z {:+.1f} (up) | now {:.1f} deg, {:.2f} u | the mesh off its capsules at the far end now: "
                             "{} | met her: {} pair(s){} | MOV moved by someone else: {} frame(s){}", r->actorId, r->actorName, kClassName[r->cls],
                             r->sleep.asleep ? "ASLEEP" : (r->active == 1 ? "sheathed - swinging" : (r->active == 2 ? "drawn - the scabbard swings alone" : "drawn - nothing on her hip")),
                             av ? av->nCaps : 0, r->swingMax, r->offMax, r->offAt[0], r->offAt[1], r->offAt[2], r->swingNow, r->offNow, meshOff, pc,
                             pm ? " (" + PartsText(pm) + ")" : std::string(), r->foreign,
                             r->builtInWindow ? " | built in this window: its max counts from that build" : "");
                r->offAt[0] = r->offAt[1] = r->offAt[2] = 0.f;
                r->builtInWindow = false;
            }
            if (r->built) {
                ++built;
                if (r->sleep.asleep) ++asleep;
                else if (r->active) ++awake;
                else ++none;
            } else ++waiting;
            swing = (std::max)(swing, r->swingMax);
            off = (std::max)(off, r->offMax);
            cDeg = (std::max)(cDeg, r->cbpcDeg);
            cU = (std::max)(cU, r->cbpcU);
            foreign += r->foreign;
            draws += r->draws;
            sheathes += r->sheathes;
            r->swingMax = r->offMax = r->cbpcDeg = r->cbpcU = 0.f;
            r->foreign = r->draws = r->sheathes = 0;
        }
        std::uint32_t p[8];
        for (int i = 0; i < 8; ++i) p[i] = g_pair[i].exchange(0u, std::memory_order_relaxed);
        if (g_rigs.empty()) return;
        const int every = static_cast<int>(PpbBreast::Tuning::Get().statsEveryFrames + 0.5f);
        if (a_lvl < 2)
            logger::info("WPN STATS (every {} frames) MEASURE ONLY: {} hip weapon(s) watched | CBPC's own swing of their MOV socket: max {:.1f} deg / {:.2f} u "
                         "off its rest | draws {}, sheathes {}", every, g_rigs.size(), cDeg, cU, draws, sheathes);
        else
            logger::info("WPN STATS (every {} frames): {} built ({} swinging, {} asleep, {} drawn with nothing on her hip), {} not built | swing max {:.1f} deg, "
                         "centre of mass off its rest max {:.2f} u | MOV moved by someone else: {} frame(s) | draws {}, sheathes {} | pairs admitted: world "
                         "{}, her body {}, other actors {}, your hands / boxes {}, wand / head {}, Havok hair {}, cloth {}, another weapon {} | {} left "
                         "unfreed so far", every, built, awake, asleep, none, waiting, swing, off, foreign, draws, sheathes, p[0], p[1], p[2], p[3], p[4],
                         p[5], p[6], p[7], g_leaked);
    }

    struct ItemFit {
        bool             real{ false };
        std::vector<Cap> caps;
        int              pieces{ 0 }, flat{ 0 }, uncut{ 0 };
        float            lenU{ 0.f }, rMin{ 0.f }, rMax{ 0.f };
        std::string      src;
    };
    std::unordered_map<std::string, ItemFit>  g_itemFit;
    std::unordered_map<std::string, DiskFile> g_itemDisk;
    int           g_itemFiles = 0, g_itemFilesPer = 2;
    std::uint64_t g_itemFilesRead = 0, g_itemFilesBad = 0, g_itemSkinned = 0;
    constexpr const char* kBackNode[6] = { "WeaponBack", "WeaponBackAxeMace", "WeaponBow", "QUIVER", "WeaponStaff", "ShieldBack" };
    constexpr const char* kHandNode[2] = { "WEAPON", "SHIELD" };

    constexpr int kHands = 2;
    static_assert(std::size(kHandNode) == kHands, "her two hands");
    static_assert(std::size(kBackNode) == kBackSlots, "WeaponSwing.h kBackSlots = the census's back nodes");
    const RE::BSFixedString& BackName(int a_j) {
        static const std::array<RE::BSFixedString, kBackSlots> s_back = { RE::BSFixedString(kBackNode[0]), RE::BSFixedString(kBackNode[1]), RE::BSFixedString(kBackNode[2]),
                                                                          RE::BSFixedString(kBackNode[3]), RE::BSFixedString(kBackNode[4]), RE::BSFixedString(kBackNode[5]) };
        return s_back[static_cast<size_t>(a_j)];
    }

    bool BackSolidKind(int a_kind) { return a_kind == 1 || a_kind == 2 || a_kind == 4 || a_kind == 5 || a_kind == 6; }

    std::string LowerOf(const std::string& a_s) {
        std::string s = a_s;
        for (char& ch : s) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        return s;
    }
    const char* NameOf(const RE::NiAVObject* a_o) { return a_o && a_o->name.c_str() ? a_o->name.c_str() : ""; }
    int WhereOf(const char* a_node) {
        if (!a_node) return 0;
        if (!std::strcmp(a_node, kHandNode[0])) return 2;
        if (!std::strcmp(a_node, kHandNode[1])) return 3;
        for (const char* b : kBackNode)
            if (!std::strcmp(a_node, b)) return 1;
        return 0;
    }
    std::string WhereText(int a_where, const std::string& a_node) {
        return a_where == 1 ? std::string("ON HER BACK") : a_where == 2 ? std::string("IN HER RIGHT HAND")
             : a_where == 3 ? std::string("IN HER LEFT HAND") : fmt::format("elsewhere ('{}')", a_node);
    }

    bool CulledOnChain(const RE::NiAVObject* a_o, const RE::NiAVObject* a_root) {
        int depth = 0;
        for (const RE::NiAVObject* o = a_o; o && depth < 64; o = o->parent, ++depth) {
            if (o->flags.any(RE::NiAVObject::Flag::kHidden)) return true;
            if (o == a_root) break;
        }
        return false;
    }
    float OfHerSize(const RE::NiAVObject* a_o, const RE::NiAVObject* a_root) {
        const float herS = a_root && a_root->world.scale > 1e-6f ? a_root->world.scale : 1.f;
        return a_o ? a_o->world.scale / herS : 0.f;
    }

    int KindOfItem(int a_obj, RE::TESForm* a_item) {
        if (!a_item) return -1;
        int  wt = -1;
        bool light = false, ammo = false, shield = false;
        if (auto* w = a_item->As<RE::TESObjectWEAP>()) wt = static_cast<int>(w->GetWeaponType());
        else if (a_item->Is(RE::FormType::Light)) light = true;
        else if (a_item->Is(RE::FormType::Ammo)) ammo = true;
        else if (auto* ar = a_item->As<RE::TESObjectARMO>()) shield = ar->IsShield();
        if (wt < 0 && !light && !ammo && !shield) return -1;
        return CensusKind(a_obj, wt, light, ammo, shield);
    }

    DiskFile ReadItemFile(const std::string& a_modelPath) {
        DiskFile    f;
        int         skinned = 0;
        std::string path = a_modelPath;
        if (!(path.size() > 7 && (_strnicmp(path.c_str(), "meshes\\", 7) == 0 || _strnicmp(path.c_str(), "meshes/", 7) == 0))) path = "meshes\\" + path;
        RE::BSResourceNiBinaryStream in(path);
        if (!in.good()) f.why = "not found (loose and BSA)";
        else {
            std::vector<std::uint8_t> buf, chunk(65536);
            for (;;) {
                const std::uint32_t before = in.tell();
                const bool          ok     = in.read(chunk.data(), static_cast<std::uint32_t>(chunk.size()));
                const std::uint32_t got    = in.tell() - before;
                if (got) buf.insert(buf.end(), chunk.begin(), chunk.begin() + static_cast<std::ptrdiff_t>(got));
                if (!ok || got == 0) break;
            }
            f.bytes = buf.size();
            f.why   = ParseNifShapes(buf.data(), buf.size(), f.shapes);
            if (f.why.empty()) skinned = FillSkinnedShapes(buf.data(), buf.size(), f.shapes);
        }
        ++g_itemFilesRead;
        g_itemFilesBad += f.why.empty() ? 0u : 1u;
        g_itemSkinned += static_cast<std::uint64_t>(skinned);
        if (PpbBreast::Tuning::Get().log >= 1.f) {
            int nRead = 0;
            for (const auto& s : f.shapes) nRead += s.xyz.empty() ? 0 : 1;
            logger::info("WPNB FILE '{}': {} bytes, {} shape block(s), {} with vertices ({} skinned: read from its skin partition){}", path, f.bytes,
                         f.shapes.size(), nRead, skinned, f.why.empty() ? std::string() : " - NOT walked: " + f.why);
        }
        return f;
    }
    const DiskFile* ItemDisk(const std::string& a_low, const std::string& a_path, bool& a_wait) {
        a_wait = false;
        if (a_low.empty()) return nullptr;
        auto it = g_itemDisk.find(a_low);
        if (it == g_itemDisk.end()) {
            if (g_itemFiles >= g_itemFilesPer) { a_wait = true; return nullptr; }
            ++g_itemFiles;
            it = g_itemDisk.emplace(a_low, ReadItemFile(a_path)).first;
        }
        return &it->second;
    }

    void CollectItem(RE::NiAVObject* a_piece, const RE::NiAVObject* a_top, std::vector<float>& a_out, ReadCount& a_c, const DiskFile* a_disk,
                     std::vector<float>* a_edge, int& a_byName) {
        std::vector<float> loc;
        WalkShapes(a_piece, 0, [&](RE::BSGeometry* g) {
            if (!g->GetGeometryRuntimeData().shaderProperty.get()) return;
            Xf x;
            if (g != a_top && !ChainTo(g, a_top, x)) return;
            const int rv = ReadVerts(g, loc);
            if (rv != 0) ++a_c.rv[rv];
            const auto& b  = g->GetModelData().modelBound;
            int         dk = 0;
            if (!a_disk) dk = 1;
            else if (!a_disk->why.empty()) dk = 2;
            else {
                const char* nm = g->name.c_str() ? g->name.c_str() : "";
                auto sameBound = [&](const DiskShape& s) {
                    return std::fabs(s.bound[0] - b.center.x) <= 0.01f && std::fabs(s.bound[1] - b.center.y) <= 0.01f &&
                           std::fabs(s.bound[2] - b.center.z) <= 0.01f && std::fabs(s.bound[3] - b.radius) <= 0.01f;
                };
                const DiskShape* ds      = nullptr;
                bool             byBound = false, byName = false;
                for (const auto& s : a_disk->shapes)
                    if (_stricmp(s.name.c_str(), nm) == 0 && sameBound(s)) { ds = &s; break; }
                if (!ds)
                    for (const auto& s : a_disk->shapes)
                        if (sameBound(s)) { ds = &s; byBound = true; break; }
                if (!ds && *nm)
                    for (const auto& s : a_disk->shapes)
                        if (_stricmp(s.name.c_str(), nm) == 0 && s.bound[3] == 0.f && !s.xyz.empty()) { ds = &s; byName = true; break; }
                if (!ds) dk = 3;
                else if (ds->xyz.empty()) dk = 4;
                else {
                    const std::size_t at = a_out.size();
                    bool              in = true;
                    for (std::size_t i = 0; in && i + 2 < ds->xyz.size(); i += 3) {
                        float o[3];
                        Apply(x, &ds->xyz[i], o);
                        for (const float v : o) in = in && std::isfinite(v) && v >= -500.f && v <= 500.f;
                        if (in) a_out.insert(a_out.end(), { o[0], o[1], o[2] });
                    }
                    if (in) {
                        ++a_c.disk;
                        a_c.byBound += byBound ? 1 : 0;
                        a_byName += byName ? 1 : 0;
                        a_c.cpuNotTaken += rv == 0 ? 1 : 0;
                        if (a_edge && !ds->tri.empty()) EdgeSamples(a_out.data() + at, ds->xyz.size() / 3, ds->tri, kEdgeStepU, *a_edge);
                        return;
                    }
                    a_out.resize(at);
                    dk = 5;
                }
            }
            if (rv == 0) {
                for (std::size_t i = 0; i + 2 < loc.size(); i += 3) {
                    float o[3];
                    Apply(x, &loc[i], o);
                    a_out.insert(a_out.end(), { o[0], o[1], o[2] });
                }
                ++a_c.cpu;
                return;
            }
            ++a_c.dk[dk];
            if (dk == 2 && a_c.fileWhy.empty()) a_c.fileWhy = a_disk->why;
            ++a_c.bound;
        });
    }

    bool MeasureItem(RE::NiAVObject* a_model, const std::string& a_path, ItemFit& a_out, std::string& a_why) {
        const std::string low = LowerOf(a_path);
        if (!low.empty())
            if (const auto it = g_itemFit.find(low); it != g_itemFit.end()) {
                a_out = it->second;
                return true;
            }
        bool            wait = false;
        const DiskFile* df   = ItemDisk(low, a_path, wait);
        if (wait) {
            a_why = fmt::format("its file is read at a later scan ({} new file(s) per scan: sbBuildsPerScan, the breast's spread)", g_itemFilesPer);
            return false;
        }
        std::vector<float> mv, mvE;
        ReadCount          c;
        int                byName = 0;
        CollectItem(a_model, a_model, mv, c, df, &mvE, byName);
        ItemFit f;
        if (c.cpu + c.disk > 0) {
            const PieceFit pf = PiecesOf(mv, &mvE);
            f.caps   = pf.caps;
            f.pieces = pf.pieces;
            f.flat   = pf.flat;
            f.uncut  = pf.uncut;
            if (f.caps.empty()) {
                const Fit ft = FitLine(mv);
                if (ft.ok) {
                    float e0[3], e1[3];
                    for (int k = 0; k < 3; ++k) { e0[k] = ft.mean[k] + ft.tMin * ft.axis[k]; e1[k] = ft.mean[k] + ft.tMax * ft.axis[k]; }
                    f.caps.push_back(InsetCap(e0, e1, ft.r90));
                }
            }
            f.real = !f.caps.empty();
        }
        f.rMin = f.caps.empty() ? 0.f : 1e30f;
        for (const Cap& cp : f.caps) {
            const float d[3] = { cp.b[0] - cp.a[0], cp.b[1] - cp.a[1], cp.b[2] - cp.a[2] };
            f.lenU += std::sqrt(Dot3(d, d)) + 2.f * cp.r;
            f.rMin = (std::min)(f.rMin, cp.r);
            f.rMax = (std::max)(f.rMax, cp.r);
        }
        f.src = SrcText(c) + (byName ? fmt::format("; {} skinned shape(s) matched by name (their skin partition)", byName) : std::string()) +
                (c.bound ? fmt::format("; {} shape(s) not read: LEFT OUT (no bound is taken for an item)", c.bound) : std::string());
        if (!low.empty()) g_itemFit.emplace(low, f);
        a_out = std::move(f);
        return true;
    }
    std::string ItemCapsText(const ItemFit& a_f) {
        if (!a_f.real) return "NO capsule: no drawn shape of it gave real vertices";
        return fmt::format("{} capsule(s), {:.1f} u in all, r {:.2f}-{:.2f} u ({} piece(s){}{})", a_f.caps.size(), a_f.lenU, a_f.rMin, a_f.rMax,
                           a_f.pieces, a_f.flat ? fmt::format(", {} flat: a raft of three", a_f.flat) : std::string(),
                           a_f.uncut ? fmt::format(", rafts NOT cut: {} would pass {}", a_f.uncut, kCapsPerCloud) : std::string());
    }

    void PlaceCaps(const std::vector<Cap>& a_caps, const RE::NiAVObject* a_o, std::uint8_t a_item, std::vector<CensusSeg>& a_out) {
        float R[9];
        E::RotFromNi(a_o->world.rotate, R);
        const float t[3] = { a_o->world.translate.x, a_o->world.translate.y, a_o->world.translate.z };
        const float s    = a_o->world.scale;
        for (const Cap& c : a_caps) {
            CensusSeg g{};
            float     ra[3], rb[3];
            MulV(R, c.a, ra);
            MulV(R, c.b, rb);
            bool ok = true;
            for (int k = 0; k < 3; ++k) {
                g.a[k] = (t[k] + s * ra[k]) * kToHavok;
                g.b[k] = (t[k] + s * rb[k]) * kToHavok;
                ok     = ok && std::isfinite(g.a[k]) && std::isfinite(g.b[k]);
            }
            g.r    = c.r * s * kToHavok;
            g.item = a_item;
            if (ok && std::isfinite(g.r)) a_out.push_back(g);
        }
    }

    struct GameBody {
        std::string   node, col, body;
        void*         hk{ nullptr };
        E::ShapeRead* sr{ nullptr };
        int           kind{ 0 }, n{ 0 };
        float         h[3]{};
        bool          fromBounds{ false }, read{ false }, inWorld{ false };
        std::uint32_t word{ 0 };
    };
    void GameBodiesUnder(RE::NiAVObject* a_o, int a_depth, std::vector<GameBody>& a_out) {
        if (!a_o || a_depth > 40) return;
        if (auto* col = a_o->collisionObject.get()) {
            GameBody          g;
            const RE::NiRTTI* rc = col->GetRTTI();
            g.node = NameOf(a_o);
            g.col  = rc && rc->GetName() ? rc->GetName() : "?";
            auto*             ni = col->AsBhkNiCollisionObject();
            auto*             wo = ni ? ni->body.get() : nullptr;
            const RE::NiRTTI* rb = wo ? wo->GetRTTI() : nullptr;
            g.body = rb && rb->GetName() ? rb->GetName() : (wo ? "?" : "no body");
            if (wo && (g.body == "bhkRigidBody" || g.body == "bhkRigidBodyT")) g.hk = E::HkOf(wo);
            a_out.push_back(std::move(g));
        }
        if (auto* n = a_o->AsNode())
            for (auto& c : n->GetChildren())
                if (c) GameBodiesUnder(c.get(), a_depth + 1, a_out);
    }

    void ReadGameBodies(std::vector<GameBody>& a_g, RE::bhkWorld* a_bw) {
        if (!a_bw) return;
        E::ShapeRead sr;
        E::WorldReadLock lock(a_bw);
        for (auto& g : a_g) {
            if (!g.hk) continue;
            const auto* hb = static_cast<const RE::hkpRigidBody*>(g.hk);
            g.word    = hb->collidable.broadPhaseHandle.collisionFilterInfo.filter;
            g.inWorld = hb->world != nullptr;
            g.read    = true;
            if (E::ReadShapeLocal(g.hk, sr)) {
                g.kind       = sr.kind;
                g.n          = sr.n;
                g.fromBounds = sr.fromBounds;
                for (int k = 0; k < 3; ++k) g.h[k] = sr.h[k] / kToHavok;
            }
        }
    }
    std::string GameBodiesText(const std::vector<GameBody>& a_g, std::uint16_t a_grp, bool a_world) {
        if (a_g.empty()) return "none";
        if (!a_world) return fmt::format("{} (her cell has no physics world: not read)", a_g.size());
        std::string s;
        for (const auto& g : a_g) {
            const std::uint32_t grp = g.word >> 16;
            s += fmt::format("{}'{}' {}/{} ", s.empty() ? "" : "; ", g.node, g.col, g.body);
            if (!g.read) { s += "(not a rigid body: not read)"; continue; }
            s += fmt::format("shape {} word layer {} part {} group 0x{:04X} ({}) - in a physics world: {}",
                             g.kind == 2 ? fmt::format("capsules {}", g.n)
                             : g.kind == 1 ? fmt::format("{} h ({:.1f} {:.1f} {:.1f}) u", g.fromBounds ? "its bounds as a box" : "box", g.h[0], g.h[1], g.h[2])
                                           : std::string("not read"),
                             g.word & 0x7Fu, (g.word >> 8) & 0x1Fu, grp, grp == a_grp ? "her group" : "NOT hers", g.inWorld ? "YES" : "no");
        }
        return s;
    }

    constexpr int         kCbN = 17;
    constexpr int         kCbSlot[kCbN] = { 3, 7, 6, 5, 4, 2, 2, 1, 1, 0, 0, 8, 8, 9, 9, 10, 10 };
    constexpr bool        kCbLeft[kCbN] = { false, false, false, false, false, true, false, true, false, true, false, true, false, true, false, true, false };
    constexpr const char* kCbName[kCbN] = { "head", "neck", "spine2", "spine1", "spine0", "upper arm L", "R", "forearm L", "R", "hand L", "R",
                                            "thigh L", "R", "calf L", "R", "foot L", "R" };
    struct CItem {
        int              obj{ -1 };
        std::uintptr_t   model{ 0 };
        int              kind{ 0 };
        std::string      path, node, mov, cme;
        bool             hasScb{ false };
        std::vector<Cap> capsM, capsS;
        std::string      lastParent;
        bool             movOk{ false };
        float            movR0[9]{}, movT0[3]{};
        int              gb{ 0 }, gbWorld{ 0 };

        int              frames{ 0 }, onBack{ 0 }, inHand{ 0 }, hidden{ 0 };
        int              pcwFrames{ 0 }, hair0{ 0 }, hair2{ 0 }, cloth0{ 0 }, cloth2{ 0 };
        std::uint64_t    pcwLast{ 0 }, hair0Last{ 0 }, hair2Last{ 0 }, cloth0Last{ 0 }, cloth2Last{ 0 };
        float            hairU{ 1e9f }, clothU{ 1e9f }, shapeU{ 1e9f };
        std::uint32_t    hairGrp{ 0 }, clothGrp{ 0 };
        float            body[kCbN];
        float            cbpcDeg{ 0.f }, cbpcU{ 0.f };

        std::uint64_t    segFrame{ 0 };
        float            hairUH{ 1e9f }, clothUH{ 1e9f };
        std::uint32_t    hairGrpH{ 0 }, clothGrpH{ 0 };
        int              pcwFramesH{ 0 }, hair0H{ 0 }, hair2H{ 0 }, cloth0H{ 0 }, cloth2H{ 0 };
        std::uint64_t    pcwLastH{ 0 }, hair0LastH{ 0 }, hair2LastH{ 0 }, cloth0LastH{ 0 }, cloth2LastH{ 0 };
        CItem() { for (float& b : body) b = 1e9f; }
    };
    struct CNpc {
        std::uint32_t          id{ 0 };
        std::string            name;
        bool                   male{ false };
        const void*            root3D{ nullptr };
        std::uint16_t          group{ 0 };
        std::vector<CItem>     items;
        std::uint64_t          segFrame{ 0 };
        std::vector<CensusSeg> segs;
        bool                   seen{ false };
        std::uint32_t          pcwGen{ 0 };
        CensusPcw              pcw{};

        RE::NiPointer<RE::NiAVObject> cbRoot;
        RE::NiPointer<RE::NiAVObject> cbNode[kCbN];
        bool                          cbRead{ false };

        int                           hipItem{ -1 };
        int                           hipCls{ -1 }, hipCaps{ 0 };
        bool                          hipDrawn{ false };
        int                           hipFrames{ 0 }, hipPcwFrames{ 0 }, hipHair0{ 0 }, hipHair2{ 0 }, hipCloth0{ 0 }, hipCloth2{ 0 };
        std::uint64_t                 hipSegFrame{ 0 }, hipPcwLast{ 0 }, hipHair0Last{ 0 }, hipHair2Last{ 0 }, hipCloth0Last{ 0 }, hipCloth2Last{ 0 };
        float                         hipHairU{ 1e9f }, hipClothU{ 1e9f }, hipShapeU{ 1e9f };
        std::uint32_t                 hipHairGrp{ 0 }, hipClothGrp{ 0 };
    };
    std::vector<CNpc> g_census;
    int               g_backLevel = 0;
    double            g_cenScanUs = 0.0, g_cenScanMax = 0.0, g_cenFrameUs = 0.0, g_cenFrameMax = 0.0, g_cenPcwUs = 0.0, g_cenPcwMax = 0.0;
    int               g_cenScanN = 0, g_cenFrameN = 0, g_cenPcwN = 0;
    double UsSince(std::chrono::steady_clock::time_point a_t0) {
        return std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - a_t0).count();
    }
    CNpc* FindCensus(std::uint32_t a_id) {
        for (auto& n : g_census)
            if (n.id == a_id) return &n;
        return nullptr;
    }

    void RetireCensusNodes(CNpc& a_n) {
        if (FrameLanes::HeldListOn()) {
            FrameLanes::HeldTree t;
            for (auto& nd : a_n.cbNode) t.Take(nd);
            t.root = std::move(a_n.cbRoot);
            FrameLanes::DeferRelease(std::move(t));
        }
        for (auto& nd : a_n.cbNode) nd.reset();
        a_n.cbRoot.reset();
        a_n.cbRead = false;
    }

    void* BodyOfNode(RE::NiAVObject* a_node) {
        if (!a_node) return nullptr;
        auto* colObj = a_node->collisionObject.get();
        if (!colObj) return nullptr;
        auto* body = static_cast<RE::bhkCollisionObject*>(colObj)->GetRigidBody();
        return body ? body->GetRigidBody() : nullptr;
    }
    void CensusGone(const CNpc& a_n, const CItem& a_i, const char* a_why) {
        if (PpbBreast::Tuning::Get().log >= 1.f)
            logger::info("WPNB GONE {:08X} '{}' {}: '{}' - {}", a_n.id, a_n.name, kKindName[a_i.kind], a_i.path, a_why);
    }

    bool CensusMeasure(const CNpc& a_n, CItem& a_i, RE::Actor* a_actor, RE::NiAVObject* a_root, RE::NiAVObject* a_model) {
        ItemFit     fit;
        std::string why;
        if (!MeasureItem(a_model, a_i.path, fit, why)) return false;
        a_i.capsM = fit.caps;
        RE::NiAVObject* node = a_model->parent;
        a_i.node       = NameOf(node);
        a_i.lastParent = a_i.node;
        RE::NiAVObject* mov = nullptr;
        {
            RE::NiAVObject* p = node ? node->parent : nullptr;
            for (int k = 0; p && k < 8; ++k, p = p->parent)
                if (StartsWith(p, "MOV ")) { mov = p; break; }
        }
        RE::NiAVObject* cme = mov ? mov->parent : nullptr;
        a_i.mov = NameOf(mov);
        a_i.cme = NameOf(cme);
        float movDeg = 0.f, movAx[3]{ 0.f, 0.f, 1.f };
        if (mov) {
            E::RotFromNi(mov->local.rotate, a_i.movR0);
            a_i.movT0[0] = mov->local.translate.x; a_i.movT0[1] = mov->local.translate.y; a_i.movT0[2] = mov->local.translate.z;
            a_i.movOk = true;
            AxisAngle(a_i.movR0, movDeg, movAx);
        }

        static const RE::BSFixedString s_scb("Scb");
        RE::NiAVObject* scb = nullptr;
        if (auto* nn = node ? node->AsNode() : nullptr)
            for (auto& ch : nn->GetChildren())
                if (ch && ch->name == s_scb) { scb = ch.get(); break; }
        std::string scbText = "none";
        if (scb) {
            a_i.hasScb = true;
            bool               wait = false;
            const std::string  low  = LowerOf(a_i.path);
            const DiskFile*    df   = ItemDisk(low, a_i.path, wait);
            std::vector<float> sv, svE;
            ReadCount          cS;
            int                byName = 0;
            CollectItem(scb, node, sv, cS, df, &svE, byName);
            if (cS.cpu + cS.disk > 0) a_i.capsS = PiecesOf(sv, &svE).caps;
            scbText = a_i.capsS.empty() ? fmt::format("present, no capsule ({})", SrcText(cS))
                                        : fmt::format("{} capsule(s) {} ({})", a_i.capsS.size(), CapsText(a_i.capsS.data(), static_cast<int>(a_i.capsS.size())), SrcText(cS));
        }

        std::vector<GameBody> gbs;
        GameBodiesUnder(a_model, 0, gbs);
        auto*          cell = a_actor->GetParentCell();
        RE::bhkWorld*  bw   = cell ? cell->GetbhkWorld() : nullptr;
        ReadGameBodies(gbs, bw);
        a_i.gb      = static_cast<int>(gbs.size());
        a_i.gbWorld = 0;
        for (const auto& g : gbs) a_i.gbWorld += g.inWorld ? 1 : 0;
        if (PpbBreast::Tuning::Get().log >= 1.f) {
            const int   where = WhereOf(a_i.node.c_str());
            const bool  cull  = CulledOnChain(a_model, a_root);
            float       of    = 1.f;
            const std::string chain = ScaleChainText(a_model, a_root, of);
            logger::info("WPNB ITEM {:08X} '{}' ({}) {} (biped {}) '{}' on '{}' - {}{} | socket: {} | read: {} -> {}{} | Scb: {} | game bodies on it: {}",
                         a_n.id, a_n.name, a_n.male ? "male" : "female", kKindName[a_i.kind], a_i.obj, a_i.path, a_i.node, WhereText(where, a_i.node),
                         (cull || of < kHiddenOfHer) ? fmt::format(", HIDDEN: drawn at {:.4f} of her size{}", of, cull ? ", culled" : "") : std::string(),
                         mov ? fmt::format("MOV '{}' (CBPC's bone name) under '{}' (style '{}'; the hip chain test would {}) - MOV local T ({:.2f} {:.2f} {:.2f}) "
                                           "R {:.1f} deg about ({:.2f} {:.2f} {:.2f})", a_i.mov, a_i.cme, MovStyle(a_i.mov, a_i.node),
                                           StartsWith(cme, "CME Weapon") ? "pass" : "refuse: not `CME Weapon`", a_i.movT0[0], a_i.movT0[1], a_i.movT0[2],
                                           movDeg, movAx[0], movAx[1], movAx[2])
                             : std::string("no `MOV ` node within 8 parents of its node (not a CBPC-swung socket)"),
                         fit.src, ItemCapsText(fit),
                         fit.real ? " " + CapsText(fit.caps.data(), static_cast<int>(fit.caps.size())) : std::string(),
                         scbText, GameBodiesText(gbs, a_n.group, bw != nullptr) + " | " + chain);
        }
        return true;
    }

    void CensusNpc(RE::Actor* a_actor, RE::NiAVObject* a_root, RE::BipedAnim& a_b, std::uint16_t a_grp) {
        static const std::array<RE::BSFixedString, 4> s_sheath = { RE::BSFixedString(kSheathName[0]), RE::BSFixedString(kSheathName[1]),
                                                                   RE::BSFixedString(kSheathName[2]), RE::BSFixedString(kSheathName[3]) };
        const std::uint32_t id = a_actor->GetFormID();
        CNpc*               n  = FindCensus(id);
        if (n && n->root3D != a_root) {
            for (const auto& ci : n->items) CensusGone(*n, ci, "her 3D changed (listed again)");
            n->items.clear();
            RetireCensusNodes(*n);
            n->root3D = a_root;
        }
        if (!n) {
            CNpc nn;
            nn.id     = id;
            nn.name   = a_actor->GetName() ? a_actor->GetName() : "";
            auto* base = a_actor->GetActorBase();
            nn.male   = base && base->GetSex() == RE::SEX::kMale;
            nn.root3D = a_root;
            g_census.push_back(std::move(nn));
            n = &g_census.back();
        }
        n->seen  = true;
        n->group = a_grp;
        if (!n->cbRead) {
            for (int j = 0; j < kCbN; ++j) {
                const char* nm = GrabDiag::SlotNodeName(kCbSlot[j], kCbLeft[j]);
                n->cbNode[j].reset(nm ? a_root->GetObjectByName(RE::BSFixedString(nm)) : nullptr);
            }
            n->cbRoot.reset(a_root);
            n->cbRead = true;
        }
        for (auto it = n->items.begin(); it != n->items.end();) {
            auto* pc = a_b.objects[it->obj].partClone.get();
            if (pc && reinterpret_cast<std::uintptr_t>(pc) == it->model) { ++it; continue; }
            CensusGone(*n, *it, "unequipped / dropped (its 3D left her biped object)");
            it = n->items.erase(it);
        }
        for (int o = 0; o < static_cast<int>(RE::BIPED_OBJECTS::kTotal); ++o) {
            auto& bo = a_b.objects[o];
            auto* pc = bo.partClone.get();
            if (!pc || !bo.item) continue;
            const auto m = reinterpret_cast<std::uintptr_t>(pc);
            bool listed = false;
            for (const auto& ci : n->items) listed |= ci.model == m;
            if (listed) continue;
            const int kind = KindOfItem(o, bo.item);
            if (kind < 0) continue;
            if (o >= 33 && o <= 36) {
                bool onHip = false;
                for (const auto& s : s_sheath) onHip |= pc->parent && pc->parent->name == s;
                if (onHip) continue;
            }
            CItem ci;
            ci.obj   = o;
            ci.model = m;
            ci.kind  = kind;
            ci.path  = bo.part && bo.part->GetModel() ? bo.part->GetModel() : "";
            if (!CensusMeasure(*n, ci, a_actor, a_root, pc)) continue;
            n->items.push_back(std::move(ci));
        }
    }

    void CensusFrame() {
        static const RE::BSFixedString s_scb("Scb");
        static E::ShapeRead s_sr[kCbN];
        float R[kCbN][9], P[kCbN][3];
        bool  ok[kCbN];
        void* hk[kCbN];
        for (auto& n : g_census) {
            n.segs.clear();
            n.hipItem = -1;
            auto* a    = RE::TESForm::LookupByID<RE::Actor>(n.id);
            auto* root = a ? a->Get3D(false) : nullptr;
            if (!root || root != n.root3D) continue;
            const auto& bip = a->GetBiped(false);
            auto*       b   = bip.get();
            if (!b) continue;
            for (int k = 0; k < static_cast<int>(n.items.size()); ++k) {
                CItem& ci = n.items[static_cast<std::size_t>(k)];
                auto*  m  = b->objects[ci.obj].partClone.get();
                if (!m || reinterpret_cast<std::uintptr_t>(m) != ci.model) continue;
                RE::NiAVObject*   par = m->parent;
                const std::string pn  = NameOf(par);
                if (pn != ci.lastParent) {
                    const int  wNow = WhereOf(pn.c_str()), wWas = WhereOf(ci.lastParent.c_str());
                    const bool drawn = wNow >= 2 && wWas < 2, sheathed = wWas >= 2 && wNow < 2;
                    if (PpbBreast::Tuning::Get().log >= 1.f) {
                        std::vector<GameBody> gbs;
                        GameBodiesUnder(m, 0, gbs);
                        auto* cell = a->GetParentCell();
                        auto* bw   = cell ? cell->GetbhkWorld() : nullptr;
                        ReadGameBodies(gbs, bw);
                        int inW = 0, rd = 0;
                        for (const auto& g : gbs) { inW += g.inWorld ? 1 : 0; rd += g.read ? 1 : 0; }
                        bool scbLeft = false;
                        if (ci.hasScb && wWas < 2)
                            if (auto* was = root->GetObjectByName(RE::BSFixedString(ci.lastParent.c_str())))
                                if (auto* wn = was->AsNode())
                                    for (auto& ch : wn->GetChildren()) scbLeft |= ch && ch->name == s_scb;
                        const auto ws = a->AsActorState() ? static_cast<int>(a->AsActorState()->GetWeaponState()) : -1;
                        logger::info("WPNB {} {:08X} '{}' {}: '{}' left '{}' -> now on '{}' (weaponState {}) | left behind on '{}': {} | its game body now: {}",
                                     drawn ? "DRAWN" : (sheathed ? "SHEATHED" : "MOVED"), n.id, n.name, kKindName[ci.kind], ci.path, ci.lastParent, pn, ws,
                                     ci.lastParent, scbLeft ? "its Scb" : "nothing",
                                     gbs.empty() ? std::string("none") : (!bw ? std::string("not read (no physics world)")
                                                                              : fmt::format("in a physics world {} of {}", inW, rd)));
                    }
                    ci.lastParent = pn;
                }
                ++ci.frames;
                const int where = WhereOf(pn.c_str());

                const bool hid = CulledOnChain(m, root) || OfHerSize(m, root) < kHiddenOfHer;
                if (hid) ++ci.hidden;
                else if (where == 1) ++ci.onBack;
                else if (where >= 2) ++ci.inHand;
                const auto item = static_cast<std::uint8_t>(k);
                if (!hid) {
                    PlaceCaps(ci.capsM, m, item, n.segs);
                    ci.segFrame = g_frame;
                }
                if (!hid && ci.hasScb && !ci.capsS.empty()) {
                    RE::NiAVObject* nd = (par && pn == ci.node) ? par : root->GetObjectByName(RE::BSFixedString(ci.node.c_str()));
                    bool            has = false;
                    if (auto* nn = nd ? nd->AsNode() : nullptr)
                        for (auto& ch : nn->GetChildren()) has |= ch && ch->name == s_scb;
                    if (has) PlaceCaps(ci.capsS, nd, item, n.segs);
                }

                if (ci.movOk && par && pn == ci.node) {
                    RE::NiAVObject* p = par->parent;
                    for (int q = 0; p && q < 8; ++q, p = p->parent)
                        if (StartsWith(p, "MOV ")) {
                            if (ci.mov == NameOf(p)) {
                                float Rl[9];
                                E::RotFromNi(p->local.rotate, Rl);
                                ci.cbpcDeg = (std::max)(ci.cbpcDeg, AngleDeg(Rl, ci.movR0));
                                const float d3[3] = { p->local.translate.x - ci.movT0[0], p->local.translate.y - ci.movT0[1], p->local.translate.z - ci.movT0[2] };
                                ci.cbpcU = (std::max)(ci.cbpcU, std::sqrt(Dot3(d3, d3)));
                            }
                            break;
                        }
                }
            }

            const std::size_t itemSegs = n.segs.size();
            if (g_level >= 2 && n.items.size() < 255u)
                if (Rig* r = FindRig(n.id); r && r->built && !r->sleep.asleep && r->world)
                    if (Variant* v = VariantOf(*r, r->active); v && v->bhk)
                        if (void* whk = E::HkOf(v->bhk)) {
                            static E::ShapeRead s_hip;
                            float               Rh[9], Ph[3];
                            bool                okH = false;
                            {
                                E::WorldReadLock lock(r->world.get());
                                okH = E::ReadShapeLocal(whk, s_hip) && E::BodyTransform(whk, Rh, Ph);
                            }
                            if (okH && s_hip.kind == 2) {
                                const auto hipItem = static_cast<std::uint8_t>(n.items.size());
                                int        placed  = 0;
                                for (int i = 0; i < s_hip.n && i < E::kMaxListChildren; ++i) {
                                    CensusSeg g{};
                                    MulV(Rh, s_hip.a[i], g.a);
                                    MulV(Rh, s_hip.b[i], g.b);
                                    bool okS = std::isfinite(s_hip.r[i]);
                                    for (int k = 0; k < 3; ++k) {
                                        g.a[k] += Ph[k];
                                        g.b[k] += Ph[k];
                                        okS = okS && std::isfinite(g.a[k]) && std::isfinite(g.b[k]);
                                    }
                                    g.r    = s_hip.r[i];
                                    g.item = hipItem;
                                    if (okS) {
                                        n.segs.push_back(g);
                                        ++placed;
                                    }
                                }
                                if (placed > 0) {
                                    n.hipItem     = hipItem;
                                    n.hipSegFrame = g_frame;
                                    n.hipCls      = r->cls;
                                    n.hipDrawn    = r->active == 2;
                                    n.hipCaps     = placed;
                                    ++n.hipFrames;
                                }
                            }
                        }
            n.segFrame = g_frame;
            if (itemSegs == 0) continue;

            auto*         cell = a->GetParentCell();
            RE::bhkWorld* bw   = cell ? cell->GetbhkWorld() : nullptr;
            if (!bw) continue;
            for (int j = 0; j < kCbN; ++j) hk[j] = BodyOfNode(n.cbNode[j].get());
            {
                E::WorldReadLock lock(bw);
                for (int j = 0; j < kCbN; ++j) ok[j] = hk[j] && E::ReadShapeLocal(hk[j], s_sr[j]) && E::BodyTransform(hk[j], R[j], P[j]);
            }
            for (int j = 0; j < kCbN; ++j) {
                if (!ok[j]) continue;
                for (std::size_t q = 0; q < itemSegs; ++q) {
                    const CensusSeg& s = n.segs[q];
                    const float g = GapToShape(s.a, s.b, s.r, s_sr[j], R[j], P[j]);
                    float&      bm = n.items[s.item].body[j];
                    bm = (std::min)(bm, g);
                }
            }
        }
    }
    void CensusStats(int a_every) {
        int nItems = 0, byKind[kKinds]{}, back = 0, hand = 0, hid = 0, gb = 0, gbw = 0;
        for (auto& n : g_census) {
            for (auto& ci : n.items) {
                ++nItems;
                ++byKind[ci.kind];
                gb += ci.gb;
                gbw += ci.gbWorld;
                const int w = WhereOf(ci.lastParent.c_str());
                back += w == 1 ? 1 : 0;
                hand += w >= 2 ? 1 : 0;
                hid += ci.hidden > 0 ? 1 : 0;
                if (ci.frames > 0) {
                    auto gu = [](float v) { return v >= 1e8f ? std::string("-") : fmt::format("{:.1f}", v); };
                    std::string bodyTxt;
                    for (int j = 0; j < kCbN; ++j) bodyTxt += fmt::format("{}{} {}", j ? ", " : "", kCbName[j], gu(ci.body[j]));
                    const float pf = ci.pcwFrames > 0 ? 100.f / static_cast<float>(ci.pcwFrames) : 0.f;
                    logger::info("WPNB GAP {:08X} '{}' {} ({} frame(s): on her back {} / in a hand {} / hidden {}) | {} | ON HER BACK (or another node): HAIR nearest {} u (group 0x{:04X}), "
                                 "below 0 in {} frame(s) ({:.1f} %), below 2 u in {} | CLOTH nearest {} u (group 0x{:04X}), below 0 in {} ({:.1f} %), below 2 u "
                                 "in {} | HC shapes nearest {} u | HER BODY nearest, u: {} (- = no body) | CBPC's sway of its MOV this window: max {:.1f} deg / "
                                 "{:.2f} u | IN A HAND: HAIR nearest {} u (group 0x{:04X}), below 0 in {} of {} frame(s), below 2 u in {} | CLOTH nearest {} u "
                                 "(group 0x{:04X}), below 0 in {}, below 2 u in {}",
                                 n.id, n.name, kKindName[ci.kind], ci.frames, ci.onBack, ci.inHand, ci.hidden,
                                 ci.pcwFrames ? fmt::format("her PCW gen {} in {} frame(s): {} hair body(ies) in {} group(s), {} cloth, {} shapes", n.pcwGen,
                                                            ci.pcwFrames, n.pcw.nHair, n.pcw.hairGroups, n.pcw.nCloth, n.pcw.nShape)
                                              : std::string("no PCW of hers - no hosted rig: an SMP / FSMP hair, or her rigs in the game's world, never meets a PCW copy"),
                                 gu(ci.hairU), ci.hairGrp, ci.hair0, ci.hair0 * pf, ci.hair2, gu(ci.clothU), ci.clothGrp, ci.cloth0, ci.cloth0 * pf, ci.cloth2,
                                 gu(ci.shapeU), bodyTxt, ci.cbpcDeg, ci.cbpcU, gu(ci.hairUH), ci.hairGrpH, ci.hair0H, ci.pcwFramesH, ci.hair2H,
                                 gu(ci.clothUH), ci.clothGrpH, ci.cloth0H, ci.cloth2H);
                }
                ci.frames = ci.onBack = ci.inHand = ci.hidden = 0;
                ci.pcwFrames = ci.hair0 = ci.hair2 = ci.cloth0 = ci.cloth2 = 0;
                ci.hairU = ci.clothU = ci.shapeU = 1e9f;
                ci.hairGrp = ci.clothGrp = 0;
                for (float& b : ci.body) b = 1e9f;
                ci.cbpcDeg = ci.cbpcU = 0.f;
                ci.pcwFramesH = ci.hair0H = ci.hair2H = ci.cloth0H = ci.cloth2H = 0;
                ci.hairUH = ci.clothUH = 1e9f;
                ci.hairGrpH = ci.clothGrpH = 0;
            }

            if (n.hipFrames > 0) {
                auto        gu = [](float v) { return v >= 1e8f ? std::string("-") : fmt::format("{:.1f}", v); };
                const float pf = n.hipPcwFrames > 0 ? 100.f / static_cast<float>(n.hipPcwFrames) : 0.f;
                logger::info("WPNB HIP {:08X} '{}' {} - LOG ONLY: her hip weapon's raft ({} capsule(s), {} at the last frame) awake in {} frame(s) | {} | HAIR "
                             "nearest {} u (group 0x{:04X}), below 0 in {} frame(s) ({:.1f} %), below 2 u in {} | CLOTH nearest {} u (group 0x{:04X}, row {}), "
                             "below 0 in {} ({:.1f} %), below 2 u in {} | HC shapes nearest {} u | below 0 = that deep INSIDE the piece (- = none in her PCW)",
                             n.id, n.name, (n.hipCls >= 0 && n.hipCls < 4) ? kClassName[n.hipCls] : "weapon", n.hipCaps,
                             n.hipDrawn ? "drawn: its scabbard" : "sheathed", n.hipFrames,
                             n.hipPcwFrames ? fmt::format("her PCW gen {} in {} frame(s): {} hair body(ies) in {} group(s), {} cloth, {} shapes", n.pcwGen,
                                                          n.hipPcwFrames, n.pcw.nHair, n.pcw.hairGroups, n.pcw.nCloth, n.pcw.nShape)
                                            : std::string("no PCW of hers in these frames - no hosted rig: nothing to measure"),
                             gu(n.hipHairU), n.hipHairGrp, n.hipHair0, n.hipHair0 * pf, n.hipHair2, gu(n.hipClothU), n.hipClothGrp, n.hipClothGrp & 7u,
                             n.hipCloth0, n.hipCloth0 * pf, n.hipCloth2, gu(n.hipShapeU));
            }
            n.hipFrames = n.hipPcwFrames = n.hipHair0 = n.hipHair2 = n.hipCloth0 = n.hipCloth2 = 0;
            n.hipHairU = n.hipClothU = n.hipShapeU = 1e9f;
            n.hipHairGrp = n.hipClothGrp = 0;
        }
        if (g_census.empty() && !g_cenScanN) return;
        logger::info("WPNB STATS (every {} frames) CENSUS - LOG ONLY: {} covered NPC(s) carry {} item(s): greatsword {}, battleaxe/warhammer {}, bow {}, "
                     "crossbow {}, quiver {}, staff {}, shield {}, torch {}, one-handed weapon {}, other {} | on a back node {}, in a hand {}, hidden {} | game "
                     "bodies on them {} (in a physics world {}) | item files read {}, not walked {}, skinned shapes read {} | cost: scan avg {:.1f} max {:.1f} "
                     "us, frame avg {:.1f} max {:.1f} us, PCW reads avg {:.1f} max {:.1f} us | written by the census: nothing (no node, no body, no CBPC call)",
                     a_every, g_census.size(), nItems, byKind[1], byKind[2], byKind[3], byKind[4], byKind[5], byKind[6], byKind[7], byKind[8], byKind[9],
                     byKind[0], back, hand, hid, gb, gbw, g_itemFilesRead, g_itemFilesBad, g_itemSkinned,
                     g_cenScanN ? g_cenScanUs / g_cenScanN : 0.0, g_cenScanMax, g_cenFrameN ? g_cenFrameUs / g_cenFrameN : 0.0, g_cenFrameMax,
                     g_cenPcwN ? g_cenPcwUs / g_cenPcwN : 0.0, g_cenPcwMax);
        g_cenScanUs = g_cenScanMax = g_cenFrameUs = g_cenFrameMax = g_cenPcwUs = g_cenPcwMax = 0.0;
        g_cenScanN = g_cenFrameN = g_cenPcwN = 0;
    }

    struct HeldHand {
        int              obj{ -1 };
        std::uintptr_t   model{ 0 };
        int              kind{ 0 };
        std::string      path;
        bool             measured{ false }, real{ false }, gaveUp{ false };
        std::vector<Cap> caps;
        std::string      src, capsTxt, waitWhy;
        void*            tmpl{ nullptr };
        void*            tmplHk{ nullptr };
        std::string      tmplPath;
        float            tmplScale{ 0.f };
        std::uint32_t    tmplWord{ 0 };
        bool             offeredEver{ false };
        bool             now{ false };
        int              frames{ 0 }, offers{ 0 };

        struct Spare { void* tmpl; void* tmplHk; std::string path; float scale; std::uint32_t word; };
        std::vector<Spare> spare;
        int                backState{ 0 };

        void*              sLong{ nullptr };
        void*              sLongHk{ nullptr };
        void*              sHook{ nullptr };
        void*              sHookHk{ nullptr };
        std::string        sPath;
        float              sScale{ 0.f };
        std::uint32_t      sWord{ 0 };
        bool               sNone{ false }, sOffered{ false };
    };
    struct HeldNpc {
        std::uint32_t id{ 0 };
        std::string   name;
        bool          male{ false };
        const void*   root3D{ nullptr };
        std::uint16_t group{ 0 };
        HeldHand      hand[kHeldMax];
        bool          seen{ false };
    };
    std::vector<HeldNpc>                         g_held;
    std::vector<std::pair<std::uint32_t, void*>> g_heldRetired;
    int           g_heldLevel = 0;
    std::uint64_t g_heldMade = 0, g_heldRetiredN = 0, g_heldFailed = 0;
    double        g_heldUs = 0.0, g_heldMax = 0.0;
    int           g_heldN = 0;
    std::uint64_t g_heldReused = 0;
    HeldNpc* FindHeld(std::uint32_t a_id) {
        for (auto& n : g_held)
            if (n.id == a_id) return &n;
        return nullptr;
    }

    void RetireSplit(std::uint32_t a_id, HeldHand& a_h) {
        if (a_h.sOffered) {
            if (a_h.sLongHk) g_heldRetired.push_back({ a_id, a_h.sLongHk });
            if (a_h.sHookHk) g_heldRetired.push_back({ a_id, a_h.sHookHk });
        }
        a_h.sLong = a_h.sLongHk = a_h.sHook = a_h.sHookHk = nullptr;
        a_h.sPath.clear();
        a_h.sScale   = 0.f;
        a_h.sWord    = 0;
        a_h.sNone    = false;
        a_h.sOffered = false;
    }
    void RetireTemplate(std::uint32_t a_id, HeldHand& a_h) {
        RetireSplit(a_id, a_h);
        if (a_h.tmplHk && a_h.offeredEver) g_heldRetired.push_back({ a_id, a_h.tmplHk });
        if (a_h.tmplHk) ++g_heldRetiredN;
        if (a_h.tmplHk) {
            std::erase_if(a_h.spare, [&a_h](const HeldHand::Spare& s) { return s.path == a_h.tmplPath && std::fabs(s.scale - a_h.tmplScale) <= 0.01f * s.scale; });
            a_h.spare.push_back({ a_h.tmpl, a_h.tmplHk, a_h.tmplPath, a_h.tmplScale, a_h.tmplWord });
        }
        a_h.tmpl        = nullptr;
        a_h.tmplHk      = nullptr;
        a_h.tmplPath.clear();
        a_h.tmplScale   = 0.f;
        a_h.tmplWord    = 0;
        a_h.offeredEver = false;
    }

    bool          SplitNow() { return RigWorld::TagBOn() && ObjectHold::WpnTagSplitOn(); }
    std::uint32_t HookWordOf(std::uint16_t a_grp) { return kLayerWpn | (V7Rule::kPartWeaponB << 8) | (static_cast<std::uint32_t>(a_grp) << 16); }
    static_assert(V7Rule::kPartWeapon == kPart, "v7's LONG part = the weapon part 27");

    void* MakeSubsetTemplate(int a_n, const float (*a_a)[3], const float (*a_b)[3], const float* a_r, std::uint64_t a_mask, std::uint32_t a_word, int& a_made) {
        a_made = 0;
        int idx[E::kMaxListChildren];
        for (int i = 0; i < a_n && i < 64 && a_made < E::kMaxListChildren; ++i)
            if (a_mask & (1ull << i)) idx[a_made++] = i;
        if (a_made == 0) return nullptr;
        float        exA[E::kMaxListChildren][3]{}, exB[E::kMaxListChildren][3]{}, exR[E::kMaxListChildren]{};
        E::BodyDesc d;
        d.customEnds = true;
        for (int q = 0; q < 3; ++q) { d.endA[q] = a_a[idx[0]][q]; d.endB[q] = a_b[idx[0]][q]; }
        d.radiusM = a_r[idx[0]];
        for (int j = 1; j < a_made; ++j) {
            for (int q = 0; q < 3; ++q) { exA[j - 1][q] = a_a[idx[j]][q]; exB[j - 1][q] = a_b[idx[j]][q]; }
            exR[j - 1] = a_r[idx[j]];
        }
        if (a_made > 1) {
            d.nExtra = a_made - 1;
            d.extraA = exA;
            d.extraB = exB;
            d.extraR = exR;
        }
        d.keyframed          = true;
        d.comAtOrigin        = true;
        d.massKg             = 1.f;
        d.inertiaIsoKgM2     = 0.01f;
        d.gravityFactor      = 0.f;
        d.linearDamping      = 0.f;
        d.angularDamping     = 0.f;
        d.friction           = kFriction;
        d.restitution        = 0.f;
        d.maxLinearVelocity  = 200.f;
        d.maxAngularVelocity = 500.f;
        d.filterInfo         = a_word;
        void* body = E::CreateCapsuleBodyDetached(d);
        (void)E::TakeListShapeReport();
        return (body && E::HkOf(body)) ? body : nullptr;
    }
    std::string MaskText(int a_n, std::uint64_t a_m, bool a_hook) {
        std::string t;
        for (int i = 0; i < a_n && i < 64; ++i)
            if (((a_m >> i) & 1ull) == (a_hook ? 1ull : 0ull)) t += fmt::format("{}C{}", t.empty() ? "" : " ", i);
        return t;
    }

    void HeldSplitEnsure(HeldNpc& a_n, HeldHand& a_h) {
        const std::uint32_t w = WordOf(a_n.group);
        if (a_h.sPath == a_h.tmplPath && a_h.sScale == a_h.tmplScale && a_h.sWord == w && (a_h.sLongHk || a_h.sNone)) return;
        RetireSplit(a_n.id, a_h);
        a_h.sPath  = a_h.tmplPath;
        a_h.sScale = a_h.tmplScale;
        a_h.sWord  = w;
        const int nc = (std::min)(static_cast<int>(a_h.caps.size()), (std::min)(E::kMaxListChildren, 64));
        const float k = kToHavok * a_h.tmplScale;
        float a[64][3]{}, b[64][3]{}, r[64]{};
        for (int i = 0; i < nc; ++i) {
            for (int q = 0; q < 3; ++q) { a[i][q] = a_h.caps[static_cast<std::size_t>(i)].a[q] * k; b[i][q] = a_h.caps[static_cast<std::size_t>(i)].b[q] * k; }
            r[i] = a_h.caps[static_cast<std::size_t>(i)].r * k;
        }
        const float         P0[3] = { 0.f, 0.f, 0.f };
        const std::uint64_t m     = V7Rule::HookMask(nc, a, b, r, P0, ObjectHold::WpnTagHookFrac());
        const bool          log   = PpbBreast::Tuning::Get().log >= 1.f;
        if (!m) {
            a_h.sNone = true;
            if (log)
                logger::info("WPN TAG SPLIT {:08X} '{}' {} '{}': {} capsule(s) - no hook end at her grip (wpnTagHookFrac {:.2f}): offered WHOLE (part 27, A)",
                             a_n.id, a_n.name, kKindName[a_h.kind], a_h.path, nc, ObjectHold::WpnTagHookFrac());
            return;
        }
        int   nl = 0, nh = 0;
        void* L  = MakeSubsetTemplate(nc, a, b, r, ~m, w, nl);
        void* H  = MakeSubsetTemplate(nc, a, b, r, m, HookWordOf(a_n.group), nh);
        if (!L || !H) {
            a_h.sNone = true;
            logger::warn("WPN TAG SPLIT {:08X} '{}' {}: its split templates could NOT be made - offered WHOLE (part 27) until the item changes", a_n.id, a_n.name,
                         kKindName[a_h.kind]);
            return;
        }
        a_h.sLong   = L;
        a_h.sLongHk = E::HkOf(L);
        a_h.sHook   = H;
        a_h.sHookHk = E::HkOf(H);
        if (log)
            logger::info("WPN TAG SPLIT {:08X} '{}' {} '{}': {} capsule(s) -> LONG (A, part 27) {} | HOOK (B, part 31) {} (her grip end, wpnTagHookFrac {:.2f}) - "
                         "two templates in NO world, offered with the item's pose", a_n.id, a_n.name, kKindName[a_h.kind], a_h.path, nc, MaskText(nc, m, false),
                         MaskText(nc, m, true), ObjectHold::WpnTagHookFrac());
    }
    void MakeTemplate(HeldNpc& a_n, HeldHand& a_h, float a_scale) {
        const bool        had = a_h.tmplHk != nullptr;
        const std::string old = a_h.tmplPath;
        RetireTemplate(a_n.id, a_h);

        for (auto it = a_h.spare.begin(); it != a_h.spare.end(); ++it) {
            if (it->path != a_h.path || !(std::fabs(it->scale - a_scale) <= 0.01f * it->scale)) continue;
            const HeldHand::Spare s = *it;
            a_h.spare.erase(it);
            bool pending = false;
            for (auto r = g_heldRetired.begin(); r != g_heldRetired.end();) {
                if (r->first == a_n.id && r->second == s.tmplHk) {
                    r       = g_heldRetired.erase(r);
                    pending = true;
                } else
                    ++r;
            }
            a_h.tmpl        = s.tmpl;
            a_h.tmplHk      = s.tmplHk;
            a_h.tmplPath    = s.path;
            a_h.tmplScale   = s.scale;
            a_h.tmplWord    = s.word;
            a_h.offeredEver = pending;
            ++g_heldReused;
            if (PpbBreast::Tuning::Get().log >= 1.f)
                logger::info("WPN HELD TEMPLATE {:08X} '{}' {} '{}': REUSED its template x{:.4f} - no new body (L2){}", a_n.id, a_n.name, kKindName[a_h.kind],
                             a_h.path, s.scale, pending ? " | its copy had not left her PCW yet: it stays" : "");
            return;
        }
        static_assert(kCapsPerCloud <= E::kMaxListChildren, "an item's capsules fit ONE bhkListShape (Engine.h)");
        const int   nc = (std::min)(static_cast<int>(a_h.caps.size()), E::kMaxListChildren);
        const float k  = kToHavok * a_scale;
        float exA[E::kMaxListChildren][3]{}, exB[E::kMaxListChildren][3]{}, exR[E::kMaxListChildren]{};
        E::BodyDesc d;
        d.customEnds = true;
        for (int q = 0; q < 3; ++q) { d.endA[q] = a_h.caps[0].a[q] * k; d.endB[q] = a_h.caps[0].b[q] * k; }
        d.radiusM = a_h.caps[0].r * k;
        for (int i = 1; i < nc; ++i) {
            for (int q = 0; q < 3; ++q) { exA[i - 1][q] = a_h.caps[static_cast<std::size_t>(i)].a[q] * k; exB[i - 1][q] = a_h.caps[static_cast<std::size_t>(i)].b[q] * k; }
            exR[i - 1] = a_h.caps[static_cast<std::size_t>(i)].r * k;
        }
        if (nc > 1) {
            d.nExtra = nc - 1;
            d.extraA = exA;
            d.extraB = exB;
            d.extraR = exR;
        }
        d.keyframed          = true;
        d.comAtOrigin        = true;
        d.massKg             = 1.f;
        d.inertiaIsoKgM2     = 0.01f;
        d.gravityFactor      = 0.f;
        d.linearDamping      = 0.f;
        d.angularDamping     = 0.f;
        d.friction           = kFriction;
        d.restitution        = 0.f;
        d.maxLinearVelocity  = 200.f;
        d.maxAngularVelocity = 500.f;
        d.filterInfo         = WordOf(a_n.group);
        void*                     body = E::CreateCapsuleBodyDetached(d);
        const E::ListShapeReport  lr   = E::TakeListShapeReport();
        if (!body || !E::HkOf(body)) {
            ++g_heldFailed;
            a_h.gaveUp = true;
            logger::error("WPN HELD {:08X} '{}' {}: its template could NOT be made ({} capsule(s)) - not offered; tried again when the item in that hand "
                          "changes", a_n.id, a_n.name, kKindName[a_h.kind], nc);
            return;
        }
        a_h.tmpl      = body;
        a_h.tmplHk    = E::HkOf(body);
        a_h.tmplPath  = a_h.path;
        a_h.tmplScale = a_scale;
        a_h.tmplWord  = d.filterInfo;
        ++g_heldMade;
        if (PpbBreast::Tuning::Get().log >= 1.f)
            logger::info("WPN HELD TEMPLATE {:08X} '{}' {} '{}': {} capsule(s) x its scale {:.4f} -> a PPB body in NO world, word {:08X} (layer 56 part 27 group "
                         "{:04X}) - offered to her PCW with its model's pose each frame{}{}", a_n.id, a_n.name, kKindName[a_h.kind], a_h.path, nc, a_scale,
                         d.filterInfo, a_n.group,
                         had ? fmt::format(" | replaced the one for '{}' (its copy comes out of her PCW at its next update)", old) : std::string(),
                         lr.fellBack ? fmt::format(" | *** its capsule list FELL BACK to its first capsule alone: {}", lr.lastFailure) : std::string());
    }

    void HeldScanNpc(RE::Actor* a_actor, RE::NiAVObject* a_root, RE::BipedAnim& a_b, std::uint16_t a_grp, int a_held, int a_back) {
        static const RE::BSFixedString s_hand[kHands] = { RE::BSFixedString(kHandNode[0]), RE::BSFixedString(kHandNode[1]) };
        const std::uint32_t id = a_actor->GetFormID();
        HeldNpc*            n  = FindHeld(id);
        if (!n) {
            HeldNpc nn;
            nn.id     = id;
            nn.name   = a_actor->GetName() ? a_actor->GetName() : "";
            auto* base = a_actor->GetActorBase();
            nn.male   = base && base->GetSex() == RE::SEX::kMale;
            nn.root3D = a_root;
            g_held.push_back(std::move(nn));
            n = &g_held.back();
        }
        n->seen = true;
        if (n->root3D != a_root) {
            n->root3D = a_root;
            for (auto& h : n->hand) { h.obj = -1; h.model = 0; h.now = false; }
        }
        if (a_grp) n->group = a_grp;
        for (int h = 0; h < kHands && a_held > 0; ++h) {
            HeldHand& hh = n->hand[h];
            for (int o = 0; o < static_cast<int>(RE::BIPED_OBJECTS::kTotal); ++o) {
                auto& bo = a_b.objects[o];
                auto* pc = bo.partClone.get();
                if (!pc || !pc->parent || pc->parent->name != s_hand[h]) continue;
                const int kind = KindOfItem(o, bo.item);
                if (kind < 0) continue;
                if (reinterpret_cast<std::uintptr_t>(pc) != hh.model) {
                    hh.obj      = o;
                    hh.model    = reinterpret_cast<std::uintptr_t>(pc);
                    hh.kind     = kind;
                    const std::string path = bo.part && bo.part->GetModel() ? bo.part->GetModel() : "";
                    if (path != hh.path) { hh.measured = false; hh.gaveUp = false; }
                    hh.path     = path;
                }
                break;
            }
            if (hh.obj < 0 || hh.measured) continue;
            auto* m = a_b.objects[hh.obj].partClone.get();
            if (!m || reinterpret_cast<std::uintptr_t>(m) != hh.model) continue;
            ItemFit fit;
            if (!MeasureItem(m, hh.path, fit, hh.waitWhy)) continue;
            hh.measured = true;
            hh.real     = fit.real && !fit.caps.empty();
            hh.caps     = fit.caps;
            hh.src      = fit.src;
            hh.capsTxt  = ItemCapsText(fit) + (fit.real ? " " + CapsText(fit.caps.data(), static_cast<int>(fit.caps.size())) : std::string());
            hh.waitWhy.clear();
        }

        for (int j = 0; j < kBackSlots && a_back >= 2; ++j) {
            HeldHand& hh = n->hand[kHands + j];
            for (int o = 0; o < static_cast<int>(RE::BIPED_OBJECTS::kTotal); ++o) {
                auto& bo = a_b.objects[o];
                auto* pc = bo.partClone.get();
                if (!pc || !pc->parent || pc->parent->name != BackName(j)) continue;
                const int kind = KindOfItem(o, bo.item);
                if (!BackSolidKind(kind)) continue;
                if (reinterpret_cast<std::uintptr_t>(pc) != hh.model) {
                    hh.obj   = o;
                    hh.model = reinterpret_cast<std::uintptr_t>(pc);
                    hh.kind  = kind;
                    const std::string path = bo.part && bo.part->GetModel() ? bo.part->GetModel() : "";
                    if (path != hh.path) { hh.measured = false; hh.gaveUp = false; }
                    hh.path = path;
                }
                break;
            }
            if (hh.obj < 0 || hh.measured) continue;
            auto* m = a_b.objects[hh.obj].partClone.get();
            if (!m || reinterpret_cast<std::uintptr_t>(m) != hh.model) continue;
            ItemFit fit;
            if (!MeasureItem(m, hh.path, fit, hh.waitWhy)) continue;
            hh.measured = true;
            hh.real     = fit.real && !fit.caps.empty();
            hh.caps     = fit.caps;
            hh.src      = fit.src;
            hh.capsTxt  = ItemCapsText(fit) + (fit.real ? " " + CapsText(fit.caps.data(), static_cast<int>(fit.caps.size())) : std::string());
            hh.waitWhy.clear();
        }
    }

    bool BackNow(HeldNpc& a_n, RE::NiAVObject* a_root, RE::BipedAnim* a_b) {
        bool any = false;
        for (int j = 0; j < kBackSlots; ++j) {
            HeldHand&       hh = a_n.hand[kHands + j];
            RE::NiAVObject* m  = (a_b && hh.obj >= 0) ? a_b->objects[hh.obj].partClone.get() : nullptr;
            const bool      on = m && reinterpret_cast<std::uintptr_t>(m) == hh.model && m->parent && m->parent->name == BackName(j);
            hh.now = on && !CulledOnChain(m, a_root) && !(OfHerSize(m, a_root) < kHiddenOfHer);
            any |= hh.now;
            if (hh.now) ++hh.frames;
        }
        return any;
    }

    void BackTemplates(HeldNpc& a_n, RE::BipedAnim* a_b, bool a_log) {
        for (int j = 0; j < kBackSlots; ++j) {
            HeldHand& hh = a_n.hand[kHands + j];
            if (!hh.now || !hh.measured || !hh.real || hh.gaveUp || !a_n.group || !a_b) continue;
            RE::NiAVObject* m = a_b->objects[hh.obj].partClone.get();
            const float     s = m->world.scale;
            if (!(s > 1e-4f) || !std::isfinite(s)) continue;
            if (!hh.tmplHk || hh.tmplPath != hh.path || !(std::fabs(s - hh.tmplScale) <= 0.01f * hh.tmplScale)) MakeTemplate(a_n, hh, s);
            if (!hh.tmplHk) continue;
            const std::uint32_t w = WordOf(a_n.group);
            if (w != hh.tmplWord) {
                E::SetFilterWord(hh.tmplHk, w);
                if (a_log)
                    logger::info("WPNB SOLID REGROUP {:08X} '{}' {}: her group {:04X} -> word {:08X} (her copy takes it at its next update)", a_n.id, a_n.name,
                                 kKindName[hh.kind], a_n.group, w);
                hh.tmplWord = w;
            }
        }
    }

    void BackSay(HeldNpc& a_n, RE::NiAVObject* a_root, bool a_same, RE::BipedAnim* a_b, bool a_log) {
        for (int j = 0; j < kBackSlots; ++j) {
            HeldHand& hh = a_n.hand[kHands + j];
            const int st = !hh.now ? 0 : ((hh.tmplHk && hh.measured && hh.real && !hh.gaveUp && a_n.group) ? 2 : 1);
            if (st == hh.backState) continue;
            const int was = hh.backState;
            hh.backState  = st;
            if (!a_log || hh.obj < 0) continue;
            if (st == 2)
                logger::info("WPNB SOLID {:08X} '{}': '{}' {} on '{}' offered - its own capsules on a PPB body in no world, layer 56 part 27 group {:04X}: her hair "
                             "and cape rest on it, never push it", a_n.id, a_n.name, hh.path, kKindName[hh.kind], kBackNode[j], a_n.group);
            else if (st == 1)
                logger::info("WPNB SOLID {:08X} '{}': '{}' {} on '{}' NOT offered: {}", a_n.id, a_n.name, hh.path, kKindName[hh.kind], kBackNode[j],
                             !hh.measured ? (hh.waitWhy.empty() ? std::string("not measured yet (its file at a later scan)") : hh.waitWhy)
                             : !hh.real   ? std::string("no drawn shape of it gave real vertices (no capsule is guessed)")
                             : hh.gaveUp  ? std::string("its template could not be made")
                             : !a_n.group ? std::string("her group is not known yet")
                                          : std::string("its template waits for its scale"));
            else if (was > 0) {
                RE::NiAVObject* m      = (a_b && hh.obj >= 0) ? a_b->objects[hh.obj].partClone.get() : nullptr;
                const bool      same3D = m && reinterpret_cast<std::uintptr_t>(m) == hh.model;
                const std::string why  = !a_same ? std::string("gone: her 3D changed")
                                        : !same3D ? std::string("gone: it left her biped object (unequipped / dropped)")
                                        : (m->parent && WhereOf(NameOf(m->parent)) >= 2) ? fmt::format("drawn: now on '{}'", NameOf(m->parent))
                                        : (m->parent && m->parent->name == BackName(j))
                                            ? fmt::format("hidden: drawn at {:.4f} of her size{}", OfHerSize(m, a_root), CulledOnChain(m, a_root) ? ", culled" : "")
                                            : fmt::format("moved: now on '{}'", NameOf(m->parent));
                logger::info("WPNB SOLID {:08X} '{}': '{}' {} on '{}' parked ({}) - {}", a_n.id, a_n.name, hh.path, kKindName[hh.kind], kBackNode[j], why,
                             was == 2 ? "its copy PARKS in her PCW" : "nothing was offered");
            }
        }
    }

    void HeldFrame(int a_lvl, int a_back) {
        static const RE::BSFixedString s_hand[kHands] = { RE::BSFixedString(kHandNode[0]), RE::BSFixedString(kHandNode[1]) };
        const bool log = PpbBreast::Tuning::Get().log >= 1.f;
        for (auto& n : g_held) {
            auto*       a    = RE::TESForm::LookupByID<RE::Actor>(n.id);
            auto*       root = a ? a->Get3D(false) : nullptr;
            const bool  same = root && root == n.root3D;
            RE::BipedAnim* b = nullptr;
            if (same) b = a->GetBiped(false).get();
            bool any = false;
            for (int h = 0; h < kHands && a_lvl > 0; ++h) {
                HeldHand&       hh  = n.hand[h];
                const bool      was = hh.now;
                RE::NiAVObject* m   = (b && hh.obj >= 0) ? b->objects[hh.obj].partClone.get() : nullptr;
                const bool      on  = m && reinterpret_cast<std::uintptr_t>(m) == hh.model && m->parent && m->parent->name == s_hand[h];
                hh.now = on && !CulledOnChain(m, root) && !(OfHerSize(m, root) < kHiddenOfHer);
                any |= hh.now;
                if (hh.now) ++hh.frames;
                if (hh.now != was && log) {
                    if (hh.now)
                        logger::info("WPN HELD {:08X} '{}' ({}) {} '{}' {} ('{}'): {} ({}) - {}", n.id, n.name, n.male ? "male" : "female", kKindName[hh.kind],
                                     hh.path, h == 0 ? "IN HER RIGHT HAND" : "IN HER LEFT HAND", kHandNode[h],
                                     hh.measured ? hh.capsTxt : std::string("not measured yet"), hh.measured ? hh.src : hh.waitWhy,
                                     a_lvl < 2 ? std::string("MEASURE ONLY: nothing offered (wpnHeld 1)")
                                     : !hh.measured ? std::string("offered once it is measured (its file at a later scan)")
                                     : !hh.real ? std::string("NOT offered: no drawn shape of it gave real vertices (no capsule is guessed)")
                                     : hh.gaveUp ? std::string("NOT offered: its template could not be made")
                                                 : fmt::format("offered to her PCW as a stand-in: layer 56 part 27 group {:04X}, a PPB body in no world", n.group));
                    else {
                        const auto ws = (same && a->AsActorState()) ? static_cast<int>(a->AsActorState()->GetWeaponState()) : -1;
                        logger::info("WPN HELD PUT AWAY {:08X} '{}' {} '{}': {} (weaponState {}) - {}", n.id, n.name, kKindName[hh.kind], hh.path,
                                     !same ? std::string("her 3D changed")
                                     : !m || reinterpret_cast<std::uintptr_t>(m) != hh.model ? std::string("it left her biped object (unequipped / dropped)")
                                     : on ? std::string("hidden on her hand node")
                                          : fmt::format("the model left '{}', now on '{}'", kHandNode[h], NameOf(m->parent)),
                                     ws, hh.tmplHk && hh.offeredEver ? "not offered now: its copy PARKS in her PCW" : "nothing was offered");
                    }
                }
            }
            const bool anyBack = a_back >= 2 && BackNow(n, root, b);
            if ((a_lvl < 2 || !any) && !anyBack) {
                if (a_back >= 2) BackSay(n, root, same, b, log);
                continue;
            }
            if (std::uint32_t w = 0; BakedCom(a, w))
                if (const auto g = static_cast<std::uint16_t>(w >> 16); g) n.group = g;
            for (int h = 0; h < kHands && a_lvl >= 2 && any; ++h) {
                HeldHand& hh = n.hand[h];
                if (!hh.now || !hh.measured || !hh.real || hh.gaveUp || !n.group) continue;
                RE::NiAVObject* m = b->objects[hh.obj].partClone.get();
                const float     s = m->world.scale;
                if (!(s > 1e-4f) || !std::isfinite(s)) continue;
                if (!hh.tmplHk || hh.tmplPath != hh.path || !(std::fabs(s - hh.tmplScale) <= 0.01f * hh.tmplScale)) MakeTemplate(n, hh, s);
                if (!hh.tmplHk) continue;
                const std::uint32_t w = WordOf(n.group);
                if (w != hh.tmplWord) {
                    E::SetFilterWord(hh.tmplHk, w);
                    if (log)
                        logger::info("WPN HELD REGROUP {:08X} '{}' {}: her group {:04X} -> word {:08X} (her copy takes it at its next update)", n.id, n.name,
                                     kKindName[hh.kind], n.group, w);
                    hh.tmplWord = w;
                }
                if (SplitNow()) HeldSplitEnsure(n, hh);
            }
            if (a_back >= 2) {
                if (anyBack) BackTemplates(n, b, log);
                BackSay(n, root, same, b, log);
            }
        }
    }
    void HeldStats(int a_every, int a_held, int a_back) {
        int npcs = 0, now = 0, offered = 0, measure = 0, notRead = 0, offers = 0, spare = 0;
        int bNow = 0, bOffered = 0, bNotRead = 0, bOffers = 0;
        for (auto& n : g_held) {
            ++npcs;
            for (int hs = 0; hs < kHeldMax; ++hs) {
                HeldHand& hh = n.hand[hs];
                if (hs >= kHands) {
                    if (hh.now) {
                        ++bNow;
                        if (hh.tmplHk) ++bOffered;
                        if (hh.measured && !hh.real) ++bNotRead;
                    }
                    bOffers += hh.offers;
                    spare += static_cast<int>(hh.spare.size());
                    hh.frames = hh.offers = 0;
                    continue;
                }
                if (hh.now) {
                    ++now;
                    if (g_heldLevel >= 2 && hh.tmplHk) ++offered;
                    else if (g_heldLevel < 2) ++measure;
                    if (hh.measured && !hh.real) ++notRead;
                }
                offers += hh.offers;
                spare += static_cast<int>(hh.spare.size());
                hh.frames = hh.offers = 0;
            }
        }
        if (a_held > 0)
        logger::info("WPN HELD STATS (every {} frames, wpnHeld {}): {} covered NPC(s) watched, {} item(s) in a hand now ({} offered with a template, {} measure "
                     "only, {} not read: not offered) | this window: {} offer(s) to her PCW | session: templates made {}, retired {}, failed {} | retired "
                     "waiting for her PCW's next update: {} | HeldFrame avg {:.1f} us, max {:.1f} us over {} frame(s) | reused {}, spare {}", a_every, g_heldLevel, npcs, now,
                     offered, measure, notRead, offers, g_heldMade, g_heldRetiredN, g_heldFailed, g_heldRetired.size(), g_heldN ? g_heldUs / g_heldN : 0.0,
                     g_heldMax, g_heldN, g_heldReused, spare);
        if (a_back >= 2)
            logger::info("WPNB SOLID STATS (every {} frames, wpnBack {}): {} covered NPC(s) watched, {} back item(s) on her back now ({} offered with a "
                         "template, {} not read: not offered) | this window: {} offer(s) to her PCW | the bow is never offered (its middle cut first)", a_every,
                         a_back, npcs, bNow, bOffered, bNotRead, bOffers);
        g_heldUs = g_heldMax = 0.0;
        g_heldN  = 0;
    }

    void CarriedScan(int a_back, int a_held) {
        auto* pl = RE::ProcessLists::GetSingleton();
        if (!pl) return;
        const auto& bt = PpbBreast::Tuning::Get();
        g_itemFiles    = 0;
        g_itemFilesPer = bt.sbBuildsPerScan >= 0.5f ? static_cast<int>(bt.sbBuildsPerScan + 0.5f) : (1 << 30);
        float me[3];
        HmdPos(me);
        for (auto& n : g_census) n.seen = false;
        for (auto& n : g_held) n.seen = false;
        for (auto& h : pl->highActorHandles) {
            auto  ap = h.get();
            auto* a  = ap.get();
            if (!a || a->IsPlayerRef() || a->IsDisabled()) continue;
            auto* root = a->Get3D(false);
            if (!root || PpbApi::IsExcludedActor(a)) continue;
            const auto          p    = a->GetPosition();
            const float         pa[3] = { p.x, p.y, p.z };
            const std::uint32_t id    = a->GetFormID();
            const bool          known = (a_back > 0 && FindCensus(id)) || (a_held > 0 && FindHeld(id)) || (a_back >= 2 && FindHeld(id));
            if (!(Dist3(me, pa) <= ObjectHold::WpnSleepU() * (known ? 1.1f : 1.f))) continue;
            std::uint32_t w = 0;
            if (!BakedCom(a, w)) continue;
            const auto& bip = a->GetBiped(false);
            auto*       b   = bip.get();
            if (!b) continue;
            const auto grp = static_cast<std::uint16_t>(w >> 16);
            if (a_back > 0) CensusNpc(a, root, *b, grp);
            if (a_held > 0 || a_back >= 2) HeldScanNpc(a, root, *b, grp, a_held, a_back);
        }
        for (auto it = g_census.begin(); it != g_census.end();) {
            if (it->seen) { ++it; continue; }
            for (const auto& ci : it->items) CensusGone(*it, ci, "she left the band (beyond wpnSleepU), her 3D went, or PPB does not cover her now");
            RetireCensusNodes(*it);
            it = g_census.erase(it);
        }
        for (auto it = g_held.begin(); it != g_held.end();) {
            if (it->seen) { ++it; continue; }
            for (auto& hh : it->hand) RetireTemplate(it->id, hh);
            it = g_held.erase(it);
        }
    }

    void Carried(int a_back, int a_held) {
        const bool log = PpbBreast::Tuning::Get().log >= 1.f;
        if (a_back != g_backLevel) {
            if (log)
                logger::info("WPNB wpnBack {} (was {}): {}", a_back, g_backLevel,
                             a_back >= 2 ? fmt::format("THE CENSUS + HER VISIBLE BACK ITEMS AS SOLIDS IN HER PCW (B37): every covered NPC within {:.0f} u - "
                                                       "the census as at 1, and each two-hander / staff / crossbow / quiver on her back, not hidden, as its own "
                                                       "capsules on a PPB body in no world (layer 56 part 27, her group); drawn or hidden = its copy parks; never "
                                                       "the bow", ObjectHold::WpnSleepU())
                             : a_back > 0 ? fmt::format("THE CENSUS - LOG ONLY: every covered NPC within {:.0f} u - her back and held items, their sockets, "
                                                      "files, game bodies, gaps to her hosted hair / cloth and body; nothing is moved", ObjectHold::WpnSleepU())
                                        : std::string("the census is OFF"));
            if (a_back == 0) {
                for (auto& n : g_census) RetireCensusNodes(n);
                g_census.clear();
            }
            if (g_backLevel >= 2 && a_back < 2)
                for (auto& n : g_held)
                    for (int j = 0; j < kBackSlots; ++j) {
                        RetireTemplate(n.id, n.hand[kHands + j]);
                        n.hand[kHands + j] = HeldHand{};
                    }
            g_backLevel = a_back;
        }
        if (a_held != g_heldLevel) {
            if (log)
                logger::info("WPN HELD wpnHeld {} (was {}): {}", a_held, g_heldLevel,
                             a_held >= 2 ? std::string("HER HELD ITEMS ARE SOLIDS IN HER PCW - each weapon / bow / staff / crossbow / torch / shield on her "
                                                       "hand node: its own capsules (its file) on a PPB body in no world, offered with its pose (layer 56 "
                                                       "part 27, her group); put away = her copy parks")
                             : a_held == 1 ? std::string("MEASURE ONLY - each covered NPC's held items are measured and their draws watched; nothing offered")
                                           : std::string("OFF - nothing offered; every template that was offered retires (its copy out of her PCW)"));
            if (a_held == 0) {
                if (a_back < 2) {
                    for (auto& n : g_held)
                        for (auto& hh : n.hand) RetireTemplate(n.id, hh);
                    g_held.clear();
                } else
                    for (auto& n : g_held)
                        for (int h = 0; h < kHands; ++h) {
                            RetireTemplate(n.id, n.hand[h]);
                            n.hand[h] = HeldHand{};
                        }
            }
            g_heldLevel = a_held;
        }
        if (a_held == 0 && a_back < 2 && !g_held.empty()) {
            for (auto& n : g_held)
                for (auto& hh : n.hand) RetireTemplate(n.id, hh);
            g_held.clear();
        }
        if (a_back == 0 && a_held == 0) return;
        const auto& bt        = PpbBreast::Tuning::Get();
        const int   scanEvery = (std::max)(1, static_cast<int>(bt.scanEveryFrames + 0.5f));
        if (g_frame % static_cast<std::uint64_t>(scanEvery) == 0) {
            const auto t0 = std::chrono::steady_clock::now();
            CarriedScan(a_back, a_held);
            const double us = UsSince(t0);
            g_cenScanUs += us;
            if (auto* sf = RigWorld::SeatsRec()) sf->wpnCensusUs += us;
            g_cenScanMax = (std::max)(g_cenScanMax, us);
            ++g_cenScanN;
        }
        if (a_back > 0) {
            const auto t0 = std::chrono::steady_clock::now();
            CensusFrame();
            const double us = UsSince(t0);
            g_cenFrameUs += us;
            if (auto* sf = RigWorld::SeatsRec()) sf->wpnCensusUs += us;
            g_cenFrameMax = (std::max)(g_cenFrameMax, us);
            ++g_cenFrameN;
        }
        if (a_held > 0 || a_back >= 2) {
            const auto t0 = std::chrono::steady_clock::now();
            HeldFrame(a_held, a_back);
            const double us = UsSince(t0);
            g_heldUs += us;
            if (auto* sf = RigWorld::SeatsRec()) sf->wpnHeldUs += us;
            g_heldMax = (std::max)(g_heldMax, us);
            ++g_heldN;
        }
        const int every = static_cast<int>(bt.statsEveryFrames + 0.5f);
        if (log && every >= 1 && g_frame % static_cast<std::uint64_t>(every) == 0) {
            if (a_back > 0) CensusStats(every);
            if (a_held > 0 || a_back >= 2) HeldStats(every, a_held, a_back);
        }
    }
}  // namespace

    void OnFrame(float a_dt) {
        ++g_frame;

        if (const int cb = ObjectHold::WpnBackLevel(), ch = ObjectHold::WpnHeldLevel();
            cb > 0 || ch > 0 || cb != g_backLevel || ch != g_heldLevel || !g_census.empty() || !g_held.empty())
            Carried(cb, ch);
        const int lvl = ObjectHold::WpnPhysLevel();
        if (lvl != g_level) {
            if (g_level >= 0) logger::info("WPN wpnPhys {} (was {}): {}", lvl, g_level, LevelText(lvl));
            if (lvl < 2)
                for (auto& r : g_rigs)
                    if (r->built) Down(*r, "wpnPhys is below 2 now", false);
            if (lvl == 0) {
                for (auto& r : g_rigs) { Down(*r, "wpnPhys 0", false); Retire(*r); }
                g_rigs.clear();
            }
            g_level = lvl;
        }
        if (lvl == 0 && g_rigs.empty() && g_jobs.empty() && g_stopped.empty()) return;
        g_wand.store(ObjectHold::PlayerWandPart(), std::memory_order_relaxed);
        g_head.store(ObjectHold::HeadBoxPart(), std::memory_order_relaxed);
        if (lvl == 0) {
            GiveBackOrphans();
            PumpJobs();
            return;
        }
        const auto& bt = PpbBreast::Tuning::Get();
        const int scanEvery = (std::max)(1, static_cast<int>(bt.scanEveryFrames + 0.5f));
        if (g_frame % static_cast<std::uint64_t>(scanEvery) == 0) Scan(lvl, scanEvery);
        RigWorld::SeatFrame* const sf  = RigWorld::SeatsRec();
        const double               sfT = sf ? RigWorld::SeatsNowUs() : 0.0;
        for (auto& r : g_rigs) Tick(*r, lvl, a_dt);
        if (sf) {
            sf->wpnRigs += static_cast<std::uint32_t>(g_rigs.size());
            sf->wpnTickUs += RigWorld::SeatsNowUs() - sfT;
        }
        PumpJobs();
        const int every = static_cast<int>(bt.statsEveryFrames + 0.5f);
        if (bt.log >= 1.f && every >= 1 && g_frame % static_cast<std::uint64_t>(every) == 0) Stats(lvl);
    }

    int FilterDecision(std::uint32_t a_infoA, std::uint32_t a_infoB) {
        if (g_live.load(std::memory_order_relaxed) <= 0) return 0;
        const bool wa = (a_infoA & 0x7Fu) == kLayerWpn && ((a_infoA >> 8) & 0x1Fu) == kPart;
        const bool wb = (a_infoB & 0x7Fu) == kLayerWpn && ((a_infoB >> 8) & 0x1Fu) == kPart;
        if (!wa && !wb) return 0;
        const std::uint32_t w = wa ? a_infoA : a_infoB, o = wa ? a_infoB : a_infoA;
        int kind = -1;
        const int d = DecidePair(w, o, g_mask[(w >> 16) & 0xFFFFu].load(std::memory_order_relaxed), g_wand.load(std::memory_order_relaxed),
                                 g_head.load(std::memory_order_relaxed), kind);
        if (d == 1 && kind >= 0 && kind < 8) {
            g_pair[kind].fetch_add(1u, std::memory_order_relaxed);
            if (kind == 1) {
                g_herPart[(w >> 16) & 0xFFFFu].fetch_or(1u << ((o >> 8) & 0x1Fu), std::memory_order_relaxed);
                g_herCount[(w >> 16) & 0xFFFFu].fetch_add(1u, std::memory_order_relaxed);
            }
        }
        return d;
    }

    void* ActiveBodyOf(std::uint32_t a_refId) {
        if (g_level < 2 || g_rigs.empty()) return nullptr;
        Rig* r = FindRig(a_refId);
        if (!r || !r->built || r->sleep.asleep) return nullptr;
        Variant* v = VariantOf(*r, r->active);
        return v ? E::HkOf(v->bhk) : nullptr;
    }

    void ClearOnLoad() {
        for (auto& r : g_rigs) { Down(*r, "a game is being loaded", false); Retire(*r); }
        g_rigs.clear();

        std::erase_if(g_jobs, [](const std::shared_ptr<Job>& j) { return j->stop; });
        for (auto& j : g_jobs) j->state.store(0, std::memory_order_release);
        const auto left = std::vector<std::pair<RE::FormID, std::string>>(g_stopped.begin(), g_stopped.end());
        for (const auto& e : left) QueueCbpc(e.first, e.second, false);
        g_live.store(0, std::memory_order_relaxed);
        if (g_maskUsed) {
            for (auto& m : g_mask) m.store(0u, std::memory_order_relaxed);
            for (auto& m : g_herPart) m.store(0u, std::memory_order_relaxed);
            for (auto& m : g_herCount) m.store(0u, std::memory_order_relaxed);
            g_maskUsed = false;
        }

        for (auto& n : g_census) RetireCensusNodes(n);
        g_census.clear();
        g_held.clear();
        g_heldRetired.clear();
        std::lock_guard<std::mutex> lk(g_contactMx);
        g_contact.clear();
    }
    int ContactCloudOf(std::uint32_t a_refId, int a_cfCls, float* a_xyz, int a_max, std::uint64_t& a_ver, std::uint64_t& a_nameKey) {
        a_ver     = 0;
        a_nameKey = 0;
        if (a_cfCls < 0 || a_cfCls > 3) return 0;
        std::lock_guard<std::mutex> lk(g_contactMx);
        const auto it = g_contact.find((static_cast<std::uint64_t>(a_refId) << 2) | static_cast<std::uint64_t>(a_cfCls));
        if (it == g_contact.end()) return 0;
        const int n = static_cast<int>(it->second.xyz.size() / 3);
        a_ver     = it->second.ver;
        a_nameKey = it->second.nameKey;
        if (a_xyz && a_max >= n && n > 0) std::memcpy(a_xyz, it->second.xyz.data(), sizeof(float) * 3 * static_cast<std::size_t>(n));
        return n;
    }

    int CensusSegsOf(std::uint32_t a_refId, const CensusSeg** a_out) {
        if (a_out) *a_out = nullptr;
        if (g_census.empty() || !a_out) return 0;
        const CNpc* n = FindCensus(a_refId);
        if (!n || n->segFrame != g_frame || n->segs.empty()) return 0;
        *a_out = n->segs.data();
        return static_cast<int>(n->segs.size());
    }
    void CensusBook(std::uint32_t a_refId, std::uint32_t a_pcwGen, const CensusPcw& a_pcw, const CensusGap* a_g, int a_nItems, double a_us) {
        g_cenPcwUs += a_us;
        g_cenPcwMax = (std::max)(g_cenPcwMax, a_us);
        ++g_cenPcwN;
        CNpc* n = FindCensus(a_refId);
        if (!n || !a_g) return;
        n->pcwGen = a_pcwGen;
        n->pcw    = a_pcw;

        auto once = [](std::uint64_t& a_last, int& a_count) {
            if (a_last != g_frame) { a_last = g_frame; ++a_count; }
        };
        for (int i = 0; i < a_nItems && i < static_cast<int>(n->items.size()); ++i) {
            CItem&           ci = n->items[static_cast<std::size_t>(i)];
            const CensusGap& g  = a_g[i];
            if (ci.segFrame != g_frame) continue;
            if (WhereOf(ci.lastParent.c_str()) >= 2) {
                once(ci.pcwLastH, ci.pcwFramesH);
                if (g.hairU < ci.hairUH) { ci.hairUH = g.hairU; ci.hairGrpH = g.hairGroup; }
                if (g.clothU < ci.clothUH) { ci.clothUH = g.clothU; ci.clothGrpH = g.clothGroup; }
                ci.shapeU = (std::min)(ci.shapeU, g.shapeU);
                if (g.hairU < 0.f) once(ci.hair0LastH, ci.hair0H);
                if (g.hairU < 2.f) once(ci.hair2LastH, ci.hair2H);
                if (g.clothU < 0.f) once(ci.cloth0LastH, ci.cloth0H);
                if (g.clothU < 2.f) once(ci.cloth2LastH, ci.cloth2H);
                continue;
            }
            once(ci.pcwLast, ci.pcwFrames);
            if (g.hairU < ci.hairU) { ci.hairU = g.hairU; ci.hairGrp = g.hairGroup; }
            if (g.clothU < ci.clothU) { ci.clothU = g.clothU; ci.clothGrp = g.clothGroup; }
            ci.shapeU = (std::min)(ci.shapeU, g.shapeU);
            if (g.hairU < 0.f) once(ci.hair0Last, ci.hair0);
            if (g.hairU < 2.f) once(ci.hair2Last, ci.hair2);
            if (g.clothU < 0.f) once(ci.cloth0Last, ci.cloth0);
            if (g.clothU < 2.f) once(ci.cloth2Last, ci.cloth2);
        }

        if (n->hipItem >= 0 && n->hipItem < a_nItems && n->hipSegFrame == g_frame) {
            const CensusGap& g = a_g[n->hipItem];
            once(n->hipPcwLast, n->hipPcwFrames);
            if (g.hairU < n->hipHairU) { n->hipHairU = g.hairU; n->hipHairGrp = g.hairGroup; }
            if (g.clothU < n->hipClothU) { n->hipClothU = g.clothU; n->hipClothGrp = g.clothGroup; }
            n->hipShapeU = (std::min)(n->hipShapeU, g.shapeU);
            if (g.hairU < 0.f) once(n->hipHair0Last, n->hipHair0);
            if (g.hairU < 2.f) once(n->hipHair2Last, n->hipHair2);
            if (g.clothU < 0.f) once(n->hipCloth0Last, n->hipCloth0);
            if (g.clothU < 2.f) once(n->hipCloth2Last, n->hipCloth2);
        }
    }
    float GapToShape(const float a_a[3], const float a_b[3], float a_rM, const PpbBreast::Engine::ShapeRead& a_sr, const float a_R[9], const float a_P[3]) {
        const float g = GapToParts(a_a, a_b, a_rM, a_sr.kind, (std::min)(a_sr.n, E::kMaxListChildren), a_sr.a, a_sr.b, a_sr.r, a_sr.c, a_sr.h, a_R, a_P);
        return g >= 1e29f ? 1e9f : g / kToHavok;
    }

    int HipSplitOf(std::uint32_t a_refId, HeldSrc* a_out, int a_max) {
        if (!a_out || a_max < 2 || !SplitNow() || g_level < 2 || g_rigs.empty()) return 0;
        Rig* r = FindRig(a_refId);
        if (!r || !r->built || r->sleep.asleep || !r->world || !r->anchor) return 0;
        Variant* v = VariantOf(*r, r->active);
        if (!v || !v->bhk) return 0;
        void* const whk = E::HkOf(v->bhk);
        void* const ahk = E::HkOf(r->anchor);
        if (!whk || !ahk) return 0;
        static E::ShapeRead s_sr;
        float               R[9], P[3], AR[9], AP[3];
        bool                ok = false;
        {
            E::WorldReadLock lock(r->world.get());
            ok = E::ReadShapeLocal(whk, s_sr) && E::BodyTransform(whk, R, P) && E::BodyTransform(ahk, AR, AP);
        }
        if (!ok || s_sr.kind != 2 || s_sr.n < 2) return 0;
        bool fin = true;
        for (int k = 0; k < 3; ++k) fin = fin && std::isfinite(P[k]) && std::isfinite(AP[k]);
        for (const float x : R) fin = fin && std::isfinite(x);
        if (!fin) return 0;
        const int n = (std::min)(s_sr.n, (std::min)(E::kMaxListChildren, 64));

        std::uint64_t sig = 1469598103934665603ull ^ static_cast<std::uint64_t>(n) ^ (static_cast<std::uint64_t>(r->group) << 32);
        auto mix = [&sig](float a_f) { sig = (sig ^ static_cast<std::uint64_t>(static_cast<std::int64_t>(std::lround(a_f * 1.0e4f)))) * 1099511628211ull; };
        for (int i = 0; i < n; ++i) {
            for (int k = 0; k < 3; ++k) { mix(s_sr.a[i][k]); mix(s_sr.b[i][k]); }
            mix(s_sr.r[i]);
        }
        mix(ObjectHold::WpnTagHookFrac());
        if (r->splitFor != whk || r->splitSig != sig) {
            if (r->splitOffered) {
                if (r->splitLongHk) g_heldRetired.push_back({ r->actorId, r->splitLongHk });
                if (r->splitHookHk) g_heldRetired.push_back({ r->actorId, r->splitHookHk });
            }
            r->splitLong = r->splitLongHk = r->splitHook = r->splitHookHk = nullptr;
            r->splitOffered = false;
            r->splitFor     = whk;
            r->splitSig     = sig;

            const float d[3] = { AP[0] - P[0], AP[1] - P[1], AP[2] - P[2] };
            float       pa[3];
            MulVT(R, d, pa);
            const std::uint64_t m   = V7Rule::HookMask(n, s_sr.a, s_sr.b, s_sr.r, pa, ObjectHold::WpnTagHookFrac());
            const bool          log = PpbBreast::Tuning::Get().log >= 1.f;
            r->splitNone            = m == 0;
            if (m) {
                int   nl = 0, nh = 0;
                void* L  = MakeSubsetTemplate(n, s_sr.a, s_sr.b, s_sr.r, ~m, WordOf(r->group), nl);
                void* H  = MakeSubsetTemplate(n, s_sr.a, s_sr.b, s_sr.r, m, HookWordOf(r->group), nh);
                if (L && H) {
                    r->splitLong   = L;
                    r->splitLongHk = E::HkOf(L);
                    r->splitHook   = H;
                    r->splitHookHk = E::HkOf(H);
                } else {
                    r->splitNone = true;
                    logger::warn("WPN TAG SPLIT {:08X} '{}' hip: its split templates could NOT be made - its body offered WHOLE (part 27) until it changes",
                                 r->actorId, r->actorName);
                }
            }
            if (log)
                logger::info("WPN TAG SPLIT {:08X} '{}' hip ({}): {} capsule(s) of its {} body -> {}", r->actorId, r->actorName, r->modelPath, n,
                             r->active == 1 ? "sheathed (full)" : "drawn (scabbard)",
                             r->splitNone ? fmt::format("no hook end at the belt anchor (wpnTagHookFrac {:.2f}): offered WHOLE (part 27, A)", ObjectHold::WpnTagHookFrac())
                                          : fmt::format("LONG (A, part 27) {} | HOOK (B, part 31) {} (the belt anchor's end, wpnTagHookFrac {:.2f}) - two templates in "
                                                        "NO world, posed on the body each frame",
                                                        MaskText(n, m, false), MaskText(n, m, true), ObjectHold::WpnTagHookFrac()));
        }
        if (r->splitNone || !r->splitLongHk || !r->splitHookHk) return 0;
        for (int i = 0; i < 2; ++i) {
            std::memcpy(a_out[i].R, R, sizeof R);
            std::memcpy(a_out[i].P, P, sizeof P);
            a_out[i].back = false;
        }
        a_out[0].hk     = r->splitLongHk;
        a_out[1].hk     = r->splitHookHk;
        r->splitOffered = true;
        return 2;
    }
    int HeldOf(std::uint32_t a_refId, HeldSrc* a_out, int a_max, RE::Actor* a_actor) {
        if ((g_heldLevel < 2 && g_backLevel < 2) || g_held.empty() || !a_out) return 0;
        HeldNpc* n = FindHeld(a_refId);
        if (!n) return 0;

        auto* a = (a_actor && a_actor->GetFormID() == a_refId) ? a_actor : RE::TESForm::LookupByID<RE::Actor>(a_refId);
        if (!a || a->Get3D(false) != n->root3D) return 0;
        RE::BipedAnim* b = a->GetBiped(false).get();
        if (!b) return 0;
        static const RE::BSFixedString s_hand[kHands] = { RE::BSFixedString(kHandNode[0]), RE::BSFixedString(kHandNode[1]) };
        int k = 0;
        for (int h = 0; h < kHands && k < a_max && g_heldLevel >= 2; ++h) {
            HeldHand& hh = n->hand[h];
            if (!hh.now || !hh.tmplHk || hh.obj < 0) continue;
            RE::NiAVObject* m = b->objects[hh.obj].partClone.get();
            if (!m || reinterpret_cast<std::uintptr_t>(m) != hh.model || !m->parent || m->parent->name != s_hand[h]) continue;
            HeldSrc& o = a_out[k];
            E::RotFromNi(m->world.rotate, o.R);
            o.P[0] = m->world.translate.x * kToHavok;
            o.P[1] = m->world.translate.y * kToHavok;
            o.P[2] = m->world.translate.z * kToHavok;
            bool fin = std::isfinite(o.P[0]) && std::isfinite(o.P[1]) && std::isfinite(o.P[2]);
            for (const float v : o.R) fin = fin && std::isfinite(v);
            if (!fin) continue;
            o.back = false;

            if (SplitNow() && hh.sLongHk && hh.sHookHk && k + 1 < a_max) {
                o.hk          = hh.sLongHk;
                a_out[k + 1]    = o;
                a_out[k + 1].hk = hh.sHookHk;
                hh.sOffered   = true;
                ++hh.offers;
                k += 2;
                continue;
            }
            o.hk   = hh.tmplHk;
            hh.offeredEver = true;
            ++hh.offers;
            ++k;
        }
        for (int j = 0; j < kBackSlots && k < a_max && g_backLevel >= 2; ++j) {
            HeldHand& hh = n->hand[kHands + j];
            if (!hh.now || !hh.tmplHk || hh.obj < 0) continue;
            RE::NiAVObject* m = b->objects[hh.obj].partClone.get();
            if (!m || reinterpret_cast<std::uintptr_t>(m) != hh.model || !m->parent || m->parent->name != BackName(j)) continue;
            HeldSrc& o = a_out[k];
            E::RotFromNi(m->world.rotate, o.R);
            o.P[0] = m->world.translate.x * kToHavok;
            o.P[1] = m->world.translate.y * kToHavok;
            o.P[2] = m->world.translate.z * kToHavok;
            bool fin = std::isfinite(o.P[0]) && std::isfinite(o.P[1]) && std::isfinite(o.P[2]);
            for (const float v : o.R) fin = fin && std::isfinite(v);
            if (!fin) continue;
            o.hk   = hh.tmplHk;
            o.back = true;
            hh.offeredEver = true;
            ++hh.offers;
            ++k;
        }
        return k;
    }
    int TakeRetiredHeld(std::uint32_t a_refId, void** a_out, int a_max) {
        if (g_heldRetired.empty() || !a_out) return 0;
        int k = 0;
        for (auto it = g_heldRetired.begin(); it != g_heldRetired.end() && k < a_max;) {
            if (it->first != a_refId) { ++it; continue; }
            a_out[k++] = it->second;
            it = g_heldRetired.erase(it);
        }
        return k;
    }
}
