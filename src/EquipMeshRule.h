// EquipMeshRule.h - rules and helpers without a Havok body of their own
#pragma once

#include "BodyDiskCore.h"
#include "EquipZoneRule.h"
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace EquipMeshRule
{

    enum Region : int { kRVag = 0, kRAnal, kRShoulder, kRUpperArm, kRArm, kRHead, kRNeck, kRChest, kRBelly, kRPelvis, kRLegs, kROther, kRCount };
    inline const char* RegionName(int a_r)
    {
        static const char* const k[kRCount] = { "vaginal", "anal", "shoulder", "upper arm", "forearm/hand", "head", "neck", "chest", "belly",
                                                "pelvis", "legs", "other" };
        return (a_r >= 0 && a_r < kRCount) ? k[a_r] : "?";
    }
    inline int RegionOfBone(const std::string& a_name)
    {
        const std::string s = " " + BodyDiskCore::Lower(a_name) + " ";
        const auto has = [&](const char* k) { return s.find(k) != std::string::npos; };
        if (has("vagina") || has("pussy") || has("clitoral") || has("labia") || has("npc genitals")) return kRVag;
        if (has("anus") || has("anal")) return kRAnal;
        if (has("clavicle") || has("pauldron") || has("[lclv]") || has("[rclv]")) return kRShoulder;
        if (has("upperarm") || has("[luar]") || has("[ruar]")) return kRUpperArm;
        if (has("forearm") || has(" hand ") || has("[lhnd]") || has("[rhnd]") || has("finger") || has("thumb") || has("weapon")) return kRArm;
        if (has("head") || has("jaw") || has("eye") || has("face") || has("brow")) return kRHead;
        if (has("neck")) return kRNeck;
        if (has("spine2") || has("breast") || has("[spn2]")) return kRChest;
        if (has("spine1") || has("[spn1]") || has("spine0") || has("[spn0]") || has("npc spine [spn") || has("npc belly")) return kRBelly;
        if (has("pelvis") || has("[pelv]") || has("npc com") || has("butt")) return kRPelvis;
        if (has("thigh") || has("calf") || has("foot") || has("toe") || has("knee") || has("skirt")) return kRLegs;
        return kROther;
    }

    struct Read {
        bool        ok{ false };
        std::string why;
        double      mass[kRCount]{};
        double      total{ 0.0 };
        int         nSkinned{ 0 }, nRigid{ 0 };
        float       pelvisR{ 0.f };
        float       rigidR{ 0.f };
        bool        rigid{ false };
        std::string prn;
        std::string topBones;
    };
    inline bool IsTriShapeType(const std::string& a_t)
    {
        return a_t == "BSTriShape" || a_t == "BSSubIndexTriShape" || a_t == "BSDynamicTriShape" || a_t == "BSMeshLODTriShape" || a_t == "BSLODTriShape";
    }

    inline bool IsOldGeomType(const std::string& a_t) { return a_t == "NiTriShape" || a_t == "NiTriStrips"; }

    inline float OldDataRadius(const BodyDiskCore::Reader& a_r, const BodyDiskCore::NifBlock& a_b)
    {
        if (a_b.size < 9 || !a_r.Has(a_b.off, 9)) return 0.f;
        const std::uint16_t nv  = a_r.U16(a_b.off + 4);
        const bool          has = a_r.U8(a_b.off + 8) != 0;
        if (!has || nv == 0 || 9ull + 12ull * nv > a_b.size) return 0.f;
        const std::size_t v0 = a_b.off + 9;
        double            c[3] = { 0.0, 0.0, 0.0 };
        for (std::uint32_t i = 0; i < nv; ++i)
            for (int k = 0; k < 3; ++k) c[k] += a_r.F32(v0 + 12ull * i + 4ull * static_cast<unsigned>(k));
        for (double& x : c) x /= nv;
        double best = 0.0;
        for (std::uint32_t i = 0; i < nv; ++i) {
            double d2 = 0.0;
            for (int k = 0; k < 3; ++k) {
                const double d = a_r.F32(v0 + 12ull * i + 4ull * static_cast<unsigned>(k)) - c[k];
                d2 += d * d;
            }
            if (d2 > best) best = d2;
        }
        return best == best ? static_cast<float>(std::sqrt(best)) : 0.f;
    }
    inline bool ReadMesh(const std::uint8_t* a_d, std::size_t a_n, Read& out)
    {
        out = Read{};
        BodyDiskCore::NifInfo info;
        if (!a_d || !a_n) { out.why = "no bytes"; return false; }
        if (!BodyDiskCore::ReadNifInfo(a_d, a_n, info, out.why)) { out.why = "nif: " + out.why; return false; }
        const BodyDiskCore::Reader r{ a_d, a_n };
        struct BoneMass { std::string name; double m{ 0.0 }; };
        std::vector<BoneMass> bones;
        const auto addBone = [&](const std::string& a_nm, double a_m) {
            for (auto& b : bones)
                if (b.name == a_nm) { b.m += a_m; return; }
            bones.push_back({ a_nm, a_m });
        };
        for (std::size_t bi = 0; bi < info.blocks.size(); ++bi) {
            const BodyDiskCore::NifBlock& bk = info.blocks[bi];
            if (bk.type == "NiStringExtraData" && bk.size >= 8) {
                const std::string* nm  = BodyDiskCore::NifStr(info, r.I32(bk.off));
                const std::string* val = BodyDiskCore::NifStr(info, r.I32(bk.off + 4));
                if (nm && val && BodyDiskCore::IEq(*nm, "Prn") && out.prn.empty()) out.prn = *val;
                continue;
            }
            const bool newGeom = IsTriShapeType(bk.type), oldGeom = IsOldGeomType(bk.type);
            if (!newGeom && !oldGeom) continue;

            std::size_t       p   = bk.off;
            const std::size_t end = bk.off + bk.size;
            if (p + 8 > end) continue;
            const std::uint32_t nex = r.U32(p + 4);
            p += 8;
            if (nex > 4096 || p + 4ull * nex > end) continue;
            p += 4ull * nex;
            p += 4 + 4 + 12 + 36 + 4 + 4;
            float        boundR  = 0.f;
            std::int32_t skinRef = -1;
            if (newGeom) {
                if (p + 16 + 4 > end) continue;
                boundR  = r.F32(p + 12);
                skinRef = r.I32(p + 16);
            } else {
                if (p + 8 > end) continue;
                const std::int32_t dataRef = r.I32(p);
                skinRef                    = r.I32(p + 4);
                if (dataRef >= 0 && static_cast<std::size_t>(dataRef) < info.blocks.size())
                    boundR = OldDataRadius(r, info.blocks[static_cast<std::size_t>(dataRef)]);
            }
            const bool skinned = skinRef >= 0 && static_cast<std::size_t>(skinRef) < info.blocks.size() &&
                                 (info.blocks[static_cast<std::size_t>(skinRef)].type == "NiSkinInstance" ||
                                  info.blocks[static_cast<std::size_t>(skinRef)].type == "BSDismemberSkinInstance");
            if (!skinned) {
                ++out.nRigid;
                if (boundR == boundR && boundR > out.rigidR) out.rigidR = boundR;
                continue;
            }

            const BodyDiskCore::NifBlock& si = info.blocks[static_cast<std::size_t>(skinRef)];
            if (si.size < 16 || !r.Has(si.off, 16)) continue;
            const std::int32_t  dataRef = r.I32(si.off);
            const std::uint32_t nbI     = r.U32(si.off + 12);
            if (nbI > 4096 || 16ull + 4ull * nbI > si.size) continue;
            std::vector<std::string> names(nbI);
            for (std::uint32_t k = 0; k < nbI; ++k) {
                const std::int32_t ref = r.I32(si.off + 16 + 4ull * k);
                if (ref < 0 || static_cast<std::size_t>(ref) >= info.blocks.size()) continue;
                const BodyDiskCore::NifBlock& nb = info.blocks[static_cast<std::size_t>(ref)];
                if (nb.size < 4) continue;
                if (const std::string* nm = BodyDiskCore::NifStr(info, r.I32(nb.off))) names[k] = *nm;
            }
            if (dataRef < 0 || static_cast<std::size_t>(dataRef) >= info.blocks.size()) continue;
            const BodyDiskCore::NifBlock& sd = info.blocks[static_cast<std::size_t>(dataRef)];
            if (sd.type != "NiSkinData") continue;

            const std::size_t sEnd = sd.off + sd.size;
            std::size_t       q    = sd.off + 52;
            if (q + 5 > sEnd) continue;
            const std::uint32_t nb2  = r.U32(q);
            const bool          hasW = r.U8(q + 4) != 0;
            q += 5;
            if (nb2 > 4096) continue;
            bool shapeOk = true;
            for (std::uint32_t k = 0; k < nb2 && shapeOk; ++k) {
                if (q + 70 > sEnd) { shapeOk = false; break; }
                const float         rad = r.F32(q + 64);
                const std::uint16_t nv  = r.U16(q + 68);
                q += 70;
                double w = 0.0;
                if (hasW) {
                    if (q + 6ull * nv > sEnd) { shapeOk = false; break; }
                    for (std::uint32_t j = 0; j < nv; ++j) {
                        const float wj = r.F32(q + 6ull * j + 2);
                        if (wj == wj && wj > 0.f) w += wj;
                    }
                    q += 6ull * nv;
                }
                if (w <= 0.0) continue;
                const std::string& bn  = k < names.size() ? names[k] : std::string();
                const int          reg = RegionOfBone(bn);
                out.mass[reg] += w;
                out.total += w;
                addBone(bn, w);
                if (reg == kRPelvis && rad == rad && rad > out.pelvisR) out.pelvisR = rad;
            }
            if (shapeOk) ++out.nSkinned;
        }
        if (out.total <= 0.0 && out.nRigid > 0 && !out.prn.empty()) {
            out.rigid = true;
            out.mass[RegionOfBone(out.prn)] = 1.0;
            out.total = 1.0;
            addBone(out.prn, 1.0);
        }
        if (out.total <= 0.0) {
            out.why = out.nSkinned ? "no skin weights" : (out.nRigid ? "rigid, no Prn parent" : "no shape");
            return false;
        }

        for (int t = 0; t < 3 && !bones.empty(); ++t) {
            std::size_t best = 0;
            for (std::size_t i = 1; i < bones.size(); ++i)
                if (bones[i].m > bones[best].m) best = i;
            char buf[160];
            std::snprintf(buf, sizeof buf, "%s%s %.2f", out.topBones.empty() ? "" : ", ", bones[best].name.c_str(), bones[best].m / out.total);
            out.topBones += buf;
            bones.erase(bones.begin() + static_cast<std::ptrdiff_t>(best));
        }
        out.ok = true;
        return true;
    }

    enum Reading : int { kUnknown = 0, kPlug, kShoulder, kUpperArm, kHandsWrist, kLegsFeet, kWaist, kBodyWaist, kBody, kBodySpread, kNeck, kHead, kPelvisRigid };
    inline const char* ReadingName(int a_k)
    {
        switch (a_k) {
        case kPelvisRigid: return "PELVIS (rigid)";
        case kPlug:       return "PLUG";
        case kShoulder:   return "SHOULDER";
        case kUpperArm:   return "UPPER ARM";
        case kHandsWrist: return "HANDS/WRIST";
        case kLegsFeet:   return "LEGS/FEET";
        case kWaist:      return "WAIST";
        case kBodyWaist:  return "BODY+WAIST";
        case kBody:       return "BODY";
        case kBodySpread: return "BODY (spread)";
        case kNeck:       return "NECK";
        case kHead:       return "HEAD";
        default:          return "unknown";
        }
    }
    struct Decision {
        int   reading{ kUnknown };
        float share[kRCount]{};
        float plugR{ 0.f };
    };
    inline Decision Decide(const Read& a_r, float a_plugMaxR)
    {
        Decision d;
        if (!a_r.ok || a_r.total <= 0.0) return d;
        for (int i = 0; i < kRCount; ++i) d.share[i] = static_cast<float>(a_r.mass[i] / a_r.total);
        const float sh = d.share[kRShoulder], ua = d.share[kRUpperArm], arm = d.share[kRArm], legs = d.share[kRLegs];
        const float ch = d.share[kRChest], be = d.share[kRBelly], pe = d.share[kRPelvis], ne = d.share[kRNeck], hd = d.share[kRHead];
        (void)a_plugMaxR;
        if (a_r.rigid) {
            d.plugR = a_r.rigidR;
            const int reg = RegionOfBone(a_r.prn);
            if (reg == kRPelvis) return d;
            switch (reg) {
            case kRShoulder: d.reading = kShoulder;   break;
            case kRUpperArm: d.reading = kUpperArm;   break;
            case kRArm:      d.reading = kHandsWrist; break;
            case kRLegs:     d.reading = kLegsFeet;   break;
            case kRChest:    d.reading = kBody;       break;
            case kRBelly:    d.reading = kWaist;      break;
            case kRNeck:     d.reading = kNeck;       break;
            case kRHead:     d.reading = kHead;       break;
            default:         d.reading = kUnknown;    break;
            }
            return d;
        }
        d.plugR = a_r.pelvisR;
        if (pe >= 0.95f) return d;
        if (d.share[kRVag] + d.share[kRAnal] >= 0.2f) return d;
        if (sh >= 0.35f || (sh >= 0.15f && sh + ua >= 0.5f)) { d.reading = kShoulder; return d; }
        if (ua >= 0.5f) { d.reading = kUpperArm; return d; }
        if (arm >= 0.5f) { d.reading = kHandsWrist; return d; }
        if (legs >= 0.7f) { d.reading = kLegsFeet; return d; }
        if (ch < 0.15f && be < 0.27f && pe + legs >= 0.6f) { d.reading = kWaist; return d; }
        const float t = ch + be + pe;
        if (t >= 0.6f && pe >= 0.2f) { d.reading = kBodyWaist; return d; }
        if (t >= 0.6f) { d.reading = kBody; return d; }
        if (t + sh >= 0.45f && t + sh + ua >= 0.6f) { d.reading = kBodySpread; return d; }
        if (ne >= 0.5f) { d.reading = kNeck; return d; }
        if (hd >= 0.5f) { d.reading = kHead; return d; }
        return d;
    }

    namespace Z = EquipZoneRule;
    inline int PlugOpenings(std::uint32_t a_slots)
    {
        int m = 0;
        if (a_slots & (1u << (57 - 30))) m |= Z::kVaginal;
        if (a_slots & (1u << (48 - 30))) m |= Z::kAnal;
        return m ? m : (Z::kVaginal | Z::kAnal);
    }
    inline int OwnSites(int a_reading, std::uint32_t a_slots)
    {
        switch (a_reading) {
        case kPlug:       return 0;
        case kShoulder:   return Z::kShoulder;
        case kUpperArm:   return Z::kWrist;
        case kHandsWrist: return Z::kHands | Z::kWrist;
        case kLegsFeet:   return Z::kAnkle | Z::kFeet;
        case kWaist:      return Z::kWaist;
        case kBodyWaist:  return Z::kChest | Z::kTorso | Z::kWaist;
        case kBody:
        case kBodySpread: return Z::kChest | Z::kTorso;
        case kNeck:       return Z::kNeck;
        case kHead:       return Z::kHead;
        case kPelvisRigid: return 0;
        default:          return 0;
        }
    }
    inline int AdjacentSites(int a_reading)
    {
        switch (a_reading) {
        case kPelvisRigid: return 0;
        case kPlug:       return 0;
        case kShoulder:   return Z::kNeck | Z::kChest | Z::kTorso | Z::kWrist;
        case kUpperArm:   return Z::kShoulder | Z::kHands | Z::kFinger | Z::kChest;
        case kHandsWrist: return Z::kFinger;
        case kLegsFeet:   return Z::kWaist;
        case kWaist:      return Z::kChest | Z::kTorso | Z::kAnkle | Z::kFeet;
        case kBodyWaist:  return Z::kNeck | Z::kShoulder | Z::kNipple;
        case kBody:
        case kBodySpread: return Z::kNeck | Z::kShoulder | Z::kWaist | Z::kNipple;
        case kNeck:       return Z::kHead | Z::kMouth | Z::kEyes | Z::kChest | Z::kTorso | Z::kShoulder;
        case kHead:       return Z::kEyes | Z::kMouth | Z::kNeck;
        default:          return 0;
        }
    }

    inline int Apply(const Decision& a_d, int a_core, int a_spare, std::uint32_t a_slots, bool& a_replaced)
    {
        a_replaced = false;
        if (a_d.reading == kUnknown) return -1;
        if (!a_spare) return a_core;
        if (a_spare & Z::kOpenings) return a_core | a_spare;
        const int own = OwnSites(a_d.reading, a_slots);
        const int ok  = own | AdjacentSites(a_d.reading);
        if ((a_spare & ~ok) == 0) return a_core | a_spare;
        a_replaced = true;
        return a_core | own;
    }
}
