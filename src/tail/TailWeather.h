// TailWeather.h - wind and water on tails (declarations)
#pragma once

#include "WeatherLaw.h"

#include <cstdint>
#include <string>

namespace RE { class Actor; }

namespace TailWx {
    constexpr int kSlots = 32;

    void FrameTop(float a_dt, bool a_logs);

    void Begin(PpbWeatherLaw::DriveFrame& a_o, int a_slot, RE::Actor* a_actor);

    void Links(PpbWeatherLaw::DriveFrame& a_o, const float a_com[5][3], const float a_v[5][3], const float a_g[3]);
    void Droop(PpbWeatherLaw::DriveFrame& a_o, const float a_com[5][3], const float a_piv[5][3], const float a_R[5][9], const float a_m[5], const float a_I[5],
               const float a_wp[5], const float a_g[3], float a_weight, float a_ramp, int a_mode);
    void AfterAir(PpbWeatherLaw::DriveFrame& a_o, float a_V[5][3], float a_W[5][3], int a_mode, float a_ramp, const float a_g[3], float a_dt);

    void Lift(PpbWeatherLaw::DriveFrame& a_o, const float a_RA[9], const float a_P0[3], const float a_piv[5][3], const float a_com[5][3], const float a_tipU[3], float a_ramp, int a_mode,
              const float a_R4[9], const float a_P4[3], float a_aim[5][9]);

    void End(int a_slot, const PpbWeatherLaw::DriveFrame& a_o);

    void NoteTip(int a_slot, const float a_te[3], const float a_RA[9], const float a_aim[5][9], const float a_sDroop[5][3], const float a_p0[3],
                 const float a_pivB[5][3], const float a_tuU[3], const float a_R4[9], const float a_p4[3]);

    void OnBuild(int a_slot, std::uint32_t a_id, const char* a_name, const char* a_species, bool a_log);

    std::string StatsText(int a_slot);
}
