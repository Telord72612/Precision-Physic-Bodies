// RmTagPin.h - rules and helpers without a Havok body of their own
#pragma once

#include <cmath>

#include "RmTag.h"

namespace RmTagPin {

    inline const char* Keep(const char* a_text, int& o_users) {
        const auto* const s = new RE::BSFixedString(a_text);
        const char* const p = s->data();
        o_users             = -1;
        if (!RmTag::Plausible(p)) return nullptr;
        const std::uint16_t f = reinterpret_cast<const RE::BSStringPool::Entry*>(p - sizeof(RE::BSStringPool::Entry))->_flags;
        o_users               = static_cast<int>(f & RE::BSStringPool::Entry::kRefCountMask) - 1;
        return p;
    }

    inline void AtInputLoaded(float a_key) {
        static bool s_done = false;
        if (s_done) return;
        s_done = true;
        if (std::isfinite(a_key) && a_key < 0.5f) {
            SKSE::log::info("RMTAG PIN: off (rmTagPin 0) - RaceMenu's two tag names land where the game puts them");
            return;
        }
        int               uB = 0, uS = 0;
        const char* const b  = Keep("BODYTRI", uB);
        const char* const s  = Keep("SHAPEDATA", uS);
        if (!b || !s) {
            SKSE::log::warn("RMTAG PIN: a name could not be made - nothing is pinned");
            return;
        }
        const auto kB = reinterpret_cast<std::uint64_t>(b), kS = reinterpret_cast<std::uint64_t>(s);
        const auto who = [](int a_n) { return a_n <= 0 ? std::string("made by PPB now") : fmt::format("already there, {} other user(s)", a_n); };
        SKSE::log::info("RMTAG PIN: (B109) RaceMenu's two mesh tag names, kept for this session: BODYTRI 0x{:X} ({}), SHAPEDATA 0x{:X} ({}), {:.3f} MB apart | RaceMenu's sort (32-bit) and its search "
                        "(64-bit) order them the same way: {} [rmTagPin 1]",
                        kB, who(uB), kS, who(uS), static_cast<double>(kB > kS ? kB - kS : kS - kB) / 1048576.0,
                        RmTag::OrdersAgree(kB, kS) ? "agree - a new shape on a body already on her can follow" : "DISAGREE - nothing more is done (RMTAG PREDICTION says what follows)");
    }
}
