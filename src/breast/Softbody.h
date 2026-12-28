// Softbody.h - the Havok breast: builds, drives and writes it, and the copies of what it touches (declarations)
#pragma once
#include "BreastCommon.h"
#include "../HiggsInterface.h"

namespace PpbBreast::Softbody {

    void OnFrame(float a_dt, std::uint64_t a_frame, bool a_deferStart = false, const double* a_joinedUs = nullptr);

    Higgs::IHiggsInterface001::CollisionFilterComparisonResult Filter(std::uint32_t a_infoA, std::uint32_t a_infoB);

    bool PrivatePairCollides(std::uint32_t a_infoA, std::uint32_t a_infoB);

    void NoteBodyChanged(RE::FormID a_actor);

    int ChestClassOf(RE::Actor* a_actor);

    void NoteSkinStale(RE::FormID a_actor, bool a_stale);

    bool BreastCapsule(std::uint32_t a_refId, int a_child, float a_a[3], float a_b[3], float* a_r);
    bool IsBreastChild(int a_child);

    bool CentreSlide(std::uint32_t a_refId, int a_side, float a_out[3]);

    bool HasBreastRig(std::uint32_t a_refId);

    bool RigWritesOwnSkin(std::uint32_t a_refId);

    bool HasBreastWorldCollider(std::uint32_t a_refId);

    void ReleaseAll(bool a_touchHavok, const char* a_why);

    void RebuildInPlace(const char* a_why);

    bool ToggleHidden();
    bool IsHidden();

    void BenchToggle(char* a_out, std::size_t a_outSz);
    bool BenchRunning();

    void OnGameReset();

    void Save(SKSE::SerializationInterface* a_intfc);
    void Load(SKSE::SerializationInterface* a_intfc);
    void Revert(SKSE::SerializationInterface* a_intfc);

    struct CopyHost;

    struct CopyHostPose { float R[9]; float P[3]; float v[3]; float w[3]; };

    struct CopyHostSrc { void* hk; const char* what; const CopyHostPose* pose{ nullptr }; bool soft{ false }; };

    struct CopyHostStats { int live, parked, made, parks, unparks, jumps, swapped; double usSum, usMax; int usN; int srcSwitch; };

    struct CopyHostItem  { const char* what; std::uint32_t word; void* bhk; bool parked; float offMaxM;
                           int jumpsTest; int jumpsFar; float moveMaxM; };
    CopyHost* CopyHostCreate(RE::FormID a_actor, const char* a_name);
    void      CopyHostBind(CopyHost*, void* a_hkpWorld, RE::bhkWorld* a_gameWorld, RE::NiAVObject* a_centre, const float a_orgM[3]);

    void      CopyHostUpdate(CopyHost*, RE::Actor*, float a_dt, const CopyHostSrc* a_extra, int a_nExtra,
                             const char* const* a_swapKinds, int a_nSwap, const float a_ancNowM[3], const float a_ancLastM[3],
                             bool a_armsFromExtra = false, bool a_dry = false);
    int       CopyHostDryCopies(const CopyHost*);
    void      CopyHostShift(CopyHost*, const float a_dM[3]);
    void      CopyHostCarry(CopyHost*, const float a_dM[3]);
    void      CopyHostReplaceAll(CopyHost*);
    int       CopyHostRemoveAll(CopyHost*);
    void      CopyHostDestroy(CopyHost*);
    int       CopyHostList(const CopyHost*, CopyHostItem* a_out, int a_max);
    void      CopyHostTakeStats(CopyHost*, CopyHostStats& a_out);

    struct CopyHostSoft { int live, parked, born, remade, capped, cappedTurn, nan, clamped; float offMaxM, kgMin, kgMax; int q[11], qRaw, mt[8], mtRaw; };
    void      CopyHostSoftTake(CopyHost*, CopyHostSoft& a_out);

    struct CopySplitTake { std::uint64_t offered{ 0 }, unique{ 0 }, synced{ 0 }, readTicks{ 0 }; };
    void      CopySplitBegin(bool a_on);
    void      CopySplitEnd(CopySplitTake& a_out);

    struct WorkDriveStats {
        std::uint64_t frames{ 0 }, updates{ 0 }, reads{ 0 }, distinct{ 0 }, hits{ 0 }, jobs{ 0 }, settled{ 0 }, preSteps{ 0 }, runHere{ 0 }, nanParks{ 0 };
        std::uint64_t inBirth{ 0 }, inRemake{ 0 }, inUnpark{ 0 }, inWord{ 0 }, inDyn{ 0 }, inOther{ 0 };
        double        workerUs{ 0.0 }, workerUsMax{ 0.0 };
    };
    void      WorkDriveFrame(bool a_on);
    void      WorkDriveWorld(bool a_on);
    void*     CopyHostPreStepCtx(CopyHost*);
    void      CopyHostPreStep(void* a_ctx);
    void      CopyHostRunHere(CopyHost*);
    void      CopyHostSettle(CopyHost*);
    void      WorkDriveTotals(WorkDriveStats& a_out);

    void      SetLeanShape(bool a_on);

    int       CopyHostRemoveSource(CopyHost*, void* a_hkSource);

    std::uint64_t CopyHostTakeLeaked(CopyHost*);

    bool RetireOwnBody(void* a_bhk, void* a_hkpWorld);
    void SetOwnFreeImage(bool a_ok);
    struct OwnFreeCounts {
        std::uint64_t freed{ 0 }, kept{ 0 }, keptStep[10]{};
        double        us{ 0.0 }, usMax{ 0.0 };
        bool          on{ false };
    };
    OwnFreeCounts ReadOwnFreeCounts();

    int       BreastWorldColliderBodies(std::uint32_t a_refId, void* a_outHk[2]);

    struct BreastWcSrc { void* hk{ nullptr }; bool posed{ false }; CopyHostPose pose{}; std::uint32_t stamp{ 0 }; };
    int       BreastWcSources(std::uint32_t a_refId, BreastWcSrc a_out[2]);

    bool      IsBreastWorldColliderWord(std::uint32_t a_word);
    bool      WouldCollide(std::uint32_t a_infoA, std::uint32_t a_infoB);
    double    LastJoinUs();

    int       PcwLeave(std::uint32_t a_refId, void* a_hkpWorld, const char* a_why, bool a_keepHandOver);
    int       PcwOriginShift(std::uint32_t a_refId, void* a_hkpWorld, const float a_dM[3]);
    void      PcwOriginCarry(std::uint32_t a_refId, void* a_hkpWorld, const float a_dM[3]);

    bool      IsPcwBreastPair(std::uint32_t a_wordA, std::uint32_t a_wordB);

    void      PcwCensus(int& a_inPcw, int& a_own, int& a_game);

    constexpr std::uint32_t kPcwOneMark = 0x80u;

    constexpr bool kOneBreastLeaves = false;

    int       OnePairKind(std::uint32_t a_wordA, std::uint32_t a_wordB);

    int       PcwBreastState(std::uint32_t a_refId, void* a_hkpWorld);

    int       PcwBreastBodies(std::uint32_t a_refId, void* a_hkpWorld, void** a_outBhk, int* a_outSide, int* a_outIdx, int a_max);

    struct ButtHome { void* world{ nullptr }; float org[3]{}; bool stepping{ false }; };
    bool      ButtHomeOf(std::uint32_t a_refId, ButtHome& a_out);

    std::uint64_t WornSigOf(RE::Actor* a_actor, int* a_n);

    bool      HisHandNear(std::uint32_t a_refId, void* a_hkpWorld, const float a_pointM[3], float a_radiusM, float a_out[3]);

    struct HandCopy { void* bhk{ nullptr }; int hand{ 0 }; bool box{ false }; };
    int       HisHandCopies(std::uint32_t a_refId, void* a_hkpWorld, HandCopy* a_out, int a_max);

    struct PcwOneBreast {
        int           where{ 0 }, bodies{ 0 }, joints{ 0 }, anchors{ 0 }, copies{ 0 }, copiesInert{ 0 };
        std::uint64_t outForFrames{ 0 };
        int           outFrames{ 0 }, left{ 0 }, back{ 0 }, raisedCopy{ 0 }, raisedShell{ 0 };
        double        leaveUsSum{ 0.0 }, backUsSum{ 0.0 };
        float         wcOffMaxU{ 0.f };
        int           kept{ 0 }, keptUnseen{ 0 }, keptDist{ 0 }, keptHeavy{ 0 }, keptForced{ 0 };
    };
    void      PcwOneBreastRead(std::uint32_t a_refId, void* a_hkpWorld, PcwOneBreast& a_out, bool a_clear);

    int       PcwOwnWorldBreasts(std::uint32_t* a_outIds, int a_max);

    struct CopyHostBreastSide {
        bool  have{ false }, placed{ false };
        float offU{ -1.f }, givenUS{ 0.f }, srcOffRestU{ -1.f };
        float copyU[3]{}, srcU[3]{};
    };
    int       CopyHostBreastReturn(const CopyHost*, std::uint32_t a_refId, const float a_centreM[3], CopyHostBreastSide a_out[2]);

    void      CopyHostCensusLine(CopyHost*);

}
