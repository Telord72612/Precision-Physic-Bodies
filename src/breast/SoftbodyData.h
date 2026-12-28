// SoftbodyData.h - reads the breast's body list (declarations)
#pragma once
#include "BreastCommon.h"
#include "BreastFit.h"

namespace PpbBreast {

    struct SbBone {
        std::string bone, skelParent;
        int         body{ -1 };
        float       t[3]{}, r[9]{};
        float       mass{ 1.f }, inertia{ 1.f }, linDampB{ 0.f }, angDampB{ 0.f }, gravityFactor{ 1.f };
    };

    struct SbWriteItem {
        std::string bone;
        int         body{ -1 };
        int         boneIdx{ -1 };
        int         parentItem{ -1 };
        std::string parentName;
    };

    struct SbBreast {
        char        side{ 'L' };
        std::string anchor;
        float       bindT[3]{}, bindR[9]{};
        std::array<std::string, BreastFit::kStrands>  rootBones;
        std::array<BreastFit::V3, BreastFit::kStrands> roots{};
        std::vector<SbBone>      bones;
        std::array<int, BreastFit::kBodies> boneOfBody{};
        std::array<BreastFit::V3, BreastFit::kBodies> defSkin{}, defNormal{};
        float       defCoreD{ 0.f };
        std::array<BreastFit::V3, BreastFit::kStrands> defBase{};
        bool        hasDefBase{ false };
        std::uint32_t defBaseSeen{ 0 };

        std::array<BreastFit::V3, BreastFit::kBodies> defRS{}, defRSNormal{};
        bool        hasDefRS{ false };
        std::uint32_t defRSSeen{ 0 };
        std::vector<SbWriteItem> writeOrder;
    };

    struct SoftbodyDef {
        std::string name;
        float       friction{ 0.f }, restitution{ 0.2f };
        bool        breastVsBreast{ false }, sameBreast{ false };
        int         coneMode{ 1 };
        float       xmlAngLimit{ 0.1f }, xmlSlideU{ 0.5f }, xmlStarAng{ 0.2f };
        float       nipUV[2]{ 0.424242f, 0.698242f };
        std::vector<std::string> excludes;
        std::vector<SbBreast>    breasts;      // 2
    };

    const SoftbodyDef* FindSoftbody(const std::string& a_name);
    bool               SoftbodyFileExists(const std::string& a_name);

}
