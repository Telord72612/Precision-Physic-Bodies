// HoleRule.h - rules and helpers without a Havok body of their own
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

#include "../BodyDiskCore.h"

namespace PpbPelvis::HoleRule {
    constexpr int    kBodies     = 29;
    constexpr int    kClit       = 10;
    constexpr int    kFirstEnt   = 11;
    constexpr int    kFirstRim   = 15;
    constexpr int    kFirstAnEnt = 21;
    constexpr float  kTargetU    = -0.05f;
    constexpr double kConvU      = 0.001;
    constexpr int    kMaxSteps   = 60;

    inline int ModeOf(float a_key) {
        if (!std::isfinite(a_key)) return 1;
        const int m = static_cast<int>(std::floor(a_key + 0.5f));
        return (m == 1 || m == 2) ? m : 0;
    }

    inline void ComposeSome(const std::vector<float>& a_base, const std::vector<BodyDiskCore::TriMorph>& a_m, const std::vector<float>& a_str,
                            const std::vector<std::uint32_t>& a_vids, std::vector<float>& a_out) {
        const std::size_t nv = a_base.size() / 3;
        a_out.assign(3 * a_vids.size(), 0.f);
        std::vector<int> slot(nv, -1);
        for (std::size_t j = 0; j < a_vids.size(); ++j) {
            const std::size_t v = a_vids[j];
            if (v >= nv) continue;
            for (int c = 0; c < 3; ++c) a_out[3 * j + c] = a_base[3 * v + c];
            if (slot[v] < 0) slot[v] = static_cast<int>(j);
        }
        for (std::size_t k = 0; k < a_m.size() && k < a_str.size(); ++k) {
            const float s = a_str[k];
            if (s == 0.f || !std::isfinite(s)) continue;
            const BodyDiskCore::TriMorph& m = a_m[k];
            for (std::size_t r = 0; r < m.vid.size(); ++r) {
                const std::size_t v = m.vid[r];
                if (v >= nv || slot[v] < 0) continue;
                const std::size_t j = static_cast<std::size_t>(slot[v]);
                a_out[3 * j]     += m.dlt[3 * r] * s;
                a_out[3 * j + 1] += m.dlt[3 * r + 1] * s;
                a_out[3 * j + 2] += m.dlt[3 * r + 2] * s;
            }
        }
        for (std::size_t j = 0; j < a_vids.size(); ++j) {
            const std::size_t v = a_vids[j];
            if (v < nv && slot[v] >= 0 && static_cast<std::size_t>(slot[v]) != j)
                for (int c = 0; c < 3; ++c) a_out[3 * j + c] = a_out[3 * static_cast<std::size_t>(slot[v]) + c];
        }
    }

    struct Hole {
        char               tag[8]{};
        int                variant{ -1 };
        std::vector<float> rimF, rimH;
        std::vector<float> anF, anH;
        std::vector<float> entD;
        float              pel[13]{};
        int                nVals{ 0 };
        std::string        vals;
        std::string        entWhy;
        std::uint64_t      sig{ 0 };
        int                check{ 0 };
        float              checkMax{ 0.f };

        std::vector<float> entF;
        float              frontNF[3]{}, frontNH[3]{};
        int                frontN{ 0 };
        std::string        frontWhy;
    };
    inline std::uint64_t SigOf(const Hole& a_h) {
        std::uint64_t h = 1469598103934665603ull;
        auto put = [&](const std::vector<float>& v) {
            const std::uint32_t n = static_cast<std::uint32_t>(v.size());
            for (int b = 0; b < 4; ++b) h = (h ^ ((n >> (8 * b)) & 0xFFu)) * 1099511628211ull;
            for (float f : v) {
                std::uint32_t bits = 0;
                std::memcpy(&bits, &f, 4);
                for (int b = 0; b < 4; ++b) h = (h ^ ((bits >> (8 * b)) & 0xFFu)) * 1099511628211ull;
            }
        };
        put(a_h.rimF); put(a_h.rimH); put(a_h.anF); put(a_h.anH); put(a_h.entD);
        return h ? h : 1u;
    }

    inline void ToFrame(const float a_x13[13], const float a_p[3], float a_out[3], bool a_point) {
        for (int i = 0; i < 3; ++i)
            a_out[i] = a_x13[12] * (a_p[0] * a_x13[3 * i] + a_p[1] * a_x13[3 * i + 1] + a_p[2] * a_x13[3 * i + 2]) + (a_point ? a_x13[9 + i] : 0.f);
    }

    struct FrontIn { std::vector<std::uint32_t> pts; std::vector<float> w; };

    inline bool RawPositions(const std::vector<std::uint8_t>& a_raw, int a_n, int a_stride, bool a_half, std::vector<float>& a_out) {
        a_out.clear();
        if (a_n <= 0 || a_stride < (a_half ? 6 : 12) || a_raw.size() < static_cast<std::size_t>(a_n) * static_cast<std::size_t>(a_stride)) return false;
        a_out.resize(3 * static_cast<std::size_t>(a_n));
        for (int i = 0; i < a_n; ++i) {
            const std::uint8_t* p = a_raw.data() + static_cast<std::size_t>(i) * static_cast<std::size_t>(a_stride);
            for (int c = 0; c < 3; ++c) {
                float v = 0.f;
                if (a_half) { std::uint16_t h = 0; std::memcpy(&h, p + 2 * c, 2); v = BodyDiskCore::HalfToFloat(h); }
                else std::memcpy(&v, p + 4 * c, 4);
                if (!std::isfinite(v) || v < -500.f || v > 500.f) { a_out.clear(); return false; }
                a_out[3 * static_cast<std::size_t>(i) + c] = v;
            }
        }
        return true;
    }
    inline float RimGap(const std::vector<float>& a_inner, const std::vector<std::uint32_t>& a_vRim, const std::vector<float>& a_skin, const std::vector<std::uint32_t>& a_rim) {
        float mx = 0.f;
        bool  any = false;
        for (const std::uint32_t b : a_vRim) {
            if (3 * static_cast<std::size_t>(b) + 2 >= a_inner.size()) continue;
            float best = 1e30f;
            for (const std::uint32_t a : a_rim) {
                if (3 * static_cast<std::size_t>(a) + 2 >= a_skin.size()) continue;
                const float dx = a_inner[3 * b] - a_skin[3 * a], dy = a_inner[3 * b + 1] - a_skin[3 * a + 1], dz = a_inner[3 * b + 2] - a_skin[3 * a + 2];
                const float dd = std::sqrt(dx * dx + dy * dy + dz * dz);
                if (dd < best) best = dd;
            }
            if (best < 1e29f) { any = true; if (best > mx) mx = best; }
        }
        return any ? mx : 1e30f;
    }

    inline bool FrontNormalPlane(const std::vector<float>& a_pos, const FrontIn& a_f, const float a_x13[13], float a_n[3], std::string& a_why) {
        const std::size_t nv = a_pos.size() / 3;
        if (a_f.pts.size() < 3 || a_f.w.size() != a_f.pts.size()) { a_why = "her clitoris' skin points are not whole"; return false; }
        double c[3]{}, ws = 0.0;
        std::vector<std::array<double, 3>> q(a_f.pts.size());
        for (std::size_t j = 0; j < a_f.pts.size(); ++j) {
            if (a_f.pts[j] >= nv) { a_why = "a clitoris point is past her body"; return false; }
            float pf[3];
            ToFrame(a_x13, &a_pos[3 * static_cast<std::size_t>(a_f.pts[j])], pf, true);
            const double w = a_f.w[j];
            if (!(w > 0.0) || !std::isfinite(w)) continue;
            for (int k = 0; k < 3; ++k) { q[j][k] = pf[k]; c[k] += w * pf[k]; }
            ws += w;
        }
        if (!(ws > 0.0)) { a_why = "her clitoris' points carry no weight"; return false; }
        for (double& v : c) v /= ws;
        double M[3][3]{};
        for (std::size_t j = 0; j < a_f.pts.size(); ++j) {
            const double w = a_f.w[j];
            if (!(w > 0.0) || !std::isfinite(w)) continue;
            const double d[3] = { q[j][0] - c[0], q[j][1] - c[1], q[j][2] - c[2] };
            for (int r = 0; r < 3; ++r)
                for (int s2 = 0; s2 < 3; ++s2) M[r][s2] += w * d[r] * d[s2];
        }
        double V[3][3] = { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 } };
        for (int sweep = 0; sweep < 50; ++sweep) {
            double off = std::fabs(M[0][1]) + std::fabs(M[0][2]) + std::fabs(M[1][2]);
            if (off < 1e-15) break;
            for (int p = 0; p < 2; ++p)
                for (int r = p + 1; r < 3; ++r) {
                    if (std::fabs(M[p][r]) < 1e-300) continue;
                    const double th = 0.5 * std::atan2(2.0 * M[p][r], M[r][r] - M[p][p]);
                    const double cs = std::cos(th), sn = std::sin(th);
                    for (int k = 0; k < 3; ++k) {
                        const double mkp = M[k][p], mkr = M[k][r];
                        M[k][p] = cs * mkp - sn * mkr;
                        M[k][r] = sn * mkp + cs * mkr;
                    }
                    for (int k = 0; k < 3; ++k) {
                        const double mpk = M[p][k], mrk = M[r][k];
                        M[p][k] = cs * mpk - sn * mrk;
                        M[r][k] = sn * mpk + cs * mrk;
                    }
                    for (int k = 0; k < 3; ++k) {
                        const double vkp = V[k][p], vkr = V[k][r];
                        V[k][p] = cs * vkp - sn * vkr;
                        V[k][r] = sn * vkp + cs * vkr;
                    }
                }
        }
        int lo = 0;
        for (int k = 1; k < 3; ++k)
            if (M[k][k] < M[lo][lo]) lo = k;
        double n[3] = { V[0][lo], V[1][lo], V[2][lo] };
        const double l = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
        if (!(l > 1e-12) || !std::isfinite(l)) { a_why = "her clitoris' points have no plane"; return false; }
        const double sg = (n[0] * c[0] + n[1] * c[1] + n[2] * c[2]) < 0.0 ? -1.0 : 1.0;
        for (int k = 0; k < 3; ++k) a_n[k] = static_cast<float>(sg * n[k] / l);
        return true;
    }

    inline bool ComposeHole(const std::vector<float>& a_base, const std::vector<float>& a_pos, const std::vector<std::uint32_t>& a_rim, const std::vector<std::uint32_t>& a_an,
                            const float a_x13[13], const std::vector<BodyDiskCore::TriMorph>* a_tm, const std::vector<float>* a_ts, const std::vector<std::uint32_t>* a_ent,
                            Hole& a_out, std::string& a_why, const std::vector<float>* a_entPos = nullptr, const FrontIn* a_front = nullptr) {
        const std::size_t nv = a_base.size() / 3;
        if (a_pos.size() != a_base.size() || nv == 0) { a_why = "her composed body is not her file's size"; return false; }
        for (int i = 0; i < 13; ++i)
            if (!std::isfinite(a_x13[i])) { a_why = "her file's NPC Pelvis bind is not a number"; return false; }
        std::memcpy(a_out.pel, a_x13, sizeof a_out.pel);
        auto take = [&](const std::vector<std::uint32_t>& a_idx, std::vector<float>& a_f, std::vector<float>& a_h) -> bool {
            a_f.assign(3 * a_idx.size(), 0.f);
            a_h.assign(3 * a_idx.size(), 0.f);
            for (std::size_t j = 0; j < a_idx.size(); ++j) {
                const std::size_t v = a_idx[j];
                if (v >= nv) return false;
                ToFrame(a_x13, &a_base[3 * v], &a_f[3 * j], true);
                ToFrame(a_x13, &a_pos[3 * v], &a_h[3 * j], true);
                for (int c = 0; c < 3; ++c)
                    if (!std::isfinite(a_f[3 * j + c]) || !std::isfinite(a_h[3 * j + c])) return false;
            }
            return true;
        };
        if (a_rim.empty() || a_an.empty()) { a_why = "the orifice map lists no rim / anus point for her topology"; return false; }
        if (!take(a_rim, a_out.rimF, a_out.rimH)) { a_why = "a rim point is past her body's points (or not a number)"; return false; }
        if (!take(a_an, a_out.anF, a_out.anH)) { a_why = "an anus point is past her body's points (or not a number)"; return false; }
        a_out.entD.clear();
        if (a_tm && a_ts && a_ent && !a_ent->empty()) {
            std::vector<float> d(3 * a_ent->size(), 0.f);
            for (std::size_t k = 0; k < a_tm->size() && k < a_ts->size(); ++k) {
                const float s = (*a_ts)[k];
                if (s == 0.f || !std::isfinite(s)) continue;
                const auto& m = (*a_tm)[k];
                for (std::size_t r = 0; r < m.vid.size(); ++r) {
                    const auto it = std::lower_bound(a_ent->begin(), a_ent->end(), static_cast<std::uint32_t>(m.vid[r]));
                    if (it == a_ent->end() || *it != m.vid[r]) continue;
                    const std::size_t j = static_cast<std::size_t>(it - a_ent->begin());
                    for (int c = 0; c < 3; ++c) d[3 * j + c] += m.dlt[3 * r + c] * s;
                }
            }
            a_out.entD.resize(d.size());
            for (std::size_t j = 0; j < a_ent->size(); ++j) {
                ToFrame(a_x13, &d[3 * j], &a_out.entD[3 * j], false);
                for (int c = 0; c < 3; ++c)
                    if (!std::isfinite(a_out.entD[3 * j + c])) { a_why = "her canal entrance's move is not a number"; return false; }
            }
        }

        a_out.entF.clear();
        if (a_entPos && a_ent && a_entPos->size() == 3 * a_ent->size() && a_out.entD.size() == a_entPos->size()) {
            a_out.entF.resize(a_entPos->size());
            for (std::size_t j = 0; j < a_ent->size(); ++j) ToFrame(a_x13, &(*a_entPos)[3 * j], &a_out.entF[3 * j], true);
            for (const float f : a_out.entF)
                if (!std::isfinite(f)) { a_out.entF.clear(); break; }
        }
        a_out.frontN = 0;
        a_out.frontWhy.clear();
        if (!a_front) a_out.frontWhy = "her clitoris' skin points were not read";
        else if (FrontNormalPlane(a_base, *a_front, a_x13, a_out.frontNF, a_out.frontWhy) && FrontNormalPlane(a_pos, *a_front, a_x13, a_out.frontNH, a_out.frontWhy))
            a_out.frontN = static_cast<int>(a_front->pts.size());
        a_out.sig = SigOf(a_out);
        return true;
    }

    inline bool EntranceOf(const std::vector<std::uint32_t>& a_tris, std::uint32_t a_n, const std::vector<std::uint32_t>& a_rimInner,
                           const std::vector<std::pair<std::uint32_t, std::uint32_t>>& a_sewn, std::vector<std::uint32_t>& a_out, int& a_pieces, std::string& a_why) {
        a_out.clear();
        a_pieces = 0;
        if (a_n == 0 || a_tris.size() % 3 != 0) { a_why = "its triangles do not read"; return false; }
        std::vector<std::uint32_t> par(a_n);
        for (std::uint32_t i = 0; i < a_n; ++i) par[i] = i;
        auto root = [&](std::uint32_t x) { while (par[x] != x) { par[x] = par[par[x]]; x = par[x]; } return x; };
        for (std::size_t t = 0; t < a_tris.size(); t += 3) {
            for (int e = 0; e < 3; ++e)
                if (a_tris[t + e] >= a_n) { a_why = "a triangle names a point past the mesh"; return false; }
            for (int e = 0; e < 2; ++e) {
                const std::uint32_t a = root(a_tris[t + e]), b = root(a_tris[t + e + 1]);
                if (a != b) par[a > b ? a : b] = a > b ? b : a;
            }
        }
        std::vector<std::uint8_t> isRoot(a_n, 0);
        for (std::uint32_t i = 0; i < a_n; ++i) isRoot[root(i)] = 1;
        for (std::uint32_t i = 0; i < a_n; ++i) a_pieces += isRoot[i];
        if (a_rimInner.empty()) { a_why = "no rim point on the inner mesh"; return false; }
        std::uint32_t funnel = 0xFFFFFFFFu;
        for (std::uint32_t v : a_rimInner) {
            if (v >= a_n) { a_why = "a rim point is past the inner mesh"; return false; }
            const std::uint32_t r = root(v);
            if (funnel == 0xFFFFFFFFu) funnel = r;
            else if (r != funnel) { a_why = "its rim points lie on several pieces (no single funnel)"; return false; }
        }
        for (const auto& s : a_sewn) {
            if (s.first >= a_n || s.second >= a_n) { a_why = "a sewn pair is past the inner mesh"; return false; }
            if (root(s.first) == funnel) a_out.push_back(s.first);
            if (root(s.second) == funnel) a_out.push_back(s.second);
        }
        std::sort(a_out.begin(), a_out.end());
        a_out.erase(std::unique(a_out.begin(), a_out.end()), a_out.end());
        if (a_out.empty()) { a_why = "no sewn point on its funnel (no canal entrance)"; return false; }
        return true;
    }

    struct FitOut {
        bool        ok{ false };
        std::string why;
        float       mv[kBodies][3]{};
        float       ride[kBodies][3]{}, fit[kBodies][3]{};
        int         n[kBodies]{};
        int         steps[kBodies]{};
        bool        fitted[kBodies]{};
        bool        hasGap[kBodies]{};
        float       g0[kBodies]{}, gRide[kBodies]{}, gAfter[kBodies]{}, gMin[kBodies]{};
        float       vagD[3]{}, anD[3]{}, rimMean[3]{};
        bool        entUsed{ false };
        int         nEnt{ 0 };
        float       wF{ 0.f }, wH{ 0.f }, lF{ 0.f }, lH{ 0.f }, cF[3]{}, cH[3]{};

        bool        innerOn{ false }, innerFitRan{ false }, slitOk{ false };
        int         innerN[kBodies]{};
        bool        innerFitted[kBodies]{};
        float       innerG0[kBodies]{}, innerG1[kBodies]{};
        float       slitCx{ 0.f }, slitY0{ 0.f }, slitY1{ 0.f };
        bool        roomOk[2]{};
        float       room[2]{};
        int         nRoomLE[2]{}, nRoomCE[2]{};
        std::string innerWhy;
    };
    inline double SegGap(const double p[3], const double A[3], const double B[3], double r) {
        const double ab[3] = { B[0] - A[0], B[1] - A[1], B[2] - A[2] };
        const double ll = ab[0] * ab[0] + ab[1] * ab[1] + ab[2] * ab[2];
        double t = ll > 0.0 ? ((p[0] - A[0]) * ab[0] + (p[1] - A[1]) * ab[1] + (p[2] - A[2]) * ab[2]) / ll : 0.0;
        t = t < 0.0 ? 0.0 : (t > 1.0 ? 1.0 : t);
        const double d[3] = { p[0] - (A[0] + t * ab[0]), p[1] - (A[1] + t * ab[1]), p[2] - (A[2] + t * ab[2]) };
        return std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]) - r;
    }
    inline double Median(std::vector<double> a_v) {
        if (a_v.empty()) return 0.0;
        std::sort(a_v.begin(), a_v.end());
        const std::size_t n = a_v.size();
        return (n & 1u) ? a_v[n / 2] : 0.5 * (a_v[n / 2 - 1] + a_v[n / 2]);
    }
    inline double GapMedian(const std::vector<std::array<double, 3>>& a_p, const double A[3], const double B[3], double r, double* a_min = nullptr) {
        std::vector<double> g;
        g.reserve(a_p.size());
        double mn = 1e30;
        for (const auto& p : a_p) { const double v = SegGap(p.data(), A, B, r); g.push_back(v); mn = v < mn ? v : mn; }
        if (a_min) *a_min = mn;
        return Median(std::move(g));
    }

    inline bool FitStep(const std::vector<std::array<double, 3>>& a_p, const double A[3], const double B[3], double r, double a_mv[3], double* a_before = nullptr) {
        const double med = GapMedian(a_p, A, B, r);
        if (a_before) *a_before = med;
        double ce[3]{};
        for (const auto& p : a_p) for (int c = 0; c < 3; ++c) ce[c] += p[c];
        for (double& c : ce) c /= static_cast<double>(a_p.size());
        const double ab[3] = { B[0] - A[0], B[1] - A[1], B[2] - A[2] };
        const double ll = ab[0] * ab[0] + ab[1] * ab[1] + ab[2] * ab[2];
        double t = ll > 0.0 ? ((ce[0] - A[0]) * ab[0] + (ce[1] - A[1]) * ab[1] + (ce[2] - A[2]) * ab[2]) / ll : 0.0;
        t = t < 0.0 ? 0.0 : (t > 1.0 ? 1.0 : t);
        double u[3] = { ce[0] - (A[0] + t * ab[0]), ce[1] - (A[1] + t * ab[1]), ce[2] - (A[2] + t * ab[2]) };
        const double un = std::sqrt(u[0] * u[0] + u[1] * u[1] + u[2] * u[2]);
        if (!(un > 0.0)) return false;
        for (int c = 0; c < 3; ++c) a_mv[c] = (med - static_cast<double>(kTargetU)) * u[c] / un;
        return true;
    }

    inline bool FitSolve(const std::vector<std::array<double, 3>>& a_p, const double A0[3], const double B0[3], double r, double a_tot[3], int& a_steps, double& a_gap) {
        double A[3] = { A0[0], A0[1], A0[2] }, B[3] = { B0[0], B0[1], B0[2] };
        a_tot[0] = a_tot[1] = a_tot[2] = 0.0;
        a_steps = 0;
        a_gap = GapMedian(a_p, A, B, r);
        for (int k = 1; k <= kMaxSteps; ++k) {
            a_steps = k;
            double mv[3];
            if (!FitStep(a_p, A, B, r, mv)) return false;
            for (int c = 0; c < 3; ++c) { A[c] += mv[c]; B[c] += mv[c]; a_tot[c] += mv[c]; }
            a_gap = GapMedian(a_p, A, B, r);
            if (std::fabs(a_gap - static_cast<double>(kTargetU)) <= kConvU) return true;
        }
        return false;
    }

    struct InnerIn { int n{ 0 }; int body[8]{}; bool fit{ false }; };
    inline bool Fit(const Hole& a_h, const float a_A[kBodies][3], const float a_B[kBodies][3], const float a_r[kBodies], int a_mode, FitOut& o, const InnerIn* a_in = nullptr) {
        o = FitOut{};
        const std::size_t nr = a_h.rimF.size() / 3, na = a_h.anF.size() / 3;
        if (!nr || a_h.rimH.size() != 3 * nr || !na || a_h.anH.size() != 3 * na || a_h.entD.size() % 3) { o.why = "her hole record is not whole"; return false; }
        for (const std::vector<float>* v : { &a_h.rimF, &a_h.rimH, &a_h.anF, &a_h.anH, &a_h.entD })
            for (float f : *v)
                if (!std::isfinite(f)) { o.why = "her hole record holds a value that is not a number"; return false; }
        for (int k = 0; k < kBodies; ++k)
            for (int c = 0; c < 3; ++c)
                if (!std::isfinite(a_A[k][c]) || !std::isfinite(a_B[k][c]) || !std::isfinite(a_r[k])) { o.why = "a capsule of hers is not a number"; return false; }
        auto P = [](const std::vector<float>& v, std::size_t i) { return std::array<double, 3>{ v[3 * i], v[3 * i + 1], v[3 * i + 2] }; };
        double cx = 0.0, rm[3]{};
        for (std::size_t i = 0; i < nr; ++i) {
            cx += a_h.rimF[3 * i];
            for (int c = 0; c < 3; ++c) rm[c] += static_cast<double>(a_h.rimH[3 * i + c]) - a_h.rimF[3 * i + c];
        }
        cx /= static_cast<double>(nr);
        for (int c = 0; c < 3; ++c) { rm[c] /= static_cast<double>(nr); o.rimMean[c] = static_cast<float>(rm[c]); }
        {
            float mnF[3] = { 1e30f, 1e30f, 1e30f }, mxF[3] = { -1e30f, -1e30f, -1e30f }, mnH[3] = { 1e30f, 1e30f, 1e30f }, mxH[3] = { -1e30f, -1e30f, -1e30f };
            double sF[3]{}, sH[3]{};
            for (std::size_t i = 0; i < nr; ++i)
                for (int c = 0; c < 3; ++c) {
                    const float f = a_h.rimF[3 * i + c], h = a_h.rimH[3 * i + c];
                    mnF[c] = f < mnF[c] ? f : mnF[c]; mxF[c] = f > mxF[c] ? f : mxF[c]; mnH[c] = h < mnH[c] ? h : mnH[c]; mxH[c] = h > mxH[c] ? h : mxH[c];
                    sF[c] += f; sH[c] += h;
                }
            o.wF = mxF[0] - mnF[0]; o.wH = mxH[0] - mnH[0]; o.lF = mxF[1] - mnF[1]; o.lH = mxH[1] - mnH[1];
            for (int c = 0; c < 3; ++c) { o.cF[c] = static_cast<float>(sF[c] / nr); o.cH[c] = static_cast<float>(sH[c] / nr); }
        }

        std::vector<int> owner(nr, -1);
        for (std::size_t i = 0; i < nr; ++i) {
            const auto p = P(a_h.rimF, i);
            auto dist = [&](int k) { const double d[3] = { p[0] - a_B[k][0], p[1] - a_B[k][1], p[2] - a_B[k][2] }; return std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]); };
            int best = 0; double bd = dist(0);
            for (int k = 1; k <= kClit; ++k) { const double d = dist(k); if (d < bd) { bd = d; best = k; } }
            if (best == kClit) { owner[i] = kClit; continue; }
            const int k0 = p[0] < cx ? 0 : 5;
            best = k0; bd = dist(k0);
            for (int k = k0 + 1; k < k0 + 5; ++k) { const double d = dist(k); if (d < bd) { bd = d; best = k; } }
            owner[i] = best;
        }
        for (int k = 0; k <= kClit; ++k) {
            std::vector<std::array<double, 3>> hers;
            double ride[3]{};
            for (std::size_t i = 0; i < nr; ++i) {
                if (owner[i] != k) continue;
                hers.push_back(P(a_h.rimH, i));
                for (int c = 0; c < 3; ++c) ride[c] += static_cast<double>(a_h.rimH[3 * i + c]) - a_h.rimF[3 * i + c];
            }
            o.n[k] = static_cast<int>(hers.size());
            for (int c = 0; c < 3; ++c) ride[c] = hers.empty() ? rm[c] : ride[c] / static_cast<double>(hers.size());
            double A[3], B[3];
            for (int c = 0; c < 3; ++c) { A[c] = a_A[k][c]; B[c] = a_B[k][c]; }
            double mv[3] = { ride[0], ride[1], ride[2] };
            if (!hers.empty()) {
                o.hasGap[k] = true;
                o.g0[k]     = static_cast<float>(GapMedian(hers, A, B, a_r[k]));
                double AR[3], BR[3];
                for (int c = 0; c < 3; ++c) { AR[c] = A[c] + ride[c]; BR[c] = B[c] + ride[c]; }
                o.gRide[k] = static_cast<float>(GapMedian(hers, AR, BR, a_r[k]));
                if (k < kClit || a_mode >= 2) {
                    double tot[3]{}, g = 0.0;
                    int    st = 0;
                    const bool landed = FitSolve(hers, AR, BR, a_r[k], tot, st, g);
                    o.steps[k] = st;
                    if (landed) {
                        o.fitted[k] = true;
                        for (int c = 0; c < 3; ++c) { mv[c] += tot[c]; o.fit[k][c] = static_cast<float>(tot[c]); }
                    }
                }
                double AF[3], BF[3], mn = 0.0;
                for (int c = 0; c < 3; ++c) { AF[c] = A[c] + mv[c]; BF[c] = B[c] + mv[c]; }
                o.gAfter[k] = static_cast<float>(GapMedian(hers, AF, BF, a_r[k], &mn));
                o.gMin[k]   = static_cast<float>(mn);
            }
            for (int c = 0; c < 3; ++c) { o.ride[k][c] = static_cast<float>(ride[c]); o.mv[k][c] = static_cast<float>(mv[c]); }
            if (k < kClit && !(static_cast<double>(a_B[k][0]) * (static_cast<double>(a_B[k][0]) + mv[0]) > 0.0)) {
                o.why = std::string("a labium's tip would cross her midline (body ") + std::to_string(k) + ")";
                return false;
            }
        }

        const std::size_t ne = a_h.entD.size() / 3;
        double vd[3] = { rm[0], rm[1], rm[2] };
        if (ne) {
            vd[0] = vd[1] = vd[2] = 0.0;
            for (std::size_t i = 0; i < ne; ++i) for (int c = 0; c < 3; ++c) vd[c] += a_h.entD[3 * i + c];
            for (double& c : vd) c /= static_cast<double>(ne);
            o.entUsed = true;
            o.nEnt    = static_cast<int>(ne);
        }
        for (int c = 0; c < 3; ++c) o.vagD[c] = static_cast<float>(vd[c]);
        for (int k = kFirstEnt; k < kFirstEnt + 4; ++k)
            for (int c = 0; c < 3; ++c) o.mv[k][c] = o.ride[k][c] = o.vagD[c];

        double ac = 0.0, am[3]{};
        for (std::size_t i = 0; i < na; ++i) {
            ac += a_h.anF[3 * i];
            for (int c = 0; c < 3; ++c) am[c] += static_cast<double>(a_h.anH[3 * i + c]) - a_h.anF[3 * i + c];
        }
        ac /= static_cast<double>(na);
        for (int c = 0; c < 3; ++c) { am[c] /= static_cast<double>(na); o.anD[c] = static_cast<float>(am[c]); }
        double sum[6][3]{};
        int    cnt[6]{};
        for (std::size_t i = 0; i < na; ++i) {
            const auto p = P(a_h.anF, i);
            const int k0 = p[0] < ac ? kFirstRim : kFirstRim + 3;
            int best = k0; double bd = 1e300;
            for (int k = k0; k < k0 + 3; ++k) {
                const double d[3] = { p[0] - a_B[k][0], p[1] - a_B[k][1], p[2] - a_B[k][2] };
                const double dd = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
                if (dd < bd) { bd = dd; best = k; }
            }
            ++cnt[best - kFirstRim];
            for (int c = 0; c < 3; ++c) sum[best - kFirstRim][c] += static_cast<double>(a_h.anH[3 * i + c]) - a_h.anF[3 * i + c];
        }
        for (int j = 0; j < 6; ++j) {
            o.n[kFirstRim + j] = cnt[j];
            for (int c = 0; c < 3; ++c) o.mv[kFirstRim + j][c] = o.ride[kFirstRim + j][c] = static_cast<float>(cnt[j] ? sum[j][c] / cnt[j] : am[c]);
        }
        for (int k = kFirstAnEnt; k < kFirstAnEnt + 4; ++k)
            for (int c = 0; c < 3; ++c) o.mv[k][c] = o.ride[k][c] = o.anD[c];

        if (a_in && a_in->n > 0) {
            o.innerOn = true;
            for (int i = 0; i < a_in->n && i < 8; ++i) {
                const int b = a_in->body[i];
                if (b < 0 || b >= kBodies) { o.why = "an inner body is out of range"; return false; }
                for (int c = 0; c < 3; ++c) o.mv[b][c] = o.ride[b][c] = o.vagD[c];
            }
            const std::size_t nf = a_h.entF.size() / 3;
            if (!nf || a_h.entF.size() != a_h.entD.size())
                o.innerWhy = a_h.entF.empty() ? "her canal entrance's positions were not read" : "her canal entrance's positions are not its moves' size";
            else {
                std::vector<std::array<double, 3>> ce(nf);
                double cxe = 0.0, y0 = 1e30, y1 = -1e30;
                for (std::size_t i = 0; i < nf; ++i) {
                    for (int c = 0; c < 3; ++c) ce[i][c] = static_cast<double>(a_h.entF[3 * i + c]) + a_h.entD[3 * i + c];
                    cxe += ce[i][0];
                    y0 = ce[i][1] < y0 ? ce[i][1] : y0;
                    y1 = ce[i][1] > y1 ? ce[i][1] : y1;
                }
                cxe /= static_cast<double>(nf);
                o.slitOk = std::isfinite(cxe) && std::isfinite(y0) && std::isfinite(y1) && y1 >= y0;
                o.slitCx = static_cast<float>(cxe);
                o.slitY0 = static_cast<float>(y0);
                o.slitY1 = static_cast<float>(y1);
                for (int s = 0; s < 2 && o.slitOk; ++s) {
                    std::vector<double> le, cc;
                    for (std::size_t i = 0; i < nr; ++i) {
                        const double x = static_cast<double>(a_h.rimH[3 * i]) - cxe, y = a_h.rimH[3 * i + 1];
                        if ((s ? x > 0.0 : x < 0.0) && y >= y0 && y <= y1) le.push_back(std::fabs(x));
                    }
                    for (const auto& p : ce) {
                        const double x = p[0] - cxe;
                        if (s ? x > 0.0 : x < 0.0) cc.push_back(std::fabs(x));
                    }
                    o.nRoomLE[s] = static_cast<int>(le.size());
                    o.nRoomCE[s] = static_cast<int>(cc.size());
                    if (!le.empty() && !cc.empty()) {
                        const double rr = Median(le) - Median(cc);
                        o.room[s]       = static_cast<float>(rr);
                        o.roomOk[s]     = std::isfinite(rr) && rr >= 0.0;
                    }
                }
                if (a_in->fit && o.slitOk) {
                    o.innerFitRan = true;
                    const int        ni = a_in->n < 8 ? a_in->n : 8;
                    std::vector<int> own(nf, -1);
                    for (std::size_t i = 0; i < nf; ++i) {
                        double bg = 1e300;
                        for (int q = 0; q < ni; ++q) {
                            const int b = a_in->body[q];
                            double    A[3], B[3];
                            for (int c = 0; c < 3; ++c) { A[c] = static_cast<double>(a_A[b][c]) + o.mv[b][c]; B[c] = static_cast<double>(a_B[b][c]) + o.mv[b][c]; }
                            const double g = SegGap(ce[i].data(), A, B, a_r[b]);
                            if (g < bg) { bg = g; own[i] = q; }
                        }
                    }
                    double tot[8][3]{};
                    bool   cross = false;
                    for (int q = 0; q < ni; ++q) {
                        const int                          b = a_in->body[q];
                        std::vector<std::array<double, 3>> pts;
                        for (std::size_t i = 0; i < nf; ++i)
                            if (own[i] == q) pts.push_back(ce[i]);
                        o.innerN[b] = static_cast<int>(pts.size());
                        double AR[3], BR[3];
                        for (int c = 0; c < 3; ++c) { AR[c] = static_cast<double>(a_A[b][c]) + o.mv[b][c]; BR[c] = static_cast<double>(a_B[b][c]) + o.mv[b][c]; }
                        if (!pts.empty()) o.innerG0[b] = o.innerG1[b] = static_cast<float>(GapMedian(pts, AR, BR, a_r[b]));
                        if (pts.size() < 3) continue;
                        double t3[3]{}, g = 0.0;
                        int    st = 0;
                        if (!FitSolve(pts, AR, BR, a_r[b], t3, st, g)) continue;
                        o.innerFitted[b] = true;
                        o.innerG1[b]     = static_cast<float>(g);
                        for (int c = 0; c < 3; ++c) tot[q][c] = t3[c];
                        if (!((BR[0] - cxe) * (BR[0] + t3[0] - cxe) > 0.0)) cross = true;
                    }
                    if (cross) {
                        o.innerWhy = "an inner capsule's tip would cross her slot's centre line - the inner fit refused (each rides her canal entrance)";
                        for (int q = 0; q < ni; ++q) { o.innerFitted[a_in->body[q]] = false; o.innerG1[a_in->body[q]] = o.innerG0[a_in->body[q]]; }
                    } else
                        for (int q = 0; q < ni; ++q)
                            for (int c = 0; c < 3; ++c) {
                                o.mv[a_in->body[q]][c] += static_cast<float>(tot[q][c]);
                                o.fit[a_in->body[q]][c] = static_cast<float>(tot[q][c]);
                            }
                }
            }
        }
        for (int k = 0; k < kBodies; ++k)
            for (int c = 0; c < 3; ++c)
                if (!std::isfinite(o.mv[k][c])) { o.why = "a move came out not a number"; return false; }
        o.ok = true;
        return true;
    }
}
