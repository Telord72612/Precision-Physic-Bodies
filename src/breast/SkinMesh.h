// SkinMesh.h - reads the live skin of an NPC (declarations)
#pragma once
#include "BreastCommon.h"

namespace PpbBreast::SkinMesh {

    struct BreastRegions {

        std::vector<std::array<float, 3>> pts[2];
        bool        nipOk[2]{};
        float       nipple[2][3]{};
        float       uvErr[2]{ 9.f, 9.f };
        int         nipVert[2]{ -1, -1 };
        std::string nipWhy[2];

        const void* geo{ nullptr };
        std::string geoName;

        std::vector<int> ptVert[2];
        int              geoVerts{ 0 };
    };

    bool ReadBreastRegions(RE::NiAVObject* a_root, const void* a_skip, const std::vector<RE::NiAVObject*> (&a_bones)[2], const float (&a_uv)[2][2],
                           float a_minW, const char* a_prefer, BreastRegions& a_out, std::string& a_source, std::string* a_pick = nullptr,
                           const std::vector<RE::NiAVObject*> (*a_alt)[2] = nullptr, int* a_family = nullptr, std::uint32_t a_baseId = 0);

    bool BodySkinnedTo(RE::NiAVObject* a_root, const void* a_skip, const RE::NiAVObject* a_bone, std::string* a_shape);

    struct ReadCost {
        int nodes{ 0 };
        int resolved{ 0 };
    };
    int ReadVertsOf(RE::NiAVObject* a_root, const void* a_skip, const void* a_geo, const int (&a_vert)[2], float (&a_out)[2][3], std::string* a_why,
                    ReadCost* a_cost = nullptr);

    int ReadVertsList(RE::NiAVObject* a_root, const void* a_geo, const int* a_vert, int a_n, float (*a_out)[3], std::string* a_why, std::string* a_name = nullptr,
                      int* a_count = nullptr);

    struct WornShape {
        std::string                       name;
        int                               verts{ 0 };
        std::vector<std::array<float, 3>> pts;
        bool                              skin{ false };

        int                               mixKept{ 0 }, mixTotal{ 0 };
        std::string                       mixBones;
        bool                              hasXf{ false }, moved{ false };
        float                             xf[3]{};
        int                               rawNear{ 0 }, movedNear{ 0 };

        bool                              trunk{ false };
        int                               rawTrunk{ 0 }, movedTrunk{ 0 };
        float                             rawMinZ{ 0.f }, movedMinZ{ 0.f };

        bool                              vote{ false };

        int                               skinXf{ 0 };
        float                             skinT[3]{}, skinS{ 1.f }, skinRotOff{ 0.f };
        std::string                       skinWhy;
        bool                              ownOn{ false };
        float                             ownT[3]{};
        int                               skinAgree{ -1 };
        float                             skinMinZ{ 0.f }, skinMaxZ{ 0.f };
    };
    struct WornPoints {
        std::vector<WornShape> shapes;
        int                    drawn{ 0 }, unread{ 0 }, away{ 0 };
    };

    void ReadWornPoints(RE::NiAVObject* a_root, const float a_c0[3], const float a_c1[3], float a_radius, WornPoints& a_out, bool a_xf = false);

    struct WornPiece {
        RE::FormID                    id{ 0 };
        RE::NiPointer<RE::NiAVObject> d3;
    };
    void WornPieces(RE::Actor* a_actor, const RE::NiAVObject* a_except, std::vector<WornPiece>& a_out);
    void RetireWornPieces(std::vector<WornPiece>& a_pieces);

    struct WornOnBody {
        WornPoints  worn;
        int         offBody{ 0 };
        std::string offBodyNames;

        std::vector<std::array<float, 3>> rigPts;
        int                               rigShapes{ 0 };
    };

    void ReadWornOnBody(RE::NiAVObject* a_root, const float a_c[3], float a_radius, WornOnBody& a_out, bool a_readSkin = false, float a_mixShare = 0.f,
                        bool a_xf = false, const float* a_trunkC = nullptr, float a_trunkR = 0.f, bool a_vote = false, bool a_rigPts = false);

    std::uint64_t WornSigOf(RE::NiAVObject* a_root, std::uint64_t a_h, int& a_shapes, bool a_mix = false);

    std::uint64_t WornMeshKeyOf(RE::NiAVObject* a_root, std::uint64_t a_h, int& a_shapes, bool a_mix = false);

    std::string BodyCensus(RE::NiAVObject* a_root, const void* a_skip, const RE::NiAVObject* const* a_bones, int a_nBones);

    void CensusFrame();

    void InstallCensusHook();

    bool InstallLoadHook(bool a_census, bool a_ownSkin, std::string* a_slot);

}
