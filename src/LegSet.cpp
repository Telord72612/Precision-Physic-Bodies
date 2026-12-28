// LegSet.cpp - hands out the World Collider interface to other plugins
#include "PCH.h"
#include "LegSet.h"
#include "PpbWorldColliderAPI.h"
#include "Tuning.h"
#include "CapFix.h"
#include "Restraint.h"
#include "PpbApi.h"
#include "breast/Engine.h"
#include "WcBody.h"
#include "FrameLanes.h"
#include "HopLog.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace logger = SKSE::log;

#ifndef PPB_WC_API_MD5
#    define PPB_WC_API_MD5 "unknown (configure with CMake)"
#endif

namespace LegSet {
    namespace {
        namespace E = PpbBreast::Engine;
        using E::kSkyrimToHavok;

        constexpr int   kBodies     = 4;
        constexpr float kSphereLenU = 0.01f;
        constexpr float kJumpU      = 100.f;
        constexpr float kLongFrameS = 0.1f;
        constexpr float kMaxLinMS   = 60.f;
        constexpr float kMaxAngRS   = 100.f;
        constexpr std::uint64_t kScanEvery = 30;

        constexpr std::uint64_t kCheckEvery = 90;
        constexpr float kTolEndU    = 0.25f;
        constexpr float kTolLenFrac = 0.02f;
        constexpr float kTolRFrac   = 0.01f;

        const char* const kSideName[2]       = { "L", "R" };
        const char* const kBodyName[kBodies] = { "L thigh", "R thigh", "L calf", "R calf" };
        const char* const kThighStr[2]       = { "NPC L Thigh [LThg]", "NPC R Thigh [RThg]" };
        const char* const kCalfStr[2]        = { "NPC L Calf [LClf]", "NPC R Calf [RClf]" };
        const char* const kFootStr[2]        = { "NPC L Foot [Lft ]", "NPC R Foot [Rft ]" };

        struct Pose {
            float R[9]{};
            float P[3]{};   // game units
            float s{ 1.f };
        };
        Pose PoseOf(const RE::NiAVObject* a_n) {
            Pose p;
            E::RotFromNi(a_n->world.rotate, p.R);
            p.P[0] = a_n->world.translate.x;
            p.P[1] = a_n->world.translate.y;
            p.P[2] = a_n->world.translate.z;
            p.s    = a_n->world.scale;
            return p;
        }

        void ToLocal(const Pose& a_p, const float a_w[3], float a_out[3]) {
            const float d[3] = { a_w[0] - a_p.P[0], a_w[1] - a_p.P[1], a_w[2] - a_p.P[2] };
            E::MulVecT(a_p.R, d, a_out);
        }
        float Len3(const float a[3]) { return std::sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]); }

        struct Params {
            float thighMult, calfMult, thighBaseU, calfBaseU, reach, ankleU;
            bool  toSole, shape;
        };
        Params ParamsNow() {
            return { ObjectHold::LegSetThighMult(), ObjectHold::LegSetCalfMult(), ObjectHold::LegSetThighBaseU(), ObjectHold::LegSetCalfBaseU(),
                     ObjectHold::LegSetThighReach(), ObjectHold::LegSetAnkleU(), ObjectHold::LegSetCalfToSoleOn(), ObjectHold::LegSetShapeOn() };
        }
        struct Capsule {
            float a[3]{}, b[3]{};
            float r{ 0.f };         // game units
        };
        struct Geometry {
            Capsule cap[kBodies];
            float   S{ 1.f };
            float   q{ 1.f };
            bool    sphere[2]{};
            float   ext[2]{};
            float   reachU[2]{};
        };

        bool Compute(const Pose a_thigh[2], const Pose a_calf[2], const Pose a_foot[2], float a_S, float a_q, const Params& a_p, Geometry& g,
                     std::string& a_why) {
            g   = Geometry{};
            g.S = a_S;
            g.q = a_p.shape ? a_q : 1.f;
            const float rT = a_p.thighMult * a_p.thighBaseU * g.S * g.q;
            const float rC = a_p.calfMult * a_p.calfBaseU * g.S;
            for (int s = 0; s < 2; ++s) {
                const float* hip   = a_thigh[s].P;
                const float* knee  = a_calf[s].P;
                const float* ankle = a_foot[s].P;

                float u[3] = { hip[0] - knee[0], hip[1] - knee[1], hip[2] - knee[2] };
                const float L = Len3(u);
                if (!(L > 1.f)) { a_why = fmt::format("her {} thigh is {:.2f} u long (hip and knee on one spot)", kSideName[s], L); return false; }
                for (auto& c : u) c /= L;
                const float ns    = a_thigh[s].s > 0.01f ? a_thigh[s].s : 1.f;
                const float top   = a_p.reach * L - rT;
                g.sphere[s]       = top < kSphereLenU * ns;
                g.reachU[s]       = a_p.reach * L;
                const float along = g.sphere[s] ? kSphereLenU * ns : top;
                const float tb[3] = { knee[0] + u[0] * along, knee[1] + u[1] * along, knee[2] + u[2] * along };
                ToLocal(a_thigh[s], knee, g.cap[s].a);
                ToLocal(a_thigh[s], tb, g.cap[s].b);
                g.cap[s].r = rT;

                float d[3] = { ankle[0] - knee[0], ankle[1] - knee[1], ankle[2] - knee[2] };
                const float Lc = Len3(d);
                if (!(Lc > 1.f)) { a_why = fmt::format("her {} calf is {:.2f} u long (knee and ankle on one spot)", kSideName[s], Lc); return false; }
                for (auto& c : d) c /= Lc;
                float cb[3] = { ankle[0], ankle[1], ankle[2] };
                const float fs = a_foot[s].s > 0.01f ? a_foot[s].s : 1.f;
                const float H  = a_p.ankleU * fs;
                if (a_p.toSole && H > rC) {
                    g.ext[s] = H - rC;
                    for (int c = 0; c < 3; ++c) cb[c] += d[c] * g.ext[s];
                }
                ToLocal(a_calf[s], knee, g.cap[2 + s].a);
                ToLocal(a_calf[s], cb, g.cap[2 + s].b);
                g.cap[2 + s].r = rC;
            }
            for (const auto& c : g.cap) {
                bool ok = std::isfinite(c.r) && c.r >= 0.1f;
                for (int k = 0; k < 3; ++k) ok = ok && std::isfinite(c.a[k]) && std::isfinite(c.b[k]);
                if (!ok) { a_why = fmt::format("her leg set came out invalid (r {:.3f}; S {:.3f}, q {:.3f})", c.r, g.S, g.q); return false; }
            }
            return true;
        }

        bool SameSize(const Geometry& x, const Geometry& y) {
            auto within = [](float u, float v) { return std::abs(u - v) <= kTolLenFrac * (std::max)(u, v) + kTolEndU; };
            for (int k = 0; k < kBodies; ++k) {
                const auto& p = x.cap[k];
                const auto& q = y.cap[k];
                if (std::abs(p.r - q.r) > kTolRFrac * (std::max)(p.r, q.r) + 0.01f) return false;
                const float sp[3] = { p.b[0] - p.a[0], p.b[1] - p.a[1], p.b[2] - p.a[2] }, sq[3] = { q.b[0] - q.a[0], q.b[1] - q.a[1], q.b[2] - q.a[2] };
                if (!within(Len3(sp), Len3(sq)) || !within(Len3(p.a), Len3(q.a))) return false;
            }
            return true;
        }

        std::uint32_t WordOfBodyOn(RE::NiAVObject* a_node) {
            auto* col = a_node ? a_node->collisionObject.get() : nullptr;
            auto* ni  = col ? col->AsBhkNiCollisionObject() : nullptr;
            auto* wo  = ni ? ni->body.get() : nullptr;
            void* hk  = wo ? E::HkOf(wo) : nullptr;
            if (!hk) return 0;
            return static_cast<RE::hkpRigidBody*>(hk)->collidable.broadPhaseHandle.collisionFilterInfo.filter;
        }
        std::uint32_t WordOf(std::uint32_t a_group) {
            return PPBWC::kLayer | (PPBWC::kPartLegSet << 8) | ((a_group & 0xFFFFu) << 16);
        }
        bool IsInside(const RE::NiAVObject* a_obj, const void* a_root) {
            for (auto* p = a_obj; p; p = p->parent)
                if (p == a_root) return true;
            return false;
        }

        struct Prep {
            const void*                   root3D{ nullptr };
            RE::NiPointer<RE::NiAVObject> rootHold;
            RE::NiPointer<RE::bhkWorld>   world;
            RE::NiPointer<RE::NiAVObject> ride[kBodies];
            RE::NiPointer<RE::NiAVObject> foot[2];
            RE::NiPointer<RE::NiAVObject> groupNode;
            Geometry                      geo;
            std::uint32_t                 group{ 0 }, mask{ 0 };
            std::string                   maskTxt, missing;
        };
        struct Set {
            RE::FormID                    id{ 0 };
            std::string                   name;
            const void*                   root3D{ nullptr };
            RE::NiPointer<RE::NiAVObject> rootHold;
            RE::NiPointer<RE::bhkWorld>   world;
            RE::NiPointer<RE::NiAVObject> ride[kBodies];
            RE::NiPointer<RE::NiAVObject> foot[2];
            RE::NiPointer<RE::NiAVObject> groupNode;
            void*                         body[kBodies]{};
            Geometry                      geo;
            std::uint32_t                 group{ 0 }, mask{ 0 }, generation{ 0 };
            std::uint32_t                 down{ 0 };
            float                         lastP[kBodies][3]{};
            bool                          seat{ true };
        };

        std::vector<std::unique_ptr<Set>>             g_sets;
        std::deque<RE::FormID>                        g_queue;
        std::unordered_map<RE::FormID, std::uint32_t> g_gen;

        std::unordered_map<RE::FormID, std::string>   g_waitSaid;
        std::uint64_t g_frame = 0;
        std::uint64_t g_nBuilt = 0, g_nRebuilt = 0, g_nResized = 0, g_nRemoved = 0, g_nRefiltered = 0, g_leaked = 0;
        double        g_driveUsSum = 0.0, g_driveUsMax = 0.0;
        std::uint64_t g_driveN = 0;
        bool          g_wasOn = false, g_saidOff = false;

        std::vector<RE::FormID> g_earlyIds;
        std::uint64_t           g_nEarly     = 0;
        bool                    g_earlyOn    = false;
        bool                    g_earlySaid  = false;
        const char*             g_earlySince = "this session began";

        std::atomic<bool>          g_live{ false };
        std::atomic<bool>          g_consumer{ false };
        std::atomic<bool>          g_refilterAll{ false };
        std::atomic<std::uint64_t> g_apiCalls{ 0 };
        std::mutex                 g_pubMx;
        std::unordered_map<std::uint32_t, PPBWC::GarmentLegSet> g_pub;
        std::string                g_offeredTo;

        Set* FindSet(RE::FormID a_id) {
            for (auto& s : g_sets) if (s->id == a_id) return s.get();
            return nullptr;
        }
        PPBWC::GarmentLegSet Fill(std::uint32_t a_state, const Set* a_s, std::uint32_t a_gen) {
            PPBWC::GarmentLegSet g{};
            g.size       = sizeof(g);
            g.state      = a_state;
            g.layer      = PPBWC::kLayer;
            g.part       = PPBWC::kPartLegSet;
            g.generation = a_gen;
            if (a_s) {
                g.partsMask    = a_s->mask;
                g.group        = a_s->group;
                g.generation   = a_s->generation;
                g.thighRadiusU = a_s->geo.cap[0].r;
                g.calfRadiusU  = a_s->geo.cap[2].r;
                g.down         = a_s->down;
            }
            return g;
        }
        void PublishReady(const Set& a_s) {
            const auto g = Fill(PPBWC::kLegSetReady, &a_s, a_s.generation);
            std::lock_guard lk(g_pubMx);
            g_pub[a_s.id] = g;
        }
        void PublishBuilding(RE::FormID a_id) {
            const auto it  = g_gen.find(a_id);
            const auto g   = Fill(PPBWC::kLegSetBuilding, nullptr, it == g_gen.end() ? 0u : it->second);
            std::lock_guard lk(g_pubMx);
            g_pub[a_id] = g;
        }
        void Unpublish(RE::FormID a_id) {
            std::lock_guard lk(g_pubMx);
            g_pub.erase(a_id);
        }

        void HmdPos(float a_out[3]) {
            a_out[0] = a_out[1] = a_out[2] = 0.f;
            auto* pl = RE::PlayerCharacter::GetSingleton();
            auto* vr = pl ? pl->GetVRNodeData() : nullptr;
            if (auto* hmd = vr ? vr->UprightHmdNode.get() : nullptr) {
                a_out[0] = hmd->world.translate.x; a_out[1] = hmd->world.translate.y; a_out[2] = hmd->world.translate.z;
            } else if (pl) {
                const auto pp = pl->GetPosition();
                a_out[0] = pp.x; a_out[1] = pp.y; a_out[2] = pp.z + 120.f;
            }
        }
        bool Wanted(RE::Actor* a_actor) {

            return a_actor && !a_actor->IsPlayerRef() && !a_actor->IsDisabled() && !PpbApi::IsExcludedActor(a_actor) && Restraint::Covers(a_actor) && !GrabDiag::IsWerewolfActor(a_actor);
        }
        void WaitOnce(RE::FormID a_id, RE::Actor* a_actor, const std::string& a_why) {
            auto& last = g_waitSaid[a_id];
            if (last == a_why) return;
            last = a_why;
            if (ObjectHold::LegSetLogOn())
                logger::info("LEGSET WAIT {:08X} '{}': {} - she stays `building` (a rig keeps its own leg shapes for her meanwhile)", a_id,
                             a_actor ? a_actor->GetName() : "?", a_why);
        }

        bool GeometryOn(RE::Actor* a_actor, const RE::NiPointer<RE::NiAVObject> a_ride[kBodies], const RE::NiPointer<RE::NiAVObject> a_foot[2],
                        Geometry& a_geo, std::string& a_why) {
            for (int k = 0; k < kBodies; ++k) if (!a_ride[k]) { a_why = "a leg node is missing"; return false; }
            for (int i = 0; i < 2; ++i) if (!a_foot[i]) { a_why = "a foot node is missing"; return false; }
            float S = GrabDiag::CapsuleScaleOf(a_actor);
            if (!(S > 0.05f && S < 20.f)) S = a_ride[0]->world.scale > 0.01f ? a_ride[0]->world.scale : 1.f;
            float q = GrabDiag::ShapeRatioOfSlot(a_actor, 8);
            if (!(q > 0.1f && q < 10.f)) q = 1.f;
            Pose th[2], ca[2], fo[2];
            for (int s = 0; s < 2; ++s) {
                th[s] = PoseOf(a_ride[s].get());
                ca[s] = PoseOf(a_ride[2 + s].get());
                fo[s] = PoseOf(a_foot[s].get());
            }
            return Compute(th, ca, fo, S, q, ParamsNow(), a_geo, a_why);
        }

        bool Prepare(RE::Actor* a_actor, RE::NiAVObject* a_root, Prep& p, std::string& a_why) {

            static const RE::BSFixedString kThigh[2] = { kThighStr[0], kThighStr[1] };
            static const RE::BSFixedString kCalf[2]  = { kCalfStr[0], kCalfStr[1] };
            static const RE::BSFixedString kFoot[2]  = { kFootStr[0], kFootStr[1] };
            p.root3D = a_root;
            p.rootHold.reset(a_root);

            for (int s = 0; s < 2; ++s) {
                auto* t = a_root->GetObjectByName(kThigh[s]);
                auto* c = a_root->GetObjectByName(kCalf[s]);
                auto* f = a_root->GetObjectByName(kFoot[s]);
                if (!t || !c || !f) {
                    a_why = fmt::format("her skeleton has no '{}'", !t ? kThighStr[s] : (!c ? kCalfStr[s] : kFootStr[s]));
                    return false;
                }
                p.ride[s].reset(t);
                p.ride[2 + s].reset(c);
                p.foot[s].reset(f);
            }
            auto* cell = a_actor->GetParentCell();
            auto* world = cell ? cell->GetbhkWorld() : nullptr;
            if (!world) { a_why = "she has no physics world (her cell is not attached)"; return false; }
            p.world.reset(world);

            p.group = 0;
            for (int s = 0; s < 2 && !p.group; ++s)
                if (auto* bn = GrabDiag::FindBodyNode(a_actor, kThighStr[s])) {
                    if (const std::uint32_t w = WordOfBodyOn(bn); w >> 16) {
                        p.group = w >> 16;
                        p.groupNode.reset(bn);
                    }
                }
            if (!p.group) { a_why = "her thighs carry no ragdoll body yet (no group to carry)"; return false; }

            p.mask = 0;
            p.maskTxt.clear();
            p.missing.clear();
            const char* const names[6]  = { kThighStr[0], kThighStr[1], kCalfStr[0], kCalfStr[1], kFootStr[0], kFootStr[1] };
            const char* const shorts[6] = { "L thigh", "R thigh", "L calf", "R calf", "L foot", "R foot" };
            for (int i = 0; i < 6; ++i) {
                auto* bn = GrabDiag::FindBodyNode(a_actor, names[i]);
                const std::uint32_t w = WordOfBodyOn(bn);
                const std::uint32_t layer = w & 0x7Fu, part = (w >> 8) & 0x1Fu;
                if (!bn || !w) { p.missing += fmt::format(" {} (no ragdoll body)", shorts[i]); continue; }
                if ((layer != 8u && layer != 32u && layer != 33u) || !part || (w >> 16) != p.group) {
                    p.missing += fmt::format(" {} (not her biped body: layer {} part {})", shorts[i], layer, part);
                    continue;
                }
                p.mask |= 1u << part;
                p.maskTxt += fmt::format(" {}={}", shorts[i], part);
            }
            return GeometryOn(a_actor, p.ride, p.foot, p.geo, a_why);
        }

        bool CreateBodiesLocked(void* a_world, const Prep& p, void* a_out[kBodies]) {
            const std::uint32_t word = WordOf(p.group);
            for (int k = 0; k < kBodies; ++k) {
                const Pose  ps = PoseOf(p.ride[k].get());
                E::BodyDesc d;
                for (int c = 0; c < 3; ++c) d.posM[c] = ps.P[c] * kSkyrimToHavok;
                E::QuatFromRot(ps.R, d.quat);
                d.customEnds = true;
                for (int c = 0; c < 3; ++c) {
                    d.endA[c] = p.geo.cap[k].a[c] * kSkyrimToHavok;
                    d.endB[c] = p.geo.cap[k].b[c] * kSkyrimToHavok;
                }
                d.radiusM            = p.geo.cap[k].r * kSkyrimToHavok;
                d.massKg             = 1.f;
                d.keyframed          = true;
                d.filterInfo         = word;
                d.maxLinearVelocity  = kMaxLinMS;
                d.maxAngularVelocity = kMaxAngRS;
                a_out[k] = E::CreateCapsuleBodyLocked(a_world, d);
                if (!a_out[k]) {
                    for (int j = 0; j < k; ++j) {
                        E::RemoveBodyLocked(a_out[j], a_world);
                        a_out[j] = nullptr;
                        ++g_leaked;
                    }
                    return false;
                }
            }
            return true;
        }
        void RemoveBodiesLocked(Set& s) {
            for (auto& b : s.body)
                if (b) {
                    E::RemoveBodyLocked(b, s.world.get());
                    b = nullptr;
                    ++g_leaked;
                }
        }
        bool HasBodies(const Set& s) {
            for (auto* b : s.body) if (b) return true;
            return false;
        }

        template <class T>
        void RetireRefs(T& a_x) {
            bool any = static_cast<bool>(a_x.rootHold) || static_cast<bool>(a_x.groupNode);
            for (const auto& n : a_x.ride) any = any || static_cast<bool>(n);
            for (const auto& n : a_x.foot) any = any || static_cast<bool>(n);
            if (!any || !FrameLanes::HeldListOn()) return;
            FrameLanes::HeldTree t;
            t.root = std::move(a_x.rootHold);
            for (auto& n : a_x.ride) t.Take(n);
            for (auto& n : a_x.foot) t.Take(n);
            t.Take(a_x.groupNode);
            FrameLanes::DeferRelease(std::move(t));
        }

        void Adopt(Set& s, Prep& p, void* const a_bodies[kBodies]) {
            s.root3D = p.root3D;
            std::swap(s.rootHold, p.rootHold);
            std::swap(s.world, p.world);
            for (int k = 0; k < kBodies; ++k) { std::swap(s.ride[k], p.ride[k]); s.body[k] = a_bodies[k]; }
            for (int i = 0; i < 2; ++i) std::swap(s.foot[i], p.foot[i]);
            std::swap(s.groupNode, p.groupNode);
            s.geo        = p.geo;
            s.group      = p.group;
            s.mask       = p.mask;
            s.generation = ++g_gen[s.id];
            s.seat       = true;
        }

        void DriveLocked(Set& s, float a_dt) {
            const bool  longFrame = !(a_dt > 1e-4f) || a_dt > kLongFrameS;
            const float inv       = longFrame ? 0.f : 1.f / a_dt;
            for (int k = 0; k < kBodies; ++k) {
                auto* n  = s.ride[k].get();
                void* hk = s.body[k] ? E::HkOf(s.body[k]) : nullptr;
                if (!n || !hk) continue;
                const Pose  ps = PoseOf(n);
                const float pm[3] = { ps.P[0] * kSkyrimToHavok, ps.P[1] * kSkyrimToHavok, ps.P[2] * kSkyrimToHavok };
                float q[4];
                E::QuatFromRot(ps.R, q);
                const float dx = ps.P[0] - s.lastP[k][0], dy = ps.P[1] - s.lastP[k][1], dz = ps.P[2] - s.lastP[k][2];
                const bool  jump = dx * dx + dy * dy + dz * dz > kJumpU * kJumpU;
                if (s.seat || longFrame || jump) {
                    E::SetPose(hk, pm, q);
                    E::ZeroVelocity(hk);
                } else
                    E::KeyframeTo(hk, pm, q, inv);
                std::memcpy(s.lastP[k], ps.P, sizeof(ps.P));
            }
            s.seat = false;
        }

        std::string Describe(const Set& s, const Prep* a_p) {
            const auto& g = s.geo;
            const auto  P = ParamsNow();
            std::string t = fmt::format(
                "thigh r {:.2f} u = {:g} x {:g} u x S {:.3f} x q {:.3f}{}{} (reach {:.1f} / {:.1f} u), calf r {:.2f} u = {:g} x {:g} u x S {:.3f}, "
                "sole extension L {:.1f} R {:.1f} u{}, group 0x{:04X}, stands in for her parts mask 0x{:X}",
                g.cap[0].r, P.thighMult, P.thighBaseU, g.S, g.q, P.shape ? "" : " (legSetShape 0)",
                (g.sphere[0] || g.sphere[1]) ? " - a SPHERE at the knee (the thigh is too short for its radius)" : "", g.reachU[0], g.reachU[1],
                g.cap[2].r, P.calfMult, P.calfBaseU, g.S, g.ext[0], g.ext[1], P.toSole ? "" : " (legSetCalfToSole 0)", s.group, s.mask);
            if (a_p) {
                t += fmt::format(" ({})", a_p->maskTxt.empty() ? std::string(" none") : a_p->maskTxt.substr(1));
                if (!a_p->missing.empty()) t += " | NOT in the mask:" + a_p->missing;
            }
            return t;
        }

        void Scan() {
            auto* pl = RE::ProcessLists::GetSingleton();
            if (!pl) return;
            float me[3];
            HmdPos(me);
            struct Cand { RE::FormID id; float d; };
            std::vector<Cand> cands;

            for (auto& h : pl->highActorHandles) {
                auto  ap = h.get();
                auto* a  = ap.get();

                if (a && a->Get3D(false) && !a->IsDisabled() && !PpbApi::IsExcludedActor(a) && Restraint::Covers(a) && GrabDiag::IsWerewolfActor(a)) {
                    constexpr const char* kWhy = "a werewolf: left out by design";
                    if (auto& said = g_waitSaid[a->GetFormID()]; said != kWhy) {
                        said = kWhy;
                        if (ObjectHold::LegSetLogOn())
                            logger::info("LEGSET {:08X} '{}': {} - no garment leg set for her; she answers `none` (a rig keeps its own leg shapes)",
                                         a->GetFormID(), a->GetName(), kWhy);
                    }
                }
                if (!a || !a->Get3D(false) || !Wanted(a)) continue;
                const RE::FormID id = a->GetFormID();
                if (FindSet(id)) continue;
                const auto  p = a->GetPosition();
                const float d[3] = { p.x - me[0], p.y - me[1], p.z - me[2] };
                cands.push_back({ id, std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]) });
            }
            std::stable_sort(cands.begin(), cands.end(), [](const Cand& x, const Cand& y) { return x.d < y.d; });
            g_queue.clear();
            std::unordered_set<RE::FormID> queued;
            for (const auto& c : cands) {
                g_queue.push_back(c.id);
                queued.insert(c.id);
            }

            std::vector<RE::FormID> stale;
            {
                std::lock_guard lk(g_pubMx);
                for (const auto& [id, g] : g_pub)
                    if (g.state == PPBWC::kLegSetBuilding && !queued.count(id)) stale.push_back(id);
                for (const auto id : stale) g_pub.erase(id);
            }
            for (const auto id : g_queue) PublishBuilding(id);
        }

        void EarlyBuilding() {
            auto* pl = RE::ProcessLists::GetSingleton();
            if (!pl) return;
            g_earlyIds.clear();
            for (auto& h : pl->highActorHandles) {
                auto  ap = h.get();
                auto* a  = ap.get();
                if (!a || !a->Get3D(false) || !Wanted(a)) continue;
                const RE::FormID id = a->GetFormID();
                if (FindSet(id)) continue;
                g_earlyIds.push_back(id);
            }
            if (g_earlyIds.empty()) return;
            {
                std::lock_guard lk(g_pubMx);
                g_earlyIds.erase(std::remove_if(g_earlyIds.begin(), g_earlyIds.end(), [](RE::FormID a_id) { return g_pub.count(a_id) != 0; }),
                                 g_earlyIds.end());
            }
            if (g_earlyIds.empty()) return;
            for (const auto id : g_earlyIds) PublishBuilding(id);
            g_nEarly += g_earlyIds.size();
            if (!g_earlySaid) {
                g_earlySaid = true;
                auto* a = RE::TESForm::LookupByID<RE::Actor>(g_earlyIds.front());
                logger::info("LEGSET: `building` answered EARLY for {} NPC(s) at frame {} (wcBuildingEarly 1) - the first early answer since {}: "
                             "PPB sees them (high-process list, 3D present, covered, no set yet) and its next scan, in {} frame(s), queues "
                             "them; with the knob at 0 they answer `none` until that scan | the first: {:08X} '{}'",
                             g_earlyIds.size(), g_frame, g_earlySince, (kScanEvery + kScanEvery / 3 - g_frame % kScanEvery) % kScanEvery,
                             g_earlyIds.front(), a ? a->GetName() : "?");
            }
        }

        void ReleaseAll(const char* a_why) {
            std::vector<void*> worlds;
            for (auto& s : g_sets)
                if (HasBodies(*s) && std::find(worlds.begin(), worlds.end(), s->world.get()) == worlds.end()) worlds.push_back(s->world.get());
            for (void* w : worlds) {
                E::WorldWriteLock lock(w);
                for (auto& s : g_sets)
                    if (s->world.get() == w) RemoveBodiesLocked(*s);
            }
            g_live.store(false, std::memory_order_release);
            const std::size_t n = g_sets.size();
            g_nRemoved += n;
            for (auto& s : g_sets) RetireRefs(*s);
            g_sets.clear();
            g_queue.clear();
            {
                std::lock_guard lk(g_pubMx);
                g_pub.clear();
            }
            if (n) logger::info("LEGSET: every set removed - {} NPC(s) ({}); {} leg-set bodies taken out of the world so far (never freed, PPB's convention)",
                                n, a_why, g_leaked);
        }

        class Iface final : public PPBWC::IWorldColliderInterface1 {
        public:
            std::uint32_t GetVersion() override { return PPBWC::kVersion; }
            bool GetGarmentLegSet(std::uint32_t a_actorFormId, PPBWC::GarmentLegSet* a_out) override {
                if (!a_out || a_out->size < 2 * sizeof(std::uint32_t)) return false;
                g_apiCalls.fetch_add(1, std::memory_order_relaxed);
                PPBWC::GarmentLegSet g = Fill(PPBWC::kLegSetNone, nullptr, 0);
                {
                    std::lock_guard lk(g_pubMx);
                    if (const auto it = g_pub.find(a_actorFormId); it != g_pub.end()) g = it->second;
                }

                const std::uint32_t n = (std::min)(a_out->size, static_cast<std::uint32_t>(sizeof(g)));
                g.size = n;
                std::memcpy(a_out, &g, n);
                return true;
            }

            bool GetBodyRegion(std::uint32_t a_actorFormId, std::uint32_t a_region, PPBWC::BodyRegionSet* a_out) override {
                return WcBody::GetBodyRegion(a_actorFormId, a_region, a_out);
            }
        };
        Iface g_iface;

        void* GetApiFunction(unsigned int a_revision) {
            if (a_revision != 1) {
                logger::info("LEGSET: a plugin asked for world collider interface revision {} - PPB speaks revision 1 only (answered null)", a_revision);
                return nullptr;
            }
            if (!g_consumer.exchange(true, std::memory_order_acq_rel)) {
                g_refilterAll.store(true, std::memory_order_release);
                logger::info("LEGSET: a rig asked for the world collider interface (revision 1, version {}) - from now on PPB hands every rig x "
                             "World Collider pair (layer 56 parts 23 / 24 / 26 x the leg set 28 and the body regions 19 / 20 / 21) to the rig; until "
                             "now it ignored them (law L1: a rig that cannot read them keeps its own shapes)", PPBWC::kVersion);
            }
            return &g_iface;
        }
    }  // namespace

    // ────────────────────────────────────────────────────────────────────────
    int FilterDecision(std::uint32_t a_infoA, std::uint32_t a_infoB) {

        if (!g_live.load(std::memory_order_relaxed) && !WcBody::Live()) return 0;
        const bool la = PPBWC::IsWorldColliderWord(a_infoA), lb = PPBWC::IsWorldColliderWord(a_infoB);
        if (!la && !lb) return 0;
        if (la && lb) return 2;
        const std::uint32_t w = la ? a_infoA : a_infoB;
        const std::uint32_t o = la ? a_infoB : a_infoA;

        if (g_consumer.load(std::memory_order_relaxed) && PPBWC::LayerOf(o) == PPBWC::kLayer &&
            (PPBWC::PartOf(o) == 23u || PPBWC::PartOf(o) == 24u || PPBWC::PartOf(o) == 26u))
            return (PPBWC::IsBodyRegionWord(w) && !WcBody::RegionAsked(PPBWC::PartOf(w))) ? 2 : 0;
        return 2;
    }

    void OnPluginMessage(void* a_msg) {
        auto* msg = static_cast<SKSE::MessagingInterface::Message*>(a_msg);
        if (!msg || msg->type != PPBWC::Message::kGetWorldColliderInterface || !msg->data) return;
        if (msg->dataLen < sizeof(PPBWC::Message)) return;
        static_cast<PPBWC::Message*>(msg->data)->GetApiFunction = &GetApiFunction;
        const char* who = msg->sender ? msg->sender : "<unknown>";
        {
            std::lock_guard lk(g_pubMx);
            if (g_offeredTo.find(who) == std::string::npos) g_offeredTo += g_offeredTo.empty() ? std::string(who) : fmt::format(", {}", who);
        }
        logger::info("LEGSET: world collider interface handed to '{}' (request / reply, revision query)", who);
    }

    void ClearOnLoad() {
        ReleaseAll("a game is being loaded");
        g_waitSaid.clear();
        g_earlySaid  = false;
        g_earlySince = "a game load";
    }

    bool RigAsked() { return g_consumer.load(std::memory_order_relaxed); }

    int BodiesOf(std::uint32_t a_actorFormId, void* a_outHk[4]) {
        for (int k = 0; k < kBodies; ++k) a_outHk[k] = nullptr;
        const Set* s = FindSet(a_actorFormId);
        if (!s) return 0;
        void* hk[kBodies]{};
        for (int k = 0; k < kBodies; ++k)
            if (!(hk[k] = s->body[k] ? E::HkOf(s->body[k]) : nullptr)) return 0;
        for (int k = 0; k < kBodies; ++k) a_outHk[k] = hk[k];
        return kBodies;
    }

    void LogFeatures() {
        logger::info("PPB FEATURES: garment leg set = {} [PPB_tuning.txt legSet] | world collider API revision {} ('PPBW' 0x{:08X}) | "
                     "PpbWorldColliderAPI.h md5 {} (Havok Converter logs ITS copy's md5: the same md5 = the same header; a DIFFERENT md5 is EXPECTED "
                     "while its copy is an OLDER version of the header - today its FROZEN v3 copy 25bef11d05fb55ed8168a2463dffdefe, a legal pair: it "
                     "never asks regions 4-6; only a different md5 of the SAME version is a deploy error)",
                     ObjectHold::LegSetOn() ? "ON" : "OFF", PPBWC::kVersion, static_cast<std::uint32_t>(PPBWC::Message::kGetWorldColliderInterface),
                     PPB_WC_API_MD5);
    }

    // ────────────────────────────────────────────────────────────────────────
    void OnFrame(float a_dt) {
        ++g_frame;
        if (!ObjectHold::LegSetOn()) {
            if (!g_sets.empty()) ReleaseAll("legSet 0");
            g_queue.clear();
            {
                std::lock_guard lk(g_pubMx);
                g_pub.clear();
            }
            if (g_wasOn && !g_saidOff) logger::info("LEGSET: OFF (legSet 0) - no NPC carries a set; every rig keeps its own leg shapes");
            g_wasOn   = false;
            g_saidOff = true;
            return;
        }
        if (!g_wasOn) {
            g_wasOn   = true;
            g_saidOff = false;
            logger::info("LEGSET: ON (legSet 1) - every NPC PPB covers gets her garment leg set, nearest first, {} per frame; the rig interface "
                         "has {}been asked for",
                         ObjectHold::LegSetBuildsPerFrame(), g_consumer.load(std::memory_order_relaxed) ? "" : "NOT yet ");
        }
        const auto now = std::chrono::steady_clock::now();
        static auto s_lastCensus = now;
        const bool log = ObjectHold::LegSetLogOn();

        if (g_frame % kScanEvery == kScanEvery / 3) HopLog::NoteSrc(HopLog::kSrcLegScan, 1);
        if (g_frame % kScanEvery == kScanEvery / 3) Scan();

        {
            const bool early = ObjectHold::WcBuildingEarlyOn();
            if (early != g_earlyOn) {
                g_earlyOn = early;
                if (early) {
                    if (g_earlySaid) g_earlySince = "the knob turned on";
                    g_earlySaid = false;
                }
            }
            if (early && g_consumer.load(std::memory_order_relaxed) && g_frame % kScanEvery != kScanEvery / 3) EarlyBuilding();
        }

        enum class Act { Keep, Remove, Swap };
        struct Job {
            Set*        s{ nullptr };
            Act         act{ Act::Keep };
            bool        requeue{ false };
            bool        resize{ false };
            bool        refilter{ false };
            bool        failed{ false };
            bool        downChanged{ false };
            std::string why;
            Prep        prep;
        };
        const bool refilterAll = g_refilterAll.exchange(false, std::memory_order_acq_rel);
        std::vector<Job> jobs;
        jobs.reserve(g_sets.size());
        for (auto& sp : g_sets) {
            Set& s = *sp;
            Job  j;
            j.s = &s;
            auto* a    = RE::TESForm::LookupByID<RE::Actor>(s.id);
            auto* root = a ? a->Get3D(false) : nullptr;
            auto* cell = a ? a->GetParentCell() : nullptr;
            auto* w    = cell ? cell->GetbhkWorld() : nullptr;
            if (!a) { j.act = Act::Remove; j.why = "she is gone"; }
            else if (!root) { j.act = Act::Remove; j.why = "her 3D unloaded"; }
            else if (w != s.world.get()) { j.act = Act::Remove; j.why = "she moved to another physics world"; j.requeue = true; }

            else if (root != s.root3D && !Wanted(a)) { j.act = Act::Remove; j.why = "her 3D changed and PPB no longer covers her (race / skeleton / disabled)"; }
            else if (root != s.root3D) { j.act = Act::Swap; j.why = "her 3D changed"; }
            else if ((static_cast<std::uint64_t>(s.id) + g_frame) % kCheckEvery == 0) {
                HopLog::NoteSrc(HopLog::kSrcLegCheck, 1);
                if (!Wanted(a)) { j.act = Act::Remove; j.why = "PPB no longer covers her (race / skeleton / disabled)"; }
                else {
                    for (int k = 0; k < kBodies && j.act == Act::Keep; ++k)
                        if (!s.ride[k] || !IsInside(s.ride[k].get(), root)) { j.act = Act::Swap; j.why = "her leg nodes left her 3D"; }
                    for (int k = 0; k < kBodies && j.act == Act::Keep; ++k)
                        if (!s.body[k] || !E::InWorld(s.body[k], w)) { j.act = Act::Swap; j.why = fmt::format("her {} body left the world (not by PPB)", kBodyName[k]); }
                    if (j.act == Act::Keep) {
                        Geometry    ng;
                        std::string why;
                        if (GeometryOn(a, s.ride, s.foot, ng, why) && !SameSize(ng, s.geo)) {
                            if (Prepare(a, root, j.prep, why)) {
                                j.act    = Act::Swap;
                                j.resize = true;
                                j.why    = fmt::format("her size changed: thigh r {:.2f} -> {:.2f} u, calf r {:.2f} -> {:.2f} u (S {:.3f} -> {:.3f}, q {:.3f} -> {:.3f})",
                                                       s.geo.cap[0].r, j.prep.geo.cap[0].r, s.geo.cap[2].r, j.prep.geo.cap[2].r, s.geo.S, j.prep.geo.S, s.geo.q,
                                                       j.prep.geo.q);
                            }
                        }
                    }
                }
            }
            if (j.act == Act::Swap && !j.resize) {
                std::string why;
                if (!Prepare(a, root, j.prep, why)) {
                    j.act     = Act::Remove;
                    j.why    += fmt::format("; her new legs are not ready ({})", why);
                    j.requeue = true;
                }
            }

            if (j.act == Act::Keep && s.groupNode) {
                const std::uint32_t g = WordOfBodyOn(s.groupNode.get()) >> 16;
                if (g && g != s.group) {

                    s.generation = ++g_gen[s.id];
                    if (log) logger::info("LEGSET {:08X} '{}': her ragdoll group is now 0x{:04X} (was 0x{:04X}) - her set carries it, re-filtered, gen {}", s.id, s.name,
                                          g, s.group, s.generation);
                    s.group    = g;
                    j.refilter = true;
                }
            }
            if (j.act == Act::Keep && a) {
                const std::uint32_t dn = WcBody::DownOf(a);
                if (dn != s.down) { s.down = dn; j.downChanged = true; }
            }
            if (j.act == Act::Keep && refilterAll) j.refilter = true;
            jobs.push_back(std::move(j));
        }

        struct Build {
            RE::FormID  id{ 0 };
            std::string name;
            Prep        prep;
            bool        ok{ false };
        };
        std::vector<Build> builds;
        for (int budget = ObjectHold::LegSetBuildsPerFrame(); budget > 0 && !g_queue.empty();) {
            const RE::FormID id = g_queue.front();
            g_queue.pop_front();
            if (FindSet(id)) continue;
            auto* a    = RE::TESForm::LookupByID<RE::Actor>(id);
            auto* root = a ? a->Get3D(false) : nullptr;
            if (!root || !Wanted(a)) { Unpublish(id); continue; }
            --budget;
            Build b;
            b.id = id;
            b.name = a->GetName();
            std::string why;
            if (!Prepare(a, root, b.prep, why)) { WaitOnce(id, a, why); RetireRefs(b.prep); continue; }
            builds.push_back(std::move(b));
        }

        if (!builds.empty()) g_live.store(true, std::memory_order_release);
        std::vector<void*> worlds;
        auto addWorld = [&](void* w) { if (w && std::find(worlds.begin(), worlds.end(), w) == worlds.end()) worlds.push_back(w); };
        for (auto& j : jobs) addWorld(j.s->world.get());
        for (auto& b : builds) addWorld(b.prep.world.get());
        std::vector<std::unique_ptr<Set>> born;
        const auto t0 = std::chrono::steady_clock::now();
        for (void* w : worlds) {
            E::WorldWriteLock lock(w);
            for (auto& j : jobs) {
                Set& s = *j.s;
                if (s.world.get() != w) continue;
                if (j.act == Act::Remove) {
                    RemoveBodiesLocked(s);
                    continue;
                }
                if (j.act == Act::Swap) {
                    if (j.prep.world.get() != w) {
                        RemoveBodiesLocked(s);
                        j.failed = true;
                        j.why += "; her new legs are in another physics world";
                        continue;
                    }
                    void* nb[kBodies]{};
                    const bool made = CreateBodiesLocked(w, j.prep, nb);
                    RemoveBodiesLocked(s);
                    if (made) Adopt(s, j.prep, nb);
                    else {
                        j.failed = true;
                        j.why += " - the new bodies could not be created";
                        continue;
                    }
                } else if (j.refilter) {
                    for (auto* b : s.body)
                        if (b) {
                            E::SetFilterWord(E::HkOf(b), WordOf(s.group));
                            E::RefilterLocked(w, b);
                        }
                    ++g_nRefiltered;
                }
                DriveLocked(s, a_dt);
            }
            for (auto& b : builds) {
                if (b.ok || b.prep.world.get() != w) continue;
                void* nb[kBodies]{};
                if (!CreateBodiesLocked(w, b.prep, nb)) continue;
                auto s  = std::make_unique<Set>();
                s->id   = b.id;
                s->name = b.name;
                Adopt(*s, b.prep, nb);
                DriveLocked(*s, a_dt);
                b.ok = true;
                born.push_back(std::move(s));
            }
        }
        const double us = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count();
        if (!worlds.empty()) {
            g_driveUsSum += us;
            g_driveUsMax = (std::max)(g_driveUsMax, us);
            ++g_driveN;
        }

        for (auto& j : jobs) {
            Set& s = *j.s;
            if (j.act == Act::Remove || j.failed) {
                if (log) logger::info("LEGSET {:08X} '{}': removed ({}){}", s.id, s.name, j.why, j.requeue || j.failed ? " - `building` again" : "");
                if (j.requeue || j.failed) PublishBuilding(s.id);
                else Unpublish(s.id);
                ++g_nRemoved;
            } else if (j.act == Act::Swap) {
                ++(j.resize ? g_nResized : g_nRebuilt);
                PublishReady(s);
                if (log) logger::info("LEGSET {:08X} '{}': {} gen {} ({}) - {}", s.id, s.name, j.resize ? "RESIZED" : "REBUILT", s.generation, j.why,
                                      Describe(s, &j.prep));
            } else if (j.refilter || j.downChanged)
                PublishReady(s);
        }
        for (auto& sp : g_sets)
            if (!HasBodies(*sp)) RetireRefs(*sp);
        g_sets.erase(std::remove_if(g_sets.begin(), g_sets.end(), [](const std::unique_ptr<Set>& s) { return !HasBodies(*s); }), g_sets.end());
        for (auto& b : builds)
            if (!b.ok) {
                auto* a = RE::TESForm::LookupByID<RE::Actor>(b.id);
                WaitOnce(b.id, a, "her bodies could not be created in her physics world");
            }
        for (auto& s : born) {
            ++g_nBuilt;
            if (auto* a = RE::TESForm::LookupByID<RE::Actor>(s->id)) s->down = WcBody::DownOf(a);
            PublishReady(*s);
            g_waitSaid.erase(s->id);
            if (log) {
                const Build* b = nullptr;
                for (auto& x : builds) if (x.id == s->id) b = &x;
                logger::info("LEGSET {:08X} '{}': BUILT gen {} - {}", s->id, s->name, s->generation, Describe(*s, b ? &b->prep : nullptr));
            }
            g_sets.push_back(std::move(s));
        }
        g_live.store(!g_sets.empty(), std::memory_order_release);

        for (auto& j : jobs) RetireRefs(j.prep);
        for (auto& b : builds) RetireRefs(b.prep);

        if (now - s_lastCensus >= std::chrono::seconds(10)) {
            s_lastCensus = now;
            static bool s_saidEmpty = false;
            const bool  empty = g_sets.empty() && g_queue.empty();
            if (!empty || !s_saidEmpty) {
                s_saidEmpty = empty;
                std::string offered;
                {
                    std::lock_guard lk(g_pubMx);
                    offered = g_offeredTo;
                }
                logger::info("LEGSET census: {} NPC(s) carry a set ({} keyframed bodies), {} queued | rig interface {} | {} API call(s) | built {}, "
                             "rebuilt {}, resized {}, removed {}, re-filtered {} | {} bodies out of the world so far (never freed) | the locked pass "
                             "(births + drive) {:.1f} us/frame avg, {:.1f} max{}",
                             g_sets.size(), g_sets.size() * kBodies, g_queue.size(),
                             g_consumer.load(std::memory_order_relaxed)
                                 ? fmt::format("ASKED (handed to: {}) - rig x leg-set pairs go to the rig", offered.empty() ? "?" : offered)
                                 : fmt::format("NOT asked yet{} - every pair with a set is IGNORED", offered.empty() ? "" : fmt::format(" (handed to: {})", offered)),
                             g_apiCalls.load(std::memory_order_relaxed), g_nBuilt, g_nRebuilt, g_nResized, g_nRemoved, g_nRefiltered, g_leaked,
                             g_driveN ? g_driveUsSum / static_cast<double>(g_driveN) : 0.0, g_driveUsMax,

                             (g_earlyOn || g_nEarly) ? fmt::format(" | `building` answered early {} time(s) so far (wcBuildingEarly {})", g_nEarly,
                                                                   g_earlyOn ? 1 : 0)
                                                     : std::string());
                g_driveUsSum = 0.0;
                g_driveUsMax = 0.0;
                g_driveN     = 0;
            }
        }
    }

}
