// HavokPelvis.h - the Havok openings (declarations)
#pragma once

#include <cstdint>

namespace PpbPelvis {

    void OnFrame(float a_dt, bool a_rigHost);

    int PcwPairDecision(std::uint32_t a_wordA, std::uint32_t a_wordB, bool a_levelTwo);

    bool  OpeningStands(std::uint32_t a_actorId, int a_kind);
    float Openness(std::uint32_t a_actorId, int a_kind);

    void NoteWorldLeaving(std::uint32_t a_actorId, void* a_hkpWorld, bool a_ok);

    void NoteBreastLeaving(std::uint32_t a_actorId, void* a_hkpWorld, const char* a_why);

    void NoteHomeStands(std::uint32_t a_actorId);
    void NoteWornChanged(std::uint32_t a_actorId);

    void NoteWorldShift(std::uint32_t a_actorId, void* a_hkpWorld, const float a_dM[3]);

    void ClearOnLoad();

    int LiveCount();

    std::uint8_t OpeningCapCode();

    constexpr int kStrandTips = 9, kStrandWomen = 15;
    struct StrandWoman {
        std::uint32_t id{ 0 };
        float         lenU{ 0.f };
        bool          tipIn[kStrandTips]{};
        float         tipInU[kStrandTips]{};
        float         tipDistU[kStrandTips]{};
        bool          clitOk{ false };
        bool          clitFinger{ false };
        float         clitA[3]{}, clitB[3]{}, clitR{ 0.f };
    };
    int StrandWomen(const float (*a_tipU)[3], const bool* a_tipOk, StrandWoman* a_out, int a_max);

    struct GuideCanalOut {
        std::uint32_t id{ 0 };
        char          name[64]{};
        int           kind{ -1 };
        bool          inside{ false };
        float         mouthU[3]{}, endU[3]{};
        float         distU{ 0.f };
        float         inU{ 0.f }, radialU{ 0.f };
        float         lenU{ 0.f }, ringU{ 0.f }, wallU{ 0.f };
        float         scale{ 1.f };
        int           women{ 0 };

        bool          holeOk{ false };
        float         holeU[3]{};
        float         holeDistU{ 0.f }, holeRadialU{ 0.f }, holeOpenU{ 0.f };
        int           holeN{ 0 };

        bool          byLine{ false };
        float         crossU{ -1.f };
        bool          inWalls{ false };
    };

    struct HisWas {
        std::uint32_t her{ 0 };
        int           kind{ -1 };
    };

    bool GuideCanal(const float a_tipU[3], float a_reachU, GuideCanalOut& o, const float* a_baseU = nullptr, HisWas* a_was = nullptr);

    struct CanalLineOut {
        bool  ok{ false };
        float inBaseU{ 0.f }, inTipU{ 0.f };
        float offBaseU[2]{}, offTipU[2]{};
        float lenU{ 0.f }, wallU{ 0.f };
    };
    bool CanalLine(std::uint32_t a_actorId, int a_kind, const float a_baseU[3], const float a_tipU[3], CanalLineOut& o);

    struct HisOpeningOut {
        int          kind{ -1 };
        int          level{ 0 }, levels{ 0 };
        float        inU{ 0.f }, lenU{ 0.f };
        float        pct{ 0.f };
        float        crossU{ 0.f }, wallU{ 0.f };
        float        radialU{ 0.f };
        CanalLineOut line;
    };
    constexpr int kWasHers = -2;
    int HisOpening(std::uint32_t a_actorId, const float a_baseU[3], const float a_tipU[3], int a_was, HisOpeningOut& o);
}
