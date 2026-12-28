// TestSeq.cpp - console test scripts (developer switch)
#include "PCH.h"
#include "TestSeq.h"
#include "Ini.h"
#include "PerfSys.h"
#include "RigWorld.h"
#include "StandLink.h"
#include "Tuning.h"
#include "PPBHook.h"
#include "HopLog.h"
#include "Interop.h"
#include "breast/BreastTuning.h"
#include "breast/PrivateWorld.h"
#include "breast/Softbody.h"
#include "PpbCheck.h"
#include "PcwCheck.h"
#include "PcwRule.h"
#include "FrameLanes.h"
#include "MtpProbe.h"
#include "HandBox.h"
#include "shlong/HavokShlong.h"
#include "shlong/SolidRule.h"
#include "UserSettings.h"

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <string>
#include <vector>
#ifndef NOMINMAX
#   define NOMINMAX
#endif
#include <Windows.h>

namespace logger = SKSE::log;

namespace TestSeq {
namespace {

    using Clock = std::chrono::steady_clock;

    struct Set { const char* key; float value; };
    constexpr int kMaxSet = 20;

    enum class End : std::uint8_t {
        Time,
        Stall,
        DownUp,
        Door,
        OriginShift,
        Load,
        Contact,

        Next,
        Sit,
        Up,

        SitSubject,

        Hard,
    };
    constexpr const char* kEndName[] = { "time", "stall", "downup", "door", "origin_shift", "load", "contact", "next", "sit", "up", "sit_subject", "hard" };

    enum Need : std::uint8_t { kNeedNone = 0, kNeedRigWorld = 1, kNeedSeated = 2, kNeedSeatedHf = 3, kNeedNoScene = 4 };
    constexpr const char* kNeedName[] = { "none", "rigworld", "seated", "seatedhf", "noscene" };

    struct Step {
        const char*  name;
        Set          set[kMaxSet];
        End          end;
        float        holdS;
        float        argS;
        float        settleS;
        std::uint8_t need;
        const char*  prompt;
        const char*  done;
        const char*  cmp;
    };
    struct Script { const char* name; const char* what; const Step* steps; int count; std::uint32_t faults; };
    ::PhysSteps::Totals g_st3T0;

    enum Fault : std::uint32_t {
        kFaultWorldAbandoned    = 1u << 0,
        kFaultWorldRefused      = 1u << 1,
        kFaultLaneBroken        = 1u << 2,
        kFaultWrongThread       = 1u << 3,
        kFaultTenantRefusedCall = 1u << 4,
        kFaultWorkerLost        = 1u << 5,
        kFaultWorldLost         = 1u << 6,
        kFaultRefusedStep       = 1u << 7,
        kFaultAll               = 0xFFu,

        kFaultHoldRefused       = 1u << 8,
        kFaultHoldAbandoned     = 1u << 9,

        kFaultHoldReturnFailed  = 1u << 10,

        kFaultS2                = (kFaultAll & ~kFaultTenantRefusedCall) | kFaultHoldRefused | kFaultHoldAbandoned | kFaultHoldReturnFailed,
        kFaultSt1               = kFaultS2 & ~(kFaultWorkerLost | kFaultWorldLost),
    };
    constexpr int         kFaults = 11;
    constexpr const char* kFaultName[kFaults] = { "world_abandoned", "world_refused", "lane_broken", "wrong_thread",
                                                  "tenant_refused_call", "worker_lost", "world_lost", "refused_step",
                                                  "hold_refused", "hold_abandoned", "hold_return_failed" };

    constexpr float kH = 60.f;
    constexpr float kT = 20.f;
    constexpr float kS = 10.f;
    constexpr float kL = 45.f;

    #define PCW_STAGE1_FRAME {"rigWorld",0}, {"rigWorldTest",0}, {"rigWorldTestFreeze",0}, {"rigWorldTestHands",0}, {"rigWorldHead",1}, \
                             {"rigWorldLegs",1}, {"rigWorldTestBody",1}, {"rigWorldFloorDown",1}, {"rigWorldPlaceAtRest",0}, \
                             {"rigWorldJumpU",36}, {"pcwOverlapLog",1}, {"pcwOne",0}
    #undef PCW_STAGE1_FRAME

    constexpr Step kPcwAb[] = {

        { "ready",     { {"rigWorld",1}, {"pcwOne",2}, {"pcwBreastGame",0} },    End::Time,        20,   0,  0,  kNeedNone,     "stand still, followers in view", nullptr, nullptr },
        { "on1",       {},                                                       End::Time,        80,   0,  20, kNeedNone,     "stand still, do NOT turn. PCW ON", nullptr, nullptr },
        { "down",      { {"pcwOne",0}, {"pcwBreastGame",1} },                    End::Time,        kT,   0,  kS, kNeedNone,     "PCW OFF. stand still, do NOT turn", nullptr, nullptr },
        { "off",       { {"rigWorld",0} },                                       End::Time,        80,   0,  20, kNeedNone,     "stand still, do NOT turn. PCW OFF", nullptr, "on1" },
        { "up",        { {"rigWorld",1} },                                       End::Time,        kT,   0,  kS, kNeedNone,     "stand still, do NOT turn", nullptr, nullptr },
        { "on2",       { {"pcwOne",2}, {"pcwBreastGame",0} },                    End::Time,        80,   0,  20, kNeedNone,     "stand still, do NOT turn. PCW ON again", nullptr, "on1" },
    };

    constexpr Step kMtp1[] = {

        { "ready",  { {"rigWorld",1}, {"pcwOne",2}, {"pcwBreastGame",0}, {"pcwOverlapLog",1} },  End::Time,  20,  0,  0,  kNeedNone, "stand still, followers in view", nullptr, nullptr },
        { "mton1",  {},                                                                          End::Time,  80,  0,  20, kNeedNone, "stand still, do NOT turn. Physics threads ON", nullptr, nullptr },
        { "setoff", {},                                                                          End::Next,  120, 0,  0,  kNeedNone, "Wrist menu: untick Multithreaded physics, then pcwnext", nullptr, nullptr },
        { "mtoff",  {},                                                                          End::Time,  80,  0,  20, kNeedNone, "stand still, do NOT turn. Physics threads OFF", nullptr, "mton1" },
        { "seton",  {},                                                                          End::Next,  120, 0,  0,  kNeedNone, "Wrist menu: tick Multithreaded physics, then pcwnext", nullptr, nullptr },
        { "mton2",  {},                                                                          End::Time,  80,  0,  20, kNeedNone, "stand still, do NOT turn. Physics threads ON again", nullptr, "mton1" },
    };

    constexpr Step kHipab[] = {

        { "ready",  { {"wcHipTagB",0}, {"rwTagB",1}, {"rwHugVote",0} },        End::Time,  20,  0,  0,  kNeedNone, "Sylvi near, hand on skirt", nullptr, nullptr },
        { "today",  {},                                                          End::Next,  300, 0,  0,  kNeedNone, "Today: every hip row A. Watch the skirt at her hip. pcwnext", nullptr, nullptr },
        { "pelvis", { {"wcHipTagB",1} },                                         End::Next,  300, 0,  0,  kNeedNone, "Pelvis row B: skirt calmer at the hip? Skin through? pcwnext", nullptr, nullptr },
        { "waist",  { {"wcHipTagB",2} },                                         End::Next,  300, 0,  0,  kNeedNone, "Waist side pair B: calmer? Skin through at her sides? pcwnext", nullptr, nullptr },
        { "both",   { {"wcHipTagB",3} },                                         End::Next,  300, 0,  0,  kNeedNone, "Pelvis and waist pair B: better, same or worse? pcwnext", nullptr, nullptr },
        { "walk",   {},                                                          End::Next,  300, 0,  0,  kNeedNone, "Walk beside her, then let her sit. Skin poking through? pcwnext", nullptr, nullptr },
        { "butt",   { {"wcHipTagB",4} },                                         End::Next,  300, 0,  0,  kNeedNone, "Butt rows B: skirt sinks into her butt? Fight gone? pcwnext", nullptr, nullptr },
        { "thigh",  { {"wcHipTagB",48} },                                        End::Next,  300, 0,  0,  kNeedNone, "Top two thigh rows B: skirt calmer at her upper legs? pcwnext", nullptr, nullptr },
        { "man",    { {"wcHipTagB",49} },                                        End::Next,  300, 0,  0,  kNeedNone, "Man in a robe: pelvis and thigh rows B. Robe sinks? pcwnext", nullptr, nullptr },
        { "hug",    { {"wcHipTagB",48}, {"rwHugVote",1} },                       End::Next,  300, 0,  0,  kNeedNone, "Hug vote on, thighs B: skirt still hugs her hips? pcwnext", nullptr, nullptr },
        { "cape",   { {"wcHipTagB",3}, {"rwHugVote",0} },                        End::Next,  300, 0,  0,  kNeedNone, "Cape wearer near: cape rests on her hips as before? pcwnext", nullptr, nullptr },
        { "back",   { {"wcHipTagB",0}, {"rwTagB",1}, {"rwHugVote",0} },          End::Time,  15,  0,  0,  kNeedNone, "Done. Best: today, pelvis, waist, both, butt or thighs?", nullptr, nullptr },
    };

    constexpr Step kHbutt3[] = {

        { "ready",   { {"hbModel",0}, {"hbPadRule",1}, {"hbFoldGain",1}, {"hbGainLat",1.5f}, {"hbBlockerFit",1}, {"hbBlockerRoomU",1}, {"hbStumbleCarry",1}, {"hbIdleCarry",1}, {"poseSpikeLog",1} }, End::Time,  20,  0,  0,  kNeedNone, "Woman near you, stand still", nullptr, nullptr },
        { "rest",    { {"hbModel",1} },                                                                             End::Time,  30,  0,  0,  kNeedNone, "B71 butt on: stand by her, hands off. Calm?", nullptr, nullptr },
        { "up",      {},                                                                                            End::Next,  300, 0,  0,  kNeedNone, "Push UP under the middle of her cheek. pcwnext", nullptr, nullptr },
        { "upout",   {},                                                                                            End::Next,  300, 0,  0,  kNeedNone, "Push UP under her OUTER lower cheek. Moves too? pcwnext", nullptr, nullptr },
        { "inout",   {},                                                                                            End::Next,  300, 0,  0,  kNeedNone, "Fingers in her cleft, push out to her hip. pcwnext", nullptr, nullptr },
        { "outin",   {},                                                                                            End::Next,  300, 0,  0,  kNeedNone, "Push from her hip toward the cleft. pcwnext", nullptr, nullptr },
        { "in",      {},                                                                                            End::Next,  300, 0,  0,  kNeedNone, "Push straight in from behind: firm? pcwnext", nullptr, nullptr },
        { "down",    {},                                                                                            End::Next,  300, 0,  0,  kNeedNone, "Push DOWN from the top: little should move. pcwnext", nullptr, nullptr },
        { "fold",    {},                                                                                            End::Next,  300, 0,  0,  kNeedNone, "Jiggle her cheek: upper leg moves less? pcwnext", nullptr, nullptr },
        { "old",     { {"hbPadRule",0}, {"hbFoldGain",-1}, {"hbGainLat",-1}, {"hbBlockerFit",0} },                End::Next,  300, 0,  0,  kNeedNone, "B70 set: push up outer, then in to out. pcwnext", nullptr, nullptr },
        { "new",     { {"hbPadRule",1}, {"hbFoldGain",1}, {"hbGainLat",1.5f}, {"hbBlockerFit",1} },              End::Next,  300, 0,  0,  kNeedNone, "B71 again, same pushes: better? pcwnext", nullptr, nullptr },
        { "stumble", {},                                                                                            End::Next,  300, 0,  0,  kNeedNone, "Shove her till she stumbles. Butt with her? pcwnext", nullptr, nullptr },
        { "break",   {},                                                                                            End::Next,  300, 0,  0,  kNeedNone, "Push her till her idle snaps. Butt with her? pcwnext", nullptr, nullptr },
        { "off",     { {"hbModel",0} },                                                                             End::Time,  20,  0,  0,  kNeedNone, "Off: CBPC back. B71 butt better?", nullptr, nullptr },
    };

    constexpr Step kFarab[] = {

        { "ready",  { {"pcwSplitLog",1}, {"rigWorldFarPark",0} },      End::Time,  20,  0,  0,  kNeedNone, "Whiterun market, stand still", nullptr, nullptr },
        { "off1",   {},                                                 End::Time,  80,  0,  20, kNeedNone, "stand still, do NOT turn. Far park OFF", nullptr, nullptr },
        { "on",     { {"rigWorldFarPark",1} },                          End::Time,  80,  0,  20, kNeedNone, "stand still, do NOT turn. Far park ON", nullptr, "off1" },
        { "walk",   {},                                                 End::Time,  90,  0,  10, kNeedNone, "walk the market and back, far park ON", nullptr, nullptr },
        { "off2",   { {"rigWorldFarPark",0} },                          End::Time,  80,  0,  20, kNeedNone, "stand still, do NOT turn. Far park OFF again", nullptr, "off1" },
        { "back",   { {"pcwSplitLog",0}, {"rigWorldFarPark",0} },      End::Time,  10,  0,  0,  kNeedNone, "Done. The FARAB RESULT is in PPB.log", nullptr, nullptr },
    };

    constexpr Step kPwab6[] = {

        { "ready",   { {"pcwSplitLog",1}, {"rigWorldIdleDry",0}, {"rigWorldLogSpread",0} },         End::Time,  20,  0,  0,  kNeedNone, "Whiterun spot, stand still", nullptr, nullptr },
        { "off1",    {},                                                                            End::Time,  80,  0,  20, kNeedNone, "stand still, do NOT turn. New keys OFF", nullptr, nullptr },
        { "dry",     { {"rigWorldIdleDry",1} },                                                     End::Time,  80,  0,  20, kNeedNone, "stand still, do NOT turn. Idle worlds dry", nullptr, "off1" },
        { "spread",  { {"rigWorldLogSpread",1} },                                                   End::Time,  80,  0,  20, kNeedNone, "stand still, do NOT turn. + log spread", nullptr, "off1" },
        { "off2",    { {"rigWorldIdleDry",0}, {"rigWorldLogSpread",0} },                            End::Time,  80,  0,  20, kNeedNone, "stand still, do NOT turn. New keys OFF again", nullptr, "off1" },
    };

    constexpr Step kSkin0[] = {

        { "ready",  { {"sbOwnSkinCensus",1} },          End::Time,  10,  0,  0,  kNeedNone, "Skin census ON, read only", nullptr, nullptr },
        { "gt",     {},                                  End::Next,  300, 0,  0,  kNeedNone, "Stand near a woman on the default body. pcwnext", nullptr, nullptr },
        { "sofia",  {},                                  End::Next,  300, 0,  0,  kNeedNone, "Stand near Sofia (her 3BA body). pcwnext", nullptr, nullptr },
        { "obody",  {},                                  End::Next,  300, 0,  0,  kNeedNone, "Change one woman's OBody preset now. pcwnext", nullptr, nullptr },
        { "back",   { {"sbOwnSkinCensus",0} },          End::Time,  10,  0,  0,  kNeedNone, "Done. SKINCENSUS lines are in PPB.log", nullptr, nullptr },
    };

    constexpr Step kFarwalk[] = {

        { "ready",  { {"pcwSplitLog",1}, {"rigWorldFarPark",0}, {"pcwSeatRoom",0} },    End::Time,  20,  0,  0,  kNeedNone, "Stand far from the crowd", nullptr, nullptr },
        { "off",    {},                                                                 End::Time,  60,  0,  20, kNeedNone, "Far park OFF. Stand 35 m from the crowd, still", nullptr, nullptr },
        { "on",     { {"rigWorldFarPark",1} },                                          End::Time,  60,  0,  20, kNeedNone, "Far park ON. Stand still, do NOT turn, 60 s", nullptr, "off" },
        { "in",     {},                                                                 End::Next,  300, 0,  0,  kNeedNone, "WALK slowly INTO the crowd, stop there. pcwnext", nullptr, nullptr },
        { "out",    {},                                                                 End::Next,  300, 0,  0,  kNeedNone, "Walk back out 35 m, stop. pcwnext", nullptr, nullptr },
        { "in2",    { {"pcwSeatRoom",1} },                                              End::Next,  300, 0,  0,  kNeedNone, "Seat line ON: WALK INTO the crowd again. pcwnext", nullptr, nullptr },
        { "out2",   {},                                                                 End::Next,  300, 0,  0,  kNeedNone, "Walk back out 35 m again, stop. pcwnext", nullptr, nullptr },
        { "back",   { {"pcwSplitLog",0}, {"rigWorldFarPark",0}, {"pcwSeatRoom",0} },    End::Time,  10,  0,  0,  kNeedNone, "Done. The FARWALK RESULT is in PPB.log", nullptr, nullptr },
    };

    constexpr Step kSkin1[] = {

        { "ready",   { {"sbOwnSkinCensus",1}, {"sbOwnSkinFollow",0} },         End::Time,  10,  0,  0,  kNeedNone, "Own skin: go to Sofia", nullptr, nullptr },
        { "look",    {},                                                       End::Next,  300, 0,  0,  kNeedNone, "Look at Sofia. Does she draw whole, no spikes? pcwnext", nullptr, nullptr },
        { "undress", {},                                                       End::Next,  300, 0,  0,  kNeedNone, "Undress her, stand still. Chest as before? pcwnext", nullptr, nullptr },
        { "under",   {},                                                       End::Next,  300, 0,  0,  kNeedNone, "One finger under her breast. Skin dents there? pcwnext", nullptr, nullptr },
        { "outer",   {},                                                       End::Next,  300, 0,  0,  kNeedNone, "One finger on her outer breast. Skin dents? pcwnext", nullptr, nullptr },
        { "obody",   {},                                                       End::Next,  300, 0,  0,  kNeedNone, "Change her OBody preset, push under again. pcwnext", nullptr, nullptr },
        { "away",    { {"sbOwnSkinFollow",1} },                                End::Next,  300, 0,  0,  kNeedNone, "Walk far away. Do her breasts still bounce? pcwnext", nullptr, nullptr },
        { "back",    { {"sbOwnSkinCensus",0}, {"sbOwnSkinFollow",0} },         End::Time,  10,  0,  0,  kNeedNone, "Done. OWNSKIN lines are in PPB.log", nullptr, nullptr },
    };

    constexpr Step kHbskin1[] = {

        { "ready",  { {"hbModel",0}, {"sbOwnSkinFollow",0}, {"hbOwnSoft",1}, {"hbOwnHipHold",0.4f}, {"hbBlockerDeep",1} }, End::Time,  15,  0,  0,  kNeedNone, "Own-skin butt: undress Sofia", nullptr, nullptr },
        { "rest",   { {"hbModel",1} },                                                                                       End::Time,  20,  0,  0,  kNeedNone, "Hands off. Does her butt look exactly as before?", nullptr, nullptr },
        { "poke",   {},                                                                                                      End::Next,  300, 0,  0,  kNeedNone, "One fingertip in the middle of a cheek. Dent right there? pcwnext", nullptr, nullptr },
        { "under",  {},                                                                                                      End::Next,  300, 0,  0,  kNeedNone, "Push up under her lower cheek, in to out. Whole cheek? pcwnext", nullptr, nullptr },
        { "inout",  {},                                                                                                      End::Next,  300, 0,  0,  kNeedNone, "Fingers low in her cleft, push out. Hip stays still? pcwnext", nullptr, nullptr },
        { "down",   {},                                                                                                      End::Next,  300, 0,  0,  kNeedNone, "Push down from the top. Little moves? pcwnext", nullptr, nullptr },
        { "fold",   {},                                                                                                      End::Next,  300, 0,  0,  kNeedNone, "Jiggle her cheek. Back of the leg calm? pcwnext", nullptr, nullptr },
        { "hard",   { {"hbOwnSoft",0} },                                                                                     End::Next,  300, 0,  0,  kNeedNone, "Same pokes, hard skin joints. Worse? pcwnext", nullptr, nullptr },
        { "soft",   { {"hbOwnSoft",1} },                                                                                     End::Next,  300, 0,  0,  kNeedNone, "Soft skin joints again. Better? pcwnext", nullptr, nullptr },
        { "hip",    { {"hbOwnHipHold",1} },                                                                                  End::Next,  300, 0,  0,  kNeedNone, "In to out again, hip not held. Bulge? pcwnext", nullptr, nullptr },
        { "deep",   { {"hbBlockerDeep",0} },                                                                                 End::Next,  300, 0,  0,  kNeedNone, "Blockers back in place. Bottom dents less? pcwnext", nullptr, nullptr },
        { "dress",  { {"hbOwnHipHold",0.4f}, {"hbBlockerDeep",1} },                                                          End::Next,  300, 0,  0,  kNeedNone, "Dress her, push. Clothes move as before? Undress. pcwnext", nullptr, nullptr },
        { "obody",  {},                                                                                                      End::Next,  300, 0,  0,  kNeedNone, "Change her OBody preset, then poke again. pcwnext", nullptr, nullptr },
        { "away",   { {"hbModel",0}, {"sbOwnSkinFollow",1} },                                                                End::Next,  300, 0,  0,  kNeedNone, "Havok butt OFF. Walk away and back. Bounces as before? pcwnext", nullptr, nullptr },
        { "off",    {},                                                                                                      End::Time,  10,  0,  0,  kNeedNone, "Done. Save, reload, look at her once more.", nullptr, nullptr },
    };

    constexpr Step kHem1[] = {

        { "ready",  { {"rigWorldRoomStuckBorn",1}, {"rigWorldRoomStuckPerWorld",0}, {"rigWorldRoom",3}, {"rigWorldRoomOneWay",1}, {"rigWorldRoomStuck",1},
                      {"rigWorldRoomStuckSide",1}, {"rigWorldRoomSoftHold",2}, {"rigWorldRoomSoftHoldToi",1}, {"rigWorldRoomBodyWins",1},
                      {"rigWorldRoomBodyWinsK",2} },                                                                   End::Next,        300, 0,  0,  kNeedNone,   "Solli, cloak, chair near. pcwnext", nullptr, nullptr },
        { "sitw",   {},                                                                                                End::SitSubject,  300, 0,  0,  kNeedNone,   "Body wins ON. prid Solli, let her sit on the chair", nullptr, nullptr },
        { "lookw",  {},                                                                                                End::Time,        30,  0,  5,  kNeedSeated, "Cloak: into her body, or on the seat?", nullptr, nullptr },
        { "upw",    {},                                                                                                End::Up,          300, 0,  0,  kNeedNone,   "Let her stand up.", nullptr, nullptr },
        { "awayw", {},                                                                                               End::Next,        300, 0,  0,  kNeedNone,   "Walk her 7 m from the chair, then back. pcwnext", nullptr, nullptr },
        { "sito",   { {"rigWorldRoomBodyWins",0} },                                                                    End::SitSubject,  300, 0,  0,  kNeedNone,   "Body wins OFF, the old way. Let her sit, same chair.", nullptr, nullptr },
        { "looko",  {},                                                                                                End::Time,        30,  0,  5,  kNeedSeated, "Cloak: into her body, or on the seat?", nullptr, "lookw" },
        { "upo",    {},                                                                                                End::Up,          300, 0,  0,  kNeedNone,   "Let her stand up.", nullptr, nullptr },
        { "awayo", {},                                                                                               End::Next,        300, 0,  0,  kNeedNone,   "Walk her 7 m from the chair, then back. pcwnext", nullptr, nullptr },
        { "sitk1",  { {"rigWorldRoomBodyWins",1}, {"rigWorldRoomBodyWinsK",1} },                                      End::SitSubject,  300, 0,  0,  kNeedNone,   "Body wins ON, the chair gentler. Let her sit, same chair.", nullptr, nullptr },
        { "lookk1", {},                                                                                                End::Time,        30,  0,  5,  kNeedSeated, "Cloak: into her body, or on the seat?", nullptr, "lookw" },
        { "upk1",   {},                                                                                                End::Up,          300, 0,  0,  kNeedNone,   "Let her stand up.", nullptr, nullptr },
        { "awayk1", {},                                                                                               End::Next,        300, 0,  0,  kNeedNone,   "Walk her 7 m from the chair, then back. pcwnext", nullptr, nullptr },
        { "sitk4",  { {"rigWorldRoomBodyWinsK",4} },                                                                   End::SitSubject,  300, 0,  0,  kNeedNone,   "Body wins ON, the chair firmer. Let her sit, same chair.", nullptr, nullptr },
        { "lookk4", {},                                                                                                End::Time,        30,  0,  5,  kNeedSeated, "Cloak: into her body, or on the seat?", nullptr, "lookw" },
        { "upk4",   {},                                                                                                End::Up,          300, 0,  0,  kNeedNone,   "Let her stand up.", nullptr, nullptr },
        { "off",    {},                                                                                                End::Time,        10,  0,  0,  kNeedNone,   "Done. Which sit kept the cloak out?", nullptr, nullptr },
    };

    constexpr Step kHbskin3[] = {

        { "ready",   { {"hbModel",0}, {"hbZeta",0.7f}, {"hbOwnNetK",0}, {"hbOwnNetEdgeK",0} },     End::Time,  10,  0,  0,  kNeedNone, "Net test: undress Sofia", nullptr, nullptr },
        { "base",    { {"hbModel",1} },                                                            End::Next,  300, 0,  0,  kNeedNone, "Your base, stiffer. Poke a fingertip. Only there dents? pcwnext", nullptr, nullptr },
        { "bsweep",  {},                                                                           End::Next,  300, 0,  0,  kNeedNone, "Sweep in to out: slowly, then fast. Jagged edge? pcwnext", nullptr, nullptr },
        { "net2",    { {"hbOwnNetK",0.2f} },                                                       End::Next,  300, 0,  0,  kNeedNone, "Net on, soft. Poke one fingertip. Skin moves together? pcwnext", nullptr, nullptr },
        { "n2sweep", {},                                                                           End::Next,  300, 0,  0,  kNeedNone, "Net soft: sweep in to out, slowly, then fast. pcwnext", nullptr, nullptr },
        { "net3",    { {"hbOwnNetK",0.3f} },                                                       End::Next,  300, 0,  0,  kNeedNone, "Net firmer. Poke, then sweep slow and fast. Smoother? pcwnext", nullptr, nullptr },
        { "edge",    { {"hbOwnNetEdgeK",0.5f} },                                                   End::Next,  300, 0,  0,  kNeedNone, "Net firmer at the borders. Poke and sweep. Edge gone? pcwnext", nullptr, nullptr },
        { "net5",    { {"hbOwnNetK",0.5f}, {"hbOwnNetEdgeK",0} },                                  End::Next,  300, 0,  0,  kNeedNone, "Net firmest. Poke and sweep. Too stiff, dent too wide? pcwnext", nullptr, nullptr },
        { "down",    { {"hbOwnNetK",0.3f} },                                                       End::Next,  300, 0,  0,  kNeedNone, "Net firmer again. Knock her down, let her get up. pcwnext", nullptr, nullptr },
        { "off",     { {"hbOwnNetK",0}, {"hbOwnNetEdgeK",0} },                                     End::Time,  10,  0,  0,  kNeedNone, "Done. Which net step felt best?", nullptr, nullptr },
    };

    constexpr Step kLayout1[] = {

        { "ready",  { {"sbOwnSkinFollow",0}, {"sbLayoutShells",1}, {"sbLayoutSkinOutBase",0}, {"sbLayoutSkinOutMid",0}, {"sbLayoutSkinOutTip",0},
                      {"sbLayoutSkinOutNip",0}, {"sbLayoutDepthDials",1} },
                                                       End::Time,  15,  0,  0,  kNeedNone, "Layout B: undress Sofia", nullptr, nullptr },
        { "rest",   {},                                End::Time,  20,  0,  0,  kNeedNone, "Hands off. Does her breast look exactly as before?", nullptr, nullptr },
        { "lowout", {},                                End::Next,  300, 0,  0,  kNeedNone, "Fingertip lower outer side, slowly. Dent follows? pcwnext", nullptr, nullptr },
        { "under",  {},                                End::Next,  300, 0,  0,  kNeedNone, "Push up under the breast, outer half. Dent right there? pcwnext", nullptr, nullptr },
        { "skirt",  {},                                End::Next,  300, 0,  0,  kNeedNone, "Fingertip just below her lower outer edge. Smooth? pcwnext", nullptr, nullptr },
        { "outer",  {},                                End::Next,  300, 0,  0,  kNeedNone, "Fingertip on the outer side. Local dent? pcwnext", nullptr, nullptr },
        { "front",  {},                                End::Next,  300, 0,  0,  kNeedNone, "Fingertip around the nipple. Still feels right? pcwnext", nullptr, nullptr },
        { "contact", {},                               End::Next,  300, 0,  0,  kNeedNone, "Touch very slowly. Does skin move right at contact? pcwnext", nullptr, nullptr },
        { "out2",   { {"sbLayoutSkinOutBase",0.2f}, {"sbLayoutSkinOutMid",0.2f}, {"sbLayoutSkinOutTip",0.2f}, {"sbLayoutSkinOutNip",0.1f} },
                                                       End::Next,  300, 0,  0,  kNeedNone, "Pieces further out. Same slow touch. Too early? pcwnext", nullptr, nullptr },
        { "dials",  { {"sbLayoutSkinOutBase",0}, {"sbLayoutSkinOutMid",0}, {"sbLayoutSkinOutTip",0}, {"sbLayoutSkinOutNip",0},
                      {"sbLayoutDepthDials",0} },
                                                       End::Next,  300, 0,  0,  kNeedNone, "Your depth dials off. Bottom contact better? pcwnext", nullptr, nullptr },
        { "old",    { {"sbLayoutDepthDials",1}, {"sbLayoutShells",0} },
                                                       End::Next,  300, 0,  0,  kNeedNone, "Old pieces, same skin. Poke lower outer again. Worse? pcwnext", nullptr, nullptr },
        { "new",    { {"sbLayoutShells",1} },          End::Next,  300, 0,  0,  kNeedNone, "New pieces again. Better? pcwnext", nullptr, nullptr },
        { "sweep",  {},                                End::Next,  300, 0,  0,  kNeedNone, "Sweep your palm across her breast. Nipple stays right? pcwnext", nullptr, nullptr },
        { "jiggle", {},                                End::Next,  300, 0,  0,  kNeedNone, "Make her walk and jump. Bounce like before? pcwnext", nullptr, nullptr },
        { "arms",   {},                                End::Next,  300, 0,  0,  kNeedNone, "Arms down, hands off. Any twitch on the outer side? pcwnext", nullptr, nullptr },
        { "dress",  {},                                End::Next,  300, 0,  0,  kNeedNone, "Dress her, push. Clothes move as before? Undress. pcwnext", nullptr, nullptr },
        { "obody",  {},                                End::Next,  300, 0,  0,  kNeedNone, "Change her OBody preset, then poke again. pcwnext", nullptr, nullptr },
        { "away",   { {"sbOwnSkinFollow",1} },         End::Next,  300, 0,  0,  kNeedNone, "Walk far away. Do her breasts still bounce? pcwnext", nullptr, nullptr },
        { "off",    { {"sbOwnSkinFollow",0} },         End::Time,  10,  0,  0,  kNeedNone, "Done. Save, quit, restart with sbLayout 0 to compare.", nullptr, nullptr },
    };

    constexpr Step kHbskin4[] = {

        { "ready",  { {"hbModel",0}, {"hbZeta",0.7f}, {"hbOwnNetK",0.3f}, {"hbOwnNetEdgeK",0}, {"hbFriction",0.5f}, {"hbSlip",0}, {"hbFirmU",0},
                      {"hbOwnHipHold",0.4f} },
                                                                                                                       End::Time,  10,  0,  0,  kNeedNone, "Slip test: undress Sofia", nullptr, nullptr },
        { "base",   { {"hbModel",1} },                                                                                 End::Next,  300, 0,  0,  kNeedNone, "Your base, net on. Sweep both cheeks slow, then fast. pcwnext", nullptr, nullptr },
        { "netoff", { {"hbOwnNetK",0} },                                                                               End::Next,  300, 0,  0,  kNeedNone, "Net off. Same sweeps. Better or worse than net on? pcwnext", nullptr, nullptr },
        { "fric0",  { {"hbOwnNetK",0.3f}, {"hbFriction",0} },                                                          End::Next,  300, 0,  0,  kNeedNone, "Net on, hand slides now. Sweep again. Ball still rolls? pcwnext", nullptr, nullptr },
        { "slip",   { {"hbSlip",1} },                                                                                  End::Next,  300, 0,  0,  kNeedNone, "Slip on. Push one spot far sideways. Rolls under, back? pcwnext", nullptr, nullptr },
        { "push",   {},                                                                                                End::Next,  300, 0,  0,  kNeedNone, "Push her left hard, she steps right. Ball out? pcwnext", nullptr, nullptr },
        { "firm3",  { {"hbFirmU",3} },                                                                                 End::Next,  300, 0,  0,  kNeedNone, "Far swing firmer. Same hard push. Ball still out? pcwnext", nullptr, nullptr },
        { "firm2",  { {"hbFirmU",2} },                                                                                 End::Next,  300, 0,  0,  kNeedNone, "Firmer still. Same push. Better, or too stiff now? pcwnext", nullptr, nullptr },
        { "hip7",   { {"hbOwnHipHold",0.7f} },                                                                         End::Next,  300, 0,  0,  kNeedNone, "Outer edge follows more. Same push. Hip bulges now? pcwnext", nullptr, nullptr },
        { "wall",   {},                                                                                                End::Next,  300, 0,  0,  kNeedNone, "Fingers in her cleft, spread the cheeks. Wall still? pcwnext", nullptr, nullptr },
        { "sit",    {},                                                                                                End::Next,  300, 0,  0,  kNeedNone, "Let her sit on a chair. Butt on the seat right? pcwnext", nullptr, nullptr },
        { "off",    { {"hbFriction",0.5f}, {"hbSlip",0}, {"hbFirmU",0}, {"hbOwnHipHold",0.4f} },                       End::Time,  10,  0,  0,  kNeedNone, "Done. Up to which step was it best?", nullptr, nullptr },
    };

    constexpr Step kAnus1[] = {

        { "ready",  { {"hbModel",0} },             End::Time,  10,  0,  0,  kNeedNone, "Anus skin test: undress Sofia.", nullptr, nullptr },
        { "rest",   { {"hbModel",1} },             End::Time,  20,  0,  0,  kNeedNone, "Hands off. Does her butt look exactly as before?", nullptr, nullptr },
        { "spread", {},                            End::Next,  300, 0,  0,  kNeedNone, "Fingers in her cleft, push each cheek out. Wall moves now? pcwnext", nullptr, nullptr },
        { "rim",    {},                            End::Next,  300, 0,  0,  kNeedNone, "Watch the opening while spreading. Same as before? pcwnext", nullptr, nullptr },
        { "sit",    {},                            End::Next,  300, 0,  0,  kNeedNone, "Let her sit, then stand. Anything odd near the anus? pcwnext", nullptr, nullptr },
        { "off",    {},                            End::Time,  10,  0,  0,  kNeedNone, "Done. Better than the old wall?", nullptr, nullptr },
    };

    constexpr Step kAll1[] = {

        { "ready",  { {"sbOwnSkinCensus",1}, {"sbOwnSkinFollowPlayer",0} },        End::Time,  10,  0,  0,  kNeedNone, "Everyone test: town with Sofia.", nullptr, nullptr },
        { "sofia",  {},                                                            End::Next,  300, 0,  0,  kNeedNone, "Poke Sofia's breast and butt. Same as before? pcwnext", nullptr, nullptr },
        { "gt",     {},                                                            End::Next,  300, 0,  0,  kNeedNone, "Undress a woman with the default body. Poke her breast. pcwnext", nullptr, nullptr },
        { "other",  {},                                                            End::Next,  300, 0,  0,  kNeedNone, "Undress another follower. Poke breast and butt. Dents? pcwnext", nullptr, nullptr },
        { "walk",   {},                                                            End::Next,  300, 0,  0,  kNeedNone, "Walk with them. Do breasts and butts bounce? pcwnext", nullptr, nullptr },
        { "far",    {},                                                            End::Next,  300, 0,  0,  kNeedNone, "Walk thirty steps away. Still bouncing from afar? pcwnext", nullptr, nullptr },
        { "obody",  {},                                                            End::Next,  300, 0,  0,  kNeedNone, "Change one woman's OBody preset. Still fine? pcwnext", nullptr, nullptr },
        { "dress",  {},                                                            End::Next,  300, 0,  0,  kNeedNone, "Dress her, then undress her. Anything odd? pcwnext", nullptr, nullptr },
        { "crowd",  {},                                                            End::Next,  300, 0,  0,  kNeedNone, "Stand among many women. Any stutter? pcwnext", nullptr, nullptr },
        { "me",     { {"sbOwnSkinFollowPlayer",1} },                               End::Next,  300, 0,  0,  kNeedNone, "If you play a woman: look down or in a mirror. pcwnext", nullptr, nullptr },
        { "back",   { {"sbOwnSkinCensus",0}, {"sbOwnSkinFollowPlayer",1} },        End::Time,  10,  0,  0,  kNeedNone, "Done. Save, reload, look at them again.", nullptr, nullptr },
    };

    constexpr Step kCore1[] = {

        { "ready",  { {"hbOwnCore",0}, {"hbFriction",0.5f}, {"hbSlip",0}, {"hbCoreRoot",0}, {"hbCoreBox",0} },  End::Time,  10,  0,  0,  kNeedNone, "Core test: undress Sofia.", nullptr, nullptr },
        { "off",    {},                                                                                          End::Next,  300, 0,  0,  kNeedNone, "Core off. Palm her butt, swipe a finger, poke one spot. pcwnext", nullptr, nullptr },
        { "stiff",  { {"hbOwnCore",1} },                                                                         End::Next,  300, 0,  0,  kNeedNone, "Stiff core on. Palm, swipe, poke. Cheek moves as one? pcwnext", nullptr, nullptr },
        { "slip",   { {"hbFriction",0}, {"hbSlip",1} },                                                          End::Next,  300, 0,  0,  kNeedNone, "Stiff core with slip. Swipe: ball rolls with your hand? pcwnext", nullptr, nullptr },
        { "push",   { {"hbFriction",0.5f}, {"hbSlip",0} },                                                       End::Next,  300, 0,  0,  kNeedNone, "Push her sideways, let her snap back. Cheek past skin? pcwnext", nullptr, nullptr },
        { "getup",  {},                                                                                          End::Next,  300, 0,  0,  kNeedNone, "Knock her down, let her get up. Butt settles right? pcwnext", nullptr, nullptr },
        { "roots",  { {"hbCoreRoot",1} },                                                                        End::Next,  300, 0,  0,  kNeedNone, "Edges tied to her. Push, let her snap back. Cheek out? pcwnext", nullptr, nullptr },
        { "rootup", {},                                                                                          End::Next,  300, 0,  0,  kNeedNone, "Edges still tied. Knock her down, get up. Edges whip? pcwnext", nullptr, nullptr },
        { "noroot", { {"hbCoreRoot",0} },                                                                        End::Next,  300, 0,  0,  kNeedNone, "Roots off. Same push. Better or worse? pcwnext", nullptr, nullptr },
        { "box",    { {"hbCoreBox",1} },                                                                         End::Next,  300, 0,  0,  kNeedNone, "Box on. Palm in deep, push hard. Cheek stops early? pcwnext", nullptr, nullptr },
        { "nobox",  { {"hbCoreBox",0} },                                                                         End::Next,  300, 0,  0,  kNeedNone, "Box off. Same push. Which one felt right? pcwnext", nullptr, nullptr },
        { "back",   { {"hbOwnCore",0} },                                                                         End::Time,  10,  0,  0,  kNeedNone, "Core off again. Palm and swipe to compare.", nullptr, nullptr },
    };

    constexpr Step kGt1[] = {

        { "ready",   { {"sbOwnSkinCensus",1}, {"sbAuto",1} }, End::Time, 10, 0,  0,  kNeedNone, "GT test: default-body woman.", nullptr, nullptr },
        { "naked",   {},                                End::Next,  300, 0,  0,  kNeedNone, "Undress her. Poke breast and butt. Dents and bounce? pcwnext", nullptr, nullptr },
        { "suit",    {},                                End::Next,  300, 0,  0,  kNeedNone, "Give her In The Nude. Poke a breast. Same dents? pcwnext", nullptr, nullptr },
        { "pierce",  {},                                End::Next,  300, 0,  0,  kNeedNone, "Suit off, Barbell Anchor on. Poke: it stays on? pcwnext", nullptr, nullptr },
        { "norig",   { {"sbAuto",0} },                  End::Next,  300, 0,  0,  kNeedNone, "Havok breast OFF. She walks: breast and piercing bounce? pcwnext", nullptr, nullptr },
        { "chain",   { {"sbAuto",1} },                  End::Next,  300, 0,  0,  kNeedNone, "Put a 3BA top on her. Moves with her breast? pcwnext", nullptr, nullptr },
        { "undress", {},                                End::Next,  300, 0,  0,  kNeedNone, "Undress her fully. Still bounces, nothing stuck? pcwnext", nullptr, nullptr },
        { "walk",    {},                                End::Next,  300, 0,  0,  kNeedNone, "Let her walk and bend. Any spike or hole? pcwnext", nullptr, nullptr },
        { "back",    { {"sbOwnSkinCensus",0}, {"sbAuto",1} }, End::Time, 10, 0,  0,  kNeedNone, "Done. Save, reload, look at her again.", nullptr, nullptr },
    };

    constexpr Step kShell1[] = {

        { "ready",  { {"hbLayoutV2",1}, {"hbOwnPlace",1}, {"hbOwnAxial",0}, {"hbInner",0}, {"hbOwnRimHold",1}, {"hbOwnLeashTanU",0.5f}, {"hbBlockerEdge",0}, {"hbGradient",0}, {"hbWcFit",0}, {"hbInnerRingK",0.6f}, {"hbOwnRoomSoftU",1.2f}, {"hbOwnRoomMedU",0.9f}, {"hbOwnRoomFirmU",0.5f}, {"hbOwnTieSoft",0.45f}, {"hbOwnTieMed",0.6f}, {"hbOwnTieFirm",0.8f} },  End::Time,  10,  0,  0,  kNeedNone, "Shell test: undress Sofia.", nullptr, nullptr },
        { "place",  {},                                                                                                              End::Next,  300, 0,  0,  kNeedNone, "Your new capsules on her skin. Poke around. Fits her? pcwnext", nullptr, nullptr },
        { "axial",  { {"hbOwnAxial",1} },                                                                                            End::Next,  300, 0,  0,  kNeedNone, "Inward only. Slide a finger. Skin still twists? pcwnext", nullptr, nullptr },
        { "slip",   { {"hbOwnRoomSoftU",1.8f}, {"hbOwnRoomMedU",1.35f}, {"hbOwnRoomFirmU",0.75f}, {"hbOwnTieSoft",0.34f}, {"hbOwnTieMed",0.45f}, {"hbOwnTieFirm",0.6f}, {"hbOwnLeashTanU",0.2f} }, End::Next, 300, 0, 0, kNeedNone, "More slip, no sideways. Push up from below. Straight up? pcwnext", nullptr, nullptr },
        { "inner",  { {"hbInner",1}, {"hbOwnAxial",2} },                                                                             End::Next,  300, 0,  0,  kNeedNone, "Inner layer on. Push slowly deeper. Skin around follows? pcwnext", nullptr, nullptr },
        { "ring",   { {"hbInnerRingK",1} },                                                                                          End::Next,  300, 0,  0,  kNeedNone, "Stronger ring, same deep push. Too connected? pcwnext", nullptr, nullptr },
        { "drag",   { {"hbInnerRingK",0.6f} },                                                                                       End::Next,  300, 0,  0,  kNeedNone, "Slide a finger fast across. Whole cheek dragged? pcwnext", nullptr, nullptr },
        { "rim",    { {"hbOwnRimHold",0.3f} },                                                                                       End::Next,  300, 0,  0,  kNeedNone, "Fingers in her cleft, spread. Less stretch at the anus? pcwnext", nullptr, nullptr },
        { "grad",   { {"hbGradient",1} },                                                                                            End::Next,  300, 0,  0,  kNeedNone, "Your gradient: poke top, side, low inside. Firm to soft? pcwnext", nullptr, nullptr },
        { "edge",   { {"hbBlockerEdge",1} },                                                                                         End::Next,  300, 0,  0,  kNeedNone, "Poke her hip side and top. Finger stops at skin? pcwnext", nullptr, nullptr },
        { "wc",     { {"hbWcFit",1} },                                                                                               End::Next,  300, 0,  0,  kNeedNone, "Palm push. Her hair or cloth follows the cheek? pcwnext", nullptr, nullptr },
        { "getup",  {},                                                                                                              End::Next,  300, 0,  0,  kNeedNone, "Knock her down, let her get up. Anything odd? pcwnext", nullptr, nullptr },
        { "off",    { {"hbLayoutV2",1}, {"hbOwnPlace",1}, {"hbOwnAxial",0}, {"hbInner",0}, {"hbOwnRimHold",1}, {"hbOwnLeashTanU",0.5f}, {"hbBlockerEdge",0}, {"hbGradient",0}, {"hbWcFit",0}, {"hbInnerRingK",0.6f}, {"hbOwnRoomSoftU",1.2f}, {"hbOwnRoomMedU",0.9f}, {"hbOwnRoomFirmU",0.5f}, {"hbOwnTieSoft",0.45f}, {"hbOwnTieMed",0.6f}, {"hbOwnTieFirm",0.8f} },  End::Time,  10,  0,  0,  kNeedNone, "Done. Which step looked best?", nullptr, nullptr },
    };

    constexpr Step kButt2[] = {

        { "ready",  { {"hbTether",0}, {"hbTetherCheekU",2}, {"hbWcFitTurn",1}, {"hbWcFitTrustU",0}, {"hbHzUp",3.5f}, {"hbHzDn",8.5f}, {"hbZeta",0.7f}, {"hbZeta45",0.8f} },   End::Time,  10,  0,  0,  kNeedNone, "Butt tether test: undress her.", nullptr, nullptr },
        { "untied", {},                                                                                                                                                  End::Next,  300, 0,  0,  kNeedNone, "Tether off. Shove her hip to stumble. Watch outer cheek. pcwnext", nullptr, nullptr },
        { "tied",   { {"hbTether",1} },                                                                                                                                  End::Next,  300, 0,  0,  kNeedNone, "Tether on. Same stumble. Less fly-out, less twist? pcwnext", nullptr, nullptr },
        { "box15",  { {"hbTetherCheekU",1.5f} },                                                                                                                         End::Next,  300, 0,  0,  kNeedNone, "Stronger hold. Same stumble. Too stiff now? pcwnext", nullptr, nullptr },
        { "jig1",   { {"hbTetherCheekU",2}, {"hbHzUp",3}, {"hbHzDn",7}, {"hbZeta",0.5f}, {"hbZeta45",0.6f} },                                                            End::Next,  300, 0,  0,  kNeedNone, "More jiggle. Make her walk, run, jump. Better? pcwnext", nullptr, nullptr },
        { "jig2",   { {"hbHzUp",2.5f}, {"hbHzDn",6.5f} },                                                                                                                End::Next,  300, 0,  0,  kNeedNone, "Even more jiggle. Walk and jump again. Too much? pcwnext", nullptr, nullptr },
        { "touch",  {},                                                                                                                                                  End::Next,  300, 0,  0,  kNeedNone, "Poke, slide a finger, lift from below. Same as before? pcwnext", nullptr, nullptr },
        { "getup",  {},                                                                                                                                                  End::Next,  300, 0,  0,  kNeedNone, "Knock her down, let her get up. Anything odd? pcwnext", nullptr, nullptr },
        { "wc",     { {"hbWcFitTurn",0}, {"hbWcFitTrustU",4} },                                                                                                          End::Next,  300, 0,  0,  kNeedNone, "Collider calmer. Shove her butt with a held object. pcwnext", nullptr, nullptr },
        { "off",    { {"hbTether",0}, {"hbTetherCheekU",2}, {"hbWcFitTurn",1}, {"hbWcFitTrustU",0}, {"hbHzUp",3.5f}, {"hbHzDn",8.5f}, {"hbZeta",0.7f}, {"hbZeta45",0.8f} },   End::Time,  10,  0,  0,  kNeedNone, "Done. Which step looked best?", nullptr, nullptr },
    };

    constexpr Step kLip1[] = {

        { "ready",  { {"lipMorphShare",0.5f}, {"lipMorphDepthU",0.3f}, {"lipFallMs",150} },     End::Time,  10,  0,  0,  kNeedNone, "Lip test: stand by Sofia.", nullptr, nullptr },
        { "rest",   {},                                                                          End::Next,  300, 0,  0,  kNeedNone, "Talk to Sofia. Her lips at rest look normal? pcwnext", nullptr, nullptr },
        { "upper",  {},                                                                          End::Next,  300, 0,  0,  kNeedNone, "Fingertip on each upper lip spot. Lip lifts? pcwnext", nullptr, nullptr },
        { "lower",  {},                                                                          End::Next,  300, 0,  0,  kNeedNone, "Fingertip on each lower lip spot. Lip dips? pcwnext", nullptr, nullptr },
        { "push",   {},                                                                          End::Next,  300, 0,  0,  kNeedNone, "Push her lower lip down. Mouth opens a little? pcwnext", nullptr, nullptr },
        { "finger", {},                                                                          End::Next,  300, 0,  0,  kNeedNone, "Finger slowly between her lips. Lips part around it? pcwnext", nullptr, nullptr },
        { "kiss",   {},                                                                          End::Next,  300, 0,  0,  kNeedNone, "Kiss her. Lips dent, mouth opens as before? pcwnext", nullptr, nullptr },
        { "less",   { {"lipMorphShare",0.25f} },                                                 End::Next,  300, 0,  0,  kNeedNone, "Less mouth. Push her lower lip down again. Better? pcwnext", nullptr, nullptr },
        { "slow",   { {"lipMorphShare",0.5f}, {"lipFallMs",400} },                               End::Next,  300, 0,  0,  kNeedNone, "Slower return. Touch a lip, let go. Better? pcwnext", nullptr, nullptr },
        { "talk",   { {"lipFallMs",150} },                                                       End::Next,  300, 0,  0,  kNeedNone, "Hands away. Let Sofia talk 20 seconds. Lips calm? pcwnext", nullptr, nullptr },
        { "off",    { {"lipMorphShare",0.5f}, {"lipMorphDepthU",0.3f}, {"lipFallMs",150} },     End::Time,  10,  0,  0,  kNeedNone, "Done. Which step looked best?", nullptr, nullptr },
    };

    constexpr Step kLip2[] = {

        { "ready",  { {"lipPushV2",0}, {"lipApproach",0}, {"lipCapsFollowMorph",0}, {"lipTalkYield",0}, {"lipFwdShare",0.15f}, {"lipNeighbourK",0.4f}, {"lipApproachOpen",0.5f} },  End::Time,  10,  0,  0,  kNeedNone, "Lips v2: by Sofia.", nullptr, nullptr },
        { "talk",   { {"lipPushV2",1}, {"lipApproach",1}, {"lipCapsFollowMorph",1}, {"lipTalkYield",1} },                                               End::Next,  300, 0,  0,  kNeedNone, "Hands away, talk to Sofia. Lips calm, mouth normal? pcwnext", nullptr, nullptr },
        { "near",   {},                                                                                                                              End::Next,  300, 0,  0,  kNeedNone, "Finger slowly to her mouth. Opens half before touching? pcwnext", nullptr, nullptr },
        { "lower",  {},                                                                                                                              End::Next,  300, 0,  0,  kNeedNone, "Press each lower lip. Goes down, never in or up? pcwnext", nullptr, nullptr },
        { "upper",  {},                                                                                                                              End::Next,  300, 0,  0,  kNeedNone, "Press each upper lip. Goes up, never back? pcwnext", nullptr, nullptr },
        { "next",   {},                                                                                                                              End::Next,  300, 0,  0,  kNeedNone, "Press one lower lip. Its neighbours follow a bit? pcwnext", nullptr, nullptr },
        { "under",  {},                                                                                                                              End::Next,  300, 0,  0,  kNeedNone, "Push the lower lip up from below. No hook, no spread? pcwnext", nullptr, nullptr },
        { "inside", {},                                                                                                                              End::Next,  300, 0,  0,  kNeedNone, "Finger into her mouth. Lips part around it? pcwnext", nullptr, nullptr },
        { "fwd",    { {"lipFwdShare",0.3f} },                                                                                                        End::Next,  300, 0,  0,  kNeedNone, "More forward roll. Press the lower lip again. Better? pcwnext", nullptr, nullptr },
        { "less",   { {"lipFwdShare",0.15f}, {"lipApproachOpen",0.35f} },                                                                            End::Next,  300, 0,  0,  kNeedNone, "Less approach opening. Finger to her mouth again. Better? pcwnext", nullptr, nullptr },
        { "kiss",   { {"lipApproachOpen",0.5f} },                                                                                                    End::Next,  300, 0,  0,  kNeedNone, "Kiss her. Mouth opens fully as before? pcwnext", nullptr, nullptr },
        { "speak",  {},                                                                                                                              End::Next,  300, 0,  0,  kNeedNone, "Finger near her mouth while she talks. No opening? pcwnext", nullptr, nullptr },
        { "b83",    { {"lipPushV2",0}, {"lipApproach",0}, {"lipCapsFollowMorph",0} },                                                               End::Next,  300, 0,  0,  kNeedNone, "Old B83 push to compare. Press the lower lip. Worse? pcwnext", nullptr, nullptr },
        { "off",    { {"lipPushV2",0}, {"lipApproach",0}, {"lipCapsFollowMorph",0}, {"lipTalkYield",0}, {"lipFwdShare",0.15f}, {"lipNeighbourK",0.4f}, {"lipApproachOpen",0.5f} },  End::Time,  10,  0,  0,  kNeedNone, "Done. Which step looked best?", nullptr, nullptr },
    };

    constexpr Step kButt3[] = {

        { "ready",  { {"hbOwnAxial",2}, {"hbPlaceSkinU",-1} },          End::Time,  10,  0,  0,  kNeedNone, "Butt skin test: undress her.", nullptr, nullptr },
        { "axial2", {},                                                  End::Next,  300, 0,  0,  kNeedNone, "B83 write. Poke her inner bottom from behind. Moves late? pcwnext", nullptr, nullptr },
        { "skin",   { {"hbOwnAxial",3} },                                End::Next,  300, 0,  0,  kNeedNone, "Along her skin. Same poke. Moves sooner, right way? pcwnext", nullptr, nullptr },
        { "place",  { {"hbPlaceSkinU",0.05f} },                          End::Next,  300, 0,  0,  kNeedNone, "Shells on her skin. Same poke. Reacts at the skin? pcwnext", nullptr, nullptr },
        { "around", {},                                                  End::Next,  300, 0,  0,  kNeedNone, "Poke lower inner, then her hip. Direction looks right? pcwnext", nullptr, nullptr },
        { "drag",   {},                                                  End::Next,  300, 0,  0,  kNeedNone, "Slide a finger, lift from below. No sideways smear? pcwnext", nullptr, nullptr },
        { "jiggle", {},                                                  End::Next,  300, 0,  0,  kNeedNone, "Shove her to stumble, walk, jump. Jiggle as liked? pcwnext", nullptr, nullptr },
        { "ab",     { {"hbOwnAxial",2} },                                End::Next,  300, 0,  0,  kNeedNone, "B83 write, shells on skin. Poke again. Worse? pcwnext", nullptr, nullptr },
        { "off",    { {"hbOwnAxial",2}, {"hbPlaceSkinU",-1} },          End::Time,  10,  0,  0,  kNeedNone, "Done. Which step looked best?", nullptr, nullptr },
    };

    constexpr Step kLip3[] = {

        { "ready",  { {"lipPushV3",0}, {"lipPushV2",0}, {"lipApproach",0}, {"lipCapsFollowMorph",0}, {"lipTalkYield",0}, {"lipUpShare",0.3f}, {"lipDownShare",1}, {"lipMorphHold",0}, {"lipNeighbourK",0.4f} },  End::Time,  10,  0,  0,  kNeedNone, "Lips v3: by Sofia.", nullptr, nullptr },
        { "talk",   { {"lipPushV3",1}, {"lipTalkYield",1}, {"lipCapsFollowMorph",1} },                                                           End::Next,  300, 0,  0,  kNeedNone, "Hands away, talk to Sofia. Lips calm, mouth normal? pcwnext", nullptr, nullptr },
        { "hold5",  { {"lipMorphHold",0.5f} },                                                                                                    End::Next,  300, 0,  0,  kNeedNone, "Hands away. Mouth held half open. Lips parted? pcwnext", nullptr, nullptr },
        { "hold1",  { {"lipMorphHold",1} },                                                                                                       End::Next,  300, 0,  0,  kNeedNone, "Hands away. Mouth held fully open. Lips parted? pcwnext", nullptr, nullptr },
        { "near",   { {"lipMorphHold",0}, {"lipApproach",1} },                                                                                    End::Next,  300, 0,  0,  kNeedNone, "Finger slowly to her mouth. Opens before touching? pcwnext", nullptr, nullptr },
        { "lower",  {},                                                                                                                              End::Next,  300, 0,  0,  kNeedNone, "Press each lower lip down. Goes down only? pcwnext", nullptr, nullptr },
        { "upper",  {},                                                                                                                              End::Next,  300, 0,  0,  kNeedNone, "Lift each upper lip from below. Rises a little only? pcwnext", nullptr, nullptr },
        { "part",   {},                                                                                                                              End::Next,  300, 0,  0,  kNeedNone, "Finger slowly between her lips. Both lips part? pcwnext", nullptr, nullptr },
        { "back",   {},                                                                                                                              End::Next,  300, 0,  0,  kNeedNone, "Press straight back on her lips. Little or no move? pcwnext", nullptr, nullptr },
        { "up5",    { {"lipUpShare",0.5f} },                                                                                                      End::Next,  300, 0,  0,  kNeedNone, "More upper lift. Finger between her lips again. Better? pcwnext", nullptr, nullptr },
        { "kiss",   { {"lipUpShare",0.3f} },                                                                                                      End::Next,  300, 0,  0,  kNeedNone, "Kiss her. Mouth opens, lips part? pcwnext", nullptr, nullptr },
        { "speak",  {},                                                                                                                              End::Next,  300, 0,  0,  kNeedNone, "Finger near her mouth while she talks. No opening? pcwnext", nullptr, nullptr },
        { "b84",    { {"lipPushV3",0}, {"lipPushV2",1} },                                                                                         End::Next,  300, 0,  0,  kNeedNone, "Old B84 push to compare. Finger between lips. Worse? pcwnext", nullptr, nullptr },
        { "off",    { {"lipPushV3",0}, {"lipPushV2",0}, {"lipApproach",0}, {"lipCapsFollowMorph",0}, {"lipTalkYield",0}, {"lipUpShare",0.3f}, {"lipDownShare",1}, {"lipMorphHold",0}, {"lipNeighbourK",0.4f} },  End::Time,  10,  0,  0,  kNeedNone, "Done. Which step looked best?", nullptr, nullptr },
    };

    constexpr Step kButt4[] = {

        { "ready",   { {"hbNeighbourShare",0}, {"hbOwnAxial",3}, {"hbPlaceSkinU",0.05f} },   End::Time,  10,  0,  0,  kNeedNone, "Butt share test: undress her.", nullptr, nullptr },
        { "none",    {},                                                                       End::Next,  300, 0,  0,  kNeedNone, "No share. Poke one shell, watch its neighbours. pcwnext", nullptr, nullptr },
        { "half",    { {"hbNeighbourShare",0.5f} },                                          End::Next,  300, 0,  0,  kNeedNone, "Half share. Same poke. Neighbours sink half? pcwnext", nullptr, nullptr },
        { "quarter", { {"hbNeighbourShare",0.25f} },                                         End::Next,  300, 0,  0,  kNeedNone, "Quarter share. Same poke. Better than half? pcwnext", nullptr, nullptr },
        { "two",     { {"hbNeighbourShare",0.5f} },                                          End::Next,  300, 0,  0,  kNeedNone, "Half share. Poke two shells side by side. Not doubled? pcwnext", nullptr, nullptr },
        { "drag",    {},                                                                       End::Next,  300, 0,  0,  kNeedNone, "Slide a finger across her butt. Smooth, no pops? pcwnext", nullptr, nullptr },
        { "jiggle",  {},                                                                       End::Next,  300, 0,  0,  kNeedNone, "Shove her to stumble, walk, jump. Jiggle as liked? pcwnext", nullptr, nullptr },
        { "off",     { {"hbNeighbourShare",0}, {"hbOwnAxial",3}, {"hbPlaceSkinU",0.05f} },   End::Time,  10,  0,  0,  kNeedNone, "Done. Which step looked best?", nullptr, nullptr },
    };

    constexpr Step kLip4[] = {

        { "ready",   { {"lipPushV3",1}, {"lipPushV2",0}, {"lipApproach",0}, {"lipCapsFollowMorph",1}, {"lipTalkYield",1}, {"lipUpShare",0.3f}, {"lipDownShare",1}, {"lipMorphHold",0}, {"lipNeighbourK",0.4f}, {"lipDirV4",0}, {"lipShareV4",0}, {"lipShareK",0.5f}, {"lipMouthSensor",0}, {"lipPartStartU",0.15f}, {"lipPartFullU",0.6f}, {"mouthTeethAah",0.5f}, {"lipSensorNearU",0.5f} },  End::Time,  10,  0,  0,  kNeedNone, "Lips v4: by Sofia.", nullptr, nullptr },
        { "talk",    {},                                                         End::Next,  300, 0,  0,  kNeedNone, "Hands away, talk to Sofia. Lips calm, mouth normal? pcwnext", nullptr, nullptr },
        { "dir",     { {"lipDirV4",1} },                                         End::Next,  300, 0,  0,  kNeedNone, "His directions. Touch centre, side, far lips. Right way? pcwnext", nullptr, nullptr },
        { "stretch", {},                                                         End::Next,  300, 0,  0,  kNeedNone, "Finger at her mouth corner, move left, right. Stretches? pcwnext", nullptr, nullptr },
        { "share",   { {"lipShareV4",1} },                                       End::Next,  300, 0,  0,  kNeedNone, "Half share. Push one lip. Neighbours follow half? pcwnext", nullptr, nullptr },
        { "share25", { {"lipShareK",0.25f} },                                    End::Next,  300, 0,  0,  kNeedNone, "Quarter share. Same push. Better than half? pcwnext", nullptr, nullptr },
        { "teeth",   { {"lipShareK",0.5f}, {"lipMouthSensor",1} },               End::Next,  300, 0,  0,  kNeedNone, "Sensors on. Part her lips slowly. Teeth open first? pcwnext", nullptr, nullptr },
        { "full",    {},                                                         End::Next,  300, 0,  0,  kNeedNone, "Part her lips further. Mouth opens fully? pcwnext", nullptr, nullptr },
        { "sensor",  {},                                                         End::Next,  300, 0,  0,  kNeedNone, "Finger into her mouth entrance. Opens fully at once? pcwnext", nullptr, nullptr },
        { "kiss",    {},                                                         End::Next,  300, 0,  0,  kNeedNone, "Kiss her. Mouth opens fully, lips part? pcwnext", nullptr, nullptr },
        { "speak",   {},                                                         End::Next,  300, 0,  0,  kNeedNone, "Finger near her mouth while she talks. No opening? pcwnext", nullptr, nullptr },
        { "b85",     { {"lipDirV4",0}, {"lipShareV4",0}, {"lipMouthSensor",0} }, End::Next,  300, 0,  0,  kNeedNone, "Old B85 lips to compare. Part her lips. Worse? pcwnext", nullptr, nullptr },
        { "off",     { {"lipPushV3",1}, {"lipPushV2",0}, {"lipApproach",0}, {"lipCapsFollowMorph",1}, {"lipTalkYield",1}, {"lipUpShare",0.3f}, {"lipDownShare",1}, {"lipMorphHold",0}, {"lipNeighbourK",0.4f}, {"lipDirV4",0}, {"lipShareV4",0}, {"lipShareK",0.5f}, {"lipMouthSensor",0}, {"lipPartStartU",0.15f}, {"lipPartFullU",0.6f}, {"mouthTeethAah",0.5f}, {"lipSensorNearU",0.5f} },  End::Time,  10,  0,  0,  kNeedNone, "Done. Which step looked best?", nullptr, nullptr },
    };

    constexpr Step kButt5[] = {

        { "ready",   { {"hbSkinComposed",0}, {"hbOwnRebuild",0}, {"hbOwnAxial",3}, {"hbPlaceSkinU",0.05f}, {"hbNeighbourShare",0.5f} },  End::Time,  10,  0,  0,  kNeedNone, "Butt skin test: strip Sofia fully.", nullptr, nullptr },
        { "file",    {},                                                         End::Next,  300, 0,  0,  kNeedNone, "Old file skin. Poke Sofia's butt. Moves too deep? pcwnext", nullptr, nullptr },
        { "drawn",   { {"hbSkinComposed",1} },                                   End::Next,  300, 0,  0,  kNeedNone, "Her drawn skin now. Same poke. Moves at her skin? pcwnext", nullptr, nullptr },
        { "poke",    {},                                                         End::Next,  300, 0,  0,  kNeedNone, "Poke all over both cheeks. Even, no early move? pcwnext", nullptr, nullptr },
        { "drag",    {},                                                         End::Next,  300, 0,  0,  kNeedNone, "Slide a finger across her butt. Smooth, no pops? pcwnext", nullptr, nullptr },
        { "zora",    { {"hbOwnRebuild",1} },                                     End::Next,  300, 0,  0,  kNeedNone, "Rebuild on. Go to Zora dressed, then undress her. pcwnext", nullptr, nullptr },
        { "zpoke",   {},                                                         End::Next,  300, 0,  0,  kNeedNone, "Poke Zora's butt. Moves at her skin, no early move? pcwnext", nullptr, nullptr },
        { "redress", {},                                                         End::Next,  300, 0,  0,  kNeedNone, "Dress Zora, then undress her again. Still right? pcwnext", nullptr, nullptr },
        { "off",     { {"hbSkinComposed",0}, {"hbOwnRebuild",0}, {"hbOwnAxial",3}, {"hbPlaceSkinU",0.05f}, {"hbNeighbourShare",0.5f} },  End::Time,  10,  0,  0,  kNeedNone, "Done. Which step looked best?", nullptr, nullptr },
    };

    constexpr Step kLip5[] = {

        { "ready",   { {"lipPushV3",1}, {"lipPushV2",0}, {"lipApproach",0}, {"lipCapsFollowMorph",1}, {"lipTalkYield",1}, {"lipUpShare",0.3f}, {"lipDownShare",1}, {"lipMorphHold",0}, {"lipNeighbourK",0.4f}, {"lipDirV4",0}, {"lipShareV4",0}, {"lipShareK",0.5f}, {"lipMouthSensor",0}, {"lipPartStartU",0.15f}, {"lipPartFullU",0.6f}, {"mouthTeethAah",0.5f}, {"lipSensorNearU",0.5f}, {"lipTouchFollow",0}, {"lipTeethFirst",0}, {"lipSlideDir",0} },  End::Time,  10,  0,  0,  kNeedNone, "Lips five fixes: by Sofia.", nullptr, nullptr },
        { "base",    { {"lipDirV4",1}, {"lipShareV4",1}, {"lipMouthSensor",1} },  End::Next,  300, 0,  0,  kNeedNone, "B86 lips. Press her lower lip as her mouth opens. pcwnext", nullptr, nullptr },
        { "follow",  { {"lipTouchFollow",1} },                                  End::Next,  300, 0,  0,  kNeedNone, "Touch follows. Same press. Lip drops away, then pushes? pcwnext", nullptr, nullptr },
        { "teeth",   { {"lipTeethFirst",1} },                                   End::Next,  300, 0,  0,  kNeedNone, "Teeth first. Part her lips slowly. Teeth before full? pcwnext", nullptr, nullptr },
        { "entry",   {},                                                         End::Next,  300, 0,  0,  kNeedNone, "Finger into her mouth. Teeth first, full only deeper? pcwnext", nullptr, nullptr },
        { "slide",   { {"lipSlideDir",1} },                                     End::Next,  300, 0,  0,  kNeedNone, "Slide. Press, slide left and right. Corners stretch more? pcwnext", nullptr, nullptr },
        { "corner",  {},                                                         End::Next,  300, 0,  0,  kNeedNone, "Corner map (lipCornerMap 1 at start). Corners better? pcwnext", nullptr, nullptr },
        { "teeth75", { {"mouthTeethAah",0.75f} },                               End::Next,  300, 0,  0,  kNeedNone, "Teeth 0.75. Part her lips. Lower teeth lower, chin fine? pcwnext", nullptr, nullptr },
        { "teeth100", { {"mouthTeethAah",1} },                                  End::Next,  300, 0,  0,  kNeedNone, "Teeth 1.0. Part her lips. Too wide? Chin fine? pcwnext", nullptr, nullptr },
        { "speak",   {},                                                         End::Next,  300, 0,  0,  kNeedNone, "Push her lips while she talks. Still pushable? pcwnext", nullptr, nullptr },
        { "off",     { {"lipPushV3",1}, {"lipPushV2",0}, {"lipApproach",0}, {"lipCapsFollowMorph",1}, {"lipTalkYield",1}, {"lipUpShare",0.3f}, {"lipDownShare",1}, {"lipMorphHold",0}, {"lipNeighbourK",0.4f}, {"lipDirV4",0}, {"lipShareV4",0}, {"lipShareK",0.5f}, {"lipMouthSensor",0}, {"lipPartStartU",0.15f}, {"lipPartFullU",0.6f}, {"mouthTeethAah",0.5f}, {"lipSensorNearU",0.5f}, {"lipTouchFollow",0}, {"lipTeethFirst",0}, {"lipSlideDir",0} },  End::Time,  10,  0,  0,  kNeedNone, "Done. Which step looked best?", nullptr, nullptr },
    };

    constexpr Step kChoke1[] = {

        { "ready",    { {"apiChoke",1}, {"apiLog",1} },          End::Time,  20,  0,  0,  kNeedNone, "Solli in front of you, both hands free.", nullptr, nullptr },
        { "throat",   {},                                        End::Next,  300, 0,  0,  kNeedNone, "Right hand: grab her throat, squeeze 5 s, let go. pcwnext", nullptr, nullptr },
        { "side",     {},                                        End::Next,  300, 0,  0,  kNeedNone, "Right hand: grab only the side of her neck. pcwnext", nullptr, nullptr },
        { "necklace", {},                                        End::Next,  300, 0,  0,  kNeedNone, "Fingertips on her necklace, no grab. Then pcwnext", nullptr, nullptr },
        { "slip",     {},                                        End::Next,  300, 0,  0,  kNeedNone, "Grab her throat, slide to her shoulder, keep holding. pcwnext", nullptr, nullptr },
        { "left",     {},                                        End::Next,  300, 0,  0,  kNeedNone, "Left hand: grab her throat, squeeze 5 s, let go. pcwnext", nullptr, nullptr },
        { "off",      { {"apiChoke",0} },                        End::Next,  300, 0,  0,  kNeedNone, "Choke signal off. Grab her throat again: no choke. pcwnext", nullptr, nullptr },
        { "done",     {},                                        End::Time,  10,  0,  0,  kNeedNone, "Done. First squeeze started it? Side, necklace quiet?", nullptr, nullptr },
    };

    constexpr Step kChoke2[] = {

        { "ready",    { {"apiChoke",1}, {"apiChokePalm",1}, {"apiChokeHud",1}, {"apiLog",1} },          End::Time,  20,  0,  0,  kNeedNone, "Solli in front of you.", nullptr, nullptr },
        { "good",     {},                                                                                End::Next,  300, 0,  0,  kNeedNone, "Palm on her throat, fingers round her neck. Squeeze 5 s. pcwnext", nullptr, nullptr },
        { "chin",     {},                                                                                End::Next,  300, 0,  0,  kNeedNone, "Hold her chin and jaw only. Squeeze 5 s, let go. pcwnext", nullptr, nullptr },
        { "chest",    {},                                                                                End::Next,  300, 0,  0,  kNeedNone, "Grab her upper chest by the neck. Hold 5 s. pcwnext", nullptr, nullptr },
        { "mouth",    {},                                                                                End::Next,  300, 0,  0,  kNeedNone, "Hand over her mouth and jaw. Hold 5 s. pcwnext", nullptr, nullptr },
        { "side",     {},                                                                                End::Next,  300, 0,  0,  kNeedNone, "Side grab like step 2 last time. Hold 5 s. pcwnext", nullptr, nullptr },
        { "left",     {},                                                                                End::Next,  300, 0,  0,  kNeedNone, "Left hand: palm on her throat, squeeze 5 s. pcwnext", nullptr, nullptr },
        { "free",     {},                                                                                End::Next,  300, 0,  0,  kNeedNone, "Try any grabs. A message shows when the choke is on. pcwnext", nullptr, nullptr },
        { "off",      { {"apiChokePalm",0}, {"apiChokeHud",0} },                                         End::Time,  10,  0,  0,  kNeedNone, "Done. Which grabs should count as a choke?", nullptr, nullptr },
    };

    constexpr Step kChoke3[] = {

        { "ready",    { {"apiChoke",1}, {"apiChokeOrder",1}, {"apiChokePalm",1}, {"apiChokeHud",1}, {"apiLog",1} },          End::Time,  20,  0,  0,  kNeedNone, "Solli near you. Shadow test.", nullptr, nullptr },
        { "right",    {},                                                                                                   End::Next,  300, 0,  0,  kNeedNone, "Right hand, front: thumb on her right, fingers her left. pcwnext", nullptr, nullptr },
        { "left",     {},                                                                                                   End::Next,  300, 0,  0,  kNeedNone, "Left hand, front: thumb on her left, fingers her right. pcwnext", nullptr, nullptr },
        { "side",     {},                                                                                                   End::Next,  300, 0,  0,  kNeedNone, "Side wrap: palm on her shoulder, thumb across her throat. pcwnext", nullptr, nullptr },
        { "thumb",    {},                                                                                                   End::Next,  300, 0,  0,  kNeedNone, "Thumb pressed on her throat front, palm on her chest. pcwnext", nullptr, nullptr },
        { "chin",     {},                                                                                                   End::Next,  300, 0,  0,  kNeedNone, "Hold her chin and jaw only. Squeeze 5 s, let go. pcwnext", nullptr, nullptr },
        { "collar",   {},                                                                                                   End::Next,  300, 0,  0,  kNeedNone, "Palm on her collarbone and upper chest by the neck. pcwnext", nullptr, nullptr },
        { "free",     {},                                                                                                   End::Next,  300, 0,  0,  kNeedNone, "Free grabs. The headset shows the strict rule's answer. pcwnext", nullptr, nullptr },
        { "eright",   { {"apiChokeOrder",2} },                                                                              End::Next,  300, 0,  0,  kNeedNone, "STRICT now. Right hand front choke again. Choke ON shown? pcwnext", nullptr, nullptr },
        { "eleft",    {},                                                                                                   End::Next,  300, 0,  0,  kNeedNone, "Strict. Left hand front choke again. Choke ON shown? pcwnext", nullptr, nullptr },
        { "eside",    {},                                                                                                   End::Next,  300, 0,  0,  kNeedNone, "Strict. Side wrap again, palm on her shoulder. No choke? pcwnext", nullptr, nullptr },
        { "ethumb",   {},                                                                                                   End::Next,  300, 0,  0,  kNeedNone, "Strict. Thumb on throat, palm on her chest. No choke? pcwnext", nullptr, nullptr },
        { "echin",    {},                                                                                                   End::Next,  300, 0,  0,  kNeedNone, "Strict. Hold her chin and jaw again. No choke? pcwnext", nullptr, nullptr },
        { "ecollar",  {},                                                                                                   End::Next,  300, 0,  0,  kNeedNone, "Strict. Palm on her collarbone and chest. No choke? pcwnext", nullptr, nullptr },
        { "efree",    {},                                                                                                   End::Next,  300, 0,  0,  kNeedNone, "Strict. Try any grabs. Choke ON only on real chokes? pcwnext", nullptr, nullptr },
        { "off",      { {"apiChokeOrder",0}, {"apiChokePalm",0}, {"apiChokeHud",0} },                                      End::Time,  10,  0,  0,  kNeedNone, "Done. Which strict answers were wrong?", nullptr, nullptr },
    };

    constexpr Step kHug8[] = {

        { "ready",  { {"rwHugRows",0}, {"rwHugRowsDev",0}, {"rwHugRowsFit",0}, {"rwHugVote",1}, {"wcHipTagB",48} }, End::Time,  20,  0,  0,  kNeedNone, "Zora in the DX robe near you. Watch the groin.", nullptr, nullptr },
        { "today",  {},                                                                                           End::Next,  300, 0,  0,  kNeedNone, "Today's hug vote. Loin cloth pushed out at the groin? pcwnext", nullptr, nullptr },
        { "rows",   { {"rwHugRows",1}, {"rwHugRowsDev",1}, {"rwHugRowsFit",1} },                                  End::Next,  300, 0,  0,  kNeedNone, "Waist and butt rows half a unit inside. Calmer? pcwnext", nullptr, nullptr },
        { "front",  { {"rwHugRowsFit",2} },                                                                      End::Next,  300, 0,  0,  kNeedNone, "Groin row inside her skin too. Groin calmer now? pcwnext", nullptr, nullptr },
        { "names",  { {"rwHugVote",0} },                                                                         End::Next,  300, 0,  0,  kNeedNone, "Region vote off, names only. Rest of body fine? pcwnext", nullptr, nullptr },
        { "ignore", { {"rwHugRowsDev",4} },                                                                      End::Time,  10,  0,  0,  kNeedNone, "Bad names sent on purpose. Nothing should change.", nullptr, nullptr },
        { "empty",  { {"rwHugRowsDev",5} },                                                                      End::Time,  10,  0,  0,  kNeedNone, "Empty list sent: her rows back to today's fit.", nullptr, nullptr },
        { "top",    { {"rwHugVote",1}, {"rwHugRowsDev",3} },                                                    End::Next,  300, 0,  0,  kNeedNone, "Auri in the Derketo top near you. Chest calmer? pcwnext", nullptr, nullptr },
        { "off",    { {"rwHugRows",0}, {"rwHugRowsDev",0}, {"rwHugRowsFit",0}, {"rwHugVote",1} },              End::Time,  10,  0,  0,  kNeedNone, "Done. Best: today, rows, groin, or names only?", nullptr, nullptr },
    };

    constexpr Step kButt9[] = {

        { "ready",   { {"hbSkinComposed",1}, {"hbOwnRebuild",1}, {"hbDeepSolve",1}, {"hbShareTouchOnly",1}, {"hbShareSigned",0}, {"hbOwnAxial",3}, {"hbPlaceSkinU",0.05f}, {"hbNeighbourShare",0.5f}, {"hbHzMed",8}, {"hbOwnCleftHold",1}, {"hbCleftPair",0}, {"hbModel",1}, {"hbRestTrace",1}, {"hbCleftTrace",1}, {"hbCleftOpen",0}, {"hbSpinTrace",1}, {"hbSpinDampHz",0}, {"hbShellSpinDamp",0}, {"hbShellGrav",0.1f} },  End::Time,  10,  0,  0,  kNeedNone, "Sofia thick: strip her fully, hands off.", nullptr, nullptr },
        { "fresh",   { {"hbModel",0} },                                        End::Time,  3,   0,  0,  kNeedNone, "Butt rebuilding, hands off.", nullptr, nullptr },
        { "today",   { {"hbModel",1} },                                        End::Time,  60,  0,  0,  kNeedNone, "Today's butt, just built. Watch 60 s: does the shimmer grow?", nullptr, nullptr },
        { "brake",   { {"hbSpinDampHz",2} },                                   End::Time,  60,  0,  0,  kNeedNone, "Spin brake on. Shimmer gone? Watch 60 s, hands off.", nullptr, nullptr },
        { "back",    { {"hbSpinDampHz",0} },                                   End::Time,  45,  0,  0,  kNeedNone, "Brake off again. Does the shimmer come back?", nullptr, nullptr },
        { "havok",   { {"hbShellSpinDamp",1} },                                End::Time,  60,  0,  0,  kNeedNone, "Havok spin damping, rebuilt. Shimmer? Watch 60 s.", nullptr, nullptr },
        { "gravity", { {"hbShellSpinDamp",0}, {"hbShellGrav",0} },             End::Time,  60,  0,  0,  kNeedNone, "Your gravity idea: weightless balls. Shimmer grows? Watch 60 s.", nullptr, nullptr },
        { "pokea",   { {"hbShellGrav",0.1f}, {"hbShellSpinDamp",1} },          End::Next,  300, 0,  0,  kNeedNone, "Havok damping. Poke both cheeks lightly. Natural? pcwnext", nullptr, nullptr },
        { "pokeb",   { {"hbShellSpinDamp",0}, {"hbSpinDampHz",2} },            End::Next,  300, 0,  0,  kNeedNone, "Spin brake instead. Poke again. Same, firmer, or nicer? pcwnext", nullptr, nullptr },
        { "zora",    {},                                                         End::Next,  300, 0,  0,  kNeedNone, "Go to Zora undressed. Watch her crack 60 s. pcwnext", nullptr, nullptr },
        { "off",     { {"hbSkinComposed",1}, {"hbOwnRebuild",1}, {"hbDeepSolve",1}, {"hbShareTouchOnly",1}, {"hbShareSigned",0}, {"hbOwnAxial",3}, {"hbPlaceSkinU",0.05f}, {"hbNeighbourShare",0.5f}, {"hbHzMed",8}, {"hbOwnCleftHold",1}, {"hbCleftPair",0}, {"hbModel",1}, {"hbRestTrace",0}, {"hbCleftTrace",0}, {"hbCleftOpen",0}, {"hbSpinTrace",0}, {"hbSpinDampHz",0}, {"hbShellSpinDamp",0}, {"hbShellGrav",0.1f} },  End::Time,  10,  0,  0,  kNeedNone, "Done. Which looked best: brake or Havok damping?", nullptr, nullptr },
    };

    constexpr Step kButt8[] = {

        { "ready",   { {"hbSkinComposed",1}, {"hbOwnRebuild",1}, {"hbDeepSolve",1}, {"hbShareTouchOnly",1}, {"hbShareSigned",0}, {"hbOwnAxial",3}, {"hbPlaceSkinU",0.05f}, {"hbNeighbourShare",0.5f}, {"hbHzMed",8}, {"hbOwnCleftHold",1}, {"hbCleftPair",0}, {"hbModel",1}, {"hbRestTrace",1}, {"hbCleftTrace",1}, {"hbCleftOpen",0} },  End::Time,  10,  0,  0,  kNeedNone, "Sofia thick: strip her fully, hands off.", nullptr, nullptr },
        { "on",      {},                                                         End::Time,  20,  0,  0,  kNeedNone, "Havok butt ON. Look at her crack 20 s. Shimmer?", nullptr, nullptr },
        { "buttoff", { {"hbModel",0} },                                        End::Time,  20,  0,  0,  kNeedNone, "Havok butt OFF now. Shimmer still there? Hands off.", nullptr, nullptr },
        { "on2",     { {"hbModel",1} },                                        End::Time,  20,  0,  0,  kNeedNone, "Havok butt ON again. Same shimmer? Hands off.", nullptr, nullptr },
        { "open",    { {"hbCleftOpen",1} },                                    End::Time,  20,  0,  0,  kNeedNone, "Crack opened at rest. Shimmer gone? Hands off.", nullptr, nullptr },
        { "open15",  { {"hbCleftOpen",1.5f} },                                 End::Time,  20,  0,  0,  kNeedNone, "Crack opened wider (1.5). Better or worse? Hands off.", nullptr, nullptr },
        { "toggles", { {"hbCleftOpen",1} },                                    End::Next,  300, 0,  0,  kNeedNone, "Your toggles: CS screen-space, GPU SMP, belly SMP. pcwnext", nullptr, nullptr },
        { "poke",    {},                                                         End::Next,  300, 0,  0,  kNeedNone, "Poke both cheeks lightly. Natural? pcwnext", nullptr, nullptr },
        { "zon",     { {"hbCleftOpen",0} },                                    End::Next,  300, 0,  0,  kNeedNone, "Go to Zora undressed. Look at her crack 20 s. pcwnext", nullptr, nullptr },
        { "zoff",    { {"hbModel",0} },                                        End::Time,  20,  0,  0,  kNeedNone, "Zora: Havok butt OFF. Any shimmer? Hands off.", nullptr, nullptr },
        { "zopen",   { {"hbModel",1}, {"hbCleftOpen",1} },                    End::Time,  20,  0,  0,  kNeedNone, "Zora: butt ON, crack opened. Any change? Hands off.", nullptr, nullptr },
        { "off",     { {"hbSkinComposed",1}, {"hbOwnRebuild",1}, {"hbDeepSolve",1}, {"hbShareTouchOnly",1}, {"hbShareSigned",0}, {"hbOwnAxial",3}, {"hbPlaceSkinU",0.05f}, {"hbNeighbourShare",0.5f}, {"hbHzMed",8}, {"hbOwnCleftHold",1}, {"hbCleftPair",0}, {"hbModel",1}, {"hbRestTrace",0}, {"hbCleftTrace",0}, {"hbCleftOpen",0} },  End::Time,  10,  0,  0,  kNeedNone, "Done. Which step looked best?", nullptr, nullptr },
    };

    constexpr Step kButt7[] = {

        { "ready",   { {"hbSkinComposed",1}, {"hbOwnRebuild",1}, {"hbDeepSolve",1}, {"hbShareTouchOnly",1}, {"hbShareSigned",0}, {"hbOwnAxial",3}, {"hbPlaceSkinU",0.05f}, {"hbNeighbourShare",0.5f}, {"hbHzMed",8}, {"hbRestTrace",1}, {"hbCleftTrace",1}, {"hbOwnCleftHold",1}, {"hbCleftPair",0} },  End::Time,  10,  0,  0,  kNeedNone, "Strip Sofia fully, hands off.", nullptr, nullptr },
        { "watch",   {},                                                         End::Time,  20,  0,  0,  kNeedNone, "Look at her crack 20 s. Shimmer on the crease line?", nullptr, nullptr },
        { "hzeven",  { {"hbHzMed",3} },                                        End::Time,  20,  0,  0,  kNeedNone, "Side spring even now. Shimmer gone? Hands off.", nullptr, nullptr },
        { "hold",    { {"hbHzMed",8}, {"hbOwnCleftHold",0.4f} },              End::Time,  20,  0,  0,  kNeedNone, "Crack edges held sideways. Shimmer gone? Hands off.", nullptr, nullptr },
        { "pair",    { {"hbOwnCleftHold",1}, {"hbCleftPair",1} },             End::Time,  20,  0,  0,  kNeedNone, "Crack edges move together. Better? Hands off.", nullptr, nullptr },
        { "both",    { {"hbOwnCleftHold",0.4f} },                             End::Time,  20,  0,  0,  kNeedNone, "Held and together. Best of all? Hands off.", nullptr, nullptr },
        { "poke",    {},                                                         End::Next,  300, 0,  0,  kNeedNone, "Poke both cheeks and the crack lightly. Natural? pcwnext", nullptr, nullptr },
        { "zwatch",  {},                                                         End::Next,  300, 0,  0,  kNeedNone, "Go to Zora undressed. Look at her crack 20 s. pcwnext", nullptr, nullptr },
        { "zpoke",   {},                                                         End::Next,  300, 0,  0,  kNeedNone, "Poke Zora's cheeks and crack lightly. Natural? pcwnext", nullptr, nullptr },
        { "off",     { {"hbSkinComposed",1}, {"hbOwnRebuild",1}, {"hbDeepSolve",1}, {"hbShareTouchOnly",1}, {"hbShareSigned",0}, {"hbOwnAxial",3}, {"hbPlaceSkinU",0.05f}, {"hbNeighbourShare",0.5f}, {"hbHzMed",8}, {"hbRestTrace",0}, {"hbCleftTrace",0}, {"hbOwnCleftHold",1}, {"hbCleftPair",0} },  End::Time,  10,  0,  0,  kNeedNone, "Done. Which step looked best?", nullptr, nullptr },
    };

    constexpr Step kButt6[] = {

        { "ready",   { {"hbSkinComposed",1}, {"hbOwnRebuild",1}, {"hbOwnAxial",3}, {"hbPlaceSkinU",0.05f}, {"hbNeighbourShare",0.5f}, {"hbDeepSolve",0}, {"hbShareSigned",0}, {"hbRestTrace",0}, {"hbShareTouchOnly",0} },  End::Time,  10,  0,  0,  kNeedNone, "Strip Sofia fully, hands off.", nullptr, nullptr },
        { "watch",   { {"hbRestTrace",1} },                                    End::Time,  20,  0,  0,  kNeedNone, "Look close at her butt 20 s, hands off. Flicker?", nullptr, nullptr },
        { "watch0",  { {"hbNeighbourShare",0} },                               End::Time,  20,  0,  0,  kNeedNone, "Share off now. Still flickering? Hands off.", nullptr, nullptr },
        { "watchs",  { {"hbNeighbourShare",0.5f}, {"hbShareSigned",1} },       End::Time,  20,  0,  0,  kNeedNone, "Share on, smooth fix. Flicker gone? Hands off.", nullptr, nullptr },
        { "watcht",  { {"hbShareSigned",0}, {"hbShareTouchOnly",1} },          End::Time,  20,  0,  0,  kNeedNone, "Share only while touched. Flicker gone? Hands off.", nullptr, nullptr },
        { "poke86",  { {"hbRestTrace",0} },                                    End::Next,  300, 0,  0,  kNeedNone, "Old blockers. Poke deep all over. Too deep? pcwnext", nullptr, nullptr },
        { "pokemed", { {"hbDeepSolve",1} },                                    End::Next,  300, 0,  0,  kNeedNone, "Blockers on her skin. Same pokes. Stops right? pcwnext", nullptr, nullptr },
        { "drag",    { {"hbDeepSolve",1} },                                    End::Next,  300, 0,  0,  kNeedNone, "Slide a finger across her butt. Smooth, no stretch? pcwnext", nullptr, nullptr },
        { "zwatch",  { {"hbRestTrace",1} },                                    End::Next,  300, 0,  0,  kNeedNone, "Go to Zora undressed. Look 20 s, hands off. Flicker? pcwnext", nullptr, nullptr },
        { "zpoke",   { {"hbRestTrace",0} },                                    End::Next,  300, 0,  0,  kNeedNone, "Poke Zora deep all over. Stops at her skin? pcwnext", nullptr, nullptr },
        { "zold",    { {"hbDeepSolve",0} },                                    End::Next,  300, 0,  0,  kNeedNone, "Old blockers on Zora. Same pokes. Better or worse? pcwnext", nullptr, nullptr },
        { "off",     { {"hbSkinComposed",1}, {"hbOwnRebuild",1}, {"hbOwnAxial",3}, {"hbPlaceSkinU",0.05f}, {"hbNeighbourShare",0.5f}, {"hbDeepSolve",0}, {"hbShareSigned",0}, {"hbRestTrace",0}, {"hbShareTouchOnly",0} },  End::Time,  10,  0,  0,  kNeedNone, "Done. Which step looked best?", nullptr, nullptr },
    };

    constexpr Step kShl1[] = {

        { "ready",    { {"hsModel",1}, {"hsPlayer",0}, {"hsNpc",1}, {"hsFuta",1}, {"hsLog",1}, {"hsTestBend",-1}, {"genBendPlayerOwn",1} }, End::Time,  10,  0,  0,  kNeedNone, nullptr, nullptr, nullptr },
        { "npcsoft",  {  },                                                  End::Next,  300, 0,  0,  kNeedNone, "Undress a male NPC near you. Does it hang and swing? pcwnext", nullptr, nullptr },
        { "npcpoke",  {  },                                                  End::Next,  300, 0,  0,  kNeedNone, "Poke and lift his shaft. Soft and flimsy, drops back? pcwnext", nullptr, nullptr },
        { "npcrise",  {  },                                                  End::Next,  300, 0,  0,  kNeedNone, "Stroke his shaft until it rises. Longer, stiffer, no pop? pcwnext", nullptr, nullptr },
        { "npchard",  {  },                                                  End::Next,  300, 0,  0,  kNeedNone, "Push it sideways, then down. Swings only at its base? pcwnext", nullptr, nullptr },
        { "npcdown",  { {"hsTestBend",0} },                                  End::Next,  300, 0,  0,  kNeedNone, "Lowering him now. Softens and shortens smoothly, no pop? pcwnext", nullptr, nullptr },
        { "mesoft",   { {"hsPlayer",1}, {"hsTestBend",-1} },                 End::Next,  300, 0,  0,  kNeedNone, "Now yours. Look down, walk, snap turn. Hangs right? pcwnext", nullptr, nullptr },
        { "mehands",  {  },                                                  End::Next,  300, 0,  0,  kNeedNone, "Touch your shaft with both hands. Collides, no jitter? pcwnext", nullptr, nullptr },
        { "merise",   {  },                                                  End::Next,  300, 0,  0,  kNeedNone, "Stroke your shaft until it rises. Hands still collide? pcwnext", nullptr, nullptr },
        { "medown",   { {"hsTestBend",0} },                                  End::Next,  300, 0,  0,  kNeedNone, "Lowering you now. Softens smoothly, no pop? pcwnext", nullptr, nullptr },
        { "futasoft", { {"hsPlayer",0}, {"hsTestBend",-1} },                 End::Next,  300, 0,  0,  kNeedNone, "Yours OFF. Strip the futa NPC fully. Soft shaft right? pcwnext", nullptr, nullptr },
        { "futarise", { {"hsTestBend",7} },                                  End::Next,  300, 0,  0,  kNeedNone, "Raising her now. Longer, stiffer, no pop? pcwnext", nullptr, nullptr },
        { "futapoke", {  },                                                  End::Next,  300, 0,  0,  kNeedNone, "Poke and push her shaft. Swings only at its base? pcwnext", nullptr, nullptr },
        { "off",      { {"hsTestBend",-1}, {"hsPlayer",1} },                 End::Time,  10,  0,  0,  kNeedNone, "Done. Best and worst part? Tell me in chat.", nullptr, nullptr },
    };

    constexpr Step kShl2[] = {

        { "ready",   { {"hsModel",1}, {"hsPlayer",1}, {"hsNpc",1}, {"hsFuta",1}, {"hsLog",2}, {"hsTestBend",-1}, {"genBendPlayerOwn",1}, {"genBendPlayer",1}, {"hsScenePerActor",1}, {"hsOwnProof",1}, {"hsPlayerGrabShield",1}, {"hsRestMode",0}, {"hsHoldWindows",0}, {"hsTouchYield",0}, {"hsGapMode",0}, {"hsHardRigid",0}, {"hsRigidAtS",0.8f} }, End::Time,  10,  0,  0,  kNeedNone, nullptr, nullptr, nullptr },
        { "noscene", {  },                                                   End::Time,  3,   0,  0,  kNeedNoScene, "No sex scene nearby. Good.", nullptr, nullptr },
        { "merise",  {  },                                                   End::Next,  300, 0,  0,  kNeedNone, "Stroke your shaft until it is hard. pcwnext", nullptr, nullptr },
        { "today",   {  },                                                   End::Next,  300, 0,  0,  kNeedNone, "TODAY: push it mid-way, hold, let go. pcwnext", nullptr, nullptr },
        { "rest1",   { {"hsRestMode",1} },                                   End::Next,  300, 0,  0,  kNeedNone, "Slow rest: same push, hold, let go. pcwnext", nullptr, nullptr },
        { "rest2",   { {"hsRestMode",2} },                                   End::Next,  300, 0,  0,  kNeedNone, "Fixed shape: same push, hold, let go. pcwnext", nullptr, nullptr },
        { "hold",    { {"hsRestMode",0}, {"hsHoldWindows",1} },              End::Next,  300, 0,  0,  kNeedNone, "Held limits: push sideways. Bends at the base only? pcwnext", nullptr, nullptr },
        { "yield",   { {"hsHoldWindows",0}, {"hsTouchYield",1} },            End::Next,  300, 0,  0,  kNeedNone, "Yield: hold it aside. Stays there, no creep? pcwnext", nullptr, nullptr },
        { "gapvel",  { {"hsTouchYield",0}, {"hsGapMode",1} },                End::Next,  300, 0,  0,  kNeedNone, "Gap by speed: rub it hard. Fewer jumps? pcwnext", nullptr, nullptr },
        { "allon",   { {"hsRestMode",1}, {"hsHoldWindows",1}, {"hsTouchYield",1} }, End::Next,  300, 0,  0,  kNeedNone, "All on: push, hold, rub, let go. Best yet? pcwnext", nullptr, nullptr },

        { "rigid",   { {"hsRestMode",0}, {"hsHoldWindows",0}, {"hsTouchYield",0}, {"hsGapMode",0}, {"hsHardRigid",1}, {"hsRigidAtS",0.8f} }, End::Next,  300, 0,  0,  kNeedNone, "ONE SHAFT: push it mid-way, hold, let go. pcwnext", nullptr, nullptr },
        { "rigyield", { {"hsTouchYield",1} },                                End::Next,  300, 0,  0,  kNeedNone, "One shaft + yield: hold it aside. Stays? pcwnext", nullptr, nullptr },
        { "medown",  { {"hsTestBend",0}, {"genBendPlayer",0} },              End::Next,  300, 0,  0,  kNeedNone, "Lowering you now. Softens smoothly, no pop? pcwnext", nullptr, nullptr },
        { "remid",   { {"hsTestBend",-1}, {"genBendPlayer",1}, {"hsRigidAtS",0.5f} }, End::Next,  300, 0,  0,  kNeedNone, "Stroke it hard again. One shaft from half: pop? pcwnext", nullptr, nullptr },
        { "npchard", { {"hsTestBend",7}, {"genBendPlayer",1} },              End::Next,  300, 0,  0,  kNeedNone, "Male NPC near? Undress him, push his hard shaft. pcwnext", nullptr, nullptr },
        { "off",     { {"hsTestBend",-1}, {"hsRestMode",0}, {"hsHoldWindows",0}, {"hsTouchYield",0}, {"hsGapMode",0}, {"hsHardRigid",0}, {"hsRigidAtS",0.8f} }, End::Time,  10,  0,  0,  kNeedNone, "Done. Which step felt best? Tell me in chat.", nullptr, nullptr },
    };

    constexpr Step kShl3[] = {

        { "ready",   { {"hsModel",0}, {"hsPlayer",1}, {"hsNpc",1}, {"hsLog",2}, {"hsTestBend",-1}, {"genBendPlayerOwn",1}, {"genBendPlayer",1}, {"hsScenePerActor",1}, {"hsOwnProof",1}, {"hsPlayerGrabShield",1}, {"hsHardRigid",1}, {"hsRigidByLevel",1}, {"hsRestMode",0}, {"hsRigidBaseVel",1}, {"hsTouchReal",1}, {"hsTouchYield",1}, {"hsSoftBrake",1.5f}, {"hsScrotFsmp",1}, {"hsRestBase",1} }, End::Time,  10,  0,  0,  kNeedNone, nullptr, nullptr, nullptr },
        { "noscene", { {"hsModel",1} },                                      End::Time,  5,   0,  0,  kNeedNoScene, "No sex scene nearby. Good.", nullptr, nullptr },
        { "soft",    {  },                                                   End::Next,  300, 0,  0,  kNeedNone, "Soft: hands off, walk a bit. Hangs and settles? pcwnext", nullptr, nullptr },
        { "poke",    {  },                                                   End::Next,  300, 0,  0,  kNeedNone, "Poke it, let go. Swings, then stops? pcwnext", nullptr, nullptr },
        { "rise",    {  },                                                   End::Next,  300, 0,  0,  kNeedNone, "Stroke it hard. One shaft takes over, no pop? pcwnext", nullptr, nullptr },
        { "push",    {  },                                                   End::Next,  300, 0,  0,  kNeedNone, "Push mid-shaft. Bends at the base, head not folding? pcwnext", nullptr, nullptr },
        { "hold",    {  },                                                   End::Next,  300, 0,  0,  kNeedNone, "Hold it aside, let go. Springs back, no follow? pcwnext", nullptr, nullptr },
        { "hover",   {  },                                                   End::Next,  300, 0,  0,  kNeedNone, "Hand near, not touching, move around. Stays calm? pcwnext", nullptr, nullptr },
        { "lower",   {  },                                                   End::Next,  300, 0,  0,  kNeedNone, "Hands off. Wait for it to soften. No pop? pcwnext", nullptr, nullptr },
        { "npc",     {  },                                                   End::Next,  300, 0,  0,  kNeedNone, "Male NPC near? Undress, stroke, push. Same? pcwnext", nullptr, nullptr },
        { "off",     {  },                                                   End::Time,  10,  0,  0,  kNeedNone, "Done. Better than shl2? Tell me in chat.", nullptr, nullptr },
    };

    constexpr Step kShl4[] = {

        { "ready",    { {"hsModel",0}, {"hsPlayer",1}, {"hsLog",2}, {"hsTestBend",-1}, {"genBendPlayerOwn",1}, {"genBendPlayer",1}, {"hsScenePerActor",1}, {"hsOwnProof",1}, {"hsPlayerGrabShield",1}, {"hsHardRigid",1}, {"hsRigidByLevel",1}, {"hsRestMode",0}, {"hsRigidBaseVel",1}, {"hsTouchReal",1}, {"hsTouchYield",1}, {"hsSoftBrake",1.5f}, {"hsRestBase",1}, {"hsFsmpBlind",1}, {"hsFsmpReswap",1}, {"hsStateHud",1} }, End::Time,  10,  0,  0,  kNeedNone, nullptr, nullptr, nullptr },
        { "noscene",  { {"hsModel",1} },                                     End::Time,  5,   0,  0,  kNeedNoScene, "No sex scene nearby. Good.", nullptr, nullptr },
        { "soft",     {  },                                                  End::Next,  300, 0,  0,  kNeedNone, "Soft: hands off, walk a bit. Hangs and settles? pcwnext", nullptr, nullptr },
        { "console",  {  },                                                  End::Next,  300, 0,  0,  kNeedNone, "Open and close the console twice. Shaft unchanged? pcwnext", nullptr, nullptr },
        { "rise",     {  },                                                  End::Next,  300, 0,  0,  kNeedNone, "Stroke it hard. One shaft takes over, no pop? pcwnext", nullptr, nullptr },
        { "console2", {  },                                                  End::Next,  300, 0,  0,  kNeedNone, "Hard: console open, close. Still stiff, tip straight? pcwnext", nullptr, nullptr },
        { "undress",  {  },                                                  End::Next,  300, 0,  0,  kNeedNone, "Unequip and re-equip anything. Shaft unchanged? pcwnext", nullptr, nullptr },
        { "push",     {  },                                                  End::Next,  300, 0,  0,  kNeedNone, "Push mid-shaft. Bends at the base, head not folding? pcwnext", nullptr, nullptr },
        { "hold",     {  },                                                  End::Next,  300, 0,  0,  kNeedNone, "Hold it aside, let go. Springs back, no follow? pcwnext", nullptr, nullptr },
        { "hover",    {  },                                                  End::Next,  300, 0,  0,  kNeedNone, "Hand near, not touching, move around. Stays calm? pcwnext", nullptr, nullptr },
        { "soften",   {  },                                                  End::Next,  300, 0,  0,  kNeedNone, "Hands off. Let it go soft on its own. Smooth? pcwnext", nullptr, nullptr },
        { "off",      {  },                                                  End::Time,  10,  0,  0,  kNeedNone, "Done. Better than shl3? Tell me in chat.", nullptr, nullptr },
    };

    constexpr Step kShl5[] = {

        { "ready",    { {"hsModel",0}, {"hsPlayer",1}, {"hsLog",2}, {"hsFsmpBlind",1}, {"hsFsmpReswap",1}, {"hsTipFit",0}, {"hsGrab",0}, {"hsHardRigid",1}, {"hsSegConeHard",3}, {"hsTwistTipMult",1}, {"hsTauHard",0.95f}, {"hsHoldWindows",0}, {"hsGapMode",0}, {"hsGapU",1.5f}, {"hsSegHzHard",-1}, {"hsSegZetaHard",-1}, {"hsYieldBaseOnly",0}, {"hsChainLockAim",0} }, End::Time,  10,  0,  0,  kNeedNone, nullptr, nullptr, nullptr },
        { "noscene",  { {"hsModel",1} },                                     End::Time,  5,   0,  0,  kNeedNoScene, "No sex scene nearby. Good.", nullptr, nullptr },
        { "tip1",     { {"hsTipFit",1} },                                    End::Next,  300, 0,  0,  kNeedNone, "Tip fit 1. Touch the tip. On the mesh now? pcwnext", nullptr, nullptr },
        { "tip2",     { {"hsTipFit",2} },                                    End::Next,  300, 0,  0,  kNeedNone, "Tip fit 2. Touch the tip. On the mesh now? pcwnext", nullptr, nullptr },
        { "rise",     {  },                                                  End::Next,  300, 0,  0,  kNeedNone, "Stroke it hard. One body takes over? pcwnext", nullptr, nullptr },
        { "rodpush",  {  },                                                  End::Next,  300, 0,  0,  kNeedNone, "One body. Push it sideways. Stiff or springy? pcwnext", nullptr, nullptr },
        { "chainpush", { {"hsHardRigid",0}, {"hsSegConeHard",1}, {"hsTwistTipMult",0.5f}, {"hsTauHard",1}, {"hsHoldWindows",1}, {"hsGapMode",1}, {"hsGapU",1}, {"hsSegHzHard",15}, {"hsSegZetaHard",1}, {"hsYieldBaseOnly",1}, {"hsChainLockAim",1} }, End::Next,  300, 0,  0,  kNeedNone, "Stiff chain. Push it sideways. Stiff or springy? pcwnext", nullptr, nullptr },
        { "detect",   { {"hsGrab",1}, {"hsHardRigid",1}, {"hsSegConeHard",3}, {"hsTwistTipMult",1}, {"hsTauHard",0.95f}, {"hsHoldWindows",0}, {"hsGapMode",0}, {"hsGapU",1.5f}, {"hsSegHzHard",-1}, {"hsSegZetaHard",-1}, {"hsYieldBaseOnly",0}, {"hsChainLockAim",0} }, End::Next,  300, 0,  0,  kNeedNone, "One body, detect only. Close your hand on it, open it. pcwnext", nullptr, nullptr },
        { "grab",     { {"hsGrab",2} },                                      End::Next,  300, 0,  0,  kNeedNone, "Close your hand on it. Does it follow? pcwnext", nullptr, nullptr },
        { "stroke",   {  },                                                  End::Next,  300, 0,  0,  kNeedNone, "Stroke it, then hold still. Rises only when stroked? pcwnext", nullptr, nullptr },
        { "letgo",    {  },                                                  End::Next,  300, 0,  0,  kNeedNone, "Open your hand. Springs back, no pop? pcwnext", nullptr, nullptr },
        { "off",      { {"hsGrab",0} },                                      End::Time,  10,  0,  0,  kNeedNone, "Done. Tell me: tip, one body or chain, grab.", nullptr, nullptr },
    };

    constexpr Step kShl6[] = {

        { "ready",   { {"hsModel",0}, {"hsLog",2}, {"hsStateHud",1}, {"hsHardRigid",1}, {"hsRigidByLevel",1}, {"genBendPlayerFrame",1}, {"genBendPlayerLiveLvl",1}, {"hsGrab",0}, {"hsGrabCurlDeg",60}, {"hsTwistSoft",5}, {"hsTwistHard",5}, {"hsTwistHold",0}, {"rigWorld",1}, {"pcwOne",2}, {"pcwBreastGame",0}, {"hsHiggsHeldIgnore",0}, {"hsGrabNpc",0}, {"hsFsmpBlind",1}, {"hsFsmpReswap",1}, {"tuneFramePoll",1} }, End::Time,  10,  0,  0,  kNeedNone, "No NPC near you.", nullptr, nullptr },
        { "noscene", { {"hsModel",1} },                                      End::Time,  5,   0,  0,  kNeedNoScene, "No sex scene nearby. Good.", nullptr, nullptr },

        { "twist0",  { {"hsGrab",0}, {"hsTwistHold",0} },                    End::Next,  300, 0,  0,  kNeedNone, "Twist hold OFF. Still soft: twirl the tip. Spins? pcwnext", nullptr, nullptr },
        { "twist1",  { {"hsTwistHold",1} },                                  End::Next,  300, 0,  0,  kNeedNone, "Twist hold ON. Twirl the tip again. Still spins? pcwnext", nullptr, nullptr },
        { "rise",    {  },                                                   End::Hard,  300, 0,  0,  kNeedNone, "No NPC near. Stroke yours until HARD shows.", nullptr, nullptr },
        { "grab",    { {"hsGrab",2} },                                       End::Next,  300, 0,  0,  kNeedNone, "Close your hand on it. Does it follow? pcwnext", nullptr, nullptr },
        { "letgo",   {  },                                                   End::Next,  300, 0,  0,  kNeedNone, "Open your hand. Springs back, no pop? pcwnext", nullptr, nullptr },
        { "pcwdown", { {"hsGrab",0}, {"pcwOne",0}, {"pcwBreastGame",1} },     End::Time,  20,  0,  0,  kNeedNone, "PCW going off. Stand still.", nullptr, nullptr },
        { "pcwoff",  { {"rigWorld",0} },                                     End::Next,  300, 0,  0,  kNeedNone, "PCW off. Near NPCs: breast, butt, tail, shlong move? pcwnext", nullptr, nullptr },
        { "pcwup",   { {"rigWorld",1} },                                     End::Time,  20,  0,  0,  kNeedNone, "PCW coming back. Stand still.", nullptr, nullptr },
        { "pcwon",   { {"pcwOne",2}, {"pcwBreastGame",0} },                  End::Time,  20,  0,  0,  kNeedNone, "PCW back on. Stand still.", nullptr, nullptr },
        { "higgs",   { {"hsHiggsHeldIgnore",1} },                            End::Next,  300, 0,  0,  kNeedNone, "Strip a man fully. HIGGS-grab his shaft: stays in hand? pcwnext", nullptr, nullptr },
        { "npcgrab", { {"hsGrabNpc",1} },                                    End::Next,  300, 0,  0,  kNeedNone, "Stroke him hard, grab his shaft, pull: drags him? pcwnext", nullptr, nullptr },
        { "npclet",  {  },                                                   End::Next,  300, 0,  0,  kNeedNone, "Open your hand. His shaft springs back, no pop? pcwnext", nullptr, nullptr },
        { "off",     { {"hsGrab",0}, {"hsTwistHold",0}, {"hsHiggsHeldIgnore",0}, {"hsGrabNpc",0} }, End::Time,  10,  0,  0,  kNeedNone, "Done. Tell me how each part felt.", nullptr, nullptr },
    };

    constexpr Step kShl7[] = {

        { "ready",   { {"hsModel",0}, {"hsLog",2}, {"hsStateHud",1}, {"genBendPlayerFrame",1}, {"genBendPlayerLiveLvl",1}, {"hsGrab",0}, {"hsGrabCurlDeg",60}, {"hsGrabHz",8}, {"hsGrabPalmU",-1}, {"hsGrabSeatU",0}, {"hsTwistHold",1}, {"hsHiggsHeldIgnore",0}, {"hsGrabNpc",0}, {"hsFsmpBlind",1}, {"hsFsmpReswap",1}, {"tuneFramePoll",1}, {"hsGrabFingers",0}, {"hsGrabNode",0}, {"hsGrabPassEarly",0} }, End::Time,  10,  0,  0,  kNeedNone, "No NPC near you.", nullptr, nullptr },
        { "noscene", { {"hsModel",1} },                                      End::Time,  5,   0,  0,  kNeedNoScene, "No sex scene nearby. Good.", nullptr, nullptr },
        { "rise",    {  },                                                   End::Hard,  300, 0,  0,  kNeedNone, "Stroke yours until HARD shows.", nullptr, nullptr },
        { "grab2",   { {"hsGrab",2} },                                       End::Next,  300, 0,  0,  kNeedNone, "Old grab: close your hand on it. pcwnext", nullptr, nullptr },
        { "grab3",   { {"hsGrab",3} },                                       End::Next,  300, 0,  0,  kNeedNone, "New grab: close your hand near it. In your hand? pcwnext", nullptr, nullptr },
        { "slide",   {  },                                                   End::Next,  300, 0,  0,  kNeedNone, "Slide your closed hand along it. Follows? pcwnext", nullptr, nullptr },
        { "hz16",    { {"hsGrabHz",16} },                                    End::Next,  300, 0,  0,  kNeedNone, "Tighter now? Grab and move it. pcwnext", nullptr, nullptr },
        { "hz24",    { {"hsGrabHz",24} },                                    End::Next,  300, 0,  0,  kNeedNone, "Tighter still? Any shake? pcwnext", nullptr, nullptr },
        { "hz1",     { {"hsGrabHz",1} },                                     End::Next,  300, 0,  0,  kNeedNone, "Weak now: it should lag behind. pcwnext", nullptr, nullptr },
        { "letgo",   { {"hsGrabHz",8} },                                     End::Next,  300, 0,  0,  kNeedNone, "Open your hand. Springs back, no pop? pcwnext", nullptr, nullptr },
        { "tip",     {  },                                                   End::Next,  300, 0,  0,  kNeedNone, "Grab it, slide off the tip. Lets go? pcwnext", nullptr, nullptr },

        { "early1",  { {"hsGrabPassEarly",1} },                              End::Next,  300, 0,  0,  kNeedNone, "Early pass ON: reach in, hand open. Pushed away? pcwnext", nullptr, nullptr },
        { "early0",  { {"hsGrabPassEarly",0} },                              End::Next,  300, 0,  0,  kNeedNone, "Early pass OFF: reach in open again. Pushed now? pcwnext", nullptr, nullptr },
        { "seat15",  { {"hsGrabSeatU",1.5f} },                               End::Next,  300, 0,  0,  kNeedNone, "Seat 1.5 out: grab it. On your palm skin? pcwnext", nullptr, nullptr },
        { "seat0",   { {"hsGrabSeatU",0} },                                  End::Next,  300, 0,  0,  kNeedNone, "Seat 0: grab it again. Sunk in your palm? pcwnext", nullptr, nullptr },
        { "fprobe",  { {"hsGrabFingers",2} },                                End::Next,  300, 0,  0,  kNeedNone, "Fingers held half. Open and close slowly, twice. pcwnext", nullptr, nullptr },
        { "fwrap",   { {"hsGrabFingers",1} },                                End::Next,  300, 0,  0,  kNeedNone, "Grab it: do your fingers stop on it? pcwnext", nullptr, nullptr },
        { "fwrap0",  { {"hsGrabFingers",0} },                                End::Next,  300, 0,  0,  kNeedNone, "Fingers free again: grab it. Through it? pcwnext", nullptr, nullptr },
        { "npcrise", { {"hsGrab",0} },                                       End::Next,  300, 0,  0,  kNeedNone, "Your grab OFF. Strip a man fully, stroke him hard. pcwnext", nullptr, nullptr },
        { "npc",     { {"hsHiggsHeldIgnore",1}, {"hsGrabNpc",2} },           End::Next,  300, 0,  0,  kNeedNone, "HIGGS-grab his shaft. In your hand? pcwnext", nullptr, nullptr },
        { "drag",    {  },                                                   End::Next,  300, 0,  0,  kNeedNone, "Pull him by it. Stays in your hand? pcwnext", nullptr, nullptr },
        { "npclet",  {  },                                                   End::Next,  300, 0,  0,  kNeedNone, "Let go. His shaft springs back? pcwnext", nullptr, nullptr },

        { "node1",   { {"hsGrabNode",1} },                                   End::Next,  300, 0,  0,  kNeedNone, "Grab node ON: HIGGS-grab his shaft. Palm on it? pcwnext", nullptr, nullptr },
        { "nodehip", {  },                                                   End::Next,  300, 0,  0,  kNeedNone, "Let go. HIGGS-grab his hip, away from it. Normal? pcwnext", nullptr, nullptr },
        { "npcearly", { {"hsGrabNode",0}, {"hsGrabPassEarly",1} },           End::Next,  300, 0,  0,  kNeedNone, "Early pass ON: reach near his shaft. Pushed? pcwnext", nullptr, nullptr },
        { "off",     { {"hsGrab",0}, {"hsGrabHz",8}, {"hsHiggsHeldIgnore",0}, {"hsGrabNpc",0}, {"hsGrabFingers",0}, {"hsGrabNode",0}, {"hsGrabPassEarly",0}, {"hsGrabSeatU",0} }, End::Time,  10,  0,  0,  kNeedNone, "Done. Tell me how each part felt.", nullptr, nullptr },
    };

    constexpr Step kShl8[] = {

        { "ready",   { {"hsModel",0}, {"hsLog",2}, {"hsStateHud",1}, {"genBendPlayerFrame",1}, {"genBendPlayerLiveLvl",1}, {"hsGrab",0}, {"hsGrabNpc",0}, {"hsGrabSide",0}, {"hsGrabSeatHiggs",0}, {"hsGrabWrist",0}, {"hsGrabFingers",0}, {"hsGrabFingHz",4}, {"hsGrabFingSnap",0}, {"hsGrabNode",0}, {"hsGrabNpcPull",1}, {"hsHiggsHeldIgnore",1}, {"hsFsmpBlind",1}, {"hsFsmpReswap",1}, {"tuneFramePoll",1} }, End::Time,  10,  0,  0,  kNeedNone, "No NPC near you.", nullptr, nullptr },
        { "noscene", { {"hsModel",1} },                                      End::Time,  5,   0,  0,  kNeedNoScene, "No sex scene nearby. Good.", nullptr, nullptr },
        { "rise",    {  },                                                   End::Hard,  300, 0,  0,  kNeedNone, "Stroke yours until HARD shows.", nullptr, nullptr },
        { "old",     { {"hsGrab",3} },                                       End::Next,  300, 0,  0,  kNeedNone, "B94 grab, new parts off: grab it. Inside your hand? pcwnext", nullptr, nullptr },
        { "side0",   {  },                                                   End::Next,  300, 0,  0,  kNeedNone, "Close the BACK of your hand on it. Grabs? pcwnext", nullptr, nullptr },
        { "side1",   { {"hsGrabSide",1} },                                   End::Next,  300, 0,  0,  kNeedNone, "Side test ON: back of hand on it again. Grabs now? pcwnext", nullptr, nullptr },
        { "seat1",   { {"hsGrabSeatHiggs",1} },                              End::Next,  300, 0,  0,  kNeedNone, "HIGGS seat ON: grab it. Near your finger bases? pcwnext", nullptr, nullptr },
        { "wrist1",  { {"hsGrabWrist",1} },                                  End::Next,  300, 0,  0,  kNeedNone, "Wrist ON: grab, twist your hand. Lies along it? pcwnext", nullptr, nullptr },
        { "wrist0",  { {"hsGrabWrist",0} },                                  End::Next,  300, 0,  0,  kNeedNone, "Wrist OFF: grab, twist again. Through your hand? pcwnext", nullptr, nullptr },
        { "fit1",    { {"hsGrabWrist",1}, {"hsGrabFingers",1}, {"hsGrabFingHz",0} }, End::Next, 300, 0, 0, kNeedNone, "Fingers fit once: grab, slide up and down. pcwnext", nullptr, nullptr },
        { "fit4",    { {"hsGrabFingHz",4} },                                 End::Next,  300, 0,  0,  kNeedNone, "Refit 4 a second, blended: slide again. Better? pcwnext", nullptr, nullptr },
        { "snap",    { {"hsGrabFingSnap",1} },                               End::Next,  300, 0,  0,  kNeedNone, "Refit snaps now: slide again. Fingers jump? pcwnext", nullptr, nullptr },
        { "blend",   { {"hsGrabFingSnap",0} },                               End::Next,  300, 0,  0,  kNeedNone, "Blended again: grab, twist, slide. Looks right? pcwnext", nullptr, nullptr },
        { "npcrise", { {"hsGrab",0} },                                       End::Next,  300, 0,  0,  kNeedNone, "Your grab OFF. Strip a man fully, stroke him hard. pcwnext", nullptr, nullptr },
        { "npcold",  { {"hsGrabNpc",2}, {"hsGrabNode",1}, {"hsGrabNpcPull",1} }, End::Next, 300, 0, 0, kNeedNone, "Old pull: HIGGS-grab his shaft. Leaves your hand? pcwnext", nullptr, nullptr },
        { "npcnew",  { {"hsGrabNpcPull",0} },                                End::Next,  300, 0,  0,  kNeedNone, "Pull dropped: HIGGS-grab it again. Stays in hand? pcwnext", nullptr, nullptr },
        { "drag",    {  },                                                   End::Next,  300, 0,  0,  kNeedNone, "Pull him by it. Stays in your hand? pcwnext", nullptr, nullptr },
        { "off",     { {"hsGrab",0}, {"hsGrabNpc",0}, {"hsGrabWrist",0}, {"hsGrabFingers",0}, {"hsGrabNode",0} }, End::Time,  10,  0,  0,  kNeedNone, "Done. Tell me how each part felt.", nullptr, nullptr },
    };

    constexpr Step kPf1[] = {

        { "ready",   { {"pelvisFollow",0} },             End::Time,  10,  0,  0,  kNeedNone, "By an NPC, visualizer on.", nullptr, nullptr },
        { "off",     { {"pelvisFollow",0} },             End::Next,  300, 0,  0,  kNeedNone, "OFF: her pelvis capsules as today. pcwnext", nullptr, nullptr },
        { "full",    { {"pelvisFollow",1} },             End::Next,  300, 0,  0,  kNeedNone, "1: all follow her pelvis. pcwnext", nullptr, nullptr },
        { "mix",     { {"pelvisFollow",2} },             End::Next,  300, 0,  0,  kNeedNone, "2, the mix: on her crotch and butt? pcwnext", nullptr, nullptr },
        { "walk",    { {"pelvisFollow",2} },             End::Next,  300, 0,  0,  kNeedNone, "Make her walk. Capsules stay on her hips? pcwnext", nullptr, nullptr },
        { "sneak",   { {"pelvisFollow",2} },             End::Next,  300, 0,  0,  kNeedNone, "Make her sneak. Watch her butt and crotch. pcwnext", nullptr, nullptr },
        { "sneak0",  { {"pelvisFollow",0} },             End::Next,  300, 0,  0,  kNeedNone, "Same sneak, OFF. Worse? pcwnext", nullptr, nullptr },
        { "chair",   { {"pelvisFollow",2} },             End::Next,  300, 0,  0,  kNeedNone, "Mix on. Make her sit in a chair. pcwnext", nullptr, nullptr },
        { "lie",     { {"pelvisFollow",2} },             End::Next,  300, 0,  0,  kNeedNone, "Make her lie down. On her pelvis? pcwnext", nullptr, nullptr },
        { "done",    { {"pelvisFollow",2} },             End::Time,  10,  0,  0,  kNeedNone, "Done. The mix stays on.", nullptr, nullptr },
    };

    constexpr Step kCw2[] = {

        { "ready",   { {"pelvisFollow",2} },             End::Time,  10,  0,  0,  kNeedNone, "Strip a woman fully, visualizer on.", nullptr, nullptr },
        { "vagf",    { {"pelvisFollow",2} },             End::Next,  300, 0,  0,  kNeedNone, "Finger up her vagina. Meets the wall only deep? pcwnext", nullptr, nullptr },
        { "vagx",    { {"pelvisFollow",2} },             End::Next,  300, 0,  0,  kNeedNone, "Push it toward her anus. Does the wall stop it? pcwnext", nullptr, nullptr },
        { "anaf",    { {"pelvisFollow",2} },             End::Next,  300, 0,  0,  kNeedNone, "Finger up her anus. Stays in its canal? pcwnext", nullptr, nullptr },
        { "anax",    { {"pelvisFollow",2} },             End::Next,  300, 0,  0,  kNeedNone, "Push it toward her vagina. Does the wall stop it? pcwnext", nullptr, nullptr },
        { "vagw",    { {"pelvisFollow",2} },             End::Next,  300, 0,  0,  kNeedNone, "Wand up her vagina, then press toward the anus. pcwnext", nullptr, nullptr },
        { "anaw",    { {"pelvisFollow",2} },             End::Next,  300, 0,  0,  kNeedNone, "Wand up her anus, then press toward the vagina. pcwnext", nullptr, nullptr },
        { "under",   { {"pelvisFollow",2} },             End::Next,  300, 0,  0,  kNeedNone, "Finger under the V, between both openings. Blocked? pcwnext", nullptr, nullptr },
        { "lips",    { {"pelvisFollow",2} },             End::Next,  300, 0,  0,  kNeedNone, "Stroke along each lip's side. Entrance stays shut? pcwnext", nullptr, nullptr },
        { "done",    { {"pelvisFollow",2} },             End::Time,  10,  0,  0,  kNeedNone, "Done. Tell me how the wall felt.", nullptr, nullptr },
    };

    constexpr Step kDer1[] = {

        { "ready",   { {"wcBreastFit",0}, {"sbWcSkipRows",2} },        End::Time,  10,  0,  0,  kNeedNone, "Sofia, Derketo Top, type trk.", nullptr, nullptr },
        { "old",     { {"wcBreastFit",0} },                            End::Next,  300, 0,  0,  kNeedNone, "Old rows. Inside her breast under the Top? pcwnext", nullptr, nullptr },
        { "fit",     { {"wcBreastFit",1} },                            End::Next,  300, 0,  0,  kNeedNone, "Fitted rows. On her skin now? pcwnext", nullptr, nullptr },
        { "skip1",   { {"sbWcSkipRows",1} },                           End::Next,  300, 0,  0,  kNeedNone, "Top row on. Top off, then on. Curtain better? pcwnext", nullptr, nullptr },
        { "skip2",   { {"sbWcSkipRows",2} },                           End::Next,  300, 0,  0,  kNeedNone, "Top row off again. Top off and on. Worse? pcwnext", nullptr, nullptr },
        { "done",    { {"wcBreastFit",1}, {"sbWcSkipRows",2} },        End::Time,  10,  0,  0,  kNeedNone, "Done. Which looked best?", nullptr, nullptr },
    };

    constexpr Step kBt1[] = {

        { "ready",   { {"wcButtFitCost",0}, {"wcButtTopSpine",0}, {"wcSkinRowCover",1} },          End::Time,  10,  0,  0,  kNeedNone, "Strip Sofia fully, type trk. Watch her butt.", nullptr, nullptr },
        { "old",     { {"wcButtFitCost",0} },                                                       End::Next,  300, 0,  0,  kNeedNone, "Old butt colliders. Skin outside them? pcwnext", nullptr, nullptr },
        { "new",     { {"wcButtFitCost",1} },                                                       End::Next,  300, 0,  0,  kNeedNone, "New butt colliders. On her skin? Small of back? pcwnext", nullptr, nullptr },
        { "spine",   { {"wcButtTopSpine",0.45f} },                                                  End::Next,  300, 0,  0,  kNeedNone, "Top end on her spine. Make her sneak. pcwnext", nullptr, nullptr },
        { "pelvis",  { {"wcButtTopSpine",0} },                                                      End::Next,  300, 0,  0,  kNeedNone, "Top end on pelvis only. Same sneak. Worse? pcwnext", nullptr, nullptr },
        { "pion",    { {"wcButtTopSpine",0.45f} },                                                  End::Next,  300, 0,  0,  kNeedNone, "Put Pioneer on her. Butt through it? pcwnext", nullptr, nullptr },
        { "pion0",   { {"wcButtFitCost",0} },                                                       End::Next,  300, 0,  0,  kNeedNone, "Old colliders, same Pioneer. Worse? pcwnext", nullptr, nullptr },
        { "waist",   { {"wcButtFitCost",1} },                                                       End::Next,  300, 0,  0,  kNeedNone, "New again. Give her the Derketo Waist. Tabard in? pcwnext", nullptr, nullptr },
        { "waist0",  { {"wcButtFitCost",0} },                                                       End::Next,  300, 0,  0,  kNeedNone, "Old colliders, same Waist. Worse? pcwnext", nullptr, nullptr },
        { "f4off",   { {"wcButtFitCost",1}, {"wcSkinRowCover",0} },                                 End::Next,  300, 0,  0,  kNeedNone, "Waist on. Named belt colliders inside her? pcwnext", nullptr, nullptr },
        { "f4on",    { {"wcSkinRowCover",1} },                                                      End::Next,  300, 0,  0,  kNeedNone, "Named colliders on her skin now? pcwnext", nullptr, nullptr },
        { "done",    { {"wcButtFitCost",1}, {"wcButtTopSpine",0.45f}, {"wcSkinRowCover",1} },       End::Time,  10,  0,  0,  kNeedNone, "Done. Which looked best?", nullptr, nullptr },
    };

    constexpr Step kTh1[] = {

        { "ready",   { {"wcHipFitCover",0}, {"wcHipTopRule",1}, {"wcSkinRowCover",1} },            End::Time,  10,  0,  0,  kNeedNone, "By an NPC in a skirt, visualizer on.", nullptr, nullptr },
        { "old",     { {"wcHipFitCover",0}, {"wcHipTopRule",1} },                                   End::Next,  300, 0,  0,  kNeedNone, "Old thigh tops. Skin through the skirt? pcwnext", nullptr, nullptr },
        { "new",     { {"wcHipFitCover",1}, {"wcHipTopRule",0} },                                   End::Next,  300, 0,  0,  kNeedNone, "New thigh tops, top one kept. On her hips? pcwnext", nullptr, nullptr },
        { "f4off",   { {"wcSkinRowCover",0} },                                                      End::Next,  300, 0,  0,  kNeedNone, "Named colliders never out. Worse? pcwnext", nullptr, nullptr },
        { "f4on",    { {"wcSkinRowCover",1} },                                                      End::Next,  300, 0,  0,  kNeedNone, "Named colliders on her skin again. pcwnext", nullptr, nullptr },
        { "chair",   { {"wcHipFitCover",1} },                                                       End::Next,  300, 0,  0,  kNeedNone, "Make her sit in a chair. Hips covered? pcwnext", nullptr, nullptr },
        { "sneak",   { {"wcHipFitCover",1} },                                                       End::Next,  300, 0,  0,  kNeedNone, "Make her sneak. Hips covered? pcwnext", nullptr, nullptr },
        { "modesty", { {"wcHipFitCover",1} },                                                       End::Next,  300, 0,  0,  kNeedNone, "The modesty pose. Top collider sticks out? pcwnext", nullptr, nullptr },
        { "robe",    { {"wcHipFitCover",1} },                                                       End::Next,  300, 0,  0,  kNeedNone, "Now a robe on her, standing. Robe through? pcwnext", nullptr, nullptr },
        { "robe0",   { {"wcHipFitCover",0}, {"wcHipTopRule",1} },                                   End::Next,  300, 0,  0,  kNeedNone, "Old thigh tops, same robe. Worse? pcwnext", nullptr, nullptr },
        { "done",    { {"wcHipFitCover",1}, {"wcHipTopRule",0}, {"wcSkinRowCover",1} },             End::Time,  10,  0,  0,  kNeedNone, "Done. Which looked best?", nullptr, nullptr },
    };

    constexpr Step kEp1[] = {

        { "ready",   { {"wcEpFit",1}, {"wcBreastFitMirror",1}, {"sbFitWorkerPing",0} },             End::Time,  10,  0,  0,  kNeedNone, "Strip Sofia fully, type trk. Watch her hips.", nullptr, nullptr },
        { "old",     { {"wcEpFit",0} },                                                             End::Next,  300, 0,  0,  kNeedNone, "OFF on purpose: old fit. Hips stick out? pcwnext", nullptr, nullptr },
        { "new",     { {"wcEpFit",1} },                                                             End::Next,  300, 0,  0,  kNeedNone, "New fit, both points move. Close to skin? pcwnext", nullptr, nullptr },
        { "mirror",  { {"wcEpFit",1} },                                                             End::Next,  300, 0,  0,  kNeedNone, "Left side same as right? Breasts too? pcwnext", nullptr, nullptr },
        { "brmir0",  { {"wcBreastFitMirror",0}, {"sbFitWorkerPing",1} },                            End::Next,  300, 0,  0,  kNeedNone, "OFF on purpose: old breast fit, rebuilt. Lopsided? pcwnext", nullptr, nullptr },
        { "brmir1",  { {"wcBreastFitMirror",1}, {"sbFitWorkerPing",2} },                            End::Next,  300, 0,  0,  kNeedNone, "Breast mirror on, rebuilt. Even again? pcwnext", nullptr, nullptr },
        { "auri",    { {"wcEpFit",1} },                                                             End::Next,  300, 0,  0,  kNeedNone, "Now Auri, strip her fully. Thin hips out? pcwnext", nullptr, nullptr },
        { "auri0",   { {"wcEpFit",0} },                                                             End::Next,  300, 0,  0,  kNeedNone, "OFF on purpose: old fit on Auri. Worse? pcwnext", nullptr, nullptr },
        { "dress",   { {"wcEpFit",1} },                                                             End::Next,  300, 0,  0,  kNeedNone, "Back to Sofia: dress her in a skirt first. pcwnext", nullptr, nullptr },
        { "skirt",   { {"wcEpFit",1} },                                                             End::Next,  300, 0,  0,  kNeedNone, "Skirt on Sofia. Hips through it? pcwnext", nullptr, nullptr },
        { "skirt0",  { {"wcEpFit",0} },                                                             End::Next,  300, 0,  0,  kNeedNone, "OFF on purpose: old fit, same skirt. Worse? pcwnext", nullptr, nullptr },
        { "robe",    { {"wcEpFit",1} },                                                             End::Next,  300, 0,  0,  kNeedNone, "Now a long robe on her. Belly right? pcwnext", nullptr, nullptr },
        { "armour",  { {"wcEpFit",1} },                                                             End::Next,  300, 0,  0,  kNeedNone, "Vindictor or Pioneer on her. Armour fit right? pcwnext", nullptr, nullptr },
        { "waist",   { {"wcEpFit",1} },                                                             End::Next,  300, 0,  0,  kNeedNone, "The Derketo Waist on her. Tabard through? pcwnext", nullptr, nullptr },
        { "done",    { {"wcEpFit",1}, {"wcBreastFitMirror",1} },                                    End::Time,  10,  0,  0,  kNeedNone, "Done. Which looked best?", nullptr, nullptr },
    };

    constexpr Step kEp2[] = {

        { "ready",   { {"wcEpFit",1}, {"wcBreastFitMirror",1}, {"sbFitWorkerPing",0} },             End::Time,  10,  0,  0,  kNeedNone, "By Sofia, type trk. World Colliders on clothes.", nullptr, nullptr },
        { "dress",   { {"wcEpFit",1} },                                                             End::Next,  300, 0,  0,  kNeedNone, "Dress Sofia in a skirt first, then pcwnext", nullptr, nullptr },
        { "skirt",   { {"wcEpFit",1} },                                                             End::Next,  300, 0,  0,  kNeedNone, "Skirt on. Hips through the skirt? pcwnext", nullptr, nullptr },
        { "skirt0",  { {"wcEpFit",0} },                                                             End::Next,  300, 0,  0,  kNeedNone, "OFF on purpose: old fit, same skirt. Worse? pcwnext", nullptr, nullptr },
        { "armour",  { {"wcEpFit",1} },                                                             End::Next,  300, 0,  0,  kNeedNone, "Put Vindictor or Pioneer on her. Fit right? pcwnext", nullptr, nullptr },
        { "armour0", { {"wcEpFit",0} },                                                             End::Next,  300, 0,  0,  kNeedNone, "OFF on purpose: old fit, same armour. Worse? pcwnext", nullptr, nullptr },
        { "waist",   { {"wcEpFit",1} },                                                             End::Next,  300, 0,  0,  kNeedNone, "Put the Derketo Waist on her. Tabard through? pcwnext", nullptr, nullptr },
        { "strip",   { {"wcEpFit",1} },                                                             End::Next,  300, 0,  0,  kNeedNone, "Strip Sofia fully for the breast test. pcwnext", nullptr, nullptr },
        { "brmir0",  { {"wcBreastFitMirror",0}, {"sbFitWorkerPing",1} },                            End::Next,  300, 0,  0,  kNeedNone, "OFF on purpose: old breast fit, rebuilt. Lopsided? pcwnext", nullptr, nullptr },
        { "brmir1",  { {"wcBreastFitMirror",1}, {"sbFitWorkerPing",2} },                            End::Next,  300, 0,  0,  kNeedNone, "Breast mirror on, rebuilt. Even again? pcwnext", nullptr, nullptr },
        { "done",    { {"wcEpFit",1}, {"wcBreastFitMirror",1} },                                    End::Time,  10,  0,  0,  kNeedNone, "Done. Which looked best?", nullptr, nullptr },
    };

    constexpr Step kBf1[] = {

        { "ready",   { {"bodyFollowThighTop",1}, {"bodyFollowWaist",1} },                           End::Time,  10,  0,  0,  kNeedNone, "By Sofia, type trd and trk. Hips and waist.", nullptr, nullptr },
        { "tt0",     { {"bodyFollowThighTop",0} },                                                  End::Next,  300, 0,  0,  kNeedNone, "OFF on purpose: thigh tops rigid. Look at her hips. pcwnext", nullptr, nullptr },
        { "tt1",     { {"bodyFollowThighTop",1} },                                                  End::Next,  300, 0,  0,  kNeedNone, "Thigh tops follow her pelvis. On her skin? pcwnext", nullptr, nullptr },
        { "wa0",     { {"bodyFollowWaist",0} },                                                     End::Next,  300, 0,  0,  kNeedNone, "OFF on purpose: waist rigid. Look at her waist. pcwnext", nullptr, nullptr },
        { "wa1",     { {"bodyFollowWaist",1} },                                                     End::Next,  300, 0,  0,  kNeedNone, "Waist follows pelvis and belly. Better? pcwnext", nullptr, nullptr },
        { "sneak0",  { {"bodyFollowThighTop",0}, {"bodyFollowWaist",0} },                           End::Next,  300, 0,  0,  kNeedNone, "OFF on purpose: both rigid. Make her sneak. pcwnext", nullptr, nullptr },
        { "sneak1",  { {"bodyFollowThighTop",1}, {"bodyFollowWaist",1} },                           End::Next,  300, 0,  0,  kNeedNone, "Both on, same sneak. Closer to her skin? pcwnext", nullptr, nullptr },
        { "chair0",  { {"bodyFollowThighTop",0}, {"bodyFollowWaist",0} },                           End::Next,  300, 0,  0,  kNeedNone, "OFF on purpose: both rigid. Sit her in a chair. pcwnext", nullptr, nullptr },
        { "chair1",  { {"bodyFollowThighTop",1}, {"bodyFollowWaist",1} },                           End::Next,  300, 0,  0,  kNeedNone, "Both on, same chair. Hips and waist right? pcwnext", nullptr, nullptr },
        { "press",   { {"bodyFollowThighTop",1}, {"bodyFollowWaist",1} },                           End::Next,  300, 0,  0,  kNeedNone, "Stand her up. Hold your hand still on her waist. Buzz? pcwnext", nullptr, nullptr },
        { "skirt0",  { {"bodyFollowThighTop",0}, {"bodyFollowWaist",0} },                           End::Next,  300, 0,  0,  kNeedNone, "OFF on purpose: dress her in a skirt, both rigid. pcwnext", nullptr, nullptr },
        { "skirt1",  { {"bodyFollowThighTop",1}, {"bodyFollowWaist",1} },                           End::Next,  300, 0,  0,  kNeedNone, "Both on, same skirt. Clips less? pcwnext", nullptr, nullptr },
        { "redress", { {"bodyFollowThighTop",1}, {"bodyFollowWaist",1} },                           End::Next,  300, 0,  0,  kNeedNone, "Both on: take the skirt off, put it back. Same? pcwnext", nullptr, nullptr },
        { "auri0",   { {"bodyFollowThighTop",0}, {"bodyFollowWaist",0} },                           End::Next,  300, 0,  0,  kNeedNone, "OFF on purpose: now Auri, both rigid. Sneak her. pcwnext", nullptr, nullptr },
        { "auri1",   { {"bodyFollowThighTop",1}, {"bodyFollowWaist",1} },                           End::Next,  300, 0,  0,  kNeedNone, "Both on, Auri same sneak. Better? pcwnext", nullptr, nullptr },
        { "done",    { {"bodyFollowThighTop",1}, {"bodyFollowWaist",1} },                           End::Time,  10,  0,  0,  kNeedNone, "Done. Thigh tops and waist: keep them on?", nullptr, nullptr },
    };

    constexpr Step kBf0[] = {

        { "ready",   { {"wcBreastFitAsync",0} },                       End::Time,  10,  0,  0,  kNeedNone, "By Sofia, type trk. Breast fit timing.", nullptr, nullptr },
        { "main",    { {"wcBreastFitAsync",0} },                       End::Next,  300, 0,  0,  kNeedNone, "Main thread. Take her top off, then on. pcwnext", nullptr, nullptr },
        { "worker",  { {"wcBreastFitAsync",1} },                       End::Next,  300, 0,  0,  kNeedNone, "On the worker. Top off, then on again. pcwnext", nullptr, nullptr },
        { "look",    { {"wcBreastFitAsync",1} },                       End::Next,  300, 0,  0,  kNeedNone, "Rows on her skin as before? Any hitch? pcwnext", nullptr, nullptr },
        { "done",    { {"wcBreastFitAsync",1} },                       End::Time,  10,  0,  0,  kNeedNone, "Done. The worker stays on.", nullptr, nullptr },
    };

    constexpr Step kShl9[] = {

        { "ready",   { {"hsModel",0}, {"hsLog",2}, {"hsStateHud",1}, {"genBendPlayerFrame",1}, {"genBendPlayerLiveLvl",1}, {"hsGrab",0}, {"hsGrabNpc",0}, {"hsGrabWrist",1}, {"hsGrabFingers",1}, {"hsGrabNode",1}, {"hsGrabWristTiltDeg",15.8f}, {"hsGrabThumbPose",0}, {"hsGrabThumbCurve",0}, {"hsGrabNpcPull",0}, {"hsTipFit",0}, {"hsGrabPassEarly",0}, {"hsHiggsHeldIgnore",1}, {"hsFsmpBlind",1}, {"hsFsmpReswap",1}, {"tuneFramePoll",1} }, End::Time,  10,  0,  0,  kNeedNone, "No NPC near you.", nullptr, nullptr },
        { "noscene", { {"hsModel",1} },                                      End::Time,  5,   0,  0,  kNeedNoScene, "No sex scene nearby. Good.", nullptr, nullptr },
        { "rise",    {  },                                                   End::Hard,  300, 0,  0,  kNeedNone, "Stroke yours until HARD shows.", nullptr, nullptr },
        { "tilt16",  { {"hsGrab",3} },                                       End::Next,  300, 0,  0,  kNeedNone, "B95 tilt 15.8: grab, twist. Thumb edge inside it? pcwnext", nullptr, nullptr },
        { "tilt8",   { {"hsGrabWristTiltDeg",8} },                           End::Next,  300, 0,  0,  kNeedNone, "Tilt 8: grab, twist. Thumb edge in, level, or pinky? pcwnext", nullptr, nullptr },
        { "tilt0",   { {"hsGrabWristTiltDeg",0} },                           End::Next,  300, 0,  0,  kNeedNone, "Tilt 0, flat: grab, twist. Level on it now? pcwnext", nullptr, nullptr },
        { "thumb1",  { {"hsGrabThumbPose",1}, {"hsGrabThumbCurve",1} },      End::Next,  300, 0,  0,  kNeedNone, "Thumb ON: grab it. Does your thumb close on it? pcwnext", nullptr, nullptr },
        { "thumb0",  { {"hsGrabThumbPose",0}, {"hsGrabThumbCurve",0} },      End::Next,  300, 0,  0,  kNeedNone, "Thumb OFF, B95: grab again. Thumb open again? pcwnext", nullptr, nullptr },
        { "npcrise", { {"hsGrab",0} },                                       End::Next,  300, 0,  0,  kNeedNone, "Your grab OFF. Strip a man fully, stroke him hard. pcwnext", nullptr, nullptr },
        { "npcold",  { {"hsGrabNpc",2} },                                    End::Next,  300, 0,  0,  kNeedNone, "B95 man: HIGGS-grab his shaft. Too up? Too big? pcwnext", nullptr, nullptr },
        { "npcfit",  { {"hsModel",0}, {"hsTipFit",2} },                      End::Time,  5,   0,  0,  kNeedNone, "Shafts OFF: rebuilt on the skin now. Wait.", nullptr, nullptr },
        { "npcnew",  { {"hsModel",1}, {"hsGrabNpcPull",1}, {"hsGrabPassEarly",1} }, End::Next, 300, 0, 0, kNeedNone, "New: HIGGS-grab his shaft again. In your hand now? pcwnext", nullptr, nullptr },
        { "drag",    {  },                                                   End::Next,  300, 0,  0,  kNeedNone, "Pull him by it. Stays in your hand? pcwnext", nullptr, nullptr },
        { "mine",    { {"hsGrabNpc",0}, {"hsGrab",3}, {"hsGrabThumbPose",1}, {"hsGrabThumbCurve",1} }, End::Next, 300, 0, 0, kNeedNone, "His grab OFF. Yours, all new: grab, twist, slide. Right? pcwnext", nullptr, nullptr },
        { "off",     { {"hsGrab",0}, {"hsGrabNpc",0} },                      End::Time,  10,  0,  0,  kNeedNone, "Done. Tell me how each part felt.", nullptr, nullptr },
    };

    constexpr Step kFuta1[] = {

        { "ready",   { {"hsModel",1}, {"hsNpc",1}, {"hsFuta",1}, {"hsLog",2}, {"hsShowingCheck",1}, {"hsTestFuta",0}, {"hsTestBend",-1}, {"hsGrabNpc",2} }, End::Time,  15,  0,  0,  kNeedNone, "Strip Sofia fully, then prid her in the console.", nullptr, nullptr },
        { "give",    { {"hsTestFuta",1} },                                   End::Next,  300, 0,  0,  kNeedNone, "Giving Sofia the futa. Shaft shows on her? pcwnext", nullptr, nullptr },
        { "touch",   {  },                                                   End::Next,  300, 0,  0,  kNeedNone, "Push her shaft with your hand. Swings like a man's? pcwnext", nullptr, nullptr },
        { "rise",    { {"hsTestBend",7} },                                   End::Next,  300, 0,  0,  kNeedNone, "Raising her shaft now. Longer, stiffer, no pop? pcwnext", nullptr, nullptr },
        { "grab",    {  },                                                   End::Next,  300, 0,  0,  kNeedNone, "HIGGS-grab her shaft. Stays in your hand? pcwnext", nullptr, nullptr },
        { "dress",   {  },                                                   End::Next,  300, 0,  0,  kNeedNone, "Dress her again. Her shaft gone? pcwnext", nullptr, nullptr },
        { "strip",   {  },                                                   End::Next,  300, 0,  0,  kNeedNone, "Strip her fully again. Shaft back? pcwnext", nullptr, nullptr },
        { "take",    { {"hsTestFuta",0}, {"hsTestBend",-1} },                End::Next,  300, 0,  0,  kNeedNone, "Futa OFF now: taking it away. Gone from her? pcwnext", nullptr, nullptr },
        { "done",    {  },                                                   End::Time,  10,  0,  0,  kNeedNone, "Done. Tell me how her shaft looked and felt.", nullptr, nullptr },
    };

    constexpr Step kShl12[] = {

        { "ready",   { {"hsModel",1}, {"hsPlayer",1}, {"hsLog",2}, {"hsGrab",0}, {"hsGrabNpc",0}, {"hsGrabGateDeg",30}, {"hsGrabGateReachU",5.6f}, {"hsShowingCheck",1} }, End::Time,  10,  0,  0,  kNeedNone, "Strip yourself fully, no NPC near you.", nullptr, nullptr },
        { "noscene", {  },                                                   End::Time,  5,   0,  0,  kNeedNoScene, "No sex scene nearby. Good.", nullptr, nullptr },
        { "rise",    {  },                                                   End::Hard,  300, 0,  0,  kNeedNone, "Stroke yours until HARD shows.", nullptr, nullptr },
        { "straight", { {"hsGrab",3} },                                      End::Next,  300, 0,  0,  kNeedNone, "Gate on. Grab yours straight across your palm. Holds? pcwnext", nullptr, nullptr },
        { "deg20",   {  },                                                   End::Next,  300, 0,  0,  kNeedNone, "Grab it about 20 degrees off your palm's line. Holds? pcwnext", nullptr, nullptr },
        { "deg45",   {  },                                                   End::Next,  300, 0,  0,  kNeedNone, "Grab it 45 degrees off. Refused, nothing moves? pcwnext", nullptr, nullptr },
        { "cross",   {  },                                                   End::Next,  300, 0,  0,  kNeedNone, "Grab it crosswise, along your fingers. Refused? pcwnext", nullptr, nullptr },
        { "far",     {  },                                                   End::Next,  300, 0,  0,  kNeedNone, "Grab it with your fingers only, palm away. Refused? pcwnext", nullptr, nullptr },
        { "gateoff", { {"hsGrabGateDeg",0}, {"hsGrabGateReachU",0} },         End::Next,  300, 0,  0,  kNeedNone, "Gate OFF now. Grab 45 degrees off. Grabs as before? pcwnext", nullptr, nullptr },
        { "npcrise", { {"hsGrab",0}, {"hsGrabGateDeg",30}, {"hsGrabGateReachU",5.6f} }, End::Next,  300, 0,  0,  kNeedNone, "Your grab OFF. Strip a man fully, stroke him hard. pcwnext", nullptr, nullptr },
        { "npc",     { {"hsGrabNpc",2} },                                    End::Next,  300, 0,  0,  kNeedNone, "HIGGS-grab his shaft. Same as before, no gate? pcwnext", nullptr, nullptr },
        { "off",     { {"hsGrab",0}, {"hsGrabNpc",0} },                      End::Time,  10,  0,  0,  kNeedNone, "Done. Was the gate right? Tell me.", nullptr, nullptr },
    };

    constexpr Step kShl13[] = {

        { "ready",   { {"hsModel",1}, {"hsPlayer",1}, {"hsLog",2}, {"hsGrab",0}, {"hsGrabNpc",0}, {"hsGrabGateDeg",20}, {"hsGrabGateReachU",5.6f}, {"hsGrabNeedOpen",1}, {"hsShowingCheck",1} }, End::Time,  10,  0,  0,  kNeedNone, "Strip yourself fully, no NPC near you.", nullptr, nullptr },
        { "noscene", {  },                                                   End::Time,  5,   0,  0,  kNeedNoScene, "No sex scene nearby. Good.", nullptr, nullptr },
        { "rise",    {  },                                                   End::Hard,  300, 0,  0,  kNeedNone, "Stroke yours until HARD shows.", nullptr, nullptr },
        { "open",    { {"hsGrab",3} },                                       End::Next,  300, 0,  0,  kNeedNone, "Open hand on yours, then close it. Grabs? pcwnext", nullptr, nullptr },
        { "fist",    {  },                                                   End::Next,  300, 0,  0,  kNeedNone, "Close your fist away, move it onto yours. No grab? pcwnext", nullptr, nullptr },
        { "reopen",  {  },                                                   End::Next,  300, 0,  0,  kNeedNone, "Now open your hand there, close it. Grabs? pcwnext", nullptr, nullptr },
        { "slip",    {  },                                                   End::Next,  300, 0,  0,  kNeedNone, "Slide off its tip, come back still closed. No grab? pcwnext", nullptr, nullptr },
        { "regrab",  {  },                                                   End::Next,  300, 0,  0,  kNeedNone, "Open there, close again. Grabs again? pcwnext", nullptr, nullptr },
        { "turn",    {  },                                                   End::Next,  300, 0,  0,  kNeedNone, "Grab 45 degrees off, turn in still closed. No grab? pcwnext", nullptr, nullptr },
        { "deg15",   {  },                                                   End::Next,  300, 0,  0,  kNeedNone, "Gate 20: grab about 15 degrees off. Holds? pcwnext", nullptr, nullptr },
        { "deg25",   {  },                                                   End::Next,  300, 0,  0,  kNeedNone, "Grab about 25 degrees off. Refused, nothing moves? pcwnext", nullptr, nullptr },
        { "openoff", { {"hsGrabNeedOpen",0} },                               End::Next,  300, 0,  0,  kNeedNone, "Open-first rule OFF now. Fist onto yours: grabs? pcwnext", nullptr, nullptr },
        { "off",     { {"hsGrab",0}, {"hsGrabNeedOpen",1} },                 End::Time,  10,  0,  0,  kNeedNone, "Done. Was the grab start right? Tell me.", nullptr, nullptr },
    };

    constexpr Step kHold1[] = {

        { "ready",   { {"hsModel",1}, {"hsPlayer",1}, {"hsLog",2}, {"hsGrab",0}, {"hsGrabNpc",0}, {"hsGrabNeedOpen",1}, {"hsShowingCheck",1}, {"hsHold",1}, {"hsHoldButton",-1}, {"hsHoldBendDeg",25}, {"hsHoldGameBlock",1}, {"hsHoldHiggsOff",1} }, End::Time,  10,  0,  0,  kNeedNone, "Strip yourself fully, fists out, no NPC near.", nullptr, nullptr },
        { "noscene", {  },                                                   End::Time,  5,   0,  0,  kNeedNoScene, "No sex scene nearby. Good.", nullptr, nullptr },
        { "rise",    {  },                                                   End::Hard,  300, 0,  0,  kNeedNone, "Stroke yours until HARD shows.", nullptr, nullptr },
        { "lock",    { {"hsGrab",3} },                                       End::Next,  300, 0,  0,  kNeedNone, "Grab yours, then pull that trigger. Locked? pcwnext", nullptr, nullptr },
        { "move",    {  },                                                   End::Next,  300, 0,  0,  kNeedNone, "Hand slowly forward and back. Hips follow? pcwnext", nullptr, nullptr },
        { "release", {  },                                                   End::Next,  300, 0,  0,  kNeedNone, "Let the trigger go only. Hand slides again? pcwnext", nullptr, nullptr },
        { "far",     {  },                                                   End::Next,  300, 0,  0,  kNeedNone, "Pull again, push far forward. Hold lets go? pcwnext", nullptr, nullptr },
        { "open",    {  },                                                   End::Next,  300, 0,  0,  kNeedNone, "Lock, then open your hand. Hips back at once? pcwnext", nullptr, nullptr },
        { "sword",   {  },                                                   End::Next,  300, 0,  0,  kNeedNone, "Sword sheathed in that hand. Grab, pull. Sheathed? pcwnext", nullptr, nullptr },
        { "spell",   {  },                                                   End::Next,  300, 0,  0,  kNeedNone, "Spell in that hand. Grab, pull. No cast? pcwnext", nullptr, nullptr },
        { "left",    {  },                                                   End::Next,  300, 0,  0,  kNeedNone, "Left hand: grab, pull, forward and back. pcwnext", nullptr, nullptr },
        { "bendoff", { {"hsHoldBendDeg",0} },                                End::Next,  300, 0,  0,  kNeedNone, "Bend OFF now. Lock: no strokes, hips still? pcwnext", nullptr, nullptr },
        { "sofia",   { {"hsHoldBendDeg",25} },                               End::Next,  300, 0,  0,  kNeedNone, "Bend ON. At Sofia: lock, push. She not grabbed? pcwnext", nullptr, nullptr },
        { "early",   {  },                                                   End::Next,  300, 0,  0,  kNeedNone, "Pull first, then close on it. No lock? pcwnext", nullptr, nullptr },
        { "holdoff", { {"hsHold",0} },                                       End::Next,  300, 0,  0,  kNeedNone, "Hold OFF now. Grab, pull: slides as before? pcwnext", nullptr, nullptr },
        { "off",     { {"hsGrab",0}, {"hsHold",1} },                         End::Time,  10,  0,  0,  kNeedNone, "Done. Tell me how your hips looked.", nullptr, nullptr },
    };

    constexpr Step kCum2[] = {

        { "ready",   { {"hsModel",1}, {"hsPlayer",1}, {"hsLog",2}, {"hsGrab",0}, {"hsHold",1}, {"hsGrabNeedOpen",1}, {"hsOCum",0}, {"hsOCumTrack",1}, {"hsOCumHit",1}, {"hsOCumBumperU",30}, {"hsOCumStop",1}, {"hsOCumHair",0.3f}, {"hsOCumEyeS",3}, {"hsOCumMouthS",3}, {"hsOCumSoft",1}, {"hsOCumArousal",50}, {"hsOCumEvents",1}, {"hsOCumMarks",1}, {"hsOCumSplash",1}, {"eyeTouch",1} }, End::Time,  10,  0,  0,  kNeedNone, "Strip fully. Stand one meter from a standing woman.", nullptr, nullptr },
        { "noscene", {  },                                                   End::Time,  5,   0,  0,  kNeedNoScene, "No sex scene nearby. Good.", nullptr, nullptr },
        { "rise",    {  },                                                   End::Hard,  300, 0,  0,  kNeedNone, "Stroke yours until HARD shows.", nullptr, nullptr },
        { "chest",   { {"hsGrab",3}, {"hsOCum",1} },                         End::Next,  300, 0,  0,  kNeedNone, "Ten quick full strokes. Fire at her chest. pcwnext", nullptr, nullptr },
        { "belly",   {  },                                                   End::Next,  300, 0,  0,  kNeedNone, "Soft now? Stroke hard again, fire at her belly. pcwnext", nullptr, nullptr },
        { "eyes",    {  },                                                   End::Next,  300, 0,  0,  kNeedNone, "Hard again. Fire at her eyes. Did one close? pcwnext", nullptr, nullptr },
        { "mouth",   {  },                                                   End::Next,  300, 0,  0,  kNeedNone, "Hard again. Fire at her mouth. Did it open? pcwnext", nullptr, nullptr },
        { "back",    {  },                                                   End::Next,  300, 0,  0,  kNeedNone, "Walk behind her. Hard again, fire at her butt. pcwnext", nullptr, nullptr },
        { "legs",    {  },                                                   End::Next,  300, 0,  0,  kNeedNone, "Hard again. Fire low at her legs or feet. pcwnext", nullptr, nullptr },
        { "bump0",   { {"hsOCumBumperU",0} },                                End::Next,  300, 0,  0,  kNeedNone, "Bumper pass OFF now. Fire at her belly again. pcwnext", nullptr, nullptr },
        { "stop0",   { {"hsOCumBumperU",30}, {"hsOCumStop",0} },             End::Next,  300, 0,  0,  kNeedNone, "Drop stop OFF now. Fire at her chest again. pcwnext", nullptr, nullptr },
        { "soft0",   { {"hsOCumStop",1}, {"hsOCumSoft",0}, {"hsOCumArousal",0} }, End::Next, 300, 0, 0, kNeedNone, "Soft after fire OFF now. Fire once. Still hard? pcwnext", nullptr, nullptr },
        { "off",     { {"hsOCumSoft",1}, {"hsOCumArousal",50}, {"hsOCumHit",0} }, End::Next, 300, 0, 0, kNeedNone, "Step two hits OFF now. Fire at her chest. pcwnext", nullptr, nullptr },
        { "done",    { {"hsGrab",0}, {"hsOCum",1}, {"hsOCumHit",1} },        End::Time,  10,  0,  0,  kNeedNone, "Done. Tell me: stains, eye, mouth, soft after?", nullptr, nullptr },
    };

    constexpr Step kHold2[] = {

        { "ready",     { {"hsModel",1}, {"hsPlayer",1}, {"hsLog",2}, {"hsGrab",0}, {"hsGrabNpc",0}, {"hsGrabNeedOpen",1}, {"hsShowingCheck",1}, {"hsHold",1}, {"hsHoldButton",-1}, {"hsHoldBendDeg",15}, {"hsHoldGameBlock",1}, {"hsHoldHiggsOff",1}, {"hsHoldTravelU",20}, {"hsPalmGuard",1} }, End::Time,  10,  0,  0,  kNeedNone, "Strip yourself fully, fists out, no NPC near.", nullptr, nullptr },
        { "noscene",   {  },                                                 End::Time,  5,   0,  0,  kNeedNoScene, "No sex scene nearby. Good.", nullptr, nullptr },
        { "rise",      {  },                                                 End::Hard,  300, 0,  0,  kNeedNone, "Stroke yours until HARD shows.", nullptr, nullptr },
        { "lock",      { {"hsGrab",3} },                                     End::Next,  300, 0,  0,  kNeedNone, "Grab yours, then pull that trigger. Locked? pcwnext", nullptr, nullptr },
        { "fwd10",     {  },                                                 End::Next,  300, 0,  0,  kNeedNone, "Push your hand 10 u forward. Hips travel, feet stay? pcwnext", nullptr, nullptr },
        { "fwd20",     {  },                                                 End::Next,  300, 0,  0,  kNeedNone, "Push on to 20 u forward. Knees bend, feet planted? pcwnext", nullptr, nullptr },
        { "back",      {  },                                                 End::Next,  300, 0,  0,  kNeedNone, "Now pull back past your start. Hips go back? pcwnext", nullptr, nullptr },
        { "side",      {  },                                                 End::Next,  300, 0,  0,  kNeedNone, "Hand sideways, left then right. Hips follow? pcwnext", nullptr, nullptr },
        { "updown",    {  },                                                 End::Next,  300, 0,  0,  kNeedNone, "Hand up, then down. Shaft and hips follow? pcwnext", nullptr, nullptr },
        { "past",      {  },                                                 End::Next,  300, 0,  0,  kNeedNone, "Push past 20 u forward. Hold lets go there? pcwnext", nullptr, nullptr },
        { "open",      {  },                                                 End::Next,  300, 0,  0,  kNeedNone, "Lock, push forward, open your hand. Hips back at once? pcwnext", nullptr, nullptr },
        { "travel10",  { {"hsHoldTravelU",10} },                             End::Next,  300, 0,  0,  kNeedNone, "Limit 10 u now. Lock, push. Lets go sooner? pcwnext", nullptr, nullptr },
        { "bendoff",   { {"hsHoldBendDeg",0}, {"hsHoldTravelU",20} },        End::Next,  300, 0,  0,  kNeedNone, "Bend OFF: travel only. Lock, forward and back. Look? pcwnext", nullptr, nullptr },
        { "sword",     { {"hsHoldBendDeg",15} },                             End::Next,  300, 0,  0,  kNeedNone, "Bend ON. Sword sheathed there. Grab, pull. Sheathed? pcwnext", nullptr, nullptr },
        { "spell",     {  },                                                 End::Next,  300, 0,  0,  kNeedNone, "Spell in that hand. Grab, pull. No cast? pcwnext", nullptr, nullptr },
        { "left",      {  },                                                 End::Next,  300, 0,  0,  kNeedNone, "Left hand: grab, pull, forward and back. Hips travel? pcwnext", nullptr, nullptr },
        { "sofia",     {  },                                                 End::Next,  300, 0,  0,  kNeedNone, "At Sofia: lock, push toward her. She not grabbed? pcwnext", nullptr, nullptr },
        { "early",     {  },                                                 End::Next,  300, 0,  0,  kNeedNone, "Pull first, then close on it. No lock? pcwnext", nullptr, nullptr },
        { "traveloff", { {"hsHoldTravelU",0} },                              End::Next,  300, 0,  0,  kNeedNone, "Travel OFF (B100). Push far: lets go at the bend? pcwnext", nullptr, nullptr },
        { "off",       { {"hsGrab",0}, {"hsHoldTravelU",20} },               End::Time,  10,  0,  0,  kNeedNone, "Done. Tell me how your hips and legs looked.", nullptr, nullptr },
    };

    constexpr Step kCum1[] = {

        { "ready",   { {"hsModel",1}, {"hsPlayer",1}, {"hsLog",2}, {"hsGrab",0}, {"hsGrabNpc",0}, {"hsGrabNeedOpen",1}, {"hsShowingCheck",1}, {"hsHold",1}, {"hsOCum",0}, {"hsOCumLegFrac",0.25f}, {"hsOCumPairs",10}, {"hsOCumWindowS",5}, {"hsOCumTipU",3}, {"hsOCumTrack",1} }, End::Time,  10,  0,  0,  kNeedNone, "Strip yourself fully. Stand 1 m from a wall.", nullptr, nullptr },
        { "noscene", {  },                                                   End::Time,  5,   0,  0,  kNeedNoScene, "No sex scene nearby. Good.", nullptr, nullptr },
        { "rise",    {  },                                                   End::Hard,  300, 0,  0,  kNeedNone, "Stroke yours until HARD shows.", nullptr, nullptr },
        { "slow",    { {"hsGrab",3}, {"hsOCum",1} },                         End::Next,  300, 0,  0,  kNeedNone, "Ten slow full strokes over ten seconds. Nothing fires? pcwnext", nullptr, nullptr },
        { "wiggle",  {  },                                                   End::Next,  300, 0,  0,  kNeedNone, "Tiny fast wiggles only. Nothing fires? pcwnext", nullptr, nullptr },
        { "fire",    {  },                                                   End::Next,  300, 0,  0,  kNeedNone, "Ten quick full strokes in five seconds, at the wall. pcwnext", nullptr, nullptr },
        { "again",   {  },                                                   End::Next,  300, 0,  0,  kNeedNone, "Ten more quick strokes. Fires again? pcwnext", nullptr, nullptr },
        { "her1",    {  },                                                   End::Next,  300, 0,  0,  kNeedNone, "Face a standing woman, one meter. Fire at her chest. pcwnext", nullptr, nullptr },
        { "her2",    {  },                                                   End::Next,  300, 0,  0,  kNeedNone, "Fire at her belly or thighs. pcwnext", nullptr, nullptr },
        { "her3",    {  },                                                   End::Next,  300, 0,  0,  kNeedNone, "Walk behind her. Fire at her back or butt. pcwnext", nullptr, nullptr },
        { "far",     {  },                                                   End::Next,  300, 0,  0,  kNeedNone, "Step back three meters, aim up. Where did it land? pcwnext", nullptr, nullptr },
        { "hold",    {  },                                                   End::Next,  300, 0,  0,  kNeedNone, "Lock the hold with the trigger, stroke. Nothing fires? pcwnext", nullptr, nullptr },
        { "off",     { {"hsOCum",0} },                                       End::Next,  300, 0,  0,  kNeedNone, "OCum fire OFF now. Ten quick strokes. Nothing? pcwnext", nullptr, nullptr },
        { "done",    { {"hsGrab",0}, {"hsOCum",1} },                         End::Time,  10,  0,  0,  kNeedNone, "Done. How did the shot look? Tell me.", nullptr, nullptr },
    };

    constexpr Step kShl11[] = {

        { "ready",   { {"hsModel",0}, {"hsLog",2}, {"hsStateHud",1}, {"genBendPlayerFrame",1}, {"genBendPlayerLiveLvl",1}, {"hsGrab",0}, {"hsGrabNpc",0}, {"hsGrabWrist",1}, {"hsGrabFingers",1}, {"hsGrabWristLine",1}, {"hsGrabFeedVel",0}, {"hsTipFitAlong",0}, {"hsTipFitAsync",1}, {"hsGrabPullRamp",1}, {"hsGrabNpcPull",1}, {"hsGrabNode",1}, {"hsFsmpBlind",1}, {"hsFsmpReswap",1}, {"tuneFramePoll",1} }, End::Time,  10,  0,  0,  kNeedNone, "No NPC near you.", nullptr, nullptr },
        { "noscene", { {"hsModel",1} },                                      End::Time,  5,   0,  0,  kNeedNoScene, "No sex scene nearby. Good.", nullptr, nullptr },
        { "rise",    {  },                                                   End::Hard,  300, 0,  0,  kNeedNone, "Stroke yours until HARD shows.", nullptr, nullptr },
        { "lag0",    { {"hsGrab",3} },                                       End::Next,  300, 0,  0,  kNeedNone, "Old: grab yours, swing it fast. Lagging behind? pcwnext", nullptr, nullptr },
        { "lag1",    { {"hsGrabFeedVel",1} },                                End::Next,  300, 0,  0,  kNeedNone, "Fed: grab, swing it fast again. Still lagging? pcwnext", nullptr, nullptr },
        { "base0",   {  },                                                   End::Next,  300, 0,  0,  kNeedNone, "Old base: slide your hand down to the base. Wider? pcwnext", nullptr, nullptr },
        { "fit1",    { {"hsTipFitAlong",1} },                                End::Hard,  300, 0,  0,  kNeedNone, "New base capsule. Stroke yours until HARD shows.", nullptr, nullptr },
        { "base1",   {  },                                                   End::Next,  300, 0,  0,  kNeedNone, "New base: slide your hand down to the base. Wider? pcwnext", nullptr, nullptr },
        { "vulva",   { {"hsGrab",0} },                                       End::Next,  300, 0,  0,  kNeedNone, "Grab OFF here. Woman near: press yours at her vulva. pcwnext", nullptr, nullptr },
        { "npcrise", {  },                                                   End::Next,  300, 0,  0,  kNeedNone, "Strip a man fully, near you. Stroke him hard. pcwnext", nullptr, nullptr },
        { "npcstd",  { {"hsGrabNpc",2}, {"hsGrabFeedVel",2} },               End::Next,  300, 0,  0,  kNeedNone, "HIGGS-grab his shaft. As good as last time? pcwnext", nullptr, nullptr },
        { "off",     { {"hsGrab",0}, {"hsGrabNpc",0} },                      End::Time,  10,  0,  0,  kNeedNone, "Done. Tell me how each part felt.", nullptr, nullptr },
    };

    constexpr Step kShl10[] = {

        { "ready",   { {"hsModel",0}, {"hsLog",2}, {"hsStateHud",1}, {"genBendPlayerFrame",1}, {"genBendPlayerLiveLvl",1}, {"hsGrab",0}, {"hsGrabNpc",0}, {"hsGrabWrist",1}, {"hsGrabFingers",1}, {"hsGrabNode",1}, {"hsGrabWristLine",0}, {"hsGrabPassEarlyOwn",0}, {"hsGrabPassEarly",1}, {"hsGrabNpcPull",1}, {"hsGrabPullRamp",0}, {"hsHiggsHeldIgnore",1}, {"hsFsmpBlind",1}, {"hsFsmpReswap",1}, {"tuneFramePoll",1} }, End::Time,  10,  0,  0,  kNeedNone, "No NPC near you.", nullptr, nullptr },
        { "noscene", { {"hsModel",1} },                                      End::Time,  5,   0,  0,  kNeedNoScene, "No sex scene nearby. Good.", nullptr, nullptr },
        { "rise",    {  },                                                   End::Hard,  300, 0,  0,  kNeedNone, "Stroke yours until HARD shows.", nullptr, nullptr },
        { "demo",    {  },                                                   End::Next,  300, 0,  0,  kNeedNone, "No grab: rest your hand along it, the right pose. pcwnext", nullptr, nullptr },
        { "line0",   { {"hsGrab",3} },                                       End::Next,  300, 0,  0,  kNeedNone, "Old line: grab it in that pose. Hand turns? pcwnext", nullptr, nullptr },
        { "line1",   { {"hsGrabWristLine",1} },                              End::Next,  300, 0,  0,  kNeedNone, "Your own line: grab it the same way. No turn now? pcwnext", nullptr, nullptr },
        { "swing",   {  },                                                   End::Next,  300, 0,  0,  kNeedNone, "Hold it, swing it left, then right. Hand follows? pcwnext", nullptr, nullptr },
        { "npcrise", { {"hsGrab",0} },                                       End::Next,  300, 0,  0,  kNeedNone, "Your grab OFF. Strip a man fully, stroke him hard. pcwnext", nullptr, nullptr },
        { "rampoff", { {"hsGrabNpc",2} },                                    End::Next,  300, 0,  0,  kNeedNone, "Old pull: HIGGS-grab his shaft. Does it bounce? pcwnext", nullptr, nullptr },
        { "rampon",  { {"hsGrabPullRamp",1} },                               End::Next,  300, 0,  0,  kNeedNone, "Ramp on: HIGGS-grab him again. Still bounces? pcwnext", nullptr, nullptr },
        { "push",    { {"hsGrabNpc",0}, {"hsGrab",3} },                      End::Next,  300, 0,  0,  kNeedNone, "His grab OFF. Yours hard: palm near, push. Moves? pcwnext", nullptr, nullptr },
        { "off",     { {"hsGrab",0}, {"hsGrabNpc",0} },                      End::Time,  10,  0,  0,  kNeedNone, "Done. Tell me how each part felt.", nullptr, nullptr },
    };

    constexpr Step kPlk1[] = {

        { "ready",   { {"planckPassengerLog",1}, {"heelNodeLog",1}, {"poseSpikeLog",1}, {"planckPickup",0}, {"floorDrivenOnly",0}, {"passengerHandsOff",2} }, End::Time,  10,  0,  0,  kNeedNone, "Stand by a sitter.", nullptr, nullptr },
        { "load",    {  },                                                   End::Load,  600, 0,  0,  kNeedNone, "Save here, then load that save.", nullptr, nullptr },
        { "watch",   {  },                                                   End::Time,  20,  0,  0,  kNeedNone, "Loaded. Stand still near her.", nullptr, nullptr },
        { "stand",   {  },                                                   End::Next,  300, 0,  0,  kNeedNone, "Wait: she stands, walks off. Floating or kicking? pcwnext", nullptr, nullptr },
        { "pickup",  { {"planckPickup",1} },                                 End::Next,  300, 0,  0,  kNeedNone, "Pickup ON. Does her body calm down? pcwnext", nullptr, nullptr },
        { "reload",  { {"planckPickup",0} },                                 End::Load,  600, 0,  0,  kNeedNone, "Pickup OFF. By a sitter: save, load it again.", nullptr, nullptr },
        { "watch2",  {  },                                                   End::Time,  20,  0,  0,  kNeedNone, "Loaded. Stand still near her.", nullptr, nullptr },
        { "floor",   { {"floorDrivenOnly",1} },                              End::Next,  300, 0,  0,  kNeedNone, "Floor rule ON. Once she walks: robe, feet calmer? pcwnext", nullptr, nullptr },
        { "hands1",  { {"floorDrivenOnly",0}, {"passengerHandsOff",1} },     End::Next,  300, 0,  0,  kNeedNone, "Hands off 1: PPB weights back. Floating or kicking? pcwnext", nullptr, nullptr },
        { "hands0",  { {"passengerHandsOff",0} },                            End::Next,  300, 0,  0,  kNeedNone, "Hands off 0: every PPB write back. Worse? pcwnext", nullptr, nullptr },
        { "hands2",  { {"passengerHandsOff",2} },                            End::Next,  300, 0,  0,  kNeedNone, "Hands off 2 again: PPB writes nothing. Better? pcwnext", nullptr, nullptr },
        { "off",     { {"passengerHandsOff",2}, {"planckPickup",0}, {"floorDrivenOnly",0} }, End::Time,  10,  0,  0,  kNeedNone, "Done. Tell me what she did each time.", nullptr, nullptr },
    };

    constexpr Step kLip6[] = {

        { "ready",   { {"lipPushV3",1}, {"lipCapsFollowMorph",1}, {"lipTalkYield",1}, {"lipUpShare",0.3f}, {"lipDownShare",1}, {"lipMorphHold",0}, {"lipDirV4",1}, {"lipShareV4",1}, {"lipShareK",0.5f}, {"lipMouthSensor",1}, {"lipPartFullU",0.6f}, {"mouthTeethAah",1}, {"lipTouchFollow",1}, {"lipTeethFirst",1}, {"lipSlideDir",1}, {"lipCornerRide",0}, {"lipCornerDirDeg",0}, {"lipCornerShare",0}, {"lipCornerPair",0}, {"lipCornerLog",1} },  End::Time,  10,  0,  0,  kNeedNone, "Lip corners: by Sofia.", nullptr, nullptr },
        { "open",    { {"lipMorphHold",1} },                                    End::Next,  300, 0,  0,  kNeedNone, "Mouth held open. Push a corner outward, slide. pcwnext", nullptr, nullptr },
        { "ride",    { {"lipCornerRide",1} },                                   End::Next,  300, 0,  0,  kNeedNone, "Corners ride the open corner. Same push. pcwnext", nullptr, nullptr },
        { "dir60",   { {"lipCornerDirDeg",60} },                                End::Next,  300, 0,  0,  kNeedNone, "Corners sideways, 30 degrees up. Opens wider? pcwnext", nullptr, nullptr },
        { "dir75",   { {"lipCornerDirDeg",75} },                                End::Next,  300, 0,  0,  kNeedNone, "Corners flatter, 15 degrees up. Better or worse? pcwnext", nullptr, nullptr },
        { "share",   { {"lipCornerDirDeg",60}, {"lipCornerShare",1} },        End::Next,  300, 0,  0,  kNeedNone, "Upper corners full strength too. Opens wider? pcwnext", nullptr, nullptr },
        { "pair",    { {"lipCornerPair",1} },                                   End::Next,  300, 0,  0,  kNeedNone, "Corners move as a pair. Push, slide left, right. pcwnext", nullptr, nullptr },
        { "closed",  { {"lipMorphHold",0} },                                    End::Next,  300, 0,  0,  kNeedNone, "Mouth free. Part her lips, push a corner. Right? pcwnext", nullptr, nullptr },
        { "speak",   {},                                                         End::Next,  300, 0,  0,  kNeedNone, "Push a corner while she talks. Still fine? pcwnext", nullptr, nullptr },
        { "off",     { {"lipPushV3",1}, {"lipCapsFollowMorph",1}, {"lipTalkYield",1}, {"lipUpShare",0.3f}, {"lipDownShare",1}, {"lipMorphHold",0}, {"lipDirV4",1}, {"lipShareV4",1}, {"lipShareK",0.5f}, {"lipMouthSensor",1}, {"lipPartFullU",0.6f}, {"mouthTeethAah",1}, {"lipTouchFollow",1}, {"lipTeethFirst",1}, {"lipSlideDir",1}, {"lipCornerRide",0}, {"lipCornerDirDeg",0}, {"lipCornerShare",0}, {"lipCornerPair",0}, {"lipCornerLog",1} },  End::Time,  10,  0,  0,  kNeedNone, "Done. Which step looked best?", nullptr, nullptr },
    };

    constexpr Step kLip7[] = {

        { "ready",   { {"lipPushV3",1}, {"lipCapsFollowMorph",1}, {"lipTalkYield",1}, {"lipUpShare",0.3f}, {"lipDownShare",1}, {"lipMorphHold",0}, {"lipDirV4",1}, {"lipShareV4",1}, {"lipShareK",0.5f}, {"lipMouthSensor",1}, {"mouthTeethAah",1}, {"lipTouchFollow",1}, {"lipTeethFirst",1}, {"lipSlideDir",1}, {"lipCornerRide",0}, {"lipCornerDirDeg",0}, {"lipCornerShare",0}, {"lipCornerPair",0}, {"lipCornerLog",1}, {"lipCornerAlongSkin",0} },  End::Time,  10,  0,  0,  kNeedNone, "Skin corners: by Sofia.", nullptr, nullptr },
        { "open",    { {"lipMorphHold",1} },                                    End::Next,  300, 0,  0,  kNeedNone, "B87 corners, mouth held open. Push a corner out, slide. pcwnext", nullptr, nullptr },
        { "skin",    { {"lipCornerAlongSkin",1} },                              End::Next,  300, 0,  0,  kNeedNone, "Corners move along her skin. Opening moves, no fin? pcwnext", nullptr, nullptr },
        { "fade",    {},                                                         End::Next,  300, 0,  0,  kNeedNone, "Started with lipCornerFadePast 1? Skin past corner still? pcwnext", nullptr, nullptr },
        { "free",    { {"lipMorphHold",0} },                                    End::Next,  300, 0,  0,  kNeedNone, "Mouth free. Part her lips, push a corner. Right? pcwnext", nullptr, nullptr },
        { "speak",   {},                                                         End::Next,  300, 0,  0,  kNeedNone, "Push a corner while she talks. Still fine? pcwnext", nullptr, nullptr },
        { "off",     { {"lipPushV3",1}, {"lipCapsFollowMorph",1}, {"lipTalkYield",1}, {"lipUpShare",0.3f}, {"lipDownShare",1}, {"lipMorphHold",0}, {"lipDirV4",1}, {"lipShareV4",1}, {"lipShareK",0.5f}, {"lipMouthSensor",1}, {"mouthTeethAah",1}, {"lipTouchFollow",1}, {"lipTeethFirst",1}, {"lipSlideDir",1}, {"lipCornerRide",0}, {"lipCornerDirDeg",0}, {"lipCornerShare",0}, {"lipCornerPair",0}, {"lipCornerLog",1}, {"lipCornerAlongSkin",0} },  End::Time,  10,  0,  0,  kNeedNone, "Done. Which step looked best?", nullptr, nullptr },
    };

    constexpr Step kLip8[] = {

        { "ready",   { {"lipPushV3",1}, {"lipCapsFollowMorph",1}, {"lipTalkYield",1}, {"lipUpShare",0.3f}, {"lipDownShare",1}, {"lipMorphHold",0}, {"lipDirV4",1}, {"lipShareV4",1}, {"lipShareK",0.5f}, {"lipMouthSensor",1}, {"mouthTeethAah",1}, {"lipTouchFollow",1}, {"lipTeethFirst",1}, {"lipSlideDir",1}, {"lipCornerPair",0}, {"lipCornerShare",0}, {"lipCornerLog",1}, {"lipCornerAlongSkin",1}, {"lipOpenGraded",0}, {"lipCornerOShape",0} },  End::Time,  10,  0,  0,  kNeedNone, "Graded lips: by Sofia.", nullptr, nullptr },
        { "b90",     {},                                                         End::Next,  300, 0,  0,  kNeedNone, "B90 lips. Touch her lower lip. Opens at once? pcwnext", nullptr, nullptr },
        { "graded",  { {"lipOpenGraded",1} },                                   End::Next,  300, 0,  0,  kNeedNone, "Push her lower lip down slowly. Half, then full? pcwnext", nullptr, nullptr },
        { "halfside", { {"lipMorphHold",0.5f} },                                End::Next,  300, 0,  0,  kNeedNone, "Half open: push the sides left and right. pcwnext", nullptr, nullptr },
        { "oshape",  { {"lipMorphHold",0}, {"lipCornerOShape",1} },           End::Next,  300, 0,  0,  kNeedNone, "Open her fully. Side capsules at the sides? Push one out. pcwnext", nullptr, nullptr },
        { "share",   { {"lipCornerShare",1} },                                  End::Next,  300, 0,  0,  kNeedNone, "Corners full strength. Side of mouth moves with them? pcwnext", nullptr, nullptr },
        { "fade1",   {},                                                         End::Next,  300, 0,  0,  kNeedNone, "Fade 1.0: cheek past the corner follows, softer? pcwnext", nullptr, nullptr },
        { "free",    {},                                                         End::Next,  300, 0,  0,  kNeedNone, "Mouth free. Part, open, push the sides. Natural? pcwnext", nullptr, nullptr },
        { "speak",   {},                                                         End::Next,  300, 0,  0,  kNeedNone, "Push while she talks. Still fine? pcwnext", nullptr, nullptr },
        { "off",     { {"lipPushV3",1}, {"lipCapsFollowMorph",1}, {"lipTalkYield",1}, {"lipUpShare",0.3f}, {"lipDownShare",1}, {"lipMorphHold",0}, {"lipDirV4",1}, {"lipShareV4",1}, {"lipShareK",0.5f}, {"lipMouthSensor",1}, {"mouthTeethAah",1}, {"lipTouchFollow",1}, {"lipTeethFirst",1}, {"lipSlideDir",1}, {"lipCornerPair",0}, {"lipCornerShare",0}, {"lipCornerLog",1}, {"lipCornerAlongSkin",1}, {"lipOpenGraded",0}, {"lipCornerOShape",0} },  End::Time,  10,  0,  0,  kNeedNone, "Done. Which step looked best?", nullptr, nullptr },
    };

    constexpr Step kLip8b[] = {

        { "ready",   { {"lipPushV3",1}, {"lipCapsFollowMorph",1}, {"lipTalkYield",1}, {"lipUpShare",0.3f}, {"lipDownShare",1}, {"lipMorphHold",0}, {"lipDirV4",1}, {"lipShareV4",1}, {"lipShareK",0.5f}, {"lipMouthSensor",1}, {"mouthTeethAah",1}, {"lipTouchFollow",1}, {"lipTeethFirst",1}, {"lipSlideDir",1}, {"lipCornerPair",0}, {"lipCornerShare",1}, {"lipCornerLog",1}, {"lipCornerAlongSkin",1}, {"lipOpenGraded",1}, {"lipCornerOShape",1} },  End::Time,  10,  0,  0,  kNeedNone, "Wide fade 2.0: by Sofia.", nullptr, nullptr },
        { "fade2",   {},                                                         End::Next,  300, 0,  0,  kNeedNone, "Fade 2.0: cheek follows wider. Better than 1.0? pcwnext", nullptr, nullptr },
        { "free",    {},                                                         End::Next,  300, 0,  0,  kNeedNone, "Mouth free. Part, open, push the sides. Natural? pcwnext", nullptr, nullptr },
        { "speak",   {},                                                         End::Next,  300, 0,  0,  kNeedNone, "Push while she talks. Still fine? pcwnext", nullptr, nullptr },
        { "off",     { {"lipPushV3",1}, {"lipCapsFollowMorph",1}, {"lipTalkYield",1}, {"lipUpShare",0.3f}, {"lipDownShare",1}, {"lipMorphHold",0}, {"lipDirV4",1}, {"lipShareV4",1}, {"lipShareK",0.5f}, {"lipMouthSensor",1}, {"mouthTeethAah",1}, {"lipTouchFollow",1}, {"lipTeethFirst",1}, {"lipSlideDir",1}, {"lipCornerPair",0}, {"lipCornerShare",0}, {"lipCornerLog",1}, {"lipCornerAlongSkin",1}, {"lipOpenGraded",0}, {"lipCornerOShape",0} },  End::Time,  10,  0,  0,  kNeedNone, "Done. Fade 1.0 or 2.0?", nullptr, nullptr },
    };

    constexpr Step kLip9[] = {

        { "ready",   { {"lipPushV3",1}, {"lipCapsFollowMorph",1}, {"lipTalkYield",1}, {"lipMorphHold",0}, {"lipDirV4",1}, {"lipShareV4",1}, {"lipMouthSensor",1}, {"mouthTeethAah",1}, {"lipTouchFollow",1}, {"lipSlideDir",1}, {"lipCornerShare",1}, {"lipCornerLog",1}, {"lipCornerAlongSkin",1}, {"lipOpenGraded",1}, {"lipCornerOShape",1}, {"lipOSideInU",0}, {"lipOUpEdgeU",0.67f}, {"lipODnEdgeU",0.92f}, {"lipTalkEngine",0}, {"mouthReassert",0} },  End::Time,  10,  0,  0,  kNeedNone, "Lips O ride: by Sofia.", nullptr, nullptr },
        { "o91",     {},                                                         End::Next,  300, 0,  0,  kNeedNone, "Today's O. Open her, touch the sides. Too far out? pcwnext", nullptr, nullptr },
        { "oin",     { {"lipOSideInU",0.6f}, {"lipOUpEdgeU",1.1f}, {"lipODnEdgeU",0.6f} },  End::Next,  300, 0,  0,  kNeedNone, "Open her to an O. Touch the sides. Move at once? pcwnext", nullptr, nullptr },
        { "half",    { {"lipMorphHold",0.5f} },                                 End::Next,  300, 0,  0,  kNeedNone, "Held half open. Push each side sideways. Both lips move? pcwnext", nullptr, nullptr },
        { "full",    { {"lipMorphHold",1} },                                    End::Next,  300, 0,  0,  kNeedNone, "Held fully open. Push each side sideways. Both lips move? pcwnext", nullptr, nullptr },
        { "talk",    { {"lipMorphHold",0}, {"lipTalkEngine",1} },              End::Next,  300, 0,  0,  kNeedNone, "Make her talk, push her lips. Her talk wins, no fight? pcwnext", nullptr, nullptr },
        { "follow0", { {"lipMorphHold",0.5f}, {"mouthReassert",2} },          End::Next,  300, 0,  0,  kNeedNone, "Hands away, held half open. Watch a while. Snaps shut? pcwnext", nullptr, nullptr },
        { "follow1", { {"mouthReassert",1} },                                   End::Next,  300, 0,  0,  kNeedNone, "Re-assert on, held half open. Watch a while. Stays open? pcwnext", nullptr, nullptr },
        { "off",     { {"lipPushV3",1}, {"lipCapsFollowMorph",1}, {"lipTalkYield",1}, {"lipMorphHold",0}, {"lipDirV4",1}, {"lipShareV4",1}, {"lipMouthSensor",1}, {"mouthTeethAah",1}, {"lipTouchFollow",1}, {"lipSlideDir",1}, {"lipCornerShare",1}, {"lipCornerLog",1}, {"lipCornerAlongSkin",1}, {"lipOpenGraded",1}, {"lipCornerOShape",1}, {"lipOSideInU",0}, {"lipOUpEdgeU",0.67f}, {"lipODnEdgeU",0.92f}, {"lipTalkEngine",0}, {"mouthReassert",0} },  End::Time,  10,  0,  0,  kNeedNone, "Done. Inward ride, talk, follower: better?", nullptr, nullptr },
    };

    constexpr Step kLip9b[] = {

        { "ready",   { {"lipPushV3",1}, {"lipCapsFollowMorph",1}, {"lipTalkYield",1}, {"lipMorphHold",0}, {"lipDirV4",1}, {"lipShareV4",1}, {"lipMouthSensor",1}, {"mouthTeethAah",1}, {"lipTouchFollow",1}, {"lipSlideDir",1}, {"lipCornerShare",1}, {"lipCornerLog",1}, {"lipCornerAlongSkin",1}, {"lipOpenGraded",1}, {"lipCornerOShape",1}, {"lipOSideInU",0}, {"lipOUpEdgeU",0.67f}, {"lipODnEdgeU",0.92f}, {"lipTalkEngine",0}, {"mouthReassert",0} },  End::Time,  10,  0,  0,  kNeedNone, "Fade 2.0 O ride: Sofia.", nullptr, nullptr },
        { "o91",     {},                                                         End::Next,  300, 0,  0,  kNeedNone, "Today's O. Open her, touch the sides. Too far out? pcwnext", nullptr, nullptr },
        { "oin",     { {"lipOSideInU",0.6f}, {"lipOUpEdgeU",1.1f}, {"lipODnEdgeU",0.6f} },  End::Next,  300, 0,  0,  kNeedNone, "Open her to an O. Touch the sides. Move at once? pcwnext", nullptr, nullptr },
        { "half",    { {"lipMorphHold",0.5f} },                                 End::Next,  300, 0,  0,  kNeedNone, "Held half open. Push each side sideways. Both lips move? pcwnext", nullptr, nullptr },
        { "full",    { {"lipMorphHold",1} },                                    End::Next,  300, 0,  0,  kNeedNone, "Held fully open. Push each side sideways. Both lips move? pcwnext", nullptr, nullptr },
        { "talk",    { {"lipMorphHold",0}, {"lipTalkEngine",1} },              End::Next,  300, 0,  0,  kNeedNone, "Make her talk, push her lips. Her talk wins, no fight? pcwnext", nullptr, nullptr },
        { "follow0", { {"lipMorphHold",0.5f}, {"mouthReassert",2} },          End::Next,  300, 0,  0,  kNeedNone, "Hands away, held half open. Watch a while. Snaps shut? pcwnext", nullptr, nullptr },
        { "follow1", { {"mouthReassert",1} },                                   End::Next,  300, 0,  0,  kNeedNone, "Re-assert on, held half open. Watch a while. Stays open? pcwnext", nullptr, nullptr },
        { "off",     { {"lipPushV3",1}, {"lipCapsFollowMorph",1}, {"lipTalkYield",1}, {"lipMorphHold",0}, {"lipDirV4",1}, {"lipShareV4",1}, {"lipMouthSensor",1}, {"mouthTeethAah",1}, {"lipTouchFollow",1}, {"lipSlideDir",1}, {"lipCornerShare",1}, {"lipCornerLog",1}, {"lipCornerAlongSkin",1}, {"lipOpenGraded",1}, {"lipCornerOShape",1}, {"lipOSideInU",0}, {"lipOUpEdgeU",0.67f}, {"lipODnEdgeU",0.92f}, {"lipTalkEngine",0}, {"mouthReassert",0} },  End::Time,  10,  0,  0,  kNeedNone, "Done. Fade 2.0: inward ride, talk, follower?", nullptr, nullptr },
    };

    constexpr Step kEye1[] = {

        { "ready",    { {"ghostZones",1}, {"eyeTouch",1}, {"eyeProbe",1}, {"eyeTouchU",0}, {"eyeExitU",0.5f}, {"eyeCloseRate",25}, {"eyeOpenRate",3}, {"eyeOutU",0.3f}, {"eyeSensorR",0.8f}, {"eyeHalfW",0.7f}, {"eyeDx",0.3f}, {"eyeDy",0}, {"eyeDz",0}, {"eyeSwapLR",0}, {"eyeLog",1} },  End::Time,  10,  0,  0,  kNeedNone, "Eye touch: by Sofia.", nullptr, nullptr },
        { "right",    {},                                                         End::Next,  300, 0,  0,  kNeedNone, "Fingertip on her RIGHT eye. Which eye closed? pcwnext", nullptr, nullptr },
        { "left",     {},                                                         End::Next,  300, 0,  0,  kNeedNone, "Fingertip on her LEFT eye. Only that eye closes? pcwnext", nullptr, nullptr },
        { "both",     {},                                                         End::Next,  300, 0,  0,  kNeedNone, "Both index fingers, both eyes. Both close? pcwnext", nullptr, nullptr },
        { "leave",    {},                                                         End::Next,  300, 0,  0,  kNeedNone, "Pull both fingers away slowly. Eyes ease open? pcwnext", nullptr, nullptr },
        { "hold",     {},                                                         End::Next,  300, 0,  0,  kNeedNone, "Hold one eye shut twenty seconds. Stays shut? pcwnext", nullptr, nullptr },
        { "talk",     {},                                                         End::Next,  300, 0,  0,  kNeedNone, "Make her talk, then touch an eye. Closes while talking? pcwnext", nullptr, nullptr },
        { "kiss",     {},                                                         End::Next,  300, 0,  0,  kNeedNone, "No hands. Face close, kiss her. Eyes stay open? pcwnext", nullptr, nullptr },
        { "others",   {},                                                         End::Next,  300, 0,  0,  kNeedNone, "Other fingers on an eye, not the index. Stays open? pcwnext", nullptr, nullptr },
        { "follower", {},                                                         End::Next,  300, 0,  0,  kNeedNone, "Touch a follower's eye. Slower close, under a second? pcwnext", nullptr, nullptr },
        { "off",      { {"ghostZones",1}, {"eyeTouch",1}, {"eyeProbe",1}, {"eyeTouchU",0}, {"eyeExitU",0.5f}, {"eyeCloseRate",25}, {"eyeOpenRate",3}, {"eyeOutU",0.3f}, {"eyeSensorR",0.8f}, {"eyeHalfW",0.7f}, {"eyeDx",0.3f}, {"eyeDy",0}, {"eyeDz",0}, {"eyeSwapLR",0}, {"eyeLog",0} },  End::Time,  10,  0,  0,  kNeedNone, "Done. Closing speed and placement right?", nullptr, nullptr },
    };

    constexpr Step kEye2[] = {

        { "ready",    { {"ghostZones",1}, {"eyeTouch",1}, {"eyeCloseRate",8}, {"eyeMfgInstant",0}, {"eyeLog",1} },             End::Time,  10,  0,  0,  kNeedNone, "Zora and Sofia near you.", nullptr, nullptr },
        { "zoraold",  { {"eyeCloseRate",8}, {"eyeMfgInstant",0} },                                                               End::Next,  300, 0,  0,  kNeedNone, "Old speed. Touch Zora's eye three times. Slow? pcwnext", nullptr, nullptr },
        { "zoranew",  { {"eyeCloseRate",25}, {"eyeMfgInstant",1} },                                                              End::Next,  300, 0,  0,  kNeedNone, "New speed. Touch Zora's eye three times. Faster? pcwnext", nullptr, nullptr },
        { "sofiaold", { {"eyeCloseRate",8}, {"eyeMfgInstant",0} },                                                               End::Next,  300, 0,  0,  kNeedNone, "Old speed. Touch Sofia's eye three times. pcwnext", nullptr, nullptr },
        { "sofianew", { {"eyeCloseRate",25}, {"eyeMfgInstant",1} },                                                              End::Next,  300, 0,  0,  kNeedNone, "New speed. Touch Sofia's eye three times. Faster? pcwnext", nullptr, nullptr },
        { "off",      { {"ghostZones",1}, {"eyeTouch",1}, {"eyeCloseRate",25}, {"eyeMfgInstant",1}, {"eyeLog",0} },            End::Time,  10,  0,  0,  kNeedNone, "Done. New close fast enough?", nullptr, nullptr },
    };

    constexpr Step kLip10[] = {

        { "ready",   { {"ghostZones",1}, {"mouthEnterCornerU",0} },            End::Time,  10,  0,  0,  kNeedNone, "Mouth corners: by Sofia.", nullptr, nullptr },
        { "raw",     { {"mouthEnterCornerU",0} },                               End::Next,  300, 0,  0,  kNeedNone, "Raw corners. Finger into her mouth, middle, sides. Opens? pcwnext", nullptr, nullptr },
        { "slack",   { {"mouthEnterCornerU",0.47f} },                           End::Next,  300, 0,  0,  kNeedNone, "Corner slack 0.47. Same finger moves. Opens like before? pcwnext", nullptr, nullptr },
        { "off",     { {"ghostZones",1}, {"mouthEnterCornerU",0.47f} },        End::Time,  10,  0,  0,  kNeedNone, "Done. Raw or slack: which opens right?", nullptr, nullptr },
    };

    constexpr Step kLip11[] = {

        { "ready",   { {"ghostZones",1}, {"mouthEnterCornerU",0.47f}, {"lipCornerWall",0} },          End::Time,  10,  0,  0,  kNeedNone, "Corner wall: by Sofia.", nullptr, nullptr },
        { "today",   { {"lipCornerWall",0} },                                                          End::Next,  300, 0,  0,  kNeedNone, "No wall. Finger in her mouth, slide off the side. Halo? pcwnext", nullptr, nullptr },
        { "wall1",   { {"lipCornerWall",1} },                                                          End::Next,  300, 0,  0,  kNeedNone, "Wall at the corner's outside. Slide off again. Halo? pcwnext", nullptr, nullptr },
        { "wall2",   { {"lipCornerWall",2} },                                                          End::Next,  300, 0,  0,  kNeedNone, "Wall at the corner's middle. Same slide. Better? pcwnext", nullptr, nullptr },
        { "off",     { {"ghostZones",1}, {"mouthEnterCornerU",0.47f}, {"lipCornerWall",0} },          End::Time,  10,  0,  0,  kNeedNone, "Done. No wall, outside or middle: which?", nullptr, nullptr },
    };

    constexpr Step kLip12[] = {

        { "ready",   { {"ghostZones",1}, {"mouthEnterCornerU",0.47f}, {"lipCornerWall",3} },          End::Time,  10,  0,  0,  kNeedNone, "Cheek bone: by Sofia.", nullptr, nullptr },
        { "wall1",   { {"lipCornerWall",1} },                                                          End::Next,  300, 0,  0,  kNeedNone, "Wall 1, the halo one. Finger in her mouth, slide off. pcwnext", nullptr, nullptr },
        { "wall2",   { {"lipCornerWall",2} },                                                          End::Next,  300, 0,  0,  kNeedNone, "Wall 2, no halo but opens less. Same slide. pcwnext", nullptr, nullptr },
        { "wall3",   { {"lipCornerWall",3} },                                                          End::Next,  300, 0,  0,  kNeedNone, "Wall 3, the mix: opens like 1, cheek like 2? pcwnext", nullptr, nullptr },
        { "off",     { {"ghostZones",1}, {"mouthEnterCornerU",0.47f}, {"lipCornerWall",3} },          End::Time,  10,  0,  0,  kNeedNone, "Done. Wall 1, 2 or 3: which looked best?", nullptr, nullptr },
    };

    constexpr Step kLip13[] = {

        { "ready",   { {"ghostZones",1}, {"mouthEnterCornerU",0.47f}, {"lipCornerWall",3}, {"lipOwnTouch",1} },             End::Time,  10,  0,  0,  kNeedNone, "Two hands: by Sofia.", nullptr, nullptr },
        { "old",     { {"lipOwnTouch",0} },                                                                                   End::Next,  300, 0,  0,  kNeedNone, "Old rule: finger in her mouth, other hand on her jaw. pcwnext", nullptr, nullptr },
        { "new",     { {"lipOwnTouch",1} },                                                                                   End::Next,  300, 0,  0,  kNeedNone, "New rule, same two hands. Lower lip still overstretched? pcwnext", nullptr, nullptr },
        { "visit",   { {"lipOwnTouch",1} },                                                                                   End::Next,  900, 0,  0,  kNeedNone, "Visit another woman, not Sofia. Finger in her mouth. pcwnext", nullptr, nullptr },
        { "off",     { {"ghostZones",1}, {"mouthEnterCornerU",0.47f}, {"lipCornerWall",3}, {"lipOwnTouch",1} },             End::Time,  10,  0,  0,  kNeedNone, "Done. New rule fixed it? Did her lips move?", nullptr, nullptr },
    };

    constexpr Step kLip15[] = {

        { "ready",   { {"lipHavok",1}, {"lipHavokWinU",1.5f}, {"lipHavokUpS",0.5f}, {"lipHavokCap",0.5f}, {"lipHavokHz",2.3f}, {"mouthGate",1}, {"mouthGateSizeU",10}, {"ghostZones",1}, {"mouthEnterCornerU",0.47f}, {"lipCornerWall",3}, {"lipOwnTouch",1} }, End::Time,  15,  0,  0,  kNeedNone, "Stand face to face with Sofia.", nullptr, nullptr },
        { "gauge",   { {"lipHavok",0} },                                                                                                           End::Next,  300, 0,  0,  kNeedNone, "Havok lips OFF: press her lower lip from the front. pcwnext", nullptr, nullptr },
        { "havok",   { {"lipHavok",1} },                                                                                                           End::Next,  300, 0,  0,  kNeedNone, "HAVOK lips: same press. More natural? pcwnext", nullptr, nullptr },
        { "hook",    {  },                                                                                                                         End::Next,  300, 0,  0,  kNeedNone, "Finger in her mouth, pull out and down over the lip. pcwnext", nullptr, nullptr },
        { "spread",  {  },                                                                                                                         End::Next,  300, 0,  0,  kNeedNone, "Two fingers in her mouth, spread the corners. pcwnext", nullptr, nullptr },
        { "food",    {  },                                                                                                                         End::Next,  300, 0,  0,  kNeedNone, "An apple, then a potion at her lips. Lips part? pcwnext", nullptr, nullptr },
        { "dagger",  {  },                                                                                                                         End::Next,  300, 0,  0,  kNeedNone, "Draw a dagger, touch her lips with it. pcwnext", nullptr, nullptr },
        { "rapier",  {  },                                                                                                                         End::Next,  300, 0,  0,  kNeedNone, "Elven Rapier into her mouth. Lip stops, blade slips? pcwnext", nullptr, nullptr },
        { "rest",    {  },                                                                                                                         End::Next,  300, 0,  0,  kNeedNone, "Finger resting in her open mouth. Closes on it, holds? pcwnext", nullptr, nullptr },
        { "own",     {  },                                                                                                                         End::Next,  300, 0,  0,  kNeedNone, "Grab her hand, press it to her lips. Lips move? pcwnext", nullptr, nullptr },
        { "auri",    { {"lipHavok",0} },                                                                                                           End::Next,  300, 0,  0,  kNeedNone, "Now Auri, Havok lips OFF: press and hook. pcwnext", nullptr, nullptr },
        { "aurih",   { {"lipHavok",1} },                                                                                                           End::Next,  300, 0,  0,  kNeedNone, "Auri, HAVOK lips: press, hook, finger rest. pcwnext", nullptr, nullptr },
        { "off",     { {"lipHavok",1}, {"lipHavokWinU",1.5f}, {"lipHavokUpS",0.5f}, {"lipHavokCap",0.5f}, {"lipHavokHz",2.3f} },                  End::Time,  10,  0,  0,  kNeedNone, "Done. Havok lips better than the gauge?", nullptr, nullptr },
    };

    constexpr Step kLip16[] = {

        { "ready",    { {"lipHavok",1}, {"lipHavokUpU",0.5f}, {"lipHavokBackU",0.2f}, {"lipHavokBackSideU",0.4f}, {"lipHavokCornerInU",0.5f}, {"lipHavokCornerSkin",1}, {"lipHavokCheekAvg",0}, {"lipHavokRing",1}, {"lipHavokInnerOnly",1}, {"mouthGate",1}, {"mouthGateSizeU",10}, {"ghostZones",1}, {"mouthEnterCornerU",0.47f}, {"lipCornerWall",3}, {"lipOwnTouch",1} }, End::Time,  15,   0,  0,  kNeedNone, "Stand face to face with Sofia, finger ready.", nullptr, nullptr },
        { "top0",     { {"lipHavokUpU",0} }, End::Next,  300,  0,  0,  kNeedNone, "New top stop OFF (old): push her top lip up. pcwnext", nullptr, nullptr },
        { "top1",     { {"lipHavokUpU",0.5f} }, End::Next,  300,  0,  0,  kNeedNone, "New top stop ON: same push, half a unit max. Better? pcwnext", nullptr, nullptr },
        { "back0",    { {"lipHavokBackU",0} }, End::Next,  300,  0,  0,  kNeedNone, "New back stop OFF (old): press lips straight in. pcwnext", nullptr, nullptr },
        { "back1",    { {"lipHavokBackU",0.2f} }, End::Next,  300,  0,  0,  kNeedNone, "Back stop ON: middle in less, corners more once moved. pcwnext", nullptr, nullptr },
        { "side0",    { {"lipHavokCornerInU",0}, {"lipHavokCornerSkin",0} }, End::Next,  300,  0,  0,  kNeedNone, "New corners OFF (old): push one in from her cheek. pcwnext", nullptr, nullptr },
        { "side1",    { {"lipHavokCornerInU",0.5f}, {"lipHavokCornerSkin",1} }, End::Next,  300,  0,  0,  kNeedNone, "New corners ON: same push. Less in, no teeth? pcwnext", nullptr, nullptr },
        { "sidein",   {  }, End::Next,  300,  0,  0,  kNeedNone, "Finger in her mouth: pull a corner out along her cheek. pcwnext", nullptr, nullptr },
        { "ring0",    { {"lipHavokRing",0} }, End::Next,  300,  0,  0,  kNeedNone, "Ring OFF (old rods): push her lower lip down. pcwnext", nullptr, nullptr },
        { "ring1",    { {"lipHavokRing",1} }, End::Next,  300,  0,  0,  kNeedNone, "Ring ON: same push. Corners follow in an O? pcwnext", nullptr, nullptr },
        { "inner0",   { {"lipHavokInnerOnly",0} }, End::Next,  300,  0,  0,  kNeedNone, "Next phase OFF (old opening): push lower lip slowly. pcwnext", nullptr, nullptr },
        { "inner1",   { {"lipHavokInnerOnly",1} }, End::Next,  300,  0,  0,  kNeedNone, "Next phase ON: lips follow your finger, opens later. pcwnext", nullptr, nullptr },
        { "halo0",    { {"lipHavokCheekAvg",0} }, End::Next,  300,  0,  0,  kNeedNone, "Open her mouth, push a corner sideways. Watch her cheek. pcwnext", nullptr, nullptr },
        { "halo1",    { {"lipHavokCheekAvg",1} }, End::Next,  300,  0,  0,  kNeedNone, "Cheek average ON: same push. Smoother cheek? pcwnext", nullptr, nullptr },
        { "kiss",     { {"lipHavokCheekAvg",0} }, End::Next,  300,  0,  0,  kNeedNone, "Cheek average OFF again. Kiss her: mouth still opens? pcwnext", nullptr, nullptr },
        { "talk",     {  }, End::Next,  300,  0,  0,  kNeedNone, "Hands away. Talk to her: lips move as before? pcwnext", nullptr, nullptr },
        { "auri",     {  }, End::Next,  300,  0,  0,  kNeedNone, "Now Auri: press, hook, push down, rest a finger. pcwnext", nullptr, nullptr },
        { "off",      { {"lipHavok",1}, {"lipHavokUpU",0.25f}, {"lipHavokBackU",0.2f}, {"lipHavokBackSideU",0.4f}, {"lipHavokCornerInU",0.5f}, {"lipHavokCornerSkin",1}, {"lipHavokCheekAvg",1}, {"lipHavokRing",1}, {"lipHavokInnerOnly",1} }, End::Time,  10,   0,  0,  kNeedNone, "Done. Tell me each step's verdict.", nullptr, nullptr },
    };

    constexpr Step kLip17[] = {

        { "ready",    { {"lipHavok",1}, {"lipHavokUpU",0.25f}, {"lipHavokHeldShare",0.5f}, {"lipHavokBackU",0.2f}, {"lipHavokBackSideU",0.4f}, {"lipHavokCornerInU",0.5f}, {"lipHavokCornerSkin",1}, {"lipHavokCheekAvg",1}, {"lipHavokRing",1}, {"lipHavokInnerOnly",1}, {"lipHavokShaft",1}, {"mouthGate",1}, {"mouthGateSizeU",10}, {"ghostZones",1}, {"mouthEnterCornerU",0.47f}, {"lipCornerWall",3}, {"lipOwnTouch",1} }, End::Time,  15,   0,  0,  kNeedNone, "Stand face to face with Sofia, finger ready.", nullptr, nullptr },
        { "top0",     { {"lipHavokUpU",0.5f} }, End::Next,  300,  0,  0,  kNeedNone, "OLD top stop (B99): push her top lip up. pcwnext", nullptr, nullptr },
        { "top1",     { {"lipHavokUpU",0.25f} }, End::Next,  300,  0,  0,  kNeedNone, "NEW top stop, half: same push. Out of her nose? pcwnext", nullptr, nullptr },
        { "pot0",     { {"lipHavokHeldShare",1} }, End::Next,  300,  0,  0,  kNeedNone, "Hold a potion. Object half OFF (old): press to her lips. pcwnext", nullptr, nullptr },
        { "pot1",     { {"lipHavokHeldShare",0.5f} }, End::Next,  300,  0,  0,  kNeedNone, "Object half ON: same potion press. Less crushed? pcwnext", nullptr, nullptr },
        { "food0",    { {"lipHavokHeldShare",1} }, End::Next,  300,  0,  0,  kNeedNone, "Hold food (meat pie). Object half OFF (old): press it. pcwnext", nullptr, nullptr },
        { "food1",    { {"lipHavokHeldShare",0.5f} }, End::Next,  300,  0,  0,  kNeedNone, "Object half ON: same food press. Better? pcwnext", nullptr, nullptr },
        { "finger",   {  }, End::Next,  300,  0,  0,  kNeedNone, "Drop it. Bare finger pushes down: still full range? pcwnext", nullptr, nullptr },
        { "corner0",  { {"lipHavokCheekAvg",0} }, End::Next,  300,  0,  0,  kNeedNone, "Cheek average OFF (old): open mouth, push a corner. pcwnext", nullptr, nullptr },
        { "corner1",  { {"lipHavokCheekAvg",1} }, End::Next,  300,  0,  0,  kNeedNone, "Cheek average ON (new standard): same push. pcwnext", nullptr, nullptr },
        { "auri",     {  }, End::Next,  300,  0,  0,  kNeedNone, "Now Auri: top lip up, potion, food, a corner. pcwnext", nullptr, nullptr },
        { "shaft",    { {"lipHavokShaft",1} }, End::Next,  300,  0,  0,  kNeedNone, "NEW: your shaft at Auri's lips. Lips spread on it? pcwnext", nullptr, nullptr },
        { "off",      { {"lipHavok",1}, {"lipHavokUpU",0.25f}, {"lipHavokHeldShare",0.5f}, {"lipHavokBackU",0.2f}, {"lipHavokBackSideU",0.4f}, {"lipHavokCornerInU",0.5f}, {"lipHavokCornerSkin",1}, {"lipHavokCheekAvg",1}, {"lipHavokRing",1}, {"lipHavokInnerOnly",1}, {"lipHavokShaft",1} }, End::Time,  10,   0,  0,  kNeedNone, "Done. Tell me each step's verdict.", nullptr, nullptr },
    };

    constexpr Step kLip18[] = {

        { "ready",    { {"lipHavok",1}, {"lipFitHer",1}, {"lipHavokInnerOnly",1}, {"lipFingerRound",0}, {"lipHavokRideAll",2}, {"lipNoKick",0}, {"lipRealPartner",0}, {"mouthFitHer",0} }, End::Time,  15,   0,  0,  kNeedNone, "Stand close to Carmella, one finger ready.", nullptr, nullptr },
        { "old",      {  }, End::Next,  300,  0,  0,  kNeedNone, "OLD lips: slide, push down, hold, pull out. pcwnext", nullptr, nullptr },
        { "round",    { {"lipFingerRound",1} }, End::Next,  300,  0,  0,  kNeedNone, "Hand off, then the same: ROUND finger. Calmer? pcwnext", nullptr, nullptr },
        { "ride",     { {"lipHavokRideAll",1} }, End::Next,  300,  0,  0,  kNeedNone, "Same. Pull out: her lip goes home once? pcwnext", nullptr, nullptr },
        { "calm",     { {"lipNoKick",1}, {"lipRealPartner",1}, {"mouthFitHer",1} }, End::Next,  300,  0,  0,  kNeedNone, "Same, all NEW. Calmer still, or too stiff? pcwnext", nullptr, nullptr },
        { "old2",     { {"lipFingerRound",0}, {"lipHavokRideAll",2}, {"lipNoKick",0}, {"lipRealPartner",0}, {"mouthFitHer",0} }, End::Next,  300,  0,  0,  kNeedNone, "Hand off, then OLD again, all new OFF. Bounces? pcwnext", nullptr, nullptr },
        { "off",      { {"lipHavok",1}, {"lipFitHer",1}, {"lipHavokInnerOnly",1}, {"lipFingerRound",1}, {"lipHavokRideAll",1}, {"lipNoKick",1}, {"lipRealPartner",1}, {"mouthFitHer",1} }, End::Time,  10,   0,  0,  kNeedNone, "Done, NEW lips are on. How was each step?", nullptr, nullptr },
    };

    constexpr Step kLip14[] = {

        { "ready",   { {"mouthGate",1}, {"mouthGateSizeU",10}, {"lipRec",1}, {"ghostZones",1}, {"mouthEnterCornerU",0.47f}, {"lipCornerWall",3}, {"lipOwnTouch",1} }, End::Time,  10,  0,  0,  kNeedNone, "Stand by Sofia.", nullptr, nullptr },
        { "armour",  {  },                                                                                                                            End::Next,  300, 0,  0,  kNeedNone, "Hold an armour piece at her lips. Mouth stays shut? pcwnext", nullptr, nullptr },
        { "bigmisc", {  },                                                                                                                            End::Next,  300, 0,  0,  kNeedNone, "Now a big misc item, a bucket. Stays shut? pcwnext", nullptr, nullptr },
        { "apple",   {  },                                                                                                                            End::Next,  300, 0,  0,  kNeedNone, "An apple at her lips. Does her mouth open? pcwnext", nullptr, nullptr },
        { "potion",  {  },                                                                                                                            End::Next,  300, 0,  0,  kNeedNone, "A potion at her lips. Opens? pcwnext", nullptr, nullptr },
        { "ingred",  {  },                                                                                                                            End::Next,  300, 0,  0,  kNeedNone, "A raw ingredient at her lips. Opens? pcwnext", nullptr, nullptr },
        { "long",    {  },                                                                                                                            End::Next,  300, 0,  0,  kNeedNone, "A long narrow item, a plug or candle. Opens? pcwnext", nullptr, nullptr },
        { "dagger",  {  },                                                                                                                            End::Next,  300, 0,  0,  kNeedNone, "Draw a dagger, touch her lips with it. Opens? pcwnext", nullptr, nullptr },
        { "gateoff", { {"mouthGate",0} },                                                                                                             End::Next,  300, 0,  0,  kNeedNone, "Gate OFF: the armour piece again. Opens now? pcwnext", nullptr, nullptr },
        { "off",     { {"mouthGate",1}, {"lipRec",0} },                                                                                               End::Time,  10,  0,  0,  kNeedNone, "Done. Only the right things opened her mouth?", nullptr, nullptr },
    };

    constexpr Step kHip9[] = {

        { "ready",  { {"wcHipRide",0}, {"wcHipRideTopW",-1}, {"wcHipRideLowW",-1}, {"wcHipTopByName",0} },                                       End::Time,  20,  0,  0,  kNeedNone, "Strip Zora fully, near you.", nullptr, nullptr },
        { "today",  {},                                                                                            End::Next,  300, 0,  0,  kNeedNone, "Today, rigid. Watch her modesty idle: hip side out? pcwnext", nullptr, nullptr },
        { "pure",   { {"wcHipRide",1}, {"wcHipRideTopW",0}, {"wcHipRideLowW",1} },                                 End::Next,  300, 0,  0,  kNeedNone, "Two-bone ride. Watch her modesty idle: hip side at skin? pcwnext", nullptr, nullptr },
        { "skin",   { {"wcHipRideTopW",-1}, {"wcHipRideLowW",-1} },                                                End::Next,  300, 0,  0,  kNeedNone, "Her skin weights per end. Hip side and groin crease? pcwnext", nullptr, nullptr },
        { "top3",   { {"wcHipRideTopW",0.3f} },                                                                    End::Next,  300, 0,  0,  kNeedNone, "Top share 0.3, same idle: hip side or groin better? pcwnext", nullptr, nullptr },
        { "top5",   { {"wcHipRideTopW",0.5f} },                                                                    End::Next,  300, 0,  0,  kNeedNone, "Top share 0.5, same idle: hip side or groin better? pcwnext", nullptr, nullptr },
        { "skirt",  { {"wcHipRideTopW",-1} },                                                                      End::Next,  300, 0,  0,  kNeedNone, "Put Ahlanna's skirt on her. Big top capsule rides her hip? pcwnext", nullptr, nullptr },
        { "gate",   { {"wcHipTopByName",1} },                                                                      End::Next,  300, 0,  0,  kNeedNone, "Gate on, same skirt: big top capsule off the skirt now? pcwnext", nullptr, nullptr },
        { "move",   {},                                                                                            End::Next,  300, 0,  0,  kNeedNone, "Make her walk, sit and stand. Capsules follow her hips? pcwnext", nullptr, nullptr },
        { "back",   { {"wcHipRide",0}, {"wcHipRideTopW",-1}, {"wcHipRideLowW",-1}, {"wcHipTopByName",0} },                                       End::Time,  15,  0,  0,  kNeedNone, "Done. Best: today, two-bone, skin, 0.3 or 0.5?", nullptr, nullptr },
    };

    constexpr Step kHip10[] = {

        { "ready",  { {"wcHipRide",1}, {"wcHipRideTopW",0}, {"wcHipRideLowW",1}, {"wcFitKeepLast",0}, {"rwHugRows",1}, {"rwHugRowsFit",2}, {"rwHugRowsDev",0} }, End::Time,  20,  0,  0,  kNeedNone, "Strip Zora fully, skirt ready.", nullptr, nullptr },
        { "off",    { {"wcFitKeepLast",0}, {"rwHugRowsDev",9} },                                                                                          End::Next,  300, 0,  0,  kNeedNone, "Keep-last off. Test names sent: side jumps out? pcwnext", nullptr, nullptr },
        { "names",  { {"rwHugRowsDev",0} },                                                                                                               End::Time,  10,  0,  0,  kNeedNone, "Test names off: her colliders back to naked.", nullptr, nullptr },
        { "on",     { {"wcFitKeepLast",1} },                                                                                                              End::Next,  300, 0,  0,  kNeedNone, "Keep-last on. Skirt on her now: side jumps out? pcwnext", nullptr, nullptr },
        { "move",   {},                                                                                                                                   End::Next,  300, 0,  0,  kNeedNone, "Make her walk, sit and stand. Capsules follow her hips? pcwnext", nullptr, nullptr },
        { "back",   { {"wcHipRide",1}, {"wcHipRideTopW",0}, {"wcHipRideLowW",1}, {"wcFitKeepLast",0}, {"rwHugRows",1}, {"rwHugRowsFit",2}, {"rwHugRowsDev",0} }, End::Time,  15,  0,  0,  kNeedNone, "Done. Did her side jump with keep-last on?", nullptr, nullptr },
    };

    constexpr Step kHug9[] = {

        { "ready",  { {"rwHugRows",1}, {"rwHugRowsFit",2}, {"rwHugRowsDev",0} },       End::Time,  20,  0,  0,  kNeedNone, "A man near you.", nullptr, nullptr },
        { "man",    {},                                                                End::Next,  300, 0,  0,  kNeedNone, "Find a man near you, a Whiterun guard. pcwnext", nullptr, nullptr },
        { "men",    { {"rwHugRowsDev",6} },                                            End::Time,  15,  0,  0,  kNeedNone, "His hip names sent. Hold still for the answer.", nullptr, nullptr },
        { "answer", {},                                                                End::Time,  15,  0,  0,  kNeedNone, "Slot 22 answers: his rows kept from growing.", nullptr, nullptr },
        { "resend", { {"rwHugRowsDev",7} },                                            End::Time,  15,  0,  0,  kNeedNone, "Same names sent every frame. Nothing should change.", nullptr, nullptr },
        { "every",  { {"rwHugRowsDev",8} },                                            End::Time,  15,  0,  0,  kNeedNone, "Every collider of his named, kept from growing.", nullptr, nullptr },
        { "empty",  { {"rwHugRowsDev",5} },                                            End::Time,  10,  0,  0,  kNeedNone, "Empty list: his rows back to today's fit.", nullptr, nullptr },
        { "woman",  { {"rwHugRowsDev",1} },                                            End::Time,  15,  0,  0,  kNeedNone, "A woman's names sent to him: all ignored.", nullptr, nullptr },
        { "off",    { {"rwHugRows",1}, {"rwHugRowsFit",2}, {"rwHugRowsDev",0} },       End::Time,  10,  0,  0,  kNeedNone, "Done. Read HUGROWTEST slot 22 lines in PPB.log.", nullptr, nullptr },
    };

    constexpr Step kHug10[] = {

        { "ready",  { {"rwHugRows",1}, {"rwHugRowsFit",2}, {"rwHugFitStyle",0}, {"rwHugRowsDev",0} },             End::Time,  20,  0,  0,  kNeedNone, "Zora near you.", nullptr, nullptr },
        { "kept",   { {"rwHugRowsDev",9} },                                                                       End::Next,  300, 0,  0,  kNeedNone, "Every collider named, kept only. Note arms and calves. pcwnext", nullptr, nullptr },
        { "never",  { {"rwHugRowsFit",3}, {"rwHugFitStyle",0} },                                                  End::Next,  300, 0,  0,  kNeedNone, "Never out. Look at arms and calves. pcwnext", nullptr, nullptr },
        { "closer", { {"rwHugFitStyle",1} },                                                                      End::Next,  300, 0,  0,  kNeedNone, "Closer to her skin. Better? pcwnext", nullptr, nullptr },
        { "outfit", { {"rwHugRowsDev",10} },                                                                      End::Next,  300, 0,  0,  kNeedNone, "Full top named: upper colliders only. Chest and arms ok? pcwnext", nullptr, nullptr },
        { "empty",  { {"rwHugRowsDev",5} },                                                                       End::Time,  10,  0,  0,  kNeedNone, "Empty list: every collider back to today's fit.", nullptr, nullptr },
        { "off",    { {"rwHugRows",1}, {"rwHugRowsFit",2}, {"rwHugFitStyle",0}, {"rwHugRowsDev",0} },             End::Time,  10,  0,  0,  kNeedNone, "Done. Best: kept, never out, or closer?", nullptr, nullptr },
    };

    constexpr Step kHug10b[] = {

        { "ready",  { {"rwHugRows",1}, {"rwHugRowsFit",2}, {"rwHugFitStyle",0}, {"rwHugRowsDev",0}, {"wcFitKeepLast",1} },             End::Time,  20,  0,  0,  kNeedNone, "Strip Zora fully, skirt ready.", nullptr, nullptr },
        { "kept",   { {"rwHugRowsDev",9} },                                                                                             End::Next,  300, 0,  0,  kNeedNone, "Every collider named, kept only. Note arms and calves. pcwnext", nullptr, nullptr },
        { "skin",   { {"rwHugRowsFit",3}, {"rwHugFitStyle",2} },                                                                        End::Next,  300, 0,  0,  kNeedNone, "At her skin. Arms, calves on her skin, not buried? pcwnext", nullptr, nullptr },
        { "skirt",  { {"rwHugRowsDev",0} },                                                                                             End::Next,  300, 0,  0,  kNeedNone, "Test names off. Skirt on her: hips at her skin? pcwnext", nullptr, nullptr },
        { "outfit", { {"rwHugRowsDev",10} },                                                                                            End::Next,  300, 0,  0,  kNeedNone, "Skirt off. Full top named: arms at skin, legs untouched? pcwnext", nullptr, nullptr },
        { "off",    { {"rwHugRows",1}, {"rwHugRowsFit",2}, {"rwHugFitStyle",0}, {"rwHugRowsDev",0}, {"wcFitKeepLast",0} },             End::Time,  10,  0,  0,  kNeedNone, "Done. Best: kept, at her skin, or skirt?", nullptr, nullptr },
    };

    constexpr Step kBreast1[] = {

        { "ready", { {"sbMassModel",1}, {"sbClassic",0}, {"sbClassicTie",0.05f}, {"sbClassicCoreZeta",4}, {"sbRootBuild",1}, {"sbRootTie",0.3f}, {"sbMassHzMult",0.7f}, {"sbTieMid",0.1f}, {"sbTieTip",0.1f}, {"sbTieNipple",0.04f}, {"sbTieTouchSet",0.05f}, {"sbMassBallRScale",0.8f}, {"sbNipRod",0.32f}, {"sbNipRodJoint",2}, {"sbMassLayB",0} }, End::Time, 10, 0, 0, kNeedNone, "Stand close to Auri and Sofia", nullptr, nullptr },
        { "now", {}, End::Next, 300, 0, 0, kNeedNone, "TODAY: push, then walk her. Loose, slow bounce? pcwnext", nullptr, nullptr },
        { "tosoft", { {"sbMassModel",0}, {"sbClassic",1}, {"sbClassicTie",0.03f}, {"sbClassicCoreZeta",2}, {"sbRootBuild",0}, {"sbRootTie",0.1f}, {"sbMassHzMult",1}, {"sbTieMid",0}, {"sbTieTip",0}, {"sbTieNipple",0.06f}, {"sbTieTouchSet",0}, {"sbMassBallRScale",1}, {"sbNipRod",0.32f}, {"sbNipRodJoint",1} }, End::Time, 6, 0, 0, kNeedNone, "Hands off, changing to SOFT", nullptr, nullptr },
        { "soft", {}, End::Next, 300, 0, 0, kNeedNone, "SOFT: poke her. Dent stays near your finger? pcwnext", nullptr, nullptr },
        { "tofirm", { {"sbMassModel",1}, {"sbClassic",0}, {"sbClassicTie",0.05f}, {"sbClassicCoreZeta",4}, {"sbRootBuild",1}, {"sbRootTie",0.3f}, {"sbMassHzMult",0.7f}, {"sbTieMid",0.1f}, {"sbTieTip",0.1f}, {"sbTieNipple",0.04f}, {"sbTieTouchSet",0.05f}, {"sbMassBallRScale",0.8f}, {"sbNipRod",0.32f}, {"sbNipRodJoint",2}, {"sbMassLayB",1} }, End::Time, 6, 0, 0, kNeedNone, "Hands off, changing to FIRM", nullptr, nullptr },
        { "firm", {}, End::Next, 300, 0, 0, kNeedNone, "FIRM: smaller, quicker bounce. Skin still dents? pcwnext", nullptr, nullptr },
        { "tonow", { {"sbMassModel",1}, {"sbClassic",0}, {"sbClassicTie",0.05f}, {"sbClassicCoreZeta",4}, {"sbRootBuild",1}, {"sbRootTie",0.3f}, {"sbMassHzMult",0.7f}, {"sbTieMid",0.1f}, {"sbTieTip",0.1f}, {"sbTieNipple",0.04f}, {"sbTieTouchSet",0.05f}, {"sbMassBallRScale",0.8f}, {"sbNipRod",0.32f}, {"sbNipRodJoint",2}, {"sbMassLayB",0} }, End::Time, 6, 0, 0, kNeedNone, "Hands off, changing to TODAY", nullptr, nullptr },
        { "now2", {}, End::Next, 300, 0, 0, kNeedNone, "TODAY again: looser than firm? pcwnext", nullptr, nullptr },
        { "tofirm2", { {"sbMassModel",1}, {"sbClassic",0}, {"sbClassicTie",0.05f}, {"sbClassicCoreZeta",4}, {"sbRootBuild",1}, {"sbRootTie",0.3f}, {"sbMassHzMult",0.7f}, {"sbTieMid",0.1f}, {"sbTieTip",0.1f}, {"sbTieNipple",0.04f}, {"sbTieTouchSet",0.05f}, {"sbMassBallRScale",0.8f}, {"sbNipRod",0.32f}, {"sbNipRodJoint",2}, {"sbMassLayB",1} }, End::Time, 6, 0, 0, kNeedNone, "Hands off, changing to FIRM", nullptr, nullptr },
        { "firm2", {}, End::Next, 300, 0, 0, kNeedNone, "FIRM again: firm, or like a block? pcwnext", nullptr, nullptr },
        { "done", {}, End::Time, 8, 0, 0, kNeedNone, "Done. Best: today, soft or firm?", nullptr, nullptr },
    };

    constexpr Step kGuide1[] = {

        { "ready", { {"hsGuideHeld",0} }, End::Time, 10, 0, 0, kNeedNone, "Stand in front of her, undressed", nullptr, nullptr },
        { "today", {}, End::Next, 300, 0, 0, kNeedNone, "TODAY: hold it, tip to her, push in. pcwnext", nullptr, nullptr },
        { "new", { {"hsGuideHeld",4} }, End::Next, 300, 0, 0, kNeedNone, "NEW: hold it, same again. Does it line up? pcwnext", nullptr, nullptr },
        { "steer", {}, End::Next, 300, 0, 0, kNeedNone, "NEW: tip at her, hand sideways. Still yours? pcwnext", nullptr, nullptr },
        { "today2", { {"hsGuideHeld",0} }, End::Next, 300, 0, 0, kNeedNone, "TODAY again: hold it, push in. pcwnext", nullptr, nullptr },
        { "new2", { {"hsGuideHeld",4} }, End::Next, 300, 0, 0, kNeedNone, "NEW again: in and out, then other opening. pcwnext", nullptr, nullptr },
        { "stroke", {}, End::Next, 300, 0, 0, kNeedNone, "NEW: step away, stroke. Same as always? pcwnext", nullptr, nullptr },
        { "done", {}, End::Time, 8, 0, 0, kNeedNone, "Done. Which one lined up better?", nullptr, nullptr },
    };

    constexpr Step kGrip1[] = {

        { "ready", { {"hsGrabBaseLine",0}, {"hsSoftPush",0} }, End::Time, 10, 0, 0, kNeedNone, "Auri hanging. Hold your shaft at its BASE", nullptr, nullptr },
        { "today", {}, End::Next, 300, 0, 0, kNeedNone, "TODAY: held at the base, in her, strokes. pcwnext", nullptr, nullptr },
        { "new", { {"hsGrabBaseLine",1}, {"hsSoftPush",1} }, End::Next, 300, 0, 0, kNeedNone, "NEW: same again. Calm? Does she stay put? pcwnext", nullptr, nullptr },
        { "today2", { {"hsGrabBaseLine",0}, {"hsSoftPush",0} }, End::Next, 300, 0, 0, kNeedNone, "TODAY again: base grip, fast hand strokes. pcwnext", nullptr, nullptr },
        { "new2", { {"hsGrabBaseLine",1}, {"hsSoftPush",1} }, End::Next, 300, 0, 0, kNeedNone, "NEW again: base grip, fast strokes, then mid grip. pcwnext", nullptr, nullptr },
        { "done", {}, End::Time, 8, 0, 0, kNeedNone, "Done. Did NEW stop the flinging and the shove?", nullptr, nullptr },
    };

    constexpr Step kNip1[] = {

        { "ready", { {"sbMassModel",0}, {"sbClassic",1}, {"sbClassicTie",0.03f}, {"sbClassicCoreZeta",2}, {"sbRootBuild",0}, {"sbRootTie",0.1f}, {"sbMassHzMult",1}, {"sbTieMid",0}, {"sbTieTip",0}, {"sbTieNipple",0.06f}, {"sbTieTouchSet",0}, {"sbMassBallRScale",1}, {"sbNipRod",0.32f}, {"sbNipRodJoint",1}, {"sbMassLayB",1}, {"sbFirmNipSoft",1} }, End::Time, 10, 0, 0, kNeedNone, "Stand close to Auri and Sofia", nullptr, nullptr },
        { "soft", {}, End::Next, 300, 0, 0, kNeedNone, "SOFT: hook a finger behind her nipple, pull. pcwnext", nullptr, nullptr },
        { "tofirm", { {"sbMassModel",1}, {"sbClassic",0}, {"sbClassicTie",0.05f}, {"sbClassicCoreZeta",4}, {"sbRootBuild",1}, {"sbRootTie",0.3f}, {"sbMassHzMult",0.7f}, {"sbTieMid",0.1f}, {"sbTieTip",0.1f}, {"sbTieNipple",0.04f}, {"sbTieTouchSet",0.05f}, {"sbMassBallRScale",0.8f}, {"sbNipRod",0.32f}, {"sbNipRodJoint",2}, {"sbMassLayB",1}, {"sbFirmNipSoft",0} }, End::Time, 6, 0, 0, kNeedNone, "Hands off, changing to FIRM as before", nullptr, nullptr },
        { "firm", {}, End::Next, 300, 0, 0, kNeedNone, "FIRM before: hook behind her nipple, pull. Stretches out? pcwnext", nullptr, nullptr },
        { "tofix", { {"sbFirmNipSoft",1} }, End::Time, 6, 0, 0, kNeedNone, "Hands off, changing to FIRM fixed", nullptr, nullptr },
        { "fixed", {}, End::Next, 300, 0, 0, kNeedNone, "FIRM fixed: hook and pull again. Stays in? pcwnext", nullptr, nullptr },
        { "tosoft", { {"sbMassModel",0}, {"sbClassic",1}, {"sbClassicTie",0.03f}, {"sbClassicCoreZeta",2}, {"sbRootBuild",0}, {"sbRootTie",0.1f}, {"sbMassHzMult",1}, {"sbTieMid",0}, {"sbTieTip",0}, {"sbTieNipple",0.06f}, {"sbTieTouchSet",0}, {"sbMassBallRScale",1}, {"sbNipRod",0.32f}, {"sbNipRodJoint",1} }, End::Time, 6, 0, 0, kNeedNone, "Hands off, changing to SOFT", nullptr, nullptr },
        { "soft2", {}, End::Next, 300, 0, 0, kNeedNone, "SOFT again: hook and pull. Like fixed firm? pcwnext", nullptr, nullptr },
        { "done", {}, End::Time, 8, 0, 0, kNeedNone, "Done. Fixed firm nipple: holds like soft?", nullptr, nullptr },
    };

    constexpr Step kAim1[] = {

        { "ready", { {"hsGuideMid",0}, {"hsGuideLine",0} }, End::Time, 10, 0, 0, kNeedNone, "Carmella or Auri hanging. Stand in front of her", nullptr, nullptr },
        { "today", {}, End::Next, 300, 0, 0, kNeedNone, "TODAY: hold it, come in from the front. pcwnext", nullptr, nullptr },
        { "new", { {"hsGuideMid",1}, {"hsGuideLine",1} }, End::Next, 300, 0, 0, kNeedNone, "NEW: same again. Her middle, no sticking? pcwnext", nullptr, nullptr },
        { "today2", { {"hsGuideMid",0}, {"hsGuideLine",0} }, End::Next, 300, 0, 0, kNeedNone, "TODAY again, new aim OFF: come in low. pcwnext", nullptr, nullptr },
        { "new2", { {"hsGuideMid",1}, {"hsGuideLine",1} }, End::Next, 300, 0, 0, kNeedNone, "NEW again: low, then in and out. pcwnext", nullptr, nullptr },
        { "done", {}, End::Time, 8, 0, 0, kNeedNone, "Done. Did NEW find her middle, no snap?", nullptr, nullptr },
    };

    constexpr Step kHand1[] = {
        { "ready", { {"hsLog",2}, {"hsGrabGateDeg",20}, {"hsGrabGateSlantMid",0}, {"hsGrabGateTiltMid",0} }, End::Time, 10, 0, 0, kNeedNone, "Strip, stroke hard, nobody near", nullptr, nullptr },
        { "today", {}, End::Next, 300, 0, 0, kNeedNone, "TODAY: grab 8 times right, 8 times left. pcwnext", nullptr, nullptr },
        { "new", { {"hsGrabGateSlantMid",17}, {"hsGrabGateTiltMid",1} }, End::Next, 300, 0, 0, kNeedNone, "NEW: same again, right, then left. Easier? pcwnext", nullptr, nullptr },
        { "wide", { {"hsGrabGateDeg",25} }, End::Next, 300, 0, 0, kNeedNone, "NEW + 25 degrees: same. Hand still looks right? pcwnext", nullptr, nullptr },
        { "done", { {"hsGrabGateDeg",20} }, End::Time, 8, 0, 0, kNeedNone, "Done. TODAY, NEW, or NEW with 25 degrees?", nullptr, nullptr },
    };
    constexpr Step kEnd1[] = {

        { "ready", { {"hsSoftPushReach",0}, {"hsCanalEndVeto",0} }, End::Time, 10, 0, 0, kNeedNone, "Carmella hanging. Hard shaft, stand in front", nullptr, nullptr },
        { "today", {}, End::Next, 300, 0, 0, kNeedNone, "TODAY: go in deep, keep pushing at her end. pcwnext", nullptr, nullptr },
        { "reach", { {"hsSoftPushReach",1} }, End::Next, 300, 0, 0, kNeedNone, "REACH: same again. Pelvis lifts less? pcwnext", nullptr, nullptr },
        { "veto", { {"hsCanalEndVeto",1} }, End::Next, 300, 0, 0, kNeedNone, "VETO: same. Deeper, no lift? pcwnext", nullptr, nullptr },
        { "done", {}, End::Time, 8, 0, 0, kNeedNone, "Done. Lift, depth, anything poking out or snapping?", nullptr, nullptr },
    };

    constexpr Step kWall1[] = {

        { "ready", { {"hsWallFirm",0}, {"hsGuideByLine",0} }, End::Time, 10, 0, 0, kNeedNone, "Carmella hanging. Hard shaft, stand in front", nullptr, nullptr },
        { "today", {}, End::Next, 300, 0, 0, kNeedNone, "TODAY: in deep, lean to her other opening. pcwnext", nullptr, nullptr },
        { "firm", { {"hsWallFirm",1} }, End::Next, 300, 0, 0, kNeedNone, "FIRM WALL: pull out, same again. Stays in? pcwnext", nullptr, nullptr },
        { "both", { {"hsGuideByLine",1} }, End::Next, 300, 0, 0, kNeedNone, "FIRM + LINE: same, then the other opening too. pcwnext", nullptr, nullptr },
        { "smooth", {}, End::Next, 300, 0, 0, kNeedNone, "Now your normal strokes. Still the smoothest? pcwnext", nullptr, nullptr },
        { "done", {}, End::Time, 8, 0, 0, kNeedNone, "Done. Did it ever change openings? Did she jump?", nullptr, nullptr },
    };

    constexpr Step kSolid1[] = {

        { "ready", { {"hsPassFive",0}, {"hsPassDeep",0.5}, {"hsRodKg",12} }, End::Time, 10, 0, 0, kNeedNone, "Carmella hanging. Hard shaft, stand in front", nullptr, nullptr },
        { "today", {}, End::Next, 300, 0, 0, kNeedNone, "TODAY: push at her thigh, belly, butt. Goes in? pcwnext", nullptr, nullptr },
        { "solid", { {"hsPassFive",1} }, End::Next, 300, 0, 0, kNeedNone, "SOLID: step back, same spots. Does it stop now? pcwnext", nullptr, nullptr },
        { "deep", {}, End::Next, 300, 0, 0, kNeedNone, "SOLID: go in deep, push at her end. Smooth? pcwnext", nullptr, nullptr },
        { "light", { {"hsRodKg",3} }, End::Next, 300, 0, 0, kNeedNone, "LIGHT shaft: same deep push. Calmer? pcwnext", nullptr, nullptr },
        { "wave", {}, End::Next, 300, 0, 0, kNeedNone, "LIGHT: wave it, let go of it. Moves as always? pcwnext", nullptr, nullptr },
        { "done", {}, End::Time, 8, 0, 0, kNeedNone, "Done. Solid outside? Smooth inside? Which weight?", nullptr, nullptr },
    };

    constexpr Step kPerf1[] = {

        { "ready", { {"hbTouchOnce",1}, {"bwOnWorker",1}, {"labelMemo",1}, {"nodeMemo",1}, {"perfSmall",1}, {"roomAskOnce",1} },         End::Time,  10,  0,  0,  kNeedNone, "stand still, women in view", nullptr, nullptr },
        { "touch", { {"hbTouchOnce",2}, {"bwOnWorker",2}, {"labelMemo",2}, {"nodeMemo",2}, {"perfSmall",2}, {"roomAskOnce",2} },         End::Time,  40,  0,  0,  kNeedNone, "touch her bare butt, both cheeks, one finger", nullptr, nullptr },
        { "walk",  {},                           End::Time,  40,  0,  0,  kNeedNone, "walk around the house, they follow you", nullptr, nullptr },
        { "back",  {},                           End::Time,  20,  0,  0,  kNeedNone, "stand still, women in view, hands away", nullptr, nullptr },
        { "off1",  { {"hbTouchOnce",0}, {"bwOnWorker",0}, {"labelMemo",0}, {"nodeMemo",0}, {"perfSmall",0}, {"roomAskOnce",0} },         End::Time,  70,  0,  10, kNeedNone, "stand still, do NOT turn, hands away", nullptr, nullptr },
        { "on1",   { {"hbTouchOnce",1}, {"bwOnWorker",1}, {"labelMemo",1}, {"nodeMemo",1}, {"perfSmall",1}, {"roomAskOnce",1} },         End::Time,  70,  0,  10, kNeedNone, "stand still, do NOT turn, hands away", nullptr, "off1" },
        { "off2",  { {"hbTouchOnce",0}, {"bwOnWorker",0}, {"labelMemo",0}, {"nodeMemo",0}, {"perfSmall",0}, {"roomAskOnce",0} },         End::Time,  70,  0,  10, kNeedNone, "stand still, do NOT turn, hands away", nullptr, "on1" },
        { "on2",   { {"hbTouchOnce",1}, {"bwOnWorker",1}, {"labelMemo",1}, {"nodeMemo",1}, {"perfSmall",1}, {"roomAskOnce",1} },         End::Time,  70,  0,  10, kNeedNone, "stand still, do NOT turn, hands away", nullptr, "off2" },
    };

    constexpr Step kCores1[] = {

        { "ready", { {"hbTouchOnce",1}, {"bwOnWorker",1}, {"labelMemo",1}, {"nodeMemo",1}, {"perfSmall",1}, {"roomAskOnce",1}, {"pcwWorkerCcd",0}, {"pcwSeatRoom",0} },     End::Time,  20,  0,  0,  kNeedNone, "hall in view, stand still", nullptr, nullptr },
        { "same1", {},                                                              End::Time,  70,  0,  10, kNeedNone, "stand still, do NOT turn", nullptr, nullptr },
        { "other1", { {"pcwWorkerCcd",1} },                                          End::Time,  70,  0,  10, kNeedNone, "stand still, do NOT turn", nullptr, "same1" },
        { "same2", { {"pcwWorkerCcd",0} },                                          End::Time,  70,  0,  10, kNeedNone, "stand still, do NOT turn", nullptr, "other1" },
        { "other2", { {"pcwWorkerCcd",1} },                                          End::Time,  70,  0,  10, kNeedNone, "stand still, do NOT turn", nullptr, "same2" },
        { "room0", { {"pcwWorkerCcd",0} },                                          End::Time,  70,  0,  10, kNeedNone, "stand still, do NOT turn", nullptr, nullptr },
        { "room1", { {"pcwSeatRoom",1} },                                           End::Time,  70,  0,  10, kNeedNone, "stand still, do NOT turn", nullptr, "room0" },
        { "room2", { {"pcwSeatRoom",0} },                                           End::Time,  70,  0,  10, kNeedNone, "stand still, do NOT turn", nullptr, "room1" },
    };

    constexpr Step kPerf2[] = {

        { "ready", { {"pcwSeatRoom",1}, {"pcwSeatMove",1}, {"wcOnDemand",1}, {"crNearFirst",1}, {"perfSmall2",1} },      End::Time,  10,  0,  0,  kNeedNone, "people in view, stand still", nullptr, nullptr },
        { "both",  { {"pcwSeatRoom",1}, {"pcwSeatMove",2}, {"wcOnDemand",2}, {"crNearFirst",2}, {"perfSmall2",2} },      End::Time,  40,  0,  0,  kNeedNone, "walk slowly through the people", nullptr, nullptr },
        { "back",  { {"pcwSeatRoom",1}, {"pcwSeatMove",1}, {"wcOnDemand",1}, {"crNearFirst",1}, {"perfSmall2",1} },      End::Time,  15,  0,  0,  kNeedNone, "stop, people in view, stand still", nullptr, nullptr },
        { "a1",    { {"pcwSeatRoom",0}, {"pcwSeatMove",0}, {"wcOnDemand",0}, {"crNearFirst",0}, {"perfSmall2",0} },      End::Time,  10,  0,  2,  kNeedNone, "stand still, do NOT turn", nullptr, nullptr },
        { "b1",    { {"pcwSeatRoom",1}, {"pcwSeatMove",1}, {"wcOnDemand",1}, {"crNearFirst",1}, {"perfSmall2",1} },      End::Time,  10,  0,  2,  kNeedNone, "stand still, do NOT turn", nullptr, "a1" },
        { "a2",    { {"pcwSeatRoom",0}, {"pcwSeatMove",0}, {"wcOnDemand",0}, {"crNearFirst",0}, {"perfSmall2",0} },      End::Time,  10,  0,  2,  kNeedNone, "stand still, do NOT turn", nullptr, "b1" },
        { "b2",    { {"pcwSeatRoom",1}, {"pcwSeatMove",1}, {"wcOnDemand",1}, {"crNearFirst",1}, {"perfSmall2",1} },      End::Time,  10,  0,  2,  kNeedNone, "stand still, do NOT turn", nullptr, "a2" },
        { "a3",    { {"pcwSeatRoom",0}, {"pcwSeatMove",0}, {"wcOnDemand",0}, {"crNearFirst",0}, {"perfSmall2",0} },      End::Time,  10,  0,  2,  kNeedNone, "stand still, do NOT turn", nullptr, "b2" },
        { "b3",    { {"pcwSeatRoom",1}, {"pcwSeatMove",1}, {"wcOnDemand",1}, {"crNearFirst",1}, {"perfSmall2",1} },      End::Time,  10,  0,  2,  kNeedNone, "stand still, do NOT turn", nullptr, "a3" },
        { "a4",    { {"pcwSeatRoom",0}, {"pcwSeatMove",0}, {"wcOnDemand",0}, {"crNearFirst",0}, {"perfSmall2",0} },      End::Time,  10,  0,  2,  kNeedNone, "stand still, do NOT turn", nullptr, "b3" },
        { "b4",    { {"pcwSeatRoom",1}, {"pcwSeatMove",1}, {"wcOnDemand",1}, {"crNearFirst",1}, {"perfSmall2",1} },      End::Time,  10,  0,  2,  kNeedNone, "stand still, do NOT turn", nullptr, "a4" },
        { "a5",    { {"pcwSeatRoom",0}, {"pcwSeatMove",0}, {"wcOnDemand",0}, {"crNearFirst",0}, {"perfSmall2",0} },      End::Time,  10,  0,  2,  kNeedNone, "stand still, do NOT turn", nullptr, "b4" },
        { "b5",    { {"pcwSeatRoom",1}, {"pcwSeatMove",1}, {"wcOnDemand",1}, {"crNearFirst",1}, {"perfSmall2",1} },      End::Time,  10,  0,  2,  kNeedNone, "stand still, do NOT turn", nullptr, "a5" },
        { "a6",    { {"pcwSeatRoom",0}, {"pcwSeatMove",0}, {"wcOnDemand",0}, {"crNearFirst",0}, {"perfSmall2",0} },      End::Time,  10,  0,  2,  kNeedNone, "stand still, do NOT turn", nullptr, "b5" },
        { "b6",    { {"pcwSeatRoom",1}, {"pcwSeatMove",1}, {"wcOnDemand",1}, {"crNearFirst",1}, {"perfSmall2",1} },      End::Time,  10,  0,  2,  kNeedNone, "stand still, do NOT turn", nullptr, "a6" },
        { "a7",    { {"pcwSeatRoom",0}, {"pcwSeatMove",0}, {"wcOnDemand",0}, {"crNearFirst",0}, {"perfSmall2",0} },      End::Time,  10,  0,  2,  kNeedNone, "stand still, do NOT turn", nullptr, "b6" },
        { "b7",    { {"pcwSeatRoom",1}, {"pcwSeatMove",1}, {"wcOnDemand",1}, {"crNearFirst",1}, {"perfSmall2",1} },      End::Time,  10,  0,  2,  kNeedNone, "stand still, do NOT turn", nullptr, "a7" },
        { "a8",    { {"pcwSeatRoom",0}, {"pcwSeatMove",0}, {"wcOnDemand",0}, {"crNearFirst",0}, {"perfSmall2",0} },      End::Time,  10,  0,  2,  kNeedNone, "stand still, do NOT turn", nullptr, "b7" },
        { "b8",    { {"pcwSeatRoom",1}, {"pcwSeatMove",1}, {"wcOnDemand",1}, {"crNearFirst",1}, {"perfSmall2",1} },      End::Time,  10,  0,  2,  kNeedNone, "stand still, do NOT turn", nullptr, "a8" },
        { "a9",    { {"pcwSeatRoom",0}, {"pcwSeatMove",0}, {"wcOnDemand",0}, {"crNearFirst",0}, {"perfSmall2",0} },      End::Time,  10,  0,  2,  kNeedNone, "stand still, do NOT turn", nullptr, "b8" },
        { "b9",    { {"pcwSeatRoom",1}, {"pcwSeatMove",1}, {"wcOnDemand",1}, {"crNearFirst",1}, {"perfSmall2",1} },      End::Time,  10,  0,  2,  kNeedNone, "stand still, do NOT turn", nullptr, "a9" },
        { "a10",   { {"pcwSeatRoom",0}, {"pcwSeatMove",0}, {"wcOnDemand",0}, {"crNearFirst",0}, {"perfSmall2",0} },      End::Time,  10,  0,  2,  kNeedNone, "stand still, do NOT turn", nullptr, "b9" },
        { "b10",   { {"pcwSeatRoom",1}, {"pcwSeatMove",1}, {"wcOnDemand",1}, {"crNearFirst",1}, {"perfSmall2",1} },      End::Time,  10,  0,  2,  kNeedNone, "stand still, do NOT turn", nullptr, "a10" },
        { "a11",   { {"pcwSeatRoom",0}, {"pcwSeatMove",0}, {"wcOnDemand",0}, {"crNearFirst",0}, {"perfSmall2",0} },      End::Time,  10,  0,  2,  kNeedNone, "stand still, do NOT turn", nullptr, "b10" },
        { "b11",   { {"pcwSeatRoom",1}, {"pcwSeatMove",1}, {"wcOnDemand",1}, {"crNearFirst",1}, {"perfSmall2",1} },      End::Time,  10,  0,  2,  kNeedNone, "stand still, do NOT turn", nullptr, "a11" },
        { "a12",   { {"pcwSeatRoom",0}, {"pcwSeatMove",0}, {"wcOnDemand",0}, {"crNearFirst",0}, {"perfSmall2",0} },      End::Time,  10,  0,  2,  kNeedNone, "stand still, do NOT turn", nullptr, "b11" },
        { "b12",   { {"pcwSeatRoom",1}, {"pcwSeatMove",1}, {"wcOnDemand",1}, {"crNearFirst",1}, {"perfSmall2",1} },      End::Time,  10,  0,  2,  kNeedNone, "stand still, do NOT turn", nullptr, "a12" },
    };

    constexpr Step kWord1[] = {

        { "ready",  { {"apiWord",1}, {"apiLog",1}, {"apiSayHud",1} }, End::Time, 10, 0, 0, kNeedNone, "naked woman close, standing still", nullptr, nullptr },
        { "chest1", {}, End::Next, 300, 0, 0, kNeedNone, "Fingertip on her chest, barely touching. pcwnext", nullptr, nullptr },
        { "chest2", {}, End::Next, 300, 0, 0, kNeedNone, "Now press her chest hard with your palm. pcwnext", nullptr, nullptr },
        { "hand",   {}, End::Next, 300, 0, 0, kNeedNone, "Her hand: touch lightly, lift, push it far. pcwnext", nullptr, nullptr },
        { "head",   {}, End::Next, 300, 0, 0, kNeedNone, "Her forehead: touch lightly, lift, push it back. pcwnext", nullptr, nullptr },
        { "breast", {}, End::Next, 300, 0, 0, kNeedNone, "A breast: rest a palm, lift, press firmly. pcwnext", nullptr, nullptr },
        { "mouth",  {}, End::Next, 300, 0, 0, kNeedNone, "A finger in her mouth, then push her head back. pcwnext", nullptr, nullptr },
        { "done",   { {"apiSayHud",0} }, End::Time, 8, 0, 0, kNeedNone, "Done. Did gentle and firm feel right?", nullptr, nullptr },
    };

    constexpr Step kApi2[] = {
        { "ready", { {"apiPlainNames",1}, {"apiLiveSurface",1}, {"apiHisShaft",1}, {"apiNippleU",0.5f}, {"apiOpenSize",1}, {"apiPartNow",1}, {"apiDepthNames",1}, {"apiEyeEvent",1}, {"genBendMastHold",1}, {"apiLog",1}, {"apiSayHud",1}, {"apiFluidSource",1} },
                                                 End::Time, 10,  0, 0, kNeedNone, "a naked woman close", nullptr, nullptr },
        { "kiss",    {},                         End::Next, 300, 0, 0, kNeedNone, "Kiss her: your mouth on her lips. pcwnext", nullptr, nullptr },
        { "on",      {},                         End::Next, 300, 0, 0, kNeedNone, "Climax on her belly, close. Marks on her skin now? pcwnext", nullptr, nullptr },
        { "inside",  {},                         End::Next, 300, 0, 0, kNeedNone, "Climax inside her, deep. pcwnext", nullptr, nullptr },
        { "done",    { {"apiSayHud",0} }, End::Time, 8, 0, 0, kNeedNone, "Done. Which word was wrong?", nullptr, nullptr },
    };
    constexpr Step kApi1[] = {

        { "ready", { {"apiPlainNames",1}, {"apiLiveSurface",1}, {"apiHisShaft",1}, {"apiNippleU",0.5f}, {"apiOpenSize",1}, {"apiPartNow",1}, {"apiDepthNames",1}, {"apiEyeEvent",1}, {"genBendMastHold",1}, {"apiLog",1}, {"apiSayHud",1}, {"apiFluidSource",1} },
                                                 End::Time, 10,  0, 0, kNeedNone, "a naked woman close. PPB's word shows here", nullptr, nullptr },
        { "nipple",  {},                         End::Next, 300, 0, 0, kNeedNone, "Right fingertip on her nipple, then slide off. pcwnext", nullptr, nullptr },
        { "palm",    {},                         End::Next, 300, 0, 0, kNeedNone, "Flat palm on that breast. Says Breast? pcwnext", nullptr, nullptr },
        { "mouth",   {},                         End::Next, 300, 0, 0, kNeedNone, "Fingertip: upper lip, lower lip, in, the back. pcwnext", nullptr, nullptr },
        { "labia",   {},                         End::Next, 300, 0, 0, kNeedNone, "Fingertip along her labia, then in, deep. pcwnext", nullptr, nullptr },
        { "shaft",   {},                         End::Next, 300, 0, 0, kNeedNone, "Your shaft: in to her end, out, ten times. pcwnext", nullptr, nullptr },

        { "cum",     {},                         End::Next, 300, 0, 0, kNeedNone, "Climax on her belly, then inside her. pcwnext", nullptr, nullptr },
        { "kiss",    {},                         End::Next, 300, 0, 0, kNeedNone, "Kiss her: your mouth on her lips. pcwnext", nullptr, nullptr },
        { "butt",    {},                         End::Next, 300, 0, 0, kNeedNone, "Her cheek: top, side, bottom, then the rim. pcwnext", nullptr, nullptr },
        { "dressed", {},                         End::Next, 300, 0, 0, kNeedNone, "DRESSED woman: press her crotch, her butt's top. pcwnext", nullptr, nullptr },
        { "eye",     {},                         End::Next, 300, 0, 0, kNeedNone, "Fingertip on her eye, then off. pcwnext", nullptr, nullptr },
        { "big",     {},                         End::Next, 300, 0, 0, kNeedNone, "Hold a big armour at her labia. Says groin? pcwnext", nullptr, nullptr },
        { "man",     {},                         End::Next, 300, 0, 0, kNeedNone, "An NPC man: stroke him hard, let go. pcwnext", nullptr, nullptr },
        { "beast",   {},                         End::Next, 300, 0, 0, kNeedNone, "Khajiit muzzle, or Argonian snout and tail. pcwnext", nullptr, nullptr },
        { "child",   {},                         End::Next, 300, 0, 0, kNeedNone, "A child's shoulder. Says only Shoulder? pcwnext", nullptr, nullptr },
        { "old",     { {"apiLiveSurface",0} },   End::Next, 300, 0, 0, kNeedNone, "OLD surface, live OFF: her nipple again. pcwnext", nullptr, nullptr },
        { "done",    { {"apiLiveSurface",1}, {"apiSayHud",0} }, End::Time, 8, 0, 0, kNeedNone, "Done. Which word was wrong?", nullptr, nullptr },
    };

    constexpr Step kSt1[] = {

        { "ready", { {"rigWorld",1}, {"pcwOne",2}, {"pcwBreastGame",0}, {"pcwCheck",1}, {"pcwCheckBreak",0} }, End::Time, 15, 0, 0, kNeedNone, "follower near, stand still", nullptr, nullptr },
        { "fbyte", { {"pcwCheckBreak",1} }, End::Time, 12, 0, 0, kNeedNone, "PCW OFF: a byte of Havok reads wrong", nullptr, nullptr },
        { "fmem", { {"pcwCheckBreak",2} }, End::Time, 12, 0, 0, kNeedNone, "PCW OFF: a foreign memory system", nullptr, nullptr },
        { "fsetup", { {"pcwCheckBreak",3} }, End::Time, 12, 0, 0, kNeedNone, "PCW OFF: a worker cannot start", nullptr, nullptr },
        { "fyes", { {"pcwCheckBreak",4} }, End::Time, 12, 0, 0, kNeedNone, "PCW OFF: the filter says yes to all", nullptr, nullptr },
        { "fno", { {"pcwCheckBreak",5} }, End::Time, 12, 0, 0, kNeedNone, "PCW OFF: the filter says no to all", nullptr, nullptr },
        { "fjoint", { {"pcwCheckBreak",6} }, End::Time, 12, 0, 0, kNeedNone, "PCW OFF: the joint is left out", nullptr, nullptr },
        { "fdrive", { {"pcwCheckBreak",7} }, End::Time, 12, 0, 0, kNeedNone, "PCW OFF: the drive is dead", nullptr, nullptr },
        { "fnostep", { {"pcwCheckBreak",8} }, End::Time, 12, 0, 0, kNeedNone, "PCW OFF: one worker gets no step", nullptr, nullptr },
        { "fhang", { {"pcwCheckBreak",9} }, End::Time, 20, 0, 0, kNeedNone, "PCW OFF: a step never comes back. Smooth?", nullptr, nullptr },
        { "pass", { {"pcwCheckBreak",11} }, End::Time, 30, 0, 0, kNeedNone, "no fault: the PCW comes back on", nullptr, nullptr },
        { "done", {  }, End::Time, 8, 0, 0, kNeedNone, "done, stand still", nullptr, nullptr },
    };

    constexpr Step kChk1[] = {

        { "pass", { {"ppbCheck",1}, {"ppbCheckBreak",9} }, End::Time, 10, 0, 0, kNeedNone, "follower near, stand still", nullptr, nullptr },
        { "fake", { {"ppbCheckBreak",1} }, End::Time, 14, 0, 0, kNeedNone, "made-up fault: PPB will say HIGGS is missing", nullptr, nullptr },
        { "who", { {"ppbCheckBreak",0} }, End::Next, 300, 0, 0, kNeedNone, "Console: click a follower, ppbcheck, then pcwnext", nullptr, nullptr },
        { "touch", {  }, End::Time, 40, 0, 0, kNeedNone, "touch that follower's shoulder, read PPB's line", nullptr, nullptr },
    };

    constexpr Step kV9a[] = {

        { "ready", { {"rigWorld",1}, {"pcwOne",2}, {"pcwBreastGame",0}, {"rigWorldLog",1}, {"rwPostStepLive",1}, {"rigWorldTest",0}, {"rigWorldTestPost",0}, {"rigWorldTestStrands",2}, {"rigWorldTestLinks",4}, {"rigWorldTestFreeze",0}, {"rigWorldTestHands",0} }, End::Time, 15, 0, 0, kNeedNone, "follower near, stand still", nullptr, nullptr },
        { "read", { {"rigWorldTest",1}, {"rigWorldTestPost",1} }, End::Time, 30, 0, 0, kNeedNone, "stand still", nullptr, nullptr },
        { "put", { {"rigWorldTestPost",2} }, End::Time, 20, 0, 0, kNeedNone, "stand still", nullptr, nullptr },
        { "down", { {"pcwOne",0}, {"pcwBreastGame",1} }, End::Time, 15, 0, 0, kNeedNone, "PCW OFF, stand still", nullptr, nullptr },
        { "off", { {"rigWorld",0} }, End::Time, 12, 0, 0, kNeedNone, "PCW OFF, stand still", nullptr, nullptr },
        { "up", { {"rigWorld",1} }, End::Time, 15, 0, 0, kNeedNone, "PCW comes back, stand still", nullptr, nullptr },
        { "on", { {"pcwOne",2}, {"pcwBreastGame",0} }, End::Time, 20, 0, 0, kNeedNone, "PCW ON, stand still", nullptr, nullptr },
        { "walk", {  }, End::OriginShift, 120, 0, 0, kNeedNone, "OUTDOORS, on a road: walk 40 m straight, follower behind you", nullptr, nullptr },
        { "door", {  }, End::Door, 120, 0, 0, kNeedNone, "go through one door with your follower", nullptr, nullptr },
        { "after", {  }, End::Time, 20, 0, 0, kNeedNone, "stand still", nullptr, nullptr },
        { "done", { {"rigWorldTest",0}, {"rigWorldTestPost",0} }, End::Time, 8, 0, 0, kNeedNone, "done, stand still", nullptr, nullptr },
    };

    constexpr Step kFurn1[] = {

        { "ready", { {"hsFurnSolid",1}, {"hsLog",1} }, End::Time, 10, 0, 0, kNeedNone, "She sits, stand in front", nullptr, nullptr },
        { "new1", {  }, End::Next, 300, 0, 0, kNeedNone, "she sits: go in slowly. Solid? pcwnext", nullptr, nullptr },
        { "old", { {"hsFurnSolid",0} }, End::Next, 300, 0, 0, kNeedNone, "OLD rule: pull out, same again. Solid? pcwnext", nullptr, nullptr },
        { "new2", { {"hsFurnSolid",1} }, End::Next, 300, 0, 0, kNeedNone, "NEW rule: pull out, same again. Solid? pcwnext", nullptr, nullptr },
        { "done", {  }, End::Time, 8, 0, 0, kNeedNone, "Done. Which ones were solid?", nullptr, nullptr },
    };

    constexpr Step kSet1[] = {

        { "ready", {  }, End::Time, 10, 0, 0, kNeedNone, "naked follower near, stand close", nullptr, nullptr },
        { "three", {  }, End::Next, 60, 0, 0, kNeedNone, "Stroke her clitoris 3 times. A squirt? pcwnext", nullptr, nullptr },
        { "zero", {  }, End::Next, 60, 0, 0, kNeedNone, "SQUIRT OFF: stroke ten times. None? pcwnext", nullptr, nullptr },
        { "walk", {  }, End::Next, 45, 0, 0, kNeedNone, "PUSH OFF: press her steadily. She stays? pcwnext", nullptr, nullptr },
        { "back", {  }, End::Next, 45, 0, 0, kNeedNone, "Your own settings: press her. Steps back? pcwnext", nullptr, nullptr },
        { "done", {  }, End::Time, 8, 0, 0, kNeedNone, "Done. Your own settings run", nullptr, nullptr },
    };
    constexpr const char* kSet1Text[std::size(kSet1)] = { nullptr, "iSquirtStrokes = 3", "iSquirtStrokes = 0\niSquirtDeepHits = 0", "bPush = 0", nullptr, nullptr };

    constexpr Step kTw1[] = {

        { "ready", { {"htWeatherWind",1}, {"htWater",1}, {"htWindLeanDeg",30}, {"htWindScale",1}, {"htWindSeat",1}, {"htWaterFloat",0.4f}, {"htWaterAirCut",1}, {"htLog",1} },
                                                 End::Time, 10,  0, 0, kNeedNone, "Outdoors, a tailed follower near. Stand still", nullptr, nullptr },
        { "wind",   {},                          End::Next, 300, 0, 0, kNeedNone, "Her tail leans downwind and sways? pcwnext", nullptr, nullptr },
        { "storm",  {},                          End::Next, 300, 0, 0, kNeedNone, "Type fw c8221 (snowstorm). Leans more? pcwnext", nullptr, nullptr },
        { "nowind", { {"htWeatherWind",0} },     End::Time, 30,  0, 0, kNeedNone, "OUR WIND OFF: stand still, watch her tail", nullptr, nullptr },
        { "back",   { {"htWeatherWind",1} },     End::Time, 30,  0, 0, kNeedNone, "Our wind back ON: stand still", nullptr, nullptr },
        { "water",  {},                          End::Next, 300, 0, 0, kNeedNone, "Lead her into a river, waist deep. Floats? pcwnext", nullptr, nullptr },
        { "swim",   {},                          End::Next, 300, 0, 0, kNeedNone, "Swim off: her tail trails behind her? pcwnext", nullptr, nullptr },
        { "done",   {},                          End::Time, 8,   0, 0, kNeedNone, "Done. Type fw 81a for a clear sky", nullptr, nullptr },
    };

    constexpr Step kTw2[] = {

        { "ready", { {"htWater",1}, {"htWaterFloat",0.4f}, {"htWaterFloatAlive",1}, {"htLog",1} },
                                                 End::Next, 300, 0, 0, kNeedNone, "Lead a tailed follower waist deep into calm water. pcwnext", nullptr, nullptr },
        { "float",  {},                          End::Time, 20,  0, 0, kNeedNone, "FLOAT ON: her wet tail rises toward the surface", nullptr, nullptr },
        { "off",    { {"htWaterFloatAlive",0} }, End::Time, 10,  0, 0, kNeedNone, "FLOAT OFF: her tail hangs down again", nullptr, nullptr },
        { "done",   { {"htWaterFloatAlive",1} }, End::Time, 8,   0, 0, kNeedNone, "FLOAT back ON. Did her tail float?", nullptr, nullptr },
    };

    constexpr Step kTw3[] = {

        { "ready", { {"htWater",1}, {"htWaterLift",1}, {"htWeatherWind",1}, {"htWindLeanDeg",30}, {"htLog",1} },
                                                 End::Next, 300, 0, 0, kNeedNone, "Tailed follower, waist deep, calm water. pcwnext", nullptr, nullptr },
        { "float",  {},                          End::Time, 20,  0, 0, kNeedNone, "FLOAT ON: her tail floats up behind her", nullptr, nullptr },
        { "off",    { {"htWaterLift",0} },       End::Time, 10,  0, 0, kNeedNone, "FLOAT OFF: her tail hangs down", nullptr, nullptr },
        { "back",   { {"htWaterLift",1} },       End::Time, 10,  0, 0, kNeedNone, "FLOAT back ON. Does it float well?", nullptr, nullptr },
        { "out",    {},                          End::Next, 300, 0, 0, kNeedNone, "Now take her outside. pcwnext", nullptr, nullptr },
        { "wind",   {},                          End::Time, 15,  0, 0, kNeedNone, "WIND as set: stand still, watch her tail", nullptr, nullptr },
        { "twice",  { {"htWindLeanDeg",60} },    End::Time, 15,  0, 0, kNeedNone, "WIND doubled: stand still, watch her tail", nullptr, nullptr },
        { "done",   { {"htWindLeanDeg",30} },    End::Time, 8,   0, 0, kNeedNone, "Which wind is better?", nullptr, nullptr },
    };

    constexpr Step kGt2[] = {

        { "ready",  { {"hsOwnProof",1}, {"hsLog",2} },
                                                 End::Next, 300, 0, 0, kNeedNone, "A naked man near you: touch his shaft. pcwnext", nullptr, nullptr },
        { "stroke", {},                          End::Next, 300, 0, 0, kNeedNone, "Stroke it hard, let go. As before? pcwnext", nullptr, nullptr },
        { "far",    {},                          End::Next, 300, 0, 0, kNeedNone, "Walk 30 m away, come back, touch it. pcwnext", nullptr, nullptr },
        { "reset",  {},                          End::Next, 300, 0, 0, kNeedNone, "Open and close the console. Still the same? pcwnext", nullptr, nullptr },
        { "done",   {},                          End::Time, 8,   0, 0, kNeedNone, "Done. Did his shaft ever jump or go limp?", nullptr, nullptr },
    };

    constexpr Step kMth3[] = {

        { "ready",  { {"ghostZones",1}, {"mouthGateMany",1}, {"mouthGateRadiusU",210}, {"eyeTouch",1} }, End::Time, 10, 0, 0, kNeedNone, "two women close, face to face", nullptr, nullptr },
        { "mouths", {}, End::Next, 300, 0, 0, kNeedNone, "A finger in each woman's mouth. Both open? pcwnext", nullptr, nullptr },
        { "eyes",   {}, End::Next, 300, 0, 0, kNeedNone, "A fingertip on each woman's eye. Both close? pcwnext", nullptr, nullptr },
        { "done",   { {"ghostZones",1}, {"mouthGateMany",1}, {"mouthGateRadiusU",210}, {"eyeTouch",1} }, End::Time, 8, 0, 0, kNeedNone, "Done. Both mouths and both eyes worked?", nullptr, nullptr },
    };

    constexpr Step kWord2[] = {

        { "ready",  { {"apiWord",1}, {"apiLog",1}, {"apiSayHud",1}, {"apiWordSwing",1}, {"apiWordTapGentle",1}, {"apiWordRunCarry",1}, {"apiWordPushFirm",1}, {"apiWordFurniture",1} },
                                                 End::Time, 10, 0, 0, kNeedNone, "naked woman close, standing still", nullptr, nullptr },
        { "stroke", {},                          End::Next, 300, 0, 0, kNeedNone, "Breast: slow light fingertip strokes, 3 s each. pcwnext", nullptr, nullptr },
        { "rough",  {},                          End::Next, 300, 0, 0, kNeedNone, "Breast: rough now, squeeze it and shake it. pcwnext", nullptr, nullptr },
        { "taps",   {},                          End::Next, 300, 0, 0, kNeedNone, "Her butt: five quick light taps. pcwnext", nullptr, nullptr },
        { "eye",    {},                          End::Next, 300, 0, 0, kNeedNone, "Fingertip resting on her eye, very still. pcwnext", nullptr, nullptr },
        { "poke",   {},                          End::Next, 300, 0, 0, kNeedNone, "Now poke her eye, push her head a little. pcwnext", nullptr, nullptr },
        { "push",   {},                          End::Next, 300, 0, 0, kNeedNone, "Push her chest until she steps back. pcwnext", nullptr, nullptr },
        { "seated", {},                          End::Next, 300, 0, 0, kNeedNone, "She sits or lies: light touch, then press her breast. pcwnext", nullptr, nullptr },
        { "done",   { {"apiSayHud",0} },         End::Time, 8, 0, 0, kNeedNone, "Done. Did gentle and firm feel right?", nullptr, nullptr },
    };

    constexpr Script kScripts[] = {

        { "hbutt3", "PPB - B71 step 1, THE HAVOK BUTT's THREE ISSUES", kHbutt3, static_cast<int>(std::size(kHbutt3)), 0u },

        { "pcwab", "PCW (beta) - THE TESTER's SELF-TEST: at ONE spot with followers in view, the PCW on, off (as with 'PCW (beta)' unticked), on again - 60 s measured each, a 20 s settle first; the PCWAB RESULT line sums them", kPcwAb, static_cast<int>(std::size(kPcwAb)), kFaultS2 },

        { "mtp1", "PCW - B88, THE PCW BESIDE MULTITHREADED PHYSICS NG", kMtp1, static_cast<int>(std::size(kMtp1)), kFaultS2 },

        { "hipab", "PPB - B70 step 1, HER HIP ROWS ON B", kHipab, static_cast<int>(std::size(kHipab)), 0u },

        { "farab", "PCW - B71 step 2, THE FAR PARK", kFarab, static_cast<int>(std::size(kFarab)), kFaultS2 },
        { "pwab6", "PCW - B71 step 2, THE PCW's BUILD-2 KEYS", kPwab6, static_cast<int>(std::size(kPwab6)), kFaultS2 },

        { "skin0", "PPB - B72 step 1, ROUTE C STAGE 0 - THE SKIN CENSUS", kSkin0, static_cast<int>(std::size(kSkin0)), 0u },

        { "farwalk", "PCW - B72 step 2, THE FAR PARK WHILE HE WALKS", kFarwalk, static_cast<int>(std::size(kFarwalk)), kFaultS2 },

        { "skin1", "PPB - B73 step 1, ROUTE C STAGE 1 - PPB's OWN BREAST BONES", kSkin1, static_cast<int>(std::size(kSkin1)), 0u },

        { "hbskin1", "PPB - B75 step 1, ROUTE C, THE BUTT - PPB's OWN BUTT BONES", kHbskin1, static_cast<int>(std::size(kHbskin1)), 0u },

        { "hem1", "PCW - B78, BODY WINS", kHem1, static_cast<int>(std::size(kHem1)), 0u },

        { "hbskin3", "PPB - B79, THE OWN-SKIN BUTT's NET", kHbskin3, static_cast<int>(std::size(kHbskin3)), 0u },

        { "hbskin4", "PPB - B80, THE BUTT's SLIP + THE FAST PUSH", kHbskin4, static_cast<int>(std::size(kHbskin4)), 0u },

        { "anus1", "PPB - B80, THE ANUS-SIDE SKIN", kAnus1, static_cast<int>(std::size(kAnus1)), 0u },

        { "all1", "PPB - B81 step 1, PHASE A - PPB's OWN BONES FOR EVERY ADULT CBBE-FAMILY WOMAN", kAll1, static_cast<int>(std::size(kAll1)), 0u },

        { "core1", "PPB - B81 step 2, THE STIFF BUTT CORE", kCore1, static_cast<int>(std::size(kCore1)), 0u },

        { "gt1", "PPB - GT1, GT SOFTBODY WITHOUT GT's BONES", kGt1, static_cast<int>(std::size(kGt1)), 0u },

        { "shell1", "PPB - B82 step 2, THE HAVOK BUTT v2", kShell1, static_cast<int>(std::size(kShell1)), 0u },

        { "butt2", "PPB - B83 step 1, HIS BUTT TETHER", kButt2, static_cast<int>(std::size(kButt2)), 0u },

        { "lip10", "PPB - B93 step 1, HAVOK FACE", kLip10, static_cast<int>(std::size(kLip10)), 0u },

        { "lip11", "PPB - B94 step 3, THE CORNER WALL", kLip11, static_cast<int>(std::size(kLip11)), 0u },

        { "lip12", "PPB - B95 lane L, THE CHEEK BONE", kLip12, static_cast<int>(std::size(kLip12)), 0u },

        { "lip18", "PPB - B114 lane L, HER LIPS CALM UNDER HIS FINGER", kLip18, static_cast<int>(std::size(kLip18)), 0u },
        { "lip16", "PPB - B99 lane L, THE HAVOK LIPS TUNED DOWN + THE RING", kLip16, static_cast<int>(std::size(kLip16)), 0u },
        { "lip17", "PPB - B100 lane L, THE HAVOK LIPS", kLip17, static_cast<int>(std::size(kLip17)), 0u },
        { "lip15", "PPB - B98 lane L, THE HAVOK LIPS", kLip15, static_cast<int>(std::size(kLip15)), 0u },
        { "lip14", "PPB - B97 lane A, THE MOUTH ALLOWLIST + THE LIP RECORDER", kLip14, static_cast<int>(std::size(kLip14)), 0u },
        { "lip13", "PPB - B96 lane L2, EACH FINGER ITS OWN TOUCH + THE LIPS ON EVERY PPB WOMAN", kLip13, static_cast<int>(std::size(kLip13)), 0u },

        { "eye1", "PPB - B92 step 3, HER EYE CLOSES WHEN HIS FINGERTIP TOUCHES IT", kEye1, static_cast<int>(std::size(kEye1)), 0u },

        { "eye2", "PPB - B94 step 3, HER EYES CLOSE FASTER ON CONTACT", kEye2, static_cast<int>(std::size(kEye2)), 0u },

        { "hip9", "PPB - B92 step 4, HER TOP THIGH WORLD COLLIDERS RIDE TWO BONES", kHip9, static_cast<int>(std::size(kHip9)), 0u },

        { "hip10", "PPB - B93 step 2, HIS TWO-BONE RIDE IS THE DEFAULT", kHip10, static_cast<int>(std::size(kHip10)), 0u },

        { "hug9", "PPB - B92 step 5a, THE MEN's HUG-ROW NAMES + SLOT 22, THE HUG ECHO", kHug9, static_cast<int>(std::size(kHug9)), 0u },
        { "hug10", "PPB - B92 step 5b, EVERY NAMED ADULT WORLD COLLIDER FITTED TO HER NAKED SKIN", kHug10, static_cast<int>(std::size(kHug10)), 0u },

        { "hug10b", "PPB - B93 step 2, EVERY NAMED COLLIDER AT HER SKIN", kHug10b, static_cast<int>(std::size(kHug10b)), 0u },
        { "lip9", "PPB - B92 step 2, THE LIPS' SIDE CAPSULES RIDE INWARD WITH THE O + THE TALK YIELD READS HER ENGINE LIP-SYNC + THE HELD MOUTH RE-ASSERTED", kLip9, static_cast<int>(std::size(kLip9)), 0u },
        { "lip9b", "PPB - B92 step 2, lip9's steps after a RESTART with lipCornerFadePastU 2", kLip9b, static_cast<int>(std::size(kLip9b)), 0u },
        { "lip8", "PPB - B91 step 2, THE LIPS GRADED BY HER LOWER LIP + THE O + THE WIDE FADE 1.0", kLip8, static_cast<int>(std::size(kLip8)), 0u },
        { "lip8b", "PPB - B91 step 2, THE WIDE FADE 2.0", kLip8b, static_cast<int>(std::size(kLip8b)), 0u },
        { "lip7", "PPB - B90 step 2, THE LIP CORNERS ALONG HER SKIN", kLip7, static_cast<int>(std::size(kLip7)), 0u },
        { "lip6", "PPB - B89 step 3, THE LIP CORNERS", kLip6, static_cast<int>(std::size(kLip6)), 0u },
        { "lip5", "PPB - B87 step 1, THE LIPS' FIVE FIXES", kLip5, static_cast<int>(std::size(kLip5)), 0u },

        { "shl1", "PPB - B87 step 3, THE HAVOK SHLONG v1", kShl1, static_cast<int>(std::size(kShl1)), 0u },

        { "shl2", "PPB - B89 step 2, THE HAVOK SHLONG's FIXES", kShl2, static_cast<int>(std::size(kShl2)), 0u },

        { "shl5", "PPB - B92 step 1, THE SHLONG's TIP PER TNG STYLE + THE STIFF-CHAIN A/B + THE GRAB", kShl5, static_cast<int>(std::size(kShl5)), 0u },

        { "shl6", "PPB - B93 step 3, SHLONG + TUNING SEAT", kShl6, static_cast<int>(std::size(kShl6)), 0u },

        { "shl7", "PPB - B94 step 4, THE SHLONG GRAB - PPB DOES HIGGS's STEPS, PHASE 1", kShl7, static_cast<int>(std::size(kShl7)), 0u },

        { "shl8", "PPB - B95 lane S, THE SHLONG GRAB", kShl8, static_cast<int>(std::size(kShl8)), 0u },

        { "futa1", "PPB - B99 lane S, A FUTA ON SOFIA", kFuta1, static_cast<int>(std::size(kFuta1)), 0u },
        { "shl12", "PPB - B99 lane S, THE GRAB GATE", kShl12, static_cast<int>(std::size(kShl12)), 0u },
        { "shl13", "PPB - B100 lane S, THE GRAB START + THE GATE AT 20", kShl13, static_cast<int>(std::size(kShl13)), 0u },
        { "hold1", "PPB - B100 lane S, THE HOLD", kHold1, static_cast<int>(std::size(kHold1)), 0u },
        { "cum1", "PPB - B100 lane S, THE OCum FIRE, STEP 1", kCum1, static_cast<int>(std::size(kCum1)), 0u },
        { "cum2", "PPB - B101 lane C, THE OCum SPELL, STEP 2", kCum2, static_cast<int>(std::size(kCum2)), 0u },
        { "hold2", "PPB - B101 lane S, THE HOLD", kHold2, static_cast<int>(std::size(kHold2)), 0u },
        { "shl11", "PPB - B98 lane S, THE HOLD FED YOUR PALM's MOTION + THE CAPSULES ALONG THE LENGTH AT THE DRAWN SIZE + THE HITS RECEIPT + THE MAN's STANDARD", kShl11, static_cast<int>(std::size(kShl11)), 0u },
        { "shl10", "PPB - B97 lane A, YOUR OWN LINE + THE EARLY PASS-THROUGH SPLIT + THE MAN's PULL RAMP", kShl10, static_cast<int>(std::size(kShl10)), 0u },
        { "shl9", "PPB - B96 lane S2, THE TILT + THE THUMB + THE MAN", kShl9, static_cast<int>(std::size(kShl9)), 0u },
        { "pf1", "PPB - B97 lane P, THE PELVIS FOLLOW", kPf1, static_cast<int>(std::size(kPf1)), 0u },

        { "cw2", "PPB - B98 lane W, HIS CAVITY WALL V2b + THE ENTRANCE TIPS", kCw2, static_cast<int>(std::size(kCw2)), 0u },
        { "ep1", "PPB - B99 lane W, THE ENDPOINT FIT", kEp1, static_cast<int>(std::size(kEp1)), 0u },
        { "ep2", "PPB - B100 lane W, ep1's STEPS THAT NEVER RAN", kEp2, static_cast<int>(std::size(kEp2)), 0u },
        { "bf1", "PPB - B100 lane W, THE BODY FOLLOW - the thigh tops + the waist", kBf1, static_cast<int>(std::size(kBf1)), 0u },
        { "der1", "PPB - B97 lane C, HER BREAST ROWS FITTED TO HER BREAST SKIN", kDer1, static_cast<int>(std::size(kDer1)), 0u },
        { "bt1", "PPB - B98 lane F, THE BUTT WORLD COLLIDERS", kBt1, static_cast<int>(std::size(kBt1)), 0u },
        { "th1", "PPB - B98 lane F, THE THIGH TOPS", kTh1, static_cast<int>(std::size(kTh1)), 0u },
        { "bf0", "PPB - B98 lane F, THE BREAST FIT's TIMING", kBf0, static_cast<int>(std::size(kBf0)), 0u },
        { "plk1", "PPB - B93 step 4, THE WINDMILL + PLANCK 0.8.3 SAFETY", kPlk1, static_cast<int>(std::size(kPlk1)), 0u },

        { "shl4", "PPB - B91 step 1, FSMP BLIND TO HIS SHLONG", kShl4, static_cast<int>(std::size(kShl4)), 0u },

        { "shl3", "PPB - B90 step 1, THE SHLONG AFTER SF1", kShl3, static_cast<int>(std::size(kShl3)), 0u },
        { "hug8", "PPB - B90 step 4, THE HUG ROWS BY NAME", kHug8, static_cast<int>(std::size(kHug8)), 0u },

        { "choke1", "PPB - B90 step 5, THE CHOKE SIGNAL", kChoke1, static_cast<int>(std::size(kChoke1)), 0u },

        { "choke2", "PPB - B91 step 4, THE CHOKE", kChoke2, static_cast<int>(std::size(kChoke2)), 0u },

        { "choke3", "PPB - B92 step 6, THE CHOKE", kChoke3, static_cast<int>(std::size(kChoke3)), 0u },

        { "butt9", "PPB - B91 step 3, THE BUTT TREMBLE", kButt9, static_cast<int>(std::size(kButt9)), 0u },
        { "butt8", "PPB - B90 step 3, IS THE HAVOK BUTT THE SHIMMER? + THE CRACK OPENED AT REST", kButt8, static_cast<int>(std::size(kButt8)), 0u },
        { "butt7", "PPB - B89 step 4, THE BUTT CRACK SHIMMER", kButt7, static_cast<int>(std::size(kButt7)), 0u },
        { "butt6", "PPB - B87 step 2, THE BUTT's LAYERS ON HER DRAWN SKIN + THE JITTER", kButt6, static_cast<int>(std::size(kButt6)), 0u },
        { "lip4", "PPB - B86, LIPS v4", kLip4, static_cast<int>(std::size(kLip4)), 0u },
        { "butt5", "PPB - B86, THE BUTT ON HER DRAWN SKIN", kButt5, static_cast<int>(std::size(kButt5)), 0u },

        { "lip3", "PPB - B85, LIPS v3", kLip3, static_cast<int>(std::size(kLip3)), 0u },
        { "butt4", "PPB - B85, THE BUTT's NEIGHBOUR SHARE", kButt4, static_cast<int>(std::size(kButt4)), 0u },

        { "lip2", "PPB - B84, LIPS v2", kLip2, static_cast<int>(std::size(kLip2)), 0u },
        { "butt3", "PPB - B84, THE BUTT ALONG HER SKIN", kButt3, static_cast<int>(std::size(kButt3)), 0u },
        { "lip1", "PPB - B83 step 2, PPB's OWN LIP BONES", kLip1, static_cast<int>(std::size(kLip1)), 0u },
        { "layout1", "PPB - B76 + B76 step 2, THE BREAST LAYOUT B", kLayout1, static_cast<int>(std::size(kLayout1)), 0u },

        { "breast1", "PPB - B110, THE FIRM HAVOK BREAST on PPB's own breast bones", kBreast1, static_cast<int>(std::size(kBreast1)), 0u },

        { "guide1", "PPB - B110, THE LINE-UP WHILE YOU HOLD IT", kGuide1, static_cast<int>(std::size(kGuide1)), 0u },

        { "nip1", "PPB - B111, THE FIRM NIPPLE ON SOFT's SEAT", kNip1, static_cast<int>(std::size(kNip1)), 0u },

        { "grip1", "PPB - B111, THE HOLD NEAR THE BASE + A LIGHTER SHAFT", kGrip1, static_cast<int>(std::size(kGrip1)), 0u },

        { "aim1", "PPB - B112, WHERE THE SHAFT GUIDE AIMS", kAim1, static_cast<int>(std::size(kAim1)), 0u },

        { "end1", "PPB - B113, THE END OF HER CANAL", kEnd1, static_cast<int>(std::size(kEnd1)), 0u },

        { "wall1", "PPB - B114, THE WALL BETWEEN HER TWO OPENINGS", kWall1, static_cast<int>(std::size(kWall1)), 0u },

        { "solid1", "PPB - B115, ONLY YOUR FIVE CAPSULES PASS", kSolid1, static_cast<int>(std::size(kSolid1)), 0u },

        { "perf1", "PPB - PM2, THE MAIN THREAD", kPerf1, static_cast<int>(std::size(kPerf1)), kFaultS2 },
        { "cores1", "PPB - PM2, THE CROWD", kCores1, static_cast<int>(std::size(kCores1)), kFaultS2 },

        { "perf2", "PPB - PM3, THE CROWD", kPerf2, static_cast<int>(std::size(kPerf2)), kFaultS2 },

        { "furn1", "PPB - B117, YOUR SHAFT ON SOMEBODY SEATED", kFurn1, static_cast<int>(std::size(kFurn1)), 0u },

        { "set1", "PPB - B119, THE SETTINGS FILE", kSet1, static_cast<int>(std::size(kSet1)), 0u },

        { "v9a", "PPB - B117, THE AFTER-STEP", kV9a, static_cast<int>(std::size(kV9a)), kFaultS2 },

        { "chk1", "PPB - B119, PPB's OWN SELF-TEST", kChk1, static_cast<int>(std::size(kChk1)), 0u },

        { "st1", "PPB - B116, THE PCW's START CHECK", kSt1, static_cast<int>(std::size(kSt1)), kFaultSt1 },

        { "hand1", "PPB - B119 lane M, YOUR OWN GRAB, RIGHT AND LEFT HAND", kHand1, static_cast<int>(std::size(kHand1)), 0u },

        { "word1", "PPB - B122, THE TOUCH'S WORD", kWord1, static_cast<int>(std::size(kWord1)), 0u },
        { "api2", "PPB - B119, THE TOUCH API BUILD 20111", kApi2, static_cast<int>(std::size(kApi2)), 0u },
        { "api1", "PPB - B114, THE TOUCH API BUILD 20110", kApi1, static_cast<int>(std::size(kApi1)), 0u },

        { "tw1", "PPB - B124, THE TAIL's WEATHER", kTw1, static_cast<int>(std::size(kTw1)), 0u },

        { "mth3", "PPB - B125, EVERY WOMAN WITHIN 3 m HAS HER OWN MOUTH GATE", kMth3, static_cast<int>(std::size(kMth3)), 0u },

        { "word2", "PPB - B125, THE TOUCH WORD v2", kWord2, static_cast<int>(std::size(kWord2)), 0u },

        { "tw2", "PPB - B126, A LIVING TAIL FLOATS", kTw2, static_cast<int>(std::size(kTw2)), 0u },

        { "tw3", "PPB - B127, A LIVING TAIL REALLY FLOATS", kTw3, static_cast<int>(std::size(kTw3)), 0u },

        { "gt2", "PPB - B127, A HAVOK SHAFT WITHOUT THE TWO GT SOFTBODY FILES", kGt2, static_cast<int>(std::size(kGt2)), 0u },
    };
    constexpr int kNumScripts = static_cast<int>(std::size(kScripts));

    constexpr const char* kDeny[] = { "logVerbose", "measuredScaleEnable", "heelFix" };

    constexpr double kStallS    = 0.3;
    constexpr double kFrameCapS = 0.25;
    constexpr double kDoorS     = 3.0;
    constexpr double kRepeatS   = 15.0;

    constexpr double kCrowdS    = 2.0;
    constexpr int    kCrowdList = 8;

    constexpr int    kFightList = 16;

    constexpr int    kFrameBins  = 1200;
    constexpr double kFrameBinMs = 0.25;
    inline int FrameBinOf(double a_ms) {
        if (!(a_ms > 0.0)) return 0;
        const double b = a_ms / kFrameBinMs;
        return b >= static_cast<double>(kFrameBins - 1) ? kFrameBins - 1 : static_cast<int>(b);
    }

    inline double FramePctMs(const std::uint32_t* a_bin, std::uint64_t a_n, double a_q) {
        if (a_n == 0) return 0.0;
        std::uint64_t want = static_cast<std::uint64_t>(std::ceil(a_q * static_cast<double>(a_n)));
        if (want < 1) want = 1;
        if (want > a_n) want = a_n;
        std::uint64_t cum = 0;
        for (int i = 0; i < kFrameBins; ++i) {
            cum += a_bin[i];
            if (cum >= want) return static_cast<double>(i + 1) * kFrameBinMs;
        }
        return static_cast<double>(kFrameBins) * kFrameBinMs;
    }

    struct Info { bool usable{ false }; int knobs{ 0 }, waits{ 0 }, bad{ 0 }; float plannedS{ 0.f }; std::string why; };
    Info g_info[kNumScripts];

    std::atomic<bool> g_armed{ false };
    const char*       g_donorTest = nullptr;
    const char*       g_donorNext = nullptr;

    const char*       g_donorAb = nullptr;
    std::atomic<bool> g_abOnly{ false };

    struct AbWin {
        bool          have{ false };
        std::uint64_t frames{ 0 };
        double        avg{ 0.0 }, p50{ 0.0 }, p90{ 0.0 }, p99{ 0.0 }, max{ 0.0 };
        int           inPcw{ 0 }, own{ 0 }, game{ 0 };
        std::uint32_t worlds{ 0 }, holds{ 0 };
    };
    AbWin g_ab[8];

    struct MtEnd {
        bool          have{ false };
        std::uint64_t steps{ 0 }, thr{ 0 };
    };
    MtEnd g_mtEnd[8];

    struct St1End {
        bool           have{ false };
        PcwCheck::Last last{};
        int            stalls{ 0 };
        double         maxMs{ 0.0 };
        std::uint32_t  workersLost{ 0 };
    };
    St1End g_st1[16];

    struct V9End {
        bool                    have{ false };
        RigWorldTest::PostProof p{};
        RigWorld::PostTotals    t{};
    };
    V9End g_v9[16];

    struct Furn1End { bool have{ false }; PpbShlong::FurnTotals t{}; };
    Furn1End g_furn1[8];

    class Set1Sink : public RE::BSTEventSink<SKSE::ModCallbackEvent> {
    public:
        std::atomic<std::uint32_t> touch{ 0 }, clit{ 0 }, squirt{ 0 }, walk{ 0 }, told{ 0 };
        RE::BSEventNotifyControl   ProcessEvent(const SKSE::ModCallbackEvent* a_ev, RE::BSTEventSource<SKSE::ModCallbackEvent>*) override {
            const char* n = a_ev ? a_ev->eventName.c_str() : nullptr;
            const char* t = a_ev ? a_ev->strArg.c_str() : nullptr;
            if (!n) return RE::BSEventNotifyControl::kContinue;
            if (_stricmp(n, "PPB_TouchStart") == 0 || _stricmp(n, "PPB_Touch") == 0) {
                touch.fetch_add(1, std::memory_order_relaxed);
                if (t && UserRule::Holds(t, "clit")) clit.fetch_add(1, std::memory_order_relaxed);
            } else if (_stricmp(n, "SquirtFX_Squirt") == 0)
                squirt.fetch_add(1, std::memory_order_relaxed);
            else if (_stricmp(n, "PPB_Squirt") == 0)
                told.fetch_add(1, std::memory_order_relaxed);
            else if (_stricmp(n, "PPB_PushReaction") == 0 && t && _strnicmp(t, "push|", 5) == 0)
                walk.fetch_add(1, std::memory_order_relaxed);
            return RE::BSEventNotifyControl::kContinue;
        }
    };
    Set1Sink g_set1Sink;
    bool     g_set1Hears = false;
    struct Set1End {
        bool          have{ false };
        float         strokes{ 0.f }, deep{ 0.f };
        bool          pushWalk{ false };
        std::uint32_t touch{ 0 }, clit{ 0 }, squirt{ 0 }, walk{ 0 }, told{ 0 };
    };
    Set1End g_set1[8];

    struct PwWin {
        bool                 have{ false };
        std::uint64_t        frames{ 0 };
        double               avg{ 0.0 }, p90{ 0.0 }, p99{ 0.0 };
        double               max{ 0.0 };
        RigWorld::PwabTotals a{}, b{};

        RigWorld::SeatTotals   sa{}, sb{};
        FrameLanes::LaneTotals la{}, lb{};
        RigWorld::JitterCounts ja{}, jb{};
        double                 emptyMin{ -1.0 };

        std::uint64_t        over15{ 0 };
        RigWorld::FarTotals  fs{}, fa{}, fb{};
        std::uint64_t        edgeN{ 0 }, plainN{ 0 }, firstEdges{ 0 }, firstOff{ 0 };
        double               edgeSum{ 0.0 }, edgeMax{ 0.0 }, plainSum{ 0.0 }, plainMax{ 0.0 }, firstMs{ 0.0 };

        std::uint64_t        retFrames{ 0 }, retEdges{ 0 };
        double               retSum{ 0.0 }, retMax{ 0.0 };
        std::uint32_t        retMaxN{ 0 }, retMostN{ 0 };
        int                  retListN{ 0 };
        float                retMs[64]{};
        std::uint32_t        retN[64]{};
    };
    PwWin                  g_pw[8];

    inline bool IsB71s2Script(const char* a_name) { return std::strcmp(a_name, "farab") == 0 || std::strcmp(a_name, "pwab6") == 0 || std::strcmp(a_name, "farwalk") == 0; }
    inline bool IsFarScript(const char* a_name) { return std::strcmp(a_name, "farab") == 0 || std::strcmp(a_name, "farwalk") == 0; }
    RigWorld::FarTotals g_farS0{}, g_farT0{};

    constexpr int kRetList = 64;
    struct FarStep {
        std::uint64_t seen{ 0 }, offSeen{ 0 }, edgeN{ 0 }, plainN{ 0 }, firstEdges{ 0 }, firstOff{ 0 };
        double        edgeSum{ 0.0 }, edgeMax{ 0.0 }, plainSum{ 0.0 }, plainMax{ 0.0 }, firstMs{ 0.0 };
        bool          firstDone{ false };

        std::uint64_t retFrames{ 0 }, retEdges{ 0 };
        double        retSum{ 0.0 }, retMax{ 0.0 };
        std::uint32_t retMaxN{ 0 }, retMostN{ 0 };
        int           retListN{ 0 };
        float         retMs[kRetList]{};
        std::uint32_t retN[kRetList]{};
    };
    FarStep g_farStep;
    RigWorld::PwabTotals   g_pwT0{};
    RigWorld::SeatTotals   g_seatT0{};
    FrameLanes::LaneTotals g_laneT0{};
    RigWorld::JitterCounts g_jitT0{};
    inline bool IsSeatScript(const char* a_name) { return std::strcmp(a_name, "seat0") == 0 || std::strcmp(a_name, "seat1") == 0; }
    std::uint64_t     g_dllSize   = 0;
    std::uint32_t     g_dllStamp  = 0;

    enum By : int { kByConsole = 0, kByIni = 1 };
    std::atomic<int>  g_reqStart{ -1 };
    std::atomic<int>  g_reqStartBy{ kByConsole };
    std::atomic<int>  g_reqStop{ 0 };
    std::atomic<bool> g_reqNext{ false };

    std::atomic<int>  g_runScript{ -1 };
    std::atomic<int>  g_runStep{ 0 };

    std::atomic<int>  g_sel{ 0 };
    std::atomic<int>  g_selNextReq{ 0 };
    std::atomic<int>  g_reqListI{ 0 }, g_reqListN{ 0 };

    std::atomic<std::uint32_t> g_saves{ 0 }, g_loadBegins{ 0 }, g_loadDones{ 0 }, g_newGames{ 0 };
    std::atomic<std::int64_t>  g_saveAtMs{ 0 };

    std::int64_t NowMs() { return std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now().time_since_epoch()).count(); }

    struct Faults { std::uint64_t v[kFaults]{}; };

    struct Run {
        bool              running{ false };
        int               script{ -1 }, step{ 0 }, last{ 0 };
        std::uint32_t     no{ 0 };
        int               stepsRun{ 0 }, skipped{ 0 };
        Clock::time_point t0{}, lastTick{}, stepT0{};

        double            clock{ 0.0 };
        std::uint64_t     frames{ 0 }, over116{ 0 }, over223{ 0 };
        double            frameSumMs{ 0.0 }, frameMaxMs{ 0.0 };
        int               stalls{ 0 }, saves{ 0 }, reparses{ 0 };
        double            nextRepeat{ 0.0 };
        double            nextCrowd{ 0.0 };

        bool              inStall{ false };
        double            stallLen{ 0.0 }, longestStall{ 0.0 };
        std::uint64_t     stallBase{ 0 };
        bool              doorOpen{ false }, doorSeen{ false };
        double            doorUntil{ 0.0 };
        std::uint64_t     doorBase{ 0 };

        bool              sawDown{ false }, loadBegan{ false }, loadDone{ false };
        std::uint64_t     upAtDown{ 0 };
        RigWorld::SeqCounters c0{}, cPrev{};
        Faults            fPrev{};
        std::uint32_t     savesSeen{ 0 }, loadBeginsSeen{ 0 }, loadDonesSeen{ 0 }, newGamesSeen{ 0 };
        unsigned          parsesSeen{ 0 };
        const char*       held[32]{};
        int               heldN{ 0 };

        bool              furnHave{ false };
        int               sit0{ 0 }, furn0{ 0 }, sitNow{ 0 }, inFurnNow{ 0 };

        int               listI{ 0 }, listN{ 0 };
        RigWorld::RoomSelfTestCounts room0{};

        std::uint64_t     framesM{ 0 };
        double            frameSumMsM{ 0.0 }, frameMaxMsM{ 0.0 };
        std::uint32_t     frameBin[kFrameBins]{};

        bool                       subjHave{ false }, subjReady{ false }, stepVoid{ false };
        std::uint32_t              subjId{ 0 }, subjFurn{ 0 };
        std::string                subjName;
        bool                       seat0Have{ false };
        std::vector<std::uint32_t> seat0;
        std::uint32_t              prevId{ 0 }, prevFurn{ 0 };
        bool                       oldSeatSaid{ false };

        bool                       subjLeft{ false };
    };
    Run           R;
    std::uint32_t g_runNo = 0;

    constexpr float  kContactCloseU = 35.f;
    constexpr double kAnimLeftS     = 2.0;
    constexpr float  kWalkerHoldS   = 30.f;
    enum Leg : int { kLegHold = 0, kLegFront, kLegBack, kLegRelWalker, kLegRelTarget, kLegs, kLegAnim = kLegs };
    constexpr const char* kLegName[kLegs + 1] = { "hold", "front", "back", "release_walker", "release_target", "anim" };
    enum class Phase : std::uint8_t { Hold, Front, StayFront, Back, StayBack, Release };
    constexpr const char* kPhaseName[] = { "hold", "front", "stay_front", "back", "stay_back", "release" };

    struct Contact {

        bool             has{ false };
        std::uint32_t    version{ 0 };
        StandLink::Setup setup{};
        int              contacts{ 0 }, finished{ 0 }, stopped{ 0 }, lines{ 0 }, answers{ 0 };

        struct Line {
            std::uint32_t ticket{ 0 };
            double        sentS{ 0.0 };
            bool          answered{ false };
            char          letter{ 0 };
            std::int32_t  detail{ 0 };
            float         distCm{ 0.f };
            double        tookS{ 0.0 };
        };
        struct Sent { std::uint32_t ticket; bool end; };
        struct Now {
            bool              live{ false };
            bool              over{ false };
            bool              finished{ false };
            bool              stopped{ false };
            bool              released{ false };
            bool              stopHas{ false };
            char              stopLetter{ 0 };
            std::int32_t      stopDetail{ 0 };
            StandLink::Pair   pair{};
            Phase             phase{ Phase::Hold };
            Line              leg[kLegs]{};
            double            stayT0{ 0.0 }, stayEnd{ 0.0 }, animAt{ 0.0 };
            int               animSide{ 0 };
            int               animSent{ 0 }, animTaken{ 0 }, lines{ 0 }, answers{ 0 };
            double            closeS{ 0.0 }, stayS{ 0.0 }, lastClock{ 0.0 };
            std::vector<Sent> animOpen;
            std::string       why;
        } now;

        struct Owed { std::uint32_t ticket, run; int leg; };
        std::vector<Owed> owed;
    };
    Contact K;

    const Script& Scr()  { return kScripts[R.script]; }
    const Step&   Cur()  { return Scr().steps[R.step]; }
    double Sec(Clock::time_point a_from, Clock::time_point a_to) { return std::chrono::duration<double>(a_to - a_from).count(); }

    int FindScript(const char* a_name) {
        for (int i = 0; i < kNumScripts; ++i)
            if (_stricmp(kScripts[i].name, a_name ? a_name : "") == 0) return i;
        return -1;
    }

    constexpr std::size_t kListText = 1024;

    std::vector<std::string> ListNames(const char* a_text) {
        std::vector<std::string> out;
        const std::string        t = a_text ? a_text : "";
        if (t.find(',') == std::string::npos) {
            out.push_back(t);
            return out;
        }
        for (std::size_t p = 0; p <= t.size();) {
            const std::size_t c = t.find(',', p);
            const std::size_t q = c == std::string::npos ? t.size() : c;
            std::size_t       a = p, b = q;
            while (a < b && (t[a] == ' ' || t[a] == '\t')) ++a;
            while (b > a && (t[b - 1] == ' ' || t[b - 1] == '\t')) --b;
            if (b > a) out.push_back(t.substr(a, b - a));
            p = q + 1;
        }
        if (out.empty()) out.push_back(t);
        return out;
    }
    std::vector<std::string> ReadList() {
        char text[kListText] = "";
        Ini::GetString("Diagnostics", "sTestSeqScript", kScripts[0].name, text, sizeof(text));
        return ListNames(text);
    }
    int SelNow(int a_n) {
        const int s = g_sel.load(std::memory_order_relaxed);
        return (s >= 0 && s < a_n) ? s : 0;
    }
    void ListLine(int a_i, int a_n, const std::string& a_name, const char* a_why) {
        logger::info("PCWTEST LIST {} of {}: '{}' selected ({})", a_i + 1, a_n, a_name, a_why);
    }

    std::string Token(const char* a_s) {
        std::string t = a_s ? a_s : "";
        for (char& c : t)
            if (c == ' ' || c == '\t' || c == '"' || c == '[' || c == ']') c = '_';
        return t.empty() ? std::string("-") : t;
    }
    std::string SetText(const Step& a_st) {
        std::string s;
        for (const Set& k : a_st.set) {
            if (!k.key) break;
            s += fmt::format("{}{}={:g}", s.empty() ? "" : " ", k.key, k.value);
        }
        return s.empty() ? std::string("-") : s;
    }
    std::string About(const Info& a_i) {
        const float s = a_i.plannedS + 60.f * static_cast<float>(a_i.waits);
        return s < 90.f ? fmt::format("{:.0f} s", s) : fmt::format("{:.0f} min", s / 60.f);
    }
    std::string ScriptList() {
        std::string s;
        for (int i = 0; i < kNumScripts; ++i) {
            const Info& n = g_info[i];
            s += fmt::format("{}{} ({} steps, {:.0f} s", i ? ", " : "", kScripts[i].name, kScripts[i].count - 1, n.plannedS);
            if (n.waits) s += fmt::format(" + {} wait(s)", n.waits);
            s += n.usable ? ")" : ", NOT USABLE)";
        }
        return s;
    }

    int Check(const Script& a_s, Info& a_out) {
        a_out = Info{};
        auto bad = [&](std::string a_why) {
            if (a_out.bad++ == 0) a_out.why = std::move(a_why);
        };
        if (!a_s.steps || a_s.count < 1 || a_s.count > 100) {
            bad("the table is empty or longer than 100 steps");
            return a_out.bad;
        }
        bool hostOn = false;
        bool subjBefore = false;
        for (int i = 0; i < a_s.count; ++i) {
            const Step& st = a_s.steps[i];
            const std::string at = fmt::format("step {} '{}'", i, st.name ? st.name : "?");
            if (!st.name || !*st.name) bad(at + ": no name");
            else {
                for (const char* c = st.name; *c; ++c)
                    if (!((*c >= 'a' && *c <= 'z') || (*c >= '0' && *c <= '9'))) { bad(at + ": its name is not [a-z0-9]+"); break; }
                for (int j = 0; j < i; ++j)
                    if (a_s.steps[j].name && std::strcmp(a_s.steps[j].name, st.name) == 0) { bad(at + ": its name is used twice"); break; }
            }
            if (static_cast<int>(st.end) >= static_cast<int>(std::size(kEndName))) bad(at + ": unknown end");
            if (!(st.holdS > 0.f) || !std::isfinite(st.holdS)) bad(at + ": no hold / fall-back time");
            if (st.end == End::Time) a_out.plannedS += st.holdS;
            else {
                ++a_out.waits;
                if (st.cmp || st.settleS != 0.f) bad(at + ": a step that waits for the player is never a measurement (rule 4)");
                if (st.end == End::Stall && !(st.argS > 0.f)) bad(at + ": a pause step with no shortest pause");
                if (st.end == End::Contact && !(st.argS > 0.f)) bad(at + ": a contact step with no stay time (arg)");
            }
            if (st.cmp) {
                bool found = false;
                for (int j = 0; j < i && !found; ++j) found = a_s.steps[j].name && std::strcmp(a_s.steps[j].name, st.cmp) == 0;
                if (!found) bad(at + fmt::format(": it is compared with '{}', which is no earlier step", st.cmp));
            }
            if (st.need == kNeedRigWorld && !hostOn) bad(at + ": it needs a rig world before any step switched the host on (rule 6)");
            const bool seatNeed = st.need == kNeedSeated || st.need == kNeedSeatedHf;
            if (seatNeed && !subjBefore) bad(at + ": it needs a seated subject before any step latched one (End::SitSubject) (rule 9)");
            for (const Set& k : st.set) {
                if (!k.key) break;
                ++a_out.knobs;
                switch (ObjectHold::TuneHoldCheck(k.key)) {
                case ObjectHold::TuneHold::kOk: break;
                case ObjectHold::TuneHold::kSnapshotted: bad(at + fmt::format(": knob '{}' is a snapshotted knob", k.key)); break;
                default: bad(at + fmt::format(": knob '{}' is no key of the main tuning table", k.key)); break;
                }
                for (const char* d : kDeny)
                    if (std::strcmp(d, k.key) == 0) bad(at + fmt::format(": knob '{}' is not read live by any frame reader (rule 2)", k.key));
                if (!std::isfinite(k.value)) bad(at + fmt::format(": knob '{}' has a value that is not a number", k.key));
                if (i > 0) {
                    bool inFrame = false;
                    for (const Set& f : a_s.steps[0].set) {
                        if (!f.key) break;
                        if (std::strcmp(f.key, k.key) == 0) { inFrame = true; break; }
                    }
                    if (!inFrame) bad(at + fmt::format(": knob '{}' is not set by step 0 (rule 1)", k.key));

                    if (seatNeed)
                        for (const Set& f : a_s.steps[0].set) {
                            if (!f.key) break;
                            if (std::strcmp(f.key, k.key) == 0 && f.value == k.value) {
                                bad(at + fmt::format(": knob '{}' is put back to its step-0 value by a step that needs a seated subject - a skipped step "
                                                     "applies no knob (rule 7)", k.key));
                                break;
                            }
                        }
                }
                if (std::strcmp(k.key, "rigWorld") == 0) hostOn = k.value > 0.5f;
            }
            if (st.end == End::SitSubject) subjBefore = true;
        }
        a_out.usable = a_out.bad == 0;
        return a_out.bad;
    }

    void Hud(const std::string& a_text) {
        const bool vm = Ini::GetFloat("Diagnostics", "iTestSeqHud", 1.f) > 1.5f;
        if (vm) {

            if (auto* m = RE::BSScript::Internal::VirtualMachine::GetSingleton()) {
                auto* args = RE::MakeFunctionArguments(std::string(a_text));
                RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> cb;
                m->DispatchStaticCall("Debug", "Notification", args, cb);
                delete args;
            }
        } else
            RE::SendHUDMessage::ShowHUDMessage(a_text.c_str());

        logger::info("PCWTEST PROMPT run={} step={:02}/{:02} via={} text=\"{}\"", R.running ? R.no : 0u, R.running ? R.step : 0,
                     R.running ? R.last : 0, vm ? "vm" : "hud", a_text);
    }

    void Event(const char* a_what, const std::string& a_kv) {
        logger::info("PCWTEST EVENT run={} step={:02}/{:02} what={}{}{}", R.no, R.step, R.last, a_what, a_kv.empty() ? "" : " ", a_kv);
    }

    void ReadFaults(const RigWorld::SeqCounters& a_c, Faults& a_f) {
        std::uint32_t workers = 0;
        std::uint64_t worlds = 0, steps = 0;
        PpbBreast::PrivateWorld::ReadFaultCounters(workers, worlds, steps);
        a_f.v[0] = a_c.abandoned;
        a_f.v[1] = a_c.refused;
        a_f.v[2] = a_c.laneBroken;
        a_f.v[3] = a_c.wrongThread;
        a_f.v[4] = a_c.tenantRefusedCalls;
        a_f.v[5] = workers;
        a_f.v[6] = worlds;
        a_f.v[7] = steps;

        a_f.v[8] = a_c.holdRefused;
        a_f.v[9] = a_c.holdAbandoned;
        a_f.v[10] = a_c.holdReturnFailed;
    }

    char        Letter(char a_c) { return (a_c > 32 && a_c < 127) ? a_c : '?'; }
    std::string VersionText(std::uint32_t a_v) {
        return fmt::format("{}.{}.{}", (a_v >> 24) & 0xFFu, (a_v >> 16) & 0xFFu, (a_v >> 4) & 0xFFFu);
    }

    void ContactNewRun(bool a_has, std::uint32_t a_version, const StandLink::Setup& a_setup) {
        std::vector<Contact::Owed> owed = std::move(K.owed);
        K         = Contact{};
        K.owed    = std::move(owed);
        K.has     = a_has;
        K.version = a_version;
        K.setup   = a_setup;
    }
    void ContactPickLine(int a_step, const char* a_name, const StandLink::Pair& a_p) {
        const char* wn = a_p.walkerName;
        const char* wh = a_p.walkerHow;
        const char* tn = a_p.targetName;
        const char* th = a_p.targetHow;
        logger::info("PCWTEST CONTACT PICK run={} step={:02}/{:02} name={} walker={:08X} '{}' how=\"{}\" target={:08X} '{}' how=\"{}\" apart_u={:.0f} "
                     "walker_to_player_u={:.0f} target_to_player_u={:.0f} candidates={}", R.no, a_step, R.last, a_name, a_p.walker, wn, wh, a_p.target, tn, th,
                     a_p.apartU, a_p.walkerToPlayerU, a_p.targetToPlayerU, a_p.candidates);
    }

    void ContactSend(int a_leg, const StandLink::Line& a_line, Clock::time_point a_now) {
        Contact::Line& l = K.now.leg[a_leg];
        l        = Contact::Line{};
        l.ticket = StandLink::Post(a_line);
        l.sentS  = R.clock;
        ++K.now.lines;
        ++K.lines;
        logger::info("PCWTEST CONTACT REQUEST run={} step={:02}/{:02} name={} t_s={:.1f} leg={} ticket={} line=[who={:08X} where={:08X} dist_cm={:g} "
                     "facing={:g} orient={:g} pose={:g} hold_s={:g} close={:g}]", R.no, R.step, R.last, Cur().name, Sec(R.t0, a_now), kLegName[a_leg], l.ticket,
                     a_line.who, a_line.where, a_line.distCm, a_line.facing, a_line.orient, a_line.pose, a_line.holdS, a_line.close);
    }

    void ContactRelease(Clock::time_point a_now) {
        Contact::Now& n = K.now;
        if (n.released) return;
        n.released = true;
        ContactSend(kLegRelWalker, StandLink::Line{ n.pair.walker, 0u, 0.f, 0.f, 0.f, 0.f, 0.f, 0.f }, a_now);
        ContactSend(kLegRelTarget, StandLink::Line{ n.pair.target, 0u, 0.f, 0.f, 0.f, 0.f, 0.f, 0.f }, a_now);
    }
    double ContactStayS() {
        const Contact::Now& n  = K.now;
        const bool          in = n.phase == Phase::StayFront || n.phase == Phase::StayBack;
        return n.stayS + (in ? R.clock - n.stayT0 : 0.0);
    }
    std::string ContactStopText() {
        const Contact::Now& n = K.now;
        return n.stopHas ? fmt::format("{} {}", n.stopLetter, n.stopDetail) : std::string("no pair");
    }
    void ContactEndLine(const char* a_result, const std::string& a_why) {
        const Contact::Now& n = K.now;
        auto leg = [&n](int a_i) {
            const Contact::Line& l = n.leg[a_i];
            return l.answered ? fmt::format("{}{}/{:.0f}cm/{:.1f}s", Letter(l.letter), l.detail, l.distCm, l.tookS) : std::string("-");
        };
        auto rel = [&n](int a_i) {
            const Contact::Line& l = n.leg[a_i];
            return l.answered ? fmt::format("{}{}", Letter(l.letter), l.detail) : std::string("-");
        };
        logger::info("PCWTEST CONTACT END run={} step={:02}/{:02} name={} result={} why=\"{}\" hold={} front={} back={} release={}/{} close_s={:.1f} "
                     "stay_s={:.1f} anim_sent={} anim_taken={} lines={} answers={}", R.no, R.step, R.last, Cur().name, a_result, a_why, leg(kLegHold),
                     leg(kLegFront), leg(kLegBack), rel(kLegRelWalker), rel(kLegRelTarget), n.closeS, ContactStayS(), n.animSent, n.animTaken, n.lines,
                     n.answers);
    }

    void ContactClose(bool a_owed) {
        Contact::Now& n = K.now;
        if (a_owed) {
            for (int i = 0; i < kLegs; ++i)
                if (n.leg[i].ticket && !n.leg[i].answered) K.owed.push_back({ n.leg[i].ticket, R.no, i });
            for (const Contact::Sent& s : n.animOpen) K.owed.push_back({ s.ticket, R.no, static_cast<int>(kLegAnim) });
        }
        n.animOpen.clear();
        n.live = false;
    }

    void ContactStart(Clock::time_point a_now) {
        K.now = Contact::Now{};
        Contact::Now& n = K.now;
        n.live = true;
        ++K.contacts;
        char why[256] = "";
        if (!StandLink::Pick(K.setup, n.pair, why, sizeof(why))) {
            n.stopped = n.over = true;
            n.why     = std::string("no pair: ") + why;
            ++K.stopped;
            ContactEndLine("stopped", n.why);
            return;
        }
        ContactPickLine(R.step, Cur().name, n.pair);

        ContactSend(kLegHold, StandLink::Line{ n.pair.target, n.pair.target, 0.f, 0.f, 0.f, 0.f, Cur().holdS, 0.f }, a_now);
        n.phase = Phase::Hold;
    }

    void ContactAnim(const char* a_event, bool a_end, const char* a_side, Clock::time_point a_now) {
        Contact::Now& n = K.now;
        if (!a_event || !*a_event) return;
        const std::uint32_t ticket = StandLink::Anim(n.pair.walker, a_event);
        n.animOpen.push_back({ ticket, a_end });
        ++n.animSent;
        ++n.animSide;
        if (!a_end) n.animAt = R.clock;
        logger::info("PCWTEST CONTACT ANIM run={} step={:02}/{:02} name={} t_s={:.1f} side={} n={} ticket={} who={:08X} event={}", R.no, R.step, R.last,
                     Cur().name, Sec(R.t0, a_now), a_side, n.animSide, ticket, n.pair.walker, Token(a_event));
    }

    void ContactStayBegin(Phase a_stay, Clock::time_point a_now) {
        Contact::Now& n = K.now;
        n.phase    = a_stay;
        n.stayT0   = R.clock;
        n.stayEnd  = R.clock + static_cast<double>(Cur().argS);
        n.animSide = 0;
        ContactAnim(K.setup.anim, false, a_stay == Phase::StayBack ? "back" : "front", a_now);
    }

    bool ContactStayTick(Clock::time_point a_now) {
        Contact::Now& n    = K.now;
        const char*   side = n.phase == Phase::StayBack ? "back" : "front";
        if (R.clock >= n.stayEnd) {
            n.stayS += R.clock - n.stayT0;
            ContactAnim(K.setup.animEnd, true, side, a_now);
            return true;
        }
        if (K.setup.animEveryS > 0.f && R.clock - n.animAt >= static_cast<double>(K.setup.animEveryS) && n.stayEnd - R.clock >= kAnimLeftS)
            ContactAnim(K.setup.anim, false, side, a_now);
        return false;
    }

    void ContactStop(int a_leg, Clock::time_point a_now) {
        Contact::Now&        n = K.now;
        const Contact::Line& l = n.leg[a_leg];
        n.stopped    = true;
        n.stopHas    = true;
        n.stopLetter = Letter(l.letter);
        n.stopDetail = l.detail;
        n.why        = fmt::format("{}: {} {}", kLegName[a_leg], n.stopLetter, n.stopDetail);
        ContactRelease(a_now);
        n.phase = Phase::Release;
    }

    void ContactRun(Clock::time_point a_now) {
        Contact::Now& n = K.now;
        if (!n.live || n.over) return;
        const double dt = R.clock - n.lastClock;
        n.lastClock = R.clock;
        float apart = -1.f, wp = -1.f, tp = -1.f;
        if (StandLink::Apart(n.pair.walker, n.pair.target, apart, wp, tp) && apart <= kContactCloseU) n.closeS += dt;
        const float dist  = K.setup.distCm, pose = static_cast<float>(K.setup.pose);
        const float holdS = Cur().argS + kWalkerHoldS;
        switch (n.phase) {
        case Phase::Hold:
            if (!n.leg[kLegHold].answered) break;
            if (n.leg[kLegHold].letter != 'C') { ContactStop(kLegHold, a_now); break; }

            ContactSend(kLegFront, StandLink::Line{ n.pair.walker, n.pair.target, dist, 12.f, 12.f, pose, holdS, 1.f }, a_now);
            n.phase = Phase::Front;
            break;
        case Phase::Front:
            if (!n.leg[kLegFront].answered) break;
            if (n.leg[kLegFront].letter != 'C') { ContactStop(kLegFront, a_now); break; }
            ContactStayBegin(Phase::StayFront, a_now);
            break;
        case Phase::StayFront:
            if (!ContactStayTick(a_now)) break;

            ContactSend(kLegBack, StandLink::Line{ n.pair.walker, n.pair.target, dist, 6.f, 12.f, pose, holdS, 1.f }, a_now);
            n.phase = Phase::Back;
            break;
        case Phase::Back:
            if (!n.leg[kLegBack].answered) break;
            if (n.leg[kLegBack].letter != 'C') { ContactStop(kLegBack, a_now); break; }
            ContactStayBegin(Phase::StayBack, a_now);
            break;
        case Phase::StayBack:
            if (!ContactStayTick(a_now)) break;
            ContactRelease(a_now);
            n.phase = Phase::Release;
            break;
        case Phase::Release:
            if (!n.leg[kLegRelWalker].answered || !n.leg[kLegRelTarget].answered) break;
            n.over     = true;
            n.finished = !n.stopped;
            if (n.finished) ++K.finished;
            else ++K.stopped;
            ContactEndLine(n.finished ? "finished" : "stopped", n.finished ? std::string("-") : n.why);
            break;
        }
    }

    void ContactNear(Clock::time_point a_now) {
        const Contact::Now& n = K.now;
        float apart = -1.f, wp = -1.f, tp = -1.f;
        if (!StandLink::Apart(n.pair.walker, n.pair.target, apart, wp, tp)) apart = wp = tp = -1.f;
        logger::info("PCWTEST CONTACT NEAR run={} step={:02}/{:02} name={} t_s={:.1f} phase={} apart_u={:.0f} walker_to_player_u={:.0f} "
                     "target_to_player_u={:.0f}", R.no, R.step, R.last, Cur().name, Sec(R.t0, a_now), kPhaseName[static_cast<int>(n.phase)], apart, wp, tp);
    }

    void ContactAnswers(Clock::time_point a_now) {
        StandLink::Answer a{};
        while (StandLink::Poll(a)) {
            Contact::Now& n    = K.now;
            bool          mine = false;
            if (n.live && a.kind == 0) {
                for (int i = 0; i < kLegs && !mine; ++i) {
                    Contact::Line& l = n.leg[i];
                    if (!l.ticket || l.ticket != a.ticket || l.answered) continue;
                    mine       = true;
                    l.answered = true;
                    l.letter   = a.letter;
                    l.detail   = a.detail;
                    l.distCm   = a.distCm;
                    l.tookS    = R.clock - l.sentS;
                    ++n.answers;
                    ++K.answers;
                    float apart = -1.f, wp = -1.f, tp = -1.f;
                    if (!StandLink::Apart(n.pair.walker, n.pair.target, apart, wp, tp)) apart = -1.f;
                    logger::info("PCWTEST CONTACT RESULT run={} step={:02}/{:02} name={} t_s={:.1f} leg={} ticket={} took_s={:.1f} letter={} detail={} "
                                 "line=[who={:08X} where={:08X} dist_cm={:.0f} facing={:.1f} orient={:.1f}] apart_u={:.0f}", R.no, R.step, R.last, Cur().name,
                                 Sec(R.t0, a_now), kLegName[i], a.ticket, l.tookS, Letter(a.letter), a.detail, a.who, a.where, a.distCm, a.facing, a.orient,
                                 apart);
                }
            } else if (n.live) {
                for (std::size_t i = 0; i < n.animOpen.size() && !mine; ++i) {
                    if (n.animOpen[i].ticket != a.ticket) continue;
                    mine = true;
                    const bool end = n.animOpen[i].end;
                    n.animOpen.erase(n.animOpen.begin() + static_cast<std::ptrdiff_t>(i));
                    if (a.detail == 1) ++n.animTaken;
                    logger::info("PCWTEST CONTACT ANIMRESULT run={} step={:02}/{:02} name={} t_s={:.1f} ticket={} event={} accepted={}", R.no, R.step, R.last,
                                 Cur().name, Sec(R.t0, a_now), a.ticket, Token(end ? K.setup.animEnd : K.setup.anim), a.detail);
                }
            }
            if (mine) continue;
            int           leg = -1;
            std::uint32_t run = R.no;
            for (std::size_t i = 0; i < K.owed.size(); ++i) {
                if (K.owed[i].ticket != a.ticket) continue;
                leg = K.owed[i].leg;
                run = K.owed[i].run;
                K.owed.erase(K.owed.begin() + static_cast<std::ptrdiff_t>(i));
                break;
            }
            if (a.kind == 0 && leg >= 0 && R.running && run == R.no) ++K.answers;
            logger::info("PCWTEST CONTACT LATE run={} ticket={} leg={} letter={} detail={}", run, a.ticket, leg >= 0 ? kLegName[leg] : "unknown",
                         a.kind == 0 ? Letter(a.letter) : '-', a.detail);
        }
    }

    void ContactLeave(const char* a_by, Clock::time_point a_now) {
        Contact::Now& n = K.now;
        if (!n.live) return;
        if (!n.over) {
            ContactRelease(a_now);
            const bool  fb  = std::strcmp(a_by, "fallback") == 0;
            std::string why = fb ? fmt::format("the step's fall-back time ({:.0f} s) passed", Cur().holdS) : std::string("pcwnext");
            if (n.stopped) why += fmt::format(" - after it was stopped ({})", n.why);
            ContactEndLine(fb ? "fallback" : "next", why);
        }
        ContactClose(true);
    }

    void ContactAtFinish(bool a_fault, const char* a_why, Clock::time_point a_now) {
        if (!K.has) return;
        Contact::Now& n     = K.now;
        const bool    named = a_why && (std::strstr(a_why, "load") || std::strstr(a_why, "new game"));
        const bool    load  = named || g_loadBegins.load(std::memory_order_relaxed) != R.loadBeginsSeen ||
                              g_newGames.load(std::memory_order_relaxed) != R.newGamesSeen;
        if (n.live) {
            if (!n.over) {
                if (!load) ContactRelease(a_now);
                std::string why = a_why ? a_why : (a_fault ? "a fault (PCWTEST FAULT)" : "the script ended");
                if (load && !named) why += " - a game load had begun: no line is sent";
                ContactEndLine("aborted", why);
            }
            ContactClose(!load);
        }
        if (load) K.owed.clear();
        logger::info("PCWTEST CONTACT LEFT run={} contacts={} finished={} stopped={} lines={} answers={} unanswered={}", R.no, K.contacts, K.finished,
                     K.stopped, K.lines, K.answers, K.lines - K.answers);
    }

    struct Seat {
        bool          loaded{ false };
        int           sit{ -1 };
        std::uint32_t furn{ 0 };
        std::string   name, furnName;
    };
    Seat ReadSeat(RE::Actor* a_a) {
        Seat s;
        if (!a_a || !a_a->Get3D(false)) return s;
        s.loaded       = true;
        const char* nm = a_a->GetDisplayFullName();
        s.name         = nm ? nm : "";
        if (const auto* st = a_a->AsActorState()) s.sit = static_cast<int>(st->GetSitSleepState());
        if (auto fr = a_a->GetOccupiedFurniture().get(); fr) {
            s.furn          = fr->GetFormID();
            const char* fnm = fr->GetName();
            s.furnName      = (fnm && *fnm) ? fnm : "";
        }
        return s;
    }
    Seat ReadSeatId(std::uint32_t a_id) { return ReadSeat(a_id ? RE::TESForm::LookupByID<RE::Actor>(a_id) : nullptr); }

    void SeatedNow(std::vector<std::pair<std::uint32_t, float>>& a_out) {
        a_out.clear();
        auto* pl = RE::ProcessLists::GetSingleton();
        auto* pc = RE::PlayerCharacter::GetSingleton();
        if (!pl || !pc) return;
        const RE::NiPoint3 me = pc->GetPosition();
        for (auto& h : pl->highActorHandles) {
            auto  ap = h.get();
            auto* a  = ap.get();
            if (!a || a->IsPlayerRef() || !a->Get3D(false)) continue;
            const auto* st = a->AsActorState();
            if (!st || static_cast<int>(st->GetSitSleepState()) != 3) continue;
            const RE::NiPoint3 p  = a->GetPosition();
            const float        dx = p.x - me.x, dy = p.y - me.y;
            const float        d  = std::sqrt(dx * dx + dy * dy);
            a_out.push_back({ a->GetFormID(), std::isfinite(d) ? d : 3.0e38f });
        }
    }

    void SubjectLatch(RE::Actor* a_a, const char* a_by, Clock::time_point a_now) {
        const Seat s = ReadSeat(a_a);
        R.subjHave   = true;
        R.subjReady  = true;
        R.subjLeft   = false;
        R.subjId     = a_a->GetFormID();
        R.subjFurn   = s.furn;
        R.subjName   = s.name;
        std::string hf;
        ArmIK::TurnMirrorHfOn(R.subjId, &hf);
        logger::info("PCWTEST SUBJECT run={} step={:02}/{:02} name={} t_s={:.1f} id={:08X} who='{}' sit={} furn={:08X} '{}' hf={} by={}", R.no, R.step, R.last,
                     Cur().name, Sec(R.t0, a_now), R.subjId, s.name, s.sit, s.furn, s.furnName, hf, a_by);
        Hud(fmt::format("PCW {}/{}: Subject: {}, seated", R.step, R.last, s.name.empty() ? std::string("?") : s.name));
    }

    void SubjectTick(bool a_slow, Clock::time_point a_now) {
        if (R.subjHave) return;

        if (R.prevId) {
            const Seat ps = ReadSeatId(R.prevId);
            if (!ps.loaded || ps.sit != 3 || ps.furn != R.prevFurn) {
                logger::info("PCWTEST SUBJECT FREE run={} step={:02}/{:02} name={} id={:08X} who='{}' sit={} furn={:08X} why=\"she left the seat the step before latched "
                             "(latched {:08X}) - her next sit is a new one, same chair or not\"", R.no, R.step, R.last, Cur().name, R.prevId, ps.name, ps.sit, ps.furn,
                             R.prevFurn);
                R.prevId   = 0u;
                R.prevFurn = 0u;
            }
        }
        const auto ref = RE::Console::GetSelectedRef();
        RE::Actor* sel = ref ? ref->As<RE::Actor>() : nullptr;
        if (sel && sel->IsPlayerRef()) sel = nullptr;
        if (sel) {
            const Seat s = ReadSeat(sel);
            if (!s.loaded || s.sit != 3) return;
            if (sel->GetFormID() == R.prevId && s.furn == R.prevFurn) {
                if (!R.oldSeatSaid) {
                    R.oldSeatSaid = true;
                    logger::info("PCWTEST SUBJECT WAIT run={} step={:02}/{:02} name={} id={:08X} who='{}' furn={:08X} '{}' why=\"she still sits in the seat the "
                                 "step before latched - waiting for a new seat\"", R.no, R.step, R.last, Cur().name, sel->GetFormID(), s.name, s.furn, s.furnName);
                }
                return;
            }
            SubjectLatch(sel, "prid", a_now);
            return;
        }
        if (!a_slow) return;
        std::vector<std::pair<std::uint32_t, float>> now;
        SeatedNow(now);
        if (!R.seat0Have) {
            R.seat0Have = true;
            R.seat0.clear();
            for (const auto& p : now) R.seat0.push_back(p.first);
            return;
        }
        std::uint32_t best  = 0;
        float         bestD = 0.f;
        for (const auto& p : now) {
            bool was = false;
            for (const std::uint32_t w : R.seat0) was = was || w == p.first;
            if (was) continue;
            if (!best || p.second < bestD) {
                best  = p.first;
                bestD = p.second;
            }
        }
        if (best)
            if (auto* a = RE::TESForm::LookupByID<RE::Actor>(best)) SubjectLatch(a, "nearest_new_sitter", a_now);
    }

    int SeatNeed(std::uint8_t a_need, std::string& a_why, std::string& a_met) {
        if (!R.subjHave) {
            a_why = "no subject latched (the last sit_subject step ended without one)";
            return 1;
        }
        const Seat        s   = ReadSeatId(R.subjId);
        const std::string who = fmt::format("subject {:08X} '{}'", R.subjId, s.loaded ? s.name : R.subjName);
        if (!s.loaded) {
            a_why = who + " is not loaded";
            return 1;
        }
        if (s.sit != 3) {
            a_why = who + fmt::format(" not seated in her latched seat (sit {})", s.sit);
            return 1;
        }
        if (s.furn != R.subjFurn) {
            a_why = who + fmt::format(" sits in another seat (furn {:08X}, latched {:08X})", s.furn, R.subjFurn);
            return 1;
        }
        std::string hf;
        const bool  on = ArmIK::TurnMirrorHfOn(R.subjId, &hf);
        if (a_need == kNeedSeatedHf && !on) {
            a_why = who + " - Heels Fix's correction is not on her (hf=" + hf + ")";
            return 2;
        }
        a_met = fmt::format("subject={:08X} '{}' sit=3 furn={:08X} '{}' hf={}", R.subjId, s.name, s.furn, s.furnName, hf);
        return 0;
    }

    enum Result { kFinished, kAborted, kFault };

    std::string AbResult(Result a_result) {
        if (a_result == kFault) return "pcwab stopped by PPB - everything is back. Please send PPB.log";
        if (a_result != kFinished) return "pcwab stopped - everything is back as before";
        const AbWin& a = g_ab[1];
        const AbWin& b = g_ab[3];
        const AbWin& c = g_ab[5];
        if (!a.have || !b.have || !c.have) {
            logger::info("PCWAB RESULT run={} INCOMPLETE - a window was not measured (on1 {} / off {} / on2 {})", R.no, a.have ? 1 : 0, b.have ? 1 : 0,
                         c.have ? 1 : 0);
            return "pcwab done - see PPB.log";
        }
        const double on = 0.5 * (a.avg + c.avg), gain = b.avg - on, drift = c.avg - a.avg;
        const double onP90 = 0.5 * (a.p90 + c.p90);
        const bool   carried = a.inPcw + c.inPcw > 0 || a.worlds + c.worlds > 0;
        logger::info("PCWAB RESULT run={} on1_ms={:.2f} off_ms={:.2f} on2_ms={:.2f} on_ms={:.2f} gain_ms={:.2f} drift_ms={:.2f} | p90_ms on1={:.2f} "
                     "off={:.2f} on2={:.2f} gain={:.2f} | fps_avg on={:.1f} off={:.1f} | frames {} / {} / {} | at each window's end (on1 / off / on2): "
                     "Havok breasts in a PCW {} / {} / {}, in a private world of their own {} / {} / {}, in the game's world {} / {} / {}; rig worlds "
                     "(a rig plugin's) {} / {} / {}; worlds held for a breast {} / {} / {} | {}",
                     R.no, a.avg, b.avg, c.avg, on, gain, drift, a.p90, b.p90, c.p90, b.p90 - onP90, on > 0.0 ? 1000.0 / on : 0.0,
                     b.avg > 0.0 ? 1000.0 / b.avg : 0.0, a.frames, b.frames, c.frames, a.inPcw, b.inPcw, c.inPcw, a.own, b.own, c.own, a.game, b.game,
                     c.game, a.worlds, b.worlds, c.worlds, a.holds, b.holds, c.holds,
                     carried ? "the PCW carried something: gain_ms is what it saved on this CPU (below 0: what it cost)"
                             : "NOTHING was in a PCW here (no Havok breast built near, no rig plugin's rig) - the windows compare the same state");
        return carried ? fmt::format("pcwab done: PCW on {:.1f} ms, off {:.1f} ms per frame - see PPB.log", on, b.avg)
                       : std::string("pcwab done: nothing was in a PCW here - see PPB.log");
    }

    std::string St1Result(Result a_result) {
        if (a_result != kFinished) return "st1 stopped - everything is back as before";
        int         off = 0, frozen = 0, standing = 0;
        double      maxMs = 0.0;
        std::string list;
        constexpr int kN = PcwRule::kBreakHang;
        for (int i = 1; i <= kN + 1; ++i) {
            const St1End& e = g_st1[i];
            const int     b = i <= kN ? i : 0;

            const bool fresh = e.have && !e.last.running && e.last.brk == b && e.last.no == g_st1[i - 1].last.no + 1;
            const bool right = fresh && PcwRule::BreakRight(b, e.last.reason, e.last.miss) && e.last.open == (b == 0) && (b ? e.last.worlds == 0 : true);
            if (b) off += right ? 1 : 0;
            frozen += e.stalls;
            if (b) standing += e.last.worlds;
            maxMs = (std::max)(maxMs, e.maxMs);
            list += fmt::format("{}{} {}: {} ({}, off numbers 0x{:X}, {} private world(s))", i > 1 ? " | " : "", i, Scr().steps[i].name, right ? "RIGHT" : "WRONG",
                                !fresh ? "no answer of its own" : PcwRule::ReasonName(e.last.reason), e.last.miss, e.last.worlds);
        }
        const St1End& p    = g_st1[kN + 1];
        const bool    on   = p.have && !p.last.running && p.last.brk == 0 && p.last.no == g_st1[kN].last.no + 1 && p.last.reason == PcwRule::kPassed && p.last.open;
        const int     lost = static_cast<int>(p.workersLost - g_st1[0].workersLost);
        const bool    all  = off == kN && on && frozen == 0 && lost == 1 && standing == 0 && p.last.worlds > 0;
        logger::info("ST1 RESULT run={} {} | off with the right reason {} of 9 | on without a fault {} of 1 | freezes {} (longest frame {:.0f} ms) | worker threads lost {} (1 = step 9's own) | private worlds while off {}, "
                     "back after it {} | {}",
                     R.no, all ? "PASS" : "FAIL", off, on ? 1 : 0, frozen, maxMs, lost, standing, p.last.worlds, list);
        return fmt::format("st1 {}: {} of 9 off, {} of 1 on - see PPB.log", all ? "PASS" : "FAIL", off, on ? 1 : 0);
    }

    std::string Chk1Result(Result a_result) {
        if (a_result != kFinished) return "chk1 stopped - everything is back as before";
        const PpbCheck::Last l      = PpbCheck::LastRun();
        const int            screen = l.screens - l.screens0, lists = l.lists - l.lists0, touches = l.touches - l.touches0;
        const bool           clean = l.cleanNeeded == 0, fake = l.fakeNeeded == 1 && screen == 1;
        logger::info("CHK1 RESULT run={} {} | the look without a fault: {} needed thing(s) missing (-1 = no look), {} part(s) off | the made-up fault: {} needed, {} line(s) on screen | ppbcheck list(s) with a person {} | "
                     "touches said on screen {}", R.no, clean && fake && lists > 0 && touches > 0 ? "PASS" : (clean && fake ? "NOT SEEN" : "FAIL"), l.cleanNeeded, l.cleanParts, l.fakeNeeded, screen, lists, touches);
        return !clean ? "chk1 FAIL: something PPB needs is missing - see PPB.log" : !fake ? "chk1 FAIL: the made-up fault was not shown - see PPB.log"
             : lists <= 0 ? "chk1 NOT SEEN: ppbcheck was not typed" : touches <= 0 ? "chk1 NOT SEEN: PPB felt no touch" : "chk1 PASS: line, list and touch all right";
    }

    std::string V9Result(Result a_result) {
        if (a_result != kFinished) return std::string();
        const int n = Scr().count - 1;
        auto      p = [](int a, int b, auto f) { return static_cast<std::uint64_t>(g_v9[b].p.*f - g_v9[a].p.*f); };
        auto      t = [](int a, int b, auto f) { return static_cast<std::uint64_t>(g_v9[b].t.*f - g_v9[a].t.*f); };
        using P = RigWorldTest::PostProof;
        using O = RigWorld::PostTotals;
        const std::uint64_t stepped = p(0, n, &P::stepped), once = p(0, n, &P::once), calls = p(0, n, &P::calls), ppb = t(0, n, &O::calls), put = p(0, n, &P::put);
        const std::uint64_t wrong = p(0, n, &P::never) + p(0, n, &P::more) + p(0, n, &P::extra) + p(0, n, &P::toldBad) + p(0, n, &P::off) + p(0, n, &P::mode) + p(0, n, &P::main) + p(0, n, &P::putOff) +
                                    t(0, n, &O::missed) + t(0, n, &O::twice) + t(0, n, &O::lost);
        const bool live = g_v9[n].p.answer == 2u;
        const bool alone = g_v9[1].t.bound == 1u;
        const bool all  = live && stepped > 0 && once == stepped && wrong == 0 && put > 0 && p(0, n, &P::bodies) > put && (alone ? ppb == calls : ppb > calls);

        const bool walk = p(6, 9, &P::shifted) > 0, door = p(7, 9, &P::carried) + p(7, 9, &P::ended) > 0, back = p(4, 6, &P::stepped) > 0;
        std::string miss = walk ? "" : "walk";
        if (!door) miss += miss.empty() ? "door" : ", door";
        if (!back) miss += miss.empty() ? "PCW back on" : ", PCW back on";
        std::string list;
        for (int i = 1; i <= n; ++i)
            list += fmt::format("{}{}: {} of {} (bodies {}, shifted {}, carried {}, ended {})", i > 1 ? " | " : "", Scr().steps[i].name, p(i - 1, i, &P::once), p(i - 1, i, &P::stepped),
                                p(i - 1, i, &P::bodies), p(i - 1, i, &P::shifted), p(i - 1, i, &P::carried), p(i - 1, i, &P::ended));
        logger::info("V9A RESULT run={} {}{} | slot 23 answered {} (2 = LIVE) | world-frames stepped {}, called once {}, never {}, more than once {}, called without a step {}, behind a world's end {} | told as its "
                     "window {}, not {} | THE TEST passed {}, not {} (re-base {}, carry {}) | bodies compared {}, NOT where it left them {} (re-base: at most {:.4f} mm) | put there {}, not found so {} | other "
                     "floating-point mode {}, on the main thread {} | PPB's own count: {} call(s) (the tenant's {}), missed {}, twice {}, lost {}, avg {:.1f} us max {:.1f} us per world | refused substeps {} | per step, "
                     "called once of stepped: {}",
                     R.no, all ? "PASS" : "FAIL", all && !miss.empty() ? fmt::format(" (NOT SEEN: {})", miss) : std::string(), g_v9[n].p.answer, stepped, once, p(0, n, &P::never), p(0, n, &P::more), p(0, n, &P::extra),
                     p(0, n, &P::ended), p(0, n, &P::told), p(0, n, &P::toldBad), p(0, n, &P::usable), p(0, n, &P::notUsable), p(0, n, &P::shifted), p(0, n, &P::carried), p(0, n, &P::bodies), p(0, n, &P::off),
                     g_v9[n].p.shiftMm, put, p(0, n, &P::putOff), p(0, n, &P::mode), p(0, n, &P::main), ppb, calls, t(0, n, &O::missed), t(0, n, &O::twice), t(0, n, &O::lost),
                     t(0, n, &O::worlds) ? (g_v9[n].t.us - g_v9[0].t.us) / static_cast<double>(t(0, n, &O::worlds)) : 0.0, g_v9[n].t.usMax, p(0, n, &P::refused), list);
        return !all ? std::string("v9a FAIL - see PPB.log") : miss.empty() ? fmt::format("v9a PASS: {} of {} right - see PPB.log", once, stepped) : fmt::format("v9a PASS, not seen: {} - see PPB.log", miss);
    }

    std::string Furn1Result(Result a_result) {
        if (a_result != kFinished) return std::string();
        int right = 0, fault = 0, bad = 0;
        std::string oldWord;
        for (int i = 1; i <= 3; ++i) {
            const auto& a = g_furn1[i - 1].t;
            const auto& b = g_furn1[i].t;
            const std::uint32_t pts = b.points - a.points, found = b.found - a.found, back = b.back - a.back, toi = b.toi - a.toi, wish = b.wish - a.wish, belt = b.belt - a.belt;
            const int   word = SolidRule::WordOf(b.touch, b.deep, b.thru);
            const bool  was  = wish > 0u || found > 0u;
            if (i != 2) { fault += was ? 1 : 0; right += was && word == SolidRule::kSolid ? 1 : 0; bad += word == SolidRule::kNotSolid ? 1 : 0; }
            else oldWord = std::string(SolidRule::WordText(word)) + (was ? "" : " (the fault was not there)");
            logger::info("FURN1 RESULT run={} step '{}' (hsFurnSolid {}): {} - {} contact point(s) of yours that do not pass | off-marks found {} (fast-motion stops {}), put back {} | the game's rule wanted {} of them off{} | "
                         "your shaft's line went through {} time(s), deeper than half a unit in {} of {} touched frame(s) | the rule stood on {} of her {} bodies at most (in {} of {} frames), {} keyframed | found off by "
                         "SOMEBODY ELSE: {} | she was on furniture in {} frame(s) | the guard's belt refused {}",
                         R.no, Scr().steps[i].name, i == 2 ? 0 : 1, SolidRule::WordText(word), pts, found, toi, back, wish, b.hook > 0 ? "" : " (NOT WATCHED: see HSHL FURN INSTALL)", b.thru, b.deep, b.touch, b.rule, b.bodies,
                         b.ruleFrames, b.frames, b.keyed, b.none, b.seated, belt);
        }
        const bool pass = fault > 0 && right == fault && bad == 0;
        logger::info("FURN1 RESULT run={} {} | the new rule: the fault was there in {} of 2 steps, solid in {} of those, NOT solid in {} | the old rule: {}", R.no, bad ? "FAIL" : (pass ? "PASS" : (fault ? "NOT CLEAR" : "NOT SEEN: nothing is proven")),
                     fault, right, bad, oldWord);
        return bad ? std::string("furn1 FAIL: she was not solid - see PPB.log") : pass ? fmt::format("furn1 PASS: solid {} of {} - see PPB.log", right, fault)
             : fault ? std::string("furn1 NOT CLEAR - see PPB.log") : std::string("furn1: the fault was not there this time - see PPB.log");
    }

    std::string Set1Result(Result a_result) {
        if (a_result != kFinished) return std::string();
        const Set1End& own = g_set1[0];
        bool           in[5]{};
        int            bad = 0, open = 0;
        for (int i = 1; i <= 4; ++i) {
            const Set1End& a = g_set1[i - 1];
            const Set1End& b = g_set1[i];
            in[i] = b.have && own.have &&
                    (i == 1 ? b.strokes == 3.f : i == 2 ? b.strokes == 0.f && b.deep == 0.f : b.strokes == own.strokes && b.deep == own.deep) && (i == 3 ? !b.pushWalk : b.pushWalk == own.pushWalk);
            const std::uint32_t touch = b.touch - a.touch, clit = b.clit - a.clit, sq = b.squirt - a.squirt, walk = b.walk - a.walk, told = b.told - a.told;
            const bool          wrong = !in[i] || (i == 2 && (sq > 0u || told > 0u)) || (i == 3 && walk > 0u);
            const bool          seen  = i == 1 ? clit > 0u && sq > 0u : i == 2 ? clit > 0u : i == 3 ? touch > 0u : walk > 0u || !own.pushWalk;
            bad += wrong ? 1 : 0;
            open += !wrong && !seen ? 1 : 0;
            logger::info("SET1 RESULT run={} step '{}' ({}): the value {} (a squirt after {:g} strokes / {:g} deep hits, stepping back {}) | told to other mods: {} touch event(s), {} of them on her clitoris | squirts "
                         "asked for: {}, PPB_Squirt told: {} | she stepped back {} time(s) | {}",
                         R.no, Scr().steps[i].name, i == 1 ? "iSquirtStrokes = 3" : i == 2 ? "iSquirtStrokes = 0, iSquirtDeepHits = 0" : i == 3 ? "bPush = 0" : "his own file", in[i] ? "ARRIVED" : "DID NOT ARRIVE",
                         b.strokes, b.deep, b.pushWalk ? "on" : "off", touch, clit, sq, told, walk, wrong ? "WRONG" : seen ? "right" : "NOT SEEN (nothing touched, no Squirt FX, or not enough strokes)");
        }
        logger::info("SET1 RESULT run={} {} | values that arrived {} of 4 | at 0 strokes the touch on her clitoris was {}", R.no, bad ? "FAIL" : open ? "NOT CLEAR" : "PASS", in[1] + in[2] + in[3] + in[4],
                     g_set1[2].clit > g_set1[1].clit ? "STILL TOLD to other mods" : "not seen");
        return bad ? std::string("set1 FAIL - see PPB.log") : open ? fmt::format("set1: {} step(s) not seen - see PPB.log", open) : std::string("set1 PASS - see PPB.log");
    }

    std::string MtpResult(Result a_result) {
        if (a_result == kFault) return "mtp1 stopped by PPB - everything is back. Please send PPB.log";
        if (a_result != kFinished) return "mtp1 stopped - everything is back as before";
        const AbWin& a   = g_ab[1];
        const AbWin& b   = g_ab[3];
        const AbWin& c   = g_ab[5];
        auto         own = [](int i, std::uint64_t& s, std::uint64_t& t) {
            s = t = 0;
            if (i < 1 || !g_mtEnd[i].have || !g_mtEnd[i - 1].have) return false;
            s = g_mtEnd[i].steps - g_mtEnd[i - 1].steps;
            t = g_mtEnd[i].thr - g_mtEnd[i - 1].thr;
            return true;
        };
        std::uint64_t s1 = 0, t1 = 0, s3 = 0, t3 = 0, s5 = 0, t5 = 0;
        const bool    k1 = own(1, s1, t1), k3 = own(3, s3, t3), k5 = own(5, s5, t5);
        if (!a.have || !b.have || !c.have) {
            logger::info("MTP1 RESULT run={} INCOMPLETE - a window was not measured (mton1 {} / mtoff {} / mton2 {})", R.no, a.have ? 1 : 0, b.have ? 1 : 0,
                         c.have ? 1 : 0);
            return "mtp1 done - see PPB.log";
        }
        const double on = 0.5 * (a.avg + c.avg), gain = b.avg - on, drift = c.avg - a.avg;
        const double onP90 = 0.5 * (a.p90 + c.p90);
        logger::info("MTP1 RESULT run={} thr_on1_ms={:.2f} thr_off_ms={:.2f} thr_on2_ms={:.2f} on_ms={:.2f} gain_ms={:.2f} drift_ms={:.2f} | p90_ms on1={:.2f} "
                     "off={:.2f} on2={:.2f} gain={:.2f} | fps_avg on={:.1f} off={:.1f} | frames {} / {} / {} | game Havok steps run on several threads "
                     "(MTP STEP) on1 {}/{} off {}/{} on2 {}/{}{} | at each window's end (on1 / off / on2): Havok breasts in a PCW {} / {} / {}, in a private "
                     "world of their own {} / {} / {}, in the game's world {} / {} / {}; rig worlds (a rig plugin's) {} / {} / {}; worlds held for a breast "
                     "{} / {} / {} | gain_ms = what Multithreaded Physics NG's threads saved per frame here with the PCW on (below 0: what they cost)",
                     R.no, a.avg, b.avg, c.avg, on, gain, drift, a.p90, b.p90, c.p90, b.p90 - onP90, on > 0.0 ? 1000.0 / on : 0.0,
                     b.avg > 0.0 ? 1000.0 / b.avg : 0.0, a.frames, b.frames, c.frames, t1, s1, t3, s3, t5, s5,
                     (k1 && k3 && k5) ? "" : " (a window's counts were not read)", a.inPcw, b.inPcw, c.inPcw, a.own, b.own, c.own, a.game, b.game, c.game,
                     a.worlds, b.worlds, c.worlds, a.holds, b.holds, c.holds);
        return fmt::format("mtp1 done: threads on {:.1f} ms, off {:.1f} ms - see PPB.log", on, b.avg);
    }

    std::string PwResult(Result a_result) {
        if (a_result == kFault) return "pwab stopped by PPB - everything is back. Please send PPB.log";
        if (a_result != kFinished) return "pwab stopped - everything is back as before";
        const PwWin* w[4] = { &g_pw[1], &g_pw[2], &g_pw[3], &g_pw[4] };
        if (!w[0]->have || !w[1]->have || !w[2]->have || !w[3]->have) {
            logger::info("PWAB RESULT run={} INCOMPLETE - a window was not measured (old1 {} / names {} / room {} / old2 {})", R.no, w[0]->have ? 1 : 0,
                         w[1]->have ? 1 : 0, w[2]->have ? 1 : 0, w[3]->have ? 1 : 0);
            return "pwab done - see PPB.log";
        }
        struct V { double fr, ppb, start, after, host, gath, gDec, gItems, wf, stand, copy, read, seat, floor, names, nameFloor, served, offered, unique,
                          handed, distinct, parRows, parDiff; };
        V v[4]{};
        for (int i = 0; i < 4; ++i) {
            const RigWorld::PwabTotals& a = w[i]->a;
            const RigWorld::PwabTotals& b = w[i]->b;
            const double fr  = static_cast<double>(b.frames - a.frames);
            const double f   = fr > 0.0 ? fr : 1.0;
            const double wf  = static_cast<double>(b.worldFrames - a.worldFrames);
            const double wd  = wf > 0.0 ? wf : 1.0;
            const double tpu = b.ticksPerUs;
            V& x        = v[i];
            x.fr        = fr;
            x.start     = (b.startUs - a.startUs) / f / 1000.0;
            x.after     = (b.afterUs - a.afterUs) / f / 1000.0;
            x.ppb       = x.start + x.after;
            x.host      = (b.hostUs - a.hostUs) / f / 1000.0;
            x.gath      = (b.gLockUs - a.gLockUs) / f / 1000.0;
            x.gDec      = (b.gDecodeUs - a.gDecodeUs) / f / 1000.0;
            x.gItems    = (b.gItemsUs - a.gItemsUs) / f / 1000.0;
            x.wf        = wf / f;
            x.stand     = ((b.offerUs - a.offerUs) + (b.copyUs - a.copyUs) + (b.classUs - a.classUs) + (b.tailUs - a.tailUs)) / wd;
            x.copy      = (b.copyUs - a.copyUs) / wd;
            x.read      = tpu > 0.0 ? static_cast<double>(b.copyReadTicks - a.copyReadTicks) / tpu / wd : 0.0;
            x.seat      = (b.roomSeatUs - a.roomSeatUs) / wd;
            x.floor     = (b.floorUs - a.floorUs) / wd;
            x.names     = static_cast<double>(b.namesByName - a.namesByName) / f;
            x.nameFloor = static_cast<double>(b.namesFloor - a.namesFloor) / f;
            x.served    = static_cast<double>(b.shareServed - a.shareServed) / f;
            x.offered   = static_cast<double>(b.offered - a.offered) / f;
            x.unique    = static_cast<double>(b.unique - a.unique) / f;
            x.handed    = static_cast<double>(b.handed - a.handed) / f;
            x.distinct  = static_cast<double>(b.roomUnique - a.roomUnique) / f;
            x.parRows   = static_cast<double>(b.shareParRows - a.shareParRows);
            x.parDiff   = static_cast<double>(b.shareParDiff - a.shareParDiff);
        }
        const double old = 0.5 * (v[0].ppb + v[3].ppb), fOld = 0.5 * (w[0]->avg + w[3]->avg);
        logger::info("PWAB RESULT run={} | PPB AFTER THE BREAST ms per frame (the start's delay + behind the start): old1={:.3f} names={:.3f} room={:.3f} "
                     "old2={:.3f} | gain names={:.3f} room={:.3f} (stage 1 alone = names - room {:.3f}) drift={:.3f} | FRAME ms avg old1={:.2f} "
                     "names={:.2f} room={:.2f} old2={:.2f} gain names={:.2f} room={:.2f} drift={:.2f} | p90 {:.2f} / {:.2f} / {:.2f} / {:.2f} | the "
                     "start's delay ms {:.3f} / {:.3f} / {:.3f} / {:.3f}, behind the start ms {:.3f} / {:.3f} / {:.3f} / {:.3f}, the host's own code ms "
                     "{:.3f} / {:.3f} / {:.3f} / {:.3f} | THE ROOM's gathers in the lock ms per frame {:.3f} / {:.3f} / {:.3f} / {:.3f} (the decode "
                     "{:.3f} / {:.3f} / {:.3f} / {:.3f}, the items {:.3f} / {:.3f} / {:.3f} / {:.3f}) | HER STAND-INS us per stepping world-frame "
                     "{:.1f} / {:.1f} / {:.1f} / {:.1f} (the copy code {:.1f} / {:.1f} / {:.1f} / {:.1f}, of it reading the sources {:.1f} / {:.1f} / "
                     "{:.1f} / {:.1f}), her room's seat {:.1f} / {:.1f} / {:.1f} / {:.1f}, her floor {:.1f} / {:.1f} / {:.1f} / {:.1f} | stepping PCWs "
                     "per frame {:.1f} / {:.1f} / {:.1f} / {:.1f} | NAME LOOK-UPS by name per frame: her stand-ins' {:.1f} / {:.1f} / {:.1f} / {:.1f}, "
                     "her floor's {:.1f} / {:.1f} / {:.1f} / {:.1f} | THE COPY CODE per frame (old1): {:.0f} offered, {:.0f} DISTINCT | THE ROOM per "
                     "frame (old1): {:.0f} handles handed, {:.0f} DISTINCT | the room share (room): {:.0f} rows served from the table per frame, PARITY "
                     "{:.0f} rows compared, DIFFERENCES {:.0f} | frames {} / {} / {} / {} | (old1 / names / room / old2)",
                     R.no, v[0].ppb, v[1].ppb, v[2].ppb, v[3].ppb, old - v[1].ppb, old - v[2].ppb, v[1].ppb - v[2].ppb, v[3].ppb - v[0].ppb,
                     w[0]->avg, w[1]->avg, w[2]->avg, w[3]->avg, fOld - w[1]->avg, fOld - w[2]->avg, w[3]->avg - w[0]->avg,
                     w[0]->p90, w[1]->p90, w[2]->p90, w[3]->p90,
                     v[0].start, v[1].start, v[2].start, v[3].start, v[0].after, v[1].after, v[2].after, v[3].after,
                     v[0].host, v[1].host, v[2].host, v[3].host,
                     v[0].gath, v[1].gath, v[2].gath, v[3].gath, v[0].gDec, v[1].gDec, v[2].gDec, v[3].gDec,
                     v[0].gItems, v[1].gItems, v[2].gItems, v[3].gItems,
                     v[0].stand, v[1].stand, v[2].stand, v[3].stand, v[0].copy, v[1].copy, v[2].copy, v[3].copy,
                     v[0].read, v[1].read, v[2].read, v[3].read, v[0].seat, v[1].seat, v[2].seat, v[3].seat,
                     v[0].floor, v[1].floor, v[2].floor, v[3].floor, v[0].wf, v[1].wf, v[2].wf, v[3].wf,
                     v[0].names, v[1].names, v[2].names, v[3].names, v[0].nameFloor, v[1].nameFloor, v[2].nameFloor, v[3].nameFloor,
                     v[0].offered, v[0].unique, v[0].handed, v[0].distinct, v[2].served, v[2].parRows, v[2].parDiff,
                     w[0]->frames, w[1]->frames, w[2]->frames, w[3]->frames);
        return fmt::format("pwab done: PPB code today {:.1f} ms, new {:.1f} ms - see PPB.log", old, v[2].ppb);
    }

    std::string PwResult2(Result a_result) {
        if (a_result == kFault) return "pwab2 stopped by PPB - everything is back. Please send PPB.log";
        if (a_result != kFinished) return "pwab2 stopped - everything is back as before";
        const PwWin* w[3] = { &g_pw[1], &g_pw[2], &g_pw[3] };
        if (!w[0]->have || !w[1]->have || !w[2]->have) {
            logger::info("PWAB2 RESULT run={} INCOMPLETE - a window was not measured (old1 {} / new {} / old2 {})", R.no, w[0]->have ? 1 : 0, w[1]->have ? 1 : 0,
                         w[2]->have ? 1 : 0);
            return "pwab2 done - see PPB.log";
        }
        struct V { double fr, ppb, wf, perPcw, stand, floor, names, nameFloor; };
        V v[3]{};
        for (int i = 0; i < 3; ++i) {
            const RigWorld::PwabTotals& a = w[i]->a;
            const RigWorld::PwabTotals& b = w[i]->b;
            const double fr  = static_cast<double>(b.frames - a.frames);
            const double f   = fr > 0.0 ? fr : 1.0;
            const double wf  = static_cast<double>(b.worldFrames - a.worldFrames);
            const double wd  = wf > 0.0 ? wf : 1.0;
            V& x        = v[i];
            x.fr        = fr;
            x.ppb       = ((b.startUs - a.startUs) + (b.afterUs - a.afterUs)) / f / 1000.0;
            x.wf        = wf / f;
            x.perPcw    = x.wf > 0.0 ? x.ppb * 1000.0 / x.wf : 0.0;
            x.stand     = ((b.offerUs - a.offerUs) + (b.copyUs - a.copyUs) + (b.classUs - a.classUs) + (b.tailUs - a.tailUs)) / wd;
            x.floor     = (b.floorUs - a.floorUs) / wd;
            x.names     = static_cast<double>(b.namesByName - a.namesByName) / f;
            x.nameFloor = static_cast<double>(b.namesFloor - a.namesFloor) / f;
        }
        const double oldPer = 0.5 * (v[0].perPcw + v[2].perPcw), oldMs = 0.5 * (v[0].ppb + v[2].ppb), fOld = 0.5 * (w[0]->avg + w[2]->avg);
        logger::info("PWAB2 RESULT run={} | PPB AFTER THE BREAST us PER STEPPING PCW: old1={:.1f} new={:.1f} old2={:.1f} | gain={:.1f} drift={:.1f} | ms per frame "
                     "{:.3f} / {:.3f} / {:.3f} (gain {:.3f}) | stepping PCWs per frame {:.1f} / {:.1f} / {:.1f} | FRAME ms avg {:.2f} / {:.2f} / {:.2f} (gain "
                     "{:.2f}, drift {:.2f}), p90 {:.2f} / {:.2f} / {:.2f} | HER STAND-INS us per stepping world-frame {:.1f} / {:.1f} / {:.1f}, her floor {:.1f} / "
                     "{:.1f} / {:.1f} | NAME LOOK-UPS by name per frame: her stand-ins' {:.1f} / {:.1f} / {:.1f}, her floor's {:.1f} / {:.1f} / {:.1f} | frames {} "
                     "/ {} / {} | (old1 / new = rigWorldLimbsFromPass + rigWorldFloorFromLimbs + pcwDealByCost 1 / old2)",
                     R.no, v[0].perPcw, v[1].perPcw, v[2].perPcw, oldPer - v[1].perPcw, v[2].perPcw - v[0].perPcw, v[0].ppb, v[1].ppb, v[2].ppb,
                     oldMs - v[1].ppb, v[0].wf, v[1].wf, v[2].wf, w[0]->avg, w[1]->avg, w[2]->avg, fOld - w[1]->avg, w[2]->avg - w[0]->avg, w[0]->p90,
                     w[1]->p90, w[2]->p90, v[0].stand, v[1].stand, v[2].stand, v[0].floor, v[1].floor, v[2].floor, v[0].names, v[1].names, v[2].names,
                     v[0].nameFloor, v[1].nameFloor, v[2].nameFloor, w[0]->frames, w[1]->frames, w[2]->frames);
        return fmt::format("pwab2 done: {:.0f} us per PCW with the keys off, {:.0f} on - see PPB.log", oldPer, v[1].perPcw);
    }

    std::string PwResult3(Result a_result) {
        if (a_result == kFault) return "pwab3 stopped by PPB - everything is back. Please send PPB.log";
        if (a_result != kFinished) return "pwab3 stopped - everything is back as before";
        const PwWin* w[5] = { &g_pw[1], &g_pw[2], &g_pw[3], &g_pw[4], &g_pw[5] };
        if (!w[0]->have || !w[1]->have || !w[2]->have || !w[3]->have || !w[4]->have) {
            logger::info("PWAB3 RESULT run={} INCOMPLETE - a window was not measured (off1 {} / s1 {} / s12 {} / s12c {} / off2 {})", R.no, w[0]->have ? 1 : 0,
                         w[1]->have ? 1 : 0, w[2]->have ? 1 : 0, w[3]->have ? 1 : 0, w[4]->have ? 1 : 0);
            return "pwab3 done - see PPB.log";
        }
        struct V { double ppb, wf, perPcw, stand, copy, jobs, inl, workUs, reads, distinct, cast, kept; };
        V v[5]{};
        for (int i = 0; i < 5; ++i) {
            const RigWorld::PwabTotals& a = w[i]->a;
            const RigWorld::PwabTotals& z = w[i]->b;
            const double fr = static_cast<double>(z.frames - a.frames), f = fr > 0.0 ? fr : 1.0;
            const double wf = static_cast<double>(z.worldFrames - a.worldFrames), wd = wf > 0.0 ? wf : 1.0;
            V& x     = v[i];
            x.ppb    = ((z.startUs - a.startUs) + (z.afterUs - a.afterUs)) / f / 1000.0;
            x.wf     = wf / f;
            x.perPcw = x.wf > 0.0 ? x.ppb * 1000.0 / x.wf : 0.0;
            x.stand  = ((z.offerUs - a.offerUs) + (z.copyUs - a.copyUs) + (z.classUs - a.classUs) + (z.tailUs - a.tailUs)) / wd;
            x.copy   = (z.copyUs - a.copyUs) / wd;
            x.jobs   = static_cast<double>(z.wdJobs - a.wdJobs) / wd;
            x.inl    = static_cast<double>(z.wdInline - a.wdInline) / wd;
            x.workUs = (z.wdWorkerUs - a.wdWorkerUs) / wd;
            x.reads  = static_cast<double>(z.wdReads - a.wdReads) / f;
            x.distinct = static_cast<double>(z.wdDistinct - a.wdDistinct) / f;
            x.cast   = static_cast<double>(z.frCasts - a.frCasts) / wd;
            x.kept   = static_cast<double>(z.frKept - a.frKept) / wd;
        }

        const double offPer = 0.5 * (v[0].perPcw + v[4].perPcw), offMs = 0.5 * (v[0].ppb + v[4].ppb), fOff = 0.5 * (w[0]->avg + w[4]->avg);
        const auto   five   = [&](auto a_f, const char* a_fmt) {
            std::string s;
            for (int i = 0; i < 5; ++i) s += (i ? " / " : "") + fmt::format(fmt::runtime(a_fmt), a_f(i));
            return s;
        };
        logger::info("PWAB3 RESULT run={} | PPB AFTER THE BREAST (the main thread) us PER STEPPING PCW: off1={:.1f} s1={:.1f} s12={:.1f} s12c={:.1f} off2={:.1f} | "
                     "gain s1={:.1f} s12={:.1f} s12c={:.1f} drift={:.1f} | ms per frame {} (gain s1 {:.3f}, s12 {:.3f}, s12c {:.3f}) | stepping PCWs per frame {} | "
                     "FRAME ms avg {} (gain s1 {:.2f}, s12 {:.2f}, s12c {:.2f}, drift {:.2f}), p90 {} | HER STAND-INS us per stepping world-frame {} (the copy code "
                     "{}) | THE WORK DRIVE per stepping world-frame: steady drives on her worker {}, driven on the main thread {}, the workers' pre-step us {}; "
                     "per frame: source reads {}, DISTINCT bodies read {} | THE STAIR RAYS per stepping world-frame: cast {}, kept {} | frames {} | (off1 / s1 = "
                     "pcwWorkDrive 1 / s12 = + rigWorldRoomFloorRecastU 2 / s12c = + pcwWorkerCcd 1 / off2; the quick keys 1 in all five)",
                     R.no, v[0].perPcw, v[1].perPcw, v[2].perPcw, v[3].perPcw, v[4].perPcw, offPer - v[1].perPcw, offPer - v[2].perPcw, offPer - v[3].perPcw,
                     v[4].perPcw - v[0].perPcw, five([&](int i) { return v[i].ppb; }, "{:.3f}"), offMs - v[1].ppb, offMs - v[2].ppb, offMs - v[3].ppb,
                     five([&](int i) { return v[i].wf; }, "{:.1f}"), five([&](int i) { return w[i]->avg; }, "{:.2f}"), fOff - w[1]->avg, fOff - w[2]->avg,
                     fOff - w[3]->avg, w[4]->avg - w[0]->avg, five([&](int i) { return w[i]->p90; }, "{:.2f}"), five([&](int i) { return v[i].stand; }, "{:.1f}"),
                     five([&](int i) { return v[i].copy; }, "{:.1f}"), five([&](int i) { return v[i].jobs; }, "{:.1f}"), five([&](int i) { return v[i].inl; }, "{:.1f}"),
                     five([&](int i) { return v[i].workUs; }, "{:.1f}"), five([&](int i) { return v[i].reads; }, "{:.0f}"),
                     five([&](int i) { return v[i].distinct; }, "{:.0f}"), five([&](int i) { return v[i].cast; }, "{:.2f}"),
                     five([&](int i) { return v[i].kept; }, "{:.2f}"), five([&](int i) { return static_cast<double>(w[i]->frames); }, "{:.0f}"));
        return fmt::format("pwab3 done: {:.0f} us per PCW off, {:.0f} s1, {:.0f} s1+s2, {:.0f} +ccd", offPer, v[1].perPcw, v[2].perPcw, v[3].perPcw);
    }

    std::string PwResult4(Result a_result) {
        if (a_result == kFault) return "pwab4 stopped by PPB - everything is back. Please send PPB.log";
        if (a_result != kFinished) return "pwab4 stopped - everything is back as before";
        const PwWin* w[4] = { &g_pw[1], &g_pw[2], &g_pw[3], &g_pw[4] };
        if (!w[0]->have || !w[1]->have || !w[2]->have || !w[3]->have) {
            logger::info("PWAB4 RESULT run={} INCOMPLETE - a window was not measured (off1 {} / room {} / both {} / off2 {})", R.no, w[0]->have ? 1 : 0,
                         w[1]->have ? 1 : 0, w[2]->have ? 1 : 0, w[3]->have ? 1 : 0);
            return "pwab4 done - see PPB.log";
        }
        struct V { double ppb, wf, perPcw, seat, lock, dec, jobs, onW, workUs, decUs, cand, wdJobs, wdUs, tpCalls, tpUs; };
        V v[4]{};
        for (int i = 0; i < 4; ++i) {
            const RigWorld::PwabTotals& a = w[i]->a;
            const RigWorld::PwabTotals& z = w[i]->b;
            const double fr = static_cast<double>(z.frames - a.frames), f = fr > 0.0 ? fr : 1.0;
            const double wf = static_cast<double>(z.worldFrames - a.worldFrames), wd = wf > 0.0 ? wf : 1.0;
            const double jb = static_cast<double>(z.rjJobs - a.rjJobs), on = static_cast<double>(z.rjOnWorker - a.rjOnWorker);
            const double dc = static_cast<double>(z.rjDecodes - a.rjDecodes), tw = static_cast<double>(z.tpWorldFrames - a.tpWorldFrames);
            V& x      = v[i];
            x.ppb     = ((z.startUs - a.startUs) + (z.afterUs - a.afterUs)) / f / 1000.0;
            x.wf      = wf / f;
            x.perPcw  = x.wf > 0.0 ? x.ppb * 1000.0 / x.wf : 0.0;
            x.seat    = (z.roomSeatUs - a.roomSeatUs) / wd;
            x.lock    = (z.gLockUs - a.gLockUs) / wd;
            x.dec     = dc / wd;
            x.jobs    = jb / wd;
            x.onW     = jb > 0.0 ? 100.0 * on / jb : 0.0;
            x.workUs  = on > 0.0 ? (z.rjWorkerUs - a.rjWorkerUs) / on : 0.0;
            x.decUs   = dc > 0.0 ? (z.rjDecodeUs - a.rjDecodeUs) / dc : 0.0;
            x.cand    = static_cast<double>(z.rjCand - a.rjCand) / wd;
            x.wdJobs  = static_cast<double>(z.wdJobs - a.wdJobs) / wd;
            x.wdUs    = (z.wdWorkerUs - a.wdWorkerUs) / wd;
            x.tpCalls = static_cast<double>(z.tpCalls - a.tpCalls) / f;
            x.tpUs    = tw > 0.0 ? (z.tpUs - a.tpUs) / tw : 0.0;
        }

        const double offPer = 0.5 * (v[0].perPcw + v[3].perPcw), offMs = 0.5 * (v[0].ppb + v[3].ppb), fOff = 0.5 * (w[0]->avg + w[3]->avg);
        const auto   four   = [&](auto a_f, const char* a_fmt) {
            std::string s;
            for (int i = 0; i < 4; ++i) s += (i ? " / " : "") + fmt::format(fmt::runtime(a_fmt), a_f(i));
            return s;
        };
        logger::info("PWAB4 RESULT run={} | PPB AFTER THE BREAST (the main thread) us PER STEPPING PCW: off1={:.1f} room={:.1f} both={:.1f} off2={:.1f} | gain room={:.1f} "
                     "both={:.1f} drift={:.1f} | ms per frame {} (gain room {:.3f}, both {:.3f}) | stepping PCWs per frame {} | FRAME ms avg {} (gain room {:.2f}, both "
                     "{:.2f}, drift {:.2f}), p90 {} | HER ROOM per stepping world-frame: her room's seat us {}, the gathers' + decodes' lock us {}, decodes {}, jobs {} "
                     "({} % on her worker), the pass on her worker us per job {}, a decode's lock us {}, today's gathers her worker asked for {} | THE WORK DRIVE per "
                     "stepping world-frame: steady drives on her worker {}, the pre-step us {} | THE TENANT PRE-STEPS: {} tenant(s) bound LIVE, calls per frame {}, us "
                     "per world on her worker {} | frames {} | (off1 / room = rigWorldRoomWorker 1 / both = + pcwWorkDrive 1 / off2; the quick keys 1 in all four)",
                     R.no, v[0].perPcw, v[1].perPcw, v[2].perPcw, v[3].perPcw, offPer - v[1].perPcw, offPer - v[2].perPcw, v[3].perPcw - v[0].perPcw,
                     four([&](int i) { return v[i].ppb; }, "{:.3f}"), offMs - v[1].ppb, offMs - v[2].ppb, four([&](int i) { return v[i].wf; }, "{:.1f}"),
                     four([&](int i) { return w[i]->avg; }, "{:.2f}"), fOff - w[1]->avg, fOff - w[2]->avg, w[3]->avg - w[0]->avg,
                     four([&](int i) { return w[i]->p90; }, "{:.2f}"), four([&](int i) { return v[i].seat; }, "{:.1f}"), four([&](int i) { return v[i].lock; }, "{:.1f}"),
                     four([&](int i) { return v[i].dec; }, "{:.2f}"), four([&](int i) { return v[i].jobs; }, "{:.2f}"), four([&](int i) { return v[i].onW; }, "{:.0f}"),
                     four([&](int i) { return v[i].workUs; }, "{:.1f}"), four([&](int i) { return v[i].decUs; }, "{:.1f}"), four([&](int i) { return v[i].cand; }, "{:.3f}"),
                     four([&](int i) { return v[i].wdJobs; }, "{:.1f}"), four([&](int i) { return v[i].wdUs; }, "{:.1f}"), w[3]->b.tpBound,
                     four([&](int i) { return v[i].tpCalls; }, "{:.1f}"), four([&](int i) { return v[i].tpUs; }, "{:.1f}"),
                     four([&](int i) { return static_cast<double>(w[i]->frames); }, "{:.0f}"));

        {
            RigWorld::PwabTotals pool{};
            std::uint64_t        poolFr = 0;
            double               oU[4]{}, oG[4]{}, oO[4]{}, oGf[4]{}, oOf[4]{}, oL[4]{};
            for (int i = 0; i < 4; ++i) {
                RigWorld::PwabTotals d{};
                RigWorld::OffersAddSpan(w[i]->a, w[i]->b, d);
                RigWorld::OffersAddSpan(w[i]->a, w[i]->b, pool);
                const std::uint64_t fr = w[i]->b.frames - w[i]->a.frames;
                poolFr += fr;
                double tot = 0.0, game = 0.0;
                RigWorld::OffersSums(d, tot, game);
                const double u = d.ofUpdates ? static_cast<double>(d.ofUpdates) : 1.0, f = fr ? static_cast<double>(fr) : 1.0;
                oU[i]  = tot / u;
                oG[i]  = game / u;
                oO[i]  = (tot - game) / u;
                oGf[i] = game / f / 1000.0;
                oOf[i] = (tot - game) / f / 1000.0;
                oL[i]  = d.ofCmp ? 100.0 * static_cast<double>(d.ofListSame) / static_cast<double>(d.ofCmp) : 0.0;
            }
            logger::info("PWAB4 OFFERS run={} | THE OFFERS (the stand-in offer list's build, the main thread) per window off1 / room / both / off2 - us PER PCW "
                         "UPDATE {} = the game reads {} + PPB's own work {} | ms PER FRAME: the game reads {} (they stay on the main thread), PPB's own work {} (the "
                         "most F3 could move to a worker) | the lists IDENTICAL to her last one % {} | POOLED: {} | (F3: A = the composition fanned out to the idle "
                         "workers in the window, lag 0; B = her worker picks the sources one frame late, poses fresh - its pick differs from today's only in an "
                         "update whose list changed)",
                         R.no, four([&](int i) { return oU[i]; }, "{:.1f}"), four([&](int i) { return oG[i]; }, "{:.1f}"), four([&](int i) { return oO[i]; }, "{:.1f}"),
                         four([&](int i) { return oGf[i]; }, "{:.3f}"), four([&](int i) { return oOf[i]; }, "{:.3f}"), four([&](int i) { return oL[i]; }, "{:.1f}"),
                         RigWorld::OffersText(pool, poolFr));
        }
        return fmt::format("pwab4 done: {:.0f} us per PCW off, {:.0f} room, {:.0f} room+drive", offPer, v[1].perPcw, v[2].perPcw);
    }

    std::string PwResult5(Result a_result) {
        if (a_result == kFault) return "pwab5 stopped by PPB - everything is back. Please send PPB.log";
        if (a_result != kFinished) return "pwab5 stopped - everything is back as before";
        const PwWin* w[3] = { &g_pw[1], &g_pw[2], &g_pw[3] };
        if (!w[0]->have || !w[1]->have || !w[2]->have) {
            logger::info("PWAB5 RESULT run={} INCOMPLETE - a window was not measured (off1 {} / lean {} / off2 {})", R.no, w[0]->have ? 1 : 0, w[1]->have ? 1 : 0,
                         w[2]->have ? 1 : 0);
            return "pwab5 done - see PPB.log";
        }
        struct V { double ppb, wf, perPcw, offer, copy, read, cls, rcpt, floor, pre, leg, wc, wpn, butt; };
        V v[3]{};
        for (int i = 0; i < 3; ++i) {
            const RigWorld::PwabTotals& a = w[i]->a;
            const RigWorld::PwabTotals& z = w[i]->b;
            const double fr = static_cast<double>(z.frames - a.frames), f = fr > 0.0 ? fr : 1.0;
            const double wf = static_cast<double>(z.worldFrames - a.worldFrames), wd = wf > 0.0 ? wf : 1.0;
            const double pw = static_cast<double>(z.preWorlds - a.preWorlds), pd = pw > 0.0 ? pw : 1.0;
            const double sf = static_cast<double>(z.seatFrames - a.seatFrames), sd = sf > 0.0 ? sf : 1.0;
            V& x     = v[i];
            x.ppb    = ((z.startUs - a.startUs) + (z.afterUs - a.afterUs)) / f / 1000.0;
            x.wf     = wf / f;
            x.perPcw = x.wf > 0.0 ? x.ppb * 1000.0 / x.wf : 0.0;
            x.offer  = (z.offerUs - a.offerUs) / wd;
            x.copy   = (z.copyUs - a.copyUs) / wd;
            x.read   = z.ticksPerUs > 0.0 ? static_cast<double>(z.copyReadTicks - a.copyReadTicks) / z.ticksPerUs / wd : 0.0;
            x.cls    = (z.classUs - a.classUs) / wd;
            x.rcpt   = (z.tailUs - a.tailUs) / wd;
            x.floor  = (z.floorUs - a.floorUs) / wd;
            x.pre    = (z.preTenUs - a.preTenUs) / pd;
            x.leg    = (z.seatLegUs - a.seatLegUs) / sd;
            x.wc     = (z.seatWcUs - a.seatWcUs) / sd;
            x.wpn    = (z.seatWpnUs - a.seatWpnUs) / sd;
            x.butt   = (z.seatButtUs - a.seatButtUs) / sd;
        }

        const double offPer = 0.5 * (v[0].perPcw + v[2].perPcw), offMs = 0.5 * (v[0].ppb + v[2].ppb), fOff = 0.5 * (w[0]->avg + w[2]->avg);
        const auto   three  = [&](auto a_f, const char* a_fmt) {
            std::string s;
            for (int i = 0; i < 3; ++i) s += (i ? " / " : "") + fmt::format(fmt::runtime(a_fmt), a_f(i));
            return s;
        };
        logger::info("PWAB5 RESULT run={} | PPB AFTER THE BREAST (the main thread) us PER STEPPING PCW: off1={:.1f} lean={:.1f} off2={:.1f} | gain={:.1f} drift={:.1f} | "
                     "ms per frame {} (gain {:.3f}) | stepping PCWs per frame {} | FRAME ms avg {} (gain {:.2f}, drift {:.2f}), p90 {}, p99 {}, the worst {} | HER "
                     "STAND-INS us per stepping world-frame: the offers {}, THE COPY CODE {} (of it reading the sources {}), classify + leaks {}, the update's "
                     "receipts {}, her floor {} | BEFORE THE TENANTS us per standing world {} | THE SEATS us per frame: leg set {}, World Colliders {}, hip weapon "
                     "+ carried {}, butt {} | frames {} | (off1 / lean = pcwLean 1, pcwLeanMask 127: bit 1 the shape reads without the 920-byte clear, bit 16 the "
                     "finders' one-entry memo + HeldOf's actor / off2; pcwSplitLog 1 in all three)",
                     R.no, v[0].perPcw, v[1].perPcw, v[2].perPcw, offPer - v[1].perPcw, v[2].perPcw - v[0].perPcw, three([&](int i) { return v[i].ppb; }, "{:.3f}"),
                     offMs - v[1].ppb, three([&](int i) { return v[i].wf; }, "{:.1f}"), three([&](int i) { return w[i]->avg; }, "{:.2f}"), fOff - w[1]->avg,
                     w[2]->avg - w[0]->avg, three([&](int i) { return w[i]->p90; }, "{:.2f}"), three([&](int i) { return w[i]->p99; }, "{:.2f}"),
                     three([&](int i) { return w[i]->max; }, "{:.1f}"), three([&](int i) { return v[i].offer; }, "{:.1f}"),
                     three([&](int i) { return v[i].copy; }, "{:.1f}"), three([&](int i) { return v[i].read; }, "{:.1f}"), three([&](int i) { return v[i].cls; }, "{:.1f}"),
                     three([&](int i) { return v[i].rcpt; }, "{:.1f}"), three([&](int i) { return v[i].floor; }, "{:.1f}"), three([&](int i) { return v[i].pre; }, "{:.1f}"),
                     three([&](int i) { return v[i].leg; }, "{:.1f}"), three([&](int i) { return v[i].wc; }, "{:.1f}"), three([&](int i) { return v[i].wpn; }, "{:.1f}"),
                     three([&](int i) { return v[i].butt; }, "{:.1f}"), three([&](int i) { return static_cast<double>(w[i]->frames); }, "{:.0f}"));
        return fmt::format("pwab5 done: {:.0f} us per PCW off, {:.0f} lean", offPer, v[1].perPcw);
    }

    std::string PwResultRoom(Result a_result) {
        if (a_result == kFault) return "pwroom stopped by PPB - everything is back. Please send PPB.log";
        if (a_result != kFinished) return "pwroom stopped - everything is back as before";
        const PwWin* w[3] = { &g_pw[1], &g_pw[2], &g_pw[3] };
        if (!w[0]->have || !w[1]->have || !w[2]->have) {
            logger::info("PWROOM RESULT run={} INCOMPLETE - a window was not measured (off1 {} / stuck {} / off2 {})", R.no, w[0]->have ? 1 : 0, w[1]->have ? 1 : 0,
                         w[2]->have ? 1 : 0);
            return "pwroom done - see PPB.log";
        }
        struct V { double ppb, wf, perPcw, after, seat, pubF, built, kept, walked, dropped, rigF, strandUs, pubSeatUs, skFrameUs; };
        V             v[3]{};
        std::uint64_t parN = 0, parDiff = 0, ctlN = 0, ctlCaught = 0;
        for (int i = 0; i < 3; ++i) {
            const RigWorld::PwabTotals& a = w[i]->a;
            const RigWorld::PwabTotals& z = w[i]->b;
            const double fr = static_cast<double>(z.frames - a.frames), f = fr > 0.0 ? fr : 1.0;
            const double wf = static_cast<double>(z.worldFrames - a.worldFrames), wd = wf > 0.0 ? wf : 1.0;
            const double sf = static_cast<double>(z.stFrames - a.stFrames), sd = sf > 0.0 ? sf : 1.0;
            const double pb = static_cast<double>(z.stPub - a.stPub), pd = pb > 0.0 ? pb : 1.0;
            V& x        = v[i];
            x.ppb       = ((z.startUs - a.startUs) + (z.afterUs - a.afterUs)) / f / 1000.0;
            x.wf        = wf / f;
            x.perPcw    = x.wf > 0.0 ? x.ppb * 1000.0 / x.wf : 0.0;
            x.after     = (z.postUs - a.postUs) / wd;
            x.seat      = (z.roomSeatUs - a.roomSeatUs) / wd;
            x.pubF      = pb / sd;
            x.built     = static_cast<double>(z.stBuiltPub - a.stBuiltPub) / pd;
            x.kept      = static_cast<double>(z.stKept - a.stKept) / pd;
            x.walked    = static_cast<double>(z.stWalked - a.stWalked) / pd;
            x.dropped   = static_cast<double>(z.stDropped - a.stDropped) / pd;
            x.rigF      = static_cast<double>(z.stBuiltRig - a.stBuiltRig) / sd;
            x.strandUs  = (z.stStrandUs - a.stStrandUs) / pd;
            x.pubSeatUs = (z.stPubSeatUs - a.stPubSeatUs) / sd;
            x.skFrameUs = (z.stSkFrameUs - a.stSkFrameUs) / sd;
            parN += z.stParN - a.stParN;
            parDiff += z.stParDiff - a.stParDiff;
            ctlN += z.stCtlN - a.stCtlN;
            ctlCaught += z.stCtlCaught - a.stCtlCaught;
        }

        const double offPer = 0.5 * (v[0].perPcw + v[2].perPcw), offMs = 0.5 * (v[0].ppb + v[2].ppb), fOff = 0.5 * (w[0]->avg + w[2]->avg);
        const double offAft = 0.5 * (v[0].after + v[2].after);
        const auto   three  = [&](auto a_f, const char* a_fmt) {
            std::string s;
            for (int i = 0; i < 3; ++i) s += (i ? " / " : "") + fmt::format(fmt::runtime(a_fmt), a_f(i));
            return s;
        };
        logger::info("PWROOM RESULT run={} | PPB AFTER THE BREAST (the main thread) us PER STEPPING PCW: off1={:.1f} stuck={:.1f} off2={:.1f} | gain={:.1f} drift={:.1f} | "
                     "ms per frame {} (gain {:.3f}) | stepping PCWs per frame {} | FRAME ms avg {} (gain {:.2f}, drift {:.2f}), p90 {}, p99 {}, the worst {} | AFTER THE "
                     "LOOP us per stepping PCW {} (gain {:.1f}) | STUCK TABLES per publish: built {}, kept {} (walked {}), dropped {}; publishes per frame {}; her rig's "
                     "builds per frame {}; the strand tables us per publish {}; us per frame: the publish seat {}, SkFrame {} | PARITY: {} kept table(s) checked against a "
                     "fresh make, {} different; positive control {} of {} caught | HER ROOM per stepping world-frame: her room's seat us {} | frames {} | (off1 / stuck = "
                     "rigWorldRoomStuckPerWorld 1 / off2; pcwSplitLog 1 in all three)",
                     R.no, v[0].perPcw, v[1].perPcw, v[2].perPcw, offPer - v[1].perPcw, v[2].perPcw - v[0].perPcw, three([&](int i) { return v[i].ppb; }, "{:.3f}"),
                     offMs - v[1].ppb, three([&](int i) { return v[i].wf; }, "{:.1f}"), three([&](int i) { return w[i]->avg; }, "{:.2f}"), fOff - w[1]->avg,
                     w[2]->avg - w[0]->avg, three([&](int i) { return w[i]->p90; }, "{:.2f}"), three([&](int i) { return w[i]->p99; }, "{:.2f}"),
                     three([&](int i) { return w[i]->max; }, "{:.1f}"), three([&](int i) { return v[i].after; }, "{:.1f}"), offAft - v[1].after,
                     three([&](int i) { return v[i].built; }, "{:.2f}"), three([&](int i) { return v[i].kept; }, "{:.2f}"), three([&](int i) { return v[i].walked; }, "{:.2f}"),
                     three([&](int i) { return v[i].dropped; }, "{:.2f}"), three([&](int i) { return v[i].pubF; }, "{:.3f}"), three([&](int i) { return v[i].rigF; }, "{:.3f}"),
                     three([&](int i) { return v[i].strandUs; }, "{:.1f}"), three([&](int i) { return v[i].pubSeatUs; }, "{:.1f}"),
                     three([&](int i) { return v[i].skFrameUs; }, "{:.1f}"), parN, parDiff, ctlCaught, ctlN, three([&](int i) { return v[i].seat; }, "{:.1f}"),
                     three([&](int i) { return static_cast<double>(w[i]->frames); }, "{:.0f}"));
        return fmt::format("pwroom done: {:.0f} us per PCW off, {:.0f} stuck", offPer, v[1].perPcw);
    }

    std::string SeatResult0(Result a_result) {
        if (a_result == kFault) return "seat0 stopped by PPB - everything is back. Please send PPB.log";
        if (a_result != kFinished) return "seat0 stopped - everything is back as before";
        static constexpr int kW[6]  = { 1, 2, 3, 4, 5, 7 };
        static constexpr int kMs[6] = { 0, 2, 4, 8, 12, 0 };
        for (int i = 1; i <= 7; ++i)
            if (!g_pw[i].have) {
                logger::info("SEAT0 RESULT run={} INCOMPLETE - window {} was not measured", R.no, i);
                return "seat0 done - see PPB.log";
            }
        using ST = RigWorld::SeatTotals;
        struct V { double frame, draw, ppb, empty, emptyMin, after, endVs, runMs; std::uint64_t seat, seatAfter, calls, served; };
        V             v[6]{};
        std::uint64_t calls = 0, served = 0, refused[ST::kGates]{};
        const auto    one   = [](std::uint64_t a_n) { return a_n ? static_cast<double>(a_n) : 1.0; };
        for (int k = 0; k < 6; ++k) {
            const PwWin&                  w = g_pw[kW[k]];
            const FrameLanes::LaneTotals& a = w.la;
            const FrameLanes::LaneTotals& z = w.lb;
            V&                            x = v[k];
            x.frame     = w.avg;
            x.draw      = (z.renderMs - a.renderMs) / one(z.valid - a.valid);
            x.ppb       = (z.cbRunMs - a.cbRunMs) / one(z.cb - a.cb);
            x.empty     = (z.emptyMs - a.emptyMs) / one(z.phys - a.phys);
            x.emptyMin  = w.emptyMin;
            x.seat      = z.seat - a.seat;
            x.seatAfter = z.seatAfterRender - a.seatAfterRender;
            x.after     = (z.seatAfterPhysMs - a.seatAfterPhysMs) / one(x.seat);
            x.endVs     = (z.seatEndVsRenderMs - a.seatEndVsRenderMs) / one(x.seat);
            x.calls     = w.sb.aCalls - w.sa.aCalls;
            x.served    = w.sb.served - w.sa.served;
            x.runMs     = (w.sb.runUs - w.sa.runUs) / one(x.served) / 1000.0;
        }
        for (int i = 1; i <= 7; ++i) {
            calls += g_pw[i].sb.aCalls - g_pw[i].sa.aCalls;
            served += g_pw[i].sb.served - g_pw[i].sa.served;
            for (int g = 1; g < ST::kGates; ++g) refused[g] += g_pw[i].sb.refused[g] - g_pw[i].sa.refused[g];
        }
        const auto six = [&](auto a_f, const char* a_fmt) {
            std::string s;
            for (int k = 0; k < 6; ++k) s += (k ? " / " : "") + fmt::format(fmt::runtime(a_fmt), a_f(k));
            return s;
        };
        const double drift = v[5].frame - v[0].frame, dDrift = v[5].draw - v[0].draw;
        std::string  reading, freeUpTo = "none of the loads";
        for (int k = 1; k <= 4; ++k) {
            const double rise = v[k].frame - v[0].frame, dRise = v[k].draw - v[0].draw;
            const bool   ok   = rise <= std::fabs(drift) + 0.3 && dRise <= std::fabs(dDrift) + 0.3;
            reading += fmt::format("{}{} ms {:+.2f} (the drawing {:+.2f}) = {}", k > 1 ? ", " : "", kMs[k], rise, dRise, ok ? "free" : "NOT free");
            if (ok && freeUpTo == "none of the loads" && k == 1) freeUpTo = "2 ms";
            if (ok && k > 1 && freeUpTo == fmt::format("{} ms", kMs[k - 1])) freeUpTo = fmt::format("{} ms", kMs[k]);
        }

        static constexpr const char* kCls[ST::kCls] = { "her nodes", "her place", "her capsule", "her bodies' pose", "her bodies' velocity", "her bodies' word + world",
                                                        "THE CONTROL" };
        const auto parTxt = [&](int a_s, bool a_move) {
            std::string s;
            std::uint64_t all = 0;
            for (int c = 0; c < ST::kCls - 1; ++c) {
                std::uint64_t n = 0, same = 0;
                if (a_move) {
                    n    = g_pw[6].sb.parN[a_s][c] - g_pw[6].sa.parN[a_s][c];
                    same = g_pw[6].sb.parSame[a_s][c] - g_pw[6].sa.parSame[a_s][c];
                } else
                    for (int k = 0; k < 6; ++k) {
                        n += g_pw[kW[k]].sb.parN[a_s][c] - g_pw[kW[k]].sa.parN[a_s][c];
                        same += g_pw[kW[k]].sb.parSame[a_s][c] - g_pw[kW[k]].sa.parSame[a_s][c];
                    }
                all += n;
                s += fmt::format("{}{} {} of {} identical", c ? ", " : "", kCls[c], same, n);
            }
            if (!all) return std::string(a_s ? "no sample (needs bFrameLanes=1)" : "no sample (the seat did not serve)");
            const ST& z = g_pw[7].sb;
            s += fmt::format(" | the run's largest gap: her nodes {:.3f} u / {:.3f} deg (while she moves {:.3f} u), her place {:.3f} u, her capsule {:.3f} u, her "
                             "bodies {:.3f} u / {:.3f} deg, their velocity {:.3f} u/s",
                             z.parRunMax[a_s][0], z.parRunMaxDeg[a_s][0], z.parRunMoveMax[a_s][0], z.parRunMax[a_s][1], z.parRunMax[a_s][2], z.parRunMax[a_s][3],
                             z.parRunMaxDeg[a_s][3], z.parRunMax[a_s][4]);
            return s;
        };
        const std::uint64_t ctlN    = g_pw[6].sb.parN[0][6] - g_pw[6].sa.parN[0][6];
        const std::uint64_t ctlDiff = ctlN - (g_pw[6].sb.parSame[0][6] - g_pw[6].sa.parSame[0][6]);
        std::string         ref;
        for (int g = 1; g < ST::kGates; ++g)
            if (refused[g]) ref += fmt::format("{}{} x gate {}", ref.empty() ? "" : ", ", refused[g], g);
        std::uint64_t frames = 0;
        for (int i = 1; i <= 7; ++i) frames += g_pw[i].frames;
        logger::info("SEAT0 RESULT run={} | FRAME ms at seat load 0 / 2 / 4 / 8 / 12 / 0: {} (drift {:+.2f}) | THE READING (rise vs load 0; free = within |drift| + "
                     "0.3 ms and the drawing not longer): {} -> the empty time is free up to {} | the drawing ms: {} | PPB frame code ms: {} | the "
                     "empty time (physics-end -> render-end) ms avg: {}, its smallest second: {} | the seat after physics-end ms: {} | the seat's end vs render-end "
                     "ms: {} (AFTER render-end in {} of {} frames, all six) | the seat's own ms: {} | PARITY over the standing windows AT A1: {} | AT A0: {} | while "
                     "he moves (the move window) AT A1: {} | CONTROL his hand moved: {} ({} of {} control reads different at A1) | the seat served {} of {} call(s){} "
                     "| frames {} | (pcwSeatLog 2 + pcwSplitLog 1 in all; the load = pcwSeatSpinUs; needs bSecondSeat=1 + bFrameLanes=1; gates: 1 load, 2 the "
                     "drawing thread, 3 no seat B since, 4 no step of his world, 5 dt, 6 the lane, 7 his lock, 8 faulted)",
                     R.no, six([&](int k) { return v[k].frame; }, "{:.2f}"), drift, reading, freeUpTo,
                     six([&](int k) { return v[k].draw; }, "{:.2f}"), six([&](int k) { return v[k].ppb; }, "{:.2f}"), six([&](int k) { return v[k].empty; }, "{:.2f}"),
                     six([&](int k) { return v[k].emptyMin; }, "{:.2f}"), six([&](int k) { return v[k].after; }, "{:.2f}"),
                     six([&](int k) { return v[k].endVs; }, "{:+.2f}"), v[0].seatAfter + v[1].seatAfter + v[2].seatAfter + v[3].seatAfter + v[4].seatAfter + v[5].seatAfter,
                     v[0].seat + v[1].seat + v[2].seat + v[3].seat + v[4].seat + v[5].seat, six([&](int k) { return v[k].runMs; }, "{:.2f}"), parTxt(0, false),
                     parTxt(1, false), parTxt(0, true), ctlN == 0 ? "NOT MEASURED (no control read)" : (ctlDiff > 0 ? "yes" : "NO - the receipt cannot see a difference"),
                     ctlDiff, ctlN, served, calls, ref.empty() ? std::string() : fmt::format("; refused {}", ref), frames);
        if (calls == 0) return "seat0 done: the seat never ran - see PPB.log";
        return fmt::format("seat0 done: frame {:+.1f} ms at 8 ms seat load", v[3].frame - v[0].frame);
    }

    std::string SeatResult1(Result a_result) {
        if (a_result == kFault) return "seat1 stopped by PPB - everything is back. Please send PPB.log";
        if (a_result != kFinished) return "seat1 stopped - everything is back as before";
        const PwWin* w[4] = { &g_pw[1], &g_pw[2], &g_pw[3], &g_pw[4] };
        if (!w[0]->have || !w[1]->have || !w[2]->have || !w[3]->have) {
            logger::info("SEAT1 RESULT run={} INCOMPLETE - a window was not measured (off1 {} / on {} / walk {} / off2 {})", R.no, w[0]->have ? 1 : 0,
                         w[1]->have ? 1 : 0, w[2]->have ? 1 : 0, w[3]->have ? 1 : 0);
            return "seat1 done - see PPB.log";
        }
        struct V { double ppb, wf, perPcw, gathersF, usPerGather, endBefore, made10, destroyed10, castsF, builtPub, allF, winF; std::uint64_t after, seat, missed, notServed; };
        V          v[4]{};
        const auto one = [](double a_n) { return a_n > 0.0 ? a_n : 1.0; };
        for (int i = 0; i < 4; ++i) {
            const RigWorld::PwabTotals& a  = w[i]->a;
            const RigWorld::PwabTotals& z  = w[i]->b;
            const double                f  = one(static_cast<double>(z.frames - a.frames));
            const double                wf = static_cast<double>(z.worldFrames - a.worldFrames);
            const double                s10 = one(static_cast<double>(w[i]->frames) * w[i]->avg / 1000.0) / 10.0;
            V&                          x  = v[i];
            x.ppb         = ((z.startUs - a.startUs) + (z.afterUs - a.afterUs)) / f / 1000.0;
            x.wf          = wf / f;
            x.perPcw      = x.wf > 0.0 ? x.ppb * 1000.0 / x.wf : 0.0;
            const std::uint64_t gw = w[i]->sb.roomWorlds - w[i]->sa.roomWorlds;
            x.gathersF    = static_cast<double>(gw) / f;
            x.usPerGather = (w[i]->sb.roomUs - w[i]->sa.roomUs) / one(static_cast<double>(gw));
            x.seat        = w[i]->lb.seat - w[i]->la.seat;
            x.after       = w[i]->lb.seatAfterRender - w[i]->la.seatAfterRender;
            x.endBefore   = -(w[i]->lb.seatEndVsRenderMs - w[i]->la.seatEndVsRenderMs) / one(static_cast<double>(x.seat));
            x.missed      = w[i]->sb.roomMissed - w[i]->sa.roomMissed;
            x.notServed   = w[i]->sb.roomNotServed - w[i]->sa.roomNotServed;
            x.made10      = static_cast<double>(w[i]->jb.roomMade - w[i]->ja.roomMade) / s10;
            x.destroyed10 = static_cast<double>(w[i]->jb.roomDestroyed - w[i]->ja.roomDestroyed) / s10;
            x.castsF      = static_cast<double>(z.frCasts - a.frCasts) / f;
            x.builtPub    = static_cast<double>(z.stBuiltPub - a.stBuiltPub) / one(static_cast<double>(z.stPub - a.stPub));
            x.allF        = static_cast<double>(z.gathers - a.gathers) / f;
            x.winF        = static_cast<double>(z.gathersWin - a.gathersWin) / f;
        }

        const double offMs = 0.5 * (v[0].ppb + v[3].ppb), offPer = 0.5 * (v[0].perPcw + v[3].perPcw), fOff = 0.5 * (w[0]->avg + w[3]->avg);
        const auto   four  = [&](auto a_f, const char* a_fmt) {
            std::string s;
            for (int i = 0; i < 4; ++i) s += (i ? " / " : "") + fmt::format(fmt::runtime(a_fmt), a_f(i));
            return s;
        };
        logger::info("SEAT1 RESULT run={} | PPB FRAME CODE (the window + behind the start) ms per frame off1 / on / walk / off2: {} (gain {:.3f}, drift {:+.3f}) | per "
                     "stepping PCW us: {} (gain {:.1f}) | stepping PCWs per frame {} | FRAME ms avg {} (gain {:.2f}, drift {:+.2f}), p90 {}, p99 {} | THE ROOM AT THE "
                     "SECOND SEAT: gathers per frame {}, us per gather {}, the seat ended before the drawing ended by ms {} (the seat AFTER render-end in {} of {} "
                     "frame(s)) | the room's gathers per frame, all: {}, of them IN THE WINDOW: {} | window gathers after a missed seat (frames): {}; gathered behind the start because the seat did not serve (frames): {} | room "
                     "pieces made / destroyed per 10 s: {} / {} | stair-ray casts per frame {} | STUCK tables built per publish {} | faults 0 | frames {} | (off1 / "
                     "on + walk = pcwSeatRoom 1 / off2; pcwSeatLog 1 + pcwSplitLog 1 in all; needs bSecondSeat=1; the drawing numbers need bFrameLanes=1)",
                     R.no, four([&](int i) { return v[i].ppb; }, "{:.3f}"), offMs - v[1].ppb, v[3].ppb - v[0].ppb, four([&](int i) { return v[i].perPcw; }, "{:.1f}"),
                     offPer - v[1].perPcw, four([&](int i) { return v[i].wf; }, "{:.1f}"), four([&](int i) { return w[i]->avg; }, "{:.2f}"), fOff - w[1]->avg,
                     w[3]->avg - w[0]->avg, four([&](int i) { return w[i]->p90; }, "{:.2f}"), four([&](int i) { return w[i]->p99; }, "{:.2f}"),
                     four([&](int i) { return v[i].gathersF; }, "{:.1f}"), four([&](int i) { return v[i].usPerGather; }, "{:.1f}"),
                     four([&](int i) { return v[i].endBefore; }, "{:.2f}"), v[1].after + v[2].after, v[1].seat + v[2].seat,
                     four([&](int i) { return v[i].allF; }, "{:.2f}"), four([&](int i) { return v[i].winF; }, "{:.2f}"),
                     four([&](int i) { return static_cast<double>(v[i].missed); }, "{:.0f}"), four([&](int i) { return static_cast<double>(v[i].notServed); }, "{:.0f}"),
                     four([&](int i) { return v[i].made10; }, "{:.1f}"), four([&](int i) { return v[i].destroyed10; }, "{:.1f}"),
                     four([&](int i) { return v[i].castsF; }, "{:.1f}"), four([&](int i) { return v[i].builtPub; }, "{:.2f}"),
                     four([&](int i) { return static_cast<double>(w[i]->frames); }, "{:.0f}"));
        return fmt::format("seat1 done: PPB {:.2f} ms off, {:.2f} on", offMs, v[1].ppb);
    }

    std::string FarResult(Result a_result) {
        if (a_result == kFault) return "farab stopped by PPB - everything is back. Please send PPB.log";
        if (a_result != kFinished) return "farab stopped - everything is back as before";
        const PwWin* w[4] = { &g_pw[1], &g_pw[2], &g_pw[3], &g_pw[4] };
        if (!w[0]->have || !w[1]->have || !w[2]->have || !w[3]->have) {
            logger::info("FARAB RESULT run={} INCOMPLETE - a window was not measured (off1 {} / on {} / walk {} / off2 {})", R.no, w[0]->have ? 1 : 0, w[1]->have ? 1 : 0,
                         w[2]->have ? 1 : 0, w[3]->have ? 1 : 0);
            return "farab done - see PPB.log";
        }
        const auto one = [](double a_n) { return a_n > 0.0 ? a_n : 1.0; };
        struct V { double ppb, wf, perPcw, lane, parkedAvg, parkedPct, want, butt, workPark, workNear, gAll, gWin, gSeat, gSkip, live, parkedCopies; };
        V v[4]{};
        for (int i = 0; i < 4; ++i) {
            const RigWorld::PwabTotals& a = w[i]->a;
            const RigWorld::PwabTotals& z = w[i]->b;
            const RigWorld::FarTotals&  fa = w[i]->fa;
            const RigWorld::FarTotals&  fz = w[i]->fb;
            const double f  = one(static_cast<double>(z.frames - a.frames));
            const double ff = one(static_cast<double>(fz.frames - fa.frames));
            const double wf = static_cast<double>(z.worldFrames - a.worldFrames);
            V& x         = v[i];
            x.ppb        = ((z.startUs - a.startUs) + (z.afterUs - a.afterUs)) / f / 1000.0;
            x.wf         = wf / f;
            x.perPcw     = x.wf > 0.0 ? x.ppb * 1000.0 / x.wf : 0.0;
            x.lane       = (w[i]->lb.cbRunMs - w[i]->la.cbRunMs) / one(static_cast<double>(w[i]->lb.cb - w[i]->la.cb));
            x.parkedAvg  = static_cast<double>(fz.parkedFrames - fa.parkedFrames) / ff;
            x.parkedPct  = 100.0 * static_cast<double>(fz.parkedFrames - fa.parkedFrames) / one(static_cast<double>(fz.worldFrames - fa.worldFrames));
            x.want       = static_cast<double>(fz.wantFrames - fa.wantFrames) / ff;
            x.butt       = static_cast<double>(fz.buttFrames - fa.buttFrames) / ff;
            x.workPark   = (fz.parkUs - fa.parkUs) / one(static_cast<double>(fz.stepPark - fa.stepPark));
            x.workNear   = (fz.nearUs - fa.nearUs) / one(static_cast<double>(fz.stepNear - fa.stepNear));
            x.gAll       = static_cast<double>(z.gathers - a.gathers) / f;
            x.gWin       = static_cast<double>(z.gathersWin - a.gathersWin) / f;
            x.gSeat      = static_cast<double>(z.saGathers - a.saGathers) / f;
            x.gSkip      = static_cast<double>(fz.gatherSkip - fa.gatherSkip) / f;
            const double sw = one(static_cast<double>((fz.stepPark - fa.stepPark) + (fz.stepNear - fa.stepNear)));
            x.live         = static_cast<double>(fz.liveCopies - fa.liveCopies) / sw;
            x.parkedCopies = static_cast<double>(fz.parkedCopies - fa.parkedCopies) / sw;
        }
        const auto four = [&](auto a_f, const char* a_fmt) {
            std::string s;
            for (int i = 0; i < 4; ++i) s += (i ? " / " : "") + fmt::format(fmt::runtime(a_fmt), a_f(i));
            return s;
        };

        std::string edges;
        for (int i = 0; i < 4; ++i) {
            const RigWorld::FarTotals& s = w[i]->fs;
            const RigWorld::FarTotals& z = w[i]->fb;
            const std::uint64_t        on = z.on - s.on, off = z.off - s.off, n = on + off;
            edges += fmt::format("{}{} ON {} OFF {}, frames with an edge {} avg {:.2f} worst {:.1f} ms vs the rest {} avg {:.2f} worst {:.1f} ms, the edges' own us "
                                 "avg {:.0f}, queue wait {} frame(s) max, OFF in one frame {} max, her distance u at ON avg {:.0f} min {:.0f} max {:.0f} / at OFF avg {:.0f} "
                                 "min {:.0f} max {:.0f}, taken out at ON: {} room bodies, {} other NPCs', {} creatures', {} his",
                                 i ? " | " : "", i == 0 ? "off1" : (i == 1 ? "on" : (i == 2 ? "walk" : "off2")), on, off, w[i]->edgeN,
                                 w[i]->edgeN ? w[i]->edgeSum / static_cast<double>(w[i]->edgeN) : 0.0, w[i]->edgeMax, w[i]->plainN,
                                 w[i]->plainN ? w[i]->plainSum / static_cast<double>(w[i]->plainN) : 0.0, w[i]->plainMax,
                                 n ? (z.edgeUs - s.edgeUs) / static_cast<double>(n) : 0.0, z.qWaitMax, z.offMaxFrame,
                                 on ? (z.onDistU - s.onDistU) / static_cast<double>(on) : 0.0, z.onDistMinU > 1e29 ? 0.0 : z.onDistMinU, z.onDistMaxU,
                                 off ? (z.offDistU - s.offDistU) / static_cast<double>(off) : 0.0, z.offDistMinU > 1e29 ? 0.0 : z.offDistMinU, z.offDistMaxU,
                                 z.roomOut - s.roomOut, z.othOut - s.othOut, z.crOut - s.crOut, z.pbOut - s.pbOut);
        }
        std::uint64_t votes = 0, v1 = 0, v0 = 0;
        for (int i = 0; i < 4; ++i) {
            votes += w[i]->fb.votes - w[i]->fs.votes;
            v1 += w[i]->fb.votes1 - w[i]->fs.votes1;
            v0 += w[i]->fb.votes0 - w[i]->fs.votes0;
        }
        const double offPer = 0.5 * (v[0].perPcw + v[3].perPcw), offMs = 0.5 * (v[0].ppb + v[3].ppb), fOff = 0.5 * (w[0]->avg + w[3]->avg);
        const double offLane = 0.5 * (v[0].lane + v[3].lane);
        logger::info("FARAB RESULT run={} | PPB AFTER THE BREAST (the main thread) us PER STEPPING PCW off1 / on / walk / off2: {} (gain on {:.1f}, drift {:+.1f}) | ms per "
                     "frame {} (gain on {:.3f}) | PPB FRAME CODE ms (LANES; bFrameLanes=1) {} (gain on {:.3f}) | stepping PCWs per frame {} | FRAME ms avg {} (gain on "
                     "{:.2f}, drift {:+.2f}), p90 {}, p99 {}, the worst {}, frames above 1.5 x the median {} | THE PARK: worlds parked per frame avg {} (the step's max "
                     "{}), world-frames parked % {}, eligible (every lease votes far) per frame {}, her Havok butt's PCW among them per frame {} (B72 step 2: parked like any) | PPB's window work per "
                     "stepping world-frame us: parked {} / near {} | the room's gathers per frame: all {}, in the window {}, at the second seat {}, skipped for a parked "
                     "world {} | stand-ins per stepping world-frame: live {}, parked {} | THE EDGES (each whole step): {} | THE SWITCH FRAMES: `on`'s first frame {:.1f} "
                     "ms ({} edge(s)), `off2`'s first frame {:.1f} ms ({} edge(s), {} OFF) | far votes (slot 18): {} call(s), to 1 {}, to 0 {} | faults 0 (kFaultS2 "
                     "watched) | frames {} | (off1 / on + walk = rigWorldFarPark 1 / off2; pcwSplitLog 1 in all; pcwSeatRoom as his file says: {})",
                     R.no, four([&](int i) { return v[i].perPcw; }, "{:.1f}"), offPer - v[1].perPcw, v[3].perPcw - v[0].perPcw, four([&](int i) { return v[i].ppb; }, "{:.3f}"),
                     offMs - v[1].ppb, four([&](int i) { return v[i].lane; }, "{:.3f}"), offLane - v[1].lane, four([&](int i) { return v[i].wf; }, "{:.1f}"),
                     four([&](int i) { return w[i]->avg; }, "{:.2f}"), fOff - w[1]->avg, w[3]->avg - w[0]->avg, four([&](int i) { return w[i]->p90; }, "{:.2f}"),
                     four([&](int i) { return w[i]->p99; }, "{:.2f}"), four([&](int i) { return w[i]->max; }, "{:.1f}"),
                     four([&](int i) { return static_cast<double>(w[i]->over15); }, "{:.0f}"), four([&](int i) { return v[i].parkedAvg; }, "{:.1f}"),
                     four([&](int i) { return static_cast<double>(w[i]->fb.parkedMax); }, "{:.0f}"), four([&](int i) { return v[i].parkedPct; }, "{:.0f}"),
                     four([&](int i) { return v[i].want; }, "{:.1f}"), four([&](int i) { return v[i].butt; }, "{:.1f}"), four([&](int i) { return v[i].workPark; }, "{:.1f}"),
                     four([&](int i) { return v[i].workNear; }, "{:.1f}"), four([&](int i) { return v[i].gAll; }, "{:.1f}"), four([&](int i) { return v[i].gWin; }, "{:.2f}"),
                     four([&](int i) { return v[i].gSeat; }, "{:.1f}"), four([&](int i) { return v[i].gSkip; }, "{:.1f}"), four([&](int i) { return v[i].live; }, "{:.1f}"),
                     four([&](int i) { return v[i].parkedCopies; }, "{:.1f}"), edges, w[1]->firstMs, w[1]->firstEdges, w[3]->firstMs, w[3]->firstEdges, w[3]->firstOff,
                     votes, v1, v0, four([&](int i) { return static_cast<double>(w[i]->frames); }, "{:.0f}"), ObjectHold::PcwSeatRoomOn() ? 1 : 0);
        return fmt::format("farab done: PPB {:.2f} ms off, {:.2f} parked", offMs, v[1].ppb);
    }

    std::string PwResult6(Result a_result) {
        if (a_result == kFault) return "pwab6 stopped by PPB - everything is back. Please send PPB.log";
        if (a_result != kFinished) return "pwab6 stopped - everything is back as before";
        const PwWin* w[4] = { &g_pw[1], &g_pw[2], &g_pw[3], &g_pw[4] };
        if (!w[0]->have || !w[1]->have || !w[2]->have || !w[3]->have) {
            logger::info("PWAB6 RESULT run={} INCOMPLETE - a window was not measured (off1 {} / dry {} / spread {} / off2 {})", R.no, w[0]->have ? 1 : 0, w[1]->have ? 1 : 0,
                         w[2]->have ? 1 : 0, w[3]->have ? 1 : 0);
            return "pwab6 done - see PPB.log";
        }
        const auto one = [](double a_n) { return a_n > 0.0 ? a_n : 1.0; };
        struct V { double ppb, wf, perPcw, pre, idleF, idleUs, dryN, dryCopies, dryUs, rcFrames, rcPassF, rcUs; std::uint64_t dryFull, passes; };
        V    v[4]{};
        bool anyIdle = false;
        for (int i = 0; i < 4; ++i) {
            const RigWorld::PwabTotals& a = w[i]->a;
            const RigWorld::PwabTotals& z = w[i]->b;
            const double f  = one(static_cast<double>(z.frames - a.frames));
            const double pf = one(static_cast<double>(z.preFrames - a.preFrames));
            const double iu = static_cast<double>(z.idleUpdates - a.idleUpdates), dn = static_cast<double>(z.idleDry - a.idleDry);
            V& x      = v[i];
            x.ppb     = ((z.startUs - a.startUs) + (z.afterUs - a.afterUs)) / f / 1000.0;
            x.wf      = static_cast<double>(z.worldFrames - a.worldFrames) / f;
            x.perPcw  = x.wf > 0.0 ? x.ppb * 1000.0 / x.wf : 0.0;
            x.pre     = (z.preTenUs - a.preTenUs) / one(static_cast<double>(z.preWorlds - a.preWorlds));
            x.idleF   = static_cast<double>(z.idleWorlds - a.idleWorlds) / pf;
            x.idleUs  = (z.idleUs - a.idleUs) / one(iu);
            x.dryN    = dn / pf;
            x.dryCopies = static_cast<double>(z.idleCopiesDry - a.idleCopiesDry) / one(dn);
            x.dryUs   = (z.idleDryUs - a.idleDryUs) / one(dn);
            x.dryFull = z.dryThenFull - a.dryThenFull;
            x.passes  = z.rcPasses - a.rcPasses;
            x.rcFrames = static_cast<double>(z.rcFrames - a.rcFrames);
            x.rcPassF = static_cast<double>(z.rcPassFrames - a.rcPassFrames);
            x.rcUs    = (z.rcUs - a.rcUs) / one(x.rcFrames);
            anyIdle   = anyIdle || x.idleF > 0.0;
        }
        const auto four = [&](auto a_f, const char* a_fmt) {
            std::string s;
            for (int i = 0; i < 4; ++i) s += (i ? " / " : "") + fmt::format(fmt::runtime(a_fmt), a_f(i));
            return s;
        };
        const double offPer = 0.5 * (v[0].perPcw + v[3].perPcw), offMs = 0.5 * (v[0].ppb + v[3].ppb), fOff = 0.5 * (w[0]->avg + w[3]->avg);
        logger::info("PWAB6 RESULT run={} | PPB AFTER THE BREAST (the main thread) us PER STEPPING PCW off1 / dry / spread / off2: {} | gain dry {:.1f}, spread {:.1f}, "
                     "drift {:+.1f} | ms per frame {} (gain dry {:.3f}, spread {:.3f}) | stepping PCWs per frame {} | FRAME ms avg {} (gain dry {:.2f}, spread {:.2f}, "
                     "drift {:+.2f}), p90 {}, p99 {}, THE WORST {}, FRAMES ABOVE 1.5 x THE MEDIAN {} | BEFORE THE TENANTS us per standing world {} | IDLE WORLDS per "
                     "frame {}, their updates {} us each; DRY updates per frame {} ({} copies decided, not moved, each; {} us each); a dry world updated in full in "
                     "the same frame (a rig arrived) {} | THE RECEIPTS: passes started {}, frames they ran {} (of them a pass's {}), {} us per such frame | frames {} "
                     "| (off1 / dry = rigWorldIdleDry 1 / spread = + rigWorldLogSpread 1 / off2; pcwSplitLog 1 in all){}",
                     R.no, four([&](int i) { return v[i].perPcw; }, "{:.1f}"), offPer - v[1].perPcw, offPer - v[2].perPcw, v[3].perPcw - v[0].perPcw,
                     four([&](int i) { return v[i].ppb; }, "{:.3f}"), offMs - v[1].ppb, offMs - v[2].ppb, four([&](int i) { return v[i].wf; }, "{:.1f}"),
                     four([&](int i) { return w[i]->avg; }, "{:.2f}"), fOff - w[1]->avg, fOff - w[2]->avg, w[3]->avg - w[0]->avg,
                     four([&](int i) { return w[i]->p90; }, "{:.2f}"), four([&](int i) { return w[i]->p99; }, "{:.2f}"), four([&](int i) { return w[i]->max; }, "{:.1f}"),
                     four([&](int i) { return static_cast<double>(w[i]->over15); }, "{:.0f}"), four([&](int i) { return v[i].pre; }, "{:.1f}"),
                     four([&](int i) { return v[i].idleF; }, "{:.2f}"), four([&](int i) { return v[i].idleUs; }, "{:.1f}"), four([&](int i) { return v[i].dryN; }, "{:.2f}"),
                     four([&](int i) { return v[i].dryCopies; }, "{:.1f}"), four([&](int i) { return v[i].dryUs; }, "{:.1f}"),
                     four([&](int i) { return static_cast<double>(v[i].dryFull); }, "{:.0f}"), four([&](int i) { return static_cast<double>(v[i].passes); }, "{:.0f}"),
                     four([&](int i) { return v[i].rcFrames; }, "{:.0f}"), four([&](int i) { return v[i].rcPassF; }, "{:.0f}"), four([&](int i) { return v[i].rcUs; }, "{:.0f}"),
                     four([&](int i) { return static_cast<double>(w[i]->frames); }, "{:.0f}"),
                     anyIdle ? std::string() : std::string(" | no world waited without a rig: step dry measured nothing"));
        return fmt::format("pwab6 done: {:.0f} us per PCW off, {:.0f} dry, {:.0f} spread", offPer, v[1].perPcw, v[2].perPcw);
    }

    std::string FarWalkResult(Result a_result) {
        if (a_result == kFault) return "farwalk stopped by PPB - everything is back. Please send PPB.log";
        if (a_result != kFinished) return "farwalk stopped - everything is back as before";
        constexpr int         kW        = 6;
        constexpr const char* kN[kW]    = { "off", "on", "in", "out", "in2", "out2" };
        const PwWin*          w[kW]     = { &g_pw[1], &g_pw[2], &g_pw[3], &g_pw[4], &g_pw[5], &g_pw[6] };
        bool                  all       = true;
        std::string           have;
        for (int i = 0; i < kW; ++i) {
            all = all && w[i]->have;
            have += fmt::format("{}{} {}", i ? " / " : "", kN[i], w[i]->have ? 1 : 0);
        }
        if (!all) {
            logger::info("FARWALK RESULT run={} INCOMPLETE - a window was not measured ({})", R.no, have);
            return "farwalk done - see PPB.log";
        }
        const auto  one = [](double a_n) { return a_n > 0.0 ? a_n : 1.0; };
        std::string steps, frames;
        double      worstMs = 0.0;
        std::uint32_t worstN = 0;
        const char* worstAt = "-";
        std::uint64_t votes = 0, v1 = 0, v0 = 0;
        for (int i = 0; i < kW; ++i) {
            const PwWin&                x  = *w[i];
            const RigWorld::PwabTotals& a  = x.a;
            const RigWorld::PwabTotals& z  = x.b;
            const RigWorld::FarTotals&  fs = x.fs;
            const RigWorld::FarTotals&  fa = x.fa;
            const RigWorld::FarTotals&  fz = x.fb;
            const double f    = one(static_cast<double>(z.frames - a.frames));
            const double ff   = one(static_cast<double>(fz.frames - fa.frames));
            const double ppb  = ((z.startUs - a.startUs) + (z.afterUs - a.afterUs)) / f / 1000.0;
            const double lane = (x.lb.cbRunMs - x.la.cbRunMs) / one(static_cast<double>(x.lb.cb - x.la.cb));
            const std::uint64_t on = fz.on - fs.on, off = fz.off - fs.off;
            const double plainAvg = x.plainN ? x.plainSum / static_cast<double>(x.plainN) : 0.0;
            const double retAvg   = x.retFrames ? x.retSum / static_cast<double>(x.retFrames) : 0.0;
            std::string  list;
            for (int k = 0; k < x.retListN && k < kRetList; ++k) list += fmt::format("{}{:.1f}x{}", k ? " " : "", x.retMs[k], x.retN[k]);
            if (x.retFrames > static_cast<std::uint64_t>(x.retListN)) list += fmt::format(" (+{} more return frames)", x.retFrames - static_cast<std::uint64_t>(x.retListN));
            if (x.retMax > worstMs) {
                worstMs = x.retMax;
                worstN  = x.retMaxN;
                worstAt = kN[i];
            }
            votes += fz.votes - fs.votes;
            v1 += fz.votes1 - fs.votes1;
            v0 += fz.votes0 - fs.votes0;
            frames += fmt::format("{}{}", i ? " / " : "", x.frames);
            steps += fmt::format(" | {}: PPB {:.3f} ms per frame, frame code {:.3f} ms (LANES), FRAME avg {:.2f} p90 {:.2f} p99 {:.2f} worst {:.1f} ms, above 1.5 x the median {}, "
                                 "parked per frame {:.1f} (max {}), eligible {:.1f}, her Havok butt's PCW among them {:.1f} | PARKED {} RETURNED {} (her distance at a return "
                                 "u avg {:.0f} min {:.0f} max {:.0f}) | RETURN FRAMES {} ({} returns, the most in one frame {}): avg {:.2f} ms, the worst {:.1f} ms ({} back in "
                                 "it), a return frame's cost {:+.2f} ms vs the step's {} frames without an edge (avg {:.2f} ms) | each (ms x returned): {}",
                                 kN[i], ppb, lane, x.avg, x.p90, x.p99, x.max, x.over15, static_cast<double>(fz.parkedFrames - fa.parkedFrames) / ff, fz.parkedMax,
                                 static_cast<double>(fz.wantFrames - fa.wantFrames) / ff, static_cast<double>(fz.buttFrames - fa.buttFrames) / ff, on, off,
                                 off ? (fz.offDistU - fs.offDistU) / static_cast<double>(off) : 0.0, fz.offDistMinU > 1e29 ? 0.0 : fz.offDistMinU, fz.offDistMaxU,
                                 x.retFrames, x.retEdges, x.retMostN, retAvg, x.retMax, x.retMaxN, x.retFrames ? retAvg - plainAvg : 0.0, x.plainN, plainAvg,
                                 list.empty() ? std::string("none") : list);
        }
        const PwWin& bk = g_pw[7];
        logger::info("FARWALK RESULT run={} | THE WORST RETURN FRAME of the walk: {:.1f} ms ({} came back in it, step {}) | THE SWITCH FRAMES: `on`'s first frame {:.1f} ms "
                     "({} edge(s)), `back`'s first frame {:.1f} ms ({} edge(s), {} returned: every still-parked world at once){} | far votes (slot 18): {} call(s), to 1 {}, "
                     "to 0 {} | faults 0 (kFaultS2 watched) | frames {} | (off = rigWorldFarPark 0; on / in / out / in2 / out2 = 1; pcwSeatRoom 0 until in2, 1 at in2 / "
                     "out2; pcwSplitLog 1 in all){}",
                     R.no, worstMs, worstN, worstAt, w[1]->firstMs, w[1]->firstEdges, bk.firstMs, bk.firstEdges, bk.firstOff,
                     bk.have ? std::string() : std::string(" (back not measured)"), votes, v1, v0, frames, steps);
        return fmt::format("farwalk done: worst return frame {:.0f} ms ({} back)", worstMs, worstN);
    }
    void Finish(Result a_result, const char* a_why, Clock::time_point a_now) {
        if (a_result == kAborted)
            logger::info("PCWTEST ABORT run={} step={:02}/{:02} name={} why=\"{}\"", R.no, R.step, R.last, Cur().name, a_why ? a_why : "?");

        ContactAtFinish(a_result == kFault, a_why, a_now);

        const char* keys[32]{};
        float       now[32]{};
        const int   n = ObjectHold::TuneHoldReleaseAll(keys, now, 32);
        std::string list;
        for (int i = 0; i < n && i < 32; ++i) list += fmt::format("{}{}={:g}", i ? " " : "", keys[i] ? keys[i] : "?", now[i]);
        logger::info("PCWTEST RESTORE run={} knobs={} [{}]", R.no, n, list.empty() ? "-" : list);
        UserSettings::TestText(nullptr);

        JitRec::ScriptEnd(Scr().name, a_result == kFinished ? "finished" : (a_result == kAborted ? "stopped" : "fault"));
        logger::info("PCWTEST DONE run={} script={} result={} steps_run={} skipped={} wall_s={:.1f}{}", R.no, Scr().name,
                     a_result == kFinished ? "finished" : (a_result == kAborted ? "aborted" : "fault"), R.stepsRun, R.skipped, Sec(R.t0, a_now),
                     R.listN > 1 ? fmt::format(" list={}/{}", R.listI + 1, R.listN) : std::string());

        RigWorld::RoomSelfTestCounts rc{};
        const bool room2a = a_result == kFinished && std::strcmp(Scr().name, "room2a") == 0;
        if (room2a) RigWorld::ReadRoomSelfTestCounts(rc);
        const int  rp = static_cast<int>(rc.pass - R.room0.pass), re = static_cast<int>(rc.ended - R.room0.ended);
        const int  rf = static_cast<int>(rc.fail - R.room0.fail), rns = static_cast<int>(rc.notStarted - R.room0.notStarted);
        const int  rall = rp + re + rf + rns;
        const bool room2aFail = room2a && !(rall > 0 && rp == rall);
        std::string tail;
        if (a_result == kFinished && R.listN > 1 && !room2aFail) {
            const std::vector<std::string> names = ReadList();
            const int                      n     = static_cast<int>(names.size());
            if (n > 1) {
                const int next = (R.listI + 1) % n;
                g_sel.store(next, std::memory_order_relaxed);
                ListLine(next, n, names[static_cast<std::size_t>(next)], "finished -> next");
                tail = next == 0 ? fmt::format(". All {} tests done", n) : fmt::format(". Next '{}': type pcwtest", names[static_cast<std::size_t>(next)]);
            }
        }
        std::string doneLine = "PCW test done - everything is back as before" + tail;

        if (room2a)
            doneLine = !room2aFail ? fmt::format("room2a done: self test PASS {} of {}{}", rp, rall, tail.empty() ? std::string(". Next: pcwtest") : tail)
                                   : std::string("room2a: self test FAIL - stop, tell PPB Main");
        if (room2aFail && R.listN > 1) ListLine(R.listI, R.listN, "room2a", "self test FAIL -> stays");

        const std::string abHud = std::strcmp(Scr().name, "pcwab") == 0 ? AbResult(a_result)
                                : std::strcmp(Scr().name, "mtp1") == 0 ? MtpResult(a_result)
                                : std::strcmp(Scr().name, "st1") == 0 ? St1Result(a_result)
                                : std::strcmp(Scr().name, "chk1") == 0 ? Chk1Result(a_result)
                                : std::strcmp(Scr().name, "v9a") == 0 ? V9Result(a_result)
                                : std::strcmp(Scr().name, "furn1") == 0 ? Furn1Result(a_result)
                                : std::strcmp(Scr().name, "set1") == 0 ? Set1Result(a_result)
                                : (std::strcmp(Scr().name, "pwab") == 0 ? PwResult(a_result)
                                   : std::strcmp(Scr().name, "pwab2") == 0 ? PwResult2(a_result)
                                   : std::strcmp(Scr().name, "pwab3") == 0 ? PwResult3(a_result)
                                   : std::strcmp(Scr().name, "pwab4") == 0 ? PwResult4(a_result)
                                   : std::strcmp(Scr().name, "pwab5") == 0 ? PwResult5(a_result)
                                   : std::strcmp(Scr().name, "pwroom") == 0 ? PwResultRoom(a_result)
                                   : std::strcmp(Scr().name, "seat0") == 0 ? SeatResult0(a_result)
                                   : std::strcmp(Scr().name, "seat1") == 0 ? SeatResult1(a_result)
                                   : std::strcmp(Scr().name, "farab") == 0 ? FarResult(a_result)
                                   : std::strcmp(Scr().name, "pwab6") == 0 ? PwResult6(a_result)
                                   : std::strcmp(Scr().name, "farwalk") == 0 ? FarWalkResult(a_result) : std::string());

        const bool load = a_result == kAborted && a_why && std::strstr(a_why, "load");
        Hud(!abHud.empty() ? abHud
            : a_result == kFinished ? doneLine
            : (a_result == kFault ? "PCW test STOPPED BY PPB - everything is back as before. Tell the author."
               : (load ? "PCW test stopped (a save was loaded) - everything is back as before"
                       : "PCW test stopped - everything is back as before")));
        R.running = false;
        g_runScript.store(-1, std::memory_order_relaxed);
        g_reqNext.store(false, std::memory_order_relaxed);
    }

    bool BeginStep(int a_step, Clock::time_point a_now, const RigWorld::SeqCounters& a_c) {
        R.step = a_step;
        g_runStep.store(a_step, std::memory_order_relaxed);
        const Step& st = Cur();
        for (const Set& k : st.set) {
            if (!k.key) break;
            float was = 0.f;
            const auto res = ObjectHold::TuneHoldSet(k.key, k.value, &was);
            if (res != ObjectHold::TuneHold::kOk) {
                Finish(kAborted, res == ObjectHold::TuneHold::kFull ? "a knob could not be held: the held list is full"
                                                                    : "a knob could not be held: unknown or snapshotted", a_now);
                return false;
            }
            if (std::strcmp(k.key, "spineWatch") == 0) ArmIK::SpineWatchScriptStep();
            bool first = true;
            for (int i = 0; i < R.heldN && first; ++i) first = std::strcmp(R.held[i], k.key) != 0;
            if (first) {
                if (R.heldN < static_cast<int>(std::size(R.held))) R.held[R.heldN++] = k.key;
                logger::info("PCWTEST HOLD run={} key={} was={:g} now={:g}", R.no, k.key, was, k.value);
            }
        }

        if (a_step == 0 && std::strcmp(Scr().name, "jitbis") == 0) JitRec::ScriptStart(Scr().name);
        if (std::strcmp(Scr().name, "set1") == 0 && a_step >= 0 && a_step < static_cast<int>(std::size(kSet1Text))) {
            if (!g_set1Hears)
                if (auto* src = SKSE::GetModCallbackEventSource()) { src->AddEventSink(&g_set1Sink); g_set1Hears = true; }
            UserSettings::TestText(kSet1Text[a_step]);
        }
        if (std::strcmp(Scr().name, "st3") == 0) g_st3T0 = ::PhysSteps::GetTotals();
        if (JitRec::On()) {
            const std::string kn = fmt::format("higgs={:g};sb={:g};loosen={:g};conf={:g};rd={:g};ps={}", ObjectHold::HiggsMinPhysFps(),
                                               PpbBreast::Tuning::Get().sbPrivStepHz, ObjectHold::g_tune.planckLoosenOurs, ObjectHold::g_tune.poseConform,
                                               ObjectHold::g_tune.reDrive, ObjectHold::PhysStepsMode());
            JitRec::ScriptStepOn(R.no, Scr().name, a_step, st.name, st.holdS, st.settleS, kn.c_str());
        }
        logger::info("PCWTEST STEP run={} step={:02}/{:02} name={} frame={} t_s={:.1f} set=[{}]", R.no, R.step, R.last, st.name, PerfSys::FrameNo(),
                     Sec(R.t0, a_now), SetText(st));
        R.stepT0     = a_now;
        R.clock      = 0.0;
        R.frames     = R.over116 = R.over223 = 0;
        R.frameSumMs = R.frameMaxMs = 0.0;
        R.framesM     = 0;
        R.frameSumMsM = R.frameMaxMsM = 0.0;
        std::memset(R.frameBin, 0, sizeof R.frameBin);
        R.stalls     = R.saves = R.reparses = 0;
        R.nextRepeat = kRepeatS;
        R.nextCrowd  = 0.0;
        R.longestStall = 0.0;
        R.doorOpen   = R.doorSeen = false;
        R.sawDown    = R.loadBegan = R.loadDone = false;
        R.furnHave   = false;
        R.stepVoid   = false;
        if (st.end == End::SitSubject) {

            R.prevId      = (R.subjHave && !R.subjLeft) ? R.subjId : 0u;
            R.prevFurn    = (R.subjHave && !R.subjLeft) ? R.subjFurn : 0u;
            R.subjLeft    = false;
            R.subjHave    = false;
            R.subjReady   = false;
            R.subjId      = R.subjFurn = 0;
            R.subjName.clear();
            R.seat0Have   = false;
            R.seat0.clear();
            R.oldSeatSaid = false;
        }
        R.c0         = a_c;
        if (IsFarScript(Scr().name)) {
            g_farStep      = FarStep{};
            g_farStep.seen = RigWorld::FarEdgesTotal();
            RigWorld::FarTotalsReset();
            RigWorld::ReadFarTotals(g_farS0);
            g_farStep.offSeen = g_farS0.off;
        }
        const char* what = st.prompt ? st.prompt : "stand still";

        bool says = false;
        for (const char* c = st.prompt; c && *c && !says; ++c) says = *c >= '0' && *c <= '9';
        if (a_step == 0)
            Hud(fmt::format("PCW {} ~{}: {}", Scr().name, About(g_info[R.script]), what));
        else if (st.end == End::Time && !says)
            Hud(fmt::format("PCW {}/{}: {} - {:.0f} s", R.step, R.last, what, st.holdS));
        else
            Hud(fmt::format("PCW {}/{}: {}", R.step, R.last, what));
        if (st.end == End::Contact) ContactStart(a_now);
        return true;
    }

    void EndStep(const char* a_by, const RigWorld::SeqCounters& a_c, Clock::time_point a_now) {
        const Step& st = Cur();

        if (st.end == End::Contact) ContactLeave(a_by, a_now);
        logger::info("PCWTEST END run={} step={:02}/{:02} name={} by={} held_s={:.1f} wall_s={:.1f} frames={} frame_avg_ms={:.2f} "
                     "frame_max_ms={:.1f} over11_6={} over22_3={} stalls={} saves={} reparses={} worlds={}",
                     R.no, R.step, R.last, st.name, a_by, R.clock, Sec(R.stepT0, a_now), R.frames,
                     R.frames ? R.frameSumMs / static_cast<double>(R.frames) : 0.0, R.frameMaxMs, R.over116, R.over223, R.stalls, R.saves,
                     R.reparses, a_c.worldsNow);

        {
            const double avg = R.framesM ? R.frameSumMsM / static_cast<double>(R.framesM) : 0.0;
            const double p50 = FramePctMs(R.frameBin, R.framesM, 0.50), p90 = FramePctMs(R.frameBin, R.framesM, 0.90);
            const double p99 = FramePctMs(R.frameBin, R.framesM, 0.99);
            auto fps = [](double a_ms) { return a_ms > 0.0 ? 1000.0 / a_ms : 0.0; };
            logger::info("PCWTEST FRAMES run={} step={:02}/{:02} name={} settle_s={:.0f} frames={} avg_ms={:.2f} p50_ms={:.2f} p90_ms={:.2f} "
                         "p99_ms={:.2f} max_ms={:.1f} fps_avg={:.1f} fps_p50={:.1f} fps_p10={:.1f} fps_p1={:.1f}", R.no, R.step, R.last, st.name,
                         st.settleS, R.framesM, avg, p50, p90, p99, R.frameMaxMsM, fps(avg), fps(p50), fps(p90), fps(p99));

            if (std::strcmp(Scr().name, "st3") == 0) {
                const ::PhysSteps::Totals t = ::PhysSteps::GetTotals();
                const ::PhysSteps::Totals& a = g_st3T0;
                logger::info("PCWTEST PHYSSTEPS run={} step={:02}/{:02} name={} frames={} game_steps 0:{} 1:{} 2:{} 3:{} 4+:{} | C3 cap3_set={} cap2_set={} "
                             "crossings={} steps_eq_cap={} of {} foreign_writes={} | private 2:{} 3:{} other:{} none:{} | physStepsThreeBelowFps {:g} physSteps {}",
                             R.no, R.step, R.last, st.name, t.frames - a.frames, t.b0 - a.b0, t.b1 - a.b1, t.b2 - a.b2, t.b3 - a.b3, t.b4 - a.b4,
                             t.c3Set3 - a.c3Set3, t.c3Set2 - a.c3Set2, t.c3Flips - a.c3Flips, t.c3Match - a.c3Match, t.c3Frames - a.c3Frames,
                             t.c3Foreign - a.c3Foreign, t.priv2 - a.priv2, t.priv3 - a.priv3, t.privOther - a.privOther, t.privNone - a.privNone,
                             ObjectHold::PhysStepsThreeBelowFps(), ObjectHold::PhysStepsMode());
            }

            if ((std::strcmp(Scr().name, "pcwab") == 0 || std::strcmp(Scr().name, "mtp1") == 0) && R.step >= 0 &&
                R.step < static_cast<int>(std::size(g_ab))) {
                AbWin& w = g_ab[R.step];
                w        = AbWin{};
                w.have   = true;
                w.frames = R.framesM;
                w.avg    = avg;
                w.p50    = p50;
                w.p90    = p90;
                w.p99    = p99;
                w.max    = R.frameMaxMsM;
                PpbBreast::Softbody::PcwCensus(w.inPcw, w.own, w.game);
                w.worlds = a_c.worldsNow;
                w.holds  = a_c.holdWorldsNow;
            }

            if (std::strcmp(Scr().name, "mtp1") == 0 && R.step >= 0 && R.step < static_cast<int>(std::size(g_mtEnd)))
                g_mtEnd[R.step] = MtEnd{ true, MtpProbe::g_steps.load(std::memory_order_relaxed), MtpProbe::g_threaded.load(std::memory_order_relaxed) };

            if ((std::strcmp(Scr().name, "pwab") == 0 || std::strcmp(Scr().name, "pwab2") == 0 || std::strcmp(Scr().name, "pwab3") == 0 ||
                 std::strcmp(Scr().name, "pwab4") == 0 || std::strcmp(Scr().name, "pwab5") == 0 ||
                 std::strcmp(Scr().name, "pwroom") == 0 || IsSeatScript(Scr().name) || IsB71s2Script(Scr().name)) && R.step >= 0 &&
                R.step < static_cast<int>(std::size(g_pw))) {
                PwWin& w = g_pw[R.step];
                w        = PwWin{};
                w.have   = R.framesM > 0;
                w.frames = R.framesM;
                w.avg    = avg;
                w.p90    = p90;
                w.p99    = p99;
                w.max    = R.frameMaxMsM;
                w.a      = g_pwT0;
                RigWorld::ReadPwabTotals(w.b);
                if (IsSeatScript(Scr().name)) {
                    w.sa = g_seatT0;
                    RigWorld::ReadSeatTotals(w.sb);
                    w.la = g_laneT0;
                    FrameLanes::ReadLaneTotals(w.lb);
                    w.ja = g_jitT0;
                    RigWorld::ReadJitterCounts(w.jb);
                    w.emptyMin = w.lb.emptyMinSecMs;
                }

                {
                    const double lim = 1.5 * p50;
                    for (int i = 0; i < kFrameBins; ++i)
                        if (static_cast<double>(i) * kFrameBinMs >= lim) w.over15 += R.frameBin[i];
                }
                if (IsFarScript(Scr().name)) {
                    w.fs = g_farS0;
                    w.fa = g_farT0;
                    RigWorld::ReadFarTotals(w.fb);
                    w.la = g_laneT0;
                    FrameLanes::ReadLaneTotals(w.lb);
                    w.edgeN      = g_farStep.edgeN;
                    w.plainN     = g_farStep.plainN;
                    w.edgeSum    = g_farStep.edgeSum;
                    w.edgeMax    = g_farStep.edgeMax;
                    w.plainSum   = g_farStep.plainSum;
                    w.plainMax   = g_farStep.plainMax;
                    w.firstMs    = g_farStep.firstMs;
                    w.firstEdges = g_farStep.firstEdges;
                    w.firstOff   = g_farStep.firstOff;
                    w.retFrames  = g_farStep.retFrames;
                    w.retEdges   = g_farStep.retEdges;
                    w.retSum     = g_farStep.retSum;
                    w.retMax     = g_farStep.retMax;
                    w.retMaxN    = g_farStep.retMaxN;
                    w.retMostN   = g_farStep.retMostN;
                    w.retListN   = g_farStep.retListN;
                    for (int k = 0; k < g_farStep.retListN && k < kRetList; ++k) {
                        w.retMs[k] = g_farStep.retMs[k];
                        w.retN[k]  = g_farStep.retN[k];
                    }
                }
            }
        }
        if (std::strcmp(Scr().name, "st1") == 0 && R.step >= 0 && R.step < static_cast<int>(std::size(g_st1))) {
            St1End& e = g_st1[R.step];
            std::uint64_t wl = 0, rs = 0;
            PpbBreast::PrivateWorld::ReadFaultCounters(e.workersLost, wl, rs);
            e.have   = true;
            e.last   = PcwCheck::LastRun();
            e.stalls = R.stalls;
            e.maxMs  = R.frameMaxMs;
        }
        if (std::strcmp(Scr().name, "v9a") == 0 && R.step >= 0 && R.step < static_cast<int>(std::size(g_v9))) {
            V9End& e = g_v9[R.step];
            RigWorldTest::ReadPostProof(e.p);
            RigWorld::ReadPostTotals(e.t);
            e.have = true;
        }
        if (std::strcmp(Scr().name, "furn1") == 0 && R.step >= 0 && R.step < static_cast<int>(std::size(g_furn1))) {
            PpbShlong::ReadFurnTotals(g_furn1[R.step].t);
            g_furn1[R.step].have = true;
        }
        if (std::strcmp(Scr().name, "set1") == 0 && R.step >= 0 && R.step < static_cast<int>(std::size(g_set1))) {
            Set1End& e = g_set1[R.step];
            e.have     = true;
            e.strokes  = ObjectHold::g_tune.sqfxSwipes;
            e.deep     = ObjectHold::g_tune.sqfxDeepHits;
            e.pushWalk = Ini::FeaturePushWalk();
            e.touch    = g_set1Sink.touch.load(std::memory_order_relaxed);
            e.clit     = g_set1Sink.clit.load(std::memory_order_relaxed);
            e.squirt   = g_set1Sink.squirt.load(std::memory_order_relaxed);
            e.walk     = g_set1Sink.walk.load(std::memory_order_relaxed);
            e.told     = g_set1Sink.told.load(std::memory_order_relaxed);
        }
        ++R.stepsRun;
        if (std::strcmp(a_by, "fallback") == 0) {
            const char* missed = st.end == End::DownUp ? "no fall seen" : (st.end == End::Door ? "no door seen"
                               : (st.end == End::OriginShift ? "no 40 m walk seen" : (st.end == End::Load ? "no load seen" : "no pause seen")));
            if (st.end == End::Contact) missed = "contact not finished";
            if (st.end == End::Next) missed = "no pcwnext seen";
            else if (st.end == End::Sit) missed = "no one sat down";
            else if (st.end == End::Up) missed = "no one stood up";
            else if (st.end == End::SitSubject) missed = "no subject sat down";
            else if (st.end == End::Hard) missed = "never hard (no one body)";
            Hud(fmt::format("PCW {}/{}: {} - going on", R.step, R.last, missed));
        } else if (std::strcmp(a_by, "contact_stopped") == 0)
            Hud(fmt::format("PCW {}/{}: contact stopped ({}) - going on", R.step, R.last, ContactStopText()));
        else if (st.done)
            Hud(fmt::format("PCW {}/{} done: {}", R.step, R.last, st.done));
    }

    void Advance(Clock::time_point a_now, const RigWorld::SeqCounters& a_c) {
        for (int next = R.step + 1;; ++next) {
            if (next > R.last) {
                Finish(kFinished, nullptr, a_now);
                return;
            }
            const Step& n = Scr().steps[next];
            if (n.need == kNeedRigWorld && a_c.worldsNow == 0) {
                logger::info("PCWTEST SKIP run={} step={:02}/{:02} name={} why=\"{}\"", R.no, next, R.last, n.name,
                             "no rig world stands at its start (the step needs one)");
                ++R.skipped;
                R.step = next;
                Hud(fmt::format("PCW {}/{}: skipped - no test world stands", next, R.last));
                continue;
            }

            if (n.need == kNeedNoScene && HandBox::IsSceneSuspended()) {
                logger::info("PCWTEST SKIP run={} step={:02}/{:02} name={} why=\"{}\"", R.no, next, R.last, n.name,
                             "an OStim / SexLab scene runs (PPB's scene flag) - B88 stood every Havok shlong down for any scene; hsScenePerActor 1 only for his own");
                ++R.skipped;
                R.step = next;
                Hud(fmt::format("PCW {}/{}: skipped - a sex scene runs nearby", next, R.last));
                continue;
            }

            if (n.need == kNeedSeated || n.need == kNeedSeatedHf) {
                std::string why, met;
                const int   res = SeatNeed(n.need, why, met);
                if (res != 0) {
                    logger::info("PCWTEST SKIP run={} step={:02}/{:02} name={} why=\"{}\"", R.no, next, R.last, n.name, why);
                    ++R.skipped;
                    R.step = next;
                    Hud(fmt::format("PCW {}/{}: skipped - {}", next, R.last,
                                    res == 2 ? fmt::format("Heels Fix not on {}", R.subjName) : (R.subjHave ? R.subjName + " not seated" : std::string("no subject"))));
                    continue;
                }
                logger::info("PCWTEST NEED run={} step={:02}/{:02} name={} need={} {} -> met", R.no, next, R.last, n.name, kNeedName[n.need], met);
            }
            BeginStep(next, a_now, a_c);
            return;
        }
    }

    void Start(int a_script, int a_by, Clock::time_point a_now) {
        const Script& s = kScripts[a_script];
        Info chk;
        if (Check(s, chk) != 0) {
            logger::info("PCWTEST REFUSED script={} why=\"{}\"", s.name, chk.why);
            Hud("PCW test NOT started - see PPB.log");
            return;
        }

        bool hasContact = false;
        for (int i = 0; i < s.count; ++i) hasContact = hasContact || s.steps[i].end == End::Contact;
        StandLink::Setup setup{};
        StandLink::Pair  preview{};
        std::uint32_t    spVersion = 0;
        if (hasContact) {
            char        whyBuf[256] = "";
            const char* why         = whyBuf;
            StandLink::ReadSetup(setup);
            if (!StandLink::Ready(&spVersion, whyBuf, sizeof(whyBuf))) {
                logger::info("PCWTEST REFUSED script={} why=\"{} - this script walks two followers through StandPoint's move request; the hand-driven "
                             "script is 's7'\"", s.name, why);
                Hud("PCW test NOT started: StandPoint missing or too old. Use s7");
                return;
            }
            if (!StandLink::Pick(setup, preview, whyBuf, sizeof(whyBuf))) {
                logger::info("PCWTEST REFUSED script={} why=\"no two followers to make touch: {}\"", s.name, why);
                Hud("PCW test NOT started: no two followers found near you");
                return;
            }
        }
        R        = Run{};
        for (auto& w : g_ab) w = AbWin{};
        for (auto& m : g_mtEnd) m = MtEnd{};
        for (auto& e : g_st1) e = St1End{};
        for (auto& e : g_v9) e = V9End{};
        for (auto& e : g_furn1) e = Furn1End{};
        for (auto& e : g_set1) e = Set1End{};
        for (auto& w : g_pw) w = PwWin{};
        R.running = true;
        R.script = a_script;
        R.last   = s.count - 1;
        R.no     = ++g_runNo;
        R.t0 = R.lastTick = R.stepT0 = a_now;
        R.savesSeen      = g_saves.load(std::memory_order_relaxed);
        R.loadBeginsSeen = g_loadBegins.load(std::memory_order_relaxed);
        R.loadDonesSeen  = g_loadDones.load(std::memory_order_relaxed);
        R.newGamesSeen   = g_newGames.load(std::memory_order_relaxed);
        R.parsesSeen     = ObjectHold::TuneParseCount();
        RigWorld::SeqCounters c{};
        RigWorld::ReadSeqCounters(c);
        R.c0 = R.cPrev = c;
        ReadFaults(c, R.fPrev);
        g_runScript.store(a_script, std::memory_order_relaxed);
        g_reqStop.store(0, std::memory_order_relaxed);
        g_reqNext.store(false, std::memory_order_relaxed);

        R.listI = g_reqListI.load(std::memory_order_relaxed);
        R.listN = g_reqListN.load(std::memory_order_relaxed);
        RigWorld::ReadRoomSelfTestCounts(R.room0);
        logger::info("PCWTEST START run={} script={} steps={} planned_s={:.0f} waits={} by={} frame={}{} | PPB.dll {} bytes linkstamp 0x{:08X}",
                     R.no, s.name, R.last, chk.plannedS, chk.waits, a_by == kByIni ? "ini" : "console", PerfSys::FrameNo(),
                     R.listN > 1 ? fmt::format(" list={}/{}", R.listI + 1, R.listN) : std::string(), g_dllSize, g_dllStamp);

        ContactNewRun(hasContact, spVersion, setup);
        if (hasContact) {
            const char* wn = setup.walker;
            const char* tn = setup.target;
            const char* an = setup.anim;
            const char* ae = setup.animEnd;
            logger::info("PCWTEST CONTACT SETUP run={} script={} standpoint={} walker_name=\"{}\" target_name=\"{}\" dist_cm={:g} pose={} anim=\"{}\" "
                         "anim_every_s={:g} anim_end=\"{}\"", R.no, s.name, VersionText(spVersion), wn, tn, setup.distCm, setup.pose, an, setup.animEveryS, ae);
            ContactPickLine(0, s.steps[0].name, preview);
        }
        for (int i = 0; i < s.count; ++i) {
            const Step& st = s.steps[i];
            logger::info("PCWTEST PLAN run={} step={:02}/{:02} name={} end={} hold_s={:.0f} arg_s={:.0f} settle_s={:.0f} need={} cmp={} set=[{}] "
                         "prompt=\"{}\"", R.no, i, R.last, st.name, kEndName[static_cast<int>(st.end)], st.holdS, st.argS, st.settleS,
                         st.need < std::size(kNeedName) ? kNeedName[st.need] : "?", st.cmp ? st.cmp : "-", SetText(st), st.prompt ? st.prompt : "stand still");
        }
        BeginStep(0, a_now, c);
    }

    std::string RequestStart(int a_by, bool* a_refused) {
        if (a_refused) *a_refused = true;
        if (PpbBreast::Softbody::BenchRunning()) {
            logger::info("PCWTEST REFUSED script=- why=\"the breast bench 'hsbperf' is running - stop it first\"");
            return "PCWTEST: the breast bench 'hsbperf' is running - stop it first.";
        }
        if (!PerfSys::HiggsRegistered()) {
            logger::info("PCWTEST REFUSED script=- why=\"PPB's frame callback is not registered (HIGGS) - nothing can run\"");
            return "PCWTEST: PPB's frame callback is not registered (HIGGS) - nothing can run.";
        }

        const std::vector<std::string> names = ReadList();
        const int                      nList = static_cast<int>(names.size());
        int                            listI = 0;
        if (nList > 1) {
            for (const std::string& nm : names)
                if (FindScript(nm.c_str()) < 0) {
                    const std::string why = fmt::format("PPB.ini [Diagnostics] sTestSeqScript = '{}' is no script. Scripts: {}.", nm, ScriptList());
                    logger::info("PCWTEST REFUSED script={} why=\"{}\"", Token(nm.c_str()), why);
                    return "PCWTEST: " + why;
                }
            listI = (SelNow(nList) + g_selNextReq.load(std::memory_order_relaxed)) % nList;
        }
        const char* name = names[static_cast<std::size_t>(listI)].c_str();
        const int   s    = FindScript(name);
        if (s < 0) {
            const std::string why = fmt::format("PPB.ini [Diagnostics] sTestSeqScript = '{}' is no script. Scripts: {}.", name, ScriptList());
            logger::info("PCWTEST REFUSED script={} why=\"{}\"", Token(name), why);
            return "PCWTEST: " + why;
        }
        if (!g_info[s].usable) {
            const std::string why = fmt::format("'{}' is not usable - {} (see PCWTEST ARMED in PPB.log).", kScripts[s].name, g_info[s].why);
            logger::info("PCWTEST REFUSED script={} why=\"{}\"", kScripts[s].name, why);
            return "PCWTEST: " + why;
        }
        if (a_refused) *a_refused = false;
        g_reqListI.store(listI, std::memory_order_relaxed);
        g_reqListN.store(nList, std::memory_order_relaxed);
        g_reqStartBy.store(a_by, std::memory_order_relaxed);
        g_reqStart.store(s, std::memory_order_release);
        std::string msg = fmt::format("PCWTEST: '{}' - {} steps, about {}. {}", kScripts[s].name, kScripts[s].count - 1, About(g_info[s]),
                                      a_by == kByIni ? "It starts at the next unpaused frame. Change iTestSeqGo again to stop it."
                                                     : "It starts when you close the console. Type pcwtest again to stop it.");
        if (nList > 1) msg += fmt::format(" Test {} of {} of PPB.ini's list.", listI + 1, nList);
        logger::info("{}", msg);
        return msg;
    }

    std::string Toggle(int a_by, bool* a_refused) {
        if (a_refused) *a_refused = false;
        const int run = g_runScript.load(std::memory_order_relaxed);
        if (run >= 0) {
            g_reqStop.store(a_by == kByIni ? 2 : 1, std::memory_order_release);
            std::string msg = fmt::format("PCWTEST: stopping '{}' at step {}/{} - every knob goes back in the next frame.", kScripts[run].name,
                                          g_runStep.load(std::memory_order_relaxed), kScripts[run].count - 1);
            logger::info("{}", msg);
            return msg;
        }
        if (const int pend = g_reqStart.exchange(-1, std::memory_order_acq_rel); pend >= 0) {
            std::string msg = fmt::format("PCWTEST: start of '{}' cancelled.", kScripts[pend].name);
            logger::info("{}", msg);
            return msg;
        }
        return RequestStart(a_by, a_refused);
    }

    std::string ToggleAb() {
        if (g_runScript.load(std::memory_order_relaxed) >= 0 || g_reqStart.load(std::memory_order_relaxed) >= 0) return Toggle(kByConsole, nullptr);
        if (PpbBreast::Softbody::BenchRunning()) {
            logger::info("PCWTEST REFUSED script=pcwab why=\"the breast bench 'hsbperf' is running - stop it first\"");
            return "PCWAB: the breast bench 'hsbperf' is running - stop it first.";
        }
        if (!PerfSys::HiggsRegistered()) {
            logger::info("PCWTEST REFUSED script=pcwab why=\"PPB's frame callback is not registered (HIGGS) - nothing can run\"");
            return "PCWAB: PPB's frame callback is not registered (HIGGS) - nothing can run.";
        }
        const int s = FindScript("pcwab");
        if (s < 0 || !g_info[s].usable) {
            const std::string why = s < 0 ? std::string("no such script") : fmt::format("'pcwab' is not usable - {}", g_info[s].why);
            logger::info("PCWTEST REFUSED script=pcwab why=\"{}\"", why);
            return "PCWAB: " + why;
        }
        g_reqListI.store(0, std::memory_order_relaxed);
        g_reqListN.store(0, std::memory_order_relaxed);
        g_reqStartBy.store(kByConsole, std::memory_order_relaxed);
        g_reqStart.store(s, std::memory_order_release);
        std::string msg = fmt::format("PCWAB: the PCW self-test - {} steps, about {}. It starts when you close the console: stand still where "
                                      "followers are in view. Type pcwab again to stop it.", kScripts[s].count - 1, About(g_info[s]));
        logger::info("{}", msg);
        return msg;
    }

    void SelectNext(bool a_quiet) {
        const int k = g_selNextReq.exchange(0, std::memory_order_acq_rel);
        if (k <= 0) return;
        const std::vector<std::string> names = ReadList();
        const int                      n     = static_cast<int>(names.size());
        if (n <= 1) return;
        int s = SelNow(n);
        for (int i = 0; i < k; ++i) {
            s = (s + 1) % n;
            ListLine(s, n, names[static_cast<std::size_t>(s)], "pcwnext");
        }
        g_sel.store(s, std::memory_order_relaxed);
        if (!a_quiet) Hud(fmt::format("PCW next test: '{}' ({} of {}) - type pcwtest", names[static_cast<std::size_t>(s)], s + 1, n));
    }

    void Tick() {
        const auto now = Clock::now();

        ContactAnswers(now);

        if (!g_abOnly.load(std::memory_order_relaxed)) {
            static Clock::time_point s_next{};
            static bool              s_have = false;
            static float             s_go   = 0.f;
            if (now >= s_next) {
                s_next = now + std::chrono::seconds(1);
                const float go = Ini::GetFloat("Diagnostics", "iTestSeqGo", 0.f);
                if (!s_have) {
                    s_have = true;
                    s_go   = go;
                } else if (go != s_go) {
                    s_go = go;
                    if (R.running || g_reqStart.load(std::memory_order_relaxed) >= 0 || go != 0.f) {
                        bool refused = false;
                        Toggle(kByIni, &refused);
                        if (refused) Hud("PCW test NOT started - see PPB.log");
                    }
                }
            }
        }
        auto* ui = RE::UI::GetSingleton();
        const bool paused = ui && ui->GameIsPaused();

        if (!R.running) {
            g_reqStop.store(0, std::memory_order_relaxed);
            g_reqNext.store(false, std::memory_order_relaxed);
            if (paused) return;

            if (g_selNextReq.load(std::memory_order_relaxed) > 0) SelectNext(g_reqStart.load(std::memory_order_relaxed) >= 0);
            if (g_reqStart.load(std::memory_order_acquire) < 0) return;
            const int s = g_reqStart.exchange(-1, std::memory_order_acq_rel);
            if (s >= 0) Start(s, g_reqStartBy.load(std::memory_order_relaxed), now);
            return;
        }

        {
            const int  stop  = g_reqStop.exchange(0, std::memory_order_acq_rel);
            const bool again = g_reqStart.exchange(-1, std::memory_order_acq_rel) >= 0;
            if (stop || again) {
                Finish(kAborted, stop == 2 ? "PPB.ini iTestSeqGo changed" : "console (pcwtest typed again)", now);
                return;
            }
        }

        const std::uint32_t saves = g_saves.load(std::memory_order_relaxed), loadBegins = g_loadBegins.load(std::memory_order_relaxed),
                            loadDones = g_loadDones.load(std::memory_order_relaxed), newGames = g_newGames.load(std::memory_order_relaxed);
        if (newGames != R.newGamesSeen) {
            Finish(kAborted, "a new game", now);
            return;
        }
        if (loadBegins != R.loadBeginsSeen && Cur().end != End::Load) {
            Event("load_begin", "expected=0");
            Finish(kAborted, "a game load the step did not ask for", now);
            return;
        }

        const double wall = Sec(R.lastTick, now);
        R.lastTick = now;
        const bool gap = wall >= kStallS;
        if (paused || gap) {
            if (!R.inStall) {
                R.inStall   = true;
                R.stallLen  = 0.0;
                R.stallBase = R.cPrev.moved + R.cPrev.destroyed;
            }
            R.stallLen += wall;
            if (paused) return;
        }
        RigWorld::SeqCounters c{};
        RigWorld::ReadSeqCounters(c);
        if (R.inStall) {
            R.inStall = false;
            if (!gap) R.stallLen += wall;
            ++R.stalls;
            if (R.stallLen > R.longestStall) R.longestStall = R.stallLen;
            Event("stall", fmt::format("len_s={:.2f}", R.stallLen));
            if (Cur().end == End::Door) {
                R.doorOpen  = true;
                R.doorBase  = R.stallBase;
                R.doorUntil = R.clock + kDoorS;
            }
        } else {
            R.clock += (std::min)(wall, kFrameCapS);
            const double ms = wall * 1000.0;
            ++R.frames;
            R.frameSumMs += ms;
            if (ms > R.frameMaxMs) R.frameMaxMs = ms;

            if (IsFarScript(Scr().name)) {
                RigWorld::FarTotals ft{};
                RigWorld::ReadFarTotals(ft);
                const std::uint64_t e = ft.on + ft.off;
                const std::uint64_t ne = e - g_farStep.seen, no = ft.off - g_farStep.offSeen;
                g_farStep.seen    = e;
                g_farStep.offSeen = ft.off;
                if (!g_farStep.firstDone) {
                    g_farStep.firstDone  = true;
                    g_farStep.firstMs    = ms;
                    g_farStep.firstEdges = ne;
                    g_farStep.firstOff   = no;
                }
                if (ne) {
                    ++g_farStep.edgeN;
                    g_farStep.edgeSum += ms;
                    g_farStep.edgeMax = (std::max)(g_farStep.edgeMax, ms);
                    if (no) {
                        ++g_farStep.retFrames;
                        g_farStep.retEdges += no;
                        g_farStep.retSum += ms;
                        if (ms > g_farStep.retMax) {
                            g_farStep.retMax  = ms;
                            g_farStep.retMaxN = static_cast<std::uint32_t>(no);
                        }
                        if (no > g_farStep.retMostN) g_farStep.retMostN = static_cast<std::uint32_t>(no);
                        if (g_farStep.retListN < kRetList) {
                            g_farStep.retMs[g_farStep.retListN] = static_cast<float>(ms);
                            g_farStep.retN[g_farStep.retListN]  = static_cast<std::uint32_t>(no);
                            ++g_farStep.retListN;
                        }
                    }
                } else {
                    ++g_farStep.plainN;
                    g_farStep.plainSum += ms;
                    g_farStep.plainMax = (std::max)(g_farStep.plainMax, ms);
                }
            }
            if (ms > 11.6) ++R.over116;
            if (ms > 22.3) ++R.over223;
            if (R.clock >= static_cast<double>(Cur().settleS)) {
                ++R.framesM;
                if (R.framesM == 1 && (std::strcmp(Scr().name, "pwab") == 0 || std::strcmp(Scr().name, "pwab2") == 0 || std::strcmp(Scr().name, "pwab3") == 0 ||
                                      std::strcmp(Scr().name, "pwab4") == 0 || std::strcmp(Scr().name, "pwab5") == 0 ||
                                      std::strcmp(Scr().name, "pwroom") == 0 || IsSeatScript(Scr().name) || IsB71s2Script(Scr().name))) {
                    RigWorld::ReadPwabTotals(g_pwT0);
                    if (IsFarScript(Scr().name)) {
                        RigWorld::ReadFarTotals(g_farT0);
                        FrameLanes::ReadLaneTotals(g_laneT0);
                    }
                    if (IsSeatScript(Scr().name)) {
                        if (R.step == 1) RigWorld::SeatRunReset();
                        RigWorld::ReadSeatTotals(g_seatT0);
                        FrameLanes::ReadLaneTotals(g_laneT0);
                        RigWorld::ReadJitterCounts(g_jitT0);
                        FrameLanes::ResetEmptyMin();
                    }
                }
                R.frameSumMsM += ms;
                if (ms > R.frameMaxMsM) R.frameMaxMsM = ms;
                ++R.frameBin[FrameBinOf(ms)];
            }
        }

        if (saves != R.savesSeen) {
            R.saves += static_cast<int>(saves - R.savesSeen);
            R.savesSeen = saves;
            Event("save", fmt::format("n={} ago_s={:.2f}", saves, static_cast<double>(NowMs() - g_saveAtMs.load(std::memory_order_relaxed)) / 1000.0));
        }
        if (loadBegins != R.loadBeginsSeen) {
            R.loadBeginsSeen = loadBegins;
            R.loadBegan      = true;
            Event("load_begin", "expected=1");
        }
        if (loadDones != R.loadDonesSeen) {
            R.loadDonesSeen = loadDones;
            R.loadDone      = R.loadBegan;
            Event("load_done", "");
        }
        if (const unsigned parses = ObjectHold::TuneParseCount(); parses != R.parsesSeen) {
            R.parsesSeen = parses;
            ++R.reparses;
            Event("reparse", fmt::format("parses={} held={}", parses, ObjectHold::TuneHoldCount()));
        }
        if (c.downEdges != R.cPrev.downEdges) {
            Event("down", fmt::format("n={}", c.downEdges));
            if (!R.sawDown && c.downEdges > R.c0.downEdges) {
                R.sawDown  = true;
                R.upAtDown = c.upEdges;
            }
        }
        if (c.upEdges != R.cPrev.upEdges) Event("up", fmt::format("n={}", c.upEdges));
        if (c.shifted != R.cPrev.shifted) Event("origin_shift", fmt::format("n={}", c.shifted));
        if (R.doorOpen) {
            if (c.moved + c.destroyed > R.doorBase) {
                R.doorOpen = false;
                R.doorSeen = true;
                Event("door", fmt::format("moved={} destroyed={}", c.moved, c.destroyed));
            } else if (R.clock > R.doorUntil)
                R.doorOpen = false;
        }

        {
            Faults f;
            ReadFaults(c, f);
            for (int i = 0; i < kFaults; ++i)
                if (f.v[i] > R.fPrev.v[i] && (Scr().faults & (1u << i))) {
                    logger::warn("PCWTEST FAULT run={} step={:02}/{:02} name={} what={} was={} now={}", R.no, R.step, R.last, Cur().name,
                                 kFaultName[i], R.fPrev.v[i], f.v[i]);
                    Finish(kFault, nullptr, now);
                    return;
                }
            R.fPrev = f;
        }
        R.cPrev = c;

        bool slowTick = false;
        if (R.clock >= R.nextCrowd) {
            slowTick = true;
            R.nextCrowd += kCrowdS;
            RigWorld::CrowdNpc who[kCrowdList];
            const int   n = RigWorld::ReadCrowd(who, kCrowdList);
            float       nearU = -1.f, farU = -1.f, pairMin = -1.f, pairMax = -1.f;
            std::string list;
            for (int i = 0; i < n; ++i) {
                const RigWorld::CrowdNpc& w = who[i];
                if (nearU < 0.f || w.toPlayerU < nearU) nearU = w.toPlayerU;
                if (w.toPlayerU > farU) farU = w.toPlayerU;
                if (w.toNearestU >= 0.f) {
                    if (pairMin < 0.f || w.toNearestU < pairMin) pairMin = w.toNearestU;
                    if (w.toNearestU > pairMax) pairMax = w.toNearestU;
                }
                list += fmt::format("{}{:08X}:{:.0f}/{:.0f}", i ? " " : "", w.id, w.toPlayerU, w.toNearestU);
            }
            logger::info("PCWTEST CROWD run={} step={:02}/{:02} name={} t_s={:.1f} n={} near_u={:.0f} far_u={:.0f} pair_min_u={:.0f} "
                         "pair_max_u={:.0f} who=[{}]", R.no, R.step, R.last, Cur().name, Sec(R.t0, now), n, nearU, farU, pairMin, pairMax, list);

            RigWorld::FightNpc   fwho[kFightList];
            RigWorld::FightCount fc{};
            const int   fn = RigWorld::ReadFight(fwho, kFightList, fc);

            R.sitNow    = fc.sitNow;
            R.inFurnNow = fc.inFurnNow;
            if (!R.furnHave) {
                R.furnHave = true;
                R.sit0     = fc.sitNow;
                R.furn0    = fc.inFurnNow;
            }
            std::string flist;
            for (int i = 0; i < fn; ++i)
                flist += fmt::format("{}{:08X}:{}{}{}", i ? " " : "", fwho[i].id, fwho[i].state == 2 ? 'x' : (fwho[i].state == 1 ? 'd' : 'u'),
                                     fwho[i].inCombat ? "!" : "", fwho[i].covered ? "" : "~");
            logger::info("PCWTEST FIGHT run={} step={:02}/{:02} name={} t_s={:.1f} npcs={} up={} down={} dead={} in_combat={} player_dead={} "
                         "who=[{}]", R.no, R.step, R.last, Cur().name, Sec(R.t0, now), fc.npcs, fc.up, fc.down, fc.dead, fc.inCombat,
                         fc.playerDead ? 1 : 0, flist);

            if (K.now.live && !K.now.over) ContactNear(now);

            if ((Cur().need == kNeedSeated || Cur().need == kNeedSeatedHf) && !R.stepVoid && R.subjHave) {
                const Seat s = ReadSeatId(R.subjId);
                if (!s.loaded || s.sit != 3 || s.furn != R.subjFurn) {
                    R.stepVoid = true;
                    const std::string why = !s.loaded ? std::string("subject is not loaded any more")
                                          : s.sit != 3 ? fmt::format("subject left her seat (sit {})", s.sit)
                                                       : fmt::format("subject sits in another seat (furn {:08X}, latched {:08X})", s.furn, R.subjFurn);
                    logger::info("PCWTEST VOID run={} step={:02}/{:02} name={} t_s={:.1f} why=\"{} at step_s={:.1f}\"", R.no, R.step, R.last, Cur().name,
                                 Sec(R.t0, now), why, R.clock);
                    Hud(fmt::format("PCW {}/{}: {} stood up - step void", R.step, R.last, R.subjName));
                }
            }
        }

        if (R.subjHave && !R.subjLeft) {
            const Seat ls = ReadSeatId(R.subjId);
            if (!ls.loaded || ls.sit != 3 || ls.furn != R.subjFurn) {
                R.subjLeft = true;
                logger::info("PCWTEST SUBJECT LEFT run={} step={:02}/{:02} name={} t_s={:.1f} id={:08X} who='{}' sit={} furn={:08X} (latched {:08X}) - her next sit is a "
                             "new one", R.no, R.step, R.last, Cur().name, Sec(R.t0, now), R.subjId, ls.loaded ? ls.name : R.subjName, ls.sit, ls.furn, R.subjFurn);
            }
        }

        if (Cur().end == End::SitSubject && !R.subjHave) SubjectTick(slowTick, now);

        if (K.now.live) ContactRun(now);

        const Step& st = Cur();
        const char* by = nullptr;
        if (g_reqNext.exchange(false, std::memory_order_acq_rel)) {
            Event("next", "");
            by = "next";
        } else {
            switch (st.end) {
            case End::Time:        if (R.clock >= st.holdS) by = "time"; break;
            case End::Stall:       if (R.longestStall >= st.argS) by = "stall"; break;
            case End::DownUp:      if (R.sawDown && c.upEdges > R.upAtDown) by = "downup"; break;
            case End::Door:        if (R.doorSeen) by = "door"; break;
            case End::OriginShift: if (c.shifted > R.c0.shifted) by = "origin_shift"; break;
            case End::Load:        if (R.loadDone) by = "load"; break;
            case End::Contact:     if (K.now.over) by = K.now.finished ? "contact" : "contact_stopped"; break;

            case End::Next:        break;
            case End::Sit:         if (R.furnHave && R.sitNow > R.sit0) by = "sit"; break;
            case End::Up:          if (R.furnHave && (R.inFurnNow < R.furn0 || R.inFurnNow == 0)) by = "up"; break;
            case End::SitSubject:  if (R.subjReady) by = "sit_subject"; break;
            case End::Hard:        if (PpbShlong::PlayerOneBody()) by = "hard"; break;
            }
            if (!by && st.end != End::Time && R.clock >= st.holdS) by = "fallback";
        }
        if (!by) {
            if (st.end != End::Time && R.clock >= R.nextRepeat) {
                R.nextRepeat += kRepeatS;
                Hud(fmt::format("PCW {}/{}: {}", R.step, R.last, st.prompt ? st.prompt : "stand still"));
            }
            return;
        }
        EndStep(by, c, now);
        Advance(now, c);
    }

}  // namespace

    static void ReadDllIdentity() {
        if (HMODULE h = nullptr; ::GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                                       reinterpret_cast<LPCSTR>(&Arm), &h) && h) {
            char path[MAX_PATH]{};
            if (::GetModuleFileNameA(h, path, MAX_PATH)) {
                WIN32_FILE_ATTRIBUTE_DATA fad{};
                if (::GetFileAttributesExA(path, GetFileExInfoStandard, &fad))
                    g_dllSize = (static_cast<std::uint64_t>(fad.nFileSizeHigh) << 32) | fad.nFileSizeLow;
            }
            auto* base = reinterpret_cast<const std::uint8_t*>(h);
            auto* dos  = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
            if (dos->e_magic == IMAGE_DOS_SIGNATURE) {
                auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
                if (nt->Signature == IMAGE_NT_SIGNATURE) g_dllStamp = nt->FileHeader.TimeDateStamp;
            }
        }
    }

    void Arm(const char* a_donorTest, const char* a_donorNext) {
        g_donorTest = a_donorTest;
        g_donorNext = a_donorNext;
        int         knobs = 0, steps = 0, bad = 0;
        std::string detail;
        for (int i = 0; i < kNumScripts; ++i) {
            bad   += Check(kScripts[i], g_info[i]);
            knobs += g_info[i].knobs;
            steps += kScripts[i].count;
            if (!g_info[i].usable) detail += fmt::format(" | '{}' is NOT USABLE: {}", kScripts[i].name, g_info[i].why);
        }
        std::string list;
        for (int i = 0; i < kNumScripts; ++i) {
            const Info& n = g_info[i];
            list += fmt::format("{}{} {} steps {:.0f} s", i ? "; " : "", kScripts[i].name, kScripts[i].count - 1, n.plannedS);
            if (n.waits) list += fmt::format(" + {} wait(s)", n.waits);
        }

        const std::vector<std::string> names = ReadList();
        const char*                    name  = names[0].c_str();
        const std::string selected = FindScript(name) >= 0 ? std::string(kScripts[FindScript(name)].name) : Token(name) + "(no-such-script)";
        std::string       listText;
        if (names.size() > 1) {
            for (const std::string& nm : names)
                listText += (listText.empty() ? " list=[" : ",") + (FindScript(nm.c_str()) >= 0 ? nm : Token(nm.c_str()) + "(no-such-script)");
            listText += "]";
        }
        ReadDllIdentity();
        if (!a_donorTest)
            detail += " | no vanilla console command was free for 'pcwtest': start a script with PPB.ini [Diagnostics] iTestSeqGo (change the "
                      "number while the game runs)";
        logger::info("PCWTEST ARMED scripts={} [{}] selected={}{} pcwtest={} pcwnext={} | {} knob(s) of {} script step(s) checked, {} bad{}",
                     kNumScripts, list, selected, listText, a_donorTest ? a_donorTest : "none", a_donorNext ? a_donorNext : "none", knobs, steps, bad, detail);
        if (names.size() > 1) ListLine(0, static_cast<int>(names.size()), names[0], "start of session");
        g_armed.store(true, std::memory_order_release);
    }

    void ConsoleToggle(char* a_out, std::size_t a_outSz) {
        const std::string msg = g_armed.load(std::memory_order_acquire) ? Toggle(kByConsole, nullptr)
                                                                        : std::string("PCWTEST: not armed (PPB.ini [Diagnostics] bTestSeq is not 1).");
        if (a_out && a_outSz) std::snprintf(a_out, a_outSz, "%s", msg.c_str());
    }

    void ConsoleNext(char* a_out, std::size_t a_outSz) {
        std::string msg;
        if (const int run = g_runScript.load(std::memory_order_relaxed); run >= 0 && g_armed.load(std::memory_order_acquire)) {
            g_reqNext.store(true, std::memory_order_release);
            msg = fmt::format("PCWTEST: ending step {}/{} of '{}' now.", g_runStep.load(std::memory_order_relaxed), kScripts[run].count - 1,
                              kScripts[run].name);
        } else {

            std::vector<std::string> names;
            if (g_armed.load(std::memory_order_acquire)) names = ReadList();
            const int n = static_cast<int>(names.size());
            if (n > 1) {
                const int pend = g_selNextReq.fetch_add(1, std::memory_order_acq_rel) + 1;
                const int s    = (SelNow(n) + pend) % n;
                msg = fmt::format("PCWTEST: next test '{}' ({} of {}) - it is selected when you close the console. Type pcwtest to start it.",
                                  names[static_cast<std::size_t>(s)], s + 1, n);
            } else
                msg = "PCWTEST: no script runs - pcwnext does nothing.";
        }
        logger::info("{}", msg);
        if (a_out && a_outSz) std::snprintf(a_out, a_outSz, "%s", msg.c_str());
    }

    void ArmAb(const char* a_donorAb) {
        g_donorAb = a_donorAb;
        const int s = FindScript("pcwab");
        if (s < 0) return;
        const bool full = g_armed.load(std::memory_order_acquire);
        if (!full) Check(kScripts[s], g_info[s]);
        ReadDllIdentity();
        const Info& n = g_info[s];
        logger::info("PCWAB: {} | the PCW self-test '{}': {} steps, about {}{}{}",
                     a_donorAb ? fmt::format("type 'pcwab' (console command on donor '{}')", a_donorAb)
                               : std::string("no vanilla console command was free for 'pcwab' - the self-test cannot be started this session"),
                     kScripts[s].name, kScripts[s].count - 1, About(n), n.usable ? "" : fmt::format(" - NOT USABLE: {}", n.why),
                     full ? " (the sequencer is armed: pcwtest runs every script)" : " (it arms at its first use, for this script only)");
    }

    void ConsoleAb(char* a_out, std::size_t a_outSz) {
        if (!g_armed.load(std::memory_order_acquire)) {
            g_abOnly.store(true, std::memory_order_relaxed);
            g_armed.store(true, std::memory_order_release);
        }
        const std::string msg = ToggleAb();
        if (a_out && a_outSz) std::snprintf(a_out, a_outSz, "%s", msg.c_str());
    }

    void OnFrame() {
        if (!g_armed.load(std::memory_order_relaxed)) return;
        Tick();
    }

    void OnSkseMessage(std::uint32_t a_type) {
        if (!g_armed.load(std::memory_order_relaxed)) return;
        switch (a_type) {
        case SKSE::MessagingInterface::kSaveGame:
            g_saveAtMs.store(NowMs(), std::memory_order_relaxed);
            g_saves.fetch_add(1, std::memory_order_relaxed);
            break;

        case SKSE::MessagingInterface::kPreLoadGame:  g_loadBegins.fetch_add(1, std::memory_order_relaxed); StandLink::Forget(); break;
        case SKSE::MessagingInterface::kNewGame:      g_newGames.fetch_add(1, std::memory_order_relaxed);   StandLink::Forget(); break;
        case SKSE::MessagingInterface::kPostLoadGame: g_loadDones.fetch_add(1, std::memory_order_relaxed);  break;
        default: break;
        }
    }

    bool Running() { return g_runScript.load(std::memory_order_relaxed) >= 0; }

}
