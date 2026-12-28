// HavokMeter.h - measures the time of the game's Havok step
#pragma once
#include <atomic>
#include <cstddef>
#include <cstdint>

namespace HavokMeter {

    namespace detail {
        inline std::atomic<bool>          g_on{ false };
        inline std::atomic<bool>          g_stepHook{ false };
        inline std::atomic<std::int64_t>  g_stepTicks{ 0 };
        inline std::atomic<std::uint32_t> g_stepCalls{ 0 };
    }

    inline bool On() { return detail::g_on.load(std::memory_order_relaxed); }

    inline void NoteStep(std::int64_t a_ticks)
    {
        detail::g_stepTicks.fetch_add(a_ticks, std::memory_order_relaxed);
        detail::g_stepCalls.fetch_add(1, std::memory_order_relaxed);
    }

    inline void NoteStepHookInstalled() { detail::g_stepHook.store(true, std::memory_order_relaxed); }

    void ConsoleToggle(char* a_out, std::size_t a_outSz);

    void OnFrame();
}
