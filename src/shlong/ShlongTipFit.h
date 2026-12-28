// ShlongTipFit.h - rules and helpers without a Havok body of their own
#pragma once

#include "../BodyDiskCore.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace ShlongTipFit
{
    constexpr int kRows = 6;
    inline constexpr const char* kGenBone[kRows] = { "NPC Genitals01 [Gen01]", "NPC Genitals02 [Gen02]", "NPC Genitals03 [Gen03]",
                                                     "NPC Genitals04 [Gen04]", "NPC Genitals05 [Gen05]", "NPC Genitals06 [Gen06]" };

    constexpr double kShaftW    = 0.5;
    constexpr double kSlice     = 0.25;
    constexpr int    kMinPts    = 6;
    constexpr double kRingHalfY = 0.15;
    constexpr double kMinR      = 0.3;
    constexpr double kCheckU    = 1.0;

    struct Xf { double R[9]{ 1, 0, 0, 0, 1, 0, 0, 0, 1 }; double t[3]{}; double s{ 1.0 }; };
    inline void Apply(const Xf& x, const double v[3], double o[3])
    {
        for (int r = 0; r < 3; ++r) o[r] = x.s * (x.R[3 * r] * v[0] + x.R[3 * r + 1] * v[1] + x.R[3 * r + 2] * v[2]) + x.t[r];
    }
    inline Xf Transposed(const Xf& x)
    {
        Xf y = x;
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 3; ++c) y.R[3 * r + c] = x.R[3 * c + r];
        return y;
    }

    inline bool ReadSkinBinds(const std::uint8_t* a_d, std::size_t a_n, const BodyDiskCore::NifInfo& a_info, const BodyDiskCore::NifShape& a_shape,
                              std::vector<Xf>& out, std::string& why)
    {
        out.clear();
        BodyDiskCore::Reader r{ a_d, a_n };
        if (a_shape.skinRef < 0 || static_cast<std::size_t>(a_shape.skinRef) >= a_info.blocks.size()) { why = "no skin instance"; return false; }
        const auto& si = a_info.blocks[static_cast<std::size_t>(a_shape.skinRef)];
        if (si.size < 16) { why = "skin instance size"; return false; }
        const std::int32_t dataRef = r.I32(si.off);
        const std::uint32_t nbI = r.U32(si.off + 12);
        if (dataRef < 0 || static_cast<std::size_t>(dataRef) >= a_info.blocks.size()) { why = "no NiSkinData"; return false; }
        const auto& sd = a_info.blocks[static_cast<std::size_t>(dataRef)];
        if (sd.type != "NiSkinData") { why = "the skin data block is a " + sd.type; return false; }
        const std::size_t end = sd.off + sd.size;
        std::size_t o = sd.off;
        if (o + 52 + 5 > end) { why = "NiSkinData size"; return false; }
        float g[13];
        std::memcpy(g, a_d + o, sizeof(g));
        o += 52;

        const float id[9] = { 1, 0, 0, 0, 1, 0, 0, 0, 1 };
        for (int k = 0; k < 9; ++k)
            if (!(std::fabs(g[k] - id[k]) < 1e-3f)) { why = "NiSkinData's global transform is not the identity"; return false; }
        if (!(std::fabs(g[9]) < 1e-3f && std::fabs(g[10]) < 1e-3f && std::fabs(g[11]) < 1e-3f && std::fabs(g[12] - 1.f) < 1e-3f)) {
            why = "NiSkinData's global transform is not the identity";
            return false;
        }
        const std::uint32_t nb = r.U32(o);
        o += 4;
        const bool hasW = r.U8(o) != 0;
        o += 1;
        if (nb != nbI || nb > 4096) { why = "NiSkinData bone count " + std::to_string(nb) + " vs the instance's " + std::to_string(nbI); return false; }
        out.resize(nb);
        for (std::uint32_t b = 0; b < nb; ++b) {
            if (o + 52 + 16 + 2 > end) { why = "NiSkinData bone " + std::to_string(b) + " out of the block"; out.clear(); return false; }
            float f[13];
            std::memcpy(f, a_d + o, sizeof(f));
            o += 52 + 16;
            const std::uint16_t nv = r.U16(o);
            o += 2;
            if (hasW) {
                if (o + 6ull * nv > end) { why = "NiSkinData bone weights out of the block"; out.clear(); return false; }
                o += 6ull * nv;
            }
            Xf& x = out[b];
            for (int k = 0; k < 9; ++k) x.R[k] = f[k];
            for (int k = 0; k < 3; ++k) x.t[k] = f[9 + k];
            x.s = f[12];
            for (int k = 0; k < 13; ++k)
                if (!std::isfinite(f[k])) { why = "NiSkinData bone " + std::to_string(b) + " not a number"; out.clear(); return false; }
        }
        if (o != end) { why = "NiSkinData does not end at its block's end (" + std::to_string(end - o) + " B left)"; out.clear(); return false; }
        return true;
    }

    inline double Median(std::vector<double> v)
    {
        if (v.empty()) return std::nan("");
        std::sort(v.begin(), v.end());
        const std::size_t n = v.size();
        return n % 2 ? v[n / 2] : 0.5 * (v[n / 2 - 1] + v[n / 2]);
    }
    inline double Percentile(std::vector<double> v, double q)
    {
        if (v.empty()) return std::nan("");
        std::sort(v.begin(), v.end());
        const double pos = (static_cast<double>(v.size()) - 1.0) * q / 100.0;
        const std::size_t lo = static_cast<std::size_t>(std::floor(pos));
        const std::size_t hi = (std::min)(lo + 1, v.size() - 1);
        return v[lo] + (v[hi] - v[lo]) * (pos - static_cast<double>(lo));
    }

    inline bool Circle(const std::vector<double>& x, const std::vector<double>& y, double& cx, double& cy, double& rr)
    {
        double M[3][3]{}, b[3]{};
        for (std::size_t i = 0; i < x.size(); ++i) {
            const double a[3] = { 2.0 * x[i], 2.0 * y[i], 1.0 }, rhs = x[i] * x[i] + y[i] * y[i];
            for (int r = 0; r < 3; ++r) {
                for (int c = 0; c < 3; ++c) M[r][c] += a[r] * a[c];
                b[r] += a[r] * rhs;
            }
        }

        double A[3][4];
        for (int r = 0; r < 3; ++r) { for (int c = 0; c < 3; ++c) A[r][c] = M[r][c]; A[r][3] = b[r]; }
        for (int c = 0; c < 3; ++c) {
            int best = c;
            for (int r = c + 1; r < 3; ++r) if (std::fabs(A[r][c]) > std::fabs(A[best][c])) best = r;
            if (!(std::fabs(A[best][c]) > 1e-12)) return false;
            if (best != c) for (int k = 0; k < 4; ++k) std::swap(A[c][k], A[best][k]);
            for (int r = 0; r < 3; ++r) {
                if (r == c) continue;
                const double f = A[r][c] / A[c][c];
                for (int k = c; k < 4; ++k) A[r][k] -= f * A[c][k];
            }
        }
        const double c0 = A[0][3] / A[0][0], c1 = A[1][3] / A[1][1], c2 = A[2][3] / A[2][2];
        cx = c0;
        cy = c1;
        rr = std::sqrt((std::max)(c2 + c0 * c0 + c1 * c1, 0.0));
        return std::isfinite(cx) && std::isfinite(cy) && std::isfinite(rr);
    }

    struct Mesh {
        std::string         shape;
        int                 nVerts{ 0 }, nShaft{ 0 };
        bool                have0{ false };
        std::vector<double> p1, p0;
        std::vector<int>    heavy;
        Xf                  bind[kRows];
        int                 order{ 0 };
        double              check[2]{ -1.0, -1.0 };

        std::vector<float>  w8;
        std::vector<float>  wRest;
        double              bindS8[8]{ 1, 1, 1, 1, 1, 1, 1, 1 };
        bool                flatRead{ false };
    };
    inline constexpr const char* kGenBaseBone  = "NPC GenitalsBase [GenBase]";
    inline constexpr const char* kGenScrotBone = "NPC GenitalsScrotum [GenScrot]";

    inline bool ReadOne(const std::vector<std::uint8_t>& a_f, const std::string& a_shape, BodyDiskCore::VertexSet& a_vs, std::string& a_name,
                        std::vector<Xf>& a_binds, std::string& why, bool a_flat = false, bool* o_flatRead = nullptr)
    {
        if (o_flatRead) *o_flatRead = false;
        BodyDiskCore::NifInfo info;
        if (!BodyDiskCore::ReadNifInfo(a_f.data(), a_f.size(), info, why)) { why = "the NIF: " + why; return false; }
        int best = -1, bestN = -1;
        bool bestFlat = false;
        BodyDiskCore::VertexSet bestVs;
        std::string w2;
        for (std::size_t s = 0; s < info.shapes.size(); ++s) {
            if (!a_shape.empty() && info.shapes[s].name != a_shape) continue;
            BodyDiskCore::NifSkin sk;
            std::string w;
            if (!BodyDiskCore::ReadNifSkin(a_f.data(), a_f.size(), info, info.shapes[s], sk, w)) { w2 = w; continue; }
            bool has6 = false;
            for (const auto& b : sk.boneNames) has6 = has6 || b == kGenBone[kRows - 1];
            if (!has6) continue;
            BodyDiskCore::VertexSet vs;
            BodyDiskCore::DecodeNote note;
            if (!BodyDiskCore::DecodeSkin(sk, vs, note, w, a_flat)) { w2 = w; continue; }
            int gid[kRows];
            for (int k = 0; k < kRows; ++k) {
                gid[k] = -1;
                for (int g = 0; g <= vs.maxG && g < static_cast<int>(vs.boneName.size()); ++g)
                    if (vs.boneName[static_cast<std::size_t>(g)] == kGenBone[k]) { gid[k] = g; break; }
            }
            int n = 0;
            for (const auto& v : vs.v) {
                double sum = 0.0;
                for (int c = 0; c < 4; ++c)
                    for (int k = 0; k < kRows; ++k) if (v.g[c] >= 0 && v.g[c] == gid[k]) sum += v.w[c];
                n += sum > kShaftW ? 1 : 0;
            }
            if (note.genRule && !(2 * n > vs.n)) { w2 = "a flat part not weighted to the Gen chain"; continue; }
            if (n > bestN) { bestN = n; best = static_cast<int>(s); bestVs = std::move(vs); bestFlat = note.genRule; }
        }
        if (best < 0) { why = w2.empty() ? "no skinned shape carries Gen06" : "no skinned shape carries Gen06 (" + w2 + ")"; return false; }
        if (o_flatRead) *o_flatRead = bestFlat;
        a_vs   = std::move(bestVs);
        a_name = info.shapes[static_cast<std::size_t>(best)].name;
        if (!ReadSkinBinds(a_f.data(), a_f.size(), info, info.shapes[static_cast<std::size_t>(best)], a_binds, why)) return false;
        if (a_binds.size() <= static_cast<std::size_t>(a_vs.maxG)) { why = "fewer binds than bones"; return false; }
        return true;
    }

    inline double CheckOf(const Mesh& m, const Xf& x6)
    {
        std::vector<double> xs, zs, ys;
        for (int i = 0; i < m.nShaft; ++i) {
            if (m.heavy[static_cast<std::size_t>(i)] != kRows - 1) continue;
            double q[3];
            Apply(x6, &m.p1[3ull * static_cast<std::size_t>(i)], q);
            xs.push_back(q[0]);
            ys.push_back(q[1]);
            zs.push_back(q[2]);
        }
        if (static_cast<int>(xs.size()) < kMinPts) return -1.0;
        double cx, cz, rr;
        if (!Circle(xs, zs, cx, cz, rr)) return -1.0;
        if (!(std::fabs(Median(ys)) < 3.0)) return 99.0;
        return std::sqrt(cx * cx + cz * cz);
    }

    inline bool LoadMesh(const std::vector<std::uint8_t>& a_f1, const std::vector<std::uint8_t>* a_f0, Mesh& m, std::string& why, bool a_flat = false)
    {
        m = Mesh{};
        BodyDiskCore::VertexSet vs1;
        std::vector<Xf> binds;
        if (!ReadOne(a_f1, std::string(), vs1, m.shape, binds, why, a_flat, &m.flatRead)) return false;
        int gid[kRows];
        for (int k = 0; k < kRows; ++k) {
            gid[k] = -1;
            for (int g = 0; g <= vs1.maxG && g < static_cast<int>(vs1.boneName.size()); ++g)
                if (vs1.boneName[static_cast<std::size_t>(g)] == kGenBone[k]) { gid[k] = g; break; }
            if (gid[k] < 0) { why = std::string("no '") + kGenBone[k] + "' among the shape's bones"; return false; }
            m.bind[k] = binds[static_cast<std::size_t>(gid[k])];
        }

        int gBS[2] = { -1, -1 };
        for (int g = 0; g <= vs1.maxG && g < static_cast<int>(vs1.boneName.size()); ++g) {
            if (vs1.boneName[static_cast<std::size_t>(g)] == kGenBaseBone && gBS[0] < 0) gBS[0] = g;
            if (vs1.boneName[static_cast<std::size_t>(g)] == kGenScrotBone && gBS[1] < 0) gBS[1] = g;
        }
        for (int k = 0; k < kRows; ++k) m.bindS8[k] = m.bind[k].s;
        for (int e = 0; e < 2; ++e)
            m.bindS8[6 + e] = (gBS[e] >= 0 && static_cast<std::size_t>(gBS[e]) < binds.size() && std::isfinite(binds[static_cast<std::size_t>(gBS[e])].s) &&
                               binds[static_cast<std::size_t>(gBS[e])].s > 0.0) ? binds[static_cast<std::size_t>(gBS[e])].s : 1.0;
        m.nVerts = vs1.n;
        std::vector<int> idx;
        for (int i = 0; i < vs1.n; ++i) {
            const auto& v = vs1.v[static_cast<std::size_t>(i)];
            double w6[kRows]{}, sum = 0.0;
            for (int c = 0; c < 4; ++c)
                for (int k = 0; k < kRows; ++k)
                    if (v.g[c] >= 0 && v.g[c] == gid[k]) { w6[k] += v.w[c]; sum += v.w[c]; }
            if (!(sum > kShaftW)) continue;
            int h = 0;
            for (int k = 1; k < kRows; ++k) if (w6[k] > w6[h]) h = k;
            idx.push_back(i);
            m.heavy.push_back(h);
            {
                double wb = 0.0, ws = 0.0, wr = 0.0;
                for (int c = 0; c < 4; ++c) {
                    if (v.g[c] < 0) continue;
                    bool gen = false;
                    for (int k = 0; k < kRows; ++k) gen = gen || v.g[c] == gid[k];
                    if (gen) continue;
                    if (v.g[c] == gBS[0]) wb += v.w[c];
                    else if (v.g[c] == gBS[1]) ws += v.w[c];
                    else wr += v.w[c];
                }
                for (int k = 0; k < kRows; ++k) m.w8.push_back(static_cast<float>(w6[k]));
                m.w8.push_back(static_cast<float>(wb));
                m.w8.push_back(static_cast<float>(ws));
                m.wRest.push_back(static_cast<float>(wr));
            }
            m.p1.push_back(v.x);
            m.p1.push_back(v.y);
            m.p1.push_back(v.z);
        }
        m.nShaft = static_cast<int>(idx.size());
        if (m.nShaft < kMinPts) { why = "too few shaft vertices (" + std::to_string(m.nShaft) + ")"; return false; }
        if (a_f0 && !a_f0->empty()) {
            BodyDiskCore::VertexSet vs0;
            std::string nm0, w0;
            std::vector<Xf> b0;
            if (ReadOne(*a_f0, m.shape, vs0, nm0, b0, w0, a_flat) && vs0.n == vs1.n) {
                for (int i : idx) {
                    const auto& v = vs0.v[static_cast<std::size_t>(i)];
                    m.p0.push_back(v.x);
                    m.p0.push_back(v.y);
                    m.p0.push_back(v.z);
                }
                m.have0 = true;
            }
        }

        m.check[0] = CheckOf(m, m.bind[kRows - 1]);
        m.check[1] = CheckOf(m, Transposed(m.bind[kRows - 1]));
        const bool ok0 = m.check[0] >= 0.0 && m.check[0] <= kCheckU, ok1 = m.check[1] >= 0.0 && m.check[1] <= kCheckU;
        if (!ok0 && !ok1) {
            char b[160];
            std::snprintf(b, sizeof b, "the bind self-check failed (Gen06's vertices %.2f / %.2f unit-u off its axis, stored / transposed)", m.check[0], m.check[1]);
            why = b;
            return false;
        }
        m.order = (ok0 && (!ok1 || m.check[0] <= m.check[1])) ? 0 : 1;
        if (m.order == 1)
            for (auto& x : m.bind) x = Transposed(x);
        return true;
    }

    struct Rows { float a[kRows][3]{}; float b[kRows][3]{}; float r[kRows]{}; };
    struct FitOut {
        Rows   rows;
        bool   fitted[kRows]{};
        int    fittedN{ 0 };
        double tipY{ 0.0 };
        double ring6{ -1.0 };
        int    nHeavy[kRows]{};
        std::string why[kRows];
    };

    inline bool Fit(const Mesh& m, double a_mix, int a_mode, double a_inset, const Rows& a_today, FitOut& o, std::string& why)
    {
        o = FitOut{};
        o.rows = a_today;
        if (m.nShaft < kMinPts) { why = "too few shaft vertices"; return false; }
        const bool mix = a_mix >= 0.0 && m.have0 && m.p0.size() == m.p1.size();
        std::vector<double> P(m.p1.size());
        for (std::size_t i = 0; i < P.size(); ++i) P[i] = mix ? m.p0[i] + (m.p1[i] - m.p0[i]) * a_mix : m.p1[i];

        std::vector<double> P6(P.size());
        for (int i = 0; i < m.nShaft; ++i) Apply(m.bind[kRows - 1], &P[3ull * i], &P6[3ull * i]);
        double tipY = -1e30;
        for (int i = 0; i < m.nShaft; ++i) tipY = (std::max)(tipY, P6[3ull * i + 1]);
        o.tipY = tipY;
        if (!(tipY > 0.0 && tipY < 20.0)) { why = "the mesh's tip is not past Gen06 (" + std::to_string(tipY) + " unit-u)"; return false; }
        for (int i = 0; i < m.nShaft; ++i) ++o.nHeavy[m.heavy[static_cast<std::size_t>(i)]];
        const auto rowOk = [&](const float a[3], const float b[3], float r) {
            return std::isfinite(a[0]) && std::isfinite(a[1]) && std::isfinite(a[2]) && std::isfinite(b[0]) && std::isfinite(b[1]) && std::isfinite(b[2]) &&
                   std::isfinite(r) && r > 0.f && a[1] > b[1];
        };
        if (a_mode == 1) {
            const int k = kRows - 1;
            const double ax = a_today.a[k][0], az = a_today.a[k][2];
            std::vector<double> rr;
            for (int i = 0; i < m.nShaft; ++i)
                if (std::fabs(P6[3ull * i + 1]) < kRingHalfY) rr.push_back(std::hypot(P6[3ull * i] - ax, P6[3ull * i + 2] - az));
            if (static_cast<int>(rr.size()) < kMinPts) { o.why[k] = "too few vertices at Gen06's origin"; return true; }
            o.ring6 = Median(rr);
            const double r6 = (std::max)(kMinR, (std::min)(static_cast<double>(a_today.r[k]), o.ring6 - a_inset));
            float a[3] = { static_cast<float>(ax), static_cast<float>(tipY - r6 - a_inset), static_cast<float>(az) };
            if (!rowOk(a, a_today.b[k], static_cast<float>(r6))) { o.why[k] = "the fitted capsule would be inside out"; return true; }
            std::memcpy(o.rows.a[k], a, sizeof(a));
            o.rows.r[k] = static_cast<float>(r6);
            o.fitted[k] = true;
            o.fittedN = 1;
            return true;
        }
        for (int k = 0; k < kRows; ++k) {
            std::vector<double> qx, qy, qz;
            for (int i = 0; i < m.nShaft; ++i) {
                if (m.heavy[static_cast<std::size_t>(i)] != k) continue;
                double q[3];
                Apply(m.bind[k], &P[3ull * i], q);
                qx.push_back(q[0]);
                qy.push_back(q[1]);
                qz.push_back(q[2]);
            }
            if (static_cast<int>(qx.size()) < kMinPts) { o.why[k] = "too few vertices (" + std::to_string(qx.size()) + ")"; continue; }
            const double y0 = *std::min_element(qy.begin(), qy.end()), y1 = *std::max_element(qy.begin(), qy.end());
            std::vector<double> cxs, czs, rs;
            const double start = y0 + kSlice / 2.0;
            for (int s = 0;; ++s) {
                const double yc = start + kSlice * static_cast<double>(s);
                if (!(yc < y1)) break;
                std::vector<double> sx, sz;
                for (std::size_t i = 0; i < qy.size(); ++i)
                    if (std::fabs(qy[i] - yc) < kSlice / 2.0) { sx.push_back(qx[i]); sz.push_back(qz[i]); }
                if (static_cast<int>(sx.size()) < kMinPts) continue;
                double cx, cz, rr;
                if (!Circle(sx, sz, cx, cz, rr)) continue;
                cxs.push_back(cx);
                czs.push_back(cz);
                rs.push_back(rr);
            }
            if (rs.size() < 2) { o.why[k] = "fewer than 2 slices"; continue; }
            const double cx = Median(cxs), cz = Median(czs);
            const double rk = (std::max)(kMinR, Percentile(rs, 20.0) - a_inset);
            float a[3] = { static_cast<float>(cx), a_today.a[k][1], static_cast<float>(cz) };
            float b[3] = { static_cast<float>(cx), a_today.b[k][1], static_cast<float>(cz) };
            if (k == kRows - 1) a[1] = static_cast<float>(tipY - rk - a_inset);
            if (!rowOk(a, b, static_cast<float>(rk))) { o.why[k] = "the fitted capsule would be inside out"; continue; }
            std::memcpy(o.rows.a[k], a, sizeof(a));
            std::memcpy(o.rows.b[k], b, sizeof(b));
            o.rows.r[k] = static_cast<float>(rk);
            o.fitted[k] = true;
            ++o.fittedN;
        }
        return true;
    }

    struct Scales { double gen[kRows]{ 1, 1, 1, 1, 1, 1 }; double base{ 1.0 }, scrot{ 1.0 }; bool known{ false }; };
    struct AlongRow { int n{ 0 }, copies{ 0 }; double p20{ -1.0 }, minV{ -1.0 }, maxV{ -1.0 }, e{ 1.0 }, bindP20{ -1.0 }, yEnd{ 0.0 }; bool thin{ false }; };

    inline bool FitAlong(const Mesh& m, double a_mix, double a_inset, const Rows& a_today, const Scales& a_sc, FitOut& o, AlongRow (&ar)[kRows], std::string& why,
                         bool a_fillThin = false)
    {
        o = FitOut{};
        o.rows = a_today;
        for (auto& x : ar) x = AlongRow{};
        if (m.nShaft < kMinPts) { why = "too few shaft vertices"; return false; }
        if (m.w8.size() != 8ull * static_cast<std::size_t>(m.nShaft)) { why = "no skin weights read"; return false; }
        const bool mix = a_mix >= 0.0 && m.have0 && m.p0.size() == m.p1.size();
        std::vector<double> P(m.p1.size());
        for (std::size_t i = 0; i < P.size(); ++i) P[i] = mix ? m.p0[i] + (m.p1[i] - m.p0[i]) * a_mix : m.p1[i];
        std::vector<double> P6(P.size());
        for (int i = 0; i < m.nShaft; ++i) Apply(m.bind[kRows - 1], &P[3ull * i], &P6[3ull * i]);
        double tipY = -1e30;
        for (int i = 0; i < m.nShaft; ++i) tipY = (std::max)(tipY, P6[3ull * i + 1]);
        o.tipY = tipY;
        if (!(tipY > 0.0 && tipY < 20.0)) { why = "the mesh's tip is not past Gen06 (" + std::to_string(tipY) + " unit-u)"; return false; }
        for (int i = 0; i < m.nShaft; ++i) ++o.nHeavy[m.heavy[static_cast<std::size_t>(i)]];
        double S8[8];
        for (int k = 0; k < kRows; ++k) S8[k] = a_sc.known && std::isfinite(a_sc.gen[k]) && a_sc.gen[k] > 0.0 ? a_sc.gen[k] : 1.0;
        S8[6] = a_sc.known && std::isfinite(a_sc.base) && a_sc.base > 0.0 ? a_sc.base : 1.0;
        S8[7] = a_sc.known && std::isfinite(a_sc.scrot) && a_sc.scrot > 0.0 ? a_sc.scrot : 1.0;

        const auto midY = [&](int k, int j) {
            const Xf&    xn = m.bind[j];
            const double ml[3] = { 0.5 * (a_today.a[j][0] + a_today.b[j][0]), 0.5 * (a_today.a[j][1] + a_today.b[j][1]), 0.5 * (a_today.a[j][2] + a_today.b[j][2]) };
            const double dd[3] = { ml[0] - xn.t[0], ml[1] - xn.t[1], ml[2] - xn.t[2] };
            double sk[3], q[3];
            for (int c = 0; c < 3; ++c) sk[c] = (xn.R[c] * dd[0] + xn.R[3 + c] * dd[1] + xn.R[6 + c] * dd[2]) / xn.s;
            Apply(m.bind[k], sk, q);
            return q[1];
        };
        for (int k = 0; k < kRows; ++k) {
          std::vector<double> qx, qy, qz;
          std::vector<int>    qi;
          std::vector<double> cxs, czs, rs, rb, es;
          std::vector<int>    slot;
          int nSlices = 0;
          for (int pass = 0; pass < 2 && rs.size() < 2; ++pass) {
            if (pass == 1 && !a_fillThin) break;
            qx.clear(); qy.clear(); qz.clear(); qi.clear(); cxs.clear(); czs.clear(); rs.clear(); rb.clear(); es.clear(); slot.clear();
            nSlices = 0;
            double lo = a_today.b[k][1], hi = a_today.a[k][1];
            if (pass == 1) {
                if (k > 0) { const double y = midY(k, k - 1); if (std::isfinite(y) && y < lo) lo = y; }
                if (k + 1 < kRows) { const double y = midY(k, k + 1); if (std::isfinite(y) && y > hi) hi = y; }
            }
            for (int i = 0; i < m.nShaft; ++i) {
                if (pass == 0 && m.heavy[static_cast<std::size_t>(i)] != k) continue;
                double q[3];
                Apply(m.bind[k], &P[3ull * i], q);
                if (pass == 1 && !(q[1] >= lo && q[1] <= hi)) continue;
                qx.push_back(q[0]);
                qy.push_back(q[1]);
                qz.push_back(q[2]);
                qi.push_back(i);
            }
            if (static_cast<int>(qx.size()) < kMinPts) { o.why[k] = "too few vertices (" + std::to_string(qx.size()) + ")"; continue; }
            const double y0 = *std::min_element(qy.begin(), qy.end()), y1 = *std::max_element(qy.begin(), qy.end());

            double yEnd = y1;
            if (k == 0 && pass == 0) {
                yEnd = (std::max)(y1, static_cast<double>(a_today.a[k][1]));
                const double y = midY(k, k + 1);
                if (std::isfinite(y)) yEnd = (std::max)(yEnd, y);
            }
            ar[k].yEnd = yEnd;
            ar[k].thin = pass == 1;
            const double start = y0 + kSlice / 2.0;
            for (int s = 0;; ++s) {
                const double yc = start + kSlice * static_cast<double>(s);
                if (!(yc < yEnd)) break;
                nSlices = s + 1;
                std::vector<double> sx, sz;
                double e = 0.0;
                for (std::size_t i = 0; i < qy.size(); ++i)
                    if (std::fabs(qy[i] - yc) < kSlice / 2.0) {
                        sx.push_back(qx[i]);
                        sz.push_back(qz[i]);
                        const float* w = &m.w8[8ull * static_cast<std::size_t>(qi[i])];
                        double num = 0.0, den = 0.0;
                        for (int b = 0; b < 8; ++b) { num += w[b] * S8[b] * m.bindS8[b]; den += w[b]; }
                        e += den > 0.0 ? num / den : S8[k] * m.bindS8[k];
                    }
                if (static_cast<int>(sx.size()) < kMinPts) continue;
                double cx, cz, rr;
                if (!Circle(sx, sz, cx, cz, rr)) continue;
                e /= static_cast<double>(sx.size());
                cxs.push_back(cx);
                czs.push_back(cz);
                rb.push_back(rr);
                es.push_back(e / (S8[k] * m.bindS8[k]));
                rs.push_back(rr * e / (S8[k] * m.bindS8[k]));
                slot.push_back(s);
            }
            if (rs.size() < 2) o.why[k] = pass == 1 ? "fewer than 2 slices, also along the length it covers" : "fewer than 2 slices";
          }
            if (rs.size() < 2) continue;

            std::vector<double> copies;
            int nc = 0;
            for (std::size_t i = 0; i < rs.size(); ++i) {
                const double before = i == 0 ? static_cast<double>(slot[i]) : 0.5 * static_cast<double>(slot[i] - slot[i - 1] - 1);
                const double after  = i + 1 == rs.size() ? static_cast<double>(nSlices - 1 - slot[i]) : 0.5 * static_cast<double>(slot[i + 1] - slot[i] - 1);
                const int    c      = (std::max)(1, static_cast<int>(std::floor(1.0 + before + after + 0.5)));
                for (int t = 0; t < c; ++t) copies.push_back(rs[i]);
                nc += c;
            }
            ar[k].n      = static_cast<int>(rs.size());
            ar[k].copies = nc;
            ar[k].p20    = Percentile(copies, 20.0);
            ar[k].minV   = *std::min_element(rs.begin(), rs.end());
            ar[k].maxV   = *std::max_element(rs.begin(), rs.end());
            ar[k].e      = Median(es);
            ar[k].bindP20 = Percentile(rb, 20.0);
            const double cx = Median(cxs), cz = Median(czs);
            const double rk = (std::max)(kMinR, ar[k].p20 - a_inset);
            float a[3] = { static_cast<float>(cx), a_today.a[k][1], static_cast<float>(cz) };
            float b[3] = { static_cast<float>(cx), a_today.b[k][1], static_cast<float>(cz) };
            if (k == kRows - 1) a[1] = static_cast<float>(tipY - rk - a_inset);
            const bool ok = std::isfinite(a[0]) && std::isfinite(a[1]) && std::isfinite(a[2]) && std::isfinite(b[0]) && std::isfinite(b[1]) && std::isfinite(b[2]) &&
                            std::isfinite(rk) && rk > 0.0 && a[1] > b[1];
            if (!ok) { o.why[k] = "the fitted capsule would be inside out"; continue; }
            std::memcpy(o.rows.a[k], a, sizeof(a));
            std::memcpy(o.rows.b[k], b, sizeof(b));
            o.rows.r[k] = static_cast<float>(rk);
            o.fitted[k] = true;
            ++o.fittedN;
        }
        return true;
    }

    inline std::string StyleOf(const std::string& a_path)
    {
        std::string p = BodyDiskCore::Lower(a_path);
        for (char& c : p) if (c == '/') c = '\\';
        const std::size_t sl = p.find_last_of('\\');
        const std::string f = sl == std::string::npos ? p : p.substr(sl + 1);
        for (const char* s : { "m2", "r2", "c", "m", "r" }) {
            const std::string pre = std::string(s) + "_genitals";
            if (f.compare(0, pre.size(), pre) == 0) return s;
        }
        return "custom";
    }
}
