// CapsuleDescriptor.h - what every collision capsule of every skeleton family means (role, name, area, side) (declarations)
#pragma once
#include <cstdint>

namespace RE { class Actor; }

namespace CapsuleDescriptor {

#define CAPDESC_INC_ENUMS
#include "CapsuleDescriptor.inc"
#undef CAPDESC_INC_ENUMS

    enum Flag : std::uint32_t {
        kMain          = 1u << 0,
        kSeed          = 1u << 1,
        kPad           = 1u << 2,
        kSensor        = 1u << 3,
        kInterior      = 1u << 4,
        kPassThrough   = 1u << 5,
        kSoleBottom    = 1u << 6,
        kLiftZone      = 1u << 7,
        kUvFree        = 1u << 8,
        kBreastPad     = 1u << 9,
        kButtCheek     = 1u << 10,
        kCollider      = 1u << 11,
        kPartFallback  = 1u << 12,
        kNoTouch       = 1u << 13,
        kExposed       = 1u << 14,
        kFallbackTouch = 1u << 15,

        kInternal      = 1u << 16,
        kLegacyFix     = 1u << 17,

        kDressGate     = 1u << 18,

    };

    enum MouthGateBit : std::uint16_t {
        kMgLipUpper       = 1u << 0,
        kMgLipLower       = 1u << 1,
        kMgChinR          = 1u << 2,
        kMgChinL          = 1u << 3,
        kMgEntryPrimary   = 1u << 4,
        kMgEntry          = 1u << 5,
        kMgPalate         = 1u << 6,
        kMgThroat         = 1u << 7,
        kMgDeepFloor      = 1u << 8,
        kMgSensorEntrance = 1u << 9,
        kMgSensorDeep     = 1u << 10,
        kMgScanPalate     = 1u << 11,
        kMgScanThroat     = 1u << 12,
    };

    enum class Equip : std::uint8_t {
        None = 0,
        VaginalPress = 1,
        VaginalDeep = 2,
        AnalDeep = 3,
    };
    enum class SlotShape : std::uint8_t { Absent = 0, List = 1, Capsule = 2 };

    enum class MouthFamily : std::uint8_t { Human = 0, Khajiit = 1, Argonian = 2, None = 3, BodyPart = 4 };
    enum FamilyFlag : std::uint32_t {
        kFamNew            = 1u << 0,
        kFamLegacy         = 1u << 1,
        kFamChild          = 1u << 2,
        kFamWerewolf       = 1u << 3,
        kFamNamesCarrySide = 1u << 4,
        kFamHasPads        = 1u << 5,
        kFamPathPending    = 1u << 6,
        kFamRtBaked        = 1u << 7,

    };
    inline constexpr std::int8_t kReshapeNone      = -1;
    inline constexpr std::int8_t kReshapeProtected = -2;

    inline constexpr int OrificeKindOf(std::uint8_t o) { return o & 3; }
    inline constexpr int OrificeLevelOf(std::uint8_t o) { const int l = (o >> 2) & 7; return l == 7 ? -1 : l; }
    inline constexpr int OrificePosOf(std::uint8_t o) { return (o >> 5) & 7; }

    struct ChildDesc {
        Role          role;
        const char*   name;
        Area          area;
        char          side;
        std::uint8_t  region;
        std::uint8_t  subRegion;
        std::uint8_t  depth;
        std::int8_t   reshape;
        std::uint32_t flags;
        std::uint16_t mouthGate;
        std::uint8_t  orifice;
        Equip         equip;
        BodyPart      part;
        std::uint8_t  level;
        std::int8_t   breastLayer;
    };
    struct PartCapsule {
        Role          role;
        const char*   name;
        Area          area;
        char          side;
        std::uint8_t  region;
        std::uint8_t  subRegion;
        std::uint8_t  depth;
        PartSet       set;
        std::uint32_t flags;
        std::uint16_t mouthGate;
        std::uint8_t  orifice;
        Equip         equip;
        float         a[3];
        float         b[3];
        float         r;
    };
    struct PartDesc {
        BodyPart           part;
        std::int8_t        carrierSlot;
        const char*        carrierNode;
        std::uint16_t      count;
        const PartCapsule* caps;
    };

    struct PartRide {
        std::int8_t node;
        float       a[3];
        float       b[3];
    };
    struct PartRideSet {
        Family          family;
        BodyPart        part;
        std::uint16_t   count;
        const PartRide* rides;
    };
    struct SlotDesc {
        SlotShape        shape;
        std::uint16_t    count;
        const ChildDesc* children;
    };
    struct FamilyDesc {
        Family          id;
        const char*     key;
        char            sex;
        std::uint32_t   famFlags;
        MouthFamily     mouth;
        SlotDesc        slots[12];
        SlotDesc        slotsL[12];
        std::uint8_t    partCount;
        const PartDesc* parts;
    };
    struct PathRule {
        const char* suffix;
        Family      family;
    };

    Family            FamilyOf(RE::Actor* actor);
    const FamilyDesc* DescOf(RE::Actor* actor);
    const FamilyDesc* DescOfFamily(Family family);

    const ChildDesc*  ChildOf(RE::Actor* actor, int slot, bool left, int child);
    Role              RoleOf(RE::Actor* actor, int slot, bool left, int child);
    const char*       NameOf(RE::Actor* actor, int slot, bool left, int child);
    Area              AreaOf(RE::Actor* actor, int slot, bool left, int child);
    std::uint32_t     FlagsOf(RE::Actor* actor, int slot, bool left, int child);
    bool              ChildOfRole(RE::Actor* actor, Role role, int& slotOut, bool& leftOut, int& childOut);
    const PartDesc*   BodyPartOf(RE::Actor* actor, BodyPart part);
    const PartCapsule* PartCapsuleOf(RE::Actor* actor, Role role, BodyPart* partOut = nullptr);

    const FamilyDesc* NewFamilyOf(RE::Actor* actor, bool* unknownOut = nullptr);

    const ChildDesc*  ChildIn(const FamilyDesc* family, int slot, bool left, int child);

    struct EquipRow {
        int          zoneSlot;
        Equip        equip;
        std::uint8_t orifice;
    };

    bool              EquipRowIn(const FamilyDesc* family, int slot, bool left, int child, EquipRow& out);
    EquipRow          EquipRowOfPart(const PartDesc& part, const PartCapsule& cap);

    const FamilyDesc* PeekNewFamilyOf(RE::Actor* actor, bool* unknownOut = nullptr);

    Family            PeekFamilyOf(RE::Actor* actor);

    const FamilyDesc* PeekLegacyFamilyOf(RE::Actor* actor);

    const ChildDesc*  LegacyFixIn(const FamilyDesc* legacy, int slot, bool left, int child);

    int               DressOpeningOf(const FamilyDesc* family, int slot, bool left, int child);

    inline constexpr int kGenPartChildBase = 4;
    inline constexpr int kTailPartChildBase = 0;
    struct PartRef {
        const PartDesc*    part  = nullptr;
        const PartCapsule* cap   = nullptr;
        int                index = -1;
    };

    bool              PartAt(const FamilyDesc* family, int slot, bool left, int child, PartRef& out);

    bool              PartAddress(const FamilyDesc* family, const PartDesc* part, int index, int& slotOut, int& childOut);

    int               PartAddressEnd(const FamilyDesc* family, int slot);

    const ChildDesc*  RowIn(const FamilyDesc* family, int slot, bool left, int child);

    const PartRide*   RideOf(const FamilyDesc* family, const PartDesc* part, int index);
    const char*       RideNodeName(int node);

    bool              ChildOfRoleIn(Family family, Role role, int& slotOut, bool& leftOut, int& childOut);
    const char*       RoleName(Role role);
    const char*       AreaName(Area area);
    const char*       FamilyKey(Family family);

    Role              RoleByName(const char* name);

    bool              RoleAddressNew(Role role, int& slotOut, bool& leftOut, int& childOut, int* nFamOut = nullptr);

    void              Forget(std::uint32_t formId);
    void              ForgetAll();
    bool              SelfCheck();
}
