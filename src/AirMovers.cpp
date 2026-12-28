// AirMovers.cpp - spells, shouts, breath and arrows as moving air
#include "PCH.h"
#include "AirMovers.h"
#include "AirLaw.h"
#include "Tuning.h"
#include "RigWorld.h"
#include "FrameLanes.h"
#include "shlong/HavokShlong.h"
#include "RE/C/ConeProjectile.h"
#include "RE/F/FlameProjectile.h"
#include "RE/E/ExtraAttachedArrows3D.h"
#include "RE/H/hkpSphereShape.h"
#include "RE/B/bhkNiCollisionObject.h"
#include "RE/B/bhkWorldObject.h"
#include "RE/H/hkpWorldObject.h"
#include "RE/B/BGSExplosion.h"
#include "RE/M/MagicItem.h"
#include "RE/S/SpellItem.h"
#include "RE/E/Effect.h"
#include "RE/E/EffectSetting.h"
#include "RE/T/TESHitEvent.h"
#ifndef NOMINMAX
#    define NOMINMAX
#endif
#include <Windows.h>
#include <excpt.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <new>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace logger = SKSE::log;

namespace PpbAir {
namespace {
    namespace L = PpbAirLaw;

    constexpr int         kKinds = 8;
    constexpr const char* kKindName[kKinds] = { "other", "missile", "lobber", "beam", "flame", "cone", "barrier", "arrow" };
    constexpr const char* kArrName[3] = { "unlimited", "limited", "pending" };

    constexpr std::uint32_t kLawKind[kKinds] = { L::kKindOther, L::kKindMissile, L::kKindLobber, L::kKindBeam, L::kKindFlame, L::kKindCone, L::kKindBarrier,
                                                 L::kKindArrow };
    constexpr const char* kLawKindName[L::kKindCount] = { "other", "missile", "arrow", "flame", "cone", "beam", "lobber", "barrier", "blast", "splash" };
    constexpr const char* kElemName[4] = { "none", "FIRE", "FROST", "SHOCK" };

    constexpr const char* kClassName[L::kClassCount] = { "UNKNOWN", "FIRE", "FROST", "SHOCK", "PUSH", "SHOUT", "HARM", "NO HARM", "PHYSICAL", "NO SPELL" };

    inline bool BlastDue(float a_explR, bool a_ui, bool a_blasted) { return a_explR > 0.f && !a_ui && !a_blasted; }
    inline bool StuckBlastDue(float a_explR, bool a_ui, bool a_blasted, bool a_arrowKind) { return a_arrowKind && BlastDue(a_explR, a_ui, a_blasted); }

    struct Obs {
        std::uint32_t  h{ 0 };
        std::uintptr_t ptr{ 0 };
        std::uint32_t  base{ 0 };
        int            kind{ 0 }, arr{ 0 };
        float          pos[3]{};
        float          radius{ 0.f };
    };

    struct Tail {
        std::uint32_t shooterH{ 0 }, hitH{ 0 };
        int           hitLayer{ -1 }, nImp{ 0 };
        float         moved{ 0.f };
        char          hitNode[96]{};
    };

    struct Rec {
        std::uint32_t  h{ 0 };
        std::uintptr_t ptr{ 0 };
        std::uint32_t  base{ 0 };
        int            kind{ 0 }, arr{ 0 };
        std::uint64_t  firstFrame{ 0 }, lastFrame{ 0 };
        int            frames{ 0 };
        float          ageS{ 0.f };
        float          prev[3]{}, last[3]{};
        float          r0{ 0.f }, r1{ 0.f };
        float          maxSeg{ 0.f }, path{ 0.f };
        Tail           tail;

        float          facing[3]{};
        bool           hasFacing{ false };
        float          dir[3]{};
        bool           hasDir{ false };
        float          lastStep{ 0.f };
        float          hitAt[3]{};
        bool           hasHit{ false };
        int            arrSeen{ -1 };
        bool           stuck{ false };

        std::uint32_t  element{ 0 }, shooterId{ 0 }, explId{ 0 }, spellId{ 0 };
        bool           shooterActor{ false }, dragon{ false };
        float          explR{ 0.f }, drawnU{ 0.f }, recRadius{ 0.f }, recSpeed{ 0.f }, recRange{ 0.f }, spreadDeg{ 0.f };

        float          coneTan{ -1.f }, coneR0{ -1.f }, coneOrigin[3]{}, rtRange{ 0.f }, scale{ 1.f };
        float          vel[3]{}, linVel[3]{};
        bool           ui{ false };
        bool           midSaid{ false }, aimSaid{ false };
        L::Mover       lastM{};
        bool           hasLastM{ false };

        std::uint64_t  stuckFrame{ 0 };

        std::uint32_t  cls{ 0 };
        bool           push{ false }, voice{ false }, harm{ false }, hasSpell{ false }, classFault{ false };
        std::uint32_t  pushEff{ 0 }, harmEff{ 0 }, harmRv{ 0 };
        bool           blasted{ false };
    };

    inline void Step(std::unordered_map<std::uint32_t, Rec>& a_tab, const std::vector<Obs>& a_obs, std::uint64_t a_frame, float a_dt,
                     std::vector<Rec>& a_gone, std::vector<std::uint32_t>& a_new, std::vector<char>& a_first) {
        a_first.assign(a_obs.size(), 0);
        for (size_t i = 0; i < a_obs.size(); ++i) {
            const Obs& o  = a_obs[i];
            auto       it = a_tab.find(o.h);
            if (it != a_tab.end() && it->second.lastFrame == a_frame) continue;
            if (it != a_tab.end() && (it->second.ptr != o.ptr || it->second.base != o.base)) {
                a_gone.push_back(it->second);
                a_tab.erase(it);
                it = a_tab.end();
            }
            a_first[i] = 1;
            if (it == a_tab.end()) {
                Rec r;
                r.h          = o.h;
                r.ptr        = o.ptr;
                r.base       = o.base;
                r.kind       = o.kind;
                r.arr        = o.arr;
                r.firstFrame = r.lastFrame = a_frame;
                r.frames     = 1;
                for (int k = 0; k < 3; ++k) r.prev[k] = r.last[k] = o.pos[k];
                r.r0 = r.r1 = o.radius;
                a_tab.emplace(o.h, r);
                a_new.push_back(o.h);
                continue;
            }
            Rec&        r      = it->second;
            const float d[3]   = { o.pos[0] - r.last[0], o.pos[1] - r.last[1], o.pos[2] - r.last[2] };
            const float s2     = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
            const float seg    = std::isfinite(s2) ? std::sqrt(s2) : 0.f;
            for (int k = 0; k < 3; ++k) {
                r.prev[k] = r.last[k];
                r.last[k] = o.pos[k];
            }
            r.maxSeg    = (std::max)(r.maxSeg, seg);
            r.path     += seg;
            r.frames   += 1;
            r.ageS     += (a_dt > 0.f && std::isfinite(a_dt)) ? a_dt : 0.f;
            r.lastFrame = a_frame;
            r.r1        = o.radius;
            r.arr       = o.arr;
            r.kind      = o.kind;
        }
        for (auto it = a_tab.begin(); it != a_tab.end();) {
            if (it->second.lastFrame != a_frame) {
                a_gone.push_back(it->second);
                it = a_tab.erase(it);
            } else
                ++it;
        }
    }

    template <class F>
    int CopyAll(std::vector<std::uint32_t>& a_buf, F&& a_try, std::uint32_t& a_total) {
        for (int tries = 1;; ++tries) {
            std::uint32_t total = 0;
            if (a_try(a_buf.data(), static_cast<std::uint32_t>(a_buf.size()), total)) {
                a_total = total;
                return tries;
            }
            a_buf.resize(static_cast<size_t>(total) * 2u);
        }
    }

    inline float SegPointDist(const float a_a[3], const float a_b[3], const float a_p[3]) {
        const double d[3] = { static_cast<double>(a_b[0]) - a_a[0], static_cast<double>(a_b[1]) - a_a[1], static_cast<double>(a_b[2]) - a_a[2] };
        const double w[3] = { static_cast<double>(a_p[0]) - a_a[0], static_cast<double>(a_p[1]) - a_a[1], static_cast<double>(a_p[2]) - a_a[2] };
        const double L2   = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
        double       t    = L2 > 1e-12 ? (w[0] * d[0] + w[1] * d[1] + w[2] * d[2]) / L2 : 0.0;
        t                 = t < 0.0 ? 0.0 : (t > 1.0 ? 1.0 : t);
        const double q[3] = { w[0] - t * d[0], w[1] - t * d[1], w[2] - t * d[2] };
        return static_cast<float>(std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2]));
    }

    inline void ClosestOnSeg(const float a_p0[3], const float a_p1[3], const float a_q0[3], const float a_q1[3], float a_out[3]) {
        const double d1[3] = { static_cast<double>(a_p1[0]) - a_p0[0], static_cast<double>(a_p1[1]) - a_p0[1], static_cast<double>(a_p1[2]) - a_p0[2] };
        const double d2[3] = { static_cast<double>(a_q1[0]) - a_q0[0], static_cast<double>(a_q1[1]) - a_q0[1], static_cast<double>(a_q1[2]) - a_q0[2] };
        const double r[3]  = { static_cast<double>(a_p0[0]) - a_q0[0], static_cast<double>(a_p0[1]) - a_q0[1], static_cast<double>(a_p0[2]) - a_q0[2] };
        const double a = d1[0] * d1[0] + d1[1] * d1[1] + d1[2] * d1[2], e = d2[0] * d2[0] + d2[1] * d2[1] + d2[2] * d2[2];
        const double f = d2[0] * r[0] + d2[1] * r[1] + d2[2] * r[2];
        double       s = 0.0;
        if (a > 1e-12) {
            const double c = d1[0] * r[0] + d1[1] * r[1] + d1[2] * r[2];
            if (e <= 1e-12)
                s = -c / a;
            else {
                const double b = d1[0] * d2[0] + d1[1] * d2[1] + d1[2] * d2[2], den = a * e - b * b;
                s = den > 1e-12 ? (b * f - c * e) / den : 0.0;
                s = s < 0.0 ? 0.0 : (s > 1.0 ? 1.0 : s);
                double t = (b * s + f) / e;
                if (t < 0.0) { t = 0.0; s = -c / a; }
                else if (t > 1.0) { t = 1.0; s = (b - c) / a; }
            }
            s = s < 0.0 ? 0.0 : (s > 1.0 ? 1.0 : s);
        }
        for (int k = 0; k < 3; ++k) a_out[k] = static_cast<float>(a_p0[k] + s * d1[k]);
    }

    inline float Pct(std::vector<float> a_v, double a_q) {
        if (a_v.empty()) return 0.f;
        std::sort(a_v.begin(), a_v.end());
        const size_t i = static_cast<size_t>(std::floor(a_q * static_cast<double>(a_v.size() - 1) + 0.5));
        return a_v[(std::min)(i, a_v.size() - 1)];
    }

    inline float ClassMultOf(std::uint32_t a_cls, std::uint32_t a_el, float a_fire, float a_frost, float a_push, float a_voice, float a_other,
                             float a_noHarm) {
        switch (a_cls) {
        case L::kClassFire:     return a_fire;
        case L::kClassFrost:    return a_frost;
        case L::kClassPush:     return a_push;
        case L::kClassShout:    return a_voice;
        case L::kClassHarm:     return a_other;
        case L::kClassNoHarm:
        case L::kClassNoSpell:  return a_noHarm;
        case L::kClassPhysical: return a_el == L::kElemFire ? a_fire : a_el == L::kElemFrost ? a_frost : 1.f;
        default:                return 0.f;
        }
    }

    constexpr std::uint32_t kArchValueModifier = 0, kArchAbsorb = 4, kArchDualValueModifier = 5, kArchStagger = 33, kArchPeakValueModifier = 34;
    constexpr std::uint32_t kMgDetrimental = 1u << 2, kMgHideInUI = 1u << 15;
    inline bool PushEffect(std::uint32_t a_arch, std::uint32_t a_flags) { return a_arch == kArchStagger && !(a_flags & kMgHideInUI); }
    inline bool HarmEffect(std::uint32_t a_arch, std::uint32_t a_flags) {
        return (a_flags & kMgDetrimental) != 0u &&
               (a_arch == kArchValueModifier || a_arch == kArchDualValueModifier || a_arch == kArchPeakValueModifier || a_arch == kArchAbsorb);
    }

    using Clock = std::chrono::steady_clock;
    double Us(Clock::time_point a_t0, Clock::time_point a_t1) { return std::chrono::duration<double, std::micro>(a_t1 - a_t0).count(); }
    float  Num(float a_v, float a_def) { return std::isfinite(a_v) ? a_v : a_def; }
    float  Pos(float a_v, float a_def) { const float v = Num(a_v, a_def); return v > 0.f ? v : 0.f; }

    int SehFilter(unsigned long a_code) {
        return (a_code == EXCEPTION_ACCESS_VIOLATION || a_code == EXCEPTION_IN_PAGE_ERROR || a_code == EXCEPTION_DATATYPE_MISALIGNMENT)
                   ? EXCEPTION_EXECUTE_HANDLER
                   : EXCEPTION_CONTINUE_SEARCH;
    }

    struct Probe {
        const void*   data[3];
        std::uint32_t size[3];
        std::uint32_t cap[3];
        std::uint32_t lockOwner;
        std::uint32_t lockCount;
    };
    bool ProbeSeh(const RE::Projectile::Manager* a_m, Probe* a_p) {
        __try {
            const RE::BSTArray<RE::ProjectileHandle>* arr[3] = { &a_m->unlimited, &a_m->limited, &a_m->pending };
            for (int i = 0; i < 3; ++i) {
                a_p->data[i] = arr[i]->data();
                a_p->size[i] = arr[i]->size();
                a_p->cap[i]  = arr[i]->capacity();
            }
            const volatile std::uint32_t* lk = reinterpret_cast<const volatile std::uint32_t*>(&a_m->projectileLock);
            a_p->lockOwner = lk[0];
            a_p->lockCount = lk[1];
            return true;
        } __except (SehFilter(GetExceptionCode())) {
            return false;
        }
    }

    struct Fields {
        std::uint32_t flags{ 0 };
        std::uint8_t  refType{ 0 };
        float         pos[3]{}, vel[3]{};
        std::uint32_t shooterH{ 0 };
        float         distMoved{ 0.f };
        bool          phantom{ false }, has3D{ false }, hasCol{ false };
        int           layer{ -1 };

        const RE::BGSProjectile* base{ nullptr };
        std::uint32_t            baseId{ 0 };
        int                      kind{ 0 };
        float speed{ 0.f }, gravity{ 0.f }, range{ 0.f }, radius{ 0.f }, life{ 0.f }, relaunch{ 0.f }, force{ 0.f }, spread{ 0.f };
        std::uint32_t explId{ 0 };

        float coneR{ -1.f }, coneR0{ -1.f }, flameExp{ -1.f }, flameAngle{ -1.f };

        int           nImp{ 0 };
        std::uint32_t hitH{ 0 };
        int           hitLayer{ -1 };
        float         hitAt[3]{};
        char          hitNode[96]{};

        float         ax{ 0.f }, az{ 0.f };
        float         linVel[3]{};
        float         coneTan{ -1.f };
        float         coneOrigin[3]{};
        float         rtRange{ 0.f }, scale{ 1.f };
        std::uint32_t rtExplId{ 0 };
        float         rtExplR{ 0.f };
        float         recExplR{ 0.f };
        std::int16_t  bMin[3]{}, bMax[3]{};
    };
    void ReadFields(RE::Projectile* a_p, Fields& a_f) {
        auto& rt = a_p->GetProjectileRuntimeData();

        a_f.flags   = rt.flags.underlying();
        a_f.refType = static_cast<std::uint8_t>(a_p->GetFormType());
        const RE::NiPoint3 p = a_p->GetPosition();
        a_f.pos[0] = p.x; a_f.pos[1] = p.y; a_f.pos[2] = p.z;
        a_f.vel[0] = rt.velocity.x; a_f.vel[1] = rt.velocity.y; a_f.vel[2] = rt.velocity.z;
        a_f.shooterH  = rt.shooter.native_handle();
        a_f.distMoved = rt.distanceMoved;
        a_f.phantom   = rt.unk0E0 != nullptr;

        a_f.ax = a_p->data.angle.x;
        a_f.az = a_p->data.angle.z;
        a_f.linVel[0] = rt.linearVelocity.x; a_f.linVel[1] = rt.linearVelocity.y; a_f.linVel[2] = rt.linearVelocity.z;
        a_f.rtRange = rt.range;
        a_f.scale   = rt.scale;
        if (const RE::BGSExplosion* ex = rt.explosion) {
            a_f.rtExplId = ex->GetFormID();
            a_f.rtExplR  = ex->data.radius;
        }
        if (const RE::LOADED_REF_DATA* ld = a_p->loadedData)
            if (const RE::NiAVObject* r3 = ld->data3D.get()) {
                a_f.has3D = true;
                if (const RE::NiCollisionObject* col = r3->collisionObject.get()) {
                    a_f.hasCol = true;

                    const auto* nc = static_cast<const RE::bhkNiCollisionObject*>(col);
                    if (const RE::bhkWorldObject* wo = nc->body.get())
                        if (const RE::hkReferencedObject* ho = wo->referencedObject.get())
                            a_f.layer = static_cast<int>(static_cast<const RE::hkpWorldObject*>(ho)->collidable.broadPhaseHandle.collisionFilterInfo.filter & 0x7Fu);
                }
            }
        if (const RE::BGSProjectile* b = a_p->GetProjectileBase()) {
            a_f.base   = b;
            a_f.baseId = b->GetFormID();
            a_f.kind   = b->IsMissile() ? 1 : b->IsGrenade() ? 2 : b->IsBeam() ? 3 : b->IsFlamethrower() ? 4 : b->IsCone() ? 5 : b->IsBarrier() ? 6 : b->IsArrow() ? 7 : 0;
            const auto& d = b->data;
            a_f.speed    = d.speed;
            a_f.gravity  = d.gravity;
            a_f.range    = d.range;
            a_f.radius   = d.collisionRadius;
            a_f.life     = d.lifetime;
            a_f.relaunch = d.relaunchInterval;
            a_f.force    = d.force;
            a_f.spread   = d.coneSpread;
            a_f.explId   = d.explosionType ? d.explosionType->GetFormID() : 0u;
            a_f.recExplR = d.explosionType ? d.explosionType->data.radius : 0.f;
            a_f.bMin[0] = b->boundData.boundMin.x; a_f.bMin[1] = b->boundData.boundMin.y; a_f.bMin[2] = b->boundData.boundMin.z;
            a_f.bMax[0] = b->boundData.boundMax.x; a_f.bMax[1] = b->boundData.boundMax.y; a_f.bMax[2] = b->boundData.boundMax.z;
        }
        if (a_p->GetFormType() == RE::FormType::ProjectileCone) {
            const auto& c = static_cast<RE::ConeProjectile*>(a_p)->GetConeRuntimeData();
            a_f.coneR0 = c.initialCollisionSphereRadius;
            if (const RE::hkpSphereShape* s = c.collisionShape.get()) a_f.coneR = s->radius;
            a_f.coneTan = c.coneAngleTangent;
            a_f.coneOrigin[0] = c.origin.x; a_f.coneOrigin[1] = c.origin.y; a_f.coneOrigin[2] = c.origin.z;
        } else if (a_p->GetFormType() == RE::FormType::ProjectileFlame) {
            const auto& fl = static_cast<RE::FlameProjectile*>(a_p)->GetFlameRuntimeData();
            a_f.flameExp   = fl.expirationTimer;
            a_f.flameAngle = fl.coneAngle;
        }
        int n = 0;
        for (RE::Projectile::ImpactData* imp : rt.impacts) {
            if (!imp) continue;
            if (n == 0) {
                a_f.hitH     = imp->collidee.native_handle();
                a_f.hitLayer = static_cast<int>(imp->collidedLayer.underlying());
                a_f.hitAt[0] = imp->desiredTargetLoc.x; a_f.hitAt[1] = imp->desiredTargetLoc.y; a_f.hitAt[2] = imp->desiredTargetLoc.z;
                if (const RE::NiNode* nd = imp->damageRootNode)
                    if (const char* nm = nd->name.c_str()) {
                        size_t k = 0;
                        for (; k + 1 < sizeof(a_f.hitNode) && nm[k]; ++k) a_f.hitNode[k] = nm[k];
                        a_f.hitNode[k] = 0;
                    }
            }
            if (++n >= 2) break;
        }
        a_f.nImp = n;
    }
    bool ReadFieldsSeh(RE::Projectile* a_p, Fields* a_f) {
        __try {
            ReadFields(a_p, *a_f);
            return true;
        } __except (SehFilter(GetExceptionCode())) {
            return false;
        }
    }

    struct NewX {
        std::uint32_t element{ 0 }, spellId{ 0 }, effExplId{ 0 };
        float         effExplR{ 0.f };

        bool          hasSpell{ false }, push{ false }, voice{ false }, harm{ false }, fault{ false };
        std::uint32_t pushEff{ 0 }, harmEff{ 0 }, harmRv{ 0 };
    };
    std::uint32_t ElementOfKeywords(const RE::EffectSetting* a_mg) {
        if (!a_mg->keywords) return 0;
        for (std::uint32_t i = 0; i < a_mg->numKeywords; ++i) {
            const RE::BGSKeyword* kw = a_mg->keywords[i];
            const char*           n  = kw ? kw->formEditorID.c_str() : nullptr;
            if (!n) continue;
            if (_stricmp(n, "MagicDamageFire") == 0) return L::kElemFire;
            if (_stricmp(n, "MagicDamageFrost") == 0) return L::kElemFrost;
            if (_stricmp(n, "MagicDamageShock") == 0) return L::kElemShock;
        }
        return 0;
    }
    void ReadNew(RE::Projectile* a_p, NewX& a_x) {
        auto&          rt = a_p->GetProjectileRuntimeData();
        RE::MagicItem* sp = rt.spell;
        if (!sp) return;
        a_x.hasSpell = true;
        a_x.spellId = sp->GetFormID();

        if (sp->GetFormType() == RE::FormType::Spell)
            a_x.voice = static_cast<const RE::SpellItem*>(sp)->data.spellType == RE::MagicSystem::SpellType::kVoicePower;
        float bestEl = -1e30f, bestEx = -1e30f, bestPush = -1e30f, bestHarm = -1e30f;
        for (RE::Effect* e : sp->effects) {
            if (!e || !e->baseEffect) continue;
            const RE::EffectSetting* mg = e->baseEffect;
            std::uint32_t            el = 0;
            const RE::ActorValue     rv = mg->data.resistVariable;
            if (rv == RE::ActorValue::kResistFire) el = L::kElemFire;
            else if (rv == RE::ActorValue::kResistFrost) el = L::kElemFrost;
            else if (rv == RE::ActorValue::kResistShock) el = L::kElemShock;
            if (!el) el = ElementOfKeywords(mg);
            const float c = std::isfinite(e->cost) ? e->cost : 0.f;
            if (el && c > bestEl) {
                bestEl      = c;
                a_x.element = el;
            }

            using Arch = RE::EffectArchetypes::ArchetypeID;
            using MFlag = RE::EffectSetting::EffectSettingData::Flag;
            static_assert(static_cast<std::uint32_t>(Arch::kStagger) == kArchStagger && static_cast<std::uint32_t>(Arch::kValueModifier) == kArchValueModifier &&
                              static_cast<std::uint32_t>(Arch::kDualValueModifier) == kArchDualValueModifier &&
                              static_cast<std::uint32_t>(Arch::kPeakValueModifier) == kArchPeakValueModifier && static_cast<std::uint32_t>(Arch::kAbsorb) == kArchAbsorb &&
                              static_cast<std::uint32_t>(MFlag::kHideInUI) == kMgHideInUI && static_cast<std::uint32_t>(MFlag::kDetrimental) == kMgDetrimental,
                          "the pure PUSH / HARM constants = CommonLibVR's enums");
            const std::uint32_t ar = static_cast<std::uint32_t>(mg->data.archetype);
            const std::uint32_t fl = static_cast<std::uint32_t>(mg->data.flags.underlying());
            if (PushEffect(ar, fl)) {
                a_x.push = true;
                if (c > bestPush) {
                    bestPush    = c;
                    a_x.pushEff = mg->GetFormID();
                }
            }
            if (HarmEffect(ar, fl)) {
                a_x.harm = true;
                if (c > bestHarm) {
                    bestHarm    = c;
                    a_x.harmEff = mg->GetFormID();
                    a_x.harmRv  = static_cast<std::uint32_t>(rv);
                }
            }
            if (const RE::BGSExplosion* ex = mg->data.explosion; ex && c > bestEx) {
                bestEx        = c;
                a_x.effExplId = ex->GetFormID();
                a_x.effExplR  = ex->data.radius;
            }
        }
    }
    bool ReadNewSeh(RE::Projectile* a_p, NewX* a_x) {
        __try {
            ReadNew(a_p, *a_x);
            return true;
        } __except (SehFilter(GetExceptionCode())) {
            return false;
        }
    }

    struct Arrows { int slots{ 0 }, n{ 0 }, col{ 0 }; };
    void ReadArrows(const RE::ExtraAttachedArrows3D* a_x, Arrows& a_a) {
        a_a.slots = static_cast<int>(a_x->data.size());
        for (std::uint32_t i = 0; i < a_x->data.size(); ++i) {
            const RE::NiAVObject* o = a_x->data[i].arrow3D.get();
            if (!o) continue;
            ++a_a.n;
            a_a.col += o->collisionObject.get() ? 1 : 0;
        }
    }
    bool ReadArrowsSeh(const RE::ExtraAttachedArrows3D* a_x, Arrows* a_a) {
        __try {
            ReadArrows(a_x, *a_a);
            return true;
        } __except (SehFilter(GetExceptionCode())) {
            return false;
        }
    }

    std::uint64_t g_lastDeferred = 0;

    template <class T>
    void Forget(RE::NiPointer<T>& a_p) {

        alignas(RE::NiPointer<T>) unsigned char sink[sizeof(RE::NiPointer<T>)];
        ::new (static_cast<void*>(sink)) RE::NiPointer<T>(std::move(a_p));
    }
    template <class T>
    void Let(RE::NiPointer<T>& a_p) {
        T* const o = a_p.get();
        if (!o) return;
        RE::BSHandleRefObject* const ho = o;
        SKSE::stl::atomic_ref        rc{ ho->_refCount };
        std::uint32_t                c = rc.load();
        while ((c & RE::BSHandleRefObject::kRefCountMask) >= 2u)
            if (rc.compare_exchange_weak(c, c - 1u)) {
                Forget(a_p);
                return;
            }

        FrameLanes::DeferRefRelease(RE::NiPointer<RE::TESObjectREFR>(std::move(a_p)));
        ++g_lastDeferred;
    }
    template <class T>
    struct LetOnExit {
        explicit LetOnExit(RE::NiPointer<T>& a_p) : p(a_p) {}
        LetOnExit(const LetOnExit&)            = delete;
        LetOnExit& operator=(const LetOnExit&) = delete;
        ~LetOnExit() { Let(p); }
        RE::NiPointer<T>& p;
    };

    template <class T>
    RE::NiPointer<T> Resolve(std::uint32_t a_raw) {
        static_assert(sizeof(RE::BSPointerHandle<T>) == sizeof(std::uint32_t), "a pointer handle is one 32-bit value (CL B/BSPointerHandle.h)");
        if (!a_raw) return RE::NiPointer<T>();
        RE::BSPointerHandle<T> h;
        std::memcpy(static_cast<void*>(&h), &a_raw, sizeof a_raw);
        const RE::BSPointerHandle<T>& ch = h;
        return ch.get();
    }
    std::string RefText(std::uint32_t a_raw) {
        if (!a_raw) return std::string("none");
        RE::NiPointer<RE::TESObjectREFR> r = Resolve<RE::TESObjectREFR>(a_raw);
        const LetOnExit<RE::TESObjectREFR> let(r);
        if (!r) return fmt::format("handle 0x{:X} (not resolved)", a_raw);
        const char* nm = r->GetName();
        return fmt::format("{:08X} '{}'", r->GetFormID(), nm ? nm : "");
    }

    struct ShooterX {
        std::uint32_t id{ 0 };
        bool          actor{ false }, dragon{ false };
    };
    ShooterX ShooterOf(std::uint32_t a_raw) {
        ShooterX s;
        if (!a_raw) return s;
        RE::NiPointer<RE::TESObjectREFR> r = Resolve<RE::TESObjectREFR>(a_raw);
        const LetOnExit<RE::TESObjectREFR> let(r);
        if (!r) return s;
        s.id = r->GetFormID();
        if (auto* a = r->As<RE::Actor>()) {
            s.actor = true;
            if (const RE::TESRace* race = a->GetRace()) s.dragon = race->HasKeywordString("ActorTypeDragon");
        }
        return s;
    }

    struct HitSlot {
        std::atomic<std::uint32_t> seq{ 0 }, target{ 0 }, cause{ 0 }, source{ 0 }, proj{ 0 };
    };
    constexpr std::uint32_t    kRing = 256;
    HitSlot                    g_ring[kRing];
    std::atomic<std::uint32_t> g_ringW{ 0 };
    std::atomic<bool>          g_hitArmed{ false };
    std::uint32_t              g_ringR = 0;
    class HitSink final : public RE::BSTEventSink<RE::TESHitEvent> {
    public:
        RE::BSEventNotifyControl ProcessEvent(const RE::TESHitEvent* a_ev, RE::BSTEventSource<RE::TESHitEvent>*) override {
            if (!a_ev || !g_hitArmed.load(std::memory_order_relaxed)) return RE::BSEventNotifyControl::kContinue;
            const RE::TESObjectREFR* t   = a_ev->target.get();
            const RE::TESObjectREFR* c   = a_ev->cause.get();
            const std::uint32_t      tid = t ? t->GetFormID() : 0u, cid = c ? c->GetFormID() : 0u;
            const std::uint32_t      i   = g_ringW.fetch_add(1u, std::memory_order_acq_rel);
            HitSlot&                 s   = g_ring[i % kRing];
            s.seq.store(2u * i + 1u, std::memory_order_relaxed);
            std::atomic_thread_fence(std::memory_order_release);
            s.target.store(tid, std::memory_order_relaxed);
            s.cause.store(cid, std::memory_order_relaxed);
            s.source.store(a_ev->source, std::memory_order_relaxed);
            s.proj.store(a_ev->projectile, std::memory_order_relaxed);
            s.seq.store(2u * i + 2u, std::memory_order_release);
            return RE::BSEventNotifyControl::kContinue;
        }
    };
    HitSink g_hitSink;
    bool    g_hitSinkInstalled = false;
    struct Hit {
        std::uint32_t target{ 0 }, cause{ 0 }, source{ 0 }, proj{ 0 };
    };

    constexpr std::uint32_t kInited    = static_cast<std::uint32_t>(RE::Projectile::Flags::kInited);
    constexpr std::uint32_t kDestroyed = static_cast<std::uint32_t>(RE::Projectile::Flags::kDestroyed);
    struct Win {
        double        s{ 0.0 };
        int           frames{ 0 };
        std::uint64_t nNew{ 0 }, nGone{ 0 }, newKind[kKinds]{};
        int           mostAlive{ 0 }, hostedMax{ 0 };
        std::vector<float> nearest;
        double        usSum{ 0.0 }, usMax{ 0.0 }, lockMax{ 0.0 };
        std::uint64_t unresolved{ 0 }, layoutFaults{ 0 }, regrow{ 0 }, skipped{ 0 }, fieldFaults{ 0 }, nullMgr{ 0 }, arrowFaults{ 0 };
        std::uint32_t live{ 0 }, liveArr[3]{};

        std::uint64_t mvShape[4]{}, mvKind[L::kKindCount]{}, mvAir{ 0 };
        std::uint64_t noUi{ 0 }, noJump{ 0 }, noStuck{ 0 }, noShock{ 0 }, noKind{ 0 }, noFinite{ 0 }, noEmitterAim{ 0 };
        std::uint64_t goneExt{ 0 }, blastsMade{ 0 }, blastsNoSpeed{ 0 }, emitterExpl{ 0 }, stuckN{ 0 }, newFaults{ 0 };
        int           aimMovN{ 0 }, aimEmN{ 0 };
        float         aimMovMax{ 0.f }, aimMovSum{ 0.f }, aimEmMax{ 0.f }, aimEmSum{ 0.f };
        std::uint64_t hitsSeen{ 0 }, hitsNoProj{ 0 }, hitsJoined{ 0 }, splashes{ 0 }, splashIntoBlast{ 0 }, hitsNoRec{ 0 }, hitsNoSplashKind{ 0 }, hitsLost{ 0 };
        std::uint64_t pushes{ 0 }, pushKind[L::kKindCount]{};
        float         pushDvMax{ 0.f }, pushKMax{ 0.f };
        double        mvUsSum{ 0.0 }, mvUsMax{ 0.0 };

        std::uint64_t newClass[L::kClassCount]{}, noClass{ 0 }, blastRefused{ 0 }, stuckNoBlast{ 0 };
        std::uint64_t pubCalls{ 0 }, pubOn{ 0 }, pubOff{ 0 }, pubLate{ 0 }, pubMovers{ 0 }, pubAir{ 0 };
    };
    bool          g_on = false;
    std::uint64_t g_frame = 0;
    Win           g_win;
    bool          g_saidRead = false, g_saidNull = false, g_saidLayout = false;
    std::uint32_t g_frameAir = 0;
    std::unordered_map<std::uint32_t, Rec>        g_tab;
    std::unordered_set<std::uint32_t>             g_formSaid;
    std::unordered_map<std::uint32_t, std::string> g_edid;
    std::unordered_map<std::uint32_t, std::pair<int, int>> g_arrowsSaid;
    std::vector<std::uint32_t> g_buf;
    std::vector<Obs>           g_obs;
    std::vector<Fields>        g_fld;
    std::vector<Rec>           g_gone;
    std::vector<std::uint32_t> g_new;
    std::vector<char>          g_first;
    std::vector<std::pair<RE::FormID, RE::NiPoint3>> g_centres;
    std::unordered_map<std::uint32_t, std::pair<RE::FormID, float>> g_near;

    std::vector<NewX>          g_nx;
    std::vector<ShooterX>      g_sx;
    std::vector<char>          g_isNew;
    std::vector<Rec>           g_goneRecent;
    std::vector<L::Mover>      g_movers;
    struct Blast {
        L::Mover      m{};
        float         front{ 0.f };
    };
    std::vector<Blast>         g_blasts;
    std::vector<Hit>           g_hits;
    std::unordered_set<std::uint32_t>             g_uiSaid, g_pendingSaid;
    std::unordered_map<std::uint32_t, std::uint64_t> g_pendingSeen;
    std::unordered_set<std::uint32_t>             g_noRecSaid;
    bool          g_windWas = false, g_windSaid = false, g_seatSaid = false;
    struct Pass {
        std::uint32_t id{ 0 }, kind{ 0 }, npc{ 0 }, flags{ 0 }, element{ 0 };
        std::string   name;
        int           pushes{ 0 }, pieces{ 0 };
        std::uint32_t pieceMask{ 0 };
        float         dvMax{ 0.f }, distMin{ 1e9f }, kMax{ 0.f }, airU{ 0.f }, edgeU{ 0.f }, ownU{ 0.f };
        std::uint64_t lastFrame{ 0 };
        std::uint32_t cls{ 0 };
    };
    std::vector<Pass>          g_pass;

    float         g_dialSaid[7] = { -1.f, -1.f, -1.f, -1.f, -1.f, -1.f, -1.f };

    const std::string& EdidOf(const RE::BGSProjectile* a_b, std::uint32_t a_id) {
        auto it = g_edid.find(a_id);
        if (it == g_edid.end()) {
            const char* e = a_b ? a_b->GetFormEditorID() : nullptr;
            it = g_edid.emplace(a_id, std::string(e ? e : "")).first;
        }
        return it->second;
    }
    std::string NameOfId(RE::FormID a_id) {
        const auto* a = RE::TESForm::LookupByID<RE::Actor>(a_id);
        const char* nm = a ? a->GetName() : nullptr;
        return nm ? std::string(nm) : std::string();
    }
    std::string NearText(std::uint32_t a_h) {
        if (g_centres.empty()) return std::string("none hosted");
        const auto it = g_near.find(a_h);
        if (it == g_near.end() || !it->second.first) return std::string("none hosted");
        return fmt::format("{:08X} '{}' {:.1f} u", it->second.first, NameOfId(it->second.first), it->second.second);
    }

    struct Knobs {
        bool  wind{ false }, drawn{ true };
        float tail{ 0.f }, u[L::kKindCount]{}, fire{ 1.f }, frost{ 1.f }, dragon{ 1.f }, sizeBig{ 1.5f }, sizeSmall{ 2.f }, blastSize{ 2.5f };
        float flameR0{ 8.f }, flameTan{ 0.f }, blastSpeed{ 2000.f }, catchS{ 0.04f }, radial{ 0.3f }, hitS{ 0.05f };

        float push{ 1.f }, voice{ 0.f }, other{ 1.f }, noHarm{ 0.f }, hair{ 0.6f }, cape{ 0.6f };
    };
    bool WindKnob() { return Num(ObjectHold::g_tune.pjAirWind, 1.f) > 0.5f; }
    Knobs ReadKnobs() {
        const auto& t = ObjectHold::g_tune;
        Knobs       k;
        k.wind                  = WindKnob();
        k.tail                  = Pos(t.pjAirTail, 0.6f);
        k.u[L::kKindMissile]    = Pos(t.pjAirMissileU, 400.f);
        k.u[L::kKindArrow]      = Pos(t.pjAirArrowU, 1500.f);
        k.u[L::kKindFlame]      = Pos(t.pjAirFlameU, 350.f);
        k.u[L::kKindBeam]       = k.u[L::kKindFlame];
        k.u[L::kKindCone]       = Pos(t.pjAirConeU, 900.f);
        k.u[L::kKindBlast]      = Pos(t.pjAirBlastU, 800.f);
        k.u[L::kKindSplash]     = Pos(t.pjAirHitU, 300.f);
        k.fire                  = Pos(t.pjAirFire, 1.f);
        k.frost                 = Pos(t.pjAirFrost, 1.f);
        k.dragon                = Pos(t.pjAirDragon, 1.5f);
        k.sizeBig               = Pos(t.pjAirSizeBig, 1.5f);
        k.sizeSmall             = Pos(t.pjAirSizeSmall, 2.f);
        k.blastSize             = Pos(t.pjAirBlastSize, 2.5f);
        k.drawn                 = Num(t.pjAirSizeFrom, 1.f) > 0.5f;
        k.flameR0               = Pos(t.pjAirFlameR0, 8.f);

        k.flameTan              = std::tan((std::min)(Pos(t.pjAirFlameSpreadDeg, 8.f), 89.9f) * 0.0174532925f);
        k.blastSpeed            = Pos(t.pjAirBlastSpeedU, 2000.f);
        k.catchS                = Pos(t.pjAirCatchS, 0.04f);
        k.radial                = Pos(t.pjAirRadial, 0.3f);
        k.hitS                  = Pos(t.pjAirHitS, 0.05f);
        k.push                  = Pos(t.pjAirPush, 1.f);
        k.voice                 = Pos(t.pjAirVoice, 0.f);
        k.other                 = Pos(t.pjAirOther, 1.f);
        k.noHarm                = Pos(t.pjAirNoHarm, 0.f);
        k.hair                  = Pos(t.pjAirHair, 0.6f);
        k.cape                  = Pos(t.pjAirCape, 0.6f);
        return k;
    }

    float ClassMult(const Knobs& a_k, std::uint32_t a_cls, std::uint32_t a_el) {
        return ClassMultOf(a_cls, a_el, a_k.fire, a_k.frost, a_k.push, a_k.voice, a_k.other, a_k.noHarm);
    }

    const char* ClassDialName(std::uint32_t a_cls) {
        switch (a_cls) {
        case L::kClassFire:     return "pjAirFire";
        case L::kClassFrost:    return "pjAirFrost";
        case L::kClassPush:     return "pjAirPush";
        case L::kClassShout:    return "pjAirVoice";
        case L::kClassHarm:     return "pjAirOther";
        case L::kClassNoHarm:
        case L::kClassNoSpell:  return "pjAirNoHarm";
        case L::kClassPhysical: return "1 (an arrow) x pjAirFire / pjAirFrost if it carries one";
        case L::kClassShock:    return "none, no key";
        default:                return "none - fail closed";
        }
    }

    float OwnOf(const Rec& a_r, const Knobs& a_k) {
        float own = a_k.drawn ? (std::max)(a_r.recRadius, a_r.drawnU) : a_r.recRadius;
        if (std::isfinite(a_r.scale) && a_r.scale > 0.1f && a_r.scale < 10.f) own *= a_r.scale;
        return own;
    }
    void BoundsOf(L::Mover& a_m) {
        if (a_m.shape == L::kShapeTube) {
            for (int c = 0; c < 3; ++c) a_m.bc[c] = 0.5f * (a_m.a[c] + a_m.b[c]);
            a_m.bR = 0.5f * a_m.reachU + a_m.ownU * a_m.sizeMult;
        } else if (a_m.shape == L::kShapeStream) {
            for (int c = 0; c < 3; ++c) a_m.bc[c] = a_m.a[c] + a_m.dir[c] * 0.5f * a_m.reachU;
            a_m.bR = 0.5f * a_m.reachU + (a_m.ownU + a_m.reachU * a_m.growTan) * a_m.sizeMult;
        } else if (a_m.shape == L::kShapeBurst) {
            for (int c = 0; c < 3; ++c) a_m.bc[c] = a_m.a[c];
            a_m.bR = a_m.reachU;
        }
    }
    bool MoverFinite(const L::Mover& a_m) {
        return L::Fin3(a_m.a) && L::Fin3(a_m.b) && L::Fin3(a_m.dir) && L::Fin(a_m.ownU) && L::Fin(a_m.reachU) && L::Fin(a_m.airU) && L::Fin(a_m.growTan) &&
               L::Fin3(a_m.bc) && L::Fin(a_m.bR) && L::Fin(a_m.speedU);
    }

    L::Mover MoverBase(const Rec& a_r, const Knobs& a_k, float a_dt) {
        L::Mover m{};
        m.id            = a_r.h;
        m.kind          = kLawKind[(a_r.kind >= 0 && a_r.kind < kKinds) ? a_r.kind : 0];
        m.projFormId    = a_r.base;
        m.shooterFormId = a_r.shooterId;
        m.element       = a_r.element;
        m.explosionFormId = a_r.explId;
        m.dtS           = a_dt;
        m.catchS        = a_k.catchS;
        m.radialFrac    = a_k.radial;
        m.ageS          = a_r.ageS;
        m.movedU        = a_r.tail.moved;
        m.recSpeedU     = a_r.recSpeed;
        m.recRadiusU    = a_r.recRadius;
        m.sizeMult      = m.kind == L::kKindArrow ? a_k.sizeSmall : a_k.sizeBig;
        m.flags |= a_r.shooterActor ? L::kFlagShooterActor : 0u;
        m.flags |= a_r.dragon ? L::kFlagDragon : 0u;

        m.airClass = a_r.cls;
        m.flags |= a_r.cls == L::kClassShock ? L::kFlagShock : 0u;
        m.flags |= a_r.voice ? L::kFlagShout : 0u;
        m.flags |= a_r.push ? L::kFlagPush : 0u;
        const float cm = ClassMult(a_k, a_r.cls, a_r.element);
        if (!(cm > 0.f)) m.flags |= L::kFlagClassNoAir;
        m.airU = a_k.u[m.kind] * cm * (a_r.dragon ? a_k.dragon : 1.f);
        return m;
    }

    L::Mover MakeLive(Rec& a_r, const Knobs& a_k, float a_dt, bool a_new) {
        L::Mover m = MoverBase(a_r, a_k, a_dt);
        if (a_new) m.flags |= L::kFlagNew;
        if (a_r.stuck) m.flags |= L::kFlagStuck;
        if (a_r.ui) m.flags |= L::kFlagUi;

        const bool emitterKind = m.kind == L::kKindFlame || m.kind == L::kKindBeam;
        const bool emitter     = emitterKind && a_r.tail.moved <= 1.f;
        bool noAir = (m.flags & (L::kFlagUi | L::kFlagShock | L::kFlagStuck | L::kFlagClassNoAir)) != 0u;
        if (m.kind == L::kKindLobber || m.kind == L::kKindBarrier || m.kind == L::kKindOther ||
            (m.kind == L::kKindBeam && !(a_r.element == L::kElemFire || a_r.element == L::kElemFrost))) {
            m.flags |= L::kFlagKindNoAir;
            noAir = true;
        }
        if (emitter) {
            m.flags |= L::kFlagEmitter | L::kFlagDirFacing;
            m.shape = L::kShapeStream;
            std::memcpy(m.a, a_r.last, sizeof(m.a));
            if (a_r.hasFacing)
                std::memcpy(m.dir, a_r.facing, sizeof(m.dir));
            else {
                noAir = true;
                m.flags |= L::kFlagNotFinite;
            }
            m.ownU    = a_r.recRadius > 0.f ? a_r.recRadius : a_k.flameR0;
            m.growTan = m.kind == L::kKindBeam ? 0.f : a_k.flameTan;
            float reach = a_r.rtRange > 0.f ? a_r.rtRange : a_r.recRange;
            if (a_r.hasHit) {
                const float w[3] = { a_r.hitAt[0] - a_r.last[0], a_r.hitAt[1] - a_r.last[1], a_r.hitAt[2] - a_r.last[2] };
                const float s    = L::Dot(w, m.dir);
                if (s > 0.f && std::isfinite(s)) {
                    reach = s;
                    m.flags |= L::kFlagReachHit;
                }
            }
            m.reachU = (std::max)(0.f, reach);
            for (int c = 0; c < 3; ++c) m.b[c] = m.a[c] + m.dir[c] * m.reachU;
            m.exposureS = a_dt;
            m.sizeMult  = a_k.sizeBig;
        } else {
            m.shape = L::kShapeTube;
            std::memcpy(m.b, a_r.last, sizeof(m.b));
            if (a_new) {
                const float* o = a_r.coneOrigin;
                const float  dl[3] = { a_r.last[0] - o[0], a_r.last[1] - o[1], a_r.last[2] - o[2] };
                if (m.kind == L::kKindCone && L::Fin3(o) && (o[0] != 0.f || o[1] != 0.f || o[2] != 0.f) && L::Len(dl) <= a_r.tail.moved + 50.f)
                    std::memcpy(m.a, o, sizeof(m.a));
                else if (a_r.hasFacing && a_r.tail.moved > 0.f && std::isfinite(a_r.tail.moved))
                    for (int c = 0; c < 3; ++c) m.a[c] = a_r.last[c] - a_r.facing[c] * a_r.tail.moved;
                else
                    std::memcpy(m.a, a_r.last, sizeof(m.a));
            } else
                std::memcpy(m.a, a_r.prev, sizeof(m.a));
            const float d[3] = { m.b[0] - m.a[0], m.b[1] - m.a[1], m.b[2] - m.a[2] };
            const float Lseg = L::Len(d);
            if (Lseg > 0.5f && std::isfinite(Lseg))
                for (int c = 0; c < 3; ++c) m.dir[c] = d[c] / Lseg;
            else if (a_r.hasDir)
                std::memcpy(m.dir, a_r.dir, sizeof(m.dir));
            else if (a_r.hasFacing) {
                std::memcpy(m.dir, a_r.facing, sizeof(m.dir));
                m.flags |= L::kFlagDirFacing;
            }
            if (a_new && a_r.hasFacing) m.flags |= L::kFlagDirFacing;
            m.ownU   = m.kind == L::kKindCone ? L::ConeOwn(a_r.coneR0 > 0.f ? a_r.coneR0 : a_r.recRadius, a_r.tail.moved, a_r.coneTan, a_r.spreadDeg)
                                              : OwnOf(a_r, a_k);
            m.reachU = std::isfinite(Lseg) ? Lseg : 0.f;
            m.speedU = a_dt > 1e-5f ? m.reachU / a_dt : 0.f;
            if (!noAir && a_r.recSpeed > 0.f && L::Jump(m.reachU, a_r.recSpeed, a_dt, m.ownU * m.sizeMult)) {
                m.flags |= L::kFlagJump;
                noAir = true;
            }
        }
        BoundsOf(m);
        if (!MoverFinite(m)) {
            m.flags |= L::kFlagNotFinite;
            noAir = true;
        }
        if (!noAir && m.airU > 0.f && m.ownU > 0.f && a_dt > 0.f) m.flags |= L::kFlagAir;
        return m;
    }

    bool MakeGoneExt(const Rec& a_r, const Knobs& a_k, float a_dt, L::Mover& a_m) {
        if (!a_r.hasLastM || a_r.lastM.shape != L::kShapeTube || a_r.ui || a_r.stuck || !a_r.hasDir || !(a_r.lastStep > 0.f)) return false;
        a_m       = MoverBase(a_r, a_k, a_dt);
        a_m.flags |= L::kFlagGone | L::kFlagExtended;
        a_m.shape = L::kShapeTube;
        std::memcpy(a_m.a, a_r.last, sizeof(a_m.a));
        L::GoneEnd(a_r.last, a_r.dir, a_r.lastStep, a_r.hasHit, a_r.hitAt, a_m.b);
        std::memcpy(a_m.dir, a_r.dir, sizeof(a_m.dir));
        const float seg[3] = { a_m.b[0] - a_m.a[0], a_m.b[1] - a_m.a[1], a_m.b[2] - a_m.a[2] };
        a_m.reachU = L::Len(seg);
        a_m.speedU = a_dt > 1e-5f ? a_m.reachU / a_dt : 0.f;
        a_m.ownU   = a_m.kind == L::kKindCone ? L::ConeOwn(a_r.coneR0 > 0.f ? a_r.coneR0 : a_r.recRadius, a_r.tail.moved + a_r.lastStep, a_r.coneTan, a_r.spreadDeg)
                                              : a_r.lastM.ownU;
        bool noAir = (a_m.flags & (L::kFlagShock | L::kFlagClassNoAir)) != 0u;
        BoundsOf(a_m);
        if (!MoverFinite(a_m)) { a_m.flags |= L::kFlagNotFinite; noAir = true; }
        if (!noAir && a_m.airU > 0.f && a_m.ownU > 0.f) a_m.flags |= L::kFlagAir;
        return true;
    }

    void SpawnBlast(const Rec& a_r, const Knobs& a_k, const float a_at[3]) {
        if (!(a_r.explR > 0.f) || a_r.ui) return;
        if (!(a_k.blastSpeed > 0.f)) { ++g_win.blastsNoSpeed; return; }
        Blast b;
        b.m       = MoverBase(a_r, a_k, 0.f);
        b.m.kind  = L::kKindBlast;
        b.m.shape = L::kShapeBurst;
        b.m.flags = (b.m.flags & (L::kFlagShock | L::kFlagDragon | L::kFlagShooterActor | L::kFlagClassNoAir | L::kFlagShout | L::kFlagPush)) |
                    L::kFlagGone;
        b.m.airU  = a_k.u[L::kKindBlast] * ClassMult(a_k, a_r.cls, a_r.element) * (a_r.dragon ? a_k.dragon : 1.f);
        std::memcpy(b.m.a, a_at, sizeof(b.m.a));
        std::memcpy(b.m.b, a_at, sizeof(b.m.b));
        b.m.ownU     = a_r.explR;
        b.m.sizeMult = a_k.blastSize;
        b.m.reachU   = a_r.explR * a_k.blastSize;
        b.front      = 0.f;
        g_blasts.push_back(b);
        ++g_win.blastsMade;
    }

    void BuildMovers(float a_dt, const Knobs& a_k, bool a_log) {
        if (!(a_dt > 0.f) || !std::isfinite(a_dt)) return;

        for (size_t i = 0; i < g_obs.size(); ++i) {
            if (!g_first[i]) continue;
            auto it = g_tab.find(g_obs[i].h);
            if (it == g_tab.end()) continue;
            Rec&       r   = it->second;
            const bool nw  = r.firstFrame == g_frame;
            L::Mover   m   = MakeLive(r, a_k, a_dt, nw);
            r.lastM        = m;
            r.hasLastM     = true;
            g_movers.push_back(m);
        }

        for (const Rec& r : g_gone) {
            L::Mover m{};
            if (MakeGoneExt(r, a_k, a_dt, m)) {
                g_movers.push_back(m);
                ++g_win.goneExt;
            }

            if (r.explR > 0.f && !r.ui && r.blasted) ++g_win.blastRefused;
            if (BlastDue(r.explR, r.ui, r.blasted)) {
                const bool emitter = r.hasLastM && r.lastM.shape == L::kShapeStream;
                if (emitter) { ++g_win.emitterExpl; continue; }
                float at[3];
                if (r.hasLastM && r.lastM.shape == L::kShapeTube && r.hasDir) L::GoneEnd(r.last, r.dir, r.lastStep, r.hasHit, r.hitAt, at);
                else std::memcpy(at, r.last, sizeof(at));
                SpawnBlast(r, a_k, at);
            }
        }

        for (size_t i = 0; i < g_blasts.size();) {
            Blast& b = g_blasts[i];
            const float c = a_k.blastSpeed;
            if (!(c > 0.f)) { ++g_win.blastsNoSpeed; g_blasts.erase(g_blasts.begin() + static_cast<std::ptrdiff_t>(i)); continue; }
            L::Mover m   = b.m;
            m.dtS        = a_dt;
            m.catchS     = a_k.catchS;
            m.speedU     = c;
            m.frontU0    = b.front;
            m.frontU1    = (std::min)(m.reachU, b.front + c * a_dt);
            b.front      = m.frontU1;
            BoundsOf(m);
            bool noAir = (m.flags & (L::kFlagShock | L::kFlagClassNoAir)) != 0u;
            if (!MoverFinite(m)) { m.flags |= L::kFlagNotFinite; noAir = true; }
            if (!noAir && m.airU > 0.f && m.ownU > 0.f) m.flags |= L::kFlagAir;
            g_movers.push_back(m);
            if (!(b.front < b.m.reachU)) g_blasts.erase(g_blasts.begin() + static_cast<std::ptrdiff_t>(i));
            else ++i;
        }

        for (const Hit& h : g_hits) {
            ++g_win.hitsSeen;
            if (!h.proj) { ++g_win.hitsNoProj; continue; }
            const Rec* rec = nullptr;
            auto match = [&](const Rec& r) { return r.base == h.proj && (!h.cause || !r.shooterId || r.shooterId == h.cause); };
            for (const Rec& r : g_gone) if (match(r)) { rec = &r; break; }

            int   joinRank = -1, joinCands = 0;
            float joinDist = -1.f;
            if (!rec) {
                float tp[3]{};
                bool  haveTp = false;
                if (const auto* tr = h.target ? RE::TESForm::LookupByID<RE::TESObjectREFR>(h.target) : nullptr) {
                    const RE::NiPoint3 p = tr->GetPosition();
                    tp[0] = p.x; tp[1] = p.y; tp[2] = p.z;
                    haveTp = std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z);
                }
                int   bestRank = 9;
                float bestD    = 0.f;
                for (const auto& kv : g_tab) {
                    const Rec& r = kv.second;
                    if (!match(r) || !(r.stuck || r.lastFrame == g_frame)) continue;
                    ++joinCands;
                    const int   rank = r.stuck ? (r.stuckFrame + 1 >= g_frame ? 0 : 2) : 1;
                    const float d[3] = { r.last[0] - tp[0], r.last[1] - tp[1], r.last[2] - tp[2] };
                    const float dist = haveTp ? std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]) : 0.f;
                    if (rank < bestRank || (rank == bestRank && haveTp && std::isfinite(dist) && dist < bestD)) {
                        bestRank = rank;
                        bestD    = dist;
                        rec      = &r;
                    }
                }
                if (rec) {
                    joinRank = bestRank;
                    joinDist = haveTp ? bestD : -1.f;
                }
            }
            if (!rec) for (const Rec& r : g_goneRecent) if (match(r)) { rec = &r; break; }
            if (!rec) {
                ++g_win.hitsNoRec;
                if (a_log && g_noRecSaid.insert(h.proj).second)
                    logger::info("PJAIR HIT (no record): target {:08X} '{}' cause {:08X} source {:08X} projectile {:08X} - no projectile of that PROJ and shooter "
                                 "is listed now or was gone in the last two frames (said once per PROJ per window)",
                                 h.target, NameOfId(h.target), h.cause, h.source, h.proj);
                continue;
            }
            ++g_win.hitsJoined;
            const std::uint32_t lk = kLawKind[(rec->kind >= 0 && rec->kind < kKinds) ? rec->kind : 0];
            if (!(lk == L::kKindMissile || lk == L::kKindArrow) || !rec->hasLastM || rec->ui) { ++g_win.hitsNoSplashKind; continue; }
            if (rec->explR > 0.f) { ++g_win.splashIntoBlast; continue; }
            L::Mover m   = MoverBase(*rec, a_k, a_dt);
            m.kind       = L::kKindSplash;
            m.shape      = L::kShapeBurst;
            m.flags      = (m.flags & (L::kFlagShock | L::kFlagDragon | L::kFlagShooterActor | L::kFlagClassNoAir | L::kFlagShout | L::kFlagPush)) |
                           L::kFlagHitActor | L::kFlagGone;
            m.hitFormId  = h.target;
            m.airU       = a_k.u[L::kKindSplash] * ClassMult(a_k, rec->cls, rec->element) * (rec->dragon ? a_k.dragon : 1.f);
            m.ownU       = rec->lastM.ownU;
            m.sizeMult   = rec->lastM.sizeMult;
            m.reachU     = m.ownU * m.sizeMult;
            m.exposureS  = a_k.hitS;
            std::memcpy(m.dir, rec->hasDir ? rec->dir : rec->lastM.dir, sizeof(m.dir));

            if (rec->stuck)
                std::memcpy(m.a, rec->last, sizeof(m.a));
            else {
                float end[3];
                L::GoneEnd(rec->last, m.dir, rec->lastStep, rec->hasHit, rec->hitAt, end);
                const auto* ta = RE::TESForm::LookupByID<RE::Actor>(h.target);
                if (ta) {
                    const RE::NiPoint3 tp = ta->GetPosition();
                    const float q0[3] = { tp.x, tp.y, tp.z }, q1[3] = { tp.x, tp.y, tp.z + 128.f };
                    ClosestOnSeg(rec->last, end, q0, q1, m.a);
                } else
                    std::memcpy(m.a, end, sizeof(m.a));
            }
            std::memcpy(m.b, m.a, sizeof(m.b));
            BoundsOf(m);
            bool noAir = (m.flags & (L::kFlagShock | L::kFlagClassNoAir)) != 0u;
            if (!MoverFinite(m)) { m.flags |= L::kFlagNotFinite; noAir = true; }
            if (!noAir && m.airU > 0.f && m.ownU > 0.f) m.flags |= L::kFlagAir;
            g_movers.push_back(m);
            ++g_win.splashes;
            if (a_log)
                logger::info("PJWIND HIT {:08X} {} -> {:08X} '{}': splash at {:.1f} {:.1f} {:.1f}, own {:.1f} u x {:.1f} = {:.1f} u, {:.0f} u/s for {:.3f} s{} "
                             "(TESHitEvent joined: cause {:08X}, projectile {:08X} = its PROJ {:08X}{}){}",
                             rec->h, kLawKindName[lk], h.target, NameOfId(h.target), m.a[0], m.a[1], m.a[2], m.ownU, m.sizeMult, m.reachU, m.airU, m.exposureS,
                             (m.flags & L::kFlagAir) ? std::string() : fmt::format(" - NO air (class {}: shock / its class's dial 0 / not a number / 0)", kClassName[rec->cls < L::kClassCount ? rec->cls : 0]), h.cause, h.proj, rec->base,
                             rec->stuck ? ", stuck: at the arrow" : ", gone: on its last step nearest her axis",
                             joinRank >= 0 ? fmt::format(" | (B59-1) joined to the best of {} live / stuck record(s): {}{}", joinCands,
                                                         joinRank == 0 ? "stuck THIS frame (its hit)" : joinRank == 1 ? "flying this frame" : "stuck EARLIER (no newer one)",
                                                         joinDist >= 0.f ? fmt::format(", {:.0f} u from the target", joinDist) : std::string())
                                           : std::string());
        }
        g_hits.clear();

        if (const float hk = PpbShlong::OCumHairK(); hk > 0.f)
            for (L::Mover& m : g_movers) {
                if (!PpbShlong::IsOCumDrop(m.projFormId)) continue;
                m.flags |= L::kFlagHairOnly;
                m.airU *= hk;
                if (!(m.airU > 0.f) || !std::isfinite(m.airU)) { m.airU = 0.f; m.flags = (m.flags & ~L::kFlagAir) | L::kFlagClassNoAir; }
            }

        g_frameAir = 0;
        for (const L::Mover& m : g_movers) {
            ++g_win.mvShape[m.shape < 4 ? m.shape : 0];
            ++g_win.mvKind[m.kind < L::kKindCount ? m.kind : 0];
            if (m.flags & L::kFlagAir) {
                ++g_win.mvAir;
                ++g_frameAir;
            }
            if (m.flags & L::kFlagUi) ++g_win.noUi;
            else if (m.flags & L::kFlagShock) ++g_win.noShock;
            else if (m.flags & L::kFlagStuck) ++g_win.noStuck;
            else if (m.flags & L::kFlagJump) ++g_win.noJump;
            else if (m.flags & L::kFlagKindNoAir) ++g_win.noKind;
            else if (m.flags & L::kFlagNotFinite) ++g_win.noFinite;
            else if (m.flags & L::kFlagClassNoAir) ++g_win.noClass;
        }
    }

    void DrainHits() {
        const std::uint32_t w = g_ringW.load(std::memory_order_acquire);
        if (w - g_ringR > kRing) {
            g_win.hitsLost += (w - g_ringR) - kRing;
            g_ringR = w - kRing;
        }
        while (g_ringR != w) {
            HitSlot&            s    = g_ring[g_ringR % kRing];
            const std::uint32_t want = 2u * g_ringR + 2u;
            const std::uint32_t s1   = s.seq.load(std::memory_order_acquire);
            if (s1 != want) {
                if (static_cast<std::int32_t>(s1 - want) < 0) break;
                ++g_win.hitsLost;
                ++g_ringR;
                continue;
            }
            Hit h{ s.target.load(std::memory_order_relaxed), s.cause.load(std::memory_order_relaxed), s.source.load(std::memory_order_relaxed),
                   s.proj.load(std::memory_order_relaxed) };
            std::atomic_thread_fence(std::memory_order_acquire);
            if (s.seq.load(std::memory_order_relaxed) != want) {
                ++g_win.hitsLost;
                ++g_ringR;
                continue;
            }
            g_hits.push_back(h);
            ++g_ringR;
        }
    }

    void FlushPasses(bool a_all, bool a_log) {
        for (size_t i = 0; i < g_pass.size();) {
            Pass& p = g_pass[i];
            if (!a_all && p.lastFrame + 1 >= g_frame) {
                ++i;
                continue;
            }
            if (a_log) {
                std::string pieces;
                for (int k = 0; k < 32; ++k)
                    if (p.pieceMask & (1u << k)) pieces += fmt::format("{}{}", pieces.empty() ? "" : ",", k + 1);
                logger::info("PJWIND PASS {:08X} {} {} -> {:08X} '{}': her Havok tail link(s) {} pushed {} time(s), max dv {:.1f} u/s, catch k max {:.3f} (< 1), "
                             "nearest {:.1f} u from the air's axis / centre (own {:.1f} u, edge {:.1f} u, air {:.0f} u/s) | (B59-2) class {}",
                             p.id, kLawKindName[p.kind < L::kKindCount ? p.kind : 0], kElemName[p.element < 4 ? p.element : 0], p.npc, p.name, pieces,
                             p.pushes, p.dvMax, p.kMax, p.distMin, p.ownU, p.edgeU, p.airU, kClassName[p.cls < L::kClassCount ? p.cls : 0]);
            }
            g_pass.erase(g_pass.begin() + static_cast<std::ptrdiff_t>(i));
        }
    }
    std::string FlagsText(std::uint32_t a_f) {
        std::string s;
        constexpr const char* kN[19] = { "AIR", "NEW", "GONE", "STUCK", "UI", "JUMP", "EMITTER", "DIR_FACING", "EXTENDED", "DRAGON", "SHOCK", "HIT_ACTOR",
                                         "SHOOTER_ACTOR", "NOT_FINITE", "KIND_NO_AIR", "REACH_HIT", "CLASS_NO_AIR", "SHOUT", "PUSH" };
        for (int i = 0; i < 19; ++i)
            if (a_f & (1u << i)) s += fmt::format("{}{}", s.empty() ? "" : "|", kN[i]);
        return s.empty() ? std::string("-") : s;
    }
    std::string AirText(const L::Mover& a_m) {
        if (a_m.flags & L::kFlagAir)
            return fmt::format("a {} {:.0f} u/s, own {:.1f} u x {:.1f} = edge {:.1f} u{}", a_m.shape == L::kShapeStream ? "STREAM" : a_m.shape == L::kShapeTube ? "TUBE" : "BURST",
                               a_m.airU, a_m.ownU, a_m.sizeMult, a_m.ownU * a_m.sizeMult,
                               a_m.shape == L::kShapeStream ? fmt::format(", widening {:.3f} / u, reach {:.0f} u{}", a_m.growTan, a_m.reachU,
                                                                          (a_m.flags & L::kFlagReachHit) ? " (its impact point)" : " (its range)")
                                                            : std::string());
        const char* why = (a_m.flags & L::kFlagUi) ? "UI (Spell Wheel VR's HUD fingerprint)" : (a_m.flags & L::kFlagShock) ? "SHOCK (his: lightning makes no wind)"
                        : (a_m.flags & L::kFlagStuck) ? "STUCK" : (a_m.flags & L::kFlagJump) ? "JUMP (a teleport)" : (a_m.flags & L::kFlagKindNoAir) ? "its kind blows nothing"
                        : (a_m.flags & L::kFlagNotFinite) ? "a field not a number" : nullptr;
        if (!why && (a_m.flags & L::kFlagClassNoAir)) {
            const std::uint32_t c = a_m.airClass < L::kClassCount ? a_m.airClass : 0u;
            if (c == L::kClassUnknown) return std::string("NONE - its class UNKNOWN (its spell could not be read): no air, fail closed");
            return fmt::format("NONE - its class {} blows nothing (x {} 0 - his rule: fire, frost, push, damage - no wind from an 'effect' spell)", kClassName[c], ClassDialName(c));
        }
        return fmt::format("NONE - {}", why ? why : "its strength / size is 0");
    }

    std::string ResistName(std::uint32_t a_rv) {
        switch (a_rv) {
        case 39: return "DamageResist";
        case 40: return "PoisonResist";
        case 41: return "ResistFire";
        case 42: return "ResistShock";
        case 43: return "ResistFrost";
        case 44: return "ResistMagic";
        case 45: return "ResistDisease";
        case 0xFFFFFFFFu: return "no resist";
        default: return fmt::format("actor value {}", a_rv);
        }
    }
    std::string ClassText(const Rec& a_r) {
        const std::uint32_t c  = a_r.cls < L::kClassCount ? a_r.cls : 0u;
        const Knobs         k  = ReadKnobs();
        const float         cm = ClassMult(k, c, a_r.element);
        std::string why;
        switch (c) {
        case L::kClassPush:     why = fmt::format(" (Stagger effect {:08X}, not hidden in the UI)", a_r.pushEff); break;
        case L::kClassShout:    why = " (a voice power: the spell's type)"; break;
        case L::kClassHarm:     why = fmt::format(" (Detrimental effect {:08X}, resists {})", a_r.harmEff, ResistName(a_r.harmRv)); break;
        case L::kClassNoHarm:   why = " (no fire / frost / shock, no visible push, not a shout, no damaging effect)"; break;
        case L::kClassPhysical: why = " (an arrow / bolt: a body flying)"; break;
        case L::kClassNoSpell:  why = " (not an arrow and no spell: a visual effect)"; break;
        case L::kClassUnknown:  why = " (its spell could not be read: a fault, counted)"; break;
        default: break;
        }
        std::string facts;
        if (a_r.push) facts += fmt::format("{}push {:08X}", facts.empty() ? "" : ", ", a_r.pushEff);
        if (a_r.voice) facts += fmt::format("{}shout", facts.empty() ? "" : ", ");
        if (a_r.harm) facts += fmt::format("{}harm {:08X}", facts.empty() ? "" : ", ", a_r.harmEff);
        const std::string tail = facts.empty() ? std::string() : fmt::format(" [its spell also reads: {}]", facts);
        if (c == L::kClassShock) return fmt::format(" | (B59-2) class SHOCK - NO air (lightning makes no wind){}", tail);
        if (c == L::kClassUnknown) return fmt::format(" | (B59-2) class UNKNOWN{} - NO air (fail closed){}", why, tail);
        return fmt::format(" | (B59-2) class {}{} x {} {:g}{}{}", kClassName[c], why, ClassDialName(c), cm,
                           cm > 0.f ? std::string() : std::string(" - NO air (his rule: fire, frost, push, damage - an 'effect' spell makes no wind)"), tail);
    }

    bool Read(float a_dt, double& a_lockUs, bool a_log) {
        a_lockUs = 0.0;
        auto* m  = RE::Projectile::Manager::GetSingleton();
        if (!m) {
            ++g_win.nullMgr;
            if (!g_saidNull) {
                g_saidNull = true;
                logger::info("PJAIR: the engine's projectile manager reads null - nothing read in such a frame (said once; each one counted in the 10 s line)");
            }
            return false;
        }
        Probe pr{};
        bool  good = ProbeSeh(m, &pr);
        for (int i = 0; good && i < 3; ++i) good = pr.size[i] <= pr.cap[i] && (pr.size[i] == 0 || pr.data[i] != nullptr);
        if (!good) {
            ++g_win.layoutFaults;
            if (!g_saidLayout) {
                g_saidLayout = true;
                logger::warn("PJAIR LAYOUT FAULT: manager 0x{:X} - its three arrays do not read as CL lays them out (sizes {} / {} / {}, capacities {} / {} / {}) "
                             "- NOTHING is read in such a frame (said once; each one counted in the 10 s line `layout faults`)",
                             reinterpret_cast<std::uintptr_t>(m), pr.size[0], pr.size[1], pr.size[2], pr.cap[0], pr.cap[1], pr.cap[2]);
            }
            return false;
        }
        if (!g_saidRead) {
            g_saidRead = true;
            static REL::Relocation<RE::Projectile::Manager**> s_single{ RELOCATION_ID(514313, 400473) };
            const std::uintptr_t base = REL::Module::get().base(), mp = reinterpret_cast<std::uintptr_t>(m);
            auto off = [mp](const void* a_f) { return reinterpret_cast<std::uintptr_t>(a_f) - mp; };
            logger::info("PJAIR READ: manager 0x{:X} ({}), its pointer at image+0x{:X} (address library 514313), lock +0x{:X}, arrays unlimited +0x{:X} / limited "
                         "+0x{:X} / pending +0x{:X} (sizes {} / {} / {}, capacities {} / {} / {}) | lock words {} / {} | every spell, shout, breath and arrow in "
                         "flight is read each frame | (B58-3) the read sits BEFORE the Havok tail's frame: its movers (the spell air) are this frame's for the "
                         "tail's drive; nothing moves unless pjAirWind 1 (then her Havok TAIL; (B59-2) hair / capes / the Havok Converter's tails: through the v6 list - "
                         "every tenant's FrameInfo carries this frame's movers + the shares)",
                         mp, mp > base ? fmt::format("image+0x{:X}", mp - base) : std::string("not in the image"), s_single.address() - base,
                         off(&m->projectileLock), off(&m->unlimited), off(&m->limited), off(&m->pending), pr.size[0], pr.size[1], pr.size[2], pr.cap[0],
                         pr.cap[1], pr.cap[2], pr.lockOwner, pr.lockCount);
        }

        {
            const size_t want = static_cast<size_t>(pr.size[0]) + pr.size[1] + pr.size[2];
            if (g_buf.size() < want) g_buf.resize(want * 2u);
        }
        std::uint32_t sz[3]{}, total = 0;
        const int tries = CopyAll(g_buf, [&](std::uint32_t* a_dst, std::uint32_t a_cap, std::uint32_t& a_total) -> bool {
            bool       fit = false;
            const auto l0  = Clock::now();
            {
                RE::BSSpinLockGuard guard(m->projectileLock);
                const std::uint32_t na = m->unlimited.size(), nb = m->limited.size(), nc = m->pending.size();
                a_total = na + nb + nc;
                if (a_total <= a_cap) {
                    const RE::ProjectileHandle* pa = m->unlimited.data();
                    const RE::ProjectileHandle* pb = m->limited.data();
                    const RE::ProjectileHandle* pc = m->pending.data();
                    std::uint32_t k = 0;
                    for (std::uint32_t i = 0; i < na; ++i) a_dst[k++] = pa[i].native_handle();
                    for (std::uint32_t i = 0; i < nb; ++i) a_dst[k++] = pb[i].native_handle();
                    for (std::uint32_t i = 0; i < nc; ++i) a_dst[k++] = pc[i].native_handle();
                    sz[0] = na;
                    sz[1] = nb;
                    sz[2] = nc;
                    fit   = true;
                }
            }
            a_lockUs = (std::max)(a_lockUs, Us(l0, Clock::now()));
            return fit;
        }, total);
        g_win.regrow += static_cast<std::uint64_t>(tries - 1);

        g_obs.clear();
        g_fld.clear();
        g_nx.clear();
        g_sx.clear();
        g_isNew.clear();
        for (std::uint32_t i = 0; i < total; ++i) {
            const int arr = i < sz[0] ? 0 : (i < sz[0] + sz[1] ? 1 : 2);
            RE::NiPointer<RE::Projectile> p = Resolve<RE::Projectile>(g_buf[i]);
            const LetOnExit<RE::Projectile> let(p);
            if (!p) {
                ++g_win.unresolved;
                continue;
            }
            Fields f{};
            if (!ReadFieldsSeh(p.get(), &f)) {
                ++g_win.fieldFaults;
                continue;
            }
            if (!(f.flags & kInited) || (f.flags & kDestroyed)) {
                ++g_win.skipped;
                if (arr == 2 && !(f.flags & kInited) && f.baseId) {
                    ++g_pendingSeen[f.baseId];
                    if (g_pendingSaid.insert(f.baseId).second)
                        logger::info("PJAIR PENDING {:08X} '{}' kind {}: listed in `pending` and not inited - skipped, no air (TA3's 7 per frame; said once per "
                                     "PROJ per session)", f.baseId, EdidOf(f.base, f.baseId), kKindName[(f.kind >= 0 && f.kind < kKinds) ? f.kind : 0]);
                }
                continue;
            }
            Obs o;
            o.h    = g_buf[i];
            o.ptr  = reinterpret_cast<std::uintptr_t>(p.get());
            o.base = f.baseId;
            o.kind = f.kind;
            o.arr  = arr;
            for (int k = 0; k < 3; ++k) o.pos[k] = f.pos[k];
            o.radius = f.coneR >= 0.f ? f.coneR : f.radius;

            const auto tit   = g_tab.find(o.h);
            const bool isNew = tit == g_tab.end() || tit->second.ptr != o.ptr || tit->second.base != o.base;
            NewX       nx{};
            ShooterX   sx{};
            if (isNew) {
                if (!ReadNewSeh(p.get(), &nx)) {
                    ++g_win.newFaults;
                    nx.fault = true;
                }
                sx = ShooterOf(f.shooterH);
            }
            g_obs.push_back(o);
            g_fld.push_back(f);
            g_nx.push_back(nx);
            g_sx.push_back(sx);
            g_isNew.push_back(isNew ? 1 : 0);
        }
        g_win.live = total;
        for (int k = 0; k < 3; ++k) g_win.liveArr[k] = sz[k];

        g_goneRecent.swap(g_gone);
        g_gone.clear();
        g_new.clear();
        Step(g_tab, g_obs, g_frame, a_dt, g_gone, g_new, g_first);
        int alive = 0;
        for (size_t i = 0; i < g_obs.size(); ++i) {
            if (!g_first[i]) continue;
            ++alive;
            Rec&          r = g_tab[g_obs[i].h];
            const Fields& f = g_fld[i];
            r.tail.shooterH = f.shooterH;
            r.tail.moved    = f.distMoved;
            r.tail.nImp     = f.nImp;
            if (f.nImp > 0) {
                r.tail.hitH     = f.hitH;
                r.tail.hitLayer = f.hitLayer;
                std::memcpy(r.tail.hitNode, f.hitNode, sizeof r.tail.hitNode);
            }

            if (r.firstFrame == g_frame && g_isNew[i]) {
                const NewX&     nx = g_nx[i];
                const ShooterX& sx = g_sx[i];
                r.element      = nx.element;
                r.spellId      = nx.spellId;
                r.shooterId    = sx.id;
                r.shooterActor = sx.actor;
                r.dragon       = sx.dragon;
                r.recRadius    = std::isfinite(f.radius) ? (std::max)(0.f, f.radius) : 0.f;
                r.recSpeed     = std::isfinite(f.speed) ? (std::max)(0.f, f.speed) : 0.f;
                r.recRange     = std::isfinite(f.range) ? (std::max)(0.f, f.range) : 0.f;
                r.spreadDeg    = std::isfinite(f.spread) ? f.spread : 0.f;
                const float hx = 0.5f * (static_cast<float>(f.bMax[0]) - static_cast<float>(f.bMin[0]));
                const float hz = 0.5f * (static_cast<float>(f.bMax[2]) - static_cast<float>(f.bMin[2]));
                r.drawnU       = (std::max)(0.f, 0.5f * (hx + hz));

                if (f.rtExplId && f.rtExplR > 0.f) { r.explId = f.rtExplId; r.explR = f.rtExplR; }
                else if (nx.effExplId && nx.effExplR > 0.f) { r.explId = nx.effExplId; r.explR = nx.effExplR; }
                else if (f.explId && f.recExplR > 0.f) { r.explId = f.explId; r.explR = f.recExplR; }
                r.arrSeen = r.arr;

                r.hasSpell   = nx.hasSpell;
                r.push       = nx.push;
                r.voice      = nx.voice;
                r.harm       = nx.harm;
                r.classFault = nx.fault;
                r.pushEff    = nx.pushEff;
                r.harmEff    = nx.harmEff;
                r.harmRv     = nx.harmRv;
                r.cls        = L::ClassOf(nx.element, nx.push, nx.voice, nx.harm, r.kind == 7, nx.hasSpell, nx.fault);
                ++g_win.newClass[r.cls < L::kClassCount ? r.cls : 0];
            }
            if (f.rtExplId && f.rtExplR > 0.f && !r.explId) { r.explId = f.rtExplId; r.explR = f.rtExplR; }
            float fc[3];
            L::FacingDir(f.ax, f.az, fc);
            r.hasFacing = std::isfinite(f.ax) && std::isfinite(f.az) && L::Fin3(fc);
            if (r.hasFacing) std::memcpy(r.facing, fc, sizeof(fc));
            std::memcpy(r.vel, f.vel, sizeof(r.vel));
            std::memcpy(r.linVel, f.linVel, sizeof(r.linVel));
            r.coneTan = f.coneTan;
            r.coneR0  = f.coneR0;
            std::memcpy(r.coneOrigin, f.coneOrigin, sizeof(r.coneOrigin));
            r.rtRange = std::isfinite(f.rtRange) ? f.rtRange : 0.f;
            r.scale   = f.scale;
            if (f.nImp > 0 && L::Fin3(f.hitAt)) {
                std::memcpy(r.hitAt, f.hitAt, sizeof(r.hitAt));
                r.hasHit = true;
            }

            if (r.firstFrame == g_frame) {
                if (r.hasFacing) { std::memcpy(r.dir, r.facing, sizeof(r.dir)); r.hasDir = true; }
                r.lastStep = std::isfinite(f.distMoved) ? (std::max)(0.f, f.distMoved) : 0.f;
            } else {
                const float d[3] = { r.last[0] - r.prev[0], r.last[1] - r.prev[1], r.last[2] - r.prev[2] };
                const float Ls   = L::Len(d);
                r.lastStep       = std::isfinite(Ls) ? Ls : 0.f;
                if (Ls > 0.5f && std::isfinite(Ls)) {
                    for (int c = 0; c < 3; ++c) r.dir[c] = d[c] / Ls;
                    r.hasDir = true;
                }
            }

            r.ui = L::UiFingerprint(r.shooterActor, r.kind == 7, r.recRadius, f.distMoved);

            if (r.arrSeen == 0 && r.arr == 1 && !r.stuck) {
                r.stuck      = true;
                r.stuckFrame = g_frame;
                ++g_win.stuckN;

                const bool arrowKind = r.kind == 7;
                const bool blastNow  = StuckBlastDue(r.explR, r.ui, r.blasted, arrowKind);
                if (r.explR > 0.f && !r.ui && !arrowKind) ++g_win.stuckNoBlast;
                if (a_log)
                    logger::info("PJAIR STUCK {:08X} {} PROJ {:08X} at {:.1f} {:.1f} {:.1f} after {} frame(s) (unlimited -> limited): it carries no air from now{}",
                                 r.h, kKindName[(r.kind >= 0 && r.kind < kKinds) ? r.kind : 0], r.base, r.last[0], r.last[1], r.last[2], r.frames,
                                 blastNow ? fmt::format(" - its explosion {:08X} (r {:g} u) goes off here as a blast (its ONE blast: none at its GONE)", r.explId, r.explR)
                                 : (r.explR > 0.f && !r.ui && !arrowKind)
                                     ? fmt::format(" - a {} with an explosion {:08X} (r {:g} u): its blast waits for its GONE (a rune goes off when triggered, "
                                                   "not when it lands - B59-2)", kKindName[(r.kind >= 0 && r.kind < kKinds) ? r.kind : 0], r.explId, r.explR)
                                     : std::string());
                if (blastNow) {
                    SpawnBlast(r, ReadKnobs(), r.last);
                    r.blasted = true;
                }
            }
            r.arrSeen = r.arr;
        }
        g_win.mostAlive = (std::max)(g_win.mostAlive, alive);
        g_win.nNew += g_new.size();
        g_win.nGone += g_gone.size();
        for (const std::uint32_t h : g_new)
            if (const auto it = g_tab.find(h); it != g_tab.end()) ++g_win.newKind[(it->second.kind >= 0 && it->second.kind < kKinds) ? it->second.kind : 0];

        RigWorld::HostedCentres(g_centres);
        g_win.hostedMax = (std::max)(g_win.hostedMax, static_cast<int>(g_centres.size()));
        g_near.clear();
        if (!g_centres.empty())
            for (size_t i = 0; i < g_obs.size(); ++i) {
                if (!g_first[i]) continue;
                const auto it = g_tab.find(g_obs[i].h);
                if (it == g_tab.end()) continue;
                float      best = 0.f;
                RE::FormID who  = 0;
                for (const auto& c : g_centres) {
                    const float cp[3] = { c.second.x, c.second.y, c.second.z };
                    const float d     = SegPointDist(it->second.prev, it->second.last, cp);
                    if (!who || d < best) {
                        best = d;
                        who  = c.first;
                    }
                }
                g_near[g_obs[i].h] = { who, best };
                g_win.nearest.push_back(best);
            }
        return true;
    }

    void Lines(bool a_log) {
        for (size_t i = 0; i < g_obs.size(); ++i) {
            if (!g_first[i] || !g_obs[i].base || g_formSaid.count(g_obs[i].base)) continue;
            g_formSaid.insert(g_obs[i].base);
            const Fields& f = g_fld[i];
            logger::info("PJAIR FORM {:08X} '{}' kind {} | speed {:g} u/s gravity {:g} radius {:g} range {:g} life {:g} s relaunch {:g} s force {:g} spread {:g} "
                         "explosion {} | first shooter {}",
                         f.baseId, EdidOf(f.base, f.baseId), kKindName[(f.kind >= 0 && f.kind < kKinds) ? f.kind : 0], f.speed, f.gravity, f.radius, f.range,
                         f.life, f.relaunch, f.force, f.spread, f.explId ? fmt::format("{:08X}", f.explId) : std::string("none"), RefText(f.shooterH));
        }

        for (size_t i = 0; i < g_obs.size(); ++i) {
            if (!g_first[i]) continue;
            const auto it = g_tab.find(g_obs[i].h);
            if (it == g_tab.end() || !it->second.ui || !g_uiSaid.insert(it->second.base).second) continue;
            const Fields& f = g_fld[i];
            logger::info("PJAIR UI {:08X} PROJ {:08X} '{}' shooter {} - FLAGGED UI: Spell Wheel VR's HUD fingerprint (the shooter is not an actor, arrow kind, "
                         "record radius 0, the engine moved it 0 u) - listed and published WITH the flag, it carries NO air (said once per PROJ per session; "
                         "each frame counted in the 10 s line)", g_obs[i].h, f.baseId, EdidOf(f.base, f.baseId), RefText(f.shooterH));
        }
        if (!a_log) return;
        for (const Rec& r : g_gone) {
            const Tail& t = r.tail;
            std::string ext = "none (not a moving tube / no direction)";
            if (r.hasLastM && r.lastM.shape == L::kShapeTube && r.hasDir && !r.ui && !r.stuck) {
                float e[3];
                L::GoneEnd(r.last, r.dir, r.lastStep, r.hasHit, r.hitAt, e);
                ext = fmt::format("{:.1f} {:.1f} {:.1f} ({:.1f} u, {})", e[0], e[1], e[2], r.lastStep, r.hasHit ? "its impact point or + one step" : "+ one step");
            }
            logger::info("PJAIR GONE {:08X} {} age {:.2f} s, {} frame(s), moved {:.0f} u (path {:.0f} u), max step {:.1f} u/frame, radius {:.2f} -> {:.2f} | hit {} | "
                         "last listed {}{} | (B58-3) last at {:.1f} {:.1f} {:.1f}, impact point {} | the unseen step extended to {} | explosion {}",
                         r.h, kKindName[(r.kind >= 0 && r.kind < kKinds) ? r.kind : 0], r.ageS, r.frames, t.moved, r.path, r.maxSeg, r.r0, r.r1,
                         t.nImp > 0 ? fmt::format("{} node '{}' layer {}{}", RefText(t.hitH), t.hitNode, t.hitLayer, t.nImp > 1 ? " (+ more)" : "")
                                    : std::string("none seen"),
                         kArrName[(r.arr >= 0 && r.arr < 3) ? r.arr : 0], r.arr == 1 ? " (limited = stuck)" : "", r.last[0], r.last[1], r.last[2],
                         r.hasHit ? fmt::format("{:.1f} {:.1f} {:.1f}", r.hitAt[0], r.hitAt[1], r.hitAt[2]) : std::string("none read"), ext,
                         r.explR > 0.f ? fmt::format("{:08X} r {:g} u -> a blast out to {:.0f} u{}", r.explId, r.explR, r.explR * ReadKnobs().blastSize,
                                                     (r.hasLastM && r.lastM.shape == L::kShapeStream) ? " - NOT made: an emitter does not end in its explosion" : "")
                                       : std::string("none"));
        }
        for (size_t i = 0; i < g_obs.size(); ++i) {
            if (!g_first[i]) continue;
            const std::uint32_t h = g_obs[i].h;
            if (std::find(g_new.begin(), g_new.end(), h) == g_new.end()) continue;
            const Fields& f   = g_fld[i];
            const float   v   = std::sqrt(f.vel[0] * f.vel[0] + f.vel[1] * f.vel[1] + f.vel[2] * f.vel[2]);
            const float   inv = v > 1e-6f ? 1.f / v : 0.f;
            const auto    it  = g_tab.find(h);
            std::string   air = "-";
            if (it != g_tab.end()) {
                const Rec& r = it->second;
                air = fmt::format("facing {:.3f} {:.3f} {:.3f} | element {} | shooter {:08X}{}{} | own size {:.1f} u (record {:g}, drawn {:.1f}{}) | explosion {} | "
                                  "flags {} | air: {}",
                                  r.facing[0], r.facing[1], r.facing[2], kElemName[r.element < 4 ? r.element : 0], r.shooterId, r.shooterActor ? " (an actor)" : " (NOT an actor)",
                                  r.dragon ? " DRAGON" : "", r.hasLastM ? r.lastM.ownU : 0.f, r.recRadius, r.drawnU,
                                  (std::isfinite(r.scale) && r.scale > 0.1f && r.scale < 10.f && r.scale != 1.f) ? fmt::format(", x scale {:.2f}", r.scale) : std::string(),
                                  r.explR > 0.f ? fmt::format("{:08X} r {:g} u", r.explId, r.explR) : std::string("none"),
                                  r.hasLastM ? FlagsText(r.lastM.flags) : std::string("-"), r.hasLastM ? AirText(r.lastM) : std::string("-"));
                air += ClassText(r);
            }
            logger::info("PJAIR NEW {:08X} {} PROJ {:08X} '{}' shooter {} | speed {:g} / {:.0f} u/s gravity {:g} radius {:g}{} life {:g} relaunch {:g} force {:g} | "
                         "in {} | body {} 3D {} col {} layer {} | at {:.1f} {:.1f} {:.1f} dir {:.3f} {:.3f} {:.3f} | nearest {} | (B58-3) {}",
                         h, kKindName[(f.kind >= 0 && f.kind < kKinds) ? f.kind : 0], f.baseId, EdidOf(f.base, f.baseId), RefText(f.shooterH), f.speed, v,
                         f.gravity, f.radius,
                         f.coneR >= 0.f ? fmt::format(" (cone sphere {:.2f}, at its birth {:.2f}, tangent {:.4f} vs tan(spread {:g}) {:.4f})", f.coneR, f.coneR0,
                                                      f.coneTan, f.spread, std::tan(f.spread * 0.0174532925f))
                         : f.flameExp >= 0.f ? fmt::format(" (flame timer {:.3f} s, cone angle {:.3f})", f.flameExp, f.flameAngle) : std::string(),
                         f.life, f.relaunch, f.force, kArrName[g_obs[i].arr], f.phantom ? "y" : "n", f.has3D ? "y" : "n", f.hasCol ? "y" : "n", f.layer,
                         f.pos[0], f.pos[1], f.pos[2], f.vel[0] * inv, f.vel[1] * inv, f.vel[2] * inv, NearText(h), air);
        }

        for (size_t i = 0; i < g_obs.size(); ++i) {
            if (!g_first[i]) continue;
            auto it = g_tab.find(g_obs[i].h);
            if (it == g_tab.end()) continue;
            Rec& r = it->second;
            if (!r.hasLastM || r.ui) continue;
            if (r.lastM.shape == L::kShapeTube && r.frames >= 3 && !r.midSaid) {
                r.midSaid = true;
                const float d[3] = { r.last[0] - r.prev[0], r.last[1] - r.prev[1], r.last[2] - r.prev[2] };
                const float ang  = r.hasFacing ? L::AngleDeg(r.facing, d) : -1.f;
                if (ang >= 0.f) {
                    ++g_win.aimMovN;
                    g_win.aimMovSum += ang;
                    g_win.aimMovMax = (std::max)(g_win.aimMovMax, ang);
                }

                const bool falls = r.kind == 7 || r.kind == 2;
                logger::info("PJAIR MID {:08X} {}: engine velocity {:.1f} {:.1f} {:.1f} ({:.0f}) | linearVelocity {:.1f} {:.1f} {:.1f} ({:.0f}) | measured {:.0f} u/s dir "
                             "{:.3f} {:.3f} {:.3f} | facing {:.3f} {:.3f} {:.3f} = {:.1f} deg off its flight (SP1 check: < 5 on every missile{}){}",
                             r.h, kKindName[(r.kind >= 0 && r.kind < kKinds) ? r.kind : 0], r.vel[0], r.vel[1], r.vel[2], L::Len(r.vel), r.linVel[0],
                             r.linVel[1], r.linVel[2], L::Len(r.linVel), r.lastStep / (std::max)(1e-5f, r.lastM.dtS), r.dir[0], r.dir[1], r.dir[2], r.facing[0],
                             r.facing[1], r.facing[2], ang,
                             falls ? fmt::format("; this is {} - GRAVITY curves its flight below its launch facing, so ~8 deg here is EXPECTED (his b58 arrows: "
                                                 "7.7-7.9), not a fault: after its first frame its air follows the measured flight, the facing is used on its NEW "
                                                 "frame only", r.kind == 7 ? "an ARROW" : "a LOBBED projectile")
                                   : std::string(),
                             r.kind == 5 ? fmt::format(" | cone own {:.1f} u (birth {:.1f} + moved {:.0f} x tangent {:.4f})",
                                                       r.lastM.ownU, r.coneR0, r.tail.moved, r.coneTan) : std::string());
            }
            if (r.lastM.shape == L::kShapeStream && r.hasHit && !r.aimSaid && r.hasFacing) {
                r.aimSaid = true;
                const float d[3] = { r.hitAt[0] - r.last[0], r.hitAt[1] - r.last[1], r.hitAt[2] - r.last[2] };
                const float ang  = L::AngleDeg(r.facing, d);
                if (ang >= 0.f) {
                    ++g_win.aimEmN;
                    g_win.aimEmSum += ang;
                    g_win.aimEmMax = (std::max)(g_win.aimEmMax, ang);
                }
                const float vl = L::Len(r.vel);
                logger::info("PJAIR AIM {:08X} {} (an EMITTER): its facing {:.3f} {:.3f} {:.3f} vs its impact point {:.0f} u away = {:.1f} deg{} | the air's reach {:.0f} u",
                             r.h, kKindName[(r.kind >= 0 && r.kind < kKinds) ? r.kind : 0], r.facing[0], r.facing[1], r.facing[2], L::Len(d), ang,
                             (vl > 0.5f && vl < 1.5f) ? fmt::format(" | the beam's unit velocity vs its facing {:.1f} deg", L::AngleDeg(r.facing, r.vel)) : std::string(),
                             r.lastM.reachU);
            }
        }
        for (const auto& c : g_centres) {
            auto* a = RE::TESForm::LookupByID<RE::Actor>(c.first);
            if (!a) continue;
            const auto* x = a->extraList.GetByType<RE::ExtraAttachedArrows3D>();
            Arrows      ar{};
            if (x && !ReadArrowsSeh(x, &ar)) {
                ++g_win.arrowFaults;
                continue;
            }
            const std::pair<int, int> now{ ar.n, ar.col };
            const auto it = g_arrowsSaid.find(c.first);
            if (it == g_arrowsSaid.end() ? (ar.n == 0 && ar.col == 0) : it->second == now) continue;
            g_arrowsSaid[c.first] = now;
            const char* nm = a->GetName();
            logger::info("PJAIR ARROWS {:08X} '{}': {} attached ({} with a collision object; {} slot(s))", c.first, nm ? nm : "", ar.n, ar.col, ar.slots);
        }
    }

    void WindowLine(int a_lvl, bool a_loud) {
        Win&        w  = g_win;
        std::string nr = w.hostedMax <= 0 ? std::string("none hosted")
                         : w.nearest.empty() ? std::string("no projectile while one was hosted")
                                             : fmt::format("min {:.1f} / p50 {:.1f} u ({} sample(s))", *std::min_element(w.nearest.begin(), w.nearest.end()),
                                                           Pct(w.nearest, 0.5), w.nearest.size());
        std::string byKind;
        for (std::uint32_t k = 1; k < L::kKindCount; ++k)
            if (w.pushKind[k]) byKind += fmt::format("{}{} {}", byKind.empty() ? "" : ", ", kLawKindName[k], w.pushKind[k]);

        const std::string b59 = fmt::format(
            " | (B59) classes new: fire {}, frost {}, shock {}, push {}, shout {}, harm {}, no harm {}, physical {}, no spell {}, unknown {} | class "
            "no-air movers {} | second blast refused {} (a non-arrow STUCK with an explosion, its blast kept for its GONE: {}) | v6 publish: tenant calls "
            "{} (host on {} / off {} / late {}), movers {} (with air {}), shares hair {:.2f} / cloth {:.2f} / tail {:.2f} (pjAirWind {})",
            w.newClass[L::kClassFire], w.newClass[L::kClassFrost], w.newClass[L::kClassShock], w.newClass[L::kClassPush], w.newClass[L::kClassShout],
            w.newClass[L::kClassHarm], w.newClass[L::kClassNoHarm], w.newClass[L::kClassPhysical], w.newClass[L::kClassNoSpell],
            w.newClass[L::kClassUnknown], w.noClass, w.blastRefused, w.stuckNoBlast, w.pubCalls, w.pubOn, w.pubOff, w.pubLate, w.pubMovers, w.pubAir,
            HairShare(), CapeShare(), TailShare(), WindKnob() ? 1 : 0);
        const std::string line = fmt::format("PJAIR (10 s): pjAir {} | live now {} (unlimited {}, limited {}, pending {}) | new {} / gone {} | new by kind: missile {}, arrow {}, flame {}, "
                     "cone {}, beam {}, lobber {}, barrier {}, other {} | most alive at once {} | nearest to a hosted NPC {} | read us avg {:.1f} / max {:.1f} (lock "
                     "us max {:.1f}) over {} frame(s) | handles not resolved {} | layout faults {} | regrow {} | skipped (not inited / destroyed) {} | field "
                     "faults {} | last releases deferred {} (PPB's was the last: released on the main thread){}{} | (B58-3) pjAirWind {} | movers {} (tube {}, "
                     "stream {}, burst {}; with air {}) by kind: missile {}, arrow {}, flame {}, cone {}, beam {}, blast {}, splash {} | no air: UI {}, shock {}, "
                     "stuck {}, JUMP {}, kind {}, not a number {} | GONE steps extended {} | blasts made {}{}{} | stuck {} | NEW-field faults {} | aim (facing): "
                     "moving {} | emitters {} | hits seen {}: no projectile {}, joined {} -> splashes {} (into a blast {}, not a bolt / arrow {}), no record {}, "
                     "LOST (ring wrap) {} | tail pushes {}{} | movers us avg {:.1f} / max {:.1f}{}",
                     a_lvl, w.live, w.liveArr[0], w.liveArr[1], w.liveArr[2], w.nNew, w.nGone, w.newKind[1], w.newKind[7], w.newKind[4], w.newKind[5],
                     w.newKind[3], w.newKind[2], w.newKind[6], w.newKind[0], w.mostAlive, nr, w.frames ? w.usSum / w.frames : 0.0, w.usMax, w.lockMax,
                     w.frames, w.unresolved, w.layoutFaults, w.regrow, w.skipped, w.fieldFaults, g_lastDeferred,
                     w.nullMgr ? fmt::format(" | manager null in {} frame(s)", w.nullMgr) : std::string(),
                     w.arrowFaults ? fmt::format(" | arrow faults {}", w.arrowFaults) : std::string(), WindKnob() ? 1 : 0,
                     w.mvShape[1] + w.mvShape[2] + w.mvShape[3] + w.mvShape[0], w.mvShape[1], w.mvShape[2], w.mvShape[3], w.mvAir, w.mvKind[1], w.mvKind[2],
                     w.mvKind[3], w.mvKind[4], w.mvKind[5], w.mvKind[8], w.mvKind[9], w.noUi, w.noShock, w.noStuck, w.noJump, w.noKind, w.noFinite, w.goneExt,
                     w.blastsMade, w.blastsNoSpeed ? fmt::format(" (not made / dropped: pjAirBlastSpeedU 0 - {})", w.blastsNoSpeed) : std::string(),
                     w.emitterExpl ? fmt::format(" | emitters gone with an explosion (no blast) {}", w.emitterExpl) : std::string(), w.stuckN, w.newFaults,
                     w.aimMovN ? fmt::format("{} vs its flight: max {:.1f} / mean {:.1f} deg", w.aimMovN, w.aimMovMax, w.aimMovSum / w.aimMovN) : std::string("none"),
                     w.aimEmN ? fmt::format("{} vs its impact: max {:.1f} / mean {:.1f} deg", w.aimEmN, w.aimEmMax, w.aimEmSum / w.aimEmN) : std::string("none"),
                     w.hitsSeen, w.hitsNoProj, w.hitsJoined, w.splashes, w.splashIntoBlast, w.hitsNoSplashKind, w.hitsNoRec, w.hitsLost, w.pushes,
                     w.pushes ? fmt::format(" (max dv {:.1f} u/s, catch k max {:.3f} < 1; by kind: {})", w.pushDvMax, w.pushKMax, byKind) : std::string(),
                     w.frames ? w.mvUsSum / w.frames : 0.0, w.mvUsMax, b59);
        if (a_loud) logger::info("{}", line);
        else logger::debug("{}", line);
        const std::uint32_t live = w.live, a0 = w.liveArr[0], a1 = w.liveArr[1], a2 = w.liveArr[2];
        w = Win{};
        g_lastDeferred = 0;
        g_noRecSaid.clear();
        w.live       = live;
        w.liveArr[0] = a0;
        w.liveArr[1] = a1;
        w.liveArr[2] = a2;
    }
}  // namespace

    void OnFrame(float a_dt) {
        g_movers.clear();
        g_frameAir = 0;
        const bool wind = WindKnob();

        const int  lvl  = (std::min)(1, (std::max)(ObjectHold::PjAirLevel(), wind || PpbShlong::OCumHere() ? 1 : 0));
        if (wind != g_windWas) {
            g_windWas = wind;
            if (wind) {
                const Knobs k = ReadKnobs();
                g_windSaid    = true;
                logger::info("PJWIND: pjAirWind 1 - her Havok TAIL feels the spell air (the dynamic drive, htDrive 1, right before its velocity write; x pjAirTail "
                             "{:.2f}) | air per kind (u/s): missile {:g}, arrow {:g}, flame {:g}, cone {:g}, blast {:g}, splash {:g} | (B59-2) THE CLASSES: fire "
                             "x{:g}, frost x{:g}, SHOCK none, push x{:g} (pjAirPush), shout x{:g} (pjAirVoice), other harm x{:g} (pjAirOther), no harm / no spell "
                             "x{:g} (pjAirNoHarm), an arrow x1 (x its fire / frost) | dragon x{:g} | the air's size: x{:g} (spells / shouts / breath), x{:g} "
                             "(arrows), blast x{:g} (own size from {}) | flame at the hand {:g} u widening {:.3f} / u | blast front {:g} u/s | catch {:g} s, "
                             "outward {:g}, splash dose {:g} s | the breast: NONE (his \"no other body part\") | (B59-2) hair / capes / the Havok Converter's "
                             "tails: through the v6 list (FrameInfo, PpbRigWorldAPI.h v6) - shares hair {:.2f} (pjAirHair), cloth {:.2f} (pjAirCape), tail {:.2f} "
                             "(pjAirTail); the Havok Converter applies them once it reads v6",
                             k.tail, k.u[L::kKindMissile], k.u[L::kKindArrow], k.u[L::kKindFlame], k.u[L::kKindCone], k.u[L::kKindBlast], k.u[L::kKindSplash],
                             k.fire, k.frost, k.push, k.voice, k.other, k.noHarm, k.dragon, k.sizeBig, k.sizeSmall, k.blastSize,
                             k.drawn ? "the drawn model (pjAirSizeFrom 1)" : "the collision radius (pjAirSizeFrom 0)", k.flameR0, k.flameTan, k.blastSpeed,
                             k.catchS, k.radial, k.hitS, k.hair, k.cape, k.tail);
            } else if (g_windSaid)
                logger::info("PJWIND: pjAirWind 0 - no rig feels the spell air (the reader {})", lvl ? "still reads: pjAir >= 1" : "is off");
        }
        if (lvl == 0) {
            if (g_on) {
                g_on = false;
                g_hitArmed.store(false, std::memory_order_relaxed);
                g_tab.clear();
                g_arrowsSaid.clear();
                g_win = Win{};
                g_lastDeferred = 0;
                g_blasts.clear();
                g_goneRecent.clear();
                g_gone.clear();
                g_hits.clear();
                g_pass.clear();
            }
            return;
        }
        if (!g_on) {
            g_on  = true;
            g_win = Win{};
            g_ringR = g_ringW.load(std::memory_order_acquire);
            g_hitArmed.store(true, std::memory_order_relaxed);
        }

        {
            const Knobs k = ReadKnobs();
            const float now[7] = { k.push, k.voice, k.other, k.noHarm, k.hair, k.cape, k.tail };
            bool        moved  = false;
            for (int i = 0; i < 7; ++i) moved = moved || now[i] != g_dialSaid[i];
            if (moved) {
                logger::info("PJWIND CLASS: the class dials now - push x{:g} (pjAirPush), shout x{:g} (pjAirVoice), other harm x{:g} (pjAirOther), no harm / "
                             "no spell x{:g} (pjAirNoHarm) | fire x{:g}, frost x{:g}, SHOCK none, an arrow x1 | the shares: hair {:g} (pjAirHair), cloth {:g} "
                             "(pjAirCape), tail {:g} (pjAirTail) - published while pjAirWind is 1 (now {}) | was: push {:g}, shout {:g}, other {:g}, no harm {:g}, "
                             "hair {:g}, cloth {:g}, tail {:g} (-1 = first said) | his rule B (11-20) = push 1, other harm 1, shout 0, no harm 0 (\"fire and cold only, and "
                             "anything that would be normal push\" + damage; \"no, those are 'effect' spell\")",
                             k.push, k.voice, k.other, k.noHarm, k.fire, k.frost, k.hair, k.cape, k.tail, wind ? 1 : 0, g_dialSaid[0], g_dialSaid[1],
                             g_dialSaid[2], g_dialSaid[3], g_dialSaid[4], g_dialSaid[5], g_dialSaid[6]);
                for (int i = 0; i < 7; ++i) g_dialSaid[i] = now[i];
            }
        }
        ++g_frame;
        const bool log = ObjectHold::PjAirLogOn();
        FlushPasses(false, log);
        if (a_dt > 0.f && std::isfinite(a_dt)) g_win.s += a_dt;
        const auto t0 = Clock::now();
        double     lockUs = 0.0;
        const bool read = Read(a_dt, lockUs, log);
        if (read) {
            const double us = Us(t0, Clock::now());
            ++g_win.frames;
            g_win.usSum += us;
            g_win.usMax   = (std::max)(g_win.usMax, us);
            g_win.lockMax = (std::max)(g_win.lockMax, lockUs);

            const auto m0 = Clock::now();
            DrainHits();
            BuildMovers(a_dt, ReadKnobs(), log);
            const double mus = Us(m0, Clock::now());
            g_win.mvUsSum += mus;
            g_win.mvUsMax = (std::max)(g_win.mvUsMax, mus);
            Lines(log);
        }
        if (g_win.s >= 10.0) {
            FlushPasses(true, log);
            WindowLine(lvl, ObjectHold::PjAirLevel() >= 1);
        }
    }

    void ClearOnLoad() {
        g_tab.clear();
        g_arrowsSaid.clear();
        g_near.clear();

        g_movers.clear();
        g_blasts.clear();
        g_gone.clear();
        g_goneRecent.clear();
        g_hits.clear();
        g_pass.clear();
        g_frameAir = 0;
        g_ringR = g_ringW.load(std::memory_order_acquire);
    }

    void InstallHitSink() {
        if (g_hitSinkInstalled) return;
        if (auto* holder = RE::ScriptEventSourceHolder::GetSingleton()) {
            holder->AddEventSink<RE::TESHitEvent>(&g_hitSink);
            g_hitSinkInstalled = true;
            logger::info("PJAIR: TESHitEvent sink registered (B58-3: the hit splash - integer-only, four FormIDs into a lock-free ring of {}; armed only while "
                         "the projectile reader runs; a wrap is counted, never silent)", kRing);
        }
    }

    const PpbAirLaw::Mover* Movers(std::uint32_t& a_n) {
        a_n = static_cast<std::uint32_t>(g_movers.size());
        return a_n ? g_movers.data() : nullptr;
    }

    float TailShare() {
        if (!g_on || !WindKnob()) return 0.f;
        return Pos(ObjectHold::g_tune.pjAirTail, 0.6f);
    }

    float HairShare() {
        if (!g_on || !WindKnob()) return 0.f;
        return Pos(ObjectHold::g_tune.pjAirHair, 0.6f);
    }
    float CapeShare() {
        if (!g_on || !WindKnob()) return 0.f;
        return Pos(ObjectHold::g_tune.pjAirCape, 0.6f);
    }
    std::uint32_t AirFlags() {
        return ((g_on && WindKnob()) ? 1u : 0u) | (ObjectHold::PjAirLogOn() ? 2u : 0u);
    }
    void NotePublish(bool a_hostOn, bool a_late, std::uint32_t a_movers) {
        ++g_win.pubCalls;
        if (a_late) ++g_win.pubLate;
        else if (a_hostOn) ++g_win.pubOn;
        else ++g_win.pubOff;
        g_win.pubMovers += a_movers;
        g_win.pubAir += g_frameAir;
    }

    void NotePush(std::uint32_t a_i, std::uint32_t a_npc, const char* a_name, int a_piece, float a_dv, float a_dist, float a_k) {
        if (a_i >= g_movers.size()) return;
        const L::Mover& m = g_movers[a_i];
        ++g_win.pushes;
        ++g_win.pushKind[m.kind < L::kKindCount ? m.kind : 0];
        if (std::isfinite(a_dv)) g_win.pushDvMax = (std::max)(g_win.pushDvMax, a_dv);
        if (std::isfinite(a_k)) g_win.pushKMax = (std::max)(g_win.pushKMax, a_k);
        Pass* p = nullptr;
        for (auto& q : g_pass)
            if (q.id == m.id && q.kind == m.kind && q.npc == a_npc) { p = &q; break; }
        if (!p) {
            g_pass.push_back(Pass{});
            p          = &g_pass.back();
            p->id      = m.id;
            p->kind    = m.kind;
            p->npc     = a_npc;
            p->element = m.element;
            p->cls     = m.airClass;
            p->name    = a_name ? a_name : "";
        }
        ++p->pushes;
        if (a_piece >= 0 && a_piece < 32) p->pieceMask |= 1u << a_piece;
        p->dvMax     = (std::max)(p->dvMax, a_dv);
        p->distMin   = (std::min)(p->distMin, a_dist);
        p->kMax      = (std::max)(p->kMax, a_k);
        p->airU      = m.airU;
        p->ownU      = m.ownU;
        p->edgeU     = m.shape == L::kShapeBurst ? m.reachU : m.ownU * m.sizeMult;
        p->lastFrame = g_frame;
    }
}
