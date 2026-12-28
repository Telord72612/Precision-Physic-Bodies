// PcwCheck.h - the self-test of the Private Collider Worlds at the main menu (declarations)
#pragma once
#include <atomic>
#include <cstddef>
#include <cstdint>

namespace PcwCheck {
    inline std::atomic<bool> g_open{ false };

    void Arm();
    void AtJoin();
    void OnFrame();
    void NoteLoad();

    void NoteWorkerLost();

    void NoteFault(std::uint32_t a_code, std::uint64_t a_addr, std::uint64_t a_base, const char* a_during);

    void ConsoleCheck(char* a_out, std::size_t a_cap);

    struct Last {
        std::uint32_t no{ 0 };
        int           reason{ -1 };
        int           brk{ 0 };
        std::uint32_t miss{ 0 };
        bool          running{ false }, open{ false };
        int           worlds{ 0 };
    };
    Last LastRun();
}
