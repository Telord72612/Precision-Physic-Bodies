// SkinMesh.cpp - reads the live skin of an NPC
#include "SkinMesh.h"
#include "../Tuning.h"
#include "../FrameLanes.h"
#include "../DecalGuard.h"
#include "../PpbApi.h"
#include "../Restraint.h"
#include "../CapFix.h"
#include "OwnSkin.h"

#include <cstring>

#include <Windows.h>
#include <d3d11.h>
#include <cstdio>

namespace PpbBreast::SkinMesh {

    namespace {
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

        struct Mesh {
            RE::BSTriShape*      geo{ nullptr };
            const std::uint8_t*  data{ nullptr };
            int                  n{ 0 };
            int                  stride{ 16 };
            bool                 half{ false };
            RE::NiSkinInstance*  si{ nullptr };
            RE::NiSkinPartition* sp{ nullptr };
        };

        void Pos(const Mesh& a_m, int i, float out[3]) {
            const std::uint8_t* p = a_m.data + static_cast<std::size_t>(i) * a_m.stride;
            if (a_m.half) {
                std::uint16_t h[3];
                std::memcpy(h, p, sizeof(h));
                out[0] = HalfToFloat(h[0]); out[1] = HalfToFloat(h[1]); out[2] = HalfToFloat(h[2]);
            } else {
                std::memcpy(out, p, 3 * sizeof(float));
            }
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

        bool PlausibleDecode(const std::uint8_t* a_data, int a_n, int a_stride, bool a_half) {
            if (!a_data || a_n < 24 || a_stride < (a_half ? 8 : 12) || a_stride > 96) return false;
            float mnz = 1e9f, mxz = -1e9f;
            Mesh m;
            m.data = a_data; m.n = a_n; m.stride = a_stride; m.half = a_half;
            for (int k = 0; k < 24; ++k) {
                const int i = static_cast<int>(static_cast<std::int64_t>(k) * (a_n - 1) / 23);
                float v[3];
                Pos(m, i, v);
                for (float c : v)
                    if (!std::isfinite(c) || c < -500.f || c > 500.f) return false;
                mnz = (std::min)(mnz, v[2]);
                mxz = (std::max)(mxz, v[2]);
            }
            return (mxz - mnz) > 5.f;
        }

        bool TryRawBuffer(const std::uint8_t* a_data, int a_n, int a_strideA, int a_strideB, bool a_declaredHalf, Mesh& a_m) {
            if (!a_data || a_n < 500) return false;
            const int  strides[2] = { a_strideA, a_strideB };
            const bool halves[2]  = { a_declaredHalf, !a_declaredHalf };
            for (int si = 0; si < 2; ++si) {
                const int st = strides[si];
                if (st <= 0 || (si == 1 && st == strides[0])) continue;
                if (!ExtentReadable(a_data, static_cast<std::size_t>(a_n) * static_cast<std::size_t>(st))) continue;
                for (bool hf : halves)
                    if (PlausibleDecode(a_data, a_n, st, hf)) {
                        a_m.data = a_data; a_m.n = a_n; a_m.stride = st; a_m.half = hf;
                        return true;
                    }
            }
            return false;
        }

        bool Resolve(RE::BSGeometry* a_geom, Mesh& a_m) {
            if (a_geom->GetType().get() != RE::BSGeometry::Type::kTriShape) return false;
            auto* tri = static_cast<RE::BSTriShape*>(a_geom);
            a_m.geo = tri;
            auto& gr = a_geom->GetGeometryRuntimeData();
            auto* si = gr.skinInstance.get();
            if (!si || !si->skinPartition || !si->bones) return false;
            a_m.si = si;
            a_m.sp = si->skinPartition.get();
            const std::uint32_t vc = tri->GetTrishapeRuntimeData().vertexCount;

            auto* sp = a_m.sp;
            if (sp->numPartitions > 0 && sp->vertexCount >= 500) {
                auto& part = sp->partitions[0];
                if (part.buffData && part.buffData->rawVertexData) {
                    const int n = sp->vertexCount < 65535 ? static_cast<int>(sp->vertexCount) : 65535;
                    if (TryRawBuffer(part.buffData->rawVertexData, n, static_cast<int>(part.buffData->vertexDesc.GetSize()),
                                     static_cast<int>(part.vertexDesc.GetSize()), !part.buffData->vertexDesc.HasFlag(RE::BSGraphics::Vertex::VF_FULLPREC), a_m))
                        return true;
                }
            }
            if (auto* rd = gr.rendererData; rd && rd->rawVertexData && vc >= 500) {
                const int n = vc < 65535 ? static_cast<int>(vc) : 65535;
                if (TryRawBuffer(rd->rawVertexData, n, static_cast<int>(rd->vertexDesc.GetSize()), static_cast<int>(gr.vertexDesc.GetSize()),
                                 !rd->vertexDesc.HasFlag(RE::BSGraphics::Vertex::VF_FULLPREC), a_m))
                    return true;
            }
            return false;
        }

        bool IsOverlayName(const char* a_nm) {
            if (!a_nm) return false;
            for (const char* s = a_nm; *s; ++s)
                if (_strnicmp(s, "overlay", 7) == 0 || _strnicmp(s, "ovl", 3) == 0) return true;
            return false;
        }

        int MaxPaletteBone(RE::NiSkinPartition* a_sp) {
            int maxG = -1;
            for (std::uint32_t pi = 0; a_sp && pi < a_sp->numPartitions && pi < 255; ++pi) {
                auto& pp = a_sp->partitions[pi];
                if (!pp.bones) continue;
                for (int k = 0; k < pp.numBones; ++k) maxG = (std::max)(maxG, static_cast<int>(pp.bones[k]));
            }
            return (std::min)(maxG, 1023);
        }
        bool SkinHas(RE::NiSkinInstance* a_si, const RE::NiAVObject* a_bone) {
            const int maxG = MaxPaletteBone(a_si->skinPartition.get());
            for (int g = 0; g <= maxG; ++g)
                if (a_si->bones[g] == a_bone) return true;
            return false;
        }

        template <class F>
        void Walk(RE::NiAVObject* a_obj, const void* a_skip, int a_depth, F&& a_fn) {
            if (!a_obj || a_obj == a_skip || a_depth > 40) return;

            if (PpbDecal::SkipDecal(a_obj, 0, "Havok breast / armour reader skin scan")) return;
            a_fn(a_obj);
            if (auto* node = a_obj->AsNode())
                for (auto& c : node->GetChildren())
                    if (c) Walk(c.get(), a_skip, a_depth + 1, a_fn);
        }
    }

    namespace {

        bool Drawn(RE::BSGeometry* a_geom) {
            return a_geom && a_geom->GetGeometryRuntimeData().shaderProperty.get() != nullptr;
        }

        bool MeasureOne(const Mesh& best, const std::vector<RE::NiAVObject*> (&a_bones)[2], const float (&a_uv)[2][2], float a_minW,
                        BreastRegions& a_out, std::string& a_source) {
        a_out = BreastRegions{};
        auto* si = best.si;
        auto* sp = best.sp;

        std::vector<std::uint8_t> vpart(best.n, 0);
        if (sp->numPartitions > 1)
            for (std::uint32_t pi = 0; pi < sp->numPartitions && pi < 255; ++pi) {
                auto& pp = sp->partitions[pi];
                if (!pp.vertexMap) continue;
                for (int j = 0; j < pp.vertices; ++j) {
                    const int gv = pp.vertexMap[j];
                    if (gv >= 0 && gv < best.n) vpart[gv] = static_cast<std::uint8_t>(pi);
                }
            }
        const int maxG = MaxPaletteBone(sp);
        if (maxG < 0) { a_source = "the mesh's skin has no bone palette"; return false; }

        const int stride = best.stride;
        auto readW = [&](const std::uint8_t* q, int k, int fmt) -> float {
            std::uint16_t raw;
            std::memcpy(&raw, q + 2 * k, 2);
            return fmt == 0 ? HalfToFloat(raw) : (static_cast<float>(raw) / 65535.f);
        };
        auto idxValid = [&](int i, const std::uint8_t* ip, int mode) -> bool {
            for (int c = 0; c < 4; ++c) {
                const int v = ip[c];
                if (mode == 0) { if (v > maxG || !si->bones[v]) return false; }
                else { const auto& pp = sp->partitions[vpart[i]]; if (!pp.bones || v >= pp.numBones) return false; }
            }
            return true;
        };
        int skinOff = -1, wFmt = 0, wFirst = 1, idxMode = 0, bestOk = 0;
        for (int off = 0; off + 12 <= stride; off += 4)
            for (int fm = 0; fm < 2; ++fm)
                for (int wf = 0; wf < 2; ++wf)
                    for (int im = 0; im < 2; ++im) {
                        int ok = 0;
                        for (int k = 0; k < 32; ++k) {
                            const int i = static_cast<int>(static_cast<std::int64_t>(k) * (best.n - 1) / 31);
                            const std::uint8_t* p  = best.data + static_cast<std::size_t>(i) * stride + off;
                            const std::uint8_t* wp = wf ? p : p + 4;
                            const std::uint8_t* ip = wf ? p + 8 : p;
                            float sum = 0.f;
                            bool fin = true;
                            for (int c = 0; c < 4; ++c) {
                                const float v = readW(wp, c, fm);
                                if (!std::isfinite(v) || v < -0.01f || v > 1.01f) fin = false;
                                sum += v;
                            }
                            if (fin && sum > 0.95f && sum < 1.05f && idxValid(i, ip, im)) ++ok;
                        }
                        if (ok > bestOk) { bestOk = ok; skinOff = off; wFmt = fm; wFirst = wf; idxMode = im; }
                    }
        if (skinOff < 0 || bestOk < 20) {
            a_source = fmt::format("mesh '{}' read ({} verts) but its skin block did not calibrate ({}/32)", best.geo->name.c_str(), best.n, bestOk);
            return false;
        }

        auto uvPlausible = [&](int off) -> bool {
            if (off < 0 || off + 4 > stride) return false;
            if (off + 4 > skinOff && off < skinOff + 12) return false;
            int ok = 0;
            float umin = 9.f, umax = -9.f, vmin = 9.f, vmax = -9.f;
            for (int k = 0; k < 24; ++k) {
                const int i = static_cast<int>(static_cast<std::int64_t>(k) * (best.n - 1) / 23);
                const std::uint8_t* q = best.data + static_cast<std::size_t>(i) * stride + off;
                std::uint16_t a, b;
                std::memcpy(&a, q, 2);
                std::memcpy(&b, q + 2, 2);
                const float u = HalfToFloat(a), v = HalfToFloat(b);
                if (!std::isfinite(u) || !std::isfinite(v)) return false;
                if (u > -0.1f && u < 1.1f && v > -0.1f && v < 1.1f) ++ok;
                umin = (std::min)(umin, u); umax = (std::max)(umax, u);
                vmin = (std::min)(vmin, v); vmax = (std::max)(vmax, v);
            }
            return ok >= 22 && (umax - umin) > 0.05f && (vmax - vmin) > 0.05f;
        };
        int uvOff = best.half ? 8 : 16;
        if (!uvPlausible(uvOff)) {
            uvOff = -1;
            for (int off = 4; off + 4 <= stride && uvOff < 0; off += 2)
                if (uvPlausible(off)) uvOff = off;
        }

        std::vector<std::int8_t> sideOf(static_cast<std::size_t>(maxG) + 1, -1);
        for (int g = 0; g <= maxG; ++g)
            for (int s = 0; s < 2; ++s)
                for (auto* b : a_bones[s])
                    if (b && si->bones[g] == b) sideOf[g] = static_cast<std::int8_t>(s);

        std::vector<std::int8_t> vside(best.n, -1);
        int   nipI[2] = { -1, -1 };
        float nipD[2] = { 1e9f, 1e9f };
        for (int i = 0; i < best.n; ++i) {
            const std::uint8_t* p  = best.data + static_cast<std::size_t>(i) * stride + skinOff;
            const std::uint8_t* wp = wFirst ? p : p + 4;
            const std::uint8_t* ip = wFirst ? p + 8 : p;
            float wSide[2] = { 0.f, 0.f };
            for (int k = 0; k < 4; ++k) {
                const float w = readW(wp, k, wFmt);
                if (!(w >= a_minW)) continue;
                const int loc = ip[k];
                int g = -1;
                if (idxMode == 0) g = loc <= maxG ? loc : -1;
                else { const auto& pp = sp->partitions[vpart[i]]; g = (pp.bones && loc < pp.numBones) ? pp.bones[loc] : -1; }
                if (g < 0 || g > maxG || sideOf[g] < 0) continue;
                wSide[sideOf[g]] = (std::max)(wSide[sideOf[g]], w);
            }
            if (wSide[0] > 0.f || wSide[1] > 0.f) {
                const int s = wSide[0] >= wSide[1] ? 0 : 1;
                float v[3];
                Pos(best, i, v);
                if (std::isfinite(v[0]) && std::isfinite(v[1]) && std::isfinite(v[2])) {
                    vside[i] = static_cast<std::int8_t>(s);
                    a_out.pts[s].push_back({ v[0], v[1], v[2] });
                    a_out.ptVert[s].push_back(i);
                }
            }
            if (uvOff >= 0) {
                const std::uint8_t* q = best.data + static_cast<std::size_t>(i) * stride + uvOff;
                std::uint16_t a, b;
                std::memcpy(&a, q, 2);
                std::memcpy(&b, q + 2, 2);
                const float u = HalfToFloat(a), vv = HalfToFloat(b);
                if (!std::isfinite(u) || !std::isfinite(vv)) continue;
                for (int s = 0; s < 2; ++s) {
                    const float d = (u - a_uv[s][0]) * (u - a_uv[s][0]) + (vv - a_uv[s][1]) * (vv - a_uv[s][1]);
                    if (d < nipD[s]) { nipD[s] = d; nipI[s] = i; }
                }
            }
        }
        for (int s = 0; s < 2; ++s) {
            if (uvOff < 0) { a_out.nipWhy[s] = "no UV channel found in the mesh"; continue; }
            if (nipI[s] < 0) { a_out.nipWhy[s] = "no vertex has a readable UV"; continue; }
            a_out.uvErr[s]   = std::sqrt(nipD[s]);
            a_out.nipVert[s] = nipI[s];

            if (a_out.uvErr[s] > 0.02f) { a_out.nipWhy[s] = fmt::format("the nearest UV is {:.4f} away (> 0.02: not the CBBE UV layout?)", a_out.uvErr[s]); continue; }
            if (vside[nipI[s]] != s) {
                a_out.nipWhy[s] = fmt::format("the nipple-UV vertex {} is not skinned to this breast ({})", nipI[s],
                                              vside[nipI[s]] < 0 ? "no breast weight" : "it belongs to the OTHER breast");
                continue;
            }
            float v[3];
            Pos(best, nipI[s], v);
            std::memcpy(a_out.nipple[s], v, sizeof(v));
            a_out.nipOk[s] = true;
        }
        a_source = fmt::format("live mesh '{}' ({} verts, stride {}, {} positions, skin block @{} {} {} indices, calibration {}/32, UV @{})", best.geo->name.c_str(),
                               best.n, stride, best.half ? "half" : "full", skinOff, wFmt == 0 ? "half" : "unorm16", idxMode == 0 ? "global" : "partition", bestOk,
                               uvOff);
        return true;
        }
    }  // namespace

    bool ReadBreastRegions(RE::NiAVObject* a_root, const void* a_skip, const std::vector<RE::NiAVObject*> (&a_bones)[2], const float (&a_uv)[2][2],
                           float a_minW, const char* a_prefer, BreastRegions& a_out, std::string& a_source, std::string* a_pick,
                           const std::vector<RE::NiAVObject*> (*a_alt)[2], int* a_family, std::uint32_t a_baseId) {
        a_out = BreastRegions{};
        if (a_pick) a_pick->clear();
        if (a_family) *a_family = 0;
        if (!a_root || a_bones[0].empty() || !a_bones[0][0]) { a_source = "no bones asked"; return false; }

        const RE::NiAVObject* altKey = (a_alt && !(*a_alt)[0].empty()) ? (*a_alt)[0][0] : nullptr;

        struct Cand { Mesh m; std::string name; bool prefer{ false }; int fam{ 0 }; };
        std::vector<Cand> cands;
        std::vector<std::string> undrawn, npcSkipped;
        int nCand = 0;
        const bool havePrefer = a_prefer && *a_prefer;
        const RE::NiPoint3 anchor = a_root->world.translate;
        Walk(a_root, a_skip, 0, [&](RE::NiAVObject* o) {
            auto* geom = o->AsGeometry();
            if (!geom || IsOverlayName(geom->name.c_str())) return;
            const auto& gw = geom->world.translate;
            if ((gw.x - anchor.x) * (gw.x - anchor.x) + (gw.y - anchor.y) * (gw.y - anchor.y) + (gw.z - anchor.z) * (gw.z - anchor.z) > 200.f * 200.f) return;
            auto* si = geom->GetGeometryRuntimeData().skinInstance.get();
            if (!si || !si->bones || !si->skinPartition) return;
            int fam = -1;
            if (SkinHas(si, a_bones[0][0])) fam = 0;
            else if (altKey && SkinHas(si, altKey)) fam = 1;
            if (fam < 0) return;
            const char* nm = geom->name.c_str() ? geom->name.c_str() : "";

            if (a_baseId && ObjectHold::NpcSkipMesh(a_baseId, nm)) {
                if (npcSkipped.size() < 8) npcSkipped.emplace_back(nm);
                return;
            }
            if (!Drawn(geom)) {
                if (undrawn.size() < 8) undrawn.emplace_back(nm);
                return;
            }
            ++nCand;
            Mesh m;
            if (Resolve(geom, m) && cands.size() < 16) cands.push_back({ m, nm, havePrefer && std::strcmp(nm, a_prefer) == 0, fam });
        });
        std::string skipped, npcSkip;
        for (const auto& u : undrawn) skipped += fmt::format("{}'{}'", skipped.empty() ? "" : ", ", u);
        for (const auto& u : npcSkipped) npcSkip += fmt::format("{}'{}'", npcSkip.empty() ? "" : ", ", u);
        if (cands.empty()) {
            a_source = nCand ? fmt::format("{} skinned mesh(es) carry her breast bones but none could be read safely", nCand)
                             : !npcSkipped.empty() ? fmt::format("the only mesh(es) carrying her breast bones are on her npcSkipMesh line ({}) - never measured", npcSkip)
                             : undrawn.empty() ? std::string("no mesh skinned to her breast bones")
                                               : fmt::format("no DRAWN mesh skinned to her breast bones (never drawn, skipped: {})", skipped);
            return false;
        }

        std::stable_sort(cands.begin(), cands.end(), [](const Cand& a, const Cand& b) {
            if (a.prefer != b.prefer) return a.prefer;
            return a.m.n > b.m.n;
        });
        BreastRegions first;
        std::string   firstSrc, tried;
        bool          firstOk = false;
        int           chosen  = -1;
        const int     nTry    = (std::min)(static_cast<int>(cands.size()), 6);
        for (int c = 0; c < nTry; ++c) {
            BreastRegions r;
            std::string   src;
            const bool ok = MeasureOne(cands[c].m, cands[c].fam ? *a_alt : a_bones, a_uv, a_minW, r, src);
            const bool both = ok && r.nipOk[0] && r.nipOk[1];
            tried += fmt::format("{}'{}' ({} verts{}{}): {}", tried.empty() ? "" : "; ", cands[c].name, cands[c].m.n, cands[c].prefer ? ", ReShape's shape" : "",
                                 cands[c].fam ? ", skinned to the OTHER bone family" : "",
                                 !ok ? src : both ? std::string("both nipples found")
                                                  : fmt::format("nipple L/R uvErr {:.3f} / {:.3f}", r.uvErr[0], r.uvErr[1]));
            if (c == 0) { first = r; firstSrc = src; firstOk = ok; }
            if (both) { a_out = std::move(r); a_source = std::move(src); chosen = c; break; }
        }
        bool ret = true;
        if (chosen < 0) { a_out = std::move(first); a_source = std::move(firstSrc); ret = firstOk; }

        a_out.geo     = static_cast<const void*>(static_cast<RE::BSGeometry*>(cands[chosen < 0 ? 0 : chosen].m.geo));
        a_out.geoName = cands[chosen < 0 ? 0 : chosen].name;
        a_out.geoVerts = cands[chosen < 0 ? 0 : chosen].m.n;
        if (a_family) *a_family = cands[chosen < 0 ? 0 : chosen].fam;
        if (a_pick) {
            const int  shown = chosen < 0 ? 0 : chosen;
            const char* why  = chosen < 0                ? "NO shape found both nipples - the first was read (her last good live measurement is used)"
                               : cands[shown].prefer     ? "the shape ReShape measured"
                               : shown == 0              ? "the largest visible shape carrying her breast bones"
                                                         : "the first visible shape where both nipples were found";
            *a_pick = fmt::format("fit mesh '{}' ({}{}){}{}{}", cands[shown].name, why,
                                  cands[shown].fam ? " - skinned to the OTHER bone family than the output (sbFitAnyFamily)" : "",
                                  havePrefer && !cands[0].prefer ? fmt::format(" | ReShape's shape '{}' does not carry her breast bones", a_prefer) : std::string(),
                                  (nTry > 1 || chosen != 0) ? " | tried: " + tried : std::string(),
                                  (skipped.empty() ? std::string() : " | never drawn, skipped: " + skipped) +
                                  (npcSkip.empty() ? std::string() : " | npcSkipMesh, never measured: " + npcSkip));
        }
        return ret;
    }

    int ReadVertsOf(RE::NiAVObject* a_root, const void* a_skip, const void* a_geo, const int (&a_vert)[2], float (&a_out)[2][3], std::string* a_why,
                    ReadCost* a_cost) {
        auto say = [&](std::string w) { if (a_why) *a_why = std::move(w); return 0; };
        if (!a_root || !a_geo) return say("no shape was recorded at her build");
        RE::BSGeometry* found = nullptr;
        Walk(a_root, a_skip, 0, [&](RE::NiAVObject* o) {
            if (a_cost) ++a_cost->nodes;
            if (found) return;
            if (auto* g = o->AsGeometry(); g && static_cast<const void*>(g) == a_geo) found = g;
        });
        if (!found) return say("the shape her breast was fitted on is no longer in her 3D (a re-dress / a new body)");
        if (!Drawn(found)) return say("that shape is not drawn now");
        auto* si = found->GetGeometryRuntimeData().skinInstance.get();
        if (!si || !si->bones || !si->skinPartition) return say("that shape has no skin now");
        Mesh m;
        if (a_cost) ++a_cost->resolved;
        if (!Resolve(found, m)) return say("that shape could not be read safely now (its buffer / layout)");
        int got = 0;
        for (int s = 0; s < 2; ++s) {
            const int v = a_vert[s];
            if (v < 0) continue;
            if (v >= m.n) {
                if (a_why) *a_why = fmt::format("vertex {} is past the shape's {} vertices now", v, m.n);
                continue;
            }
            float p[3];
            Pos(m, v, p);
            if (!std::isfinite(p[0]) || !std::isfinite(p[1]) || !std::isfinite(p[2])) {
                if (a_why) *a_why = fmt::format("vertex {} is not a number", v);
                continue;
            }
            std::memcpy(a_out[s], p, sizeof(p));
            got |= 1 << s;
        }
        return got;
    }

    int ReadVertsList(RE::NiAVObject* a_root, const void* a_geo, const int* a_vert, int a_n, float (*a_out)[3], std::string* a_why, std::string* a_name, int* a_count) {
        auto say = [&](std::string w) { if (a_why) *a_why = std::move(w); return 0; };
        if (!a_root || !a_geo || !a_vert || !a_out || a_n <= 0) return say("no shape / no vertex asked");
        RE::BSGeometry* found = nullptr;
        Walk(a_root, nullptr, 0, [&](RE::NiAVObject* o) {
            if (found) return;
            if (auto* g = o->AsGeometry(); g && static_cast<const void*>(g) == a_geo) found = g;
        });
        if (!found) return say("her body shape is no longer in her 3D (a re-dress / a new body)");
        if (!Drawn(found)) return say("her body shape is not drawn now");
        auto* si = found->GetGeometryRuntimeData().skinInstance.get();
        if (!si || !si->bones || !si->skinPartition) return say("her body shape has no skin now");
        Mesh m;
        if (!Resolve(found, m)) return say("her body shape could not be read safely now (its buffer / layout)");
        if (a_name) *a_name = found->name.c_str() ? found->name.c_str() : "?";
        if (a_count) *a_count = m.n;
        int got = 0;
        for (int i = 0; i < a_n; ++i) {
            const int v = a_vert[i];
            if (v < 0 || v >= m.n) {
                if (a_why) *a_why = fmt::format("vertex {} is past the shape's {} vertices now", v, m.n);
                continue;
            }
            float p[3];
            Pos(m, v, p);
            if (!std::isfinite(p[0]) || !std::isfinite(p[1]) || !std::isfinite(p[2])) {
                if (a_why) *a_why = fmt::format("vertex {} is not a number", v);
                continue;
            }
            std::memcpy(a_out[i], p, sizeof(p));
            ++got;
        }
        return got;
    }

    bool BodySkinnedTo(RE::NiAVObject* a_root, const void* a_skip, const RE::NiAVObject* a_bone, std::string* a_shape) {
        if (!a_root || !a_bone) return false;
        bool found = false;
        const RE::NiPoint3 anchor = a_root->world.translate;
        Walk(a_root, a_skip, 0, [&](RE::NiAVObject* o) {
            if (found) return;
            auto* geom = o->AsGeometry();
            if (!geom || IsOverlayName(geom->name.c_str()) || !Drawn(geom)) return;
            const auto& gw = geom->world.translate;
            if ((gw.x - anchor.x) * (gw.x - anchor.x) + (gw.y - anchor.y) * (gw.y - anchor.y) + (gw.z - anchor.z) * (gw.z - anchor.z) > 200.f * 200.f) return;
            auto* si = geom->GetGeometryRuntimeData().skinInstance.get();
            if (!si || !si->bones || !si->skinPartition || !SkinHas(si, a_bone)) return;
            Mesh m;
            if (!Resolve(geom, m) || m.n < 4000) return;
            found = true;
            if (a_shape) *a_shape = geom->name.c_str() ? geom->name.c_str() : "?";
        });
        return found;
    }

    namespace {

        struct ShapeXf {
            bool  on{ false };
            float R[3][3]{ { 1.f, 0.f, 0.f }, { 0.f, 1.f, 0.f }, { 0.f, 0.f, 1.f } };
            float t[3]{};
            float s{ 1.f };
        };
        ShapeXf ShapeXfOf(const RE::NiAVObject* a_obj, const RE::NiAVObject* a_root) {
            ShapeXf x;
            if (!a_obj || a_obj == a_root) return x;
            auto take = [](const RE::NiTransform& a_l, float R[3][3], float t[3], float& s) {
                for (int i = 0; i < 3; ++i)
                    for (int j = 0; j < 3; ++j) R[i][j] = a_l.rotate.entry[i][j];
                t[0] = a_l.translate.x; t[1] = a_l.translate.y; t[2] = a_l.translate.z;
                s = a_l.scale;
            };
            take(a_obj->local, x.R, x.t, x.s);
            int guard = 0;
            for (const RE::NiAVObject* p = a_obj->parent; p && p != a_root && guard < 64; p = p->parent, ++guard) {
                float Rp[3][3], tp[3], sp;
                take(p->local, Rp, tp, sp);
                float R[3][3], t[3];
                for (int i = 0; i < 3; ++i) {
                    for (int j = 0; j < 3; ++j) R[i][j] = Rp[i][0] * x.R[0][j] + Rp[i][1] * x.R[1][j] + Rp[i][2] * x.R[2][j];
                    t[i] = tp[i] + sp * (Rp[i][0] * x.t[0] + Rp[i][1] * x.t[1] + Rp[i][2] * x.t[2]);
                }
                std::memcpy(x.R, R, sizeof R);
                std::memcpy(x.t, t, sizeof t);
                x.s *= sp;
            }
            bool fin = std::isfinite(x.s) && std::isfinite(x.t[0]) && std::isfinite(x.t[1]) && std::isfinite(x.t[2]);
            bool rot = false;
            for (int i = 0; i < 3; ++i)
                for (int j = 0; j < 3; ++j) {
                    fin = fin && std::isfinite(x.R[i][j]);
                    rot = rot || std::fabs(x.R[i][j] - (i == j ? 1.f : 0.f)) > 1e-4f;
                }
            x.on = fin && (rot || std::fabs(x.s - 1.f) > 1e-4f || x.t[0] * x.t[0] + x.t[1] * x.t[1] + x.t[2] * x.t[2] > 1e-4f);
            return x;
        }
        void XfApply(const ShapeXf& a_x, const float a_v[3], float a_out[3]) {
            for (int i = 0; i < 3; ++i)
                a_out[i] = a_x.s * (a_x.R[i][0] * a_v[0] + a_x.R[i][1] * a_v[1] + a_x.R[i][2] * a_v[2]) + a_x.t[i];
        }

        void SkinXfInto(RE::NiSkinInstance* a_si, const ShapeXf& a_own, WornShape& a_ws, float (&a_R)[3][3]) {
            a_ws.ownOn = a_own.on;
            if (a_own.on) std::memcpy(a_ws.ownT, a_own.t, sizeof a_ws.ownT);
            const RE::NiSkinData* sd = a_si ? a_si->skinData.get() : nullptr;
            if (!sd) {
                a_ws.skinXf  = 0;
                a_ws.skinWhy = "no skin data";
                return;
            }
            const RE::NiTransform& tr = sd->rootParentToSkin;
            float R[3][3], t[3];
            for (int i = 0; i < 3; ++i)
                for (int j = 0; j < 3; ++j) R[i][j] = tr.rotate.entry[i][j];
            t[0] = tr.translate.x; t[1] = tr.translate.y; t[2] = tr.translate.z;
            const float s = tr.scale;
            bool fin = std::isfinite(s) && std::isfinite(t[0]) && std::isfinite(t[1]) && std::isfinite(t[2]);
            for (int i = 0; i < 3; ++i)
                for (int j = 0; j < 3; ++j) fin = fin && std::isfinite(R[i][j]);
            if (!fin) {
                a_ws.skinXf  = -1;
                a_ws.skinWhy = "a number in it is not a number";
                return;
            }
            std::memcpy(a_ws.skinT, t, sizeof a_ws.skinT);
            std::memcpy(a_R, R, sizeof R);
            a_ws.skinS = s;
            float orth = 0.f, rotOff = 0.f;
            for (int i = 0; i < 3; ++i)
                for (int j = 0; j < 3; ++j) {
                    const float m = R[i][0] * R[j][0] + R[i][1] * R[j][1] + R[i][2] * R[j][2];
                    orth   = (std::max)(orth, std::fabs(m - (i == j ? 1.f : 0.f)));
                    rotOff = (std::max)(rotOff, std::fabs(R[i][j] - (i == j ? 1.f : 0.f)));
                }
            a_ws.skinRotOff = rotOff;
            const float det = R[0][0] * (R[1][1] * R[2][2] - R[1][2] * R[2][1]) - R[0][1] * (R[1][0] * R[2][2] - R[1][2] * R[2][0]) +
                              R[0][2] * (R[1][0] * R[2][1] - R[1][1] * R[2][0]);
            if (!(orth <= 1e-3f)) {
                a_ws.skinXf  = -1;
                a_ws.skinWhy = fmt::format("its rotation is not orthonormal (off by {:.4f})", orth);
                return;
            }
            if (!(det > 0.f)) {
                a_ws.skinXf  = -1;
                a_ws.skinWhy = "its rotation is a reflection";
                return;
            }
            if (!(s >= 0.01f && s <= 100.f)) {
                a_ws.skinXf  = -1;
                a_ws.skinWhy = fmt::format("its scale {:.4g} is outside 0.01..100", s);
                return;
            }
            const bool ident = rotOff <= 1e-4f && std::fabs(s - 1.f) <= 1e-4f && t[0] * t[0] + t[1] * t[1] + t[2] * t[2] <= 1e-4f;
            a_ws.skinXf = ident ? 1 : 2;
            if (!a_own.on) {
                a_ws.skinAgree = -1;
                return;
            }
            float cOff = 0.f, tc[3];
            for (int i = 0; i < 3; ++i) {
                for (int j = 0; j < 3; ++j) {
                    const float c = s * a_own.s * (R[i][0] * a_own.R[0][j] + R[i][1] * a_own.R[1][j] + R[i][2] * a_own.R[2][j]);
                    cOff = (std::max)(cOff, std::fabs(c - (i == j ? 1.f : 0.f)));
                }
                tc[i] = s * (R[i][0] * a_own.t[0] + R[i][1] * a_own.t[1] + R[i][2] * a_own.t[2]) + t[i];
            }
            a_ws.skinAgree = (cOff <= 1e-3f && tc[0] * tc[0] + tc[1] * tc[1] + tc[2] * tc[2] <= 0.05f * 0.05f) ? 1 : 0;
        }
    }

    void ReadWornPoints(RE::NiAVObject* a_root, const float a_c0[3], const float a_c1[3], float a_radius, WornPoints& a_out, bool a_xf) {
        a_out = WornPoints{};
        if (!a_root || !a_c0 || !a_c1 || !(a_radius > 0.f) || !std::isfinite(a_radius)) return;
        const float        r2     = a_radius * a_radius;
        const RE::NiPoint3 anchor = a_root->world.translate;
        Walk(a_root, nullptr, 0, [&](RE::NiAVObject* o) {
            auto* geom = o->AsGeometry();
            if (!geom || IsOverlayName(geom->name.c_str())) return;
            auto* si = geom->GetGeometryRuntimeData().skinInstance.get();
            if (!si || !si->bones || !si->skinPartition) return;
            const auto& gw = geom->world.translate;
            if ((gw.x - anchor.x) * (gw.x - anchor.x) + (gw.y - anchor.y) * (gw.y - anchor.y) + (gw.z - anchor.z) * (gw.z - anchor.z) > 200.f * 200.f) {
                ++a_out.away;
                return;
            }
            if (!Drawn(geom)) return;
            ++a_out.drawn;
            Mesh m;
            if (a_out.shapes.size() >= 16 || !Resolve(geom, m)) {
                ++a_out.unread;
                return;
            }
            WornShape ws;
            ws.name  = geom->name.c_str() ? geom->name.c_str() : "?";
            ws.verts = m.n;

            const ShapeXf                     x = a_xf ? ShapeXfOf(geom, a_root) : ShapeXf{};
            std::vector<std::array<float, 3>> movedPts;
            ws.hasXf = x.on;
            if (x.on) std::memcpy(ws.xf, x.t, sizeof ws.xf);
            for (int i = 0; i < m.n; ++i) {
                float v[3];
                Pos(m, i, v);
                if (!std::isfinite(v[0]) || !std::isfinite(v[1]) || !std::isfinite(v[2])) continue;
                const float d0 = (v[0] - a_c0[0]) * (v[0] - a_c0[0]) + (v[1] - a_c0[1]) * (v[1] - a_c0[1]) + (v[2] - a_c0[2]) * (v[2] - a_c0[2]);
                const float d1 = (v[0] - a_c1[0]) * (v[0] - a_c1[0]) + (v[1] - a_c1[1]) * (v[1] - a_c1[1]) + (v[2] - a_c1[2]) * (v[2] - a_c1[2]);
                if (d0 <= r2 || d1 <= r2) {
                    ws.pts.push_back({ v[0], v[1], v[2] });
                    ++ws.rawNear;
                }
                if (x.on) {
                    float w[3];
                    XfApply(x, v, w);
                    if (!std::isfinite(w[0]) || !std::isfinite(w[1]) || !std::isfinite(w[2])) continue;
                    const float e0 = (w[0] - a_c0[0]) * (w[0] - a_c0[0]) + (w[1] - a_c0[1]) * (w[1] - a_c0[1]) + (w[2] - a_c0[2]) * (w[2] - a_c0[2]);
                    const float e1 = (w[0] - a_c1[0]) * (w[0] - a_c1[0]) + (w[1] - a_c1[1]) * (w[1] - a_c1[1]) + (w[2] - a_c1[2]) * (w[2] - a_c1[2]);
                    if (e0 <= r2 || e1 <= r2) {
                        movedPts.push_back({ w[0], w[1], w[2] });
                        ++ws.movedNear;
                    }
                }
            }
            if (x.on && ws.rawNear == 0 && ws.movedNear > 0) {
                ws.pts   = std::move(movedPts);
                ws.moved = true;
            }
            a_out.shapes.push_back(std::move(ws));
        });
    }

    namespace {

        bool OnBodyBone(const RE::NiAVObject* a_b) {

            const char* n = a_b ? PpbDecal::SafeNodeName(a_b) : nullptr;
            if (a_b && !n) PpbDecal::NoteBadBoneName(0, nullptr, -1, "armour reader body-bone test");
            return n && (std::strncmp(n, "NPC ", 4) == 0 || std::strncmp(n, "L Breast", 8) == 0 || std::strncmp(n, "R Breast", 8) == 0);
        }

        bool OnBodyShape(RE::NiSkinInstance* a_si) {
            const int maxG = MaxPaletteBone(a_si->skinPartition.get());
            if (maxG < 0) return false;
            for (int g = 0; g <= maxG; ++g)
                if (!OnBodyBone(a_si->bones[g])) return false;
            return true;
        }

        bool IsSkinTint(RE::BSGeometry* a_g) {
            RE::BSShaderProperty* sp = a_g ? a_g->GetGeometryRuntimeData().shaderProperty.get() : nullptr;
            if (!sp) return false;
            if (auto* m = sp->GetBaseMaterial()) return m->GetFeature() == RE::BSShaderMaterial::Feature::kFaceGenRGBTint;
            return sp->flags.any(RE::BSShaderProperty::EShaderPropertyFlag::kFaceGenRGBTint);
        }

        bool HasBodyBone(RE::NiSkinInstance* a_si) {
            const int maxG = MaxPaletteBone(a_si->skinPartition.get());
            for (int g = 0; g <= maxG; ++g)
                if (OnBodyBone(a_si->bones[g])) return true;
            return false;
        }
        std::string FirstForeign(RE::NiSkinInstance* a_si) {
            const int maxG = MaxPaletteBone(a_si->skinPartition.get());
            for (int g = 0; g <= maxG; ++g)
                if (!OnBodyBone(a_si->bones[g])) {
                    const char* n = a_si->bones[g] ? PpbDecal::SafeNodeName(a_si->bones[g]) : nullptr;
                    return n && *n ? std::string(n) : std::string("a null bone");
                }
            return std::string("no palette");
        }
        struct SkinCal {
            int                       skinOff{ -1 }, wFmt{ 0 }, wFirst{ 1 }, idxMode{ 0 }, maxG{ -1 }, ok{ 0 };
            std::vector<std::uint8_t> vpart;
        };
        float ReadW(const std::uint8_t* q, int k, int fmt) {
            std::uint16_t raw;
            std::memcpy(&raw, q + 2 * k, 2);
            return fmt == 0 ? HalfToFloat(raw) : (static_cast<float>(raw) / 65535.f);
        }
        bool CalibSkin(const Mesh& best, SkinCal& c) {
            auto* si = best.si;
            auto* sp = best.sp;
            if (!si || !sp || best.n < 32) return false;
            c.vpart.assign(static_cast<std::size_t>(best.n), 0);
            if (sp->numPartitions > 1)
                for (std::uint32_t pi = 0; pi < sp->numPartitions && pi < 255; ++pi) {
                    auto& pp = sp->partitions[pi];
                    if (!pp.vertexMap) continue;
                    for (int j = 0; j < pp.vertices; ++j) {
                        const int gv = pp.vertexMap[j];
                        if (gv >= 0 && gv < best.n) c.vpart[gv] = static_cast<std::uint8_t>(pi);
                    }
                }
            const int maxG = MaxPaletteBone(sp);
            if (maxG < 0) return false;
            const int stride = best.stride;
            auto idxValid = [&](int i, const std::uint8_t* ip, int mode) -> bool {
                for (int k = 0; k < 4; ++k) {
                    const int v = ip[k];
                    if (mode == 0) { if (v > maxG || !si->bones[v]) return false; }
                    else { const auto& pp = sp->partitions[c.vpart[i]]; if (!pp.bones || v >= pp.numBones) return false; }
                }
                return true;
            };
            int skinOff = -1, wFmt = 0, wFirst = 1, idxMode = 0, bestOk = 0;
            for (int off = 0; off + 12 <= stride; off += 4)
                for (int fm = 0; fm < 2; ++fm)
                    for (int wf = 0; wf < 2; ++wf)
                        for (int im = 0; im < 2; ++im) {
                            int ok = 0;
                            for (int k = 0; k < 32; ++k) {
                                const int i = static_cast<int>(static_cast<std::int64_t>(k) * (best.n - 1) / 31);
                                const std::uint8_t* p  = best.data + static_cast<std::size_t>(i) * stride + off;
                                const std::uint8_t* wp = wf ? p : p + 4;
                                const std::uint8_t* ip = wf ? p + 8 : p;
                                float sum = 0.f;
                                bool  fin = true;
                                for (int q = 0; q < 4; ++q) {
                                    const float v = ReadW(wp, q, fm);
                                    if (!std::isfinite(v) || v < -0.01f || v > 1.01f) fin = false;
                                    sum += v;
                                }
                                if (fin && sum > 0.95f && sum < 1.05f && idxValid(i, ip, im)) ++ok;
                            }
                            if (ok > bestOk) { bestOk = ok; skinOff = off; wFmt = fm; wFirst = wf; idxMode = im; }
                        }
            c.ok = bestOk;
            if (skinOff < 0 || bestOk < 20) return false;
            c.skinOff = skinOff; c.wFmt = wFmt; c.wFirst = wFirst; c.idxMode = idxMode; c.maxG = maxG;
            return true;
        }

        float BodyShareOf(const Mesh& m, const SkinCal& c, std::vector<std::uint8_t>& a_keep, int& a_kept, std::string& a_foreign) {
            a_keep.assign(static_cast<std::size_t>(m.n), 0);
            a_kept = 0;
            std::vector<std::uint8_t> carries(static_cast<std::size_t>(c.maxG) + 1, 0);
            auto* si = m.si;
            auto* sp = m.sp;
            for (int i = 0; i < m.n; ++i) {
                const std::uint8_t* p  = m.data + static_cast<std::size_t>(i) * m.stride + c.skinOff;
                const std::uint8_t* wp = c.wFirst ? p : p + 4;
                const std::uint8_t* ip = c.wFirst ? p + 8 : p;
                bool body = true;
                for (int k = 0; k < 4; ++k) {
                    const float w = ReadW(wp, k, c.wFmt);
                    if (!(w >= 0.01f)) continue;
                    const int loc = ip[k];
                    int       g   = -1;
                    if (c.idxMode == 0) g = loc <= c.maxG ? loc : -1;
                    else { const auto& pp = sp->partitions[c.vpart[i]]; g = (pp.bones && loc < pp.numBones) ? pp.bones[loc] : -1; }
                    if (g < 0 || g > c.maxG) { body = false; continue; }
                    if (!OnBodyBone(si->bones[g])) {
                        body       = false;
                        carries[g] = 1;
                    }
                }
                if (body) {
                    a_keep[static_cast<std::size_t>(i)] = 1;
                    ++a_kept;
                }
            }
            int named = 0;
            for (int g = 0; g <= c.maxG && named < 3; ++g)
                if (carries[g]) {
                    const char* n = si->bones[g] ? PpbDecal::SafeNodeName(si->bones[g]) : nullptr;
                    a_foreign += fmt::format("{}{}", named ? ", " : "", n && *n ? n : "?");
                    ++named;
                }
            return m.n > 0 ? static_cast<float>(a_kept) / static_cast<float>(m.n) : 0.f;
        }
    }

    void WornPieces(RE::Actor* a_actor, const RE::NiAVObject* a_except, std::vector<WornPiece>& a_out) {
        a_out.clear();
        if (!a_actor) return;

        auto* bip = a_actor->GetBiped(false).get();
        if (!bip) return;
        const RE::TESObjectARMO* skin = a_actor->GetSkin();
        for (std::uint32_t i = 0; i < RE::BIPED_OBJECTS::kTotal; ++i) {
            const auto&     o    = bip->objects[i];
            auto*           armo = o.item ? o.item->As<RE::TESObjectARMO>() : nullptr;
            RE::NiAVObject* d3   = o.partClone.get();
            if (!armo || armo == skin || !d3 || d3 == a_except) continue;
            bool dup = false;
            for (const auto& p : a_out) dup = dup || p.d3.get() == d3;
            if (dup) continue;
            WornPiece wp;
            wp.id = armo->GetFormID();
            wp.d3.reset(d3);
            a_out.push_back(std::move(wp));
        }
    }
    void RetireWornPieces(std::vector<WornPiece>& a_pieces) {
        if (!a_pieces.empty() && FrameLanes::HeldListOn()) {
            FrameLanes::HeldTree t;
            for (auto& p : a_pieces) t.Take(p.d3);
            FrameLanes::DeferRelease(std::move(t));
        }
        a_pieces.clear();
    }
    void ReadWornOnBody(RE::NiAVObject* a_root, const float a_c[3], float a_radius, WornOnBody& a_out, bool a_readSkin, float a_mixShare, bool a_xf,
                        const float* a_trunkC, float a_trunkR, bool a_vote, bool a_rigPts) {
        a_out = WornOnBody{};
        if (!a_root || !a_c || !(a_radius > 0.f) || !std::isfinite(a_radius)) return;
        const float        r2     = a_radius * a_radius;

        const bool         trunkOn = a_xf && a_trunkC && a_trunkR > 0.f && std::isfinite(a_trunkR) && std::isfinite(a_trunkC[0]) && std::isfinite(a_trunkC[1]) &&
                                     std::isfinite(a_trunkC[2]);
        const float        t2      = trunkOn ? a_trunkR * a_trunkR : 0.f;
        constexpr float    kUnderSolesU = 5.f;
        const RE::NiPoint3 anchor = a_root->world.translate;
        const bool         mixOn  = a_mixShare > 0.f && std::isfinite(a_mixShare);
        const int          capN   = mixOn ? 8 : 4;
        Walk(a_root, nullptr, 0, [&](RE::NiAVObject* o) {
            auto* geom = o->AsGeometry();
            if (!geom || IsOverlayName(geom->name.c_str())) return;
            auto* si = geom->GetGeometryRuntimeData().skinInstance.get();
            if (!si || !si->bones || !si->skinPartition) return;
            const auto& gw = geom->world.translate;
            if ((gw.x - anchor.x) * (gw.x - anchor.x) + (gw.y - anchor.y) * (gw.y - anchor.y) + (gw.z - anchor.z) * (gw.z - anchor.z) > 200.f * 200.f) {
                ++a_out.worn.away;
                return;
            }
            if (!Drawn(geom)) return;
            ++a_out.worn.drawn;
            Mesh                      m;
            bool                      resolved = false;
            std::vector<std::uint8_t> keep;
            int                       mixKept = 0, mixTotal = 0;
            std::string               mixBones;
            if (!OnBodyShape(si)) {
                std::string why;
                bool        take = false;
                if (mixOn) {
                    SkinCal sc;
                    if (!(resolved = Resolve(geom, m))) why = "not readable safely";
                    else if (IsSkinTint(geom)) why = "a body copy (Skin Tint)";
                    else if (!CalibSkin(m, sc)) why = fmt::format("its skin block did not calibrate ({}/32)", sc.ok);
                    else {
                        const float share = BodyShareOf(m, sc, keep, mixKept, mixBones);
                        if (share >= a_mixShare && mixKept > 0) {
                            take     = true;
                            mixTotal = m.n;
                        } else
                            why = fmt::format("{:.0f} % on her body bones", 100.f * share);
                    }
                }
                if (!take) {
                    if (a_out.offBody++ < capN) {
                        a_out.offBodyNames += fmt::format("{}'{}'", a_out.offBodyNames.empty() ? "" : ", ", geom->name.c_str() ? geom->name.c_str() : "?");
                        if (mixOn) a_out.offBodyNames += fmt::format(" ({}: {})", FirstForeign(si), why);
                    }

                    if (a_rigPts && !IsSkinTint(geom) && (resolved || (resolved = Resolve(geom, m)))) {
                        ++a_out.rigShapes;
                        for (int i = 0; i < m.n; ++i) {
                            float v[3];
                            Pos(m, i, v);
                            if (!std::isfinite(v[0]) || !std::isfinite(v[1]) || !std::isfinite(v[2])) continue;
                            const float d = (v[0] - a_c[0]) * (v[0] - a_c[0]) + (v[1] - a_c[1]) * (v[1] - a_c[1]) + (v[2] - a_c[2]) * (v[2] - a_c[2]);
                            if (d <= r2) a_out.rigPts.push_back({ v[0], v[1], v[2] });
                        }
                    }
                    return;
                }
            }
            if (!resolved && !Resolve(geom, m)) {
                ++a_out.worn.unread;
                return;
            }
            WornShape ws;
            ws.name  = geom->name.c_str() ? geom->name.c_str() : "?";
            ws.verts = m.n;
            if (a_readSkin) ws.skin = IsSkinTint(geom);
            ws.mixKept  = mixKept;
            ws.mixTotal = mixTotal;
            ws.mixBones = std::move(mixBones);

            const ShapeXf                     x = a_xf ? ShapeXfOf(geom, a_root) : ShapeXf{};
            std::vector<std::array<float, 3>> movedPts;
            ws.hasXf = x.on;
            if (x.on) std::memcpy(ws.xf, x.t, sizeof ws.xf);
            const bool tr = trunkOn && x.on;
            ws.trunk = tr;
            ws.vote  = tr && a_vote;

            float skinR[3][3]{};
            SkinXfInto(si, a_xf ? x : ShapeXfOf(geom, a_root), ws, skinR);
            const bool  skinInv  = ws.skinXf == 2;
            const float skinInvS = skinInv ? 1.f / ws.skinS : 0.f;
            float       skinMinZ = 1e9f, skinMaxZ = -1e9f;
            float rawMinZ = 1e9f, movedMinZ = 1e9f;
            for (int i = 0; i < m.n; ++i) {
                if (!keep.empty() && !keep[static_cast<std::size_t>(i)]) continue;
                float v[3];
                Pos(m, i, v);
                if (!std::isfinite(v[0]) || !std::isfinite(v[1]) || !std::isfinite(v[2])) continue;
                if (skinInv) {
                    const float zi = skinInvS * (skinR[0][2] * (v[0] - ws.skinT[0]) + skinR[1][2] * (v[1] - ws.skinT[1]) + skinR[2][2] * (v[2] - ws.skinT[2]));
                    if (std::isfinite(zi)) {
                        skinMinZ = (std::min)(skinMinZ, zi);
                        skinMaxZ = (std::max)(skinMaxZ, zi);
                    }
                }
                const float d = (v[0] - a_c[0]) * (v[0] - a_c[0]) + (v[1] - a_c[1]) * (v[1] - a_c[1]) + (v[2] - a_c[2]) * (v[2] - a_c[2]);
                if (d <= r2) {
                    ws.pts.push_back({ v[0], v[1], v[2] });
                    ++ws.rawNear;
                }
                if (tr) {
                    const float dt = (v[0] - a_trunkC[0]) * (v[0] - a_trunkC[0]) + (v[1] - a_trunkC[1]) * (v[1] - a_trunkC[1]) + (v[2] - a_trunkC[2]) * (v[2] - a_trunkC[2]);
                    if (dt <= t2) ++ws.rawTrunk;
                    rawMinZ = (std::min)(rawMinZ, v[2]);
                }
                if (x.on) {
                    float w[3];
                    XfApply(x, v, w);
                    if (!std::isfinite(w[0]) || !std::isfinite(w[1]) || !std::isfinite(w[2])) continue;
                    const float e = (w[0] - a_c[0]) * (w[0] - a_c[0]) + (w[1] - a_c[1]) * (w[1] - a_c[1]) + (w[2] - a_c[2]) * (w[2] - a_c[2]);
                    if (e <= r2) {
                        movedPts.push_back({ w[0], w[1], w[2] });
                        ++ws.movedNear;
                    }
                    if (tr) {
                        const float et = (w[0] - a_trunkC[0]) * (w[0] - a_trunkC[0]) + (w[1] - a_trunkC[1]) * (w[1] - a_trunkC[1]) + (w[2] - a_trunkC[2]) * (w[2] - a_trunkC[2]);
                        if (et <= t2) ++ws.movedTrunk;
                        movedMinZ = (std::min)(movedMinZ, w[2]);
                    }
                }
            }
            if (tr) {
                ws.rawMinZ   = rawMinZ;
                ws.movedMinZ = movedMinZ;

                if ((a_vote ? ws.movedTrunk > ws.rawTrunk : ws.rawTrunk == 0) && ws.movedTrunk > 0 && rawMinZ < -kUnderSolesU && movedMinZ >= -kUnderSolesU &&
                    ws.movedNear > 0) {
                    ws.pts   = std::move(movedPts);
                    ws.moved = true;
                }
            } else if (x.on && ws.rawNear == 0 && ws.movedNear > 0) {
                ws.pts   = std::move(movedPts);
                ws.moved = true;
            }
            if (skinInv && skinMinZ <= skinMaxZ) {
                ws.skinMinZ = skinMinZ;
                ws.skinMaxZ = skinMaxZ;
            }
            a_out.worn.shapes.push_back(std::move(ws));
        });
    }
    std::uint64_t WornSigOf(RE::NiAVObject* a_root, std::uint64_t a_h, int& a_shapes, bool a_mix) {
        const auto mix = [](std::uint64_t a_x, std::uint64_t a_v) { return (a_x ^ a_v) * 1099511628211ULL; };
        if (!a_root) return a_h;
        std::uint64_t      h      = a_h;
        const RE::NiPoint3 anchor = a_root->world.translate;
        Walk(a_root, nullptr, 0, [&](RE::NiAVObject* o) {
            auto* geom = o->AsGeometry();
            if (!geom || IsOverlayName(geom->name.c_str())) return;
            auto* si = geom->GetGeometryRuntimeData().skinInstance.get();
            if (!si || !si->bones || !si->skinPartition) return;
            const auto& gw = geom->world.translate;
            if ((gw.x - anchor.x) * (gw.x - anchor.x) + (gw.y - anchor.y) * (gw.y - anchor.y) + (gw.z - anchor.z) * (gw.z - anchor.z) > 200.f * 200.f) return;
            if (!Drawn(geom) || (!OnBodyShape(si) && !(a_mix && HasBodyBone(si)))) return;
            h = mix(h, static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(geom)));
            h = mix(h, static_cast<std::uint64_t>(si->skinPartition->vertexCount));
            ++a_shapes;
        });
        return h;
    }

    std::uint64_t WornMeshKeyOf(RE::NiAVObject* a_root, std::uint64_t a_h, int& a_shapes, bool a_mix) {
        const auto mix = [](std::uint64_t a_x, std::uint64_t a_v) { return (a_x ^ a_v) * 1099511628211ULL; };
        if (!a_root) return a_h;
        std::uint64_t      h      = a_h;
        const RE::NiPoint3 anchor = a_root->world.translate;
        Walk(a_root, nullptr, 0, [&](RE::NiAVObject* o) {
            auto* geom = o->AsGeometry();
            if (!geom || IsOverlayName(geom->name.c_str())) return;
            auto* si = geom->GetGeometryRuntimeData().skinInstance.get();
            if (!si || !si->bones || !si->skinPartition) return;
            const auto& gw = geom->world.translate;
            if ((gw.x - anchor.x) * (gw.x - anchor.x) + (gw.y - anchor.y) * (gw.y - anchor.y) + (gw.z - anchor.z) * (gw.z - anchor.z) > 200.f * 200.f) return;
            if (!Drawn(geom)) return;
            h = mix(h, static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(geom)));
            if (!OnBodyShape(si) && !(a_mix && HasBodyBone(si))) {
                h = mix(h, 0x0FFB0D1EULL);
                return;
            }
            Mesh m;
            if (!Resolve(geom, m)) {
                h = mix(h, 0x0BADBEEFULL);
                return;
            }
            ++a_shapes;
            h = mix(h, static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(si)));
            h = mix(h, static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(m.sp)));
            h = mix(h, static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(m.data)));
            h = mix(h, (static_cast<std::uint64_t>(m.n) << 32) ^ (static_cast<std::uint64_t>(m.stride) << 1) ^ (m.half ? 1u : 0u));

            for (int k = 0; k < 32; ++k) {
                const int           i = static_cast<int>(static_cast<std::int64_t>(k) * (m.n - 1) / 31);
                const std::uint8_t* p = m.data + static_cast<std::size_t>(i) * static_cast<std::size_t>(m.stride);
                std::uint64_t       v[2]{};
                std::memcpy(v, p, m.half ? 6u : 12u);
                h = mix(mix(h, v[0]), v[1]);
            }
        });
        return h;
    }
    std::string BodyCensus(RE::NiAVObject* a_root, const void* a_skip, const RE::NiAVObject* const* a_bones, int a_nBones) {
        if (!a_root) return "her 3D is not loaded";
        struct One {
            std::string name;
            int         verts{ 0 };
            bool        carries{ false }, read{ false };
            int         readN{ 0 };
        };
        std::vector<One>   all;
        const RE::NiPoint3 anchor = a_root->world.translate;
        Walk(a_root, a_skip, 0, [&](RE::NiAVObject* o) {
            auto* geom = o->AsGeometry();
            if (!geom || IsOverlayName(geom->name.c_str()) || !Drawn(geom)) return;
            const auto& gw = geom->world.translate;
            if ((gw.x - anchor.x) * (gw.x - anchor.x) + (gw.y - anchor.y) * (gw.y - anchor.y) + (gw.z - anchor.z) * (gw.z - anchor.z) > 200.f * 200.f) return;
            auto* si = geom->GetGeometryRuntimeData().skinInstance.get();
            if (!si || !si->bones || !si->skinPartition) return;
            One s;
            s.name  = geom->name.c_str() ? geom->name.c_str() : "?";
            s.verts = static_cast<int>(si->skinPartition->vertexCount);
            for (int b = 0; b < a_nBones && !s.carries; ++b) s.carries = a_bones[b] && SkinHas(si, a_bones[b]);
            if (s.carries) {
                Mesh m;
                s.read  = Resolve(geom, m);
                s.readN = s.read ? m.n : 0;
            }
            all.push_back(std::move(s));
        });
        if (all.empty()) return "no drawn skinned shape is on her (her 3D is not loaded yet)";
        std::string bones;
        for (int b = 0; b < a_nBones; ++b)
            if (a_bones[b]) bones += fmt::format("{}'{}'", bones.empty() ? "" : " / ", a_bones[b]->name.c_str() ? a_bones[b]->name.c_str() : "?");
        std::string t;
        for (const auto& s : all) {
            if (!s.carries) continue;
            t += fmt::format("{}'{}' ({} v) carries {} but {}", t.empty() ? "" : "; ", s.name, s.verts, bones,
                             !s.read ? std::string("its vertices could not be read safely") : fmt::format("has under 4000 vertices ({} read)", s.readN));
        }
        if (!t.empty()) return t;
        std::vector<const One*> big;
        for (const auto& s : all) big.push_back(&s);
        std::stable_sort(big.begin(), big.end(), [](const One* a, const One* b) { return a->verts > b->verts; });
        for (size_t i = 0; i < big.size() && i < 3; ++i) t += fmt::format("{}'{}' {} v", i > 0 ? ", " : "", big[i]->name, big[i]->verts);
        if (big.size() > 3) t += fmt::format(" (+ {} more)", big.size() - 3);
        return fmt::format("what she has on: {} - none is skinned to {} (a rigid outfit: her breasts cannot move with it)", t, bones.empty() ? std::string("a breast bone") : bones);
    }

    namespace {
    namespace Census {

        bool CopySeh(void* a_dst, const void* a_src, std::size_t a_n) {
            __try {
                std::memcpy(a_dst, a_src, a_n);
                return true;
            } __except (PpbDecal::NameSehFilter(GetExceptionCode())) {
                return false;
            }
        }
        template <class T>
        bool Rd(const void* a_base, std::size_t a_off, T& a_out) {
            if (!PpbDecal::PlausiblePtr(a_base)) return false;
            return CopySeh(&a_out, static_cast<const std::uint8_t*>(a_base) + a_off, sizeof(T));
        }

        bool CStrSeh(const char* a_p, char* a_out, std::size_t a_n) {
            if (!PpbDecal::PlausiblePtr(a_p) || a_n < 2) return false;
            __try {
                for (std::size_t i = 0; i + 1 < a_n; ++i) {
                    a_out[i] = a_p[i];
                    if (a_p[i] == '\0') return true;
                }
                a_out[a_n - 1] = '\0';
                return false;
            } __except (PpbDecal::NameSehFilter(GetExceptionCode())) {
                a_out[0] = '\0';
                return false;
            }
        }

        bool ClassOfVtSeh(std::uintptr_t a_vt, char* a_out, std::size_t a_n) {
            a_out[0] = '\0';
            if (!PpbDecal::PlausiblePtr(reinterpret_cast<const void*>(a_vt)) || a_n < 2) return false;
            __try {
                const std::uintptr_t col = *reinterpret_cast<const std::uintptr_t*>(a_vt - 8);
                if (!PpbDecal::PlausiblePtr(reinterpret_cast<const void*>(col))) return false;
                const std::uint32_t* c = reinterpret_cast<const std::uint32_t*>(col);
                if (c[0] != 1u) return false;
                const std::uintptr_t imageBase = col - c[5];
                const char*          s         = reinterpret_cast<const char*>(imageBase + c[3] + 0x10);
                if (s[0] == '.' && s[1] == '?' && s[2] == 'A' && (s[3] == 'V' || s[3] == 'U')) s += 4;
                std::size_t k = 0;
                while (k + 1 < a_n && s[k] && !(s[k] == '@' && s[k + 1] == '@')) {
                    a_out[k] = s[k];
                    ++k;
                }
                a_out[k] = '\0';
                return k > 0;
            } __except (PpbDecal::NameSehFilter(GetExceptionCode())) {
                a_out[0] = '\0';
                return false;
            }
        }
        std::string ClassOf(const void* a_obj) {
            std::uintptr_t vt = 0;
            char           buf[96];
            if (!Rd(a_obj, 0, vt) || !ClassOfVtSeh(vt, buf, sizeof buf)) return std::string("?");
            return std::string(buf);
        }

        std::string ModuleOf(const void* a_p) {
            HMODULE m = nullptr;
            if (!::GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, static_cast<LPCSTR>(a_p), &m) || !m)
                return std::string();
            char        buf[MAX_PATH]{};
            const DWORD n = ::GetModuleFileNameA(m, buf, MAX_PATH);
            std::string s(buf, n);
            const auto  k = s.find_last_of("\\/");
            return k == std::string::npos ? s : s.substr(k + 1);
        }

        bool BufferDescSeh(void* a_buf, D3D11_BUFFER_DESC* a_out, int* a_dim) {
            __try {
                auto*                    b   = static_cast<::ID3D11Buffer*>(a_buf);
                D3D11_RESOURCE_DIMENSION dim = D3D11_RESOURCE_DIMENSION_UNKNOWN;
                b->GetType(&dim);
                *a_dim = static_cast<int>(dim);
                if (dim != D3D11_RESOURCE_DIMENSION_BUFFER) return false;
                b->GetDesc(a_out);
                return true;
            } __except (PpbDecal::NameSehFilter(GetExceptionCode())) {
                return false;
            }
        }

        bool NameIs(const char* a_n, const char* a_want) {
            if (!a_n) return false;
            std::size_t ln = std::strlen(a_n), lw = std::strlen(a_want);
            while (ln && a_n[ln - 1] == ' ') --ln;
            while (lw && a_want[lw - 1] == ' ') --lw;
            return ln == lw && std::strncmp(a_n, a_want, ln) == 0;
        }
        std::string Hex(const void* a_p) { return fmt::format("0x{:X}", reinterpret_cast<std::uintptr_t>(a_p)); }
        constexpr const char* kSpine2 = "NPC Spine2 [Spn2]";
        constexpr const char* kBle    = "skyrimbonelimitfix.dll";

        struct LoadRec {
            std::uint64_t seq;
            std::uint32_t tid;
            std::uint8_t  onMain, rootOk, vbPart, rawPart, rdOk, vbGeo, rawGeo, pad;
            std::int32_t  shapes, skinned, verts, bones, spine2;
            char          path[160];
            char          shape[64];
        };
        constexpr int              kLoadRing = 256;
        SRWLOCK                    g_loadLock = SRWLOCK_INIT;
        LoadRec                    g_load[kLoadRing];
        int                        g_loadHead = 0, g_loadCount = 0;
        LoadRec                    g_drain[kLoadRing];
        std::atomic<std::uint64_t> g_callsMain{ 0 }, g_callsOther{ 0 }, g_bodyLoads{ 0 }, g_loadDropped{ 0 };
        std::atomic<int>           g_loadPending{ 0 };
        std::atomic<bool>          g_hookOn{ false };
        std::uint32_t              g_mainTid = 0;
        using PostCreateFn = void (*)(void*, const void*, const char*, void*, void*);
        PostCreateFn g_postCreate = nullptr;

        void LoadWalk(RE::NiAVObject* a_o, int a_depth, LoadRec& a_r, int& a_budget) {
            if (!a_o || a_depth > 16 || --a_budget < 0) return;
            if (auto* g = a_o->AsGeometry()) {
                ++a_r.shapes;
                auto&               gr = g->GetGeometryRuntimeData();
                RE::NiSkinInstance* si = gr.skinInstance.get();
                if (!si || g->GetType().get() != RE::BSGeometry::Type::kTriShape) return;
                ++a_r.skinned;
                const int vc = static_cast<int>(static_cast<RE::BSTriShape*>(g)->GetTrishapeRuntimeData().vertexCount);
                if (vc <= a_r.verts) return;
                a_r.verts   = vc;
                a_r.vbPart  = a_r.rawPart = a_r.rdOk = a_r.vbGeo = a_r.rawGeo = 0;
                a_r.bones   = -1;
                a_r.spine2  = -1;
                const char* nm = g->name.c_str();
                std::size_t k  = 0;
                if (nm)
                    for (; k + 1 < sizeof a_r.shape && nm[k]; ++k) a_r.shape[k] = nm[k];
                a_r.shape[k] = '\0';
                if (RE::NiSkinPartition* sp = si->skinPartition.get(); sp && sp->numPartitions > 0)
                    if (RE::BSGraphics::TriShape* bd = sp->partitions[0].buffData) {
                        a_r.vbPart  = bd->vertexBuffer ? 1 : 0;
                        a_r.rawPart = bd->rawVertexData ? 1 : 0;
                    }
                if (RE::BSGraphics::TriShape* rd = gr.rendererData) {
                    a_r.rdOk   = 1;
                    a_r.vbGeo  = rd->vertexBuffer ? 1 : 0;
                    a_r.rawGeo = rd->rawVertexData ? 1 : 0;
                }
                if (RE::NiSkinData* sd = si->skinData.get()) {
                    const std::uint32_t nb = sd->bones;
                    a_r.bones = static_cast<std::int32_t>(nb);
                    if (si->bones && nb <= 1024)
                        for (std::uint32_t b = 0; b < nb && a_r.spine2 < 0; ++b)
                            if (RE::NiAVObject* bn = si->bones[b])
                                if (NameIs(bn->name.c_str(), kSpine2)) a_r.spine2 = static_cast<std::int32_t>(b);
                }
                return;
            }
            if (auto* n = a_o->AsNode()) {
                auto& ch = n->GetChildren();
                for (std::uint32_t i = 0; i < ch.size(); ++i) LoadWalk(ch[i].get(), a_depth + 1, a_r, a_budget);
            }
        }

        bool LoadProbeSeh(const char* a_name, void* a_root, LoadRec* a_r) {
            __try {
                if (!PpbDecal::PlausiblePtr(a_name)) return false;
                std::size_t k = 0;
                for (; k + 1 < sizeof a_r->path && a_name[k]; ++k) a_r->path[k] = a_name[k];
                a_r->path[k] = '\0';
                bool body = false;
                for (std::size_t i = 0; i + 10 <= k && !body; ++i) body = _strnicmp(a_r->path + i, "femalebody", 10) == 0;
                if (!body) return false;
                RE::NiAVObject* root = PpbDecal::PlausiblePtr(a_root) ? *static_cast<RE::NiAVObject* const*>(a_root) : nullptr;
                a_r->rootOk          = PpbDecal::PlausiblePtr(root) ? 1 : 0;
                if (a_r->rootOk) {
                    int budget = 4096;
                    LoadWalk(root, 0, *a_r, budget);
                }
                return true;
            } __except (PpbDecal::NameSehFilter(GetExceptionCode())) {
                return false;
            }
        }

        void RecordLoad(const char* a_name, void* a_root) noexcept {
            const std::uint32_t tid    = ::GetCurrentThreadId();
            const bool          onMain = tid == g_mainTid;
            (onMain ? g_callsMain : g_callsOther).fetch_add(1, std::memory_order_relaxed);
            LoadRec r;
            std::memset(&r, 0, sizeof r);
            r.verts = -1;
            if (!LoadProbeSeh(a_name, a_root, &r)) return;
            r.tid    = tid;
            r.onMain = onMain ? 1 : 0;
            r.seq    = g_bodyLoads.fetch_add(1, std::memory_order_relaxed) + 1;
            ::AcquireSRWLockExclusive(&g_loadLock);
            if (g_loadCount < kLoadRing) {
                g_load[(g_loadHead + g_loadCount) % kLoadRing] = r;
                ++g_loadCount;
            } else
                g_loadDropped.fetch_add(1, std::memory_order_relaxed);
            ::ReleaseSRWLockExclusive(&g_loadLock);
            g_loadPending.store(1, std::memory_order_relaxed);
        }

        void PostCreateHook(void* a_this, const void* a_args, const char* a_name, void* a_root, void* a_type) noexcept {
            g_postCreate(a_this, a_args, a_name, a_root, a_type);
            RecordLoad(a_name, a_root);
        }

        std::atomic<bool> g_censusRec{ false };
        void PostCreateHookOwn(void* a_this, const void* a_args, const char* a_name, void* a_root, void* a_type) noexcept {
            g_postCreate(a_this, a_args, a_name, a_root, a_type);
            if (g_censusRec.load(std::memory_order_relaxed)) RecordLoad(a_name, a_root);
            PpbBreast::OwnSkin::OnPostCreate(a_name, a_root, a_args);
        }

        void DrainLoads() {
            if (g_loadPending.load(std::memory_order_relaxed) == 0) return;
            int n = 0;
            ::AcquireSRWLockExclusive(&g_loadLock);
            for (; n < g_loadCount; ++n) g_drain[n] = g_load[(g_loadHead + n) % kLoadRing];
            g_loadHead  = (g_loadHead + g_loadCount) % kLoadRing;
            g_loadCount = 0;
            g_loadPending.store(0, std::memory_order_relaxed);
            ::ReleaseSRWLockExclusive(&g_loadLock);
            for (int i = 0; i < n; ++i) {
                const LoadRec& r = g_drain[i];
                logger::info("SKINCENSUS LOAD (U3, TESProcessor::PostCreate) #{} '{}' on thread {} ({}) | its root {} | {} shape(s), {} skinned BSTriShape(s){} | "
                             "calls so far: {} on the main thread, {} on other threads, {} body file(s), {} not queued (the queue was full)",
                             r.seq, r.path, r.tid, r.onMain ? "the MAIN thread" : "NOT the main thread - a loader thread", r.rootOk ? "read" : "NOT readable",
                             r.shapes, r.skinned,
                             r.verts > 0 ? fmt::format(" | the largest '{}' {} vertices, NiSkinData {} bone(s), NPC Spine2 [Spn2] = skin bone {} | its vertex buffer "
                                                       "(GPU, partition 0): {} | its CPU copy (partition 0): {} | the geometry's own renderer data: {}",
                                                       r.shape, r.verts, r.bones, r.spine2 >= 0 ? std::to_string(r.spine2) : std::string("NOT FOUND"),
                                                       r.vbPart ? "ALREADY MADE" : "not made yet", r.rawPart ? "present" : "absent",
                                                       r.rdOk ? fmt::format("present (vertex buffer {}, CPU copy {})", r.vbGeo ? "made" : "not made",
                                                                            r.rawGeo ? "present" : "absent")
                                                              : std::string("none"))
                                         : std::string(),
                             g_callsMain.load(std::memory_order_relaxed), g_callsOther.load(std::memory_order_relaxed),
                             g_bodyLoads.load(std::memory_order_relaxed), g_loadDropped.load(std::memory_order_relaxed));
            }
        }

        struct Snap {
            const void*   geo{ nullptr };
            const void*   si{ nullptr };
            const void*   sd{ nullptr };
            const void*   sp{ nullptr };
            const void*   bd0{ nullptr };
            const void*   vb{ nullptr };
            const void*   raw{ nullptr };
            const void*   rd{ nullptr };
            const void*   rdVb{ nullptr };
            const void*   rdRaw{ nullptr };
            bool          sumOk{ false };
            int           src{ 0 };
            int           n{ 0 }, stride{ 0 }, sampled{ 0 };
            bool          half{ false };
            int           skinOff{ -1 }, wFmt{ 0 }, wFirst{ 1 }, idxMode{ 0 }, calOk{ 0 };
            std::uint64_t wSum{ 0 }, pSum{ 0 };
            std::string   name;
        };
        struct Known {
            const void* geo{ nullptr };
            const void* si{ nullptr };
            bool        body{ false };
        };
        struct Woman {
            const void*        root{ nullptr };
            std::uint64_t      pass{ 0 };
            std::vector<Snap>  shapes;
            std::vector<Known> known;
        };
        std::unordered_map<RE::FormID, Woman> g_w;
        bool                                  g_wasOn = false;
        std::chrono::steady_clock::time_point g_lastPass{};
        std::uint64_t                         g_pass = 0, g_receipts = 0, g_seen = 0;

        bool AdultWoman(RE::Actor* a_a) {
            if (!a_a || a_a->IsPlayerRef() || a_a->IsDisabled()) return false;
            auto* npc = a_a->GetActorBase();
            if (!npc || !npc->IsFemale()) return false;
            return !PpbApi::IsExcludedActor(a_a) && Restraint::Covers(a_a) && !GrabDiag::IsWerewolfActor(a_a);
        }

        struct Names {
            std::vector<const char*> nm;
            int                      nulls{ 0 }, bad{ 0 }, read{ 0 }, spine2{ -1 };
            bool                     ok{ false };
        };
        Names ReadNames(const void* a_si, int a_n) {
            Names r;
            const void* bones = nullptr;
            if (a_n <= 0 || a_n > 1024 || !Rd(a_si, 0x28, bones) || !PpbDecal::PlausiblePtr(bones) ||
                !ExtentReadable(bones, static_cast<std::size_t>(a_n) * sizeof(void*)))
                return r;
            std::vector<const RE::NiAVObject*> p(static_cast<std::size_t>(a_n), nullptr);
            if (!CopySeh(p.data(), bones, p.size() * sizeof(void*))) return r;
            r.ok = true;
            r.nm.assign(p.size(), nullptr);
            for (int b = 0; b < a_n; ++b) {
                if (!p[b]) { ++r.nulls; continue; }
                const char* s = PpbDecal::SafeNodeName(p[b]);
                if (!s) { ++r.bad; continue; }
                r.nm[b] = s;
                ++r.read;
                if (r.spine2 < 0 && NameIs(s, kSpine2)) r.spine2 = b;
            }
            return r;
        }

        void ReadSnap(RE::BSTriShape* a_g, const Snap* a_prev, Snap& s) {
            s.geo  = a_g;
            const char* nm = PpbDecal::SafeNodeName(a_g);
            s.name = nm ? nm : "?";
            auto& gr = a_g->GetGeometryRuntimeData();
            s.si = gr.skinInstance.get();
            s.rd = gr.rendererData;
            Rd(s.si, 0x10, s.sd);
            Rd(s.si, 0x18, s.sp);
            std::uint32_t np    = 0;
            const void*   parts = nullptr;
            if (Rd(s.sp, 0x10, np) && Rd(s.sp, 0x18, parts) && np > 0) Rd(parts, 0x48, s.bd0);
            Rd(s.bd0, 0x00, s.vb);
            Rd(s.bd0, 0x20, s.raw);
            Rd(s.rd, 0x00, s.rdVb);
            Rd(s.rd, 0x20, s.rdRaw);
            Mesh m;
            if (!Resolve(a_g, m)) return;
            s.n      = m.n;
            s.stride = m.stride;
            s.half   = m.half;
            s.src    = (m.data == s.raw) ? 1 : (m.data == s.rdRaw ? 2 : 3);
            if (a_prev && a_prev->si == s.si && a_prev->sp == s.sp && a_prev->raw == s.raw && a_prev->rdRaw == s.rdRaw && a_prev->stride == s.stride &&
                a_prev->n == s.n && a_prev->calOk > 0) {
                s.skinOff = a_prev->skinOff; s.wFmt = a_prev->wFmt; s.wFirst = a_prev->wFirst; s.idxMode = a_prev->idxMode; s.calOk = a_prev->calOk;
            } else {
                SkinCal c;
                const bool ok = CalibSkin(m, c);
                s.calOk = c.ok;
                if (ok) { s.skinOff = c.skinOff; s.wFmt = c.wFmt; s.wFirst = c.wFirst; s.idxMode = c.idxMode; }
                else s.calOk = -c.ok - 1;
            }
            const int     K    = m.n < 1024 ? m.n : 1024;
            const int     posB = m.half ? 6 : 12;
            std::uint64_t hw = 1469598103934665603ull, hp = 1469598103934665603ull;
            for (int k = 0; k < K; ++k) {
                const int           i = K > 1 ? static_cast<int>(static_cast<std::int64_t>(k) * (m.n - 1) / (K - 1)) : 0;
                const std::uint8_t* p = m.data + static_cast<std::size_t>(i) * m.stride;
                for (int b = 0; b < posB; ++b) { hp ^= p[b]; hp *= 1099511628211ull; }
                if (s.skinOff >= 0)
                    for (int b = 0; b < 12; ++b) { hw ^= p[s.skinOff + b]; hw *= 1099511628211ull; }
            }
            s.sampled = K;
            s.wSum    = hw;
            s.pSum    = hp;
            s.sumOk   = true;
        }

        std::string SharedWith(RE::FormID a_me, const void* Snap::*a_field, const void* a_p) {
            if (!a_p) return std::string("-");
            std::string t;
            int         n = 0;
            for (const auto& [id, w] : g_w) {
                if (id == a_me) continue;
                for (const auto& s : w.shapes)
                    if (s.*a_field == a_p) {
                        t += fmt::format("{}{:08X}", n++ ? ", " : "", id);
                        break;
                    }
            }
            return n ? fmt::format("ALSO on {} other woman/women: {}", n, t) : std::string("on no other woman PPB sees now");
        }

        struct BoneRead {
            bool  read{ false }, valid{ false };
            float R[9]{}, t[3]{}, s{ 0.f }, bc[3]{}, br{ 0.f }, extra[7]{};
            const void*   vertData{ nullptr };
            std::uint16_t verts{ 0 };
            std::string   why;
        };
        BoneRead ReadBone(const void* a_bd, int a_k, int a_stride) {
            BoneRead r;
            std::uint8_t b[0x70]{};
            if (!PpbDecal::PlausiblePtr(a_bd) || !CopySeh(b, static_cast<const std::uint8_t*>(a_bd) + static_cast<std::size_t>(a_k) * a_stride, a_stride)) {
                r.why = "unreadable";
                return r;
            }
            r.read = true;
            std::memcpy(r.R, b + 0x00, 36);
            std::memcpy(r.t, b + 0x24, 12);
            std::memcpy(&r.s, b + 0x30, 4);
            std::memcpy(r.bc, b + 0x34, 12);
            std::memcpy(&r.br, b + 0x40, 4);
            if (a_stride == 0x70) {
                std::memcpy(r.extra, b + 0x44, 28);
                std::memcpy(&r.vertData, b + 0x60, 8);
                std::memcpy(&r.verts, b + 0x68, 2);
            } else {
                std::memcpy(&r.vertData, b + 0x48, 8);
                std::memcpy(&r.verts, b + 0x50, 2);
            }
            bool fin = std::isfinite(r.s);
            for (float v : r.R) fin = fin && std::isfinite(v);
            for (float v : r.t) fin = fin && std::isfinite(v);
            if (!fin) { r.why = "a number in it is not a number"; return r; }
            float orth = 0.f;
            for (int i = 0; i < 3; ++i)
                for (int j = 0; j < 3; ++j) {
                    const float d = r.R[3 * i] * r.R[3 * j] + r.R[3 * i + 1] * r.R[3 * j + 1] + r.R[3 * i + 2] * r.R[3 * j + 2];
                    orth          = (std::max)(orth, std::fabs(d - (i == j ? 1.f : 0.f)));
                }
            const float det = r.R[0] * (r.R[4] * r.R[8] - r.R[5] * r.R[7]) - r.R[1] * (r.R[3] * r.R[8] - r.R[5] * r.R[6]) + r.R[2] * (r.R[3] * r.R[7] - r.R[4] * r.R[6]);
            if (!(orth <= 1e-3f)) r.why = fmt::format("not orthonormal (off {:.3g})", orth);
            else if (!(det > 0.f)) r.why = "a reflection";
            else if (!(r.s >= 0.01f && r.s <= 100.f)) r.why = fmt::format("scale {:.4g}", r.s);
            else if (!(std::fabs(r.t[0]) < 1000.f && std::fabs(r.t[1]) < 1000.f && std::fabs(r.t[2]) < 1000.f)) r.why = "a translation beyond 1,000 u";
            else { r.valid = true; r.why = "valid"; }
            return r;
        }
        std::string BoneText(const BoneRead& r, bool a_full) {
            if (!r.read) return std::string("unreadable");

            float inv[3]{};
            if (r.valid)
                for (int i = 0; i < 3; ++i) inv[i] = -(r.R[i] * r.t[0] + r.R[3 + i] * r.t[1] + r.R[6 + i] * r.t[2]) / r.s;
            if (!a_full)
                return fmt::format("t ({:+.4f} {:+.4f} {:+.4f}) s {:.4g} {}", r.t[0], r.t[1], r.t[2], r.s, r.valid ? "ok" : fmt::format("BAD ({})", r.why));
            return fmt::format("rot [{:+.6f} {:+.6f} {:+.6f} | {:+.6f} {:+.6f} {:+.6f} | {:+.6f} {:+.6f} {:+.6f}] t ({:+.4f} {:+.4f} {:+.4f}) s {:.6g} | bound c "
                               "({:+.4f} {:+.4f} {:+.4f}) r {:.4f} | boneVertData {} verts {} | {}{}",
                               r.R[0], r.R[1], r.R[2], r.R[3], r.R[4], r.R[5], r.R[6], r.R[7], r.R[8], r.t[0], r.t[1], r.t[2], r.s, r.bc[0], r.bc[1], r.bc[2], r.br,
                               Hex(r.vertData), r.verts, r.valid ? "VALID" : fmt::format("INVALID ({})", r.why),
                               r.valid ? fmt::format(" | its inverse (the bone in skin space) t ({:+.4f} {:+.4f} {:+.4f})", inv[0], inv[1], inv[2]) : std::string());
        }

        const char* UsageName(std::uint32_t a_u) {
            switch (a_u) {
            case 0: return "DEFAULT (GPU read/write; the CPU updates it with UpdateSubresource)";
            case 1: return "IMMUTABLE (never changed after it was made)";
            case 2: return "DYNAMIC (the CPU writes it with Map)";
            case 3: return "STAGING";
            default: return "?";
            }
        }
        std::string BufferText(const void* a_vb, int a_stride) {
            if (!a_vb) return std::string("none");
            if (!PpbDecal::PlausiblePtr(a_vb)) return fmt::format("{} (not a plausible pointer - not called)", Hex(a_vb));
            std::uintptr_t vt = 0;
            if (!Rd(a_vb, 0, vt) || !ExtentReadable(reinterpret_cast<const void*>(vt), 11 * sizeof(void*)))
                return fmt::format("{} (its vtable is not readable - not called)", Hex(a_vb));
            const std::string mod = ModuleOf(reinterpret_cast<const void*>(vt));
            if (mod.empty()) return fmt::format("{} (its vtable 0x{:X} lies in no loaded module - not called)", Hex(a_vb), vt);
            D3D11_BUFFER_DESC d{};
            int               dim = -1;
            if (!BufferDescSeh(const_cast<void*>(a_vb), &d, &dim))
                return fmt::format("{} [{} vtable] - GetType said {} (1 = a buffer){}", Hex(a_vb), mod, dim, dim == 1 ? ", GetDesc faulted" : " - GetDesc not called");
            const std::uint32_t cpu = d.CPUAccessFlags;
            return fmt::format("{} [{} vtable]: Usage {} = {} | CPUAccessFlags 0x{:X} ({}) | ByteWidth {} B{} | BindFlags 0x{:X}{} | MiscFlags 0x{:X} | "
                               "StructureByteStride {}",
                               Hex(a_vb), mod, static_cast<std::uint32_t>(d.Usage), UsageName(static_cast<std::uint32_t>(d.Usage)), cpu,
                               cpu == 0 ? "none" : ((cpu & D3D11_CPU_ACCESS_WRITE) && (cpu & D3D11_CPU_ACCESS_READ) ? "WRITE + READ" : ((cpu & D3D11_CPU_ACCESS_WRITE) ? "WRITE" : "READ")),
                               d.ByteWidth, a_stride > 0 ? fmt::format(" (= {:.2f} x the stride {})", static_cast<double>(d.ByteWidth) / a_stride, a_stride) : std::string(),
                               d.BindFlags, (d.BindFlags & D3D11_BIND_VERTEX_BUFFER) ? " (VERTEX_BUFFER)" : "", d.MiscFlags, d.StructureByteStride);
        }

        void Receipt(RE::Actor* a_a, RE::BSTriShape* a_g, const Snap& s, const char* a_why, const std::string& a_detail, int a_k, int a_of) {
            ++g_receipts;
            const RE::FormID id   = a_a->GetFormID();
            const char*      an   = a_a->GetName();
            const std::string who = fmt::format("SKINCENSUS {:08X} '{}' shape '{}'", id, an ? an : "", s.name);
            auto* npc  = a_a->GetActorBase();
            auto* race = npc ? npc->GetRace() : nullptr;
            const char* par = a_g->parent ? PpbDecal::SafeNodeName(a_g->parent) : nullptr;
            const bool  ble = ::GetModuleHandleA(kBle) != nullptr;
            const int   vc  = static_cast<int>(a_g->GetTrishapeRuntimeData().vertexCount);
            std::uint32_t spvc = 0, np = 0;
            const void*   parts = nullptr;
            Rd(s.sp, 0x20, spvc);
            Rd(s.sp, 0x10, np);
            Rd(s.sp, 0x18, parts);
            logger::info("{} (#{} of {} body shape(s) on her) - {}{} | class {}, under '{}' | {} vertices (its skin partition says {}) | skin instance {} {}, "
                         "NiSkinData {}, NiSkinPartition {} | base {:08X}, race {:08X} | Bone Limit Extender ({}) {}",
                         who, a_k + 1, a_of, a_why, a_detail.empty() ? std::string() : fmt::format(" ({})", a_detail), ClassOf(a_g), par ? par : "?", vc, spvc,
                         ClassOf(s.si), Hex(s.si), Hex(s.sd), Hex(s.sp), npc ? npc->GetFormID() : 0u, race ? race->GetFormID() : 0u, kBle,
                         ble ? "LOADED" : "NOT loaded");

            std::uint8_t ib[0x68]{};
            const bool   ibOk = PpbDecal::PlausiblePtr(s.si) && CopySeh(ib, s.si, sizeof ib);
            std::uint32_t frameID = 0, numM = 0, numR = 0, alloc = 0, nb = 0;
            const void *  rootP = nullptr, *bwt = nullptr, *bm = nullptr, *pbm = nullptr, *s2w = nullptr, *boneData = nullptr;
            if (ibOk) {
                std::memcpy(&rootP, ib + 0x20, 8); std::memcpy(&bwt, ib + 0x30, 8); std::memcpy(&frameID, ib + 0x38, 4);
                std::memcpy(&numM, ib + 0x3C, 4); std::memcpy(&numR, ib + 0x40, 4); std::memcpy(&alloc, ib + 0x44, 4);
                std::memcpy(&bm, ib + 0x48, 8); std::memcpy(&pbm, ib + 0x50, 8); std::memcpy(&s2w, ib + 0x58, 8);
            }
            Rd(s.sd, 0x58, nb);
            Rd(s.sd, 0x50, boneData);
            const int maxG  = MaxPaletteBone(static_cast<RE::NiSkinPartition*>(const_cast<void*>(s.sp)));
            int       nameN = static_cast<int>(nb);
            if (numM > 0 && numM < nb) nameN = static_cast<int>(numM);
            const Names names = ReadNames(s.si, nameN);
            const char* rootN = rootP ? PpbDecal::SafeNodeName(static_cast<const RE::NiAVObject*>(rootP)) : nullptr;
            if (!ibOk) logger::warn("{} SIZES skipped: the skin instance {} is not readable", who, Hex(s.si));
            else
                logger::info("{} SIZES (U2): NiSkinData bones {} | the skin instance: numMatrices {} numRegisters {} allocatedSize {}{} frameID {} | rootParent '{}' | "
                             "bone names read {} of {} ({} null, {} unreadable){} | palette max bone {} | boneMatrices {} prevBoneMatrices {} boneWorldTransforms {} "
                             "skinToWorldWorldToSkin {}",
                             who, nb, numM, numR, alloc, numM ? fmt::format(" ({:.2f} B per matrix)", static_cast<double>(alloc) / numM) : std::string(), frameID,
                             rootN ? rootN : "?", names.read, nameN, names.nulls, names.bad, names.ok ? std::string() : std::string(" - the bone list NOT readable"),
                             maxG, Hex(bm), Hex(pbm), Hex(bwt), Hex(s2w));

            if (np == 0 || np > 255 || !PpbDecal::PlausiblePtr(parts) || !ExtentReadable(parts, static_cast<std::size_t>(np) * 0x50)) {
                logger::warn("{} PARTITIONS skipped: {} partition(s) at {} - not a readable list", who, np, Hex(parts));
            } else {
                std::string bonesEach, bpv, vertsEach, trisEach;
                bool        oneBuf = true;
                const void* buf0   = nullptr;
                for (std::uint32_t i = 0; i < np; ++i) {
                    std::uint8_t pb[0x50]{};
                    if (!CopySeh(pb, static_cast<const std::uint8_t*>(parts) + static_cast<std::size_t>(i) * 0x50, sizeof pb)) { bonesEach += " ?"; continue; }
                    std::uint16_t nv = 0, nt = 0, nbn = 0, bpvx = 0;
                    const void*   bdi = nullptr;
                    std::memcpy(&nv, pb + 0x38, 2); std::memcpy(&nt, pb + 0x3A, 2); std::memcpy(&nbn, pb + 0x3C, 2); std::memcpy(&bpvx, pb + 0x40, 2);
                    std::memcpy(&bdi, pb + 0x48, 8);
                    if (i == 0) buf0 = bdi;
                    else if (bdi != buf0) oneBuf = false;
                    bonesEach += fmt::format("{}{}", i ? " " : "", nbn);
                    bpv       += fmt::format("{}{}", i ? " " : "", bpvx);
                    vertsEach += fmt::format("{}{}", i ? " " : "", nv);
                    trisEach  += fmt::format("{}{}", i ? " " : "", nt);
                }
                logger::info("{} PARTITIONS: {} - bones each [{}] - bones per vertex [{}] - vertices each [{}] - triangles each [{}] | the partition's vertexCount {} | "
                             "one buffData for every partition: {} ({})",
                             who, np, bonesEach, bpv, vertsEach, trisEach, spvc, oneBuf ? "yes" : "NO", Hex(buf0));
            }

            logger::info("{} SHARED: NiSkinData {} {} | NiSkinPartition {} {} | partition 0's buffData {} {} | its vertex buffer {} {}", who, Hex(s.sd),
                         SharedWith(id, &Snap::sd, s.sd), Hex(s.sp), SharedWith(id, &Snap::sp, s.sp), Hex(s.bd0), SharedWith(id, &Snap::bd0, s.bd0), Hex(s.vb),
                         SharedWith(id, &Snap::vb, s.vb));

            std::uint64_t desc0 = 0;
            Rd(s.bd0, 0x10, desc0);
            logger::info("{} GPU (U4): partition 0's vertex buffer {} | the geometry's own renderer data {}: vertex buffer {} | CPU copies: partition 0 {}, "
                         "the geometry's {}",
                         who, BufferText(s.vb, desc0 ? static_cast<int>((desc0 & 0xF) * 4) : s.stride), Hex(s.rd),
                         s.rdVb == s.vb ? std::string("= the partition's") : BufferText(s.rdVb, s.stride), Hex(s.raw), Hex(s.rdRaw));

            {
                auto&              gr2  = a_g->GetGeometryRuntimeData();
                std::uint64_t      gd   = 0;
                std::memcpy(&gd, &gr2.vertexDesc, 8);
                const auto         dflag = [](std::uint64_t d) { return static_cast<unsigned>((d >> 44) & 0xFFF); };
                const auto         dskin = [](std::uint64_t d) { return static_cast<unsigned>((d >> (4 * 6 + 2)) & 0x3C); };
                std::string        idxTest;
                Mesh               m;
                if (s.sumOk && s.skinOff >= 0 && Resolve(a_g, m)) {

                    std::vector<std::uint8_t> vpart(static_cast<std::size_t>(m.n), 0);
                    std::vector<std::uint16_t> pbn;
                    if (np > 0 && np <= 255 && ExtentReadable(parts, static_cast<std::size_t>(np) * 0x50))
                        for (std::uint32_t i = 0; i < np; ++i) {
                            std::uint8_t pb[0x50]{};
                            if (!CopySeh(pb, static_cast<const std::uint8_t*>(parts) + static_cast<std::size_t>(i) * 0x50, sizeof pb)) { pbn.push_back(0); continue; }
                            std::uint16_t nv = 0, nbn = 0;
                            const std::uint16_t* vmap = nullptr;
                            std::memcpy(&nv, pb + 0x38, 2); std::memcpy(&nbn, pb + 0x3C, 2); std::memcpy(&vmap, pb + 0x18, 8);
                            pbn.push_back(nbn);
                            if (np > 1 && vmap && ExtentReadable(vmap, static_cast<std::size_t>(nv) * 2))
                                for (int j = 0; j < nv; ++j)
                                    if (vmap[j] < m.n) vpart[vmap[j]] = static_cast<std::uint8_t>(i);
                        }
                    const int K = m.n < 256 ? m.n : 256;
                    int       gOk = 0, lOk = 0;
                    for (int k = 0; k < K; ++k) {
                        const int           i  = K > 1 ? static_cast<int>(static_cast<std::int64_t>(k) * (m.n - 1) / (K - 1)) : 0;
                        const std::uint8_t* p  = m.data + static_cast<std::size_t>(i) * m.stride + s.skinOff;
                        const std::uint8_t* wp = s.wFirst ? p : p + 4;
                        const std::uint8_t* ip = s.wFirst ? p + 8 : p;
                        bool g = true, l = true;
                        for (int q = 0; q < 4; ++q) {
                            if (!(ReadW(wp, q, s.wFmt) > 0.f)) continue;
                            const int v = ip[q];
                            if (!(v < nameN && names.ok && names.nm[v])) g = false;
                            if (!(vpart[i] < pbn.size() && v < pbn[vpart[i]])) l = false;
                        }
                        gOk += g;
                        lOk += l;
                    }
                    idxTest = fmt::format(" | the index test on {} spread vertices (indices with weight): valid as WHOLE-MESH bone numbers {}, as PARTITION-LOCAL {}", K,
                                          gOk, lOk);
                }
                logger::info("{} LAYOUT: read from {} - {} vertices x stride {} B ({} positions) | partition 0's vertexDesc 0x{:016X} ((desc & 0xF) x 4 = {} B, flags "
                             "0x{:03X}, skinning at +{}) | the geometry's vertexDesc 0x{:016X} (flags 0x{:03X}, skinning at +{}) | calibrated on 32 vertices: {}{} | "
                             "checksums of {} sampled vertices: weights 0x{:016X}, positions 0x{:016X}",
                             who, s.src == 1 ? "the skin partition's CPU copy" : (s.src == 2 ? "the geometry's CPU copy" : (s.src == 3 ? "another buffer" : "NOTHING (not readable)")),
                             s.n, s.stride, s.half ? "half" : "full", desc0, (desc0 & 0xF) * 4, dflag(desc0), dskin(desc0), gd, dflag(gd), dskin(gd),
                             s.calOk > 0 ? fmt::format("weights at +{} ({}), indices at +{} - {} bone numbers ({}/32)", s.skinOff + (s.wFirst ? 0 : 4),
                                                       s.wFmt == 0 ? "half floats" : "unorm16", s.skinOff + (s.wFirst ? 8 : 0),
                                                       s.idxMode == 0 ? "WHOLE-MESH" : "PARTITION-LOCAL", s.calOk)
                                         : fmt::format("the skin block did NOT calibrate ({}/32)", s.calOk < 0 ? -s.calOk - 1 : 0),
                             idxTest, s.sampled, s.wSum, s.pSum);
            }

            {
                const void*   ex  = nullptr;
                std::uint16_t nex = 0;
                std::string   names2, shape;
                if (Rd(a_g, 0x20, ex) && Rd(a_g, 0x28, nex) && nex > 0 && nex <= 256 && PpbDecal::PlausiblePtr(ex) &&
                    ExtentReadable(ex, static_cast<std::size_t>(nex) * sizeof(void*))) {
                    for (std::uint16_t i = 0; i < nex; ++i) {
                        const void* e = nullptr;
                        const char* np2 = nullptr;
                        char        nm2[64];
                        if (!Rd(ex, static_cast<std::size_t>(i) * 8, e) || !e) continue;
                        if (!Rd(e, 0x10, np2) || !CStrSeh(np2, nm2, sizeof nm2)) std::snprintf(nm2, sizeof nm2, "?");
                        names2 += fmt::format("{}{} [{}]", i ? ", " : "", nm2, ClassOf(e));
                        if (std::strcmp(nm2, "SHAPEDATA") == 0) {

                            std::uint32_t w18 = 0, w20 = 0;
                            Rd(e, 0x18, w18);
                            Rd(e, 0x20, w20);
                            const std::uint64_t want = static_cast<std::uint64_t>(s.n) * static_cast<std::uint64_t>(s.stride);
                            shape = fmt::format("PRESENT [{}] {} - the size word: +0x20 {} / +0x18 {} (n x stride = {}: {})", ClassOf(e), Hex(e), w20, w18, want,
                                                w20 == want ? "+0x20 = the size, +0x18 = the data pointer (SKSE64's layout)"
                                                            : (w18 == want ? "+0x18 = the size" : "NEITHER equals it - its size is not proven"));
                        }
                    }
                }
                logger::info("{} SKEE (U5): SHAPEDATA {} | extra data on the shape: {} [{}]", who, shape.empty() ? std::string("absent") : shape, nex,
                             names2.empty() ? std::string("none") : names2);
            }

            {
                const bool e70 = PpbDecal::PlausiblePtr(boneData) && nb > 0 && nb <= 1024 && ExtentReadable(boneData, static_cast<std::size_t>(nb) * 0x70);
                const bool e58 = PpbDecal::PlausiblePtr(boneData) && nb > 0 && nb <= 1024 && ExtentReadable(boneData, static_cast<std::size_t>(nb) * 0x58);
                int        v70 = 0, v58 = 0;
                if (PpbDecal::PlausiblePtr(boneData) && nb > 0 && nb <= 1024)
                    for (std::uint32_t k = 0; k < nb; ++k) {
                        v70 += ReadBone(boneData, static_cast<int>(k), 0x70).valid;
                        v58 += ReadBone(boneData, static_cast<int>(k), 0x58).valid;
                    }
                float rp[13]{};
                const bool rpOk = PpbDecal::PlausiblePtr(s.sd) && CopySeh(rp, static_cast<const std::uint8_t*>(s.sd) + 0x18, sizeof rp);
                logger::info("{} BIND (U1): {} = skin bone {} of {} | boneData {} readable for {} x 0x70: {}, x 0x58: {} | every bone's skinToBone VALID (finite, "
                             "orthonormal within 1e-3, not a reflection, scale 0.01..100, |t| < 1,000 u): stride 0x70 {} of {}, stride 0x58 {} of {} | rootParentToSkin "
                             "{}",
                             who, kSpine2, names.spine2 >= 0 ? std::to_string(names.spine2) : std::string("NOT FOUND"), nb, Hex(boneData), nb, e70 ? "yes" : "NO", e58 ? "yes" : "NO",
                             v70, nb, v58, nb,
                             rpOk ? fmt::format("t ({:+.4f} {:+.4f} {:+.4f}) s {:.6g} rot [{:+.5f} {:+.5f} {:+.5f} | {:+.5f} {:+.5f} {:+.5f} | {:+.5f} {:+.5f} {:+.5f}]", rp[9],
                                                rp[10], rp[11], rp[12], rp[0], rp[1], rp[2], rp[3], rp[4], rp[5], rp[6], rp[7], rp[8])
                                  : std::string("not readable"));
                if (names.spine2 >= 0) {
                    const BoneRead a = ReadBone(boneData, names.spine2, 0x70);
                    const BoneRead b = ReadBone(boneData, names.spine2, 0x58);
                    logger::info("{} BIND Spine2 @0x70 (VR headers): {} | the VR-only 0x1C bytes @0x44 as floats [{:.6g} {:.6g} {:.6g} {:.6g} {:.6g} {:.6g} {:.6g}] | "
                                 "THE BODY FILES ON DISK (GT 'Softbody' bone 9, 3BA '3BA' bone 22): rot [+1 0 0 | 0 +0.991033 -0.133615 | 0 +0.133615 +0.991033] "
                                 "t (-0.0001 +18.0708 -89.6381) s 1, bound c (+0.0001 +3.2259 +8.0617) r 16.8027, its inverse t (0 -5.9318 +91.2489) = kSpine2BindZ 91.2488",
                                 who, BoneText(a, true), a.extra[0], a.extra[1], a.extra[2], a.extra[3], a.extra[4], a.extra[5], a.extra[6]);
                    logger::info("{} BIND Spine2 @0x58 (CommonLibVR 4.14.0): {}", who, BoneText(b, true));
                }
                for (int k = 0; k < 4 && k < static_cast<int>(nb); ++k) {
                    const char* bn = (names.ok && k < static_cast<int>(names.nm.size())) ? names.nm[k] : nullptr;
                    logger::info("{} BIND bone {} '{}' @0x70: {} || @0x58: {}", who, k, bn ? bn : "?", BoneText(ReadBone(boneData, k, 0x70), true),
                                 BoneText(ReadBone(boneData, k, 0x58), true));
                }
            }
        }

        void On() {
            g_wasOn    = true;
            g_lastPass = {};
            g_pass = g_receipts = g_seen = 0;
            g_w.clear();
            logger::info("SKINCENSUS ON (sbOwnSkinCensus 1 - route C stage 0, READ ONLY: nothing of the game is written): every adult woman on a PPB skeleton (never "
                         "the player, a child, a mannequin, a werewolf) - one receipt per BODY shape (drawn, skinned, Skin Tint, skinned to {}) at first sight, on a 3D "
                         "rebuild, on a new body shape, and when its skin pointers or its sampled weight / position checksums change (checked about once a second while "
                         "the key is 1) | Bone Limit Extender ({}) {} | the load probe (PPB.ini [Diagnostics] bSkinCensusHook) {} | NiSkinData::BoneData: CommonLibVR "
                         "4.14.0 says 0x58 bytes, the VR headers (ng-vr, MinLL 4.39.5) 0x70 - the BIND lines read both",
                         kSpine2, kBle, ::GetModuleHandleA(kBle) ? "LOADED" : "NOT loaded",
                         g_hookOn.load(std::memory_order_relaxed)
                             ? fmt::format("INSTALLED ({} call(s) so far, {} body file(s))", g_callsMain.load(std::memory_order_relaxed) + g_callsOther.load(std::memory_order_relaxed),
                                           g_bodyLoads.load(std::memory_order_relaxed))
                             : std::string("not installed"));
        }
        void Off() {
            logger::info("SKINCENSUS OFF (sbOwnSkinCensus 0): {} receipt(s) in {} pass(es), {} woman / women seen - its keep cleared (a key 1 again starts at first sight)",
                         g_receipts, g_pass, g_seen);
            g_wasOn = false;
            g_w.clear();
        }

        void Pass() {
            ++g_pass;
            auto* pl = RE::ProcessLists::GetSingleton();
            if (!pl) return;
            for (auto& h : pl->highActorHandles) {
                auto  ap = h.get();
                auto* a  = ap.get();
                if (!AdultWoman(a)) continue;
                RE::NiAVObject* root = a->Get3D(false);
                if (!root) continue;
                const RE::FormID id     = a->GetFormID();
                const bool       first  = !g_w.contains(id);
                Woman&           w      = g_w[id];
                const bool       rebuilt = !first && w.root != root;
                if (first) ++g_seen;
                if (rebuilt) w.known.clear();

                std::vector<RE::BSTriShape*> cands;
                Walk(root, nullptr, 0, [&](RE::NiAVObject* o) {
                    auto* g = o->AsGeometry();
                    if (!g || g->GetType().get() != RE::BSGeometry::Type::kTriShape || !Drawn(g)) return;
                    if (IsOverlayName(PpbDecal::SafeNodeName(g))) return;
                    auto* si = g->GetGeometryRuntimeData().skinInstance.get();
                    if (!si || !si->skinPartition || !si->bones || !IsSkinTint(g)) return;
                    cands.push_back(static_cast<RE::BSTriShape*>(g));
                });
                std::erase_if(w.known, [&](const Known& k) { return std::find(cands.begin(), cands.end(), k.geo) == cands.end(); });
                std::vector<RE::BSTriShape*> bodies;
                for (auto* g : cands) {
                    const void* si = g->GetGeometryRuntimeData().skinInstance.get();
                    auto        it = std::find_if(w.known.begin(), w.known.end(), [&](const Known& k) { return k.geo == g && k.si == si; });
                    if (it == w.known.end()) {
                        const void*   sd = nullptr;
                        std::uint32_t nb = 0, nm = 0;
                        Rd(si, 0x10, sd);
                        Rd(sd, 0x58, nb);
                        Rd(si, 0x3C, nm);
                        int n = static_cast<int>(nb);
                        if (nm > 0 && nm < nb) n = static_cast<int>(nm);
                        w.known.push_back({ g, si, ReadNames(si, n).spine2 >= 0 });
                        it = w.known.end() - 1;
                    }
                    if (it->body) bodies.push_back(g);
                }
                const std::vector<Snap> old = std::move(w.shapes);
                w.shapes.clear();
                std::vector<Snap> now;
                now.reserve(bodies.size());
                for (std::size_t k = 0; k < bodies.size(); ++k) {
                    auto*       g    = bodies[k];
                    const Snap* prev = nullptr;
                    if (!first && !rebuilt)
                        for (const auto& p : old)
                            if (p.geo == g) { prev = &p; break; }
                    Snap s;
                    ReadSnap(g, prev, s);
                    std::string why, detail;
                    if (first) why = "first sight";
                    else if (rebuilt) why = fmt::format("a 3D REBUILD (her 3D root {} -> {})", Hex(w.root), Hex(root));
                    else if (!prev) why = "a NEW body shape on her (an outfit change?)";
                    else {
                        auto ptr = [&](const char* a_n, const void* a_o, const void* a_c) {
                            if (a_o != a_c) detail += fmt::format("{}{} {} -> {}", detail.empty() ? "" : ", ", a_n, Hex(a_o), Hex(a_c));
                        };
                        ptr("skin instance", prev->si, s.si); ptr("NiSkinData", prev->sd, s.sd); ptr("NiSkinPartition", prev->sp, s.sp);
                        ptr("partition 0's buffData", prev->bd0, s.bd0); ptr("its vertex buffer", prev->vb, s.vb); ptr("its CPU copy", prev->raw, s.raw);
                        ptr("the geometry's renderer data", prev->rd, s.rd); ptr("its vertex buffer", prev->rdVb, s.rdVb); ptr("its CPU copy", prev->rdRaw, s.rdRaw);
                        if (!detail.empty()) why = "her skin POINTERS changed";
                        else if (s.sumOk && prev->sumOk && s.wSum != prev->wSum) { why = "her sampled WEIGHTS changed"; detail = fmt::format("0x{:016X} -> 0x{:016X}", prev->wSum, s.wSum); }
                        else if (s.sumOk && prev->sumOk && s.pSum != prev->pSum) {
                            why    = "her sampled POSITIONS changed (a morph: the same partition rewritten)";
                            detail = fmt::format("0x{:016X} -> 0x{:016X}; weights 0x{:016X} unchanged", prev->pSum, s.pSum, s.wSum);
                        } else if (s.sumOk != prev->sumOk) { why = s.sumOk ? "her buffer became readable" : "her buffer is NOT readable now"; }
                    }
                    now.push_back(std::move(s));
                    if (!why.empty())
                        Receipt(a, g, now.back(), why.c_str(), detail, static_cast<int>(k), static_cast<int>(bodies.size()));
                }
                w.root   = root;
                w.pass   = g_pass;
                w.shapes = std::move(now);
            }
            std::erase_if(g_w, [](const auto& kv) { return kv.second.pass != g_pass; });
        }

    }
    }  // namespace

    void CensusFrame() {
        if (Census::g_hookOn.load(std::memory_order_relaxed)) Census::DrainLoads();
        if (!ObjectHold::SbOwnSkinCensusOn()) {
            if (Census::g_wasOn) Census::Off();
            return;
        }
        if (!Census::g_wasOn) Census::On();
        const auto now = std::chrono::steady_clock::now();
        if (Census::g_lastPass.time_since_epoch().count() != 0 && now - Census::g_lastPass < std::chrono::milliseconds(1000)) return;
        Census::g_lastPass = now;
        Census::Pass();
    }

    void InstallCensusHook() { InstallLoadHook(true, false, nullptr); }

    bool InstallLoadHook(bool a_census, bool a_ownSkin, std::string* a_slot) {
        static bool s_done = false;
        if (s_done) return Census::g_hookOn.load(std::memory_order_relaxed);
        s_done = true;
        if (!a_census && !a_ownSkin) return false;
        constexpr std::size_t    kSlot   = 1;
        constexpr std::uintptr_t kVtRva  = 0x15B1220;
        constexpr std::uintptr_t kGameFn = 0x191580;
        const std::uintptr_t     base    = REL::Module::get().base();
        REL::Relocation<std::uintptr_t> vt{ RE::VTABLE_TESModelDB____TESProcessor[0] };
        char cls[96];
        const bool clsOk = Census::ClassOfVtSeh(vt.address(), cls, sizeof cls);

        const std::string_view cn(cls);
        if (vt.address() != base + kVtRva || !clsOk || cn.rfind("TESProcessor@", 0) != 0 || cn.size() < 11 || cn.substr(cn.size() - 11) != "@TESModelDB") {
            logger::warn("SKINCENSUS HOOK: NOT INSTALLED - the vtable at module+0x{:X} names '{}' (expected TESProcessor@...@TESModelDB) - PPB.ini [Diagnostics] "
                         "bSkinCensusHook=1 asked for it; no game byte changed",
                         vt.address() - base, clsOk ? cls : "unreadable");
            if (a_slot) *a_slot = "NOT INSTALLED (the vtable is not TESProcessor's)";
            return false;
        }

        std::uintptr_t cur = 0;
        if (!Census::Rd(reinterpret_cast<const void*>(vt.address()), kSlot * sizeof(void*), cur) || !cur) {
            logger::warn("SKINCENSUS HOOK: NOT INSTALLED - slot 1 of the TESProcessor vtable is not readable; no game byte changed");
            if (a_slot) *a_slot = "NOT INSTALLED (slot 1 not readable)";
            return false;
        }
        const std::string mod = Census::ModuleOf(reinterpret_cast<const void*>(cur));
        if (mod.empty()) {
            logger::warn("SKINCENSUS HOOK: NOT INSTALLED - slot 1 of the TESProcessor vtable holds 0x{:X}, inside no loaded module; no game byte changed", cur);
            if (a_slot) *a_slot = "NOT INSTALLED (slot 1 in no module)";
            return false;
        }
        Census::g_mainTid    = ::GetCurrentThreadId();
        Census::g_postCreate = reinterpret_cast<Census::PostCreateFn>(cur);
        Census::g_censusRec.store(a_census, std::memory_order_relaxed);
        const std::uintptr_t prev = vt.write_vfunc(kSlot, a_ownSkin ? reinterpret_cast<std::uintptr_t>(&Census::PostCreateHookOwn)
                                                                    : reinterpret_cast<std::uintptr_t>(&Census::PostCreateHook));
        if (prev != cur) Census::g_postCreate = reinterpret_cast<Census::PostCreateFn>(prev);
        Census::g_hookOn.store(true, std::memory_order_relaxed);
        logger::info("SKINCENSUS HOOK: INSTALLED - TESModelDB::TESProcessor::PostCreate (vtable module+0x{:X} '{}', slot 1) held 0x{:X} [{}]: {}{} | its body calls "
                     "that FIRST, then records only (the thread vs the main thread {}; for a model name with 'femalebody' in it: the name, its largest skinned shape, "
                     "whether its vertex buffer exists yet) into a {}-entry queue - written as SKINCENSUS LOAD lines by PPB's frame callback | PPB.ini [Diagnostics] "
                     "bSkinCensusHook=1 (read once, here)",
                     kVtRva, cls, cur, mod,
                     cur == base + kGameFn ? "the game's own function (module+0x191580)" : "NOT the game's function - another plugin hooked this slot first: PPB chains on top",
                     prev != cur ? fmt::format(" (!! the write replaced 0x{:X}: the forward goes there)", prev) : std::string(), Census::g_mainTid, Census::kLoadRing);
        if (a_ownSkin)
            logger::info("SKINCENSUS HOOK: (2026-12-05, B73 step 1) the same ONE detour carries PPB's OWN BREAST BONES (sbOwnSkin; with PPB's breast off: GT Softbody's bones from the player's own GT "
                         "skeleton alone - the OWNSKIN lines say which): the original FIRST -> {} -> OwnSkin::OnPostCreate",
                         a_census ? "the census record (bSkinCensusHook=1)" : "no census record (bSkinCensusHook absent / 0)");
        if (a_slot)
            *a_slot = fmt::format("module+0x{:X} held 0x{:X} [{}]: {}", kVtRva, cur, mod,
                                  cur == base + kGameFn ? "the game's own function - PPB's detour is the only one" : "another plugin's hook - PPB chains on top of it");
        return true;
    }

}
