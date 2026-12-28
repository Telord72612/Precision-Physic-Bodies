// WcCoreFit.h - the fitting maths of the World Colliders
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <memory>
#include <string>
#include <vector>

#include "WcCoreRef.inc"

namespace WcCoreFit {
    namespace R = WcCoreRef;

    constexpr int   kBodies     = 5;
    constexpr int   kMaxChild   = 48;

    constexpr int   kMaxFit     = 32;

    constexpr float kMinCapLenU = 0.1f;

    constexpr float kMatchMaxU  = 6.f;

    constexpr float kKaMinS     = 0.3f;
    constexpr float kProbeU     = 1.f;
    constexpr int   kCheekR = 16, kCheekL = 17, kBreastR = 11, kBreastL = 12;
    inline const char* const kBodyLabel[kBodies] = { "head", "spine2", "spine1", "spine0", "pelvis" };

    template <class T, int N>
    class HeapArr {
    public:
        HeapArr() : p_(new T[N]()) {}
        HeapArr(const HeapArr& a_o) : p_(new T[N]()) { CopyFrom(a_o); }
        HeapArr(HeapArr&& a_o) noexcept : p_(new T[N]()) { CopyFrom(a_o); }
        HeapArr& operator=(const HeapArr& a_o) {
            if (this != &a_o) CopyFrom(a_o);
            return *this;
        }
        HeapArr& operator=(HeapArr&& a_o) noexcept {
            if (this != &a_o) CopyFrom(a_o);
            return *this;
        }
        template <class I>
        T& operator[](I a_i) { return p_.get()[a_i]; }
        template <class I>
        const T& operator[](I a_i) const { return p_.get()[a_i]; }
        T*       begin() { return p_.get(); }
        T*       end() { return p_.get() + N; }
        const T* begin() const { return p_.get(); }
        const T* end() const { return p_.get() + N; }

    private:
        void CopyFrom(const HeapArr& a_o) {
            for (int i = 0; i < N; ++i) p_.get()[i] = a_o.p_.get()[i];
        }
        std::unique_ptr<T[]> p_;
    };
    template <class T, int N0, int N1>
    class HeapGrid {
    public:
        using Row = T[N1];
        HeapGrid() : p_(new Row[N0]()) {}
        HeapGrid(const HeapGrid& a_o) : p_(new Row[N0]()) { CopyFrom(a_o); }
        HeapGrid(HeapGrid&& a_o) noexcept : p_(new Row[N0]()) { CopyFrom(a_o); }
        HeapGrid& operator=(const HeapGrid& a_o) {
            if (this != &a_o) CopyFrom(a_o);
            return *this;
        }
        HeapGrid& operator=(HeapGrid&& a_o) noexcept {
            if (this != &a_o) CopyFrom(a_o);
            return *this;
        }
        template <class I>
        Row& operator[](I a_k) { return p_.get()[a_k]; }
        template <class I>
        const Row& operator[](I a_k) const { return p_.get()[a_k]; }
        Row*       begin() { return p_.get(); }
        Row*       end() { return p_.get() + N0; }
        const Row* begin() const { return p_.get(); }
        const Row* end() const { return p_.get() + N0; }

    private:
        void CopyFrom(const HeapGrid& a_o) {
            for (int k = 0; k < N0; ++k)
                for (int i = 0; i < N1; ++i) p_.get()[k][i] = a_o.p_.get()[k][i];
        }
        std::unique_ptr<Row[]> p_;
    };

    inline bool IsBreastChildIndex(int a_child) { return a_child == 11 || a_child == 12 || (a_child >= 19 && a_child <= 24); }

    inline float Dot(const float a[3], const float b[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
    inline float Len(const float a[3]) { return std::sqrt(Dot(a, a)); }
    inline void  Cross(const float a[3], const float b[3], float o[3]) {
        o[0] = a[1] * b[2] - a[2] * b[1];
        o[1] = a[2] * b[0] - a[0] * b[2];
        o[2] = a[0] * b[1] - a[1] * b[0];
    }
    inline float Dist3(const float a[3], const float b[3]) {
        const float d[3] = { a[0] - b[0], a[1] - b[1], a[2] - b[2] };
        return Len(d);
    }

    inline float SegDist2(const float p[3], const float a[3], const float b[3]) {
        const float d[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] };
        const float L2   = Dot(d, d);
        float       t    = 0.f;
        if (L2 > 1e-12f) {
            const float ap[3] = { p[0] - a[0], p[1] - a[1], p[2] - a[2] };
            t = Dot(ap, d) / L2;
            t = t < 0.f ? 0.f : (t > 1.f ? 1.f : t);
        }
        const float q[3] = { p[0] - (a[0] + t * d[0]), p[1] - (a[1] + t * d[1]), p[2] - (a[2] + t * d[2]) };
        return Dot(q, q);
    }

    struct HerList {
        int   n{ 0 };
        float a[kMaxChild][3]{}, b[kMaxChild][3]{}, r[kMaxChild]{};
        bool  ok[kMaxChild]{};
        bool  seed[kMaxChild]{};

        const void* listPtr{ nullptr };
        const void* child15{ nullptr };
    };
    inline bool IsSeedShape(const float a[3], const float b[3], float r) {
        const float dz = b[2] - a[2];
        return dz >= 1.2f && dz <= 3.2f && std::abs(b[0] - a[0]) < 0.1f * dz && std::abs(b[1] - a[1]) < 0.1f * dz && r <= 0.32f * dz;
    }

    inline bool SetChild(HerList& h, int c, const float a[3], const float b[3], float r) {
        bool ok = std::isfinite(r) && r > 0.f && r < 40.f;
        for (int i = 0; i < 3; ++i) {
            h.a[c][i] = a[i];
            h.b[c][i] = b[i];
            ok = ok && std::isfinite(a[i]) && std::isfinite(b[i]);
        }
        if (!ok || Len(h.a[c]) > 60.f || Len(h.b[c]) > 60.f) return false;
        h.r[c]    = r;
        h.ok[c]   = true;
        h.seed[c] = IsSeedShape(h.a[c], h.b[c], r);
        return true;
    }

    struct Fitted {
        float         a[3]{}, b[3]{};
        float         r{ 0.f };
        const char*   kind{ "" };
        int           copyOf{ -1 };
        std::uint64_t members{ 0 };
        float         ka{ 1.f }, kr{ 1.f };
        bool          placed{ false };

    };
    struct CapStat {
        double sinkW{ 0 }, sinkSum{ 0 }, floatW{ 0 }, floatSum{ 0 };
        float  sinkMax{ 0.f }, floatMax{ 0.f };
        int    nSink{ 0 }, nFloat{ 0 };
        float SinkMean() const { return sinkW > 0 ? static_cast<float>(sinkSum / sinkW) : 0.f; }
        float FloatMean() const { return floatW > 0 ? static_cast<float>(floatSum / floatW) : 0.f; }
    };
    struct BodyFit {
        std::vector<Fitted> caps;
        const char*   family{ "?" };
        float         resid{ 0.f };
        bool          generic{ false };
        int           herN{ 0 };
        int           breastOut{ 0 };
        std::uint64_t skin{ 0 };
        HerList       her;
        HeapArr<CapStat, kMaxFit> stat;
        CapStat       whole;
        bool          measured{ false };
        std::string   skipped;

        std::uint64_t addOn{ 0 };
        float         residWith{ 0.f };
        int           addOnNpcCap{ -1 };

    };

    struct Moments { float g[3]{}, s{ 0.f }, e{ 0.f }; int n{ 0 }; };
    template <class Get>
    Moments MomentsOf(std::uint64_t a_mask, int a_n, const float a_u[3], Get&& a_get) {
        Moments m;
        float   pts[kMaxChild * 3][3];
        float   rad[kMaxChild * 3];
        int     np = 0;
        for (int i = 0; i < a_n && i < kMaxChild; ++i) {
            if (!((a_mask >> i) & 1u)) continue;
            const float *A = nullptr, *B = nullptr;
            float r = 0.f;
            if (!a_get(i, A, B, r)) continue;
            for (float t : { 0.f, 0.5f, 1.f }) {
                for (int c = 0; c < 3; ++c) pts[np][c] = A[c] + (B[c] - A[c]) * t;
                rad[np++] = r;
            }
        }
        if (!np) return m;
        for (int k = 0; k < np; ++k)
            for (int c = 0; c < 3; ++c) m.g[c] += pts[k][c];
        for (int c = 0; c < 3; ++c) m.g[c] /= static_cast<float>(np);
        double ax2 = 0.0, rs = 0.0;
        for (int k = 0; k < np; ++k) {
            const float d[3]  = { pts[k][0] - m.g[0], pts[k][1] - m.g[1], pts[k][2] - m.g[2] };
            const float ax    = Dot(d, a_u);
            const float pp[3] = { d[0] - ax * a_u[0], d[1] - ax * a_u[1], d[2] - ax * a_u[2] };
            ax2 += static_cast<double>(ax) * ax;
            rs += static_cast<double>(Len(pp)) + rad[k];
        }
        m.s = static_cast<float>(std::sqrt(ax2 / np)) + 1e-6f;
        m.e = static_cast<float>(rs / np);
        m.n = np / 3;
        return m;
    }

    inline bool MapB2(const R::Wc& a_w, const Moments& a_ref, const Moments& a_her, float a_scale, Fitted& a_out) {
        if (a_ref.n == 0 || a_her.n == 0 || !(a_ref.e > 1e-4f) || !(a_her.e > 1e-4f)) return false;
        const float kr = a_her.e / a_ref.e;
        const float ka = a_ref.s >= kKaMinS ? a_her.s / a_ref.s : kr;
        const float* X[2] = { a_w.a, a_w.b };
        float*       Y[2] = { a_out.a, a_out.b };
        for (int k = 0; k < 2; ++k) {
            const float d[3] = { X[k][0] - a_ref.g[0], X[k][1] - a_ref.g[1], X[k][2] - a_ref.g[2] };
            const float ax   = Dot(d, a_w.u);
            for (int c = 0; c < 3; ++c) Y[k][c] = a_her.g[c] + a_w.u[c] * ax * ka + (d[c] - a_w.u[c] * ax) * kr;
        }
        a_out.r    = a_w.r * kr * a_scale;
        a_out.kind = a_w.kind;
        a_out.ka   = ka;
        a_out.kr   = kr;
        return true;
    }

    inline float Residual(const R::Body& a_ref, const HerList& a_her) {
        float gr[3]{}, gh[3]{};
        int   n = 0;
        for (int i = 0; i < a_ref.n && i < kMaxChild; ++i) {
            if (!((a_ref.matchMask >> i) & 1u) || !a_her.ok[i]) continue;
            for (int c = 0; c < 3; ++c) {
                gr[c] += a_ref.caps[i].a[c] + a_ref.caps[i].b[c];
                gh[c] += a_her.a[i][c] + a_her.b[i][c];
            }
            n += 2;
        }
        if (n < 4) return 1e9f;
        for (int c = 0; c < 3; ++c) { gr[c] /= static_cast<float>(n); gh[c] /= static_cast<float>(n); }
        double sr = 0.0, sh = 0.0;
        for (int i = 0; i < a_ref.n && i < kMaxChild; ++i) {
            if (!((a_ref.matchMask >> i) & 1u) || !a_her.ok[i]) continue;
            for (const float* p : { a_ref.caps[i].a, a_ref.caps[i].b }) {
                const float d[3] = { p[0] - gr[0], p[1] - gr[1], p[2] - gr[2] };
                sr += Dot(d, d);
            }
            for (const float* p : { a_her.a[i], a_her.b[i] }) {
                const float d[3] = { p[0] - gh[0], p[1] - gh[1], p[2] - gh[2] };
                sh += Dot(d, d);
            }
        }
        if (!(sr > 1e-9)) return 1e9f;
        const float sc = static_cast<float>(std::sqrt(sh / sr));
        double      e = 0.0, er = 0.0;
        int         m = 0;
        for (int i = 0; i < a_ref.n && i < kMaxChild; ++i) {
            if (!((a_ref.matchMask >> i) & 1u) || !a_her.ok[i]) continue;
            const float* rp[2] = { a_ref.caps[i].a, a_ref.caps[i].b };
            const float* hp[2] = { a_her.a[i], a_her.b[i] };
            for (int k = 0; k < 2; ++k) {
                const float q[3] = { gh[0] + (rp[k][0] - gr[0]) * sc, gh[1] + (rp[k][1] - gr[1]) * sc, gh[2] + (rp[k][2] - gr[2]) * sc };
                e += Dist3(hp[k], q);
            }
            er += std::abs(a_her.r[i] - sc * a_ref.caps[i].r);
            ++m;
        }
        return static_cast<float>(e / (2.0 * m) + er / m);
    }

    inline float ResidualMasked(const R::Body& a_ref, const HerList& a_her, std::uint64_t a_mask) {
        float gr[3]{}, gh[3]{};
        int   n = 0;
        for (int i = 0; i < a_ref.n && i < kMaxChild; ++i) {
            if (!((a_mask >> i) & 1u) || !a_her.ok[i]) continue;
            for (int c = 0; c < 3; ++c) {
                gr[c] += a_ref.caps[i].a[c] + a_ref.caps[i].b[c];
                gh[c] += a_her.a[i][c] + a_her.b[i][c];
            }
            n += 2;
        }
        if (n < 4) return 1e9f;
        for (int c = 0; c < 3; ++c) { gr[c] /= static_cast<float>(n); gh[c] /= static_cast<float>(n); }
        double sr = 0.0, sh = 0.0;
        for (int i = 0; i < a_ref.n && i < kMaxChild; ++i) {
            if (!((a_mask >> i) & 1u) || !a_her.ok[i]) continue;
            for (const float* p : { a_ref.caps[i].a, a_ref.caps[i].b }) {
                const float d[3] = { p[0] - gr[0], p[1] - gr[1], p[2] - gr[2] };
                sr += Dot(d, d);
            }
            for (const float* p : { a_her.a[i], a_her.b[i] }) {
                const float d[3] = { p[0] - gh[0], p[1] - gh[1], p[2] - gh[2] };
                sh += Dot(d, d);
            }
        }
        if (!(sr > 1e-9)) return 1e9f;
        const float sc = static_cast<float>(std::sqrt(sh / sr));
        double      e = 0.0, er = 0.0;
        int         m = 0;
        for (int i = 0; i < a_ref.n && i < kMaxChild; ++i) {
            if (!((a_mask >> i) & 1u) || !a_her.ok[i]) continue;
            const float* rp[2] = { a_ref.caps[i].a, a_ref.caps[i].b };
            const float* hp[2] = { a_her.a[i], a_her.b[i] };
            for (int k = 0; k < 2; ++k) {
                const float q[3] = { gh[0] + (rp[k][0] - gr[0]) * sc, gh[1] + (rp[k][1] - gr[1]) * sc, gh[2] + (rp[k][2] - gr[2]) * sc };
                e += Dist3(hp[k], q);
            }
            er += std::abs(a_her.r[i] - sc * a_ref.caps[i].r);
            ++m;
        }
        return static_cast<float>(e / (2.0 * m) + er / m);
    }
    inline const R::Body* RefOf(const char* a_family, int a_body) {
        for (const auto& rb : R::kBodies)
            if (rb.body == a_body && std::strcmp(rb.family, a_family) == 0) return &rb;
        return nullptr;
    }
    inline bool IsBreastChildOf(int a_body, int a_child) { return a_body == 1 && IsBreastChildIndex(a_child); }

    struct Layout {
        std::uint64_t breast{ 0 };
        int           bustR{ -1 }, bustL{ -1 };
        int           cheekR{ -1 }, cheekL{ -1 };

        bool          argonian{ false };
    };

    constexpr float       kChestBarR   = 3.f;

    inline constexpr char kSternumKind[] = "sternum";
    struct Extras {
        bool  headThird{ false };
        bool  chest{ false };
        float U[3]{}, T[3]{};
        float proudU{ 0.f };
        float barR{ 0.f };
    };

    constexpr float kChestBindDY = 0.67482f, kChestBindDZ = 0.06686f;
    constexpr float kChestBindCos = 0.991033f, kChestBindSin = 0.133614f;
    constexpr float kChestTopN[3] = { 0.f, 5.45f, 19.5f };
    constexpr float kChestMinRiseU = 3.f, kChestLeanMinDeg = 5.f, kChestLeanMaxDeg = 60.f;

    constexpr float kChestUMinZ = 6.f, kChestUMinY = 6.f, kChestUMaxY = 16.f;
    struct ChestLine {
        float Un[3]{}, Tn[3]{};
        float U[3]{}, T[3]{};
        float leanDeg{ 0.f };
        bool  read{ false };
    };

    inline void ChestNodePoint(const float a_lm[3], float a_scale, float a_out[3]) {
        const float y = a_lm[1] + kChestBindDY, z = a_lm[2] + kChestBindDZ;
        a_out[0] = a_lm[0] * a_scale;
        a_out[1] = (kChestBindCos * y - kChestBindSin * z) * a_scale;
        a_out[2] = (kChestBindSin * y + kChestBindCos * z) * a_scale;
    }

    inline void NodeToBody(const float a_offR[9], const float a_offP[3], const float a_n[3], float a_out[3]) {
        const float d[3] = { a_n[0] - a_offP[0], a_n[1] - a_offP[1], a_n[2] - a_offP[2] };
        for (int i = 0; i < 3; ++i) a_out[i] = a_offR[0 + i] * d[0] + a_offR[3 + i] * d[1] + a_offR[6 + i] * d[2];
    }
    inline bool ChestLineOf(const float a_brUp[3], float a_scale, const float a_offR[9], const float a_offP[3], ChestLine& o, std::string& a_why) {
        o = ChestLine{};
        bool fin = std::isfinite(a_scale) && a_scale > 0.f;
        for (int i = 0; i < 3; ++i) fin = fin && std::isfinite(a_brUp[i]) && std::isfinite(a_offP[i]);
        for (int i = 0; i < 9; ++i) fin = fin && std::isfinite(a_offR[i]);
        if (!fin) { a_why = "her upper-breast point, her Spine2 scale or her Spine2 body offset is not a finite number"; return false; }
        ChestNodePoint(a_brUp, a_scale, o.Un);
        o.Un[0] = 0.f;
        for (int i = 0; i < 3; ++i) o.Tn[i] = kChestTopN[i] * a_scale;
        const float rise = o.Tn[2] - o.Un[2], back = o.Un[1] - o.Tn[1];
        o.leanDeg = std::atan2(back, rise) * 57.29578f;
        NodeToBody(a_offR, a_offP, o.Un, o.U);
        NodeToBody(a_offR, a_offP, o.Tn, o.T);
        fin = std::isfinite(o.leanDeg);
        for (int i = 0; i < 3; ++i) fin = fin && std::isfinite(o.Un[i]) && std::isfinite(o.Tn[i]) && std::isfinite(o.U[i]) && std::isfinite(o.T[i]);
        if (!fin) { a_why = "her two chest anchors did not come out as finite numbers"; return false; }
        o.read = true;
        char buf[160];
        if (!(rise >= kChestMinRiseU * a_scale)) {
            std::snprintf(buf, sizeof buf, "her breastbone top T stands %.2f u above her upper-breast point U - under %.2f u reads as a WRONG READ of her skin",
                          rise, kChestMinRiseU * a_scale);
            a_why = buf;
            return false;
        }
        if (!(o.leanDeg >= kChestLeanMinDeg && o.leanDeg <= kChestLeanMaxDeg)) {
            std::snprintf(buf, sizeof buf, "the line U -> T leans %.1f deg - outside %.0f..%.0f deg reads as a WRONG READ of her skin", o.leanDeg,
                          kChestLeanMinDeg, kChestLeanMaxDeg);
            a_why = buf;
            return false;
        }

        const float uy = o.Un[1] / a_scale, uz = o.Un[2] / a_scale;
        if (!(uz >= kChestUMinZ && uy >= kChestUMinY && uy <= kChestUMaxY)) {
            char big[256];
            std::snprintf(big, sizeof big, "her upper-breast point U reads y %.2f z %.2f per unit of her size - not on her upper chest (y %.0f..%.0f, z "
                          "%.0f and up): a CLOTHING LANDMARK that slipped through, a WRONG READ of her skin",
                          uy, uz, kChestUMinY, kChestUMaxY, kChestUMinZ);
            a_why = big;
            return false;
        }
        return true;
    }

    inline bool FitBody(int a_k, bool a_male, bool a_beast, bool a_wearer, float a_scale, const Extras& a_x, BodyFit& f, std::string& a_why,
                        const Layout* a_lay = nullptr) {
        const HerList& h = f.her;
        const std::string label = kBodyLabel[a_k];
        f.caps.clear();
        f.skipped.clear();
        f.family    = "?";
        f.resid     = 0.f;
        f.generic   = false;
        f.herN      = h.n;
        f.breastOut = 0;
        f.skin      = 0;
        f.addOn     = 0;
        f.residWith = 0.f;
        if (a_k == 1 && a_wearer)
            for (int i = 0; i < h.n; ++i) f.breastOut += (h.ok[i] && (a_lay ? ((a_lay->breast >> i) & 1u) != 0 : IsBreastChildOf(1, i))) ? 1 : 0;
        auto herGet = [&h](int i, const float*& A, const float*& B, float& r) {
            if (i >= h.n || !h.ok[i]) return false;
            A = h.a[i]; B = h.b[i]; r = h.r[i];
            return true;
        };

        struct Cand { const R::Body* rb; float res; };
        std::vector<Cand> cands;
        for (const auto& rb : R::kBodies)
            if (!a_lay && rb.body == a_k && rb.n == h.n) cands.push_back({ &rb, Residual(rb, h) });
        std::sort(cands.begin(), cands.end(), [](const Cand& x, const Cand& y) { return x.res < y.res; });
        for (const auto& c : cands) {
            if (!(c.res <= kMatchMaxU)) break;
            const R::Body& rb = *c.rb;
            bool usable = true;
            for (int j = 0; j < rb.nWc && usable; ++j) {
                if (rb.wc[j].opt == 1u && !a_x.headThird) continue;
                for (int i = 0; i < rb.n && i < kMaxChild && usable; ++i)
                    if (((rb.wc[j].members >> i) & 1u) && (!h.ok[i] || h.seed[i])) usable = false;
            }
            if (!usable) continue;
            bool ok = true;
            for (int j = 0; j < rb.nWc && ok; ++j) {
                const R::Wc& w = rb.wc[j];
                if (w.opt == 1u && !a_x.headThird) continue;
                Moments ref;
                std::memcpy(ref.g, w.g, sizeof ref.g);
                ref.s = w.s;
                ref.e = w.e;
                ref.n = 1;
                const Moments her = MomentsOf(w.members, h.n, w.u, herGet);
                Fitted        fc;
                if (!MapB2(w, ref, her, a_scale, fc)) { ok = false; break; }
                fc.members = w.members;
                f.caps.push_back(fc);
            }
            if (!ok) { f.caps.clear(); continue; }
            f.family = rb.family;
            f.resid  = c.res;
            for (int i = 0; i < h.n && i < kMaxChild; ++i)
                if (((rb.outerMask >> i) & 1u) && h.ok[i] && !h.seed[i]) f.skin |= 1ULL << i;
            break;
        }

        if (f.caps.empty()) {
            struct Cand1b { const R::Body* rb; float res; std::uint64_t addOn; };
            std::vector<Cand1b> cands1b;
            for (const auto& rb : R::kBodies) {
                if (a_lay || rb.body != a_k || rb.n != h.n) continue;
                std::uint64_t addOn = 0;
                for (int i = 0; i < rb.n && i < kMaxChild; ++i)
                    if (((rb.seedMask >> i) & 1u) && h.ok[i] && !h.seed[i]) addOn |= 1ULL << i;
                if (!addOn) continue;
                cands1b.push_back({ &rb, ResidualMasked(rb, h, rb.matchMask & ~addOn), addOn });
            }
            std::sort(cands1b.begin(), cands1b.end(), [](const Cand1b& x, const Cand1b& y) { return x.res < y.res; });
            for (const auto& c : cands1b) {
                if (!(c.res <= kMatchMaxU)) break;
                const R::Body& rb = *c.rb;
                bool usable = true;
                for (int j = 0; j < rb.nWc && usable; ++j) {
                    if (rb.wc[j].opt == 1u && !a_x.headThird) continue;
                    for (int i = 0; i < rb.n && i < kMaxChild && usable; ++i)
                        if (((rb.wc[j].members >> i) & 1u) && (!h.ok[i] || h.seed[i])) usable = false;
                }
                if (!usable) continue;
                bool ok = true;
                for (int j = 0; j < rb.nWc && ok; ++j) {
                    const R::Wc& w = rb.wc[j];
                    if (w.opt == 1u && !a_x.headThird) continue;
                    Moments ref;
                    std::memcpy(ref.g, w.g, sizeof ref.g);
                    ref.s = w.s;
                    ref.e = w.e;
                    ref.n = 1;
                    const Moments her = MomentsOf(w.members, h.n, w.u, herGet);
                    Fitted        fc;
                    if (!MapB2(w, ref, her, a_scale, fc)) { ok = false; break; }
                    fc.members = w.members;
                    f.caps.push_back(fc);
                }
                if (!ok) { f.caps.clear(); continue; }
                f.family    = rb.family;
                f.resid     = c.res;
                f.addOn     = c.addOn;
                f.residWith = cands.empty() ? -1.f : cands.front().res;
                for (int i = 0; i < h.n && i < kMaxChild; ++i)
                    if (((rb.outerMask >> i) & 1u) && h.ok[i] && !h.seed[i] && !((c.addOn >> i) & 1u)) f.skin |= 1ULL << i;
                break;
            }
        }

        if (f.caps.empty()) {
            const char* fam = (a_k == 0 && a_beast) ? (a_male ? "khajiit male" : "khajiit female") : (a_male ? "human male" : "human female");
            if (a_k == 0 && a_lay && a_lay->argonian) fam = a_male ? "argonian male" : "argonian female";
            const R::Body* rb = RefOf(fam, a_k);
            if (!rb) { a_why = "no reference for her " + label; return false; }
            std::uint64_t herMask = 0;
            for (int i = 0; i < h.n && i < kMaxChild; ++i)
                if (h.ok[i] && !h.seed[i] && h.r[i] >= 0.2f &&
                    !(a_lay ? (a_k == 1 && ((a_lay->breast >> i) & 1u) != 0) : IsBreastChildOf(a_k, i)))
                    herMask |= 1ULL << i;
            std::uint64_t refMask = rb->outerMask;
            if (a_k == 4) refMask &= ~((1ULL << kCheekR) | (1ULL << kCheekL));
            if (!herMask) { a_why = "her " + label + " list carries no real capsule"; return false; }
            auto refGet = [rb](int i, const float*& A, const float*& B, float& r) {
                A = rb->caps[i].a; B = rb->caps[i].b; r = rb->caps[i].r;
                return true;
            };
            for (int j = 0; j < rb->nWc; ++j) {
                const R::Wc&  w   = rb->wc[j];
                if (w.opt != 0u) continue;
                const Moments ref = MomentsOf(refMask, rb->n, w.u, refGet);
                const Moments her = MomentsOf(herMask, h.n, w.u, herGet);
                Fitted        fc;
                if (!MapB2(w, ref, her, a_scale, fc)) { a_why = "her " + label + " capsules give no usable moments"; return false; }
                fc.members = herMask;
                f.caps.push_back(fc);
            }
            f.family  = rb->family;
            f.generic = true;
            f.resid   = cands.empty() ? -1.f : cands.front().res;
            f.skin    = herMask;
        }

        auto copy = [&](int i, const char* kind) {
            if (i >= h.n || !h.ok[i] || h.seed[i]) return;
            Fitted fc;
            std::memcpy(fc.a, h.a[i], sizeof fc.a);
            std::memcpy(fc.b, h.b[i], sizeof fc.b);
            fc.r      = h.r[i];
            fc.kind   = kind;
            fc.copyOf = i;
            f.caps.push_back(fc);
            f.skin |= 1ULL << i;
        };
        if (a_lay) {

            if (a_k == 4) {
                if (a_lay->cheekR >= 0) copy(a_lay->cheekR, "butt cheek R");
                if (a_lay->cheekL >= 0) copy(a_lay->cheekL, "butt cheek L");
            }
            if (a_k == 1 && !a_male && !a_wearer) {
                if (a_lay->bustR >= 0) copy(a_lay->bustR, "bust R");
                if (a_lay->bustL >= 0) copy(a_lay->bustL, "bust L");
            }
        } else {
            if (a_k == 4 && !f.generic) {
                copy(kCheekR, "butt cheek R");
                copy(kCheekL, "butt cheek L");
            }
            if (a_k == 1 && !a_male && !a_wearer && !f.generic) {
                copy(kBreastR, "bust R");
                copy(kBreastL, "bust L");
            }
        }

        if (a_k == 1 && a_x.chest && a_x.proudU > 0.f && (!f.generic || a_lay)) {
            float       d[3] = { a_x.T[0] - a_x.U[0], a_x.T[1] - a_x.U[1], a_x.T[2] - a_x.U[2] };
            const float L    = Len(d);
            if (std::isfinite(L) && L > 1e-4f) {
                for (auto& c : d) c /= L;
                const float n[3] = { 0.f, d[2], -d[1] };
                const float back = a_x.barR - a_x.proudU;
                Fitted      fc;
                for (int i = 0; i < 3; ++i) {
                    fc.a[i] = a_x.U[i] - n[i] * back;
                    fc.b[i] = a_x.T[i] - n[i] * back;
                }
                fc.r      = a_x.barR;
                fc.kind   = kSternumKind;
                fc.placed = true;
                f.caps.push_back(fc);
            }
        }

        f.skipped.clear();
        for (size_t ci = 0; ci < f.caps.size();) {
            auto& c = f.caps[ci];
            const float d[3] = { c.b[0] - c.a[0], c.b[1] - c.a[1], c.b[2] - c.a[2] };
            const float L    = Len(d);
            if (L < kMinCapLenU) {
                const float u[3] = { L > 1e-6f ? d[0] / L : 0.f, L > 1e-6f ? d[1] / L : 0.f, L > 1e-6f ? d[2] / L : 1.f };
                for (int i = 0; i < 3; ++i) c.b[i] = c.a[i] + u[i] * kMinCapLenU;
            }
            bool ok = std::isfinite(c.r) && c.r >= 0.2f && c.r < 40.f;
            for (int i = 0; i < 3; ++i) ok = ok && std::isfinite(c.a[i]) && std::isfinite(c.b[i]);
            if (!ok || Len(c.a) > 80.f || Len(c.b) > 80.f) {
                char buf[64];
                std::snprintf(buf, sizeof buf, "%.2f", c.r);
                if (c.copyOf >= 0 || c.placed) {
                    f.skipped += std::string(f.skipped.empty() ? "" : ", ") + "'" + c.kind + "' (" +
                                 (c.placed ? std::string("placed on her skin line") : "her C" + std::to_string(c.copyOf)) + ", r " + buf + ")";
                    if (c.copyOf >= 0 && c.copyOf < 64) f.skin &= ~(1ULL << c.copyOf);
                    f.caps.erase(f.caps.begin() + static_cast<std::ptrdiff_t>(ci));
                    continue;
                }
                a_why = "her " + label + " core capsule '" + c.kind + "' came out invalid (r " + buf + ")";
                return false;
            }
            ++ci;
        }
        if (static_cast<int>(f.caps.size()) > kMaxFit) f.caps.resize(kMaxFit);
        if (f.caps.empty()) { a_why = "her " + label + " got no core capsule"; return false; }
        return true;
    }

    inline float FittedGap(const BodyFit& f, const float a_p[3]) {
        float g = 1e9f;
        for (const auto& c : f.caps)
            if (c.copyOf < 0 && !c.placed) g = (std::min)(g, std::sqrt(SegDist2(a_p, c.a, c.b)) - c.r);
        return g;
    }

    inline int CapSamples(const float a_a[3], const float a_b[3], float a_r, float a_P[48][3], float a_N[48][3], float& a_w) {
        float w[3] = { a_b[0] - a_a[0], a_b[1] - a_a[1], a_b[2] - a_a[2] };
        const float L = Len(w);
        if (L > 1e-6f) for (auto& c : w) c /= L;
        else { w[0] = 0.f; w[1] = 0.f; w[2] = 1.f; }
        const float hint[3] = { std::abs(w[0]) < 0.9f ? 1.f : 0.f, std::abs(w[0]) < 0.9f ? 0.f : 1.f, 0.f };
        float e1[3], e2[3];
        Cross(w, hint, e1);
        const float l1 = Len(e1);
        for (auto& c : e1) c /= l1;
        Cross(w, e1, e2);
        int n = 0;
        constexpr float kPi = 3.14159265f;
        const float rings[4] = { 0.f, 1.f / 3.f, 2.f / 3.f, 1.f };
        const int   nr = L >= 0.5f ? 4 : 1;
        for (int ri = 0; ri < nr; ++ri) {
            const float t = nr == 4 ? rings[ri] : 0.5f;
            for (int k = 0; k < 8; ++k) {
                const float th = 2.f * kPi * (static_cast<float>(k) + 0.5f * static_cast<float>(ri % 2)) / 8.f;
                const float c = std::cos(th), s = std::sin(th);
                for (int i = 0; i < 3; ++i) {
                    a_N[n][i] = c * e1[i] + s * e2[i];
                    a_P[n][i] = a_a[i] + w[i] * (t * L) + a_r * a_N[n][i];
                }
                ++n;
            }
        }
        const float  c45     = 0.70710678f;
        const float* ends[2] = { a_a, a_b };
        for (int e = 0; e < 2; ++e) {
            const float sg = e == 0 ? -1.f : 1.f;
            for (int i = 0; i < 3; ++i) { a_N[n][i] = sg * w[i]; a_P[n][i] = ends[e][i] + a_r * a_N[n][i]; }
            ++n;
            for (int k = 0; k < 4; ++k) {
                const float th = kPi / 2.f * static_cast<float>(k) + kPi / 4.f;
                const float c = std::cos(th), s = std::sin(th);
                for (int i = 0; i < 3; ++i) {
                    a_N[n][i] = sg * w[i] * c45 + (c * e1[i] + s * e2[i]) * c45;
                    a_P[n][i] = ends[e][i] + a_r * a_N[n][i];
                }
                ++n;
            }
        }
        a_w = (2.f * kPi * a_r * L + 4.f * kPi * a_r * a_r) / static_cast<float>(n);
        return n;
    }
    inline void Measure(BodyFit& f) {
        const HerList& h = f.her;
        for (auto& s : f.stat) s = CapStat{};
        f.whole = CapStat{};
        const int nc = static_cast<int>(f.caps.size());
        float P[48][3], N[48][3], wt = 0.f;

        for (int i = 0; i < h.n && i < kMaxChild; ++i) {
            if (!((f.skin >> i) & 1u)) continue;
            const int np = CapSamples(h.a[i], h.b[i], h.r[i], P, N, wt);
            for (int k = 0; k < np; ++k) {
                bool keep = true;
                const float pr[3] = { P[k][0] + kProbeU * N[k][0], P[k][1] + kProbeU * N[k][1], P[k][2] + kProbeU * N[k][2] };
                for (int j = 0; j < h.n && keep; ++j) {
                    if (j == i || !h.ok[j]) continue;
                    const float rin = h.r[j] + 1e-3f, rpr = h.r[j] + kProbeU - 0.05f;
                    if (SegDist2(P[k], h.a[j], h.b[j]) <= rin * rin || SegDist2(pr, h.a[j], h.b[j]) < rpr * rpr) keep = false;
                }
                if (!keep) continue;
                float sd = 1e9f, best = 1e9f;
                int   bc = 0;
                for (int c = 0; c < nc; ++c) {
                    const float d = std::sqrt(SegDist2(P[k], f.caps[c].a, f.caps[c].b)) - f.caps[c].r;
                    sd = (std::min)(sd, d);
                    if (std::abs(d) < best) { best = std::abs(d); bc = c; }
                }
                const float sink = sd > 0.f ? sd : 0.f;
                for (CapStat* s : { &f.whole, &f.stat[bc] }) {
                    s->sinkW += wt;
                    s->sinkSum += static_cast<double>(wt) * sink;
                    s->sinkMax = (std::max)(s->sinkMax, sink);
                    ++s->nSink;
                }
            }
        }

        for (int c = 0; c < nc; ++c) {
            if (f.caps[c].copyOf >= 0) continue;
            const int np = CapSamples(f.caps[c].a, f.caps[c].b, f.caps[c].r, P, N, wt);
            for (int k = 0; k < np; ++k) {
                bool exposed = true;
                for (int o = 0; o < nc && exposed; ++o) {
                    if (o == c) continue;
                    const float rr = f.caps[o].r - 1e-3f;
                    if (rr > 0.f && SegDist2(P[k], f.caps[o].a, f.caps[o].b) < rr * rr) exposed = false;
                }
                if (!exposed) continue;
                float d = 1e9f;
                for (int j = 0; j < h.n; ++j)
                    if (h.ok[j]) d = (std::min)(d, std::sqrt(SegDist2(P[k], h.a[j], h.b[j])) - h.r[j]);
                const float fl = d > 0.f && d < 1e8f ? d : 0.f;
                for (CapStat* s : { &f.whole, &f.stat[c] }) {
                    s->floatW += wt;
                    s->floatSum += static_cast<double>(wt) * fl;
                    s->floatMax = (std::max)(s->floatMax, fl);
                    ++s->nFloat;
                }
            }
        }
        f.measured = true;
    }

    constexpr int kWornBodyN = 6;
    struct WornBind { float t[3]; float R[9]; };

    inline constexpr WornBind kWornBind[kWornBodyN] = {
        { { -0.00026f, -1.54752f, 120.34360f }, { 0.99994f, 0.01060f, -0.00117f, -0.01060f, 0.99994f, 0.00095f, 0.00118f, -0.00094f, 1.00000f } },   // NPC Head [Head]
        { { 0.00000f, -5.93182f, 91.24884f }, { 1.00000f, 0.00000f, 0.00000f, 0.00000f, 0.99103f, 0.13361f, 0.00000f, -0.13361f, 0.99103f } },
        { { 0.00001f, -4.85853f, 81.44332f }, { 1.00000f, 0.00000f, 0.00000f, 0.00000f, 0.99425f, -0.10708f, 0.00000f, 0.10708f, 0.99425f } },
        { { 0.00001f, -5.23986f, 72.70292f }, { 1.00000f, 0.00000f, 0.00000f, 0.00000f, 0.99905f, 0.04359f, 0.00000f, -0.04359f, 0.99905f } },
        { { 0.00000f, -0.00001f, 68.91130f }, { 1.00000f, 0.00000f, 0.00000f, 0.00000f, 1.00000f, 0.00000f, 0.00000f, 0.00000f, 1.00000f } },
        { { -0.00002f, -2.96032f, 113.08708f }, { 0.99994f, 0.01059f, -0.00003f, -0.01039f, 0.98151f, 0.19111f, 0.00206f, -0.19110f, 0.98157f } },
    };
    inline bool IsWornTarget(int a_body) { return a_body == 1 || a_body == 2 || a_body == 3 || a_body == 5; }

    struct WornLimb { float a[3], b[3], r; };
    inline constexpr WornLimb kWornLimb[6] = {
        { { 12.96900f, -5.22890f, 106.52312f }, { 22.40643f, -5.09403f, 85.73109f }, 4.f },
        { { 22.40643f, -5.09403f, 85.73109f }, { 28.93585f, 1.79045f, 72.79021f }, 3.f },
        { { -12.96894f, -5.22896f, 106.52312f }, { -22.40637f, -5.09410f, 85.73109f }, 4.f },
        { { -22.40637f, -5.09410f, 85.73109f }, { -28.93580f, 1.78592f, 72.78784f }, 3.f },
        { { 6.61507f, 0.00039f, 68.91130f }, { 10.12192f, -1.31091f, 33.51350f }, 6.f },
        { { -6.61507f, 0.00039f, 68.91130f }, { -10.12276f, -1.31161f, 33.51362f }, 6.f },
    };

    constexpr int kWornLimbN = 12;
    inline constexpr WornBind kWornBindLimb[kWornLimbN] = {

        { { 12.96900f, -5.22890f, 106.52312f }, { -0.90732f, 0.07714f, 0.41331f, 0.08738f, 0.99616f, 0.00591f, -0.41126f, 0.04148f, -0.91057f } },   // NPC R UpperArm [RUar]
        { { 22.40643f, -5.09403f, 85.73109f }, { -0.90732f, -0.10584f, 0.40690f, 0.08753f, 0.89904f, 0.42903f, -0.41123f, 0.42488f, -0.80645f } },   // NPC R Forearm [RLar]
        { { 28.93585f, 1.79045f, 72.79021f }, { -0.17475f, 0.93543f, 0.30730f, 0.89450f, 0.02038f, 0.44661f, 0.41150f, 0.35292f, -0.84030f } },
        { { -12.96894f, -5.22896f, 106.52312f }, { -0.90732f, -0.07714f, -0.41331f, -0.08738f, 0.99616f, 0.00591f, 0.41126f, 0.04148f, -0.91057f } },
        { { -22.40637f, -5.09410f, 85.73109f }, { -0.90732f, 0.10584f, -0.40690f, -0.08738f, 0.89919f, 0.42875f, 0.41126f, 0.42457f, -0.80660f } },
        { { -28.93580f, 1.78592f, 72.78784f }, { -0.17475f, -0.93543f, -0.30730f, -0.89464f, 0.02051f, 0.44631f, -0.41120f, 0.35292f, -0.84046f } },
        { { 6.61507f, 0.00039f, 68.91130f }, { -0.99427f, 0.04138f, 0.09852f, 0.03791f, 0.99860f, -0.03684f, -0.09991f, -0.03289f, -0.99445f } },
        { { 10.12192f, -1.31091f, 33.51350f }, { -0.99485f, 0.03865f, 0.09369f, 0.02267f, 0.98586f, -0.16601f, -0.09878f, -0.16303f, -0.98166f } },
        { { 12.74049f, -5.95082f, 6.07625f }, { -0.96304f, 0.15026f, 0.22357f, 0.26937f, 0.54325f, 0.79518f, -0.00197f, 0.82601f, -0.56365f } },
        { { -6.61507f, 0.00039f, 68.91130f }, { -0.99427f, -0.04138f, -0.09854f, -0.03791f, 0.99860f, -0.03686f, 0.09993f, -0.03291f, -0.99445f } },
        { { -10.12276f, -1.31161f, 33.51362f }, { -0.99485f, -0.03868f, -0.09371f, -0.02269f, 0.98585f, -0.16610f, 0.09881f, -0.16311f, -0.98165f } },
        { { -12.74188f, -5.95394f, 6.07682f }, { -0.96304f, -0.15026f, -0.22357f, -0.26937f, 0.54325f, 0.79518f, 0.00197f, 0.82601f, -0.56365f } },
    };
    inline constexpr const char* kWornBindLimbNode[kWornLimbN] = {
        "NPC R UpperArm [RUar]", "NPC R Forearm [RLar]", "NPC R Hand [RHnd]", "NPC L UpperArm [LUar]", "NPC L Forearm [LLar]", "NPC L Hand [LHnd]",
        "NPC R Thigh [RThg]", "NPC R Calf [RClf]", "NPC R Foot [Rft ]", "NPC L Thigh [LThg]", "NPC L Calf [LClf]", "NPC L Foot [Lft ]",
    };
    struct WornCap {
        float a[3]{}, b[3]{}, r{ 0.f };
        int   body{ -1 };
        int   cap{ -1 };
        bool  target{ false };

        std::uint8_t kind{ 0 };

        std::uint8_t own{ 0 };

        std::uint8_t share{ 0 };
    };
    enum WornOwnRegion : std::uint8_t { kWorNone = 0, kWorPelvis = 1, kWorHipRow = 2, kWorThighStandIn = 3 };
    struct WornHit { int n{ 0 }; float most{ 0.f }; double sum{ 0.0 }; };

    inline void BodyToBind(int a_body, const float a_offR[9], const float a_offP[3], float a_scale, const float a_x[3], float a_out[3]) {
        const WornBind& w = kWornBind[a_body];
        float n[3];
        for (int i = 0; i < 3; ++i) n[i] = (a_offR[3 * i] * a_x[0] + a_offR[3 * i + 1] * a_x[1] + a_offR[3 * i + 2] * a_x[2] + a_offP[i]) / a_scale;
        for (int i = 0; i < 3; ++i) a_out[i] = w.t[i] + w.R[3 * i] * n[0] + w.R[3 * i + 1] * n[1] + w.R[3 * i + 2] * n[2];
    }

    inline int WornNearest(const std::vector<WornCap>& a_caps, const float a_p[3], float& a_stand) {
        int   best = -1;
        float bd   = 1e30f;
        for (size_t i = 0; i < a_caps.size(); ++i) {
            const WornCap& c = a_caps[i];
            const float    d = std::sqrt(SegDist2(a_p, c.a, c.b)) - c.r;
            if (d < bd) {
                bd   = d;
                best = static_cast<int>(i);
            }
        }
        a_stand = bd;
        return best;
    }

    inline void WornCount(const std::vector<WornCap>& a_caps, const std::vector<std::array<float, 3>>& a_pts, float a_reach, std::vector<WornHit>& a_hit) {
        a_hit.assign(a_caps.size(), WornHit{});
        for (const auto& p : a_pts) {
            if (!std::isfinite(p[0]) || !std::isfinite(p[1]) || !std::isfinite(p[2])) continue;
            float     s = 0.f;
            const int k = WornNearest(a_caps, p.data(), s);
            if (k < 0 || !a_caps[static_cast<size_t>(k)].target || !(s > 0.f) || !(s <= a_reach)) continue;
            WornHit& h = a_hit[static_cast<size_t>(k)];
            ++h.n;
            h.sum += s;
            h.most = (std::max)(h.most, s);
        }
    }

    constexpr int kWornAround = 36;
    constexpr int kWornPolar  = 6;
    constexpr int kWornCols   = 10;
    enum WornKind : std::uint8_t { kWkOther = 0, kWkRib = 1, kWkGirdle = 2, kWkBustR = 3, kWkBustL = 4, kWkSternum = 5, kWkMiddle = 6, kWkLower = 7, kWkNeck = 8 };
    inline const char* const kWornKindName[9] = { "capsule", "rib cage", "shoulder girdle", "bust R", "bust L", "sternum", "middle spine", "lower spine", "neck" };
    struct WornShapeIn {
        const std::vector<std::array<float, 3>>* pts{ nullptr };
        bool                                     skin{ false };
    };
    struct WornMadeCap { float a[3]{}, b[3]{}, r{ 0.f }; bool valid{ false }; };
    struct WornMadeNote {
        bool  tried{ false };
        bool  placed{ false };
        int   exposed{ 0 }, armour{ 0 }, bare{ 0 };
        int   top[3]{ -1, -1, -1 }, topN[3]{};
        float r0{ 0.f }, r{ 0.f }, shift1{ 0.f }, shift2{ 0.f }, extA{ 0.f }, extB{ 0.f };
        float stand50{ 0.f }, stand90{ 0.f };
        float fs10{ 0.f }, fs50{ 0.f }, fs90{ 0.f };

        bool  walked{ false };
        float walkR{ 0.f };

        int    capPts[2]{}, capExp[2]{}, capArm[2]{}, capTop[2]{ -1, -1 }, capTopN[2]{};
        double capGain[2]{ -1.0, -1.0 };
        int    ownDropped{ 0 };

        bool  shareRow{ false };
        float share{ 1.f };
        float fullR{ 0.f }, fullSh1{ 0.f }, fullSh2{ 0.f }, fullExtA{ 0.f }, fullExtB{ 0.f };
    };

    struct WornFtNote {
        bool  tried{ false };
        bool  placed[2]{}, walked[2]{};
        float a[2][3]{}, b[2][3]{}, r[2]{}, sh[2][2]{}, ext[2][2]{};
        float r0{ 0.f };
        int   nArm{ 0 }, nBare{ 0 }, nFront{ 0 };
        float gA[3][4]{};
        float gB[3][2]{};
        float gF[2][3]{};
        float f53{ 1.f };
        std::uint8_t why{ 0 };
    };
    struct WornShellFt {
        int   n{ 0 };
        float dy{ 0.f };
        bool  applied{ false };
        std::uint8_t why{ 0 };
        float g0[3]{}, g1[3]{};
        float lean{ 0.f }, bulge{ 0.f }, lift{ 0.f };
    };
    struct WornMade {
        HeapGrid<WornMadeCap, kWornBodyN, kMaxFit>  cap{};
        HeapGrid<WornMadeNote, kWornBodyN, kMaxFit> note{};
        std::vector<WornMadeCap> shell;
        int   shellWhy{ 0 };
        int   chainN{ 0 };
        float chainY0{ 0.f }, chainApexY{ 0.f }, chainY1{ 0.f }, apexZ{ 0.f };
        bool  bridgeOk{ false };
        float bridge{ 0.f };
        int   plateWhy{ 0 };
        float plateR{ 0.f }, plateH{ 0.f }, plateZc{ 0.f }, plateYc{ 0.f };
        int   skinLeft{ 0 };
        int   counted{ 0 };

        int   f6Bands{ 0 }, f6Same{ 0 };
        float f6Groove{ 0.f };

        bool  a1Ok{ false };
        bool  a1NoApex{ false };
        float a1ZLo{ 0.f }, a1ZHi{ 0.f };
        int   a1N[12]{};
        float a1P50[12]{}, a1P90[12]{}, a1Max[12]{};
        int   a1KindAt[12]{};
        int   a1PieceAt[12]{};
        int   a1NoArmN{ 0 };
        float a1NoArmMax{ 0.f };
        float a1Ym{ 0.f };
        int   a1YmPiece{ -1 }, a1ApexPiece{ -1 };
        int   plateLevel{ 1 };
        float plateBend{ 0.f };
        int   plateCaps{ 0 };
        float plateFront[3]{};
        int   plateN{ 0 };
        float plateF50{ 0.f }, plateF90{ 0.f };

        int                      fwd{ 0 };
        std::vector<WornFtNote>  ft;
        std::vector<WornShellFt> shellFt;

        float                    topDrop{ 0.f };
        bool                     topDropped{ false };
        float                    chainTopZ0{ 0.f }, chainTopZ{ 0.f }, topBall0{ 0.f }, topBall{ 0.f };

        int                      capOwn{ 0 };
        int                      ownDropped{ 0 };
    };

    inline size_t WornFtAt(int a_body, int a_cap) { return static_cast<size_t>(a_body) * static_cast<size_t>(kMaxFit) + static_cast<size_t>(a_cap); }

    inline void BindToBody(int a_body, const float a_offR[9], const float a_offP[3], float a_scale, const float a_m[3], float a_out[3]) {
        const WornBind& w    = kWornBind[a_body];
        const float     d[3] = { a_m[0] - w.t[0], a_m[1] - w.t[1], a_m[2] - w.t[2] };
        float           n[3];
        for (int i = 0; i < 3; ++i) n[i] = (w.R[i] * d[0] + w.R[3 + i] * d[1] + w.R[6 + i] * d[2]) * a_scale - a_offP[i];
        for (int i = 0; i < 3; ++i) a_out[i] = a_offR[i] * n[0] + a_offR[3 + i] * n[1] + a_offR[6 + i] * n[2];
    }

    inline void LimbToBind(int a_row, const float a_offR[9], const float a_offP[3], float a_scale, const float a_x[3], float a_out[3]) {
        const WornBind& w = kWornBindLimb[a_row];
        float n[3];
        for (int i = 0; i < 3; ++i) n[i] = (a_offR[3 * i] * a_x[0] + a_offR[3 * i + 1] * a_x[1] + a_offR[3 * i + 2] * a_x[2] + a_offP[i]) / a_scale;
        for (int i = 0; i < 3; ++i) a_out[i] = w.t[i] + w.R[3 * i] * n[0] + w.R[3 * i + 1] * n[1] + w.R[3 * i + 2] * n[2];
    }
    inline void BindToLimb(int a_row, const float a_offR[9], const float a_offP[3], float a_scale, const float a_m[3], float a_out[3]) {
        const WornBind& w    = kWornBindLimb[a_row];
        const float     d[3] = { a_m[0] - w.t[0], a_m[1] - w.t[1], a_m[2] - w.t[2] };
        float           n[3];
        for (int i = 0; i < 3; ++i) n[i] = (w.R[i] * d[0] + w.R[3 + i] * d[1] + w.R[6 + i] * d[2]) * a_scale - a_offP[i];
        for (int i = 0; i < 3; ++i) a_out[i] = a_offR[i] * n[0] + a_offR[3 + i] * n[1] + a_offR[6 + i] * n[2];
    }
    namespace WornV4 {
        struct V { double x{ 0.0 }, y{ 0.0 }, z{ 0.0 }; };
        constexpr double kPi  = 3.14159265358979323846;
        constexpr double kDeg = kPi / 180.0;
        inline V      Of(const float a[3]) { return { a[0], a[1], a[2] }; }
        inline V      Add(V a, V b) { return { a.x + b.x, a.y + b.y, a.z + b.z }; }
        inline V      Sub(V a, V b) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
        inline V      Mul(V a, double s) { return { a.x * s, a.y * s, a.z * s }; }
        inline double Dot(V a, V b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
        inline V      Cross(V a, V b) { return { a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x }; }
        inline V      Norm(V a) {
            const double L = std::sqrt(Dot(a, a));
            return L > 1e-12 ? Mul(a, 1.0 / L) : V{ 0.0, 0.0, 1.0 };
        }
        inline double SegDist(V p, V a, V b) {
            const V      d  = Sub(b, a);
            const double L2 = Dot(d, d);
            const double t  = L2 < 1e-12 ? 0.0 : (std::max)(0.0, (std::min)(1.0, Dot(Sub(p, a), d) / L2));
            const V      q  = Sub(p, Add(a, Mul(d, t)));
            return std::sqrt(Dot(q, q));
        }

        inline double Qt(std::vector<double> v, double f) {
            if (v.empty()) return 0.0;
            std::sort(v.begin(), v.end());
            const long long i = static_cast<long long>(std::ceil(f * static_cast<double>(v.size()))) - 1;
            return v[static_cast<size_t>((std::min)(static_cast<long long>(v.size()) - 1, (std::max)(0LL, i)))];
        }
        struct Tgt {
            int                 ci{ -1 };
            int                 body{ 0 }, cap{ 0 }, kind{ 0 };
            V                   a, b, u, e1, e2;
            double              r{ 0.0 }, L{ 0.0 };
            int                 nm{ 0 }, n{ 0 };
            std::vector<char>   exposed;
            std::vector<double> uni;
            std::vector<int>    uniShape;
            std::vector<std::vector<double>> per;
        };
        inline Tgt MakeTgt(const WornCap& c, int ci, int n) {
            Tgt t;
            t.ci   = ci;
            t.body = c.body;
            t.cap  = c.cap;
            t.kind = c.kind;
            t.a    = Of(c.a);
            t.b    = Of(c.b);
            t.r    = c.r;
            t.u    = Norm(Sub(t.b, t.a));
            const V ref = std::abs(t.u.y) < 0.8 ? V{ 0.0, 1.0, 0.0 } : V{ 0.0, 0.0, 1.0 };
            t.e1 = Norm(Sub(ref, Mul(t.u, Dot(ref, t.u))));
            t.e2 = Cross(t.u, t.e1);
            const V d = Sub(t.b, t.a);
            t.L  = std::sqrt(Dot(d, d));
            t.nm = static_cast<int>(std::floor(t.L / 2.0)) + 1;
            t.n  = (t.nm + 2 * kWornPolar) * kWornAround;
            t.per.resize(static_cast<size_t>(n));
            return t;
        }
        inline int Around(double th) { return ((static_cast<int>(std::floor((th / kDeg + 180.0) / 10.0)) % kWornAround) + kWornAround) % kWornAround; }

        inline int CellOf(const Tgt& t, V p) {
            const double s = Dot(Sub(p, t.a), t.u);
            if (s >= 0.0 && s <= t.L) {
                const V q = Sub(p, Add(t.a, Mul(t.u, s)));
                return (std::min)(t.nm - 1, static_cast<int>(std::floor(s / 2.0))) * kWornAround + Around(std::atan2(Dot(q, t.e2), Dot(q, t.e1)));
            }
            const bool lo  = s < 0.0;
            const V    ax  = lo ? Mul(t.u, -1.0) : t.u;
            const V    q   = Sub(p, lo ? t.a : t.b);
            double     ql  = std::sqrt(Dot(q, q));
            if (ql == 0.0) ql = 1e-9;
            const double pol = std::acos((std::max)(-1.0, (std::min)(1.0, Dot(q, ax) / ql))) / kDeg;
            const int    a   = (std::min)(kWornPolar - 1, static_cast<int>(std::floor(pol / 15.0)));
            return t.nm * kWornAround + (lo ? 0 : kWornPolar * kWornAround) + a * kWornAround + Around(std::atan2(Dot(q, t.e2), Dot(q, t.e1)));
        }

        inline void Ring(const Tgt& t, int a_cell, int& a_kind, int& a_ring, int& a_around) {
            a_around = a_cell % kWornAround;
            if (a_cell < t.nm * kWornAround) { a_kind = 0; a_ring = a_cell / kWornAround; return; }
            const int c = a_cell - t.nm * kWornAround;
            a_kind = c < kWornPolar * kWornAround ? 1 : 2;
            a_ring = (c % (kWornPolar * kWornAround)) / kWornAround;
        }
        inline int CellAt(const Tgt& t, int a_kind, int a_ring, int a_around) {
            const int rings = a_kind == 0 ? t.nm : kWornPolar;
            if (a_ring < 0 || a_ring >= rings) return -1;
            const int base = a_kind == 0 ? 0 : t.nm * kWornAround + (a_kind == 2 ? kWornPolar * kWornAround : 0);
            return base + a_ring * kWornAround + ((a_around % kWornAround) + kWornAround) % kWornAround;
        }

        inline void CellDir(const Tgt& t, int a_cell, V& p, V& d) {
            int k = 0, a = 0, b = 0;
            Ring(t, a_cell, k, a, b);
            const double th  = (b * 10.0 + 5.0 - 180.0) * kDeg;
            const V      rad = Add(Mul(t.e1, std::cos(th)), Mul(t.e2, std::sin(th)));
            if (k == 0) {
                const V base = Add(t.a, Mul(t.u, (std::min)(t.L, a * 2.0 + 1.0)));
                p = Add(base, Mul(rad, t.r + 0.5));
                d = rad;
                return;
            }
            const double pol = (a * 15.0 + 7.5) * kDeg;
            const V      ax  = k == 1 ? Mul(t.u, -1.0) : t.u;
            d = Add(Mul(ax, std::cos(pol)), Mul(rad, std::sin(pol)));
            p = Add(k == 1 ? t.a : t.b, Mul(d, t.r + 0.5));
        }

        inline std::vector<double> Fill(const Tgt& t, const std::vector<double>& g) {
            std::vector<double> f = g;
            const int rings = t.nm + 2 * kWornPolar;
            for (int ring = 0; ring < rings; ++ring) {
                bool any = false;
                for (int b = 0; b < kWornAround && !any; ++b) any = g[static_cast<size_t>(ring * kWornAround + b)] == g[static_cast<size_t>(ring * kWornAround + b)];
                if (!any) continue;
                int k = 0, a = 0, bb = 0;
                Ring(t, ring * kWornAround, k, a, bb);
                for (int b = 0; b < kWornAround; ++b) {
                    const int c = ring * kWornAround + b;
                    if (g[static_cast<size_t>(c)] == g[static_cast<size_t>(c)]) continue;
                    const double l = g[static_cast<size_t>(CellAt(t, k, a, b - 1))], r = g[static_cast<size_t>(CellAt(t, k, a, b + 1))];
                    if (l == l && r == r) { f[static_cast<size_t>(c)] = 0.5 * (l + r); continue; }
                    const int dn = CellAt(t, k, a - 1, b), up = CellAt(t, k, a + 1, b);
                    if (dn >= 0 && up >= 0) {
                        const double x = g[static_cast<size_t>(dn)], y = g[static_cast<size_t>(up)];
                        if (x == x && y == y) f[static_cast<size_t>(c)] = 0.5 * (x + y);
                    }
                }
            }
            return f;
        }

        inline double BestR2(const std::vector<double>& d, const std::vector<double>& dF, double a_ws, double a_lo, double& a_cost) {
            double bestC = 0.0, bestR = a_lo;
            for (int m = 0; m <= 60; ++m) {
                const double rt = a_lo + m * 0.1;
                double       c  = 0.0;
                for (const double v : d) {
                    const double e = v - rt;
                    c += (e > 0.0 ? a_ws : 1.0) * e * e;
                }
                for (const double v : dF) {
                    const double e = v - rt;
                    if (e < 0.0) c += e * e;
                }
                if (m == 0 || c < bestC) {
                    bestC = c;
                    bestR = rt;
                }
            }
            a_cost = bestC;
            return bestR;
        }
        inline double BestR(const std::vector<double>& d, double a_ws, double a_lo, double& a_cost) {
            double bestC = 0.0, bestR = a_lo;
            for (int m = 0; m <= 60; ++m) {
                const double rt = a_lo + m * 0.1;
                double       c  = 0.0;
                for (const double v : d) {
                    const double e = v - rt;
                    c += (e > 0.0 ? a_ws : 1.0) * e * e;
                }
                if (m == 0 || c < bestC) {
                    bestC = c;
                    bestR = rt;
                }
            }
            a_cost = bestC;
            return bestR;
        }

        inline double TopY(V a, V b, double r, double x, double z) {
            double best = -std::numeric_limits<double>::infinity();
            for (const V& c : { a, b }) {
                const double dx = x - c.x, dz = z - c.z, rem = r * r - dx * dx - dz * dz;
                if (rem >= 0.0) best = (std::max)(best, c.y + std::sqrt(rem));
            }
            const V      D = Sub(b, a);
            const double L = std::sqrt(Dot(D, D));
            if (L > 1e-9) {
                const V      u  = Mul(D, 1.0 / L);
                const V      W  = { x - a.x, -a.y, z - a.z };
                const V      Wp = Sub(W, Mul(u, Dot(W, u)));
                const V      Yp = Sub(V{ 0.0, 1.0, 0.0 }, Mul(u, u.y));
                const double A = Dot(Yp, Yp), B = 2.0 * Dot(Wp, Yp), C = Dot(Wp, Wp) - r * r;
                if (A > 1e-12) {
                    const double disc = B * B - 4.0 * A * C;
                    if (disc >= 0.0) {
                        const double s = std::sqrt(disc);
                        for (const double y : { (-B + s) / (2.0 * A), (-B - s) / (2.0 * A) }) {
                            const double t = Dot(W, u) + y * u.y;
                            if (t >= 0.0 && t <= L) best = (std::max)(best, y);
                        }
                    }
                }
            }
            return best;
        }
    }

    inline constexpr double kStepGainRel = 1e-9;

    namespace WornV4 {
        inline int CapEnd(const Tgt& t, int a_cell) {
            if (a_cell < t.nm * kWornAround) return -1;
            return a_cell - t.nm * kWornAround < kWornPolar * kWornAround ? 0 : 1;
        }
        inline bool OwnDrop(const std::vector<int>& a_reg, const std::vector<V>& a_ca, const std::vector<V>& a_cb, const std::vector<double>& a_cr, V a_p,
                            double a_reach) {
            for (const int i : a_reg)
                if (SegDist(a_p, a_ca[static_cast<size_t>(i)], a_cb[static_cast<size_t>(i)]) - a_cr[static_cast<size_t>(i)] <= a_reach) return true;
            return false;
        }
    }

    inline void WornFit4(const std::vector<WornCap>& a_caps, const std::vector<WornShapeIn>& a_shapes, float a_reach, float a_sinkW, bool a_skinMode,
                         bool a_wearer, bool a_male, WornMade& a_out, int a_f6 = 0, float a_grooveU = 0.f,
                         int a_plate = 1, int a_fwd = 0, float a_topDrop = 0.f, int a_stepRule = 0, int a_capOwn = 0, float a_growShare = 1.f) {
        using namespace WornV4;
        a_out           = WornMade{};
        a_out.fwd       = a_fwd;
        a_out.capOwn    = a_capOwn ? 1 : 0;
        a_out.topDrop   = a_topDrop > 0.f && std::isfinite(a_topDrop) ? a_topDrop : 0.f;
        const double ws = a_sinkW;
        const double nan = std::numeric_limits<double>::quiet_NaN();
        const int    ns  = static_cast<int>(a_shapes.size());
        const int    nc  = static_cast<int>(a_caps.size());
        std::vector<V> ca(static_cast<size_t>(nc)), cb(static_cast<size_t>(nc));
        std::vector<double> cr(static_cast<size_t>(nc));
        for (int i = 0; i < nc; ++i) {
            ca[static_cast<size_t>(i)] = Of(a_caps[static_cast<size_t>(i)].a);
            cb[static_cast<size_t>(i)] = Of(a_caps[static_cast<size_t>(i)].b);
            cr[static_cast<size_t>(i)] = a_caps[static_cast<size_t>(i)].r;
        }

        std::vector<Tgt> tg;
        std::vector<int> tgOf(static_cast<size_t>(nc), -1);
        for (int i = 0; i < nc; ++i) {
            const WornCap& c = a_caps[static_cast<size_t>(i)];
            if (!c.target || c.body < 0 || c.body >= kWornBodyN || c.cap < 0 || c.cap >= kMaxFit || c.body == kWornBodyN - 1 || c.kind == kWkSternum) continue;
            tgOf[static_cast<size_t>(i)] = static_cast<int>(tg.size());
            tg.push_back(MakeTgt(c, i, ns));
            a_out.note[c.body][c.cap].tried = true;
        }
        for (int s = 0; s < ns; ++s) a_out.skinLeft += (a_shapes[static_cast<size_t>(s)].skin && !a_skinMode) ? 1 : 0;
        if (tg.empty()) return;

        double bustR = 0.0, bustZ = std::numeric_limits<double>::infinity(), girdZ = 0.0;
        int    nBust = 0;
        bool   gird  = false;
        for (int i = 0; i < nc; ++i) {
            const WornCap& c = a_caps[static_cast<size_t>(i)];
            const bool     isBust = a_wearer ? c.body == -2 : (c.kind == kWkBustR || c.kind == kWkBustL);
            if (isBust) {
                bustR += c.r;
                bustZ = (std::min)(bustZ, (std::min)(static_cast<double>(c.a[2]), static_cast<double>(c.b[2])));
                ++nBust;
            }
            if (c.kind == kWkGirdle && !gird) {
                gird  = true;
                girdZ = 0.5 * (static_cast<double>(c.a[2]) + static_cast<double>(c.b[2]));
            }
        }
        a_out.shellWhy = a_male ? 1 : !nBust ? 2 : !gird ? 3 : 0;
        const bool   shellOn = a_out.shellWhy == 0;
        if (nBust) bustR /= nBust;
        const double z0 = bustZ - bustR - 1.0, z1 = girdZ;

        std::vector<int> ownReg;
        if (a_capOwn)
            for (int i = 0; i < nc; ++i)
                if (!a_caps[static_cast<size_t>(i)].target && a_caps[static_cast<size_t>(i)].own != kWorNone) ownReg.push_back(i);
        std::vector<std::vector<int>> capShapeN(tg.size(), std::vector<int>(static_cast<size_t>(2 * ns), 0));

        for (int s = 0; s < ns; ++s) {
            const WornShapeIn& sh = a_shapes[static_cast<size_t>(s)];
            if (!sh.pts || (sh.skin && !a_skinMode)) continue;
            for (const auto& q : *sh.pts) {
                if (!std::isfinite(q[0]) || !std::isfinite(q[1]) || !std::isfinite(q[2])) continue;
                const V p  = Of(q.data());
                int     bi = -1;
                double  bd = 1e30;
                for (int i = 0; i < nc; ++i) {
                    const double d = SegDist(p, ca[static_cast<size_t>(i)], cb[static_cast<size_t>(i)]) - cr[static_cast<size_t>(i)];
                    if (d < bd) { bd = d; bi = i; }
                }
                if (bi < 0 || tgOf[static_cast<size_t>(bi)] < 0 || !(bd <= a_reach)) continue;
                const size_t ti   = static_cast<size_t>(tgOf[static_cast<size_t>(bi)]);
                Tgt&         t    = tg[ti];
                const int    cell = CellOf(t, p);
                const int    end  = CapEnd(t, cell);
                if (end >= 0 && !ownReg.empty() && OwnDrop(ownReg, ca, cb, cr, p, static_cast<double>(a_reach))) {
                    ++a_out.note[t.body][t.cap].ownDropped;
                    ++a_out.ownDropped;
                    continue;
                }
                auto& g = t.per[static_cast<size_t>(s)];
                if (g.empty()) g.assign(static_cast<size_t>(t.n), nan);
                double& v = g[static_cast<size_t>(cell)];
                if (!(v == v) || bd > v) v = bd;
                ++a_out.counted;
                if (end >= 0) {
                    ++a_out.note[t.body][t.cap].capPts[end];
                    ++capShapeN[ti][static_cast<size_t>(end * ns + s)];
                }
            }
        }

        int       zLo = 0, zHi = 0, nz = 0, zsLo = 0, zsHi = 0;
        const int nx = 2 * kWornCols + 1;
        auto at = [&nx, &zLo](int z, int x) { return static_cast<size_t>((z - zLo) * nx + (x + kWornCols)); };
        auto in = [&zLo, &zHi](int z) { return z >= zLo && z <= zHi; };
        std::vector<double>      fmap;
        std::vector<int>         fmapShape;
        std::vector<WornMadeCap> chain;
        double                   apex = 0.0;
        bool                     apexOk = false;
        if (shellOn) {

            zLo = static_cast<int>(std::floor(z0));
            zHi = static_cast<int>(std::floor(z1 + 1.0));
            nz  = zHi - zLo + 1;
            if (nz <= 0 || nz > 400) a_out.shellWhy = 4;
            else {
                zsLo = static_cast<int>(z0);
                zsHi = static_cast<int>(z1);
                fmap.assign(static_cast<size_t>(nz * nx), nan);
                std::vector<int> fsh(static_cast<size_t>(nz * nx), -1);
                {
                    std::vector<double> g(static_cast<size_t>(nz * nx)), f(static_cast<size_t>(nz * nx)), f2(static_cast<size_t>(nz * nx));
                    for (int s = 0; s < ns; ++s) {
                        const WornShapeIn& sh = a_shapes[static_cast<size_t>(s)];
                        if (!sh.pts || (sh.skin && !a_skinMode)) continue;
                        std::fill(g.begin(), g.end(), nan);
                        bool any = false;
                        for (const auto& q : *sh.pts) {
                            const double qx = q[0], qy = q[1], qz = q[2];
                            if (!(qy > 0.0) || !(z0 <= qz && qz < z1 + 1.0)) continue;
                            const int col = static_cast<int>(std::nearbyint(qx));
                            if (std::abs(col) > kWornCols) continue;
                            const int zb = static_cast<int>(std::floor(qz));
                            if (!in(zb)) continue;
                            double& v = g[at(zb, col)];
                            if (!(v == v) || qy > v) v = qy;
                            any = true;
                        }
                        if (!any) continue;
                        f = g;
                        for (int z = zsLo; z <= zsHi; ++z) {
                            if (!in(z)) continue;
                            for (int xx = -kWornCols; xx <= kWornCols; ++xx) {
                                if (f[at(z, xx)] == f[at(z, xx)]) continue;
                                int L = 99, R = 99;
                                for (int c = xx - 1; c >= xx - 3 && L == 99; --c)
                                    if (c >= -kWornCols && g[at(z, c)] == g[at(z, c)]) L = c;
                                for (int c = xx + 1; c <= xx + 3 && R == 99; ++c)
                                    if (c <= kWornCols && g[at(z, c)] == g[at(z, c)]) R = c;
                                if (L != 99 && R != 99) f[at(z, xx)] = g[at(z, L)] + (g[at(z, R)] - g[at(z, L)]) * (xx - L) / static_cast<double>(R - L);
                            }
                        }
                        f2 = f;
                        for (int z = zsLo; z <= zsHi; ++z) {
                            if (!in(z)) continue;
                            for (int xx = -kWornCols; xx <= kWornCols; ++xx)
                                if (!(f[at(z, xx)] == f[at(z, xx)]) && in(z - 1) && in(z + 1) && f[at(z - 1, xx)] == f[at(z - 1, xx)] && f[at(z + 1, xx)] == f[at(z + 1, xx)])
                                    f2[at(z, xx)] = 0.5 * (f[at(z - 1, xx)] + f[at(z + 1, xx)]);
                        }
                        for (size_t i = 0; i < f2.size(); ++i)
                            if (f2[i] == f2[i] && (!(fmap[i] == fmap[i]) || f2[i] > fmap[i])) {
                                fmap[i] = f2[i];
                                fsh[i]  = s;
                            }
                    }
                }

                int nB = 0, nS = 0;
                {
                    std::vector<double> dv;
                    for (int z = zsLo; z <= zsHi; ++z) {
                        if (!in(z) || !(fmap[at(z, 0)] == fmap[at(z, 0)])) continue;
                        double side = -1e30;
                        for (int xx = 2; xx <= 6; ++xx)
                            for (int sx : { -xx, xx })
                                if (fmap[at(z, sx)] == fmap[at(z, sx)]) side = (std::max)(side, fmap[at(z, sx)]);
                        if (side > -1e29) dv.push_back(fmap[at(z, 0)] - side);
                        int    cupL = 0, cupR = 0;
                        double yL = -1e30, yR = -1e30;
                        for (int xx = 2; xx <= 6; ++xx) {
                            const double vl = fmap[at(z, -xx)], vr = fmap[at(z, xx)];
                            if (vl == vl && vl > yL) { yL = vl; cupL = -xx; }
                            if (vr == vr && vr > yR) { yR = vr; cupR = xx; }
                        }
                        if (cupL != 0 && cupR != 0) {
                            ++nB;
                            const int s0 = fsh[at(z, 0)];
                            if (s0 >= 0 && fsh[at(z, cupL)] == s0 && fsh[at(z, cupR)] == s0) ++nS;
                        }
                    }
                    if (!dv.empty()) {
                        a_out.bridgeOk = true;
                        a_out.bridge   = static_cast<float>(Qt(dv, 0.5));
                    }
                }
                a_out.f6Bands = nB;
                a_out.f6Same  = nS;
                fmapShape     = fsh;

                bool open = false;
                if (a_f6 >= 1) {
                    if (a_grooveU > 0.f) {
                        a_out.f6Groove = a_grooveU;
                        open           = a_out.bridgeOk && -a_out.bridge > a_grooveU;
                    } else
                        open = nB > 0 && 2 * nS < nB;
                }
                if (open) a_out.shellWhy = 5;
                else {

                    std::vector<std::pair<double, double>> col;
                    for (int z = zLo; z <= zHi; ++z)
                        if (fmap[at(z, 0)] == fmap[at(z, 0)]) col.push_back({ z + 0.5, fmap[at(z, 0)] });
                    if (col.size() < 4) a_out.shellWhy = 4;
                    else {
                        size_t ai = 0;
                        for (size_t i = 1; i < col.size(); ++i)
                            if (col[i].second > col[ai].second) ai = i;
                        apex             = col[ai].first;
                        apexOk           = true;
                        a_out.apexZ      = static_cast<float>(apex);
                        a_out.chainApexY = static_cast<float>(col[ai].second);
                        for (int half = 0; half < 2; ++half) {
                            std::vector<std::pair<double, double>> seg;
                            for (const auto& c : col)
                                if (half == 0 ? c.first <= apex : c.first >= apex) seg.push_back(c);
                            if (seg.size() < 2) continue;
                            const double n = static_cast<double>(seg.size());
                            double mz = 0.0, my = 0.0;
                            for (const auto& c : seg) { mz += c.first; my += c.second; }
                            mz /= n;
                            my /= n;
                            double sxx = 0.0, sxy = 0.0;
                            for (const auto& c : seg) {
                                sxx += (c.first - mz) * (c.first - mz);
                                sxy += (c.first - mz) * (c.second - my);
                            }
                            const double k = sxx > 1e-9 ? sxy / sxx : 0.0;
                            std::vector<double> res;
                            for (const auto& c : seg) res.push_back(c.second - (my + k * (c.first - mz)));
                            const double lift = Qt(res, 0.75);
                            auto         line = [&](double z) { return my + k * (z - mz) + lift; };
                            const double za = seg.front().first, zb = seg.back().first;
                            WornMadeCap  cc;
                            cc.a[0] = 0.f; cc.a[1] = static_cast<float>(line(za) - bustR); cc.a[2] = static_cast<float>(za);
                            cc.b[0] = 0.f; cc.b[1] = static_cast<float>(line(zb) - bustR); cc.b[2] = static_cast<float>(zb);
                            cc.r     = static_cast<float>(bustR);

                            double zTop = zb;
                            if (half == 1 && a_out.topDrop > 0.f && zb > za && std::isfinite(cc.b[1])) {
                                const double f = (std::min)(static_cast<double>(a_out.topDrop) / (zb - za), 1.0);
                                a_out.chainTopZ0 = static_cast<float>(zb);
                                a_out.topBall0   = static_cast<float>(zb + bustR);
                                for (int j = 0; j < 3; ++j) cc.b[j] = static_cast<float>(cc.b[j] + (cc.a[j] - cc.b[j]) * f);
                                zTop             = cc.b[2];
                                a_out.chainTopZ  = cc.b[2];
                                a_out.topBall    = static_cast<float>(cc.b[2] + bustR);
                                a_out.topDropped = true;
                            }
                            cc.valid = std::isfinite(cc.a[1]) && std::isfinite(cc.b[1]) && bustR > 0.0;
                            if (!cc.valid) continue;
                            if (chain.empty()) a_out.chainY0 = static_cast<float>(line(za));
                            a_out.chainY1 = static_cast<float>(line(zTop));
                            chain.push_back(cc);
                            WornShellFt sf;
                            sf.lean  = static_cast<float>(k);
                            sf.bulge = static_cast<float>(bustR * (std::sqrt(1.0 + k * k) - 1.0));
                            sf.lift  = static_cast<float>(lift);
                            a_out.shellFt.push_back(sf);
                        }
                        a_out.chainN = static_cast<int>(chain.size());
                        a_out.shell  = chain;
                    }
                }
            }
        }
        const bool frontToShell = shellOn && a_out.shellWhy == 0;

        auto ftBody = [](int a_body) { return a_body >= 1 && a_body <= 3; };
        bool anyFt  = false;
        for (const Tgt& t : tg) anyFt = anyFt || ftBody(t.body);
        if (anyFt) a_out.ft.assign(static_cast<size_t>(kWornBodyN * kMaxFit), WornFtNote{});
        std::vector<std::vector<V>> ftArm(tg.size()), ftBare(tg.size());

        for (Tgt& t : tg) {
            const bool ftOn = ftBody(t.body);
            t.uni.assign(static_cast<size_t>(t.n), nan);
            t.uniShape.assign(static_cast<size_t>(t.n), -1);
            for (int s = 0; s < ns; ++s) {
                if (t.per[static_cast<size_t>(s)].empty()) continue;
                const std::vector<double> f = Fill(t, t.per[static_cast<size_t>(s)]);
                for (int c = 0; c < t.n; ++c) {
                    const double v = f[static_cast<size_t>(c)];
                    if (v == v && (!(t.uni[static_cast<size_t>(c)] == t.uni[static_cast<size_t>(c)]) || v > t.uni[static_cast<size_t>(c)])) {
                        t.uni[static_cast<size_t>(c)]      = v;
                        t.uniShape[static_cast<size_t>(c)] = s;
                    }
                }
            }
            t.exposed.assign(static_cast<size_t>(t.n), 0);
            for (int c = 0; c < t.n; ++c) {
                V p, d;
                CellDir(t, c, p, d);
                bool ex = true;
                for (int j = 0; j < nc && ex; ++j)
                    if (j != t.ci && SegDist(p, ca[static_cast<size_t>(j)], cb[static_cast<size_t>(j)]) - cr[static_cast<size_t>(j)] < 0.0) ex = false;
                t.exposed[static_cast<size_t>(c)] = ex ? 1 : 0;
            }
            WornMadeNote& nt = a_out.note[t.body][t.cap];
            nt.r0 = static_cast<float>(t.r);
            nt.r  = static_cast<float>(t.r);

            const double cos35 = std::cos(35.0 * kDeg);
            std::vector<V>      pts;
            std::vector<double> stands;
            std::vector<int>    won(static_cast<size_t>(ns), 0);
            std::vector<V>      bases, ptsF;
            std::vector<char>   isArm, isArmF;
            for (int c = 0; c < t.n; ++c) {
                if (!t.exposed[static_cast<size_t>(c)]) continue;
                V p, d;
                CellDir(t, c, p, d);
                if (frontToShell && (t.kind == kWkRib || t.kind == kWkGirdle) && z0 <= p.z && p.z <= z1 && d.y > cos35 && std::abs(p.x) < 9.0) {
                    if (ftOn) {
                        const double uf = t.uni[static_cast<size_t>(c)];
                        const V      bf = Sub(p, Mul(d, 0.5));
                        ptsF.push_back(uf == uf ? Add(bf, Mul(d, (std::max)(0.0, uf))) : bf);
                        isArmF.push_back(uf == uf ? 1 : 0);
                    }
                    continue;
                }
                const V      base = Sub(p, Mul(d, 0.5));
                const double u    = t.uni[static_cast<size_t>(c)];
                double       st   = 0.0;
                if (u == u) {
                    st = (std::max)(0.0, u);
                    ++won[static_cast<size_t>(t.uniShape[static_cast<size_t>(c)])];
                    ++nt.armour;
                    stands.push_back(st);
                } else
                    ++nt.bare;
                pts.push_back(Add(base, Mul(d, st)));
                if (ftOn) {
                    bases.push_back(base);
                    isArm.push_back(u == u ? 1 : 0);
                }
                if (const int e = CapEnd(t, c); e >= 0) {
                    ++nt.capExp[e];
                    if (u == u) ++nt.capArm[e];
                }
            }
            for (int e = 0; e < 2; ++e)
                for (int s = 0; s < ns; ++s) {
                    const int n = capShapeN[static_cast<size_t>(&t - tg.data())][static_cast<size_t>(e * ns + s)];
                    if (n > nt.capTopN[e]) {
                        nt.capTopN[e] = n;
                        nt.capTop[e]  = s;
                    }
                }
            nt.exposed = static_cast<int>(pts.size());
            for (int k = 0; k < 3; ++k) {
                int best = -1;
                for (int s = 0; s < ns; ++s)
                    if (won[static_cast<size_t>(s)] > 0 && (best < 0 || won[static_cast<size_t>(s)] > won[static_cast<size_t>(best)])) best = s;
                if (best < 0) break;
                nt.top[k]  = best;
                nt.topN[k] = won[static_cast<size_t>(best)];
                won[static_cast<size_t>(best)] = 0;
            }
            nt.stand50 = static_cast<float>(Qt(stands, 0.5));
            nt.stand90 = static_cast<float>(Qt(stands, 0.9));
            if (pts.empty() || !nt.armour) continue;

            std::vector<double> dist(pts.size()), distF(ptsF.size());
            const bool rowT = t.kind == kWkBustR || t.kind == kWkBustL;
            auto geom = [&t](const double v[4], V& a, V& b) {
                a = Add(Add(t.a, Mul(t.e1, v[0])), Add(Mul(t.e2, v[1]), Mul(t.u, -v[2])));
                b = Add(Add(t.b, Mul(t.e1, v[0])), Add(Mul(t.e2, v[1]), Mul(t.u, v[3])));
            };
            auto geomR = [&](int a_rule, const double v[4], V& a, V& b) {
                if (a_rule == 1 && rowT) {
                    const V s = Add(Add(Mul(t.e1, v[0]), Mul(t.e2, v[1])), Mul(t.u, v[2]));
                    a = Add(t.a, s);
                    b = Add(t.b, s);
                } else
                    geom(v, a, b);
            };
            auto bestR = [&](int a_rule, const double v[4], double& a_cost) {
                V a, b;
                geomR(a_rule, v, a, b);
                for (size_t i = 0; i < pts.size(); ++i) dist[i] = SegDist(pts[i], a, b);
                if (a_rule == 0) return BestR(dist, ws, t.r + std::hypot(v[0], v[1]), a_cost);
                double lo = t.r;
                for (const V& q : bases) lo = (std::max)(lo, SegDist(q, a, b));
                for (size_t i = 0; i < ptsF.size(); ++i) distF[i] = SegDist(ptsF[i], a, b);
                return BestR2(dist, distF, ws, lo, a_cost);
            };
            auto search = [&](int a_rule, double* x, double& curR, double* a_gain) {
                const bool tr      = a_rule == 1 && rowT;
                const int  nk      = tr ? 3 : 4;
                double     curCost = 0.0;
                curR               = bestR(a_rule, x, curCost);
                for (int rnd = 0; rnd < 3; ++rnd)
                    for (int k = 0; k < nk; ++k)
                        for (int j = -6; j <= 6; ++j) {
                            if (j == 0) continue;
                            double v[4] = { x[0], x[1], x[2], x[3] };
                            v[k] = x[k] + j * 0.5 / (rnd + 1);
                            if (k >= 2 && v[k] < 0.0 && !tr) continue;
                            double       c = 0.0;
                            const double r = bestR(a_rule, v, c);
                            const double gate = a_stepRule ? curCost - kStepGainRel * std::abs(curCost) : curCost;
                            if (c < gate) {
                                if (k >= 2 && !tr) {
                                    const double gn = std::abs(curCost) > 0.0 ? (curCost - c) / std::abs(curCost) : 0.0;
                                    if (a_gain[k - 2] < 0.0 || gn < a_gain[k - 2]) a_gain[k - 2] = gn;
                                }
                                curCost = c;
                                curR    = r;
                                std::memcpy(x, v, 4 * sizeof(double));
                            }
                        }
            };
            double xs[2][4] = {}, rs[2] = { 0.0, 0.0 };
            double gains[2][2] = { { -1.0, -1.0 }, { -1.0, -1.0 } };
            for (int rule = 0; rule < (ftOn ? 2 : 1); ++rule) search(rule, xs[rule], rs[rule], gains[rule]);
            int use = (ftOn && a_fwd >= 1) ? 1 : 0;
            if (ftOn) {
                WornFtNote& f = a_out.ft[WornFtAt(t.body, t.cap)];
                f.tried       = true;
                f.r0          = static_cast<float>(t.r);
                for (size_t i = 0; i < isArm.size(); ++i) (isArm[i] ? f.nArm : f.nBare) += 1;
                f.nFront = static_cast<int>(ptsF.size());
                for (int rule = 0; rule < 2; ++rule) {
                    V a = t.a, b = t.b;
                    double R = t.r;
                    const double mv = (rule == 1 && rowT) ? std::sqrt(xs[rule][0] * xs[rule][0] + xs[rule][1] * xs[rule][1] + xs[rule][2] * xs[rule][2])
                                                          : std::hypot(xs[rule][0], xs[rule][1]);
                    f.walked[rule] = mv > static_cast<double>(a_reach);
                    if (!f.walked[rule]) { geomR(rule, xs[rule], a, b); R = rs[rule]; }
                    f.placed[rule] = !f.walked[rule] && std::isfinite(R) && R > 0.0 && std::isfinite(a.x + a.y + a.z + b.x + b.y + b.z);
                    f.a[rule][0] = static_cast<float>(a.x); f.a[rule][1] = static_cast<float>(a.y); f.a[rule][2] = static_cast<float>(a.z);
                    f.b[rule][0] = static_cast<float>(b.x); f.b[rule][1] = static_cast<float>(b.y); f.b[rule][2] = static_cast<float>(b.z);
                    f.r[rule]      = static_cast<float>(R);
                    f.sh[rule][0]  = static_cast<float>(xs[rule][0]); f.sh[rule][1] = static_cast<float>(xs[rule][1]);
                    f.ext[rule][0] = static_cast<float>(xs[rule][2]); f.ext[rule][1] = static_cast<float>(xs[rule][3]);
                    std::vector<double> ga, gb, gf;
                    for (size_t i = 0; i < pts.size(); ++i) (isArm[i] ? ga : gb).push_back(R - SegDist(isArm[i] ? pts[i] : bases[i], a, b));
                    for (const V& q : ptsF) gf.push_back(R - SegDist(q, a, b));
                    f.gA[rule][0] = static_cast<float>(Qt(ga, 0.1)); f.gA[rule][1] = static_cast<float>(Qt(ga, 0.5)); f.gA[rule][2] = static_cast<float>(Qt(ga, 0.9));
                    f.gA[rule][3] = ga.empty() ? 0.f : static_cast<float>(*std::max_element(ga.begin(), ga.end()));
                    f.gB[rule][0] = static_cast<float>(Qt(gb, 0.1)); f.gB[rule][1] = static_cast<float>(Qt(gb, 0.5));
                    f.gF[rule][0] = static_cast<float>(Qt(gf, 0.5)); f.gF[rule][1] = static_cast<float>(Qt(gf, 0.9));
                    f.gF[rule][2] = gf.empty() ? 0.f : static_cast<float>(*std::max_element(gf.begin(), gf.end()));
                }
                const size_t ti = static_cast<size_t>(&t - tg.data());
                for (size_t i = 0; i < pts.size(); ++i) (isArm[i] ? ftArm[ti] : ftBare[ti]).push_back(isArm[i] ? pts[i] : bases[i]);
                if (use == 1 && !f.placed[1] && !f.walked[1]) { use = 0; f.why = 1; }
            }
            double* x    = xs[use];
            double  curR = rs[use];
            nt.capGain[0] = gains[use][0];
            nt.capGain[1] = gains[use][1];

            const bool movedRow = use == 1 && rowT;
            if ((movedRow ? std::sqrt(x[0] * x[0] + x[1] * x[1] + x[2] * x[2]) : std::hypot(x[0], x[1])) > static_cast<double>(a_reach)) {
                nt.walked = true;
                nt.walkR  = static_cast<float>(curR);
                nt.shift1 = static_cast<float>(x[0]);
                nt.shift2 = static_cast<float>(x[1]);
                continue;
            }

            const bool shareRow = a_caps[static_cast<size_t>(t.ci)].share != 0;
            nt.shareRow         = shareRow;
            double xg[4]        = { x[0], x[1], x[2], x[3] };
            if (shareRow && a_growShare < 1.f) {
                const double g = a_growShare > 0.f ? static_cast<double>(a_growShare) : 0.0;
                nt.share    = static_cast<float>(g);
                nt.fullR    = static_cast<float>(curR);
                nt.fullSh1  = static_cast<float>(x[0]);
                nt.fullSh2  = static_cast<float>(x[1]);
                nt.fullExtA = movedRow ? 0.f : static_cast<float>(x[2]);
                nt.fullExtB = movedRow ? 0.f : static_cast<float>(x[3]);
                for (double& v : xg) v *= g;
                curR = t.r + g * (curR - t.r);
                x    = xg;
            }
            V a, b;
            geomR(use, x, a, b);
            WornMadeCap& m = a_out.cap[t.body][t.cap];
            m.a[0] = static_cast<float>(a.x); m.a[1] = static_cast<float>(a.y); m.a[2] = static_cast<float>(a.z);
            m.b[0] = static_cast<float>(b.x); m.b[1] = static_cast<float>(b.y); m.b[2] = static_cast<float>(b.z);
            m.r     = static_cast<float>(curR);
            m.valid = std::isfinite(curR) && curR > 0.0 && std::isfinite(a.x + a.y + a.z + b.x + b.y + b.z);
            nt.placed = m.valid;
            nt.r      = m.r;
            nt.shift1 = static_cast<float>(x[0]);
            nt.shift2 = static_cast<float>(x[1]);
            nt.extA   = movedRow ? 0.f : static_cast<float>(x[2]);
            nt.extB   = movedRow ? 0.f : static_cast<float>(x[3]);
            std::vector<double> fs(pts.size());
            for (size_t i = 0; i < pts.size(); ++i) fs[i] = curR - SegDist(pts[i], a, b);
            nt.fs10 = static_cast<float>(Qt(fs, 0.1));
            nt.fs50 = static_cast<float>(Qt(fs, 0.5));
            nt.fs90 = static_cast<float>(Qt(fs, 0.9));
        }

        if (anyFt)
            for (const std::uint8_t want : { static_cast<std::uint8_t>(kWkBustR), static_cast<std::uint8_t>(kWkBustL) }) {
                double f = 1.0, ctr[3] = { 0.0, 0.0, 0.0 };
                int    nRows = 0;
                for (const Tgt& t : tg) {
                    if (t.body != 1 || t.kind != want) continue;
                    const WornFtNote& fn = a_out.ft[WornFtAt(1, t.cap)];
                    if (fn.tried && fn.placed[0] && fn.r0 > 0.f) f = (std::max)(f, static_cast<double>(fn.r[0]) / fn.r0);
                    ctr[0] += 0.5 * (t.a.x + t.b.x); ctr[1] += 0.5 * (t.a.y + t.b.y); ctr[2] += 0.5 * (t.a.z + t.b.z);
                    ++nRows;
                }
                if (!nRows) continue;
                const V c{ ctr[0] / nRows, ctr[1] / nRows, ctr[2] / nRows };
                for (const Tgt& t : tg) {
                    if (t.body != 1 || t.kind != want) continue;
                    WornFtNote& fn = a_out.ft[WornFtAt(1, t.cap)];
                    fn.f53         = static_cast<float>(f);
                    const V      a = Add(c, Mul(Sub(t.a, c), f)), b = Add(c, Mul(Sub(t.b, c), f));
                    const double R = t.r * f;
                    const size_t ti = static_cast<size_t>(&t - tg.data());
                    std::vector<double> ga, gb;
                    for (const V& q : ftArm[ti]) ga.push_back(R - SegDist(q, a, b));
                    for (const V& q : ftBare[ti]) gb.push_back(R - SegDist(q, a, b));
                    fn.gA[2][0] = static_cast<float>(Qt(ga, 0.1)); fn.gA[2][1] = static_cast<float>(Qt(ga, 0.5)); fn.gA[2][2] = static_cast<float>(Qt(ga, 0.9));
                    fn.gA[2][3] = ga.empty() ? 0.f : static_cast<float>(*std::max_element(ga.begin(), ga.end()));
                    fn.gB[2][0] = static_cast<float>(Qt(gb, 0.1)); fn.gB[2][1] = static_cast<float>(Qt(gb, 0.5));
                }
            }

        constexpr int kA1Cols = 15;
        const int     ax      = 2 * kA1Cols + 1;
        const double  apexA1  = apexOk ? apex : z0;
        int           wLo = 0, wHi = -1;
        std::vector<double> wmap;
        std::vector<int>    wsh;
        std::vector<double> wvx, wvz;
        auto wat = [&](int z, int x) { return static_cast<size_t>((z - wLo) * ax + (x + kA1Cols)); };
        auto win = [&](int z) { return z >= wLo && z <= wHi; };
        if (!fmap.empty()) {
            wLo = static_cast<int>(std::floor((std::min)(static_cast<double>(z0) - 2.0, apexA1 - 7.0)));
            wHi = static_cast<int>(std::floor((std::max)(static_cast<double>(z1) + 3.0, apexA1 + 15.0)));
            const int wn = wHi - wLo + 1;
            if (wn > 0 && wn <= 400) {
                wmap.assign(static_cast<size_t>(wn * ax), nan);
                wsh.assign(static_cast<size_t>(wn * ax), -1);
                wvx.assign(wmap.size(), nan);
                wvz.assign(wmap.size(), nan);
                std::vector<double> g(wmap.size()), f, f2, gx(wmap.size()), gz(wmap.size());
                for (int s = 0; s < ns; ++s) {
                    const WornShapeIn& sh = a_shapes[static_cast<size_t>(s)];
                    if (!sh.pts || (sh.skin && !a_skinMode)) continue;
                    std::fill(g.begin(), g.end(), nan);
                    bool any = false;
                    for (const auto& q : *sh.pts) {
                        const double qx = q[0], qy = q[1], qz = q[2];
                        if (!(qy > 0.0) || !(wLo <= qz && qz < wHi + 1.0)) continue;
                        const int col = static_cast<int>(std::nearbyint(qx));
                        if (std::abs(col) > kA1Cols) continue;
                        const int zb = static_cast<int>(std::floor(qz));
                        if (!win(zb)) continue;
                        double& v = g[wat(zb, col)];
                        if (!(v == v) || qy > v) { v = qy; gx[wat(zb, col)] = qx; gz[wat(zb, col)] = qz; }
                        any = true;
                    }
                    if (!any) continue;
                    f = g;
                    for (int z = wLo; z <= wHi; ++z)
                        for (int xx = -kA1Cols; xx <= kA1Cols; ++xx) {
                            if (f[wat(z, xx)] == f[wat(z, xx)]) continue;
                            int L = 99, R = 99;
                            for (int c = xx - 1; c >= xx - 3 && L == 99; --c)
                                if (c >= -kA1Cols && g[wat(z, c)] == g[wat(z, c)]) L = c;
                            for (int c = xx + 1; c <= xx + 3 && R == 99; ++c)
                                if (c <= kA1Cols && g[wat(z, c)] == g[wat(z, c)]) R = c;
                            if (L != 99 && R != 99) f[wat(z, xx)] = g[wat(z, L)] + (g[wat(z, R)] - g[wat(z, L)]) * (xx - L) / static_cast<double>(R - L);
                        }
                    f2 = f;
                    for (int z = wLo; z <= wHi; ++z)
                        for (int xx = -kA1Cols; xx <= kA1Cols; ++xx)
                            if (!(f[wat(z, xx)] == f[wat(z, xx)]) && win(z - 1) && win(z + 1) && f[wat(z - 1, xx)] == f[wat(z - 1, xx)] &&
                                f[wat(z + 1, xx)] == f[wat(z + 1, xx)])
                                f2[wat(z, xx)] = 0.5 * (f[wat(z - 1, xx)] + f[wat(z + 1, xx)]);
                    for (size_t i = 0; i < f2.size(); ++i)
                        if (f2[i] == f2[i] && (!(wmap[i] == wmap[i]) || f2[i] > wmap[i])) {
                            wmap[i] = f2[i];
                            wsh[i]  = s;
                            const bool isV = g[i] == g[i] && f2[i] == g[i];
                            wvx[i] = isV ? gx[i] : nan;
                            wvz[i] = isV ? gz[i] : nan;
                        }
                }
            } else
                wHi = wLo - 1;
        }

        auto shellFwd = [&](size_t i0, size_t i1, bool a_apply) {
            if (wmap.empty() || i0 >= i1) return;
            if (a_out.shellFt.size() < a_out.shell.size()) a_out.shellFt.resize(a_out.shell.size());
            std::vector<V>      ka, kb;
            std::vector<double> kr;
            std::vector<int>    ks;
            for (int i = 0; i < nc; ++i) {
                const WornCap& c = a_caps[static_cast<size_t>(i)];
                if (c.body == -1) continue;
                const WornMadeCap* mc = (c.body >= 0 && c.body < kWornBodyN && c.cap >= 0 && c.cap < kMaxFit && tgOf[static_cast<size_t>(i)] >= 0 &&
                                         a_out.cap[c.body][c.cap].valid) ? &a_out.cap[c.body][c.cap] : nullptr;
                ka.push_back(mc ? Of(mc->a) : ca[static_cast<size_t>(i)]);
                kb.push_back(mc ? Of(mc->b) : cb[static_cast<size_t>(i)]);
                kr.push_back(mc ? static_cast<double>(mc->r) : cr[static_cast<size_t>(i)]);
                ks.push_back(-1);
            }
            for (size_t i = 0; i < a_out.shell.size(); ++i) {
                if (!a_out.shell[i].valid) continue;
                ka.push_back(Of(a_out.shell[i].a));
                kb.push_back(Of(a_out.shell[i].b));
                kr.push_back(a_out.shell[i].r);
                ks.push_back(static_cast<int>(i));
            }
            std::vector<std::vector<std::pair<double, double>>> cells(a_out.shell.size());
            for (int z = wLo; z <= wHi; ++z)
                for (int xx = -kA1Cols; xx <= kA1Cols; ++xx) {
                    const double y = wmap[wat(z, xx)];
                    if (!(y == y)) continue;
                    double top = -std::numeric_limits<double>::infinity();
                    int    who = -1;
                    for (size_t k = 0; k < ka.size(); ++k) {
                        const double tt = TopY(ka[k], kb[k], kr[k], xx, z + 0.5);
                        if (tt > top) { top = tt; who = static_cast<int>(k); }
                    }
                    if (who < 0 || !std::isfinite(top)) continue;
                    const int si = ks[static_cast<size_t>(who)];
                    if (si < static_cast<int>(i0) || si >= static_cast<int>(i1)) continue;
                    cells[static_cast<size_t>(si)].push_back({ y, top });
                }
            const int M = static_cast<int>(std::lround(static_cast<double>(a_reach) / 0.1));
            for (size_t i = i0; i < i1; ++i) {
                WornShellFt& sf = a_out.shellFt[i];
                const auto&  cl = cells[i];
                sf.n            = static_cast<int>(cl.size());
                if (cl.empty()) { sf.why = 1; continue; }
                std::vector<double> g;
                for (const auto& p : cl) g.push_back(p.second - p.first);
                sf.g0[0] = static_cast<float>(Qt(g, 0.5)); sf.g0[1] = static_cast<float>(Qt(g, 0.9));
                sf.g0[2] = static_cast<float>(*std::max_element(g.begin(), g.end()));
                double bestC = 0.0, bestT = 0.0;
                int    bestM = -M;
                for (int m = -M; m <= M; ++m) {
                    const double tt = 0.1 * m;
                    double       c  = 0.0;
                    for (const auto& p : cl) {
                        const double e = p.first - (p.second + tt);
                        c += (e > 0.0 ? ws : 1.0) * e * e;
                    }
                    if (m == -M || c < bestC) { bestC = c; bestT = tt; bestM = m; }
                }
                sf.dy = static_cast<float>(bestT);
                if (!std::isfinite(bestC)) { sf.why = 3; continue; }
                if (bestM == -M || bestM == M) { sf.why = 2; continue; }
                for (double& v : g) v += bestT;
                sf.g1[0] = static_cast<float>(Qt(g, 0.5)); sf.g1[1] = static_cast<float>(Qt(g, 0.9));
                sf.g1[2] = static_cast<float>(*std::max_element(g.begin(), g.end()));
                if (a_apply) {
                    a_out.shell[i].a[1] += static_cast<float>(bestT);
                    a_out.shell[i].b[1] += static_cast<float>(bestT);
                    if (i < chain.size()) { chain[i].a[1] += static_cast<float>(bestT); chain[i].b[1] += static_cast<float>(bestT); }
                    sf.applied = true;
                }
            }
        };
        shellFwd(0, a_out.shell.size(), a_fwd >= 1);

        a_out.plateLevel = a_plate;
        auto plateStep = [&]() {
        a_out.plateWhy = 2;
        if (!frontToShell) return;

        if (a_wearer) { a_out.plateWhy = 1; return; }
        if (a_plate == 0) { a_out.plateWhy = 5; return; }
        struct PC { double x, y, z, rf; };
        std::vector<PC> pc;
        std::vector<V>  ra, rb;
        std::vector<double> rr;
        for (int i = 0; i < nc; ++i) {
            const WornCap& c = a_caps[static_cast<size_t>(i)];
            if (c.body == -1) continue;
            const WornMadeCap* m = (c.body >= 0 && c.body < kWornBodyN && c.cap >= 0 && c.cap < kMaxFit && tgOf[static_cast<size_t>(i)] >= 0 &&
                                    a_out.cap[c.body][c.cap].valid) ? &a_out.cap[c.body][c.cap] : nullptr;
            ra.push_back(m ? Of(m->a) : ca[static_cast<size_t>(i)]);
            rb.push_back(m ? Of(m->b) : cb[static_cast<size_t>(i)]);
            rr.push_back(m ? static_cast<double>(m->r) : cr[static_cast<size_t>(i)]);
        }
        for (const auto& c : chain) {
            ra.push_back(Of(c.a));
            rb.push_back(Of(c.b));
            rr.push_back(c.r);
        }
        for (int z = zLo; z <= zHi; ++z)
            for (int xx = -9; xx <= 9; ++xx) {
                const double y = fmap[at(z, xx)];
                if (!(y == y) || !(z + 0.5 >= apex)) continue;
                double top = -std::numeric_limits<double>::infinity();
                for (size_t i = 0; i < ra.size(); ++i) top = (std::max)(top, TopY(ra[i], rb[i], rr[i], xx, z + 0.5));
                pc.push_back({ static_cast<double>(xx), y, z + 0.5, std::isfinite(top) ? top : nan });
            }
        if (pc.size() < 6) { a_out.plateWhy = 3; return; }
        auto loss = [&](const std::vector<double>* s, double yc) {
            double tot = 0.0;
            for (size_t i = 0; i < pc.size(); ++i) {
                const double rf = pc[i].rf;
                double       fr;
                const double sv = s ? (*s)[i] : nan;
                if (!(sv == sv)) fr = rf;
                else {
                    const double fv = yc + sv;
                    fr = (rf == rf && rf > fv) ? rf : fv;
                }
                if (!(fr == fr)) fr = -50.0;
                const double e = pc[i].y - fr;
                tot += (e > 0.0 ? ws : 1.0) * e * e;
            }
            return tot;
        };
        double best = loss(nullptr, 0.0), ym = -1e30;
        bool   got  = false;
        for (const auto& c : pc) ym = (std::max)(ym, c.y);
        std::vector<double> sq(pc.size());
        if (a_plate != 2)
        for (int iR = 0; iR <= 10; ++iR) {
            const double R = 2.0 + 0.5 * iR;
            for (int ih = 0; ih <= 8; ++ih) {
                const double h = 1.0 * ih;
                for (int iz = 0; iz <= 16; ++iz) {
                    const double zc = apex + 0.5 * iz;
                    for (size_t i = 0; i < pc.size(); ++i) {
                        const double dx = (std::max)(0.0, std::abs(pc[i].x) - h), dz = pc[i].z - zc, rem = R * R - dx * dx - dz * dz;
                        sq[i] = rem < 0.0 ? nan : std::sqrt(rem);
                    }
                    for (int iy = -8; iy <= 4; ++iy) {
                        const double yc = ym - R + 0.25 * iy;
                        const double tot = loss(&sq, yc);
                        if (tot < best) {
                            best           = tot;
                            got            = true;
                            a_out.plateR   = static_cast<float>(R);
                            a_out.plateH   = static_cast<float>(h);
                            a_out.plateZc  = static_cast<float>(zc);
                            a_out.plateYc  = static_cast<float>(yc);
                        }
                    }
                }
            }
        }
        else {

            struct WCell { double x, z, y, rf; bool in; };
            std::vector<WCell> wc;
            wc.reserve(wmap.size());
            for (int z = wLo; z <= wHi; ++z)
                for (int xx = -kA1Cols; xx <= kA1Cols; ++xx) {
                    const size_t wi = wat(z, xx);
                    if (!(wmap[wi] == wmap[wi])) continue;
                    const bool   isV = wvx[wi] == wvx[wi];
                    const double px = isV ? wvx[wi] : static_cast<double>(xx), pz = isV ? wvz[wi] : z + 0.5;
                    double top = -std::numeric_limits<double>::infinity();
                    for (size_t i = 0; i < ra.size(); ++i) top = (std::max)(top, TopY(ra[i], rb[i], rr[i], px, pz));
                    const bool in = std::abs(xx) <= 9 && z + 0.5 >= apex && z >= zLo && z <= zHi;
                    if (!in && !std::isfinite(top)) continue;
                    wc.push_back({ px, pz, wmap[wi], std::isfinite(top) ? top : nan, in });
                }
            auto lossW = [&](const std::vector<double>* a_pv) {
                double tot = 0.0;
                for (size_t i = 0; i < wc.size(); ++i) {
                    const WCell& c  = wc[i];
                    const double rf = c.rf, fv = a_pv ? (*a_pv)[i] : nan;
                    if (c.in) {
                        double fr;
                        if (!(fv == fv)) fr = rf;
                        else fr = (rf == rf && rf > fv) ? rf : fv;
                        if (!(fr == fr)) fr = -50.0;
                        const double e = c.y - fr;
                        tot += (e > 0.0 ? ws : 1.0) * e * e;
                    } else if (fv == fv) {
                        const double t = rf > c.y ? rf : c.y;
                        if (fv > t) tot += (fv - t) * (fv - t);
                    }
                }
                return tot;
            };
            best = lossW(nullptr);
            std::vector<double> sw(wc.size()), pv(wc.size());
            for (int iR = 0; iR <= 10; ++iR) {
                const double R = 2.0 + 0.5 * iR;
                for (int ih = 0; ih <= 8; ++ih) {
                    const double h = 1.0 * ih;
                    for (int iz = 0; iz <= 16; ++iz) {
                        const double zc = apex + 0.5 * iz;
                        for (size_t i = 0; i < wc.size(); ++i) {
                            const double dx = (std::max)(0.0, std::abs(wc[i].x) - h), dz = wc[i].z - zc, rem = R * R - dx * dx - dz * dz;
                            sw[i] = rem < 0.0 ? nan : std::sqrt(rem);
                        }
                        for (int iy = -8; iy <= 4; ++iy) {
                            const double yc = ym - R + 0.25 * iy;
                            for (size_t i = 0; i < wc.size(); ++i) pv[i] = yc + sw[i];
                            const double tot = lossW(&pv);
                            if (tot < best) {
                                best          = tot;
                                got           = true;
                                a_out.plateR  = static_cast<float>(R);
                                a_out.plateH  = static_cast<float>(h);
                                a_out.plateZc = static_cast<float>(zc);
                                a_out.plateYc = static_cast<float>(yc);
                            }
                        }
                    }
                }
            }
            if (got) {
                const double R = a_out.plateR, h = a_out.plateH, zc = a_out.plateZc;
                for (int is = 1; is <= 4; ++is) {
                    const double s = 0.25 * is;
                    for (int iy = -8; iy <= 4; ++iy) {
                        const double yc = ym - R + 0.25 * iy;
                        const V      c0{ 0.0, yc, zc }, cL{ -h, yc - s * h, zc }, cR{ h, yc - s * h, zc };
                        for (size_t i = 0; i < wc.size(); ++i) {
                            const double t = (std::max)(TopY(c0, cL, R, wc[i].x, wc[i].z), TopY(c0, cR, R, wc[i].x, wc[i].z));
                            pv[i] = std::isfinite(t) ? t : nan;
                        }
                        const double tot = lossW(&pv);
                        if (tot < best) {
                            best            = tot;
                            a_out.plateBend = static_cast<float>(s);
                            a_out.plateYc   = static_cast<float>(yc);
                        }
                    }
                }
            }
        }
        if (!got) { a_out.plateWhy = 4; return; }
        a_out.plateWhy = 0;
        WornMadeCap pl;
        const float hh = (std::max)(a_out.plateH, 0.5f * kMinCapLenU);
        pl.a[0] = -hh; pl.a[1] = a_out.plateYc; pl.a[2] = a_out.plateZc;
        pl.b[0] = hh;  pl.b[1] = a_out.plateYc; pl.b[2] = a_out.plateZc;
        pl.r     = a_out.plateR;
        pl.valid = true;
        if (a_out.plateBend > 0.f) {
            for (const float sx : { -1.f, 1.f }) {
                WornMadeCap ph = pl;
                ph.a[0] = 0.f;
                ph.b[0] = sx * hh;
                ph.b[1] = a_out.plateYc - a_out.plateBend * hh;
                a_out.shell.push_back(ph);
            }
            a_out.plateCaps = 2;
        } else {
            a_out.shell.push_back(pl);
            a_out.plateCaps = 1;
        }
        if (a_plate == 2)
            for (int k = 0; k < 3; ++k) {
                const double xk = k == 0 ? 0.0 : (k == 1 ? 6.0 : 10.0);
                double       t  = -std::numeric_limits<double>::infinity();
                for (size_t i = static_cast<size_t>(a_out.chainN); i < a_out.shell.size(); ++i)
                    t = (std::max)(t, TopY(Of(a_out.shell[i].a), Of(a_out.shell[i].b), a_out.shell[i].r, xk, a_out.plateZc));
                a_out.plateFront[k] = std::isfinite(t) ? static_cast<float>(t) : -1e30f;
            }
        };
        plateStep();
        shellFwd(static_cast<size_t>(a_out.chainN), a_out.shell.size(), a_fwd >= 1);

        if (!wmap.empty()) {
            a_out.a1Ok     = true;
            a_out.a1NoApex = !apexOk;
            a_out.a1ZLo    = static_cast<float>(wLo);
            a_out.a1ZHi    = static_cast<float>(wHi);
            std::vector<V>      ka, kb;
            std::vector<double> kr;
            std::vector<int>    kk;
            for (int i = 0; i < nc; ++i) {
                const WornCap& c = a_caps[static_cast<size_t>(i)];
                if (c.body == -1) continue;
                const WornMadeCap* mc = (c.body >= 0 && c.body < kWornBodyN && c.cap >= 0 && c.cap < kMaxFit && tgOf[static_cast<size_t>(i)] >= 0 &&
                                         a_out.cap[c.body][c.cap].valid) ? &a_out.cap[c.body][c.cap] : nullptr;
                ka.push_back(mc ? Of(mc->a) : ca[static_cast<size_t>(i)]);
                kb.push_back(mc ? Of(mc->b) : cb[static_cast<size_t>(i)]);
                kr.push_back(mc ? static_cast<double>(mc->r) : cr[static_cast<size_t>(i)]);
                kk.push_back(c.body == -2 ? 11 : (c.kind < 9 ? static_cast<int>(c.kind) : 0));
            }
            for (size_t i = 0; i < a_out.shell.size(); ++i) {
                const WornMadeCap& c = a_out.shell[i];
                if (!c.valid) continue;
                ka.push_back(Of(c.a));
                kb.push_back(Of(c.b));
                kr.push_back(c.r);
                kk.push_back(static_cast<int>(i) < a_out.chainN ? 9 : 10);
            }
            std::vector<double> zv[12], pf;
            for (int z = wLo; z <= wHi; ++z) {
                const double zm = z + 0.5;
                const int    zz = zm < apexA1 ? 0 : (zm <= z1 ? 1 : 2);
                for (int xx = -kA1Cols; xx <= kA1Cols; ++xx) {
                    const int ux = std::abs(xx), zx = ux <= 2 ? 0 : (ux <= 7 ? 1 : (ux <= 11 ? 2 : 3));
                    double    top = -std::numeric_limits<double>::infinity(), rest = top;
                    int       who = -1;
                    for (size_t k = 0; k < ka.size(); ++k) {
                        const double t = TopY(ka[k], kb[k], kr[k], xx, zm);
                        if (t > top) {
                            top = t;
                            who = static_cast<int>(k);
                        }
                        if (kk[k] != 10) rest = (std::max)(rest, t);
                    }
                    if (who < 0 || !std::isfinite(top)) continue;
                    const double y = wmap[wat(z, xx)];
                    if (y == y) {
                        const int    zi = zx * 3 + zz;
                        const double fl = top - y;
                        zv[zi].push_back(fl);
                        if (a_out.a1N[zi] == 0 || fl > a_out.a1Max[zi]) {
                            a_out.a1Max[zi]     = static_cast<float>(fl);
                            a_out.a1KindAt[zi]  = kk[static_cast<size_t>(who)];
                            a_out.a1PieceAt[zi] = wsh[wat(z, xx)];
                        }
                        ++a_out.a1N[zi];
                        if (kk[static_cast<size_t>(who)] == 10) pf.push_back(fl);
                    } else {
                        ++a_out.a1NoArmN;
                        if (kk[static_cast<size_t>(who)] == 10 && std::isfinite(rest)) a_out.a1NoArmMax = (std::max)(a_out.a1NoArmMax, static_cast<float>(top - rest));
                    }
                }
            }
            for (int zi = 0; zi < 12; ++zi) {
                a_out.a1P50[zi] = static_cast<float>(Qt(zv[zi], 0.5));
                a_out.a1P90[zi] = static_cast<float>(Qt(zv[zi], 0.9));
            }
            if (a_plate == 2 && a_out.plateWhy == 0) {
                a_out.plateN   = static_cast<int>(pf.size());
                a_out.plateF50 = static_cast<float>(Qt(pf, 0.5));
                a_out.plateF90 = static_cast<float>(Qt(pf, 0.9));
            }
            if (apexOk && !fmapShape.empty()) {
                double ymA = -1e30;
                int    ymS = -1;
                for (int z = zLo; z <= zHi; ++z)
                    for (int xx = -9; xx <= 9; ++xx) {
                        const double y = fmap[at(z, xx)];
                        if (!(y == y) || !(z + 0.5 >= apex)) continue;
                        if (y > ymA) {
                            ymA = y;
                            ymS = fmapShape[at(z, xx)];
                        }
                    }
                if (ymA > -1e29) {
                    a_out.a1Ym      = static_cast<float>(ymA);
                    a_out.a1YmPiece = ymS;
                }
                const int az = static_cast<int>(std::floor(apex));
                if (in(az)) a_out.a1ApexPiece = fmapShape[at(az, 0)];
            }
        }
    }

    enum WornLimbKind : std::uint8_t { kWlkArm = 12, kWlkLeg = 13, kWlkFoot = 14 };
    static_assert(kWlkArm > 11 && kWlkLeg > 11 && kWlkFoot > 11, "a limb kind must not collide with WornKind (0-8) nor a1KindAt's 9-11");
    inline const char* WornLimbKindName(int a_k) { return a_k == kWlkArm ? "arm" : a_k == kWlkLeg ? "leg" : a_k == kWlkFoot ? "foot" : "?"; }
    struct WornLimbMade {
        std::vector<WornMadeCap>  cap;
        std::vector<WornMadeNote> note;
        int counted{ 0 };
        int skinLeft{ 0 };
        int capOwn{ 0 };
        int ownDropped{ 0 };
    };

    inline void WornLimbStandIns(const std::vector<WornCap>& a_torso, const WornMade& a_made, std::vector<WornCap>& a_set) {
        for (const WornCap& c : a_torso) {
            if (c.body == -1) continue;
            WornCap s = c;
            s.target  = false;
            if (c.body >= 0 && c.body < kWornBodyN && c.cap >= 0 && c.cap < kMaxFit && a_made.cap[c.body][c.cap].valid) {
                const WornMadeCap& m = a_made.cap[c.body][c.cap];
                std::memcpy(s.a, m.a, sizeof s.a);
                std::memcpy(s.b, m.b, sizeof s.b);
                s.r = m.r;
            }
            a_set.push_back(s);
        }
        for (const WornMadeCap& m : a_made.shell) {
            if (!m.valid) continue;
            WornCap s;
            std::memcpy(s.a, m.a, sizeof s.a);
            std::memcpy(s.b, m.b, sizeof s.b);
            s.r    = m.r;
            s.body = 1;
            a_set.push_back(s);
        }
    }

    inline void WornFitLimbs(const std::vector<WornCap>& a_caps, const std::vector<WornShapeIn>& a_shapes, float a_reach, float a_sinkW, bool a_skinMode,
                             WornLimbMade& a_out, int a_stepRule = 0, int a_capOwn = 0) {
        using namespace WornV4;
        a_out            = WornLimbMade{};
        a_out.capOwn     = a_capOwn ? 1 : 0;
        const double ws  = a_sinkW;
        const double nan = std::numeric_limits<double>::quiet_NaN();
        const int    ns  = static_cast<int>(a_shapes.size());
        const int    nc  = static_cast<int>(a_caps.size());
        std::vector<V> ca(static_cast<size_t>(nc)), cb(static_cast<size_t>(nc));
        std::vector<double> cr(static_cast<size_t>(nc));
        for (int i = 0; i < nc; ++i) {
            ca[static_cast<size_t>(i)] = Of(a_caps[static_cast<size_t>(i)].a);
            cb[static_cast<size_t>(i)] = Of(a_caps[static_cast<size_t>(i)].b);
            cr[static_cast<size_t>(i)] = a_caps[static_cast<size_t>(i)].r;
        }

        std::vector<Tgt> tg;
        std::vector<int> tgOf(static_cast<size_t>(nc), -1);
        for (int i = 0; i < nc; ++i) {
            if (!a_caps[static_cast<size_t>(i)].target) continue;
            tgOf[static_cast<size_t>(i)] = static_cast<int>(tg.size());
            tg.push_back(MakeTgt(a_caps[static_cast<size_t>(i)], i, ns));
        }
        a_out.cap.assign(tg.size(), WornMadeCap{});
        a_out.note.assign(tg.size(), WornMadeNote{});
        for (auto& nt : a_out.note) nt.tried = true;
        for (int s = 0; s < ns; ++s) a_out.skinLeft += (a_shapes[static_cast<size_t>(s)].skin && !a_skinMode) ? 1 : 0;
        if (tg.empty()) return;

        std::vector<int> ownReg;
        if (a_capOwn)
            for (int i = 0; i < nc; ++i)
                if (!a_caps[static_cast<size_t>(i)].target && a_caps[static_cast<size_t>(i)].own != kWorNone) ownReg.push_back(i);
        std::vector<std::vector<int>> capShapeN(tg.size(), std::vector<int>(static_cast<size_t>(2 * ns), 0));

        for (int s = 0; s < ns; ++s) {
            const WornShapeIn& sh = a_shapes[static_cast<size_t>(s)];
            if (!sh.pts || (sh.skin && !a_skinMode)) continue;
            for (const auto& q : *sh.pts) {
                if (!std::isfinite(q[0]) || !std::isfinite(q[1]) || !std::isfinite(q[2])) continue;
                const V p  = Of(q.data());
                int     bi = -1;
                double  bd = 1e30;
                for (int i = 0; i < nc; ++i) {
                    const double d = SegDist(p, ca[static_cast<size_t>(i)], cb[static_cast<size_t>(i)]) - cr[static_cast<size_t>(i)];
                    if (d < bd) { bd = d; bi = i; }
                }
                if (bi < 0 || tgOf[static_cast<size_t>(bi)] < 0 || !(bd <= a_reach)) continue;
                const size_t ti   = static_cast<size_t>(tgOf[static_cast<size_t>(bi)]);
                Tgt&         t    = tg[ti];
                const int    cell = CellOf(t, p);
                const int    end  = CapEnd(t, cell);
                if (end >= 0 && !ownReg.empty() && OwnDrop(ownReg, ca, cb, cr, p, static_cast<double>(a_reach))) {
                    ++a_out.note[ti].ownDropped;
                    ++a_out.ownDropped;
                    continue;
                }
                auto& g = t.per[static_cast<size_t>(s)];
                if (g.empty()) g.assign(static_cast<size_t>(t.n), nan);
                double& v = g[static_cast<size_t>(cell)];
                if (!(v == v) || bd > v) v = bd;
                ++a_out.counted;
                if (end >= 0) {
                    ++a_out.note[ti].capPts[end];
                    ++capShapeN[ti][static_cast<size_t>(end * ns + s)];
                }
            }
        }

        for (size_t k = 0; k < tg.size(); ++k) {
            Tgt& t = tg[k];
            t.uni.assign(static_cast<size_t>(t.n), nan);
            t.uniShape.assign(static_cast<size_t>(t.n), -1);
            for (int s = 0; s < ns; ++s) {
                if (t.per[static_cast<size_t>(s)].empty()) continue;
                const std::vector<double> f = Fill(t, t.per[static_cast<size_t>(s)]);
                for (int c = 0; c < t.n; ++c) {
                    const double v = f[static_cast<size_t>(c)];
                    if (v == v && (!(t.uni[static_cast<size_t>(c)] == t.uni[static_cast<size_t>(c)]) || v > t.uni[static_cast<size_t>(c)])) {
                        t.uni[static_cast<size_t>(c)]      = v;
                        t.uniShape[static_cast<size_t>(c)] = s;
                    }
                }
            }
            t.exposed.assign(static_cast<size_t>(t.n), 0);
            for (int c = 0; c < t.n; ++c) {
                V p, d;
                CellDir(t, c, p, d);
                bool ex = true;
                for (int j = 0; j < nc && ex; ++j)
                    if (j != t.ci && SegDist(p, ca[static_cast<size_t>(j)], cb[static_cast<size_t>(j)]) - cr[static_cast<size_t>(j)] < 0.0) ex = false;
                t.exposed[static_cast<size_t>(c)] = ex ? 1 : 0;
            }
            WornMadeNote& nt = a_out.note[k];
            nt.r0 = static_cast<float>(t.r);
            nt.r  = static_cast<float>(t.r);

            std::vector<V>      pts;
            std::vector<double> stands;
            std::vector<int>    won(static_cast<size_t>(ns), 0);
            for (int c = 0; c < t.n; ++c) {
                if (!t.exposed[static_cast<size_t>(c)]) continue;
                V p, d;
                CellDir(t, c, p, d);
                const V      base = Sub(p, Mul(d, 0.5));
                const double u    = t.uni[static_cast<size_t>(c)];
                double       st   = 0.0;
                if (u == u) {
                    st = (std::max)(0.0, u);
                    ++won[static_cast<size_t>(t.uniShape[static_cast<size_t>(c)])];
                    ++nt.armour;
                    stands.push_back(st);
                } else
                    ++nt.bare;
                pts.push_back(Add(base, Mul(d, st)));
                if (const int e = CapEnd(t, c); e >= 0) {
                    ++nt.capExp[e];
                    if (u == u) ++nt.capArm[e];
                }
            }
            for (int e = 0; e < 2; ++e)
                for (int s = 0; s < ns; ++s) {
                    const int n = capShapeN[k][static_cast<size_t>(e * ns + s)];
                    if (n > nt.capTopN[e]) {
                        nt.capTopN[e] = n;
                        nt.capTop[e]  = s;
                    }
                }
            nt.exposed = static_cast<int>(pts.size());
            for (int q = 0; q < 3; ++q) {
                int best = -1;
                for (int s = 0; s < ns; ++s)
                    if (won[static_cast<size_t>(s)] > 0 && (best < 0 || won[static_cast<size_t>(s)] > won[static_cast<size_t>(best)])) best = s;
                if (best < 0) break;
                nt.top[q]  = best;
                nt.topN[q] = won[static_cast<size_t>(best)];
                won[static_cast<size_t>(best)] = 0;
            }
            nt.stand50 = static_cast<float>(Qt(stands, 0.5));
            nt.stand90 = static_cast<float>(Qt(stands, 0.9));
            if (pts.empty() || !nt.armour) continue;

            std::vector<double> dist(pts.size());
            auto geom = [&t](const double v[4], V& a, V& b) {
                a = Add(Add(t.a, Mul(t.e1, v[0])), Add(Mul(t.e2, v[1]), Mul(t.u, -v[2])));
                b = Add(Add(t.b, Mul(t.e1, v[0])), Add(Mul(t.e2, v[1]), Mul(t.u, v[3])));
            };
            auto bestR = [&](const double v[4], double& a_cost) {
                V a, b;
                geom(v, a, b);
                for (size_t i = 0; i < pts.size(); ++i) dist[i] = SegDist(pts[i], a, b);
                return BestR(dist, ws, t.r + std::hypot(v[0], v[1]), a_cost);
            };
            double x[4] = { 0.0, 0.0, 0.0, 0.0 }, curCost = 0.0;
            double curR = bestR(x, curCost);
            for (int rnd = 0; rnd < 3; ++rnd)
                for (int q = 0; q < 4; ++q)
                    for (int j = -6; j <= 6; ++j) {
                        if (j == 0) continue;
                        double v[4] = { x[0], x[1], x[2], x[3] };
                        v[q] = x[q] + j * 0.5 / (rnd + 1);
                        if (q >= 2 && v[q] < 0.0) continue;
                        double       c = 0.0;
                        const double r = bestR(v, c);
                        const double gate = a_stepRule ? curCost - kStepGainRel * std::abs(curCost) : curCost;
                        if (c < gate) {
                            if (q >= 2) {
                                const double gn = std::abs(curCost) > 0.0 ? (curCost - c) / std::abs(curCost) : 0.0;
                                if (nt.capGain[q - 2] < 0.0 || gn < nt.capGain[q - 2]) nt.capGain[q - 2] = gn;
                            }
                            curCost = c;
                            curR    = r;
                            std::memcpy(x, v, sizeof x);
                        }
                    }

            if (std::hypot(x[0], x[1]) > static_cast<double>(a_reach)) {
                nt.walked = true;
                nt.walkR  = static_cast<float>(curR);
                nt.shift1 = static_cast<float>(x[0]);
                nt.shift2 = static_cast<float>(x[1]);
                continue;
            }
            V a, b;
            geom(x, a, b);
            WornMadeCap& m = a_out.cap[k];
            m.a[0] = static_cast<float>(a.x); m.a[1] = static_cast<float>(a.y); m.a[2] = static_cast<float>(a.z);
            m.b[0] = static_cast<float>(b.x); m.b[1] = static_cast<float>(b.y); m.b[2] = static_cast<float>(b.z);
            m.r     = static_cast<float>(curR);
            m.valid = std::isfinite(curR) && curR > 0.0 && std::isfinite(a.x + a.y + a.z + b.x + b.y + b.z);
            nt.placed = m.valid;
            nt.r      = m.r;
            nt.shift1 = static_cast<float>(x[0]);
            nt.shift2 = static_cast<float>(x[1]);
            nt.extA   = static_cast<float>(x[2]);
            nt.extB   = static_cast<float>(x[3]);
            std::vector<double> fs(pts.size());
            for (size_t i = 0; i < pts.size(); ++i) fs[i] = curR - SegDist(pts[i], a, b);
            nt.fs10 = static_cast<float>(Qt(fs, 0.1));
            nt.fs50 = static_cast<float>(Qt(fs, 0.5));
            nt.fs90 = static_cast<float>(Qt(fs, 0.9));
        }
    }

}
