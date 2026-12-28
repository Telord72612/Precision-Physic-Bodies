// HopLog.h - jitter log (developer switch) (declarations)
#pragma once

#include <atomic>
#include <cstdint>
#include <cstddef>

namespace HopLog {

    extern std::atomic<bool> g_count;
    void NoteStepOn(float a_dt);
    void NoteDriveOn();
    void NotePostPhysicsOn();
    void NoteHeelAOn(float a_heelU);
    void NoteHeelBOn(float a_subU);
    void NotePivCheckOn(int a_writeBacks);

    inline void NoteStep(float a_dt)       { if (g_count.load(std::memory_order_relaxed)) NoteStepOn(a_dt); }
    inline void NoteDrive()                { if (g_count.load(std::memory_order_relaxed)) NoteDriveOn(); }
    inline void NotePostPhysics()          { if (g_count.load(std::memory_order_relaxed)) NotePostPhysicsOn(); }
    inline void NoteHeelA(float a_heelU)   { if (g_count.load(std::memory_order_relaxed)) NoteHeelAOn(a_heelU); }
    inline void NoteHeelB(float a_subU)    { if (g_count.load(std::memory_order_relaxed)) NoteHeelBOn(a_subU); }
    inline void NotePivCheck(int a_healed) { if (g_count.load(std::memory_order_relaxed)) NotePivCheckOn(a_healed); }

    inline bool On() { return g_count.load(std::memory_order_relaxed); }

    enum Src : int {
        kSrcGathers = 0,
        kSrcGatherLockUs,
        kSrcRoomAdded,
        kSrcOthMade,
        kSrcOthOut,
        kSrcOthUs,
        kSrcTenantUs,
        kSrcHostUs,
        kSrcJoinUs,
        kSrcPcwStepUs,
        kSrcPcwStepped,
        kSrcLegScan,
        kSrcLegCheck,
        kSrcWcScan,
        kSrcWcCheck,
        kSrcCount
    };
    void NoteSrcOn(Src a_s, double a_v);
    inline void NoteSrc(Src a_s, double a_v) { if (On()) NoteSrcOn(a_s, a_v); }

    enum Seg : int { kSegMisc = 0, kSegBreast, kSegLeg, kSegWc, kSegWpn, kSegHost, kSegTail, kSegCount };
    void LapOn(Seg a_s);
    inline void Lap(Seg a_s) { if (On()) LapOn(a_s); }

    void OnFrame();
}

namespace JitRec {
    extern std::atomic<bool> g_on;
    inline bool On() { return g_on.load(std::memory_order_relaxed); }

    void PreOn(RE::Actor* a_actor, const void* a_driver, float a_dt);
    void PostOn(const void* a_driver);
    void StepOn(const void* a_world, float a_dt, bool a_after);
    void FrameOn();
    inline void Frame() { if (On()) FrameOn(); }

    void ConsoleToggle(RE::Actor* a_selected, char* a_out, std::size_t a_cap);
    void StopOnLoad();

    void ScriptStart(const char* a_script);
    void ScriptStepOn(std::uint32_t a_run, const char* a_script, int a_step, const char* a_name, float a_holdS, float a_settleS, const char* a_knobs);
    void ScriptEnd(const char* a_script, const char* a_result);
}
