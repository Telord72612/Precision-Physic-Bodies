// PpbRigWorldAPI.h - contract with physics plugins: living in an NPC's Private Collider World
#pragma once

#include <algorithm>   // (since v6) std::min / std::max - sec. 2b's law
#include <cmath>       // (since v6) sec. 2b's law
#include <cstddef>
#include <cstdint>

namespace PPBRW {

    constexpr std::uint32_t kVersion = 9;   // this file: put it in TenantDesc::headerVersion. THE VERSION RULE: §1.
                                            // A PPB that answers 2 is PPB.dll 502298b6 (draft 0.2, 16 slots): too old - call nothing but slot 00

    struct Message {
        enum : std::uint32_t { kGetRigWorldInterface = 0x50505257 };   // 'PPRW'
        void* (*GetApiFunction)(unsigned int revision) = nullptr;
    };

    // ── 2. COORDINATES ─────────────────────────────────────────────────────────────────────────
    //   Havok metres. local = game units × kUnitsToMetres − World::originM. Every position a tenant gives a hosted body,
    //   and every position it reads from one, is LOCAL. Rotations are the game's.
    constexpr float kUnitsToMetres = 0.0142875f;   // = 1 / 69.9915, the engine's Havok scale
    inline void ToLocalM(const float gameU[3], const float originM[3], float outM[3]) {
        for (int k = 0; k < 3; ++k) outM[k] = gameU[k] * kUnitsToMetres - originM[k];
    }
    inline void ToGameU(const float localM[3], const float originM[3], float outU[3]) {
        for (int k = 0; k < 3; ++k) outU[k] = (localM[k] + originM[k]) / kUnitsToMetres;
    }

    namespace Air {

    enum : std::uint32_t {
        kKindOther = 0, kKindMissile = 1, kKindArrow = 2, kKindFlame = 3, kKindCone = 4, kKindBeam = 5, kKindLobber = 6, kKindBarrier = 7,
        kKindBlast = 8,    // an explosion's radial blast (B58-3: his "fireball got an explosion at the end ... 2.5 time it's size")
        kKindSplash = 9,   // the hit splash: a bolt / arrow that STOPPED in an actor (TESHitEvent joined)
        kKindCount = 10
    };
    // its SHAPE this frame
    enum : std::uint32_t {
        kShapeNone = 0,
        kShapeTube = 1,     // a moving body swept a -> b this frame (bolts, arrows, the Force / breath wave, a moving flame puff)
        kShapeStream = 2,   // an EMITTER's cone from a along dir, reachU long, its own size growing by growTan per u (Flames, a breath emitter)
        kShapeBurst = 3     // a sphere at a: a blast's expanding front (frontU0 -> frontU1) or a splash's one dose (exposureS)
    };
    // FLAGS (published with every mover: nothing is filtered - a mover without kFlagAir carries no air and says why). APPEND-ONLY
    enum : std::uint32_t {
        kFlagAir          = 1u << 0,    // it carries air this frame
        kFlagNew          = 1u << 1,    // first frame (its segment starts at the launch point, from the engine's distanceMoved)
        kFlagGone         = 1u << 2,    // its last segment (the unseen frame: the GONE extension) / a blast or splash it caused
        kFlagStuck        = 1u << 3,    // an arrow that stopped (unlimited -> limited): no air
        kFlagUi           = 1u << 4,    // Spell Wheel VR's HUD fingerprint (shooter not an actor, arrow kind, record radius 0, engine moved 0): no air
        kFlagJump         = 1u << 5,    // a segment longer than it could fly in one frame (2 x record speed x dt + its reach): no air
        kFlagEmitter      = 1u << 6,    // one long-lived flame / beam at the hand (VR Flames / Sparks): a stream
        kFlagDirFacing    = 1u << 7,    // its direction came from the ref's facing (data.angle)
        kFlagExtended     = 1u << 8,    // a GONE extension (last + one step, or to its impact point)
        kFlagDragon       = 1u << 9,    // the shooter's race carries ActorTypeDragon
        kFlagShock        = 1u << 10,
        kFlagHitActor     = 1u << 11,   // a splash: the actor it hit is hitFormId
        kFlagShooterActor = 1u << 12,   // the shooter is an Actor
        kFlagNotFinite    = 1u << 13,   // a field was not a number: no air this frame
        kFlagKindNoAir    = 1u << 14,   // a kind that blows nothing (lobber in flight, barrier, other, a beam that is not fire / frost)
        kFlagReachHit     = 1u << 15,   // a stream's reach ends at its impact point (else its range)
        // ── (2026-11-20, B59-2 - the v6 contract) appended ──
        kFlagClassNoAir   = 1u << 16,   // its CLASS blows nothing (airClass: his "fire and cold only, and ... normal push" - PPB's class multiplier 0)
        kFlagShout        = 1u << 17,   // its spell is a SHOUT (a voice power: the engine's spell type)
        kFlagPush         = 1u << 18    // its spell carries a visible PUSH (an effect of the engine's Stagger archetype, not hidden in the UI)
    };
    enum : std::uint32_t { kElemNone = 0, kElemFire = 1, kElemFrost = 2, kElemShock = 3 };
    // (2026-11-20, B59-2 - the v6 contract) its CLASS: why its strength is what it is (PPB's multiplier per class; 0 = kFlagClassNoAir). APPEND-ONLY
    enum : std::uint32_t {
        kClassUnknown  = 0,   // its spell could not be read (a fault, counted): no air (fail closed)
        kClassFire     = 1,   // fire                                             x pjAirFire
        kClassFrost    = 2,   // frost                                            x pjAirFrost
        kClassShock    = 3,
        kClassPush     = 4,   // a push (Unrelenting Force, Dismay, Dragonrend, a "Stagger Push" spell)   x pjAirPush
        kClassShout    = 5,   // any other shout (Kyne's Peace, Disarm, Marked for Death ...)              x pjAirVoice
        kClassHarm     = 6,   // another damaging spell (magic, poison, earth, holy ... damage)            x pjAirOther
        kClassNoHarm   = 7,   // a spell that harms nothing (calm, fear, frenzy, paralyze, heal, light ...) x pjAirNoHarm
        kClassPhysical = 8,   // an ARROW / crossbow bolt: a body flying through the air (x pjAirFire / pjAirFrost if it carries one)
        kClassNoSpell  = 9,   // a projectile with no spell that is not an arrow (a visual effect)         x pjAirNoHarm
        kClassCount    = 10
    };

    struct Mover {
        std::uint32_t id;               // its projectile's handle value (a blast / splash: the projectile that caused it)
        std::uint32_t kind;             // kKind*
        std::uint32_t shape;            // kShape*
        std::uint32_t flags;            // kFlag*
        std::uint32_t projFormId;       // its PROJ base
        std::uint32_t shooterFormId;    // 0 = none / not resolved
        std::uint32_t hitFormId;        // a splash: the actor hit; else 0
        std::uint32_t element;          // kElem*
        std::uint32_t explosionFormId;  // a blast: its explosion record
        std::uint32_t airClass;         // kClass* ((2026-11-20, B59-2 - the v6 contract) was reserved0)
        float a[3];          // TUBE: its centre at the frame's start; STREAM: the source; BURST: the centre
        float b[3];          // TUBE: its centre now (the swept segment a -> b); STREAM: the reach's end; BURST: = a
        float dir[3];        // unit: TUBE travel, STREAM aim; BURST: an extra push direction (a splash: its travel; a blast: 0 0 0)
        float ownU;          // its OWN size (u): TUBE its radius now; STREAM at the source; BURST the explosion's / projectile's own radius
        float growTan;       // STREAM: its own size grows by this per u along dir (TUBE / BURST: 0)
        float sizeMult;      // the air reaches ownU x this (big 1.5 / small 2 / blast 2.5 - his numbers): full inside ownU, a fade to 0 at the edge
        float reachU;        // TUBE: |b - a|; STREAM: the length along dir; BURST: the full radius (ownU x sizeMult)
        float frontU0;       // BURST blast: the expanding front's radius at the frame's start ...
        float frontU1;       // ... and now (a splash: 0 / 0 - it uses exposureS)
        float airU;          // the air's speed (u/s): PPB's kind x class x dragon knobs (0 = none)
        float radialFrac;    // the outward share of the air (TUBE / STREAM; a BURST is radial by nature)
        float exposureS;     // STREAM: per frame (= dtS); BURST splash: its one dose; TUBE / blast: 0 = from the geometry
        float catchS;        // how fast a piece catches the air (s; smaller = harder)
        float dtS;           // the frame time it was made with
        float speedU;        // TUBE: |b - a| / dtS (measured); BURST blast: the front's speed
        float bc[3];         // a bounding sphere of every point the air reaches this frame (outside it - beyond the piece's own radius - the law gives 0)
        float bR;
        float ageS;          // since its projectile was first seen
        float movedU;        // the engine's distanceMoved
        float recSpeedU;     // its record's speed
        float recRadiusU;    // its record's collision radius
        float reserved1;
    };
    static_assert(sizeof(Mover) == 160, "the Mover is 160 bytes: 10 x 4-byte words + 30 floats");
    static_assert(offsetof(Mover, airClass) == 36 && offsetof(Mover, a) == 40 && offsetof(Mover, bc) == 124 && offsetof(Mover, bR) == 136 &&
                      offsetof(Mover, reserved1) == 156,
                  "the Mover's layout");

    inline bool  Fin(float a_x) { return std::isfinite(a_x); }
    inline bool  Fin3(const float a_v[3]) { return std::isfinite(a_v[0]) && std::isfinite(a_v[1]) && std::isfinite(a_v[2]); }
    inline float Dot(const float a_a[3], const float a_b[3]) { return a_a[0] * a_b[0] + a_a[1] * a_b[1] + a_a[2] * a_b[2]; }
    inline float Len(const float a_v[3]) { return std::sqrt(Dot(a_v, a_v)); }
    // 1 inside the core (the attack's own size), a smoothstep to 0 at the edge (own size x the multiplier); 0 beyond. edge <= core = a hard edge
    inline float Fade(float a_d, float a_core, float a_edge) {
        if (!(a_d < a_edge)) return 0.f;
        if (a_d <= a_core || !(a_edge > a_core)) return 1.f;
        const float x = 1.f - (a_d - a_core) / (a_edge - a_core);
        return x * x * (3.f - 2.f * x);
    }
    // a unit vector of a + s x b; false = too short to point anywhere
    inline bool UnitOf(const float a_a[3], const float a_b[3], float a_s, float a_out[3]) {
        for (int c = 0; c < 3; ++c) a_out[c] = a_a[c] + a_s * a_b[c];
        const float n = Len(a_out);
        if (!(n > 1e-6f) || !Fin(n)) return false;
        for (int c = 0; c < 3; ++c) a_out[c] /= n;
        return true;
    }

    // THE GEOMETRY: at p (a piece of radius pr), this mover's fade (0..1), this frame's exposure (s), the air's unit direction and the distance
    // used (the piece's surface to the air's axis / centre, u). false = no air here this frame
    inline bool AirAt(const Mover& a_m, const float a_p[3], float a_pr, float& a_fade, float& a_expo, float a_u[3], float& a_dist) {
        a_fade = a_expo = a_dist = 0.f;
        const float pr = (a_pr > 0.f && Fin(a_pr)) ? a_pr : 0.f;
        if (a_m.shape == kShapeTube) {
            float d[3] = { a_m.b[0] - a_m.a[0], a_m.b[1] - a_m.a[1], a_m.b[2] - a_m.a[2] };
            const float L = Len(d);
            if (L > 1e-3f) for (float& x : d) x /= L;
            else for (int c = 0; c < 3; ++c) d[c] = a_m.dir[c];
            const float w[3] = { a_p[0] - a_m.a[0], a_p[1] - a_m.a[1], a_p[2] - a_m.a[2] };
            const float s0   = Dot(w, d);
            const float q[3] = { w[0] - s0 * d[0], w[1] - s0 * d[1], w[2] - s0 * d[2] };
            const float rho  = Len(q);
            const float re   = (std::max)(0.f, rho - pr);
            const float edge = a_m.ownU * a_m.sizeMult;
            if (!(re < edge)) return false;
            a_fade = Fade(re, a_m.ownU, edge);
            if (!(a_fade > 0.f)) return false;
            const float h = std::sqrt((std::max)(0.f, edge * edge - re * re));
            if (L > 1e-3f) {   // the part of THIS frame's path within reach of the piece / its speed (= L / dtS)
                const float lo = (std::max)(s0 - h, 0.f), hi = (std::min)(s0 + h, L);
                a_expo = hi > lo ? (hi - lo) / L * a_m.dtS : 0.f;
            } else {           // it did not move this frame: the whole frame where it sits
                const float e[3] = { a_p[0] - a_m.b[0], a_p[1] - a_m.b[1], a_p[2] - a_m.b[2] };
                a_expo = (Len(e) - pr) < edge ? a_m.dtS : 0.f;
            }
            if (!(a_expo > 0.f)) return false;
            float rh[3] = { 0.f, 0.f, 0.f };
            if (rho > 1e-4f) for (int c = 0; c < 3; ++c) rh[c] = q[c] / rho;
            if (!UnitOf(d, rh, a_m.radialFrac, a_u)) return false;
            a_dist = re;
            return true;
        }
        if (a_m.shape == kShapeStream) {
            const float w[3] = { a_p[0] - a_m.a[0], a_p[1] - a_m.a[1], a_p[2] - a_m.a[2] };
            const float s    = Dot(w, a_m.dir);
            if (s < -pr) return false;   // behind the source (the hand / the mouth)
            const float reach = (std::max)(0.f, a_m.reachU);
            const float sc    = s < 0.f ? 0.f : (s > reach ? reach : s);
            const float own   = a_m.ownU + sc * (std::max)(0.f, a_m.growTan);
            const float edge  = own * a_m.sizeMult;
            const float q[3]  = { w[0] - s * a_m.dir[0], w[1] - s * a_m.dir[1], w[2] - s * a_m.dir[2] };
            const float rho   = Len(q);
            const float past  = s > reach ? s - reach : 0.f;   // beyond its impact point / its range: a round end cap
            const float re    = (std::max)(0.f, std::sqrt(rho * rho + past * past) - pr);
            a_fade = Fade(re, own, edge);
            if (!(a_fade > 0.f)) return false;
            a_expo = a_m.exposureS;
            if (!(a_expo > 0.f)) return false;
            float rh[3] = { 0.f, 0.f, 0.f };
            if (rho > 1e-4f) for (int c = 0; c < 3; ++c) rh[c] = q[c] / rho;
            if (!UnitOf(a_m.dir, rh, a_m.radialFrac, a_u)) return false;
            a_dist = re;
            return true;
        }
        if (a_m.shape == kShapeBurst) {
            const float w[3] = { a_p[0] - a_m.a[0], a_p[1] - a_m.a[1], a_p[2] - a_m.a[2] };
            const float d    = Len(w);
            const float re   = (std::max)(0.f, d - pr);
            a_fade = Fade(re, a_m.ownU, a_m.reachU);
            if (!(a_fade > 0.f)) return false;
            if (a_m.exposureS > 0.f)
                a_expo = a_m.exposureS;   // a splash: its one dose, this frame
            else {                        // a blast: the part of this frame during which the expanding front has passed the piece
                const float c = a_m.speedU;
                if (!(c > 0.f) || !(a_m.frontU1 > re)) return false;
                a_expo = a_m.frontU0 >= re ? (a_m.frontU1 - a_m.frontU0) / c : (a_m.frontU1 - re) / c;
            }
            if (!(a_expo > 0.f)) return false;
            float rh[3] = { 0.f, 0.f, 1.f };   // a piece at the very centre: up
            if (d > 1e-4f) for (int c = 0; c < 3; ++c) rh[c] = w[c] / d;
            if (!UnitOf(rh, a_m.dir, 1.f, a_u) && !UnitOf(rh, a_m.dir, 0.f, a_u)) return false;   // away from the centre (+ a splash's travel)
            a_dist = re;
            return true;
        }
        return false;
    }

    // THE LAW. A piece at p (u) moving at v (u/s), radius pr (u), the rig's share (>= 0: pjAirTail for PPB's tail; the Havok Converter: the
    // FrameInfo share of the piece's class) -> a_out = the velocity change (u/s). Answers the catch k (0 = no air): k = 1 - exp(-share x exposure /
    // catchS) < 1, so the piece moves TOWARD the air's speed along the air and never past it (k only ever reaches 1.0 by float rounding, which
    // lands exactly ON the air's speed)
    inline float AirDv(const Mover& a_m, const float a_p[3], const float a_v[3], float a_pr, float a_share, float a_out[3], float* a_dist = nullptr) {
        a_out[0] = a_out[1] = a_out[2] = 0.f;
        if (!(a_m.flags & kFlagAir) || !(a_m.airU > 0.f) || !(a_share > 0.f) || !(a_m.catchS > 0.f)) return 0.f;
        if (!Fin3(a_p) || !Fin3(a_v) || !Fin(a_share) || !Fin(a_m.airU)) return 0.f;
        float fade = 0.f, expo = 0.f, u[3]{}, dist = 0.f;
        if (!AirAt(a_m, a_p, a_pr, fade, expo, u, dist)) return 0.f;
        const double x = static_cast<double>(a_share) * expo / a_m.catchS;
        if (!(x > 0.0) || !std::isfinite(x)) return 0.f;
        const float k   = static_cast<float>(-std::expm1(-x));   // 1 - e^-x, exact for small x
        const float A   = a_m.airU * fade;
        const float gap = A - Dot(a_v, u);                       // how far below the air's speed along the air
        if (!(k > 0.f) || !(gap > 0.f) || !Fin(k) || !Fin(gap)) return 0.f;
        for (int c = 0; c < 3; ++c) a_out[c] = k * gap * u[c];
        if (!Fin3(a_out)) {
            a_out[0] = a_out[1] = a_out[2] = 0.f;
            return 0.f;
        }
        if (a_dist) *a_dist = dist;
        return k;
    }

    // ── the classification rules (pure: PPB's AirMovers.cpp calls them; PPB's unit seam tests them; published so both logs speak alike) ──
    // Spell Wheel VR's HUD pieces (TA3, 11-12: 101 of 125 "projectiles"): shooter not an actor AND arrow kind AND record radius 0 AND the engine
    // moved it 0 u. FLAGGED, never filtered: published with kFlagUi and no air
    inline bool UiFingerprint(bool a_shooterIsActor, bool a_isArrowKind, float a_recRadius, float a_engineMoved) {
        return !a_shooterIsActor && a_isArrowKind && a_recRadius == 0.f && a_engineMoved == 0.f;
    }
    // JUMP: a segment longer than it could fly in one frame (2 x its record speed x dt + its reach) - a teleport (the HUD pieces' ~470-u jumps)
    inline bool Jump(float a_segU, float a_recSpeed, float a_dt, float a_reachU) {
        return Fin(a_segU) && a_segU > 2.f * (std::max)(0.f, a_recSpeed) * (std::max)(0.f, a_dt) + (std::max)(0.f, a_reachU);
    }
    // (2026-11-20, B59-2 - the v6 contract) THE CLASS, decided ONCE at the projectile's first frame from engine record fields only (PPB): its element
    // (the costliest effect resisting fire / frost / shock, else carrying MagicDamageFire / Frost / Shock), a visible PUSH (an effect of the Stagger
    // archetype not flagged HideInUI - UF, Dismay's "Push Effect", Dragonrend, Turn Undead's push; the Impact perk's rider is HideInUI), a SHOUT (the
    // spell's type is a voice power), a HARM (a Detrimental effect of a value-changing archetype: ValueModifier / DualValueModifier /
    // PeakValueModifier / Absorb), an ARROW kind, a spell at all, a read fault. The order is the rule: arrow > fault > no spell > shock > fire > frost
    // > push > shout > harm
    inline std::uint32_t ClassOf(std::uint32_t a_elem, bool a_push, bool a_voice, bool a_harm, bool a_arrowKind, bool a_hasSpell, bool a_readFault) {
        if (a_arrowKind) return kClassPhysical;   // a body flying through the air, whatever rides on it (fire / frost only multiply it)
        if (a_readFault) return kClassUnknown;    // fail closed (counted)
        if (!a_hasSpell) return kClassNoSpell;
        if (a_elem == kElemShock) return kClassShock;
        if (a_elem == kElemFire) return kClassFire;
        if (a_elem == kElemFrost) return kClassFrost;
        if (a_push) return kClassPush;
        if (a_voice) return kClassShout;
        if (a_harm) return kClassHarm;
        return kClassNoHarm;
    }
    // THE FACING (a ref's data.angle -> its forward unit vector): column 1 of CommonLibVR's NiMatrix3::EulerAnglesToAxesZXY(x, y, z) (the engine's
    // own ref-rotation builder, src/RE/N/NiMatrix3.cpp:78-97): (sin z cos x, cos z cos x, -sin x) - z = heading (0 = +Y, clockwise; CL
    // TESObjectREFR::GetHeadingAngle = atan2(dx, dy) - angle.z), x = pitch (+ = down). Checked in the game by the PJAIR AIM receipt
    inline void FacingDir(float a_ax, float a_az, float a_out[3]) {
        const float cx = std::cos(a_ax);
        a_out[0] = std::sin(a_az) * cx;
        a_out[1] = std::cos(a_az) * cx;
        a_out[2] = -std::sin(a_ax);
    }
    // a CONE's own size now (the Force wave, Fire Breath): its birth radius + the way it has come x the cone's tangent (the engine's
    // coneAngleTangent when it reads > 0, else tan of its record's spread in degrees) - TA3: its collision sphere's own radius reads 0 in flight
    inline float ConeOwn(float a_birthR, float a_moved, float a_tanField, float a_spreadDeg) {
        const float t = (a_tanField > 0.f && Fin(a_tanField)) ? a_tanField : std::tan((std::max)(0.f, a_spreadDeg) * 0.0174532925f);
        return (std::max)(0.f, a_birthR) + (std::max)(0.f, a_moved) * (Fin(t) ? t : 0.f);
    }
    // the GONE extension's end: a projectile is gone before PPB sees its last frame (TA3: 5 of 5 firebolts) - its last segment is extended by
    // one more step along its travel; to its impact point instead when one was read and it lies ahead within two steps
    inline void GoneEnd(const float a_last[3], const float a_dir[3], float a_step, bool a_hasHit, const float a_hit[3], float a_out[3]) {
        if (a_hasHit && Fin3(a_hit)) {
            const float w[3] = { a_hit[0] - a_last[0], a_hit[1] - a_last[1], a_hit[2] - a_last[2] };
            const float s    = Dot(w, a_dir);
            if (s > 0.f && s <= 2.f * a_step + 1.f) {
                for (int c = 0; c < 3; ++c) a_out[c] = a_hit[c];
                return;
            }
        }
        for (int c = 0; c < 3; ++c) a_out[c] = a_last[c] + a_dir[c] * a_step;
    }
    // the angle between two unit-ish vectors, degrees (a receipt)
    inline float AngleDeg(const float a_a[3], const float a_b[3]) {
        const float na = Len(a_a), nb = Len(a_b);
        if (!(na > 1e-6f) || !(nb > 1e-6f)) return -1.f;
        float c = Dot(a_a, a_b) / (na * nb);
        c = c > 1.f ? 1.f : (c < -1.f ? -1.f : c);
        return std::acos(c) * 57.2957795f;
    }
    }   // namespace Air

    // ── 3. HER WORLD ───────────────────────────────────────────────────────────────────────────
    enum WorldState : std::uint32_t {
        kWorldNone     = 0,   // there is none for her → build / keep the rig in the GAME's world (`why` says why)
        kWorldBuilding = 1,   // PPB will build it (queued, or waiting for her World Colliders) → keep the game's world for now
        kWorldReady    = 2,   // it exists and her five core stand-ins stood in it at least once (a LATCH for this
                              // generation, L2) → a rig may be built in it, inside the window. `standIns` says what
                              // stands now — see the field for what is fresh in a world that is not stepped
    };
    enum Why : std::uint32_t {              // later versions append values: read a value you do not know as "no world for her now"
        kWhyOk          = 0,
        kWhyHostOff     = 1,   // PPB's master knob (rigWorld 0)
        kWhyUnavailable = 2,   // private worlds cannot run on this install (needs Engine Fixes' Havok memory system; an image check)
        kWhyNotCovered  = 3,   // PPB does not cover her (the player, a mannequin, not a PPB skeleton, no 3D, no physics world; a child unless a PPB switch admits children)
        kWhyNoCore      = 4,   // her core World Collider TEMPLATES are not ready (yet: made, sized, posed - PPB's stage 2a), or its
                               // stand-ins could not be made
        kWhyRefused     = 5,   // her world failed earlier (it could not be made, or it was abandoned) — not tried again until
                               // the next game load, or until PPB's host is switched off and on again (rigWorld 0 -> 1)
        kWhyNoLease     = 6,   // you hold no lease on her (RequestWorld)
        kWhyQueued      = 7,   // building: her turn has not come (worlds are built nearest to the player's head first, a
                               // number per frame that PPB sets — 1 as compiled; do not build on the number)
        kWhyGameLoad    = 8,   // (notices only) a game is being loaded: every rig world is destroyed and EVERY lease ended (§6)
    };

    enum StandInKind : std::uint32_t {      // World::standIns: bit (1 << kind) for each kind of which at least one body stands
        kStandInCoreHead      = 0,    // her HEAD World Collider: layer 56 part 19, her ragdoll group (PpbWorldColliderAPI.h
                                      // kPartHead). 1 body
        kStandInCoreUpperBody = 1,    // her UPPER BODY World Collider: layer 56 part 20, her group (kPartUpperBody). 1 body, + her NECK
                                      // World Collider when she carries one (part 20; 22 once a rig read its region - PpbWorldColliderAPI.h
                                      // sec. 3b)
        kStandInCoreTorso     = 2,    // her TORSO + HIPS World Collider: layer 56 part 21, her group (kPartTorso). 3 bodies (+ up to 2: her hip rows a PPB switch names, part 17 while tagged)
        kStandInLegSet        = 3,    // PPB's fitted leg World Collider ("leg set"): layer 56 part 28, her group (kPartLegSet).
                                      // 4 bodies, only while PPB's leg set exists for her in the game's world (a PPB switch)
        kStandInBreast        = 4,    // her BREAST World Collider: layer 56 part 25 — PPB decides its pairs (L3). Up to 2
                                      // bodies, only on a wearer of PPB's Havok breast. PPB switch rigWorldBreast
        kStandInNeck          = 5,    // a copy of her REAL ragdoll NECK body, its own word (biped layer, her group, her neck
                                      // part: ⚠ 0 as measured — a rule "part > 0 = her body" misses it). PPB switch
                                      // rigWorldArms. Its pose, and when it is absent: HER LIMB COPIES below
        kStandInArms          = 6,    // copies of her REAL ragdoll UPPER ARM, FOREARM and HAND bodies, both sides (up to 6
                                      // bodies), their own words (as measured: left 5 / 6 / 7, right 11 / 12 / 13). PPB
                                      // switch rigWorldArms. Their pose, and when they are absent: HER LIMB COPIES below
        kStandInPlayerHand    = 7,    // HIGGS's hand bodies, their own words (layer 56 parts 3 / 5)
        kStandInPlayerBox     = 8,    // PPB's finger boxes / wand / head box, their own words
        kStandInPlayerWeapon  = 9,    // HIGGS's weapon bodies, their own words
        kStandInHeldObject    = 10,   // what a HIGGS hand holds, its own word (its world layer)
        kStandInFloor         = 11,   // a flat slab under her, word kFloorWord: ONE keyframed box, its top at or under her
                                      // ground height while she stands on the ground. Where its top is in every state, that
                                      // PPB may PUT it at another height in ONE frame without moving anything of yours, and
                                      // what a piece of yours inside it does: THE FLOOR SLAB below. It is driven only in a
                                      // frame her world steps. Flat: no stairs, no slope, no furniture. PPB switch rigWorldFloor
        kStandInTenantMirror  = 12,   // a tenant's own GAME-world body copied in (slot 15), the tenant's word kept
        // ── since v3 ──
        kStandInRagdollHead   = 13,   // a copy of her REAL ragdoll HEAD body, its own word (biped layer, her group, her head
                                      // part: 1 as measured), beside her neck. ⚠ PPB's A/B switch (rigWorldHead), NOT the head
                                      // a rig rests on: her head in a rig world is her core head (kind 0, part 19) — a rig that
                                      // needs her head rests on THAT. Never wait for this bit. Clear = the switch is off, she
                                      // has no head body, the body is not in her physics world and PPB poses no copy of it
                                      // from her skeleton (HER LIMB COPIES below), it cannot be read, its pose source is
                                      // farther than 5 m from her Spine2, its copy could not be made, or its shape is not one
                                      // capsule / a list of <= 32 capsules
        kStandInRagdollLegs   = 14,   // copies of her REAL ragdoll THIGH, CALF and FOOT bodies, both sides (up to 6 bodies), each
                                      // with its OWN word (biped layer, her group, her part — as measured: left 8 / 9 / 10,
                                      // right 14 / 15 / 16) — for a garment that meets her REAL legs in the game's world. Not
                                      // PPB's leg set (kind 3, part 28). PPB switch rigWorldLegs. A leg body whose shape is
                                      // not one capsule / a list of <= 32 capsules is copied as ONE BOX of its bounds, like
                                      // her neck and arms. Their pose, and when they are absent: HER LIMB COPIES below
        // -- since v5 -- (PpbWorldColliderAPI.h v4 sec. 3c; offered ONLY after a rig READ that region; LAYER-56 parts - her biped parts
        //    11-16 are another namespace)
        kStandInWcArms        = 15,   // her ARM World Colliders: layer 56 part 11 (PpbWorldColliderAPI.h kPartArms), her group - upper
                                      // arm, forearm, hand, both sides: up to 6 bodies. NOT her real arms (kind 6 stays). A PPB switch
        kStandInWcLegs        = 16,   // her LEG World Colliders: layer 56 part 12 (kPartLegs), her group - thigh, calf, both sides: up to 4 (+ up to 2: her top two thigh rows a PPB switch names, part 1 while tagged)
        kStandInWcFeet        = 17,   // her FOOT World Colliders: layer 56 part 13 (kPartFeet), her group - up to 2 bodies
        kStandInKinds         = 18,
    };

    constexpr std::uint32_t kFloorWord = 0x00000001u;   // layer 1 (static), part 0, group 0
    constexpr std::uint32_t kStandInCoreBits = (1u << kStandInCoreHead) | (1u << kStandInCoreUpperBody) | (1u << kStandInCoreTorso);
    enum OriginEvent : std::uint32_t {
        kOriginSame    = 0,
        kOriginShifted = 1,   // a re-base: origin += delta and PPB moved EVERY body of the world, yours included, by −delta
                              // (velocities kept — nothing moved in the game's world). Shift only positions you CACHED.
        kOriginCarried = 2,   // she was moved (a teleport, a new physics world): origin += delta and NO body was moved —
                              // the whole world travelled with her. Local coordinates are unchanged.
    };

    // APPEND-ONLY. Set `size = sizeof(World)` before GetWorld; PPB fills only what both sides know and says how much.
    struct World {
        std::uint32_t size;             // in: sizeof(World) of YOUR copy · out: the bytes PPB filled
        std::uint32_t state;            // out: WorldState
        std::uint32_t why;              // out: Why (kWhyOk when ready)
        std::uint32_t actorFormId;      // out
        std::uint32_t generation;       // out: +1 every time a NEW world is made for her — bodies you added to an older
                                        //      generation are no longer in any world. Compare with !=; it never goes back.
        std::uint32_t originSerial;     // out: +1 at every origin event
        std::uint32_t originEvent;      // out: OriginEvent of THIS frame (FrameInfo only; kOriginSame from GetWorld)
        std::uint32_t standIns;         // out: bit (1 << StandInKind) for each kind of which AT LEAST ONE body stands in HER RIG
                                        //      WORLD (which bodies: GetStandIns). How fresh the bits are:
                                        //      · her world was stepped last frame: as they stood for that step;
                                        //      · her world holds no tenant body, or is still `building` while her core World
                                        //        Collider TEMPLATES stand ready (made, sized, posed - PPB's stage 2a): PPB updates
                                        //        its stand-ins in every frame with a usable frame time, BEFORE your frame function -
                                        //        the bits are this frame's;
                                        //      · otherwise (the game is paused, a hitch, a world with bodies whose tenants all
                                        //        vote "no step"): the three core bits say whether her core World Collider stands
                                        //        ready now - her TEMPLATES, made, sized, posed (PPB's stage 2a); their copies are made
                                        //        at her world's next step; every
                                        //        other bit keeps its last value.
                                        //      The frame a world steps again every stand-in is put back ON its source first; it
                                        //      then either stands there at rest for that one step or is driven on toward its
                                        //      source's next pose in the same step — a PPB switch (rigWorldPlaceAtRest): build on
                                        //      neither. The same holds whenever PPB re-places a stand-in (its source jumped, it
                                        //      stood more than 0.5 m off its target, an unpark, an origin CARRY, the pose source
                                        //      of a copy of her neck / arms / legs / head changed between her ragdoll body and
                                        //      her drawn skeleton: §3 HER LIMB COPIES).
                                        //      From GetWorld outside your frame function: the bits as PPB's last frame left them.
                                        //      IGNORE BITS YOU DO NOT KNOW (later versions append kinds; kStandInKinds is the
                                        //      count of YOUR copy)
        void*         hkpWorld;         // out: the bare hkpWorld (ready only) — identity and reads only; NEVER call an
                                        //      hkpWorld / bhkWorld function on it, never take a Havok reference on it
        float         originM[3];       // out: its origin in the game's world, metres (§2)
        float         originDeltaM[3];  // out: THIS frame's origin event: new origin − old origin (FrameInfo only)
        std::uint32_t tenantBodies;     // out: YOUR bodies PPB lists in it
        std::uint32_t stepWanted;       // out: your vote (SetStepWanted), 1 by default
        float         lastStepUs;       // out: its last step (all substeps), microseconds; 0 = it was not stepped last frame
        std::uint32_t lastSubsteps;     // out
        // ── since v2 ──
        std::uint32_t willStep;         // out (FrameInfo only; 0 from GetWorld): 1 = PPB will step it THIS frame, as things
                                        //      stand when your frame function is entered (§5 "the step rule")
        std::uint32_t substeps;         // out (FrameInfo only): the substeps PPB runs when it steps it this frame
                                        //      (= FrameInfo::substeps; 0 when the frame has no kFrameSteps)
        std::uint32_t tenantJoints;     // out: YOUR joints PPB lists in it (a joint leaves the list with either of its bodies)
        std::uint32_t tenantMirrors;    // out: YOUR game-world bodies mirrored into it (slot 15)
        // ── since v4 ──   (a PPB that answers 3 fills 96 bytes: `size` says so - read no field beyond it)
        std::uint32_t farWanted;        // out: YOUR far vote on her as PPB keeps it (SetFarWanted, slot 18): 0 or 1 - 0 by default and
                                        //      again at every NEW generation of her world. An echo, for your receipts
        std::uint32_t standInSerial;    // out: changes whenever what GetStandIns (slot 10) would answer for her CHANGED since PPB's last
                                        //      look - the number of bodies, a kind, a word (a re-tagged group, layer 32), `off`, a wrapper.
                                        //      PPB looks once per frame per world, before your frame function, and only for a tenant that
                                        //      registered with header version 4 or above (0 for an older one). The SAME value as the one you
                                        //      read last = slot 10 answers what it answered then: you may skip the call. One counter for the
                                        //      whole session - a value never comes back, never 0 after her world's first look. A change made
                                        //      INSIDE your own frame function (slot 15 off) shows at your next frame. 0 = no world, or not
                                        //      looked at yet: call slot 10. From GetWorld (outside your frame function): as PPB's last look
                                        //      left it
    };
    // v5: World APPENDS NOTHING (Havok Converter's ask of 2026-11-14) - 104 bytes, as v4
    static_assert(sizeof(void*) != 8 || sizeof(World) == 104, "PPBRW::World layout");

    // ── 4. THE PAIR RULE (L3, L5) ──────────────────────────────────────────────────────────────
    //   The SAME ABI as HIGGS's CollisionFilterComparisonCallback (0 continue · 1 collide · 2 ignore): a rig registers
    //   the very function it gave HIGGS. PPB calls it for every pair in which at least one word is YOURS (§7) and which
    //   PPB did not decide itself (L3). Only 1 means collide. WHERE it can be called:
    //     · on PPB's worker threads, during a step;
    //     · on PPB's frame thread inside AddBody / AddBodies / RefilterBody / RefilterBodies / AddConstraint /
    //       AddConstraints;
    //     · on PPB's frame thread inside PPB's stand-in update: after your frame function returned — and, in a world
    //       that holds a MIRROR of yours (slot 15) but no tenant body, BEFORE your frame function is called. PPB then
    //       holds HER GAME WORLD'S READ LOCK: a rule that locks, waits or calls the game can deadlock the frame (L5);
    //     · ASSUME ALSO (PPB has not verified in a run whether Havok asks the filter there): on PPB's frame thread
    //       whenever a hosted body's pose is WRITTEN while it is in her world — your own pose writes in the window, and
    //       PPB's origin SHIFT (§3), which moves every body of yours BEFORE your frame function is called.
    //   A rule that obeys L5 need not care which.
    enum : std::uint8_t { kPairContinue = 0, kPairCollide = 1, kPairIgnore = 2 };
    using PairRuleFn = std::uint8_t (*)(void* user, std::uint32_t wordA, std::uint32_t wordB);

    // ── 5. THE FRAME FUNCTION — YOUR ONE SEAT PER FRAME, AND THE WINDOW (L6) ───────────────────
    //   PPB calls it ONCE per frame per registered tenant on EVERY frame its own frame callback runs — host on or off,
    //   game paused or not, also when you hold no lease (worldCount 0) — from PPB's first frame after RegisterTenant.
    //   It is the one seat for everything a rig plugin does per frame: its scan, builds, teardowns, drives, re-filters
    //   and bone write-back, for its hosted rigs and for its game-world rigs alike. (No tenant registered = PPB makes no
    //   call and does no work for this interface.)
    //   ⚠ REGISTERING MOVES YOUR PER-FRAME SEAT, WHATEVER PPB'S HOST SWITCH IS: once you are registered this function is
    //   called on every frame PPB's frame callback runs, from inside that callback, with the host on or off (rigWorld
    //   1 or 0). With the host off all your rigs are in the GAME's world as today, but your per-frame code runs where
    //   PPB calls it. You cannot read the host switch before you register (GetWorld needs a tenant id): a tenant that
    //   wants its old seat while the host is off decides that with a switch of its own, before it registers.
    //   IF YOU KEEP A HIGGS CALLBACK OF YOUR OWN AS A FALL-BACK (for PPB absent, too old, or a refused registration:
    //   then this function is never called): which of the two callbacks HIGGS runs first inside a frame is NOT part
    //   of this contract — never decide "PPB did not call me this frame" by that order. Decide by what you know: you
    //   hold a tenant id, or "PPB has called my frame function since my last callback". (In the first frame PPB calls
    //   you, a callback of yours that runs before PPB's cannot know it yet: that test is one frame late there — guard
    //   your per-frame code against running twice in that frame.) Nothing hosted is ever touched from that callback (L6).
    //   THREAD: the thread of PPB's HIGGS frame callback — a game JOB thread, NOT the OS main thread; it can be a
    //   different OS thread every frame.
    //
    //   FrameInfo::flags says what kind of frame this is:
    //   kFrameHostOn SET = THE WINDOW. PPB joined every private world before the call and starts their next step after
    //     every tenant returned. Between your entry and your return: no worker steps any rig world; every World in
    //     `worlds` has its origin fixed for the frame; the slots marked WINDOW are legal; you may read and write YOUR
    //     hosted bodies directly (transform, velocity, keyframe, your own constraint data). When the last tenant
    //     returned PPB updates the stand-ins, schedules and starts the steps.
    //   kFrameHostOn CLEAR = the host is off (rigWorld 0). No rig world exists (PPB destroyed them and sent the notices
    //     before this call); every World says kWorldNone / kWhyHostOff; every WINDOW slot refuses (kRefHostOff): all
    //     your rigs belong in the GAME's world. ⚠ In such a frame PPB may already have started the steps of its OTHER
    //     private worlds (her breast's) — nothing of yours is in them.
    //   kFrameSteps SET = PPB steps rig worlds this frame: the host is on, `dt` is inside PPB's step range
    //     (1e-4 s < dt <= 0.1 s) and a PPB worker is ready. `substeps` = how many substeps each stepped world runs.
    //   kFrameSteps CLEAR = NO rig world is stepped this frame — the game is paused or the frame time is ~0
    //     (kFrameShortDt), a hitch (kFrameLongDt), the host is off, or no worker is ready. ⚠ `dt` may be 0: never
    //     divide by it, do no velocity work; place your keyframed bodies (set the pose, zero the velocity) instead of
    //     keyframing them. When PPB's callback runs while the game is paused, this is that frame. ⚠ It does not always
    //     run then: MEASURED on 2026-10-04, PPB's callback was not called at all while the pause menu was open (23 s) —
    //     and neither was any frame function (§10 NOT GUARANTEED).
    //   THE STEP RULE: her world is stepped this frame ⇔ kFrameSteps is set AND, when the last tenant's frame function
    //     returned, it holds at least one tenant body whose tenant votes true (SetStepWanted) AND her actor can be looked
    //     up. World::willStep is that decision as it stands when YOUR frame function is entered: it becomes 1 when you add
    //     your first body or vote true in this call (kFrameSteps set), and 0 when you remove your last body or vote false
    //     and no other tenant keeps it stepping. ⚠ A world steps ALL its bodies: the vote is per NPC, not per rig — a rig
    //     of yours that must stand still while another keeps the world stepping has to LEAVE the world (RemoveBody /
    //     RemoveBodies). PUT IT BACK with AddBodies + AddConstraint(s) on the same wrappers — nothing is leaked — and
    //     SEAT IT IN THAT SAME WINDOW: write every returning body's pose on her CURRENT pose (LOCAL to this frame's
    //     originM) and its velocity before your frame function returns. PPB writes neither (slot 05).
    enum FrameFlags : std::uint32_t {
        kFrameSteps   = 1u << 0,   // PPB steps rig worlds this frame (see above)
        kFrameHostOn  = 1u << 1,   // the host is on: this call is THE WINDOW
        kFrameShortDt = 1u << 2,   // dt <= 1e-4 s: paused / a zero frame — never divide by dt
        kFrameLongDt  = 1u << 3,   // dt > 0.1 s: a hitch — PPB does not step; teleport, do not keyframe
    };
    // APPEND-ONLY. Read no field beyond `size`.
    struct FrameInfo {
        std::uint32_t size;         // sizeof(FrameInfo) of PPB's copy
        std::uint32_t frame;        // +1 at every frame in which PPB calls the tenants' frame functions (not the game's frame counter)
        float         dt;           // RE::GetSecondsSinceLastFrame as PPB read it; the time PPB steps with when kFrameSteps is set.
                                    // ⚠ ~0 while the game is paused (kFrameShortDt)
        float         joinUs;       // what the frame waited at the join, microseconds (0 when the host is off)
        std::uint32_t worldCount;
        std::uint32_t flags;        // FrameFlags
        const World*  worlds;       // every world you hold a lease on (any state), valid until you return.
                                    // ⚠ step through it by `worldStride` (WorldAt below), never by YOUR sizeof(World)
        // ── since v2 ──
        std::uint32_t worldStride;  // bytes between two elements of `worlds` = sizeof(World) of PPB's copy
        std::uint32_t substeps;     // substeps of every world PPB steps this frame; 0 when kFrameSteps is clear
        // ── since v6: THE SPELL AIR (sec. 2b) ──
        const Air::Mover* movers;   // THIS frame's air: every spell / shout / breath / arrow in flight, every blast, every splash - GAME units,
                                    // WORLD space (NOT local: add THAT NPC's World::originM via ToGameU before you compare). Valid until you
                                    // return (as `worlds`); null when moverCount is 0. Step by moverStride (MoverAt), never by YOUR sizeof
        std::uint32_t moverCount;   // 0 = nothing in flight / PPB's reader is off this frame
        std::uint32_t moverStride;  // sizeof(Air::Mover) of PPB's copy (160 in v6)
        float         airShareHair; // the `share` for Air::AirDv on a HAIR piece: PPB's pjAirHair while pjAirWind is 1, else 0
        float         airShareCloth;// ... on a CLOTH piece (capes, cloaks, skirts, body garments, belts, jewelry): PPB's pjAirCape, else 0
        float         airShareTail; // ... on a piece of one of YOUR tails: PPB's pjAirTail - what PPB's own Havok tail takes, else 0
        std::uint32_t airFlags;     // AirFlags (below)
    };
    static_assert(sizeof(void*) != 8 || sizeof(FrameInfo) == 72, "PPBRW::FrameInfo layout (v6)");
    static_assert(sizeof(void*) != 8 || (offsetof(FrameInfo, movers) == 40 && offsetof(FrameInfo, moverCount) == 48 && offsetof(FrameInfo, moverStride) == 52 &&
                                         offsetof(FrameInfo, airShareHair) == 56 && offsetof(FrameInfo, airShareCloth) == 60 &&
                                         offsetof(FrameInfo, airShareTail) == 64 && offsetof(FrameInfo, airFlags) == 68),
                  "PPBRW::FrameInfo v6 tail offsets");
    using FrameFn = void (*)(void* user, const FrameInfo* frame);
    inline const World* WorldAt(const FrameInfo* f, std::uint32_t i) {
        return reinterpret_cast<const World*>(reinterpret_cast<const char*>(f->worlds) + static_cast<std::size_t>(i) * f->worldStride);
    }
    // ── since v6: THE SPELL AIR's helpers (sec. 2b) ──
    enum AirFlags : std::uint32_t {   // FrameInfo::airFlags
        kAirFeel = 1u << 0,   // PPB's master switch pjAirWind is 1 and its reader runs: rigs feel the spell air (the shares are 0 when it is clear)
        kAirLog  = 1u << 1,   // PPB's pjAirLog is 1 (a test): print your per-pass lines (one switch for both logs)
    };
    // read nothing beyond `size` (sec. 1): true = this PPB filled the v6 air fields
    inline bool HasAir(const FrameInfo* f) {
        return f != nullptr && f->size >= offsetof(FrameInfo, airFlags) + sizeof(f->airFlags);
    }
    inline const Air::Mover* MoverAt(const FrameInfo* f, std::uint32_t i) {
        return reinterpret_cast<const Air::Mover*>(reinterpret_cast<const char*>(f->movers) + static_cast<std::size_t>(i) * f->moverStride);
    }
    // THE REFERENCE CONSUMER (optional - your own loop is fine if it does the same): ONE piece at p (GAME units, world), its velocity v (u/s; changed
    // IN PLACE, mover after mover), its radius pr (u), the share of its class (FrameInfo::airShare*). Movers without kFlagAir are skipped (shock, UI,
    // JUMP, STUCK, a class that blows nothing, not a number - published, never felt); the bounding-sphere cull is exact (outside it the law gives 0).
    // Answers how many movers pushed it; *a_dvMax (optional) = the largest single |dv| (u/s). Then write the piece's velocity ONCE
    inline int AirOnPiece(const FrameInfo* f, const float p[3], float v[3], float pr, float share, float* a_dvMax = nullptr) {
        if (!HasAir(f) || f->movers == nullptr || f->moverCount == 0u || f->moverStride < sizeof(Air::Mover) || !(share > 0.f)) return 0;
        const float r = (pr > 0.f && Air::Fin(pr)) ? pr : 0.f;
        int         n = 0;
        for (std::uint32_t i = 0; i < f->moverCount; ++i) {
            const Air::Mover& m = *MoverAt(f, i);
            if (!(m.flags & Air::kFlagAir)) continue;
            const float d[3] = { p[0] - m.bc[0], p[1] - m.bc[1], p[2] - m.bc[2] };
            if (Air::Len(d) - r > m.bR) continue;
            float dv[3];
            if (!(Air::AirDv(m, p, v, r, share, dv) > 0.f)) continue;
            for (int c = 0; c < 3; ++c) v[c] += dv[c];
            ++n;
            if (a_dvMax) *a_dvMax = (std::max)(*a_dvMax, Air::Len(dv));
        }
        return n;
    }

    // ── 6. NOTICES, LEASES, A GAME LOAD ────────────────────────────────────────────────────────
    //   A notice comes from PPB's frame callback (its job thread, before your frame function) or at a game load (the
    //   main thread, inside PPB's own kPreLoadGame / kNewGame handler). Bookkeeping only: NO call of this interface and
    //   no Havok call from inside a notice. A notice may name a rig you already forgot: ignore it.
    //   A LEASE ends in exactly three ways:
    //     (a) your ReleaseWorld;
    //     (b) her world was ABANDONED (kNoticeWorldAbandoned): she is refused (kWhyRefused) until the next game load, or
    //         until PPB's host is switched off and on again (rigWorld 0 -> 1) — not "for the session";
    //     (c) A GAME LOAD: PPB joins its workers, takes every body of yours out, destroys every rig world and deletes
    //         EVERY lease of every tenant — one kNoticeWorldGone with why = kWhyGameLoad per world that existed, and
    //         NO notice for a lease on an NPC who had no world. After a load call RequestWorld again.
    //   In every other case (kNoticeWorldGone with another `why`) your lease STAYS: PPB builds her a new world
    //   (generation + 1) when she can have one again.
    //   ⚠ YOUR OWN kPreLoadGame / kNewGame HANDLER ONLY DROPS ITS POINTERS to hosted bodies, joints and worlds. It
    //   touches, removes and frees nothing and calls no WINDOW slot: SKSE may run your handler BEFORE PPB's, and until
    //   PPB's has run a worker may still be stepping her world. (PPB's own reference keeps every wrapper it listed alive.)
    enum NoticeKind : std::uint32_t {
        kNoticeWorldGone      = 1,   // her world of `generation` is gone. PPB already took every body of YOURS out of it
                                     // (Havok took their constraints with them) and forgot your mirrors. The wrappers are
                                     // yours and untouched: reuse, keep or leak them by your own rules (a body and its
                                     // joint wrappers can go into her next RIG world: AddBody + AddConstraint, and seat
                                     // them there — slot 05: her next world has another origin; never into the game's
                                     // world, L8). ⛔ Never run a bhk joint destroy on them (it looks for a bhkWorld).
                                     // Lease: see (a)-(c) above.
        kNoticeWorldAbandoned = 2,   // the worker thread that stepped it never came back from a step (its own step, or
                                     // another world's on the same thread: §10): the world is never touched again. Your
                                     // bodies were LEFT inside it — drop the pointers; never read, move, remove, re-add or
                                     // free them. She is refused (kWhyRefused) until the next game load, or until PPB's
                                     // host is switched off and on again; your lease on her ended.
    };
    struct Notice {
        std::uint32_t size;
        std::uint32_t kind;          // NoticeKind
        std::uint32_t actorFormId;
        std::uint32_t generation;    // the generation that ended
        std::uint32_t why;           // Why
    };
    using NoticeFn = void (*)(void* user, const Notice* notice);

    // ── (since v7) THE TENANT PRE-STEP (slot 20; sec. 13 = its laws) ──────────────────────────────
    //   What PPB hands your pre-step: ONE world of hers, on ITS worker, right before its substeps of this frame. FIXED at 48 bytes (a later need =
    //   another slot; read `size`). Every pointer is valid only during the call.
    struct PreStepInfo {
        std::uint32_t size;          // sizeof(PreStepInfo) as PPB filled it (48)
        std::uint32_t actorFormId;   // whose world
        std::uint32_t generation;    // her world's generation (World::generation)
        std::uint32_t substeps;      // n: the substeps this world is about to take this frame (1..sbPrivMaxSteps)
        float         dt;            // the frame's whole step time (s); each substep = dt / n
        float         originM[3];    // her world's local origin (World::originM) - the same as your window saw this frame
        void*         hkpWorld;      // her world (World::hkpWorld)
        void*         user;          // YOUR pointer, as you gave it to slot 20
    };
    static_assert(sizeof(void*) != 8 || sizeof(PreStepInfo) == 48, "PPBRW::PreStepInfo layout");
    using PreStepFn = void (*)(const PreStepInfo* info);
    enum PreStepAnswer : std::uint32_t {   // slot 20's answer
        kPreStepRefused = 0,   // refused: GetLastRefusal says why (kRefBadTenant is never stored - sec. 7)
        kPreStepStored  = 1,   // stored, NOT called by this PPB (it has no worker pre-step hook yet): do your drive in your frame function, as today
        kPreStepLive    = 2,   // stored AND called: PPB calls it for every stepping world of hers you lease, every frame, until you withdraw it
    };

    // ── (since v9) THE AFTER-STEP (slot 23; sec. 15 B = its laws) ─────────────────────────────────────
    //   What PPB hands your after-step: ONE world of hers, on ITS worker, right after its last substep of this frame. FIXED at 64 bytes (a later need =
    //   another slot; read `size`). Every pointer is valid only during the call.
    struct PostStepInfo {
        std::uint32_t size;          // sizeof(PostStepInfo) as PPB filled it (64)
        std::uint32_t actorFormId;   // whose world
        std::uint32_t generation;    // her world's generation (World::generation)
        std::uint32_t frame;         // FrameInfo::frame of the window that started this step. Your next window carries frame + 1: sec. 15 B THE TEST
        std::uint32_t substeps;      // the substeps this world took
        std::uint32_t refused;       // of them, how many Havok refused (a memory refusal: the bodies stand where they stood before that substep). 0 = normal
        float         dt;            // the frame's whole step time (s), as PreStepInfo::dt
        std::uint32_t originSerial;  // World::originSerial of that window. Another value in your next window = the origin moved since: sec. 15 B THE TEST
        float         originM[3];    // her world's local origin of that window (metres)
        std::uint32_t reserved;      // 0
        void*         hkpWorld;      // her world (World::hkpWorld)
        void*         user;          // YOUR pointer, as you gave it to slot 23
    };
    static_assert(sizeof(void*) != 8 || sizeof(PostStepInfo) == 64, "PPBRW::PostStepInfo layout");
    static_assert(sizeof(void*) != 8 || (offsetof(PostStepInfo, frame) == 12 && offsetof(PostStepInfo, dt) == 24 && offsetof(PostStepInfo, originSerial) == 28 &&
                                         offsetof(PostStepInfo, originM) == 32 && offsetof(PostStepInfo, hkpWorld) == 48 && offsetof(PostStepInfo, user) == 56),
                  "PPBRW::PostStepInfo offsets");
    using PostStepFn = void (*)(const PostStepInfo* info);
    // sec. 15 B THE TEST, PPB's half: may what an after-step computed (its frame, generation and originSerial, kept by you) be used in THIS window? f = this
    // window's FrameInfo, w = her entry in it. Your half: nothing of yours moved or replaced a body it was computed from since
    inline bool PostStepUsable(std::uint32_t frame, std::uint32_t generation, std::uint32_t originSerial, const FrameInfo* f, const World* w) {
        return f != nullptr && w != nullptr && (f->flags & kFrameHostOn) != 0u && f->frame == frame + 1u && w->state == kWorldReady &&
               w->generation == generation && w->originSerial == originSerial;
    }

    // ── (since v8) THE HUG ROWS (slot 21; sec. 14 = their laws) ─────────────────────────────────────
    struct HugRow {                  // slot 21's element - FIXED 32 bytes: PPB reads your array with THIS stride
        char          name[24];      // a World Collider row's ROLE ID as sec. 14 lists it for HER family ("WcCom", "WcSpine0Part2R" ...): ASCII,
                                     // NUL-terminated inside the 24 bytes (23 characters at most), exact case. No NUL in 24 bytes = ignored (named once)
        float         insetU;        // how far INSIDE her naked outline (her skin) the row's surface should sit where PPB fits it: game units at scale 1
                                     // (her bind space - her size scales it with the row). 0 = at her skin; negative = outside it; not a number = 0
        std::uint32_t reserved;      // write 0 (this PPB ignores it)
    };
    static_assert(sizeof(HugRow) == 32, "PPBRW::HugRow layout");
    static_assert(offsetof(HugRow, name) == 0 && offsetof(HugRow, insetU) == 24 && offsetof(HugRow, reserved) == 28, "PPBRW::HugRow layout");

    // ── (since v8 candidate b) THE HUG ECHO (slot 22; sec. 14 THE ECHO = its laws) ─────────────────────────
    //   What PPB DOES NOW with YOUR slot-21 list on her, counted by name. FIXED at 48 bytes (a later need = another slot); PPB writes all of it.
    struct HugTaken {
        std::uint32_t size;          // sizeof(HugTaken) as PPB filled it (48)
        std::uint32_t state;         // HugTakenState: why `acts` may be 0
        std::uint32_t named;         // the rows of YOUR list for her as PPB STORED it (slot 21: a name with no NUL was dropped there; a name sent twice counts twice)
        std::uint32_t acts;          // of them, how many PPB ACTS on for her NOW = fitted + kept + fitting
        std::uint32_t fitted;        // FITTED to her naked outline at the inset (the union's deepest)
        std::uint32_t kept;          // only KEPT FROM GROWING: her naked size, never grown over what she wears (PPB holds no outline at that row of hers;
                                     // a tail / shlong row: it stays as it is)
        std::uint32_t fitting;       // kept from growing NOW, their fit being made on PPB's fit worker: it lands as a resize of hers - ask again later
        std::uint32_t ignored;       // not a row of HER family's table (another family's name, a typo; every name, for an NPC with no hug row)
        std::uint32_t waiting;       // rows of hers PPB has not sized yet with the lists as they stand: her next size check takes them - ask again later
        std::uint32_t reserved[3];   // 0
    };
    static_assert(sizeof(HugTaken) == 48, "PPBRW::HugTaken layout");
    static_assert(offsetof(HugTaken, state) == 4 && offsetof(HugTaken, acts) == 12 && offsetof(HugTaken, waiting) == 32 && offsetof(HugTaken, reserved) == 36,
                  "PPBRW::HugTaken layout");
    enum HugTakenState : std::uint32_t {   // HugTaken::state
        kHugTakenActs    = 0,   // PPB acts on your names for her: the counts say how (acts may still be 0: every name ignored, or all of them waiting)
        kHugTakenStored  = 1,   // STORED ONLY: PPB's switch does not act on hug rows - your list is kept and named in PPB.log, nothing changes; acts 0
        kHugTakenNoLease = 2,   // you hold no lease on her: no list of yours is on her; every count 0
        kHugTakenNoList  = 3,   // your list for her is empty: none sent, count 0, or a NEW generation of her world cleared it (send it again); every count 0
        kHugTakenNoRows  = 4,   // she has NO hug row at all (a child family, an NPC without PPB's data rows): every name ignored; acts 0
    };

    // ── 7. A TENANT ────────────────────────────────────────────────────────────────────────────
    //   YOUR bodies = layer 56, a part whose bit is set in `partMask`, a 16-bit group in [groupLo, groupHi]. That is how
    //   PPB's filter knows a tenant body from a stand-in — every moving or colliding body you add must carry such a word
    //   (an anchor on the non-colliding layer 15 needs none: it meets nothing). Ranges of two tenants must not overlap.
    //   Taken today: Havok Converter (was Havok Patcher) parts 23 / 24 / 26, groups 0xEA00-0xF1FF (its tag, ghost and
    //   rig ranges touch: it registers ONE range, groupLo 0xEA00, groupHi 0xF1FF) · PPB's breast part 25,
    //   0xF200-0xF5FF · PPB's test rigs part 23 / 26, 0xF600-0xF7FF.
    //   (since v5) PPB's stand-ins carry layer-56 parts 2-6, 11 / 12 / 13 (her limb World Colliders), 19 / 20 / 21 and 28 and the player's
    //   wand and head box parts with ANY group: a tenant range over one of them is refused (kRefTenantClash).
    //   (since v7) also parts 16 / 17 / 31 - the B tags (sec. 12) - with ANY group.
    //   TenantDesc is FIXED at 64 bytes: PPB refuses a description SMALLER than its own, so this struct can never grow
    //   (whatever a later version needs comes as a new slot).
    struct TenantDesc {
        std::uint32_t size;          // sizeof(TenantDesc) of YOUR copy
        std::uint32_t headerVersion; // kVersion of YOUR copy
        const char*   name;          // for the receipts; must stay valid (a literal)
        void*         user;          // handed back to the three functions
        PairRuleFn    pairRule;      // required
        FrameFn       frame;         // required
        NoticeFn      notice;        // required
        std::uint32_t partMask;      // bit N = layer-56 part N is yours
        std::uint32_t groupLo;       // inclusive
        std::uint32_t groupHi;       // inclusive
        std::uint32_t reserved;
    };
    static_assert(sizeof(void*) != 8 || sizeof(TenantDesc) == 64, "PPBRW::TenantDesc layout");

    struct StandIn {                 // GetStandIns' element; pass sizeof(StandIn) of YOUR copy as elemSize
        std::uint32_t kind;          // StandInKind
        std::uint32_t word;          // the word on the body NOW (bit 14 / layer 15 = meets nothing right now)
        std::uint32_t off;           // 1 = meets nothing right now (parked: its source is out of range or gone / switched off)
        std::uint32_t tag;           // (since v7; v3-v6 `reserved`, always 0) her TAG for this stand-in - sec. 12: TagOf / RoleOf /
                                     // IsLeftOf. 0 = untagged (you registered below 7, or her world is not tagged: sec. 12 WHEN)
        void*         bhkBody;       // PPB's bhkRigidBody wrapper — READ ONLY, in the window: its transform / shape, for a
                                     // receipt or a check of your own (the floor slab's top: §3 THE FLOOR SLAB)
    };

    // ── since v3 ──
    struct JointAdd {                // AddConstraints' element (slot 17): exactly the three pointers slot 07 takes. FIXED.
        void* bhkConstraint;
        void* bhkBodyA;
        void* bhkBodyB;
    };
    static_assert(sizeof(void*) != 8 || sizeof(JointAdd) == 24, "PPBRW::JointAdd layout");

    //   Later versions APPEND values: treat a value you do not know as a refusal. ⚠ It is NEVER set back to kRefNone:
    //   read it only right after a call of yours returned false, 0, or fewer than you asked (a batch call with count 0
    //   answers 0 and leaves the old value).
    //   ⚠ WHICH REFUSALS ARE STORED: PPB keeps ONE value per tenant id it gave out, plus one under id 0. A refusal is
    //   stored under YOUR id when the call carried your id (slot 10 carries none: when it was made inside your frame
    //   function). Under id 0: a refused RegisterTenant, and slot 10 refused for its thread. TWO refusals are stored
    //   NOWHERE — the call answers false / 0, PPB.log names the reason once, and GetLastRefusal still answers the value
    //   of an OLDER refusal (or kRefNone): (1) any slot called with a tenant id PPB never gave out (kRefBadTenant);
    //   (2) slot 10 called outside every frame function (kRefNotInWindow / kRefHostOff).
    enum Refusal : std::uint32_t {   // GetLastRefusal: why the last call of YOURS whose refusal PPB STORED was refused (above)
        kRefNone = 0,
        kRefHostOff,          // rigWorld 0
        kRefBadArgs,          // a null pointer, a size too small, a header version PPB does not serve, a word range that
                              // is none, FormID 0 (RequestWorld), a RefilterMode PPB does not know, a joint wrapper that
                              // is not an engine object (slots 07 / 17)
        kRefBadTenant,        // not a tenant id PPB gave out. Named in PPB.log only: never stored, GetLastRefusal never answers it
        kRefTenantClash,      // RegisterTenant: your word range overlaps another tenant's or PPB's own, or no slot is left
        kRefNotInWindow,      // the call is legal only inside your frame function
        kRefNoLease,          // RequestWorld was never called for her
        kRefNotReady,         // her world is not kWorldReady
        kRefStaleGeneration,  // not her world's generation any more
        kRefAbandoned,        // her world was abandoned
        kRefBadBody,          // not a bhkRigidBody / bhkRigidBodyT wrapper with an hkpRigidBody behind it
        kRefBodyInAWorld,     // AddBody: it is already in a world
        kRefNotYours,         // the body / joint / mirror is not in her world's list of YOURS
        kRefJointGuard,       // AddConstraint: the instance is in a world already, its two entities are not the two bodies
                              // you named, or a body is not in her world with an island
        // ── since v2 ──
        kRefWrongThread,      // the call came from another thread while PPB's frame code, or another call of this
                              // interface, was running (L7)
        kRefNotImplemented,   // this PPB cannot run the slot on this game image (slot 12: its exe function failed PPB's byte check)
        kRefNotInGameWorld,   // MirrorBody: the body is not in HER game physics world right now
        // ── since v3 ──
        kRefBadShape,         // MirrorBody: the shape is not one capsule, a list of <= 32 capsules, or a box
    };

    enum RefilterMode : std::uint32_t {   // Havok's hkpUpdateCollisionFilterOnEntityMode (shape collections always processed)
        kRefilterFull        = 0,   // the full check: pairs that must end are ended, pairs that must begin are found
        kRefilterDisableOnly = 1,   // only existing pairs are asked again and ended (cheaper): right after a change that can
                                    // only switch pairs OFF (a body made non-colliding); it never starts a pair
    };

    // ── 8. THE INTERFACE (append-only from version 3 on: §1) ───────────────────────────────────
    //   THREADS — THE GAME-UPDATE LANE ONLY (L7): (a) inside your frame function, on the thread PPB called it on (a
    //   game JOB thread, not the OS main thread); (b) an SKSE message handler (the main thread: kDataLoaded,
    //   kPreLoadGame …); (c) your own HIGGS PostVrikPostHiggs callback (the same job as PPB's, one after the other).
    //   NOT an SKSE task: the task queue is another job of the same job list and can run BESIDE PPB's frame code. Your
    //   frame function is your one seat for everything per frame.
    //   NEVER a Papyrus thread, a thread of your own, a Havok thread, the pair rule or a notice.
    //   PPB ENFORCES IT: every slot except 00 and 11 notes the calling OS thread; a call that arrives while ANOTHER
    //   thread is inside PPB's rig-world frame code or inside another slot is refused — false / 0, nothing changed,
    //   GetLastRefusal = kRefWrongThread, one error line per slot in PPB.log. (A call that BEGAN before PPB's frame
    //   code did cannot be refused: PPB can only name it — L7.)
    //   "WINDOW" = legal only inside your frame function, in a frame with kFrameHostOn (else kRefNotInWindow / kRefHostOff
    //   — stored under your id for every window slot but 10: slot 10 outside every frame function stores nothing, §7).
    class IRigWorldInterface1 {
    public:
        virtual std::uint32_t GetVersion() = 0;                                                                   // 00
        // Once, at kDataLoaded or later, outside the window. Returns your tenant id (>= 1), 0 = refused. Sticky for the
        // process: there is no un-register — a tenant goes quiet by releasing its leases. Legal whatever rigWorld is:
        // your frame function is called from PPB's next frame on.
        virtual std::uint32_t RegisterTenant(const TenantDesc* desc) = 0;                                         // 01
        // Take / keep a LEASE on her world (idempotent). Any time (in the lane). The world is built by PPB in one of its
        // next frames; read FrameInfo or poll GetWorld. Keep the lease across a rebuild of your rig: the world then stays.
        // RELEASE IT (slot 03) when her last rig is gone for good (she unloaded): a lease lives until ReleaseWorld, an
        // abandoned world or a game load, and every lease costs PPB one World entry per frame.
        virtual bool RequestWorld(std::uint32_t tenant, std::uint32_t actorFormId) = 0;                           // 02
        // Drop the lease. Any time (in the lane). Bodies and mirrors of yours still in her world are taken out by PPB at
        // its next window (inside your window: at once). When the last lease on her is gone her world is destroyed. No
        // notice for a release.
        virtual bool ReleaseWorld(std::uint32_t tenant, std::uint32_t actorFormId) = 0;                           // 03
        // Any time (in the lane). false = bad arguments. A FormID PPB does not know answers true with kWorldNone.
        virtual bool GetWorld(std::uint32_t tenant, std::uint32_t actorFormId, World* out) = 0;                   // 04
        // WINDOW. A body YOU created — a bhkRigidBody (the game's own ctor from a bhkRigidBodyCinfo) or a bhkRigidBodyT;
        // PPB checks the wrapper's vtable — in NO world and never in the game's world before (L8; PPB can check only
        // the first half), its position LOCAL (§2), its motion type final. Its filter word at the add is its INITIAL
        // word: you may write another word on the body later (inside your declared range, §7, or a non-colliding one),
        // in the window, and then call slot 08 / 14 (a share, a level change). The motion type never changes (§9).
        // PPB: hkpWorld::addEntity (activated), lists it, takes ONE NiRefObject reference of its own on the wrapper (once
        // per wrapper, NEVER released: a wrapper you hand to PPB lives for the process). RECOMMENDED, not required: re-use
        // a wrapper across rebuilds — a rebuild that makes NEW wrappers is legal; each old one simply stays alive.
        // bhkRigidBody::setActivated BEFORE the add is harmless and not needed (the exe's function returns at once for a
        // body that is in no world; addEntity activates); never after it (§9).
        // The same wrapper may be added again after it left her world (RemoveBody, a world that went).
        // ⚠ A BODY THAT RETURNS STILL HAS THE POSE AND THE VELOCITY IT LEFT WITH. PPB writes neither at an add (a first
        // add and a return run the same code), and an origin SHIFT that happened while the body was out did not move
        // it (PPB shifts only the bodies it lists); her NEXT world has another origin altogether. Write both, pose and
        // velocity, in the same window, after the add. A rig put back as it hung when it left can stand INSIDE her —
        // she moved meanwhile (MEASURED on 2026-10-04: a test rig put back that way stood up to 3.75 u inside her
        // stand-ins): SEAT it as you seat a fresh build — every piece on her current pose, at rest.
        virtual bool AddBody(std::uint32_t tenant, std::uint32_t actorFormId, std::uint32_t generation, void* bhkRigidBody) = 0;     // 05
        // WINDOW. Out of her world and off PPB's list; Havok removes the constraints it is in (their wrappers stay yours
        // and can be added again, slot 07). The wrapper stays yours.
        virtual bool RemoveBody(std::uint32_t tenant, std::uint32_t actorFormId, void* bhkRigidBody) = 0;         // 06
        // WINDOW. A constraint wrapper YOU made (the game's bhkGroupConstraint from a cinfo) between two of YOUR listed
        // bodies. EITHER END MAY BE A KEYFRAMED BODY ON THE NON-COLLIDING LAYER 15 (an anchor): any listed body of yours
        // that is in her world is a legal joint end.
        // PPB FIRST CHECKS THE WRAPPER: it and its constraint instance must look like ENGINE objects — the vtable of
        // each lies in the game image's read-only data — else kRefBadArgs, nothing changed (said once per world in
        // PPB.log). A freed or foreign wrapper is refused. ⚠ Hardening, not proof: a stale wrapper whose memory now
        // holds another engine object passes and is judged by the guards below. On a game image where PPB cannot
        // confirm that range (it tests it once against bhkRigidBody's vtable) the check is NOT run — one line says
        // so — and a wrapper is trusted when it looks like a pointer.
        // THEN: the game's own guards (the instance is in no world; its two entities ARE the two bodies you name; both
        // are in her world with a simulation island) → PPB ITSELF writes the wrapper into both bhk bodies' constraint
        // arrays (the exe's 0xE08B10; once per wrapper for the life of the process — never write them yourself for a
        // hosted joint, and never take the wrapper out of them or free it while either of its bodies lives: no bhk
        // joint teardown on a hosted joint) → hkpWorld::addConstraint.
        // RE-ADD: a joint leaves her world with either of its bodies. Its wrapper and instance stay valid: when both
        // bodies are in her world again (this generation or a later one) call AddConstraint with the SAME wrapper — PPB
        // adds the instance again and does not touch the arrays a second time. No joint set is leaked per freeze / thaw.
        // PPB CHANGES NOTHING OF THE JOINT at an add or a re-add, and reads of it only what the guards above test: its
        // constraint data — pivots, rest length, limits — is what YOU wrote, and nothing is derived from where the two
        // bodies stand. A joint whose bodies stand apart when her world steps next is stretched from that step: seat
        // the bodies in the same window (slot 05; PPB's own test writes their poses before it re-adds the joints).
        // (L8) NEVER hand over a wrapper you once added to the GAME's world: you wrote it into both bhk arrays then, and
        // PPB would write it a second time. A rig that changes world is built again with fresh bodies and joint wrappers.
        virtual bool AddConstraint(std::uint32_t tenant, std::uint32_t actorFormId, std::uint32_t generation,
                                   void* bhkConstraint, void* bhkBodyA, void* bhkBodyB) = 0;

        virtual bool RefilterBody(std::uint32_t tenant, std::uint32_t actorFormId, void* bhkRigidBody, std::uint32_t mode) = 0;   // 08
        // Any time (in the lane). Your vote for §5's step rule (default true). All her rigs frozen / far = vote false:
        // nothing in a private world is ever switched to FIXED.
        virtual bool SetStepWanted(std::uint32_t tenant, std::uint32_t actorFormId, bool wanted) = 0;             // 09
        // WINDOW; a lease on her is needed; legal while her world is `building` too. Her stand-ins as they stand now:
        // ONE ELEMENT PER BODY (a kind can have several, §3), parked ones included (`off` 1). Returns how many exist (it
        // may exceed max; out gets min(count, max)).
        virtual std::uint32_t GetStandIns(std::uint32_t actorFormId, StandIn* out, std::uint32_t elemSize, std::uint32_t max) = 0;   // 10
        // ANY thread (it reads one number). `tenant` = your id: the last refusal PPB STORED for a call of yours
        // (Refusal; never set back; two refusals are not stored at all — a tenant id PPB never gave out, and slot 10
        // outside every frame function: §7). tenant 0 = why your last RegisterTenant was refused (you have no id yet)
        // — and slot 10 refused for its thread: that slot carries no tenant id.
        virtual std::uint32_t GetLastRefusal(std::uint32_t tenant) = 0;                                           // 11  (Refusal)
        // ── since v2 ──
        // WINDOW. ONE joint of yours out of her world; both its bodies stay. `bhkConstraint` is a wrapper PPB lists for
        // you in her world (else kRefNotYours). PPB: hkpWorld::removeConstraint on the bare world (never the bhk route,
        // which looks for a bhkWorld). The wrapper stays yours and stays in its two bodies' bhk arrays: bring it back
        // with slot 07 (the re-add). The exe function behind it (0xAB1BA0) was read from the exe on 2026-10-03; it
        // first RAN in the game on 2026-10-04 (PPB's test tenant at rigWorldTestFreeze 2: 80 of 80 joints out and in
        // again on each of two rigs, none refused — §10 RECEIPTS). PPB checks its first bytes once and refuses with
        // kRefNotImplemented on a game image where they differ (nothing changed).
        virtual bool RemoveConstraint(std::uint32_t tenant, std::uint32_t actorFormId, void* bhkConstraint) = 0;  // 12
        // WINDOW. AddBody for `count` bodies in one call. Returns how many were added: it stops at the first refusal
        // (GetLastRefusal names it); bodies [0, returned) are in her world, the rest are untouched. Bodies that RETURN
        // keep the pose and the velocity they left with: seat them in the same window (slot 05).
        // ⚠ A rig with only part of its bodies in her world is stepped as it is, its bodies loose without their joints:
        // when this returns fewer than `count`, finish the rig or take it out again in the SAME window.
        virtual std::uint32_t AddBodies(std::uint32_t tenant, std::uint32_t actorFormId, std::uint32_t generation,
                                        void* const* bhkRigidBodies, std::uint32_t count) = 0;                    // 13
        // WINDOW. RefilterBody for `count` bodies in one call. Returns how many were asked again; it stops at the first
        // refusal.
        virtual std::uint32_t RefilterBodies(std::uint32_t tenant, std::uint32_t actorFormId, void* const* bhkRigidBodies,
                                             std::uint32_t count, std::uint32_t mode) = 0;                        // 14
        // WINDOW. ⚠ NEVER RUN in the game when this text was written (no tenant uses it yet; PPB's test tenant cannot
        // reach it: §10 RECEIPTS). "Copy THIS game-world body of mine in as a keyframed stand-in": for a rig that stays
        // in the GAME's world (a tail, the player's item) but must exist for her hosted rigs. on = true: `bhkRigidBody`
        // is a body YOU created and own (never one the engine owns: PPB's reference would keep it alive after its
        // object unloads) that is in HER game physics world right now (else kRefNotInGameWorld). Its shape must be ONE
        // capsule, a list of at most 32 capsules, or a box — anything else is refused (kRefBadShape; checked at the
        // call: keep its shape kind while it is mirrored). PPB lists it, takes its one reference on the wrapper, and
        // from its next stand-in update keeps a KEYFRAMED copy of it in her rig world — its shape and filter word read
        // from the source at every stand-in update (YOUR word: your pair rule decides what your hosted bodies do with
        // it; kind kStandInTenantMirror — while a HIGGS hand holds the source its copy may be listed as kStandInHeldObject),
        // driven to the source's pose one step ahead, PARKED (bit 14) while the source is more than 5 m from her
        // Spine2. It is a stand-in like PPB's own: on a frame PPB re-places it (the source jumped by PPB's jump test
        // for HER bodies, a frame with no update, an unpark) it is put ON the source first (§3, World::standIns).
        // It is NOT one of your `tenantBodies` (no vote, never moved by you: move the source). The mirror ENDS — the
        // copy is taken out — when you call it with on = false, when the source is no longer in her game physics world
        // (mirror it again when it is back), when your lease or her world ends. No notice for the end of a mirror: read
        // World::tenantMirrors.
        virtual bool MirrorBody(std::uint32_t tenant, std::uint32_t actorFormId, std::uint32_t generation,
                                void* bhkRigidBody, bool on) = 0;                                                 // 15
        // ── since v3 ── (⛔ a PPB whose GetVersion answers 2 has only slots 00-15: never call these two on it)
        // WINDOW. It RAN in the game on 2026-10-04 with PPB's test tenant (rigWorldTestFreeze 3) — ⚠ its SKIP path
        // has NEVER RUN: every body that test named was listed (§10 RECEIPTS). RemoveBody (slot 06) for `count`
        // bodies in one call — a rig that leaves her world at a freeze. EVERY body you name that PPB lists for you in
        // her world is taken out; one that is not listed (named twice, already out) is SKIPPED and the call goes on —
        // it never stops half way. Returns how many were taken out. Fewer than `count`: GetLastRefusal = kRefNotYours
        // means bodies were skipped and NONE of the bodies you named is in her world any more; any other value means
        // the call was refused as a whole (it returned 0, nothing changed). Joints leave PPB's list with either of
        // their bodies: bring them back with slot 07 / 17 when both bodies are in her world again.
        virtual std::uint32_t RemoveBodies(std::uint32_t tenant, std::uint32_t actorFormId, void* const* bhkRigidBodies,
                                           std::uint32_t count) = 0;                                              // 16
        // WINDOW. It RAN in the game on 2026-10-04 with PPB's test tenant (the thaw that follows rigWorldTestFreeze 3)
        // — ⚠ with RE-ADDs only: a FIRST add through this slot has NEVER RUN (§10 RECEIPTS). AddConstraint (slot 07)
        // for `count` joints in one call — a rig that returns at a thaw: AddBodies, then this, and the seat (slot 05)
        // in the same window. Each element holds the three pointers slot 07 takes; a first add and a RE-ADD may be
        // mixed. Returns how many were added: it stops at the first refusal (GetLastRefusal names it); joints
        // [0, returned) are in her world, the rest are untouched.
        // ⚠ A rig with only part of its joints in her world is stepped as it is: when this returns fewer than `count`,
        // finish the rig or take it out again in the SAME window.
        virtual std::uint32_t AddConstraints(std::uint32_t tenant, std::uint32_t actorFormId, std::uint32_t generation,
                                             const JointAdd* joints, std::uint32_t count) = 0;                    // 17
        // ── since v4 ── (⛔ a PPB whose GetVersion answers 3 has only slots 00-17: never call this one on it)
        // Any time (in the lane), like slot 09: no Havok work at the call; kept on YOUR lease on her (0 by default). YOUR FAR VOTE
        // for her: 1 = EVERY rig of yours on her is in its far level and meets only her own shapes - her core World Colliders
        // (kinds 0-2), the leg set (3), her breast collider (4), her NECK copy (5), the floor slab (11) and her hip weapon's copy
        // (a PPB stand-in with no kind) - and nothing else PPB keeps in her world; 0 = as before (the default). Values above 1
        // read as 1. false = refused (no lease on her - kRefNoLease; the lane - kRefWrongThread): nothing changed.
        // While EVERY tenant that holds a lease on her votes 1 and PPB's far park is on (a PPB switch - build on neither), PPB
        // PARKS what such rigs cannot meet: her arm (6), leg (14) and ragdoll-head (13) copies - since v5 also her limb World Colliders (15-17) - (`off` 1; §3 HER LIMB COPIES) and
        // what PPB keeps in her world outside this contract (the room around her, other NPCs, the player's body). KEPT: the rows
        // named above; her world keeps STEPPING (slot 09 decides that, not this slot), her origin is carried and shifted as
        // always, her World entry and her slot-10 listing stay. WHEN PPB ACTS: after the last tenant's frame function returned -
        // the SAME window (L6): a vote 0 cast in your frame function of frame N unparks in frame N's window, before frame N's
        // step - ALWAYS; a vote 1 parks in that window too, or a few frames later when several NPCs park at once (PPB destroys
        // at most one NPC's room per frame - its park queue; your far rigs ignore what is parked, nothing of yours waits for
        // it). THE RETURN: a vote 0 in frame N = in N's window every parked copy is put back
        // ON its source and what PPB took out is made again; vote 0 BEFORE your first rig leaves its far level (Havok
        // Patcher: in the frame its first rig asks near, 2 frames before that rig's far value ends) and every copy stands
        // when your rigs meet it again. A NEW GENERATION of her world (World::generation) sets every vote on her back to 0:
        // her world is built as before; vote again. ⚠ NEVER RUN in the game when this text was written (§10).
        virtual bool SetFarWanted(std::uint32_t tenant, std::uint32_t actorFormId, std::uint32_t farVote) = 0;   // 18
        // -- since v7 -- (a PPB whose GetVersion answers 6 or less has only slots 00-18: never call this one on it)
        // Any time (in the lane), like slots 09 / 18: no Havok work at the call; kept on YOUR lease on her (0 by default). YOUR HUG VOTE
        // for her: the OR of HugRegion bits (sec. 12) of the World Collider regions where a garment of yours that PPB HOSTS on her lies against
        // her body (a skirt over her hips and upper legs, a bodice over her waist ...), 0 = none. A call REPLACES your last vote; PPB acts on
        // the OR of every leaseholder's vote. Bits PPB does not know are ignored (named once in PPB.log). false = refused (no lease on her -
        // kRefNoLease; the lane - kRefWrongThread): nothing changed. WHAT PPB DOES (a PPB switch decides whether it acts or only logs): for a
        // voted region her World Collider rows are NOT grown over your garment by PPB's armour fit, and on kHugHips her hip band - her four upper-leg
        // rows (WcThighPart1 / Part2 R / L) and her waist side pair (WcSpine0Part2R / Part3L) - is FITTED to her naked outline (her pelvis' own rows,
        // WcCom and her butt rows, are not fitted: kHugButt / kHugTorso keep them from growing). The change lands like any resize of hers: after the window, her copies take
        // it at their next update (standInSerial moves when a listed kind changed). WHEN TO VOTE: when your hosted rig is built, its bits;
        // when it is removed or leaves her world, vote again without them. A NEW GENERATION of her world sets every vote on her back to 0:
        // vote again. Your vote never makes a stand-in collide or not (L3): it changes only the SIZE of her rows.
        virtual bool SetHugWanted(std::uint32_t tenant, std::uint32_t actorFormId, std::uint32_t hugMask) = 0;   // 19
        // -- since v7 (2026-11-28, PPB's B68) -- (a PPB whose GetVersion answers 6 or less has only slots 00-18: never call this one on it)
        // In the lane, outside your frame function (L7; like slot 01): YOUR PRE-STEP (sec. 13) - ONE function for all your leases, or nullptr to
        // withdraw it. A call REPLACES the last one. Legal only for a tenant registered with header version 7 or more (else kRefBadArgs). The answer
        // (PreStepAnswer): kPreStepStored = this PPB keeps it and does NOT call it (do your drive in your frame function, as today) · kPreStepLive =
        // PPB calls it from the NEXT frame on, for every world of hers you lease that steps, on that world's worker, right before its substeps ·
        // kPreStepRefused = nothing changed (GetLastRefusal: kRefBadArgs / kRefWrongThread). Withdrawn (nullptr): PPB stops calling it at the next
        // frame's start; your `user` is yours - PPB never frees or keeps it after the withdrawal. Ask again in every session (the answer is per PPB).
        // (said since v9) The answer is decided by PPB's switch alone (rwPreStepLive / rwPostStepLive, read straight off PPB_tuning.txt when PPB has not parsed
        // it yet), never by rigWorld or by the host being off at the call: a tenant may give it at kDataLoaded, before PPB's host is on.
        virtual std::uint32_t SetPreStep(std::uint32_t tenant, PreStepFn fn, void* user) = 0;                    // 20
        // -- since v8 (2026-12-11) -- (a PPB whose GetVersion answers 7 or less has only slots 00-20: never call this one on it)
        // WINDOW (inside your frame function, in a frame with kFrameHostOn); no Havok work at the call. YOUR HUG ROWS for her: the World Collider rows,
        // BY NAME (HugRow; sec. 14 lists the names per family), that a garment of yours PPB hosts on her RESTS on, each with how far inside her skin
        // its surface should sit. PPB COPIES the list at the call (it keeps nothing of your pointer) onto YOUR lease on her: none by default, none
        // again at a NEW generation of her world (send it again). A call REPLACES your last list; count 0 (rows may then be nullptr) = you ask
        // nothing for her. PPB acts on the UNION of every leaseholder's lists - a row named more than once takes the DEEPEST inset - and only while
        // its switch says so (else every list is recorded and named in PPB.log, nothing changes). PPB DECIDES the sizes (sec. 14): since candidate b
        // EVERY row of an adult family's table is a hug row (a child family has none) - a named row is never grown over what she wears and, where PPB
        // holds her naked outline, is fitted to it at the inset; every row nobody names keeps PPB's armour fit. A name her family's table does not
        // carry is ignored (named once in PPB.log). Slot 22 tells you what PPB did with your names. Slot 19 is unchanged; a row named here follows its
        // name. Your list never makes a stand-in collide or not and never changes a word or a tag (L3): only the SIZE of her rows.
        // false = refused, nothing changed: kRefNotInWindow / kRefHostOff (outside the window), kRefNoLease, kRefWrongThread, kRefBadArgs (rows
        // nullptr with count > 0; a tenant registered with header version 7 or less).
        virtual bool SetHugRows(std::uint32_t tenant, std::uint32_t actorFormId, const HugRow* rows, std::uint32_t count) = 0;   // 21
        // -- since v8 CANDIDATE b (2026-12-12) -- (a PPB whose GetVersion answers 7 or less has only slots 00-20; ⚠ a PPB built on the FIRST v8 candidate
        //    c753845e answers 8 and has only slots 00-21 - this call crashes it: call slot 22 only on a PPB whose PPB.log names THIS file's md5)
        // WINDOW (inside your frame function, in a frame with kFrameHostOn); no Havok work, nothing stored, no log line. THE HUG ECHO: what PPB DOES
        // NOW with YOUR slot-21 list on her (HugTaken; sec. 14 THE ECHO). PPB writes all 48 bytes of *out. A read of PPB's own records - ask whenever you
        // want to know (right after slot 21, in the same window, your new names are `waiting`: her next size check takes them; a fit lands later).
        // true = *out written (no lease on her is ANSWERED: kHugTakenNoLease). false = refused, *out untouched: kRefNotInWindow / kRefHostOff (outside the
        // window), kRefWrongThread, kRefBadArgs (out nullptr; a tenant registered with header version 7 or less).
        virtual bool GetHugRowsTaken(std::uint32_t tenant, std::uint32_t actorFormId, HugTaken* out) = 0;   // 22
        // -- since v9 (2026-12-23) -- (a PPB whose GetVersion answers 8 or less has only slots 00-22: never call this one on it)
        // In the lane, outside your frame function (like slots 01 / 20): YOUR AFTER-STEP (sec. 15 B) - ONE function for all your leases, or nullptr to withdraw
        // it. A call REPLACES the last one. Legal only for a tenant registered with header version 9 or more (else kRefBadArgs). The answer = slot 20's
        // (PreStepAnswer): kPreStepStored = this PPB keeps it and does NOT call it (do the work in your frame function, as on v8) · kPreStepLive = PPB calls it
        // from the NEXT frame on, for every world of hers you lease that steps, on that world's worker, right after her last substep · kPreStepRefused = nothing
        // changed (GetLastRefusal: kRefBadArgs / kRefWrongThread). The answer binds for the session. It needs no pre-step of yours and changes nothing of it.
        // The answer is decided by PPB's switch alone (rwPreStepLive / rwPostStepLive, read straight off PPB_tuning.txt when PPB has not parsed it yet), never by
        // rigWorld or by the host being off at the call: a tenant may give it at kDataLoaded, before PPB's host is on.
        virtual std::uint32_t SetPostStep(std::uint32_t tenant, PostStepFn fn, void* user) = 0;                  // 23
        // (append-only: later slots = another NPC's stand-ins in her world, the static world)
    };

    // ── 9. WHAT YOU MAY DO TO A HOSTED BODY, AND WHAT NEVER ────────────────────────────────────
    //   In the window, directly, on YOUR listed bodies: read the transform and velocity; set them; hard-keyframe a
    //   keyframed body; write your own constraint data (a rod's length, a malleable's strength); write the body's
    //   filter word (then slot 08 / 14 — Havok caches one decision per pair).
    //   NEVER on a body in a rig world: bhkRigidBody::SetMotionType · bhkRigidBody::setActivated · bhkWorld::AddConstraint
    //   / the bhk joint destroy · hkpWorld::addEntity / removeEntity / addConstraint yourself · a game world lock as
    //   protection (it protects nothing here) · any touch outside the window.
    //   A bare world has no game "joint repair" and no pre-step hook: what the game's world does to stretched joints
    //   does not run here.

    // ── 10. WHAT PPB GUARANTEES — AND WHAT IT DOES NOT ─────────────────────────────────────────
    //   GUARANTEED: your frame function is called on every frame PPB's frame callback runs while you are registered ·
    //   no step of any rig world between the entry and the return of your frame function · a world's pointer,
    //   generation and origin do not change inside the window · PPB never frees, re-labels or re-types a body of
    //   yours and moves it only by an origin SHIFT it reports · a `generation` never comes back · every refusal leaves
    //   her world exactly as it was (a batch call that returns fewer than `count` did part of its work: slots 13, 14,
    //   16 and 17 say what) · your pair rule is never called for a pair without one of your words · a frame PPB does
    //   not step in never carries kFrameSteps.
    //   NOT GUARANTEED: that a world exists or stays (always handle kWorldNone and both notices) · that PPB's frame
    //   callback runs at all (PPB without HIGGS, a loading screen, the open pause menu — MEASURED on 2026-10-04: then
    //   nothing of this interface runs and no rig world steps) · that `dt` is a usable frame time (read `flags`) ·
    //   that every stand-in kind stands, or that every body of a kind does (read `standIns` and GetStandIns: §3 HER
    //   LIMB COPIES) · where the floor slab's top is, or how large its box is (§3 THE FLOOR SLAB) · any PPB switch's
    //   value ·
    //   that her world has a worker thread of its own: PPB steps every private world (each NPC's breast world and each
    //   NPC's rig world) on a small pool of threads, several worlds one after the other on one thread when there are
    //   more worlds than threads. A step that does not come back before PPB's join deadline (5 s as compiled) is given
    //   up: EVERY world that thread was to step in that frame is abandoned (kNoticeWorldAbandoned for each rig world),
    //   not only the one that hung ·
    //   anything of the static world but the floor slab · other NPCs, loose objects, the player's own body in her world.
    //   PPB'S REFERENCES: one NiRefObject reference per body wrapper it ever listed or mirrored, never released; a joint
    //   wrapper it added stays in its two bodies' bhk constraint arrays. Both are small and bounded by what you create
    //   (PPB.log counts them every 10 s: `RIGWORLD LEFT (all, 10 s)`).
    //
    //   RECEIPTS — what has RUN in the game when this text was written (2026-10-04).
    //   ONE RUN: 2026-10-04 00:42-01:13, PPB.dll md5 8fee2138 — it carries the candidate text e41eefe9, whose binary
    //   contract is this file's; the source of its 18 slots is line for line the source of the PPB.dll first built
    //   with this text — with PPB's OWN TEST TENANT (it lives inside PPB.dll; PPB switches rigWorldTest,
    //   rigWorldTestHands, rigWorldTestFreeze, rigWorldTestBody): two followers at home, then outside among 25 other
    //   NPCs with a rig world, a door back in, a game load, the host switched off and on. In that run: 0 calls refused,
    //   0 faults, 0 abandoned worlds, 0 refused steps; 34 rig worlds built, up to 27 standing at once, on 6 worker
    //   threads.
    //   Per slot (RAN = it ran in that run):
    //     00 GetVersion ........ RAN once (it answered 3), on the interface object PPB hands its test directly.
    //                            ⚠ The 'PPRW' message and GetApiFunction have NEVER RUN: that handshake is first
    //                            exercised by a real second plugin (yours).
    //     01 RegisterTenant .... RAN               02 RequestWorld ...... RAN               03 ReleaseWorld ...... RAN
    //     04 GetWorld .......... RAN, outside the frame function; the test reads `state` and `why` only
    //     05 AddBody ........... RAN: a first add, and a body that left her world and returns
    //     06 RemoveBody ........ RAN
    //     07 AddConstraint ..... RAN: a first add, the RE-ADD after a thaw, the RE-ADD in place
    //     08 RefilterBody ...... NEVER RUN (the test re-filters through slot 14; PPB runs the same code per body for
    //                            both)
    //     09 SetStepWanted ..... RAN with `true` only: a `false` vote was never cast
    //     10 GetStandIns ....... RAN
    //     11 GetLastRefusal .... NEVER RUN: PPB's test calls it only after a refusal, and that run met none
    //     12 RemoveConstraint .. RAN (rigWorldTestFreeze 2): 80 of 80 joints out and in again, on each of two rigs
    //     13 AddBodies ......... RAN, at both thaws
    //     14 RefilterBodies .... RAN, both modes
    //     15 MirrorBody ........ NEVER RUN — and so neither kRefBadShape, kRefNotInGameWorld, kStandInTenantMirror nor
    //                            World::tenantMirrors
    //     16 RemoveBodies ...... RAN (rigWorldTestFreeze 3): 81 of 81 bodies out by ONE call, on each of two rigs. Every
    //                            body it named was listed: its SKIP path has NEVER RUN
    //     17 AddConstraints .... RAN at the thaw of a rig frozen at level 3: 80 of 80 joints by ONE call, on each of two
    //                            rigs. RE-ADDs only: a FIRST add through this slot has NEVER RUN
    //   ALSO RAN in that run: the frame function in the window (kFrameHostOn and kFrameSteps set) · WorldAt and
    //   worldStride · World::state, generation and originM as the test reads them · the pair rule, and PPB's own rule
    //   for her breast stand-in (L3) · kNoticeWorldGone (her 3D unloaded at a door, the game load, the host switched
    //   off) · on PPB's side an origin SHIFT (twice) and an origin CARRY (a door, a warp) — the test reads originM,
    //   not originEvent · a change of her physics world (the door back in: her stand-ins swapped, her world stayed) ·
    //   a game load (the two rig worlds destroyed, every lease ended, both built again after it) · pose writes on
    //   hosted bodies in the window · the test's hem on her leg stand-ins (kind 14, with PPB's rigWorldLegs 1 and
    //   rigWorldTestBody 1: it read kind 14's parts from GetStandIns) · the floor under a follower who was knocked
    //   down.
    //   NEVER RUN — a tenant runs them first: the 'PPRW' handshake · slots 08, 11 and 15 · a `false` vote · slot 16's
    //   skip path · a first add through slot 17 · every refusal (that run met none; the joint-wrapper check was not
    //   provoked) · World::standIns, willStep, substeps, lastStepUs, originEvent and originDeltaM as read by a tenant ·
    //   a filter word changed after the add · a rig that touches her ragdoll head copy (kind 13). On PPB's side:
    //   kNoticeWorldAbandoned (it needs a hung step) · a rig world that is born `building` and turns ready. Not
    //   printed by any line of that run: your frame function called with the host off, or in a frame PPB does not
    //   step (PPB's code makes both calls: §5).
    //   SEEN in that run, and now said in this text: her neck / arm / leg / head copies did not stand for seconds
    //   after every door and load (§3 HER LIMB COPIES) · a test chain ended under the thin floor box and stayed there
    //   (§3 THE FLOOR SLAB) · a test rig put back as it hung when it left stood inside her stand-ins (slot 05).
    //   BUILT AFTER THAT RUN — NOT YET RUN in the game when this text was written (PPB's stage 1b): PPB's test tenant
    //   SEATING its rig at a thaw, as slot 05 asks · the deep floor box, its change in place, PPB's forced floor jump
    //   and the `RIGWORLD FLOOR PUT` line · the floor's top following a wearer down (rigWorldFloorUnderHer) and its
    //   receipts · her limb copies posed from her drawn skeleton (rigWorldLimbPose) and the lines that measure it ·
    //   her core World Collider built on a kept offset. Ask PPB for those receipts on the channel.
    //   SINCE v4 (2026-10-31) - NEVER RUN in the game when this text was written: slot 18 SetFarWanted, a far park, its
    //   return, World::farWanted and World::standInSerial (PPB's `far1` build; its first run is PPB's `far1` test with a
    //   tenant that votes - Havok Patcher's DLL with slot 18). Ask PPB for those receipts on the channel.
    //   SINCE v5 (2026-11-15) - NEVER RUN with a tenant when this text was written: kinds 15 / 16 / 17 (no rig had read regions 4-6; the
    //   tenant builds its half after this text is FROZEN). PPB's own receipts of them: `WCPCW ... LIMBS`, `WCPCW ... offered ... limb`.

    // ── 11. INTEGER READERS — safe inside the pair rule ────────────────────────────────────────
    inline constexpr std::uint32_t LayerOf(std::uint32_t w) { return w & 0x7Fu; }
    inline constexpr std::uint32_t PartOf(std::uint32_t w)  { return (w >> 8) & 0x1Fu; }
    inline constexpr std::uint32_t GroupOf(std::uint32_t w) { return w >> 16; }
    inline constexpr bool IsOff(std::uint32_t w)            { return (w & (1u << 14)) != 0 || LayerOf(w) == 15u; }
    inline constexpr bool IsFloorWord(std::uint32_t w)      { return w == kFloorWord; }

    // -- 12. (since v7) THE HUG VOTE AND THE A / B COLLIDER TAGS ------------------------------------------------------------
    //   THE HUG REGIONS (slot 19): bit (1 << region) for her World Collider regions as PpbWorldColliderAPI.h numbers them, + the hip band.
    enum HugRegion : std::uint32_t {
        kHugHead      = 1u << 0,   // region 0 (part 19)
        kHugUpperBody = 1u << 1,   // region 1 (part 20): chest, ribs, upper back
        kHugTorso     = 1u << 2,   // region 2 (part 21): her waist and belly (Spine1 / Spine0 rows) AND her pelvis + butt (her COM rows: WcCom, WcButtR / L)
        kHugNeck      = 1u << 3,   // region 3 (part 22)
        kHugArms      = 1u << 4,   // region 4 (parts 11 / 16)
        kHugLegs      = 1u << 5,   // region 5 (part 12): her thighs AND calves below the hip band
        kHugFeet      = 1u << 6,   // region 6 (part 13)
        kHugHips      = 1u << 8,   // THE HIP BAND, FITTED to her naked outline: her four upper-leg rows (WcThighPart1 / Part2 R / L) + her waist side pair
                                   // (WcSpine0Part2R / Part3L). Her pelvis' own rows (WcCom, the butt rows) are not part of it (bit 2 / bit 12: kept from growing)
        // (since v7, 2026-11-28 - PPB's B68) THE FINER BITS: each = a part of an older bit; an older bit still covers both its parts
        kHugThighs    = 1u << 9,   // her THIGH rows only (region 5 without her calves)
        kHugCalves    = 1u << 10,  // her CALF rows only (region 5 without her thighs)
        kHugWaist     = 1u << 11,  // her WAIST + BELLY rows only (Spine0 / Spine1; region 2 without her pelvis + butt)
        kHugButt      = 1u << 12,  // her PELVIS + BUTT rows only (her COM rows: WcCom, WcButtR / L; region 2 without her waist)
        kHugKnown     = 0x1F7Fu,   // bits 0-6, 8 and 9-12 (bit 7: never written)
    };
    //   THE TAGS. Everything PPB keeps in her world is A unless it is B. In the WORD (for PPB's own bodies; read with the readers below):
    constexpr std::uint32_t kPartArmsB   = 16;   // her FOREARM + HAND World Colliders (B). Her upper-arm rows stay kPartArms 11 (A)
    constexpr std::uint32_t kPartTorsoB  = 17;   // torso / hip rows a PPB switch names B (none by default) - otherwise part 21 (A)
    constexpr std::uint32_t kPartWeapon  = 27;
    constexpr std::uint32_t kPartWeaponB = 31;   // the HOOK end of her hip / held weapon (B): a blade's hilt + guard + pommel, a mace's or axe's head
    constexpr std::uint32_t kPartLegsB   = 1;    // (PPB's B70) her top two THIGH rows a PPB switch names B (none by default) - otherwise part 12 (A, kPartLegs)
    //   In StandIn::tag (every listed stand-in, incl. her REAL body copies whose words stay her bodies' own, 1:1):
    enum Tag : std::uint32_t { kTagNone = 0, kTagA = 1, kTagB = 2 };
    enum Role : std::uint32_t {   // what the stand-in stands for (bits 8-15 of StandIn::tag)
        kRoleNone = 0, kRoleHead = 1, kRoleNeck = 2, kRoleUpperBody = 3, kRoleTorso = 4, kRoleUpperArm = 5, kRoleForearm = 6, kRoleHand = 7,
        kRoleThigh = 8, kRoleCalf = 9, kRoleFoot = 10, kRoleWeaponLong = 11, kRoleWeaponHook = 12, kRolePlayer = 13, kRoleFloor = 14,
    };
    inline constexpr std::uint32_t TagOf(std::uint32_t standInTag)  { return standInTag & 0x3u; }
    inline constexpr std::uint32_t RoleOf(std::uint32_t standInTag) { return (standInTag >> 8) & 0xFFu; }
    inline constexpr bool IsLeftOf(std::uint32_t standInTag)        { return (standInTag & (1u << 16)) != 0; }
    //   Word readers - INTEGER ONLY, safe inside the pair rule (L5):
    inline constexpr bool IsTagBWord(std::uint32_t w) {
        return LayerOf(w) == 56u && (PartOf(w) == kPartArmsB || PartOf(w) == kPartTorsoB || PartOf(w) == kPartWeaponB || PartOf(w) == kPartLegsB);
    }
    inline constexpr std::uint32_t BasePartOf(std::uint32_t w) {   // a B part -> the part its A twin carries (16 -> 11, 17 -> 21, 31 -> 27, 1 -> 12)
        return LayerOf(w) != 56u ? PartOf(w) : PartOf(w) == kPartArmsB ? 11u : PartOf(w) == kPartTorsoB ? 21u : PartOf(w) == kPartWeaponB ? kPartWeapon
             : PartOf(w) == kPartLegsB ? 12u : PartOf(w);
    }
    //   (PPB's B70) WHICH rows a PPB switch names B (wcHipTagB; none by default), each set in its OWN template beside its bone's main one (same bone,
    //   same pose): part 17 = her pelvis row / her waist side pair / her butt rows / her waist front row (a man: his COM rows / his Spine0 rows); part 1
    //   = her top two thigh rows (both sexes). Read the base part (BasePartOf) to know WHAT it is: 17 = torso + hips (21), 1 = legs (12).
    //   WHICH stand-ins carry a tag: EVERY listed one. Of her REAL body copies (kinds 5 / 6 / 13 / 14 - 1:1 words, so the tag lives only in
    //   StandIn::tag), kind 6's FOREARM + HAND pieces are kTagB (role forearm), kinds 5 / 13 / 14 and kind 6's UPPER ARMS kTagA.
    //   WHEN her world is tagged: the rule is GLOBAL - only while EVERY tenant REGISTERED with this PPB (not only those holding a lease on her:
    //   her templates stand in her NEIGHBOURS' worlds too, so one v6 tenant anywhere keeps every word v6) said header version 7 or more AND PPB's
    //   tag switch (rwTagB) is 1. PPB's DEV switch rwTagB 2 tags regardless (a preview for its own tests, never shipped). Untagged = every word is the v6 word (one part 11 for her whole arm rows, one part-27 body per weapon) and every
    //   StandIn::tag is 0. A change (a lease, a registration, the switch) re-labels PPB's own bodies IN PLACE in the window - their copies
    //   take the new word at their next update - and moves standInSerial. Read GetStandIns again when it moves, as always.
    //   WHAT YOU DO WITH A TAG (your rule, L3): e.g. a skirt that should not be squeezed by her own hand or her sword's hilt meets only A;
    //   a cape or hair meets A + B (as today). PPB never answers a pair for you and never says "collide".

    // -- 13. (since v7, 2026-11-28 - PPB's B68) THE TENANT PRE-STEP (slot 20) - ITS LAWS ------------------------------------------------
    //   WHERE: on PPB's PCW WORKER thread that steps her world, between PPB's start of that worker and its join, right before the world's n
    //   substeps of this frame, INSIDE the step's fault guard. ONE call per world per frame (not per substep), only for a world of hers you lease
    //   that steps this frame. The window (your frame function) of this frame has already run; the next one runs after the join.
    //   WHAT YOU MAY DO: on YOUR OWN listed bodies in THAT world (info->hkpWorld): read and set the transform and velocity, hard-keyframe a
    //   keyframed body, write your own constraint data (a rod's length, a malleable's strength); read YOUR OWN memory that your frame function
    //   wrote; read the stand-ins' Havok poses in that world (read only).
    //   NEVER: any game / engine object (a node, a form, a game Havok world, a game body), any SKSE / Papyrus / HIGGS / PLANCK / Havok Converter
    //   App call, ANY slot of this interface, a log line, a lock or a wait, an allocation, a body or constraint added or removed, a refilter, a
    //   motion-type change, another NPC's world, a world you do not lease. Integer-or-float maths on your own data and those Havok calls only (L5's
    //   pair rule still answers integers only). Return quickly: your pre-step adds to that worker's list (master: one worker's list <= 5-7 ms).
    //   A FAULT inside it is not survived: PPB writes one critical line and the game crashes with a log (PPB's rule for every worker step).
    //   THE DATA: your frame function writes what the pre-step needs (her copies' targets, your drive's inputs) into YOUR memory; the pre-step
    //   reads it - W1: the frame thread never touches a world its worker steps, the worker never touches the game.
    //   LIFETIME: from the frame after PPB answered kPreStepLive until you withdraw it (slot 20 with nullptr) - PPB stops at the next frame's
    //   start - or the process ends. A game load ends every lease, not the registration: after the load, your pre-step is called again for the
    //   worlds you lease again. A v6 tenant (or one that never calls slot 20) is never called and sees nothing new.

}
