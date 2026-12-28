// DiskReuseRule.h - rules and helpers without a Havok body of their own
#pragma once

#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace DiskReuseRule {
    struct Key {
        const void*        file{ nullptr };
        std::string        fileKey;
        float              weight{ 0.f };
        int                slider{ 0 };
        bool               mixed{ false };
        bool               male{ false };
        const void*        skin{ nullptr };
        const void*        race{ nullptr };
        const void*        npc{ nullptr };
        std::vector<float> strRec, uvRec;
        std::vector<float> knobs;
    };
    inline bool SameBits(float a_a, float a_b) { return std::memcmp(&a_a, &a_b, sizeof a_a) == 0; }
    inline bool SameBits(const std::vector<float>& a_a, const std::vector<float>& a_b)
    {
        return a_a.size() == a_b.size() && (a_a.empty() || std::memcmp(a_a.data(), a_b.data(), a_a.size() * sizeof(float)) == 0);
    }

    inline const char* Differs(const Key& a_last, const Key& a_now)
    {
        if (a_last.file != a_now.file || a_last.fileKey != a_now.fileKey) return "her body file";
        if (!SameBits(a_last.weight, a_now.weight) || a_last.slider != a_now.slider || a_last.mixed != a_now.mixed) return "her weight / its slider";
        if (a_last.male != a_now.male) return "the sex route";
        if (a_last.skin != a_now.skin || a_last.race != a_now.race || a_last.npc != a_now.npc) return "her skin / race / base";
        if (!SameBits(a_last.strRec, a_now.strRec)) return "her RaceMenu values";
        if (!SameBits(a_last.uvRec, a_now.uvRec)) return "her RaceMenu UV values";
        if (!SameBits(a_last.knobs, a_now.knobs)) return "a measure knob";
        return "";
    }
}
