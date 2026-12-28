// OwnSkinMap.cpp - PPB's bone weights, laid on a body by its texture coordinates
#include "OwnSkinMap.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cctype>
#include <iterator>

namespace PpbBreast::OwnSkinMap {

    namespace {
        constexpr const char* kChain[6] = { "L Breast01", "L Breast02", "L Breast03", "R Breast01", "R Breast02", "R Breast03" };

        template <class T>
        bool Take(const std::uint8_t*& a_p, const std::uint8_t* a_end, T& a_v) {
            if (static_cast<std::size_t>(a_end - a_p) < sizeof(T)) return false;
            std::memcpy(&a_v, a_p, sizeof(T));
            a_p += sizeof(T);
            return true;
        }
        std::int64_t Cell(std::int64_t a_i, std::int64_t a_j) { return (a_i << 32) ^ (a_j & 0xFFFFFFFFll); }
        std::int64_t FloorCell(double a_x) { return static_cast<std::int64_t>(std::floor(a_x * 256.0)); }
    }

    double HalfToDouble(std::uint16_t a_h) {
        const std::uint32_t s = (a_h & 0x8000u) << 16;
        std::uint32_t e = (a_h >> 10) & 0x1Fu, m = a_h & 0x3FFu, f;
        if (e == 0) {
            if (!m) f = s;
            else {
                e = 113;
                while (!(m & 0x400u)) { m <<= 1; --e; }
                m &= 0x3FFu;
                f = s | (e << 23) | (m << 13);
            }
        } else if (e == 31) f = s | 0x7F800000u | (m << 13);
        else f = s | ((e + 112u) << 23) | (m << 13);
        float out;
        std::memcpy(&out, &f, 4);
        return static_cast<double>(out);
    }

    std::uint16_t DoubleToHalf(double a_d) {
        std::uint64_t d;
        std::memcpy(&d, &a_d, 8);
        const std::uint16_t h_sgn = static_cast<std::uint16_t>((d & 0x8000000000000000ull) >> 48);
        std::uint64_t       d_exp = d & 0x7ff0000000000000ull;
        std::uint64_t       d_sig;
        if (d_exp >= 0x40f0000000000000ull) {
            if (d_exp == 0x7ff0000000000000ull) {
                d_sig = d & 0x000fffffffffffffull;
                if (d_sig != 0) {
                    std::uint16_t ret = static_cast<std::uint16_t>(0x7c00u + (d_sig >> 42));
                    if (ret == 0x7c00u) ++ret;
                    return static_cast<std::uint16_t>(h_sgn + ret);
                }
                return static_cast<std::uint16_t>(h_sgn + 0x7c00u);
            }
            return static_cast<std::uint16_t>(h_sgn + 0x7c00u);
        }
        if (d_exp <= 0x3f00000000000000ull) {
            if (d_exp < 0x3e60000000000000ull) return h_sgn;
            d_exp >>= 52;
            d_sig = 0x0010000000000000ull + (d & 0x000fffffffffffffull);
            d_sig <<= (d_exp - 998);
            if ((d_sig & 0x003fffffffffffffull) != 0x0010000000000000ull) d_sig += 0x0010000000000000ull;
            const std::uint16_t h_sig = static_cast<std::uint16_t>(d_sig >> 53);
            return static_cast<std::uint16_t>(h_sgn + h_sig);
        }
        const std::uint16_t h_exp = static_cast<std::uint16_t>((d_exp - 0x3f00000000000000ull) >> 42);
        d_sig = d & 0x000fffffffffffffull;
        if ((d_sig & 0x000007ffffffffffull) != 0x0000020000000000ull) d_sig += 0x0000020000000000ull;
        const std::uint16_t h_sig = static_cast<std::uint16_t>(d_sig >> 42);
        return static_cast<std::uint16_t>(h_sgn + h_exp + h_sig);
    }

    bool BestRec(std::uint8_t a_rec[12], double& a_hs, const int* a_keep, int a_nKeep) {
        std::uint16_t h[4]{};
        int           id[4]{}, n = 0;
        for (int q = 0; q < 4; ++q) {
            std::uint16_t x;
            std::memcpy(&x, a_rec + 2 * q, 2);
            if (HalfToDouble(x) > 0.0) { h[n] = x; id[n] = a_rec[8 + q]; ++n; }
        }
        if (n == 0) return false;
        bool   fixed[4]{};
        double v0[4]{}, s0 = 0.0;
        for (int k = 0; k < n; ++k) {
            for (int i = 0; a_keep && i < a_nKeep; ++i) fixed[k] = fixed[k] || a_keep[i] == id[k];
            v0[k] = HalfToDouble(h[k]);
            s0 += v0[k];
        }
        std::uint16_t best[4]{ h[0], h[1], h[2], h[3] };
        double        bErr = std::fabs(s0 - 1.0), bMove = 0.0;
        int           bN = 0, combos = 1;
        for (int k = 0; k < n; ++k) combos *= 3;
        for (int c = 1; c < combos; ++c) {
            std::uint16_t t[4]{ h[0], h[1], h[2], h[3] };
            int           x = c, moved = 0;
            double        s = 0.0, mv = 0.0;
            bool          ok = true;
            for (int k = 0; k < n && ok; ++k, x /= 3) {
                const int d = x % 3;
                if (d == 0) { s += v0[k]; continue; }
                const std::uint32_t mag = h[k] & 0x7FFFu;
                if (fixed[k] || (d == 1 && mag < 2u) || (d == 2 && mag + 1u >= 0x7C00u)) { ok = false; continue; }
                t[k] = static_cast<std::uint16_t>(d == 1 ? h[k] - 1u : h[k] + 1u);
                const double tv = HalfToDouble(t[k]);
                s += tv;
                mv += std::fabs(tv - v0[k]);
                ++moved;
            }
            if (!ok) continue;
            const double e = std::fabs(s - 1.0);
            if (e < bErr || (e == bErr && (moved < bN || (moved == bN && mv < bMove)))) {
                std::memcpy(best, t, sizeof best);
                bErr  = e;
                bN    = moved;
                bMove = mv;
            }
        }
        if (bN == 0) return false;
        struct Slot { double w; int j; std::uint16_t h; };
        Slot sl[4];
        for (int k = 0; k < n; ++k) sl[k] = { HalfToDouble(best[k]), id[k], best[k] };
        std::stable_sort(sl, sl + n, [](const Slot& a, const Slot& b) { return a.w > b.w || (a.w == b.w && a.j < b.j); });
        std::memset(a_rec, 0, 12);
        a_hs = 0.0;
        for (int k = 0; k < n; ++k) {
            std::memcpy(a_rec + 2 * k, &sl[k].h, 2);
            a_rec[8 + k] = static_cast<std::uint8_t>(sl[k].j);
            a_hs += sl[k].w;
        }
        return true;
    }

    namespace {

        void NormRow4(const double a_w[4], float a_out[4], WeightNorm* a_wn) {
            double s   = 0.0;
            int    big = -1;
            for (int q = 0; q < 4; ++q)
                if (a_w[q] > 0.0) {
                    s += a_w[q];
                    if (big < 0 || a_w[q] > a_w[big]) big = q;
                }
            for (int q = 0; q < 4; ++q) a_out[q] = static_cast<float>(a_w[q] > 0.0 && s > 0.0 ? a_w[q] / s : a_w[q]);
            if (big < 0) return;
            double o = 0.0;
            for (int q = 0; q < 4; ++q)
                if (q != big && a_w[q] > 0.0) o += static_cast<double>(a_out[q]);
            a_out[big] = static_cast<float>(1.0 - o);
            if (!a_wn) return;
            double f = 0.0;
            for (int q = 0; q < 4; ++q)
                if (a_w[q] > 0.0) f += static_cast<double>(a_out[q]);
            ++a_wn->rows;
            a_wn->before = (std::max)(a_wn->before, std::fabs(s - 1.0));
            a_wn->after  = (std::max)(a_wn->after, std::fabs(f - 1.0));
        }
    }

    double PairwiseSum(const double* a, int n) {
        if (n < 8) {
            double res = -0.0;
            for (int i = 0; i < n; ++i) res += a[i];
            return res;
        }
        if (n <= 128) {
            double r[8];
            for (int k = 0; k < 8; ++k) r[k] = a[k];
            int i = 8;
            for (; i < n - (n % 8); i += 8)
                for (int k = 0; k < 8; ++k) r[k] += a[i + k];
            double res = ((r[0] + r[1]) + (r[2] + r[3])) + ((r[4] + r[5]) + (r[6] + r[7]));
            for (; i < n; ++i) res += a[i];
            return res;
        }
        int n2 = n / 2;
        n2 -= n2 % 8;
        return PairwiseSum(a, n2) + PairwiseSum(a + n2, n - n2);
    }
    double RowSum(const double* a, int n) { return 0.0 + PairwiseSum(a, n); }

    bool Load(const std::uint8_t* a_bytes, std::size_t a_n, Map& m) {
        m = Map{};
        const std::uint8_t* p   = a_bytes;
        const std::uint8_t* end = a_bytes + a_n;
        auto fail = [&](const char* w) { m.ok = false; m.why = w; return false; };
        if (!a_bytes || a_n < 8 || std::memcmp(p, "PPBUVM1\0", 8) != 0) return fail("not a PPB map (no PPBUVM1 magic)");
        p += 8;
        std::uint32_t nb = 0;
        if (!Take(p, end, m.version) || !Take(p, end, m.kind) || !Take(p, end, m.flags) || !Take(p, end, nb) || !Take(p, end, m.nv) || !Take(p, end, m.nt))
            return fail("its header is cut short");
        if (m.version != 2) return fail("version is not 2");
        if (m.kind != 1) return fail("kind is not 1 (sampled triangles) - the only kind stage 1 reads");
        if (nb != kBones) return fail("it does not hold exactly 50 bones");
        if (m.nv == 0 || m.nv > 65535 || m.nt == 0 || m.nt > 1000000) return fail("its point / triangle counts are out of range");
        for (int k = 0; k < 2; ++k) if (!Take(p, end, m.lo[k])) return fail("cut short (box)");
        for (int k = 0; k < 2; ++k) if (!Take(p, end, m.hi[k])) return fail("cut short (box)");
        if (!(m.lo[0] < m.hi[0]) || !(m.lo[1] < m.hi[1])) return fail("its UV box is empty");
        std::uint32_t sl = 0;
        if (!Take(p, end, sl) || sl > 4096 || static_cast<std::size_t>(end - p) < sl) return fail("cut short (source text)");
        m.source.assign(reinterpret_cast<const char*>(p), sl);
        p += sl;
        for (int k = 0; k < kBones; ++k) {
            Bone& b = m.bones[k];
            std::uint8_t side = 0;
            if (!Take(p, end, side) || static_cast<std::size_t>(end - p) < 64 + 52) return fail("cut short (bones)");
            std::memcpy(b.ppb, p, 32); p += 32;
            std::memcpy(b.soft, p, 32); p += 32;
            std::memcpy(b.xf, p, 52); p += 52;
            b.ppb[31] = b.soft[31] = '\0';
            b.side = side;
            if (side > 1 || std::strncmp(b.ppb, side ? "PPB_BrR_" : "PPB_BrL_", 8) != 0 || std::strncmp(b.soft, side ? "Soft_R" : "Soft_L", 6) != 0)
                return fail("a bone name / side is not PPB's");
            const char rc = b.ppb[8];
            b.ring = rc == 'A' ? 0 : rc == 'B' ? 1 : rc == 'C' ? 2 : rc == 'N' ? 3 : -1;
            if (b.ring < 0) return fail("a bone name has no ring letter (A / B / C / N)");
            for (float v : b.xf) if (!std::isfinite(v)) return fail("a skinToBone number is not finite");
            for (int j = 0; j < k; ++j)
                if (std::strcmp(m.bones[j].ppb, b.ppb) == 0 || std::strcmp(m.bones[j].soft, b.soft) == 0) return fail("a bone name appears twice");
        }
        m.uv.resize(2ull * m.nv); m.pos.resize(3ull * m.nv); m.nW.resize(m.nv); m.wCol.resize(4ull * m.nv); m.wVal.resize(4ull * m.nv);
        for (std::uint32_t v = 0; v < m.nv; ++v) {
            std::uint16_t uh[2];
            float         ps[3];
            std::uint8_t  nw = 0;
            if (!Take(p, end, uh[0]) || !Take(p, end, uh[1]) || !Take(p, end, ps[0]) || !Take(p, end, ps[1]) || !Take(p, end, ps[2]) || !Take(p, end, nw))
                return fail("cut short (points)");
            if (nw > 4) return fail("a point has more than 4 entries");
            m.uv[2 * v] = HalfToDouble(uh[0]); m.uv[2 * v + 1] = HalfToDouble(uh[1]);
            for (int k = 0; k < 3; ++k) m.pos[3 * v + k] = static_cast<double>(ps[k]);
            m.nW[v] = nw;
            for (int k = 0; k < 4; ++k) {
                std::uint8_t c = 0;
                double       w = 0.0;
                if (!Take(p, end, c) || !Take(p, end, w)) return fail("cut short (weights)");
                if (k < nw && (c >= kBones || !std::isfinite(w))) return fail("a weight entry is out of range");
                m.wCol[4 * v + k] = c; m.wVal[4 * v + k] = w;
            }
        }
        m.tris.resize(3ull * m.nt);
        for (std::uint32_t t = 0; t < 3 * m.nt; ++t) {
            std::uint16_t x = 0;
            if (!Take(p, end, x)) return fail("cut short (triangles)");
            if (x >= m.nv) return fail("a triangle names a point that does not exist");
            m.tris[t] = x;
        }
        if (static_cast<std::size_t>(end - p) != 4 || std::memcmp(p, "END1", 4) != 0) return fail("no END1 trailer where it belongs");

        for (std::uint32_t t = 0; t < m.nt; ++t) {
            double mn[2], mx[2];
            for (int ax = 0; ax < 2; ++ax) {
                const double a = m.uv[2 * m.tris[3 * t] + ax], b = m.uv[2 * m.tris[3 * t + 1] + ax], c = m.uv[2 * m.tris[3 * t + 2] + ax];
                mn[ax] = (std::min)((std::min)(a, b), c);
                mx[ax] = (std::max)((std::max)(a, b), c);
            }
            const std::int64_t i0 = FloorCell(mn[0]), i1 = FloorCell(mx[0]), j0 = FloorCell(mn[1]), j1 = FloorCell(mx[1]);
            if (i1 - i0 > 256 || j1 - j0 > 256) return fail("a triangle spans more than the whole UV square");
            for (std::int64_t i = i0; i <= i1; ++i)
                for (std::int64_t j = j0; j <= j1; ++j) m.grid[Cell(i, j)].push_back(static_cast<int>(t));
        }
        m.ok = true;
        return true;
    }

    namespace {

        bool Find(const Map& m, const double q[2], const double qpos[3], double a_row[kBones]) {
            const auto it = m.grid.find(Cell(FloorCell(q[0]), FloorCell(q[1])));
            if (it == m.grid.end()) return false;
            bool   found = false;
            double bestD = 0.0, bestB[3]{};
            int    bestT = -1;
            for (int t : it->second) {
                const std::uint32_t* tv = &m.tris[3ull * t];
                const double*        a  = &m.uv[2ull * tv[0]];
                const double*        b  = &m.uv[2ull * tv[1]];
                const double*        c  = &m.uv[2ull * tv[2]];
                const double v0[2] = { b[0] - a[0], b[1] - a[1] }, v1[2] = { c[0] - a[0], c[1] - a[1] }, v2[2] = { q[0] - a[0], q[1] - a[1] };
                const double den = v0[0] * v1[1] - v1[0] * v0[1];
                if (std::fabs(den) < 1e-14) continue;
                const double l1 = (v2[0] * v1[1] - v1[0] * v2[1]) / den;
                const double l2 = (v0[0] * v2[1] - v2[0] * v0[1]) / den;
                const double l0 = 1.0 - l1 - l2;
                if ((std::min)((std::min)(l0, l1), l2) < -1e-5) continue;
                double d[3];
                for (int k = 0; k < 3; ++k)
                    d[k] = (l0 * m.pos[3ull * tv[0] + k] + l1 * m.pos[3ull * tv[1] + k] + l2 * m.pos[3ull * tv[2] + k]) - qpos[k];
                const double d3 = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
                if (!found || d3 < bestD) { found = true; bestD = d3; bestT = t; bestB[0] = l0; bestB[1] = l1; bestB[2] = l2; }
            }
            if (!found) return false;
            double cw[3][kBones];
            std::memset(cw, 0, sizeof cw);
            const std::uint32_t* tv = &m.tris[3ull * bestT];
            for (int c = 0; c < 3; ++c)
                for (int k = 0; k < m.nW[tv[c]]; ++k) cw[c][m.wCol[4ull * tv[c] + k]] += m.wVal[4ull * tv[c] + k];
            for (int j = 0; j < kBones; ++j) a_row[j] = bestB[0] * cw[0][j] + bestB[1] * cw[1][j] + bestB[2] * cw[2][j];
            return true;
        }
    }

    const char* Compute(const Map& m, const Target& t, std::uint8_t* a_scratch, std::uint8_t* a_edited, double* a_lost, Stats& st) {
        st = Stats{};
        if (!m.ok) return "the map is not loaded";
        if (!t.vdata || !t.names || !a_scratch || !a_edited) return "a buffer is missing";
        if (t.n <= 0 || t.stride < 24 || t.uvOff + 4 > t.stride || t.skinOff + 12 > t.stride || t.uvOff < 12 || t.skinOff < 12) return "the vertex layout is out of range";
        if (t.nb <= 0 || t.nb + kBones > 255) return "her bones + 50 would pass 255 (a vertex names its bones with one byte)";
        const int nc = t.nb + kBones;
        bool isChain[kMaxCols]{};
        for (int j = 0; j < t.nb; ++j) {
            const char* nm = t.names[j];
            if (!nm) return "a skin bone has no name";
            if (std::strncmp(nm, "Soft_", 5) == 0) return "she is already skinned to GT's Soft_* bones (stage 1 leaves GT bodies alone)";
            if (std::strncmp(nm, "PPB_Br", 6) == 0) return "she already carries PPB's own breast bones";
            for (const char* c : kChain)
                if (std::strcmp(nm, c) == 0) { isChain[j] = true; ++st.chainCols; }
        }
        int nonIdx[kMaxCols], nNon = 0, chIdx[8], nCh = 0;
        for (int j = 0; j < nc; ++j) {
            if (isChain[j]) chIdx[nCh++] = j;
            else nonIdx[nNon++] = j;
        }
        int    nLost   = 0;
        double lostSum = 0.0;
        for (int v = 0; v < t.n; ++v) {
            a_edited[v] = 0;
            const std::uint8_t* src = t.vdata + static_cast<std::size_t>(v) * t.stride;
            std::uint16_t uvh[2], wh[4];
            std::memcpy(uvh, src + t.uvOff, 4);
            std::memcpy(wh, src + t.skinOff, 8);
            const std::uint8_t* ix = src + t.skinOff + 8;
            double XT[kMaxCols];
            std::memset(XT, 0, sizeof(double) * nc);
            for (int q = 0; q < 4; ++q) {
                if (ix[q] >= t.nb) return "a vertex names a bone past her list";
                XT[ix[q]] += HalfToDouble(wh[q]);
            }
            const double quv[2] = { HalfToDouble(uvh[0]), HalfToDouble(uvh[1]) };
            float        pf[3];
            std::memcpy(pf, src, 12);
            const double qpos[3] = { pf[0], pf[1], pf[2] };
            double XG[kBones];
            std::memset(XG, 0, sizeof XG);
            const bool inBox = quv[0] >= m.lo[0] && quv[1] >= m.lo[1] && quv[0] <= m.hi[0] && quv[1] <= m.hi[1];
            if (inBox) {
                ++st.box;
                double row[kBones];
                if (!Find(m, quv, qpos, row)) {

                    std::uint32_t kBest = 0;
                    double        dBest = 0.0;
                    for (std::uint32_t k = 0; k < m.nv; ++k) {
                        const double du = m.uv[2ull * k] - quv[0], dv = m.uv[2ull * k + 1] - quv[1];
                        const double dd = (-0.0 + du * du) + dv * dv;
                        if (k == 0 || dd < dBest) { dBest = dd; kBest = k; }
                    }
                    std::memset(row, 0, sizeof row);
                    for (int k = 0; k < m.nW[kBest]; ++k) row[m.wCol[4ull * kBest + k]] += m.wVal[4ull * kBest + k];
                    ++st.fallback;
                }
                for (int j = 0; j < kBones; ++j) if (row[j] != 0.0) XG[j] = row[j];
                double sl = 0.0, sr = 0.0;
                for (int j = 0; j < kBones; ++j) (m.bones[j].side ? sr : sl) += XG[j];
                if (sl > 1e-4) ++st.softL;
                if (sr > 1e-4) ++st.softR;
            }
            const double softSum = RowSum(XG, kBones);
            double chv[8];
            for (int k = 0; k < nCh; ++k) chv[k] = XT[chIdx[k]];
            const double chainSum = RowSum(chv, nCh);
            double X[kMaxCols];
            if (softSum > 1e-4) {
                double nn[kMaxCols];
                for (int k = 0; k < nNon; ++k) nn[k] = XT[nonIdx[k]];
                const double nonchain = RowSum(nn, nNon);
                const double f        = (1.0 - softSum) / (std::max)(nonchain, 1e-9);
                for (int j = 0; j < nc; ++j) X[j] = (XT[j] * (isChain[j] ? 0.0 : 1.0)) * f;
                for (int k = 0; k < kBones; ++k) X[t.nb + k] = XG[k];
                ++st.gtPts;
                if (softSum >= 0.999) ++st.share1;
            } else if (chainSum > 1e-9) {
                double nn[kMaxCols];
                for (int k = 0; k < nNon; ++k) nn[k] = XT[nonIdx[k]];
                const double oth = RowSum(nn, nNon);
                if (oth <= 1e-9) return "a vertex carries ONLY chain weight outside GT's region";
                for (int j = 0; j < nc; ++j) X[j] = (XT[j] * (isChain[j] ? 0.0 : 1.0)) / oth;
                ++st.step4;
                st.step4ChainMax = (std::max)(st.step4ChainMax, chainSum);
            } else {
                continue;
            }
            ++st.changed;

            int    nz[kMaxCols], nnz = 0;
            double nzv[kMaxCols];
            for (int j = 0; j < nc; ++j)
                if (X[j] > 0.0) { nzv[nnz] = X[j]; nz[nnz++] = j; }
            if (nnz == 0) return "a changed vertex has no positive weight left";
            const double tot = RowSum(nzv, nnz);
            int order[kMaxCols];
            for (int k = 0; k < nnz; ++k) order[k] = nz[k];
            std::stable_sort(order, order + nnz, [&](int a, int b) { return X[a] > X[b] || (X[a] == X[b] && a < b); });
            const int nk = nnz < 4 ? nnz : 4;
            if (nnz > 4) ++st.want5;
            double kv[4];
            for (int k = 0; k < nk; ++k) kv[k] = X[order[k]];
            const double  kept = RowSum(kv, nk);
            std::uint16_t h[4]{};
            for (int k = 0; k < nk; ++k) h[k] = DoubleToHalf(X[order[k]] / kept);
            if (nk > 1) {
                double hd[3];
                for (int k = 1; k < nk; ++k) hd[k - 1] = HalfToDouble(h[k]);
                h[0] = DoubleToHalf(1.0 - RowSum(hd, nk - 1));
            }
            struct Slot { double w; int j; std::uint16_t h; };
            Slot sl[4];
            int  ns = 0;
            for (int k = 0; k < nk; ++k) {
                const double w = HalfToDouble(h[k]);
                if (w > 0.0) sl[ns++] = { w, order[k], h[k] };
            }
            std::stable_sort(sl, sl + ns, [](const Slot& a, const Slot& b) { return a.w > b.w || (a.w == b.w && a.j < b.j); });
            std::uint8_t rec[12]{};
            double       hs = 0.0;
            for (int k = 0; k < ns; ++k) {
                std::memcpy(rec + 2 * k, &sl[k].h, 2);
                rec[8 + k] = static_cast<std::uint8_t>(sl[k].j);
                hs += sl[k].w;
            }
            const double lost = tot > 0.0 ? (tot - kept) / tot : 0.0;
            lostSum += lost;
            st.lostMax = (std::max)(st.lostMax, lost);
            if (a_lost) a_lost[nLost] = lost;
            ++nLost;
            std::uint8_t* dst = a_scratch + static_cast<std::size_t>(v) * t.stride + t.skinOff;
            if (std::memcmp(dst, rec, 12) != 0) BestRec(rec, hs, nullptr, 0);
            if (std::memcmp(dst, rec, 12) != 0) {
                std::memcpy(dst, rec, 12);
                a_edited[v] = 1;
                ++st.edited;
                st.halfSumErrMax = (std::max)(st.halfSumErrMax, std::fabs(hs - 1.0));
                bool ppb = false;
                for (int k = 0; k < ns; ++k)
                    if (sl[k].j >= t.nb) { ppb = true; ++st.perBone[sl[k].j - t.nb]; }
                if (ppb) ++st.ppbPts;
            }
        }
        st.lostMean = nLost ? lostSum / nLost : 0.0;
        if (a_lost && nLost > 0) {
            const int k95 = static_cast<int>(0.95 * (nLost - 1));
            std::nth_element(a_lost, a_lost + k95, a_lost + nLost);
            st.lostP95 = a_lost[k95];
        }
        return nullptr;
    }

    void PartitionRow(const std::uint8_t* a_skin12, float a_w[4], std::uint8_t a_pal[4], WeightNorm* a_wn) {
        double w[4];
        for (int q = 0; q < 4; ++q) {
            std::uint16_t h;
            std::memcpy(&h, a_skin12 + 2 * q, 2);
            w[q]     = HalfToDouble(h);
            a_pal[q] = w[q] > 0.0 ? a_skin12[8 + q] : 0;
        }
        NormRow4(w, a_w, a_wn);
    }

    const char* PlanACheck(const Target& t, const std::uint16_t* a_bones, int a_numBones, const std::uint16_t* a_vmap, int a_vertices, int a_bpv,
                           const void* a_weights, const void* a_palette) {
        if (!a_bones || a_numBones != t.nb) return "her partition does not list exactly her skin's bones";
        for (int k = 0; k < a_numBones; ++k)
            if (a_bones[k] != k) return "her partition's bone list is not 0 .. n-1 in order";
        if (a_vertices != t.n) return "her partition does not hold every point";
        if (a_bpv != 4) return "her partition does not keep 4 bones per point";
        if (!a_weights || !a_palette) return "her partition has no weights or no palette";
        if (a_vmap)
            for (int v = 0; v < a_vertices; ++v)
                if (a_vmap[v] != v) return "her partition's vertex map is not the identity";
        return nullptr;
    }
    void PlanAList(int a_nb, std::uint16_t* a_out) {
        for (int k = 0; k < a_nb + kBones; ++k) a_out[k] = static_cast<std::uint16_t>(k);
    }
    void PlanARows(const Target& t, const std::uint8_t* a_scratch, const std::uint8_t* a_edited, float* a_weights, std::uint8_t* a_palette, WeightNorm* a_wn) {
        for (int v = 0; v < t.n; ++v) {
            if (!a_edited[v]) continue;
            PartitionRow(a_scratch + static_cast<std::size_t>(v) * t.stride + t.skinOff, a_weights + 4ull * v, a_palette + 4ull * v, a_wn);
        }
    }

    void BoneRecord(const Map& m, int a_k, const Target& t, const std::uint8_t* a_scratch, const std::uint8_t* a_edited, std::uint8_t a_out[0x70]) {
        std::memset(a_out, 0, 0x70);
        const Bone& b = m.bones[a_k];
        std::memcpy(a_out, b.xf, 52);
        double R[9], tt[3];
        for (int i = 0; i < 9; ++i) R[i] = b.xf[i];
        for (int i = 0; i < 3; ++i) tt[i] = b.xf[9 + i];
        const double s = b.xf[12];
        const int    g = t.nb + a_k;
        double mn[3]{}, mx[3]{};
        int    cnt = 0;
        auto qOf = [&](int v, double q[3]) {
            float pf[3];
            std::memcpy(pf, a_scratch + static_cast<std::size_t>(v) * t.stride, 12);
            const double P[3] = { pf[0], pf[1], pf[2] };
            for (int i = 0; i < 3; ++i) q[i] = s * (P[0] * R[3 * i] + P[1] * R[3 * i + 1] + P[2] * R[3 * i + 2]) + tt[i];
        };
        auto carries = [&](int v) {
            const std::uint8_t* sk = a_scratch + static_cast<std::size_t>(v) * t.stride + t.skinOff;
            for (int q = 0; q < 4; ++q) {
                std::uint16_t h;
                std::memcpy(&h, sk + 2 * q, 2);
                if (sk[8 + q] == g && HalfToDouble(h) > 0.0) return true;
            }
            return false;
        };
        for (int v = 0; v < t.n; ++v) {
            if (!a_edited[v] || !carries(v)) continue;
            double q[3];
            qOf(v, q);
            for (int i = 0; i < 3; ++i) {
                if (!cnt || q[i] < mn[i]) mn[i] = q[i];
                if (!cnt || q[i] > mx[i]) mx[i] = q[i];
            }
            ++cnt;
        }
        double c[3]{}, rad = 0.0;
        if (cnt) {
            for (int i = 0; i < 3; ++i) c[i] = (mn[i] + mx[i]) / 2.0;
            for (int v = 0; v < t.n; ++v) {
                if (!a_edited[v] || !carries(v)) continue;
                double q[3];
                qOf(v, q);
                const double d0 = q[0] - c[0], d1 = q[1] - c[1], d2 = q[2] - c[2];
                rad = (std::max)(rad, std::sqrt((-0.0 + d0 * d0 + d1 * d1) + d2 * d2));
            }
        }
        const float bound[4] = { static_cast<float>(c[0]), static_cast<float>(c[1]), static_cast<float>(c[2]), static_cast<float>(rad) };
        std::memcpy(a_out + 0x34, bound, 16);
        const float extra[7] = { bound[0], bound[1], bound[2], bound[3], bound[3], bound[3], 0.f };
        std::memcpy(a_out + 0x44, extra, 28);

    }

    Xf XfFrom13(const float v[13]) {
        Xf x;
        for (int i = 0; i < 9; ++i) x.R[i] = v[i];
        for (int i = 0; i < 3; ++i) x.t[i] = v[9 + i];
        x.s = v[12];
        return x;
    }
    Xf Compose(const Xf& a, const Xf& b) {
        Xf o;
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j) o.R[3 * i + j] = a.R[3 * i] * b.R[j] + a.R[3 * i + 1] * b.R[3 + j] + a.R[3 * i + 2] * b.R[6 + j];
        for (int i = 0; i < 3; ++i) o.t[i] = a.s * (a.R[3 * i] * b.t[0] + a.R[3 * i + 1] * b.t[1] + a.R[3 * i + 2] * b.t[2]) + a.t[i];
        o.s = a.s * b.s;
        return o;
    }
    Xf Inverse(const Xf& x) {
        Xf o;
        const double is = x.s != 0.0 ? 1.0 / x.s : 0.0;
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j) o.R[3 * i + j] = x.R[3 * j + i];
        for (int i = 0; i < 3; ++i) o.t[i] = -is * (o.R[3 * i] * x.t[0] + o.R[3 * i + 1] * x.t[1] + o.R[3 * i + 2] * x.t[2]);
        o.s = is;
        return o;
    }
    bool XfFinite(const Xf& x) {
        for (double v : x.R) if (!std::isfinite(v)) return false;
        for (double v : x.t) if (!std::isfinite(v)) return false;
        return std::isfinite(x.s) && x.s > 0.0;
    }

    std::uint64_t Fnv(const void* a_p, std::size_t a_n, std::uint64_t h) {
        const auto* p = static_cast<const std::uint8_t*>(a_p);
        for (std::size_t i = 0; i < a_n; ++i) { h ^= p[i]; h *= 1099511628211ull; }
        return h;
    }

    namespace {

        std::int64_t BCell(double a_x, double a_lo, double a_hi, std::uint32_t a_cells) {
            return static_cast<std::int64_t>(std::floor((a_x - a_lo) / (a_hi - a_lo + 1e-9) * static_cast<double>(a_cells)));
        }

        inline int MapOfBt1(int a_j) { return a_j < kButtRows ? kButtRows + a_j : a_j - kButtRows; }
    }

    bool LoadButt(const std::uint8_t* a_bytes, std::size_t a_n, ButtMap& m) {
        m = ButtMap{};
        const std::uint8_t* p   = a_bytes;
        const std::uint8_t* end = a_bytes + a_n;
        auto fail = [&](const char* w) { m.ok = false; m.why = w; return false; };
        if (!a_bytes || a_n < 8 || std::memcmp(p, "PPBUVM1\0", 8) != 0) return fail("not a PPB map (no PPBUVM1 magic)");
        p += 8;
        std::uint32_t nb = 0;
        if (!Take(p, end, m.version) || !Take(p, end, m.kind) || !Take(p, end, m.flags) || !Take(p, end, m.region) || !Take(p, end, m.combine) || !Take(p, end, nb) ||
            !Take(p, end, m.nv) || !Take(p, end, m.nt) || !Take(p, end, m.cells) || !Take(p, end, m.k))
            return fail("its header is cut short");
        if (m.version != 3 && m.version != 5) return fail("version is not 3 (the butt map) or 5 (his refit, B82 step 2)");
        if (m.kind != 1) return fail("kind is not 1 (sampled triangles)");
        if (m.region != 2) return fail("its region is not 2 (the butt)");
        if (m.combine != 2 && m.combine != 3) return fail("its combine rule is not 2 or 3 (the butt rules; 3 = B80's v4 anus side)");
        if (nb != kButtBones) return fail("it does not hold exactly 38 bones");
        if (m.k != kButtK) return fail("it does not store 3 entries per point");
        if (m.nv == 0 || m.nv > 65535 || m.nt == 0 || m.nt > 1000000) return fail("its point / triangle counts are out of range");
        if (m.cells < 1 || m.cells > 4096) return fail("its grid size is out of range");
        for (int k = 0; k < 2; ++k) if (!Take(p, end, m.lo[k])) return fail("cut short (box)");
        for (int k = 0; k < 2; ++k) if (!Take(p, end, m.hi[k])) return fail("cut short (box)");
        if (!(m.lo[0] < m.hi[0]) || !(m.lo[1] < m.hi[1])) return fail("its UV box is empty");
        if (!Take(p, end, m.pelEps) || !Take(p, end, m.mergeEps) || !Take(p, end, m.candZ0) || !Take(p, end, m.candZ1) || !Take(p, end, m.candY)) return fail("cut short (constants)");
        if (!(m.pelEps >= 0.0 && m.pelEps < 1.0) || !(m.mergeEps >= 0.0 && m.mergeEps < 1.0) || !std::isfinite(m.candZ0) || !std::isfinite(m.candZ1) ||
            !std::isfinite(m.candY))
            return fail("a combine constant is out of range");
        std::uint32_t sl = 0;
        if (!Take(p, end, sl) || sl > 4096 || static_cast<std::size_t>(end - p) < sl) return fail("cut short (source text)");
        m.source.assign(reinterpret_cast<const char*>(p), sl);
        p += sl;
        for (auto& s : m.byRow) for (int& r : s) r = -1;
        for (int k = 0; k < kButtBones; ++k) {
            ButtBone&    b = m.bones[k];
            std::uint8_t side = 0, row = 0, cls = 0;
            if (!Take(p, end, side) || !Take(p, end, row) || !Take(p, end, cls) || static_cast<std::size_t>(end - p) < 64 + 24) return fail("cut short (bones)");
            std::memcpy(b.name, p, 32); p += 32;
            std::memcpy(b.anchor, p, 32); p += 32;
            std::memcpy(b.rest, p, 12); p += 12;
            std::memcpy(b.skin, p, 12); p += 12;
            b.name[31] = b.anchor[31] = '\0';
            b.side = side; b.row = row; b.cls = cls;

            if (side != (k >= kButtRows ? 1 : 0) || row != k % kButtRows) return fail("its bones are not in the order L rows 0-18, then R rows 0-18");
            if (cls > 2) return fail("a bone's class is not soft / medium / firm");
            if (std::strncmp(b.name, side ? "PPB_BtR_" : "PPB_BtL_", 8) != 0 || std::strcmp(b.anchor, side ? "PPB_BtR" : "PPB_BtL") != 0)
                return fail("a bone name / anchor / side is not PPB's");
            for (float v : b.rest) if (!std::isfinite(v) || std::fabs(v) > 40.f) return fail("a bone's rest is not a number / farther than 40 u");
            for (int j = 0; j < k; ++j) if (std::strcmp(m.bones[j].name, b.name) == 0) return fail("a bone name appears twice");
            m.byRow[side][row] = k;
        }
        m.uv.resize(2ull * m.nv); m.pos.resize(3ull * m.nv); m.S.resize(m.nv); m.nPhi.resize(m.nv); m.phiCol.resize(static_cast<std::size_t>(kButtK) * m.nv);
        m.phiVal.resize(static_cast<std::size_t>(kButtK) * m.nv);
        for (std::uint32_t v = 0; v < m.nv; ++v) {
            double       uv[2], ps[3], s = 0.0;
            std::uint8_t n = 0;
            if (!Take(p, end, uv[0]) || !Take(p, end, uv[1]) || !Take(p, end, ps[0]) || !Take(p, end, ps[1]) || !Take(p, end, ps[2]) || !Take(p, end, s) || !Take(p, end, n))
                return fail("cut short (points)");
            if (n > kButtK) return fail("a point has more than 3 entries");
            if (!std::isfinite(uv[0]) || !std::isfinite(uv[1]) || !std::isfinite(ps[0]) || !std::isfinite(ps[1]) || !std::isfinite(ps[2]) || !(s >= 0.0 && s <= 1.0))
                return fail("a point's UV / position / share is out of range");
            m.uv[2 * v] = uv[0]; m.uv[2 * v + 1] = uv[1];
            for (int k = 0; k < 3; ++k) m.pos[3 * v + k] = ps[k];
            m.S[v] = s; m.nPhi[v] = n;
            for (int q = 0; q < kButtK; ++q) {
                std::uint8_t c = 0;
                double       w = 0.0;
                if (!Take(p, end, c) || !Take(p, end, w)) return fail("cut short (phi)");
                if (q < n && (c >= kButtBones || !std::isfinite(w) || w < 0.0)) return fail("a phi entry is out of range");
                m.phiCol[static_cast<std::size_t>(kButtK) * v + q] = c; m.phiVal[static_cast<std::size_t>(kButtK) * v + q] = w;
            }
        }
        m.tris.resize(3ull * m.nt);
        for (std::uint32_t t = 0; t < 3 * m.nt; ++t) {
            std::uint32_t x = 0;
            if (!Take(p, end, x)) return fail("cut short (triangles)");
            if (x >= m.nv) return fail("a triangle names a point that does not exist");
            m.tris[t] = x;
        }

        if (m.version == 5) {
            if (static_cast<std::size_t>(end - p) < 4 || std::memcmp(p, "V5B1", 4) != 0) return fail("map v5 without its V5B1 block");
            p += 4;
            for (int k = 0; k < kButtBones; ++k) {
                ButtBone5& b = m.b5[k];
                if (!Take(p, end, b.uv[0]) || !Take(p, end, b.uv[1])) return fail("cut short (v5 anchors)");
                for (float* v : { b.ref, b.refN, b.capD, b.capS })
                    for (int q = 0; q < 3; ++q) if (!Take(p, end, v[q])) return fail("cut short (v5 anchors)");
                if (!Take(p, end, b.capR) || !Take(p, end, b.rim) || !Take(p, end, b.hip) || !Take(p, end, b.top) || static_cast<std::size_t>(end - p) < 4)
                    return fail("cut short (v5 anchors)");
                std::memcpy(b.band, p, 4);
                p += 4;
                b.band[3] = '\0';
                bool fin = std::isfinite(b.uv[0]) && std::isfinite(b.uv[1]) && std::isfinite(b.capR) && b.capR > 0.05f && b.capR < 40.f;
                for (const float* v : { b.ref, b.refN, b.capD, b.capS })
                    for (int q = 0; q < 3; ++q) fin = fin && std::isfinite(v[q]) && std::fabs(v[q]) < 200.f;
                const float nl = std::sqrt(b.refN[0] * b.refN[0] + b.refN[1] * b.refN[1] + b.refN[2] * b.refN[2]);
                if (!fin || !(nl > 0.5f && nl < 1.5f)) return fail("a v5 anchor / normal / capsule is out of range");
                if (b.band[0] != 'B' && b.band[0] != 'L' && b.band[0] != 'M' && b.band[0] != 'U' && b.band[0] != 'T') return fail("a v5 band name is not B / L / M / U / T");
                if (b.band[1] < '1' || b.band[1] > '9') return fail("a v5 band number is not 1 - 9");
            }
            std::uint32_t nz = 0;
            if (!Take(p, end, nz) || nz > static_cast<std::uint32_t>(kButtZoneMax)) return fail("the v5 zone count is out of range");
            m.zones.resize(nz);
            for (std::uint32_t q = 0; q < nz; ++q) {
                ButtZone&    z = m.zones[q];
                std::uint8_t sd = 0, zn = 0;
                if (!Take(p, end, sd) || !Take(p, end, zn) || !Take(p, end, z.uv[0]) || !Take(p, end, z.uv[1]) || !Take(p, end, z.ref[0]) || !Take(p, end, z.ref[1]) ||
                    !Take(p, end, z.ref[2]))
                    return fail("cut short (v5 zones)");
                if (sd > 1 || zn > 1 || !std::isfinite(z.uv[0]) || !std::isfinite(z.uv[1])) return fail("a v5 zone point is out of range");
                z.side = sd;
                z.zone = zn;
            }
            m.v5 = true;
        }
        if (static_cast<std::size_t>(end - p) != 4 || std::memcmp(p, "END1", 4) != 0) return fail("no END1 trailer where it belongs");
        for (std::uint32_t t = 0; t < m.nt; ++t) {
            double mn[2], mx[2];
            for (int ax = 0; ax < 2; ++ax) {
                const double a = m.uv[2 * m.tris[3 * t] + ax], b = m.uv[2 * m.tris[3 * t + 1] + ax], c = m.uv[2 * m.tris[3 * t + 2] + ax];
                mn[ax] = (std::min)((std::min)(a, b), c);
                mx[ax] = (std::max)((std::max)(a, b), c);
            }
            const std::int64_t i0 = BCell(mn[0], m.lo[0], m.hi[0], m.cells), i1 = BCell(mx[0], m.lo[0], m.hi[0], m.cells);
            const std::int64_t j0 = BCell(mn[1], m.lo[1], m.hi[1], m.cells), j1 = BCell(mx[1], m.lo[1], m.hi[1], m.cells);
            if (i1 - i0 > static_cast<std::int64_t>(m.cells) || j1 - j0 > static_cast<std::int64_t>(m.cells)) return fail("a triangle spans more than the whole UV box");
            for (std::int64_t i = i0; i <= i1; ++i)
                for (std::int64_t j = j0; j <= j1; ++j) m.grid[Cell(i, j)].push_back(static_cast<int>(t));
        }
        m.ok = true;
        return true;
    }

    namespace {
        constexpr int kAncNear = 12;

        inline void UvPos(const Target& a_t, int a_v, double a_uv[2], double a_p[3]) {
            const std::uint8_t* q = a_t.vdata + static_cast<std::size_t>(a_v) * a_t.stride;
            std::uint16_t       h[2];
            float               f[3];
            std::memcpy(h, q + a_t.uvOff, 4);
            std::memcpy(f, q, 12);
            a_uv[0] = HalfToDouble(h[0]);
            a_uv[1] = HalfToDouble(h[1]);
            for (int k = 0; k < 3; ++k) a_p[k] = f[k];
        }

        void SmallestEig(const double a_c[9], double a_v[3]) {
            double A[3][3], V[3][3] = { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 } };
            for (int i = 0; i < 3; ++i)
                for (int j = 0; j < 3; ++j) A[i][j] = a_c[3 * i + j];
            for (int sweep = 0; sweep < 12; ++sweep)
                for (int pp = 0; pp < 2; ++pp)
                    for (int qq = pp + 1; qq < 3; ++qq) {
                        if (std::fabs(A[pp][qq]) < 1e-18) continue;
                        const double th = 0.5 * std::atan2(2.0 * A[pp][qq], A[qq][qq] - A[pp][pp]);
                        const double c = std::cos(th), s = std::sin(th);
                        for (int k = 0; k < 3; ++k) {
                            const double akp = A[k][pp], akq = A[k][qq];
                            A[k][pp] = c * akp - s * akq;
                            A[k][qq] = s * akp + c * akq;
                        }
                        for (int k = 0; k < 3; ++k) {
                            const double apk = A[pp][k], aqk = A[qq][k];
                            A[pp][k] = c * apk - s * aqk;
                            A[qq][k] = s * apk + c * aqk;
                        }
                        for (int k = 0; k < 3; ++k) {
                            const double vkp = V[k][pp], vkq = V[k][qq];
                            V[k][pp] = c * vkp - s * vkq;
                            V[k][qq] = s * vkp + c * vkq;
                        }
                    }
            int m = 0;
            for (int i = 1; i < 3; ++i) if (A[i][i] < A[m][m]) m = i;
            for (int k = 0; k < 3; ++k) a_v[k] = V[k][m];
        }

        bool NearUv(const Target& a_t, const double a_uv[2], int a_side, double a_p[3], double* a_gap, bool a_normal, const float a_refN[3], double a_n[3],
                    int* a_idx = nullptr, int* a_nIdx = nullptr) {
            const double sx = a_side ? 1.0 : -1.0;
            double       bd[kAncNear];
            int          bi[kAncNear];
            int          nb = 0;
            for (int v = 0; v < a_t.n; ++v) {
                double uv[2], ps[3];
                UvPos(a_t, v, uv, ps);
                if (!(ps[0] * sx >= -0.05) || !std::isfinite(uv[0]) || !std::isfinite(uv[1])) continue;
                const double du = uv[0] - a_uv[0], dv = uv[1] - a_uv[1], d = du * du + dv * dv;
                if (nb == kAncNear && !(d < bd[nb - 1])) continue;
                bool dup = false;
                for (int i = 0; i < nb && !dup; ++i) {
                    double q[3], uq[2];
                    UvPos(a_t, bi[i], uq, q);
                    dup = std::fabs(q[0] - ps[0]) + std::fabs(q[1] - ps[1]) + std::fabs(q[2] - ps[2]) < 1e-4;
                }
                if (dup) continue;
                int j = nb < kAncNear ? nb++ : kAncNear - 1;
                while (j > 0 && bd[j - 1] > d) { bd[j] = bd[j - 1]; bi[j] = bi[j - 1]; --j; }
                bd[j] = d;
                bi[j] = v;
            }
            if (nb < 1) return false;
            if (a_idx && a_nIdx) {
                for (int i = 0; i < nb; ++i) a_idx[i] = bi[i];
                *a_nIdx = nb;
            }
            double uv0[2];
            UvPos(a_t, bi[0], uv0, a_p);
            if (a_gap) *a_gap = std::sqrt(bd[0]);
            if (!a_normal) return true;
            if (nb < 4) return false;
            double c[3] = { 0, 0, 0 }, C[9] = { 0, 0, 0, 0, 0, 0, 0, 0, 0 }, P[kAncNear][3];
            for (int i = 0; i < nb; ++i) {
                double uq[2];
                UvPos(a_t, bi[i], uq, P[i]);
                for (int k = 0; k < 3; ++k) c[k] += P[i][k] / nb;
            }
            for (int i = 0; i < nb; ++i)
                for (int a = 0; a < 3; ++a)
                    for (int b = 0; b < 3; ++b) C[3 * a + b] += (P[i][a] - c[a]) * (P[i][b] - c[b]);
            SmallestEig(C, a_n);
            const double l = std::sqrt(a_n[0] * a_n[0] + a_n[1] * a_n[1] + a_n[2] * a_n[2]);
            if (!(l > 1e-9) || !std::isfinite(l)) return false;
            const double sg = (a_n[0] * a_refN[0] + a_n[1] * a_refN[1] + a_n[2] * a_refN[2]) < 0.0 ? -1.0 : 1.0;
            for (int k = 0; k < 3; ++k) a_n[k] *= sg / l;
            return true;
        }
    }

    bool RingNormal(const double (*a_p)[3], int a_n, const float a_refN[3], double a_out[3]) {
        static_assert(kAncNear == 12, "ButtAnchorSet::ring holds 12");
        if (!a_p || a_n < 4 || a_n > kAncNear) return false;
        double c[3] = { 0, 0, 0 }, C[9] = { 0, 0, 0, 0, 0, 0, 0, 0, 0 };
        for (int i = 0; i < a_n; ++i)
            for (int k = 0; k < 3; ++k) c[k] += a_p[i][k] / a_n;
        for (int i = 0; i < a_n; ++i)
            for (int a = 0; a < 3; ++a)
                for (int b = 0; b < 3; ++b) C[3 * a + b] += (a_p[i][a] - c[a]) * (a_p[i][b] - c[b]);
        SmallestEig(C, a_out);
        const double l = std::sqrt(a_out[0] * a_out[0] + a_out[1] * a_out[1] + a_out[2] * a_out[2]);
        if (!(l > 1e-9) || !std::isfinite(l)) return false;
        const double sg = (a_out[0] * a_refN[0] + a_out[1] * a_refN[1] + a_out[2] * a_refN[2]) < 0.0 ? -1.0 : 1.0;
        for (int k = 0; k < 3; ++k) a_out[k] *= sg / l;
        return true;
    }
    const char* ButtAnchors(const ButtMap& a_m, const Target& a_t, ButtAnchorSet& a_o) {
        a_o = ButtAnchorSet{};
        if (!a_m.ok || !a_m.v5) return "the butt map is not v5";
        if (!a_t.vdata || a_t.n <= 0 || a_t.stride < 24 || a_t.uvOff < 12 || a_t.uvOff + 4 > a_t.stride) return "the vertex layout is out of range";
        for (int k = 0; k < kButtBones; ++k) {
            const ButtBone5& b = a_m.b5[k];
            double           p[3], n[3], gap = 0.0;
            a_o.v[k] = -1;
            if (!NearUv(a_t, b.uv, a_m.bones[k].side, p, &gap, true, b.refN, n, a_o.ring[k], &a_o.nRing[k])) continue;
            a_o.v[k] = a_o.ring[k][0];
            for (int q = 0; q < 3; ++q) {
                a_o.p[k][q] = static_cast<float>(p[q]);
                a_o.n[k][q] = static_cast<float>(n[q]);
            }
            a_o.gapUv[k] = static_cast<float>(gap);
            a_o.ok[k]    = true;
        }
        a_o.nZone = static_cast<int>(a_m.zones.size() < static_cast<std::size_t>(kButtZoneMax) ? a_m.zones.size() : kButtZoneMax);
        for (int q = 0; q < a_o.nZone; ++q) {
            double p[3], gap = 0.0, nn[3];
            const float none[3] = { 0.f, 0.f, 0.f };
            int zr[12], zn = 0;
            a_o.zv[q] = -1;
            if (!NearUv(a_t, a_m.zones[static_cast<std::size_t>(q)].uv, a_m.zones[static_cast<std::size_t>(q)].side, p, &gap, false, none, nn, zr, &zn)) continue;
            a_o.zv[q] = zr[0];
            for (int k = 0; k < 3; ++k) a_o.z[q][k] = static_cast<float>(p[k]);
            a_o.zOk[q] = true;
        }
        return nullptr;
    }

    namespace {

        bool FindButt(const ButtMap& m, const double q[2], const double qpos[3], double a_row[kButtBones], double& a_S, double& a_gap) {
            for (int ax = 0; ax < 2; ++ax)
                if (q[ax] < m.lo[ax] - 1e-6 || q[ax] > m.hi[ax] + 1e-6) return false;
            const auto it = m.grid.find(Cell(BCell(q[0], m.lo[0], m.hi[0], m.cells), BCell(q[1], m.lo[1], m.hi[1], m.cells)));
            if (it == m.grid.end()) return false;
            bool   found = false;
            double bestD = 0.0, bestB[3]{};
            int    bestT = -1;
            for (int t : it->second) {
                const std::uint32_t* tv = &m.tris[3ull * t];
                const double*        a  = &m.uv[2ull * tv[0]];
                const double*        b  = &m.uv[2ull * tv[1]];
                const double*        c  = &m.uv[2ull * tv[2]];
                const double v0[2] = { b[0] - a[0], b[1] - a[1] }, v1[2] = { c[0] - a[0], c[1] - a[1] }, v2[2] = { q[0] - a[0], q[1] - a[1] };
                const double d = v0[0] * v1[1] - v0[1] * v1[0];
                if (std::fabs(d) < 1e-14) continue;
                const double l1 = (v2[0] * v1[1] - v2[1] * v1[0]) / d;
                const double l2 = (v0[0] * v2[1] - v0[1] * v2[0]) / d;
                const double l0 = 1.0 - l1 - l2;
                if ((std::min)((std::min)(l0, l1), l2) < -1e-5) continue;
                double dd[3];
                for (int k = 0; k < 3; ++k) dd[k] = (l0 * m.pos[3ull * tv[0] + k] + l1 * m.pos[3ull * tv[1] + k] + l2 * m.pos[3ull * tv[2] + k]) - qpos[k];
                const double gap = std::sqrt(dd[0] * dd[0] + dd[1] * dd[1] + dd[2] * dd[2]);
                if (!found || gap < bestD) { found = true; bestD = gap; bestT = t; bestB[0] = l0; bestB[1] = l1; bestB[2] = l2; }
            }
            if (!found) return false;
            double cw[3][kButtBones];
            std::memset(cw, 0, sizeof cw);
            const std::uint32_t* tv = &m.tris[3ull * bestT];
            for (int c = 0; c < 3; ++c)
                for (int q2 = 0; q2 < m.nPhi[tv[c]]; ++q2) cw[c][m.phiCol[static_cast<std::size_t>(kButtK) * tv[c] + q2]] += m.phiVal[static_cast<std::size_t>(kButtK) * tv[c] + q2];
            for (int j = 0; j < kButtBones; ++j) a_row[j] = bestB[0] * cw[0][j] + bestB[1] * cw[1][j] + bestB[2] * cw[2][j];
            a_S   = bestB[0] * m.S[tv[0]] + bestB[1] * m.S[tv[1]] + bestB[2] * m.S[tv[2]];
            a_gap = bestD;
            return true;
        }
        double Pct(double* a_x, int a_n, double a_q) {
            if (a_n <= 0) return 0.0;
            std::sort(a_x, a_x + a_n);
            const double pos = a_q * (a_n - 1);
            const int    lo  = static_cast<int>(std::floor(pos));
            const int    hi  = lo + 1 < a_n ? lo + 1 : lo;
            return a_x[lo] + (a_x[hi] - a_x[lo]) * (pos - lo);
        }
    }

    namespace {

        bool HasCi(const char* a_name, const char* a_key) {
            if (!a_name || !a_key) return false;
            const std::size_t n = std::strlen(a_name), k = std::strlen(a_key);
            for (std::size_t i = 0; i + k <= n; ++i) {
                std::size_t j = 0;
                while (j < k && std::tolower(static_cast<unsigned char>(a_name[i + j])) == std::tolower(static_cast<unsigned char>(a_key[j]))) ++j;
                if (j == k) return true;
            }
            return false;
        }
        bool GenitalName(const char* a_name) {
            for (const char* k : { "anus", "pussy", "vagina", "clitoral", "genital", "labia" })
                if (HasCi(a_name, k)) return true;
            return false;
        }
    }

    const char* CombineButt(const ButtMap& m, const Target& t, std::uint8_t* a_scratch, std::uint8_t* a_edited, double* a_work, ButtStats& st) {
        st = ButtStats{};
        st.rule = static_cast<int>(m.combine);
        const bool rule3 = m.combine == 3;
        if (!m.ok) return "the butt map is not loaded";
        if (!t.vdata || !t.names || !a_scratch || !a_edited || !a_work) return "a buffer is missing";
        if (t.n <= 0 || t.stride < 24 || t.uvOff + 4 > t.stride || t.skinOff + 12 > t.stride || t.uvOff < 12 || t.skinOff < 12) return "the vertex layout is out of range";
        if (t.nb <= 0 || t.nb + kButtBones > 255) return "her bones + 38 would pass 255 (a vertex names its bones with one byte)";
        const int nOwn = t.nb, nc = t.nb + kButtBones;
        int       pel = -1, bR = -1, bL = -1;
        bool      thigh[kMaxCols]{};
        bool      gen3[kMaxCols]{}, anus3[kMaxCols]{};
        for (int j = 0; j < nOwn; ++j) {
            const char* nm = t.names[j];
            if (!nm) return "a skin bone has no name";
            if (std::strncmp(nm, "PPB_Bt", 6) == 0) return "she already carries PPB's own butt bones";
            if (pel < 0 && std::strcmp(nm, "NPC Pelvis [Pelv]") == 0) pel = j;
            if (bR < 0 && std::strcmp(nm, "NPC R Butt") == 0) bR = j;
            if (bL < 0 && std::strcmp(nm, "NPC L Butt") == 0) bL = j;
            thigh[j] = std::strstr(nm, "Thigh") != nullptr;
            gen3[j]  = GenitalName(nm);
            anus3[j] = HasCi(nm, "anus");
        }
        if (pel < 0) return "her skin has no 'NPC Pelvis [Pelv]'";

        const bool pelOnly = t.buttPelvis && bR < 0 && bL < 0;
        if (pelOnly) bR = bL = nc;
        if (bR < 0 || bL < 0) return "her skin has no 'NPC R Butt' / 'NPC L Butt'";
        double* lossBuf = a_work;
        double* gapBuf  = a_work + t.n;
        double* visBuf  = a_work + 2 * static_cast<std::size_t>(t.n);
        int     nLoss = 0, nGap = 0;
        double  lossSum = 0.0, visSum = 0.0;
        for (int v = 0; v < t.n; ++v) {
            a_edited[v] = 0;
            const std::uint8_t* src = t.vdata + static_cast<std::size_t>(v) * t.stride;
            std::uint16_t uvh[2], wh[4];
            std::memcpy(uvh, src + t.uvOff, 4);
            std::memcpy(wh, src + t.skinOff, 8);
            const std::uint8_t* ix = src + t.skinOff + 8;
            double              wR = 0.0, wL = 0.0;
            for (int q = 0; q < 4; ++q) {
                if (ix[q] >= nOwn) return "a vertex names a bone past her list";
                if (wh[q] && ix[q] == bR) wR += HalfToDouble(wh[q]);
                if (wh[q] && ix[q] == bL) wL += HalfToDouble(wh[q]);
            }
            float pf[3];
            std::memcpy(pf, src, 12);
            const double P[3] = { pf[0], pf[1], pf[2] };
            if (!(wR > 0.0) && !(wL > 0.0) && !(P[2] > m.candZ0 && P[2] < m.candZ1 && P[1] < m.candY)) continue;
            ++st.cand;

            double W0[kMaxCols], X[kMaxCols];
            std::memset(W0, 0, sizeof(double) * nc);
            if (pelOnly) W0[nc] = 0.0;
            for (int q = 0; q < 4; ++q)
                if (wh[q]) W0[ix[q]] += HalfToDouble(wh[q]);
            std::memcpy(X, W0, sizeof(double) * nc);
            if (pelOnly) X[nc] = 0.0;
            const double quv[2] = { HalfToDouble(uvh[0]), HalfToDouble(uvh[1]) };
            double       row[kButtBones], sv = 0.0, gap = 0.0;
            if (!FindButt(m, quv, P, row, sv, gap)) {
                if (W0[bR] > 0.0 || W0[bL] > 0.0) {
                    ++st.outside;
                    for (int s : { bR, bL })
                        if (X[s] > 0.0) { X[pel] += X[s]; X[s] = 0.0; }
                }
            } else {
                ++st.looked;
                gapBuf[nGap++] = gap;
                const int side = P[0] >= 0.0 ? 1 : 0;
                double ph[kButtBones];
                for (int j = 0; j < kButtBones; ++j) {
                    const int mi = MapOfBt1(j);
                    ph[j] = m.bones[mi].side == side ? row[mi] : 0.0;
                }
                const double tot = RowSum(ph, kButtBones);
                if (tot > 0.0)
                    for (double& x : ph) x = x / tot;
                const double donor = X[pel] + ((0.0 + X[bR]) + X[bL]);
                const double bw    = (0.0 + X[bR]) + X[bL];
                double       tt    = tot > 0.0 ? (std::min)((std::max)(sv, bw), donor) : 0.0;
                X[bR] = 0.0;
                X[bL] = 0.0;
                X[pel] += bw - tt;
                if (tt > 0.0 && 0.0 < X[pel] && X[pel] < m.pelEps) { tt += X[pel]; X[pel] = 0.0; }
                for (int j = 0; j < kButtBones; ++j) X[nOwn + j] += tt * ph[j];
            }
            {
                double ownD[kMaxCols];
                for (int j = 0; j < nOwn; ++j) ownD[j] = std::fabs(X[j] - W0[j]);
                if (!(RowSum(X + nOwn, kButtBones) > 0.0) && !(RowSum(ownD, nOwn) > 1e-9)) continue;
            }

            double* w = X;
            int     own[kMaxCols], nOwnNz = 0, ppb[kButtBones], nPpb = 0;
            for (int j = 0; j < nc; ++j)
                if (w[j] > 1e-6) { if (j < nOwn) own[nOwnNz++] = j; else ppb[nPpb++] = j; }
            if (nOwnNz + nPpb > 4) ++st.want5;
            if (m.mergeEps > 0.0 && nPpb && nOwnNz + nPpb > 4) {
                int tiny[kMaxCols], nSmall = 0;
                for (int k = 0; k < nOwnNz; ++k)
                    if (w[own[k]] < m.mergeEps && own[k] != pel && !thigh[own[k]] && !(rule3 && gen3[own[k]])) tiny[nSmall++] = own[k];
                for (int k = 0; k < nSmall; ++k) {
                    const int i   = tiny[k];
                    int       big = -1;
                    for (int q = 0; q < nOwnNz; ++q)
                        if (own[q] != i && (big < 0 || w[own[q]] > w[big])) big = own[q];
                    if (big < 0) continue;
                    w[big] += w[i];
                    ++st.merged;
                    st.mergedMax = (std::max)(st.mergedMax, w[i]);
                    w[i] = 0.0;
                }
                int n2 = 0;
                for (int k = 0; k < nOwnNz; ++k) if (w[own[k]] > 0.0) own[n2++] = own[k];
                nOwnNz = n2;
            }
            double tppb = 0.0;
            bool   noSlot3 = false;
            if (nPpb) {
                double pv[kButtBones];
                for (int k = 0; k < nPpb; ++k) pv[k] = w[ppb[k]];
                tppb = RowSum(pv, nPpb);
                int o3 = -1;
                if (rule3 && nOwnNz >= 4) {
                    for (int k = 0; k < nOwnNz; ++k) {
                        const int j = own[k];
                        if (j == pel || thigh[j] || gen3[j]) continue;
                        if (o3 < 0 || w[j] < w[own[o3]] || (w[j] == w[own[o3]] && j > own[o3])) o3 = k;
                    }
                    if (o3 < 0) {
                        int pk = -1;
                        for (int k = 0; k < nOwnNz; ++k) if (own[k] == pel) pk = k;
                        if (pk >= 0 && tppb > 0.0 && tppb >= 0.5 * (w[pel] + tppb)) {
                            const double t2 = w[pel] + tppb;
                            for (int k = 0; k < nPpb; ++k) w[ppb[k]] = w[ppb[k]] * (t2 / tppb);
                            w[pel] = 0.0;
                            int n2 = 0;
                            for (int k = 0; k < nOwnNz; ++k) if (own[k] != pel) own[n2++] = own[k];
                            nOwnNz = n2;
                            tppb   = t2;
                            ++st.handOver;
                        } else {
                            for (int j = 0; j < nOwn; ++j) w[j] = W0[j];
                            for (int j = nOwn; j < nc; ++j) w[j] = 0.0;
                            for (int s : { bR, bL })
                                if (w[s] > 0.0) { w[pel] += w[s]; w[s] = 0.0; }
                            noSlot3 = true;
                            ++st.noSlot;
                        }
                    }
                }
                if (rule3 && nOwnNz >= 4 && o3 >= 0) {
                    const int oi = own[o3];
                    double    rv[kMaxCols];
                    int       rest[kMaxCols], nr = 0;
                    for (int k = 0; k < nOwnNz; ++k) if (k != o3) { rest[nr] = own[k]; rv[nr] = w[own[k]]; ++nr; }
                    const double rs = RowSum(rv, nr);
                    const double wo = w[oi];
                    for (int k = 0; k < nr; ++k) w[rest[k]] = w[rest[k]] + wo * w[rest[k]] / rs;
                    ++st.dropped;
                    st.droppedMax = (std::max)(st.droppedMax, wo);
                    w[oi] = 0.0;
                    for (int k = 0; k < nr; ++k) own[k] = rest[k];
                    nOwnNz = nr;
                } else if (!rule3 && nOwnNz >= 4) {
                    int o = 0;
                    for (int k = 1; k < nOwnNz; ++k)
                        if (w[own[k]] < w[own[o]] || (w[own[k]] == w[own[o]] && own[k] > own[o])) o = k;
                    const int oi = own[o];
                    double    rv[kMaxCols];
                    int       rest[kMaxCols], nr = 0;
                    for (int k = 0; k < nOwnNz; ++k) if (k != o) { rest[nr] = own[k]; rv[nr] = w[own[k]]; ++nr; }
                    const double rs = RowSum(rv, nr);
                    const double wo = w[oi];
                    for (int k = 0; k < nr; ++k) w[rest[k]] = w[rest[k]] + wo * w[rest[k]] / rs;
                    ++st.dropped;
                    st.droppedMax = (std::max)(st.droppedMax, wo);
                    w[oi] = 0.0;
                    for (int k = 0; k < nr; ++k) own[k] = rest[k];
                    nOwnNz = nr;
                }
                if (!noSlot3) {
                const int free = 4 - nOwnNz;
                int       order[kButtBones];
                for (int k = 0; k < nPpb; ++k) order[k] = ppb[k];
                std::stable_sort(order, order + nPpb, [&](int a, int b) { return w[a] > w[b] || (w[a] == w[b] && a < b); });
                const int nKeep = (std::min)(free, nPpb);
                double    dv[kButtBones], kv[kButtBones];
                int       nd = 0;
                for (int k = nKeep; k < nPpb; ++k) dv[nd++] = w[order[k]];
                for (int k = 0; k < nKeep; ++k) kv[k] = w[order[k]];
                const double dropped = RowSum(dv, nd);
                const double lossV   = tppb > 0.0 ? dropped / tppb : 0.0;
                visBuf[nLoss]    = dropped;
                lossBuf[nLoss++] = lossV;
                lossSum += lossV;
                visSum += dropped;
                const double kept = RowSum(kv, nKeep);
                for (int k = nKeep; k < nPpb; ++k) w[order[k]] = 0.0;
                if (kept > 0.0)
                    for (int k = 0; k < nKeep; ++k) w[order[k]] = w[order[k]] * (tppb / kept);
                }
            }
            {
                const double s = RowSum(w, nc);
                if (!(s > 0.0)) return "a changed vertex has no positive weight left";
                for (int j = 0; j < nc; ++j) w[j] = w[j] / s;
            }

            int    nzId[kMaxCols], nnz = 0;
            double nzW[kMaxCols];
            for (int j = 0; j < nc; ++j)
                if (w[j] > 0.0) { nzId[nnz] = j < nOwn ? j : nOwn + MapOfBt1(j - nOwn); nzW[nnz] = w[j]; ++nnz; }
            int ord[kMaxCols];
            for (int k = 0; k < nnz; ++k) ord[k] = k;
            std::stable_sort(ord, ord + nnz, [&](int a, int b) { return nzW[a] > nzW[b] || (nzW[a] == nzW[b] && nzId[a] < nzId[b]); });
            const int nk = nnz < 4 ? nnz : 4;
            double    kv4[4];
            for (int k = 0; k < nk; ++k) kv4[k] = nzW[ord[k]];
            const double  kept4 = RowSum(kv4, nk);
            std::uint16_t h[4]{};
            for (int k = 0; k < nk; ++k) h[k] = DoubleToHalf(nzW[ord[k]] / kept4);
            int keep3[4]{}, nKeep3 = 0;
            if (rule3) {
                int fix = -1;
                for (int k = 0; k < nk; ++k) {
                    const int id = nzId[ord[k]];
                    std::uint16_t h0 = 0;
                    int           n0 = 0;
                    if (id < nOwn && gen3[id])
                        for (int q = 0; q < 4; ++q)
                            if (wh[q] && ix[q] == id) { h0 = wh[q]; ++n0; }
                    if (n0 == 1) { h[k] = h0; keep3[nKeep3++] = id; }
                    else if (fix < 0) fix = k;
                }
                if (fix >= 0 && nk > 1) {
                    double hd[3];
                    int    nd = 0;
                    for (int k = 0; k < nk; ++k) if (k != fix) hd[nd++] = HalfToDouble(h[k]);
                    h[fix] = DoubleToHalf(1.0 - RowSum(hd, nd));
                }
            } else if (nk > 1) {
                double hd[3];
                for (int k = 1; k < nk; ++k) hd[k - 1] = HalfToDouble(h[k]);
                h[0] = DoubleToHalf(1.0 - RowSum(hd, nk - 1));
            }
            struct Slot { double w; int j; std::uint16_t h; };
            Slot sl[4];
            int  ns = 0;
            for (int k = 0; k < nk; ++k) {
                const double hv = HalfToDouble(h[k]);
                if (hv > 0.0) sl[ns++] = { hv, nzId[ord[k]], h[k] };
            }
            std::stable_sort(sl, sl + ns, [](const Slot& a, const Slot& b) { return a.w > b.w || (a.w == b.w && a.j < b.j); });
            std::uint8_t rec[12]{};
            double       hs = 0.0;
            for (int k = 0; k < ns; ++k) {
                std::memcpy(rec + 2 * k, &sl[k].h, 2);
                rec[8 + k] = static_cast<std::uint8_t>(sl[k].j);
                hs += sl[k].w;
            }
            std::uint8_t* dst = a_scratch + static_cast<std::size_t>(v) * t.stride + t.skinOff;
            if (std::memcmp(dst, rec, 12) != 0) BestRec(rec, hs, keep3, nKeep3);
            if (std::memcmp(dst, rec, 12) != 0) {
                std::memcpy(dst, rec, 12);
                a_edited[v] = 1;
                ++st.edited;
                st.halfSumErrMax = (std::max)(st.halfSumErrMax, std::fabs(hs - 1.0));
            }
        }

        st.lossMean = nLoss ? lossSum / nLoss : 0.0;
        st.visMean  = nLoss ? visSum / nLoss : 0.0;
        st.lossP95  = Pct(lossBuf, nLoss, 0.95);
        st.visP95   = Pct(visBuf, nLoss, 0.95);
        st.gapMed   = Pct(gapBuf, nGap, 0.5);
        st.gapP95   = Pct(gapBuf, nGap, 0.95);
        double fsNum[kButtBones]{}, fsDen[kButtBones]{}, cS[kButtBones]{}, cP[kButtBones][3]{};
        double shareSum = 0.0;
        for (int v = 0; v < t.n; ++v) {
            const std::uint8_t* src = t.vdata + static_cast<std::size_t>(v) * t.stride;
            const std::uint8_t* rec = a_scratch + static_cast<std::size_t>(v) * t.stride + t.skinOff;
            double ppbW[kButtBones]{}, share = 0.0, bwOld = 0.0, thighD = 0.0;
            bool   buttNow = false;
            int    tid[8], ntid = 0;
            double tdel[8]{};
            auto   thighAdd = [&](int a_id, double a_w) {
                for (int i = 0; i < ntid; ++i) if (tid[i] == a_id) { tdel[i] += a_w; return; }
                tid[ntid] = a_id; tdel[ntid++] = a_w;
            };
            for (int q = 0; q < 4; ++q) {
                std::uint16_t h, h0;
                std::memcpy(&h, rec + 2 * q, 2);
                std::memcpy(&h0, src + t.skinOff + 2 * q, 2);
                const int id = rec[8 + q], id0 = src[t.skinOff + 8 + q];
                if (h && id >= nOwn && id < nc) ppbW[id - nOwn] += HalfToDouble(h);
                if (h && (id == bR || id == bL)) buttNow = true;
                if (h0 && (id0 == bR || id0 == bL)) bwOld += HalfToDouble(h0);
                if (h && id < nOwn && thigh[id]) thighAdd(id, HalfToDouble(h));
                if (h0 && id0 < nOwn && thigh[id0]) thighAdd(id0, -HalfToDouble(h0));
            }
            for (int i = 0; i < ntid; ++i) thighD += std::fabs(tdel[i]);
            if (buttNow) ++st.buttLeft;
            if (rule3) {
                bool chg = false, an = false;
                for (int q = 0; q < 4; ++q) {
                    const int id0 = src[t.skinOff + 8 + q];
                    std::uint16_t h0;
                    std::memcpy(&h0, src + t.skinOff + 2 * q, 2);
                    if (!h0 || id0 >= nOwn) continue;
                    an = an || anus3[id0];
                    if (!gen3[id0]) continue;
                    bool same = false;
                    for (int q2 = 0; q2 < 4; ++q2) {
                        std::uint16_t h1;
                        std::memcpy(&h1, rec + 2 * q2, 2);
                        same = same || (rec[8 + q2] == id0 && h1 == h0);
                    }
                    chg = chg || !same;
                }
                st.keptChanged += chg ? 1 : 0;
                if (an) {
                    ++st.anusPts;
                    double sh = 0.0;
                    for (int k = 0; k < kButtBones; ++k) sh += ppbW[k];
                    if (sh > 0.0) {
                        ++st.anusPpb;
                        st.anusShareMean += sh;
                    }
                }
            }
            int nP = 0;
            float pf[3];
            std::memcpy(pf, src, 12);
            for (int k = 0; k < kButtBones; ++k) {
                if (!(ppbW[k] > 0.0)) continue;
                share += ppbW[k];
                ++nP;
                if ((pf[0] >= 0.f ? 1 : 0) != m.bones[k].side) ++st.otherSide;
            }
            if (!nP) continue;
            ++st.ppbPts;
            ++st.per[nP < 4 ? nP : 4];
            shareSum += share;
            st.shareMax = (std::max)(st.shareMax, share);
            if (share >= 0.5) ++st.shareGe05;
            ++st.ptsSide[pf[0] >= 0.f ? 1 : 0];
            st.thighMax = (std::max)(st.thighMax, std::fabs(thighD));
            for (int k = 0; k < kButtBones; ++k) {
                if (!(ppbW[k] > 0.004)) continue;
                ++st.perBone[k];
                fsNum[k] += bwOld * ppbW[k];
                fsDen[k] += share * ppbW[k];
                cS[k] += ppbW[k];
                for (int i = 0; i < 3; ++i) cP[k][i] += ppbW[k] * pf[i];
            }
        }
        st.shareMean = st.ppbPts ? shareSum / st.ppbPts : 0.0;
        if (st.anusPpb) st.anusShareMean /= st.anusPpb;
        for (int k = 0; k < kButtBones; ++k) {
            st.follow[k] = fsDen[k] > 1e-9 ? static_cast<float>(fsNum[k] / fsDen[k]) : 0.f;
            for (int i = 0; i < 3; ++i) st.centroid[k][i] = cS[k] > 0.0 ? static_cast<float>(cP[k][i] / cS[k]) : m.bones[k].skin[i];
        }
        return nullptr;
    }

    void PlanAListN(int a_total, std::uint16_t* a_out) {
        for (int k = 0; k < a_total; ++k) a_out[k] = static_cast<std::uint16_t>(k);
    }

    void ButtSkinToBone(const ButtMap& m, int a_k, const float a_butt13[13], float a_out13[13]) {
        std::memcpy(a_out13, a_butt13, 13 * sizeof(float));
        for (int i = 0; i < 3; ++i) a_out13[9 + i] = a_butt13[9 + i] - m.bones[a_k].rest[i];
    }

    void ButtBoneRecord(const ButtMap& m, int a_k, const Target& t, const std::uint8_t* a_scratch, const std::uint8_t* a_edited, int a_id, const float a_butt13[13],
                        std::uint8_t a_out[0x70]) {
        std::memset(a_out, 0, 0x70);
        float xf[13];
        ButtSkinToBone(m, a_k, a_butt13, xf);
        std::memcpy(a_out, xf, 52);
        double R[9], tt[3];
        for (int i = 0; i < 9; ++i) R[i] = xf[i];
        for (int i = 0; i < 3; ++i) tt[i] = xf[9 + i];
        const double s = xf[12];
        double mn[3]{}, mx[3]{};
        int    cnt = 0;
        auto qOf = [&](int v, double q[3]) {
            float pf[3];
            std::memcpy(pf, a_scratch + static_cast<std::size_t>(v) * t.stride, 12);
            const double P[3] = { pf[0], pf[1], pf[2] };
            for (int i = 0; i < 3; ++i) q[i] = s * (P[0] * R[3 * i] + P[1] * R[3 * i + 1] + P[2] * R[3 * i + 2]) + tt[i];
        };
        auto carries = [&](int v) {
            const std::uint8_t* sk = a_scratch + static_cast<std::size_t>(v) * t.stride + t.skinOff;
            for (int q = 0; q < 4; ++q) {
                std::uint16_t h;
                std::memcpy(&h, sk + 2 * q, 2);
                if (sk[8 + q] == a_id && HalfToDouble(h) > 0.0) return true;
            }
            return false;
        };
        for (int v = 0; v < t.n; ++v) {
            if (!a_edited[v] || !carries(v)) continue;
            double q[3];
            qOf(v, q);
            for (int i = 0; i < 3; ++i) {
                if (!cnt || q[i] < mn[i]) mn[i] = q[i];
                if (!cnt || q[i] > mx[i]) mx[i] = q[i];
            }
            ++cnt;
        }
        double c[3]{}, rad = 0.0;
        if (cnt) {
            for (int i = 0; i < 3; ++i) c[i] = (mn[i] + mx[i]) / 2.0;
            for (int v = 0; v < t.n; ++v) {
                if (!a_edited[v] || !carries(v)) continue;
                double q[3];
                qOf(v, q);
                const double d0 = q[0] - c[0], d1 = q[1] - c[1], d2 = q[2] - c[2];
                rad = (std::max)(rad, std::sqrt((-0.0 + d0 * d0 + d1 * d1) + d2 * d2));
            }
        }
        const float bound[4] = { static_cast<float>(c[0]), static_cast<float>(c[1]), static_cast<float>(c[2]), static_cast<float>(rad) };
        std::memcpy(a_out + 0x34, bound, 16);
        const float extra[7] = { bound[0], bound[1], bound[2], bound[3], bound[3], bound[3], 0.f };
        std::memcpy(a_out + 0x44, extra, 28);
    }

    namespace {

        void BOrder(int a_j, int& a_ring, int& a_body, char& a_letter, int& a_num) {
            if (a_j == 0) { a_ring = kBRingN; a_body = 0; a_letter = 'N'; a_num = 0; return; }
            if (a_j <= 10) { a_ring = kBRingD; a_body = a_j; a_letter = 'D'; a_num = a_j; return; }
            if (a_j <= 18) { a_ring = kBRingM; a_body = a_j; a_letter = 'M'; a_num = a_j - 10; return; }
            if (a_j <= 24) { a_ring = kBRingF; a_body = a_j; a_letter = 'F'; a_num = a_j - 18; return; }
            a_ring = kBRingK; a_body = a_j + 1; a_letter = 'K'; a_num = a_j - 24;
        }
        bool FindBreastB(const BreastBMap& m, const double q[2], const double qpos[3], double a_row[kBreastBBones], double& a_S, double& a_gap,
                         double* a_cdist = nullptr) {
            for (int ax = 0; ax < 2; ++ax)
                if (q[ax] < m.lo[ax] - 1e-6 || q[ax] > m.hi[ax] + 1e-6) return false;
            const auto it = m.grid.find(Cell(BCell(q[0], m.lo[0], m.hi[0], m.cells), BCell(q[1], m.lo[1], m.hi[1], m.cells)));
            if (it == m.grid.end()) return false;
            bool   found = false;
            double bestD = 0.0, bestB[3]{};
            int    bestT = -1;
            for (int t : it->second) {
                const std::uint32_t* tv = &m.tris[3ull * t];
                const double*        a  = &m.uv[2ull * tv[0]];
                const double*        b  = &m.uv[2ull * tv[1]];
                const double*        c  = &m.uv[2ull * tv[2]];
                const double v0[2] = { b[0] - a[0], b[1] - a[1] }, v1[2] = { c[0] - a[0], c[1] - a[1] }, v2[2] = { q[0] - a[0], q[1] - a[1] };
                const double d = v0[0] * v1[1] - v0[1] * v1[0];
                if (std::fabs(d) < 1e-14) continue;
                const double l1 = (v2[0] * v1[1] - v2[1] * v1[0]) / d;
                const double l2 = (v0[0] * v2[1] - v0[1] * v2[0]) / d;
                const double l0 = 1.0 - l1 - l2;
                if ((std::min)((std::min)(l0, l1), l2) < -1e-5) continue;
                double dd[3];
                for (int k = 0; k < 3; ++k) dd[k] = (l0 * m.pos[3ull * tv[0] + k] + l1 * m.pos[3ull * tv[1] + k] + l2 * m.pos[3ull * tv[2] + k]) - qpos[k];
                const double gap = std::sqrt(dd[0] * dd[0] + dd[1] * dd[1] + dd[2] * dd[2]);
                if (!found || gap < bestD) { found = true; bestD = gap; bestT = t; bestB[0] = l0; bestB[1] = l1; bestB[2] = l2; }
            }
            if (!found) return false;
            double cw[3][kBreastBBones];
            std::memset(cw, 0, sizeof cw);
            const std::uint32_t* tv = &m.tris[3ull * bestT];
            for (int c = 0; c < 3; ++c)
                for (int q2 = 0; q2 < m.nPhi[tv[c]]; ++q2)
                    cw[c][m.phiCol[static_cast<std::size_t>(kBreastBK) * tv[c] + q2]] += m.phiVal[static_cast<std::size_t>(kBreastBK) * tv[c] + q2];
            for (int j = 0; j < kBreastBBones; ++j) a_row[j] = bestB[0] * cw[0][j] + bestB[1] * cw[1][j] + bestB[2] * cw[2][j];
            a_S   = bestB[0] * m.S[tv[0]] + bestB[1] * m.S[tv[1]] + bestB[2] * m.S[tv[2]];
            a_gap = bestD;
            if (a_cdist) {
                double d = 1e300;
                for (int c = 0; c < 3; ++c) d = (std::min)(d, std::fabs(q[0] - m.uv[2ull * tv[c]]) + std::fabs(q[1] - m.uv[2ull * tv[c] + 1]));
                *a_cdist = d;
            }
            return true;
        }

        void BRecord(const double* a_X, int a_nc, std::uint8_t a_rec[12], double& a_hs) {
            int    nzId[kMaxCols], nnz = 0;
            double nzW[kMaxCols];
            for (int j = 0; j < a_nc; ++j)
                if (a_X[j] > 0.0) { nzId[nnz] = j; nzW[nnz] = a_X[j]; ++nnz; }
            int ord[kMaxCols];
            for (int k = 0; k < nnz; ++k) ord[k] = k;
            std::stable_sort(ord, ord + nnz, [&](int a, int b) { return nzW[a] > nzW[b] || (nzW[a] == nzW[b] && nzId[a] < nzId[b]); });
            const int nk = nnz < 4 ? nnz : 4;
            double    kept4 = 0.0;
            for (int k = 0; k < nk; ++k) kept4 += nzW[ord[k]];
            std::uint16_t h[4]{};
            for (int k = 0; k < nk; ++k) h[k] = DoubleToHalf(nzW[ord[k]] / kept4);
            if (nk > 1) {
                double s = 0.0;
                for (int k = 1; k < nk; ++k) s += HalfToDouble(h[k]);
                h[0] = DoubleToHalf(1.0 - s);
            }
            struct Slot { double w; int j; std::uint16_t h; };
            Slot sl[4];
            int  ns = 0;
            for (int k = 0; k < nk; ++k) {
                const double hv = HalfToDouble(h[k]);
                if (hv > 0.0) sl[ns++] = { hv, nzId[ord[k]], h[k] };
            }
            std::stable_sort(sl, sl + ns, [](const Slot& a, const Slot& b) { return a.w > b.w || (a.w == b.w && a.j < b.j); });
            std::memset(a_rec, 0, 12);
            a_hs = 0.0;
            for (int k = 0; k < ns; ++k) {
                std::memcpy(a_rec + 2 * k, &sl[k].h, 2);
                a_rec[8 + k] = static_cast<std::uint8_t>(sl[k].j);
                a_hs += sl[k].w;
            }
        }
    }

    bool LoadBreastB(const std::uint8_t* a_bytes, std::size_t a_n, BreastBMap& m) {
        m = BreastBMap{};
        const std::uint8_t* p   = a_bytes;
        const std::uint8_t* end = a_bytes + a_n;
        auto fail = [&](const char* w) { m.ok = false; m.why = w; return false; };
        if (!a_bytes || a_n < 8 || std::memcmp(p, "PPBUVM1\0", 8) != 0) return fail("not a PPB map (no PPBUVM1 magic)");
        p += 8;
        std::uint32_t nb = 0;
        if (!Take(p, end, m.version) || !Take(p, end, m.kind) || !Take(p, end, m.flags) || !Take(p, end, m.region) || !Take(p, end, m.combine) || !Take(p, end, nb) ||
            !Take(p, end, m.nv) || !Take(p, end, m.nt) || !Take(p, end, m.cells) || !Take(p, end, m.k))
            return fail("its header is cut short");
        if (m.version != 3) return fail("version is not 3");
        if (m.kind != 1) return fail("kind is not 1 (sampled triangles)");
        if (m.region != 1) return fail("its region is not 1 (the breast)");
        if (m.combine != 3) return fail("its combine rule is not 3 (the breast-B rule)");
        if (nb != kBreastBBones) return fail("it does not hold exactly 58 bones");
        if (m.k != kBreastBK) return fail("it does not store 3 entries per point");
        if (m.nv == 0 || m.nv > 65535 || m.nt == 0 || m.nt > 1000000) return fail("its point / triangle counts are out of range");
        if (m.cells < 1 || m.cells > 4096) return fail("its grid size is out of range");
        for (int k = 0; k < 2; ++k) if (!Take(p, end, m.lo[k])) return fail("cut short (box)");
        for (int k = 0; k < 2; ++k) if (!Take(p, end, m.hi[k])) return fail("cut short (box)");
        if (!(m.lo[0] < m.hi[0]) || !(m.lo[1] < m.hi[1])) return fail("its UV box is empty");
        double minSlots = 0.0;
        if (!Take(p, end, m.mergeEps) || !Take(p, end, m.phiMin) || !Take(p, end, minSlots) || !Take(p, end, m.midX)) return fail("cut short (constants)");
        if (!(m.mergeEps >= 0.0 && m.mergeEps < 1.0) || !(m.phiMin >= 0.0 && m.phiMin < 0.5) || !(minSlots >= 1.0 && minSlots <= 3.0) || !(m.midX >= 0.0 && m.midX < 1.0))
            return fail("a combine constant is out of range");
        m.minSlots = static_cast<int>(minSlots);
        std::uint32_t sl = 0;
        if (!Take(p, end, sl) || sl > 4096 || static_cast<std::size_t>(end - p) < sl) return fail("cut short (source text)");
        m.source.assign(reinterpret_cast<const char*>(p), sl);
        p += sl;
        for (int k = 0; k < kBreastBBones; ++k) {
            BreastBBone& b = m.bones[k];
            std::uint8_t side = 0, ring = 0, body = 0, pad = 0;
            if (!Take(p, end, side) || !Take(p, end, ring) || !Take(p, end, body) || !Take(p, end, pad) || !Take(p, end, b.sig) ||
                static_cast<std::size_t>(end - p) < 64 + 12 + 12 + 52)
                return fail("cut short (bones)");
            std::memcpy(b.name, p, 32); p += 32;
            std::memcpy(b.anchor, p, 32); p += 32;
            std::memcpy(b.rest, p, 12); p += 12;
            std::memcpy(b.skin, p, 12); p += 12;
            std::memcpy(b.xf, p, 52); p += 52;
            b.name[31] = b.anchor[31] = '\0';
            b.side = side; b.ring = ring; b.body = body;

            int  wr = 0, wb = 0, wn = 0;
            char wl = 0;
            BOrder(k % kBreastBSide, wr, wb, wl, wn);
            if (side != (k >= kBreastBSide ? 1 : 0) || ring != wr || body != wb) return fail("its bones are not in the order N, D1-D10, M1-M8, F1-F6, K1-K4 (L, then R)");
            char want[32];
            if (wl == 'N') std::snprintf(want, sizeof want, "PPB_Br%c_N", side ? 'R' : 'L');
            else std::snprintf(want, sizeof want, "PPB_Br%c_%c%d", side ? 'R' : 'L', wl, wn);
            if (std::strcmp(b.name, want) != 0 || std::strcmp(b.anchor, side ? "PPB_BrR" : "PPB_BrL") != 0) return fail("a bone name / anchor / side is not PPB's");
            if (ring == kBRingN ? b.sig != -1.0 : !(b.sig >= 0.0 && b.sig < 8.0)) return fail("a bone's angle is out of range");
            for (float v : b.rest) if (!std::isfinite(v) || std::fabs(v) > 40.f) return fail("a bone's rest is not a number / farther than 40 u");
            for (float v : b.skin) if (!std::isfinite(v)) return fail("a bone's skin point is not a number");
            if (!XfFinite(XfFrom13(b.xf))) return fail("a bone's skinToBone is not a number");
        }
        m.uv.resize(2ull * m.nv); m.pos.resize(3ull * m.nv); m.S.resize(m.nv); m.nPhi.resize(m.nv); m.phiCol.resize(static_cast<std::size_t>(kBreastBK) * m.nv);
        m.phiVal.resize(static_cast<std::size_t>(kBreastBK) * m.nv);
        for (std::uint32_t v = 0; v < m.nv; ++v) {
            double       uv[2], ps[3], s = 0.0;
            std::uint8_t n = 0;
            if (!Take(p, end, uv[0]) || !Take(p, end, uv[1]) || !Take(p, end, ps[0]) || !Take(p, end, ps[1]) || !Take(p, end, ps[2]) || !Take(p, end, s) || !Take(p, end, n))
                return fail("cut short (points)");
            if (n > kBreastBK) return fail("a point has more than 3 entries");
            if (!std::isfinite(uv[0]) || !std::isfinite(uv[1]) || !std::isfinite(ps[0]) || !std::isfinite(ps[1]) || !std::isfinite(ps[2]) || !(s >= 0.0 && s <= 1.0))
                return fail("a point's UV / position / share is out of range");
            m.uv[2 * v] = uv[0]; m.uv[2 * v + 1] = uv[1];
            for (int k = 0; k < 3; ++k) m.pos[3 * v + k] = ps[k];
            m.S[v] = s; m.nPhi[v] = n;
            for (int q = 0; q < kBreastBK; ++q) {
                std::uint8_t c = 0;
                double       w = 0.0;
                if (!Take(p, end, c) || !Take(p, end, w)) return fail("cut short (phi)");
                if (q < n && (c >= kBreastBBones || !std::isfinite(w) || w < 0.0)) return fail("a phi entry is out of range");
                m.phiCol[static_cast<std::size_t>(kBreastBK) * v + q] = c; m.phiVal[static_cast<std::size_t>(kBreastBK) * v + q] = w;
            }
        }
        m.tris.resize(3ull * m.nt);
        for (std::uint32_t t = 0; t < 3 * m.nt; ++t) {
            std::uint32_t x = 0;
            if (!Take(p, end, x)) return fail("cut short (triangles)");
            if (x >= m.nv) return fail("a triangle names a point that does not exist");
            m.tris[t] = x;
        }
        if (static_cast<std::size_t>(end - p) != 4 || std::memcmp(p, "END1", 4) != 0) return fail("no END1 trailer where it belongs");
        for (std::uint32_t t = 0; t < m.nt; ++t) {
            double mn[2], mx[2];
            for (int ax = 0; ax < 2; ++ax) {
                const double a = m.uv[2 * m.tris[3 * t] + ax], b = m.uv[2 * m.tris[3 * t + 1] + ax], c = m.uv[2 * m.tris[3 * t + 2] + ax];
                mn[ax] = (std::min)((std::min)(a, b), c);
                mx[ax] = (std::max)((std::max)(a, b), c);
            }
            const std::int64_t i0 = BCell(mn[0], m.lo[0], m.hi[0], m.cells), i1 = BCell(mx[0], m.lo[0], m.hi[0], m.cells);
            const std::int64_t j0 = BCell(mn[1], m.lo[1], m.hi[1], m.cells), j1 = BCell(mx[1], m.lo[1], m.hi[1], m.cells);
            if (i1 - i0 > static_cast<std::int64_t>(m.cells) || j1 - j0 > static_cast<std::int64_t>(m.cells)) return fail("a triangle spans more than the whole UV box");
            for (std::int64_t i = i0; i <= i1; ++i)
                for (std::int64_t j = j0; j <= j1; ++j) m.grid[Cell(i, j)].push_back(static_cast<int>(t));
        }
        m.ok = true;
        return true;
    }

    const char* CombineBreastB(const BreastBMap& m, const Target& t, std::uint8_t* a_scratch, std::uint8_t* a_edited, double* a_work, BreastBStats& st) {
        st = BreastBStats{};
        if (!m.ok) return "the breast-B map is not loaded";
        if (!t.vdata || !t.names || !a_scratch || !a_edited || !a_work) return "a buffer is missing";
        if (t.n <= 0 || t.stride < 24 || t.uvOff + 4 > t.stride || t.skinOff + 12 > t.stride || t.uvOff < 12 || t.skinOff < 12) return "the vertex layout is out of range";
        if (t.nb <= 0 || t.nb + kBreastBBones > 255) return "her bones + 58 would pass 255 (a vertex names its bones with one byte)";
        const int nOwn = t.nb, nc = t.nb + kBreastBBones;
        int       sp2 = -1, br[2][3] = { { -1, -1, -1 }, { -1, -1, -1 } };
        for (int j = 0; j < nOwn; ++j) {
            const char* nm = t.names[j];
            if (!nm) return "a skin bone has no name";
            if (std::strncmp(nm, "PPB_Br", 6) == 0) return "she already carries PPB's own breast bones";
            if (sp2 < 0 && std::strcmp(nm, "NPC Spine2 [Spn2]") == 0) sp2 = j;
            for (int c = 0; c < 6; ++c)
                if (br[c / 3][c % 3] < 0 && std::strcmp(nm, kChain[c]) == 0) br[c / 3][c % 3] = j;
        }
        if (sp2 < 0) return "her skin has no 'NPC Spine2 [Spn2]'";
        bool gtDon[kMaxCols]{};
        if (t.gtDonor)
            for (int j = 0; j < nOwn; ++j) gtDon[j] = std::strncmp(t.names[j], "Soft_", 5) == 0;
        double* lossBuf = a_work;
        double* gapBuf  = a_work + t.n;
        int     nLoss = 0, nGap = 0;
        double  lossSum = 0.0;
        for (int v = 0; v < t.n; ++v) {
            a_edited[v] = 0;
            const std::uint8_t* src = t.vdata + static_cast<std::size_t>(v) * t.stride;
            std::uint16_t uvh[2], wh[4];
            std::memcpy(uvh, src + t.uvOff, 4);
            std::memcpy(wh, src + t.skinOff, 8);
            const std::uint8_t* ix = src + t.skinOff + 8;
            double W0[kMaxCols];
            std::memset(W0, 0, sizeof(double) * nc);
            for (int q = 0; q < 4; ++q) {
                if (ix[q] >= nOwn) return "a vertex names a bone past her list";
                if (wh[q]) W0[ix[q]] += HalfToDouble(wh[q]);
            }
            float pf[3];
            std::memcpy(pf, src, 12);
            const double P[3] = { pf[0], pf[1], pf[2] };
            const int    si   = P[0] < 0.0 ? 0 : 1;
            double       old  = 0.0;
            for (int c = 0; c < 3; ++c) if (br[si][c] >= 0) old += W0[br[si][c]];
            for (int c = 0; c < 3; ++c) if (br[1 - si][c] >= 0) old += W0[br[1 - si][c]];
            if (t.gtDonor)
                for (int j = 0; j < nOwn; ++j) if (gtDon[j]) old += W0[j];
            const double quv[2] = { HalfToDouble(uvh[0]), HalfToDouble(uvh[1]) };
            double       ph[kBreastBBones], Sv = 0.0, gap = 0.0, cdist = 1e300;
            if (!FindBreastB(m, quv, P, ph, Sv, gap, &cdist)) {
                if (old > 0.0) ++st.outside;
                continue;
            }
            if (Sv <= 0.0 && old <= 0.0) continue;
            int side = si;
            if (std::fabs(P[0]) < m.midX) {
                double sL = 0.0, sR = 0.0;
                for (int k = 0; k < kBreastBBones; ++k) {
                    if (m.bones[k].side == 0) sL += ph[k];
                    else sR += ph[k];
                }
                if (sL > sR) side = 0;
                else if (sR > sL) side = 1;
                if (side != si) ++st.midline;
            }
            int cols[kBreastBBones], nCols = 0;
            for (int k = 0; k < kBreastBBones; ++k)
                if (m.bones[k].side == side && ph[k] > m.phiMin) cols[nCols++] = k;

            if (!nCols && old > 0.0 && t.sideByUv) {
                for (int k = 0; k < kBreastBBones; ++k)
                    if (m.bones[k].side == 1 - side && ph[k] > m.phiMin) cols[nCols++] = k;
                if (nCols) {
                    side = 1 - side;
                    ++st.crossed;
                    st.crossMax = (std::max)(st.crossMax, std::fabs(P[0]));
                }
            }
            double X[kMaxCols];
            if (!nCols) {
                if (!(old > 0.0)) continue;
                ++st.noPhi;
                std::memcpy(X, W0, sizeof(double) * nc);
                X[sp2] += old;
                for (int s = 0; s < 2; ++s)
                    for (int c = 0; c < 3; ++c) if (br[s][c] >= 0) X[br[s][c]] = 0.0;
                if (t.gtDonor)
                    for (int j = 0; j < nOwn; ++j) if (gtDon[j]) X[j] = 0.0;
            } else {
                ++st.looked;
                if (cdist <= kCornerUv) ++st.corner;
                gapBuf[nGap++] = gap;
                const double Tv = (std::min)((std::max)(Sv, old), old + W0[sp2]);
                double       own[kMaxCols];
                std::memcpy(own, W0, sizeof(double) * nOwn);
                for (int s = 0; s < 2; ++s)
                    for (int c = 0; c < 3; ++c) if (br[s][c] >= 0) own[br[s][c]] = 0.0;
                if (t.gtDonor)
                    for (int j = 0; j < nOwn; ++j) if (gtDon[j]) own[j] = 0.0;
                own[sp2] = (std::max)(0.0, own[sp2] - (Tv - old));
                int  idx[kMaxCols], nIdx = 0;
                auto sortOwn = [&]() {
                    nIdx = 0;
                    for (int i = 0; i < nOwn; ++i) if (own[i] > 0.0) idx[nIdx++] = i;
                    std::stable_sort(idx, idx + nIdx, [&](int a, int b) { return own[a] > own[b]; });
                };
                sortOwn();
                if (nIdx + nCols > 4) ++st.want5;
                int slots = 4 - nIdx;
                if (slots < 1 && nIdx > 1) {
                    const int big  = idx[0];
                    const int need = (std::min)(m.minSlots, nCols);
                    for (int q = nIdx - 1; q >= 0; --q) {
                        const int i = idx[q];
                        if (slots >= need) break;
                        if (i != big && i != sp2 && own[i] < m.mergeEps) { own[big] += own[i]; own[i] = 0.0; ++slots; ++st.merged; }
                    }
                    sortOwn();
                    slots = 4 - nIdx;
                }
                if (slots < 1) {
                    const int i = idx[nIdx - 1];
                    own[idx[0]] += own[i];
                    own[i] = 0.0;
                    slots  = 1;
                    ++st.dropped;
                }
                int order[kBreastBBones];
                for (int k = 0; k < nCols; ++k) order[k] = cols[k];
                std::stable_sort(order, order + nCols, [&](int a, int b) { return ph[a] > ph[b]; });
                const int nKeep = (std::min)(slots, nCols);
                double    keptS = 0.0, allS = 0.0;
                for (int k = 0; k < nKeep; ++k) keptS += ph[order[k]];
                for (int k = 0; k < nCols; ++k) allS += ph[cols[k]];
                const double lostV = (1.0 - keptS / allS) * Tv;
                lossBuf[nLoss++] = lostV;
                lossSum += lostV;
                std::memcpy(X, own, sizeof(double) * nOwn);
                for (int j = nOwn; j < nc; ++j) X[j] = 0.0;
                for (int k = 0; k < nKeep; ++k) X[nOwn + order[k]] = Tv * ph[order[k]] / keptS;
                double tot = 0.0;
                for (int j = 0; j < nc; ++j) tot += X[j];
                if (tot > 0.0)
                    for (int j = 0; j < nc; ++j) X[j] = X[j] / tot;
            }
            std::uint8_t rec[12];
            double       hs = 0.0;
            BRecord(X, nc, rec, hs);
            std::uint8_t* dst = a_scratch + static_cast<std::size_t>(v) * t.stride + t.skinOff;
            if (std::memcmp(dst, rec, 12) != 0) BestRec(rec, hs, nullptr, 0);
            if (std::memcmp(dst, rec, 12) != 0) {
                std::memcpy(dst, rec, 12);
                a_edited[v] = 1;
                ++st.edited;
                st.halfSumErrMax = (std::max)(st.halfSumErrMax, std::fabs(hs - 1.0));
            }
        }
        st.lossMean = nLoss ? lossSum / nLoss : 0.0;
        st.lossP95  = Pct(lossBuf, nLoss, 0.95);
        st.gapMed   = Pct(gapBuf, nGap, 0.5);
        st.gapP95   = Pct(gapBuf, nGap, 0.95);
        double shareSum = 0.0;
        for (int v = 0; v < t.n; ++v) {
            if (!a_edited[v]) continue;
            const std::uint8_t* rec = a_scratch + static_cast<std::size_t>(v) * t.stride + t.skinOff;
            float pf[3];
            std::memcpy(pf, t.vdata + static_cast<std::size_t>(v) * t.stride, 12);
            double ppbW[kBreastBBones]{}, share = 0.0;
            bool   chainLeft = false;
            for (int q = 0; q < 4; ++q) {
                std::uint16_t h;
                std::memcpy(&h, rec + 2 * q, 2);
                if (!h) continue;
                const int id = rec[8 + q];
                if (id >= nOwn && id < nc) ppbW[id - nOwn] += HalfToDouble(h);
                for (int c = 0; c < 6; ++c) if (br[c / 3][c % 3] == id) chainLeft = true;
            }
            if (chainLeft) ++st.breastLeft;
            int nP = 0;
            for (int k = 0; k < kBreastBBones; ++k) {
                if (!(ppbW[k] > 0.0)) continue;
                share += ppbW[k];
                ++nP;
                if ((pf[0] < 0.f ? 0 : 1) != m.bones[k].side && !(std::fabs(pf[0]) < m.midX)) ++st.otherSide;
                if (ppbW[k] > 0.004) { ++st.perBone[k]; ++st.perRing[m.bones[k].ring]; }
            }
            if (!nP) continue;
            ++st.ppbPts;
            ++st.per[nP < 4 ? nP : 4];
            ++st.ptsSide[pf[0] < 0.f ? 0 : 1];
            shareSum += share;
            st.shareMax = (std::max)(st.shareMax, share);
            if (share >= 0.5) ++st.shareGe05;
        }
        st.shareMean = st.ppbPts ? shareSum / st.ppbPts : 0.0;
        return nullptr;
    }

    void BreastBBoneRecord(const BreastBMap& m, int a_k, const Target& t, const std::uint8_t* a_scratch, const std::uint8_t* a_edited, std::uint8_t a_out[0x70]) {
        std::memset(a_out, 0, 0x70);
        const BreastBBone& b = m.bones[a_k];
        std::memcpy(a_out, b.xf, 52);
        double R[9], tt[3];
        for (int i = 0; i < 9; ++i) R[i] = b.xf[i];
        for (int i = 0; i < 3; ++i) tt[i] = b.xf[9 + i];
        const double s = b.xf[12];
        const int    g = t.nb + a_k;
        double mn[3]{}, mx[3]{};
        int    cnt = 0;
        auto qOf = [&](int v, double q[3]) {
            float pf[3];
            std::memcpy(pf, a_scratch + static_cast<std::size_t>(v) * t.stride, 12);
            const double P[3] = { pf[0], pf[1], pf[2] };
            for (int i = 0; i < 3; ++i) q[i] = s * (P[0] * R[3 * i] + P[1] * R[3 * i + 1] + P[2] * R[3 * i + 2]) + tt[i];
        };
        auto carries = [&](int v) {
            const std::uint8_t* sk = a_scratch + static_cast<std::size_t>(v) * t.stride + t.skinOff;
            for (int q = 0; q < 4; ++q) {
                std::uint16_t h;
                std::memcpy(&h, sk + 2 * q, 2);
                if (sk[8 + q] == g && HalfToDouble(h) > 0.0) return true;
            }
            return false;
        };
        for (int v = 0; v < t.n; ++v) {
            if (!a_edited[v] || !carries(v)) continue;
            double q[3];
            qOf(v, q);
            for (int i = 0; i < 3; ++i) {
                if (!cnt || q[i] < mn[i]) mn[i] = q[i];
                if (!cnt || q[i] > mx[i]) mx[i] = q[i];
            }
            ++cnt;
        }
        double c[3]{}, rad = 0.0;
        if (cnt) {
            for (int i = 0; i < 3; ++i) c[i] = (mn[i] + mx[i]) / 2.0;
            for (int v = 0; v < t.n; ++v) {
                if (!a_edited[v] || !carries(v)) continue;
                double q[3];
                qOf(v, q);
                const double d0 = q[0] - c[0], d1 = q[1] - c[1], d2 = q[2] - c[2];
                rad = (std::max)(rad, std::sqrt((-0.0 + d0 * d0 + d1 * d1) + d2 * d2));
            }
        }
        const float bound[4] = { static_cast<float>(c[0]), static_cast<float>(c[1]), static_cast<float>(c[2]), static_cast<float>(rad) };
        std::memcpy(a_out + 0x34, bound, 16);
        const float extra[7] = { bound[0], bound[1], bound[2], bound[3], bound[3], bound[3], 0.f };
        std::memcpy(a_out + 0x44, extra, 28);
    }

    const char* FamilyVerdict(const BreastBStats& a_st) {
        if (a_st.looked <= 0) return "the CBBE-family test: no point of hers was looked up in PPB's map";
        if (!(static_cast<double>(a_st.corner) >= kFamilyMin * static_cast<double>(a_st.looked)))
            return "the CBBE-family test: too few of her UVs are a corner of PPB's map (below 0.75) - not the 3BA / CBBE / GT UV layout";
        if (a_st.outside != 0) return "the CBBE-family test: points with breast weight lie OUTSIDE PPB's map";
        if (a_st.noPhi != 0) return "the CBBE-family test: points with breast weight have NO PPB bone there (they would turn rigid)";
        return nullptr;
    }

    namespace {
        bool SoftName(const char* a_n) { return a_n && std::strncmp(a_n, "Soft_", 5) == 0; }
        double HalfAt(const std::uint8_t* a_rec, int a_q) {
            std::uint16_t h;
            std::memcpy(&h, a_rec + 2 * a_q, 2);
            return HalfToDouble(h);
        }
    }

    void MakeSlotPlan(const Target& a_t, int a_nPpb, SlotPlan& p) {
        p = SlotPlan{};
        p.nb   = a_t.nb;
        p.nPpb = a_nPpb < 0 ? 0 : (a_nPpb > kPpbMax ? kPpbMax : a_nPpb);
        bool weighted[kMaxCols]{};
        for (int v = 0; v < a_t.n; ++v) {
            const std::uint8_t* rec = a_t.vdata + static_cast<std::size_t>(v) * a_t.stride + a_t.skinOff;
            bool soft = false;
            for (int q = 0; q < 4; ++q) {
                if (!(HalfAt(rec, q) > 0.0)) continue;
                weighted[rec[8 + q]] = true;
                if (rec[8 + q] < a_t.nb && SoftName(a_t.names[rec[8 + q]])) soft = true;
            }
            p.softLeftPts += soft ? 1 : 0;
        }
        int nFree = 0;
        for (int j = 0; j < a_t.nb && j < kMaxCols; ++j) {
            if (!SoftName(a_t.names[j])) continue;
            ++p.softNamed;
            if (weighted[j]) { ++p.softLeftBones; continue; }
            if (nFree < p.nPpb) p.slot[nFree] = static_cast<std::int16_t>(j);
            ++nFree;
        }
        p.reused   = nFree < p.nPpb ? nFree : p.nPpb;
        p.appended = p.nPpb - p.reused;
        for (int k = p.reused; k < p.nPpb; ++k) p.slot[k] = static_cast<std::int16_t>(a_t.nb + (k - p.reused));
        p.total = a_t.nb + p.appended;
    }

    const char* SlotsClean(const SlotPlan& a_p, const Target& a_t) {
        bool reusedSlot[kMaxCols]{};
        for (int k = 0; k < a_p.nPpb; ++k)
            if (a_p.slot[k] >= 0 && a_p.slot[k] < a_p.nb) reusedSlot[a_p.slot[k]] = true;
        for (int v = 0; v < a_t.n; ++v) {
            const std::uint8_t* rec = a_t.vdata + static_cast<std::size_t>(v) * a_t.stride + a_t.skinOff;
            for (int q = 0; q < 4; ++q)
                if (reusedSlot[rec[8 + q]] && HalfAt(rec, q) > 0.0) return "a point still names a re-used slot (a Soft_* bone) with weight - nothing swapped";
        }
        for (int k = 0; k < a_p.nPpb; ++k)
            for (int m = k + 1; m < a_p.nPpb; ++m)
                if (a_p.slot[k] == a_p.slot[m]) return "two PPB bones share one slot";
        return nullptr;
    }

    int RemapBlock(const SlotPlan& a_p, const Target& a_t, std::uint8_t* a_block) {
        int changed = 0;
        for (int v = 0; v < a_t.n; ++v) {
            std::uint8_t* rec = a_block + static_cast<std::size_t>(v) * a_t.stride + a_t.skinOff;
            bool          any = false;
            for (int q = 0; q < 4; ++q) {
                const int b = rec[8 + q];
                if (b < a_p.nb || b >= a_p.nb + a_p.nPpb) continue;
                const int s = a_p.slot[b - a_p.nb];
                if (s != b) { rec[8 + q] = static_cast<std::uint8_t>(s); any = true; }
            }
            changed += any ? 1 : 0;
        }
        return changed;
    }

    std::uint64_t TriangleSum(const std::uint16_t* a_tri, int a_nTri) {
        std::uint64_t s = 0;
        for (int t = 0; a_tri && t < a_nTri; ++t) {
            std::uint64_t a = a_tri[3ull * t], b = a_tri[3ull * t + 1], c = a_tri[3ull * t + 2];
            if (a > b) std::swap(a, b);
            if (b > c) std::swap(b, c);
            if (a > b) std::swap(a, b);
            std::uint64_t x = (a | (b << 16) | (c << 32)) + 0x9E3779B97F4A7C15ull;
            x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ull;
            x = (x ^ (x >> 27)) * 0x94D049BB133111EBull;
            s += x ^ (x >> 31);
        }
        return s;
    }

    const char* GroupCheck(const Target& a_t, const GroupIn& g, int a_groups, std::uint8_t* a_cover, bool a_repeats, int* a_repeated) {
        if (!g.bones || g.numBones <= 0) return "a group has no bone list";
        if (g.bpv != 4) return "a group does not keep 4 bones per point";
        if (!g.weights || !g.palette) return "a group has no weights or no palette";
        if (g.vertices <= 0 || g.vertices > a_t.n) return "a group's point count is out of range";
        if (!g.vmap && (a_groups != 1 || g.vertices != a_t.n)) return "a group has no vertex map (several groups need one)";
        bool listed[kMaxCols]{};
        for (int k = 0; k < g.numBones; ++k) {
            if (g.bones[k] >= a_t.nb) return "a group's list names a bone past her skin's";
            if (listed[g.bones[k]]) {
                if (!a_repeats) return "a group's list names a bone twice";
                if (a_repeated) ++*a_repeated;
                continue;
            }
            listed[g.bones[k]] = true;
        }
        for (int i = 0; i < g.vertices; ++i) {
            const int v = g.vmap ? g.vmap[i] : i;
            if (v < 0 || v >= a_t.n) return "a group's vertex map names a point past her points";
            if (a_cover[v] < 255) ++a_cover[v];
            const std::uint8_t* rec = a_t.vdata + static_cast<std::size_t>(v) * a_t.stride + a_t.skinOff;
            for (int q = 0; q < 4; ++q)
                if (HalfAt(rec, q) > 0.0 && (rec[8 + q] >= a_t.nb || !listed[rec[8 + q]])) return "a group's point names a bone its list does not hold";
        }
        return nullptr;
    }
    const char* GroupCover(const std::uint8_t* a_cover, int a_n, int* a_shared) {
        int shared = 0;
        for (int v = 0; v < a_n; ++v) {
            if (!a_cover[v]) return "a point lies in no group";
            shared += a_cover[v] > 1 ? 1 : 0;
        }
        if (a_shared) *a_shared = shared;
        return nullptr;
    }
    int GroupList(const GroupIn& g, const SlotPlan& a_p, std::uint16_t* a_out) {
        int n = 0;
        for (int k = 0; k < g.numBones && n < kMaxCols; ++k) a_out[n++] = g.bones[k];
        for (int k = 0; k < a_p.nPpb && n < kMaxCols; ++k) {
            bool have = false;
            for (int i = 0; i < n && !have; ++i) have = a_out[i] == static_cast<std::uint16_t>(a_p.slot[k]);
            if (!have) a_out[n++] = static_cast<std::uint16_t>(a_p.slot[k]);
        }
        return n;
    }
    const char* GroupRowsCheck(const Target& a_t, const std::uint8_t* a_edited, const GroupIn& g, const std::uint16_t* a_list, int a_n) {
        bool listed[kMaxCols]{};
        for (int i = 0; i < a_n; ++i)
            if (a_list[i] < kMaxCols) listed[a_list[i]] = true;
        for (int i = 0; i < g.vertices; ++i) {
            const int v = g.vmap ? g.vmap[i] : i;
            if (!a_edited[v]) continue;
            const std::uint8_t* rec = a_t.vdata + static_cast<std::size_t>(v) * a_t.stride + a_t.skinOff;
            for (int q = 0; q < 4; ++q)
                if (HalfAt(rec, q) > 0.0 && !listed[rec[8 + q]]) return "an edited point names a bone its group's new list does not hold";
        }
        return nullptr;
    }
    void GroupRows(const Target& a_t, const std::uint8_t* a_edited, const GroupIn& g, const std::uint16_t* a_list, int a_n, float* a_weights,
                   std::uint8_t* a_palette, WeightNorm* a_wn) {
        int local[kMaxCols];
        for (int& x : local) x = 0;
        for (int i = a_n - 1; i >= 0; --i)
            if (a_list[i] < kMaxCols) local[a_list[i]] = i;
        for (int i = 0; i < g.vertices; ++i) {
            const int v = g.vmap ? g.vmap[i] : i;
            if (!a_edited[v]) continue;
            const std::uint8_t* rec = a_t.vdata + static_cast<std::size_t>(v) * a_t.stride + a_t.skinOff;
            double              w[4];
            for (int q = 0; q < 4; ++q) {
                w[q]                    = HalfAt(rec, q);
                a_palette[4ull * i + q] = w[q] > 0.0 ? static_cast<std::uint8_t>(local[rec[8 + q]]) : 0;
            }
            NormRow4(w, a_weights + 4ull * i, a_wn);
        }
    }

    void GtDonors(const Target& a_old, const std::uint8_t* a_new, const std::uint8_t* a_edited, int a_nBr, double* a_work, int a_donor[kBreastBBones]) {
        const int nb  = a_old.nb;
        const int nBr = a_nBr < 0 ? 0 : (a_nBr > kBreastBBones ? kBreastBBones : a_nBr);
        for (int k = 0; k < kBreastBBones; ++k) a_donor[k] = -1;
        if (!a_work) return;
        bool soft[kMaxCols]{};
        for (int j = 0; j < nb && j < kMaxCols; ++j) soft[j] = SoftName(a_old.names[j]);
        for (std::size_t i = 0; i < static_cast<std::size_t>(kBreastBBones) * kMaxCols; ++i) a_work[i] = 0.0;
        for (int v = 0; v < a_old.n; ++v) {
            if (!a_edited[v]) continue;
            const std::uint8_t* ro = a_old.vdata + static_cast<std::size_t>(v) * a_old.stride + a_old.skinOff;
            const std::uint8_t* rn = a_new + static_cast<std::size_t>(v) * a_old.stride + a_old.skinOff;
            for (int q = 0; q < 4; ++q) {
                const int    k  = rn[8 + q] - nb;
                const double wk = HalfAt(rn, q);
                if (k < 0 || k >= nBr || !(wk > 0.0)) continue;
                for (int r = 0; r < 4; ++r) {
                    const int    j  = ro[8 + r];
                    const double wj = HalfAt(ro, r);
                    if (j >= nb || !soft[j] || !(wj > 0.0)) continue;
                    a_work[static_cast<std::size_t>(k) * kMaxCols + j] += wk * wj;
                }
            }
        }
        for (int k = 0; k < nBr; ++k) {
            double best = 0.0;
            for (int j = 0; j < nb && j < kMaxCols; ++j) {
                const double x = a_work[static_cast<std::size_t>(k) * kMaxCols + j];
                if (x > best) { best = x; a_donor[k] = j; }
            }
        }
    }

    const float kButtBind3ba[2][13] = {
        { 1.f, -4.37113883e-08f, -1.91068568e-15f, 4.37113883e-08f, 1.f, 4.37113883e-08f, 0.f, -4.37113847e-08f, 0.99999994f, 4.00000191f, 10.0000105f, -73.9113007f,
          0.99999994f },
        { 1.f, -4.37113883e-08f, -1.91068568e-15f, 4.37113883e-08f, 1.f, 4.37113883e-08f, 0.f, -4.37113847e-08f, 0.99999994f, -3.99999762f, 10.0000105f, -73.9113007f,
          0.99999994f } };
    const float kButtShare3ba[kButtBones] = {
        0.288992345f, 0.269632459f, 0.217159078f, 0.175719053f, 0.259351283f, 0.270031631f, 0.240071014f, 0.203253552f, 0.204582319f, 0.220796302f,
        0.239880323f, 0.235767096f, 0.189713538f, 0.1310056f,   0.190367088f, 0.198460937f, 0.138910174f, 0.0543281175f, 0.0953381136f,
        0.289537787f, 0.270834118f, 0.215436041f, 0.176241204f, 0.258990556f, 0.26961422f,  0.239556879f, 0.202066153f, 0.20179674f,  0.219708338f,
        0.239520952f, 0.235548347f, 0.191111401f, 0.131552622f, 0.189890414f, 0.197069302f, 0.136104226f, 0.0537459813f, 0.0948282033f };

    const float kButtShare3baV5[kButtBones] = {
        0.0605835132f, 0.192916647f, 0.272645354f, 0.290712446f, 0.301092446f, 0.0542690121f, 0.200333402f, 0.25143978f, 0.262547374f, 0.307045996f,
        0.0985708833f, 0.137705609f, 0.22012341f, 0.242160529f, 0.268885642f, 0.0715541318f, 0.217515692f, 0.211488515f, 0.100955129f, 0.055530671f,
        0.192031845f, 0.273814231f, 0.290646881f, 0.300824583f, 0.0561863631f, 0.199260101f, 0.251039475f, 0.262215495f, 0.305924892f, 0.096749492f,
        0.135033593f, 0.219055876f, 0.241782516f, 0.26868543f, 0.0700917915f, 0.216772363f, 0.211682484f, 0.100735269f };

    std::string NormPath(const char* a_model) {
        std::string s = a_model ? a_model : "";
        for (auto& c : s) {
            if (c == '\\') c = '/';
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        }
        while (!s.empty() && (s.front() == ' ' || s.front() == '/')) s.erase(s.begin());
        if (s.compare(0, 5, "data/") == 0) s.erase(0, 5);
        if (s.compare(0, 7, "meshes/") == 0) s.erase(0, 7);
        return s;
    }
    std::string PairOf(const std::string& a_p) {
        if (a_p.size() <= 6) return std::string();
        const std::string t = a_p.substr(a_p.size() - 6);
        if (t != "_0.nif" && t != "_1.nif") return std::string();
        std::string o = a_p;
        o[o.size() - 5] = o[o.size() - 5] == '0' ? '1' : '0';
        return o;
    }
    bool TailMatch(const std::string& a_p, const std::string& a_tail) {
        if (a_tail.empty() || a_tail.size() > a_p.size()) return false;
        const std::size_t at = a_p.size() - a_tail.size();
        if (a_p.compare(at, a_tail.size(), a_tail) != 0) return false;
        return at == 0 || a_p[at - 1] == '/';
    }

    void BuildSkinSet(const std::vector<SetRace>& a_races, const std::vector<SetNpc>& a_npcs, const std::vector<std::string>& a_skip, SkinSet& a_out) {
        a_out = SkinSet{};
        std::unordered_map<std::string, SetPath>     in;
        std::unordered_map<std::string, std::string> refused;
        auto both = [](const std::string& p, auto&& f) {
            f(p);
            const std::string o = PairOf(p);
            if (!o.empty()) f(o);
        };
        auto adultPpb = [&](int r) { return r >= 0 && r < static_cast<int>(a_races.size()) && a_races[r].ppb && !a_races[r].child && !a_races[r].kid; };
        auto childish = [&](int r) { return r >= 0 && r < static_cast<int>(a_races.size()) && (a_races[r].child || a_races[r].kid); };

        std::unordered_map<std::string, std::vector<std::string>> kids;
        auto addKid = [&](const std::string& x, const std::string& who) {
            auto& v = kids[x];
            if (std::find(v.begin(), v.end(), who) == v.end()) v.push_back(who);
        };
        for (const auto& rc : a_races) {
            const bool ch = rc.child || rc.kid;
            for (const auto& p : rc.paths)
                both(p, [&](const std::string& x) {
                    if (ch) {
                        addKid(x, std::string(rc.child ? "the child race " : "the kid-skeleton race ") + rc.edid);
                    } else if (rc.ppb) {
                        auto& e = in[x];
                        e.path = x;
                        e.races.push_back(rc.edid);
                    }
                });
        }
        std::unordered_map<std::string, bool> namedWear;
        for (const auto& np : a_npcs) {
            if (childish(np.race))
                for (const auto& p : np.own)
                    both(p, [&](const std::string& x) {
                        addKid(x, std::string("an NPC of the ") + (a_races[np.race].child ? "child" : "kid-skeleton") + " race " + a_races[np.race].edid);
                    });
            else if (np.young && np.race >= 0 && np.race < static_cast<int>(a_races.size()) && (np.female || !np.own.empty()))
                for (const auto& p : np.own.empty() ? a_races[np.race].paths : np.own)
                    both(p, [&](const std::string& x) {
                        addKid(x, "a person the child guard names, on the race " + a_races[np.race].edid);
                        namedWear[x] = true;
                    });
            if (!np.female || np.young || !adultPpb(np.race)) continue;
            const auto& paths = np.own.empty() ? a_races[np.race].paths : np.own;
            for (const auto& p : paths)
                both(p, [&](const std::string& x) {
                    auto& e = in[x];
                    e.path = x;
                    ++e.npcs;
                });
        }

        for (auto it = in.begin(); it != in.end();) it = (it->second.npcs == 0 && namedWear.count(it->first)) ? in.erase(it) : std::next(it);
        for (const auto& rc : a_races) {
            if (rc.ppb || rc.child || rc.kid) continue;
            for (const auto& p : rc.paths)
                both(p, [&](const std::string& x) {
                    const auto it = in.find(x);
                    if (it != in.end() && std::find(it->second.nonPpb.begin(), it->second.nonPpb.end(), rc.edid) == it->second.nonPpb.end())
                        it->second.nonPpb.push_back(rc.edid);
                });
        }

        for (const auto& kv : kids) {
            const auto it = in.find(kv.first);
            if (it != in.end()) {
                it->second.child = kv.second;
                continue;
            }
            std::string w;
            for (std::size_t i = 0; i < kv.second.size() && i < 3; ++i) w += (i ? ", " : "") + kv.second[i];
            if (kv.second.size() > 3) w += " (+" + std::to_string(kv.second.size() - 3) + " more)";
            if (!refused.count(kv.first)) refused[kv.first] = "worn only by children (" + w + ") - no adult woman on a PPB skeleton wears it: never written";
            a_out.childOnly.push_back(kv.first);
        }
        for (const auto& kv : in)
            for (const auto& t : a_skip)
                if ((TailMatch(kv.first, t) || TailMatch(PairOf(kv.first), t)) && !refused.count(kv.first))
                    refused[kv.first] = "in PPB.ini [OwnSkin] sSkipFiles (his opt-out)";
        for (auto& kv : in) {
            if (refused.count(kv.first)) continue;
            a_out.in.push_back(std::move(kv.second));
        }
        for (auto& kv : refused) a_out.refused.emplace_back(kv.first, kv.second);
        std::sort(a_out.in.begin(), a_out.in.end(), [](const SetPath& a, const SetPath& b) { return a.path < b.path; });
        std::sort(a_out.refused.begin(), a_out.refused.end());
        std::sort(a_out.childOnly.begin(), a_out.childOnly.end());
    }

    void ClassicName(int a_i, char a_ppb[32], char a_soft[32], int& a_side, int& a_ring) {
        a_side      = a_i / 25;
        const int r = a_i % 25;
        const char S = a_side ? 'R' : 'L';
        if (r == 24) {
            a_ring = 3;
            std::snprintf(a_ppb, 32, "PPB_Br%c_N", S);
            std::snprintf(a_soft, 32, "Soft_%cN00", S);
            return;
        }
        a_ring      = r / 8;
        const int k = r % 8 + 1;
        std::snprintf(a_ppb, 32, "PPB_Br%c_%c%d", S, "ABC"[a_ring], k);
        std::snprintf(a_soft, 32, "Soft_%c%d0%d", S, k, a_ring + 1);
    }

}
