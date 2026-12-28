// PrivateWorld.h - bare Havok worlds and PPB's worker threads (declarations)
#pragma once
#include "BreastCommon.h"
#include "../WorkerCount.h"

namespace PpbBreast::PrivateWorld {

    constexpr float kBroadPhaseM = 512.f;

    enum class Kind : std::uint8_t { kBreast, kRig, kTrial };

    void  SetRigPairRule(bool (*a_rule)(std::uint32_t, std::uint32_t));
    void  SetTrialPairRule(bool (*a_rule)(std::uint32_t, std::uint32_t));

    int   ReadyWorkers(int* a_idx, int a_cap);
    bool  TrialStart(int a_worker, void* a_world, float a_dt, int a_steps, void (*a_fn)(void*), void* a_ctx);
    int   PollDone();
    int   LiveWorlds();

    bool  Available(int a_threads, std::string* a_why);

    bool  AvailableBegin(int a_threads, std::string* a_why);
    int   AvailablePoll(int a_wanted, std::string* a_why);

    int   MemSystem(std::string* a_desc);
    bool  SimTypeReads(int* a_type);

    bool  ImageCheck(std::string* a_why);

    std::uint32_t SimTypeRefusals(int* a_lastType);

    void SetMtpCoexist(bool a_on);

    int  MtpPath(std::uintptr_t* a_stub, std::uintptr_t* a_hook, std::uint32_t* a_forced);

    void* Create(std::string* a_why, Kind a_kind = Kind::kBreast, double* a_ctorUs = nullptr);

    void  Destroy(void* a_world);

    void  Schedule(void* a_world, float a_dt, int a_steps);

    bool  Scheduled(void* a_world);
    void  StartAll();

    void  NoteGameStep();
    void  OverlapReceipt(bool a_on);
    void  SetOwner(void* a_world, std::uint32_t a_formId);

    void  SetDealByCost(bool a_on);

    void  SetWorkerCcd(bool a_on, bool a_say);

    double JoinAll();

    bool  SetPreStep(void* a_world, void (*a_fn)(void*), void* a_ctx);

    bool  SetPostStep(void* a_world, void (*a_fn)(void*, int, int), void* a_ctx);

    std::uint64_t JoinEpoch();

    void          SetLeanFind(bool a_on);

    bool          WorkersBusy();

    bool  Faulted(void* a_world);

    double        StepUsOf(void* a_world);

    void          SetWorkerNote(bool a_on);
    int           WorkerOf(void* a_world, int* a_ahead, int* a_lp);
    std::uint32_t RefusedStepsOf(void* a_world);

    void          ReadFaultCounters(std::uint32_t& a_workersLost, std::uint64_t& a_worldsLost, std::uint64_t& a_refusedSteps);
    int           ReadyThreads();
    std::uint64_t FilterCalls();
    std::string   Describe();
    std::string   WorkerLps();

    std::vector<int> PlacementPreview(std::string& a_desc);

    int         WorkerThreads(float a_key);
    std::string WorkerThreadsWhy(float a_key);

    bool          SpanReadable(const void* a_base, std::size_t a_bytes);

    struct SpanMemo {
        struct Block { std::uintptr_t lo{ 0 }, hi{ 0 }; } r[16];
        int           n{ 0 }, at{ 0 };
        bool          both{ false };
        std::uint64_t asked{ 0 }, os{ 0 }, kept{ 0 }, wrong{ 0 };
    };
    struct SpanScope {
        explicit SpanScope(SpanMemo* a_m);
        ~SpanScope();
        SpanScope(const SpanScope&) = delete;
        SpanScope& operator=(const SpanScope&) = delete;
        SpanMemo* was;
    };

    bool          ThreadHasHavokHeap();
}
