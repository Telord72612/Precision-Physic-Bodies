// StandLink.h - link to the StandPoint mod (developer tests) (declarations)
#pragma once
#include <cstddef>
#include <cstdint>

namespace StandLink {

    struct Setup {
        char  walker[64];
        char  target[64];
        char  anim[64];
        char  animEnd[64];
        float distCm;
        float animEveryS;
        int   pose;
    };

    void ReadSetup(Setup& a_out);

    bool Ready(std::uint32_t* a_version, char* a_why, std::size_t a_cap);

    struct Pair {
        std::uint32_t walker, target;
        char          walkerName[64], targetName[64];
        char          walkerHow[96], targetHow[96];
        float         apartU, walkerToPlayerU, targetToPlayerU;
        int           candidates;
    };

    bool Pick(const Setup& a_setup, Pair& a_out, char* a_why, std::size_t a_cap);

    struct Line   { std::uint32_t who, where; float distCm, facing, orient, pose, holdS, close; };
    struct Answer {
        std::uint32_t ticket;
        std::uint8_t  kind;
        char          letter;
        std::int32_t  detail;

        std::uint32_t who, where;
        float         distCm, facing, orient;
    };

    std::uint32_t Post(const Line& a_line);
    std::uint32_t Anim(std::uint32_t a_who, const char* a_event);
    bool          Poll(Answer& a_out);

    bool          Apart(std::uint32_t a_a, std::uint32_t a_b, float& a_apartU, float& a_aToPlayerU, float& a_bToPlayerU);
    void          Forget();
}
