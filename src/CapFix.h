// CapFix.h - writes the capsules of an NPC: size, shape and body measurements (reScale, reShape) (declarations)
#pragma once
namespace CapsuleDescriptor { struct FamilyDesc; }
#include <cstddef>
#include "pelvis/RestLook.h"
#include <memory>
#include <vector>

namespace BodyDiskCore { struct ButtHull; }
namespace PpbPelvis::HoleRule { struct Hole; }
#include <string>

namespace GrabDiag {
    // ★ 2026-08-23: scene physics gate. Driven per-actor for NPCs from CapFixApply; the PLAYER is
    // excluded from that path entirely (VRIK owns his arms), so main.cpp drives him separately.
    void SceneCollisionGate(RE::Actor* actor, std::uint32_t id);
    bool IsBeastActorForNames(RE::Actor* actor);

    bool IsWerewolfActor(RE::Actor* actor);

    void CapFixApply(RE::Actor* actor, RE::hkaRagdollInstance* rag = nullptr);
    void InvalidateBodyScale(std::uint32_t formId);  // OBody Obody_ApplyMorph push (any thread)
    void InvalidateBodyScaleAt(std::uint32_t formId, float delayS);  // deferred (equip sink trailing edge)

    RE::NiAVObject* FindBodyNode(RE::Actor* actor, const char* nodeName);

    void ForceReDress(std::uint32_t formId);

    // ── ReTouch exports (2026-07-24): live capsule geometry for the ghost-zone / touch layer.
    // World-space, Skyrim units, computed from the LIVE rigid bodies — so everything the
    // apply path wrote (ReScale, ReShape, the head channel) is already inside the answer.
    bool ReadCapsuleWorldU(RE::Actor* a, int slot, int child, float aOut[3], float bOut[3], float* rOut);
    // Sided variant (left = the L-twin node); SlotHasLeftTwin says which slots have one.
    bool ReadCapsuleWorldUSide(RE::Actor* a, int slot, bool left, int child, float aOut[3], float bOut[3], float* rOut);
    bool SlotHasLeftTwin(int slot);
    // World capsule of a RAW hkpRigidBody (void* to keep SDK/RE types out of the header).
    // The body's shape must be a plain capsule — exactly what PPB's garment chord bodies
    // are. Used by the touch API to read tail/hair chords. false = null/not a capsule.
    bool ReadCapsuleWorldFromBody(void* hkpBody, float aOutU[3], float bOutU[3], float* rOutU);
    // The wielded weapon's collision SEGMENT (hilt->tip axis + radius, world game units),
    // read off HIGGS's weapon rigid body. Falls back to a zero-length segment at the body
    // position when the shape is unreadable. false = no weapon body at all.
    bool WeaponSegmentU(bool left, float aOutU[3], float bOutU[3], float* rOutU);
    // The held object's bound-box SEGMENT (longest axis + radius, world game units). false =
    // no readable/anisotropic bound, caller keeps the worldBound sphere. 2026-08-19.
    bool ObjectSegmentU(RE::TESObjectREFR* refr, float aOutU[3], float bOutU[3], float* rOutU);

    // The held object's REAL Havok collision box, world-placed. All lengths in game units.
    // R is row-major; its ROWS are the world axes of the box frame (the same convention
    // ReadCapsuleWorldUSide builds). false = no held body / unreadable / implausible shape —
    // the caller keeps the legacy segment-or-sphere path.
    struct ObjBoxU {
        float c[3];    // world centre of the collision box
        float R[9];    // row-major world rotation of the box frame
        float h[3];    // half extents along R's rows
    };
    bool ObjectBoxU(bool left, ObjBoxU& out);
    // ★ THE PALM (2026-09-06, user in VR): "HIGGS's box IS the palm, it always has been; all our
    // fingers are just extensions of it." HIGGS's own hand body (interface slot 24) as a world-placed
    // box, same shape as ObjectBoxU. It is the collider that physically pushes her when the hand is
    // open or fisted. false = HIGGS absent / body unreadable this frame. Read-only, same-frame use.
    bool HandSlabBoxU(bool left, ObjBoxU& out);
    bool SlotBodyPoseU(RE::Actor* a, int slot, float posOutU[3], float rotOut[9]);

    // The raw hkpRigidBody backing a slot (void* keeps SDK types out of this header).
    // Added 2026-08-01 for ENGINE-TRUTH weapon contacts: Havok's own contact events hand us
    // the two colliding bodies plus the exact list-child shape key, so a weapon hit needs no
    // geometric reconstruction at all — but the event only gives POINTERS, and the main thread
    // must map them back to (actor, slot, side). This is that map's source.
    void* SlotBodyRaw(RE::Actor* a, int slot, bool left);

    const char* SlotNodeName(int slot, bool left);
    // v9.7: cap every ragdoll body's speed (game u/s) — the knockdown-launch fix. Returns how
    // many bodies were over the cap.
    int   ClampRagdollSpeed(RE::Actor* a, float maxU);
    const char* SlotLabel(int slot);                 // "hand","forearm",... "com" (12 slots)
    int  SlotLiveChildren(RE::Actor* a, int slot);   // list child count; 0 = single capsule/none

    // The actor's measured breast CUP (|brUp - brDn|, base-mesh units); 0 = not measured.
    // Consumed by the touch engine's capsule-side breast pad: the radius model saturates at
    // lmBrCupSat while the flesh does not, so above the clamp the capsule under-reaches the
    // skin by a growing amount and the contact test has to compensate for it.
    float BreastCupOf(std::uint32_t actorId);

    bool ReShapeBodyShape(std::uint32_t actorId, std::string& nameOut);

    bool ReShapeUpperChestPoint(std::uint32_t actorId, float outBrUp[3], float outChest[3]);

    struct StaleSkinView {
        bool                      stale{ false };
        float                     miss{ 0.f };
        const char*               lm{ "" };
        const std::vector<float>* pos{ nullptr };
        const char*               shape{ "" };
        int                       n{ 0 };
        float                     tol{ 0.f };
        int                       agrees{ 0 };
        bool                      clothedKey{ false };
        bool                      off{ false };
    };
    bool ReShapeStaleSkin(std::uint32_t actorId, StaleSkinView& out);

    struct HoleView {
        std::shared_ptr<const PpbPelvis::HoleRule::Hole> hole;
        std::string                                      why;
        bool                                             asked{ false };
    };
    bool HoleOf(std::uint32_t actorId, HoleView& out);

    bool RestLookOf(RE::Actor* actor, PpbPelvis::RestLook::Seen& out);

    std::uint64_t HoleSigOf(std::uint32_t actorId, bool* a_miss);

    struct CentrePreView {
        bool        ok[2]{}, pinned[2]{}, applied[2]{};
        float       a[2][3]{}, b[2][3]{}, r[2]{}, v[2][3]{};
        float       es{ 1.f };
        int         share[2]{};
        std::string with;

        float       cup{ 0.f };
    };
    bool CentrePreSlide(std::uint32_t actorId, CentrePreView& out);

    struct ButtBlockerPreView {
        bool          ok[2][3]{};
        float         a[2][3][3]{}, b[2][3][3]{}, r[2][3]{};
        float         es{ 1.f };
        float         pulled[2]{};
        std::uint32_t seq{ 0 };
    };
    bool ButtBlockerPre(std::uint32_t actorId, ButtBlockerPreView& out);

    float CapsuleScaleOf(RE::Actor* actor);
    float ShapeRatioOfSlot(RE::Actor* actor, int slot);

    struct WcGroupNote {
        bool          breastDressed{ false };
        bool          breastOk{ false };
        float         breastK{ 1.f };
        float         breastT[3]{};
        bool          breastCOk[2]{};
        float         breastC[2][3]{};
        bool          buttDressed{ false };
        bool          buttOk{ false };
        float         buttT[3]{};
        bool          buttKOk{ false };
        float         buttK{ 1.f };
        bool          buttCOk[2]{};
        float         buttC[2][3]{};
        bool          breastLatched{ false }, buttLatched{ false };
        std::uint32_t seq{ 0 };
    };
    bool WcGroupOf(std::uint32_t actorId, WcGroupNote& out);

    struct WcRowNote {
        float       es{ 1.f };
        const char* esSrc{ "GetScale" };
        float       q{ 1.f };
        bool        qOk{ false };
        bool        group{ false };
        bool        groupDressed{ false };
        float       groupK{ 1.f };
        float       groupT[3]{};
        float       headRatio{ 1.f };
        bool        aboutSpn0{ false };
        bool        kept{ false };
        int         ring{ 0 };
        bool        ringProf{ false };
        float       bigR{ 1.f };

        bool        buttFit{ false };
        char        buttSide{ 0 };
        float       buttS{ 1.f }, buttT[3]{}, buttPitch{ 0.f }, buttYaw{ 0.f }, buttOut{ 0.f }, buttContact{ 0.f };
        const char* buttWhy{ nullptr };

        std::shared_ptr<const BodyDiskCore::ButtHull> buttHull;
        std::uint32_t buttHullVer{ 0 };
        float         buttData[7]{}, buttSkin[7]{}, buttK[4]{};

        bool        hipTried{ false }, hipFit{ false }, hipPending{ false };
        const char* hipWhy{ nullptr };
        float       hipS{ 1.f }, hipOut{ 0.f };
        bool        hipPadOk{ false };
        float       hipPad[4]{};

        bool        hipNamed{ false }, buttNamed{ false };
        float       hipAskOutU{ 0.f }, hipDataR{ 0.f }, hipFitR{ 0.f }, hipOutData{ 0.f }, hipContactData{ 0.f }, hipContactFit{ 0.f };

        bool        skinTried{ false }, skinFit{ false }, skinPending{ false };
        const char* skinWhy{ nullptr };
        int         skinKind{ 0 }, skinStyle{ 0 };
        float       skinDataR{ 0.f }, skinFitR{ 0.f }, skinOutData{ 0.f }, skinOut{ 0.f }, skinIn{ 0.f };

        bool        hipLast{ false }, buttLast{ false }, skinLast{ false };
        float       lastR{ 0.f };
        const char* lastSrc{ nullptr };

        float       skinSkinR{ 0.f }, skinFloorR{ 0.f };
        int         skinFloorHit{ 0 };
    };

    bool WcRowSize(RE::Actor* actor, int slot, int region, int owner, char side, float a[3], float b[3], float& r, WcRowNote* note, int a_hipSlot = -1,
                   const char* a_hipRole = nullptr, bool a_hipForce = false, bool a_hugFit = false, float a_hugOutU = 0.f, int a_skinKind = 0, int a_skinStyle = 0,
                   std::uint32_t a_skinCls = 0, const char* a_skinRole = nullptr, float a_skinFloorR = 0.f, const char* a_skinFloorName = nullptr,
                   int a_epRow = -1);

    struct EpRowIn {
        int         row{ -1 }, slot{ -1 }, region{ -1 }, owner{ 0 };
        char        side{ 'C' };
        int         kind{ -1 }, twinRow{ -1 };
        float       inset{ 0.f };
        float       a[3]{}, b[3]{}, r{ 0.f };
        const char* role{ nullptr };
    };

    void WcEpFitEnsure(RE::Actor* actor, const EpRowIn* a_rows, int a_n, const char* a_famKey, int a_famRows);

    std::uint32_t WcEpStamp(RE::Actor* actor);

    std::uint32_t ReShapeSeqOf(std::uint32_t actorId);

    void DiskPreRead(const char* a_when);
    std::uint32_t WcComBits(RE::Actor* actor);

    std::uint32_t WcButtStamp(RE::Actor* actor, float* a_outU, float* a_outU2 = nullptr);

    std::shared_ptr<const BodyDiskCore::ButtHull> ButtHullOf(std::uint32_t a_actorId, std::uint32_t* a_ver = nullptr);

    std::uint32_t WcHipStamp(RE::Actor* actor, float* a_outU, std::uint32_t* a_ready);

    std::uint32_t WcWaistStamp(RE::Actor* actor, std::uint32_t* a_ready);

    std::uint32_t WcHugFitReady(RE::Actor* actor);

    std::uint32_t WcSkinFitStamp(RE::Actor* actor, bool a_limb);

    void WcSkinFitCensus();

    struct WcHipShareOut {
        float       wTop{ 0.f }, wLow{ 0.f };
        int         nTop{ 0 }, nLow{ 0 }, nNear{ 0 };
        double      us{ 0.0 };
        const char* why{ "" };
    };
    int WcHipShareOf(std::uint32_t a_actorId, int a_key, int a_side, const float a_bindA[3], const float a_bindB[3], float a_bindR, WcHipShareOut& a_out);
    // Console entry: apply=false prints the current R-hand capsule into `out`; apply=true writes
    // the args NOW + calls ObjectHold::CapFixSet so every other driven NPC follows.
    void CapFixConsole(RE::Actor* actor, bool apply,
                       float ax, float ay, float az, float bx, float by, float bz, float r,
                       char* out, std::size_t outSz);
    // FINGER ENDPOINT TRACKING (2026-07-08): rewrite each finger capsule's far endpoint onto the second
    // XP32 node of its pair, EVERY FRAME (the span crosses the PIP joint — no static bake can be right).
    // Call per driven actor, right after CapFixApply. Gated by `fingerCapTrack`; graceful-skips (one log
    // line) when the NIF bake hasn't landed. Pure float edits, never allocates.
    void FingerCapTrack(RE::Actor* actor);
    // kPreLoadGame (2026-07-13 audit): clear the FormID-keyed latches (measured effScale,
    // apply/identity state, finger-gate probes) — a recycled FormID in a DIFFERENT save
    // must not inherit the previous save's measured scale or body identities.
    void CapFixClearOnLoad();

    void PrivateShapesInstall();

    void ShapeCensusNote(std::uint32_t id, int slot, const void* list, const void* c15, const char* name);
    void ShapeCensusLine(RE::Actor* actor, unsigned gen);
    // The latched measured TRUE scale (0 = unlatched -> leave the joints alone). Consumed by PivFix's
    // Phase-2 joint re-scale. The reference actor (Lydia) returns her GetScale so she is centered too.
    float MeasuredScaleOf(RE::Actor* actor);

    // PushWalk v3 (2026-08-29): the displaced-most trunk bone's horizontal displacement — the
    // MEASURED push direction (body world pos minus XP32 node world pos). False when all trunk
    // bones sit within minMagU of home (pinned by the Brace, or untouched).
    bool GetPushDisplacement(std::uint32_t actorId, float minMagU,
                             float& dxOut, float& dyOut, float& magOut, int& slotOut);
    // v4.1: the CONTACTED slot's displacement only (the displaced-most vote let the pelvis
    // counter-lean send her walking INTO the push -- measured 2026-08-29).
    bool GetSlotPushDisplacement(std::uint32_t actorId, int slot, float minMagU,
                                 float& dxOut, float& dyOut, float& magOut);

    struct PelvisFollowIn {
        int                                     mode{ 0 };
        float                                   R[9]{};
        float                                   O[3]{};
        float                                   deg{ 0.f };
        const CapsuleDescriptor::FamilyDesc*    fd{ nullptr };
        const void*                             root{ nullptr };
        const void*                             root2{ nullptr };
        std::uint64_t                           epoch{ 0 };
        RE::NiAVObject*                         com{ nullptr };
        RE::NiAVObject*                         src{ nullptr };
    };
    struct PelvisFollowOut {
        int         n{ 0 };
        int         caps{ 0 };
        int         moved{ 0 };
        int         refused{ 0 };
        float       maxU{ 0.f };
        int         wcRows{ 0 };
        const char* why{ nullptr };
    };

    void PelvisFollowApply(RE::Actor* actor, const PelvisFollowIn* in, PelvisFollowOut& out);
    bool PelvisFollowHas(std::uint32_t actorId);
    bool PelvisFollowAny();

    bool PelvisFollowUnturn(std::uint32_t actorId, int child, const float a[3], const float b[3], float aOut[3], float bOut[3]);

    bool HoodAwayAny();
    bool HoodHome(std::uint32_t actorId, int child, const float a[3], const float b[3], float aOut[3], float bOut[3]);

    bool PelvisFollowPartTurn(RE::Actor* actor, float R[9], float O[3]);

    bool PelvisFollowWc(std::uint32_t actorId, const void* a_root3D, int a_rows, float Rw[9], float tw[3]);

    inline constexpr int kBodyFollowLists = 6;
    inline constexpr int kBodyFollowSrc   = 13;

    struct BodyFollowIn {
        const CapsuleDescriptor::FamilyDesc* fd{ nullptr };
        bool                                 on[kBodyFollowLists]{};
        bool                                 keep[kBodyFollowLists]{};
        RE::NiAVObject*                      node[kBodyFollowLists]{};
        float                                B[kBodyFollowLists][kBodyFollowSrc][12]{};
        bool                                 have[kBodyFollowLists][kBodyFollowSrc]{};
    };
    struct BodyFollowOut {
        int         n[kBodyFollowLists]{};
        int         caps[kBodyFollowLists]{};
        int         moved[kBodyFollowLists]{};
        int         refused[kBodyFollowLists]{};
        float       maxU[kBodyFollowLists]{};
        const char* why[kBodyFollowLists]{};
    };

    void BodyFollowApply(RE::Actor* actor, const BodyFollowIn* in, BodyFollowOut& out);
    bool BodyFollowHas(std::uint32_t actorId);
    bool BodyFollowAny();

    bool BodyFollowUnturn(std::uint32_t actorId, int slot, bool left, int child, const float a[3], const float b[3], float aOut[3], float bOut[3]);

    bool BodyFollowMotion(std::uint32_t actorId, int list, float B[kBodyFollowSrc][12], bool have[kBodyFollowSrc]);
}
