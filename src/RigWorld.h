// RigWorld.h - the Private Collider Worlds: one Havok world per NPC, its room, floor, neighbours and guests (declarations)
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace PPBRW { class IRigWorldInterface1; }

namespace RigWorld {

    bool LatchFrame();

    bool PcwOn();
    bool PcwFrame();

    bool AsksEarly();

    int  PcwLevel();

    bool          TagBOn();

    std::uint32_t HugActMaskOf(std::uint32_t a_formId);
    bool          HugHipsFor(std::uint32_t a_formId);

    struct HugAsk {
        char  name[24];
        float insetU;
    };
    bool HugRowsOf(std::uint32_t a_formId, std::vector<HugAsk>* a_out, std::uint64_t* a_hash);

    void LeasedByOthers(std::uint32_t a_tenantId, std::vector<std::uint32_t>& a_out);

    void OnFrameEarly(float a_dt);

    void NoteBreastDone();

    void OnFrame(float a_dt);

    void AfterStart();

    bool TenantSeat();
    void OnFrameHostOff(float a_dt);

    bool PairCollides(std::uint32_t a_wordA, std::uint32_t a_wordB);

    void OnPluginMessage(void* a_msg);

    void ClearOnLoad();

    void LogFeatures();

    void LogPcwSetup();

    struct SeqCounters {
        std::uint64_t built, destroyed, moved, shifted, downEdges, upEdges;
        std::uint64_t refused, abandoned, laneBroken, wrongThread, tenantRefusedCalls;
        std::uint32_t worldsNow;

        std::uint32_t holdWorldsNow;
        std::uint64_t holdBuilt, holdDestroyed, holdMoved, holdShifted, holdCarried, holdAbandoned, holdRefused;

        std::uint64_t holdReturnFailed;
    };
    void ReadSeqCounters(SeqCounters& a_out);

    struct PwabTotals {
        std::uint64_t frames, worldFrames, standUpdates, gathers, gathersWin;
        double        hostUs, startUs, afterUs, preUs, loopUs, postUs;
        double        roomSeatUs, offerUs, copyUs, classUs, tailUs, floorUs;
        std::uint64_t copyReadTicks;
        double        gQueryUs, gDecodeUs, gItemsUs, gMakeUs, gLockUs;
        std::uint64_t offered, unique, synced, handed, roomUnique, namesByName, namesFromPass, namesFloor;
        std::uint64_t shareServed, shareFresh, shareBoxHit, shareBoxRead, shareParRows, shareParDiff;
        double        ticksPerUs;

        std::uint64_t wdJobs, wdInline, wdReads, wdDistinct, wdPreSteps;
        double        wdWorkerUs;
        std::uint64_t wdWorldFrames;
        std::uint64_t frCasts, frKept;

        std::uint64_t rjDecodes, rjJobs, rjOnWorker, rjCand;
        double        rjWorkerUs, rjDecodeUs;
        std::uint64_t rjWorldFrames, tpCalls;
        double        tpUs;
        std::uint64_t tpWorldFrames, tpBound;

        static constexpr int         kOfParts = 9, kOfShare0 = 6;
        static constexpr bool        kOfGame[kOfParts] = { true, false, true, true, false, true, false, false, false };
        static constexpr const char* kOfName[kOfParts] = { "her limb pass", "her templates", "her limb sources", "her ragdoll head", "her items",
                                                           "the mirrors", "his body", "the other NPCs", "the creatures" };
        static constexpr const char* kOfSubName[3]     = { "his body's table", "the other NPCs' table + limb bodies", "the creatures' table + bodies" };
        std::uint64_t ofUpdates;
        double        ofUs[kOfParts], ofSubGameUs[3], ofSelfUs;
        std::uint64_t ofSrc[kOfParts], ofCmp, ofCmpPrev, ofSrcCmp, ofSame, ofSamePos, ofPosedPos, ofPoseSame, ofListSame;

        std::uint64_t preFrames, preWorlds, limbPasses, idleUpdates, idleWorlds;
        double        preTenUs, limbUs, idleUs, scanUs, publishUs;
        std::uint64_t seatFrames, wcSets, wcChecks;
        double        seatLegUs, seatWcUs, seatWpnUs, seatButtUs, wcLoopUs, wcCheckUs, wcCheckUsMax, wcBuildsUs, wcPassUs, wcGhostUs, gStairUs;

        std::uint64_t stFrames, stPub, stBuiltPub, stBuiltRig, stKept, stWalked, stDropped, stParN, stParDiff, stCtlN, stCtlCaught;
        double        stStrandUs, stPubSeatUs, stSkFrameUs;

        std::uint64_t idleDry, idleCopiesDry, dryThenFull;
        double        idleDryUs;
        std::uint64_t rcPasses, rcFrames, rcPassFrames;
        double        rcUs;
        std::uint64_t saGathers;
    };
    void ReadPwabTotals(PwabTotals& a_out);

    struct FarTotals {
        std::uint64_t frames, worldFrames, wantFrames, buttFrames, parkedFrames, stepNear, stepPark, on, off, edgeFrames;
        std::uint64_t qIn, qAtOnce, qOut, qCancel, votes, votes1, votes0, gatherSkip, liveCopies, parkedCopies, roomOut, othOut, crOut, pbOut;
        double        nearUs, parkUs, edgeUs, onDistU, offDistU;
        std::uint64_t parkedMax, qWaitMax, offMaxFrame;
        double        edgeUsMax, onDistMinU, onDistMaxU, offDistMinU, offDistMaxU;
    };
    void          ReadFarTotals(FarTotals& a_out);
    void          FarTotalsReset();
    std::uint64_t FarEdgesTotal();

    void        OffersAddSpan(const PwabTotals& a_from, const PwabTotals& a_to, PwabTotals& a_sum);
    void        OffersSums(const PwabTotals& a_d, double& a_offersUs, double& a_gameUs);
    std::string OffersText(const PwabTotals& a_d, std::uint64_t a_frames);

    struct SeatFrame {
        double        legUs{ 0.0 }, wcUs{ 0.0 }, wpnUs{ 0.0 }, buttUs{ 0.0 };
        std::uint32_t covered{ 0 };
        double        wcLoopUs{ 0.0 }, wcBuildsUs{ 0.0 }, wcPassUs{ 0.0 }, wcGhostUs{ 0.0 };
        std::uint32_t wcChecks{ 0 };
        double        wcCheckUs{ 0.0 }, wcCheckMaxUs{ 0.0 }, wcStampsUs{ 0.0 }, wcCaptureUs{ 0.0 }, wcPrepUs{ 0.0 }, wcRemeasureUs{ 0.0 }, wcLimbsUs{ 0.0 };
        std::uint32_t wpnRigs{ 0 };
        double        wpnTickUs{ 0.0 }, wpnHeldUs{ 0.0 }, wpnCensusUs{ 0.0 };
        std::uint32_t buttCheeks{ 0 };
    };
    SeatFrame* SeatsBegin();
    SeatFrame* SeatsRec();
    double     SeatsNowUs();
    void       SeatsEnd();

    struct CrowdNpc { std::uint32_t id; float toPlayerU; float toNearestU; };
    int ReadCrowd(CrowdNpc* a_out, int a_cap);

    struct FightNpc { std::uint32_t id; std::uint8_t state; bool inCombat; bool covered; };

    struct FightCount { int npcs, up, down, dead, inCombat; bool playerDead; int sitNow, inFurnNow; };
    int ReadFight(FightNpc* a_out, int a_cap, FightCount& a_n);

    struct RoomSelfTestCounts { std::uint32_t pass, ended, fail, notStarted; };
    void ReadRoomSelfTestCounts(RoomSelfTestCounts& a_out);

    struct JitterCounts { std::uint64_t built; std::int64_t roomMade, roomDestroyed; };
    void ReadJitterCounts(JitterCounts& a_out);

    void HostedCentres(std::vector<std::pair<RE::FormID, RE::NiPoint3>>& a_out);

    bool HoldForBreast(std::uint32_t a_formId, void** a_hkpWorld, float a_orgM[3], std::string* a_why);

    void ReleaseBreastHold(std::uint32_t a_formId, void* a_hkpWorld, const char* a_why);

    void BreastStepWanted(std::uint32_t a_formId, void* a_hkpWorld, float a_dt, int a_substeps);

    void RefuseBreastHold(std::uint32_t a_formId, const char* a_why);

    void ForgetBreastRefusals();

    void NoteBreastReturnFailed();

    bool TenantAwake(void* a_hkpWorld);

    bool ButtRigHomeOf(std::uint32_t a_formId, void** a_hkpWorld, float a_orgM[3], bool* a_stepping);

    int  TenantHairBodiesOf(std::uint32_t a_formId);

    void SeatInstalled(bool a_ok, const std::string& a_text);
    void SeatA();
    void SeatA0(void* a_bhkWorld, std::uintptr_t a_a2);
    void SeatStepNote(void* a_hkpWorld);
    void SeatB();
    void SeatLoad();
    bool SeatTakeCycle(std::int64_t& a_in, std::int64_t& a_out);

    struct SeatTotals {
        static constexpr int kGates = 9, kCls = 7;
        std::uint64_t bFrames, aCalls, served, refused[kGates], onDraw;
        double        runUs;
        std::uint64_t stepsServed, stepsHis, stepsAll, stepsOnDraw;
        std::uint64_t spinFrames;
        double        spinUs;
        std::uint64_t a0Samples;
        std::uint64_t roomOwed, roomServed, roomWorlds, roomOther, roomMissed, roomNotServed, roomStandDown;
        double        roomUs;
        std::uint64_t parN[2][kCls], parSame[2][kCls], parMoveN[2][kCls], parMoveSame[2][kCls], parGone;
        float         parRunMax[2][kCls], parRunMaxDeg[2][kCls], parRunMoveMax[2][kCls];
    };
    void ReadSeatTotals(SeatTotals& a_out);
    void SeatRunReset();

    void MtNgArm(bool a_refusedNow, const std::string& a_version, const std::string& a_why, bool a_beside);
    bool MtNgRefused();

    void        ScanRwAsk(std::uint32_t a_id, std::uint32_t a_steps, const char* a_hcReply, bool a_hcReceived, bool a_record);

    std::string ScanHcLine(std::uint32_t a_id);

    struct PostTotals {
        std::uint64_t worlds, calls, missed, twice, lost, subs, refused;
        double        us, usMax;
        std::uint32_t bound;
    };
    void ReadPostTotals(PostTotals& a_out);

    PPBRW::IRigWorldInterface1* Interface();

}

namespace RigWorldTest {

    void HostTick(PPBRW::IRigWorldInterface1* a_iface, bool a_hostOn, std::uint64_t a_frame);

    void ClearOnLoad();

    struct PostProof {
        std::uint32_t answer;
        std::uint64_t calls, stepped, once, never, more, extra, ended, told, toldBad, usable, notUsable, bodies, off, shifted, carried, mode, main, put, putOff, refused;
        double        shiftMm;
    };
    void ReadPostProof(PostProof& a_out);
}

namespace HugRowTest {

    void HostTick(PPBRW::IRigWorldInterface1* a_iface, bool a_hostOn, std::uint64_t a_frame);

    void ClearOnLoad();
}
