// BodyDiskCore.h - reads a BodySlide body, its .tri morphs and the slider values from disk
#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace BodyDiskCore
{

    inline float HalfToFloat(std::uint16_t h)
    {
        const std::uint32_t s = (h & 0x8000u) << 16;
        std::uint32_t e = (h >> 10) & 0x1Fu, m = h & 0x3FFu, f;
        if (e == 0) {
            if (!m) f = s;
            else { e = 113; while (!(m & 0x400u)) { m <<= 1; --e; } m &= 0x3FFu; f = s | (e << 23) | (m << 13); }
        } else if (e == 31) f = s | 0x7F800000u | (m << 13);
        else f = s | ((e + 112u) << 23) | (m << 13);
        float out; std::memcpy(&out, &f, 4); return out;
    }

    inline std::uint16_t FloatToHalf(float v)
    {
        std::uint32_t x; std::memcpy(&x, &v, 4);
        const std::uint32_t sign = (x >> 16) & 0x8000u;
        const std::uint32_t ax   = x & 0x7FFFFFFFu;
        if (ax >= 0x47800000u) return static_cast<std::uint16_t>(sign | (ax > 0x7F800000u ? 0x7E00u : 0x7C00u));
        if (ax < 0x38800000u) {
            if (ax < 0x33000000u) return static_cast<std::uint16_t>(sign);
            const std::uint32_t m = (ax & 0x7FFFFFu) | 0x800000u;
            const int           e = 113 - static_cast<int>(ax >> 23);
            std::uint32_t       h = m >> (e + 1);
            const std::uint32_t rem = m & ((1u << (e + 1)) - 1u), half = 1u << e;
            if (rem > half || (rem == half && (h & 1u))) ++h;
            return static_cast<std::uint16_t>(sign | h);
        }
        std::uint32_t h = ((ax - 0x38000000u) >> 13);
        const std::uint32_t rem = ax & 0x1FFFu;
        if (rem > 0x1000u || (rem == 0x1000u && (h & 1u))) ++h;
        return static_cast<std::uint16_t>(sign | h);
    }
    inline bool IEq(const std::string& a, const std::string& b)
    {
        if (a.size() != b.size()) return false;
        for (std::size_t i = 0; i < a.size(); ++i) {
            char x = a[i], y = b[i];
            if (x >= 'A' && x <= 'Z') x = static_cast<char>(x + 32);
            if (y >= 'A' && y <= 'Z') y = static_cast<char>(y + 32);
            if (x != y) return false;
        }
        return true;
    }
    inline std::string Lower(std::string s)
    {
        for (char& c : s) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + 32);
        return s;
    }

    struct Reader {
        const std::uint8_t* d{ nullptr };
        std::size_t         n{ 0 };
        bool Has(std::size_t o, std::size_t k) const { return o <= n && k <= n - o; }
        std::uint8_t  U8(std::size_t o) const { return d[o]; }
        std::uint16_t U16(std::size_t o) const { std::uint16_t v; std::memcpy(&v, d + o, 2); return v; }
        std::uint32_t U32(std::size_t o) const { std::uint32_t v; std::memcpy(&v, d + o, 4); return v; }
        std::int32_t  I32(std::size_t o) const { std::int32_t v; std::memcpy(&v, d + o, 4); return v; }
        std::uint64_t U64(std::size_t o) const { std::uint64_t v; std::memcpy(&v, d + o, 8); return v; }
        float         F32(std::size_t o) const { float v; std::memcpy(&v, d + o, 4); return v; }
    };

    struct NifBlock { std::string type; std::size_t off{ 0 }; std::uint32_t size{ 0 }; };
    struct NifShape { std::string name; int block{ -1 }; int skinRef{ -1 }; int shaderRef{ -1 }; std::uint64_t vdesc{ 0 }; };
    struct NifInfo {
        std::uint32_t            version{ 0 }, userVersion{ 0 }, bsver{ 0 };
        std::vector<NifBlock>    blocks;
        std::vector<std::string> strings;
        std::string              bodyTri;
        std::vector<NifShape>    shapes;
    };
    inline const std::string* NifStr(const NifInfo& a_n, std::int32_t a_i)
    {
        return (a_i >= 0 && static_cast<std::size_t>(a_i) < a_n.strings.size()) ? &a_n.strings[static_cast<std::size_t>(a_i)] : nullptr;
    }

    inline bool ReadNifInfo(const std::uint8_t* a_d, std::size_t a_n, NifInfo& out, std::string& why)
    {
        out = NifInfo{};
        Reader r{ a_d, a_n };
        std::size_t o = 0;
        while (o < a_n && a_d[o] != '\n') ++o;
        if (o >= a_n || o > 64) { why = "header line"; return false; }
        ++o;
        if (!r.Has(o, 17)) { why = "header"; return false; }
        out.version = r.U32(o); o += 4;
        o += 1;                                                      // endian
        out.userVersion = r.U32(o); o += 4;
        const std::uint32_t nb = r.U32(o); o += 4;
        out.bsver = r.U32(o); o += 4;
        if (out.version != 0x14020007u) { why = "version (not 20.2.0.7)"; return false; }
        if (nb == 0 || nb > 65536) { why = "block count"; return false; }
        for (int k = 0; k < (out.bsver > 130 ? 4 : 3); ++k) {
            if (!r.Has(o, 1)) { why = "export strings"; return false; }
            o += 1 + static_cast<std::size_t>(a_d[o]);
        }
        if (!r.Has(o, 2)) { why = "type count"; return false; }
        const std::uint16_t nt = r.U16(o); o += 2;
        std::vector<std::string> types(nt);
        for (std::uint16_t t = 0; t < nt; ++t) {
            if (!r.Has(o, 4)) { why = "type length"; return false; }
            const std::uint32_t ln = r.U32(o); o += 4;
            if (ln > 256 || !r.Has(o, ln)) { why = "type name"; return false; }
            types[t].assign(reinterpret_cast<const char*>(a_d + o), ln);
            o += ln;
        }
        if (!r.Has(o, 6ull * nb)) { why = "block tables"; return false; }
        const std::size_t tidx = o; o += 2ull * nb;
        const std::size_t bsz  = o; o += 4ull * nb;
        if (!r.Has(o, 8)) { why = "string count"; return false; }
        const std::uint32_t ns = r.U32(o); o += 8;
        if (ns > 1u << 20) { why = "string count bound"; return false; }
        out.strings.resize(ns);
        for (std::uint32_t k = 0; k < ns; ++k) {
            if (!r.Has(o, 4)) { why = "string length"; return false; }
            const std::uint32_t ln = r.U32(o); o += 4;
            if (!r.Has(o, ln)) { why = "string body"; return false; }
            out.strings[k].assign(reinterpret_cast<const char*>(a_d + o), ln);
            o += ln;
        }
        if (!r.Has(o, 4)) { why = "group count"; return false; }
        const std::uint32_t ng = r.U32(o); o += 4;
        if (!r.Has(o, 4ull * ng)) { why = "groups"; return false; }
        o += 4ull * ng;
        out.blocks.resize(nb);
        for (std::uint32_t b = 0; b < nb; ++b) {
            const std::uint16_t ti = static_cast<std::uint16_t>(r.U16(tidx + 2ull * b) & 0x7FFFu);
            const std::uint32_t sz = r.U32(bsz + 4ull * b);
            if (ti >= nt || !r.Has(o, sz)) { why = "block " + std::to_string(b) + " out of the file"; return false; }
            out.blocks[b].type = types[ti];
            out.blocks[b].off  = o;
            out.blocks[b].size = sz;
            o += sz;
        }
        for (std::uint32_t b = 0; b < nb; ++b) {
            const NifBlock& bk = out.blocks[b];
            if (bk.type == "NiStringExtraData" && bk.size >= 8) {
                const std::string* nm  = NifStr(out, r.I32(bk.off));
                const std::string* val = NifStr(out, static_cast<std::int32_t>(r.U32(bk.off + 4)));
                if (nm && val && IEq(*nm, "BODYTRI") && out.bodyTri.empty()) out.bodyTri = *val;
            } else if (bk.type == "BSTriShape" || bk.type == "BSSubIndexTriShape" || bk.type == "BSDynamicTriShape") {
                std::size_t p = bk.off;
                const std::size_t end = bk.off + bk.size;
                if (p + 8 > end) continue;
                NifShape s;
                const std::int32_t ni = r.I32(p);
                const std::uint32_t nex = r.U32(p + 4);
                p += 8;
                if (nex > 4096 || p + 4ull * nex > end) continue;
                p += 4ull * nex;
                p += 4 + 4 + 12 + 36 + 4 + 4;
                p += 16;
                if (p + 12 + 8 + 8 > end) continue;
                s.skinRef   = r.I32(p);
                s.shaderRef = r.I32(p + 4);
                p += 12;
                s.vdesc     = r.U64(p);
                const std::string* nm = NifStr(out, ni);
                s.name  = nm ? *nm : std::string();
                s.block = static_cast<int>(b);
                if (s.skinRef >= 0 && static_cast<std::uint32_t>(s.skinRef) < nb) out.shapes.push_back(std::move(s));
            }
        }
        return true;
    }

    struct NifPart {
        int numVerts{ 0 }, numBones{ 0 };
        std::vector<std::uint16_t> bones, vmap;
    };
    struct NifSkin {
        std::string                shape;
        int                        n{ 0 }, stride{ 0 };
        std::uint64_t              vdesc{ 0 };
        bool                       declaredHalf{ false };
        std::vector<std::uint8_t>  raw;
        std::vector<NifPart>       parts;
        bool                       partsOk{ false };
        std::vector<std::string>   boneNames;
        std::vector<std::uint8_t>  boneValid;
    };

    inline bool ReadOnePart(const Reader& r, std::size_t& o, std::size_t end, NifPart& p, bool a_vdescIfGlobal)
    {
        if (o + 10 > end) return false;
        p.numVerts = r.U16(o);
        const int ntri = r.U16(o + 2);
        p.numBones = r.U16(o + 4);
        const int nstrip = r.U16(o + 6);
        const int nw = r.U16(o + 8);
        o += 10;
        if (o + 2ull * p.numBones > end) return false;
        p.bones.resize(static_cast<std::size_t>(p.numBones));
        for (int k = 0; k < p.numBones; ++k) p.bones[static_cast<std::size_t>(k)] = r.U16(o + 2ull * k);
        o += 2ull * p.numBones;
        if (o + 1 > end) return false;
        const bool hasMap = r.U8(o) != 0; o += 1;
        if (hasMap) {
            if (o + 2ull * p.numVerts > end) return false;
            p.vmap.resize(static_cast<std::size_t>(p.numVerts));
            for (int k = 0; k < p.numVerts; ++k) p.vmap[static_cast<std::size_t>(k)] = r.U16(o + 2ull * k);
            o += 2ull * p.numVerts;
        }
        if (o + 1 > end) return false;
        const bool hasW = r.U8(o) != 0; o += 1;
        if (hasW) {
            const std::size_t k = 4ull * p.numVerts * nw;
            if (o + k > end) return false;
            o += k;
        }
        if (o + 2ull * nstrip > end) return false;
        std::size_t stripSum = 0;
        for (int k = 0; k < nstrip; ++k) stripSum += r.U16(o + 2ull * k);
        o += 2ull * nstrip;
        if (o + 1 > end) return false;
        const bool hasFaces = r.U8(o) != 0; o += 1;
        if (hasFaces) {
            const std::size_t k = nstrip ? 2ull * stripSum : 6ull * ntri;
            if (o + k > end) return false;
            o += k;
        }
        if (o + 1 > end) return false;
        const bool hasBi = r.U8(o) != 0; o += 1;
        if (hasBi) {
            const std::size_t k = 1ull * p.numVerts * nw;
            if (o + k > end) return false;
            o += k;
        }
        if (o + 2 > end) return false;
        o += 1;
        const bool globalVB = r.U8(o) != 0; o += 1;
        if (!a_vdescIfGlobal || globalVB) {
            if (o + 8 + 6ull * ntri > end) return false;
            o += 8 + 6ull * ntri;
        }
        return true;
    }
    inline bool ReadNifSkin(const std::uint8_t* a_d, std::size_t a_n, const NifInfo& a_info, const NifShape& a_shape, NifSkin& out,
                            std::string& why)
    {
        out = NifSkin{};
        Reader r{ a_d, a_n };
        out.shape = a_shape.name;
        if (a_shape.skinRef < 0 || static_cast<std::size_t>(a_shape.skinRef) >= a_info.blocks.size()) { why = "no skin instance"; return false; }
        const NifBlock& si = a_info.blocks[static_cast<std::size_t>(a_shape.skinRef)];
        if (si.type != "NiSkinInstance" && si.type != "BSDismemberSkinInstance") { why = "skin block is a " + si.type; return false; }
        if (si.size < 16) { why = "skin instance size"; return false; }
        const std::int32_t partRef = r.I32(si.off + 4);
        const std::uint32_t nbones = r.U32(si.off + 12);
        if (nbones > 4096 || 16ull + 4ull * nbones > si.size) { why = "skin instance bones"; return false; }
        out.boneNames.resize(nbones);
        out.boneValid.assign(nbones, 0);
        for (std::uint32_t k = 0; k < nbones; ++k) {
            const std::int32_t ref = r.I32(si.off + 16 + 4ull * k);
            if (ref < 0 || static_cast<std::size_t>(ref) >= a_info.blocks.size()) continue;
            const NifBlock& nb = a_info.blocks[static_cast<std::size_t>(ref)];
            if (nb.size < 4) continue;
            const std::string* nm = NifStr(a_info, r.I32(nb.off));
            out.boneValid[k] = 1;
            if (nm) out.boneNames[k] = *nm;
        }
        if (partRef < 0 || static_cast<std::size_t>(partRef) >= a_info.blocks.size()) { why = "no skin partition"; return false; }
        const NifBlock& sp = a_info.blocks[static_cast<std::size_t>(partRef)];
        if (sp.type != "NiSkinPartition") { why = "partition block is a " + sp.type; return false; }
        if (a_info.bsver != 100) { why = "bsver " + std::to_string(a_info.bsver) + " (the SSE partition layout is bsver 100)"; return false; }
        if (sp.size < 20) { why = "partition size"; return false; }
        const std::size_t end = sp.off + sp.size;
        const std::uint32_t nparts = r.U32(sp.off);
        const std::uint32_t dsize  = r.U32(sp.off + 4);
        const std::uint32_t vsize  = r.U32(sp.off + 8);
        out.vdesc = r.U64(sp.off + 12);
        if (vsize < 12 || vsize > 96 || dsize % vsize != 0 || sp.off + 20ull + dsize > end) { why = "partition vertex block"; return false; }
        out.n      = static_cast<int>(dsize / vsize);
        out.stride = static_cast<int>(vsize);
        out.declaredHalf = ((out.vdesc >> 44) & 0x400u) == 0;
        if (out.n < 500 || out.n > 65535) { why = "vertex count " + std::to_string(out.n); return false; }
        out.raw.assign(a_d + sp.off + 20, a_d + sp.off + 20 + dsize);

        for (int variant = 0; variant < 2 && !out.partsOk; ++variant) {
            std::size_t o = sp.off + 20ull + dsize;
            std::vector<NifPart> parts(nparts < 256 ? nparts : 0u);
            bool ok = nparts > 0 && nparts < 256;
            for (std::uint32_t k = 0; ok && k < nparts; ++k) ok = ReadOnePart(r, o, end, parts[k], variant == 1);
            if (ok && o == end) { out.parts = std::move(parts); out.partsOk = true; }
        }
        return true;
    }

    struct TriMorph {
        std::string                name;
        float                      mult{ 0.f };
        std::vector<std::uint16_t> vid;
        std::vector<float>         dlt;
    };
    struct TriShape {
        bool                  found{ false }, uvFound{ false };
        std::vector<TriMorph> vtx, uv;
        std::size_t           parsedTo{ 0 }, fileSize{ 0 };
        int                   nShapes{ 0 };
    };

    inline bool ReadTri(const std::uint8_t* a_d, std::size_t a_n, const std::string& a_shape, TriShape& out, std::string& why)
    {
        out = TriShape{};
        out.fileSize = a_n;
        Reader r{ a_d, a_n };
        if (!r.Has(0, 6) || std::memcmp(a_d, "PIRT", 4) != 0) { why = "not a PIRT file"; return false; }
        std::size_t o = 4;
        const int sc = r.U16(o); o += 2;
        out.nShapes = sc;
        auto section = [&](int a_comp, bool& a_found, std::vector<TriMorph>& a_dst, int a_count) -> bool {
            for (int s = 0; s < a_count; ++s) {
                if (!r.Has(o, 1)) { why = "shape name length"; return false; }
                const std::size_t ln = a_d[o]; o += 1;
                if (!r.Has(o, ln + 2)) { why = "shape name"; return false; }
                const std::string sname(reinterpret_cast<const char*>(a_d + o), ln); o += ln;
                const int mc = r.U16(o); o += 2;
                const bool mine = !a_found && IEq(sname, a_shape);
                for (int m = 0; m < mc; ++m) {
                    if (!r.Has(o, 1)) { why = "morph name length"; return false; }
                    const std::size_t ml = a_d[o]; o += 1;
                    if (!r.Has(o, ml + 6)) { why = "morph header"; return false; }
                    TriMorph tm;
                    if (mine) tm.name.assign(reinterpret_cast<const char*>(a_d + o), ml);
                    o += ml;
                    tm.mult = r.F32(o); o += 4;
                    const std::size_t vc = r.U16(o); o += 2;
                    const std::size_t rowB = 2 + 2ull * a_comp;
                    if (!r.Has(o, vc * rowB)) { why = "morph rows"; return false; }
                    if (mine) {
                        tm.vid.resize(vc);
                        tm.dlt.resize(vc * static_cast<std::size_t>(a_comp));
                        for (std::size_t k = 0; k < vc; ++k) {
                            const std::size_t q = o + k * rowB;
                            tm.vid[k] = r.U16(q);
                            for (int c = 0; c < a_comp; ++c) {
                                std::int16_t w; std::memcpy(&w, a_d + q + 2 + 2 * c, 2);
                                tm.dlt[k * static_cast<std::size_t>(a_comp) + static_cast<std::size_t>(c)] = static_cast<float>(w) * tm.mult;
                            }
                        }
                        a_dst.push_back(std::move(tm));
                    }
                    o += vc * rowB;
                }
                if (mine) a_found = true;
            }
            return true;
        };
        if (!section(3, out.found, out.vtx, sc)) return false;
        if (r.Has(o, 2)) {
            const int usc = r.U16(o); o += 2;
            if (!section(2, out.uvFound, out.uv, usc)) return false;
        }
        out.parsedTo = o;
        return true;
    }

    struct Vtx { float x, y, z; int g[4]; float w[4]; };
    struct VertexSet {
        int                      n{ 0 };
        std::vector<Vtx>         v;
        std::vector<float>       uv;
        bool                     uvOk{ false };
        int                      maxG{ 0 };
        std::vector<int>         accN;
        std::vector<std::string> boneName;
        std::string              mesh;
        int                      src{ 0 };
        int                      stride{ 0 };
        int                      uvOff{ -1 };
    };

    inline bool Plausible(const std::uint8_t* data, int n, int stride, bool half)
    {
        if (!data || n < 24 || stride < (half ? 8 : 12) || stride > 96) return false;
        float mnz = 1e9f, mxz = -1e9f;
        for (int k = 0; k < 24; ++k) {
            const int i = static_cast<int>(static_cast<std::int64_t>(k) * (n - 1) / 23);
            const std::uint8_t* p = data + static_cast<std::size_t>(i) * stride;
            float v[3];
            if (half) {
                std::uint16_t h[3]; std::memcpy(h, p, 6);
                v[0] = HalfToFloat(h[0]); v[1] = HalfToFloat(h[1]); v[2] = HalfToFloat(h[2]);
            } else std::memcpy(v, p, 12);
            for (float c : v)
                if (!std::isfinite(c) || c < -500.f || c > 500.f) return false;
            if (v[2] < mnz) mnz = v[2];
            if (v[2] > mxz) mxz = v[2];
        }
        return (mxz - mnz) > 5.f;
    }

    inline bool PlausibleGen(const std::uint8_t* data, int n, int stride, bool half)
    {
        if (!data || n < 24 || stride < (half ? 8 : 12) || stride > 96) return false;
        float mn[3] = { 1e9f, 1e9f, 1e9f }, mx[3] = { -1e9f, -1e9f, -1e9f };
        for (int k = 0; k < 24; ++k) {
            const int i = static_cast<int>(static_cast<std::int64_t>(k) * (n - 1) / 23);
            const std::uint8_t* p = data + static_cast<std::size_t>(i) * stride;
            float v[3];
            if (half) {
                std::uint16_t h[3]; std::memcpy(h, p, 6);
                v[0] = HalfToFloat(h[0]); v[1] = HalfToFloat(h[1]); v[2] = HalfToFloat(h[2]);
            } else std::memcpy(v, p, 12);
            for (float c : v)
                if (!std::isfinite(c) || c < -500.f || c > 500.f) return false;
            for (int c = 0; c < 3; ++c) {
                if (v[c] < mn[c]) mn[c] = v[c];
                if (v[c] > mx[c]) mx[c] = v[c];
            }
        }
        return (mx[0] - mn[0]) > 5.f || (mx[1] - mn[1]) > 5.f || (mx[2] - mn[2]) > 5.f;
    }
    struct DecodeNote { bool half{ false }; int skinOff{ -1 }, wFmt{ 0 }, wFirst{ 1 }, idxMode{ 0 }, score{ 0 }, scoreG{ 0 }, scoreL{ 0 }, uvOff{ -1 };
                        bool genRule{ false };
    };

    inline bool DecodeSkin(const NifSkin& a_s, VertexSet& out, DecodeNote& note, std::string& why, bool a_genPart = false)
    {
        out = VertexSet{};
        note = DecodeNote{};
        const int n = a_s.n, stride = a_s.stride;
        const std::uint8_t* data = a_s.raw.data();
        bool half = a_s.declaredHalf;
        if (!Plausible(data, n, stride, half)) {
            half = !half;
            if (!Plausible(data, n, stride, half)) {
                if (!a_genPart) { why = "positions not plausible (either precision)"; return false; }
                half = a_s.declaredHalf;
                if (!PlausibleGen(data, n, stride, half)) {
                    half = !half;
                    if (!PlausibleGen(data, n, stride, half)) { why = "positions not plausible (either precision)"; return false; }
                }
                note.genRule = true;
            }
        }
        note.half = half;
        std::vector<std::uint8_t> vpart(static_cast<std::size_t>(n), 0);
        int maxG = 0;
        if (a_s.partsOk) {
            if (a_s.parts.size() > 1)
                for (std::size_t pi = 0; pi < a_s.parts.size() && pi < 255; ++pi)
                    for (std::size_t j = 0; j < a_s.parts[pi].vmap.size(); ++j) {
                        const int gv = a_s.parts[pi].vmap[j];
                        if (gv >= 0 && gv < n) vpart[static_cast<std::size_t>(gv)] = static_cast<std::uint8_t>(pi);
                    }
            for (const auto& pp : a_s.parts)
                for (std::uint16_t b : pp.bones) if (b > maxG) maxG = b;
        } else {
            maxG = static_cast<int>(a_s.boneNames.size()) - 1;
        }
        if (maxG > 511) maxG = 511;
        if (maxG < 0) { why = "no bones"; return false; }
        auto readW = [&](const std::uint8_t* q, int k, int fmt) -> float {
            std::uint16_t raw; std::memcpy(&raw, q + 2 * k, 2);
            return fmt == 0 ? HalfToFloat(raw) : (static_cast<float>(raw) / 65535.f);
        };
        auto boneOk = [&](int v) { return v <= maxG && static_cast<std::size_t>(v) < a_s.boneValid.size() && a_s.boneValid[static_cast<std::size_t>(v)]; };
        auto idxValid = [&](int i, const std::uint8_t* ip, int mode) -> bool {
            for (int c = 0; c < 4; ++c) {
                const int v = ip[c];
                if (mode == 0) {
                    if (!boneOk(v)) return false;
                } else {
                    if (!a_s.partsOk) return false;
                    const auto& pp = a_s.parts[vpart[static_cast<std::size_t>(i)]];
                    if (pp.bones.empty() || v >= pp.numBones) return false;
                }
            }
            return true;
        };
        int skinOff = -1, wFmt = 0, wFirst = 1, idxMode = 0, bestOk = 0;
        int scoreOf[2] = { 0, 0 };
        for (int off = 0; off + 12 <= stride; off += 4)
            for (int fmt = 0; fmt < 2; ++fmt)
                for (int wf = 0; wf < 2; ++wf)
                    for (int im = 0; im < 2; ++im) {
                        int ok = 0;
                        for (int k = 0; k < 32; ++k) {
                            const int i = static_cast<int>(static_cast<std::int64_t>(k) * (n - 1) / 31);
                            const std::uint8_t* p  = data + static_cast<std::size_t>(i) * stride + off;
                            const std::uint8_t* wp = wf ? p : p + 4;
                            const std::uint8_t* ip = wf ? p + 8 : p;
                            float sum = 0.f; bool fin = true;
                            for (int c = 0; c < 4; ++c) {
                                const float v = readW(wp, c, fmt);
                                if (!std::isfinite(v) || v < -0.01f || v > 1.01f) fin = false;
                                sum += v;
                            }
                            if (fin && sum > 0.95f && sum < 1.05f && idxValid(i, ip, im)) ++ok;
                        }
                        if (ok > scoreOf[im]) scoreOf[im] = ok;
                        if (ok > bestOk) { bestOk = ok; skinOff = off; wFmt = fmt; wFirst = wf; idxMode = im; }
                    }
        note.skinOff = skinOff; note.wFmt = wFmt; note.wFirst = wFirst; note.idxMode = idxMode; note.score = bestOk;
        note.scoreG = scoreOf[0]; note.scoreL = scoreOf[1];
        if (skinOff < 0 || bestOk < 20) { why = "skin weights not decoded (best " + std::to_string(bestOk) + "/32)"; return false; }
        out.n = n;
        out.stride = stride;
        out.maxG = maxG;
        out.v.resize(static_cast<std::size_t>(n));
        out.accN.assign(static_cast<std::size_t>(maxG) + 1, 0);
        constexpr float kW = 0.25f;
        for (int i = 0; i < n; ++i) {
            const std::uint8_t* base = data + static_cast<std::size_t>(i) * stride;
            Vtx& v = out.v[static_cast<std::size_t>(i)];
            if (half) {
                std::uint16_t h[3]; std::memcpy(h, base, 6);
                v.x = HalfToFloat(h[0]); v.y = HalfToFloat(h[1]); v.z = HalfToFloat(h[2]);
            } else {
                float f[3]; std::memcpy(f, base, 12);
                v.x = f[0]; v.y = f[1]; v.z = f[2];
            }
            const std::uint8_t* p  = base + skinOff;
            const std::uint8_t* wp = wFirst ? p : p + 4;
            const std::uint8_t* ip = wFirst ? p + 8 : p;
            for (int k = 0; k < 4; ++k) {
                v.w[k] = readW(wp, k, wFmt);
                const int loc = ip[k];
                if (idxMode == 0) v.g[k] = (loc <= maxG) ? loc : -1;
                else {
                    const auto& pp = a_s.parts[vpart[static_cast<std::size_t>(i)]];
                    v.g[k] = (loc < pp.numBones) ? pp.bones[static_cast<std::size_t>(loc)] : -1;
                }
                if (v.g[k] >= 0 && v.g[k] <= maxG && v.w[k] >= kW) ++out.accN[static_cast<std::size_t>(v.g[k])];
            }
        }
        out.boneName.assign(static_cast<std::size_t>(maxG) + 1, std::string("?"));
        for (int g = 0; g <= maxG; ++g)
            if (static_cast<std::size_t>(g) < a_s.boneNames.size() && !a_s.boneNames[static_cast<std::size_t>(g)].empty())
                out.boneName[static_cast<std::size_t>(g)] = a_s.boneNames[static_cast<std::size_t>(g)];

        int uvOff = -1;
        for (int off = 4; off + 4 <= stride && uvOff < 0; off += 2) {
            int ok = 0; float umin = 9.f, umax = -9.f, vmin = 9.f, vmax = -9.f;
            for (int k = 0; k < 24; ++k) {
                const int i = static_cast<int>(static_cast<std::int64_t>(k) * (n - 1) / 23);
                const std::uint8_t* q = data + static_cast<std::size_t>(i) * stride + off;
                std::uint16_t a, b2; std::memcpy(&a, q, 2); std::memcpy(&b2, q + 2, 2);
                const float u = HalfToFloat(a), v = HalfToFloat(b2);
                if (!std::isfinite(u) || !std::isfinite(v)) { umax = -9.f; break; }
                if (u > -0.1f && u < 1.1f && v > -0.1f && v < 1.1f) ++ok;
                if (u < umin) umin = u; if (u > umax) umax = u;
                if (v < vmin) vmin = v; if (v > vmax) vmax = v;
            }
            if (ok >= 22 && (umax - umin) > 0.05f && (vmax - vmin) > 0.05f) uvOff = off;
        }
        note.uvOff = uvOff;
        out.uvOff  = uvOff;
        if (uvOff >= 0) {
            out.uv.resize(2ull * static_cast<std::size_t>(n));
            for (int i = 0; i < n; ++i) {
                const std::uint8_t* q = data + static_cast<std::size_t>(i) * stride + uvOff;
                std::uint16_t a, b2; std::memcpy(&a, q, 2); std::memcpy(&b2, q + 2, 2);
                out.uv[2ull * static_cast<std::size_t>(i)]     = HalfToFloat(a);
                out.uv[2ull * static_cast<std::size_t>(i) + 1] = HalfToFloat(b2);
            }
            out.uvOk = true;
        }
        return true;
    }

    inline int ComposePositions(const std::vector<float>& a_base, const std::vector<TriMorph>& a_m, const std::vector<float>& a_str,
                                std::vector<float>& out)
    {
        out = a_base;
        const std::size_t nv = a_base.size() / 3;
        int used = 0;
        for (std::size_t k = 0; k < a_m.size() && k < a_str.size(); ++k) {
            const float s = a_str[k];
            if (s == 0.f || !std::isfinite(s)) continue;
            ++used;
            const TriMorph& m = a_m[k];
            for (std::size_t r = 0; r < m.vid.size(); ++r) {
                const std::size_t v = m.vid[r];
                if (v >= nv) continue;
                out[3 * v]     += m.dlt[3 * r] * s;
                out[3 * v + 1] += m.dlt[3 * r + 1] * s;
                out[3 * v + 2] += m.dlt[3 * r + 2] * s;
            }
        }
        return used;
    }

    inline void ComposeAt(const std::vector<float>& a_base, const std::vector<TriMorph>& a_m, const std::vector<float>& a_str,
                          const int* a_vids, int a_k, float* out3)
    {
        const std::size_t nv = a_base.size() / 3;
        for (int j = 0; j < a_k; ++j) {
            const int v = a_vids[j];
            for (int c = 0; c < 3; ++c) out3[3 * j + c] = (v >= 0 && static_cast<std::size_t>(v) < nv) ? a_base[3 * static_cast<std::size_t>(v) + c] : 0.f;
        }
        for (std::size_t k = 0; k < a_m.size() && k < a_str.size(); ++k) {
            const float s = a_str[k];
            if (s == 0.f || !std::isfinite(s)) continue;
            const TriMorph& m = a_m[k];
            for (std::size_t r = 0; r < m.vid.size(); ++r) {
                for (int j = 0; j < a_k; ++j) {
                    if (m.vid[r] != a_vids[j]) continue;
                    out3[3 * j]     += m.dlt[3 * r] * s;
                    out3[3 * j + 1] += m.dlt[3 * r + 1] * s;
                    out3[3 * j + 2] += m.dlt[3 * r + 2] * s;
                }
            }
        }
    }

    inline int ComposeUV(std::vector<float>& io_uv, const std::vector<TriMorph>& a_m, const std::vector<float>& a_str)
    {
        const std::size_t nv = io_uv.size() / 2;
        std::vector<std::uint8_t> moved(nv, 0);
        int used = 0;
        for (std::size_t k = 0; k < a_m.size() && k < a_str.size(); ++k) {
            const float s = a_str[k];
            if (s == 0.f || !std::isfinite(s)) continue;
            ++used;
            const TriMorph& m = a_m[k];
            for (std::size_t r = 0; r < m.vid.size(); ++r) {
                const std::size_t v = m.vid[r];
                if (v >= nv) continue;
                io_uv[2 * v]     += m.dlt[2 * r] * s;
                io_uv[2 * v + 1] += m.dlt[2 * r + 1] * s;
                moved[v] = 1;
            }
        }
        for (std::size_t v = 0; v < nv; ++v)
            if (moved[v])
                for (int c = 0; c < 2; ++c)
                    if (std::isfinite(io_uv[2 * v + c])) io_uv[2 * v + c] = HalfToFloat(FloatToHalf(io_uv[2 * v + c]));
        return used;
    }

    inline std::vector<int> MorphsTouching(const std::vector<TriMorph>& a_m, const std::vector<int>& a_vids)
    {
        std::vector<int> out;
        for (std::size_t k = 0; k < a_m.size(); ++k) {
            bool hit = false;
            for (std::size_t r = 0; r < a_m[k].vid.size() && !hit; ++r)
                for (int v : a_vids) if (a_m[k].vid[r] == v) { hit = true; break; }
            if (hit) out.push_back(static_cast<int>(k));
        }
        return out;
    }

    struct PickedBody { int shape{ -1 }; NifSkin skin; VertexSet vs; DecodeNote note; std::string why; };
    template <class Skip>
    inline bool PickBodyShape(const std::uint8_t* a_d, std::size_t a_n, const NifInfo& a_info, Skip&& a_skip, PickedBody& out)
    {
        out = PickedBody{};
        int bestN = 4000;
        std::string notes;
        for (std::size_t s = 0; s < a_info.shapes.size(); ++s) {
            const NifShape& sh = a_info.shapes[s];
            const std::string lo = Lower(sh.name);
            if (lo.find("overlay") != std::string::npos || lo.find("ovl") != std::string::npos) continue;
            if (a_skip(sh.name)) { notes += " '" + sh.name + "' npcSkipMesh;"; continue; }
            if (sh.shaderRef < 0) { notes += " '" + sh.name + "' never drawn;"; continue; }
            NifSkin sk; VertexSet vs; DecodeNote nt; std::string w;
            if (!ReadNifSkin(a_d, a_n, a_info, sh, sk, w)) { if (sk.n >= 4000) notes += " '" + sh.name + "' " + w + ";"; continue; }
            if (sk.n <= bestN) continue;
            if (!DecodeSkin(sk, vs, nt, w)) { notes += " '" + sh.name + "' " + w + ";"; continue; }
            float zlo = 1e9f, zhi = -1e9f;
            for (const Vtx& v : vs.v) { if (v.z < zlo) zlo = v.z; if (v.z > zhi) zhi = v.z; }
            const float zs = zhi - zlo;
            if (!(zs >= 55.f && zs <= 145.f && zlo > -10.f && zlo < 45.f)) { notes += " '" + sh.name + "' not a body's height;"; continue; }
            bestN = vs.n;
            out.shape = static_cast<int>(s);
            out.skin  = std::move(sk);
            out.vs    = std::move(vs);
            out.note  = nt;
        }
        out.why = notes;
        return out.shape >= 0;
    }

    constexpr float        kRingY0 = -40.f, kRingZ0 = 32.f;
    constexpr int          kRingNY = 60, kRingNZ = 72;
    constexpr std::int16_t kRingNone = 32767;
    struct RingProfile {
        std::uint16_t h[2][kRingNY * kRingNZ]{};
        std::int16_t  back[kRingNZ]{};
        int           n{ 0 };
    };
    inline bool RingArmBone(const char* a_name)
    {
        if (!a_name) return false;
        static constexpr const char* kArm[5] = { "arm", "hand", "clavicle", "finger", "thumb" };
        for (const char* p = a_name; *p; ++p)
            for (const char* w : kArm) {
                int k = 0;
                while (w[k] && p[k] && (p[k] == w[k] || p[k] == static_cast<char>(w[k] - 32))) ++k;
                if (!w[k]) return true;
            }
        return false;
    }
    inline void BuildRingProfile(const VertexSet& a_vs, RingProfile& out)
    {
        out = RingProfile{};
        for (int z = 0; z < kRingNZ; ++z) out.back[z] = kRingNone;
        std::vector<std::uint8_t> arm(static_cast<std::size_t>(a_vs.maxG) + 1, 0);
        for (int g = 0; g <= a_vs.maxG && static_cast<std::size_t>(g) < a_vs.boneName.size(); ++g)
            arm[static_cast<std::size_t>(g)] = RingArmBone(a_vs.boneName[static_cast<std::size_t>(g)].c_str()) ? 1 : 0;
        for (int i = 0; i < a_vs.n; ++i) {
            const Vtx& v = a_vs.v[static_cast<std::size_t>(i)];
            int dom = 0;
            for (int k = 1; k < 4; ++k) if (v.w[k] > v.w[dom]) dom = k;
            const int g = v.g[dom];
            if (g >= 0 && g <= a_vs.maxG && arm[static_cast<std::size_t>(g)]) continue;
            if (!(v.y >= kRingY0 && v.y < kRingY0 + kRingNY && v.z >= kRingZ0 && v.z < kRingZ0 + kRingNZ) || !std::isfinite(v.x)) continue;
            const int   cy = static_cast<int>(v.y - kRingY0), cz = static_cast<int>(v.z - kRingZ0);
            const float q  = std::fabs(v.x) * 100.f + 0.5f;
            const std::uint16_t hv = q >= 65535.f ? static_cast<std::uint16_t>(65535) : static_cast<std::uint16_t>(q);
            std::uint16_t& c = out.h[v.x < 0.f ? 0 : 1][cy * kRingNZ + cz];
            if (hv > c) c = hv;
            ++out.n;
            if (std::fabs(v.x) < 0.6f && v.y < 0.f) {
                const float by = v.y * 100.f;
                const std::int16_t b = static_cast<std::int16_t>(by < -32000.f ? -32000 : static_cast<int>(std::lround(by)));
                if (out.back[cz] == kRingNone || b < out.back[cz]) out.back[cz] = b;
            }
        }
        for (int s = 0; s < 2; ++s) {
            const std::vector<std::uint16_t> src(out.h[s], out.h[s] + kRingNY * kRingNZ);
            for (int cy = 1; cy + 1 < kRingNY; ++cy)
                for (int cz = 1; cz + 1 < kRingNZ; ++cz) {
                    if (src[static_cast<std::size_t>(cy * kRingNZ + cz)]) continue;
                    int nn = 0; std::uint16_t m = 0;
                    for (int dy = -1; dy <= 1; ++dy)
                        for (int dz = -1; dz <= 1; ++dz) {
                            const std::uint16_t v = src[static_cast<std::size_t>((cy + dy) * kRingNZ + cz + dz)];
                            if ((dy || dz) && v) { ++nn; if (v > m) m = v; }
                        }
                    if (nn >= 6) out.h[s][cy * kRingNZ + cz] = m;
                }
        }
    }

    inline float RingRowMax(const std::uint16_t* a_side, int a_cz)
    {
        if (a_cz < 0 || a_cz >= kRingNZ) return 0.f;
        std::uint16_t m = 0;
        for (int y = 0; y < kRingNY; ++y) {
            const std::uint16_t v = a_side[y * kRingNZ + a_cz];
            if (v > m) m = v;
        }
        return static_cast<float>(m) * 0.01f;
    }
    inline float RingHalfWidth(const std::uint16_t* a_side, float a_z)
    {
        if (!(a_z >= kRingZ0 && a_z < kRingZ0 + kRingNZ)) return 0.f;
        const float zc = a_z - kRingZ0 - 0.5f;
        const int   c0 = static_cast<int>(std::floor(zc));
        const float f  = zc - static_cast<float>(c0);
        const float h0 = RingRowMax(a_side, c0), h1 = RingRowMax(a_side, c0 + 1);
        if (h0 > 0.f && h1 > 0.f) return h0 + (h1 - h0) * f;
        return h0 > 0.f ? h0 : h1;
    }

    inline float RingHalfWidthAtDepth(const std::uint16_t* a_side, float a_y, float a_z)
    {
        if (!(a_y >= kRingY0 && a_y < kRingY0 + kRingNY && a_z >= kRingZ0 && a_z < kRingZ0 + kRingNZ)) return 0.f;
        const int cy = static_cast<int>(a_y - kRingY0), cz = static_cast<int>(a_z - kRingZ0);
        std::uint16_t m = 0;
        for (int dy = -1; dy <= 1; ++dy) {
            const int y = cy + dy;
            if (y < 0 || y >= kRingNY) continue;
            const std::uint16_t v = a_side[y * kRingNZ + cz];
            if (v > m) m = v;
        }
        return static_cast<float>(m) * 0.01f;
    }

    inline float RingBackAt(const std::int16_t* a_back, float a_z)
    {
        if (!(a_z >= kRingZ0 && a_z < kRingZ0 + kRingNZ)) return std::nanf("");
        const float zc = a_z - kRingZ0 - 0.5f;
        const int   c0 = static_cast<int>(std::floor(zc));
        const float f  = zc - static_cast<float>(c0);
        auto at = [&](int c, float& v) {
            if (c < 0 || c >= kRingNZ || a_back[c] == kRingNone) return false;
            v = static_cast<float>(a_back[c]) * 0.01f;
            return true;
        };
        float b0 = 0.f, b1 = 0.f;
        const bool k0 = at(c0, b0), k1 = at(c0 + 1, b1);
        if (k0 && k1) return b0 + (b1 - b0) * f;
        if (k0) return b0;
        if (k1) return b1;
        return std::nanf("");
    }

    struct RingFrame { float t[3]; float R[9]; };
    inline constexpr RingFrame kRingRt[4] = {
        { { 0.00001f, -5.23987f, 67.92238f }, { 1.0000000f, 0.0000012f, -0.0000001f, -0.0000012f, 0.9990496f, 0.0435874f, 0.0000001f, -0.0435874f, 0.9990496f } },
        { { 0.00001f, -4.85853f, 76.66280f }, { 1.0000000f, 0.0000013f, -0.0000002f, -0.0000013f, 0.9942499f, -0.1070841f, 0.0000001f, 0.1070841f, 0.9942499f } },
        { { 0.00000f, -5.93182f, 86.46833f }, { 1.0000000f, 0.0000027f, -0.0000004f, -0.0000026f, 0.9910335f, 0.1336138f, 0.0000008f, -0.1336138f, 0.9910335f } },
        { { 0.00000f, -0.00001f, 64.13079f }, { 1.0000000f, -0.0000001f, 0.0000000f, 0.0000001f, 1.0000000f, -0.0000002f, 0.0000000f, 0.0000002f, 1.0000000f } },
    };
    inline void RingToBind(const RingFrame& f, const float p[3], float o[3])
    {
        for (int i = 0; i < 3; ++i) o[i] = f.t[i] + f.R[3 * i] * p[0] + f.R[3 * i + 1] * p[1] + f.R[3 * i + 2] * p[2];
    }

    inline void RingRule(float q, const float qs[2], const float bd[2], float ys, float* a, float* b, float& r)
    {
        float* e[2] = { a, b };
        float  Fp[2], Kp[2];
        float  rp = 1e30f;
        for (int i = 0; i < 2; ++i) {
            const float F = e[i][1] + r - ys, K = e[i][1] - r - ys;
            Fp[i] = F > 0.f ? F * q : F;
            Kp[i] = (K > 0.f ? K * q : K) + (K < 0.f ? bd[i] : 0.f);
            rp    = (std::min)(rp, 0.5f * (Fp[i] - Kp[i]));
        }
        if (!(rp > 0.f) || !std::isfinite(rp)) rp = r;
        for (int i = 0; i < 2; ++i) {
            const float x0 = e[i][0];
            if (std::fabs(x0) >= 0.01f) {
                const float s = qs[i] * (std::fabs(x0) + r) - rp;
                e[i][0] = s > 0.f ? (x0 > 0.f ? s : -s) : 0.f;
            }
            e[i][1] = ys + Fp[i] - rp;
        }
        r = rp;
    }

    inline int NearestUv(const VertexSet& a_vs, float a_u, float a_v, float& a_err)
    {
        int bi = -1; float bd = 1e9f;
        for (int i = 0; a_vs.uvOk && i < a_vs.n; ++i) {
            const float u = a_vs.uv[2ull * static_cast<std::size_t>(i)], v = a_vs.uv[2ull * static_cast<std::size_t>(i) + 1];
            if (!std::isfinite(u) || !std::isfinite(v)) continue;
            const float d = (u - a_u) * (u - a_u) + (v - a_v) * (v - a_v);
            if (d < bd) { bd = d; bi = i; }
        }
        a_err = bi >= 0 ? std::sqrt(bd) : 1e9f;
        return bi;
    }

    struct FaceGenHead {
        std::string        name;
        int                nv{ 0 };
        float              t[3]{}, s{ 1.f };
        bool               bodySpace{ false };
        std::uint32_t      bsver{ 0 };
        std::vector<float> xyz;
        std::vector<float> uv;
    };
    inline bool NeckNotHead(const std::string& a_lower)
    {
        for (const char* k : { "hair", "eye", "brow", "mouth", "antler", "teeth", "tongue", "lash" })
            if (a_lower.find(k) != std::string::npos) return true;
        return false;
    }

    inline bool ReadFaceGenHead(const std::uint8_t* a_d, std::size_t a_n, FaceGenHead& out, std::string& why)
    {
        out = FaceGenHead{};
        NifInfo info;
        if (!ReadNifInfo(a_d, a_n, info, why)) return false;
        out.bsver = info.bsver;
        if (info.bsver != 100) { why = "bsver " + std::to_string(info.bsver) + ": an LE NIF (no BSDynamicTriShape)"; return false; }
        Reader r{ a_d, a_n };
        int  bestScore = -1;
        bool any       = false;
        for (const NifShape& sh : info.shapes) {
            const NifBlock& bk = info.blocks[static_cast<std::size_t>(sh.block)];
            if (bk.type != "BSDynamicTriShape") continue;
            const std::string nm = Lower(sh.name);
            if (NeckNotHead(nm)) continue;
            const std::size_t   end = bk.off + bk.size;
            const std::uint32_t nex = r.U32(bk.off + 4);
            if (nex > 4096) continue;
            const std::size_t base = bk.off + 8 + 4ull * nex;
            if (base + 108 > end) continue;
            const int nv = r.U16(base + 102);
            if (nv < 500 || nv > 65000) continue;
            const std::size_t dynSz = 16ull * static_cast<std::size_t>(nv);
            if (bk.size < dynSz + 4 + 108) continue;
            const std::size_t dyn = end - dynSz;
            if (r.U32(dyn - 4) != dynSz) continue;
            const int score = (nm.find("head") != std::string::npos ? 2 : 0) + (nv >= 900 && nv <= 9000 ? 1 : 0);
            if (score <= bestScore) continue;
            NifSkin     sk;
            std::string w2;
            if (!ReadNifSkin(a_d, a_n, info, sh, sk, w2) || sk.n != nv) continue;
            const int uvOff = static_cast<int>((sk.vdesc >> 8) & 0xFu) * 4;
            if (uvOff + 4 > sk.stride) continue;
            FaceGenHead h;
            h.bsver = info.bsver;
            h.name = sh.name;
            h.nv   = nv;
            for (int k = 0; k < 3; ++k) h.t[k] = r.F32(base + 8 + 4ull * k);
            float R[9];
            for (int k = 0; k < 9; ++k) R[k] = r.F32(base + 20 + 4ull * k);
            h.s = r.F32(base + 56);
            h.xyz.resize(3ull * static_cast<std::size_t>(nv));
            float zmin = 1e9f;
            bool  fin  = true;
            for (int i = 0; i < nv; ++i) {
                for (int k = 0; k < 3; ++k) h.xyz[3ull * i + k] = r.F32(dyn + 16ull * i + 4ull * k);
                const float z = h.xyz[3ull * i + 2];
                fin = fin && std::isfinite(h.xyz[3ull * i]) && std::isfinite(h.xyz[3ull * i + 1]) && std::isfinite(z);
                zmin = (std::min)(zmin, z);
            }
            if (!fin) continue;
            h.bodySpace = zmin > 60.f;
            if (!h.bodySpace) {
                bool ident = std::isfinite(h.s) && std::fabs(h.s - 1.f) < 1e-3f && h.t[2] > 100.f;
                for (int k = 0; k < 9; ++k) ident = ident && std::fabs(R[k] - ((k % 4) == 0 ? 1.f : 0.f)) < 1e-3f;
                if (!ident) continue;
                for (int i = 0; i < nv; ++i)
                    for (int k = 0; k < 3; ++k) h.xyz[3ull * i + k] = h.t[k] + h.s * h.xyz[3ull * i + k];
            }
            h.uv.resize(2ull * static_cast<std::size_t>(nv));
            for (int i = 0; i < nv; ++i) {
                const std::uint8_t* q = sk.raw.data() + static_cast<std::size_t>(i) * static_cast<std::size_t>(sk.stride) + uvOff;
                std::uint16_t a, b;
                std::memcpy(&a, q, 2);
                std::memcpy(&b, q + 2, 2);
                h.uv[2ull * i]     = HalfToFloat(a);
                h.uv[2ull * i + 1] = HalfToFloat(b);
            }
            out       = std::move(h);
            bestScore = score;
            any       = true;
        }
        if (!any) { why = "no head shape (a skinned BSDynamicTriShape with its dynamic tail + partition UVs, 500+ vertices)"; return false; }
        return true;
    }

    inline constexpr float kNeckUvF[4][2] = { { 0.4854f, 0.8926f }, { 0.0421f, 0.9414f }, { 0.1310f, 0.9458f }, { 0.8550f, 0.9468f } };
    inline constexpr float kNeckUvM[4][2] = { { 0.5020f, 0.8486f }, { 0.0380f, 0.9312f }, { 0.1544f, 0.9424f }, { 0.8604f, 0.9438f } };
    inline constexpr const char* kNeckPtName[4] = { "throat", "nape", "side R", "side L" };

    inline constexpr RingFrame kNeckRt = { { -0.00002f, -2.96032f, 108.30661f },
                                           { 0.9999439f, 0.0105932f, -0.000032f, -0.0103919f, 0.9815144f, 0.1911062f, 0.0020559f, -0.1910951f, 0.9815694f } };
    struct NeckRead {
        int   vid[4]{ -1, -1, -1, -1 };
        float err[4]{ 9.f, 9.f, 9.f, 9.f };
        float p[4][3]{};
        float depth{ 0.f }, width{ 0.f }, midY{ 0.f };
    };

    inline bool NeckReadOf(const FaceGenHead& h, bool a_male, NeckRead& o, std::string& why)
    {
        o = NeckRead{};
        const float (*uvT)[2] = a_male ? kNeckUvM : kNeckUvF;
        for (int k = 0; k < 4; ++k) {
            int   bi = -1;
            float bd = 1e9f;
            for (int i = 0; i < h.nv; ++i) {
                const float u = h.uv[2ull * i], v = h.uv[2ull * i + 1];
                if (!std::isfinite(u) || !std::isfinite(v)) continue;
                const float d = (u - uvT[k][0]) * (u - uvT[k][0]) + (v - uvT[k][1]) * (v - uvT[k][1]);
                if (d < bd) { bd = d; bi = i; }
            }
            o.vid[k] = bi;
            o.err[k] = bi >= 0 ? std::sqrt(bd) : 9.f;
            if (bi < 0 || !(o.err[k] <= 0.005f)) {
                why = std::string("uvErr ") + std::to_string(o.err[k]) + " at the " + kNeckPtName[k] + " (not the human head layout)";
                return false;
            }
            const float* b = &h.xyz[3ull * static_cast<std::size_t>(bi)];
            const float  d[3] = { b[0] - kNeckRt.t[0], b[1] - kNeckRt.t[1], b[2] - kNeckRt.t[2] };
            for (int j = 0; j < 3; ++j) o.p[k][j] = kNeckRt.R[j] * d[0] + kNeckRt.R[3 + j] * d[1] + kNeckRt.R[6 + j] * d[2];
        }
        const float(&T)[3] = o.p[0];
        const float(&N)[3] = o.p[1];
        const float(&SR)[3] = o.p[2];
        const float(&SL)[3] = o.p[3];
        bool inZ = true;
        for (int k = 0; k < 4; ++k) inZ = inZ && o.p[k][2] >= 3.f && o.p[k][2] <= 9.f;
        if (!(T[1] > N[1] + 4.f) || !(std::fabs(T[0]) < 0.5f) || !(std::fabs(N[0]) < 0.5f) || !(SR[0] > 2.f) || !(SL[0] < -2.f) || !inZ) {
            why = "a point outside the neck window (throat y > nape y + 4, |x| < 0.5 centre, sides beyond +-2, z 3..9)";
            return false;
        }
        auto dist = [](const float* a, const float* b) {
            return std::sqrt((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]));
        };
        o.depth = dist(T, N);
        o.width = dist(SR, SL);
        o.midY  = 0.5f * (T[1] + N[1]);
        if (!(o.depth > 1.f) || !(o.width > 1.f) || !std::isfinite(o.midY)) { why = "a degenerate chord"; return false; }
        return true;
    }

    inline void NeckRule(float a_qd, float a_qw, float a_yn, float a_dy, float* a, float* b, float& r)
    {
        const bool  lateral = std::fabs(a[0]) >= 0.5f && std::fabs(b[0]) >= 0.5f;
        const float qs      = lateral ? a_qw : a_qd;
        const float qsv[2]  = { qs, qs };
        const float bd[2]   = { (a[1] - r - a_yn) * (a_qd - 1.f), (b[1] - r - a_yn) * (a_qd - 1.f) };
        RingRule(a_qd, qsv, bd, a_yn, a, b, r);
        a[1] += a_dy;
        b[1] += a_dy;
    }

    constexpr float kButtZ0 = 56.03891f, kButtSlab = 0.5f, kButtSampleU = 0.5f;
    constexpr int   kButtNSlab = 73;
    struct ButtHull {
        std::vector<float> px, py, pz, nx, ny;
        std::vector<float> ex, ey, eoff;
        int                eFirst[kButtNSlab]{}, eCount[kButtNSlab]{};
        int                nVerts{ 0 };
        int                nSlabs{ 0 };
        std::uint32_t      sig{ 0 };
    };
    inline void BuildButtHull(const VertexSet& a_vs, ButtHull& out)
    {
        out = ButtHull{};
        std::vector<std::uint8_t> arm(static_cast<std::size_t>(a_vs.maxG) + 1, 0);
        for (int g = 0; g <= a_vs.maxG && static_cast<std::size_t>(g) < a_vs.boneName.size(); ++g)
            arm[static_cast<std::size_t>(g)] = RingArmBone(a_vs.boneName[static_cast<std::size_t>(g)].c_str()) ? 1 : 0;
        struct P2 { double x, y; };
        std::vector<std::vector<P2>> slab(kButtNSlab);
        for (int i = 0; i < a_vs.n; ++i) {
            const Vtx& v = a_vs.v[static_cast<std::size_t>(i)];
            int dom = 0;
            for (int k = 1; k < 4; ++k) if (v.w[k] > v.w[dom]) dom = k;
            const int g = v.g[dom];
            if (g >= 0 && g <= a_vs.maxG && arm[static_cast<std::size_t>(g)]) continue;
            if (!std::isfinite(v.x) || !std::isfinite(v.y) || !std::isfinite(v.z)) continue;
            const double z  = v.z;
            const int    kc = static_cast<int>(std::floor((z - kButtZ0) / kButtSlab + 0.5));
            bool         in = false;
            for (int k = kc - 1; k <= kc + 1; ++k) {
                if (k < 0 || k >= kButtNSlab) continue;
                if (std::fabs(z - (static_cast<double>(kButtZ0) + static_cast<double>(kButtSlab) * k)) <= 0.5 * static_cast<double>(kButtSlab)) {
                    slab[static_cast<std::size_t>(k)].push_back({ static_cast<double>(v.x), static_cast<double>(v.y) });
                    in = true;
                }
            }
            if (in) ++out.nVerts;
        }
        std::uint32_t sig = 2166136261u;
        const auto    fnv = [&sig](float f) {
            std::uint32_t u;
            std::memcpy(&u, &f, 4);
            for (int k = 0; k < 4; ++k) { sig ^= (u >> (8 * k)) & 0xFFu; sig *= 16777619u; }
        };
        const auto cross = [](const P2& o, const P2& a, const P2& b) { return (a.x - o.x) * (b.y - o.y) - (a.y - o.y) * (b.x - o.x); };
        std::vector<P2> H;
        for (int k = 0; k < kButtNSlab; ++k) {
            auto& P       = slab[static_cast<std::size_t>(k)];
            out.eFirst[k] = static_cast<int>(out.ex.size());
            if (P.size() < 8) continue;
            std::sort(P.begin(), P.end(), [](const P2& p, const P2& q) { return p.x < q.x || (p.x == q.x && p.y < q.y); });
            P.erase(std::unique(P.begin(), P.end(), [](const P2& p, const P2& q) { return p.x == q.x && p.y == q.y; }), P.end());
            if (P.size() < 3) continue;
            H.assign(2 * P.size(), P2{ 0.0, 0.0 });
            std::size_t m = 0;
            for (std::size_t i = 0; i < P.size(); ++i) {
                while (m >= 2 && cross(H[m - 2], H[m - 1], P[i]) <= 0.0) --m;
                H[m++] = P[i];
            }
            for (std::size_t i = P.size() - 1, t = m + 1; i-- > 0;) {
                while (m >= t && cross(H[m - 2], H[m - 1], P[i]) <= 0.0) --m;
                H[m++] = P[i];
            }
            H.resize(m - 1);
            if (H.size() < 3) continue;
            const double zc = static_cast<double>(kButtZ0) + static_cast<double>(kButtSlab) * k;
            for (std::size_t i = 0; i < H.size(); ++i) {
                const P2&    a  = H[i];
                const P2&    b  = H[(i + 1) % H.size()];
                const double Ex = b.x - a.x, Ey = b.y - a.y, L = std::sqrt(Ex * Ex + Ey * Ey);
                if (!(L > 1e-9)) continue;
                const double Nx = Ey / L, Ny = -Ex / L;
                out.ex.push_back(static_cast<float>(Nx));
                out.ey.push_back(static_cast<float>(Ny));
                out.eoff.push_back(static_cast<float>(Nx * a.x + Ny * a.y));
                const int n = (std::max)(1, static_cast<int>(std::ceil(L / static_cast<double>(kButtSampleU))));
                for (int j = 0; j < n; ++j) {
                    const double t = static_cast<double>(j) / static_cast<double>(n);
                    out.px.push_back(static_cast<float>(a.x + t * Ex));
                    out.py.push_back(static_cast<float>(a.y + t * Ey));
                    out.pz.push_back(static_cast<float>(zc));
                    out.nx.push_back(static_cast<float>(Nx));
                    out.ny.push_back(static_cast<float>(Ny));
                    fnv(out.px.back()); fnv(out.py.back()); fnv(out.pz.back());
                }
            }
            out.eCount[k] = static_cast<int>(out.ex.size()) - out.eFirst[k];
            if (out.eCount[k] > 0) ++out.nSlabs;
        }
        out.sig = sig;
    }
    inline bool ButtHullSame(const ButtHull& a, const ButtHull& b)
    {
        return a.sig == b.sig && a.nVerts == b.nVerts && a.px == b.px && a.py == b.py && a.pz == b.pz && a.nx == b.nx && a.ny == b.ny && a.ex == b.ex &&
               a.ey == b.ey && a.eoff == b.eoff;
    }

    inline void RingFromBind(const RingFrame& f, const float p[3], float o[3])
    {
        const float d[3] = { p[0] - f.t[0], p[1] - f.t[1], p[2] - f.t[2] };
        for (int i = 0; i < 3; ++i) o[i] = f.R[i] * d[0] + f.R[3 + i] * d[1] + f.R[6 + i] * d[2];
    }

    inline double ButtGauge(const double q[3], const double h[3], double L, double r)
    {
        const double a   = (q[0] * h[0] + q[1] * h[1] + q[2] * h[2]) / L;
        const double q2  = q[0] * q[0] + q[1] * q[1] + q[2] * q[2];
        const double sc  = std::sqrt((std::max)(q2 - a * a, 0.0)) / r;
        const double aa  = std::fabs(a);
        if (aa <= L * sc) return sc;
        const double den = L * L - r * r;
        if (den < 0.0) return (aa * L - std::sqrt((std::max)(aa * aa * L * L - den * q2, 0.0))) / den;
        double lo = 0.0, hi = std::sqrt(q2) / r;
        for (int it = 0; it < 30; ++it) {
            const double s  = 0.5 * (lo + hi);
            const double ap = (std::min)(aa, L * s);
            const double d  = std::sqrt((std::max)(q2 - 2.0 * aa * ap + ap * ap, 0.0));
            (d > s * r ? lo : hi) = s;
        }
        return hi;
    }
    inline double ButtSegDist(const double p[3], const double A[3], const double B[3])
    {
        const double ab[3] = { B[0] - A[0], B[1] - A[1], B[2] - A[2] };
        const double l2    = ab[0] * ab[0] + ab[1] * ab[1] + ab[2] * ab[2];
        double       u     = l2 > 0.0 ? ((p[0] - A[0]) * ab[0] + (p[1] - A[1]) * ab[1] + (p[2] - A[2]) * ab[2]) / l2 : 0.0;
        u                  = u < 0.0 ? 0.0 : (u > 1.0 ? 1.0 : u);
        const double d[3]  = { p[0] - A[0] - u * ab[0], p[1] - A[1] - u * ab[1], p[2] - A[2] - u * ab[2] };
        return std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    }

    constexpr int kButtOutNd = 1500, kButtOutNt = 17;
    inline float ButtOutlineOut(const ButtHull& a_h, const float a[3], const float b[3], float r)
    {
        static const std::vector<double> kDir = [] {
            std::vector<double> d(3 * kButtOutNd);
            for (int i = 0; i < kButtOutNd; ++i) {
                const double phi = std::acos(1.0 - 2.0 * (i + 0.5) / kButtOutNd), th = 3.14159265358979323846 * (1.0 + std::sqrt(5.0)) * (i + 0.5);
                d[3 * i] = std::cos(th) * std::sin(phi); d[3 * i + 1] = std::sin(th) * std::sin(phi); d[3 * i + 2] = std::cos(phi);
            }
            return d;
        }();
        const double A[3] = { a[0], a[1], a[2] }, B[3] = { b[0], b[1], b[2] }, R = r;
        double       best = -1e30;
        bool         any  = false;
        for (int it = 0; it < kButtOutNt; ++it) {
            const double t = static_cast<double>(it) / (kButtOutNt - 1);
            for (int i = 0; i < kButtOutNd; ++i) {
                const double P[3] = { A[0] + t * (B[0] - A[0]) + R * kDir[3 * i], A[1] + t * (B[1] - A[1]) + R * kDir[3 * i + 1],
                                      A[2] + t * (B[2] - A[2]) + R * kDir[3 * i + 2] };
                if (ButtSegDist(P, A, B) < R - 1e-4) continue;
                const int k = static_cast<int>(std::nearbyint((P[2] - kButtZ0) / kButtSlab));
                if (k < 0 || k >= kButtNSlab || a_h.eCount[k] <= 0) continue;
                double m = -1e30;
                for (int e = a_h.eFirst[k], e1 = a_h.eFirst[k] + a_h.eCount[k]; e < e1; ++e)
                    m = (std::max)(m, a_h.ex[static_cast<std::size_t>(e)] * P[0] + a_h.ey[static_cast<std::size_t>(e)] * P[1] - a_h.eoff[static_cast<std::size_t>(e)]);
                best = (std::max)(best, m);
                any  = true;
            }
        }
        return any ? static_cast<float>(best) : std::nanf("");
    }

    inline void ButtFootprint(const ButtHull& a_h, const double A0[3], const double B0[3], double r0, int side, std::vector<double>& M)
    {
        M.clear();
        const double ab[3] = { B0[0] - A0[0], B0[1] - A0[1], B0[2] - A0[2] };
        const double l2    = ab[0] * ab[0] + ab[1] * ab[1] + ab[2] * ab[2];
        for (std::size_t i = 0; i < a_h.px.size(); ++i) {
            const double p[3] = { a_h.px[i], a_h.py[i], a_h.pz[i] };
            if (!(p[0] * side > 0.0) || !(a_h.ny[i] < -0.3f)) continue;
            double u = l2 > 0.0 ? ((p[0] - A0[0]) * ab[0] + (p[1] - A0[1]) * ab[1] + (p[2] - A0[2]) * ab[2]) / l2 : 0.0;
            u        = u < 0.0 ? 0.0 : (u > 1.0 ? 1.0 : u);
            const double d[3] = { p[0] - A0[0] - u * ab[0], p[1] - A0[1] - u * ab[1], p[2] - A0[2] - u * ab[2] };
            const double dist = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
            if (!(std::fabs(dist - r0) <= 3.0)) continue;
            const double rh = (std::max)(std::sqrt(d[0] * d[0] + d[1] * d[1]), 1e-6);
            if (!((a_h.nx[i] * d[0] + a_h.ny[i] * d[1]) / rh > 0.3)) continue;
            M.push_back(p[0]); M.push_back(p[1]); M.push_back(p[2]);
        }
    }

    inline float ButtContactPct(const std::vector<double>& M, const float a[3], const float b[3], float r)
    {
        if (M.empty()) return 0.f;
        const double A[3] = { a[0], a[1], a[2] }, B[3] = { b[0], b[1], b[2] };
        std::size_t  on   = 0;
        for (std::size_t i = 0; i + 2 < M.size(); i += 3)
            if (std::fabs(ButtSegDist(&M[i], A, B) - r) <= 0.5) ++on;
        return static_cast<float>(100.0 * static_cast<double>(on) / static_cast<double>(M.size() / 3));
    }
    struct ButtFitIn {
        float a[3]{}, b[3]{};
        float r{ 0.f };
        float outU{ 0.f };
        int   side{ 1 };

        bool  allowInside{ false };
    };
    struct ButtFitOut {
        bool        ok{ false };
        const char* why{ "not run" };
        float       a[3]{}, b[3]{}, r{ 0.f };
        float       s{ 1.f };
        float       t[3]{};
        float       pitch{ 0.f }, yaw{ 0.f };
        float       outData{ 0.f }, outFit{ 0.f };
        float       contactData{ 0.f }, contactFit{ 0.f };
        int         footN{ 0 }, consN{ 0 }, evals{ 0 };
        double      cost{ 0.0 };
    };

    inline bool ButtRowFit(const ButtHull& a_h, const ButtFitIn& in, ButtFitOut& o)
    {
        o = ButtFitOut{};
        const double A0[3] = { in.a[0], in.a[1], in.a[2] }, B0[3] = { in.b[0], in.b[1], in.b[2] }, r0 = in.r;
        const double M0[3] = { 0.5 * (A0[0] + B0[0]), 0.5 * (A0[1] + B0[1]), 0.5 * (A0[2] + B0[2]) };
        const double h0[3] = { 0.5 * (A0[0] - B0[0]), 0.5 * (A0[1] - B0[1]), 0.5 * (A0[2] - B0[2]) };
        const double L     = std::sqrt(h0[0] * h0[0] + h0[1] * h0[1] + h0[2] * h0[2]);
        const double outU  = std::isfinite(in.outU) && in.outU > 0.f ? static_cast<double>(in.outU) : 0.0;
        for (double v : { A0[0], A0[1], A0[2], B0[0], B0[1], B0[2], r0 })
            if (!std::isfinite(v)) { o.why = "a non-finite data row"; return false; }
        if (!(r0 > 0.2) || !(L > 1e-4)) { o.why = "a degenerate data row"; return false; }
        if (a_h.px.empty()) { o.why = "no outline"; return false; }
        std::vector<double> M, C, All;
        ButtFootprint(a_h, A0, B0, r0, in.side >= 0 ? 1 : -1, M);
        o.footN = static_cast<int>(M.size() / 3);
        if (o.footN < 50) { o.why = "fewer than 50 footprint points"; return false; }
        All.reserve(3 * a_h.px.size());
        for (std::size_t i = 0; i < a_h.px.size(); ++i) {
            const double p[3] = { a_h.px[i], a_h.py[i], a_h.pz[i] };
            const double q[3] = { p[0] + outU * a_h.nx[i], p[1] + outU * a_h.ny[i], p[2] };
            All.insert(All.end(), { q[0], q[1], q[2] });
            if (ButtSegDist(p, A0, B0) <= r0 + 4.0) C.insert(C.end(), { q[0], q[1], q[2] });
        }
        o.consN = static_cast<int>(C.size() / 3);
        constexpr double kDeg = 3.14159265358979323846 / 180.0;
        const auto axis = [&](const double x[5], double h[3]) {
            const double cp = std::cos(x[3] * kDeg), sp = std::sin(x[3] * kDeg), cy = std::cos(x[4] * kDeg), sy = std::sin(x[4] * kDeg);
            const double hx = h0[0], hy = h0[1] * cp - h0[2] * sp, hz = h0[1] * sp + h0[2] * cp;
            h[0] = hx * cy - hy * sy; h[1] = hx * sy + hy * cy; h[2] = hz;
        };

        const double kLr = L + r0, kInvL = 1.0 / L, kR2 = r0 * r0;
        std::size_t  argC = 0, argAll = 0;
        const auto   smin = [&](const std::vector<double>& Q, const double m[3], const double h[3], std::size_t& arg) {
            const double  mx = m[0], my = m[1], mz = m[2], hx = h[0], hy = h[1], hz = h[2];
            const double* p  = Q.data();
            const std::size_t n = Q.size() / 3;
            double        s  = 1e300, bA = 1e300, bQ = 1e300, bR = 1e300;
            std::size_t   at = arg < n ? arg : 0;
            for (std::size_t j = 0; j <= n; ++j) {
                const std::size_t i = j == 0 ? at : j - 1;
                if (i >= n) break;
                const double q[3] = { p[3 * i] - mx, p[3 * i + 1] - my, p[3 * i + 2] - mz };
                const double a    = (q[0] * hx + q[1] * hy + q[2] * hz) * kInvL;
                const double q2   = q[0] * q[0] + q[1] * q[1] + q[2] * q[2];
                if (q2 >= bQ || std::fabs(a) >= bA || q2 - a * a >= bR) continue;
                const double g = ButtGauge(q, h, L, r0);
                if (g < s) {
                    s  = g;
                    at = i;
                    const double sb = s * (1.0 + 1e-9);
                    bA = sb * kLr;
                    bQ = bA * bA;
                    bR = sb * sb * kR2;
                }
            }
            arg = at;
            return s;
        };
        const auto caps = [&](const double x[5], double A[3], double B[3], double& rr) {
            double h[3];
            axis(x, h);
            const double m[3] = { M0[0] + x[0], M0[1] + x[1], M0[2] + x[2] };
            const double s    = smin(C, m, h, argC);
            for (int k = 0; k < 3; ++k) { A[k] = m[k] + s * h[k]; B[k] = m[k] - s * h[k]; }
            rr = s * r0;
        };
        const auto cost = [&](const double x[5]) {
            double A[3], B[3], rr;
            caps(x, A, B, rr);

            const double  ab[3] = { B[0] - A[0], B[1] - A[1], B[2] - A[2] };
            const double  l2    = ab[0] * ab[0] + ab[1] * ab[1] + ab[2] * ab[2];
            const double* p     = M.data();
            double        sum   = 0.0;
            for (std::size_t i = 0, n = M.size() / 3; i < n; ++i, p += 3) {
                double u = l2 > 0.0 ? ((p[0] - A[0]) * ab[0] + (p[1] - A[1]) * ab[1] + (p[2] - A[2]) * ab[2]) / l2 : 0.0;
                u        = u < 0.0 ? 0.0 : (u > 1.0 ? 1.0 : u);
                const double dv[3] = { p[0] - A[0] - u * ab[0], p[1] - A[1] - u * ab[1], p[2] - A[2] - u * ab[2] };
                const double d     = std::sqrt(dv[0] * dv[0] + dv[1] * dv[1] + dv[2] * dv[2]) - rr;
                sum += d * d;
            }
            ++o.evals;
            return sum / static_cast<double>(M.size() / 3);
        };
        static constexpr double kStart[7][3] = { { 0, 0, 0 }, { 0, 1, 0 }, { 0, -1, 0 }, { 0, 0, 1 }, { 0, 0, -1 }, { 1, 0, 0 }, { -1, 0, 0 } };
        double best[5] = { 0, 0, 0, 0, 0 }, bestC = 1e300;
        for (const auto& st : kStart) {
            double x[5] = { st[0], st[1], st[2], 0.0, 0.0 };
            double c    = cost(x);
            double step[5] = { 1.0, 1.0, 1.0, 8.0, 8.0 };
            for (int round = 0; round < 5; ++round) {
                for (int d = 0; d < 5; ++d)
                    for (int sg = 1; sg >= -1; sg -= 2)
                        for (int k = 0; k < 16; ++k) {
                            double x2[5] = { x[0], x[1], x[2], x[3], x[4] };
                            x2[d] += sg * step[d];
                            const double c2 = cost(x2);
                            if (c2 < c - 1e-12) { std::memcpy(x, x2, sizeof x); c = c2; }
                            else break;
                        }
                for (double& s : step) s *= 0.5;
            }
            if (c < bestC) { std::memcpy(best, x, sizeof best); bestC = c; }
        }

        double h[3];
        axis(best, h);
        const double m[3] = { M0[0] + best[0], M0[1] + best[1], M0[2] + best[2] };
        const double s    = smin(All, m, h, argAll);
        for (int k = 0; k < 3; ++k) {
            o.a[k] = static_cast<float>(m[k] + s * h[k]);
            o.b[k] = static_cast<float>(m[k] - s * h[k]);
            o.t[k] = static_cast<float>(best[k]);
        }
        o.r     = static_cast<float>(s * r0);
        o.s     = static_cast<float>(s);
        o.pitch = static_cast<float>(best[3]);
        o.yaw   = static_cast<float>(best[4]);
        o.cost  = bestC;
        bool fin = std::isfinite(s) && s > 0.0 && std::isfinite(o.r) && o.r >= 0.2f;
        for (int k = 0; k < 3; ++k) fin = fin && std::isfinite(o.a[k]) && std::isfinite(o.b[k]);
        if (!fin) { o.why = "a non-finite / degenerate fit"; return false; }
        o.outData     = ButtOutlineOut(a_h, in.a, in.b, in.r);
        o.outFit      = ButtOutlineOut(a_h, o.a, o.b, o.r);
        o.contactData = ButtContactPct(M, in.a, in.b, in.r);
        o.contactFit  = ButtContactPct(M, o.a, o.b, o.r);
        o.ok          = true;
        o.why         = "fitted";
        return true;
    }

    inline double ButtOutside(const ButtHull& a_h, const float p[3])
    {
        if (!std::isfinite(p[0]) || !std::isfinite(p[1]) || !std::isfinite(p[2]) || std::fabs(p[2]) > 1.0e6f) return -1e30;
        const double P[3] = { p[0], p[1], p[2] };
        const int    k    = static_cast<int>(std::nearbyint((P[2] - kButtZ0) / kButtSlab));
        if (k < 0 || k >= kButtNSlab || a_h.eCount[k] <= 0) return -1e30;
        double m = -1e30;
        for (int e = a_h.eFirst[k], e1 = a_h.eFirst[k] + a_h.eCount[k]; e < e1; ++e)
            m = (std::max)(m, a_h.ex[static_cast<std::size_t>(e)] * P[0] + a_h.ey[static_cast<std::size_t>(e)] * P[1] - a_h.eoff[static_cast<std::size_t>(e)]);
        return m;
    }

    inline bool ButtSlabRanges(const ButtHull& a_h, int a_s0[kButtNSlab], int a_s1[kButtNSlab])
    {
        const std::size_t n = a_h.px.size();
        if (a_h.py.size() != n || a_h.pz.size() != n || a_h.nx.size() != n || a_h.ny.size() != n) return false;
        if (a_h.ey.size() != a_h.ex.size() || a_h.eoff.size() != a_h.ex.size()) return false;
        std::size_t i = 0;
        for (int k = 0; k < kButtNSlab; ++k) {
            const float zk = static_cast<float>(static_cast<double>(kButtZ0) + static_cast<double>(kButtSlab) * k);
            a_s0[k]        = static_cast<int>(i);
            while (i < n && a_h.pz[i] == zk) ++i;
            a_s1[k] = static_cast<int>(i);
            if ((a_s1[k] > a_s0[k]) != (a_h.eCount[k] > 0)) return false;
            if (a_h.eCount[k] > 0 && (a_h.eFirst[k] < 0 || static_cast<std::size_t>(a_h.eFirst[k]) + static_cast<std::size_t>(a_h.eCount[k]) > a_h.ex.size()))
                return false;
        }
        return i == n;
    }
    struct ButtP2 { double x, y; };

    inline bool ButtSlabCorners(const ButtHull& a_h, int k, int s0, int s1, std::vector<ButtP2>& a_c)
    {
        a_c.clear();
        const int e0 = a_h.eFirst[k], e1 = e0 + a_h.eCount[k];
        if (s1 <= s0 || e1 <= e0) return false;
        int e = e0 - 1;
        for (int i = s0; i < s1; ++i) {
            const std::size_t si = static_cast<std::size_t>(i);
            if (e >= e0 && a_h.nx[si] == a_h.ex[static_cast<std::size_t>(e)] && a_h.ny[si] == a_h.ey[static_cast<std::size_t>(e)]) continue;
            if (++e >= e1) return false;
            if (!(a_h.nx[si] == a_h.ex[static_cast<std::size_t>(e)] && a_h.ny[si] == a_h.ey[static_cast<std::size_t>(e)])) return false;
            a_c.push_back({ static_cast<double>(a_h.px[si]), static_cast<double>(a_h.py[si]) });
        }
        return e == e1 - 1;
    }

    inline void BuildButtHullDressed(const ButtHull& a_naked, const float* a_xyz, std::size_t a_n, float a_minOut, ButtHull& out, int& a_added)
    {
        a_added = 0;
        out     = a_naked;
        int s0[kButtNSlab], s1[kButtNSlab];
        if (!a_xyz || a_n == 0 || !ButtSlabRanges(a_naked, s0, s1)) return;
        const double minOut = std::isfinite(a_minOut) && a_minOut > 0.f ? static_cast<double>(a_minOut) : 0.0;
        std::vector<std::vector<ButtP2>> extra(kButtNSlab);
        int added = 0;
        for (std::size_t i = 0; i < a_n; ++i) {
            const float* p = a_xyz + 3 * i;
            if (!(ButtOutside(a_naked, p) > minOut)) continue;
            const double z  = p[2];
            const int    kc = static_cast<int>(std::floor((z - kButtZ0) / kButtSlab + 0.5));
            bool         in = false;
            for (int k = kc - 1; k <= kc + 1; ++k) {
                if (k < 0 || k >= kButtNSlab) continue;
                if (std::fabs(z - (static_cast<double>(kButtZ0) + static_cast<double>(kButtSlab) * k)) <= 0.5 * static_cast<double>(kButtSlab)) {
                    extra[static_cast<std::size_t>(k)].push_back({ static_cast<double>(p[0]), static_cast<double>(p[1]) });
                    in = true;
                }
            }
            if (in) ++added;
        }
        if (added == 0) return;
        ButtHull d;
        d.nVerts = a_naked.nVerts + added;
        std::uint32_t sig = 2166136261u;
        const auto    fnv = [&sig](float f) {
            std::uint32_t u;
            std::memcpy(&u, &f, 4);
            for (int k = 0; k < 4; ++k) { sig ^= (u >> (8 * k)) & 0xFFu; sig *= 16777619u; }
        };
        const auto cross = [](const ButtP2& o, const ButtP2& a, const ButtP2& b) { return (a.x - o.x) * (b.y - o.y) - (a.y - o.y) * (b.x - o.x); };
        std::vector<ButtP2> P, H;
        for (int k = 0; k < kButtNSlab; ++k) {
            d.eFirst[k] = static_cast<int>(d.ex.size());
            const auto& X = extra[static_cast<std::size_t>(k)];
            bool        rehull = !X.empty() && a_naked.eCount[k] > 0;
            if (rehull) {
                if (!ButtSlabCorners(a_naked, k, s0[k], s1[k], P)) {
                    P.clear();
                    for (int i = s0[k]; i < s1[k]; ++i) P.push_back({ static_cast<double>(a_naked.px[static_cast<std::size_t>(i)]), static_cast<double>(a_naked.py[static_cast<std::size_t>(i)]) });
                }
                P.insert(P.end(), X.begin(), X.end());

                std::sort(P.begin(), P.end(), [](const ButtP2& p, const ButtP2& q) { return p.x < q.x || (p.x == q.x && p.y < q.y); });
                P.erase(std::unique(P.begin(), P.end(), [](const ButtP2& p, const ButtP2& q) { return p.x == q.x && p.y == q.y; }), P.end());
                rehull = P.size() >= 3;
                if (rehull) {
                    H.assign(2 * P.size(), ButtP2{ 0.0, 0.0 });
                    std::size_t m = 0;
                    for (std::size_t i = 0; i < P.size(); ++i) {
                        while (m >= 2 && cross(H[m - 2], H[m - 1], P[i]) <= 0.0) --m;
                        H[m++] = P[i];
                    }
                    for (std::size_t i = P.size() - 1, t = m + 1; i-- > 0;) {
                        while (m >= t && cross(H[m - 2], H[m - 1], P[i]) <= 0.0) --m;
                        H[m++] = P[i];
                    }
                    H.resize(m - 1);
                    rehull = H.size() >= 3;
                }
                if (rehull) {
                    const double zc = static_cast<double>(kButtZ0) + static_cast<double>(kButtSlab) * k;
                    for (std::size_t i = 0; i < H.size(); ++i) {
                        const ButtP2& a  = H[i];
                        const ButtP2& b  = H[(i + 1) % H.size()];
                        const double  Ex = b.x - a.x, Ey = b.y - a.y, L = std::sqrt(Ex * Ex + Ey * Ey);
                        if (!(L > 1e-9)) continue;
                        const double Nx = Ey / L, Ny = -Ex / L;
                        d.ex.push_back(static_cast<float>(Nx));
                        d.ey.push_back(static_cast<float>(Ny));
                        d.eoff.push_back(static_cast<float>(Nx * a.x + Ny * a.y));
                        const int n = (std::max)(1, static_cast<int>(std::ceil(L / static_cast<double>(kButtSampleU))));
                        for (int j = 0; j < n; ++j) {
                            const double t = static_cast<double>(j) / static_cast<double>(n);
                            d.px.push_back(static_cast<float>(a.x + t * Ex));
                            d.py.push_back(static_cast<float>(a.y + t * Ey));
                            d.pz.push_back(static_cast<float>(zc));
                            d.nx.push_back(static_cast<float>(Nx));
                            d.ny.push_back(static_cast<float>(Ny));
                            fnv(d.px.back()); fnv(d.py.back()); fnv(d.pz.back());
                        }
                    }
                }
            }
            if (!rehull) {
                for (int e = a_naked.eFirst[k], e1 = a_naked.eFirst[k] + a_naked.eCount[k]; e < e1; ++e) {
                    d.ex.push_back(a_naked.ex[static_cast<std::size_t>(e)]);
                    d.ey.push_back(a_naked.ey[static_cast<std::size_t>(e)]);
                    d.eoff.push_back(a_naked.eoff[static_cast<std::size_t>(e)]);
                }
                for (int i = s0[k]; i < s1[k]; ++i) {
                    const std::size_t si = static_cast<std::size_t>(i);
                    d.px.push_back(a_naked.px[si]);
                    d.py.push_back(a_naked.py[si]);
                    d.pz.push_back(a_naked.pz[si]);
                    d.nx.push_back(a_naked.nx[si]);
                    d.ny.push_back(a_naked.ny[si]);
                    fnv(d.px.back()); fnv(d.py.back()); fnv(d.pz.back());
                }
            }
            d.eCount[k] = static_cast<int>(d.ex.size()) - d.eFirst[k];
            if (d.eCount[k] > 0) ++d.nSlabs;
        }
        d.sig   = sig;
        out     = std::move(d);
        a_added = added;
    }

    constexpr float kButtDressWinU = 6.f;

    struct ButtDressShape {
        const char*  name{ nullptr };
        bool         skin{ false };
        const float* xyz{ nullptr };
        std::size_t  n{ 0 };
    };
    struct ButtDressIn {
        float a[3]{}, b[3]{}, r{ 0.f };
        float skinA[3]{}, skinB[3]{}, skinR{ 0.f };
        float minOut{ 0.3f };

        float outU{ 0.3f };
        int   side{ 1 };
    };
    struct ButtDressOut {
        int              window{ 0 };
        int              outside{ 0 };
        int              added{ 0 };
        int              skinLeft{ 0 }, virtLeft{ 0 };
        std::vector<int> perShape, virtShape;
        bool             fitted{ false };
        const char*      why{ "not run" };
        ButtFitOut       fit;
        float            outSkin{ 0.f }, contactSkin{ 0.f };
        int              slabs{ 0 }, samples{ 0 };
    };
    inline bool ButtDressIsVirtual(const char* a_name)
    {
        static constexpr char kV[] = "virtual";
        if (!a_name) return false;
        for (int i = 0; i < 7; ++i) {
            const char c = a_name[i];
            if (!c || (c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c) != kV[i]) return false;
        }
        return true;
    }
    inline void ButtDressSide(const ButtHull& a_naked, const std::vector<ButtDressShape>& a_shapes, const ButtDressIn& in, ButtDressOut& o, ButtHull* a_dressed = nullptr)
    {
        o = ButtDressOut{};
        o.perShape.assign(a_shapes.size(), 0);
        o.virtShape.assign(a_shapes.size(), 0);
        bool fin = std::isfinite(in.r) && in.r > 0.2f;
        for (int k = 0; k < 3; ++k) fin = fin && std::isfinite(in.a[k]) && std::isfinite(in.b[k]);
        if (!fin) { o.why = "a non-finite / degenerate data row"; return; }
        const double A[3] = { in.a[0], in.a[1], in.a[2] }, B[3] = { in.b[0], in.b[1], in.b[2] };
        const double win    = static_cast<double>(in.r) + static_cast<double>(kButtDressWinU);
        const float  minOut = std::isfinite(in.minOut) && in.minOut > 0.f ? in.minOut : 0.f;
        std::vector<float> pts;
        for (std::size_t s = 0; s < a_shapes.size(); ++s) {
            const ButtDressShape& sh = a_shapes[s];
            if (!sh.xyz) continue;
            const bool virt = ButtDressIsVirtual(sh.name);
            for (std::size_t i = 0; i < sh.n; ++i) {
                const float* p = sh.xyz + 3 * i;
                if (!std::isfinite(p[0]) || !std::isfinite(p[1]) || !std::isfinite(p[2])) continue;
                const double P[3] = { p[0], p[1], p[2] };
                if (!(ButtSegDist(P, A, B) <= win)) continue;
                if (sh.skin) { ++o.skinLeft; continue; }
                if (virt) { ++o.virtLeft; ++o.virtShape[s]; continue; }
                ++o.window;
                const double out = ButtOutside(a_naked, p);
                if (out > 0.0) ++o.outside;
                if (!(out > static_cast<double>(minOut))) continue;
                pts.insert(pts.end(), { p[0], p[1], p[2] });
                ++o.perShape[s];
            }
        }
        ButtHull dh;
        BuildButtHullDressed(a_naked, pts.data(), pts.size() / 3, minOut, dh, o.added);
        o.slabs   = dh.nSlabs;
        o.samples = static_cast<int>(dh.px.size());
        if (o.added == 0) {
            o.why = "skin size";
            if (a_dressed) *a_dressed = std::move(dh);
            return;
        }
        ButtFitIn fi;
        std::memcpy(fi.a, in.a, sizeof fi.a);
        std::memcpy(fi.b, in.b, sizeof fi.b);
        fi.r    = in.r;
        fi.outU = std::isfinite(in.outU) && in.outU > 0.f ? in.outU : 0.f;
        fi.side = in.side >= 0 ? 1 : -1;
        o.fitted = ButtRowFit(dh, fi, o.fit);
        o.why    = o.fit.why;
        if (in.skinR > 0.f && std::isfinite(in.skinR)) {
            std::vector<double> M;
            ButtFootprint(dh, A, B, static_cast<double>(in.r), fi.side, M);
            o.outSkin     = ButtOutlineOut(dh, in.skinA, in.skinB, in.skinR);
            o.contactSkin = ButtContactPct(M, in.skinA, in.skinB, in.skinR);
        }
        if (a_dressed) *a_dressed = std::move(dh);
    }

    constexpr float kHipZ0 = 40.03891f, kHipSlab = 0.5f, kHipSampleU = 0.5f, kHipWin = 0.75f;
    constexpr int   kHipNSlab = 105;
    struct HipHull {
        std::vector<float> px, py, pz, nx, ny;
        std::vector<float> ex, ey, eoff;
        int                eFirst[kHipNSlab]{}, eCount[kHipNSlab]{};
        int                sFirst[kHipNSlab]{}, sCount[kHipNSlab]{};
        int                nVerts{ 0 };
        int                nSlabs{ 0 };
        std::uint32_t      sig{ 0 };
    };

    inline void BuildHipHull(const VertexSet& a_vs, HipHull& out)
    {
        out = HipHull{};
        std::vector<std::uint8_t> arm(static_cast<std::size_t>(a_vs.maxG) + 1, 0);
        for (int g = 0; g <= a_vs.maxG && static_cast<std::size_t>(g) < a_vs.boneName.size(); ++g)
            arm[static_cast<std::size_t>(g)] = RingArmBone(a_vs.boneName[static_cast<std::size_t>(g)].c_str()) ? 1 : 0;
        struct P2 { double x, y; };
        std::vector<std::vector<P2>> slab(kHipNSlab);
        const int kReach = static_cast<int>(std::ceil(static_cast<double>(kHipWin) / static_cast<double>(kHipSlab))) + 1;
        for (int i = 0; i < a_vs.n; ++i) {
            const Vtx& v = a_vs.v[static_cast<std::size_t>(i)];
            int dom = 0;
            for (int k = 1; k < 4; ++k) if (v.w[k] > v.w[dom]) dom = k;
            const int g = v.g[dom];
            if (g >= 0 && g <= a_vs.maxG && arm[static_cast<std::size_t>(g)]) continue;
            if (!std::isfinite(v.x) || !std::isfinite(v.y) || !std::isfinite(v.z)) continue;
            const double z  = v.z;
            const int    kc = static_cast<int>(std::floor((z - kHipZ0) / kHipSlab + 0.5));
            bool         in = false;
            for (int k = kc - kReach; k <= kc + kReach; ++k) {
                if (k < 0 || k >= kHipNSlab) continue;
                if (std::fabs(z - (static_cast<double>(kHipZ0) + static_cast<double>(kHipSlab) * k)) <= static_cast<double>(kHipWin)) {
                    slab[static_cast<std::size_t>(k)].push_back({ static_cast<double>(v.x), static_cast<double>(v.y) });
                    in = true;
                }
            }
            if (in) ++out.nVerts;
        }
        std::uint32_t sig = 2166136261u;
        const auto    fnv = [&sig](float f) {
            std::uint32_t u;
            std::memcpy(&u, &f, 4);
            for (int k = 0; k < 4; ++k) { sig ^= (u >> (8 * k)) & 0xFFu; sig *= 16777619u; }
        };
        const auto cross = [](const P2& o, const P2& a, const P2& b) { return (a.x - o.x) * (b.y - o.y) - (a.y - o.y) * (b.x - o.x); };
        std::vector<P2> H;
        for (int k = 0; k < kHipNSlab; ++k) {
            auto& P       = slab[static_cast<std::size_t>(k)];
            out.eFirst[k] = static_cast<int>(out.ex.size());
            out.sFirst[k] = static_cast<int>(out.px.size());
            if (P.size() < 8) continue;
            std::sort(P.begin(), P.end(), [](const P2& p, const P2& q) { return p.x < q.x || (p.x == q.x && p.y < q.y); });
            P.erase(std::unique(P.begin(), P.end(), [](const P2& p, const P2& q) { return p.x == q.x && p.y == q.y; }), P.end());
            if (P.size() < 3) continue;
            H.assign(2 * P.size(), P2{ 0.0, 0.0 });
            std::size_t m = 0;
            for (std::size_t i = 0; i < P.size(); ++i) {
                while (m >= 2 && cross(H[m - 2], H[m - 1], P[i]) <= 0.0) --m;
                H[m++] = P[i];
            }
            for (std::size_t i = P.size() - 1, t = m + 1; i-- > 0;) {
                while (m >= t && cross(H[m - 2], H[m - 1], P[i]) <= 0.0) --m;
                H[m++] = P[i];
            }
            H.resize(m - 1);
            if (H.size() < 3) continue;
            const double zc = static_cast<double>(kHipZ0) + static_cast<double>(kHipSlab) * k;
            for (std::size_t i = 0; i < H.size(); ++i) {
                const P2&    a  = H[i];
                const P2&    b  = H[(i + 1) % H.size()];
                const double Ex = b.x - a.x, Ey = b.y - a.y, L = std::sqrt(Ex * Ex + Ey * Ey);
                if (!(L > 1e-9)) continue;
                const double Nx = Ey / L, Ny = -Ex / L;
                out.ex.push_back(static_cast<float>(Nx));
                out.ey.push_back(static_cast<float>(Ny));
                out.eoff.push_back(static_cast<float>(Nx * a.x + Ny * a.y));
                const int n = (std::max)(1, static_cast<int>(std::ceil(L / static_cast<double>(kHipSampleU))));
                for (int j = 0; j < n; ++j) {
                    const double t = static_cast<double>(j) / static_cast<double>(n);
                    out.px.push_back(static_cast<float>(a.x + t * Ex));
                    out.py.push_back(static_cast<float>(a.y + t * Ey));
                    out.pz.push_back(static_cast<float>(zc));
                    out.nx.push_back(static_cast<float>(Nx));
                    out.ny.push_back(static_cast<float>(Ny));
                    fnv(out.px.back()); fnv(out.py.back()); fnv(out.pz.back());
                }
            }
            out.eCount[k] = static_cast<int>(out.ex.size()) - out.eFirst[k];
            out.sCount[k] = static_cast<int>(out.px.size()) - out.sFirst[k];
            if (out.eCount[k] > 0) ++out.nSlabs;
        }
        out.sig = sig;
    }
    inline bool HipHullSame(const HipHull& a, const HipHull& b)
    {
        return a.sig == b.sig && a.nVerts == b.nVerts && a.px == b.px && a.py == b.py && a.pz == b.pz && a.nx == b.nx && a.ny == b.ny && a.ex == b.ex &&
               a.ey == b.ey && a.eoff == b.eoff;
    }

    struct SlabView {
        const float *px{ nullptr }, *py{ nullptr }, *pz{ nullptr }, *nx{ nullptr }, *ny{ nullptr };
        std::size_t  n{ 0 };
        const float *ex{ nullptr }, *ey{ nullptr }, *eoff{ nullptr };
        const int *  eFirst{ nullptr }, *eCount{ nullptr };
        int          nSlab{ 0 };
        double       z0{ 0.0 }, slab{ 0.5 };
    };
    inline SlabView ViewOf(const ButtHull& h)
    {
        SlabView v;
        v.px = h.px.data(); v.py = h.py.data(); v.pz = h.pz.data(); v.nx = h.nx.data(); v.ny = h.ny.data(); v.n = h.px.size();
        v.ex = h.ex.data(); v.ey = h.ey.data(); v.eoff = h.eoff.data(); v.eFirst = h.eFirst; v.eCount = h.eCount;
        v.nSlab = kButtNSlab; v.z0 = kButtZ0; v.slab = kButtSlab;
        return v;
    }
    inline SlabView ViewOf(const HipHull& h)
    {
        SlabView v;
        v.px = h.px.data(); v.py = h.py.data(); v.pz = h.pz.data(); v.nx = h.nx.data(); v.ny = h.ny.data(); v.n = h.px.size();
        v.ex = h.ex.data(); v.ey = h.ey.data(); v.eoff = h.eoff.data(); v.eFirst = h.eFirst; v.eCount = h.eCount;
        v.nSlab = kHipNSlab; v.z0 = kHipZ0; v.slab = kHipSlab;
        return v;
    }

    struct SampleSet {
        std::vector<float> px, py, pz, nx, ny;
        int                rings{ 0 };
    };

    constexpr int kRingStep = 2, kRingN = 40;
    inline void ReduceRings(const SlabView& v, const int* a_s0, const int* a_s1, int a_step, int a_n, SampleSet& out)
    {
        out = SampleSet{};
        if (a_step < 1 || a_n < 3) return;
        for (int k = 0; k < v.nSlab; k += a_step) {
            const int s0 = a_s0[k], s1 = a_s1[k];
            if (s1 - s0 < 3 || v.eCount[k] <= 0) continue;
            double per = 0.0;
            for (int i = s0; i < s1; ++i) {
                const int    j  = i + 1 < s1 ? i + 1 : s0;
                const double dx = static_cast<double>(v.px[j]) - v.px[i], dy = static_cast<double>(v.py[j]) - v.py[i];
                per += std::sqrt(dx * dx + dy * dy);
            }
            if (!(per > 1e-6)) continue;
            int    i   = s0;
            double at  = 0.0;
            for (int q = 0; q < a_n; ++q) {
                const double s = (static_cast<double>(q) + 0.5) * per / static_cast<double>(a_n);
                for (;;) {
                    const int    j  = i + 1 < s1 ? i + 1 : s0;
                    const double dx = static_cast<double>(v.px[j]) - v.px[i], dy = static_cast<double>(v.py[j]) - v.py[i];
                    const double L  = std::sqrt(dx * dx + dy * dy);
                    if (s <= at + L || i + 1 >= s1) {
                        const double t = L > 1e-12 ? (s - at) / L : 0.0;
                        out.px.push_back(static_cast<float>(v.px[i] + t * dx));
                        out.py.push_back(static_cast<float>(v.py[i] + t * dy));
                        out.pz.push_back(v.pz[i]);
                        out.nx.push_back(v.nx[i]);
                        out.ny.push_back(v.ny[i]);
                        break;
                    }
                    at += L;
                    ++i;
                }
            }
            ++out.rings;
        }
    }

    inline float OutlineOutV(const SlabView& a_h, const float a[3], const float b[3], float r)
    {
        static const std::vector<double> kDir = [] {
            std::vector<double> d(3 * kButtOutNd);
            for (int i = 0; i < kButtOutNd; ++i) {
                const double phi = std::acos(1.0 - 2.0 * (i + 0.5) / kButtOutNd), th = 3.14159265358979323846 * (1.0 + std::sqrt(5.0)) * (i + 0.5);
                d[3 * i] = std::cos(th) * std::sin(phi); d[3 * i + 1] = std::sin(th) * std::sin(phi); d[3 * i + 2] = std::cos(phi);
            }
            return d;
        }();
        const double A[3] = { a[0], a[1], a[2] }, B[3] = { b[0], b[1], b[2] }, R = r;
        double       best = -1e30;
        bool         any  = false;
        for (int it = 0; it < kButtOutNt; ++it) {
            const double t = static_cast<double>(it) / (kButtOutNt - 1);
            for (int i = 0; i < kButtOutNd; ++i) {
                const double P[3] = { A[0] + t * (B[0] - A[0]) + R * kDir[3 * i], A[1] + t * (B[1] - A[1]) + R * kDir[3 * i + 1],
                                      A[2] + t * (B[2] - A[2]) + R * kDir[3 * i + 2] };
                if (ButtSegDist(P, A, B) < R - 1e-4) continue;
                const int k = static_cast<int>(std::nearbyint((P[2] - a_h.z0) / a_h.slab));
                if (k < 0 || k >= a_h.nSlab || a_h.eCount[k] <= 0) continue;
                double m = -1e30;
                for (int e = a_h.eFirst[k], e1 = a_h.eFirst[k] + a_h.eCount[k]; e < e1; ++e)
                    m = (std::max)(m, a_h.ex[e] * P[0] + a_h.ey[e] * P[1] - a_h.eoff[e]);
                best = (std::max)(best, m);
                any  = true;
            }
        }
        return any ? static_cast<float>(best) : std::nanf("");
    }

    enum FootKind : int { kFootBack = 0, kFootSide = 1, kFootFront = 2 };
    inline void FootprintOf(const float* px, const float* py, const float* pz, const float* nx, const float* ny, std::size_t n, const double A0[3],
                            const double B0[3], double r0, int side, int kind, std::vector<double>& M)
    {
        M.clear();
        const double ab[3] = { B0[0] - A0[0], B0[1] - A0[1], B0[2] - A0[2] };
        const double l2    = ab[0] * ab[0] + ab[1] * ab[1] + ab[2] * ab[2];
        for (std::size_t i = 0; i < n; ++i) {
            const double p[3] = { px[i], py[i], pz[i] };
            if (kind != kFootFront && !(p[0] * side > 0.0)) continue;
            if (kind == kFootBack) {
                if (!(ny[i] < -0.3f)) continue;
            } else if (kind == kFootFront) {
                if (!(ny[i] >= 0.3f)) continue;
            } else {
                if (!(ny[i] >= -0.3f) || !(static_cast<double>(nx[i]) * side >= std::fabs(static_cast<double>(ny[i])))) continue;
            }
            double u = l2 > 0.0 ? ((p[0] - A0[0]) * ab[0] + (p[1] - A0[1]) * ab[1] + (p[2] - A0[2]) * ab[2]) / l2 : 0.0;
            u        = u < 0.0 ? 0.0 : (u > 1.0 ? 1.0 : u);
            const double d[3] = { p[0] - A0[0] - u * ab[0], p[1] - A0[1] - u * ab[1], p[2] - A0[2] - u * ab[2] };
            const double dist = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
            if (!(std::fabs(dist - r0) <= 3.0)) continue;
            const double rh = (std::max)(std::sqrt(d[0] * d[0] + d[1] * d[1]), 1e-6);
            if (!((nx[i] * d[0] + ny[i] * d[1]) / rh > 0.3)) continue;
            M.push_back(p[0]); M.push_back(p[1]); M.push_back(p[2]);
        }
    }
    struct RowFitOut : ButtFitOut {
        int polishEvals{ 0 };
        int searchN{ 0 };
        int rings{ 0 };
    };

    inline bool SlabRowFit(const SlabView& a_full, const float* spx, const float* spy, const float* spz, const float* snx, const float* sny, std::size_t sn,
                           int a_rings, const ButtFitIn& in, int a_kind, int a_minFoot, bool a_polish, RowFitOut& o)
    {
        o = RowFitOut{};
        o.searchN = static_cast<int>(sn);
        o.rings   = a_rings;
        const double A0[3] = { in.a[0], in.a[1], in.a[2] }, B0[3] = { in.b[0], in.b[1], in.b[2] }, r0 = in.r;
        const double M0[3] = { 0.5 * (A0[0] + B0[0]), 0.5 * (A0[1] + B0[1]), 0.5 * (A0[2] + B0[2]) };
        const double h0[3] = { 0.5 * (A0[0] - B0[0]), 0.5 * (A0[1] - B0[1]), 0.5 * (A0[2] - B0[2]) };
        const double L     = std::sqrt(h0[0] * h0[0] + h0[1] * h0[1] + h0[2] * h0[2]);

        const double outU  = std::isfinite(in.outU) && (in.outU > 0.f || in.allowInside) ? static_cast<double>(in.outU) : 0.0;
        const int    side  = in.side >= 0 ? 1 : -1;
        for (double v : { A0[0], A0[1], A0[2], B0[0], B0[1], B0[2], r0 })
            if (!std::isfinite(v)) { o.why = "a non-finite data row"; return false; }
        if (!(r0 > 0.2) || !(L > 1e-4)) { o.why = "a degenerate data row"; return false; }
        if (a_full.n == 0 || sn == 0) { o.why = "no outline"; return false; }
        std::vector<double> M, C, All, Mf, Cf;
        FootprintOf(spx, spy, spz, snx, sny, sn, A0, B0, r0, side, a_kind, M);
        o.footN = static_cast<int>(M.size() / 3);
        if (o.footN < a_minFoot) { o.why = a_rings > 0 ? "too few footprint points on the rings" : "fewer than 50 footprint points"; return false; }
        for (std::size_t i = 0; i < sn; ++i) {
            const double p[3] = { spx[i], spy[i], spz[i] };
            if (ButtSegDist(p, A0, B0) <= r0 + 4.0) C.insert(C.end(), { p[0] + outU * snx[i], p[1] + outU * sny[i], p[2] });
        }
        All.reserve(3 * a_full.n);
        for (std::size_t i = 0; i < a_full.n; ++i) {
            const double p[3] = { a_full.px[i], a_full.py[i], a_full.pz[i] };
            const double q[3] = { p[0] + outU * a_full.nx[i], p[1] + outU * a_full.ny[i], p[2] };
            All.insert(All.end(), { q[0], q[1], q[2] });
            if (a_polish && ButtSegDist(p, A0, B0) <= r0 + 4.0) Cf.insert(Cf.end(), { q[0], q[1], q[2] });
        }
        if (a_polish) FootprintOf(a_full.px, a_full.py, a_full.pz, a_full.nx, a_full.ny, a_full.n, A0, B0, r0, side, a_kind, Mf);
        o.consN = static_cast<int>(C.size() / 3);
        constexpr double kDeg = 3.14159265358979323846 / 180.0;
        const auto axis = [&](const double x[5], double h[3]) {
            const double cp = std::cos(x[3] * kDeg), sp = std::sin(x[3] * kDeg), cy = std::cos(x[4] * kDeg), sy = std::sin(x[4] * kDeg);
            const double hx = h0[0], hy = h0[1] * cp - h0[2] * sp, hz = h0[1] * sp + h0[2] * cp;
            h[0] = hx * cy - hy * sy; h[1] = hx * sy + hy * cy; h[2] = hz;
        };
        const double kLr = L + r0, kInvL = 1.0 / L, kR2 = r0 * r0;
        const auto   smin = [&](const std::vector<double>& Q, const double m[3], const double h[3], std::size_t& arg) {
            const double  mx = m[0], my = m[1], mz = m[2], hx = h[0], hy = h[1], hz = h[2];
            const double* p  = Q.data();
            const std::size_t n = Q.size() / 3;
            double        s  = 1e300, bA = 1e300, bQ = 1e300, bR = 1e300;
            std::size_t   at = arg < n ? arg : 0;
            for (std::size_t j = 0; j <= n; ++j) {
                const std::size_t i = j == 0 ? at : j - 1;
                if (i >= n) break;
                const double q[3] = { p[3 * i] - mx, p[3 * i + 1] - my, p[3 * i + 2] - mz };
                const double a    = (q[0] * hx + q[1] * hy + q[2] * hz) * kInvL;
                const double q2   = q[0] * q[0] + q[1] * q[1] + q[2] * q[2];
                if (q2 >= bQ || std::fabs(a) >= bA || q2 - a * a >= bR) continue;
                const double g = ButtGauge(q, h, L, r0);
                if (g < s) {
                    s  = g;
                    at = i;
                    const double sb = s * (1.0 + 1e-9);
                    bA = sb * kLr;
                    bQ = bA * bA;
                    bR = sb * sb * kR2;
                }
            }
            arg = at;
            return s;
        };
        std::size_t argC = 0, argCf = 0, argAll = 0;
        const auto  costOn = [&](const std::vector<double>& Cs, const std::vector<double>& Ms, std::size_t& arg, const double x[5]) {
            double h[3];
            axis(x, h);
            const double m[3] = { M0[0] + x[0], M0[1] + x[1], M0[2] + x[2] };
            const double s    = smin(Cs, m, h, arg);
            double       A[3], B[3];
            for (int k = 0; k < 3; ++k) { A[k] = m[k] + s * h[k]; B[k] = m[k] - s * h[k]; }
            const double  rr    = s * r0;
            const double  ab[3] = { B[0] - A[0], B[1] - A[1], B[2] - A[2] };
            const double  l2    = ab[0] * ab[0] + ab[1] * ab[1] + ab[2] * ab[2];
            const double* p     = Ms.data();
            double        sum   = 0.0;
            for (std::size_t i = 0, n = Ms.size() / 3; i < n; ++i, p += 3) {
                double u = l2 > 0.0 ? ((p[0] - A[0]) * ab[0] + (p[1] - A[1]) * ab[1] + (p[2] - A[2]) * ab[2]) / l2 : 0.0;
                u        = u < 0.0 ? 0.0 : (u > 1.0 ? 1.0 : u);
                const double dv[3] = { p[0] - A[0] - u * ab[0], p[1] - A[1] - u * ab[1], p[2] - A[2] - u * ab[2] };
                const double d     = std::sqrt(dv[0] * dv[0] + dv[1] * dv[1] + dv[2] * dv[2]) - rr;
                sum += d * d;
            }
            return Ms.empty() ? 1e300 : sum / static_cast<double>(Ms.size() / 3);
        };
        const auto cost = [&](const double x[5]) { ++o.evals; return costOn(C, M, argC, x); };
        static constexpr double kStart[7][3] = { { 0, 0, 0 }, { 0, 1, 0 }, { 0, -1, 0 }, { 0, 0, 1 }, { 0, 0, -1 }, { 1, 0, 0 }, { -1, 0, 0 } };
        double best[5] = { 0, 0, 0, 0, 0 }, bestC = 1e300;
        for (const auto& st : kStart) {
            double x[5] = { st[0], st[1], st[2], 0.0, 0.0 };
            double c    = cost(x);
            double step[5] = { 1.0, 1.0, 1.0, 8.0, 8.0 };
            for (int round = 0; round < 5; ++round) {
                for (int d = 0; d < 5; ++d)
                    for (int sg = 1; sg >= -1; sg -= 2)
                        for (int k = 0; k < 16; ++k) {
                            double x2[5] = { x[0], x[1], x[2], x[3], x[4] };
                            x2[d] += sg * step[d];
                            const double c2 = cost(x2);
                            if (c2 < c - 1e-12) { std::memcpy(x, x2, sizeof x); c = c2; }
                            else break;
                        }
                for (double& s : step) s *= 0.5;
            }
            if (c < bestC) { std::memcpy(best, x, sizeof best); bestC = c; }
        }
        if (a_polish && !Mf.empty() && !Cf.empty()) {
            double x[5];
            std::memcpy(x, best, sizeof x);
            double c       = (++o.polishEvals, costOn(Cf, Mf, argCf, x));
            double step[5] = { 0.25, 0.25, 0.25, 2.0, 2.0 };
            for (int round = 0; round < 2; ++round) {
                for (int d = 0; d < 5; ++d)
                    for (int sg = 1; sg >= -1; sg -= 2)
                        for (int k = 0; k < 16; ++k) {
                            double x2[5] = { x[0], x[1], x[2], x[3], x[4] };
                            x2[d] += sg * step[d];
                            ++o.polishEvals;
                            const double c2 = costOn(Cf, Mf, argCf, x2);
                            if (c2 < c - 1e-12) { std::memcpy(x, x2, sizeof x); c = c2; }
                            else break;
                        }
                for (double& s : step) s *= 0.5;
            }
            std::memcpy(best, x, sizeof best);
            bestC = c;
        }
        double h[3];
        axis(best, h);
        const double m[3] = { M0[0] + best[0], M0[1] + best[1], M0[2] + best[2] };
        const double s    = smin(All, m, h, argAll);
        for (int k = 0; k < 3; ++k) {
            o.a[k] = static_cast<float>(m[k] + s * h[k]);
            o.b[k] = static_cast<float>(m[k] - s * h[k]);
            o.t[k] = static_cast<float>(best[k]);
        }
        o.r     = static_cast<float>(s * r0);
        o.s     = static_cast<float>(s);
        o.pitch = static_cast<float>(best[3]);
        o.yaw   = static_cast<float>(best[4]);
        o.cost  = bestC;
        bool fin = std::isfinite(s) && s > 0.0 && std::isfinite(o.r) && o.r >= 0.2f;
        for (int k = 0; k < 3; ++k) fin = fin && std::isfinite(o.a[k]) && std::isfinite(o.b[k]);
        if (!fin) { o.why = "a non-finite / degenerate fit"; return false; }
        if (Mf.empty()) FootprintOf(a_full.px, a_full.py, a_full.pz, a_full.nx, a_full.ny, a_full.n, A0, B0, r0, side, a_kind, Mf);
        o.outData     = OutlineOutV(a_full, in.a, in.b, in.r);
        o.outFit      = OutlineOutV(a_full, o.a, o.b, o.r);
        o.contactData = ButtContactPct(Mf, in.a, in.b, in.r);
        o.contactFit  = ButtContactPct(Mf, o.a, o.b, o.r);
        o.ok          = true;
        o.why         = "fitted";
        return true;
    }

    inline bool HipRowFit(const HipHull& a_h, const ButtFitIn& in, RowFitOut& o, int a_foot = kFootSide)
    {
        const SlabView v = ViewOf(a_h);
        int            s1[kHipNSlab];
        for (int k = 0; k < kHipNSlab; ++k) s1[k] = a_h.sFirst[k] + a_h.sCount[k];
        SampleSet rs;
        ReduceRings(v, a_h.sFirst, s1, kRingStep, kRingN, rs);
        return SlabRowFit(v, rs.px.data(), rs.py.data(), rs.pz.data(), rs.nx.data(), rs.ny.data(), rs.px.size(), rs.rings, in, a_foot, 12, true, o);
    }

    inline bool ButtRowFitRings(const ButtHull& a_h, const ButtFitIn& in, RowFitOut& o)
    {
        const SlabView v = ViewOf(a_h);
        int            s0[kButtNSlab], s1[kButtNSlab];
        if (!ButtSlabRanges(a_h, s0, s1))
            return SlabRowFit(v, v.px, v.py, v.pz, v.nx, v.ny, v.n, 0, in, kFootBack, 50, false, o);
        SampleSet rs;
        ReduceRings(v, s0, s1, kRingStep, kRingN, rs);
        return SlabRowFit(v, rs.px.data(), rs.py.data(), rs.pz.data(), rs.nx.data(), rs.ny.data(), rs.px.size(), rs.rings, in, kFootBack, 12, true, o);
    }

    constexpr double kCoverOutW      = 10.0;
    constexpr double kCoverPastW     = 1.0;
    constexpr int    kCoverMinFoot   = 50;
    constexpr int    kCoverSearchPts = 256;

    constexpr double kTf1OutW        = 1.0;
    constexpr double kTf1PastW       = 2.0;

    struct CoverOut {
        int   pts{ 0 }, win{ 0 }, used{ 0 }, usedWin{ 0 };
        float covData{ 0.f }, covToday{ -1.f }, covFit{ 0.f };
        float out03Data{ 0.f }, out03Today{ -1.f }, out03Fit{ 0.f };
        float outMaxData{ 0.f }, outMaxToday{ -1.f }, outMaxFit{ 0.f };
        float pastMaxData{ 0.f }, pastMaxToday{ -1.f }, pastMaxFit{ 0.f };
        float move{ 0.f };
    };

    inline double CoverSegE(const double p[3], const double A[3], const double B[3], double r)
    {
        const double ab[3] = { B[0] - A[0], B[1] - A[1], B[2] - A[2] };
        const double l2    = ab[0] * ab[0] + ab[1] * ab[1] + ab[2] * ab[2];
        double       t     = l2 > 1e-12 ? ((p[0] - A[0]) * ab[0] + (p[1] - A[1]) * ab[1] + (p[2] - A[2]) * ab[2]) / l2 : 0.0;
        t                  = t < 0.0 ? 0.0 : (t > 1.0 ? 1.0 : t);
        const double d[3]  = { p[0] - A[0] - t * ab[0], p[1] - A[1] - t * ab[1], p[2] - A[2] - t * ab[2] };
        return std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]) - r;
    }

    inline void CoverMeasure(const std::vector<double>& F, const std::vector<double>& W, const float a[3], const float b[3], float r, float& cov, float& out03,
                             float& outMax, float& pastMax)
    {
        const double A[3] = { a[0], a[1], a[2] }, B[3] = { b[0], b[1], b[2] };
        std::size_t  in = 0, o3 = 0, n = 0;
        double       om = 0.0, pm = 0.0;
        for (std::size_t i = 0; i + 2 < F.size(); i += 3) {
            const double e = CoverSegE(&F[i], A, B, r);
            if (!std::isfinite(e)) continue;
            ++n;
            if (e <= 0.0) ++in;
            else {
                om = (std::max)(om, e);
                if (e > 0.3) ++o3;
            }
        }
        for (std::size_t i = 0; i + 2 < W.size(); i += 3) {
            const double e = CoverSegE(&W[i], A, B, r);
            if (std::isfinite(e) && -e > pm) pm = -e;
        }
        cov     = n ? static_cast<float>(100.0 * static_cast<double>(in) / static_cast<double>(n)) : 0.f;
        out03   = n ? static_cast<float>(100.0 * static_cast<double>(o3) / static_cast<double>(n)) : 0.f;
        outMax  = static_cast<float>(om);
        pastMax = static_cast<float>(pm);
    }

    inline bool CoverRowFit(const SlabView& a_full, const ButtFitIn& in, int a_kind, float a_band, float a_shift, const float* a_today, RowFitOut& o, CoverOut& c,
                            double a_outW = kCoverOutW, double a_pastW = kCoverPastW)
    {
        o = RowFitOut{};
        c = CoverOut{};
        const double A0[3] = { in.a[0], in.a[1], in.a[2] }, B0[3] = { in.b[0], in.b[1], in.b[2] }, r0 = in.r;
        const double band  = std::isfinite(a_band) && a_band > 0.f ? static_cast<double>(a_band) : 0.0;
        const double shift = std::isfinite(a_shift) && a_shift > 0.f ? static_cast<double>(a_shift) : 0.0;
        const int    side  = in.side >= 0 ? 1 : -1;
        for (double v : { A0[0], A0[1], A0[2], B0[0], B0[1], B0[2], r0 })
            if (!std::isfinite(v)) { o.why = "a non-finite data row"; return false; }
        if (!(r0 > 0.2)) { o.why = "a degenerate data row"; return false; }
        if (a_full.n == 0) { o.why = "no outline"; return false; }
        std::vector<double> F, W;
        FootprintOf(a_full.px, a_full.py, a_full.pz, a_full.nx, a_full.ny, a_full.n, A0, B0, r0, side, a_kind, F);
        for (std::size_t i = 0; i < a_full.n; ++i) {
            const double p[3] = { a_full.px[i], a_full.py[i], a_full.pz[i] };
            if (!std::isfinite(p[0]) || !std::isfinite(p[1]) || !std::isfinite(p[2])) continue;
            if (ButtSegDist(p, A0, B0) <= r0 + 4.0) W.insert(W.end(), { p[0], p[1], p[2] });
        }
        o.footN = static_cast<int>(F.size() / 3);
        o.consN = static_cast<int>(W.size() / 3);
        c.pts   = o.footN;
        c.win   = o.consN;
        if (o.footN < kCoverMinFoot) { o.why = "fewer than 50 footprint points"; return false; }

        const auto sub = [](const std::vector<double>& S, std::vector<double>& D) {
            const std::size_t n    = S.size() / 3;
            const std::size_t step = (std::max)(std::size_t{ 1 }, (n + static_cast<std::size_t>(kCoverSearchPts) - 1) / static_cast<std::size_t>(kCoverSearchPts));
            D.clear();
            D.reserve(3 * (n / step + 1));
            for (std::size_t i = 0; i < n; i += step) D.insert(D.end(), { S[3 * i], S[3 * i + 1], S[3 * i + 2] });
        };
        std::vector<double> Fs, Ws;
        sub(F, Fs);
        sub(W, Ws);
        o.searchN = static_cast<int>(Fs.size() / 3);
        c.used    = o.searchN;
        c.usedWin = static_cast<int>(Ws.size() / 3);
        const double M0[3] = { 0.5 * (A0[0] + B0[0]), 0.5 * (A0[1] + B0[1]), 0.5 * (A0[2] + B0[2]) };
        const double h0[3] = { 0.5 * (A0[0] - B0[0]), 0.5 * (A0[1] - B0[1]), 0.5 * (A0[2] - B0[2]) };
        const double L     = std::sqrt(h0[0] * h0[0] + h0[1] * h0[1] + h0[2] * h0[2]);

        double hu[3] = { 0.0, 0.0, 1.0 };
        if (L > 1e-9) for (int k = 0; k < 3; ++k) hu[k] = h0[k] / L;
        const double ref[3] = { std::fabs(hu[2]) < 0.9 ? 0.0 : 1.0, 0.0, std::fabs(hu[2]) < 0.9 ? 1.0 : 0.0 };
        double       e1[3]  = { hu[1] * ref[2] - hu[2] * ref[1], hu[2] * ref[0] - hu[0] * ref[2], hu[0] * ref[1] - hu[1] * ref[0] };
        const double l1     = std::sqrt(e1[0] * e1[0] + e1[1] * e1[1] + e1[2] * e1[2]);
        for (double& v : e1) v /= l1;
        const double     e2[3] = { hu[1] * e1[2] - hu[2] * e1[1], hu[2] * e1[0] - hu[0] * e1[2], hu[0] * e1[1] - hu[1] * e1[0] };
        constexpr double kDeg  = 3.14159265358979323846 / 180.0;
        const auto rot = [](const double v[3], const double k[3], double a, double out[3]) {
            const double cs = std::cos(a), sn = std::sin(a), kv = k[0] * v[0] + k[1] * v[1] + k[2] * v[2];
            const double x[3] = { k[1] * v[2] - k[2] * v[1], k[2] * v[0] - k[0] * v[2], k[0] * v[1] - k[1] * v[0] };
            for (int j = 0; j < 3; ++j) out[j] = v[j] * cs + x[j] * sn + k[j] * kv * (1.0 - cs);
        };
        const auto geo = [&](const double x[6], double A[3], double B[3], double& r) {
            double t[3], h[3];
            rot(h0, e1, x[3] * kDeg, t);
            rot(t, e2, x[4] * kDeg, h);
            for (int k = 0; k < 3; ++k) {
                A[k] = M0[k] + x[k] + x[5] * h[k];
                B[k] = M0[k] + x[k] - x[5] * h[k];
            }
            r = x[5] * r0;
        };
        const auto cost = [&](const double x[6]) {
            ++o.evals;
            if (!(x[5] > 0.3)) return 1e300;
            double A[3], B[3], r;
            geo(x, A, B, r);
            double sumF = 0.0, sumW = 0.0;
            for (std::size_t i = 0; i + 2 < Fs.size(); i += 3) {
                const double e = CoverSegE(&Fs[i], A, B, r) - shift;
                if (e > 0.0) sumF += a_outW * e * e;
                else if (-e > band) sumF += (-e - band) * (-e - band);
            }
            for (std::size_t i = 0; i + 2 < Ws.size(); i += 3) {
                const double e = CoverSegE(&Ws[i], A, B, r) - shift;
                if (-e > band) sumW += (-e - band) * (-e - band);
            }
            const double cc = sumF / static_cast<double>(Fs.size() / 3) + (Ws.empty() ? 0.0 : a_pastW * sumW / static_cast<double>(Ws.size() / 3));
            return std::isfinite(cc) ? cc : 1e300;
        };
        double x[6]     = { 0.0, 0.0, 0.0, 0.0, 0.0, 1.0 };
        double cc       = cost(x);
        double step6[6] = { 1.0, 1.0, 1.0, 8.0, 8.0, 0.1 };
        for (int round = 0; round < 5; ++round) {
            for (int d = 0; d < 6; ++d)
                for (int sg = 1; sg >= -1; sg -= 2)
                    for (int k = 0; k < 16; ++k) {
                        double x2[6] = { x[0], x[1], x[2], x[3], x[4], x[5] };
                        x2[d] += sg * step6[d];
                        const double c2 = cost(x2);
                        if (c2 < cc - 1e-12) { std::memcpy(x, x2, sizeof x); cc = c2; }
                        else break;
                    }
            for (double& s : step6) s *= 0.5;
        }
        double A[3], B[3], r;
        geo(x, A, B, r);
        bool fin = std::isfinite(cc) && cc < 1e299 && std::isfinite(r) && r >= 0.2;
        for (int k = 0; k < 3; ++k) fin = fin && std::isfinite(A[k]) && std::isfinite(B[k]);
        if (!fin) { o.why = "a non-finite / degenerate fit"; return false; }
        for (int k = 0; k < 3; ++k) {
            o.a[k] = static_cast<float>(A[k]);
            o.b[k] = static_cast<float>(B[k]);
            o.t[k] = static_cast<float>(x[k]);
        }
        o.r     = static_cast<float>(r);
        o.s     = static_cast<float>(x[5]);
        o.pitch = static_cast<float>(x[3]);
        o.yaw   = static_cast<float>(x[4]);
        o.cost  = cc;
        c.move  = static_cast<float>(std::sqrt(x[0] * x[0] + x[1] * x[1] + x[2] * x[2]));
        o.outData     = OutlineOutV(a_full, in.a, in.b, in.r);
        o.outFit      = OutlineOutV(a_full, o.a, o.b, o.r);
        o.contactData = ButtContactPct(F, in.a, in.b, in.r);
        o.contactFit  = ButtContactPct(F, o.a, o.b, o.r);
        CoverMeasure(F, W, in.a, in.b, in.r, c.covData, c.out03Data, c.outMaxData, c.pastMaxData);
        CoverMeasure(F, W, o.a, o.b, o.r, c.covFit, c.out03Fit, c.outMaxFit, c.pastMaxFit);
        if (a_today && std::isfinite(a_today[6]) && a_today[6] > 0.f) CoverMeasure(F, W, a_today, a_today + 3, a_today[6], c.covToday, c.out03Today, c.outMaxToday, c.pastMaxToday);
        o.ok  = true;
        o.why = "fitted";
        return true;
    }

    inline bool ButtRowFitCost(const ButtHull& a_h, const ButtFitIn& in, float a_band, float a_shift, const float* a_today, RowFitOut& o, CoverOut& c)
    {
        return CoverRowFit(ViewOf(a_h), in, kFootBack, a_band, a_shift, a_today, o, c);
    }

    inline bool HipRowFitCover(const HipHull& a_h, const ButtFitIn& in, int a_foot, float a_band, float a_shift, const float* a_today, RowFitOut& o, CoverOut& c, bool a_tf1)
    {
        return CoverRowFit(ViewOf(a_h), in, a_foot, a_band, a_shift, a_today, o, c, a_tf1 ? kTf1OutW : kCoverOutW, a_tf1 ? kTf1PastW : kCoverPastW);
    }

    inline constexpr RingFrame kThighRt[2] = {
        { { 6.61507f, 0.00039f, 64.13076f }, { -0.9934302f, 0.0439810f, 0.1056506f, 0.0371079f, 0.9971186f, -0.0661622f, -0.1082561f, -0.0618070f, -0.9921998f } },
        { { -6.61508f, 0.00039f, 64.13076f }, { -0.9934302f, -0.0439815f, -0.1056510f, -0.0371081f, 0.9971184f, -0.0661653f, 0.1082566f, -0.0618101f, -0.9921996f } },
    };

    inline bool PadOverOutline(const SlabView& a_h, const float a[3], const float b[3], float r, int side, float& p50, float& p90)
    {
        const double A[3] = { a[0], a[1], a[2] }, B[3] = { b[0], b[1], b[2] };
        const double ab[3] = { B[0] - A[0], B[1] - A[1], B[2] - A[2] };
        const double l2    = ab[0] * ab[0] + ab[1] * ab[1] + ab[2] * ab[2];
        if (!(l2 > 0.0)) return false;
        std::vector<float> v;
        for (std::size_t i = 0; i < a_h.n; ++i) {
            if (!(a_h.px[i] * side > 0.f) || !(a_h.nx[i] * side >= std::fabs(a_h.ny[i]))) continue;
            const double p[3] = { a_h.px[i], a_h.py[i], a_h.pz[i] };
            const double u    = ((p[0] - A[0]) * ab[0] + (p[1] - A[1]) * ab[1] + (p[2] - A[2]) * ab[2]) / l2;
            if (!(u > 0.0 && u < 1.0)) continue;
            const double d[3] = { p[0] - A[0] - u * ab[0], p[1] - A[1] - u * ab[1], p[2] - A[2] - u * ab[2] };
            const double pad  = static_cast<double>(r) - std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
            if (pad > -4.0 && pad < 4.0) v.push_back(static_cast<float>(pad));
        }
        if (v.empty()) return false;
        std::sort(v.begin(), v.end());
        p50 = v[v.size() / 2];
        p90 = v[static_cast<std::size_t>(0.9 * static_cast<double>(v.size()))];
        return true;
    }

    constexpr float kHipSkinZ0 = 30.f, kHipSkinZ1 = 100.f;
    struct HipSkin {
        std::vector<float> x, y, z, w;
        int                nVerts{ 0 };
        std::uint32_t      sig{ 0 };
    };

    inline int HipChainSide(const std::string& a_name)
    {
        static constexpr const char* kPart[9] = { "Thigh", "RearThigh", "FrontThigh", "Calf", "RearCalf", "Foot", "BackThigh", "PreRear", "PreFront" };
        for (int s = 0; s < 2; ++s)
            for (const char* p : kPart) {
                const std::string k = std::string(s ? "NPC L " : "NPC R ") + p;
                if (a_name.find(k) != std::string::npos) return s + 1;
            }
        return 0;
    }
    inline void BuildHipSkin(const VertexSet& a_vs, HipSkin& out)
    {
        out = HipSkin{};
        const std::size_t         nb = static_cast<std::size_t>(a_vs.maxG < 0 ? 0 : a_vs.maxG) + 1;
        std::vector<std::uint8_t> arm(nb, 0), chain(nb, 0);
        for (int g = 0; g <= a_vs.maxG && static_cast<std::size_t>(g) < a_vs.boneName.size(); ++g) {
            arm[static_cast<std::size_t>(g)]   = RingArmBone(a_vs.boneName[static_cast<std::size_t>(g)].c_str()) ? 1 : 0;
            chain[static_cast<std::size_t>(g)] = static_cast<std::uint8_t>(HipChainSide(a_vs.boneName[static_cast<std::size_t>(g)]));
        }
        std::uint32_t sig = 2166136261u;
        const auto    fnv = [&sig](float f) {
            std::uint32_t u;
            std::memcpy(&u, &f, 4);
            for (int k = 0; k < 4; ++k) { sig ^= (u >> (8 * k)) & 0xFFu; sig *= 16777619u; }
        };
        for (int i = 0; i < a_vs.n; ++i) {
            const Vtx& v = a_vs.v[static_cast<std::size_t>(i)];
            ++out.nVerts;
            int dom = 0;
            for (int k = 1; k < 4; ++k) if (v.w[k] > v.w[dom]) dom = k;
            const int g = v.g[dom];
            if (g >= 0 && g <= a_vs.maxG && arm[static_cast<std::size_t>(g)]) continue;
            if (!std::isfinite(v.x) || !std::isfinite(v.y) || !std::isfinite(v.z)) continue;
            if (!(std::fabs(v.x) > 1.f) || v.z < kHipSkinZ0 || v.z > kHipSkinZ1) continue;
            const std::uint8_t side = v.x > 0.f ? 1 : 2;
            float              s    = 0.f;
            for (int k = 0; k < 4; ++k) {
                const int gk = v.g[k];
                if (gk >= 0 && gk <= a_vs.maxG && chain[static_cast<std::size_t>(gk)] == side) s += v.w[k];
            }
            out.x.push_back(v.x);
            out.y.push_back(v.y);
            out.z.push_back(v.z);
            out.w.push_back(s);
            fnv(v.x); fnv(v.y); fnv(v.z); fnv(s);
        }
        out.sig = sig;
    }
    inline bool HipSkinSame(const HipSkin& a, const HipSkin& b)
    {
        return a.sig == b.sig && a.nVerts == b.nVerts && a.x == b.x && a.y == b.y && a.z == b.z && a.w == b.w;
    }
    struct HipShare {
        float wTop{ 1.f }, wLow{ 1.f };
        int   nTop{ 0 }, nLow{ 0 }, nNear{ 0 };
    };
    inline void HipEndShare(const HipSkin& a_s, const float A[3], const float B[3], float r, int a_side, HipShare& o)
    {
        o = HipShare{};
        const double ab[3] = { static_cast<double>(B[0]) - A[0], static_cast<double>(B[1]) - A[1], static_cast<double>(B[2]) - A[2] };
        const double l2    = ab[0] * ab[0] + ab[1] * ab[1] + ab[2] * ab[2];
        const bool   topA  = A[2] >= B[2];
        double       sT = 0.0, sL = 0.0;
        for (std::size_t i = 0; i < a_s.x.size(); ++i) {
            if (!(a_s.x[i] * static_cast<float>(a_side) > 1.f)) continue;
            const double p[3] = { static_cast<double>(a_s.x[i]) - A[0], static_cast<double>(a_s.y[i]) - A[1], static_cast<double>(a_s.z[i]) - A[2] };
            double       u    = l2 > 0.0 ? (p[0] * ab[0] + p[1] * ab[1] + p[2] * ab[2]) / l2 : 0.0;
            u                 = u < 0.0 ? 0.0 : (u > 1.0 ? 1.0 : u);
            const double d[3] = { p[0] - u * ab[0], p[1] - u * ab[1], p[2] - u * ab[2] };
            const double dist = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
            if (!(static_cast<double>(r) - dist > -1.5)) continue;
            ++o.nNear;
            const double ut = topA ? u : 1.0 - u;
            if (ut < 0.25) { sT += a_s.w[i]; ++o.nTop; }
            if (ut > 0.75) { sL += a_s.w[i]; ++o.nLow; }
        }
        o.wTop = o.nTop ? static_cast<float>(sT / o.nTop) : 1.f;
        o.wLow = o.nLow ? static_cast<float>(sL / o.nLow) : 1.f;
    }

    constexpr std::uint8_t kScRingArm = 1;
    constexpr std::uint8_t kScArmNoClav = 2;
    constexpr std::uint8_t kScArmR = 4, kScArmL = 8;
    constexpr std::uint8_t kScLegR = 16, kScLegL = 32;
    constexpr double       kSkinClavZ = 92.04;
    struct SkinCloud {
        std::vector<float>        x, y, z;
        std::vector<std::uint8_t> code;
        int                       nBody{ 0 }, nHands{ 0 }, nFeet{ 0 }, nHead{ 0 };
        std::uint32_t             sig{ 0 };
    };
    inline bool SkinArmNoClav(const char* a_name)
    {
        if (!a_name) return false;
        static constexpr const char* kArm[4] = { "arm", "hand", "finger", "thumb" };
        for (const char* p = a_name; *p; ++p)
            for (const char* w : kArm) {
                int k = 0;
                while (w[k] && p[k] && (p[k] == w[k] || p[k] == static_cast<char>(w[k] - 32))) ++k;
                if (!w[k]) return true;
            }
        return false;
    }

    inline char SkinSideOf(const std::string& a_b)
    {
        const auto word = [](char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_'; };
        for (const char S : { 'R', 'L' }) {
            for (std::size_t i = 0; i < a_b.size(); ++i) {
                if (a_b[i] != S) continue;
                const bool pre = i == 0 || !word(a_b[i - 1]), post = i + 1 >= a_b.size() || !word(a_b[i + 1]);
                if (pre && post) return S;
                if (i >= 1 && a_b[i - 1] == '_' && i + 1 < a_b.size() && a_b[i + 1] >= '0' && a_b[i + 1] <= '9') return S;
            }
            if (a_b.find(S == 'R' ? "Soft_R" : "Soft_L") != std::string::npos) return S;
        }
        return 'C';
    }
    inline std::uint8_t SkinBoneCode(const std::string& a_name)
    {
        std::uint8_t c = 0;
        if (RingArmBone(a_name.c_str())) c |= kScRingArm;
        if (SkinArmNoClav(a_name.c_str())) c |= kScArmNoClav;
        const char s = SkinSideOf(a_name);
        if (s == 'R' || s == 'L') {
            static constexpr const char* kArmB[6] = { "UpperArm", "Upperarm", "Forearm", "Hand", "Finger", "Thumb" };
            static constexpr const char* kLegB[5] = { "Thigh", "Calf", "rClf", "Foot", "Toe" };
            for (const char* k : kArmB)
                if (a_name.find(k) != std::string::npos) { c |= s == 'R' ? kScArmR : kScArmL; break; }
            for (const char* k : kLegB)
                if (a_name.find(k) != std::string::npos) { c |= s == 'R' ? kScLegR : kScLegL; break; }
        }
        return c;
    }

    inline void SkinCloudAdd(const VertexSet& a_vs, SkinCloud& out)
    {
        std::vector<std::uint8_t> tab(static_cast<std::size_t>(a_vs.maxG < 0 ? 0 : a_vs.maxG) + 1, 0);
        for (int g = 0; g <= a_vs.maxG && static_cast<std::size_t>(g) < a_vs.boneName.size(); ++g)
            tab[static_cast<std::size_t>(g)] = SkinBoneCode(a_vs.boneName[static_cast<std::size_t>(g)]);
        for (int i = 0; i < a_vs.n; ++i) {
            const Vtx& v = a_vs.v[static_cast<std::size_t>(i)];
            if (!std::isfinite(v.x) || !std::isfinite(v.y) || !std::isfinite(v.z)) continue;
            int dom = 0;
            for (int k = 1; k < 4; ++k) if (v.w[k] > v.w[dom]) dom = k;
            const int g = v.g[dom];
            out.x.push_back(v.x);
            out.y.push_back(v.y);
            out.z.push_back(v.z);
            out.code.push_back((v.w[dom] > 0.f && g >= 0 && g <= a_vs.maxG) ? tab[static_cast<std::size_t>(g)] : static_cast<std::uint8_t>(0));
        }
    }

    inline void BuildSkinCloud(const VertexSet& a_body, const VertexSet* a_hands, const VertexSet* a_feet, const float* a_head, int a_nHead, SkinCloud& out)
    {
        out = SkinCloud{};
        SkinCloudAdd(a_body, out);
        out.nBody = static_cast<int>(out.x.size());
        if (a_hands) SkinCloudAdd(*a_hands, out);
        out.nHands = static_cast<int>(out.x.size()) - out.nBody;
        if (a_feet) SkinCloudAdd(*a_feet, out);
        out.nFeet = static_cast<int>(out.x.size()) - out.nBody - out.nHands;
        for (int i = 0; a_head && i < a_nHead; ++i) {
            const float* p = a_head + 3ull * static_cast<std::size_t>(i);
            if (!std::isfinite(p[0]) || !std::isfinite(p[1]) || !std::isfinite(p[2])) continue;
            out.x.push_back(p[0]);
            out.y.push_back(p[1]);
            out.z.push_back(p[2]);
            out.code.push_back(0);
        }
        out.nHead = static_cast<int>(out.x.size()) - out.nBody - out.nHands - out.nFeet;
        std::uint32_t sig = 2166136261u;
        const auto    fnv = [&sig](std::uint32_t u, int nb) {
            for (int k = 0; k < nb; ++k) { sig ^= (u >> (8 * k)) & 0xFFu; sig *= 16777619u; }
        };
        for (std::size_t i = 0; i < out.x.size(); ++i) {
            std::uint32_t u;
            std::memcpy(&u, &out.x[i], 4); fnv(u, 4);
            std::memcpy(&u, &out.y[i], 4); fnv(u, 4);
            std::memcpy(&u, &out.z[i], 4); fnv(u, 4);
            fnv(out.code[i], 1);
        }
        out.sig = sig;
    }
    inline bool SkinCloudSame(const SkinCloud& a, const SkinCloud& b)
    {
        return a.sig == b.sig && a.nBody == b.nBody && a.nHands == b.nHands && a.nFeet == b.nFeet && a.nHead == b.nHead && a.x == b.x && a.y == b.y && a.z == b.z &&
               a.code == b.code;
    }

    inline bool PickPartShape(const std::uint8_t* a_d, std::size_t a_n, const NifInfo& a_info, PickedBody& out)
    {
        out = PickedBody{};
        int         bestN = 199;
        std::string notes;
        for (std::size_t s = 0; s < a_info.shapes.size(); ++s) {
            const NifShape&   sh = a_info.shapes[s];
            const std::string lo = Lower(sh.name);
            if (lo.find("overlay") != std::string::npos || lo.find("ovl") != std::string::npos) continue;
            if (sh.shaderRef < 0) { notes += " '" + sh.name + "' never drawn;"; continue; }
            NifSkin     sk;
            VertexSet   vs;
            DecodeNote  nt;
            std::string w;
            if (!ReadNifSkin(a_d, a_n, a_info, sh, sk, w)) continue;
            if (sk.n <= bestN) continue;
            if (!DecodeSkin(sk, vs, nt, w)) { notes += " '" + sh.name + "' " + w + ";"; continue; }
            bestN     = vs.n;
            out.shape = static_cast<int>(s);
            out.skin  = std::move(sk);
            out.vs    = std::move(vs);
            out.note  = nt;
        }
        out.why = notes;
        return out.shape >= 0;
    }

    inline constexpr RingFrame kSkinRt[2][12][2] = {
        {
            { { { 28.501810f, 1.466700f, 70.503310f }, { -0.1883905f, 0.9094908f, 0.3705879f, 0.9016899f, 0.0106459f, 0.4322523f, 0.3891844f, 0.4155877f, -0.8220842f } }, { { -28.449030f, 1.515870f, 70.483600f }, { -0.1870118f, -0.9081684f, -0.3745088f, -0.9029597f, 0.0087668f, 0.4296356f, -0.3868985f, 0.4185133f, -0.8216791f } } },
            { { { 21.692240f, -5.124560f, 83.452490f }, { -0.8993353f, -0.1054182f, 0.4243619f, 0.0874396f, 0.9075430f, 0.4107556f, -0.4284277f, 0.4065131f, -0.8069677f } }, { { -21.715440f, -5.098060f, 83.460910f }, { -0.8999422f, 0.1183966f, -0.4196263f, -0.0727030f, 0.9082025f, 0.4121680f, 0.4299049f, 0.4014354f, -0.8087221f } } },
            { { { 12.969010f, -5.228910f, 101.742590f }, { -0.8993352f, 0.0767169f, 0.4304775f, 0.0874404f, 0.9961563f, 0.0051482f, -0.4284280f, 0.0422711f, -0.9025867f } }, { { -12.972650f, -5.223110f, 101.741540f }, { -0.8999427f, -0.0629339f, -0.4314423f, -0.0727033f, 0.9973345f, 0.0061715f, 0.4299039f, 0.0369214f, -0.9021195f } } },
            { { { -0.000300f, -1.275020f, 116.962790f }, { 0.9999431f, 0.0106044f, -0.0011702f, -0.0106033f, 0.9999434f, 0.0009515f, 0.0011802f, -0.0009391f, 0.9999989f } }, { { -0.000300f, -1.275020f, 116.962790f }, { 0.9999431f, 0.0106044f, -0.0011702f, -0.0106033f, 0.9999434f, 0.0009515f, 0.0011802f, -0.0009391f, 0.9999989f } } },
            { { { 0.000010f, -5.239870f, 67.922380f }, { 1.0000000f, 0.0000012f, -0.0000001f, -0.0000012f, 0.9990496f, 0.0435874f, 0.0000001f, -0.0435874f, 0.9990496f } }, { { 0.000010f, -5.239870f, 67.922380f }, { 1.0000000f, 0.0000012f, -0.0000001f, -0.0000012f, 0.9990496f, 0.0435874f, 0.0000001f, -0.0435874f, 0.9990496f } } },
            { { { 0.000010f, -4.858530f, 76.662800f }, { 1.0000000f, 0.0000013f, -0.0000002f, -0.0000013f, 0.9942499f, -0.1070841f, 0.0000001f, 0.1070841f, 0.9942499f } }, { { 0.000010f, -4.858530f, 76.662800f }, { 1.0000000f, 0.0000013f, -0.0000002f, -0.0000013f, 0.9942499f, -0.1070841f, 0.0000001f, 0.1070841f, 0.9942499f } } },
            { { { 0.000000f, -5.931820f, 86.468330f }, { 1.0000000f, 0.0000027f, -0.0000004f, -0.0000026f, 0.9910335f, 0.1336138f, 0.0000008f, -0.1336138f, 0.9910335f } }, { { 0.000000f, -5.931820f, 86.468330f }, { 1.0000000f, 0.0000027f, -0.0000004f, -0.0000026f, 0.9910335f, 0.1336138f, 0.0000008f, -0.1336138f, 0.9910335f } } },
            { { { -0.000020f, -2.960320f, 108.306610f }, { 0.9999439f, 0.0105932f, -0.0000320f, -0.0103919f, 0.9815144f, 0.1911062f, 0.0020559f, -0.1910951f, 0.9815694f } }, { { -0.000020f, -2.960320f, 108.306610f }, { 0.9999439f, 0.0105932f, -0.0000320f, -0.0103919f, 0.9815144f, 0.1911062f, 0.0020559f, -0.1910951f, 0.9815694f } } },
            { { { 6.615070f, 0.000390f, 64.130760f }, { -0.9934303f, 0.0439796f, 0.1056508f, 0.0371066f, 0.9971187f, -0.0661623f, -0.1082562f, -0.0618073f, -0.9921998f } }, { { -6.615080f, 0.000390f, 64.130760f }, { -0.9934302f, -0.0439809f, -0.1056510f, -0.0371076f, 0.9971184f, -0.0661652f, 0.1082566f, -0.0618101f, -0.9921996f } } },
            { { { 9.923760f, -2.071610f, 33.058040f }, { -0.9940268f, 0.0366659f, 0.1027926f, 0.0218676f, 0.9896889f, -0.1415547f, -0.1069229f, -0.1384614f, -0.9845791f } }, { { -9.923750f, -2.071690f, 33.058060f }, { -0.9940334f, -0.0366297f, -0.1027423f, -0.0218282f, 0.9896759f, -0.1416516f, 0.1068702f, -0.1385637f, -0.9845704f } } },
            { { { 12.743390f, -6.229140f, 6.075990f }, { -0.9631084f, 0.0185045f, 0.2684771f, 0.2691081f, 0.0728359f, 0.9603519f, -0.0017839f, 0.9971723f, -0.0751285f } }, { { -12.741770f, -6.234120f, 6.076800f }, { -0.9630353f, -0.0183333f, -0.2687509f, -0.2693683f, 0.0728300f, 0.9602794f, 0.0019681f, 0.9971758f, -0.0750762f } } },
            { { { 0.000000f, -0.000010f, 64.130790f }, { 1.0000000f, -0.0000001f, 0.0000000f, 0.0000001f, 1.0000000f, -0.0000002f, 0.0000000f, 0.0000002f, 1.0000000f } }, { { 0.000000f, -0.000010f, 64.130790f }, { 1.0000000f, -0.0000001f, 0.0000000f, 0.0000001f, 1.0000000f, -0.0000002f, 0.0000000f, 0.0000002f, 1.0000000f } } },
        },
        {
            { { { 28.501800f, 1.466710f, 70.503300f }, { -0.1883905f, 0.9094911f, 0.3705876f, 0.9016898f, 0.0106459f, 0.4322524f, 0.3891845f, 0.4155873f, -0.8220844f } }, { { -28.449020f, 1.515860f, 70.483620f }, { -0.1870117f, -0.9081683f, -0.3745090f, -0.9029599f, 0.0087667f, 0.4296354f, -0.3868982f, 0.4185136f, -0.8216788f } } },
            { { { 21.692240f, -5.124560f, 83.452490f }, { -0.8993356f, -0.1054181f, 0.4243616f, 0.0874395f, 0.9075429f, 0.4107556f, -0.4284272f, 0.4065132f, -0.8069679f } }, { { -21.715450f, -5.098060f, 83.460930f }, { -0.8999420f, 0.1183967f, -0.4196265f, -0.0727028f, 0.9082026f, 0.4121677f, 0.4299053f, 0.4014351f, -0.8087220f } } },
            { { { 12.969010f, -5.228900f, 101.742580f }, { -0.8993354f, 0.0767168f, 0.4304773f, 0.0874403f, 0.9961564f, 0.0051482f, -0.4284276f, 0.0422711f, -0.9025869f } }, { { -12.972650f, -5.223110f, 101.741550f }, { -0.8999425f, -0.0629338f, -0.4314426f, -0.0727032f, 0.9973345f, 0.0061713f, 0.4299042f, 0.0369211f, -0.9021193f } } },
            { { { -0.000300f, -1.275010f, 116.962790f }, { 0.9999431f, 0.0106044f, -0.0011702f, -0.0106033f, 0.9999434f, 0.0009516f, 0.0011802f, -0.0009392f, 0.9999989f } }, { { -0.000300f, -1.275010f, 116.962790f }, { 0.9999431f, 0.0106044f, -0.0011702f, -0.0106033f, 0.9999434f, 0.0009516f, 0.0011802f, -0.0009392f, 0.9999989f } } },
            { { { 0.000010f, -5.239870f, 67.922380f }, { 1.0000000f, 0.0000012f, -0.0000001f, -0.0000012f, 0.9990496f, 0.0435874f, 0.0000001f, -0.0435874f, 0.9990496f } }, { { 0.000010f, -5.239870f, 67.922380f }, { 1.0000000f, 0.0000012f, -0.0000001f, -0.0000012f, 0.9990496f, 0.0435874f, 0.0000001f, -0.0435874f, 0.9990496f } } },
            { { { 0.000010f, -4.858530f, 76.662800f }, { 1.0000000f, 0.0000013f, -0.0000002f, -0.0000013f, 0.9942499f, -0.1070841f, 0.0000001f, 0.1070841f, 0.9942499f } }, { { 0.000010f, -4.858530f, 76.662800f }, { 1.0000000f, 0.0000013f, -0.0000002f, -0.0000013f, 0.9942499f, -0.1070841f, 0.0000001f, 0.1070841f, 0.9942499f } } },
            { { { 0.000000f, -5.931820f, 86.468330f }, { 1.0000000f, 0.0000027f, -0.0000004f, -0.0000026f, 0.9910335f, 0.1336139f, 0.0000008f, -0.1336139f, 0.9910335f } }, { { 0.000000f, -5.931820f, 86.468330f }, { 1.0000000f, 0.0000027f, -0.0000004f, -0.0000026f, 0.9910335f, 0.1336139f, 0.0000008f, -0.1336139f, 0.9910335f } } },
            { { { -0.000020f, -2.960320f, 108.306610f }, { 0.9999439f, 0.0105932f, -0.0000320f, -0.0103919f, 0.9815143f, 0.1911063f, 0.0020559f, -0.1910952f, 0.9815694f } }, { { -0.000020f, -2.960320f, 108.306610f }, { 0.9999439f, 0.0105932f, -0.0000320f, -0.0103919f, 0.9815143f, 0.1911063f, 0.0020559f, -0.1910952f, 0.9815694f } } },
            { { { 6.615030f, 0.000350f, 64.130760f }, { -0.9934313f, 0.0439806f, 0.1056419f, 0.0371072f, 0.9971181f, -0.0661710f, -0.1082477f, -0.0618163f, -0.9922002f } }, { { -6.615080f, 0.000400f, 64.130760f }, { -0.9934302f, -0.0439810f, -0.1056512f, -0.0371077f, 0.9971185f, -0.0661650f, 0.1082568f, -0.0618098f, -0.9921996f } } },
            { { { 9.923430f, -2.071960f, 33.058070f }, { -0.9940298f, 0.0366733f, 0.1027616f, 0.0218717f, 0.9896786f, -0.1416262f, -0.1068948f, -0.1385331f, -0.9845721f } }, { { -9.923760f, -2.071680f, 33.058050f }, { -0.9940333f, -0.0366302f, -0.1027424f, -0.0218283f, 0.9896754f, -0.1416548f, 0.1068705f, -0.1385668f, -0.9845699f } } },
            { { { 12.742210f, -6.231430f, 6.076210f }, { -0.9631086f, 0.0185043f, 0.2684766f, 0.2691076f, 0.0728363f, 0.9603520f, -0.0017841f, 0.9971723f, -0.0751289f } }, { { -12.741790f, -6.234190f, 6.076810f }, { -0.9630354f, -0.0183333f, -0.2687506f, -0.2693680f, 0.0728301f, 0.9602794f, 0.0019680f, 0.9971759f, -0.0750763f } } },
            { { { 0.000000f, -0.000010f, 64.130790f }, { 1.0000000f, -0.0000001f, 0.0000000f, 0.0000001f, 1.0000000f, -0.0000002f, 0.0000000f, 0.0000002f, 1.0000000f } }, { { 0.000000f, -0.000010f, 64.130790f }, { 1.0000000f, -0.0000001f, 0.0000000f, 0.0000001f, 1.0000000f, -0.0000002f, 0.0000000f, 0.0000002f, 1.0000000f } } },
        },
    };

    constexpr double kSkinSlab = 0.5, kSkinStep = 0.5, kSkinWinTrunk = 0.75, kSkinWinLimb = 1.5;
    struct SkinOutline {
        std::vector<double> px, py, pz, nx, ny;
        std::vector<double> ex, ey, eoff;
        std::vector<int>    eFirst, eCount;
        double              z0{ 0.0 };
        int                 nSlab{ 0 }, nSlabOk{ 0 };
    };
    inline void BuildSkinOutline(const std::vector<double>& Q, double a_z0, double a_z1, double a_win, bool a_ring, SkinOutline& o)
    {
        o    = SkinOutline{};
        o.z0 = a_z0;
        const double ns = std::floor((a_z1 - a_z0) / kSkinSlab);
        if (!(ns >= 0.0 && ns < 4096.0)) return;
        o.nSlab = static_cast<int>(ns) + 1;
        o.eFirst.assign(static_cast<std::size_t>(o.nSlab), 0);
        o.eCount.assign(static_cast<std::size_t>(o.nSlab), 0);
        struct P2 { double x, y; };
        std::vector<std::vector<P2>> slab(static_cast<std::size_t>(o.nSlab));
        const int reach = static_cast<int>(std::ceil(a_win / kSkinSlab)) + 1;
        for (std::size_t i = 0; i + 2 < Q.size(); i += 3) {
            const double z = Q[i + 2];
            if (!std::isfinite(Q[i]) || !std::isfinite(Q[i + 1]) || !std::isfinite(z)) continue;
            const double kd = std::floor((z - a_z0) / kSkinSlab + 0.5);
            if (!(kd > -1.0e6 && kd < 1.0e6)) continue;
            const int kc = static_cast<int>(kd);
            for (int k = kc - reach; k <= kc + reach; ++k) {
                if (k < 0 || k >= o.nSlab) continue;
                if (std::fabs(z - (a_z0 + kSkinSlab * k)) <= a_win) slab[static_cast<std::size_t>(k)].push_back({ Q[i], Q[i + 1] });
            }
        }
        constexpr double kPi   = 3.14159265358979323846;
        const auto       cross = [](const P2& a, const P2& b, const P2& c) { return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x); };
        std::vector<P2>  lo, up, H;
        for (int k = 0; k < o.nSlab; ++k) {
            auto& P                                = slab[static_cast<std::size_t>(k)];
            o.eFirst[static_cast<std::size_t>(k)] = static_cast<int>(o.ex.size());
            if (P.size() < 8) continue;
            if (a_ring) {
                unsigned seen = 0;
                for (const P2& p : P) {
                    int a = static_cast<int>(std::floor((std::atan2(p.y, p.x) + kPi) / (kPi / 4.0))) % 8;
                    if (a < 0) a += 8;
                    seen |= 1u << a;
                }
                if (seen != 0xFFu) continue;
            }
            std::sort(P.begin(), P.end(), [](const P2& p, const P2& q) { return p.x < q.x || (p.x == q.x && p.y < q.y); });
            P.erase(std::unique(P.begin(), P.end(), [](const P2& p, const P2& q) { return p.x == q.x && p.y == q.y; }), P.end());
            if (P.size() < 3) continue;
            lo.clear();
            up.clear();
            for (const P2& p : P) {
                while (lo.size() >= 2 && cross(lo[lo.size() - 2], lo.back(), p) <= 0.0) lo.pop_back();
                lo.push_back(p);
            }
            for (std::size_t i = P.size(); i-- > 0;) {
                while (up.size() >= 2 && cross(up[up.size() - 2], up.back(), P[i]) <= 0.0) up.pop_back();
                up.push_back(P[i]);
            }
            H.assign(lo.begin(), lo.end() - 1);
            H.insert(H.end(), up.begin(), up.end() - 1);
            if (H.size() < 3) continue;
            const double zc = a_z0 + kSkinSlab * k;
            for (std::size_t i = 0; i < H.size(); ++i) {
                const P2&    a  = H[i];
                const P2&    b  = H[(i + 1) % H.size()];
                const double Ex = b.x - a.x, Ey = b.y - a.y, L = std::hypot(Ex, Ey);
                if (L <= 1e-9) continue;
                const double Nx = Ey / L, Ny = -Ex / L;
                o.ex.push_back(Nx);
                o.ey.push_back(Ny);
                o.eoff.push_back(Nx * a.x + Ny * a.y);
                const int n = (std::max)(1, static_cast<int>(std::ceil(L / kSkinStep)));
                for (int j = 0; j < n; ++j) {
                    const double t = static_cast<double>(j) / static_cast<double>(n);
                    o.px.push_back(a.x + t * Ex);
                    o.py.push_back(a.y + t * Ey);
                    o.pz.push_back(zc);
                    o.nx.push_back(Nx);
                    o.ny.push_back(Ny);
                }
            }
            o.eCount[static_cast<std::size_t>(k)] = static_cast<int>(o.ex.size()) - o.eFirst[static_cast<std::size_t>(k)];
            if (o.eCount[static_cast<std::size_t>(k)] > 0) ++o.nSlabOk;
        }
    }

    inline float SkinOutlineOut(const SkinOutline& a_o, const double A[3], const double B[3], double R)
    {
        static const std::vector<double> kDir = [] {
            std::vector<double> d(3 * kButtOutNd);
            for (int i = 0; i < kButtOutNd; ++i) {
                const double phi = std::acos(1.0 - 2.0 * (i + 0.5) / kButtOutNd), th = 3.14159265358979323846 * (1.0 + std::sqrt(5.0)) * (i + 0.5);
                d[3 * i] = std::cos(th) * std::sin(phi); d[3 * i + 1] = std::sin(th) * std::sin(phi); d[3 * i + 2] = std::cos(phi);
            }
            return d;
        }();
        double best = -1e30;
        bool   any  = false;
        for (int it = 0; it < kButtOutNt; ++it) {
            const double t = static_cast<double>(it) / (kButtOutNt - 1);
            for (int i = 0; i < kButtOutNd; ++i) {
                const double P[3] = { A[0] + t * (B[0] - A[0]) + R * kDir[3 * i], A[1] + t * (B[1] - A[1]) + R * kDir[3 * i + 1], A[2] + t * (B[2] - A[2]) + R * kDir[3 * i + 2] };
                if (ButtSegDist(P, A, B) < R - 1e-4) continue;
                const double kd = std::nearbyint((P[2] - a_o.z0) / kSkinSlab);
                if (!(kd >= 0.0 && kd < static_cast<double>(a_o.nSlab))) continue;
                const int k = static_cast<int>(kd);
                if (a_o.eCount[static_cast<std::size_t>(k)] <= 0) continue;
                double m = -1e30;
                for (int e = a_o.eFirst[static_cast<std::size_t>(k)], e1 = e + a_o.eCount[static_cast<std::size_t>(k)]; e < e1; ++e)
                    m = (std::max)(m, a_o.ex[static_cast<std::size_t>(e)] * P[0] + a_o.ey[static_cast<std::size_t>(e)] * P[1] - a_o.eoff[static_cast<std::size_t>(e)]);
                best = (std::max)(best, m);
                any  = true;
            }
        }
        return any ? static_cast<float>(best) : std::nanf("");
    }

    inline double SkinPct(const std::vector<double>& a_sorted, double a_q)
    {
        if (a_sorted.empty()) return std::nan("");
        const double      x  = a_q / 100.0 * static_cast<double>(a_sorted.size() - 1);
        const std::size_t lo = static_cast<std::size_t>(std::floor(x));
        const std::size_t hi = lo + 1 < a_sorted.size() ? lo + 1 : lo;
        return a_sorted[lo] + (x - static_cast<double>(lo)) * (a_sorted[hi] - a_sorted[lo]);
    }

    constexpr int kSkinNone = 0, kSkinTrunkNear = 1, kSkinTrunkFront = 2, kSkinTrunkSide = 3, kSkinArm = 4, kSkinLeg = 5, kSkinHand = 6, kSkinFoot = 7, kSkinHead = 8,
                  kSkinNeck = 9, kSkinKinds = 10;
    constexpr bool SkinKindIsRing(int a_kind) { return a_kind >= kSkinArm && a_kind <= kSkinFoot; }
    inline const char* SkinKindName(int a_kind)
    {
        static constexpr const char* kN[kSkinKinds] = { "none", "trunk near", "trunk front", "trunk side", "arm ring", "leg ring", "hand ring", "foot ring", "head", "neck" };
        return a_kind >= 0 && a_kind < kSkinKinds ? kN[a_kind] : "?";
    }

    constexpr int kSkinStations = 10;
    struct SkinFitIn {
        float a[3]{}, b[3]{}, r{ 0.f };
        float outU{ 0.f };
        int   side{ 1 };
        int   kind{ kSkinNone };
        int   style{ 0 };
        bool  ownSide{ false };
        bool  measureLine{ false };
        bool  portAxialMove{ false };

        float floorR{ 0.f };
    };
    struct SkinFitOut {
        bool        ok{ false };
        const char* why{ "not run" };
        float       a[3]{}, b[3]{}, r{ 0.f };
        float       rStyle0{ 0.f };
        float       s{ 1.f };
        float       move{ 0.f }, turn[2]{};
        float       padMax0{ 0.f }, padMax1{ 0.f }, pad90_0{ 0.f }, pad90_1{ 0.f };
        float       gap50{ 0.f }, gap90{ 0.f }, gapMin{ 0.f };
        float       line0{ 0.f }, line1{ 0.f };
        float       contact0{ 0.f }, contact1{ 0.f };
        int         footN{ 0 }, consN{ 0 }, evals{ 0 }, slabs{ 0 }, samples{ 0 }, pts{ 0 }, stations{ 0 };

        float       rSkin{ 0.f };
        int         floorHit{ 0 };
    };
    inline bool SkinFit(const SkinCloud& c, const SkinFitIn& in, SkinFitOut& o)
    {
        o = SkinFitOut{};
        double A0[3] = { in.a[0], in.a[1], in.a[2] }, B0[3] = { in.b[0], in.b[1], in.b[2] };
        const double r0 = in.r;
        for (double v : { A0[0], A0[1], A0[2], B0[0], B0[1], B0[2], r0 })
            if (!std::isfinite(v)) { o.why = "a non-finite data collider"; return false; }
        const double outU = std::isfinite(in.outU) ? static_cast<double>(in.outU) : 0.0;
        const bool   ring = SkinKindIsRing(in.kind);
        if (in.kind <= kSkinNone || in.kind >= kSkinKinds) { o.why = "no fit for this collider"; return false; }
        if ((in.kind == kSkinHand) && c.nHands <= 0) { o.why = "her hands mesh was not read"; return false; }
        if ((in.kind == kSkinFoot) && c.nFeet <= 0) { o.why = "her feet mesh was not read"; return false; }
        if ((in.kind == kSkinHead || in.kind == kSkinNeck) && c.nHead <= 0) { o.why = "her FaceGen head was not read"; return false; }

        const int    h0i = c.nBody + c.nHands + c.nFeet;
        double       Rf[9] = { 1, 0, 0, 0, 1, 0, 0, 0, 1 }, of[3] = { 0, 0, 0 };
        if (ring) {
            double zv[3] = { B0[0] - A0[0], B0[1] - A0[1], B0[2] - A0[2] };
            const double zl = std::sqrt(zv[0] * zv[0] + zv[1] * zv[1] + zv[2] * zv[2]);
            if (!(zl > 1e-6)) { o.why = "a degenerate data collider"; return false; }
            for (double& v : zv) v /= zl;
            const double ref[3] = { std::fabs(zv[0]) < 0.9 ? 1.0 : 0.0, std::fabs(zv[0]) < 0.9 ? 0.0 : 1.0, 0.0 };
            double xv[3] = { ref[1] * zv[2] - ref[2] * zv[1], ref[2] * zv[0] - ref[0] * zv[2], ref[0] * zv[1] - ref[1] * zv[0] };
            const double xl = std::sqrt(xv[0] * xv[0] + xv[1] * xv[1] + xv[2] * xv[2]);
            for (double& v : xv) v /= xl;
            const double yv[3] = { zv[1] * xv[2] - zv[2] * xv[1], zv[2] * xv[0] - zv[0] * xv[2], zv[0] * xv[1] - zv[1] * xv[0] };
            for (int k = 0; k < 3; ++k) { Rf[k] = xv[k]; Rf[3 + k] = yv[k]; Rf[6 + k] = zv[k]; of[k] = 0.5 * (A0[k] + B0[k]); }
        }
        const auto toF = [&](const double p[3], double q[3]) {
            const double d[3] = { p[0] - of[0], p[1] - of[1], p[2] - of[2] };
            for (int k = 0; k < 3; ++k) q[k] = Rf[3 * k] * d[0] + Rf[3 * k + 1] * d[1] + Rf[3 * k + 2] * d[2];
        };
        const auto fromF = [&](const double q[3], float p[3]) {
            for (int k = 0; k < 3; ++k) p[k] = static_cast<float>(of[k] + Rf[k] * q[0] + Rf[3 + k] * q[1] + Rf[6 + k] * q[2]);
        };
        std::vector<double> Q, SK;
        const std::uint8_t  limbBit = in.kind == kSkinArm || in.kind == kSkinHand ? (in.side < 0 ? kScArmL : kScArmR)
                                    : (in.kind == kSkinLeg || in.kind == kSkinFoot) ? (in.side < 0 ? kScLegL : kScLegR) : 0;
        const auto add = [&](int i) {
            double p[3] = { c.x[static_cast<std::size_t>(i)], c.y[static_cast<std::size_t>(i)], c.z[static_cast<std::size_t>(i)] }, q[3];
            if (ring) { toF(p, q); } else { q[0] = p[0]; q[1] = p[1]; q[2] = p[2]; }
            Q.insert(Q.end(), { q[0], q[1], q[2] });
            if (!ring && in.ownSide) { const double sg = p[0] > 0.0 ? 1.0 : (p[0] < 0.0 ? -1.0 : 0.0); if (sg != static_cast<double>(in.side)) return; }
            SK.insert(SK.end(), { q[0], q[1], q[2] });
        };
        if (ring) {
            const int iEnd = (in.kind == kSkinArm || in.kind == kSkinHand) ? c.nBody + c.nHands : c.nBody;
            for (int i = 0; i < iEnd; ++i) if (c.code[static_cast<std::size_t>(i)] & limbBit) add(i);
            if (in.kind == kSkinLeg || in.kind == kSkinFoot)
                for (int i = c.nBody + c.nHands; i < h0i; ++i) if (c.code[static_cast<std::size_t>(i)] & limbBit) add(i);
        } else if (in.kind == kSkinHead) {
            for (int i = h0i; i < h0i + c.nHead; ++i) add(i);
        } else {
            for (int i = 0; i < c.nBody; ++i) {
                const std::uint8_t k = c.code[static_cast<std::size_t>(i)];
                if (static_cast<double>(c.z[static_cast<std::size_t>(i)]) > kSkinClavZ ? (k & kScArmNoClav) : (k & kScRingArm)) continue;
                add(i);
            }
            if (in.kind == kSkinNeck)
                for (int i = h0i; i < h0i + c.nHead; ++i) add(i);
        }
        o.pts = static_cast<int>(Q.size() / 3);
        if (ring) { double a2[3], b2[3]; toF(A0, a2); toF(B0, b2); std::memcpy(A0, a2, sizeof A0); std::memcpy(B0, b2, sizeof B0); }
        const double M0[3] = { 0.5 * (A0[0] + B0[0]), 0.5 * (A0[1] + B0[1]), 0.5 * (A0[2] + B0[2]) };
        const double h0[3] = { 0.5 * (A0[0] - B0[0]), 0.5 * (A0[1] - B0[1]), 0.5 * (A0[2] - B0[2]) };
        const double L     = std::sqrt(h0[0] * h0[0] + h0[1] * h0[1] + h0[2] * h0[2]);
        if (!(r0 > 0.2) || !(L > 1e-4)) { o.why = "a degenerate data collider"; return false; }
        SkinOutline O;

        const bool st2 = in.style == 2 && in.kind != kSkinTrunkFront && in.kind != kSkinTrunkSide;
        if (ring) {
            const double zr = st2 ? std::fabs(A0[2]) : std::fabs(A0[2]) + r0 + 2.0;
            BuildSkinOutline(Q, -zr, zr, kSkinWinLimb, true, O);
        } else {
            const double zlo = (std::min)(A0[2], B0[2]) - r0 - 2.0, zhi = (std::max)(A0[2], B0[2]) + r0 + 2.0;
            BuildSkinOutline(Q, std::floor(zlo), zhi, kSkinWinTrunk, false, O);
        }
        o.slabs   = O.nSlabOk;
        o.samples = static_cast<int>(O.px.size());
        if (O.px.empty()) { o.why = "no outline of her skin there"; return false; }

        const int foot = in.kind == kSkinTrunkFront ? kFootFront : in.kind == kSkinTrunkSide ? kFootSide : -1;
        const int side = in.side >= 0 ? 1 : -1;
        std::vector<double> M, C, All;
        {
            const double ab[3] = { B0[0] - A0[0], B0[1] - A0[1], B0[2] - A0[2] };
            const double l2    = ab[0] * ab[0] + ab[1] * ab[1] + ab[2] * ab[2];
            for (std::size_t i = 0; i < O.px.size(); ++i) {
                const double p[3] = { O.px[i], O.py[i], O.pz[i] };
                double       u    = ((p[0] - A0[0]) * ab[0] + (p[1] - A0[1]) * ab[1] + (p[2] - A0[2]) * ab[2]) / l2;
                u                 = u < 0.0 ? 0.0 : (u > 1.0 ? 1.0 : u);
                const double d[3] = { p[0] - A0[0] - u * ab[0], p[1] - A0[1] - u * ab[1], p[2] - A0[2] - u * ab[2] };
                const double dist = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
                const double rh   = (std::max)(std::hypot(d[0], d[1]), 1e-6);
                bool         ok   = std::fabs(dist - r0) <= 3.0 && (O.nx[i] * d[0] + O.ny[i] * d[1]) / rh > 0.3;
                if (foot == kFootSide) ok = ok && p[0] * side > 0.0 && O.ny[i] >= -0.3 && O.nx[i] * side >= std::fabs(O.ny[i]);
                else if (foot == kFootFront) ok = ok && O.ny[i] >= 0.3;
                if (ok) M.insert(M.end(), { p[0], p[1], p[2] });
                const double q[3] = { p[0] + outU * O.nx[i], p[1] + outU * O.ny[i], p[2] };
                All.insert(All.end(), { q[0], q[1], q[2] });
                if (ButtSegDist(p, A0, B0) <= r0 + 4.0) C.insert(C.end(), { q[0], q[1], q[2] });
            }
        }
        o.footN = static_cast<int>(M.size() / 3);
        o.consN = static_cast<int>(C.size() / 3);
        if (o.footN < 12) { o.why = "too few footprint points on her outline"; return false; }
        if (C.empty()) { o.why = "no outline near it"; return false; }
        constexpr double kDeg = 3.14159265358979323846 / 180.0;
        const auto axis = [&](const double x[5], double h[3]) {
            const double cp = std::cos(x[3] * kDeg), sp = std::sin(x[3] * kDeg);
            const double hx = h0[0], hy = h0[1] * cp - h0[2] * sp, hz = h0[1] * sp + h0[2] * cp;
            const double c2 = std::cos(x[4] * kDeg), s2 = std::sin(x[4] * kDeg);
            if (ring) { h[0] = hx * c2 + hz * s2; h[1] = hy; h[2] = -hx * s2 + hz * c2; }
            else { h[0] = hx * c2 - hy * s2; h[1] = hx * s2 + hy * c2; h[2] = hz; }
        };
        const double kLr = L + r0, kInvL = 1.0 / L, kR2 = r0 * r0;

        const auto gmin = [&](const std::vector<double>& Qs, const double m[3], const double h[3], std::size_t& arg) {
            const double* p = Qs.data();
            const std::size_t n = Qs.size() / 3;
            double s = 1e300, bA = 1e300, bQ = 1e300, bR = 1e300;
            std::size_t at = arg < n ? arg : 0;
            for (std::size_t j = 0; j <= n; ++j) {
                const std::size_t i = j == 0 ? at : j - 1;
                if (i >= n) break;
                const double q[3] = { p[3 * i] - m[0], p[3 * i + 1] - m[1], p[3 * i + 2] - m[2] };
                const double a    = (q[0] * h[0] + q[1] * h[1] + q[2] * h[2]) * kInvL;
                const double q2   = q[0] * q[0] + q[1] * q[1] + q[2] * q[2];
                if (q2 >= bQ || std::fabs(a) >= bA || q2 - a * a >= bR) continue;
                const double g = ButtGauge(q, h, L, r0);
                if (g < s) {
                    s  = g;
                    at = i;
                    const double sb = s * (1.0 + 1e-9);
                    bA = sb * kLr;
                    bQ = bA * bA;
                    bR = sb * sb * kR2;
                }
            }
            arg = at;
            return s;
        };

        const auto dmin = [&](const std::vector<double>& Qs, const double m[3], const double A[3], const double B[3], std::size_t& arg) {
            const double* p = Qs.data();
            const std::size_t n = Qs.size() / 3;
            double best = 1e300, bq = 1e300;
            std::size_t at = arg < n ? arg : 0;
            for (std::size_t j = 0; j <= n; ++j) {
                const std::size_t i = j == 0 ? at : j - 1;
                if (i >= n) break;
                const double q[3] = { p[3 * i] - m[0], p[3 * i + 1] - m[1], p[3 * i + 2] - m[2] };
                if (q[0] * q[0] + q[1] * q[1] + q[2] * q[2] >= bq) continue;
                const double d = ButtSegDist(&p[3 * i], A, B);
                if (d < best) {
                    best = d;
                    at   = i;
                    bq   = (best + L) * (best + L) * (1.0 + 1e-9);
                }
            }
            arg = at;
            return best;
        };
        std::size_t argC = 0, argAll = 0;
        const auto place = [&](const double x[5], double A[3], double B[3], double& rr) {
            double h[3];
            axis(x, h);
            const double m[3] = { M0[0] + x[0], M0[1] + x[1], M0[2] + x[2] };
            if (ring) {
                for (int k = 0; k < 3; ++k) { A[k] = m[k] + h[k]; B[k] = m[k] - h[k]; }
                rr = (std::min)(dmin(C, m, A, B, argC), r0);
            } else {
                const double s = (std::min)(gmin(C, m, h, argC), 1.0);
                for (int k = 0; k < 3; ++k) { A[k] = m[k] + s * h[k]; B[k] = m[k] - s * h[k]; }
                rr = s * r0;
            }
        };
        const auto cost = [&](const double x[5]) {
            ++o.evals;
            double A[3], B[3], rr;
            place(x, A, B, rr);
            double sum = 0.0;
            for (std::size_t i = 0, n = M.size() / 3; i < n; ++i) {
                const double d = ButtSegDist(&M[3 * i], A, B) - rr;
                sum += d * d;
            }
            return sum / static_cast<double>(M.size() / 3);
        };
        const bool axialFixed = ring && !in.portAxialMove;
        static constexpr double kStart[7][3] = { { 0, 0, 0 }, { 0, 1, 0 }, { 0, -1, 0 }, { 0, 0, 1 }, { 0, 0, -1 }, { 1, 0, 0 }, { -1, 0, 0 } };
        double best[5] = { 0, 0, 0, 0, 0 }, bestC = 1e300;
        for (const auto& st : kStart) {
            if (axialFixed && st[2] != 0.0) continue;
            double x[5]    = { st[0], st[1], st[2], 0.0, 0.0 };
            double cc      = cost(x);
            double step[5] = { 1.0, 1.0, 1.0, 8.0, 8.0 };
            for (int round = 0; round < 5; ++round) {
                for (int d = 0; d < 5; ++d) {
                    if (axialFixed && d == 2) continue;
                    for (int sg = 1; sg >= -1; sg -= 2)
                        for (int k = 0; k < 16; ++k) {
                            double x2[5] = { x[0], x[1], x[2], x[3], x[4] };
                            x2[d] += sg * step[d];
                            const double c2 = cost(x2);
                            if (c2 < cc - 1e-12) { std::memcpy(x, x2, sizeof x); cc = c2; }
                            else break;
                        }
                }
                for (double& s : step) s *= 0.5;
            }
            if (cc < bestC) { std::memcpy(best, x, sizeof best); bestC = cc; }
        }

        double h[3];
        axis(best, h);
        const double m[3] = { M0[0] + best[0], M0[1] + best[1], M0[2] + best[2] };
        double A[3], B[3], r;
        if (ring) {
            for (int k = 0; k < 3; ++k) { A[k] = m[k] + h[k]; B[k] = m[k] - h[k]; }
            r = (std::min)((std::min)(dmin(C, m, A, B, argC), dmin(All, m, A, B, argAll)), r0);
        } else {
            const double s = (std::min)(gmin(All, m, h, argAll), 1.0);
            for (int k = 0; k < 3; ++k) { A[k] = m[k] + s * h[k]; B[k] = m[k] - s * h[k]; }
            r = s * r0;
        }
        o.rStyle0 = static_cast<float>(r);

        if (in.style == 1) {
            double st[kSkinStations];
            for (double& v : st) v = 1e300;
            const double ha[3] = { m[0] + h[0], m[1] + h[1], m[2] + h[2] };
            const double l2    = 4.0 * (h[0] * h[0] + h[1] * h[1] + h[2] * h[2]);
            for (std::size_t i = 0, n = All.size() / 3; i < n; ++i) {
                const double* p = &All[3 * i];
                double        u = -((p[0] - ha[0]) * h[0] + (p[1] - ha[1]) * h[1] + (p[2] - ha[2]) * h[2]) * 2.0 / l2;
                u               = u < 0.0 ? 0.0 : (u > 1.0 ? 1.0 : u);
                const int j     = (std::min)(kSkinStations - 1, static_cast<int>(u * kSkinStations));
                double    v;
                if (ring) v = ButtSegDist(p, A, B);
                else {
                    const double q[3] = { p[0] - m[0], p[1] - m[1], p[2] - m[2] };
                    v = ButtGauge(q, h, L, r0) * r0;
                }
                if (v < st[j]) st[j] = v;
            }
            std::vector<double> sv;
            for (double v : st) if (v < 1e299) sv.push_back(v);
            std::sort(sv.begin(), sv.end());
            o.stations = static_cast<int>(sv.size());
            if (!sv.empty()) {
                const double r1 = (std::min)((std::max)(r, sv[sv.size() / 5]), r0);
                if (ring) r = r1;
                else {
                    const double s1 = r1 / r0;
                    for (int k = 0; k < 3; ++k) { A[k] = m[k] + s1 * h[k]; B[k] = m[k] - s1 * h[k]; }
                    r = r1;
                }
            }
        }

        if (st2) {
            const double fl   = (std::isfinite(in.floorR) && in.floorR > 0.f) ? static_cast<double>(in.floorR) : 0.0;
            const bool   flat = in.kind == kSkinHand || in.kind == kSkinFoot;
            double       rs   = r;
            if (!flat) {
                std::vector<double> sv[kSkinStations];
                const double        ha[3] = { m[0] + h[0], m[1] + h[1], m[2] + h[2] }, hb[3] = { m[0] - h[0], m[1] - h[1], m[2] - h[2] };
                const double        l2    = 4.0 * (h[0] * h[0] + h[1] * h[1] + h[2] * h[2]);
                for (std::size_t i = 0, n = M.size() / 3; i < n; ++i) {
                    const double* p = &M[3 * i];
                    double        u = -((p[0] - ha[0]) * h[0] + (p[1] - ha[1]) * h[1] + (p[2] - ha[2]) * h[2]) * 2.0 / l2;
                    u               = u < 0.0 ? 0.0 : (u > 1.0 ? 1.0 : u);
                    const int j     = (std::min)(kSkinStations - 1, static_cast<int>(u * kSkinStations));
                    double    v;
                    if (ring) v = ButtSegDist(p, ha, hb);
                    else {
                        const double q[3] = { p[0] - m[0], p[1] - m[1], p[2] - m[2] };
                        v = ButtGauge(q, h, L, r0) * r0;
                    }
                    if (std::isfinite(v)) sv[j].push_back(v);
                }
                std::vector<double> med;
                for (auto& sj : sv) {
                    if (sj.empty()) continue;
                    std::sort(sj.begin(), sj.end());
                    med.push_back(SkinPct(sj, 50.0));
                }
                std::sort(med.begin(), med.end());
                o.stations = static_cast<int>(med.size());
                if (!med.empty()) rs = SkinPct(med, 50.0) + outU;
            }
            o.rSkin = flat ? 0.f : static_cast<float>(rs);
            double rf;
            if (flat) {
                rf         = fl > 0.0 ? fl : r;
                o.floorHit = fl > 0.0 ? (fl > r0 ? 3 : 4) : 5;
            } else {
                rf         = (std::max)(rs, fl);
                o.floorHit = !(fl > 0.0) ? 0 : (fl > r0 ? 3 : (fl > rs ? 1 : 2));
            }
            rf = (std::min)(rf, r0);
            if (ring) r = rf;
            else {
                const double s2 = rf / r0;
                for (int k = 0; k < 3; ++k) { A[k] = m[k] + s2 * h[k]; B[k] = m[k] - s2 * h[k]; }
                r = rf;
            }
        }
        o.move    = static_cast<float>(std::sqrt(best[0] * best[0] + best[1] * best[1] + best[2] * best[2]));
        o.turn[0] = static_cast<float>(best[3]);
        o.turn[1] = static_cast<float>(best[4]);
        o.s       = static_cast<float>(r / r0);
        bool fin  = std::isfinite(r) && r >= 0.2;
        for (int k = 0; k < 3; ++k) fin = fin && std::isfinite(A[k]) && std::isfinite(B[k]);
        if (!fin) { o.why = "a non-finite / degenerate fit"; return false; }

        const auto pad = [&](const double a[3], const double b[3], double rr, float& p90, float& mx) {
            std::vector<double> v;
            for (std::size_t i = 0; i + 2 < SK.size(); i += 3) {
                const double d = ButtSegDist(&SK[i], a, b);
                if (d <= rr + 1.5) v.push_back(rr - d);
            }
            std::sort(v.begin(), v.end());
            p90 = v.empty() ? std::nanf("") : static_cast<float>(SkinPct(v, 90.0));
            mx  = v.empty() ? std::nanf("") : static_cast<float>(v.back());
        };
        pad(A0, B0, r0, o.pad90_0, o.padMax0);
        pad(A, B, r, o.pad90_1, o.padMax1);
        std::vector<double> gp;
        std::size_t         on0 = 0, on1 = 0;
        for (std::size_t i = 0, n = M.size() / 3; i < n; ++i) {
            const double g = ButtSegDist(&M[3 * i], A, B) - r, g0 = ButtSegDist(&M[3 * i], A0, B0) - r0;
            gp.push_back(g);
            on0 += std::fabs(g0) <= 0.5 ? 1u : 0u;
            on1 += std::fabs(g) <= 0.5 ? 1u : 0u;
        }
        std::sort(gp.begin(), gp.end());
        o.gap50    = static_cast<float>(SkinPct(gp, 50.0));
        o.gap90    = static_cast<float>(SkinPct(gp, 90.0));
        o.gapMin   = static_cast<float>(gp.front());
        o.contact0 = static_cast<float>(100.0 * static_cast<double>(on0) / static_cast<double>(gp.size()));
        o.contact1 = static_cast<float>(100.0 * static_cast<double>(on1) / static_cast<double>(gp.size()));
        if (in.measureLine) {
            o.line0 = SkinOutlineOut(O, A0, B0, r0);
            o.line1 = SkinOutlineOut(O, A, B, r);
        }
        if (ring) { fromF(A, o.a); fromF(B, o.b); }
        else for (int k = 0; k < 3; ++k) { o.a[k] = static_cast<float>(A[k]); o.b[k] = static_cast<float>(B[k]); }
        o.r   = static_cast<float>(r);
        o.ok  = true;
        o.why = "fitted";
        return true;
    }

    struct SkinFloor {
        float r{ 0.f };
        int   child{ -1 };
        int   hits{ 0 };
        int   counted{ 0 };
    };
    constexpr int kSkinFloorStations = 9, kSkinFloorHits = 3;
    inline SkinFloor SkinFloorOf(const float a_rowA[3], const float a_rowB[3], int a_n, const float (*a_ca)[3], const float (*a_cb)[3], const float* a_cr,
                                 const bool* a_ok, float a_es)
    {
        SkinFloor f;
        if (!(a_es > 0.01f) || !std::isfinite(a_es) || a_n <= 0 || !a_ca || !a_cb || !a_cr || !a_rowA || !a_rowB) return f;
        const double inv = 1.0 / static_cast<double>(a_es);
        for (int c = 0; c < a_n; ++c) {
            if (a_ok && !a_ok[c]) continue;
            const double r = static_cast<double>(a_cr[c]) * inv;
            if (!(r > 0.0) || !std::isfinite(r)) continue;
            const double A[3] = { a_ca[c][0] * inv, a_ca[c][1] * inv, a_ca[c][2] * inv }, B[3] = { a_cb[c][0] * inv, a_cb[c][1] * inv, a_cb[c][2] * inv };
            int          hits = 0;
            for (int k = 0; k < kSkinFloorStations; ++k) {
                const double t    = static_cast<double>(k) / static_cast<double>(kSkinFloorStations - 1);
                const double P[3] = { a_rowA[0] + t * (a_rowB[0] - a_rowA[0]), a_rowA[1] + t * (a_rowB[1] - a_rowA[1]), a_rowA[2] + t * (a_rowB[2] - a_rowA[2]) };
                if (ButtSegDist(P, A, B) <= r) ++hits;
            }
            if (hits < kSkinFloorHits) continue;
            ++f.counted;
            if (r > static_cast<double>(f.r)) {
                f.r     = static_cast<float>(r);
                f.child = c;
                f.hits  = hits;
            }
        }
        return f;
    }

    inline const char* SkinFloorHitText(int a_hit)
    {
        switch (a_hit) {
        case 1:  return "her ragdoll floor RAISED it";
        case 2:  return "at her skin, above her ragdoll floor";
        case 3:  return "her ragdoll there is BIGGER than its data row: the data row wins (never grown)";
        case 4:  return "a flat hand / foot: her ragdoll floor only";
        case 5:  return "a flat hand / foot with no ragdoll floor: its never-out size on its own length";
        default: return "no ragdoll floor (none of her ragdoll capsules there runs along it)";
        }
    }

    inline bool ReadSkinBoneXf(const std::uint8_t* a_d, std::size_t a_n, const NifInfo& a_info, const NifShape& a_shape, const char* a_bone, float a_out13[13],
                               std::string& a_why)
    {
        Reader r{ a_d, a_n };
        if (a_shape.skinRef < 0 || static_cast<std::size_t>(a_shape.skinRef) >= a_info.blocks.size()) { a_why = "no skin instance"; return false; }
        const NifBlock& si = a_info.blocks[static_cast<std::size_t>(a_shape.skinRef)];
        if ((si.type != "NiSkinInstance" && si.type != "BSDismemberSkinInstance") || si.size < 16 || !r.Has(si.off, si.size)) { a_why = "skin block is a " + si.type; return false; }
        const std::int32_t  dataRef = r.I32(si.off);
        const std::uint32_t nbones  = r.U32(si.off + 12);
        if (nbones > 4096 || 16ull + 4ull * nbones > si.size) { a_why = "skin instance bones"; return false; }
        int want = -1;
        for (std::uint32_t k = 0; k < nbones && want < 0; ++k) {
            const std::int32_t ref = r.I32(si.off + 16 + 4ull * k);
            if (ref < 0 || static_cast<std::size_t>(ref) >= a_info.blocks.size()) continue;
            const NifBlock& nb = a_info.blocks[static_cast<std::size_t>(ref)];
            if (nb.size < 4 || !r.Has(nb.off, 4)) continue;
            const std::string* nm = NifStr(a_info, r.I32(nb.off));
            if (nm && *nm == a_bone) want = static_cast<int>(k);
        }
        if (want < 0) { a_why = std::string("its skin has no bone '") + a_bone + "'"; return false; }
        if (dataRef < 0 || static_cast<std::size_t>(dataRef) >= a_info.blocks.size()) { a_why = "no skin data"; return false; }
        const NifBlock& sd = a_info.blocks[static_cast<std::size_t>(dataRef)];
        if (sd.type != "NiSkinData" || !r.Has(sd.off, sd.size)) { a_why = "skin data block is a " + sd.type; return false; }
        const std::size_t end = sd.off + sd.size;
        std::size_t       o   = sd.off + 52;
        if (o + 5 > end) { a_why = "skin data header"; return false; }
        const std::uint32_t nb   = r.U32(o); o += 4;
        const bool          hasW = r.U8(o) != 0; o += 1;
        if (nb != nbones) { a_why = "skin data lists another bone count"; return false; }
        for (std::uint32_t k = 0; k < nb; ++k) {
            if (o + 70 > end) { a_why = "skin data bone"; return false; }
            if (static_cast<int>(k) == want) {
                for (int i = 0; i < 13; ++i) {
                    a_out13[i] = r.F32(o + 4ull * static_cast<std::size_t>(i));
                    if (!std::isfinite(a_out13[i])) { a_why = "its bind is not a number"; return false; }
                }
                return true;
            }
            const std::uint16_t nv = r.U16(o + 68);
            o += 70 + (hasW ? 6ull * nv : 0ull);
        }
        a_why = "skin data bone";
        return false;
    }

    inline bool ReadShapeTriangles(const std::uint8_t* a_d, std::size_t a_n, const NifInfo& a_info, const NifShape& a_shape, std::vector<std::uint32_t>& a_tris,
                                   int& a_nVerts, std::string& a_why)
    {
        a_tris.clear();
        a_nVerts = 0;
        Reader r{ a_d, a_n };
        if (a_shape.skinRef < 0 || static_cast<std::size_t>(a_shape.skinRef) >= a_info.blocks.size()) { a_why = "no skin instance"; return false; }
        const NifBlock& si = a_info.blocks[static_cast<std::size_t>(a_shape.skinRef)];
        if ((si.type != "NiSkinInstance" && si.type != "BSDismemberSkinInstance") || si.size < 16 || !r.Has(si.off, si.size)) { a_why = "skin block is a " + si.type; return false; }
        const std::int32_t partRef = r.I32(si.off + 4);
        if (partRef < 0 || static_cast<std::size_t>(partRef) >= a_info.blocks.size()) { a_why = "no skin partition"; return false; }
        const NifBlock& sp = a_info.blocks[static_cast<std::size_t>(partRef)];
        if (sp.type != "NiSkinPartition" || sp.size < 20 || !r.Has(sp.off, sp.size)) { a_why = "partition block is a " + sp.type; return false; }
        if (a_info.bsver != 100) { a_why = "bsver " + std::to_string(a_info.bsver) + " (the SSE partition layout is bsver 100)"; return false; }
        const std::size_t   end    = sp.off + sp.size;
        const std::uint32_t nparts = r.U32(sp.off);
        const std::uint32_t dsize  = r.U32(sp.off + 4);
        const std::uint32_t vsize  = r.U32(sp.off + 8);
        if (vsize < 12 || vsize > 96 || dsize % vsize != 0 || sp.off + 20ull + dsize > end) { a_why = "partition vertex block"; return false; }
        const std::uint32_t n = dsize / vsize;
        if (n == 0 || n > 65535 || nparts == 0 || nparts >= 256) { a_why = "partition counts"; return false; }
        for (int variant = 0; variant < 2; ++variant) {
            std::size_t                o = sp.off + 20ull + dsize;
            std::vector<std::uint32_t> tris;
            bool                       ok = true;
            for (std::uint32_t k = 0; ok && k < nparts; ++k) {
                if (o + 10 > end) { ok = false; break; }
                const int nv = r.U16(o), ntri = r.U16(o + 2), nbn = r.U16(o + 4), nstrip = r.U16(o + 6), nw = r.U16(o + 8);
                o += 10;
                if (o + 2ull * nbn + 1 > end) { ok = false; break; }
                o += 2ull * nbn;
                const bool hasMap = r.U8(o) != 0; o += 1;
                std::vector<std::uint16_t> vmap;
                if (hasMap) {
                    if (o + 2ull * nv > end) { ok = false; break; }
                    vmap.resize(static_cast<std::size_t>(nv));
                    for (int q = 0; q < nv; ++q) vmap[static_cast<std::size_t>(q)] = r.U16(o + 2ull * q);
                    o += 2ull * nv;
                }
                if (o + 1 > end) { ok = false; break; }
                const bool hasW = r.U8(o) != 0; o += 1;
                if (hasW) { const std::size_t kk = 4ull * nv * nw; if (o + kk > end) { ok = false; break; } o += kk; }
                if (o + 2ull * nstrip > end) { ok = false; break; }
                o += 2ull * nstrip;
                if (o + 1 > end) { ok = false; break; }
                const bool hasFaces = r.U8(o) != 0; o += 1;
                if (!hasFaces || nstrip) { a_why = nstrip ? "a partition holds strips" : "a partition holds no faces"; return false; }
                if (o + 6ull * ntri > end) { ok = false; break; }
                for (int t = 0; t < ntri; ++t)
                    for (int c = 0; c < 3; ++c) {
                        const std::uint32_t loc = r.U16(o + 6ull * t + 2ull * c);
                        const std::uint32_t g   = hasMap ? (loc < vmap.size() ? vmap[loc] : 0xFFFFFFFFu) : loc;
                        if (g >= n) { ok = false; break; }
                        tris.push_back(g);
                    }
                if (!ok) break;
                o += 6ull * ntri;
                if (o + 1 > end) { ok = false; break; }
                const bool hasBi = r.U8(o) != 0; o += 1;
                if (hasBi) { const std::size_t kk = 1ull * nv * nw; if (o + kk > end) { ok = false; break; } o += kk; }
                if (o + 2 > end) { ok = false; break; }
                o += 1;
                const bool globalVB = r.U8(o) != 0; o += 1;
                if (variant == 0 || globalVB) {
                    if (o + 8 + 6ull * ntri > end) { ok = false; break; }
                    o += 8 + 6ull * ntri;
                }
            }
            if (ok && o == end) {
                a_tris    = std::move(tris);
                a_nVerts  = static_cast<int>(n);
                return true;
            }
        }
        a_why = "its partitions do not read to the block's end";
        return false;
    }
}
