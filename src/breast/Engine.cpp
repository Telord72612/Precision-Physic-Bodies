// Engine.cpp - makes Havok bodies, shapes and joints
#include "Engine.h"

namespace PpbBreast::Engine {

    namespace {

        using _bhkRigidBodyCinfo_ctor   = void (*)(void*);
        using _bhkRigidBody_ctor        = void (*)(void*, void*);
        using _bhkRigidBody_setActivated = void (*)(void*, bool);
        using _hkpWorld_AddEntity       = void* (*)(void*, void*, int);
        using _hkpWorld_RemoveEntity    = void* (*)(void*, char*, void*);
        using _applyHardKeyFrame        = void (*)(const RE::hkVector4&, const RE::hkQuaternion&, float, void*);
        using _setPositionAndRotation   = void (*)(void*, const RE::hkVector4&, const RE::hkQuaternion&);
        using _bhkGroupConstraint_ctor  = void (*)(void*, void*);
        using _bhkWorld_AddConstraint   = void (*)(void*, void*);
        using _bhkRigidBody_ConstraintArray = void (*)(void*, void*);
        using _removeReference          = void (*)(void*);
        using _Ragdoll_setInBodySpace   = void (*)(void*, const float*, const float*, const float*, const float*, const float*, const float*);
        using _CreateConstraintData     = void (*)(void*);

        inline auto fn_bhkRigidBodyCinfo_ctor() { static REL::Relocation<_bhkRigidBodyCinfo_ctor> f{ REL::Offset(0xE06110) }; return f.get(); }
        inline auto fn_bhkRigidBody_ctor()      { static REL::Relocation<_bhkRigidBody_ctor> f{ REL::Offset(0x2AEC80) }; return f.get(); }
        inline auto fn_setActivated()           { static REL::Relocation<_bhkRigidBody_setActivated> f{ REL::Offset(0xE085D0) }; return f.get(); }
        inline auto fn_AddEntity()              { static REL::Relocation<_hkpWorld_AddEntity> f{ REL::Offset(0xAB0CB0) }; return f.get(); }
        inline auto fn_RemoveEntity()           { static REL::Relocation<_hkpWorld_RemoveEntity> f{ REL::Offset(0xAB0E50) }; return f.get(); }
        inline auto fn_applyHardKeyFrame()      { static REL::Relocation<_applyHardKeyFrame> f{ REL::Offset(0xAF6DD0) }; return f.get(); }

        inline auto fn_setPositionAndRotation() { static REL::Relocation<_setPositionAndRotation> f{ REL::Offset(0xAA9030) }; return f.get(); }

        inline auto fn_bhkGroupConstraint_ctor(){ static REL::Relocation<_bhkGroupConstraint_ctor> f{ REL::Offset(0xE62630) }; return f.get(); }
        inline auto fn_bhkWorld_AddConstraint() { static REL::Relocation<_bhkWorld_AddConstraint> f{ REL::Offset(0xDFA810) }; return f.get(); }

        using _hkpWorld_AddConstraint = void* (*)(void*, void*);
        inline auto fn_hkpWorld_AddConstraint() { static REL::Relocation<_hkpWorld_AddConstraint> f{ REL::Offset(0xAB1A80) }; return f.get(); }

        using _bhkBoxShape_ctor = void (*)(void*, const float*);
        inline auto fn_bhkBoxShape_ctor() { static REL::Relocation<_bhkBoxShape_ctor> f{ REL::Offset(0x2AEB70) }; return f.get(); }
        inline auto fn_AddConstraintToArray()   { static REL::Relocation<_bhkRigidBody_ConstraintArray> f{ REL::Offset(0xE08B10) }; return f.get(); }
        inline auto fn_RemoveConstraintFromArray() { static REL::Relocation<_bhkRigidBody_ConstraintArray> f{ REL::Offset(0xE08A70) }; return f.get(); }
        inline auto fn_removeReference()        { static REL::Relocation<_removeReference> f{ REL::Offset(0xA01340) }; return f.get(); }

        using _bhkRigidBody_SetMotionType = void (*)(void*, std::uint64_t, int, int);
        inline auto fn_SetMotionType() { static REL::Relocation<_bhkRigidBody_SetMotionType> f{ REL::Offset(0xE08040) }; return f.get(); }
        using _UpdateCollisionFilterOnEntity = void (*)(void*, void*, int, int);
        inline auto fn_UpdateCollisionFilterOnEntity() { static REL::Relocation<_UpdateCollisionFilterOnEntity> f{ REL::Offset(0xAB3110) }; return f.get(); }
        inline auto fn_Ragdoll_setInBodySpace() { static REL::Relocation<_Ragdoll_setInBodySpace> f{ REL::Offset(0xAC16E0) }; return f.get(); }
        inline void* VtblRagdollCinfo()  { static REL::Relocation<void*> v{ REL::Offset(0x1830F38) }; return v.get(); }
        inline void* VtblBaseCinfo()     { static REL::Relocation<void*> v{ REL::Offset(0x161D218) }; return v.get(); }

        inline void* VtblStiffSpringCinfo() { static REL::Relocation<void*> v{ REL::Offset(0x18247D8) }; return v.get(); }
        inline void* VtblStiffSpringData()  { static REL::Relocation<void*> v{ REL::Offset(0x17B5690) }; return reinterpret_cast<void*>(v.address()); }

        constexpr std::size_t kSsPivotsAtom = 0x20, kSsPivotA = 0x30, kSsPivotB = 0x40, kSsSpringAtom = 0x50, kSsLength = 0x54;

        inline void* VtblMalleableCinfo()      { static REL::Relocation<void*> v{ REL::Offset(0x182C5F8) }; return v.get(); }
        inline void* VtblMalleableData()       { static REL::Relocation<void*> v{ REL::Offset(0x17B7EE8) }; return reinterpret_cast<void*>(v.address()); }
        inline void* VtblMalleableDataSkyrim() { static REL::Relocation<void*> v{ REL::Offset(0x182C558) }; return reinterpret_cast<void*>(v.address()); }
        using _MalleableSetWrapped  = void (*)(void* a_cinfo, void* a_data);
        using _MalleableSetStrength = void (*)(void* a_cinfo, float a_strength);
        inline auto fn_MalleableSetWrapped()  { static REL::Relocation<_MalleableSetWrapped> f{ REL::Offset(0xE3DE70) }; return f.get(); }
        inline auto fn_MalleableSetStrength() { static REL::Relocation<_MalleableSetStrength> f{ REL::Offset(0xE3DE90) }; return f.get(); }

        inline void* VtblHkpCapsuleShape() { static REL::Relocation<void*> v{ REL::Offset(0x17A96B8) }; return reinterpret_cast<void*>(v.address()); }
        inline void* VtblBhkCapsuleShape() { static REL::Relocation<void*> v{ REL::Offset(0x182ADD8) }; return reinterpret_cast<void*>(v.address()); }

        using _bhkListShape_ctor = void* (*)(void* a_mem0x30, void* a_cinfo);
        inline auto fn_bhkListShape_ctor() { static REL::Relocation<_bhkListShape_ctor> f{ REL::Offset(0xE18840) }; return f.get(); }
        inline void* VtblBhkListShape()          { static REL::Relocation<void*> v{ REL::Offset(0x18269B0) }; return reinterpret_cast<void*>(v.address()); }
        inline void* VtblHkpListShape()          { static REL::Relocation<void*> v{ REL::Offset(0x17AD218) }; return reinterpret_cast<void*>(v.address()); }
        inline void* VtblHkpListShapeContainer() { static REL::Relocation<void*> v{ REL::Offset(0x17AD288) }; return reinterpret_cast<void*>(v.address()); }
        constexpr std::int32_t kShapeList      = 9;
        constexpr std::int32_t kDontDeallocate = static_cast<std::int32_t>(0x80000000u);
        struct PortHkArray {
            void*        data;
            std::int32_t size;
            std::int32_t capAndFlags;
        };
        static_assert(sizeof(PortHkArray) == 0x10);
        struct PortBhkListShapeCinfo {
            std::uint32_t unk00{ 0 }, pad04{ 0 };
            PortHkArray   shapes{};
            PortHkArray   filterInfos{};
        };
        static_assert(sizeof(PortBhkListShapeCinfo) == 0x28);
        static_assert(offsetof(PortBhkListShapeCinfo, shapes) == 0x08 && offsetof(PortBhkListShapeCinfo, filterInfos) == 0x18);

        constexpr std::size_t kListUserData = 0x10, kListType = 0x18, kListContainerVptr = 0x20, kListChildData = 0x30,
                              kListChildSize = 0x38, kListNumDisabled = 0x42, kListHalfExt = 0x50, kListCentre = 0x60,
                              kListEnabled = 0x70, kListChildStride = 0x20, kListChildFilter = 0x08;
        constexpr std::size_t kBhkListShapeSize = 0x30;

        bool ListCtorBytesOk() {
            static const bool ok = [] {
                const auto* p = reinterpret_cast<const std::uint8_t*>(REL::Offset(0xE18840).address());
                static constexpr std::uint8_t kCallBase[]  = { 0xE8, 0x3D, 0x7E, 0x01, 0x00 };
                static constexpr std::uint8_t kLeaVtbl[]   = { 0x48, 0x8D, 0x05, 0x1D, 0xE1, 0xA0, 0x00 };
                static constexpr std::uint8_t kCallBuild[] = { 0xE8, 0xCC, 0x7F, 0x04, 0x00 };
                return std::memcmp(p + 0x1E, kCallBase, sizeof(kCallBase)) == 0 && std::memcmp(p + 0x4C, kLeaVtbl, sizeof(kLeaVtbl)) == 0 &&
                       std::memcmp(p + 0x5F, kCallBuild, sizeof(kCallBuild)) == 0;
            }();
            return ok;
        }

        std::mutex      g_listMx;
        ListShapeReport g_listReport;

        constexpr std::size_t kBhkWorldLockOffset       = 0xC598;
        constexpr std::size_t kBhkWorldHkpWorldOffset   = 0x10;
        constexpr std::size_t kBhkGroupConstraintSize   = 0x28;
        constexpr std::size_t kBhkConstraintInstanceOff = 0x10;
        constexpr std::size_t kBhkGroupCollisionGroupOff = 0x20;
        constexpr std::size_t kRemoveFromCurrentWorldVFunc = 0x2A;

        struct PortHkpCapsuleShape {
            void*         vptr;              // 0x00
            std::uint16_t memSizeAndFlags;
            std::int16_t  referenceCount;    // 0x0A
            std::uint32_t pad0C;
            void*         userData;
            std::int32_t  type;              // 0x18  HK_SHAPE_CAPSULE
            std::uint32_t pad1C;
            float         radius;            // 0x20
            std::uint32_t pad24[3];
            float         vertexA[4];
            float         vertexB[4];        // 0x40  .w = radius
        };
        static_assert(sizeof(PortHkpCapsuleShape) == 0x50);
        static_assert(offsetof(PortHkpCapsuleShape, radius) == 0x20);
        static_assert(offsetof(PortHkpCapsuleShape, vertexA) == 0x30);

        struct PortBhkShape {
            std::uint8_t  head[0x10];
            void*         shape;             // 0x10
            std::uint64_t unk18;
            std::uint32_t materialId;        // 0x20
            std::uint32_t pad24;
        };
        static_assert(sizeof(PortBhkShape) == 0x28);

        struct PortBhkRigidBody {
            std::uint8_t  head[0x10];
            void*         hkBody;            // 0x10
            std::uint64_t unk18;
            std::uint8_t  flags;             // 0x20
            std::uint8_t  pad21[7];
            std::uint8_t  constraints[0x18]; // 0x28
        };
        static_assert(sizeof(PortBhkRigidBody) == 0x40);

        struct HkRigidBodyCinfo {
            std::uint32_t collisionFilterInfo;              // 00
            std::uint32_t pad04;
            void*         shape;                            // 08
            void*         localFrame;                       // 10
            std::int8_t   collisionResponse;                // 18
            std::uint8_t  pad19;
            std::uint16_t contactPointCallbackDelay;
            std::uint32_t pad1C;
            alignas(16) float position[4];                  // 20
            float         rotation[4];                      // 30
            float         linearVelocity[4];                // 40
            float         angularVelocity[4];
            float         inertiaTensor[12];
            float         centerOfMass[4];
            float         mass;
            float         linearDamping;
            float         angularDamping;
            float         timeFactor;
            float         gravityFactor;
            float         friction;
            float         rollingFrictionMultiplier;
            float         restitution;
            float         maxLinearVelocity;
            float         maxAngularVelocity;
            float         allowedPenetrationDepth;
            std::int8_t   motionType;
            std::uint8_t  enableDeactivation;
            std::int8_t   solverDeactivation;
            std::int8_t   qualityType;
            std::int8_t   autoRemoveLevel;
            std::uint8_t  responseModifierFlags;
            std::int8_t   numShapeKeysInContactPointProperties;
            std::uint8_t  forceCollideOntoPpu;
            std::uint8_t  padD4[12];
        };
        static_assert(offsetof(HkRigidBodyCinfo, shape) == 0x08);
        static_assert(offsetof(HkRigidBodyCinfo, position) == 0x20);
        static_assert(offsetof(HkRigidBodyCinfo, inertiaTensor) == 0x60);
        static_assert(offsetof(HkRigidBodyCinfo, centerOfMass) == 0x90);
        static_assert(offsetof(HkRigidBodyCinfo, mass) == 0xA0);
        static_assert(offsetof(HkRigidBodyCinfo, gravityFactor) == 0xB0);
        static_assert(offsetof(HkRigidBodyCinfo, maxLinearVelocity) == 0xC0);
        static_assert(offsetof(HkRigidBodyCinfo, motionType) == 0xCC);
        static_assert(offsetof(HkRigidBodyCinfo, qualityType) == 0xCF);
        static_assert(sizeof(HkRigidBodyCinfo) == 0xE0);

        struct PortBhkRigidBodyCinfo {
            std::uint32_t collisionFilterInfo;   // 0x00
            std::uint32_t pad04;
            void*         shape;                 // 0x08
            std::uint8_t  unk10;
            std::uint8_t  pad11[7];
            std::uint64_t unk18;
            std::uint32_t unk20;
            float         unk24;
            std::uint8_t  unk28;
            std::uint8_t  pad29;
            std::uint16_t unk2A;
            std::uint32_t pad2C;
            HkRigidBodyCinfo hk;                 // 0x30
        };
        static_assert(offsetof(PortBhkRigidBodyCinfo, shape) == 0x08);
        static_assert(offsetof(PortBhkRigidBodyCinfo, hk) == 0x30);

        struct CinfoBase {
            void*         vtbl{ nullptr };            // 0x00
            void*         constraintData{ nullptr };  // 0x08
            std::uint32_t priority{ 1 };
            std::uint32_t pad14{ 0 };
            void*         rigidBodyA{ nullptr };
            void*         rigidBodyB{ nullptr };      // 0x20
        };
        static_assert(offsetof(CinfoBase, rigidBodyA) == 0x18);

        void* GameHeapAllocate(std::size_t bytes, bool aligned16) {
            auto* mm = RE::MemoryManager::GetSingleton();
            if (!mm) return nullptr;
            void* p = aligned16 ? mm->Allocate(bytes, 0x10, true) : mm->Allocate(bytes, 0, false);
            if (p) std::memset(p, 0, bytes);
            return p;
        }

        void* InstanceOf(void* wrapper) {
            return *reinterpret_cast<void**>(static_cast<char*>(wrapper) + kBhkConstraintInstanceOff);
        }

        static_assert(offsetof(RE::hkpRagdollConstraintData, atoms) == 0x20);
    }

    bool IsLikelyPointer(const void* p) {
        const auto v = reinterpret_cast<std::uintptr_t>(p);
        return v >= 0x10000 && (v & 0x7) == 0 && (v >> 32) != 0;
    }
    RE::BSReadWriteLock* GetWorldLock(void* bhkWorld) {
        if (!IsLikelyPointer(bhkWorld)) return nullptr;
        return reinterpret_cast<RE::BSReadWriteLock*>(static_cast<char*>(bhkWorld) + kBhkWorldLockOffset);
    }
    void* GetHkpWorld(void* bhkWorld) {
        if (!IsLikelyPointer(bhkWorld)) return nullptr;
        return *reinterpret_cast<void**>(static_cast<char*>(bhkWorld) + kBhkWorldHkpWorldOffset);
    }

    namespace {

        PortHkpCapsuleShape* MakeCapsuleShape(const float a_a[3], const float a_b[3], float a_r, std::uint32_t a_materialId) {
            auto* cap = static_cast<PortHkpCapsuleShape*>(GameHeapAllocate(sizeof(PortHkpCapsuleShape), true));
            if (!cap) return nullptr;
            cap->vptr            = VtblHkpCapsuleShape();
            cap->memSizeAndFlags = 0;
            cap->referenceCount  = 1;
            cap->type            = kShapeCapsule;
            cap->radius          = a_r;
            cap->vertexA[0] = a_a[0]; cap->vertexA[1] = a_a[1]; cap->vertexA[2] = a_a[2]; cap->vertexA[3] = a_r;
            cap->vertexB[0] = a_b[0]; cap->vertexB[1] = a_b[1]; cap->vertexB[2] = a_b[2]; cap->vertexB[3] = a_r;

            auto* shapeW = static_cast<PortBhkShape*>(GameHeapAllocate(sizeof(PortBhkShape), false));
            if (!shapeW) return nullptr;
            *reinterpret_cast<void**>(shapeW->head)               = VtblBhkCapsuleShape();
            *reinterpret_cast<std::uint32_t*>(shapeW->head + 0x8) = 1;   // NiRefObject refcount
            shapeW->shape      = cap;
            shapeW->materialId = a_materialId;
            cap->userData      = shapeW;
            return cap;
        }

        template <class T>
        T At(const void* a_p, std::size_t a_off) {
            T v;
            std::memcpy(&v, static_cast<const char*>(a_p) + a_off, sizeof(T));
            return v;
        }

        std::string ListSelfCheck(void* a_bl, void* a_hl, PortHkpCapsuleShape* const* a_caps, int a_n) {
            if (At<void*>(a_bl, 0) != VtblBhkListShape()) return "the bhkListShape vtable";
            if (!IsLikelyPointer(a_hl)) return "no hkpListShape at bhkListShape+0x10";
            if (At<void*>(a_hl, 0) != VtblHkpListShape() || At<void*>(a_hl, kListContainerVptr) != VtblHkpListShapeContainer())
                return "the hkpListShape vtables";
            if (const auto t = At<std::int32_t>(a_hl, kListType); t != kShapeList) return fmt::format("shape type {} (9 expected)", t);
            if (At<void*>(a_hl, kListUserData) != a_bl) return "its userData is not the bhkListShape";
            if (const auto c = At<std::int32_t>(a_hl, kListChildSize); c != a_n) return fmt::format("{} children ({} expected)", c, a_n);
            if (At<std::uint16_t>(a_hl, kListNumDisabled) != 0 || At<std::uint32_t>(a_hl, kListEnabled) != 0xFFFFFFFFu) return "disabled children";
            const auto* ch = At<const char*>(a_hl, kListChildData);
            if (!IsLikelyPointer(ch)) return "no child array";
            for (int i = 0; i < a_n; ++i)
                if (At<const void*>(ch, i * kListChildStride) != a_caps[i] || At<std::uint32_t>(ch, i * kListChildStride + kListChildFilter) != 0)
                    return fmt::format("child {} is not our capsule with filter 0", i);
            float lo[3]{ 1e30f, 1e30f, 1e30f }, hi[3]{ -1e30f, -1e30f, -1e30f };
            for (int i = 0; i < a_n; ++i)
                for (int k = 0; k < 3; ++k) {
                    const float r = a_caps[i]->radius;
                    lo[k] = (std::min)(lo[k], (std::min)(a_caps[i]->vertexA[k], a_caps[i]->vertexB[k]) - r);
                    hi[k] = (std::max)(hi[k], (std::max)(a_caps[i]->vertexA[k], a_caps[i]->vertexB[k]) + r);
                }
            for (int k = 0; k < 3; ++k) {
                const float he = At<float>(a_hl, kListHalfExt + 4 * k), ce = At<float>(a_hl, kListCentre + 4 * k);
                if (!std::isfinite(he) || !std::isfinite(ce) || !(he > 0.f) || he > 50.f) return fmt::format("AABB axis {}: {} / {}", k, he, ce);
                if (std::fabs(he - 0.5f * (hi[k] - lo[k])) > 1e-4f || std::fabs(ce - 0.5f * (hi[k] + lo[k])) > 1e-4f)
                    return fmt::format("AABB axis {}: half {:.5f} centre {:.5f} vs ours {:.5f} / {:.5f} m", k, he, ce, 0.5f * (hi[k] - lo[k]),
                                       0.5f * (hi[k] + lo[k]));
            }
            return {};
        }

        void* MakeListShape(PortHkpCapsuleShape* a_first, const BodyDesc& d) {
            const int n = 1 + std::clamp(d.nExtra, 0, kMaxListChildren - 1);
            auto fail = [&](std::string a_why) -> void* {
                std::scoped_lock l(g_listMx);
                ++g_listReport.fellBack;
                g_listReport.lastFailure = std::move(a_why);
                return a_first;
            };
            if (!ListCtorBytesOk()) return fail("the bhkListShape ctor 0xE18840 has unexpected bytes (another exe, or a mod's detour)");
            if (n > 1 && (!d.extraA || !d.extraB || !d.extraR)) return fail("no child arrays were given");
            PortHkpCapsuleShape* caps[kMaxListChildren]{};
            caps[0] = a_first;
            for (int c = 1; c < n; ++c) {
                caps[c] = MakeCapsuleShape(d.extraA[c - 1], d.extraB[c - 1], (std::max)(d.extraR[c - 1], 0.001f), d.materialId);
                if (!caps[c]) return fail("out of memory for a list child capsule");
            }

            void* ptrs[kMaxListChildren]{};
            for (int c = 0; c < n; ++c) ptrs[c] = caps[c];
            PortBhkListShapeCinfo lci;
            lci.shapes      = { ptrs, n, kDontDeallocate | n };
            lci.filterInfos = { nullptr, 0, kDontDeallocate };
            void* bl = GameHeapAllocate(kBhkListShapeSize, false);
            if (!bl) return fail("out of memory for the bhkListShape");
            fn_bhkListShape_ctor()(bl, &lci);
            static_cast<RE::NiRefObject*>(bl)->IncRefCount();
            *reinterpret_cast<std::uint32_t*>(static_cast<char*>(bl) + 0x20) = d.materialId;
            void* hl = At<void*>(bl, 0x10);
            if (auto why = ListSelfCheck(bl, hl, caps, n); !why.empty())
                return fail("self-check: " + why);
            std::scoped_lock l(g_listMx);
            static bool firstDone = false;
            if (!firstDone) {
                firstDone = true;
                std::uint32_t wMin = 0xFFFFFFFFu, wMax = 0;
                for (int c = 0; c < n; ++c) {
                    const auto w = At<std::uint32_t>(caps[c]->userData, 8);
                    wMin = (std::min)(wMin, w);
                    wMax = (std::max)(wMax, w);
                }
                g_listReport.first = fmt::format(
                    "{} capsules; refcounts: bhkListShape {} (1 expected), hkpListShape {} (1), capsule wrappers {}..{} (2 each); AABB "
                    "half-extents {:.4f} {:.4f} {:.4f} m, centre {:.4f} {:.4f} {:.4f} m",
                    n, At<std::uint32_t>(bl, 8), At<std::int16_t>(hl, 0xA), wMin, wMax,
                    At<float>(hl, kListHalfExt), At<float>(hl, kListHalfExt + 4), At<float>(hl, kListHalfExt + 8), At<float>(hl, kListCentre),
                    At<float>(hl, kListCentre + 4), At<float>(hl, kListCentre + 8));
            }
            ++g_listReport.built;
            return hl;
        }
    }

    ListShapeReport TakeListShapeReport() {
        std::scoped_lock l(g_listMx);
        ListShapeReport out = std::move(g_listReport);
        g_listReport = {};
        return out;
    }

    namespace {
        void* CreateCapsuleBodyImpl(void* hkpW, const BodyDesc& d, bool a_bhkActivate);
    }
    void* CreateCapsuleBodyLocked(void* bhkWorld, const BodyDesc& d) {
        void* hkpW = GetHkpWorld(bhkWorld);
        if (!IsLikelyPointer(hkpW)) return nullptr;
        return CreateCapsuleBodyImpl(hkpW, d, true);
    }
    void* CreateCapsuleBodyInHkpWorld(void* hkpWorld, const BodyDesc& d) {
        if (!IsLikelyPointer(hkpWorld)) return nullptr;
        return CreateCapsuleBodyImpl(hkpWorld, d, false);
    }

    void* CreateCapsuleBodyDetached(const BodyDesc& d) { return CreateCapsuleBodyImpl(nullptr, d, false); }
    bool AddBodyToHkpWorld(void* hkpWorld, void* bhkBody) {
        void* hk = HkOf(bhkBody);
        if (!hk || !IsLikelyPointer(hkpWorld)) return false;
        if (static_cast<RE::hkpRigidBody*>(hk)->world != nullptr) return false;
        fn_AddEntity()(hkpWorld, hk, kDoActivate);
        return true;
    }
    namespace {
    void* CreateCapsuleBodyImpl(void* hkpW, const BodyDesc& d, bool a_bhkActivate) {

        const float r = (std::max)(d.radiusM, 0.001f);
        const float L = (std::max)(d.lengthM, 0.001f);
        float ea[3] = { 0.f, 0.f, 0.f }, eb[3] = { L, 0.f, 0.f };
        if (d.customEnds) { std::memcpy(ea, d.endA, sizeof(ea)); std::memcpy(eb, d.endB, sizeof(eb)); }
        PortHkpCapsuleShape* cap = MakeCapsuleShape(ea, eb, r, d.materialId);
        if (!cap) return nullptr;

        void* shape = d.nExtra > 0 ? MakeListShape(cap, d) : cap;

        PortBhkRigidBodyCinfo ci;
        std::memset(&ci, 0, sizeof(ci));
        fn_bhkRigidBodyCinfo_ctor()(&ci);
        auto& hk = ci.hk;
        ci.collisionFilterInfo = d.filterInfo;
        ci.shape               = shape;
        hk.collisionFilterInfo = d.filterInfo;
        hk.shape               = shape;
        hk.motionType          = d.keyframed ? kMotionKeyframed : kMotionDynamic;
        hk.qualityType         = d.keyframed ? kQualityKeyframed : kQualityMoving;

        const float m   = (std::max)(d.massKg, 0.001f);
        const float im  = (std::max)(d.inertiaMult, 0.01f);
        const float iax = (d.inertiaIsoKgM2 > 0.f ? d.inertiaIsoKgM2 : (std::max)(0.5f * m * r * r, 1e-6f)) * im;
        const float ip  = (d.inertiaIsoKgM2 > 0.f ? d.inertiaIsoKgM2 : (std::max)(m * (L * L / 12.f + r * r / 4.f), 1e-6f)) * im;
        std::memset(hk.inertiaTensor, 0, sizeof(hk.inertiaTensor));
        hk.inertiaTensor[0] = iax;
        hk.inertiaTensor[5] = ip;
        hk.inertiaTensor[10] = ip;
        hk.centerOfMass[0] = d.comAtOrigin ? 0.f : (ea[0] + eb[0]) * 0.5f; hk.centerOfMass[1] = d.comAtOrigin ? 0.f : (ea[1] + eb[1]) * 0.5f;
        hk.centerOfMass[2] = d.comAtOrigin ? 0.f : (ea[2] + eb[2]) * 0.5f; hk.centerOfMass[3] = 0.f;
        if (d.customCom) for (int c = 0; c < 3; ++c) hk.centerOfMass[c] = d.comM[c];
        hk.mass               = m;
        hk.linearDamping      = d.linearDamping;
        hk.angularDamping     = d.angularDamping;
        hk.gravityFactor      = d.gravityFactor;
        hk.friction           = d.friction;
        hk.restitution        = d.restitution;
        hk.maxLinearVelocity  = d.maxLinearVelocity;
        hk.maxAngularVelocity = d.maxAngularVelocity;

        hk.enableDeactivation = 0;
        hk.solverDeactivation = kSolverDeactivationOff;
        hk.position[0] = d.posM[0]; hk.position[1] = d.posM[1]; hk.position[2] = d.posM[2]; hk.position[3] = 0.f;
        hk.rotation[0] = d.quat[0]; hk.rotation[1] = d.quat[1]; hk.rotation[2] = d.quat[2]; hk.rotation[3] = d.quat[3];

        void* bodyMem = GameHeapAllocate(sizeof(PortBhkRigidBody), false);
        if (!bodyMem) return nullptr;
        fn_bhkRigidBody_ctor()(bodyMem, &ci);
        auto* body = static_cast<PortBhkRigidBody*>(bodyMem);
        if (!IsLikelyPointer(body->hkBody)) return nullptr;

        static_cast<RE::NiRefObject*>(bodyMem)->IncRefCount();
        if (a_bhkActivate) fn_setActivated()(bodyMem, true);
        if (d.shapeKeys >= 0)
            static_cast<RE::hkpRigidBody*>(body->hkBody)->numShapeKeysInContactPointProperties = static_cast<std::uint8_t>(d.shapeKeys);

        if (hkpW) fn_AddEntity()(hkpW, body->hkBody, kDoActivate);
        return bodyMem;
    }
    }

    void RemoveBodyFromHkpWorld(void* bhkBody, void* hkpWorld) {
        void* hk = HkOf(bhkBody);
        if (!hk || !IsLikelyPointer(hkpWorld)) return;
        if (static_cast<void*>(static_cast<RE::hkpRigidBody*>(hk)->world) != hkpWorld) return;
        char ret = 0;
        fn_RemoveEntity()(hkpWorld, &ret, hk);
    }

    void RemoveBodyLocked(void* bhkBody, void* bhkWorld) {
        void* hk = HkOf(bhkBody);
        if (!hk) return;
        void* hkpW = GetHkpWorld(bhkWorld);
        if (!IsLikelyPointer(hkpW)) return;
        if (static_cast<void*>(static_cast<RE::hkpRigidBody*>(hk)->world) != hkpW) return;
        char ret = 0;
        fn_RemoveEntity()(hkpW, &ret, hk);
    }

    void* HkOf(void* bhkBody) {
        if (!IsLikelyPointer(bhkBody)) return nullptr;
        void* hk = static_cast<PortBhkRigidBody*>(bhkBody)->hkBody;
        return IsLikelyPointer(hk) ? hk : nullptr;
    }
    bool InWorld(void* bhkBody, void* bhkWorld) {
        void* hk = HkOf(bhkBody);
        void* hkpW = GetHkpWorld(bhkWorld);
        return hk && hkpW && static_cast<void*>(static_cast<RE::hkpRigidBody*>(hk)->world) == hkpW;
    }
    void SetActivated(void* bhkBody, bool on) {
        if (IsLikelyPointer(bhkBody)) fn_setActivated()(bhkBody, on);
    }
    void SetFilterWord(void* hkBody, std::uint32_t word) {
        if (!IsLikelyPointer(hkBody)) return;
        static_cast<RE::hkpRigidBody*>(hkBody)->collidable.broadPhaseHandle.collisionFilterInfo.filter = word;
    }

    static_assert(offsetof(RE::hkpWorldObject, collidable) == 0x20, "hkpWorldObject::collidable stands at +0x20");
    static_assert(offsetof(RE::hkpCollidable, broadPhaseHandle) == 0x24, "hkpCollidable::broadPhaseHandle stands at +0x24");
    static_assert(offsetof(RE::hkpTypedBroadPhaseHandle, objectQualityType) == 6, "hkpTypedBroadPhaseHandle::objectQualityType stands at +6");
    static_assert(offsetof(RE::hkpWorldObject, collidable) + offsetof(RE::hkpCollidable, broadPhaseHandle) +
                      offsetof(RE::hkpTypedBroadPhaseHandle, objectQualityType) == 0x4A,
                  "the live quality byte is hkpRigidBody + 0x4A");
    int QualityByte(void* a_hkBody) {
        if (!IsLikelyPointer(a_hkBody)) return -128;
        return static_cast<int>(static_cast<RE::hkpRigidBody*>(a_hkBody)->collidable.broadPhaseHandle.objectQualityType);
    }
    bool SetQualityByte(void* a_hkBody, int a_q) {
        if (!IsLikelyPointer(a_hkBody)) return false;
        auto* rb = static_cast<RE::hkpRigidBody*>(a_hkBody);
        if (rb->world != nullptr) return false;
        rb->collidable.broadPhaseHandle.objectQualityType = static_cast<std::int8_t>(a_q);
        return static_cast<int>(rb->collidable.broadPhaseHandle.objectQualityType) == a_q;
    }
    void SetMotionTypeLocked(void* bhkBody, std::uint64_t motionType) {
        if (!HkOf(bhkBody)) return;
        fn_SetMotionType()(bhkBody, motionType, 1  , 0  );
    }
    void RefilterLocked(void* bhkWorld, void* bhkBody) {
        void* hk = HkOf(bhkBody);
        void* hkpW = GetHkpWorld(bhkWorld);
        if (!hk || !IsLikelyPointer(hkpW) || static_cast<void*>(static_cast<RE::hkpRigidBody*>(hk)->world) != hkpW) return;
        fn_UpdateCollisionFilterOnEntity()(hkpW, hk, 0  , 1  );
    }

    bool BodyTransform(void* hkBody, float rot[9], float posM[3]) {
        if (!IsLikelyPointer(hkBody)) return false;
        auto* ms = static_cast<RE::hkpRigidBody*>(hkBody)->GetMotionState();
        if (!ms) return false;
        const auto& t = ms->transform;
        const float* c0 = reinterpret_cast<const float*>(&t.rotation.col0);
        const float* c1 = reinterpret_cast<const float*>(&t.rotation.col1);
        const float* c2 = reinterpret_cast<const float*>(&t.rotation.col2);
        rot[0] = c0[0]; rot[3] = c0[1]; rot[6] = c0[2];
        rot[1] = c1[0]; rot[4] = c1[1]; rot[7] = c1[2];
        rot[2] = c2[0]; rot[5] = c2[1]; rot[8] = c2[2];
        const float* p = reinterpret_cast<const float*>(&t.translation);
        posM[0] = p[0]; posM[1] = p[1]; posM[2] = p[2];
        for (int i = 0; i < 9; ++i)
            if (!std::isfinite(rot[i])) return false;
        return std::isfinite(posM[0]) && std::isfinite(posM[1]) && std::isfinite(posM[2]);
    }
    void SetPose(void* hkBody, const float posM[3], const float quat[4]) {
        if (!IsLikelyPointer(hkBody)) return;
        const RE::hkVector4 p(posM[0], posM[1], posM[2], 0.f);
        RE::hkQuaternion q;
        q.vec = RE::hkVector4(quat[0], quat[1], quat[2], quat[3]);
        fn_setPositionAndRotation()(hkBody, p, q);
    }
    void ZeroVelocity(void* hkBody) {
        if (!IsLikelyPointer(hkBody)) return;
        auto* rb = static_cast<RE::hkpRigidBody*>(hkBody);
        rb->motion.linearVelocity  = RE::hkVector4(0.f, 0.f, 0.f, 0.f);
        rb->motion.angularVelocity = RE::hkVector4(0.f, 0.f, 0.f, 0.f);
    }
    bool GetVelocity(void* hkBody, float linOut[3], float angOut[3]) {
        if (!IsLikelyPointer(hkBody)) return false;
        const auto* rb = static_cast<RE::hkpRigidBody*>(hkBody);
        const float* l = reinterpret_cast<const float*>(&rb->motion.linearVelocity);
        const float* a = reinterpret_cast<const float*>(&rb->motion.angularVelocity);
        for (int i = 0; i < 3; ++i) { linOut[i] = l[i]; angOut[i] = a[i]; }
        return std::isfinite(l[0]) && std::isfinite(l[1]) && std::isfinite(l[2]) && std::isfinite(a[0]) && std::isfinite(a[1]) && std::isfinite(a[2]);
    }
    void SetVelocity(void* hkBody, const float lin[3], const float ang[3]) {
        if (!IsLikelyPointer(hkBody)) return;
        auto* rb = static_cast<RE::hkpRigidBody*>(hkBody);
        rb->motion.linearVelocity  = RE::hkVector4(lin[0], lin[1], lin[2], 0.f);
        rb->motion.angularVelocity = RE::hkVector4(ang[0], ang[1], ang[2], 0.f);
    }
    void KeyframeTo(void* hkBody, const float posM[3], const float quat[4], float invDt) {
        if (!IsLikelyPointer(hkBody)) return;
        const RE::hkVector4 p(posM[0], posM[1], posM[2], 0.f);
        RE::hkQuaternion q;
        q.vec = RE::hkVector4(quat[0], quat[1], quat[2], quat[3]);
        fn_applyHardKeyFrame()(p, q, invDt, hkBody);
    }
    bool ReadBackMass(void* hkBody, float& massOut, float inertiaInvOut[3]) {
        if (!IsLikelyPointer(hkBody)) return false;
        const auto& v = static_cast<RE::hkpRigidBody*>(hkBody)->motion.inertiaAndMassInv;
        const float* f = reinterpret_cast<const float*>(&v);
        massOut = f[3] > 0.f ? 1.f / f[3] : 0.f;
        inertiaInvOut[0] = f[0]; inertiaInvOut[1] = f[1]; inertiaInvOut[2] = f[2];
        return true;
    }
    bool SetMassLive(void* hkBody, float a_kg) {
        if (!IsLikelyPointer(hkBody) || !std::isfinite(a_kg) || !(a_kg > 0.f)) return false;
        auto& v = static_cast<RE::hkpRigidBody*>(hkBody)->motion.inertiaAndMassInv;
        float* const f = reinterpret_cast<float*>(&v);
        for (int i = 0; i < 4; ++i)
            if (!std::isfinite(f[i]) || !(f[i] > 0.f)) return false;
        const float k = 1.f / (a_kg * f[3]);
        if (!std::isfinite(k) || !(k > 0.f)) return false;
        for (int i = 0; i < 4; ++i) f[i] *= k;
        return std::fabs(1.f / f[3] - a_kg) <= 1e-3f * a_kg;
    }

    namespace {

        void* WrapCinfo(CinfoBase& a_cinfo, std::uint32_t a_group) {
            auto* mm = RE::MemoryManager::GetSingleton();
            void* wrapper = mm ? mm->Allocate(kBhkGroupConstraintSize, 0, false) : nullptr;
            if (!wrapper) {
                fn_removeReference()(a_cinfo.constraintData);
                return nullptr;
            }
            std::memset(wrapper, 0, kBhkGroupConstraintSize);
            fn_bhkGroupConstraint_ctor()(wrapper, &a_cinfo);
            fn_removeReference()(a_cinfo.constraintData);
            *reinterpret_cast<std::uint32_t*>(static_cast<char*>(wrapper) + kBhkGroupCollisionGroupOff) = a_group;
            if (!InstanceOf(wrapper)) {
                mm->Deallocate(wrapper, false);
                return nullptr;
            }
            static_cast<RE::NiRefObject*>(wrapper)->IncRefCount();
            return wrapper;
        }
    }

    void* MakeRagdollJoint(void* hkA, void* hkB, const JointDesc& j, std::uint32_t group, std::string* a_defaults) {
        alignas(16) std::uint8_t raw[0x80]{};
        auto* rc = reinterpret_cast<CinfoBase*>(raw);
        rc->vtbl       = VtblRagdollCinfo();
        rc->priority   = 1;
        rc->rigidBodyA = hkA;
        rc->rigidBodyB = hkB;
        reinterpret_cast<_CreateConstraintData>((*reinterpret_cast<void***>(rc))[4])(rc);
        auto* data = static_cast<RE::hkpRagdollConstraintData*>(rc->constraintData);
        if (!data) return nullptr;
        if (data->GetType() != kConstraintTypeRagdoll) {
            fn_removeReference()(data);
            return nullptr;
        }

        alignas(16) const float pA[4]{ j.pivotA[0], j.pivotA[1], j.pivotA[2], 0.f };
        alignas(16) const float pB[4]{ j.pivotB[0], j.pivotB[1], j.pivotB[2], 0.f };
        alignas(16) const float tA[4]{ j.twistA[0], j.twistA[1], j.twistA[2], 0.f };
        alignas(16) const float tB[4]{ j.twistB[0], j.twistB[1], j.twistB[2], 0.f };
        alignas(16) const float lA[4]{ j.planeA[0], j.planeA[1], j.planeA[2], 0.f };
        alignas(16) const float lB[4]{ j.planeB[0], j.planeB[1], j.planeB[2], 0.f };
        fn_Ragdoll_setInBodySpace()(data, pA, pB, lA, lB, tA, tB);

        auto& at = data->atoms;
        if (a_defaults && a_defaults->empty()) {
            *a_defaults = fmt::format("engine ragdoll defaults: twist[{:.3f},{:.3f}] cone[{:.3f},{:.3f}] planes[{:.3f},{:.3f}] "
                                      "enabled t{} c{} p{} tau {:.2f} friction {:.3f} motors {}",
                                      at.twistLimit.minAngle, at.twistLimit.maxAngle, at.coneLimit.minAngle, at.coneLimit.maxAngle,
                                      at.planesLimit.minAngle, at.planesLimit.maxAngle, at.twistLimit.enabled, at.coneLimit.enabled,
                                      at.planesLimit.enabled, at.twistLimit.angularLimitsTauFactor, at.angFriction.maxFrictionTorque,
                                      at.ragdollMotors.enabled);
        }

        if (at.ragdollMotors.enabled &&
            !(at.ragdollMotors.motors[0] && at.ragdollMotors.motors[1] && at.ragdollMotors.motors[2]))
            at.ragdollMotors.enabled = false;
        at.twistLimit.minAngle  = j.twistLo;
        at.twistLimit.maxAngle  = j.twistHi;
        at.coneLimit.maxAngle   = j.cone;
        at.planesLimit.minAngle = -1.5f;
        at.planesLimit.maxAngle =  1.5f;
        at.twistLimit.enabled = at.coneLimit.enabled = true;
        at.planesLimit.enabled = false;
        const float tau = std::clamp(j.tau, 0.f, 1.f);
        at.twistLimit.angularLimitsTauFactor = at.coneLimit.angularLimitsTauFactor = at.planesLimit.angularLimitsTauFactor = tau;
        at.angFriction.maxFrictionTorque = (std::max)(0.f, j.friction);

        CinfoBase base{};
        base.vtbl           = VtblBaseCinfo();
        base.constraintData = data;
        base.priority       = 1;
        base.rigidBodyA     = hkA;
        base.rigidBodyB     = hkB;
        return WrapCinfo(base, group);
    }

    void* MakeRagdollJointSoft(void* hkA, void* hkB, const JointDesc& j, std::uint32_t group, float a_strength, std::string* a_why) {
        alignas(16) std::uint8_t raw[0x80]{};
        auto* rc = reinterpret_cast<CinfoBase*>(raw);
        rc->vtbl       = VtblRagdollCinfo();
        rc->priority   = 1;
        rc->rigidBodyA = hkA;
        rc->rigidBodyB = hkB;
        reinterpret_cast<_CreateConstraintData>((*reinterpret_cast<void***>(rc))[4])(rc);
        auto* data = static_cast<RE::hkpRagdollConstraintData*>(rc->constraintData);
        if (!data) {
            if (a_why) *a_why = "the ragdoll cinfo made no constraint data";
            return nullptr;
        }
        if (data->GetType() != kConstraintTypeRagdoll) {
            if (a_why) *a_why = "the ragdoll cinfo made data of another type";
            fn_removeReference()(data);
            return nullptr;
        }
        alignas(16) const float pA[4]{ j.pivotA[0], j.pivotA[1], j.pivotA[2], 0.f };
        alignas(16) const float pB[4]{ j.pivotB[0], j.pivotB[1], j.pivotB[2], 0.f };
        alignas(16) const float tA[4]{ j.twistA[0], j.twistA[1], j.twistA[2], 0.f };
        alignas(16) const float tB[4]{ j.twistB[0], j.twistB[1], j.twistB[2], 0.f };
        alignas(16) const float lA[4]{ j.planeA[0], j.planeA[1], j.planeA[2], 0.f };
        alignas(16) const float lB[4]{ j.planeB[0], j.planeB[1], j.planeB[2], 0.f };
        fn_Ragdoll_setInBodySpace()(data, pA, pB, lA, lB, tA, tB);
        auto& at = data->atoms;
        if (at.ragdollMotors.enabled &&
            !(at.ragdollMotors.motors[0] && at.ragdollMotors.motors[1] && at.ragdollMotors.motors[2]))
            at.ragdollMotors.enabled = false;
        at.twistLimit.minAngle  = j.twistLo;
        at.twistLimit.maxAngle  = j.twistHi;
        at.coneLimit.maxAngle   = j.cone;
        at.planesLimit.minAngle = -1.5f;
        at.planesLimit.maxAngle =  1.5f;
        at.twistLimit.enabled = at.coneLimit.enabled = true;
        at.planesLimit.enabled = false;
        const float tau = std::clamp(j.tau, 0.f, 1.f);
        at.twistLimit.angularLimitsTauFactor = at.coneLimit.angularLimitsTauFactor = at.planesLimit.angularLimitsTauFactor = tau;
        at.angFriction.maxFrictionTorque = (std::max)(0.f, j.friction);

        alignas(16) std::uint8_t mraw[0x80]{};
        auto* mc = reinterpret_cast<CinfoBase*>(mraw);
        mc->vtbl       = VtblMalleableCinfo();
        mc->priority   = 1;
        mc->rigidBodyA = hkA;
        mc->rigidBodyB = hkB;
        reinterpret_cast<_CreateConstraintData>((*reinterpret_cast<void***>(mc))[4])(mc);
        auto* mdata = static_cast<RE::hkpConstraintData*>(mc->constraintData);
        if (!mdata) {
            if (a_why) *a_why = "the malleable cinfo made no data";
            fn_removeReference()(data);
            return nullptr;
        }
        void* const mvt   = *reinterpret_cast<void**>(mdata);
        const bool  known = mvt == VtblMalleableDataSkyrim() || mvt == VtblMalleableData();
        const int   mtype = known ? mdata->GetType() : -1;
        if (!known || mtype != kConstraintTypeMalleable) {
            if (a_why)
                *a_why = fmt::format("the malleable cinfo made unexpected data (vtable rva {:X}, type {}) - LEAKED on purpose, the joint is REFUSED",
                                     reinterpret_cast<std::uintptr_t>(mvt) - REL::Module::get().base(), mtype);
            fn_removeReference()(data);
            return nullptr;
        }
        fn_MalleableSetWrapped()(mc, data);
        fn_MalleableSetStrength()(mc, std::clamp(a_strength, 0.01f, 1.f));
        fn_removeReference()(data);
        CinfoBase base{};
        base.vtbl           = VtblBaseCinfo();
        base.constraintData = mdata;
        base.priority       = 1;
        base.rigidBodyA     = hkA;
        base.rigidBodyB     = hkB;
        void* w = WrapCinfo(base, group);
        if (!w && a_why) *a_why = "the bhkGroupConstraint wrapper could not be made";
        return w;
    }

    void* MakeDistanceLink(void* hkA, void* hkB, const float a_pivotA[3], const float a_pivotB[3], float a_lengthM, std::uint32_t group,
                           std::string* a_why, float a_strength) {
        return MakeDistanceLinkEx(hkA, hkB, a_pivotA, a_pivotB, a_lengthM, group, a_why, a_strength, nullptr);
    }

    void* MakeDistanceLinkEx(void* hkA, void* hkB, const float a_pivotA[3], const float a_pivotB[3], float a_lengthM, std::uint32_t group,
                             std::string* a_why, float a_strength, void** a_ssData) {
        if (a_ssData) *a_ssData = nullptr;
        alignas(16) std::uint8_t raw[0x80]{};
        auto* rc = reinterpret_cast<CinfoBase*>(raw);
        rc->vtbl       = VtblStiffSpringCinfo();
        rc->priority   = 1;
        rc->rigidBodyA = hkA;
        rc->rigidBodyB = hkB;
        reinterpret_cast<_CreateConstraintData>((*reinterpret_cast<void***>(rc))[4])(rc);
        auto* data = static_cast<RE::hkpConstraintData*>(rc->constraintData);
        if (!data) {
            if (a_why) *a_why = "the stiff-spring cinfo made no constraint data";
            return nullptr;
        }
        auto* bytes = reinterpret_cast<std::uint8_t*>(data);
        if (*reinterpret_cast<void**>(data) != VtblStiffSpringData()) {
            if (a_why) *a_why = "the cinfo made data with an unexpected vtable (not hkpStiffSpringConstraintData)";
            fn_removeReference()(data);
            return nullptr;
        }
        const int  type   = data->GetType();
        const auto tagPiv = *reinterpret_cast<const std::uint16_t*>(bytes + kSsPivotsAtom);
        const auto tagSpr = *reinterpret_cast<const std::uint16_t*>(bytes + kSsSpringAtom);
        if (type != kConstraintTypeStiffSpring || tagPiv != 3 || tagSpr != 6) {
            if (a_why) *a_why = fmt::format("not the expected stiff-spring data (type {}, atom tags {}/{})", type, tagPiv, tagSpr);
            fn_removeReference()(data);
            return nullptr;
        }
        alignas(16) const float pA[4]{ a_pivotA[0], a_pivotA[1], a_pivotA[2], 0.f };
        alignas(16) const float pB[4]{ a_pivotB[0], a_pivotB[1], a_pivotB[2], 0.f };
        std::memcpy(bytes + kSsPivotA, pA, sizeof(pA));
        std::memcpy(bytes + kSsPivotB, pB, sizeof(pB));
        *reinterpret_cast<float*>(bytes + kSsLength) = (std::max)(0.f, a_lengthM);

        void* finalData = data;
        if (a_strength < 0.999f) {

            alignas(16) std::uint8_t mraw[0x80]{};
            auto* mc = reinterpret_cast<CinfoBase*>(mraw);
            mc->vtbl       = VtblMalleableCinfo();
            mc->priority   = 1;
            mc->rigidBodyA = hkA;
            mc->rigidBodyB = hkB;
            reinterpret_cast<_CreateConstraintData>((*reinterpret_cast<void***>(mc))[4])(mc);
            auto* mdata = static_cast<RE::hkpConstraintData*>(mc->constraintData);
            if (!mdata) {
                if (a_why) *a_why = "the malleable cinfo made no data";
                fn_removeReference()(data);
                return nullptr;
            }

            void* const mvt   = *reinterpret_cast<void**>(mdata);
            const bool  known = mvt == VtblMalleableDataSkyrim() || mvt == VtblMalleableData();
            const int   mtype = known ? mdata->GetType() : -1;
            if (!known || mtype != kConstraintTypeMalleable) {

                if (a_why)
                    *a_why = fmt::format("the malleable cinfo made unexpected data (vtable rva {:X}, type {}) - LEAKED on purpose, the link is a RIGID rod",
                                         reinterpret_cast<std::uintptr_t>(mvt) - REL::Module::get().base(), mtype);
            } else {
                fn_MalleableSetWrapped()(mc, data);
                fn_MalleableSetStrength()(mc, std::clamp(a_strength, 0.01f, 1.f));
                fn_removeReference()(data);
                finalData = mdata;
            }
        }

        CinfoBase base{};
        base.vtbl           = VtblBaseCinfo();
        base.constraintData = finalData;
        base.priority       = 1;
        base.rigidBodyA     = hkA;
        base.rigidBodyB     = hkB;
        void* w = WrapCinfo(base, group);
        if (!w && a_why) *a_why = "the bhkGroupConstraint wrapper could not be made";
        if (w && a_ssData) *a_ssData = data;
        return w;
    }

    bool SetLinkLength(void* a_ssData, float a_lengthM) {
        if (!IsLikelyPointer(a_ssData) || !std::isfinite(a_lengthM) || a_lengthM < 0.f) return false;
        if (*reinterpret_cast<void**>(a_ssData) != VtblStiffSpringData()) return false;
        auto* bytes = static_cast<std::uint8_t*>(a_ssData);
        if (*reinterpret_cast<const std::uint16_t*>(bytes + kSsSpringAtom) != 6) return false;
        *reinterpret_cast<float*>(bytes + kSsLength) = a_lengthM;
        return true;
    }

    void AddJointLocked(void* bhkWorld, void* wrapper, void* bhkA, void* bhkB) {
        if (!wrapper) return;
        if (bhkA) fn_AddConstraintToArray()(bhkA, wrapper);
        if (bhkB) fn_AddConstraintToArray()(bhkB, wrapper);
        fn_bhkWorld_AddConstraint()(bhkWorld, InstanceOf(wrapper));
    }

    bool AddJointToHkpWorld(void* hkpWorld, void* wrapper, void* bhkA, void* bhkB) {
        if (!IsLikelyPointer(wrapper) || !IsLikelyPointer(hkpWorld)) return false;
        auto* inst = static_cast<RE::hkpConstraintInstance*>(InstanceOf(wrapper));
        if (!IsLikelyPointer(inst) || inst->owner) return false;
        for (auto* e : inst->entities)
            if (!IsLikelyPointer(e) || static_cast<void*>(e->world) != hkpWorld || !e->simulationIsland) return false;
        if (bhkA) fn_AddConstraintToArray()(bhkA, wrapper);
        if (bhkB) fn_AddConstraintToArray()(bhkB, wrapper);
        fn_hkpWorld_AddConstraint()(hkpWorld, inst);
        return true;
    }
    void* InstanceOfJoint(void* wrapper) { return IsLikelyPointer(wrapper) ? InstanceOf(wrapper) : nullptr; }

    bool ReAddJointToHkpWorld(void* hkpWorld, void* wrapper) {
        if (!IsLikelyPointer(wrapper) || !IsLikelyPointer(hkpWorld)) return false;
        auto* inst = static_cast<RE::hkpConstraintInstance*>(InstanceOf(wrapper));
        if (!IsLikelyPointer(inst) || inst->owner) return false;
        for (auto* e : inst->entities)
            if (!IsLikelyPointer(e) || static_cast<void*>(e->world) != hkpWorld || !e->simulationIsland) return false;
        fn_hkpWorld_AddConstraint()(hkpWorld, inst);
        return true;
    }

    namespace {
        using _hkpWorld_RemoveConstraint = std::uint8_t* (*)(void* a_world, std::uint8_t* a_ret, void* a_instance);
        inline auto fn_hkpWorld_RemoveConstraint() { static REL::Relocation<_hkpWorld_RemoveConstraint> f{ REL::Offset(0xAB1BA0) }; return f.get(); }
        bool RemoveConstraintBytesOk() {
            static const bool s_ok = [] {
                static const std::uint8_t want[22] = { 0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x74, 0x24, 0x10, 0x57,
                                                       0x48, 0x83, 0xEC, 0x30, 0x83, 0xB9, 0xF8, 0x00, 0x00, 0x00, 0x00 };
                const auto* p = reinterpret_cast<const std::uint8_t*>(REL::Module::get().base() + 0xAB1BA0);
                return std::memcmp(p, want, sizeof(want)) == 0;
            }();
            return s_ok;
        }
    }
    int RemoveJointFromHkpWorld(void* hkpWorld, void* wrapper) {
        if (!IsLikelyPointer(wrapper) || !IsLikelyPointer(hkpWorld)) return 0;
        auto* inst = static_cast<RE::hkpConstraintInstance*>(InstanceOf(wrapper));
        if (!IsLikelyPointer(inst)) return 0;
        if (!inst->owner) return 3;
        for (auto* e : inst->entities)
            if (!IsLikelyPointer(e) || static_cast<void*>(e->world) != hkpWorld) return 0;
        if (!RemoveConstraintBytesOk()) return -1;
        std::uint8_t ret = 0;
        fn_hkpWorld_RemoveConstraint()(hkpWorld, &ret, inst);
        return ret ? 1 : 2;
    }

    void RefilterInHkpWorld(void* hkpWorld, void* bhkBody) {
        void* hk = HkOf(bhkBody);
        if (!hk || !IsLikelyPointer(hkpWorld) || static_cast<void*>(static_cast<RE::hkpRigidBody*>(hk)->world) != hkpWorld) return;
        fn_UpdateCollisionFilterOnEntity()(hkpWorld, hk, 0  , 1  );
    }

    void RefilterInHkpWorldMode(void* hkpWorld, void* bhkBody, bool a_disableOnly) {
        void* hk = HkOf(bhkBody);
        if (!hk || !IsLikelyPointer(hkpWorld) || static_cast<void*>(static_cast<RE::hkpRigidBody*>(hk)->world) != hkpWorld) return;
        fn_UpdateCollisionFilterOnEntity()(hkpWorld, hk, a_disableOnly ? 1   : 0  ,
                                           1  );
    }

    namespace {

        constexpr std::size_t kBoxRadius = 0x20, kBoxHalf = 0x30;
        void* ShapeOfBody(void* hkBody) {
            if (!IsLikelyPointer(hkBody)) return nullptr;
            const RE::hkpShape* s = static_cast<RE::hkpRigidBody*>(hkBody)->collidable.shape;
            return IsLikelyPointer(s) ? const_cast<RE::hkpShape*>(s) : nullptr;
        }
        RE::hkpShapeType TypeOf(const void* a_shape) { return static_cast<const RE::hkpShape*>(a_shape)->type; }
    }

    void* CreateBoxBodyInHkpWorld(void* hkpWorld, const BoxDesc& d) {
        if (!IsLikelyPointer(hkpWorld)) return nullptr;
        void* shapeMem = GameHeapAllocate(sizeof(PortBhkShape), false);
        if (!shapeMem) return nullptr;
        alignas(16) float he[4] = { (std::max)(d.halfM[0], 0.001f), (std::max)(d.halfM[1], 0.001f), (std::max)(d.halfM[2], 0.001f), 0.f };
        fn_bhkBoxShape_ctor()(shapeMem, he);
        auto* bs = static_cast<PortBhkShape*>(shapeMem);
        void* box = bs->shape;
        if (!IsLikelyPointer(box) || TypeOf(box) != RE::hkpShapeType::kBox) return nullptr;
        static_cast<RE::NiRefObject*>(shapeMem)->IncRefCount();
        bs->materialId = kSilentMaterialId;
        *reinterpret_cast<float*>(static_cast<char*>(box) + kBoxRadius) = 0.f;

        PortBhkRigidBodyCinfo ci;
        std::memset(&ci, 0, sizeof(ci));
        fn_bhkRigidBodyCinfo_ctor()(&ci);
        auto& hk = ci.hk;
        ci.collisionFilterInfo = d.filterInfo;
        ci.shape               = box;
        hk.collisionFilterInfo = d.filterInfo;
        hk.shape               = box;
        hk.motionType          = d.dynamic ? kMotionDynamic : kMotionKeyframed;
        hk.qualityType         = d.dynamic ? kQualityMoving : kQualityKeyframed;
        std::memset(hk.inertiaTensor, 0, sizeof(hk.inertiaTensor));

        const float iso = d.dynamic ? (std::max)(std::isfinite(d.inertiaIsoKgM2) ? d.inertiaIsoKgM2 : 0.f, 1e-5f) : 0.01f;
        hk.inertiaTensor[0] = hk.inertiaTensor[5] = hk.inertiaTensor[10] = iso;
        hk.mass               = d.dynamic ? (std::max)(std::isfinite(d.massKg) ? d.massKg : 0.f, 0.01f) : 1.f;
        if (d.dynamic) {
            hk.centerOfMass[0] = hk.centerOfMass[1] = hk.centerOfMass[2] = hk.centerOfMass[3] = 0.f;
            hk.linearDamping  = 0.f;
            hk.angularDamping = 0.f;
        }
        hk.friction           = 0.5f;
        hk.restitution        = 0.f;
        hk.gravityFactor      = 0.f;
        hk.maxLinearVelocity  = d.dynamic ? d.maxLinearVelocity : 200.f;
        hk.maxAngularVelocity = d.dynamic ? d.maxAngularVelocity : 500.f;
        hk.enableDeactivation = 0;
        hk.solverDeactivation = kSolverDeactivationOff;
        hk.position[0] = d.posM[0]; hk.position[1] = d.posM[1]; hk.position[2] = d.posM[2]; hk.position[3] = 0.f;
        hk.rotation[0] = d.quat[0]; hk.rotation[1] = d.quat[1]; hk.rotation[2] = d.quat[2]; hk.rotation[3] = d.quat[3];

        void* bodyMem = GameHeapAllocate(sizeof(PortBhkRigidBody), false);
        if (!bodyMem) return nullptr;
        fn_bhkRigidBody_ctor()(bodyMem, &ci);
        auto* body = static_cast<PortBhkRigidBody*>(bodyMem);
        if (!IsLikelyPointer(body->hkBody)) return nullptr;
        static_cast<RE::NiRefObject*>(bodyMem)->IncRefCount();
        fn_AddEntity()(hkpWorld, body->hkBody, kDoActivate);
        return bodyMem;
    }

    namespace {
        inline void* VtblBhkBoxShape() { static REL::Relocation<void*> v{ REL::Offset(0x15E2D88) }; return reinterpret_cast<void*>(v.address()); }
        inline void* VtblBhkRigidBody() { static REL::Relocation<void*> v{ REL::Offset(0x15E21D8) }; return reinterpret_cast<void*>(v.address()); }
    }
    void* MakeOwnBoxShape(const float a_halfM[3], void** a_hkShape) {
        if (a_hkShape) *a_hkShape = nullptr;
        void* shapeMem = GameHeapAllocate(sizeof(PortBhkShape), false);
        if (!shapeMem) return nullptr;
        alignas(16) float he[4] = { (std::max)(a_halfM[0], 0.001f), (std::max)(a_halfM[1], 0.001f), (std::max)(a_halfM[2], 0.001f), 0.f };
        fn_bhkBoxShape_ctor()(shapeMem, he);
        void* box = static_cast<PortBhkShape*>(shapeMem)->shape;
        if (!IsLikelyPointer(box) || TypeOf(box) != RE::hkpShapeType::kBox) return nullptr;
        static_cast<RE::NiRefObject*>(shapeMem)->IncRefCount();
        if (a_hkShape) *a_hkShape = box;
        return shapeMem;
    }

    bool ReleaseOwnBoxShape(void* a_bhkShape, std::int64_t* a_countBefore) {
        if (a_countBefore) *a_countBefore = -1;
        if (!IsLikelyPointer(a_bhkShape)) return false;
        if (*reinterpret_cast<void* const*>(a_bhkShape) != VtblBhkBoxShape()) return false;
        void* box = static_cast<PortBhkShape*>(a_bhkShape)->shape;
        if (!IsLikelyPointer(box) || TypeOf(box) != RE::hkpShapeType::kBox) return false;
        if (*reinterpret_cast<void* const*>(static_cast<const char*>(box) + 0x10) != a_bhkShape) return false;
        const std::int64_t n = *reinterpret_cast<const std::uint32_t*>(static_cast<const char*>(a_bhkShape) + 0x08);
        if (a_countBefore) *a_countBefore = n;
        if (n != 1) return false;
        static_cast<RE::NiRefObject*>(a_bhkShape)->DecRefCount();
        return true;
    }

    void* CreateRoomBodyDetached(const RoomBodyDesc& d, RoomBodyMade& a_out) {
        a_out = RoomBodyMade{};
        const auto no = [&](const char* a_why) -> void* { a_out.refused = a_why; return nullptr; };
        if (!IsLikelyPointer(d.hkShape)) return no("the shape is not a pointer");
        if (d.filterInfo & 0x4080u) return no("the word carries bit 7 or bit 14");
        if (d.quality != kQualityKeyframed && d.quality != kQualityFixed) return no("the quality asked for is neither KEYFRAMED nor FIXED");
        if (!std::isfinite(d.posM[0] + d.posM[1] + d.posM[2] + d.quat[0] + d.quat[1] + d.quat[2] + d.quat[3] + d.friction + d.restitution))
            return no("its place, its friction or its restitution is not a number");
        void* const user = *reinterpret_cast<void* const*>(static_cast<const char*>(d.hkShape) + 0x10);
        if (!IsLikelyPointer(user)) return no("the shape has no wrapper (userData): a shape without one is never shared");
        a_out.shapeHavok[0] = *reinterpret_cast<const std::int16_t*>(static_cast<const char*>(d.hkShape) + 0x0A);
        a_out.shapeWrap[0]  = *reinterpret_cast<const std::uint32_t*>(static_cast<const char*>(user) + 0x08);

        PortBhkRigidBodyCinfo ci;
        std::memset(&ci, 0, sizeof(ci));
        fn_bhkRigidBodyCinfo_ctor()(&ci);
        auto& hk = ci.hk;
        ci.collisionFilterInfo = d.filterInfo;
        ci.shape               = d.hkShape;
        hk.collisionFilterInfo = d.filterInfo;
        hk.shape               = d.hkShape;
        hk.motionType          = kMotionKeyframed;
        hk.qualityType         = kQualityKeyframed;
        std::memset(hk.inertiaTensor, 0, sizeof(hk.inertiaTensor));
        hk.inertiaTensor[0] = hk.inertiaTensor[5] = hk.inertiaTensor[10] = 0.01f;
        hk.mass               = 1.f;
        hk.friction           = d.friction;
        hk.restitution        = d.restitution;
        hk.gravityFactor      = 0.f;
        hk.maxLinearVelocity  = 200.f;
        hk.maxAngularVelocity = 500.f;
        hk.enableDeactivation = 0;
        hk.solverDeactivation = kSolverDeactivationOff;
        hk.position[0] = d.posM[0]; hk.position[1] = d.posM[1]; hk.position[2] = d.posM[2]; hk.position[3] = 0.f;
        hk.rotation[0] = d.quat[0]; hk.rotation[1] = d.quat[1]; hk.rotation[2] = d.quat[2]; hk.rotation[3] = d.quat[3];

        void* bodyMem = GameHeapAllocate(sizeof(PortBhkRigidBody), false);
        if (!bodyMem) return no("the game's heap gave no memory for the body wrapper");
        fn_bhkRigidBody_ctor()(bodyMem, &ci);
        auto* body = static_cast<PortBhkRigidBody*>(bodyMem);
        if (!IsLikelyPointer(body->hkBody)) return no("the game's constructor made no Havok body (0x40 bytes are left behind)");
        static_cast<RE::NiRefObject*>(bodyMem)->IncRefCount();
        void* const hkb = body->hkBody;
        a_out.hkBody           = hkb;
        a_out.shapeAtBirth     = ShapeOfBody(hkb);
        a_out.userAtBirth      = a_out.shapeAtBirth ? *reinterpret_cast<void* const*>(static_cast<const char*>(a_out.shapeAtBirth) + 0x10) : nullptr;
        a_out.qualityAfterCtor = QualityByte(hkb);
        if (d.quality == kQualityFixed) SetQualityByte(hkb, kQualityFixed);
        a_out.qualityNow       = QualityByte(hkb);
        a_out.shapeHavok[1]    = *reinterpret_cast<const std::int16_t*>(static_cast<const char*>(d.hkShape) + 0x0A);
        a_out.shapeWrap[1]     = *reinterpret_cast<const std::uint32_t*>(static_cast<const char*>(user) + 0x08);
        a_out.depth            = static_cast<RE::hkpRigidBody*>(hkb)->collidable.allowedPenetrationDepth;
        if (*reinterpret_cast<void* const*>(bodyMem) != VtblBhkRigidBody()) a_out.refused = "the body wrapper's table is not the game's bhkRigidBody (module+0x15E21D8)";
        else if (a_out.shapeAtBirth != d.hkShape || a_out.userAtBirth != user) a_out.refused = "the body does not carry the shape and the wrapper it was made on";
        else if (a_out.qualityNow != static_cast<int>(d.quality)) a_out.refused = "its quality byte does not read back as asked";
        return bodyMem;
    }

    bool SetContactReport(void* a_hkBody, std::uint16_t a_delay, std::uint8_t a_keys) {
        if (!IsLikelyPointer(a_hkBody)) return false;
        auto* rb = static_cast<RE::hkpRigidBody*>(a_hkBody);
        if (rb->world != nullptr) return false;
        rb->contactPointCallbackDelay             = a_delay;
        rb->numShapeKeysInContactPointProperties  = a_keys;
        return true;
    }

    static_assert(offsetof(RE::hkpWorldObject, collidable) == 0x20, "hkpWorldObject::collidable stands at +0x20");
    static_assert(offsetof(RE::hkpLinkedCollidable, collisionEntries) == 0x70, "hkpLinkedCollidable::collisionEntries stands at +0x70");
    bool DestroyRoomBody(void* a_bhk, void* a_hkpWorld, void* a_shapeAtBirth, void* a_userAtBirth, bool a_ownShape, RoomBodyDeath& a_out) {
        a_out = RoomBodyDeath{};
        void* hk = HkOf(a_bhk);
        if (!hk || *reinterpret_cast<void* const*>(a_bhk) != VtblBhkRigidBody()) { a_out.step = 1; return false; }
        auto* rb = static_cast<RE::hkpRigidBody*>(hk);
        a_out.wasIn = a_hkpWorld && static_cast<void*>(rb->world) == a_hkpWorld;
        if (a_out.wasIn) {
            a_out.pairsBefore = static_cast<int>(rb->collidable.collisionEntries.size());
            RemoveBodyFromHkpWorld(a_bhk, a_hkpWorld);
        }
        a_out.worldNow = rb->world;
        if (a_out.worldNow != nullptr) { a_out.step = 2; return false; }
        a_out.shapeNow = ShapeOfBody(hk);
        if (!a_out.shapeNow || a_out.shapeNow != a_shapeAtBirth) { a_out.step = 3; return false; }
        a_out.userNow = *reinterpret_cast<void* const*>(static_cast<const char*>(a_out.shapeNow) + 0x10);
        if (!IsLikelyPointer(a_out.userNow) || a_out.userNow != a_userAtBirth) { a_out.step = 4; return false; }
        a_out.wrapCount  = *reinterpret_cast<const std::uint32_t*>(static_cast<const char*>(a_bhk) + 0x08);
        a_out.hkCount    = *reinterpret_cast<const std::int16_t*>(static_cast<const char*>(hk) + 0x0A);
        a_out.localFrame = *reinterpret_cast<const std::uintptr_t*>(static_cast<const char*>(hk) + 0x2B0);
        a_out.bhk18      = *reinterpret_cast<const std::uintptr_t*>(static_cast<const char*>(a_bhk) + 0x18);
        a_out.quality    = QualityByte(hk);
        if (a_out.wrapCount != 1) { a_out.step = 5; return false; }
        if (a_out.hkCount != 1) { a_out.step = 6; return false; }
        a_out.shapeHavok[0] = *reinterpret_cast<const std::int16_t*>(static_cast<const char*>(a_out.shapeNow) + 0x0A);
        a_out.shapeWrap[0]  = *reinterpret_cast<const std::uint32_t*>(static_cast<const char*>(a_out.userNow) + 0x08);
        if (a_ownShape && a_out.shapeWrap[0] < 2) { a_out.step = 7; return false; }
        a_out.last          = a_out.shapeWrap[0] == 1 && a_out.shapeHavok[0] == 2;
        static_cast<RE::NiRefObject*>(a_bhk)->DecRefCount();
        if (a_ownShape) {
            a_out.shapeHavok[1] = *reinterpret_cast<const std::int16_t*>(static_cast<const char*>(a_shapeAtBirth) + 0x0A);
            a_out.shapeWrap[1]  = *reinterpret_cast<const std::uint32_t*>(static_cast<const char*>(a_userAtBirth) + 0x08);
        } else a_out.shapeHavok[1] = a_out.shapeWrap[1] = -2;
        return true;
    }

    bool BoxHalfExtents(void* hkBody, float out[3]) {
        void* s = ShapeOfBody(hkBody);
        if (!s || TypeOf(s) != RE::hkpShapeType::kBox) return false;
        std::memcpy(out, static_cast<char*>(s) + kBoxHalf, sizeof(float) * 3);
        return true;
    }
    bool SetBoxHalfExtents(void* hkBody, const float h[3]) {
        void* s = ShapeOfBody(hkBody);
        if (!s || TypeOf(s) != RE::hkpShapeType::kBox) return false;
        auto* he = reinterpret_cast<float*>(static_cast<char*>(s) + kBoxHalf);
        for (int k = 0; k < 3; ++k) he[k] = (std::max)(h[k], 0.001f);
        return true;
    }

    bool ReadShapeLocal(void* hkBody, ShapeRead& out) {
        out = ShapeRead{};
        void* s = ShapeOfBody(hkBody);
        if (!s) return false;
        auto capsuleAt = [&](const void* a_cap, int a_i) {
            const auto* c = static_cast<const RE::hkpCapsuleShape*>(a_cap);
            alignas(16) float va[4], vb[4];
            _mm_store_ps(va, c->vertexA.quad);
            _mm_store_ps(vb, c->vertexB.quad);
            for (int k = 0; k < 3; ++k) { out.a[a_i][k] = va[k]; out.b[a_i][k] = vb[k]; }
            out.r[a_i] = c->radius;
            return std::isfinite(va[0] + va[1] + va[2] + vb[0] + vb[1] + vb[2] + c->radius) && c->radius > 0.f;
        };
        const auto type = TypeOf(s);
        if (type == RE::hkpShapeType::kBox) {
            const float* he = reinterpret_cast<const float*>(static_cast<const char*>(s) + kBoxHalf);
            const float  cr = *reinterpret_cast<const float*>(static_cast<const char*>(s) + kBoxRadius);
            for (int k = 0; k < 3; ++k) out.h[k] = he[k] + (std::max)(0.f, cr);
            out.kind = std::isfinite(out.h[0] + out.h[1] + out.h[2]) ? 1 : 0;
            return out.kind != 0;
        }
        if (type == RE::hkpShapeType::kCapsule) {
            out.n    = 1;
            out.kind = capsuleAt(s, 0) ? 2 : 0;
            return out.kind != 0;
        }
        if (type == RE::hkpShapeType::kList) {
            const auto* list = static_cast<const RE::hkpListShape*>(s);
            const int   n    = static_cast<int>(list->childInfo.size());
            bool        all  = n >= 1 && n <= kMaxListChildren;
            for (int i = 0; all && i < n; ++i) {
                const RE::hkpShape* ch = list->childInfo[i].shape;
                all = IsLikelyPointer(ch) && ch->type == RE::hkpShapeType::kCapsule && capsuleAt(ch, i);
            }
            if (all) {
                out.n    = n;
                out.kind = 2;
                return true;
            }
        }

        alignas(16) RE::hkTransform ident{};
        ident.rotation.col0.quad = _mm_setr_ps(1.f, 0.f, 0.f, 0.f);
        ident.rotation.col1.quad = _mm_setr_ps(0.f, 1.f, 0.f, 0.f);
        ident.rotation.col2.quad = _mm_setr_ps(0.f, 0.f, 1.f, 0.f);
        ident.translation.quad   = _mm_setzero_ps();
        alignas(16) RE::hkAabb ab{};
        static_cast<const RE::hkpShape*>(s)->GetAabbImpl(ident, 0.f, ab);
        alignas(16) float lo[4], hi[4];
        _mm_store_ps(lo, ab.min.quad);
        _mm_store_ps(hi, ab.max.quad);
        for (int k = 0; k < 3; ++k) {
            out.c[k] = 0.5f * (hi[k] + lo[k]);
            out.h[k] = 0.5f * (hi[k] - lo[k]);
            if (!std::isfinite(out.c[k]) || !std::isfinite(out.h[k]) || out.h[k] <= 0.f || out.h[k] > 2.f) return false;
        }
        out.kind       = 1;
        out.fromBounds = true;
        return true;
    }

    bool ReadShapeLocalFast(void* hkBody, ShapeRead& out) {
        out.kind       = 0;
        out.n          = 0;
        out.fromBounds = false;
        out.c[0] = out.c[1] = out.c[2] = 0.f;
        out.h[0] = out.h[1] = out.h[2] = 0.f;
        void* s = ShapeOfBody(hkBody);
        if (!s) return false;
        auto capsuleAt = [&](const void* a_cap, int a_i) {
            const auto* c = static_cast<const RE::hkpCapsuleShape*>(a_cap);
            alignas(16) float va[4], vb[4];
            _mm_store_ps(va, c->vertexA.quad);
            _mm_store_ps(vb, c->vertexB.quad);
            for (int k = 0; k < 3; ++k) { out.a[a_i][k] = va[k]; out.b[a_i][k] = vb[k]; }
            out.r[a_i] = c->radius;
            return std::isfinite(va[0] + va[1] + va[2] + vb[0] + vb[1] + vb[2] + c->radius) && c->radius > 0.f;
        };
        const auto type = TypeOf(s);
        if (type == RE::hkpShapeType::kBox) {
            const float* he = reinterpret_cast<const float*>(static_cast<const char*>(s) + kBoxHalf);
            const float  cr = *reinterpret_cast<const float*>(static_cast<const char*>(s) + kBoxRadius);
            for (int k = 0; k < 3; ++k) out.h[k] = he[k] + (std::max)(0.f, cr);
            out.kind = std::isfinite(out.h[0] + out.h[1] + out.h[2]) ? 1 : 0;
            return out.kind != 0;
        }
        if (type == RE::hkpShapeType::kCapsule) {
            out.n    = 1;
            out.kind = capsuleAt(s, 0) ? 2 : 0;
            return out.kind != 0;
        }
        int wrote = 0;
        if (type == RE::hkpShapeType::kList) {
            const auto* list = static_cast<const RE::hkpListShape*>(s);
            const int   n    = static_cast<int>(list->childInfo.size());
            bool        all  = n >= 1 && n <= kMaxListChildren;
            for (int i = 0; all && i < n; ++i) {
                const RE::hkpShape* ch = list->childInfo[i].shape;
                all = IsLikelyPointer(ch) && ch->type == RE::hkpShapeType::kCapsule && ((wrote = i + 1), capsuleAt(ch, i));
            }
            if (all) {
                out.n    = n;
                out.kind = 2;
                return true;
            }
        }

        for (int z = wrote; z < kMaxListChildren; ++z) {
            out.a[z][0] = out.a[z][1] = out.a[z][2] = 0.f;
            out.b[z][0] = out.b[z][1] = out.b[z][2] = 0.f;
            out.r[z]    = 0.f;
        }
        alignas(16) RE::hkTransform ident{};
        ident.rotation.col0.quad = _mm_setr_ps(1.f, 0.f, 0.f, 0.f);
        ident.rotation.col1.quad = _mm_setr_ps(0.f, 1.f, 0.f, 0.f);
        ident.rotation.col2.quad = _mm_setr_ps(0.f, 0.f, 1.f, 0.f);
        ident.translation.quad   = _mm_setzero_ps();
        alignas(16) RE::hkAabb ab{};
        static_cast<const RE::hkpShape*>(s)->GetAabbImpl(ident, 0.f, ab);
        alignas(16) float lo[4], hi[4];
        _mm_store_ps(lo, ab.min.quad);
        _mm_store_ps(hi, ab.max.quad);
        for (int k = 0; k < 3; ++k) {
            out.c[k] = 0.5f * (hi[k] + lo[k]);
            out.h[k] = 0.5f * (hi[k] - lo[k]);
            if (!std::isfinite(out.c[k]) || !std::isfinite(out.h[k]) || out.h[k] <= 0.f || out.h[k] > 2.f) return false;
        }
        out.kind       = 1;
        out.fromBounds = true;
        return true;
    }

    bool RewriteCapsules(void* hkBody, int n, const float a[][3], const float b[][3], const float r[]) {
        void* s = ShapeOfBody(hkBody);
        if (!s || n < 1) return false;
        auto write = [](void* a_cap, const float a_a[3], const float a_b[3], float a_r) {
            if (*static_cast<void**>(a_cap) != VtblHkpCapsuleShape()) return false;
            auto* c = static_cast<PortHkpCapsuleShape*>(a_cap);
            const float rr = (std::max)(a_r, 0.001f);
            c->radius = rr;
            for (int k = 0; k < 3; ++k) { c->vertexA[k] = a_a[k]; c->vertexB[k] = a_b[k]; }
            c->vertexA[3] = c->vertexB[3] = rr;
            return true;
        };
        const auto type = TypeOf(s);
        if (type == RE::hkpShapeType::kCapsule) return n == 1 && write(s, a[0], b[0], r[0]);
        if (type != RE::hkpShapeType::kList) return false;
        if (At<std::int32_t>(s, kListChildSize) != n) return false;
        auto* ch = At<char*>(s, kListChildData);
        if (!IsLikelyPointer(ch)) return false;
        float lo[3]{ 1e30f, 1e30f, 1e30f }, hi[3]{ -1e30f, -1e30f, -1e30f };
        for (int i = 0; i < n; ++i) {
            void* cap = *reinterpret_cast<void**>(ch + i * kListChildStride);
            if (!IsLikelyPointer(cap) || !write(cap, a[i], b[i], r[i])) return false;
            const float rr = (std::max)(r[i], 0.001f);
            for (int k = 0; k < 3; ++k) {
                lo[k] = (std::min)(lo[k], (std::min)(a[i][k], b[i][k]) - rr);
                hi[k] = (std::max)(hi[k], (std::max)(a[i][k], b[i][k]) + rr);
            }
        }
        for (int k = 0; k < 3; ++k) {
            *reinterpret_cast<float*>(static_cast<char*>(s) + kListHalfExt + 4 * k) = 0.5f * (hi[k] - lo[k]);
            *reinterpret_cast<float*>(static_cast<char*>(s) + kListCentre + 4 * k)  = 0.5f * (hi[k] + lo[k]);
        }
        return true;
    }

    void DestroyJointLocked(void* wrapper, void* bhkA, void* bhkB) {
        if (!IsLikelyPointer(wrapper)) return;
        auto** vtbl = *reinterpret_cast<void***>(wrapper);
        if (vtbl && JointInWorld(wrapper)) reinterpret_cast<void (*)(void*)>(vtbl[kRemoveFromCurrentWorldVFunc])(wrapper);
        if (IsLikelyPointer(bhkA)) fn_RemoveConstraintFromArray()(bhkA, wrapper);
        if (IsLikelyPointer(bhkB)) fn_RemoveConstraintFromArray()(bhkB, wrapper);
        static_cast<RE::NiRefObject*>(wrapper)->DecRefCount();
    }

    bool JointInWorld(void* wrapper) {
        if (!IsLikelyPointer(wrapper)) return false;
        auto* inst = static_cast<RE::hkpConstraintInstance*>(InstanceOf(wrapper));
        return inst && inst->owner != nullptr;
    }

    namespace {
        const std::uint8_t* B62Img(std::uintptr_t a_rva) { return reinterpret_cast<const std::uint8_t*>(REL::Offset(a_rva).address()); }
        struct B62Row { std::uintptr_t off; std::uint8_t b[16]; std::size_t n; const char* what; };

        constexpr B62Row kTieRows[] = {
            { 0xE61510u, { 0xBD, 0x70, 0x00, 0x00, 0x00 }, 5, "the ball-socket cinfo's create: its size 0x70" },
            { 0xE61515u, { 0x48, 0x83, 0x7E, 0x08, 0x00, 0x75, 0x2E }, 7, "the ball-socket cinfo's create: only when its data slot is empty" },
            { 0xE61540u, { 0xE8, 0x1B, 0x0A, 0xC6, 0xFF }, 5, "the ball-socket cinfo's create: call the data ctor 0xAC1F60" },
            { 0xE61546u, { 0x48, 0x89, 0x46, 0x08 }, 4, "the ball-socket cinfo's create: the data into cinfo +8" },
            { 0xAC1F6Eu, { 0x48, 0x8D, 0x05, 0x3B, 0x2C, 0xCF, 0x00 }, 7, "the ball-socket data ctor: its vtable 0x17B4BB0" },
            { 0xAC1F94u, { 0x66, 0x89, 0x41, 0x20 }, 4, "the ball-socket data ctor: the pivots atom at +0x20" },
            { 0xAC1F98u, { 0xB8, 0x17, 0x00, 0x00, 0x00, 0x66, 0x89, 0x41, 0x50, 0xC6, 0x41, 0x52, 0x00 }, 13, "the ball-socket data ctor: stabilization (23) at +0x50, off" },
            { 0xAC1FACu, { 0xC7, 0x41, 0x60, 0x05, 0x00, 0x01, 0x00 }, 7, "the ball-socket data ctor: the ball socket (5) at +0x60, METHOD_OLD" },
            { 0xAC1FF0u, { 0x0F, 0x28, 0x02, 0x0F, 0x29, 0x41, 0x30, 0x41, 0x0F, 0x28, 0x08, 0x0F, 0x29, 0x49, 0x40, 0xC3 }, 16, "setInBodySpace: pivot A +0x30, pivot B +0x40" },
            { 0xAC20D0u, { 0x33, 0xC0, 0xC3 }, 3, "the ball-socket data's getType: 0" },
            { 0xAC2140u, { 0x4C, 0x8B, 0xC2, 0x48, 0x83, 0xC1, 0x20, 0xBA, 0x50, 0x00, 0x00, 0x00 }, 12, "the ball-socket data's getConstraintInfo: 0x50 bytes of atoms at +0x20" },
        };

        constexpr std::uintptr_t kRvaBsCinfoVtbl = 0x18249C8, kRvaBsCinfoCreate = 0xE614D0, kRvaBsDataVtbl = 0x17B4BB0, kRvaBsGetType = 0xAC20D0,
                                 kRvaBsGetInfo = 0xAC2140, kRvaBsSetInBodySpace = 0xAC1FF0, kRvaMalCinfoCreate = 0xE3DD20;
        constexpr std::size_t    kBsPivots = 0x20, kBsStab = 0x50, kBsStabEnabled = 0x52, kBsBall = 0x60, kBsMethod = 0x62, kMalChild = 0x18, kMalStrength = 0x38;
        int         g_tieState = 0;
        std::string g_tieWhy;
        bool TieChecks(std::string& a_why) {
            const auto base = REL::Module::get().base();
            auto rvaOf = [&](const void* a_p) { return reinterpret_cast<std::uintptr_t>(a_p) - base; };
            void* const* cv = reinterpret_cast<void* const*>(B62Img(kRvaBsCinfoVtbl));
            if (rvaOf(cv[4]) != kRvaBsCinfoCreate) { a_why = fmt::format("the ball-socket cinfo's slot 4 holds rva {:X}, not {:X}", rvaOf(cv[4]), kRvaBsCinfoCreate); return false; }
            void* const* dv = reinterpret_cast<void* const*>(B62Img(kRvaBsDataVtbl));
            if (rvaOf(dv[0x0B]) != kRvaBsGetType) { a_why = fmt::format("the ball-socket data's slot 0x0B holds rva {:X}, not {:X}", rvaOf(dv[0x0B]), kRvaBsGetType); return false; }
            if (rvaOf(dv[0x12]) != kRvaBsGetInfo) { a_why = fmt::format("the ball-socket data's slot 0x12 holds rva {:X}, not {:X}", rvaOf(dv[0x12]), kRvaBsGetInfo); return false; }
            void* const* mv = reinterpret_cast<void* const*>(VtblMalleableCinfo());
            if (rvaOf(mv[4]) != kRvaMalCinfoCreate) { a_why = fmt::format("the malleable cinfo's slot 4 holds rva {:X}, not {:X}", rvaOf(mv[4]), kRvaMalCinfoCreate); return false; }
            for (const auto& r : kTieRows) {
                const auto* p = B62Img(r.off);
                for (std::size_t i = 0; i < r.n; ++i)
                    if (p[i] != r.b[i]) { a_why = fmt::format("{} (module+0x{:X}): byte {} is 0x{:02X}, 0x{:02X} expected", r.what, r.off, i, p[i], r.b[i]); return false; }
            }
            return true;
        }
        using _BsSetInBodySpace = void (*)(void*, const float*, const float*);
    }
    bool S1fTieEngineCheck(std::string* a_why) {
        if (g_tieState == 0) g_tieState = TieChecks(g_tieWhy) ? 1 : 2;
        if (a_why) *a_why = g_tieState == 1 ? std::string() : g_tieWhy;
        return g_tieState == 1;
    }
    void* MakeTie(void* hkShell, void* hkMass, const float a_pivotA[3], const float a_pivotB[3], float a_strength, std::uint32_t group,
                  TieInfo* a_info, std::string* a_why) {
        auto fail = [&](std::string a_w) -> void* { if (a_why) *a_why = std::move(a_w); return nullptr; };
        if (a_info) *a_info = TieInfo{};
        std::string why;
        if (!S1fTieEngineCheck(&why)) return fail("the tie's engine check failed: " + why);
        if (!(a_strength > 0.f) || !std::isfinite(a_strength)) return fail("a tie strength that is not above 0");
        for (int k = 0; k < 3; ++k)
            if (!std::isfinite(a_pivotA[k]) || !std::isfinite(a_pivotB[k])) return fail("a tie pivot that is not a number");

        alignas(16) std::uint8_t raw[0x80]{};
        auto* rc = reinterpret_cast<CinfoBase*>(raw);
        rc->vtbl       = reinterpret_cast<void*>(REL::Offset(kRvaBsCinfoVtbl).address());
        rc->priority   = 1;
        rc->rigidBodyA = hkShell;
        rc->rigidBodyB = hkMass;
        reinterpret_cast<_CreateConstraintData>((*reinterpret_cast<void***>(rc))[4])(rc);
        auto* data = static_cast<RE::hkpConstraintData*>(rc->constraintData);
        if (!data) return fail("the ball-socket cinfo made no data");
        auto* bytes = reinterpret_cast<std::uint8_t*>(data);

        if (*reinterpret_cast<void**>(data) != reinterpret_cast<void*>(REL::Offset(kRvaBsDataVtbl).address())) {
            fn_removeReference()(data);
            return fail("the ball-socket cinfo made data with an unexpected vtable");
        }
        const int  type   = data->GetType();
        const auto tagPiv = *reinterpret_cast<const std::uint16_t*>(bytes + kBsPivots);
        const auto tagStb = *reinterpret_cast<const std::uint16_t*>(bytes + kBsStab);
        const auto tagBs  = *reinterpret_cast<const std::uint16_t*>(bytes + kBsBall);
        const auto mem    = *reinterpret_cast<const std::uint16_t*>(bytes + 8);
        if (type != 0 || tagPiv != 3 || tagStb != 23 || tagBs != 5 || (mem != 0x70 && mem != 0xFFFF)) {
            fn_removeReference()(data);
            return fail(fmt::format("not the expected ball-socket data (type {}, atom tags {}/{}/{}, memSizeAndFlags 0x{:X})", type, tagPiv, tagStb, tagBs, mem));
        }
        alignas(16) const float pA[4]{ a_pivotA[0], a_pivotA[1], a_pivotA[2], 0.f };
        alignas(16) const float pB[4]{ a_pivotB[0], a_pivotB[1], a_pivotB[2], 0.f };
        reinterpret_cast<_BsSetInBodySpace>(REL::Offset(kRvaBsSetInBodySpace).address())(data, pA, pB);

        alignas(16) std::uint8_t mraw[0x80]{};
        auto* mc = reinterpret_cast<CinfoBase*>(mraw);
        mc->vtbl       = VtblMalleableCinfo();
        mc->priority   = 1;
        mc->rigidBodyA = hkShell;
        mc->rigidBodyB = hkMass;
        reinterpret_cast<_CreateConstraintData>((*reinterpret_cast<void***>(mc))[4])(mc);
        auto* mdata = static_cast<RE::hkpConstraintData*>(mc->constraintData);
        if (!mdata) {
            fn_removeReference()(data);
            return fail("the malleable cinfo made no data");
        }
        void* const mvt   = *reinterpret_cast<void**>(mdata);
        const bool  known = mvt == VtblMalleableDataSkyrim() || mvt == VtblMalleableData();
        const int   mtype = known ? mdata->GetType() : -1;
        if (!known || mtype != kConstraintTypeMalleable) {
            fn_removeReference()(data);
            return fail(fmt::format("the malleable cinfo made unexpected data (vtable rva {:X}, type {}) - LEAKED on purpose, NO tie made",
                                    reinterpret_cast<std::uintptr_t>(mvt) - REL::Module::get().base(), mtype));
        }
        fn_MalleableSetWrapped()(mc, data);
        fn_MalleableSetStrength()(mc, std::clamp(a_strength, 0.01f, 1.f));
        fn_removeReference()(data);
        auto* mb = reinterpret_cast<std::uint8_t*>(mdata);
        if (*reinterpret_cast<void**>(mb + kMalChild) != data) {

            return fail("the malleable did not take the ball socket (its child slot reads another object) - LEAKED, NO tie made");
        }
        if (a_info) {
            a_info->malleable      = mdata;
            a_info->ballSocket     = data;
            std::memcpy(&a_info->strengthRead, mb + kMalStrength, sizeof(float));
            a_info->solvingMethod  = bytes[kBsMethod];
            a_info->stabEnabled    = bytes[kBsStabEnabled];
            a_info->memSize        = mem;
            a_info->malleableVtRva = reinterpret_cast<std::uintptr_t>(mvt) - REL::Module::get().base();
        }
        CinfoBase base{};
        base.vtbl           = VtblBaseCinfo();
        base.constraintData = mdata;
        base.priority       = 1;
        base.rigidBodyA     = hkShell;
        base.rigidBodyB     = hkMass;
        void* w = WrapCinfo(base, group);
        if (!w) return fail("the bhkGroupConstraint wrapper could not be made");
        if (a_why) a_why->clear();
        return w;
    }

    bool SetTieStrength(void* a_malleable, float a_strength) {
        if (!IsLikelyPointer(a_malleable) || !std::isfinite(a_strength)) return false;
        void* const vt = *reinterpret_cast<void**>(a_malleable);
        if (vt != VtblMalleableDataSkyrim() && vt != VtblMalleableData()) return false;
        *reinterpret_cast<float*>(static_cast<std::uint8_t*>(a_malleable) + kMalStrength) = std::clamp(a_strength, 0.f, 1.f);
        return true;
    }

    bool SetTiePivots(void* a_ballSocket, const float a_pivotA[3], const float a_pivotB[3]) {
        if (g_tieState != 1 || !IsLikelyPointer(a_ballSocket)) return false;
        for (int k = 0; k < 3; ++k)
            if (!std::isfinite(a_pivotA[k]) || !std::isfinite(a_pivotB[k])) return false;
        auto* bytes = static_cast<std::uint8_t*>(a_ballSocket);
        if (*reinterpret_cast<void**>(bytes) != reinterpret_cast<void*>(REL::Offset(kRvaBsDataVtbl).address())) return false;
        if (*reinterpret_cast<const std::uint16_t*>(bytes + kBsPivots) != 3 || *reinterpret_cast<const std::uint16_t*>(bytes + kBsBall) != 5) return false;
        alignas(16) const float pA[4]{ a_pivotA[0], a_pivotA[1], a_pivotA[2], 0.f };
        alignas(16) const float pB[4]{ a_pivotB[0], a_pivotB[1], a_pivotB[2], 0.f };
        reinterpret_cast<_BsSetInBodySpace>(REL::Offset(kRvaBsSetInBodySpace).address())(a_ballSocket, pA, pB);
        return true;
    }

    namespace {
        constexpr std::uintptr_t kRvaVtblRagdollData   = 0x17B5568;
        constexpr std::uintptr_t kRvaRagdollGetInfo     = 0xAC1DD0;
        constexpr std::uintptr_t kRvaRagdollRuntimeInfo = 0xAC1DF0;
        constexpr std::uintptr_t kRvaInfoUtil           = 0xACC490;
        constexpr std::uintptr_t kRvaInfoUtilJt         = 0xACC6E8;
        constexpr std::uintptr_t kRvaBuilderJt          = 0xB80B58;
        constexpr int kVtblSlots = 0x13, kSlotRuntimeInfo = 0x0C, kSlotGetInfo = 0x12;
        constexpr std::uint8_t kGetInfoBytes[]     = { 0x4C, 0x8B, 0xC2, 0x48, 0x83, 0xC1, 0x20, 0xBA, 0x58, 0x01, 0x00, 0x00, 0xE9 };
        constexpr std::uint8_t kRuntimeInfoBytes[] = { 0x41, 0xC7, 0x40, 0x04, 0x0C, 0x00, 0x00, 0x00, 0x41, 0xC7, 0x00, 0x80, 0x00, 0x00, 0x00, 0xC3 };
        constexpr std::uint8_t kInfoUtilBytes[]    = { 0x33, 0xC0, 0x49, 0x89, 0x48, 0x10, 0x49, 0x89, 0x00, 0x4C, 0x8B, 0xC9, 0x49, 0x89, 0x40, 0x08,
                                                       0x41, 0x89, 0x50, 0x18, 0x66, 0x83, 0x39, 0x19 };
        struct JtEntry { int type; std::uint32_t rva; };
        constexpr JtEntry kInfoUtilJt[] = { { 0, 0xACC56F }, { 2, 0xACC6C8 }, { 7, 0xACC5B2 }, { 9, 0xACC5C5 } };
        constexpr JtEntry kBuilderJt[]  = { { 0, 0xB7D5DF }, { 2, 0xB7D5F9 }, { 7, 0xB7DB5B }, { 9, 0xB7DC0E } };
        constexpr std::uint8_t kLinLimitCaseBytes[] = { 0x41, 0x83, 0x40, 0x04, 0x40, 0x41, 0xFF, 0x40, 0x08, 0x41, 0xFF, 0x40, 0x0C, 0x49, 0x83, 0xC1, 0x0C };
        constexpr std::size_t kRagdollDataSize = 0x180, kRagdollAtoms = 0x20, kRagdollAtomsToBallSocket = 0x148;
        struct TagAt { std::size_t off; std::uint16_t type; };
        constexpr TagAt kRagdollTags[] = { { 0x20, 2 }, { 0xB0, 23 }, { 0xC0, 19 }, { 0x120, 17 }, { 0x12C, 15 }, { 0x140, 16 }, { 0x154, 16 }, { 0x168, 5 } };
        constexpr std::size_t kMotorEnabled = 0xC2, kMotorPtrs = 0x100;
        constexpr int         kSlideAtomsBase = 0x148 + 8 + 0x90;
        constexpr std::size_t kSlideAtomsOff = kRagdollDataSize, kSlideAtomsCap = 0x210, kSlideHdrOff = kSlideAtomsOff + kSlideAtomsCap,
                              kSlideObjSize = kSlideHdrOff + 0x10;
        constexpr std::uint32_t kSlideMagicPpb = 0x4C535050u;
        static_assert(kSlideAtomsBase + 3 * 12 <= static_cast<int>(kSlideAtomsCap), "the slide atom list must fit its space");
        static_assert(kSlideAtomsOff % 16 == 0, "the atom list must start 16-aligned (the transforms atoms are read with movaps)");
        using _InfoUtil = void (*)(const void* a_atoms, int a_sizeOfAllAtoms, void* a_infoOut);
        _InfoUtil                  g_infoUtil = nullptr;
        alignas(16) void*          g_slideVtbl[1 + kVtblSlots]{};
        int                        g_slideState = 0;
        std::string                g_slideWhy;
        std::atomic<std::uint64_t> g_slideObjs{ 0 };

        void SlideGetConstraintInfo(const void* a_self, void* a_info) {
            const auto* p = static_cast<const std::uint8_t*>(a_self);
            g_infoUtil(p + kSlideAtomsOff, *reinterpret_cast<const std::int32_t*>(p + kSlideHdrOff + 4), a_info);
        }
        bool SlideGlobalChecks(std::string& a_why) {
            const auto   base = REL::Module::get().base();
            void* const* vt   = reinterpret_cast<void* const*>(B62Img(kRvaVtblRagdollData));
            auto rvaOf = [&](const void* a_p) { return reinterpret_cast<std::uintptr_t>(a_p) - base; };
            if (rvaOf(vt[kSlotGetInfo]) != kRvaRagdollGetInfo) { a_why = fmt::format("the ragdoll vtable's slot 0x12 holds rva {:X}, not {:X}", rvaOf(vt[kSlotGetInfo]), kRvaRagdollGetInfo); return false; }
            if (rvaOf(vt[kSlotRuntimeInfo]) != kRvaRagdollRuntimeInfo) { a_why = fmt::format("the ragdoll vtable's slot 0x0C holds rva {:X}, not {:X}", rvaOf(vt[kSlotRuntimeInfo]), kRvaRagdollRuntimeInfo); return false; }
            if (std::memcmp(B62Img(kRvaRagdollGetInfo), kGetInfoBytes, sizeof(kGetInfoBytes)) != 0) { a_why = "the ragdoll's getConstraintInfo is not 'mov r8,rdx; add rcx,20h; mov edx,158h; jmp'"; return false; }
            const std::int32_t   rel   = *reinterpret_cast<const std::int32_t*>(B62Img(kRvaRagdollGetInfo) + sizeof(kGetInfoBytes));
            const std::uintptr_t jmpTo = kRvaRagdollGetInfo + sizeof(kGetInfoBytes) + 4 + static_cast<std::intptr_t>(rel);
            if (jmpTo != kRvaInfoUtil) { a_why = fmt::format("the ragdoll's getConstraintInfo jumps to rva {:X}, not to the walker {:X}", jmpTo, kRvaInfoUtil); return false; }
            if (std::memcmp(B62Img(kRvaRagdollRuntimeInfo), kRuntimeInfoBytes, sizeof(kRuntimeInfoBytes)) != 0) { a_why = "the ragdoll's getRuntimeInfo is not '12 solver results, 0x80 bytes'"; return false; }
            if (std::memcmp(B62Img(kRvaInfoUtil), kInfoUtilBytes, sizeof(kInfoUtilBytes)) != 0) { a_why = "the walker ACC490 does not start as read (info->m_atoms = rcx, ->m_sizeOfAllAtoms = edx)"; return false; }
            for (const auto& e : kInfoUtilJt) {
                const auto got = *reinterpret_cast<const std::uint32_t*>(B62Img(kRvaInfoUtilJt) + 4u * static_cast<unsigned>(e.type));
                if (got != e.rva) { a_why = fmt::format("the walker's case for atom type {} is rva {:X}, not {:X}", e.type, got, e.rva); return false; }
            }
            if (std::memcmp(B62Img(0xACC5C5), kLinLimitCaseBytes, sizeof(kLinLimitCaseBytes)) != 0) { a_why = "the walker's lin-limit case is not 'schema +0x40, 1 result, 1 temp, 12 bytes'"; return false; }
            for (const auto& e : kBuilderJt) {
                const auto got = *reinterpret_cast<const std::uint32_t*>(B62Img(kRvaBuilderJt) + 4u * static_cast<unsigned>(e.type));
                if (got != e.rva) { a_why = fmt::format("the jacobian builder's case for atom type {} is rva {:X}, not {:X}", e.type, got, e.rva); return false; }
            }
            g_slideVtbl[0] = vt[-1];
            for (int k = 0; k < kVtblSlots; ++k) g_slideVtbl[1 + k] = vt[k];
            g_slideVtbl[1 + kSlotGetInfo] = reinterpret_cast<void*>(&SlideGetConstraintInfo);
            g_infoUtil = reinterpret_cast<_InfoUtil>(REL::Offset(kRvaInfoUtil).address());
            return true;
        }
        bool SlideDataChecks(const void* a_data, std::string& a_why) {
            const auto* d = static_cast<const std::uint8_t*>(a_data);
            if (*reinterpret_cast<const void* const*>(d) != B62Img(kRvaVtblRagdollData)) { a_why = "the cinfo made data with another vtable than the ragdoll's"; return false; }
            const auto mem = *reinterpret_cast<const std::uint16_t*>(d + 8);
            if (mem != kRagdollDataSize && mem != 0xFFFFu) { a_why = fmt::format("the ragdoll data says it is {:#x} bytes, not {:#x} (or 0xffff)", mem, kRagdollDataSize); return false; }
            for (const auto& t : kRagdollTags) {
                const auto got = *reinterpret_cast<const std::uint16_t*>(d + t.off);
                if (got != t.type) { a_why = fmt::format("the ragdoll data's atom at +{:#x} is type {}, not {}", t.off, got, t.type); return false; }
            }
            return true;
        }

        RE::hkpRagdollConstraintData* MakeRagdollDataFree(void* hkA, void* hkB, const JointDesc& j) {
            alignas(16) std::uint8_t raw[0x80]{};
            auto* rc = reinterpret_cast<CinfoBase*>(raw);
            rc->vtbl       = VtblRagdollCinfo();
            rc->priority   = 1;
            rc->rigidBodyA = hkA;
            rc->rigidBodyB = hkB;
            reinterpret_cast<_CreateConstraintData>((*reinterpret_cast<void***>(rc))[4])(rc);
            auto* data = static_cast<RE::hkpRagdollConstraintData*>(rc->constraintData);
            if (!data) return nullptr;
            if (data->GetType() != kConstraintTypeRagdoll) {
                fn_removeReference()(data);
                return nullptr;
            }
            alignas(16) const float pA[4]{ j.pivotA[0], j.pivotA[1], j.pivotA[2], 0.f };
            alignas(16) const float pB[4]{ j.pivotB[0], j.pivotB[1], j.pivotB[2], 0.f };
            alignas(16) const float tA[4]{ j.twistA[0], j.twistA[1], j.twistA[2], 0.f };
            alignas(16) const float tB[4]{ j.twistB[0], j.twistB[1], j.twistB[2], 0.f };
            alignas(16) const float lA[4]{ j.planeA[0], j.planeA[1], j.planeA[2], 0.f };
            alignas(16) const float lB[4]{ j.planeB[0], j.planeB[1], j.planeB[2], 0.f };
            fn_Ragdoll_setInBodySpace()(data, pA, pB, lA, lB, tA, tB);
            auto& at = data->atoms;
            if (at.ragdollMotors.enabled && !(at.ragdollMotors.motors[0] && at.ragdollMotors.motors[1] && at.ragdollMotors.motors[2]))
                at.ragdollMotors.enabled = false;
            at.twistLimit.minAngle  = j.twistLo;
            at.twistLimit.maxAngle  = j.twistHi;
            at.coneLimit.maxAngle   = j.cone;
            at.planesLimit.minAngle = -1.5f;
            at.planesLimit.maxAngle =  1.5f;
            at.twistLimit.enabled = at.coneLimit.enabled = false;
            at.planesLimit.enabled = false;
            const float tau = std::clamp(j.tau, 0.f, 1.f);
            at.twistLimit.angularLimitsTauFactor = at.coneLimit.angularLimitsTauFactor = at.planesLimit.angularLimitsTauFactor = tau;
            at.angFriction.maxFrictionTorque = (std::max)(0.f, j.friction);
            return data;
        }
    }
    bool S1fSlideEngineCheck(std::string* a_why) {
        if (g_slideState == 0) g_slideState = SlideGlobalChecks(g_slideWhy) ? 1 : 2;
        if (a_why) *a_why = g_slideState == 1 ? std::string() : g_slideWhy;
        return g_slideState == 1;
    }
    std::uint64_t S1fSlideObjectsKept() { return g_slideObjs.load(std::memory_order_relaxed); }
    std::size_t   S1fSlideObjectBytes() { return kSlideObjSize; }

    void* MakeSlideBox(void* hkPiece, void* hkParent, const SlideBoxDesc& a_d, std::uint32_t group, std::string* a_why) {
        return MakeSlideBoxEx(hkPiece, hkParent, a_d, group, a_why, nullptr);
    }
    void* MakeSlideBoxEx(void* hkPiece, void* hkParent, const SlideBoxDesc& a_d, std::uint32_t group, std::string* a_why, void** a_data) {
        if (a_data) *a_data = nullptr;
        std::string why;
        auto fail = [&](std::string a_w) -> void* { if (a_why) *a_why = std::move(a_w); return nullptr; };
        if (!S1fSlideEngineCheck(&why)) return fail("the slide joint's engine check failed: " + why);
        for (int k = 0; k < 3; ++k)
            if (!std::isfinite(a_d.lo[k]) || !std::isfinite(a_d.hi[k]) || !(a_d.lo[k] < a_d.hi[k])) return fail("a window that is not lo < hi (finite)");

        JointDesc js;
        for (int c = 0; c < 3; ++c) {
            js.pivotA[c] = a_d.pivotParent[c];
            js.pivotB[c] = a_d.pivotPiece[c];
            js.twistA[c] = a_d.axParent[0][c];
            js.twistB[c] = a_d.axPiece[0][c];
            js.planeA[c] = a_d.axParent[1][c];
            js.planeB[c] = a_d.axPiece[1][c];
        }
        js.twistLo  = -0.02f;
        js.twistHi  = 0.02f;
        js.cone     = 0.2f;
        js.tau      = 0.8f;
        js.friction = 0.f;
        void* const hkA = hkParent;
        void* const hkB = hkPiece;
        auto* data = MakeRagdollDataFree(hkA, hkB, js);
        if (!data) return fail("the ragdoll cinfo made no data");
        if (!SlideDataChecks(data, why)) {
            fn_removeReference()(data);
            return fail(why);
        }
        auto* obj = static_cast<std::uint8_t*>(GameHeapAllocate(kSlideObjSize, true));
        if (!obj) {
            fn_removeReference()(data);
            return fail("no memory for the slide data");
        }

        if (reinterpret_cast<std::uintptr_t>(obj) & 0xF) {
            fn_removeReference()(data);
            return fail("the slide data is not 16-aligned (left unused)");
        }

        std::memcpy(obj, data, kRagdollDataSize);
        *reinterpret_cast<void**>(obj)              = &g_slideVtbl[1];
        *reinterpret_cast<std::uint16_t*>(obj + 8)  = 0;
        *reinterpret_cast<std::int16_t*>(obj + 0xA) = 1;
        obj[kMotorEnabled]                          = 0;
        std::memset(obj + kMotorPtrs, 0, 3 * sizeof(void*));

        std::uint8_t* at = obj + kSlideAtomsOff;
        std::memcpy(at, obj + kRagdollAtoms, kRagdollAtomsToBallSocket);
        std::uint8_t* t2 = at + kRagdollAtomsToBallSocket + 8;
        *reinterpret_cast<std::uint16_t*>(t2) = 2;
        float pivA[4], pivB[4];
        std::memcpy(pivA, obj + kRagdollAtoms + 0x40, sizeof(pivA));
        std::memcpy(pivB, obj + kRagdollAtoms + 0x80, sizeof(pivB));
        for (int k = 0; k < 3; ++k) {
            float* colA = reinterpret_cast<float*>(t2 + 0x10 + 0x10 * k);
            float* colB = reinterpret_cast<float*>(t2 + 0x50 + 0x10 * k);
            for (int c = 0; c < 3; ++c) { colA[c] = a_d.axParent[k][c]; colB[c] = a_d.axPiece[k][c]; }
            colA[3] = colB[3] = 0.f;
        }
        pivA[3] = pivB[3] = 0.f;
        std::memcpy(t2 + 0x40, pivA, sizeof(pivA));
        std::memcpy(t2 + 0x80, pivB, sizeof(pivB));
        std::uint8_t* la = t2 + 0x90;
        for (int k = 0; k < 3; ++k) {
            *reinterpret_cast<std::uint16_t*>(la) = 9;
            la[2] = static_cast<std::uint8_t>(k);
            *reinterpret_cast<float*>(la + 4) = a_d.lo[k];
            *reinterpret_cast<float*>(la + 8) = a_d.hi[k];
            la += 12;
        }
        const int bytes = kSlideAtomsBase + 3 * 12;
        if (la - at != bytes) {
            fn_removeReference()(data);
            return fail(fmt::format("the atom list is {} bytes, the plan says {} (kept, not used)", la - at, bytes));
        }
        *reinterpret_cast<std::uint32_t*>(obj + kSlideHdrOff)    = kSlideMagicPpb;
        *reinterpret_cast<std::int32_t*>(obj + kSlideHdrOff + 4) = bytes;

        fn_removeReference()(data);
        g_slideObjs.fetch_add(1, std::memory_order_relaxed);

        CinfoBase base{};
        base.vtbl           = VtblBaseCinfo();
        base.constraintData = obj;
        base.priority       = 1;
        base.rigidBodyA     = hkA;
        base.rigidBodyB     = hkB;
        void* w = WrapCinfo(base, group);
        if (!w) return fail("the bhkGroupConstraint wrapper could not be made (the slide data is kept: never freed)");
        if (a_why) a_why->clear();
        if (a_data) *a_data = obj;
        return w;
    }

    bool SetSlideLimit(void* a_data, int a_axis, float a_lo, float a_hi) {
        if (!IsLikelyPointer(a_data) || a_axis < 0 || a_axis > 2 || !std::isfinite(a_lo) || !std::isfinite(a_hi) || !(a_lo < a_hi)) return false;
        auto* obj = static_cast<std::uint8_t*>(a_data);
        if (*reinterpret_cast<void* const*>(obj) != static_cast<void*>(&g_slideVtbl[1])) return false;
        if (*reinterpret_cast<const std::uint32_t*>(obj + kSlideHdrOff) != kSlideMagicPpb) return false;
        if (*reinterpret_cast<const std::int32_t*>(obj + kSlideHdrOff + 4) != kSlideAtomsBase + 3 * 12) return false;
        std::uint8_t* la = obj + kSlideAtomsOff + kSlideAtomsBase + 12 * a_axis;
        if (*reinterpret_cast<const std::uint16_t*>(la) != 9 || la[2] != static_cast<std::uint8_t>(a_axis)) return false;
        *reinterpret_cast<float*>(la + 4) = a_lo;
        *reinterpret_cast<float*>(la + 8) = a_hi;
        return true;
    }
    int ContactDelayOf(const void* a_hkBody) {
        if (!IsLikelyPointer(a_hkBody)) return -1;
        return static_cast<int>(static_cast<const RE::hkpRigidBody*>(a_hkBody)->contactPointCallbackDelay);
    }
    int ContactKeysOf(const void* a_hkBody) {
        if (!IsLikelyPointer(a_hkBody)) return -1;
        return static_cast<int>(static_cast<const RE::hkpRigidBody*>(a_hkBody)->numShapeKeysInContactPointProperties);
    }
    bool WorldGravity(const void* a_hkpWorld, float a_out[3]) {
        if (!IsLikelyPointer(a_hkpWorld)) return false;
        float g[4];
        std::memcpy(g, &static_cast<const RE::hkpWorld*>(a_hkpWorld)->gravity, sizeof g);
        for (int k = 0; k < 3; ++k) a_out[k] = g[k];
        return std::isfinite(g[0]) && std::isfinite(g[1]) && std::isfinite(g[2]);
    }

    void QuatFromRot(const float m[9], float q[4]) {
        const float tr = m[0] + m[4] + m[8];
        if (tr > 0.f) {
            const float s = std::sqrt(tr + 1.f) * 2.f;
            q[3] = 0.25f * s; q[0] = (m[7] - m[5]) / s; q[1] = (m[2] - m[6]) / s; q[2] = (m[3] - m[1]) / s;
        } else if (m[0] > m[4] && m[0] > m[8]) {
            const float s = std::sqrt(1.f + m[0] - m[4] - m[8]) * 2.f;
            q[3] = (m[7] - m[5]) / s; q[0] = 0.25f * s; q[1] = (m[1] + m[3]) / s; q[2] = (m[2] + m[6]) / s;
        } else if (m[4] > m[8]) {
            const float s = std::sqrt(1.f + m[4] - m[0] - m[8]) * 2.f;
            q[3] = (m[2] - m[6]) / s; q[0] = (m[1] + m[3]) / s; q[1] = 0.25f * s; q[2] = (m[5] + m[7]) / s;
        } else {
            const float s = std::sqrt(1.f + m[8] - m[0] - m[4]) * 2.f;
            q[3] = (m[3] - m[1]) / s; q[0] = (m[2] + m[6]) / s; q[1] = (m[5] + m[7]) / s; q[2] = 0.25f * s;
        }
        const float n = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
        if (n > 1e-6f) for (int i = 0; i < 4; ++i) q[i] /= n;
    }
    void RotFromQuat(const float q[4], float m[9]) {
        const float x = q[0], y = q[1], z = q[2], w = q[3];
        m[0] = 1 - 2 * (y * y + z * z); m[1] = 2 * (x * y - z * w);     m[2] = 2 * (x * z + y * w);
        m[3] = 2 * (x * y + z * w);     m[4] = 1 - 2 * (x * x + z * z); m[5] = 2 * (y * z - x * w);
        m[6] = 2 * (x * z - y * w);     m[7] = 2 * (y * z + x * w);     m[8] = 1 - 2 * (x * x + y * y);
    }
    void NlerpQuat(const float a[4], const float b[4], float t, float out[4]) {
        const float d = a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3];
        const float s = d < 0.f ? -1.f : 1.f;   // shortest arc
        for (int i = 0; i < 4; ++i) out[i] = a[i] + (s * b[i] - a[i]) * t;
        const float n = std::sqrt(out[0] * out[0] + out[1] * out[1] + out[2] * out[2] + out[3] * out[3]);
        if (n > 1e-6f) for (int i = 0; i < 4; ++i) out[i] /= n;
    }
    void RotFromNi(const RE::NiMatrix3& n, float m[9]) {
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 3; ++c) m[r * 3 + c] = n.entry[r][c];
    }
    void NiFromRot(const float m[9], RE::NiMatrix3& n) {
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 3; ++c) n.entry[r][c] = m[r * 3 + c];
    }
    void MulRot(const float a[9], const float b[9], float out[9]) {
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 3; ++c)
                out[r * 3 + c] = a[r * 3 + 0] * b[0 * 3 + c] + a[r * 3 + 1] * b[1 * 3 + c] + a[r * 3 + 2] * b[2 * 3 + c];
    }
    void MulRotT(const float a[9], const float b[9], float out[9]) {
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 3; ++c)
                out[r * 3 + c] = a[0 * 3 + r] * b[0 * 3 + c] + a[1 * 3 + r] * b[1 * 3 + c] + a[2 * 3 + r] * b[2 * 3 + c];
    }
    void MulVec(const float m[9], const float v[3], float out[3]) {
        for (int r = 0; r < 3; ++r) out[r] = m[r * 3 + 0] * v[0] + m[r * 3 + 1] * v[1] + m[r * 3 + 2] * v[2];
    }
    void MulVecT(const float m[9], const float v[3], float out[3]) {
        for (int c = 0; c < 3; ++c) out[c] = m[0 * 3 + c] * v[0] + m[1 * 3 + c] * v[1] + m[2 * 3 + c] * v[2];
    }
    void QuatMul(const float a[4], const float b[4], float out[4]) {
        const float x = a[3] * b[0] + a[0] * b[3] + a[1] * b[2] - a[2] * b[1];
        const float y = a[3] * b[1] - a[0] * b[2] + a[1] * b[3] + a[2] * b[0];
        const float z = a[3] * b[2] + a[0] * b[1] - a[1] * b[0] + a[2] * b[3];
        const float w = a[3] * b[3] - a[0] * b[0] - a[1] * b[1] - a[2] * b[2];
        out[0] = x; out[1] = y; out[2] = z; out[3] = w;
    }
    void QuatRotVec(const float q[4], float out[3]) {
        const float s = q[3] < 0.f ? -1.f : 1.f;   // shortest arc
        const float x = q[0] * s, y = q[1] * s, z = q[2] * s, w = q[3] * s;
        const float n = std::sqrt(x * x + y * y + z * z);
        if (n < 1e-7f) { out[0] = 2.f * x; out[1] = 2.f * y; out[2] = 2.f * z; return; }
        const float k = 2.f * std::atan2(n, w) / n;
        out[0] = x * k; out[1] = y * k; out[2] = z * k;
    }
    float AngleBetweenDeg(const float a[3], const float b[3]) {
        const float la = std::sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]);
        const float lb = std::sqrt(b[0] * b[0] + b[1] * b[1] + b[2] * b[2]);
        if (la < 1e-9f || lb < 1e-9f) return 0.f;
        const float d = std::clamp((a[0] * b[0] + a[1] * b[1] + a[2] * b[2]) / (la * lb), -1.f, 1.f);
        return std::acos(d) * 57.29578f;
    }

}
