// OwnSkin.cpp - gives a body PPB's own bones while the game loads it
#include "OwnSkin.h"
#include "../YoungRace.h"

#include "OwnSkinMap.h"
#include "BreastRest.h"
#include "GtPieces.h"
#include "GtChain.h"
#include "GtBones.h"
#include "../GameFile.h"
#include "OwnLipsMap.h"
#include "../HandBox.h"
#include "../BodyPartSurface.h"
#include "../CapsuleDescriptor.h"
#include "Softbody.h"
#include "../Tuning.h"
#include "../Ini.h"
#include "../PpbApi.h"
#include "../Restraint.h"
#include "../CapFix.h"
#include "../DecalGuard.h"
#include "../FrameLanes.h"
#include "../butt/HavokButt.h"
#include "../butt/ButtModel.h"
#include "SkinMesh.h"
#include "../TestSeq.h"
#include "../lips/HavokLips.h"
#include "../SceneGate.h"
#include "../lips/LipRule.h"
#include "../pelvis/OrificeSkin.h"
#include "../pelvis/PelvisRule.h"

#include <Windows.h>
#include <d3d11.h>
#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <string_view>
#include <unordered_map>
#include <unordered_set>

namespace PpbBreast::OwnSkin {

    namespace {
        namespace M = PpbBreast::OwnSkinMap;

        std::atomic<int>         g_level{ 0 };
        M::Map                   g_map;
        std::string              g_mapPath, g_offWhy;
        std::uint64_t            g_mapSum = 0;
        std::vector<std::string> g_allow;
        bool                     g_ble       = false;
        std::uint32_t            g_mainTid   = 0;

        constexpr int            kPartitionProven = 162;
        constexpr int            kBleOver         = 80;
        constexpr int            kSamples         = 256;
        constexpr const char*    kSpine2          = "NPC Spine2 [Spn2]";
        constexpr const char*    kChainNames[2][3] = { { "L Breast01", "L Breast02", "L Breast03" }, { "R Breast01", "R Breast02", "R Breast03" } };
        constexpr const char*    kPre[2]           = { "NPC L PreBreast", "NPC R PreBreast" };
        constexpr const char*    kAnchor[2]        = { "PPB_BrL", "PPB_BrR" };

        bool                     g_butt = false;
        M::ButtMap               g_bmap;
        std::string              g_bmapPath;
        std::uint64_t            g_bmapSum = 0;
        constexpr int            kButtSamples = 128;
        constexpr const char*    kPreButt[2]  = { "CME L PreButt", "CME R PreButt" };
        constexpr const char*    kButtBone[2] = { "NPC L Butt", "NPC R Butt" };
        constexpr const char*    kAnchorB[2]  = { "PPB_BtL", "PPB_BtR" };

        bool                     g_layout = false;
        M::BreastBMap            g_lmap;
        std::string              g_lmapPath;
        std::uint64_t            g_lmapSum = 0;
        constexpr int            kBrMax = M::kBreastBBones;
        int                      BrCount() { return g_layout ? M::kBreastBBones : M::kBones; }
        const char*              BrName(int a_k) { return g_layout ? g_lmap.bones[a_k].name : g_map.bones[a_k].ppb; }
        int                      BrSide(int a_k) { return g_layout ? g_lmap.bones[a_k].side : g_map.bones[a_k].side; }

        int                      BrChain(int a_k) {
            if (!g_layout) return g_map.bones[a_k].ring < 3 ? g_map.bones[a_k].ring : 2;
            const int r = g_lmap.bones[a_k].ring;
            return r == M::kBRingM ? 1 : (r == M::kBRingF || r == M::kBRingN) ? 2 : 0;
        }

        std::atomic<int> g_all{ 0 };
        struct SvHash {
            using is_transparent = void;
            std::size_t operator()(std::string_view a_s) const noexcept { return std::hash<std::string_view>{}(a_s); }
        };
        using PathSet = std::unordered_set<std::string, SvHash, std::equal_to<>>;
        std::atomic<const PathSet*> g_set{ nullptr };

        std::atomic<const PathSet*> g_skinNo{ nullptr }, g_lipNo{ nullptr };
        bool InPaths(const PathSet* a_s, const char* a_lower) {
            if (!a_s || !a_lower) return false;
            std::string_view v(a_lower);
            if (v.substr(0, 5) == "data/") v.remove_prefix(5);
            if (v.substr(0, 7) == "meshes/") v.remove_prefix(7);
            return a_s->find(v) != a_s->end();
        }
        bool ChildSkin(const char* a_lower) {
            const PathSet* no = g_skinNo.load(std::memory_order_acquire);
            return !no || InPaths(no, a_lower);
        }

        std::atomic<const PathSet*> g_skelNo{ nullptr };

        std::atomic<const PathSet*> g_gtLeave{ nullptr };
        void ChildSkelFiles(const PathSet& a_kid, const PathSet& a_other, PathSet& a_out, int& a_shared) {
            for (const auto& p : a_kid) {
                if (a_other.count(p)) ++a_shared;
                else a_out.insert(p);
            }
        }
        bool ChildSkel(const char* a_lower) {
            if (std::strstr(a_lower, "/ppb/")) return false;
            const PathSet* no = g_skelNo.load(std::memory_order_acquire);
            return !no || InPaths(no, a_lower);
        }
        std::vector<std::string>    g_skip;
        std::int64_t                g_qpc0 = 0, g_qpf = 0;
        constexpr int               kGroupsSaid = 8;
        int All() { return g_all.load(std::memory_order_relaxed); }

        bool InSet(const char* a_lower) {
            const PathSet* s = g_set.load(std::memory_order_acquire);
            if (!s || !a_lower) return false;
            std::string_view v(a_lower);
            if (v.substr(0, 5) == "data/") v.remove_prefix(5);
            if (v.substr(0, 7) == "meshes/") v.remove_prefix(7);
            return s->find(v) != s->end();
        }
        bool Skipped(const char* a_lower) {
            const std::size_t ln = std::strlen(a_lower);
            for (const auto& t : g_skip) {
                if (t.empty() || t.size() > ln) continue;
                const char* tail = a_lower + (ln - t.size());
                if (std::memcmp(tail, t.data(), t.size()) == 0 && (tail == a_lower || tail[-1] == '/')) return true;
            }
            return false;
        }
        bool HasSoftBone(const char* const* a_names, int a_nb) {
            for (int b = 0; b < a_nb; ++b)
                if (a_names[b] && std::strncmp(a_names[b], "Soft_", 5) == 0) return true;
            return false;
        }

        namespace LM = PpbBreast::OwnLipsMap;
        std::atomic<int>            g_lips{ 0 };
        std::vector<std::string>    g_lipAllow;
        std::atomic<const PathSet*> g_lipSet{ nullptr };
        std::atomic<std::uint64_t>  g_headMatch{ 0 };
        int Lips() { return g_lips.load(std::memory_order_relaxed); }

        namespace POS = PpbPelvis::OrificeSkin;
        bool                        g_orf = false;
        POS::Map                    g_omap;
        std::string                 g_omapPath;
        bool                        g_tube = false;
        static_assert(PpbPelvis::Rule::kBodies == POS::kBones && PpbPelvis::Rule::kGenital == 4, "(2026-12-20, B107 lane C) PelvisRule's 29 bodies = lane M's PPBORF4 bone table");

        int                         g_orfTol  = 0;
        bool                        g_headPad = false;
        bool                        g_headUv  = false;
        bool                        g_headLe  = false;
        bool                        g_sideUv  = false;
        bool                        g_gtPieces = false;

        bool GtPiecesOn(float a_key) { return PpbPelvis::Rule::KeyOn(a_key, 1.f) && All() >= 2; }
        std::atomic<bool>           g_storeAsk{ false };
        bool StoreSpelling(const char* a_lower) { return g_storeAsk.load(std::memory_order_relaxed) && (std::strstr(a_lower, "/./") || std::strstr(a_lower, "/../")); }
        constexpr const char*       kPelvisBone = "NPC Pelvis [Pelv]";

        bool CopySeh(void* a_dst, const void* a_src, std::size_t a_n) {
            __try {
                std::memcpy(a_dst, a_src, a_n);
                return true;
            } __except (PpbDecal::NameSehFilter(GetExceptionCode())) {
                return false;
            }
        }
        template <class T>
        bool Rd(const void* a_base, std::size_t a_off, T& a_out) {
            if (!PpbDecal::PlausiblePtr(a_base)) return false;
            return CopySeh(&a_out, static_cast<const std::uint8_t*>(a_base) + a_off, sizeof(T));
        }
        bool ExtentReadable(const void* a_base, std::size_t a_bytes) {
            if (!a_base || a_bytes == 0) return false;
            auto        addr    = reinterpret_cast<const std::uint8_t*>(a_base);
            std::size_t covered = 0;
            while (covered < a_bytes) {
                MEMORY_BASIC_INFORMATION mbi{};
                if (::VirtualQuery(addr + covered, &mbi, sizeof(mbi)) != sizeof(mbi)) return false;
                if (mbi.State != MEM_COMMIT) return false;
                constexpr DWORD kNoRead = PAGE_NOACCESS | PAGE_GUARD;
                if (mbi.Protect == 0 || (mbi.Protect & kNoRead)) return false;
                const auto        regionEnd = reinterpret_cast<const std::uint8_t*>(mbi.BaseAddress) + mbi.RegionSize;
                const std::size_t adv       = static_cast<std::size_t>(regionEnd - (addr + covered));
                if (adv == 0) return false;
                covered += adv;
            }
            return true;
        }
        void Copy(char* a_dst, std::size_t a_cap, const char* a_src) {
            std::size_t k = 0;
            if (a_src)
                for (; k + 1 < a_cap && a_src[k]; ++k) a_dst[k] = a_src[k];
            a_dst[k] = '\0';
        }
        bool NameIs(const char* a_n, const char* a_want) {
            if (!a_n) return false;
            std::size_t ln = std::strlen(a_n), lw = std::strlen(a_want);
            while (ln && a_n[ln - 1] == ' ') --ln;
            while (lw && a_want[lw - 1] == ' ') --lw;
            return ln == lw && std::strncmp(a_n, a_want, ln) == 0;
        }
        M::Xf XfOf(const RE::NiTransform& a_t) {
            M::Xf x;
            for (int i = 0; i < 3; ++i)
                for (int j = 0; j < 3; ++j) x.R[3 * i + j] = a_t.rotate.entry[i][j];
            x.t[0] = a_t.translate.x; x.t[1] = a_t.translate.y; x.t[2] = a_t.translate.z;
            x.s    = a_t.scale;
            return x;
        }
        M::Xf RestXf(int a_c) {
            M::Xf x;
            for (int i = 0; i < 9; ++i) x.R[i] = BreastRest::kRest[a_c].r[i];
            for (int i = 0; i < 3; ++i) x.t[i] = BreastRest::kRest[a_c].t[i];
            return x;
        }
        void NiOf(const M::Xf& a_x, RE::NiTransform& a_t) {
            for (int i = 0; i < 3; ++i)
                for (int j = 0; j < 3; ++j) a_t.rotate.entry[i][j] = static_cast<float>(a_x.R[3 * i + j]);
            a_t.translate = RE::NiPoint3(static_cast<float>(a_x.t[0]), static_cast<float>(a_x.t[1]), static_cast<float>(a_x.t[2]));
            a_t.scale     = static_cast<float>(a_x.s);
        }
        M::Xf XfAt(const std::uint8_t* a_boneData, int a_i) {
            float v[13];
            std::memcpy(v, a_boneData + static_cast<std::size_t>(a_i) * 0x70, 52);
            return M::XfFrom13(v);
        }
        void Apply(const M::Xf& a_x, const double a_p[3], double a_out[3]) {
            for (int i = 0; i < 3; ++i) a_out[i] = a_x.s * (a_x.R[3 * i] * a_p[0] + a_x.R[3 * i + 1] * a_p[1] + a_x.R[3 * i + 2] * a_p[2]) + a_x.t[i];
        }

        enum : std::uint8_t { kBody = 1, kSkel = 2 };
        struct Rec {
            std::uint8_t  kind{ 0 }, result{ 0 }, onMain{ 0 }, level{ 0 };
            std::uint32_t tid{ 0 };
            std::uint64_t seq{ 0 };
            char          path[200]{}, shape[64]{}, why[200]{};
            int           n{ 0 }, stride{ 0 }, uvOff{ 0 }, skinOff{ 0 }, nb{ 0 }, nbNew{ 0 }, nparts{ 0 }, listBefore{ 0 }, listAfter{ 0 }, spine2{ -1 }, shapes{ 0 };
            int           vbMade{ 0 }, rdPresent{ 0 }, bmNull{ 0 }, sampleN{ 0 }, followOk{ 0 }, chainFound{ 0 };
            std::uint32_t vbWidth{ 0 }, vbUsage{ 0 }, vbCpu{ 0 }, numM{ 0 }, numR{ 0 }, alloc{ 0 }, rcSd{ 0 }, rcSi{ 0 }, rcSp{ 0 }, rcVb{ 0 }, leak{ 0 };
            std::uint64_t desc{ 0 }, sumBefore{ 0 }, sumAfter{ 0 }, sampleSum{ 0 };
            float         rootT[3]{}, rootS{ 1.f }, rootRotOff{ 0.f };
            M::Stats      st{};
            double        ms{ 0.0 };
            const void*   sd{ nullptr };
            const void*   sp{ nullptr };
            const void*   sdPart{ nullptr };
            const void*   devFwd{ nullptr };
            const void*   devOld{ nullptr };
            const void*   vbOld{ nullptr };
            const void*   vbNew{ nullptr };
            int           skRests{ 0 }, skAdded{ 0 };
            float         skN[2][3]{};
            std::uint32_t skFlags{ 0 };

            std::uint8_t  btOn{ 0 }, btResult{ 0 };
            char          btWhy[200]{};
            int           btAdded{ 0 }, btBase{ 0 }, btSampleN{ 0 }, btPatchOk{ 0 };
            float         btRest0[2][3]{};
            std::uint32_t btFlags{ 0 };
            std::uint64_t btSampleSum{ 0 };
            M::ButtStats  bst{};

            std::uint8_t  lyOn{ 0 }, lyResult{ 0 };
            char          lyWhy[160]{};
            int           lyAdded{ 0 };
            float         lyRest0[2][3]{};
            M::BreastBStats lst{};

            std::uint8_t  allOn{ 0 }, famOn{ 0 }, famOk{ 0 }, groupsOn{ 0 }, gt{ 0 }, pelButt{ 0 };
            char          famWhy[160]{};
            std::int64_t  qpc{ 0 };
            double        msCompute{ 0.0 }, msWrite{ 0.0 };
            int           groups{ 0 }, gBefore[kGroupsSaid]{}, gAfter[kGroupsSaid]{}, gShared{ 0 };
            int           slSoft{ 0 }, slReused{ 0 }, slAppended{ 0 }, slTotal{ 0 }, slLeftBones{ 0 }, slLeftPts{ 0 }, rawCopies{ 0 }, vbSwapped{ 0 };

            std::uint8_t                          goAll{ 0 };

            int                                   btAncN{ 0 }, btAncOf{ 0 }, btZoneN{ 0 }, btZoneOf{ 0 };
            float                                 btAncGapMax{ 0.f };

            M::WeightNorm                         wn{};
            RE::NiSkinInstance*                   hSi{ nullptr };
            RE::NiSkinData*                       hSd{ nullptr };
            RE::NiSkinPartition*                  hSp{ nullptr };
            int                                   hNb{ 0 };
            std::chrono::steady_clock::time_point hT0{};

            std::uint8_t                          lpSkOn{ 0 }, lpSkResult{ 0 };
            char                                  lpSkWhy[120]{};
            int                                   lpSkAdded{ 0 };
            float                                 lpSkRest0[3]{};
            char                                  lpTopo[8]{};
            int                                   lpHead{ -1 }, lpUvBad{ 0 }, lpCand{ 0 }, lpType{ 0 };
            LM::LipStats                          lps{};

            int                                   lpCheek{ 0 }, lpCheekList{ 0 };
            LM::CheekStats                        lcs{};

            std::uint8_t                          orOn{ 0 }, orSkResult{ 0 }, orResult{ 0 };
            char                                  orSkWhy[120]{}, orWhy[200]{}, orTag[8]{};
            int                                   orSkAdded{ 0 }, orBase{ 0 }, orRows{ 0 }, orWritten{ 0 }, orMismatch{ 0 }, orEditedBefore{ 0 }, orFirstBad{ -1 }, orListAfter{ 0 }, orVar{ -1 };
            int                                   orPer[POS::kOuter]{};
            float                                 orSkRest0[3]{};

            struct TubeRec {
                std::uint8_t result{ 0 };
                char         shape[24]{}, kind[32]{}, why[200]{};
                int          rows{ 0 }, written{ 0 }, mismatch{ 0 }, firstBad{ -1 }, edge{ 0 }, sewn{ 0 }, inner{ 0 }, bad{ 0 }, nbBefore{ 0 }, nbAfter{ 0 }, np{ 0 }, groups{ 0 },
                             listAfter{ 0 }, made{ 0 }, reused{ 0 };
                int          per[POS::kBones]{};
                double       ms{ 0.0 };
                int          close{ 0 }, closeMax{ 0 };
            };
            std::uint8_t                          tbOn{ 0 };
            int                                   tbN{ 0 };
            TubeRec                               tb[4]{};

            int                                   orClose{ 0 }, orCloseMax{ 0 }, lpRepeat{ 0 };
            std::uint8_t                          lpMesh{ 0 };
            float                                 lpUvMax{ 0.f };
            std::uint8_t                          stored{ 0 };
            std::uint8_t                          lpLe{ 0 }, lpLeN{ 0 };

            std::uint8_t                          gpAnim{ 0 };
            int                                   gpShapes{ 0 }, gpDrawn{ 0 }, gpHidden{ 0 }, gpLeft{ 0 }, gpTwins{ 0 }, gpRoots{ 0 }, gpSpine{ 0 }, gpMade{ 0 }, gpBinds{ 0 }, gpOut{ 0 }, gpStay{ 0 };
            float                                 gpGap{ 0.f };
            char                                  gpLeft1[64]{};
            std::uint8_t                          gpWhole{ 0 };

            std::uint8_t                          gbBreast{ 0 };
            int                                   gbAdded{ 0 }, gbThere{ 0 }, gbLost{ 0 };
        };
        constexpr std::uint8_t kHead = 3;
        constexpr std::uint8_t kPiece = 4;
        constexpr std::uint8_t kGtNode = 5;
        constexpr int              kRing = 64;
        SRWLOCK                    g_qLock = SRWLOCK_INIT;
        Rec                        g_q[kRing];
        int                        g_qHead = 0, g_qCount = 0;
        std::atomic<std::uint64_t> g_seq{ 0 }, g_qDropped{ 0 }, g_calls{ 0 }, g_bodyMatch{ 0 }, g_skelMatch{ 0 };
        std::atomic<std::uint64_t> g_bodyOnMain{ 0 };
        std::atomic<int>           g_qPending{ 0 };
        void Queue(const Rec& a_r) {
            ::AcquireSRWLockExclusive(&g_qLock);
            if (g_qCount < kRing) {
                g_q[(g_qHead + g_qCount) % kRing] = a_r;
                ++g_qCount;
            } else
                g_qDropped.fetch_add(1, std::memory_order_relaxed);
            ::ReleaseSRWLockExclusive(&g_qLock);
            g_qPending.store(1, std::memory_order_relaxed);
        }

        struct FileRec {
            bool          used{ false };
            char          path[200]{};
            const void*   sd{ nullptr };
            int           nb{ 0 }, n{ 0 }, stride{ 0 }, skinOff{ 0 };
            int           sample[kSamples]{};
            std::uint8_t  newRec[kSamples][12]{}, oldRec[kSamples][12]{};
            int           nSample{ 0 };
            std::uint64_t sampleSum{ 0 };
            bool          followOk[kBrMax]{};
            M::Xf         follow[kBrMax]{};
            int           chainIdx[2][3]{ { -1, -1, -1 }, { -1, -1, -1 } };
            std::uint64_t seq{ 0 };

            bool          hasButt{ false };
            int           btBase{ 0 };
            int           nBr{ M::kBones };
            int           btSample[kButtSamples]{};
            std::uint8_t  btNewRec[kButtSamples][12]{}, btOldRec[kButtSamples][12]{};
            int           btNSample{ 0 };
            float         btShare[M::kButtBones]{};
            float         btPatch[M::kButtBones][3]{};

            std::vector<const void*> sds;

            bool          slotted{ false }, gt{ false };
            std::int16_t  slot[M::kPpbMax]{};
            int           nTot{ 0 };

            std::shared_ptr<const M::ButtAnchorSet> btAnc;
            int           nOrf{ 0 };
            int           orfVar{ -1 };
        };
        int SlotBr(const FileRec& f, int k) { return f.slotted ? f.slot[k] : f.nb + k; }
        int SlotBt(const FileRec& f, int k) { return f.slotted ? f.slot[f.nBr + k] : f.btBase + k; }
        int Total(const FileRec& f) { return f.slotted ? f.nTot : f.nb + f.nBr + (f.hasButt ? M::kButtBones : 0) + f.nOrf; }

        SRWLOCK                               g_fLock = SRWLOCK_INIT;
        std::vector<std::unique_ptr<FileRec>> g_files;
        std::uint64_t                         g_fReReads = 0, g_fSds = 0;
        std::uint64_t                         g_fLookAlike = 0;

        void FillAnchors(FileRec& a_fr, Rec& a_r, const M::Target& a_t, const float a_xf[2][13]) {
            a_fr.btAnc.reset();
            if (!g_bmap.v5) return;
            auto set = std::make_shared<M::ButtAnchorSet>();
            if (M::ButtAnchors(g_bmap, a_t, *set)) return;
            std::memcpy(set->xf, a_xf, sizeof set->xf);
            const M::Xf S[2] = { M::XfFrom13(a_xf[0]), M::XfFrom13(a_xf[1]) };
            if (!M::XfFinite(S[0]) || !M::XfFinite(S[1])) return;
            a_r.btAncOf = M::kButtBones;
            for (int k = 0; k < M::kButtBones; ++k) {
                if (!set->ok[k]) continue;
                const M::Xf& X = S[g_bmap.bones[k].side];
                const double p[3] = { set->p[k][0], set->p[k][1], set->p[k][2] };
                double       q[3], n[3];
                Apply(X, p, q);
                for (int i = 0; i < 3; ++i) n[i] = X.R[3 * i] * set->n[k][0] + X.R[3 * i + 1] * set->n[k][1] + X.R[3 * i + 2] * set->n[k][2];
                const double nl = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
                if (!(nl > 1e-9) || !std::isfinite(q[0] + q[1] + q[2])) { set->ok[k] = false; continue; }
                for (int i = 0; i < 3; ++i) { set->p[k][i] = static_cast<float>(q[i]); set->n[k][i] = static_cast<float>(n[i] / nl); }
                ++a_r.btAncN;
                a_r.btAncGapMax = (std::max)(a_r.btAncGapMax, set->gapUv[k]);
            }
            a_r.btZoneOf = set->nZone;
            for (int q = 0; q < set->nZone; ++q) {
                if (!set->zOk[q]) continue;
                const M::Xf& X = S[g_bmap.zones[static_cast<std::size_t>(q)].side];
                const double p[3] = { set->z[q][0], set->z[q][1], set->z[q][2] };
                double       w[3];
                Apply(X, p, w);
                for (int i = 0; i < 3; ++i) set->z[q][i] = static_cast<float>(w[i]);
                ++a_r.btZoneN;
            }
            a_fr.btAnc = std::move(set);
        }
        bool SameContent(const FileRec& a, const FileRec& b) {
            const auto eq = [](const void* x, const void* y, std::size_t n) { return std::memcmp(x, y, n) == 0; };
            return std::strcmp(a.path, b.path) == 0 && a.nb == b.nb && a.n == b.n && a.stride == b.stride && a.skinOff == b.skinOff && a.nBr == b.nBr &&
                   a.nSample == b.nSample && a.sampleSum == b.sampleSum && eq(a.sample, b.sample, sizeof a.sample) && eq(a.newRec, b.newRec, sizeof a.newRec) &&
                   eq(a.oldRec, b.oldRec, sizeof a.oldRec) && eq(a.followOk, b.followOk, sizeof a.followOk) && eq(a.follow, b.follow, sizeof a.follow) &&
                   eq(a.chainIdx, b.chainIdx, sizeof a.chainIdx) && a.hasButt == b.hasButt && a.btBase == b.btBase && a.btNSample == b.btNSample &&
                   eq(a.btSample, b.btSample, sizeof a.btSample) && eq(a.btNewRec, b.btNewRec, sizeof a.btNewRec) && eq(a.btOldRec, b.btOldRec, sizeof a.btOldRec) &&
                   eq(a.btShare, b.btShare, sizeof a.btShare) && eq(a.btPatch, b.btPatch, sizeof a.btPatch) &&
                   a.slotted == b.slotted && a.gt == b.gt && a.nTot == b.nTot && eq(a.slot, b.slot, sizeof a.slot) &&
                   (a.btAnc == b.btAnc || (a.btAnc && b.btAnc && eq(a.btAnc.get(), b.btAnc.get(), sizeof(M::ButtAnchorSet)))) &&
                   a.nOrf == b.nOrf && a.orfVar == b.orfVar;
        }

        void FileAddLocked(const FileRec& a_fr) {
            for (auto& r : g_files)
                if (SameContent(*r, a_fr)) {
                    r->sds.push_back(a_fr.sd);
                    ++g_fReReads;
                    ++g_fSds;
                    return;
                }
            auto n = std::make_unique<FileRec>(a_fr);
            n->sds.assign(1, a_fr.sd);
            g_files.push_back(std::move(n));
            ++g_fSds;
        }

        int FileFindSd(const void* a_sd) {
            if (!a_sd) return -1;
            for (std::size_t i = 0; i < g_files.size(); ++i)
                for (const void* p : g_files[i]->sds)
                    if (p == a_sd) return static_cast<int>(i);
            return -1;
        }

        bool ContentMatch(const FileRec& a_fr, int a_bones, const char* a_lastName, const std::uint8_t* a_raw, bool a_rawOk) {
            if (a_bones != Total(a_fr)) return false;
            if (!a_lastName || std::strncmp(a_lastName, "PPB_", 4) != 0) return false;
            if (!a_raw || !a_rawOk) return false;
            for (int i = 0; i < a_fr.nSample; ++i)
                if (std::memcmp(a_raw + static_cast<std::size_t>(a_fr.sample[i]) * a_fr.stride + a_fr.skinOff, a_fr.newRec[i], 12) != 0) return false;
            if (a_fr.hasButt)
                for (int i = 0; i < a_fr.btNSample; ++i)
                    if (std::memcmp(a_raw + static_cast<std::size_t>(a_fr.btSample[i]) * a_fr.stride + a_fr.skinOff, a_fr.btNewRec[i], 12) != 0) return false;
            return true;
        }

        bool Allowed(const char* a_lower) {
            const std::size_t ln = std::strlen(a_lower);
            for (const auto& t : g_allow) {
                if (t.size() > ln) continue;
                const char* tail = a_lower + (ln - t.size());
                if (std::memcmp(tail, t.data(), t.size()) != 0) continue;
                if (tail == a_lower || tail[-1] == '/') return true;
            }
            return false;
        }

        bool SkeletonName(const char* a_lower) {
            const char* base = std::strrchr(a_lower, '/');
            base = base ? base + 1 : a_lower;
            if (std::strncmp(base, "skeleton", 8) != 0 || !std::strstr(base, "female") || !std::strstr(base, ".nif")) return false;
            for (const char* bad : { "child", "kid", "1stperson", "firstperson", "teen" }) {
                if (std::strstr(a_lower, bad)) return false;
            }
            return true;
        }

        template <class F>
        void WalkRaw(RE::NiAVObject* a_o, int a_depth, int& a_budget, F&& a_fn) {
            if (!a_o || a_depth > 64 || --a_budget < 0) return;
            if (!a_fn(a_o)) return;
            if (auto* nd = a_o->AsNode()) {
                auto& ch = nd->GetChildren();
                for (std::uint32_t i = 0; i < ch.size(); ++i) WalkRaw(ch[i].get(), a_depth + 1, a_budget, a_fn);
            }
        }

        const char* SkinHeld(const RE::NiSkinInstance* a_si, const RE::NiSkinData* a_sd, const RE::NiSkinPartition* a_sp) {
            if (a_sd->GetRefCount() != 1) return "somebody wears this very copy (its skin data has another holder) - nothing swapped";
            if (a_si->GetRefCount() != 1) return "somebody else holds its skin instance - nothing swapped";
            if (a_sp->GetRefCount() != (a_sd->skinPartition.get() == a_sp ? 2u : 1u)) return "somebody else holds its skin groups - nothing swapped";
            return nullptr;
        }

        const char* StoreHeld(RE::NiNode* a_root, char* a_who, std::size_t a_cap) {
            if (a_root->parent) return "the stored copy itself hangs in a scene";
            const char* why    = nullptr;
            int         budget = 4096;
            WalkRaw(a_root, 0, budget, [&](RE::NiAVObject* o) {
                auto* g = o->AsGeometry();
                if (!g) return true;
                auto* si = g->GetGeometryRuntimeData().skinInstance.get();
                auto* sd = si ? si->skinData.get() : nullptr;
                auto* sp = si ? si->skinPartition.get() : nullptr;
                if (why || !sd || !sp) return false;
                why = SkinHeld(si, sd, sp);
                if (why || !a_who[0])
                    std::snprintf(a_who, a_cap, "'%s': skin data %u, instance %u, groups %u holder(s)%s", g->name.c_str() ? g->name.c_str() : "?", static_cast<unsigned>(sd->GetRefCount()),
                                  static_cast<unsigned>(si->GetRefCount()), static_cast<unsigned>(sp->GetRefCount()), sd->skinPartition.get() == sp ? " (the data names the groups too)" : "");
                return false;
            });
            return why;
        }
        bool StoreWritten(RE::NiNode* a_root) {
            bool yes    = false;
            int  budget = 4096;
            WalkRaw(a_root, 0, budget, [&](RE::NiAVObject* o) {
                auto* g = o->AsGeometry();
                if (!g) return true;
                auto* si = g->GetGeometryRuntimeData().skinInstance.get();
                if (yes || !si || !si->skinData.get()) return false;
                ::AcquireSRWLockShared(&g_fLock);
                yes = FileFindSd(si->skinData.get()) >= 0;
                ::ReleaseSRWLockShared(&g_fLock);
                return false;
            });
            return yes;
        }

        void SkeletonImpl(RE::NiNode* a_root, Rec& r) {
            RE::NiNode*     pre[2]{};
            int             preN[2]{};
            bool            already = false;
            int             budget  = 20000;
            WalkRaw(a_root, 0, budget, [&](RE::NiAVObject* o) {
                const char* nm = o->name.c_str();
                if (!nm) return true;
                if (std::strncmp(nm, "PPB_Br", 6) == 0) already = true;
                for (int s = 0; s < 2; ++s)
                    if (NameIs(nm, kPre[s])) { pre[s] = o->AsNode(); ++preN[s]; }
                return true;
            });
            if (budget < 0) { Copy(r.why, sizeof r.why, "the tree has more than 20,000 nodes"); return; }
            if (already) { Copy(r.why, sizeof r.why, "it already holds PPB_Br* nodes"); return; }
            for (int s = 0; s < 2; ++s)
                if (preN[s] != 1 || !pre[s]) { std::snprintf(r.why, sizeof r.why, "'%s' found %d times (1 needed)", kPre[s], preN[s]); return; }
            M::Xf rest[M::kBones];
            for (int k = 0; k < M::kBones; ++k) {
                const int c = BreastRest::IndexOf(g_map.bones[k].ppb);
                if (c < 0) { std::snprintf(r.why, sizeof r.why, "PPB's rest table has no bone '%s'", g_map.bones[k].ppb); return; }
                rest[k] = RestXf(c);
                ++r.skRests;
            }
            for (int s = 0; s < 2; ++s)
                for (int k = 0; k < M::kBones; ++k)
                    if (g_map.bones[k].side == s && g_map.bones[k].ring == 3)
                        for (int q = 0; q < 3; ++q) r.skN[s][q] = static_cast<float>(rest[k].t[q]);
            r.skFlags = pre[0]->GetFlags().underlying();
            if (r.level < 2) { r.result = 1; return; }

            RE::NiNode* made[M::kBones + 2]{};
            int         nMade = 0;
            bool        ok    = true;
            for (int i = 0; i < M::kBones + 2 && ok; ++i) {
                RE::NiNode* nd = RE::NiNode::Create(0);
                if (!nd) { ok = false; break; }
                nd->IncRefCount();
                made[nMade++] = nd;
            }
            if (!ok) {
                for (int i = 0; i < nMade; ++i) made[i]->DecRefCount();
                Copy(r.why, sizeof r.why, "a node could not be made (NiNode::Create returned null) - nothing attached");
                return;
            }
            for (int s = 0; s < 2; ++s) {
                RE::NiNode* anc = made[M::kBones + s];
                anc->name       = RE::BSFixedString(kAnchor[s]);
                NiOf(M::Xf{}, anc->local);
                anc->world      = pre[s]->world;
                anc->GetFlags() = pre[s]->GetFlags();
            }
            for (int k = 0; k < M::kBones; ++k) {
                RE::NiNode* nd  = made[k];
                const int   s   = g_map.bones[k].side;
                nd->name        = RE::BSFixedString(g_map.bones[k].ppb);
                NiOf(rest[k], nd->local);
                NiOf(M::Compose(XfOf(pre[s]->world), rest[k]), nd->world);
                nd->GetFlags() = pre[s]->GetFlags();
            }
            for (int k = 0; k < M::kBones; ++k) made[M::kBones + g_map.bones[k].side]->AttachChild(made[k], true);
            for (int s = 0; s < 2; ++s) pre[s]->AttachChild(made[M::kBones + s], true);
            for (int i = 0; i < nMade; ++i) made[i]->DecRefCount();
            r.skAdded = nMade;
            r.result  = 2;
        }
        bool SkeletonSeh(RE::NiNode* a_root, Rec* a_r) {
            __try {
                SkeletonImpl(a_root, *a_r);
                return true;
            } __except (PpbDecal::NameSehFilter(GetExceptionCode())) {
                return false;
            }
        }

        void SkeletonLayoutImpl(RE::NiNode* a_root, Rec& r) {
            for (int s = 0; s < 2; ++s)
                for (int q = 0; q < 3; ++q) r.lyRest0[s][q] = g_lmap.bones[s * M::kBreastBSide + 4].rest[q];
            if (r.level < 2) { r.lyResult = 1; return; }
            RE::NiNode* anc[2]{};
            int         ancN[2]{};
            bool        already = false;
            int         budget  = 20000;
            WalkRaw(a_root, 0, budget, [&](RE::NiAVObject* o) {
                const char* nm = o->name.c_str();
                if (!nm) return true;
                for (int s = 0; s < 2; ++s)
                    if (NameIs(nm, kAnchor[s])) { anc[s] = o->AsNode(); ++ancN[s]; }
                if (std::strncmp(nm, "PPB_Br", 6) == 0)
                    for (int k = 0; k < M::kBreastBBones; ++k)
                        if (g_lmap.bones[k].ring != M::kBRingN && std::strcmp(nm, g_lmap.bones[k].name) == 0) already = true;
                return true;
            });
            if (budget < 0) { Copy(r.lyWhy, sizeof r.lyWhy, "the tree has more than 20,000 nodes"); return; }
            if (already) { Copy(r.lyWhy, sizeof r.lyWhy, "it already holds PPB's layout-B nodes"); return; }
            for (int s = 0; s < 2; ++s)
                if (ancN[s] != 1 || !anc[s]) { std::snprintf(r.lyWhy, sizeof r.lyWhy, "'%s' found %d times (1 needed)", kAnchor[s], ancN[s]); return; }
            constexpr int kNew = M::kBreastBBones - 2;
            RE::NiNode*   made[kNew]{};
            int           mk[kNew]{};
            int           nMade = 0, want = 0;
            bool          ok = true;
            for (int k = 0; k < M::kBreastBBones && ok; ++k) {
                if (g_lmap.bones[k].ring == M::kBRingN) continue;
                mk[want++]     = k;
                RE::NiNode* nd = RE::NiNode::Create(0);
                if (!nd) { ok = false; break; }
                nd->IncRefCount();
                made[nMade++] = nd;
            }
            if (!ok || nMade != kNew) {
                for (int i = 0; i < nMade; ++i) made[i]->DecRefCount();
                Copy(r.lyWhy, sizeof r.lyWhy, "a node could not be made (NiNode::Create returned null) - nothing attached");
                return;
            }
            for (int i = 0; i < kNew; ++i) {
                const auto& b = g_lmap.bones[mk[i]];
                M::Xf       x;
                for (int q = 0; q < 3; ++q) x.t[q] = b.rest[q];
                made[i]->name = RE::BSFixedString(b.name);
                NiOf(x, made[i]->local);
                NiOf(M::Compose(XfOf(anc[b.side]->world), x), made[i]->world);
                made[i]->GetFlags() = anc[b.side]->GetFlags();
            }
            for (int i = 0; i < kNew; ++i) anc[g_lmap.bones[mk[i]].side]->AttachChild(made[i], true);
            for (int i = 0; i < kNew; ++i) made[i]->DecRefCount();
            r.lyAdded  = kNew;
            r.lyResult = 2;
        }
        bool SkeletonLayoutSeh(RE::NiNode* a_root, Rec* a_r) {
            __try {
                SkeletonLayoutImpl(a_root, *a_r);
                return true;
            } __except (PpbDecal::NameSehFilter(GetExceptionCode())) {
                return false;
            }
        }

        void SkeletonButtImpl(RE::NiNode* a_root, Rec& r) {
            RE::NiNode*     pre[2]{};
            RE::NiAVObject* butt[2]{};
            int             preN[2]{}, buttN[2]{};
            bool            already = false;
            int             budget  = 20000;
            WalkRaw(a_root, 0, budget, [&](RE::NiAVObject* o) {
                const char* nm = o->name.c_str();
                if (!nm) return true;
                if (std::strncmp(nm, "PPB_Bt", 6) == 0) already = true;
                for (int s = 0; s < 2; ++s) {
                    if (NameIs(nm, kPreButt[s])) { pre[s] = o->AsNode(); ++preN[s]; }
                    if (NameIs(nm, kButtBone[s])) { butt[s] = o; ++buttN[s]; }
                }
                return true;
            });
            if (budget < 0) { Copy(r.btWhy, sizeof r.btWhy, "the tree has more than 20,000 nodes"); return; }
            if (already) { Copy(r.btWhy, sizeof r.btWhy, "it already holds PPB_Bt* nodes"); return; }
            for (int s = 0; s < 2; ++s) {
                if (preN[s] != 1 || !pre[s]) { std::snprintf(r.btWhy, sizeof r.btWhy, "'%s' found %d times (1 needed)", kPreButt[s], preN[s]); return; }
                if (buttN[s] != 1 || !butt[s] || butt[s]->parent != pre[s]) {
                    std::snprintf(r.btWhy, sizeof r.btWhy, "'%s' is not ONE child of '%s' (found %d)", kButtBone[s], kPreButt[s], buttN[s]);
                    return;
                }
            }
            for (int s = 0; s < 2; ++s)
                for (int q = 0; q < 3; ++q) r.btRest0[s][q] = g_bmap.bones[g_bmap.byRow[s][0]].rest[q];
            r.btFlags = butt[1]->GetFlags().underlying();
            if (r.level < 2) { r.btResult = 1; return; }
            RE::NiNode* made[M::kButtBones + 2]{};
            int         nMade = 0;
            bool        ok    = true;
            for (int i = 0; i < M::kButtBones + 2 && ok; ++i) {
                RE::NiNode* nd = RE::NiNode::Create(0);
                if (!nd) { ok = false; break; }
                nd->IncRefCount();
                made[nMade++] = nd;
            }
            if (!ok) {
                for (int i = 0; i < nMade; ++i) made[i]->DecRefCount();
                Copy(r.btWhy, sizeof r.btWhy, "a node could not be made (NiNode::Create returned null) - nothing attached");
                return;
            }
            for (int s = 0; s < 2; ++s) {
                RE::NiNode* anc = made[M::kButtBones + s];
                anc->name       = RE::BSFixedString(kAnchorB[s]);
                NiOf(M::Xf{}, anc->local);
                anc->world      = pre[s]->world;
                anc->GetFlags() = pre[s]->GetFlags();
            }
            for (int k = 0; k < M::kButtBones; ++k) {
                RE::NiNode*  nd = made[k];
                const int    s  = g_bmap.bones[k].side;
                M::Xf        x;
                for (int q = 0; q < 3; ++q) x.t[q] = g_bmap.bones[k].rest[q];
                nd->name = RE::BSFixedString(g_bmap.bones[k].name);
                NiOf(x, nd->local);
                NiOf(M::Compose(XfOf(pre[s]->world), x), nd->world);
                nd->GetFlags() = butt[s]->GetFlags();
            }
            for (int k = 0; k < M::kButtBones; ++k) made[M::kButtBones + g_bmap.bones[k].side]->AttachChild(made[k], true);
            for (int s = 0; s < 2; ++s) pre[s]->AttachChild(made[M::kButtBones + s], true);
            for (int i = 0; i < nMade; ++i) made[i]->DecRefCount();
            r.btAdded  = nMade;
            r.btResult = 2;
        }
        bool SkeletonButtSeh(RE::NiNode* a_root, Rec* a_r) {
            __try {
                SkeletonButtImpl(a_root, *a_r);
                return true;
            } __except (PpbDecal::NameSehFilter(GetExceptionCode())) {
                return false;
            }
        }

        constexpr const char* kHeadNode = "NPC Head [Head]";
        void SkeletonLipsImpl(RE::NiNode* a_root, Rec& r) {
            RE::NiNode* head    = nullptr;
            int         headN   = 0;
            bool        already = false;
            int         budget  = 20000;
            WalkRaw(a_root, 0, budget, [&](RE::NiAVObject* o) {
                const char* nm = o->name.c_str();
                if (!nm) return true;
                if (std::strncmp(nm, "PPB_Lip", 7) == 0) already = true;
                if (NameIs(nm, kHeadNode)) { head = o->AsNode(); ++headN; }
                return true;
            });
            if (budget < 0) { Copy(r.lpSkWhy, sizeof r.lpSkWhy, "the tree has more than 20,000 nodes"); return; }
            if (already) { Copy(r.lpSkWhy, sizeof r.lpSkWhy, "it already holds PPB_Lip* nodes"); return; }
            if (headN != 1 || !head) { std::snprintf(r.lpSkWhy, sizeof r.lpSkWhy, "'%s' found %d times as a node (1 needed)", kHeadNode, headN); return; }
            for (int q = 0; q < 3; ++q) r.lpSkRest0[q] = LM::Rest(0)[q];
            if (r.level < 2) { r.lpSkResult = 1; return; }

            const int   nAdd = LM::kLipBones + (LM::g_lipCheek ? LM::kCheekBones : 0);
            RE::NiNode* made[LM::kLipBones + LM::kCheekBones]{};
            int         nMade = 0;
            for (int k = 0; k < nAdd; ++k) {
                RE::NiNode* nd = RE::NiNode::Create(0);
                if (!nd) break;
                nd->IncRefCount();
                made[nMade++] = nd;
            }
            if (nMade != nAdd) {
                for (int i = 0; i < nMade; ++i) made[i]->DecRefCount();
                Copy(r.lpSkWhy, sizeof r.lpSkWhy, "a node could not be made (NiNode::Create returned null) - nothing attached");
                return;
            }
            for (int k = 0; k < nAdd; ++k) {
                M::Xf x;
                if (k < LM::kLipBones)
                    for (int q = 0; q < 3; ++q) x.t[q] = LM::Rest(k)[q];
                else {
                    float cr[3];
                    LM::CheekRest(k - LM::kLipBones, cr);
                    for (int q = 0; q < 3; ++q) x.t[q] = cr[q];
                }
                made[k]->name = RE::BSFixedString(k < LM::kLipBones ? LM::Tables::kName[k] : LM::kCheekName[k - LM::kLipBones]);
                NiOf(x, made[k]->local);
                NiOf(M::Compose(XfOf(head->world), x), made[k]->world);
                made[k]->GetFlags() = head->GetFlags();
            }
            for (int k = 0; k < nAdd; ++k) head->AttachChild(made[k], true);
            for (int k = 0; k < nAdd; ++k) made[k]->DecRefCount();
            r.lpSkAdded  = nAdd;
            r.lpSkResult = 2;
        }
        bool SkeletonLipsSeh(RE::NiNode* a_root, Rec* a_r) {
            __try {
                SkeletonLipsImpl(a_root, *a_r);
                return true;
            } __except (PpbDecal::NameSehFilter(GetExceptionCode())) {
                return false;
            }
        }

        void SkeletonPelvisImpl(RE::NiNode* a_root, Rec& r) {
            RE::NiNode* pel     = nullptr;
            int         pelN    = 0;
            bool        already = false;
            int         budget  = 20000;
            WalkRaw(a_root, 0, budget, [&](RE::NiAVObject* o) {
                const char* nm = o->name.c_str();
                if (!nm) return true;
                if (std::strncmp(nm, "PPB_Vg", 6) == 0 || std::strncmp(nm, "PPB_An", 6) == 0) already = true;
                if (NameIs(nm, kPelvisBone)) { pel = o->AsNode(); ++pelN; }
                return true;
            });
            if (budget < 0) { Copy(r.orSkWhy, sizeof r.orSkWhy, "the tree has more than 20,000 nodes"); return; }
            if (already) { Copy(r.orSkWhy, sizeof r.orSkWhy, "it already holds PPB_Vg* / PPB_An* nodes"); return; }
            if (pelN != 1 || !pel) { std::snprintf(r.orSkWhy, sizeof r.orSkWhy, "'%s' found %d times as a node (1 needed)", kPelvisBone, pelN); return; }
            for (int q = 0; q < 3; ++q) r.orSkRest0[q] = g_omap.rest[0][q];
            if (r.level < 2) { r.orSkResult = 1; return; }

            const int   nb = g_omap.nBones;
            RE::NiNode* made[POS::kBones]{};
            int         nMade = 0;
            for (int k = 0; k < nb; ++k) {
                RE::NiNode* nd = RE::NiNode::Create(0);
                if (!nd) break;
                nd->IncRefCount();
                made[nMade++] = nd;
            }
            if (nMade != nb) {
                for (int i = 0; i < nMade; ++i) made[i]->DecRefCount();
                Copy(r.orSkWhy, sizeof r.orSkWhy, "a node could not be made (NiNode::Create returned null) - nothing attached");
                return;
            }
            for (int k = 0; k < nb; ++k) {
                M::Xf x;
                for (int q = 0; q < 3; ++q) x.t[q] = g_omap.rest[k][q];
                made[k]->name = RE::BSFixedString(g_omap.bone[k].c_str());
                NiOf(x, made[k]->local);
                NiOf(M::Compose(XfOf(pel->world), x), made[k]->world);
                made[k]->GetFlags() = pel->GetFlags();
            }
            for (int k = 0; k < nb; ++k) pel->AttachChild(made[k], true);
            for (int k = 0; k < nb; ++k) made[k]->DecRefCount();
            r.orSkAdded  = nb;
            r.orSkResult = 2;
        }
        bool SkeletonPelvisSeh(RE::NiNode* a_root, Rec* a_r) {
            __try {
                SkeletonPelvisImpl(a_root, *a_r);
                return true;
            } __except (PpbDecal::NameSehFilter(GetExceptionCode())) {
                return false;
            }
        }

        struct Alloc {
            void* scratch{ nullptr };
            void* edited{ nullptr };
            void* lost{ nullptr };
            void* boneData{ nullptr };
            void* bones{ nullptr };
            void* bwt{ nullptr };
            void* partBones{ nullptr };
            void* scratch2{ nullptr };
            void* scratch3{ nullptr };
            void* edited3{ nullptr };
            void* edited2{ nullptr };
            void* work2{ nullptr };

            void* cover{ nullptr };
            void* recs{ nullptr };
            void* lists{ nullptr };
            void* partArr{ nullptr };
            int   nPart{ 0 };
            void FreeAll() {
                if (partArr)
                    for (int p = 0; p < nPart; ++p)
                        if (static_cast<void**>(partArr)[p]) { RE::free(static_cast<void**>(partArr)[p]); static_cast<void**>(partArr)[p] = nullptr; }
                for (void** p : { &scratch, &edited, &lost, &boneData, &bones, &bwt, &partBones, &scratch2, &edited2, &work2, &cover, &recs, &lists, &partArr,
                                  &scratch3, &edited3 })
                    if (*p) { RE::free(*p); *p = nullptr; }
            }
        };
        bool BufferDescSeh(void* a_buf, D3D11_BUFFER_DESC* a_out, void** a_dev) {
            __try {
                auto* b = static_cast<::ID3D11Buffer*>(a_buf);
                b->GetDesc(a_out);
                ::ID3D11Device* d = nullptr;
                b->GetDevice(&d);
                *a_dev = d;
                if (d) d->Release();
                return true;
            } __except (PpbDecal::NameSehFilter(GetExceptionCode())) {
                return false;
            }
        }
        std::uint32_t ComRefSeh(void* a_unk) {
            __try {
                auto* u = static_cast<::IUnknown*>(a_unk);
                u->AddRef();
                return u->Release();
            } __except (PpbDecal::NameSehFilter(GetExceptionCode())) {
                return 0;
            }
        }
        bool CreateSeh(void* a_dev, const D3D11_BUFFER_DESC* a_desc, const void* a_data, void** a_out, long* a_hr) {
            __try {
                D3D11_SUBRESOURCE_DATA init{};
                init.pSysMem = a_data;
                ::ID3D11Buffer* nb = nullptr;
                *a_hr  = static_cast<::ID3D11Device*>(a_dev)->CreateBuffer(a_desc, &init, &nb);
                *a_out = nb;
                return *a_hr >= 0 && nb;
            } __except (PpbDecal::NameSehFilter(GetExceptionCode())) {
                return false;
            }
        }

        const char* OrfCombine(Rec& r, Alloc& a, const M::Target& a_t, const std::uint8_t* a_block, const std::uint8_t* a_edited, std::size_t a_bytes, int a_base,
                               const RE::NiSkinData* a_sd, float a_pel13[13]) {
            int pi = -1;
            for (int b = 0; b < a_t.nb && pi < 0; ++b)
                if (NameIs(a_t.names[b], kPelvisBone)) pi = b;
            if (pi < 0) return "her skin has no NPC Pelvis [Pelv] (the opening bones' bind)";
            const auto* bd = static_cast<const std::uint8_t*>(static_cast<const void*>(a_sd->boneData));
            if (!bd || !ExtentReadable(bd, static_cast<std::size_t>(a_t.nb) * 0x70)) return "her old bone data is not readable at 0x70 x n (NPC Pelvis' bind)";
            std::memcpy(a_pel13, bd + static_cast<std::size_t>(pi) * 0x70, 52);
            if (!M::XfFinite(M::XfFrom13(a_pel13))) return "her NPC Pelvis' bind is not a number";
            a.scratch3 = RE::malloc(a_bytes);
            a.edited3  = RE::malloc(static_cast<std::size_t>(a_t.n));
            if (!a.scratch3 || !a.edited3) return "allocation (the openings' work buffers)";
            std::memcpy(a.scratch3, a_block, a_bytes);
            std::memset(a.edited3, 0, static_cast<std::size_t>(a_t.n));
            POS::Stats st;
            const char* w = POS::Apply(g_omap, a_t, a_base, a_edited, static_cast<std::uint8_t*>(a.scratch3), static_cast<std::uint8_t*>(a.edited3), st, g_orfTol);
            r.orClose = st.close; r.orCloseMax = st.closeMax;
            r.orRows = st.rows; r.orWritten = st.written; r.orBase = a_base; r.orMismatch = st.mismatch; r.orEditedBefore = st.editedBefore; r.orFirstBad = st.firstBad;
            r.orVar  = st.variant;
            Copy(r.orTag, sizeof r.orTag, st.tag);
            for (int k = 0; k < POS::kOuter; ++k) r.orPer[k] = st.perBone[k];
            return w;
        }

        void BodyImpl(RE::NiNode* a_root, Rec& r) {
            const auto t0 = std::chrono::steady_clock::now();

            RE::BSTriShape* body   = nullptr;
            int             nBody  = 0;
            int             budget = 4096;
            WalkRaw(a_root, 0, budget, [&](RE::NiAVObject* o) {
                auto* g = o->AsGeometry();
                if (!g) return true;
                ++r.shapes;
                auto& gr = g->GetGeometryRuntimeData();
                auto* si = gr.skinInstance.get();
                if (!si || g->GetType().get() != RE::BSGeometry::Type::kTriShape || !gr.shaderProperty.get()) return false;
                auto* sd = si->skinData.get();
                if (!sd || !si->bones || sd->bones == 0 || sd->bones > 1024) return false;
                for (std::uint32_t b = 0; b < sd->bones; ++b)
                    if (si->bones[b] && NameIs(si->bones[b]->name.c_str(), kSpine2)) { body = static_cast<RE::BSTriShape*>(g); ++nBody; break; }
                return false;
            });
            if (nBody != 1 || !body) { std::snprintf(r.why, sizeof r.why, "%d drawn skinned shapes carry NPC Spine2 [Spn2] (exactly 1 needed)", nBody); return; }
            Copy(r.shape, sizeof r.shape, body->name.c_str());
            auto&                gr = body->GetGeometryRuntimeData();
            RE::NiSkinInstance*  si = gr.skinInstance.get();
            RE::NiSkinData*      sd = si->skinData.get();
            RE::NiSkinPartition* sp = si->skinPartition.get();
            r.sd = sd; r.sp = sp; r.sdPart = sd->skinPartition.get();
            r.rdPresent = gr.rendererData ? 1 : 0;
            r.rcSd = sd->GetRefCount(); r.rcSi = si->GetRefCount(); r.rcSp = sp ? sp->GetRefCount() : 0;
            const int nb = static_cast<int>(sd->bones);
            r.nb = nb;
            const int nBr = BrCount();
            r.lyOn  = g_layout ? 1 : 0;
            r.nbNew = nb + nBr;
            if (!sp) { Copy(r.why, sizeof r.why, "her skin has no partition"); return; }
            if (r.sdPart && r.sdPart != sp) { Copy(r.why, sizeof r.why, "her skin data names a DIFFERENT skin partition than her skin instance"); return; }
            if (r.rdPresent) { Copy(r.why, sizeof r.why, "her shape has its own renderer data (stage 1 handles the partition's copy only)"); return; }

            Rd(si, 0x3C, r.numM); Rd(si, 0x40, r.numR); Rd(si, 0x44, r.alloc);
            const void* bm = nullptr; const void* pbm = nullptr;
            Rd(si, 0x48, bm); Rd(si, 0x50, pbm);
            r.bmNull = (!bm && !pbm) ? 1 : 0;
            if (r.numM || r.numR || r.alloc || !r.bmNull) { Copy(r.why, sizeof r.why, "her skin's bone matrices already exist (it was drawn): too late to grow it"); return; }

            const RE::NiTransform& rp = sd->rootParentToSkin;
            r.rootT[0] = rp.translate.x; r.rootT[1] = rp.translate.y; r.rootT[2] = rp.translate.z; r.rootS = rp.scale;
            for (int i = 0; i < 3; ++i)
                for (int j = 0; j < 3; ++j) r.rootRotOff = (std::max)(r.rootRotOff, std::fabs(rp.rotate.entry[i][j] - (i == j ? 1.f : 0.f)));
            if (!(r.rootRotOff < 1e-4f) || !(std::fabs(r.rootS - 1.f) < 1e-4f) || !(std::fabs(r.rootT[0]) + std::fabs(r.rootT[1]) + std::fabs(r.rootT[2]) < 1e-3f)) {
                Copy(r.why, sizeof r.why, "her skin space is not the model space (rootParentToSkin is not the identity)"); return;
            }

            const char* names[256]{};
            if (nb + nBr > 255) { std::snprintf(r.why, sizeof r.why, g_layout ? "%d bones + 58 would pass 255 (a vertex names its bones with one byte)" : "%d bones + 50 would pass 255 (a vertex names its bones with one byte)", nb); return; }
            for (int b = 0; b < nb; ++b) {
                RE::NiAVObject* bn = si->bones[b];
                if (!bn || !bn->name.c_str()) { std::snprintf(r.why, sizeof r.why, "skin bone %d has no node / no name", b); return; }
                names[b] = bn->name.c_str();
                if (NameIs(names[b], kSpine2)) r.spine2 = b;
            }
            if (nb + nBr > kBleOver && !g_ble) { std::snprintf(r.why, sizeof r.why, "%d bones on one shape need Bone Limit Extender (skyrimbonelimitfix.dll) - not loaded", nb + nBr); return; }

            r.nparts = static_cast<int>(sp->numPartitions);

            if (All() >= 2 && (sp->numPartitions != 1 || HasSoftBone(names, nb))) {
                r.goAll = 1;
                r.hSi   = si;
                r.hSd   = sd;
                r.hSp   = sp;
                r.hNb   = nb;
                r.hT0   = t0;
                return;
            }
            if (All() == 1 && sp->numPartitions != 1) { r.allOn = 1; std::snprintf(r.why, sizeof r.why, "her skin has %d groups - several groups: sbOwnSkinAll 2", r.nparts); return; }
            if (All() == 1 && HasSoftBone(names, nb)) { r.allOn = 1; Copy(r.why, sizeof r.why, "her skin is on GT's Soft_* lattice - GT: sbOwnSkinAll 2"); return; }
            if (sp->numPartitions != 1) { std::snprintf(r.why, sizeof r.why, "her skin has %d partitions (stage 1 = ONE partition, plan A)", r.nparts); return; }
            auto& part = sp->partitions[0];
            r.listBefore = part.numBones;
            r.listAfter  = part.numBones + nBr;
            if (r.listAfter > kPartitionProven) { std::snprintf(r.why, sizeof r.why, "her partition would list %d bones, proven up to %d", r.listAfter, kPartitionProven); return; }

            bool butt = g_butt;
            if (butt) {
                r.btOn = 1;
                if (nb + nBr + M::kButtBones > 255) {
                    std::snprintf(r.btWhy, sizeof r.btWhy, g_layout ? "%d bones + 58 + 38 would pass 255 (a vertex names its bones with one byte)" : "%d bones + 50 + 38 would pass 255 (a vertex names its bones with one byte)", nb);
                    butt = false;
                } else if (part.numBones + nBr + M::kButtBones > kPartitionProven) {
                    std::snprintf(r.btWhy, sizeof r.btWhy, "her partition would list %d bones, proven up to %d", part.numBones + nBr + M::kButtBones, kPartitionProven);
                    butt = false;
                } else if (nb + nBr + M::kButtBones > kBleOver && !g_ble) {
                    std::snprintf(r.btWhy, sizeof r.btWhy, "%d bones on one shape need Bone Limit Extender (skyrimbonelimitfix.dll) - not loaded", nb + nBr + M::kButtBones);
                    butt = false;
                }
            }
            auto* tri = part.buffData;
            if (!tri) { Copy(r.why, sizeof r.why, "her partition has no buffer data"); return; }
            std::memcpy(&r.desc, &part.vertexDesc, 8);
            std::uint64_t triDesc = 0;
            std::memcpy(&triDesc, reinterpret_cast<const std::uint8_t*>(tri) + 0x10, 8);
            r.stride  = static_cast<int>((r.desc & 0xF) * 4);
            r.uvOff   = static_cast<int>(((r.desc >> 8) & 0xF) * 4);
            r.skinOff = static_cast<int>(((r.desc >> 28) & 0xF) * 4);
            const std::uint32_t vflags = static_cast<std::uint32_t>((r.desc >> 44) & 0xFFF);
            r.n = static_cast<int>(sp->vertexCount);
            if (triDesc != r.desc) { Copy(r.why, sizeof r.why, "her partition's and its buffer's vertex descriptors differ"); return; }
            if (!(vflags & 0x2) || !(vflags & 0x40) || r.uvOff < 16 || r.skinOff < 16 || r.uvOff + 4 > r.stride || r.skinOff + 12 > r.stride) {
                std::snprintf(r.why, sizeof r.why, "her vertex layout is not full positions + UV + skin (desc 0x%016llX)", static_cast<unsigned long long>(r.desc)); return;
            }
            if (r.n < 500 || r.n > 65535 || part.vertices != r.n) { std::snprintf(r.why, sizeof r.why, "her point counts disagree (skin %d, partition %d)", r.n, part.vertices); return; }
            std::uint8_t* raw = nullptr;
            void*         vbOld = nullptr;
            std::memcpy(&raw, reinterpret_cast<const std::uint8_t*>(tri) + 0x20, 8);
            std::memcpy(&vbOld, reinterpret_cast<const std::uint8_t*>(tri) + 0x00, 8);
            r.vbOld = vbOld;
            const std::size_t bytes = static_cast<std::size_t>(r.n) * r.stride;
            if (!raw || !ExtentReadable(raw, bytes)) { Copy(r.why, sizeof r.why, "her partition's CPU copy is missing / not readable over n x stride"); return; }
            if (const char* why = M::PlanACheck(M::Target{ r.n, r.stride, r.uvOff, r.skinOff, nb, raw, names }, part.bones, part.numBones, part.vertexMap,
                                                part.vertices, part.bonesPerVertex, part.weights, part.bonePalette)) { Copy(r.why, sizeof r.why, why); return; }

            D3D11_BUFFER_DESC bdesc{};
            void*             devOld = nullptr;
            auto*             rnd    = RE::BSGraphics::Renderer::GetSingleton();
            void*             dev    = rnd ? static_cast<void*>(rnd->GetRuntimeData().forwarder) : nullptr;
            r.devFwd = dev;
            if (vbOld) {
                if (!BufferDescSeh(vbOld, &bdesc, &devOld)) { Copy(r.why, sizeof r.why, "her vertex buffer's description could not be read"); return; }
                r.vbMade = 1; r.devOld = devOld; r.vbWidth = bdesc.ByteWidth; r.vbUsage = static_cast<std::uint32_t>(bdesc.Usage); r.vbCpu = bdesc.CPUAccessFlags;
                r.rcVb = ComRefSeh(vbOld);
                if (bdesc.ByteWidth != bytes) { std::snprintf(r.why, sizeof r.why, "her vertex buffer holds %u B, not n x stride = %zu B", bdesc.ByteWidth, bytes); return; }

                if (r.rcVb != 1) { std::snprintf(r.why, sizeof r.why, "her vertex buffer has %u holders (1 expected: her one partition) - a hidden holder", r.rcVb); return; }
                if (!dev) { Copy(r.why, sizeof r.why, "the renderer's device is not available"); return; }
            }
            r.sumBefore = M::Fnv(raw, bytes);

            Alloc a;
            a.scratch = RE::malloc(bytes);
            a.edited  = RE::malloc(static_cast<std::size_t>(r.n));
            a.lost    = RE::malloc(static_cast<std::size_t>(r.n) * sizeof(double) * (g_layout ? 2u : 1u));
            if (!a.scratch || !a.edited || !a.lost) { a.FreeAll(); Copy(r.why, sizeof r.why, "allocation (the work buffers)"); return; }
            std::memcpy(a.scratch, raw, bytes);
            auto*          scratch = static_cast<std::uint8_t*>(a.scratch);
            auto*          edited  = static_cast<std::uint8_t*>(a.edited);
            const M::Target tgt = [&] { M::Target t{ r.n, r.stride, r.uvOff, r.skinOff, nb, raw, names }; t.sideByUv = g_sideUv; return t; }();
            if (g_layout) {
                if (const char* why = M::CombineBreastB(g_lmap, tgt, scratch, edited, static_cast<double*>(a.lost), r.lst)) { a.FreeAll(); Copy(r.why, sizeof r.why, why); return; }
            } else if (const char* why = M::Compute(g_map, tgt, scratch, edited, static_cast<double*>(a.lost), r.st)) { a.FreeAll(); Copy(r.why, sizeof r.why, why); return; }
            if (All() > 0) {
                r.allOn = 1;
                r.famOn = 1;
                if (const char* fw = M::FamilyVerdict(r.lst)) { Copy(r.famWhy, sizeof r.famWhy, fw); a.FreeAll(); Copy(r.why, sizeof r.why, fw); return; }
                r.famOk = 1;
            }

            int   buttXi[2] = { -1, -1 };
            float buttXf[2][13]{};
            if (butt) {
                const char* names2[256]{};
                for (int b = 0; b < nb; ++b) names2[b] = names[b];
                for (int k = 0; k < nBr; ++k) names2[nb + k] = BrName(k);
                for (int s = 0; s < 2; ++s)
                    for (int b = 0; b < nb && buttXi[s] < 0; ++b)
                        if (NameIs(names[b], kButtBone[s])) buttXi[s] = b;
                const auto* bd0 = static_cast<const std::uint8_t*>(static_cast<const void*>(sd->boneData));
                const bool  bdOk = bd0 && ExtentReadable(bd0, static_cast<std::size_t>(nb) * 0x70);
                if (bdOk && buttXi[0] >= 0 && buttXi[1] >= 0)
                    for (int s = 0; s < 2; ++s) std::memcpy(buttXf[s], bd0 + static_cast<std::size_t>(buttXi[s]) * 0x70, 52);
                a.scratch2 = RE::malloc(bytes);
                a.edited2  = RE::malloc(static_cast<std::size_t>(r.n));
                a.work2    = RE::malloc(3ull * static_cast<std::size_t>(r.n) * sizeof(double));
                const char* bwhy = nullptr;
                if (!a.scratch2 || !a.edited2 || !a.work2) bwhy = "allocation (the butt's work buffers)";
                else if (buttXi[0] < 0 || buttXi[1] < 0) bwhy = "her skin has no 'NPC L Butt' / 'NPC R Butt'";
                else if (!bdOk) bwhy = "her old bone data is not readable at 0x70 x n (the butt bones' bind)";
                else if (!M::XfFinite(M::XfFrom13(buttXf[0])) || !M::XfFinite(M::XfFrom13(buttXf[1]))) bwhy = "her NPC L / R Butt's bind is not a number";
                else {
                    std::memcpy(a.scratch2, scratch, bytes);
                    const M::Target tb{ r.n, r.stride, r.uvOff, r.skinOff, nb + nBr, scratch, names2 };
                    bwhy = M::CombineButt(g_bmap, tb, static_cast<std::uint8_t*>(a.scratch2), static_cast<std::uint8_t*>(a.edited2), static_cast<double*>(a.work2), r.bst);
                }
                if (bwhy) {
                    Copy(r.btWhy, sizeof r.btWhy, bwhy);
                    butt = false;
                } else {
                    const auto* e2 = static_cast<const std::uint8_t*>(a.edited2);
                    for (int v = 0; v < r.n; ++v) edited[v] = static_cast<std::uint8_t>(edited[v] | e2[v]);
                    scratch = static_cast<std::uint8_t*>(a.scratch2);
                    r.btBase  = nb + nBr;
                    r.nbNew   = nb + nBr + M::kButtBones;
                    r.listAfter = part.numBones + nBr + M::kButtBones;
                }
            }

            int   orfBase = -1;
            float pelXf[13]{};
            if (g_orf) {
                r.orOn = 1;
                const int   base = nb + nBr + (butt ? M::kButtBones : 0);
                const int   list = part.numBones + (base - nb) + POS::kOuter;
                const char* ow   = nullptr;
                if (base + POS::kOuter > 255) ow = "her bones + PPB's 17 would pass 255 (a vertex names its bones with one byte)";
                else if (list > kPartitionProven) { std::snprintf(r.orWhy, sizeof r.orWhy, "her partition would list %d bones, proven up to %d", list, kPartitionProven); ow = r.orWhy; }
                else if (base + POS::kOuter > kBleOver && !g_ble) ow = "her bones need Bone Limit Extender (skyrimbonelimitfix.dll) - not loaded";
                else ow = OrfCombine(r, a, M::Target{ r.n, r.stride, r.uvOff, r.skinOff, nb, scratch, names }, scratch, edited, bytes, base, sd, pelXf);
                if (ow) {
                    if (ow != r.orWhy) Copy(r.orWhy, sizeof r.orWhy, ow);
                } else {
                    const auto* e3 = static_cast<const std::uint8_t*>(a.edited3);
                    for (int v = 0; v < r.n; ++v) edited[v] = static_cast<std::uint8_t>(edited[v] | e3[v]);
                    scratch       = static_cast<std::uint8_t*>(a.scratch3);
                    orfBase       = base;
                    r.orResult    = 1;
                    r.nbNew       = base + POS::kOuter;
                    r.listAfter   = list;
                    r.orListAfter = list;
                }
            }
            r.sumAfter = M::Fnv(scratch, bytes);

            const std::uint8_t* oldBD = static_cast<const std::uint8_t*>(static_cast<const void*>(sd->boneData));
            FileRec fr;
            Copy(fr.path, sizeof fr.path, r.path);
            fr.sd = sd; fr.nb = nb; fr.n = r.n; fr.stride = r.stride; fr.skinOff = r.skinOff;
            fr.nBr = nBr;
            {
                auto ppbAt = [&](int v) {
                    if (!edited[v]) return false;
                    const std::uint8_t* sk = scratch + static_cast<std::size_t>(v) * r.stride + r.skinOff;
                    for (int q = 0; q < 4; ++q)
                        if (sk[8 + q] >= nb && sk[8 + q] < nb + nBr && (sk[2 * q] | sk[2 * q + 1])) return true;
                    return false;
                };
                int cnt = 0;
                for (int v = 0; v < r.n; ++v) cnt += ppbAt(v) ? 1 : 0;
                const int cap  = butt ? kButtSamples : kSamples;
                const int want = cnt < cap ? cnt : cap;
                int       j = 0, taken = 0;
                for (int v = 0; v < r.n && taken < want; ++v) {
                    if (!ppbAt(v)) continue;
                    const int target = want > 1 ? static_cast<int>(static_cast<std::int64_t>(taken) * (cnt - 1) / (want - 1)) : 0;
                    if (j++ != target) continue;
                    fr.sample[taken] = v;
                    std::memcpy(fr.newRec[taken], scratch + static_cast<std::size_t>(v) * r.stride + r.skinOff, 12);
                    std::memcpy(fr.oldRec[taken], raw + static_cast<std::size_t>(v) * r.stride + r.skinOff, 12);
                    ++taken;
                }
                fr.nSample = taken;
                fr.sampleSum = M::Fnv(fr.newRec, static_cast<std::size_t>(taken) * 12);
                r.sampleN = taken; r.sampleSum = fr.sampleSum;
            }
            if (butt) {
                auto bAt = [&](int v) {
                    if (!edited[v]) return false;
                    const std::uint8_t* sk = scratch + static_cast<std::size_t>(v) * r.stride + r.skinOff;
                    for (int q = 0; q < 4; ++q)
                        if (sk[8 + q] >= nb + nBr && (sk[2 * q] | sk[2 * q + 1])) return true;
                    return false;
                };
                int cnt = 0;
                for (int v = 0; v < r.n; ++v) cnt += bAt(v) ? 1 : 0;
                const int want = cnt < kButtSamples ? cnt : kButtSamples;
                int       j = 0, taken = 0;
                for (int v = 0; v < r.n && taken < want; ++v) {
                    if (!bAt(v)) continue;
                    const int target = want > 1 ? static_cast<int>(static_cast<std::int64_t>(taken) * (cnt - 1) / (want - 1)) : 0;
                    if (j++ != target) continue;
                    fr.btSample[taken] = v;
                    std::memcpy(fr.btNewRec[taken], scratch + static_cast<std::size_t>(v) * r.stride + r.skinOff, 12);
                    std::memcpy(fr.btOldRec[taken], raw + static_cast<std::size_t>(v) * r.stride + r.skinOff, 12);
                    ++taken;
                }
                fr.btNSample  = taken;
                r.btSampleN   = taken;
                r.btSampleSum = M::Fnv(fr.btNewRec, static_cast<std::size_t>(taken) * 12);
            }
            for (int s = 0; s < 2; ++s)
                for (int c = 0; c < 3; ++c)
                    for (int b = 0; b < nb; ++b)
                        if (NameIs(names[b], kChainNames[s][c])) { fr.chainIdx[s][c] = b; ++r.chainFound; break; }
            if (oldBD && ExtentReadable(oldBD, static_cast<std::size_t>(nb) * 0x70))
                for (int k = 0; k < nBr; ++k) {
                    const int s = BrSide(k), ring = BrChain(k);
                    const int ci = fr.chainIdx[s][ring];
                    if (ci < 0) continue;
                    const M::Xf O = M::Compose(XfAt(oldBD, ci), M::Inverse(M::XfFrom13(g_layout ? g_lmap.bones[k].xf : g_map.bones[k].xf)));
                    if (!M::XfFinite(O)) continue;
                    fr.follow[k] = O; fr.followOk[k] = true; ++r.followOk;
                }
            if (butt) {
                fr.hasButt = true;
                fr.btBase  = r.btBase;
                for (int k = 0; k < M::kButtBones; ++k) {
                    const int s = g_bmap.bones[k].side;
                    fr.btShare[k] = r.bst.follow[k];

                    const M::Xf  S = M::XfFrom13(buttXf[s]);
                    const double p[3] = { r.bst.centroid[k][0], r.bst.centroid[k][1], r.bst.centroid[k][2] };
                    double       q[3];
                    Apply(S, p, q);
                    for (int i = 0; i < 3; ++i) fr.btPatch[k][i] = static_cast<float>(q[i]);
                    r.btPatchOk += M::XfFinite(S) ? 1 : 0;
                }
                FillAnchors(fr, r, tgt, buttXf);
            }
            fr.nOrf   = orfBase >= 0 ? POS::kOuter : 0;
            fr.orfVar = orfBase >= 0 ? r.orVar : -1;
            if (All() > 0) r.msCompute = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            if (r.level < 2) {
                a.FreeAll();
                r.result = 1;
                r.ms     = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
                return;
            }

            const int nn = nb + nBr + (butt ? M::kButtBones : 0) + (orfBase >= 0 ? POS::kOuter : 0);
            a.boneData  = RE::malloc(static_cast<std::size_t>(nn) * 0x70);
            a.bones     = RE::malloc(static_cast<std::size_t>(nn) * sizeof(void*));
            a.bwt       = RE::malloc(static_cast<std::size_t>(nn) * sizeof(void*));
            a.partBones = RE::malloc(static_cast<std::size_t>(nn) * sizeof(std::uint16_t));
            if (!a.boneData || !a.bones || !a.bwt || !a.partBones) { a.FreeAll(); Copy(r.why, sizeof r.why, "allocation (the new arrays) - nothing swapped"); return; }
            if (!oldBD || !ExtentReadable(oldBD, static_cast<std::size_t>(nb) * 0x70)) { a.FreeAll(); Copy(r.why, sizeof r.why, "her old bone data is not readable at 0x70 x n"); return; }

            auto* nbd = static_cast<std::uint8_t*>(a.boneData);
            std::memcpy(nbd, oldBD, static_cast<std::size_t>(nb) * 0x70);
            if (g_layout)
                for (int k = 0; k < nBr; ++k) M::BreastBBoneRecord(g_lmap, k, tgt, scratch, edited, nbd + static_cast<std::size_t>(nb + k) * 0x70);
            else
                for (int k = 0; k < M::kBones; ++k) M::BoneRecord(g_map, k, tgt, scratch, edited, nbd + static_cast<std::size_t>(nb + k) * 0x70);
            if (butt)
                for (int k = 0; k < M::kButtBones; ++k)
                    M::ButtBoneRecord(g_bmap, k, tgt, scratch, edited, r.btBase + k, buttXf[g_bmap.bones[k].side], nbd + static_cast<std::size_t>(r.btBase + k) * 0x70);
            for (int k = 0; orfBase >= 0 && k < POS::kOuter; ++k)
                POS::BoneRecord(pelXf, g_omap.rest[g_omap.outer[k]], tgt, scratch, edited, orfBase + k, nbd + static_cast<std::size_t>(orfBase + k) * 0x70);
            auto** nbones = static_cast<RE::NiAVObject**>(a.bones);
            auto** nbwt   = static_cast<const RE::NiTransform**>(a.bwt);
            for (int b = 0; b < nb; ++b) { nbones[b] = si->bones[b]; nbwt[b] = si->boneWorldTransforms ? si->boneWorldTransforms[b] : nullptr; }
            if (butt || g_layout || orfBase >= 0) M::PlanAListN(nn, static_cast<std::uint16_t*>(a.partBones));
            else M::PlanAList(nb, static_cast<std::uint16_t*>(a.partBones));

            void* vbNew = nullptr;
            if (vbOld) {
                long hr = 0;
                if (!CreateSeh(dev, &bdesc, scratch, &vbNew, &hr)) { a.FreeAll(); std::snprintf(r.why, sizeof r.why, "the new vertex buffer could not be made (hr 0x%08lX) - nothing swapped", hr); return; }
                r.vbNew = vbNew;
            }

            const int   nNew = nn - nb;
            RE::NiNode* made[kBrMax + M::kButtBones + POS::kOuter]{};
            int         nMade = 0;
            for (int k = 0; k < nNew; ++k) {
                RE::NiNode* nd = RE::NiNode::Create(0);
                if (!nd) break;
                nd->IncRefCount();
                made[nMade++] = nd;
            }
            const char* held = r.stored ? SkinHeld(si, sd, sp) : nullptr;
            if (nMade != nNew || held) {
                for (int i = 0; i < nMade; ++i) made[i]->DecRefCount();
                if (vbNew) static_cast<::IUnknown*>(vbNew)->Release();
                a.FreeAll();
                Copy(r.why, sizeof r.why, held ? held : "a node could not be made (NiNode::Create returned null) - nothing swapped");
                return;
            }
            for (int k = 0; k < nBr; ++k) {
                RE::NiNode* nd = made[k];
                nd->name       = RE::BSFixedString(BrName(k));
                NiOf(M::Inverse(M::XfFrom13(g_layout ? g_lmap.bones[k].xf : g_map.bones[k].xf)), nd->local);
                nd->world      = nd->local;
                nd->GetFlags() = si->bones[0]->GetFlags();
                nbones[nb + k] = nd;
                nbwt[nb + k]   = &nd->world;
            }
            for (int k = 0; butt && k < M::kButtBones; ++k) {
                RE::NiNode* nd = made[nBr + k];
                float       x13[13];
                M::ButtSkinToBone(g_bmap, k, buttXf[g_bmap.bones[k].side], x13);
                nd->name       = RE::BSFixedString(g_bmap.bones[k].name);
                NiOf(M::Inverse(M::XfFrom13(x13)), nd->local);
                nd->world      = nd->local;
                nd->GetFlags() = si->bones[0]->GetFlags();
                nbones[r.btBase + k] = nd;
                nbwt[r.btBase + k]   = &nd->world;
            }
            for (int k = 0; orfBase >= 0 && k < POS::kOuter; ++k) {
                RE::NiNode* nd = made[orfBase - nb + k];
                float       x13[13];
                POS::SkinToBone(pelXf, g_omap.rest[g_omap.outer[k]], x13);
                nd->name       = RE::BSFixedString(g_omap.bone[g_omap.outer[k]].c_str());
                NiOf(M::Inverse(M::XfFrom13(x13)), nd->local);
                nd->world      = nd->local;
                nd->GetFlags() = si->bones[0]->GetFlags();
                nbones[orfBase + k] = nd;
                nbwt[orfBase + k]   = &nd->world;
            }

            for (int k = 0; k < nNew; ++k) a_root->AttachChild(made[k], true);
            for (int k = 0; k < nNew; ++k) made[k]->DecRefCount();
            si->boneWorldTransforms = nbwt;
            si->bones               = nbones;
            sd->boneData            = reinterpret_cast<RE::NiSkinData::BoneData*>(nbd);
            sd->bones               = static_cast<std::uint32_t>(nn);
            part.bones              = static_cast<std::uint16_t*>(a.partBones);
            part.numBones           = static_cast<std::uint16_t>(nn);
            M::PlanARows(tgt, scratch, edited, part.weights, part.bonePalette, &r.wn);
            std::memcpy(raw, scratch, bytes);
            if (vbNew) {
                static_cast<::IUnknown*>(vbOld)->Release();
                std::memcpy(reinterpret_cast<std::uint8_t*>(tri) + 0x00, &vbNew, 8);
                static_cast<::IUnknown*>(vbNew)->AddRef();
                static_cast<::IUnknown*>(vbNew)->Release();
            }
            r.leak = static_cast<std::uint32_t>(static_cast<std::size_t>(nb) * 0x70 + 2ull * nb * sizeof(void*) + static_cast<std::size_t>(nb) * 2);
            a.boneData = a.bones = a.bwt = a.partBones = nullptr;
            a.FreeAll();

            fr.used = true;
            fr.seq  = r.seq;
            ::AcquireSRWLockExclusive(&g_fLock);
            FileAddLocked(fr);
            ::ReleaseSRWLockExclusive(&g_fLock);
            if (orfBase >= 0) r.orResult = 2;
            r.result = 2;
            r.ms     = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            if (All() > 0) r.msWrite = r.ms - r.msCompute;
        }

        M::GroupIn GroupOf(const RE::NiSkinPartition::Partition& a_p) {
            return M::GroupIn{ a_p.bones, static_cast<int>(a_p.numBones), a_p.vertexMap, static_cast<int>(a_p.vertices), static_cast<int>(a_p.bonesPerVertex),
                               a_p.weights, a_p.bonePalette };
        }

        __declspec(noinline) void BodyAll(RE::NiNode* a_root, Rec& r) {
            RE::NiSkinInstance*  si = r.hSi;
            RE::NiSkinData*      sd = r.hSd;
            RE::NiSkinPartition* sp = r.hSp;
            const int            nb = r.hNb;
            const auto           t0 = r.hT0;
            if (!si || !sd || !sp || !si->bones || nb <= 0 || nb > 255) { Copy(r.why, sizeof r.why, "BodyAll: the hand-off from BodyImpl is not whole"); return; }
            const char* names[256]{};
            for (int b = 0; b < nb; ++b) names[b] = si->bones[b]->name.c_str();
            r.allOn = r.groupsOn = r.lyOn = 1;
            const int  nBr  = BrCount();
            const int  np   = static_cast<int>(sp->numPartitions);
            const bool soft = HasSoftBone(names, nb);
            r.gt     = soft ? 1 : 0;
            r.groups = np;
            r.nparts = np;
            if (np < 1) { Copy(r.why, sizeof r.why, "her skin has no group"); return; }
            for (int p = 0; p < np && p < kGroupsSaid; ++p) r.gBefore[p] = sp->partitions[p].numBones;
            r.listBefore = sp->partitions[0].numBones;

            auto* tri0 = sp->partitions[0].buffData;
            if (!tri0) { Copy(r.why, sizeof r.why, "her group 0 has no buffer data"); return; }
            std::memcpy(&r.desc, &sp->partitions[0].vertexDesc, 8);
            r.stride  = static_cast<int>((r.desc & 0xF) * 4);
            r.uvOff   = static_cast<int>(((r.desc >> 8) & 0xF) * 4);
            r.skinOff = static_cast<int>(((r.desc >> 28) & 0xF) * 4);
            const std::uint32_t vflags = static_cast<std::uint32_t>((r.desc >> 44) & 0xFFF);
            r.n = static_cast<int>(sp->vertexCount);
            if (!(vflags & 0x2) || !(vflags & 0x40) || r.uvOff < 16 || r.skinOff < 16 || r.uvOff + 4 > r.stride || r.skinOff + 12 > r.stride) {
                std::snprintf(r.why, sizeof r.why, "her vertex layout is not full positions + UV + skin (desc 0x%016llX)", static_cast<unsigned long long>(r.desc)); return;
            }
            if (r.n < 500 || r.n > 65535) { std::snprintf(r.why, sizeof r.why, "her point count %d is out of range", r.n); return; }
            const std::size_t bytes = static_cast<std::size_t>(r.n) * r.stride;
            std::uint8_t* raw0  = nullptr;
            void*         vbOld = nullptr;
            std::memcpy(&raw0, reinterpret_cast<const std::uint8_t*>(tri0) + 0x20, 8);
            std::memcpy(&vbOld, reinterpret_cast<const std::uint8_t*>(tri0) + 0x00, 8);
            r.vbOld = vbOld;
            if (!raw0 || !ExtentReadable(raw0, bytes)) { Copy(r.why, sizeof r.why, "her group 0's CPU copy is missing / not readable over n x stride"); return; }
            for (int p = 0; p < np; ++p) {
                const auto& pp  = sp->partitions[p];
                auto*       tri = pp.buffData;
                if (!tri) { std::snprintf(r.why, sizeof r.why, "her group %d has no buffer data", p); return; }
                std::uint64_t d = 0, td = 0;
                std::memcpy(&d, &pp.vertexDesc, 8);
                std::memcpy(&td, reinterpret_cast<const std::uint8_t*>(tri) + 0x10, 8);
                if (d != r.desc || td != r.desc) { std::snprintf(r.why, sizeof r.why, "her group %d's vertex descriptor differs from her shape's", p); return; }
                std::uint8_t* rw = nullptr;
                void*         vb = nullptr;
                std::memcpy(&rw, reinterpret_cast<const std::uint8_t*>(tri) + 0x20, 8);
                std::memcpy(&vb, reinterpret_cast<const std::uint8_t*>(tri) + 0x00, 8);
                if (!rw || !ExtentReadable(rw, bytes)) { std::snprintf(r.why, sizeof r.why, "her group %d's CPU copy is missing / not readable over n x stride", p); return; }
                if (rw != raw0 && std::memcmp(rw, raw0, bytes) != 0) { std::snprintf(r.why, sizeof r.why, "her group %d's CPU copy differs from group 0's", p); return; }
                if (vb != vbOld) { std::snprintf(r.why, sizeof r.why, "her group %d draws from another vertex buffer than group 0", p); return; }
            }
            r.sumBefore = M::Fnv(raw0, bytes);
            const M::Target tgt{ r.n, r.stride, r.uvOff, r.skinOff, nb, raw0, names };
            Alloc a;
            a.cover = RE::malloc(static_cast<std::size_t>(r.n));
            if (!a.cover) { Copy(r.why, sizeof r.why, "allocation (the groups' cover)"); return; }
            std::memset(a.cover, 0, static_cast<std::size_t>(r.n));
            for (int p = 0; p < np; ++p)
                if (const char* why = M::GroupCheck(tgt, GroupOf(sp->partitions[p]), np, static_cast<std::uint8_t*>(a.cover))) {
                    a.FreeAll();
                    std::snprintf(r.why, sizeof r.why, "group %d: %s", p, why);
                    return;
                }
            if (const char* why = M::GroupCover(static_cast<const std::uint8_t*>(a.cover), r.n, &r.gShared)) { a.FreeAll(); Copy(r.why, sizeof r.why, why); return; }

            D3D11_BUFFER_DESC bdesc{};
            void*             devOld = nullptr;
            auto*             rnd    = RE::BSGraphics::Renderer::GetSingleton();
            void*             dev    = rnd ? static_cast<void*>(rnd->GetRuntimeData().forwarder) : nullptr;
            r.devFwd = dev;
            if (vbOld) {
                if (!BufferDescSeh(vbOld, &bdesc, &devOld)) { a.FreeAll(); Copy(r.why, sizeof r.why, "her vertex buffer's description could not be read"); return; }
                r.vbMade = 1; r.devOld = devOld; r.vbWidth = bdesc.ByteWidth; r.vbUsage = static_cast<std::uint32_t>(bdesc.Usage); r.vbCpu = bdesc.CPUAccessFlags;
                r.rcVb = ComRefSeh(vbOld);
                if (bdesc.ByteWidth != bytes) { a.FreeAll(); std::snprintf(r.why, sizeof r.why, "her vertex buffer holds %u B, not n x stride = %zu B", bdesc.ByteWidth, bytes); return; }
                if (r.rcVb != static_cast<std::uint32_t>(np)) {
                    a.FreeAll();
                    std::snprintf(r.why, sizeof r.why, "her vertex buffer has %u holders (%d expected: her %d groups) - a hidden holder", r.rcVb, np, np);
                    return;
                }
                if (!dev) { a.FreeAll(); Copy(r.why, sizeof r.why, "the renderer's device is not available"); return; }
            }

            a.scratch = RE::malloc(bytes);
            a.edited  = RE::malloc(static_cast<std::size_t>(r.n));
            a.lost    = RE::malloc(static_cast<std::size_t>(r.n) * sizeof(double) * 2u);
            if (!a.scratch || !a.edited || !a.lost) { a.FreeAll(); Copy(r.why, sizeof r.why, "allocation (the work buffers)"); return; }
            std::memcpy(a.scratch, raw0, bytes);
            auto*      scratch = static_cast<std::uint8_t*>(a.scratch);
            auto*      edited  = static_cast<std::uint8_t*>(a.edited);
            M::Target  tgtD    = tgt;
            tgtD.gtDonor       = soft;
            tgtD.sideByUv      = g_sideUv;
            if (const char* why = M::CombineBreastB(g_lmap, tgtD, scratch, edited, static_cast<double*>(a.lost), r.lst)) { a.FreeAll(); Copy(r.why, sizeof r.why, why); return; }
            r.famOn = 1;
            if (const char* fw = M::FamilyVerdict(r.lst)) { Copy(r.famWhy, sizeof r.famWhy, fw); a.FreeAll(); Copy(r.why, sizeof r.why, fw); return; }
            r.famOk = 1;
            bool  butt      = g_butt;
            int   buttXi[2] = { -1, -1 };
            float buttXf[2][13]{};
            bool  pelOnly   = false;
            if (butt) {
                r.btOn = 1;
                const char* names2[256]{};
                for (int b = 0; b < nb; ++b) names2[b] = names[b];
                for (int k = 0; k < nBr; ++k) names2[nb + k] = BrName(k);
                for (int s = 0; s < 2; ++s)
                    for (int b = 0; b < nb && buttXi[s] < 0; ++b)
                        if (NameIs(names[b], kButtBone[s])) buttXi[s] = b;
                pelOnly         = buttXi[0] < 0 && buttXi[1] < 0;
                const auto* bd0 = static_cast<const std::uint8_t*>(static_cast<const void*>(sd->boneData));
                const bool  bdOk = bd0 && ExtentReadable(bd0, static_cast<std::size_t>(nb) * 0x70);
                if (pelOnly)
                    for (int s = 0; s < 2; ++s) std::memcpy(buttXf[s], M::kButtBind3ba[s], 52);
                else if (bdOk && buttXi[0] >= 0 && buttXi[1] >= 0)
                    for (int s = 0; s < 2; ++s) std::memcpy(buttXf[s], bd0 + static_cast<std::size_t>(buttXi[s]) * 0x70, 52);
                a.scratch2 = RE::malloc(bytes);
                a.edited2  = RE::malloc(static_cast<std::size_t>(r.n));
                a.work2    = RE::malloc(3ull * static_cast<std::size_t>(r.n) * sizeof(double));
                const char* bwhy = nullptr;
                if (!a.scratch2 || !a.edited2 || !a.work2) bwhy = "allocation (the butt's work buffers)";
                else if (!pelOnly && (buttXi[0] < 0 || buttXi[1] < 0)) bwhy = "her skin has only one of 'NPC L Butt' / 'NPC R Butt'";
                else if (!pelOnly && !bdOk) bwhy = "her old bone data is not readable at 0x70 x n (the butt bones' bind)";
                else if (!M::XfFinite(M::XfFrom13(buttXf[0])) || !M::XfFinite(M::XfFrom13(buttXf[1]))) bwhy = "her NPC L / R Butt's bind is not a number";
                else {
                    std::memcpy(a.scratch2, scratch, bytes);
                    M::Target tb{ r.n, r.stride, r.uvOff, r.skinOff, nb + nBr, scratch, names2 };
                    tb.buttPelvis = pelOnly;
                    bwhy = M::CombineButt(g_bmap, tb, static_cast<std::uint8_t*>(a.scratch2), static_cast<std::uint8_t*>(a.edited2), static_cast<double*>(a.work2), r.bst);
                }
                if (bwhy) {
                    Copy(r.btWhy, sizeof r.btWhy, bwhy);
                    butt = false;
                } else {
                    const auto* e2 = static_cast<const std::uint8_t*>(a.edited2);
                    for (int v = 0; v < r.n; ++v) edited[v] = static_cast<std::uint8_t>(edited[v] | e2[v]);
                    scratch   = static_cast<std::uint8_t*>(a.scratch2);
                    r.btBase  = nb + nBr;
                    r.pelButt = pelOnly ? 1 : 0;
                    if (pelOnly)
                        for (int k = 0; k < M::kButtBones; ++k) r.bst.follow[k] = g_bmap.v5 ? M::kButtShare3baV5[k] : M::kButtShare3ba[k];
                }
            }

            const int nBt   = butt ? M::kButtBones : 0;
            int       orfK0 = -1;
            float     pelXf[13]{};
            if (g_orf) {
                r.orOn = 1;
                const int   base = nb + nBr + nBt;
                const char* ow   = base + POS::kOuter > 255 ? "her bones + PPB's 17 would pass 255 (a vertex names its bones with one byte)"
                                                            : OrfCombine(r, a, tgt, scratch, edited, bytes, base, sd, pelXf);
                if (!ow) {
                    M::Target tt = tgt;
                    tt.vdata     = static_cast<const std::uint8_t*>(a.scratch3);
                    M::SlotPlan sl2;
                    M::MakeSlotPlan(tt, nBr + nBt + POS::kOuter, sl2);
                    int worst = sl2.total;
                    for (int p = 0; p < np; ++p) {
                        std::uint16_t tl[M::kMaxCols];
                        worst = (std::max)(worst, M::GroupList(GroupOf(sp->partitions[p]), sl2, tl));
                    }
                    r.orListAfter = worst;
                    if (worst > kPartitionProven) { std::snprintf(r.orWhy, sizeof r.orWhy, "her shape / a group would list %d bones, proven up to %d", worst, kPartitionProven); ow = r.orWhy; }
                    else if (sl2.total > kBleOver && !g_ble) ow = "her bones need Bone Limit Extender (skyrimbonelimitfix.dll) - not loaded";
                }
                if (ow) {
                    if (ow != r.orWhy) Copy(r.orWhy, sizeof r.orWhy, ow);
                } else {
                    const auto* e3 = static_cast<const std::uint8_t*>(a.edited3);
                    for (int v = 0; v < r.n; ++v) edited[v] = static_cast<std::uint8_t>(edited[v] | e3[v]);
                    scratch    = static_cast<std::uint8_t*>(a.scratch3);
                    orfK0      = nBr + nBt;
                    r.orResult = 1;
                }
            }
            const int nPpb = nBr + nBt + (orfK0 >= 0 ? POS::kOuter : 0);

            M::Target tf = tgt;
            tf.vdata     = scratch;
            M::SlotPlan sl;
            M::MakeSlotPlan(tf, nPpb, sl);
            r.slSoft = sl.softNamed; r.slReused = sl.reused; r.slAppended = sl.appended; r.slTotal = sl.total; r.slLeftBones = sl.softLeftBones; r.slLeftPts = sl.softLeftPts;
            r.nbNew = sl.total;
            if (sl.total > kPartitionProven) { a.FreeAll(); std::snprintf(r.why, sizeof r.why, "her shape would hold %d bones, proven up to %d", sl.total, kPartitionProven); return; }
            if (sl.total > kBleOver && !g_ble) { a.FreeAll(); std::snprintf(r.why, sizeof r.why, "%d bones on one shape need Bone Limit Extender (skyrimbonelimitfix.dll) - not loaded", sl.total); return; }
            if (const char* cw = M::SlotsClean(sl, tf)) { a.FreeAll(); Copy(r.why, sizeof r.why, cw); return; }

            a.recs = RE::malloc(static_cast<std::size_t>(nPpb) * 0x70);
            if (!a.recs) { a.FreeAll(); Copy(r.why, sizeof r.why, "allocation (the bone records)"); return; }
            auto* recs = static_cast<std::uint8_t*>(a.recs);
            for (int k = 0; k < nBr; ++k) M::BreastBBoneRecord(g_lmap, k, tgt, scratch, edited, recs + static_cast<std::size_t>(k) * 0x70);
            for (int k = 0; butt && k < M::kButtBones; ++k)
                M::ButtBoneRecord(g_bmap, k, tgt, scratch, edited, nb + nBr + k, buttXf[g_bmap.bones[k].side], recs + static_cast<std::size_t>(nBr + k) * 0x70);
            for (int k = 0; orfK0 >= 0 && k < POS::kOuter; ++k)
                POS::BoneRecord(pelXf, g_omap.rest[g_omap.outer[k]], tgt, scratch, edited, nb + orfK0 + k, recs + static_cast<std::size_t>(orfK0 + k) * 0x70);

            M::RemapBlock(sl, tgt, scratch);
            const M::Target tz{ r.n, r.stride, r.uvOff, r.skinOff, nb, scratch, names };

            a.lists = RE::malloc(static_cast<std::size_t>(np) * M::kMaxCols * sizeof(std::uint16_t) + static_cast<std::size_t>(np) * sizeof(int));
            if (!a.lists) { a.FreeAll(); Copy(r.why, sizeof r.why, "allocation (the groups' lists)"); return; }
            auto* lists = static_cast<std::uint16_t*>(a.lists);
            auto* cnt   = reinterpret_cast<int*>(lists + static_cast<std::size_t>(np) * M::kMaxCols);
            for (int p = 0; p < np; ++p) {
                const M::GroupIn g    = GroupOf(sp->partitions[p]);
                std::uint16_t*   list = lists + static_cast<std::size_t>(p) * M::kMaxCols;
                cnt[p]                = M::GroupList(g, sl, list);
                if (p < kGroupsSaid) r.gAfter[p] = cnt[p];
                if (cnt[p] > kPartitionProven) { a.FreeAll(); std::snprintf(r.why, sizeof r.why, "her group %d would list %d bones, proven up to %d", p, cnt[p], kPartitionProven); return; }
                if (const char* gw = M::GroupRowsCheck(tz, edited, g, list, cnt[p])) { a.FreeAll(); std::snprintf(r.why, sizeof r.why, "group %d: %s", p, gw); return; }
            }
            r.listAfter = cnt[0];
            r.sumAfter  = M::Fnv(scratch, bytes);

            bool isBr[M::kMaxCols]{}, isBt[M::kMaxCols]{};
            for (int k = 0; k < nBr; ++k) isBr[sl.slot[k]] = true;
            for (int k = nBr; k < nBr + nBt; ++k) isBt[sl.slot[k]] = true;
            FileRec fr;
            Copy(fr.path, sizeof fr.path, r.path);
            fr.sd = sd; fr.nb = nb; fr.n = r.n; fr.stride = r.stride; fr.skinOff = r.skinOff;
            fr.nBr     = nBr;
            fr.slotted = true;
            fr.gt      = soft;
            fr.nTot    = sl.total;
            fr.nOrf    = orfK0 >= 0 ? POS::kOuter : 0;
            fr.orfVar  = orfK0 >= 0 ? r.orVar : -1;
            for (int k = 0; k < M::kPpbMax; ++k) fr.slot[k] = sl.slot[k];
            auto pick = [&](const bool* a_is, int a_cap, int* a_idx, std::uint8_t (*a_new)[12], std::uint8_t (*a_old)[12]) {
                auto at = [&](int v) {
                    if (!edited[v]) return false;
                    const std::uint8_t* sk = scratch + static_cast<std::size_t>(v) * r.stride + r.skinOff;
                    for (int q = 0; q < 4; ++q)
                        if (a_is[sk[8 + q]] && (sk[2 * q] | sk[2 * q + 1])) return true;
                    return false;
                };
                int c = 0;
                for (int v = 0; v < r.n; ++v) c += at(v) ? 1 : 0;
                const int want = c < a_cap ? c : a_cap;
                int       j = 0, taken = 0;
                for (int v = 0; v < r.n && taken < want; ++v) {
                    if (!at(v)) continue;
                    const int target = want > 1 ? static_cast<int>(static_cast<std::int64_t>(taken) * (c - 1) / (want - 1)) : 0;
                    if (j++ != target) continue;
                    a_idx[taken] = v;
                    std::memcpy(a_new[taken], scratch + static_cast<std::size_t>(v) * r.stride + r.skinOff, 12);
                    std::memcpy(a_old[taken], raw0 + static_cast<std::size_t>(v) * r.stride + r.skinOff, 12);
                    ++taken;
                }
                return taken;
            };
            fr.nSample    = pick(isBr, butt ? kButtSamples : kSamples, fr.sample, fr.newRec, fr.oldRec);
            fr.sampleSum  = M::Fnv(fr.newRec, static_cast<std::size_t>(fr.nSample) * 12);
            r.sampleN     = fr.nSample;
            r.sampleSum   = fr.sampleSum;
            if (butt) {
                fr.btNSample  = pick(isBt, kButtSamples, fr.btSample, fr.btNewRec, fr.btOldRec);
                r.btSampleN   = fr.btNSample;
                r.btSampleSum = M::Fnv(fr.btNewRec, static_cast<std::size_t>(fr.btNSample) * 12);
            }

            const std::uint8_t* oldBD = static_cast<const std::uint8_t*>(static_cast<const void*>(sd->boneData));
            for (int s = 0; s < 2; ++s)
                for (int c = 0; c < 3; ++c)
                    for (int b = 0; b < nb; ++b)
                        if (NameIs(names[b], kChainNames[s][c])) { fr.chainIdx[s][c] = b; ++r.chainFound; break; }
            if (oldBD && ExtentReadable(oldBD, static_cast<std::size_t>(nb) * 0x70))
                for (int k = 0; k < nBr; ++k) {
                    const int src = fr.chainIdx[BrSide(k)][BrChain(k)];
                    float     own[13];
                    if (soft) GtChain::Bind13(BrSide(k) * 3 + BrChain(k), own);
                    else if (src < 0) continue;
                    const M::Xf O = M::Compose(soft ? M::XfFrom13(own) : XfAt(oldBD, src), M::Inverse(M::XfFrom13(g_lmap.bones[k].xf)));
                    if (!M::XfFinite(O)) continue;
                    fr.follow[k] = O; fr.followOk[k] = true; ++r.followOk;
                }
            if (butt) {
                fr.hasButt = true;
                fr.btBase  = r.btBase;
                for (int k = 0; k < M::kButtBones; ++k) {
                    const int s = g_bmap.bones[k].side;
                    fr.btShare[k] = r.bst.follow[k];
                    const M::Xf  S = M::XfFrom13(buttXf[s]);
                    const double pc[3] = { r.bst.centroid[k][0], r.bst.centroid[k][1], r.bst.centroid[k][2] };
                    double       q[3];
                    Apply(S, pc, q);
                    for (int i = 0; i < 3; ++i) fr.btPatch[k][i] = static_cast<float>(q[i]);
                    r.btPatchOk += M::XfFinite(S) ? 1 : 0;
                }
                FillAnchors(fr, r, tgt, buttXf);
            }
            r.msCompute = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            if (r.level < 2) {
                a.FreeAll();
                r.result = 1;
                r.ms     = r.msCompute;
                return;
            }

            const int nn = sl.total;
            a.boneData = RE::malloc(static_cast<std::size_t>(nn) * 0x70);
            a.bones    = RE::malloc(static_cast<std::size_t>(nn) * sizeof(void*));
            a.bwt      = RE::malloc(static_cast<std::size_t>(nn) * sizeof(void*));
            a.partArr  = RE::malloc(static_cast<std::size_t>(np) * sizeof(void*));
            if (!a.boneData || !a.bones || !a.bwt || !a.partArr) { a.FreeAll(); Copy(r.why, sizeof r.why, "allocation (the new arrays) - nothing swapped"); return; }
            auto** partNew = static_cast<void**>(a.partArr);
            a.nPart        = np;
            for (int p = 0; p < np; ++p) partNew[p] = nullptr;
            for (int p = 0; p < np; ++p) {
                partNew[p] = RE::malloc(static_cast<std::size_t>(cnt[p]) * sizeof(std::uint16_t));
                if (!partNew[p]) { a.FreeAll(); Copy(r.why, sizeof r.why, "allocation (a group's new list) - nothing swapped"); return; }
                std::memcpy(partNew[p], lists + static_cast<std::size_t>(p) * M::kMaxCols, static_cast<std::size_t>(cnt[p]) * sizeof(std::uint16_t));
            }
            if (!oldBD || !ExtentReadable(oldBD, static_cast<std::size_t>(nb) * 0x70)) { a.FreeAll(); Copy(r.why, sizeof r.why, "her old bone data is not readable at 0x70 x n"); return; }
            auto* nbd = static_cast<std::uint8_t*>(a.boneData);
            std::memcpy(nbd, oldBD, static_cast<std::size_t>(nb) * 0x70);
            for (int k = 0; k < nPpb; ++k) std::memcpy(nbd + static_cast<std::size_t>(sl.slot[k]) * 0x70, recs + static_cast<std::size_t>(k) * 0x70, 0x70);
            auto** nbones = static_cast<RE::NiAVObject**>(a.bones);
            auto** nbwt   = static_cast<const RE::NiTransform**>(a.bwt);
            for (int b = 0; b < nb; ++b) { nbones[b] = si->bones[b]; nbwt[b] = si->boneWorldTransforms ? si->boneWorldTransforms[b] : nullptr; }

            void* vbNew = nullptr;
            if (vbOld) {
                long hr = 0;
                if (!CreateSeh(dev, &bdesc, scratch, &vbNew, &hr)) { a.FreeAll(); std::snprintf(r.why, sizeof r.why, "the new vertex buffer could not be made (hr 0x%08lX) - nothing swapped", hr); return; }
                r.vbNew = vbNew;
            }

            RE::NiNode* made[M::kPpbMax]{};
            int         nMade = 0;
            for (int k = 0; k < nPpb; ++k) {
                RE::NiNode* nd = RE::NiNode::Create(0);
                if (!nd) break;
                nd->IncRefCount();
                made[nMade++] = nd;
            }
            const char* held = r.stored ? SkinHeld(si, sd, sp) : nullptr;
            if (nMade != nPpb || held) {
                for (int i = 0; i < nMade; ++i) made[i]->DecRefCount();
                if (vbNew) static_cast<::IUnknown*>(vbNew)->Release();
                a.FreeAll();
                Copy(r.why, sizeof r.why, held ? held : "a node could not be made (NiNode::Create returned null) - nothing swapped");
                return;
            }
            for (int k = 0; k < nPpb; ++k) {
                RE::NiNode* nd = made[k];
                if (k < nBr) {
                    nd->name = RE::BSFixedString(BrName(k));
                    NiOf(M::Inverse(M::XfFrom13(g_lmap.bones[k].xf)), nd->local);
                } else if (k < nBr + nBt) {
                    float x13[13];
                    M::ButtSkinToBone(g_bmap, k - nBr, buttXf[g_bmap.bones[k - nBr].side], x13);
                    nd->name = RE::BSFixedString(g_bmap.bones[k - nBr].name);
                    NiOf(M::Inverse(M::XfFrom13(x13)), nd->local);
                } else {
                    float x13[13];
                    POS::SkinToBone(pelXf, g_omap.rest[g_omap.outer[k - orfK0]], x13);
                    nd->name = RE::BSFixedString(g_omap.bone[g_omap.outer[k - orfK0]].c_str());
                    NiOf(M::Inverse(M::XfFrom13(x13)), nd->local);
                }
                nd->world                = nd->local;
                nd->GetFlags()           = si->bones[0]->GetFlags();
                nbones[sl.slot[k]]       = nd;
                nbwt[sl.slot[k]]         = &nd->world;
            }

            for (int k = 0; k < nPpb; ++k) a_root->AttachChild(made[k], true);
            for (int k = 0; k < nPpb; ++k) made[k]->DecRefCount();
            si->boneWorldTransforms = nbwt;
            si->bones               = nbones;
            sd->boneData            = reinterpret_cast<RE::NiSkinData::BoneData*>(nbd);
            sd->bones               = static_cast<std::uint32_t>(nn);
            std::uint32_t oldLists  = 0;
            for (int p = 0; p < np; ++p) {
                auto& part = sp->partitions[p];
                oldLists += part.numBones;
                part.bones    = static_cast<std::uint16_t*>(partNew[p]);
                part.numBones = static_cast<std::uint16_t>(cnt[p]);
            }
            for (int p = 0; p < np; ++p) {
                auto& part = sp->partitions[p];
                M::GroupRows(tz, edited, GroupOf(part), lists + static_cast<std::size_t>(p) * M::kMaxCols, cnt[p], part.weights, part.bonePalette,
                             &r.wn);
            }
            r.rawCopies = M::CopyGroupsRaw(np, scratch, bytes, [&](int p) {
                std::uint8_t* rw = nullptr;
                std::memcpy(&rw, reinterpret_cast<const std::uint8_t*>(sp->partitions[p].buffData) + 0x20, 8);
                return rw;
            });
            if (vbNew)
                r.vbSwapped = M::SwapGroupsVb(
                    np, vbOld, vbNew,
                    [&](int p) {
                        void* vb = nullptr;
                        std::memcpy(&vb, reinterpret_cast<const std::uint8_t*>(sp->partitions[p].buffData) + 0x00, 8);
                        return vb;
                    },
                    [&](int p, void* x) { std::memcpy(reinterpret_cast<std::uint8_t*>(sp->partitions[p].buffData) + 0x00, &x, 8); },
                    [](void* x) { static_cast<::IUnknown*>(x)->AddRef(); }, [](void* x) { static_cast<::IUnknown*>(x)->Release(); });
            r.leak = static_cast<std::uint32_t>(static_cast<std::size_t>(nb) * 0x70 + 2ull * nb * sizeof(void*) + 2ull * oldLists);
            a.boneData = a.bones = a.bwt = nullptr;
            a.nPart    = 0;
            a.FreeAll();

            fr.used = true;
            fr.seq  = r.seq;
            ::AcquireSRWLockExclusive(&g_fLock);
            FileAddLocked(fr);
            ::ReleaseSRWLockExclusive(&g_fLock);
            if (orfK0 >= 0) r.orResult = 2;
            r.result   = 2;
            r.ms       = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            r.msWrite  = r.ms - r.msCompute;
        }

        bool TubeNo(Rec::TubeRec& o, const char* a_why) { Copy(o.why, sizeof o.why, a_why); return false; }
        __declspec(noinline) bool TubeOne(RE::NiNode* a_root, const Rec& r, const POS::Tube& a_tb, const POS::SkinView* a_skin, const float a_pel13[13], Rec::TubeRec& o) {
            RE::BSTriShape* geo    = nullptr;
            int             nGeo   = 0;
            int             budget = 4096;
            WalkRaw(a_root, 0, budget, [&](RE::NiAVObject* x) {
                auto* g = x->AsGeometry();
                if (!g) return true;
                auto& gx = g->GetGeometryRuntimeData();
                if (gx.skinInstance.get() && g->GetType().get() == RE::BSGeometry::Type::kTriShape && gx.shaderProperty.get() && POS::NameEq(g->name.c_str(), a_tb.shape)) {
                    geo = static_cast<RE::BSTriShape*>(g);
                    ++nGeo;
                }
                return false;
            });
            if (nGeo != 1 || !geo) { std::snprintf(o.why, sizeof o.why, "her file has %d drawn skinned shape(s) named '%s' (exactly 1 needed)", nGeo, a_tb.shape.c_str()); return false; }
            auto&                gr = geo->GetGeometryRuntimeData();
            RE::NiSkinInstance*  si = gr.skinInstance.get();
            RE::NiSkinData*      sd = si->skinData.get();
            RE::NiSkinPartition* sp = si->skinPartition.get();
            if (const RE::NiRTTI* rt = si->GetRTTI(); rt && rt->GetName()) Copy(o.kind, sizeof o.kind, rt->GetName());
            if (!sd || !sp || !si->bones || sd->bones == 0 || sd->bones > 255) return TubeNo(o, "its skin is not whole (skin data / partition / bone list)");
            if (sd->skinPartition.get() && sd->skinPartition.get() != sp) return TubeNo(o, "its skin data names a DIFFERENT skin partition than its skin instance");
            if (gr.rendererData) return TubeNo(o, "it has its own renderer data (the tube writes the partition's copy only)");
            std::uint32_t numM = 0, numR = 0, alloc = 0;
            const void*   bm  = nullptr;
            const void*   pbm = nullptr;
            Rd(si, 0x3C, numM); Rd(si, 0x40, numR); Rd(si, 0x44, alloc); Rd(si, 0x48, bm); Rd(si, 0x50, pbm);
            if (numM || numR || alloc || bm || pbm) return TubeNo(o, "its bone matrices already exist (it was drawn): too late to grow it");
            const RE::NiTransform& rp = sd->rootParentToSkin;
            float                  rotOff = 0.f;
            for (int i = 0; i < 3; ++i)
                for (int j = 0; j < 3; ++j) rotOff = (std::max)(rotOff, std::fabs(rp.rotate.entry[i][j] - (i == j ? 1.f : 0.f)));
            if (!(rotOff < 1e-4f) || !(std::fabs(rp.scale - 1.f) < 1e-4f) || !(std::fabs(rp.translate.x) + std::fabs(rp.translate.y) + std::fabs(rp.translate.z) < 1e-3f))
                return TubeNo(o, "its skin space is not the model space (rootParentToSkin is not the identity): her skin's NPC Pelvis bind would not hold");
            const int nb = static_cast<int>(sd->bones);
            o.nbBefore   = nb;
            const char* names[256]{};
            for (int b = 0; b < nb; ++b) {
                RE::NiAVObject* bn = si->bones[b];
                if (!bn || !bn->name.c_str()) { std::snprintf(o.why, sizeof o.why, "its skin bone %d has no node / no name", b); return false; }
                names[b] = bn->name.c_str();
                if (std::strncmp(names[b], "PPB_", 4) == 0) return TubeNo(o, "its skin names PPB bones already");
            }
            if (nb + a_tb.np > kBleOver && !g_ble) return TubeNo(o, "its bones + PPB's need Bone Limit Extender (skyrimbonelimitfix.dll) - not loaded");
            const int np = static_cast<int>(sp->numPartitions);
            o.groups     = np;
            if (np < 1) return TubeNo(o, "its skin has no group");
            auto* tri0 = sp->partitions[0].buffData;
            if (!tri0) return TubeNo(o, "its group 0 has no buffer data");
            std::uint64_t desc = 0;
            std::memcpy(&desc, &sp->partitions[0].vertexDesc, 8);
            const int           stride  = static_cast<int>((desc & 0xF) * 4);
            const int           uvOff   = static_cast<int>(((desc >> 8) & 0xF) * 4);
            const int           skinOff = static_cast<int>(((desc >> 28) & 0xF) * 4);
            const std::uint32_t vflags  = static_cast<std::uint32_t>((desc >> 44) & 0xFFF);
            const int           n       = static_cast<int>(sp->vertexCount);
            if (!(vflags & 0x40) || stride <= 0 || skinOff < 12 || skinOff + 12 > stride) {
                std::snprintf(o.why, sizeof o.why, "its vertex layout is not positions + skin (desc 0x%016llX)", static_cast<unsigned long long>(desc));
                return false;
            }
            if (n < 1 || n > 65535) return TubeNo(o, "its point count is out of range");
            const std::size_t bytes = static_cast<std::size_t>(n) * stride;
            std::uint8_t*     raw0  = nullptr;
            void*             vbOld = nullptr;
            std::memcpy(&raw0, reinterpret_cast<const std::uint8_t*>(tri0) + 0x20, 8);
            std::memcpy(&vbOld, reinterpret_cast<const std::uint8_t*>(tri0) + 0x00, 8);
            if (!raw0 || !ExtentReadable(raw0, bytes)) return TubeNo(o, "its group 0's CPU copy is missing / not readable over n x stride");
            for (int p = 0; p < np; ++p) {
                const auto& pp  = sp->partitions[p];
                auto*       tri = pp.buffData;
                if (!tri) return TubeNo(o, "a group of it has no buffer data");
                std::uint64_t d = 0, td = 0;
                std::memcpy(&d, &pp.vertexDesc, 8);
                std::memcpy(&td, reinterpret_cast<const std::uint8_t*>(tri) + 0x10, 8);
                if (d != desc || td != desc) return TubeNo(o, "a group of it has another vertex descriptor");
                std::uint8_t* rw = nullptr;
                void*         vb = nullptr;
                std::memcpy(&rw, reinterpret_cast<const std::uint8_t*>(tri) + 0x20, 8);
                std::memcpy(&vb, reinterpret_cast<const std::uint8_t*>(tri) + 0x00, 8);
                if (!rw || !ExtentReadable(rw, bytes)) return TubeNo(o, "a group's CPU copy is missing / not readable over n x stride");
                if (rw != raw0 && std::memcmp(rw, raw0, bytes) != 0) return TubeNo(o, "a group's CPU copy differs from group 0's");
                if (vb != vbOld) return TubeNo(o, "a group draws from another vertex buffer than group 0");
            }
            const M::Target tgt{ n, stride, uvOff, skinOff, nb, raw0, names };
            Alloc a;
            a.cover = RE::malloc(static_cast<std::size_t>(n));
            if (!a.cover) return TubeNo(o, "allocation (the groups' cover)");
            std::memset(a.cover, 0, static_cast<std::size_t>(n));
            for (int p = 0; p < np; ++p)
                if (const char* why = M::GroupCheck(tgt, GroupOf(sp->partitions[p]), np, static_cast<std::uint8_t*>(a.cover))) {
                    a.FreeAll();
                    std::snprintf(o.why, sizeof o.why, "group %d: %s", p, why);
                    return false;
                }
            if (const char* why = M::GroupCover(static_cast<const std::uint8_t*>(a.cover), n, nullptr)) { a.FreeAll(); return TubeNo(o, why); }
            D3D11_BUFFER_DESC bdesc{};
            void*             devOld = nullptr;
            auto*             rnd    = RE::BSGraphics::Renderer::GetSingleton();
            void*             dev    = rnd ? static_cast<void*>(rnd->GetRuntimeData().forwarder) : nullptr;
            if (vbOld) {
                if (!BufferDescSeh(vbOld, &bdesc, &devOld)) { a.FreeAll(); return TubeNo(o, "its vertex buffer's description could not be read"); }
                if (bdesc.ByteWidth != bytes) { a.FreeAll(); return TubeNo(o, "its vertex buffer is not n x stride bytes"); }
                if (ComRefSeh(vbOld) != static_cast<std::uint32_t>(np)) { a.FreeAll(); return TubeNo(o, "its vertex buffer has another holder than its groups - a hidden holder"); }
                if (!dev) { a.FreeAll(); return TubeNo(o, "the renderer's device is not available"); }
            }
            a.scratch = RE::malloc(bytes);
            a.edited  = RE::malloc(static_cast<std::size_t>(n));
            if (!a.scratch || !a.edited) { a.FreeAll(); return TubeNo(o, "allocation (the work buffers)"); }
            std::memcpy(a.scratch, raw0, bytes);
            std::memset(a.edited, 0, static_cast<std::size_t>(n));
            auto*          scratch = static_cast<std::uint8_t*>(a.scratch);
            auto*          edited  = static_cast<std::uint8_t*>(a.edited);
            POS::TubeStats st;
            const char*    aw = POS::ApplyTube(g_omap, a_tb, tgt, scratch, edited, a_skin, st, g_orfTol);
            o.close = st.close; o.closeMax = st.closeMax;
            o.rows = st.rows; o.written = st.written; o.mismatch = st.mismatch; o.firstBad = st.firstBad; o.edge = st.edge; o.sewn = st.sewn; o.inner = st.inner; o.bad = st.bad;
            for (int k = 0; k < POS::kBones; ++k) o.per[k] = st.perBone[k];
            if (aw) {
                a.FreeAll();
                if (st.bad) std::snprintf(o.why, sizeof o.why, "%s (%d of %d pairs; the first: %s %d <-> %d)", aw, st.bad, st.edge + st.sewn + st.inner,
                                          st.firstBadKind == 0 ? "her skin point / its point" : "its points", st.firstBadA, st.firstBadB);
                else Copy(o.why, sizeof o.why, aw);
                return false;
            }
            M::Target tf = tgt;
            tf.vdata     = scratch;
            M::SlotPlan sl;
            M::MakeSlotPlan(tf, a_tb.np, sl);
            if (sl.reused != 0 || sl.total != nb + a_tb.np) { a.FreeAll(); return TubeNo(o, "its skin names Soft_* bones (no slot is re-used on an inner mesh)"); }
            const M::Target tz{ n, stride, uvOff, skinOff, nb, scratch, names };
            a.lists = RE::malloc(static_cast<std::size_t>(np) * M::kMaxCols * sizeof(std::uint16_t) + static_cast<std::size_t>(np) * sizeof(int));
            if (!a.lists) { a.FreeAll(); return TubeNo(o, "allocation (the groups' lists)"); }
            auto* lists = static_cast<std::uint16_t*>(a.lists);
            auto* cnt   = reinterpret_cast<int*>(lists + static_cast<std::size_t>(np) * M::kMaxCols);
            for (int p = 0; p < np; ++p) {
                const M::GroupIn g    = GroupOf(sp->partitions[p]);
                std::uint16_t*   list = lists + static_cast<std::size_t>(p) * M::kMaxCols;
                cnt[p]                = M::GroupList(g, sl, list);
                if (cnt[p] > kPartitionProven) { a.FreeAll(); std::snprintf(o.why, sizeof o.why, "its group %d would list %d bones, proven up to %d", p, cnt[p], kPartitionProven); return false; }
                if (const char* gw = M::GroupRowsCheck(tz, edited, g, list, cnt[p])) { a.FreeAll(); std::snprintf(o.why, sizeof o.why, "group %d: %s", p, gw); return false; }
            }
            o.listAfter = cnt[0];
            o.nbAfter   = nb + a_tb.np;
            o.np        = a_tb.np;
            if (r.level < 2) {
                a.FreeAll();
                o.result = 1;
                return true;
            }

            const int nn = nb + a_tb.np;
            a.boneData = RE::malloc(static_cast<std::size_t>(nn) * 0x70);
            a.bones    = RE::malloc(static_cast<std::size_t>(nn) * sizeof(void*));
            a.bwt      = RE::malloc(static_cast<std::size_t>(nn) * sizeof(void*));
            a.partArr  = RE::malloc(static_cast<std::size_t>(np) * sizeof(void*));
            if (!a.boneData || !a.bones || !a.bwt || !a.partArr) { a.FreeAll(); return TubeNo(o, "allocation (the new arrays) - nothing swapped"); }
            auto** partNew = static_cast<void**>(a.partArr);
            a.nPart        = np;
            for (int p = 0; p < np; ++p) partNew[p] = nullptr;
            for (int p = 0; p < np; ++p) {
                partNew[p] = RE::malloc(static_cast<std::size_t>(cnt[p]) * sizeof(std::uint16_t));
                if (!partNew[p]) { a.FreeAll(); return TubeNo(o, "allocation (a group's new list) - nothing swapped"); }
                std::memcpy(partNew[p], lists + static_cast<std::size_t>(p) * M::kMaxCols, static_cast<std::size_t>(cnt[p]) * sizeof(std::uint16_t));
            }
            const std::uint8_t* oldBD = static_cast<const std::uint8_t*>(static_cast<const void*>(sd->boneData));
            if (!oldBD || !ExtentReadable(oldBD, static_cast<std::size_t>(nb) * 0x70)) { a.FreeAll(); return TubeNo(o, "its old bone data is not readable at 0x70 x n"); }
            auto* nbd = static_cast<std::uint8_t*>(a.boneData);
            std::memcpy(nbd, oldBD, static_cast<std::size_t>(nb) * 0x70);
            for (int j = 0; j < a_tb.np; ++j)
                POS::BoneRecord(a_pel13, g_omap.rest[a_tb.k25[j]], tgt, scratch, edited, nb + j, nbd + static_cast<std::size_t>(nb + j) * 0x70);
            auto** nbones = static_cast<RE::NiAVObject**>(a.bones);
            auto** nbwt   = static_cast<const RE::NiTransform**>(a.bwt);
            for (int b = 0; b < nb; ++b) { nbones[b] = si->bones[b]; nbwt[b] = si->boneWorldTransforms ? si->boneWorldTransforms[b] : nullptr; }
            void* vbNew = nullptr;
            if (vbOld) {
                long hr = 0;
                if (!CreateSeh(dev, &bdesc, scratch, &vbNew, &hr)) { a.FreeAll(); std::snprintf(o.why, sizeof o.why, "the new vertex buffer could not be made (hr 0x%08lX) - nothing swapped", hr); return false; }
            }

            RE::NiNode*     made[POS::kBones]{};
            RE::NiAVObject* use[POS::kBones]{};
            int             nMade = 0;
            bool            fail  = false;
            for (int j = 0; j < a_tb.np && !fail; ++j) {
                const std::string& bnm = g_omap.bone[a_tb.k25[j]];
                auto&              ch  = a_root->GetChildren();
                for (std::uint32_t i = 0; i < ch.size() && !use[j]; ++i)
                    if (ch[i] && ch[i]->name.c_str() && POS::NameEq(ch[i]->name.c_str(), bnm)) use[j] = ch[i].get();
                if (use[j]) continue;
                RE::NiNode* nd = RE::NiNode::Create(0);
                if (!nd) { fail = true; break; }
                nd->IncRefCount();
                made[nMade++] = nd;
                float x13[13];
                POS::SkinToBone(a_pel13, g_omap.rest[a_tb.k25[j]], x13);
                nd->name = RE::BSFixedString(bnm.c_str());
                NiOf(M::Inverse(M::XfFrom13(x13)), nd->local);
                nd->world      = nd->local;
                nd->GetFlags() = si->bones[0]->GetFlags();
                use[j]         = nd;
            }
            const char* held = !fail && r.stored ? SkinHeld(si, sd, sp) : nullptr;
            if (fail || held) {
                for (int i = 0; i < nMade; ++i) made[i]->DecRefCount();
                if (vbNew) static_cast<::IUnknown*>(vbNew)->Release();
                a.FreeAll();
                return TubeNo(o, held ? held : "a node could not be made (NiNode::Create returned null) - nothing swapped");
            }
            for (int j = 0; j < a_tb.np; ++j) { nbones[nb + j] = use[j]; nbwt[nb + j] = &use[j]->world; }

            for (int i = 0; i < nMade; ++i) a_root->AttachChild(made[i], true);
            for (int i = 0; i < nMade; ++i) made[i]->DecRefCount();
            si->boneWorldTransforms = nbwt;
            si->bones               = nbones;
            sd->boneData            = reinterpret_cast<RE::NiSkinData::BoneData*>(nbd);
            sd->bones               = static_cast<std::uint32_t>(nn);
            for (int p = 0; p < np; ++p) {
                auto& part    = sp->partitions[p];
                part.bones    = static_cast<std::uint16_t*>(partNew[p]);
                part.numBones = static_cast<std::uint16_t>(cnt[p]);
            }
            M::WeightNorm wn;
            for (int p = 0; p < np; ++p) {
                auto& part = sp->partitions[p];
                M::GroupRows(tz, edited, GroupOf(part), lists + static_cast<std::size_t>(p) * M::kMaxCols, cnt[p], part.weights, part.bonePalette, &wn);
            }
            M::CopyGroupsRaw(np, scratch, bytes, [&](int p) {
                std::uint8_t* rw = nullptr;
                std::memcpy(&rw, reinterpret_cast<const std::uint8_t*>(sp->partitions[p].buffData) + 0x20, 8);
                return rw;
            });
            if (vbNew)
                M::SwapGroupsVb(
                    np, vbOld, vbNew,
                    [&](int p) {
                        void* vb = nullptr;
                        std::memcpy(&vb, reinterpret_cast<const std::uint8_t*>(sp->partitions[p].buffData) + 0x00, 8);
                        return vb;
                    },
                    [&](int p, void* x) { std::memcpy(reinterpret_cast<std::uint8_t*>(sp->partitions[p].buffData) + 0x00, &x, 8); },
                    [](void* x) { static_cast<::IUnknown*>(x)->AddRef(); }, [](void* x) { static_cast<::IUnknown*>(x)->Release(); });
            a.boneData = a.bones = a.bwt = nullptr;
            a.nPart    = 0;
            a.FreeAll();
            o.made   = nMade;
            o.reused = a_tb.np - nMade;
            o.result = 2;
            return true;
        }
        __declspec(noinline) void TubeImpl(RE::NiNode* a_root, Rec& r) {
            if (!g_tube || !g_orf || r.kind != kBody || !r.orOn || r.orVar < 0 || r.orVar >= static_cast<int>(g_omap.var.size())) return;
            int ix[4]{};
            int nt = 0;
            for (std::size_t i = 0; i < g_omap.tube.size() && nt < 4; ++i)
                if (g_omap.tube[i].variant == r.orVar) ix[nt++] = static_cast<int>(i);
            if (!nt) return;
            r.tbOn = 1;
            r.tbN  = nt;
            for (int t = 0; t < nt; ++t) Copy(r.tb[t].shape, sizeof r.tb[t].shape, g_omap.tube[static_cast<std::size_t>(ix[t])].shape.c_str());
            const bool dry = r.level < 2;
            if (!(dry ? r.orResult == 1 : r.orResult == 2)) {
                for (int t = 0; t < nt; ++t)
                    Copy(r.tb[t].why, sizeof r.tb[t].why, "her skin's opening rows were not written on this file (its OWNSKIN ORIFICE line says why) - the inner mesh follows the skin, never alone");
                return;
            }

            RE::BSTriShape* body   = nullptr;
            int             nBody  = 0;
            int             budget = 4096;
            WalkRaw(a_root, 0, budget, [&](RE::NiAVObject* x) {
                auto* g = x->AsGeometry();
                if (!g) return true;
                auto& gx = g->GetGeometryRuntimeData();
                auto* si = gx.skinInstance.get();
                if (!si || g->GetType().get() != RE::BSGeometry::Type::kTriShape || !gx.shaderProperty.get()) return false;
                auto* sd = si->skinData.get();
                if (!sd || !si->bones || sd->bones == 0 || sd->bones > 1024) return false;
                for (std::uint32_t b = 0; b < sd->bones; ++b)
                    if (si->bones[b] && NameIs(si->bones[b]->name.c_str(), kSpine2)) { body = static_cast<RE::BSTriShape*>(g); ++nBody; break; }
                return false;
            });
            const char*   sw = nullptr;
            const char*   snames[256]{};
            POS::SkinView sv;
            float         pel13[13]{};
            if (nBody != 1 || !body) sw = "her skin shape is not found again (exactly 1 drawn skinned shape listing NPC Spine2 [Spn2])";
            else {
                auto& gb = body->GetGeometryRuntimeData();
                auto* si = gb.skinInstance.get();
                auto* sd = si ? si->skinData.get() : nullptr;
                auto* sp = si ? si->skinPartition.get() : nullptr;
                if (!si || !sd || !sp || !si->bones || sd->bones == 0 || sd->bones > 255 || sp->numPartitions < 1 || !sp->partitions[0].buffData) sw = "her skin is not whole now";
                else if (static_cast<int>(sp->vertexCount) != r.n || r.stride <= 0 || r.skinOff < 12 || r.skinOff + 12 > r.stride) sw = "her skin's point count / layout is not the one written";
                else {
                    int pi = -1;
                    for (std::uint32_t b = 0; b < sd->bones && !sw; ++b) {
                        RE::NiAVObject* bn = si->bones[b];
                        if (!bn || !bn->name.c_str()) sw = "a skin bone of hers has no node / no name";
                        else {
                            snames[b] = bn->name.c_str();
                            if (pi < 0 && NameIs(snames[b], kPelvisBone)) pi = static_cast<int>(b);
                        }
                    }
                    const auto*   bd  = static_cast<const std::uint8_t*>(static_cast<const void*>(sd->boneData));
                    std::uint8_t* raw = nullptr;
                    std::memcpy(&raw, reinterpret_cast<const std::uint8_t*>(sp->partitions[0].buffData) + 0x20, 8);
                    if (!sw && pi < 0) sw = "her skin has no NPC Pelvis [Pelv] (the inner meshes' bind)";
                    else if (!sw && (!bd || !ExtentReadable(bd, static_cast<std::size_t>(sd->bones) * 0x70))) sw = "her skin's bone data is not readable";
                    else if (!sw && (!raw || !ExtentReadable(raw, static_cast<std::size_t>(r.n) * r.stride))) sw = "her skin's CPU copy is not readable";
                    if (!sw) {
                        std::memcpy(pel13, bd + static_cast<std::size_t>(pi) * 0x70, 52);
                        if (!M::XfFinite(M::XfFrom13(pel13))) sw = "her NPC Pelvis' bind is not a number";
                        sv.n       = r.n;
                        sv.stride  = r.stride;
                        sv.skinOff = r.skinOff;
                        sv.nb      = static_cast<int>(sd->bones);
                        sv.names   = snames;
                        sv.block   = raw;
                    }
                }
            }
            for (int t = 0; t < nt; ++t) {
                const auto t1 = std::chrono::steady_clock::now();
                if (sw) Copy(r.tb[t].why, sizeof r.tb[t].why, sw);
                else TubeOne(a_root, r, g_omap.tube[static_cast<std::size_t>(ix[t])], dry ? nullptr : &sv, pel13, r.tb[t]);
                r.tb[t].ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t1).count();
            }
        }
        bool BodySeh(RE::NiNode* a_root, Rec* a_r) {
            __try {
                BodyImpl(a_root, *a_r);
                if (a_r->goAll) BodyAll(a_root, *a_r);
                TubeImpl(a_root, *a_r);
                return true;
            } __except (PpbDecal::NameSehFilter(GetExceptionCode())) {
                return false;
            }
        }

        struct GtTree {
            using Obj = RE::NiAVObject;
            int         End(Obj* a_n) { auto* nd = a_n->AsNode(); return nd ? static_cast<int>(nd->GetChildren().free_idx()) : 0; }
            Obj*        At(Obj* a_n, int a_i) { return a_n->AsNode()->GetChildren()[static_cast<std::uint16_t>(a_i)].get(); }
            const char* NameOf(Obj* a_n) { return a_n->name.c_str(); }
            bool        IsNode(Obj* a_n) { return a_n->AsNode() != nullptr; }
            void        Hold(Obj* a_n) { a_n->IncRefCount(); }
            void        Drop(Obj* a_n) { a_n->DecRefCount(); }
            void        Detach(Obj* a_p, Obj* a_c) { a_p->AsNode()->DetachChild(a_c); }
            void        AttachFirst(Obj* a_p, Obj* a_c) { a_p->AsNode()->AttachChild(a_c, true); }
        };
        template <class F>
        void WalkUsed(RE::NiAVObject* a_o, int a_depth, int& a_budget, F&& a_fn) {
            if (!a_o || a_depth > 64 || --a_budget < 0) return;
            if (!a_fn(a_o)) return;
            if (auto* nd = a_o->AsNode()) {
                auto& ch = nd->GetChildren();
                for (std::uint32_t i = 0; i < ch.free_idx(); ++i) WalkUsed(ch[static_cast<std::uint16_t>(i)].get(), a_depth + 1, a_budget, a_fn);
            }
        }
        bool SoftNodeIn(RE::NiNode* a_root) {
            bool yes    = false;
            int  budget = 20000;
            WalkUsed(a_root, 0, budget, [&](RE::NiAVObject* o) {
                yes = yes || GtPieces::IsSoft(o->name.c_str());
                return !yes;
            });
            return yes;
        }

        bool PointsOf(const RE::NiSkinInstance* a_si, int a_nb, bool* a_weighted) {
            const auto* sp = a_si->skinPartition.get();
            if (!sp || sp->numPartitions == 0 || !sp->partitions[0].buffData) return false;
            std::uint64_t desc = 0;
            std::memcpy(&desc, &sp->partitions[0].vertexDesc, 8);
            const std::size_t   stride  = static_cast<std::size_t>((desc & 0xF) * 4);
            const std::size_t   skinOff = static_cast<std::size_t>(((desc >> 28) & 0xF) * 4);
            const std::uint32_t vflags  = static_cast<std::uint32_t>((desc >> 44) & 0xFFF);
            const std::size_t   n       = sp->vertexCount;
            if (!(vflags & 0x40) || stride == 0 || skinOff + 12 > stride || n < 1 || n > 65535) return false;
            const std::uint8_t* raw = nullptr;
            std::memcpy(&raw, reinterpret_cast<const std::uint8_t*>(sp->partitions[0].buffData) + 0x20, 8);
            if (!raw || !ExtentReadable(raw, n * stride)) return false;
            for (std::size_t v = 0; v < n; ++v) {
                const std::uint8_t* sk = raw + v * stride + skinOff;
                for (int q = 0; q < 4; ++q) {
                    if (!(sk[2 * q] | sk[2 * q + 1])) continue;
                    if (sk[8 + q] >= a_nb) return false;
                    a_weighted[sk[8 + q]] = true;
                }
            }
            return true;
        }

        struct SmpFile {
            std::string              path;
            bool                     read{ false };
            std::vector<std::string> shapes;
            bool                     Names(const char* a_n) const {
                return std::any_of(shapes.begin(), shapes.end(), [&](const std::string& s) { return GtPieces::SameName(s.c_str(), a_n); });
            }
        };
        SRWLOCK                               g_smpLock = SRWLOCK_INIT;
        std::vector<std::unique_ptr<SmpFile>> g_smp;
        const SmpFile& SmpOf(const char* a_path) {
            std::string p(a_path);
            for (char& c : p) c = c == '/' ? '\\' : static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            const auto find = [&]() -> const SmpFile* {
                for (const auto& f : g_smp)
                    if (f->path == p) return f.get();
                return nullptr;
            };
            ::AcquireSRWLockShared(&g_smpLock);
            const SmpFile* f = find();
            ::ReleaseSRWLockShared(&g_smpLock);
            if (f) return *f;
            auto                      n = std::make_unique<SmpFile>();
            std::vector<std::uint8_t> b;
            n->path = p;
            n->read = GameFile::ReadLoose(p, b) || GameFile::Read(p, b);
            if (n->read) GtPieces::PhysicsShapes(reinterpret_cast<const char*>(b.data()), b.size(), n->shapes);
            ::AcquireSRWLockExclusive(&g_smpLock);
            f = find();
            if (!f) {
                g_smp.push_back(std::move(n));
                f = g_smp.back().get();
            }
            ::ReleaseSRWLockExclusive(&g_smpLock);
            return *f;
        }
        const char* SmpPathOf(RE::NiNode* a_root) {
            for (std::uint16_t i = 0; a_root->extra && i < a_root->extraDataSize; ++i) {
                auto* s = netimmerse_cast<RE::NiStringExtraData*>(a_root->extra[i]);
                if (s && s->value && GtPieces::SameName(s->name.c_str(), "HDT Skinned Mesh Physics Object")) return s->value;
            }
            return nullptr;
        }
        bool DrawnShape(RE::BSGeometry* a_g) { return a_g->GetGeometryRuntimeData().shaderProperty.get() != nullptr; }
        bool NamesSoft(RE::BSGeometry* a_g) {
            const auto* si = a_g->GetGeometryRuntimeData().skinInstance.get();
            const auto* sd = si ? si->skinData.get() : nullptr;
            for (std::uint32_t b = 0; sd && si->bones && b < sd->bones && b < 1024; ++b)
                if (si->bones[b] && GtPieces::IsSoft(si->bones[b]->name.c_str())) return true;
            return false;
        }

        bool GtPhysics(RE::NiNode* a_root, RE::BSGeometry* const* a_g, int a_n, bool* a_phys, char* a_why, std::size_t a_cap) {
            const char*    path = nullptr;
            const SmpFile* f    = nullptr;
            bool           any  = false;
            for (int g = 0; g < a_n; ++g) {
                if (!DrawnShape(a_g[g]) || !NamesSoft(a_g[g])) continue;
                if (!path) {
                    path = SmpPathOf(a_root);
                    if (!path) return false;
                    f = &SmpOf(path);
                }
                a_phys[g] = f->read && f->Names(a_g[g]->name.c_str());
                any       = any || a_phys[g];
            }
            if (any)
                std::snprintf(a_why, a_cap, "a physics shape of its own SMP file, which moves it on GT's bones (%.90s)", path);
            return any;
        }

        bool SharesData(RE::BSGeometry* const* a_g, int a_n, int a_i) {
            const auto data = [](RE::BSGeometry* g) -> const void* { const auto* si = g->GetGeometryRuntimeData().skinInstance.get(); return si ? si->skinData.get() : nullptr; };
            for (int g = 0; g < a_n; ++g)
                if (data(a_g[g]) && data(a_g[g]) == data(a_g[a_i]) && DrawnShape(a_g[g]) != DrawnShape(a_g[a_i])) return true;
            return false;
        }
        struct GtNodes {
            RE::NiNode* node[BreastRest::kBones]{};
            bool        made[BreastRest::kBones]{}, used[BreastRest::kBones]{};
        };

        __declspec(noinline) const char* GtShape(RE::BSGeometry* a_g, RE::NiNode* a_root, GtNodes& a_n, Rec& r) {
            namespace GP = GtPieces;
            auto& gr = a_g->GetGeometryRuntimeData();
            auto* si = gr.skinInstance.get();
            auto* sd = si ? si->skinData.get() : nullptr;
            if (!sd || !si->bones) return nullptr;
            const int   nb = static_cast<int>(sd->bones);
            const char* names[GP::kMaxBones]{};
            bool        soft   = false;
            int         spine2 = -1;
            for (int b = 0; b < nb && b < 1024; ++b) {
                const RE::NiAVObject* bn = si->bones[b];
                const char*           nm = bn ? bn->name.c_str() : nullptr;
                soft                     = soft || GP::IsSoft(nm);
                if (b >= GP::kMaxBones) continue;
                names[b] = nm;
                if (spine2 < 0 && NameIs(nm, kSpine2)) spine2 = b;
            }
            if (!soft) return nullptr;
            ++r.gpShapes;
            if (nb > GP::kMaxBones) return "its skin has more than 255 bones";
            const bool drawn = gr.shaderProperty.get() != nullptr;
            bool       weighted[GP::kMaxBones]{};
            const bool haveW = GP::NeedsPoints(names, nb, drawn) && PointsOf(si, nb, weighted);
            GP::Plan   plan;
            GP::Make(names, nb, drawn, spine2, haveW ? weighted : nullptr, plan);
            if (plan.why) return plan.why;
            if (r.stored) {
                const auto* sp = si->skinPartition.get();
                if (!sp) return "its skin has no group";
                if (const char* held = SkinHeld(si, sd, sp)) return held;
            }
            auto* rec = reinterpret_cast<std::uint8_t*>(static_cast<void*>(sd->boneData));
            if (!rec || !ExtentReadable(rec, static_cast<std::size_t>(nb) * GP::kRecBytes)) return "its bone data is not readable at 0x70 x n";
            const auto at = [&](int b) { return rec + static_cast<std::size_t>(b) * GP::kRecBytes; };
            if (!drawn) {
                for (int b = 0; b < nb; ++b) {
                    if (plan.to[b] != GP::kSpine) continue;
                    si->bones[b] = si->bones[spine2];
                    if (si->boneWorldTransforms) si->boneWorldTransforms[b] = si->boneWorldTransforms[spine2];
                    GP::TakeRecord(at(b), at(spine2));
                }
                ++r.gpHidden;
                r.gpSpine += plan.spine;
                return nullptr;
            }

            float sv[13];
            for (int i = 0; i < 3; ++i)
                for (int j = 0; j < 3; ++j) sv[3 * i + j] = sd->rootParentToSkin.rotate.entry[i][j];
            sv[9] = sd->rootParentToSkin.translate.x; sv[10] = sd->rootParentToSkin.translate.y; sv[11] = sd->rootParentToSkin.translate.z;
            sv[12] = sd->rootParentToSkin.scale;
            const GP::Bind space = GP::From13(sv);
            bool           write[GP::kMaxBones]{}, root[GP::kMaxBones]{};
            for (int b = 0; b < nb; ++b) {
                if (plan.to[b] < 0) continue;
                root[b] = GP::Parse(names[b]).kind == GP::Kind::kRoot;
                if (root[b]) { write[b] = true; continue; }
                float v[13];
                std::memcpy(v, at(b), sizeof v);
                GP::Bind   rest;
                double     gap = 0.0;
                const auto is  = GP::CheckBind(plan.to[b], v, space, rest, gap);
                r.gpGap        = (std::max)(r.gpGap, static_cast<float>((std::min)(gap, 1e6)));
                if (is == GP::BindIs::kLeave) return "its skin space is not the model space and its breast bones are not bound at their rest there";
                write[b] = is == GP::BindIs::kWrite;
            }

            for (int b = 0; b < nb; ++b) {
                const int k = plan.to[b];
                if (k < 0 || a_n.node[k]) continue;
                RE::NiNode* nd = RE::NiNode::Create(0);
                if (!nd) return "a node could not be made (NiNode::Create returned null)";
                nd->IncRefCount();
                const RE::NiAVObject* old = si->bones[b];

                RE::NiAVObject const* path[64];
                int                   np = 0;
                const RE::NiAVObject* q  = old;
                for (; q && q != a_root && np < 64; q = q->parent) path[np++] = q;
                M::Xf x;
                if (!write[b] && q == a_root) {
                    for (int i = np - 1; i >= 0; --i) x = M::Compose(x, XfOf(path[i]->local));
                } else {
                    float rv[13];
                    GP::To13(GP::RestBind(k), rv);
                    x = M::Inverse(M::XfFrom13(rv));
                }
                nd->name = RE::BSFixedString(BreastRest::kRest[k].name);
                NiOf(x, nd->local);
                nd->world      = nd->local;
                nd->GetFlags() = old->GetFlags();
                a_n.node[k]    = nd;
                a_n.made[k]    = true;
            }
            for (int b = 0; b < nb; ++b) {
                const int k = plan.to[b];
                if (k < 0) continue;
                si->bones[b] = a_n.node[k];
                if (si->boneWorldTransforms) si->boneWorldTransforms[b] = &a_n.node[k]->world;
                if (write[b]) {
                    GP::WriteBind(at(b), GP::RestBindIn(k, space));
                    r.gpBinds += root[b] ? 0 : 1;
                }
                a_n.used[k] = true;
            }
            ++r.gpDrawn;
            r.gpTwins += plan.twins;
            r.gpRoots += plan.roots;
            if (!r.shape[0]) Copy(r.shape, sizeof r.shape, a_g->name.c_str());
            return nullptr;
        }
        __declspec(noinline) void GtPieceImpl(RE::NiNode* a_root, Rec& r) {
            const auto      t0 = std::chrono::steady_clock::now();
            RE::BSGeometry* geo[256];
            int             nGeo = 0, skins = 0, budget = 20000;
            bool            anim = false;
            WalkUsed(a_root, 0, budget, [&](RE::NiAVObject* o) {
                anim    = anim || o->controllers.get() != nullptr;
                auto* g = o->AsGeometry();
                if (!g) return true;
                if (g->GetGeometryRuntimeData().skinInstance.get()) {
                    ++skins;
                    if (nGeo < 256) geo[nGeo++] = g;
                }
                return false;
            });
            if (skins == 0) return;
            GtNodes pn;
            {
                auto& ch = a_root->GetChildren();
                for (std::uint32_t i = 0; i < ch.free_idx(); ++i)
                    if (auto* c = ch[static_cast<std::uint16_t>(i)].get())
                        if (auto* nd = c->AsNode())
                            if (const int k = BreastRest::IndexOf(nd->name.c_str()); k >= 0 && !pn.node[k]) pn.node[k] = nd;
            }
            const auto left = [&](int g, const char* why) {
                if (r.gpLeft++ == 0) {
                    Copy(r.why, sizeof r.why, why);
                    Copy(r.gpLeft1, sizeof r.gpLeft1, geo[g]->name.c_str());
                }
            };
            bool       phys[256]{};
            char       physWhy[200]{};
            const bool sim = GtPhysics(a_root, geo, nGeo, phys, physWhy, sizeof physWhy);
            for (int g = 0; sim && g < nGeo; ++g)
                if (phys[g]) { ++r.gpShapes; left(g, physWhy); }
            for (int g = 0; g < nGeo; ++g) {
                if (phys[g]) continue;
                const char* stay = nullptr;
                if (sim && !DrawnShape(geo[g])) stay = "a hidden shape of the physics that stays on GT's bones";
                else if (SharesData(geo, nGeo, g)) stay = "a drawn and a hidden shape of the file share one skin data";
                if (stay && NamesSoft(geo[g])) { ++r.gpShapes; left(g, stay); }
                else if (stay) continue;
                else if (const char* why = GtShape(geo[g], a_root, pn, r)) left(g, why);
            }
            for (int k = 0; k < BreastRest::kBones; ++k) {
                if (!pn.made[k]) continue;
                if (pn.used[k]) {
                    a_root->AttachChild(pn.node[k], true);
                    ++r.gpMade;
                }
                pn.node[k]->DecRefCount();
            }

            bool named = skins > nGeo || budget < 0;
            for (int g = 0; g < nGeo && !named; ++g) {
                const auto* si = geo[g]->GetGeometryRuntimeData().skinInstance.get();
                const auto* sd = si ? si->skinData.get() : nullptr;
                for (std::uint32_t b = 0; sd && si->bones && b < sd->bones && b < 1024 && !named; ++b) named = si->bones[b] && GtPieces::IsSoft(si->bones[b]->name.c_str());
                if (!named && si && PpbDecal::PlausiblePtr(si->rootParent)) named = GtPieces::IsSoft(si->rootParent->name.c_str());
            }
            GtTree tree;
            if (!named && !anim) GtPieces::TakeOut(tree, a_root, 0, r.gpOut);
            r.gpAnim = anim ? 1 : 0;
            r.gpStay = GtPieces::CountSoft(tree, a_root, 0);
            r.result = r.gpDrawn || r.gpHidden || r.gpOut ? 2 : 0;
            r.ms     = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        }
        bool SoftNodeSeh(RE::NiNode* a_root) {
            __try {
                return SoftNodeIn(a_root);
            } __except (PpbDecal::NameSehFilter(GetExceptionCode())) {
                return false;
            }
        }
        bool GtPieceSeh(RE::NiNode* a_root, Rec* a_r) {
            __try {
                GtPieceImpl(a_root, *a_r);
                return true;
            } __except (PpbDecal::NameSehFilter(GetExceptionCode())) {
                return false;
            }
        }

        __declspec(noinline) void GtPieceRun(RE::NiNode* a_root, const char* a_lower, int a_level, bool a_stored) {
            if (a_level < 2 || !g_gtPieces || !PpbDecal::PlausiblePtr(a_root) || !SoftNodeSeh(a_root)) return;
            const char* base = std::strrchr(a_lower, '/');
            if (std::strncmp(base ? base + 1 : a_lower, "skeleton", 8) == 0 || ChildSkin(a_lower)) return;
            Rec r;
            r.kind   = kPiece;
            r.level  = static_cast<std::uint8_t>(a_level);
            r.tid    = ::GetCurrentThreadId();
            r.onMain = r.tid == g_mainTid ? 1 : 0;
            r.seq    = g_seq.fetch_add(1, std::memory_order_relaxed) + 1;
            r.stored = a_stored ? 1 : 0;
            Copy(r.path, sizeof r.path, a_lower);
            if (InPaths(g_gtLeave.load(std::memory_order_acquire), a_lower)) {
                r.gpWhole = 1;
                Queue(r);
                return;
            }
            if (!GtPieceSeh(a_root, &r)) {
                ++r.gpLeft;
                if (r.why[0] == '\0') Copy(r.why, sizeof r.why, "a fault inside the GT piece's pass (caught)");
            }
            if (r.gpShapes || r.gpOut || r.gpLeft) Queue(r);
        }

        std::vector<GtBones::Node> g_gtNode[2];
        std::atomic<int>           g_gtBones{ 0 };
        __declspec(noinline) void GtGraftImpl(RE::NiNode* a_root, const std::vector<GtBones::Node>& a_l, Rec& r) {
            const auto                 t0 = std::chrono::steady_clock::now();
            const int                  n  = static_cast<int>(a_l.size());
            const auto                 there = std::make_unique<bool[]>(a_l.size()), has = std::make_unique<bool[]>(a_l.size());
            std::vector<RE::NiNode*>   under(a_l.size());
            std::vector<RE::NiNode*>   made(a_l.size()), up(a_l.size());
            std::vector<GtBones::Add>  add(a_l.size());
            int                        budget = 20000;
            WalkUsed(a_root, 0, budget, [&](RE::NiAVObject* o) {
                const char* nm = o->name.c_str();
                for (int i = 0; nm && i < n; ++i) {
                    there[i] = there[i] || GtPieces::SameName(nm, a_l[static_cast<std::size_t>(i)].name.c_str());
                    if (!under[i] && GtPieces::SameName(nm, a_l[static_cast<std::size_t>(i)].parent.c_str())) under[i] = o->AsNode();
                    has[i] = under[i] != nullptr;
                }
                return true;
            });
            if (budget < 0) { Copy(r.why, sizeof r.why, "the tree has more than 20,000 nodes"); return; }
            const int k = GtBones::Choose(a_l.data(), n, there.get(), has.get(), r.gbBreast != 0, add.data());
            for (int i = 0; i < n; ++i) {
                r.gbThere += there[i] ? 1 : 0;
                r.gbLost += !there[i] && (r.gbBreast || a_l[static_cast<std::size_t>(i)].kind != GtBones::Kind::kBreast) ? 1 : 0;
            }
            r.gbLost -= k;

            int nMade = 0;
            for (; nMade < k; ++nMade) {
                RE::NiNode* nd = RE::NiNode::Create(0);
                if (!nd) break;
                nd->IncRefCount();
                made[nMade] = nd;
            }
            if (nMade < k) {
                for (int i = 0; i < nMade; ++i) made[i]->DecRefCount();
                Copy(r.why, sizeof r.why, "a node could not be made (NiNode::Create returned null) - nothing attached");
                return;
            }
            for (int i = 0; i < k; ++i) {
                const auto& g = a_l[static_cast<std::size_t>(add[i].node)];
                up[i]         = add[i].under < 0 ? under[add[i].node] : made[add[i].under];
                made[i]->name = RE::BSFixedString(g.name.c_str());
                NiOf(M::XfFrom13(g.v), made[i]->local);
                NiOf(M::Compose(XfOf(up[i]->world), M::XfFrom13(g.v)), made[i]->world);
                made[i]->GetFlags() = static_cast<RE::NiAVObject::Flag>(g.flags);
            }
            for (int i = 0; i < k; ++i) up[i]->AttachChild(made[i], true);
            for (int i = 0; i < k; ++i) made[i]->DecRefCount();
            r.gbAdded = k;
            r.result  = 2;
            r.ms      = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        }
        bool GtGraftSeh(RE::NiNode* a_root, const std::vector<GtBones::Node>* a_l, Rec* a_r) {
            __try {
                GtGraftImpl(a_root, *a_l, *a_r);
                return true;
            } __except (PpbDecal::NameSehFilter(GetExceptionCode())) {
                return false;
            }
        }

        __declspec(noinline) void GtGraftRun(RE::NiNode* a_root, const char* a_lower) {
            const int on = g_gtBones.load(std::memory_order_acquire);
            if (on == 0 || !GtBones::PpbFile(a_lower) || !SkeletonName(a_lower) || !PpbDecal::PlausiblePtr(a_root)) return;
            const int beast = GtBones::BeastFile(a_lower) ? 1 : 0;
            Rec       r;
            r.kind     = kGtNode;
            r.tid      = ::GetCurrentThreadId();
            r.onMain   = r.tid == g_mainTid ? 1 : 0;
            r.seq      = g_seq.fetch_add(1, std::memory_order_relaxed) + 1;
            r.gbBreast = on == 2 ? 1 : 0;
            Copy(r.path, sizeof r.path, a_lower);
            if (!GtGraftSeh(a_root, &g_gtNode[g_gtNode[beast].empty() ? 1 - beast : beast], &r) && r.why[0] == '\0') Copy(r.why, sizeof r.why, "a fault inside the pass (caught)");
            Queue(r);
        }

        struct LipFile {
            char                     path[200]{};
            std::vector<const void*> sds;
            int                      nb{ 0 };
            const LM::LipTopo*       topo{ nullptr };
            int                      cheek{ 0 };
            bool                     mesh{ false };
        };
        SRWLOCK                               g_lfLock = SRWLOCK_INIT;
        std::vector<std::unique_ptr<LipFile>> g_lipFiles;
        void LipFileAdd(const char* a_path, const void* a_sd, int a_nb, const LM::LipTopo* a_tp, int a_cheek = 0, bool a_mesh = false) {
            ::AcquireSRWLockExclusive(&g_lfLock);
            bool joined = false;
            for (auto& f : g_lipFiles)
                if (!joined && std::strcmp(f->path, a_path) == 0 && f->nb == a_nb && f->topo == a_tp && f->cheek == a_cheek) { f->sds.push_back(a_sd); joined = true; }
            if (!joined) {
                auto f = std::make_unique<LipFile>();
                Copy(f->path, sizeof f->path, a_path);
                f->sds.assign(1, a_sd);
                f->nb    = a_nb;
                f->topo  = a_tp;
                f->cheek = a_cheek;
                f->mesh  = a_mesh;
                g_lipFiles.push_back(std::move(f));
            }
            ::ReleaseSRWLockExclusive(&g_lfLock);
        }
        int LipFileOf(const void* a_sd, int* a_cheek = nullptr) {
            if (a_cheek) *a_cheek = 0;
            if (!a_sd) return -1;
            int nb = -1;
            ::AcquireSRWLockShared(&g_lfLock);
            for (auto& f : g_lipFiles)
                for (const void* p : f->sds)
                    if (p == a_sd) {
                        nb = f->nb;
                        if (a_cheek) *a_cheek = f->cheek;
                    }
            ::ReleaseSRWLockShared(&g_lfLock);
            return nb;
        }
        bool LipFilesAny() {
            ::AcquireSRWLockShared(&g_lfLock);
            const bool any = !g_lipFiles.empty();
            ::ReleaseSRWLockShared(&g_lfLock);
            return any;
        }

        struct HeadMesh { int n, nTri; std::uint64_t sum; };
        constexpr HeadMesh kHeadMesh[] = { { 996, 1706, 0x8BF8E58184DADB70ull },
                                           { 3832, 7164, 0x7F9E9E23699FD988ull } };
        constexpr double   kUvNear = 0.03;
        const LM::LipTopo* SameHeadMesh(const RE::NiSkinPartition* a_sp, const std::uint8_t* a_raw, Rec& r) {
            const HeadMesh* h = nullptr;
            for (const auto& m : kHeadMesh)
                if (m.n == r.n) h = &m;
            int                nt = 0, have = 0;
            const LM::LipTopo* tt = LM::Topos(&nt);
            const LM::LipTopo* tp = nullptr;
            for (int i = 0; i < nt; ++i)
                if (tt[i].n == r.n) tp = &tt[i];
            if (!h || !tp) return nullptr;
            std::uint64_t sum = 0;
            for (std::uint32_t p = 0; p < a_sp->numPartitions; ++p) {
                const auto&          pp = a_sp->partitions[p];
                const std::uint16_t* ix = nullptr;
                std::memcpy(&ix, reinterpret_cast<const std::uint8_t*>(pp.buffData) + 0x28, 8);
                if (!pp.triangles) continue;
                if (!ix || !ExtentReadable(ix, 6ull * pp.triangles)) return nullptr;
                sum += M::TriangleSum(ix, pp.triangles);
                have += pp.triangles;
            }
            if (have != h->nTri || sum != h->sum) return nullptr;
            double worst = 0.0;
            for (int i = 0; i < tp->count; ++i) {
                if (tp->pts[i].v >= r.n) return nullptr;
                std::uint16_t u = 0, w = 0;
                std::memcpy(&u, a_raw + static_cast<std::size_t>(tp->pts[i].v) * r.stride + r.uvOff, 2);
                std::memcpy(&w, a_raw + static_cast<std::size_t>(tp->pts[i].v) * r.stride + r.uvOff + 2, 2);
                const double d = (std::max)(std::fabs(M::HalfToDouble(u) - M::HalfToDouble(tp->pts[i].u)), std::fabs(M::HalfToDouble(w) - M::HalfToDouble(tp->pts[i].w)));
                if (!(d <= kUvNear)) return nullptr;
                worst = (std::max)(worst, d);
            }
            r.lpMesh  = 1;
            r.lpUvMax = static_cast<float>(worst);
            return tp;
        }
        __declspec(noinline) void HeadImpl(RE::NiNode* a_root, Rec& r) {
            const auto t0 = std::chrono::steady_clock::now();

            RE::BSGeometry* geo   = nullptr;
            int             budget = 4096;
            WalkRaw(a_root, 0, budget, [&](RE::NiAVObject* o) {
                auto* g = o->AsGeometry();
                if (!g) return true;
                ++r.shapes;
                auto& gr = g->GetGeometryRuntimeData();
                auto* si = gr.skinInstance.get();
                if (!si || !si->bones) return false;
                auto* sd = si->skinData.get();
                auto* sp = si->skinPartition.get();
                if (!sd || !sp || sd->bones == 0 || sd->bones > 255) return false;
                bool onHead = false;
                for (std::uint32_t b = 0; b < sd->bones && !onHead; ++b) onHead = si->bones[b] && NameIs(si->bones[b]->name.c_str(), kHeadNode);
                if (!onHead) return false;
                bool known = false;
                for (const auto& t : LM::Tables::kTopos) known = known || t.n == static_cast<int>(sp->vertexCount);
                if (known) { geo = g; ++r.lpCand; }
                return false;
            });
            if (r.lpCand != 1 || !geo) {
                std::snprintf(r.why, sizeof r.why, "%d skinned shape(s) on NPC Head with a lip table's point count (3832 KL High Poly Head / 996 vanilla; exactly 1 needed) - "
                              "another head mesh, an LE file or none", r.lpCand);
                return;
            }
            Copy(r.shape, sizeof r.shape, geo->name.c_str());
            r.lpType = static_cast<int>(geo->GetType().get());
            auto&                gr = geo->GetGeometryRuntimeData();
            RE::NiSkinInstance*  si = gr.skinInstance.get();
            RE::NiSkinData*      sd = si->skinData.get();
            RE::NiSkinPartition* sp = si->skinPartition.get();
            r.sd = sd; r.sp = sp; r.sdPart = sd->skinPartition.get();
            r.rdPresent = gr.rendererData ? 1 : 0;
            r.rcSd = sd->GetRefCount(); r.rcSi = si->GetRefCount(); r.rcSp = sp->GetRefCount();
            const int nb = static_cast<int>(sd->bones);
            r.nb    = nb;
            r.nbNew = nb + LM::kLipBones;
            if (r.sdPart && r.sdPart != sp) { Copy(r.why, sizeof r.why, "her skin data names a DIFFERENT skin partition than her skin instance"); return; }
            if (r.rdPresent) { Copy(r.why, sizeof r.why, "her head shape has its own renderer data (the lips write the partition's copy only)"); return; }
            Rd(si, 0x3C, r.numM); Rd(si, 0x40, r.numR); Rd(si, 0x44, r.alloc);
            const void* bm = nullptr; const void* pbm = nullptr;
            Rd(si, 0x48, bm); Rd(si, 0x50, pbm);
            r.bmNull = (!bm && !pbm) ? 1 : 0;
            if (r.numM || r.numR || r.alloc || !r.bmNull) { Copy(r.why, sizeof r.why, "her head skin's bone matrices already exist (it was drawn): too late to grow it"); return; }

            const char* names[256]{};
            for (int b = 0; b < nb; ++b) {
                RE::NiAVObject* bn = si->bones[b];
                if (!bn || !bn->name.c_str()) { std::snprintf(r.why, sizeof r.why, "skin bone %d has no node / no name", b); return; }
                names[b] = bn->name.c_str();
                if (std::strncmp(names[b], "PPB_Lip", 7) == 0) { Copy(r.why, sizeof r.why, "her head skin already names PPB_Lip* bones"); return; }
                if (NameIs(names[b], kHeadNode)) {
                    if (r.lpHead >= 0) { Copy(r.why, sizeof r.why, "her head skin names NPC Head twice"); return; }
                    r.lpHead = b;
                }
            }
            RE::NiNode* fileHead = r.lpHead >= 0 ? si->bones[r.lpHead]->AsNode() : nullptr;
            if (!fileHead) { Copy(r.why, sizeof r.why, "the file's own NPC Head bone is not a node"); return; }
            if (nb + LM::kLipBones > kBleOver && !g_ble) { std::snprintf(r.why, sizeof r.why, "%d bones on one shape need Bone Limit Extender - not loaded", nb + LM::kLipBones); return; }

            const int np = static_cast<int>(sp->numPartitions);
            r.nparts = r.groups = np;
            if (np < 1) { Copy(r.why, sizeof r.why, "her head skin has no group"); return; }
            for (int p = 0; p < np && p < kGroupsSaid; ++p) r.gBefore[p] = sp->partitions[p].numBones;
            r.listBefore = sp->partitions[0].numBones;
            auto* tri0 = sp->partitions[0].buffData;
            if (!tri0) { Copy(r.why, sizeof r.why, "her group 0 has no buffer data"); return; }
            std::memcpy(&r.desc, &sp->partitions[0].vertexDesc, 8);
            r.stride  = static_cast<int>((r.desc & 0xF) * 4);
            r.uvOff   = static_cast<int>(((r.desc >> 8) & 0xF) * 4);
            r.skinOff = static_cast<int>(((r.desc >> 28) & 0xF) * 4);
            const std::uint32_t vflags = static_cast<std::uint32_t>((r.desc >> 44) & 0xFFF);
            r.n = static_cast<int>(sp->vertexCount);
            if (!(vflags & 0x2) || !(vflags & 0x40) || r.stride <= 0 || r.uvOff + 4 > r.stride || r.skinOff + 12 > r.stride ||
                (r.uvOff < r.skinOff + 12 && r.skinOff < r.uvOff + 4)) {
                std::snprintf(r.why, sizeof r.why, "her head's vertex layout is not UV + skin (desc 0x%016llX)", static_cast<unsigned long long>(r.desc));
                return;
            }
            const std::size_t bytes = static_cast<std::size_t>(r.n) * r.stride;
            std::uint8_t*     raw0  = nullptr;
            void*             vbOld = nullptr;
            std::memcpy(&raw0, reinterpret_cast<const std::uint8_t*>(tri0) + 0x20, 8);
            std::memcpy(&vbOld, reinterpret_cast<const std::uint8_t*>(tri0) + 0x00, 8);
            r.vbOld = vbOld;
            if (!raw0 || !ExtentReadable(raw0, bytes)) { Copy(r.why, sizeof r.why, "her group 0's CPU copy is missing / not readable over n x stride"); return; }
            for (int p = 0; p < np; ++p) {
                const auto& pp  = sp->partitions[p];
                auto*       tri = pp.buffData;
                if (!tri) { std::snprintf(r.why, sizeof r.why, "her group %d has no buffer data", p); return; }
                std::uint64_t d = 0, td = 0;
                std::memcpy(&d, &pp.vertexDesc, 8);
                std::memcpy(&td, reinterpret_cast<const std::uint8_t*>(tri) + 0x10, 8);
                if (d != r.desc || td != r.desc) { std::snprintf(r.why, sizeof r.why, "her group %d's vertex descriptor differs from her shape's", p); return; }
                std::uint8_t* rw = nullptr;
                void*         vb = nullptr;
                std::memcpy(&rw, reinterpret_cast<const std::uint8_t*>(tri) + 0x20, 8);
                std::memcpy(&vb, reinterpret_cast<const std::uint8_t*>(tri) + 0x00, 8);
                if (!rw || !ExtentReadable(rw, bytes)) { std::snprintf(r.why, sizeof r.why, "her group %d's CPU copy is missing / not readable over n x stride", p); return; }
                if (rw != raw0 && std::memcmp(rw, raw0, bytes) != 0) { std::snprintf(r.why, sizeof r.why, "her group %d's CPU copy differs from group 0's", p); return; }
                if (vb != vbOld) { std::snprintf(r.why, sizeof r.why, "her group %d draws from another vertex buffer than group 0", p); return; }
            }
            r.sumBefore = M::Fnv(raw0, bytes);

            const LM::LipTopo* tp = LM::FindTopo(r.n, raw0, r.stride, r.uvOff, &r.lpUvBad);
            if (!tp && g_headUv && r.lpUvBad > 0) tp = SameHeadMesh(sp, raw0, r);
            if (!tp) {
                std::snprintf(r.why, sizeof r.why, "her %d points have a lip table's count but %d lip point(s) carry another UV - another head mesh: SKIP", r.n, r.lpUvBad);
                return;
            }
            Copy(r.lpTopo, sizeof r.lpTopo, tp->key);

            int                         cheekN  = 0;
            const LM::LipCheekPt* const cheekL  = LM::CheekList(tp, &cheekN);
            const int                   nCheek  = (cheekL && cheekN > 0 && (nb + LM::kLipBones + LM::kCheekBones <= kBleOver || g_ble)) ? LM::kCheekBones : 0;
            const int                   nLipAdd = LM::kLipBones + nCheek;
            r.lpCheek     = nCheek;
            r.lpCheekList = cheekN;
            r.nbNew       = nb + nLipAdd;
            const M::Target tgt{ r.n, r.stride, r.uvOff, r.skinOff, nb, raw0, names };
            Alloc a;
            a.cover = RE::malloc(static_cast<std::size_t>(r.n));
            if (!a.cover) { Copy(r.why, sizeof r.why, "allocation (the groups' cover)"); return; }
            std::memset(a.cover, 0, static_cast<std::size_t>(r.n));
            for (int p = 0; p < np; ++p)
                if (const char* why = M::GroupCheck(tgt, GroupOf(sp->partitions[p]), np, static_cast<std::uint8_t*>(a.cover), g_headPad, &r.lpRepeat)) {
                    a.FreeAll();
                    std::snprintf(r.why, sizeof r.why, "group %d: %s", p, why);
                    return;
                }
            if (const char* why = M::GroupCover(static_cast<const std::uint8_t*>(a.cover), r.n, &r.gShared)) { a.FreeAll(); Copy(r.why, sizeof r.why, why); return; }

            D3D11_BUFFER_DESC bdesc{};
            void*             devOld = nullptr;
            auto*             rnd    = RE::BSGraphics::Renderer::GetSingleton();
            void*             dev    = rnd ? static_cast<void*>(rnd->GetRuntimeData().forwarder) : nullptr;
            r.devFwd = dev;
            if (vbOld) {
                if (!BufferDescSeh(vbOld, &bdesc, &devOld)) { a.FreeAll(); Copy(r.why, sizeof r.why, "her vertex buffer's description could not be read"); return; }
                r.vbMade = 1; r.devOld = devOld; r.vbWidth = bdesc.ByteWidth; r.vbUsage = static_cast<std::uint32_t>(bdesc.Usage); r.vbCpu = bdesc.CPUAccessFlags;
                r.rcVb = ComRefSeh(vbOld);
                if (bdesc.ByteWidth != bytes) { a.FreeAll(); std::snprintf(r.why, sizeof r.why, "her vertex buffer holds %u B, not n x stride = %zu B", bdesc.ByteWidth, bytes); return; }
                if (r.rcVb != static_cast<std::uint32_t>(np)) {
                    a.FreeAll();
                    std::snprintf(r.why, sizeof r.why, "her vertex buffer has %u holders (%d expected: her %d groups) - a hidden holder", r.rcVb, np, np);
                    return;
                }
                if (!dev) { a.FreeAll(); Copy(r.why, sizeof r.why, "the renderer's device is not available"); return; }
            }

            a.scratch = RE::malloc(bytes);
            a.edited  = RE::malloc(static_cast<std::size_t>(r.n));
            if (!a.scratch || !a.edited) { a.FreeAll(); Copy(r.why, sizeof r.why, "allocation (the work buffers)"); return; }
            std::memcpy(a.scratch, raw0, bytes);
            auto* scratch = static_cast<std::uint8_t*>(a.scratch);
            auto* edited  = static_cast<std::uint8_t*>(a.edited);
            if (const char* why = LM::CombineLips(*tp, tgt, r.lpHead, scratch, edited, r.lps)) { a.FreeAll(); Copy(r.why, sizeof r.why, why); return; }
            if (nCheek)
                if (const char* why = LM::CheekSplit(cheekL, cheekN, tgt, scratch, edited, r.lcs)) { a.FreeAll(); Copy(r.why, sizeof r.why, why); return; }
            M::Target tf = tgt;
            tf.vdata     = scratch;
            M::SlotPlan sl;
            M::MakeSlotPlan(tf, nLipAdd, sl);
            r.slSoft = sl.softNamed; r.slReused = sl.reused; r.slAppended = sl.appended; r.slTotal = sl.total;
            if (sl.reused != 0 || sl.total != nb + nLipAdd) { a.FreeAll(); Copy(r.why, sizeof r.why, "her head skin names Soft_* bones (no slot is re-used on a head)"); return; }
            const M::Target tz{ r.n, r.stride, r.uvOff, r.skinOff, nb, scratch, names };
            a.lists = RE::malloc(static_cast<std::size_t>(np) * M::kMaxCols * sizeof(std::uint16_t) + static_cast<std::size_t>(np) * sizeof(int));
            if (!a.lists) { a.FreeAll(); Copy(r.why, sizeof r.why, "allocation (the groups' lists)"); return; }
            auto* lists = static_cast<std::uint16_t*>(a.lists);
            auto* cnt   = reinterpret_cast<int*>(lists + static_cast<std::size_t>(np) * M::kMaxCols);
            for (int p = 0; p < np; ++p) {
                const M::GroupIn g    = GroupOf(sp->partitions[p]);
                std::uint16_t*   list = lists + static_cast<std::size_t>(p) * M::kMaxCols;
                cnt[p]                = M::GroupList(g, sl, list);
                if (p < kGroupsSaid) r.gAfter[p] = cnt[p];
                if (cnt[p] > kPartitionProven) { a.FreeAll(); std::snprintf(r.why, sizeof r.why, "her group %d would list %d bones, proven up to %d", p, cnt[p], kPartitionProven); return; }
                if (const char* gw = M::GroupRowsCheck(tz, edited, g, list, cnt[p])) { a.FreeAll(); std::snprintf(r.why, sizeof r.why, "group %d: %s", p, gw); return; }
            }
            r.listAfter = cnt[0];
            r.sumAfter  = M::Fnv(scratch, bytes);
            r.msCompute = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            if (r.level < 2) {
                a.FreeAll();
                r.result = 1;
                r.ms     = r.msCompute;
                return;
            }

            const int nn = nb + nLipAdd;
            a.boneData = RE::malloc(static_cast<std::size_t>(nn) * 0x70);
            a.bones    = RE::malloc(static_cast<std::size_t>(nn) * sizeof(void*));
            a.bwt      = RE::malloc(static_cast<std::size_t>(nn) * sizeof(void*));
            a.partArr  = RE::malloc(static_cast<std::size_t>(np) * sizeof(void*));
            if (!a.boneData || !a.bones || !a.bwt || !a.partArr) { a.FreeAll(); Copy(r.why, sizeof r.why, "allocation (the new arrays) - nothing swapped"); return; }
            auto** partNew = static_cast<void**>(a.partArr);
            a.nPart        = np;
            for (int p = 0; p < np; ++p) partNew[p] = nullptr;
            for (int p = 0; p < np; ++p) {
                partNew[p] = RE::malloc(static_cast<std::size_t>(cnt[p]) * sizeof(std::uint16_t));
                if (!partNew[p]) { a.FreeAll(); Copy(r.why, sizeof r.why, "allocation (a group's new list) - nothing swapped"); return; }
                std::memcpy(partNew[p], lists + static_cast<std::size_t>(p) * M::kMaxCols, static_cast<std::size_t>(cnt[p]) * sizeof(std::uint16_t));
            }
            const std::uint8_t* oldBD = static_cast<const std::uint8_t*>(static_cast<const void*>(sd->boneData));
            if (!oldBD || !ExtentReadable(oldBD, static_cast<std::size_t>(nb) * 0x70)) { a.FreeAll(); Copy(r.why, sizeof r.why, "her old bone data is not readable at 0x70 x n"); return; }
            auto* nbd = static_cast<std::uint8_t*>(a.boneData);
            std::memcpy(nbd, oldBD, static_cast<std::size_t>(nb) * 0x70);
            for (int k = 0; k < LM::kLipBones; ++k) LM::LipBoneRecord(k, oldBD + static_cast<std::size_t>(r.lpHead) * 0x70, nbd + static_cast<std::size_t>(nb + k) * 0x70);
            for (int s = 0; s < nCheek; ++s)
                LM::CheekBoneRecord(s, oldBD + static_cast<std::size_t>(r.lpHead) * 0x70, nbd + static_cast<std::size_t>(nb + LM::kLipBones + s) * 0x70);
            auto** nbones = static_cast<RE::NiAVObject**>(a.bones);
            auto** nbwt   = static_cast<const RE::NiTransform**>(a.bwt);
            for (int b = 0; b < nb; ++b) { nbones[b] = si->bones[b]; nbwt[b] = si->boneWorldTransforms ? si->boneWorldTransforms[b] : nullptr; }

            void* vbNew = nullptr;
            if (vbOld) {
                long hr = 0;
                if (!CreateSeh(dev, &bdesc, scratch, &vbNew, &hr)) { a.FreeAll(); std::snprintf(r.why, sizeof r.why, "the new vertex buffer could not be made (hr 0x%08lX) - nothing swapped", hr); return; }
                r.vbNew = vbNew;
            }

            RE::NiNode* made[LM::kLipBones + LM::kCheekBones]{};
            int         nMade = 0;
            for (int k = 0; k < nLipAdd; ++k) {
                RE::NiNode* nd = RE::NiNode::Create(0);
                if (!nd) break;
                nd->IncRefCount();
                made[nMade++] = nd;
            }
            if (nMade != nLipAdd) {
                for (int i = 0; i < nMade; ++i) made[i]->DecRefCount();
                if (vbNew) static_cast<::IUnknown*>(vbNew)->Release();
                a.FreeAll();
                Copy(r.why, sizeof r.why, "a node could not be made (NiNode::Create returned null) - nothing swapped");
                return;
            }
            for (int k = 0; k < nLipAdd; ++k) {
                M::Xf x;
                if (k < LM::kLipBones)
                    for (int q = 0; q < 3; ++q) x.t[q] = LM::Rest(k)[q];
                else {
                    float cr[3];
                    LM::CheekRest(k - LM::kLipBones, cr);
                    for (int q = 0; q < 3; ++q) x.t[q] = cr[q];
                }
                made[k]->name = RE::BSFixedString(k < LM::kLipBones ? LM::Tables::kName[k] : LM::kCheekName[k - LM::kLipBones]);
                NiOf(x, made[k]->local);
                NiOf(M::Compose(XfOf(fileHead->world), x), made[k]->world);
                made[k]->GetFlags() = fileHead->GetFlags();
                nbones[nb + k]      = made[k];
                nbwt[nb + k]        = &made[k]->world;
            }

            for (int k = 0; k < nLipAdd; ++k) fileHead->AttachChild(made[k], true);
            for (int k = 0; k < nLipAdd; ++k) made[k]->DecRefCount();
            si->boneWorldTransforms = nbwt;
            si->bones               = nbones;
            sd->boneData            = reinterpret_cast<RE::NiSkinData::BoneData*>(nbd);
            sd->bones               = static_cast<std::uint32_t>(nn);
            std::uint32_t oldLists  = 0;
            for (int p = 0; p < np; ++p) {
                auto& part = sp->partitions[p];
                oldLists += part.numBones;
                part.bones    = static_cast<std::uint16_t*>(partNew[p]);
                part.numBones = static_cast<std::uint16_t>(cnt[p]);
            }
            for (int p = 0; p < np; ++p) {
                auto& part = sp->partitions[p];
                M::GroupRows(tz, edited, GroupOf(part), lists + static_cast<std::size_t>(p) * M::kMaxCols, cnt[p], part.weights, part.bonePalette, &r.wn);
            }
            r.rawCopies = M::CopyGroupsRaw(np, scratch, bytes, [&](int p) {
                std::uint8_t* rw = nullptr;
                std::memcpy(&rw, reinterpret_cast<const std::uint8_t*>(sp->partitions[p].buffData) + 0x20, 8);
                return rw;
            });
            if (vbNew)
                r.vbSwapped = M::SwapGroupsVb(
                    np, vbOld, vbNew,
                    [&](int p) {
                        void* vb = nullptr;
                        std::memcpy(&vb, reinterpret_cast<const std::uint8_t*>(sp->partitions[p].buffData) + 0x00, 8);
                        return vb;
                    },
                    [&](int p, void* x) { std::memcpy(reinterpret_cast<std::uint8_t*>(sp->partitions[p].buffData) + 0x00, &x, 8); },
                    [](void* x) { static_cast<::IUnknown*>(x)->AddRef(); }, [](void* x) { static_cast<::IUnknown*>(x)->Release(); });
            r.leak     = static_cast<std::uint32_t>(static_cast<std::size_t>(nb) * 0x70 + 2ull * nb * sizeof(void*) + 2ull * oldLists);
            a.boneData = a.bones = a.bwt = nullptr;
            a.nPart    = 0;
            a.FreeAll();
            LipFileAdd(r.path, sd, nb, tp, nCheek, r.lpMesh != 0);
            r.result  = 2;
            r.ms      = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            r.msWrite = r.ms - r.msCompute;
        }
        bool HeadSeh(RE::NiNode* a_root, Rec* a_r) {
            __try {
                HeadImpl(a_root, *a_r);
                return true;
            } __except (PpbDecal::NameSehFilter(GetExceptionCode())) {
                return false;
            }
        }

        bool LipHeadIn(const char* a_lower) {
            const PathSet* const no = g_lipNo.load(std::memory_order_acquire);
            if (!no || InPaths(no, a_lower)) return false;
            const std::size_t ln = std::strlen(a_lower);
            for (const auto& t : g_lipAllow) {
                if (t.empty() || t.size() > ln) continue;
                const char* tail = a_lower + (ln - t.size());
                if (std::memcmp(tail, t.data(), t.size()) == 0 && (tail == a_lower || tail[-1] == '/')) return true;
            }
            if (Lips() < 2) return false;
            const PathSet* s = g_lipSet.load(std::memory_order_acquire);
            if (!s) return false;
            std::string_view v(a_lower);
            if (v.substr(0, 5) == "data/") v.remove_prefix(5);
            if (v.substr(0, 7) == "meshes/") v.remove_prefix(7);
            return s->find(v) != s->end();
        }

        struct LeDoor {
            static constexpr std::uintptr_t kCalls = 0xD76F24, kMgrAt = 0x316BEC0, kMgr = 0x1ED6870, kTable = 0x190B950, kSlot = 0x60, kStep = 0x136A930, kWork = 0xDCC710;

            static constexpr std::uint8_t kCallsB[] = { 0x41, 0xFF, 0x52, 0x08, 0x48, 0x8B, 0x0D, 0x91, 0x4F, 0x3F, 0x02, 0x48, 0x8B, 0x01, 0x45, 0x0F, 0xB6, 0x45, 0x09, 0x48, 0x8B, 0xD7, 0xFF, 0x50, 0x60 };

            static constexpr std::uint8_t kStepB[] = { 0x48, 0x8B, 0xCA, 0x41, 0x0F, 0xB6, 0xD0, 0xE9, 0xD4, 0x1D, 0xA6, 0xFF };
            static constexpr std::uint8_t kWorkB[] = { 0x48, 0x85, 0xC9, 0x0F, 0x84, 0x99, 0x00, 0x00, 0x00, 0x48, 0x89, 0x6C, 0x24, 0x20, 0x57, 0x48,
                                                       0x81, 0xEC, 0x70, 0x06, 0x00, 0x00, 0x48, 0x8B, 0x01, 0x0F, 0xB6, 0xEA, 0x48, 0x8B, 0xF9 };
        };
        template <std::size_t N>
        bool LeSame(std::uintptr_t a_at, const std::uint8_t (&a_want)[N]) {
            std::uint8_t b[N]{};
            return CopySeh(b, reinterpret_cast<const void*>(a_at), N) && std::memcmp(b, a_want, N) == 0;
        }

        std::string LeHolder(std::uintptr_t a_at) {
            char    mod[MAX_PATH]{};
            HMODULE h = nullptr;
            if (a_at && ::GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCSTR>(a_at), &h) && h) ::GetModuleFileNameA(h, mod, MAX_PATH - 1);
            const std::string s(mod);
            const auto        cut = s.find_last_of("/\\");
            return cut == std::string::npos ? s : s.substr(cut + 1);
        }

        const char* LeDoorShut(std::uintptr_t* a_held = nullptr) {
            const std::uintptr_t b    = REL::Module::get().base();
            std::uintptr_t       mgr  = 0, table = 0, step = 0;
            if (a_held) *a_held = 0;
            if (!LeSame(b + LeDoor::kCalls, LeDoor::kCallsB)) return "the game's loader is not the known one (another game version, or another plugin changed it)";
            if (!Rd(reinterpret_cast<const void*>(b + LeDoor::kMgrAt), 0, mgr) || mgr != b + LeDoor::kMgr) return "the game's resource manager is not the known one";
            if (!Rd(reinterpret_cast<const void*>(mgr), 0, table) || table != b + LeDoor::kTable) return "the resource manager's function table is not the game's own";
            if (!Rd(reinterpret_cast<const void*>(table), LeDoor::kSlot, step)) return "the resource manager's function table is not readable";
            if (step != b + LeDoor::kStep) {
                if (a_held) *a_held = step;
                return "another plugin holds the game's conversion (slot 12)";
            }
            if (!LeSame(step, LeDoor::kStepB) || !LeSame(b + LeDoor::kWork, LeDoor::kWorkB)) return "the game's conversion is not the known one (another plugin changed it)";
            return nullptr;
        }

        struct LeCount { int old{ 0 }, now{ 0 }, face{ 0 }; bool whole{ false }; };
        void LeCountOf(RE::NiNode* a_root, LeCount& c) {
            int budget = 4096;
            WalkRaw(a_root, 0, budget, [&](RE::NiAVObject* o) {
                if (o->AsNiGeometry()) ++c.old;
                else if (auto* g = o->AsGeometry()) {
                    ++c.now;
                    c.face += g->GetType().get() == RE::BSGeometry::Type::kDynamicTriShape ? 1 : 0;
                }
                return true;
            });
            c.whole = budget >= 0;
        }
        bool LeCountSeh(RE::NiNode* a_root, LeCount* a_c) {
            __try {
                LeCountOf(a_root, *a_c);
                return true;
            } __except (PpbDecal::NameSehFilter(GetExceptionCode())) {
                return false;
            }
        }

        __declspec(noinline) void LeTurn(RE::NiNode* a_root) {
            const std::uintptr_t b = REL::Module::get().base();
            reinterpret_cast<void (*)(void*, RE::NiNode*, std::uint32_t)>(b + LeDoor::kStep)(reinterpret_cast<void*>(b + LeDoor::kMgr), a_root, 1u);
        }

        bool LeHeadFirst(RE::NiNode* a_root, const void* a_args, Rec& r) {
            LeCount c;
            if (!LeCountSeh(a_root, &c) || c.old == 0 || c.now != 0 || !c.whole) return true;
            r.lpLe  = 2;
            r.lpLeN = static_cast<std::uint8_t>((std::min)(c.old, 255));
            if (r.level < 2) {
                std::snprintf(r.why, sizeof r.why, "an old Skyrim LE head file (%d old shapes): a dry run (sbOwnSkin 1) never asks the game to turn it", c.old);
                return false;
            }
            std::uint8_t kind = 0;
            if (!Rd(a_args, 9, kind) || kind != 1) {
                std::snprintf(r.why, sizeof r.why, "an old Skyrim LE head file (%d old shapes), left to the game: it is not read as a face (option %u)", c.old, static_cast<unsigned>(kind));
                return false;
            }
            std::uintptr_t held = 0;
            if (const char* shut = LeDoorShut(&held)) {
                const std::string who = LeHolder(held);
                std::snprintf(r.why, sizeof r.why, "an old Skyrim LE head file (%d old shapes), left to the game: %s%s%s", c.old, shut, who.empty() ? "" : " - ", who.c_str());
                return false;
            }
            LeTurn(a_root);
            LeCount d;
            if (!LeCountSeh(a_root, &d) || !d.whole || d.old != 0 || d.face == 0) {
                std::snprintf(r.why, sizeof r.why, "an old Skyrim LE head file: of its %d old shapes the game's own step left %d and made %d new ones, %d of the face's kind", c.old, d.old, d.now, d.face);
                return false;
            }
            r.lpLe = 1;
            return true;
        }

        __declspec(noinline) void LipHeadPass(const char* a_lower, void* a_root, const void* a_args, int a_level) {
            if (!LipHeadIn(a_lower)) return;
            RE::NiNode* root = nullptr;
            if (!Rd(a_root, 0, root) || !PpbDecal::PlausiblePtr(root)) return;
            Rec r;
            r.kind   = kHead;
            r.level  = static_cast<std::uint8_t>(a_level);
            r.tid    = ::GetCurrentThreadId();
            r.onMain = r.tid == g_mainTid ? 1 : 0;
            r.seq    = g_seq.fetch_add(1, std::memory_order_relaxed) + 1;
            Copy(r.path, sizeof r.path, a_lower);
            g_headMatch.fetch_add(1, std::memory_order_relaxed);
            if (g_headLe && !LeHeadFirst(root, a_args, r)) { Queue(r); return; }
            if (!HeadSeh(root, &r) && r.why[0] == '\0') Copy(r.why, sizeof r.why, "a fault inside the lips' head patch (caught)");
            Queue(r);
        }

        std::unordered_map<std::string, std::string> g_setRefused;
        bool HasCiS(const char* a_s, const char* a_k) {
            if (!a_s || !a_k) return false;
            const std::size_t n = std::strlen(a_s), k = std::strlen(a_k);
            for (std::size_t i = 0; i + k <= n; ++i) {
                std::size_t j = 0;
                while (j < k && std::tolower(static_cast<unsigned char>(a_s[i + j])) == std::tolower(static_cast<unsigned char>(a_k[j]))) ++j;
                if (j == k) return true;
            }
            return false;
        }

        void BodyPathsOf(RE::TESObjectARMO* a_skin, RE::TESRace* a_race, std::vector<std::string>& a_out) {
            a_out.clear();
            if (!a_skin || !a_race) return;
            for (auto* aa : a_skin->armorAddons) {
                if (!aa || !aa->HasPartOf(RE::BGSBipedObjectForm::BipedObjectSlot::kBody) || !aa->IsValidRace(a_race)) continue;
                const char* m = aa->bipedModels[RE::SEXES::kFemale].GetModel();
                if (m && *m) a_out.push_back(M::NormPath(m));
            }
        }
        std::string BodyPathOfActor(RE::Actor* a_a) {
            auto*              npc  = a_a ? a_a->GetActorBase() : nullptr;
            RE::TESRace*       rc   = npc ? npc->GetRace() : nullptr;
            RE::TESObjectARMO* skin = npc && npc->skin ? npc->skin : (rc ? rc->skin : nullptr);
            std::vector<std::string> p;
            BodyPathsOf(skin, rc, p);
            return p.empty() ? std::string() : p.front();
        }
        std::string EdidOf(const RE::TESForm* a_f) {
            const char* e = a_f ? a_f->GetFormEditorID() : nullptr;
            return (e && *e) ? std::string(e) : fmt::format("{:08X}", a_f ? a_f->GetFormID() : 0u);
        }

        struct FileWord { bool written{ false }; std::string why, butt, orf; };
        std::unordered_map<std::string, FileWord> g_fileWord;
        std::uint64_t                             g_wordGen = 1;
        std::string FaceGenPathOf(RE::TESNPC* a_npc);

        std::string DrawnBody(RE::Actor* a_a, const std::string& a_rec) {
            const std::string o   = M::PairOf(a_rec);
            auto*             npc = a_a ? a_a->GetActorBase() : nullptr;
            if (o.empty() || !npc) return a_rec;
            const auto* f   = npc->GetRootFaceNPC();
            const bool  one = (f ? f->weight : npc->weight) * 0.01f >= 1.f;
            return (a_rec[a_rec.size() - 5] == '1') == one ? a_rec : o;
        }
        std::string BodySlotFile(RE::Actor* a_a) {
            const auto  b = a_a ? a_a->GetBiped(false) : nullptr;
            auto*       p = b ? b->objects[RE::BIPED_OBJECTS::kBody].part : nullptr;
            const char* m = p ? p->GetModel() : nullptr;
            return m && *m ? M::NormPath(m) : std::string();
        }
        bool DressedNow(RE::Actor* a_a, const std::string& a_rec, std::string& a_file) {
            a_file = BodySlotFile(a_a);
            return !a_file.empty() && !a_rec.empty() && a_file != a_rec && a_file != M::PairOf(a_rec);
        }
        std::string BodyWhy(RE::Actor* a_a, const std::string& a_rec) {
            if (a_rec.empty()) return "her records name no body file";
            std::string file;
            if (DressedNow(a_a, a_rec, file)) return fmt::format("she is dressed: '{}' is drawn on her body", file);
            const std::string d = DrawnBody(a_a, a_rec);
            if (const auto f = g_setRefused.find(d); f != g_setRefused.end()) return fmt::format("'{}' is refused in THE SKIN SET - {}", d, f->second);
            if (!InSet(d.c_str()) && !Allowed(d.c_str())) return fmt::format("'{}' is not in THE SKIN SET", d);
            if (const auto v = g_fileWord.find(d); v != g_fileWord.end())
                return v->second.written ? fmt::format("'{}' IS written, but the body she wears is another copy of it (made before the write?)", d) : fmt::format("PPB refused '{}': {}", d, v->second.why);
            return fmt::format("the game holds a copy of '{}' PPB never saw (it was read before PPB's load hook went in)", d);
        }
        std::string HeadWhy(RE::Actor* a_a) {
            const std::string p = FaceGenPathOf(a_a ? a_a->GetActorBase() : nullptr);
            if (p.empty()) return "her record has no head file (the game builds her head itself)";
            if (const auto v = g_fileWord.find(p); v != g_fileWord.end()) {
                const auto& w = v->second;
                if (w.written) return std::string();
                return fmt::format("PPB refused her head file '{}': {}{}", p, w.why,
                                   !g_headPad && w.why.find("names a bone twice") != std::string::npos ? " (the Creation Kit fills the lists up with zeros: lipHeadPad 1 takes such a head)"
                                   : !g_headUv && w.why.find("carry another UV") != std::string::npos  ? " (lipHeadUv 1 takes it if its triangles are the table's mesh)"
                                   : !g_headLe && w.why.find("an LE file or none") != std::string::npos ? " (lipHeadLe 1 takes it if it is an old LE file)"
                                                                                                        : "");
            }
            if (InPaths(g_lipNo.load(std::memory_order_acquire), p.c_str())) return fmt::format("a child, or a person the child guard names, reads her head file '{}' too: never written", p);
            if (Lips() < 2) return "sbOwnLips 1: PPB.ini [OwnLips] sFiles alone";
            if (!InPaths(g_lipSet.load(std::memory_order_acquire), p.c_str())) return fmt::format("her head file '{}' is not in THE HEAD SET", p);
            return fmt::format("the game never read her head file '{}' (it is missing, the game builds her head itself, or it was read before PPB's load hook went in)", p);
        }
        void BuildSet(const char* a_when) {
            auto* dh = RE::TESDataHandler::GetSingleton();
            if (!dh) { logger::warn("OWNSKIN SET ({}): no TESDataHandler - the set stays as it was", a_when); return; }
            const auto                                  t0 = std::chrono::steady_clock::now();
            std::vector<M::SetRace>                     races;
            std::unordered_map<const RE::TESRace*, int> idx;
            int                                         nAdultPpb = 0, nNpc = 0, nYoung = 0;
            PathSet                                     skelKid, skelOther;
            for (auto* rc : dh->GetFormArray<RE::TESRace>()) {
                if (!rc) continue;
                M::SetRace  row;
                const char* fm = rc->skeletonModels[RE::SEXES::kFemale].GetModel();
                const char* mm = rc->skeletonModels[RE::SEXES::kMale].GetModel();
                row.edid  = EdidOf(rc);
                row.ppb   = fm && (std::strstr(fm, "\\PPB\\") || std::strstr(fm, "/PPB/"));
                row.child = rc->IsChildRace() || YoungRace::Is(rc);
                row.kid   = HasCiS(fm, "child") || HasCiS(fm, "kid") || HasCiS(mm, "child") || HasCiS(mm, "kid");
                BodyPathsOf(rc->skin, rc, row.paths);
                for (const char* sk : { fm, mm })
                    if (sk && *sk)
                        if (std::string p = M::NormPath(sk); p.find("/ppb/") == std::string::npos) (row.child || row.kid ? skelKid : skelOther).insert(std::move(p));
                nAdultPpb += (row.ppb && !row.child && !row.kid) ? 1 : 0;
                idx[rc] = static_cast<int>(races.size());
                races.push_back(std::move(row));
            }
            auto* skelNo     = new PathSet;
            int   skelShared = 0;
            ChildSkelFiles(skelKid, skelOther, *skelNo, skelShared);
            g_skelNo.store(skelNo, std::memory_order_release);
            logger::info("OWNSKIN SET ({}): {} skeleton file(s) that are not PPB's stand on child races' records ALONE - none of PPB's breast / butt bones on those files | {} on a child race's and another "
                         "race's too (a mannequin's, ...): they get them, as the body files those races share hang on them", a_when, skelNo->size(), skelShared);
            std::vector<M::SetNpc> npcs;
            for (auto* npc : dh->GetFormArray<RE::TESNPC>()) {
                if (!npc) continue;
                ++nNpc;
                M::SetNpc    row;
                RE::TESRace* rc = npc->race;
                if (const auto it = idx.find(rc); it != idx.end()) row.race = it->second;
                if (row.race < 0) continue;
                row.female = npc->IsFemale();
                row.young  = YoungRace::IsRecord(npc);
                nYoung += row.young ? 1 : 0;
                if (npc->skin) BodyPathsOf(npc->skin, rc, row.own);
                npcs.push_back(std::move(row));
            }
            M::SkinSet s;
            M::BuildSkinSet(races, npcs, g_skip, s);
            auto* leave = new PathSet;
            GtPieces::OwnBodies(races, npcs, [](const std::string& p) { return M::PairOf(p); }, *leave);
            g_gtLeave.store(leave, std::memory_order_release);
            auto* no = new PathSet(s.childOnly.begin(), s.childOnly.end());
            g_skinNo.store(no, std::memory_order_release);
            for (const auto& t : g_allow)
                for (const auto& p : s.childOnly)
                    if (M::TailMatch(p, M::NormPath(t.c_str())))
                        logger::warn("OWNSKIN SET ({}) REFUSED '{}': PPB.ini [OwnSkin] sFiles names it, but only children wear it - never written (the child guard)", a_when, p);
            if (All() <= 0) {
                logger::info("OWNSKIN SET ({}): sbOwnSkinAll 0 - PPB.ini [OwnSkin] sFiles alone, minus {} body file(s) only children wear (the child guard)", a_when, no->size());
                return;
            }
            auto* ps = new PathSet;
            for (const auto& p : s.in) ps->insert(p.path);
            const PathSet* old = g_set.load(std::memory_order_acquire);
            g_set.store(ps, std::memory_order_release);
            g_setRefused.clear();
            ++g_wordGen;
            for (const auto& [p, why] : s.refused) g_setRefused[p] = why;
            const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            int added = 0, removed = 0;
            if (old) {
                for (const auto& p : *ps) added += old->count(p) ? 0 : 1;
                for (const auto& p : *old) removed += ps->count(p) ? 0 : 1;
            }
            int shared = 0;
            for (const auto& p : s.in) shared += p.child.empty() ? 0 : 1;
            logger::info("OWNSKIN SET ({}): {} body path(s) in the set - {} adult race(s) on a PPB skeleton of {} race(s) read, {} NPC record(s) read ({:.1f} ms) | {} refused "
                         "(worn only by children / sSkipFiles) | {} in the set also worn by a child (an adult woman wears it) | {} NPC record(s) the child guard names "
                         "(race, voice, plugin, hand, or the record the face comes from): never counted as an adult wearer{}",
                         a_when, ps->size(), nAdultPpb, races.size(), nNpc, ms, s.refused.size(), shared, nYoung,
                         old ? fmt::format(" | vs the last set: +{} / -{}", added, removed) : std::string());
            if (old) {
                for (const auto& p : *ps)
                    if (!old->count(p)) logger::info("OWNSKIN SET ({}) + '{}'", a_when, p);
                for (const auto& p : *old)
                    if (!ps->count(p)) logger::info("OWNSKIN SET ({}) - '{}'", a_when, p);
                return;
            }
            for (const auto& p : s.in) {
                std::string rl;
                for (std::size_t i = 0; i < p.races.size() && i < 3; ++i) rl += (i ? ", " : "") + p.races[i];
                if (p.races.size() > 3) rl += fmt::format(" (+{} more)", p.races.size() - 3);
                std::string nl;
                for (const auto& x : p.nonPpb) nl += (nl.empty() ? "" : ", ") + x;
                logger::info("OWNSKIN SET '{}': races {} | female NPCs {} | also worn by races NOT on a PPB skeleton: {}", p.path, rl.empty() ? std::string("none (NPC skins)") : rl,
                             p.npcs, nl.empty() ? std::string("none") : nl + " (written all the same)");
                if (!p.child.empty()) {
                    std::string cl;
                    for (std::size_t i = 0; i < p.child.size() && i < 6; ++i) cl += (i ? ", " : "") + p.child[i];
                    if (p.child.size() > 6) cl += fmt::format(" (+{} more)", p.child.size() - 6);
                    logger::info("OWNSKIN SET SHARED '{}': also worn by {} - an adult woman on a PPB skeleton wears it, so it is in the set (written only if it "
                                 "passes the CBBE-family test when it is read; PPB never simulates a child)", p.path, cl);
                }
            }
            for (const auto& [p, why] : s.refused) logger::info("OWNSKIN SET REFUSED '{}': {}", p, why);
        }

        std::string FaceGenPathOf(RE::TESNPC* a_npc) {
            if (!a_npc) return std::string();
            if (auto* rt = a_npc->GetRootFaceNPC(); rt && rt != a_npc) a_npc = rt;
            const std::uint32_t fid   = a_npc->GetFormID();
            const char*         fname = nullptr;
            std::uint32_t       local = 0;
            auto*               dh    = RE::TESDataHandler::GetSingleton();
            if ((fid >> 24) == 0xFEu) {
                local = fid & 0xFFFu;
                if (auto* f = dh ? dh->LookupLoadedLightModByIndex(static_cast<std::uint16_t>((fid >> 12) & 0xFFFu)) : nullptr) fname = f->fileName;
            } else {
                local = fid & 0xFFFFFFu;
                if (auto* f = dh ? dh->LookupLoadedModByIndex(static_cast<std::uint8_t>(fid >> 24)) : nullptr) fname = f->fileName;
            }
            if (!fname)
                if (auto* f0 = a_npc->GetFile(0)) fname = f0->fileName;
            if (!fname || !*fname) return std::string();
            return M::NormPath(fmt::format("actors\\character\\facegendata\\facegeom\\{}\\{:08X}.nif", fname, local).c_str());
        }

        void BuildLipSet(bool a_adult) {
            auto* dh = RE::TESDataHandler::GetSingleton();
            if (!dh) { logger::warn("OWNLIPS SET: no TESDataHandler - the head set is empty and no file named by hand is written (whose head it is cannot be asked)"); return; }
            const auto                                   t0 = std::chrono::steady_clock::now();
            std::unordered_map<const RE::TESRace*, int> raceKind;
            for (auto* rc : dh->GetFormArray<RE::TESRace>()) {
                if (!rc) continue;
                const char* fm = rc->skeletonModels[RE::SEXES::kFemale].GetModel();
                const char* mm = rc->skeletonModels[RE::SEXES::kMale].GetModel();
                const bool  ppb   = fm && (std::strstr(fm, "\\PPB\\") || std::strstr(fm, "/PPB/"));
                const bool  child = rc->IsChildRace() || YoungRace::Is(rc) || HasCiS(fm, "child") || HasCiS(fm, "kid") || HasCiS(mm, "child") || HasCiS(mm, "kid");
                raceKind[rc] = child ? 2 : (ppb ? 1 : 0);
            }
            PathSet  adult, kid;
            std::unordered_map<std::string, std::string> person;
            PathSet  was;
            int      nNpc = 0, nWomen = 0, nPerson = 0;
            for (auto* npc : dh->GetFormArray<RE::TESNPC>()) {
                if (!npc) continue;
                ++nNpc;
                const auto it = raceKind.find(npc->race);
                const int  rk = it == raceKind.end() ? 0 : it->second;
                if (rk != 2 && YoungRace::IsRecord(npc)) {
                    ++nPerson;
                    std::string p = FaceGenPathOf(npc);
                    if (p.empty()) continue;
                    if (rk == 1 && npc->IsFemale()) was.insert(p);
                    const char* nm = npc->GetFullName();
                    person.try_emplace(std::move(p), fmt::format("{:08X} '{}'", npc->GetFormID(), nm ? nm : ""));
                    continue;
                }
                if (rk == 0 || (rk == 1 && !npc->IsFemale())) continue;
                std::string p = FaceGenPathOf(npc);
                if (p.empty()) continue;
                if (rk == 2) kid.insert(std::move(p));
                else { ++nWomen; adult.insert(std::move(p)); }
            }
            auto* no = new PathSet(kid);
            for (const auto& [p, who] : person) no->insert(p);
            g_lipNo.store(no, std::memory_order_release);
            int sharedP = 0;
            for (const auto& p : was) {
                const bool sh = adult.count(p) != 0;
                sharedP += sh ? 1 : 0;
                logger::info("OWNLIPS SET REFUSED '{}': a person the child guard names reads this head file ({}){} - PPB never writes a child's face", p, person[p],
                             sh ? ", an adult woman reads it too" : "");
            }
            for (const auto& t : g_lipAllow)
                for (const auto& p : *no)
                    if (M::TailMatch(p, M::NormPath(t.c_str())))
                        logger::warn("OWNLIPS SET REFUSED '{}': PPB.ini [OwnLips] sFiles names it, but a child or a person the child guard names reads it - never written", p);
            if (!a_adult) {
                logger::info("OWNLIPS SET (kDataLoaded): sbOwnLips 1 - PPB.ini [OwnLips] sFiles alone, minus every head file a child ({}) or a person the child guard names ({}) reads", kid.size(),
                             person.size());
                return;
            }
            auto* ps      = new PathSet;
            int   refused = 0;
            for (const auto& p : adult) {
                if (kid.count(p)) { ++refused; logger::info("OWNLIPS SET REFUSED '{}': a child / kid-race NPC reads this head file too (PPB never writes a child's face)", p); continue; }
                if (person.count(p)) continue;
                ps->insert(p);
            }
            g_lipSet.store(ps, std::memory_order_release);
            logger::info("OWNLIPS SET (kDataLoaded): {} FaceGen head file(s) of {} female NPC(s) on adult races on a PPB skeleton ({} NPC records read, {:.1f} ms) | {} "
                         "refused (a child NPC reads it too) | {} refused: a person the child guard names reads it ({} such person(s) on record; {} of the files an adult woman reads too) | written when "
                         "read, if the head is a lip table's mesh (KL High Poly Head / vanilla) - else SKIP, said",
                         ps->size(), nWomen, nNpc, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count(), refused, was.size(), nPerson, sharedP);
        }

        bool NameSeh(const char* a_name, char* a_out, std::size_t a_cap) {
            __try {
                if (!PpbDecal::PlausiblePtr(a_name)) return false;
                std::size_t k = 0;
                for (; k + 1 < a_cap && a_name[k]; ++k) {
                    char c = a_name[k];
                    if (c == '\\') c = '/';
                    if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
                    a_out[k] = c;
                }
                a_out[k] = '\0';
                return true;
            } __except (PpbDecal::NameSehFilter(GetExceptionCode())) {
                return false;
            }
        }
    }  // namespace

    void OnPostCreate(const char* a_name, void* a_root, const void* a_args) noexcept {
        const int level = g_level.load(std::memory_order_relaxed);
        if (level <= 0) {
            char        name[200];
            RE::NiNode* skel = nullptr;
            if (g_gtBones.load(std::memory_order_acquire) != 0 && NameSeh(a_name, name, sizeof name) && SkeletonName(name) && Rd(a_root, 0, skel)) GtGraftRun(skel, name);
            return;
        }
        g_calls.fetch_add(1, std::memory_order_relaxed);
        char lower[200];
        if (!NameSeh(a_name, lower, sizeof lower)) return;
        const int  all  = All();
        const bool body = (Allowed(lower) && !ChildSkin(lower)) || (all > 0 && InSet(lower));
        const bool skel = !body && SkeletonName(lower);
        if (!body && !skel) {
            if (Lips() > 0) LipHeadPass(lower, a_root, a_args, level);

            if (RE::NiNode* any = nullptr; g_gtPieces && Rd(a_root, 0, any) && !StoreSpelling(lower)) GtPieceRun(any, lower, level, false);
            return;
        }
        RE::NiNode* root = nullptr;
        if (!Rd(a_root, 0, root) || !PpbDecal::PlausiblePtr(root)) return;
        Rec r;
        r.kind   = body ? kBody : kSkel;
        r.level  = static_cast<std::uint8_t>(level);
        r.tid    = ::GetCurrentThreadId();
        r.onMain = r.tid == g_mainTid ? 1 : 0;
        r.seq    = g_seq.fetch_add(1, std::memory_order_relaxed) + 1;
        Copy(r.path, sizeof r.path, lower);
        (body ? g_bodyMatch : g_skelMatch).fetch_add(1, std::memory_order_relaxed);
        if (body && r.onMain) g_bodyOnMain.fetch_add(1, std::memory_order_relaxed);
        if (all > 0) {
            r.allOn = 1;
            LARGE_INTEGER q{};
            ::QueryPerformanceCounter(&q);
            r.qpc = q.QuadPart;
            if (body && Skipped(lower)) {
                Copy(r.why, sizeof r.why, "in PPB.ini [OwnSkin] sSkipFiles (his opt-out) - not written");
                Queue(r);
                return;
            }
        }
        const bool young = !body && ChildSkel(lower);
        if (young) Copy(r.why, sizeof r.why, "it is not one of PPB's skeletons and only child races' records name it: none of PPB's breast / butt bones on it");
        const bool ran = body ? BodySeh(root, &r) : (young || SkeletonSeh(root, &r));
        if (!ran && r.why[0] == '\0') Copy(r.why, sizeof r.why, "a fault inside the patch (caught) - see the counters");
        if (!body && g_layout) {
            r.lyOn = 1;
            if (ran && r.result >= 1) {
                if (!SkeletonLayoutSeh(root, &r) && r.lyWhy[0] == '\0') Copy(r.lyWhy, sizeof r.lyWhy, "a fault inside the layout-B patch (caught)");
            } else
                Copy(r.lyWhy, sizeof r.lyWhy, "the breast's 52 nodes did not go in (the layout-B nodes hang under their anchors)");
        }
        if (!body && g_butt) {
            r.btOn = 1;
            if (ran && r.result >= 1) {
                if (!SkeletonButtSeh(root, &r) && r.btWhy[0] == '\0') Copy(r.btWhy, sizeof r.btWhy, "a fault inside the butt's patch (caught)");
            } else
                Copy(r.btWhy, sizeof r.btWhy, "the breast's 52 nodes did not go in (the butt's ride the same PPB skeletons)");
        }
        if (!body && Lips() > 0) {
            r.lpSkOn = 1;
            if (!SkeletonLipsSeh(root, &r) && r.lpSkWhy[0] == '\0') Copy(r.lpSkWhy, sizeof r.lpSkWhy, "a fault inside the lips' skeleton patch (caught)");
        }
        if (!body && g_orf) {
            r.orOn = 1;
            if (!SkeletonPelvisSeh(root, &r) && r.orSkWhy[0] == '\0') Copy(r.orSkWhy, sizeof r.orSkWhy, "a fault inside the openings' skeleton patch (caught)");
        }
        Queue(r);
        if (body) GtPieceRun(root, lower, level, false);
        else GtGraftRun(root, lower);
    }

    bool Install() {
        static bool s_done = false;
        if (s_done) return g_level.load(std::memory_order_relaxed) > 0;
        s_done = true;
        const int lvl = ObjectHold::SbOwnSkinLevel();
        if (lvl <= 0) {
            if (ObjectHold::SbLayoutOn())
                logger::warn("OWNSKIN LAYOUT OFF: sbOwnSkin is 0 (PPB's layout-B bones are written by the own-skin load pass) - nothing of layout B is loaded");
            if (ObjectHold::SbOwnSkinButtOn())
                logger::warn("OWNSKIN BUTT OFF: sbOwnSkin is 0 (PPB's butt bones are written by the same load pass as its breast bones) - nothing of the butt is loaded");
            if (ObjectHold::SbOwnLipsLevel() > 0)
                logger::warn("OWNLIPS OFF: sbOwnSkin is 0 (PPB's lip bones are written by the own-skin load pass) - no lip node, no head file, no drive");
            return false;
        }
        g_mainTid = ::GetCurrentThreadId();
        char buf[1024]{};
        Ini::GetString("OwnSkin", "sFiles", "", buf, sizeof buf);
        std::string s(buf);
        for (std::size_t a = 0; a <= s.size();) {
            std::size_t b = s.find('|', a);
            if (b == std::string::npos) b = s.size();
            std::string t = s.substr(a, b - a);
            while (!t.empty() && (t.back() == ' ' || t.back() == '\t')) t.pop_back();
            while (!t.empty() && (t.front() == ' ' || t.front() == '\t')) t.erase(t.begin());
            for (auto& c : t) { if (c == '\\') c = '/'; c = static_cast<char>(std::tolower(static_cast<unsigned char>(c))); }
            if (!t.empty()) {
                g_allow.push_back(t);
                if (t.size() > 6 && (t.compare(t.size() - 6, 6, "_0.nif") == 0 || t.compare(t.size() - 6, 6, "_1.nif") == 0)) {
                    std::string o = t;
                    o[o.size() - 5] = o[o.size() - 5] == '0' ? '1' : '0';
                    if (std::find(g_allow.begin(), g_allow.end(), o) == g_allow.end()) g_allow.push_back(o);
                }
            }
            a = b + 1;
        }
        char mapName[260]{};
        Ini::GetString("OwnSkin", "sMap", "breast_gt_local.ppbmap", mapName, sizeof mapName);
        g_mapPath = std::string("Data/SKSE/Plugins/PPB/OwnSkin/") + mapName;
        g_ble     = ::GetModuleHandleA("skyrimbonelimitfix.dll") != nullptr;

        if (ObjectHold::SbLayoutOn()) {
            g_lmapPath = "Data/SKSE/Plugins/PPB/OwnSkin/breast_ppb_6810k.ppbmap";
            std::ifstream lf(g_lmapPath, std::ios::binary);
            if (!Ini::FeatureHavokBreast())
                logger::warn("OWNSKIN LAYOUT OFF: the Havok breast is not installed (PPB_Options.ini [Features] bHavokBreast 0) - today's map");
            else if (!lf)
                logger::warn("OWNSKIN LAYOUT OFF: the layout-B map '{}' is not there - today's map '{}'", g_lmapPath, g_mapPath);
            else {
                std::vector<std::uint8_t> lb((std::istreambuf_iterator<char>(lf)), std::istreambuf_iterator<char>());
                if (!M::LoadBreastB(lb.data(), lb.size(), g_lmap))
                    logger::warn("OWNSKIN LAYOUT OFF: the layout-B map '{}' is refused: {} - today's map '{}'", g_lmapPath, g_lmap.why, g_mapPath);
                else {
                    g_lmapSum = M::Fnv(lb.data(), lb.size());
                    g_layout  = true;
                    g_mapPath = "(not read - sbLayout 1)";
                    g_map     = M::Map{};
                    g_map.why = "sbLayout 1: GT's map is not read";
                    for (int k = 0; k < M::kBones; ++k) M::ClassicName(k, g_map.bones[k].ppb, g_map.bones[k].soft, g_map.bones[k].side, g_map.bones[k].ring);
                }
            }
        }
        auto off  = [&](std::string a_why) {
            g_offWhy = std::move(a_why);
            logger::warn("OWNSKIN OFF: {} (sbOwnSkin {} asked; none of PPB's own bones goes onto any body or skeleton)", g_offWhy, lvl);
            if (ObjectHold::SbOwnSkinButtOn()) logger::warn("OWNSKIN BUTT OFF: the breast part is off ({}) - the butt rides its load pass", g_offWhy);
            if (ObjectHold::SbOwnLipsLevel() > 0) logger::warn("OWNLIPS OFF: the own-skin pass is off ({}) - the lips ride its load pass", g_offWhy);
            return false;
        };
        if (!Ini::FeatureHavokBreast()) return off("the Havok breast is not installed (PPB_Options.ini [Features] bHavokBreast 0)");
        if (!g_layout) {
        std::ifstream f(g_mapPath, std::ios::binary);
        if (!f) return off(fmt::format("the map '{}' is not there", g_mapPath));
        std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        if (!M::Load(bytes.data(), bytes.size(), g_map)) return off(fmt::format("the map '{}' is refused: {}", g_mapPath, g_map.why));
        g_mapSum = M::Fnv(bytes.data(), bytes.size());
        }

        if (ObjectHold::SbOwnSkinButtOn()) {

            const float mv = ObjectHold::g_tune.sbButtMapV;

            if (mv >= 4.5f && mv < 5.5f) {
                const std::string p5 = "Data/SKSE/Plugins/PPB/OwnSkin/butt_ppb_v5.ppbmap";
                std::ifstream     f5(p5, std::ios::binary);
                if (!f5)
                    logger::warn("OWNSKIN BUTT MAP v5 OFF: '{}' is not there - v4 tried (sbButtMapV {})", p5, mv);
                else {
                    std::vector<std::uint8_t> b5((std::istreambuf_iterator<char>(f5)), std::istreambuf_iterator<char>());
                    if (!M::LoadButt(b5.data(), b5.size(), g_bmap))
                        logger::warn("OWNSKIN BUTT MAP v5 OFF: '{}' is refused: {} - v4 tried", p5, g_bmap.why);
                    else if (g_bmap.combine != 3 || !g_bmap.v5)
                        logger::warn("OWNSKIN BUTT MAP v5 OFF: '{}' is not a v5 map (version {}, combine {}) - v4 tried", p5, g_bmap.version, g_bmap.combine);
                    else {
                        g_bmapPath = p5;
                        g_bmapSum  = M::Fnv(b5.data(), b5.size());
                        g_butt     = true;
                    }
                }
                if (!g_butt) g_bmap = M::ButtMap{};
            }
            if (!g_butt && mv >= 3.5f && mv < 5.5f) {
                const std::string p4 = "Data/SKSE/Plugins/PPB/OwnSkin/butt_ppb_v4.ppbmap";
                std::ifstream     f4(p4, std::ios::binary);
                if (!f4)
                    logger::warn("OWNSKIN BUTT MAP v4 OFF: '{}' is not there - v3 used (sbButtMapV {})", p4, mv);
                else {
                    std::vector<std::uint8_t> b4((std::istreambuf_iterator<char>(f4)), std::istreambuf_iterator<char>());
                    if (!M::LoadButt(b4.data(), b4.size(), g_bmap))
                        logger::warn("OWNSKIN BUTT MAP v4 OFF: '{}' is refused: {} - v3 used", p4, g_bmap.why);
                    else if (g_bmap.combine != 3 || g_bmap.v5)
                        logger::warn("OWNSKIN BUTT MAP v4 OFF: '{}' is not a v4 map (combine {}, 3 expected) - v3 used", p4, g_bmap.combine);
                    else {
                        g_bmapPath = p4;
                        g_bmapSum  = M::Fnv(b4.data(), b4.size());
                        g_butt     = true;
                    }
                }
            }
            if (!g_butt) {
            g_bmapPath = "Data/SKSE/Plugins/PPB/OwnSkin/butt_ppb.ppbmap";
            std::ifstream bf(g_bmapPath, std::ios::binary);
            if (!bf)
                logger::warn("OWNSKIN BUTT OFF: the butt map '{}' is not there - the breast part runs alone", g_bmapPath);
            else {
                std::vector<std::uint8_t> bb((std::istreambuf_iterator<char>(bf)), std::istreambuf_iterator<char>());
                if (!M::LoadButt(bb.data(), bb.size(), g_bmap))
                    logger::warn("OWNSKIN BUTT OFF: the butt map '{}' is refused: {} - the breast part runs alone", g_bmapPath, g_bmap.why);
                else if (g_bmap.combine != 2)
                    logger::warn("OWNSKIN BUTT OFF: the butt map '{}' is refused: its combine rule is {} (2 expected at sbButtMapV 3) - the breast part runs alone",
                                 g_bmapPath, g_bmap.combine);
                else {
                    g_bmapSum = M::Fnv(bb.data(), bb.size());
                    g_butt    = true;
                }
            }
            }
        }

        if (const int all = ObjectHold::SbOwnSkinAllLevel(); all > 0) {
            std::string why;
            if (!g_layout) why = "sbLayout is not 1 or its layout-B map is refused (only PPB's own maps go to everyone; the GT-local map never)";
            else if (!g_ble) why = "Bone Limit Extender (skyrimbonelimitfix.dll) is not loaded";
            else if (ObjectHold::SbOwnSkinButtOn() && !g_butt) why = "sbOwnSkinButt is 1 and the butt map is refused";
            if (!why.empty())
                logger::warn("OWNSKIN ALL OFF: {} (sbOwnSkinAll {} asked) - PPB.ini [OwnSkin] sFiles only, as B80", why, all);
            else {
                char sk[1024]{};
                Ini::GetString("OwnSkin", "sSkipFiles", "", sk, sizeof sk);
                const std::string ss(sk);
                for (std::size_t x = 0; x <= ss.size();) {
                    std::size_t y = ss.find('|', x);
                    if (y == std::string::npos) y = ss.size();
                    const std::string t = M::NormPath(ss.substr(x, y - x).c_str());
                    std::string       tt = t;
                    while (!tt.empty() && (tt.back() == ' ' || tt.back() == '\t')) tt.pop_back();
                    if (!tt.empty()) {
                        g_skip.push_back(tt);
                        const std::string o = M::PairOf(tt);
                        if (!o.empty() && std::find(g_skip.begin(), g_skip.end(), o) == g_skip.end()) g_skip.push_back(o);
                    }
                    x = y + 1;
                }
                LARGE_INTEGER f{}, c{};
                ::QueryPerformanceFrequency(&f);
                ::QueryPerformanceCounter(&c);
                g_qpf  = f.QuadPart;
                g_qpc0 = c.QuadPart;
                g_all.store(all, std::memory_order_relaxed);
                BuildSet("kDataLoaded");
            }
        }
        if (All() == 0) BuildSet("kDataLoaded");
        if (g_allow.empty() && All() == 0) logger::warn("OWNSKIN: PPB.ini [OwnSkin] sFiles is empty - no body file will be patched (the skeletons still get PPB's nodes at level 2)");

        if (const int lp = ObjectHold::SbOwnLipsLevel(); lp > 0) {

            char lb[1024]{};
            Ini::GetString("OwnLips", "sFiles",
                           "actors/character/facegendata/facegeom/sofiafollower.esp/000012c4.nif|actors/character/facegendata/facegeom/jeeta.esp/00000800.nif", lb,
                           sizeof lb);
            const std::string ls(lb);
            for (std::size_t x = 0; x <= ls.size();) {
                std::size_t y = ls.find('|', x);
                if (y == std::string::npos) y = ls.size();
                std::string t = ls.substr(x, y - x);
                while (!t.empty() && (t.back() == ' ' || t.back() == '\t')) t.pop_back();
                while (!t.empty() && (t.front() == ' ' || t.front() == '\t')) t.erase(t.begin());
                for (auto& c : t) { if (c == '\\') c = '/'; c = static_cast<char>(std::tolower(static_cast<unsigned char>(c))); }
                if (!t.empty() && std::find(g_lipAllow.begin(), g_lipAllow.end(), t) == g_lipAllow.end()) g_lipAllow.push_back(t);
                x = y + 1;
            }
            BuildLipSet(lp >= 2);
            if (g_lipAllow.empty() && lp < 2) logger::warn("OWNLIPS: PPB.ini [OwnLips] sFiles is empty at sbOwnLips 1 - no head file will be written (the skeletons still get the 12 lip nodes)");

            LM::g_lipV2 = ObjectHold::LipCapsV2On();

            LM::g_lipV3 = ObjectHold::LipCapsV3On();
            if (LM::g_lipV3) LM::g_lipV2 = true;

            LM::g_lipV4 = ObjectHold::LipCapsV4On();
            if (LM::g_lipV4) LM::g_lipV3 = LM::g_lipV2 = true;

            LM::g_lipCorner = LM::g_lipV4 && ObjectHold::LipCornerMapOn();

            LM::g_lipFade = LM::g_lipCorner && ObjectHold::LipCornerFadePastOn();

            LM::g_lipFadeW = LM::g_lipFade ? ObjectHold::LipCornerFadeWide() : 0;

            LM::g_lipCheek = LM::g_lipFadeW >= 2;
            g_lips.store(lp, std::memory_order_relaxed);
        }

        if (PpbPelvis::Rule::KeyOn(ObjectHold::g_tune.pelvHavok, 1.f) && Ini::FeatureHavokOpenings()) {
            g_omapPath = "Data/SKSE/Plugins/PPB/OwnSkin/orifice_outer.ppbmap";
            std::ifstream of(g_omapPath, std::ios::binary);
            std::string   ow;
            if (!of) ow = "the orifice map is not there";
            else {
                std::vector<std::uint8_t> ob((std::istreambuf_iterator<char>(of)), std::istreambuf_iterator<char>());
                if (!POS::Load(ob.data(), ob.size(), g_omap)) ow = "the orifice map is refused: " + g_omap.why;
                else {
                    float     worst = 0.f;

                    const int nbm = g_omap.nBones;
                    if (nbm != POS::kBones25 && nbm != PpbPelvis::Rule::kBodies) ow = fmt::format("it lists {} bones ({} or {} expected)", nbm, POS::kBones25, PpbPelvis::Rule::kBodies);
                    for (int k = 0; k < nbm && ow.empty(); ++k) {
                        const bool  v4  = nbm == PpbPelvis::Rule::kBodies;
                        const char* exp = v4 ? PpbPelvis::Rule::kBone[k] : PpbPelvis::Rule::BoneNameOf(k, false);
                        if (g_omap.bone[k] != exp) { ow = fmt::format("its bone {} is '{}' ('{}' expected)", k, g_omap.bone[k], exp); break; }
                        if (const int ii = v4 ? PpbPelvis::Rule::InnerOf(k) : -1; ii >= 0) {
                            const float d[3] = { PpbPelvis::Rule::kInnerB[ii][0] - g_omap.rest[k][0], PpbPelvis::Rule::kInnerB[ii][1] - g_omap.rest[k][1],
                                                 PpbPelvis::Rule::kInnerB[ii][2] - g_omap.rest[k][2] };
                            worst = (std::max)(worst, std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]));
                            continue;
                        }
                        for (const CapsuleDescriptor::Family fam : { CapsuleDescriptor::Family::HumanF, CapsuleDescriptor::Family::ErinF, CapsuleDescriptor::Family::ArgonianF,
                                                                     CapsuleDescriptor::Family::KhajiitF }) {
                            const CapsuleDescriptor::FamilyDesc* fd = CapsuleDescriptor::DescOfFamily(fam);
                            const CapsuleDescriptor::Role        want = CapsuleDescriptor::RoleByName(PpbPelvis::Rule::kRole[k]);
                            const CapsuleDescriptor::PartCapsule* cap = nullptr;
                            for (int p = 0; fd && p < fd->partCount && !cap; ++p)
                                for (int c = 0; c < fd->parts[p].count && !cap; ++c)
                                    if (fd->parts[p].caps[c].role == want) cap = &fd->parts[p].caps[c];
                            if (!cap) { ow = fmt::format("the descriptor has no capsule of role {} on a woman's family", PpbPelvis::Rule::kRole[k]); break; }
                            const float d[3] = { cap->b[0] - g_omap.rest[k][0], cap->b[1] - g_omap.rest[k][1], cap->b[2] - PpbPelvis::Rule::kTipToPelvisZ - g_omap.rest[k][2] };
                            worst = (std::max)(worst, std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]));
                        }
                    }
                    if (ow.empty() && worst > 1e-4f) ow = fmt::format("its rests are not the descriptor's pass-16 tips (largest gap {:.5f} u)", worst);
                    if (ow.empty()) {
                        g_orf = true;

                        g_tube = PpbPelvis::Rule::KeyOn(ObjectHold::g_tune.ownSkinTube, 1.f) && !g_omap.tube.empty();
                        {
                            std::string tl;
                            for (const auto& T : g_omap.tube)
                                tl += fmt::format("{}{} '{}' {} pts / {} bones / {} rows / {} welded pairs / {} PPB bones", tl.empty() ? "" : ", ", T.tag, T.shape, T.n, T.nbShape, T.rows.size(),
                                                  T.weld.size(), T.np);
                            logger::info("OWNSKIN ORIFICE TUBES {}: the map is PPBORF{} - {} inner shape(s){}{}{}", g_tube ? "ON" : "OFF", g_omap.version, g_omap.tube.size(),
                                         tl.empty() ? "" : ": ", tl,
                                         g_tube ? " | ownSkinTube 1: each written after her skin's opening rows, every welded seam pair checked by name (a refused one = a [warning]: the seam will split)"
                                                : (g_omap.tube.empty() ? " | no tube section: her inner meshes stay on her own bones (B104)" : " | ownSkinTube 0: her inner meshes stay on her own bones (lane H)"));
                        }
                        logger::info("OWNSKIN ORIFICE ON: '{}' (checksum {:016X}) - {} topologies ({}), the {} opening bones' rests = the pass-16 descriptor's tips{} (largest gap {:.1e} u) | "
                                     "the skeletons get {} nodes under NPC Pelvis [Pelv]; a body of a listed topology its 17 outer bones (proven up to {} on one partition)",
                                     g_omapPath, g_omap.sum, g_omap.var.size(),
                                     g_omap.var.size() >= 2 ? fmt::format("{} {} pts / {} rows, {} {} pts / {} rows", g_omap.var[0].tag, g_omap.var[0].n, g_omap.var[0].rows.size(),
                                                                          g_omap.var[1].tag, g_omap.var[1].n, g_omap.var[1].rows.size())
                                                            : std::string("-"),
                                     g_omap.nBones, g_omap.nBones == PpbPelvis::Rule::kBodies ? " + his inner ring's 8 = PelvisRule's table (B107, PPBORF4)" : "", worst, g_omap.nBones,
                                     kPartitionProven);
                    }
                }
            }
            if (!g_orf) logger::warn("OWNSKIN ORIFICE OFF: {} ('{}') - no opening bone on any skeleton or body: the Havok openings build on nobody (pelvHavok reads 1)", ow, g_omapPath);
        }

        g_orfTol  = PpbPelvis::Rule::KeyOn(ObjectHold::g_tune.orfSkinTol, 1.f) ? POS::kTolSteps : 0;
        g_headPad = PpbPelvis::Rule::KeyOn(ObjectHold::g_tune.lipHeadPad, ObjectHold::GrabTune::kHeadPadCompiled);
        g_headUv  = PpbPelvis::Rule::KeyOn(ObjectHold::g_tune.lipHeadUv, ObjectHold::GrabTune::kHeadPadCompiled);
        g_sideUv  = PpbPelvis::Rule::KeyOn(ObjectHold::g_tune.sbSideByUv, 1.f);
        logger::info("OWNSKIN B114 (every adult woman on a supported body): orfSkinTol {} (her opening points' weights: {}) | sbSideByUv {} (a breast pressed over her middle line keeps its own bones) | "
                     "lipHeadPad {} (a head's zero-filled bone lists {}) | lipHeadUv {} (the same head mesh with an older texture layout {})",
                     g_orfTol ? 1 : 0, g_orfTol ? fmt::format("up to {} last-digit steps off the map's", g_orfTol) : std::string("bit for bit, B113"), g_sideUv ? 1 : 0, g_headPad ? 1 : 0,
                     g_headPad ? "read past" : "refused, B113", g_headUv ? 1 : 0, g_headUv ? "taken" : "refused, B113");
        g_headLe = PpbPelvis::Rule::KeyOn(ObjectHold::g_tune.lipHeadLe, 1.f);
        {
            std::uintptr_t    held = 0;
            const char* const shut = LeDoorShut(&held);
            char              mod[MAX_PATH]{};
            if (held) {
                HMODULE h = nullptr;
                if (::GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCSTR>(held), &h) && h) ::GetModuleFileNameA(h, mod, MAX_PATH);
            }
            logger::info("OWNSKIN B115 (the old Skyrim LE heads): lipHeadLe {} ({}) | the game's own conversion: {}{} | headLeFile {} (her head size, neck size and mouth place from such a file)", g_headLe ? 1 : 0,
                         !g_headLe ? "refused, B114" : g_headPad ? "her lips are written after the game's own step" : "needs lipHeadPad 1: these heads' lists are filled up with zeros",
                         shut ? shut : "stands where it should", mod[0] ? fmt::format(" [{}]", mod) : std::string(), ObjectHold::HeadLeFileOn() ? 1 : 0);
        }
        const bool gtKey = PpbPelvis::Rule::KeyOn(ObjectHold::g_tune.gtPieces, 1.f);
        g_gtPieces       = GtPiecesOn(ObjectHold::g_tune.gtPieces);
        logger::info("OWNSKIN GT PIECES {}: gtPieces {}{} - {}", g_gtPieces && lvl >= 2 ? "ON" : "OFF", gtKey ? 1 : 0,
                     gtKey && !g_gtPieces ? ", but PPB's bones do not go onto every woman in this game (the OWNSKIN ALL line says why)" : "",
                     g_gtPieces ? (lvl >= 2 ? "clothes, jewels and furs made for GT Softbody go onto PPB's own breast bones when the game reads them (weights and points kept); GT's hidden breast "
                                              "collision shapes onto NPC Spine2, GT's Soft_* nodes out of the file: PPB uses none of GT's bones and FSMP simulates no breast of GT's"
                                            : "a dry run (sbOwnSkin 1): no piece is touched")
                                : "pieces made for GT Softbody stay on GT's own bones (their physics is FSMP's; PPB's breast does not move them)");
        g_level.store(lvl, std::memory_order_relaxed);
        return true;
    }

    bool GtBonesRead() {
        g_mainTid = ::GetCurrentThreadId();
        constexpr const char* kFile[2] = { "actors\\character\\character assets female\\skeleton_female.nif", "actors\\character\\character assets female\\skeletonbeast_female.nif" };
        std::string           said;
        for (int i = 0; i < 2; ++i) {
            std::vector<std::uint8_t> b;
            std::string               why;
            if (!GameFile::Read(std::string("meshes\\") + kFile[i], b)) why = "the game has no such file";
            else GtBones::ReadFile(b.data(), b.size(), g_gtNode[i], why);
            said += fmt::format("{}{} of {} found in '{}'{}", i ? ", " : "", g_gtNode[i].size(), GtBones::kAll, kFile[i], why.empty() ? std::string() : " (" + why + ")");
        }
        if (g_gtNode[0].empty() && g_gtNode[1].empty()) {
            logger::info("OWNSKIN GT BONES FROM YOUR OWN SKELETON: none: GT Softbody's skeleton is not in your game ({})", said);
            return false;
        }
        const bool pieces = g_gtPieces && g_level.load(std::memory_order_relaxed) >= 2;
        g_gtBones.store(pieces ? 1 : 2, std::memory_order_release);
        logger::info("OWNSKIN GT BONES FROM YOUR OWN SKELETON: {} | added to PPB's skeletons: {}", said,
                     pieces ? "the 33 that are not of the breast (PPB's own breast is on: what is made for GT hangs on PPB's breast bones)"
                            : "all of them (PPB does not move the pieces made for GT: they keep GT's bones and GT's physics)");
        return true;
    }

    void RefreshSet(const char* a_when) {
        if (All() <= 0 || g_level.load(std::memory_order_relaxed) <= 0) return;
        BuildSet(a_when ? a_when : "?");
    }

    int AllLevel() { return g_level.load(std::memory_order_relaxed) > 0 ? All() : 0; }

    namespace {

        RE::BSModelDB::DBTraits::ArgsType StoreArgs() {
            RE::BSModelDB::DBTraits::ArgsType a;
            a.LODmult = 3; a.texLoadLevel = 3; a.unk8 = false; a.unk9 = false; a.unkA = true; a.postProcess = true;
            return a;
        }
        bool StoreAsk(const char* a_path, RE::NiPointer<RE::NiNode>& a_root, int& a_err) {
            a_err = static_cast<int>(RE::BSModelDB::Demand(a_path, a_root, StoreArgs()));
            return a_err == 0 && a_root.get();
        }

        const char* StoreEntry(const char* a_path, void*& a_entry) {
            static REL::Relocation<std::uintptr_t> s_demand{ RELOCATION_ID(74040, 75782) };
            constexpr std::uint8_t kDemand[] = { 0x40, 0x57, 0x48, 0x83, 0xEC, 0x30, 0x48, 0xC7, 0x44, 0x24, 0x28, 0xFE, 0xFF, 0xFF, 0xFF, 0x48, 0x89, 0x5C, 0x24, 0x40, 0x48, 0x8B, 0xDA, 0x48, 0xC7,
                                                 0x44, 0x24, 0x20, 0x00, 0x00, 0x00, 0x00, 0x48, 0x8D, 0x54, 0x24, 0x20, 0xE8 };
            constexpr std::uint8_t kInner[]  = { 0x4C, 0x8B, 0xDC, 0x57, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56, 0x41, 0x57, 0x48, 0x81, 0xEC, 0x30, 0x02, 0x00, 0x00 };
            const auto*            d         = reinterpret_cast<const std::uint8_t*>(s_demand.address());
            if (std::memcmp(d, kDemand, sizeof kDemand) != 0) return "the game's ask function is not the known one (another plugin changed it)";
            std::int32_t rel = 0;
            std::memcpy(&rel, d + sizeof kDemand, 4);
            const auto* in = d + sizeof kDemand + 4 + rel;
            if (!ExtentReadable(in, sizeof kInner) || std::memcmp(in, kInner, sizeof kInner) != 0) return "the game's inner ask function is not the known one (another plugin changed it)";
            const auto args = StoreArgs();
            using Inner = int (*)(const char*, void**, const RE::BSModelDB::DBTraits::ArgsType&);
            a_entry = nullptr;
            if (reinterpret_cast<Inner>(in)(a_path, &a_entry, args) != 0 || !a_entry) return "the game did not hand its entry out";
            return nullptr;
        }
    }
    void StoreFix() {
        if (!PpbPelvis::Rule::KeyOn(ObjectHold::g_tune.skinStoreFix, 1.f)) {
            logger::info("OWNSKIN STORE OFF (skinStoreFix 0): the game is not asked for the shared body files (B113) - a copy it read before PPB's load hook went in stays without PPB's bones");
            return;
        }
        const int level = g_level.load(std::memory_order_relaxed);
        if (level < 2 || All() <= 0) return;
        struct Shared { const char* dir; const char* file; };
        for (const Shared& f : { Shared{ "actors\\character\\character assets\\", "femalebody_1.nif" }, Shared{ "actors\\character\\character assets\\", "femalebody_0.nif" } }) {
            const std::string p     = std::string(f.dir) + f.file;
            const std::string lower = "data/meshes/" + M::NormPath(p.c_str());
            if (!InSet(lower.c_str()) || ChildSkin(lower.c_str())) {
                logger::info("OWNSKIN STORE '{}': not asked - no adult woman on a PPB skeleton wears it (THE SKIN SET)", f.file);
                continue;
            }
            if (Skipped(lower.c_str())) { logger::info("OWNSKIN STORE '{}': not asked - PPB.ini [OwnSkin] sSkipFiles (his opt-out)", f.file); continue; }
            const auto                t0   = std::chrono::steady_clock::now();
            const std::uint64_t       seen = g_bodyOnMain.load(std::memory_order_relaxed);
            RE::NiPointer<RE::NiNode> root;
            int                       err = 0;
            if (!StoreAsk(p.c_str(), root, err)) { logger::warn("OWNSKIN STORE '{}': the game has no such file (its error {}) - nothing done", f.file, err); continue; }
            const bool  hook = g_bodyOnMain.load(std::memory_order_relaxed) != seen;
            bool        has  = StoreWritten(root.get());
            char        who[200]{};
            std::string why, how = hook ? "the game had not read it yet - read now, through PPB's load hook" : "in memory already, with PPB's bones", parts;
            Rec         r;
            const auto  write = [&](RE::NiNode* a_root, bool a_stored) {
                r        = Rec{};
                r.kind   = kBody;
                r.level  = static_cast<std::uint8_t>(level);
                r.tid    = ::GetCurrentThreadId();
                r.onMain = r.tid == g_mainTid ? 1 : 0;
                r.seq    = g_seq.fetch_add(1, std::memory_order_relaxed) + 1;
                r.allOn  = 1;
                r.stored = a_stored ? 1 : 0;
                Copy(r.path, sizeof r.path, lower.c_str());
                LARGE_INTEGER q{};
                ::QueryPerformanceCounter(&q);
                r.qpc = q.QuadPart;
                if (!BodySeh(a_root, &r) && r.why[0] == '\0') Copy(r.why, sizeof r.why, "a fault inside the patch (caught) - see the counters");
                Queue(r);
                GtPieceRun(a_root, lower.c_str(), level, a_stored);
                parts = fmt::format("PPB's breast bones{}{} | ", r.btBase > 0 ? ", butt bones" : " (NO butt: its OWNSKIN line says why)",
                                    r.orResult == 2 ? ", opening bones" : " (NO openings: its OWNSKIN ORIFICE line says why)");
                return r.result == 2;
            };
            const char* held = has || hook ? nullptr : StoreHeld(root.get(), who, sizeof who);
            if (!has && hook) why = "PPB's load hook read it just now and did not write it (its own OWNSKIN line says why)";
            else if (!has && !held) {
                has = write(root.get(), true);
                how = "the game held it in memory BEFORE PPB's load hook went in - WRITTEN there (nobody wore it)";
                why = has ? "" : r.why;
                if (!has) held = StoreHeld(root.get(), who, sizeof who);
            }
            void*       entry  = nullptr;
            const char* noKeep = nullptr;
            if (!has && held) {
                RE::NiPointer<RE::NiNode> fresh;
                g_storeAsk.store(true, std::memory_order_relaxed);
                for (const char* way : { ".\\", "..\\character assets\\" })
                    if (!fresh && (!StoreAsk((std::string(f.dir) + way + f.file).c_str(), fresh, err) || fresh.get() == root.get())) fresh.reset();
                g_storeAsk.store(false, std::memory_order_relaxed);
                if (!fresh) why = fmt::format("{}; and the game does not open the file a second time (its error {}: packed in an archive?)", held, err);
                else if (!StoreWritten(fresh.get()) && !write(fresh.get(), false))
                    why = fmt::format("{}; and the fresh copy: {}", held, r.why);
                else if (noKeep = StoreEntry(p.c_str(), entry); noKeep) why = fmt::format("{}; and the fresh copy could not take its place: {}", held, noKeep);
                else {
                    RE::NiNode* now = nullptr;
                    Rd(entry, 0x28, now);
                    if (now != root.get()) why = fmt::format("{}; and the store holds yet another copy now", held);
                    else {
                        fresh->IncRefCount();
                        ::InterlockedExchangePointer(reinterpret_cast<void* volatile*>(static_cast<std::uint8_t*>(entry) + 0x28), fresh.get());
                        RE::NiPointer<RE::NiNode> again;
                        has = StoreAsk(p.c_str(), again, err) && again.get() == fresh.get() && StoreWritten(again.get());
                        how = fmt::format("the game held it in memory BEFORE PPB's load hook went in, and {} - that copy is left as it is; a FRESH copy of the same file, WRITTEN, took its place in the store", held);
                        why = has ? "" : fmt::format("{}; and the store does not hand the fresh copy out", held);
                    }
                }
            } else if (has)
                noKeep = StoreEntry(p.c_str(), entry);
            std::uint32_t st = 0;
            if (entry) Rd(entry, 0x0C, st);
            const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            if (has)
                logger::info("OWNSKIN STORE '{}': {} | {}{} | {:.1f} ms at the start of the game{}{}", f.file, how, parts,
                             noKeep ? fmt::format("NOT kept in the game's store for the session: {}", noKeep)
                                    : fmt::format("kept in the game's store for the session (its other holders: {})", static_cast<int>(st & 0x07FFFFFFu) - 1),
                             ms, who[0] ? " | when asked " : "", who);
            else
                logger::warn("OWNSKIN STORE '{}': not written yet at the start of the game (PPB asks again when the game loads the file; its OWNSKIN line then is the answer) - {}{}{} | only if that never comes: {} | {:.1f} ms", f.file, why, who[0] ? " | " : "", who,
                             std::strstr(f.file, "_1.nif") ? "a woman of weight 100 on the shared body stays without PPB's breast, butt and opening bones"
                                                           : "every woman under weight 100 on the shared body stays without PPB's breast, butt and opening bones", ms);
        }
    }

    void LogOn(bool a_hookOn, const char* a_slot) {
        const int lvl = g_level.load(std::memory_order_relaxed);
        if (lvl <= 0) return;
        if (!a_hookOn) {
            g_level.store(0, std::memory_order_relaxed);
            logger::warn("OWNSKIN OFF: the load hook could not be installed ({}) - nothing is written", a_slot ? a_slot : "?");
            return;
        }
        std::string files;
        for (const auto& t : g_allow) files += (files.empty() ? "" : " | ") + t;
        auto* rnd = RE::BSGraphics::Renderer::GetSingleton();
        logger::info("OWNSKIN ON level {} ({}) | map '{}' kind {} version {} flags 0x{:X}{} fnv {:016X} - {} GT points, {} triangles; source: {} | own bones 50: {} .. {} (their rests: PPB's own table) | "
                     "files [{}] | Bone Limit Extender {} | partitions proven up to {} bones (G10 99 + G10b 137 PASSED 12-05) | the skeleton files: adult female 'skeleton*female*.nif' (never "
                     "child / kid / teen / 1stperson) get 52 nodes under NPC L / R PreBreast | the renderer's device 0x{:X} | PostCreate slot {} | follow writer: sbOwnSkinFollow (live){}",
                     lvl, lvl >= 2 ? "WRITE" : "DRY RUN: computed and said, nothing of the game written", g_mapPath, g_map.kind, g_map.version, g_map.flags,
                     (g_map.flags & M::kFlagNeverShip) ? " (NEVER SHIP: GT-derived, local only)" : "", g_mapSum, g_map.nv, g_map.nt, g_map.source, g_map.bones[0].ppb,
                     g_map.bones[M::kBones - 1].ppb, files.empty() ? std::string("none") : files,
                     g_ble ? "LOADED" : "NOT loaded", kPartitionProven,
                     rnd ? reinterpret_cast<std::uintptr_t>(static_cast<void*>(rnd->GetRuntimeData().forwarder)) : 0u, a_slot ? a_slot : "?",
                     (!g_layout ? std::string()
                                : fmt::format(" | LAYOUT B (sbLayout 1): map '{}' version {} kind {} region {} combine {} flags 0x{:X} fnv {:016X}, {} bones (29 per breast: N, D1-D10, "
                                              "M1-M8, F1-F6, K1-K4), {} reference points, {} triangles, merge {:.2f} midline {:.2f} u; source: {} | the skeletons ALSO get 56 nodes under "
                                              "PPB_BrL / PPB_BrR (the 52 kept, N shared); the body files 58 breast bones (by HER weights: Breast01-03 -> PPB, the rest from Spine2) - GT's "
                                              "map not read (the 52 named by rule)",
                                              g_lmapPath, g_lmap.version, g_lmap.kind, g_lmap.region, g_lmap.combine, g_lmap.flags, g_lmapSum, M::kBreastBBones, g_lmap.nv, g_lmap.nt,
                                              g_lmap.mergeEps, g_lmap.midX, g_lmap.source)) +
                     (!g_butt ? std::string()
                             : fmt::format(" | butt map '{}' version {} kind {} combine {} (sbButtMapV {}) flags 0x{:X} fnv {:016X}, {} bones (R 19 / L 19: {} .. {}), {} reference "
                                           "points, {} triangles; source: {} | the skeletons ALSO get 40 nodes under CME L / R PreButt (PPB_BtL / PPB_BtR + 19 each); the body files 38 "
                                           "bones after the breast's 50 (sbOwnSkinButt 1)",
                                           g_bmapPath, g_bmap.version, g_bmap.kind, g_bmap.combine, ObjectHold::g_tune.sbButtMapV, g_bmap.flags, g_bmapSum, M::kButtBones, g_bmap.bones[0].name,
                                           g_bmap.bones[M::kButtBones - 1].name, g_bmap.nv, g_bmap.nt, g_bmap.source)));
        if (All() > 0) {
            const PathSet* s = g_set.load(std::memory_order_acquire);
            std::string    sk;
            for (const auto& t : g_skip) sk += (sk.empty() ? "" : " | ") + t;
            logger::info("OWNSKIN ALL ON level {} (sbOwnSkinAll): {} | THE SKIN SET {} body path(s) (the OWNSKIN SET lines) + sFiles; sSkipFiles [{}] | the CBBE-family test "
                         "before any write: >= {:.0f} % of her looked-up UVs within {} of a map corner, 0 outside the map, 0 without a PPB owner | the follow helper for "
                         "EVERY woman wearing a patched file (high + middle-high process lists; the player: sbOwnSkinFollowPlayer {} - live) - whatever sbOwnSkinFollow "
                         "says; written in each bone's parent's frame, nothing written while her donors do not move | children never (the child guard) "
                         "| the write clock: QPC {} Hz",
                         All(), All() >= 2 ? "one-group files + SEVERAL groups, GT (their Soft_* weight off, PPB's bones into their slots), plain CBBE's butt (from her pelvis)"
                                           : "one-group CBBE-family files (several groups / GT: sbOwnSkinAll 2)",
                         s ? s->size() : 0u, sk, 100.0 * M::kFamilyMin, M::kCornerUv, ObjectHold::SbOwnSkinFollowPlayerOn() ? 1 : 0, g_qpf);
        }
        if (Lips() > 0) {
            std::string files, topo;
            for (const auto& t : g_lipAllow) files += (files.empty() ? "" : " | ") + t;
            int nt = 0;
            const LM::LipTopo* tt = LM::Topos(&nt);
            for (int ti = 0; ti < nt; ++ti) topo += fmt::format("{}{} {} pts ({} lip points)", topo.empty() ? "" : ", ", tt[ti].key, tt[ti].n, tt[ti].count);
            const PathSet* hs = g_lipSet.load(std::memory_order_acquire);
            logger::info("OWNLIPS ON level {} (sbOwnLips; {}) | 12 bones PPB_LipU1-6 / PPB_LipD1-6 at the tips of his 12 lip capsules, children of NPC Head [Head] (identity, "
                         "scale 1) on every adult female skeleton | heads: [OwnLips] sFiles [{}]{} | tables: {} - a head is written only if her point count AND every lip "
                         "point's UV halves are a table's (else SKIP) | weights: the lip share from NPC Head only, every written point on the 1/2048 grid (sum exactly 1) | "
                         "the drive {}: a lip bone moves ONLY while a probe of his (finger boxes, his mouth, his wand, a held object / weapon) is inside THAT lip's capsule, "
                         "eased back to its EXACT rest (lipRiseMs {} / lipFallMs {}), then not written; her talk / expressions are morphs: never a write | the mouth morph on a "
                         "lip-bone woman: his finger never opens it, her lower lip down past lipMorphDepthU {} u opens it x lipMorphShare {}, his mouth (the kiss) as today",
                         Lips(), Lips() >= 2 ? "+ every adult woman's FaceGen head" : "the allowlist only", files.empty() ? std::string("none") : files,
                         hs ? fmt::format(" + THE HEAD SET {} file(s)", hs->size()) : std::string(), topo, lvl >= 2 ? "ON" : "OFF (sbOwnSkin 1: a dry run)",
                         ObjectHold::LipRiseMs(), ObjectHold::LipFallMs(), ObjectHold::LipMorphDepthU(), ObjectHold::LipMorphShare());
            if (LM::g_lipV2)
                logger::info("OWNLIPS V2 (lipCapsV2 1): his Mouth_v2 capsules (12 short upright lips + his 2 sensors) on the HumanF mouth part, the LOWER ones shrunk by the chin fit "
                             "(r D1-D6 {:.2f} {:.2f} {:.2f} {:.2f} {:.2f} {:.2f} u: clear of his chin capsules at rest and at the half-open morph), the 12 bones at their lip corners | "
                             "live keys: lipPushV2 {} (the one-way push: lower lip down + lipFwdShare {:.2f} forward, upper mirrored, never back / sideways / closing), "
                             "lipNeighbourK {:.2f}, lipApproach {} (open {:.2f} from {:.1f} to {:.1f} u), lipCapsFollowMorph {}, lipTalkYield {}",
                             LM::TablesV2::kCapR[6], LM::TablesV2::kCapR[7], LM::TablesV2::kCapR[8], LM::TablesV2::kCapR[9], LM::TablesV2::kCapR[10], LM::TablesV2::kCapR[11],
                             ObjectHold::LipPushV2On() ? 1 : 0, ObjectHold::LipFwdShare(), ObjectHold::LipNeighbourK(), ObjectHold::LipApproachOn() ? 1 : 0,
                             ObjectHold::LipApproachOpen(), ObjectHold::LipApproachFarU(), ObjectHold::LipApproachNearU(), ObjectHold::LipCapsFollowMorphOn() ? 1 : 0,
                             ObjectHold::LipTalkYieldOn() ? 1 : 0);
            if (LM::g_lipV4) {
                const auto len = [](int k) {
                    const float* a = LM::TablesV4::kCapA[k];
                    const float* b = LM::TablesV4::kCapB[k];
                    return std::sqrt((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]));
                };
                std::string dirs;
                for (int k = 0; k < LM::kLipBones; ++k)
                    dirs += fmt::format("{}{} ({:+.2f} {:+.2f})", k ? " " : "", LM::Tables::kName[k] + 7, LM::TablesV4::kDir[k][0], LM::TablesV4::kDir[k][2]);
                logger::info("OWNLIPS V4 (lipCapsV4 1): HIS Mouth_v3 capsules (the upper six as sculpted r {:.2f}; the lower six his r {:.2f} + his top end, the bottom raised "
                             "as B85: length D1-D6 {:.2f} {:.2f} {:.2f} {:.2f} {:.2f} {:.2f} u), the map by her jaw morph + her lip line z {:.2f} {:.2f} {:.2f} {:.2f} {:.2f} {:.2f} | the allowed "
                             "directions (x her side, z up): {} | live keys: lipPushV3 {}, lipDirV4 {}, lipShareV4 {} (lipShareK {:.2f}), lipMouthSensor {} (TEETH at {:.2f} u = BigAah {:.2f} "
                             "alone, FULL at {:.2f} u or the Entrance sensor; the guard lipSensorNearU {:.2f} u)",
                             LM::TablesV4::kCapR[0], LM::TablesV4::kCapR[6], len(6), len(7), len(8), len(9), len(10), len(11), LM::TablesV4::kSeamZ[0],
                             LM::TablesV4::kSeamZ[1], LM::TablesV4::kSeamZ[2], LM::TablesV4::kSeamZ[3], LM::TablesV4::kSeamZ[4], LM::TablesV4::kSeamZ[5], dirs,
                             ObjectHold::LipPushV3On() ? 1 : 0, ObjectHold::LipDirV4On() ? 1 : 0, ObjectHold::LipShareV4On() ? 1 : 0, ObjectHold::LipShareK(),
                             ObjectHold::LipMouthSensorOn() ? 1 : 0, ObjectHold::LipPartStartU(), ObjectHold::MouthTeethAah(), ObjectHold::LipPartFullU(),
                             ObjectHold::LipSensorNearU());
            }
            if (LM::g_lipV3)
                logger::info("OWNLIPS B87 (step 1): lipCornerMap {} ({}) | live keys: lipTouchFollow {} (the touch rides with its lip capsule: the open mouth takes the lip "
                             "away from his finger), lipTeethFirst {} (the gate's ENTER and her Entrance sensor open the TEETH first; FULL once parted lipPartFullU, the deep "
                             "hold / throat or the kiss), lipSlideDir {} (the push direction "
                             "also re-taken from the capsule's axis to his finger as he slides, on the side it came in from; the larger of the two) | mouthTeethAah {:.2f} "
                             "(TEETH = BigAah alone), mouthPhoneme2Max {:.2f} (FULL's BigAah, with Oh)",
                             LM::g_lipCorner ? 1 : 0, LM::g_lipCorner ? "the v4 point tables with U1 / D1 / U6 / D6 centred on her mouth corner" : "B86's v4 point tables",
                             ObjectHold::LipTouchFollowOn() ? 1 : 0, ObjectHold::LipTeethFirstOn() ? 1 : 0, ObjectHold::LipSlideDirOn() ? 1 : 0, ObjectHold::MouthTeethAah(),
                             ObjectHold::MouthPhoneme2Max());
            if (LM::g_lipV4)
                logger::info("OWNLIPS B90 (step 2): lipCornerFadePast {} ({}) | live: lipCornerAlongSkin {} (the 4 corner bones move ALONG her skin at her mouth corner - the same "
                             "size, the direction on her skin's plane with its back part; her normal there closed ({:+.2f} {:+.2f} {:+.2f}), open by the morph)",
                             LM::g_lipFade ? 1 : 0, LM::g_lipFade ? "the corner bones' weights past her open mouth corner faded to 0 over 0.3 u - only the opening's edge moves"
                                                     : "the corner map's weights",
                             ObjectHold::LipCornerAlongSkinOn() ? 1 : 0, LM::TablesV4T::kN0[0][0], LM::TablesV4T::kN0[0][1], LM::TablesV4T::kN0[0][2]);
            if (LM::g_lipV4)
                logger::info("OWNLIPS B91 (step 2): the corner skin past her open corner = {} (lipCornerFadePast {}, lipCornerFadePastU {:.2f}) | live: lipOpenGraded {} (the mouth opens "
                             "by PPB's push on her LOWER lip: half at lipOpenHalfU {:.2f} u, full at lipOpenFullU {:.2f} u; Oh = a, BigAah = a x mouthPhoneme2Max; needs "
                             "lipMouthSensor 1) | lipCornerOShape {} (drops at the full open: U next {:.2f}, U edge {:.2f}, D next {:.2f}, D edge {:.2f} u; the edges ride to her "
                             "open corner: U1 ({:+.3f} {:+.3f}) U6 ({:+.3f} {:+.3f}) D1 ({:+.3f} {:+.3f}) D6 ({:+.3f} {:+.3f}) x / y at a = 1) | either on: the 4 corners push "
                             "sideways at every opening, U + D as a pair by the opening",
                             LM::g_lipFadeW == 3 ? "faded in RINGS around her corner over 1.25 u (TablesV4W3, his zones - B99 lane L)"
                             : LM::g_lipFadeW == 2 ? "faded WIDE into her cheek over 2.0 u (TablesV4W2)"
                                                 : (LM::g_lipFadeW == 1 ? "faded WIDE into her cheek over 1.0 u (TablesV4W1)"
                                                                        : (LM::g_lipFade ? "faded over 0.3 u (TablesV4F, B90 s2)" : "the corner map's weights")),
                             LM::g_lipFade ? 1 : 0, ObjectHold::LipCornerFadePastU(), ObjectHold::LipOpenGradedOn() ? 1 : 0, ObjectHold::LipOpenHalfU(), ObjectHold::LipOpenFullU(),
                             ObjectHold::LipCornerOShapeOn() ? 1 : 0, ObjectHold::LipOUpNextU(), ObjectHold::LipOUpEdgeU(), ObjectHold::LipODnNextU(), ObjectHold::LipODnEdgeU(),
                             LM::TablesV4Q::kRideXY[0][0], LM::TablesV4Q::kRideXY[0][1], LM::TablesV4Q::kRideXY[1][0], LM::TablesV4Q::kRideXY[1][1], LM::TablesV4Q::kRideXY[2][0],
                             LM::TablesV4Q::kRideXY[2][1], LM::TablesV4Q::kRideXY[3][0], LM::TablesV4Q::kRideXY[3][1]);
            if (LM::g_lipV4)
                logger::info("OWNLIPS B89 (step 3) THE CORNERS: lipCornerRide {} (the corner capsules ride onto her open-mouth corner: D1 / D6 open rides Oh ({:+.2f} {:+.2f} {:+.2f}) / "
                             "({:+.2f} {:+.2f} {:+.2f}), BigAah ({:+.2f} {:+.2f} {:+.2f}) / ({:+.2f} {:+.2f} {:+.2f})) | lipCornerDirDeg {:.0f} (degrees from up / down toward her side; 0 = his "
                             "Mouth_v3 axes) | lipCornerShare {:.2f} (0 = lipUpShare / lipDownShare) | lipCornerPair {} | lipCornerLog {}",
                             ObjectHold::LipCornerRideOn() ? 1 : 0, LM::TablesV4O::kRideOhC[2][0], LM::TablesV4O::kRideOhC[2][1], LM::TablesV4O::kRideOhC[2][2],
                             LM::TablesV4O::kRideOhC[3][0], LM::TablesV4O::kRideOhC[3][1], LM::TablesV4O::kRideOhC[3][2], LM::TablesV4O::kRideAahC[2][0],
                             LM::TablesV4O::kRideAahC[2][1], LM::TablesV4O::kRideAahC[2][2], LM::TablesV4O::kRideAahC[3][0], LM::TablesV4O::kRideAahC[3][1],
                             LM::TablesV4O::kRideAahC[3][2], ObjectHold::LipCornerDirDeg(), ObjectHold::LipCornerShare(), ObjectHold::LipCornerPairOn() ? 1 : 0,
                             ObjectHold::LipCornerLogOn() ? 1 : 0);
            if (LM::g_lipV4)
                logger::info("OWNLIPS B95 (lane L) THE CHEEK BONES: {} | lipCornerWall {} now (live: 0 no wall, 1 the corners stop at her MouthCorner capsule's OUTER side, 2 at "
                             "its MIDDLE, 3 THE MIX = the corners at 1 + the cheek bones at the middle)",
                             LM::g_lipCheek ? fmt::format("ON with {} - PPB_LipCL / PPB_LipCR after the 12 on every adult female skeleton, at her mouth corners; her Hph head: "
                                                          "{} points past her open corners give their U / D-equal share to them ({}); the vanilla head: none",
                                                          LM::g_lipFadeW == 3 ? "TablesV4W3 (his zones, B99 lane L)" : "TablesV4W2",
                                                          LM::g_lipFadeW == 3 ? LM::TablesV4W3S::kCheekHphN : LM::TablesV4W2S::kCheekHphN,
                                                          LM::g_lipFadeW == 3 ? "TablesV4W3S" : "TablesV4W2S")
                                            : std::string("OFF (only with lipCornerFadePastU 2 = TablesV4W2, a RESTART) - lipCornerWall 3 = the corners at 1, no cheek bone"),
                             ObjectHold::LipCornerWallMode());
            if (LM::g_lipV3 && !LM::g_lipV4) {
                const auto len = [](int k) {
                    const float* a = LM::TablesV3::kCapA[k];
                    const float* b = LM::TablesV3::kCapB[k];
                    return std::sqrt((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]));
                };
                logger::info("OWNLIPS V3 (lipCapsV3 1): her lip map split by HER jaw morph (a lower-lip point only on D bones, an upper only on U, by her lip line z {:.2f} "
                             "{:.2f} {:.2f} {:.2f} {:.2f} {:.2f}) | his capsules: the upper six as sculpted (r {:.2f}), the lower six his radius (r {:.2f}) + his top end, the "
                             "bottom end raised (length D1-D6 {:.2f} {:.2f} {:.2f} {:.2f} {:.2f} {:.2f} u: never out under her chin) | live keys: lipPushV3 {} (up / down only: "
                             "the upper x lipUpShare {:.2f}, the lower x lipDownShare {:.2f}, the seam rule), lipNeighbourK {:.2f}, lipMorphHold {:.2f} (test)",
                             LM::TablesV3::kSeamZ[0], LM::TablesV3::kSeamZ[1], LM::TablesV3::kSeamZ[2], LM::TablesV3::kSeamZ[3], LM::TablesV3::kSeamZ[4],
                             LM::TablesV3::kSeamZ[5], LM::TablesV3::kCapR[0], LM::TablesV3::kCapR[6], len(6), len(7), len(8), len(9), len(10), len(11),
                             ObjectHold::LipPushV3On() ? 1 : 0, ObjectHold::LipUpShare(), ObjectHold::LipDownShare(), ObjectHold::LipNeighbourK(),
                             ObjectHold::LipMorphHold());
            }
        }
        StoreFix();
    }

    bool DriveOn() { return g_level.load(std::memory_order_relaxed) >= 2; }
    bool LayoutB() { return g_layout && g_level.load(std::memory_order_relaxed) >= 1; }

    bool HeadTakenByMesh(const char* a_path) {
        if (!a_path) return false;
        const std::string p   = M::NormPath(a_path);
        bool              yes = false;
        ::AcquireSRWLockShared(&g_lfLock);
        for (const auto& f : g_lipFiles) yes = yes || (f->mesh && M::NormPath(f->path) == p);
        ::ReleaseSRWLockShared(&g_lfLock);
        return yes;
    }
    bool LayoutBoneOf(int a_side, int a_j, LayoutBone& a_out) {
        if (!LayoutB() || a_side < 0 || a_side > 1 || a_j < 0 || a_j >= M::kBreastBSide) return false;
        const auto& b = g_lmap.bones[a_side * M::kBreastBSide + a_j];
        a_out.name = b.name;
        a_out.ring = b.ring;
        a_out.body = b.body;
        a_out.sig  = b.sig;
        for (int q = 0; q < 3; ++q) a_out.rest[q] = b.rest[q];
        return true;
    }
    bool ButtOn() { return g_butt && g_level.load(std::memory_order_relaxed) >= 1; }
    const char* AnchorName(char a_side) { return a_side == 'R' ? kAnchor[1] : kAnchor[0]; }

    namespace {
        Rec g_drain[kRing];

        std::string ButtSkelText(const Rec& r) {
            if (!r.btOn) return std::string();
            if (r.btResult == 0) return fmt::format(" | butt: SKIPPED - {}", r.btWhy);
            return fmt::format(" | butt: {} - PPB_BtL / PPB_BtR under CME L / R PreButt (identity: NPC L / R Butt's rest frame, its sibling) + 19 bones each at the map's "
                               "rest | B2's rest under its anchor: L ({:.4f} {:.4f} {:.4f}) R ({:.4f} {:.4f} {:.4f}) | flags copied from NPC Butt (0x{:X})",
                               r.btResult == 2 ? fmt::format("WRITTEN: {} nodes added", r.btAdded) : std::string("DRY RUN: would add 40 nodes"), r.btRest0[0][0],
                               r.btRest0[0][1], r.btRest0[0][2], r.btRest0[1][0], r.btRest0[1][1], r.btRest0[1][2], r.btFlags);
        }

        std::string LayoutSkelText(const Rec& r) {
            if (!r.lyOn) return std::string();
            if (r.lyResult == 0) return fmt::format(" | layout B: SKIPPED - {}", r.lyWhy);
            return fmt::format(" | layout B: {} - D1-D10, M1-M8, F1-F6, K1-K4 under PPB_BrL / PPB_BrR at the map's rest (identity turn), the nipples shared | D4's rest under "
                               "its anchor: L ({:.4f} {:.4f} {:.4f}) R ({:.4f} {:.4f} {:.4f})",
                               r.lyResult == 2 ? fmt::format("WRITTEN: {} nodes added", r.lyAdded) : std::string("DRY RUN: would add 56 nodes"), r.lyRest0[0][0], r.lyRest0[0][1],
                               r.lyRest0[0][2], r.lyRest0[1][0], r.lyRest0[1][1], r.lyRest0[1][2]);
        }

        std::string ButtLoadText(const Rec& r) {
            if (!r.btOn) return std::string();
            if (!r.btBase) return fmt::format(" | butt: NOT appended - {} (the breast's 50 alone)", r.btWhy);
            const auto& b = r.bst;
            std::string sh[2];
            for (int k = 0; k < M::kButtBones; ++k) sh[g_bmap.bones[k].side] += fmt::format("{}{} {:.2f}", sh[g_bmap.bones[k].side].empty() ? "" : " ", g_bmap.bones[k].name + 8, b.follow[k]);
            return fmt::format(" | butt: bones {} -> {} (ids {} .. {}) | candidates {}, looked up {} | weighted R {} / L {} pts, share mean {:.3f} >=0.5 {} max {:.3f} | PPB "
                               "bones per point 1:{} 2:{} 3:{} 4:{} (wanting 5+ before the cap {}) | own merged (<{:.2f}) {} max {:.4f} | own dropped {} max {:.4f} | pattern "
                               "loss mean {:.2f} % p95 {:.2f} % (visible mean {:.4f} p95 {:.4f}) | NPC Butt on skin {} | other side {} | thigh changed max {:.4f} | outside the "
                               "map {} | UV gap median {:.2f} p95 {:.2f} u | half-sum max err {:.1e} | EDITED {} pts | patch centres {}/38 | sample set {} pts, checksum "
                               "{:016X} | follow shares R [{}] L [{}]",
                               r.btBase, r.btBase + M::kButtBones, r.btBase, r.btBase + M::kButtBones - 1, b.cand, b.looked, b.ptsSide[1], b.ptsSide[0], b.shareMean,
                               b.shareGe05, b.shareMax, b.per[1], b.per[2], b.per[3], b.per[4], b.want5, g_bmap.mergeEps, b.merged, b.mergedMax, b.dropped, b.droppedMax,
                               100.0 * b.lossMean, 100.0 * b.lossP95, b.visMean, b.visP95, b.buttLeft, b.otherSide, b.thighMax, b.outside, b.gapMed, b.gapP95,
                               b.halfSumErrMax, b.edited, r.btPatchOk, r.btSampleN, r.btSampleSum, sh[1], sh[0]) +

                   (b.rule != 3 ? std::string()
                                : fmt::format(" | map v4 (combine 3): the anus side - {} points carry her anus bones, {} of them PPB-weighted (share mean {:.3f}) | pelvis handed "
                                              "over {} | no slot {} | kept anus / genital halves changed {} (0 = kept exactly)",
                                              b.anusPts, b.anusPpb, b.anusShareMean, b.handOver, b.noSlot, b.keptChanged)) +

                   (!g_bmap.v5 ? std::string()
                               : fmt::format(" | map v5 (his refit): anchors by UV on her mesh {} / {} (UV gap max {:.5f}), top / hip zone points {} / {}", r.btAncN,
                                             r.btAncOf, r.btAncGapMax, r.btZoneN, r.btZoneOf));
        }

        std::string AllText(const Rec& r) {
            if (!r.allOn) return std::string();
            std::string t = fmt::format(" | B81 clock: read at {:.3f} s (QPC since PPB's Install), compute {:.2f} ms, write {:.2f} ms",
                                        g_qpf > 0 ? static_cast<double>(r.qpc - g_qpc0) / static_cast<double>(g_qpf) : 0.0, r.msCompute, r.msWrite);
            if (r.groupsOn) {
                std::string b, af;
                for (int p = 0; p < r.groups && p < kGroupsSaid; ++p) {
                    b += fmt::format("{}{}", p ? " " : "", r.gBefore[p]);
                    af += fmt::format("{}{}", p ? " " : "", r.gAfter[p]);
                }
                if (r.groups > kGroupsSaid) { b += " ..."; af += " ..."; }
                t += fmt::format(" | EVERY GROUP (sbOwnSkinAll 2): groups {}, lists [{}] -> [{}], border points in 2+ groups {} | slots: Soft_* named {} (still weighted: {} "
                                 "bone(s) on {} pt(s)), re-used {} (their slot, our bone), appended {}, bones {} -> {} | follow source: {} ({} offsets) | CPU copies written {} | "
                                 "vertex buffer swapped into {} group(s)",
                                 r.groups, b, af, r.gShared, r.slSoft, r.slLeftBones, r.slLeftPts, r.slReused, r.slAppended, r.nb, r.slTotal,
                                 r.gt ? "her chain Breast01-03 (her GT skin names none of it: her skeleton's own, by PPB's compiled binds)" : "her chain Breast01-03", r.followOk, r.rawCopies, r.vbSwapped);
            }
            if (r.pelButt)
                t += " | PLAIN CBBE's BUTT: the PPB share from her pelvis alone, the 3BA reference's NPC Butt bind + follow shares (compiled)";
            return t;
        }

        std::string LipSkelText(const Rec& r) {
            if (!r.lpSkOn) return std::string();
            if (r.lpSkResult == 0) return fmt::format(" | OWNLIPS SKELETON: SKIPPED - {}", r.lpSkWhy);
            return fmt::format(" | OWNLIPS SKELETON: {} - PPB_LipU1-6 / PPB_LipD1-6 under NPC Head [Head] (identity, scale 1) at his lip capsules' tips | U1's rest ({:.4f} {:.4f} {:.4f})",
                               r.lpSkResult == 2 ? (r.lpSkAdded > LM::kLipBones ? fmt::format("WRITTEN: {}/{} nodes added (+ the cheek bones PPB_LipCL / PPB_LipCR at her mouth corners, "
                                                                                              "B95 lane L)", r.lpSkAdded, LM::kLipBones + LM::kCheekBones)
                                                                                : fmt::format("WRITTEN: {}/12 nodes added", r.lpSkAdded))
                                                 : std::string(LM::g_lipCheek ? "DRY RUN: would add 14 nodes (the 12 + the 2 cheek bones)" : "DRY RUN: would add 12 nodes"),
                               r.lpSkRest0[0],
                               r.lpSkRest0[1], r.lpSkRest0[2]);
        }

        void LipLoadLine(const Rec& r, const char* a_where) {
            if (r.result == 0) {
                logger::info("OWNLIPS SKIP '{}' (#{}, {} {}){}: {} | shapes seen {}, candidates {}", r.path, r.seq, a_where, r.tid,
                             r.shape[0] ? fmt::format(" shape '{}'", r.shape) : std::string(), r.why, r.shapes, r.lpCand);
                return;
            }
            const auto& s = r.lps;
            std::string b, af, per;
            for (int p = 0; p < r.groups && p < kGroupsSaid; ++p) {
                b += fmt::format("{}{}", p ? " " : "", r.gBefore[p]);
                af += fmt::format("{}{}", p ? " " : "", r.gAfter[p]);
            }
            for (int k = 0; k < LM::kLipBones; ++k) per += fmt::format("{}{} {}", k ? " " : "", LM::Tables::kName[k] + 7, s.perBone[k]);
            logger::info("OWNLIPS LOAD '{}' (#{}) on thread {} ({}) | shape '{}' (type {}) {} pts = table {} (every lip point's UV halves bit for bit), stride {}, skin @+{}, UV @+{} "
                         "(desc 0x{:016X}) | NPC Head = bone {} | bones {} -> {} | groups {}: lists [{}] -> [{}], border points in 2+ groups {} | lip points {}: EDITED {}, no "
                         "head weight {}, with other bones {} | bones per point 1:{} 2:{} 3:{} 4:{} (max {}) | dropped under 1/2048 {}, grid err max {:.1e}, her old |sum-1| "
                         "max {:.1e} | share mean {:.3f} max {:.3f} | per bone [{}] | halves not adding to exactly 1: {} | GPU at load: {} | {} in {:.2f} ms (compute {:.2f}) | "
                         "block checksum {:016X} -> {:016X}{}",
                         r.path, r.seq, r.tid, a_where, r.shape, r.lpType, r.n, r.lpTopo, r.stride, r.skinOff, r.uvOff, r.desc, r.lpHead, r.nb, r.nbNew, r.groups, b, af,
                         r.gShared, s.pts, s.edited, s.noHead, s.withOthers, s.per[1], s.per[2], s.per[3], s.per[4], s.maxInfl, s.droppedTiny, s.gridErrMax,
                         s.oldSumErrMax, s.shareMean, s.shareMax, per, s.sumNot1, r.vbMade ? fmt::format("made: ByteWidth {}, holders {}", r.vbWidth, r.rcVb) : std::string("not made yet"),
                         r.result == 2 ? fmt::format("WRITTEN: {} nodes under the file's NPC Head, bone arrays {} -> {}, CPU copies {}, a NEW vertex buffer 0x{:X} for 0x{:X} "
                                                     "in {} group(s); old arrays kept ({} B)",
                                                     LM::kLipBones + r.lpCheek, r.nb, r.nbNew, r.rawCopies, reinterpret_cast<std::uintptr_t>(r.vbNew),
                                                     reinterpret_cast<std::uintptr_t>(r.vbOld), r.vbSwapped, r.leak)
                                       : std::string("DRY RUN: nothing written"),
                         r.ms, r.msCompute, r.sumBefore, r.sumAfter,
                         (LM::g_lipCheek
                             ? fmt::format(" | THE CHEEK BONES (B95 lane L): {} | the list {} point(s): split {} (U = D {}), U or D without a unit on her grid {} | per side -x {} / +x {} "
                                           "point(s), the cheek bones' units {} / {} (of 2048 each point) | bones on a split point at most {} (2:{} 3:{} 4:{})",
                                           r.lpCheek ? "PPB_LipCL / PPB_LipCR appended after the 12"
                                                     : (r.lpCheekList ? "NOT appended (80 bones passed and Bone Limit Extender not loaded): the 12 only"
                                                                      : "none for this topology: the 12 only (B94)"),
                                           r.lcs.pts, r.lcs.split, r.lcs.equal, r.lcs.notBoth, r.lcs.perSide[0], r.lcs.perSide[1], r.lcs.units[0], r.lcs.units[1],
                                           r.lcs.maxInfl, r.lcs.per[2], r.lcs.per[3], r.lcs.per[4])
                             : std::string()) +
                             (r.lpLe == 1 ? fmt::format(" | an old LE file: its {} shape(s) turned by the game's own code first (lipHeadLe 1)", r.lpLeN) : std::string()));
            if (r.lpRepeat || r.lpMesh)
                logger::info("OWNLIPS HEAD '{}' (#{}): B113 refused it -{}{}", r.path, r.seq,
                             r.lpRepeat ? fmt::format(" its bone lists are filled up ({} entr{} name a bone the list holds already: read past, lipHeadPad 1)", r.lpRepeat, r.lpRepeat == 1 ? "y" : "ies")
                                        : std::string(),
                             r.lpMesh ? fmt::format(" {} lip point(s) carry an older texture layout (at most {:.4f} off), but its triangles are the table's mesh (lipHeadUv 1)", r.lpUvBad, r.lpUvMax)
                                      : std::string());
            if (r.result == 2)
                logger::info("OWNLIPS WEIGHTS '{}' (#{}) shape '{}': {} rows written, max |sum-1| halves {:.2e} / f32 {:.2e} (the 1/2048 grid: exactly 1 - a CPU skinner (HIGGS) "
                             "reads her head too)",
                             r.path, r.seq, r.shape, r.wn.rows, r.wn.before, r.wn.after);
        }

        void OrfLine(const Rec& r, const char* a_where) {
            if (r.kind == kSkel) {
                logger::info("OWNSKIN ORIFICE SKELETON '{}' (#{}, {} {}): {} - {} opening bones under NPC Pelvis [Pelv] (identity, scale 1) at his pass-16 tips{} | PPB_VgL1's rest ({:.4f} "
                             "{:.4f} {:.4f})",
                             r.path, r.seq, a_where, r.tid,
                             r.orSkResult == 2 ? fmt::format("WRITTEN: {} nodes added", r.orSkAdded) : r.orSkResult == 1 ? fmt::format("DRY RUN: would add {} nodes", g_omap.nBones)
                                                                                                    : fmt::format("SKIPPED - {}", r.orSkWhy),
                             g_omap.nBones, g_omap.nBones == PpbPelvis::Rule::kBodies ? " + his inner ring's (B107: PelvisRule's table)" : "",
                             r.orSkRest0[0], r.orSkRest0[1], r.orSkRest0[2]);
                return;
            }
            std::string per;
            for (int k = 0; k < POS::kOuter; ++k) per += fmt::format("{}{} {}", per.empty() ? "" : ", ", g_omap.bone[g_omap.outer[k]], r.orPer[k]);

            bool orfMine = false;
            for (const auto& V : g_omap.var) orfMine = orfMine || (static_cast<int>(V.n) == r.n && static_cast<int>(V.nbShape) == r.nb);
            const std::string orfMsg = fmt::format("OWNSKIN ORIFICE '{}' (#{}) shape '{}': {} | the map's topology '{}' ({} rows: {} written, {} not hers, {} already edited by the breast / butt{}) | PPB's 17 "
                         "outer bones from whole-mesh number {} (pre-remap) | list after {} (proven up to {}) | points per bone: {}",
                         r.path, r.seq, r.shape,
                         r.orResult == 2 ? std::string("WRITTEN") : r.orResult == 1 ? (r.result == 2 ? std::string("COMPUTED (the file's write did not finish)") : std::string("DRY RUN (sbOwnSkin 1)"))
                                                                                    : fmt::format("NOT WRITTEN - {}", r.orWhy[0] ? r.orWhy : r.why),
                         r.orTag[0] ? r.orTag : "-", r.orRows, r.orWritten, r.orMismatch, r.orEditedBefore, r.orFirstBad >= 0 ? fmt::format(", first at point {}", r.orFirstBad) : std::string(),
                         r.orBase, r.orListAfter, kPartitionProven, per);
            if (r.orResult == 0 && orfMine) logger::warn("{}", orfMsg);
            else logger::info("{}", orfMsg);
            if (r.orClose)
                logger::info("OWNSKIN ORIFICE ROUNDING '{}' (#{}): {} of her opening points carry a weight at most {} last-digit step(s) off the map's (another program rounded her file): taken as hers "
                             "(orfSkinTol 1, up to {}) and written with the map's own numbers - B113 refused her openings for it",
                             r.path, r.seq, r.orClose, r.orCloseMax, POS::kTolSteps);

            for (int t = 0; r.tbOn && t < r.tbN && t < 4; ++t) {
                const auto& o = r.tb[t];
                std::string tp;
                for (int k = 0; k < POS::kBones; ++k)
                    if (o.per[k]) tp += fmt::format("{}{} {}", tp.empty() ? "" : ", ", g_omap.bone[k], o.per[k]);
                if (o.result >= 1)
                    logger::info("OWNSKIN ORIFICE TUBE '{}' (#{}) shape '{}' ({}): {} | rows {}: {} written, {} mismatch | welded pairs {} (lip edge {}, sewn {}, inside one piece {}) {} | bones {} -> {} "
                                 "(PPB's {}: {} made here, {} the skin's own nodes) | groups {}, list after {} (proven up to {}) | points per bone: {} | {:.2f} ms",
                                 r.path, r.seq, o.shape, o.kind, o.result == 2 ? "WRITTEN" : "DRY RUN (sbOwnSkin 1 - the seam is checked when written)", o.rows, o.written, o.mismatch,
                                 o.edge + o.sewn + o.inner, o.edge, o.sewn, o.inner, o.result == 2 ? "IDENTICAL" : "not checked", o.nbBefore, o.nbAfter, o.np, o.made, o.reused, o.groups,
                                 o.listAfter, kPartitionProven, tp.empty() ? std::string("-") : tp, o.ms);
                else if (r.orResult == 2)
                    logger::warn("OWNSKIN ORIFICE TUBE '{}' (#{}) shape '{}'{}: NOT WRITTEN - {} | her SKIN's opening rows ARE written (his answer 4: the skin stays) - THE SEAM WILL SPLIT "
                                 "at that opening's edge, its inner mesh stays on her own bones | rows {}: {} mismatch{} | {:.2f} ms",
                                 r.path, r.seq, o.shape, o.kind[0] ? fmt::format(" ({})", o.kind) : std::string(), o.why, o.rows, o.mismatch,
                                 o.firstBad >= 0 ? fmt::format(" (first at point {})", o.firstBad) : std::string(), o.ms);
                else
                    logger::info("OWNSKIN ORIFICE TUBE '{}' (#{}) shape '{}': NOT WRITTEN - {}", r.path, r.seq, o.shape, o.why);
            }
        }

        bool SaidOnce(const Rec& r) {
            static std::unordered_set<std::string> s_said;
            return !s_said.insert(fmt::format("{} {}", r.kind, r.path)).second;
        }
        void GtNodeLine(const Rec& r, const char* a_where) {
            if (SaidOnce(r)) return;
            if (r.result != 2) {
                logger::warn("OWNSKIN GT BONES '{}' (#{}, {} {}): none added: {}", r.path, r.seq, a_where, r.tid, r.why);
                return;
            }
            logger::info("OWNSKIN GT BONES '{}' (#{}, {} {}): {} added from your own GT skeleton ({}){}{} | {:.2f} ms", r.path, r.seq, a_where, r.tid, r.gbAdded,
                         r.gbBreast ? "its breast bones too" : "none of its breast bones", r.gbThere ? fmt::format(" | {} stood there already", r.gbThere) : std::string(),
                         r.gbLost ? fmt::format(" | {} not: this skeleton does not have the bone they hang under", r.gbLost) : std::string(), r.ms);
        }
        void GtPieceLine(const Rec& r, const char* a_where) {
            if (r.gpWhole) {
                if (!SaidOnce(r))
                    logger::info("OWNSKIN GT PIECE '{}' (#{}, {} {}): LEFT AS IT IS: only women on another mod's skeleton wear this body, PPB gives them no breast - GT's bones and physics stay", r.path, r.seq,
                                 a_where, r.tid);
                return;
            }
            std::string t = fmt::format("OWNSKIN GT PIECE '{}' (#{}, {} {}{}): {}", r.path, r.seq, a_where, r.tid, r.stored ? ", a copy the game held already" : "",
                                        r.gpShapes ? fmt::format("{} of its skinned shapes named GT's breast bones", r.gpShapes)
                                                   : r.gpLeft ? std::string("not looked through") : std::string("no skin of it named GT's breast bones, its tree did"));
            if (r.gpDrawn)
                t += fmt::format(" | {} DRAWN on PPB's own breast bones now ('{}'{}): {} entr{} re-pointed{}, {} PPB node(s) made; weights and points as they were; the binds PPB's rest within {:.4f} u{}", r.gpDrawn,
                                 r.shape, r.gpDrawn > 1 ? " first" : "", r.gpTwins, r.gpTwins == 1 ? "y" : "ies", r.gpRoots ? fmt::format(" + {} strand root(s) without a point", r.gpRoots) : std::string(),
                                 r.gpMade, r.gpGap, r.gpBinds ? fmt::format(" - {} written as PPB's rest (over {:.2f} u off: the shape at rest stays as made)", r.gpBinds, GtPieces::kBindGapU) : std::string());
            if (r.gpHidden) t += fmt::format(" | {} HIDDEN (a collision surface, never drawn) on NPC Spine2 now ({} entries): FSMP simulates no breast of GT's with it", r.gpHidden, r.gpSpine);
            if (r.gpLeft) t += fmt::format(" | {} LEFT AS IT IS{}: {}", r.gpLeft, r.gpLeft1[0] ? fmt::format(" ('{}'{})", r.gpLeft1, r.gpLeft > 1 ? " first" : "") : std::string(), r.why);
            t += fmt::format(" | GT's Soft_* nodes: {} taken out of the file's tree, {} still in it{} | {:.2f} ms", r.gpOut, r.gpStay,
                             r.gpStay == 0 ? "" : r.gpLeft ? " (a skin names them)" : r.gpAnim ? " (an animated file: its animation may hold them; no skin hangs on them)" : "", r.ms);
            if (r.gpLeft) logger::warn("{}", t);
            else logger::info("{}", t);
        }
        void DrainQueue() {
            if (g_qPending.load(std::memory_order_relaxed) == 0) return;
            int n = 0;
            ::AcquireSRWLockExclusive(&g_qLock);
            for (; n < g_qCount; ++n) g_drain[n] = g_q[(g_qHead + n) % kRing];
            g_qHead  = (g_qHead + g_qCount) % kRing;
            g_qCount = 0;
            g_qPending.store(0, std::memory_order_relaxed);
            ::ReleaseSRWLockExclusive(&g_qLock);
            for (int i = 0; i < n; ++i) {
                const Rec&  r     = g_drain[i];
                const char* where = r.onMain ? "the MAIN thread" : "a loader thread";
                if (r.kind == kPiece) { GtPieceLine(r, where); continue; }
                if (r.kind == kGtNode) { GtNodeLine(r, where); continue; }
                if (r.orOn && r.kind != kHead) OrfLine(r, where);
                if (r.kind == kHead) {
                    LipLoadLine(r, where);
                    g_fileWord[M::NormPath(r.path)] = FileWord{ r.result == 2, r.why, {}, {} };
                    ++g_wordGen;
                    continue;
                }
                if (r.kind == kSkel) {
                    if (r.result == 0) {
                        logger::info("OWNSKIN SKELETON SKIP '{}' (#{}, {} {}): {}{}", r.path, r.seq, where, r.tid, r.why, ButtSkelText(r) + LayoutSkelText(r) + AllText(r) + LipSkelText(r));
                        continue;
                    }
                    logger::info("OWNSKIN SKELETON '{}' (#{}, {} {}): {} - PPB_BrL / PPB_BrR under NPC L / R PreBreast (identity) + {} bones each at PPB's own rests ({} of 50 from "
                                 "its compiled table; no bone of GT Softbody's is asked for) | nipple bones' rest under their anchor: L ({:.4f} {:.4f} {:.4f}) R ({:.4f} "
                                 "{:.4f} {:.4f}) | flags copied from NPC PreBreast (0x{:X}){}",
                                 r.path, r.seq, where, r.tid, r.result == 2 ? fmt::format("WRITTEN: {} nodes added", r.skAdded) : std::string("DRY RUN: would add 52 nodes"),
                                 M::kBones / 2, r.skRests, r.skN[0][0], r.skN[0][1], r.skN[0][2], r.skN[1][0], r.skN[1][1], r.skN[1][2], r.skFlags,
                                 ButtSkelText(r) + LayoutSkelText(r) + AllText(r) + LipSkelText(r));
                    continue;
                }
                if (r.allOn) {
                    g_fileWord[M::NormPath(r.path)] = FileWord{ r.result == 2, r.result == 1 ? "a dry run (sbOwnSkin 1)" : r.why, r.btBase > 0 ? std::string() : std::string(r.btWhy), r.orResult == 2 ? std::string() : std::string(r.orWhy) };
                    ++g_wordGen;
                    if (r.famOn)
                        logger::info("OWNSKIN FAMILY '{}' shape '{}' {} pts / {} bones / {} group(s) | UV on a reference vertex {}/{} ({:.1f} %) | outside {} | no PPB owner {} | "
                                     "-> {}",
                                     r.path, r.shape, r.n, r.nb, r.nparts, r.lst.corner, r.lst.looked, r.lst.looked ? 100.0 * r.lst.corner / r.lst.looked : 0.0, r.lst.outside,
                                     r.lst.noPhi, r.famOk ? std::string("WRITE") : fmt::format("SKIP {}", r.famWhy));
                    if (r.famOn && r.lst.crossed)
                        logger::info("OWNSKIN MIDDLE LINE '{}': {} breast point(s) stand past her middle line (at most {:.2f} u): each took the breast its UV samples (sbSideByUv 1) - B113 refused her "
                                     "whole body for it", r.path, r.lst.crossed, r.lst.crossMax);
                }
                if (r.result == 0) {
                    logger::info("OWNSKIN SKIP '{}' (#{}, {} {}){}: {}{}", r.path, r.seq, where, r.tid, r.shape[0] ? fmt::format(" shape '{}'", r.shape) : std::string(), r.why,
                                 AllText(r));
                    continue;
                }
                if (r.result == 2 && r.wn.rows > 0)
                    logger::info("OWNSKIN WEIGHTS '{}' (#{}) shape '{}': weights normalised: {} points, max |sum-1| before {:.2e} after {:.2e} (the f32 copy CPU "
                                 "skinners read - HIGGS skins in world units: |sum-1| x her distance from the world origin; before = the halves as written, which a copy "
                                 "of them unchanged (B81's) would hold)",
                                 r.path, r.seq, r.shape, r.wn.rows, r.wn.before, r.wn.after);
                if (r.lyOn) {
                    const auto& L = r.lst;
                    std::string pr[5];
                    for (int k = 0; k < M::kBreastBBones; ++k) {
                        const int rg = g_lmap.bones[k].ring;
                        if (g_lmap.bones[k].side == 0) pr[rg] += fmt::format("{}{} {}", pr[rg].empty() ? "" : " ", g_lmap.bones[k].name + 8, L.perBone[k]);
                    }
                    logger::info("OWNSKIN LOAD '{}' (#{}) on thread {} ({}) | LAYOUT B (PPB's own map) | shape '{}' {} pts, stride {}, skin @+{}, UV @+{} | bones {} -> {} | "
                                 "partitions {}: lists [{}] -> [{}] (proven up to {}) | GPU at load: {} | Spine2 = bone {} | looked up {}, outside the map WITH breast "
                                 "weight {}, breast weight with NO PPB owner {}, midline seam {} | EDITED {} pts, with PPB {} (L {} / R {}), share mean {:.3f} >=0.5 {} max "
                                 "{:.3f} | PPB bones per point 1:{} 2:{} 3:{} 4:{} (wanting 5+ before the cap {}) | own merged {} dropped {} | cap loss (x share) mean "
                                 "{:.4f} p95 {:.4f} | Breast01-03 left on edited {} | other side {} | UV gap median {:.2f} p95 {:.2f} u | half-sum max err {:.1e} | per ring "
                                 "(pts > 0.004) D {} M {} F {} N {} K {} | L: D [{}] M [{}] F [{}] N [{}] K [{}] | chain bones found {}/6, follow offsets {}/58 | sample set "
                                 "{} pts, checksum {:016X} | {} in {:.2f} ms | block checksum {:016X} -> {:016X}{}",
                                 r.path, r.seq, r.tid, where, r.shape, r.n, r.stride, r.skinOff, r.uvOff, r.nb, r.nbNew, r.nparts, r.listBefore, r.listAfter, kPartitionProven,
                                 r.vbMade ? fmt::format("made: ByteWidth {}", r.vbWidth) : std::string("not made yet"), r.spine2, L.looked, L.outside, L.noPhi, L.midline,
                                 L.edited, L.ppbPts, L.ptsSide[0], L.ptsSide[1], L.shareMean, L.shareGe05, L.shareMax, L.per[1], L.per[2], L.per[3], L.per[4], L.want5,
                                 L.merged, L.dropped, L.lossMean, L.lossP95, L.breastLeft, L.otherSide, L.gapMed, L.gapP95, L.halfSumErrMax, L.perRing[0], L.perRing[1],
                                 L.perRing[2], L.perRing[3], L.perRing[4], pr[0], pr[1], pr[2], pr[3], pr[4], r.chainFound, r.followOk, r.sampleN, r.sampleSum,
                                 r.result == 2 ? fmt::format("WRITTEN: {} nodes on the file root, bone arrays {} -> {}, the partition list {} -> {}, a NEW vertex buffer 0x{:X} for "
                                                             "0x{:X}; old arrays kept ({} B)",
                                                             r.nbNew - r.nb, r.nb, r.nbNew, r.listBefore, r.listAfter, reinterpret_cast<std::uintptr_t>(r.vbNew),
                                                             reinterpret_cast<std::uintptr_t>(r.vbOld), r.leak)
                                               : std::string("DRY RUN: nothing written"),
                                 r.ms, r.sumBefore, r.sumAfter, ButtLoadText(r) + AllText(r));
                    continue;
                }
                const auto& st = r.st;
                logger::info("OWNSKIN LOAD '{}' (#{}) on thread {} ({}) | shape '{}' {} pts, stride {}, skin @+{} WHOLE-MESH, UV @+{} (desc 0x{:016X}) | bones {} -> {} | "
                             "partitions {}: lists [{}] -> [{}] (proven up to {}) | GPU at load: {} | matrices at load: numMatrices {} numRegisters {} allocatedSize {} "
                             "boneMatrices {} | refcounts: skin data {} skin instance {} partition {} vertex buffer {} | skin data's own partition 0x{:X} (the instance's 0x{:X}) | "
                             "rootParentToSkin t ({:.4f} {:.4f} {:.4f}) s {:.4f} rot off {:.1e} | Spine2 = bone {} | UV box {} pts, fallback {} | weighted: GT region {} pts "
                             "(share 1.0: {}), L {} R {}, chain residue moved {} pts (max {:.4f}) | wanting a 5th {}, 4-cap loss mean {:.3f} % p95 {:.3f} % max {:.3f} % | "
                             "half-sum max err {:.1e} | EDITED {} pts ({} with a PPB bone) | chain bones found {}/6, follow offsets {}/50 | sample set {} pts, checksum {:016X} | "
                             "{} in {:.2f} ms | block checksum {:016X} -> {:016X}{}",
                             r.path, r.seq, r.tid, where, r.shape, r.n, r.stride, r.skinOff, r.uvOff, r.desc, r.nb, r.nbNew, r.nparts, r.listBefore, r.listAfter,
                             kPartitionProven,
                             r.vbMade ? fmt::format("made: Usage {} CPUAccess 0x{:X} ByteWidth {} (device of the buffer 0x{:X}, the renderer's 0x{:X})", r.vbUsage, r.vbCpu,
                                                    r.vbWidth, reinterpret_cast<std::uintptr_t>(r.devOld), reinterpret_cast<std::uintptr_t>(r.devFwd))
                                      : std::string("not made yet"),
                             r.numM, r.numR, r.alloc, r.bmNull ? "null" : "SET", r.rcSd, r.rcSi, r.rcSp, r.rcVb, reinterpret_cast<std::uintptr_t>(r.sdPart),
                             reinterpret_cast<std::uintptr_t>(r.sp), r.rootT[0], r.rootT[1], r.rootT[2], r.rootS, r.rootRotOff, r.spine2, st.box, st.fallback, st.gtPts,
                             st.share1, st.softL, st.softR, st.step4, st.step4ChainMax, st.want5, 100.0 * st.lostMean, 100.0 * st.lostP95, 100.0 * st.lostMax,
                             st.halfSumErrMax, st.edited, st.ppbPts, r.chainFound, r.followOk, r.sampleN, r.sampleSum,
                             r.result == 2 ? fmt::format("WRITTEN: {} nodes on the file root, bone arrays {} -> {}, the partition list {} -> {}, a NEW vertex buffer 0x{:X} for "
                                                         "0x{:X}; old arrays kept ({} B)",
                                                         r.nbNew - r.nb, r.nb, r.nbNew, r.listBefore, r.listAfter, reinterpret_cast<std::uintptr_t>(r.vbNew),
                                                         reinterpret_cast<std::uintptr_t>(r.vbOld), r.leak)
                                           : std::string("DRY RUN: nothing written"),
                             r.ms, r.sumBefore, r.sumAfter, ButtLoadText(r));
            }
        }

        struct Woman {
            const void*                   root{ nullptr };
            RE::NiPointer<RE::NiAVObject> rootHold;
            const void*                   geo{ nullptr };
            RE::NiSkinInstance*           si{ nullptr };
            const void*                   sp{ nullptr };
            const void*                   raw{ nullptr };
            int                           file{ -1 };
            std::uint64_t                 pass{ 0 };
            bool                          drawn{ false };
            int                           follow{ -1 };
            bool                          nodesOk{ false };
            std::string                   nodesWhy;
            RE::NiPointer<RE::NiNode>     pre[2], anchor[2];
            RE::NiPointer<RE::NiAVObject> twin[M::kBones], chain[2][3];
            RE::NiPointer<RE::NiAVObject> lay[kBrMax];
            bool                          layOk{ false };

            RE::NiPointer<RE::NiNode>     btPre[2], btAnchor[2];
            RE::NiPointer<RE::NiAVObject> btBone[M::kButtBones], btButt[2];
            bool                          btOk[2]{};
            std::string                   btWhy[2];
            int                           btFollow[2]{ -1, -1 };

            RE::NiPointer<RE::NiAVObject> geoHold;
            int                           layRes{ 0 }, riding{ 0 }, btRes{ 0 }, rideBt{ 0 };
            std::vector<std::uint8_t>     lastDonor;

            RE::NiPointer<RE::NiAVObject> piece[BreastRest::kBones];
            int                           pieceN{ 0 };
        };
        std::unordered_map<RE::FormID, Woman> g_w;
        std::unordered_map<RE::FormID, Woman> g_pw;
        std::chrono::steady_clock::time_point g_lastPass{};
        std::uint64_t                         g_pass = 0;
        std::unordered_set<const void*>       g_g15Said;

        bool ClassicPiece(const char* a_last) { return g_layout && BreastRest::IndexOf(a_last) >= 0; }

        bool AdultWoman(RE::Actor* a_a) {
            if (!a_a || a_a->IsPlayerRef() || a_a->IsDisabled()) return false;
            auto* npc = a_a->GetActorBase();
            if (!npc || !npc->IsFemale()) return false;
            return !PpbApi::IsExcludedActor(a_a) && Restraint::Covers(a_a) && !GrabDiag::IsWerewolfActor(a_a);
        }
        const FileRec* FileAt(int a_i) {
            const FileRec* r = nullptr;
            ::AcquireSRWLockShared(&g_fLock);
            if (a_i >= 0 && static_cast<std::size_t>(a_i) < g_files.size()) r = g_files[static_cast<std::size_t>(a_i)].get();
            ::ReleaseSRWLockShared(&g_fLock);
            return r;
        }

        std::unordered_set<const void*> g_lookAlikeSaid;
        int FileOf(const RE::NiSkinInstance* a_si, FileRec* a_copy) {
            const RE::NiSkinData* sd = a_si ? a_si->skinData.get() : nullptr;
            if (!sd) return -1;
            ::AcquireSRWLockShared(&g_fLock);
            const int idx = FileFindSd(sd);
            ::ReleaseSRWLockShared(&g_fLock);
            const FileRec* fr = idx >= 0 ? FileAt(idx) : nullptr;
            if (!fr || !fr->used) return -1;
            const int             nn   = static_cast<int>(sd->bones);
            const RE::NiAVObject* last = (nn > 0 && a_si->bones) ? a_si->bones[nn - 1] : nullptr;
            const char*           lnm  = last ? PpbDecal::SafeNodeName(last) : nullptr;
            const std::uint8_t*   raw  = nullptr;
            if (auto* sp = a_si->skinPartition.get(); sp && sp->numPartitions > 0 && sp->partitions[0].buffData)
                raw = static_cast<const std::uint8_t*>(sp->partitions[0].buffData->rawVertexData);
            const bool rawOk = raw && ExtentReadable(raw, static_cast<std::size_t>(fr->n) * fr->stride);
            if (!ContentMatch(*fr, nn, lnm, raw, rawOk)) {
                ++g_fLookAlike;
                if (g_lookAlikeSaid.insert(sd).second)
                    logger::warn("OWNSKIN FILES: skin data 0x{:X} stands at an address PPB patched for '{}' but does NOT hold that content (bones {} for {}, last bone '{}', its "
                                 "CPU copy {}) - an address re-used by another model, or a wiped skin: not followed (said once per skin data)",
                                 reinterpret_cast<std::uintptr_t>(sd), fr->path, nn, Total(*fr), lnm ? lnm : "?",
                                 rawOk ? "readable, a sample's skin record differs" : "not readable");
                return -1;
            }
            if (a_copy) {

                ::AcquireSRWLockShared(&g_fLock);
                *a_copy = *fr;
                ::ReleaseSRWLockShared(&g_fLock);
            }
            return idx;
        }
        template <class F>
        void Walk3D(RE::NiAVObject* a_o, int a_depth, F&& a_fn) {
            if (!a_o || a_depth > 64) return;
            if (PpbDecal::SkipDecal(a_o, 0, "own skin scan")) return;
            a_fn(a_o);
            if (auto* nd = a_o->AsNode())
                for (auto& c : nd->GetChildren())
                    if (c) Walk3D(c.get(), a_depth + 1, a_fn);
        }

        void Retire(Woman& w) {
            FrameLanes::HeldTree t;
            t.root = std::move(w.rootHold);
            for (auto& p : w.pre) t.Take(p);
            for (auto& p : w.anchor) t.Take(p);
            for (auto& p : w.twin) t.Take(p);
            for (auto& s : w.chain) for (auto& p : s) t.Take(p);
            for (auto& p : w.lay) t.Take(p);
            for (auto& p : w.btPre) t.Take(p);
            for (auto& p : w.btAnchor) t.Take(p);
            for (auto& p : w.btBone) t.Take(p);
            for (auto& p : w.btButt) t.Take(p);
            for (auto& p : w.piece) t.Take(p);
            t.Take(w.geoHold);
            if (!t.Empty() && FrameLanes::HeldListOn()) FrameLanes::DeferRelease(std::move(t));
            w.nodesOk = false;
            w.layOk   = false;
            w.btOk[0] = w.btOk[1] = false;
        }
        void Resolve(Woman& w, RE::NiAVObject* a_root) {
            w.nodesOk = false;
            Walk3D(a_root, 0, [&](RE::NiAVObject* o) {
                const char* nm = PpbDecal::SafeNodeName(o);
                if (!nm) return;
                for (int s = 0; s < 2; ++s) {
                    if (!w.pre[s] && NameIs(nm, kPre[s])) w.pre[s].reset(o->AsNode());
                    if (!w.anchor[s] && NameIs(nm, kAnchor[s])) w.anchor[s].reset(o->AsNode());
                    for (int c = 0; c < 3; ++c)
                        if (!w.chain[s][c] && NameIs(nm, kChainNames[s][c])) w.chain[s][c].reset(o);
                }
                if (std::strncmp(nm, "PPB_Br", 6) == 0)
                    for (int k = 0; k < M::kBones; ++k)
                        if (!w.twin[k] && std::strcmp(nm, g_map.bones[k].ppb) == 0) w.twin[k].reset(o);
                if (g_layout && std::strncmp(nm, "PPB_Br", 6) == 0)
                    for (int k = 0; k < M::kBreastBBones; ++k)
                        if (!w.lay[k] && std::strcmp(nm, g_lmap.bones[k].name) == 0) w.lay[k].reset(o);
                if (g_butt) {
                    for (int s = 0; s < 2; ++s) {
                        if (!w.btPre[s] && NameIs(nm, kPreButt[s])) w.btPre[s].reset(o->AsNode());
                        if (!w.btAnchor[s] && NameIs(nm, kAnchorB[s])) w.btAnchor[s].reset(o->AsNode());
                        if (!w.btButt[s] && NameIs(nm, kButtBone[s])) w.btButt[s].reset(o);
                    }
                    if (std::strncmp(nm, "PPB_Bt", 6) == 0)
                        for (int k = 0; k < M::kButtBones; ++k)
                            if (!w.btBone[k] && std::strcmp(nm, g_bmap.bones[k].name) == 0) w.btBone[k].reset(o);
                }
            });
            if (g_butt)
                for (int s = 0; s < 2; ++s) {
                    w.btOk[s] = false;
                    if (!w.btPre[s] || !w.btAnchor[s] || !w.btButt[s]) { w.btWhy[s] = fmt::format("no '{}' / '{}' / '{}' in her 3D", kPreButt[s], kAnchorB[s], kButtBone[s]); continue; }
                    if (w.btAnchor[s]->parent != w.btPre[s].get()) { w.btWhy[s] = fmt::format("'{}' does not hang under '{}'", kAnchorB[s], kPreButt[s]); continue; }
                    bool all = true;
                    for (int k = 0; k < M::kButtBones && all; ++k)
                        if (g_bmap.bones[k].side == s && (!w.btBone[k] || w.btBone[k]->parent != w.btAnchor[s].get())) {
                            w.btWhy[s] = fmt::format("'{}' is not a child of '{}' in her skeleton", g_bmap.bones[k].name, kAnchorB[s]);
                            all = false;
                        }
                    w.btOk[s] = all;
                    if (all) w.btWhy[s].clear();
                }
            for (int s = 0; s < 2; ++s) {
                if (!w.pre[s] || !w.anchor[s]) { w.nodesWhy = fmt::format("no '{}' / '{}' in her 3D", kPre[s], kAnchor[s]); return; }
                if (w.anchor[s]->parent != w.pre[s].get()) { w.nodesWhy = fmt::format("'{}' does not hang under '{}'", kAnchor[s], kPre[s]); return; }
            }
            for (int k = 0; k < M::kBones; ++k)
                if (!w.twin[k] || w.twin[k]->parent != w.anchor[g_map.bones[k].side].get()) {

                    if (g_layout && g_map.bones[k].ring != 3) {
                        if (w.twin[k]) {
                            FrameLanes::HeldTree t;
                            t.Take(w.twin[k]);
                            if (FrameLanes::HeldListOn()) FrameLanes::DeferRelease(std::move(t));
                        }
                        continue;
                    }
                    w.nodesWhy = fmt::format("'{}' is not a child of '{}' in her skeleton", g_map.bones[k].ppb, kAnchor[g_map.bones[k].side]);
                    return;
                }
            if (g_layout) {
                for (int k = 0; k < M::kBreastBBones; ++k)
                    if (!w.lay[k] || w.lay[k]->parent != w.anchor[g_lmap.bones[k].side].get()) {
                        w.nodesWhy = fmt::format("layout B: '{}' is not a child of '{}' in her skeleton", g_lmap.bones[k].name, kAnchor[g_lmap.bones[k].side]);
                        return;
                    }
                w.layOk = true;
            }
            w.nodesOk = true;
            w.nodesWhy.clear();
        }

        bool Skin(const RE::NiSkinInstance* a_si, const std::uint8_t* a_bd, int a_nb, const float a_pos[3], const std::uint8_t* a_rec, const RE::NiAVObject* const* a_swap,
                  int a_swapFrom, double a_out[3]) {
            a_out[0] = a_out[1] = a_out[2] = 0.0;
            const double p[3] = { a_pos[0], a_pos[1], a_pos[2] };
            for (int q = 0; q < 4; ++q) {
                std::uint16_t h;
                std::memcpy(&h, a_rec + 2 * q, 2);
                const double wv = M::HalfToDouble(h);
                if (!(wv > 0.0)) continue;
                const int b = a_rec[8 + q];
                if (b >= a_nb) return false;
                const RE::NiTransform* wt = nullptr;
                if (a_swap && b >= a_swapFrom && a_swap[b - a_swapFrom]) wt = &a_swap[b - a_swapFrom]->world;
                else if (a_si->boneWorldTransforms) wt = a_si->boneWorldTransforms[b];
                if (!wt) return false;
                double bp[3], wp[3];
                Apply(XfAt(a_bd, b), p, bp);
                Apply(XfOf(*wt), bp, wp);
                for (int i = 0; i < 3; ++i) a_out[i] += wv * wp[i];
            }
            return true;
        }
        void Check(RE::Actor* a_a, Woman& w, const FileRec& fr, const char* a_why) {
            auto*               si    = w.si;
            const RE::NiSkinData* sd  = si->skinData.get();
            const int           nb    = fr.nb;
            const int           nn    = sd ? static_cast<int>(sd->bones) : 0;
            int                 res   = 0, riding = 0, other = 0;
            std::string         miss;
            for (int k = 0; k < fr.nBr && SlotBr(fr, k) < nn; ++k) {
                const RE::NiAVObject* b = si->bones[SlotBr(fr, k)];
                const RE::NiAVObject* p = b ? b->parent : nullptr;
                const int             s = BrSide(k);
                if (p && w.anchor[s] && p == w.anchor[s].get()) ++res;
                else {
                    if (p && p == w.root) ++riding; else ++other;
                    if (miss.size() < 120) miss += fmt::format("{}{}", miss.empty() ? "" : " ", BrName(k));
                }
            }
            std::uint32_t numM = 0, numR = 0, alloc = 0;
            Rd(si, 0x3C, numM); Rd(si, 0x40, numR); Rd(si, 0x44, alloc);

            double restMax = 0.0, restSum = 0.0;
            int    restN = 0;
            const std::uint8_t* bd  = sd ? reinterpret_cast<const std::uint8_t*>(static_cast<const void*>(sd->boneData)) : nullptr;
            const std::uint8_t* raw = static_cast<const std::uint8_t*>(w.raw);
            if (bd && raw && nn == Total(fr) && ExtentReadable(bd, static_cast<std::size_t>(nn) * 0x70) &&
                ExtentReadable(raw, static_cast<std::size_t>(fr.n) * fr.stride)) {
                for (int i = 0; i < fr.nSample; i += 4) {
                    float pos[3];
                    std::memcpy(pos, raw + static_cast<std::size_t>(fr.sample[i]) * fr.stride, 12);
                    double a[3], b[3];
                    if (Skin(si, bd, nn, pos, fr.newRec[i], nullptr, 0, a) && Skin(si, bd, nn, pos, fr.oldRec[i], nullptr, 0, b)) {
                        const double d = std::sqrt((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]));
                        restMax = (std::max)(restMax, d); restSum += d; ++restN;
                    }
                }
            }
            const bool rig = Softbody::RigWritesOwnSkin(a_a->GetFormID());
            int        oldTw = -1;
            if (g_layout) {
                oldTw = 0;
                for (int k = 0; k < M::kBones; ++k) oldTw += (w.twin[k] && g_map.bones[k].ring != 3) ? 1 : 0;
            }

            std::string btTxt;
            if (fr.hasButt) {
                int         bres = 0, briding = 0, bother = 0;
                std::string bmiss, rmiss;
                for (int k = 0; k < M::kButtBones && SlotBt(fr, k) < nn; ++k) {
                    const RE::NiAVObject* bn = si->bones[SlotBt(fr, k)];
                    const RE::NiAVObject* p  = bn ? bn->parent : nullptr;
                    const int             s  = g_bmap.bones[k].side;
                    if (p && w.btAnchor[s] && p == w.btAnchor[s].get()) ++bres;
                    else {
                        if (p && p == w.root) { ++briding; if (rmiss.size() < 120) rmiss += fmt::format("{}{}", rmiss.empty() ? "" : " ", g_bmap.bones[k].name); }
                        else ++bother;
                        if (bmiss.size() < 120) bmiss += fmt::format("{}{}", bmiss.empty() ? "" : " ", g_bmap.bones[k].name);
                    }
                }
                double bMax = 0.0, bSum = 0.0;
                int    bN   = 0;
                if (bd && raw && nn == Total(fr) && ExtentReadable(bd, static_cast<std::size_t>(nn) * 0x70) &&
                    ExtentReadable(raw, static_cast<std::size_t>(fr.n) * fr.stride))
                    for (int i = 0; i < fr.btNSample; i += 4) {
                        float pos[3];
                        std::memcpy(pos, raw + static_cast<std::size_t>(fr.btSample[i]) * fr.stride, 12);
                        double a[3], c[3];
                        if (Skin(si, bd, nn, pos, fr.btNewRec[i], nullptr, 0, a) && Skin(si, bd, nn, pos, fr.btOldRec[i], nullptr, 0, c)) {
                            const double d = std::sqrt((a[0] - c[0]) * (a[0] - c[0]) + (a[1] - c[1]) * (a[1] - c[1]) + (a[2] - c[2]) * (a[2] - c[2]));
                            bMax = (std::max)(bMax, d); bSum += d; ++bN;
                        }
                    }
                const bool brig = PpbButt::BuiltFor(a_a->GetFormID(), 0) || PpbButt::BuiltFor(a_a->GetFormID(), 1);
                btTxt = fmt::format(" | BUTT: bones resolved {}/38 to her skeleton's PPB_Bt* (root-riding {}{}, elsewhere {}{}) | her skeleton's butt nodes: L {} / R {} | "
                                    "rest test on {} butt pts ({}): max {:.4f} u mean {:.4f} u",
                                    bres, briding, rmiss.empty() ? std::string() : fmt::format(": {}", rmiss), bother, bmiss.empty() ? std::string() : fmt::format(" (first missing {})", bmiss.substr(0, bmiss.find(' '))),
                                    w.btOk[0] ? std::string("PPB_BtL + 19 found") : fmt::format("NOT usable - {}", w.btWhy[0]),
                                    w.btOk[1] ? std::string("PPB_BtR + 19 found") : fmt::format("NOT usable - {}", w.btWhy[1]), bN,
                                    brig ? "her Havok butt DRIVES them now: not a rest measurement" : "no butt rig on her", bMax, bN ? bSum / bN : 0.0);
                static bool s_saidNoButt = false;
                if (bres < M::kButtBones && !s_saidNoButt) {
                    s_saidNoButt = true;
                    logger::warn("OWNSKIN BUTT: {:08X} '{}' wears a skin with PPB's butt bones but her skeleton resolves {}/38 of them (first woman; root-riding {}) - those "
                                 "ride her body stiffly; her 3D was made before PPB's skeleton write, or her skeleton is not PPB's",
                                 a_a->GetFormID(), a_a->GetName(), bres, briding);
                }
            }
            if (g_layout)
                btTxt = fmt::format(" | LAYOUT B: {} of 58 resolved (the 52 of today kept: {})", res,
                                    w.layOk ? std::string("her skeleton's 58 layout-B bones found under their anchors") : fmt::format("NOT usable - {}", w.nodesWhy)) + btTxt;
            logger::info("OWNSKIN CHECK {:08X} '{}' ({}) shape '{}' (skinData 0x{:X} = patched '{}': YES, the clone shares it) | new bones resolved {}/50 to her skeleton's "
                         "PPB_Br* (root-riding {}, elsewhere {}{}) | her skeleton nodes: {} | numMatrices {} numRegisters {} allocatedSize {} | partition lists [{}] | rest "
                         "test on {} breast pts (her new skin vs her old 3BA skin, the bones as they are now - {}): max {:.4f} u mean {:.4f} u{}",
                         a_a->GetFormID(), a_a->GetName(), a_why, PpbDecal::SafeNodeName(static_cast<const RE::NiAVObject*>(w.geo)) ? PpbDecal::SafeNodeName(static_cast<const RE::NiAVObject*>(w.geo)) : "?",
                         reinterpret_cast<std::uintptr_t>(sd), fr.path, res, riding, other, miss.empty() ? std::string() : fmt::format(": {}", miss),
                         w.nodesOk ? (oldTw >= 0 ? fmt::format("PPB_BrL / PPB_BrR + the 2 nipple twins + the 58 layout-B bones found, the old A / B / C twins {} of 48 "
                                                               "(optional at sbLayout 1)", oldTw)
                                                 : std::string("PPB_BrL / PPB_BrR + 50 found"))
                                   : fmt::format("NOT usable - {}", w.nodesWhy), numM, numR, alloc,
                         [&]() {
                             std::string t;
                             const auto* sp = si->skinPartition.get();
                             for (std::uint32_t p = 0; sp && p < sp->numPartitions && p < 8; ++p) t += fmt::format("{}{}", p ? " " : "", sp->partitions[p].numBones);
                             return t;
                         }(),
                         restN, rig ? "her Havok breast DRIVES them now: not a rest measurement" : "no rig on her", restMax, restN ? restSum / restN : 0.0, btTxt);
            w.drawn = numM != 0;
        }
        void SwapCheck(RE::Actor* a_a, Woman& w, const FileRec& fr, const void* a_sp, const void* a_raw) {
            int differ = 0, read = 0;
            const auto* raw = static_cast<const std::uint8_t*>(a_raw);
            if (raw && ExtentReadable(raw, static_cast<std::size_t>(fr.n) * fr.stride))
                for (int i = 0; i < fr.nSample; ++i) {
                    ++read;
                    if (std::memcmp(raw + static_cast<std::size_t>(fr.sample[i]) * fr.stride + fr.skinOff, fr.newRec[i], 12) != 0) ++differ;
                }
            if (raw && fr.hasButt && ExtentReadable(raw, static_cast<std::size_t>(fr.n) * fr.stride))
                for (int i = 0; i < fr.btNSample; ++i) {
                    ++read;
                    if (std::memcmp(raw + static_cast<std::size_t>(fr.btSample[i]) * fr.stride + fr.skinOff, fr.btNewRec[i], 12) != 0) ++differ;
                }
            std::string lists;
            const auto* sp = w.si->skinPartition.get();
            for (std::uint32_t p = 0; sp && p < sp->numPartitions && p < 8; ++p) lists += fmt::format("{}{}", p ? " " : "", sp->partitions[p].numBones);
            logger::info("OWNSKIN SWAP {:08X} '{}': her skin partition 0x{:X} -> 0x{:X}, CPU copy 0x{:X} -> 0x{:X} (an OBody / RaceMenu re-morph or a re-attach) | lists [{}] | "
                         "sample checksum: {} (stage 1 writes nothing here)",
                         a_a->GetFormID(), a_a->GetName(), reinterpret_cast<std::uintptr_t>(w.sp), reinterpret_cast<std::uintptr_t>(a_sp),
                         reinterpret_cast<std::uintptr_t>(w.raw), reinterpret_cast<std::uintptr_t>(a_raw), lists,
                         read == 0 ? std::string("NOT READABLE") : differ == 0 ? fmt::format("kept ({}/{} equal)", read, read) : fmt::format("WIPED ({}/{} differ)", differ, read));
        }

        void FilesReceipt() {
            static std::uint64_t s_last[4]{ ~0ull, ~0ull, ~0ull, ~0ull };
            std::uint64_t        now[4]{};
            ::AcquireSRWLockShared(&g_fLock);
            now[0] = g_files.size();
            now[1] = g_fSds;
            now[2] = g_fReReads;
            ::ReleaseSRWLockShared(&g_fLock);
            now[3] = g_fLookAlike;
            if (std::memcmp(now, s_last, sizeof now) == 0 || now[1] == 0) return;
            std::memcpy(s_last, now, sizeof now);
            logger::info("OWNSKIN FILES: {} record(s) (one per path + content; no fixed count - B77 held 16), {} patched skin data(s) known, re-reads joined to their path's "
                         "record {}, look-alikes refused by content {} (a patched address holding other content: bones / last bone / samples)", now[0], now[1], now[2], now[3]);
        }
        void Pass() {
            ++g_pass;
            FilesReceipt();
            auto* pl = RE::ProcessLists::GetSingleton();
            if (!pl) return;
            for (auto& h : pl->highActorHandles) {
                auto  ap = h.get();
                auto* a  = ap.get();
                if (!AdultWoman(a)) continue;
                RE::NiAVObject* root = a->Get3D(false);
                if (!root) continue;

                RE::BSGeometry* geo = nullptr;
                int             fi  = -1;
                Walk3D(root, 0, [&](RE::NiAVObject* o) {
                    if (fi >= 0) return;
                    auto* g = o->AsGeometry();
                    if (!g || g->GetType().get() != RE::BSGeometry::Type::kTriShape) return;
                    auto* si = g->GetGeometryRuntimeData().skinInstance.get();
                    if (!si) return;
                    const void* sd = si->skinData.get();
                    const int   f  = FileOf(si, nullptr);
                    if (f >= 0) { fi = f; geo = g; return; }

                    auto* sdp = si->skinData.get();
                    if (sdp && sdp->bones > 50 && si->bones && !g_g15Said.count(sdp)) {
                        const RE::NiAVObject* last = si->bones[sdp->bones - 1];
                        const char*           nm   = last ? PpbDecal::SafeNodeName(last) : nullptr;
                        if (nm && !ClassicPiece(nm) && (std::strncmp(nm, "PPB_Br", 6) == 0 || (g_butt && std::strncmp(nm, "PPB_Bt", 6) == 0))) {
                            g_g15Said.insert(sdp);
                            logger::warn("OWNSKIN CHECK {:08X} '{}': her shape '{}' carries PPB_Br* bones but its NiSkinData 0x{:X} is NOT one PPB patched (G15: NO - the "
                                         "clone has its own) - PPB does not follow her",
                                         a->GetFormID(), a->GetName(), PpbDecal::SafeNodeName(g), reinterpret_cast<std::uintptr_t>(sdp));
                        }
                    }
                });
                const RE::FormID id = a->GetFormID();
                if (fi < 0) {
                    if (auto it0 = g_w.find(id); it0 != g_w.end()) { Retire(it0->second); g_w.erase(it0); }
                    continue;
                }
                const FileRec* fr = FileAt(fi);
                auto*          si = geo->GetGeometryRuntimeData().skinInstance.get();
                const void*    sp = si->skinPartition.get();
                const void*    raw = nullptr;
                if (auto* spp = si->skinPartition.get(); spp && spp->numPartitions > 0 && spp->partitions[0].buffData) raw = spp->partitions[0].buffData->rawVertexData;
                auto       it    = g_w.find(id);
                const bool first = it == g_w.end();
                Woman&     w     = g_w[id];
                const char* why  = nullptr;
                if (first) why = "first sight";
                else if (w.root != root) why = "a 3D REBUILD";
                else if (w.geo != geo || w.si != si) why = "a new body shape / skin instance (a re-attach)";
                if (why) {
                    Retire(w);
                    w.root = root; w.rootHold.reset(root); w.geo = geo; w.si = si; w.file = fi; w.sp = sp; w.raw = raw; w.drawn = false;
                    Resolve(w, root);
                    Check(a, w, *fr, why);
                } else {
                    if (w.sp != sp || w.raw != raw) {
                        SwapCheck(a, w, *fr, sp, raw);
                        w.sp = sp; w.raw = raw;
                    }
                    if (!w.drawn) {
                        std::uint32_t numM = 0, numR = 0, alloc = 0;
                        Rd(si, 0x3C, numM); Rd(si, 0x40, numR); Rd(si, 0x44, alloc);
                        if (numM) {
                            w.drawn = true;
                            logger::info("OWNSKIN DRAWN {:08X} '{}': after her first draw numMatrices {} numRegisters {} allocatedSize {} (expected {} / 3 / {})", id, a->GetName(),
                                         numM, numR, alloc, Total(*fr), Total(*fr) * 48);
                        }
                    }
                }
                w.pass = g_pass;
            }
            for (auto it = g_w.begin(); it != g_w.end();) {
                if (it->second.pass != g_pass) { Retire(it->second); it = g_w.erase(it); }
                else ++it;
            }
        }

        void ButtRest(Woman& w, int s) {
            if (!w.btAnchor[s]) return;
            NiOf(M::Xf{}, w.btAnchor[s]->local);
            for (int k = 0; k < M::kButtBones; ++k) {
                if (g_bmap.bones[k].side != s || !w.btBone[k]) continue;
                M::Xf x;
                for (int q = 0; q < 3; ++q) x.t[q] = g_bmap.bones[k].rest[q];
                NiOf(x, w.btBone[k]->local);
            }
            RE::NiUpdateData ud{};
            w.btAnchor[s]->UpdateDownwardPass(ud, 0);
        }
        void FollowButt(RE::Actor* a, RE::FormID id, Woman& w, bool a_on) {
            const FileRec* fr = FileAt(w.file);
            if (!fr || !fr->hasButt) return;
            for (int s = 0; s < 2; ++s) {
                if (!w.btOk[s]) continue;
                const bool rig  = PpbButt::BuiltFor(id, s == 1 ? 0 : 1);
                const int  want = (a_on && !rig) ? 1 : 0;
                if (want != w.btFollow[s]) {
                    if (w.btFollow[s] != -1 || want == 1)
                        logger::info("OWNSKIN FOLLOW {:08X} '{}': butt {} {}", id, a->GetName(), s ? "R" : "L",
                                     want ? "on (no rig: each PPB_Bt* bone follows NPC Butt's bounce in its share)"
                                          : (rig ? "off (rig built: her Havok butt drives them)" : "off (sbOwnSkinFollow 0: back to their rest)"));
                    if (w.btFollow[s] == 1 && !rig) ButtRest(w, s);
                    w.btFollow[s] = want;
                }
                if (!want || !w.btButt[s] || !w.btAnchor[s]) continue;
                const RE::NiTransform& D = w.btButt[s]->local;
                float R[9], v[3];
                for (int i = 0; i < 3; ++i)
                    for (int j = 0; j < 3; ++j) R[3 * i + j] = D.rotate.entry[i][j];
                PpbButt::Model::RotVec(R, v);
                if (!std::isfinite(v[0]) || !std::isfinite(v[1]) || !std::isfinite(v[2]) || !std::isfinite(D.scale) || !std::isfinite(D.translate.x) ||
                    !std::isfinite(D.translate.y) || !std::isfinite(D.translate.z))
                    continue;
                NiOf(M::Xf{}, w.btAnchor[s]->local);
                for (int k = 0; k < M::kButtBones; ++k) {
                    if (g_bmap.bones[k].side != s || !w.btBone[k]) continue;
                    const float sk = fr->btShare[k];
                    float       vk[3] = { v[0] * sk, v[1] * sk, v[2] * sk }, Rk[9];
                    PpbButt::Model::RotFromVec(vk, Rk);
                    const float  sc = 1.f + sk * (D.scale - 1.f);
                    const float  t[3] = { D.translate.x * sk, D.translate.y * sk, D.translate.z * sk };
                    const float* rp   = g_bmap.bones[k].rest;
                    M::Xf        x;
                    for (int i = 0; i < 9; ++i) x.R[i] = Rk[i];
                    for (int i = 0; i < 3; ++i) x.t[i] = t[i] + sc * (Rk[3 * i] * rp[0] + Rk[3 * i + 1] * rp[1] + Rk[3 * i + 2] * rp[2]);
                    x.s = sc;
                    if (!M::XfFinite(x)) continue;
                    NiOf(x, w.btBone[k]->local);
                }
                RE::NiUpdateData ud{};
                w.btAnchor[s]->UpdateDownwardPass(ud, 0);
            }
        }

        void Follow(bool a_on) {
            for (auto& [id, w] : g_w) {
                auto* a = RE::TESForm::LookupByID<RE::Actor>(id);
                if (!a || a->Get3D(false) != w.root || !w.nodesOk) continue;
                if (g_butt) FollowButt(a, id, w, a_on);
                const bool rig  = Softbody::RigWritesOwnSkin(id);
                const int  want = (a_on && !rig) ? 1 : 0;
                if (want != w.follow) {
                    if (w.follow != -1 || want == 1)
                        logger::info("OWNSKIN FOLLOW {:08X} '{}': {}", id, a->GetName(),
                                     want ? "ON (no rig writes her PPB_Br* bones: each follows her chain bone of its ring, Breast01 / 02 / 03)"
                                          : (rig ? "off (her Havok breast rig writes them)" : "off (sbOwnSkinFollow 0: back to their rest - rigid on her chest)"));
                    if (w.follow == 1 && !rig && g_layout && w.layOk)
                        for (int k = 0; k < M::kBreastBBones; ++k) {
                            if (g_lmap.bones[k].ring == M::kBRingN || !w.lay[k]) continue;
                            M::Xf x;
                            for (int q = 0; q < 3; ++q) x.t[q] = g_lmap.bones[k].rest[q];
                            NiOf(x, w.lay[k]->local);
                        }
                    if (w.follow == 1 && !rig) {
                        for (int s = 0; s < 2; ++s) {
                            int wrote = 0;
                            for (int k = 0; k < M::kBones; ++k) {
                                const int c = BreastRest::IndexOf(g_map.bones[k].ppb);
                                if (g_map.bones[k].side != s || !w.twin[k] || c < 0) continue;
                                NiOf(RestXf(c), w.twin[k]->local);
                                ++wrote;
                            }
                            if (wrote) {
                                RE::NiUpdateData ud{};
                                w.anchor[s]->UpdateDownwardPass(ud, 0);
                            }
                        }
                    }
                    w.follow = want;
                }
                if (!want) continue;
                const FileRec* fr = FileAt(w.file);
                if (!fr) continue;
                for (int s = 0; s < 2; ++s) {
                    const M::Xf invP = M::Inverse(XfOf(w.pre[s]->world));
                    if (!M::XfFinite(invP)) continue;
                    M::Xf wc[3];
                    bool  ok[3]{};
                    for (int c = 0; c < 3; ++c)
                        if (w.chain[s][c]) { wc[c] = XfOf(w.chain[s][c]->world); ok[c] = M::XfFinite(wc[c]); }
                    int wrote = 0;
                    if (g_layout) {
                        if (!w.layOk) continue;
                        for (int k = 0; k < fr->nBr; ++k) {
                            if (g_lmap.bones[k].side != s || !fr->followOk[k] || !w.lay[k]) continue;
                            const int ring = BrChain(k);
                            if (!ok[ring]) continue;
                            const M::Xf L = M::Compose(invP, M::Compose(wc[ring], fr->follow[k]));
                            if (!M::XfFinite(L)) continue;
                            NiOf(L, w.lay[k]->local);
                            ++wrote;
                        }
                    } else
                    for (int k = 0; k < M::kBones; ++k) {
                        if (g_map.bones[k].side != s || !fr->followOk[k]) continue;
                        const int ring = g_map.bones[k].ring < 3 ? g_map.bones[k].ring : 2;
                        if (!ok[ring]) continue;
                        const M::Xf L = M::Compose(invP, M::Compose(wc[ring], fr->follow[k]));
                        if (!M::XfFinite(L)) continue;
                        NiOf(L, w.twin[k]->local);
                        ++wrote;
                    }
                    if (wrote) {
                        RE::NiUpdateData ud{};
                        w.anchor[s]->UpdateDownwardPass(ud, 0);
                    }
                }
            }
        }

        void ResolveAll(Woman& w, RE::NiAVObject* a_root) {
            w.nodesOk = false;
            w.layOk   = false;
            w.layRes = w.riding = w.btRes = w.rideBt = 0;
            Walk3D(a_root, 0, [&](RE::NiAVObject* o) {
                const char* nm = PpbDecal::SafeNodeName(o);
                if (!nm) return;
                for (int s = 0; s < 2; ++s) {
                    if (!w.pre[s] && NameIs(nm, kPre[s])) w.pre[s].reset(o->AsNode());
                    if (!w.anchor[s] && NameIs(nm, kAnchor[s])) w.anchor[s].reset(o->AsNode());
                    for (int c = 0; c < 3; ++c)
                        if (!w.chain[s][c] && NameIs(nm, kChainNames[s][c])) w.chain[s][c].reset(o);
                }
                if (std::strncmp(nm, "PPB_Br", 6) == 0)
                    for (int k = 0; k < M::kBones; ++k)
                        if (!w.twin[k] && std::strcmp(nm, g_map.bones[k].ppb) == 0) w.twin[k].reset(o);
                if (std::strncmp(nm, "PPB_Br", 6) == 0)
                    for (int k = 0; k < M::kBreastBBones; ++k)
                        if (!w.lay[k] && std::strcmp(nm, g_lmap.bones[k].name) == 0) w.lay[k].reset(o);
                if (g_butt) {
                    for (int s = 0; s < 2; ++s) {
                        if (!w.btPre[s] && NameIs(nm, kPreButt[s])) w.btPre[s].reset(o->AsNode());
                        if (!w.btAnchor[s] && NameIs(nm, kAnchorB[s])) w.btAnchor[s].reset(o->AsNode());
                        if (!w.btButt[s] && NameIs(nm, kButtBone[s])) w.btButt[s].reset(o);
                    }
                    if (std::strncmp(nm, "PPB_Bt", 6) == 0)
                        for (int k = 0; k < M::kButtBones; ++k)
                            if (!w.btBone[k] && std::strcmp(nm, g_bmap.bones[k].name) == 0) w.btBone[k].reset(o);
                }
            });
            const RE::NiAVObject* root = a_root;
            if (g_butt)
                for (int s = 0; s < 2; ++s) {
                    w.btOk[s] = false;
                    if (!w.btButt[s] || (!w.btAnchor[s] && !w.btPre[s])) {
                        w.btWhy[s] = fmt::format("no '{}' (the donor) or no '{}' / '{}' (the frame) in her 3D", kButtBone[s], kAnchorB[s], kPreButt[s]);
                        continue;
                    }
                    if (w.btAnchor[s] && w.btPre[s] && w.btAnchor[s]->parent != w.btPre[s].get()) {
                        w.btWhy[s] = fmt::format("'{}' does not hang under '{}'", kAnchorB[s], kPreButt[s]);
                        continue;
                    }
                    bool all = true;
                    for (int k = 0; k < M::kButtBones && all; ++k) {
                        if (g_bmap.bones[k].side != s) continue;
                        const RE::NiAVObject* p = w.btBone[k] ? w.btBone[k]->parent : nullptr;
                        if (p && w.btAnchor[s] && p == w.btAnchor[s].get()) ++w.btRes;
                        else if (p && p == root) { ++w.btRes; ++w.rideBt; }
                        else {
                            w.btWhy[s] = fmt::format("'{}' is neither under '{}' nor riding her root", g_bmap.bones[k].name, kAnchorB[s]);
                            all = false;
                        }
                    }
                    w.btOk[s] = all;
                    if (all) w.btWhy[s].clear();
                }
            std::string why;
            for (int k = 0; k < M::kBreastBBones; ++k) {
                const int             s = g_lmap.bones[k].side;
                const RE::NiAVObject* p = w.lay[k] ? w.lay[k]->parent : nullptr;
                if (p && w.anchor[s] && p == w.anchor[s].get()) ++w.layRes;
                else if (p && p == root) { ++w.layRes; ++w.riding; }
                else if (why.empty()) why = fmt::format("'{}' is neither under '{}' nor riding her root", g_lmap.bones[k].name, kAnchor[s]);
            }
            if (!why.empty()) { w.nodesWhy = "the helper: " + why; return; }
            w.layOk = w.nodesOk = true;
            w.nodesWhy.clear();
        }

        void ChainAsk(RE::NiAVObject* a_root) {
            static const RE::BSFixedString kTip[2] = { kChainNames[0][2], kChainNames[1][2] };
            for (const auto& n : kTip) (void)a_root->GetObjectByName(n);
        }

        bool ChainPose(const Woman& w, const FileRec& fr, int s, int c, M::Xf& a_o) {
            const RE::NiAVObject* nd = w.chain[s][c].get();
            if (!nd) return false;
            a_o = XfOf(nd->world);
            if (fr.gt) {
                M::Xf                 x = XfOf(nd->local);
                const RE::NiAVObject* p = nd->parent;
                for (int i = 0; p && p != w.pre[s].get() && i < 12; ++i, p = p->parent) x = M::Compose(XfOf(p->local), x);
                if (!p || p != w.pre[s].get()) return false;
                a_o = M::Compose(XfOf(p->world), x);
            }
            return M::XfFinite(a_o);
        }

        std::vector<std::uint8_t> g_snap;
        void DonorSnap(const Woman& w, const FileRec& fr, std::vector<std::uint8_t>& a_out) {
            a_out.clear();
            auto put = [&](const RE::NiAVObject* o) {
                if (!o) { a_out.push_back(0); return; }
                const auto* p = reinterpret_cast<const std::uint8_t*>(&o->world);
                a_out.push_back(1);
                a_out.insert(a_out.end(), p, p + sizeof(RE::NiTransform));
            };
            if (!fr.gt)
                for (const auto& s : w.chain) for (const auto& c : s) put(c.get());
            else
                for (int s = 0; s < 2; ++s)
                    for (int c = 0; c < 3; ++c) {
                        M::Xf      x;
                        const bool is = ChainPose(w, fr, s, c, x);
                        const auto* p = reinterpret_cast<const std::uint8_t*>(&x);
                        a_out.push_back(is ? 1 : 0);
                        if (is) a_out.insert(a_out.end(), p, p + sizeof x);
                    }
            for (const auto& b : w.btButt) put(b.get());
        }

        const M::Xf& PiecePlace(int a_row) {
            static const std::vector<M::Xf> s_at = [] {
                std::vector<M::Xf> o(BreastRest::kBones);
                for (int r = 0; r < BreastRest::kBones; ++r) GtChain::PlaceOf(r, o[static_cast<std::size_t>(r)].R, o[static_cast<std::size_t>(r)].t);
                return o;
            }();
            return s_at[static_cast<std::size_t>(a_row)];
        }

        int PieceBones(RE::NiAVObject* a_root, RE::NiAVObject* (&a_on)[BreastRest::kBones]) {
            int n = 0;
            Walk3D(a_root, 0, [&](RE::NiAVObject* o) {
                auto*       g  = o->AsGeometry();
                const auto* si = g ? g->GetGeometryRuntimeData().skinInstance.get() : nullptr;
                const auto* sd = si ? si->skinData.get() : nullptr;
                if (!sd || !si->bones || sd->bones > 1024) return;
                RE::NiAVObject* on[BreastRest::kBones]{};
                for (std::uint32_t b = 0; b < sd->bones; ++b) {
                    const char* nm = si->bones[b] ? PpbDecal::SafeNodeName(si->bones[b]) : nullptr;
                    if (!nm || std::strncmp(nm, "PPB_Br", 6) != 0) continue;
                    const int row = BreastRest::IndexOf(nm);
                    if (row < 0) return;
                    on[row] = si->bones[b];
                }
                for (int r = 0; r < BreastRest::kBones; ++r)
                    if (on[r] && !a_on[r]) { a_on[r] = on[r]; ++n; }
            });
            return n;
        }

        const FileRec& NoBody() {
            static const FileRec s_none = [] { FileRec f; f.gt = true; f.nBr = 0; return f; }();
            return s_none;
        }
        const FileRec* RecordOf(const Woman& w) { return w.file < 0 ? &NoBody() : FileAt(w.file); }
        bool ChainAtRest(const Woman& w, int s, int c, M::Xf& a_o) {
            if (!w.pre[s]) return false;
            const GtChain::Rest& r = GtChain::kRest[s * 3 + c];
            M::Xf                x;
            for (int i = 0; i < 9; ++i) x.R[i] = r.r[i];
            for (int i = 0; i < 3; ++i) x.t[i] = r.t[i];
            a_o = M::Compose(XfOf(w.pre[s]->world), x);
            return M::XfFinite(a_o);
        }
        void FollowBreastAll(Woman& w, const FileRec& fr, bool a_rest = false) {
            for (int s = 0; s < 2; ++s) {
                M::Xf wc[3];
                bool  ok[3]{}, did[3]{};
                for (int c = 0; c < 3; ++c) ok[c] = a_rest ? ChainAtRest(w, s, c, wc[c]) : ChainPose(w, fr, s, c, wc[c]);
                bool anc = false;
                for (int k = 0; k < fr.nBr; ++k) {
                    if (g_lmap.bones[k].side != s || !fr.followOk[k] || !w.lay[k]) continue;
                    const int ring = BrChain(k);
                    if (!ok[ring]) continue;
                    const M::Xf     src = wc[ring];
                    RE::NiAVObject* nd  = w.lay[k].get();
                    RE::NiNode*     par = nd->parent;
                    if (!par) continue;
                    const M::Xf L = M::FollowLocal(XfOf(par->world), M::Compose(src, fr.follow[k]));
                    if (!M::XfFinite(L)) continue;
                    NiOf(L, nd->local);
                    did[ring] = true;
                    if (w.anchor[s] && par == w.anchor[s].get()) anc = true;
                    else {
                        RE::NiUpdateData ud{};
                        nd->UpdateDownwardPass(ud, 0);
                    }
                }
                for (int r = s * 25; w.pieceN && r < s * 25 + 25; ++r) {
                    const int       ring = GtChain::ChainOf(r) % 3;
                    RE::NiAVObject* nd   = (fr.nBr ? did[ring] : ok[ring]) ? w.piece[r].get() : nullptr;
                    RE::NiNode*     par  = nd ? nd->parent : nullptr;
                    if (!par) continue;
                    const M::Xf L = M::FollowLocal(XfOf(par->world), M::Compose(wc[ring], PiecePlace(r)));
                    if (!M::XfFinite(L)) continue;
                    NiOf(L, nd->local);
                    if (w.anchor[s] && par == w.anchor[s].get()) anc = true;
                    else {
                        RE::NiUpdateData ud{};
                        nd->UpdateDownwardPass(ud, 0);
                    }
                }
                if (anc) {
                    RE::NiUpdateData ud{};
                    w.anchor[s]->UpdateDownwardPass(ud, 0);
                }
            }
        }
        void FollowButtSideAll(Woman& w, const FileRec& fr, int s) {
            if (!w.btButt[s]) return;
            const RE::NiTransform& D = w.btButt[s]->local;
            float R[9], v[3];
            for (int i = 0; i < 3; ++i)
                for (int j = 0; j < 3; ++j) R[3 * i + j] = D.rotate.entry[i][j];
            PpbButt::Model::RotVec(R, v);
            if (!std::isfinite(v[0]) || !std::isfinite(v[1]) || !std::isfinite(v[2]) || !std::isfinite(D.scale) || !std::isfinite(D.translate.x) ||
                !std::isfinite(D.translate.y) || !std::isfinite(D.translate.z))
                return;
            const bool hasAnc = static_cast<bool>(w.btAnchor[s]);
            if (hasAnc) NiOf(M::Xf{}, w.btAnchor[s]->local);
            const M::Xf F = hasAnc ? XfOf(w.btAnchor[s]->world) : XfOf(w.btPre[s]->world);
            bool anc = false;
            for (int k = 0; k < M::kButtBones; ++k) {
                if (g_bmap.bones[k].side != s || !w.btBone[k]) continue;
                const float sk    = fr.btShare[k];
                float       vk[3] = { v[0] * sk, v[1] * sk, v[2] * sk }, Rk[9];
                PpbButt::Model::RotFromVec(vk, Rk);
                const float  sc   = 1.f + sk * (D.scale - 1.f);
                const float  t[3] = { D.translate.x * sk, D.translate.y * sk, D.translate.z * sk };
                const float* rp   = g_bmap.bones[k].rest;
                M::Xf        x;
                for (int i = 0; i < 9; ++i) x.R[i] = Rk[i];
                for (int i = 0; i < 3; ++i) x.t[i] = t[i] + sc * (Rk[3 * i] * rp[0] + Rk[3 * i + 1] * rp[1] + Rk[3 * i + 2] * rp[2]);
                x.s = sc;
                if (!M::XfFinite(x)) continue;
                RE::NiAVObject* nd  = w.btBone[k].get();
                RE::NiNode*     par = nd->parent;
                if (!par) continue;
                if (hasAnc && par == w.btAnchor[s].get()) {
                    NiOf(x, nd->local);
                    anc = true;
                    continue;
                }
                const M::Xf L = M::FollowLocal(XfOf(par->world), M::Compose(F, x));
                if (!M::XfFinite(L)) continue;
                NiOf(L, nd->local);
                RE::NiUpdateData ud{};
                nd->UpdateDownwardPass(ud, 0);
            }
            if (anc) {
                RE::NiUpdateData ud{};
                w.btAnchor[s]->UpdateDownwardPass(ud, 0);
            }
        }

        void LetGo(RE::FormID a_id, Woman& w, bool a_butt = false) {
            auto*          a  = RE::TESForm::LookupByID<RE::Actor>(a_id);
            const FileRec* fr = RecordOf(w);
            if (!fr || !a || a->Get3D(false) != w.root) return;
            if (w.follow == 1 && w.nodesOk && !Softbody::RigWritesOwnSkin(a_id)) FollowBreastAll(w, *fr, true);
            for (int s = 0; a_butt && s < 2; ++s)
                if (w.btFollow[s] == 1 && !PpbButt::BuiltFor(a_id, s == 1 ? 0 : 1)) ButtRest(w, s);
        }

        bool PieceTake(RE::FormID a_id, Woman& w, const FileRec& fr, RE::NiAVObject* a_root) {
            RE::NiAVObject* on[BreastRest::kBones]{};
            PieceBones(a_root, on);
            bool changed = false, lost = false;
            int  n = 0;
            for (int r = 0; r < BreastRest::kBones; ++r) {
                if (fr.nBr && r % 25 == 24) on[r] = nullptr;
                n += on[r] ? 1 : 0;
                changed = changed || w.piece[r].get() != on[r];
                lost    = lost || (w.piece[r] && w.piece[r].get() != on[r]);
            }
            if (lost) LetGo(a_id, w);
            w.pieceN = n;
            if (!changed) return false;
            FrameLanes::HeldTree gone;
            for (int r = 0; r < BreastRest::kBones; ++r) {
                if (w.piece[r].get() == on[r]) continue;
                gone.Take(w.piece[r]);
                w.piece[r].reset(on[r]);
            }
            if (!gone.Empty() && FrameLanes::HeldListOn()) FrameLanes::DeferRelease(std::move(gone));
            return true;
        }

        void FollowAll() {
            for (auto* women : { &g_w, &g_pw })
            for (auto& [id, w] : *women) {
                auto* a = RE::TESForm::LookupByID<RE::Actor>(id);
                if (!a || a->Get3D(false) != w.root) continue;
                const FileRec* fr = RecordOf(w);
                if (!fr) continue;
                bool force = w.lastDonor.empty();
                int  bwant[2]{};
                if (g_butt && fr->hasButt)
                    for (int s = 0; s < 2; ++s) {
                        if (!w.btOk[s]) continue;
                        const bool rig = PpbButt::BuiltFor(id, s == 1 ? 0 : 1);
                        bwant[s]       = rig ? 0 : 1;
                        if (bwant[s] != w.btFollow[s]) {
                            if (w.btFollow[s] != -1 || bwant[s] == 1)
                                logger::info("OWNSKIN FOLLOW {:08X} '{}': butt {} {}", id, a->GetName(), s ? "R" : "L",
                                             bwant[s] ? "on (no rig: each PPB_Bt* bone follows NPC Butt's bounce in its share - the helper for every woman, sbOwnSkinAll)"
                                                      : "off (rig built: her Havok butt drives them)");
                            w.btFollow[s] = bwant[s];
                            force         = true;
                        }
                    }
                const bool rig  = Softbody::RigWritesOwnSkin(id);
                const int  want = rig ? 0 : 1;
                if (want != w.follow) {
                    if (w.follow != -1 || want == 1)
                        logger::info("OWNSKIN FOLLOW {:08X} '{}': {}", id, a->GetName(),
                                     want ? (w.file < 0 ? "ON (she wears something made for GT and no rig writes PPB's breast bones: what it hangs on follows her chain bone of its ring, Breast01 / 02 / 03 (CBPC))"
                                                        : "ON (no rig writes her PPB_Br* bones: each follows her chain bone of its ring, Breast01 / 02 / 03 (CBPC) - the helper for every woman, sbOwnSkinAll)")
                                          : "off (her Havok breast rig writes them)");
                    w.follow = want;
                    force    = true;
                }
                DonorSnap(w, *fr, g_snap);
                if (!force && g_snap == w.lastDonor) continue;
                w.lastDonor = g_snap;
                for (int s = 0; s < 2; ++s)
                    if (bwant[s] && w.btOk[s]) FollowButtSideAll(w, *fr, s);
                if (want && w.nodesOk) FollowBreastAll(w, *fr);
            }
        }

        std::string WhoText(RE::Actor* a_a, int a_list, int a_fi) {
            const std::string rec  = BodyPathOfActor(a_a);
            const std::string path = DrawnBody(a_a, rec);
            std::string       st, sk = "-", src = "none";
            if (a_fi >= 0) {
                const FileRec* fr = FileAt(a_fi);
                st  = fmt::format("patched '{}'", fr ? fr->path : "?");
                src = "CBPC chain (Breast01-03)";
                if (const auto it = g_w.find(a_a->GetFormID()); it != g_w.end()) {
                    const Woman& w = it->second;
                    sk = fmt::format("anchors L {} R {}, PPB bones resolved {}/58 + {}/38, root-riding {}{}", w.anchor[0] ? "found" : "-", w.anchor[1] ? "found" : "-",
                                     w.layRes, w.btRes, w.riding + w.rideBt, w.nodesOk ? std::string() : fmt::format(" ({})", w.nodesWhy));
                    int nc = 0;
                    for (const auto& s : w.chain) for (const auto& c : s) nc += c ? 1 : 0;
                    if (nc < GtChain::kBones && fr && fr->gt) src += fmt::format(" - {} of its {} bones in her 3D: what hangs on the others stands at rest", nc, GtChain::kBones);
                    if (w.pieceN) src += fmt::format(" | {} of PPB's classic bones too (a GT piece hangs on them), moved along", w.pieceN);
                }
            } else {
                st = fmt::format("NOT patched: {}", BodyWhy(a_a, rec));
                if (const auto it = g_pw.find(a_a->GetFormID()); it != g_pw.end()) {
                    int nc = 0;
                    for (const auto& s : it->second.chain) for (const auto& c : s) nc += c ? 1 : 0;
                    src = fmt::format("her chain (Breast01-03) for what she wears on PPB's classic breast bones (a GT piece hangs on {} of them){}", it->second.pieceN,
                                      nc < GtChain::kBones ? fmt::format(" - {} of its {} bones in her 3D: what hangs on the others stands at rest", nc, GtChain::kBones) : std::string());
                }
            }
            return fmt::format("({}) | her body '{}' | {} | her skeleton: {} | follow source: {}", a_list == 0 ? "high" : a_list == 1 ? "middle-high" : "the player",
                               path.empty() ? std::string("?") : path, st, sk, src);
        }

        std::string PartsText(RE::Actor* a_a, int a_fi) {
            const std::string rec = BodyPathOfActor(a_a);
            std::string       has, miss, file;
            const auto        got = [&](const char* a_w) { has += fmt::format("{}{}", has.empty() ? "has " : a_fi < 0 ? " | has " : ", ", a_w); };
            const auto        no  = [&](const char* a_w, const std::string& a_y) { miss += fmt::format(" | MISSES {}: {}", a_w, a_y); };
            if (const FileRec* fr = FileAt(a_fi)) {
                const auto v  = g_fileWord.find(M::NormPath(fr->path));
                const auto yo = [&](const std::string FileWord::*a_f) { return v != g_fileWord.end() && !(v->second.*a_f).empty() ? v->second.*a_f : fmt::format("not on her body file '{}'", fr->path); };
                got("breast");
                if (fr->hasButt) got("full butt");
                else if (g_butt) no("the full butt (she gets the old one-block butt)", yo(&FileWord::butt));
                if (fr->nOrf > 0) got("openings");
                else if (g_orf) no("the openings", yo(&FileWord::orf));
            } else if (DressedNow(a_a, rec, file))
                has = fmt::format("dressed ('{}'): her body is asked when it shows", file);
            else
                no("the full butt + the openings (the old one-block butt, a breast on her own bones)", BodyWhy(a_a, rec));
            if (Lips() > 0) {
                const std::string h = HeadWhy(a_a);
                if (h.empty()) got("lips");
                else no("the lips", h);
            }
            return (has.empty() ? std::string("has none of PPB's bones") : has) + miss;
        }

        struct Seen {
            const void*                   root{ nullptr };
            RE::NiPointer<RE::NiAVObject> rootHold, geoHold;
            const void*                   si{ nullptr };
            const void*                   sd{ nullptr };
            int                           file{ -1 };
            std::string                   who;
            std::uint64_t                 pass{ 0 };
            std::string                   parts;
            std::uint64_t                 partsGen{ 0 };
            std::uint64_t                 worn{ 0 };
        };
        std::unordered_map<RE::FormID, Seen> g_seen;
        void RetireSeen(Seen& s) {
            FrameLanes::HeldTree t;
            t.root = std::move(s.rootHold);
            t.Take(s.geoHold);
            if (!t.Empty() && FrameLanes::HeldListOn()) FrameLanes::DeferRelease(std::move(t));
            s.root = nullptr;
            s.si = s.sd = nullptr;
            s.file = -1;
        }
        bool Under(const RE::NiAVObject* a_o, const RE::NiAVObject* a_root) {
            const RE::NiAVObject* p = a_o;
            for (int i = 0; p && i < 64; ++i, p = p->parent)
                if (p == a_root) return true;
            return false;
        }
        bool CoveredAll(RE::Actor* a_a, bool a_player) {
            if (!a_a || a_a->IsDisabled()) return false;
            if (!a_player) return AdultWoman(a_a);
            auto* npc = a_a->GetActorBase();
            if (!npc || !npc->IsFemale()) return false;
            auto*       race = npc->GetRace();
            const char* m    = race ? race->skeletonModels[RE::SEXES::kFemale].GetModel() : nullptr;
            if (!m || !(std::strstr(m, "\\PPB\\") || std::strstr(m, "/PPB/"))) return false;
            return !PpbApi::IsExcludedActor(a_a) && !GrabDiag::IsWerewolfActor(a_a);
        }

        bool ChainDrop(Woman& w) {
            FrameLanes::HeldTree gone;
            for (int s = 0; s < 2; ++s)
                for (auto& c : w.chain[s])
                    if (c && !(w.pre[s] && Under(c.get(), w.pre[s].get()))) gone.Take(c);
            const bool any = !gone.Empty();
            if (any && FrameLanes::HeldListOn()) FrameLanes::DeferRelease(std::move(gone));
            return any;
        }

        void PieceResolve(Woman& w, RE::NiAVObject* a_root) {
            ChainAsk(a_root);
            Walk3D(a_root, 0, [&](RE::NiAVObject* o) {
                const char* nm = PpbDecal::SafeNodeName(o);
                for (int s = 0; nm && s < 2; ++s) {
                    if (!w.pre[s] && NameIs(nm, kPre[s])) w.pre[s].reset(o->AsNode());
                    if (!w.anchor[s] && NameIs(nm, kAnchor[s])) w.anchor[s].reset(o->AsNode());
                    for (int c = 0; c < 3; ++c)
                        if (!w.chain[s][c] && NameIs(nm, kChainNames[s][c])) w.chain[s][c].reset(o);
                }
            });
            ChainDrop(w);
            w.nodesOk = w.pre[0] || w.pre[1];
        }
        void PieceOff(RE::FormID a_id) {
            const auto it = g_pw.find(a_id);
            if (it == g_pw.end()) return;
            LetGo(a_id, it->second);
            Retire(it->second);
            g_pw.erase(it);
        }
        void TrackPiece(RE::Actor* a, RE::NiAVObject* root, bool a_look) {
            const RE::FormID id = a->GetFormID();
            if (const auto it = g_pw.find(id); it != g_pw.end() && it->second.root != root) PieceOff(id);
            if (!g_pw.contains(id)) {
                RE::NiAVObject* on[BreastRest::kBones]{};
                if (!a_look || PieceBones(root, on) == 0) return;
            }
            Woman& w = g_pw[id];
            if (!w.root) {
                w.root = root;
                w.rootHold.reset(root);
                PieceResolve(w, root);
            } else if (ChainDrop(w)) {
                PieceResolve(w, root);
                w.lastDonor.clear();
            }
            if (PieceTake(id, w, NoBody(), root)) w.lastDonor.clear();
            w.pass = g_pass;
            if (w.pieceN == 0) PieceOff(id);
        }
        void TrackPatched(RE::Actor* a, RE::NiAVObject* root, RE::BSGeometry* geo, int fi, bool a_look) {
            const RE::FormID id = a->GetFormID();
            const FileRec*   fr = FileAt(fi);
            if (!fr) return;
            auto*       si  = geo->GetGeometryRuntimeData().skinInstance.get();
            const void* sp  = si ? si->skinPartition.get() : nullptr;
            const void* raw = nullptr;
            if (auto* spp = si ? si->skinPartition.get() : nullptr; spp && spp->numPartitions > 0 && spp->partitions[0].buffData) raw = spp->partitions[0].buffData->rawVertexData;
            auto        it    = g_w.find(id);
            const bool  first = it == g_w.end();
            Woman&      w     = g_w[id];
            const char* why   = nullptr;
            if (first) why = "first sight";
            else if (w.root != root) why = "a 3D REBUILD";
            else if (w.geo != geo || w.si != si) why = "a new body shape / skin instance (a re-attach)";
            if (why) {
                if (w.pieceN) LetGo(id, w);
                Retire(w);
                w.root = root; w.rootHold.reset(root); w.geo = geo; w.geoHold.reset(geo); w.si = si; w.file = fi; w.sp = sp; w.raw = raw; w.drawn = false;
                w.lastDonor.clear();
                if (fr->gt) ChainAsk(root);
                ResolveAll(w, root);
                if (fr->gt) ChainDrop(w);
                PieceTake(id, w, *fr, root);
                Check(a, w, *fr, why);
            } else {
                if (fr->gt && ChainDrop(w)) {
                    ChainAsk(root);
                    ResolveAll(w, root);
                    ChainDrop(w);
                    w.lastDonor.clear();
                }
                if ((a_look || w.pieceN) && PieceTake(id, w, *fr, root)) w.lastDonor.clear();
                if (w.sp != sp || w.raw != raw) {
                    SwapCheck(a, w, *fr, sp, raw);
                    w.sp = sp; w.raw = raw;
                }
                if (!w.drawn) {
                    std::uint32_t numM = 0, numR = 0, alloc = 0;
                    Rd(si, 0x3C, numM); Rd(si, 0x40, numR); Rd(si, 0x44, alloc);
                    if (numM) {
                        w.drawn = true;
                        logger::info("OWNSKIN DRAWN {:08X} '{}': after her first draw numMatrices {} numRegisters {} allocatedSize {} (expected {} / 3 / {})", id, a->GetName(),
                                     numM, numR, alloc, Total(*fr), Total(*fr) * 48);
                    }
                }
            }
            w.pass = g_pass;
        }
        void PassAll() {
            ++g_pass;
            FilesReceipt();
            auto* pl = RE::ProcessLists::GetSingleton();
            if (!pl) return;
            auto visit = [&](RE::Actor* a, int a_list) {
                if (!CoveredAll(a, a_list == 2)) return;
                RE::NiAVObject* root = a->Get3D(false);
                if (!root) return;
                const RE::FormID id = a->GetFormID();
                Seen&            s  = g_seen[id];
                if (s.pass == g_pass) return;
                RE::BSGeometry* geo = nullptr;
                int             fi  = -1;
                bool            cheap = s.root == root && s.geoHold && Under(s.geoHold.get(), root);
                if (cheap) {
                    geo                                  = s.geoHold->AsGeometry();
                    const RE::NiSkinInstance* gsi        = geo ? geo->GetGeometryRuntimeData().skinInstance.get() : nullptr;
                    cheap                                = gsi && gsi == s.si && gsi->skinData.get() == s.sd;
                    if (cheap) fi = s.file;
                }
                if (!cheap) {
                    RE::BSGeometry* bodyGeo = nullptr;
                    geo                     = nullptr;
                    Walk3D(root, 0, [&](RE::NiAVObject* o) {
                        if (fi >= 0) return;
                        auto* g = o->AsGeometry();
                        if (!g || g->GetType().get() != RE::BSGeometry::Type::kTriShape) return;
                        auto& gr  = g->GetGeometryRuntimeData();
                        auto* gsi = gr.skinInstance.get();
                        if (!gsi) return;
                        const int f = FileOf(gsi, nullptr);
                        if (f >= 0) { fi = f; geo = g; return; }
                        auto* sdp = gsi->skinData.get();
                        if (sdp && sdp->bones > 50 && gsi->bones && !g_g15Said.count(sdp)) {
                            const RE::NiAVObject* last = gsi->bones[sdp->bones - 1];
                            const char*           nm   = last ? PpbDecal::SafeNodeName(last) : nullptr;
                            if (nm && !ClassicPiece(nm) && (std::strncmp(nm, "PPB_Br", 6) == 0 || (g_butt && std::strncmp(nm, "PPB_Bt", 6) == 0))) {
                                g_g15Said.insert(sdp);
                                logger::warn("OWNSKIN CHECK {:08X} '{}': her shape '{}' carries PPB_Br* bones but its NiSkinData 0x{:X} is NOT one PPB patched (G15: NO - the "
                                             "clone has its own) - PPB does not follow her",
                                             id, a->GetName(), PpbDecal::SafeNodeName(g), reinterpret_cast<std::uintptr_t>(sdp));
                            }
                        }
                        if (!bodyGeo && gr.shaderProperty.get() && sdp && gsi->bones && sdp->bones <= 1024)
                            for (std::uint32_t b = 0; b < sdp->bones; ++b)
                                if (gsi->bones[b] && NameIs(gsi->bones[b]->name.c_str(), kSpine2)) { bodyGeo = g; break; }
                    });
                    if (fi < 0) geo = bodyGeo;
                    RetireSeen(s);
                    s.root = root;
                    s.rootHold.reset(root);
                    s.geoHold.reset(geo);
                    const RE::NiSkinInstance* gsi = geo ? geo->GetGeometryRuntimeData().skinInstance.get() : nullptr;
                    s.si   = gsi;
                    s.sd   = gsi ? gsi->skinData.get() : nullptr;
                    s.file = fi;
                }
                s.pass = g_pass;
                const std::uint64_t worn = Softbody::WornSigOf(a, nullptr);
                const bool          look = !cheap || worn != s.worn;
                s.worn                   = worn;
                if (fi >= 0 && geo) {
                    PieceOff(id);
                    TrackPatched(a, root, geo, fi, look);
                } else {
                    if (auto it0 = g_w.find(id); it0 != g_w.end()) {
                        if (it0->second.pieceN) LetGo(id, it0->second);
                        Retire(it0->second);
                        g_w.erase(it0);
                    }
                    TrackPiece(a, root, look);
                }

                const bool fresh = !cheap || s.partsGen != g_wordGen;
                if (fresh || look || (fi >= 0 && geo)) {
                    const std::string who = WhoText(a, a_list, fi >= 0 && geo ? fi : -1);
                    if (who != s.who) {
                        s.who = who;
                        logger::info("OWNSKIN WHO {:08X} '{}' {}", id, a->GetName(), who);
                    }
                }
                if (fresh) {
                    s.partsGen        = g_wordGen;
                    std::string parts = PartsText(a, fi >= 0 && geo ? fi : -1);
                    if (parts != s.parts) {
                        s.parts = std::move(parts);
                        logger::info("OWNSKIN PARTS {:08X} '{}': {}", id, a->GetName(), s.parts);
                    }
                }
            };
            for (auto& h : pl->highActorHandles) {
                auto ap = h.get();
                visit(ap.get(), 0);
            }
            for (auto& h : pl->middleHighActorHandles) {
                auto ap = h.get();
                visit(ap.get(), 1);
            }
            if (ObjectHold::SbOwnSkinFollowPlayerOn()) visit(RE::PlayerCharacter::GetSingleton(), 2);
            for (auto it = g_seen.begin(); it != g_seen.end();) {
                if (it->second.pass != g_pass) { RetireSeen(it->second); it = g_seen.erase(it); }
                else ++it;
            }
            for (auto it = g_w.begin(); it != g_w.end();) {
                if (it->second.pass != g_pass) {
                    if (it->first == 0x14) LetGo(it->first, it->second, true);
                    Retire(it->second);
                    it = g_w.erase(it);
                } else ++it;
            }
            std::vector<RE::FormID> left;
            for (const auto& [id, w] : g_pw)
                if (w.pass != g_pass) left.push_back(id);
            for (const RE::FormID id : left) PieceOff(id);
        }

        bool PlayerChanged() {
            static const void*   s_root = nullptr;
            static std::uint64_t s_worn = 0;
            if (All() <= 0 || !ObjectHold::SbOwnSkinFollowPlayerOn()) return false;
            auto* pc  = RE::PlayerCharacter::GetSingleton();
            auto* npc = pc ? pc->GetActorBase() : nullptr;
            if (!npc || !npc->IsFemale()) return false;
            const void*         root = pc->Get3D(false);
            const std::uint64_t worn = Softbody::WornSigOf(pc, nullptr);
            if (!root || (root == s_root && worn == s_worn)) return false;
            s_root = root;
            s_worn = worn;
            return true;
        }

        constexpr float kLipMtoU   = 69.99125f;
        constexpr float kLipNearU  = 400.f;
        enum : int { kLipSrcFinger = 0, kLipSrcMouth = 1, kLipSrcWand = 2, kLipSrcWeapon = 3, kLipSrcObject = 4 };
        constexpr const char* kLipSrcName[5] = { "finger", "mouth", "wand", "weapon", "object" };
        struct LipWoman {
            const void*                           root{ nullptr };
            RE::NiPointer<RE::NiAVObject>         rootHold;
            RE::NiNode*                           head{ nullptr };
            RE::NiNode*                           bone[LM::kLipBones]{};
            bool                                  ok{ false }, foreign{ false }, inRange{ false };
            std::string                           checkSaid, name;
            int                                   shapes{ 0 }, found{ 0 }, riding{ 0 }, restOk{ 0 }, nodes{ 0 };
            std::chrono::steady_clock::time_point checked{}, seen{}, winT0{}, driveSaid{}, touchT0{};
            LM::LipDriveState                     ds{};
            RE::NiTransform                       last[LM::kLipBones]{};
            std::uint64_t                         writes{ 0 }, winWrites{ 0 }, winFrames{ 0 }, touchWrites{ 0 };
            bool                                  touching{ false };
            float                                 lowerDown{ 0.f }, maxPen{ 0.f };

            LM::LipV2State                        v2{};
            float                                 apD{ 1e30f }, apA{ 0.f }, phon{ 0.f }, firstPen{ -1.f };
            bool                                  talk{ false }, firstSaid{ false };
            std::chrono::steady_clock::time_point apSaid{};
            int                                   capOk{ 0 }, srcMask{ 0 }, pushed{ 0 };
            int                                   v3Drop{ 0 };
            std::chrono::steady_clock::time_point holdSaid{};
            std::chrono::steady_clock::time_point cornerSaid{};

            int                                   sStage{ 0 };
            float                                 sPart{ 0.f }, aahNow{ 0.f };
            bool                                  sTouch{ false }, sNear{ false }, sMode{ false }, sInMouth{ false };
            std::uint64_t                         sChanges{ 0 };
            float                                 sOwn[LM::kLipBones][3]{};

            float                                 sOpen{ 0.f }, sOpenD{ 0.f }, sOpenWant{ 0.f };
            bool                                  sOpenHeld{ false };
            std::chrono::steady_clock::time_point openSaid{};

            std::chrono::steady_clock::time_point wallSaid{};
            std::uint64_t                         wallStops{ 0 };
            LM::LipWallRec                        wallLast{};
            LM::LipWall                           wallCap[2]{};
            int                                   wallModeLast{ 0 };

            RE::NiNode*                           cheek[LM::kCheekBones]{};
            RE::NiTransform                       cheekLast[LM::kCheekBones]{};
            bool                                  cheekOn{ false }, cheekOff[LM::kCheekBones]{}, wallCheekOn{ false };
            int                                   cheekNodes{ 0 }, cheekShapes{ 0 }, cheekFound{ 0 }, cheekRiding{ 0 }, cheekRestOk{ 0 };
            LM::CheekRec                          wallCheek{};
            std::uint64_t                         cheekWrites{ 0 };

            int                                   hvHeld{ -1 };
            bool                                  hvOwned{ false };

            float                                 hvMatch{ 0.f }, hvKissRide{ 0.f };
            bool                                  hvKiss{ false }, hvInner{ false };
            std::uint64_t                         hvKissFrame{ 0 };
            float                                 hvBody[LM::kLipBones][3]{};
            bool                                  sceneDown{ false };
        };
        std::unordered_map<RE::FormID, LipWoman> g_lw;
        std::chrono::steady_clock::time_point    g_lipT{};
        std::uint64_t                            g_lipFrames = 0;
        RE::NiTransform LipRest(int a_k) {
            RE::NiTransform x;
            const float* r = LM::Rest(a_k);
            x.translate = RE::NiPoint3(r[0], r[1], r[2]);
            return x;
        }
        RE::NiTransform CheekRestXf(int a_s) {
            RE::NiTransform x;
            float           r[3];
            LM::CheekRest(a_s, r);
            x.translate = RE::NiPoint3(r[0], r[1], r[2]);
            return x;
        }
        bool SameXf(const RE::NiTransform& a, const RE::NiTransform& b) {
            return std::memcmp(&a.rotate, &b.rotate, sizeof a.rotate) == 0 && std::memcmp(&a.translate, &b.translate, sizeof a.translate) == 0 &&
                   std::memcmp(&a.scale, &b.scale, sizeof a.scale) == 0;
        }
        void LipRetire(LipWoman& w) {
            FrameLanes::HeldTree t;
            t.root = std::move(w.rootHold);
            if (!t.Empty() && FrameLanes::HeldListOn()) FrameLanes::DeferRelease(std::move(t));
            w.root = nullptr;
            w.head = nullptr;
            for (auto& b : w.bone) b = nullptr;
            for (auto& b : w.cheek) b = nullptr;
            w.cheekOn = false;
            w.ok = false;
        }

        std::string LipSkelWhy(RE::Actor* a_a, RE::NiAVObject* a_root, RE::NiNode* a_head) {
            auto*       base = a_a ? a_a->GetActorBase() : nullptr;
            auto*       race = base ? base->GetRace() : nullptr;
            const char* skel = race ? race->skeletonModels[base->IsFemale() ? RE::SEXES::kFemale : RE::SEXES::kMale].GetModel() : nullptr;
            const char* rn   = race ? race->GetName() : nullptr;
            const char* rootN = a_root ? PpbDecal::SafeNodeName(a_root) : nullptr;
            const char* parN  = (a_head && a_head->parent) ? PpbDecal::SafeNodeName(a_head->parent) : nullptr;
            RE::NiAVObject* br  = a_root ? a_root->GetObjectByName(RE::BSFixedString(kAnchor[0])) : nullptr;
            RE::NiAVObject* lip = a_root ? a_root->GetObjectByName(RE::BSFixedString(LM::Tables::kName[0])) : nullptr;
            const char* lipPar  = (lip && lip->parent) ? PpbDecal::SafeNodeName(lip->parent) : nullptr;
            const char* means = lip ? "PPB's lip nodes ARE in her 3D, under another node than this NPC Head (two head nodes?)"
                              : (br ? "PPB's skeleton pass reached this 3D (PPB_BrL) but without the lip nodes (the lip write did not run for that file)"
                                    : "her 3D skeleton never passed PPB's skeleton write (no PPB_BrL either): another skeleton file, or a copy loaded before PPB's write");
            return fmt::format(" | her race {:08X} '{}' -> its skeleton file for her sex '{}' | her 3D root '{}' | NPC Head's parent '{}' | PPB_BrL in her 3D {} | {} in her 3D {} -> {}",
                               race ? race->GetFormID() : 0u, rn ? rn : "", skel ? skel : "-", rootN ? rootN : "-", parN ? parN : "-", br ? "YES" : "no",
                               LM::Tables::kName[0], lip ? fmt::format("YES (under '{}')", lipPar ? lipPar : "-") : std::string("no"), means);
        }

        void LipCheck(RE::Actor* a_a, LipWoman& w, RE::NiAVObject* a_root) {
            if (w.root != a_root) {
                LipRetire(w);
                w.root     = a_root;
                w.rootHold = RE::NiPointer<RE::NiAVObject>(a_root);
                w.ds       = LM::LipDriveState{};
                w.v2       = LM::LipV2State{};
                w.foreign  = false;
                w.sceneDown = false;
                for (int k = 0; k < LM::kLipBones; ++k) w.last[k] = LipRest(k);
                for (int s = 0; s < LM::kCheekBones; ++s) { w.cheekLast[s] = CheekRestXf(s); w.cheekOff[s] = false; }
            }
            w.ok = false;
            w.shapes = w.found = w.riding = w.restOk = w.nodes = 0;
            w.cheekNodes = w.cheekShapes = w.cheekFound = w.cheekRiding = w.cheekRestOk = 0;
            std::string why;
            auto* ho = a_root->GetObjectByName(RE::BSFixedString(kHeadNode));
            w.head   = ho ? ho->AsNode() : nullptr;
            for (auto& b : w.bone) b = nullptr;
            for (auto& b : w.cheek) b = nullptr;
            if (w.head)
                for (auto& c : w.head->GetChildren()) {
                    if (!c) continue;
                    const char* nm = PpbDecal::SafeNodeName(c.get());
                    for (int k = 0; nm && k < LM::kLipBones; ++k)
                        if (std::strcmp(nm, LM::Tables::kName[k]) == 0 && !w.bone[k] && c->AsNode()) { w.bone[k] = c->AsNode(); ++w.nodes; }
                    if (LM::g_lipCheek)
                        for (int s = 0; nm && s < LM::kCheekBones; ++s)
                            if (std::strcmp(nm, LM::kCheekName[s]) == 0 && !w.cheek[s] && c->AsNode()) { w.cheek[s] = c->AsNode(); ++w.cheekNodes; }
                }
            for (int k = 0; k < LM::kLipBones; ++k)
                if (w.bone[k] && (w.ds.off[k] || SameXf(w.bone[k]->local, LipRest(k)))) ++w.restOk;
            for (int s = 0; s < LM::kCheekBones; ++s)
                if (w.cheek[s] && (w.cheekOff[s] || SameXf(w.cheek[s]->local, CheekRestXf(s)))) ++w.cheekRestOk;
            Walk3D(a_root, 0, [&](RE::NiAVObject* o) {
                auto* g = o->AsGeometry();
                if (!g) return;
                auto* si = g->GetGeometryRuntimeData().skinInstance.get();
                auto* sd = si ? si->skinData.get() : nullptr;
                int       ch = 0;
                const int nb = sd ? LipFileOf(sd, &ch) : -1;
                if (nb < 0 || !si->bones || static_cast<int>(sd->bones) < nb + LM::kLipBones) return;
                ++w.shapes;
                for (int k = 0; k < LM::kLipBones; ++k) {
                    if (w.bone[k] && si->bones[nb + k] == w.bone[k]) ++w.found;
                    else ++w.riding;
                }
                if (ch > 0) {
                    ++w.cheekShapes;
                    for (int s = 0; s < ch && s < LM::kCheekBones; ++s) {
                        if (static_cast<int>(sd->bones) > nb + LM::kLipBones + s && w.cheek[s] && si->bones[nb + LM::kLipBones + s] == w.cheek[s]) ++w.cheekFound;
                        else ++w.cheekRiding;
                    }
                }
            });
            if (!w.head) why = "her 3D has no NPC Head [Head] node";
            else if (w.shapes == 0) {
                const std::string h = HeadWhy(a_a);
                why = "no head shape of hers carries PPB's lip bones: " + (h.empty() ? std::string("her head file IS written, but the head she wears is another one (built by the game or by another mod)") : h);
            } else if (w.nodes != LM::kLipBones)
                why = fmt::format("her skeleton holds {}/12 PPB_Lip nodes under NPC Head (her skeleton file did not take them - see OWNSKIN SKELETON){}", w.nodes,
                                  LipSkelWhy(a_a, a_root, w.head));
            else if (w.restOk != LM::kLipBones) why = fmt::format("{}/12 of her lip nodes at their rest (another writer?)", w.restOk);
            else if (w.riding) why = fmt::format("{} lip bone(s) of her head shapes still ride the FILE's own node (not re-pointed to her skeleton's)", w.riding);
            else if (w.cheekRiding)
                why = fmt::format("{} cheek bone(s) of her head shapes ride the FILE's own node (her skeleton's PPB_LipCL / CR: {}/2 - see OWNSKIN SKELETON)", w.cheekRiding,
                                  w.cheekNodes);
            else if (w.cheekShapes && w.cheekRestOk != LM::kCheekBones) why = fmt::format("{}/2 of her cheek nodes at their rest (another writer?)", w.cheekRestOk);
            w.ok      = why.empty() && !w.foreign;
            w.cheekOn = w.ok && w.cheekShapes > 0;
            std::string said = fmt::format("nodes {}/12 under NPC Head (at rest {}/12) | head shapes with lip bones {} (the head + {} overlay(s)) | bound to her skeleton's "
                                                 "nodes {}/{}, riding the file's {} | {}",
                                                 w.nodes, w.restOk, w.shapes, w.shapes > 0 ? w.shapes - 1 : 0, w.found, w.shapes * LM::kLipBones, w.riding,
                                                 w.foreign ? std::string("FOREIGN (stood down)") : (w.ok ? std::string("DRIVE ON") : "DRIVE OFF: " + why));
            if (LM::g_lipCheek)
                said += fmt::format(" | cheek bones {}/2 under NPC Head (at rest {}/2), on {} head shape(s), bound {}, riding the file's {} -> {}", w.cheekNodes, w.cheekRestOk,
                                    w.cheekShapes, w.cheekFound, w.cheekRiding, w.cheekOn ? "DRIVEN" : "not driven");
            if (said != w.checkSaid) {
                w.checkSaid = said;
                logger::info("OWNLIPS CHECK {:08X} '{}': {}", a_a->GetFormID(), w.name, said);
            }
        }

        struct LipWp {
            float         a[3], b[3], r;
            int           src;
            std::uint32_t grab;
            int           id;
        };
        int LipProbesWorld(LipWp* a_out, int a_max) {
            int         n  = 0;
            const float rf = ObjectHold::HandBoxIdxHalfT() * kLipMtoU;
            for (int h = 0; h < 2; ++h)
                for (int b = 0; b < 4 && n < a_max; ++b) {
                    float c[3], t[3];
                    if (!HandBox::BoxCenterWorldU(h, b, c) || !HandBox::TipWorldU(h, b, t)) continue;
                    LipWp& p = a_out[n++];
                    for (int j = 0; j < 3; ++j) { p.a[j] = c[j]; p.b[j] = t[j]; }
                    p.r = rf; p.src = kLipSrcFinger; p.grab = 0; p.id = LM::kLipSlotFinger0 + h * 4 + b;
                }
            {
                float ma[3], mb[3], mr = 0.f;
                if (n < a_max && HandBox::MouthProbeSegment(ma, mb, &mr)) {
                    LipWp& p = a_out[n++];
                    for (int j = 0; j < 3; ++j) { p.a[j] = ma[j]; p.b[j] = mb[j]; }
                    p.r = mr; p.src = kLipSrcMouth; p.grab = 0; p.id = LM::kLipSlotMouth;
                }
            }
            {
                float     wa[2][3], wb[2][3], wr = 0.f;
                const int nw = HandBox::WandProbeSegments(wa, wb, &wr);
                for (int i = 0; i < nw && n < a_max; ++i) {
                    LipWp& p = a_out[n++];
                    for (int j = 0; j < 3; ++j) { p.a[j] = wa[i][j]; p.b[j] = wb[i][j]; }
                    p.r = wr; p.src = kLipSrcWand; p.grab = 0; p.id = LM::kLipSlotWand0 + i;
                }
            }
            PpbApi::ProbeView pv[16];
            const int         np = PpbApi::CopyProbes(pv, 16);
            for (int i = 0; i < np && n < a_max; ++i) {
                if (pv[i].cls != 1 && pv[i].cls != 2) continue;

                if (!pv[i].mouthOk) continue;
                LipWp& p = a_out[n++];
                for (int j = 0; j < 3; ++j) { p.a[j] = pv[i].p[j]; p.b[j] = pv[i].seg ? pv[i].q[j] : pv[i].p[j]; }
                p.r = pv[i].pad; p.src = pv[i].cls == 1 ? kLipSrcWeapon : kLipSrcObject; p.grab = pv[i].grabActorId;
                p.id = (pv[i].cls == 1 ? LM::kLipSlotWeapon0 : LM::kLipSlotObject0) + (pv[i].wand == 1 ? 1 : 0);
            }
            return n;
        }

        int LipCaps(RE::Actor* a_a, const M::Xf& a_inv, float a_sInv, LM::LipCap a_caps[LM::kLipBones], float a_phon = 0.f, LM::LipCap* a_sensor = nullptr,
                    LM::LipCap* a_rest = nullptr, float a_ohMax = -1.f, float a_aahMax = -1.f, float (*a_ride)[3] = nullptr) {
            for (int k = 0; k < LM::kLipBones; ++k) a_caps[k] = LM::LipCap{};
            if (a_ride)
                for (int k = 0; k < LM::kLipBones; ++k) a_ride[k][0] = a_ride[k][1] = a_ride[k][2] = 0.f;
            if (a_sensor) *a_sensor = LM::LipCap{};
            if (a_rest)
                for (int k = 0; k < LM::kLipBones; ++k) a_rest[k] = LM::LipCap{};
            bool                                 unk = false;
            const CapsuleDescriptor::FamilyDesc* nf  = CapsuleDescriptor::NewFamilyOf(a_a, &unk);
            if (!nf || unk) return 0;
            BodyPartSurface::Cap cs[24];
            const int            nc = BodyPartSurface::Collect(a_a, nf, 3, cs, 24);
            float                fa[24][3], fb[24][3], fr[24];
            int                  row[24];
            for (int i = 0; i < nc; ++i) {
                row[i] = -1;
                const CapsuleDescriptor::ChildDesc* cd = CapsuleDescriptor::RowIn(nf, 3, false, cs[i].child);
                if (!cd) continue;
                if (a_sensor && !a_sensor->ok && (cd->mouthGate & CapsuleDescriptor::kMgEntryPrimary)) {
                    double sa[3] = { cs[i].a[0], cs[i].a[1], cs[i].a[2] }, sb[3] = { cs[i].b[0], cs[i].b[1], cs[i].b[2] }, ta[3], tb[3];
                    Apply(a_inv, sa, ta);
                    Apply(a_inv, sb, tb);
                    for (int j = 0; j < 3; ++j) { a_sensor->a[j] = static_cast<float>(ta[j]); a_sensor->b[j] = static_cast<float>(tb[j]); }
                    a_sensor->r  = cs[i].r * a_sInv;
                    a_sensor->ok = true;
                }
                if (cd->mouthGate & CapsuleDescriptor::kMgLipUpper) row[i] = 0;
                else if (cd->mouthGate & CapsuleDescriptor::kMgLipLower) row[i] = 1;
                else continue;
                double pa[3] = { cs[i].a[0], cs[i].a[1], cs[i].a[2] }, pb[3] = { cs[i].b[0], cs[i].b[1], cs[i].b[2] }, la[3], lb[3];
                Apply(a_inv, pa, la);
                Apply(a_inv, pb, lb);
                const bool aFront = la[1] >= lb[1];
                for (int j = 0; j < 3; ++j) {
                    fa[i][j] = static_cast<float>(aFront ? la[j] : lb[j]);
                    fb[i][j] = static_cast<float>(aFront ? lb[j] : la[j]);
                }
                fr[i] = cs[i].r * a_sInv;
            }
            auto d2 = [&](int k, int i) {
                float s = 0.f;
                if (LM::g_lipV2) {
                    for (int j = 0; j < 3; ++j) {
                        const float t = 0.5f * (LM::CapA(k)[j] + LM::CapB(k)[j]), x = 0.5f * (fa[i][j] + fb[i][j]);
                        s += (x - t) * (x - t);
                    }
                    return s;
                }
                for (int j = 0; j < 3; ++j) s += (fa[i][j] - LM::Tables::kRest[k][j]) * (fa[i][j] - LM::Tables::kRest[k][j]);
                return s;
            };
            int ok = 0;
            for (int k = 0; k < LM::kLipBones; ++k) {
                int best = -1;
                for (int i = 0; i < nc; ++i)
                    if (row[i] == LM::Tables::kRow[k] && (best < 0 || d2(k, i) < d2(k, best))) best = i;
                if (best < 0 || !(d2(k, best) < 1.f)) continue;
                int back = -1;
                for (int m = 0; m < LM::kLipBones; ++m)
                    if (LM::Tables::kRow[m] == row[best] && (back < 0 || d2(m, best) < d2(back, best))) back = m;
                if (back != k) continue;
                a_caps[k].ok = true;
                for (int j = 0; j < 3; ++j) { a_caps[k].a[j] = fa[best][j]; a_caps[k].b[j] = fb[best][j]; }
                a_caps[k].r = fr[best];
                if (a_rest) a_rest[k] = a_caps[k];
                if (a_phon > 0.f && ObjectHold::LipCapsFollowMorphOn()) {
                    float o[3];
                    LM::CapRide(k, a_phon, a_ohMax >= 0.f ? a_ohMax : ObjectHold::MouthPhonemeMax(), a_aahMax >= 0.f ? a_aahMax : ObjectHold::MouthPhoneme2Max(), o);
                    if (LM::g_lipV4 && LM::IsCorner(k) && ObjectHold::LipCornerRideOn())
                        LM::CapRideCorner(k, a_phon, a_ohMax >= 0.f ? a_ohMax : ObjectHold::MouthPhonemeMax(), a_aahMax >= 0.f ? a_aahMax : ObjectHold::MouthPhoneme2Max(), o);
                    if (LM::g_lipV4 && ObjectHold::LipCornerOShapeOn()) {
                        const float ohC = a_ohMax >= 0.f ? a_ohMax : ObjectHold::MouthPhonemeMax(), aahC = a_aahMax >= 0.f ? a_aahMax : ObjectHold::MouthPhoneme2Max();
                        LM::CapRideO(k, LM::OpenOfMorph(a_phon * ohC, a_phon * aahC, ObjectHold::MouthPhonemeMax(), ObjectHold::MouthPhoneme2Max()), ObjectHold::LipOUpNextU(),
                                     ObjectHold::LipOUpEdgeU(), ObjectHold::LipODnNextU(), ObjectHold::LipODnEdgeU(), o, ObjectHold::LipOSideInU());
                    }
                    for (int j = 0; j < 3; ++j) { a_caps[k].a[j] += o[j]; a_caps[k].b[j] += o[j]; }
                    if (a_ride) for (int j = 0; j < 3; ++j) a_ride[k][j] = o[j];
                }
                ++ok;
            }
            return ok;
        }

        void LipDropFull(float a_dr[LM::kLipBones]) {
            for (int k = 0; k < LM::kLipBones; ++k) {
                float o[3]{};
                LM::CapRide(k, 1.f, ObjectHold::MouthPhonemeMax(), ObjectHold::MouthPhoneme2Max(), o);
                a_dr[k] = -o[2];
            }
        }

        void LipSensorStep(RE::Actor* a_a, LipWoman& w, const LM::LipCap* a_caps, const LM::LipCap* a_rest, const LM::LipCap* a_sens, const LM::LipProbe* a_pr, int a_np,
                           std::chrono::steady_clock::time_point a_now = {}) {
            const float nearU = ObjectHold::LipSensorNearU();
            w.sPart           = LM::LipPart(w.ds.cur);
            w.sTouch          = a_sens && LM::ProbeWithin(*a_sens, a_pr, a_np, kLipSrcMouth, 0.f);
            bool nr           = w.sTouch || (a_sens && LM::ProbeWithin(*a_sens, a_pr, a_np, kLipSrcMouth, nearU));
            for (int k = 0; k < LM::kLipBones && !nr && a_caps; ++k)
                nr = LM::ProbeWithin(a_caps[k], a_pr, a_np, kLipSrcMouth, nearU) || (a_rest && LM::ProbeWithin(a_rest[k], a_pr, a_np, kLipSrcMouth, nearU));
            w.sNear      = nr;

            if (ObjectHold::LipOpenGradedOn()) {
                const float prev = w.sOpen;

                const bool  hold = w.hvHeld >= 0 ? w.hvHeld > 0 : (w.sNear || w.sInMouth);
                if (w.hvHeld >= 0 && w.hvInner) {
                    float dr[LM::kLipBones];
                    LipDropFull(dr);
                    w.sOpenD    = LM::LowerDown(w.hvBody);
                    w.sOpenWant = PpbLips::Rule::OpenMatch(w.hvBody, dr);
                    w.sOpen     = w.sOpenWant;
                    w.sOpenHeld = false;
                    w.hvMatch   = w.sOpenWant;
                } else {
                w.hvMatch        = 0.f;
                w.sOpenD         = LM::LowerDown(w.ds.cur);
                w.sOpenWant      = LM::OpenOf(w.sOpenD, ObjectHold::LipOpenHalfU(), ObjectHold::LipOpenFullU());
                w.sOpen          = LM::OpenHold(prev, w.sOpenWant, hold);
                w.sOpenHeld      = hold && w.sOpenWant < prev;
                }
                if ((w.sOpen > 0.f || prev > 0.f || w.phon > 0.f || w.aahNow > 0.f) && a_now - w.openSaid >= std::chrono::milliseconds(500)) {
                    w.openSaid = a_now;
                    logger::info("OWNLIPS OPEN {:08X} '{}': PPB's push on her lower lip d {:.2f} u -> asks a {:.2f} | the opening a {:.2f} {} | his probe near her lips / the sensor {} "
                                 "(lipSensorNearU {:.2f}), the gate holds his finger in her mouth {} | half at lipOpenHalfU {:.2f}, full at lipOpenFullU {:.2f} | the morph now Oh "
                                 "{:.2f} x {:.2f}, BigAah {:.2f}",
                                 a_a->GetFormID(), w.name, w.sOpenD, w.sOpenWant, w.sOpen,
                                 w.sOpenHeld ? (w.hvHeld >= 0 ? "HELD (a Havok lip body is really pushed)" : "HELD (never drops while he is near)")
                                             : (w.sOpen < prev ? "FALLING (he left)" : (w.sOpen > prev ? "rising" : "steady")),
                                 w.sNear ? "YES" : "no", ObjectHold::LipSensorNearU(), w.sInMouth ? "YES" : "no", ObjectHold::LipOpenHalfU(), ObjectHold::LipOpenFullU(), w.phon,
                                 ObjectHold::MouthPhonemeMax(), w.aahNow);
                    if (const float ra = ObjectHold::g_tune.lipHavokRideAll; (!std::isfinite(ra) || ra >= 0.5f) && w.hvInner)
                        logger::info("OWNLIPS RIDE {:08X} '{}': her lips ride {:.2f} of the opening (what PPB writes past her lower-lip body's own {:.2f}: never cancelled) "
                                     "[lipHavokRideAll 1]", a_a->GetFormID(), w.name, w.hvKissRide, w.hvMatch);

                    if (const float si = ObjectHold::LipOSideInU(); si != 0.f && LM::g_lipV4 && ObjectHold::LipCornerOShapeOn() && a_caps && a_rest) {
                        std::string os;
                        for (int s = 0; s < 2; ++s) {
                            const int ku = s == 0 ? 0 : 5, kd = s == 0 ? 6 : 11;
                            if (!a_caps[ku].ok || !a_caps[kd].ok || !a_rest[ku].ok || !a_rest[kd].ok) continue;
                            float       c1[3], c2[3];
                            const float gap = LM::SegSeg(a_caps[ku].a, a_caps[ku].b, a_caps[kd].a, a_caps[kd].b, c1, c2) - a_caps[ku].r - a_caps[kd].r;
                            os += fmt::format("{}{} ride ({:+.2f} {:+.2f} {:+.2f}) {} ride ({:+.2f} {:+.2f} {:+.2f}) - their surface gap {:+.2f} u{}", os.empty() ? "" : " | ",
                                              LM::Tables::kName[ku] + 7, a_caps[ku].a[0] - a_rest[ku].a[0], a_caps[ku].a[1] - a_rest[ku].a[1], a_caps[ku].a[2] - a_rest[ku].a[2],
                                              LM::Tables::kName[kd] + 7, a_caps[kd].a[0] - a_rest[kd].a[0], a_caps[kd].a[1] - a_rest[kd].a[1], a_caps[kd].a[2] - a_rest[kd].a[2],
                                              gap, gap < 0.f ? " (OVERLAP)" : " (apart)");
                        }
                        logger::info("OWNLIPS OSIDE {:08X} '{}': lipOSideInU {:.2f} (inward {:.2f} + forward {:.2f} per u x the opening), edge drops U {:.2f} / D {:.2f} | the morph's "
                                     "opening a {:.2f} | {}",
                                     a_a->GetFormID(), w.name, si, LM::kOSideInSide, LM::kOSideInFwd, ObjectHold::LipOUpEdgeU(), ObjectHold::LipODnEdgeU(),
                                     LM::OpenOfMorph(w.phon * ObjectHold::MouthPhonemeMax(), w.aahNow, ObjectHold::MouthPhonemeMax(), ObjectHold::MouthPhoneme2Max()),
                                     os.empty() ? std::string("no side capsule matched") : os);
                    }
                }
            } else
                w.sOpen = w.sOpenD = w.sOpenWant = 0.f;

            const int st = LM::SensorStage(w.sStage, w.sPart, w.sTouch, w.sNear, ObjectHold::LipPartStartU(), ObjectHold::LipPartFullU(), ObjectHold::LipTeethFirstOn());
            if (st == w.sStage) return;
            static constexpr const char* kSt[3] = { "CLOSED", "TEETH (BigAah alone)", "FULL (Oh + BigAah)" };
            ++w.sChanges;
            logger::info("OWNLIPS SENSOR {:08X} '{}': {} -> {} | her lips parted {:.2f} u (PPB's own lip bones, never the morph; TEETH at lipPartStartU {:.2f}, FULL at "
                         "lipPartFullU {:.2f}) | his probe on her Entrance sensor {} | his probe near her lips / the sensor {} (the guard: within lipSensorNearU {:.2f} u the stage "
                         "is held) | the morph now Oh {:.2f} x {:.2f}, BigAah {:.2f} | stage changes {}",
                         a_a->GetFormID(), w.name, kSt[w.sStage < 0 || w.sStage > 2 ? 0 : w.sStage], kSt[st], w.sPart, ObjectHold::LipPartStartU(),
                         ObjectHold::LipPartFullU(), w.sTouch ? "YES" : "no", w.sNear ? "YES" : "no", nearU, w.phon, ObjectHold::MouthPhonemeMax(), w.aahNow, w.sChanges);
            w.sStage = st;
        }

        int LipWallRead(RE::Actor* a_a, const M::Xf& a_inv, float a_sInv, float a_phon, float a_ohMax, float a_aahMax, LM::LipWall a_wall[2], float a_q[LM::kLipBones][3]) {
            a_wall[0] = a_wall[1] = LM::LipWall{};
            for (int k = 0; k < LM::kLipBones; ++k) {
                const float* r = LM::Rest(k);
                float        ride[3];
                LM::CapRide(k, a_phon, a_ohMax, a_aahMax, ride);
                for (int j = 0; j < 3; ++j) a_q[k][j] = r[j] + ride[j];
            }
            bool                                 unk = false;
            const CapsuleDescriptor::FamilyDesc* nf  = CapsuleDescriptor::NewFamilyOf(a_a, &unk);
            if (!nf || unk || !nf->slots[3].children) return 0;
            const int hEnd = (std::max)(static_cast<int>(nf->slots[3].count), CapsuleDescriptor::PartAddressEnd(nf, 3));
            int       got  = 0;
            for (int c = 0; c < hEnd && got < 2; ++c) {
                const CapsuleDescriptor::ChildDesc* hr = CapsuleDescriptor::RowIn(nf, 3, false, c);
                if (!hr) continue;
                const unsigned g = hr->mouthGate;
                if ((g & CapsuleDescriptor::kMgEntryPrimary) || !(g & CapsuleDescriptor::kMgEntry)) continue;
                float A[3], B[3], r = 0.f;
                if (!BodyPartSurface::ReadCapsuleU(a_a, nf, 3, false, c, A, B, &r)) continue;
                double pa[3] = { A[0], A[1], A[2] }, pb[3] = { B[0], B[1], B[2] }, la[3], lb[3];
                Apply(a_inv, pa, la);
                Apply(a_inv, pb, lb);
                const int side = (la[0] + lb[0]) < 0.0 ? 0 : 1;
                if (a_wall[side].ok) continue;
                LM::LipWall& cw = a_wall[side];
                for (int j = 0; j < 3; ++j) { cw.a[j] = static_cast<float>(la[j]); cw.b[j] = static_cast<float>(lb[j]); }
                cw.r  = r * a_sInv;
                cw.ok = true;
                ++got;
            }
            return got;
        }

        void LipWallLine(RE::Actor* a_a, const LipWoman& w, bool a_last) {
            std::string cs;
            for (int s = 0; s < 2; ++s) {
                const LM::LipWall& c = w.wallCap[s];
                cs += fmt::format("{}her {} corner capsule {}", s ? " | " : "", s ? "+x (her right)" : "-x (her left)",
                                  c.ok ? fmt::format("A({:+.2f} {:+.2f} {:+.2f}) B({:+.2f} {:+.2f} {:+.2f}) r {:.3f}", c.a[0], c.a[1], c.a[2], c.b[0], c.b[1], c.b[2], c.r)
                                       : std::string("none (no wall that side)"));
            }
            static constexpr int kK[4] = { 0, 5, 6, 11 };
            std::string          bs;
            const LM::LipWallRec& r = w.wallLast;
            for (int i = 0; i < 4; ++i) {
                if (!r.valid[i]) { bs += fmt::format("{}{} -", bs.empty() ? "" : " | ", LM::Tables::kName[kK[i]] + 7); continue; }
                bs += fmt::format("{}{} {:+.2f} -> {:+.2f} u (cut {:.2f} u){}", bs.empty() ? "" : " | ", LM::Tables::kName[kK[i]] + 7, r.lBefore[i], r.lAfter[i], r.cut[i],
                                  r.stopped[i] ? "*" : "");
            }
            std::string ck;
            if (w.wallModeLast == 3 && w.wallCheekOn)
                for (int s = 0; s < LM::kCheekBones; ++s) {
                    const float* b0 = w.wallCheek.before[s];
                    const float* b1 = w.wallCheek.after[s];
                    ck += fmt::format("{}{} {:.2f} -> {:.2f} u{}", s ? " | " : " | the cheek bones (the corners' average -> walled at the MIDDLE; * = walled): ",
                                      LM::kCheekName[s] + 7, std::sqrt(b0[0] * b0[0] + b0[1] * b0[1] + b0[2] * b0[2]), std::sqrt(b1[0] * b1[0] + b1[1] * b1[1] + b1[2] * b1[2]),
                                      w.wallCheek.walled[s] ? "*" : "");
                }
            logger::info("OWNLIPS WALL {:08X} '{}': lipCornerWall {} (the wall at her MouthCorner capsule's {}) | {} | each corner's lateral to its capsule's axis, own motion -> "
                         "final (+ = outward; * = stopped at the wall): {} | frames stopped this touch {}{}{}",
                         a_a->GetFormID(), w.name, w.wallModeLast,
                         w.wallModeLast == 2 ? "MIDDLE (its axis)"
                                             : (w.wallModeLast == 3 ? (w.wallCheekOn ? "OUTER side (its axis + r) for the 4 corners + its MIDDLE for the 2 cheek bones = THE MIX"
                                                                                     : "OUTER side (its axis + r): mode 3 without her cheek bones = the corners as at 1")
                                                                    : "OUTER side (its axis + r)"),
                         cs, bs, w.wallStops, ck, a_last ? " - the touch's last (OWNLIPS REST)" : "");
        }

        namespace LipRecW {
            std::FILE*                            g_f = nullptr;
            std::string                           g_path;
            std::vector<std::uint8_t>             g_buf;
            std::chrono::steady_clock::time_point g_t0{}, g_flush{};
            std::uint64_t                         g_recs = 0, g_frame = 0;
            bool                                  g_failSaid = false;
            constexpr const char* kLayout =
                "PPB lip recorder v1 (B97 lane A). Little-endian. Header: 'PPBLREC1', u32 version 1, u32 layout length, layout text. Each record: u32 'LR01', u32 record bytes "
                "(all of it), f64 t_s (since the recording began), u64 frame (LipFrame's count), u32 her FormID, u32 flags (1 lipOwnTouch, 2 the v3 push, 4 the sensors, "
                "8 the corner wall read), f32 x 9 (dt, rPh, rOh, rAah, open91, phon, aahNow, sOpen, lowerDown), 12 lip capsules x (u8 ok, u8 pad x 3, f32 a[3], b[3], r) "
                "in her NPC Head's frame (u; a = the FRONT end), 2 corner walls x the same, u32 np + np probes x (i32 slot id, i32 src 0 finger 1 mouth 2 wand 3 weapon "
                "4 object, f32 a[3], b[3], r) in her head's frame, u32 nc + nc contacts x (u8 lip 0-11, u8 slot 0-15, u8 pad x 2, f32 entry normal[3], entry point[3]) "
                "= LipV2State inP / neP / c0P after the step, then the drive's output: f32 cur[12][3], u8 write[12], i32 src[12], f32 pen[12].";
            void Put(const void* a_p, std::size_t a_n) { const auto* b = static_cast<const std::uint8_t*>(a_p); g_buf.insert(g_buf.end(), b, b + a_n); }
            template <class V> void PutV(const V& a_v) { Put(&a_v, sizeof a_v); }
            void Flush() {
                if (g_f && !g_buf.empty()) { std::fwrite(g_buf.data(), 1, g_buf.size(), g_f); std::fflush(g_f); }
                g_buf.clear();
            }
            void Stop(const char* a_why) {
                if (!g_f) return;
                Flush();
                std::fclose(g_f);
                g_f = nullptr;
                logger::info("OWNLIPS LIPREC OFF: {} - {} record(s) in '{}'", a_why, g_recs, g_path);
            }
            bool Open() {
                if (g_f) return true;
                auto dir = SKSE::log::log_directory();
                if (!dir) {
                    if (!g_failSaid) { g_failSaid = true; logger::warn("OWNLIPS LIPREC NOT started - the SKSE log folder is unknown [lipRec 1]"); }
                    return false;
                }
                std::time_t now = std::time(nullptr);
                std::tm     tm{};
                localtime_s(&tm, &now);
                char stamp[32] = {};
                std::strftime(stamp, sizeof stamp, "%Y%m%d_%H%M%S", &tm);
                std::filesystem::path p = *dir / fmt::format("PPB_liprec_{}.bin", stamp);
                std::error_code       ec;
                for (int n = 2; std::filesystem::exists(p, ec); ++n) p = *dir / fmt::format("PPB_liprec_{}_{}.bin", stamp, n);
                std::FILE* f = nullptr;
                if (_wfopen_s(&f, p.c_str(), L"wb") != 0 || !f) {
                    if (!g_failSaid) { g_failSaid = true; logger::warn("OWNLIPS LIPREC NOT started - the file could not be opened [lipRec 1]"); }
                    return false;
                }
                g_f      = f;
                g_path   = p.string();
                g_recs   = 0;
                g_t0     = std::chrono::steady_clock::now();
                g_flush  = g_t0;
                g_buf.clear();
                g_buf.reserve(1u << 20);
                const std::uint32_t ver = 1, len = static_cast<std::uint32_t>(std::strlen(kLayout));
                Put("PPBLREC1", 8);
                PutV(ver);
                PutV(len);
                Put(kLayout, len);
                Flush();
                logger::info("OWNLIPS LIPREC ON: every frame the lip drive works on a woman -> '{}' (TEST ONLY: lipRec 1 while a test script runs) [lipRec 1]", g_path);
                return true;
            }

            bool Tick() {
                ++g_frame;
                const bool want = ObjectHold::LipRecOn() && TestSeq::Running();
                if (!want) {
                    if (g_f) Stop(ObjectHold::LipRecOn() ? "the test script ended" : "lipRec 0");
                    return false;
                }
                if (!Open()) return false;
                const auto now = std::chrono::steady_clock::now();
                if (now - g_flush >= std::chrono::seconds(1)) { g_flush = now; Flush(); }
                return true;
            }
            void PutCap(bool a_ok, const float a_a[3], const float a_b[3], float a_r) {
                const std::uint8_t ok[4] = { static_cast<std::uint8_t>(a_ok ? 1 : 0), 0, 0, 0 };
                Put(ok, 4);
                Put(a_a, 12);
                Put(a_b, 12);
                PutV(a_r);
            }
        }
        bool g_lipRecOn = false;

        int LipHavokStep(LM::LipDriveState& a_s, const LipHavokOut& a_hv, bool a_write[LM::kLipBones], int a_src[LM::kLipBones], float a_pen[LM::kLipBones]) {
            int n = 0;
            for (int k = 0; k < LM::kLipBones; ++k) {
                for (int j = 0; j < 3; ++j) a_s.cur[k][j] = std::isfinite(a_hv.off[k][j]) ? a_hv.off[k][j] : 0.f;
                const bool rest = a_s.cur[k][0] == 0.f && a_s.cur[k][1] == 0.f && a_s.cur[k][2] == 0.f;
                a_write[k]      = !rest || a_s.off[k];
                a_s.off[k]      = !rest;
                a_src[k]        = a_hv.src[k];
                a_pen[k]        = std::isfinite(a_hv.pen[k]) ? a_hv.pen[k] : 0.f;
                n              += a_write[k] ? 1 : 0;
            }
            return n;
        }

        void LipDrive(RE::Actor* a_a, LipWoman& w, const LipWp* a_wp, int a_nw, float a_dt, std::chrono::steady_clock::time_point a_now, const LipHavokOut* a_hv = nullptr) {
            w.hvHeld = a_hv ? (a_hv->held ? 1 : 0) : -1;
            w.hvInner = a_hv && a_hv->inner;
            if (a_hv)
                for (int k = 0; k < LM::kLipBones; ++k)
                    for (int j = 0; j < 3; ++j) w.hvBody[k][j] = std::isfinite(a_hv->body[k][j]) ? a_hv->body[k][j] : 0.f;

            const M::Xf H   = XfOf(w.head->world);
            const M::Xf inv = M::Inverse(H);
            if (!M::XfFinite(inv) || !(H.s > 1e-4)) return;
            const float sInv = static_cast<float>(1.0 / H.s);
            LM::LipProbe pr[40];
            int          np = 0, mask = 0;
            const double hx = H.t[0], hy = H.t[1], hz = H.t[2];
            for (int i = 0; i < a_nw && np < 40; ++i) {
                if (a_wp[i].grab && a_wp[i].grab == a_a->GetFormID()) continue;

                const double da = (a_wp[i].a[0] - hx) * (a_wp[i].a[0] - hx) + (a_wp[i].a[1] - hy) * (a_wp[i].a[1] - hy) + (a_wp[i].a[2] - hz) * (a_wp[i].a[2] - hz);
                const double db = (a_wp[i].b[0] - hx) * (a_wp[i].b[0] - hx) + (a_wp[i].b[1] - hy) * (a_wp[i].b[1] - hy) + (a_wp[i].b[2] - hz) * (a_wp[i].b[2] - hz);
                const double lim = 40.0 * H.s;
                const double seg = std::sqrt((a_wp[i].a[0] - a_wp[i].b[0]) * (a_wp[i].a[0] - a_wp[i].b[0]) + (a_wp[i].a[1] - a_wp[i].b[1]) * (a_wp[i].a[1] - a_wp[i].b[1]) +
                                             (a_wp[i].a[2] - a_wp[i].b[2]) * (a_wp[i].a[2] - a_wp[i].b[2]));
                if (std::sqrt((std::min)(da, db)) > lim + seg) continue;
                double pa[3] = { a_wp[i].a[0], a_wp[i].a[1], a_wp[i].a[2] }, pb[3] = { a_wp[i].b[0], a_wp[i].b[1], a_wp[i].b[2] }, la[3], lb[3];
                Apply(inv, pa, la);
                Apply(inv, pb, lb);
                LM::LipProbe& p = pr[np++];
                for (int j = 0; j < 3; ++j) { p.a[j] = static_cast<float>(la[j]); p.b[j] = static_cast<float>(lb[j]); }
                p.r   = a_wp[i].r * sInv;
                p.src = a_wp[i].src;
                p.id  = a_wp[i].id;
            }
            if (ObjectHold::LipApproachOn() && LM::g_lipV2) {
                w.apD = np ? LM::ApproachD(pr, np, LM::MouthO(), kLipSrcMouth) : 1e30f;
                w.apA = LM::ApproachOpen(w.apD, ObjectHold::LipApproachFarU(), ObjectHold::LipApproachNearU(), ObjectHold::LipApproachOpen());
                if (w.apA > 0.f && a_now - w.apSaid >= std::chrono::milliseconds(500)) {
                    w.apSaid = a_now;
                    logger::info("OWNLIPS APPROACH {:08X} '{}': his nearest probe {:.2f} u from her mouth -> the morph target {:.2f} (lipApproachOpen {:.2f}, {:.1f} -> {:.1f} u) | "
                                 "she talks {} (lipTalkYield {}: {}) | the morph now {:.2f}",
                                 a_a->GetFormID(), w.name, w.apD, w.apA, ObjectHold::LipApproachOpen(), ObjectHold::LipApproachFarU(), ObjectHold::LipApproachNearU(),
                                 w.talk ? "YES" : "no", ObjectHold::LipTalkYieldOn() ? 1 : 0, w.talk && ObjectHold::LipTalkYieldOn() ? "the approach yields (0)" : "-", w.phon);
                }
            } else {
                w.apD = 1e30f;
                w.apA = 0.f;
            }
            bool anyOff = false;
            for (bool o : w.ds.off) anyOff = anyOff || o;
            const bool sensOn = LM::g_lipV3 && ObjectHold::LipMouthSensorOn();
            if (sensOn && np == 0 && !anyOff) LipSensorStep(a_a, w, nullptr, nullptr, nullptr, pr, 0, a_now);
            if (np == 0 && !anyOff && !(a_hv && a_hv->any)) return;

            const bool  sRide = sensOn && w.sMode;
            const float rPh   = sRide ? ((w.phon > 0.f || w.aahNow > 0.f) ? 1.f : 0.f) : w.phon;
            const float rOh   = sRide ? w.phon * ObjectHold::MouthPhonemeMax() : ObjectHold::MouthPhonemeMax();
            const float rAah  = sRide ? w.aahNow : ObjectHold::MouthPhoneme2Max();
            LM::LipCap caps[LM::kLipBones], sensCap, restCaps[LM::kLipBones];
            float rideK[LM::kLipBones][3]{};
            w.capOk = np ? LipCaps(a_a, inv, sInv, caps, rPh, sensOn ? &sensCap : nullptr, sensOn ? restCaps : nullptr, rOh, rAah, rideK) : 0;

            bool cornerOff = false;
            for (const int k : { 0, 5, 6, 11 }) cornerOff = cornerOff || w.ds.off[k];
            const bool     cheekRd  = w.cheekOn && LM::g_lipV4 && !np && cornerOff;
            const int      wallKey  = (LM::g_lipV4 && (np || cheekRd)) ? ObjectHold::LipCornerWallMode() : 0;
            const int      wallMode = np ? LM::CornerPushMode(wallKey) : 0;
            LM::LipWall    wall[2];
            float          wallQ[LM::kLipBones][3]{};
            LM::LipWallRec wallRec{};
            const bool     wallRd = wallMode || (cheekRd && wallKey == 3);
            if (wallRd) LipWallRead(a_a, inv, sInv, rPh, rOh, rAah, wall, wallQ);
            bool  wr[LM::kLipBones];
            int   src[LM::kLipBones];
            float pen[LM::kLipBones];
            const bool v2p = ObjectHold::LipPushV2On();

            const bool v3p      = LM::g_lipV3 && ObjectHold::LipPushV3On();

            const bool dir4     = v3p && LM::g_lipV4 && ObjectHold::LipDirV4On();
            const bool share4   = v3p && ObjectHold::LipShareV4On();

            const bool follow7  = v3p && ObjectHold::LipTouchFollowOn();
            const bool slide7   = v3p && ObjectHold::LipSlideDirOn();

            const float cDeg9   = v3p ? ObjectHold::LipCornerDirDeg() : 0.f;
            const float cShare9 = v3p ? ObjectHold::LipCornerShare() : 0.f;
            const bool  cPair9  = v3p && ObjectHold::LipCornerPairOn();
            const bool  cSkin90 = v3p && ObjectHold::LipCornerAlongSkinOn();

            const float open91  = (v3p && (ObjectHold::LipOpenGradedOn() || ObjectHold::LipCornerOShapeOn()))
                                      ? LM::OpenOfMorph(rPh * rOh, rPh * rAah, ObjectHold::MouthPhonemeMax(), ObjectHold::MouthPhoneme2Max())
                                      : -1.f;

            const bool own96    = v3p && ObjectHold::LipOwnTouchOn();
            int        seamDrop = 0;
            const int  nW3      = a_hv ? LipHavokStep(w.ds, *a_hv, wr, src, pen)
                                : (dir4 || share4 || follow7 || slide7 || cShare9 > 0.f || cPair9 || cSkin90 || open91 >= 0.f) ? LM::LipDriveStepV4(w.ds, w.v2, caps, pr, np, a_dt, ObjectHold::LipRiseMs(), ObjectHold::LipFallMs(), ObjectHold::LipUpShare(),
                                                                     ObjectHold::LipDownShare(), ObjectHold::LipNeighbourK(), dir4, share4, ObjectHold::LipShareK(), rPh,
                                                                     rOh, rAah, wr, src, pen, &seamDrop, w.sOwn, follow7 ? rideK : nullptr, slide7, cDeg9, cShare9, cPair9, cSkin90, open91,
                                                                     wallMode ? wall : nullptr, wallMode, wallQ, &wallRec, own96)
                                 : v3p ? LM::LipDriveStepV3(w.ds, w.v2, caps, pr, np, a_dt, ObjectHold::LipRiseMs(), ObjectHold::LipFallMs(), ObjectHold::LipUpShare(),
                                                           ObjectHold::LipDownShare(), ObjectHold::LipNeighbourK(), rPh, rOh,
                                                           rAah, wr, src, pen, &seamDrop)
                                      : 0;
            w.v3Drop += seamDrop;
            const int  nW  = (v3p || a_hv) ? nW3 : v2p ? LM::LipDriveStepV2(w.ds, w.v2, caps, pr, np, a_dt, ObjectHold::LipRiseMs(), ObjectHold::LipFallMs(), ObjectHold::LipFwdShare(),
                                                       ObjectHold::LipNeighbourK(), wr, src, pen)
                                 : LM::LipDriveStep(w.ds, caps, pr, np, a_dt, ObjectHold::LipRiseMs(), ObjectHold::LipFallMs(), wr, src, pen);

            float        cheekT[LM::kCheekBones][3]{};
            bool         cheekW[LM::kCheekBones]{};
            LM::CheekRec cheekRec{};
            if (w.cheekOn) {

                const float cav = ObjectHold::g_tune.lipHavokCheekAvg;
                const bool  cw3 = wallKey == 3 && wallRd && !(a_hv && std::isfinite(cav) && cav >= 0.5f);
                LM::CheekOffset(cw3 ? 3 : 0, cw3 ? wall : nullptr, cw3 ? wallQ : nullptr, w.ds.cur, cheekT, &cheekRec);
                for (int s = 0; s < LM::kCheekBones; ++s) cheekW[s] = LM::CheekWrite(w.cheekOff[s], cheekT[s]);
            }
            const bool cheekAny = cheekW[0] || cheekW[1];
            w.pushed = 0;
            for (int k = 0; k < LM::kLipBones; ++k) {
                if (src[k] >= 0) { ++w.pushed; mask |= 1 << src[k]; w.maxPen = (std::max)(w.maxPen, pen[k]); }
            }
            w.srcMask |= mask;
            if (nW > 0 || cheekAny) {

                for (int k = 0; k < LM::kLipBones; ++k)
                    if (wr[k] && !SameXf(w.bone[k]->local, w.last[k])) {
                        w.foreign = true;
                        w.ok      = false;
                        logger::warn("OWNLIPS FOREIGN {:08X} '{}': {}'s local is not what PPB last wrote (t {:.4f} {:.4f} {:.4f} s {:.4f}) - another writer: PPB stands down on "
                                     "her lips (no further write)",
                                     a_a->GetFormID(), w.name, LM::Tables::kName[k], w.bone[k]->local.translate.x, w.bone[k]->local.translate.y,
                                     w.bone[k]->local.translate.z, w.bone[k]->local.scale);
                        return;
                    }
                for (int s = 0; s < LM::kCheekBones; ++s)
                    if (cheekW[s] && !SameXf(w.cheek[s]->local, w.cheekLast[s])) {
                        w.foreign = true;
                        w.ok      = false;
                        logger::warn("OWNLIPS FOREIGN {:08X} '{}': {}'s local is not what PPB last wrote (t {:.4f} {:.4f} {:.4f} s {:.4f}) - another writer: PPB stands down on "
                                     "her lips (no further write)",
                                     a_a->GetFormID(), w.name, LM::kCheekName[s], w.cheek[s]->local.translate.x, w.cheek[s]->local.translate.y,
                                     w.cheek[s]->local.translate.z, w.cheek[s]->local.scale);
                        return;
                    }
                RE::NiUpdateData ud{};
                for (int k = 0; k < LM::kLipBones; ++k) {
                    if (!wr[k]) continue;
                    RE::NiTransform x = LipRest(k);
                    x.translate.x += w.ds.cur[k][0];
                    x.translate.y += w.ds.cur[k][1];
                    x.translate.z += w.ds.cur[k][2];
                    w.bone[k]->local = x;
                    w.bone[k]->UpdateDownwardPass(ud, 0);
                    w.last[k] = x;
                }
                for (int s = 0; s < LM::kCheekBones; ++s) {
                    if (!cheekW[s]) continue;
                    RE::NiTransform x = CheekRestXf(s);
                    x.translate.x += cheekT[s][0];
                    x.translate.y += cheekT[s][1];
                    x.translate.z += cheekT[s][2];
                    w.cheek[s]->local = x;
                    w.cheek[s]->UpdateDownwardPass(ud, 0);
                    w.cheekLast[s] = x;
                    ++w.cheekWrites;
                }
                if (nW > 0) {
                    w.writes += static_cast<std::uint64_t>(nW);
                    w.winWrites += static_cast<std::uint64_t>(nW);
                    w.touchWrites += static_cast<std::uint64_t>(nW);
                    ++w.winFrames;
                }
            }
            w.lowerDown = LM::LowerDown(w.ds.cur);
            if (ObjectHold::LipCornerLogOn() && a_now - w.cornerSaid >= std::chrono::milliseconds(500)) {
                bool cOff = false;
                for (const int k : { 0, 5, 6, 11 }) cOff = cOff || w.ds.off[k];
                if (cOff) {
                    w.cornerSaid = a_now;
                    std::string cs;
                    for (const int k : { 0, 6, 5, 11 }) {
                        const float* c = w.ds.cur[k];
                        cs += fmt::format("{}{} at ({:+.2f} {:+.2f}) own ({:+.2f} {:+.2f}){}", cs.empty() ? "" : " | ", LM::Tables::kName[k] + 7, c[0], c[2], w.sOwn[k][0],
                                          w.sOwn[k][2], src[k] >= 0 ? fmt::format(" by {} pen {:.2f}", kLipSrcName[src[k] < 5 ? src[k] : 0], pen[k]) : std::string(" (pair / share)"));
                    }
                    logger::info("OWNLIPS CORNER {:08X} '{}': {} | lipCornerRide {} lipCornerDirDeg {:.0f} lipCornerShare {:.2f} lipCornerPair {} (lipDirV4 {}) | the morph Oh {:.2f} "
                                 "BigAah {:.2f} | seam drops this touch {}",
                                 a_a->GetFormID(), w.name, cs, ObjectHold::LipCornerRideOn() ? 1 : 0, cDeg9, cShare9, cPair9 ? 1 : 0, dir4 ? 1 : 0, rOh * rPh,
                                 rAah * rPh, w.v3Drop);
                }
            }
            if (sensOn) LipSensorStep(a_a, w, caps, restCaps, &sensCap, pr, np, a_now);
            if (g_lipRecOn) {
                namespace R = LipRecW;
                const std::size_t at = R::g_buf.size();
                const std::uint32_t tag = 0x3130524Cu;
                std::uint32_t       bytes = 0;
                R::PutV(tag);
                R::PutV(bytes);
                R::PutV(std::chrono::duration<double>(a_now - R::g_t0).count());
                R::PutV(R::g_frame);
                R::PutV(static_cast<std::uint32_t>(a_a->GetFormID()));
                R::PutV(static_cast<std::uint32_t>((own96 ? 1u : 0u) | (v3p ? 2u : 0u) | (sensOn ? 4u : 0u) | (wallRd ? 8u : 0u)));
                const float sc[9] = { a_dt, rPh, rOh, rAah, open91, w.phon, w.aahNow, w.sOpen, w.lowerDown };
                R::Put(sc, sizeof sc);
                for (int k = 0; k < LM::kLipBones; ++k) R::PutCap(caps[k].ok, caps[k].a, caps[k].b, caps[k].r);
                for (int s = 0; s < 2; ++s) R::PutCap(wallRd && wall[s].ok, wall[s].a, wall[s].b, wall[s].r);
                R::PutV(static_cast<std::uint32_t>(np));
                for (int i = 0; i < np; ++i) {
                    R::PutV(static_cast<std::int32_t>(pr[i].id));
                    R::PutV(static_cast<std::int32_t>(pr[i].src));
                    R::Put(pr[i].a, 12);
                    R::Put(pr[i].b, 12);
                    R::PutV(pr[i].r);
                }
                std::uint32_t nc = 0;
                for (int k = 0; k < LM::kLipBones; ++k)
                    for (int s = 0; s < LM::kLipSlots; ++s) nc += w.v2.inP[k][s] ? 1u : 0u;
                R::PutV(nc);
                for (int k = 0; k < LM::kLipBones; ++k)
                    for (int s = 0; s < LM::kLipSlots; ++s) {
                        if (!w.v2.inP[k][s]) continue;
                        const std::uint8_t ks[4] = { static_cast<std::uint8_t>(k), static_cast<std::uint8_t>(s), 0, 0 };
                        R::Put(ks, 4);
                        R::Put(w.v2.neP[k][s], 12);
                        R::Put(w.v2.c0P[k][s], 12);
                    }
                R::Put(w.ds.cur, sizeof w.ds.cur);
                for (int k = 0; k < LM::kLipBones; ++k) R::PutV(static_cast<std::uint8_t>(wr[k] ? 1 : 0));
                for (int k = 0; k < LM::kLipBones; ++k) R::PutV(static_cast<std::int32_t>(src[k]));
                R::Put(pen, sizeof pen);
                bytes = static_cast<std::uint32_t>(R::g_buf.size() - at);
                std::memcpy(R::g_buf.data() + at + 4, &bytes, 4);
                ++R::g_recs;
            }
            bool off = false;
            for (bool o : w.ds.off) off = off || o;
            if (off && !w.touching) {
                w.touching    = true;
                w.touchT0     = a_now;
                w.touchWrites = static_cast<std::uint64_t>(nW);
                w.srcMask     = mask;
                w.maxPen      = 0.f;
                w.driveSaid   = {};
                w.firstSaid   = false;
                w.v3Drop      = 0;
                w.wallStops   = 0;
            }
            if (wallRd) {
                bool stop = false;
                for (const bool s : wallRec.stopped) stop = stop || s;
                if (w.cheekOn && wallKey == 3) stop = stop || cheekRec.walled[0] || cheekRec.walled[1];
                if (stop) {
                    ++w.wallStops;
                    w.wallLast     = wallRec;
                    w.wallCap[0]   = wall[0];
                    w.wallCap[1]   = wall[1];
                    w.wallModeLast = wallKey == 3 ? 3 : wallMode;
                    w.wallCheek    = cheekRec;
                    w.wallCheekOn  = w.cheekOn;
                    if (a_now - w.wallSaid >= std::chrono::milliseconds(500)) {
                        w.wallSaid = a_now;
                        LipWallLine(a_a, w, false);
                    }
                }
            }
            if (w.touching && !w.firstSaid && (v2p || v3p)) {
                int   kf = -1;
                float lf = 0.f;
                for (int k = 0; k < LM::kLipBones; ++k) {
                    const float* c = w.ds.cur[k];
                    const float  l = std::sqrt(c[0] * c[0] + c[1] * c[1] + c[2] * c[2]);
                    if (l >= 0.05f && l > lf) { lf = l; kf = k; }
                }
                if (kf >= 0) {
                    w.firstSaid = true;
                    float dp = 0.f;
                    for (int k = 0; k < LM::kLipBones; ++k) dp = (std::max)(dp, pen[k]);
                    logger::info("OWNLIPS FIRST {:08X} '{}': {} moved {:.2f} u - the probe's depth into its lip capsule then {:.2f} u (r {:.2f}) | the morph {:.2f}{}",
                                 a_a->GetFormID(), w.name, LM::Tables::kName[kf] + 7, lf, dp, caps[kf].ok ? caps[kf].r : 0.f, w.phon,
                                 src[kf] < 0 ? " (moved by its neighbour)" : "");
                }
            }
            if (w.touching && off && a_now - w.driveSaid >= std::chrono::milliseconds(500)) {
                w.driveSaid = a_now;
                std::string bs;
                for (int k = 0; k < LM::kLipBones; ++k) {
                    const float* c = w.ds.cur[k];
                    const float  l = std::sqrt(c[0] * c[0] + c[1] * c[1] + c[2] * c[2]);
                    if (l > 0.f && (v2p || v3p))
                        bs += fmt::format("{}{} dn {:+.2f} fw {:+.2f} sd {:+.2f}{}", bs.empty() ? "" : " ", LM::Tables::kName[k] + 7, -c[2], c[1], c[0], src[k] >= 0 ? "*" : "");
                    else if (l > 0.f) bs += fmt::format("{}{} {:.2f}{}", bs.empty() ? "" : " ", LM::Tables::kName[k] + 7, l, src[k] >= 0 ? "*" : "");
                }
                std::string ss;
                for (int s = 0; s < 5; ++s)
                    if (w.srcMask & (1 << s)) ss += fmt::format("{}{}", ss.empty() ? "" : "+", kLipSrcName[s]);
                logger::info("OWNLIPS DRIVE {:08X} '{}': probes near {} | capsules matched {}/12 | pushed now {} (deepest penetration {:.2f} u) | offsets (u; * = a probe inside "
                             "its capsule now) [{}] | lower lip down {:.2f} u{} | by {} | writes this touch {}",
                             a_a->GetFormID(), w.name, np, w.capOk, w.pushed, w.maxPen, bs, w.lowerDown,
                             w.lowerDown >= ObjectHold::LipMorphDepthU() ? fmt::format(" (past {:.2f}: the mouth morph x {:.2f})", ObjectHold::LipMorphDepthU(), ObjectHold::LipMorphShare())
                                                                         : std::string(),
                             ss.empty() ? std::string("-") : ss, w.touchWrites);
                if (v3p)
                    logger::info("OWNLIPS V3 DRIVE {:08X} '{}': up / down only (the upper x lipUpShare {:.2f}, the lower x lipDownShare {:.2f}) | THE SEAM RULE: {} "
                                 "contact(s) on the other side of her lip line ignored this touch | the morph {:.2f} (her lip line rides it)",
                                 a_a->GetFormID(), w.name, ObjectHold::LipUpShare(), ObjectHold::LipDownShare(), w.v3Drop, w.phon);
                if (dir4 || share4) {
                    std::string vs;
                    for (int k = 0; k < LM::kLipBones; ++k) {
                        const float* c = w.ds.cur[k];
                        if (c[0] == 0.f && c[2] == 0.f && w.sOwn[k][0] == 0.f && w.sOwn[k][2] == 0.f) continue;
                        vs += fmt::format("{}{} own ({:+.2f} {:+.2f}) now ({:+.2f} {:+.2f})", vs.empty() ? "" : " ", LM::Tables::kName[k] + 7, w.sOwn[k][0], w.sOwn[k][2],
                                          c[0], c[2]);
                    }
                    logger::info("OWNLIPS V4 DRIVE {:08X} '{}': lipDirV4 {} ({}) | lipShareV4 {} ({}) | per bone its OWN motion (x her side, z up) -> now: [{}]",
                                 a_a->GetFormID(), w.name, dir4 ? 1 : 0, dir4 ? "his directions: the centres up / down, the next up / down + out, the far sideways + up / down"
                                                                             : "straight up / down (B85)",
                                 share4 ? 1 : 0, share4 ? fmt::format("x {:.2f} of the most-moved neighbour's whole vector, the larger along it - never added", ObjectHold::LipShareK())
                                                        : fmt::format("B85's scalar x {:.2f}", ObjectHold::LipNeighbourK()),
                                 vs);
                }
                if (v3p) {
                    std::string ts;
                    int         nT = 0;
                    for (int k = 0; k < LM::kLipBones; ++k) {
                        std::string ps;
                        for (int s = 0; s < LM::kLipSlots; ++s)
                            if (w.v2.inP[k][s]) {
                                std::string nums;
                                for (int i = 0; i < np && caps[k].ok; ++i)
                                    if (pr[i].id == s) {
                                        const LM::LipContactNums c = LM::LipContactRead(caps[k], pr[i], w.v2.neP[k][s], w.v2.c0P[k][s]);
                                        nums = fmt::format(" d {:.2f} along {:+.2f} side {:.2f}{}", c.depth, c.along, c.side, c.past ? " PAST" : "");
                                        break;
                                    }
                                ps += fmt::format("{}{}{}", ps.empty() ? "" : "+", LM::LipSlotName(s), nums);
                                ++nT;
                            }
                        if (!own96 && w.v2.inC[k]) ps = "one contact";
                        if (!ps.empty()) ts += fmt::format("{}{} [{}]", ts.empty() ? "" : " ", LM::Tables::kName[k] + 7, ps);
                    }
                    logger::info("OWNLIPS OWNTOUCH {:08X} '{}': lipOwnTouch {} ({}) | contacts on now{} (d = its depth, along = from its entry point along its entry normal: + the side "
                                 "it came in, 0 the lip's middle, PAST = beyond the far side; side = off its entry line; u): [{}]", a_a->GetFormID(), w.name, own96 ? 1 : 0,
                                 own96 ? "each finger its own touch: a lip is pushed only by a probe that came into its capsule"
                                       : "B95: one contact per lip, any probe inside its slab counts",
                                 own96 ? fmt::format(" ({} by probe)", nT) : std::string(), ts);
                }
                if (w.cheekOn) {
                    const auto len = [](const float* v) { return std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]); };
                    logger::info("OWNLIPS CHEEK {:08X} '{}': lipCornerWall {} ({}) | CL (her -x: U1 + D1) at ({:+.2f} {:+.2f} {:+.2f}) u, the plain average {:.2f} u{} | CR (her +x: "
                                 "U6 + D6) at ({:+.2f} {:+.2f} {:+.2f}) u, the plain average {:.2f} u{} | cheek writes {}",
                                 a_a->GetFormID(), w.name, wallKey, wallKey == 3 ? "THE MIX: walled at the MIDDLE" : "the plain average = B94's skin", cheekT[0][0],
                                 cheekT[0][1], cheekT[0][2], len(cheekRec.before[0]), cheekRec.walled[0] ? " (walled)" : "", cheekT[1][0], cheekT[1][1], cheekT[1][2],
                                 len(cheekRec.before[1]), cheekRec.walled[1] ? " (walled)" : "", w.cheekWrites);
                }
            }
            if (w.touching && !off) {
                w.touching = false;
                int exact  = 0;
                for (int k = 0; k < LM::kLipBones; ++k) exact += SameXf(w.bone[k]->local, LipRest(k)) ? 1 : 0;
                int cexact = 0;
                if (w.cheekOn)
                    for (int s = 0; s < LM::kCheekBones; ++s) cexact += SameXf(w.cheek[s]->local, CheekRestXf(s)) ? 1 : 0;
                logger::info("OWNLIPS REST {:08X} '{}': back at rest - {}/12 locals = the rest bit for bit (each written once at rest: the restore) | this touch {} write(s) over "
                             "{:.2f} s | writes stopped{}",
                             a_a->GetFormID(), w.name, exact, w.touchWrites, std::chrono::duration<double>(a_now - w.touchT0).count(),
                             w.cheekOn ? fmt::format(" | the cheek bones {}/2 at their rest bit for bit (cheek writes {})", cexact, w.cheekWrites) : std::string());
                if (w.wallStops) LipWallLine(a_a, w, true);
            }
        }

        void LipSceneHome(RE::Actor* a_a, LipWoman& w) {
            RE::NiUpdateData ud{};
            int              n = 0, left = 0;
            for (int k = 0; k < LM::kLipBones; ++k)
                if (w.ds.off[k] && w.bone[k]) {
                    if (!SameXf(w.bone[k]->local, w.last[k])) { ++left; continue; }
                    w.bone[k]->local = LipRest(k);
                    w.bone[k]->UpdateDownwardPass(ud, 0);
                    w.last[k] = w.bone[k]->local;
                    ++n;
                }
            for (int s = 0; s < LM::kCheekBones; ++s)
                if (w.cheekOff[s] && w.cheek[s]) {
                    if (!SameXf(w.cheek[s]->local, w.cheekLast[s])) { ++left; continue; }
                    w.cheek[s]->local = CheekRestXf(s);
                    w.cheek[s]->UpdateDownwardPass(ud, 0);
                    w.cheekLast[s] = w.cheek[s]->local;
                    ++w.cheekWrites;
                    ++n;
                }
            w.writes += static_cast<std::uint64_t>(n);
            w.winWrites += static_cast<std::uint64_t>(n);
            if (n) ++w.winFrames;
            w.ds = LM::LipDriveState{};
            w.v2 = LM::LipV2State{};
            for (bool& o : w.cheekOff) o = false;
            for (auto& o : w.sOwn) o[0] = o[1] = o[2] = 0.f;
            for (auto& o : w.hvBody) o[0] = o[1] = o[2] = 0.f;
            w.touching = w.hvOwned = w.hvKiss = w.hvInner = false;
            w.hvHeld   = -1;
            w.sStage   = 0;
            w.sTouch = w.sNear = w.sInMouth = w.sOpenHeld = false;
            w.sPart = w.sOpen = w.sOpenD = w.sOpenWant = w.phon = w.aahNow = w.hvMatch = w.hvKissRide = w.lowerDown = w.apA = 0.f;
            w.apD       = 1e30f;
            w.sceneDown = true;
            logger::info("OWNLIPS SCENE {:08X} '{}': her own OStim / SexLab scene has her lips - {} bone(s) put home now{}, her touch memory and her opening forgotten; PPB writes none of her lip or cheek bones until it ends "
                         "[scenePerActor 1]", a_a->GetFormID(), w.name, n, left ? fmt::format(", {} left as somebody else wrote them", left) : std::string());
        }
        void LipFrame() {
            const auto now = std::chrono::steady_clock::now();
            float      dt  = g_lipT.time_since_epoch().count() ? std::chrono::duration<float>(now - g_lipT).count() : 1.f / 90.f;
            g_lipT         = now;
            ++g_lipFrames;
            if (!(dt > 0.f)) dt = 0.f;
            if (dt > 0.1f) dt = 0.1f;
            g_lipRecOn = LipRecW::Tick();
            if (!LipFilesAny()) return;
            auto* pl     = RE::ProcessLists::GetSingleton();
            auto* player = RE::PlayerCharacter::GetSingleton();
            if (!pl || !player) return;
            LipWp     wp[40];
            const int nw = LipProbesWorld(wp, 40);
            const RE::NiPoint3 pp = player->GetPosition();
            for (auto& h : pl->highActorHandles) {
                auto       ap = h.get();
                RE::Actor* a  = ap.get();
                if (!a || !AdultWoman(a)) continue;
                RE::NiAVObject* root = a->Get3D(false);
                if (!root) continue;
                const RE::NiPoint3 p = a->GetPosition();
                if ((p.x - pp.x) * (p.x - pp.x) + (p.y - pp.y) * (p.y - pp.y) + (p.z - pp.z) * (p.z - pp.z) > kLipNearU * kLipNearU) continue;
                auto& w = g_lw[a->GetFormID()];
                w.seen  = now;
                if (w.name.empty()) w.name = a->GetName() ? a->GetName() : "";
                if (w.root != root || now - w.checked >= std::chrono::milliseconds(w.ok ? 5000 : 1000)) {
                    w.checked = now;
                    LipCheck(a, w, root);
                }
                if (!w.ok || w.foreign) continue;
                if (!w.inRange) { w.inRange = true; w.winT0 = now; w.winWrites = w.winFrames = 0; }

                const bool own = PpbLips::Owns(a->GetFormID());
                if (!own && SceneGate::ExtraActorStandsDown(a)) {
                    if (!w.sceneDown) LipSceneHome(a, w);
                } else if (own)
                    w.hvOwned = true;
                else {
                    if (w.sceneDown) {
                        w.sceneDown = false;
                        logger::info("OWNLIPS SCENE {:08X} '{}': her scene is over - her lips are PPB's again", a->GetFormID(), w.name);
                    }
                    if (w.hvOwned) {
                        w.v2      = LM::LipV2State{};
                        w.hvOwned = false;
                    }
                    LipDrive(a, w, wp, nw, dt, now);
                }
                if (now - w.winT0 >= std::chrono::seconds(10)) {
                    logger::info("OWNLIPS WRITE {:08X} '{}': {} lip write(s) in the last {:.0f} s ({} frame(s) wrote) - written ONLY while a probe is inside a lip capsule or easing "
                                 "back; her talk / expressions never write",
                                 a->GetFormID(), w.name, w.winWrites, std::chrono::duration<double>(now - w.winT0).count(), w.winFrames);
                    w.winT0     = now;
                    w.winWrites = w.winFrames = 0;
                }
            }
            for (auto it = g_lw.begin(); it != g_lw.end();) {

                auto* const ra      = it->second.seen != now ? RE::TESForm::LookupByID<RE::Actor>(it->first) : nullptr;
                const bool  refused = ra && PpbApi::IsExcludedActor(ra) && ra->Get3D(false) == it->second.root;
                if (refused || now - it->second.seen >= std::chrono::seconds(10)) {
                    LipWoman& w = it->second;
                    if (w.ok && !w.foreign && w.root) {
                        RE::NiUpdateData ud{};
                        for (int k = 0; k < LM::kLipBones; ++k)
                            if (w.ds.off[k] && w.bone[k] && SameXf(w.bone[k]->local, w.last[k])) { w.bone[k]->local = LipRest(k); w.bone[k]->UpdateDownwardPass(ud, 0); }
                        for (int s = 0; s < LM::kCheekBones; ++s)
                            if (w.cheekOff[s] && w.cheek[s] && SameXf(w.cheek[s]->local, w.cheekLast[s])) { w.cheek[s]->local = CheekRestXf(s); w.cheek[s]->UpdateDownwardPass(ud, 0); }
                    }
                    LipRetire(w);
                    it = g_lw.erase(it);
                } else {
                    if (now - it->second.seen >= std::chrono::milliseconds(200)) it->second.inRange = false;
                    ++it;
                }
            }
        }
    }  // namespace

    bool LipHavokRead(RE::Actor* a_a, LipHavokIn& a_out) {
        a_out = LipHavokIn{};
        if (!a_a || Lips() <= 0 || g_level.load(std::memory_order_relaxed) < 2 || !LM::g_lipV4) return false;
        const auto it = g_lw.find(a_a->GetFormID());
        if (it == g_lw.end()) return false;
        LipWoman& w = it->second;
        if (!w.ok || w.foreign || !w.head) return false;
        const RE::NiTransform& hw = w.head->world;
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 3; ++c) a_out.R[r * 3 + c] = hw.rotate.entry[r][c];
        a_out.t[0] = hw.translate.x;
        a_out.t[1] = hw.translate.y;
        a_out.t[2] = hw.translate.z;
        a_out.s    = hw.scale;
        bool fin   = std::isfinite(a_out.s) && a_out.s > 1e-4f;
        for (float v : a_out.R) fin = fin && std::isfinite(v);
        for (float v : a_out.t) fin = fin && std::isfinite(v);
        if (!fin) return false;

        const bool  sensOn = LM::g_lipV3 && ObjectHold::LipMouthSensorOn();
        const bool  sRide  = sensOn && w.sMode;
        const float rPh    = sRide ? ((w.phon > 0.f || w.aahNow > 0.f) ? 1.f : 0.f) : w.phon;
        const float rOh    = sRide ? w.phon * ObjectHold::MouthPhonemeMax() : ObjectHold::MouthPhonemeMax();
        const float rAah   = sRide ? w.aahNow : ObjectHold::MouthPhoneme2Max();
        for (int k = 0; k < LM::kLipBones; ++k) {
            float o[3] = { 0.f, 0.f, 0.f };
            if (rPh > 0.f && ObjectHold::LipCapsFollowMorphOn()) {
                LM::CapRide(k, rPh, rOh, rAah, o);
                if (LM::IsCorner(k) && ObjectHold::LipCornerRideOn()) LM::CapRideCorner(k, rPh, rOh, rAah, o);
                if (ObjectHold::LipCornerOShapeOn())
                    LM::CapRideO(k, LM::OpenOfMorph(rPh * rOh, rPh * rAah, ObjectHold::MouthPhonemeMax(), ObjectHold::MouthPhoneme2Max()), ObjectHold::LipOUpNextU(),
                                 ObjectHold::LipOUpEdgeU(), ObjectHold::LipODnNextU(), ObjectHold::LipODnEdgeU(), o, ObjectHold::LipOSideInU());
            }
            for (int j = 0; j < 3; ++j) a_out.ride[k][j] = std::isfinite(o[j]) ? o[j] : 0.f;
        }

        if (const float io = ObjectHold::g_tune.lipHavokInnerOnly; !std::isfinite(io) || io >= 0.5f) {
            const float written = rPh > 0.f ? LM::OpenOfMorph(rPh * rOh, rPh * rAah, ObjectHold::MouthPhonemeMax(), ObjectHold::MouthPhoneme2Max()) : 0.f;
            const bool  kiss    = w.hvKiss && g_lipFrames - w.hvKissFrame <= 2;

            const bool  rides   = PpbLips::RidesOpening(a_a->GetFormID(), ObjectHold::g_tune.lipHavokRideAll, w.hvMatch);
            w.hvKissRide        = PpbLips::Rule::KissRide(w.hvKissRide, written, w.hvMatch, kiss || rides);
            float share         = written > 1e-4f ? w.hvKissRide / written : 0.f;
            if (!(share >= 0.f)) share = 0.f;
            if (share > 1.f) share = 1.f;
            for (int k = 0; k < LM::kLipBones; ++k) {
                float sk[3] = { 0.f, 0.f, 0.f };
                if (rPh > 0.f) {
                    LM::CapRide(k, rPh, rOh, rAah, sk);
                    if (LM::IsCorner(k) && ObjectHold::LipCornerRideOn()) LM::CapRideCorner(k, rPh, rOh, rAah, sk);
                }
                for (int j = 0; j < 3; ++j) {
                    a_out.ride[k][j] *= share;
                    a_out.cancel[k][j] = std::isfinite(sk[j]) ? (1.f - share) * sk[j] : 0.f;
                }
            }
            a_out.kissShare = share;
            a_out.inner     = true;
        } else
            w.hvKissRide = 0.f;
        bool off = false;
        for (bool b : w.ds.off) off = off || b;
        a_out.atRest = !off;
        a_out.ok     = true;
        return true;
    }
    bool LipHavokDrive(RE::Actor* a_a, const LipHavokOut& a_in, float a_dt) {
        if (!a_a || Lips() <= 0 || g_level.load(std::memory_order_relaxed) < 2) return false;
        const auto it = g_lw.find(a_a->GetFormID());
        if (it == g_lw.end()) return false;
        LipWoman& w = it->second;
        if (!w.ok || w.foreign || !w.head) return false;
        float dt = a_dt;
        if (!(dt > 0.f)) dt = 0.f;
        if (dt > 0.1f) dt = 0.1f;
        LipWp     wp[40];
        const int nw = LipProbesWorld(wp, 40);
        w.hvOwned    = true;
        LipDrive(a_a, w, wp, nw, dt, std::chrono::steady_clock::now(), &a_in);
        return true;
    }

    bool OrificeFitOf(const RE::NiAVObject* a_root, OrificeFit& a_out) {
        a_out = OrificeFit{};
        if (!g_orf || g_level.load(std::memory_order_relaxed) < 2 || !a_root) return false;
        auto*   root = const_cast<RE::NiAVObject*>(a_root);
        FileRec fr;
        int     var = -1;
        Walk3D(root, 0, [&](RE::NiAVObject* o) {
            if (var >= 0) return;
            auto* g = o->AsGeometry();
            if (!g || g->GetType().get() != RE::BSGeometry::Type::kTriShape) return;
            auto* si = g->GetGeometryRuntimeData().skinInstance.get();
            if (!si) return;
            if (FileOf(si, &fr) >= 0 && fr.nOrf > 0 && fr.orfVar >= 0 && fr.orfVar < static_cast<int>(g_omap.var.size())) var = fr.orfVar;
        });
        if (var < 0) return false;
        const POS::Variant& V = g_omap.var[static_cast<std::size_t>(var)];
        a_out.ok = true;
        Copy(a_out.tag, sizeof a_out.tag, V.tag.c_str());
        for (int j = 0; j < 3; ++j) { a_out.vag[j] = V.dVag[j]; a_out.anal[j] = V.dAnal[j]; }
        a_out.var = var;
        return true;
    }

    int OrificeBoneCount() { return g_orf ? g_omap.nBones : 0; }

    bool OrificeFrontOf(int a_n, int a_nb, std::vector<std::uint32_t>& a_pts, std::vector<float>& a_w, std::string& a_why) {
        a_pts.clear();
        a_w.clear();
        if (!g_orf) { a_why = "the orifice map is not loaded"; return false; }
        const int var = POS::VariantOf(g_omap, a_n, a_nb);
        if (var < 0) { a_why = "her body file is no topology of the orifice map"; return false; }
        int jc = -1;
        for (int j = 0; j < POS::kOuter; ++j)
            if (g_omap.outer[j] == 10) jc = j;
        if (jc < 0) { a_why = "the map lists no PPB_VgC among its outer bones"; return false; }
        for (const POS::Row& rw : g_omap.var[static_cast<std::size_t>(var)].rows)
            for (int e = 0; e < rw.na; ++e)
                if ((rw.after[e].code & 0x8000u) && static_cast<int>(rw.after[e].code & 0x7FFFu) == jc) {
                    const double w = M::HalfToDouble(rw.after[e].half);
                    if (w > 0.0 && std::isfinite(w)) { a_pts.push_back(rw.v); a_w.push_back(static_cast<float>(w)); }
                }
        if (a_pts.empty()) { a_why = "no point of her skin carries PPB_VgC in the map"; return false; }
        return true;
    }

    bool OrificeGenitalMixOf(const RE::NiAVObject* a_root, float a_mix[4][29], std::string& a_why) {
        for (int g = 0; g < 4; ++g)
            for (int k = 0; k < 29; ++k) a_mix[g][k] = 0.f;
        a_why.clear();
        OrificeFit of;
        if (!OrificeFitOf(a_root, of) || of.var < 0 || of.var >= static_cast<int>(g_omap.var.size())) { a_why = "her drawn body is no topology of the orifice map"; return false; }
        const POS::Variant& V = g_omap.var[static_cast<std::size_t>(of.var)];
        if (V.gen.empty()) { a_why = fmt::format("the orifice map (PPBORF{}) holds no genital follow for her topology {}", g_omap.version, V.tag); return false; }
        std::string miss;
        for (int g = 0; g < PpbPelvis::Rule::kGenital; ++g) {
            const POS::GenMix* gm = nullptr;
            for (const POS::GenMix& x : V.gen)
                if (x.bone == PpbPelvis::Rule::kGenitalName[g]) gm = &x;
            if (!gm) { miss += fmt::format("{}{}", miss.empty() ? "" : ", ", PpbPelvis::Rule::kGenitalName[g]); continue; }
            for (int k = 0; k < 29; ++k) a_mix[g][k] = gm->mix[k];
        }
        if (!miss.empty()) a_why = "the map's mix of her topology names no " + miss + " (not followed)";
        return true;
    }

    bool OrificeSeamOf(int a_n, int a_nb, POS::Seam& a_out, std::string& a_why) {
        a_out = POS::Seam{};
        if (!g_orf) { a_why = "the orifice map is not loaded (OWNSKIN ORIFICE OFF: pelvHavok 0 / bHavokOpenings off / the map refused)"; return false; }
        if (g_level.load(std::memory_order_relaxed) < 2) { a_why = "OwnSkin does not write her skin (sbOwnSkin below 2): no opening bone on her"; return false; }
        if (const char* w = POS::SeamOf(g_omap, a_n, a_nb, a_out)) { a_why = w; return false; }
        return true;
    }
    bool ButtOf(const RE::NiAVObject* a_root, ButtView* a_out) {
        if (!g_butt || g_level.load(std::memory_order_relaxed) < 2 || !a_root || !a_out) return false;
        *a_out    = ButtView{};
        auto* root = const_cast<RE::NiAVObject*>(a_root);
        RE::BSGeometry* geo = nullptr;
        FileRec         fr;
        int             fi = -1;
        Walk3D(root, 0, [&](RE::NiAVObject* o) {
            if (fi >= 0) return;
            auto* g = o->AsGeometry();
            if (!g || g->GetType().get() != RE::BSGeometry::Type::kTriShape) return;
            auto* si = g->GetGeometryRuntimeData().skinInstance.get();
            if (!si) return;
            const int f = FileOf(si, &fr);
            if (f >= 0 && fr.hasButt) { fi = f; geo = g; }
        });
        if (fi < 0 || !geo) return false;
        a_out->own = true;
        a_out->geo = geo;
        auto*                 si = geo->GetGeometryRuntimeData().skinInstance.get();
        const RE::NiSkinData* sd = si ? si->skinData.get() : nullptr;
        const int             nn = sd ? static_cast<int>(sd->bones) : 0;
        RE::NiAVObject*       pre[2]{};
        RE::NiAVObject*       anc[2]{};
        RE::NiAVObject*       bone[M::kButtBones]{};
        Walk3D(root, 0, [&](RE::NiAVObject* o) {
            const char* nm = PpbDecal::SafeNodeName(o);
            if (!nm) return;
            for (int s = 0; s < 2; ++s) {
                if (!pre[s] && NameIs(nm, kPreButt[s])) pre[s] = o;
                if (!anc[s] && NameIs(nm, kAnchorB[s])) anc[s] = o;
            }
            if (std::strncmp(nm, "PPB_Bt", 6) == 0)
                for (int k = 0; k < M::kButtBones; ++k)
                    if (!bone[k] && std::strcmp(nm, g_bmap.bones[k].name) == 0) bone[k] = o;
        });
        for (int ms = 0; ms < 2; ++ms) {
            ButtSide& o = a_out->side[ms == 1 ? 0 : 1];
            o.anchor    = kAnchorB[ms];
            bool ok     = true;
            if (!pre[ms] || !anc[ms]) { std::snprintf(o.why, sizeof o.why, "no '%s' / '%s' in her 3D", kPreButt[ms], kAnchorB[ms]); ok = false; }
            else if (anc[ms]->parent != pre[ms]) { std::snprintf(o.why, sizeof o.why, "'%s' does not hang under '%s'", kAnchorB[ms], kPreButt[ms]); ok = false; }
            for (int k = 0; k < M::kButtBones; ++k) {
                const auto& b = g_bmap.bones[k];
                if (b.side != ms) continue;
                const int row = b.row;
                o.name[row]   = b.name;
                o.cls[row]    = b.cls;
                o.share[row]  = fr.btShare[k];
                for (int i = 0; i < 3; ++i) { o.rest[row][i] = b.rest[i]; o.patch[row][i] = fr.btPatch[k][i]; }
                for (int i = 0; i < 3; ++i) o.skin[row][i] = b.skin[i];
                if (g_bmap.v5 && fr.btAnc) {
                    const auto& b5 = g_bmap.b5[k];
                    for (int i = 0; i < 3; ++i) {
                        o.refN[row][i] = b5.refN[i];
                        o.capD[row][i] = b5.capD[i];
                        o.capS[row][i] = b5.capS[i];
                        o.anc[row][i]  = fr.btAnc->p[k][i];
                        o.ancN[row][i] = fr.btAnc->n[k][i];
                    }
                    o.capR[row]   = b5.capR;
                    o.rim[row]    = b5.rim != 0;
                    o.hip[row]    = b5.hip != 0;
                    o.top[row]    = b5.top != 0;
                    o.ancOk[row]  = fr.btAnc->ok[k];
                    o.ancGap[row] = fr.btAnc->gapUv[k];
                    std::memcpy(o.band[row], b5.band, 4);
                    o.vert[row]  = fr.btAnc->v[k];
                    o.nRing[row] = fr.btAnc->nRing[k];
                    std::memcpy(o.ring[row], fr.btAnc->ring[k], sizeof o.ring[row]);
                }
                if (!ok) continue;
                if (!bone[k] || bone[k]->parent != anc[ms]) { std::snprintf(o.why, sizeof o.why, "'%s' is not a child of '%s' in her skeleton", b.name, kAnchorB[ms]); ok = false; }
                else if (!si || SlotBt(fr, k) >= nn || si->bones[SlotBt(fr, k)] != bone[k]) {
                    std::snprintf(o.why, sizeof o.why, "her skin's '%s' is not her skeleton's (it rides her body: the skeleton was made before PPB's write)", b.name);
                    ok = false;
                }
            }
            o.resolved = ok;
            if (g_bmap.v5 && fr.btAnc) {
                o.v5 = true;
                std::memcpy(o.xf13, fr.btAnc->xf[ms], sizeof o.xf13);
                for (std::size_t q = 0; q < g_bmap.zones.size() && q < static_cast<std::size_t>(M::kButtZoneMax); ++q) {
                    const auto& z = g_bmap.zones[q];
                    if (z.side != ms || !fr.btAnc->zOk[q]) continue;
                    int&   n   = z.zone ? o.nHip : o.nTop;
                    float(*dst)[3] = z.zone ? o.zHip : o.zTop;
                    float(*ref)[3] = z.zone ? o.zHipRef : o.zTopRef;
                    if (n >= 48) continue;
                    for (int i = 0; i < 3; ++i) { dst[n][i] = fr.btAnc->z[q][i]; ref[n][i] = z.ref[i]; }
                    (z.zone ? o.zHipV : o.zTopV)[n] = fr.btAnc->zv[q];
                    ++n;
                }
            }
        }
        return true;
    }

    bool ButtSkinNow(std::uint32_t a_actorId, RE::NiAVObject* a_root, ButtView& a_io, ButtSkinRec& a_rec) {
        a_rec = ButtSkinRec{};
        const auto say2 = [&](const char* a_w) {
            for (int s = 0; s < 2; ++s) std::snprintf(a_rec.why[s], sizeof a_rec.why[s], "%s", a_w);
            return false;
        };
        if (!g_butt || g_level.load(std::memory_order_relaxed) < 2 || !a_io.own || !a_root || !a_io.geo) return say2("her drawn body is not PPB's own butt skin");
        a_rec.asked  = true;
        const auto t0 = std::chrono::steady_clock::now();

        std::vector<int> idx;
        idx.reserve(2 * (19 * 12 + 96));
        int base[2][19]{}, zt[2]{}, zh[2]{};
        for (int s = 0; s < 2; ++s) {
            const ButtSide& v = a_io.side[s];
            if (!v.v5 || !v.resolved) continue;
            for (int row = 0; row < 19; ++row) {
                base[s][row] = static_cast<int>(idx.size());
                for (int i = 0; i < v.nRing[row] && i < 12; ++i) idx.push_back(v.ring[row][i]);
            }
            zt[s] = static_cast<int>(idx.size());
            for (int i = 0; i < v.nTop && i < 48; ++i) idx.push_back(v.zTopV[i]);
            zh[s] = static_cast<int>(idx.size());
            for (int i = 0; i < v.nHip && i < 48; ++i) idx.push_back(v.zHipV[i]);
        }
        const int n  = static_cast<int>(idx.size());
        a_rec.nAsked = n;
        if (n == 0) return say2("no anchor of map v5 on a resolved cheek");
        std::vector<float> pos(3ull * n), drawn;
        std::string        why, name;
        int                cnt = 0;
        a_rec.nRead = SkinMesh::ReadVertsList(a_root, a_io.geo, idx.data(), n, reinterpret_cast<float(*)[3]>(pos.data()), &why, &name, &cnt);
        std::snprintf(a_rec.shape, sizeof a_rec.shape, "%s", name.c_str());
        a_rec.verts = cnt;
        if (a_rec.nRead != n) {
            const std::string w2 = "her drawn skin could not be read (" + why + ") - the FILE's anchors (B85)";
            return say2(w2.c_str());
        }
        drawn = pos;

        GrabDiag::StaleSkinView stv;
        if (GrabDiag::ReShapeStaleSkin(a_actorId, stv) && stv.stale && stv.pos && _stricmp(name.c_str(), stv.shape) == 0 && cnt == stv.n) {
            const auto& dp  = *stv.pos;
            bool        all = true;
            for (int i = 0; i < n && all; ++i) {
                const int v = idx[static_cast<std::size_t>(i)];
                all         = v >= 0 && dp.size() >= 3ull * static_cast<std::size_t>(v) + 3;
                for (int k = 0; all && k < 3; ++k) all = std::isfinite(dp[3ull * static_cast<std::size_t>(v) + k]);
            }
            if (all) {
                for (int i = 0; i < n; ++i)
                    for (int k = 0; k < 3; ++k) pos[3ull * i + k] = dp[3ull * static_cast<std::size_t>(idx[static_cast<std::size_t>(i)]) + k];
                a_rec.stale  = true;
                a_rec.stMiss = stv.miss;
                std::snprintf(a_rec.stLm, sizeof a_rec.stLm, "%s", stv.lm ? stv.lm : "");
            }
        }

        for (int s = 0; s < 2; ++s) {
            ButtSide& v = a_io.side[s];
            if (!v.v5 || !v.resolved) { std::snprintf(a_rec.why[s], sizeof a_rec.why[s], "%s", v.v5 ? "this cheek is not resolved" : "not map v5"); continue; }
            const M::Xf X = M::XfFrom13(v.xf13);
            if (!M::XfFinite(X)) { std::snprintf(a_rec.why[s], sizeof a_rec.why[s], "this side's transform is not a number"); continue; }
            float np_[19][3]{}, nn_[19][3]{};
            bool  ok = true;
            float sh[19], sg[19];
            int   ns = 0;
            for (int row = 0; row < 19 && ok; ++row) {
                if (!v.ancOk[row]) continue;
                const int b = base[s][row], m = v.nRing[row];
                double    P[12][3]{};
                for (int i = 0; i < m && i < 12; ++i)
                    for (int k = 0; k < 3; ++k) P[i][k] = pos[3ull * (b + i) + k];
                double n3[3];
                if (m < 4 || !M::RingNormal(P, m, v.refN[row], n3)) {
                    std::snprintf(a_rec.why[s], sizeof a_rec.why[s], "row %d: her ring of %d points gives no plane - the FILE's anchors (B85)", row, m);
                    ok = false;
                    break;
                }
                const float nf[3] = { static_cast<float>(n3[0]), static_cast<float>(n3[1]), static_cast<float>(n3[2]) };
                const double pf[3] = { static_cast<float>(P[0][0]), static_cast<float>(P[0][1]), static_cast<float>(P[0][2]) };
                double       q[3], w3[3];
                Apply(X, pf, q);
                for (int i = 0; i < 3; ++i) w3[i] = X.R[3 * i] * nf[0] + X.R[3 * i + 1] * nf[1] + X.R[3 * i + 2] * nf[2];
                const double wl = std::sqrt(w3[0] * w3[0] + w3[1] * w3[1] + w3[2] * w3[2]);
                if (!(wl > 1e-9) || !std::isfinite(q[0] + q[1] + q[2])) {
                    std::snprintf(a_rec.why[s], sizeof a_rec.why[s], "row %d: not a number - the FILE's anchors (B85)", row);
                    ok = false;
                    break;
                }
                for (int i = 0; i < 3; ++i) { np_[row][i] = static_cast<float>(q[i]); nn_[row][i] = static_cast<float>(w3[i] / wl); }
                const float d[3] = { np_[row][0] - v.anc[row][0], np_[row][1] - v.anc[row][1], np_[row][2] - v.anc[row][2] };
                sh[ns++]         = d[0] * v.ancN[row][0] + d[1] * v.ancN[row][1] + d[2] * v.ancN[row][2];
                a_rec.moveMax[s] = (std::max)(a_rec.moveMax[s], std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]));
                sg[ns - 1] = !a_rec.stale ? 0.f
                                          : static_cast<float>((pos[3ull * b] - drawn[3ull * b]) * n3[0] + (pos[3ull * b + 1] - drawn[3ull * b + 1]) * n3[1] +
                                                               (pos[3ull * b + 2] - drawn[3ull * b + 2]) * n3[2]);
            }
            if (!ok || ns == 0) {
                if (ok) std::snprintf(a_rec.why[s], sizeof a_rec.why[s], "no anchor of this cheek was found on her mesh");
                a_rec.moveMax[s] = 0.f;
                continue;
            }
            std::sort(sh, sh + ns);
            a_rec.shift[s][0] = sh[0];
            a_rec.shift[s][1] = sh[ns / 2];
            a_rec.shift[s][2] = sh[ns - 1];
            std::sort(sg, sg + ns);
            a_rec.staleGap[s][0] = sg[0];
            a_rec.staleGap[s][1] = sg[ns / 2];
            a_rec.staleGap[s][2] = sg[ns - 1];
            int watchRow = -1;
            for (int row = 0; row < 19; ++row) {
                if (!v.ancOk[row]) continue;
                for (int i = 0; i < 3; ++i) { v.anc[row][i] = np_[row][i]; v.ancN[row][i] = nn_[row][i]; }
                if (watchRow < 0) watchRow = row;
            }
            const auto zpt = [&](int a_at, float a_out[3]) {
                const double p[3] = { static_cast<float>(pos[3ull * a_at]), static_cast<float>(pos[3ull * a_at + 1]), static_cast<float>(pos[3ull * a_at + 2]) };
                double       w[3];
                Apply(X, p, w);
                for (int i = 0; i < 3; ++i) a_out[i] = static_cast<float>(w[i]);
            };
            for (int i = 0; i < v.nTop && i < 48; ++i) zpt(zt[s] + i, v.zTop[i]);
            for (int i = 0; i < v.nHip && i < 48; ++i) zpt(zh[s] + i, v.zHip[i]);
            a_rec.used[s]  = true;
            a_rec.rows[s]  = ns;
            a_rec.zones[s] = (v.nTop < 48 ? v.nTop : 48) + (v.nHip < 48 ? v.nHip : 48);
            if (watchRow >= 0) {
                a_rec.watchV[s] = v.vert[watchRow];
                for (int i = 0; i < 3; ++i) a_rec.watchP[s][i] = drawn[3ull * base[s][watchRow] + i];
            }
        }
        a_rec.us = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count();
        return a_rec.used[0] || a_rec.used[1];
    }

    void Frame() {
        if (g_level.load(std::memory_order_relaxed) <= 0) {
            if (g_gtBones.load(std::memory_order_relaxed) != 0) DrainQueue();
            return;
        }
        DrainQueue();
        const auto now = std::chrono::steady_clock::now();
        if (PlayerChanged() || g_lastPass.time_since_epoch().count() == 0 || now - g_lastPass >= std::chrono::milliseconds(1000)) {
            g_lastPass = now;
            if (All() > 0) PassAll();
            else Pass();
        }
        if (g_level.load(std::memory_order_relaxed) >= 2) {
            if (All() > 0) FollowAll();
            else Follow(ObjectHold::SbOwnSkinFollowOn());
            if (Lips() > 0) LipFrame();
        }
    }

    int LipsLevel() { return g_level.load(std::memory_order_relaxed) > 0 ? Lips() : 0; }
    bool LipCapsV2() { return LM::g_lipV2 && Lips() > 0; }
    bool LipCapsV3() { return LM::g_lipV3 && Lips() > 0; }
    bool LipCapsV4() { return LM::g_lipV4 && Lips() > 0; }

    bool LipSensorTarget(RE::Actor* a_a, bool a_headContact, bool a_inMouth, bool a_talk, float a_ohNow, float a_aahNow, float* a_oh, float* a_aahK) {
        if (Lips() <= 0 || g_level.load(std::memory_order_relaxed) < 2 || !a_a || !a_oh || !a_aahK) return false;
        if (!LM::g_lipV3 || !ObjectHold::LipMouthSensorOn()) return false;
        const auto it = g_lw.find(a_a->GetFormID());
        if (it == g_lw.end() || !it->second.ok || it->second.foreign) return false;
        LipWoman& w = it->second;
        w.sMode     = true;
        w.hvKiss      = a_headContact;
        w.hvKissFrame = g_lipFrames;
        w.talk      = a_talk;
        w.phon      = a_ohNow;
        w.aahNow    = a_aahNow;
        w.sInMouth  = a_inMouth;
        int st      = w.sStage;
        if (a_inMouth && st < 2) st = 2;
        if (a_talk && ObjectHold::LipTalkYieldOn()) st = 0;
        if (a_headContact) st = 2;
        float oh  = st == 2 ? 1.f : 0.f;
        float aah = st == 2 ? ObjectHold::MouthPhoneme2Max() : (st == 1 ? ObjectHold::MouthTeethAah() : 0.f);
        if (ObjectHold::LipOpenGradedOn()) {

            float a = w.sOpen;
            if (a_talk && ObjectHold::LipTalkYieldOn()) a = 0.f;
            if (a_headContact) a = 1.f;
            oh  = a;
            aah = a * ObjectHold::MouthPhoneme2Max();
        }
        if (const float hold = ObjectHold::LipMorphHold(); hold > 0.f) {
            oh  = hold;
            aah = hold * ObjectHold::MouthPhoneme2Max();
        }
        *a_oh   = oh;
        *a_aahK = aah;
        return true;
    }
    bool LipMorphTarget(RE::Actor* a_a, bool a_headContact, float* a_tgt, bool a_talk, float a_phonNow) {
        if (Lips() <= 0 || g_level.load(std::memory_order_relaxed) < 2 || !a_a || !a_tgt) return false;
        const auto it = g_lw.find(a_a->GetFormID());
        if (it == g_lw.end() || !it->second.ok || it->second.foreign) return false;
        float t = a_headContact ? 1.f : 0.f;
        if (it->second.lowerDown >= ObjectHold::LipMorphDepthU()) t = (std::max)(t, ObjectHold::LipMorphShare());

        it->second.talk = a_talk;
        it->second.phon = a_phonNow;
        if (it->second.apA > 0.f && !(a_talk && ObjectHold::LipTalkYieldOn())) t = (std::max)(t, it->second.apA);

        if (const float hold = ObjectHold::LipMorphHold(); hold > 0.f) {
            t              = hold;
            const auto now = std::chrono::steady_clock::now();
            if (now - it->second.holdSaid >= std::chrono::milliseconds(1000)) {
                it->second.holdSaid = now;
                int offN            = 0;
                for (bool o : it->second.ds.off) offN += o ? 1 : 0;
                logger::info("OWNLIPS HOLD {:08X} '{}': lipMorphHold {:.2f} - the mouth morph held at {:.2f} whatever touches her | the morph now {:.2f}: phoneme {:.0f} x "
                             "{:.2f} = {:.2f} + phoneme {:.0f} x {:.2f} = {:.2f} on her keyframes | her lip bones off rest {}/12 | she talks {} | test-only",
                             a_a->GetFormID(), it->second.name, hold, hold, a_phonNow, ObjectHold::MouthPhonemeIdx(), ObjectHold::MouthPhonemeMax(),
                             a_phonNow * ObjectHold::MouthPhonemeMax(), ObjectHold::MouthPhoneme2Idx(), ObjectHold::MouthPhoneme2Max(),
                             a_phonNow * ObjectHold::MouthPhoneme2Max(), offN, a_talk ? "YES" : "no");
            }
        }
        *a_tgt = t;
        return true;
    }

}

#include "../PpbCheckParts.h"
namespace PpbBreast::OwnSkin {
    void SoftAnswer(PpbCheckRule::SoftFact& o) {
        using Map = PpbCheckRule::Map;
        o = PpbCheckRule::SoftFact{};
        if (ObjectHold::SbOwnSkinLevel() <= 0) return;
        if (!Ini::FeatureHavokBreast()) {
            if (ObjectHold::SbOwnLipsLevel() > 0) o.tied = "Havok lips";
            if (Ini::FeatureHavokOpenings()) o.tied += (o.tied.empty() ? "" : ", ") + std::string("Havok openings");
            return;
        }
        o.asked     = true;
        o.boneLimit = g_ble;
        if (ObjectHold::SbLayoutOn() && !g_layout) { o.breast = Map::kNone; return; }
        if (g_level.load(std::memory_order_relaxed) <= 0) return;
        if (ObjectHold::SbOwnSkinButtOn()) o.butt = !g_butt ? Map::kNone : (ObjectHold::g_tune.sbButtMapV >= 4.5f && !g_bmap.v5 ? Map::kOlderUsed : Map::kRight);
        if (Ini::FeatureHavokOpenings() && !(ObjectHold::g_tune.pelvHavok < 0.5f) && !g_orf) o.openings = Map::kNone;
    }
}
