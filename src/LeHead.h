// LeHead.h - rules and helpers without a Havok body of their own
#pragma once

#include <cstdint>
#include <cstring>
#include <string>
#include <vector>
namespace PpbLeHead {
    struct In {
        const std::uint8_t* d; std::size_t n; bool ok{ true };
        bool Has(std::size_t o, std::size_t k) const { return o <= n && k <= n - o; }
        template <class T> T At(std::size_t o) { T v{}; if (Has(o, sizeof(T))) std::memcpy(&v, d + o, sizeof(T)); else ok = false; return v; }
        template <class T> T Get(std::size_t& o) { const T v = At<T>(o); o += sizeof(T); return v; }
        const std::uint8_t* Span(std::size_t& o, std::size_t k) { if (!Has(o, k)) { ok = false; o = n; return nullptr; } const auto* p = d + o; o += k; return p; }
    };
    struct Out {
        std::vector<std::uint8_t> b;
        template <class T> void Put(const T& v) { const auto* p = reinterpret_cast<const std::uint8_t*>(&v); b.insert(b.end(), p, p + sizeof(T)); }
        void Raw(const void* p, std::size_t k) { if (k) { const auto* q = static_cast<const std::uint8_t*>(p); b.insert(b.end(), q, q + k); } }
        void Str(const std::string& s) { Put(static_cast<std::uint32_t>(s.size())); Raw(s.data(), s.size()); }
    };

    inline std::uint16_t Half(float f) {
        std::uint32_t e; std::memcpy(&e, &f, 4);
        const std::uint32_t s = (e >> 16) & 0x8000u; e &= 0x7FFFFFFFu;
        if (e > 0x47FFEFFFu) return static_cast<std::uint16_t>(s | 0x7FFFu);
        if (e < 0x38800000u) { const std::uint32_t k = 0x71u - (e >> 23); e = k < 32u ? ((e & 0x7FFFFFu) | 0x800000u) >> k : 0u; }
        else e += 0xC8000000u;
        return static_cast<std::uint16_t>(s | (((e + 0xFFFu + ((e >> 13) & 1u)) >> 13) & 0x7FFFu));
    }
    struct Head {
        std::uint32_t bsver{ 0 }; std::vector<std::string> types, strs; std::vector<std::uint16_t> ti; std::vector<std::uint32_t> sz; std::vector<std::size_t> off; std::string exp[3];
        const std::string& T(std::size_t b) const { static const std::string e; return b < ti.size() && ti[b] < types.size() ? types[ti[b]] : e; }
    };
    inline std::uint32_t BsVer(const std::uint8_t* d, std::size_t n) {
        std::size_t o = 0; while (o < n && o < 64 && d[o] != '\n') ++o;
        In r{ d, n }; if (o >= 64 || r.At<std::uint32_t>(o + 1) != 0x14020007u) return 0;
        const auto v = r.At<std::uint32_t>(o + 1 + 4 + 1 + 4 + 4); return r.ok ? v : 0u;
    }
    inline bool Is(const std::uint8_t* d, std::size_t n) { return BsVer(d, n) == 83u; }
    inline bool Tables(In& r, Head& h, std::string& why) {
        std::size_t o = 0; while (o < r.n && r.d[o] != '\n') ++o; ++o; o += 4 + 1 + 4;
        const auto nb = r.Get<std::uint32_t>(o); h.bsver = r.Get<std::uint32_t>(o);
        for (auto& s : h.exp) { const auto k = r.Get<std::uint8_t>(o); const auto* p = r.Span(o, k); if (p) s.assign(reinterpret_cast<const char*>(p), k); }
        const auto nt = r.Get<std::uint16_t>(o);
        for (int i = 0; r.ok && i < nt; ++i) { const auto k = r.Get<std::uint32_t>(o); const auto* p = r.Span(o, k); if (p) h.types.emplace_back(reinterpret_cast<const char*>(p), k); }
        if (!r.ok || nb == 0 || nb > 4096) { why = "header"; return false; }
        for (std::uint32_t i = 0; i < nb; ++i) h.ti.push_back(static_cast<std::uint16_t>(r.Get<std::uint16_t>(o) & 0x7FFFu));
        for (std::uint32_t i = 0; i < nb; ++i) h.sz.push_back(r.Get<std::uint32_t>(o));
        const auto ns = r.Get<std::uint32_t>(o); o += 4;
        for (std::uint32_t i = 0; r.ok && i < ns; ++i) { const auto k = r.Get<std::uint32_t>(o); const auto* p = r.Span(o, k); if (p) h.strs.emplace_back(reinterpret_cast<const char*>(p), k); }
        const auto ng = r.Get<std::uint32_t>(o); (void)r.Span(o, 4ull * ng);
        for (std::uint32_t i = 0; r.ok && i < nb; ++i) { h.off.push_back(o); (void)r.Span(o, h.sz[i]); }
        if (!r.ok) why = "tables";
        return r.ok;
    }
    struct Pts { int n{ 0 }; const std::uint8_t *xyz{ nullptr }, *uv{ nullptr }, *bin{ nullptr }; bool nrm{ false }, tan{ false }, col{ false }, eye{ false }; float bound[4]{}; int nTri{ 0 }; };
    inline bool ReadPts(In& r, const Head& h, int b, Pts& p, std::string& why) {
        if (b < 0 || h.T(static_cast<std::size_t>(b)) != "NiTriShapeData") { why = "its points are a " + (b < 0 ? std::string("null reference") : h.T(static_cast<std::size_t>(b))); return false; }
        std::size_t o = h.off[static_cast<std::size_t>(b)]; const std::size_t end = o + h.sz[static_cast<std::size_t>(b)];
        o += 4; p.n = r.Get<std::uint16_t>(o); o += 2;
        const std::size_t n = static_cast<std::size_t>(p.n);
        if (r.Get<std::uint8_t>(o)) p.xyz = r.Span(o, 12 * n);
        const auto fl = r.Get<std::uint16_t>(o); o += 4;
        if ((p.nrm = r.Get<std::uint8_t>(o) != 0)) { (void)r.Span(o, 12 * n); if ((p.tan = (fl & 0xF000u) != 0)) { (void)r.Span(o, 12 * n); p.bin = r.Span(o, 12 * n); } }
        for (float& q : p.bound) q = r.Get<float>(o);
        if ((p.col = r.Get<std::uint8_t>(o) != 0)) (void)r.Span(o, 16 * n);
        if (fl & 1u) p.uv = r.Span(o, 8 * n);
        o += 2; p.eye = r.Get<std::int32_t>(o) >= 0; p.nTri = r.Get<std::uint16_t>(o); o += 4;
        if (r.Get<std::uint8_t>(o)) (void)r.Span(o, 6ull * static_cast<std::size_t>(p.nTri));
        for (int g = r.Get<std::uint16_t>(o); r.ok && g > 0; --g) { const auto k = r.Get<std::uint16_t>(o); (void)r.Span(o, 2ull * k); }
        if (!r.ok || o != end || !p.xyz || p.n <= 0) { why = "its point block does not read to its end"; return false; }
        return true;
    }

    struct Lay { int stride{ 0 }, uv{ -1 }, skin{ 0 }; std::uint64_t desc{ 0 }; };
    inline Lay LayoutOf(const Pts& p) {
        Lay l; std::uint64_t d = 0, f = 0x400ull; int o = 0;
        if (p.uv)  { l.uv = o; f |= 0x2; o += 4; }
        if (p.nrm) { d |= static_cast<std::uint64_t>(o) << 14; f |= 0x8; o += 4; }
        if (p.tan) { d |= static_cast<std::uint64_t>(o) << 18; f |= 0x10; o += 4; }
        if (p.col) { d |= static_cast<std::uint64_t>(o) << 22; f |= 0x20; o += 4; }
        l.skin = o; d |= static_cast<std::uint64_t>(o) << 26; f |= 0x40; o += 12;
        if (p.eye) { d |= static_cast<std::uint64_t>(o) << 34; f |= 0x100; o += 4; }
        l.stride = o; l.desc = d | static_cast<std::uint64_t>(o >> 2) | 0x40ull | (f << 44);
        return l;
    }

    inline bool Part(In& r, const Head& h, int b, const Pts& p, Out& o_, std::string& why) {
        std::size_t o = h.off[static_cast<std::size_t>(b)]; const std::size_t end = o + h.sz[static_cast<std::size_t>(b)];
        const Lay L = LayoutOf(p); const std::size_t n = static_cast<std::size_t>(p.n), st = static_cast<std::size_t>(L.stride);
        std::vector<std::uint8_t> v(n * st, 0);
        if (p.uv) for (std::size_t i = 0; i < n; ++i) for (int k = 0; k < 2; ++k) { float f; std::memcpy(&f, p.uv + 8 * i + 4 * static_cast<std::size_t>(k), 4); const auto q = Half(f); std::memcpy(v.data() + i * st + static_cast<std::size_t>(L.uv + 2 * k), &q, 2); }
        Out g; const auto np = r.Get<std::uint32_t>(o);
        if (!r.ok || np == 0 || np > 255) { why = "its skin has no group"; return false; }
        for (std::uint32_t k = 0; k < np; ++k) {
            const auto nv = r.Get<std::uint16_t>(o), nt = r.Get<std::uint16_t>(o), nb = r.Get<std::uint16_t>(o), ns = r.Get<std::uint16_t>(o), nw = r.Get<std::uint16_t>(o);
            const auto* bones = r.Span(o, 2ull * nb);
            const auto* map = r.Get<std::uint8_t>(o) ? r.Span(o, 2ull * nv) : nullptr;
            const auto* w = r.Get<std::uint8_t>(o) ? r.Span(o, 4ull * nv * nw) : nullptr;
            if (ns) { why = "a group holds triangle strips"; return false; }
            const auto* tri = r.Get<std::uint8_t>(o) ? r.Span(o, 6ull * nt) : nullptr;
            const auto* pal = r.Get<std::uint8_t>(o) ? r.Span(o, 1ull * nv * nw) : nullptr;
            const auto* tail = r.Span(o, 2);
            if (!r.ok || nw != 4 || !map || !w || !pal || !tri) { why = "a group without 4 weights a point / a point list / triangles"; return false; }
            auto U16 = [](const std::uint8_t* q, std::size_t i) { std::uint16_t x; std::memcpy(&x, q + 2 * i, 2); return x; };
            for (std::size_t i = 0; i < nv; ++i) {
                const std::size_t m = U16(map, i); if (m >= n) { why = "a group names a point past the mesh"; return false; }
                std::uint8_t* q = v.data() + m * st + static_cast<std::size_t>(L.skin);
                for (std::size_t c = 0; c < 4; ++c) {
                    float f; std::memcpy(&f, w + 16 * i + 4 * c, 4); const auto x = Half(f); std::memcpy(q + 2 * c, &x, 2);
                    const std::size_t s = pal[4 * i + c]; if (s >= nb) { why = "a group's point names a bone past its list"; return false; }
                    q[8 + c] = static_cast<std::uint8_t>(U16(bones, s));
                }
            }
            for (const auto x : { nv, nt, nb, ns, nw }) g.Put(x);
            g.Raw(bones, 2ull * nb); g.Put<std::uint8_t>(1); g.Raw(map, 2ull * nv); g.Put<std::uint8_t>(1); g.Raw(w, 16ull * nv); g.Put<std::uint8_t>(1); g.Raw(tri, 6ull * nt); g.Put<std::uint8_t>(1); g.Raw(pal, 4ull * nv); g.Raw(tail, 1); g.Put<std::uint8_t>(1);
            g.Put(L.desc);
            for (std::size_t i = 0; i < 3ull * nt; ++i) { const std::size_t s = U16(tri, i); if (s >= nv) { why = "a triangle names a point past its group"; return false; } g.Put(U16(map, s)); }
        }
        if (o != end) { why = "its skin groups do not read to their end"; return false; }
        o_.Put(np); o_.Put(static_cast<std::uint32_t>(v.size())); o_.Put(static_cast<std::uint32_t>(st)); o_.Put(L.desc); o_.Raw(v.data(), v.size()); o_.Raw(g.b.data(), g.b.size());
        return true;
    }

    inline bool ToSe(const std::uint8_t* a_d, std::size_t a_n, std::vector<std::uint8_t>& out, std::string& why) {
        out.clear(); In r{ a_d, a_n }; Head h;
        if (!Is(a_d, a_n)) { why = "not an old LE file"; return false; }
        if (!Tables(r, h, why)) return false;
        const std::size_t nb = h.ti.size();
        std::vector<Out> bl(nb); std::vector<int> partPts(nb, -1); std::vector<Pts> pts;
        std::vector<std::string> types = h.types; types.push_back("BSDynamicTriShape"); const auto dynT = static_cast<std::uint16_t>(types.size() - 1); auto ti = h.ti; int shapes = 0;
        for (std::size_t b = 0; b < nb; ++b) {
            const std::string& t = h.T(b);
            if (t == "NiNode" || t == "BSFadeNode" || t == "BSFaceGenNiNode" || t == "NiSkinInstance" || t == "BSDismemberSkinInstance" || t == "NiSkinData" || t == "NiStringExtraData") { bl[b].Raw(a_d + h.off[b], h.sz[b]); continue; }
            if (t != "NiTriShape") continue;
            std::size_t o = h.off[b]; const std::size_t end = o + h.sz[b]; const auto* nm = r.Span(o, 4); const auto ne = r.Get<std::uint32_t>(o); const auto* ex = r.Span(o, 4ull * ne); const auto* av = r.Span(o, 4 + 4 + 12 + 36 + 4 + 4);
            const auto data = r.Get<std::int32_t>(o), skin = r.Get<std::int32_t>(o); const auto nm2 = r.Get<std::uint32_t>(o); (void)r.Span(o, 8ull * nm2); o += 5; const auto sh = r.Get<std::int32_t>(o), al = r.Get<std::int32_t>(o);
            if (!r.ok || o != end || data >= static_cast<int>(nb) || skin >= static_cast<int>(nb)) { why = "shape block " + std::to_string(b) + " does not read to its end"; return false; }
            Pts p; if (!ReadPts(r, h, data, p, why)) return false;
            if (skin >= 0) { std::size_t q = h.off[static_cast<std::size_t>(skin)] + 4; const auto sp = r.Get<std::int32_t>(q); if (sp >= 0 && sp < static_cast<int>(nb)) partPts[static_cast<std::size_t>(sp)] = static_cast<int>(pts.size()); }
            Out& w = bl[b]; w.Raw(nm, 4); w.Put(ne); w.Raw(ex, 4ull * ne); w.Raw(av, 64); w.Raw(p.bound, 16); w.Put(skin); w.Put(sh); w.Put(al); w.Put(LayoutOf(p).desc);
            w.Put(static_cast<std::uint16_t>(p.nTri)); w.Put(static_cast<std::uint16_t>(p.n)); w.Put<std::uint32_t>(0); w.Put<std::uint32_t>(0); w.Put(static_cast<std::uint32_t>(16 * p.n));
            for (int i = 0; i < p.n; ++i) { w.Raw(p.xyz + 12ull * static_cast<std::size_t>(i), 12); float bx = 0.f; if (p.bin) std::memcpy(&bx, p.bin + 12ull * static_cast<std::size_t>(i), 4); w.Put(bx); }
            ti[b] = dynT; pts.push_back(p); ++shapes;
        }
        if (!shapes) { why = "no shape of the old kind in it"; return false; }
        for (std::size_t b = 0; b < nb; ++b)
            if (h.T(b) == "NiSkinPartition" && partPts[b] >= 0) { std::string w; if (!Part(r, h, static_cast<int>(b), pts[static_cast<std::size_t>(partPts[b])], bl[b], w)) { why = "block " + std::to_string(b) + ": " + w; return false; } }
        if (!r.ok) { why = "the file ends early"; return false; }
        Out f; static const char head[] = "Gamebryo File Format, Version 20.2.0.7\n"; f.Raw(head, sizeof(head) - 1); f.Put<std::uint32_t>(0x14020007u); f.Put<std::uint8_t>(1); f.Put<std::uint32_t>(12); f.Put(static_cast<std::uint32_t>(nb)); f.Put<std::uint32_t>(100);
        for (const auto& s : h.exp) { f.Put(static_cast<std::uint8_t>(s.size())); f.Raw(s.data(), s.size()); }
        f.Put(static_cast<std::uint16_t>(types.size())); for (const auto& s : types) f.Str(s);
        for (const auto x : ti) f.Put(x);
        for (const auto& x : bl) f.Put(static_cast<std::uint32_t>(x.b.size()));
        std::uint32_t mx = 0; for (const auto& s : h.strs) mx = s.size() > mx ? static_cast<std::uint32_t>(s.size()) : mx;
        f.Put(static_cast<std::uint32_t>(h.strs.size())); f.Put(mx); for (const auto& s : h.strs) f.Str(s);
        f.Put<std::uint32_t>(0);
        for (const auto& x : bl) f.Raw(x.b.data(), x.b.size());
        f.Put<std::uint32_t>(1); f.Put<std::int32_t>(0);
        out = std::move(f.b);
        return true;
    }
}
