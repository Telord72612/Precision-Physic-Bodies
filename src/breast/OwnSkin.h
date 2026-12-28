// OwnSkin.h - gives a body PPB's own bones while the game loads it (declarations)
#pragma once
#include "BreastCommon.h"
namespace PpbPelvis::OrificeSkin { struct Seam; }

namespace PpbBreast::OwnSkin {

    bool Install();

    bool GtBonesRead();

    void LogOn(bool a_hookOn, const char* a_slot);

    void OnPostCreate(const char* a_name, void* a_root, const void* a_args) noexcept;

    void Frame();

    void RefreshSet(const char* a_when);

    int AllLevel();

    bool        DriveOn();
    const char* AnchorName(char a_side);

    bool ButtOn();

    struct ButtSide {
        bool        resolved{ false };

        const char* anchor{ nullptr };
        const char* name[19]{};
        int         cls[19]{};
        float       rest[19][3]{};
        float       share[19]{};
        float       patch[19][3]{};
        char        why[120]{};

        float       skin[19][3]{};
        bool        v5{ false };
        bool        ancOk[19]{};
        float       anc[19][3]{}, ancN[19][3]{}, ancGap[19]{};
        float       refN[19][3]{}, capD[19][3]{}, capS[19][3]{}, capR[19]{};
        bool        rim[19]{}, hip[19]{}, top[19]{};
        char        band[19][4]{};
        int         nTop{ 0 }, nHip{ 0 };
        float       zTop[48][3]{}, zHip[48][3]{}, zTopRef[48][3]{}, zHipRef[48][3]{};

        int         vert[19]{};
        int         ring[19][12]{};
        int         nRing[19]{};
        float       xf13[13]{};
        int         zTopV[48]{}, zHipV[48]{};
    };
    struct ButtView {
        bool     own{ false };
        ButtSide side[2];
        const void* geo{ nullptr };
    };

    bool ButtOf(const RE::NiAVObject* a_root, ButtView* a_out);

    struct ButtSkinRec {
        bool   asked{ false }, stale{ false };
        char   shape[64]{};
        int    verts{ 0 }, nAsked{ 0 }, nRead{ 0 };
        double us{ 0.0 };
        bool   used[2]{};
        int    rows[2]{}, zones[2]{};
        float  shift[2][3]{};
        float  moveMax[2]{};
        float  staleGap[2][3]{};
        float  stMiss{ 0.f };
        char   stLm[32]{};
        char   why[2][128]{};
        int    watchV[2]{ -1, -1 };
        float  watchP[2][3]{};
    };
    bool ButtSkinNow(std::uint32_t a_actorId, RE::NiAVObject* a_root, ButtView& a_io, ButtSkinRec& a_rec);

    bool LayoutB();

    bool HeadTakenByMesh(const char* a_path);
    struct LayoutBone {
        const char* name{ nullptr };
        int         ring{ 0 };
        int         body{ 0 };
        double      sig{ -1.0 };
        float       rest[3]{};
    };

    bool LayoutBoneOf(int a_side, int a_j, LayoutBone& a_out);

    int LipsLevel();

    bool LipMorphTarget(RE::Actor* a_a, bool a_headContact, float* a_tgt, bool a_talk, float a_phonNow);
    bool LipCapsV2();
    bool LipCapsV3();
    bool LipCapsV4();

    bool LipSensorTarget(RE::Actor* a_a, bool a_headContact, bool a_inMouth, bool a_talk, float a_ohNow, float a_aahNow, float* a_oh, float* a_aahK);

    struct LipHavokIn {
        bool  ok{ false };
        bool  atRest{ false };
        float R[9]{}, t[3]{}, s{ 1.f };
        float ride[12][3]{};

        float cancel[12][3]{};
        float kissShare{ 0.f };
        bool  inner{ false };
    };
    bool LipHavokRead(RE::Actor* a_a, LipHavokIn& a_out);
    struct LipHavokOut {
        float off[12][3]{};
        bool  any{ false };
        bool  held{ false };
        int   src[12]{};
        float pen[12]{};

        float body[12][3]{};
        bool  inner{ false };
    };

    bool LipHavokDrive(RE::Actor* a_a, const LipHavokOut& a_in, float a_dt);

    struct OrificeFit {
        bool  ok{ false };
        char  tag[8]{};
        float vag[3]{}, anal[3]{};
        int   var{ -1 };
    };
    bool OrificeFitOf(const RE::NiAVObject* a_root, OrificeFit& a_out);

    bool OrificeSeamOf(int a_n, int a_nb, PpbPelvis::OrificeSkin::Seam& a_out, std::string& a_why);

    int  OrificeBoneCount();

    bool OrificeFrontOf(int a_n, int a_nb, std::vector<std::uint32_t>& a_pts, std::vector<float>& a_w, std::string& a_why);

    bool OrificeGenitalMixOf(const RE::NiAVObject* a_root, float a_mix[4][29], std::string& a_why);

}
