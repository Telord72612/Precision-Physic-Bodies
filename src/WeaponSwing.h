// WeaponSwing.h - sheathed and held weapons as solid objects (declarations)
#pragma once

#include <cstdint>

namespace PpbBreast::Engine { struct ShapeRead; }

namespace PpbWeapon {

    void  OnFrame(float a_dt);

    int   FilterDecision(std::uint32_t a_infoA, std::uint32_t a_infoB);

    void* ActiveBodyOf(std::uint32_t a_refId);

    void  ClearOnLoad();

    constexpr int kContactMax = 1024;
    int   ContactCloudOf(std::uint32_t a_refId, int a_cfCls, float* a_xyz, int a_max, std::uint64_t& a_ver, std::uint64_t& a_nameKey);

    inline std::uint64_t ContactNameKey(const char* a_name) {
        std::uint64_t h = 1469598103934665603ull;
        for (const char* p = a_name; p && *p; ++p) { h ^= static_cast<unsigned char>(*p); h *= 1099511628211ull; }
        return h;
    }

    struct CensusSeg { float a[3], b[3], r; std::uint8_t item; };

    int  CensusSegsOf(std::uint32_t a_refId, const CensusSeg** a_out);

    struct CensusGap { float hairU{ 1e9f }, clothU{ 1e9f }, shapeU{ 1e9f }; std::uint32_t hairGroup{ 0 }, clothGroup{ 0 }; };
    struct CensusPcw { int nHair{ 0 }, nCloth{ 0 }, nShape{ 0 }, hairGroups{ 0 }; };

    void CensusBook(std::uint32_t a_refId, std::uint32_t a_pcwGen, const CensusPcw& a_pcw, const CensusGap* a_g, int a_nItems, double a_us);

    float GapToShape(const float a_a[3], const float a_b[3], float a_rM, const PpbBreast::Engine::ShapeRead& a_sr, const float a_R[9], const float a_P[3]);

    constexpr int kBackSlots = 6;
    constexpr int kHeldMax = 2 + kBackSlots;
    struct HeldSrc { void* hk; float R[9]; float P[3]; bool back{ false }; };

    int  HeldOf(std::uint32_t a_refId, HeldSrc* a_out, int a_max, RE::Actor* a_actor = nullptr);
    int  TakeRetiredHeld(std::uint32_t a_refId, void** a_out, int a_max);

    int  HipSplitOf(std::uint32_t a_refId, HeldSrc* a_out, int a_max);
}
