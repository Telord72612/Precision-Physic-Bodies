// GtPieces.h - rules and helpers without a Havok body of their own
#pragma once

#include "BreastRest.h"

#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

namespace PpbBreast::GtPieces {
    inline constexpr int    kMaxBones = 255;
    inline constexpr double kBindGapU = 0.05;
    inline constexpr double kReachU   = 5.0;

    enum class Kind : std::uint8_t {
        kNone = 0,
        kTwin,
        kRoot,
        kOther,
    };
    struct Name {
        Kind kind{ Kind::kNone };
        int  k{ -1 };
    };
    inline bool IsSoft(const char* a_n) { return a_n && std::strncmp(a_n, "Soft_", 5) == 0; }
    inline Name Parse(const char* a_n) {
        if (!IsSoft(a_n)) return {};
        const char* p    = a_n + 5;
        const int   side = p[0] == 'L' ? 0 : p[0] == 'R' ? 1 : -1;
        if (side < 0) return { Kind::kOther, -1 };
        if (std::strcmp(p + 1, "N00") == 0) return { Kind::kTwin, side * 25 + 24 };
        if (p[1] < '1' || p[1] > '8' || p[2] != '0' || p[3] < '0' || p[3] > '3' || p[4] != '\0') return { Kind::kOther, -1 };
        const int strand = p[1] - '1', stage = p[3] - '0';
        if (stage == 0) return { Kind::kRoot, side * 25 + strand };
        return { Kind::kTwin, side * 25 + (stage - 1) * 8 + strand };
    }

    enum : std::int16_t { kKeep = -1, kSpine = -2 };
    struct Plan {
        const char*  why{ nullptr };
        int          soft{ 0 }, twins{ 0 }, roots{ 0 }, spine{ 0 };
        std::int16_t to[kMaxBones]{};
    };

    inline bool NeedsPoints(const char* const* a_names, int a_nb, bool a_drawn) {
        for (int b = 0; a_drawn && b < a_nb; ++b)
            if (Parse(a_names[b]).kind == Kind::kRoot) return true;
        return false;
    }

    inline void Make(const char* const* a_names, int a_nb, bool a_drawn, int a_spine2, const bool* a_weighted, Plan& p) {
        p = Plan{};
        for (int b = 0; b < a_nb; ++b) p.soft += IsSoft(a_names[b]) ? 1 : 0;
        if (p.soft == 0) return;
        if (a_nb > kMaxBones) { p.why = "its skin has more than 255 bones"; return; }
        for (int b = 0; b < a_nb; ++b) p.to[b] = kKeep;
        if (!a_drawn) {
            if (a_spine2 < 0 || a_spine2 >= a_nb || IsSoft(a_names[a_spine2])) { p.why = "a hidden shape without NPC Spine2 [Spn2] among its skin bones"; return; }
            for (int b = 0; b < a_nb; ++b)
                if (IsSoft(a_names[b])) { p.to[b] = kSpine; ++p.spine; }
            return;
        }
        for (int b = 0; b < a_nb; ++b) {
            const Name n = Parse(a_names[b]);
            if (n.kind == Kind::kNone) continue;
            if (n.kind == Kind::kOther) { p.why = "it names a Soft_* bone GT's skeleton does not have (PPB has none at its place)"; return; }
            if (n.kind == Kind::kRoot) {
                if (!a_weighted) { p.why = "it lists one of GT's strand roots (Soft_?k00) and its points could not be read"; return; }
                if (a_weighted[b]) { p.why = "points of it hang on one of GT's strand roots (Soft_?k00): PPB has no bone there"; return; }
                ++p.roots;
            } else
                ++p.twins;
            p.to[b] = static_cast<std::int16_t>(n.k);
        }
    }

    struct Bind {
        double R[9]{ 1, 0, 0, 0, 1, 0, 0, 0, 1 };
        double t[3]{};
        double s{ 1.0 };
    };
    inline Bind From13(const float* a_v) {
        Bind b;
        for (int i = 0; i < 9; ++i) b.R[i] = a_v[i];
        for (int i = 0; i < 3; ++i) b.t[i] = a_v[9 + i];
        b.s = a_v[12];
        return b;
    }
    inline void To13(const Bind& a_b, float* a_v) {
        for (int i = 0; i < 9; ++i) a_v[i] = static_cast<float>(a_b.R[i]);
        for (int i = 0; i < 3; ++i) a_v[9 + i] = static_cast<float>(a_b.t[i]);
        a_v[12] = static_cast<float>(a_b.s);
    }
    inline bool Sound(const Bind& a_b) {
        double x = a_b.s;
        for (double v : a_b.R) x += v;
        for (double v : a_b.t) x += v;
        return std::isfinite(x) && a_b.s > 1e-6;
    }
    inline void Fwd(const Bind& a_b, const double a_p[3], double a_o[3]) {
        for (int i = 0; i < 3; ++i) a_o[i] = a_b.s * (a_b.R[3 * i] * a_p[0] + a_b.R[3 * i + 1] * a_p[1] + a_b.R[3 * i + 2] * a_p[2]) + a_b.t[i];
    }
    inline void Back(const Bind& a_b, const double a_p[3], double a_o[3]) {
        const double d[3] = { a_p[0] - a_b.t[0], a_p[1] - a_b.t[1], a_p[2] - a_b.t[2] };
        for (int i = 0; i < 3; ++i) a_o[i] = (a_b.R[i] * d[0] + a_b.R[3 + i] * d[1] + a_b.R[6 + i] * d[2]) / a_b.s;
    }

    inline Bind RestBind(int a_k) {
        const float* Ra = BreastRest::kBindR[a_k / 25];
        const float* ta = BreastRest::kBindT[a_k / 25];
        const float* Rb = BreastRest::kRest[a_k].r;
        const float* tb = BreastRest::kRest[a_k].t;
        Bind         o;
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j) {
                double x = 0.0;
                for (int m = 0; m < 3; ++m) x += static_cast<double>(Ra[3 * j + m]) * Rb[3 * m + i];
                o.R[3 * i + j] = x;
            }
        for (int i = 0; i < 3; ++i) {
            double x = 0.0;
            for (int j = 0; j < 3; ++j) x -= o.R[3 * i + j] * ta[j] + static_cast<double>(Rb[3 * j + i]) * tb[j];
            o.t[i] = x;
        }
        return o;
    }

    inline double Gap(const Bind& a_file, const Bind& a_rest) {
        if (!Sound(a_file) || !Sound(a_rest)) return 1e9;
        const double zero[3] = { 0, 0, 0 };
        double       o[3], worst = 0.0;
        Back(a_file, zero, o);
        for (int q = 0; q < 7; ++q) {
            double v[3] = { o[0], o[1], o[2] }, b[3], w[3];
            if (q) v[(q - 1) / 2] += (q & 1) ? kReachU : -kReachU;
            Fwd(a_file, v, b);
            Back(a_rest, b, w);
            const double d = std::sqrt((w[0] - v[0]) * (w[0] - v[0]) + (w[1] - v[1]) * (w[1] - v[1]) + (w[2] - v[2]) * (w[2] - v[2]));
            if (!(d <= worst)) worst = d;
        }
        return worst;
    }

    inline bool ModelSpace(const Bind& a_space) {
        double rot = 0.0;
        for (int i = 0; i < 9; ++i) rot = std::fmax(rot, std::fabs(a_space.R[i] - (i % 4 == 0 ? 1.0 : 0.0)));
        return rot < 1e-4 && std::fabs(a_space.s - 1.0) < 1e-4 && std::fabs(a_space.t[0]) + std::fabs(a_space.t[1]) + std::fabs(a_space.t[2]) < 1e-3;
    }

    inline Bind RestBindIn(int a_k, const Bind& a_space) {
        const Bind r = RestBind(a_k);
        if (ModelSpace(a_space) || !Sound(a_space)) return r;
        Bind o;
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j) {
                double x = 0.0;
                for (int m = 0; m < 3; ++m) x += r.R[3 * i + m] * a_space.R[3 * j + m];
                o.R[3 * i + j] = x;
            }
        o.s = r.s / a_space.s;
        for (int i = 0; i < 3; ++i) o.t[i] = r.t[i] - o.s * (o.R[3 * i] * a_space.t[0] + o.R[3 * i + 1] * a_space.t[1] + o.R[3 * i + 2] * a_space.t[2]);
        return o;
    }

    enum class BindIs : std::uint8_t { kFine = 0, kWrite, kLeave };
    inline BindIs CheckBind(int a_k, const float* a_file13, const Bind& a_space, Bind& o_rest, double& o_gap) {
        o_rest = RestBindIn(a_k, a_space);
        o_gap  = Gap(From13(a_file13), o_rest);
        if (o_gap <= kBindGapU) return BindIs::kFine;
        return ModelSpace(a_space) ? BindIs::kWrite : BindIs::kLeave;
    }

    inline constexpr int kRecBytes = 0x70, kRecTaken = 0x60;
    inline void TakeRecord(std::uint8_t* a_dst, const std::uint8_t* a_src) { std::memcpy(a_dst, a_src, kRecTaken); }

    inline void WriteBind(std::uint8_t* a_rec, const Bind& a_rest) {
        float v[13], c[3];
        std::memcpy(v, a_rec, sizeof v);
        std::memcpy(c, a_rec + 0x34, sizeof c);
        const Bind old = From13(v);
        double     q[3] = { 0, 0, 0 };
        if (Sound(old)) {
            const double p[3] = { c[0], c[1], c[2] };
            double       m[3];
            Back(old, p, m);
            Fwd(a_rest, m, q);
        }
        To13(a_rest, v);
        for (int i = 0; i < 3; ++i) c[i] = static_cast<float>(q[i]);
        std::memcpy(a_rec, v, sizeof v);
        std::memcpy(a_rec + 0x34, c, sizeof c);
        std::memcpy(a_rec + 0x44, c, sizeof c);
    }

    inline constexpr int kKidsMax = 512;
    template <class Ops>
    bool SoftOnly(Ops& a_o, typename Ops::Obj* a_n, int a_depth) {
        if (!a_n || a_depth > 64 || !a_o.IsNode(a_n) || !IsSoft(a_o.NameOf(a_n))) return false;
        for (int i = 0; i < a_o.End(a_n); ++i)
            if (auto* c = a_o.At(a_n, i); c && !SoftOnly(a_o, c, a_depth + 1)) return false;
        return true;
    }
    template <class Ops>
    int CountSoft(Ops& a_o, typename Ops::Obj* a_n, int a_depth) {
        if (!a_n || a_depth > 64) return 0;
        int n = a_o.IsNode(a_n) && IsSoft(a_o.NameOf(a_n)) ? 1 : 0;
        for (int i = 0; a_o.IsNode(a_n) && i < a_o.End(a_n); ++i) n += CountSoft(a_o, a_o.At(a_n, i), a_depth + 1);
        return n;
    }

    template <class Ops>
#ifdef _MSC_VER
    __declspec(noinline)
#endif
    void TakeKids(Ops& a_o, typename Ops::Obj* a_p, int& a_out) {
        typename Ops::Obj* kid[kKidsMax];
        int                n = 0;
        const int          end = a_o.End(a_p);
        for (int i = 0; i < end; ++i) {
            auto* c = a_o.At(a_p, i);
            if (!c || (n == 0 && !SoftOnly(a_o, c, 0))) continue;
            if (n == kKidsMax) return;
            kid[n++] = c;
        }
        for (int i = 0; i < n; ++i) {
            if (SoftOnly(a_o, kid[i], 0)) {
                a_out += CountSoft(a_o, kid[i], 0);
                a_o.Detach(a_p, kid[i]);
                continue;
            }
            a_o.Hold(kid[i]);
            a_o.Detach(a_p, kid[i]);
            a_o.AttachFirst(a_p, kid[i]);
            a_o.Drop(kid[i]);
        }
    }
    template <class Ops>
    void TakeOut(Ops& a_o, typename Ops::Obj* a_n, int a_depth, int& a_out) {
        if (!a_n || a_depth > 64 || !a_o.IsNode(a_n)) return;
        TakeKids(a_o, a_n, a_out);
        for (int i = 0; i < a_o.End(a_n); ++i)
            if (auto* c = a_o.At(a_n, i); c && a_o.IsNode(c) && !IsSoft(a_o.NameOf(c))) TakeOut(a_o, c, a_depth + 1, a_out);
    }

    inline bool SameName(const char* a_a, const char* a_b) {
        const auto low = [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; };
        if (!a_a || !a_b) return false;
        for (; *a_a && low(*a_a) == low(*a_b); ++a_a, ++a_b) {}
        return low(*a_a) == low(*a_b);
    }

    inline void PhysicsShapes(const char* a_t, std::size_t a_n, std::vector<std::string>& a_out) {
        const auto at    = [&](std::size_t i, const char* w) { const std::size_t k = std::strlen(w); return k <= a_n && i <= a_n - k && std::memcmp(a_t + i, w, k) == 0; };
        const auto space = [](char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; };
        for (std::size_t i = 0; i < a_n;) {
            if (a_t[i] != '<') { ++i; continue; }
            if (at(i, "<!--")) {
                for (i += 4; i < a_n && !at(i, "-->");) ++i;
                continue;
            }
            std::size_t p = i + (at(i, "<per-vertex-shape") ? 17 : at(i, "<per-triangle-shape") ? 19 : 0);
            if (p == i || p >= a_n || !space(a_t[p])) { ++i; continue; }
            while (p < a_n && a_t[p] != '>') {
                if (space(a_t[p]) || a_t[p] == '/' || a_t[p] == '=') { ++p; continue; }
                const std::size_t w = p;
                while (p < a_n && !space(a_t[p]) && a_t[p] != '=' && a_t[p] != '>' && a_t[p] != '/') ++p;
                const std::size_t e = p;
                while (p < a_n && (space(a_t[p]) || a_t[p] == '=')) ++p;
                if (p >= a_n || (a_t[p] != '"' && a_t[p] != '\'')) continue;
                const char        q = a_t[p++];
                const std::size_t v = p;
                while (p < a_n && a_t[p] != q) ++p;
                if (e - w == 4 && std::memcmp(a_t + w, "name", 4) == 0) {
                    std::string s(a_t + v, p - v);
                    for (const auto& [from, to] : { std::pair{ "&lt;", "<" }, std::pair{ "&gt;", ">" }, std::pair{ "&quot;", "\"" }, std::pair{ "&apos;", "'" }, std::pair{ "&amp;", "&" } })
                        for (std::size_t k = 0; (k = s.find(from, k)) != std::string::npos; ++k) s.replace(k, std::strlen(from), to);
                    a_out.push_back(std::move(s));
                }
                if (p < a_n) ++p;
            }
            i = p;
        }
    }

    template <class Race, class Npc, class Pair, class Set>
    void OwnBodies(const std::vector<Race>& a_races, const std::vector<Npc>& a_npcs, Pair&& a_pair, Set& a_out) {
        Set        covered;
        const auto put = [&](const Race& a_r, const std::vector<std::string>& a_paths) {
            if (a_r.child || a_r.kid) return;
            auto& to = a_r.ppb ? covered : a_out;
            for (const auto& p : a_paths) {
                to.insert(p);
                if (const std::string o = a_pair(p); !o.empty()) to.insert(o);
            }
        };
        for (const auto& r : a_races) put(r, r.paths);
        for (const auto& n : a_npcs)
            if (n.female && !n.young && n.race >= 0 && n.race < static_cast<int>(a_races.size())) put(a_races[static_cast<std::size_t>(n.race)], n.own);
        for (const auto& p : covered) a_out.erase(p);
    }
}
