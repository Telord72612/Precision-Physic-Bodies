// BreastTuning.cpp - the breast's tuning values
#include "BreastTuning.h"
#include "../UserSettings.h"

namespace ObjectHold { int SbStaleSkinDisk(); }

namespace PpbBreast::Tuning {

    namespace {
        Values g_v;
        std::filesystem::file_time_type g_stamp{};
        bool g_everRead = false;

        const std::filesystem::path kPaths[] = {
            "D:/Games/My Skyrim/mods/Precision Physic Bodies/SKSE/Plugins/PPB_tuning.txt",
            "Data/SKSE/Plugins/PPB_tuning.txt" };
        std::filesystem::path g_path;

        struct Key { const char* name; float Values::* field; bool rebuild; float lo, hi; };
        constexpr Key kKeys[] = {

            { "sbLog", &Values::log, false, 0.f, 2.f },
            { "sbScanEveryFrames", &Values::scanEveryFrames, false, 1.f, 600.f },
            { "sbStatsEveryFrames", &Values::statsEveryFrames, false, 0.f, 100000.f },
            { "sbMaxLinVel", &Values::maxLinVel, true, 0.5f, 200.f },
            { "sbMaxAngVel", &Values::maxAngVel, true, 0.5f, 500.f },
            { "sbCollideEveryOther", &Values::collideEveryOther, false, 0.f, 2.f },
            { "sbLod", &Values::lod, false, 0.f, 1.f },
            { "sbLodFullU", &Values::lodFullU, false, 0.f, 100000.f },
            { "sbLodHalfU", &Values::lodHalfU, false, 0.f, 100000.f },
            { "sbOcc", &Values::occ, false, 0.f, 2.f },
            { "sbOccNearU", &Values::occNearU, false, 0.f, 100000.f },
            { "sbOccMarginU", &Values::occMarginU, false, 0.f, 1000.f },
            { "sbOccEveryFrames", &Values::occEveryFrames, false, 1.f, 120.f },
            { "sbOccHalfSec", &Values::occHalfSec, false, 0.1f, 600.f },
            { "sbOccFreezeSec", &Values::occFreezeSec, false, 0.1f, 600.f },
            { "sbSnapDistU", &Values::snapDistU, false, 1.f, 10000.f },

            { "sbEnabled", &Values::sbEnabled, false, 0.f, 1.f },
            { "sbAuto", &Values::sbAuto, false, 0.f, 1.f },
            { "sbBuildsPerScan", &Values::sbBuildsPerScan, false, 0.f, 16.f },
            { "sbTestItem", &Values::sbTestItem, false, 0.f, 1.f },
            { "sbShape", &Values::sbShape, false, 0.f, 1.f },
            { "sbShapeHz", &Values::sbShapeHz, false, 0.f, 30.f },
            { "sbShapeDamping", &Values::sbShapeDamping, false, 0.f, 3.f },
            { "sbShapeBeta", &Values::sbShapeBeta, false, 0.f, 1.f },
            { "sbJiggleUpHz", &Values::sbJiggleUpHz, false, 0.f, 30.f },
            { "sbJiggleDownHz", &Values::sbJiggleDownHz, false, 0.f, 30.f },
            { "sbJiggleSideHz", &Values::sbJiggleSideHz, false, 0.f, 30.f },
            { "sbJiggleOutHz", &Values::sbJiggleOutHz, false, 0.f, 30.f },
            { "sbJiggleInHz", &Values::sbJiggleInHz, false, 0.f, 30.f },
            { "sbJiggleDamping", &Values::sbJiggleDamping, false, 0.f, 3.f },
            { "sbJiggleStiffDamping", &Values::sbJiggleStiffDamping, false, 0.f, 3.f },
            { "sbJiggleMult", &Values::sbJiggleMult, false, 0.05f, 10.f },
            { "sbJiggleFirmU", &Values::sbJiggleFirmU, false, 0.f, 20.f },
            { "sbFitBones", &Values::sbFitBones, false, 0.f, 1.f },
            { "sbChainTilt", &Values::sbChainTilt, false, 0.f, 2.f },
            { "sbChainSpread", &Values::sbChainSpread, false, 0.f, 2.f },
            { "sbChainAlso", &Values::sbChainAlso, true, 0.f, 1.f },
            { "sbFitAnyFamily", &Values::sbFitAnyFamily, true, 0.f, 1.f },
            { "sbTopHz", &Values::sbTopHz, false, 0.1f, 10.f },
            { "sbBottomLift", &Values::sbBottomLift, false, 0.1f, 10.f },
            { "sbBreastMass", &Values::sbBreastMass, true, 0.f, 100.f },
            { "sbStarJoints", &Values::sbStarJoints, true, 0.f, 1.f },
            { "sbRingLinks", &Values::sbRingLinks, true, 0.f, 1.f },
            { "sbStarLinks", &Values::sbStarLinks, true, 0.f, 1.f },
            { "sbRingLinkStrength", &Values::sbRingLinkStrength, true, 0.01f, 1.f },
            { "sbStarLinkStrength", &Values::sbStarLinkStrength, true, 0.01f, 1.f },
            { "sbRingLinkRings", &Values::sbRingLinkRings, true, 0.f, 3.f },
            { "sbCoreLog", &Values::sbCoreLog, false, 0.f, 1.f },
            { "sbCoreGapTop", &Values::sbCoreGapTop, false, 0.f, 10.f },
            { "sbCoreGapBottom", &Values::sbCoreGapBottom, false, 0.f, 10.f },
            { "sbCoreGapNipple", &Values::sbCoreGapNipple, false, 0.f, 10.f },
            { "sbCoreBack", &Values::sbCoreBack, false, 0.f, 10.f },
            { "sbBaseRise", &Values::sbBaseRise, true, 0.f, 0.9f },
            { "sbNippleScale", &Values::sbNippleScale, true, 0.1f, 1.f },
            { "sbSphereOverlap", &Values::sbSphereOverlap, true, 0.f, 2.f },
            { "sbHubHz", &Values::sbHubHz, false, 0.f, 30.f },
            { "sbSpokeHz", &Values::sbSpokeHz, false, 0.f, 30.f },
            { "sbDamping", &Values::sbDamping, false, 0.f, 3.f },
            { "sbRingJoints", &Values::sbRingJoints, true, 0.f, 1.f },
            { "sbStrandCone", &Values::sbStrandCone, true, 0.1f, 5.f },
            { "sbNetHz", &Values::sbNetHz, false, 0.f, 30.f },
            { "sbCoreHz", &Values::sbCoreHz, false, 0.f, 30.f },
            { "sbShellRadius", &Values::sbShellRadius, true, 0.1f, 3.5f },
            { "sbShellLength", &Values::sbShellLength, true, 0.f, 4.f },
            { "sbCore", &Values::sbCore, true, 0.f, 1.f },

            { "sbBall", &Values::sbBall, true, 0.f, 1.f },
            { "sbBallGapTop", &Values::sbBallGapTop, true, 0.f, 0.9f },
            { "sbBallGapBottom", &Values::sbBallGapBottom, true, 0.f, 0.9f },
            { "sbBallGapInner", &Values::sbBallGapInner, true, 0.f, 0.9f },
            { "sbBallGapOuter", &Values::sbBallGapOuter, true, 0.f, 0.9f },
            { "sbBallGapFront", &Values::sbBallGapFront, true, 0.f, 0.9f },
            { "sbBallMinChildU", &Values::sbBallMinChildU, true, 0.05f, 2.f },
            { "sbBallMass", &Values::sbBallMass, true, 0.1f, 60.f },
            { "sbBallHz", &Values::sbBallHz, false, 0.2f, 12.f },
            { "sbBallDamping", &Values::sbBallDamping, false, 0.f, 2.f },
            { "sbBallCarry", &Values::sbBallCarry, false, 0.f, 1.f },
            { "sbBallInertiaMult", &Values::sbBallInertiaMult, true, 1.f, 1000.f },
            { "sbNipplePinned", &Values::sbNipplePinned, true, 0.f, 1.f },
            { "sbStrutStage", &Values::sbStrutStage, true, 0.f, 3.f },
            { "sbStrutRadius", &Values::sbStrutRadius, true, 0.1f, 1.5f },
            { "sbCoreFrac", &Values::sbCoreFrac, true, 0.2f, 0.95f },
            { "sbConeMult", &Values::sbConeMult, true, 0.f, 10.f },
            { "sbTwistMult", &Values::sbTwistMult, true, 0.f, 20.f },
            { "sbShellBackBase", &Values::sbShellBackBase, true, 0.f, 20.f },
            { "sbShellInBase", &Values::sbShellInBase, true, -5.f, 5.f },
            { "sbShellBackMid", &Values::sbShellBackMid, true, 0.f, 20.f },
            { "sbShellInMid", &Values::sbShellInMid, true, -5.f, 5.f },
            { "sbShellPivotBase", &Values::sbShellPivotBase, true, 0.f, 1.f },
            { "sbShellPivotMid", &Values::sbShellPivotMid, true, 0.f, 1.f },
            { "sbConeMode", &Values::sbConeMode, true, -1.f, 1.f },
            { "sbLimitTau", &Values::sbLimitTau, true, 0.f, 1.f },
            { "sbJointFriction", &Values::sbJointFriction, true, 0.f, 10.f },
            { "sbRestitution", &Values::sbRestitution, true, -1.f, 1.f },
            { "sbLiveFit", &Values::sbLiveFit, true, 0.f, 1.f },
            { "sbLodForce", &Values::sbLodForce, false, -1.f, 2.f },
            { "sbMassMult", &Values::sbMassMult, true, 0.01f, 100.f },
            { "sbInertiaMult", &Values::sbInertiaMult, true, 0.01f, 1000.f },
            { "sbGravityMult", &Values::sbGravityMult, true, 0.f, 20.f },
            { "sbBodyDamping", &Values::sbBodyDamping, true, 0.f, 20.f },
            { "sbClothingHz", &Values::sbClothingHz, false, 0.1f, 10.f },
            { "sbClothingCone", &Values::sbClothingCone, true, 0.05f, 2.f },
            { "sbLightHz", &Values::sbLightHz, false, 0.1f, 10.f },
            { "sbLightCone", &Values::sbLightCone, true, 0.05f, 2.f },
            { "sbHeavyFreeze", &Values::sbHeavyFreeze, false, 0.f, 1.f },
            { "sbCombatQuarter", &Values::sbCombatQuarter, false, 0.f, 1.f },
            { "sbCollideWorld", &Values::sbCollideWorld, false, 0.f, 1.f },
            { "sbCollideActors", &Values::sbCollideActors, false, 0.f, 1.f },
            { "sbCollideOwn", &Values::sbCollideOwn, false, 0.f, 1.f },
            { "sbCollideHands", &Values::sbCollideHands, false, 0.f, 1.f },
            { "sbCollideHair", &Values::sbCollideHair, false, 0.f, 1.f },
            { "sbCollideWandHead", &Values::sbCollideWandHead, false, 0.f, 1.f },
            { "sbHairRatio", &Values::sbHairRatio, false, 0.f, 2.f },
            { "sbBreastVsBreast", &Values::sbBreastVsBreast, false, -1.f, 1.f },

            { "sbWorld", &Values::sbWorld, true, 0.f, 2.f },
            { "sbPrivThreads", &Values::sbPrivThreads, false, 0.f, 32.f },
            { "sbPrivStepHz", &Values::sbPrivStepHz, false, 10.f, 1000.f },
            { "sbPrivMaxSteps", &Values::sbPrivMaxSteps, false, 1.f, 8.f },
            { "sbPrivCopies", &Values::sbPrivCopies, false, 0.f, 1.f },
            { "sbTestRig", &Values::sbTestRig, true, 0.f, 1.f },
            { "sbTestRigHands", &Values::sbTestRigHands, false, 0.f, 1.f },

            { "sbCopyDynamic", &Values::sbCopyDynamic, false, 0.f, 1.f },
            { "sbCopyWeld", &Values::sbCopyWeld, false, 0.05f, 1.f },
            { "sbCopyMassScale", &Values::sbCopyMassScale, false, 0.05f, 10.f },
            { "sbCopyMassMin", &Values::sbCopyMassMin, false, 0.05f, 10.f },
            { "sbCopyMassMax", &Values::sbCopyMassMax, false, 0.1f, 20.f },
            { "sbCopyVelAdd", &Values::sbCopyVelAdd, false, 0.f, 10.f },
            { "sbCopyVelMax", &Values::sbCopyVelMax, false, 0.5f, 15.f },
            { "sbCopyGate", &Values::sbCopyGate, false, 0.f, 1.f },
            { "sbCopyGateShallowU", &Values::sbCopyGateShallowU, false, 0.f, 5.f },
            { "sbCopyGateSlowU", &Values::sbCopyGateSlowU, false, 0.f, 200.f },
            { "sbCopyJumpU", &Values::sbCopyJumpU, false, 1.f, 100.f },
            { "sbCopyJumpPlayerU", &Values::sbCopyJumpPlayerU, false, 1.f, 100.f },
            { "sbPrivMaxStepsFast", &Values::sbPrivMaxStepsFast, false, 0.f, 8.f },
            { "sbWcShape", &Values::sbWcShape, true, 1.f, 3.f },
            { "sbWcGap", &Values::sbWcGap, true, 0.f, 0.5f },
            { "sbWcGapBottom", &Values::sbWcGapBottom, true, 0.f, 0.5f },
            { "sbWcCentreR", &Values::sbWcCentreR, true, 0.05f, 1.f },
            { "sbWcMassKg", &Values::sbWcMassKg, true, 1.f, 19.f },
            { "sbWcWeld", &Values::sbWcWeld, false, 0.05f, 1.f },
            { "sbWcHair", &Values::sbWcHair, false, 0.f, 1.f },
            { "sbWcCloth", &Values::sbWcCloth, false, 0.f, 1.f },
            { "sbWcChains", &Values::sbWcChains, false, 0.f, 1.f },
            { "sbWcOutside", &Values::sbWcOutside, true, 0.f, 0.5f },
            { "sbWcCover", &Values::sbWcCover, true, 0.f, 1.f },
            { "sbWcScale", &Values::sbWcScale, true, 0.2f, 1.5f },
            { "sbWcWorn", &Values::sbWcWorn, true, 0.f, 4.f },
            { "sbWcWornReachU", &Values::sbWcWornReachU, true, 0.f, 6.f },

            { "sbWcCentreUpU", &Values::sbWcCentreUpU, true, -5.f, 5.f },
            { "sbWcCentreOutU", &Values::sbWcCentreOutU, true, -5.f, 5.f },
            { "sbWcCentreFwdU", &Values::sbWcCentreFwdU, true, -5.f, 5.f },
            { "sbWcUpperUpU", &Values::sbWcUpperUpU, true, -5.f, 5.f },
            { "sbWcUpperOutU", &Values::sbWcUpperOutU, true, -5.f, 5.f },
            { "sbWcUpperFwdU", &Values::sbWcUpperFwdU, true, -5.f, 5.f },
            { "sbWcLowerUpU", &Values::sbWcLowerUpU, true, -5.f, 5.f },
            { "sbWcLowerOutU", &Values::sbWcLowerOutU, true, -5.f, 5.f },
            { "sbWcLowerFwdU", &Values::sbWcLowerFwdU, true, -5.f, 5.f },
            { "sbShellOtherArms", &Values::sbShellOtherArms, false, 0.f, 1.f },
            { "sbOtherArmsGate", &Values::sbOtherArmsGate, false, 0.f, 1.f },
            { "sbWcSkipRows", &Values::sbWcSkipRows, false, 0.f, 8.f },
            { "sbShellOwnArms", &Values::sbShellOwnArms, false, 0.f, 1.f },
            { "sbShellOwnUpperArms", &Values::sbShellOwnUpperArms, false, 0.f, 1.f },
            { "sbHandOver", &Values::sbHandOver, false, 0.f, 1.f },
            { "sbWrite", &Values::sbWrite, false, 0.f, 1.f },
            { "sbBenchSeconds", &Values::sbBenchSeconds, false, 5.f, 120.f },
            { "sbBenchSettleS", &Values::sbBenchSettleS, false, 1.f, 20.f },
            { "sbBenchNow", &Values::sbBenchNow, false, 0.f, 1.f },

            { "sbDepthBaseTop", &Values::sbDepthBaseTop, true, -3.f, 3.f },
            { "sbDepthBaseTopOut", &Values::sbDepthBaseTopOut, true, -3.f, 3.f },
            { "sbDepthBaseOut", &Values::sbDepthBaseOut, true, -3.f, 3.f },
            { "sbDepthBaseBotOut", &Values::sbDepthBaseBotOut, true, -3.f, 3.f },
            { "sbDepthBaseBot", &Values::sbDepthBaseBot, true, -3.f, 3.f },
            { "sbDepthBaseBotIn", &Values::sbDepthBaseBotIn, true, -3.f, 3.f },
            { "sbDepthBaseIn", &Values::sbDepthBaseIn, true, -3.f, 3.f },
            { "sbDepthBaseTopIn", &Values::sbDepthBaseTopIn, true, -3.f, 3.f },
            { "sbDepthMidTop", &Values::sbDepthMidTop, true, -3.f, 3.f },
            { "sbDepthMidTopOut", &Values::sbDepthMidTopOut, true, -3.f, 3.f },
            { "sbDepthMidOut", &Values::sbDepthMidOut, true, -3.f, 3.f },
            { "sbDepthMidBotOut", &Values::sbDepthMidBotOut, true, -3.f, 3.f },
            { "sbDepthMidBot", &Values::sbDepthMidBot, true, -3.f, 3.f },
            { "sbDepthMidBotIn", &Values::sbDepthMidBotIn, true, -3.f, 3.f },
            { "sbDepthMidIn", &Values::sbDepthMidIn, true, -3.f, 3.f },
            { "sbDepthMidTopIn", &Values::sbDepthMidTopIn, true, -3.f, 3.f },
            { "sbDepthTipTop", &Values::sbDepthTipTop, true, -3.f, 3.f },
            { "sbDepthTipTopOut", &Values::sbDepthTipTopOut, true, -3.f, 3.f },
            { "sbDepthTipOut", &Values::sbDepthTipOut, true, -3.f, 3.f },
            { "sbDepthTipBotOut", &Values::sbDepthTipBotOut, true, -3.f, 3.f },
            { "sbDepthTipBot", &Values::sbDepthTipBot, true, -3.f, 3.f },
            { "sbDepthTipBotIn", &Values::sbDepthTipBotIn, true, -3.f, 3.f },
            { "sbDepthTipIn", &Values::sbDepthTipIn, true, -3.f, 3.f },
            { "sbDepthTipTopIn", &Values::sbDepthTipTopIn, true, -3.f, 3.f },

            { "sbCapPublish", &Values::sbCapPublish, true, 0.f, 1.f },
            { "sbCapBackU", &Values::sbCapBackU, true, 0.f, 12.f },
            { "sbCapUpU", &Values::sbCapUpU, true, -6.f, 6.f },
            { "sbCapInU", &Values::sbCapInU, true, -6.f, 6.f },
            { "sbL3GapTop", &Values::sbL3GapTop, true, 0.f, 0.9f },
            { "sbL3GapBottom", &Values::sbL3GapBottom, true, 0.f, 0.9f },
            { "sbL3GapInner", &Values::sbL3GapInner, true, 0.f, 0.9f },
            { "sbL3GapOuter", &Values::sbL3GapOuter, true, 0.f, 0.9f },
            { "sbL3GapFront", &Values::sbL3GapFront, true, 0.f, 0.9f },
            { "sbCapNipExclU", &Values::sbCapNipExclU, true, 0.f, 4.f },
            { "sbCapWallBehindU", &Values::sbCapWallBehindU, true, 0.f, 3.f },
            { "sbCapMinR", &Values::sbCapMinR, true, 0.3f, 4.f },
            { "sbCapAxisBody", &Values::sbCapAxisBody, true, 0.f, 1.f },
            { "sbCapSlideFirst", &Values::sbCapSlideFirst, true, 0.f, 1.f },
            { "sbCapBall", &Values::sbCapBall, true, 0.f, 1.f },
            { "sbCapBallT", &Values::sbCapBallT, true, 0.f, 0.95f },
        };

        struct Retired { const char* name; const char* note; bool said; };
        Retired g_retired[] = {
            { "sbCapFrac",        "the C11/C12 rule is sbCapBackU / sbCapUpU / sbCapInU + the sbL3Gap* location gaps now", false },
            { "sbBallGapFrac",    "the core's gap is BY LOCATION now: sbBallGapTop / Bottom / Inner / Outer / Front (handover 64)", false },
            { "sbCapTopGapFrac",  "layer 3's gaps are sbL3GapTop / Bottom / Inner / Outer / Front now (handover 64)", false },
            { "sbCapBotGapFrac",  "layer 3's gaps are sbL3GapTop / Bottom / Inner / Outer / Front now (handover 64)", false },
            { "sbCapTiltDownDeg", "the axis is set by sbCapBackU / sbCapUpU / sbCapInU now", false },
            { "sbCapTiltOutDeg",  "the axis is set by sbCapBackU / sbCapUpU / sbCapInU now", false },
            { "sbCapLiftU",       "the capsule is placed by the mound fit now (no lift)", false },
            { "sbCoreMass",       "it was never read - the masses are sbBreastMass x her size and the core is sbBallMass (handover 79)", false },

            { "sbWcPushBack",     "T3b: the World Collider is a follower that meets the Havok rigs only (spec J) - it never pushes the breast", false },
            { "sbWcFollowJiggle", "T3b: the World Collider is a follower that meets the Havok rigs only (spec J) - it always follows the whole breast", false },
            { "sbWcWorld",        "T3b: the World Collider is a follower that meets the Havok rigs only (spec J) - never the world / loose clutter", false },
            { "sbWcActors",       "T3b: the World Collider is a follower that meets the Havok rigs only (spec J) - never other actors / the player", false },
            { "sbWcOwnBody",      "T3b: the World Collider is a follower that meets the Havok rigs only (spec J) - never her legs / body", false },
            { "sbWcOwnUpperArms", "T3b: the World Collider is a follower that meets the Havok rigs only (spec J) - her upper arms meet the shells (sbShellOwnUpperArms)", false },
            { "sbWcOwnArms",      "T3b: the World Collider is a follower that meets the Havok rigs only (spec J) - her forearms / hands meet the shells (sbShellOwnArms)", false },
        };

        constexpr const char* kL3Role[Values::kL3Roles] = { "Centre", "UpIn", "Low", "Out" };
        float* ArrayField(Values& a_v, const std::string& a_k, float& a_lo, float& a_hi) {
            auto two = [&](size_t a_pos, int& a_n) {
                if (a_k.size() < a_pos + 2 || !std::isdigit(static_cast<unsigned char>(a_k[a_pos])) ||
                    !std::isdigit(static_cast<unsigned char>(a_k[a_pos + 1])))
                    return false;
                a_n = (a_k[a_pos] - '0') * 10 + (a_k[a_pos + 1] - '0');
                return a_n < Values::kSpheres;
            };
            int n = 0;
            if (a_k.rfind("sbSphere", 0) == 0 && two(8, n)) {
                const std::string s = a_k.substr(10);
                a_lo = -100.f; a_hi = 100.f;
                if (s == "Up") return &a_v.sphUp[n];
                if (s == "Out") return &a_v.sphOut[n];
                if (s == "Fwd") return &a_v.sphFwd[n];
                if (s == "R") { a_lo = -90.f; a_hi = 300.f; return &a_v.sphR[n]; }
                if (s == "Off") { a_lo = 0.f; a_hi = 1.f; return &a_v.sphOff[n]; }
                return nullptr;
            }
            if (a_k.rfind("sbBall", 0) == 0 && two(6, n)) {
                const std::string s = a_k.substr(8);
                if (s == "Gap") { a_lo = -50.f; a_hi = 50.f; return &a_v.ballGap[n]; }
                if (s == "Off") { a_lo = 0.f; a_hi = 1.f; return &a_v.ballOff[n]; }
                return nullptr;
            }
            if (a_k.rfind("sbL3", 0) == 0)
                for (int r = 0; r < Values::kL3Roles; ++r) {
                    const size_t len = std::strlen(kL3Role[r]);
                    if (a_k.compare(4, len, kL3Role[r]) != 0) continue;
                    const std::string s = a_k.substr(4 + len);
                    a_lo = -100.f; a_hi = 100.f;
                    if (s == "Off") { a_lo = 0.f; a_hi = 1.f; return &a_v.l3Off[r]; }
                    if (s == "Gap") { a_lo = -50.f; a_hi = 50.f; return &a_v.l3Gap[r]; }
                    if (s == "R") { a_lo = -90.f; a_hi = 300.f; return &a_v.l3R[r]; }
                    if (s == "EndA") { a_lo = 0.f; a_hi = 24.f; return &a_v.l3EndA[r]; }
                    if (s == "EndB") { a_lo = 0.f; a_hi = 24.f; return &a_v.l3EndB[r]; }
                    if (s == "AUp") return &a_v.l3AUp[r];
                    if (s == "AOut") return &a_v.l3AOut[r];
                    if (s == "AFwd") return &a_v.l3AFwd[r];
                    if (s == "BUp") return &a_v.l3BUp[r];
                    if (s == "BOut") return &a_v.l3BOut[r];
                    if (s == "BFwd") return &a_v.l3BFwd[r];
                    return nullptr;
                }
            return nullptr;
        }
        void ZeroArrays(Values& a_v) {
            for (int i = 0; i < Values::kSpheres; ++i) {
                a_v.sphUp[i] = a_v.sphOut[i] = a_v.sphFwd[i] = a_v.sphR[i] = a_v.sphOff[i] = 0.f;
                a_v.ballGap[i] = a_v.ballOff[i] = 0.f;
            }
            for (int r = 0; r < Values::kL3Roles; ++r) {
                a_v.l3Off[r] = a_v.l3Gap[r] = a_v.l3R[r] = a_v.l3EndA[r] = a_v.l3EndB[r] = 0.f;
                a_v.l3AUp[r] = a_v.l3AOut[r] = a_v.l3AFwd[r] = a_v.l3BUp[r] = a_v.l3BOut[r] = a_v.l3BFwd[r] = 0.f;
            }

            const Values kDefaults{};
            for (int r = 0; r < Values::kL3Roles; ++r) {
                a_v.l3Gap[r] = kDefaults.l3Gap[r];
                a_v.l3AUp[r] = kDefaults.l3AUp[r];
                a_v.l3BUp[r] = kDefaults.l3BUp[r];
            }
        }

        std::string ArrayDiff(const Values& a_old, const Values& a_new) {
            std::string out;
            auto one = [&](const char* a_name, float a_o, float a_n) {
                if (a_o != a_n) out += fmt::format(" {}={:g}", a_name, a_n);
            };
            static constexpr const char* kSph[] = { "Up", "Out", "Fwd", "R", "Off" };
            for (int i = 0; i < Values::kSpheres; ++i) {
                const float o[5] = { a_old.sphUp[i], a_old.sphOut[i], a_old.sphFwd[i], a_old.sphR[i], a_old.sphOff[i] };
                const float n[5] = { a_new.sphUp[i], a_new.sphOut[i], a_new.sphFwd[i], a_new.sphR[i], a_new.sphOff[i] };
                for (int q = 0; q < 5; ++q) one(fmt::format("sbSphere{:02}{}", i, kSph[q]).c_str(), o[q], n[q]);
                one(fmt::format("sbBall{:02}Gap", i).c_str(), a_old.ballGap[i], a_new.ballGap[i]);
                one(fmt::format("sbBall{:02}Off", i).c_str(), a_old.ballOff[i], a_new.ballOff[i]);
            }
            static constexpr const char* kL3[] = { "Off", "Gap", "R", "EndA", "EndB", "AUp", "AOut", "AFwd", "BUp", "BOut", "BFwd" };
            for (int r = 0; r < Values::kL3Roles; ++r) {
                const float o[11] = { a_old.l3Off[r], a_old.l3Gap[r], a_old.l3R[r], a_old.l3EndA[r], a_old.l3EndB[r], a_old.l3AUp[r], a_old.l3AOut[r],
                                      a_old.l3AFwd[r], a_old.l3BUp[r], a_old.l3BOut[r], a_old.l3BFwd[r] };
                const float n[11] = { a_new.l3Off[r], a_new.l3Gap[r], a_new.l3R[r], a_new.l3EndA[r], a_new.l3EndB[r], a_new.l3AUp[r], a_new.l3AOut[r],
                                      a_new.l3AFwd[r], a_new.l3BUp[r], a_new.l3BOut[r], a_new.l3BFwd[r] };
                for (int q = 0; q < 11; ++q) one(fmt::format("sbL3{}{}", kL3Role[r], kL3[q]).c_str(), o[q], n[q]);
            }
            return out;
        }
    }

    namespace {
        struct UserKey { const Key* key; float under; bool line; };
        std::vector<UserKey> g_user;
        unsigned             g_userGen = 0;
        void UserBegin() {
            const Values kDef{};
            g_user.clear();
            for (int f = 0; f < UserRule::kFlat; ++f) {
                const auto& t = UserRule::T(f);
                if (!t.key || t.in != UserRule::In::kBreast) continue;
                for (const auto& key : kKeys)
                    if (std::strcmp(key.name, t.key) == 0) g_user.push_back({ &key, kDef.*key.field, false });
            }
        }
        bool UserLine(const Key& a_key, float a_v) {
            for (auto& u : g_user)
                if (u.key == &a_key) { u.under = a_v; u.line = true; return true; }
            return false;
        }
        bool UserApply(Values& a_v, std::string& a_changed) {
            bool rebuild = false;
            g_userGen    = UserSettings::Gen();
            for (const auto& u : g_user) {
                const float v = std::clamp(UserSettings::Over(UserRule::In::kBreast, u.key->name, u.under, u.line), u.key->lo, u.key->hi);
                if (a_v.*u.key->field == v) continue;
                if (g_everRead) {
                    a_changed += fmt::format(" {}={:g}", u.key->name, v);
                    rebuild = rebuild || u.key->rebuild;
                }
                a_v.*u.key->field = v;
            }
            UserSettings::SayNotes();
            return rebuild;
        }
        bool UserOnly() {
            if (g_user.empty()) UserBegin();
            else if (g_userGen == UserSettings::Gen()) return false;
            std::string changed;
            const bool  rebuild = UserApply(g_v, changed);
            if (!changed.empty()) logger::info("HSB TUNING: changed{} by PPB_Settings.ini{}", changed, rebuild ? " -> every Havok breast is rebuilt" : "");
            return rebuild;
        }
    }

    const Values& Get() { return g_v; }

    float Toggle(const char* a_key) {
        for (const auto& key : kKeys) {
            if (std::strcmp(key.name, a_key) != 0) continue;
            const float v = g_v.*key.field >= 0.5f ? 0.f : 1.f;
            g_v.*key.field = v;
            logger::info("TUNING: console set {} {:g} (until PPB_tuning.txt is next saved)", a_key, v);
            return v;
        }
        return -1.f;
    }

    float Set(const char* a_key, float a_value) {
        for (const auto& key : kKeys) {
            if (std::strcmp(key.name, a_key) != 0) continue;
            g_v.*key.field = std::clamp(a_value, key.lo, key.hi);
            logger::info("TUNING: console set {} {:g} (until PPB_tuning.txt is next saved)", a_key, g_v.*key.field);
            return g_v.*key.field;
        }
        return -9999.f;
    }

    float Values::* FieldOf(const char* a_key) {
        for (const auto& key : kKeys)
            if (std::strcmp(key.name, a_key) == 0) return key.field;
        return &Values::log;
    }

    int KeyKind(const char* a_key) {
        if (!a_key) return 0;
        for (const auto& key : kKeys)
            if (std::strcmp(key.name, a_key) == 0) return key.rebuild ? 2 : 1;
        return 0;
    }

    float Cycle(const char* a_key, int a_count) {
        for (const auto& key : kKeys) {
            if (std::strcmp(key.name, a_key) != 0) continue;
            const int cur = static_cast<int>(g_v.*key.field + 0.5f);
            const float v = static_cast<float>((cur + 1) % (std::max)(1, a_count));
            g_v.*key.field = std::clamp(v, key.lo, key.hi);
            logger::info("TUNING: console set {} {:g} (until PPB_tuning.txt is next saved)", a_key, g_v.*key.field);
            return g_v.*key.field;
        }
        return -1.f;
    }

    bool MaybeReload(bool a_force) {
        std::error_code ec;
        std::filesystem::path kPath;
        for (const auto& cand : kPaths)
            if (std::filesystem::exists(cand, ec)) { kPath = cand; break; }
        const auto stamp = kPath.empty() ? std::filesystem::file_time_type{} : std::filesystem::last_write_time(kPath, ec);
        if (kPath.empty() || ec) {
            if (!g_everRead) { logger::info("HSB TUNING: PPB_tuning.txt not found - Havok breast on built-in defaults"); (void)UserOnly(); g_everRead = true; }
            return UserOnly();
        }
        g_path = kPath;
        if (!a_force && g_everRead && stamp == g_stamp) return UserOnly();
        g_stamp = stamp;
        std::ifstream f(kPath);
        if (!f) return false;
        Values next = g_v;
        UserBegin();
        ZeroArrays(next);
        std::string line, changed;
        bool rebuild = false;
        while (std::getline(f, line)) {
            const auto hash = line.find('#');
            if (hash != std::string::npos) line.resize(hash);
            std::istringstream is(line);
            std::string k;
            float v = 0.f;
            if (!(is >> k >> v)) continue;
            bool known = false;
            for (const auto& key : kKeys) {
                if (k != key.name) continue;
                known = true;
                v = std::clamp(v, key.lo, key.hi);
                if (UserLine(key, v)) continue;
                if (next.*key.field != v) {
                    if (g_everRead) changed += fmt::format(" {}={:g}", k, v);
                    if (key.rebuild && g_everRead) rebuild = true;
                    next.*key.field = v;
                }
            }
            if (!known) {
                float lo = 0.f, hi = 0.f;
                if (float* fp = ArrayField(next, k, lo, hi)) {
                    known = true;
                    *fp = std::isfinite(v) ? std::clamp(v, lo, hi) : 0.f;
                }
            }
            if (!known)
                for (auto& r : g_retired)
                    if (!r.said && k == r.name) {
                        r.said = true;
                        logger::info("HSB TUNING: '{}' in PPB_tuning.txt is a retired key - IGNORED ({}); remove the line", k, r.note);
                    }
        }
        if (const std::string ad = ArrayDiff(g_v, next); !ad.empty()) {
            if (g_everRead) {
                changed += ad;
                rebuild = true;
            } else {
                logger::info("HSB TUNING: live-edit keys in the file:{}", ad);
            }
        }
        if (UserApply(next, changed)) rebuild = true;
        g_v = next;

        const int   stk = ObjectHold::SbStaleSkinDisk();
        const char* stT = stk ? " | sbStaleSkinDisk 1 (a naked chest's DISKREAD miss = OBody's stale clothed key: the breast fits from her naked disk record)"
                              : " | sbStaleSkinDisk 0 (B59: the breast always fits on her live skin)";
        if (!g_everRead) logger::info("HSB TUNING: Havok breast knobs read from {}{}", kPath.string(), stT);
        else if (!changed.empty()) logger::info("HSB TUNING: changed{}{}{}", changed, rebuild ? " -> every Havok breast is rebuilt" : "", stT);
        g_everRead = true;
        return rebuild;
    }

}
