// MtpProbe.h - rules and helpers without a Havok body of their own
#pragma once
#include <atomic>
#include <cstdint>
#include <cstring>
#include <intrin.h>

namespace MtpProbe {
    inline bool                       g_armed = false;
    inline std::atomic<std::uint32_t> g_stepTid{ 0 };
    inline std::atomic<bool>          g_offThread{ false };
    inline std::atomic<std::uint64_t> g_steps{ 0 };
    inline std::atomic<std::uint64_t> g_threaded{ 0 };

    __forceinline std::uint32_t Tid() { return static_cast<std::uint32_t>(__readgsdword(0x48)); }

    __forceinline void FilterNote() {
        if (!g_armed) return;
        const std::uint32_t s = g_stepTid.load(std::memory_order_relaxed);
        if (s != 0 && s != Tid() && !g_offThread.load(std::memory_order_relaxed)) g_offThread.store(true, std::memory_order_relaxed);
    }

    __forceinline void StepIn() {
        if (g_armed) g_stepTid.store(Tid(), std::memory_order_relaxed);
    }
    __forceinline void StepOut() {
        if (!g_armed) return;
        g_steps.fetch_add(1, std::memory_order_relaxed);
        if (g_offThread.exchange(false, std::memory_order_relaxed)) g_threaded.fetch_add(1, std::memory_order_relaxed);
        g_stepTid.store(0, std::memory_order_relaxed);
    }

    inline constexpr std::uint8_t kStub[8] = { 0xFF, 0x25, 0x02, 0x00, 0x00, 0x00, 0xCC, 0xCC };
    enum : int {
        kRcStock      = 0,
        kRcMtp        = 1,
        kRcOther      = -1,
        kRcInModule   = -2,
        kRcUnreadable = -3,
        kRcStubBytes  = -4,
        kRcPtrOwner   = -5,
        kRcHead       = -6,
        kRcGameCall   = -7,
    };
    inline const char* RcText(int a_rc) {
        switch (a_rc) {
        case kRcStock:      return "the game's own call";
        case kRcMtp:        return "Multithreaded Physics NG's stub";
        case kRcOther:      return "another target, pcwWithMtp off";
        case kRcInModule:   return "its target lies inside a module - not that mod's stub";
        case kRcUnreadable: return "its target cannot be read";
        case kRcStubBytes:  return "its target's bytes are not that mod's jump stub (FF 25 02 00 00 00 CC CC)";
        case kRcPtrOwner:   return "the stub does not lead into MultithreadedPhysicsNG.dll";
        case kRcHead:       return "the router constructor's own first 15 bytes differ";
        case kRcGameCall:   return "the game's thread object does not call the router constructor at module+0xE4DC37";
        default:            return "?";
        }
    }

    inline int RouterCallVerdict(bool a_toCtor, bool a_coexist, bool a_inModule, const std::uint8_t* a_stub16, const char* a_ptrOwnerLower, bool a_headOk,
                                 bool a_gameCallOk) {
        if (a_toCtor) return kRcStock;
        if (!a_coexist) return kRcOther;
        if (a_inModule) return kRcInModule;
        if (!a_stub16) return kRcUnreadable;
        if (std::memcmp(a_stub16, kStub, sizeof(kStub)) != 0) return kRcStubBytes;
        if (!a_ptrOwnerLower || std::strcmp(a_ptrOwnerLower, "multithreadedphysicsng.dll") != 0) return kRcPtrOwner;
        if (!a_headOk) return kRcHead;
        if (!a_gameCallOk) return kRcGameCall;
        return kRcMtp;
    }

    inline int SimTypeToBuild(int a_read, bool a_coexist, int a_path) { return (a_read == 3 && a_coexist && a_path == kRcMtp) ? 2 : a_read; }
}
