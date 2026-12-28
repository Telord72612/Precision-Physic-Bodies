// RigWorldTest.cpp - test guest for a Private Collider World (developer switch)
#include "PCH.h"
#include "RigWorld.h"
#include "PpbRigWorldAPI.h"
#include "Tuning.h"
#include "breast/Engine.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <iterator>
#include <memory>
#include <string>
#include <thread>
#include <unordered_set>
#include <vector>
#include <xmmintrin.h>

namespace logger = SKSE::log;

namespace RigWorldTest {
    namespace {
        namespace E = PpbBreast::Engine;
        using E::kSkyrimToHavok;

        constexpr std::uint32_t kGroupLo   = 0xF700, kGroupHi = 0xF7FF;
        constexpr int           kMaxRigs   = 32;
        constexpr int           kHemStrands = 4;
        constexpr float         kHairRadU  = 0.6f, kHemRadU = 0.8f, kHairRingU = 5.f, kHemRingU = 9.f, kHemLinkU = 4.f;
        constexpr std::uint64_t kScanEvery = 30;

        PPBRW::IRigWorldInterface1* g_rw = nullptr;
        std::uint32_t               g_id = 0;
        bool                        g_regFailed = false;

        std::atomic<bool>          g_hands{ false };
        std::atomic<std::uint32_t> g_partWand{ 9 }, g_partHead{ 10 };

        std::atomic<std::uint32_t> g_legMask{ 0 };

        enum Pair : int { kPairHead, kPairUpper, kPairTorso, kPairLeg, kPairNeckArms, kPairFloor, kPairPlayer, kPairHairHem, kPairRagLegs,
                          kPairs };
        std::atomic<std::uint32_t> g_pair[kMaxRigs][kPairs]{};

        std::uint32_t GroupOfRig(int a_idx) { return kGroupLo + static_cast<std::uint32_t>(a_idx) * 8u + 7u; }
        std::uint32_t HairWord(int a_idx) { return 56u | (23u << 8) | (GroupOfRig(a_idx) << 16); }
        std::uint32_t HemWord(int a_idx) { return 56u | (26u << 8) | (GroupOfRig(a_idx) << 16); }
        std::uint32_t AnchorWord(int a_idx) { return E::kLayerNonCollidable | (GroupOfRig(a_idx) << 16); }

        bool Mine(std::uint32_t w) {
            if ((w & 0x7Fu) != 56u) return false;
            const std::uint32_t part = (w >> 8) & 0x1Fu, grp = w >> 16;
            return (part == 23u || part == 26u) && grp >= kGroupLo && grp <= kGroupHi;
        }
        std::uint8_t Hit(std::uint32_t a_mine, Pair a_kind) {
            g_pair[((a_mine >> 16) - kGroupLo) >> 3][a_kind].fetch_add(1, std::memory_order_relaxed);
            return PPBRW::kPairCollide;
        }
        std::uint8_t Rule(void*, std::uint32_t a, std::uint32_t b) {
            const bool ma = Mine(a), mb = Mine(b);
            if (!ma && !mb) return PPBRW::kPairContinue;
            if (ma && mb) {

                if ((a >> 16) != (b >> 16) || ((a >> 8) & 0x1Fu) == ((b >> 8) & 0x1Fu)) return PPBRW::kPairIgnore;
                return Hit(a, kPairHairHem);
            }
            const std::uint32_t m = ma ? a : b, o = ma ? b : a;
            const bool hair = ((m >> 8) & 0x1Fu) == 23u;
            if (o & 0x4000u) return PPBRW::kPairIgnore;
            if (o == PPBRW::kFloorWord) return Hit(m, kPairFloor);
            const std::uint32_t layer = o & 0x7Fu, part = (o >> 8) & 0x1Fu;
            const bool hands = g_hands.load(std::memory_order_relaxed);
            if (layer == 56u) {
                if (part == 19u) return hair ? Hit(m, kPairHead) : PPBRW::kPairIgnore;

                if (part == 20u || part == 22u) return hair ? Hit(m, kPairUpper) : PPBRW::kPairIgnore;

                if (part == 21u || part == 18u) return Hit(m, kPairTorso);
                if (part == 28u) return hair ? PPBRW::kPairIgnore : Hit(m, kPairLeg);

                if ((part >= 2u && part <= 6u) || (part != 0u && (part == g_partWand.load(std::memory_order_relaxed) ||
                                                                 part == g_partHead.load(std::memory_order_relaxed))))
                    return hands ? Hit(m, kPairPlayer) : PPBRW::kPairIgnore;
                return PPBRW::kPairIgnore;
            }
            if (layer == 8u || layer == 32u || layer == 33u) {

                if (part == 1u) return PPBRW::kPairIgnore;

                if ((g_legMask.load(std::memory_order_relaxed) >> part) & 1u) return hair ? PPBRW::kPairIgnore : Hit(m, kPairRagLegs);
                return hair ? Hit(m, kPairNeckArms) : PPBRW::kPairIgnore;
            }
            if (layer == 4u || layer == 5u || layer == 10u)
                return hands ? Hit(m, kPairPlayer) : PPBRW::kPairIgnore;
            return PPBRW::kPairIgnore;
        }

        struct Strand {
            std::vector<void*> bodies;
            std::vector<void*> links;

            float              root[3]{};
        };

        enum Depth : int { kDHead, kDUpper, kDTorso, kDBreast, kDNeckArms, kDHemLeg, kDHemTorso, kDHemFloor, kDHemRagLegs, kDepths };
        struct Rig {
            RE::FormID    id{ 0 };
            std::string   name;
            int           idx{ -1 };
            bool          hosted{ false };
            bool          frozen{ false };
            int           frozenBy{ 0 };
            bool          relinked{ false };
            std::uint32_t gen{ 0 };
            int           mode{ 0 }, strands{ 0 }, links{ 0 }, hemLinks{ 0 };
            float         massKg{ 0.f };
            const void*   root3D{ nullptr };
            RE::NiPointer<RE::NiAVObject> headNode, comNode;
            void*         headAnchor{ nullptr };
            void*         comAnchor{ nullptr };
            std::vector<Strand> hair, hem;
            float         hairLinkM{ 0.f }, hemLinkM{ 0.f };
            int           bodiesMade{ 0 }, linksMade{ 0 }, failed{ 0 };
            std::string   notBuilt;

            float         depth[kDepths]{};
            float         stretch[2]{};

            float         stretchNow[2]{};
            int           stretchAt[2][2]{ { -1, -1 }, { -1, -1 } };
            int           stretchOver[2]{};
            int           measN{ 0 };
            int           nan{ 0 };
            double        usSum{ 0.0 };
            int           usN{ 0 };
            std::chrono::steady_clock::time_point lastLog{};

            int           airFrames{ 0 }, airPieces{ 0 }, airPushes{ 0 }, airSkipped{ 0 };
            float         airDvMax{ 0.f }, airNearest{ -1.f }, airShare{ 0.f };
            std::uint32_t airSize{ 0 }, airMovers{ 0 };
            bool          airHas{ false };
            float         airOrigin[3]{};
        };
        std::vector<std::unique_ptr<Rig>> g_rigs;
        std::vector<RE::FormID>           g_leases;
        std::unordered_set<RE::FormID>    g_skip;
        bool                              g_refilter = false;

        bool                              g_refilterFull = false;
        int                               g_body = 0;
        bool                              g_active = false;
        std::size_t                       g_scanLeased = 0, g_scanSkipped = 0;

        Rig* FindRig(RE::FormID a_id) {
            for (auto& r : g_rigs) if (r->id == a_id) return r.get();
            return nullptr;
        }

        void ResetWindow(Rig& r) {
            for (float& d : r.depth) d = 0.f;
            r.stretch[0] = r.stretch[1] = 0.f;
            r.stretchAt[0][0] = r.stretchAt[0][1] = r.stretchAt[1][0] = r.stretchAt[1][1] = -1;
            r.stretchOver[0] = r.stretchOver[1] = 0;
            r.measN = 0;
        }

        std::string LinkAt(const int a_at[2]) {
            return a_at[0] < 0 ? std::string("none") : fmt::format("strand {} link {}", a_at[0], a_at[1]);
        }
        bool HasLease(RE::FormID a_id) { return std::find(g_leases.begin(), g_leases.end(), a_id) != g_leases.end(); }
        int FreeIdx() {
            for (int i = 0; i < kMaxRigs; ++i) {
                bool used = false;
                for (const auto& r : g_rigs) used |= r->idx == i;
                if (!used) return i;
            }
            return -1;
        }

        void Drop(Rig& r) {
            r.hosted     = false;
            r.frozen     = false;
            r.frozenBy   = 0;
            r.relinked   = false;
            r.idx        = -1;
            r.headAnchor = r.comAnchor = nullptr;
            r.hair.clear();
            r.hem.clear();
            r.headNode.reset();
            r.comNode.reset();
        }

        void RemoveAll(Rig& r) {
            auto out = [&](void* b) { if (b) g_rw->RemoveBody(g_id, r.id, b); };
            if (!r.frozen) {
                for (auto& s : r.hair) for (void* b : s.bodies) out(b);
                for (auto& s : r.hem) for (void* b : s.bodies) out(b);
                out(r.headAnchor);
                out(r.comAnchor);
            }
            Drop(r);
        }

        bool NodePose(const RE::NiAVObject* a_n, const float a_originM[3], float a_R[9], float a_P[3], float a_q[4]) {
            if (!a_n) return false;
            E::RotFromNi(a_n->world.rotate, a_R);
            E::QuatFromRot(a_R, a_q);
            const float g[3]{ a_n->world.translate.x, a_n->world.translate.y, a_n->world.translate.z };
            PPBRW::ToLocalM(g, a_originM, a_P);
            return std::isfinite(a_P[0] + a_P[1] + a_P[2]);
        }
        float Dist3(const float a[3], const float b[3]) {
            const float d[3]{ a[0] - b[0], a[1] - b[1], a[2] - b[2] };
            return std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        }

        float SegSegDist(const float p1[3], const float q1[3], const float p2[3], const float q2[3]) {
            const float d1[3]{ q1[0] - p1[0], q1[1] - p1[1], q1[2] - p1[2] }, d2[3]{ q2[0] - p2[0], q2[1] - p2[1], q2[2] - p2[2] };
            const float r[3]{ p1[0] - p2[0], p1[1] - p2[1], p1[2] - p2[2] };
            auto dot = [](const float* x, const float* y) { return x[0] * y[0] + x[1] * y[1] + x[2] * y[2]; };
            const float a = dot(d1, d1), e = dot(d2, d2), f = dot(d2, r);
            constexpr float kEps = 1e-12f;
            float s = 0.f, t = 0.f;
            if (a <= kEps && e <= kEps) { s = t = 0.f; }
            else if (a <= kEps) { s = 0.f; t = std::clamp(f / e, 0.f, 1.f); }
            else {
                const float c = dot(d1, r);
                if (e <= kEps) { t = 0.f; s = std::clamp(-c / a, 0.f, 1.f); }
                else {
                    const float b = dot(d1, d2), den = a * e - b * b;
                    s = den > kEps ? std::clamp((b * f - c * e) / den, 0.f, 1.f) : 0.f;
                    t = (b * s + f) / e;
                    if (t < 0.f) { t = 0.f; s = std::clamp(-c / a, 0.f, 1.f); }
                    else if (t > 1.f) { t = 1.f; s = std::clamp((b - c) / a, 0.f, 1.f); }
                }
            }
            const float c1[3]{ p1[0] + d1[0] * s, p1[1] + d1[1] * s, p1[2] + d1[2] * s }, c2[3]{ p2[0] + d2[0] * t, p2[1] + d2[1] * t, p2[2] + d2[2] * t };
            return Dist3(c1, c2);
        }

        void BuildStrand(Rig& r, Strand& a_s, void* a_anchor, const float a_AR[9], const float a_AP[3], const float a_rootM[3], const float a_dir[3],
                         const float a_q[4], float a_linkM, float a_radM, int a_n, std::uint32_t a_word) {
            const float dr[3]{ a_rootM[0] - a_AP[0], a_rootM[1] - a_AP[1], a_rootM[2] - a_AP[2] };
            E::MulVecT(a_AR, dr, a_s.root);
            const float rest = 0.5f * a_linkM;
            void* prev = a_anchor;
            float prevPivot[3];
            std::memcpy(prevPivot, a_s.root, sizeof(prevPivot));
            for (int j = 0; j < a_n; ++j) {
                E::BodyDesc d;
                for (int c = 0; c < 3; ++c) d.posM[c] = a_rootM[c] + a_dir[c] * a_linkM * static_cast<float>(j);
                std::memcpy(d.quat, a_q, sizeof(d.quat));
                d.customEnds         = true;
                d.endB[0]            = a_linkM;
                d.lengthM            = a_linkM;
                d.radiusM            = a_radM;
                d.massKg             = r.massKg;
                d.linearDamping      = 0.1f;
                d.angularDamping     = 0.3f;
                d.gravityFactor      = 1.f;
                d.friction           = 0.3f;
                d.restitution        = 0.f;
                d.maxLinearVelocity  = 30.f;
                d.maxAngularVelocity = 60.f;
                d.filterInfo         = a_word;

                void* b = E::CreateCapsuleBodyDetached(d);
                if (!b || !g_rw->AddBody(g_id, r.id, r.gen, b)) { ++r.failed; break; }
                const float pivB[3]{ rest, 0.f, 0.f };
                std::string why;
                void* jw = E::MakeDistanceLink(E::HkOf(prev), E::HkOf(b), prevPivot, pivB, rest, 0u, &why, 1.f);
                if (!jw || !g_rw->AddConstraint(g_id, r.id, r.gen, jw, prev, b)) {
                    g_rw->RemoveBody(g_id, r.id, b);
                    ++r.failed;
                    break;
                }
                ++r.bodiesMade;
                ++r.linksMade;
                a_s.bodies.push_back(b);
                a_s.links.push_back(jw);
                prev = b;
                prevPivot[0] = a_linkM;
                prevPivot[1] = prevPivot[2] = 0.f;
            }
        }
        void* MakeAnchor(Rig& r, const float a_P[3], const float a_q[4]) {
            E::BodyDesc d;
            std::memcpy(d.posM, a_P, sizeof(d.posM));
            std::memcpy(d.quat, a_q, sizeof(d.quat));
            d.lengthM    = 0.05f * kSkyrimToHavok;
            d.radiusM    = 0.5f * kSkyrimToHavok;
            d.massKg     = 1.f;
            d.keyframed  = true;
            d.filterInfo = AnchorWord(r.idx);
            void* b = E::CreateCapsuleBodyDetached(d);
            return (b && g_rw->AddBody(g_id, r.id, r.gen, b)) ? b : nullptr;
        }
        void NotBuilt(Rig& r, const std::string& a_why) {
            if (r.notBuilt == a_why) return;
            r.notBuilt = a_why;
            logger::warn("RIGTEST {:08X} '{}': NOT built - {} (said once per reason)", r.id, r.name, a_why);
        }
        bool FindNodes(Rig& r, RE::NiAVObject* a_root) {
            r.root3D = a_root;
            r.headNode.reset(a_root->GetObjectByName(RE::BSFixedString("NPC Head [Head]")));
            r.comNode.reset(a_root->GetObjectByName(RE::BSFixedString("NPC COM [COM ]")));
            return r.headNode != nullptr;
        }

        void Build(Rig& r, const PPBRW::World& w, RE::Actor* a_actor, RE::NiAVObject* a_root, int a_mode, int a_strands, int a_links, float a_massKg) {
            r.gen        = w.generation;
            r.mode       = a_mode;
            r.strands    = a_strands;
            r.links      = a_links;
            r.massKg     = a_massKg;
            r.hemLinks   = 0;
            r.bodiesMade = r.linksMade = r.failed = 0;
            if (!FindNodes(r, a_root)) return NotBuilt(r, "she has no 'NPC Head [Head]' node");
            auto* spine1 = a_root->GetObjectByName(RE::BSFixedString("NPC Spine1 [Spn1]"));
            if (!spine1) return NotBuilt(r, "she has no 'NPC Spine1 [Spn1]' node");
            float HR[9], HP[3], Hq[4];
            if (!NodePose(r.headNode.get(), w.originM, HR, HP, Hq)) return NotBuilt(r, "her head pose is not a number");

            if (r.idx < 0) r.idx = FreeIdx();
            if (r.idx < 0)
                return NotBuilt(r, fmt::format("all {} test rig slots (groups 0x{:04X}-0x{:04X}, 8 per rig) are taken by BUILT test rigs - the test "
                                               "tenant's own range, not a limit of the host", kMaxRigs, kGroupLo, kGroupHi));
            r.headAnchor = MakeAnchor(r, HP, Hq);
            if (!r.headAnchor) {
                r.idx = -1;
                return NotBuilt(r, fmt::format("the head anchor was refused (refusal {})", g_rw->GetLastRefusal(g_id)));
            }
            r.hosted = true;

            const float linkU = std::clamp(1.25f * (r.headNode->world.translate.z - spine1->world.translate.z) / static_cast<float>(a_links), 2.f, 8.f);
            r.hairLinkM = linkU * kSkyrimToHavok;
            r.hair.assign(static_cast<std::size_t>(a_strands), Strand{});
            for (int s = 0; s < a_strands; ++s) {
                const float ang = 6.2831853f * static_cast<float>(s) / static_cast<float>(a_strands);
                const float dir[3]{ std::cos(ang), std::sin(ang), 0.f };
                const float rootM[3]{ HP[0] + dir[0] * kHairRingU * kSkyrimToHavok, HP[1] + dir[1] * kHairRingU * kSkyrimToHavok, HP[2] };
                const float m[9]{ dir[0], -dir[1], 0.f, dir[1], dir[0], 0.f, 0.f, 0.f, 1.f };
                float q[4];
                E::QuatFromRot(m, q);
                BuildStrand(r, r.hair[static_cast<std::size_t>(s)], r.headAnchor, HR, HP, rootM, dir, q, r.hairLinkM, kHairRadU * kSkyrimToHavok, a_links,
                            HairWord(r.idx));
            }

            if (a_mode >= 2) {
                float CR[9], CP[3], Cq[4];
                if (!r.comNode || !NodePose(r.comNode.get(), w.originM, CR, CP, Cq)) NotBuilt(r, "the hem: she has no 'NPC COM [COM ]' node (the hair was built)");
                else if (!(r.comAnchor = MakeAnchor(r, CP, Cq))) NotBuilt(r, "the hem: its anchor was refused (the hair was built)");
                else {
                    const float groundZ = a_actor->GetPosition().z;
                    const float upU     = r.comNode->world.translate.z - groundZ;
                    r.hemLinks = std::clamp(static_cast<int>(std::ceil(1.25f * upU / kHemLinkU)), 4, 24);
                    r.hemLinkM = kHemLinkU * kSkyrimToHavok;
                    r.hem.assign(kHemStrands, Strand{});
                    const float dir[3]{ 0.f, 0.f, -1.f };
                    const float m[9]{ 0.f, 0.f, 1.f, 0.f, 1.f, 0.f, -1.f, 0.f, 0.f };
                    float q[4];
                    E::QuatFromRot(m, q);
                    for (int s = 0; s < kHemStrands; ++s) {
                        const float ang = 0.7853982f + 1.5707963f * static_cast<float>(s);
                        const float rootM[3]{ CP[0] + std::cos(ang) * kHemRingU * kSkyrimToHavok, CP[1] + std::sin(ang) * kHemRingU * kSkyrimToHavok, CP[2] };
                        BuildStrand(r, r.hem[static_cast<std::size_t>(s)], r.comAnchor, CR, CP, rootM, dir, q, r.hemLinkM, kHemRadU * kSkyrimToHavok,
                                    r.hemLinks, HemWord(r.idx));
                    }
                }
            }
            ResetWindow(r);
            r.lastLog = std::chrono::steady_clock::now();
            logger::info("RIGTEST {:08X} '{}': BUILT in her rig world gen {} - {} {} strands x {} capsules{} ({} bodies + {} links made, {} failed - a "
                         "strand stops at its first failure), hair link {:.1f} u r {:.1f} u, mass {:.3f} kg | words: hair 0x{:08X}{} | the player's "
                         "set {} it (rigWorldTestHands)",
                         r.id, r.name, r.gen, a_mode >= 2 ? "hair + hem" : "hair", a_strands, a_links,
                         a_mode >= 2 ? fmt::format(" + {} hem chains x {} capsules of {:.0f} u", kHemStrands, r.hemLinks, kHemLinkU) : std::string(),
                         r.bodiesMade, r.linksMade, r.failed, linkU, kHairRadU, a_massKg, HairWord(r.idx),
                         a_mode >= 2 ? fmt::format(", hem 0x{:08X}", HemWord(r.idx)) : std::string(),
                         g_hands.load(std::memory_order_relaxed) ? "PUSHES" : "passes through");
        }

        struct Seg {
            float a[3]{}, b[3]{}, r{ 0.f };
            int   cls{ 0 };
        };

        std::uint32_t LegPartsOf(RE::FormID a_id) {
            static std::vector<PPBRW::StandIn> si(64);
            std::uint32_t total = g_rw->GetStandIns(a_id, si.data(), sizeof(PPBRW::StandIn), static_cast<std::uint32_t>(si.size()));
            if (total > si.size()) {
                si.resize(total);
                total = g_rw->GetStandIns(a_id, si.data(), sizeof(PPBRW::StandIn), static_cast<std::uint32_t>(si.size()));
            }
            const std::uint32_t n = (std::min)(total, static_cast<std::uint32_t>(si.size()));
            std::uint32_t mask = 0;
            for (std::uint32_t i = 0; i < n; ++i)
                if (si[i].kind == PPBRW::kStandInRagdollLegs) mask |= 1u << PPBRW::PartOf(si[i].word);
            return mask;
        }
        void Measure(Rig& r) {

            static std::vector<PPBRW::StandIn> si(64);
            std::uint32_t total = g_rw->GetStandIns(r.id, si.data(), sizeof(PPBRW::StandIn), static_cast<std::uint32_t>(si.size()));
            if (total > si.size()) {
                si.resize(total);
                total = g_rw->GetStandIns(r.id, si.data(), sizeof(PPBRW::StandIn), static_cast<std::uint32_t>(si.size()));
            }
            const std::uint32_t n = (std::min)(total, static_cast<std::uint32_t>(si.size()));
            std::vector<Seg> segs;
            bool  haveFloor = false;
            float floorTop  = 0.f;
            for (std::uint32_t i = 0; i < n; ++i) {
                if (si[i].off) continue;
                void* hk = E::HkOf(si[i].bhkBody);
                float R[9], P[3];
                if (!hk || !E::BodyTransform(hk, R, P)) continue;
                if (si[i].kind == PPBRW::kStandInFloor) {
                    float h[3];
                    if (E::BoxHalfExtents(hk, h)) { haveFloor = true; floorTop = P[2] + h[2]; }
                    continue;
                }
                int cls = -1;
                switch (si[i].kind) {
                case PPBRW::kStandInCoreHead: cls = 0; break;
                case PPBRW::kStandInCoreUpperBody: cls = 1; break;
                case PPBRW::kStandInCoreTorso: cls = 2; break;
                case PPBRW::kStandInBreast: cls = 3; break;
                case PPBRW::kStandInNeck: case PPBRW::kStandInArms: cls = 4; break;
                case PPBRW::kStandInLegSet: cls = 5; break;
                case PPBRW::kStandInRagdollLegs: cls = 6; break;
                default: break;
                }
                E::ShapeRead sr;
                if (cls < 0 || !E::ReadShapeLocal(hk, sr) || sr.kind != 2) continue;
                for (int j = 0; j < sr.n; ++j) {
                    Seg g;
                    float oa[3], ob[3];
                    E::MulVec(R, sr.a[j], oa);
                    E::MulVec(R, sr.b[j], ob);
                    for (int k = 0; k < 3; ++k) { g.a[k] = P[k] + oa[k]; g.b[k] = P[k] + ob[k]; }
                    g.r   = sr.r[j];
                    g.cls = cls;
                    segs.push_back(g);
                }
            }
            auto chains = [&](std::vector<Strand>& a_strands, void* a_anchor, float a_linkM, float a_radM, bool a_hair) {
                float AR[9], AP[3];
                if (!a_anchor || !E::BodyTransform(E::HkOf(a_anchor), AR, AP)) { if (a_anchor) ++r.nan; return; }
                const float rest = 0.5f * a_linkM;
                float pen[7]{}, stretch = 0.f, under = 0.f;
                int   atS = -1, atL = -1, si = -1;
                for (auto& s : a_strands) {
                    ++si;
                    int   li = -1;
                    float prevEnd[3];
                    E::MulVec(AR, s.root, prevEnd);
                    for (int c = 0; c < 3; ++c) prevEnd[c] += AP[c];
                    for (void* b : s.bodies) {
                        ++li;
                        float R[9], P[3];
                        if (!E::BodyTransform(E::HkOf(b), R, P)) { ++r.nan; break; }
                        const float lm[3]{ rest, 0.f, 0.f }, le[3]{ a_linkM, 0.f, 0.f };
                        float m[3], e[3];
                        E::MulVec(R, lm, m);
                        E::MulVec(R, le, e);
                        for (int c = 0; c < 3; ++c) { m[c] += P[c]; e[c] += P[c]; }
                        if (const float off = std::abs(Dist3(prevEnd, m) - rest); off > stretch) {
                            stretch = off;
                            atS     = si;
                            atL     = li;
                        }
                        for (const auto& g : segs) {

                            if (a_hair ? g.cls >= 5 : (g.cls != 5 && g.cls != 2 && g.cls != 6)) continue;
                            pen[g.cls] = (std::max)(pen[g.cls], g.r + a_radM - SegSegDist(P, e, g.a, g.b));
                        }
                        if (!a_hair && haveFloor) under = (std::max)(under, floorTop - ((std::min)(P[2], e[2]) - a_radM));
                        std::memcpy(prevEnd, e, sizeof(e));
                    }
                }
                const float toU = 1.f / kSkyrimToHavok;

                const int k = a_hair ? 0 : 1;
                r.stretchNow[k] = stretch * toU;
                if (stretch * toU > r.stretch[k]) {
                    r.stretch[k]      = stretch * toU;
                    r.stretchAt[k][0] = atS;
                    r.stretchAt[k][1] = atL;
                }
                if (stretch > 2.f * rest) ++r.stretchOver[k];
                if (a_hair) {
                    for (int c = 0; c < 5; ++c) r.depth[c] = (std::max)(r.depth[c], pen[c] * toU);
                } else {
                    r.depth[kDHemLeg]   = (std::max)(r.depth[kDHemLeg], pen[5] * toU);
                    r.depth[kDHemTorso] = (std::max)(r.depth[kDHemTorso], pen[2] * toU);
                    r.depth[kDHemFloor] = (std::max)(r.depth[kDHemFloor], under * toU);
                    r.depth[kDHemRagLegs] = (std::max)(r.depth[kDHemRagLegs], pen[6] * toU);
                }
            };
            r.stretchNow[0] = r.stretchNow[1] = 0.f;
            ++r.measN;
            chains(r.hair, r.headAnchor, r.hairLinkM, kHairRadU * kSkyrimToHavok, true);
            if (r.mode >= 2) chains(r.hem, r.comAnchor, r.hemLinkM, kHemRadU * kSkyrimToHavok, false);
        }

        void Drive(Rig& r, const PPBRW::World& w, float a_dt, bool a_step) {
            const bool step = a_step;
            auto one = [&](void* a_anchor, const RE::NiAVObject* a_node) {
                float R[9], P[3], q[4];
                void* hk = a_anchor ? E::HkOf(a_anchor) : nullptr;
                if (!hk) return;
                if (!NodePose(a_node, w.originM, R, P, q)) {

                    E::ZeroVelocity(hk);
                    return;
                }
                if (step) E::KeyframeTo(hk, P, q, 1.f / a_dt);
                else {
                    E::SetPose(hk, P, q);
                    E::ZeroVelocity(hk);
                }
            };
            one(r.headAnchor, r.headNode.get());
            one(r.comAnchor, r.comNode.get());
        }

        void AirOnStrands(Rig& r, const PPBRW::World& w, const PPBRW::FrameInfo* f, bool a_step) {
            if (!(ObjectHold::g_tune.rigWorldTestAir > 0.5f)) return;
            r.airHas  = PPBRW::HasAir(f);
            r.airSize = f ? f->size : 0u;
            for (int c = 0; c < 3; ++c) r.airOrigin[c] = w.originM[c];
            if (!a_step || !r.airHas || f->moverCount == 0u || !f->movers) return;
            r.airMovers = (std::max)(r.airMovers, f->moverCount);
            const float share = f->airShareHair;
            r.airShare        = share;
            if (!(share > 0.f)) return;
            bool pushed = false;
            for (auto& s : r.hair)
                for (void* b : s.bodies) {
                    void* hk = b ? E::HkOf(b) : nullptr;
                    if (!hk) continue;
                    float R[9], P[3], lin[3], ang[3];
                    if (!E::BodyTransform(hk, R, P) || !E::GetVelocity(hk, lin, ang)) {
                        ++r.airSkipped;
                        continue;
                    }
                    float pU[3], vU[3];
                    PPBRW::ToGameU(P, w.originM, pU);
                    for (int c = 0; c < 3; ++c) vU[c] = lin[c] / PPBRW::kUnitsToMetres;
                    if (!PPBRW::Air::Fin3(pU) || !PPBRW::Air::Fin3(vU) || !PPBRW::Air::Fin3(ang)) {
                        ++r.airSkipped;
                        continue;
                    }
                    float     dvMax = 0.f;
                    const int n     = PPBRW::AirOnPiece(f, pU, vU, kHairRadU, share, &dvMax);
                    if (n <= 0) continue;
                    if (!PPBRW::Air::Fin3(vU)) {
                        ++r.airSkipped;
                        continue;
                    }
                    const float out[3] = { vU[0] * PPBRW::kUnitsToMetres, vU[1] * PPBRW::kUnitsToMetres, vU[2] * PPBRW::kUnitsToMetres };
                    E::SetVelocity(hk, out, ang);
                    pushed = true;
                    ++r.airPieces;
                    r.airPushes += n;
                    r.airDvMax = (std::max)(r.airDvMax, dvMax);
                    for (std::uint32_t i = 0; i < f->moverCount; ++i) {
                        const PPBRW::Air::Mover& m = *PPBRW::MoverAt(f, i);
                        if (!(m.flags & PPBRW::Air::kFlagAir)) continue;
                        float fade = 0.f, expo = 0.f, u[3]{}, dist = 0.f;
                        if (PPBRW::Air::AirAt(m, pU, kHairRadU, fade, expo, u, dist) && (r.airNearest < 0.f || dist < r.airNearest)) r.airNearest = dist;
                    }
                }
            if (pushed) ++r.airFrames;
        }

        void Freeze(Rig& r, bool a_batch) {
            int out = 0, links = 0;
            std::vector<void*> all;
            auto chain = [&](std::vector<Strand>& a_strands) {
                for (auto& s : a_strands) {
                    for (void* b : s.bodies) {
                        if (a_batch) all.push_back(b);
                        else if (g_rw->RemoveBody(g_id, r.id, b)) ++out;
                    }
                    links += static_cast<int>(s.links.size());
                }
            };
            chain(r.hair);
            chain(r.hem);
            r.frozen   = true;
            r.frozenBy = a_batch ? 3 : 1;
            if (a_batch) {
                if (r.headAnchor) all.push_back(r.headAnchor);
                if (r.comAnchor) all.push_back(r.comAnchor);
                const std::uint32_t n       = all.empty() ? 0u : g_rw->RemoveBodies(g_id, r.id, all.data(), static_cast<std::uint32_t>(all.size()));
                const std::uint32_t refusal = n < all.size() ? g_rw->GetLastRefusal(g_id) : 0u;
                logger::info("RIGTEST {:08X} '{}': FROZEN (rigWorldTestFreeze 3) - {} of {} bodies taken OUT of her rig world gen {} by ONE "
                             "RemoveBodies call (slot 16; Havok took their links out with them){}; the bodies and their {} link wrappers are "
                             "kept for the thaw (AddBodies + ONE AddConstraints call) | PASS = every body out; then RIGWORLD STATS `tenant "
                             "bodies 0 joints 0`", r.id, r.name, n, all.size(), r.gen,
                             n < all.size() ? fmt::format(" - FEWER than named: last refusal {}", refusal) : std::string(), links);
                return;
            }
            if (r.headAnchor && g_rw->RemoveBody(g_id, r.id, r.headAnchor)) ++out;
            if (r.comAnchor && g_rw->RemoveBody(g_id, r.id, r.comAnchor)) ++out;
            logger::info("RIGTEST {:08X} '{}': FROZEN (rigWorldTestFreeze 1) - {} bodies taken OUT of her rig world gen {} (RemoveBody; Havok "
                         "took their links out with them); the bodies and their {} link wrappers are kept for the thaw", r.id, r.name, out, r.gen,
                         links);
        }

        void Thaw(Rig& r, const PPBRW::World& w) {
            int anchors = 0, refused = 0, relinked = 0, linksTotal = 0;
            auto anchorIn = [&](void* a_anchor, const RE::NiAVObject* a_node) {
                if (!a_anchor) return;
                if (!g_rw->AddBody(g_id, r.id, w.generation, a_anchor)) { ++refused; return; }
                ++anchors;
                void* hk = E::HkOf(a_anchor);
                float R[9], P[3], q[4];
                if (hk && NodePose(a_node, w.originM, R, P, q)) E::SetPose(hk, P, q);
                if (hk) E::ZeroVelocity(hk);
            };
            anchorIn(r.headAnchor, r.headNode.get());
            anchorIn(r.comAnchor, r.comNode.get());
            std::vector<void*> all;
            for (auto& s : r.hair) all.insert(all.end(), s.bodies.begin(), s.bodies.end());
            for (auto& s : r.hem) all.insert(all.end(), s.bodies.begin(), s.bodies.end());
            const std::uint32_t back = all.empty() ? 0u : g_rw->AddBodies(g_id, r.id, w.generation, all.data(), static_cast<std::uint32_t>(all.size()));
            const std::uint32_t firstRefusal = back < all.size() ? g_rw->GetLastRefusal(g_id) : 0u;

            int seated = 0;
            auto seat = [&](std::vector<Strand>& a_strands, void* a_anchor, float a_linkM, bool a_hair) {
                float AR[9], AP[3];
                if (!a_anchor || !E::BodyTransform(E::HkOf(a_anchor), AR, AP)) return;
                for (std::size_t si = 0; si < a_strands.size(); ++si) {
                    Strand& s = a_strands[si];
                    float off[3];
                    E::MulVec(AR, s.root, off);
                    const float rootM[3]{ AP[0] + off[0], AP[1] + off[1], AP[2] + off[2] };
                    float dir[3]{ 0.f, 0.f, -1.f };
                    float m[9]{ 0.f, 0.f, 1.f, 0.f, 1.f, 0.f, -1.f, 0.f, 0.f };
                    if (a_hair) {
                        const float len = std::sqrt(off[0] * off[0] + off[1] * off[1]);
                        if (len > 1e-4f) {
                            dir[0] = off[0] / len;
                            dir[1] = off[1] / len;
                        } else {
                            const float ang = 6.2831853f * static_cast<float>(si) / static_cast<float>(a_strands.size());
                            dir[0] = std::cos(ang);
                            dir[1] = std::sin(ang);
                        }
                        dir[2] = 0.f;
                        const float mh[9]{ dir[0], -dir[1], 0.f, dir[1], dir[0], 0.f, 0.f, 0.f, 1.f };
                        std::memcpy(m, mh, sizeof(m));
                    }
                    float q[4];
                    E::QuatFromRot(m, q);
                    for (std::size_t j = 0; j < s.bodies.size(); ++j) {
                        void* hk = E::HkOf(s.bodies[j]);
                        if (!hk || static_cast<RE::hkpRigidBody*>(hk)->world == nullptr) continue;
                        const float along = a_linkM * static_cast<float>(j);
                        const float P[3]{ rootM[0] + dir[0] * along, rootM[1] + dir[1] * along, rootM[2] + dir[2] * along };
                        E::SetPose(hk, P, q);
                        E::ZeroVelocity(hk);
                        ++seated;
                    }
                }
            };
            seat(r.hair, r.headAnchor, r.hairLinkM, true);
            seat(r.hem, r.comAnchor, r.hemLinkM, false);

            const bool                   batch = r.frozenBy == 3;
            std::vector<PPBRW::JointAdd> ja;
            auto relink = [&](std::vector<Strand>& a_strands, void* a_anchor) {
                for (auto& s : a_strands) {
                    void* prev = a_anchor;
                    for (std::size_t i = 0; i < s.bodies.size() && i < s.links.size(); ++i) {
                        ++linksTotal;
                        if (batch) {
                            if (prev) ja.push_back({ s.links[i], prev, s.bodies[i] });
                            else ++refused;
                        } else if (prev && g_rw->AddConstraint(g_id, r.id, w.generation, s.links[i], prev, s.bodies[i])) ++relinked;
                        else ++refused;
                        prev = s.bodies[i];
                    }
                }
            };
            relink(r.hair, r.headAnchor);
            relink(r.hem, r.comAnchor);
            if (batch && !ja.empty()) {
                const std::uint32_t n = g_rw->AddConstraints(g_id, r.id, w.generation, ja.data(), static_cast<std::uint32_t>(ja.size()));
                relinked += static_cast<int>(n);
                refused  += static_cast<int>(ja.size() - n);
            }
            const std::uint32_t lastRefusal = refused ? g_rw->GetLastRefusal(g_id) : 0u;
            const int           level       = r.frozenBy ? r.frozenBy : 1;
            r.frozen   = false;
            r.frozenBy = 0;
            r.gen      = w.generation;

            const int nanWas = r.nan;
            ResetWindow(r);
            Measure(r);
            r.nan = nanWas;
            logger::info("RIGTEST {:08X} '{}': THAWED (rigWorldTestFreeze left {}) into her rig world gen {} - {} anchor(s) back, {} of {} chain bodies "
                         "back by ONE AddBodies call{}, {} of {} links added AGAIN with the SAME wrappers {}, {} refused{} "
                         "| PASS = every body and every link back, 0 refused; then RIGWORLD STATS `joints added again with the same wrapper` = "
                         "{} and the RIGTEST `links off their rest length` stays small | SEATED as a build seats it - each strand straight "
                         "from its root on her node as it is now, hair level and outward, hem straight down, at rest: {} chain bodies | as put "
                         "back, this frame: hair deepest into: head {:.2f} upper body {:.2f} torso {:.2f} breast {:.2f} neck + arms {:.2f} u | "
                         "hem deepest into: leg set {:.2f} ragdoll legs {:.2f} torso {:.2f} u, below the floor {:.2f} u | links off their rest "
                         "length NOW: hair {:.2f} hem {:.2f} u (the largest on: hair {} hem {})",
                         r.id, r.name, level, r.gen, anchors, back, all.size(),
                         back < all.size() ? fmt::format(" (it stopped at a refusal: {})", firstRefusal) : std::string(), relinked, linksTotal,
                         batch ? "by ONE AddConstraints call (slot 17's re-add; it stops at its first refusal)" : "(AddConstraint's re-add)",
                         refused, refused ? fmt::format(" (last refusal {})", lastRefusal) : std::string(), relinked, seated, r.depth[kDHead],
                         r.depth[kDUpper], r.depth[kDTorso], r.depth[kDBreast], r.depth[kDNeckArms], r.depth[kDHemLeg], r.depth[kDHemRagLegs],
                         r.depth[kDHemTorso], r.depth[kDHemFloor], r.stretchNow[0], r.stretchNow[1], LinkAt(r.stretchAt[0]),
                         LinkAt(r.stretchAt[1]));
            ResetWindow(r);
        }

        void RelinkInPlace(Rig& r, const PPBRW::World& w) {
            int total = 0, out = 0, back = 0, refused = 0;
            auto chain = [&](std::vector<Strand>& a_strands, void* a_anchor) {
                for (auto& s : a_strands) {
                    void* prev = a_anchor;
                    for (std::size_t i = 0; i < s.bodies.size() && i < s.links.size(); ++i) {
                        ++total;
                        if (g_rw->RemoveConstraint(g_id, r.id, s.links[i])) {
                            ++out;
                            if (prev && g_rw->AddConstraint(g_id, r.id, w.generation, s.links[i], prev, s.bodies[i])) ++back;
                            else ++refused;
                        } else ++refused;
                        prev = s.bodies[i];
                    }
                }
            };
            chain(r.hair, r.headAnchor);
            chain(r.hem, r.comAnchor);
            const std::uint32_t lastRefusal = refused ? g_rw->GetLastRefusal(g_id) : 0u;
            logger::info("RIGTEST {:08X} '{}': RE-LINKED IN PLACE (rigWorldTestFreeze 2) in her rig world gen {} - {} of {} links taken out by "
                         "RemoveConstraint, {} added again at once with the SAME wrapper, {} refused{} | PASS = all out, all back, 0 refused, no "
                         "FAULT line; then the next RIGTEST line's `links off their rest length` is as before and RIGWORLD STATS shows `joints "
                         "taken out by RemoveConstraint {} / added again with the same wrapper {}`",
                         r.id, r.name, w.generation, out, total, back, refused,
                         refused ? fmt::format(" (last refusal {})", lastRefusal) : std::string(), out, back);
        }
        void Log(Rig& r) {
            std::uint32_t p[kPairs];
            for (int k = 0; k < kPairs; ++k) p[k] = r.idx >= 0 ? g_pair[r.idx][k].exchange(0, std::memory_order_relaxed) : 0u;
            logger::info("RIGTEST {:08X} '{}': {} {} strands x {} capsules ({} bodies + {} links made, {} failed) | hair deepest into: head {:.2f} upper "
                         "body {:.2f} torso {:.2f} breast {:.2f} neck + arms {:.2f} u | hem deepest into: leg set {:.2f} ragdoll legs {:.2f} torso "
                         "{:.2f} u, below the floor {:.2f} u | links off their rest length max: hair {:.2f} hem {:.2f} u | new pairs: head {} upper "
                         "body {} torso {} leg set {} ragdoll legs {} breast (PPB decides it: RIGWORLD STATS `breast rule`) neck + arms {} floor {} "
                         "the player's {} hair x hem {} | the player's set {} it (rigWorldTestHands); the hem {} her ragdoll leg stand-ins "
                         "(rigWorldTestBody, leg parts mask 0x{:X}) | its frame code avg {:.0f} us | not a number {}"

                         " | links off their rest length NOW (this frame): hair {:.2f} hem {:.2f} u; the window's maximum was on: hair {} "
                         "hem {} (strand and link counted from 0, link 0 hangs on her anchor); frames with a link more than twice its rest "
                         "length off: hair {} hem {} of {} measured",
                         r.id, r.name, r.mode >= 2 ? "hair + hem" : "hair", r.strands, r.links, r.bodiesMade, r.linksMade, r.failed, r.depth[kDHead],
                         r.depth[kDUpper], r.depth[kDTorso], r.depth[kDBreast], r.depth[kDNeckArms], r.depth[kDHemLeg], r.depth[kDHemRagLegs],
                         r.depth[kDHemTorso], r.depth[kDHemFloor], r.stretch[0], r.stretch[1], p[kPairHead], p[kPairUpper], p[kPairTorso],
                         p[kPairLeg], p[kPairRagLegs], p[kPairNeckArms], p[kPairFloor], p[kPairPlayer], p[kPairHairHem],
                         g_hands.load(std::memory_order_relaxed) ? "PUSHES" : "passes through",
                         g_legMask.load(std::memory_order_relaxed) ? "MEETS" : "ignores", g_legMask.load(std::memory_order_relaxed),
                         r.usN ? r.usSum / r.usN : 0.0, r.nan, r.stretchNow[0], r.stretchNow[1], LinkAt(r.stretchAt[0]), LinkAt(r.stretchAt[1]),
                         r.stretchOver[0], r.stretchOver[1], r.measN);
            ResetWindow(r);
            r.nan   = 0;
            r.usSum = 0.0;
            r.usN   = 0;
            if (ObjectHold::g_tune.rigWorldTestAir > 0.5f) {
                int strands = 0;
                for (const auto& s : r.hair) strands += s.bodies.empty() ? 0 : 1;
                logger::info("RWTEST AIR {:08X} '{}': strands {}, pieces pushed {} ({} push(es) over {} frame(s)), max dv {:.1f} u/s, nearest {} (FrameInfo "
                             "{} B - {}; most movers in one frame {}; hair share {:.2f}; origin used: her originM {:.2f} {:.2f} {:.2f} m) | skipped (not a "
                             "number / unreadable) {} | read exactly as a tenant reads it: HasAir, ToGameU, AirOnPiece, ONE velocity write (B59-2)",
                             r.id, r.name, strands, r.airPieces, r.airPushes, r.airFrames, r.airDvMax,
                             r.airNearest >= 0.f ? fmt::format("{:.1f} u", r.airNearest) : std::string("none (no piece pushed)"), r.airSize,
                             r.airHas ? "HasAir: the v6 air is there" : "NO air fields (HasAir false)", r.airMovers, r.airShare, r.airOrigin[0],
                             r.airOrigin[1], r.airOrigin[2], r.airSkipped);
                r.airFrames = r.airPieces = r.airPushes = r.airSkipped = 0;
                r.airDvMax   = 0.f;
                r.airNearest = -1.f;
                r.airMovers  = 0;
            }
        }

        constexpr int   kPostSlots = 256;
        constexpr float kPostPutM  = 0.001f;
        struct PostPose {
            float R[9]{}, P[3]{}, preZ{ 0.f };
            bool  ok{ false };
        };
        struct PostSlot {

            std::uint32_t             id{ 0 }, gen{ 0 }, frame{ 0 }, serial{ 0 }, substeps{ 0 };
            bool                      due{ false }, lost{ false }, will{ false }, put{ false };
            float                     dt{ 0.f }, org[3]{};
            const void*               world{ nullptr };
            std::thread::id           tid{};
            unsigned int              csr{ 0 };
            std::vector<void*>        body;
            std::vector<std::uint8_t> tip;

            std::uint32_t             calls{ 0 }, gSize{ 0 }, gFrame{ 0 }, gGen{ 0 }, gSerial{ 0 }, gSubsteps{ 0 }, gRefused{ 0 };
            float                     gDt{ 0.f }, gOrg[3]{};
            const void*               gWorld{ nullptr };
            const void*               gUser{ nullptr };
            std::thread::id           gTid{};
            unsigned int              gCsr{ 0 };
            std::vector<PostPose>     pose;
        };
        PostSlot                   g_post[kPostSlots];
        std::atomic<std::uint64_t> g_postCalls{ 0 }, g_postStray{ 0 };
        RigWorldTest::PostProof    g_pp{};
        bool                       g_postGiven = false;
        std::uint32_t              g_postFrom  = 0;
        int                        g_postSaid  = 0;

        void PostFn(const PPBRW::PostStepInfo* i) {
            g_postCalls.fetch_add(1, std::memory_order_relaxed);
            PostSlot* s = nullptr;
            for (auto& x : g_post)
                if (x.due && !x.lost && x.id == i->actorFormId && x.gen == i->generation) {
                    s = &x;
                    break;
                }
            if (!s) {
                g_postStray.fetch_add(1, std::memory_order_relaxed);
                return;
            }
            if (++s->calls > 1u) return;
            s->gSize     = i->size;
            s->gFrame    = i->frame;
            s->gGen      = i->generation;
            s->gSerial   = i->originSerial;
            s->gSubsteps = i->substeps;
            s->gRefused  = i->refused;
            s->gDt       = i->dt;
            std::memcpy(s->gOrg, i->originM, sizeof(s->gOrg));
            s->gWorld    = i->hkpWorld;
            s->gUser     = i->user;
            s->gTid      = std::this_thread::get_id();
            s->gCsr      = _mm_getcsr();
            for (std::size_t k = 0; k < s->body.size(); ++k) {
                PostPose& p = s->pose[k];
                p.ok = E::BodyTransform(s->body[k], p.R, p.P);
                if (!s->put || !s->tip[k] || !p.ok) continue;
                p.preZ = p.P[2];
                const float at[3]{ p.P[0], p.P[1], p.P[2] + kPostPutM };
                float       q[4];
                E::QuatFromRot(p.R, q);
                E::SetPose(s->body[k], at, q);
                p.ok = E::BodyTransform(s->body[k], p.R, p.P);
            }
        }

        bool PostTold(const PostSlot& s, const PPBRW::World* a_w) {
            return s.gSize == sizeof(PPBRW::PostStepInfo) && s.gFrame == s.frame && s.gGen == s.gen && s.gSerial == s.serial && std::memcmp(s.gOrg, s.org, sizeof(s.org)) == 0 && s.gDt == s.dt &&
                   s.gWorld == s.world && s.gUser == static_cast<const void*>(g_post) && s.gSubsteps > 0u && s.gRefused <= s.gSubsteps && (!s.will || s.gSubsteps == s.substeps) &&
                   (!a_w || s.gSubsteps == a_w->lastSubsteps);
        }
        void PostWrong(const PostSlot& s, const char* a_what) {
            if (g_postSaid >= 5) return;
            ++g_postSaid;
            logger::warn("RIGTEST AFTER-STEP WRONG {:08X} gen {} (window frame {}): {} | called {} time(s); told frame {} serial {} substeps {} refused {} dt {:.6f} size {} | that window: serial {} "
                         "substeps {} (will step {}) dt {:.6f} (the first five are said)", s.id, s.gen, s.frame, a_what, s.calls, s.gFrame, s.gSerial, s.gSubsteps, s.gRefused, s.gDt, s.gSize, s.serial,
                         s.substeps, s.will ? 1 : 0, s.dt);
        }

        void PostJudge(const PPBRW::FrameInfo* f) {
            g_pp.extra += g_postStray.exchange(0, std::memory_order_relaxed);
            const bool on = (f->flags & PPBRW::kFrameHostOn) != 0;
            for (auto& s : g_post) {
                if (!s.due || s.lost) continue;
                s.due = false;
                const PPBRW::World* w = nullptr;
                if (on)
                    for (std::uint32_t i = 0; i < f->worldCount && !w; ++i)
                        if (const PPBRW::World* x = PPBRW::WorldAt(f, i); x->actorFormId == s.id) w = x;
                if (!w || w->state != PPBRW::kWorldReady || w->generation != s.gen || f->frame != s.frame + 1u) {
                    if (!s.calls) continue;
                    ++g_pp.ended;
                    if (s.calls > 1u) ++g_pp.more;
                    if (PostTold(s, nullptr)) ++g_pp.told;
                    else { ++g_pp.toldBad; PostWrong(s, "it was told something else than its window (a world that ended)"); }
                    continue;
                }
                if (w->lastSubsteps == 0u) {
                    if (s.calls) PostWrong(s, "called for a world that did not step");
                    g_pp.extra += s.calls;
                    continue;
                }
                ++g_pp.stepped;
                if (!s.calls) {
                    ++g_pp.never;
                    PostWrong(s, "NOT called although her world stepped");
                    continue;
                }
                ++(s.calls == 1u ? g_pp.once : g_pp.more);
                if (PostTold(s, w)) ++g_pp.told;
                else { ++g_pp.toldBad; PostWrong(s, "it was told something else than its window"); }
                g_pp.refused += s.gRefused;
                if ((s.gCsr & 0xFFC0u) != (s.csr & 0xFFC0u)) ++g_pp.mode;
                if (s.gTid == s.tid) ++g_pp.main;
                const bool use     = PPBRW::PostStepUsable(s.gFrame, s.gGen, s.gSerial, f, w);
                const bool shifted = !use && w->originEvent == PPBRW::kOriginShifted, carried = !use && w->originEvent == PPBRW::kOriginCarried;
                ++(use ? g_pp.usable : g_pp.notUsable);
                g_pp.shifted += shifted ? 1u : 0u;
                g_pp.carried += carried ? 1u : 0u;
                if (!use && !shifted && !carried) continue;
                const std::uint64_t offWas = g_pp.off + g_pp.putOff;
                for (std::size_t k = 0; k < s.body.size(); ++k) {
                    const PostPose& p = s.pose[k];
                    float           R[9], P[3];
                    const bool      ok = E::BodyTransform(s.body[k], R, P);
                    ++g_pp.bodies;
                    if (!ok || !p.ok) {
                        ++g_pp.off;
                        continue;
                    }
                    if (shifted) {
                        double d2 = 0.0;
                        for (int c = 0; c < 3; ++c) {
                            const double d = static_cast<double>(P[c]) - (static_cast<double>(p.P[c]) - static_cast<double>(w->originDeltaM[c]));
                            d2 += d * d;
                        }
                        const double mm = std::sqrt(d2) * 1000.0;
                        g_pp.shiftMm = (std::max)(g_pp.shiftMm, mm);
                        if (!(mm < 0.05)) ++g_pp.off;
                        continue;
                    }
                    if (std::memcmp(R, p.R, sizeof(R)) != 0 || std::memcmp(P, p.P, sizeof(P)) != 0) ++g_pp.off;
                    if (s.put && s.tip[k]) {
                        ++g_pp.put;
                        if (!(std::abs((P[2] - p.preZ) - kPostPutM) < 0.2f * kPostPutM)) ++g_pp.putOff;
                    }
                }
                if (g_pp.off + g_pp.putOff != offWas) PostWrong(s, "a body does not stand where the after-step left it");
            }
        }

        void PostArm(const PPBRW::FrameInfo* f) {
            if (!g_postGiven || g_pp.answer != PPBRW::kPreStepLive || f->frame == g_postFrom) return;
            const bool put = ObjectHold::RigWorldTestPostMode() >= 2;
            for (std::uint32_t i = 0; i < f->worldCount; ++i) {
                const PPBRW::World& w = *PPBRW::WorldAt(f, i);
                if (w.state != PPBRW::kWorldReady) continue;
                PostSlot* s = nullptr;
                for (auto& x : g_post)
                    if (!x.lost && !x.due) {
                        s = &x;
                        break;
                    }
                if (!s) return;
                s->id       = w.actorFormId;
                s->gen      = w.generation;
                s->frame    = f->frame;
                s->serial   = w.originSerial;
                s->substeps = w.substeps;
                s->will     = w.willStep != 0u;
                s->dt       = f->dt;
                std::memcpy(s->org, w.originM, sizeof(s->org));
                s->world    = w.hkpWorld;
                s->tid      = std::this_thread::get_id();
                s->csr      = _mm_getcsr();
                s->put      = put;
                s->calls    = 0;
                s->body.clear();
                s->tip.clear();
                auto add = [&](void* a_bhk, bool a_tip) {
                    if (void* hk = a_bhk ? E::HkOf(a_bhk) : nullptr) {
                        s->body.push_back(hk);
                        s->tip.push_back(a_tip ? 1u : 0u);
                    }
                };
                if (const Rig* r = FindRig(w.actorFormId); r && r->hosted && !r->frozen && r->gen == w.generation) {
                    add(r->headAnchor, false);
                    add(r->comAnchor, false);
                    for (const auto& st : r->hair)
                        for (std::size_t k = 0; k < st.bodies.size(); ++k) add(st.bodies[k], k + 1 == st.bodies.size());
                    for (const auto& st : r->hem)
                        for (void* b : st.bodies) add(b, false);
                }
                s->pose.assign(s->body.size(), PostPose{});
                s->due = true;
            }
        }

        void PostKey(std::uint64_t a_frame) {
            const bool want = ObjectHold::RigWorldTestPostMode() > 0;
            if (want == g_postGiven) return;
            g_postGiven = want;
            const std::uint32_t ans = g_rw->SetPostStep(g_id, want ? &PostFn : nullptr, want ? static_cast<void*>(g_post) : nullptr);
            if (want) {
                g_pp.answer = ans;
                g_postFrom  = static_cast<std::uint32_t>(a_frame);
                g_postSaid  = 0;
            }
            logger::info("RIGTEST AFTER-STEP (slot 23): {} at frame {} - answered {} (0 refused, 1 stored, 2 LIVE){}", want ? "given" : "withdrawn", a_frame, ans,
                         want && ans != PPBRW::kPreStepLive ? " - NOT LIVE: nothing is proven (rwPostStepLive was not 1 when this tenant first gave one: the answer binds for the session)" : "");
        }

        void Frame(void*, const PPBRW::FrameInfo* f) {
            if (!f || !g_rw || !g_id) return;
            PostJudge(f);

            if (!(f->flags & PPBRW::kFrameHostOn)) return;
            const bool  steps   = (f->flags & PPBRW::kFrameSteps) != 0;
            const int   mode    = ObjectHold::RigWorldTestMode();
            const int   strands = ObjectHold::RigWorldTestStrands(), links = ObjectHold::RigWorldTestLinks();
            const float massKg  = ObjectHold::RigWorldTestMassKg();

            const int   freezeMode = ObjectHold::RigWorldTestFreezeMode();
            const bool  freeze  = freezeMode == 1 || freezeMode == 3;

            {
                const int     body = ObjectHold::RigWorldTestBodyMode();
                std::uint32_t mask = 0;
                if (body >= 1)
                    for (std::uint32_t i = 0; i < f->worldCount; ++i) {
                        const PPBRW::World& w = *PPBRW::WorldAt(f, i);
                        if (w.state == PPBRW::kWorldReady) mask |= LegPartsOf(w.actorFormId);
                    }
                const std::uint32_t was = g_legMask.load(std::memory_order_relaxed);
                if (mask != was) {
                    g_legMask.store(mask, std::memory_order_relaxed);
                    g_refilter = g_refilterFull = true;
                }
                if (mask != was || body != g_body) {
                    g_body = body;
                    logger::info("RIGTEST: rigWorldTestBody {} - the biped parts her ragdoll LEG stand-ins carry (read from GetStandIns, kind "
                                 "`ragdoll legs`): mask 0x{:X} (was 0x{:X}) - {}{}", body, mask, was,
                                 mask ? "the test HEM now meets those parts (new pairs `ragdoll legs`), the hair does not"
                                      : (body >= 1 ? "no leg stand-in stands in a ready world we lease (rigWorldLegs 0, or her leg bodies are "
                                                     "missing): the rule is today's - the hem meets no biped-layer body"
                                                   : "level 0: the rule of today - the hem meets no biped-layer body"),
                                 mask != was ? "; every test body is re-filtered in this window (full check)" : "");
                }
            }
            const bool  refilter = g_refilter;
            g_refilter = false;

            const std::uint32_t refMode = (g_refilterFull || g_hands.load(std::memory_order_relaxed)) ? PPBRW::kRefilterFull
                                                                                                     : PPBRW::kRefilterDisableOnly;
            g_refilterFull = false;
            const auto now = std::chrono::steady_clock::now();
            for (std::uint32_t i = 0; i < f->worldCount; ++i) {
                const PPBRW::World& w = *PPBRW::WorldAt(f, i);
                const auto t0 = std::chrono::steady_clock::now();
                Rig* r = FindRig(w.actorFormId);
                if (!r) {
                    auto nr  = std::make_unique<Rig>();
                    nr->id   = w.actorFormId;
                    r        = nr.get();
                    g_rigs.push_back(std::move(nr));
                }
                auto* a    = RE::TESForm::LookupByID<RE::Actor>(w.actorFormId);
                auto* root = a ? a->Get3D(false) : nullptr;
                if (a && r->name.empty()) r->name = a->GetName();

                if (w.state != PPBRW::kWorldReady) {
                    if (r->hosted && !r->frozen) {
                        if (w.generation == r->gen) RemoveAll(*r);
                        else Drop(*r);
                    }
                    continue;
                }
                if (r->hosted && !r->frozen && r->gen != w.generation) Drop(*r);
                if (r->hosted && (mode == 0 || r->mode != mode || r->strands != strands || r->links != links || r->massKg != massKg || !root))
                    RemoveAll(*r);
                if (mode == 0 || !a || !root) continue;
                if (!r->hosted) Build(*r, w, a, root, mode, strands, links, massKg);
                if (!r->hosted) continue;
                if (root != r->root3D) FindNodes(*r, root);

                if (freeze && !r->frozen) Freeze(*r, freezeMode == 3);
                else if (!freeze && r->frozen) Thaw(*r, w);
                if (r->frozen) continue;

                if (freezeMode == 2 && !r->relinked) {
                    RelinkInPlace(*r, w);
                    r->relinked = true;
                } else if (freezeMode != 2) r->relinked = false;
                if (refilter) {
                    for (auto& s : r->hair)
                        if (!s.bodies.empty()) g_rw->RefilterBodies(g_id, r->id, s.bodies.data(), static_cast<std::uint32_t>(s.bodies.size()), refMode);
                    for (auto& s : r->hem)
                        if (!s.bodies.empty()) g_rw->RefilterBodies(g_id, r->id, s.bodies.data(), static_cast<std::uint32_t>(s.bodies.size()), refMode);
                }
                Measure(*r);
                Drive(*r, w, f->dt, steps);
                AirOnStrands(*r, w, f, steps);
                g_rw->SetStepWanted(g_id, r->id, true);
                r->usSum += std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count();
                ++r->usN;
                if (now - r->lastLog >= std::chrono::seconds(10)) {
                    r->lastLog = now;
                    Log(*r);
                }
            }
            PostArm(f);
        }

        void Notice(void*, const PPBRW::Notice* n) {
            if (!n) return;
            if (n->kind == PPBRW::kNoticeWorldAbandoned)
                for (auto& s : g_post)
                    if (s.due && !s.lost && s.id == n->actorFormId) s.lost = true;

            if (Rig* r = FindRig(n->actorFormId); r && !r->frozen) Drop(*r);

            if (n->why == PPBRW::kWhyRefused || n->why == PPBRW::kWhyGameLoad) std::erase(g_leases, static_cast<RE::FormID>(n->actorFormId));
        }
    }  // namespace

    void HostTick(PPBRW::IRigWorldInterface1* a_iface, bool a_hostOn, std::uint64_t a_frame) {
        const int mode = ObjectHold::RigWorldTestMode();
        if (mode == 0 && !g_id) return;
        g_rw = a_iface;
        if (!g_rw) return;

        const bool hands = ObjectHold::RigWorldTestHandsOn();
        if (hands != g_hands.load(std::memory_order_relaxed)) {
            g_hands.store(hands, std::memory_order_relaxed);
            g_refilter = true;
            logger::info("RIGTEST: rigWorldTestHands {} - the player's set now {} the test rigs (their bodies are re-filtered in the next window)",
                         hands ? 1 : 0, hands ? "PUSHES" : "passes through");
        }
        g_partWand.store(ObjectHold::PlayerWandPart() & 0x1Fu, std::memory_order_relaxed);
        g_partHead.store(ObjectHold::HeadBoxPart() & 0x1Fu, std::memory_order_relaxed);
        if (!g_id && mode >= 1 && !g_regFailed) {

            const std::uint32_t ver = g_rw->GetVersion();
            logger::info("RIGTEST: the host's GetVersion() (slot 00) answers {} - this tenant's header is kVersion {}: {} | the 'PPRW' message "
                         "and GetApiFunction are not run by PPB's own test (it holds the interface directly)", ver, PPBRW::kVersion,
                         ver >= PPBRW::kVersion ? "the version rule says USE IT" : "the version rule says this PPB is OLDER than the header");
            PPBRW::TenantDesc d{};
            d.size          = sizeof(d);
            d.headerVersion = PPBRW::kVersion;
            d.name          = "PPB test tenant";
            d.pairRule      = &Rule;
            d.frame         = &Frame;
            d.notice        = &Notice;
            d.partMask      = (1u << 23) | (1u << 26);
            d.groupLo       = kGroupLo;
            d.groupHi       = kGroupHi;
            g_id = g_rw->RegisterTenant(&d);
            if (!g_id) {
                g_regFailed = true;
                logger::warn("RIGTEST: the test tenant could not register (refusal {}) - rigWorldTest does nothing this session", g_rw->GetLastRefusal(0));
            }
        }
        if (!g_id) return;
        PostKey(a_frame);
        if (!a_hostOn || mode == 0) {

            if (!g_leases.empty()) {
                for (const auto id : g_leases) g_rw->ReleaseWorld(g_id, id);
                logger::info("RIGTEST: {} - {} lease(s) released, {} test rig(s) forgotten", mode == 0 ? "rigWorldTest 0" : "rigWorld 0", g_leases.size(),
                             g_rigs.size());
                g_leases.clear();
            }
            g_rigs.clear();
            g_skip.clear();
            g_active = false;
            return;
        }
        const bool first = !g_active;
        g_active = true;
        if (!first && a_frame % kScanEvery != 7) return;

        auto* pl = RE::ProcessLists::GetSingleton();
        if (!pl) return;
        std::unordered_set<RE::FormID> high;
        for (auto& h : pl->highActorHandles) {
            auto  ap = h.get();
            auto* a  = ap.get();
            if (!a || a->IsPlayerRef() || a->IsDisabled() || !a->Get3D(false)) continue;
            const RE::FormID id = a->GetFormID();
            high.insert(id);
            if (g_skip.count(id) || HasLease(id)) continue;
            if (g_rw->RequestWorld(g_id, id)) g_leases.push_back(id);
        }
        for (auto it = g_leases.begin(); it != g_leases.end();) {
            const RE::FormID id = *it;
            PPBRW::World w{};
            w.size = sizeof(w);
            const bool gone       = !high.count(id);
            const bool notCovered = !gone && g_rw->GetWorld(g_id, id, &w) && w.state == PPBRW::kWorldNone && w.why == PPBRW::kWhyNotCovered;
            if (!gone && !notCovered) { ++it; continue; }
            g_rw->ReleaseWorld(g_id, id);
            if (notCovered) g_skip.insert(id);
            std::erase_if(g_rigs, [&](const std::unique_ptr<Rig>& r) { return r->id == id; });
            it = g_leases.erase(it);
        }
        for (auto it = g_skip.begin(); it != g_skip.end();) it = high.count(*it) ? std::next(it) : g_skip.erase(it);

        if (g_leases.size() != g_scanLeased || g_skip.size() != g_scanSkipped) {
            g_scanLeased  = g_leases.size();
            g_scanSkipped = g_skip.size();
            int built = 0, frozen = 0;
            for (const auto& r : g_rigs) {
                built  += r->hosted ? 1 : 0;
                frozen += r->frozen ? 1 : 0;
            }
            logger::info("RIGTEST SCAN: {} loaded actor(s) leased, {} more released again (PPB does not cover them), {} test rig(s) built ({} "
                         "frozen) of at most {} | the test tenant leases EVERY loaded actor with 3D and keeps every test rig's world stepping "
                         "at any distance - no range, no count limit but its {} group slots (DEV; who carries a test rig is an open "
                         "decision D6): pick a small scene", g_scanLeased, g_scanSkipped, built, frozen, kMaxRigs, kMaxRigs);
        }
    }

    void ClearOnLoad() {
        g_rigs.clear();
        g_leases.clear();
        g_skip.clear();
        g_refilter = false;
        g_refilterFull = false;
        g_active   = false;
        g_scanLeased = g_scanSkipped = 0;
        for (auto& s : g_post)
            if (!s.lost) s.due = false;
    }

    void ReadPostProof(PostProof& a_out) {
        a_out       = g_pp;
        a_out.calls = g_postCalls.load(std::memory_order_relaxed);
    }

}
