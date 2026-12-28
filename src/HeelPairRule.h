// HeelPairRule.h - rules and helpers without a Havok body of their own
#pragma once

#include <cstdint>

namespace HeelPairRule {
    constexpr std::uint64_t kNone = ~0ull;

    inline std::uint64_t File(std::uint64_t a_carriedFrame, std::uint64_t a_frame, bool a_armed, bool a_used) {
        return (a_armed && a_used) ? a_frame : a_carriedFrame;
    }

    inline bool Paired(std::uint64_t a_carriedFrame, std::uint64_t a_fn) {
        return a_carriedFrame != kNone && a_carriedFrame + 1 >= a_fn;
    }
}
