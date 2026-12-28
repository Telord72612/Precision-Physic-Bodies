// FrameLanes.cpp - which thread runs what; releases held 3D on the main thread
#include "PCH.h"
#include "FrameLanes.h"
#include "PcwCheck.h"
#include "Ini.h"
#include "HopLog.h"
#include "RigWorld.h"

#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <utility>
#include <vector>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>

namespace logger = SKSE::log;

namespace PerfSys { void MarkDrawn(); }

namespace {

    constexpr std::uintptr_t kSiteE5     = 0x1321DB1;
    constexpr std::uintptr_t kSiteE6     = 0x5B9B34;
    constexpr std::uintptr_t kSiteJoin   = 0x5BB19E;
    constexpr std::uintptr_t kFnEvent    = 0xC7D260;
    constexpr std::uintptr_t kFnJoin     = 0x57CBA0;
    constexpr std::uintptr_t kFnUpdate   = 0xDFB460;
    constexpr std::size_t    kUpdateSlot = 0x32;
    constexpr std::uintptr_t kVtWorld    = 0x1823978;
    constexpr std::uintptr_t kVtWorldM   = 0x1829B88;

    constexpr auto kRelaxed = std::memory_order_relaxed;

    std::atomic<bool> g_installed{ false };

    std::atomic<bool> g_seatInstalled{ false };
    double            g_msPerTick   = 0.0;
    std::int64_t      g_ticksPerSec = 1;

    inline std::int64_t Now()
    {
        LARGE_INTEGER t;
        ::QueryPerformanceCounter(&t);
        return t.QuadPart;
    }

    struct TidSet {
        std::atomic<std::uint32_t> id[8]{};
        std::atomic<std::uint32_t> more{ 0 };

        void Note(std::uint32_t t)
        {
            for (auto& s : id) {
                std::uint32_t cur = s.load(kRelaxed);
                if (cur == t) return;
                if (cur == 0) {
                    if (s.compare_exchange_strong(cur, t, kRelaxed)) return;
                    if (cur == t) return;
                }
            }
            more.store(1, kRelaxed);
        }
        void Format(char* out, std::size_t cap) const
        {
            std::size_t n = 0;
            out[0] = 0;
            for (const auto& s : id) {
                const std::uint32_t v = s.load(kRelaxed);
                if (!v || n + 12 >= cap) continue;
                n += static_cast<std::size_t>(std::snprintf(out + n, cap - n, "%s%u", n ? " " : "", v));
            }
            if (more.load(kRelaxed) && n + 4 < cap) std::snprintf(out + n, cap - n, " +");
        }
    };

    std::atomic<std::uint32_t> g_mainTid{ 0 };
    std::uint32_t              g_installTid = 0;

    std::atomic<std::int64_t>  g_e5{ 0 };
    std::atomic<std::int64_t>  g_e6{ 0 };
    std::atomic<std::uint32_t> g_n5{ 0 }, g_n6{ 0 };
    std::atomic<std::uint32_t> g_e5OffMain{ 0 }, g_e6OffMain{ 0 };

    std::atomic<std::uint32_t> g_updTid{ 0 };
    std::atomic<std::int64_t>  g_physIn{ 0 };
    std::atomic<std::int64_t>  g_physOut{ 0 };
    std::atomic<std::int64_t>  g_physTicks{ 0 };
    std::atomic<std::uint32_t> g_physN{ 0 };
    std::atomic<std::uint32_t> g_physOverlap{ 0 };
    TidSet                     g_physTids;

    std::atomic<std::uint32_t> g_stepN{ 0 };
    std::atomic<std::int64_t>  g_stepMicro{ 0 };

    std::atomic<std::int64_t>  g_cbIn{ 0 };
    std::atomic<std::int64_t>  g_cbOut{ 0 };
    std::atomic<std::uint32_t> g_cbN{ 0 };

    std::atomic<std::int64_t>  g_ppbStep[2]{};
    std::atomic<std::uint64_t> g_ppbTop[2]{};
    std::atomic<std::uint32_t> g_ppbLong{ 0 };
    thread_local std::uint32_t t_ppbWho = 0;

    struct SeatCount {
        std::atomic<std::uint32_t> calls{ 0 };
        std::atomic<std::uint32_t> onUpd{ 0 };
        std::atomic<std::uint32_t> duringUpd{ 0 };
        std::atomic<std::uint32_t> onMain{ 0 };
        TidSet                     tids;
    };
    SeatCount g_seat[FrameLanes::kSeatCount];
    const char* const kSeatName[FrameLanes::kSeatCount] = {
        "step hook (= HIGGS PrePhysicsStep seat)", "pre-drive hook", "PPB frame callback"
    };

    using EventFn  = std::uintptr_t (*)(std::uintptr_t);
    using JoinFn   = void (*)();
    using UpdateFn = std::uintptr_t (*)(void*, std::uintptr_t, std::uintptr_t, std::uintptr_t);

    EventFn  s_origE5   = nullptr;
    EventFn  s_origE6   = nullptr;
    JoinFn   s_origJoin = nullptr;
    UpdateFn s_origUpdW = nullptr;
    UpdateFn s_origUpdM = nullptr;

    std::uintptr_t Event5Hook(std::uintptr_t a)
    {
        std::int64_t zero = 0;
        g_e5.compare_exchange_strong(zero, Now(), kRelaxed);
        g_n5.fetch_add(1, kRelaxed);
        const std::uint32_t mainTid = g_mainTid.load(kRelaxed);
        if (mainTid && ::GetCurrentThreadId() != mainTid) g_e5OffMain.fetch_add(1, kRelaxed);
        return s_origE5(a);
    }

    std::uintptr_t Event6Hook(std::uintptr_t a)
    {
        g_e6.store(Now(), kRelaxed);
        g_n6.fetch_add(1, kRelaxed);
        const std::uint32_t mainTid = g_mainTid.load(kRelaxed);
        if (mainTid && ::GetCurrentThreadId() != mainTid) g_e6OffMain.fetch_add(1, kRelaxed);
        return s_origE6(a);
    }

    inline std::uintptr_t UpdateBody(UpdateFn orig, void* world, std::uintptr_t a2, std::uintptr_t a3, std::uintptr_t a4)
    {
        const std::uint32_t tid  = ::GetCurrentThreadId();
        const std::uint32_t prev = g_updTid.exchange(tid, kRelaxed);
        const bool nested = (prev == tid);
        if (prev != 0 && !nested) g_physOverlap.fetch_add(1, kRelaxed);
        g_physTids.Note(tid);
        const std::int64_t t0 = Now();
        if (!nested) {
            std::int64_t zero = 0;
            g_physIn.compare_exchange_strong(zero, t0, kRelaxed);
        }
        const std::uintptr_t r = orig(world, a2, a3, a4);
        const std::int64_t t1 = Now();
        if (!nested) {
            g_physOut.store(t1, kRelaxed);
            g_physTicks.fetch_add(t1 - t0, kRelaxed);
            g_physN.fetch_add(1, kRelaxed);
        }
        g_updTid.store(nested ? tid : 0, kRelaxed);
        if (!nested) RigWorld::SeatA0(world, a2);
        return r;
    }
    std::uintptr_t UpdateHookW(void* w, std::uintptr_t a2, std::uintptr_t a3, std::uintptr_t a4) { return UpdateBody(s_origUpdW, w, a2, a3, a4); }
    std::uintptr_t UpdateHookM(void* w, std::uintptr_t a2, std::uintptr_t a3, std::uintptr_t a4) { return UpdateBody(s_origUpdM, w, a2, a3, a4); }

    struct Acc {
        std::uint32_t frames = 0, valid = 0, over116 = 0, over223 = 0;
        std::int64_t  frameSum = 0, frameMax = 0;
        std::int64_t  preSum = 0, renderSum = 0, renderMax = 0, postSum = 0, sleepSum = 0, sleepMax = 0;
        std::uint32_t slept = 0;
        std::uint32_t physFrames = 0, physAfter = 0, steps[4] = { 0, 0, 0, 0 };
        std::int64_t  updSum = 0, updMax = 0, lateSum = 0, lateMin = 0, stickSum = 0, stickMax = 0;
        bool          haveLate = false, haveStick = false;
        std::uint32_t stepN = 0;
        std::int64_t  stepMicro = 0;
        std::uint32_t cbFrames = 0, cbPhysFrames = 0, tailN = 0, roomN = 0;
        std::int64_t  cbAfterPhysSum = 0, cbAfterE6Sum = 0, cbRunSum = 0, cbRunMax = 0, tailSum = 0, roomSum = 0;
        std::uint32_t n5 = 0, n6 = 0, nUpd = 0, nCb = 0, openAtJoin = 0;
        std::int64_t  ppbSum[2] = { 0, 0 }, ppbMax[2] = { 0, 0 };
        std::uint64_t ppbTop[2] = { 0, 0 };
        std::uint32_t ppbLong = 0;

        std::uint32_t seatN = 0, seatAfterN = 0, emptyN = 0;
        std::int64_t  seatAfterPhysSum = 0, seatAfterPhysMax = 0, seatEndSum = 0, seatEndMax = 0, seatToCbSum = 0, seatToCbMin = 0, seatRunSum = 0, emptySum = 0;
        bool          haveSeatEnd = false, haveSeatToCb = false;
    };

    std::atomic<std::uint64_t> g_ltValid{ 0 }, g_ltPhys{ 0 }, g_ltCb{ 0 }, g_ltSeat{ 0 }, g_ltSeatAfter{ 0 }, g_ltEmptySecs{ 0 };
    std::atomic<std::int64_t>  g_ltRender{ 0 }, g_ltEmpty{ 0 }, g_ltCbRun{ 0 }, g_ltSeatAfterPhys{ 0 }, g_ltSeatEnd{ 0 }, g_ltSeatToCb{ 0 }, g_ltSeatRun{ 0 };
    std::atomic<std::int64_t>  g_ltEmptyMinSec{ -1 };
    std::atomic<bool>          g_ltEmptyMinReset{ false };
    Acc           g_acc;
    std::int64_t  g_cycleStart  = 0;
    std::int64_t  g_windowStart = 0;
    std::uint32_t g_windows     = 0;
    std::atomic<std::uint32_t> g_joinOffMain{ 0 };

    std::atomic<std::uint32_t> g_lcSeq{ 0 };
    std::atomic<std::uint32_t> g_lc[FrameLanes::kCycleFields]{};
    inline std::uint32_t UsOf(std::int64_t a_ticks)
    {
        const double us = static_cast<double>(a_ticks) * g_msPerTick * 1000.0;
        return us <= 0.0 ? 0u : (us >= 4.0e9 ? 4000000000u : static_cast<std::uint32_t>(us + 0.5));
    }

    inline double Ms(std::int64_t ticks) { return static_cast<double>(ticks) * g_msPerTick; }
    inline double Avg(std::int64_t sum, std::uint32_t n) { return n ? Ms(sum) / static_cast<double>(n) : 0.0; }

    void Add(char* b, std::size_t cap, std::size_t& n, const char* fmt, ...)
    {
        if (n + 1 >= cap) return;
        va_list ap;
        va_start(ap, fmt);
        const int w = std::vsnprintf(b + n, cap - n, fmt, ap);
        va_end(ap);
        if (w > 0) n += (static_cast<std::size_t>(w) < cap - n) ? static_cast<std::size_t>(w) : (cap - n - 1);
    }

    void LogWindow(const Acc& a, double windowS)
    {
        char b[2200];
        std::size_t n = 0;
        Add(b, sizeof b, n, "LANES %.1fs: %u frames, frame avg %.2f max %.2f ms (over 11.6: %u, over 22.3: %u)",
            windowS, a.frames, Avg(a.frameSum, a.frames), Ms(a.frameMax), a.over116, a.over223);
        if (!a.valid) {
            Add(b, sizeof b, n, " | NO scene render seen in this window (menu / loading?) | stamps: event5 %u, event6 %u, "
                                "physics updates %u, frame callbacks %u", a.n5, a.n6, a.nUpd, a.nCb);
            logger::info("{}", static_cast<const char*>(b));
            return;
        }
        Add(b, sizeof b, n, " | MAIN: before-render %.2f + render %.2f (max %.2f) + after-render %.2f + waits-for-jobs %.2f "
                            "(waited in %u of %u, max %.2f)",
            Avg(a.preSum, a.valid), Avg(a.renderSum, a.valid), Ms(a.renderMax), Avg(a.postSum, a.valid),
            Avg(a.sleepSum, a.valid), a.slept, a.valid, Ms(a.sleepMax));
        if (a.physFrames) {
            Add(b, sizeof b, n, " | PHYSICS: update %.2f (max %.2f) in %u frames; steps per frame 0:%u 1:%u 2:%u 3+:%u, "
                                "step avg %.2f; starts %+.2f after render-open (min %+.2f); ends %+.2f vs render-end "
                                "(max %+.2f), AFTER render-end in %u of %u",
                Avg(a.updSum, a.physFrames), Ms(a.updMax), a.physFrames,
                a.steps[0], a.steps[1], a.steps[2], a.steps[3],
                a.stepN ? (static_cast<double>(a.stepMicro) / 1000.0) / static_cast<double>(a.stepN) : 0.0,
                Avg(a.lateSum, a.physFrames), Ms(a.lateMin), Avg(a.stickSum, a.physFrames), Ms(a.stickMax),
                a.physAfter, a.physFrames);
        } else {
            Add(b, sizeof b, n, " | PHYSICS: no update seen");
        }
        if (a.cbFrames) {
            Add(b, sizeof b, n, " | PPB FRAME CODE: starts %+.2f after render-end", Avg(a.cbAfterE6Sum, a.cbFrames));
            if (a.cbPhysFrames) Add(b, sizeof b, n, ", %+.2f after physics-end", Avg(a.cbAfterPhysSum, a.cbPhysFrames));
            Add(b, sizeof b, n, "; runs %.2f (max %.2f)", Avg(a.cbRunSum, a.cbFrames), Ms(a.cbRunMax));
            if (a.tailN) Add(b, sizeof b, n, "; jobs end %.2f after it (the %u frames main waited)", Avg(a.tailSum, a.tailN), a.tailN);
            if (a.roomN) Add(b, sizeof b, n, "; main reaches the join %+.2f after it (the %u frames main did not wait)",
                             Avg(a.roomSum, a.roomN), a.roomN);
        } else {
            Add(b, sizeof b, n, " | PPB FRAME CODE: not seen");
        }
        Add(b, sizeof b, n, " | per frame: event5 %.2f, event6 %.2f, updates %.2f, frame callbacks %.2f",
            static_cast<double>(a.n5) / a.frames, static_cast<double>(a.n6) / a.frames,
            static_cast<double>(a.nUpd) / a.frames, static_cast<double>(a.nCb) / a.frames);
        if (a.openAtJoin) Add(b, sizeof b, n, " | !! a physics update was still running at the join in %u frames", a.openAtJoin);

        if (a.seatN)
            Add(b, sizeof b, n, " | SECOND SEAT (%u frames): starts %+.2f after physics-end (max %+.2f), ends %+.2f vs render-end (largest %+.2f; AFTER render-end in "
                                "%u of %u), %.2f before PPB's frame code (min %.2f), runs %.2f; the empty time (physics-end -> render-end) %.2f",
                a.seatN, Avg(a.seatAfterPhysSum, a.seatN), Ms(a.seatAfterPhysMax), Avg(a.seatEndSum, a.seatN), Ms(a.seatEndMax), a.seatAfterN, a.seatN,
                Avg(a.seatToCbSum, a.seatN), Ms(a.seatToCbMin), Avg(a.seatRunSum, a.seatN), Avg(a.emptySum, a.emptyN));

        if (a.ppbSum[0])
            Add(b, sizeof b, n, " | PPB IN THE PHYSICS STEP: %.3f per frame (max %.2f in one frame, %.2f one NPC %08X); of it her capsules + measuring %.3f (max %.2f in one frame, "
                                "%.2f one NPC %08X; %u longer than 1 ms)",
                Avg(a.ppbSum[0], a.frames), Ms(a.ppbMax[0]), static_cast<double>(a.ppbTop[0] >> 32) * 1e-4, static_cast<std::uint32_t>(a.ppbTop[0]),
                Avg(a.ppbSum[1], a.frames), Ms(a.ppbMax[1]), static_cast<double>(a.ppbTop[1] >> 32) * 1e-4, static_cast<std::uint32_t>(a.ppbTop[1]), a.ppbLong);
        logger::info("{}", static_cast<const char*>(b));
    }

    void LogSeats()
    {
        char b[1600];
        std::size_t n = 0;
        Add(b, sizeof b, n, "LANES SEATS (since the last such line):");
        for (int i = 0; i < FrameLanes::kSeatCount; ++i) {
            auto& s = g_seat[i];
            const std::uint32_t calls = s.calls.exchange(0, kRelaxed);
            const std::uint32_t on    = s.onUpd.exchange(0, kRelaxed);
            const std::uint32_t dur   = s.duringUpd.exchange(0, kRelaxed);
            const std::uint32_t mainN = s.onMain.exchange(0, kRelaxed);
            char ids[128];
            s.tids.Format(ids, sizeof ids);
            Add(b, sizeof b, n, " %s %s: %u calls [inside the physics update, same thread %u | while an update ran on "
                                "ANOTHER thread %u | no update running %u | on the OS main thread %u] thread ids {%s}",
                i ? "||" : "", kSeatName[i], calls, on, dur, calls - on - dur, mainN, ids);
        }
        char pids[128];
        g_physTids.Format(pids, sizeof pids);
        Add(b, sizeof b, n, " || physics update thread ids {%s}; OS main (join) thread %u, install (kDataLoaded) thread %u; "
                            "event5 off-main %u, event6 off-main %u, join off-main %u, overlapping updates %u",
            pids, g_mainTid.load(kRelaxed), g_installTid,
            g_e5OffMain.load(kRelaxed), g_e6OffMain.load(kRelaxed), g_joinOffMain.load(kRelaxed), g_physOverlap.load(kRelaxed));
        logger::info("{}", static_cast<const char*>(b));
    }

    void OnJoin(std::int64_t tIn, std::int64_t tOut)
    {

        const std::int64_t  e5      = g_e5.exchange(0, kRelaxed);
        const std::int64_t  e6      = g_e6.exchange(0, kRelaxed);
        const std::uint32_t n5      = g_n5.exchange(0, kRelaxed);
        const std::uint32_t n6      = g_n6.exchange(0, kRelaxed);
        const bool          open    = g_updTid.load(kRelaxed) != 0;
        const std::int64_t  pIn     = g_physIn.exchange(0, kRelaxed);
        const std::int64_t  pOut    = g_physOut.exchange(0, kRelaxed);
        const std::int64_t  pTicks  = g_physTicks.exchange(0, kRelaxed);
        const std::uint32_t pN      = g_physN.exchange(0, kRelaxed);
        const std::uint32_t stepN   = g_stepN.exchange(0, kRelaxed);
        const std::int64_t  stepMic = g_stepMicro.exchange(0, kRelaxed);
        const std::int64_t  cbIn    = g_cbIn.exchange(0, kRelaxed);
        const std::int64_t  cbOut   = g_cbOut.exchange(0, kRelaxed);
        const std::uint32_t cbN     = g_cbN.exchange(0, kRelaxed);
        const std::int64_t  ppbT[2] = { g_ppbStep[0].exchange(0, kRelaxed), g_ppbStep[1].exchange(0, kRelaxed) };
        const std::uint64_t ppbU[2] = { g_ppbTop[0].exchange(0, kRelaxed), g_ppbTop[1].exchange(0, kRelaxed) };
        const std::uint32_t ppbL    = g_ppbLong.exchange(0, kRelaxed);
        std::int64_t        seatIn = 0, seatOut = 0;
        const bool          seat   = RigWorld::SeatTakeCycle(seatIn, seatOut);

        if (g_cycleStart == 0) {
            g_cycleStart  = tOut;
            g_windowStart = tOut;
            return;
        }

        Acc& a = g_acc;
        const std::int64_t frame = tOut - g_cycleStart;
        ++a.frames;
        a.frameSum += frame;
        if (frame > a.frameMax) a.frameMax = frame;
        const double frameMs = Ms(frame);
        if (frameMs > 11.6) ++a.over116;
        if (frameMs > 22.3) ++a.over223;
        a.n5 += n5; a.n6 += n6; a.nUpd += pN; a.nCb += cbN;
        if (open) ++a.openAtJoin;
        for (int i = 0; i < 2; ++i) {
            a.ppbSum[i] += ppbT[i];
            if (ppbT[i] > a.ppbMax[i]) a.ppbMax[i] = ppbT[i];
            if (ppbU[i] > a.ppbTop[i]) a.ppbTop[i] = ppbU[i];
        }
        a.ppbLong += ppbL;

        const bool valid = e5 && e6 && e5 <= e6 && e5 >= g_cycleStart && e6 <= tIn;
        if (valid) {
            ++a.valid;
            const std::int64_t render = e6 - e5, sleep = tOut - tIn;
            a.preSum    += e5 - g_cycleStart;
            a.renderSum += render;
            if (render > a.renderMax) a.renderMax = render;
            a.postSum   += tIn - e6;
            a.sleepSum  += sleep;
            if (sleep > a.sleepMax) a.sleepMax = sleep;
            const bool slept = Ms(sleep) > 0.05;
            if (slept) ++a.slept;

            const bool phys = !open && pN && pIn && pOut && pIn <= pOut;
            if (phys) {
                ++a.physFrames;
                a.updSum += pTicks;
                if (pTicks > a.updMax) a.updMax = pTicks;
                const std::int64_t late = pIn - e5, stick = pOut - e6;
                a.lateSum += late;
                if (!a.haveLate || late < a.lateMin) { a.lateMin = late; a.haveLate = true; }
                a.stickSum += stick;
                if (!a.haveStick || stick > a.stickMax) { a.stickMax = stick; a.haveStick = true; }
                if (stick > 0) ++a.physAfter;
                ++a.steps[stepN > 3 ? 3 : stepN];
                a.stepN     += stepN;
                a.stepMicro += stepMic;
            }

            g_ltValid.fetch_add(1, kRelaxed);
            g_ltRender.fetch_add(render, kRelaxed);
            if (phys) {
                ++a.emptyN;
                a.emptySum += e6 - pOut;
                g_ltPhys.fetch_add(1, kRelaxed);
                g_ltEmpty.fetch_add(e6 - pOut, kRelaxed);
            }
            if (seat && phys && seatIn >= pOut) {
                const std::int64_t after = seatIn - pOut, end = seatOut - e6, run = seatOut - seatIn;
                ++a.seatN;
                a.seatAfterPhysSum += after;
                if (after > a.seatAfterPhysMax) a.seatAfterPhysMax = after;
                a.seatEndSum += end;
                if (!a.haveSeatEnd || end > a.seatEndMax) { a.seatEndMax = end; a.haveSeatEnd = true; }
                if (end > 0) ++a.seatAfterN;
                a.seatRunSum += run;
                g_ltSeat.fetch_add(1, kRelaxed);
                if (end > 0) g_ltSeatAfter.fetch_add(1, kRelaxed);
                g_ltSeatAfterPhys.fetch_add(after, kRelaxed);
                g_ltSeatEnd.fetch_add(end, kRelaxed);
                g_ltSeatRun.fetch_add(run, kRelaxed);
                if (cbN && cbIn && cbIn >= seatOut) {
                    const std::int64_t toCb = cbIn - seatOut;
                    a.seatToCbSum += toCb;
                    if (!a.haveSeatToCb || toCb < a.seatToCbMin) { a.seatToCbMin = toCb; a.haveSeatToCb = true; }
                    g_ltSeatToCb.fetch_add(toCb, kRelaxed);
                }
            }
            if (cbN && cbIn && cbOut && cbIn <= cbOut) {
                g_ltCb.fetch_add(1, kRelaxed);
                g_ltCbRun.fetch_add(cbOut - cbIn, kRelaxed);
                ++a.cbFrames;
                a.cbAfterE6Sum += cbIn - e6;
                if (phys) { ++a.cbPhysFrames; a.cbAfterPhysSum += cbIn - pOut; }
                const std::int64_t run = cbOut - cbIn;
                a.cbRunSum += run;
                if (run > a.cbRunMax) a.cbRunMax = run;
                if (slept) { ++a.tailN; a.tailSum += tOut - cbOut; }
                else       { ++a.roomN; a.roomSum += tIn - cbOut; }
            }
        }

        if (HopLog::On()) {
            std::uint32_t v[FrameLanes::kCycleFields]{};
            v[FrameLanes::kCyWallUs] = UsOf(frame);
            v[FrameLanes::kCyRender] = valid ? 1u : 0u;
            if (valid) {
                v[FrameLanes::kCyPreUs]    = UsOf(e5 - g_cycleStart);
                v[FrameLanes::kCyRenderUs] = UsOf(e6 - e5);
                v[FrameLanes::kCyPostUs]   = UsOf(tIn - e6);
                v[FrameLanes::kCyWaitUs]   = UsOf(tOut - tIn);
            }
            v[FrameLanes::kCyPhysUs] = UsOf(pTicks);
            v[FrameLanes::kCyPhysN]  = pN;
            v[FrameLanes::kCyStepN]  = stepN;
            if (cbN && cbIn && cbOut && cbIn <= cbOut) v[FrameLanes::kCyCbUs] = UsOf(cbOut - cbIn);
            v[FrameLanes::kCyCbN] = cbN;
            const std::uint32_t s = g_lcSeq.load(kRelaxed);
            g_lcSeq.store(s + 1, kRelaxed);
            std::atomic_thread_fence(std::memory_order_release);
            for (int i = 0; i < FrameLanes::kCycleFields; ++i) g_lc[i].store(v[i], kRelaxed);
            g_lcSeq.store(s + 2, std::memory_order_release);
        }
        g_cycleStart = tOut;

        if (tOut - g_windowStart >= g_ticksPerSec) {

            if (g_ltEmptyMinReset.exchange(false, kRelaxed)) g_ltEmptyMinSec.store(-1, kRelaxed);
            if (a.emptyN) {
                const std::int64_t sec = a.emptySum / static_cast<std::int64_t>(a.emptyN), was = g_ltEmptyMinSec.load(kRelaxed);
                if (was < 0 || sec < was) g_ltEmptyMinSec.store(sec, kRelaxed);
                g_ltEmptySecs.fetch_add(1, kRelaxed);
            }

            if (Ini::GetBool("Diagnostics", "bFrameLanes", true)) {
                LogWindow(a, static_cast<double>(tOut - g_windowStart) / static_cast<double>(g_ticksPerSec));
                if (++g_windows % 10 == 0) LogSeats();
            }
            a = Acc{};
            g_windowStart = tOut;
        }
    }

    std::mutex        g_heldMx;
    std::atomic<bool> g_heldAny{ false };
    std::atomic<bool> g_heldAtLoad{ false };
    std::atomic<bool> g_heldWarned{ false };
    bool              g_heldSaid    = false;
    std::uint64_t     g_heldWinN    = 0, g_heldWinM = 0;
    std::uint64_t     g_refWinN     = 0;
    std::int64_t      g_heldWinFrom = 0;

    std::vector<FrameLanes::HeldTree>& HeldList()
    {
        static auto* s_list = new std::vector<FrameLanes::HeldTree>();
        return *s_list;
    }

    std::pair<std::uint64_t, std::uint64_t> DrainHeld()
    {
        std::vector<FrameLanes::HeldTree> out;
        {
            std::lock_guard lk(g_heldMx);
            out.swap(HeldList());
            g_heldAny.store(false, kRelaxed);
        }
        std::uint64_t n = 0, m = 0;
        for (auto& t : out) {
            t.nodes.clear();
            if (t.root) {
                if (t.root->GetRefCount() == 1) ++m;
                t.root.reset();
            }
            ++n;
        }
        return { n, m };
    }

    void HeldAfterJoin(std::int64_t a_now)
    {
        if (g_heldWinFrom == 0) g_heldWinFrom = a_now;
        if (g_heldAny.load(kRelaxed)) {
            const auto [n, m] = DrainHeld();
            if (n) {
                if (!g_heldSaid) {
                    g_heldSaid = true;
                    logger::info("ROOTHOLD: the last release of an NPC's held 3D now runs on the main thread after the engine's job join "
                                 "(FrameLanes) - the root is held with every node");
                }
                g_heldWinN += n;
                g_heldWinM += m;
            }
        }
        if (a_now - g_heldWinFrom >= 10 * g_ticksPerSec) {
            if (g_heldWinN || g_refWinN)
                logger::info("ROOTHOLD (10 s): {} held tree(s) released after the join; {} of them had outlived the game's own hold on the "
                             "root (only PPB still held it - the 2026-10-14 crash case){}",
                             g_heldWinN, g_heldWinM,
                             g_refWinN ? fmt::format(" | {} reference(s) PPB held last (a projectile / its shooter) released after the join", g_refWinN)
                                       : std::string());
            g_heldWinN    = 0;
            g_heldWinM    = 0;
            g_refWinN     = 0;
            g_heldWinFrom = a_now;
        }
    }

    std::mutex        g_refMx;
    std::atomic<bool> g_refAny{ false };

    std::vector<RE::NiPointer<RE::TESObjectREFR>>& RefList()
    {
        static auto* s_list = new std::vector<RE::NiPointer<RE::TESObjectREFR>>();
        return *s_list;
    }

    std::uint64_t DrainRefs()
    {
        std::vector<RE::NiPointer<RE::TESObjectREFR>> out;
        {
            std::lock_guard lk(g_refMx);
            out.swap(RefList());
            g_refAny.store(false, kRelaxed);
        }
        const std::uint64_t n = out.size();
        out.clear();
        return n;
    }

    void JoinHook()
    {
        const std::int64_t t0 = Now();
        s_origJoin();
        const std::int64_t t1 = Now();

        const std::uint32_t tid = ::GetCurrentThreadId();
        std::uint32_t owner = g_mainTid.load(kRelaxed);
        if (owner == 0) {
            if (g_mainTid.compare_exchange_strong(owner, tid, kRelaxed)) owner = tid;
        }
        if (owner != tid) {
            g_joinOffMain.fetch_add(1, kRelaxed);
            return;
        }
        PerfSys::MarkDrawn();
        if (g_installed.load(kRelaxed)) OnJoin(t0, t1);
        HeldAfterJoin(t1);
        if (g_refAny.load(kRelaxed)) g_refWinN += DrainRefs();
        PcwCheck::AtJoin();
    }

    bool DecodeCall(std::uintptr_t site, std::uintptr_t& target)
    {
        const auto* p = reinterpret_cast<const std::uint8_t*>(site);
        if (p[0] != 0xE8) return false;
        std::int32_t disp = 0;
        std::memcpy(&disp, p + 1, sizeof disp);
        target = site + 5 + static_cast<std::intptr_t>(disp);
        return true;
    }

    void SeatLine(std::uintptr_t a_prevRva, bool a_game, int a_key, const char* a_lanes)
    {
        logger::info("ROOTHOLD SEAT: INSTALLED at module+0x{:X} (the OS main thread's join of the engine's job lists; was module+0x{:X} {}) - the LAST "
                     "release of every NPC 3D PPB holds (the held-tree list) and of every reference PPB held last (a projectile / its shooter) runs on "
                     "the OS main thread right after that join returned (every job of the frame has finished), WHATEVER bFrameLanes says (bFrameLanes "
                     "{} here: the lanes instrument {}); in place only at a game load's seat (main.cpp, the main thread). Receipts: 'ROOTHOLD: the "
                     "last release ...' once, 'ROOTHOLD (10 s): ...' in each window with a release",
                     kSiteJoin, a_prevRva, a_game ? "[the game's own function, as read]" : "[NOT the game's own function - chained over another plugin's hook]",
                     a_key, a_lanes);
    }

    void InstallSeatOnly(std::uintptr_t a_base, int a_key)
    {
        std::uintptr_t target = 0;
        if (!DecodeCall(a_base + kSiteJoin, target)) {
            const auto* p = reinterpret_cast<const std::uint8_t*>(a_base + kSiteJoin);
            logger::warn("ROOTHOLD SEAT: NOT installed - module+0x{:X} [the join] is NOT a 5-byte CALL (bytes {:02X} {:02X} {:02X} {:02X} {:02X}) - the "
                         "last release of an NPC's held 3D stays where it was (PPB's frame code / a drive: a game job thread) and the references wait "
                         "for the next load's seat, as before B94",
                         kSiteJoin, p[0], p[1], p[2], p[3], p[4]);
            return;
        }
        s_origJoin = reinterpret_cast<JoinFn>(target);
        SKSE::AllocTrampoline(14);
        auto&                tr   = SKSE::GetTrampoline();
        const std::uintptr_t prev = tr.write_call<5>(a_base + kSiteJoin, reinterpret_cast<std::uintptr_t>(&JoinHook));
        g_seatInstalled.store(true, kRelaxed);
        SeatLine(target - a_base, target == a_base + kFnJoin, a_key, a_key ? "NOT installed (its check failed, above)" : "OFF (the DEV switch)");
        if (prev != target)
            logger::warn("ROOTHOLD SEAT: !! the patch returned module+0x{:X}, the bytes said module+0x{:X}", prev - a_base, target - a_base);
    }

}   // namespace

namespace FrameLanes {

    bool Installed() { return g_installed.load(kRelaxed); }

    std::uint32_t MainTid() { return g_installed.load(kRelaxed) ? g_mainTid.load(kRelaxed) : 0u; }
    bool          SeatInstalled() { return g_seatInstalled.load(kRelaxed); }
    void ReadLaneTotals(LaneTotals& a_out)
    {
        a_out                   = LaneTotals{};
        a_out.valid             = g_ltValid.load(kRelaxed);
        a_out.phys              = g_ltPhys.load(kRelaxed);
        a_out.cb                = g_ltCb.load(kRelaxed);
        a_out.seat              = g_ltSeat.load(kRelaxed);
        a_out.seatAfterRender   = g_ltSeatAfter.load(kRelaxed);
        a_out.emptySecs         = g_ltEmptySecs.load(kRelaxed);
        a_out.renderMs          = Ms(g_ltRender.load(kRelaxed));
        a_out.emptyMs           = Ms(g_ltEmpty.load(kRelaxed));
        a_out.cbRunMs           = Ms(g_ltCbRun.load(kRelaxed));
        a_out.seatAfterPhysMs   = Ms(g_ltSeatAfterPhys.load(kRelaxed));
        a_out.seatEndVsRenderMs = Ms(g_ltSeatEnd.load(kRelaxed));
        a_out.seatToCbMs        = Ms(g_ltSeatToCb.load(kRelaxed));
        a_out.seatRunMs         = Ms(g_ltSeatRun.load(kRelaxed));
        const std::int64_t m    = g_ltEmptyMinSec.load(kRelaxed);
        a_out.emptyMinSecMs     = m < 0 ? -1.0 : Ms(m);
    }
    void ResetEmptyMin() { g_ltEmptyMinReset.store(true, kRelaxed); }

    bool HeldListOn()
    {
        if (g_heldAtLoad.load(kRelaxed)) return false;
        if (g_seatInstalled.load(kRelaxed)) return true;
        if (!g_heldWarned.exchange(true, kRelaxed))
            logger::warn("ROOTHOLD: the release seat (the join hook at 0x5BB19E) is NOT installed (its byte check failed - see 'ROOTHOLD SEAT' at "
                         "kDataLoaded) - the last release of an NPC's held 3D stays where it was (PPB's frame code, a game job thread), as before "
                         "B94; the root is still held with every node");
        return false;
    }

    void DeferRelease(HeldTree&& a_tree)
    {
        if (a_tree.Empty() || !g_seatInstalled.load(kRelaxed)) return;
        std::lock_guard lk(g_heldMx);
        HeldList().push_back(std::move(a_tree));
        g_heldAny.store(true, kRelaxed);
    }

    void HeldLoadSeat(bool a_begin)
    {
        g_heldAtLoad.store(a_begin, kRelaxed);
        if (!a_begin) return;
        const auto [n, m] = DrainHeld();
        if (n)
            logger::info("ROOTHOLD: a game load - {} held tree(s) that still waited for the join were released at the load seat (the main "
                         "thread); {} of them had outlived the game's own hold on the root",
                         n, m);
    }

    void DeferRefRelease(RE::NiPointer<RE::TESObjectREFR>&& a_ref)
    {
        if (!a_ref) return;
        std::lock_guard lk(g_refMx);
        RefList().push_back(std::move(a_ref));
        g_refAny.store(true, kRelaxed);
    }

    void RefLoadSeat()
    {
        const std::uint64_t n = DrainRefs();
        if (n)
            logger::info("PJAIR: a game load - {} reference(s) whose last release waited for the main thread (PPB held the last) were released at the "
                         "load seat",
                         n);
    }

    void NoteSeat(Seat s)
    {
        if (!g_installed.load(kRelaxed)) return;
        auto& c = g_seat[s];
        const std::uint32_t tid = ::GetCurrentThreadId();
        const std::uint32_t upd = g_updTid.load(kRelaxed);
        c.calls.fetch_add(1, kRelaxed);
        if (upd == tid)     c.onUpd.fetch_add(1, kRelaxed);
        else if (upd != 0)  c.duringUpd.fetch_add(1, kRelaxed);
        if (tid == g_mainTid.load(kRelaxed)) c.onMain.fetch_add(1, kRelaxed);
        c.tids.Note(tid);
    }

    std::int64_t PpbStepBegin() { return g_installed.load(kRelaxed) ? Now() : 0; }
    void PpbStepEnd(bool a_measure, std::int64_t a_begin, std::uint32_t a_who)
    {
        if (!a_begin) return;
        const std::int64_t t   = Now() - a_begin;
        const int          i   = a_measure ? 1 : 0;
        const std::uint32_t who = a_measure ? a_who : t_ppbWho;
        t_ppbWho               = a_measure ? a_who : 0;
        g_ppbStep[i].fetch_add(t, kRelaxed);
        const double        us  = Ms(t) * 1000.0;
        const std::uint64_t v   = (static_cast<std::uint64_t>(us <= 0.0 ? 0.0 : (us >= 4.0e8 ? 4.0e9 : us * 10.0)) << 32) | who;
        std::uint64_t       cur = g_ppbTop[i].load(kRelaxed);
        while (v > cur && !g_ppbTop[i].compare_exchange_weak(cur, v, kRelaxed)) {}
        if (a_measure && us > 1000.0) g_ppbLong.fetch_add(1, kRelaxed);
    }

    void NoteStep(double ms)
    {
        if (!g_installed.load(kRelaxed)) return;
        g_stepN.fetch_add(1, kRelaxed);
        g_stepMicro.fetch_add(static_cast<std::int64_t>(ms * 1000.0), kRelaxed);
    }

    bool LastCycle(std::uint32_t (&a_out)[kCycleFields], std::uint32_t& a_seq)
    {
        if (!g_installed.load(kRelaxed)) return false;
        const std::uint32_t s1 = g_lcSeq.load(std::memory_order_acquire);
        if (s1 == 0 || (s1 & 1u)) return false;
        for (int i = 0; i < kCycleFields; ++i) a_out[i] = g_lc[i].load(kRelaxed);
        std::atomic_thread_fence(std::memory_order_acquire);
        if (g_lcSeq.load(kRelaxed) != s1) return false;
        a_seq = s1 / 2;
        return true;
    }

    void RenderStampsNow(std::int64_t& a_e5, std::int64_t& a_e6)
    {
        if (!g_installed.load(kRelaxed)) {
            a_e5 = 0;
            a_e6 = 0;
            return;
        }
        a_e5 = g_e5.load(kRelaxed);
        a_e6 = g_e6.load(kRelaxed);
    }

    void NoteFrameCallback(bool entering)
    {
        if (!g_installed.load(kRelaxed)) return;
        if (entering) {
            NoteSeat(kSeatFrameCb);
            std::int64_t zero = 0;
            g_cbIn.compare_exchange_strong(zero, Now(), kRelaxed);
            g_cbN.fetch_add(1, kRelaxed);
        } else {
            g_cbOut.store(Now(), kRelaxed);
        }
    }

    void Install()
    {
        if (g_installed.load(kRelaxed) || g_seatInstalled.load(kRelaxed)) return;
        const std::uintptr_t base = REL::Module::get().base();
        g_installTid = ::GetCurrentThreadId();
        {
            LARGE_INTEGER f0;
            ::QueryPerformanceFrequency(&f0);
            g_ticksPerSec = f0.QuadPart > 0 ? f0.QuadPart : 1;
            g_msPerTick   = 1000.0 / static_cast<double>(g_ticksPerSec);
        }
        if (!Ini::GetBool("Diagnostics", "bFrameLanes", false)) {
            logger::info("FRAME LANES: OFF (PPB.ini [Diagnostics] bFrameLanes is 0 or absent) - the lanes instrument is NOT installed (no event / "
                         "physics-update hook, no LANES line); the ROOTHOLD release seat (the join) is installed on its own, below.");
            InstallSeatOnly(base, 0);
            return;
        }

        struct Site { std::uintptr_t rva, expect; const char* what; std::uintptr_t target; };
        Site sites[3] = {
            { kSiteE5,   kFnEvent, "event 5 (the scene render opens the physics window)", 0 },
            { kSiteE6,   kFnEvent, "event 6 (the scene render is done)",                  0 },
            { kSiteJoin, kFnJoin,  "the join (the main thread waits for the job lists)",  0 },
        };
        bool ok = true;
        for (auto& s : sites) {
            if (!DecodeCall(base + s.rva, s.target)) {
                const auto* p = reinterpret_cast<const std::uint8_t*>(base + s.rva);
                logger::error("FRAME LANES: site module+0x{:X} [{}] is NOT a 5-byte CALL (bytes {:02X} {:02X} {:02X} {:02X} {:02X}).",
                              s.rva, s.what, p[0], p[1], p[2], p[3], p[4]);
                ok = false;
            }
        }
        REL::Relocation<std::uintptr_t> vtW{ RE::VTABLE_bhkWorld[0] };
        REL::Relocation<std::uintptr_t> vtM{ RE::VTABLE_bhkWorldM[0] };
        const std::uintptr_t slotW = vtW.address() + kUpdateSlot * sizeof(void*);
        const std::uintptr_t slotM = vtM.address() + kUpdateSlot * sizeof(void*);
        const std::uintptr_t curW  = *reinterpret_cast<const std::uintptr_t*>(slotW);
        const std::uintptr_t curM  = *reinterpret_cast<const std::uintptr_t*>(slotM);
        if (vtW.address() - base != kVtWorld || vtM.address() - base != kVtWorldM) {
            logger::error("FRAME LANES: the bhkWorld / bhkWorldM vtables resolved to module+0x{:X} / +0x{:X}, expected "
                          "+0x{:X} / +0x{:X}.", vtW.address() - base, vtM.address() - base, kVtWorld, kVtWorldM);
            ok = false;
        }
        if (curW != base + kFnUpdate || curM != base + kFnUpdate) {
            logger::error("FRAME LANES: the physics-update table entries hold module+0x{:X} (bhkWorld) / +0x{:X} (bhkWorldM), "
                          "expected +0x{:X} in both - another plugin changed them, or this is not the expected runtime.",
                          curW - base, curM - base, kFnUpdate);
            ok = false;
        }
        if (!ok) {
            logger::error("FRAME LANES: verification FAILED - the lanes instrument is NOT installed (no event / physics-update hook, no LANES line); "
                          "the ROOTHOLD release seat (the join) is tried on its own, below.");
            InstallSeatOnly(base, 1);
            return;
        }

        LARGE_INTEGER f;
        ::QueryPerformanceFrequency(&f);
        g_ticksPerSec = f.QuadPart > 0 ? f.QuadPart : 1;
        g_msPerTick   = 1000.0 / static_cast<double>(g_ticksPerSec);

        s_origE5   = reinterpret_cast<EventFn>(sites[0].target);
        s_origE6   = reinterpret_cast<EventFn>(sites[1].target);
        s_origJoin = reinterpret_cast<JoinFn>(sites[2].target);
        s_origUpdW = reinterpret_cast<UpdateFn>(curW);
        s_origUpdM = reinterpret_cast<UpdateFn>(curM);
        g_installed.store(true, kRelaxed);

        const std::uintptr_t hooks[3] = {
            reinterpret_cast<std::uintptr_t>(&Event5Hook),
            reinterpret_cast<std::uintptr_t>(&Event6Hook),
            reinterpret_cast<std::uintptr_t>(&JoinHook),
        };
        for (int i = 0; i < 3; ++i) {
            SKSE::AllocTrampoline(14);
            auto& tr = SKSE::GetTrampoline();
            const std::uintptr_t prev = tr.write_call<5>(base + sites[i].rva, hooks[i]);
            logger::info("FRAME LANES: hooked module+0x{:X} [{}] -> was module+0x{:X} {}{}",
                         sites[i].rva, sites[i].what, sites[i].target - base,
                         sites[i].target == base + sites[i].expect ? "[the game's own function, as read]"
                                                                   : "[NOT the game's own function - chained over another plugin's hook]",
                         prev == sites[i].target ? "" : " !! the patch returned a different previous target than was decoded");
        }
        g_seatInstalled.store(true, kRelaxed);
        SeatLine(sites[2].target - base, sites[2].target == base + kFnJoin, 1, "ON (DEV)");
        vtW.write_vfunc(kUpdateSlot, reinterpret_cast<std::uintptr_t>(&UpdateHookW));
        vtM.write_vfunc(kUpdateSlot, reinterpret_cast<std::uintptr_t>(&UpdateHookM));
        const bool wOk = *reinterpret_cast<const std::uintptr_t*>(slotW) == reinterpret_cast<std::uintptr_t>(&UpdateHookW);
        const bool mOk = *reinterpret_cast<const std::uintptr_t*>(slotM) == reinterpret_cast<std::uintptr_t>(&UpdateHookM);
        logger::info("FRAME LANES: hooked the physics update (module+0x{:X}) in two tables: bhkWorld +0x190 {} , bhkWorldM +0x190 {}.",
                     kFnUpdate, wOk ? "OK" : "WRITE FAILED", mOk ? "OK" : "WRITE FAILED");
        logger::info("FRAME LANES: INSTALLED (DEV MEASUREMENT - PPB.ini [Diagnostics] bFrameLanes=1; install thread {}). "
                     "Log only: one 'LANES' line per second, one 'LANES SEATS' line per 10 s. All times in ms. "
                     "render-open = the main thread's event 5, render-end = its event 6, the join = the main thread "
                     "waiting for the job lists. 'waits-for-jobs' above zero = the JOB lane was the longer one in that "
                     "frame; 'ends ... vs render-end' above zero = the physics update ran past the end of the scene render.",
                     g_installTid);
    }

}
