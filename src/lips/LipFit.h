// LipFit.h - rules and helpers without a Havok body of their own
#pragma once

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>

#include "../BodyDiskCore.h"
#include "../breast/OwnLipsMap.h"

#include "LipFitRef.inc"

namespace PpbLips::Fit {
    namespace LM = PpbBreast::OwnLipsMap;
    namespace DC = BodyDiskCore;

    constexpr int         kLips    = 12;
    constexpr const char* kHead    = "NPC Head [Head]";
    constexpr float       kSameU   = 0.002f;
    constexpr float       kFaceU   = 4.f;

    inline bool KeyOn(float a_key) { return !std::isfinite(a_key) || a_key > 0.5f || a_key < -0.5f; }

    struct HeadFit {
        bool        ok{ false };
        std::string why;
        std::string shape;
        const char* topo{ "" };
        int         n{ 0 }, rows{ 0 };
        bool        same{ false };
        float       d[kLips][3]{};
        float       mean[3]{};
        float       most{ 0.f };
        int         mostLip{ 0 };
        double      us{ 0.0 };
    };

    template <class Pos>
    inline bool Middles(const LM::LipTopo& a_tp, const float a_x13[13], Pos&& a_pos, double a_c[kLips][3], std::string& a_why) {
        double w[kLips]{};
        for (int k = 0; k < kLips; ++k) a_c[k][0] = a_c[k][1] = a_c[k][2] = 0.0;
        for (int i = 0; i < 13; ++i)
            if (!std::isfinite(a_x13[i])) { a_why = "her head's bind is not a number"; return false; }
        for (int i = 0; i < a_tp.count; ++i) {
            const LM::LipPt& p = a_tp.pts[i];
            float            v[3]{};
            a_pos(static_cast<int>(p.v), v);
            if (!std::isfinite(v[0]) || !std::isfinite(v[1]) || !std::isfinite(v[2])) { a_why = "lip point " + std::to_string(p.v) + " is not a number"; return false; }
            double q[3];
            for (int j = 0; j < 3; ++j)
                q[j] = static_cast<double>(a_x13[12]) * (static_cast<double>(a_x13[3 * j]) * v[0] + static_cast<double>(a_x13[3 * j + 1]) * v[1] + static_cast<double>(a_x13[3 * j + 2]) * v[2]) +
                       static_cast<double>(a_x13[9 + j]);
            for (int e = 0; e < p.n && e < 3; ++e) {
                const int k = p.b[e];
                if (k < 0 || k >= kLips || !(p.x[e] > 0.0)) continue;
                w[k] += p.x[e];
                for (int j = 0; j < 3; ++j) a_c[k][j] += p.x[e] * q[j];
            }
        }
        for (int k = 0; k < kLips; ++k) {
            if (!(w[k] > 0.0)) { a_why = "lip " + std::to_string(k) + " has no point"; return false; }
            for (int j = 0; j < 3; ++j) a_c[k][j] /= w[k];
        }
        return true;
    }

    inline bool Moves(const double a_c[kLips][3], const double a_ref[kLips][3], HeadFit& o) {
        bool same = true;
        o.most    = 0.f;
        o.mostLip = 0;
        double m[3]{};
        for (int k = 0; k < kLips; ++k) {
            double l = 0.0;
            for (int j = 0; j < 3; ++j) {
                const double x = a_c[k][j] - a_ref[k][j];
                o.d[k][j]      = static_cast<float>(x);
                l += x * x;
                m[j] += x / kLips;
            }
            l = std::sqrt(l);
            if (!std::isfinite(l) || !(l < static_cast<double>(kFaceU))) {
                o.why = "lip " + std::to_string(k) + (std::isfinite(l) ? " stands more than 4 u from the sculpt's face" : " is not a number") + " - the file is not read right";
                return false;
            }
            if (l > static_cast<double>(o.most)) { o.most = static_cast<float>(l); o.mostLip = k; }
            same = same && l < static_cast<double>(kSameU);
        }
        for (int j = 0; j < 3; ++j) o.mean[j] = static_cast<float>(m[j]);
        if (same) {
            for (auto& v : o.d) v[0] = v[1] = v[2] = 0.f;
            o.mean[0] = o.mean[1] = o.mean[2] = 0.f;
        }
        o.same = same;
        return true;
    }

    inline bool MeasureFile(const std::uint8_t* a_d, std::size_t a_n, HeadFit& o, bool a_sameMesh = false) {
        o = HeadFit{};
        DC::NifInfo info;
        std::string why;
        if (!a_d || !a_n) { o.why = "the file is empty"; return false; }
        if (!DC::ReadNifInfo(a_d, a_n, info, why)) { o.why = "the file does not read (" + why + ")"; return false; }
        if (info.bsver != 100) { o.why = "bsver " + std::to_string(info.bsver) + ": an LE head file"; return false; }
        const LM::LipTopo* const tops = LM::TablesV4W3::kTopos;
        const int                nt   = static_cast<int>(sizeof(LM::TablesV4W3::kTopos) / sizeof(LM::TablesV4W3::kTopos[0]));
        const DC::Reader         r{ a_d, a_n };
        int                      cand = 0;
        const DC::NifShape*      sh   = nullptr;
        DC::NifSkin              sk;
        const LM::LipTopo*       tp   = nullptr;
        for (const DC::NifShape& s : info.shapes) {
            const DC::NifBlock& bk   = info.blocks[static_cast<std::size_t>(s.block)];
            const std::uint32_t nex  = bk.size >= 8 ? r.U32(bk.off + 4) : 0xFFFFFFFFu;
            if (nex > 4096) continue;
            const std::size_t   base = bk.off + 8 + 4ull * nex;
            if (base + 108 > bk.off + bk.size) continue;
            const int          nv = r.U16(base + 102);
            const LM::LipTopo* t  = nullptr;
            for (int i = 0; i < nt; ++i)
                if (tops[i].n == nv) t = &tops[i];
            if (!t) continue;
            DC::NifSkin k;
            std::string w2;
            if (!DC::ReadNifSkin(a_d, a_n, info, s, k, w2) || k.n != nv) continue;
            bool onHead = false;
            for (const std::string& b : k.boneNames) onHead = onHead || b == kHead;
            if (!onHead) continue;
            ++cand;
            sh = &s;
            tp = t;
            sk = std::move(k);
        }
        if (cand != 1 || !sh || !tp) {
            o.why = std::to_string(cand) + " skinned shape(s) on NPC Head with a lip table's point count (3832 KL High Poly Head / 996 vanilla; exactly 1 needed)";
            return false;
        }
        o.shape = sh->name;
        o.topo  = tp->key;
        o.n     = tp->n;
        o.rows  = tp->count;

        const int uvOff = static_cast<int>((sk.vdesc >> 8) & 0xFu) * 4;
        if (uvOff + 4 > sk.stride) { o.why = "her head's points carry no UV"; return false; }
        int bad = 0;
        for (int i = 0; i < tp->count; ++i) {
            const LM::LipPt& p = tp->pts[i];
            std::uint16_t    u = 0, w = 0;
            if (p.v >= sk.n) { ++bad; continue; }
            const std::uint8_t* q = sk.raw.data() + static_cast<std::size_t>(p.v) * static_cast<std::size_t>(sk.stride) + static_cast<std::size_t>(uvOff);
            std::memcpy(&u, q, 2);
            std::memcpy(&w, q + 2, 2);
            bad += (u != p.u || w != p.w) ? 1 : 0;
        }
        if (bad && !a_sameMesh) { o.why = std::to_string(bad) + " of its " + std::to_string(tp->count) + " lip points carry another UV - another head mesh"; return false; }

        const DC::NifBlock& hb  = info.blocks[static_cast<std::size_t>(sh->block)];
        const std::size_t   dsz = 16ull * static_cast<std::size_t>(tp->n), end = hb.off + hb.size;
        if (hb.type != "BSDynamicTriShape" || hb.size < dsz + 4 + 108 || r.U32(end - dsz - 4) != dsz) { o.why = "her head shape holds no points of its own (a " + hb.type + ")"; return false; }
        const std::size_t dyn = end - dsz;
        float             x13[13]{};
        if (!DC::ReadSkinBoneXf(a_d, a_n, info, *sh, kHead, x13, why)) { o.why = "her head's NPC Head bind: " + why; return false; }
        double c[kLips][3];
        if (!Middles(*tp, x13, [&](int v, float out[3]) { for (int j = 0; j < 3; ++j) out[j] = r.F32(dyn + 16ull * static_cast<std::size_t>(v) + 4ull * static_cast<std::size_t>(j)); }, c, o.why))
            return false;
        if (!Moves(c, std::strcmp(tp->key, "Van") == 0 ? kRefVan : kRefHph, o)) return false;
        o.ok = true;
        return true;
    }
}
