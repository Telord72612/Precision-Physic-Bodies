// OwnSkinMap.h - PPB's bone weights, laid on a body by its texture coordinates (declarations)
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace PpbBreast::OwnSkinMap {

    inline constexpr int           kBones        = 50;
    inline constexpr int           kMaxCols      = 256;
    inline constexpr std::uint32_t kFlagNeverShip = 1u;

    struct Bone {
        int   side{ 0 };
        int   ring{ 0 };
        char  ppb[32]{};
        char  soft[32]{};
        float xf[13]{};
    };

    struct Map {
        bool          ok{ false };
        std::string   why;
        std::string   source;
        std::uint32_t version{ 0 }, kind{ 0 }, flags{ 0 }, nv{ 0 }, nt{ 0 };
        double        lo[2]{}, hi[2]{};
        Bone          bones[kBones]{};
        std::vector<double>        uv;
        std::vector<double>        pos;
        std::vector<std::uint8_t>  nW;
        std::vector<std::uint8_t>  wCol;
        std::vector<double>        wVal;
        std::vector<std::uint32_t> tris;
        std::unordered_map<std::int64_t, std::vector<int>> grid;
    };

    bool Load(const std::uint8_t* a_bytes, std::size_t a_n, Map& a_out);

    double        HalfToDouble(std::uint16_t a_h);
    std::uint16_t DoubleToHalf(double a_d);
    double        PairwiseSum(const double* a_x, int a_n);
    double        RowSum(const double* a_x, int a_n);

    struct Target {
        int                 n{ 0 }, stride{ 0 }, uvOff{ 0 }, skinOff{ 0 }, nb{ 0 };
        const std::uint8_t* vdata{ nullptr };
        const char* const*  names{ nullptr };

        bool                gtDonor{ false };
        bool                buttPelvis{ false };

        bool                sideByUv{ false };
    };
    struct Stats {
        int    box{ 0 }, fallback{ 0 }, gtPts{ 0 }, step4{ 0 }, changed{ 0 }, edited{ 0 }, want5{ 0 }, softL{ 0 }, softR{ 0 }, share1{ 0 }, chainCols{ 0 };
        int    ppbPts{ 0 };
        double step4ChainMax{ 0.0 }, lostMean{ 0.0 }, lostP95{ 0.0 }, lostMax{ 0.0 }, halfSumErrMax{ 0.0 };
        int    perBone[kBones]{};
    };

    const char* Compute(const Map& a_m, const Target& a_t, std::uint8_t* a_scratch, std::uint8_t* a_edited, double* a_lost, Stats& a_st);

    struct WeightNorm {
        int    rows{ 0 };
        double before{ 0.0 }, after{ 0.0 };
    };

    bool BestRec(std::uint8_t a_rec[12], double& a_hs, const int* a_keep, int a_nKeep);

    void PartitionRow(const std::uint8_t* a_skin12, float a_w[4], std::uint8_t a_pal[4], WeightNorm* a_wn = nullptr);

    const char* PlanACheck(const Target& a_t, const std::uint16_t* a_bones, int a_numBones, const std::uint16_t* a_vmap, int a_vertices, int a_bpv,
                           const void* a_weights, const void* a_palette);

    void PlanAList(int a_nb, std::uint16_t* a_out);

    void PlanARows(const Target& a_t, const std::uint8_t* a_scratch, const std::uint8_t* a_edited, float* a_weights, std::uint8_t* a_palette,
                   WeightNorm* a_wn = nullptr);

    void BoneRecord(const Map& a_m, int a_k, const Target& a_t, const std::uint8_t* a_scratch, const std::uint8_t* a_edited, std::uint8_t a_out[0x70]);

    struct Xf {
        double R[9]{ 1, 0, 0, 0, 1, 0, 0, 0, 1 };
        double t[3]{};
        double s{ 1.0 };
    };
    Xf   XfFrom13(const float a_v[13]);
    Xf   Compose(const Xf& a_a, const Xf& a_b);
    Xf   Inverse(const Xf& a_x);
    bool XfFinite(const Xf& a_x);

    std::uint64_t Fnv(const void* a_p, std::size_t a_n, std::uint64_t a_h = 1469598103934665603ull);

    inline constexpr int kButtBones = 38;
    inline constexpr int kButtRows  = 19;
    inline constexpr int kButtK     = 3;
    struct ButtBone {
        int   side{ 0 };
        int   row{ 0 };
        int   cls{ 0 };
        char  name[32]{};
        char  anchor[32]{};
        float rest[3]{};
        float skin[3]{};
    };

    struct ButtBone5 {
        double       uv[2]{};
        float        ref[3]{}, refN[3]{}, capD[3]{}, capS[3]{}, capR{ 0.f };
        std::uint8_t rim{ 0 }, hip{ 0 }, top{ 0 };
        char         band[4]{};
    };

    struct ButtZone {
        int    side{ 0 }, zone{ 0 };
        double uv[2]{};
        float  ref[3]{};
    };
    inline constexpr int kButtZoneMax = 96;
    struct ButtMap {
        bool          ok{ false };
        std::string   why, source;
        std::uint32_t version{ 0 }, kind{ 0 }, flags{ 0 }, region{ 0 }, combine{ 0 }, nv{ 0 }, nt{ 0 }, cells{ 0 }, k{ 0 };
        double        lo[2]{}, hi[2]{};
        double        pelEps{ 0.05 }, mergeEps{ 0.04 }, candZ0{ 55.0 }, candZ1{ 80.0 }, candY{ 2.0 };
        ButtBone      bones[kButtBones]{};
        int           byRow[2][kButtRows]{};
        std::vector<double>        uv, pos, S;
        std::vector<std::uint8_t>  nPhi, phiCol;
        std::vector<double>        phiVal;
        std::vector<std::uint32_t> tris;
        std::unordered_map<std::int64_t, std::vector<int>> grid;

        bool                  v5{ false };
        ButtBone5             b5[kButtBones]{};
        std::vector<ButtZone> zones;
    };

    struct ButtAnchorSet {
        bool  ok[kButtBones]{};
        float p[kButtBones][3]{}, n[kButtBones][3]{}, gapUv[kButtBones]{};
        int   nZone{ 0 };
        bool  zOk[kButtZoneMax]{};
        float z[kButtZoneMax][3]{};

        int   v[kButtBones]{};
        int   ring[kButtBones][12]{};
        int   nRing[kButtBones]{};
        int   zv[kButtZoneMax]{};
        float xf[2][13]{};
    };
    const char* ButtAnchors(const ButtMap& a_m, const Target& a_t, ButtAnchorSet& a_o);

    bool RingNormal(const double (*a_p)[3], int a_n, const float a_refN[3], double a_out[3]);

    bool LoadButt(const std::uint8_t* a_bytes, std::size_t a_n, ButtMap& a_out);
    struct ButtStats {
        int    cand{ 0 }, looked{ 0 }, outside{ 0 }, edited{ 0 }, ppbPts{ 0 }, ptsSide[2]{}, shareGe05{ 0 }, per[5]{}, merged{ 0 }, dropped{ 0 }, want5{ 0 },
               buttLeft{ 0 }, otherSide{ 0 };
        double shareMean{ 0.0 }, shareMax{ 0.0 }, mergedMax{ 0.0 }, droppedMax{ 0.0 }, lossMean{ 0.0 }, lossP95{ 0.0 }, visMean{ 0.0 }, visP95{ 0.0 },
               thighMax{ 0.0 }, gapMed{ 0.0 }, gapP95{ 0.0 }, halfSumErrMax{ 0.0 };
        int    perBone[kButtBones]{};
        float  follow[kButtBones]{};
        float  centroid[kButtBones][3]{};

        int    rule{ 0 }, handOver{ 0 }, noSlot{ 0 }, keptChanged{ 0 }, anusPts{ 0 }, anusPpb{ 0 };
        double anusShareMean{ 0.0 };
    };

    const char* CombineButt(const ButtMap& a_m, const Target& a_t, std::uint8_t* a_scratch, std::uint8_t* a_edited, double* a_work, ButtStats& a_st);

    void PlanAListN(int a_total, std::uint16_t* a_out);

    void ButtBoneRecord(const ButtMap& a_m, int a_k, const Target& a_t, const std::uint8_t* a_scratch, const std::uint8_t* a_edited, int a_id, const float a_butt13[13],
                        std::uint8_t a_out[0x70]);

    void ButtSkinToBone(const ButtMap& a_m, int a_k, const float a_butt13[13], float a_out13[13]);

    inline constexpr int kBreastBBones = 58;
    inline constexpr int kBreastBSide  = 29;
    inline constexpr int kBreastBK     = 3;
    enum : int { kBRingD = 0, kBRingM = 1, kBRingF = 2, kBRingN = 3, kBRingK = 4 };
    struct BreastBBone {
        int    side{ 0 };
        int    ring{ 0 };
        int    body{ 0 };
        double sig{ -1.0 };
        char   name[32]{};
        char   anchor[32]{};
        float  rest[3]{};
        float  skin[3]{};
        float  xf[13]{};
    };
    struct BreastBMap {
        bool          ok{ false };
        std::string   why, source;
        std::uint32_t version{ 0 }, kind{ 0 }, flags{ 0 }, region{ 0 }, combine{ 0 }, nv{ 0 }, nt{ 0 }, cells{ 0 }, k{ 0 };
        double        lo[2]{}, hi[2]{};
        double        mergeEps{ 0.04 }, phiMin{ 1e-4 }, midX{ 0.05 };
        int           minSlots{ 3 };
        BreastBBone   bones[kBreastBBones]{};
        std::vector<double>        uv, pos, S;
        std::vector<std::uint8_t>  nPhi, phiCol;
        std::vector<double>        phiVal;
        std::vector<std::uint32_t> tris;
        std::unordered_map<std::int64_t, std::vector<int>> grid;
    };

    bool LoadBreastB(const std::uint8_t* a_bytes, std::size_t a_n, BreastBMap& a_out);
    struct BreastBStats {
        int    looked{ 0 }, outside{ 0 }, noPhi{ 0 }, edited{ 0 }, ppbPts{ 0 }, ptsSide[2]{}, shareGe05{ 0 }, per[5]{}, merged{ 0 }, dropped{ 0 }, want5{ 0 },
               breastLeft{ 0 }, otherSide{ 0 }, midline{ 0 };
        double shareMean{ 0.0 }, shareMax{ 0.0 }, lossMean{ 0.0 }, lossP95{ 0.0 }, gapMed{ 0.0 }, gapP95{ 0.0 }, halfSumErrMax{ 0.0 };
        int    perBone[kBreastBBones]{};
        int    perRing[5]{};
        int    corner{ 0 };
        int    crossed{ 0 };
        double crossMax{ 0.0 };
    };

    const char* CombineBreastB(const BreastBMap& a_m, const Target& a_t, std::uint8_t* a_scratch, std::uint8_t* a_edited, double* a_work, BreastBStats& a_st);

    void BreastBBoneRecord(const BreastBMap& a_m, int a_k, const Target& a_t, const std::uint8_t* a_scratch, const std::uint8_t* a_edited, std::uint8_t a_out[0x70]);

    void ClassicName(int a_i, char a_ppb[32], char a_soft[32], int& a_side, int& a_ring);

    inline constexpr int    kPpbMax    = kBreastBBones + kButtBones + 17;

    inline constexpr double kFamilyMin = 0.75;
    inline constexpr double kCornerUv  = 6e-4;

    const char* FamilyVerdict(const BreastBStats& a_st);

    struct SlotPlan {
        int          nb{ 0 }, nPpb{ 0 };
        std::int16_t slot[kPpbMax]{};
        int          softNamed{ 0 };
        int          softLeftBones{ 0 };
        int          softLeftPts{ 0 };
        int          reused{ 0 }, appended{ 0 }, total{ 0 };
    };
    void MakeSlotPlan(const Target& a_t, int a_nPpb, SlotPlan& a_out);

    const char* SlotsClean(const SlotPlan& a_p, const Target& a_t);

    int RemapBlock(const SlotPlan& a_p, const Target& a_layout, std::uint8_t* a_block);

    struct GroupIn {
        const std::uint16_t* bones{ nullptr };
        int                  numBones{ 0 };
        const std::uint16_t* vmap{ nullptr };
        int                  vertices{ 0 };
        int                  bpv{ 0 };
        const void*          weights{ nullptr };
        const void*          palette{ nullptr };
    };

    const char* GroupCheck(const Target& a_t, const GroupIn& a_g, int a_groups, std::uint8_t* a_cover, bool a_repeats = false, int* a_repeated = nullptr);

    std::uint64_t TriangleSum(const std::uint16_t* a_tri, int a_nTri);

    const char* GroupCover(const std::uint8_t* a_cover, int a_n, int* a_shared = nullptr);

    int GroupList(const GroupIn& a_g, const SlotPlan& a_p, std::uint16_t* a_out);

    const char* GroupRowsCheck(const Target& a_t, const std::uint8_t* a_edited, const GroupIn& a_g, const std::uint16_t* a_list, int a_n);

    void GroupRows(const Target& a_t, const std::uint8_t* a_edited, const GroupIn& a_g, const std::uint16_t* a_list, int a_n, float* a_weights,
                   std::uint8_t* a_palette, WeightNorm* a_wn = nullptr);

    template <class Vb, class SetVb, class AddRef, class Release>
    int SwapGroupsVb(int a_n, void* a_old, void* a_new, Vb&& a_vb, SetVb&& a_setVb, AddRef&& a_addRef, Release&& a_release) {
        int done = 0;
        for (int p = 0; p < a_n; ++p) {
            if (a_vb(p) != a_old) continue;
            a_release(a_old);
            a_setVb(p, a_new);
            a_addRef(a_new);
            ++done;
        }
        a_release(a_new);
        return done;
    }

    template <class Raw>
    int CopyGroupsRaw(int a_n, const std::uint8_t* a_block, std::size_t a_bytes, Raw&& a_raw) {
        int done = 0;
        for (int p = 0; p < a_n; ++p) {
            std::uint8_t* r = a_raw(p);
            if (!r) continue;
            bool seen = false;
            for (int q = 0; q < p && !seen; ++q) seen = a_raw(q) == r;
            if (seen) continue;
            std::memcpy(r, a_block, a_bytes);
            ++done;
        }
        return done;
    }

    void GtDonors(const Target& a_old, const std::uint8_t* a_new, const std::uint8_t* a_edited, int a_nBr, double* a_work, int a_donor[kBreastBBones]);

    extern const float kButtBind3ba[2][13];
    extern const float kButtShare3ba[kButtBones];

    extern const float kButtShare3baV5[kButtBones];

    inline Xf FollowLocal(const Xf& a_parentWorld, const Xf& a_target) { return Compose(Inverse(a_parentWorld), a_target); }

    struct SetRace {
        std::string              edid;
        bool                     ppb{ false };
        bool                     child{ false };
        bool                     kid{ false };
        std::vector<std::string> paths;
    };
    struct SetNpc {
        int                      race{ -1 };
        bool                     female{ false };
        std::vector<std::string> own;

        bool                     young{ false };
    };
    struct SetPath {
        std::string              path;
        std::vector<std::string> races;
        int                      npcs{ 0 };
        std::vector<std::string> nonPpb;

        std::vector<std::string> child;
    };
    struct SkinSet {
        std::vector<SetPath>                             in;
        std::vector<std::pair<std::string, std::string>> refused;
        std::vector<std::string>                         childOnly;
    };

    std::string NormPath(const char* a_model);

    std::string PairOf(const std::string& a_p);

    bool TailMatch(const std::string& a_p, const std::string& a_tail);

    void BuildSkinSet(const std::vector<SetRace>& a_races, const std::vector<SetNpc>& a_npcs, const std::vector<std::string>& a_skip, SkinSet& a_out);

}
