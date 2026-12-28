// Tuning.cpp - reads PPB_tuning.txt, checked once a second
#include "PCH.h"
#include "Tuning.h"
#include "Ini.h"    // [Features] bPushShove — the FOMOD ship switch ANDed into the push master
#include "Restraint.h"
#include "breast/BreastTuning.h"
#include "SoftToiRule.h"
#include "EntryRule.h"
#include "TestSeq.h"
#include "PcwCheck.h"
#include "UserSettings.h"
#include "PcwRule.h"
#include "TouchWordRule.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>   // mtime precheck (2026-07-13 perf: parse only on real file change)
#include <fstream>      // live-tunable config (hot-reload)
#include <mutex>
#include <sstream>      // live-tunable config (hot-reload)
#include <string>
#include <unordered_map>
#include <vector>

#include <spdlog/spdlog.h>   // logVerbose: live spdlog-level flip (2026-07-13 log demotion)
#include <Windows.h>

namespace logger = SKSE::log;

namespace ObjectHold {

    GrabTune g_tune;                  // mutable — overwritten by the hot-reload

    namespace {

        struct TuneKey    { const char* name; float* p; bool snap; };
        struct ChildArray { const char* stem; CapChild* arr; int n; };

// `snap` = the field participates in the 1 Hz change-detection snapshot that arms a new CapFix
// generation. heelFix is EXCLUDED (the console `hf` owns it live), as are the finger knobs (the
// per-frame writer reads them directly — they must never re-dress all 12 capsule slots).
#define PK(n)        TuneKey{ #n, &g_tune.n, true }
#define PK_NOSNAP(n) TuneKey{ #n, &g_tune.n, false }
#define PK8(s)       PK(s##Enable), PK(s##AX), PK(s##AY), PK(s##AZ), PK(s##BX), PK(s##BY), PK(s##BZ), PK(s##R)
#define PK4(s)       PK(s##Enable), PK(s##X),  PK(s##Y),  PK(s##Z)

        struct TuneIndex {
            std::unordered_map<std::string, float*> byName;      // every key -> its field
            std::vector<float*>                     snapFields;  // the change-watch set (ordered, stable)
        };

        const TuneIndex& Index() {
            static TuneIndex t = [] {
                TuneIndex x;
                const TuneKey kScalars[] = {
                    PK_NOSNAP(heelFix),                                   // console `hf` owns it — never bumps the gen
                    PK_NOSNAP(heelFixBlendIn), PK_NOSNAP(heelRetLog),
                    PK8(capHand), PK8(capFore), PK8(capUpper), PK8(capHead),
                    PK8(capHandC1), PK8(capHandC2), PK8(capHandC3), PK8(capHandC4), PK8(capHandC5),
                    PK8(capSpine0), PK8(capSpine1), PK8(capSpine2), PK8(capNeck),
                    PK8(capThigh), PK8(capCalf), PK8(capFoot), PK8(capCom),
                    PK8(capUpperC1), PK8(capUpperC2), PK8(capUpperC3), PK8(capForeC1),
                    // 2026-08-22 male-sculpt limb headroom + the two landmark CHORD probes. Registered
                    // with PK8 (SNAPPED) like every sibling capsule knob: an edit must arm a CapFix gen.
                    PK8(capUpperC4), PK8(capUpperC5), PK8(capForeC2), PK8(capForeC3),
                    PK8(capHandC6), PK8(capHandC7),
                    PK8(capThighC7), PK8(capThighC8), PK8(capThighC9),
                    PK8(capCalfC5), PK8(capCalfC6), PK8(capFootC4), PK8(capFootC5),
                    PK8(capThighC1), PK8(capThighC2), PK8(capThighC3), PK8(capThighC4), PK8(capThighC5), PK8(capThighC6),
                    PK8(capCalfC1), PK8(capCalfC2), PK8(capCalfC3), PK8(capCalfC4),
                    PK8(capFootC1), PK8(capFootC2), PK8(capFootC3),
                    PK(capMirrorL), PK(capMirrorComputedTol), PK(pivGrabGate),
                    PK4(pivWrist), PK4(pivElbow), PK4(pivShoulder),
                    PK4(pivSpine0), PK4(pivSpine1), PK4(pivSpine2), PK4(pivNeck), PK4(pivHead),
                    PK4(pivHip), PK4(pivKnee), PK4(pivAnkle),
                    PK(pivAutoSeat), PK(pivClavFollow), PK(capAutoFit),
                    PK(pivWristUpU), PK(pivElbowUpU), PK(pivShoulderUpU),
                    PK(pivSpine0UpU), PK(pivSpine1UpU), PK(pivSpine2UpU),
                    PK(pivNeckUpU), PK(pivHeadUpU), PK(pivHipUpU), PK(pivKneeUpU), PK(pivAnkleUpU),
                    // 2026-07-08 NEW (not snapshotted — the per-frame finger writer reads them live)
                    PK_NOSNAP(fingerCapTrack), PK_NOSNAP(fingerCapR),
                    // 2026-07-08 perf diagnostic: lodSpike gate (read by Diag's deferred disableChild spike,
                    // never a capsule dial) — excluded from the change-detection snapshot.
                    PK_NOSNAP(lodSpike),
                    // 2026-07-09 PERF SYSTEM (PerfSys.cpp) — all excluded from the capsule change-watch.
                    PK_NOSNAP(perfPreset), PK_NOSNAP(filterSelfThigh), PK_NOSNAP(filterCrossPelvis),
                    PK_NOSNAP(lodEnable), PK_NOSNAP(lodNearDist), PK_NOSNAP(lodFarDist),
                    PK_NOSNAP(lodHystPct), PK_NOSNAP(lodSettleFrames), PK_NOSNAP(lodStageBits),
                    // 2026-08-22 RAYCAST TELEMETRY (RayTel.cpp) — a diagnostic arm flag, never a
                    // capsule dial: NOSNAP so flipping it mid-scene cannot re-dress the slots.
                    PK_NOSNAP(rayTel),
                    // 2026-07-10 CONTACT DECIMATION (Diag.cpp contact listener) — hot-swappable live.
                    PK_NOSNAP(perfContactKeep),
                    // 2026-07-09 PIVOT DESCALE (PivFix.cpp) — SUPERSEDED by pivReScale (default off, inert).
                    PK_NOSNAP(pivDescale),
                    // 2026-07-14 UNIFORM RE-SCALE (PivFix.cpp PivScaleCorrect) — correctness fix, default on;
                    // read live so a flip can disable the mis-scale fixer without a restart.
                    PK_NOSNAP(pivReScale),
                    // 2026-07-15 DIAGNOSTIC-ONLY gate (PivFix.cpp) — 0 = measure+log, skip the pivot write.
                    PK_NOSNAP(pivReScaleApply),
                    // 2026-07-10 JOINT-TRACK TRIGGER (PivFix.cpp) — edge-detected live; a trigger
                    // flip must never re-dress the capsule slots.
                    PK_NOSNAP(jtrackNow),
                    // 2026-07-10 XP32 POSE-CONFORM (PPBHook.cpp) — read live per frame / edge-
                    // detected; excluded from the capsule change-watch.
                    PK_NOSNAP(poseConform), PK_NOSNAP(poseConformDump), PK_NOSNAP(poseConformRoot), PK_NOSNAP(poseConformEveryN),
                    PK_NOSNAP(poseConformRagdollOffset),
                    PK_NOSNAP(poseConformKids),
                    PK_NOSNAP(pivClavFollowMode), PK_NOSNAP(pivClavFollowGrabHold), PK_NOSNAP(planckSelfCollideNpc),
                    PK_NOSNAP(comReShape), PK_NOSNAP(comReShapeSides), PK_NOSNAP(wcWornData),
                    PK_NOSNAP(pcwOthersNeck), PK_NOSNAP(wcPoseMapper),
                    PK_NOSNAP(lmKeepFullRead), PK_NOSNAP(comReShapeMen),
                    PK_NOSNAP(wcGhostViz),
                    PK_NOSNAP(wcLimbs), PK_NOSNAP(wcWornLimbs),
                    PK_NOSNAP(wcWornRebuiltAsync),
                    PK_NOSNAP(wcBreastPcw),
                    PK_NOSNAP(pcwKids),
                    PK_NOSNAP(wcBreastRows), PK_NOSNAP(comReShapeSpine), PK_NOSNAP(wcWornHipRows),
                    PK_NOSNAP(lmDiskRead), PK_NOSNAP(lmDiskReadKeys), PK_NOSNAP(lmDiskReadMen),
                    PK_NOSNAP(spineReShapeSides), PK_NOSNAP(spineReShapeBack), PK_NOSNAP(pivReScaleBase),
                    PK_NOSNAP(wcWornForward), PK_NOSNAP(sdmRagdollClear), PK_NOSNAP(corpsePinGuard),
                    PK_NOSNAP(pivRagdollBase),
                    PK_NOSNAP(wcWornMixShare), PK_NOSNAP(wcWornShapeXf), PK_NOSNAP(wcWornChainTopDropU),
                    PK_NOSNAP(wcWornDropReAsk),
                    PK_NOSNAP(sbHoldSize), PK_NOSNAP(sbHoldRefU), PK_NOSNAP(sbCoreHoldS),
                    PK_NOSNAP(neckReShape), PK_NOSNAP(neckReShapeMen), PK_NOSNAP(neckReShapeGain), PK_NOSNAP(neckReShapeEstimate),

                    PK_NOSNAP(htEnabled), PK_NOSNAP(htSpecies), PK_NOSNAP(htSeat), PK_NOSNAP(htProof), PK_NOSNAP(htProofDeg), PK_NOSNAP(htWrite),
                    PK_NOSNAP(htRangeU), PK_NOSNAP(htCollideHands), PK_NOSNAP(htCollideWand), PK_NOSNAP(htCollideWorld), PK_NOSNAP(htCollideOwn),
                    PK_NOSNAP(htCollideActors), PK_NOSNAP(htRootWorld), PK_NOSNAP(htOwnRoot), PK_NOSNAP(htLimp), PK_NOSNAP(htLimpDamp), PK_NOSNAP(htRecoverS),
                    PK_NOSNAP(htAlphaMax), PK_NOSNAP(htMaxLin), PK_NOSNAP(htMaxAng), PK_NOSNAP(htInertiaMult), PK_NOSNAP(htWcRoute), PK_NOSNAP(htLog),
                    PK_NOSNAP(htStatsEveryFrames), PK_NOSNAP(htCrbFeel),
                    PK_NOSNAP(htArgHz), PK_NOSNAP(htKhaHz), PK_NOSNAP(htArgDamp), PK_NOSNAP(htKhaDamp), PK_NOSNAP(htArgTipSoft), PK_NOSNAP(htKhaTipSoft),
                    PK_NOSNAP(htArgHoldUp), PK_NOSNAP(htKhaHoldUp), PK_NOSNAP(htArgCone), PK_NOSNAP(htKhaCone), PK_NOSNAP(htArgTwist), PK_NOSNAP(htKhaTwist),
                    PK_NOSNAP(htArgMass), PK_NOSNAP(htKhaMass), PK_NOSNAP(htArgAngDamp), PK_NOSNAP(htKhaAngDamp), PK_NOSNAP(htArgLinDamp), PK_NOSNAP(htKhaLinDamp),
                    PK_NOSNAP(htArgFriction), PK_NOSNAP(htKhaFriction),
                    PK_NOSNAP(htHoldOnce), PK_NOSNAP(htJointCentre),

                    PK_NOSNAP(sbCoreSlipS), PK_NOSNAP(sbCoreSlipEndS), PK_NOSNAP(sbRoll), PK_NOSNAP(sbRollPivotS), PK_NOSNAP(sbRollCapS), PK_NOSNAP(sbRollBandS),

                    PK_NOSNAP(sbSoftUnder), PK_NOSNAP(sbSoftGapS), PK_NOSNAP(sbSoftLinkMult), PK_NOSNAP(sbSoftTip), PK_NOSNAP(sbFitTouchU),
                    PK_NOSNAP(sbHoldJiggle), PK_NOSNAP(breastBigR), PK_NOSNAP(wcBreastRowsBareSkin), PK_NOSNAP(wcWornShapeXfTrunk),

                    PK_NOSNAP(sbSoftCarry), PK_NOSNAP(sbNipFlipGuard), PK_NOSNAP(sbSlipSize),

                    PK_NOSNAP(sbRollCapSlipS), PK_NOSNAP(wcWornShapeXfVote),

                    PK_NOSNAP(htDrive), PK_NOSNAP(htArgSwingHz), PK_NOSNAP(htKhaSwingHz), PK_NOSNAP(htArgSwingFall), PK_NOSNAP(htKhaSwingFall),
                    PK_NOSNAP(htArgSwingDamp), PK_NOSNAP(htKhaSwingDamp), PK_NOSNAP(htArgSwingCarry), PK_NOSNAP(htKhaSwingCarry), PK_NOSNAP(htArgDroopHz),
                    PK_NOSNAP(htKhaDroopHz), PK_NOSNAP(htArgDroopTip), PK_NOSNAP(htKhaDroopTip), PK_NOSNAP(htArgWeight), PK_NOSNAP(htKhaWeight),
                    PK_NOSNAP(htArgRootDroop), PK_NOSNAP(htKhaRootDroop), PK_NOSNAP(htArgCurl), PK_NOSNAP(htKhaCurl), PK_NOSNAP(htArgAnimBias),
                    PK_NOSNAP(htKhaAnimBias), PK_NOSNAP(htTurnCarryDps),

                    PK_NOSNAP(pjAirWind), PK_NOSNAP(pjAirTail), PK_NOSNAP(pjAirMissileU), PK_NOSNAP(pjAirArrowU), PK_NOSNAP(pjAirFlameU), PK_NOSNAP(pjAirConeU),
                    PK_NOSNAP(pjAirBlastU), PK_NOSNAP(pjAirHitU), PK_NOSNAP(pjAirFire), PK_NOSNAP(pjAirFrost), PK_NOSNAP(pjAirDragon), PK_NOSNAP(pjAirSizeBig),
                    PK_NOSNAP(pjAirSizeSmall), PK_NOSNAP(pjAirBlastSize), PK_NOSNAP(pjAirSizeFrom), PK_NOSNAP(pjAirFlameR0), PK_NOSNAP(pjAirFlameSpreadDeg),
                    PK_NOSNAP(pjAirBlastSpeedU), PK_NOSNAP(pjAirCatchS), PK_NOSNAP(pjAirRadial), PK_NOSNAP(pjAirHitS),

                    PK_NOSNAP(pcwOthersTail),

                    PK_NOSNAP(htRestMode), PK_NOSNAP(htRestAvgS),

                    PK_NOSNAP(pjAirPush), PK_NOSNAP(pjAirVoice), PK_NOSNAP(pjAirOther), PK_NOSNAP(pjAirNoHarm), PK_NOSNAP(pjAirHair), PK_NOSNAP(pjAirCape),
                    PK_NOSNAP(rigWorldTestAir),

                    PK_NOSNAP(rigWorldRoomStuckSide),

                    PK_NOSNAP(wcWornStepRule),

                    PK_NOSNAP(wcWornCapOwn),

                    PK_NOSNAP(sbStaleSkinDisk),

                    PK_NOSNAP(heelFixSigned), PK_NOSNAP(heelFixScaled), PK_NOSNAP(turnMirrorLog),

                    PK_NOSNAP(turnMirror),

                    PK_NOSNAP(wcWornGrowShare),

                    PK_NOSNAP(turnMirrorPivots), PK_NOSNAP(turnMirrorChop), PK_NOSNAP(turnMirrorLift), PK_NOSNAP(turnMirrorPelvisWc),

                    PK_NOSNAP(sbCentreFollow), PK_NOSNAP(sbCentreReachS), PK_NOSNAP(sbCentreSkinU),

                    PK_NOSNAP(wcButtFit), PK_NOSNAP(wcButtFitOutU),

                    PK_NOSNAP(sbCentreProjS), PK_NOSNAP(sbCentreProjGain),

                    PK_NOSNAP(rigWorldRoomSoftHold), PK_NOSNAP(rigWorldRoomSoftHoldU), PK_NOSNAP(rigWorldRoomSoftHoldK),

                    PK_NOSNAP(wcButtDress), PK_NOSNAP(wcButtDressOutU),

                    PK_NOSNAP(rigWorldRoomSoftHoldToi),

                    PK_NOSNAP(rigWorldRoomEntry),

                    PK_NOSNAP(htKhaRestMode),

                    PK_NOSNAP(sbMassModel), PK_NOSNAP(sbMassShare), PK_NOSNAP(sbMassInertiaMult), PK_NOSNAP(sbShellBall), PK_NOSNAP(sbTieStrength),
                    PK_NOSNAP(sbTieNipple), PK_NOSNAP(sbLeashOutS), PK_NOSNAP(sbLeashInS), PK_NOSNAP(sbLeashTanS), PK_NOSNAP(sbLeashNipS),
                    PK_NOSNAP(sbBoxSideS), PK_NOSNAP(sbBoxUpS), PK_NOSNAP(sbBoxDownS), PK_NOSNAP(sbBoxOutS), PK_NOSNAP(sbBoxInS),
                    PK_NOSNAP(sbBoxLight), PK_NOSNAP(sbBoxClothing), PK_NOSNAP(sbJiggleInMult), PK_NOSNAP(sbMassTurnHz), PK_NOSNAP(sbMassTurnDamping),
                    PK_NOSNAP(sbMassTouchZeta), PK_NOSNAP(sbRealWeight), PK_NOSNAP(sbCapPinch), PK_NOSNAP(sbCapFingerN), PK_NOSNAP(sbShellFriction),
                    PK_NOSNAP(sbWcOnMass), PK_NOSNAP(sbMassLog), PK_NOSNAP(sbMassKick), PK_NOSNAP(sbMassForceFail),

                    PK_NOSNAP(sbTieBase), PK_NOSNAP(sbTieMid), PK_NOSNAP(sbTieTip), PK_NOSNAP(sbRootBuild), PK_NOSNAP(sbRootTie), PK_NOSNAP(sbRootMid), PK_NOSNAP(sbRootTouchOff), PK_NOSNAP(sbMassHzMult),

                    PK_NOSNAP(sbClassic), PK_NOSNAP(sbClassicTie), PK_NOSNAP(sbClassicTieFree), PK_NOSNAP(sbClassicCoreZeta), PK_NOSNAP(sbClassicBox), PK_NOSNAP(sbClassicCaps),
                    PK_NOSNAP(sbTieTouchSet), PK_NOSNAP(sbMassBallRScale), PK_NOSNAP(sbMassBallScale),

                    PK_NOSNAP(pcwSplitLog), PK_NOSNAP(rigWorldLimbsFromPass), PK_NOSNAP(rigWorldRoomShare),

                    PK_NOSNAP(equipZoneRule), PK_NOSNAP(equipVerifyEarlyS), PK_NOSNAP(handoverDelayS),

                    PK_NOSNAP(wcHipFit), PK_NOSNAP(wcHipFitOutU), PK_NOSNAP(wcButtFitWorker), PK_NOSNAP(wcWornRigUnder), PK_NOSNAP(wcWornBeltBand), PK_NOSNAP(wcWornBeltBandU),

                    PK_NOSNAP(rwTagB), PK_NOSNAP(rwHugVote), PK_NOSNAP(wpnTagSplit), PK_NOSNAP(wpnTagHookFrac),

                    PK_NOSNAP(handoverWhileHeld), PK_NOSNAP(ripDeferFrames), PK_NOSNAP(equipMeshClass), PK_NOSNAP(equipMeshPlugMaxR),

                    PK_NOSNAP(sbNipRod), PK_NOSNAP(sbNipRodJoint), PK_NOSNAP(sbNipRodCone), PK_NOSNAP(sbNipRodTau), PK_NOSNAP(sbNipRodSoft),

                    PK_NOSNAP(lmDiskPreReadAll), PK_NOSNAP(sbFitGrid),

                    PK_NOSNAP(sbFitWorker), PK_NOSNAP(sbFitWorkerPing),

                    PK_NOSNAP(hbModel), PK_NOSNAP(hbMassKg), PK_NOSNAP(hbCoreShare), PK_NOSNAP(hbHzUp), PK_NOSNAP(hbHzDn), PK_NOSNAP(hbHzSide),
                    PK_NOSNAP(hbHzOut), PK_NOSNAP(hbHzIn), PK_NOSNAP(hbZeta), PK_NOSNAP(hbZeta45), PK_NOSNAP(hbHzRot), PK_NOSNAP(hbZetaRot),
                    PK_NOSNAP(hbCone), PK_NOSNAP(hbTwist), PK_NOSNAP(hbTau), PK_NOSNAP(hbRing), PK_NOSNAP(hbShapeHz), PK_NOSNAP(hbShapeZeta),
                    PK_NOSNAP(hbShellGrav), PK_NOSNAP(hbFriction), PK_NOSNAP(hbSeat), PK_NOSNAP(hbSquash), PK_NOSNAP(hbReseatU), PK_NOSNAP(hbOwnArms),
                    PK_NOSNAP(hbPing),

                    PK_NOSNAP(hbHomeRigs),

                    PK_NOSNAP(wcHipTopRule), PK_NOSNAP(wcHipBuryScale), PK_NOSNAP(hbBoneGain), PK_NOSNAP(hbPads), PK_NOSNAP(hbPadOutU), PK_NOSNAP(hbRearThigh),

                    PK_NOSNAP(pcwWorkDrive), PK_NOSNAP(rigWorldRoomFloorRecastU), PK_NOSNAP(pcwWorkerCcd),

                    PK_NOSNAP(rigWorldRoomWorker), PK_NOSNAP(rwPreStepLive),

                    PK_NOSNAP(wcHipTagB),

                    PK_NOSNAP(rigWorldRoomFloorRayProbe),

                    PK_NOSNAP(pcwLean), PK_NOSNAP(pcwLeanMask),

                    PK_NOSNAP(rigWorldRoomStuckPerWorld),

                    PK_NOSNAP(pcwSeatLog), PK_NOSNAP(pcwSeatSpinUs), PK_NOSNAP(pcwSeatRoom),

                    PK_NOSNAP(hbSpringByE), PK_NOSNAP(hbTiltGain), PK_NOSNAP(hbCarry), PK_NOSNAP(hbHzLat), PK_NOSNAP(hbHzMed), PK_NOSNAP(hbIdleCarry),
                    PK_NOSNAP(hbBlockerPullU),

                    PK_NOSNAP(hbFoldGain), PK_NOSNAP(hbGainLat), PK_NOSNAP(hbPadRule), PK_NOSNAP(hbStumbleCarry), PK_NOSNAP(hbBlockerFit), PK_NOSNAP(hbBlockerRoomU),

                    PK_NOSNAP(rigWorldIdleDry), PK_NOSNAP(rigWorldLogSpread),

                    PK_NOSNAP(sbOwnSkinCensus),

                    PK_NOSNAP(hbUnderButtInU),

                    PK_NOSNAP(sbOwnSkin), PK_NOSNAP(sbOwnSkinFollow),

                    PK_NOSNAP(sbOwnSkinButt), PK_NOSNAP(hbOwnPads), PK_NOSNAP(hbOwnSoft), PK_NOSNAP(hbOwnTieSoft), PK_NOSNAP(hbOwnTieMed), PK_NOSNAP(hbOwnTieFirm),
                    PK_NOSNAP(hbOwnRoomSoftU), PK_NOSNAP(hbOwnRoomMedU), PK_NOSNAP(hbOwnRoomFirmU), PK_NOSNAP(hbOwnShapeHzSoft), PK_NOSNAP(hbOwnShapeHzMed),
                    PK_NOSNAP(hbOwnShapeHzFirm), PK_NOSNAP(hbOwnGain), PK_NOSNAP(hbOwnGainLat), PK_NOSNAP(hbOwnTilt), PK_NOSNAP(hbOwnHipHold), PK_NOSNAP(hbOwnTopHold),
                    PK_NOSNAP(hbBlockerDeep), PK_NOSNAP(hbBlockerDeepMidU), PK_NOSNAP(hbBlockerDeepLowU),

                    PK_NOSNAP(heelFixPaired),

                    PK_NOSNAP(sbLayout),

                    PK_NOSNAP(sbLayoutShells), PK_NOSNAP(sbLayoutSkinOutBase), PK_NOSNAP(sbLayoutSkinOutMid), PK_NOSNAP(sbLayoutSkinOutTip), PK_NOSNAP(sbLayoutSkinOutNip),
                    PK_NOSNAP(sbLayoutDepthDials),

                    PK_NOSNAP(rigWorldRoomBodyWins), PK_NOSNAP(rigWorldRoomBodyWinsK), PK_NOSNAP(hbRagdollCarry), PK_NOSNAP(hbOwnPadFit), PK_NOSNAP(hbOwnTurn),

                    PK_NOSNAP(hbOwnNetK), PK_NOSNAP(hbOwnNetEdgeK),

                    PK_NOSNAP(hbSlip), PK_NOSNAP(hbSlipPivotS), PK_NOSNAP(hbSlipCapS), PK_NOSNAP(hbSlipBandS), PK_NOSNAP(hbFirmU), PK_NOSNAP(hbOwnCore),
                    PK_NOSNAP(hbOwnCoreGapU), PK_NOSNAP(sbButtMapV),

                    PK_NOSNAP(sbOwnSkinAll), PK_NOSNAP(sbOwnSkinFollowPlayer),

                    PK_NOSNAP(hbCoreCapFingerN), PK_NOSNAP(hbCoreCapPinch), PK_NOSNAP(hbCoreTouchZeta), PK_NOSNAP(hbCoreRoot), PK_NOSNAP(hbCoreRootTie), PK_NOSNAP(hbCoreBox),

                    PK_NOSNAP(hbLayoutV2), PK_NOSNAP(hbOwnPlace), PK_NOSNAP(hbInner), PK_NOSNAP(hbOwnAxial), PK_NOSNAP(hbOwnLeashTanU), PK_NOSNAP(hbOwnLockRad), PK_NOSNAP(hbOwnRimHold), PK_NOSNAP(hbInnerMassShare), PK_NOSNAP(hbInnerShare), PK_NOSNAP(hbInnerTieSoft), PK_NOSNAP(hbInnerTieMed), PK_NOSNAP(hbInnerTieFirm), PK_NOSNAP(hbInnerRoomSoftU), PK_NOSNAP(hbInnerRoomMedU), PK_NOSNAP(hbInnerRoomFirmU), PK_NOSNAP(hbInnerTanU), PK_NOSNAP(hbInnerHzSoft), PK_NOSNAP(hbInnerHzMed), PK_NOSNAP(hbInnerHzFirm), PK_NOSNAP(hbInnerZeta), PK_NOSNAP(hbInnerRingK), PK_NOSNAP(hbInnerGapMul), PK_NOSNAP(hbInnerCaps), PK_NOSNAP(hbBlockerEdge), PK_NOSNAP(hbGradient), PK_NOSNAP(hbDentMaxU), PK_NOSNAP(hbDentMaxHiU), PK_NOSNAP(hbDentTopS), PK_NOSNAP(hbDentOuterS), PK_NOSNAP(hbWcFit),

                    PK_NOSNAP(hbTether), PK_NOSNAP(hbTetherU), PK_NOSNAP(hbTetherLoS), PK_NOSNAP(hbTetherCheekU), PK_NOSNAP(hbWcFitTurn), PK_NOSNAP(hbWcFitTrustU),

                    PK_NOSNAP(sbOwnLips), PK_NOSNAP(lipRiseMs), PK_NOSNAP(lipFallMs), PK_NOSNAP(lipMorphShare), PK_NOSNAP(lipMorphDepthU),

                    PK_NOSNAP(lipCapsV2), PK_NOSNAP(lipPushV2), PK_NOSNAP(lipFwdShare), PK_NOSNAP(lipNeighbourK), PK_NOSNAP(lipApproach), PK_NOSNAP(lipApproachOpen),
                    PK_NOSNAP(lipApproachFarU), PK_NOSNAP(lipApproachNearU), PK_NOSNAP(lipCapsFollowMorph), PK_NOSNAP(lipTalkYield), PK_NOSNAP(hbPlaceSkinU),

                    PK_NOSNAP(lipCapsV3), PK_NOSNAP(lipPushV3), PK_NOSNAP(lipUpShare), PK_NOSNAP(lipDownShare), PK_NOSNAP(lipMorphHold), PK_NOSNAP(hbNeighbourShare),

                    PK_NOSNAP(lipCapsV4), PK_NOSNAP(lipDirV4), PK_NOSNAP(lipShareV4), PK_NOSNAP(lipShareK), PK_NOSNAP(lipMouthSensor), PK_NOSNAP(lipPartStartU),
                    PK_NOSNAP(lipPartFullU), PK_NOSNAP(mouthTeethAah), PK_NOSNAP(lipSensorNearU), PK_NOSNAP(hbSkinComposed), PK_NOSNAP(hbOwnRebuild),

                    PK_NOSNAP(lipTouchFollow), PK_NOSNAP(lipTeethFirst), PK_NOSNAP(lipSlideDir), PK_NOSNAP(lipCornerMap),

                    PK_NOSNAP(hbDeepSolve), PK_NOSNAP(hbShareSigned), PK_NOSNAP(hbRestTrace), PK_NOSNAP(hbShareTouchOnly),

                    PK_NOSNAP(hsModel), PK_NOSNAP(hsNpc), PK_NOSNAP(hsPlayer), PK_NOSNAP(hsFuta), PK_NOSNAP(hsWorld), PK_NOSNAP(hsRangeU),
                    PK_NOSNAP(hsBaseCone), PK_NOSNAP(hsBasePlaneHard), PK_NOSNAP(hsSegConeSoft), PK_NOSNAP(hsSegConeHard), PK_NOSNAP(hsTwistSoft), PK_NOSNAP(hsTwistHard),
                    PK_NOSNAP(hsTwistTipMult), PK_NOSNAP(hsTauSoft), PK_NOSNAP(hsTauHard), PK_NOSNAP(hsHzSoft), PK_NOSNAP(hsHzHard), PK_NOSNAP(hsZetaSoft),
                    PK_NOSNAP(hsZetaHard), PK_NOSNAP(hsGravSoft), PK_NOSNAP(hsGravHard), PK_NOSNAP(hsLinkKg), PK_NOSNAP(hsInertiaMult), PK_NOSNAP(hsScrotKg),
                    PK_NOSNAP(hsScrotCone), PK_NOSNAP(hsScrotTwist), PK_NOSNAP(hsScrotHz), PK_NOSNAP(hsScrotGrav), PK_NOSNAP(hsTipExtU), PK_NOSNAP(hsQuality),
                    PK_NOSNAP(hsGapU), PK_NOSNAP(hsSmpSwap), PK_NOSNAP(hsCbpcStop), PK_NOSNAP(hsTestBend), PK_NOSNAP(hsLog), PK_NOSNAP(genBendPlayerOwn),

                    PK_NOSNAP(pcwWithMtp),

                    PK_NOSNAP(pivCacheOwner),

                    PK_NOSNAP(hsScenePerActor), PK_NOSNAP(hsOwnProof), PK_NOSNAP(hsRestMode), PK_NOSNAP(hsRestAvgS), PK_NOSNAP(hsHoldWindows), PK_NOSNAP(hsTouchYield),
                    PK_NOSNAP(hsGapMode), PK_NOSNAP(hsPlayerGrabShield),

                    PK_NOSNAP(lipCornerRide), PK_NOSNAP(lipCornerDirDeg), PK_NOSNAP(lipCornerShare), PK_NOSNAP(lipCornerPair), PK_NOSNAP(lipCornerLog),

                    PK_NOSNAP(hbCleftTrace), PK_NOSNAP(hbOwnCleftHold), PK_NOSNAP(hbCleftPair),

                    PK_NOSNAP(hsHardRigid), PK_NOSNAP(hsRigidAtS),

                    PK_NOSNAP(hsRigidByLevel), PK_NOSNAP(hsRigidOnLvl), PK_NOSNAP(hsRigidOffLvl), PK_NOSNAP(hsRigidBaseVel), PK_NOSNAP(hsTouchReal), PK_NOSNAP(hsSoftBrake),
                    PK_NOSNAP(hsScrotFsmp), PK_NOSNAP(hsRestBase),

                    PK_NOSNAP(lipCornerAlongSkin), PK_NOSNAP(lipCornerFadePast),

                    PK_NOSNAP(hbCleftOpen),

                    PK_NOSNAP(rwHugRows), PK_NOSNAP(rwHugRowsFit), PK_NOSNAP(rwHugRowsDev),

                    PK_NOSNAP(apiChoke),

                    PK_NOSNAP(hsFsmpBlind), PK_NOSNAP(hsFsmpReswap), PK_NOSNAP(hsStateHud),

                    PK_NOSNAP(lipOpenGraded), PK_NOSNAP(lipOpenHalfU), PK_NOSNAP(lipOpenFullU), PK_NOSNAP(lipCornerOShape), PK_NOSNAP(lipOUpNextU), PK_NOSNAP(lipOUpEdgeU),
                    PK_NOSNAP(lipODnNextU), PK_NOSNAP(lipODnEdgeU), PK_NOSNAP(lipCornerFadePastU),

                    PK_NOSNAP(hbSpinTrace), PK_NOSNAP(hbShellSpinDamp), PK_NOSNAP(hbSpinDampHz),

                    PK_NOSNAP(apiChokePalm), PK_NOSNAP(apiChokeHud),

                    PK_NOSNAP(hsTipFit), PK_NOSNAP(hsTipFitInsetU), PK_NOSNAP(hsSegHzHard), PK_NOSNAP(hsSegZetaHard), PK_NOSNAP(hsYieldBaseOnly), PK_NOSNAP(hsChainLockAim),
                    PK_NOSNAP(hsGrab), PK_NOSNAP(hsGrabCurlDeg), PK_NOSNAP(hsGrabHz), PK_NOSNAP(hsGrabZeta), PK_NOSNAP(hsGrabStrokeU),

                    PK_NOSNAP(lipOSideInU), PK_NOSNAP(lipTalkEngine), PK_NOSNAP(mouthReassert),

                    PK_NOSNAP(eyeTouch), PK_NOSNAP(eyeProbe), PK_NOSNAP(eyeTouchU), PK_NOSNAP(eyeExitU), PK_NOSNAP(eyeCloseRate), PK_NOSNAP(eyeOpenRate),
                    PK_NOSNAP(eyeOutU), PK_NOSNAP(eyeSensorR), PK_NOSNAP(eyeHalfW), PK_NOSNAP(eyeDx), PK_NOSNAP(eyeDy), PK_NOSNAP(eyeDz), PK_NOSNAP(eyeSwapLR),
                    PK_NOSNAP(eyeLog),

                    PK_NOSNAP(wcHipRide), PK_NOSNAP(wcHipRideTopW), PK_NOSNAP(wcHipRideLowW), PK_NOSNAP(wcHipTopByName),

                    PK_NOSNAP(rwHugFitStyle),

                    PK_NOSNAP(apiChokeOrder),

                    PK_NOSNAP(mouthEnterCornerU),

                    PK_NOSNAP(wcFitKeepLast),

                    PK_NOSNAP(genBendPlayerFrame), PK_NOSNAP(genBendPlayerLiveLvl), PK_NOSNAP(hsTwistHold), PK_NOSNAP(hsHiggsHeldIgnore), PK_NOSNAP(hsGrabNpc), PK_NOSNAP(tuneFramePoll),

                    PK_NOSNAP(planckPassengerLog), PK_NOSNAP(heelNodeLog), PK_NOSNAP(planckPickup), PK_NOSNAP(floorDrivenOnly), PK_NOSNAP(passengerHandsOff),

                    PK_NOSNAP(planckSpinReset),

                    PK_NOSNAP(pcwTenantDriftLog),

                    PK_NOSNAP(apiChokeNotify), PK_NOSNAP(eyeMfgInstant), PK_NOSNAP(lipCornerWall),

                    PK_NOSNAP(hsGrabPalmU), PK_NOSNAP(hsGrabSeatU),

                    PK_NOSNAP(hsGrabFingers), PK_NOSNAP(hsGrabNode), PK_NOSNAP(hsGrabPassEarly),

                    PK_NOSNAP(hsGrabNpcPull), PK_NOSNAP(hsGrabWrist), PK_NOSNAP(hsGrabSeatHiggs), PK_NOSNAP(hsGrabFingHz), PK_NOSNAP(hsGrabFingSnap), PK_NOSNAP(hsGrabSide),

                    PK_NOSNAP(scanSteps),

                    PK_NOSNAP(lipOwnTouch),

                    PK_NOSNAP(hsGrabThumbPose), PK_NOSNAP(hsGrabThumbCurve), PK_NOSNAP(hsGrabWristTiltDeg),

                    PK_NOSNAP(hsGrabWristLine), PK_NOSNAP(hsGrabPassEarlyOwn), PK_NOSNAP(hsGrabPullRamp), PK_NOSNAP(lipRec), PK_NOSNAP(mouthGate), PK_NOSNAP(mouthGateSizeU),

                    PK_NOSNAP(pelvisFollow),

                    PK_NOSNAP(wcBreastFit), PK_NOSNAP(wcBreastFitOutU),

                    PK_NOSNAP(lipHavok), PK_NOSNAP(lipHavokWinU), PK_NOSNAP(lipHavokUpS), PK_NOSNAP(lipHavokCap), PK_NOSNAP(lipHavokHz),

                    PK_NOSNAP(hsGrabFeedVel), PK_NOSNAP(hsTipFitAlong), PK_NOSNAP(hsTipFitThin), PK_NOSNAP(hsPpbSkelOnly), PK_NOSNAP(hsTipFitAsync),

                    PK_NOSNAP(wcButtFitCost), PK_NOSNAP(wcButtTopSpine), PK_NOSNAP(wcHipFitCover), PK_NOSNAP(wcSkinRowCover), PK_NOSNAP(wcBreastFitAsync),

                    PK_NOSNAP(wcEpFit), PK_NOSNAP(wcEpAvgU), PK_NOSNAP(wcEpTopU), PK_NOSNAP(wcEpRingGuard), PK_NOSNAP(wcBreastFitMirror),

                    PK_NOSNAP(lipHavokUpU), PK_NOSNAP(lipHavokBackU), PK_NOSNAP(lipHavokBackSideU), PK_NOSNAP(lipHavokCornerInU), PK_NOSNAP(lipHavokCornerSkin),
                    PK_NOSNAP(lipHavokCheekAvg), PK_NOSNAP(lipHavokRing), PK_NOSNAP(lipHavokInnerOnly),

                    PK_NOSNAP(hsGrabGateDeg), PK_NOSNAP(hsGrabGateSlantMid), PK_NOSNAP(hsGrabGateTiltMid), PK_NOSNAP(hsGrabGateReachU), PK_NOSNAP(hsShowingCheck), PK_NOSNAP(hsTestFuta),

                    PK_NOSNAP(bodyFollowThighTop), PK_NOSNAP(bodyFollowWaist),

                    PK_NOSNAP(lipHavokHeldShare),

                    PK_NOSNAP(hsGrabNeedOpen), PK_NOSNAP(hsTipFitFlat),

                    PK_NOSNAP(hsHold), PK_NOSNAP(hsHoldButton), PK_NOSNAP(hsHoldBendDeg), PK_NOSNAP(hsHoldGameBlock), PK_NOSNAP(hsHoldHiggsOff),

                    PK_NOSNAP(hsOCum), PK_NOSNAP(hsOCumLegFrac), PK_NOSNAP(hsOCumPairs), PK_NOSNAP(hsOCumWindowS), PK_NOSNAP(hsOCumTipU), PK_NOSNAP(hsOCumTrack),

                    PK_NOSNAP(lipHavokShaft),

                    PK_NOSNAP(hsOCumHit), PK_NOSNAP(hsOCumBumperU), PK_NOSNAP(hsOCumStop), PK_NOSNAP(hsOCumHair), PK_NOSNAP(hsOCumEyeS), PK_NOSNAP(hsOCumEyeU),
                    PK_NOSNAP(hsOCumMouthS), PK_NOSNAP(hsOCumMouthU), PK_NOSNAP(hsOCumMouthOpen), PK_NOSNAP(hsOCumOrificeU), PK_NOSNAP(hsOCumSoft), PK_NOSNAP(hsOCumArousal),
                    PK_NOSNAP(hsOCumEvents), PK_NOSNAP(hsOCumMarks), PK_NOSNAP(hsOCumSplash),

                    PK_NOSNAP(hsHoldTravelU),

                    PK_NOSNAP(hsPalmGuard),

                    PK_NOSNAP(hsHoldStick), PK_NOSNAP(hsHoldStickHand), PK_NOSNAP(hsHoldStickU), PK_NOSNAP(hsHoldStickMean), PK_NOSNAP(hsHoldActGuard),
                    PK_NOSNAP(hsOCumMouthCloseS), PK_NOSNAP(hsOCumMouthJaw), PK_NOSNAP(handRealGate), PK_NOSNAP(lipHavokRideAll),
                    PK_NOSNAP(hsHoldSeated),

                    PK_NOSNAP(pushFaceGuard), PK_NOSNAP(pushFaceAngle), PK_NOSNAP(pushFaceHeldIn), PK_NOSNAP(pushFaceFrontU),

                    PK_NOSNAP(bodyFollowShoulder),

                    PK_NOSNAP(pelvHavok), PK_NOSNAP(pelvHavokSet), PK_NOSNAP(pelvHavokLipOutU), PK_NOSNAP(pelvHavokEntOutU), PK_NOSNAP(pelvHavokRimOutU),
                    PK_NOSNAP(pelvHavokAentOutU), PK_NOSNAP(pelvHavokClitU), PK_NOSNAP(pelvHavokInU), PK_NOSNAP(pelvHavokSideU), PK_NOSNAP(pelvHavokAlongU),
                    PK_NOSNAP(pelvHavokTie), PK_NOSNAP(pelvHavokClitHz), PK_NOSNAP(pelvHavokClitZeta), PK_NOSNAP(pelvHavokHz), PK_NOSNAP(pelvHavokCap),
                    PK_NOSNAP(pelvHavokMass), PK_NOSNAP(pelvHavokQuality), PK_NOSNAP(pelvHavokShaft), PK_NOSNAP(pelvHavokSilence), PK_NOSNAP(pelvHavokHerHands),
                    PK_NOSNAP(pelvHavokGtRing),

                    PK_NOSNAP(hsRodDrawnShape), PK_NOSNAP(hsOCumMouthFace), PK_NOSNAP(hsHoldStickAim),

                    PK_NOSNAP(pcwKeepTenants), PK_NOSNAP(sbWornRefit), PK_NOSNAP(pelvHavokBindBySkin),

                    PK_NOSNAP(pelvHavokHoldAtStop),

                    PK_NOSNAP(ownSkinTube), PK_NOSNAP(pelvHavokNoOpeningMesh),

                    PK_NOSNAP(pelvHavokHoldScope), PK_NOSNAP(hsFriction),

                    PK_NOSNAP(pelvHavokHoleRide),

                    PK_NOSNAP(hsGuide), PK_NOSNAP(hsGuideReachU), PK_NOSNAP(hsGuideConeDeg),

                    PK_NOSNAP(pelvHavokInner), PK_NOSNAP(pelvHavokHoleFirst), PK_NOSNAP(pelvHavokInnerFit), PK_NOSNAP(pelvHavokGenitalFollow), PK_NOSNAP(pelvHavokFrontAlongSkin),

                    PK_NOSNAP(pelvHavokNodesBack), PK_NOSNAP(pelvHavokFrontPush),

                    PK_NOSNAP(ostrLink), PK_NOSNAP(ostrKeepU), PK_NOSNAP(sqfxLink),

                    PK_NOSNAP(pelvHavokOwnSide), PK_NOSNAP(pelvHavokHoldFit), PK_NOSNAP(pelvHavokHoodOff), PK_NOSNAP(rmTagPin), PK_NOSNAP(sqfxSwipes), PK_NOSNAP(sqfxDeepHits),

                    PK_NOSNAP(pelvHavokSideHeld), PK_NOSNAP(pelvHavokSideRoom),

                    PK_NOSNAP(sbMassLayB),

                    PK_NOSNAP(hsGuideHeld),

                    PK_NOSNAP(heldOwnShape),

                    PK_NOSNAP(sbFirmNipSoft),

                    PK_NOSNAP(lmDiskReuse), PK_NOSNAP(hangWatchDrawn),

                    PK_NOSNAP(hsGrabBaseLine), PK_NOSNAP(hsSoftPush),

                    PK_NOSNAP(pelvHavokMen),

                    PK_NOSNAP(lmCheckLight),

                    PK_NOSNAP(scenePerActor), PK_NOSNAP(scenePlayerOwn), PK_NOSNAP(hbScene), PK_NOSNAP(genBendScene), PK_NOSNAP(sdmSceneLet),

                    PK_NOSNAP(hsGuideMid), PK_NOSNAP(hsGuideInHole), PK_NOSNAP(hsGuideLine),

                    PK_NOSNAP(lipHeldOwnFull), PK_NOSNAP(heldHullSize), PK_NOSNAP(heldHullLine), PK_NOSNAP(heldHullPlaneFit),

                    PK_NOSNAP(hsSoftPushReach), PK_NOSNAP(hsCanalEndVeto),

                    PK_NOSNAP(lipFitHer), PK_NOSNAP(lipHeldBoxHalf), PK_NOSNAP(hairRigSkipTenant),

                    PK_NOSNAP(hbTouchOnce), PK_NOSNAP(bwOnWorker), PK_NOSNAP(labelMemo), PK_NOSNAP(nodeMemo), PK_NOSNAP(perfSmall), PK_NOSNAP(roomAskOnce),

                    PK_NOSNAP(perfSmall2), PK_NOSNAP(crNearFirst), PK_NOSNAP(wcOnDemand), PK_NOSNAP(pcwSeatMove), PK_NOSNAP(bodyFarStop),

                    PK_NOSNAP(hsWallFirm), PK_NOSNAP(hsGuideByLine),

                    PK_NOSNAP(lipFingerRound), PK_NOSNAP(lipNoKick), PK_NOSNAP(lipRealPartner), PK_NOSNAP(mouthFitHer),

                    PK_NOSNAP(orfSkinTol), PK_NOSNAP(sbSideByUv), PK_NOSNAP(lipHeadPad), PK_NOSNAP(lipHeadUv), PK_NOSNAP(skinStoreFix),

                    PK_NOSNAP(diskReadWorker), PK_NOSNAP(diskHeadWorker), PK_NOSNAP(diskMeasureWorker),

                    PK_NOSNAP(apiPlainNames), PK_NOSNAP(apiLiveSurface), PK_NOSNAP(apiHisShaft), PK_NOSNAP(apiNippleU), PK_NOSNAP(apiOpenSize), PK_NOSNAP(apiPartNow), PK_NOSNAP(genBendMastHold),
                    PK_NOSNAP(apiEyeEvent), PK_NOSNAP(apiDepthNames), PK_NOSNAP(apiSayHud),

                    PK_NOSNAP(apiShaftEvents), PK_NOSNAP(hsOCumBook),

                    PK_NOSNAP(hsPassFive), PK_NOSNAP(hsPassDeep), PK_NOSNAP(hsRodKg),

                    PK_NOSNAP(lipHeadLe), PK_NOSNAP(headLeFile),

                    PK_NOSNAP(pcwCheck), PK_NOSNAP(pcwCheckBreak),

                    PK_NOSNAP(rwPostStepLive), PK_NOSNAP(rigWorldTestPost),

                    PK_NOSNAP(hsFurnSolid),

                    PK_NOSNAP(heelFixDown),

                    PK_NOSNAP(eyeShut),

                    PK_NOSNAP(apiFluidSource),

                    PK_NOSNAP(ppbCheck), PK_NOSNAP(ppbCheckBreak),

                    PK_NOSNAP(apiWord), PK_NOSNAP(apiWordFirmX), PK_NOSNAP(apiWordGentleS), PK_NOSNAP(apiWordHeadU), PK_NOSNAP(apiWordChestU), PK_NOSNAP(apiWordTrunkU),
                    PK_NOSNAP(apiWordOpeningU), PK_NOSNAP(apiWordBreastU), PK_NOSNAP(apiWordButtU), PK_NOSNAP(apiWordThighU), PK_NOSNAP(apiWordUpperArmU), PK_NOSNAP(apiWordCalfU),
                    PK_NOSNAP(apiWordForearmU), PK_NOSNAP(apiWordFootU), PK_NOSNAP(apiWordHandU), PK_NOSNAP(apiWordJumpU),

                    PK_NOSNAP(hsRigidOffS),

                    PK_NOSNAP(htWeatherWind), PK_NOSNAP(htWindLeanDeg), PK_NOSNAP(htWindScale), PK_NOSNAP(htWindSeat), PK_NOSNAP(htWindSmoothS), PK_NOSNAP(htWindTurnDeg),
                    PK_NOSNAP(htWater), PK_NOSNAP(htWaterFloat), PK_NOSNAP(htWaterDrag), PK_NOSNAP(htWaterDrag2), PK_NOSNAP(htWaterBandU), PK_NOSNAP(htWaterCurrent),
                    PK_NOSNAP(htWaterGate), PK_NOSNAP(htWaterHold), PK_NOSNAP(htWaterAirCut),

                    PK_NOSNAP(mouthGateMany), PK_NOSNAP(mouthGateRadiusU),

                    PK_NOSNAP(apiWordHeadFirmU), PK_NOSNAP(apiWordChestFirmU), PK_NOSNAP(apiWordTrunkFirmU), PK_NOSNAP(apiWordOpeningFirmU), PK_NOSNAP(apiWordBreastFirmU),
                    PK_NOSNAP(apiWordButtFirmU), PK_NOSNAP(apiWordThighFirmU), PK_NOSNAP(apiWordUpperArmFirmU), PK_NOSNAP(apiWordCalfFirmU), PK_NOSNAP(apiWordForearmFirmU),
                    PK_NOSNAP(apiWordFootFirmU), PK_NOSNAP(apiWordHandFirmU), PK_NOSNAP(apiWordEyeU), PK_NOSNAP(apiWordRunCarry), PK_NOSNAP(apiWordTapGentle), PK_NOSNAP(apiWordSwing),
                    PK_NOSNAP(apiWordSwingU), PK_NOSNAP(apiWordSwingFirmU), PK_NOSNAP(apiWordDentFirmU), PK_NOSNAP(apiWordPushFirm), PK_NOSNAP(apiWordFurniture),
                    PK_NOSNAP(apiMouthByStage), PK_NOSNAP(apiRawGrace), PK_NOSNAP(apiGrabHeldNode), PK_NOSNAP(equipUndressMark),

                    PK_NOSNAP(apiStrokes), PK_NOSNAP(apiStrokeSliceS),

                    PK_NOSNAP(gtPieces),

                    PK_NOSNAP(hpGenRestFromFile), PK_NOSNAP(htWaterFloatAlive),

                    PK_NOSNAP(htWaterLift), PK_NOSNAP(sqfxWindowS),
                    // 2026-07-09 NPC FINGER TEST v2 (NpcFingerTest.cpp) — read live per frame,
                    // excluded from the capsule change-watch.
                    PK_NOSNAP(npcFingerEnable), PK_NOSNAP(npcFingerCount), PK_NOSNAP(npcFingerR), PK_NOSNAP(npcFingerOwnBody), PK_NOSNAP(npcFingerFollow),
                    PK_NOSNAP(npcTailTest), PK_NOSNAP(npcTailR), PK_NOSNAP(npcTailOffScale), PK_NOSNAP(nodeCensusNow),
                    // 2026-07-11 FSMP PUSH (FsmpLink.cpp) -- physics-thread reads, live.
                    PK_NOSNAP(fsmpPush), PK_NOSNAP(fsmpPushForce), PK_NOSNAP(fsmpPushMaxForce),
                    PK_NOSNAP(fsmpPushMinDispU),
                    // 2026-07-13 MULTI-RIG (NpcFingerTest.cpp): global push multiplier +
                    // the always-on garment-rig master switch — read live per frame.
                    PK_NOSNAP(fsmpPushMult), PK_NOSNAP(npcFollower), PK_NOSNAP(fsmpFlexCompat),
                    PK_NOSNAP(npcGenCap), PK_NOSNAP(npcGenCapFemale), PK(npcGenMassKg), PK(npcGenR), PK(npcGenAlpha),
                    PK_NOSNAP(genBend), PK_NOSNAP(genBendPlayer), PK_NOSNAP(genBendMax),
                    PK_NOSNAP(genBendUpMs), PK_NOSNAP(genBendHoldSec), PK_NOSNAP(genBendDecaySec),
                    PK_NOSNAP(genBendArousal), PK_NOSNAP(genBendTouchU),
                    PK_NOSNAP(npcRigRangeU), PK_NOSNAP(npcRigRangeHystU), PK_NOSNAP(npcRigMaxActors),
                    PK_NOSNAP(apiTouch), PK_NOSNAP(apiHz), PK_NOSNAP(apiTouchU), PK_NOSNAP(apiExitPadU),
                    PK_NOSNAP(apiMaxActors), PK_NOSNAP(apiRangeU), PK_NOSNAP(apiFistTipPalmU),
                    PK_NOSNAP(apiEvents), PK_NOSNAP(apiLog), PK_NOSNAP(apiHairTarget), PK_NOSNAP(apiBreastPadU), PK_NOSNAP(apiBreastPadSlope),
                    PK_NOSNAP(apiRawEvents), PK_NOSNAP(apiWeaponRMaxU), PK_NOSNAP(apiObjectRMaxU),
                    PK_NOSNAP(apiSubRegionInEvent),
                    PK_NOSNAP(apiSuppressHeldHand),
                    PK_NOSNAP(apiDwellS), PK_NOSNAP(apiDwellHeadS), PK_NOSNAP(apiDwellComS),
                    PK_NOSNAP(apiDwellSensorS), PK_NOSNAP(apiDwellTailS),
                    PK_NOSNAP(higgsPokeFix),
                    PK_NOSNAP(npcFingerTipU), PK_NOSNAP(npcFingerMassKg), PK_NOSNAP(npcGarmentMassKg), PK_NOSNAP(npcTailMassKg), PK_NOSNAP(npcSilentVelMS), PK_NOSNAP(npcGarmentMat), PK_NOSNAP(npcFingerAlpha),
                    PK_NOSNAP(npcFingerCurlGain), PK_NOSNAP(npcFingerCurlDecay), PK_NOSNAP(npcFingerCurlMax), PK_NOSNAP(npcFingerCurlMode), PK_NOSNAP(npcFingerCurlLagGate),
                    PK_NOSNAP(fsmpMassScale), PK_NOSNAP(fsmpContactGate), PK_NOSNAP(fsmpContactDevU), PK_NOSNAP(fsmpContactHoldMS),
                    PK_NOSNAP(npcFingerVsClutter), PK_NOSNAP(npcFingerVsWorld), PK_NOSNAP(npcFingerVsNpc),
                    PK_NOSNAP(npcFingerSnapU), PK_NOSNAP(npcFingerMaxVel), PK_NOSNAP(npcFingerGravity),
                    PK_NOSNAP(npcFingerLog),
                    // 2026-07-13 PERF log demotion: flips the spdlog level (CapFixPollFile applies
                    // it) — a log verbosity change must never re-dress the capsule slots.
                    PK_NOSNAP(logVerbose),
                    // 2026-07-13 measured-scale master switch — NOSNAP (edge-detected in
                    // CapFixPollFile bumps the gen itself; snapshot would double-fire).
                    PK_NOSNAP(measuredScaleEnable), PK_NOSNAP(measuredScaleRefId), PK_NOSNAP(refCapNow),
                    // 2026-07-14 BODY SCALE (CapFix CapRegionScaleOf) — master gate + per-region gains +
                    // clamp bounds are SNAP so a factor/clamp edit bumps the gen and re-dresses every driven
                    // NPC; the dump trigger is NOSNAP (a diagnostic flip must not itself re-dress).
                    PK(bodyScale), PK(bodyScaleChest), PK(bodyScaleBreasts), PK(bodyScaleBelly),
                    PK(bodyScaleWaist), PK(bodyScaleButt), PK(bodyScaleThighs), PK(bodyScaleArms),
                    PK(bodyScaleHead), PK(bodyScaleClampLo), PK(bodyScaleClampHi), PK_NOSNAP(bodyScaleDump),
                    // 2026-07-18 morph translation + shrink boost + body material — all SNAP so an edit
                    // re-dresses every driven NPC immediately (that's the point of dialing them live).
                    PK(bodyShiftBreastsUpU), PK(bodyShiftBreastsFwdU), PK(bodyShiftButtBackU),
                    PK(bodyScaleLoBoost), PK(npcBodyMat),
                    // 2026-07-18 ROUTE B measured trueShape: master + neutrals re-dress (PK);
                    // bands + dump are calibration-session live reads (NOSNAP).
                    PK(meshShape), PK(meshNeutralChest), PK(meshNeutralBreasts), PK(meshNeutralBelly),
                    PK(meshNeutralWaist), PK(meshNeutralButt), PK(meshNeutralThighs), PK(meshNeutralArms),
                    PK_NOSNAP(meshShapeDump), PK_NOSNAP(meshArmFrac), PK_NOSNAP(meshMarkers), PK_NOSNAP(meshBoneTest),
                    PK(boneShape), PK(boneNeutralChest), PK(boneNeutralBreasts), PK(boneNeutralBelly),
                    PK(boneNeutralWaist), PK(boneNeutralButt), PK(boneNeutralThighs), PK(boneNeutralArms),
                    PK(boneNeutralCup), PK(boneNeutralBreastZ), PK(boneNeutralBreastAbs), PK(boneNeutralButtAbs),
                    PK_NOSNAP(lmNipU), PK_NOSNAP(lmNipV), PK_NOSNAP(lmBrUpU), PK_NOSNAP(lmBrUpV),
                    PK_NOSNAP(lmBrDnU), PK_NOSNAP(lmBrDnV), PK_NOSNAP(lmChestU), PK_NOSNAP(lmChestV),
                    PK_NOSNAP(lmBellyU), PK_NOSNAP(lmBellyV), PK_NOSNAP(lmWaistU), PK_NOSNAP(lmWaistV),
                    PK_NOSNAP(lmButtU), PK_NOSNAP(lmButtV),
                    PK_NOSNAP(lmLegAU), PK_NOSNAP(lmLegAV), PK_NOSNAP(lmLegBU), PK_NOSNAP(lmLegBV),
                    PK_NOSNAP(lmArmAU), PK_NOSNAP(lmArmAV), PK_NOSNAP(lmArmBU), PK_NOSNAP(lmArmBV),
                    PK_NOSNAP(lmNoseU), PK_NOSNAP(lmNoseV), PK_NOSNAP(lmChinU), PK_NOSNAP(lmChinV),
                    PK(lmButtFit), PK_NOSNAP(lmButtOutU), PK_NOSNAP(lmButtPosGain),
                    PK_NOSNAP(lmButtNeutX), PK_NOSNAP(lmButtNeutY), PK_NOSNAP(lmButtNeutZ),
                    PK_NOSNAP(lmLegacyButtNeutX), PK_NOSNAP(lmLegacyButtNeutY), PK_NOSNAP(lmLegacyButtNeutZ),

                    PK_NOSNAP(lmNeutNipX),   PK_NOSNAP(lmNeutNipY),   PK_NOSNAP(lmNeutNipZ),
                    PK_NOSNAP(lmNeutBrUpX),  PK_NOSNAP(lmNeutBrUpY),  PK_NOSNAP(lmNeutBrUpZ),
                    PK_NOSNAP(lmNeutBrDnX),  PK_NOSNAP(lmNeutBrDnY),  PK_NOSNAP(lmNeutBrDnZ),
                    PK_NOSNAP(lmNeutChestX), PK_NOSNAP(lmNeutChestY), PK_NOSNAP(lmNeutChestZ),
                    PK_NOSNAP(lmNeutBellyX), PK_NOSNAP(lmNeutBellyY), PK_NOSNAP(lmNeutBellyZ),
                    PK_NOSNAP(lmNeutWaistX), PK_NOSNAP(lmNeutWaistY), PK_NOSNAP(lmNeutWaistZ),
                    PK_NOSNAP(lmNeutButtX),  PK_NOSNAP(lmNeutButtY),  PK_NOSNAP(lmNeutButtZ),

                    PK_NOSNAP(lmLegacyNeutNipX),   PK_NOSNAP(lmLegacyNeutNipY),   PK_NOSNAP(lmLegacyNeutNipZ),
                    PK_NOSNAP(lmLegacyNeutBrUpX),  PK_NOSNAP(lmLegacyNeutBrUpY),  PK_NOSNAP(lmLegacyNeutBrUpZ),
                    PK_NOSNAP(lmLegacyNeutBrDnX),  PK_NOSNAP(lmLegacyNeutBrDnY),  PK_NOSNAP(lmLegacyNeutBrDnZ),
                    PK_NOSNAP(lmLegacyNeutChestX), PK_NOSNAP(lmLegacyNeutChestY), PK_NOSNAP(lmLegacyNeutChestZ),
                    PK_NOSNAP(lmLegacyNeutBellyX), PK_NOSNAP(lmLegacyNeutBellyY), PK_NOSNAP(lmLegacyNeutBellyZ),
                    PK_NOSNAP(lmLegacyNeutWaistX), PK_NOSNAP(lmLegacyNeutWaistY), PK_NOSNAP(lmLegacyNeutWaistZ),
                    PK_NOSNAP(lmLegacyNeutButtX),  PK_NOSNAP(lmLegacyNeutButtY),  PK_NOSNAP(lmLegacyNeutButtZ),
                    PK_NOSNAP(lmDecoyNipX),   PK_NOSNAP(lmDecoyNipY),   PK_NOSNAP(lmDecoyNipZ),
                    PK_NOSNAP(lmDecoyChestX), PK_NOSNAP(lmDecoyChestY), PK_NOSNAP(lmDecoyChestZ),
                    PK_NOSNAP(lmDecoyButtX),  PK_NOSNAP(lmDecoyButtY),  PK_NOSNAP(lmDecoyButtZ),
                    // UV ReShape — master switch, ring gains, breast model
                    PK(lmReShape), PK_NOSNAP(lmMeshSkinFirst), PK_NOSNAP(lmKeepLastGood),
                    PK(lmGainMChest), PK(lmGainMBelly), PK(lmGainMWaist),
                    PK(lmGainMButt), PK(lmGainMThigh), PK(lmGainMArm),
                    PK_NOSNAP(lmGainChest), PK_NOSNAP(lmGainBelly), PK_NOSNAP(lmGainWaist),
                    PK_NOSNAP(lmGainButt),  PK_NOSNAP(lmClampLo),   PK_NOSNAP(lmClampHi),
                    PK_NOSNAP(lmGainThigh), PK_NOSNAP(lmGainArm),
                    PK(lmStrengthChest), PK(lmStrengthBelly), PK(lmStrengthWaist),
                    PK(lmStrengthButt),  PK(lmStrengthThigh), PK(lmStrengthArm),
                    PK_NOSNAP(lmNeutLegChord), PK_NOSNAP(lmNeutArmChord),

                    PK(lmLegacyStrengthChest), PK(lmLegacyStrengthBelly), PK(lmLegacyStrengthWaist),
                    PK(lmLegacyStrengthButt),  PK(lmLegacyStrengthThigh), PK(lmLegacyStrengthArm),
                    PK_NOSNAP(lmLegacyNeutLegChord), PK_NOSNAP(lmLegacyNeutArmChord),
                    // MALE NEUTRAL SHAPE (2026-08-21) — 14 floats, live like the female set
                    PK_NOSNAP(lmNeutMChestX), PK_NOSNAP(lmNeutMChestY), PK_NOSNAP(lmNeutMChestZ),
                    PK_NOSNAP(lmNeutMBellyX), PK_NOSNAP(lmNeutMBellyY), PK_NOSNAP(lmNeutMBellyZ),
                    PK_NOSNAP(lmNeutMWaistX), PK_NOSNAP(lmNeutMWaistY), PK_NOSNAP(lmNeutMWaistZ),
                    PK_NOSNAP(lmNeutMButtX),  PK_NOSNAP(lmNeutMButtY),  PK_NOSNAP(lmNeutMButtZ),
                    PK_NOSNAP(lmNeutMLegChord), PK_NOSNAP(lmNeutMArmChord),
                    PK_NOSNAP(lmNeutNoseChin), PK_NOSNAP(lmGainHead),

                    PK(lmHeadMethod), PK_NOSNAP(lmNeutEyeSpacing), PK_NOSNAP(lmGainHeadEye),
                    PK_NOSNAP(lmNeutHeadBoundR), PK_NOSNAP(lmGainHeadSkull), PK(lmHeadNodeScale),
                    // ReTouch ghost zones + mouth touch
                    PK_NOSNAP(ghostZones), PK_NOSNAP(ghostViz), PK_NOSNAP(ghostRangeU),
                    PK_NOSNAP(ghostBreastPadU), PK_NOSNAP(ghostButtPadU),
                    PK_NOSNAP(mouthGhostAX), PK_NOSNAP(mouthGhostAY), PK_NOSNAP(mouthGhostAZ),
                    PK_NOSNAP(mouthGhostBX), PK_NOSNAP(mouthGhostBY), PK_NOSNAP(mouthGhostBZ),
                    PK_NOSNAP(mouthGhostR), PK_NOSNAP(mouthEnterU), PK_NOSNAP(mouthExitU),
                    PK_NOSNAP(mouthPhonemeIdx), PK_NOSNAP(mouthPhonemeMax),
                    PK_NOSNAP(mouthPhoneme2Idx), PK_NOSNAP(mouthPhoneme2Max), PK_NOSNAP(mouthNeedFinger),
                    PK_NOSNAP(mouthDeepChinU), PK_NOSNAP(mouthDeepPalU),
                    PK_NOSNAP(mouthThroatChild), PK_NOSNAP(mouthThroatU),
                    PK_NOSNAP(mouthKhaE1), PK_NOSNAP(mouthKhaE2), PK_NOSNAP(mouthKhaE3),
                    PK_NOSNAP(mouthKhaC1), PK_NOSNAP(mouthKhaC2),
                    PK_NOSNAP(mouthArgE1), PK_NOSNAP(mouthArgE2), PK_NOSNAP(mouthArgE3),
                    PK_NOSNAP(mouthArgC1), PK_NOSNAP(mouthArgC2), PK_NOSNAP(mouthBeastEnterU),
                    PK_NOSNAP(mouthRampIn), PK_NOSNAP(mouthRampOut), PK_NOSNAP(mouthFingerBox),
                    PK_NOSNAP(touchProbe), PK_NOSNAP(touchProbeRangeU),
                    // 2026-08-19 ORIFICE DRIVE (Orifice.cpp) — read live per frame, and a gape
                    // dial must never re-dress capsules, so the whole block is NOSNAP.
                    PK_NOSNAP(orificeEnable), PK_NOSNAP(orificeVaginal), PK_NOSNAP(orificeAnal),
                    PK_NOSNAP(orificeOral), PK_NOSNAP(orificeGateTol), PK_NOSNAP(orificeEaseHz),
                    PK_NOSNAP(orificeRadiusGain), PK_NOSNAP(orificeRefRadU),
                    PK_NOSNAP(orificeFingerRadU),
                    PK_NOSNAP(orificeVagMinU), PK_NOSNAP(orificeVagMaxU),
                    PK_NOSNAP(orificeAnalMinU), PK_NOSNAP(orificeAnalMaxU),
                    PK_NOSNAP(orificeRangeU), PK_NOSNAP(orificeForeignHoldS),
                    PK_NOSNAP(orificeLog),
                    // 2026-07-26 DISMEMBER GUARD (DF/NGD ↔ PLANCK) — NOSNAP (never re-dress capsules)
                    PK_NOSNAP(dgEnable), PK_NOSNAP(dgGraceDeadS), PK_NOSNAP(dgLog),
                    PK_NOSNAP(dgDeathIgnore), PK_NOSNAP(dgCloneStrip), PK_NOSNAP(dgStripDelayS),
                    PK_NOSNAP(dgDeferDf), PK_NOSNAP(dgHeadTrack),
                    PK_NOSNAP(dgDeathCut), PK_NOSNAP(dgDeathCutDelayS), PK_NOSNAP(dgDeathNodeTries),
                    PK_NOSNAP(dgHitLocated), PK_NOSNAP(dgHitMaxDistU),
                    PK_NOSNAP(dgHeadSkel), PK_NOSNAP(dgHeadSkelHoldS), PK_NOSNAP(dgHeadPark), PK_NOSNAP(dgHeadStripHair), PK_NOSNAP(dgHeadGrabFix), PK_NOSNAP(dgHeadPlanck), PK_NOSNAP(dgVictimPlanck), PK_NOSNAP(genProbe), PK(maleGeometry), PK_NOSNAP(handBoxRelAlpha), PK_NOSNAP(handBoxPhaseLog), PK_NOSNAP(handBoxStepDt), PK_NOSNAP(handBoxTrack), PK_NOSNAP(handBoxWarp), PK_NOSNAP(playerWand), PK_NOSNAP(playerWandR), PK_NOSNAP(playerWandPart), PK_NOSNAP(playerWandLog), PK_NOSNAP(headBox), PK_NOSNAP(headBoxHalfXU), PK_NOSNAP(headBoxHalfYU), PK_NOSNAP(headBoxHalfZU), PK_NOSNAP(headBoxOffXU), PK_NOSNAP(headBoxOffYU), PK_NOSNAP(headBoxOffZU), PK_NOSNAP(headBoxPart), PK_NOSNAP(headBoxMaxVel), PK_NOSNAP(headBoxLog), PK_NOSNAP(headBoxVrikComp), PK_NOSNAP(headBoxRider), PK_NOSNAP(pushStepFallRag), PK_NOSNAP(pushStepFallFrames), PK_NOSNAP(pushStepFallGraceS), PK_NOSNAP(ragFrame), PK_NOSNAP(ragFramePost), PK_NOSNAP(pushStepOnset), PK_NOSNAP(handBoxPrivGroup), PK_NOSNAP(handBoxPrivGroupId), PK_NOSNAP(handBoxNullUserData), PK_NOSNAP(sceneSuspendHands), PK_NOSNAP(sceneFirstDistU), PK_NOSNAP(apiWeaponDrawnOnly), PK_NOSNAP(weaponSheathedColOff), PK_NOSNAP(pivGuardCombatLoose), PK_NOSNAP(handStop), PK_NOSNAP(pushStep), PK_NOSNAP(pushStepRepeatS), PK_NOSNAP(pushStepStopS), PK_NOSNAP(pushStepWalkU), PK_NOSNAP(pushStepSpeedU), PK_NOSNAP(pushStepWeapon), PK_NOSNAP(pushStepDispU), PK_NOSNAP(pushStepDispGain), PK_NOSNAP(pushStepSensor), PK_NOSNAP(pushStepSettleS), PK_NOSNAP(pushStepRefracS), PK_NOSNAP(pushStepSpeedRefU), PK_NOSNAP(pushStepSpeedMinU), PK_NOSNAP(pushStepSpeedMaxU), PK_NOSNAP(pushStepRampInS), PK_NOSNAP(pushStepRampOutS), PK_NOSNAP(pushStepExtendMul), PK_NOSNAP(pushStepStopU), PK_NOSNAP(pushStepMulChest), PK_NOSNAP(pushStepMulBelly), PK_NOSNAP(pushStepMulWaist), PK_NOSNAP(pushStepMulCom), PK_NOSNAP(pushStepMulThigh), PK_NOSNAP(pushStepRampFloor), PK_NOSNAP(pushStepResumeS), PK_NOSNAP(pushStepExitSpeedU), PK_NOSNAP(pushStepNearU), PK_NOSNAP(pushStepDirOffDeg), PK_NOSNAP(pushStepAccel), PK_NOSNAP(pushStepDecel), PK_NOSNAP(pushStepRotPct), PK_NOSNAP(pushStepAngAccel), PK_NOSNAP(pushStepWalkRun), PK_NOSNAP(pushStepVelGainS), PK_NOSNAP(pushStepLeverF), PK_NOSNAP(pushStepChain), PK_NOSNAP(pushStepHemiDot), PK_NOSNAP(pushStepLeverGateU), PK_NOSNAP(pushStepBreastMul), PK_NOSNAP(pushStepRampMinFrac), PK_NOSNAP(pushStepRateVetoU), PK_NOSNAP(pushStepSideGain), PK_NOSNAP(pushStepMulHead), PK_NOSNAP(pushStepMulNeck), PK_NOSNAP(pushStepHeadTrig), PK_NOSNAP(pushStepPressU), PK_NOSNAP(pushStepIdleProbe), PK_NOSNAP(pushStepPeakWindowS), PK_NOSNAP(pushStepBaseAlpha), PK_NOSNAP(objectPadMaxU), PK_NOSNAP(apiObjectBox), PK_NOSNAP(objectBoxMaxU), PK_NOSNAP(pushStepDispSlowU), PK_NOSNAP(pushStepDispFastU), PK_NOSNAP(pushStepRateFastU), PK_NOSNAP(pushStepFacePush), PK_NOSNAP(pushStepReaction), PK_NOSNAP(pushStepStaggerU), PK_NOSNAP(pushStepStaggerRate), PK_NOSNAP(pushStepRagdollU), PK_NOSNAP(pushStepReactCoolS), PK_NOSNAP(pushStepRagSettleS), PK_NOSNAP(pushStepRagMaxVelU), PK_NOSNAP(pushStepEscalate), PK_NOSNAP(pushStepLatTrig), PK_NOSNAP(pushStepRateWinS), PK_NOSNAP(pushStepSpeedTrack), PK_NOSNAP(pushStepSpeedUpU), PK_NOSNAP(pushStepSpeedDownU), PK_NOSNAP(apiPalmProbe), PK_NOSNAP(pushStepReactGraceS), PK_NOSNAP(pushStepStaggerFace), PK_NOSNAP(pushStepStaggerFaceDeg), PK_NOSNAP(pushStepStaggerMagMin), PK_NOSNAP(pushStepSpeedExp), PK_NOSNAP(pushStepEngageWinRate), PK_NOSNAP(pushStepStaggerDirFlip), PK_NOSNAP(pushStepLiftRag), PK_NOSNAP(pushStepLiftFeetU), PK_NOSNAP(pushStepLiftSettleS), PK_NOSNAP(pushStepStaggerFaceSrc), PK_NOSNAP(pushStepStaggerTurnMode), PK_NOSNAP(pushStepBarU), PK_NOSNAP(pushStepBarHeadU), PK_NOSNAP(pushStepObjectPush), PK_NOSNAP(pushStepObjectBarMul), PK_NOSNAP(pushStepLiftRestU), PK_NOSNAP(pushStepLiftLogHz), PK_NOSNAP(pushStepWalkFaceSplit), PK_NOSNAP(pushSenseTriad), PK_NOSNAP(pushSenseZ), PK_NOSNAP(pushSenseBaseFreezeU), PK_NOSNAP(pushSenseBaseHoldS), PK_NOSNAP(pushSenseStandDownS), PK_NOSNAP(pushStepTierChain), PK_NOSNAP(pushStepTierHoldS), PK_NOSNAP(pushStepHandTravelU), PK_NOSNAP(pushStepHandTravelSideU), PK_NOSNAP(pushStepBarMidU), PK_NOSNAP(pushStepStaggerMidU), PK_NOSNAP(pushStepRagdollMidU), PK_NOSNAP(pushStepBarHighU), PK_NOSNAP(pushStepStaggerHighU), PK_NOSNAP(pushStepRagdollHighU), PK_NOSNAP(pushStepKnockSrcU), PK_NOSNAP(pushStepAnchorSrc), PK_NOSNAP(pushStepAnchorTrunkOnly), PK_NOSNAP(pushStepLiftGait), PK_NOSNAP(pushStepTravelMode), PK_NOSNAP(pushStepTravelWalkU), PK_NOSNAP(pushStepTravelStumbleU), PK_NOSNAP(pushStepTravelRagdollU), PK_NOSNAP(pushStepOriginHoldS), PK_NOSNAP(pushStepSoftExclude), PK_NOSNAP(pushStepSelfMoveGate), PK_NOSNAP(pushStepVoteN), PK_NOSNAP(pushStepLever), PK_NOSNAP(pushStepCrossRefU), PK_NOSNAP(pushStepCrossExp), PK_NOSNAP(pushStepCrossMinFrac), PK_NOSNAP(pushStepCrossFloorU), PK_NOSNAP(pushStepOffCom), PK_NOSNAP(pushStepOffSpine0), PK_NOSNAP(pushStepOffSpine1), PK_NOSNAP(pushStepOffSpine2), PK_NOSNAP(pushStepOffNeck), PK_NOSNAP(pushStepOffHead),
                    PK_NOSNAP(pushStepBarStumbleCom), PK_NOSNAP(pushStepBarStumbleSpine0),
                    PK_NOSNAP(pushStepBarStumbleSpine1), PK_NOSNAP(pushStepBarStumbleSpine2),
                    PK_NOSNAP(pushStepBarStumbleNeck), PK_NOSNAP(pushStepBarStumbleHead),
                    PK_NOSNAP(pushStepBarRagCom), PK_NOSNAP(pushStepBarRagSpine0),
                    PK_NOSNAP(pushStepBarRagSpine1), PK_NOSNAP(pushStepBarRagSpine2),
                    PK_NOSNAP(pushStepBarRagNeck), PK_NOSNAP(pushStepBarRagHead),
                    PK_NOSNAP(pushStepEquipSettleS), PK_NOSNAP(pushStepPressEventU), PK_NOSNAP(pushStepPressEventGapS), PK_NOSNAP(pushStepWalkReCapS), PK_NOSNAP(pushStepOffWalkAdd), PK_NOSNAP(pushStepDirTrack), PK_NOSNAP(pushStepDirTrackDeg), PK_NOSNAP(pushStepDirTrackMinU), PK_NOSNAP(pushStepNoDistCap), PK_NOSNAP(pushStepRagEscalate), PK_NOSNAP(pushStepRagEscalateMinS), PK_NOSNAP(pushStepWalkOffCom), PK_NOSNAP(pushStepWalkOffSpine0), PK_NOSNAP(pushStepWalkOffSpine1), PK_NOSNAP(pushStepWalkOffSpine2), PK_NOSNAP(pushStepWalkOffNeck), PK_NOSNAP(pushStepWalkOffHead), PK_NOSNAP(pushStepStopFrac), PK_NOSNAP(pushStepStopMinU), PK_NOSNAP(pushStepStopMaxA), PK_NOSNAP(pushStepLiftSymU), PK_NOSNAP(pushStepLiftRiseU), PK_NOSNAP(pushStepLiftRestSpreadU), PK_NOSNAP(pushStepLiftZoneRule), PK_NOSNAP(pushStepLiftThighSplit), PK_NOSNAP(pushStepLiftRiseFromContact), PK_NOSNAP(pushStepLiftEngineAttr), PK_NOSNAP(pushStepLiftThighMask), PK_NOSNAP(pushStepLiftOneLegU), PK_NOSNAP(pushStepLiftWalkVerdict), PK_NOSNAP(pushStepLiftWalkFrames), PK_NOSNAP(pushStepLiftGroundU), PK_NOSNAP(pushStepLiftGroundS), PK_NOSNAP(pushStepLiftSitGuard), PK_NOSNAP(pushStepFurnSitState), PK_NOSNAP(pushStepFurnLean), PK_NOSNAP(pushStepLiftComU),
                    PK_NOSNAP(pushStepLiftGroundMaxS), PK_NOSNAP(pushStepLiftTeleportU), PK_NOSNAP(pushStepLiftTeleportS), PK_NOSNAP(pushStepLiftRunGate), PK_NOSNAP(pushStepLiftRunOnN), PK_NOSNAP(pushStepLiftRunOffN), PK_NOSNAP(pushStepCombatGate), PK_NOSNAP(pushStepKillMoveGate), PK_NOSNAP(mouthProbe), PK_NOSNAP(mouthProbeOffXU), PK_NOSNAP(mouthProbeOffZU), PK_NOSNAP(mouthProbeOutU), PK_NOSNAP(mouthProbeHalfWU), PK_NOSNAP(mouthProbeR), PK_NOSNAP(mouthProbeSource), PK_NOSNAP(mouthProbeLeverU), PK_NOSNAP(mouthKissLips), PK_NOSNAP(mouthKissLipU), PK_NOSNAP(mouthKissExitU), PK_NOSNAP(mouthProbeLog), PK_NOSNAP(furnProbe), PK_NOSNAP(outfitGuard), PK_NOSNAP(brace), PK_NOSNAP(braceNearU), PK_NOSNAP(braceHoldS), PK_NOSNAP(uprightGuard), PK_NOSNAP(uprightGraceS), PK_NOSNAP(uprightRateRad), PK_NOSNAP(uprightMinRad), PK_NOSNAP(followRagGuard), PK_NOSNAP(followRagGraceS), PK_NOSNAP(poseSmooth), PK_NOSNAP(poseSpikeDeg), PK_NOSNAP(poseSpikeU), PK_NOSNAP(poseSmoothMs), PK_NOSNAP(poseSpikeLog), PK_NOSNAP(poseSpikeKinkU), PK_NOSNAP(poseSpikeRangeU), PK_NOSNAP(legSet), PK_NOSNAP(legSetThighMult), PK_NOSNAP(legSetCalfMult), PK_NOSNAP(legSetThighBaseU), PK_NOSNAP(legSetCalfBaseU), PK_NOSNAP(legSetThighReach), PK_NOSNAP(legSetCalfToSole), PK_NOSNAP(legSetAnkleU), PK_NOSNAP(legSetShape), PK_NOSNAP(legSetBuildsPerFrame), PK_NOSNAP(legSetLog), PK_NOSNAP(wcBody), PK_NOSNAP(wcBodyBuildsPerFrame), PK_NOSNAP(wcBodyLog), PK_NOSNAP(wcBodyScale), PK_NOSNAP(wcBodyKeepOffset), PK_NOSNAP(wcBuildingEarly), PK_NOSNAP(wcHeadThird), PK_NOSNAP(wcChestProudU), PK_NOSNAP(wcChestRide), PK_NOSNAP(wcNeck), PK_NOSNAP(wcWorn), PK_NOSNAP(wcWornReachU), PK_NOSNAP(rigWorld),PK_NOSNAP(rigWorldLog), PK_NOSNAP(rigWorldBuildsPerFrame), PK_NOSNAP(rigWorldFloor), PK_NOSNAP(rigWorldPlayerSet), PK_NOSNAP(rigWorldArms), PK_NOSNAP(rigWorldHead), PK_NOSNAP(rigWorldLegs), PK_NOSNAP(rigWorldLimbPose), PK_NOSNAP(rigWorldBreast),PK_NOSNAP(rigWorldTest), PK_NOSNAP(rigWorldTestHands), PK_NOSNAP(rigWorldTestStrands), PK_NOSNAP(rigWorldTestLinks), PK_NOSNAP(rigWorldTestMassKg), PK_NOSNAP(rigWorldTestFreeze), PK_NOSNAP(rigWorldTestBody), PK_NOSNAP(rigWorldPlaceAtRest), PK_NOSNAP(rigWorldJumpU), PK_NOSNAP(rigWorldJumpPlayerU), PK_NOSNAP(rigWorldFloorDown), PK_NOSNAP(rigWorldFloorDeep), PK_NOSNAP(rigWorldFloorUnderHer), PK_NOSNAP(rigWorldFloorFromLimbs), PK_NOSNAP(pcwDealByCost), PK_NOSNAP(pcwOthers), PK_NOSNAP(rigWorldRoomProbe), PK_NOSNAP(rigWorldRoomProbeRangeU), PK_NOSNAP(rigWorldRoomFacts), PK_NOSNAP(rigWorldRoomPin), PK_NOSNAP(rigWorldRoomSelfTest), PK_NOSNAP(rigWorldRoomQuality), PK_NOSNAP(rigWorldRoom), PK_NOSNAP(rigWorldRoomFloor), PK_NOSNAP(rigWorldRoomReachU), PK_NOSNAP(rigWorldRoomDoorHold), PK_NOSNAP(rigWorldRoomPlainProbe), PK_NOSNAP(rigWorldRoomFloorGround), PK_NOSNAP(rigWorldRoomOneWay), PK_NOSNAP(rigWorldRoomStuck), PK_NOSNAP(rigWorldRoomStuckU), PK_NOSNAP(rigWorldRoomSphere), PK_NOSNAP(rigWorldRoomStuckBorn), PK_NOSNAP(rigWorldLandProbe), PK_NOSNAP(rigWorldLandPin), PK_NOSNAP(rigWorldFreeOwn), PK_NOSNAP(rigWorldTenantUnpin), PK_NOSNAP(rigWorldLand), PK_NOSNAP(rigWorldLandUnder), PK_NOSNAP(rigWorldRoomMoveProbe), PK_NOSNAP(rigWorldRoomMove), PK_NOSNAP(rigWorldPlayerBody), PK_NOSNAP(pcwCreatures), PK_NOSNAP(sheathFit), PK_NOSNAP(wpnPhys), PK_NOSNAP(wpnHz), PK_NOSNAP(wpnDamping), PK_NOSNAP(wpnConeDeg), PK_NOSNAP(wpnTwistDeg), PK_NOSNAP(wpnMassSword), PK_NOSNAP(wpnMassDagger), PK_NOSNAP(wpnMassAxe), PK_NOSNAP(wpnMassMace), PK_NOSNAP(wpnMassScb), PK_NOSNAP(wpnHiltR), PK_NOSNAP(wpnOwnLegs), PK_NOSNAP(wpnSleepCbpc), PK_NOSNAP(wpnSleepU), PK_NOSNAP(wpnWakeU), PK_NOSNAP(wpnBoundRSword), PK_NOSNAP(wpnBoundRDagger), PK_NOSNAP(wpnBoundRAxe), PK_NOSNAP(wpnBoundRMace), PK_NOSNAP(rigWorldTestFloorLiftU), PK_NOSNAP(pcwOverlapLog), PK_NOSNAP(pcwOne), PK_NOSNAP(holdGuard), PK_NOSNAP(higgsTagFix), PK_NOSNAP(higgsTagRestS), PK_NOSNAP(higgsTagRestU), PK_NOSNAP(higgsTagWhileHeld), PK_NOSNAP(reDrive), PK_NOSNAP(reDriveCom), PK_NOSNAP(reDriveSpine0), PK_NOSNAP(reDriveSpine1), PK_NOSNAP(reDriveSpine2), PK_NOSNAP(reDriveNeck), PK_NOSNAP(reDriveHead), PK_NOSNAP(reDriveUpperArmR), PK_NOSNAP(reDriveForearmR), PK_NOSNAP(reDriveHandR), PK_NOSNAP(reDriveUpperArmL), PK_NOSNAP(reDriveForearmL), PK_NOSNAP(reDriveHandL), PK_NOSNAP(reDriveThighR), PK_NOSNAP(reDriveCalfR), PK_NOSNAP(reDriveFootR), PK_NOSNAP(reDriveThighL), PK_NOSNAP(reDriveCalfL), PK_NOSNAP(reDriveFootL), PK_NOSNAP(divProbe), PK_NOSNAP(divProbeEveryN), PK_NOSNAP(divProbeGapU), PK_NOSNAP(divProbeAlpha), PK_NOSNAP(divProbeHoldN), PK_NOSNAP(divProbePlayerU), PK_NOSNAP(divProbeReportS), PK_NOSNAP(sceneMode), PK_NOSNAP(bumperSceneOff), PK_NOSNAP(bumperSceneExcite), PK_NOSNAP(planckLoosenOurs), PK_NOSNAP(planckLoosenGlobal), PK_NOSNAP(planckGainHier), PK_NOSNAP(planckGainVel), PK_NOSNAP(planckGainPos), PK_NOSNAP(armProbe), PK_NOSNAP(legProbe), PK_NOSNAP(driveDamping), PK_NOSNAP(forceKeyframe), PK_NOSNAP(touchProbeHud), PK_NOSNAP(touchProbeHudU),
                     PK_NOSNAP(pcwOthersSoft),
                     PK_NOSNAP(rigWorldOffsetBlendS),
                     PK_NOSNAP(hopLog), PK_NOSNAP(hopLogU),
                     PK_NOSNAP(hopSnapU),
                     PK_NOSNAP(rigWorldFarPark),
                     PK_NOSNAP(pcwBreastGame), PK_NOSNAP(pushStepLiftProbe),
                     PK_NOSNAP(wpnBack), PK_NOSNAP(wpnHeld),
                     PK_NOSNAP(wcWornAsync), PK_NOSNAP(wcWornReuse),
                     PK_NOSNAP(wcNeckPart),
                     PK_NOSNAP(wcWornSkin), PK_NOSNAP(wcWornSinkW), PK_NOSNAP(higgsMinPhysFps),
                     PK_NOSNAP(spineWatch), PK_NOSNAP(spineWatchHz), PK_NOSNAP(spineWatchS), PK_NOSNAP(spineWatchRangeU),
                     PK_NOSNAP(physSteps), PK_NOSNAP(physStepsOneAboveFps), PK_NOSNAP(physStepsCountFrames),
                     PK_NOSNAP(calibFurnSitState), PK_NOSNAP(pushIdleBreak), PK_NOSNAP(pushIdleBreakDrawn), PK_NOSNAP(pivLatchCheck), PK_NOSNAP(pivLatchTolPct), PK_NOSNAP(pivLatchClean), PK_NOSNAP(pivLatchCleanTol), PK_NOSNAP(wcWornF6), PK_NOSNAP(wcWornGrooveU), PK_NOSNAP(privateShapes), PK_NOSNAP(cloneScaleFix), PK_NOSNAP(shapeCensus),
                     PK_NOSNAP(physStepsThreeBelowFps),
                     PK_NOSNAP(pjAir), PK_NOSNAP(pjAirLog), PK_NOSNAP(wcWornPlate),
                     PK_NOSNAP(dressGate), PK_NOSNAP(dressGateDropU), PK_NOSNAP(dressGateDropLegacyU), PK_NOSNAP(dressGateTouch),
                    PK_NOSNAP(lmBrAYc), PK_NOSNAP(lmBrAYm), PK_NOSNAP(lmBrBYc), PK_NOSNAP(lmBrBYm),
                    PK_NOSNAP(lmBrAZc), PK_NOSNAP(lmBrAZm), PK_NOSNAP(lmBrBZc), PK_NOSNAP(lmBrBZm),
                    PK_NOSNAP(lmBrRc),  PK_NOSNAP(lmBrRm),  PK_NOSNAP(lmBrAX),
                    PK_NOSNAP(lmBrHK), PK_NOSNAP(lmBrMidZ0), PK_NOSNAP(lmBrCupSat), PK_NOSNAP(lmLegacyBrCupSat),
                    PK_NOSNAP(lmBrSagLo), PK_NOSNAP(lmBrSagHi),
                    PK_NOSNAP(lmBrLatK), PK_NOSNAP(lmBrLatX), PK_NOSNAP(lmBrLatY0),
                    PK_NOSNAP(tipProbeX), PK_NOSNAP(tipProbeY), PK_NOSNAP(tipProbeZ),
                    PK_NOSNAP(nipUVu), PK_NOSNAP(nipUVv),
                    PK(meshRadiusGain), PK(meshShiftButtK), PK(meshShiftBreastFwdK),
                    PK(meshShiftBreastZK), PK(meshNeutralBreastZ), PK(meshNeutralBreastCup), PK_NOSNAP(meshCupFrac),
                    PK_NOSNAP(meshBandChestLo), PK_NOSNAP(meshBandChestHi),
                    PK_NOSNAP(meshBandBreastLo), PK_NOSNAP(meshBandBreastHi),
                    PK_NOSNAP(meshBandBellyLo), PK_NOSNAP(meshBandBellyHi),
                    PK_NOSNAP(meshBandWaistLo), PK_NOSNAP(meshBandWaistHi),
                    PK_NOSNAP(meshBandButtLo), PK_NOSNAP(meshBandButtHi),
                    PK_NOSNAP(meshBandThighLo), PK_NOSNAP(meshBandThighHi),
                    PK_NOSNAP(meshBandArmLo), PK_NOSNAP(meshBandArmHi),
                    // 2026-07-09 PLAYER HAND 4-BOX (HandBox.cpp) — read live per frame,
                    // excluded from the capsule change-watch.
                    PK_NOSNAP(higgsSlabHalfX), PK_NOSNAP(higgsSlabHalfY), PK_NOSNAP(higgsSlabHalfZ),
                    PK_NOSNAP(higgsSlabAllowGrow),
                    PK_NOSNAP(handBoxEnable), PK_NOSNAP(handBoxArm), PK_NOSNAP(handBoxFollowMode),
                    PK_NOSNAP(handBoxTipFrac), PK_NOSNAP(handBoxPlateTipFrac), PK_NOSNAP(handBoxPlateLenFrac),
                    PK_NOSNAP(handBoxSlabLenFrac),
                    PK_NOSNAP(handBoxPlateTiltDeg), PK_NOSNAP(handBoxPlateTiltAxis),
                    PK_NOSNAP(handBoxPlateTilt2Deg), PK_NOSNAP(handBoxPlateTilt2Axis),
                    PK_NOSNAP(handBoxIdxHalfW), PK_NOSNAP(handBoxIdxHalfT),
                    PK_NOSNAP(handBoxSlabHalfT), PK_NOSNAP(handBoxPad), PK_NOSNAP(handBoxSubLayer),
                    PK_NOSNAP(handBoxMaxVel), PK_NOSNAP(handBoxLeashU), PK_NOSNAP(handBoxRebuildFrac), PK_NOSNAP(handBoxBeast), PK_NOSNAP(handBoxDump),

                    PK_NOSNAP(handBoxAwayGate), PK_NOSNAP(handBoxAwayU), PK_NOSNAP(handBoxHiggsWandU),
                    PK_NOSNAP(hangWatch),

                    PK_NOSNAP(handBoxPlateOffX), PK_NOSNAP(handBoxPlateOffY), PK_NOSNAP(handBoxPlateOffZ),
                    PK_NOSNAP(handBoxPlateHalfW), PK_NOSNAP(handBoxPlateHalfT),
                    PK_NOSNAP(handBoxIdxOffX), PK_NOSNAP(handBoxIdxOffY), PK_NOSNAP(handBoxIdxOffZ),
                    PK_NOSNAP(handBoxIdxTiltDeg), PK_NOSNAP(handBoxIdxTiltAxis), PK_NOSNAP(handBoxDumpNow),
                };

                x.byName.reserve(1024);
                x.snapFields.reserve(896);   // wave-2b: 276 snapped scalars + 496 child floats = 772
                for (const auto& k : kScalars) {
                    x.byName.emplace(k.name, k.p);
                    if (k.snap) x.snapFields.push_back(k.p);
                }
                // Torso bhkListShape children (wave-2b bake): 62 blocks x 8 keys = 496, ZERO branches.
                // spine0C/spine1C stay at 10 (MAX capacity): the wave-2b NIF has only 7/6 children, but
                // keeping the registration at 10 keeps the parked spare tuning lines (spine0 C8-C10 /
                // spine1 C7-C10) parseable as inert no-ops (the apply loop never reaches them). spine2C
                // is 12 (2 breast children added); capHeadC (10) is NEW — head is now a bhkListShape.
                // 2026-08-22: raised in lock-step with Tuning.h array sizes, CapFixChildKnobs and
                // CapFixChildSlot ChildPtr bounds for the male SCULPT headroom (5 coupled edits).
                // ⚠ The TOP index of four of these rows is a LANDMARK PROBE — reference geometry,
                // never shipped. Authoritative strip list (knobs AND nif children):
                // Report/Precision Physic Bodies Module/23_Male_Body_Build_And_Sculpt.md §"LANDMARK PROBES".
                const ChildArray kArrays[] = {
                    { "capSpine0C", g_tune.spine0C, 12 },   // 2026-08-22: 10 -> 12; C12 = WAISTLINE probe — STRIP BEFORE SHIP
                    { "capSpine1C", g_tune.spine1C, 13 },   // 2026-08-22: 12 -> 13; C13 = BELLY probe — STRIP BEFORE SHIP
                    { "capSpine2C", g_tune.spine2C, 27 },
                    { "capHeadC",   g_tune.headC,   34 },   // 2026-07-19: 16 -> 22 (horn/antler seeds; C15/C16 = Khajiit ears on beast heads); 2026-08-22: 24 -> 34 (spares only, no probe)
                    { "capNeckC",   g_tune.neckC,    4 },
                    { "capComC",    g_tune.comC,    43 },
                };
                static const char* kSuf[8] = { "Enable", "AX", "AY", "AZ", "BX", "BY", "BZ", "R" };
                char buf[40];
                for (const auto& ca : kArrays) {
                    for (int i = 0; i < ca.n; ++i) {
                        float* base = &ca.arr[i].enable;             // 8 contiguous floats (static_assert'd)
                        for (int s = 0; s < 8; ++s) {
                            std::snprintf(buf, sizeof buf, "%s%d%s", ca.stem, i + 1, kSuf[s]);
                            x.byName.emplace(buf, base + s);
                            x.snapFields.push_back(base + s);
                        }
                    }
                }
                return x;
            }();
            return t;
        }

#undef PK4
#undef PK8
#undef PK_NOSNAP
#undef PK

    }   // anonymous namespace

    namespace {
        struct Held { const char* key; float* p; float value; float back; };
        constexpr int         kMaxHeld = 24;
        Held                  g_held[kMaxHeld];
        int                   g_heldN = 0;
        std::mutex            g_heldMx;
        std::atomic<bool>     g_heldAny{ false };
        std::atomic<unsigned> g_parseCount{ 0 };
        bool HeldKeepsFileValue(float* a_p, float a_val) {
            std::scoped_lock lk(g_heldMx);
            for (int i = 0; i < g_heldN; ++i)
                if (g_held[i].p == a_p) { g_held[i].back = a_val; return true; }
            return false;
        }

        std::mutex          g_fileSetMx;
        std::vector<float*> g_fileSet;
        void FileSetsPublish(std::vector<float*>& a_set) {
            std::sort(a_set.begin(), a_set.end());
            a_set.erase(std::unique(a_set.begin(), a_set.end()), a_set.end());
            std::scoped_lock lk(g_fileSetMx);
            g_fileSet.swap(a_set);
        }
        bool FileSets(float* a_p) {
            std::scoped_lock lk(g_fileSetMx);
            return std::binary_search(g_fileSet.begin(), g_fileSet.end(), a_p);
        }

        struct UserKey { float* p; const char* key; float under; float compiled; bool line; };
        std::vector<UserKey>& UserKeys() {
            static std::vector<UserKey> s_k = [] {
                std::vector<UserKey>  v;
                static const GrabTune kDef{};
                const TuneIndex&      idx = Index();
                for (int f = 0; f < UserRule::kFlat; ++f) {
                    const auto& t = UserRule::T(f);
                    if (!t.key || t.in != UserRule::In::kMain) continue;
                    const auto it = idx.byName.find(t.key);
                    if (it == idx.byName.end() || std::find(idx.snapFields.begin(), idx.snapFields.end(), it->second) != idx.snapFields.end()) {
                        logger::info("PPB SETTINGS: {} does nothing in this build: PPB has no {}key '{}'", UserRule::R(f).name, it == idx.byName.end() ? "" : "live ", t.key);
                        continue;
                    }
                    const float c = *reinterpret_cast<const float*>(reinterpret_cast<const char*>(&kDef) + (reinterpret_cast<const char*>(it->second) - reinterpret_cast<const char*>(&g_tune)));
                    v.push_back({ it->second, t.key, c, c, false });
                }
                return v;
            }();
            return s_k;
        }
        void UserBegin() {
            for (auto& k : UserKeys()) { k.under = k.compiled; k.line = false; }
        }
        bool UserLine(float* a_p, float a_val) {
            for (auto& k : UserKeys())
                if (k.p == a_p) { k.under = a_val; k.line = true; return true; }
            return false;
        }
        void UserApply() {
            for (const auto& k : UserKeys()) {
                const float v = UserSettings::Over(UserRule::In::kMain, k.key, k.under, k.line);
                if (g_heldAny.load(std::memory_order_relaxed) && HeldKeepsFileValue(k.p, v)) continue;
                *k.p = v;
            }
        }

        TuneHold BreastHoldSet(const char* a_key, float a_value, float* a_was) {
            namespace BT = PpbBreast::Tuning;
            const float cur  = BT::Get().*BT::FieldOf(a_key);
            float       back = cur;
            {
                std::scoped_lock lk(g_heldMx);
                int i = 0;
                while (i < g_heldN && !(g_held[i].p == nullptr && std::strcmp(g_held[i].key, a_key) == 0)) ++i;
                if (i == g_heldN) {
                    if (g_heldN >= kMaxHeld) return TuneHold::kFull;
                    g_held[g_heldN++] = { a_key, nullptr, a_value, cur };
                    g_heldAny.store(true, std::memory_order_relaxed);
                } else
                    g_held[i].value = a_value;
                back = g_held[i].back;
            }
            if (a_was) *a_was = back;
            BT::Set(a_key, a_value);
            return TuneHold::kOk;
        }
    }
    TuneHold TuneHoldCheck(const char* a_key) {
        const TuneIndex& idx = Index();
        const auto it = idx.byName.find(a_key ? a_key : "");
        if (it == idx.byName.end()) {

            const int kind = PpbBreast::Tuning::KeyKind(a_key);
            return kind == 1 ? TuneHold::kOk : (kind == 2 ? TuneHold::kSnapshotted : TuneHold::kUnknownKey);
        }
        return std::find(idx.snapFields.begin(), idx.snapFields.end(), it->second) != idx.snapFields.end() ? TuneHold::kSnapshotted
                                                                                                            : TuneHold::kOk;
    }
    TuneHold TuneHoldSet(const char* a_key, float a_value, float* a_was) {
        if (const TuneHold c = TuneHoldCheck(a_key); c != TuneHold::kOk) return c;
        const auto pit = Index().byName.find(a_key);
        if (pit == Index().byName.end()) return BreastHoldSet(a_key, a_value, a_was);
        float* p = pit->second;
        std::scoped_lock lk(g_heldMx);
        for (int i = 0; i < g_heldN; ++i)
            if (g_held[i].p == p) { g_held[i].value = a_value; *p = a_value; if (a_was) *a_was = g_held[i].back; return TuneHold::kOk; }
        if (g_heldN >= kMaxHeld) return TuneHold::kFull;
        g_held[g_heldN++] = { a_key, p, a_value, *p };
        if (a_was) *a_was = *p;
        *p = a_value;
        g_heldAny.store(true, std::memory_order_relaxed);
        return TuneHold::kOk;
    }

    bool TunePresetWrite(const char* a_key, float a_value, bool* a_fileKept) {
        if (a_fileKept) *a_fileKept = false;
        const TuneIndex& idx = Index();
        const auto it = idx.byName.find(a_key ? a_key : "");
        if (it == idx.byName.end()) return false;
        if (std::find(idx.snapFields.begin(), idx.snapFields.end(), it->second) != idx.snapFields.end()) return false;
        if (FileSets(it->second)) {
            if (a_fileKept) *a_fileKept = true;
            return true;
        }
        if (g_heldAny.load(std::memory_order_relaxed) && HeldKeepsFileValue(it->second, a_value)) return true;
        *it->second = a_value;
        return true;
    }
    int TuneHoldReleaseAll(const char** a_keys, float* a_now, int a_cap) {
        const char* bKey[kMaxHeld]{};
        int         bAt[kMaxHeld]{};
        int         nb = 0;
        int         n  = 0;
        {
            std::scoped_lock lk(g_heldMx);
            for (int i = 0; i < g_heldN; ++i) {
                if (g_held[i].p)
                    *g_held[i].p = g_held[i].back;
                else {
                    bKey[nb]  = g_held[i].key;
                    bAt[nb++] = i;
                }
                if (i < a_cap) {
                    if (a_keys) a_keys[i] = g_held[i].key;
                    if (a_now)  a_now[i]  = g_held[i].back;
                }
            }
            n       = g_heldN;
            g_heldN = 0;
            g_heldAny.store(false, std::memory_order_relaxed);
        }

        for (int j = 0; j < nb; ++j) {
            namespace BT = PpbBreast::Tuning;
            const BT::Values kDef{};
            const float      v = BT::Set(bKey[j], EarlyReadKnob(bKey[j], kDef.*BT::FieldOf(bKey[j])));
            if (a_now && bAt[j] < a_cap) a_now[bAt[j]] = v;
        }
        return n;
    }
    int TuneHoldCount() {
        std::scoped_lock lk(g_heldMx);
        return g_heldN;
    }
    unsigned TuneParseCount() { return g_parseCount.load(std::memory_order_relaxed); }

    // Hot-reload the PPB params from a plain "key value" text file. Lines starting with
    // '#'/';' are comments. Missing/unparseable -> keep current value (safe). DEV path first
    // (the exact staging file we edit live), then the shipped virtual path.
    // Shared by ReloadGrabTune (open+parse) and CapFixPollFile (mtime precheck).
    static const char* kTunePaths[] = {
        "D:/Games/My Skyrim/mods/Precision Physic Bodies/SKSE/Plugins/PPB_tuning.txt",  // dev live-edit
        "Data/SKSE/Plugins/PPB_tuning.txt",                                             // shipped (USVFS)
    };

    float EarlyReadKnob(const char* key, float fallback)
    {
        if (!key || !*key) return fallback;
        std::ifstream f;
        for (auto* p : kTunePaths) { f.open(p); if (f.is_open()) break; f.clear(); }
        if (!f.is_open()) return UserSettings::OverEarly(key, fallback);
        std::string line, k; float v;
        float found = fallback;
        while (std::getline(f, line)) {
            if (line.empty() || line[0] == '#' || line[0] == ';') continue;
            std::istringstream ss(line);
            if (!(ss >> k >> v)) continue;
            if (k == key) found = v;      // last occurrence wins, matching the full parser
        }
        return UserSettings::OverEarly(key, found);
    }

    // Returns the kTunePaths entry actually opened (nullptr if none could be opened) so
    // CapFixPollFile commits the mtime only after a SUCCESSFUL parse of the SAME file
    // (2026-07-13 review MEDIUM: committing on stat-success alone wedged stale values
    // when the stat read attributes but the open transiently failed on a locked file).
    const char* ReloadGrabTune() {
        std::ifstream f; const char* opened = nullptr;
        for (auto* p : kTunePaths) { f.open(p); if (f.is_open()) { opened = p; break; } }
        if (!f.is_open()) {
            static bool s_warned = false;
            if (!s_warned) { s_warned = true; logger::info("GrabTune: tuning file NOT FOUND (using compiled defaults)"); }
            UserApply();
            return nullptr;
        }
        const TuneIndex& idx = Index();
        std::string line, key; float val;
        std::vector<float*> fileSet;
        fileSet.reserve(1024);
        UserBegin();
        while (std::getline(f, line)) {
            if (line.empty() || line[0] == '#' || line[0] == ';') continue;
            std::istringstream ss(line);
            if (!(ss >> key >> val)) continue;
            auto it = idx.byName.find(key);
            if (it != idx.byName.end()) {
                fileSet.push_back(it->second);
                if (UserLine(it->second, val)) continue;

                if (g_heldAny.load(std::memory_order_relaxed) && HeldKeepsFileValue(it->second, val)) continue;
                *it->second = val;
            }
        }
        UserApply();
        FileSetsPublish(fileSet);
        g_parseCount.fetch_add(1, std::memory_order_relaxed);
        static bool s_loggedLoad = false;
        if (!s_loggedLoad) {   // one-time proof the file IS read + the active values
            s_loggedLoad = true;
            logger::info("GrabTune parser: table-driven, {} keys indexed, {} snapshot fields "
                         "(heelFix + fingerCap* excluded from the generation watch)",
                         idx.byName.size(), idx.snapFields.size());
            logger::info("GrabTune FILE LOADED from '{}': heelFix={:.0f} pivAutoSeat={:.0f} pivClavFollow={:.0f} capAutoFit={:.0f} "
                         "capEnables=[hand{:.0f} fore{:.0f} upper{:.0f} head{:.0f} c1{:.0f} c2{:.0f} c3{:.0f} s0{:.0f} s1{:.0f} s2{:.0f} "
                         "neck{:.0f} thigh{:.0f} calf{:.0f} foot{:.0f} com{:.0f}] "
                         "pivEnables=[W{:.0f} E{:.0f} S{:.0f} s0{:.0f} s1{:.0f} s2{:.0f} N{:.0f} H{:.0f} hip{:.0f} knee{:.0f} ankle{:.0f}] "
                         "upU=[W{:.1f} E{:.1f} S{:.1f} s0{:.1f} s1{:.1f} s2{:.1f} N{:.1f} H{:.1f} hip{:.1f} knee{:.1f} ankle{:.1f}]",
                         opened ? opened : "?", g_tune.heelFix, g_tune.pivAutoSeat, g_tune.pivClavFollow, g_tune.capAutoFit,
                         g_tune.capHandEnable, g_tune.capForeEnable, g_tune.capUpperEnable, g_tune.capHeadEnable,
                         g_tune.capHandC1Enable, g_tune.capHandC2Enable, g_tune.capHandC3Enable,
                         g_tune.capSpine0Enable, g_tune.capSpine1Enable, g_tune.capSpine2Enable,
                         g_tune.capNeckEnable, g_tune.capThighEnable, g_tune.capCalfEnable, g_tune.capFootEnable, g_tune.capComEnable,
                         g_tune.pivWristEnable, g_tune.pivElbowEnable, g_tune.pivShoulderEnable,
                         g_tune.pivSpine0Enable, g_tune.pivSpine1Enable, g_tune.pivSpine2Enable,
                         g_tune.pivNeckEnable, g_tune.pivHeadEnable, g_tune.pivHipEnable, g_tune.pivKneeEnable, g_tune.pivAnkleEnable,
                         g_tune.pivWristUpU, g_tune.pivElbowUpU, g_tune.pivShoulderUpU,
                         g_tune.pivSpine0UpU, g_tune.pivSpine1UpU, g_tune.pivSpine2UpU,
                         g_tune.pivNeckUpU, g_tune.pivHeadUpU, g_tune.pivHipUpU, g_tune.pivKneeUpU, g_tune.pivAnkleUpU);
        }
        return opened;
    }

    // ── CAP FIX control (console `capfix` = re-read the tuning file + arm a new generation; the hook
    // applies the values to each driven NPC's RIGHT-hand capsule once per generation). ──
    static std::atomic<unsigned> g_capFixGen{ 0 };
    unsigned CapFixGen() { return g_capFixGen.load(std::memory_order_relaxed); }
    void PivReScaleClearAll();

    void CapFixSet(const float a[3], const float b[3], float r) {
        g_tune.capHandEnable = 1.f;
        g_tune.capHandAX = a[0]; g_tune.capHandAY = a[1]; g_tune.capHandAZ = a[2];
        g_tune.capHandBX = b[0]; g_tune.capHandBY = b[1]; g_tune.capHandBZ = b[2];
        g_tune.capHandR  = r;
        g_capFixGen.fetch_add(1, std::memory_order_relaxed);
    }

    static std::atomic<bool> g_pollByDrive{ false };
    void CapFixPollFile() {
        g_pollByDrive.store(true, std::memory_order_relaxed);
        static std::chrono::steady_clock::time_point s_last{};
        const auto now = std::chrono::steady_clock::now();
        if (std::chrono::duration_cast<std::chrono::milliseconds>(now - s_last).count() < 1000) return;
        s_last = now;

        if (UserSettings::Poll()) {
            UserApply();
            Ini::SettingsChanged();
            const auto want = g_tune.logVerbose > 0.5f ? spdlog::level::debug : spdlog::level::info;
            if (auto log = spdlog::default_logger(); log && log->level() != want) { log->set_level(want); log->flush_on(want); }
            UserSettings::Say();
        }

        {
            static int s_lastCRS = -1, s_lastCRSS = -1;
            const int  crs = ComReShapeOn() ? 1 : 0, crss = ComReShapeSidesMode();
            if (s_lastCRS != crs) {
                if (s_lastCRS != -1) {   // skip the first-load baseline
                    g_capFixGen.fetch_add(1, std::memory_order_relaxed);
                    logger::info("CapFix comReShape -> {} (gen {}) - re-dressing: a rebuilt woman's COM front / sides {}", crs,
                                 g_capFixGen.load(std::memory_order_relaxed), crs ? "follow her waist (comReShape 1)" : "stay the anchor (comReShape 0)");
                }
                s_lastCRS = crs;
            }
            if (s_lastCRSS != crss) {
                if (s_lastCRSS != -1) {   // skip the first-load baseline
                    g_capFixGen.fetch_add(1, std::memory_order_relaxed);
                    logger::info("CapFix comReShapeSides -> {} (gen {}) - re-dressing: her two side COM capsules take her {}", crss,
                                 g_capFixGen.load(std::memory_order_relaxed),
                                 crss == 2 ? "MEASURED SIDE per end (her disk read's ring profile; at comReShapeSpine 2 - else her waist ratio)"
                                 : crss == 1 ? "THIGH ratio" : "WAIST ratio");
                }
                s_lastCRSS = crss;
            }
        }

        {
            static int s_lastCRSM = -1;
            const int  crsm = ComReShapeMenOn() ? 1 : 0;
            if (s_lastCRSM != crsm) {
                if (s_lastCRSM != -1) {   // skip the first-load baseline
                    g_capFixGen.fetch_add(1, std::memory_order_relaxed);
                    logger::info("CapFix comReShapeMen -> {} (gen {}) - re-dressing: a rebuilt man's COM front / sides {}", crsm,
                                 g_capFixGen.load(std::memory_order_relaxed), crsm ? "follow his waist (comReShapeMen 1)" : "stay the anchor (comReShapeMen 0)");
                }
                s_lastCRSM = crsm;
            }
        }

        {
            static int s_lastCRSP = -1;
            const int  crsp = ComReShapeSpineMode();
            if (s_lastCRSP != crsp) {
                if (s_lastCRSP != -1) {   // skip the first-load baseline
                    g_capFixGen.fetch_add(1, std::memory_order_relaxed);
                    logger::info("CapFix comReShapeSpine -> {} (gen {}) - re-dressing: a rebuilt NPC's COM {}", crsp, g_capFixGen.load(std::memory_order_relaxed),
                                 crsp == 2   ? "moves from her SPINE line (Spn0): front in, back and side faces held (the front-only clamp); 2 groin creases + the hood ride the front"
                                 : crsp == 1 ? "scales in the HORIZONTAL plane about her Spine0 axis (front, hip sides, WcCom); 2 groin creases + the hood ride the front"
                                             : "as before B53 (front about Spn0, hip sides about the COM origin, creases + hood untouched)");
                }
                s_lastCRSP = crsp;
            }
        }

        {
            static int s_lastSRS = -1, s_lastSRB = -1, s_lastPRB = -1;
            const int  srs = SpineReShapeSidesMode(), srb = SpineReShapeBackOn() ? 1 : 0, prb = PivReScaleBaseOn() ? 1 : 0;
            if (s_lastSRS != srs) {
                if (s_lastSRS != -1) {
                    g_capFixGen.fetch_add(1, std::memory_order_relaxed);
                    logger::info("CapFix spineReShapeSides -> {} (gen {}) - re-dressing: a rebuilt NPC's Spine0 / 1 / 2 rings {}", srs,
                                 g_capFixGen.load(std::memory_order_relaxed),
                                 srs == 2   ? "take her front ratio at the front, HER MEASURED SIDE per capsule end (her disk read's ring profile), one radius"
                                 : srs == 1 ? "take her front ratio at the front only - sides and back HELD"
                                            : "scale by one front ratio all round (as before B54)");
                }
                s_lastSRS = srs;
            }
            if (s_lastSRB != srb) {
                if (s_lastSRB != -1) {
                    g_capFixGen.fetch_add(1, std::memory_order_relaxed);
                    logger::info("CapFix spineReShapeBack -> {} (gen {}) - re-dressing: her rings' back faces {} (spineReShapeSides 1 / 2 only)", srb,
                                 g_capFixGen.load(std::memory_order_relaxed), srb ? "move to HER MEASURED BACK (her disk back line)" : "are HELD");
                }
                s_lastSRB = srb;
            }
            if (s_lastPRB != prb) {
                if (s_lastPRB != -1) {
                    PivReScaleClearAll();
                    g_capFixGen.fetch_add(1, std::memory_order_relaxed);
                    logger::info("CapFix pivReScaleBase -> {} (gen {}) - every NPC's ReScale state CLEARED (each is measured again at her next arm) + "
                                 "re-dressing: {}", prb, g_capFixGen.load(std::memory_order_relaxed),
                                 prb ? "her size = her skeleton file's base x GetScale from first sight; the measure is the CHECK"
                                     : "her size = the measured node arc / 48.045 (as before B54)");
                }
                s_lastPRB = prb;
            }
        }

        {
            static int s_lastPRG = -1;
            const int  prg = PivRagdollBaseOn() ? 1 : 0;
            if (s_lastPRG != prg) {
                if (s_lastPRG != -1) {
                    PivReScaleClearAll();
                    g_capFixGen.fetch_add(1, std::memory_order_relaxed);
                    logger::info("CapFix pivRagdollBase -> {} (gen {}) - every NPC's ReScale state CLEARED (each is measured again at her next arm) + "
                                 "re-dressing: {}", prg, g_capFixGen.load(std::memory_order_relaxed),
                                 prg ? "a skeleton whose drawn file arc differs from her ragdoll's own (the RS kids) keeps her joints at her ragdoll's "
                                       "own base x her scale (PIVRAGBASE)"
                                     : "every joint is driven onto her drawn node arc (as B54)");
                }
                s_lastPRG = prg;
            }
        }

        {
            static int   s_lastNRS = -1, s_lastNRM = -1, s_lastNRE = -1;
            static float s_lastNRG = std::numeric_limits<float>::quiet_NaN();
            const int    nrs = NeckReShapeMode(), nrm = NeckReShapeMenOn() ? 1 : 0, nre = NeckReShapeEstimateOn() ? 1 : 0;
            const float  nrg = NeckReShapeGain();
            const bool   first = s_lastNRS == -1;
            if (!first && (s_lastNRS != nrs || s_lastNRM != nrm || s_lastNRE != nre || s_lastNRG != nrg)) {
                g_capFixGen.fetch_add(1, std::memory_order_relaxed);
                logger::info("CapFix neckReShape {} / neckReShapeMen {} / neckReShapeGain {:.3f} / neckReShapeEstimate {} (gen {}) - re-dressing: a rebuilt "
                             "NPC's neck capsules (+ her World Collider neck row) {}", nrs, nrm, nrg, nre, g_capFixGen.load(std::memory_order_relaxed),
                             nrs == 3   ? "take her facegen neck's depth ratio front / back, her width ratio at the sides, and slide to her measured centre"
                             : nrs == 2 ? "take her facegen neck's depth ratio front / back and her width ratio at the sides"
                             : nrs == 1 ? "take ONE ratio (her throat <-> nape chord) on the radius and the across-the-neck ends"
                                        : "are as before B55 (no neck ReShape)");
            }
            s_lastNRS = nrs;
            s_lastNRM = nrm;
            s_lastNRE = nre;
            s_lastNRG = nrg;
        }

        {
            static float s_lastBBR = std::numeric_limits<float>::quiet_NaN();
            const float  bbr       = BreastBigR();
            if (!std::isnan(s_lastBBR) && s_lastBBR != bbr) {
                g_capFixGen.fetch_add(1, std::memory_order_relaxed);
                logger::info("CapFix breastBigR {:.2f} (gen {}) - re-dressing: a breast collider (her blocker) / World Collider breast row whose group factor k "
                             "is above 1 {}", bbr, g_capFixGen.load(std::memory_order_relaxed),
                             bbr > 0.f ? "takes radius x k^(1 - breastBigR) (k <= 1 untouched)" : "takes radius x k (as before B56)");
            }
            s_lastBBR = bbr;
        }

        {
            static float s_lastHBP = std::numeric_limits<float>::quiet_NaN();
            const float  hbp       = HbBlockerPullNow();
            if (!std::isnan(s_lastHBP) && s_lastHBP != hbp) {
                g_capFixGen.fetch_add(1, std::memory_order_relaxed);
                if (TestSeq::Running())
                    logger::info("CapFix hbBlockerPullU in force {:.2f} u (was {:.2f}; gen {}) - re-dressing: her Right / Left Upper Butt blocker {} | test-only", hbp,
                                 s_lastHBP, g_capFixGen.load(std::memory_order_relaxed),
                                 hbp != 0.f ? "moves that far toward her hip on its source (before her size) - name, role, index, radius unchanged"
                                            : "stands at his sculpt's place (hbModel 0, or the key 0)");
            }
            s_lastHBP = hbp;
        }
        // PERF fix (2026-07-13 audit 3b): mtime precheck — this poll used to open + parse
        // the whole file every second (100-400µs synchronous on the game thread) even when
        // nothing changed. Parse only when the file actually changed on disk. Behavior
        // note: a console CapFixSet now stays live until the NEXT real file edit (it arms
        // its own generation); previously the file overwrote console values within 1 s.
        //
        // 2026-07-13 review MEDIUM: commit the mtime ONLY after a successful parse of the
        // SAME path. last_write_time reads attributes (never blocked by share modes) while
        // ifstream::open needs read access — a stat-success/open-fail tick during a file
        // lock used to store the new mtime and then early-return forever, wedging the edit.
        {
            namespace fs = std::filesystem;
            static fs::file_time_type s_mtime{};
            static const char*        s_lastPath = nullptr;   // kTunePaths entry last parsed (stable literal)
            static bool               s_everParsed = false;

            // Pre-stat: the first path that stats OK (cheap; drives the skip decision).
            const char* statPath = nullptr;
            fs::file_time_type mt{};
            for (auto* p : kTunePaths) {
                std::error_code e; auto t = fs::last_write_time(p, e);
                if (!e) { statPath = p; mt = t; break; }
            }
            // Skip the parse only when we have parsed this SAME file before, unchanged.
            if (s_everParsed && statPath && statPath == s_lastPath && mt == s_mtime) return;

            const char* opened = ReloadGrabTune();
            if (opened) {
                std::error_code e2; auto mt2 = fs::last_write_time(opened, e2);
                s_mtime      = e2 ? mt : mt2;   // prefer the opened file's own mtime
                s_lastPath   = opened;
                s_everParsed = true;
            }
            // opened == nullptr: leave s_mtime/s_lastPath/s_everParsed untouched so the
            // NEXT tick retries (no wedge). No skip happened, so nothing was lost.
        }
        // Log-verbosity apply (2026-07-13 log demotion): per-slot CapFix geometry lines are
        // debug-level now; logVerbose 1 in the tuning file surfaces them live (~1 s).
        {
            const auto want = g_tune.logVerbose > 0.5f ? spdlog::level::debug : spdlog::level::info;
            auto log = spdlog::default_logger();
            if (log && log->level() != want) { log->set_level(want); log->flush_on(want); }
        }
        // measuredScaleEnable is NOSNAP (a scale-mode flip must not ride the capsule-value
        // snapshot), but flipping it DOES change every capsule's applied scale — so
        // edge-detect it here and bump the gen once so all driven NPCs re-dress live.
        {
            static float s_lastMSE = -12345.f;
            if (s_lastMSE != g_tune.measuredScaleEnable) {
                if (s_lastMSE != -12345.f) {   // skip the first-load baseline
                    g_capFixGen.fetch_add(1, std::memory_order_relaxed);
                    logger::info("CapFix measuredScaleEnable -> {:.0f} (gen {}) — re-dressing at {} scale",
                                 g_tune.measuredScaleEnable,
                                 g_capFixGen.load(std::memory_order_relaxed),
                                 g_tune.measuredScaleEnable > 0.5f ? "MEASURED" : "GetScale");
                }
                s_lastMSE = g_tune.measuredScaleEnable;
            }
        }
        // Change-detection snapshot (2026-07-08: driven off the parser's snapFields table instead of a
        // 276-element hand-written literal — the wave-2 torso bake adds 400 child floats). The set is
        // UNCHANGED for every pre-existing key; `heelFix` is still excluded (a change to it never bumps
        // the generation — the console `hf` owns it live), and so are the per-frame fingerCap* knobs.
        // memcmp (bitwise), NOT `!=`, so today's NaN behaviour is preserved exactly. First call: snap is
        // empty -> size mismatch -> gen 1, same as the old `{-12345.f}` sentinel.
        static std::vector<float> snap;
        static std::vector<float> cur;                       // reused scratch — no per-tick allocation
        const TuneIndex& idx = Index();
        cur.clear();
        cur.reserve(idx.snapFields.size());
        for (const float* p : idx.snapFields) cur.push_back(*p);
        if (snap.size() != cur.size() ||
            std::memcmp(snap.data(), cur.data(), cur.size() * sizeof(float)) != 0) {
            snap = cur;
            g_capFixGen.fetch_add(1, std::memory_order_relaxed);
            logger::info("CapFix FILE-CHANGE detected -> gen {} (enables: hand={:.0f} fore={:.0f} upper={:.0f} head={:.0f} c1={:.0f} c2={:.0f} c3={:.0f} pivW={:.0f} pivE={:.0f} pivS={:.0f})",
                         g_capFixGen.load(std::memory_order_relaxed),
                         g_tune.capHandEnable, g_tune.capForeEnable, g_tune.capUpperEnable, g_tune.capHeadEnable,
                         g_tune.capHandC1Enable, g_tune.capHandC2Enable, g_tune.capHandC3Enable,
                         g_tune.pivWristEnable, g_tune.pivElbowEnable, g_tune.pivShoulderEnable);
        }
    }

    void CapFixPollFileFrame() {
        const bool byDrive = g_pollByDrive.exchange(false, std::memory_order_relaxed);
        if (byDrive || !TuneFramePollOn()) return;
        const unsigned before = g_parseCount.load(std::memory_order_relaxed);
        CapFixPollFile();
        g_pollByDrive.store(false, std::memory_order_relaxed);
        static unsigned s_frameParses = 0;
        if (g_parseCount.load(std::memory_order_relaxed) != before)
            logger::info("GrabTune FRAME SEAT: the tuning file parsed from PPB's frame callback (no NPC pre-drive ran the poll this frame) - parse {} of the session, "
                         "{} from this seat [tuneFramePoll 1]", g_parseCount.load(std::memory_order_relaxed), ++s_frameParses);
    }

    // Slot accessor for the full-arm+head sweep: 0=hand, 1=forearm, 2=upper arm, 3=head. Returns enable.
    bool CapFixSlot(int slot, float a[3], float b[3], float& r) {
        const float* f = nullptr;
        switch (slot) {
        case 0: f = &g_tune.capHandEnable;  break;
        case 1: f = &g_tune.capForeEnable;  break;
        case 2: f = &g_tune.capUpperEnable; break;
        case 3: f = &g_tune.capHeadEnable;  break;
        case 4: f = &g_tune.capSpine0Enable; break;
        case 5: f = &g_tune.capSpine1Enable; break;
        case 6: f = &g_tune.capSpine2Enable; break;
        case 7: f = &g_tune.capNeckEnable; break;
        case 8: f = &g_tune.capThighEnable; break;
        case 9: f = &g_tune.capCalfEnable; break;
        case 10: f = &g_tune.capFootEnable; break;
        case 11: f = &g_tune.capComEnable; break;
        default: return false;
        }
        // fields are laid out contiguously per slot: Enable, AX, AY, AZ, BX, BY, BZ, R
        a[0] = f[1]; a[1] = f[2]; a[2] = f[3];
        b[0] = f[4]; b[1] = f[5]; b[2] = f[6];
        r = f[7];
        return f[0] > 0.5f;
    }
    // bhkListShape child accessor (generalized 2026-07-07 from the hand-only original).
    // slot = CapFixSlot index; child = LIST child index. Hand keeps its 07-03 bake layout
    // (C1..C3 = children 0..2). The flesh-fit slots put the MAIN capsule at child 0 — driven
    // by the SLOT knobs so the dialed main values survive the list bake — and the ADDED
    // capsules at children 1..N (cap<Slot>C1..CN). Same contiguous 8-float layout everywhere.
    //
    // Torso helper (2026-07-08 wave-2): child 0 = the MAIN capsule = the named slot block;
    // children 1..N = the CapChild array. Both sides share the 8-float layout (Tuning.h static_assert).
    static const float* ChildPtr(const CapChild* arr, int n, int child, const float* mainSlot) {
        if (child == 0)               return mainSlot;
        if (child >= 1 && child <= n) return &arr[child - 1].enable;
        return nullptr;                                     // child index out of range -> caller skips
    }

    bool CapFixChildSlot(int slot, int child, float a[3], float b[3], float& r) {
        const float* f = nullptr;
        switch (slot) {
        case 0:   // hand: 3 palm rods (C1=center, C2=thumb, C3=pinky = children 0..2)
            switch (child) {
            case 0: f = &g_tune.capHandC1Enable; break;
            case 1: f = &g_tune.capHandC2Enable; break;
            case 2: f = &g_tune.capHandC3Enable; break;
            case 3: f = &g_tune.capHandC4Enable; break;   // 2026-07-12 palm fill
            case 4: f = &g_tune.capHandC5Enable; break;
            case 5: f = &g_tune.capHandC6Enable; break;   // 2026-08-22 male-sculpt spare (OFFSET: child 5 -> C6)
            case 6: f = &g_tune.capHandC7Enable; break;   // 2026-08-22 male-sculpt spare (OFFSET: child 6 -> C7)
            }
            break;
        case 1:   // forearm: main + wrist-ward taper
            switch (child) {
            case 0: f = &g_tune.capForeEnable;   break;
            case 1: f = &g_tune.capForeC1Enable; break;
            case 2: f = &g_tune.capForeC2Enable; break;   // 2026-08-22 male-sculpt spare
            case 3: f = &g_tune.capForeC3Enable; break;   // 2026-08-22 male-sculpt spare
            }
            break;
        case 2:   // upper arm: main + elbow-ward taper + 2 shoulder-lock children (2026-07-09)
            switch (child) {
            case 0: f = &g_tune.capUpperEnable;   break;
            case 1: f = &g_tune.capUpperC1Enable; break;
            case 2: f = &g_tune.capUpperC2Enable; break;
            case 3: f = &g_tune.capUpperC3Enable; break;
            case 4: f = &g_tune.capUpperC4Enable; break;   // 2026-08-22 male-sculpt spare
            case 5: f = &g_tune.capUpperC5Enable; break;   // 2026-08-22 ARM LANDMARK CHORD probe (STRIP BEFORE SHIP)
            }
            break;
        case 8:   // thigh: main + 5 superposed rings
            switch (child) {
            case 0: f = &g_tune.capThighEnable;   break;
            case 1: f = &g_tune.capThighC1Enable; break;
            case 2: f = &g_tune.capThighC2Enable; break;
            case 3: f = &g_tune.capThighC3Enable; break;
            case 4: f = &g_tune.capThighC4Enable; break;
            case 5: f = &g_tune.capThighC5Enable; break;
            case 6: f = &g_tune.capThighC6Enable; break;   // 2026-07-09 knee hook
            case 7: f = &g_tune.capThighC7Enable; break;   // 2026-08-22 male-sculpt spare
            case 8: f = &g_tune.capThighC8Enable; break;   // 2026-08-22 male-sculpt spare
            case 9: f = &g_tune.capThighC9Enable; break;   // 2026-08-22 LEG LANDMARK CHORD probe (STRIP BEFORE SHIP)
            }
            break;
        case 9:   // calf: main + 3 superposed rings
            switch (child) {
            case 0: f = &g_tune.capCalfEnable;   break;
            case 1: f = &g_tune.capCalfC1Enable; break;
            case 2: f = &g_tune.capCalfC2Enable; break;
            case 3: f = &g_tune.capCalfC3Enable; break;
            case 4: f = &g_tune.capCalfC4Enable; break;   // 2026-07-09 knee hook
            case 5: f = &g_tune.capCalfC5Enable; break;   // 2026-08-22 male-sculpt spare
            case 6: f = &g_tune.capCalfC6Enable; break;   // 2026-08-22 male-sculpt spare
            }
            break;
        case 10:  // foot: main + 3 parallel sole rods (2026-07-09: +1 ankle lock)
            switch (child) {
            case 0: f = &g_tune.capFootEnable;   break;
            case 1: f = &g_tune.capFootC1Enable; break;
            case 2: f = &g_tune.capFootC2Enable; break;
            case 3: f = &g_tune.capFootC3Enable; break;
            case 4: f = &g_tune.capFootC4Enable; break;   // 2026-08-22 male-sculpt spare
            case 5: f = &g_tune.capFootC5Enable; break;   // 2026-08-22 male-sculpt spare
            }
            break;
        // ── TORSO (wave-2b bake): main + 10/7/6/12/20 buried seed children ──
        // (head=10, spine0=7 & spine1=6 in the NIF but the arrays keep MAX capacity 10; spine2=12; com=20)
        case 3:  f = ChildPtr(g_tune.headC,   34, child, &g_tune.capHeadEnable);   break;   // 2026-07-19: 16 -> 22 (horn/antler); 2026-08-22: 24 -> 34
        case 4:  f = ChildPtr(g_tune.spine0C, 12, child, &g_tune.capSpine0Enable); break;   // 2026-08-22: 10 -> 12
        case 5:  f = ChildPtr(g_tune.spine1C, 13, child, &g_tune.capSpine1Enable); break;   // 2026-07-29: 10 -> 12; 2026-08-22: -> 13
        case 6:  f = ChildPtr(g_tune.spine2C, 27, child, &g_tune.capSpine2Enable); break;

        case 7:  f = ChildPtr(g_tune.neckC,     4, child, &g_tune.capNeckEnable);  break;
        case 11: f = ChildPtr(g_tune.comC,    43, child, &g_tune.capComEnable);    break;
        default: break;
        }
        if (!f) return false;
        a[0] = f[1]; a[1] = f[2]; a[2] = f[3];
        b[0] = f[4]; b[1] = f[5]; b[2] = f[6];
        r = f[7];
        return f[0] > 0.5f;
    }

    // Knob-addressable list-child count per slot (0 = the slot has no list-shape support).
    int CapFixChildKnobs(int slot) {
        switch (slot) {
        // 2026-08-22 male-sculpt headroom. Each bound here is the APPLY-LOOP bound and must move in
        // lock-step with CapFixChildSlot VALUE-FETCHER bound (ChildPtr for torso, switch cases for limbs).
        case 0:  return 7;   // hand: 5 palm rods + 2 spares (2026-08-22; OFFSET: child N -> capHandC(N+1))
        case 1:  return 4;   // forearm: main + taper + 2 spares (2026-08-22)
        case 2:  return 6;   // upper arm: main + taper + 2 shoulder-lock + 1 spare + ARM CHORD probe (2026-08-22)
        case 3:  return 35;  // head: main + 34          (2026-07-19 horn/antler seeds; 2026-08-22 +C25..C34 spares)
        case 4:  return 13;  // spine0: main + 12        (2026-08-22: +C11 spare, C12 = WAISTLINE probe — STRIP BEFORE SHIP)
        case 5:  return 14;  // spine1: main + 13        (2026-07-29 BACK L/R; 2026-08-22 C13 = BELLY probe — STRIP BEFORE SHIP)
        case 6:  return 28;
        case 7:  return 5;

        case 8:  return 10;  // thigh: main + 9          (2026-08-22: +C7/C8 spares, C9 = LEG CHORD probe)
        case 9:  return 7;   // calf:  main + 6          (2026-08-22: +C5/C6 spares)
        case 10: return 6;   // foot: main + 5           (2026-08-22: +C4/C5 spares)
        case 11: return 44;
        default: return 0;
        }
    }

    bool CapMirrorLEnabled()  { return g_tune.capMirrorL  > 0.5f; }

    float CapMirrorComputedTol() {
        const float t = g_tune.capMirrorComputedTol;
        return (t >= 0.f && t < 100.f) ? t : 0.05f;
    }
    bool PivGrabGateEnabled() { return g_tune.pivGrabGate > 0.5f; }

    // Pivot knob accessor: 0=wrist 1=elbow 2=shoulder 3=spine0 4=spine1 5=spine2 6=neck 7=head
    // 8=hipR 9=kneeR 10=ankleR. 4 contiguous floats (Enable,X,Y,Z). Returns enable.
    bool PivFixSlot(int joint, float p[3]) {
        const float* f = nullptr;
        switch (joint) {
        case 0:  f = &g_tune.pivWristEnable;    break;
        case 1:  f = &g_tune.pivElbowEnable;    break;
        case 2:  f = &g_tune.pivShoulderEnable; break;
        case 3:  f = &g_tune.pivSpine0Enable;   break;
        case 4:  f = &g_tune.pivSpine1Enable;   break;
        case 5:  f = &g_tune.pivSpine2Enable;   break;
        case 6:  f = &g_tune.pivNeckEnable;     break;
        case 7:  f = &g_tune.pivHeadEnable;     break;
        case 8:  f = &g_tune.pivHipEnable;      break;
        case 9:  f = &g_tune.pivKneeEnable;     break;
        case 10: f = &g_tune.pivAnkleEnable;    break;
        default: return false;
        }
        p[0] = f[1]; p[1] = f[2]; p[2] = f[3];
        return f[0] > 0.5f;
    }

    // NEW (PPB): per-joint world-Z lift knob (game units; same 0..10 joint order as PivFixSlot).
    float PivFixUpU(int joint) {
        switch (joint) {
        case 0:  return g_tune.pivWristUpU;
        case 1:  return g_tune.pivElbowUpU;
        case 2:  return g_tune.pivShoulderUpU;
        case 3:  return g_tune.pivSpine0UpU;
        case 4:  return g_tune.pivSpine1UpU;
        case 5:  return g_tune.pivSpine2UpU;
        case 6:  return g_tune.pivNeckUpU;
        case 7:  return g_tune.pivHeadUpU;
        case 8:  return g_tune.pivHipUpU;
        case 9:  return g_tune.pivKneeUpU;
        case 10: return g_tune.pivAnkleUpU;
        default: return 0.f;
        }
    }

    // jtrackNow (2026-07-10): raw value — PivJointTrackTick (PivFix.cpp) edge-detects the 0 -> non-0
    // transition and arms a ~2 s all-driven-actors dump window. PK_NOSNAP (a trigger flip must never
    // re-dress the capsule slots).
    float JTrackNow() { return g_tune.jtrackNow; }

    // ── XP32 POSE-CONFORM (2026-07-10, PPBHook.cpp) — read live per frame; all PK_NOSNAP. ──
    bool  PoseConformEnabled() { return g_tune.poseConform > 0.5f; }
    float PoseConformDump()    { return g_tune.poseConformDump; }
    bool  PoseConformRoot()     { return g_tune.poseConformRoot > 0.5f; }
    int   PoseConformEveryN()  { const int n = (int)(g_tune.poseConformEveryN + 0.5f); return n < 1 ? 1 : (n > 16 ? 16 : n); }

    bool  PoseConformRagdollOffset() { return g_tune.poseConformRagdollOffset > 0.5f; }

    bool  PoseConformKids() { return g_tune.poseConformKids > 0.5f; }

    int   PivClavFollowMode()       { const float m = g_tune.pivClavFollowMode; return (m > 0.5f && m < 1.5f) ? 1 : ((m >= 1.5f && m < 2.5f) ? 2 : 0); }
    bool  PivClavFollowGrabHoldOn() { return g_tune.pivClavFollowGrabHold > 0.5f; }

    bool  ComReShapeOn()            { return !(g_tune.comReShape <= 0.5f); }
    bool  ComReShapeSidesThigh()    { return ComReShapeSidesMode() == 1; }
    int   ComReShapeSidesMode()     { const float v = g_tune.comReShapeSides; return !(v <= 1.5f) ? 2 : (v > 0.5f ? 1 : 0); }
    bool  WcWornDataOn()            { return !(g_tune.wcWornData <= 0.5f); }

    bool  PcwOthersNeckOn()         { return !(g_tune.pcwOthersNeck <= 0.5f); }
    bool  PcwOthersTailOn()         { return !(g_tune.pcwOthersTail <= 0.5f); }
    bool  WcPoseMapperOn()          { return !(g_tune.wcPoseMapper <= 0.5f); }

    int   LmKeepFullReadLevel()     { const float v = g_tune.lmKeepFullRead; return v > 1.5f ? 2 : (!(v <= 0.5f) ? 1 : 0); }
    bool  ComReShapeMenOn()         { return !(g_tune.comReShapeMen <= 0.5f); }

    namespace {
        std::atomic<int> g_trkHeld{ -1 };
        std::atomic<int> g_trkKnobAt{ -1 };
    }
    bool  WcGhostVizOn()
    {
        const bool knob = g_tune.wcGhostViz > 0.5f;
        int        held = g_trkHeld.load();
        if (held < 0) return knob;
        if ((knob ? 1 : 0) != g_trkKnobAt.load()) {
            if (g_trkHeld.compare_exchange_strong(held, -1))
                logger::info("TRK: the hold (World Collider ghosts {}) ENDED - wcGhostViz itself changed to {} since trk was typed (the tuning file or a "
                             "test step): the knob rules again", held ? "ON" : "OFF", knob ? 1 : 0);
            return knob;
        }
        return held != 0;
    }
    void  WcGhostVizTrk(char* a_msg, std::size_t a_n)
    {
        const bool knob = g_tune.wcGhostViz > 0.5f;
        const bool next = !WcGhostVizOn();
        if (next == knob) {
            g_trkHeld.store(-1);
            logger::info("TRK: the World Collider ghosts {} (console trk) = wcGhostViz {} again - no hold", next ? "ON" : "OFF", knob ? 1 : 0);
        } else {
            g_trkKnobAt.store(knob ? 1 : 0);
            g_trkHeld.store(next ? 1 : 0);
            logger::info("TRK: the World Collider ghosts {} (console trk) - HELD in memory over wcGhostViz {} (the tuning file is not written); the hold "
                         "ends when wcGhostViz itself changes (a tuning-file edit or a test step), at trk again, or when the game closes",
                         next ? "ON" : "OFF", knob ? 1 : 0);
        }
        if (a_msg && a_n)
            std::snprintf(a_msg, a_n, "%s", next ? "PPB: World Collider ghosts ON (trk) - the Collision Visualizer (trd) draws them yellow. trk again = off."
                                                 : "PPB: World Collider ghosts OFF (trk). trk again = on.");
    }

    int   WcLimbsLevel()            { const float v = g_tune.wcLimbs; return !(v <= 1.5f) ? 2 : (v > 0.5f ? 1 : 0); }
    bool  WcWornLimbsOn()           { return !(g_tune.wcWornLimbs <= 0.5f); }

    bool  WcWornRebuiltAsyncOn()    { return !(g_tune.wcWornRebuiltAsync <= 0.5f); }

    bool  WcBreastPcwOn()           { return !(g_tune.wcBreastPcw <= 0.5f); }

    int   PcwKidsLevel()            { const float v = g_tune.pcwKids; return v > 2.5f ? 3 : (!(v <= 1.5f) ? 2 : (v > 0.5f ? 1 : 0)); }

    int   WcBreastRows()            { const float v = g_tune.wcBreastRows; return !(v <= 1.5f) ? 2 : (v > 0.5f ? 1 : 0); }
    int   ComReShapeSpineMode()     { const float v = g_tune.comReShapeSpine; return !(v <= 1.5f) ? 2 : (v > 0.5f ? 1 : 0); }
    bool  WcWornHipRowsOn()         { return !(g_tune.wcWornHipRows <= 0.5f); }

    int   WcWornStepRule()          { return !(g_tune.wcWornStepRule <= 0.5f) ? 1 : 0; }
    int   WcWornCapOwn()            { return !(g_tune.wcWornCapOwn <= 0.5f) ? 1 : 0; }
    float WcWornGrowShare()         { const float v = g_tune.wcWornGrowShare; return !(v == v) ? 0.5f : (v > 1.f ? 1.f : (v < 0.f ? 0.f : v)); }
    int   SbStaleSkinDisk()         { return !(g_tune.sbStaleSkinDisk <= 0.5f) ? 1 : 0; }

    int   SbCentreFollow()          { return !(g_tune.sbCentreFollow <= 0.5f) ? 1 : 0; }

    float SbCentreReachS()          { const float v = g_tune.sbCentreReachS; return !(v == v) ? 0.f : (v > 0.95f ? 0.95f : (v < 0.05f ? 0.f : v)); }
    float SbCentreProjS()           { const float v = g_tune.sbCentreProjS;    return !(v == v) ? 0.70f : (v > 0.f ? v : 0.f); }
    float SbCentreProjGain()        { const float v = g_tune.sbCentreProjGain; return !(v == v) ? 0.80f : (v > 0.f ? v : 0.f); }
    float SbCentreSkinU()           { const float v = g_tune.sbCentreSkinU;  return !(v == v) ? 0.f : (v > 3.f ? 3.f : (v < -2.f ? -2.f : v)); }

    bool  WcButtFitOn()             { return !(g_tune.wcButtFit <= 0.5f); }
    float WcButtFitOutU()           { const float v = g_tune.wcButtFitOutU; return !(v == v) ? 0.3f : (v > 0.f ? v : 0.f); }

    bool  WcButtDressOn()           { return !(g_tune.wcButtDress <= 0.5f); }
    float WcButtDressOutU()         { const float v = g_tune.wcButtDressOutU; return !(v == v) ? 0.3f : (v > 0.f ? v : 0.f); }

    int   LmDiskReadMode()          { const float v = g_tune.lmDiskRead; return !(v <= 1.5f) ? 2 : (v > 0.5f ? 1 : 0); }
    bool  LmDiskReadAllKeys()       { return g_tune.lmDiskReadKeys > 0.5f; }
    bool  LmDiskReadMenOn()         { return !(g_tune.lmDiskReadMen <= 0.5f); }
    int   SpineReShapeSidesMode()   { const float v = g_tune.spineReShapeSides; return !(v <= 1.5f) ? 2 : (v > 0.5f ? 1 : 0); }
    bool  SpineReShapeBackOn()      { return !(g_tune.spineReShapeBack <= 0.5f); }
    bool  PivReScaleBaseOn()        { return !(g_tune.pivReScaleBase <= 0.5f); }

    int   WcWornForward()           { return g_tune.wcWornForward > 0.5f ? 1 : 0; }
    bool  SdmRagdollClearOn()       { return !(g_tune.sdmRagdollClear <= 0.5f); }
    bool  CorpsePinGuardOn()        { return !(g_tune.corpsePinGuard <= 0.5f); }

    bool  PivRagdollBaseOn()        { return !(g_tune.pivRagdollBase <= 0.5f); }

    float WcWornMixShare()          { const float v = g_tune.wcWornMixShare; return !(v > 0.f) ? 0.f : (v > 1.f ? 1.f : v); }
    bool  WcWornShapeXfOn()         { return g_tune.wcWornShapeXf > 0.5f; }
    float WcWornChainTopDropU()     { const float v = g_tune.wcWornChainTopDropU; return (v > 0.f && std::isfinite(v)) ? v : 0.f; }
    bool  WcWornDropReAskOn()       { return !(g_tune.wcWornDropReAsk <= 0.5f); }
    float SbHoldSize()              { const float v = g_tune.sbHoldSize; return !(v > 0.f) ? 0.f : (v > 1.f ? 1.f : v); }
    float SbHoldRefU()              { const float v = g_tune.sbHoldRefU; return (std::isfinite(v) && v > 0.5f) ? v : 8.7f; }
    float SbCoreHoldS()             { const float v = g_tune.sbCoreHoldS; return (v > 0.f && std::isfinite(v)) ? v : 0.f; }
    int   NeckReShapeMode()         { const float v = g_tune.neckReShape; return !(v <= 2.5f) ? 3 : (v > 1.5f ? 2 : (v > 0.5f ? 1 : 0)); }
    bool  NeckReShapeMenOn()        { return g_tune.neckReShapeMen > 0.5f; }
    float NeckReShapeGain()         { const float v = g_tune.neckReShapeGain; return std::isfinite(v) ? v : 1.f; }
    bool  NeckReShapeEstimateOn()   { return !(g_tune.neckReShapeEstimate <= 0.5f); }

    float SbCoreSlipS()             { const float v = g_tune.sbCoreSlipS;    return (v > 0.f && std::isfinite(v)) ? (std::min)(v, 1.f) : 0.f; }
    float SbCoreSlipEndS()          { const float v = g_tune.sbCoreSlipEndS; return (v > 0.f && std::isfinite(v)) ? (std::min)(v, 2.f) : 0.f; }
    float SbRoll()                  { const float v = g_tune.sbRoll;         return (v > 0.f && std::isfinite(v)) ? (std::min)(v, 1.f) : 0.f; }
    float SbRollPivotS()            { const float v = g_tune.sbRollPivotS;   return (v > 0.f && std::isfinite(v)) ? std::clamp(v, 0.1f, 2.f) : 0.f; }
    float SbRollCapS()              { const float v = g_tune.sbRollCapS;     return (v > 0.f && std::isfinite(v)) ? (std::min)(v, 1.f) : 0.f; }
    float SbRollBandS()             { const float v = g_tune.sbRollBandS;    return (v > 0.f && std::isfinite(v)) ? std::clamp(v, 0.02f, 1.f) : 0.f; }

    float SbSoftUnder()             { const float v = g_tune.sbSoftUnder;    return (v > 0.f && std::isfinite(v)) ? (std::min)(v, 1.f) : 0.f; }
    float SbSoftGapS()              { const float v = g_tune.sbSoftGapS;     return std::isfinite(v) ? std::clamp(v, 0.f, 0.3f) : 0.10f; }
    float SbSoftLinkMult()          { const float v = g_tune.sbSoftLinkMult; return std::isfinite(v) ? std::clamp(v, 0.f, 1.f) : 0.5f; }
    float SbSoftTip()               { const float v = g_tune.sbSoftTip;      return std::isfinite(v) ? std::clamp(v, 0.f, 1.f) : 1.f; }
    float SbFitTouchU()             { const float v = g_tune.sbFitTouchU;    return (v > 0.f && std::isfinite(v)) ? v : 0.3f; }
    float SbHoldJiggle()            { const float v = g_tune.sbHoldJiggle;   return std::isfinite(v) ? std::clamp(v, 0.f, 2.f) : 0.5f; }
    float BreastBigR()              { const float v = g_tune.breastBigR;     return (v > 0.f && std::isfinite(v)) ? (std::min)(v, 1.f) : 0.f; }
    bool  WcBreastRowsBareSkinOn()  { return g_tune.wcBreastRowsBareSkin > 0.5f; }
    bool  WcWornShapeXfTrunkOn()    { return g_tune.wcWornShapeXfTrunk > 0.5f; }

    float SbSoftCarry()             { const float v = g_tune.sbSoftCarry;    return (v > 0.f && std::isfinite(v)) ? (std::min)(v, 1.f) : 0.f; }
    float SbNipFlipGuard()          { const float v = g_tune.sbNipFlipGuard; return (v > 0.f && std::isfinite(v)) ? (std::min)(v, 1.f) : 0.f; }
    float SbSlipSize()              { const float v = g_tune.sbSlipSize;     return (v > 0.f && std::isfinite(v)) ? (std::min)(v, 2.f) : 0.f; }

    float SbRollCapSlipS()          { const float v = g_tune.sbRollCapSlipS; return (v > 0.f && std::isfinite(v)) ? (std::min)(v, 1.f) : 0.f; }
    bool  WcWornShapeXfVoteOn()     { return g_tune.wcWornShapeXfVote > 0.5f; }

    namespace { inline float B62Clamp(float a_v, float a_lo, float a_hi, float a_nan) { return a_v == a_v ? (a_v < a_lo ? a_lo : (a_v > a_hi ? a_hi : a_v)) : a_nan; } }
    int   SbMassModel()             { return g_tune.sbMassModel > 0.5f ? 1 : 0; }
    float SbMassShare()             { return B62Clamp(g_tune.sbMassShare, 0.1f, 0.95f, 0.9f); }
    float SbMassInertiaMult()       { return B62Clamp(g_tune.sbMassInertiaMult, 1.f, 1000.f, 1.f); }
    bool  SbShellBallOn()           { return g_tune.sbShellBall > 0.5f; }
    float SbTieStrength()           { return B62Clamp(g_tune.sbTieStrength, 0.f, 1.f, 0.f); }
    float SbTieNipple()             { return B62Clamp(g_tune.sbTieNipple, 0.f, 1.f, 0.f); }
    float SbLeashS(int a_row) {
        const float v = a_row == 0 ? g_tune.sbLeashOutS : a_row == 1 ? g_tune.sbLeashInS : a_row == 2 ? g_tune.sbLeashTanS : g_tune.sbLeashNipS;
        return B62Clamp(v, 0.f, 3.f, 0.f);
    }
    float SbBoxS(int a_row) {
        const float v = a_row == 0 ? g_tune.sbBoxSideS : a_row == 1 ? g_tune.sbBoxUpS : a_row == 2 ? g_tune.sbBoxDownS : a_row == 3 ? g_tune.sbBoxOutS : g_tune.sbBoxInS;
        return B62Clamp(v, 0.f, 3.f, 0.f);
    }
    float SbBoxLight()              { return B62Clamp(g_tune.sbBoxLight, 0.05f, 1.f, 0.4f); }
    float SbBoxClothing()           { return B62Clamp(g_tune.sbBoxClothing, 0.05f, 1.f, 0.7f); }
    float SbJiggleInMult()          { const float v = g_tune.sbJiggleInMult; return v > 0.f ? B62Clamp(v, 0.25f, 4.f, 1.f) : 1.f; }
    float SbMassTurnHz()            { return B62Clamp(g_tune.sbMassTurnHz, 0.f, 60.f, 0.f); }
    float SbMassTurnDamping()       { return B62Clamp(g_tune.sbMassTurnDamping, 0.f, 5.f, 0.4f); }
    float SbMassTouchZeta()         { return B62Clamp(g_tune.sbMassTouchZeta, 0.f, 10.f, 0.f); }
    int   SbRealWeight()            { return g_tune.sbRealWeight > 0.5f ? 1 : 0; }
    float SbCapPinch()              { return B62Clamp(g_tune.sbCapPinch, 0.f, 4.f, 0.f); }
    float SbCapFingerN()            { return B62Clamp(g_tune.sbCapFingerN, 0.f, 100.f, 0.f); }
    float SbShellFriction()         { return B62Clamp(g_tune.sbShellFriction, 0.f, 1.f, 0.f); }
    bool  SbWcOnMassOn()            { return g_tune.sbWcOnMass > 0.5f; }
    bool  SbMassLogOn()             { return g_tune.sbMassLog > 0.5f; }
    float SbMassKick()              { return B62Clamp(g_tune.sbMassKick, 0.f, 5.f, 0.f); }
    int   SbMassForceFail()         { const float v = g_tune.sbMassForceFail; return v == v ? static_cast<int>(B62Clamp(v, 0.f, 3.f, 0.f) + 0.5f) : 0; }

    float SbTieRing(int a_ring) {
        const float v = a_ring == 0 ? g_tune.sbTieBase : a_ring == 1 ? g_tune.sbTieMid : g_tune.sbTieTip;
        return v > 0.f ? B62Clamp(v, 0.f, 1.f, 0.f) : SbTieStrength();
    }
    int   SbRootBuild()             { const float v = g_tune.sbRootBuild; return v == v ? static_cast<int>(B62Clamp(v, 0.f, 2.f, 0.f) + 0.5f) : 0; }
    float SbRootTie(int a_ring)     { return B62Clamp(a_ring == 0 ? g_tune.sbRootTie : g_tune.sbRootMid, 0.f, 1.f, 0.f); }
    bool  SbRootTouchOffOn()        { return g_tune.sbRootTouchOff > 0.5f; }
    float SbMassHzMult()            { const float v = g_tune.sbMassHzMult; return v > 0.f ? B62Clamp(v, 0.25f, 4.f, 1.f) : 1.f; }

    bool  SbClassicOn()             { return g_tune.sbClassic > 0.5f; }
    float SbClassicTie()            { return B62Clamp(g_tune.sbClassicTie, 0.f, 1.f, 0.f); }
    float SbClassicTieFree()        { return B62Clamp(g_tune.sbClassicTieFree, 0.f, 1.f, 0.f); }
    float SbClassicCoreZeta()       { return B62Clamp(g_tune.sbClassicCoreZeta, 0.f, 10.f, 0.f); }
    bool  SbClassicBoxOn()          { return g_tune.sbClassicBox > 0.5f; }
    bool  SbClassicCapsOn()         { return g_tune.sbClassicCaps > 0.5f; }
    float SbTieTouchSet()           { return B62Clamp(g_tune.sbTieTouchSet, 0.f, 1.f, 0.f); }
    float SbMassBallRScale()        { const float v = g_tune.sbMassBallRScale; return v > 0.f ? B62Clamp(v, 0.5f, 1.f, 1.f) : 1.f; }
    float SbMassBallScale()         { const float v = g_tune.sbMassBallScale; return v > 0.f ? B62Clamp(v, 0.5f, 1.f, 1.f) : 1.f; }

    bool CapAutoFitEnabled() { return g_tune.capAutoFit > 0.5f; }
    bool MeasuredScaleEnabled() { return g_tune.measuredScaleEnable > 0.5f; }
    float MeasuredScaleRefId()  { return g_tune.measuredScaleRefId; }
    bool RefCapNow()            { return g_tune.refCapNow > 0.5f; }   // deterministic one-shot reference read

    // ── BODY SCALE (2026-07-14) — read live at capsule apply. The clamp accessors RE-BOUND the file
    // value to a sane band so a mistyped line can never invert the clamp or explode a capsule. ──
    bool  BodyScaleEnabled()    { return g_tune.bodyScale > 0.5f; }
    float BodyScaleRegionFactor(int region) {
        switch (region) {
        case 0:  return g_tune.bodyScaleChest;     // BodyScale::kChest
        case 1:  return g_tune.bodyScaleBreasts;   // kBreasts
        case 2:  return g_tune.bodyScaleBelly;     // kBelly
        case 3:  return g_tune.bodyScaleWaist;     // kWaist
        case 4:  return g_tune.bodyScaleButt;      // kButt
        case 5:  return g_tune.bodyScaleThighs;    // kThighs
        case 6:  return g_tune.bodyScaleArms;      // kUpperArms
        case 7:  return g_tune.bodyScaleHead;      // kHead
        default: return 1.f;
        }
    }
    float BodyScaleClampLo() { const float v = g_tune.bodyScaleClampLo; return v < 0.3f ? 0.3f : (v > 1.f ? 1.f : v); }
    float BodyScaleClampHi() { const float v = g_tune.bodyScaleClampHi; return v < 1.f ? 1.f : (v > 3.f ? 3.f : v); }
    float BodyScaleDump()    { return g_tune.bodyScaleDump; }

    // FINGER ENDPOINT TRACKING (2026-07-08) — read live by the per-frame writer (GrabDiag::FingerCapTrack).
    // Deliberately NOT in the generation snapshot: a radius tweak must not re-dress all 12 capsule slots.
    bool  FingerCapTrackEnabled() { return g_tune.fingerCapTrack > 0.5f; }
    float FingerCapR()            { return g_tune.fingerCapR; }

    // lodSpike (2026-07-08 perf diagnostic): the safety gate for the `capdis` disableChild spike. Default
    // 0 -> the console command is inert. Read live by Diag::ApplyPendingSpike each pre-drive fire.
    bool  LodSpikeEnabled()       { return g_tune.lodSpike > 0.5f; }

    // ── PERF SYSTEM (2026-07-09): -1 knobs resolve from the preset ──
    int PerfPreset() {
        const int p = (int)(g_tune.perfPreset + 0.5f);
        return (p == 50 || p == 80 || p == 90) ? p : 0;
    }
    static bool ResolveTri(float knob, bool presetDefault) {   // -1 = follow preset, else 0/1
        if (knob < -0.5f) return presetDefault;
        return knob > 0.5f;
    }
    bool PerfFilterSelfThigh()   { return ResolveTri(g_tune.filterSelfThigh,  PerfPreset() > 0); }
    bool PerfFilterCrossPelvis() { return ResolveTri(g_tune.filterCrossPelvis, false); }   // validate first
    int PerfContactKeepN() {   // 0 = decimation off, else keep 1 NEW contact point in N
        const float k = g_tune.perfContactKeep;
        int n;
        if (k < -0.5f) {                    // -1: follow preset (50 -> 2, 80 -> 5, 90 -> 10)
            const int p = PerfPreset();
            n = p == 50 ? 2 : p == 80 ? 5 : p == 90 ? 10 : 0;
        } else {
            n = (int)(k + 0.5f);
        }
        return n > 1 ? (n > 100 ? 100 : n) : 0;
    }
    bool PerfLodEnabled()        { return ResolveTri(g_tune.lodEnable,         PerfPreset() > 0); }
    float PerfLodNearDist()      { return g_tune.lodNearDist; }
    float PerfLodFarDist()       { return g_tune.lodFarDist; }
    float PerfLodHystPct()       { return g_tune.lodHystPct; }
    float PerfLodSettleFrames()  { return g_tune.lodSettleFrames; }
    float PerfLodStageBits()     { return g_tune.lodStageBits; }
    // rayTel (2026-08-22, RayTel.cpp): 0 off (shipping default) / 1 counters / 2 + __rdtsc timing.
    // Read every frame on the main thread — the arm/disarm is edge-detected there, never in a callback.
    int   RayTelMode()           { const int m = (int)(g_tune.rayTel + 0.5f); return m < 0 ? 0 : (m > 2 ? 2 : m); }

    // ── NPC FINGER TEST v2 (2026-07-09, NpcFingerTest.cpp) — read live per frame; the clamps
    // keep a mistyped tuning line from creating a degenerate/super-critical dynamic body. ──
    bool  NpcFingerEnabled()    { return g_tune.npcFingerEnable > 0.5f; }
    bool  NpcTailTest()         { return g_tune.npcTailTest > 0.5f; }
    int   NpcTailMode()         { const int m = (int)(g_tune.npcTailTest + 0.5f); return m < 0 ? 0 : (m > 3 ? 3 : m); }
    float NpcTailR()            { return g_tune.npcTailR < 0.3f ? 0.3f : (g_tune.npcTailR > 3.f ? 3.f : g_tune.npcTailR); }
    float NpcTailOffScale()     { return g_tune.npcTailOffScale < 0.f ? 0.f : (g_tune.npcTailOffScale > 2.f ? 2.f : g_tune.npcTailOffScale); }
    bool  NpcFingerOwnBody()    { return g_tune.npcFingerOwnBody > 0.5f; }
    float NpcFingerFollow()     { return g_tune.npcFingerFollow < 0.f ? 0.f : (g_tune.npcFingerFollow > 1.f ? 1.f : g_tune.npcFingerFollow); }
    float NodeCensusNow()       { return g_tune.nodeCensusNow; }
    bool  FsmpPushEnabled()     { return g_tune.fsmpPush > 0.5f; }
    float FsmpPushForce()       { return g_tune.fsmpPushForce < 0.f ? 0.f : g_tune.fsmpPushForce; }       // LEGACY (unused by the per-target path)
    float FsmpPushMaxForce()    { return g_tune.fsmpPushMaxForce < 1.f ? 1.f : g_tune.fsmpPushMaxForce; } // LEGACY (unused by the per-target path)
    float FsmpPushMinDispU()    { return g_tune.fsmpPushMinDispU < 0.f ? 0.f : g_tune.fsmpPushMinDispU; }
    float FsmpPushMult()        { return g_tune.fsmpPushMult < 0.f ? 0.f : (g_tune.fsmpPushMult > 10.f ? 10.f : g_tune.fsmpPushMult); }
    bool  NpcFollowerEnabled()  { return g_tune.npcFollower > 0.5f; }
    bool  NpcGenCapEnabled()    { return g_tune.npcGenCap > 0.5f; }
    bool  NpcGenCapFemaleEnabled() { return g_tune.npcGenCapFemale > 0.5f; }   // ★ futa, ships 1 (2.2.0)
    float NpcGenMassKg()        { return g_tune.npcGenMassKg < 0.01f ? 0.01f : g_tune.npcGenMassKg; }
    float NpcGenR()             { return g_tune.npcGenR < 0.1f ? 0.1f : g_tune.npcGenR; }
    float NpcGenAlpha()         { float a = g_tune.npcGenAlpha; return a < 0.05f ? 0.05f : (a > 1.f ? 1.f : a); }
    bool  GenBendEnabled()        { return g_tune.genBend > 0.5f; }
    bool  GenBendPlayerEnabled()  { return g_tune.genBendPlayer > 0.5f; }
    int   GenBendMax()            { int m = (int)g_tune.genBendMax; return m < 0 ? 0 : (m > 9 ? 9 : m); }
    float GenBendUpMs()           { return g_tune.genBendUpMs < 100.f ? 100.f : g_tune.genBendUpMs; }
    float GenBendHoldSec()        { return g_tune.genBendHoldSec < 0.f ? 0.f : g_tune.genBendHoldSec; }
    float GenBendDecaySec()       { return g_tune.genBendDecaySec < 0.5f ? 0.5f : g_tune.genBendDecaySec; }
    float GenBendArousal()        { return g_tune.genBendArousal; }
    float GenBendTouchU()         { return g_tune.genBendTouchU < 1.f ? 1.f : g_tune.genBendTouchU; }
    // Garment-rig budget (2026-07-30). 0 disables each limit; negatives are clamped away so a
    // typo can never mean "range zero = no rigs at all".
    float HiggsPokeFix()        { return g_tune.higgsPokeFix; }
    bool  ApiTouchEnabled()     { return g_tune.apiTouch > 0.5f; }
    float ApiHz()               { return g_tune.apiHz < 1.f ? 1.f : (g_tune.apiHz > 90.f ? 90.f : g_tune.apiHz); }
    float ApiTouchU()           { return g_tune.apiTouchU < 0.05f ? 0.05f : g_tune.apiTouchU; }
    float ApiExitPadU()         { return g_tune.apiExitPadU < 0.f ? 0.f : g_tune.apiExitPadU; }
    int   ApiMaxActors()        { const int n = (int)(g_tune.apiMaxActors + 0.5f); return n < 1 ? 1 : (n > 8 ? 8 : n); }
    float ApiRangeU()           { return g_tune.apiRangeU < 0.f ? 0.f : g_tune.apiRangeU; }
    float ApiFistTipPalmU()     { return g_tune.apiFistTipPalmU < 0.f ? 0.f : g_tune.apiFistTipPalmU; }
    bool  ApiEventsEnabled()    { return g_tune.apiEvents > 0.5f; }
    // contactLog from PPB_Skeletons_Added_Race.ini — OR'd with the dev knob apiLog, so either
    // switch turns contact logging on and neither can silently cancel the other.
    static std::atomic<bool> s_contactLogIni{ false };
    void  SetContactLogIni(bool on) { s_contactLogIni.store(on, std::memory_order_relaxed); }
    bool  ApiLogEnabled()       { return g_tune.apiLog > 0.5f || s_contactLogIni.load(std::memory_order_relaxed); }
    float ApiDwellS()           { return g_tune.apiDwellS       < 0.f ? 0.f : g_tune.apiDwellS; }
    float ApiDwellHeadS()       { return g_tune.apiDwellHeadS   < 0.f ? 0.f : g_tune.apiDwellHeadS; }
    float ApiDwellComS()        { return g_tune.apiDwellComS    < 0.f ? 0.f : g_tune.apiDwellComS; }
    float ApiDwellSensorS()     { return g_tune.apiDwellSensorS < 0.f ? 0.f : g_tune.apiDwellSensorS; }
    float ApiDwellTailS()       { return g_tune.apiDwellTailS   < 0.f ? 0.f : g_tune.apiDwellTailS; }
    bool  ApiRawEventsEnabled() { return g_tune.apiRawEvents > 0.5f; }
    float ApiWeaponRMaxU() { return g_tune.apiWeaponRMaxU; }
    float ApiObjectRMaxU() { return g_tune.apiObjectRMaxU; }
    bool  ApiSubRegionInEvent() { return g_tune.apiSubRegionInEvent > 0.5f; }
    bool  ApiSuppressHeldHand() { return g_tune.apiSuppressHeldHand > 0.5f; }
    bool  ApiSuppressHeldHandStrict() { return g_tune.apiSuppressHeldHand > 1.5f; }
    // clamped, not floored at 0: a NEGATIVE pad would SHRINK reach below the capsule surface and
    // silently make breast touch even later than the defect this fixes. 8u is well past any
    // plausible skin gap and stops a typo inflating the chest into a barrel.
    float ApiBreastPadU()       { return std::clamp(g_tune.apiBreastPadU, 0.f, 8.f); }
    float ApiBreastPadSlope()   { return std::clamp(g_tune.apiBreastPadSlope, 0.f, 2.f); }
    bool  ApiHairTarget()       { return g_tune.apiHairTarget > 0.5f; }
    float NpcRigRangeU()        { return g_tune.npcRigRangeU     < 0.f ? 0.f : g_tune.npcRigRangeU; }
    float NpcRigRangeHystU()    { return g_tune.npcRigRangeHystU < 0.f ? 0.f : g_tune.npcRigRangeHystU; }
    int   NpcRigMaxActors()     { const int n = (int)(g_tune.npcRigMaxActors + 0.5f); return n < 0 ? 0 : n; }
    int   NpcFingerCount()      { const int c = (int)(g_tune.npcFingerCount + 0.5f); return c < 1 ? 1 : (c > 4 ? 4 : c); }
    float NpcFingerR()          { return g_tune.npcFingerR < 0.2f ? 0.2f : g_tune.npcFingerR; }
    float NpcFingerTipU()       { return g_tune.npcFingerTipU < 0.f ? 0.f : (g_tune.npcFingerTipU > 5.f ? 5.f : g_tune.npcFingerTipU); }
    float NpcFingerMassKg()     { return g_tune.npcFingerMassKg < 0.01f ? 0.01f : g_tune.npcFingerMassKg; }
    float NpcGarmentMassKg()    { return g_tune.npcGarmentMassKg < 0.01f ? 0.01f : g_tune.npcGarmentMassKg; }
    float NpcTailMassKg()       { return g_tune.npcTailMassKg    < 0.01f ? 0.01f : g_tune.npcTailMassKg; }
    float NpcSilentVelMS()      { return g_tune.npcSilentVelMS; }
    float NpcGarmentMat()       { return g_tune.npcGarmentMat; }
    float NpcBodyMat()          { return g_tune.npcBodyMat; }
    float BodyShiftBreastsUpU() { return g_tune.bodyShiftBreastsUpU; }
    float BodyShiftBreastsFwdU(){ return g_tune.bodyShiftBreastsFwdU; }
    float BodyShiftButtBackU()  { return g_tune.bodyShiftButtBackU; }
    float BodyScaleLoBoost()    { const float v = g_tune.bodyScaleLoBoost; return v < 1.f ? 1.f : (v > 5.f ? 5.f : v); }
    bool  MeshShapeEnabled()    { return g_tune.meshShape > 0.5f; }
    float MeshShapeDump()       { return g_tune.meshShapeDump; }
    float MeshBoneTest()        { return g_tune.meshBoneTest; }
    bool  BoneShapeEnabled()    { return g_tune.boneShape > 0.5f; }
    float BoneNeutralCup()      { return g_tune.boneNeutralCup; }
    float BoneNeutralBreastZ()  { return g_tune.boneNeutralBreastZ; }
    float BoneNeutralBreastAbs(){ return g_tune.boneNeutralBreastAbs; }
    float BoneNeutralButtAbs()  { return g_tune.boneNeutralButtAbs; }
    float LmUV(int i, int a) {
        switch (i) {
        case 0: return a ? g_tune.lmNipV   : g_tune.lmNipU;
        case 1: return a ? g_tune.lmBrUpV  : g_tune.lmBrUpU;
        case 2: return a ? g_tune.lmBrDnV  : g_tune.lmBrDnU;
        case 3: return a ? g_tune.lmChestV : g_tune.lmChestU;
        case 4: return a ? g_tune.lmBellyV : g_tune.lmBellyU;
        case 5: return a ? g_tune.lmWaistV : g_tune.lmWaistU;
        case 6: return a ? g_tune.lmButtV  : g_tune.lmButtU;
        case 7: return a ? g_tune.lmLegAV  : g_tune.lmLegAU;
        case 8: return a ? g_tune.lmLegBV  : g_tune.lmLegBU;
        case 9: return a ? g_tune.lmArmAV  : g_tune.lmArmAU;
        case 10:return a ? g_tune.lmArmBV  : g_tune.lmArmBU;
        default: return 0.f;
        }
    }
    bool  LmButtFitEnabled()    { return g_tune.lmButtFit > 0.5f; }
    float LmButtOutU()          { return g_tune.lmButtOutU; }
    float LmNoseUV(int a)       { return a ? g_tune.lmNoseV : g_tune.lmNoseU; }
    float LmChinUV(int a)       { return a ? g_tune.lmChinV : g_tune.lmChinU; }
    float LmButtPosGain()       { return g_tune.lmButtPosGain; }
    void  LmButtNeutral(float o[3]) {
        o[0] = g_tune.lmButtNeutX; o[1] = g_tune.lmButtNeutY; o[2] = g_tune.lmButtNeutZ;
    }
    void  LmButtNeutralLegacy(float o[3]) {
        o[0] = g_tune.lmLegacyButtNeutX; o[1] = g_tune.lmLegacyButtNeutY; o[2] = g_tune.lmLegacyButtNeutZ;
    }
    bool  LmReShapeEnabled()    { return g_tune.lmReShape > 0.5f; }
    bool  LmMeshSkinFirst()     { return g_tune.lmMeshSkinFirst > 0.5f; }
    bool  LmKeepLastGood()      { return g_tune.lmKeepLastGood > 0.5f; }
    float LmClampLo()           { return g_tune.lmClampLo; }
    float LmClampHi()           { return g_tune.lmClampHi; }
    float LmRegionGain(int r) {
        // indices mirror BodyScale:: in Interop.h — chest 0, breasts 1, belly 2, waist 3, butt 4,
        // thighs 5, upperArms 6. Spelled numerically here so Tuning stays free of that header.
        switch (r) {
        case 0: return g_tune.lmGainChest;
        case 2: return g_tune.lmGainBelly;
        case 3: return g_tune.lmGainWaist;
        case 4: return g_tune.lmGainButt;
        case 5: return g_tune.lmGainThigh;
        case 6: return g_tune.lmGainArm;
        case 7: return g_tune.lmGainHead;
        default: return 0.f;    // 0 = this region has no UV channel yet (thighs/arms/head)
        }
    }
    float LmRegionStrength(int r) {

        float v = 1.f;
        switch (r) {
        case 0: v = g_tune.lmStrengthChest; break;
        case 2: v = g_tune.lmStrengthBelly; break;
        case 3: v = g_tune.lmStrengthWaist; break;
        case 4: v = g_tune.lmStrengthButt;  break;
        case 5: v = g_tune.lmStrengthThigh; break;
        case 6: v = g_tune.lmStrengthArm;   break;
        default: return 1.f;
        }
        if (!(v > 0.5f)) return 0.5f;
        return v > 3.f ? 3.f : v;
    }
    float LmRegionStrengthLegacy(int r) {

        float v = 1.f;
        switch (r) {
        case 0: v = g_tune.lmLegacyStrengthChest; break;
        case 2: v = g_tune.lmLegacyStrengthBelly; break;
        case 3: v = g_tune.lmLegacyStrengthWaist; break;
        case 4: v = g_tune.lmLegacyStrengthButt;  break;
        case 5: v = g_tune.lmLegacyStrengthThigh; break;
        case 6: v = g_tune.lmLegacyStrengthArm;   break;
        default: return 1.f;
        }
        if (!(v > 0.5f)) return 0.5f;
        return v > 3.f ? 3.f : v;
    }
    float LmRegionGainM(int r) {
        switch (r) {
        case 0: return g_tune.lmGainMChest;
        case 2: return g_tune.lmGainMBelly;
        case 3: return g_tune.lmGainMWaist;
        case 4: return g_tune.lmGainMButt;
        case 5: return g_tune.lmGainMThigh;
        case 6: return g_tune.lmGainMArm;
        default: return 0.f;    // males: no breast (1) / head (7) channel
        }
    }
    float LmNeutNoseChin()      { return g_tune.lmNeutNoseChin; }

    int   LmHeadMethod() {
        const float v = g_tune.lmHeadMethod;
        if (!(v > 0.5f)) return 0;
        return v > 1.5f ? 2 : 1;
    }
    float LmNeutEyeSpacing()    { const float v = g_tune.lmNeutEyeSpacing; if (!(v > 1.f)) return 1.f; return v > 20.f ? 20.f : v; }
    float LmGainHeadEye()       { const float v = g_tune.lmGainHeadEye;    if (!(v > 0.f)) return 0.f; return v > 3.f  ? 3.f  : v; }
    float LmNeutHeadBoundR()    { const float v = g_tune.lmNeutHeadBoundR; if (!(v > 1.f)) return 1.f; return v > 40.f ? 40.f : v; }
    float LmGainHeadSkull()     { const float v = g_tune.lmGainHeadSkull;  if (!(v > 0.f)) return 0.f; return v > 3.f  ? 3.f  : v; }
    bool  LmHeadNodeScaleOn()   { return g_tune.lmHeadNodeScale > 0.5f; }
    bool  GhostZonesEnabled()   { return g_tune.ghostZones > 0.5f; }
    bool  DgEnabled()           { return g_tune.dgEnable > 0.5f; }
    float DgGraceDeadS()        { return g_tune.dgGraceDeadS; }
    bool  DgLogOn()             { return g_tune.dgLog > 0.5f; }
    bool  DgDeathIgnoreOn()     { return g_tune.dgDeathIgnore > 0.5f; }
    bool  DgCloneStripOn()      { return g_tune.dgCloneStrip > 0.5f; }
    float DgStripDelayS()       { return g_tune.dgStripDelayS; }
    bool  DgDeferDfOn()         { return g_tune.dgDeferDf > 0.5f; }
    bool  DgHeadTrackOn()       { return g_tune.dgHeadTrack > 0.5f; }
    bool  DgDeathCutOn()        { return g_tune.dgDeathCut > 0.5f; }
    float DgDeathCutDelayS()    { return g_tune.dgDeathCutDelayS; }
    float DgDeathNodeTries()    { return g_tune.dgDeathNodeTries; }
    bool  DgHitLocatedOn()      { return g_tune.dgHitLocated > 0.5f; }
    float DgHitMaxDistU()       { return g_tune.dgHitMaxDistU; }
    bool  DgHeadSkelOn()        { return g_tune.dgHeadSkel > 0.5f; }
    float DgHeadSkelHoldS()     { return g_tune.dgHeadSkelHoldS; }
    bool  DgHeadParkOn()        { return g_tune.dgHeadPark > 0.5f; }
    bool  DgHeadGrabFixOn()     { return g_tune.dgHeadGrabFix > 0.5f; }
    bool  DgHeadPlanckOn()      { return g_tune.dgHeadPlanck > 0.5f; }
    bool  DgVictimPlanckOn()    { return g_tune.dgVictimPlanck > 0.5f; }
    bool  GenProbeOn()          { return g_tune.genProbe > 0.5f; }
    bool  GenProbeFast()        { return g_tune.genProbe > 1.5f; }
    // >0 means "the geometry writers may touch males AT ALL". Mode 2 still returns true here —
    // the ReScale/ReShape suppression is applied at those two sites, not by this gate.
    bool  MaleGeometryOn()      { return g_tune.maleGeometry > 0.5f; }
    int   MaleGeometryMode()    {
        int v = (int)(g_tune.maleGeometry + 0.5f);
        return (v < 0 || v > 2) ? 0 : v;
    }
    float HandBoxRelAlpha()     { return std::clamp(g_tune.handBoxRelAlpha, 0.f, 1.f); }
    bool  HandBoxPhaseLogOn()   { return g_tune.handBoxPhaseLog > 0.5f; }
    bool  HandBoxStepDtOn()     { return g_tune.handBoxStepDt > 0.5f; }
    float HandBoxTrack()        { return std::clamp(g_tune.handBoxTrack, 0.05f, 1.f); }
    bool  HandBoxWarpOn()       { return g_tune.handBoxWarp > 0.5f; }
    bool  PlayerWandOn()        { return g_tune.playerWand > 0.5f; }
    bool  PlayerShaftChosen()   {
        return (!std::isfinite(g_tune.hsModel) || g_tune.hsModel >= 0.5f) && (!std::isfinite(g_tune.hsPlayer) || g_tune.hsPlayer > 0.5f);
    }
    float PlayerWandR()         { return (std::max)(0.3f, g_tune.playerWandR); }
    unsigned PlayerWandPart()   {
        int v = (int)(g_tune.playerWandPart + 0.5f);

        if (v < 1 || v > 27 || v == 2 || v == 3 || v == 4 || v == 5 || v == 6 || v == 8 || v == 14 || (v >= 19 && v <= 21) ||
            (v >= 23 && v <= 26) || (v >= 11 && v <= 13) || v == 18 || v == 27)
            v = 9;
        return (unsigned)v;
    }
    bool  PlayerWandLogOn()     { return g_tune.playerWandLog > 0.5f; }
    bool  HeadBoxOn()           { return g_tune.headBox > 0.5f; }
    // half-extents: floored at 0.3u so a zeroed knob can never build a degenerate (and therefore
    // NaN-prone) box; ceiling 20u keeps a typo from wrapping the whole torso in an infinite mass.
    float HeadBoxHalfXU()       { return std::clamp(g_tune.headBoxHalfXU, 0.3f, 20.f); }
    float HeadBoxHalfYU()       { return std::clamp(g_tune.headBoxHalfYU, 0.3f, 20.f); }
    float HeadBoxHalfZU()       { return std::clamp(g_tune.headBoxHalfZU, 0.3f, 20.f); }
    float HeadBoxOffXU()        { return std::clamp(g_tune.headBoxOffXU, -40.f, 40.f); }
    float HeadBoxOffYU()        { return std::clamp(g_tune.headBoxOffYU, -40.f, 40.f); }
    float HeadBoxOffZU()        { return std::clamp(g_tune.headBoxOffZU, -40.f, 40.f); }
    unsigned HeadBoxPart()      {
        int v = (int)(g_tune.headBoxPart + 0.5f);

        if (v < 1 || v > 27 || v == 2 || v == 3 || v == 4 || v == 5 || v == 6 || v == 8 ||
            v == 9 || v == 14 || (v >= 19 && v <= 21) || (v >= 23 && v <= 26) || (v >= 11 && v <= 13) || v == 18 || v == 27)
            v = 10;
        return (unsigned)v;
    }
    // ⚠ NOT HandBoxMaxVel's 25 m/s. This is the anti-launch clamp (Ragdoll Research 02, H2):
    // above it the body teleports and re-keys to ~0 residual velocity, so a fast approach
    // resolves by depenetration (capped near 1 m/s) instead of handing her bone an impulse.
    float HeadBoxMaxVel()       { return (std::max)(0.25f, g_tune.headBoxMaxVel); }
    bool  HeadBoxLogOn()        { return g_tune.headBoxLog > 0.5f; }
    bool  HeadBoxVrikCompOn()   { return g_tune.headBoxVrikComp > 0.5f; }
    bool  HeadBoxRideHmd()      { return g_tune.headBoxRider > 0.5f; }
    // ★ 2026-09-12 both feet-ragdoll paths answer to [Features] bFeetLift as well (ANDed, the dial stays).
    bool  PushStepFallRagOn()   { return g_tune.pushStepFallRag > 0.5f && Ini::FeatureFeetLift(); }
    float PushStepFallFrames()  { return std::clamp(g_tune.pushStepFallFrames, 1.f, 120.f); }
    float PushStepFallGraceS()  { return std::clamp(g_tune.pushStepFallGraceS, 0.05f, 10.f); }
    bool  RagFrameOn()          { return g_tune.ragFrame > 0.5f; }
    float RagFramePost()        { return std::clamp(g_tune.ragFramePost, 1.f, 120.f); }
    float PushStepOnset()       { const int v = (int)(g_tune.pushStepOnset + 0.5f);
                                  return (v < 0 || v > 2) ? 0.f : (float)v; }
    int   HandBoxPrivGroupMode() {
        int v = (int)(g_tune.handBoxPrivGroup + 0.5f);
        return (v < 0 || v > 2) ? 0 : v;
    }
    unsigned HandBoxPrivGroupId() {
        unsigned v = (unsigned)(int)(g_tune.handBoxPrivGroupId + 0.5f) & 0xFFFFu;
        return v ? v : 0xFFF0u;                       // 0 would alias "ungrouped" -> never allow
    }
    int   HandBoxNullUserDataMode() {
        int v = (int)(g_tune.handBoxNullUserData + 0.5f);
        return (v < 0 || v > 2) ? 0 : v;   // 0 off / 1 always-on / 2 auto (on after first load)
    }
    int   SceneSuspendHandsMode()  { return std::isfinite(g_tune.sceneSuspendHands) ? (int)(g_tune.sceneSuspendHands + 0.5f) : 1; }

    bool  GenBendPlayerOwnOn() {
        const float v = std::isfinite(g_tune.genBendPlayerOwn) ? g_tune.genBendPlayerOwn : 1.f;
        if (!(v > 0.5f)) return false;
        static const bool s_swapper = [] {
            const bool is = ::GetModuleHandleA("SchlongPhysicsSwapper.dll") != nullptr;
            if (is) SKSE::log::info("GENBEND player: Schlong Physics Swapper is loaded - it owns the player's level, PPB speaks only above its arousal level (genBendPlayerOwn 1 acts as 0; 2 = PPB owns it even so)");
            return is;
        }();
        return v >= 1.5f || !s_swapper;
    }
    float SceneFirstDistU()        { return g_tune.sceneFirstDistU; }
    bool  ApiWeaponDrawnOnly()     { return g_tune.apiWeaponDrawnOnly > 0.5f; }
    bool  WeaponSheathedColOff()   { return g_tune.weaponSheathedColOff > 0.5f; }
    bool  PivGuardCombatLooseOn()  { return g_tune.pivGuardCombatLoose > 0.5f; }
    float HandStopMode()        { return g_tune.handStop; }
    // ★ 2026-09-11 THE FEATURE MASTER. Layered, not replacing: the ini says whether push/shove
    // SHIPPED (a FOMOD choice, one file), the knob stays the dial. Either one off = off.
    // Consumers: PushStep::OnFrame (the whole scan/walk/tier/lift), PPBHook's sensor prep (so the
    // measurement cost goes too), CapFix, and OnMotionDrivenCheck's release path.
    bool  PushStepEnabled()     { return g_tune.pushStep > 0.5f && Ini::FeaturePushShove(); }
    float PushStepRepeatS()     { return g_tune.pushStepRepeatS; }
    float PushStepStopS()       { return g_tune.pushStepStopS; }
    float PushStepWalkU()       { return g_tune.pushStepWalkU; }
    float PushStepSpeedU()      { return g_tune.pushStepSpeedU; }
    float PushStepDispU()       { return g_tune.pushStepDispU; }
    float PushStepDispGain()    { return g_tune.pushStepDispGain; }
    float PushStepSensor()      { return g_tune.pushStepSensor; }
    float PushStepSettleS()     { return g_tune.pushStepSettleS; }
    float PushStepRefracS()     { return g_tune.pushStepRefracS; }
    float PushStepSpeedRefU()   { return g_tune.pushStepSpeedRefU; }
    float PushStepSpeedMinU()   { return g_tune.pushStepSpeedMinU; }
    float PushStepSpeedMaxU()   { return g_tune.pushStepSpeedMaxU; }
    float PushStepRampInS()     { return g_tune.pushStepRampInS; }
    float PushStepRampOutS()    { return g_tune.pushStepRampOutS; }
    float PushStepExtendMul()   { return g_tune.pushStepExtendMul; }
    float PushStepStopU()       { return g_tune.pushStepStopU; }
    float PushStepMulChest()    { return g_tune.pushStepMulChest; }
    float PushStepMulBelly()    { return g_tune.pushStepMulBelly; }
    float PushStepMulWaist()    { return g_tune.pushStepMulWaist; }
    float PushStepMulCom()      { return g_tune.pushStepMulCom; }
    float PushStepMulThigh()    { return g_tune.pushStepMulThigh; }
    float PushStepRampFloor()   { return g_tune.pushStepRampFloor; }
    float PushStepResumeS()     { return g_tune.pushStepResumeS; }
    float PushStepExitSpeedU()  { return g_tune.pushStepExitSpeedU; }
    float PushStepNearU()       { return g_tune.pushStepNearU; }
    float PushStepDirOffDeg()   { return g_tune.pushStepDirOffDeg; }
    float PushStepAccel()       { return g_tune.pushStepAccel; }
    float PushStepDecel()       { return g_tune.pushStepDecel; }
    float PushStepRotPct()      { return g_tune.pushStepRotPct; }
    float PushStepAngAccel()    { return g_tune.pushStepAngAccel; }
    float PushStepWalkRun()     { return g_tune.pushStepWalkRun; }
    float PushStepVelGainS()    { return g_tune.pushStepVelGainS; }
    float PushStepLeverF()      { return g_tune.pushStepLeverF; }
    float PushStepChain()       { return g_tune.pushStepChain; }
    float PushStepHemiDot()     { return g_tune.pushStepHemiDot; }
    float PushStepLeverGateU()  { return g_tune.pushStepLeverGateU; }
    float PushStepBreastMul()   { return g_tune.pushStepBreastMul; }
    float PushStepRampMinFrac() { return g_tune.pushStepRampMinFrac; }
    float PushStepRateVetoU()   { return g_tune.pushStepRateVetoU; }
    float PushStepSideGain()    { return g_tune.pushStepSideGain; }
    float PushStepMulHead()     { return g_tune.pushStepMulHead; }
    float PushStepMulNeck()     { return g_tune.pushStepMulNeck; }
    float PushStepHeadTrig()    { return g_tune.pushStepHeadTrig; }
    float PushStepPressU()      { return g_tune.pushStepPressU; }
    float PushStepIdleProbe()   { return g_tune.pushStepIdleProbe; }
    float PushStepPeakWindowS() { return g_tune.pushStepPeakWindowS; }
    float PushStepBaseAlpha()   { return g_tune.pushStepBaseAlpha; }
    float ObjectPadMaxU()       { return g_tune.objectPadMaxU; }
    bool  ApiObjectBoxOn()      { return g_tune.apiObjectBox > 0.5f; }
    float ObjectBoxMaxU()       { return std::clamp(g_tune.objectBoxMaxU, 0.f, 1000.f); }
    float PushStepDispSlowU()   { return g_tune.pushStepDispSlowU; }
    float PushStepDispFastU()   { return g_tune.pushStepDispFastU; }
    float PushStepRateFastU()   { return g_tune.pushStepRateFastU; }
    float PushStepFacePush()    { return g_tune.pushStepFacePush; }
    float PushStepReaction()    { return g_tune.pushStepReaction; }
    float PushStepStaggerU()    { return g_tune.pushStepStaggerU; }
    float PushStepStaggerRate() { return g_tune.pushStepStaggerRate; }
    float PushStepRagdollU()    { return g_tune.pushStepRagdollU; }
    float PushStepReactCoolS()  { return g_tune.pushStepReactCoolS; }
    float PushStepRagSettleS()  { return g_tune.pushStepRagSettleS; }
    float PushStepRagMaxVelU()  { return g_tune.pushStepRagMaxVelU; }
    float PushStepEscalate()    { return g_tune.pushStepEscalate; }
    float PushStepLatTrig()     { return g_tune.pushStepLatTrig; }
    float PushStepRateWinS()    { return g_tune.pushStepRateWinS > 0.02f ? g_tune.pushStepRateWinS : 0.02f; }
    float PushStepSpeedTrack()  { return g_tune.pushStepSpeedTrack; }
    float PushStepSpeedUpU()    { return g_tune.pushStepSpeedUpU   > 1.f ? g_tune.pushStepSpeedUpU   : 1.f; }   // NaN-safe floor
    float PushStepSpeedDownU()  { return g_tune.pushStepSpeedDownU > 1.f ? g_tune.pushStepSpeedDownU : 1.f; }
    bool  ApiPalmProbeOn()      { return g_tune.apiPalmProbe > 0.5f; }
    float PushStepReactGraceS()  { return g_tune.pushStepReactGraceS > 0.f ? g_tune.pushStepReactGraceS : 0.f; }        // NaN-safe
    float PushStepStaggerFace()  { return g_tune.pushStepStaggerFace; }
    float PushStepStaggerFaceDeg(){ const float v = g_tune.pushStepStaggerFaceDeg; return !(v > 0.f) ? 0.f : (v > 180.f ? 180.f : v); }
    float PushStepStaggerMagMin(){ const float v = g_tune.pushStepStaggerMagMin;  return !(v > 0.f) ? 0.f : (v > 1.f ? 1.f : v); }
    float PushStepSpeedExp()     { return g_tune.pushStepSpeedExp > 0.1f ? g_tune.pushStepSpeedExp : 0.1f; }
    float PushStepEngageWinRate(){ return g_tune.pushStepEngageWinRate; }
    float PushStepStaggerDirFlip(){ return g_tune.pushStepStaggerDirFlip; }
    bool  PushStepLiftRagOn()    { return g_tune.pushStepLiftRag > 0.5f && Ini::FeatureFeetLift(); }   // ★ + bFeetLift
    // v22: 1 = armed (measures AND fires) · 2 = WATCH-ONLY (measures + logs, never ragdolls).
    // A gate can only be designed against the situations it must NOT fire in, so the sensor has to be
    // able to run and speak without knocking her over while we collect them.
    bool  PushStepLiftRagFires() { return g_tune.pushStepLiftRag > 0.5f && g_tune.pushStepLiftRag < 1.5f; }
    float PushStepLiftFeetU()    { return g_tune.pushStepLiftFeetU > 1.f ? g_tune.pushStepLiftFeetU : 1.f; }   // NaN-safe floor
    float PushStepLiftSettleS()  { return g_tune.pushStepLiftSettleS > 0.f ? g_tune.pushStepLiftSettleS : 0.f; }
    float PushStepStaggerFaceSrc(){ return g_tune.pushStepStaggerFaceSrc; }
    float PushStepStaggerTurnMode(){ const float v = g_tune.pushStepStaggerTurnMode; return !(v > 0.f) ? 0.f : (v > 2.f ? 2.f : v); }
    // ★ v11 (report 32 §1): the flat ladder + the rest-relative feet lift.
    float PushStepBarU()          { const float v = g_tune.pushStepBarU;         return v > 0.05f ? v : 0.05f; }
    float PushStepBarHeadU()      { const float v = g_tune.pushStepBarHeadU;     return v > 0.05f ? v : 0.05f; }
    float PushStepObjectPush()    { return g_tune.pushStepObjectPush; }
    float PushStepObjectBarMul()  { const float v = g_tune.pushStepObjectBarMul; return v > 1.f ? v : 1.f; }
    // ⚠ floor 0.1 u, NOT the retired PushStepLiftFeetU's 1.0 u — that floor was written for the 12 u
    // origin-relative scale and would silently clamp a by-eye rest-relative dial below 1 u.
    float PushStepLiftRestU()     { const float v = g_tune.pushStepLiftRestU;    return v > 0.1f ? v : 0.1f; }
    float PushStepLiftLogHz()     { const float v = g_tune.pushStepLiftLogHz;    return v > 0.f ? v : 0.f; }
    float PushStepWalkFaceSplit() { return g_tune.pushStepWalkFaceSplit; }
    float PushSenseTriad()        { return g_tune.pushSenseTriad; }
    float PushSenseZ()            { return g_tune.pushSenseZ; }
    float PushSenseBaseFreezeU()  { const float v = g_tune.pushSenseBaseFreezeU; return v > 0.1f ? v : 0.1f; }
    float PushSenseBaseHoldS()    { const float v = g_tune.pushSenseBaseHoldS;   return v > 0.f ? v : 0.f; }
    float PushSenseStandDownS()   { const float v = g_tune.pushSenseStandDownS;  return v > 0.f ? v : 0.f; }
    float PushStepTierChain()     { return g_tune.pushStepTierChain; }
    float PushStepTierHoldS()     { const float v = g_tune.pushStepTierHoldS; return v > 0.f ? v : 0.f; }
    float PushStepHandTravelU()     { const float v = g_tune.pushStepHandTravelU;     return v > 0.f ? v : 0.f; }
    float PushStepHandTravelSideU() { const float v = g_tune.pushStepHandTravelSideU; return v > 0.f ? v : 0.f; }
    float PushStepBarMidU()       { const float v = g_tune.pushStepBarMidU;      return v > 0.05f ? v : 0.05f; }
    float PushStepStaggerMidU()   { const float v = g_tune.pushStepStaggerMidU;  return v > 0.1f  ? v : 0.1f; }
    float PushStepRagdollMidU()   { const float v = g_tune.pushStepRagdollMidU;  return v > 0.1f  ? v : 0.1f; }
    float PushStepBarHighU()      { const float v = g_tune.pushStepBarHighU;     return v > 0.05f ? v : 0.05f; }
    float PushStepStaggerHighU()  { const float v = g_tune.pushStepStaggerHighU; return v > 0.1f  ? v : 0.1f; }
    float PushStepRagdollHighU()  { const float v = g_tune.pushStepRagdollHighU; return v > 0.1f  ? v : 0.1f; }
    float PushStepKnockSrcU()     { const float v = g_tune.pushStepKnockSrcU;    return v > 1.f   ? v : 1.f; }
    // v11.1 (2026-09-07): engine-contact anchor + lift gait gate. Plain switches — 0/1 semantics, no clamp needed.
    float PushStepAnchorSrc()       { return g_tune.pushStepAnchorSrc; }
    float PushStepAnchorTrunkOnly() { return g_tune.pushStepAnchorTrunkOnly; }
    float PushStepLiftGait()        { return g_tune.pushStepLiftGait; }
    // ★ v12 travel sensor — plain switches and three distances in game units.
    float PushStepTravelMode()      { return g_tune.pushStepTravelMode; }
    float PushStepTravelWalkU()     { const float v = g_tune.pushStepTravelWalkU;    return v > 0.05f ? v : 0.05f; }
    float PushStepTravelStumbleU()  { const float v = g_tune.pushStepTravelStumbleU; return v > 0.1f  ? v : 0.1f; }
    float PushStepTravelRagdollU()  { const float v = g_tune.pushStepTravelRagdollU; return v > 0.1f  ? v : 0.1f; }
    float PushStepOriginHoldS()     { const float v = g_tune.pushStepOriginHoldS;    return v > 0.f   ? v : 0.f; }
    float PushStepSoftExclude()     { return g_tune.pushStepSoftExclude; }
    float PushStepSelfMoveGate()    { return g_tune.pushStepSelfMoveGate; }   // v12a
    float PushStepVoteN()           { const float v = g_tune.pushStepVoteN; return v < 1.f ? 1.f : (v > 6.f ? 6.f : v); }   // v13a
    // v14 THE LEVER
    float PushStepLever()           { return g_tune.pushStepLever; }
    float PushStepCrossRefU()       { const float v = g_tune.pushStepCrossRefU;    return v < 1.f    ? 1.f    : (v > 500.f ? 500.f : v); }
    float PushStepCrossExp()        { const float v = g_tune.pushStepCrossExp;     return v < 0.05f  ? 0.05f  : (v > 8.f   ? 8.f   : v); }
    float PushStepCrossMinFrac()    { const float v = g_tune.pushStepCrossMinFrac; return v < 0.05f  ? 0.05f  : (v > 1.f   ? 1.f   : v); }
    float PushStepCrossFloorU()     { const float v = g_tune.pushStepCrossFloorU;  return v < 0.f    ? 0.f    : (v > 5.f   ? 5.f   : v); }
    // v14d per-node bar offsets (clamped so a knob can never invert the ladder)
    static inline float ClampOff(float v)  { return v < -20.f ? -20.f : (v > 100.f ? 100.f : v); }
    float PushStepOffCom()          { return ClampOff(g_tune.pushStepOffCom);    }
    float PushStepOffSpine0()       { return ClampOff(g_tune.pushStepOffSpine0); }
    float PushStepOffSpine1()       { return ClampOff(g_tune.pushStepOffSpine1); }
    float PushStepOffSpine2()       { return ClampOff(g_tune.pushStepOffSpine2); }
    float PushStepOffNeck()         { return ClampOff(g_tune.pushStepOffNeck);   }
    float PushStepOffHead()         { return ClampOff(g_tune.pushStepOffHead);   }
    // v29c per-node ABSOLUTE stumble / ragdoll bars; 0 = the shared rung + that node's ClampOff offset
    static inline float ClampBar(float v)  { return v <= 0.f ? 0.f : (v > 500.f ? 500.f : v); }
    float PushStepBarStumbleCom()    { return ClampBar(g_tune.pushStepBarStumbleCom);    }
    float PushStepBarStumbleSpine0() { return ClampBar(g_tune.pushStepBarStumbleSpine0); }
    float PushStepBarStumbleSpine1() { return ClampBar(g_tune.pushStepBarStumbleSpine1); }
    float PushStepBarStumbleSpine2() { return ClampBar(g_tune.pushStepBarStumbleSpine2); }
    float PushStepBarStumbleNeck()   { return ClampBar(g_tune.pushStepBarStumbleNeck);   }
    float PushStepBarStumbleHead()   { return ClampBar(g_tune.pushStepBarStumbleHead);   }
    float PushStepBarRagCom()        { return ClampBar(g_tune.pushStepBarRagCom);        }
    float PushStepBarRagSpine0()     { return ClampBar(g_tune.pushStepBarRagSpine0);     }
    float PushStepBarRagSpine1()     { return ClampBar(g_tune.pushStepBarRagSpine1);     }
    float PushStepBarRagSpine2()     { return ClampBar(g_tune.pushStepBarRagSpine2);     }
    float PushStepBarRagNeck()       { return ClampBar(g_tune.pushStepBarRagNeck);       }
    float PushStepBarRagHead()       { return ClampBar(g_tune.pushStepBarRagHead);       }
    // v29d equip settle, seconds (0 = off)
    float PushStepEquipSettleS()     { const float v = g_tune.pushStepEquipSettleS; return v <= 0.f ? 0.f : (v > 5.f ? 5.f : v); }
    float PushStepPressEventU()      { const float v = g_tune.pushStepPressEventU; return v <= 0.f ? 0.f : (v > 50.f ? 50.f : v); }
    float PushStepPressEventGapS()   { const float v = g_tune.pushStepPressEventGapS; return v < 0.2f ? 0.2f : (v > 30.f ? 30.f : v); }
    // v16
    float PushStepWalkReCapS()      { const float v = g_tune.pushStepWalkReCapS; return v < 0.f ? 0.f : (v > 10.f ? 10.f : v); }
    float PushStepOffWalkAdd()      { return ClampOff(g_tune.pushStepOffWalkAdd); }
    // v17
    float PushStepDirTrack()        { return g_tune.pushStepDirTrack; }
    float PushStepDirTrackDeg()     { const float v = g_tune.pushStepDirTrackDeg;  return v < 5.f ? 5.f : (v > 720.f ? 720.f : v); }
    float PushStepDirTrackMinU()    { const float v = g_tune.pushStepDirTrackMinU; return v < 0.1f ? 0.1f : (v > 20.f ? 20.f : v); }
    float PushStepNoDistCap()       { return g_tune.pushStepNoDistCap; }   // v18
    float PushStepRagEscalate()     { return g_tune.pushStepRagEscalate; }   // v19
    float PushStepRagEscalateMinS() { const float v = g_tune.pushStepRagEscalateMinS; return v < 0.f ? 0.f : (v > 3.f ? 3.f : v); }
    // v20 per-node WALK offsets (added to all three rungs while driving)
    float PushStepWalkOffCom()      { return ClampOff(g_tune.pushStepWalkOffCom);    }
    float PushStepWalkOffSpine0()   { return ClampOff(g_tune.pushStepWalkOffSpine0); }
    float PushStepWalkOffSpine1()   { return ClampOff(g_tune.pushStepWalkOffSpine1); }
    float PushStepWalkOffSpine2()   { return ClampOff(g_tune.pushStepWalkOffSpine2); }
    float PushStepWalkOffNeck()     { return ClampOff(g_tune.pushStepWalkOffNeck);   }
    float PushStepWalkOffHead()     { return ClampOff(g_tune.pushStepWalkOffHead);   }
    // v21 the distance-solved stop
    float PushStepStopFrac()        { const float v = g_tune.pushStepStopFrac; return v < 0.f ? 0.f : (v > 3.f ? 3.f : v); }
    float PushStepStopMinU()        { const float v = g_tune.pushStepStopMinU; return v < 0.5f ? 0.5f : (v > 200.f ? 200.f : v); }
    float PushStepStopMaxA()        { const float v = g_tune.pushStepStopMaxA; return v < 10.f ? 10.f : (v > 5000.f ? 5000.f : v); }
    // v23 the lift gate
    float PushStepLiftSymU()        { const float v = g_tune.pushStepLiftSymU;  return v < 0.5f ? 0.5f : (v > 100.f ? 100.f : v); }
    float PushStepLiftRiseU()       { const float v = g_tune.pushStepLiftRiseU; return v < 0.f  ? 0.f  : (v > 100.f ? 100.f : v); }
    float PushStepLiftRestSpreadU() { const float v = g_tune.pushStepLiftRestSpreadU; return v < 0.5f ? 0.5f : (v > 50.f ? 50.f : v); }
    // v28 the lift zone + rise from contact (NaN-safe: a NaN compares false and lands on the safe side)
    bool  PushStepLiftZoneRule()        { return g_tune.pushStepLiftZoneRule > 0.5f; }
    float PushStepLiftThighSplit()      { const float v = g_tune.pushStepLiftThighSplit; return (v > 0.f) ? (v < 1.f ? v : 1.f) : 0.f; }
    bool  PushStepLiftRiseFromContact() { return g_tune.pushStepLiftRiseFromContact > 0.5f; }
    // v29 the collision capsule, one leg, the trip, the floor (NaN-safe: a NaN compares false and lands on the "off" side)
    bool  PushStepLiftEngineAttr()  { return g_tune.pushStepLiftEngineAttr > 0.5f; }
    float PushStepLiftThighMask()   { const float v = g_tune.pushStepLiftThighMask; return (v > 0.f) ? (v < 32767.f ? v : 32767.f) : 0.f; }
    float PushStepLiftOneLegU()     { const float v = g_tune.pushStepLiftOneLegU;   return (v > 0.f) ? (v < 100.f ? v : 100.f) : 0.f; }
    bool  PushStepLiftWalkVerdict() { return g_tune.pushStepLiftWalkVerdict > 0.5f; }
    float PushStepLiftWalkFrames()  { const float v = g_tune.pushStepLiftWalkFrames; return (v > 1.f) ? (v < 120.f ? v : 120.f) : 1.f; }
    float PushStepLiftGroundU()     { const float v = g_tune.pushStepLiftGroundU;   return (v > 0.f) ? (v < 20.f ? v : 20.f) : 0.f; }
    float PushStepLiftGroundS()     { const float v = g_tune.pushStepLiftGroundS;   return (v > 0.f) ? (v < 5.f ? v : 5.f) : 0.f; }
    bool  PushStepLiftSitGuard()    { return g_tune.pushStepLiftSitGuard > 0.5f; }
    bool  PushStepFurnSitState()    { return g_tune.pushStepFurnSitState > 0.5f; }   // 2026-09-12 six-state rule (0 = legacy handle rule)
    bool  PushStepFurnLean()        { return g_tune.pushStepFurnLean > 0.5f; }       // v36: 1+ = a lean is recognised (not BUSY; her legs can be swept)
    bool  PushStepFurnLeanPush()    { return g_tune.pushStepFurnLean > 1.5f; }       // v36: 2 = a lean may ALSO be pushed (v35 behaviour)
    float PushStepLiftGroundMaxS()  { const float v = g_tune.pushStepLiftGroundMaxS; return (v > 0.f) ? (v < 10.f ? v : 10.f) : 0.f; }

    float PushStepLiftTeleportU()   { const float v = g_tune.pushStepLiftTeleportU; return (v > 0.f) ? (v < 100000.f ? v : 100000.f) : 0.f; }
    float PushStepLiftTeleportS()   { const float v = g_tune.pushStepLiftTeleportS; return (v > 0.f) ? (v < 10.f ? v : 10.f) : 0.f; }
    bool  PushStepLiftRunGate()     { return g_tune.pushStepLiftRunGate > 0.5f; }
    float PushStepLiftRunOnN()      { const float v = g_tune.pushStepLiftRunOnN;  return (v > 0.f) ? (v < 10.f ? v : 10.f) : 2.f; }
    float PushStepLiftRunOffN()     { const float v = g_tune.pushStepLiftRunOffN; return (v > 0.f) ? (v < 10.f ? v : 10.f) : 0.f; }
    float PushStepLiftComU()        { const float v = g_tune.pushStepLiftComU;      return (v > 0.f) ? (v < 100.f ? v : 100.f) : 0.f; }   // v29b
    float PushStepCombatGate()      { return g_tune.pushStepCombatGate; }     // v24
    float PushStepKillMoveGate()    { return g_tune.pushStepKillMoveGate; }   // v24
    bool  MouthProbeOn()         { return g_tune.mouthProbe > 0.5f; }
    float MouthProbeOffXU()      { const float v = g_tune.mouthProbeOffXU;  return !(v > -20.f) ? -20.f : (v > 20.f ? 20.f : v); }
    float MouthProbeOffZU()      { const float v = g_tune.mouthProbeOffZU;  return !(v > -20.f) ? -20.f : (v > 20.f ? 20.f : v); }
    float MouthProbeOutU()       { const float v = g_tune.mouthProbeOutU;   return !(v > -5.f)  ? -5.f  : (v > 5.f  ? 5.f  : v); }
    float MouthProbeHalfWU()     { const float v = g_tune.mouthProbeHalfWU; return !(v > 0.1f)  ? 0.1f  : (v > 6.f  ? 6.f  : v); }
    float MouthProbeR()          { const float v = g_tune.mouthProbeR;      return !(v > 0.2f)  ? 0.2f  : (v > 4.f  ? 4.f  : v); }
    int   MouthProbeSource()     { return g_tune.mouthProbeSource > 0.5f ? 1 : 0; }          // ★ kiss: 1 = +0x570 full rotation
    float MouthProbeLeverU()     { const float v = g_tune.mouthProbeLeverU; return !(v > 0.f)   ? 0.f   : (v > 10.f ? 10.f : v); }
    bool  MouthKissLipsOn()      { return g_tune.mouthKissLips > 0.5f; }                      // ★ kiss drives LIPS only
    float MouthKissLipU()        { const float v = g_tune.mouthKissLipU;    return !(v > 0.1f)  ? 0.1f  : (v > 8.f  ? 8.f  : v); }
    // ★ kiss END gate — NaN-safe, never below the START gate (an inverted pair would end a kiss the frame it began)
    float MouthKissExitU()       { const float lo = MouthKissLipU(); const float v = g_tune.mouthKissExitU;
                                   return !(v > lo) ? lo : (v > 12.f ? 12.f : v); }
    bool  MouthProbeLogOn()      { return g_tune.mouthProbeLog > 0.5f; }
    bool  FurnProbeOn()          { return g_tune.furnProbe > 0.5f; }                          // read-only FURNPROBE lines
    bool  OutfitGuardOn()       { return g_tune.outfitGuard > 0.5f && Ini::FeatureOutfitGuard(); }
    bool  PushStepWeapon()      { return g_tune.pushStepWeapon > 0.5f; }
    bool  BraceEnabled()        { return g_tune.brace > 0.5f; }
    float BraceNearU()          { return g_tune.braceNearU; }
    float BraceHoldS()          { return g_tune.braceHoldS; }

    bool  UprightGuardOn()      { return g_tune.uprightGuard > 0.5f; }
    float UprightGraceS()       { const float v = g_tune.uprightGraceS;
                                  return !(v > 0.10f) ? 0.10f : (v > 30.f ? 30.f : v); }
    float UprightRateRad()      { const float v = g_tune.uprightRateRad;
                                  return !(v > 0.05f) ? 0.05f : (v > 20.f ? 20.f : v); }
    float UprightMinRad()       { const float v = g_tune.uprightMinRad;
                                  return !(v > 0.002f) ? 0.002f : (v > 0.5f ? 0.5f : v); }
    bool  FollowRagGuardOn()    { return g_tune.followRagGuard > 0.5f; }

    float FollowRagGraceS()     { const float v = g_tune.followRagGraceS;
                                  return !(v > 0.10f) ? 0.10f : (v > 30.f ? 30.f : v); }

    bool  PoseSmoothOn()        { return g_tune.poseSmooth > 0.5f; }
    float PoseSpikeDeg()        { const float v = g_tune.poseSpikeDeg;
                                  return !(v > 0.5f) ? 0.5f : (v > 90.f ? 90.f : v); }
    float PoseSpikeU()          { const float v = g_tune.poseSpikeU;
                                  return !(v > 0.05f) ? 0.05f : (v > 20.f ? 20.f : v); }
    float PoseSmoothMs()        { const float v = g_tune.poseSmoothMs;
                                  return !(v > 0.f) ? 0.f : (v > 200.f ? 200.f : v); }
    bool  PoseSpikeLogOn()      { return g_tune.poseSpikeLog > 0.5f; }
    float PoseSpikeKinkU()      { const float v = g_tune.poseSpikeKinkU;
                                  return !(v > 0.1f) ? 0.1f : (v > 50.f ? 50.f : v); }
    float PoseSpikeRangeU()     { const float v = g_tune.poseSpikeRangeU;
                                  return !(v > 100.f) ? 100.f : (v > 10000.f ? 10000.f : v); }
    bool  HopLogOn()            { return g_tune.hopLog > 0.5f; }
    float HopLogU()             { const float v = g_tune.hopLogU; return v > 0.f && std::isfinite(v) ? v : 0.5f; }
    float HopSnapU()            { const float v = g_tune.hopSnapU; return v > 0.f && std::isfinite(v) ? v : 0.f; }

    bool  LegSetOn()            { return g_tune.legSet > 0.5f; }
    float LegSetThighMult()     { const float v = g_tune.legSetThighMult;  return !(v > 0.25f) ? 0.25f : (v > 5.f ? 5.f : v); }
    float LegSetCalfMult()      { const float v = g_tune.legSetCalfMult;   return !(v > 0.25f) ? 0.25f : (v > 5.f ? 5.f : v); }
    float LegSetThighBaseU()    { const float v = g_tune.legSetThighBaseU; return !(v > 0.5f) ? 0.5f : (v > 20.f ? 20.f : v); }
    float LegSetCalfBaseU()     { const float v = g_tune.legSetCalfBaseU;  return !(v > 0.5f) ? 0.5f : (v > 20.f ? 20.f : v); }
    float LegSetThighReach()    { const float v = g_tune.legSetThighReach; return !(v > 0.05f) ? 0.05f : (v > 1.6f ? 1.6f : v); }
    bool  LegSetCalfToSoleOn()  { return g_tune.legSetCalfToSole > 0.5f; }
    float LegSetAnkleU()        { const float v = g_tune.legSetAnkleU;     return !(v > 0.f) ? 0.f : (v > 20.f ? 20.f : v); }
    bool  LegSetShapeOn()       { return g_tune.legSetShape > 0.5f; }
    int   LegSetBuildsPerFrame(){ const float v = g_tune.legSetBuildsPerFrame;
                                  return !(v > 1.f) ? 1 : (v > 16.f ? 16 : static_cast<int>(v + 0.5f)); }
    bool  LegSetLogOn()         { return g_tune.legSetLog > 1.5f || (g_tune.legSetLog > 0.5f && g_tune.logVerbose > 0.5f); }

    bool  WcBodyOn()            { return g_tune.wcBody > 0.5f; }
    int   WcBodyBuildsPerFrame(){ const float v = g_tune.wcBodyBuildsPerFrame;
                                  return !(v > 1.f) ? 1 : (v > 16.f ? 16 : static_cast<int>(v + 0.5f)); }
    bool  WcBodyLogOn()         { return g_tune.wcBodyLog > 1.5f || (g_tune.wcBodyLog > 0.5f && g_tune.logVerbose > 0.5f); }
    float WcBodyScale()         { const float v = g_tune.wcBodyScale;      return !(v == v) ? 1.f : (v < 0.2f ? 0.2f : (v > 2.f ? 2.f : v)); }
    bool  WcBodyKeepOffsetOn()  { return g_tune.wcBodyKeepOffset > 0.5f; }
    bool  WcBuildingEarlyOn()   { return g_tune.wcBuildingEarly > 0.5f; }
    bool  WcHeadThirdOn()       { return g_tune.wcHeadThird > 0.5f; }

    float WcChestProudU()       { const float v = g_tune.wcChestProudU;    return !(v == v) ? 0.f : (v < 0.f ? -1.f : (v > 3.f ? 3.f : v)); }
    bool  WcChestRideOn()       { return g_tune.wcChestRide > 0.5f; }
    bool  WcNeckOn()            { return g_tune.wcNeck > 0.5f; }
    int   WcWornLevel()         { const float v = g_tune.wcWorn;           return !(v > 0.5f) ? 0 : (v > 3.5f ? 4 : (v > 2.5f ? 3 : (v > 1.5f ? 2 : 1))); }
    float WcWornReachU()        { const float v = g_tune.wcWornReachU;     return !(v == v) ? 4.f : (v < 0.f ? 0.f : (v > 8.f ? 8.f : v)); }

    static bool PcwGateOpen()   { return !UserSettings::PcwOff() && (PcwCheck::g_open.load(std::memory_order_relaxed) || PcwRule::KeyOff(g_tune.pcwCheck)); }
    bool  RigWorldOn()          { return g_tune.rigWorld > 0.5f && PcwGateOpen(); }
    bool  RigWorldAsked()       { return g_tune.rigWorld > 0.5f && !UserSettings::PcwOff(); }
    bool  RigWorldLogOn()       { return g_tune.rigWorldLog > 1.5f || (g_tune.rigWorldLog > 0.5f && g_tune.logVerbose > 0.5f); }
    int   RigWorldBuildsPerFrame(){ const float v = g_tune.rigWorldBuildsPerFrame;
                                  return !(v > 1.f) ? 1 : (v > 8.f ? 8 : static_cast<int>(v + 0.5f)); }
    bool  RigWorldFloorOn()     { return g_tune.rigWorldFloor > 0.5f; }
    bool  RigWorldPlayerSetOn() { return g_tune.rigWorldPlayerSet > 0.5f; }
    bool  RigWorldArmsOn()      { return g_tune.rigWorldArms > 0.5f; }
    bool  RigWorldHeadOn()      { return g_tune.rigWorldHead > 0.5f; }
    bool  RigWorldLegsOn()      { return g_tune.rigWorldLegs > 0.5f; }
    int   RigWorldLimbPoseMode(){ const float v = g_tune.rigWorldLimbPose;
                                  return !(v > 0.5f) ? 0 : (v > 1.5f ? 2 : 1); }
    float RigWorldOffsetBlendS(){ const float v = g_tune.rigWorldOffsetBlendS; return v > 0.f && std::isfinite(v) ? v : 0.f; }
    bool  RigWorldBreastOn()    { return g_tune.rigWorldBreast > 0.5f; }

    bool  RigWorldPlaceAtRestOn(){ return g_tune.rigWorldPlaceAtRest > 0.5f; }
    float RigWorldJumpU()       { const float v = g_tune.rigWorldJumpU;       return v >= 0.f ? v : -1.f; }
    float RigWorldJumpPlayerU() { const float v = g_tune.rigWorldJumpPlayerU; return v >= 0.f ? v : -1.f; }
    bool  RigWorldFloorDownOn() { return g_tune.rigWorldFloorDown > 0.5f; }
    bool  RigWorldFloorDeepOn() { return g_tune.rigWorldFloorDeep > 0.5f; }
    bool  RigWorldFloorUnderHerOn() { return g_tune.rigWorldFloorUnderHer > 0.5f; }
    bool  RigWorldFloorFromLimbsOn() { return g_tune.rigWorldFloorFromLimbs > 0.5f; }
    bool  PcwSplitLogOn()       { return g_tune.pcwSplitLog > 0.5f; }
    bool  RigWorldLimbsFromPassOn() { return g_tune.rigWorldLimbsFromPass > 0.5f; }
    int   RigWorldRoomShareLevel() { return g_tune.rigWorldRoomShare > 0.5f ? 1 : 0; }
    int   EquipZoneRuleLevel()  { const float v = g_tune.equipZoneRule; return !(v == v) ? 1 : (v > 0.5f ? 1 : 0); }
    float EquipVerifyEarlyS()   { const float v = g_tune.equipVerifyEarlyS; return (v > 0.f && v < 1.2f) ? v : 0.f; }
    float HandoverDelayS()      { const float v = g_tune.handoverDelayS; return v > 0.f ? v : 0.f; }
    int   WcHipFitLevel()       { return g_tune.wcHipFit > 1.5f ? 2 : g_tune.wcHipFit > 0.5f ? 1 : 0; }
    float WcHipFitOutU()        { const float v = g_tune.wcHipFitOutU; return !(v == v) ? 0.3f : (v > 0.f ? v : 0.f); }
    bool  WcButtFitWorkerOn()   { return g_tune.wcButtFitWorker > 0.5f; }
    bool  WcWornRigUnderOn()    { return g_tune.wcWornRigUnder > 0.5f; }
    bool  WcWornBeltBandOn()    { return g_tune.wcWornBeltBand > 0.5f; }
    float WcWornBeltBandU()     { const float v = g_tune.wcWornBeltBandU; return !(v == v) ? 8.f : (v > 0.f ? v : 0.f); }
    int   RwTagBLevel()         { const float v = g_tune.rwTagB; return !(v > 0.5f) ? 0 : (v > 1.5f ? 2 : 1); }
    bool  RwHugVoteOn()         { return g_tune.rwHugVote > 0.5f; }
    bool  RwHugRowsOn()         { return g_tune.rwHugRows > 0.5f; }
    int   RwHugRowsFitLevel()   { const float v = g_tune.rwHugRowsFit; return v > 2.5f ? 3 : (v > 1.5f ? 2 : (v > 0.5f ? 1 : 0)); }
    int   RwHugFitStyle()       { const float v = g_tune.rwHugFitStyle; return v > 1.5f ? 2 : (v > 0.5f ? 1 : 0); }
    bool  ApiChokeEnabled()     { return !(g_tune.apiChoke <= 0.5f); }
    int   RwHugRowsDevPreset()  { const float v = g_tune.rwHugRowsDev; return (v > 0.5f && v < 10.5f) ? static_cast<int>(v + 0.5f) : 0; }
    bool  WpnTagSplitOn()       { return g_tune.wpnTagSplit > 0.5f; }
    float WpnTagHookFrac()      { const float v = g_tune.wpnTagHookFrac; return !(v == v) ? 0.3f : (v < 0.05f ? 0.05f : (v > 0.9f ? 0.9f : v)); }
    bool  HandoverWhileHeldOn() { const float v = g_tune.handoverWhileHeld; return !(v == v) || v > 0.5f; }
    int   RipDeferFrames()      { const float v = g_tune.ripDeferFrames; return !(v >= 1.f) ? 0 : static_cast<int>(v < 1.0e6f ? v : 1.0e6f); }
    int   EquipMeshClassLevel() { const float v = g_tune.equipMeshClass; return !(v > 0.5f) ? 0 : (v > 1.5f ? 2 : 1); }
    float EquipMeshPlugMaxR()   { const float v = g_tune.equipMeshPlugMaxR; return !(v == v) ? 8.f : (v > 0.f ? v : 0.f); }
    float SbNipRodS()           { const float v = g_tune.sbNipRod; return v > 0.f ? (v < 0.05f ? 0.05f : (v > 0.9f ? 0.9f : v)) : 0.f; }
    int   SbNipRodJoint()       { const float v = g_tune.sbNipRodJoint; return !(v > 0.5f) ? 0 : (v > 1.5f ? 2 : 1); }
    float SbNipRodCone()        { const float v = g_tune.sbNipRodCone; return !(v == v) ? 0.35f : (v < 0.01f ? 0.01f : (v > 1.5f ? 1.5f : v)); }
    float SbNipRodTau()         { const float v = g_tune.sbNipRodTau; return !(v == v) ? 1.f : (v < 0.f ? 0.f : (v > 1.f ? 1.f : v)); }
    float SbNipRodSoft()        { const float v = g_tune.sbNipRodSoft; return !(v == v) ? 1.f : (v < 0.01f ? 0.01f : (v > 1.f ? 1.f : v)); }
    bool  LmDiskPreReadAllOn()  { return g_tune.lmDiskPreReadAll > 0.5f; }
    bool  SbFitGridOn()         { return g_tune.sbFitGrid > 0.5f; }
    bool  WcHipTopRuleOn()      { return g_tune.wcHipTopRule > 0.5f; }
    float WcHipBuryScale()      { const float v = g_tune.wcHipBuryScale; return !(v > 0.f) ? 0.25f : (v > 1.f ? 1.f : v); }
    bool  SbFitWorkerOn()       { return g_tune.sbFitWorker > 0.5f; }
    float SbFitWorkerPing()     { const float v = g_tune.sbFitWorkerPing; return !(v == v) ? 0.f : v; }
    bool  HbModelOn()           { return g_tune.hbModel > 0.5f; }

    float HbBlockerPullU()      { const float v = g_tune.hbBlockerPullU; return std::isfinite(v) ? v : 0.f; }
    float HbBlockerPullNow()    { return HbModelOn() ? HbBlockerPullU() : 0.f; }
    int   RigWorldTestMode()    { const float v = g_tune.rigWorldTest;     return !(v > 0.5f) ? 0 : (v > 1.5f ? 2 : 1); }
    bool  RigWorldTestHandsOn() { return g_tune.rigWorldTestHands > 0.5f; }
    int   RigWorldTestStrands() { const float v = g_tune.rigWorldTestStrands;
                                  return !(v > 1.f) ? 1 : (v > 32.f ? 32 : static_cast<int>(v + 0.5f)); }
    int   RigWorldTestLinks()   { const float v = g_tune.rigWorldTestLinks;
                                  return !(v > 2.f) ? 2 : (v > 24.f ? 24 : static_cast<int>(v + 0.5f)); }
    float RigWorldTestMassKg()  { const float v = g_tune.rigWorldTestMassKg;
                                  return !(v == v) ? 0.02f : (v < 0.005f ? 0.005f : (v > 1.f ? 1.f : v)); }
    int   RigWorldTestFreezeMode(){ const float v = g_tune.rigWorldTestFreeze;
                                  return !(v > 0.5f) ? 0 : (v > 2.5f ? 3 : (v > 1.5f ? 2 : 1)); }
    int   RigWorldTestBodyMode(){ return g_tune.rigWorldTestBody > 0.5f ? 1 : 0; }
    float RigWorldTestFloorLiftU(){ const float v = g_tune.rigWorldTestFloorLiftU;
                                  return !(v > 0.f) ? 0.f : (v > 2000.f ? 2000.f : v); }

    bool  PcwOverlapLogOn()     { return g_tune.pcwOverlapLog > 0.5f; }
    bool  PcwDealByCostOn()     { return g_tune.pcwDealByCost > 0.5f; }
    float RigWorldRoomFloorRecastU() { const float v = g_tune.rigWorldRoomFloorRecastU; return v > 0.f ? v : 0.f; }
    bool  PcwWorkerCcdOn()      { return g_tune.pcwWorkerCcd > 0.5f; }
    bool  PcwWorkDriveOn()      { return g_tune.pcwWorkDrive > 0.5f; }
    bool  RigWorldRoomWorkerOn() { return g_tune.rigWorldRoomWorker > 0.5f; }
    bool  RwPreStepLiveOn()     { return g_tune.rwPreStepLive > 0.5f; }
    bool  RwPostStepLiveOn()    { return g_tune.rwPostStepLive > 0.5f; }
    int   RigWorldTestPostMode(){ const float v = g_tune.rigWorldTestPost;
                                  return !(v > 0.5f) || !TestSeq::Running() ? 0 : (v > 1.5f ? 2 : 1); }

    std::uint32_t WcHipTagBBits() { const float v = g_tune.wcHipTagB; return !(v > 0.f) ? 0u : (v >= 65535.f ? 65535u : static_cast<std::uint32_t>(v + 0.5f)); }
    bool  RigWorldRoomFloorRayProbeOn() { return g_tune.rigWorldRoomFloorRayProbe > 0.5f; }
    bool  PcwLeanOn()           { return g_tune.pcwLean > 0.5f; }

    int   PcwLeanMask()         { const float v = g_tune.pcwLeanMask; return std::isnan(v) ? 127 : (!(v > 0.f) ? 0 : (v >= 127.f ? 127 : static_cast<int>(v + 0.5f))); }
    bool  RigWorldRoomStuckPerWorldOn() { return g_tune.rigWorldRoomStuckPerWorld > 0.5f; }

    int   PcwSeatLog()          { const float v = g_tune.pcwSeatLog; return !(v >= 0.5f) ? 0 : (v >= 1.5f ? 2 : 1); }
    int   PcwSeatSpinUs()       { const float v = g_tune.pcwSeatSpinUs; return !(v > 0.f) ? 0 : (v >= 20000.f ? 20000 : static_cast<int>(v + 0.5f)); }
    bool  PcwSeatRoomOn()       { return g_tune.pcwSeatRoom > 0.5f; }

    bool  RigWorldIdleDryOn()   { return g_tune.rigWorldIdleDry > 0.5f; }
    bool  RigWorldLogSpreadOn() { return g_tune.rigWorldLogSpread > 0.5f; }

    bool  SbOwnSkinCensusOn()   { return g_tune.sbOwnSkinCensus > 0.5f; }

    int   SbOwnSkinLevel()      { const float v = g_tune.sbOwnSkin; return !(v >= 0.5f) ? 0 : (v < 1.5f ? 1 : 2); }
    bool  SbOwnSkinFollowOn()   { return g_tune.sbOwnSkinFollow > 0.5f; }
    bool  SbOwnSkinButtOn()     { return g_tune.sbOwnSkinButt > 0.5f; }
    bool  HeelFixPairedOn()     { return !(g_tune.heelFixPaired <= 0.5f); }
    bool  EyeShutOn()           { return !(g_tune.eyeShut <= 0.5f); }

    bool  ApiWordOn()           { return !(g_tune.apiWord <= 0.5f); }
    float ApiWordBarU(int a_group)
    {
        float v = 0.f;
        switch (a_group) {
        case TouchWordRule::kGHead:     v = g_tune.apiWordHeadU;     break;
        case TouchWordRule::kGChest:    v = g_tune.apiWordChestU;    break;
        case TouchWordRule::kGTrunk:    v = g_tune.apiWordTrunkU;    break;
        case TouchWordRule::kGOpening:  v = g_tune.apiWordOpeningU;  break;
        case TouchWordRule::kGBreast:   v = g_tune.apiWordBreastU;   break;
        case TouchWordRule::kGButt:     v = g_tune.apiWordButtU;     break;
        case TouchWordRule::kGThigh:    v = g_tune.apiWordThighU;    break;
        case TouchWordRule::kGUpperArm: v = g_tune.apiWordUpperArmU; break;
        case TouchWordRule::kGCalf:     v = g_tune.apiWordCalfU;     break;
        case TouchWordRule::kGForearm:  v = g_tune.apiWordForearmU;  break;
        case TouchWordRule::kGFoot:     v = g_tune.apiWordFootU;     break;
        case TouchWordRule::kGHand:     v = g_tune.apiWordHandU;     break;
        case TouchWordRule::kGEye:      return ApiWordEyeU();
        default:                        return 0.f;
        }
        return TouchWordRule::Knob(v, 0.05f, 50.f, TouchWordRule::kGentleU[a_group]);
    }
    float ApiWordFirmX()        { return TouchWordRule::Knob(g_tune.apiWordFirmX, 1.f, 20.f, TouchWordRule::kFirmX); }
    float ApiWordGentleS()      { return TouchWordRule::Knob(g_tune.apiWordGentleS, 0.f, 10.f, TouchWordRule::kGentleS); }
    float ApiWordJumpU()        { return TouchWordRule::Knob(g_tune.apiWordJumpU, 1.f, 1000.f, TouchWordRule::kJumpU); }

    float ApiWordFirmU(int a_group)
    {
        float v = 0.f;
        switch (a_group) {
        case TouchWordRule::kGHead:     v = g_tune.apiWordHeadFirmU;     break;
        case TouchWordRule::kGChest:    v = g_tune.apiWordChestFirmU;    break;
        case TouchWordRule::kGTrunk:    v = g_tune.apiWordTrunkFirmU;    break;
        case TouchWordRule::kGOpening:  v = g_tune.apiWordOpeningFirmU;  break;
        case TouchWordRule::kGBreast:   v = g_tune.apiWordBreastFirmU;   break;
        case TouchWordRule::kGButt:     v = g_tune.apiWordButtFirmU;     break;
        case TouchWordRule::kGThigh:    v = g_tune.apiWordThighFirmU;    break;
        case TouchWordRule::kGUpperArm: v = g_tune.apiWordUpperArmFirmU; break;
        case TouchWordRule::kGCalf:     v = g_tune.apiWordCalfFirmU;     break;
        case TouchWordRule::kGForearm:  v = g_tune.apiWordForearmFirmU;  break;
        case TouchWordRule::kGFoot:     v = g_tune.apiWordFootFirmU;     break;
        case TouchWordRule::kGHand:     v = g_tune.apiWordHandFirmU;     break;
        case TouchWordRule::kGEye:      return ApiWordEyeU();
        default:                        return std::numeric_limits<float>::quiet_NaN();
        }
        return TouchWordRule::FirmKnob(v, 0.05f, 200.f);
    }
    float ApiWordEyeU()
    {
        const float v = g_tune.apiWordEyeU;
        if (!std::isfinite(v)) return TouchWordRule::kEyeU;
        if (!(v > 0.f)) return 0.f;
        return v < 0.05f ? 0.05f : (v > 50.f ? 50.f : v);
    }
    bool  ApiWordRunCarryOn()   { return !(g_tune.apiWordRunCarry <= 0.5f); }
    bool  ApiWordTapGentleOn()  { return !(g_tune.apiWordTapGentle <= 0.5f); }
    bool  ApiWordSwingOn()      { return !(g_tune.apiWordSwing <= 0.5f); }
    float ApiWordSwingU()       { return TouchWordRule::Knob(g_tune.apiWordSwingU, 0.05f, 50.f, TouchWordRule::kSwingU); }
    float ApiWordSwingFirmU()   { return TouchWordRule::Knob(g_tune.apiWordSwingFirmU, 0.05f, 200.f, TouchWordRule::kSwingFirmU); }
    float ApiWordDentFirmU()
    {
        const float v = g_tune.apiWordDentFirmU;
        if (!std::isfinite(v)) return TouchWordRule::kDentFirmU;
        if (!(v > 0.f)) return 0.f;
        return v < 0.05f ? 0.05f : (v > 200.f ? 200.f : v);
    }
    bool  ApiWordPushFirmOn()   { return !(g_tune.apiWordPushFirm <= 0.5f); }
    bool  ApiWordFurnitureOn()  { return !(g_tune.apiWordFurniture <= 0.5f); }
    bool  ApiMouthByStageOn()   { return !(g_tune.apiMouthByStage <= 0.5f); }
    bool  ApiRawGraceOn()       { return !(g_tune.apiRawGrace <= 0.5f); }
    bool  ApiGrabHeldNodeOn()   { return g_tune.apiGrabHeldNode > 0.5f; }
    bool  EquipUndressMarkOn()  { return !(g_tune.equipUndressMark <= 0.5f); }

    bool  HpGenRestFromFileOn() { return !(g_tune.hpGenRestFromFile <= 0.5f); }
    float HtWaterFloatAlive()
    {
        const float v = g_tune.htWaterFloatAlive;
        if (!std::isfinite(v)) return 1.f;
        return v > 0.f ? v : 0.f;
    }

    float HtWaterLift()
    {
        const float v = g_tune.htWaterLift;
        if (!std::isfinite(v)) return 1.f;
        return v > 0.f ? (v < 1.f ? v : 1.f) : 0.f;
    }
    bool  HeelFixDownOn()       { return !(g_tune.heelFixDown <= 0.5f); }
    bool  SbLayoutOn()          { return g_tune.sbLayout > 0.5f; }

    int   SbOwnSkinAllLevel()   { const float v = g_tune.sbOwnSkinAll; return !(v >= 0.5f) ? 0 : (v < 1.5f ? 1 : 2); }
    bool  SbOwnSkinFollowPlayerOn() { return !(g_tune.sbOwnSkinFollowPlayer <= 0.5f); }

    int   SbOwnLipsLevel()      { const float v = g_tune.sbOwnLips; return std::isnan(v) ? 2 : (!(v >= 0.5f) ? 0 : (v < 1.5f ? 1 : 2)); }
    float LipRiseMs()           { const float v = g_tune.lipRiseMs; return v >= 0.f ? v : 0.f; }
    float LipFallMs()           { const float v = g_tune.lipFallMs; return v >= 0.f ? v : 0.f; }
    float LipMorphShare()       { const float v = g_tune.lipMorphShare; return !(v >= 0.f) ? 0.f : (v > 1.f ? 1.f : v); }
    float LipMorphDepthU()      { const float v = g_tune.lipMorphDepthU; return std::isfinite(v) ? v : 0.3f; }

    bool  LipCapsV2On()         { return !(g_tune.lipCapsV2 <= 0.5f); }
    bool  LipPushV2On()         { return g_tune.lipPushV2 > 0.5f; }
    float LipFwdShare()         { const float v = g_tune.lipFwdShare; return v >= 0.f ? v : 0.f; }
    float LipNeighbourK()       { const float v = g_tune.lipNeighbourK; return !(v >= 0.f) ? 0.f : (v > 1.f ? 1.f : v); }
    bool  LipApproachOn()       { return g_tune.lipApproach > 0.5f; }
    float LipApproachOpen()     { const float v = g_tune.lipApproachOpen; return !(v >= 0.f) ? 0.f : (v > 1.f ? 1.f : v); }
    float LipApproachFarU()     { const float v = g_tune.lipApproachFarU; return std::isfinite(v) ? v : 3.f; }
    float LipApproachNearU()    { const float v = g_tune.lipApproachNearU; return std::isfinite(v) ? v : 0.6f; }
    bool  LipCapsFollowMorphOn() { return !(g_tune.lipCapsFollowMorph <= 0.5f); }
    bool  LipTalkYieldOn()      { return !(g_tune.lipTalkYield <= 0.5f); }

    bool  LipCapsV3On()         { return !(g_tune.lipCapsV3 <= 0.5f); }
    bool  LipPushV3On()         { return !(g_tune.lipPushV3 <= 0.5f); }
    float LipUpShare()          { const float v = g_tune.lipUpShare; return v >= 0.f ? v : 0.f; }
    float LipDownShare()        { const float v = g_tune.lipDownShare; return v >= 0.f ? v : 0.f; }
    float LipMorphHold()        { const float v = g_tune.lipMorphHold; return !(v >= 0.f) ? 0.f : (v > 1.f ? 1.f : v); }

    bool  LipCapsV4On()         { return !(g_tune.lipCapsV4 <= 0.5f); }
    bool  LipDirV4On()          { return !(g_tune.lipDirV4 <= 0.5f); }
    bool  LipShareV4On()        { return !(g_tune.lipShareV4 <= 0.5f); }
    float LipShareK()           { const float v = g_tune.lipShareK; return !(v >= 0.f) ? 0.f : (v > 1.f ? 1.f : v); }
    bool  LipMouthSensorOn()    { return !(g_tune.lipMouthSensor <= 0.5f); }
    float LipPartStartU()       { const float v = g_tune.lipPartStartU; return std::isnan(v) ? 0.15f : (v >= 0.f ? v : 0.f); }
    float LipPartFullU()        { const float v = g_tune.lipPartFullU; return std::isnan(v) ? 0.6f : (v >= 0.f ? v : 0.f); }
    float MouthTeethAah()       { const float v = g_tune.mouthTeethAah; return std::isnan(v) ? 1.f : (!(v >= 0.f) ? 0.f : (v > 1.f ? 1.f : v)); }
    float LipSensorNearU()      { const float v = g_tune.lipSensorNearU; return v >= 0.f ? v : 0.f; }

    bool  LipTouchFollowOn()    { return !(g_tune.lipTouchFollow <= 0.5f); }
    bool  LipTeethFirstOn()     { return !(g_tune.lipTeethFirst <= 0.5f); }
    bool  LipSlideDirOn()       { return !(g_tune.lipSlideDir <= 0.5f); }
    bool  LipCornerMapOn()      { return !(g_tune.lipCornerMap <= 0.5f); }

    bool  LipCornerRideOn()     { return g_tune.lipCornerRide > 0.5f; }
    float LipCornerDirDeg()     { const float v = g_tune.lipCornerDirDeg; return v > 0.f ? v : 0.f; }
    float LipCornerShare()      { const float v = g_tune.lipCornerShare; return std::isnan(v) ? 1.f : (v > 0.f ? v : 0.f); }
    bool  LipCornerPairOn()     { return g_tune.lipCornerPair > 0.5f; }
    bool  LipCornerLogOn()      { return g_tune.lipCornerLog > 0.5f; }
    bool  LipCornerAlongSkinOn() { return !(g_tune.lipCornerAlongSkin <= 0.5f); }
    bool  LipCornerFadePastOn() { return !(g_tune.lipCornerFadePast <= 0.5f); }

    bool  LipOpenGradedOn()     { return !(g_tune.lipOpenGraded <= 0.5f); }
    float LipOpenHalfU()        { const float v = g_tune.lipOpenHalfU; return !std::isfinite(v) ? 0.15f : (v >= 0.f ? v : 0.f); }
    float LipOpenFullU()        { const float v = g_tune.lipOpenFullU; return !std::isfinite(v) ? 0.6f : (v >= 0.f ? v : 0.f); }
    bool  LipCornerOShapeOn()   { return !(g_tune.lipCornerOShape <= 0.5f); }
    float LipOUpNextU()         { const float v = g_tune.lipOUpNextU; return !std::isfinite(v) ? 0.38f : (v >= 0.f ? v : 0.f); }
    float LipOUpEdgeU()         { const float v = g_tune.lipOUpEdgeU; return !std::isfinite(v) ? 1.1f : (v >= 0.f ? v : 0.f); }
    float LipODnNextU()         { const float v = g_tune.lipODnNextU; return !std::isfinite(v) ? 1.17f : (v >= 0.f ? v : 0.f); }
    float LipODnEdgeU()         { const float v = g_tune.lipODnEdgeU; return !std::isfinite(v) ? 0.6f : (v >= 0.f ? v : 0.f); }
    float LipCornerFadePastU()  { const float v = g_tune.lipCornerFadePastU; return std::isfinite(v) ? v : 3.f; }
    int   LipCornerFadeWide()   { const float v = LipCornerFadePastU(); return v >= 2.5f ? 3 : (v >= 1.5f ? 2 : (v >= 0.65f ? 1 : 0)); }

    float LipOSideInU()         { const float v = g_tune.lipOSideInU; return std::isfinite(v) ? v : 0.6f; }
    bool  LipTalkEngineOn()     { return !(g_tune.lipTalkEngine <= 0.5f); }
    int   MouthReassertMode()   { const float v = g_tune.mouthReassert; return std::isnan(v) ? 1 : (v >= 1.5f ? 2 : (v > 0.5f ? 1 : 0)); }

    bool  EyeTouchOn()          { return !(g_tune.eyeTouch <= 0.5f); }
    int   EyeProbeMode()        { return g_tune.eyeProbe >= 1.5f ? 2 : 1; }
    float EyeTouchU()           { const float v = g_tune.eyeTouchU; return std::isfinite(v) ? v : 0.f; }
    float EyeExitU()            { const float v = g_tune.eyeExitU; return std::isfinite(v) ? v : 0.5f; }
    float EyeCloseRate()        { const float v = g_tune.eyeCloseRate; return (std::isfinite(v) && v > 0.f) ? v : 25.f; }
    float EyeOpenRate()         { const float v = g_tune.eyeOpenRate; return (std::isfinite(v) && v > 0.f) ? v : 3.f; }
    float EyeOutU()             { const float v = g_tune.eyeOutU; return std::isfinite(v) ? v : 0.3f; }
    float EyeSensorR()          { const float v = g_tune.eyeSensorR; return !std::isfinite(v) ? 0.8f : (v >= 0.f ? v : 0.f); }
    float EyeHalfW()            { const float v = g_tune.eyeHalfW; return !std::isfinite(v) ? 0.7f : (v >= 0.f ? v : 0.f); }
    float EyeDx()               { const float v = g_tune.eyeDx; return std::isfinite(v) ? v : 0.3f; }
    float EyeDy()               { const float v = g_tune.eyeDy; return std::isfinite(v) ? v : 0.f; }
    float EyeDz()               { const float v = g_tune.eyeDz; return std::isfinite(v) ? v : 0.f; }
    bool  EyeSwapLROn()         { return g_tune.eyeSwapLR > 0.5f; }
    bool  EyeLogOn()            { return g_tune.eyeLog > 0.5f; }

    bool  WcHipRideOn()         { return !(g_tune.wcHipRide <= 0.5f); }
    float WcHipRideTopW()       { const float v = g_tune.wcHipRideTopW; return std::isfinite(v) ? v : 0.f; }
    float WcHipRideLowW()       { const float v = g_tune.wcHipRideLowW; return std::isfinite(v) ? v : 1.f; }
    bool  WcHipTopByNameOn()    { return g_tune.wcHipTopByName > 0.5f; }

    float MouthEnterCornerU()   { const float v = g_tune.mouthEnterCornerU; return std::isfinite(v) ? v : 0.47f; }

    bool  WcFitKeepLastOn()     { return !(g_tune.wcFitKeepLast <= 0.5f); }

    bool  GenBendPlayerFrameOn()   { return !(g_tune.genBendPlayerFrame <= 0.5f); }
    bool  GenBendPlayerLiveLvlOn() { return !(g_tune.genBendPlayerLiveLvl <= 0.5f); }
    bool  TuneFramePollOn()        { return !(g_tune.tuneFramePoll <= 0.5f); }

    bool  PlanckPassengerLogOn()   { return !(g_tune.planckPassengerLog <= 0.5f); }
    bool  HeelNodeLogOn()          { return !(g_tune.heelNodeLog <= 0.5f); }
    bool  PlanckPickupOn()         { return g_tune.planckPickup > 0.5f; }
    bool  FloorDrivenOnlyOn()      { return g_tune.floorDrivenOnly > 0.5f; }
    int   PassengerHandsOffLevel() { const float v = g_tune.passengerHandsOff; return !std::isfinite(v) ? 2 : (v >= 1.5f ? 2 : (v > 0.5f ? 1 : 0)); }
    bool  PassengerHandsOffOn()    { return PassengerHandsOffLevel() > 0; }

    int   PlanckSpinResetLevel()   { const float v = g_tune.planckSpinReset; return !std::isfinite(v) ? 2 : (v >= 1.5f ? 2 : (v > 0.5f ? 1 : 0)); }
    bool  PcwTenantDriftLogOn() { return !(g_tune.pcwTenantDriftLog <= 0.5f); }

    int   ScanStepsCount()      { const float v = g_tune.scanSteps; return !(v >= 0.5f) ? 5 : (v >= 60.f ? 60 : static_cast<int>(v + 0.5f)); }

    bool  ApiChokeNotifyOn()    { return !(g_tune.apiChokeNotify <= 0.5f); }
    bool  EyeMfgInstantOn()     { return !(g_tune.eyeMfgInstant <= 0.5f); }

    int   LipCornerWallMode()   { const float v = g_tune.lipCornerWall; return !std::isfinite(v) ? 3 : (v >= 2.5f ? 3 : (v >= 1.5f ? 2 : (v > 0.5f ? 1 : 0))); }

    bool  LipOwnTouchOn()       { return !(g_tune.lipOwnTouch <= 0.5f); }

    bool  LipRecOn()            { return g_tune.lipRec > 0.5f; }
    bool  MouthGateOn()         { return !(g_tune.mouthGate <= 0.5f); }
    float MouthGateSizeU()      { const float v = g_tune.mouthGateSizeU; return std::isfinite(v) ? v : 10.f; }

    float PelvisFollowKnob()    { return g_tune.pelvisFollow; }

    bool  WcBreastFitOn()       { return !(g_tune.wcBreastFit <= 0.5f); }
    float WcBreastFitOutU()     { const float v = g_tune.wcBreastFitOutU; return !std::isfinite(v) ? 0.3f : (v < 0.f ? 0.f : v); }

    bool  WcButtFitCostOn()     { return !(g_tune.wcButtFitCost <= 0.5f); }
    float WcButtTopSpine()      { const float v = g_tune.wcButtTopSpine; return !std::isfinite(v) ? 0.45f : (v < 0.f ? 0.f : (v > 1.f ? 1.f : v)); }
    bool  WcHipFitCoverOn()     { return !(g_tune.wcHipFitCover <= 0.5f); }
    bool  WcSkinRowCoverOn()    { return !(g_tune.wcSkinRowCover <= 0.5f); }
    bool  WcBreastFitAsyncOn()  { return !(g_tune.wcBreastFitAsync <= 0.5f); }

    bool  WcEpFitOn()           { return !(g_tune.wcEpFit <= 0.5f); }
    float WcEpAvgU()            { const float v = g_tune.wcEpAvgU; return std::isfinite(v) ? v : 0.25f; }
    float WcEpTopU()            { const float v = g_tune.wcEpTopU; return !std::isfinite(v) ? 0.5f : (v < 0.f ? 0.f : v); }
    bool  WcEpRingGuardOn()     { return !(g_tune.wcEpRingGuard <= 0.5f); }
    bool  WcBreastFitMirrorOn() { return !(g_tune.wcBreastFitMirror <= 0.5f); }

    float BodyFollowThighTopKnob() { return g_tune.bodyFollowThighTop; }
    float BodyFollowWaistKnob()    { return g_tune.bodyFollowWaist; }
    float BodyFollowShoulderKnob() { return g_tune.bodyFollowShoulder; }

    bool  PushFaceGuardOn()   { return !(g_tune.pushFaceGuard <= 0.5f); }
    float PushFaceAngleDeg()  { const float v = g_tune.pushFaceAngle; return std::isfinite(v) ? v : 45.f; }
    bool  PushFaceHeldInOn()  { return !(g_tune.pushFaceHeldIn <= 0.5f); }
    float PushFaceFrontU()    { const float v = g_tune.pushFaceFrontU; return std::isfinite(v) ? v : 10.f; }
    bool  PcwWithMtpOn()        { return g_tune.pcwWithMtp > 0.5f; }
    bool  PivCacheOwnerOn()     { return !(g_tune.pivCacheOwner <= 0.5f); }

    bool  SbLayoutShellsOn()    { return !(g_tune.sbLayoutShells <= 0.5f); }
    bool  SbLayoutDepthDialsOn() { return !(g_tune.sbLayoutDepthDials <= 0.5f); }
    bool  SbMassLayBOn()         { return !(g_tune.sbMassLayB <= 0.5f); }
    bool  SbFirmNipSoftOn()      { return !(g_tune.sbFirmNipSoft <= 0.5f); }
    float SbLayoutSkinOut(int a_ring) {
        const float v = a_ring == 1 ? g_tune.sbLayoutSkinOutMid : a_ring == 2 ? g_tune.sbLayoutSkinOutTip : a_ring == 3 ? g_tune.sbLayoutSkinOutNip : g_tune.sbLayoutSkinOutBase;
        return std::isfinite(v) ? v : 0.f;
    }

    bool  RigWorldRoomBodyWinsOn() { return !(g_tune.rigWorldRoomBodyWins <= 0.5f); }
    float RigWorldRoomBodyWinsK()  { const float v = g_tune.rigWorldRoomBodyWinsK; return (v > 0.f) ? v : 2.f; }

    bool  PcwOneOn()            { return g_tune.pcwOne > 0.5f && PcwGateOpen(); }

    int   PcwOneLevelAsked()    { const float v = g_tune.pcwOne;           return !(v > 0.5f) || UserSettings::PcwOff() ? 0 : (v > 1.5f ? 2 : 1); }
    int   PcwOneLevel()         { const int n = PcwOneLevelAsked();         return n && PcwGateOpen() ? n : 0; }

    int   PcwOthersLevel()      { const float v = g_tune.pcwOthers;        return !(v > 0.5f) ? 0 : (v > 2.5f ? 3 : (v > 1.5f ? 2 : 1)); }

    int   PcwOthersSoftLevel()  { const float v = g_tune.pcwOthersSoft;    return !(v > 0.5f) ? 0 : (v > 2.5f ? 3 : (v > 1.5f ? 2 : 1)); }

    int   RigWorldRoomProbeLevel()  { const float v = g_tune.rigWorldRoomProbe; return !(v > 0.5f) ? 0 : (v > 1.5f ? 2 : 1); }
    float RigWorldRoomProbeRangeU() { const float v = g_tune.rigWorldRoomProbeRangeU; return !(v == v) ? 350.f : (v < 35.f ? 35.f : (v > 1400.f ? 1400.f : v)); }

    int   RigWorldRoomFactsLevel()  { const float v = g_tune.rigWorldRoomFacts; return !(v > 0.5f) ? 0 : 1; }

    int   RigWorldRoomPinLevel()    { const float v = g_tune.rigWorldRoomPin; return !(v > 0.5f) ? 0 : (v > 1.5f ? 2 : 1); }

    int   RigWorldRoomSelfTestRounds() { const float v = g_tune.rigWorldRoomSelfTest; return (v == v && v > -2.0e9f && v < 2.0e9f) ? static_cast<int>(v) : 0; }
    bool  RigWorldRoomQualityFixed() { return g_tune.rigWorldRoomQuality > 0.5f; }

    int   RigWorldRoomLevel() { const float v = g_tune.rigWorldRoom; return v > 2.5f ? 3 : (v > 1.5f ? 2 : (v > 0.5f ? 1 : 0)); }
    bool  RigWorldRoomFloorOn() { return g_tune.rigWorldRoomFloor > 0.5f; }
    float RigWorldRoomReachU() { const float v = g_tune.rigWorldRoomReachU; return !std::isfinite(v) ? 350.f : (v > 0.f ? v : 0.f); }
    bool  RigWorldRoomDoorHoldOn() { return g_tune.rigWorldRoomDoorHold > 0.5f; }
    bool  RigWorldRoomPlainProbeOn() { return g_tune.rigWorldRoomPlainProbe > 0.5f; }
    bool  RigWorldRoomFloorGroundOn() { return g_tune.rigWorldRoomFloorGround > 0.5f; }
    bool  RigWorldRoomOneWayOn() { return g_tune.rigWorldRoomOneWay > 0.5f; }
    bool  RigWorldRoomStuckOn() { return g_tune.rigWorldRoomStuck > 0.5f; }
    float RigWorldRoomStuckU()  { const float v = g_tune.rigWorldRoomStuckU; return (v >= 0.f) ? (v < 1000.f ? v : 1000.f) : 12.f; }
    bool  RigWorldRoomSphereOn() { return g_tune.rigWorldRoomSphere > 0.5f; }
    bool  RigWorldRoomStuckBornOn() { return g_tune.rigWorldRoomStuckBorn > 0.5f; }
    int   RigWorldRoomStuckBornLevel() {
        const float v = g_tune.rigWorldRoomStuckBorn;
        return v > 1.5f ? 2 : (v > 0.5f ? 1 : 0);
    }
    bool  RigWorldRoomStuckSideOn() { return g_tune.rigWorldRoomStuckSide > 0.5f; }

    int   RigWorldRoomSoftHoldMode() { const float v = g_tune.rigWorldRoomSoftHold; return !(v == v) ? 2 : (v > 1.5f ? 2 : (v > 0.5f ? 1 : 0)); }
    float RigWorldRoomSoftHoldU()    { const float v = g_tune.rigWorldRoomSoftHoldU; return (v >= 0.f) ? (v < 1000.f ? v : 1000.f) : 1.f; }
    float RigWorldRoomSoftHoldK()    { const float v = g_tune.rigWorldRoomSoftHoldK; return (v > 0.f) ? v : 2.f; }

    int   RigWorldRoomSoftHoldToi()  { return SoftToiRule::Setting(g_tune.rigWorldRoomSoftHoldToi); }

    int   RigWorldRoomEntry()        { return EntryRule::Setting(g_tune.rigWorldRoomEntry); }
    bool  RigWorldLandProbeOn() { return g_tune.rigWorldLandProbe > 0.5f; }
    bool  RigWorldLandPinOn()   { return g_tune.rigWorldLandPin > 0.5f; }
    bool  RigWorldFreeOwnOn()   { return g_tune.rigWorldFreeOwn > 0.5f; }
    bool  RigWorldTenantUnpinOn() { return g_tune.rigWorldTenantUnpin > 0.5f; }
    int   RigWorldLandLevel()   { const float v = g_tune.rigWorldLand; return v > 1.5f ? 2 : (v > 0.5f ? 1 : 0); }
    bool  RigWorldLandUnderOn() { return g_tune.rigWorldLandUnder > 0.5f; }
    bool  RigWorldRoomMoveProbeOn() { return g_tune.rigWorldRoomMoveProbe > 0.5f; }
    int   RigWorldRoomMoveLevel() { const float v = g_tune.rigWorldRoomMove; return v > 1.5f ? 2 : (v > 0.5f ? 1 : 0); }
    int   RigWorldPlayerBodyLevel() { const float v = g_tune.rigWorldPlayerBody; return v > 1.5f ? 2 : (v > 0.5f ? 1 : 0); }
    int   PcwCreaturesLevel()   { const float v = g_tune.pcwCreatures; return v > 1.5f ? 2 : (v > 0.5f ? 1 : 0); }
    bool  RigWorldFarParkOn()   { return g_tune.rigWorldFarPark > 0.5f; }
    bool  PcwBreastGameOn()     { return g_tune.pcwBreastGame > 0.5f || !PcwGateOpen(); }
    bool  PushStepLiftProbeOn() { return g_tune.pushStepLiftProbe > 0.5f; }
    int   SheathFitLevel()      { const float v = g_tune.sheathFit; return v > 2.5f ? 3 : (v > 1.5f ? 2 : (v > 0.5f ? 1 : 0)); }
    int   WpnPhysLevel()        { const float v = g_tune.wpnPhys; return v > 1.5f ? 2 : (v > 0.5f ? 1 : 0); }
    int   WpnBackLevel()        { const float v = g_tune.wpnBack; return v > 1.5f ? 2 : (v > 0.5f ? 1 : 0); }
    int   WpnHeldLevel()        { const float v = g_tune.wpnHeld; return v > 1.5f ? 2 : (v > 0.5f ? 1 : 0); }
    bool  WcWornAsyncOn()       { return g_tune.wcWornAsync > 0.5f; }
    bool  WcWornReuseOn()       { return g_tune.wcWornReuse > 0.5f; }
    bool  WcNeckPartOn()        { return g_tune.wcNeckPart > 0.5f; }
    bool  WcWornSkinOn()        { return g_tune.wcWornSkin > 0.5f; }
    float WcWornSinkW()         { const float v = g_tune.wcWornSinkW; return v > 0.f && std::isfinite(v) ? v : 4.f; }
    float HiggsMinPhysFps()     { const float v = g_tune.higgsMinPhysFps; return v > 0.f && std::isfinite(v) ? v : -1.f; }

    int   PhysStepsMode()       { const float v = g_tune.physSteps; return !(v >= 0.5f) ? 0 : 2; }
    float PhysStepsOneAboveFps(){ const float v = g_tune.physStepsOneAboveFps; return v > 0.f && std::isfinite(v) ? v : 0.f; }
    bool  PhysStepsCountFramesOn() { return !(g_tune.physStepsCountFrames < 0.5f); }
    float PhysStepsThreeBelowFps() { const float v = g_tune.physStepsThreeBelowFps; return std::isnan(v) ? 30.f : (!(v > 0.f) ? 0.f : (std::isfinite(v) ? v : 30.f)); }

    int   SpineWatchMode()      { const float v = g_tune.spineWatch; return !(v > 0.5f) ? 0 : (v > 2.5f ? 3 : (v > 1.5f ? 2 : 1)); }
    float SpineWatchHz()        { const float v = g_tune.spineWatchHz;     return v > 0.f && std::isfinite(v) ? v : 4.f; }
    float SpineWatchS()         { const float v = g_tune.spineWatchS;      return v > 0.f && std::isfinite(v) ? v : 20.f; }
    float SpineWatchRangeU()    { const float v = g_tune.spineWatchRangeU; return v > 0.f && std::isfinite(v) ? v : 700.f; }

    bool  CalibFurnSitStateOn()  { return g_tune.calibFurnSitState > 0.5f; }
    bool  PushIdleBreakOn()      { return g_tune.pushIdleBreak > 0.5f; }
    bool  PushIdleBreakDrawnOn() { return g_tune.pushIdleBreakDrawn > 0.5f; }
    int   PivLatchCheckMode()    { const float v = g_tune.pivLatchCheck; return v > 1.5f ? 2 : (v > 0.5f ? 1 : 0); }
    float PivLatchTolFrac()      { const float v = g_tune.pivLatchTolPct; return v > 0.f && std::isfinite(v) ? v / 100.f : 0.005f; }
    bool  PivLatchCleanOn()      { return g_tune.pivLatchClean > 0.5f; }
    float PivLatchCleanTol()     { const float v = g_tune.pivLatchCleanTol; return v > 0.f && std::isfinite(v) ? v : 0.0005f; }
    int   WcWornF6()             { return g_tune.wcWornF6 > 0.5f ? 1 : 0; }
    float WcWornGrooveU()        { const float v = g_tune.wcWornGrooveU; return v > 0.f && std::isfinite(v) ? v : 0.f; }

    bool  DressGateOn()          { return g_tune.dressGate > 0.5f; }
    float DressGateDropU()       { const float v = g_tune.dressGateDropU;       return (v >= 0.f && v <= 10.f) ? v : (v > 10.f ? 10.f : (v < 0.f ? 0.f : 8.0f)); }
    float DressGateDropLegacyU() { const float v = g_tune.dressGateDropLegacyU; return (v >= 0.f && v <= 10.f) ? v : (v > 10.f ? 10.f : (v < 0.f ? 0.f : 7.5f)); }
    bool  DressGateTouchOn()     { return !(g_tune.dressGateTouch < 0.5f); }
    int   PrivateShapesLevel()   { const float v = g_tune.privateShapes; return v > 1.5f ? 2 : (v > 0.5f ? 1 : 0); }
    bool  CloneScaleFixOn()      { return g_tune.cloneScaleFix > 0.5f; }
    bool  ShapeCensusOn()        { return g_tune.shapeCensus > 0.5f; }

    int   PjAirLevel()           { const float v = g_tune.pjAir; return v > 1.5f ? 2 : (v > 0.5f ? 1 : 0); }
    bool  PjAirLogOn()           { return g_tune.pjAirLog > 0.5f; }
    int   WcWornPlate()          { const float v = g_tune.wcWornPlate; return v > 1.5f ? 2 : (v > 0.5f ? 1 : (v == v ? 0 : 1)); }
    float WpnHz()               { const float v = g_tune.wpnHz; return v > 0.f && std::isfinite(v) ? v : 0.5f; }
    float WpnDamping()          { const float v = g_tune.wpnDamping; return v >= 0.f && std::isfinite(v) ? v : 0.5f; }
    float WpnConeRad()          { const float v = g_tune.wpnConeDeg; return (v >= 0.f && std::isfinite(v) ? (std::min)(v, 180.f) : 20.f) * 0.0174532925f; }
    float WpnTwistRad()         { const float v = g_tune.wpnTwistDeg; return (v >= 0.f && std::isfinite(v) ? (std::min)(v, 180.f) : 6.f) * 0.0174532925f; }
    float WpnMassKg(int cls)    {
        static constexpr float kDef[4] = { 2.f, 0.5f, 1.5f, 2.f };
        const int   c = cls < 0 || cls > 3 ? 0 : cls;
        const float v = c == 0 ? g_tune.wpnMassSword : (c == 1 ? g_tune.wpnMassDagger : (c == 2 ? g_tune.wpnMassAxe : g_tune.wpnMassMace));
        return v > 0.f && std::isfinite(v) ? v : kDef[c];
    }
    float WpnMassScbKg()        { const float v = g_tune.wpnMassScb; return v > 0.f && std::isfinite(v) ? v : 0.5f; }
    float WpnHiltRU()           { const float v = g_tune.wpnHiltR; return v > 0.f && std::isfinite(v) ? v : 1.4f; }
    bool  WpnOwnLegsOn()        { return !(g_tune.wpnOwnLegs <= 0.5f); }
    int   WpnOwnLegsLevel()     { const float v = g_tune.wpnOwnLegs; return !std::isfinite(v) ? 3 : (v >= 2.5f ? 3 : (v >= 1.5f ? 2 : (v >= 0.5f ? 1 : 0))); }
    bool  WpnSleepCbpcOn()      { return !(g_tune.wpnSleepCbpc <= 0.5f); }
    float WpnSleepU()           { const float v = g_tune.wpnSleepU; return v > 0.f && std::isfinite(v) ? v : 3500.f; }
    float WpnWakeU()            { const float v = g_tune.wpnWakeU; return v > 0.f && std::isfinite(v) ? v : 3150.f; }
    float WpnBoundRU(int cls)   {
        static constexpr float kDef[4] = { 1.6f, 1.5f, 2.1f, 2.1f };
        const int   c = cls < 0 || cls > 3 ? 0 : cls;
        const float v = c == 0 ? g_tune.wpnBoundRSword : (c == 1 ? g_tune.wpnBoundRDagger : (c == 2 ? g_tune.wpnBoundRAxe : g_tune.wpnBoundRMace));
        return v > 0.f && std::isfinite(v) ? v : kDef[c];
    }

    bool  HoldGuardOn()         { return g_tune.holdGuard > 0.5f &&
                                         (Ini::FeatureSetDontMoveGuard() || Restraint::GuardRequired()); }

    bool  HiggsTagFixOn()       { return g_tune.higgsTagFix > 0.5f; }
    float HiggsTagRestS()       { const float v = g_tune.higgsTagRestS; return !(v > 0.f) ? 0.f : (v > 30.f ? 30.f : v); }
    float HiggsTagRestU()       { const float v = g_tune.higgsTagRestU; return !(v > 1.f) ? 1.f : (v > 1000.f ? 1000.f : v); }
    bool  HiggsTagWhileHeldOn() { return g_tune.higgsTagWhileHeld > 0.5f; }
    float HoldGuardMode()       { const float v = g_tune.holdGuard;
                                  return (v >= 3.5f) ? 4.f : ((v >= 2.5f) ? 3.f : ((v >= 1.5f) ? 2.f : 1.f)); }
    bool  ReDriveEnabled()      { return g_tune.reDrive > 0.5f; }

    int ReDriveIndexOf(const char* nodeName)
    {
        if (!nodeName) return -1;
        static const char* kNodes[kReDriveBoneCount] = {
            "NPC COM [COM ]",        "NPC Spine [Spn0]",      "NPC Spine1 [Spn1]",     "NPC Spine2 [Spn2]",
            "NPC Neck [Neck]",       "NPC Head [Head]",
            "NPC R UpperArm [RUar]", "NPC R Forearm [RLar]",  "NPC R Hand [RHnd]",
            "NPC L UpperArm [LUar]", "NPC L Forearm [LLar]",  "NPC L Hand [LHnd]",
            "NPC R Thigh [RThg]",    "NPC R Calf [RClf]",     "NPC R Foot [Rft ]",
            "NPC L Thigh [LThg]",    "NPC L Calf [LClf]",     "NPC L Foot [Lft ]",
        };
        for (int i = 0; i < kReDriveBoneCount; ++i)
            if (std::strcmp(kNodes[i], nodeName) == 0) return i;
        return -1;
    }

    float ReDriveFor(const char* nodeName)
    {
        if (!nodeName) return 1.f;
        struct Row { const char* node; const float* knob; };
        static const Row kRows[] = {
            { "NPC COM [COM ]", &g_tune.reDriveCom },
            { "NPC Spine [Spn0]", &g_tune.reDriveSpine0 },
            { "NPC Spine1 [Spn1]", &g_tune.reDriveSpine1 },
            { "NPC Spine2 [Spn2]", &g_tune.reDriveSpine2 },
            { "NPC Neck [Neck]", &g_tune.reDriveNeck },
            { "NPC Head [Head]", &g_tune.reDriveHead },
            { "NPC R UpperArm [RUar]", &g_tune.reDriveUpperArmR },
            { "NPC R Forearm [RLar]", &g_tune.reDriveForearmR },
            { "NPC R Hand [RHnd]", &g_tune.reDriveHandR },
            { "NPC L UpperArm [LUar]", &g_tune.reDriveUpperArmL },
            { "NPC L Forearm [LLar]", &g_tune.reDriveForearmL },
            { "NPC L Hand [LHnd]", &g_tune.reDriveHandL },
            { "NPC R Thigh [RThg]", &g_tune.reDriveThighR },
            { "NPC R Calf [RClf]", &g_tune.reDriveCalfR },
            { "NPC R Foot [Rft ]", &g_tune.reDriveFootR },
            { "NPC L Thigh [LThg]", &g_tune.reDriveThighL },
            { "NPC L Calf [LClf]", &g_tune.reDriveCalfL },
            { "NPC L Foot [Lft ]", &g_tune.reDriveFootL },
        };
        for (const Row& r : kRows)
            if (std::strcmp(r.node, nodeName) == 0) return *r.knob;
        return 1.f;
    }
    bool  DivProbeEnabled()     { return g_tune.divProbe > 0.5f; }
    float DivProbeEveryN()      { return g_tune.divProbeEveryN; }
    float DivProbeGapU()        { return g_tune.divProbeGapU; }
    float DivProbeAlpha()       { return g_tune.divProbeAlpha; }
    float DivProbeHoldN()       { return g_tune.divProbeHoldN; }
    float DivProbePlayerU()     { return g_tune.divProbePlayerU; }
    float DivProbeReportS()     { return g_tune.divProbeReportS; }
    float SceneModeSel()        { return g_tune.sceneMode; }
    bool  BumperSceneOff()      { return g_tune.bumperSceneOff > 0.5f; }
    float BumperSceneExcite()   { return g_tune.bumperSceneExcite; }
    bool  PlanckLoosenOursOn()  { return g_tune.planckLoosenOurs > 0.5f; }
    float PlanckLoosenGlobal() { return g_tune.planckLoosenGlobal; }
    float PlanckGainHier()      { return g_tune.planckGainHier; }
    float PlanckGainVel()       { return g_tune.planckGainVel; }
    float PlanckGainPos()       { return g_tune.planckGainPos; }
    float PlanckSelfCollideNpc() { return g_tune.planckSelfCollideNpc; }
    float ArmProbe()            { return g_tune.armProbe; }
    float LegProbe()            { return g_tune.legProbe; }   // v25 the foot probe
    float DriveDamping()        { return g_tune.driveDamping; }
    float ForceKeyframe()       { return g_tune.forceKeyframe; }
    bool  TouchProbeHudOn()     { return g_tune.touchProbeHud > 0.5f; }
    float TouchProbeHudU()      { return g_tune.touchProbeHudU; }
    bool  DgHeadStripHairOn()   { return g_tune.dgHeadStripHair > 0.5f; }
    bool  GhostVizEnabled()     { return g_tune.ghostViz > 0.5f; }
    float GhostRangeU()         { return g_tune.ghostRangeU; }
    float GhostBreastPadU()     { return g_tune.ghostBreastPadU; }
    float GhostButtPadU()       { return g_tune.ghostButtPadU; }
    float MouthGhost(int i) {
        switch (i) {
        case 0: return g_tune.mouthGhostAX; case 1: return g_tune.mouthGhostAY;
        case 2: return g_tune.mouthGhostAZ; case 3: return g_tune.mouthGhostBX;
        case 4: return g_tune.mouthGhostBY; case 5: return g_tune.mouthGhostBZ;
        default: return g_tune.mouthGhostR;
        }
    }
    float MouthEnterU()         { return g_tune.mouthEnterU; }
    float MouthExitU()          { return g_tune.mouthExitU; }
    float MouthPhonemeIdx()     { return g_tune.mouthPhonemeIdx; }
    float MouthPhonemeMax()     { return g_tune.mouthPhonemeMax; }
    float MouthPhoneme2Idx()    { return g_tune.mouthPhoneme2Idx; }
    float MouthPhoneme2Max()    { return g_tune.mouthPhoneme2Max; }
    bool  MouthNeedFinger()     { return g_tune.mouthNeedFinger > 0.5f; }
    float MouthDeepChinU()      { return g_tune.mouthDeepChinU; }
    float MouthDeepPalU()       { return g_tune.mouthDeepPalU; }
    int   MouthThroatChild()    { return static_cast<int>(g_tune.mouthThroatChild + 0.5f); }
    float MouthThroatU()        { return g_tune.mouthThroatU; }
    int   MouthBeastChild(bool khajiit, int which)
    {
        const float* kha[5] = { &g_tune.mouthKhaE1, &g_tune.mouthKhaE2, &g_tune.mouthKhaE3,
                                &g_tune.mouthKhaC1, &g_tune.mouthKhaC2 };
        const float* arg[5] = { &g_tune.mouthArgE1, &g_tune.mouthArgE2, &g_tune.mouthArgE3,
                                &g_tune.mouthArgC1, &g_tune.mouthArgC2 };
        if (which < 0 || which > 4) return -1;
        return static_cast<int>(*(khajiit ? kha : arg)[which] + 0.5f);
    }
    float MouthBeastEnterU()    { return g_tune.mouthBeastEnterU; }
    float MouthRampIn()         { return g_tune.mouthRampIn; }
    float MouthRampOut()        { return g_tune.mouthRampOut; }
    float MouthFingerBox()      { return g_tune.mouthFingerBox; }
    bool  TouchProbeEnabled()   { return g_tune.touchProbe > 0.5f; }
    float TouchProbeRangeU()    { return g_tune.touchProbeRangeU; }

    // ── ORIFICE DRIVE (2026-08-19) ──────────────────────────────────────────────────────────
    // Every accessor clamps. The written value lands on a BONE, and a NaN there is a body bent
    // to infinity that no restore can undo (rest + NaN*dir = NaN, and NaN != rest forever), so
    // the `!(v > lo)` form is used deliberately — it catches NaN as well as under-range.
    static inline float OrifCl(float v, float lo, float hi) {
        if (!(v > lo)) return lo;            // NaN-safe: NaN fails every comparison
        return v > hi ? hi : v;
    }
    bool  OrificeEnabled()      { return g_tune.orificeEnable  > 0.5f; }
    bool  OrificeVaginal()      { return g_tune.orificeVaginal > 0.5f; }
    bool  OrificeAnal()         { return g_tune.orificeAnal    > 0.5f; }
    bool  OrificeOral()         { return g_tune.orificeOral    > 0.5f; }
    float OrificeGateTol()      { return OrifCl(g_tune.orificeGateTol,     0.f,  2.f); }
    float OrificeEaseHz()       { return OrifCl(g_tune.orificeEaseHz,      0.1f, 60.f); }
    float OrificeRadiusGain()   { return OrifCl(g_tune.orificeRadiusGain,  0.f,  1.f); }
    float OrificeRefRadU()      { return OrifCl(g_tune.orificeRefRadU,     0.1f, 20.f); }
    float OrificeFingerRadU()   { return OrifCl(g_tune.orificeFingerRadU,  0.f,  10.f); }
    float OrificeOpenMinU(int kind) {
        return OrifCl(kind == 1 ? g_tune.orificeAnalMinU : g_tune.orificeVagMinU, 0.f, 20.f);
    }
    float OrificeOpenMaxU(int kind) {
        // Max is floored at Min so an inverted pair can never produce a NEGATIVE gape (which
        // would pull the ring inward and read as a foreign write on the next frame).
        const float lo = OrificeOpenMinU(kind);
        return OrifCl(kind == 1 ? g_tune.orificeAnalMaxU : g_tune.orificeVagMaxU, lo, 20.f);
    }
    float OrificeRangeU()       { return OrifCl(g_tune.orificeRangeU,        1.f,  400.f); }
    float OrificeForeignHoldS() { return OrifCl(g_tune.orificeForeignHoldS,  0.1f, 30.f); }
    bool  OrificeLogEnabled()   { return g_tune.orificeLog > 0.5f; }
    float LmNeutLimbChord(int r) {
        if (r == 5) return g_tune.lmNeutLegChord;   // thighs
        if (r == 6) return g_tune.lmNeutArmChord;   // upperArms
        return 0.f;
    }
    float LmNeutLimbChordLegacy(int r) {
        if (r == 5) return g_tune.lmLegacyNeutLegChord;   // thighs
        if (r == 6) return g_tune.lmLegacyNeutArmChord;   // upperArms
        return 0.f;
    }
    float LmNeutLimbChordM(int r) {                 // MALE mirror (2026-08-21)
        if (r == 5) return g_tune.lmNeutMLegChord;  // thighs
        if (r == 6) return g_tune.lmNeutMArmChord;  // upperArms
        return 0.f;
    }
    void  LmBreastModel(float o[14]) {
        o[0]=g_tune.lmBrAYc; o[1]=g_tune.lmBrAYm; o[2]=g_tune.lmBrBYc; o[3]=g_tune.lmBrBYm;
        o[4]=g_tune.lmBrAZc; o[5]=g_tune.lmBrAZm; o[6]=g_tune.lmBrBZc; o[7]=g_tune.lmBrBZm;
        o[8]=g_tune.lmBrRc;  o[9]=g_tune.lmBrRm;  o[10]=g_tune.lmBrAX;
        o[11]=g_tune.lmBrLatK; o[12]=g_tune.lmBrLatX; o[13]=g_tune.lmBrLatY0;
    }
    void  LmBreastModelEx(float o[5]) {
        o[0]=g_tune.lmBrHK; o[1]=g_tune.lmBrMidZ0; o[2]=g_tune.lmBrCupSat;
        o[3]=g_tune.lmBrSagLo; o[4]=g_tune.lmBrSagHi;
    }
    float LmBrCupSatLegacy()    { return g_tune.lmLegacyBrCupSat; }
    void  LmNeutralPos(int i, float o[3]) {
        // idx order matches kUvLandmarks: nipple, brUp, brDn, chest, belly, waist, butt
        const float* t = nullptr;
        const float v[7][3] = {
            { g_tune.lmNeutNipX,   g_tune.lmNeutNipY,   g_tune.lmNeutNipZ   },
            { g_tune.lmNeutBrUpX,  g_tune.lmNeutBrUpY,  g_tune.lmNeutBrUpZ  },
            { g_tune.lmNeutBrDnX,  g_tune.lmNeutBrDnY,  g_tune.lmNeutBrDnZ  },
            { g_tune.lmNeutChestX, g_tune.lmNeutChestY, g_tune.lmNeutChestZ },
            { g_tune.lmNeutBellyX, g_tune.lmNeutBellyY, g_tune.lmNeutBellyZ },
            { g_tune.lmNeutWaistX, g_tune.lmNeutWaistY, g_tune.lmNeutWaistZ },
            { g_tune.lmNeutButtX,  g_tune.lmNeutButtY,  g_tune.lmNeutButtZ  },
        };
        if (i < 0 || i > 6) { o[0] = o[1] = o[2] = 0.f; return; }
        t = v[i];
        o[0] = t[0]; o[1] = t[1]; o[2] = t[2];
    }
    void  LmNeutralPosLegacy(int i, float o[3]) {

        const float v[7][3] = {
            { g_tune.lmLegacyNeutNipX,   g_tune.lmLegacyNeutNipY,   g_tune.lmLegacyNeutNipZ   },
            { g_tune.lmLegacyNeutBrUpX,  g_tune.lmLegacyNeutBrUpY,  g_tune.lmLegacyNeutBrUpZ  },
            { g_tune.lmLegacyNeutBrDnX,  g_tune.lmLegacyNeutBrDnY,  g_tune.lmLegacyNeutBrDnZ  },
            { g_tune.lmLegacyNeutChestX, g_tune.lmLegacyNeutChestY, g_tune.lmLegacyNeutChestZ },
            { g_tune.lmLegacyNeutBellyX, g_tune.lmLegacyNeutBellyY, g_tune.lmLegacyNeutBellyZ },
            { g_tune.lmLegacyNeutWaistX, g_tune.lmLegacyNeutWaistY, g_tune.lmLegacyNeutWaistZ },
            { g_tune.lmLegacyNeutButtX,  g_tune.lmLegacyNeutButtY,  g_tune.lmLegacyNeutButtZ  },
        };
        if (i < 0 || i > 6) { o[0] = o[1] = o[2] = 0.f; return; }
        o[0] = v[i][0]; o[1] = v[i][1]; o[2] = v[i][2];
    }
    void  LmDecoyPos(int i, float o[3]) {

        o[0] = o[1] = o[2] = 0.f;
        switch (i) {
        case 0: o[0]=g_tune.lmDecoyNipX;   o[1]=g_tune.lmDecoyNipY;   o[2]=g_tune.lmDecoyNipZ;   break;
        case 3: o[0]=g_tune.lmDecoyChestX; o[1]=g_tune.lmDecoyChestY; o[2]=g_tune.lmDecoyChestZ; break;
        case 6: o[0]=g_tune.lmDecoyButtX;  o[1]=g_tune.lmDecoyButtY;  o[2]=g_tune.lmDecoyButtZ;  break;
        default: break;
        }
    }
    void  LmNeutralPosM(int i, float o[3]) {
        // MALE mirror (2026-08-21). Same index order as kUvLandmarks; indices 0..2 (the
        // breast landmarks) return 0 BY DESIGN — the male table has no breast channel, and a
        // zero neutral is the established "channel absent/self-disabled" value everywhere.
        o[0] = o[1] = o[2] = 0.f;
        switch (i) {
        case 3: o[0]=g_tune.lmNeutMChestX; o[1]=g_tune.lmNeutMChestY; o[2]=g_tune.lmNeutMChestZ; break;
        case 4: o[0]=g_tune.lmNeutMBellyX; o[1]=g_tune.lmNeutMBellyY; o[2]=g_tune.lmNeutMBellyZ; break;
        case 5: o[0]=g_tune.lmNeutMWaistX; o[1]=g_tune.lmNeutMWaistY; o[2]=g_tune.lmNeutMWaistZ; break;
        case 6: o[0]=g_tune.lmNeutMButtX;  o[1]=g_tune.lmNeutMButtY;  o[2]=g_tune.lmNeutMButtZ;  break;
        default: break;
        }
    }
    float TipProbe(int a)       { return a == 0 ? g_tune.tipProbeX : (a == 1 ? g_tune.tipProbeY : g_tune.tipProbeZ); }
    float NipUV(int a)          { return a == 0 ? g_tune.nipUVu : g_tune.nipUVv; }
    float BoneNeutral(int region) {
        switch (region) {
        case 0: return g_tune.boneNeutralChest;   case 1: return g_tune.boneNeutralBreasts;
        case 2: return g_tune.boneNeutralBelly;   case 3: return g_tune.boneNeutralWaist;
        case 4: return g_tune.boneNeutralButt;    case 5: return g_tune.boneNeutralThighs;
        case 6: return g_tune.boneNeutralArms;    default: return 0.f;
        }
    }
    bool  MeshMarkersEnabled()  { return g_tune.meshMarkers > 0.5f; }
    float MeshRadiusGain()      { const float v = g_tune.meshRadiusGain; return v < 0.f ? 0.f : (v > 1.5f ? 1.5f : v); }
    float MeshShiftButtK()      { return g_tune.meshShiftButtK; }
    float MeshShiftBreastFwdK() { return g_tune.meshShiftBreastFwdK; }
    float MeshShiftBreastZK()   { return g_tune.meshShiftBreastZK; }
    float MeshNeutralBreastZ()  { return g_tune.meshNeutralBreastZ; }
    float MeshNeutralBreastCup(){ return g_tune.meshNeutralBreastCup; }
    float MeshCupFrac()         { const float v = g_tune.meshCupFrac; return v < 0.2f ? 0.2f : (v > 0.9f ? 0.9f : v); }
    float MeshNeutral(int region) {
        switch (region) {
        case 0: return g_tune.meshNeutralChest;   case 1: return g_tune.meshNeutralBreasts;
        case 2: return g_tune.meshNeutralBelly;   case 3: return g_tune.meshNeutralWaist;
        case 4: return g_tune.meshNeutralButt;    case 5: return g_tune.meshNeutralThighs;
        case 6: return g_tune.meshNeutralArms;    default: return 0.f;
        }
    }
    float MeshBandLo(int region) {
        switch (region) {
        case 0: return g_tune.meshBandChestLo;  case 1: return g_tune.meshBandBreastLo;
        case 2: return g_tune.meshBandBellyLo;  case 3: return g_tune.meshBandWaistLo;
        case 4: return g_tune.meshBandButtLo;   case 5: return g_tune.meshBandThighLo;
        case 6: return g_tune.meshBandArmLo;    default: return 0.f;
        }
    }
    float MeshBandHi(int region) {
        switch (region) {
        case 0: return g_tune.meshBandChestHi;  case 1: return g_tune.meshBandBreastHi;
        case 2: return g_tune.meshBandBellyHi;  case 3: return g_tune.meshBandWaistHi;
        case 4: return g_tune.meshBandButtHi;   case 5: return g_tune.meshBandThighHi;
        case 6: return g_tune.meshBandArmHi;    default: return 1.f;
        }
    }
    float MeshArmFrac()         { const float v = g_tune.meshArmFrac; return v < 0.1f ? 0.1f : (v > 0.9f ? 0.9f : v); }
    float FsmpMassScale()       { return g_tune.fsmpMassScale; }
    float FsmpContactGate()     { return g_tune.fsmpContactGate; }
    float FsmpContactDevU()     { return g_tune.fsmpContactDevU; }
    float FsmpContactHoldMS()   { const float v = g_tune.fsmpContactHoldMS;      // clamp before the (int)
                                  return !(v >= 0.f) ? 0.f                       // cast: a huge/NaN file
                                       : (v > 5000.f ? 5000.f : v); }            // value is float->int UB

    // ── SCULPT GATE storage (see Tuning.h) — written once at kDataLoaded (main thread),
    // read by CapFix on the main thread. Plain char buffer: no allocation, no locking.
    static char s_sculptTarget[96] = {};
    static int  s_sculptSlot = -1;
    void SetSculptTarget(const char* f, int slot) {
        s_sculptTarget[0] = 0;
        s_sculptSlot = slot;
        if (f && *f) {
            // Basename-normalize (review 2026-07-17): a path-formatted value copied from the
            // race-line format would otherwise never match the basename compare in SculptAllows.
            const char* base = f;
            for (const char* p = f; *p; ++p)
                if (*p == '\\' || *p == '/') base = p + 1;
            std::snprintf(s_sculptTarget, sizeof(s_sculptTarget), "%s", base);
        }
    }
    const char* SculptTarget()     { return s_sculptTarget; }
    static const void* s_biasRace[8] = {};
    static float       s_biasMult[8] = {};
    static int         s_biasN = 0;
    void  ClearRaceBias() { s_biasN = 0; }
    void  AddRaceBias(const void* race, float mult)
    {
        if (race && s_biasN < 8) { s_biasRace[s_biasN] = race; s_biasMult[s_biasN] = mult; ++s_biasN; }
    }
    float RaceBiasOf(const void* race)
    {
        for (int i = 0; i < s_biasN; ++i)
            if (s_biasRace[i] == race) return s_biasMult[i];
        return 1.f;
    }
    int         SculptTargetSlot() { return s_sculptSlot; }

    // ── PER-NPC CAPSULE OVERRIDES (2026-07-17) — see Tuning.h. Key = formId<<12 | slot<<8 | child
    // (slot < 16, child < 256; both hold: max slot 11, max child kMaxListChildren 24).
    namespace {
        std::unordered_map<std::uint64_t, std::array<float, 7>> s_npcCap;

        std::unordered_map<std::uint64_t, std::array<float, 7>> s_npcCapRole;
        std::unordered_map<std::uint64_t, int>                  s_npcCapIdxN, s_npcCapRoleN;
        inline std::uint64_t NpcCapKey(std::uint32_t formId, int slot, int child) {
            return (static_cast<std::uint64_t>(formId) << 12)
                 | (static_cast<std::uint64_t>(slot & 0xF) << 8)
                 | static_cast<std::uint64_t>(child & 0xFF);
        }
        inline std::uint64_t NpcCapRoleKey(std::uint32_t formId, std::uint16_t role) {
            return (static_cast<std::uint64_t>(formId) << 16) | static_cast<std::uint64_t>(role);
        }
        inline std::uint64_t NpcCapSlotKey(std::uint32_t formId, int slot) {
            return (static_cast<std::uint64_t>(formId) << 4) | static_cast<std::uint64_t>(slot & 0xF);
        }
    }
    void ClearNpcCapOverrides() { s_npcCap.clear(); s_npcCapRole.clear(); s_npcCapIdxN.clear(); s_npcCapRoleN.clear(); }
    void AddNpcCapOverride(std::uint32_t formId, int slot, int child,
                           const float a[3], const float b[3], float r)
    {
        const bool fresh = s_npcCap.insert_or_assign(NpcCapKey(formId, slot, child),
                                                     std::array<float, 7>{ a[0], a[1], a[2], b[0], b[1], b[2], r }).second;
        if (fresh) ++s_npcCapIdxN[NpcCapSlotKey(formId, slot)];
    }
    bool NpcCapOverride(std::uint32_t formId, int slot, int child,
                        float a[3], float b[3], float* r)
    {
        if (s_npcCap.empty()) return false;                  // the everyone-else fast path
        auto it = s_npcCap.find(NpcCapKey(formId, slot, child));
        if (it == s_npcCap.end()) return false;
        const auto& v = it->second;
        a[0] = v[0]; a[1] = v[1]; a[2] = v[2];
        b[0] = v[3]; b[1] = v[4]; b[2] = v[5];
        if (r) *r = v[6];
        return true;
    }
    int NpcCapOverrideCount() { return static_cast<int>(s_npcCap.size()); }
    void AddNpcCapRoleOverride(std::uint32_t formId, int slot, std::uint16_t role,
                               const float a[3], const float b[3], float r)
    {
        const bool fresh = s_npcCapRole.insert_or_assign(NpcCapRoleKey(formId, role),
                                                         std::array<float, 7>{ a[0], a[1], a[2], b[0], b[1], b[2], r }).second;
        if (fresh) ++s_npcCapRoleN[NpcCapSlotKey(formId, slot)];
    }
    bool NpcCapRoleOverride(std::uint32_t formId, std::uint16_t role, float a[3], float b[3], float* r)
    {
        if (s_npcCapRole.empty()) return false;              // the everyone-else fast path
        auto it = s_npcCapRole.find(NpcCapRoleKey(formId, role));
        if (it == s_npcCapRole.end()) return false;
        const auto& v = it->second;
        a[0] = v[0]; a[1] = v[1]; a[2] = v[2];
        b[0] = v[3]; b[1] = v[4]; b[2] = v[5];
        if (r) *r = v[6];
        return true;
    }
    int NpcCapIndexCount(std::uint32_t formId, int slot) {
        if (s_npcCapIdxN.empty()) return 0;
        auto it = s_npcCapIdxN.find(NpcCapSlotKey(formId, slot));
        return it == s_npcCapIdxN.end() ? 0 : it->second;
    }
    int NpcCapRoleCount(std::uint32_t formId, int slot) {
        if (s_npcCapRoleN.empty()) return 0;
        auto it = s_npcCapRoleN.find(NpcCapSlotKey(formId, slot));
        return it == s_npcCapRoleN.end() ? 0 : it->second;
    }
    int NpcCapRoleOverrideCount() { return static_cast<int>(s_npcCapRole.size()); }

    namespace {
        std::unordered_map<std::uint32_t, std::vector<std::string>> s_npcSkipMesh;
        inline std::string LowerCopy(std::string s) {
            for (auto& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            return s;
        }
    }
    void ClearNpcSkipMesh() { s_npcSkipMesh.clear(); }
    void AddNpcSkipMesh(std::uint32_t baseFormId, const char* prefix)
    {
        if (!baseFormId || !prefix || !*prefix) return;
        s_npcSkipMesh[baseFormId].push_back(LowerCopy(prefix));
    }
    bool NpcSkipMesh(std::uint32_t baseFormId, const char* shapeName)
    {
        if (s_npcSkipMesh.empty() || !shapeName || !*shapeName) return false;   // the everyone-else fast path
        auto it = s_npcSkipMesh.find(baseFormId);
        if (it == s_npcSkipMesh.end()) return false;
        for (const auto& p : it->second) {
            if (_strnicmp(shapeName, p.c_str(), p.size()) == 0) return true;
        }
        return false;
    }
    int NpcSkipMeshCount() {
        int n = 0;
        for (const auto& kv : s_npcSkipMesh) n += static_cast<int>(kv.second.size());
        return n;
    }
    float NpcFingerCurlGain()   { return g_tune.npcFingerCurlGain; }
    float NpcFingerCurlDecay()  { return g_tune.npcFingerCurlDecay < 0.f ? 0.f : g_tune.npcFingerCurlDecay; }
    float NpcFingerCurlMax()    { return g_tune.npcFingerCurlMax < 0.f ? 0.f : (g_tune.npcFingerCurlMax > 1.f ? 1.f : g_tune.npcFingerCurlMax); }
    float NpcFingerCurlMode()   { return g_tune.npcFingerCurlMode; }
    float NpcFingerCurlLagGate(){ return g_tune.npcFingerCurlLagGate; }
    float NpcFingerVsClutter()  { return g_tune.npcFingerVsClutter; }
    float NpcFingerVsWorld()    { return g_tune.npcFingerVsWorld; }
    float NpcFingerVsNpc()      { return g_tune.npcFingerVsNpc; }
    float NpcFingerAlpha()      { return g_tune.npcFingerAlpha < 0.05f ? 0.05f : (g_tune.npcFingerAlpha > 1.f ? 1.f : g_tune.npcFingerAlpha); }
    float NpcFingerSnapU()      { return g_tune.npcFingerSnapU < 5.f ? 5.f : g_tune.npcFingerSnapU; }
    float NpcFingerMaxVel()     { return g_tune.npcFingerMaxVel < 0.5f ? 0.5f : g_tune.npcFingerMaxVel; }
    float NpcFingerGravity()    { return g_tune.npcFingerGravity; }
    bool  NpcFingerLogEnabled() { return g_tune.npcFingerLog > 0.5f; }

    // ── PLAYER HAND 4-BOX (2026-07-09, HandBox.cpp) — read live per frame. ──
    float HiggsSlabHalfX()      { return g_tune.higgsSlabHalfX; }   // -1 = leave alone (HandBox interprets)
    float HiggsSlabHalfY()      { return g_tune.higgsSlabHalfY; }
    float HiggsSlabHalfZ()      { return g_tune.higgsSlabHalfZ; }
    bool  HiggsSlabAllowGrow()  { return g_tune.higgsSlabAllowGrow > 0.5f; }   // X may exceed baseline (2x cap); Y/Z shrink-only
    bool  HandBoxEnabled()      { return g_tune.handBoxEnable > 0.5f && g_tune.handBoxArm > 0.5f; }   // review N9 double gate
    int   HandBoxFollowMode()   { const int m = (int)(g_tune.handBoxFollowMode + 0.5f);
                                    return m < 0 ? 0 : (m > 2 ? 2 : m); }   // 2 = HIGGS-anchored (2026-07-12)
    float HandBoxTipFrac()      { return g_tune.handBoxTipFrac < 0.f ? 0.f : (g_tune.handBoxTipFrac > 2.f ? 2.f : g_tune.handBoxTipFrac); }
    // 2026-07-10: box-3 (tip plate) knobs — decoupled from the index boxes (index long, plate short).
    float HandBoxPlateTipFrac() { return g_tune.handBoxPlateTipFrac < 0.f ? 0.f : (g_tune.handBoxPlateTipFrac > 2.f ? 2.f : g_tune.handBoxPlateTipFrac); }
    float HandBoxPlateLenFrac() { return g_tune.handBoxPlateLenFrac < 0.2f ? 0.2f : (g_tune.handBoxPlateLenFrac > 1.f ? 1.f : g_tune.handBoxPlateLenFrac); }
    // 2026-07-10: box-2 (3-finger slab) twin of PlateLenFrac — base (knuckle-ward) face pinned in SolveGeometry.
    float HandBoxSlabLenFrac()  { return g_tune.handBoxSlabLenFrac < 0.2f ? 0.2f : (g_tune.handBoxSlabLenFrac > 1.f ? 1.f : g_tune.handBoxSlabLenFrac); }
    float HandBoxPlateTiltDeg()  { const float d = g_tune.handBoxPlateTiltDeg; return d < -90.f ? -90.f : (d > 90.f ? 90.f : d); }
    int   HandBoxPlateTiltAxis() { const int a = (int)(g_tune.handBoxPlateTiltAxis + 0.5f); return (a >= 0 && a <= 2) ? a : 2; }
    // Stage 2 (2026-07-10): composed after stage 1 in SolveGeometry. ±180 clamp; axis default 1 (Y).
    float HandBoxPlateTilt2Deg()  { const float d = g_tune.handBoxPlateTilt2Deg; return d < -180.f ? -180.f : (d > 180.f ? 180.f : d); }
    int   HandBoxPlateTilt2Axis() { const int a = (int)(g_tune.handBoxPlateTilt2Axis + 0.5f); return (a >= 0 && a <= 2) ? a : 1; }
    float HandBoxIdxHalfW()     { return g_tune.handBoxIdxHalfW < 0.004f ? 0.004f : g_tune.handBoxIdxHalfW; }
    // review N10: half-THICKNESS floored at 0.010 m — 0.6-0.7u sits below every proven
    // tunneling figure; the flesh capsule's own radius pads the envelope, but never bet on it.
    float HandBoxIdxHalfT()     { return g_tune.handBoxIdxHalfT < 0.010f ? 0.010f : g_tune.handBoxIdxHalfT; }
    float HandBoxSlabHalfT()    { return g_tune.handBoxSlabHalfT < 0.010f ? 0.010f : g_tune.handBoxSlabHalfT; }
    float HandBoxPad()          { return g_tune.handBoxPad < 0.f ? 0.f : g_tune.handBoxPad; }
    unsigned HandBoxSubLayer() {
        int v = (int)(g_tune.handBoxSubLayer + 0.5f);
        if (v < 0 || v > 31) v = 4;
        // 2/3/5/6 are HIGGS's OWN parts (hand 3/5, declared 2/6); 30 is the NPC-finger
        // signature part. A box stamped with any of those aliases another system's
        // identity checks. Remap SILENTLY to SkipBoth (no logging — see below).
        // ⚠ MAIN THREAD ONLY (corrected 2026-07-16 — this comment used to say the opposite):
        // this accessor does FLOAT work, so it must NEVER be called from a collision-thread
        // callback. Its value reaches FilterDecision via NpcFinger's g_filterKnobs cache and
        // HandBox's g_boxPart — both sampled on the main thread. The hazard is NOT just
        // logger/fmt (the narrow 07-09 framing): HIGGS's comparator trampoline calls us with
        // RSP 8-mod-16, so ANY float/SIMD there can spill xmm6 via `movaps` and #GP.
        // PROVEN 2026-07-16 (CTD on load). See KNOWLEDGEBASE + Pitfall Ledger.
        if (v == 2 || v == 3 || v == 5 || v == 6 || v == 30) v = 4;
        return (unsigned)v;
    }
    float HandBoxLeashU()       { return g_tune.handBoxLeashU; }

    int   HandBoxAwayGate()
    {
        const float v = g_tune.handBoxAwayGate;
        if (!(v >= 0.f)) return 2;
        return v < 0.5f ? 0 : (v < 1.5f ? 1 : 2);
    }
    float HandBoxAwayU()
    {
        const float v = g_tune.handBoxAwayU;
        if (!(v >= 3.f)) return (v == v) ? 3.f : 15.f;
        return v > 200.f ? 200.f : v;
    }
    float HandBoxHiggsWandU()
    {
        const float v = g_tune.handBoxHiggsWandU;
        if (!(v >= 5.f)) return (v == v) ? 5.f : 25.f;
        return v > 200.f ? 200.f : v;
    }
    int   HangWatch()
    {
        const float v = g_tune.hangWatch;
        if (!(v == v)) return 1;
        return v < 0.5f ? 0 : (v < 1.5f ? 1 : 2);
    }
    // handBoxRebuildFrac semantics, corrected 2026-07-29:
    //   <= 0  -> DISABLED: never rebuild the rig on a scale change (returns an unreachable
    //            fraction). Previously 0 fell through the floor clamp and became 0.02 = 2%, i.e.
    //            the intuitive "off" made the churn WORSE than the 15% it replaced. A knob whose
    //            zero value is more aggressive than its default is a footgun; fixed.
    //   > 0   -> the fraction, floored at 0.02 so a typo like 0.001 cannot reinstate the churn.
    float HandBoxRebuildFrac()
    {
        if (g_tune.handBoxRebuildFrac <= 0.f) return 1.0e9f;   // never reached by any real scale
        return g_tune.handBoxRebuildFrac < 0.02f ? 0.02f : g_tune.handBoxRebuildFrac;
    }
    float HandBoxMaxVel()       { return g_tune.handBoxMaxVel < 1.f ? 1.f : g_tune.handBoxMaxVel; }
    bool  HandBoxBeast()        { return g_tune.handBoxBeast > 0.5f; }
    float HandBoxDump()         { return g_tune.handBoxDump; }

    // ── per-box LIVE DIALS (2026-07-10) — read live per frame by SolveGeometry/ResolveGeometryLive.
    // Offsets clamp ±10u; plate half overrides clamp 0.05..5u with -1 passthrough (= keep solved);
    // index tilt clamps ±180 deg; axis sanitized to 0/1/2 (default 2 = down-the-bone). ──
    static float ClampBoxOffU(float v)  { return v < -10.f ? -10.f : (v > 10.f ? 10.f : v); }
    static float ClampBoxHalfU(float v) { return v < 0.f ? -1.f : (v < 0.05f ? 0.05f : (v > 5.f ? 5.f : v)); }   // -1 = solved
    float HandBoxPlateOffX()    { return ClampBoxOffU(g_tune.handBoxPlateOffX); }
    float HandBoxPlateOffY()    { return ClampBoxOffU(g_tune.handBoxPlateOffY); }
    float HandBoxPlateOffZ()    { return ClampBoxOffU(g_tune.handBoxPlateOffZ); }
    float HandBoxPlateHalfW()   { return ClampBoxHalfU(g_tune.handBoxPlateHalfW); }
    float HandBoxPlateHalfT()   { return ClampBoxHalfU(g_tune.handBoxPlateHalfT); }
    float HandBoxIdxOffX()      { return ClampBoxOffU(g_tune.handBoxIdxOffX); }
    float HandBoxIdxOffY()      { return ClampBoxOffU(g_tune.handBoxIdxOffY); }
    float HandBoxIdxOffZ()      { return ClampBoxOffU(g_tune.handBoxIdxOffZ); }
    float HandBoxIdxTiltDeg()   { const float d = g_tune.handBoxIdxTiltDeg; return d < -180.f ? -180.f : (d > 180.f ? 180.f : d); }
    int   HandBoxIdxTiltAxis()  { const int a = (int)(g_tune.handBoxIdxTiltAxis + 0.5f); return (a >= 0 && a <= 2) ? a : 2; }
    float HandBoxDumpNow()      { return g_tune.handBoxDumpNow; }

    // HEEL FIX control — a RUNTIME flag flipped from the in-game console (`hf`), NOT the tuning file:
    // the file only sets the startup default. User rule: runtime switches are console/spell, never file edits.
    static std::atomic<bool> g_heelFixOn{ false };
    bool HeelFixEnabled() { return g_heelFixOn.load(std::memory_order_relaxed); }
    bool SetHeelFix(bool on) { g_heelFixOn.store(on, std::memory_order_relaxed); return on; }
    bool ToggleHeelFix() { return SetHeelFix(!HeelFixEnabled()); }
    // Startup default (2026-07-02, fix VERIFIED): read `heelFix` from the tuning file ONCE at DataLoaded —
    // per-NPC detection is automatic (the live "NPC"-node offset: stuck/failed heels read 0 → correctly
    // skipped; late-applying heels are picked up the same frame). The console `hf` stays the live override.
    void InitHeelFixDefault() {
        ReloadGrabTune();
        UserSettings::Say();
        SetHeelFix(g_tune.heelFix > 0.5f);
        logger::info("HeelFix startup default: {} (tuning file heelFix={:.0f}; toggle live with 'hf')",
                     HeelFixEnabled() ? "ON" : "OFF", g_tune.heelFix);
    }

    bool HeelFixBlendInOn() { return g_tune.heelFixBlendIn > 0.5f; }
    bool HeelRetLogOn()     { return g_tune.heelRetLog > 0.5f; }

    bool HeelFixSignedOn()  { return g_tune.heelFixSigned > 0.5f; }
    bool HeelFixScaledOn()  { return g_tune.heelFixScaled > 0.5f; }
    bool TurnMirrorLogOn()  { return g_tune.turnMirrorLog > 0.5f; }

    bool TurnMirrorKnobOn() { return g_tune.turnMirror > 0.5f; }

    bool TurnMirrorPivotsKnobOn()   { return g_tune.turnMirrorPivots > 0.5f; }
    bool TurnMirrorChopKnobOn()     { return g_tune.turnMirrorChop > 0.5f; }
    bool TurnMirrorLiftKnobOn()     { return g_tune.turnMirrorLift > 0.5f; }
    bool TurnMirrorPelvisWcKnobOn() { return g_tune.turnMirrorPelvisWc > 0.5f; }

    bool LmDiskReuseOn()    { return !(g_tune.lmDiskReuse <= 0.5f); }
    bool HangWatchDrawnOn() { return !(g_tune.hangWatchDrawn <= 0.5f); }
    bool LmCheckLightOn()   { return !(g_tune.lmCheckLight <= 0.5f); }
    bool HeadLeFileOn()     { static const bool s_on = !(g_tune.headLeFile < 0.5f); return s_on; }
}

#include "PpbCheckParts.h"
#include <algorithm>
#include <cstdio>
#include <memory>
namespace ObjectHold {
    void NotBuiltIn(std::vector<std::string>& a_out) {
        a_out.clear();
        const auto  built = std::make_unique<GrabTune>();
        const char* now   = reinterpret_cast<const char*>(&g_tune);
        for (const auto& [name, p] : Index().byName) {
            const auto off = reinterpret_cast<const char*>(p) - now;
            if (off < 0 || off + static_cast<std::ptrdiff_t>(sizeof(float)) > static_cast<std::ptrdiff_t>(sizeof(GrabTune))) continue;
            const float is = *p, was = *reinterpret_cast<const float*>(reinterpret_cast<const char*>(built.get()) + off);
            if (is == was || (is != is && was != was)) continue;
            char s[160];
            std::snprintf(s, sizeof s, "%s %g (%g)", name.c_str(), static_cast<double>(is), static_cast<double>(was));
            a_out.emplace_back(s);
        }
        std::sort(a_out.begin(), a_out.end());
    }
}
