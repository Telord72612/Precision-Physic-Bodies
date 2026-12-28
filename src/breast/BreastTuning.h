// BreastTuning.h - the breast's tuning values (declarations)
#pragma once
#include "BreastCommon.h"

namespace PpbBreast::Tuning {

    struct Values {
        // master
        float enabled{ 1.f };
        float log{ 1.f };
        float scanEveryFrames{ 30.f };
        float statsEveryFrames{ 900.f };

        float radiusU{ 0.6f };
        float massMult{ 1.f };
        float inertiaMult{ 8.f };
        float dampingMult{ 0.5f };
        float gravity{ 1.f };
        float friction{ 0.1f };
        float restitution{ 0.f };
        float maxLinVel{ 20.f };
        float maxAngVel{ 20.f };

        float coneMult{ 1.f };
        float twistMult{ 1.f };
        float limitTau{ 0.5f };
        float jointFriction{ 0.005f };

        float collideWorld{ 1.f };
        float collideActors{ 1.f };
        float collideOwnBody{ 1.f };
        float ownSkipSegments{ 2.f };
        float collideHands{ 1.f };
        float collideEveryOther{ 0.f };

        float halfKeepTips{ 1.f };
        float hairRelDamp{ 3.f };

        float hairInertiaIso{ 1.f };

        float hairBendDeg{ -1.f };
        float hairSpringMult{ 1.f };
        float hairSpringFalloff{ -1.f };
        float hairSpringDamping{ -1.f };
        float smoothWrite{ 0.f };

        float useHeadCollider{ 1.f };
        float colliderSkipSegments{ -1.f };
        float colliderScale{ 1.f };

        float lod{ 1.f };
        float lodFullU{ 500.f };
        float lodHalfU{ 1500.f };
        float lodForce{ -1.f };

        float occ{ 2.f };
        float occNearU{ 150.f };
        float occMarginU{ 30.f };
        float occEveryFrames{ 6.f };
        float occHalfSec{ 1.f };
        float occFreezeSec{ 4.f };

        float writeBones{ 1.f };
        float reparentRoots{ 1.f };
        float snapDistU{ 60.f };

        float sbEnabled{ 1.f };
        float sbAuto{ 1.f };

        float sbBuildsPerScan{ 2.f };

        float sbTestItem{ 0.f };

        float sbShape{ 1.f };
        float sbShapeHz{ 9.f };
        float sbShapeDamping{ 0.2f };
        float sbShapeBeta{ 0.5f };
        float sbJiggleUpHz{ 1.8f };
        float sbJiggleDownHz{ 5.f };
        float sbJiggleSideHz{ 2.2f };
        float sbJiggleOutHz{ 2.8f };
        float sbJiggleInHz{ 5.f };
        float sbJiggleDamping{ 0.25f };
        float sbJiggleStiffDamping{ 0.1f };
        float sbJiggleMult{ 1.f };
        float sbJiggleFirmU{ 1.7f };

        float sbFitBones{ 1.f };

        float sbChainTilt{ 1.f };

        float sbChainSpread{ 1.f };

        float sbChainAlso{ 1.f };

        float sbFitAnyFamily{ 1.f };

        float sbTopHz{ 1.25f };
        float sbBottomLift{ 0.9f };
        float sbBreastMass{ 20.f };

        float sbStarJoints{ 0.f };
        float sbRingLinks{ 1.f };

        float sbStarLinks{ 1.f };
        float sbRingLinkStrength{ 0.15f };

        float sbStarLinkStrength{ 0.3f };
        float sbRingLinkRings{ 3.f };

        float sbCoreLog{ 1.f };
        float sbCoreGapTop{ 0.5f };
        float sbCoreGapBottom{ 2.f };
        float sbCoreGapNipple{ 1.5f };
        float sbCoreBack{ 0.5f };
        float sbBaseRise{ 0.1f };

        float sbNippleScale{ 0.33f };
        float sbSphereOverlap{ 0.6f };

        float sbHubHz{ 2.f };
        float sbSpokeHz{ 3.f };
        float sbRingJoints{ 0.f };

        float sbNetHz{ 0.f };
        float sbCoreHz{ 6.f };
        float sbStrandCone{ 2.f };
        float sbDamping{ 0.25f };

        float sbShellRadius{ 3.f };
        float sbShellLength{ 0.f };
        float sbCore{ 0.f };

        float sbBall{ 1.f };
        float sbBallGapFrac{ 0.075f };

        float sbBallGapTop{ 0.05f };
        float sbBallGapBottom{ 0.10f };
        float sbBallGapInner{ 0.05f };
        float sbBallGapOuter{ 0.10f };
        float sbBallGapFront{ 0.075f };
        float sbBallMinChildU{ 0.3f };
        float sbBallMass{ 12.f };

        float sbBallHz{ 8.f };

        float sbBallDamping{ 1.f };
        float sbBallCarry{ 1.f };

        float sbBallInertiaMult{ 100.f };

        float sbNipplePinned{ 0.f };

        float sbStrutStage{ 0.f };

        float sbStrutRadius{ 0.4f };
        float sbCoreFrac{ 0.7f };

        float sbConeMult{ 1.f };
        float sbTwistMult{ 1.f };

        float sbShellBackBase{ 10.f };
        float sbShellInBase{ 1.f };
        float sbShellBackMid{ 2.f };
        float sbShellInMid{ 1.f };
        float sbShellPivotBase{ 1.f };

        float sbShellPivotMid{ 0.f };
        float sbConeMode{ -1.f };
        float sbLimitTau{ 0.5f };
        float sbJointFriction{ 0.005f };
        float sbRestitution{ 0.f };
        float sbLiveFit{ 1.f };
        float sbLodForce{ -1.f };
        float sbMassMult{ 1.f };
        float sbInertiaMult{ 1.f };
        float sbGravityMult{ 1.f };
        float sbBodyDamping{ 0.f };

        float sbClothingHz{ 1.5f };
        float sbClothingCone{ 0.7f };
        float sbLightHz{ 2.5f };
        float sbLightCone{ 0.4f };
        float sbHeavyFreeze{ 1.f };
        float sbCombatQuarter{ 1.f };

        float sbCollideWorld{ 1.f };
        float sbCollideActors{ 1.f };
        float sbCollideOwn{ 1.f };
        float sbCollideHands{ 1.f };
        float sbCollideHair{ 1.f };
        float sbCollideWandHead{ 1.f };

        float sbHairRatio{ 0.f };
        float sbBreastVsBreast{ -1.f };

        float sbWorld{ 0.f };

        float sbPrivThreads{ 0.f };

        float sbPrivStepHz{ 70.f };
        float sbPrivMaxSteps{ 3.f };
        float sbPrivCopies{ 1.f };

        float sbTestRig{ 0.f };

        float sbTestRigHands{ 0.f };

        float sbCopyDynamic{ 1.f };

        float sbCopyWeld{ 0.5f };

        float sbCopyMassScale{ 1.f };
        float sbCopyMassMin{ 0.5f };
        float sbCopyMassMax{ 6.f };
        float sbCopyVelAdd{ 1.5f };

        float sbCopyVelMax{ 8.f };

        float sbCopyGate{ 1.f };

        float sbCopyGateShallowU{ 0.5f };

        float sbCopyGateSlowU{ 21.f };

        float sbCopyJumpU{ 6.f };

        float sbCopyJumpPlayerU{ 16.f };

        float sbPrivMaxStepsFast{ 0.f };

        float sbWcShape{ 3.f };

        float sbWcGap{ 0.025f };
        float sbWcGapBottom{ 0.10f };
        float sbWcCentreR{ 0.35f };
        float sbWcMassKg{ 10.f };

        float sbWcWeld{ 1.f };

        float sbWcHair{ 1.f };
        float sbWcCloth{ 1.f };
        float sbWcChains{ 1.f };

        float sbWcOutside{ 0.05f };
        float sbWcCover{ 1.f };

        float sbWcScale{ 1.f };

        float sbWcWorn{ 0.f };
        float sbWcWornReachU{ 2.f };

        float sbWcCentreUpU{ 0.f }, sbWcCentreOutU{ 0.f }, sbWcCentreFwdU{ 0.f };
        float sbWcUpperUpU{ 0.f }, sbWcUpperOutU{ 0.f }, sbWcUpperFwdU{ 0.f };
        float sbWcLowerUpU{ 0.f }, sbWcLowerOutU{ 0.f }, sbWcLowerFwdU{ 0.f };

        float sbShellOtherArms{ 1.f };

        float sbOtherArmsGate{ 1.f };

        float sbWcSkipRows{ 2.f };

        float sbShellOwnArms{ 1.f };
        float sbShellOwnUpperArms{ 1.f };

        float sbHandOver{ 1.f };
        float sbWrite{ 1.f };

        float sbBenchSeconds{ 15.f };
        float sbBenchSettleS{ 3.f };
        float sbBenchNow{ 0.f };

        float sbDepthBaseTop{ 0.3f }, sbDepthBaseTopOut{ 0.f }, sbDepthBaseOut{ 0.3f }, sbDepthBaseBotOut{ 0.f };
        float sbDepthBaseBot{ 0.8f }, sbDepthBaseBotIn{ 0.5f }, sbDepthBaseIn{ 0.5f }, sbDepthBaseTopIn{ 0.3f };
        float sbDepthMidTop{ 0.f }, sbDepthMidTopOut{ 0.f }, sbDepthMidOut{ 0.15f }, sbDepthMidBotOut{ 0.f };
        float sbDepthMidBot{ 0.15f }, sbDepthMidBotIn{ 0.f }, sbDepthMidIn{ 0.f }, sbDepthMidTopIn{ 0.f };
        float sbDepthTipTop{ 0.f }, sbDepthTipTopOut{ 0.f }, sbDepthTipOut{ 0.f }, sbDepthTipBotOut{ 0.f };
        float sbDepthTipBot{ 0.f }, sbDepthTipBotIn{ 0.f }, sbDepthTipIn{ 0.f }, sbDepthTipTopIn{ 0.f };

        float sbCapPublish{ 1.f };
        float sbCapBackU{ 6.f };
        float sbCapUpU{ 2.5f };
        float sbCapInU{ 1.5f };
        float sbCapTopGapFrac{ 0.05f };
        float sbCapBotGapFrac{ 0.10f };
        float sbCapNipExclU{ 1.2f };
        float sbCapWallBehindU{ 0.5f };
        float sbCapMinR{ 0.5f };

        float sbCapAxisBody{ 1.f };

        float sbCapSlideFirst{ 1.f };

        float sbCapBall{ 1.f };
        float sbCapBallT{ 0.4f };

        float sbL3GapTop{ 0.05f };
        float sbL3GapBottom{ 0.15f };
        float sbL3GapInner{ 0.075f };
        float sbL3GapOuter{ 0.15f };
        float sbL3GapFront{ 0.15f };

        static constexpr int kSpheres = 25;
        static constexpr int kL3Roles = 4;
        float sphUp[kSpheres]{}, sphOut[kSpheres]{}, sphFwd[kSpheres]{}, sphR[kSpheres]{}, sphOff[kSpheres]{};
        float ballGap[kSpheres]{}, ballOff[kSpheres]{};
        float l3Off[kL3Roles]{}, l3Gap[kL3Roles]{ 5.f, 5.f, 5.f, 5.f }, l3R[kL3Roles]{}, l3EndA[kL3Roles]{}, l3EndB[kL3Roles]{};
        float l3AUp[kL3Roles]{ -6.6f }, l3AOut[kL3Roles]{}, l3AFwd[kL3Roles]{}, l3BUp[kL3Roles]{ -6.6f }, l3BOut[kL3Roles]{}, l3BFwd[kL3Roles]{};
    };

    inline float DepthOf(const Values& a_v, int a_stage, int a_strand) {
        static constexpr float Values::* kField[3][8] = {
            { &Values::sbDepthBaseTop, &Values::sbDepthBaseTopOut, &Values::sbDepthBaseOut, &Values::sbDepthBaseBotOut,
              &Values::sbDepthBaseBot, &Values::sbDepthBaseBotIn, &Values::sbDepthBaseIn, &Values::sbDepthBaseTopIn },
            { &Values::sbDepthMidTop, &Values::sbDepthMidTopOut, &Values::sbDepthMidOut, &Values::sbDepthMidBotOut,
              &Values::sbDepthMidBot, &Values::sbDepthMidBotIn, &Values::sbDepthMidIn, &Values::sbDepthMidTopIn },
            { &Values::sbDepthTipTop, &Values::sbDepthTipTopOut, &Values::sbDepthTipOut, &Values::sbDepthTipBotOut,
              &Values::sbDepthTipBot, &Values::sbDepthTipBotIn, &Values::sbDepthTipIn, &Values::sbDepthTipTopIn } };
        if (a_stage < 0 || a_stage > 2 || a_strand < 0 || a_strand > 7) return 0.f;
        return a_v.*kField[a_stage][a_strand];
    }
    inline const char* DepthRingName(int a_stage) {
        static constexpr const char* kN[3] = { "Base", "Mid", "Tip" };
        return a_stage >= 0 && a_stage < 3 ? kN[a_stage] : "?";
    }
    inline const char* DepthDirName(int a_strand) {
        static constexpr const char* kN[8] = { "Top", "TopOut", "Out", "BotOut", "Bot", "BotIn", "In", "TopIn" };
        return a_strand >= 0 && a_strand < 8 ? kN[a_strand] : "?";
    }

    const Values& Get();

    bool MaybeReload(bool a_force = false);

    float Toggle(const char* a_key);

    float Cycle(const char* a_key, int a_count);

    float Set(const char* a_key, float a_value);

    float Values::* FieldOf(const char* a_key);

    int KeyKind(const char* a_key);

}
