// StandpointAPI.h - the StandPoint mod's own interface
#pragma once

#include <cstdint>

namespace StandpointAPI {

    struct SlotResult {
        bool          found;
        std::int32_t  failCode;
        float         x, y, z;
        float         headingDegrees;
        std::int32_t  markerIndex;
        float         quality;
        std::uint8_t  reserved[24];
    };
    static_assert(sizeof(SlotResult) == 56, "SlotResult layout is part of the ABI");

    struct IStandpoint1 {

        virtual unsigned int GetBuildNumber() = 0;

        virtual bool SolveSlot(std::uint32_t targetFormID, std::int32_t relation,
                               std::uint32_t agentFormID, float standoffUnits,
                               SlotResult& out) = 0;

        virtual std::int32_t GetFurnitureMarkerCount(std::uint32_t targetFormID) = 0;

        virtual bool GetFurnitureMarkerInfo(std::uint32_t targetFormID,
                                            std::int32_t markerIndex, float (&info)[7]) = 0;
    };

    struct MoveRequest {
        std::uint32_t who;
        std::uint32_t where;
        float         distanceCm;
        float         facing;
        float         orientation;
        float         pose;
        float         holdSeconds;
        float         close;
        float         open9;
        float         open10;
    };
    static_assert(sizeof(MoveRequest) == 40, "MoveRequest layout is part of the ABI");

    struct MoveResult {
        std::uint32_t who;
        std::uint32_t where;
        float         distanceCm;
        float         facing;
        float         orientation;
        char          outcome;

        char          pad[3];
        float         detail;
        float         open8;
        float         open9;
        float         open10;
    };
    static_assert(sizeof(MoveResult) == 40, "MoveResult layout is part of the ABI");

    enum MoveDetail : std::int32_t {
        kDetailClean        = 0,
        kDetailNoSlot       = 1,
        kDetailTimeout      = 2,
        kDetailReleased     = 3,
        kDetailDanger       = 4,
        kDetailLeash        = 5,
        kDetailReplaced     = 6,
        kDetailPlayerBump   = 7,
        kDetailPlayerGrab   = 8,
        kDetailArrivedShort = 9,
        kDetailBadRequest   = 10,
        kDetailNotReady     = 11,
        kDetailGameLoaded   = 12,
        kDetailNoSession    = 13,
        kDetailEnded        = 14,
        kDetailStrayed      = 15,
        kDetailGlided       = 16,
        kDetailNoWay        = 17,
    };

    using MoveCallback = void (*)(std::uint32_t handle, const MoveResult& result, void* user);

    struct IStandpoint2 : IStandpoint1 {

        virtual std::uint32_t RequestMove(const MoveRequest& request, MoveCallback callback, void* user) = 0;
    };

    struct StandpointMessage {
        enum : std::uint32_t { kGetInterface = 0x53545054 };
        void* (*GetApiFunction)(unsigned int revision) = nullptr;
    };

}
