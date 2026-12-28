// HopLog.cpp - jitter log (developer switch)
#include "PCH.h"
#include "HopLog.h"
#include "FrameLanes.h"
#include "Tuning.h"
#include "Diag.h"
#include "RigWorld.h"
#include "RE/B/bhkCollisionObject.h"
#include "RE/H/hkpRigidBody.h"

#include "PerfSys.h"
#include "Interop.h"
#include "RE/H/hkpListShape.h"
#include "RE/H/hkpCapsuleShape.h"
#include "CapsuleDescriptor.h"
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <mutex>
#ifndef NOMINMAX
#    define NOMINMAX
#endif
#include <Windows.h>
#include <excpt.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>
#include <xmmintrin.h>

namespace logger = SKSE::log;

namespace HopLog {
    std::atomic<bool> g_count{ false };

    namespace {

        std::atomic<std::uint32_t> c_steps{ 0 }, c_drives{ 0 }, c_post{ 0 }, c_heelA{ 0 }, c_heelB{ 0 }, c_piv{ 0 }, c_pivHealed{ 0 };
        std::atomic<std::uint64_t> c_stepDtUs{ 0 }, c_heelAmu{ 0 }, c_heelBmu{ 0 };
        std::atomic<std::uint32_t> c_stepDtMaxUs{ 0 };
        void MaxU32(std::atomic<std::uint32_t>& a_m, std::uint32_t a_v) {
            std::uint32_t cur = a_m.load(std::memory_order_relaxed);
            while (a_v > cur && !a_m.compare_exchange_weak(cur, a_v, std::memory_order_relaxed)) {}
        }
        std::uint64_t MilliU(float a_u) { return (std::isfinite(a_u) && a_u > 0.f) ? static_cast<std::uint64_t>(a_u * 1000.f + 0.5f) : 0u; }
        struct Ctx {
            std::uint64_t frame{ 0 };
            float         dtMs{ 0.f }, stepDtAvgMs{ 0.f }, stepDtMaxMs{ 0.f }, heelAU{ 0.f }, heelBU{ 0.f };
            std::uint32_t steps{ 0 }, drives{ 0 }, post{ 0 }, heelA{ 0 }, heelB{ 0 }, piv{ 0 }, pivHealed{ 0 };
        };
        Ctx g_ctx[3];

        enum Ch : int { kRoot, kActor, kHeel, kCom, kSpine2, kHead, kFootL, kFootR, kCtrl, kRootXY, kComXY, kSpine2XY, kCtrlXY, kChannels };
        constexpr const char* kChName[kChannels] = { "root", "actor", "NPC-node", "COM", "Spine2", "head", "footL", "footR", "controller",
                                                     "root-xy", "COM-xy", "Spine2-xy", "controller-xy" };
        constexpr int         kNodes             = 6;
        constexpr const char* kNodeName[kNodes]  = { "NPC", "NPC COM [COM ]", "NPC Spine2 [Spn2]", "NPC Head [Head]", "NPC L Foot [Lft ]", "NPC R Foot [Rft ]" };
        struct Npc {
            RE::NiPointer<RE::NiAVObject> rootHold;
            RE::NiPointer<RE::NiAVObject> node[kNodes];
            const void*                   rootSeen{ nullptr };
            std::uint64_t                 resolvedAt{ 0 }, sampleFrame{ 0 };
            int                           hist{ 0 };
            float                         z[kChannels][3]{};
            bool                          ok[kChannels][3]{};
            float                         xy[3][2]{};
            float                         maxD[kChannels]{};
            std::string                   name;

            float                         snapP[2][3]{};
            bool                          snapOk{ false }, snapSpOk{ false };
            float                         snapMax[2]{};

            float                         hxy[4][3][2]{};

            std::uint32_t                 group{ 0 };
        };
        std::unordered_map<std::uint32_t, Npc> g_npc;
        struct Bump { std::uint32_t id; float d; };
        std::vector<Bump> g_up[kChannels], g_down[kChannels];
        std::uint64_t     g_frame = 0;
        bool              g_was   = false;

        std::chrono::steady_clock::time_point g_win0{};
        std::uint64_t g_wFrames = 0, g_wHop = 0, g_wHopCh[kChannels]{}, g_wSingle[kChannels]{}, g_wSnaps = 0;
        std::uint64_t g_wSteps[4]{}, g_wHopSteps[4]{};
        double        g_wDtSum = 0.0, g_wHopDtSum = 0.0;
        std::uint64_t g_wPivHealed = 0, g_wHopPivHealed = 0;

        constexpr int kRing          = 8;
        constexpr int kRingShow      = 4;
        constexpr int kPairsPerFrame = 8;
        constexpr int kSegs          = static_cast<int>(kSegCount) + 1;
        constexpr const char* kSegName[kSegs] = { "misc", "brst", "leg", "wc", "wpn", "host", "tail", "hop" };
        constexpr const char* kPartName[18]   = { "Neck?", "Head", "COM/Spn0", "Spn1", "Spn2", "LUpArm", "LForeA", "LHand", "LThigh", "LCalf",
                                                  "LFoot", "RUpArm", "RForeA", "RHand", "RThigh", "RCalf", "RFoot", "Tail" };
        static_assert(kRingShow == 4, "the SWITCH / HOP lines print four rows (PairsText's four point counts)");

        std::int64_t NowUs() {
            return std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
        }
        double      MsOf(std::uint64_t a_us) { return static_cast<double>(a_us) / 1000.0; }
        std::string PartText(std::uint32_t a_p) { return a_p < 18 ? std::string(kPartName[a_p]) : fmt::format("p{}", a_p); }
        std::string MaskText(std::uint32_t a_m) {
            std::string s;
            for (std::uint32_t p = 0; p < 32; ++p)
                if (a_m & (1u << p)) s += (s.empty() ? "" : ",") + PartText(p);
            return s.empty() ? std::string("-") : s;
        }

        float Bump3(const Npc& a_n, int a_ch) {
            if (a_ch < kRootXY) return a_n.z[a_ch][1] - 0.5f * (a_n.z[a_ch][0] + a_n.z[a_ch][2]);
            const auto& p  = a_n.hxy[a_ch - kRootXY];
            const float dx = p[1][0] - 0.5f * (p[0][0] + p[2][0]), dy = p[1][1] - 0.5f * (p[0][1] + p[2][1]);
            return std::sqrt(dx * dx + dy * dy);
        }

        std::atomic<std::uint64_t> c_src[kSrcCount]{};
        std::uint64_t g_seg[kSegCount]{};
        std::int64_t  g_lapUs = 0, g_selfT0 = 0;
        std::uint64_t g_selfUs = 0;
        std::uint32_t g_cySeen = 0;
        bool          g_cyHave = false;
        RigWorld::JitterCounts g_jc{};
        bool          g_jcHave = false;

        struct Row {
            std::uint64_t frame{ 0 };
            std::uint32_t steps{ 0 };
            float         dtMs{ 0.f };
            bool          full{ false };
            bool          lanes{ false };
            std::uint32_t cy[FrameLanes::kCycleFields]{};
            std::uint64_t seg[kSegs]{};
            std::uint64_t src[kSrcCount]{};
            std::int64_t  made{ 0 }, destroyed{ 0 };
            std::uint64_t built{ 0 };
            std::uint32_t npcPts{ 0 }, npcBegan{ 0 }, npcEnded{ 0 }, npcGroups{ 0 }, npcLive{ 0 }, npcLost{ 0 };
        };
        Row  g_ring[kRing];
        Row& RowOf(std::uint64_t a_f) { return g_ring[a_f % kRing]; }
        bool Has(std::uint64_t a_f) { return a_f > 0 && RowOf(a_f).frame == a_f; }
        bool Full(std::uint64_t a_f) { return Has(a_f) && RowOf(a_f).full; }

        struct PairAgg { std::uint32_t ga{ 0 }, gb{ 0 }, pts{ 0 }, began{ 0 }, ended{ 0 }, maskA{ 0 }, maskB{ 0 }; bool dead{ false }; };
        struct PairFrame { std::uint64_t frame{ 0 }; int n{ 0 }; std::uint32_t moreEv{ 0 }; PairAgg p[kPairsPerFrame]{}; };
        PairFrame g_pf[kRing];
        struct Live { std::uint32_t ga, gb, pa, pb; std::uint64_t since; };
        std::unordered_map<std::uint64_t, Live> g_live;
        struct PairWin { std::uint32_t ga{ 0 }, gb{ 0 }; std::uint64_t pts{ 0 }, frames{ 0 }, began{ 0 }, ended{ 0 }; std::uint64_t part[2][32]{}; };
        std::vector<PairWin> g_pw;
        std::uint64_t        g_pwEvents = 0, g_pwLost = 0;
        Diag::NpcPairEvent   g_ev[Diag::kNpcPairRing];
        PairWin& WinOf(std::uint32_t a_ga, std::uint32_t a_gb) {
            for (auto& w : g_pw)
                if (w.ga == a_ga && w.gb == a_gb) return w;
            g_pw.emplace_back();
            g_pw.back().ga = a_ga;
            g_pw.back().gb = a_gb;
            return g_pw.back();
        }
        std::uint64_t PairKey(const void* a_a, const void* a_b) {
            return (static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(a_a)) * 0x9E3779B97F4A7C15ull) ^
                   static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(a_b));
        }

        std::uint32_t GroupOf(RE::NiAVObject* a_node) {
            auto* co = a_node ? a_node->collisionObject.get() : nullptr;
            if (!co) return 0u;
            auto* body = static_cast<RE::bhkCollisionObject*>(co)->GetRigidBody();
            auto* rb   = body ? body->GetRigidBody() : nullptr;
            auto* col  = rb ? rb->GetCollidableRW() : nullptr;
            return col ? static_cast<std::uint32_t>(col->broadPhaseHandle.collisionFilterInfo.filter >> 16) : 0u;
        }
        void ReadGroups() {
            for (auto& [nid, n] : g_npc) n.group = GroupOf(n.node[2] ? n.node[2].get() : n.node[1].get());
        }
        std::string GroupName(std::uint32_t a_g) {
            if (a_g)
                for (const auto& [nid, n] : g_npc)
                    if (n.group == a_g) return fmt::format("{:08X} '{}'", nid, n.name);
            return fmt::format("group {:04X} (no NPC near him)", a_g);
        }

        void DrainPairs(Row& a_r) {
            std::uint32_t lost = 0;
            const int     n    = Diag::DrainNpcPairs(g_ev, Diag::kNpcPairRing, lost);
            PairFrame&    pf   = g_pf[a_r.frame % kRing];
            pf                 = PairFrame{};
            pf.frame           = a_r.frame;
            a_r.npcLost        = lost;
            g_pwLost += lost;
            g_pwEvents += static_cast<std::uint64_t>(n > 0 ? n : 0);
            for (int i = 0; i < n; ++i) {
                const Diag::NpcPairEvent& e  = g_ev[i];
                const std::uint32_t       ga = e.fa >> 16, gb = e.fb >> 16, pa = (e.fa >> 8) & 0x1Fu, pb = (e.fb >> 8) & 0x1Fu;
                PairAgg*                  p  = nullptr;
                for (int k = 0; k < pf.n && !p; ++k)
                    if (pf.p[k].ga == ga && pf.p[k].gb == gb) p = &pf.p[k];
                if (!p && pf.n < kPairsPerFrame) {
                    p     = &pf.p[pf.n++];
                    p->ga = ga;
                    p->gb = gb;
                } else if (!p)
                    ++pf.moreEv;
                PairWin& w = WinOf(ga, gb);
                if (e.kind == 0) {
                    ++a_r.npcPts;
                    ++w.pts;
                    ++w.part[0][pa];
                    ++w.part[1][pb];
                    if (p) {
                        ++p->pts;
                        p->maskA |= 1u << pa;
                        p->maskB |= 1u << pb;
                    }
                } else if (e.kind == 1) {
                    ++a_r.npcBegan;
                    ++w.began;
                    if (p) ++p->began;
                    g_live[PairKey(e.bodyA, e.bodyB)] = Live{ ga, gb, pa, pb, a_r.frame };
                } else {
                    ++a_r.npcEnded;
                    ++w.ended;
                    if (p) ++p->ended;
                    g_live.erase(PairKey(e.bodyA, e.bodyB));
                }
                if (p && ((e.fa & 0x7Fu) == 32u || (e.fb & 0x7Fu) == 32u)) p->dead = true;
            }
            a_r.npcGroups = static_cast<std::uint32_t>(pf.n);
            for (int k = 0; k < pf.n; ++k)
                if (pf.p[k].pts) ++WinOf(pf.p[k].ga, pf.p[k].gb).frames;
            a_r.npcLive = static_cast<std::uint32_t>(g_live.size());
        }

        std::string RowText(const Row& a_r) {
            std::string       s   = fmt::format("#{} st {} dt {:.1f}", a_r.frame, a_r.steps, a_r.dtMs);
            const std::string npc = fmt::format(" | npc {} pts {} pairs +{} -{} live {}{}", a_r.npcPts, a_r.npcGroups, a_r.npcBegan, a_r.npcEnded,
                                                a_r.npcLive, a_r.npcLost ? fmt::format(" LOST {}", a_r.npcLost) : std::string());
            if (!a_r.full) return s + " (filled at the next frame)" + npc;
            const auto& y = a_r.cy;
            if (a_r.lanes) {
                s += fmt::format(" | wall {:.1f}", MsOf(y[FrameLanes::kCyWallUs]));
                if (y[FrameLanes::kCyRender])
                    s += fmt::format(" = pre {:.1f} rnd {:.1f} post {:.1f} wait {:.2f}", MsOf(y[FrameLanes::kCyPreUs]), MsOf(y[FrameLanes::kCyRenderUs]),
                                     MsOf(y[FrameLanes::kCyPostUs]), MsOf(y[FrameLanes::kCyWaitUs]));
                else
                    s += " (no scene render)";
                s += fmt::format(" phys {:.2f} PPB {:.2f}", MsOf(y[FrameLanes::kCyPhysUs]), MsOf(y[FrameLanes::kCyCbUs]));
                if (y[FrameLanes::kCyStepN] != a_r.steps) s += fmt::format(" [the lanes counted {} step(s)]", y[FrameLanes::kCyStepN]);
            } else
                s += " | lanes ?";
            s += " (";
            for (int i = 0; i < kSegs; ++i) s += fmt::format("{}{} {:.2f}", i ? " " : "", kSegName[i], MsOf(a_r.seg[i]));
            const auto& c = a_r.src;
            s += fmt::format(") | HC {:.2f} own {:.2f} join {:.2f} pcw {:.2f}/{} | room gath {} lock {:.2f} made {} in {} out {} | oth +{} -{} {:.2f}",
                             MsOf(c[kSrcTenantUs]), MsOf(c[kSrcHostUs]), MsOf(c[kSrcJoinUs]), MsOf(c[kSrcPcwStepUs]), c[kSrcPcwStepped], c[kSrcGathers],
                             MsOf(c[kSrcGatherLockUs]), a_r.made, c[kSrcRoomAdded], a_r.destroyed, c[kSrcOthMade], c[kSrcOthOut], MsOf(c[kSrcOthUs]));
            if (a_r.built) s += fmt::format(" | built {}", a_r.built);
            if (c[kSrcLegScan] || c[kSrcWcScan] || c[kSrcLegCheck] || c[kSrcWcCheck])
                s += fmt::format(" | scan leg {} wc {} chk leg {} wc {}", c[kSrcLegScan], c[kSrcWcScan], c[kSrcLegCheck], c[kSrcWcCheck]);
            return s + npc;
        }
        std::string RingText(std::uint64_t a_last) {
            std::string s;
            for (int k = kRingShow - 1; k >= 0; --k) {
                const std::uint64_t f = a_last - static_cast<std::uint64_t>(k);
                if (Has(f)) s += (s.empty() ? "" : " || ") + RowText(RowOf(f));
            }
            return s.empty() ? std::string("(no row)") : s;
        }

        std::string PairsText(std::uint64_t a_last) {
            struct G { std::uint32_t ga, gb, pts[kRingShow], maskA, maskB, began, ended, live; bool dead; };
            std::vector<G> gs;
            std::uint32_t  moreEv = 0;
            auto at = [&](std::uint32_t a_ga, std::uint32_t a_gb) -> G& {
                for (auto& g : gs)
                    if (g.ga == a_ga && g.gb == a_gb) return g;
                gs.push_back(G{ a_ga, a_gb, {}, 0u, 0u, 0u, 0u, 0u, false });
                return gs.back();
            };
            for (int k = 0; k < kRingShow; ++k) {
                const std::uint64_t f  = a_last - static_cast<std::uint64_t>(kRingShow - 1 - k);
                const PairFrame&    pf = g_pf[f % kRing];
                if (f == 0 || pf.frame != f) continue;
                moreEv += pf.moreEv;
                for (int i = 0; i < pf.n; ++i) {
                    const PairAgg& p = pf.p[i];
                    G&             g = at(p.ga, p.gb);
                    g.pts[k] += p.pts;
                    g.maskA |= p.maskA;
                    g.maskB |= p.maskB;
                    g.began += p.began;
                    g.ended += p.ended;
                    g.dead = g.dead || p.dead;
                }
            }
            for (const auto& [key, l] : g_live) {
                G& g = at(l.ga, l.gb);
                ++g.live;
                g.maskA |= 1u << l.pa;
                g.maskB |= 1u << l.pb;
            }
            if (gs.empty()) return moreEv ? fmt::format("{} event(s) of pairs over the list", moreEv) : std::string("none");
            ReadGroups();
            std::string s;
            for (const G& g : gs)
                s += fmt::format("{}{} x {}: points {}/{}/{}/{}, parts {} x {}, began {} ended {}, live body pairs {}{}", s.empty() ? "" : "; ",
                                 GroupName(g.ga), GroupName(g.gb), g.pts[0], g.pts[1], g.pts[2], g.pts[3], MaskText(g.maskA), MaskText(g.maskB), g.began,
                                 g.ended, g.live, g.dead ? " (a dead body's layer 32)" : "");
            if (moreEv) s += fmt::format("; + {} event(s) of pairs over a frame's list of {}", moreEv, kPairsPerFrame);
            return s;
        }

        enum Col : int { kCWall, kCPre, kCRnd, kCPost, kCWait, kCPhys, kCPpb, kCHostLap, kCHc, kCJoin, kCPcw, kCLock, kCRoom, kCOth, kCNpc, kCDt, kCols };
        constexpr const char* kColName[kCols] = { "wall", "before-render", "render", "after-render", "waits-for-jobs", "physics update", "PPB frame code",
                                                  "PPB host lap", "HC frame calls", "PCW join", "PCW steps joined", "room read lock",
                                                  "room bodies made + destroyed (n)", "other-NPC copies", "NPC x NPC points (n)",
                                                  "the NEXT frame's dt (the switch frame's own)" };
        struct Acc { std::uint64_t n{ 0 }, nLanes{ 0 }, nRender{ 0 }; double v[kCols]{}; };
        Acc           g_aUp, g_aDown, g_aAll;
        std::uint64_t g_wSw[4][4]{};
        std::uint64_t g_wSwLines = 0, g_wHopAll = 0, g_wHopNpc = 0;
        void AccAdd(Acc& a_a, const Row& a_r, float a_dtNext) {
            ++a_a.n;
            const auto& y = a_r.cy;
            if (a_r.lanes) {
                ++a_a.nLanes;
                a_a.v[kCWall] += MsOf(y[FrameLanes::kCyWallUs]);
                a_a.v[kCPhys] += MsOf(y[FrameLanes::kCyPhysUs]);
                a_a.v[kCPpb] += MsOf(y[FrameLanes::kCyCbUs]);
                if (y[FrameLanes::kCyRender]) {
                    ++a_a.nRender;
                    a_a.v[kCPre] += MsOf(y[FrameLanes::kCyPreUs]);
                    a_a.v[kCRnd] += MsOf(y[FrameLanes::kCyRenderUs]);
                    a_a.v[kCPost] += MsOf(y[FrameLanes::kCyPostUs]);
                    a_a.v[kCWait] += MsOf(y[FrameLanes::kCyWaitUs]);
                }
            }
            a_a.v[kCHostLap] += MsOf(a_r.seg[kSegHost]);
            a_a.v[kCHc] += MsOf(a_r.src[kSrcTenantUs]);
            a_a.v[kCJoin] += MsOf(a_r.src[kSrcJoinUs]);
            a_a.v[kCPcw] += MsOf(a_r.src[kSrcPcwStepUs]);
            a_a.v[kCLock] += MsOf(a_r.src[kSrcGatherLockUs]);
            a_a.v[kCRoom] += static_cast<double>(a_r.made + a_r.destroyed);
            a_a.v[kCOth] += MsOf(a_r.src[kSrcOthUs]);
            a_a.v[kCNpc] += static_cast<double>(a_r.npcPts);
            a_a.v[kCDt] += a_dtNext;
        }
        double Mean(const Acc& a_a, int a_c) {
            const std::uint64_t n = (a_c >= kCPre && a_c <= kCWait) ? a_a.nRender : (a_c <= kCPpb ? a_a.nLanes : a_a.n);
            return n ? a_a.v[a_c] / static_cast<double>(n) : 0.0;
        }
        void RingClearWindow() {
            g_aUp = g_aDown = g_aAll = Acc{};
            for (auto& r : g_wSw)
                for (auto& x : r) x = 0;
            g_wSwLines = g_wHopAll = g_wHopNpc = 0;
            g_pw.clear();
            g_pwEvents = g_pwLost = 0;
        }

        void RingFrame(const Ctx& a_c) {
            const std::uint64_t f = g_frame;

            std::uint64_t src[kSrcCount]{};
            for (int i = 0; i < kSrcCount; ++i) src[i] = c_src[i].exchange(0, std::memory_order_relaxed);
            std::uint64_t seg[kSegs]{};
            for (int i = 0; i < kSegCount; ++i) {
                seg[i]   = g_seg[i];
                g_seg[i] = 0;
            }
            seg[kSegCount] = g_selfUs;
            std::uint32_t cy[FrameLanes::kCycleFields]{}, seq = 0;
            const bool    cyOk = FrameLanes::LastCycle(cy, seq);
            const bool    one  = cyOk && g_cyHave && seq == g_cySeen + 1;
            if (cyOk) {
                g_cySeen = seq;
                g_cyHave = true;
            }
            RigWorld::JitterCounts jc{};
            RigWorld::ReadJitterCounts(jc);
            if (Has(f - 1)) {
                Row& r  = RowOf(f - 1);
                r.full  = true;
                r.lanes = one;
                if (one) std::memcpy(r.cy, cy, sizeof cy);
                std::memcpy(r.seg, seg, sizeof seg);
                std::memcpy(r.src, src, sizeof src);
                if (g_jcHave) {
                    r.made      = jc.roomMade - g_jc.roomMade;
                    r.destroyed = jc.roomDestroyed - g_jc.roomDestroyed;
                    r.built     = jc.built - g_jc.built;
                }
            }
            g_jc     = jc;
            g_jcHave = true;

            Row& t  = RowOf(f);
            t       = Row{};
            t.frame = f;
            t.steps = a_c.steps;
            t.dtMs  = a_c.dtMs;
            DrainPairs(t);

            if (!Full(f - 1)) return;
            AccAdd(g_aAll, RowOf(f - 1), t.dtMs);
            if (!Full(f - 2)) return;
            const Row& a = RowOf(f - 2);
            const Row& b = RowOf(f - 1);
            if (a.steps == b.steps) return;
            ++g_wSw[a.steps >= 3 ? 3 : a.steps][b.steps >= 3 ? 3 : b.steps];
            AccAdd(b.steps > a.steps ? g_aUp : g_aDown, a, b.dtMs);
            ++g_wSwLines;
            logger::info("HOPLOG SWITCH frame {}: Havok steps {} -> {} (then {} at frame {}) | dt {:.1f} -> {:.1f} ms | the ring, oldest first (#{} = the "
                         "switch frame; the frame before it = the one whose LENGTH set its dt; the columns: HOPLOG SWITCH RING's ON line): {} | NPC x NPC "
                         "ragdoll contact in those frames (J7 I-1): {}",
                         b.frame, a.steps, b.steps, t.steps, f, a.dtMs, b.dtMs, b.frame, RingText(f - 1), PairsText(f - 1));
        }
        void RingOn() {
            for (auto& r : g_ring) r = Row{};
            for (auto& p : g_pf) p = PairFrame{};
            g_live.clear();
            for (auto& x : c_src) x.store(0, std::memory_order_relaxed);
            for (auto& x : g_seg) x = 0;
            g_lapUs  = 0;
            g_selfUs = 0;
            g_cyHave = false;
            g_jcHave = false;
            std::uint32_t lost = 0;
            (void)Diag::DrainNpcPairs(g_ev, Diag::kNpcPairRing, lost);
            logger::info("HOPLOG SWITCH RING (B28): ON - a row per frame; ONE `HOPLOG SWITCH` line on EVERY change of the Havok step count with "
                         "the switch frame and the three before it + who touched whom; the same ring on every HOP line; `HOPLOG SWITCH (10 s)` + "
                         "`HOPLOG PAIRS (10 s)` | a row (ms): st = Havok steps, dt = the game's frame time, wall = FrameLanes' join to join (pre / rnd "
                         "/ post / wait = before-render / render / after-render / waits-for-jobs), phys = the physics update, PPB = PPB's whole frame "
                         "code, (misc brst leg wc wpn host tail hop) = its parts (host holds HC's calls; hop = HOPLOG's own), HC = Havok Converter's "
                         "frame calls, own = the PCW host's own code, join = its wait for the private worlds, pcw = the private steps joined / worlds, "
                         "room = gathers / read lock / bodies made / added (in) / destroyed (out), oth = other-NPC copies made / out / ms, built = PCWs "
                         "built, scan / chk = LegSet's and WcBody's scans and size checks, npc = NPC x NPC ragdoll contact points / group pairs / "
                         "began / ended / live body pairs | FrameLanes {} | NPC x NPC contacts: Diag's contact listener on the game world (apiTouch "
                         "{}) | + x / y channels root-xy, COM-xy, Spine2-xy, controller-xy (a one-frame SIDEWAYS move: MOVED SIDEWAYS) | LOG ONLY: "
                         "nothing is written",
                         FrameLanes::Installed() ? "installed (bFrameLanes 1): wall / lanes / phys / PPB are measured"
                                                 : "NOT installed (PPB.ini bFrameLanes 0): every row reads `lanes ?`",
                         ObjectHold::ApiTouchEnabled() ? 1 : 0);
        }
        void RingOff() {
            g_live.clear();
            for (auto& r : g_ring) r = Row{};
        }

        void RingWindowLines() {
            constexpr const char* kStepN[4] = { "0", "1", "2", "3+" };
            std::string sw, cols;
            for (int a = 0; a < 4; ++a)
                for (int b = 0; b < 4; ++b)
                    if (g_wSw[a][b]) sw += fmt::format("{}{} -> {}: {}", sw.empty() ? "" : ", ", kStepN[a], kStepN[b], g_wSw[a][b]);
            for (int c = 0; c < kCols; ++c)
                cols += fmt::format("{}{} {:.2f} / {:.2f} / {:.2f}", c ? ", " : "", kColName[c], Mean(g_aUp, c), Mean(g_aDown, c), Mean(g_aAll, c));
            logger::info("HOPLOG SWITCH (10 s): {} change(s) of the Havok step count ({}) - into MORE steps {} (with lanes {}), into FEWER {} (with lanes "
                         "{}); all frames {} (with lanes {}) | each column's mean at t-1 (the frame BEFORE the switch frame: its length set the switch "
                         "frame's dt; ms unless (n)), into more / into fewer / all frames: {} | HOP frames with an NPC x NPC ragdoll contact (points or a "
                         "live body pair) at the hop frame: {} of {}",
                         g_wSwLines, sw.empty() ? std::string("none") : sw, g_aUp.n, g_aUp.nLanes, g_aDown.n, g_aDown.nLanes, g_aAll.n, g_aAll.nLanes, cols,
                         g_wHopNpc, g_wHopAll);
            std::string pl;
            if (!g_pw.empty()) ReadGroups();
            for (const PairWin& w : g_pw) {
                std::string a, b;
                for (std::uint32_t p = 0; p < 32; ++p) {
                    if (w.part[0][p]) a += fmt::format("{}{} {}", a.empty() ? "" : ", ", PartText(p), w.part[0][p]);
                    if (w.part[1][p]) b += fmt::format("{}{} {}", b.empty() ? "" : ", ", PartText(p), w.part[1][p]);
                }
                pl += fmt::format("{}{} x {}: {} frame(s) with points, {} point event(s), began {} ended {}, points per part {} x {}", pl.empty() ? "" : " | ",
                                  GroupName(w.ga), GroupName(w.gb), w.frames, w.pts, w.began, w.ended, a.empty() ? std::string("-") : a,
                                  b.empty() ? std::string("-") : b);
            }
            logger::info("HOPLOG PAIRS (10 s): NPC x NPC ragdoll contact events {} ({} lost: Diag's ring was full or overwritten), live body pairs now {} | {} "
                         "| (Diag's contact listener on the game world records them while hopLog is 1; it is installed while apiTouch is 1 (now {}), "
                         "`perf` is armed or perfContactKeep decimates)",
                         g_pwEvents, g_pwLost, g_live.size(), pl.empty() ? std::string("no NPC x NPC ragdoll contact in this window") : pl,
                         ObjectHold::ApiTouchEnabled() ? 1 : 0);
        }
        struct SelfTime {
            SelfTime() { g_selfT0 = NowUs(); }
            ~SelfTime() {
                const std::int64_t n = NowUs();
                g_selfUs             = n > g_selfT0 ? static_cast<std::uint64_t>(n - g_selfT0) : 0u;
                g_lapUs              = n;
            }
        };

        void Retire(Npc& a_n) {
            bool any = static_cast<bool>(a_n.rootHold);
            for (const auto& x : a_n.node) any = any || static_cast<bool>(x);
            if (!any || !FrameLanes::HeldListOn()) return;
            FrameLanes::HeldTree t;
            t.root = std::move(a_n.rootHold);
            for (auto& x : a_n.node) t.Take(x);
            FrameLanes::DeferRelease(std::move(t));
        }
        float Dist3(const float a[3], const float b[3]) {
            const float d[3]{ a[0] - b[0], a[1] - b[1], a[2] - b[2] };
            return std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        }
        void ClearWindow() {
            g_wFrames = g_wHop = g_wSnaps = 0;
            for (auto& x : g_wHopCh) x = 0;
            for (auto& x : g_wSingle) x = 0;
            for (auto& x : g_wSteps) x = 0;
            for (auto& x : g_wHopSteps) x = 0;
            g_wDtSum = g_wHopDtSum = 0.0;
            g_wPivHealed = g_wHopPivHealed = 0;
            RingClearWindow();
        }
    }

    void NoteStepOn(float a_dt) {
        c_steps.fetch_add(1, std::memory_order_relaxed);
        const std::uint32_t us = (std::isfinite(a_dt) && a_dt > 0.f) ? static_cast<std::uint32_t>(a_dt * 1e6f + 0.5f) : 0u;
        c_stepDtUs.fetch_add(us, std::memory_order_relaxed);
        MaxU32(c_stepDtMaxUs, us);
    }
    void NoteDriveOn() { c_drives.fetch_add(1, std::memory_order_relaxed); }
    void NotePostPhysicsOn() { c_post.fetch_add(1, std::memory_order_relaxed); }
    void NoteHeelAOn(float a_heelU) {
        c_heelA.fetch_add(1, std::memory_order_relaxed);
        c_heelAmu.fetch_add(MilliU(a_heelU), std::memory_order_relaxed);
    }
    void NoteHeelBOn(float a_subU) {
        c_heelB.fetch_add(1, std::memory_order_relaxed);
        c_heelBmu.fetch_add(MilliU(a_subU), std::memory_order_relaxed);
    }
    void NotePivCheckOn(int a_writeBacks) {
        c_piv.fetch_add(1, std::memory_order_relaxed);
        if (a_writeBacks > 0) c_pivHealed.fetch_add(static_cast<std::uint32_t>(a_writeBacks), std::memory_order_relaxed);
    }

    void NoteSrcOn(Src a_s, double a_v) {
        if (a_s < 0 || a_s >= kSrcCount || !(a_v > 0.0) || !(a_v < 1.0e15)) return;
        c_src[a_s].fetch_add(static_cast<std::uint64_t>(a_v + 0.5), std::memory_order_relaxed);
    }
    void LapOn(Seg a_s) {
        const std::int64_t n = NowUs();
        if (a_s >= 0 && a_s < kSegCount && g_lapUs > 0 && n > g_lapUs) g_seg[a_s] += static_cast<std::uint64_t>(n - g_lapUs);
        g_lapUs = n;
    }

    void OnFrame() {
        const bool  hop   = ObjectHold::HopLogOn();
        const float snapU = ObjectHold::HopSnapU();
        const bool  snap  = hop && snapU > 0.f;
        g_count.store(hop, std::memory_order_relaxed);
        ++g_frame;
        if (!hop) {
            if (g_was) {
                g_was = false;
                for (auto& kv : g_npc) Retire(kv.second);
                g_npc.clear();
                ClearWindow();
                RingOff();
                logger::info("HOPLOG: OFF (hopLog 0) - nothing is read; its nodes were let go");
            }
            return;
        }
        const auto now = std::chrono::steady_clock::now();
        const SelfTime selfTime;
        if (!g_was) {
            g_was  = true;
            g_win0 = now;
            ClearWindow();
            for (auto& c : g_ctx) c = Ctx{};
            logger::info("HOPLOG: ON - hopLog {} (two or more STANDING NPCs whose absolute height bumps >= {:.2f} u together on one channel for one frame "
                         "= one line), hopSnapU {:.0f} (a whole-body move of that many u per 1/90 s or more = one SNAP line, while hopLog is 1; 0 = off) | LOG ONLY: nothing "
                         "is written | NPCs within {:.0f} u of you",
                         hop ? 1 : 0, ObjectHold::HopLogU(), snapU, ObjectHold::PoseSpikeRangeU());
            RingOn();
        }

        Ctx c;
        c.frame                 = g_frame;
        c.dtMs                  = RE::GetSecondsSinceLastFrame() * 1000.f;
        c.steps                 = c_steps.exchange(0, std::memory_order_relaxed);
        c.drives                = c_drives.exchange(0, std::memory_order_relaxed);
        c.post                  = c_post.exchange(0, std::memory_order_relaxed);
        c.heelA                 = c_heelA.exchange(0, std::memory_order_relaxed);
        c.heelB                 = c_heelB.exchange(0, std::memory_order_relaxed);
        c.piv                   = c_piv.exchange(0, std::memory_order_relaxed);
        c.pivHealed             = c_pivHealed.exchange(0, std::memory_order_relaxed);
        const std::uint64_t dtUs = c_stepDtUs.exchange(0, std::memory_order_relaxed);
        c.stepDtAvgMs           = c.steps ? static_cast<float>(static_cast<double>(dtUs) / 1000.0 / c.steps) : 0.f;
        c.stepDtMaxMs           = static_cast<float>(c_stepDtMaxUs.exchange(0, std::memory_order_relaxed)) / 1000.f;
        c.heelAU                = static_cast<float>(static_cast<double>(c_heelAmu.exchange(0, std::memory_order_relaxed)) / 1000.0);
        c.heelBU                = static_cast<float>(static_cast<double>(c_heelBmu.exchange(0, std::memory_order_relaxed)) / 1000.0);
        g_ctx[0] = g_ctx[1];
        g_ctx[1] = g_ctx[2];
        g_ctx[2] = c;
        RingFrame(c);
        for (int ch = 0; ch < kChannels; ++ch) {
            g_up[ch].clear();
            g_down[ch].clear();
        }

        auto* player = RE::PlayerCharacter::GetSingleton();
        auto* pl     = RE::ProcessLists::GetSingleton();
        if (!player || !pl) return;
        const float range    = ObjectHold::PoseSpikeRangeU();
        const float hopU     = ObjectHold::HopLogU();
        const auto  ppos     = player->GetPosition();
        int         standing = 0;
        for (auto& h : pl->highActorHandles) {
            auto       ap = h.get();
            RE::Actor* a  = ap.get();
            if (!a || a == player || !a->Is3DLoaded()) continue;
            if (a->GetPosition().GetDistance(ppos) > range) continue;
            auto* root = a->Get3D();
            if (!root) continue;
            const std::uint32_t id = a->GetFormID();
            Npc&                n  = g_npc[id];

            bool stale = n.rootSeen != static_cast<const void*>(root) || g_frame - n.resolvedAt > 180;
            for (int k = 0; !stale && k < kNodes; ++k)
                if (n.node[k] && !n.node[k]->parent) stale = true;
            if (stale) {
                Retire(n);
                for (int k = 0; k < kNodes; ++k) n.node[k].reset(root->GetObjectByName(RE::BSFixedString(kNodeName[k])));
                if (n.rootSeen != static_cast<const void*>(root)) n.hist = 0;
                n.rootSeen   = root;
                n.resolvedAt = g_frame;
                n.rootHold.reset(root);
            }
            if (n.name.empty()) {
                const char* nm = a->GetDisplayFullName();
                n.name         = nm ? nm : "";
            }

            if (n.hist > 0 && n.sampleFrame + 1 != g_frame) n.hist = 0;
            n.sampleFrame = g_frame;
            for (int ch = 0; ch < kChannels; ++ch) {
                n.z[ch][0]  = n.z[ch][1];
                n.z[ch][1]  = n.z[ch][2];
                n.ok[ch][0] = n.ok[ch][1];
                n.ok[ch][1] = n.ok[ch][2];
                n.ok[ch][2] = false;
            }
            for (int k = 0; k < 2; ++k) {
                n.xy[0][k] = n.xy[1][k];
                n.xy[1][k] = n.xy[2][k];
            }
            for (auto& h : n.hxy) {
                std::memcpy(h[0], h[1], sizeof h[0]);
                std::memcpy(h[1], h[2], sizeof h[1]);
            }

            n.z[kRoot][2]  = root->world.translate.z;
            n.ok[kRoot][2] = std::isfinite(n.z[kRoot][2]);
            const auto pos  = a->GetPosition();
            n.z[kActor][2]  = pos.z;
            n.ok[kActor][2] = std::isfinite(pos.z);
            if (n.node[0]) {
                n.z[kHeel][2]  = n.node[0]->local.translate.z;
                n.ok[kHeel][2] = std::isfinite(n.z[kHeel][2]);
            }
            for (int k = 1; k < kNodes; ++k)
                if (n.node[k]) {
                    n.z[kHeel + k][2]  = n.node[k]->world.translate.z;
                    n.ok[kHeel + k][2] = std::isfinite(n.z[kHeel + k][2]);
                }
            if (auto* cc = a->GetCharController()) {
                RE::hkVector4 hp{};
                cc->GetPosition(hp, false);
                alignas(16) float cp[4];
                _mm_store_ps(cp, hp.quad);
                n.z[kCtrl][2]  = cp[2];
                n.ok[kCtrl][2] = std::isfinite(cp[2]);
                n.hxy[3][2][0]    = cp[0];
                n.hxy[3][2][1]    = cp[1];
                n.ok[kCtrlXY][2]  = std::isfinite(cp[0] + cp[1]);
            }
            n.xy[2][0] = root->world.translate.x;
            n.xy[2][1] = root->world.translate.y;

            n.hxy[0][2][0]    = root->world.translate.x;
            n.hxy[0][2][1]    = root->world.translate.y;
            n.ok[kRootXY][2]  = std::isfinite(n.hxy[0][2][0] + n.hxy[0][2][1]);
            for (int k = 1; k <= 2; ++k)
                if (n.node[k]) {
                    n.hxy[k][2][0]        = n.node[k]->world.translate.x;
                    n.hxy[k][2][1]        = n.node[k]->world.translate.y;
                    n.ok[kRootXY + k][2]  = std::isfinite(n.hxy[k][2][0] + n.hxy[k][2][1]);
                }

            if (snap) {
                if (n.hist == 0) n.snapOk = false;
                float sp[3]{};
                const bool spOk = static_cast<bool>(n.node[2]);
                if (spOk) {
                    const auto& t = n.node[2]->world.translate;
                    sp[0] = t.x;
                    sp[1] = t.y;
                    sp[2] = t.z;
                }
                const float rp[3]{ root->world.translate.x, root->world.translate.y, root->world.translate.z };
                const float dt = g_ctx[2].dtMs / 1000.f;
                if (n.snapOk && dt > 1e-4f) {
                    const float rm = Dist3(rp, n.snapP[0]);
                    const float sm = spOk && n.snapSpOk ? Dist3(sp, n.snapP[1]) : 0.f;
                    const float r90 = rm / (dt * 90.f), s90 = sm / (dt * 90.f);
                    if (std::isfinite(r90)) n.snapMax[0] = (std::max)(n.snapMax[0], r90);
                    if (std::isfinite(s90)) n.snapMax[1] = (std::max)(n.snapMax[1], s90);
                    if (r90 >= snapU || s90 >= snapU) {
                        ++g_wSnaps;
                        logger::info("HOPLOG SNAP {:08X} '{}' frame {}: root {:.1f} u ({:.1f} u per 1/90 s), Spine2 {:.1f} u ({:.1f} u per 1/90 s) | dt {:.1f} ms, "
                                     "physics steps {} | PPB carries her PCW this frame: {} (her Spine2 moved {} 100 u in one frame - RigWorld's kJumpU)",
                                     id, n.name, g_frame, rm, r90, sm, s90, g_ctx[2].dtMs, g_ctx[2].steps, sm > 100.f ? "yes" : "no",
                                     sm > 100.f ? "more than" : "not more than");
                    }
                }
                std::memcpy(n.snapP[0], rp, sizeof rp);
                std::memcpy(n.snapP[1], sp, sizeof sp);
                n.snapOk   = true;
                n.snapSpOk = spOk;
            }
            if (n.hist < 3) ++n.hist;
            if (n.hist < 3 || !hop) continue;

            const float dts = (g_ctx[1].dtMs + g_ctx[2].dtMs) / 1000.f;
            const float hx = n.xy[2][0] - n.xy[0][0], hy = n.xy[2][1] - n.xy[0][1];
            if (!(dts > 0.f) || !(std::sqrt(hx * hx + hy * hy) / dts < 10.f)) continue;
            ++standing;
            for (int ch = 0; ch < kChannels; ++ch) {
                if (!n.ok[ch][0] || !n.ok[ch][1] || !n.ok[ch][2]) continue;
                const float d = Bump3(n, ch);
                if (!std::isfinite(d)) continue;
                n.maxD[ch] = (std::max)(n.maxD[ch], std::abs(d));
                if (std::abs(d) >= hopU) (d > 0.f ? g_up[ch] : g_down[ch]).push_back(Bump{ id, d });
            }
        }

        for (auto it = g_npc.begin(); it != g_npc.end();) {
            if (it->second.sampleFrame != g_frame) {
                Retire(it->second);
                it = g_npc.erase(it);
            } else
                ++it;
        }

        if (hop && g_ctx[0].frame != 0) {
            const Ctx& p  = g_ctx[1];
            const int  sb = p.steps >= 3 ? 3 : static_cast<int>(p.steps);
            ++g_wFrames;
            ++g_wSteps[sb];
            g_wDtSum += p.dtMs;
            g_wPivHealed += p.pivHealed;
            int   bestCh = -1, bestN = 0;
            bool  bestUp = true;
            float worst  = 0.f;
            for (int ch = 0; ch < kChannels; ++ch)
                for (int s = 0; s < 2; ++s) {
                    const auto& v = s ? g_down[ch] : g_up[ch];
                    if (v.size() == 1) ++g_wSingle[ch];
                    if (v.size() < 2) continue;
                    ++g_wHopCh[ch];
                    float w = 0.f;
                    for (const auto& b : v) w = (std::max)(w, std::abs(b.d));
                    if (static_cast<int>(v.size()) > bestN || (static_cast<int>(v.size()) == bestN && w > worst)) {
                        bestN  = static_cast<int>(v.size());
                        bestCh = ch;
                        bestUp = s == 0;
                        worst  = w;
                    }
                }
            if (bestN >= 2) {
                ++g_wHop;
                ++g_wHopSteps[sb];
                g_wHopDtSum += p.dtMs;
                g_wHopPivHealed += p.pivHealed;
                std::string per;
                for (const auto& [nid, n] : g_npc) {
                    bool in = false;
                    for (int ch = 0; ch < kChannels && !in; ++ch) {
                        if (g_up[ch].size() >= 2)
                            for (const auto& b : g_up[ch]) in = in || b.id == nid;
                        if (g_down[ch].size() >= 2)
                            for (const auto& b : g_down[ch]) in = in || b.id == nid;
                    }
                    if (!in) continue;
                    per += fmt::format("{}{:08X} '{}':", per.empty() ? "" : " | ", nid, n.name);
                    for (int ch = 0; ch < kChannels; ++ch)
                        if (n.ok[ch][0] && n.ok[ch][1] && n.ok[ch][2]) per += fmt::format(" {} {:+.2f}", kChName[ch], Bump3(n, ch));
                }
                ++g_wHopAll;
                if (Has(p.frame) && (RowOf(p.frame).npcPts || RowOf(p.frame).npcLive)) ++g_wHopNpc;
                const Ctx& a0 = g_ctx[0];
                const Ctx& a2 = g_ctx[2];
                logger::info("HOPLOG frame {}: {} of {} standing NPCs {} together (worst {:+.2f} u, channel {}) | frames t-2 / t-1 / t: dt {:.1f} / {:.1f} / {:.1f} "
                             "ms, physics steps {} / {} / {} (step dt at t-1 avg {:.2f} max {:.2f} ms), drives {} / {} / {}, postPhysics {} / {} / {} | the heel "
                             "fix at t-1: half A armed {} ({:.1f} u in all), half B subtracted {} ({:.1f} u in all) | PivGuard at t-1: {} check(s), {} pair(s) "
                             "written back | per NPC, d at t-1 (u): {} | the switch ring (B28; the hop frame = #{}; the columns: HOPLOG SWITCH RING's ON line): {} | "
                             "NPC x NPC ragdoll contact in those frames (J7 I-1): {}",
                             p.frame, bestN, standing, bestCh >= kRootXY ? "MOVED SIDEWAYS" : (bestUp ? "ROSE" : "DIPPED"), bestUp ? worst : -worst, kChName[bestCh], a0.dtMs, p.dtMs, a2.dtMs,
                             a0.steps, p.steps, a2.steps, p.stepDtAvgMs, p.stepDtMaxMs, a0.drives, p.drives, a2.drives, a0.post, p.post, a2.post, p.heelA,
                             p.heelAU, p.heelB, p.heelBU, p.piv, p.pivHealed, per, p.frame, RingText(p.frame), PairsText(p.frame));
            }
        }

        if (now - g_win0 >= std::chrono::seconds(10)) {
            g_win0 = now;
            std::string chs, top;
            for (int ch = 0; ch < kChannels; ++ch) chs += fmt::format("{}{} {} / {}", ch ? ", " : "", kChName[ch], g_wHopCh[ch], g_wSingle[ch]);
            for (auto& [nid, n] : g_npc) {
                top += fmt::format("{}{:08X} '{}':", top.empty() ? "" : " | ", nid, n.name);
                if (hop)
                    for (int ch = 0; ch < kChannels; ++ch) top += fmt::format(" {} {:.2f}", kChName[ch], n.maxD[ch]);
                for (float& x : n.maxD) x = 0.f;
                if (snap) top += fmt::format(" move per 1/90 s root {:.1f} Spine2 {:.1f}", n.snapMax[0], n.snapMax[1]);
                n.snapMax[0] = n.snapMax[1] = 0.f;
            }
            const double hf = g_wHop ? static_cast<double>(g_wHop) : 1.0, af = g_wFrames ? static_cast<double>(g_wFrames) : 1.0;
            logger::info("HOPLOG (10 s): hopLog {} (hopLogU {:.2f} u), hopSnapU {:.0f} | {} frame(s) judged, HOP frames {} - per channel (2+ NPCs together / one "
                         "NPC alone): {} | physics steps at t-1: HOP frames 0 {} / 1 {} / 2 {} / 3+ {} - all frames 0 {} / 1 {} / 2 {} / 3+ {} | the frame time "
                         "at t-1 avg: HOP frames {:.1f} ms, all {:.1f} ms | PivGuard write-backs at t-1: HOP frames {}, all {} | SNAP lines {} | per NPC, the "
                         "largest: {}",
                         hop ? 1 : 0, hopU, snapU, g_wFrames, g_wHop, chs, g_wHopSteps[0], g_wHopSteps[1], g_wHopSteps[2], g_wHopSteps[3], g_wSteps[0],
                         g_wSteps[1], g_wSteps[2], g_wSteps[3], g_wHopDtSum / hf, g_wDtSum / af, g_wHopPivHealed, g_wPivHealed, g_wSnaps, top);
            RingWindowLines();
            ClearWindow();
        }
    }
}

namespace JitRec {
    std::atomic<bool> g_on{ false };

    namespace {
        constexpr int         kNpcs      = 3;
        constexpr float       kRangeU    = 1500.f;
        constexpr float       kHk2U      = 1.0f / 0.0142875f;
        constexpr int         kPts0      = 7;
        constexpr int         kPts       = 10;
        enum Pt : int { kChinB = 0, kChinN, kHead, kRoot, kPos, kComN, kComB, kSp2B, kNeckB, kFarmB };
        enum Seat : std::uint8_t { kSeatF = 0, kSeatPre, kSeatPost, kSeatSB, kSeatSA, kSeatFrame, kSeatStep };
        constexpr int         kSeats     = 7;
        constexpr const char* kSeatName[kSeats] = { "F", "PRE", "POST", "SB", "SA", "FRAME", "STEP" };

        constexpr const char* kCsvHeader =
            "kind,t_us,frame,seat,step,tid,fid,name,chinBx,chinBy,chinBz,chinNx,chinNy,chinNz,headx,heady,headz,rootx,rooty,rootz,posx,posy,posz,"
            "comNx,comNy,comNz,comBx,comBy,comBz,dt_ms,sp2Bx,sp2By,sp2Bz,neckBx,neckBy,neckBz,farmBx,farmBy,farmBz";
        constexpr const char* kFrameOrder =
            "FRAME,t_us,frame,dt_ms,steps,step_dt_us,render_begin_us,render_end_us,higgsMinPhysFps,higgs_minPhysicsFrameRate,tid,flush_us,npcs,physSteps,umax";

        constexpr const char* kStepOrder = "STEP,t_us,frame,step,name,hold_s,settle_s,knobs,script,run";

        std::int64_t QpcFreq()
        {
            static const std::int64_t s_f = [] {
                LARGE_INTEGER q;
                ::QueryPerformanceFrequency(&q);
                return q.QuadPart > 0 ? static_cast<std::int64_t>(q.QuadPart) : static_cast<std::int64_t>(1);
            }();
            return s_f;
        }
        std::int64_t TicksToUs(std::int64_t a_t)
        {
            const std::int64_t f = QpcFreq();
            return (a_t / f) * 1000000 + ((a_t % f) * 1000000) / f;
        }
        std::int64_t QpcUs()
        {
            LARGE_INTEGER t;
            ::QueryPerformanceCounter(&t);
            return TicksToUs(static_cast<std::int64_t>(t.QuadPart));
        }
        std::uint32_t Tid() { return static_cast<std::uint32_t>(::GetCurrentThreadId()); }

        std::atomic<std::uint32_t> g_id[kNpcs]{};
        std::atomic<const void*>   g_drv[kNpcs]{};
        std::atomic<std::uint64_t> g_frame{ 1 };
        std::atomic<std::uint32_t> g_stepN{ 0 };
        thread_local std::uint32_t t_stepIdx = 0;
        std::atomic<double>        g_higgsRate{ -1.0 };
        std::atomic<std::int64_t>  g_lastFlushUs{ 0 };
        std::atomic<std::int64_t>  g_flushUs{ 0 };
        std::atomic<std::uint64_t> g_skipStale{ 0 };
        std::atomic<std::uint64_t> g_skipWorld{ 0 };
        std::atomic<std::uint32_t> g_errN{ 0 };
        std::atomic<std::uint64_t> g_sehN{ 0 };
        std::atomic<int>           g_bis{ 0 };

        struct Cache {
            std::uint64_t     stamp  = 0;
            RE::Actor*        actor  = nullptr;
            RE::NiAVObject*   root   = nullptr;
            RE::NiAVObject*   head   = nullptr;
            RE::NiAVObject*   com    = nullptr;
            RE::hkpRigidBody* headB  = nullptr;
            RE::hkpRigidBody* comB   = nullptr;
            RE::NiAVObject*   sp2    = nullptr;
            RE::NiAVObject*   neck   = nullptr;
            RE::NiAVObject*   farm   = nullptr;
            RE::hkpRigidBody* sp2B   = nullptr;
            RE::hkpRigidBody* neckB  = nullptr;
            RE::hkpRigidBody* farmB  = nullptr;
            bool              open   = false;
            bool              lTried = false, haveL = false;
            int               lSrc   = 0, lKids = -1;
            float             L[3]{};
        };
        struct Row {
            std::int64_t  tUs   = 0;
            std::uint64_t frame = 0;
            std::uint32_t tid = 0, fid = 0, ok = 0;
            std::uint32_t step = 0;
            std::uint8_t  seat = 0, slot = 0;
            float         v[kPts * 3]{};
            float         dtMs = -1.f;
            std::string   extra;
        };
        std::mutex                 g_mx;
        bool                       g_live = false;
        Cache                      g_cache[kNpcs];
        std::vector<Row>           g_buf;
        std::vector<std::uint32_t> g_stepDts;

        enum class State { kOff, kOn, kSelfStopped };
        std::mutex    g_fileMx;
        State         g_state = State::kOff;
        std::FILE*    g_file  = nullptr;
        std::string   g_path;
        std::uint64_t g_rows = 0, g_seatRows[kSeats]{};
        std::int64_t  g_t0Us = 0;
        std::string   g_pending;
        std::string   g_stopWhy;
        std::string   g_name[kNpcs], g_nameCsv[kNpcs];
        std::uint64_t g_recNo = 0, g_bisRec = 0;
        std::vector<Row> g_out;

        RE::TESObjectCELL* g_cell     = nullptr;
        bool               g_cellInt  = false;
        const void*        g_cellWs   = nullptr;
        float              g_knobLast = -2.f;
        std::vector<std::uint32_t> g_dtsF;

        void Err(const char* a_where, const char* a_what)
        {
            const std::uint32_t n = g_errN.fetch_add(1, std::memory_order_relaxed) + 1;
            if (n <= 5 || (n % 100) == 0)
                logger::error("JITREC error #{} at {}: {} (contained - the recorder goes on; nothing is written to the game)", n, a_where,
                              a_what ? a_what : "?");
        }

        const RE::BSFixedString& HeadName()
        {
            static const RE::BSFixedString s_n("NPC Head [Head]");
            return s_n;
        }
        const RE::BSFixedString& ComName()
        {
            static const RE::BSFixedString s_n("NPC COM [COM ]");
            return s_n;
        }

        const RE::BSFixedString& Sp2Name()
        {
            static const RE::BSFixedString s_n("NPC Spine2 [Spn2]");
            return s_n;
        }
        const RE::BSFixedString& NeckName()
        {
            static const RE::BSFixedString s_n("NPC Neck [Neck]");
            return s_n;
        }
        const RE::BSFixedString& FarmName()
        {
            static const RE::BSFixedString s_n("NPC R Forearm [RLar]");
            return s_n;
        }

        RE::hkpRigidBody* BodyOf(RE::NiAVObject* a_node)
        {
            auto* co = a_node ? a_node->collisionObject.get() : nullptr;
            if (!co) return nullptr;
            auto* bb = static_cast<RE::bhkCollisionObject*>(co)->GetRigidBody();
            return bb ? bb->GetRigidBody() : nullptr;
        }

        bool BodyPoint(RE::hkpRigidBody* a_b, const float* a_L, float a_out[3])
        {
            if (!a_b || (reinterpret_cast<std::uintptr_t>(a_b) & 7) != 0) return false;
            const auto& T = a_b->motion.motionState.transform;
            alignas(16) float t[4], c0[4], c1[4], c2[4];
            _mm_store_ps(t, T.translation.quad);
            _mm_store_ps(c0, T.rotation.col0.quad);
            _mm_store_ps(c1, T.rotation.col1.quad);
            _mm_store_ps(c2, T.rotation.col2.quad);
            for (int i = 0; i < 3; ++i) {
                float w = t[i];
                if (a_L) w += c0[i] * a_L[0] + c1[i] * a_L[1] + c2[i] * a_L[2];
                a_out[i] = w * kHk2U;
            }
            return std::isfinite(a_out[0]) && std::isfinite(a_out[1]) && std::isfinite(a_out[2]);
        }

        int ReadChinL(RE::hkpRigidBody* a_b, float a_L[3], int& a_kids, int a_cR, int a_cL, bool a_byRole)
        {
            a_kids = -1;
            auto* col = a_b ? a_b->GetCollidableRW() : nullptr;
            const RE::hkpShape* shape = col ? col->shape : nullptr;
            if (!shape) return 0;
            auto capOf = [](const RE::hkpShape* a_s) -> const RE::hkpCapsuleShape* {
                return (a_s && a_s->type == RE::hkpShapeType::kCapsule) ? static_cast<const RE::hkpCapsuleShape*>(a_s) : nullptr;
            };
            alignas(16) float a[4], b[4], c[4], d[4];
            if (shape->type == RE::hkpShapeType::kList) {
                const auto*        list = static_cast<const RE::hkpListShape*>(shape);
                const std::int32_t n    = list->childInfo.size();
                a_kids                  = n;
                const bool  pairOk = a_byRole ? (a_cR >= 0 && a_cR < n && a_cL >= 0 && a_cL < n) : n > 3;
                const auto* c2 = pairOk ? capOf(list->childInfo[a_byRole ? a_cR : 2].shape) : nullptr;
                const auto* c3 = pairOk ? capOf(list->childInfo[a_byRole ? a_cL : 3].shape) : nullptr;
                if (c2 && c3) {
                    _mm_store_ps(a, c2->vertexA.quad);
                    _mm_store_ps(b, c2->vertexB.quad);
                    _mm_store_ps(c, c3->vertexA.quad);
                    _mm_store_ps(d, c3->vertexB.quad);
                    for (int i = 0; i < 3; ++i) a_L[i] = 0.25f * (a[i] + b[i] + c[i] + d[i]);
                    return a_byRole ? 4 : 1;
                }
                const auto* k0 = n > 0 ? capOf(list->childInfo[0].shape) : nullptr;
                if (!k0) return 0;
                _mm_store_ps(b, k0->vertexB.quad);
                for (int i = 0; i < 3; ++i) a_L[i] = b[i];
                return a_byRole ? 5 : 2;
            }
            if (const auto* cap = capOf(shape)) {
                _mm_store_ps(b, cap->vertexB.quad);
                for (int i = 0; i < 3; ++i) a_L[i] = b[i];
                return 3;
            }
            return 0;
        }
        const char* LSrcText(int a_s)
        {
            switch (a_s) {
            case 1: return "the midpoint of head children C2 + C3 (chin R / L; jaw R / L on a beast head)";
            case 2: return "head list child 0's B point (no C2 / C3 capsules)";
            case 3: return "the head capsule's B point (not a list)";
            case 4: return "the midpoint of her ChinR + ChinL capsules (a rebuilt skeleton: by ROLE, WP3b)";
            case 5: return "head list child 0's B point (a rebuilt skeleton without a chin pair, or an unknown capsule layout - WP3b)";
            default: return "NOT READ (no head body / no capsule) - chinB and chinN print -1";
            }
        }
        void Put(Row& a_r, int a_p, const float a_w[3])
        {
            if (!std::isfinite(a_w[0]) || !std::isfinite(a_w[1]) || !std::isfinite(a_w[2])) return;
            for (int i = 0; i < 3; ++i) a_r.v[a_p * 3 + i] = a_w[i];
            a_r.ok |= 1u << a_p;
        }
        void PutN(Row& a_r, int a_p, const RE::NiPoint3& a_w)
        {
            const float w[3]{ a_w.x, a_w.y, a_w.z };
            Put(a_r, a_p, w);
        }

        void ReadAll(Row& a_r, const Cache& a_c, RE::Actor* a_actor)
        {
            float p[3];
            if (a_c.haveL && BodyPoint(a_c.headB, a_c.L, p)) Put(a_r, kChinB, p);
            if (a_c.haveL && a_c.head) {
                const RE::NiPoint3 Lu{ a_c.L[0] * kHk2U, a_c.L[1] * kHk2U, a_c.L[2] * kHk2U };
                PutN(a_r, kChinN, a_c.head->world * Lu);
            }
            if (a_c.head) PutN(a_r, kHead, a_c.head->world.translate);
            if (a_c.root) PutN(a_r, kRoot, a_c.root->world.translate);
            if (a_actor) PutN(a_r, kPos, a_actor->GetPosition());
            if (a_c.com) PutN(a_r, kComN, a_c.com->world.translate);
            if (BodyPoint(a_c.comB, nullptr, p)) Put(a_r, kComB, p);
            if (BodyPoint(a_c.sp2B, nullptr, p)) Put(a_r, kSp2B, p);
            if (BodyPoint(a_c.neckB, nullptr, p)) Put(a_r, kNeckB, p);
            if (BodyPoint(a_c.farmB, nullptr, p)) Put(a_r, kFarmB, p);
        }

        int SehFilter(unsigned long a_code)
        {
            return (a_code == EXCEPTION_ACCESS_VIOLATION || a_code == EXCEPTION_IN_PAGE_ERROR || a_code == EXCEPTION_DATATYPE_MISALIGNMENT)
                       ? EXCEPTION_EXECUTE_HANDLER
                       : EXCEPTION_CONTINUE_SEARCH;
        }
        struct NameSet {
            const RE::BSFixedString* head;
            const RE::BSFixedString* com;
            const RE::BSFixedString* sp2;
            const RE::BSFixedString* neck;
            const RE::BSFixedString* farm;
        };
        const NameSet& Names()
        {
            static const NameSet s_n{ &HeadName(), &ComName(), &Sp2Name(), &NeckName(), &FarmName() };
            return s_n;
        }

        void Resolve(Cache& a_c, RE::NiAVObject* a_root, const NameSet& a_n)
        {
            a_c.root  = a_root;
            a_c.head  = a_root->GetObjectByName(*a_n.head);
            a_c.com   = a_root->GetObjectByName(*a_n.com);
            a_c.sp2   = a_root->GetObjectByName(*a_n.sp2);
            a_c.neck  = a_root->GetObjectByName(*a_n.neck);
            a_c.farm  = a_root->GetObjectByName(*a_n.farm);
            a_c.headB = BodyOf(a_c.head);
            a_c.comB  = BodyOf(a_c.com);
            a_c.sp2B  = BodyOf(a_c.sp2);
            a_c.neckB = BodyOf(a_c.neck);
            a_c.farmB = BodyOf(a_c.farm);
        }
        bool SehResolve(Cache* a_c, RE::NiAVObject* a_root, const NameSet* a_n)
        {
            __try {
                Resolve(*a_c, a_root, *a_n);
                return true;
            } __except (SehFilter(GetExceptionCode())) {
                g_sehN.fetch_add(1, std::memory_order_relaxed);
                return false;
            }
        }
        bool SehReadAll(Row* a_r, const Cache* a_c, RE::Actor* a_actor)
        {
            __try {
                ReadAll(*a_r, *a_c, a_actor);
                return true;
            } __except (SehFilter(GetExceptionCode())) {
                g_sehN.fetch_add(1, std::memory_order_relaxed);
                return false;
            }
        }
        int SehChinL(RE::hkpRigidBody* a_b, float* a_L, int* a_kids, int a_cR, int a_cL, bool a_byRole)
        {
            __try {
                return ReadChinL(a_b, a_L, *a_kids, a_cR, a_cL, a_byRole);
            } __except (SehFilter(GetExceptionCode())) {
                g_sehN.fetch_add(1, std::memory_order_relaxed);
                *a_kids = -1;
                return -1;
            }
        }

        struct StepGot {
            int               k;
            std::uint32_t     id;
            RE::hkpRigidBody* b[5];
            bool              haveL;
            float             L[3];
        };
        constexpr int kStepPt[5] = { kChinB, kComB, kSp2B, kNeckB, kFarmB };

        void StepRead(const StepGot& a_g, const void* a_world, Row& a_r, std::uint32_t& a_skipWorld)
        {
            float p[3];
            for (int j = 0; j < 5; ++j) {
                RE::hkpRigidBody* b = a_g.b[j];
                if (!b || (j == 0 && !a_g.haveL)) continue;
                if (static_cast<const void*>(b->world) != a_world) {
                    ++a_skipWorld;
                    continue;
                }
                if (BodyPoint(b, j == 0 ? a_g.L : nullptr, p)) Put(a_r, kStepPt[j], p);
            }
        }
        bool SehStepRead(const StepGot* a_g, const void* a_world, Row* a_r, std::uint32_t* a_skipWorld)
        {
            __try {
                StepRead(*a_g, a_world, *a_r, *a_skipWorld);
                return true;
            } __except (SehFilter(GetExceptionCode())) {
                g_sehN.fetch_add(1, std::memory_order_relaxed);
                return false;
            }
        }
        int SlotOf(std::uint32_t a_id)
        {
            if (!a_id) return -1;
            for (int k = 0; k < kNpcs; ++k)
                if (g_id[k].load(std::memory_order_relaxed) == a_id) return k;
            return -1;
        }

        bool OnPpbSkeleton(RE::Actor* a_a)
        {
            auto* base = a_a ? a_a->GetActorBase() : nullptr;
            auto* race = base ? base->GetRace() : nullptr;
            if (!race) return false;
            const char* mdl = race->skeletonModels[base->IsFemale() ? RE::SEXES::kFemale : RE::SEXES::kMale].GetModel();
            return mdl && (std::strstr(mdl, "\\PPB\\") != nullptr || std::strstr(mdl, "/PPB/") != nullptr);
        }
        std::string NameOf(RE::Actor* a_a)
        {
            const char* nm = a_a ? a_a->GetDisplayFullName() : nullptr;
            return (nm && *nm) ? std::string(nm) : std::string("-");
        }
        std::string CsvQuote(const std::string& a_s)
        {
            std::string o = "\"";
            for (const char ch : a_s) {
                if (ch == '"') o += "\"\"";
                else if (ch == '\r' || ch == '\n') o += ' ';
                else o += ch;
            }
            return o + "\"";
        }
        std::string Utf8(const std::filesystem::path& a_p)
        {
            const auto u = a_p.u8string();
            return std::string(u.begin(), u.end());
        }
        void ReadHiggsRate()
        {
            double v = -1.0;
            if (!Interop::HiggsMinPhysRateInForce(v)) v = -1.0;
            g_higgsRate.store(v, std::memory_order_relaxed);
        }
        void Fmt3(fmt::memory_buffer& a_b, const Row& a_r, int a_p)
        {
            if (a_r.ok & (1u << a_p))
                fmt::format_to(std::back_inserter(a_b), ",{:.3f},{:.3f},{:.3f}", a_r.v[a_p * 3], a_r.v[a_p * 3 + 1], a_r.v[a_p * 3 + 2]);
            else
                fmt::format_to(std::back_inserter(a_b), ",-1,-1,-1");
        }

        void AppendLocked()
        {
            g_out.clear();
            {
                std::scoped_lock lk(g_mx);
                g_out.swap(g_buf);
            }
            if (g_out.empty() || !g_file) return;
            fmt::memory_buffer b;
            for (const Row& r : g_out) {
                if (r.seat == kSeatFrame) {
                    fmt::format_to(std::back_inserter(b), "FRAME,{},{},{}\n", r.tUs, r.frame, r.extra);
                } else if (r.seat == kSeatStep) {
                    fmt::format_to(std::back_inserter(b), "STEP,{},{},{}\n", r.tUs, r.frame, r.extra);
                } else {
                    const int k = r.slot < kNpcs ? r.slot : 0;
                    fmt::format_to(std::back_inserter(b), "S,{},{},{},{},{},{:08X},{}", r.tUs, r.frame, kSeatName[r.seat < kSeats ? r.seat : 0], r.step, r.tid,
                                   r.fid, g_nameCsv[k]);
                    for (int p = 0; p < kPts0; ++p) Fmt3(b, r, p);
                    if (r.dtMs >= 0.f && std::isfinite(r.dtMs))
                        fmt::format_to(std::back_inserter(b), ",{:.3f}", r.dtMs);
                    else
                        fmt::format_to(std::back_inserter(b), ",-1");
                    for (int p = kPts0; p < kPts; ++p) Fmt3(b, r, p);
                    b.push_back('\n');
                }
                ++g_seatRows[r.seat < kSeats ? r.seat : 0];
            }
            std::fwrite(b.data(), 1, b.size(), g_file);
            std::fflush(g_file);
            g_rows += g_out.size();
            g_out.clear();
        }

        std::string StopLocked(const std::string& a_why, bool a_self)
        {
            g_on.store(false, std::memory_order_relaxed);
            int  lSrc[kNpcs]{}, lKids[kNpcs]{};
            bool haveL[kNpcs]{};
            {
                std::scoped_lock lk(g_mx);
                g_live = false;
                for (int k = 0; k < kNpcs; ++k) {
                    lSrc[k]  = g_cache[k].lSrc;
                    lKids[k] = g_cache[k].lKids;
                    haveL[k] = g_cache[k].haveL;
                }
            }
            AppendLocked();
            if (g_file) {
                std::fclose(g_file);
                g_file = nullptr;
            }
            const double secs = static_cast<double>(QpcUs() - g_t0Us) / 1.0e6;
            std::string  line = fmt::format("JITREC OFF - {} rows, {:.1f} s -> {}", g_rows, secs, g_path);
            if (a_self) line += fmt::format(" (stopped by itself: {})", a_why);
            logger::info("{}", line);
            std::string per;
            for (int k = 0; k < kNpcs; ++k) {
                if (g_name[k].empty()) continue;
                per += fmt::format("{}'{}': chin L {} (head list children {}){}", per.empty() ? "" : " | ", g_name[k], LSrcText(haveL[k] ? lSrc[k] : 0),
                                   lKids[k], k == 0 ? " [the target]" : "");
            }
            logger::info("JITREC summary: stopped by {} | rows F {} / PRE {} / POST {} / SB {} / SA {} / FRAME {} / STEP {} | not taken: POST / SB / SA rows "
                         "without THIS frame's PRE cache (or after her POST closed her step window) {}, SB / SA body points whose body was not in the world "
                         "being stepped {} | errors {} | engine read faults caught by SEH {} (each: one row dropped) | {}",
                         a_why, g_seatRows[kSeatF], g_seatRows[kSeatPre], g_seatRows[kSeatPost], g_seatRows[kSeatSB], g_seatRows[kSeatSA],
                         g_seatRows[kSeatFrame], g_seatRows[kSeatStep], g_skipStale.load(std::memory_order_relaxed),
                         g_skipWorld.load(std::memory_order_relaxed), g_errN.load(std::memory_order_relaxed), g_sehN.load(std::memory_order_relaxed),
                         per.empty() ? std::string("no NPC") : per);
            for (int k = 0; k < kNpcs; ++k) {
                g_id[k].store(0, std::memory_order_relaxed);
                g_drv[k].store(nullptr, std::memory_order_relaxed);
            }
            {
                std::scoped_lock lk(g_mx);
                for (auto& c : g_cache) c = Cache{};
                g_buf.clear();
                g_stepDts.clear();
            }
            return line;
        }

        std::string StartLocked(RE::Actor* a_sel, const char* a_by)
        {
            auto* pl = RE::PlayerCharacter::GetSingleton();
            if (!pl || !PerfSys::HiggsRegistered()) {
                logger::warn("JITREC NOT started - 'jitrec' was typed but PPB's frame callback is not registered with HIGGS (HIGGS missing or "
                             "silent): no seat would run");
                return "JITREC: not started - PPB's frame code is not running (is HIGGS installed?). See PPB.log.";
            }

            std::vector<std::uint32_t> ids;
            PerfSys::DrivenCensus(ids);
            const RE::NiPoint3 ppos = pl->GetPosition();
            struct Cand { RE::Actor* a; std::uint32_t id; float d; };
            std::vector<Cand> ok;
            for (const std::uint32_t id : ids) {
                auto* a = RE::TESForm::LookupByID<RE::Actor>(id);
                if (!a || a == pl || !a->Get3D() || !OnPpbSkeleton(a)) continue;
                ok.push_back(Cand{ a, id, a->GetPosition().GetDistance(ppos) });
            }
            std::sort(ok.begin(), ok.end(), [](const Cand& x, const Cand& y) { return x.d < y.d; });
            int         tgt = -1;
            const char* by  = "the nearest driven NPC within 1500 u";
            std::string selNote;
            if (a_sel && a_sel != pl) {
                for (int i = 0; i < static_cast<int>(ok.size()); ++i)
                    if (ok[static_cast<std::size_t>(i)].a == a_sel) tgt = i;
                if (tgt >= 0) by = "the console-selected NPC";
                else {
                    const bool driven = std::find(ids.begin(), ids.end(), a_sel->GetFormID()) != ids.end();
                    selNote = fmt::format(" | the selected {:08X} '{}' is not taken: {}", a_sel->GetFormID(), NameOf(a_sel),
                                          !a_sel->Get3D() ? "her 3D is not loaded" : (!driven ? "PPB has not driven her in its last 3 frames"
                                                                                               : "she is not on a PPB skeleton"));
                }
            }
            if (tgt < 0)
                for (int i = 0; i < static_cast<int>(ok.size()); ++i)
                    if (ok[static_cast<std::size_t>(i)].d <= kRangeU) {
                        tgt = i;
                        break;
                    }
            if (tgt < 0) {
                logger::info("JITREC: no driven NPC near - nothing recorded ({} NPC(s) driven in PerfSys's last 3 frames, {} of them on a PPB skeleton "
                             "with 3D, none within {:.0f} u of you){}",
                             ids.size(), ok.size(), kRangeU, selNote);
                return "JITREC: no driven NPC near - nothing recorded";
            }
            std::vector<int> pick{ tgt };
            for (int i = 0; i < static_cast<int>(ok.size()) && static_cast<int>(pick.size()) < kNpcs; ++i)
                if (i != tgt && ok[static_cast<std::size_t>(i)].d <= kRangeU) pick.push_back(i);

            auto dir = SKSE::log::log_directory();
            if (!dir) {
                logger::warn("JITREC NOT started - the SKSE log folder is unknown (no CSV can be written)");
                return "JITREC: not started - the SKSE log folder is unknown. See PPB.log.";
            }
            std::time_t now = std::time(nullptr);
            std::tm     tm{};
            localtime_s(&tm, &now);
            char stamp[32] = {};
            std::strftime(stamp, sizeof stamp, "%Y%m%d_%H%M%S", &tm);
            std::filesystem::path p = *dir / fmt::format("PPB_jitrec_{}.csv", stamp);
            std::error_code       ec;
            for (int n = 2; std::filesystem::exists(p, ec); ++n) p = *dir / fmt::format("PPB_jitrec_{}_{}.csv", stamp, n);
            std::FILE* f = nullptr;
            if (_wfopen_s(&f, p.c_str(), L"wb") != 0 || !f) {
                logger::warn("JITREC NOT started - the CSV could not be opened for writing: {}", Utf8(p));
                return "JITREC: not started - the CSV could not be opened. See PPB.log.";
            }
            g_file = f;
            g_path = Utf8(p);
            std::fputs(kCsvHeader, g_file);
            std::fputc('\n', g_file);
            std::fflush(g_file);

            {
                std::scoped_lock lk(g_mx);
                g_live = true;
                g_buf.clear();
                g_stepDts.clear();
                for (auto& c : g_cache) c = Cache{};
            }
            std::string nearList;
            for (int k = 0; k < kNpcs; ++k) {
                const bool has = k < static_cast<int>(pick.size());
                const Cand* c  = has ? &ok[static_cast<std::size_t>(pick[static_cast<std::size_t>(k)])] : nullptr;
                g_id[k].store(c ? c->id : 0u, std::memory_order_relaxed);
                g_drv[k].store(nullptr, std::memory_order_relaxed);
                g_name[k]    = c ? NameOf(c->a) : std::string();
                g_nameCsv[k] = CsvQuote(g_name[k]);
                if (c && k > 0) nearList += fmt::format("{}{}", nearList.empty() ? "" : ", ", g_name[k]);
            }
            g_rows = 0;
            for (auto& s : g_seatRows) s = 0;
            g_skipStale.store(0, std::memory_order_relaxed);
            g_skipWorld.store(0, std::memory_order_relaxed);
            g_errN.store(0, std::memory_order_relaxed);
            g_sehN.store(0, std::memory_order_relaxed);
            g_frame.store(1, std::memory_order_relaxed);
            g_stepN.store(0, std::memory_order_relaxed);
            g_t0Us = QpcUs();
            g_lastFlushUs.store(g_t0Us, std::memory_order_relaxed);
            g_flushUs.store(0, std::memory_order_relaxed);
            g_cell    = pl->GetParentCell();
            g_cellInt = g_cell && g_cell->IsInteriorCell();
            g_cellWs  = (g_cell && !g_cellInt) ? static_cast<const void*>(g_cell->GetRuntimeData().worldSpace) : nullptr;
            g_knobLast = ObjectHold::HiggsMinPhysFps();
            ReadHiggsRate();
            g_pending.clear();
            ++g_recNo;
            g_state = State::kOn;
            g_on.store(true, std::memory_order_release);
            const Cand& t    = ok[static_cast<std::size_t>(tgt)];
            std::string line = fmt::format("JITREC ON - {} ({:08X}) + {} near: {} - recording her chin every frame and every physics step; type "
                                           "jitrec again to stop",
                                           g_name[0], t.id, pick.size() - 1, nearList.empty() ? std::string("none") : nearList);
            if (a_by) line += fmt::format(" (started by {})", a_by);
            logger::info("{}", line);
            std::string dist;
            for (std::size_t k = 0; k < pick.size(); ++k)
                dist += fmt::format("{}{:08X} '{}' {:.0f} u", k ? ", " : "", ok[static_cast<std::size_t>(pick[k])].id, g_name[k],
                                    ok[static_cast<std::size_t>(pick[k])].d);
            logger::info("JITREC: the target = {} ({}); recorded: {} | CSV {} | seats: F = PPB's frame callback after HOPLOG (fresh reads), PRE = her "
                         "pre-drive (the end of ApplyToPoseTrack, before the chained drive: caches her nodes + bodies for this frame), POST = her "
                         "postPhysics right after the chained call, SB / SA = right before / after each chained Havok step (body points only) | step = "
                         "the Havok steps begun in this frame so far (SB / SA: that step's number; F: the frame's count) | a FRAME row: {} | missing = -1 "
                         "| higgsMinPhysFps {} (knob), HIGGS minPhysicsFrameRate in force {} | (B33) a STEP row: {} | the S row's columns after comB "
                         "(appended): dt_ms (PRE: her drive's deltaTime, ms; else -1), sp2B / neckB / farmB (her Spine2 / Neck / R Forearm ragdoll bodies) "
                         "| LOG ONLY: nothing is written to the game{}",
                         by, dist, ids.size(), g_path, kFrameOrder, g_knobLast, g_higgsRate.load(std::memory_order_relaxed), kStepOrder, selNote);
            return line;
        }

        void SelfStop(const std::string& a_why)
        {
            std::scoped_lock fl(g_fileMx);
            if (g_state != State::kOn) return;
            g_pending = StopLocked(a_why, true);
            g_state   = State::kSelfStopped;
            logger::info("JITREC: stopped by itself ({}) - the console shows the OFF line at your next 'jitrec' (that 'jitrec' starts nothing)", a_why);
        }
    }

    void PreOn(RE::Actor* a_actor, const void* a_driver, float a_dt)
    {
        if (!a_actor) return;
        const std::uint32_t id = a_actor->GetFormID();
        const int           k  = SlotOf(id);
        if (k < 0) return;
        try {
            const std::uint64_t f    = g_frame.load(std::memory_order_relaxed);
            RE::NiAVObject*     root = a_actor->Get3D();
            if (!root) return;
            Cache c;
            {
                std::scoped_lock lk(g_mx);
                if (!g_live) return;
                c = g_cache[k];
            }
            if (c.stamp != f || c.root != root || !c.open) {

                if (!SehResolve(&c, root, &Names())) {
                    Err("PRE", "an engine read faulted (SEH caught it) - this row is dropped");
                    return;
                }
            }
            c.actor   = a_actor;
            bool logL = false;
            if (!c.lTried && c.headB) {
                c.lTried = true;

                int  chR = 2, chL = 3;
                bool chRole = false;
                {
                    bool chUnk = false;
                    const CapsuleDescriptor::FamilyDesc* chNf = CapsuleDescriptor::NewFamilyOf(a_actor, &chUnk);
                    if (chNf || chUnk) {
                        chRole = true;
                        chR = chL = -1;
                        const CapsuleDescriptor::SlotDesc* hs = chNf ? &chNf->slots[3] : nullptr;
                        for (int ch = 0; hs && hs->children && ch < static_cast<int>(hs->count); ++ch) {
                            const std::uint16_t mg = hs->children[ch].mouthGate;
                            if ((mg & CapsuleDescriptor::kMgChinR) && chR < 0) chR = ch;
                            if ((mg & CapsuleDescriptor::kMgChinL) && chL < 0) chL = ch;
                        }
                    }
                }
                c.lSrc   = SehChinL(c.headB, c.L, &c.lKids, chR, chL, chRole);
                if (c.lSrc < 0) {
                    Err("PRE", "an engine read faulted (SEH caught it) at her head shape - this row is dropped");
                    return;
                }
                c.haveL  = c.lSrc > 0;
                logL     = true;
            }
            Row r;
            r.tUs   = QpcUs();
            r.frame = f;
            r.tid   = Tid();
            r.fid   = id;
            r.step  = g_stepN.load(std::memory_order_relaxed);
            r.seat  = kSeatPre;
            r.slot  = static_cast<std::uint8_t>(k);
            r.dtMs  = std::isfinite(a_dt) ? a_dt * 1000.f : -1.f;
            if (!SehReadAll(&r, &c, a_actor)) {
                Err("PRE", "an engine read faulted (SEH caught it) - this row is dropped");
                return;
            }
            {
                std::scoped_lock lk(g_mx);
                if (!g_live || g_id[k].load(std::memory_order_relaxed) != id) return;
                Cache& s = g_cache[k];
                s.stamp  = f;
                s.actor  = c.actor;
                s.root   = c.root;
                s.head   = c.head;
                s.com    = c.com;
                s.headB  = c.headB;
                s.comB   = c.comB;
                s.sp2    = c.sp2;
                s.neck   = c.neck;
                s.farm   = c.farm;
                s.sp2B   = c.sp2B;
                s.neckB  = c.neckB;
                s.farmB  = c.farmB;
                s.open   = true;
                if (logL) {
                    s.lTried = true;
                    s.haveL  = c.haveL;
                    s.lSrc   = c.lSrc;
                    s.lKids  = c.lKids;
                    std::memcpy(s.L, c.L, sizeof s.L);
                }
                g_buf.push_back(std::move(r));
            }
            g_drv[k].store(a_driver, std::memory_order_relaxed);
            if (logL)
                logger::info("JITREC L {:08X}: {} (head list children {}) = ({:.3f}, {:.3f}, {:.3f}) u in her head BODY frame", id, LSrcText(c.haveL ? c.lSrc : 0),
                             c.lKids, c.L[0] * kHk2U, c.L[1] * kHk2U, c.L[2] * kHk2U);
        } catch (const std::exception& e) {
            Err("PRE", e.what());
        } catch (...) {
            Err("PRE", "non-standard exception");
        }
    }

    void PostOn(const void* a_driver)
    {
        if (!a_driver) return;
        int k = -1;
        for (int i = 0; i < kNpcs; ++i)
            if (g_drv[i].load(std::memory_order_relaxed) == a_driver && g_id[i].load(std::memory_order_relaxed) != 0) k = i;
        if (k < 0) return;
        try {
            const std::uint64_t f = g_frame.load(std::memory_order_relaxed);
            Cache               c;
            std::uint32_t       id = 0;
            {
                std::scoped_lock lk(g_mx);
                if (!g_live) return;
                c  = g_cache[k];
                id = g_id[k].load(std::memory_order_relaxed);
                if (g_cache[k].stamp == f) g_cache[k].open = false;
            }
            if (!id || c.stamp != f || !c.actor || !c.open) {
                g_skipStale.fetch_add(1, std::memory_order_relaxed);
                return;
            }
            Row r;
            r.tUs   = QpcUs();
            r.frame = f;
            r.tid   = Tid();
            r.fid   = id;
            r.step  = g_stepN.load(std::memory_order_relaxed);
            r.seat  = kSeatPost;
            r.slot  = static_cast<std::uint8_t>(k);
            if (!SehReadAll(&r, &c, c.actor)) {
                Err("POST", "an engine read faulted (SEH caught it) - this row is dropped");
                return;
            }
            std::scoped_lock lk(g_mx);
            if (g_live && g_id[k].load(std::memory_order_relaxed) == id) g_buf.push_back(std::move(r));
        } catch (const std::exception& e) {
            Err("POST", e.what());
        } catch (...) {
            Err("POST", "non-standard exception");
        }
    }

    void StepOn(const void* a_world, float a_dt, bool a_after)
    {
        try {
            std::uint32_t idx;
            if (!a_after) {
                idx       = g_stepN.fetch_add(1, std::memory_order_relaxed) + 1;
                t_stepIdx = idx;
            } else
                idx = t_stepIdx;
            const std::uint64_t f    = g_frame.load(std::memory_order_relaxed);
            const std::uint32_t dtUs = (std::isfinite(a_dt) && a_dt > 0.f) ? static_cast<std::uint32_t>(a_dt * 1.0e6f + 0.5f) : 0u;
            StepGot g[kNpcs]{};
            int     n = 0, stale = 0;
            {
                std::scoped_lock lk(g_mx);
                if (!g_live) return;
                if (!a_after) g_stepDts.push_back(dtUs);
                for (int k = 0; k < kNpcs; ++k) {
                    const std::uint32_t id = g_id[k].load(std::memory_order_relaxed);
                    if (!id) continue;
                    const Cache& c = g_cache[k];
                    if (c.stamp != f || !c.open) {
                        ++stale;
                        continue;
                    }
                    StepGot& x = g[n++];
                    x.k        = k;
                    x.id       = id;
                    x.b[0]     = c.headB;
                    x.b[1]     = c.comB;
                    x.b[2]     = c.sp2B;
                    x.b[3]     = c.neckB;
                    x.b[4]     = c.farmB;
                    x.haveL    = c.haveL;
                    std::memcpy(x.L, c.L, sizeof x.L);
                }
            }
            if (stale) g_skipStale.fetch_add(static_cast<std::uint64_t>(stale), std::memory_order_relaxed);
            if (!n) return;
            const std::int64_t  t   = QpcUs();
            const std::uint32_t tid = Tid();
            Row                 rows[kNpcs];
            int                 m = 0, faults = 0;
            for (int i = 0; i < n; ++i) {
                const StepGot& x = g[i];
                Row&           r = rows[m];
                r                = Row{};
                r.tUs            = t;
                r.frame          = f;
                r.tid            = tid;
                r.fid            = x.id;
                r.step           = idx;
                r.seat           = a_after ? kSeatSA : kSeatSB;
                r.slot           = static_cast<std::uint8_t>(x.k);
                std::uint32_t skipW = 0;
                if (!SehStepRead(&x, a_world, &r, &skipW)) {
                    ++faults;
                    continue;
                }
                if (skipW) g_skipWorld.fetch_add(skipW, std::memory_order_relaxed);
                if (r.ok) ++m;
            }
            if (faults) Err(a_after ? "SA" : "SB", "an engine read faulted (SEH caught it) - that row is dropped");
            if (!m) return;
            std::scoped_lock lk(g_mx);
            if (!g_live) return;
            for (int i = 0; i < m; ++i)
                if (g_id[rows[i].slot].load(std::memory_order_relaxed) == rows[i].fid) g_buf.push_back(std::move(rows[i]));
        } catch (const std::exception& e) {
            Err(a_after ? "SA" : "SB", e.what());
        } catch (...) {
            Err(a_after ? "SA" : "SB", "non-standard exception");
        }
    }

    void FrameOn()
    {
        if (!g_on.load(std::memory_order_acquire)) return;
        try {
            const std::uint64_t f     = g_frame.load(std::memory_order_relaxed);
            const std::int64_t  t     = QpcUs();
            const std::uint32_t tid   = Tid();
            const std::uint32_t steps = g_stepN.exchange(0, std::memory_order_relaxed);
            g_dtsF.clear();
            {
                std::scoped_lock lk(g_mx);
                g_dtsF.swap(g_stepDts);
            }

            std::string why;
            auto*       pl   = RE::PlayerCharacter::GetSingleton();
            auto*       cell = pl ? pl->GetParentCell() : nullptr;
            if (!cell)
                why = "the player has no cell (a load door, a fast travel or a load screen)";
            else if (cell != g_cell) {
                const bool  in = cell->IsInteriorCell();
                const void* ws = in ? nullptr : static_cast<const void*>(cell->GetRuntimeData().worldSpace);
                if (in || g_cellInt || ws != g_cellWs)
                    why = fmt::format("a cell or world change ({:08X} -> {:08X})", g_cell ? g_cell->GetFormID() : 0u, cell->GetFormID());
                g_cell    = cell;
                g_cellInt = in;
                g_cellWs  = ws;
            }

            Row rows[kNpcs];
            int m = 0;
            for (int k = 0; k < kNpcs && why.empty(); ++k) {
                const std::uint32_t id = g_id[k].load(std::memory_order_relaxed);
                if (!id) continue;
                auto*           a    = RE::TESForm::LookupByID<RE::Actor>(id);
                RE::NiAVObject* root = a ? a->Get3D() : nullptr;
                if (!root) {
                    std::string nm;
                    {
                        std::scoped_lock fl(g_fileMx);
                        nm = g_name[k];
                    }
                    if (k == 0) {
                        why = fmt::format("her 3D unloaded ({:08X} '{}')", id, nm);
                        break;
                    }
                    g_id[k].store(0, std::memory_order_relaxed);
                    g_drv[k].store(nullptr, std::memory_order_relaxed);
                    logger::info("JITREC: {:08X} '{}' no longer recorded - her 3D unloaded (the target and the others go on)", id, nm);
                    continue;
                }
                Cache c;
                {
                    std::scoped_lock lk(g_mx);
                    c = g_cache[k];
                }
                c.actor = a;

                Row& r  = rows[m];
                r       = Row{};
                r.tUs   = t;
                r.frame = f;
                r.tid   = tid;
                r.fid   = id;
                r.step  = steps;
                r.seat  = kSeatF;
                r.slot  = static_cast<std::uint8_t>(k);
                if (!SehResolve(&c, root, &Names()) || !SehReadAll(&r, &c, a)) {
                    r = Row{};
                    Err("F", "an engine read faulted (SEH caught it) - this row is dropped");
                    continue;
                }
                ++m;
            }

            std::int64_t e5 = 0, e6 = 0;
            FrameLanes::RenderStampsNow(e5, e6);
            const float knob = ObjectHold::HiggsMinPhysFps();
            if (knob != g_knobLast) {
                g_knobLast = knob;
                ReadHiggsRate();
            }
            std::string dts;
            for (const std::uint32_t d : g_dtsF) dts += fmt::format("{}{}", dts.empty() ? "" : ";", d);
            const double hr = g_higgsRate.load(std::memory_order_relaxed);
            Row          fr;
            fr.tUs   = t;
            fr.frame = f;
            fr.tid   = tid;
            fr.seat  = kSeatFrame;
            fr.extra = fmt::format("{:.3f},{},{},{},{},{},{},{},{},{},{},{}", RE::GetSecondsSinceLastFrame() * 1000.f, steps,
                                   dts.empty() ? std::string("-1") : dts, e5 > 0 ? fmt::format("{}", TicksToUs(e5)) : std::string("-1"),
                                   e6 > 0 ? fmt::format("{}", TicksToUs(e6)) : std::string("-1"),
                                   knob > 0.f ? fmt::format("{:.3f}", knob) : std::string("-1"), hr > 0.0 ? fmt::format("{:.3f}", hr) : std::string("-1"), tid,
                                   g_flushUs.exchange(0, std::memory_order_relaxed), m, ::PhysSteps::FrameMode(), ::PhysSteps::EngineCap());
            {
                std::scoped_lock lk(g_mx);
                if (g_live) {
                    for (int i = 0; i < m; ++i) g_buf.push_back(std::move(rows[i]));
                    g_buf.push_back(std::move(fr));
                }
            }
            g_frame.fetch_add(1, std::memory_order_relaxed);

            if (!why.empty()) {
                SelfStop(why);
                return;
            }
            if (t - g_lastFlushUs.load(std::memory_order_relaxed) >= 1000000) {
                ReadHiggsRate();
                const std::int64_t a0 = QpcUs();
                std::scoped_lock   fl(g_fileMx);
                if (g_state == State::kOn && g_file) {
                    AppendLocked();
                    const std::int64_t a1 = QpcUs();
                    g_lastFlushUs.store(a1, std::memory_order_relaxed);
                    g_flushUs.store(a1 - a0, std::memory_order_relaxed);
                }
            }
        } catch (const std::exception& e) {
            Err("F", e.what());
        } catch (...) {
            Err("F", "non-standard exception");
        }
    }

    void ConsoleToggle(RE::Actor* a_selected, char* a_out, std::size_t a_cap)
    {
        std::string say;
        try {
            std::scoped_lock fl(g_fileMx);
            if (g_state == State::kOn) {
                say     = StopLocked("the console command (jitrec typed again)", false);
                g_state = State::kOff;
            } else if (g_state == State::kSelfStopped) {
                say = g_pending;
                g_pending.clear();
                g_state = State::kOff;
                logger::info("JITREC: 'jitrec' typed after a self-stop - its OFF line shown in the console; type jitrec again to start a new recording");
            } else
                say = StartLocked(a_selected, nullptr);
        } catch (const std::exception& e) {
            Err("the console command", e.what());
            say = "JITREC: error - see PPB.log";
        } catch (...) {
            Err("the console command", "non-standard exception");
            say = "JITREC: error - see PPB.log";
        }
        if (a_out && a_cap) std::snprintf(a_out, a_cap, "%s", say.c_str());
    }

    void StopOnLoad()
    {
        if (!g_on.load(std::memory_order_relaxed)) return;
        std::string line;
        {
            std::scoped_lock fl(g_fileMx);
            if (g_state != State::kOn) return;
            line    = StopLocked("a game load (kPreLoadGame / kNewGame)", true);
            g_state = State::kOff;
        }
        if (auto* console = RE::ConsoleLog::GetSingleton()) console->Print("%s", line.c_str());
    }

    void ScriptStart(const char* a_script)
    {
        const char* scr = a_script ? a_script : "jitbis";
        try {

            const auto  ref = RE::Console::GetSelectedRef();
            RE::Actor*  sel = ref ? ref->As<RE::Actor>() : nullptr;
            std::string say;
            {
                std::scoped_lock fl(g_fileMx);
                if (g_state == State::kOn) {
                    g_bisRec = g_recNo;
                    g_bis.store(2, std::memory_order_relaxed);
                    say = fmt::format("JITBIS: jitrec already runs (you started it: {}) - kept, not restarted; it stays on after the run", g_path);
                } else {
                    if (g_state == State::kSelfStopped) {
                        g_pending.clear();
                        g_state = State::kOff;
                    }
                    const std::string line = StartLocked(sel, scr);
                    if (g_state == State::kOn) {
                        g_bisRec = g_recNo;
                        g_bis.store(1, std::memory_order_relaxed);
                        say = fmt::format("JITBIS: jitrec started by '{}' - it stops at the run's end -> {}", scr, g_path);
                    } else if (line.find("no driven NPC near") != std::string::npos)
                        say = "JITBIS: no driven NPC near - jitrec not started; steps run for the eye only";
                    else
                        say = fmt::format("JITBIS: jitrec not started ({}); steps run for the eye only", line);
                }
            }
            logger::info("{}", say);
        } catch (const std::exception& e) {
            Err("the jitbis start", e.what());
        } catch (...) {
            Err("the jitbis start", "non-standard exception");
        }
    }

    void ScriptStepOn(std::uint32_t a_run, const char* a_script, int a_step, const char* a_name, float a_holdS, float a_settleS, const char* a_knobs)
    {
        try {
            Row r;
            r.tUs   = QpcUs();
            r.frame = g_frame.load(std::memory_order_relaxed);
            r.tid   = Tid();
            r.seat  = kSeatStep;
            r.extra = fmt::format("{},{},{:g},{:g},{},{},{}", a_step, a_name ? a_name : "-", a_holdS, a_settleS, a_knobs ? a_knobs : "-",
                                  a_script ? a_script : "-", a_run);
            std::scoped_lock lk(g_mx);
            if (g_live) g_buf.push_back(std::move(r));
        } catch (const std::exception& e) {
            Err("the STEP row", e.what());
        } catch (...) {
            Err("the STEP row", "non-standard exception");
        }
    }

    void ScriptEnd(const char* a_script, const char* a_result)
    {
        if (!g_bis.load(std::memory_order_relaxed)) return;
        const int b = g_bis.exchange(0, std::memory_order_relaxed);
        if (!b) return;
        const char* scr = a_script ? a_script : "jitbis";
        const char* res = a_result ? a_result : "?";
        try {
            std::string say;
            {
                std::scoped_lock fl(g_fileMx);
                const bool same = g_recNo == g_bisRec;
                if (b == 1 && same && g_state == State::kOn) {
                    StopLocked(fmt::format("the '{}' run's end ({})", scr, res), false);
                    g_state = State::kOff;
                    say     = fmt::format("JITBIS: jitrec stopped - the '{}' run ended ({})", scr, res);
                } else if (b == 1 && same && g_state == State::kSelfStopped) {
                    g_pending.clear();
                    g_state = State::kOff;
                    say     = fmt::format("JITBIS: the recording '{}' started had stopped by itself (its OFF line is above) - nothing to stop", scr);
                } else if (b == 1)
                    say = fmt::format("JITBIS: the recording '{}' started is off already (stopped by you or by a load) - nothing to stop", scr);
                else if (same && g_state == State::kOn)
                    say = fmt::format("JITBIS: jitrec LEFT RUNNING - you started it before the run; type jitrec to stop it ({})", g_path);
                else
                    say = fmt::format("JITBIS: the recording you started (kept by '{}') is off already - nothing to do", scr);
            }
            logger::info("{}", say);
        } catch (const std::exception& e) {
            Err("the jitbis end", e.what());
        } catch (...) {
            Err("the jitbis end", "non-standard exception");
        }
    }
}
