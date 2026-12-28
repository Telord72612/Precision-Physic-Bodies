// FrameLanes.h - which thread runs what; releases held 3D on the main thread (declarations)
#pragma once
#include <cstdint>
#include <vector>

namespace FrameLanes {
    enum Seat : int {
        kSeatStep     = 0,
        kSeatPreDrive = 1,
        kSeatFrameCb  = 2,
        kSeatCount    = 3
    };

    void Install();
    bool Installed();
    void NoteSeat(Seat s);
    void NoteStep(double ms);
    void NoteFrameCallback(bool entering);

    std::int64_t PpbStepBegin();
    void         PpbStepEnd(bool a_measure, std::int64_t a_begin, std::uint32_t a_who);

    std::uint32_t MainTid();
    struct LaneTotals {
        std::uint64_t valid, phys, cb, seat, seatAfterRender, emptySecs;
        double        renderMs, emptyMs, cbRunMs, seatAfterPhysMs, seatEndVsRenderMs, seatToCbMs, seatRunMs, emptyMinSecMs;
    };
    void ReadLaneTotals(LaneTotals& a_out);
    void ResetEmptyMin();

    enum CycleField : int { kCyWallUs = 0, kCyRender, kCyPreUs, kCyRenderUs, kCyPostUs, kCyWaitUs, kCyPhysUs, kCyPhysN, kCyStepN, kCyCbUs, kCyCbN, kCycleFields };
    bool LastCycle(std::uint32_t (&a_out)[kCycleFields], std::uint32_t& a_seq);

    void RenderStampsNow(std::int64_t& a_e5, std::int64_t& a_e6);

    struct HeldTree {
        RE::NiPointer<RE::NiAVObject>              root;
        std::vector<RE::NiPointer<RE::NiAVObject>> nodes;
        template <class T>
        void Take(RE::NiPointer<T>& a_n)
        {
            if (a_n) nodes.emplace_back(std::move(a_n));
        }
        [[nodiscard]] bool Empty() const { return !root && nodes.empty(); }
    };
    bool HeldListOn();
    void DeferRelease(HeldTree&& a_tree);
    bool SeatInstalled();
    void HeldLoadSeat(bool a_begin);

    void DeferRefRelease(RE::NiPointer<RE::TESObjectREFR>&& a_ref);
    void RefLoadSeat();
}
