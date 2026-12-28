// HavokShlong.h - the Havok shaft of the player and of NPCs (declarations)
#pragma once

#include <cstdint>

#include "ShaftSegs.h"

namespace PPBRW { class IRigWorldInterface1; }
namespace RE { class Actor; }

namespace PpbShlong {

    void OnFrame(float a_dt);

    int  FilterDecision(std::uint32_t a_infoA, std::uint32_t a_infoB);

    void HostTick(PPBRW::IRigWorldInterface1* a_iface, bool a_hostOn, std::uint64_t a_frame);

    void TenantClearOnLoad();

    void ClearOnLoad();

    void ReadSavedSwaps(const char* a_save, std::uint32_t a_len);

    bool Owns(std::uint32_t a_actorId);

    bool PlayerGrabHeld(float& a_creditMs);

    void NoteHiggsSeats();

    bool FirstPersonHandU(int a_hand, float o[3]);
    void PreVrikCapture();
    void PreVrikHandWrite();

    bool PlayerOneBody();

    int  PlayerShaftBodies(void* a_out[], int a_max);

    bool PlayerShaftCapsU(ShaftSegs::Caps& a_out);

    struct FurnTotals {
        std::uint32_t points{ 0 }, found{ 0 }, back{ 0 }, toi{ 0 };
        std::uint32_t wish{ 0 }, belt{ 0 };
        int           hook{ 0 };
        std::uint32_t frames{ 0 }, touch{ 0 }, deep{ 0 }, thru{ 0 };
        std::uint32_t none{ 0 }, ruleFrames{ 0 }, seated{ 0 };
        int           keyed{ 0 }, rule{ 0 }, bodies{ 0 };
    };
    void ReadFurnTotals(FurnTotals& a_out);

    bool PlayerHoldsShaft(int a_hand);

    void OCumStopTick(RE::Actor* a_actor);

    bool  IsOCumDrop(std::uint32_t a_projFormId);

    int   FluidNo(const float a_from[3], float& a_nearU);
    bool  OCumHere();
    float OCumHairK();
}
