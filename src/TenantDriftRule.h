// TenantDriftRule.h - rules and helpers without a Havok body of their own
#pragma once

#include <cmath>
#include <cstddef>
#include <cstdint>

namespace TenantDriftRule {
    constexpr float kOverUps   = 10.f;
    constexpr float kHalfShare = 0.5f;

    struct Win {
        std::uint32_t n{ 0 };
        double        dt{ 0.0 };
        double        rel[3]{};
        double        mov[3]{};
        double        vB[3]{}, vA[3]{};
        double        wB[3]{};
        std::uint32_t same{ 0 };
        float         lastVB[3]{};
        bool          haveLast{ false };
        std::uint32_t nF{ 0 };
        double        dvF[3]{};
        float         jumpMaxU{ 0.f };
        std::uint32_t nJump{ 0 };

        std::uint32_t frames{ 0 };
    };

    inline bool Finite3(const float a[3]) { return std::isfinite(a[0]) && std::isfinite(a[1]) && std::isfinite(a[2]); }

    inline bool AddStep(Win& w, const float a_relU[3], const float a_movU[3], float a_dtS, const float a_vB[3], const float a_vA[3], const float a_wB[3]) {
        if (!(a_dtS > 0.f) || !std::isfinite(a_dtS) || !Finite3(a_relU) || !Finite3(a_movU) || !Finite3(a_vB) || !Finite3(a_vA) || !Finite3(a_wB)) return false;
        ++w.n;
        w.dt += a_dtS;
        for (int k = 0; k < 3; ++k) {
            w.rel[k] += a_relU[k];
            w.mov[k] += a_movU[k];
            w.vB[k] += a_vB[k];
            w.vA[k] += a_vA[k];
            w.wB[k] += a_wB[k];
        }
        if (w.haveLast && a_vB[0] == w.lastVB[0] && a_vB[1] == w.lastVB[1] && a_vB[2] == w.lastVB[2]) ++w.same;
        for (int k = 0; k < 3; ++k) w.lastVB[k] = a_vB[k];
        w.haveLast = true;
        return true;
    }

    inline bool AddCall(Win& w, const float a_dv[3], float a_jumpU) {
        if (!Finite3(a_dv)) return false;
        ++w.nF;
        for (int k = 0; k < 3; ++k) w.dvF[k] += a_dv[k];
        if (a_jumpU >= 0.f && std::isfinite(a_jumpU)) {
            ++w.nJump;
            if (a_jumpU > w.jumpMaxU) w.jumpMaxU = a_jumpU;
        }
        return true;
    }

    struct Verdict {
        bool  over{ false };
        bool  enough{ false };
        float relUps{ 0.f };
        float rel[3]{};
        float movUps{ 0.f };
        float mov[3]{};
        float vB[3]{}, vA[3]{};
        float wB[3]{};
        float fieldUps{ 0.f };
        float ratio{ 0.f };
        float dvF[3]{};
    };

    inline Verdict Judge(const Win& w, std::uint32_t a_windowFrames) {
        Verdict v{};
        if (w.n == 0 || !(w.dt > 0.0)) return v;
        for (int k = 0; k < 3; ++k) {
            v.rel[k] = static_cast<float>(w.rel[k] / w.dt);
            v.mov[k] = static_cast<float>(w.mov[k] / w.dt);
            v.vB[k]  = static_cast<float>(w.vB[k] / static_cast<double>(w.n));
            v.vA[k]  = static_cast<float>(w.vA[k] / static_cast<double>(w.n));
            v.wB[k]  = static_cast<float>(w.wB[k] / static_cast<double>(w.n));
            v.dvF[k] = w.nF ? static_cast<float>(w.dvF[k] / static_cast<double>(w.nF)) : 0.f;
        }
        v.relUps   = std::sqrt(v.rel[0] * v.rel[0] + v.rel[1] * v.rel[1] + v.rel[2] * v.rel[2]);
        v.movUps   = std::sqrt(v.mov[0] * v.mov[0] + v.mov[1] * v.mov[1] + v.mov[2] * v.mov[2]);
        v.fieldUps = std::sqrt(v.vB[0] * v.vB[0] + v.vB[1] * v.vB[1] + v.vB[2] * v.vB[2]);
        v.ratio    = v.movUps > 0.f ? v.fieldUps / v.movUps : 0.f;
        v.enough   = static_cast<double>(w.n) >= static_cast<double>(kHalfShare) * static_cast<double>(a_windowFrames) && a_windowFrames > 0;
        v.over     = v.enough && std::isfinite(v.relUps) && v.relUps >= kOverUps;
        return v;
    }

    inline void    AddFrame(Win& w) { ++w.frames; }
    inline Verdict JudgeEnd(const Win& w) { return Judge(w, w.frames); }

    inline int Worst(const Verdict* a_v, std::size_t a_n, std::size_t* a_over) {
        int         best = -1;
        std::size_t n    = 0;
        for (std::size_t i = 0; i < a_n; ++i) {
            if (!a_v[i].over) continue;
            ++n;
            if (best < 0 || a_v[i].relUps > a_v[static_cast<std::size_t>(best)].relUps) best = static_cast<int>(i);
        }
        if (a_over) *a_over = n;
        return best;
    }
}
