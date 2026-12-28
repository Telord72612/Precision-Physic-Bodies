// AirMovers.h - spells, shouts, breath and arrows as moving air (declarations)
#pragma once

#include <cstdint>
#include "AirLaw.h"

namespace PpbAir {

    void OnFrame(float a_dt);

    void ClearOnLoad();

    void InstallHitSink();

    const PpbAirLaw::Mover* Movers(std::uint32_t& a_n);

    float TailShare();

    void NotePush(std::uint32_t a_i, std::uint32_t a_npc, const char* a_name, int a_piece, float a_dv, float a_dist, float a_k);

    float HairShare();

    float CapeShare();

    std::uint32_t AirFlags();

    void NotePublish(bool a_hostOn, bool a_late, std::uint32_t a_movers);
}
