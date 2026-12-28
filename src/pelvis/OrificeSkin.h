// OrificeSkin.h - rules and helpers without a Havok body of their own
#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <utility>
#include <cstring>
#include <string>
#include <vector>

#include "../breast/OwnSkinMap.h"

namespace PpbPelvis::OrificeSkin {
    namespace M = PpbBreast::OwnSkinMap;

    constexpr int  kBones   = 29;
    constexpr int  kBones25 = 25;
    constexpr int  kOuter = 17;
    constexpr char kMagic[8] = { 'P', 'P', 'B', 'O', 'R', 'F', '2', '\0' };

    constexpr char kMagic3[8] = { 'P', 'P', 'B', 'O', 'R', 'F', '3', '\0' };
    constexpr int  kMaxTubes  = 16;

    constexpr char        kMagic4[8]         = { 'P', 'P', 'B', 'O', 'R', 'F', '4', '\0' };
    constexpr const char* kBoneName4[kBones] = { "PPB_VgL1", "PPB_VgL2", "PPB_VgL3", "PPB_VgL4", "PPB_VgL5", "PPB_VgR1", "PPB_VgR2", "PPB_VgR3", "PPB_VgR4", "PPB_VgR5",
                                                 "PPB_VgC",
                                                 "PPB_VgIL3", "PPB_VgIL4", "PPB_VgIR3", "PPB_VgIR4",
                                                 "PPB_AnR1", "PPB_AnR2", "PPB_AnR3", "PPB_AnR4", "PPB_AnR5", "PPB_AnR6",
                                                 "PPB_AnEF", "PPB_AnER", "PPB_AnEB", "PPB_AnEL",
                                                 "PPB_VgIL1", "PPB_VgIL2", "PPB_VgIR1", "PPB_VgIR2" };
    constexpr int kFirstInner4[2] = { 11, 25 };
    constexpr int kGenMax         = 8;

    struct Ent { std::uint16_t code{ 0 }, half{ 0 }; };
    struct Row {
        std::uint32_t v{ 0 };
        std::uint8_t  nb{ 0 }, na{ 0 };
        Ent           before[4]{}, after[4]{};
    };

    struct GenMix {
        std::string bone;
        float       mix[kBones]{};
    };
    struct Variant {
        std::string      tag;
        std::uint32_t    n{ 0 }, nbShape{ 0 };
        std::vector<Row> rows;
        std::vector<GenMix> gen;

        float            dVag[3]{}, dAnal[3]{};
    };

    struct Weld { std::uint8_t kind{ 0 }; std::uint32_t a{ 0 }, b{ 0 }; };
    struct Tube {
        std::string                tag, shape;
        int                        variant{ -1 };
        std::uint8_t               opening{ 0 }, stride{ 0 }, skinOff{ 0 }, skinKind{ 0 }, np{ 0 };
        std::uint32_t              n{ 0 }, nbShape{ 0 };
        std::vector<std::uint16_t> code;
        std::uint8_t               k25[kBones]{};
        std::uint64_t              sig{ 0 };
        std::vector<Weld>          weld;
        std::vector<Row>           rows;
    };
    struct Map {
        bool                     ok{ false };
        std::string              why;
        std::vector<std::string> names;
        std::string              bone[kBones];
        float                    rest[kBones][3]{};
        std::uint8_t             outer[kOuter]{};
        std::vector<Variant>     var;
        std::vector<Tube>        tube;
        int                      version{ 0 };
        int                      nBones{ 0 };
        std::uint64_t            sum{ 0 };
    };

    inline bool Load(const std::uint8_t* a_b, std::size_t a_n, Map& a_out) {
        a_out = Map{};
        std::size_t p = 0;
        auto need = [&](std::size_t k) { return p + k <= a_n; };
        auto u8   = [&](std::uint8_t& v) { if (!need(1)) return false; v = a_b[p++]; return true; };
        auto u16  = [&](std::uint16_t& v) { if (!need(2)) return false; std::memcpy(&v, a_b + p, 2); p += 2; return true; };
        auto u32  = [&](std::uint32_t& v) { if (!need(4)) return false; std::memcpy(&v, a_b + p, 4); p += 4; return true; };
        auto str  = [&](std::string& s) { std::uint8_t l = 0; if (!u8(l) || !need(l)) return false; s.assign(reinterpret_cast<const char*>(a_b + p), l); p += l; return true; };
        auto fail = [&](const char* w) { a_out.ok = false; a_out.why = w; return false; };
        const bool v4 = a_n >= 8 + 8 && std::memcmp(a_b, kMagic4, 8) == 0;
        const bool v3 = v4 || (a_n >= 8 + 8 && std::memcmp(a_b, kMagic3, 8) == 0);
        if (a_n < 8 + 8 || (!v3 && std::memcmp(a_b, kMagic, 8) != 0)) return fail("not a PPBORF2 / PPBORF3 / PPBORF4 file (its magic)");
        std::uint64_t h = 1469598103934665603ull;
        for (std::size_t i = 0; i < a_n - 8; ++i) h = (h ^ a_b[i]) * 1099511628211ull;
        std::uint64_t want = 0;
        std::memcpy(&want, a_b + a_n - 8, 8);
        if (h != want) return fail("its checksum is not its bytes'");
        p = 8;
        std::uint32_t ver = 0, nn = 0, nbn = 0, no = 0, nv = 0;
        if (!u32(ver) || ver != (v4 ? 4u : v3 ? 3u : 2u))
            return fail(v4 ? "its version is not 4 (29 bones + the genital follow)" : v3 ? "its version is not 3 (the tubes)" : "its version is not 2 (the per-body fit)");
        a_out.version = static_cast<int>(ver);
        if (!u32(nn) || nn == 0 || nn > 255) return fail("its name table count is out of range");
        a_out.names.resize(nn);
        for (auto& s : a_out.names)
            if (!str(s) || s.empty()) return fail("a name of its table does not read");
        a_out.nBones = v4 ? kBones : kBones25;
        if (!u32(nbn) || nbn != static_cast<std::uint32_t>(a_out.nBones)) return fail(v4 ? "it does not list 29 bones" : "it does not list 25 bones");
        for (int k = 0; k < a_out.nBones; ++k) {
            if (!str(a_out.bone[k]) || a_out.bone[k].compare(0, 4, "PPB_") != 0 || !need(12)) return fail("a bone of it does not read (name / rest)");
            if (v4 && a_out.bone[k] != kBoneName4[k]) return fail("a bone of it is not PPBORF4's (kBoneName4: its name / its place)");
            std::memcpy(a_out.rest[k], a_b + p, 12);
            p += 12;
            for (float f : a_out.rest[k])
                if (!std::isfinite(f) || std::fabs(f) > 50.f) return fail("a bone's rest is not a number near her pelvis");
        }
        if (!u32(no) || no != kOuter || !need(kOuter)) return fail("it does not list 17 outer bones");
        for (int k = 0; k < kOuter; ++k) {
            a_out.outer[k] = a_b[p++];
            if (a_out.outer[k] >= a_out.nBones) return fail("an outer bone's index is out of range");
        }
        if (!u32(nv) || nv == 0 || nv > 16) return fail("its variant count is out of range");
        a_out.var.resize(nv);
        for (auto& V : a_out.var) {
            std::uint32_t nr = 0;
            if (!str(V.tag) || !u32(V.n) || !u32(V.nbShape) || !u32(nr) || nr == 0 || nr > 65535) return fail("a variant's header does not read");
            if (!need(24)) return fail("a variant's per-body fit does not read");
            std::memcpy(V.dVag, a_b + p, 12);
            std::memcpy(V.dAnal, a_b + p + 12, 12);
            p += 24;
            for (int j = 0; j < 3; ++j)
                if (!std::isfinite(V.dVag[j]) || !std::isfinite(V.dAnal[j]) || std::fabs(V.dVag[j]) > 3.f || std::fabs(V.dAnal[j]) > 3.f) return fail("a per-body fit is not a number within 3 u");
            V.rows.resize(nr);
            for (auto& r : V.rows) {
                if (!u32(r.v) || !u8(r.nb) || !u8(r.na) || r.nb < 1 || r.nb > 4 || r.na < 1 || r.na > 4 || r.v >= V.n) return fail("a row's header is out of range");
                for (int q = 0; q < r.nb + r.na; ++q) {
                    Ent& e = q < r.nb ? r.before[q] : r.after[q - r.nb];
                    if (!u16(e.code) || !u16(e.half)) return fail("a row's entry does not read");
                    if (q < r.nb && (e.code & 0x8000u)) return fail("an original record names a PPB bone");
                    if ((e.code & 0x8000u) ? (e.code & 0x7FFFu) >= kOuter : e.code >= nn) return fail("a row's entry names nothing of the tables");
                }
            }
        }
        if (v3) {
            std::uint32_t nt = 0;
            if (!u32(nt) || nt > static_cast<std::uint32_t>(kMaxTubes)) return fail("its tube count is out of range");
            a_out.tube.resize(nt);
            for (auto& T : a_out.tube) {
                if (!str(T.tag) || !str(T.shape) || T.shape.empty() || !u8(T.opening) || T.opening > 1 || !u32(T.n) || !u32(T.nbShape) || T.n == 0 || T.n > 65535 ||
                    T.nbShape == 0 || T.nbShape > 255 || !u8(T.stride) || !u8(T.skinOff) || !u8(T.skinKind) || T.skinKind > 1 || T.skinOff < 12 || T.skinOff + 12 > T.stride)
                    return fail("a tube's header does not read");
                for (std::size_t i = 0; i < a_out.var.size() && T.variant < 0; ++i)
                    if (a_out.var[i].tag == T.tag) T.variant = static_cast<int>(i);
                if (T.variant < 0) return fail("a tube names no skin variant of the map");
                T.code.resize(T.nbShape);
                for (auto& c : T.code)
                    if (!u16(c) || c >= nn) return fail("a tube's bone names nothing of the table");
                if (!u8(T.np) || T.np == 0 || T.np > a_out.nBones || !need(T.np)) return fail("a tube's PPB bone count is out of range");
                for (int j = 0; j < T.np; ++j) {
                    T.k25[j] = a_b[p++];
                    if (T.k25[j] >= a_out.nBones) return fail("a tube's PPB bone is out of range");
                    for (int i = 0; i < j; ++i)
                        if (T.k25[i] == T.k25[j]) return fail("a tube names a PPB bone twice");
                }
                if (!need(8)) return fail("a tube's signature does not read");
                std::memcpy(&T.sig, a_b + p, 8);
                p += 8;
                std::uint32_t nw = 0, nr = 0;
                if (!u32(nw) || nw > 1000000u) return fail("a tube's weld count is out of range");
                T.weld.resize(nw);
                const std::uint32_t nSkin = a_out.var[static_cast<std::size_t>(T.variant)].n;
                for (auto& w : T.weld)
                    if (!u8(w.kind) || !u32(w.a) || !u32(w.b) || w.kind > 2 || w.b >= T.n || w.a >= (w.kind == 0 ? nSkin : T.n)) return fail("a tube's welded pair is out of range");
                if (!u32(nr) || nr > 65535) return fail("a tube's row count is out of range");
                T.rows.resize(nr);
                for (auto& r : T.rows) {
                    if (!u32(r.v) || !u8(r.nb) || !u8(r.na) || r.nb < 1 || r.nb > 4 || r.na < 1 || r.na > 4 || r.v >= T.n) return fail("a tube row's header is out of range");
                    for (int q = 0; q < r.nb + r.na; ++q) {
                        Ent& e = q < r.nb ? r.before[q] : r.after[q - r.nb];
                        if (!u16(e.code) || !u16(e.half)) return fail("a tube row's entry does not read");
                        if (q < r.nb && (e.code & 0x8000u)) return fail("a tube's original record names a PPB bone");
                        if ((e.code & 0x8000u) ? (e.code & 0x7FFFu) >= T.np : e.code >= nn) return fail("a tube row's entry names nothing of the tables");
                    }
                }
            }
        }
        if (v4) {
            for (auto& V : a_out.var) {
                std::uint8_t ng = 0;
                if (!u8(ng) || ng > kGenMax) return fail("a variant's genital-follow count is out of range");
                V.gen.resize(ng);
                for (std::size_t g = 0; g < V.gen.size(); ++g) {
                    GenMix& G = V.gen[g];
                    if (!str(G.bone) || G.bone.empty() || !need(4u * kBones)) return fail("a genital-follow bone does not read (name / mix)");
                    for (std::size_t q = 0; q < g; ++q)
                        if (V.gen[q].bone == G.bone) return fail("a variant names a genital-follow bone twice");
                    std::memcpy(G.mix, a_b + p, 4u * kBones);
                    p += 4u * kBones;
                    double s = 0.0;
                    for (float f : G.mix) {
                        if (!std::isfinite(f) || f < 0.f || f > 1.f) return fail("a genital-follow share is not a number in 0..1");
                        s += f;
                    }
                    if (s > 1.0 + 1e-3) return fail("a genital-follow mix sums past 1");
                }
            }
        }
        if (p + 8 != a_n) return fail("its length is not its contents'");
        a_out.sum = want;
        a_out.ok  = true;
        return true;
    }

    inline int VariantOf(const Map& a_m, int a_n, int a_nb) {
        if (!a_m.ok) return -1;
        for (std::size_t i = 0; i < a_m.var.size(); ++i)
            if (static_cast<int>(a_m.var[i].n) == a_n && static_cast<int>(a_m.var[i].nbShape) == a_nb) return static_cast<int>(i);
        return -1;
    }
    struct Stats {
        int  variant{ -1 };
        int  rows{ 0 }, written{ 0 }, editedBefore{ 0 }, mismatch{ 0 }, firstBad{ -1 }, ppbBase{ 0 };
        int  perBone[kOuter]{};
        char tag[8]{};
        int  close{ 0 }, closeMax{ 0 };
    };

    inline constexpr int kTolSteps = 8;

    inline int HalfSteps(std::uint16_t a_x, std::uint16_t a_y) {
        if (a_x == a_y) return 0;
        if (((a_x | a_y) & 0x8000u) || (a_x & 0x7C00u) == 0x7C00u || (a_y & 0x7C00u) == 0x7C00u) return 1 << 20;
        return a_x > a_y ? a_x - a_y : a_y - a_x;
    }
    inline bool NameEq(const char* a_n, const std::string& a_w) {
        if (!a_n) return false;
        std::size_t ln = std::strlen(a_n), lw = a_w.size();
        while (ln && a_n[ln - 1] == ' ') --ln;
        while (lw && a_w[lw - 1] == ' ') --lw;
        return ln == lw && std::strncmp(a_n, a_w.data(), ln) == 0;
    }
    inline std::uint16_t HalfAt(const std::uint8_t* a_rec, int a_q) { std::uint16_t h; std::memcpy(&h, a_rec + 2 * a_q, 2); return h; }

    inline const char* Apply(const Map& a_m, const M::Target& a_t, int a_ppbBase, const std::uint8_t* a_editedBefore, std::uint8_t* a_block, std::uint8_t* a_edited,
                             Stats& a_st, int a_tol = 0) {
        a_st = Stats{};
        a_st.ppbBase = a_ppbBase;
        if (!a_m.ok) return "the orifice map is not loaded";
        if (!a_block || !a_t.names || a_t.n <= 0 || a_t.stride <= 0 || a_t.skinOff + 12 > a_t.stride) return "her shape's layout is not whole";
        if (a_ppbBase < a_t.nb || a_ppbBase + kOuter > 256) return "her bones + PPB's would pass 255 (a vertex names its bones with one byte)";
        const Variant* V = nullptr;
        for (std::size_t i = 0; i < a_m.var.size() && !V; ++i)
            if (static_cast<int>(a_m.var[i].n) == a_t.n && static_cast<int>(a_m.var[i].nbShape) == a_t.nb) { V = &a_m.var[i]; a_st.variant = static_cast<int>(i); }
        if (!V) return "no topology of the map is hers (its point count + her own bone count: Sofia's 3BA 18436 / 49, the GT body 16204 / 93)";
        std::snprintf(a_st.tag, sizeof a_st.tag, "%s", V->tag.c_str());
        int idx[256];
        for (std::size_t i = 0; i < a_m.names.size(); ++i) {
            idx[i] = -1;
            for (int b = 0; b < a_t.nb && idx[i] < 0; ++b)
                if (NameEq(a_t.names[b], a_m.names[i])) idx[i] = b;
        }
        a_st.rows = static_cast<int>(V->rows.size());

        for (int i = 0; i < a_st.rows; ++i) {
            const Row& r = V->rows[static_cast<std::size_t>(i)];
            if (a_editedBefore && a_editedBefore[r.v]) { ++a_st.editedBefore; if (a_st.firstBad < 0) a_st.firstBad = static_cast<int>(r.v); continue; }
            const std::uint8_t* rec = a_block + static_cast<std::size_t>(r.v) * a_t.stride + a_t.skinOff;
            int  have = 0, off = 0;
            bool ok   = true;
            for (int q = 0; q < 4 && ok; ++q) {
                const std::uint16_t h = HalfAt(rec, q);
                if ((h & 0x7FFFu) == 0) continue;
                ++have;
                const int b = rec[8 + q];
                bool      found = false;
                for (int e = 0; e < r.nb && !found; ++e) {
                    if (idx[r.before[e].code] != b) continue;
                    const int s = HalfSteps(r.before[e].half, h);
                    if (s > a_tol) continue;
                    found = true;
                    off   = (std::max)(off, s);
                }
                ok = found && b < a_t.nb;
            }
            if (!ok || have != r.nb) { ++a_st.mismatch; if (a_st.firstBad < 0) a_st.firstBad = static_cast<int>(r.v); }
            else if (off) { ++a_st.close; a_st.closeMax = (std::max)(a_st.closeMax, off); }
        }
        if (a_st.editedBefore) return "a point of the map was edited by the breast / butt already (the regions overlap on her file) - nothing of the orifice written";
        if (a_st.mismatch) return "her points' records are not the map's (another body / another BodySlide weight set) - nothing of the orifice written";
        for (std::size_t i = 0; i < a_m.names.size(); ++i) {
            bool used = false;
            for (const Row& r : V->rows)
                for (int e = 0; e < r.na && !used; ++e) used = !(r.after[e].code & 0x8000u) && r.after[e].code == i;
            if (used && idx[i] < 0) return "a bone the map's new records keep is not one of her skin's";
        }

        for (const Row& r : V->rows) {
            std::uint8_t* rec = a_block + static_cast<std::size_t>(r.v) * a_t.stride + a_t.skinOff;
            std::uint8_t  nr[12]{};
            for (int e = 0; e < r.na; ++e) {
                const Ent& en = r.after[e];
                const int  b  = (en.code & 0x8000u) ? a_ppbBase + static_cast<int>(en.code & 0x7FFFu) : idx[en.code];
                std::memcpy(nr + 2 * e, &en.half, 2);
                nr[8 + e] = static_cast<std::uint8_t>(b);
                if (en.code & 0x8000u) ++a_st.perBone[en.code & 0x7FFFu];
            }
            std::memcpy(rec, nr, 12);
            if (a_edited) a_edited[r.v] = 1;
            ++a_st.written;
        }
        return nullptr;
    }

    struct TubeStats {
        int  rows{ 0 }, written{ 0 }, mismatch{ 0 }, firstBad{ -1 };
        int  edge{ 0 }, sewn{ 0 }, inner{ 0 }, bad{ 0 }, firstBadKind{ -1 }, firstBadA{ -1 }, firstBadB{ -1 };
        bool sigOk{ false }, seam{ false };
        int  perBone[kBones]{};
        int  close{ 0 }, closeMax{ 0 };
    };
    struct SkinView {
        int                 n{ 0 }, stride{ 0 }, skinOff{ 0 }, nb{ 0 };
        const char* const*  names{ nullptr };
        const std::uint8_t* block{ nullptr };
    };
    inline bool NameEqC(const char* a_a, const char* a_b) {
        if (!a_a || !a_b) return false;
        std::size_t la = std::strlen(a_a), lb = std::strlen(a_b);
        while (la && a_a[la - 1] == ' ') --la;
        while (lb && a_b[lb - 1] == ' ') --lb;
        return la == lb && std::strncmp(a_a, a_b, la) == 0;
    }
    struct NamedRec { const char* nm[4]{}; std::uint16_t h[4]{}; int c{ 0 }; };
    template <class F>
    inline bool ReadNamed(const std::uint8_t* a_rec, F&& a_name, NamedRec& a_out) {
        a_out = NamedRec{};
        for (int q = 0; q < 4; ++q) {
            const std::uint16_t hh = HalfAt(a_rec, q);
            if ((hh & 0x7FFFu) == 0) continue;
            const char* nm = a_name(static_cast<int>(a_rec[8 + q]));
            if (!nm) return false;
            a_out.nm[a_out.c] = nm;
            a_out.h[a_out.c++] = hh;
        }
        return true;
    }
    inline bool SameNamed(const NamedRec& a_x, const NamedRec& a_y) {
        if (a_x.c != a_y.c) return false;
        bool used[4]{};
        for (int i = 0; i < a_x.c; ++i) {
            bool f = false;
            for (int j = 0; j < a_y.c && !f; ++j)
                if (!used[j] && a_x.h[i] == a_y.h[j] && NameEqC(a_x.nm[i], a_y.nm[j])) { used[j] = true; f = true; }
            if (!f) return false;
        }
        return true;
    }

    inline std::uint64_t TubeSig(const Tube& a_tb, const M::Target& a_t, const std::uint8_t* a_block, bool& a_ok) {
        std::uint64_t h = 1469598103934665603ull;
        a_ok = true;
        auto put = [&](std::uint8_t x) { h = (h ^ x) * 1099511628211ull; };
        for (int v = 0; v < a_t.n; ++v) {
            const std::uint8_t* rec = a_block + static_cast<std::size_t>(v) * a_t.stride + a_t.skinOff;
            std::uint32_t       e[4]{};
            int                 c = 0;
            for (int q = 0; q < 4; ++q) {
                const std::uint16_t hh = HalfAt(rec, q);
                if ((hh & 0x7FFFu) == 0) continue;
                const int b = rec[8 + q];
                if (b >= a_t.nb || b >= static_cast<int>(a_tb.code.size())) { a_ok = false; return 0; }
                const std::uint32_t k = (static_cast<std::uint32_t>(a_tb.code[static_cast<std::size_t>(b)]) << 16) | hh;
                int i = c++;
                for (; i > 0 && e[i - 1] > k; --i) e[i] = e[i - 1];
                e[i] = k;
            }
            put(static_cast<std::uint8_t>(c));
            for (int i = 0; i < c; ++i) {
                const std::uint32_t cd = e[i] >> 16, hh = e[i] & 0xFFFFu;
                put(static_cast<std::uint8_t>(cd & 0xFFu)); put(static_cast<std::uint8_t>(cd >> 8)); put(static_cast<std::uint8_t>(hh & 0xFFu)); put(static_cast<std::uint8_t>(hh >> 8));
            }
        }
        return h;
    }

    inline const char* ApplyTube(const Map& a_m, const Tube& a_tb, const M::Target& a_t, std::uint8_t* a_block, std::uint8_t* a_edited, const SkinView* a_skin, TubeStats& a_st, int a_tol = 0) {
        a_st = TubeStats{};
        if (!a_m.ok) return "the orifice map is not loaded";
        if (!a_block || !a_t.names || a_t.n <= 0 || a_t.stride <= 0 || a_t.skinOff < 12 || a_t.skinOff + 12 > a_t.stride) return "the inner shape's layout is not whole";
        if (a_t.n != static_cast<int>(a_tb.n) || a_t.nb != static_cast<int>(a_tb.nbShape)) return "its point count / bone count are not the map's (another inner mesh)";
        if (a_t.stride != a_tb.stride || a_t.skinOff != a_tb.skinOff) return "its vertex layout (stride / skin offset) is not the map's";
        if (a_t.nb + a_tb.np > 255) return "its bones + PPB's would pass 255 (a vertex names its bones with one byte)";
        int idx[256];
        for (int& x : idx) x = -1;
        for (int b = 0; b < a_t.nb; ++b) {
            const std::uint16_t c = a_tb.code[static_cast<std::size_t>(b)];
            if (c >= a_m.names.size() || !NameEq(a_t.names[b], a_m.names[c])) return "its bone list is not the map's (by name, in skin order) - another inner mesh";
            if (idx[c] >= 0) return "its bone list names one bone twice";
            idx[c] = b;
        }
        bool sok = false;
        a_st.sigOk = TubeSig(a_tb, a_t, a_block, sok) == a_tb.sig && sok;
        if (!a_st.sigOk && (a_tol <= 0 || !sok)) return "its points' weights are not the map's (the signature of every point's record: another body / another BodySlide weight set)";
        a_st.rows = static_cast<int>(a_tb.rows.size());
        for (int i = 0; i < a_st.rows; ++i) {
            const Row&          r   = a_tb.rows[static_cast<std::size_t>(i)];
            const std::uint8_t* rec = a_block + static_cast<std::size_t>(r.v) * a_t.stride + a_t.skinOff;
            int                 have = 0, off = 0;
            bool                ok   = true;
            for (int q = 0; q < 4 && ok; ++q) {
                const std::uint16_t h = HalfAt(rec, q);
                if ((h & 0x7FFFu) == 0) continue;
                ++have;
                const int b     = rec[8 + q];
                bool      found = false;
                for (int e = 0; e < r.nb && !found; ++e) {
                    if (idx[r.before[e].code] != b) continue;
                    const int s = HalfSteps(r.before[e].half, h);
                    if (s > a_tol) continue;
                    found = true;
                    off   = (std::max)(off, s);
                }
                ok = found && b < a_t.nb;
            }
            if (!ok || have != r.nb) { ++a_st.mismatch; if (a_st.firstBad < 0) a_st.firstBad = static_cast<int>(r.v); }
            else if (off) { ++a_st.close; a_st.closeMax = (std::max)(a_st.closeMax, off); }
        }
        if (a_st.mismatch) return "its points' records are not the map's (another body / another BodySlide weight set) - nothing of it written";
        for (const Row& r : a_tb.rows)
            for (int e = 0; e < r.na; ++e)
                if (!(r.after[e].code & 0x8000u) && idx[r.after[e].code] < 0) return "a bone the map's new records keep is not one of its skin's";
        for (const Row& r : a_tb.rows) {
            std::uint8_t* rec = a_block + static_cast<std::size_t>(r.v) * a_t.stride + a_t.skinOff;
            std::uint8_t  nr[12]{};
            for (int e = 0; e < r.na; ++e) {
                const Ent& en = r.after[e];
                const int  b  = (en.code & 0x8000u) ? a_t.nb + static_cast<int>(en.code & 0x7FFFu) : idx[en.code];
                std::memcpy(nr + 2 * e, &en.half, 2);
                nr[8 + e] = static_cast<std::uint8_t>(b);
            }
            std::memcpy(rec, nr, 12);
            if (a_edited) a_edited[r.v] = 1;
            ++a_st.written;
        }
        auto tubeName = [&](int a_b) -> const char* {
            if (a_b < a_t.nb) return a_t.names[a_b];
            const int j = a_b - a_t.nb;
            return j < a_tb.np ? a_m.bone[a_tb.k25[j]].c_str() : nullptr;
        };
        for (int v = 0; v < a_t.n; ++v) {
            const std::uint8_t* rec = a_block + static_cast<std::size_t>(v) * a_t.stride + a_t.skinOff;
            for (int q = 0; q < 4; ++q) {
                const int j = static_cast<int>(rec[8 + q]) - a_t.nb;
                if ((HalfAt(rec, q) & 0x7FFFu) && j >= 0 && j < a_tb.np) ++a_st.perBone[a_tb.k25[j]];
            }
        }
        for (const Weld& w : a_tb.weld) ++(w.kind == 0 ? a_st.edge : w.kind == 1 ? a_st.sewn : a_st.inner);
        if (!a_skin) return nullptr;
        if (!a_skin->block || !a_skin->names || a_skin->stride <= 0 || a_skin->skinOff < 12 || a_skin->skinOff + 12 > a_skin->stride) return "her skin's block (the seam's other side) is not whole";
        auto skinName = [&](int a_b) -> const char* { return a_b < a_skin->nb ? a_skin->names[a_b] : nullptr; };
        a_st.seam = true;
        for (const Weld& w : a_tb.weld) {
            NamedRec            x, y;
            bool                ok = false;
            const std::uint8_t* rb = a_block + static_cast<std::size_t>(w.b) * a_t.stride + a_t.skinOff;
            if (w.kind == 0) {
                if (static_cast<int>(w.a) < a_skin->n) {
                    const std::uint8_t* ra = a_skin->block + static_cast<std::size_t>(w.a) * a_skin->stride + a_skin->skinOff;
                    ok = ReadNamed(ra, skinName, x) && ReadNamed(rb, tubeName, y) && SameNamed(x, y);
                }
            } else {
                const std::uint8_t* ra = a_block + static_cast<std::size_t>(w.a) * a_t.stride + a_t.skinOff;
                ok = ReadNamed(ra, tubeName, x) && ReadNamed(rb, tubeName, y) && SameNamed(x, y);
            }
            if (!ok) {
                ++a_st.bad;
                if (a_st.firstBadKind < 0) { a_st.firstBadKind = w.kind; a_st.firstBadA = static_cast<int>(w.a); a_st.firstBadB = static_cast<int>(w.b); }
            }
        }
        if (a_st.bad) return "THE SEAM WOULD SPLIT: welded pairs differ after the write (her skin as written vs this inner mesh's new records, by name) - nothing of it written";
        return nullptr;
    }

    inline void SkinToBone(const float a_pel13[13], const float a_rest[3], float a_out13[13]) {
        std::memcpy(a_out13, a_pel13, 13 * sizeof(float));
        for (int i = 0; i < 3; ++i) a_out13[9 + i] = a_pel13[9 + i] - a_rest[i];
    }

    inline void BoneRecord(const float a_pel13[13], const float a_rest[3], const M::Target& a_t, const std::uint8_t* a_block, const std::uint8_t* a_edited, int a_id,
                           std::uint8_t a_out[0x70]) {
        std::memset(a_out, 0, 0x70);
        float xf[13];
        SkinToBone(a_pel13, a_rest, xf);
        std::memcpy(a_out, xf, 52);
        double R[9], tt[3];
        for (int i = 0; i < 9; ++i) R[i] = xf[i];
        for (int i = 0; i < 3; ++i) tt[i] = xf[9 + i];
        const double s = xf[12];
        double mn[3]{}, mx[3]{};
        int    cnt = 0;
        auto qOf = [&](int v, double q[3]) {
            float pf[3];
            std::memcpy(pf, a_block + static_cast<std::size_t>(v) * a_t.stride, 12);
            const double P[3] = { pf[0], pf[1], pf[2] };
            for (int i = 0; i < 3; ++i) q[i] = s * (P[0] * R[3 * i] + P[1] * R[3 * i + 1] + P[2] * R[3 * i + 2]) + tt[i];
        };
        auto carries = [&](int v) {
            const std::uint8_t* sk = a_block + static_cast<std::size_t>(v) * a_t.stride + a_t.skinOff;
            for (int q = 0; q < 4; ++q)
                if (sk[8 + q] == a_id && M::HalfToDouble(HalfAt(sk, q)) > 0.0) return true;
            return false;
        };
        for (int v = 0; v < a_t.n; ++v) {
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
            for (int v = 0; v < a_t.n; ++v) {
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

    struct Seam {
        int                                                 variant{ -1 };
        std::string                                         tag, vShape;
        std::uint32_t                                       vN{ 0 };
        std::vector<std::uint32_t>                          rim, anus, vRim;
        std::vector<std::pair<std::uint32_t, std::uint32_t>> vSewn;
    };
    inline const char* SeamOf(const Map& a_m, int a_n, int a_nb, Seam& a_out) {
        a_out = Seam{};
        if (!a_m.ok) return "the orifice map is not loaded";
        for (std::size_t i = 0; i < a_m.var.size() && a_out.variant < 0; ++i)
            if (static_cast<int>(a_m.var[i].n) == a_n && static_cast<int>(a_m.var[i].nbShape) == a_nb) { a_out.variant = static_cast<int>(i); a_out.tag = a_m.var[i].tag; }
        if (a_out.variant < 0) return "her body file is no topology of the orifice map (its point count + its skin's bone count)";
        const Tube* tv = nullptr;
        const Tube* ta = nullptr;
        for (const Tube& T : a_m.tube) {
            if (T.variant != a_out.variant) continue;
            if (T.opening == 0 && !tv) tv = &T;
            else if (T.opening == 1 && !ta) ta = &T;
        }
        if (!tv || !ta) return "the orifice map holds no welded seam for her topology (no tube section: a PPBORF2 map)";
        for (const Weld& w : tv->weld) {
            if (w.kind == 0) { a_out.rim.push_back(w.a); a_out.vRim.push_back(w.b); }
            else if (w.kind == 1) a_out.vSewn.emplace_back(w.a, w.b);
        }
        for (const Weld& w : ta->weld)
            if (w.kind == 0) a_out.anus.push_back(w.a);
        for (auto* v : { &a_out.rim, &a_out.anus, &a_out.vRim }) {
            std::sort(v->begin(), v->end());
            v->erase(std::unique(v->begin(), v->end()), v->end());
        }
        a_out.vShape = tv->shape;
        a_out.vN     = tv->n;
        if (a_out.rim.empty() || a_out.anus.empty()) return "the orifice map welds no rim / anus point for her topology";
        return nullptr;
    }
}
