// TailWeather.cpp - wind and water on tails
#include "TailWeather.h"
#include "../breast/BreastCommon.h"
#include "../breast/Engine.h"
#include "../Tuning.h"

namespace TailWx {
    namespace {
        namespace L = PpbWeatherLaw;
        namespace E = PpbBreast::Engine;
        using Clock = std::chrono::steady_clock;
        double UsSince(Clock::time_point a_t0) { return std::chrono::duration<double, std::micro>(Clock::now() - a_t0).count(); }

        bool LogsOn() {
            const float v = ObjectHold::g_tune.htLog;
            return std::isfinite(v) ? v >= 1.f : true;
        }
        L::Knobs ReadKnobs() {
            const auto& t = ObjectHold::g_tune;
            L::Raw r;
            r.weatherWind = t.htWeatherWind;
            r.leanDeg     = t.htWindLeanDeg;
            r.scale       = t.htWindScale;
            r.seat        = t.htWindSeat;
            r.smoothS     = t.htWindSmoothS;
            r.turnDeg     = t.htWindTurnDeg;
            r.water       = t.htWater;
            r.floatB      = t.htWaterFloat;
            r.drag        = t.htWaterDrag;
            r.drag2       = t.htWaterDrag2;
            r.bandU       = t.htWaterBandU;
            r.current     = t.htWaterCurrent;
            r.gate        = t.htWaterGate;
            r.hold        = t.htWaterHold;
            r.airCut      = t.htWaterAirCut;
            r.floatAlive  = ObjectHold::HtWaterFloatAlive();
            r.lift        = ObjectHold::HtWaterLift();
            return L::KnobsOf(r);
        }

        struct Top {
            bool              live{ false }, skyOk{ false }, weatherOk{ false }, fOk{ false }, sourceSaid{ false };
            float             speed{ 0.f }, angle{ 0.f };
            float             dSky[3]{ 1.f, 0.f, 0.f }, target[3]{}, W[3]{};
            L::FsmpWindFrame  f{};
            float             t{ 0.f };
            L::Knobs          k{};
            std::uint64_t     frame{ 0 };
        };
        Top g_top;

        struct Slot {
            std::uint32_t id{ 0 };
            std::string   name;

            const void*   cell{ nullptr };
            int           gate{ -1 }, list{ -1 };
            std::uint32_t cellId{ 0 }, worldId{ 0 };
            int           gateSaid{ -2 };

            L::WaterHold  hold{};
            int           waterSaid{ -2 };
            bool          heldNow{ false };
            double        usNow{ 0.0 };

            std::uint64_t snapFrame{ 0 };
            bool          snapOn{ false }, snapDroop{ false }, snapOpen{ false }, snapWater{ false };
            float         snapDir[3]{ 1.f, 0.f, 0.f }, snapSky{ 0.f };
            float         snapS[5][3]{};

            int           frames{ 0 }, openFrames{ 0 }, windFrames{ 0 }, waterFrames{ 0 }, heldFrames{ 0 }, leanN{ 0 };
            double        skySum{ 0.0 }, leanSum{ 0.0 }, subRootSum{ 0.0 }, subTipSum{ 0.0 }, usSum{ 0.0 }, usMax{ 0.0 };
            float         skyMin{ 9.f }, skyMax{ -1.f }, leanMax{ 0.f }, gustMin{ 9.f }, gustMax{ 0.f }, floatDvMaxU{ 0.f }, dragDvMaxU{ 0.f };
            float         aliveDvMaxU{ 0.f };
            long long     aliveLinks{ 0 };
            double        liftSum[L::kLinks]{}, tipUnderSum{ 0.0 }, rootUnderSum{ 0.0 };
            float         tipUnderMin{ 1e9f };
            int           liftFrames{ 0 }, tipFrames{ 0 };
            long long     windFree{ 0 }, waterLinks{ 0 }, airCut{ 0 };

            long long     offN{ 0 }, onN{ 0 };
            double        offAlong{ 0.0 }, offAcross{ 0.0 }, onAlong{ 0.0 }, onAcross{ 0.0 }, onDryAlong{ 0.0 }, onDryAcross{ 0.0 };
        };
        Slot g_slot[kSlots];

        void GateRead(RE::Actor* a_actor, Slot& a_s) {
            auto* cell = a_actor ? a_actor->GetParentCell() : nullptr;
            if (cell == a_s.cell && a_s.gate >= 0) return;
            a_s.cell    = cell;
            a_s.cellId  = cell ? cell->GetFormID() : 0u;
            a_s.worldId = 0u;
            std::uint32_t worlds[8]{};
            int  nw   = 0;
            bool cave = false;
            const bool interior = cell && cell->IsInteriorCell();
            if (cell && !interior) {
                RE::TESWorldSpace* ws = cell->GetRuntimeData().worldSpace;
                a_s.worldId = ws ? ws->GetFormID() : 0u;
                if (ws && ws->location) cave = ws->location->HasKeywordString("LocSetCave") || ws->location->HasKeywordString("LocSetCaveIce");
                for (auto* w = ws; w && nw < 8; w = w->parentWorld) worlds[nw++] = w->GetFormID();
            }
            a_s.gate = L::WindGateOf(cell != nullptr, interior, worlds, nw, cave, a_s.list);
        }

        bool WaterRead(RE::Actor* a_actor, Slot& a_s, L::DriveFrame& a_o, bool& a_inW, bool& a_swim, bool& a_under) {
            const auto&         rd   = a_actor->GetActorRuntimeData();
            const std::uint32_t bits = rd.boolBits.underlying(), flags = rd.boolFlags.underlying();
            a_inW   = (bits & (1u << 18)) != 0u;
            a_swim  = (bits & (1u << 19)) != 0u;
            a_under = (flags & (1u << 31)) != 0u;
            const RE::LOADED_REF_DATA* lrd = a_actor->loadedData;
            float plane = a_actor->GetWaterHeight();
            bool  valid = L::WaterPlaneValid(plane);
            auto* cell  = a_actor->GetParentCell();
            float hp    = plane;
            a_s.heldNow = L::WaterHoldStep(a_o.k.holdKey, valid, plane, a_inW || a_swim || a_under, cell ? cell->GetFormID() : 0u, a_s.hold, hp);
            if (a_s.heldNow) {
                plane = hp;
                valid = true;
            }
            const RE::TESWaterForm* wt = lrd ? lrd->currentWaterType : nullptr;
            const float nam0[3] = { wt ? wt->linearVelocity.x : 0.f, wt ? wt->linearVelocity.y : 0.f, wt ? wt->linearVelocity.z : 0.f };
            L::WaterFlowOf(wt != nullptr, nam0, a_o.k.current, a_o.flow);
            a_o.plane = plane;
            return L::WaterGateOf(valid, a_inW, a_swim, a_under, a_o.k.gateKey);
        }

        void RotOfVec(const float a_v[3], float o[9]) {
            const float a = std::sqrt(a_v[0] * a_v[0] + a_v[1] * a_v[1] + a_v[2] * a_v[2]);
            if (!(a > 1e-9f)) {
                const float I[9] = { 1.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 1.f };
                std::memcpy(o, I, sizeof(I));
                return;
            }
            const float s    = std::sin(0.5f * a) / a;
            const float q[4] = { a_v[0] * s, a_v[1] * s, a_v[2] * s, std::cos(0.5f * a) };
            E::RotFromQuat(q, o);
        }

        std::string LiftText(const Slot& s, const L::Knobs& k) {
            if (s.tipFrames <= 0) return std::string();
            const double wn = static_cast<double>(s.tipFrames), ln = s.liftFrames > 0 ? static_cast<double>(s.liftFrames) : 1.0;
            std::string  d;
            for (int j = 0; j < L::kLinks; ++j) d += fmt::format("{}{:.0f}", j ? "/" : "", s.liftSum[j] / ln);
            return fmt::format(", (B127) THE LIFT x{:.2f} (htWaterLift): {} frame(s), turned per joint {} deg (mean); her TIP {:.1f} u under the surface (mean; least {:.1f}), her tail's root {:.1f} u under",
                               k.lift, s.liftFrames, d, s.tipUnderSum / wn, s.tipUnderMin, s.rootUnderSum / wn);
        }
        std::string KnobText(const L::Knobs& k) {
            return fmt::format("weather wind {} (htWeatherWind; the Sky's wind + FSMP's gusts, the indoor / cave cut, NO shelter line): lean {:.1f} deg at the "
                               "game's full wind, gust 1 (htWindLeanDeg) x {:.2f} (htWindScale = fTailWindPercent / 100), seat {} (htWindSeat), smoothing {:.3f} s, turn "
                               "{:+.0f} deg | water {} (htWater): float b {:.2f} (htWaterFloat: fully under, her sag becomes {:+.2f} x itself - weightless{}), drag {:.2f} /s + "
                               "{:.2f} /m toward the flow x {:.2f}, band {:.1f} u, the game's in-water gate {}, seated hold {} | no spell air under water {} (htWaterAirCut)",
                               k.wind ? "ON" : "OFF", k.leanDeg, k.scale, k.seatBend ? "1 = the bend (the muscles' target leans downwind)" : "0 = the push (HC's free piece)",
                               k.smoothS, k.turnDeg, k.water ? "ON" : "OFF", k.floatB, -k.floatB, k.floatB > 0.f ? " + up" : (k.floatB < 0.f ? ", partly" : ""), k.drag,
                               k.drag2, k.current, k.bandU, k.gateKey >= 0.5f ? 1 : 0, k.holdKey >= 0.5f ? 1 : 0, k.airCut ? 1 : 0) +
                   (k.floatAlive > 0.f ? fmt::format(" | (B126) a LIVING tail floats too: its links under the water get HC's float push x{:.2f} (htWaterFloatAlive; 0 = only its droop floats)",
                                                     k.floatAlive)
                                       : std::string()) +
                   (k.lift > 0.f ? fmt::format(" | (B127) THE LIFT x{:.2f} (htWaterLift): under water her tail's shape turns level behind her, each link by its share under the plane (B126's push x{:.2f}; "
                                               "0 = B126)", k.lift, 1.f - k.lift)
                                 : std::string());
        }
    }

    void FrameTop(float a_dt, bool a_logs) {
        g_top.k    = ReadKnobs();
        g_top.live = g_top.k.wind || g_top.k.water || a_logs;
        if (!g_top.live) return;
        ++g_top.frame;
        auto* sky = RE::Sky::GetSingleton();
        if (!g_top.sourceSaid && a_logs) {
            g_top.sourceSaid = true;
            logger::info("HTAIL WEATHER SOURCE: the game's Sky {} | Dynamic Wind Framework (DynamicWind.dll) {}, Particle Wind (ParticleWind.dll) {}, FSMP (hdtSMP64.dll) {} | "
                         "her tail's wind = the Sky's windSpeed / windAngle (vanilla weather wind; DWF's when DWF writes the Sky) with FSMP's strength + gusts, the "
                         "Havok Converter's hp54b rules (one text: tail/WeatherLaw.h), PPB's own lean; her water = her own fields (the Havok Converter's hp55)",
                         sky ? "found" : "NOT found (no wind until it exists)", ::GetModuleHandleA("DynamicWind.dll") ? "LOADED" : "not loaded",
                         ::GetModuleHandleA("ParticleWind.dll") ? "LOADED" : "not loaded", ::GetModuleHandleA("hdtSMP64.dll") ? "LOADED" : "not loaded");
        }
        g_top.skyOk               = sky != nullptr;
        RE::TESWeather* cur       = sky ? sky->currentWeather : nullptr;
        g_top.weatherOk           = cur != nullptr;
        g_top.speed               = sky && std::isfinite(sky->windSpeed) ? sky->windSpeed : 0.f;
        g_top.angle               = sky && std::isfinite(sky->windAngle) ? sky->windAngle : 0.f;
        L::WindDirFromSky(g_top.angle, g_top.k.turnDeg, g_top.dSky);
        if (g_top.weatherOk) L::WindTargetOf(g_top.speed, 1.f, g_top.dSky, g_top.target);
        else
            for (float& c : g_top.target) c = 0.f;
        const float al = L::WindSmoothAlpha(a_dt, g_top.k.smoothS);
        for (int c = 0; c < 3; ++c) {
            if (!std::isfinite(g_top.W[c])) g_top.W[c] = 0.f;
            g_top.W[c] += (g_top.target[c] - g_top.W[c]) * al;
        }
        g_top.fOk = L::FsmpWindFrameOf(g_top.W, g_top.f);
        if (g_top.fOk) {
            g_top.t += std::clamp(std::isfinite(a_dt) ? a_dt : 0.f, 0.f, L::kFsmpMaxFrameStep);
            if (g_top.t > L::kFsmpTimeWrap) g_top.t -= L::kFsmpTimeWrap;
        }
    }

    void Begin(L::DriveFrame& a_o, int a_slot, RE::Actor* a_actor) {
        a_o = L::DriveFrame{};
        if (!g_top.live || !a_actor || a_slot < 0 || a_slot >= kSlots) return;
        const auto t0 = Clock::now();
        Slot&      s  = g_slot[a_slot];
        a_o.live      = true;
        a_o.k         = g_top.k;
        GateRead(a_actor, s);
        a_o.windOn = L::TailWindOn(a_o.k, s.gate, g_top.fOk ? g_top.f.mag : 0.f);
        if (a_o.windOn) {
            a_o.f = g_top.f;
            a_o.t = g_top.t;
        }
        bool inW = false, swim = false, under = false;
        const bool wGate = WaterRead(a_actor, s, a_o, inW, swim, under);
        a_o.waterOn = L::TailWaterOn(a_o.k, wGate);
        a_o.on      = a_o.windOn || a_o.waterOn;
        if (LogsOn()) {
            if (s.gate != s.gateSaid) {
                logger::info("HTAIL WEATHER {:08X} '{}': her wind gate {}{} (cell {:08X}, worldspace {:08X}){}", s.id, s.name, L::WindGateName(s.gate),
                             (s.gate == L::kWindGateFsmpList && s.list >= 0 && s.list < 20) ? fmt::format(" '{}'", L::kFsmpNoWindWorlds[s.list].name) : std::string(),
                             s.cellId, s.worldId, s.gateSaid == -2 ? " - first seen" : "");
                s.gateSaid = s.gate;
            }
            const int wn = wGate ? 1 : 0;
            if (wn != s.waterSaid) {
                const auto p = a_actor->GetPosition();
                logger::info("HTAIL WEATHER {:08X} '{}': {} - her water plane {}, her feet {:.1f}, the game's bits inWater {} swimming {} underwater {}{}, flow ({:.2f}, {:.2f}) "
                             "m/s{}", s.id, s.name, wGate ? "IN WATER (her water gate opened)" : (s.waterSaid == -2 ? "dry" : "OUT of the water (her water gate closed)"),
                             L::WaterPlaneValid(a_o.plane) ? fmt::format("{:.1f}", a_o.plane) : std::string("none"), p.z, inW ? 1 : 0, swim ? 1 : 0, under ? 1 : 0,
                             s.heldNow ? ", the seated hold stands in (hc18)" : "", a_o.flow[0], a_o.flow[1], a_o.k.water ? "" : " - htWater 0: nothing is pushed");
                s.waterSaid = wn;
            }
        }
        s.usNow = UsSince(t0);
    }

    void Links(L::DriveFrame& a_o, const float a_com[5][3], const float a_v[5][3], const float a_g[3]) {
        if (!a_o.on) return;
        const auto t0 = Clock::now();
        L::HookLinks(a_o, a_com, a_v, a_g, E::kHavokToSkyrim);
        a_o.us += UsSince(t0);
    }
    void Lift(L::DriveFrame& a_o, const float a_RA[9], const float a_P0[3], const float a_piv[5][3], const float a_com[5][3], const float a_tipU[3], float a_ramp, int a_mode,
              const float a_R4[9], const float a_P4[3], float a_aim[5][9]) {
        if (!a_o.waterOn) return;
        const auto t0 = Clock::now();
        L::HookLift(a_o, a_RA, a_P0, a_piv, a_com, a_tipU, a_ramp, a_mode, a_R4, a_P4, E::kHavokToSkyrim, a_aim);
        a_o.us += UsSince(t0);
    }
    void Droop(L::DriveFrame& a_o, const float a_com[5][3], const float a_piv[5][3], const float a_R[5][9], const float a_m[5], const float a_I[5], const float a_wp[5],
               const float a_g[3], float a_weight, float a_ramp, int a_mode) {
        if (!a_o.on) return;
        const auto t0 = Clock::now();
        L::HookDroop(a_o, a_com, a_piv, a_R, a_m, a_I, a_wp, a_g, a_weight, a_ramp, a_mode);
        a_o.us += UsSince(t0);
    }
    void AfterAir(L::DriveFrame& a_o, float a_V[5][3], float a_W[5][3], int a_mode, float a_ramp, const float a_g[3], float a_dt) {
        if (!a_o.on) return;
        const auto t0 = Clock::now();
        L::HookAfterAir(a_o, a_V, a_W, a_mode, a_ramp, a_g, a_dt);
        a_o.us += UsSince(t0);
    }

    void End(int a_slot, const L::DriveFrame& a_o) {
        if (!a_o.live || a_slot < 0 || a_slot >= kSlots) return;
        Slot& s = g_slot[a_slot];
        ++s.frames;
        s.skySum += g_top.speed;
        s.skyMin = (std::min)(s.skyMin, g_top.speed);
        s.skyMax = (std::max)(s.skyMax, g_top.speed);
        s.openFrames += s.gate == L::kWindGateOpen ? 1 : 0;
        s.heldFrames += s.heldNow ? 1 : 0;
        if (a_o.windOn && a_o.ran) {
            ++s.windFrames;
            if (a_o.leanDeg > 0.f && std::isfinite(a_o.leanDeg)) {
                ++s.leanN;
                s.leanSum += a_o.leanDeg;
                s.leanMax = (std::max)(s.leanMax, a_o.leanDeg);
            }
            if (a_o.gustMax > 0.f) {
                s.gustMin = (std::min)(s.gustMin, a_o.gustMin);
                s.gustMax = (std::max)(s.gustMax, a_o.gustMax);
            }
            s.windFree += a_o.windFree;
        }
        if (a_o.waterOn && a_o.ran) {
            ++s.waterFrames;
            s.waterLinks += a_o.waterLinks;
            s.subRootSum += a_o.sub[0];
            s.subTipSum += a_o.sub[4];
            s.floatDvMaxU = (std::max)(s.floatDvMaxU, a_o.floatDvMax * E::kHavokToSkyrim);
            s.dragDvMaxU  = (std::max)(s.dragDvMaxU, a_o.dragDvMax * E::kHavokToSkyrim);
            s.aliveDvMaxU = (std::max)(s.aliveDvMaxU, a_o.aliveDvMax * E::kHavokToSkyrim);
            s.aliveLinks += a_o.aliveLinks;
            if (a_o.tipSeen) {
                ++s.tipFrames;
                s.tipUnderSum += a_o.tipUnderU;
                s.tipUnderMin = (std::min)(s.tipUnderMin, a_o.tipUnderU);
                s.rootUnderSum += a_o.rootUnderU;
            }
            if (a_o.lifted) {
                ++s.liftFrames;
                for (int k = 0; k < L::kLinks; ++k) s.liftSum[k] += a_o.liftDeg[k];
            }
            s.airCut += a_o.airCutN;
        }
        const double us = s.usNow + a_o.us;
        s.usSum += us;
        s.usMax = (std::max)(s.usMax, us);

        s.snapFrame = g_top.frame;
        s.snapOn    = a_o.windOn;
        s.snapDroop = a_o.windOn && a_o.droopOn;
        s.snapOpen  = s.gate == L::kWindGateOpen;
        s.snapWater = a_o.waterOn;
        s.snapSky   = g_top.speed;
        for (int c = 0; c < 3; ++c) s.snapDir[c] = g_top.fOk ? g_top.f.d[c] : g_top.dSky[c];
        std::memcpy(s.snapS, a_o.s, sizeof(s.snapS));
    }

    void NoteTip(int a_slot, const float a_te[3], const float a_RA[9], const float a_aim[5][9], const float a_sDroop[5][3], const float a_p0[3], const float a_pivB[5][3],
                 const float a_tuU[3], const float a_R4[9], const float a_p4[3]) {
        if (a_slot < 0 || a_slot >= kSlots) return;
        Slot& s = g_slot[a_slot];

        if (s.snapFrame != g_top.frame || !s.snapOpen || s.snapWater || !(s.snapSky > 0.05f)) return;
        float al = 0.f, ac = 0.f;
        L::AlongAcross(a_te, s.snapDir, al, ac);
        if (!std::isfinite(al) || !std::isfinite(ac)) return;
        if (!s.snapOn) {
            ++s.offN;
            s.offAlong += al;
            s.offAcross += ac;
            return;
        }
        ++s.onN;
        s.onAlong += al;
        s.onAcross += ac;
        float dAl = al, dAc = ac;
        if (s.snapDroop) {
            const float tu[3] = { a_tuU[0] * E::kSkyrimToHavok, a_tuU[1] * E::kSkyrimToHavok, a_tuU[2] * E::kSkyrimToHavok };
            float s0[5][3];
            for (int k = 0; k < 5; ++k)
                for (int c = 0; c < 3; ++c) s0[k][c] = a_sDroop[k][c] - s.snapS[k][c];
            float Ra[9], Rd[9], t1[9], P[3], tl[3], ts[3];
            RotOfVec(s0[0], Rd);
            E::MulRot(a_RA, a_aim[0], t1);
            E::MulRot(Rd, t1, Ra);
            std::memcpy(P, a_p0, sizeof(P));
            for (int k = 1; k < 5; ++k) {
                float pv[3];
                E::MulVec(Ra, a_pivB[k], pv);
                for (int c = 0; c < 3; ++c) P[c] += pv[c];
                RotOfVec(s0[k], Rd);
                E::MulRot(Ra, a_aim[k], t1);
                E::MulRot(Rd, t1, Ra);
            }
            E::MulVec(Ra, tu, tl);
            E::MulVec(a_R4, tu, ts);
            float te0[3];
            for (int c = 0; c < 3; ++c) te0[c] = (a_p4[c] + ts[c] - (P[c] + tl[c])) * E::kHavokToSkyrim;
            float a2 = 0.f, c2 = 0.f;
            L::AlongAcross(te0, s.snapDir, a2, c2);
            if (std::isfinite(a2) && std::isfinite(c2)) {
                dAl = a2;
                dAc = c2;
            }
        }
        s.onDryAlong += dAl;
        s.onDryAcross += dAc;
    }

    void OnBuild(int a_slot, std::uint32_t a_id, const char* a_name, const char* a_species, bool a_log) {
        if (a_slot < 0 || a_slot >= kSlots) return;
        g_slot[a_slot]      = Slot{};
        g_slot[a_slot].id   = a_id;
        g_slot[a_slot].name = a_name ? a_name : "";
        if (!a_log) return;
        logger::info("HTAIL WEATHER {:08X} '{}' {}: {} | THIS tail: nothing else of it changes (its links, muscles, droop, hold-up, spell air and its ONE velocity write "
                     "per link are B123's; the weather adds to its droop's target and its velocity command, main thread, before the write)",
                     a_id, a_name ? a_name : "", a_species ? a_species : "", KnobText(ReadKnobs()));
    }

    std::string StatsText(int a_slot) {
        if (a_slot < 0 || a_slot >= kSlots) return std::string();
        Slot& s = g_slot[a_slot];
        if (s.frames <= 0) return std::string();
        const double n = static_cast<double>(s.frames);
        const L::Knobs k = g_top.k;
        std::string wind;
        if (!k.wind) wind = "OFF (htWeatherWind 0)";
        else if (s.windFrames == 0) wind = s.openFrames ? "pushing 0 frame(s) (no wind / scale or lean 0)" : fmt::format("closed: {}", L::WindGateName(s.gate));
        else
            wind = fmt::format("pushing {} of {} frame(s), lean commanded mean {:.1f} / max {:.1f} deg along the tail{}, gust {:.2f}..{:.2f}, free pushes {}", s.windFrames,
                               s.frames, s.leanN ? s.leanSum / s.leanN : 0.0, s.leanMax, k.seatBend ? "" : " (the push seat: 0)", s.gustMax > 0.f ? s.gustMin : 0.f,
                               s.gustMax, s.windFree);
        const std::string water =
            !k.water ? std::string("OFF (htWater 0)")
                     : (s.waterFrames == 0 ? std::string("dry")
                                           : fmt::format("{} frame(s) in water ({} held), {} link-frame(s) under, sub root / tip mean {:.2f} / {:.2f}, float dv max {:.1f} u/s, drag dv "
                                                         "max {:.1f} u/s, spell air cut {}",
                                                         s.waterFrames, s.heldFrames, s.waterLinks, s.subRootSum / s.waterFrames, s.subTipSum / s.waterFrames,
                                                         s.floatDvMaxU, s.dragDvMaxU, s.airCut) +
                                           (k.floatAlive > 0.f ? fmt::format(", (B126) her LIVING tail's float push x{:.2f} (htWaterFloatAlive): dv max {:.1f} u/s, {} link-frame(s)",
                                                                             k.floatAlive, s.aliveDvMaxU, s.aliveLinks)
                                                               : std::string()) +
                                           LiftText(s, k));
        auto mean = [](double a_sum, long long a_n) { return a_n > 0 ? a_sum / static_cast<double>(a_n) : 0.0; };
        const std::string eng = fmt::format(
            "ENGINE WIND TEST (tip vs its target, u, along the wind / across, dry frames outdoors with a Sky wind): ours OFF {} frame(s) {:+.2f} / {:+.2f} (an engine push = along "
            "> 0 well above across) | ours ON {} frame(s): vs her DRY target {:+.2f} / {:+.2f} (our own lean: the instrument moves), vs her wind target {:+.2f} / {:+.2f}",
            s.offN, mean(s.offAlong, s.offN), mean(s.offAcross, s.offN), s.onN, mean(s.onDryAlong, s.onN), mean(s.onDryAcross, s.onN), mean(s.onAlong, s.onN),
            mean(s.onAcross, s.onN));
        const float cmp[3] = { g_top.fOk ? g_top.f.d[0] : g_top.dSky[0], g_top.fOk ? g_top.f.d[1] : g_top.dSky[1], 0.f };
        std::string t = fmt::format(" | (B124) WEATHER over {} frame(s): Sky wind mean {:.2f} ({:.2f}..{:.2f}) toward {:.0f} deg (compass), smoothed {:.2f}; her gate {}; wind {} | "
                                    "water {} | cost {:.2f} us / frame (max {:.1f}) | {}",
                                    s.frames, s.skySum / n, s.skyMin, s.skyMax, L::CompassDeg(cmp), g_top.fOk ? g_top.f.mag / L::kFullWindU : 0.f,
                                    L::WindGateName(s.gate), wind, water, s.usSum / n, s.usMax, eng);

        s.frames = s.openFrames = s.windFrames = s.waterFrames = s.heldFrames = s.leanN = 0;
        s.skySum = s.leanSum = s.subRootSum = s.subTipSum = s.usSum = s.usMax = 0.0;
        s.skyMin = 9.f;
        s.skyMax = -1.f;
        s.leanMax = s.floatDvMaxU = s.dragDvMaxU = s.gustMax = 0.f;
        s.aliveDvMaxU = 0.f;
        s.aliveLinks  = 0;
        for (double& d : s.liftSum) d = 0.0;
        s.tipUnderSum = s.rootUnderSum = 0.0;
        s.tipUnderMin = 1e9f;
        s.liftFrames = s.tipFrames = 0;
        s.gustMin = 9.f;
        s.windFree = s.waterLinks = s.airCut = 0;
        s.offN = s.onN = 0;
        s.offAlong = s.offAcross = s.onAlong = s.onAcross = s.onDryAlong = s.onDryAcross = 0.0;
        return t;
    }
}
