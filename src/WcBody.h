// WcBody.h - the World Colliders: a simple stand-in body per NPC, fitted to what she wears (reFit) (declarations)
#pragma once
#include <cstdint>

namespace PPBWC { struct BodyRegionSet; }
namespace RE { class Actor; class NiAVObject; }
namespace PpbBreast::Softbody { struct CopyHostPose; }

namespace WcBody {

    void OnFrame(float a_dt);

    void FrameEnd();
    void AskQuiet(bool a_on);
    int  AskMode();

    void SetLeanFind(bool a_on);

    bool Live();

    bool RegionAsked(std::uint32_t a_part);

    void NoteFilterAsk(std::uint32_t a_infoA, std::uint32_t a_infoB);

    bool GetBodyRegion(std::uint32_t a_actorFormId, std::uint32_t a_region, PPBWC::BodyRegionSet* a_out);

    std::uint32_t DownOf(RE::Actor* a_actor);

    void ClearOnLoad();

    void LogFeatures();

    int BodiesOf(std::uint32_t a_actorFormId, void* a_outHk[5], std::uint32_t* a_gen);

    RE::NiAVObject* RideNode(std::uint32_t a_actorFormId, int a_k);

    void* NeckBodyOf(std::uint32_t a_actorFormId);

    void* BodyOn(const RE::NiAVObject* a_node, bool* a_synced);

    bool  MeasureOffset(const RE::NiAVObject* a_node, void* a_hk, float a_R[9], float a_P[3]);

    void  OffsetTarget(const RE::NiAVObject* a_node, const float a_R[9], const float a_P[3], float a_outR[9], float a_outP[3]);

    bool  KeptOffset(RE::Actor* a_actor, int a_slot, bool a_left, float a_R[9], float a_P[3]);

    int   KeepOffset(RE::Actor* a_actor, int a_slot, bool a_left, const float a_R[9], const float a_P[3]);

    float QuietUps();

    bool HasBreastRows(RE::Actor* a_actor);

    int  BreastRowsOf(RE::Actor* a_actor, char a_side, float a_bodyA[3][3], float a_bodyB[3][3], float a_bodyR[3], float a_worldA[3][3], float a_worldB[3][3],
                      float a_worldR[3], std::string* a_why, std::string* a_how, bool a_bare = false);

    void DataSelfCheck();

    bool TemplatesReady(std::uint32_t a_actorFormId, const char** a_why);

    const char* MissingBone(std::uint32_t a_actorFormId, const void* a_root);

    const PpbBreast::Softbody::CopyHostPose* PoseOf(std::uint32_t a_actorFormId, int a_k);

    bool PoseOffsetOf(std::uint32_t a_actorFormId, int a_k, float a_R[9], float a_P[3]);

    bool HipTwinsAny();
    int  HipTwinsOf(std::uint32_t a_actorFormId, void* a_hk[2], const PpbBreast::Softbody::CopyHostPose* a_pose[2]);

    struct ButtRideIn { bool on[2]{}; float Q[2][9]{}; float x[2][3]{}; float c[2][3]{}; float s[2]{ 1.f, 1.f }; };
    void ButtRide(std::uint32_t a_actorFormId, const ButtRideIn& a_in);

    constexpr int kLimbBodies = 12;

    constexpr int kLimbOffersMax = kLimbBodies + 2;
    struct LimbOffer {
        void*                                    hk;
        const PpbBreast::Softbody::CopyHostPose* pose;
        std::uint32_t                            region;
        bool                                     posedNow;
    };

    struct LimbStand {
        bool          pcw{ false }, farParked{ false };
        std::uint8_t  listed[3]{}, live[3]{};
        std::uint32_t pcwGen{ 0 };
    };

    int  LimbsOf(std::uint32_t a_actorFormId, LimbOffer* a_out, int a_max, bool a_places = true);

    bool LimbRegionOffered(std::uint32_t a_region);

    bool LimbOfferAny();

    void PublishPcwState(std::uint32_t a_actorFormId, std::uint32_t a_state, const char* a_why, int a_tenantBodies, const LimbStand& a_ls);

    struct HugTakenCount {
        std::uint32_t fitted{ 0 }, kept{ 0 }, fitting{ 0 }, ignored{ 0 }, waiting{ 0 };
        bool          noRows{ false };
    };
    void HugTakenOf(std::uint32_t a_actorFormId, const char* const* a_names, std::uint32_t a_count, HugTakenCount& a_out);

}
