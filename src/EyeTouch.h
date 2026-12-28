// EyeTouch.h - an NPC closes the eye that is touched (declarations)
#pragma once
#include <cstdint>

namespace RE { class Actor; }

namespace EyeTouch {

    void Sense(RE::Actor* a);

    void Tick();

    int  VizPoints(RE::Actor* a, float a_out[][3], int a_max);

    void ClearOnLoad();

    void Forget(std::uint32_t a_fid);

    bool EyeCentres(RE::Actor* a, float a_out[2][3]);

    void CumEye(std::uint32_t a_fid, int a_side, float a_holdS);

    bool Reads(std::uint32_t a_fid);

    bool OnEye(std::uint32_t a_fid, int a_hand, int& a_side);
}
