// WeatherLaw.h - rules and helpers without a Havok body of their own
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace PpbWeatherLaw {

    constexpr float kFsmpScaleSkyrim  = 1.f / 0.01425f;
    constexpr float kFsmpWindStrength = 2.0f;

    constexpr float kFsmpMaxFrameStep = 0.1f;
    constexpr float kFsmpTimeWrap     = 4096.f;
    constexpr float kWindEps          = 1.1920929e-07f;

    inline void WindDirFromSky(float a_angle, float a_turnDeg, float a_d[3]) {
        const float a = (std::isfinite(a_angle) ? a_angle : 0.f) + (std::isfinite(a_turnDeg) ? a_turnDeg : 0.f) * 0.017453293f;
        a_d[0] = std::cos(a);
        a_d[1] = std::sin(a);
        a_d[2] = 0.f;
    }

    inline float CompassDeg(const float a_d[3]) {
        const float c = std::atan2(a_d[0], a_d[1]) * 57.29578f;
        return c < 0.f ? c + 360.f : c;
    }

    inline void WindTargetOf(float a_speed, float a_scale, const float a_d[3], float a_W[3]) {
        const float k = (std::isfinite(a_speed) && std::isfinite(a_scale)) ? kFsmpWindStrength * kFsmpScaleSkyrim * a_speed * a_scale : 0.f;
        for (int c = 0; c < 3; ++c) a_W[c] = a_d[c] * k;
    }

    inline float WindSmoothAlpha(float a_dt, float a_tau) {
        if (!(a_tau > 0.f)) return 1.f;
        if (!(a_dt > 0.f) || !std::isfinite(a_dt) || !std::isfinite(a_tau)) return 0.f;
        return 1.f - std::exp(-a_dt / a_tau);
    }

    struct FsmpWindFrame { float W[3]{}; float mag{ 0.f }; float d[3]{ 1.f, 0.f, 0.f }; float side[3]{ 0.f, -1.f, 0.f }; float gustSpeed{ 180.f }; };
    inline bool FsmpWindFrameOf(const float a_W[3], FsmpWindFrame& a_f) {
        a_f = FsmpWindFrame{};
        for (int c = 0; c < 3; ++c) a_f.W[c] = std::isfinite(a_W[c]) ? a_W[c] : 0.f;
        const float mag = std::sqrt(a_f.W[0] * a_f.W[0] + a_f.W[1] * a_f.W[1] + a_f.W[2] * a_f.W[2]);
        if (!(mag > kWindEps) || !std::isfinite(mag)) return false;
        a_f.mag = mag;
        for (int c = 0; c < 3; ++c) a_f.d[c] = a_f.W[c] / mag;
        a_f.side[0] = a_f.d[1];
        a_f.side[1] = -a_f.d[0];
        a_f.side[2] = 0.f;
        const float sl2 = a_f.side[0] * a_f.side[0] + a_f.side[1] * a_f.side[1];
        if (!(sl2 > kWindEps)) { a_f.side[0] = 1.f; a_f.side[1] = 0.f; }
        else {
            const float sl = std::sqrt(sl2);
            a_f.side[0] /= sl;
            a_f.side[1] /= sl;
        }
        a_f.gustSpeed = std::clamp(mag * 7.f, 180.f, 1200.f);
        return true;
    }

    inline float FsmpGustScale(float a_long, float a_mid, float a_flutter, float a_burst) {
        return std::clamp(0.68f + a_long * 0.18f + a_mid * 0.12f + a_flutter * 0.06f + a_burst * 0.45f, 0.35f, 1.55f);
    }

    struct FsmpWindBody { float gust{ 0.f }, rel{ 0.f }; float F[3]{}; float off[3]{}; };
    inline void FsmpWindBodyOf(const FsmpWindFrame& a_f, const float a_o[3], const float a_v[3], float a_t, float a_wf, FsmpWindBody& a_b) {
        const float od  = a_o[0] * a_f.d[0] + a_o[1] * a_f.d[1] + a_o[2] * a_f.d[2];
        const float os  = a_o[0] * a_f.side[0] + a_o[1] * a_f.side[1] + a_o[2] * a_f.side[2];
        const float adv = a_t - od / a_f.gustSpeed - os * 0.004f;
        const float vp  = a_o[2] * 0.006f;
        const float lg  = std::sin(adv * 0.55f + vp * 0.35f);
        const float mg  = std::sin(adv * 1.35f + vp + lg * 0.5f);
        const float fl  = std::sin(adv * 4.15f + vp * 2.2f + mg);
        const float pulse = 0.5f + 0.5f * std::sin(adv * 0.85f + vp * 0.6f);
        const float burst = pulse * pulse;
        a_b.gust = FsmpGustScale(lg, mg, fl, burst);
        const float rv = (a_f.W[0] - a_v[0] * 0.08f) * a_f.d[0] + (a_f.W[1] - a_v[1] * 0.08f) * a_f.d[1] + (a_f.W[2] - a_v[2] * 0.08f) * a_f.d[2];
        a_b.rel = std::clamp(a_f.mag > 0.f ? rv / a_f.mag : 0.f, 0.f, 1.4f);
        const float base  = a_f.mag * a_wf;
        const float sideF = (mg * 0.13f + fl * 0.06f + burst * 0.04f) * base;
        const float vertF = (std::sin(adv * 1.9f + vp * 1.4f) * 0.018f + fl * 0.01f) * base;
        for (int c = 0; c < 3; ++c) {
            const float up = c == 2 ? 1.f : 0.f;
            a_b.F[c]   = a_f.W[c] * a_wf * a_b.gust * a_b.rel + a_f.side[c] * sideF + up * vertF;
            a_b.off[c] = (a_f.side[c] * mg + up * (0.35f + fl * 0.25f)) * 0.8f;
        }
    }

    struct WindWorld { std::uint32_t id; const char* name; };
    constexpr WindWorld kFsmpNoWindWorlds[20] = {
        { 0x00069857, "AlftandWorld" }, { 0x0001EE62, "Blackreach" }, { 0x00020DCB, "BlindCliffCaveWorld" }, { 0x0001FAE2, "BloatedMansGrottoWorld" },
        { 0x00034240, "BluePalaceWingWorld" }, { 0x00050015, "BrinewaterGrottoWorld" }, { 0x0002C965, "DarkwaterWorld" },
        { 0x00029AB7, "DeepwoodRedoubtWorld" }, { 0x0004F838, "EastEmpireWarehouse" }, { 0x0003A9D6, "EldergleamSanctuaryWorld" },
        { 0x000243DE, "FallowstoneCaveWorldStart" }, { 0x000C97EB, "FrostmereCryptWorld" }, { 0x000C350D, "KatariahWorld" },
        { 0x0001CDD3, "LabyrinthianWorld" }, { 0x0001CDD9, "LabyrinthianWorld03" }, { 0x00021EDB, "LabyrinthianWorld04" },
        { 0x0001E49D, "MossMotherCavernWorld" }, { 0x0002B101, "RedEagleRedoubtWorld" }, { 0x0002A9D8, "ShadowgreenCavernWorld" },
        { 0x00020BFE, "SouthfringeWorld" } };
    constexpr int kWindGateOpen = 0, kWindGateNoCell = 1, kWindGateInterior = 2, kWindGateFsmpList = 3, kWindGateCave = 4;
    inline int WindGateOf(bool a_hasCell, bool a_interior, const std::uint32_t* a_worlds, int a_nWorlds, bool a_cave, int& a_listIdx) {
        a_listIdx = -1;
        if (!a_hasCell) return kWindGateNoCell;
        if (a_interior) return kWindGateInterior;
        for (int k = 0; a_worlds && k < a_nWorlds; ++k)
            for (int j = 0; j < 20; ++j)
                if (a_worlds[k] == kFsmpNoWindWorlds[j].id) {
                    a_listIdx = j;
                    return kWindGateFsmpList;
                }
        return a_cave ? kWindGateCave : kWindGateOpen;
    }
    inline const char* WindGateName(int a_gate) {
        switch (a_gate) {
        case kWindGateOpen:     return "open (outdoors)";
        case kWindGateNoCell:   return "CLOSED: no cell";
        case kWindGateInterior: return "CLOSED: an interior cell";
        case kWindGateFsmpList: return "CLOSED: a worldspace on FSMP's no-wind list";
        case kWindGateCave:     return "CLOSED: her worldspace's location is a cave (LocSetCave / LocSetCaveIce, DWF's rule)";
        default:                return "not read";
        }
    }

    constexpr float kWaterPlaneMin = -1.0e7f;
    inline bool WaterPlaneValid(float a_h) { return std::isfinite(a_h) && a_h > kWaterPlaneMin; }

    inline bool WaterGateOf(bool a_valid, bool a_inWater, bool a_swimming, bool a_underwater, float a_gateKey) {
        if (!a_valid) return false;
        if (a_gateKey < 0.5f) return true;
        return a_inWater || a_swimming || a_underwater;
    }

    inline float WaterSubOf(float a_depthU, float a_bandU) {
        if (!std::isfinite(a_depthU)) return 0.f;
        if (!(a_bandU > 0.f) || !std::isfinite(a_bandU)) return a_depthU > 0.f ? 1.f : 0.f;
        return std::clamp(a_depthU / a_bandU + 0.5f, 0.f, 1.f);
    }

    inline float WaterFloatDvZ(float a_g, float a_gf, float a_b, float a_sub, float a_dt) {
        const float b  = a_b < -1.f ? -1.f : a_b;
        const float dv = a_g * a_gf * (1.f + b) * a_sub * a_dt;
        return std::isfinite(dv) ? dv : 0.f;
    }

    inline bool WaterDragStep(const float a_v[3], const float a_u[3], float a_c, float a_c2, float a_sub, float a_dt, float a_out[3]) {
        for (int c = 0; c < 3; ++c) a_out[c] = a_v[c];
        if (!(a_c >= 0.f) || !(a_c2 >= 0.f) || !(a_sub >= 0.f) || !(a_dt >= 0.f) || !std::isfinite(a_c) || !std::isfinite(a_c2) ||
            !std::isfinite(a_sub) || !std::isfinite(a_dt))
            return false;
        float vr[3], m2 = 0.f;
        for (int c = 0; c < 3; ++c) {
            vr[c] = a_v[c] - a_u[c];
            m2 += vr[c] * vr[c];
        }
        const float k   = (a_c + a_c2 * std::sqrt(m2)) * a_sub;
        const float div = 1.f + k * a_dt;
        if (!std::isfinite(div) || !(div >= 1.f)) return false;
        float o[3];
        bool fin = true;
        for (int c = 0; c < 3; ++c) {
            o[c] = a_u[c] + vr[c] / div;
            fin = fin && std::isfinite(o[c]);
        }
        if (!fin) return false;
        for (int c = 0; c < 3; ++c) a_out[c] = o[c];
        return true;
    }

    inline float WaterSpinKeep(float a_c, float a_sub, float a_dt) {
        const float d = 1.f + a_c * a_sub * a_dt;
        return (std::isfinite(d) && d >= 1.f) ? 1.f / d : 1.f;
    }

    inline void WaterFlowOf(bool a_haveType, const float a_nam0[3], float a_scale, float a_u[3]) {
        a_u[0] = a_u[1] = a_u[2] = 0.f;
        if (!a_haveType) return;
        const float x = a_nam0[0] * a_scale, y = a_nam0[1] * a_scale;
        if (std::isfinite(x) && std::isfinite(y)) {
            a_u[0] = x;
            a_u[1] = y;
        }
    }

    inline bool WaterPushes(float a_key, bool a_gate) { return a_key >= 0.5f && a_gate; }

    inline float WindWaterCut(float a_waterKey, bool a_gate, float a_sub) {
        if (!WaterPushes(a_waterKey, a_gate)) return 1.f;
        return std::clamp(1.f - (std::isfinite(a_sub) ? a_sub : 0.f), 0.f, 1.f);
    }

    struct WaterHold {
        bool          have{ false };
        float         plane{ 0.f };
        std::uint32_t cell{ 0 };
        std::uint64_t used{ 0 }, dropped{ 0 };
    };
    inline bool WaterHoldStep(float a_key, bool a_valid, float a_plane, bool a_inAny, std::uint32_t a_cell, WaterHold& a_h, float& a_planeOut) {
        if (a_key < 0.5f) {
            a_h.have = false;
            return false;
        }
        if (a_valid) {
            a_h.have  = a_inAny;
            a_h.plane = a_plane;
            a_h.cell  = a_cell;
            return false;
        }
        if (!a_inAny || !a_h.have || a_h.cell != a_cell) {
            if (a_h.have) ++a_h.dropped;
            a_h.have = false;
            return false;
        }
        ++a_h.used;
        a_planeOut = a_h.plane;
        return true;
    }

    constexpr int   kLinks = 5;
    constexpr float kDeg   = 0.0174532925f;

    constexpr float kDefWeatherWind = 1.f;
    constexpr float kDefLeanDeg     = 30.f;
    constexpr float kDefScale       = 1.f;
    constexpr float kDefSeat        = 1.f;
    constexpr float kDefSmoothS     = 3.744f;
    constexpr float kDefTurnDeg     = 0.f;
    constexpr float kDefWater       = 1.f;
    constexpr float kDefFloat       = 0.4f;
    constexpr float kDefDrag        = 3.f;
    constexpr float kDefDrag2       = 1.f;
    constexpr float kDefBandU       = 4.f;
    constexpr float kDefCurrent     = 1.f;
    constexpr float kDefGate        = 1.f;
    constexpr float kDefHold        = 1.f;
    constexpr float kDefAirCut      = 1.f;
    constexpr float kDefFloatAlive  = 1.f;
    constexpr float kDefLift        = 1.f;
    struct Raw {
        float weatherWind{ kDefWeatherWind }, leanDeg{ kDefLeanDeg }, scale{ kDefScale }, seat{ kDefSeat }, smoothS{ kDefSmoothS }, turnDeg{ kDefTurnDeg };
        float water{ kDefWater }, floatB{ kDefFloat }, drag{ kDefDrag }, drag2{ kDefDrag2 }, bandU{ kDefBandU }, current{ kDefCurrent }, gate{ kDefGate };
        float hold{ kDefHold }, airCut{ kDefAirCut };
        float floatAlive{ kDefFloatAlive };
        float lift{ kDefLift };
    };
    struct Knobs {
        bool  wind{ true }, seatBend{ true }, water{ true }, airCut{ true };
        float leanDeg{ kDefLeanDeg }, scale{ kDefScale }, smoothS{ kDefSmoothS }, turnDeg{ kDefTurnDeg };
        float floatB{ kDefFloat }, drag{ kDefDrag }, drag2{ kDefDrag2 }, bandU{ kDefBandU }, current{ kDefCurrent }, gateKey{ kDefGate }, holdKey{ kDefHold };
        float floatAlive{ kDefFloatAlive };
        float lift{ kDefLift };
    };
    inline float Fin(float a_v, float a_def) { return std::isfinite(a_v) ? a_v : a_def; }

    inline Knobs KnobsOf(const Raw& a_r) {
        Knobs k{};
        k.wind     = Fin(a_r.weatherWind, kDefWeatherWind) >= 0.5f;
        k.leanDeg  = (std::max)(0.f, Fin(a_r.leanDeg, kDefLeanDeg));
        k.scale    = (std::max)(0.f, Fin(a_r.scale, kDefScale));
        k.seatBend = Fin(a_r.seat, kDefSeat) >= 0.5f;
        k.smoothS  = Fin(a_r.smoothS, kDefSmoothS);
        k.turnDeg  = Fin(a_r.turnDeg, kDefTurnDeg);
        k.water    = Fin(a_r.water, kDefWater) >= 0.5f;
        k.floatB   = (std::max)(-1.f, Fin(a_r.floatB, kDefFloat));
        k.drag     = Fin(a_r.drag, kDefDrag);
        k.drag2    = Fin(a_r.drag2, kDefDrag2);
        k.bandU    = Fin(a_r.bandU, kDefBandU);
        k.current  = Fin(a_r.current, kDefCurrent);
        k.gateKey  = Fin(a_r.gate, kDefGate);
        k.holdKey  = Fin(a_r.hold, kDefHold);
        k.airCut   = Fin(a_r.airCut, kDefAirCut) >= 0.5f;
        k.floatAlive = (std::max)(0.f, Fin(a_r.floatAlive, kDefFloatAlive));
        k.lift       = std::clamp(Fin(a_r.lift, kDefLift), 0.f, 1.f);
        return k;
    }

    constexpr float kFullWindU = kFsmpWindStrength * kFsmpScaleSkyrim;
    inline bool TailWindShape(const FsmpWindFrame& a_f, const float a_oU[3], const float a_vU[3], float a_t, float a_k, float a_out[3], float& a_gust, float& a_rel) {
        FsmpWindBody b{};
        FsmpWindBodyOf(a_f, a_oU, a_vU, a_t, 1.f, b);
        bool fin = std::isfinite(a_k);
        for (int c = 0; c < 3; ++c) {
            a_out[c] = b.F[c] / kFullWindU * a_k;
            fin      = fin && std::isfinite(a_out[c]);
        }
        a_gust = b.gust;
        a_rel  = b.rel;
        if (!fin) {
            for (int c = 0; c < 3; ++c) a_out[c] = 0.f;
            return false;
        }
        return true;
    }

    inline bool TailWindOn(const Knobs& a_k, int a_gate, float a_mag) {
        return a_k.wind && a_k.scale > 0.f && a_k.leanDeg > 0.f && a_gate == kWindGateOpen && a_mag > kWindEps && std::isfinite(a_mag);
    }
    inline bool TailWaterOn(const Knobs& a_k, bool a_gate) { return WaterPushes(a_k.water ? 1.f : 0.f, a_gate); }

    inline float DroopAdd(const float a_com[kLinks][3], const float a_piv[kLinks][3], const float a_tz[kLinks][3], const float a_m[kLinks], const float a_I[kLinks],
                          const float a_wp[kLinks], const float a_g[3], float a_weight, float a_ramp, const float a_sub[kLinks], float a_b,
                          const float a_aw[kLinks][3], float a_leanRad, float a_out[kLinks][3]) {
        float c[kLinks]{}, lever[kLinks]{}, tf[kLinks][3]{}, tw[kLinks][3]{};
        bool  ok[kLinks]{};
        float C = 0.f;
        const float fl = 1.f + (a_b < -1.f ? -1.f : a_b);
        for (int k = 0; k < kLinks; ++k) {
            float Isub = 0.f;
            for (int j = k; j < kLinks; ++j) {
                const float rr[3] = { a_com[j][0] - a_piv[k][0], a_com[j][1] - a_piv[k][1], a_com[j][2] - a_piv[k][2] };
                const float r2    = rr[0] * rr[0] + rr[1] * rr[1] + rr[2] * rr[2];
                Isub += a_I[j] + a_m[j] * r2;
                lever[k] += a_m[j] * std::sqrt(r2);
                const float fs   = -fl * a_sub[j];
                const float F[3] = { a_m[j] * a_g[0] * fs, a_m[j] * a_g[1] * fs, a_m[j] * a_g[2] * fs };
                const float A[3] = { a_m[j] * a_aw[j][0], a_m[j] * a_aw[j][1], a_m[j] * a_aw[j][2] };
                tf[k][0] += rr[1] * F[2] - rr[2] * F[1];
                tf[k][1] += rr[2] * F[0] - rr[0] * F[2];
                tf[k][2] += rr[0] * F[1] - rr[1] * F[0];
                tw[k][0] += rr[1] * A[2] - rr[2] * A[1];
                tw[k][1] += rr[2] * A[0] - rr[0] * A[2];
                tw[k][2] += rr[0] * A[1] - rr[1] * A[0];
            }
            ok[k] = a_wp[k] > 1e-3f && Isub > 1e-9f;
            if (ok[k]) {
                c[k] = 1.f / (Isub * a_wp[k] * a_wp[k]);
                C += lever[k] * c[k];
            }
        }
        const float kap  = (C > 0.f && a_leanRad > 0.f && std::isfinite(a_leanRad)) ? a_leanRad / C : 0.f;
        float       lean = 0.f;
        for (int k = 0; k < kLinks; ++k) {
            for (int i = 0; i < 3; ++i) a_out[k][i] = 0.f;
            if (!ok[k]) continue;
            float s[3], w[3];
            for (int i = 0; i < 3; ++i) {
                s[i] = a_weight * a_ramp * c[k] * tf[k][i];
                w[i] = a_ramp * kap * c[k] * tw[k][i];
            }
            const float st = s[0] * a_tz[k][0] + s[1] * a_tz[k][1] + s[2] * a_tz[k][2];
            const float sw = w[0] * a_tz[k][0] + w[1] * a_tz[k][1] + w[2] * a_tz[k][2];
            bool fin = true;
            for (int i = 0; i < 3; ++i) {
                s[i] -= st * a_tz[k][i];
                w[i] -= sw * a_tz[k][i];
                fin = fin && std::isfinite(s[i]) && std::isfinite(w[i]);
            }
            if (!fin) continue;
            for (int i = 0; i < 3; ++i) a_out[k][i] = s[i] + w[i];
            lean += std::sqrt(w[0] * w[0] + w[1] * w[1] + w[2] * w[2]);
        }
        return lean / kDeg;
    }

    inline float LeanAccel(float a_g, float a_leanDeg) {
        if (!(a_g > 0.f) || !std::isfinite(a_g) || !(a_leanDeg > 0.f) || !std::isfinite(a_leanDeg)) return 0.f;
        const float a = a_g * std::tan((std::min)(a_leanDeg, 89.f) * kDeg);
        return std::isfinite(a) ? a : 0.f;
    }

    inline float Ramp01(float a_r) { return std::isfinite(a_r) ? std::clamp(a_r, 0.f, 1.f) : 0.f; }
    inline float FreeWindShare(int a_mode, float a_ramp, bool a_seatBend) { return (a_mode == 1 || !a_seatBend) ? 1.f : 1.f - Ramp01(a_ramp); }
    inline float FreeFloatShare(int a_mode, float a_ramp) { return a_mode == 1 ? 1.f : 1.f - Ramp01(a_ramp); }
    inline float BendLeanRad(bool a_windOn, bool a_seatBend, int a_mode, float a_leanDeg) {
        return (a_windOn && a_seatBend && a_mode != 1) ? a_leanDeg * kDeg : 0.f;
    }

    inline float AliveFloatShare(int a_mode, float a_ramp, float a_k) { return (a_mode == 1 || !(a_k > 0.f) || !std::isfinite(a_k)) ? 0.f : Ramp01(a_ramp) * a_k; }

    inline float AliveSubOf(float a_sub) { return std::isfinite(a_sub) ? std::clamp(2.f * a_sub - 1.f, 0.f, 1.f) : 0.f; }

    inline bool TailDragStep(const float a_v[3], const float a_h[3], const float a_u[3], float a_c, float a_c2, float a_sub, float a_dt, float a_out[3]) {
        float vr[3], o[3];
        for (int c = 0; c < 3; ++c) {
            vr[c]    = a_v[c] - a_h[c];
            a_out[c] = a_v[c];
        }
        if (!WaterDragStep(vr, a_u, a_c, a_c2, a_sub, a_dt, o)) return false;
        float t[3];
        bool  fin = true;
        for (int c = 0; c < 3; ++c) {
            t[c] = o[c] + a_h[c];
            fin  = fin && std::isfinite(t[c]);
        }
        if (!fin) return false;
        for (int c = 0; c < 3; ++c) a_out[c] = t[c];
        return true;
    }

    inline bool TailWaterLink(float a_v[3], float a_w[3], const float a_h[3], const float a_u[3], float a_g, float a_b, float a_freeShare, float a_c, float a_c2,
                              float a_sub, float a_dt, float& a_dvF, float& a_dvD) {
        a_dvF = a_dvD = 0.f;
        if (!(a_sub > 0.f) || !std::isfinite(a_sub)) return false;
        const float dvz   = WaterFloatDvZ(a_g, 1.f, a_b, a_sub, a_dt) * a_freeShare;
        const float vf[3] = { a_v[0], a_v[1], a_v[2] + dvz };
        float vd[3];
        TailDragStep(vf, a_h, a_u, a_c, a_c2, a_sub, a_dt, vd);
        const float keep  = WaterSpinKeep(a_c, a_sub, a_dt);
        const float nw[3] = { a_w[0] * keep, a_w[1] * keep, a_w[2] * keep };
        bool fin = std::isfinite(dvz);
        for (int c = 0; c < 3; ++c) fin = fin && std::isfinite(vd[c]) && std::isfinite(nw[c]);
        if (!fin) return false;
        const float dd[3] = { vd[0] - vf[0], vd[1] - vf[1], vd[2] - vf[2] };
        for (int c = 0; c < 3; ++c) {
            a_v[c] = vd[c];
            a_w[c] = nw[c];
        }
        a_dvF = std::fabs(dvz);
        a_dvD = std::sqrt(dd[0] * dd[0] + dd[1] * dd[1] + dd[2] * dd[2]);
        return true;
    }

    inline bool AliveFloatLink(float a_v[3], float a_g, float a_b, float a_share, float a_sub, float a_dt, float& a_dv) {
        a_dv = 0.f;
        if (!(a_share > 0.f) || !std::isfinite(a_share)) return false;
        const float part = AliveSubOf(a_sub);
        if (!(part > 0.f)) return false;
        const float dvz = WaterFloatDvZ(a_g, 1.f, a_b, part, a_dt) * a_share;
        if (!std::isfinite(dvz) || dvz == 0.f || !std::isfinite(a_v[2])) return false;
        a_v[2] += dvz;
        a_dv = std::fabs(dvz);
        return true;
    }

    inline float AirCutOf(bool a_key, bool a_waterOn, float a_sub) { return (a_key && a_waterOn) ? WindWaterCut(1.f, true, a_sub) : 1.f; }

    namespace LiftMath {
        inline void Mul(const float a[9], const float b[9], float o[9]) {
            float t[9];
            for (int r = 0; r < 3; ++r)
                for (int c = 0; c < 3; ++c) t[3 * r + c] = a[3 * r] * b[c] + a[3 * r + 1] * b[3 + c] + a[3 * r + 2] * b[6 + c];
            for (int i = 0; i < 9; ++i) o[i] = t[i];
        }
        inline void MulT(const float a[9], const float b[9], float o[9]) {
            float t[9];
            for (int r = 0; r < 3; ++r)
                for (int c = 0; c < 3; ++c) t[3 * r + c] = a[r] * b[c] + a[3 + r] * b[3 + c] + a[6 + r] * b[6 + c];
            for (int i = 0; i < 9; ++i) o[i] = t[i];
        }
        inline float Dot(const float a[3], const float b[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
        inline void  Cross(const float a[3], const float b[3], float o[3]) {
            const float t[3] = { a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0] };
            for (int c = 0; c < 3; ++c) o[c] = t[c];
        }
        inline void AxisRot(const float a_ax[3], float a_ang, float o[9]) {
            const float c = std::cos(a_ang), s = std::sin(a_ang), t = 1.f - c, x = a_ax[0], y = a_ax[1], z = a_ax[2];
            const float r[9] = { t * x * x + c, t * x * y - s * z, t * x * z + s * y, t * x * y + s * z, t * y * y + c, t * y * z - s * x, t * x * z - s * y, t * y * z + s * x, t * z * z + c };
            for (int i = 0; i < 9; ++i) o[i] = r[i];
        }
        inline bool Proper(const float a[9]) {
            for (int i = 0; i < 3; ++i)
                for (int j = i; j < 3; ++j) {
                    const float d = a[i] * a[j] + a[3 + i] * a[3 + j] + a[6 + i] * a[6 + j] - (i == j ? 1.f : 0.f);
                    if (!(std::fabs(d) < 1e-2f)) return false;
                }
            return true;
        }
        inline float Clamp01(float a_v) { return std::isfinite(a_v) ? std::clamp(a_v, 0.f, 1.f) : 0.f; }
    }

    inline float SpanUnder(float a_h0, float a_h1, float a_bandU) {
        if (!std::isfinite(a_h0) || !std::isfinite(a_h1)) return 0.f;
        const float m  = (a_bandU > 0.f && std::isfinite(a_bandU)) ? (std::max)(0.5f * a_bandU, 1e-3f) : 1e-3f;
        const float lo = (std::min)(a_h0, a_h1), hi = (std::max)(a_h0, a_h1);
        if (hi - lo < 1e-3f) return LiftMath::Clamp01(0.5f * (lo + hi) / m);
        if (lo >= m) return 1.f;
        if (hi <= 0.f) return 0.f;
        const auto F = [m](float h) { return h <= 0.f ? 0.f : (h < m ? 0.5f * h * h / m : h - 0.5f * m); };
        return LiftMath::Clamp01((F(hi) - F(lo)) / (hi - lo));
    }

    inline bool WaterLiftAims(const float a_RA[9], const float a_P0[3], const float a_piv[kLinks][3], const float a_com[kLinks][3], const float a_tip[3], float a_planeU, float a_bandU,
                              float a_k, float a_aim[kLinks][9], float a_share[kLinks], float a_turn[kLinks]) {
        using namespace LiftMath;
        for (int k = 0; k < kLinks; ++k) a_share[k] = a_turn[k] = 0.f;
        const float kk = Clamp01(a_k);
        if (!(kk > 0.f) || !std::isfinite(a_planeU) || !Proper(a_RA)) return false;
        for (int k = 0; k < kLinks; ++k)
            if (!Proper(a_aim[k])) return false;
        float len[kLinks];
        for (int k = 0; k < kLinks; ++k) len[k] = k + 1 < kLinks ? std::sqrt(Dot(a_piv[k + 1], a_piv[k + 1])) : a_tip[2];

        float R[9], D[3] = { 0.f, 0.f, 0.f };
        for (int i = 0; i < 9; ++i) R[i] = a_RA[i];
        for (int k = 0; k < kLinks; ++k) {
            Mul(R, a_aim[k], R);
            for (int c = 0; c < 3; ++c) D[c] += len[k] * R[3 * c + 2];
        }
        const float dl = std::sqrt(Dot(D, D));
        if (!(dl > 1e-3f) || !std::isfinite(dl)) return false;
        const float hx = D[0] / dl - a_RA[1], hy = D[1] / dl - a_RA[4], hn = std::sqrt(hx * hx + hy * hy);
        const float fade = Clamp01(2.f * hn);
        if (!(fade > 0.f)) return false;
        const float Z[3] = { hx / hn, hy / hn, 0.f }, up[3] = { 0.f, 0.f, 1.f };

        float Rp[9], P[3] = { a_P0[0], a_P0[1], a_P0[2] };
        bool  any = false;
        for (int i = 0; i < 9; ++i) Rp[i] = a_RA[i];
        for (int k = 0; k < kLinks; ++k) {
            if (k)
                for (int c = 0; c < 3; ++c) P[c] += Rp[3 * c] * a_piv[k][0] + Rp[3 * c + 1] * a_piv[k][1] + Rp[3 * c + 2] * a_piv[k][2];
            float R0[9];
            Mul(Rp, a_aim[k], R0);
            const float d[3] = { R0[2], R0[5], R0[8] };
            const float z0   = P[2] + R0[6] * a_com[k][0] + R0[7] * a_com[k][1];
            const float s    = SpanUnder(a_planeU - z0, a_planeU - (z0 + len[k] * (std::min)(d[2], 0.f)), a_bandU);
            float ax[3];
            Cross(d, Z, ax);
            const float sn  = std::sqrt(Dot(ax, ax)), ang = std::atan2(sn, Dot(d, Z));
            const float w   = kk * fade * s * Clamp01((180.f - ang / kDeg) / 30.f);
            if (w > 0.f) {
                float T[9], Q[9], E[9];
                for (int i = 0; i < 9; ++i) Q[i] = E[i] = R0[i];
                if (sn > 1e-6f) {
                    for (float& c : ax) c /= sn;
                    AxisRot(ax, w * ang, T);
                    Mul(T, Q, Q);
                    AxisRot(ax, ang, T);
                    Mul(T, E, E);
                }

                const float dn[3] = { Q[2], Q[5], Q[8] }, y[3] = { E[1], E[4], E[7] };
                float yu[3];
                Cross(y, up, yu);
                const float roll = std::atan2(Dot(yu, Z), y[2]);
                const float rw   = w * Clamp01((90.f - std::fabs(roll) / kDeg) / 30.f);
                if (rw > 0.f) {
                    AxisRot(dn, rw * roll, T);
                    Mul(T, Q, Q);
                }
                float N[9];
                MulT(Rp, Q, N);
                if (Proper(N)) {
                    float t[9];
                    MulT(a_aim[k], N, t);
                    a_turn[k]  = std::acos(std::clamp(0.5f * (t[0] + t[4] + t[8] - 1.f), -1.f, 1.f)) / kDeg;
                    a_share[k] = w;
                    for (int i = 0; i < 9; ++i) {
                        a_aim[k][i] = N[i];
                        Rp[i]       = Q[i];
                    }
                    any = true;
                    continue;
                }
            }
            for (int i = 0; i < 9; ++i) Rp[i] = R0[i];
        }
        return any;
    }

    inline void AlongAcross(const float a_te[3], const float a_d[3], float& a_along, float& a_across) {
        a_along  = a_te[0] * a_d[0] + a_te[1] * a_d[1];
        a_across = a_te[0] * a_d[1] - a_te[1] * a_d[0];
    }

    struct DriveFrame {

        bool          live{ false };
        bool          windOn{ false };
        bool          waterOn{ false };
        bool          on{ false };
        bool          ran{ false };
        Knobs         k{};
        FsmpWindFrame f{};
        float         t{ 0.f };
        float         plane{ 0.f };
        float         flow[3]{};

        float         gMag{ 9.8f };
        float         sub[kLinks]{};
        float         aw[kLinks][3]{};
        float         airCut[kLinks]{ 1.f, 1.f, 1.f, 1.f, 1.f };

        float         s[kLinks][3]{};
        bool          droopOn{ false };

        float         leanDeg{ 0.f }, gustMin{ 9.f }, gustMax{ 0.f }, floatDvMax{ 0.f }, dragDvMax{ 0.f };
        int           windFree{ 0 }, waterLinks{ 0 }, airCutN{ 0 };
        double        us{ 0.0 };
        float         aliveDvMax{ 0.f };
        int           aliveLinks{ 0 };

        bool          lifted{ false }, tipSeen{ false };
        float         liftShare[kLinks]{}, liftDeg[kLinks]{}, tipUnderU{ 0.f }, rootUnderU{ 0.f };
    };

    inline void HookLinks(DriveFrame& o, const float a_com[kLinks][3], const float a_v[kLinks][3], const float a_g[3], float a_h2s) {
        if (!o.on) return;
        o.ran = true;
        const float gl = std::sqrt(a_g[0] * a_g[0] + a_g[1] * a_g[1] + a_g[2] * a_g[2]);
        o.gMag         = (std::isfinite(gl) && gl >= 0.1f && gl < 1000.f) ? gl : 9.8f;
        for (int j = 0; j < kLinks; ++j) {
            const float oU[3] = { a_com[j][0] * a_h2s, a_com[j][1] * a_h2s, a_com[j][2] * a_h2s };
            const float vU[3] = { a_v[j][0] * a_h2s, a_v[j][1] * a_h2s, a_v[j][2] * a_h2s };
            o.sub[j]          = o.waterOn ? WaterSubOf(o.plane - oU[2], o.k.bandU) : 0.f;
            o.airCut[j]       = AirCutOf(o.k.airCut, o.waterOn, o.sub[j]);
            for (int c = 0; c < 3; ++c) o.aw[j][c] = 0.f;
            if (!o.windOn) continue;
            float gust = 0.f, rel = 0.f;
            TailWindShape(o.f, oU, vU, o.t, o.k.scale * WindWaterCut(o.waterOn ? 1.f : 0.f, o.waterOn, o.sub[j]), o.aw[j], gust, rel);
            o.gustMin = (std::min)(o.gustMin, gust);
            o.gustMax = (std::max)(o.gustMax, gust);
        }
    }

    inline void HookLift(DriveFrame& o, const float a_RA[9], const float a_P0[3], const float a_piv[kLinks][3], const float a_com[kLinks][3], const float a_tipU[3], float a_ramp, int a_mode,
                         const float a_R4[9], const float a_P4[3], float a_h2s, float a_aim[kLinks][9]) {
        if (!o.on || !o.waterOn || a_mode == 1) return;
        o.tipUnderU  = o.plane - (a_P4[2] * a_h2s + a_R4[6] * a_tipU[0] + a_R4[7] * a_tipU[1] + a_R4[8] * a_tipU[2]);
        o.rootUnderU = o.plane - a_P0[2] * a_h2s;
        o.tipSeen    = std::isfinite(o.tipUnderU) && std::isfinite(o.rootUnderU);
        if (!(o.k.lift > 0.f)) return;
        float P0[3], pv[kLinks][3], cm[kLinks][3];
        for (int c = 0; c < 3; ++c) {
            P0[c] = a_P0[c] * a_h2s;
            for (int k = 0; k < kLinks; ++k) {
                pv[k][c] = a_piv[k][c] * a_h2s;
                cm[k][c] = a_com[k][c] * a_h2s;
            }
        }
        o.lifted = WaterLiftAims(a_RA, P0, pv, cm, a_tipU, o.plane, o.k.bandU, o.k.lift * Ramp01(a_ramp), a_aim, o.liftShare, o.liftDeg);
    }

    inline void HookDroop(DriveFrame& o, const float a_com[kLinks][3], const float a_piv[kLinks][3], const float a_R[kLinks][9], const float a_m[kLinks],
                          const float a_I[kLinks], const float a_wp[kLinks], const float a_g[3], float a_weight, float a_ramp, int a_mode) {
        if (!o.on) return;
        float tz[kLinks][3], sub[kLinks];
        for (int k = 0; k < kLinks; ++k) {
            tz[k][0] = a_R[k][2];
            tz[k][1] = a_R[k][5];
            tz[k][2] = a_R[k][8];
            sub[k]   = o.waterOn ? o.sub[k] : 0.f;
        }
        o.leanDeg = DroopAdd(a_com, a_piv, tz, a_m, a_I, a_wp, a_g, a_weight, Ramp01(a_ramp), sub, o.k.floatB, o.aw,
                             BendLeanRad(o.windOn, o.k.seatBend, a_mode, o.k.leanDeg), o.s);
        o.droopOn = false;
        for (int k = 0; k < kLinks; ++k)
            for (int c = 0; c < 3; ++c) o.droopOn = o.droopOn || o.s[k][c] != 0.f;
    }

    inline void HookAfterAir(DriveFrame& o, float a_V[kLinks][3], float a_W[kLinks][3], int a_mode, float a_ramp, const float a_g[3], float a_dt) {
        if (!o.on || !(a_dt > 1e-4f) || !(a_dt <= 0.1f)) return;
        const float ramp = Ramp01(a_ramp);
        if (o.windOn) {
            const float a = LeanAccel(o.gMag, o.k.leanDeg) * FreeWindShare(a_mode, ramp, o.k.seatBend) * a_dt;
            if (a > 0.f)
                for (int j = 0; j < kLinks; ++j) {
                    const float dv[3] = { o.aw[j][0] * a, o.aw[j][1] * a, o.aw[j][2] * a };
                    if (!std::isfinite(dv[0]) || !std::isfinite(dv[1]) || !std::isfinite(dv[2]) || (dv[0] == 0.f && dv[1] == 0.f && dv[2] == 0.f)) continue;
                    for (int c = 0; c < 3; ++c) a_V[j][c] += dv[c];
                    ++o.windFree;
                }
        }
        if (o.waterOn) {
            const float fs   = FreeFloatShare(a_mode, ramp);
            const float h[3] = { -a_g[0] * a_dt * ramp, -a_g[1] * a_dt * ramp, -a_g[2] * a_dt * ramp };

            const float fa   = AliveFloatShare(a_mode, ramp, o.k.floatAlive) * (1.f - o.k.lift);
            for (int j = 0; j < kLinks; ++j) {
                if (fa > 0.f) {
                    float dvA = 0.f;
                    if (AliveFloatLink(a_V[j], o.gMag, o.k.floatB, fa, o.sub[j], a_dt, dvA)) {
                        ++o.aliveLinks;
                        o.aliveDvMax = (std::max)(o.aliveDvMax, dvA);
                    }
                }
                float dvF = 0.f, dvD = 0.f;
                if (!TailWaterLink(a_V[j], a_W[j], h, o.flow, o.gMag, o.k.floatB, fs, o.k.drag, o.k.drag2, o.sub[j], a_dt, dvF, dvD)) continue;
                ++o.waterLinks;
                o.floatDvMax = (std::max)(o.floatDvMax, dvF);
                o.dragDvMax  = (std::max)(o.dragDvMax, dvD);
            }
        }
    }
}
