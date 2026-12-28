// Engine.h - makes Havok bodies, shapes and joints (declarations)
#pragma once
#include "BreastCommon.h"

namespace PpbBreast::Engine {

    constexpr float kSkyrimToHavok = 0.0142875f;
    constexpr float kHavokToSkyrim = 1.0f / kSkyrimToHavok;

    constexpr std::uint32_t kLayerNonCollidable = 15;
    constexpr std::uint32_t kLayerHiggs         = 56;

    constexpr std::int32_t kShapeCapsule        = 5;
    constexpr std::int8_t  kMotionDynamic       = 1;
    constexpr std::int8_t  kMotionKeyframed     = 4;
    constexpr std::int8_t  kQualityKeyframed    = 1;
    constexpr std::int8_t  kQualityMoving       = 4;
    constexpr std::int8_t  kQualityFixed        = 0;
    constexpr std::int8_t  kSolverDeactivationOff = 1;
    constexpr int          kDoActivate          = 1;
    constexpr int          kConstraintTypeRagdoll = 7;
    constexpr int          kConstraintTypeStiffSpring = 8;
    constexpr int          kConstraintTypeMalleable   = 13;

    constexpr std::uint32_t kSilentMaterialId = 0x50504231u;

    bool  IsLikelyPointer(const void* p);
    RE::BSReadWriteLock* GetWorldLock(void* bhkWorld);
    void* GetHkpWorld(void* bhkWorld);

    struct WorldWriteLock {
        RE::BSReadWriteLock* lock{ nullptr };
        explicit WorldWriteLock(void* bhkWorld) : lock(GetWorldLock(bhkWorld)) { if (lock) lock->LockForWrite(); }
        ~WorldWriteLock() { if (lock) lock->UnlockForWrite(); }
        WorldWriteLock(const WorldWriteLock&) = delete;
        WorldWriteLock& operator=(const WorldWriteLock&) = delete;
    };
    struct WorldReadLock {
        RE::BSReadWriteLock* lock{ nullptr };
        explicit WorldReadLock(void* bhkWorld) : lock(GetWorldLock(bhkWorld)) { if (lock) lock->LockForRead(); }
        ~WorldReadLock() { if (lock) lock->UnlockForRead(); }
        WorldReadLock(const WorldReadLock&) = delete;
        WorldReadLock& operator=(const WorldReadLock&) = delete;
    };

    constexpr int kMaxListChildren = 32;
    struct BodyDesc {
        float         posM[3]{};
        float         quat[4]{ 0, 0, 0, 1 };
        float         lengthM{ 0.1f };
        float         radiusM{ 0.015f };
        float         massKg{ 0.1f };
        float         inertiaMult{ 1.f };
        float         linearDamping{ 0.f };
        float         angularDamping{ 0.f };
        float         gravityFactor{ 1.f };
        float         friction{ 0.2f };
        float         restitution{ 0.1f };
        float         maxLinearVelocity{ 20.f };
        float         maxAngularVelocity{ 40.f };
        std::uint32_t filterInfo{ 0 };
        std::uint32_t materialId{ kSilentMaterialId };
        bool          keyframed{ false };

        bool          customEnds{ false };
        float         endA[3]{}, endB[3]{};

        float         inertiaIsoKgM2{ 0.f };

        bool          comAtOrigin{ false };

        int           nExtra{ 0 };
        const float (*extraA)[3]{ nullptr };
        const float (*extraB)[3]{ nullptr };
        const float*  extraR{ nullptr };

        bool          customCom{ false };
        float         comM[3]{};

        std::int8_t   shapeKeys{ -1 };
    };

    void* CreateCapsuleBodyLocked(void* bhkWorld, const BodyDesc& d);

    struct ListShapeReport {
        int         built{ 0 };
        int         fellBack{ 0 };
        std::string first;
        std::string lastFailure;
    };
    ListShapeReport TakeListShapeReport();

    void  RemoveBodyLocked(void* bhkBody, void* bhkWorld);

    void* CreateCapsuleBodyInHkpWorld(void* hkpWorld, const BodyDesc& d);

    void* CreateCapsuleBodyDetached(const BodyDesc& d);

    bool  AddBodyToHkpWorld(void* hkpWorld, void* bhkBody);
    void  RemoveBodyFromHkpWorld(void* bhkBody, void* hkpWorld);
    bool  AddJointToHkpWorld(void* hkpWorld, void* wrapper, void* bhkA, void* bhkB);

    bool  ReAddJointToHkpWorld(void* hkpWorld, void* wrapper);

    int   RemoveJointFromHkpWorld(void* hkpWorld, void* wrapper);
    void* InstanceOfJoint(void* wrapper);

    void  RefilterInHkpWorld(void* hkpWorld, void* bhkBody);

    void  RefilterInHkpWorldMode(void* hkpWorld, void* bhkBody, bool a_disableOnly);

    struct BoxDesc {
        float         posM[3]{};
        float         quat[4]{ 0, 0, 0, 1 };
        float         halfM[3]{ 0.01f, 0.01f, 0.01f };
        std::uint32_t filterInfo{ 0 };

        bool          dynamic{ false };
        float         massKg{ 1.f };
        float         inertiaIsoKgM2{ 0.01f };
        float         maxLinearVelocity{ 200.f };
        float         maxAngularVelocity{ 500.f };
    };
    void* CreateBoxBodyInHkpWorld(void* hkpWorld, const BoxDesc& d);

    void* MakeOwnBoxShape(const float a_halfM[3], void** a_hkShape);

    bool  ReleaseOwnBoxShape(void* a_bhkShape, std::int64_t* a_countBefore);

    struct RoomBodyDesc {
        void*         hkShape{ nullptr };
        std::uint32_t filterInfo{ 0 };
        float         posM[3]{};
        float         quat[4]{ 0, 0, 0, 1 };
        float         friction{ 0.f }, restitution{ 0.f };
        std::int8_t   quality{ kQualityKeyframed };
    };
    struct RoomBodyMade {
        void*         hkBody{ nullptr };
        void*         shapeAtBirth{ nullptr };
        void*         userAtBirth{ nullptr };
        int           qualityAfterCtor{ -128 }, qualityNow{ -128 };
        std::int64_t  shapeHavok[2]{ -1, -1 };
        std::int64_t  shapeWrap[2]{ -1, -1 };
        float         depth{ -1.f };
        const char*   refused{ nullptr };
    };
    void* CreateRoomBodyDetached(const RoomBodyDesc& d, RoomBodyMade& a_out);

    bool  SetContactReport(void* a_hkBody, std::uint16_t a_delay, std::uint8_t a_keys);

    struct RoomBodyDeath {
        int            step{ 0 };
        int            pairsBefore{ -1 };

        void*          worldNow{ nullptr };
        void*          shapeNow{ nullptr };
        void*          userNow{ nullptr };
        std::int64_t   wrapCount{ -1 }, hkCount{ -1 };
        std::uintptr_t localFrame{ 0 }, bhk18{ 0 };
        int            quality{ -128 };
        std::int64_t   shapeHavok[2]{ -1, -1 }, shapeWrap[2]{ -1, -1 };
        bool           last{ false };
        bool           wasIn{ false };
    };
    bool DestroyRoomBody(void* a_bhk, void* a_hkpWorld, void* a_shapeAtBirth, void* a_userAtBirth, bool a_ownShape, RoomBodyDeath& a_out);

    bool  BoxHalfExtents(void* hkBody, float out[3]);
    bool  SetBoxHalfExtents(void* hkBody, const float h[3]);

    struct ShapeRead {
        int   kind{ 0 };
        float c[3]{}, h[3]{};
        int   n{ 0 };
        float a[kMaxListChildren][3]{}, b[kMaxListChildren][3]{}, r[kMaxListChildren]{};
        bool  fromBounds{ false };
    };
    bool  ReadShapeLocal(void* hkBody, ShapeRead& out);

    bool  ReadShapeLocalFast(void* hkBody, ShapeRead& out);

    bool  RewriteCapsules(void* hkBody, int n, const float a[][3], const float b[][3], const float r[]);

    void* HkOf(void* bhkBody);
    bool  InWorld(void* bhkBody, void* bhkWorld);
    bool  BodyTransform(void* hkBody, float rot[9], float posM[3]);
    void  SetPose(void* hkBody, const float posM[3], const float quat[4]);
    void  ZeroVelocity(void* hkBody);

    bool  GetVelocity(void* hkBody, float linOut[3], float angOut[3]);
    void  SetVelocity(void* hkBody, const float lin[3], const float ang[3]);
    void  KeyframeTo(void* hkBody, const float posM[3], const float quat[4], float invDt);
    bool  ReadBackMass(void* hkBody, float& massOut, float inertiaInvOut[3]);

    bool  SetMassLive(void* hkBody, float a_kg);
    void  SetActivated(void* bhkBody, bool on);

    void  RefilterLocked(void* bhkWorld, void* bhkBody);

    constexpr std::uint64_t kMotionTypeDynamic = 1;
    constexpr std::uint64_t kMotionTypeFixed   = 5;
    void  SetFilterWord(void* hkBody, std::uint32_t word);

    int   QualityByte(void* a_hkBody);
    bool  SetQualityByte(void* a_hkBody, int a_q);
    void  SetMotionTypeLocked(void* bhkBody, std::uint64_t motionType);

    struct JointDesc {
        float pivotA[3]{}, pivotB[3]{};
        float twistA[3]{ 1, 0, 0 }, twistB[3]{ 1, 0, 0 };
        float planeA[3]{ 0, 0, 1 }, planeB[3]{ 0, 0, 1 };
        float twistLo{ -0.02f }, twistHi{ 0.02f };
        float cone{ 0.2f };
        float tau{ 0.8f };
        float friction{ 0.f };
    };

    void* MakeRagdollJoint(void* hkA, void* hkB, const JointDesc& j, std::uint32_t group, std::string* a_defaults);

    void* MakeRagdollJointSoft(void* hkA, void* hkB, const JointDesc& j, std::uint32_t group, float a_strength, std::string* a_why);

    void* MakeDistanceLink(void* hkA, void* hkB, const float a_pivotA[3], const float a_pivotB[3], float a_lengthM, std::uint32_t group,
                           std::string* a_why, float a_strength = 1.f);

    void* MakeDistanceLinkEx(void* hkA, void* hkB, const float a_pivotA[3], const float a_pivotB[3], float a_lengthM, std::uint32_t group,
                             std::string* a_why, float a_strength, void** a_ssData);

    bool  SetLinkLength(void* a_ssData, float a_lengthM);
    void  AddJointLocked(void* bhkWorld, void* wrapper, void* bhkA, void* bhkB);

    void  DestroyJointLocked(void* wrapper, void* bhkA, void* bhkB);
    bool  JointInWorld(void* wrapper);

    struct TieInfo {
        void*         malleable{ nullptr };
        void*         ballSocket{ nullptr };
        float         strengthRead{ -1.f };
        int           solvingMethod{ -1 };
        int           stabEnabled{ -1 };
        std::uint16_t memSize{ 0 };
        std::uintptr_t malleableVtRva{ 0 };
    };
    bool  S1fTieEngineCheck(std::string* a_why);
    void* MakeTie(void* hkShell, void* hkMass, const float a_pivotA[3], const float a_pivotB[3], float a_strength, std::uint32_t group,
                  TieInfo* a_info, std::string* a_why);

    bool  SetTieStrength(void* a_malleable, float a_strength);

    struct SlideBoxDesc {
        float pivotPiece[3]{}, pivotParent[3]{};
        float axPiece[3][3]{ { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 } };
        float axParent[3][3]{ { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 } };
        float lo[3]{}, hi[3]{};
    };
    bool  S1fSlideEngineCheck(std::string* a_why);
    void* MakeSlideBox(void* hkPiece, void* hkParent, const SlideBoxDesc& a_d, std::uint32_t group, std::string* a_why);

    void* MakeSlideBoxEx(void* hkPiece, void* hkParent, const SlideBoxDesc& a_d, std::uint32_t group, std::string* a_why, void** a_data);

    bool  SetSlideLimit(void* a_data, int a_axis, float a_lo, float a_hi);

    bool  SetTiePivots(void* a_ballSocket, const float a_pivotA[3], const float a_pivotB[3]);
    std::uint64_t S1fSlideObjectsKept();
    std::size_t   S1fSlideObjectBytes();

    int   ContactDelayOf(const void* a_hkBody);
    int   ContactKeysOf(const void* a_hkBody);

    bool  WorldGravity(const void* a_hkpWorld, float a_out[3]);

    void QuatFromRot(const float m[9], float q[4]);
    void RotFromQuat(const float q[4], float m[9]);
    void NlerpQuat(const float a[4], const float b[4], float t, float out[4]);
    void RotFromNi(const RE::NiMatrix3& n, float m[9]);
    void NiFromRot(const float m[9], RE::NiMatrix3& n);
    void MulRot(const float a[9], const float b[9], float out[9]);
    void MulRotT(const float a[9], const float b[9], float out[9]);
    void MulVec(const float m[9], const float v[3], float out[3]);
    void MulVecT(const float m[9], const float v[3], float out[3]);
    float AngleBetweenDeg(const float a[3], const float b[3]);
    void  QuatMul(const float a[4], const float b[4], float out[4]);
    void  QuatRotVec(const float q[4], float out[3]);

}
