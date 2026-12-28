// ─────────────────────────────────────────────────────────────────────────────
// PpbApi.cpp — the PPB touch API engine (consumer contract: PpbTouchAPI.h).
//
// FIVE VARIABLES, per contact (user spec 2026-07-30):
//   WHO      the touched NPC (FormID → Actor)
//   WHERE    the named capsule (slot.child → the 107-name map, side-prefixed)
//   BY WHO   the toucher — revision 1: always the player (NPC touchers later)
//   WITH     FINGER / PALM / FIST / HAND / GRAB / WEAPON:<name> / OBJECT:<name>
//   DURATION seconds since the contact began
//
// DESIGN RULES
// * Pure geometry: point-to-capsule-surface distance on bodies PPB owns. No Havok
//   contact listeners, no physics cost, and the self-touch false positive (an NPC's
//   own hair capsules brushing her body) is STRUCTURALLY impossible — her garments
//   are never probe sources, only the player's hands/weapon/objects are.
// * Contact identity = (actor, wand, source class). The capsule under the probe
//   updates live while sliding, but the contact — and its duration — survives the
//   slide. Consumers who want per-part dwell time their own (VRTE does).
// * Everything runs on the MAIN thread (pre-drive roster + HIGGS frame callback);
//   Papyrus natives read a 4-deep snapshot rotation (the TargetBuf pattern).
// * Two-level culling keeps the scan cheap: actor cull (any probe within reach),
//   then slot cull (child 0 read stands proxy for the slot), then children.
// ─────────────────────────────────────────────────────────────────────────────

#include "PpbApi.h"
#include "YoungRace.h"
#include "PpbTouchAPI.h"
#include "CapFix.h"          // GrabDiag::ReadCapsuleWorldUSide / SlotHasLeftTwin / SlotLabel / SlotLiveChildren
#include "Diag.h"
#include "HandBox.h"         // HandBox::TipWorldU / BoxCenterWorldU
#include "NpcFingerTest.h"   // NpcFinger::PartName / WeaponPointU
#include "Interop.h"         // Interop::GetHiggs
#include "HiggsInterface.h"  // IsHoldingObject / GetGrabbedObject
#include "DismemberGuard.h"  // IsExcluded — dismember-touched actors are outside every per-actor system
#include "Orifice.h"         // Orifice::Openness / NoteMouthStage — the orifice drive
#include "Tuning.h"          // ObjectHold::Api* knobs
#include "CapsuleDescriptor.h"
#include "breast/Softbody.h"
#include "BodyPartSurface.h"
#include "TouchSurface.h"
#include "EyeTouch.h"
#include "StrandRule.h"
#include "shlong/HavokShlong.h"
#include "pelvis/HavokPelvis.h"
#include <array>
#include <string>
#include "DressGate.h"
#include "FluidRule.h"
#include "ChokeRule.h"
#include "MouthGateRule.h"
#include "RE/H/hkpConvexVerticesShape.h"
#include "Ini.h"
#include "TouchWordRule.h"
#include "MouthStageRule.h"
#include "PPBHook.h"
#include "PushStep.h"
#include "SceneGate.h"
#ifndef PPB_TOUCH_API_MD5
#    define PPB_TOUCH_API_MD5 "unknown (configure with CMake)"
#endif

#include <atomic>
#include <chrono>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace logger = SKSE::log;

namespace {

    using PPBAPI::PpbTouchContact;

    // ── constants ───────────────────────────────────────────────────────────
    constexpr int   kMaxRoster    = 8;    // driven actors considered per frame
    constexpr int   kMaxContacts  = 32;   // live contact table (≤ 6 sources × apiMaxActors)
    constexpr int   kMaxPartAcc   = 32;
    constexpr int   kMaxCallbacks = 8;
    constexpr int   kSlots        = 12;
    constexpr float kActorCullU   = 160.f;  // probe→actor-center reach gate (arm + weapon)
    constexpr float kSlotCullU    = 60.f;   // probe→slot-child0 gate before reading children

    inline std::uint64_t NowMs() {
        return (std::uint64_t)std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count();
    }

    inline float SegPointDistU(const float a[3], const float b[3], const float p[3]) {
        const float ab[3] = { b[0]-a[0], b[1]-a[1], b[2]-a[2] };
        const float ap[3] = { p[0]-a[0], p[1]-a[1], p[2]-a[2] };
        const float len2 = ab[0]*ab[0] + ab[1]*ab[1] + ab[2]*ab[2];
        float t = len2 > 1e-8f ? (ap[0]*ab[0] + ap[1]*ab[1] + ap[2]*ab[2]) / len2 : 0.f;
        t = t < 0.f ? 0.f : (t > 1.f ? 1.f : t);
        const float dx = p[0]-(a[0]+ab[0]*t), dy = p[1]-(a[1]+ab[1]*t), dz = p[2]-(a[2]+ab[2]*t);
        return std::sqrt(dx*dx + dy*dy + dz*dz);
    }

    // ══ CAPSULE-SEGMENT vs ORIENTED BOX (2026-09-03) ════════════════════════════════════════════
    // The distance a held item's REAL collision shape is from one of her capsules. Signed: negative
    // means the capsule axis is inside the box, and the magnitude is how deep — the same convention
    // every other probe here uses, so nothing downstream needs to know which probe answered.
    //
    // Method: push the capsule segment into the box's own frame and solve segment-vs-AABB there.
    // The box rotation is orthonormal, so its inverse is its transpose — six dot products, no
    // matrix inversion. Then minimise over the segment: the unsigned distance to a convex set is
    // convex along an affine path, so a ternary search converges on the GLOBAL minimum with no
    // local-minimum risk (a plain "sample the two endpoints" misses a mid-segment contact, which
    // is exactly the case that matters — an armour edge crossing her chest).
    inline float PtAabbSdU(const float p[3], const float h[3]) {
        float d[3], o[3];
        for (int i = 0; i < 3; ++i) { d[i] = std::fabs(p[i]) - h[i]; o[i] = d[i] > 0.f ? d[i] : 0.f; }
        const float ol = std::sqrt(o[0]*o[0] + o[1]*o[1] + o[2]*o[2]);
        // outside -> true euclidean distance; inside -> the least-negative face depth
        return ol > 0.f ? ol : (std::max)(d[0], (std::max)(d[1], d[2]));
    }
    inline float SegObbDistU(const float a[3], const float b[3],
                             const float c[3], const float R[9], const float h[3])
    {
        // world -> box-local. R's ROWS are the box axes, so the transpose is an axis-wise dot.
        float la[3], lb[3];
        const float da[3] = { a[0]-c[0], a[1]-c[1], a[2]-c[2] };
        const float db[3] = { b[0]-c[0], b[1]-c[1], b[2]-c[2] };
        for (int i = 0; i < 3; ++i) {
            la[i] = R[0*3+i]*da[0] + R[1*3+i]*da[1] + R[2*3+i]*da[2];
            lb[i] = R[0*3+i]*db[0] + R[1*3+i]*db[1] + R[2*3+i]*db[2];
        }
        const auto at = [&](float t, float o[3]) {
            for (int i = 0; i < 3; ++i) o[i] = la[i] + (lb[i] - la[i]) * t;
        };
        // unsigned distance, the quantity that is convex in t (the signed one is not)
        const auto gU = [&](float t) {
            float p[3]; at(t, p);
            float o[3];
            for (int i = 0; i < 3; ++i) { const float d = std::fabs(p[i]) - h[i]; o[i] = d > 0.f ? d : 0.f; }
            return std::sqrt(o[0]*o[0] + o[1]*o[1] + o[2]*o[2]);
        };
        float lo = 0.f, hi = 1.f;
        for (int k = 0; k < 24; ++k) {                 // ~1e-7 on [0,1]
            const float m1 = lo + (hi - lo) / 3.f, m2 = hi - (hi - lo) / 3.f;
            if (gU(m1) <= gU(m2)) hi = m2; else lo = m1;
        }
        float p[3]; at((lo + hi) * 0.5f, p);
        float best = PtAabbSdU(p, h);
        // ⚠ Penetration guard: once the axis is inside, gU is flat at 0 over an interval and the
        // ternary search lands anywhere in it, so the reported DEPTH would be arbitrary. Sampling
        // the ends and the middle makes the depth honest and monotone. Cheap: three evaluations.
        const float ts[3] = { 0.f, 0.5f, 1.f };
        for (float t : ts) { at(t, p); const float s = PtAabbSdU(p, h); if (s < best) best = s; }
        return best;
    }

    // Closest distance between two segments (Ericson, clamped) — the weapon-blade probe.
    inline float SegSegDistU(const float p1[3], const float q1[3],
                             const float p2[3], const float q2[3])
    {
        const float d1[3] = { q1[0]-p1[0], q1[1]-p1[1], q1[2]-p1[2] };
        const float d2[3] = { q2[0]-p2[0], q2[1]-p2[1], q2[2]-p2[2] };
        const float r[3]  = { p1[0]-p2[0], p1[1]-p2[1], p1[2]-p2[2] };
        const float A = d1[0]*d1[0] + d1[1]*d1[1] + d1[2]*d1[2];
        const float E = d2[0]*d2[0] + d2[1]*d2[1] + d2[2]*d2[2];
        const float F = d2[0]*r[0] + d2[1]*r[1] + d2[2]*r[2];
        float sN = 0.f, tN = 0.f;
        if (A <= 1e-8f && E <= 1e-8f) {
            // both degenerate: point-point
        } else if (A <= 1e-8f) {
            tN = F / E; tN = tN < 0.f ? 0.f : (tN > 1.f ? 1.f : tN);
        } else {
            const float C = d1[0]*r[0] + d1[1]*r[1] + d1[2]*r[2];
            if (E <= 1e-8f) {
                sN = -C / A; sN = sN < 0.f ? 0.f : (sN > 1.f ? 1.f : sN);
            } else {
                const float B = d1[0]*d2[0] + d1[1]*d2[1] + d1[2]*d2[2];
                const float den = A * E - B * B;
                sN = den > 1e-8f ? (B * F - C * E) / den : 0.f;
                sN = sN < 0.f ? 0.f : (sN > 1.f ? 1.f : sN);
                tN = (B * sN + F) / E;
                if (tN < 0.f)      { tN = 0.f; sN = -C / A; }
                else if (tN > 1.f) { tN = 1.f; sN = (B - C) / A; }
                sN = sN < 0.f ? 0.f : (sN > 1.f ? 1.f : sN);
            }
        }
        const float c1[3] = { p1[0]+d1[0]*sN, p1[1]+d1[1]*sN, p1[2]+d1[2]*sN };
        const float c2[3] = { p2[0]+d2[0]*tN, p2[1]+d2[1]*tN, p2[2]+d2[2]*tN };
        const float dx = c1[0]-c2[0], dy = c1[1]-c2[1], dz = c1[2]-c2[2];
        return std::sqrt(dx*dx + dy*dy + dz*dz);
    }

    // ── per-frame roster (OnPreDrive fills, OnFrame consumes — same frame only) ──
    struct RosterEntry { RE::Actor* actor; std::uint32_t id; float d2; };
    RosterEntry g_roster[kMaxRoster];
    int         g_rosterN = 0;

    // ── probe sources this tick ─────────────────────────────────────────────
    // 2026-08-23: kClsGenital joins as a 4th source — the player's own genitals are simply
    // one more thing that can touch, scanned and reported exactly like hand/weapon/object.
    // 2026-09-03: kClsHead joins as a 5th source — the player's own head is simply one more
    // thing that can touch, scanned and reported exactly like hand/weapon/object/genital.
    enum SourceClass : int { kClsHand = 0, kClsWeapon = 1, kClsObject = 2, kClsGenital = 3,
                             kClsHead = 4, kClsCount = 5 };
    struct Probe {
        bool  live = false;
        bool  seg  = false;  // true: the probe is the SEGMENT p->q (weapon blade axis)
        float p[3]{};        // probe point (or segment start), world game units
        float q[3]{};        // segment end (seg only)
        float pad  = 0.f;    // extra surface (object bound radius / weapon capsule radius)
        char  name[48]{};    // weapon/object base name
        // ★ 2026-09-03: the held object's REAL collision box. When set, this OUTRANKS both seg
        // and point — it is the only description that is honest about a big item, and `pad` is
        // forced to 0 because a true box needs no inflation.
        bool  box  = false;
        float bc[3]{};       // box centre, world game units
        float bR[9]{};       // row-major world rotation of the box frame
        float bh[3]{};

        bool          mgAccept   = false;
        int           mgCrit     = 0, mgWhy = 0, mgFormType = -1;
        unsigned int  mgFormId   = 0;
        float         mgAvgU     = -1.f;
        bool          mgBox      = false;
        float         mgBh[3]{};
        char          mgKind[24]{};
        float         mgHullU    = -1.f;
        float         mgBoxAvgU  = -1.f;
    };

    constexpr int   kHullV = 128, kHullP = 256;
    constexpr float kHavokToSkyrim = 1.0f / 0.0142875f;
    constexpr float kHullNearU = 8.f;
    struct HullProbe {
        int   n = 0, np = 0;
        float v[kHullV][3]{};
        float pl[kHullP][4]{};
        float rad = 0.f;
    };
    inline bool HeldOwnShapeOn() { return !(ObjectHold::g_tune.heldOwnShape <= 0.5f); }

    inline bool HeldHullSizeOn() { return !(ObjectHold::g_tune.heldHullSize <= 0.5f); }
    inline bool HeldHullLineOn() { return !(ObjectHold::g_tune.heldHullLine <= 0.5f); }
    inline bool HeldHullPlaneFitOn() { return !(ObjectHold::g_tune.heldHullPlaneFit <= 0.5f); }
    namespace HullMath {
        inline float D3(const float a[3], const float b[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
        struct Spx { float p[4][3]; int k = 0; };

        inline bool Near(Spx& s, float o[3]) {
            auto set1 = [&](int i) { for (int j = 0; j < 3; ++j) { s.p[0][j] = s.p[i][j]; o[j] = s.p[0][j]; } s.k = 1; };
            if (s.k == 1) { for (int j = 0; j < 3; ++j) o[j] = s.p[0][j]; return true; }
            if (s.k == 2) {
                float ab[3]; for (int j = 0; j < 3; ++j) ab[j] = s.p[1][j] - s.p[0][j];
                const float l2 = D3(ab, ab), t = l2 > 1e-20f ? -D3(s.p[0], ab) / l2 : 0.f;
                if (t <= 0.f) { set1(0); return true; }
                if (t >= 1.f) { set1(1); return true; }
                for (int j = 0; j < 3; ++j) o[j] = s.p[0][j] + t * ab[j];
                return true;
            }
            if (s.k == 3) {
                const float *a = s.p[0], *b = s.p[1], *c = s.p[2];
                float ab[3], ac[3], ap[3], bp[3], cp[3];
                for (int j = 0; j < 3; ++j) { ab[j] = b[j] - a[j]; ac[j] = c[j] - a[j]; ap[j] = -a[j]; bp[j] = -b[j]; cp[j] = -c[j]; }
                const float d1 = D3(ab, ap), d2 = D3(ac, ap);
                if (d1 <= 0.f && d2 <= 0.f) { set1(0); return true; }
                const float d3 = D3(ab, bp), d4 = D3(ac, bp);
                if (d3 >= 0.f && d4 <= d3) { set1(1); return true; }
                const float vc = d1 * d4 - d3 * d2;
                if (vc <= 0.f && d1 >= 0.f && d3 <= 0.f) { const float v = d1 / (d1 - d3); for (int j = 0; j < 3; ++j) o[j] = a[j] + v * ab[j]; s.k = 2; return true; }
                const float d5 = D3(ab, cp), d6 = D3(ac, cp);
                if (d6 >= 0.f && d5 <= d6) { set1(2); return true; }
                const float vb = d5 * d2 - d1 * d6;
                if (vb <= 0.f && d2 >= 0.f && d6 <= 0.f) { const float w = d2 / (d2 - d6); for (int j = 0; j < 3; ++j) { o[j] = a[j] + w * ac[j]; s.p[1][j] = c[j]; } s.k = 2; return true; }
                const float va = d3 * d6 - d5 * d4;
                if (va <= 0.f && (d4 - d3) >= 0.f && (d5 - d6) >= 0.f) {
                    const float w = (d4 - d3) / ((d4 - d3) + (d5 - d6));
                    for (int j = 0; j < 3; ++j) { o[j] = b[j] + w * (c[j] - b[j]); s.p[0][j] = b[j]; s.p[1][j] = c[j]; }
                    s.k = 2; return true;
                }
                const float den = 1.f / (va + vb + vc), v = vb * den, w = vc * den;
                for (int j = 0; j < 3; ++j) o[j] = a[j] + ab[j] * v + ac[j] * w;
                return true;
            }

            static const int F[4][4] = { { 0, 1, 2, 3 }, { 0, 1, 3, 2 }, { 0, 2, 3, 1 }, { 1, 2, 3, 0 } };
            float best = 1e30f, bo[3]{}; Spx bs; bool any = false;
            for (int f = 0; f < 4; ++f) {
                const float *a = s.p[F[f][0]], *b = s.p[F[f][1]], *c = s.p[F[f][2]], *d = s.p[F[f][3]];
                float ab[3], ac[3], n[3], ad[3];
                for (int j = 0; j < 3; ++j) { ab[j] = b[j] - a[j]; ac[j] = c[j] - a[j]; ad[j] = d[j] - a[j]; }
                n[0] = ab[1] * ac[2] - ab[2] * ac[1]; n[1] = ab[2] * ac[0] - ab[0] * ac[2]; n[2] = ab[0] * ac[1] - ab[1] * ac[0];
                const float so = -D3(n, a), sd = D3(n, ad);
                if (!(so * sd < 0.f)) continue;
                any = true;
                Spx t; t.k = 3; for (int j = 0; j < 3; ++j) { t.p[0][j] = a[j]; t.p[1][j] = b[j]; t.p[2][j] = c[j]; }
                float q[3]; Near(t, q);
                const float d2 = D3(q, q);
                if (d2 < best) { best = d2; for (int j = 0; j < 3; ++j) bo[j] = q[j]; bs = t; }
            }
            if (!any) {
                float e1[3], e2[3], e3[3];
                for (int j = 0; j < 3; ++j) { e1[j] = s.p[1][j] - s.p[0][j]; e2[j] = s.p[2][j] - s.p[0][j]; e3[j] = s.p[3][j] - s.p[0][j]; }
                const float vol = e1[0] * (e2[1] * e3[2] - e2[2] * e3[1]) - e1[1] * (e2[0] * e3[2] - e2[2] * e3[0]) + e1[2] * (e2[0] * e3[1] - e2[1] * e3[0]);
                const float sc  = D3(e1, e1) + D3(e2, e2) + D3(e3, e3);
                if (!(std::fabs(vol) <= 1e-6f * sc * std::sqrt(sc))) { o[0] = o[1] = o[2] = 0.f; return false; }
                for (int f = 0; f < 4; ++f) {
                    Spx t; t.k = 3;
                    for (int j = 0; j < 3; ++j) { t.p[0][j] = s.p[F[f][0]][j]; t.p[1][j] = s.p[F[f][1]][j]; t.p[2][j] = s.p[F[f][2]][j]; }
                    float q[3]; Near(t, q);
                    const float d2 = D3(q, q);
                    if (d2 < best) { best = d2; for (int j = 0; j < 3; ++j) bo[j] = q[j]; bs = t; }
                }
            }
            s = bs; for (int j = 0; j < 3; ++j) o[j] = bo[j];
            return true;
        }

        inline float SegCornersU(const float a[3], const float b[3], const float (*a_v)[3], int n) {
            auto sup = [&](const float d[3], float w[3]) {
                const float* sa = D3(a, d) >= D3(b, d) ? a : b;
                int bi = 0; float bm = 1e30f;
                for (int i = 0; i < n; ++i) { const float m = D3(a_v[i], d); if (m < bm) { bm = m; bi = i; } }
                for (int j = 0; j < 3; ++j) w[j] = sa[j] - a_v[bi][j];
            };
            Spx s; float x[3];
            for (int j = 0; j < 3; ++j) x[j] = a[j] - a_v[0][j];
            for (int j = 0; j < 3; ++j) s.p[0][j] = x[j];
            s.k = 1;
            for (int it = 0; it < 64; ++it) {
                const float x2 = D3(x, x);
                if (x2 < 1e-12f) return 0.f;
                const float nd[3] = { -x[0], -x[1], -x[2] };
                float w[3]; sup(nd, w);
                if (x2 - D3(x, w) <= 1e-6f * x2 + 1e-10f) break;
                bool dup = false;
                for (int i = 0; i < s.k && !dup; ++i) dup = s.p[i][0] == w[0] && s.p[i][1] == w[1] && s.p[i][2] == w[2];
                if (dup) break;
                for (int j = 0; j < 3; ++j) s.p[s.k][j] = w[j];
                ++s.k;
                if (!Near(s, x)) return 0.f;
            }
            return std::sqrt(D3(x, x));
        }

        inline float SegPlanesU(const float a[3], const float b[3], const float (*a_pl)[4], int np) {
            auto f = [&](float t) {
                float p[3]; for (int j = 0; j < 3; ++j) p[j] = a[j] + t * (b[j] - a[j]);
                float m = -1e30f;
                for (int i = 0; i < np; ++i) { const float d = D3(a_pl[i], p) + a_pl[i][3]; if (d > m) m = d; }
                return m;
            };
            float lo = 0.f, hi = 1.f;
            for (int k = 0; k < 30; ++k) { const float m1 = lo + (hi - lo) / 3.f, m2 = hi - (hi - lo) / 3.f; if (f(m1) <= f(m2)) hi = m2; else lo = m1; }
            return (std::min)(f(0.5f * (lo + hi)), (std::min)(f(0.f), f(1.f)));
        }

        inline float SegHullSdU(const float a[3], const float b[3], const float (*a_v)[3], int n, const float (*a_pl)[4], int np, float rad) {
            const float g = SegCornersU(a, b, a_v, n);
            if (g > 0.f) return g - rad;
            const float d = SegPlanesU(a, b, a_pl, np);
            return d - rad;
        }
    }
    namespace HullCut {

        struct Cut { bool ok = false; float p[3]{}, q[3]{}, r = 0.f, thickU = -1.f, lenU = 0.f; };
        inline Cut Of(const float a_c[3], const float a_e[3], const float (*a_v)[3], int n, float a_rad) {
            Cut o;
            if (!a_c || !a_e || !a_v || n < 4 || !(a_rad >= 0.f) || !(a_rad < 5.f) || !std::isfinite(a_c[0] + a_c[1] + a_c[2])) return o;
            const float el = std::sqrt(a_e[0] * a_e[0] + a_e[1] * a_e[1] + a_e[2] * a_e[2]);
            if (!(el > 0.5f && el < 1.5f)) return o;
            const float e[3] = { a_e[0] / el, a_e[1] / el, a_e[2] / el };
            float tmin = 1e30f, tmax = -1e30f, r2 = 0.f;
            for (int i = 0; i < n; ++i) {
                const float d[3] = { a_v[i][0] - a_c[0], a_v[i][1] - a_c[1], a_v[i][2] - a_c[2] };
                if (!std::isfinite(d[0] + d[1] + d[2])) return o;
                const float t    = d[0] * e[0] + d[1] * e[1] + d[2] * e[2];
                const float rr   = d[0] * d[0] + d[1] * d[1] + d[2] * d[2] - t * t;
                if (t < tmin) tmin = t;
                if (t > tmax) tmax = t;
                if (rr > r2) r2 = rr;
            }
            const float rv = std::sqrt(r2 > 0.f ? r2 : 0.f), r = rv + a_rad, lo = tmin - a_rad, hi = tmax + a_rad;
            if (!std::isfinite(r) || !std::isfinite(lo) || !std::isfinite(hi) || !(r > 0.f) || !(hi >= lo)) return o;

            float a = 1e30f, b = -1e30f;
            for (int i = 0; i < n; ++i) {
                const float d[3] = { a_v[i][0] - a_c[0], a_v[i][1] - a_c[1], a_v[i][2] - a_c[2] };
                const float t    = d[0] * e[0] + d[1] * e[1] + d[2] * e[2];
                const float rr   = d[0] * d[0] + d[1] * d[1] + d[2] * d[2] - t * t;
                const float s    = std::sqrt((std::max)(0.f, r2 - (rr > 0.f ? rr : 0.f)));
                a = (std::min)(a, t + s);
                b = (std::max)(b, t - s);
            }
            if (!(b > a)) a = b = 0.5f * (a + b);
            if (!std::isfinite(a) || !std::isfinite(b)) return o;
            for (int k = 0; k < 3; ++k) { o.p[k] = a_c[k] + e[k] * a; o.q[k] = a_c[k] + e[k] * b; }
            o.r = r; o.thickU = 2.f * r; o.lenU = hi - lo; o.ok = true;
            return o;
        }

        constexpr float kPlaneFitU = 2.f;
        inline bool PlaneFitOk(float a_top) { return std::isfinite(a_top) && a_top < kPlaneFitU && a_top > -kPlaneFitU; }
    }
    static constexpr int kSlabBox  = 4;
    static constexpr int kHandBoxN = 5;
    struct HandProbes {
        Probe boxes[kHandBoxN];   // box 4 is a BOX probe (bc/bR/bh); 0..3 are points
        Probe weapon;
        Probe object;
        bool  curled = false;   // index distal tip near the palm plate = fist
        float curlDistU = -1.f; // measured tip->palm distance (calibration receipt for apiLog)
        // VRIK live finger pose (0 = closed .. 1 = open); -1 = VRIK absent. THE authoritative
        // gesture source (user 2026-07-30: "my hand are in a fist or with the index sticking
        // out cause im pushing certain button on the controller — a check on that is all
        // that is needed") — geometry could not discriminate (constant curl, see below).
        float vrikIndex = -1.f;
        float vrikMiddle = -1.f;
        // The actor this hand is HIGGS-grabbing (0 = none). Set even though grabbing an
        // actor never fills hp.object — ScanActor uses it to MUTE THE WEAPON vs the grabbed
        // actor: a hand holding her leg cannot also be "stabbing" her with the axe riding
        // that same grip (2026-07-31, user-caught: leg held in the axe hand while the other
        // hand tested — the axe reported cervix -16.9u for 13.6s, pure phantom).
        std::uint32_t grabActorId = 0;
        int  heldSlot = -1;
        bool heldLeft = false;
        int lastViaBox = -1;    // diagnostic: which of the 5 boxes led this hand's latest hit (apiLog hv=)
        HullProbe hull;
        HullCut::Cut hullCut;
    };
    HandProbes g_hp[2];

    inline float ObjBoxOrHullU(const HandProbes& hp, const float a[3], const float b[3], RE::Actor* a_her) {
        const float box = SegObbDistU(a, b, hp.object.bc, hp.object.bR, hp.object.bh);
        if (hp.hull.n < 4 || box > kHullNearU) return box;
        auto* const you = RE::PlayerCharacter::GetSingleton();
        if (!a_her || !you || PpbApi::IsExcludedActor(a_her) || PpbApi::IsExcludedActor(you)) return box;
        return HullMath::SegHullSdU(a, b, hp.hull.v, hp.hull.n, hp.hull.pl, hp.hull.np, hp.hull.rad);
    }

    void HullRead(bool a_left, HullProbe& h) {
        h.n = h.np = 0;
        h.rad = 0.f;
        auto* hig = Interop::GetHiggs();
        auto* ni  = hig ? hig->GetGrabbedRigidBody(a_left) : nullptr;
        if (!ni) return;
        auto* hkp = *reinterpret_cast<RE::hkpRigidBody**>(reinterpret_cast<std::uintptr_t>(ni) + 0x10);
        if (!hkp || (reinterpret_cast<std::uintptr_t>(hkp) & 7) != 0) return;
        auto* col = hkp->GetCollidableRW();
        const RE::hkpShape* sh = col ? col->shape : nullptr;
        if (!sh || (reinterpret_cast<std::uintptr_t>(sh) & 7) != 0) return;
        static std::uintptr_t s_vt = 0;
        if (!s_vt) s_vt = REL::Relocation<std::uintptr_t>{ RE::VTABLE_hkpConvexVerticesShape[0] }.address();
        static const RE::hkpShape* s_said[2] = { nullptr, nullptr };
        const int hand = a_left ? 1 : 0;
        const bool first = s_said[hand] != sh;
        s_said[hand] = sh;
        if (*reinterpret_cast<const std::uintptr_t*>(sh) != s_vt) {
            if (first) logger::info("HELD OWN SHAPE PROBE {}: its shape (Havok type {}) is not a single hull - the touch probe measures to its BOX, as before", a_left ? "L" : "R", static_cast<int>(sh->type));
            return;
        }
        const auto* cv = static_cast<const RE::hkpConvexVerticesShape*>(sh);
        const int n = cv->numVertices, np = static_cast<int>(cv->planeEquations.size());
        const char* no = nullptr;
        if (n < 4 || n > kHullV || cv->rotatedVertices.size() < (n + 3) / 4 || !cv->rotatedVertices.data()) no = "its corners are not readable (4 to 128)";
        else if (np < 4 || np > kHullP || !cv->planeEquations.data()) no = "its face planes are not readable (4 to 256)";
        float R[9], t[3];
        if (!no) {
            alignas(16) float tt[4], c0[4], c1[4], c2[4];
            const auto& ms = hkp->motion.motionState.transform;
            _mm_store_ps(tt, ms.translation.quad);
            _mm_store_ps(c0, ms.rotation.col0.quad);
            _mm_store_ps(c1, ms.rotation.col1.quad);
            _mm_store_ps(c2, ms.rotation.col2.quad);
            for (int i = 0; i < 3; ++i) { t[i] = tt[i]; R[i * 3 + 0] = c0[i]; R[i * 3 + 1] = c1[i]; R[i * 3 + 2] = c2[i]; }
            for (int i = 0; i < n; ++i) {
                const auto& f = cv->rotatedVertices.data()[i / 4];
                alignas(16) float x[4], y[4], z[4];
                _mm_store_ps(x, f.x.quad);
                _mm_store_ps(y, f.y.quad);
                _mm_store_ps(z, f.z.quad);
                const float l[3] = { x[i & 3], y[i & 3], z[i & 3] };
                for (int k = 0; k < 3; ++k) h.v[i][k] = (R[k * 3 + 0] * l[0] + R[k * 3 + 1] * l[1] + R[k * 3 + 2] * l[2] + t[k]) * kHavokToSkyrim;
            }
            for (int i = 0; i < np; ++i) {
                alignas(16) float q[4];
                _mm_store_ps(q, cv->planeEquations.data()[i].quad);
                float nw[3];
                for (int k = 0; k < 3; ++k) nw[k] = R[k * 3 + 0] * q[0] + R[k * 3 + 1] * q[1] + R[k * 3 + 2] * q[2];
                const float len = std::sqrt(nw[0] * nw[0] + nw[1] * nw[1] + nw[2] * nw[2]);
                if (!(std::fabs(len - 1.f) < 0.01f)) { no = "a face plane's normal is not of unit length"; break; }
                for (int k = 0; k < 3; ++k) h.pl[i][k] = nw[k];
                h.pl[i][3] = (q[3] - (nw[0] * t[0] + nw[1] * t[1] + nw[2] * t[2])) * kHavokToSkyrim;
            }
        }
        int        fitN = 0;
        float      fitMax = 0.f;
        const bool fitOn = HeldHullPlaneFitOn();
        if (!no)
            for (int i = 0; i < np && !no; ++i) {
                float top = -1e30f;
                for (int k = 0; k < n; ++k) top = (std::max)(top, HullMath::D3(h.pl[i], h.v[k]) + h.pl[i][3]);
                if (!(top < 0.05f && top > -0.05f)) {
                    if (fitOn && HullCut::PlaneFitOk(top)) {
                        h.pl[i][3] -= top;
                        ++fitN;
                        fitMax = (std::max)(fitMax, std::fabs(top));
                    } else
                        no = fitOn ? "its face planes stand 2 u or more off its corners (or not a number)" : "its face planes do not stand on its corners";
                }
            }
        const float rad = cv->radius * kHavokToSkyrim;
        if (!no && !(rad >= 0.f && rad < 5.f)) no = "its skin is not plausible";
        if (no) {
            if (first) logger::warn("HELD OWN SHAPE PROBE {}: its hull was NOT read - {} - the touch probe measures to its BOX, as before", a_left ? "L" : "R", no);
            return;
        }
        h.n   = n;
        h.np  = np;
        h.rad = rad;
        if (first) logger::info("HELD OWN SHAPE PROBE {}: your held object's touch is measured to ITS OWN HULL: {} corners, {} faces, skin {:.2f} u (was its box){}", a_left ? "L" : "R", n, np, rad,
                                fitN ? fmt::format(" | (B112 heldHullPlaneFit) {} face plane(s) stood off its corners - put onto them, the largest move {:.2f} u", fitN, fitMax) : std::string());
    }

    static_assert(MouthGateRule::kSubMouthOpening == PPBAPI::kSubMouthOpening && MouthGateRule::kSubInMouth == PPBAPI::kSubInMouth &&
                  MouthGateRule::kSubInMouthDeep == PPBAPI::kSubInMouthDeep && MouthGateRule::kSubMouthWall == PPBAPI::kSubMouthWall &&
                  MouthGateRule::kAreaMouth == PPBAPI::kAreaMouth, "MouthGateRule's mouth places must be PPBAPI's values");
    static_assert(MouthGateRule::kSrcWeapon == kClsWeapon && MouthGateRule::kSrcObject == kClsObject, "MouthGateRule's sources must be the probe classes");

    void MouthGateDecide(Probe& p, int a_src, RE::TESForm* a_form, bool a_boxOk, const float a_bh[3], float a_hullU = -1.f)
    {
        int kind     = MouthGateRule::kKindUnknown;
        p.mgFormId   = a_form ? a_form->GetFormID() : 0u;
        p.mgFormType = a_form ? static_cast<int>(a_form->GetFormType()) : -1;
        if (!a_form)
            std::snprintf(p.mgKind, sizeof p.mgKind, "no form");
        else if (a_form->Is(RE::FormType::Weapon)) {
            kind = MouthGateRule::kKindWeapon;
            std::snprintf(p.mgKind, sizeof p.mgKind, "WEAP weapon");
        } else if (auto* al = a_form->As<RE::AlchemyItem>()) {
            kind = MouthGateRule::kKindAlchemy;
            std::snprintf(p.mgKind, sizeof p.mgKind, "%s", al->IsPoison() ? "ALCH poison" : (al->IsFood() ? "ALCH food / drink" : "ALCH potion"));
        } else if (a_form->Is(RE::FormType::Ingredient)) {
            kind = MouthGateRule::kKindIngredient;
            std::snprintf(p.mgKind, sizeof p.mgKind, "INGR ingredient");
        } else {
            kind = MouthGateRule::kKindOther;
            const std::string_view tn = RE::FormTypeToString(a_form->GetFormType());
            std::snprintf(p.mgKind, sizeof p.mgKind, "%.*s", static_cast<int>(tn.size()), tn.data());
        }
        static constexpr float kNoBox[3] = { 0.f, 0.f, 0.f };

        const bool  boxRd   = a_boxOk && a_bh && MouthGateRule::BoxRead(true, a_bh);
        const bool  useHull = a_hullU > 0.f && std::isfinite(a_hullU) && boxRd && a_src == MouthGateRule::kSrcObject && kind != MouthGateRule::kKindWeapon &&
                              a_hullU < MouthGateRule::AvgFull(a_bh);
        const float hullBh[3] = { 0.5f * a_hullU, 0.5f * a_hullU, 0.5f * a_hullU };
        p.mgHullU   = useHull ? a_hullU : -1.f;
        p.mgBoxAvgU = boxRd ? MouthGateRule::AvgFull(a_bh) : -1.f;
        const auto o = MouthGateRule::Decide(ObjectHold::MouthGateOn(), ObjectHold::MouthGateSizeU(), a_src, kind, a_boxOk && a_bh,
                                             useHull ? hullBh : ((a_boxOk && a_bh) ? a_bh : kNoBox));
        p.mgAccept = o.accept;
        p.mgCrit   = o.crit;
        p.mgWhy    = o.why;
        p.mgAvgU   = o.avgU;
        p.mgBox    = a_boxOk && a_bh;
        for (int i = 0; i < 3; ++i) p.mgBh[i] = p.mgBox ? a_bh[i] : 0.f;
    }

    MouthGateRule::Said g_mgSaid[2][3];
    void MouthGateSay(RE::Actor* a_actor, int a_hand, int a_cls, const Probe& p)
    {
        if (!a_actor || a_hand < 0 || a_hand > 1 || a_cls < 1 || a_cls > 2) return;
        MouthGateRule::Out o;
        o.accept = p.mgAccept; o.crit = p.mgCrit; o.why = p.mgWhy; o.avgU = p.mgAvgU;
        MouthGateRule::Said& s = g_mgSaid[a_hand][a_cls];
        const unsigned int aid = a_actor->GetFormID();
        if (!MouthGateRule::SayNow(s, aid, a_cls, p.mgFormId, o)) return;
        s.actor = aid; s.src = a_cls; s.form = p.mgFormId; s.crit = o.crit; s.why = o.why;
        const char* nm = a_actor->GetName();
        logger::info("MOUTHGATE {:08X} '{}' hand {} {} '{}' {} ({:08X}) avg {} -> {} [mouthGate {}, mouthGateSizeU {:.1f}] | the box read: {}{}", aid, nm ? nm : "",
                     a_hand == 0 ? "R" : "L", a_cls == kClsWeapon ? "drawn weapon" : "held object", p.name, p.mgKind, p.mgFormId,
                     p.mgAvgU >= 0.f ? fmt::format("{:.2f} u", p.mgAvgU) : std::string("- (no box)"),
                     p.mgAccept ? fmt::format("ACCEPT {}", MouthGateRule::CritName(p.mgCrit))
                                : fmt::format("REFUSE: {} - it never touches / opens her mouth; it touches her face elsewhere as before", MouthGateRule::WhyName(p.mgWhy)),
                     ObjectHold::MouthGateOn() ? 1 : 0, ObjectHold::MouthGateSizeU(),
                     p.mgBox ? fmt::format("the held body's Havok collision box (its shape's own local AABB): half {:.2f} / {:.2f} / {:.2f} u = full {:.2f} / {:.2f} / {:.2f} u, "
                                           "average (2x + 2y + 2z) / 3 = {:.2f} u", p.mgBh[0], p.mgBh[1], p.mgBh[2], 2.f * p.mgBh[0], 2.f * p.mgBh[1], 2.f * p.mgBh[2], p.mgAvgU)
                             : std::string(a_cls == kClsWeapon ? "none (no box is read for a drawn weapon: (c) decides)" : "none (no held body / an unreadable or implausible shape)"),
                     p.mgHullU > 0.f ? fmt::format(" | (B112 heldHullSize) THE SIZE FROM ITS OWN HULL: its thickness across {:.2f} u (the round hole it needs) is the size "
                                                   "rule's number above - the box's average was {:.2f} u", p.mgHullU, p.mgBoxAvgU)
                                     : std::string());
    }

    // ── the contact table ───────────────────────────────────────────────────
    struct Contact {
        bool          live = false;
        bool          seen = false;             // mark-sweep flag per tick
        std::uint32_t actorId = 0;
        std::uint8_t  wand = 0;                 // 0=R 1=L
        std::uint8_t  cls  = 0;                 // SourceClass
        std::uint64_t startMs = 0;
        // ── DWELL FILTER state (2026-07-30, user spec) ─────────────────────────────────
        // "if the player touch 20 capsule in one interaction, only the one he linger a
        // certain amount of time get sent thru the API. It's not so much that we don't
        // track them, it's more about having them sent." Tracking is full-rate; EMISSION
        // (events, callbacks, the Papyrus snapshot) only carries a body part after the
        // probe lingered on it past that part's dwell class. A contact that never
        // qualifies anywhere emits NOTHING — no Start, no End.
        // ★ 2026-08-23 REWRITE — the raw stream now matches the DIGEST and the published
        // contract. It used to key the candidate on the EXACT capsule (slot+child+left) and
        // RESET candSinceMs whenever the nearest flipped. In a dense cluster (the intimate
        // ladder is 11 capsules; the chest carries ring + breast supports + shoulder caps)
        // the nearest flickers every tick, so the timer never survived its 0.25 s, `emitted`
        // never latched, and the contact was excluded from GetRawContacts() AND from every
        // raw event — silently, because the only log on this path is gated `!raw`. Two real
        // 7-second contacts (male chest ring, CLITORIS) reached VRTE as nothing at all.
        // INTEGRATION.md always described the right behaviour — "timed per CAPSULE GROUP,
        // not per capsule and not per coarse region" — it just was never implemented here;
        // the accumulate-and-pick-winner logic was written for the digest and never
        // back-ported. Now: the GROUP (sub-region) is the dwell identity, per-capsule
        // seconds accumulate, and the capsule with the most time is what gets reported.
        int           candSub = -1;             // capsule GROUP being lingered on (sub-region)
        std::uint64_t candSinceMs = 0;
        struct RawPart { int slot, child; std::uint8_t left; float secs; };
        std::uint32_t candPart = 0;
        std::uint32_t saidKey = 0;
        RawPart       parts[kMaxPartAcc]{};     // per-capsule dwell inside the current group
        int           nParts = 0;
        std::uint64_t lastMs = 0;               // for this contact's own dt
        bool          emitted = false;          // a qualified Start has gone out
        std::uint8_t  unseen = 0;
        PpbTouchContact pub{};                  // the published view (qualified parts only)
    };
    Contact g_contacts[kMaxContacts];

    // ── DIGEST LAYER (2026-07-30, user spec) ────────────────────────────────────────────
    // Identity is (actor, wand, REGION) — deliberately NOT the source class, because
    // "switching from index to fist should not restart the contact". Time is accumulated
    // per part and per source; the report names whichever of each was held LONGEST. So a
    // six-second face touch that crosses five capsules, half a second each, reads:
    //     R|FINGER|Face(cheek L)|human  dur=6.11s
    // The raw layer above is untouched and still publishes everything, on its own events.
    // Live GROUP-contacts. Was 12 when identity was the coarse region; groups are finer (33 vs
    // 13), so a hand spanning a boundary can hold two at once — 16 keeps headroom for both wands
    // plus a weapon/object class without ever dropping the newest.
    constexpr int kMaxDigest   = 16;

    struct DigestContact {
        bool          live = false, seen = false, emitted = false;
        std::uint8_t  unseen = 0;      // consecutive ticks the region was not the winner
        std::uint32_t actorId = 0;
        std::uint8_t  wand = 0;
        // ★ THE BODY-PART SOURCES ARE THEIR OWN IDENTITY. `wand` is 0/1 for the two hands and
        // MEANINGLESS for GENITAL and HEAD, which both park in row 0 — so without this a kiss on
        // her cheek and the player's RIGHT HAND on her cheek folded into ONE digest contact and
        // the longest-held source won, silently hiding the other. Hands keep merging across
        // poses (finger -> fist must not restart a contact, which is the documented behaviour);
        // only the not-a-hand sources get their own lane.
        std::uint8_t  srcLane = 0;  // 0 = hands, else the SourceKind of a body-part source
        int           region = 0;   // for the report string + the dwell CLASS
        int           sub = 0;      // ★ the CAPSULE GROUP — this is the contact's IDENTITY
        std::uint64_t startMs = 0;
        float         inRegionS = 0.f;

        struct Told {
            std::uint8_t part = 0, where = 0, side = 0;
            bool         breast = false;
            bool         eye    = false;
            std::uint32_t Key() const { return part | (static_cast<std::uint32_t>(where) << 8) | (static_cast<std::uint32_t>(side) << 16) | (breast ? 1u << 24 : 0u) | (eye ? 1u << 25 : 0u); }
        };
        struct PartAcc { int slot, child; std::uint8_t left; float secs; Told told; };
        PartAcc       parts[kMaxPartAcc]{};
        int           nParts = 0;
        std::uint8_t  stage = 0, pct = 0;
        bool          mouthOk = false;
        float         srcPartSecs[PPBAPI::kSrcPartPalm + 1]{};

        float         srcSecs[PPBAPI::kSourceCount]{};   // accumulated seconds per SourceKind
        char          genPart[8]{};                // "shaft"/"tip" (GENITAL) or "face"/"head"
                                                   // (HEAD): which part of the toucher touched
                                                   // of him. Unlike weapon/object there is no live
                                                   // name to re-read at digest time, so it rides here.
        float         deepestU = 1e9f;             // most-negative distU seen this visit
        PpbTouchContact pub{};
    };
    DigestContact g_digest[kMaxDigest];

    // ── Papyrus snapshot (main thread writes, VM threads read) ──────────────
    struct LiveSaid { std::uint32_t id = 0, bits = 0; };
    struct Snapshot { int n = 0; PpbTouchContact c[kMaxContacts]{}; LiveSaid live[kMaxRoster]{}; };
    LiveSaid         g_live[kMaxRoster]{};
    Snapshot         g_snap[4];        // DIGEST — what the Papyrus natives read
    std::atomic<int> g_snapActive{ 0 };
    Snapshot         g_snapRaw[4];     // RAW
    std::atomic<int> g_snapRawActive{ 0 };

    // ── consumer callbacks ──────────────────────────────────────────────────
    PPBAPI::PpbTouchCallback g_cbs[kMaxCallbacks]{};
    int g_cbN = 0;

    std::uint64_t g_lastTickMs = 0;
    int g_garmentChordN[3] = { 0, 0, 0 };

    bool MannequinActor(RE::Actor* a)
    {
        auto* base = a ? a->GetActorBase() : nullptr;
        auto* race = base ? base->GetRace() : nullptr;
        if (!race) return false;
        static RE::TESRace* s_manakin = nullptr;
        static bool         s_looked  = false;
        if (!s_looked) { s_looked = true; s_manakin = RE::TESForm::LookupByEditorID<RE::TESRace>("ManakinRace"); }
        return s_manakin && race == s_manakin;
    }

    const char* SkeletonOf(RE::Actor* a)
    {
        if (!a || DismemberGuard::IsExcluded(a)) return nullptr;
        if (MannequinActor(a)) return nullptr;

        auto* base = a->GetActorBase();
        auto* race = base ? base->GetRace() : nullptr;
        if (!base || !race) return nullptr;
        // ★ 2026-08-22 MALE UNLOCK (user: "if I touch ANY capsule I want you to tell me exactly
        // what capsule it is"). The old gate was `!IsFemale() -> nullptr`, a leftover from before
        // male geometry existed; it made every male touch invisible to the API even while the
        // capsules collided fine and TOUCHPROBE saw them. Read the actor's OWN-SEX skeleton (the
        // SculptAllows lesson: a male's female-slot path is a different file, so the female slot
        // never matches him) and let anything living under \PPB\ through. Males only reach that
        // path when an ini section deliberately points them at a PPB skeleton, so no vanilla male
        // is affected. Part names already route per-sex via PartName(..., isMale).
        const char* mdl = race->skeletonModels[base->IsFemale() ? RE::SEXES::kFemale
                                                                : RE::SEXES::kMale].GetModel();
        if (!mdl || !*mdl) return nullptr;
        // case-insensitive contains
        auto has = [&](const char* needle) {
            const size_t nl = std::strlen(needle);
            for (const char* s = mdl; *s; ++s) {
                size_t i = 0;
                while (i < nl && s[i] && std::tolower((unsigned char)s[i]) == std::tolower((unsigned char)needle[i])) ++i;
                if (i == nl) return true;
            }
            return false;
        };
        if (!has("\\ppb\\") && !has("/ppb/")) return nullptr;

        if (has("werewolf")) return "werewolf";
        if (has("khajiit"))  return "khajiit";
        if (has("draenei"))  return "draenei";
        if (has("beast"))    return "argonian";
        return "human";
    }

    namespace CDesc = CapsuleDescriptor;

#include "TouchParts.inc"
    static_assert(TouchReaders::kContract == 1);
    struct TouchFam {
        const CDesc::FamilyDesc* nf = nullptr;
        bool unknown = false;
        const CDesc::FamilyDesc* lf = nullptr;
        bool tailSmp = false;

    };
    inline TouchFam TouchFamOf(RE::Actor* a)
    {
        TouchFam t;
        if (!a) return t;
        t.nf = CDesc::NewFamilyOf(a, &t.unknown);
        if (!t.nf && !t.unknown) t.lf = CDesc::PeekLegacyFamilyOf(a);
        if (t.nf && CDesc::PartAddressEnd(t.nf, PPBAPI::kSlotTail) > 0) {
            const int tt = NpcFinger::GarmentTable(a->GetFormID(), 0);
            t.tailSmp = tt != 0 && tt != 5;
        }
        return t;
    }

    inline const CDesc::ChildDesc* LegacyFix(const TouchFam& tf, int slot, bool left, int child)
    {
        return tf.lf ? CDesc::LegacyFixIn(tf.lf, slot, left, child) : nullptr;
    }

    bool ChildActor(RE::Actor* a)
    {
        if (!a) return false;
        auto* base = a->GetActorBase();
        auto* race = base ? base->GetRace() : nullptr;
        if (race && race->IsChildRace()) return true;

        const auto* const worn = a->GetRace();
        if (worn && worn->IsChildRace()) return true;
        if (YoungRace::Is(race) || YoungRace::Is(worn)) return true;
        if (YoungRace::IsActor(a)) return true;
        const CDesc::FamilyDesc* fd = CDesc::DescOfFamily(CDesc::PeekFamilyOf(a));
        return fd && (fd->famFlags & CDesc::kFamChild) != 0;
    }

    bool UnreadActor(RE::Actor* a)
    {
        if (!a) return true;
        auto* const base = a->GetActorBase();
        const bool        rec = base && base->GetRace(), worn = a->GetRace() != nullptr;
        if (rec && worn) return false;
        static std::mutex                        s_mx;
        static std::unordered_set<std::uint32_t> s_said;
        bool                                     first = false;
        { std::lock_guard g(s_mx); first = s_said.insert(a->GetFormID()).second; }
        if (first)
            logger::warn("CHILDGUARD UNREAD {:08X}: her base record {}, its race {}, the race worn now {} -> no adult path for this actor while that lasts (said once per launch)", a->GetFormID(),
                         base ? "reads" : "does NOT read", rec ? "reads" : "does NOT read", worn ? "reads" : "does NOT read");
        return true;
    }

    bool NotAdult(RE::Actor* a) { return PpbApi::IsChildOrUnread(a); }
    bool NoYou()
    {
        auto* const you = RE::PlayerCharacter::GetSingleton();
        return !you || PpbApi::IsExcludedActor(you);
    }
    bool KidRules(RE::Actor* a) { return NotAdult(a) || NoYou(); }

    constexpr bool AreaEnumsAgree()
    {
        constexpr int api[] = {
            PPBAPI::kAreaHead, PPBAPI::kAreaFace, PPBAPI::kAreaMouth, PPBAPI::kAreaNeck, PPBAPI::kAreaThroat,
            PPBAPI::kAreaShoulder, PPBAPI::kAreaFrontChest, PPBAPI::kAreaBreast, PPBAPI::kAreaUpperBack, PPBAPI::kAreaBelly,
            PPBAPI::kAreaLowerBack, PPBAPI::kAreaWaist, PPBAPI::kAreaHip, PPBAPI::kAreaButt, PPBAPI::kAreaGroin,
            PPBAPI::kAreaVagina, PPBAPI::kAreaAnus, PPBAPI::kAreaPenis, PPBAPI::kAreaScrotum, PPBAPI::kAreaUpperArm,
            PPBAPI::kAreaForearm, PPBAPI::kAreaWrist, PPBAPI::kAreaHand, PPBAPI::kAreaThigh, PPBAPI::kAreaKnee,
            PPBAPI::kAreaCalf, PPBAPI::kAreaAnkle, PPBAPI::kAreaFoot, PPBAPI::kAreaTail };
        constexpr CDesc::Area cd[] = {
            CDesc::Area::Head, CDesc::Area::Face, CDesc::Area::Mouth, CDesc::Area::Neck, CDesc::Area::Throat,
            CDesc::Area::Shoulder, CDesc::Area::FrontChest, CDesc::Area::Breast, CDesc::Area::UpperBack, CDesc::Area::Belly,
            CDesc::Area::LowerBack, CDesc::Area::Waist, CDesc::Area::Hip, CDesc::Area::Butt, CDesc::Area::Groin,
            CDesc::Area::Vagina, CDesc::Area::Anus, CDesc::Area::Penis, CDesc::Area::Scrotum, CDesc::Area::UpperArm,
            CDesc::Area::Forearm, CDesc::Area::Wrist, CDesc::Area::Hand, CDesc::Area::Thigh, CDesc::Area::Knee,
            CDesc::Area::Calf, CDesc::Area::Ankle, CDesc::Area::Foot, CDesc::Area::Tail };
        static_assert(sizeof(api) / sizeof(api[0]) == sizeof(cd) / sizeof(cd[0]), "one row per area");
        for (int i = 0; i < static_cast<int>(sizeof(api) / sizeof(api[0])); ++i)
            if (api[i] != i + 1 || static_cast<int>(cd[i]) != i + 1) return false;
        return CDesc::kAreaCount == PPBAPI::kAreaTail + 1;
    }
    static_assert(AreaEnumsAgree(), "PPBAPI::Area must equal CapsuleDescriptor::Area value for value (append-only, both)");

    inline const CDesc::ChildDesc* NewChild(const CDesc::FamilyDesc* nf, int slot, bool left, int child)
    {
        return nf ? CDesc::RowIn(nf, slot, left, child) : nullptr;
    }

    inline bool NewChildSilent(const CDesc::ChildDesc* cd, std::uint32_t npcBaseId)
    {
        if (!cd) return false;
        if (cd->flags & (CDesc::kPad | CDesc::kNoTouch)) return true;
        if (cd->flags & CDesc::kSeed) {
            float a[3], b[3], r = 0.f;
            return !ObjectHold::NpcCapRoleOverride(npcBaseId, static_cast<std::uint16_t>(cd->role), a, b, &r);
        }
        return false;
    }

    inline float NewBreastPadSatCup()
    {
        float up[3], dn[3];
        ObjectHold::LmNeutralPos(1, up);
        ObjectHold::LmNeutralPos(2, dn);
        const float dx = up[0] - dn[0], dy = up[1] - dn[1], dz = up[2] - dn[2];
        const float cup0 = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (!(cup0 > 1.f)) return 10.40f;
        return ObjectHold::LmClampHi() * cup0;
    }

    struct BreastShell  { float a[3], b[3], r; int child; };
    struct BreastShells { int n = 0; BreastShell s[8]; };
    constexpr int kShellLevel[4] = { 2, 1, 3, 2 };
    void ReadBreastShells(RE::Actor* a, const CDesc::FamilyDesc* nf, BreastShells& out)
    {
        out.n = 0;
        if (!a || !nf) return;
        int col[4][2] = { { -1, -1 }, { -1, -1 }, { -1, -1 }, { -1, -1 } };
        const CDesc::SlotDesc& sd = nf->slots[6];
        for (int c = 0; sd.children && c < sd.count; ++c) {
            const CDesc::ChildDesc& cd = sd.children[c];
            if (!(cd.flags & CDesc::kCollider) || cd.part != CDesc::BodyPart::Breast || cd.level < 1 || cd.level > 3) continue;
            col[cd.level][cd.side == 'L' ? 1 : 0] = c;
        }
        float p[3], R[9];
        bool  pose = false;
        for (int role = 0; role < 4; ++role) {
            for (int side = 0; side < 2; ++side) {
                const int child = col[kShellLevel[role]][side];
                if (child < 0) continue;
                const int key = role == 0 ? 11 + side : 17 + 2 * role + side;
                float la[3], lb[3], lr = 0.f;
                if (!PpbBreast::Softbody::BreastCapsule(a->GetFormID(), key, la, lb, &lr)) continue;
                if (!pose) {
                    if (!GrabDiag::SlotBodyPoseU(a, 6, p, R)) return;
                    pose = true;
                }
                BreastShell& s = out.s[out.n++];
                for (int i = 0; i < 3; ++i) {
                    s.a[i] = p[i] + R[i * 3 + 0] * la[0] + R[i * 3 + 1] * la[1] + R[i * 3 + 2] * la[2];
                    s.b[i] = p[i] + R[i * 3 + 0] * lb[0] + R[i * 3 + 1] * lb[1] + R[i * 3 + 2] * lb[2];
                }
                s.r     = lr;
                s.child = child;
            }
        }
    }

    // ── source naming ───────────────────────────────────────────────────────
    const char* SourceKindName(std::uint8_t k) {
        switch (k) {
        case PPBAPI::kSourceFinger: return "FINGER";
        case PPBAPI::kSourcePalm:   return "PALM";
        case PPBAPI::kSourceFist:   return "FIST";
        case PPBAPI::kSourceHand:   return "HAND";
        case PPBAPI::kSourceGrab:   return "GRAB";
        case PPBAPI::kSourceWeapon: return "WEAPON";
        case PPBAPI::kSourceObject: return "OBJECT";
        case PPBAPI::kSourceGenital:return "GENITAL";
        case PPBAPI::kSourceHead:   return "HEAD";
        case PPBAPI::kSourceFluid:  return "FLUID";
        }
        return "?";
    }

    // ── REGION MAP (2026-07-30) ─────────────────────────────────────────────────────────
    // Which anatomical region a capsule belongs to. Drives the DIGEST stream: a contact is
    // (actor, wand, region), so a finger wandering five capsules across a face stays ONE
    // event instead of five (or, under a per-capsule dwell filter, none at all — the defect
    // this replaces). Intimate is split out of Pelvis deliberately: "touched her hip" and
    // "inserted" must not look alike to a consumer.
    int RegionOfPart(int slot, int child)
    {
        if (slot == PPBAPI::kSlotTail) return PPBAPI::kRegionTail;
        if (slot == PPBAPI::kSlotHair) return PPBAPI::kRegionHair;
        // GEN -> Intimate, the region the API already reserves for "not just a hip touch".
        if (slot == PPBAPI::kSlotGen)  return PPBAPI::kRegionIntimate;
        switch (slot) {
        case 0:  return PPBAPI::kRegionHand;
        case 1: case 2: return PPBAPI::kRegionArm;
        case 3:  return PPBAPI::kRegionFace;
        case 4:  return PPBAPI::kRegionWaist;
        case 5:  return PPBAPI::kRegionBelly;
        case 6:  return PPBAPI::kRegionChest;
        case 7:  return PPBAPI::kRegionNeck;
        case 8: case 9: return PPBAPI::kRegionLeg;
        case 10: return PPBAPI::kRegionFoot;
        case 11: return (child >= 21 && child <= 31) ? PPBAPI::kRegionIntimate
                                                     : PPBAPI::kRegionPelvis;
        }
        return PPBAPI::kRegionNone;
    }

    const char* RegionLabel(int region)
    {
        switch (region) {
        case PPBAPI::kRegionFace:     return "Face";
        case PPBAPI::kRegionNeck:     return "Neck";
        case PPBAPI::kRegionChest:    return "Chest";
        case PPBAPI::kRegionBelly:    return "Belly";
        case PPBAPI::kRegionWaist:    return "Waist";
        case PPBAPI::kRegionPelvis:   return "Pelvis";
        case PPBAPI::kRegionIntimate: return "Intimate";
        case PPBAPI::kRegionArm:      return "Arm";
        case PPBAPI::kRegionHand:     return "Hand";
        case PPBAPI::kRegionLeg:      return "Leg";
        case PPBAPI::kRegionFoot:     return "Foot";
        case PPBAPI::kRegionTail:     return "Tail";
        case PPBAPI::kRegionHair:     return "Hair";
        }
        return "?";
    }

    int SubRegionOfPart(int slot, int child, bool isMale = false, bool isWerewolf = false)
    {
        if (slot == PPBAPI::kSlotHair) return PPBAPI::kSubHair;
        if (slot == PPBAPI::kSlotTail) {
            // thirds of the LIVE chord chain, matching BodyPartName()'s base/mid/tip split
            const int n = g_garmentChordN[0] > 0 ? g_garmentChordN[0] : 1;
            return child * 3 < n       ? PPBAPI::kSubTailBase
                 : child * 3 < n * 2   ? PPBAPI::kSubTailMid
                                       : PPBAPI::kSubTailTip;
        }

        if (isWerewolf) {
            switch (slot) {
            case 0:  return PPBAPI::kSubPalm;
            case 1:  return PPBAPI::kSubForearm;
            case 2:  return PPBAPI::kSubUpperArm;
            case 3:  return (child == 0 || child == 14 || child == 15) ? PPBAPI::kSubHead
                                                                       : PPBAPI::kSubFaceSurface;
            case 4:  return PPBAPI::kSubWaist;
            case 5:  return PPBAPI::kSubBelly;
            case 6:  return (child == 1 || child == 2) ? PPBAPI::kSubShoulder
                                                       : PPBAPI::kSubRibCage;
            case 7:  return PPBAPI::kSubNeck;
            case 8:  return PPBAPI::kSubThigh;
            case 9:  return PPBAPI::kSubCalf;
            case 10: return PPBAPI::kSubFoot;
            case 11: return PPBAPI::kSubPelvis;
            }
            return PPBAPI::kSubNone;
        }
        switch (slot) {
        case 0:  return PPBAPI::kSubPalm;
        case 1:  return PPBAPI::kSubForearm;
        case 2:  return child == 2 ? PPBAPI::kSubShoulder : PPBAPI::kSubUpperArm;
        case 3:
            switch (child) {
            case 0: case 14:          return PPBAPI::kSubHead;          // cranium, occiput
            case 12: case 13:         return PPBAPI::kSubHeadEar;       // temple / ear side
            case 1:                   return PPBAPI::kSubMouthOpening;  // upper lip = the ring
            case 9:                   return PPBAPI::kSubInMouth;       // palate = inside
            case 10:                  return PPBAPI::kSubMouthWall;     // throat = the far wall
            case 11:                  return PPBAPI::kSubInMouthDeep;   // deep floor
            default:                  return PPBAPI::kSubFaceSurface;   // cheeks/chins/nose/bones
            }
        case 4:  return PPBAPI::kSubWaist;
        case 5:  return PPBAPI::kSubBelly;
        case 6:
            if (child == 11 || child == 12) return PPBAPI::kSubBreast;
            if (child >= 19 && child <= 24) return PPBAPI::kSubBreast;
            if (child == 13 || child == 14) return PPBAPI::kSubShoulderCap;
            return PPBAPI::kSubRibCage;
        case 7:  return PPBAPI::kSubNeck;
        case 8:  return PPBAPI::kSubThigh;
        case 9:  return PPBAPI::kSubCalf;
        case 10: return PPBAPI::kSubFoot;
        case 11:
            if (isMale) {
                switch (child) {
                case 0: case 1: case 2: return PPBAPI::kSubOrificeRing;  // NOT the sensor chain
                case 16: case 17:       return PPBAPI::kSubGlute;
                // C21/C22 "anal cover R/L" — external, NOT inside anything, so it must map to a
                // non-orifice sub (orificeKind 0). Mirrors the female C21 exactly, which is why
                // kSubIntimateExternal is used here rather than VRTE's suggested kSubGlute: the
                // glutes are C16/C17 on both sexes and the cover is not one.
                case 21: case 22:       return PPBAPI::kSubIntimateExternal;
                case 23: case 24:       return PPBAPI::kSubAnalOpening;   // "anus R/L"
                case 25: case 26:       return PPBAPI::kSubAnalDeep;      // "rectum R/L"
                default:                return PPBAPI::kSubPelvis;        // C27+ are deleted
                }
            }
            switch (child) {
            case 0: case 1: case 2:   return PPBAPI::kSubOrificeRing;   // NOT the sensor chain
            case 16: case 17:         return PPBAPI::kSubGlute;
            case 21:                  return PPBAPI::kSubIntimateExternal;
            case 22: case 23:         return PPBAPI::kSubVaginalOpening;
            case 24: case 25:         return PPBAPI::kSubVaginalDeep;
            case 26: case 27:         return PPBAPI::kSubVaginalDeepest;
            case 28: case 29:         return PPBAPI::kSubAnalOpening;
            case 30: case 31:         return PPBAPI::kSubAnalDeep;
            default:                  return PPBAPI::kSubPelvis;
            }
        }
        return PPBAPI::kSubNone;
    }

    const char* SubRegionLabel(int sub)
    {
        switch (sub) {
        case PPBAPI::kSubHead:              return "Head";
        case PPBAPI::kSubHeadEar:           return "Head (temple / ear)";
        case PPBAPI::kSubFaceSurface:       return "Face surface";
        case PPBAPI::kSubMouthOpening:      return "Mouth opening";
        case PPBAPI::kSubInMouth:           return "In mouth";
        case PPBAPI::kSubInMouthDeep:       return "In mouth (deep floor)";
        case PPBAPI::kSubMouthWall:         return "Mouth wall";
        case PPBAPI::kSubNeck:              return "Neck";
        case PPBAPI::kSubShoulderCap:       return "Shoulder cap";
        case PPBAPI::kSubRibCage:           return "Rib cage / back";
        case PPBAPI::kSubBreast:            return "Breast";
        case PPBAPI::kSubBelly:             return "Belly / midriff";
        case PPBAPI::kSubWaist:             return "Waist band";
        case PPBAPI::kSubShoulder:          return "Shoulder";
        case PPBAPI::kSubUpperArm:          return "Upper arm";
        case PPBAPI::kSubForearm:           return "Forearm";
        case PPBAPI::kSubPalm:              return "Palm";
        case PPBAPI::kSubPelvis:            return "Pelvis / hip";
        case PPBAPI::kSubOrificeRing:       return "Pelvis - orifice ring";
        case PPBAPI::kSubGlute:             return "Glute";
        case PPBAPI::kSubIntimateExternal:  return "Intimate - external";
        case PPBAPI::kSubVaginalOpening:    return "Intimate - vaginal (opening)";
        case PPBAPI::kSubVaginalDeep:       return "Intimate - vaginal (deep)";
        case PPBAPI::kSubVaginalDeepest:    return "Intimate - vaginal (deepest)";
        case PPBAPI::kSubAnalOpening:       return "Intimate - anal (opening)";
        case PPBAPI::kSubAnalDeep:          return "Intimate - anal (deep)";
        case PPBAPI::kSubThigh:             return "Thigh";
        case PPBAPI::kSubCalf:              return "Calf";
        case PPBAPI::kSubFoot:              return "Foot";
        case PPBAPI::kSubTailBase:          return "Tail - base (root third)";
        case PPBAPI::kSubTailMid:           return "Tail - mid (middle third)";
        case PPBAPI::kSubTailTip:           return "Tail - tip (far third)";
        case PPBAPI::kSubHair:              return "Hair";

        case PPBAPI::kSubPenis:             return "Intimate - penis";
        case PPBAPI::kSubScrotum:           return "Intimate - scrotum";
        }
        return "?";
    }

    // The ladder collapsed to a number: how far IN, ignoring where.
    int SubRegionDepthOf(int sub)
    {
        switch (sub) {
        case PPBAPI::kSubMouthOpening:
        case PPBAPI::kSubVaginalOpening:
        case PPBAPI::kSubAnalOpening:       return PPBAPI::kDepthOpening;
        case PPBAPI::kSubInMouth:
        case PPBAPI::kSubInMouthDeep:
        case PPBAPI::kSubVaginalDeep:
        case PPBAPI::kSubAnalDeep:          return PPBAPI::kDepthInside;
        case PPBAPI::kSubMouthWall:
        case PPBAPI::kSubVaginalDeepest:    return PPBAPI::kDepthDeepest;
        }
        return PPBAPI::kDepthSurface;
    }

    // Stamp the three classification bytes onto a contact. One call site per stream so the
    // published POD can never disagree with the accessors.
    int WeaponClassOf(bool left);          // defined with the engine-contact block below
    int WeaponEdgeOfClass(int c);

    inline void StampWeapon(PpbTouchContact& p, int wand, bool fromEngine)
    {
        if (p.sourceKind == PPBAPI::kSourceWeapon) {
            const int c = WeaponClassOf(wand != 0);
            if (c != PPBAPI::kWeapNone) {          // keep the last good class through a release tick
                p.weaponClass = (unsigned char)c;
                p.weaponEdge  = (unsigned char)WeaponEdgeOfClass(c);
            }
        } else { p.weaponClass = 0; p.weaponEdge = 0; }
        // ⛔ 2026-09-12: WEAPON contacts only. EngineHitFor keys on (actor, wand) alone, so a FINGER
        // or HEAD contact on wand 0 inherited engineContact = 1 whenever the right weapon had a
        // Havok hit on the same actor in the last 3 ticks — false provenance (master reference
        // defect A2/B2, and it now reached the kiss). Fixed at this one chokepoint for every source.
        // Removing a FALSE flag is a bug fix, not a contract change.
        p.engineContact = (fromEngine && p.sourceKind == PPBAPI::kSourceWeapon) ? 1 : 0;
    }

    // Which orifice a sub-region belongs to (the published orificeKind byte). Derived from the
    // SUB-REGION, not from raw child indices, so it stays right if the ladder is ever re-baked.
    inline int OrificeKindOfSub(int sub)
    {
        switch (sub) {
        case PPBAPI::kSubVaginalOpening:
        case PPBAPI::kSubVaginalDeep:
        case PPBAPI::kSubVaginalDeepest:  return 1;
        case PPBAPI::kSubAnalOpening:
        case PPBAPI::kSubAnalDeep:        return 2;
        case PPBAPI::kSubMouthOpening:
        case PPBAPI::kSubInMouth:
        case PPBAPI::kSubInMouthDeep:
        case PPBAPI::kSubMouthWall:       return 3;
        }
        return 0;
    }

    // ★ 2026-08-23 (VRTE change request §1) — ERECTION LEVEL on the contact, so a consumer can
    // narrate "his semi-hard penis" without guessing. Encoding is VRTE's, chosen so that the
    // reserved tail's contractual ZERO already means "absent":
    //     0 = absent (older PPB / female / no GEN rig)   ·   1 = level 0 flaccid   ·   N = level N-1
    // Reads what PPB is ASSERTING right now (FingerRig::genLevel), which is the same value that
    // drives SOSBend — not an arousal guess. Stamped on the TOUCHED actor, any source.
    inline void StampGenLevel(PpbTouchContact& p, RE::Actor* touched)
    {
        // ALWAYS write, including the 0. The digest's `pub` persists across frames, so a
        // write-only-when-present form would leave the last level frozen on the record after the
        // rig went away (he dressed, or the budget dropped it) — the stalest possible lie, and
        // exactly the keep-last-nonempty trap this file has already been bitten by twice.
        const int lv = touched ? NpcFinger::GenLevelOf(touched->GetFormID()) : -1;
        p._reserved[0] = (lv < 0) ? 0
                                  : (unsigned char)(lv + 1 > 255 ? 255 : lv + 1);
    }

    inline void StampClassRS(PpbTouchContact& p, int region, int sub)
    {
        p.region    = (unsigned char)region;
        p.subRegion = (unsigned char)sub;
        p.depth     = (unsigned char)SubRegionDepthOf(sub);
        // ORIFICE OPENNESS (2026-08-19). Both StampClass call sites set actorFormId first, so
        // this is the one place the openness can never disagree with the reported part.
        const int ok = OrificeKindOfSub(sub);
        p.orificeKind = (unsigned char)ok;
        if (ok) {
            // kind 1/2/3 -> Orifice::kVaginal/kAnal/kOral (0/1/2)
            float o = Orifice::Openness(p.actorFormId, ok - 1);
            if (!(o > 0.f)) o = 0.f;                 // NaN-safe before the cast (house rule)
            if (o > 1.f)    o = 1.f;
            p.orificeOpen = (unsigned char)(o * 255.f + 0.5f);
        } else {
            p.orificeOpen = 0;
        }
    }
    inline void StampClass(PpbTouchContact& p, int slot, int child, int regionOverride = -1,
                           bool isMale = false, bool isWerewolf = false)
    {
        StampClassRS(p, regionOverride >= 0 ? regionOverride : RegionOfPart(slot, child),
                     SubRegionOfPart(slot, child, isMale, isWerewolf));
    }

    // Dwell class per REGION for the digest stream (the raw stream keeps per-part dwell).
    float DwellSForRegion(int region)
    {
        switch (region) {
        case PPBAPI::kRegionIntimate: return ObjectHold::ApiDwellSensorS();
        case PPBAPI::kRegionPelvis:   return ObjectHold::ApiDwellComS();
        case PPBAPI::kRegionFace:     return ObjectHold::ApiDwellHeadS();
        case PPBAPI::kRegionTail:
        case PPBAPI::kRegionHair:     return ObjectHold::ApiDwellTailS();
        }
        return ObjectHold::ApiDwellS();
    }

    // Dwell class per body part — how long the probe must linger before that part is
    // SENT through the API. All live knobs; 0 = instant. Sensors get the shortest dwell
    // (an insertion is deliberate); the pelvis the longest (incidental brushes are common).
    float DwellSFor(int slot, int child)
    {
        if (slot == 11 && child >= 21 && child <= 31) return ObjectHold::ApiDwellSensorS();
        if (slot == 11)                               return ObjectHold::ApiDwellComS();
        if (slot == 3)                                return ObjectHold::ApiDwellHeadS();
        if (slot >= 100)                              return ObjectHold::ApiDwellTailS();
        return ObjectHold::ApiDwellS();
    }

    // The male body carries a DIFFERENT capsule->meaning map on COM and spine1 (see
    // NpcFinger::MalePartNameOverride). Null actor = treat as female (the shared table).
    inline bool IsMaleActor(RE::Actor* a)
    {
        auto* base = a ? a->GetActorBase() : nullptr;
        return base && !base->IsFemale();
    }

    const char* GenChordName(int child)
    {
        static const char* kSeg[4] = { "shaft (base)", "shaft (lower)", "shaft (upper)", "shaft (tip)" };
        return (child >= 0 && child < 4) ? kSeg[child] : "shaft";
    }
    const char* TailChordName(int child)
    {
        const int n = g_garmentChordN[0] > 0 ? g_garmentChordN[0] : 1;
        return child * 3 < n ? "tail (base)" : (child * 3 < n * 2 ? "tail (mid)" : "tail (tip)");
    }

    // BODYPART string: named children get the map name (side-prefixed on sided slots);
    // unnamed fall back to "<slot>.C<n>" so a touch is NEVER silently dropped.
    void BodyPartName(int slot, bool left, int child, char* out, size_t cap,
                      bool isMale = false, bool isBeast = false, bool isWerewolf = false)
    {
        // Garment pseudo-slots: WHERE = the region along the chain, not a map name.
        if (slot == PPBAPI::kSlotGen) {

            std::snprintf(out, cap, "%s", GenChordName(child));
            return;
        }
        if (slot == PPBAPI::kSlotTail || slot == PPBAPI::kSlotHair) {
            if (slot == PPBAPI::kSlotHair) { std::snprintf(out, cap, "hair"); return; }
            const int n = g_garmentChordN[0] > 0 ? g_garmentChordN[0] : 1;
            const char* seg = child * 3 < n ? "base" : (child * 3 < n * 2 ? "mid" : "tip");
            std::snprintf(out, cap, "tail (%s)", seg);
            return;
        }
        const char* nm = NpcFinger::PartName(slot, child, isMale, isBeast, isWerewolf);
        const bool sided = GrabDiag::SlotHasLeftTwin(slot);
        if (nm) {
            if (sided) std::snprintf(out, cap, "%s %s", left ? "L" : "R", nm);
            else       std::snprintf(out, cap, "%s", nm);
        } else {
            std::snprintf(out, cap, "%s%s.C%d", GrabDiag::SlotLabel(slot),
                          (sided && left) ? "L" : "", child);
        }
    }

    inline bool BodySlot(int slot) { return slot >= 0 && slot < kSlots; }

    inline bool DescAnswers(const TouchFam& tf, int slot, bool left, int child)
    {
        if (BodySlot(slot)) return tf.nf || tf.unknown;

        if (slot == PPBAPI::kSlotTail && tf.tailSmp) return false;
        return tf.nf && CDesc::RowIn(tf.nf, slot, left, child) != nullptr;
    }

    int SurfaceSubOfSlot(int slot, int child)
    {
        switch (slot) {
        case 0:  return PPBAPI::kSubPalm;
        case 1:  return PPBAPI::kSubForearm;
        case 2:  return PPBAPI::kSubUpperArm;
        case 3:  return child == 0 ? PPBAPI::kSubHead : PPBAPI::kSubFaceSurface;
        case 4:  return PPBAPI::kSubWaist;
        case 5:  return PPBAPI::kSubBelly;
        case 6:  return PPBAPI::kSubRibCage;
        case 7:  return PPBAPI::kSubNeck;
        case 8:  return PPBAPI::kSubThigh;
        case 9:  return PPBAPI::kSubCalf;
        case 10: return PPBAPI::kSubFoot;
        case 11: return PPBAPI::kSubPelvis;
        }
        return PPBAPI::kSubNone;
    }
    int RegionOfFor(const TouchFam& tf, int slot, bool left, int child)
    {
        if (DescAnswers(tf, slot, left, child)) {
            const CDesc::ChildDesc* cd = NewChild(tf.nf, slot, left, child);
            return cd ? cd->region : RegionOfPart(slot, -1);
        }
        if (const CDesc::ChildDesc* fx = LegacyFix(tf, slot, left, child)) return fx->region;
        return RegionOfPart(slot, child);
    }
    int SubOfFor(const TouchFam& tf, int slot, bool left, int child, bool isMale, bool isWerewolf)
    {
        if (DescAnswers(tf, slot, left, child)) {
            const CDesc::ChildDesc* cd = NewChild(tf.nf, slot, left, child);
            return cd ? cd->subRegion : SurfaceSubOfSlot(slot, child);
        }
        if (const CDesc::ChildDesc* fx = LegacyFix(tf, slot, left, child)) return fx->subRegion;
        return SubRegionOfPart(slot, child, isMale, isWerewolf);
    }
    float DwellSForFor(const TouchFam& tf, int slot, bool left, int child)
    {
        if (DescAnswers(tf, slot, left, child)) {

            const CDesc::ChildDesc* cd = NewChild(tf.nf, slot, left, child);
            if (cd && (cd->flags & CDesc::kSensor) && cd->region == PPBAPI::kRegionIntimate) return ObjectHold::ApiDwellSensorS();
            if (slot == 11) return ObjectHold::ApiDwellComS();
            if (slot == 3)  return ObjectHold::ApiDwellHeadS();
            if (slot >= 100) return ObjectHold::ApiDwellTailS();
            return ObjectHold::ApiDwellS();
        }
        return DwellSFor(slot, child);
    }

    inline bool  Key1(float v) { return !(v <= 0.5f); }
    inline bool  PlainNamesOn() { return Key1(ObjectHold::g_tune.apiPlainNames); }
    inline bool  HisShaftOn()   { return Key1(ObjectHold::g_tune.apiHisShaft); }
    inline bool  OpenSizeOn()   { return Key1(ObjectHold::g_tune.apiOpenSize); }
    inline bool  PartNowOn()    { return Key1(ObjectHold::g_tune.apiPartNow); }
    inline bool  DepthNamesOn()
    {
        static const bool s_compiled = ObjectHold::GrabTune{}.apiDepthNames > 0.5f;
        const float       v          = ObjectHold::g_tune.apiDepthNames;
        return std::isfinite(v) ? v > 0.5f : s_compiled;
    }
    inline float NippleU()      { const float v = ObjectHold::g_tune.apiNippleU; return std::isfinite(v) ? (v > 0.f ? v : 0.f) : 0.5f; }
    constexpr int kRolePartN = static_cast<int>(sizeof(kRolePart) / sizeof(kRolePart[0]));
    inline const RolePart& PartOfRow(const CDesc::ChildDesc* cd)
    {
        static constexpr RolePart kNo{ 0, 0, 0, nullptr };
        const int r = cd ? static_cast<int>(cd->role) : 0;
        return r > 0 && r < kRolePartN ? kRolePart[r] : kNo;
    }

    inline const char* NameOfRow(const CDesc::ChildDesc* cd)
    {
        if (!cd) return nullptr;
        const char* plain = cd->name && PlainNamesOn() ? PartOfRow(cd).name : nullptr;
        return plain ? plain : cd->name;
    }

    int ChildWordOf(int a_area, int a_sub)
    {
        if (a_area > 0) return a_area < static_cast<int>(sizeof(kChildWordOfArea)) ? kChildWordOfArea[a_area] : 0;
        return a_sub > 0 && a_sub < static_cast<int>(sizeof(kChildWordOfSub)) ? kChildWordOfSub[a_sub] : 0;
    }
    constexpr int kChildWords = static_cast<int>(sizeof(kChildPartWord) / sizeof(kChildPartWord[0]));
    const char* ChildSaid(int a_word, int a_side)
    {
        static const auto s_t = [] {
            std::array<std::array<std::string, 3>, kChildWords> t{};
            for (int w = 1; w < kChildWords; ++w)
                for (int s = 0; s < 3; ++s)
                    t[static_cast<std::size_t>(w)][static_cast<std::size_t>(s)] =
                        (kChildWordSided[w] && s == PPBAPI::kSideRight ? "Right " : kChildWordSided[w] && s == PPBAPI::kSideLeft ? "Left " : "") + std::string(kChildPartWord[w]);
            return t;
        }();
        if (a_word <= 0 || a_word >= kChildWords) return "";
        return s_t[static_cast<std::size_t>(a_word)][static_cast<std::size_t>(a_side == PPBAPI::kSideRight || a_side == PPBAPI::kSideLeft ? a_side : 0)].c_str();
    }

    void BodyPartNameFor(const TouchFam& tf, int slot, bool left, int child, char* out, size_t cap,
                         bool isMale, bool isBeast, bool isWerewolf)
    {
        if (DescAnswers(tf, slot, left, child)) {
            const bool sided = GrabDiag::SlotHasLeftTwin(slot);
            const CDesc::ChildDesc* cd = NewChild(tf.nf, slot, left, child);
            if (const char* const nmR = NameOfRow(cd)) {
                if ((tf.nf->famFlags & CDesc::kFamNamesCarrySide) || !sided) std::snprintf(out, cap, "%s", nmR);
                else                                                          std::snprintf(out, cap, "%s %s", left ? "L" : "R", nmR);
            } else {
                std::snprintf(out, cap, "%s%s.C%d", GrabDiag::SlotLabel(slot), (sided && left) ? "L" : "", child);
            }
            return;
        }
        BodyPartName(slot, left, child, out, cap, isMale, isBeast, isWerewolf);
    }

    inline void StampClassFor(PpbTouchContact& p, const TouchFam& tf, int slot, bool left, int child, int regionOverride,
                              bool isMale, bool isWerewolf)
    {
        if (!DescAnswers(tf, slot, left, child)) {

            if (const CDesc::ChildDesc* fx = LegacyFix(tf, slot, left, child)) {
                StampClassRS(p, regionOverride >= 0 ? regionOverride : fx->region, fx->subRegion);
                return;
            }
            StampClass(p, slot, child, regionOverride, isMale, isWerewolf);
            return;
        }
        const CDesc::ChildDesc* cd = NewChild(tf.nf, slot, left, child);
        p.region    = (unsigned char)(regionOverride >= 0 ? regionOverride : (cd ? cd->region : RegionOfPart(slot, -1)));
        p.subRegion = (unsigned char)(cd ? cd->subRegion : SurfaceSubOfSlot(slot, child));
        p.depth     = (unsigned char)(cd ? cd->depth : PPBAPI::kDepthSurface);
        const int ok = cd ? CDesc::OrificeKindOf(cd->orifice) : 0;
        p.orificeKind = (unsigned char)ok;
        if (ok) {
            float o = Orifice::Openness(p.actorFormId, ok - 1);
            if (!(o > 0.f)) o = 0.f;                 // NaN-safe before the cast (house rule)
            if (o > 1.f)    o = 1.f;
            p.orificeOpen = (unsigned char)(o * 255.f + 0.5f);
        } else {
            p.orificeOpen = 0;
        }
    }

    int SideOfChar(char s) { return s == 'R' ? PPBAPI::kSideRight : (s == 'L' ? PPBAPI::kSideLeft : PPBAPI::kSideCentre); }
    int SideOfLegacyName(const char* nm)
    {
        if (!nm) return PPBAPI::kSideCentre;
        for (const char* s = nm; *s; ++s) {
            if (*s != 'R' && *s != 'L') continue;
            const bool startOk = s == nm || s[-1] == ' ' || s[-1] == '(';
            const bool endOk   = s[1] == '\0' || s[1] == ' ' || s[1] == ')';
            if (startOk && endOk) return *s == 'R' ? PPBAPI::kSideRight : PPBAPI::kSideLeft;
        }
        return PPBAPI::kSideCentre;
    }
    int AreaByteOf(const TouchFam& tf, int slot, bool left, int child)
    {
        if (slot == PPBAPI::kSlotTail) return PPBAPI::kAreaTail;
        if (slot == PPBAPI::kSlotGen && child >= 0 && child < CDesc::kGenPartChildBase) return PPBAPI::kAreaPenis;
        if (!DescAnswers(tf, slot, left, child)) return PPBAPI::kAreaNone;
        const CDesc::ChildDesc* cd = NewChild(tf.nf, slot, left, child);
        return cd ? static_cast<int>(cd->area) : PPBAPI::kAreaNone;
    }
    int SideByteOf(const TouchFam& tf, int slot, bool left, int child, bool isMale, bool isBeast, bool isWerewolf)
    {
        if (BodySlot(slot) && GrabDiag::SlotHasLeftTwin(slot)) return left ? PPBAPI::kSideLeft : PPBAPI::kSideRight;
        if (DescAnswers(tf, slot, left, child)) {
            const CDesc::ChildDesc* cd = NewChild(tf.nf, slot, left, child);
            return cd ? SideOfChar(cd->side) : PPBAPI::kSideCentre;
        }
        if (!BodySlot(slot)) return PPBAPI::kSideCentre;
        return SideOfLegacyName(NpcFinger::PartName(slot, child, isMale, isBeast, isWerewolf));
    }
    inline void StampExtras(PpbTouchContact& p, const TouchFam& tf, int slot, bool left, int child, RE::Actor* touched)
    {
        p._reserved[PPBAPI::kTailArea]  = (unsigned char)AreaByteOf(tf, slot, left, child);
        p._reserved[PPBAPI::kTailChild] = (touched && KidRules(touched)) ? 1 : 0;
        p._reserved[PPBAPI::kTailSide]  = (unsigned char)SideByteOf(tf, slot, left, child, IsMaleActor(touched),
                                                                     touched && GrabDiag::IsBeastActorForNames(touched),
                                                                     touched && GrabDiag::IsWerewolfActor(touched));
    }

    using Told = DigestContact::Told;
    inline int PartAccMax() { return PartNowOn() ? kMaxPartAcc : 16; }

    Told TellOf(const TouchFam& tf, int slot, bool left, int child, bool isMale, bool isBeast, bool isWerewolf)
    {
        Told t;
        t.side = static_cast<std::uint8_t>(SideByteOf(tf, slot, left, child, isMale, isBeast, isWerewolf));
        if (slot == PPBAPI::kSlotGen && child >= 0 && child < CDesc::kGenPartChildBase) {
            t.part  = PPBAPI::kPartShaft;
            t.where = child == 0 ? PPBAPI::kWhereBase : child == CDesc::kGenPartChildBase - 1 ? PPBAPI::kWhereTip : PPBAPI::kWhereMiddle;
            return t;
        }
        if (slot == PPBAPI::kSlotTail) {
            const int s = SubOfFor(tf, slot, left, child, isMale, isWerewolf);
            t.part  = PPBAPI::kPartTail;
            t.where = s == PPBAPI::kSubTailBase ? PPBAPI::kWhereBase : s == PPBAPI::kSubTailMid ? PPBAPI::kWhereMiddle : s == PPBAPI::kSubTailTip ? PPBAPI::kWhereTip : PPBAPI::kWhereNone;
            return t;
        }
        if (slot == PPBAPI::kSlotHair || !DescAnswers(tf, slot, left, child)) return t;
        const RolePart& rp = PartOfRow(NewChild(tf.nf, slot, left, child));
        t.part  = rp.part;
        t.where = rp.where;
        return t;
    }

    inline Told AsBreast(Told t)
    {
        if (t.part != PPBAPI::kPartNipple && t.part != PPBAPI::kPartAreola) return t;
        t.part = PPBAPI::kPartBreast;
        t.where = PPBAPI::kWhereNone;
        t.breast = true;
        return t;
    }

    inline bool SourceMaySay(int a_kind, int a_srcPart)
    {
        if (a_kind == PPBAPI::kSourcePalm || a_kind == PPBAPI::kSourceFist || a_kind == PPBAPI::kSourceHand) return false;
        if (a_kind == PPBAPI::kSourceGenital) return a_srcPart == PPBAPI::kSrcPartShaftTip;
        if (a_kind == PPBAPI::kSourceHead) return a_srcPart == PPBAPI::kSrcPartMouth;
        return true;
    }

    inline const char* ToldName(const Told& t)
    {
        if (t.eye) return t.side == PPBAPI::kSideRight ? "Right Eye" : "Left Eye";
        if (t.breast && PlainNamesOn()) return t.side == PPBAPI::kSideRight ? "Right Breast" : t.side == PPBAPI::kSideLeft ? "Left Breast" : "Breast";
        return "";
    }

    inline void StampNow(PpbTouchContact& p, int a_stage, int a_pct, int a_shaft, int a_srcPart)
    {
        p._reserved[PPBAPI::kTailStage]      = static_cast<unsigned char>(a_stage);
        p._reserved[PPBAPI::kTailDepthPct]   = static_cast<unsigned char>(a_pct);
        p._reserved[PPBAPI::kTailShaftState] = static_cast<unsigned char>(a_shaft);
        p._reserved[PPBAPI::kTailSourcePart] = static_cast<unsigned char>(a_srcPart);
    }

    inline void StampParts(PpbTouchContact& p, const Told& t)
    {
        p._reserved[PPBAPI::kTailPart]      = t.part;
        p._reserved[PPBAPI::kTailWhere]     = t.where;
        p._reserved[PPBAPI::kTailChildWord] = 0;
        if (t.eye) p._reserved[PPBAPI::kTailSide] = t.side;
    }

    void MouthByStage(PpbTouchContact& p, bool a_measured, const char* a_region)
    {
        if (!a_measured || !ObjectHold::ApiMouthByStageOn() || p._reserved[PPBAPI::kTailChild]) return;
        const MouthStageRule::Said s = MouthStageRule::ByStage(p.subRegion, p.depth, p._reserved[PPBAPI::kTailPart], p._reserved[PPBAPI::kTailWhere], p._reserved[PPBAPI::kTailStage]);
        if (!s.changed) return;
        p.subRegion                         = static_cast<unsigned char>(s.sub);
        p.depth                             = static_cast<unsigned char>(s.depth);
        p._reserved[PPBAPI::kTailPart]      = static_cast<unsigned char>(s.part);
        p._reserved[PPBAPI::kTailWhere]     = static_cast<unsigned char>(s.where);
        const char* const word              = s.sub == PPBAPI::kSubMouthOpening ? "Mouth's Lips" : "In Mouth";
        if (a_region) std::snprintf(p.bodyPart, sizeof p.bodyPart, "%s(%s)", a_region, word);
        else          std::snprintf(p.bodyPart, sizeof p.bodyPart, "%s", word);
    }

    void StampKid(PpbTouchContact& p)
    {
        const int w = ChildWordOf(p._reserved[PPBAPI::kTailArea], p.subRegion);
        p._reserved[PPBAPI::kTailChild] = 1;
        p._reserved[PPBAPI::kTailPart] = p._reserved[PPBAPI::kTailWhere] = 0;
        StampNow(p, 0, 0, 0, 0);
        p._reserved[PPBAPI::kTailChildWord] = static_cast<unsigned char>(w);
        std::snprintf(p.bodyPart, sizeof p.bodyPart, "%s", ChildSaid(w, p._reserved[PPBAPI::kTailSide]));
    }

    bool KidArea(int area)
    {
        switch (area) {
        case PPBAPI::kAreaHead: case PPBAPI::kAreaFace: case PPBAPI::kAreaNeck: case PPBAPI::kAreaShoulder:
        case PPBAPI::kAreaUpperBack: case PPBAPI::kAreaLowerBack: case PPBAPI::kAreaUpperArm: case PPBAPI::kAreaForearm:
        case PPBAPI::kAreaWrist: case PPBAPI::kAreaHand: case PPBAPI::kAreaKnee: case PPBAPI::kAreaCalf:
        case PPBAPI::kAreaAnkle: case PPBAPI::kAreaFoot:
            return true;
        }
        return false;
    }
    bool KidSurfaceSub(int sub)
    {
        switch (sub) {
        case PPBAPI::kSubHead: case PPBAPI::kSubHeadEar: case PPBAPI::kSubFaceSurface: case PPBAPI::kSubNeck:
        case PPBAPI::kSubShoulderCap: case PPBAPI::kSubShoulder: case PPBAPI::kSubUpperArm: case PPBAPI::kSubForearm:
        case PPBAPI::kSubPalm: case PPBAPI::kSubCalf: case PPBAPI::kSubFoot:
            return true;
        }
        return false;
    }
    bool KidTouchAllowed(const TouchFam& tf, int slot, bool left, int child, bool isMale, bool isWerewolf)
    {
        if (!BodySlot(slot)) return false;
        const CDesc::ChildDesc* cd = DescAnswers(tf, slot, left, child) ? NewChild(tf.nf, slot, left, child) : nullptr;
        if (cd && cd->area != CDesc::Area::None) {
            constexpr std::uint32_t kAdult = CDesc::kNoTouch | CDesc::kPad | CDesc::kSensor | CDesc::kInterior | CDesc::kPassThrough;
            if ((cd->flags & kAdult) || cd->region == PPBAPI::kRegionIntimate || cd->depth != PPBAPI::kDepthSurface ||
                CDesc::OrificeKindOf(cd->orifice) != 0 || cd->mouthGate != 0 || cd->part != CDesc::BodyPart::None)
                return false;
            return KidArea(static_cast<int>(cd->area));
        }

        if (slot == 7 && child != 0) return false;
        return KidSurfaceSub(SubOfFor(tf, slot, left, child, isMale, isWerewolf));
    }

    void HeldNodeOf(Higgs::IHiggsInterface001* a_hig, bool a_left, HandProbes& hp)
    {
        hp.heldSlot = -1;
        hp.heldLeft = false;
        if (!a_hig || !ObjectHold::ApiGrabHeldNodeOn() || a_hig->GetBuildNumber() < 1101000u) return;
        const RE::BSFixedString node = a_hig->GetGrabbedNodeName(a_left);
        const char* const       n    = node.c_str();
        if (!n || !n[0]) return;
        struct NodeSlot { const char* name; int slot; bool left; };
        static constexpr NodeSlot kNodes[] = {
            { "NPC R Hand [RHnd]", 0, false }, { "NPC R Forearm [RLar]", 1, false }, { "NPC R UpperArm [RUar]", 2, false }, { "NPC Head [Head]", 3, false },
            { "NPC Spine [Spn0]", 4, false },  { "NPC Spine1 [Spn1]", 5, false },    { "NPC Spine2 [Spn2]", 6, false },     { "NPC Neck [Neck]", 7, false },
            { "NPC R Thigh [RThg]", 8, false }, { "NPC R Calf [RClf]", 9, false },   { "NPC R Foot [Rft ]", 10, false },    { "NPC COM [COM ]", 11, false },
            { "NPC Pelvis [Pelv]", 11, false },
            { "NPC L Hand [LHnd]", 0, true },  { "NPC L Forearm [LLar]", 1, true },  { "NPC L UpperArm [LUar]", 2, true },
            { "NPC L Thigh [LThg]", 8, true }, { "NPC L Calf [LClf]", 9, true },     { "NPC L Foot [Lft ]", 10, true },
        };
        for (const NodeSlot& k : kNodes)
            if (std::strcmp(n, k.name) == 0) { hp.heldSlot = k.slot; hp.heldLeft = k.left; return; }
    }
    void CollectProbes()
    {
        auto* hig = Interop::GetHiggs();
        // Publish HIGGS's weapon bodies so the contact listener can recognise them by pointer.
        // This is what turns Havok's own narrowphase into our weapon probe (Diag.h).
        // HIGGS hands back the bhk WRAPPER; contact events carry the hkpRigidBody. Step through
        // at +0x10 — the same PortBhkRigidBody layout WeaponSegmentU already relies on.
        auto hkpOf = [](RE::NiObject* ni) -> void* {
            if (!ni) return nullptr;
            auto* hk = *reinterpret_cast<void**>(reinterpret_cast<std::uintptr_t>(ni) + 0x10);
            return (reinterpret_cast<std::uintptr_t>(hk) & 7) ? nullptr : hk;
        };
        // -- SHEATHED-WEAPON GATE (2026-08-08, user-reported phantom) --------------------
        // HIGGS keeps its weapon rigid body ALIVE when the weapon is sheathed (it only turns
        // the body's collision off -- which is why the NPC never moved). Our probe had no
        // drawn-state check at all, so a VRIK-holstered weapon kept registering WEAPON
        // contacts, and the FSMP push channel visibly shoved wig chords from a weapon that
        // was on the player's hip. HIGGS's own weapon collision is gated on exactly this
        // state (hand.cpp:863) -- we copied the probe but not the gate.
        // -- WPNSTATE receipt (2026-08-08, the stance-change ghost) -----------------------
        // The stance-change reproduction proved a REAL Havok weapon contact (src=ENG) but the
        // log could not say what the drawn flag read AT that moment, nor where the weapon body
        // sat relative to the hand. Guessing has missed twice on this bug; measure instead.
        // ~2 Hz while apiLog is on: the drawn flag, HIGGS's own collision-disabled state, and
        // the weapon-body-to-palm distance per hand. One stance flip in front of the log picks
        // the correct gate (flag vs position vs HIGGS DisableWeaponCollision).
        if (ObjectHold::ApiLogEnabled() && hig) {
            static std::uint64_t s_wpnLog = 0;
            const std::uint64_t nowMs = static_cast<std::uint64_t>(
                std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::steady_clock::now().time_since_epoch()).count());
            if (nowMs - s_wpnLog > 500) {
                s_wpnLog = nowMs;
                auto* plS = RE::PlayerCharacter::GetSingleton();
                const bool drawnNow = plS && plS->AsActorState() && plS->AsActorState()->IsWeaponDrawn();
                float dR = -1.f, dL = -1.f;
                for (int h2 = 0; h2 < 2; ++h2) {
                    float wp[3], wq[3], pad;
                    if (!GrabDiag::WeaponSegmentU(h2 == 1, wp, wq, &pad)) continue;
                    float palm[3];
                    if (!HandBox::BoxCenterWorldU(h2, 3, palm)) continue;
                    const float dx = wp[0]-palm[0], dy = wp[1]-palm[1], dz = wp[2]-palm[2];
                    (h2 ? dL : dR) = std::sqrt(dx*dx + dy*dy + dz*dz);
                }
                logger::info("WPNSTATE drawn={} higgsColDis(R/L)={}/{} hilt-to-palm R={:.1f}u L={:.1f}u",
                             drawnNow ? 1 : 0,
                             hig->IsWeaponCollisionDisabled(false) ? 1 : 0,
                             hig->IsWeaponCollisionDisabled(true)  ? 1 : 0,
                             dR, dL);
            }
        }
        bool wpnDrawn = true;
        // -- SHEATHED-WEAPON COLLISION SHUTOFF (2026-08-08, measured) ---------------------
        // WPNSTATE telemetry through live stance flips proved all three facts at once:
        // the drawn flag tracks the stance HONESTLY (0/1 crisp on every toggle); HIGGS's
        // weapon collision body NEVER leaves the controller (hilt-to-palm ~13u while
        // sheathed -- not on the hip); and nothing ever disables its collision
        // (higgsColDis stayed 0/0 throughout). That body is the "ghost sword" physically
        // shoving hair while the hand is visibly empty. HIGGS's public API exists for
        // exactly this arbitration (slots 13-15, same calls Physical Collision VR uses),
        // so: drawn=0 -> DisableWeaponCollision, drawn=1 -> Enable. Paired with our own
        // flag so we never fight another mod's disable and only ever re-enable what WE
        // turned off.
        if (ObjectHold::ApiWeaponDrawnOnly()) {
            auto* pl = RE::PlayerCharacter::GetSingleton();
            wpnDrawn = pl && pl->AsActorState() && pl->AsActorState()->IsWeaponDrawn();
        }
        {
            static bool s_weDisabled[2] = { false, false };
            for (int h = 0; h < 2; ++h) {
                const bool left = h == 1;
                if (!hig) break;
                if (!wpnDrawn && ObjectHold::WeaponSheathedColOff() && !s_weDisabled[h]) {
                    if (!hig->IsWeaponCollisionDisabled(left)) {
                        hig->DisableWeaponCollision(left);
                        s_weDisabled[h] = true;
                        logger::info("WPNSTATE {} weapon collision OFF (sheathed) via HIGGS API",
                                     left ? "L" : "R");
                    }
                } else if ((wpnDrawn || !ObjectHold::WeaponSheathedColOff()) && s_weDisabled[h]) {
                    hig->EnableWeaponCollision(left);
                    s_weDisabled[h] = false;
                    logger::info("WPNSTATE {} weapon collision restored (drawn) via HIGGS API",
                                 left ? "L" : "R");
                }
            }
        }
        // feed the pair-rejection filter EVERY tick (identity is needed precisely when
        // sheathed; the nullptr publish below only gates ENG attribution, not this)
        if (hig)
            NpcFinger::NoteWeaponBodies(hkpOf(hig->GetWeaponRigidBody(false)),
                                        hkpOf(hig->GetWeaponRigidBody(true)), !wpnDrawn);
        if (hig && wpnDrawn)
                 Diag::PublishWeaponBodies(hkpOf(hig->GetWeaponRigidBody(false)),
                                           hkpOf(hig->GetWeaponRigidBody(true)));
        else     Diag::PublishWeaponBodies(nullptr, nullptr);
        for (int hand = 0; hand < 2; ++hand) {
            HandProbes& hp = g_hp[hand];
            hp = HandProbes{};
            for (int b = 0; b < 4; ++b) {
                float* p = hp.boxes[b].p;
                const bool ok = (b <= 1) ? HandBox::TipWorldU(hand, b, p)
                                         : HandBox::BoxCenterWorldU(hand, b, p);
                hp.boxes[b].live = ok;
            }
            // ★ PROBE 5 — HIGGS's OWN HAND BOX, THE PALM (2026-09-06). Read from HIGGS's body each
            // frame (no new body, nothing created) and ranked as a BOX exactly like the held object.
            {
                Probe& sl = hp.boxes[kSlabBox];
                GrabDiag::ObjBoxU ob{};
                if (ObjectHold::ApiPalmProbeOn() && GrabDiag::HandSlabBoxU(hand == 1, ob)) {
                    sl.box = true; sl.pad = 0.f;
                    for (int i = 0; i < 3; ++i) { sl.bc[i] = ob.c[i]; sl.bh[i] = ob.h[i]; sl.p[i] = ob.c[i]; }
                    for (int i = 0; i < 9; ++i) sl.bR[i] = ob.R[i];
                    sl.live = true;
                }
            }
            // curl: index DISTAL tip riding at the palm plate = fist. The distance is kept
            // as a CALIBRATION RECEIPT — apiLog prints it on every hand START/END so the
            // fist threshold gets set from measured open-vs-fist numbers, not guessed:
            // the first session classified an open hand as FIST on the guessed default (7).
            if (hp.boxes[1].live && hp.boxes[3].live) {
                const float dx = hp.boxes[1].p[0] - hp.boxes[3].p[0];
                const float dy = hp.boxes[1].p[1] - hp.boxes[3].p[1];
                const float dz = hp.boxes[1].p[2] - hp.boxes[3].p[2];
                hp.curlDistU = std::sqrt(dx*dx + dy*dy + dz*dz);
                hp.curled = hp.curlDistU < ObjectHold::ApiFistTipPalmU();
            }
            const bool isLeft = hand == 1;
            if (auto* vrik = Interop::GetVrik()) {
                hp.vrikIndex  = vrik->getFingerPos(isLeft, 1);
                hp.vrikMiddle = vrik->getFingerPos(isLeft, 2);
            }

            if (hp.vrikIndex > 0.55f && hp.vrikMiddle >= 0.f && hp.vrikMiddle < 0.45f)
                hp.boxes[2].live = hp.boxes[3].live = hp.boxes[kSlabBox].live = false;
            // Weapon = the blade SEGMENT (hilt->tip + radius) read off HIGGS's weapon body.
            // The first probe was the body POSITION, which sits at the HILT — prodding with
            // the blade tip never registered (user-verified miss, 2026-07-30). The point
            // fallback inside WeaponSegmentU covers unreadable shapes; its one-shot log
            // names the shape actually carried.
            if (wpnDrawn && GrabDiag::WeaponSegmentU(isLeft, hp.weapon.p, hp.weapon.q, &hp.weapon.pad)) {
                // ── BLADE-RADIUS CAP (2026-07-31, user-caught) ──────────────────────────
                // The form-bound radius is the weapon's second extent — for an axe that is
                // the blade PLANE's breadth (23u), making the probe a 46u-diameter barrel:
                // the axis can sit 6u off a capsule and still read -17u "deep". The cap
                // bounds it to something blade-THICKNESS-like. Swords/knives carry slim
                // bounds and are unaffected. 0 = uncapped.
                const float rCap = ObjectHold::ApiWeaponRMaxU();
                if (rCap > 0.f && hp.weapon.pad > rCap) hp.weapon.pad = rCap;
                hp.weapon.seg  = true;
                hp.weapon.live = true;
                // name = the equipped weapon in that hand (display name; may be empty)
                if (auto* pl = RE::PlayerCharacter::GetSingleton()) {
                    if (auto* obj = pl->GetEquippedObject(isLeft))
                        std::snprintf(hp.weapon.name, sizeof hp.weapon.name, "%s", obj->GetName());
                }
            }

            if (wpnDrawn) {
                auto* plw = RE::PlayerCharacter::GetSingleton();
                MouthGateDecide(hp.weapon, MouthGateRule::kSrcWeapon, plw ? plw->GetEquippedObject(isLeft) : nullptr, false, nullptr);
            }
            if (hig && hig->IsHoldingObject(isLeft)) {
                if (auto* refr = hig->GetGrabbedObject(isLeft)) {
                    if (auto* grabbed = refr->As<RE::Actor>()) {
                        hp.grabActorId = grabbed->GetFormID();   // mutes the weapon vs her
                        HeldNodeOf(hig, isLeft, hp);
                    }
                    if (!refr->As<RE::Actor>()) {

                        GrabDiag::ObjBoxU ob{};
                        if (ObjectHold::ApiObjectBoxOn() && GrabDiag::ObjectBoxU(isLeft, ob)) {
                            hp.object.box = true;
                            hp.object.pad = 0.f;              // a true box needs no inflation
                            for (int i = 0; i < 3; ++i) { hp.object.bc[i] = ob.c[i]; hp.object.bh[i] = ob.h[i]; }
                            for (int i = 0; i < 9; ++i) hp.object.bR[i] = ob.R[i];
                            int ax = 0;
                            if (ob.h[1] > ob.h[ax]) ax = 1;
                            if (ob.h[2] > ob.h[ax]) ax = 2;
                            for (int i = 0; i < 3; ++i) {
                                const float d = ob.R[i*3+ax] * ob.h[ax];
                                hp.object.p[i] = ob.c[i] - d;
                                hp.object.q[i] = ob.c[i] + d;
                            }
                            hp.object.seg = true;
                            if (HeldOwnShapeOn()) HullRead(isLeft, hp.hull);

                            if (hp.hull.n >= 4 && (HeldHullSizeOn() || HeldHullLineOn())) {
                                auto* const youH = RE::PlayerCharacter::GetSingleton();
                                if (youH && !PpbApi::IsExcludedActor(youH)) {
                                    const float e[3] = { ob.R[0 * 3 + ax], ob.R[1 * 3 + ax], ob.R[2 * 3 + ax] };
                                    hp.hullCut = HullCut::Of(ob.c, e, hp.hull.v, hp.hull.n, hp.hull.rad);
                                }
                            }
                        } else if (GrabDiag::ObjectSegmentU(refr, hp.object.p, hp.object.q,
                                                     &hp.object.pad)) {
                            hp.object.seg = true;
                        } else if (auto* d3 = refr->Get3D()) {
                            const auto& wb = d3->worldBound;
                            hp.object.p[0] = wb.center.x; hp.object.p[1] = wb.center.y;
                            hp.object.p[2] = wb.center.z; hp.object.pad = wb.radius;
                            // ★ v8.9 CAP THE INFLATION (2026-08-30, user-reported yoke + collar).
                            // The bound sphere of a big device is enormous - a Devious Heavy Steel
                            // Yoke measured "d=-30.59u vs head.C2". Uncapped, EVERY capsule on her
                            // body ties for closest, so the equip site is a lottery and the gesture
                            // never resolves. The weapon path already caps its radius; objects did
                            // not.
                            const float padCap = ObjectHold::ObjectPadMaxU();   // v9.2: reach only; ranking is by dRaw
                            if (padCap > 0.f && hp.object.pad > padCap) hp.object.pad = padCap;
                        } else {
                            const auto pos = refr->GetPosition();
                            hp.object.p[0] = pos.x; hp.object.p[1] = pos.y; hp.object.p[2] = pos.z;
                        }
                        hp.object.live = true;
                        std::snprintf(hp.object.name, sizeof hp.object.name, "%s", refr->GetName());

                        {
                            GrabDiag::ObjBoxU gb{};
                            const bool        gbOk = hp.object.box || (ObjectHold::MouthGateOn() && GrabDiag::ObjectBoxU(isLeft, gb));
                            MouthGateDecide(hp.object, MouthGateRule::kSrcObject, refr->GetBaseObject(), gbOk, hp.object.box ? hp.object.bh : gb.h,
                                            (hp.object.box && hp.hullCut.ok && HeldHullSizeOn()) ? hp.hullCut.thickU : -1.f);
                        }
                    }
                }
            }
            // ── HELD-HAND SUPPRESSION (2026-07-30, user spec) ────────────────────────────
            // If THIS hand holds a weapon or an object, its bare-hand boxes are noise: your
            // palm is on the grip, so every knife contact came with a phantom FIST contact
            // from the same wand (seen in the session-4 log and wrongly defended as a
            // feature). The OTHER hand is untouched — one-handed use keeps full hand data.
            // GRAB is unaffected: grabbing an ACTOR never sets hp.object (actors are skipped).
            //
            // ★ INDEX EXCEPTION (2026-07-31, user: "send a line for each hand IF both are in
            // contact"): full muting made a holding hand INVISIBLE — with a weapon carried
            // all session, that wand could never report a touch, so two-hand interactions
            // read one-handed. But the grip noise is the PALM and SLAB (they ride the grip);
            // a deliberately EXTENDED index is a poke. VRIK separates the two from the
            // controller itself: gripping keeps the index on the trigger (reads closed),
            // pointing it off-trigger reads open. So while holding: palm+slab always muted,
            // index boxes stay live only while VRIK says the finger is extended.
            // VRIK absent (-1) fails closed = the old full mute. apiSuppressHeldHand 2 =
            // strict full mute (the pre-exception behaviour) for consumers that want it.
            if (ObjectHold::ApiSuppressHeldHand() && (hp.weapon.live || hp.object.live)) {
                // 2026-09-06 (user): the code default is now STRICT (2) — "there is a reason the
                // player is holding the apple, it's deliberate": the held thing reports, the hand
                // does not. The 07-31 index exception survives only as knob value 1.
                hp.boxes[2].live = hp.boxes[3].live = hp.boxes[kSlabBox].live = false;   // 3-finger boxes + the palm box
                const bool idxOpen = hp.vrikIndex > 0.55f;
                if (ObjectHold::ApiSuppressHeldHandStrict() || !idxOpen)
                    hp.boxes[0].live = hp.boxes[1].live = false;  // index pair
            }

            if (HandBox::HandAway(hand)) HandBox::NoteAwayDrop(hand, 1);
            if (HandBox::HiggsAway(hand) || HandBox::HandLost(hand)) {
                if (hp.boxes[kSlabBox].live || hp.weapon.live || hp.object.live) HandBox::NoteAwayDrop(hand, 2);
                hp.boxes[kSlabBox].live = hp.weapon.live = hp.object.live = false;
            }
        }
    }

    // ── the per-(actor, hand, class) nearest-capsule find ───────────────────
    struct Hit {
        bool  found = false;
        float dist  = 1e9f;    // surface distance (probe pad already subtracted)
        int   slot = 0, child = 0;
        bool  left = false;
        int   viaBox = -1;     // which hand box made the nearest contact (kClsHand only)
        float rank = 1e9f;   // v9.2: TRUE surface distance, used only to pick the nearest capsule
};

    struct ScanSays {
        std::uint8_t  stage[2][kClsCount][4]{};
        std::uint8_t  pct[2][kClsCount][4]{};
        std::uint32_t live = 0;
        bool          six = false;
        bool          mouthOk = false;
        void In(int a_hand, int a_cls, int a_kind, int a_stage)
        {
            auto& s = stage[a_hand][a_cls][a_kind & 3];
            if (a_stage > s) s = static_cast<std::uint8_t>(a_stage);
        }
    };
    constexpr int kViaScrotum = 9;
    struct Took { std::uint32_t id = 0; std::uint64_t tick = 0; };
    Took          g_took[kMaxRoster]{};
    std::uint64_t g_apiTick = 0;

    constexpr bool IsOpeningPlace(int a_sub, int a_area)
    {
        return a_sub == PPBAPI::kSubIntimateExternal || a_sub == PPBAPI::kSubVaginalOpening || a_sub == PPBAPI::kSubVaginalDeep || a_sub == PPBAPI::kSubVaginalDeepest || a_sub == PPBAPI::kSubAnalOpening ||
               a_sub == PPBAPI::kSubAnalDeep || a_area == PPBAPI::kAreaVagina || a_area == PPBAPI::kAreaAnus;
    }
    inline bool SmallEnough(const Probe& a_obj) { return a_obj.mgAvgU >= 0.f && a_obj.mgAvgU <= ObjectHold::MouthGateSizeU(); }
    MouthGateRule::Said g_osSaid[2];
    void OpenSizeSay(RE::Actor* a_actor, int a_hand, const Probe& p)
    {
        MouthGateRule::Out o;
        o.accept = SmallEnough(p);
        o.crit   = o.accept ? MouthGateRule::kCritSize : MouthGateRule::kCritNone;
        o.why    = o.accept ? MouthGateRule::kWhyNone : (p.mgAvgU >= 0.f ? MouthGateRule::kWhyTooBig : MouthGateRule::kWhyNoBox);
        MouthGateRule::Said& s  = g_osSaid[a_hand & 1];
        const unsigned int   id = a_actor->GetFormID();
        if (!MouthGateRule::SayNow(s, id, MouthGateRule::kSrcObject, p.mgFormId, o)) return;
        s.actor = id; s.src = MouthGateRule::kSrcObject; s.form = p.mgFormId; s.crit = o.crit; s.why = o.why;
        const char* nm = a_actor->GetName();
        logger::info("API OPENSIZE {:08X} '{}' hand {} '{}' ({:08X}) {} -> {} [apiOpenSize 1, mouthGateSizeU {:.1f}]", id, nm ? nm : "", a_hand ? "L" : "R", p.name, p.mgFormId,
                     p.mgAvgU >= 0.f ? fmt::format("{:.2f} u", p.mgAvgU) : std::string("its size did not read"),
                     o.accept ? "small enough: it may name her openings" : "NOT at her openings: its touch lands beside them", ObjectHold::MouthGateSizeU());
    }

    struct NearProbes {
        RE::Actor*     her = nullptr;
        struct One { std::int8_t hand, what; } it[24];
        int            n = 0;
        const float  (*gwA)[3] = nullptr;
        const float  (*gwB)[3] = nullptr;
        const float*   gwR = nullptr;
        const float   *hdA = nullptr, *hdB = nullptr, *mA = nullptr, *mB = nullptr;
        float          hdR = 0.f, mR = 0.f;
        void Add(int a_hand, int a_what) { if (n < 24) it[n++] = { static_cast<std::int8_t>(a_hand), static_cast<std::int8_t>(a_what) }; }
    };
    float NearGap(const void* a_ctx, int a_i, const float a[3], const float b[3])
    {
        const NearProbes& x = *static_cast<const NearProbes*>(a_ctx);
        const int         w = x.it[a_i].what;
        if (w == 20) return SegSegDistU(a, b, x.hdA, x.hdB) - x.hdR;
        if (w == 21) return SegSegDistU(a, b, x.mA, x.mB) - x.mR;
        if (w >= 10) return SegSegDistU(a, b, x.gwA[w - 10], x.gwB[w - 10]) - x.gwR[w - 10];
        const HandProbes& hp = g_hp[x.it[a_i].hand & 1];
        if (w == 5) return (hp.weapon.seg ? SegSegDistU(a, b, hp.weapon.p, hp.weapon.q) : SegPointDistU(a, b, hp.weapon.p)) - hp.weapon.pad;
        if (w == 6)
            return (hp.object.box ? ObjBoxOrHullU(hp, a, b, x.her) : hp.object.seg ? SegSegDistU(a, b, hp.object.p, hp.object.q) : SegPointDistU(a, b, hp.object.p)) - hp.object.pad;
        const Probe& bx = hp.boxes[w];
        return bx.box ? SegObbDistU(a, b, bx.bc, bx.bR, bx.bh) : SegPointDistU(a, b, bx.p);
    }

    struct ChokeSlot {
        std::uint32_t    actorId = 0;          // 0 = free
        bool             seen    = false;
        ChokeRule::State st[2];
        int              reach[2] = { -1, -1 };

        int              ordSig[2]    = { -1, -1 };
        bool             ordTrack[2]  = {};
        bool             ordHeld[2]   = {};
        bool             ordWait[2]   = {};
        std::uint64_t    todayOnMs[2] = {};
        std::uint64_t    waitMs[2]    = {};
    };
    ChokeSlot g_choke[kMaxRoster];
    inline bool ChokeOn(std::uint32_t id, int wand)
    {
        if (!id || wand < 0 || wand > 1) return false;
        for (const ChokeSlot& cs : g_choke)
            if (cs.actorId == id) return cs.st[wand].on;
        return false;
    }

    inline void StampChoke(PpbTouchContact& p)
    {
        p._reserved[PPBAPI::kTailChoke] = (ObjectHold::ApiChokeEnabled() && p.sourceKind <= PPBAPI::kSourceGrab &&
                                           ChokeOn(p.actorFormId, p.wand)) ? 1 : 0;
    }

    // ── WEAPON CLASS / EDGE (2026-08-01) ────────────────────────────────────────────────
    // From the equipped record's animationType — the game's own classification, so it is right
    // for mod weapons too (an "Iron Rapier" is authored as kOneHandSword and reports Sword).
    // Name-matching would break on every translation and every mod's naming whim.
    int WeaponClassOf(bool left)
    {
        auto* pl = RE::PlayerCharacter::GetSingleton();
        auto* frm = pl ? pl->GetEquippedObject(left) : nullptr;
        auto* wp = frm ? frm->As<RE::TESObjectWEAP>() : nullptr;
        if (!wp) return PPBAPI::kWeapNone;
        switch (wp->GetWeaponType()) {
        case RE::WEAPON_TYPE::kHandToHandMelee: return PPBAPI::kWeapFist;
        case RE::WEAPON_TYPE::kOneHandSword:    return PPBAPI::kWeapSword;
        case RE::WEAPON_TYPE::kOneHandDagger:   return PPBAPI::kWeapDagger;
        case RE::WEAPON_TYPE::kOneHandAxe:      return PPBAPI::kWeapAxe;
        case RE::WEAPON_TYPE::kOneHandMace:     return PPBAPI::kWeapMace;
        case RE::WEAPON_TYPE::kTwoHandSword:    return PPBAPI::kWeapGreatsword;
        case RE::WEAPON_TYPE::kTwoHandAxe:      return PPBAPI::kWeapBattleaxe;
        case RE::WEAPON_TYPE::kBow:             return PPBAPI::kWeapBow;
        case RE::WEAPON_TYPE::kStaff:           return PPBAPI::kWeapStaff;
        case RE::WEAPON_TYPE::kCrossbow:        return PPBAPI::kWeapCrossbow;
        default:                                return PPBAPI::kWeapOther;
        }
    }

    const char* WeaponClassLabel(int c)
    {
        switch (c) {
        case PPBAPI::kWeapFist:       return "Fist";
        case PPBAPI::kWeapSword:      return "Sword";
        case PPBAPI::kWeapDagger:     return "Dagger";
        case PPBAPI::kWeapAxe:        return "War axe";
        case PPBAPI::kWeapMace:       return "Mace";
        case PPBAPI::kWeapGreatsword: return "Greatsword";
        case PPBAPI::kWeapBattleaxe:  return "Battleaxe / warhammer";
        case PPBAPI::kWeapBow:        return "Bow";
        case PPBAPI::kWeapStaff:      return "Staff";
        case PPBAPI::kWeapCrossbow:   return "Crossbow";
        case PPBAPI::kWeapOther:      return "Other";
        }
        return "";
    }

    // Does it cut, crush, or stab? ⚠ Skyrim's record model has NO damage-type field — every
    // melee weapon deals one generic physical damage, and "blunt vs blade" is a property of the
    // SHAPE, not of any game data. This is therefore an honest inference from the class, not a
    // value read out of the record. A battleaxe is grouped with warhammers by animationType, so
    // that one row is genuinely ambiguous and is called BLADE (the commoner case).
    int WeaponEdgeOfClass(int c)
    {
        switch (c) {
        case PPBAPI::kWeapSword:
        case PPBAPI::kWeapAxe:
        case PPBAPI::kWeapGreatsword:
        case PPBAPI::kWeapBattleaxe:  return PPBAPI::kEdgeBlade;
        case PPBAPI::kWeapDagger:     return PPBAPI::kEdgePierce;
        case PPBAPI::kWeapMace:
        case PPBAPI::kWeapStaff:
        case PPBAPI::kWeapFist:
        case PPBAPI::kWeapBow:
        case PPBAPI::kWeapCrossbow:   return PPBAPI::kEdgeBlunt;
        }
        return PPBAPI::kEdgeNone;
    }

    // ══ ENGINE-TRUTH WEAPON CONTACTS (2026-08-01) ══════════════════════════════════════
    // Havok's narrowphase already computed the weapon-vs-capsule contact the player feels.
    // Diag's contact listener records (otherBody, shapeKey, wand); here we resolve the body
    // POINTER to (actor, slot, side) by matching against the slots of the actors we are already
    // scanning. Result: exact slot AND exact capsule child, with no segment, radius or bounding
    // box anywhere in the path — so it is correct for a rapier's swept hilt, an axe head and a
    // club alike, which no geometric approximation was.
    struct EngineHit { std::uint32_t actorId; int slot; int child; bool left; int wand; float distU; };
    EngineHit g_engHits[24];
    int       g_engN = 0;

    // ── ENGINE-HIT LATCH (2026-08-01, caught by the per-line src= tag) ──────────────────
    // Havok does not regenerate a contact point on EVERY step of a held touch, so a contact
    // that STARTED as src=ENG could END as src=GEO — and distU then jumps between two
    // different measurement systems mid-contact, which is worse than either alone. Hold the
    // last engine result briefly: the touch is still live, the engine simply had nothing new
    // to say this tick. One latch per (actor, wand); newest always wins, so a stale entry can
    // never accumulate. kEngHoldTicks 3 ~= 0.75s at apiHz 4.
    struct EngineLatch { std::uint32_t actorId; int wand; EngineHit hit; std::uint64_t tick; bool live; };
    EngineLatch g_engLatch[8]{};
    std::uint64_t g_engTick = 0;
    constexpr std::uint64_t kEngHoldTicks = 3;

    void LatchEngineHit(const EngineHit& h)
    {
        EngineLatch* slot = nullptr;
        for (auto& L : g_engLatch)
            if (L.live && L.actorId == h.actorId && L.wand == h.wand) { slot = &L; break; }
        if (!slot) for (auto& L : g_engLatch) if (!L.live) { slot = &L; break; }
        if (!slot) slot = &g_engLatch[0];                       // table full: recycle the first
        *slot = { h.actorId, h.wand, h, g_engTick, true };
    }

    bool EngineHitFor(std::uint32_t actorId, int wand)
    {
        for (const auto& L : g_engLatch)
            if (L.live && L.actorId == actorId && (L.wand & 1) == (wand & 1)) return true;
        return false;
    }

    void CollectEngineWeaponHits(int nRoster)
    {
        ++g_engTick;
        g_engN = 0;
        // age the latches out first, so a weapon that left never keeps answering
        for (auto& L : g_engLatch)
            if (L.live && g_engTick - L.tick > kEngHoldTicks) L.live = false;
        Diag::WeaponContact raw[24];
        const int n = Diag::DrainWeaponContacts(raw, 24);
        if (n <= 0) return;
        for (int i = 0; i < n && g_engN < 24; ++i) {
            if (!raw[i].otherBody) continue;

            if (HandBox::HiggsAway(raw[i].wand & 1) || HandBox::HandLost(raw[i].wand & 1)) continue;
            for (int ai = 0; ai < nRoster; ++ai) {
                RE::Actor* a = g_roster[ai].actor;
                if (!a) continue;
                bool done = false;
                for (int slot = 0; slot < 12 && !done; ++slot)
                    for (int side = 0; side < 2; ++side) {
                        void* b = GrabDiag::SlotBodyRaw(a, slot, side != 0);
                        if (!b || b != raw[i].otherBody) continue;
                        // Havok metres -> game units; this is the engine's REAL separating
                        // distance, so a graze and a deep press no longer look identical.
                        const EngineHit eh = { a->GetFormID(), slot, (int)raw[i].child,
                                               side != 0, raw[i].wand,
                                               raw[i].distHavok * 69.9422f };   // havok m -> game u
                        g_engHits[g_engN++] = eh;
                        LatchEngineHit(eh);
                        done = true; break;
                    }
                if (done) break;
            }
        }
    }

    // ── ENGINE-TRUTH HAND TOUCHES (2026-09-07, report 33 §8.3) — resolved EVERY FRAME ──────────
    // The pointer -> (actor, slot, side) walk is the weapon path's, cached per body: bodies are
    // stable until a ragdoll rebuild, so one FindNode re-check per touched body per frame replaces
    // 24 x roster node walks. A cache hit that no longer matches falls back to the full search.
    struct EngTouchRec { PpbApi::EngineTouch t; bool live; };
    EngTouchRec g_engTouch[16]{};                    // v11.1b: one record per (actor, HAND) — two hands may touch one actor in a frame
    struct BodyResCache { void* body; std::uint32_t actorId; int slot; bool left; };
    BodyResCache g_bodyRes[32]{};
    int          g_bodyResN = 0;
    // v11.1b negative cache (review): a body the roster could NOT resolve — a corpse (DeadBip, never NoteDriven), an
    // excluded actor, the 9th+ NPC — is not re-walked 24 x roster times every frame; the miss holds 8 frames or until
    // the roster size changes.
    struct BodyMiss { void* body; std::uint32_t frame; int rosterN; };
    BodyMiss      g_bodyMiss[16]{};
    int           g_bodyMissN = 0;
    std::uint32_t g_engFrame  = 0;

    inline double NowSec() {
        return std::chrono::duration_cast<std::chrono::duration<double>>(
            std::chrono::steady_clock::now().time_since_epoch()).count();
    }
    inline bool TrunkSlotEng(int slot) { return slot == 3 || slot == 4 || slot == 5 || slot == 6 || slot == 7 || slot == 8 || slot == 11; }

    bool ResolveNpcBody(void* body, const RosterEntry* roster, int nRoster,
                        std::uint32_t& actorId, int& slot, bool& left)
    {
        for (int i = 0; i < g_bodyMissN; ++i) {                     // negative cache first
            if (g_bodyMiss[i].body != body) continue;
            if (g_engFrame - g_bodyMiss[i].frame < 8 && g_bodyMiss[i].rosterN == nRoster) return false;
            g_bodyMiss[i] = g_bodyMiss[--g_bodyMissN];              // expired or the roster changed — try again
            break;
        }
        // positive cache: validate with ONE node walk
        for (int i = 0; i < g_bodyResN; ++i) {
            if (g_bodyRes[i].body != body) continue;
            for (int ai = 0; ai < nRoster; ++ai) {
                RE::Actor* a = roster[ai].actor;
                if (!a || a->GetFormID() != g_bodyRes[i].actorId) continue;
                if (GrabDiag::SlotBodyRaw(a, g_bodyRes[i].slot, g_bodyRes[i].left) == body) {
                    actorId = g_bodyRes[i].actorId; slot = g_bodyRes[i].slot; left = g_bodyRes[i].left;
                    return true;
                }
            }
            g_bodyRes[i] = g_bodyRes[--g_bodyResN];   // stale (rebuilt ragdoll / actor gone) — drop, re-search
            break;
        }
        for (int ai = 0; ai < nRoster; ++ai) {
            RE::Actor* a = roster[ai].actor;
            if (!a) continue;
            for (int s = 0; s < 12; ++s)
                for (int side = 0; side < 2; ++side) {
                    void* b = GrabDiag::SlotBodyRaw(a, s, side != 0);
                    if (!b || b != body) continue;
                    actorId = a->GetFormID(); slot = s; left = side != 0;
                    if (g_bodyResN < 32) g_bodyRes[g_bodyResN++] = { body, actorId, slot, left };
                    else                 g_bodyRes[0] = { body, actorId, slot, left };
                    return true;
                }
        }
        if (g_bodyMissN < 16) g_bodyMiss[g_bodyMissN++] = { body, g_engFrame, nRoster };
        else                  g_bodyMiss[g_engFrame % 16] = { body, g_engFrame, nRoster };
        return false;
    }

    inline void* HkpOfWrapper(RE::NiObject* ni)
    {
        if (!ni) return nullptr;
        auto* hk = *reinterpret_cast<void**>(reinterpret_cast<std::uintptr_t>(ni) + 0x10);
        return (reinterpret_cast<std::uintptr_t>(hk) & 7) ? nullptr : hk;
    }

    void CollectEngineHandTouches(const RosterEntry* roster, int nRoster)
    {
        ++g_engFrame;
        const double now = NowSec();
        for (auto& r : g_engTouch)                       // age out (2 s) — a stale entry must never anchor
            if (r.live && now - r.t.tS > 2.0) r.live = false;
        // ── v11.1b census receipt: prints when the collision thread's count moved, at most every 5 s. This is how a
        // classifier that has stopped matching is SEEN — the first build produced a whole session of `anchor api`.
        {
            static std::uint32_t s_lastPairs = 0; static double s_lastLog = -1e9;
            std::uint32_t pairs = 0, la = 0, lb = 0, stamps = 0;
            Diag::HandStampCensus(pairs, la, lb, stamps);
            if (pairs != s_lastPairs && now - s_lastLog > 5.0) {
                s_lastPairs = pairs; s_lastLog = now;
                logger::info("ENGSTAMP census: {} layer-56 contact events so far; last pair: 56-side 0x{:08X} (part {} bit15 {}) "
                             "vs 0x{:08X} (layer {} part {} bit15 {}); {} hand stamps written, roster {}",
                             pairs, la, (la >> 8) & 0x1Fu, (la & 0x8000u) ? 1 : 0,
                             lb, lb & 0x7Fu, (lb >> 8) & 0x1Fu, (lb & 0x8000u) ? 1 : 0, stamps, nRoster);
            }
        }
        Diag::HandContact raw[Diag::kHandContactRing];   // the whole ring, so max never truncates the newest
        const int n = Diag::DrainHandContacts(raw, Diag::kHandContactRing);
        if (n <= 0 || nRoster <= 0) return;
        // dedupe ACCEPTED (npcBody, hand) pairs and FAILED bodies separately (review): a stamp rejected for lack of a
        // hand must not eat a later valid stamp on the same body this frame.
        struct SeenOk { void* body; int hand; };
        SeenOk seenOk[Diag::kHandContactRing]; int nOk = 0;
        void*  seenFail[32]; int nFail = 0;
        static int s_receipts = 0;                       // the first 8 resolutions speak, then silence
        for (int i = 0; i < n; ++i) {
            if (!raw[i].npcBody) continue;
            bool skip = false;
            for (int k = 0; k < nFail; ++k) skip |= (seenFail[k] == raw[i].npcBody);
            if (skip) continue;
            int hand = -1;
            if      (raw[i].part == 3) hand = 0;
            else if (raw[i].part == 5) hand = 1;
            else                        hand = HandBox::HandOfBody(raw[i].playerBody);   // a PPB finger box; -1 = not ours
            if (hand < 0) {                                                               // fail closed: no hand, no anchor
                if (s_receipts < 8) { ++s_receipts;
                    logger::info("ENGSTAMP drop: player body 0x{:X} (part {}, src {}) is not one of our hand boxes — no hand, no anchor",
                                 (std::uintptr_t)raw[i].playerBody, raw[i].part, raw[i].src); }
                continue;
            }

            const bool higgsPart = raw[i].part == 3 || raw[i].part == 5;
            if (higgsPart) {
                auto* hig = Interop::GetHiggs();
                void* hbody = hig ? HkpOfWrapper(hig->GetHandRigidBody(hand == 1))   : nullptr;
                void* wbody = hig ? HkpOfWrapper(hig->GetWeaponRigidBody(hand == 1)) : nullptr;
                if (!raw[i].playerBody || (raw[i].playerBody != hbody && raw[i].playerBody != wbody)) {
                    static double s_idLogS = -1e9; static std::uint32_t s_idN = 0;
                    ++s_idN;
                    if (now - s_idLogS >= 1.0) {
                        s_idLogS = now;
                        logger::info("ENGSTAMP drop: part-{} body 0x{:X} is NOT HIGGS's {} hand or weapon body (0x{:X} / 0x{:X}) "
                                     "— not the player's hand, dropped ({} such so far)",
                                     raw[i].part, (std::uintptr_t)raw[i].playerBody, hand ? "L" : "R",
                                     (std::uintptr_t)hbody, (std::uintptr_t)wbody, s_idN);
                    }
                    continue;
                }
            }
            if (ObjectHold::HandBoxAwayGate() >= 2) {
                const std::uint32_t bit = higgsPart ? (hand == 0 ? HandBox::kAwayHiggsR : HandBox::kAwayHiggsL)
                                                    : (hand == 0 ? HandBox::kAwayBoxR   : HandBox::kAwayBoxL);
                if (((raw[i].awayMask | HandBox::AwayMaskLive()) & bit) || HandBox::HandLost(hand)) {
                    HandBox::NoteAwayDrop(hand, 0);
                    static double s_awayLogS = -1e9; static std::uint32_t s_awayN = 0;
                    ++s_awayN;
                    if (now - s_awayLogS >= 1.0) {
                        s_awayLogS = now;
                        float aU = -1.f, hwU = -1.f;
                        HandBox::AwayNumbers(hand, &aU, &hwU);
                        logger::info("ENGSTAMP drop: hand {} ({}) is AWAY from the player's real hand — stamp dropped "
                                     "(mask at stamp 0x{:X}, now 0x{:X}; awayU {:.1f} higgs-wand {:.1f}; {} such so far)",
                                     hand ? "L" : "R",
                                     raw[i].src == 1 ? "weapon" : raw[i].src == 2 ? "finger box" : "HIGGS hand",
                                     raw[i].awayMask, HandBox::AwayMaskLive(), aU, hwU, s_awayN);
                    }
                    continue;
                }
            }
            for (int k = 0; k < nOk; ++k) skip |= (seenOk[k].body == raw[i].npcBody && seenOk[k].hand == hand);
            if (skip) continue;
            std::uint32_t actorId = 0; int slot = -1; bool left = false;
            if (!ResolveNpcBody(raw[i].npcBody, roster, nRoster, actorId, slot, left)) {
                if (nFail < 32) seenFail[nFail++] = raw[i].npcBody;
                if (s_receipts < 8) { ++s_receipts;
                    logger::info("ENGSTAMP drop: NPC body 0x{:X} is not on the {}-actor roster (corpse / excluded / out of range) — no anchor",
                                 (std::uintptr_t)raw[i].npcBody, nRoster); }
                continue;
            }
            if (nOk < Diag::kHandContactRing) seenOk[nOk++] = { raw[i].npcBody, hand };
            EngTouchRec* rec = nullptr;
            for (auto& r : g_engTouch) if (r.live && r.t.actorId == actorId && r.t.hand == hand) { rec = &r; break; }
            if (!rec) for (auto& r : g_engTouch) if (!r.live) { rec = &r; break; }
            if (!rec) rec = &g_engTouch[0];
            // prefer a TRUNK stamp over a non-trunk one from the SAME frame (a hand cupping the shoulder while pressing
            // the chest must not hide the chest from pushStepAnchorTrunkOnly — review)
            if (rec->live && rec->t.tS == now && TrunkSlotEng(rec->t.slot) && !TrunkSlotEng(slot)) continue;
            rec->t = { actorId, slot, (int)raw[i].child, left, hand, raw[i].src, now };
            rec->live = true;
            if (s_receipts < 8) { ++s_receipts;
                float aU = -1.f, hwU = -1.f;
                HandBox::AwayNumbers(hand, &aU, &hwU);
                logger::info("ENGSTAMP ok: actor {:08X} slot {}{} child {} <- hand {} ({}) — the engine saw the contact; PushStep anchors on it "
                             "| awayU {:.1f} higgs-wand {:.1f}",
                             actorId, slot, left ? "L" : "", (int)raw[i].child, hand ? "L" : "R",
                             raw[i].src == 1 ? "weapon" : raw[i].src == 2 ? "finger box" : "HIGGS hand", aU, hwU); }
        }
    }

    namespace TW = TouchWordRule;
    struct WordShot { std::uint32_t id = 0; std::uint64_t ms = 0; bool have = false; TW::Shot s; };
    WordShot g_wordPrev[kMaxRoster];
    WordShot g_wordNow[kMaxRoster];
    struct WordEng { std::uint32_t id = 0; int hand = -1; double lastStampS = -1e9; std::uint64_t ms = 0; bool have = false; TW::Shot s; };
    WordEng g_wordEng[16];
    std::atomic<std::uint32_t> g_wordWatch[kMaxRoster]{};
    bool g_wordWatchAny = false;
    TW::Touch    g_wordRaw[kMaxContacts];
    TW::Shot     g_wordRawZero[kMaxContacts];
    std::uint8_t g_wordRawByte[kMaxContacts]{};
    TW::Touch    g_wordDig[kMaxDigest];
    TW::Shot     g_wordDigZero[kMaxDigest];
    std::uint8_t g_wordDigByte[kMaxDigest]{};
    TW::Params   g_wordP  = TW::Compiled();
    bool         g_wordOn = false;
    bool         g_wordFurn = false;
    struct WordNow { bool on = false; int why = TW::kOk; std::uint32_t id = 0; const TW::Shot* cur = nullptr; const WordShot* prev = nullptr; bool prevAdjacent = false; };

    void WordWatchClear()
    {
        if (!g_wordWatchAny) return;
        for (auto& w : g_wordWatch) w.store(0u, std::memory_order_relaxed);
        g_wordWatchAny = false;
    }
    void WordParams(TW::Params& p)
    {
        p.gentle[TW::kGNone] = 0.f;
        p.firm[TW::kGNone]   = std::numeric_limits<float>::quiet_NaN();
        for (int g = 1; g < TW::kGroups; ++g) {
            p.gentle[g] = ObjectHold::ApiWordBarU(g);
            p.firm[g]   = ObjectHold::ApiWordFirmU(g);
        }
        p.firmX   = ObjectHold::ApiWordFirmX();
        p.gentleS = ObjectHold::ApiWordGentleS();
        p.jumpU   = ObjectHold::ApiWordJumpU();

        p.swing      = ObjectHold::ApiWordSwingOn();
        p.swingU     = ObjectHold::ApiWordSwingU();
        p.swingFirmU = ObjectHold::ApiWordSwingFirmU();
        p.dentFirmU  = ObjectHold::ApiWordDentFirmU();
        p.runCarry   = ObjectHold::ApiWordRunCarryOn();
        p.tapGentle  = ObjectHold::ApiWordTapGentleOn();
        p.pushFirm   = ObjectHold::ApiWordPushFirmOn();
        p.eye        = ObjectHold::ApiWordEyeU() > 0.f;
    }

    void WordShoot(RE::Actor* a, TW::Shot& s)
    {
        s = TW::Shot{};
        if (!a) return;
        const std::uint32_t id = a->GetFormID();
        s.jOk = ArmIK::GetWordGaps(id, TW::kJointKey, TW::kJoints, s.j);
        TouchReaders::PiecePlace pp[2 * TW::kMaxPiece + 8];
        const auto take = [&](int n, int hR, int hL) {
            for (int i = 0; i < n; ++i) {
                const int h = pp[i].side ? hL : hR;
                const int k = pp[i].piece;
                if (k < 0 || k >= TW::kMaxPiece || !pp[i].epoch) continue;
                if (s.epoch[h] && s.epoch[h] != pp[i].epoch) continue;
                s.epoch[h] = pp[i].epoch;
                s.pOk[h] |= 1u << k;
                for (int q = 0; q < 3; ++q) s.p[h][k][q] = pp[i].p[q];
            }
        };
        take(PpbBreast::Softbody::ReadShellPlaces(id, pp, static_cast<int>(std::size(pp))), TW::kHBreastR, TW::kHBreastL);
        take(PpbButt::ReadPadPlaces(id, pp, static_cast<int>(std::size(pp))), TW::kHButtR, TW::kHButtL);
        const RE::NiPoint3 p = a->GetPosition();
        s.pos[0] = p.x; s.pos[1] = p.y; s.pos[2] = p.z;
        s.posOk = std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z);
    }

    int WordWhyNotV2(RE::Actor* a, std::uint32_t id)
    {
        if (a->IsInRagdollState()) return TW::kWhyRagdoll;
        int sit = 0;
        if (auto* st = a->AsActorState()) {
            if (st->GetKnockState() != RE::KNOCK_STATE_ENUM::kNormal) return TW::kWhyKnocked;
            if (st->IsSwimming()) return TW::kWhySwim;
            sit = static_cast<int>(st->GetSitSleepState());
        }
        if (a->IsInKillMove()) return TW::kWhyKillMove;
        if (SceneGate::InScene(a)) return TW::kWhyScene;
        if (!a->IsAIEnabled()) return TW::kWhyLoose;
        if (g_hp[0].grabActorId == id || g_hp[1].grabActorId == id) return TW::kWhyHeld;
        if (const int seat = TW::SeatWhy(sit, a->IsOnMount(), ArmIK::PushFurnitureVerdict(a) != ArmIK::kFurnFree); seat != TW::kOk) return seat;
        if (a->IsMoving() || PushStep::IsDrivingActor(id)) return TW::kWhyMoving;
        if (auto* st = a->AsActorState(); st && st->IsSprinting()) return TW::kWhyMoving;
        return TW::kOk;
    }
    int WordWhyNot(RE::Actor* a, std::uint32_t id)
    {
        if (g_wordFurn) return WordWhyNotV2(a, id);
        if (a->IsInRagdollState()) return TW::kWhyRagdoll;
        if (auto* st = a->AsActorState()) {
            if (st->GetKnockState() != RE::KNOCK_STATE_ENUM::kNormal) return TW::kWhyKnocked;
            if (st->IsSwimming()) return TW::kWhySwim;
            if (st->GetSitSleepState() != RE::SIT_SLEEP_STATE::kNormal) return TW::kWhySeated;
        }
        if (a->IsInKillMove()) return TW::kWhyKillMove;
        if (ArmIK::PushFurnitureVerdict(a) != ArmIK::kFurnFree) return TW::kWhySeated;
        if (SceneGate::InScene(a)) return TW::kWhyScene;
        if (!a->IsAIEnabled()) return TW::kWhyLoose;
        if (g_hp[0].grabActorId == id || g_hp[1].grabActorId == id) return TW::kWhyHeld;
        if (a->IsMoving() || PushStep::IsDrivingActor(id)) return TW::kWhyMoving;
        if (auto* st = a->AsActorState(); st && st->IsSprinting()) return TW::kWhyMoving;
        return TW::kOk;
    }

    void WordEngineFrame(const RosterEntry* roster, int nRoster, bool a_apiOn)
    {
        if (!a_apiOn || !ObjectHold::ApiWordOn()) return;
        const double nowS = NowSec();
        auto* const  you  = RE::PlayerCharacter::GetSingleton();
        for (const auto& r : g_engTouch) {
            if (!r.live || nowS - r.t.tS > 0.05 || r.t.src == 1 || r.t.hand < 0 || r.t.hand > 1) continue;
            WordEng* e = nullptr;
            for (auto& x : g_wordEng)
                if (x.id == r.t.actorId && x.hand == r.t.hand) { e = &x; break; }
            if (!e) {
                e = &g_wordEng[0];
                for (auto& x : g_wordEng)
                    if (x.lastStampS < e->lastStampS) e = &x;
                *e      = WordEng{};
                e->id   = r.t.actorId;
                e->hand = r.t.hand;
            }
            if (!(r.t.tS > e->lastStampS)) continue;
            const bool fresh = r.t.tS - e->lastStampS > 0.5;
            e->lastStampS    = r.t.tS;
            if (!fresh) continue;
            bool apiHas = false;
            for (const Contact& ct : g_contacts) apiHas = apiHas || (ct.live && ct.actorId == r.t.actorId && ct.wand == r.t.hand);
            if (apiHas) continue;
            RE::Actor* a = nullptr;
            for (int i = 0; i < nRoster; ++i)
                if (roster[i].id == r.t.actorId) { a = roster[i].actor; break; }
            e->have = false;
            if (!a || !you || PpbApi::IsExcludedActor(a) || PpbApi::IsExcludedActor(you)) continue;
            WordShoot(a, e->s);
            e->ms   = NowMs();
            e->have = true;
        }
    }

    int WordZero(const WordNow& wn, int cls, int hand, std::uint64_t nowMs, TW::Shot& out)
    {
        const float         hz     = ObjectHold::ApiHz();
        const std::uint64_t tickMs = static_cast<std::uint64_t>(1000.f / (hz < 1.f ? 1.f : hz));
        if (cls == kClsHand)
            for (const WordEng& e : g_wordEng)
                if (e.have && e.id == wn.id && e.hand == hand && nowMs >= e.ms && nowMs - e.ms <= tickMs + 500) { out = e.s; return TW::kZeroEngine; }
        if (wn.prev && nowMs >= wn.prev->ms && nowMs - wn.prev->ms <= (std::max)(static_cast<std::uint64_t>(1000), tickMs * 5 / 2)) { out = wn.prev->s; return TW::kZeroTick; }
        out = *wn.cur;
        return TW::kZeroLate;
    }

    void WordReact(TW::Touch& t, std::uint32_t id, int hand, std::uint64_t sinceMs)
    {
        if (!g_wordP.pushFirm || t.zero == TW::kZeroNone || hand < 0 || hand > 1) return;
        std::uint64_t at = 0;
        int           k  = 0;
        if (PushStep::LastReaction(id, hand, at, k) && at >= sinceMs) TW::React(t, k);
    }
    void WordFold(TW::Touch& t, TW::Shot& zero, const WordNow& wn, const TW::What& w, int kind, std::uint64_t nowMs, int hand, std::uint64_t sinceMs)
    {
        if (t.zero == TW::kZeroNone) return;
        WordReact(t, wn.id, hand, sinceMs);
        float u = 0.f, mean = -1.f;
        bool  hv = false, read = false, jump = false;
        const bool furn = wn.why == TW::kWhyFurniture;
        if ((wn.why == TW::kOk || furn) && w.group != TW::kGNone && TW::SourceGets(kind) && wn.cur) {
            const TW::What wm = furn ? TW::HavokOnly(w) : w;
            read = TW::Disp(*wn.cur, zero, wm, u, &hv, &mean);
            if (!read && TW::Rezero(zero, *wn.cur, wm)) {
                t.noGentle = true;
                read       = TW::Disp(*wn.cur, zero, wm, u, &hv, &mean);
            }
            jump = wn.prevAdjacent && TW::Jumped(*wn.cur, wn.prev->s, wm, g_wordP.jumpU);
        }
        TW::Fold(t, g_wordP, kind, wn.why, w, read, u, hv, jump, static_cast<double>(nowMs) / 1000.0, mean);
    }

    void WordAtEnd(TW::Touch& t, std::uint32_t id, int hand, std::uint64_t sinceMs, std::uint8_t& a_byte)
    {
        if (!g_wordOn || t.zero == TW::kZeroNone) return;
        auto* const a   = RE::TESForm::LookupByID<RE::Actor>(id);
        auto* const you = RE::PlayerCharacter::GetSingleton();
        if (!a || !you || PpbApi::IsExcludedActor(a) || PpbApi::IsExcludedActor(you)) return;
        const bool firmWas = t.firm;
        WordReact(t, id, hand, sinceMs);
        int w = a_byte;
        if (t.firm && !firmWas && !t.spoiled) w = PPBAPI::kTouchFirm;
        const int e = TW::EndWord(t, g_wordP, w);
        t.tapped    = e == PPBAPI::kTouchGentle && w != PPBAPI::kTouchGentle;
        a_byte      = static_cast<std::uint8_t>(e);
    }

    inline bool StoodDown(const TouchSurface::Set& set, const CDesc::ChildDesc* cd)
    {
        if (!cd || !(cd->flags & CDesc::kPartFallback) || cd->level < 1 || cd->level > 3) return false;
        const int  s  = cd->side == 'L' ? 1 : 0;
        const int  up = cd->part == CDesc::BodyPart::Breast ? set.breastUp[s] : cd->part == CDesc::BodyPart::Butt ? set.buttUp[s] : 0;
        return ((up >> cd->level) & 1) != 0;
    }

    void ScanDepth(RE::Actor* actor, std::uint32_t aid, const CDesc::FamilyDesc* nf, const TouchSurface::Set& set, ScanSays& says, Hit out[2][kClsCount], const Hit nipHit[2], const Hit& scrHit,
                   const float (*gwA)[3], const float (*gwB)[3], const float* gwR, int nGw, bool dgVag, bool dgAnal)
    {

        if (PpbApi::IsExcludedActor(actor) || NoYou()) return;
        const float touchU = ObjectHold::ApiTouchU();
        const float nipU   = NippleU();
        for (int hand = 0; hand < 2; ++hand)
            if (nipU > 0.f && nipHit[hand].found && nipHit[hand].dist <= nipU) out[hand][kClsHand] = nipHit[hand];

        float tip[3]{};
        bool  tipOk = false;
        if (nGw > 0) {
            const int   k    = nGw - 1;
            const float d[3] = { gwB[k][0] - gwA[k][0], gwB[k][1] - gwA[k][1], gwB[k][2] - gwA[k][2] };
            const float l    = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
            for (int j = 0; j < 3; ++j) tip[j] = gwB[k][j] + (l > 1e-5f ? d[j] / l * gwR[k] : 0.f);
            tipOk = std::isfinite(tip[0]) && std::isfinite(tip[1]) && std::isfinite(tip[2]);
        }

        PpbPelvis::Depth dep;
        bool  rig = PpbPelvis::TakeDepth(aid, dep);
        Took* tk  = nullptr;
        for (Took& t : g_took)
            if (t.id == aid) tk = &t;
        if (!tk || tk->tick + 1 != g_apiTick) rig = PpbPelvis::NowDepth(aid, dep);
        if (!tk) tk = std::min_element(g_took, g_took + kMaxRoster, [](const Took& x, const Took& y) { return x.tick < y.tick; });
        *tk = { aid, g_apiTick };
        for (int op = 0; op < 2; ++op) {
            if (!rig || !PpbPelvis::OpeningStands(aid, op)) continue;
            const bool dark = op ? dgAnal : dgVag;
            const auto depthOf = [&](int hand, int cls, const PpbPelvis::Depth::By& y) {
                const int lv = dark ? 0 : (std::min)(static_cast<int>(y.level), op ? 2 : 3);
                says.stage[hand][cls][op + 1] = static_cast<std::uint8_t>(lv);
                says.pct[hand][cls][op + 1]   = lv && y.pct > 0.f ? static_cast<std::uint8_t>((std::min)(y.pct, 255.f)) : static_cast<std::uint8_t>(0);
                if (!lv || !DepthNamesOn()) return;

                int   ch = -1;
                float bd = 1e30f;
                for (int i = set.from[11]; i < set.from[11] + set.cnt[11]; ++i) {
                    const TouchSurface::Piece& q  = set.p[i];
                    const RolePart&            rq = PartOfRow(NewChild(nf, 11, false, q.child));
                    if (rq.stage != lv || rq.part != (op ? PPBAPI::kPartInAnus : PPBAPI::kPartInVagina)) continue;
                    float d = 1e29f;
                    if (cls == kClsGenital) d = tipOk ? SegPointDistU(q.a, q.b, tip) : 1e29f;
                    else
                        for (int bx = 0; bx < kSlabBox; ++bx)
                            if (g_hp[hand].boxes[bx].live) d = (std::min)(d, SegPointDistU(q.a, q.b, g_hp[hand].boxes[bx].p));
                    if (d < bd) { bd = d; ch = q.child; }
                }
                if (ch < 0) {
                    static constexpr CDesc::Role kFront[2][3] = { { CDesc::Role::VagEntranceRingF, CDesc::Role::VagMiddleRingF, CDesc::Role::VagDeepRingF },
                                                                  { CDesc::Role::AnalEntranceRingF, CDesc::Role::AnalDeepRingF, CDesc::Role::AnalDeepRingF } };
                    int s = -1;
                    if (!TouchSurface::AddressOf(nf, static_cast<int>(kFront[op][lv - 1]), s, ch) || s != 11) return;
                }
                Hit&       h   = out[hand][cls];
                const bool had = h.found && h.dist <= touchU;

                if (!had) h.dist = 0.f;
                if (cls == kClsGenital) h.viaBox = nGw - 1;
                else if (!had) h.viaBox = g_hp[hand].boxes[1].live ? 1 : g_hp[hand].boxes[0].live ? 0 : 3;
                h.found = true;
                h.rank  = h.dist;
                h.slot  = 11;
                h.child = ch;
                h.left  = false;
            };
            if (nGw > 0) depthOf(0, kClsGenital, dep.by[op][0]);
            for (int hand = 0; hand < 2; ++hand) {
                bool fingers = false;
                for (int bx = 0; bx < kSlabBox; ++bx) fingers = fingers || g_hp[hand].boxes[bx].live;
                if (fingers) depthOf(hand, kClsHand, dep.by[op][1 + hand]);
            }
        }

        const TouchSurface::Piece *e = nullptr, *d = nullptr;
        for (int i = set.from[3]; i < set.from[3] + set.cnt[3]; ++i) {
            const CDesc::ChildDesc* const rw = NewChild(nf, 3, false, set.p[i].child);
            if (rw && (rw->mouthGate & CDesc::kMgSensorEntrance)) e = &set.p[i];
            if (rw && (rw->mouthGate & CDesc::kMgSensorDeep)) d = &set.p[i];
        }
        says.mouthOk = e != nullptr && d != nullptr;
        const auto mouthOf = [&](const float t[3]) {
            return !e || !d ? 0 : StrandRule::AtMouthBack(d->a, d->b, d->r, t) ? 2 : StrandRule::InMouth(e->a, e->b, e->r, d->a, d->b, d->r, t) ? 1 : 0;
        };
        for (int hand = 0; hand < 2; ++hand) {
            int   st = g_hp[hand].boxes[1].live ? mouthOf(g_hp[hand].boxes[1].p) : 0;
            float t3[3];
            if (g_hp[hand].boxes[3].live && HandBox::TipWorldU(hand, 3, t3)) st = (std::max)(st, mouthOf(t3));
            says.stage[hand][kClsHand][3] = static_cast<std::uint8_t>(st);
        }
        says.stage[0][kClsGenital][3] = static_cast<std::uint8_t>(tipOk ? mouthOf(tip) : 0);

        if (scrHit.found && scrHit.dist <= touchU && !(out[0][kClsGenital].found && out[0][kClsGenital].dist <= touchU)) out[0][kClsGenital] = scrHit;
    }

    void ScanActor(RE::Actor* actor, Hit out[2][kClsCount], ScanSays& says)
    {
        // Interior-sensor race — filled by the body-slot loop, applied as an override at
        // the bottom of this function. See the isSensor comment in the loop.
        Hit sens[2][kClsCount]{};
        // ── GRAB MUTES THE WEAPON vs the grabbed actor (2026-07-31, user-caught) ────────
        // A hand HIGGS-grabbing THIS actor is holding her, not wielding at her — the weapon
        // rides the grip wherever the grab goes, so its contacts on HER are pure phantoms
        // (the axe-in-the-leg-holding-hand reported "cervix -16.9u dur=13.6s" while the
        // OTHER hand did the actual touching). Weapon stays live vs every other actor.
        const std::uint32_t aid = actor->GetFormID();

        const bool wwScan = GrabDiag::IsWerewolfActor(actor);

        const TouchFam tfam = TouchFamOf(actor);
        const CDesc::FamilyDesc* nf = tfam.nf;
        const std::uint32_t npcBase = actor->GetActorBase() ? actor->GetActorBase()->GetFormID() : aid;

        const bool kidScan = KidRules(actor);

        const bool heldScan = ObjectHold::ApiGrabHeldNodeOn() && !kidScan && ((g_hp[0].grabActorId == aid && g_hp[0].heldSlot >= 0) || (g_hp[1].grabActorId == aid && g_hp[1].heldSlot >= 0)) &&
                              !PpbApi::IsExcludedActor(actor) && !NoYou();

        const bool dgVag  = !kidScan && DressGate::TouchDark(actor, DressGate::kVaginal);
        const bool dgAnal = !kidScan && DressGate::TouchDark(actor, DressGate::kAnal);
        const CDesc::FamilyDesc* dgFam = (dgVag || dgAnal) ? (tfam.nf ? tfam.nf : tfam.lf) : nullptr;
        const auto dgDark = [&](int a_slot, bool a_left, int a_child) {
            if (!dgFam) return false;
            const int o = CDesc::DressOpeningOf(dgFam, a_slot, a_left, a_child);
            return (o == DressGate::kVaginal && dgVag) || (o == DressGate::kAnal && dgAnal);
        };
        const bool wpnOk[2] = { g_hp[0].weapon.live && g_hp[0].grabActorId != aid,
                                g_hp[1].weapon.live && g_hp[1].grabActorId != aid };

        const bool  mgAny    = wpnOk[0] || wpnOk[1] || g_hp[0].object.live || g_hp[1].object.live;
        const float mgTouchU = ObjectHold::ApiTouchU();
        // ── BREAST TOUCH PAD (2026-09-03, VRTE_API_Change_Request_BreastTouchReach) ──────────
        // The breast radius model saturates at lmBrCupSat 10.40 while the flesh does not: the
        // captured zero-slider neutrals are CBBE 9.97 / 3BA 9.63, so the clamp sits ~4% above the
        // BASE BODY and every preset larger than that gets the same ~3.15u capsule against a
        // mound that can be twice as deep. The finger therefore has to sink visibly into flesh
        // before the surface test fires — and on a light cupping touch it may never fire at all.
        //   This adds the missing reach on the CAPSULE side, keyed on the sub-region so it can
        // only ever affect the two breast children. ⛔ It is subtracted from the GATE distance
        // only, never from the RANK — see the branches below.
        // ⚠ FEMALES ONLY — ALL of them, and ONLY them. The defect this compensates for is a
        // property of the BREAST MODEL (r = lmBrRc + lmBrRm*cup, saturating at lmBrCupSat), and
        // that model only ever sizes a female's C11/C12. A MALE's spine2 C11/C12 are dialled
        // CHEST capsules — slot 6 has no male name override, so they are still called "BREAST
        // R/L", and without this gate every man in the game would have picked up 1.5u of extra
        // chest reach for a saturation defect that never applied to him.
        //   "All female skeletons" means exactly that: human, draenei, argonian and khajiit
        // females all resolve here. The BASE pad is unconditional for them (the capsule sits
        // ~1.5u inside the skin even on a zero-slider body — that is what ghostBreastPadU
        // measures); the SLOPE term needs a latched landmark measurement, so an unmeasured or
        // rejected actor degrades to the base pad rather than to a garbage extrapolation.
        const bool  brFemale  = !IsMaleActor(actor);
        const float brPadBase = (brFemale && !kidScan) ? ObjectHold::ApiBreastPadU() : 0.f;
        const float brCup     = brPadBase > 0.f ? GrabDiag::BreastCupOf(aid) : 0.f;

        const float brSatCup  = nf ? NewBreastPadSatCup() : 10.40f;
        const float brPad     = (brPadBase <= 0.f) ? 0.f
                              : brPadBase + ObjectHold::ApiBreastPadSlope() *
                                            (std::max)(0.f, brCup - brSatCup);
        // ── PLAYER GENITAL WAND (2026-08-23): a 4th source, fetched once per actor. Empty
        // whenever he has no schlong or is dressed (the TNG slot-52 gate lives in the wand's
        // own lifecycle), so every loop below simply does nothing on those frames.
        float gw2A[2][3], gw2B[2][3], gw2R = 0.f;
        int nGw = kidScan ? 0 : HandBox::WandProbeSegments(gw2A, gw2B, &gw2R);

        float gwA[ShaftSegs::kCaps][3], gwB[ShaftSegs::kCaps][3], gwRs[ShaftSegs::kCaps];
        for (int s = 0; s < nGw && s < 2; ++s) {
            std::memcpy(gwA[s], gw2A[s], sizeof gwA[s]);
            std::memcpy(gwB[s], gw2B[s], sizeof gwB[s]);
            gwRs[s] = gw2R;
        }
        PpbShlong::LiveShaft hisSh;
        if (nGw > 0 && HisShaftOn()) {
            ShaftSegs::Caps cp;
            if (PpbShlong::PlayerShaftCapsU(cp) && ShaftSegs::Good(cp)) {
                nGw = ShaftSegs::kCaps;
                for (int k = 0; k < nGw; ++k) {
                    std::memcpy(gwA[k], cp.b[k], sizeof gwA[k]);
                    std::memcpy(gwB[k], cp.a[k], sizeof gwB[k]);
                    gwRs[k] = cp.r[k];
                }
                says.six = true;
                if (!PpbShlong::ReadShaft(0x14, hisSh)) hisSh.nScr = 0;
            }
        }

        bool nipHere = false;
        int  stgHere = 0, kindHere = 0;
        const float (*const gwAp)[3] = gwA;
        const float (*const gwBp)[3] = gwB;
        // Nearest of the wand's segments to one capsule, folded into `dst` like every other
        // source. Segment-vs-segment because both sides are rods.
        // `viaBox` carries WHICH segment won — seg 0 = shaft, seg 1 = tip — so the contact can
        // name the part of him that did the touching, the same way a weapon names itself.
        const auto wandVs = [&](const float a[3], const float b[3], float r,
                                int slotV, int chV, bool leftV, Hit& dst, float capPadV) {
            for (int s = 0; s < nGw; ++s) {
                if (nipHere && s != nGw - 1) continue;
                const float dRank = SegSegDistU(a, b, gwA[s], gwB[s]) - r - gwRs[s];
                if (stgHere && dRank <= 0.f) says.In(0, kClsGenital, kindHere, stgHere);
                if (dRank < dst.rank) { dst.found = true; dst.rank = dRank;
                                        dst.dist = dRank - capPadV; dst.slot = slotV;
                                        dst.child = chV; dst.left = leftV; dst.viaBox = s; }
            }
        };
        // ── PLAYER HEAD BOX (2026-09-03): a 5th source, fetched once per actor. Empty whenever
        // the head box is off, the player is beast-formed, or a scene is running (all gated in
        // the box's own lifecycle), so every loop below simply does nothing on those frames.
        // ONE segment, running back-of-skull -> face along the box's local +Y.
        float hdA[3], hdB[3], hdR = 0.f;
        const bool hasHead = !kidScan && HandBox::HeadProbeSegment(hdA, hdB, &hdR);

        float mA[3], mB[3], mR = 0.f;
        const bool hasMouth = hasHead && HandBox::MouthProbeSegment(mA, mB, &mR);
        // Segment-vs-segment for the same reason the wand uses it: both sides are rods, and the
        // FRONT of the head must be able to win on its own (that is the kiss). `viaBox` carries
        // which HALF of the segment won — 1 = the face end, 0 = the rest of the skull — so the
        // contact can name what touched without the consumer doing geometry.
        const auto headVs = [&](const float a[3], const float b[3], float r,
                                int slotV, int chV, bool leftV, Hit& dst, float capPadV) {
            if (!hasHead) return;

            const bool bodyV = slotV >= 0 && slotV < kSlots;
            const CDesc::ChildDesc* cdV = NewChild(nf, slotV, leftV, chV);

            const CDesc::ChildDesc* fxV = nf ? nullptr : LegacyFix(tfam, slotV, leftV, chV);
            const int  depthV        = (bodyV && nf) ? (cdV ? (int)cdV->depth : (int)PPBAPI::kDepthSurface)
                                     : (bodyV && tfam.unknown) ? (int)PPBAPI::kDepthSurface
                                     : fxV ? (int)fxV->depth
                                     : SubRegionDepthOf(SubRegionOfPart(slotV, chV, !brFemale, wwScan));
            if (depthV >= PPBAPI::kDepthInside) return;
            const int  okV           = cdV ? CDesc::OrificeKindOf(cdV->orifice) : 0;
            const bool pelvicOpening = (bodyV && nf) ? (depthV == PPBAPI::kDepthOpening && (okV == 1 || okV == 2))
                                                     : (slotV == 11 && depthV == PPBAPI::kDepthOpening);
            const float dRank = (pelvicOpening || nipHere) ? 1e9f
                                              : SegSegDistU(a, b, hdA, hdB) - r - hdR;
            if (dRank < dst.rank) {
                dst.found = true; dst.rank = dRank; dst.dist = dRank - capPadV; dst.slot = slotV;
                dst.child = chV; dst.left = leftV;
                // which end of OUR segment is nearer the capsule's midpoint decides the label
                const float mid[3] = { (a[0]+b[0])*0.5f, (a[1]+b[1])*0.5f, (a[2]+b[2])*0.5f };
                const float dA = (hdA[0]-mid[0])*(hdA[0]-mid[0]) + (hdA[1]-mid[1])*(hdA[1]-mid[1]) +
                                 (hdA[2]-mid[2])*(hdA[2]-mid[2]);
                const float dB = (hdB[0]-mid[0])*(hdB[0]-mid[0]) + (hdB[1]-mid[1])*(hdB[1]-mid[1]) +
                                 (hdB[2]-mid[2])*(hdB[2]-mid[2]);
                dst.viaBox = (dB < dA) ? 1 : 0;           // 1 = the face end
            }
            if (hasMouth) {
                const float dM = SegSegDistU(a, b, mA, mB) - r - mR;
                if (dM < dst.rank) {
                    dst.found = true; dst.rank = dM; dst.dist = dM - capPadV; dst.slot = slotV;
                    dst.child = chV; dst.left = leftV; dst.viaBox = 2;   // 2 = the mouth
                }
            }
        };
        // actor-level cull: any live probe within reach of the actor's center?  Segment
        // probes (the weapon blade) test BOTH endpoints and the midpoint — a blade tip can
        // be in range while the hilt is not.
        const auto ap = actor->GetPosition();
        const float apf[3] = { ap.x, ap.y, ap.z };
        auto probeNear = [](const Probe* pr, const float t[3], float rangeU) {
            auto near1 = [&](const float* pt) {
                const float dx = pt[0]-t[0], dy = pt[1]-t[1], dz = pt[2]-t[2];
                return dx*dx + dy*dy + dz*dz < rangeU * rangeU;
            };
            if (near1(pr->p)) return true;
            if (!pr->seg) return false;
            if (near1(pr->q)) return true;
            const float mid[3] = { (pr->p[0]+pr->q[0])*0.5f, (pr->p[1]+pr->q[1])*0.5f,
                                   (pr->p[2]+pr->q[2])*0.5f };
            return near1(mid);
        };
        bool anyNear = false;
        for (int hand = 0; hand < 2 && !anyNear; ++hand) {
            const HandProbes& hp = g_hp[hand];
            const Probe* all[7] = { &hp.boxes[0], &hp.boxes[1], &hp.boxes[2], &hp.boxes[3],
                                    &hp.boxes[kSlabBox], &hp.weapon, &hp.object };
            for (const Probe* pr : all)
                if (pr->live && probeNear(pr, apf, kActorCullU)) { anyNear = true; break; }
        }
        // the wand is a probe too: without this the actor is culled before it can ever score
        for (int s = 0; s < nGw && !anyNear; ++s) {
            Probe pw{}; pw.live = true; pw.seg = true;
            std::memcpy(pw.p, gwA[s], sizeof pw.p); std::memcpy(pw.q, gwB[s], sizeof pw.q);
            if (probeNear(&pw, apf, kActorCullU)) anyNear = true;
        }
        // ...and so is the head. Same trap, same fix: a source absent from the cull is a source
        // that can never score, however real its collider is (the 2026-08-23 wand lesson —
        // "ask which LIST the consumer iterates").
        if (!anyNear && hasHead) {
            Probe ph{}; ph.live = true; ph.seg = true;
            std::memcpy(ph.p, hdA, sizeof ph.p); std::memcpy(ph.q, hdB, sizeof ph.q);
            if (probeNear(&ph, apf, kActorCullU)) anyNear = true;
        }
        if (!anyNear) {
            if (nf && !kidScan) says.live = TouchSurface::LiveParts(actor);
            return;
        }

        BreastShells shells;
        if (nf && brFemale && !kidScan) ReadBreastShells(actor, nf, shells);

        static TouchSurface::Set set;
        set.n = set.genFrom = set.genCnt = set.tailFrom = set.tailCnt = 0;
        set.stands = set.live = 0;
        set.shaftUp = false;
        for (int s = 0; s < kSlots; ++s) set.from[s] = set.cnt[s] = 0;
        for (int s = 0; s < 2; ++s) set.breastUp[s] = set.buttUp[s] = 0;
        NearProbes npr;
        if (nf && !kidScan) {
            npr.her = actor;
            npr.gwA = gwAp; npr.gwB = gwBp; npr.gwR = gwRs;
            npr.hdA = hdA; npr.hdB = hdB; npr.hdR = hdR;
            npr.mA  = mA;  npr.mB  = mB;  npr.mR  = mR;
            for (int hand = 0; hand < 2; ++hand) {
                for (int bx = 0; bx < kHandBoxN; ++bx)
                    if (g_hp[hand].boxes[bx].live) npr.Add(hand, bx);
                if (wpnOk[hand]) npr.Add(hand, 5);
                if (g_hp[hand].object.live) npr.Add(hand, 6);
            }
            for (int s = 0; s < nGw; ++s) npr.Add(0, 10 + s);
            if (hasHead) npr.Add(0, 20);
            if (hasMouth) npr.Add(0, 21);
            TouchSurface::Near nr;
            nr.n = npr.n; nr.gap = &NearGap; nr.ctx = &npr; nr.reachU = ObjectHold::ApiTouchU() + ObjectHold::ApiExitPadU();
            TouchSurface::Collect(actor, nf, nr, set);
        }
        says.live = set.stands;
        Hit nipHit[2];
        Hit scrHit;
        Hit heldHit[2];

        for (int slot = 0; slot < kSlots; ++slot) {
            const int sides = GrabDiag::SlotHasLeftTwin(slot) ? 2 : 1;
            const int listN = GrabDiag::SlotLiveChildren(actor, slot);
            const int nCh   = listN > 0 ? listN : 1;       // 0 = single plain capsule → child 0
            for (int side = 0; side < sides; ++side) {
                const bool left = side == 1;
                float a[3], b[3], r;
                // slot cull: child 0 stands proxy for the whole slot
                if (!GrabDiag::ReadCapsuleWorldUSide(actor, slot, left, 0, a, b, &r)) continue;
                bool slotNear = false;
                for (int hand = 0; hand < 2 && !slotNear; ++hand) {
                    const HandProbes& hp = g_hp[hand];
                    const Probe* all[7] = { &hp.boxes[0], &hp.boxes[1], &hp.boxes[2],
                                            &hp.boxes[3], &hp.boxes[kSlabBox], &hp.weapon, &hp.object };
                    for (const Probe* pr : all) {
                        if (!pr->live) continue;
                        const float d = pr->seg ? SegSegDistU(a, b, pr->p, pr->q)
                                                : SegPointDistU(a, b, pr->p);
                        if (d < kSlotCullU) { slotNear = true; break; }
                    }
                }
                for (int s = 0; s < nGw && !slotNear; ++s) {   // wand keeps the slot alive too
                    if (SegSegDistU(a, b, gwA[s], gwB[s]) < kSlotCullU) slotNear = true;
                }
                if (!slotNear && hasHead &&                   // ...and so does the head box
                    SegSegDistU(a, b, hdA, hdB) < kSlotCullU) slotNear = true;
                if (!slotNear) continue;

                // palate cache for the throat wall's inside-test (C9 is read before C10)
                float c9a[3]{}, c9b[3]{}, c9r = 0.f; bool c9ok = false;

                const int nPart = left ? 0 : set.cnt[slot];
                const TouchSurface::Piece* partOf = set.p + set.from[slot];

                if (nf) {
                    const CDesc::SlotDesc& psd = left ? nf->slotsL[slot] : nf->slots[slot];
                    for (int pc = 0; psd.children && pc < psd.count && pc < nCh && !c9ok; ++pc) {
                        if (!(psd.children[pc].mouthGate & CDesc::kMgScanPalate)) continue;
                        c9ok = GrabDiag::ReadCapsuleWorldUSide(actor, slot, left, pc, c9a, c9b, &c9r);
                    }

                    for (int pk = 0; pk < nPart && !c9ok; ++pk) {
                        const CDesc::ChildDesc* pr = NewChild(nf, slot, false, partOf[pk].child);
                        if (!pr || !(pr->mouthGate & CDesc::kMgScanPalate)) continue;
                        std::memcpy(c9a, partOf[pk].a, sizeof c9a); std::memcpy(c9b, partOf[pk].b, sizeof c9b);
                        c9r = partOf[pk].r; c9ok = true;
                    }
                }

                const int nShell = (slot == 6 && !left) ? shells.n : 0;
                for (int it = 0; it < nCh + nShell + nPart; ++it) {
                    int        ch    = it;
                    const bool shell = it >= nCh && it < nCh + nShell;
                    bool       livePc = false;
                    if (it >= nCh + nShell) {
                        const TouchSurface::Piece& pcp = partOf[it - nCh - nShell];
                        std::memcpy(a, pcp.a, sizeof a); std::memcpy(b, pcp.b, sizeof b); r = pcp.r;
                        ch = pcp.child;
                        livePc = pcp.live;
                    } else if (shell) {
                        const BreastShell& sh = shells.s[it - nCh];
                        std::memcpy(a, sh.a, sizeof a); std::memcpy(b, sh.b, sizeof b); r = sh.r;
                        ch = sh.child;
                    } else if (ch > 0 && !GrabDiag::ReadCapsuleWorldUSide(actor, slot, left, ch, a, b, &r))
                        continue;

                    const CDesc::ChildDesc* cd = NewChild(nf, slot, left, ch);

                    const CDesc::ChildDesc* fx = nf ? nullptr : LegacyFix(tfam, slot, left, ch);

                    if (kidScan && !KidTouchAllowed(tfam, slot, left, ch, !brFemale, wwScan)) continue;
                    if (dgDark(slot, left, ch)) continue;
                    if (nf && !shell) {
                        if (NewChildSilent(cd, npcBase)) continue;
                        if (shells.n > 0 && cd && (cd->flags & CDesc::kPartFallback) && cd->part == CDesc::BodyPart::Breast) {

                            bool underShell = false;
                            for (int si = 0; si < nShell && !underShell; ++si) underShell = shells.s[si].child == ch;
                            if (underShell) continue;
                        }
                    }

                    if (nf && it < nCh + nShell && StoodDown(set, cd)) continue;
                    if (!nf && (fx ? (fx->mouthGate & CDesc::kMgScanPalate) != 0 : (slot == 3 && ch == 9))) {
                        c9a[0]=a[0]; c9a[1]=a[1]; c9a[2]=a[2];
                        c9b[0]=b[0]; c9b[1]=b[1]; c9b[2]=b[2];
                        c9r = r; c9ok = true;
                    }

                    const bool isSensor = kidScan ? false
                                       : nf ? (cd && (cd->flags & CDesc::kSensor) != 0)
                                       : fx ? (fx->flags & CDesc::kSensor) != 0
                                       : !tfam.unknown &&
                                         ((slot == 11 && ch >= 21 && ch <= 31)   // pelvic chain
                                       || (!wwScan && slot == 3  && (ch == 9 || ch == 10)));

                    const bool  isThroat = nf ? (cd && (cd->mouthGate & CDesc::kMgScanThroat) != 0)
                                              : fx ? (fx->mouthGate & CDesc::kMgScanThroat) != 0
                                              : (slot == 3 && ch == 10);
                    const float deepPal  = ObjectHold::MouthDeepPalU();
                    auto nearPalate = [&](const float* pt, const float* q2) {
                        if (!c9ok) return false;
                        const float dp = (q2 ? SegSegDistU(c9a, c9b, pt, q2)
                                             : SegPointDistU(c9a, c9b, pt)) - c9r;
                        return dp < deepPal;
                    };

                    const float capPad = (brPad > 0.f && !livePc &&
                                          (nf ? (cd && (cd->flags & CDesc::kBreastPad) != 0)
                                              : !tfam.unknown && slot == 6 && (ch == 11 || ch == 12 || (ch >= 19 && ch <= 24))))
                                         ? brPad : 0.f;

                    const bool mouthHere = mgAny && MouthGateRule::IsMouthPlace(SubOfFor(tfam, slot, left, ch, !brFemale, wwScan), AreaByteOf(tfam, slot, left, ch));

                    {
                        const RolePart& rpH = PartOfRow(nf && !kidScan ? cd : nullptr);
                        nipHere  = rpH.part == PPBAPI::kPartNipple;
                        stgHere  = rpH.stage;
                        kindHere = rpH.part == PPBAPI::kPartInVagina ? 1 : rpH.part == PPBAPI::kPartInAnus ? 2 : rpH.part == PPBAPI::kPartInMouth ? 3 : 0;
                    }
                    const bool objAny   = g_hp[0].object.live || g_hp[1].object.live;
                    const bool openHere = objAny && !kidScan && OpenSizeOn() &&
                                          IsOpeningPlace(SubOfFor(tfam, slot, left, ch, !brFemale, wwScan), AreaByteOf(tfam, slot, left, ch));
                    for (int hand = 0; hand < 2; ++hand) {
                        const HandProbes& hp = g_hp[hand];
                        for (int bx = 0; bx < kHandBoxN; ++bx) {
                            if (!hp.boxes[bx].live) continue;
                            if (nipHere && bx > 1) continue;

                            const float dRank = (hp.boxes[bx].box      // 2026-09-06: the palm box is a BOX
                                                 ? SegObbDistU(a, b, hp.boxes[bx].bc, hp.boxes[bx].bR, hp.boxes[bx].bh)
                                                 : SegPointDistU(a, b, hp.boxes[bx].p)) - r;
                            const float dGate = dRank - capPad;
                            Hit& h = out[hand][kClsHand];
                            if (dRank < h.rank) { h.found = true; h.rank = dRank; h.dist = dGate;
                                                  h.slot = slot; h.child = ch; h.left = left;
                                                  h.viaBox = bx; }
                            if (heldScan && hp.grabActorId == aid && hp.heldSlot == slot && hp.heldLeft == left) {
                                Hit& hh = heldHit[hand];
                                if (dRank < hh.rank) { hh.found = true; hh.rank = dRank; hh.dist = dGate; hh.slot = slot; hh.child = ch; hh.left = left; hh.viaBox = bx; }
                            }
                            if (nipHere) {
                                const float dn = SegPointDistU(a, a, hp.boxes[bx].p) - r;
                                if (dn < nipHit[hand].rank) { nipHit[hand].found = true; nipHit[hand].rank = nipHit[hand].dist = dn; nipHit[hand].slot = slot;
                                                              nipHit[hand].child = ch; nipHit[hand].left = left; nipHit[hand].viaBox = bx; }
                            }
                            if (stgHere && bx < kSlabBox && dRank <= 0.f) says.In(hand, kClsHand, kindHere, stgHere);

                            if (isSensor && !(bx == kSlabBox && stgHere >= 1 && TouchSurface::LiveOn()) && (!isThroat || nearPalate(hp.boxes[bx].p, nullptr))) {
                                Hit& sh = sens[hand][kClsHand];
                                if (dRank < sh.rank) { sh.found = true; sh.rank = dRank;
                                                       sh.dist = dGate; sh.slot = slot;
                                                       sh.child = ch; sh.left = left; sh.viaBox = bx; }
                            }
                        }
                        if (wpnOk[hand]) {
                            // the weapon's OWN pad stays in the rank exactly as it always has —
                            // that is shipped, tuned behaviour. Only capPad is gate-only.
                            const float dRank = (hp.weapon.seg
                                                ? SegSegDistU(a, b, hp.weapon.p, hp.weapon.q)
                                                : SegPointDistU(a, b, hp.weapon.p))
                                            - r - hp.weapon.pad;
                            const float dGate = dRank - capPad;

                            const bool mgSkipW = mouthHere && !hp.weapon.mgAccept;
                            if (stgHere && !mgSkipW && dRank <= 0.f) says.In(hand, kClsWeapon, kindHere, stgHere);
                            if (mouthHere && dGate <= mgTouchU) MouthGateSay(actor, hand, kClsWeapon, hp.weapon);
                            Hit& h = out[hand][kClsWeapon];
                            if (!mgSkipW && dRank < h.rank) { h.found = true; h.rank = dRank; h.dist = dGate;
                                                  h.slot = slot; h.child = ch; h.left = left; }
                            if (!mgSkipW && isSensor && (!isThroat ||
                                             nearPalate(hp.weapon.p, hp.weapon.seg ? hp.weapon.q : nullptr))) {
                                Hit& sh = sens[hand][kClsWeapon];
                                if (dRank < sh.rank) { sh.found = true; sh.rank = dRank;
                                                       sh.dist = dGate; sh.slot = slot;
                                                       sh.child = ch; sh.left = left; }
                            }
                        }
                        if (hp.object.live) {

                            const bool interior = nf ? (cd && (cd->flags & CDesc::kInterior) != 0)
                                                : fx ? (fx->flags & CDesc::kInterior) != 0
                                                : !tfam.unknown &&
                                                  ((!wwScan && slot == 3 && (ch == 9 || ch == 10 || ch == 11)) ||
                                                   (slot == 11 && ch >= 22));
                            // ★ v9.2: RANK BY TRUE GEOMETRY, GATE BY REACH (2026-08-30).
                            // dRaw = the object's real surface distance; dGate = dRaw minus its
                            // reach (bound radius). Picking the nearest capsule by dGATE was the
                            // real yoke bug - a 30u sphere makes every capsule tie, so the equip
                            // site was a lottery - and capping the reach to fix THAT starved
                            // small/paired devices ('Copper Wrist Cuffs': 0 contacts for a
                            // minute). Ranking by dRaw picks the honest nearest capsule; the
                            // published distance stays dGate so a held device still reaches.
                            // ⛔ 2026-09-03: this used to be SegPointDistU ALWAYS, so the object's
                            // segment (filled since 2026-08-19) was computed and never read — a
                            // held item was ranked as a POINT AT ONE END of its own long axis.
                            // The weapon branch above always branched correctly; this one did not.
                            const float dRaw  = (hp.object.box
                                                ? ObjBoxOrHullU(hp, a, b, actor)
                                                : hp.object.seg
                                                ? SegSegDistU(a, b, hp.object.p, hp.object.q)
                                                : SegPointDistU(a, b, hp.object.p)) - r;
                            const float dGate = interior ? dRaw
                                                         : dRaw - hp.object.pad - capPad;

                            const bool mgSkipO = (mouthHere && !hp.object.mgAccept) || ((openHere || nipHere) && !SmallEnough(hp.object));
                            if (mouthHere && dGate <= mgTouchU) MouthGateSay(actor, hand, kClsObject, hp.object);
                            if (openHere && dGate <= mgTouchU) OpenSizeSay(actor, hand, hp.object);
                            if (stgHere && !mgSkipO && dRaw <= 0.f) says.In(hand, kClsObject, kindHere, stgHere);
                            Hit& h = out[hand][kClsObject];
                            if (!mgSkipO && dRaw < h.rank) { h.found = true; h.rank = dRaw; h.dist = dGate;
                                                 h.slot = slot; h.child = ch; h.left = left; }
                            if (!mgSkipO && isSensor && (!isThroat || nearPalate(hp.object.p, nullptr))) {
                                Hit& sh = sens[hand][kClsObject];
                                if (dRaw < sh.rank) { sh.found = true; sh.rank = dRaw;
                                                      sh.dist = dGate; sh.slot = slot;
                                                      sh.child = ch; sh.left = left; }
                            }
                        }
                    }
                    // The wand is not per-hand, so it sits outside the hand loop and parks in
                    // row 0 (`wand` is published as 0 for this kind). Interior sensors matter
                    // more for this source than any other — it is the one that goes inside.
                    if (nGw > 0) {
                        wandVs(a, b, r, slot, ch, left, out[0][kClsGenital], capPad);
                        if (isSensor && (!isThroat || nearPalate(gwA[0], gwB[nGw - 1])))
                            wandVs(a, b, r, slot, ch, left, sens[0][kClsGenital], capPad);
                        for (int s = 0; s < hisSh.nScr && !nipHere && !stgHere; ++s) {
                            const float d = SegSegDistU(a, b, hisSh.sa[s], hisSh.sb[s]) - r - hisSh.sr[s];
                            if (d < scrHit.rank) { scrHit.found = true; scrHit.rank = d; scrHit.dist = d - capPad; scrHit.slot = slot; scrHit.child = ch; scrHit.left = left; scrHit.viaBox = kViaScrotum; }
                        }
                    }
                    // The head is not per-hand either, so it parks in row 0 alongside the wand
                    // (`wand` is published as 0 for this kind). It joins the SENSOR priority race
                    // for the same reason every source does — the palate/throat pair must be able
                    // to outrank the cranium — but it can never reach an interior pelvic sensor
                    // in practice, and the throat inside-test still gates it honestly.
                    if (hasHead) {
                        headVs(a, b, r, slot, ch, left, out[0][kClsHead], capPad);
                        if (isSensor && (!isThroat || nearPalate(hdA, hdB)))
                            headVs(a, b, r, slot, ch, left, sens[0][kClsHead], capPad);
                    }
                }
            }
        }

        // ── GARMENT TARGETS (2026-07-30): TAIL chords compete in the same nearest-capsule
        // race as the body slots (pseudo-slot 100). HAIR (101) is knob-gated OFF by default
        // — user decision same day: hair chords DRAPE the head and shoulders, so in a
        // nearest-surface race a finger aimed at a cheek lands on a hair chord and face
        // touches misreport. apiHairTarget 1 adds hair anyway (live knob).
        // GRAB never classifies here unless HIGGS holds the ACTOR itself.
        const std::uint32_t gid = actor->GetFormID();
        nipHere = false;
        stgHere = kindHere = 0;

        const int kindMax = kidScan ? 0 : 3;
        for (int kind = 0; kind < kindMax; ++kind) {
            if (kind == 1 && !ObjectHold::ApiHairTarget()) continue;
            const int n = NpcFinger::GarmentChords(gid, kind);
            g_garmentChordN[kind] = n;

            if (kind == 0 && nf && CDesc::PartAddressEnd(nf, PPBAPI::kSlotTail) > 0 && NpcFinger::GarmentTable(gid, 0) == 5)
                continue;
            if (kind == 2 && set.shaftUp) continue;
            for (int ch = 0; ch < n; ++ch) {
                float a[3], b[3], r;
                if (!NpcFinger::GarmentChordU(gid, kind, ch, a, b, &r)) continue;
                const int pseudo = kind == 0 ? PPBAPI::kSlotTail
                                 : kind == 1 ? PPBAPI::kSlotHair : PPBAPI::kSlotGen;
                for (int hand = 0; hand < 2; ++hand) {
                    const HandProbes& hp = g_hp[hand];
                    // ⚠ these share the SAME Hit objects as the body loop above, so they must use
                    // the same rank/gate discipline — otherwise a chord would be compared against
                    // the body loop's PADDED distance (rejecting a genuinely nearer chord) and a
                    // winning chord would leave a stale rank behind. No garment chord is a breast,
                    // so the gate equals the rank here.
                    for (int bx = 0; bx < kHandBoxN; ++bx) {
                        if (!hp.boxes[bx].live) continue;
                        const float dRank = (hp.boxes[bx].box
                                             ? SegObbDistU(a, b, hp.boxes[bx].bc, hp.boxes[bx].bR, hp.boxes[bx].bh)
                                             : SegPointDistU(a, b, hp.boxes[bx].p)) - r;
                        Hit& h = out[hand][kClsHand];
                        if (dRank < h.rank) { h.found = true; h.rank = dRank; h.dist = dRank;
                                              h.slot = pseudo; h.child = ch; h.left = false;
                                              h.viaBox = bx; }
                    }
                    if (wpnOk[hand]) {
                        const float dRank = (hp.weapon.seg
                                            ? SegSegDistU(a, b, hp.weapon.p, hp.weapon.q)
                                            : SegPointDistU(a, b, hp.weapon.p))
                                        - r - hp.weapon.pad;
                        Hit& h = out[hand][kClsWeapon];
                        if (dRank < h.rank) { h.found = true; h.rank = dRank; h.dist = dRank;
                                              h.slot = pseudo; h.child = ch; h.left = false; }
                    }
                    if (hp.object.live) {
                        // same correction as the sensor branch above — box, then segment, then point
                        const float dRaw  = (hp.object.box
                                            ? ObjBoxOrHullU(hp, a, b, actor)
                                            : hp.object.seg
                                            ? SegSegDistU(a, b, hp.object.p, hp.object.q)
                                            : SegPointDistU(a, b, hp.object.p)) - r;   // v9.2
                        const float dGate = dRaw - hp.object.pad;
                        Hit& h = out[hand][kClsObject];
                        if (dRaw < h.rank) { h.found = true; h.rank = dRaw; h.dist = dGate;
                                             h.slot = pseudo; h.child = ch; h.left = false; }
                    }
                }
                // tails / hair / another actor's GEN chords are touchable by the wand too
                if (nGw > 0) wandVs(a, b, r, pseudo, ch, false, out[0][kClsGenital], 0.f);
                // ...and by the head: resting your face against a tail or a wig is a real touch
                if (hasHead) headVs(a, b, r, pseudo, ch, false, out[0][kClsHead], 0.f);
            }
        }

        if (nf && !kidScan) {

            const TouchSurface::Piece* const gs  = set.p + set.genFrom;
            const int                        ngs = set.genCnt + set.tailCnt;
            for (int k = 0; k < ngs; ++k) {
                const float* a  = gs[k].a;
                const float* b  = gs[k].b;
                const float  r  = gs[k].r;
                const int    ch = gs[k].child;
                const int    ps = gs[k].slot;
                for (int hand = 0; hand < 2; ++hand) {
                    const HandProbes& hp = g_hp[hand];

                    for (int bx = 0; bx < kHandBoxN; ++bx) {
                        if (!hp.boxes[bx].live) continue;
                        const float dRank = (hp.boxes[bx].box
                                             ? SegObbDistU(a, b, hp.boxes[bx].bc, hp.boxes[bx].bR, hp.boxes[bx].bh)
                                             : SegPointDistU(a, b, hp.boxes[bx].p)) - r;
                        Hit& h = out[hand][kClsHand];
                        if (dRank < h.rank) { h.found = true; h.rank = dRank; h.dist = dRank;
                                              h.slot = ps; h.child = ch; h.left = false;
                                              h.viaBox = bx; }
                    }
                    if (wpnOk[hand]) {
                        const float dRank = (hp.weapon.seg
                                            ? SegSegDistU(a, b, hp.weapon.p, hp.weapon.q)
                                            : SegPointDistU(a, b, hp.weapon.p))
                                        - r - hp.weapon.pad;
                        Hit& h = out[hand][kClsWeapon];
                        if (dRank < h.rank) { h.found = true; h.rank = dRank; h.dist = dRank;
                                              h.slot = ps; h.child = ch; h.left = false; }
                    }
                    if (hp.object.live) {
                        const float dRaw  = (hp.object.box
                                            ? ObjBoxOrHullU(hp, a, b, actor)
                                            : hp.object.seg
                                            ? SegSegDistU(a, b, hp.object.p, hp.object.q)
                                            : SegPointDistU(a, b, hp.object.p)) - r;
                        const float dGate = dRaw - hp.object.pad;
                        Hit& h = out[hand][kClsObject];
                        if (dRaw < h.rank) { h.found = true; h.rank = dRaw; h.dist = dGate;
                                             h.slot = ps; h.child = ch; h.left = false; }
                    }
                }
                if (nGw > 0) wandVs(a, b, r, ps, ch, false, out[0][kClsGenital], 0.f);
                if (hasHead) headVs(a, b, r, ps, ch, false, out[0][kClsHead], 0.f);
            }
        }

        // Interior-sensor override: a probe that reached an orifice sensor reports the
        // SENSOR, not whatever big capsule it is also buried in. Enter-level threshold —
        // once inserted, the sensor distance is far below it anyway.
        {
            const float touchU = ObjectHold::ApiTouchU();
            for (int hand = 0; hand < 2; ++hand)
                for (int cls = 0; cls < kClsCount; ++cls)
                    if (sens[hand][cls].found && sens[hand][cls].dist <= touchU)
                        out[hand][cls] = sens[hand][cls];
        }
        if (nf && !kidScan) ScanDepth(actor, aid, nf, set, says, out, nipHit, scrHit, gwAp, gwBp, gwRs, nGw, dgVag, dgAnal);

        if (heldScan)
            for (int hand = 0; hand < 2; ++hand) {
                Hit& hh = heldHit[hand];
                if (!hh.found) continue;
                Hit& h = out[hand][kClsHand];
                if (h.found && h.dist <= ObjectHold::ApiTouchU() && h.slot == hh.slot && h.left == hh.left) continue;
                if (ObjectHold::ApiLogEnabled()) {
                    static std::uint64_t s_said[2]{};
                    const std::uint64_t  k = (static_cast<std::uint64_t>(aid) << 8) | (static_cast<std::uint64_t>(hh.slot) << 1) | (hh.left ? 1u : 0u);
                    if (s_said[hand] != k) {
                        s_said[hand] = k;
                        logger::info("API HELD NODE {:08X} {}: HIGGS holds her slot {}{} - the hand's touch is there (child {}, {:.2f} u -> touching){} [apiGrabHeldNode 1]", aid, hand ? "L" : "R", hh.slot,
                                     hh.left ? " L" : "", hh.child, hh.dist, h.found ? fmt::format(", not slot {}{} child {} ({:.2f} u)", h.slot, h.left ? " L" : "", h.child, h.dist) : std::string());
                    }
                }
                hh.dist = (std::min)(hh.dist, 0.f);
                hh.rank = (std::min)(hh.rank, 0.f);
                h       = hh;
            }

        // ── ENGINE / GEOMETRY: BEST OF BOTH (2026-08-01, completed) ────────────────────
        // The two probes answer DIFFERENT questions and neither subsumes the other:
        //   GEO  "is the weapon within apiTouchU of this capsule?"  — proximity, computed by us
        //        from an APPROXIMATED weapon (segment + radius). Covers hover and near-misses,
        //        which is a deliberate feature, and works on capsules the engine never reports.
        //   ENG  "did Havok collide these two shapes?"              — the engine's narrowphase
        //        against the weapon's REAL geometry (hilt, blade, pommel), giving the exact
        //        capsule via the shape key and a true separating distance.
        // Policy: ENG owns IDENTITY whenever it exists (it cannot be wrong about which capsule
        // the solver touched), and its distance is preferred because it measures real shapes.
        // GEO fills every gap, so hover coverage is unchanged.
        // SANITY: the engine distance is cross-checked against the geometry of the SAME capsule.
        // A ring entry that survived a body swap could otherwise inject a wild depth (a -5.05u
        // outlier appeared once among neighbours under 1u). If they disagree beyond
        // kEngGeoSaneU the geometric value is used — identity still from the engine — and the
        // disagreement is logged, so this stays MEASURED rather than assumed.
        constexpr float kEngGeoSaneU = 6.f;
        // ⚠ FOURTH instance of the capped-diagnostic trap in this project, and I wrote the rule.
        // A 4-line cap burns on the first burst, so "which slots does the engine actually
        // report?" stayed unanswerable exactly when it mattered. Per-slot RUNNING TOTALS, dumped
        // every 64 hits: a histogram cannot exhaust, and it answers coverage questions directly.
        static std::atomic<int> s_engLogged{ 0 };
        static std::atomic<int> s_engBySlot[12]{};
        static std::atomic<int> s_engTotal{ 0 };
        for (const auto& L : g_engLatch) {
            if (!L.live) continue;
            const EngineHit& eh = L.hit;
            if (eh.actorId != aid) continue;
            if (eh.slot >= 0 && eh.slot < 12) s_engBySlot[eh.slot].fetch_add(1, std::memory_order_relaxed);
            const int tot = s_engTotal.fetch_add(1, std::memory_order_relaxed) + 1;
            if (ObjectHold::ApiLogEnabled()) {
                if (s_engLogged.fetch_add(1, std::memory_order_relaxed) < 4)
                    logger::info("API weapon: ENGINE CONTACT {:08X} slot={} child={} side={} wand={} "
                                 "— from Havok's own narrowphase (shape key), no geometry involved",
                                 eh.actorId, eh.slot, eh.child, eh.left ? "L" : "R",
                                 eh.wand ? "L" : "R");
                if ((tot % 64) == 0)
                    logger::info("API weapon ENGINE-CONTACT coverage after {}: hand={} fore={} "
                                 "uarm={} head={} spn0={} spn1={} spn2={} neck={} thigh={} "
                                 "calf={} foot={} com={}  (zeros = slots Havok never reports a "
                                 "weapon contact on — that is the coverage gap, not a bug in the "
                                 "override)",
                                 tot,
                                 s_engBySlot[0].load(), s_engBySlot[1].load(), s_engBySlot[2].load(),
                                 s_engBySlot[3].load(), s_engBySlot[4].load(), s_engBySlot[5].load(),
                                 s_engBySlot[6].load(), s_engBySlot[7].load(), s_engBySlot[8].load(),
                                 s_engBySlot[9].load(), s_engBySlot[10].load(), s_engBySlot[11].load());
            }

            if (nf && NewChildSilent(NewChild(nf, eh.slot, eh.left, eh.child), npcBase)) continue;

            if (kidScan && !KidTouchAllowed(tfam, eh.slot, eh.left, eh.child, !brFemale, wwScan)) continue;
            if (dgDark(eh.slot, eh.left, eh.child)) continue;
            const int hand = eh.wand & 1;
            // geometric distance to the SAME capsule the engine named — the cross-check
            float geoD = 1e9f;
            {
                float ca[3], cb[3], cr;
                if (GrabDiag::ReadCapsuleWorldUSide(actor, eh.slot, eh.left, eh.child, ca, cb, &cr)) {
                    const HandProbes& hp = g_hp[hand];
                    if (hp.weapon.live)
                        geoD = (hp.weapon.seg ? SegSegDistU(ca, cb, hp.weapon.p, hp.weapon.q)
                                              : SegPointDistU(ca, cb, hp.weapon.p))
                               - cr - hp.weapon.pad;
                }
            }
            // MEASURE the ENG-vs-GEO agreement instead of speculating about a "discontinuity".
            // If the two metrics track each other, mixing them is free and the flag is just
            // provenance; if they diverge, this says by how much and we can act on a number.
            if (geoD < 1e8f) {
                static std::atomic<int>   s_agrN{ 0 };
                static std::atomic<int>   s_agrSumMilli{ 0 };   // integer accumulator, |eng-geo| in 1/1000 u
                static std::atomic<int>   s_agrMaxMilli{ 0 };
                const int dMilli = (int)(std::fabs(eh.distU - geoD) * 1000.f);
                const int n = s_agrN.fetch_add(1, std::memory_order_relaxed) + 1;
                s_agrSumMilli.fetch_add(dMilli, std::memory_order_relaxed);
                int prevMax = s_agrMaxMilli.load(std::memory_order_relaxed);
                while (dMilli > prevMax &&
                       !s_agrMaxMilli.compare_exchange_weak(prevMax, dMilli, std::memory_order_relaxed)) {}
                if (ObjectHold::ApiLogEnabled() && (n % 64) == 0)
                    logger::info("API weapon ENG-vs-GEO agreement over {} samples: mean |diff| "
                                 "{:.2f}u, max {:.2f}u — small means the two metrics are "
                                 "interchangeable and mixing them costs nothing",
                                 n, s_agrSumMilli.load() / 1000.f / (float)n,
                                 s_agrMaxMilli.load() / 1000.f);
            }
            float useD = eh.distU;
            const bool sane = geoD < 1e8f && std::fabs(eh.distU - geoD) <= kEngGeoSaneU;
            if (geoD < 1e8f && !sane) {
                useD = geoD;                       // engine depth implausible -> trust geometry
                static std::atomic<int> s_disLogged{ 0 };
                if (ObjectHold::ApiLogEnabled() &&
                    s_disLogged.fetch_add(1, std::memory_order_relaxed) < 8)
                    logger::info("API weapon: ENG/GEO depth disagree on {:08X} slot={} child={} "
                                 "— eng={:.2f}u geo={:.2f}u (>{:.0f}u apart); using GEO depth, "
                                 "engine identity kept",
                                 eh.actorId, eh.slot, eh.child, eh.distU, geoD, kEngGeoSaneU);
            }

            if (!g_hp[hand].weapon.mgAccept &&
                MouthGateRule::IsMouthPlace(SubOfFor(tfam, eh.slot, eh.left, eh.child, !brFemale, wwScan), AreaByteOf(tfam, eh.slot, eh.left, eh.child)))
                continue;

            int eSlot = eh.slot, eChild = eh.child;
            bool eLeft = eh.left;
            if (nf && StoodDown(set, NewChild(nf, eh.slot, eh.left, eh.child))) {
                if (out[hand][kClsWeapon].found && out[hand][kClsWeapon].dist <= ObjectHold::ApiTouchU()) continue;
                const CDesc::ChildDesc* const ec = NewChild(nf, eh.slot, eh.left, eh.child);
                const HandProbes&             hw = g_hp[hand];
                float                         bd = 1e30f;
                for (int i = set.from[eh.slot]; i < set.from[eh.slot] + set.cnt[eh.slot]; ++i) {
                    const TouchSurface::Piece&    q  = set.p[i];
                    const CDesc::ChildDesc* const qc = q.live ? NewChild(nf, q.slot, false, q.child) : nullptr;
                    if (!qc || qc->part != ec->part || qc->side != ec->side) continue;
                    const float d = (hw.weapon.seg ? SegSegDistU(q.a, q.b, hw.weapon.p, hw.weapon.q) : SegPointDistU(q.a, q.b, hw.weapon.p)) - q.r;
                    if (d < bd) { bd = d; eSlot = q.slot; eChild = q.child; eLeft = false; }
                }
            }
            Hit& h = out[hand][kClsWeapon];
            h.found = true; h.dist = useD;
            h.slot = eSlot; h.child = eChild; h.left = eLeft;
        }
    }

    int OpeningKindOf(const TouchFam& tf, int slot, bool left, int child, int sub)
    {
        if (DescAnswers(tf, slot, left, child)) {
            const CDesc::ChildDesc* cd = NewChild(tf.nf, slot, left, child);
            return cd ? CDesc::OrificeKindOf(cd->orifice) : 0;
        }
        return OrificeKindOfSub(sub);
    }
    constexpr int kVisitOpening = 1000;

    struct MouthNow { std::uint32_t id = 0; std::uint8_t stage[3]{}; };
    MouthNow g_mouthNow[kMaxRoster]{};

    // ── source classification for a hand-class contact ──────────────────────
    std::uint8_t ClassifyHand(RE::Actor* touched, int hand, const Hit& h)
    {
        const bool isLeft = hand == 1;
        if (auto* hig = Interop::GetHiggs()) {
            if (hig->IsHoldingObject(isLeft)) {
                auto* refr = hig->GetGrabbedObject(isLeft);
                if (refr && refr->GetFormID() == touched->GetFormID())
                    return PPBAPI::kSourceGrab;
            }
        }
        const HandProbes& hp = g_hp[hand];
        // VRIK pose first — the live controller-driven hand state (0=closed..1=open).
        // Index open + middle closed = pointing; both closed = fist; both open = palm.
        // The 0.45/0.55 band is deliberate hysteresis dead space: mid-transition poses
        // fall through to the geometric classifiers below rather than flickering.
        if (hp.vrikIndex >= 0.f && hp.vrikMiddle >= 0.f) {
            const bool idxOpen    = hp.vrikIndex  > 0.55f, idxClosed = hp.vrikIndex  < 0.45f;
            const bool midOpen    = hp.vrikMiddle > 0.55f, midClosed = hp.vrikMiddle < 0.45f;
            if (idxOpen  && midClosed) return PPBAPI::kSourceFinger;
            if (idxClosed && midClosed) return PPBAPI::kSourceFist;
            if (idxOpen  && midOpen)   return PPBAPI::kSourcePalm;
        }
        if (hp.curled) return PPBAPI::kSourceFist;
        // Which box led the contact IS the gesture (2026-07-30, measured): on this rig the
        // curl distance is a CONSTANT ~3.7-4.3u for every gesture — the game hand's fingers
        // do not articulate — so tip-to-palm geometry cannot tell fist from open hand. But
        // the leading box can: a poke leads with an index box (0/1), an open-palm press
        // leads with the palm plate (3), and a knuckle press leads with the FIST SLAB (2),
        // which spans the middle/ring/pinky proximal row — exactly the surface a fist
        // presses with. The curl path above stays for rigs that DO articulate.
        if (h.viaBox == 0 || h.viaBox == 1) return PPBAPI::kSourceFinger;
        if (h.viaBox == 3)                  return PPBAPI::kSourcePalm;
        if (h.viaBox == 2)                  return PPBAPI::kSourceFist;
        if (h.viaBox == kSlabBox)           return PPBAPI::kSourcePalm;   // HIGGS's box led = an open hand (2026-09-06)
        return PPBAPI::kSourceHand;
    }

    PpbTouchContact ForOutside(const PpbTouchContact& c)
    {
        PpbTouchContact o = c;
        if (!o._reserved[PPBAPI::kTailChild]) return o;

        std::memset(o.sourceName, 0, sizeof o.sourceName);
        o.weaponClass = o.weaponEdge = o.engineContact = 0;
        if (o.sourceKind == PPBAPI::kSourceGenital || o.sourceKind == PPBAPI::kSourceHead || o.sourceKind == PPBAPI::kSourceFluid) {
            o.sourceKind = PPBAPI::kSourceHand;
            o._reserved[PPBAPI::kTailChildWord] = 0;
        }
        o.region = o.subRegion = o.depth = o.orificeKind = o.orificeOpen = 0;
        o._reserved[PPBAPI::kTailGenLevel] = 0;
        o._reserved[PPBAPI::kTailPart] = o._reserved[PPBAPI::kTailWhere] = 0;
        o._reserved[PPBAPI::kTailChoke] = 0;
        StampNow(o, 0, 0, 0, 0);
        const int w = o._reserved[PPBAPI::kTailChildWord];
        if (!KidArea(o._reserved[PPBAPI::kTailArea])) o._reserved[PPBAPI::kTailArea] = 0;
        if (w <= 0 || w >= kChildWords) {
            o._reserved[PPBAPI::kTailChildWord] = 0;
            o._reserved[PPBAPI::kTailArea]      = 0;
            o._reserved[PPBAPI::kTailSide]      = 0;
            o.bodyPart[0]                       = '\0';
            o.slot = o.child = 0;
            o.leftTwin = 0;
        }
        for (std::size_t i = strnlen(o.bodyPart, sizeof o.bodyPart); i < sizeof o.bodyPart; ++i) o.bodyPart[i] = '\0';
        return o;
    }

    std::string PartsText(const PpbTouchContact& c)
    {
        const auto at = [&](int k) { return static_cast<int>(c._reserved[k]); };
        const auto wd = [](const char* const* t, int n, int i) { return i > 0 && i < n ? t[i] : "-"; };
        if (at(PPBAPI::kTailChild)) return fmt::format(" word={}", wd(kChildPartWord, kChildWords, at(PPBAPI::kTailChildWord)));
        std::string s = fmt::format(" part={} where={} stage={} pct={}", wd(kPartWord, static_cast<int>(sizeof(kPartWord) / sizeof(kPartWord[0])), at(PPBAPI::kTailPart)),
                                    wd(kWhereWord, static_cast<int>(sizeof(kWhereWord) / sizeof(kWhereWord[0])), at(PPBAPI::kTailWhere)), at(PPBAPI::kTailStage), at(PPBAPI::kTailDepthPct));
        if (at(PPBAPI::kTailShaftState)) s += fmt::format(" shaft={}", wd(kShaftStateWord, static_cast<int>(sizeof(kShaftStateWord) / sizeof(kShaftStateWord[0])), at(PPBAPI::kTailShaftState)));
        s += fmt::format(" src={}", wd(kSourcePartWord, static_cast<int>(sizeof(kSourcePartWord) / sizeof(kSourcePartWord[0])), at(PPBAPI::kTailSourcePart)));
        if (const int tw = at(PPBAPI::kTailTouchWord); tw == PPBAPI::kTouchGentle || tw == PPBAPI::kTouchFirm) s += fmt::format(" tw={}", tw == PPBAPI::kTouchGentle ? "gentle" : "firm");
        std::uint32_t live = 0;
        for (const LiveSaid& l : g_live)
            if (l.id == c.actorFormId) live = l.bits;
        return s + fmt::format(" live=0x{:02X}", live);
    }

    int SrcPartOf(int a_cls, int a_via, bool a_six)
    {
        switch (a_cls) {
        case kClsHand:    return a_via == 0 || a_via == 1 ? PPBAPI::kSrcPartIndex : a_via == 2 || a_via == 3 ? PPBAPI::kSrcPartFingers : a_via == kSlabBox ? PPBAPI::kSrcPartPalm : PPBAPI::kSrcPartNone;
        case kClsGenital: return a_via == kViaScrotum ? PPBAPI::kSrcPartScrotum : !a_six ? (a_via >= 1 ? PPBAPI::kSrcPartShaftTip : PPBAPI::kSrcPartShaftMiddle)
                               : a_via == ShaftSegs::kCaps - 1 ? PPBAPI::kSrcPartShaftTip : a_via == 0 ? PPBAPI::kSrcPartShaftBase : PPBAPI::kSrcPartShaftMiddle;
        case kClsHead:    return a_via == 2 ? PPBAPI::kSrcPartMouth : a_via == 1 ? PPBAPI::kSrcPartFace : PPBAPI::kSrcPartHead;
        }
        return PPBAPI::kSrcPartNone;
    }

    // ── event + callback emission ───────────────────────────────────────────
    void PackStr(const PpbTouchContact& c, char* out, size_t cap)
    {
        const char* kind = SourceKindName(c.sourceKind);
        // The shipped format is FOUR fields — consumers are told they may split on the first
        // three '|'. The sub-region is therefore an OPT-IN fifth field, off by default, so
        // nobody's parser changes under them. Native/Papyrus consumers get it regardless.
        const char* sub = ObjectHold::ApiSubRegionInEvent() ? (c._reserved[PPBAPI::kTailChild] ? "" : SubRegionLabel(c.subRegion)) : nullptr;

        if (c.sourceName[0])
            std::snprintf(out, cap, "%s|%s:%s|%s|%s%s%s", c.wand ? "L" : "R", kind,
                          c.sourceName, c.bodyPart, c.skeleton,
                          sub ? "|" : "", sub ? sub : "");
        else
            std::snprintf(out, cap, "%s|%s|%s|%s%s%s", c.wand ? "L" : "R", kind,
                          c.bodyPart, c.skeleton, sub ? "|" : "", sub ? sub : "");
    }

    inline const char* TailAreaText(const PpbTouchContact& c)
    {
        const int ar = c._reserved[PPBAPI::kTailArea];
        if (ar == PPBAPI::kAreaNone) return "-";
        const char* n = (ar > 0 && ar < CDesc::kAreaCount) ? CDesc::AreaName(static_cast<CDesc::Area>(ar)) : nullptr;
        return n ? n : "?";
    }
    inline const char* TailSideText(const PpbTouchContact& c)
    {
        const int s = c._reserved[PPBAPI::kTailSide];
        return s == PPBAPI::kSideRight ? "R" : (s == PPBAPI::kSideLeft ? "L" : "C");
    }

    // raw = the verbose per-capsule stream; !raw = the grouped digest stream.
    void Emit(const PpbTouchContact& c, int phase, bool raw)
    {
        // Native callbacks receive the DIGEST only — a C++ consumer wanting everything can
        // poll GetRawContacts(). Keeps callback traffic to the meaningful events.
        const PpbTouchContact o = ForOutside(c);
        if (!raw) {
            PpbTouchContact n = o;

            if (phase == PPBAPI::kPhaseEnd) n.sourceKind = c.sourceKind;
            for (int i = 0; i < g_cbN; ++i)
                if (g_cbs[i]) g_cbs[i](&n, phase);
        }
        const bool evOn = raw ? ObjectHold::ApiRawEventsEnabled() : ObjectHold::ApiEventsEnabled();
        if (evOn) {
            RE::TESForm* sender = RE::TESForm::LookupByID(c.actorFormId);
            char packed[192];
            PackStr(o, packed, sizeof packed);
            const char* name =
                raw ? (phase == PPBAPI::kPhaseStart ? "PPB_TouchRawStart"
                     : phase == PPBAPI::kPhaseEnd   ? "PPB_TouchRawEnd" : "PPB_TouchRaw")
                    : (phase == PPBAPI::kPhaseStart ? "PPB_TouchStart"
                     : phase == PPBAPI::kPhaseEnd   ? "PPB_TouchEnd" : "PPB_Touch");
            const float num = phase == PPBAPI::kPhaseEnd ? c.durationS : c.distU;
            SKSE::ModCallbackEvent ev{ name, packed, num, sender };
            SKSE::GetModCallbackEventSource()->SendEvent(&ev);
        }
        // ★ 2026-08-23: the RAW path used to log NOTHING (this gate was `!raw`), which is how
        // two 7-second contacts reached a consumer as silence with no trail to debug from.
        // Start/End only — Continue would be per-tick spam.
        if (ObjectHold::ApiLogEnabled() && phase != PPBAPI::kPhaseContinue && raw) {
            char rp[192];
            PackStr(c, rp, sizeof rp);
            logger::info("API RAW {} {:08X} {} d={:.2f}u dur={:.2f}s area='{}' side={} child={}{}{}",
                         phase == PPBAPI::kPhaseStart ? "START" : "END",
                         c.actorFormId, rp, c.distU, c.durationS,
                         TailAreaText(c), TailSideText(c), c._reserved[PPBAPI::kTailChild] ? 1 : 0,
                         c._reserved[PPBAPI::kTailChoke] ? " choke=1" : "", PartsText(c));
        }
        if (ObjectHold::ApiLogEnabled() && phase != PPBAPI::kPhaseContinue && !raw) {
            char packed[192];
            PackStr(c, packed, sizeof packed);
            // curl = the FIST calibration receipt: index-tip-to-palm distance for the hand
            // this contact rode. Do one open-hand touch and one fist touch, read the two
            // numbers, set apiFistTipPalmU between them. -1 = boxes not live.
            // src= says WHICH PATH produced this contact — ENG (Havok's own narrowphase: exact
            // capsule + real separating distance) or GEO (the geometric fallback). Printed on
            // EVERY line, not as a capped one-shot: the receipt cap exhausted on the first burst
            // and left "did the engine path drive this?" unanswerable. Per-line beats capped.
            // wpn= is the weapon CLASS and EDGE for weapon contacts (blank otherwise).
            char wpn[48] = "";
            if (c.sourceKind == PPBAPI::kSourceWeapon && c.weaponClass)
                std::snprintf(wpn, sizeof wpn, " wpn=%s/%s",
                              WeaponClassLabel(c.weaponClass),
                              c.weaponEdge == PPBAPI::kEdgeBlade  ? "Blade"  :
                              c.weaponEdge == PPBAPI::kEdgeBlunt  ? "Blunt"  :
                              c.weaponEdge == PPBAPI::kEdgePierce ? "Pierce" : "?");
            static const char* const kViaName[kHandBoxN] = { "idx0", "idx1", "f3base", "f3tips", "PALM" };
            const int via = g_hp[c.wand & 1].lastViaBox;

            logger::info("API {} {:08X} {} d={:.2f}u dur={:.2f}s src={}{} curl={:.1f}u "
                         "vrik=I{:.2f}/M{:.2f} hv={} area='{}' side={} child={}{}{}",
                         phase == PPBAPI::kPhaseStart ? "START" : "END",
                         c.actorFormId, packed, c.distU, c.durationS,
                         c.engineContact ? "ENG" : "GEO", wpn,
                         g_hp[c.wand & 1].curlDistU,
                         g_hp[c.wand & 1].vrikIndex, g_hp[c.wand & 1].vrikMiddle,
                         (via >= 0 && via < kHandBoxN) ? kViaName[via] : "-",
                         TailAreaText(c), TailSideText(c), c._reserved[PPBAPI::kTailChild] ? 1 : 0,
                         c._reserved[PPBAPI::kTailChoke] ? " choke=1" : "", PartsText(c));
        }
    }

    inline void StampWord(PpbTouchContact& p, std::uint8_t a_word)
    {
        p._reserved[PPBAPI::kTailTouchWord] = TW::ByteOf(a_word, p._reserved[PPBAPI::kTailChild] != 0, false, g_wordOn);
    }
    inline const char* WordSaid(const PpbTouchContact& o)
    {
        const int w = o._reserved[PPBAPI::kTailChild] ? 0 : o._reserved[PPBAPI::kTailTouchWord];
        return w == PPBAPI::kTouchGentle ? ", gentle" : (w == PPBAPI::kTouchFirm ? ", firm" : "");
    }

    void WordEndLine(const char* a_stream, const PpbTouchContact& c, const TW::Touch& t)
    {
        if (!ObjectHold::ApiLogEnabled() || !g_wordOn || t.zero == TW::kZeroNone || c._reserved[PPBAPI::kTailChild]) return;
        auto* const       a  = RE::TESForm::LookupByID<RE::Actor>(c.actorFormId);
        const char* const nm = a ? a->GetName() : nullptr;
        char              packed[192];
        PackStr(c, packed, sizeof packed);
        const int   g  = t.peakGroup > TW::kGNone && t.peakGroup < TW::kGroups ? t.peakGroup : TW::kGNone;

        const float gb = !g ? 0.f : t.peakSwing ? g_wordP.swingU : g_wordP.gentle[g];
        const float fb = !g ? 0.f : t.peakSwing ? g_wordP.swingFirmU : (g_wordP.firm[g] > 0.f ? g_wordP.firm[g] : gb * g_wordP.firmX);
        std::string more = fmt::format(" swing={:.2f}u dent={:.2f}u react={}", t.swingMaxU, t.dentMaxU, TW::kReactName[t.react >= 0 && t.react < TW::kReacts ? t.react : 0]);
        if (t.tapped) more += " | a short tap: gentle at its end";
        if (t.runCarried) more += " | its run came with the hand (it slid on)";
        if (t.nFurn) more += fmt::format(" | {} tick(s) judged in furniture", t.nFurn);
        logger::info("API WORD END {} {:08X} '{}' {} word={} peak={:.2f}u ({:.2f} bars) on {} [{}{}: gentle {:.2f} / firm {:.2f} u] age={:.2f}s judged={:.2f}s zero={}{} ticks judged={} not={} (last: {}) "
                     "jumps={}{}{}", a_stream, c.actorFormId, nm ? nm : "", packed, TW::WordName(c._reserved[PPBAPI::kTailTouchWord]), t.peakU, t.peakR,
                     t.peakHav >= 0 ? TW::kHavokName[t.peakHav] : (t.peakJoint >= 0 && t.peakJoint < TW::kJoints ? TW::kJointName[t.peakJoint] : "-"), TW::kGroupName[g], t.peakSwing ? " swing" : "", gb, fb,
                     c.durationS, t.judgedS, TW::kZeroName[t.zero & 3], t.carried ? " (carried from the raw touch: the hand slid on, no gap)" : "", t.nJudged, t.nNot, TW::kWhyName[t.lastWhy >= 0 && t.lastWhy < TW::kWhys ? t.lastWhy : 0], t.nJump,
                     more, t.spoiled ? " | a grab / a weapon in it: no word" : (t.frozen ? " | frozen (she went where nothing is judged)" : ""));
    }

    void PublishSnapshot()
    {
        const int rn = (g_snapRawActive.load(std::memory_order_relaxed) + 1) & 3;
        Snapshot& r = g_snapRaw[rn];
        r.n = 0;
        for (const Contact& ct : g_contacts)
            if (ct.live && ct.emitted && r.n < kMaxContacts) r.c[r.n++] = ct.pub;
        g_snapRawActive.store(rn, std::memory_order_release);

        const int dn = (g_snapActive.load(std::memory_order_relaxed) + 1) & 3;
        Snapshot& d = g_snap[dn];
        d.n = 0;
        for (const DigestContact& dc : g_digest)
            if (dc.live && dc.emitted && d.n < kMaxContacts) d.c[d.n++] = dc.pub;
        for (int i = 0; i < kMaxRoster; ++i) d.live[i] = g_live[i];
        g_snapActive.store(dn, std::memory_order_release);
    }

    bool HeldObjectGapNewU(RE::Actor* actor, const TouchFam& tf, const HandProbes& hp, int slot, bool left, int child,
                           const float a[3], const float b[3], float r, float* gapOut, float* rawOut, int* kindOut)
    {
        const CDesc::ChildDesc* cd = NewChild(tf.nf, slot, left, child);

        if (tf.nf && !KidRules(actor) && !SmallEnough(hp.object)) {
            const bool mw = IsMaleActor(actor), ww = GrabDiag::IsWerewolfActor(actor);
            if (PartOfRow(cd).part == PPBAPI::kPartNipple || (OpenSizeOn() && IsOpeningPlace(SubOfFor(tf, slot, left, child, mw, ww), AreaByteOf(tf, slot, left, child)))) return false;
        }
        const bool interior = cd && (cd->flags & CDesc::kInterior) != 0;
        const bool female   = !IsMaleActor(actor);
        float capPad = 0.f;
        if (cd && (cd->flags & CDesc::kBreastPad) && female && !KidRules(actor)) {
            const float brPadBase = ObjectHold::ApiBreastPadU();
            if (brPadBase > 0.f)
                capPad = brPadBase + ObjectHold::ApiBreastPadSlope() *
                                     (std::max)(0.f, GrabDiag::BreastCupOf(actor->GetFormID()) - NewBreastPadSatCup());
            if (capPad < 0.f) capPad = 0.f;
        }
        const auto objRaw = [&](const float ca[3], const float cb[3], float cr) {
            return (hp.object.box ? ObjBoxOrHullU(hp, ca, cb, actor)
                    : hp.object.seg ? SegSegDistU(ca, cb, hp.object.p, hp.object.q)
                                    : SegPointDistU(ca, cb, hp.object.p)) - cr;
        };
        float dRaw = objRaw(a, b, r);
        if (tf.nf && female && cd && (cd->flags & CDesc::kPartFallback) && cd->part == CDesc::BodyPart::Breast) {
            BreastShells sh;
            ReadBreastShells(actor, tf.nf, sh);
            float best = 1e9f;
            for (int i = 0; i < sh.n; ++i)
                if (sh.s[i].child == child) best = (std::min)(best, objRaw(sh.s[i].a, sh.s[i].b, sh.s[i].r));
            if (best < 1e8f) dRaw = best;
        }
        if (gapOut)  *gapOut  = interior ? dRaw : dRaw - hp.object.pad - capPad;
        if (rawOut)  *rawOut  = dRaw;
        if (kindOut) *kindOut = hp.object.box ? 2 : (hp.object.seg ? 1 : 0);
        return true;
    }

    inline const CDesc::FamilyDesc* RefFamily() { return CDesc::DescOfFamily(CDesc::Family::HumanF); }
    const char* RefName(int slot, int child)
    {
        if (!BodySlot(slot)) return NpcFinger::PartName(slot, child);
        const CDesc::ChildDesc* cd = CDesc::RowIn(RefFamily(), slot, false, child);
        if (!cd || (cd->flags & (CDesc::kPad | CDesc::kSeed | CDesc::kNoTouch | CDesc::kInternal))) return nullptr;
        return NameOfRow(cd);
    }
    int RefRegion(int slot, int child)
    {
        if (!BodySlot(slot)) return RegionOfPart(slot, child);
        const CDesc::ChildDesc* cd = CDesc::RowIn(RefFamily(), slot, false, child);
        return cd ? cd->region : RegionOfPart(slot, -1);
    }
    int RefSub(int slot, int child)
    {
        if (!BodySlot(slot)) return SubRegionOfPart(slot, child);
        const CDesc::ChildDesc* cd = CDesc::RowIn(RefFamily(), slot, false, child);
        return cd ? cd->subRegion : SurfaceSubOfSlot(slot, child);
    }

    struct ActorAsk {
        RE::Actor* a = nullptr;
        TouchFam   tf;
        bool       ok = false;
    };
    ActorAsk AskActor(unsigned int id)
    {
        ActorAsk q;
        q.a = RE::TESForm::LookupByID<RE::Actor>(id);
        if (!q.a || !SkeletonOf(q.a)) return q;
        q.tf = TouchFamOf(q.a);
        q.ok = true;
        return q;
    }

    bool NeverPublished(const ActorAsk& q, int slot, bool left, int child)
    {

        if (KidRules(q.a) && !KidTouchAllowed(q.tf, slot, left, child, IsMaleActor(q.a), GrabDiag::IsWerewolfActor(q.a)))
            return true;
        if (!DescAnswers(q.tf, slot, left, child)) return false;
        const CDesc::ChildDesc* cd = NewChild(q.tf.nf, slot, left, child);
        if (!cd) return false;
        const std::uint32_t npcBase = q.a->GetActorBase() ? q.a->GetActorBase()->GetFormID() : q.a->GetFormID();
        return NewChildSilent(cd, npcBase) || (cd->flags & CDesc::kInternal) != 0;
    }
    const char* ActorCapsuleName(unsigned int id, int slot, bool left, int child, bool full = false)
    {
        const ActorAsk q = AskActor(id);
        if (!q.ok || NeverPublished(q, slot, left, child)) return nullptr;
        if (KidRules(q.a)) {
            if (DescAnswers(q.tf, slot, left, child)) {
                if (!NewChild(q.tf.nf, slot, left, child)) return nullptr;
            } else if (BodySlot(slot)) {
                const int n = GrabDiag::SlotLiveChildren(q.a, slot);
                if (child < 0 || child >= (n > 0 ? n : 1)) return nullptr;
            }
            const bool m = IsMaleActor(q.a), ww = GrabDiag::IsWerewolfActor(q.a);
            const int  w = ChildWordOf(AreaByteOf(q.tf, slot, left, child), SubOfFor(q.tf, slot, left, child, m, ww));
            return w ? ChildSaid(w, SideByteOf(q.tf, slot, left, child, m, GrabDiag::IsBeastActorForNames(q.a), ww)) : nullptr;
        }
        if (slot == PPBAPI::kSlotGen && child >= 0 && child < CDesc::kGenPartChildBase) return GenChordName(child);
        if (slot == PPBAPI::kSlotTail && !DescAnswers(q.tf, slot, left, child)) return TailChordName(child);
        if (slot == PPBAPI::kSlotHair) return "hair";
        if (DescAnswers(q.tf, slot, left, child)) {
            const CDesc::ChildDesc* cd = NewChild(q.tf.nf, slot, left, child);
            return cd ? (full ? cd->name : NameOfRow(cd)) : nullptr;
        }
        if (!BodySlot(slot)) return nullptr;
        return NpcFinger::PartName(slot, child, IsMaleActor(q.a), GrabDiag::IsBeastActorForNames(q.a),
                                   GrabDiag::IsWerewolfActor(q.a));
    }
    int ActorSubRegion(unsigned int id, int slot, bool left, int child)
    {
        const ActorAsk q = AskActor(id);
        if (!q.ok || KidRules(q.a) || NeverPublished(q, slot, left, child)) return PPBAPI::kSubNone;
        return SubOfFor(q.tf, slot, left, child, IsMaleActor(q.a), GrabDiag::IsWerewolfActor(q.a));
    }
    int ActorArea(unsigned int id, int slot, bool left, int child)
    {
        const ActorAsk q = AskActor(id);
        if (!q.ok || NeverPublished(q, slot, left, child)) return PPBAPI::kAreaNone;
        return AreaByteOf(q.tf, slot, left, child);
    }

    inline bool RolesPublished(const ActorAsk& q)
    {
        return q.ok && q.tf.nf && !(q.tf.nf->famFlags & CDesc::kFamChild) && !KidRules(q.a);
    }
    const char* ActorCapsuleRole(unsigned int id, int slot, bool left, int child)
    {
        const ActorAsk q = AskActor(id);
        if (!RolesPublished(q)) return nullptr;
        if (slot == PPBAPI::kSlotTail && !DescAnswers(q.tf, slot, left, child)) return nullptr;
        const CDesc::ChildDesc* cd = NewChild(q.tf.nf, slot, left, child);
        if (!cd || (cd->flags & (CDesc::kPad | CDesc::kNoTouch | CDesc::kInternal)) ||
            static_cast<int>(cd->role) <= static_cast<int>(CDesc::Role::Pad))
            return nullptr;
        return CDesc::RoleName(cd->role);
    }
    int ActorChildOfRole(unsigned int id, int slot, const char* roleName, bool* leftOut)
    {
        if (leftOut) *leftOut = false;
        const ActorAsk q = AskActor(id);
        if (!RolesPublished(q)) return -1;
        const CDesc::Role role = CDesc::RoleByName(roleName);
        if (role == CDesc::Role::None) return -1;
        int  s = -1, c = -1;
        bool l = false;
        if (CDesc::ChildOfRoleIn(q.tf.nf->id, role, s, l, c)) {
            if (s != slot) return -1;
            if (leftOut) *leftOut = l;
            return c;
        }
        CDesc::BodyPart          bp = CDesc::BodyPart::None;
        const CDesc::PartCapsule* pc = CDesc::PartCapsuleOf(q.a, role, &bp);
        const CDesc::PartDesc*    pd = pc ? CDesc::BodyPartOf(q.a, bp) : nullptr;
        if (!pd || pc < pd->caps || pc >= pd->caps + pd->count) return -1;
        if (!CDesc::PartAddress(q.tf.nf, pd, static_cast<int>(pc - pd->caps), s, c) || s != slot) return -1;
        return c;
    }

    bool AdultAsk(RE::Actor* a) { return a && !PpbApi::IsExcludedActor(a) && !NoYou(); }
    template <class T>
    bool HandOver(T* a_out, T& a_t)
    {
        const unsigned int n = (std::min)(a_out->size, static_cast<unsigned int>(sizeof(T)));
        if (n < sizeof(unsigned int)) return false;
        a_t.size = n;
        std::memcpy(static_cast<void*>(a_out), &a_t, n);
        return true;
    }
    bool ShaftInfoOf(unsigned int id, PPBAPI::PpbShaftInfo* out)
    {
        if (!out || !AdultAsk(RE::TESForm::LookupByID<RE::Actor>(id))) return false;
        PpbShlong::LiveShaft s;
        if (!PpbShlong::ReadShaft(id, s) || s.state == PPBAPI::kShaftNone) return false;
        PPBAPI::PpbShaftInfo t{};
        t.state  = s.state;
        t.level  = static_cast<signed char>(s.level);
        t.heldBy = static_cast<signed char>(s.heldBy);
        t.futa   = s.futa ? 1 : 0;
        t.erect  = s.erect;
        bool good = s.n == 6;
        for (int k = 0; k < 6 && good; ++k) {
            good = s.r[k] > 0.f && std::isfinite(s.r[k]);
            for (int j = 0; j < 3; ++j) good = good && std::isfinite(s.a[k][j]) && std::isfinite(s.b[k][j]);
        }
        if (good) {
            t.nSeg = 6;
            float len = 0.f;
            for (int k = 0; k < 6; ++k) {
                std::memcpy(t.a[k], s.b[k], sizeof t.a[k]);
                std::memcpy(t.b[k], s.a[k], sizeof t.b[k]);
                t.r[k] = s.r[k];
                const float* const from = k ? s.a[k - 1] : s.b[0];
                const float        d[3] = { s.a[k][0] - from[0], s.a[k][1] - from[1], s.a[k][2] - from[2] };
                len += std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
            }
            const float d[3] = { t.b[5][0] - t.a[5][0], t.b[5][1] - t.a[5][1], t.b[5][2] - t.a[5][2] };
            const float l    = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
            for (int j = 0; j < 3; ++j) t.tipU[j] = t.b[5][j] + (l > 1e-5f ? d[j] / l * t.r[5] : 0.f);
            t.tipR    = t.r[5];
            t.lengthU = len + t.r[5];
        }
        return HandOver(out, t);
    }
    bool OpeningInfoOf(unsigned int id, int kind, PPBAPI::PpbOpeningInfo* out)
    {
        if (!out || kind < 1 || kind > 3) return false;
        const ActorAsk q = AskActor(id);
        if (!q.ok || !q.tf.nf || !AdultAsk(q.a)) return false;
        const CDesc::FamilyDesc* const nf = q.tf.nf;
        int s = 0, c = 0;
        const CDesc::Role door = kind == 1 ? CDesc::Role::VagEntranceRingF : kind == 2 ? CDesc::Role::AnalEntranceRingF : CDesc::Role::MouthSensorEntrance;
        if (!TouchSurface::AddressOf(nf, static_cast<int>(door), s, c)) return false;
        PPBAPI::PpbOpeningInfo t{};
        t.stages = kind == 1 ? 3 : 2;
        const auto openOf = [&](int k) { const float o = Orifice::Openness(id, k); return o > 0.f ? (o < 1.f ? o : 1.f) : 0.f; };
        if (kind == 3) {
            t.live = (TouchSurface::LiveParts(q.a) & PPBAPI::kLiveLips) ? 1 : 0;
            t.open = openOf(Orifice::kOral);
            for (const MouthNow& m : g_mouthNow)
                if (m.id == id)
                    for (int k = 0; k < 3; ++k) {
                        t.by[k].stage = m.stage[k];
                        t.by[k].atEnd = m.stage[k] >= 2 ? 1 : 0;
                    }
            return HandOver(out, t);
        }
        const int op = kind - 1;
        t.live = PpbPelvis::OpeningStands(id, op) ? 1 : 0;
        if (DressGate::TouchDark(q.a, op == 0 ? DressGate::kVaginal : DressGate::kAnal)) {
            t.covered = 1;
            return HandOver(out, t);
        }
        t.open = openOf(op == 0 ? Orifice::kVaginal : Orifice::kAnal);
        PpbPelvis::LiveOpenings lo;
        if (t.live && PpbPelvis::ReadLiveOpenings(id, lo)) {
            if (lo.dark[op]) { t.covered = 1; t.open = 0.f; return HandOver(out, t); }
            if (lo.canal[op] && lo.lenU[op] > 0.f && std::isfinite(lo.lenU[op])) {
                t.lengthU = lo.lenU[op];
                std::memcpy(t.mouthU, lo.mouthU[op], sizeof t.mouthU);
                std::memcpy(t.endU, lo.endU[op], sizeof t.endU);
            }
            PpbPelvis::Depth d;
            if (PpbPelvis::NowDepth(id, d))
                for (int k = 0; k < 3; ++k) {
                    const auto& y   = d.by[op][k];
                    const int   lv  = (std::min)(static_cast<int>(y.level), op ? 2 : 3);
                    t.by[k].stage   = static_cast<unsigned char>(lv);
                    t.by[k].atEnd   = lv && y.atEnd ? 1 : 0;
                    t.by[k].percent = lv && y.pct > 0.f ? static_cast<int>((std::min)(y.pct, 999.f)) : 0;
                    t.by[k].inU     = lv && std::isfinite(y.inU) ? y.inU : 0.f;
                }
        }
        return HandOver(out, t);
    }
    int PartOfAsk(unsigned int id, int slot, bool left, int child, int* whereOut)
    {
        if (whereOut) *whereOut = 0;
        const ActorAsk q = AskActor(id);
        if (!q.ok || !AdultAsk(q.a) || NeverPublished(q, slot, left, child)) return 0;
        const Told t = TellOf(q.tf, slot, left, child, IsMaleActor(q.a), GrabDiag::IsBeastActorForNames(q.a), GrabDiag::IsWerewolfActor(q.a));
        if (whereOut) *whereOut = t.where;
        return t.part;
    }
    template <std::size_t N>
    const char* WordOf(const char* const (&a_t)[N], int i) { return i >= 0 && i < static_cast<int>(N) ? a_t[i] : ""; }

    const char* AreaLabel(int area)
    {
        if (area == PPBAPI::kAreaNone) return "";
        if (area < 0 || area >= CDesc::kAreaCount) return "?";
        const char* n = CDesc::AreaName(static_cast<CDesc::Area>(area));
        return n ? n : "?";
    }

}  // namespace

namespace PpbApi {

    bool IsExcludedActor(RE::Actor* actor) { return ChildActor(actor) || MannequinActor(actor) || UnreadActor(actor); }
    bool IsMannequinActor(RE::Actor* actor) { return MannequinActor(actor); }
    bool IsChildActor(RE::Actor* actor) { return ChildActor(actor); }

    bool IsChildOrUnread(RE::Actor* actor) { return ChildActor(actor) || UnreadActor(actor); }
    bool StopsFluids(RE::Actor* actor)
    {
        if (!actor) return true;
        if (!IsExcludedActor(actor)) return false;
        if (UnreadActor(actor)) return true;
        auto* const base = actor->GetActorBase();
        auto* const rec  = base ? base->GetRace() : nullptr;
        return !YoungRace::PlainMannequin(rec && rec == actor->GetRace(), MannequinActor(actor), ChildActor(actor), actor->GetScale());
    }
    const char* WhyNotAdult(RE::Actor* actor)
    {
        if (actor && ChildActor(actor)) {
            const char* const w = YoungRace::WhyActor(actor);
            static std::string s_t;
            s_t = std::string("a child: ") + (w ? w : "one of PPB's child skeletons");
            return s_t.c_str();
        }
        if (UnreadActor(actor)) return "an age that does not read";
        return MannequinActor(actor) ? "a mannequin" : nullptr;
    }
    bool IsDrivenActor(RE::Actor* actor) { return actor && SkeletonOf(actor) != nullptr; }

    bool WordWatched(std::uint32_t a_id)
    {
        if (!a_id) return false;
        for (const auto& w : g_wordWatch)
            if (w.load(std::memory_order_relaxed) == a_id) return true;
        return false;
    }

    bool SendAdult(const char* a_event, const std::string& a_strArg, float a_numArg, RE::Actor* a_sender, RE::Actor* a_other)
    {
        auto* const src = SKSE::GetModCallbackEventSource();
        if (!a_event || !src) return false;
        const char* const no = NoYou() ? "YOU are not read as an adult" : !a_sender ? "no sender" : IsExcludedActor(a_sender) ? "the sender is not read as an adult"
                             : a_other && IsExcludedActor(a_other) ? "somebody it names is not read as an adult" : nullptr;
        if (no) {
            logger::info("API EVENT {} NOT sent: {} [the age guard]", a_event, no);
            return false;
        }
        SKSE::ModCallbackEvent ev{ a_event, a_strArg.c_str(), a_numArg, a_sender };
        src->SendEvent(&ev);
        return true;
    }
    bool SendAdultGone(const char* a_event, const std::string& a_strArg, float a_numArg)
    {
        auto* const src = SKSE::GetModCallbackEventSource();
        if (!a_event || !src || NoYou()) return false;
        SKSE::ModCallbackEvent ev{ a_event, a_strArg.c_str(), a_numArg, nullptr };
        src->SendEvent(&ev);
        return true;
    }

    void NoteDriven(RE::Actor* actor)
    {
        if (!actor) return;
        if (MannequinActor(actor)) return;

        auto* pl = RE::PlayerCharacter::GetSingleton();
        if (!pl) return;
        const auto pp = pl->GetPosition(), ap = actor->GetPosition();
        const float dx = ap.x-pp.x, dy = ap.y-pp.y, dz = ap.z-pp.z;
        const float d2 = dx*dx + dy*dy + dz*dz;
        const float range = ObjectHold::ApiRangeU();
        if (range > 0.f && d2 > range * range) return;

        for (int i = 0; i < g_rosterN; ++i)
            if (g_roster[i].actor == actor) return;
        if (g_rosterN >= kMaxRoster) {

            int worst = 0;
            for (int i = 0; i < kMaxRoster; ++i) {
                if (g_roster[i].d2 > g_roster[worst].d2) worst = i;
            }
            if (d2 < g_roster[worst].d2) g_roster[worst] = { actor, actor->GetFormID(), d2 };
            return;
        }
        g_roster[g_rosterN++] = { actor, actor->GetFormID(), d2 };
    }

    void SendChoke(std::uint32_t aid, RE::Actor* actor, int hand, bool start, int why, float heldS)
    {
        char s[32];
        if (start) std::snprintf(s, sizeof s, "%s|choke", hand ? "L" : "R");
        else       std::snprintf(s, sizeof s, "%s|choke|%s", hand ? "L" : "R", ChokeRule::EndName(why));
        RE::TESForm* sender = actor ? static_cast<RE::TESForm*>(actor) : RE::TESForm::LookupByID(aid);
        SKSE::ModCallbackEvent ev{ start ? "PPB_ChokeStart" : "PPB_ChokeEnd", s, start ? static_cast<float>(hand) : heldS, sender };
        SKSE::GetModCallbackEventSource()->SendEvent(&ev);
    }

    inline int  ChokePalmMode() { return ObjectHold::g_tune.apiChokePalm > 0.5f ? 1 : 0; }
    inline bool ChokeHudOn()    { return ObjectHold::g_tune.apiChokeHud > 0.5f; }

    inline int  ChokeOrderMode() { const float v = ObjectHold::g_tune.apiChokeOrder; return !std::isfinite(v) ? 2 : (v > 1.5f ? 2 : (v > 0.5f ? 1 : 0)); }

    void ChokeHud(const std::string& text, const char* a_tag = "CHOKE HUD")
    {
        const bool vm = Ini::GetFloat("Diagnostics", "iTestSeqHud", 1.f) > 1.5f;
        if (vm) {
            if (auto* m = RE::BSScript::Internal::VirtualMachine::GetSingleton()) {
                auto* args = RE::MakeFunctionArguments(std::string(text));
                RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> cb;
                m->DispatchStaticCall("Debug", "Notification", args, cb);
                delete args;
            }
        } else
            RE::SendHUDMessage::ShowHUDMessage(text.c_str());
        logger::info("API {} via={} text=\"{}\"", a_tag, vm ? "vm" : "hud", text);
    }

    std::string SayWho(const PpbTouchContact& o)
    {
        const int   sp   = o._reserved[PPBAPI::kTailSourcePart];
        std::string part = sp > 0 ? WordOf(kSourcePartWord, sp) : "";
        for (char& c : part) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        const char* const side = o.wand ? "Left" : "Right";
        switch (o.sourceKind) {
        case PPBAPI::kSourceGenital: return "Your " + (part.empty() ? std::string("shaft") : part);
        case PPBAPI::kSourceHead:    return "Your " + (part.empty() ? std::string("head") : part);
        case PPBAPI::kSourceWeapon:  return fmt::format("{} weapon", side);
        case PPBAPI::kSourceObject:  return fmt::format("{} held thing", side);
        case PPBAPI::kSourceGrab:    return fmt::format("{} hand holds", side);
        default:                     return part.empty() ? fmt::format("{} hand", side) : fmt::format("{} {}", side, part);
        }
    }
    void SayChange(Contact& ct)
    {
        const bool hud = ObjectHold::g_tune.apiSayHud > 0.5f;
        if (!ct.emitted || (!hud && !ObjectHold::ApiLogEnabled())) return;
        const PpbTouchContact o = ForOutside(ct.pub);
        std::uint32_t k = 2166136261u;
        const auto    mix = [&](std::uint32_t v) { k = (k ^ v) * 16777619u; };
        for (const char* c = o.bodyPart; *c; ++c) mix(static_cast<unsigned char>(*c));
        for (int b : { static_cast<int>(PPBAPI::kTailWhere), static_cast<int>(PPBAPI::kTailStage), static_cast<int>(PPBAPI::kTailShaftState), static_cast<int>(PPBAPI::kTailSourcePart) }) mix(0x100u + o._reserved[b]);
        mix(0x300u + o._reserved[PPBAPI::kTailTouchWord]);
        if (k == ct.saidKey) return;
        ct.saidKey = k;
        if (ObjectHold::ApiLogEnabled()) {
            char packed[192];
            PackStr(o, packed, sizeof packed);
            logger::info("API SAYS {:08X} {} d={:.2f}u{}", o.actorFormId, packed, o.distU, PartsText(o));
        }
        const bool kid = o._reserved[PPBAPI::kTailChild] != 0;
        if (hud && (!kid || o.sourceKind <= PPBAPI::kSourceGrab)) {
            const int st = o._reserved[PPBAPI::kTailStage], pc = o.sourceKind == PPBAPI::kSourceGenital ? 0 : o._reserved[PPBAPI::kTailDepthPct];
            ChokeHud(fmt::format("{}: {}{}{}{}", kid ? fmt::format("{} hand", o.wand ? "Left" : "Right") : SayWho(o), o.bodyPart, st ? fmt::format(", stage {}", st) : std::string(),
                                 pc ? fmt::format(", {} %", pc) : std::string(), WordSaid(o)), "SAYS HUD");
        }
    }

    std::string ChokeHudName(const char* a)
    {
        const std::string s = a ? a : "";
        std::string out;
        int words = 0;
        for (std::size_t i = 0; i < s.size() && words < 4;) {
            while (i < s.size() && s[i] == ' ') ++i;
            std::size_t j = i;
            while (j < s.size() && s[j] != ' ') ++j;
            if (j > i) { out += (out.empty() ? "" : " ") + s.substr(i, j - i); ++words; }
            i = j;
        }
        if (out.size() > 28) out.resize(28);
        return out.empty() ? std::string("her") : out;
    }
    void ChokeHudStart(RE::Actor* actor, int hand)
    {
        ChokeHud("Choke ON: " + ChokeHudName(actor ? actor->GetName() : nullptr) + (hand ? ", left hand" : ", right hand"));
    }
    void ChokeHudEnd(int why, float heldS)
    {
        const char* w = why == ChokeRule::kEndLetGo ? "let go" : why == ChokeRule::kEndLost ? "hand off her neck"
                      : why == ChokeRule::kEndGone  ? "not tracked" : why == ChokeRule::kEndOff ? "signal off" : "ended";
        char s[64];
        std::snprintf(s, sizeof s, "Choke OFF: %s, %.1f s", w, (heldS == heldS) ? heldS : 0.f);
        ChokeHud(s);
    }

    void ChokeNotify(bool a_start)
    {
        if (!ObjectHold::ApiChokeNotifyOn()) return;
        auto* vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
        if (!vm) return;
        const char* text = a_start ? "Choke on" : "Choke off";
        auto* args = RE::MakeFunctionArguments(std::string(text));
        RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> cb;
        vm->DispatchStaticCall("Debug", "Notification", args, cb);
        delete args;
        logger::info("API CHOKE NOTIFY \"{}\" (apiChokeNotify 1: the in-game message, Debug.Notification)", text);
    }

    std::string ChokeOrderD3(bool live, const float d[ChokeRule::kNeck])
    {
        if (!live) return "-";
        char s[64];
        std::snprintf(s, sizeof s, "%.2f/%.2f/%.2fu", d[0], d[1], d[2]);
        return s;
    }
    std::string ChokeOrderFailed(int fail, const char* sep)
    {
        std::string s;
        if (fail & ChokeRule::kOrderThumb)  s += "thumb";
        if (fail & ChokeRule::kOrderFinger) s += (s.empty() ? std::string() : std::string(sep)) + "finger";
        if (fail & ChokeRule::kOrderPalm)   s += (s.empty() ? std::string() : std::string(sep)) + "palm";
        return s.empty() ? std::string("-") : s;
    }
    const char* ChokeOrderCap(int i)   { static const char* const k[ChokeRule::kNeck] = { "F", "RB", "LB" }; return (i >= 0 && i < ChokeRule::kNeck) ? k[i] : "-"; }
    const char* ChokeOrderProbe(int k) { static const char* const n[ChokeRule::kFing] = { "idx0", "idx1", "f3base", "f3tips" }; return (k >= 0 && k < ChokeRule::kFing) ? n[k] : "-"; }

    std::string ChokeOrderTail(const ChokeRule::OrderIn& oi, const ChokeRule::OrderOut& oo)
    {
        const int k = oo.shown;
        const std::string td = ChokeOrderD3(oi.thumbLive, oi.thumb);
        const std::string fd = k >= 0 ? ChokeOrderD3(true, oi.fing[k]) : std::string("-");
        const std::string pd = ChokeOrderD3(oi.palmLive, oi.palm);
        char s[320];
        std::snprintf(s, sizeof s, "thumb %s %s %s | finger %s %s %s %s | palm %s %s | failed: %s",
                      ChokeOrderCap(ChokeRule::ThumbOwn(oi.hand)), td.c_str(), (oo.fail & ChokeRule::kOrderThumb) ? "off" : "on",
                      ChokeOrderProbe(k), ChokeOrderCap(ChokeRule::FingerOwn(oi.hand)), fd.c_str(), (oo.fail & ChokeRule::kOrderFinger) ? "off" : "on",
                      pd.c_str(), !oi.palmLive ? "none" : (ChokeRule::AtFront(oi.palm) ? "front" : "side"), ChokeOrderFailed(oo.fail, " ").c_str());
        return s;
    }

    std::string ChokeOrderStartTxt(const ChokeRule::OrderIn& oi, const ChokeRule::OrderOut& oo)
    {
        const int tOwn = ChokeRule::ThumbOwn(oi.hand), fOwn = ChokeRule::FingerOwn(oi.hand);
        char t[24] = "-", f[24] = "-";
        if (oi.thumbLive)  std::snprintf(t, sizeof t, "%.2fu", oi.thumb[tOwn]);
        if (oo.shown >= 0) std::snprintf(f, sizeof f, "%.2fu", oi.fing[oo.shown][fOwn]);
        const std::string pd = ChokeOrderD3(oi.palmLive, oi.palm);
        char s[200];
        std::snprintf(s, sizeof s, " | order thumb %s %s finger %s %s %s palm F/RB/LB %s %s failed: %s", ChokeOrderCap(tOwn), t, ChokeOrderProbe(oo.shown), ChokeOrderCap(fOwn), f,
                      pd.c_str(), !oi.palmLive ? "none" : (ChokeRule::AtFront(oi.palm) ? "front" : "side"), ChokeOrderFailed(oo.fail, " ").c_str());
        return s;
    }
    void ChokeOrderLine(std::uint32_t aid, int hand, const char* verdict, const ChokeRule::OrderIn& oi, const ChokeRule::OrderOut& oo)
    {
        logger::info("API CHOKE ORDER {:08X} {} {} | {}", aid, hand ? "L" : "R", verdict, ChokeOrderTail(oi, oo));
    }

    bool ChokeOrderClose(ChokeSlot& cs, int hand, std::uint64_t now, const char* why, bool wasOn, float heldS)
    {
        bool never = false;
        if (ChokeOrderMode() >= 1) {
            const std::string last = cs.ordSig[hand] >= 0 ? ChokeOrderFailed(cs.ordSig[hand], " ") : std::string("?");
            if (wasOn && cs.ordTrack[hand] && !cs.ordHeld[hand]) {
                never = true;
                logger::info("API CHOKE ORDER {:08X} {} NEVER | today's choke ended why={} held={:.2f}s and his order never held in it | last failed: {}", cs.actorId,
                             hand ? "L" : "R", why, heldS, last);
            } else if (!wasOn && cs.ordWait[hand]) {
                logger::info("API CHOKE ORDER {:08X} {} REFUSED after {:.2f}s waiting why={} | no PPB_ChokeStart was sent | last failed: {}", cs.actorId, hand ? "L" : "R",
                             static_cast<float>(now - cs.waitMs[hand]) / 1000.f, why, last);
            }
        }
        cs.ordSig[hand]   = -1;
        cs.ordTrack[hand] = cs.ordHeld[hand] = cs.ordWait[hand] = false;
        cs.todayOnMs[hand] = cs.waitMs[hand] = 0;
        return never;
    }

    void ChokeOrderTick(ChokeSlot& cs, int hand, int om, const ChokeRule::State& st, const ChokeRule::OrderIn& oi, const ChokeRule::OrderOut& oo, std::uint64_t now,
                        std::uint32_t dwellMs)
    {
        const int sig = oo.fail;
        if (om == 1 && st.on && cs.ordTrack[hand] && !cs.ordHeld[hand] && sig == 0) {
            cs.ordHeld[hand] = true;
            cs.ordSig[hand]  = sig;
            char v[80];
            std::snprintf(v, sizeof v, "WOULD START +%.2fs after today's START", static_cast<float>(now - cs.todayOnMs[hand]) / 1000.f);
            ChokeOrderLine(cs.actorId, hand, v, oi, oo);
            if (ChokeHudOn()) ChokeHud("Strict rule would start the choke now");
            return;
        }
        if (om == 2 && st.cand && !st.on && now - st.candMs >= dwellMs) {
            if (!cs.ordWait[hand] || sig != cs.ordSig[hand]) {
                if (!cs.ordWait[hand]) { cs.ordWait[hand] = true; cs.waitMs[hand] = now; }
                cs.ordSig[hand] = sig;
                ChokeOrderLine(cs.actorId, hand, "WAITING", oi, oo);
            }
            return;
        }
        if (sig != cs.ordSig[hand]) {
            cs.ordSig[hand] = sig;
            ChokeOrderLine(cs.actorId, hand, st.on ? "CHANGE state=on" : "CHANGE state=cand", oi, oo);
        }
    }

    void ChokePalmLine(RE::Actor* actor, const TouchFam& tfA, int hand, const char* at, const ChokeRule::State& st,
                       const float (*ca)[3], const float (*cb)[3], const float* cr, float touchU, const char* ordVerdict)
    {
        const HandProbes& hp = g_hp[hand];
        const Probe& slab = hp.boxes[kSlabBox];
        const std::uint32_t aid = actor->GetFormID();
        const std::uint32_t npcBase = actor->GetActorBase() ? actor->GetActorBase()->GetFormID() : aid;
        int fs = -1, fc = -1;
        bool fl = false;
        const bool frontKnown = tfA.nf && CDesc::ChildOfRoleIn(tfA.nf->id, CDesc::Role::NeckFront, fs, fl, fc) && fs == 7 && !fl && fc >= 0;

        float bestD = 1e9f;
        int   bestS = -1, bestC = -1;
        if (slab.live && tfA.nf) {
            static const int kPalmSlots[3] = { 3, 7, 6 };
            for (int s : kPalmSlots) {
                const int listN = GrabDiag::SlotLiveChildren(actor, s);
                const int nCh   = listN > 0 ? listN : 1;
                for (int ch = 0; ch < nCh; ++ch) {
                    const CDesc::ChildDesc* cd = NewChild(tfA.nf, s, false, ch);
                    if (NewChildSilent(cd, npcBase) || (cd && (cd->flags & CDesc::kInternal))) continue;
                    float a[3], b[3], r = 0.f;
                    if (!GrabDiag::ReadCapsuleWorldUSide(actor, s, false, ch, a, b, &r)) continue;
                    const float d = SegPointDistU(a, b, slab.bc) - r;
                    if (d < bestD) { bestD = d; bestS = s; bestC = ch; }
                }
            }
        }
        char nearest[48] = "-";
        if (bestS >= 0)
            BodyPartNameFor(tfA, bestS, false, bestC, nearest, sizeof nearest, IsMaleActor(actor), GrabDiag::IsBeastActorForNames(actor), false);

        float cen[ChokeRule::kNeck] = { 1e9f, 1e9f, 1e9f };
        if (slab.live)
            for (int i = 0; i < ChokeRule::kNeck; ++i) cen[i] = SegPointDistU(ca[i], cb[i], slab.bc) - cr[i];
        static const char* const kProbe[6] = { "idx0", "idx1", "f3base", "f3tips", "PALM", "THUMB" };
        char pr[6][40];
        for (int bx = 0; bx < kHandBoxN; ++bx) {
            if (!hp.boxes[bx].live) { std::snprintf(pr[bx], sizeof pr[bx], "%s -", kProbe[bx]); continue; }
            float d[ChokeRule::kNeck];
            for (int i = 0; i < ChokeRule::kNeck; ++i)
                d[i] = (hp.boxes[bx].box ? SegObbDistU(ca[i], cb[i], hp.boxes[bx].bc, hp.boxes[bx].bR, hp.boxes[bx].bh)
                                         : SegPointDistU(ca[i], cb[i], hp.boxes[bx].p)) - cr[i];
            std::snprintf(pr[bx], sizeof pr[bx], "%s %.2f/%.2f/%.2f", kProbe[bx], d[0], d[1], d[2]);
        }
        {
            float ta[3], tt[3];
            if (HandBox::ThumbSegmentWorldU(hand, ta, tt)) {
                float d[ChokeRule::kNeck];
                for (int i = 0; i < ChokeRule::kNeck; ++i) d[i] = SegSegDistU(ca[i], cb[i], ta, tt) - cr[i];
                std::snprintf(pr[5], sizeof pr[5], "%s %.2f/%.2f/%.2f", kProbe[5], d[0], d[1], d[2]);
            } else
                std::snprintf(pr[5], sizeof pr[5], "%s -", kProbe[5]);
        }

        const float lim = touchU + (slab.live ? (std::min)(slab.bh[0], (std::min)(slab.bh[1], slab.bh[2])) : 0.f);
        char verdict[112];
        if (!slab.live || bestS < 0) {
            std::snprintf(verdict, sizeof verdict, "WOULD REFUSE (no palm box)");
        } else {
            const bool nearFront = frontKnown && bestS == 7 && bestC == fc;
            const bool ok = ChokeRule::PalmOk(nearFront, cen[0], touchU, slab.bh);
            std::snprintf(verdict, sizeof verdict, "%s '%s' (palm centre: Front Neck %.2fu, limit %.2fu%s)", ok ? "ok" : "WOULD REFUSE", nearest, cen[0], lim,
                          ok ? "" : (nearFront ? ", too far" : ", nearer elsewhere"));
        }
        char centre[64];
        if (slab.live) std::snprintf(centre, sizeof centre, "%.2f/%.2f/%.2f", cen[0], cen[1], cen[2]);
        else           std::snprintf(centre, sizeof centre, "-");
        logger::info("API CHOKE PALM {:08X} {} {} today={} | palm centre nearest '{}' {:.2f}u ({}.C{}) | centre F/RB/LB {}u | {} | {} | {} | {} | {} | {} (F/RB/LB u) | {}",
                     aid, hand ? "L" : "R", at, st.on ? "on" : (st.cand ? "cand" : "idle"), nearest, bestS >= 0 ? bestD : 0.f,
                     bestS >= 0 ? GrabDiag::SlotLabel(bestS) : "-", bestC, centre, pr[0], pr[1], pr[2], pr[3], pr[4], pr[5], ordVerdict ? ordVerdict : verdict);
    }
    void ChokeTick(RE::Actor* actor, const TouchFam& tfA, std::uint64_t now)
    {
        const std::uint32_t aid = actor->GetFormID();
        const bool enabled = ObjectHold::ApiChokeEnabled();
        const bool grabR = g_hp[0].grabActorId == aid, grabL = g_hp[1].grabActorId == aid;
        ChokeSlot* cs = nullptr;
        for (ChokeSlot& s : g_choke) if (s.actorId == aid) { cs = &s; break; }
        if (!cs) {
            if (!enabled || !(grabR || grabL)) return;
            for (ChokeSlot& s : g_choke) if (!s.actorId) { cs = &s; break; }
            if (!cs) return;
            *cs = ChokeSlot{};
            cs->actorId = aid;
        }
        cs->seen = true;

        bool allowed = !IsExcludedActor(actor) && !NoYou() && !GrabDiag::IsWerewolfActor(actor) && tfA.nf && !(tfA.nf->famFlags & CDesc::kFamChild);
        static const CDesc::Role kNeckRole[ChokeRule::kNeck] = { CDesc::Role::NeckFront, CDesc::Role::NeckBackR, CDesc::Role::NeckBackL };
        float ca[ChokeRule::kNeck][3]{}, cb[ChokeRule::kNeck][3]{}, cr[ChokeRule::kNeck]{};
        for (int i = 0; i < ChokeRule::kNeck && allowed; ++i) {
            int s = -1, c = -1;
            bool l = false;
            allowed = CDesc::ChildOfRoleIn(tfA.nf->id, kNeckRole[i], s, l, c) && s == 7 && !l && c >= 0 &&
                      GrabDiag::ReadCapsuleWorldUSide(actor, 7, false, c, ca[i], cb[i], &cr[i]);
        }
        const float touchU = ObjectHold::ApiTouchU();
        const float exitU  = touchU + ObjectHold::ApiExitPadU();
        const float dwS    = ObjectHold::ApiDwellS();
        const std::uint32_t dwellMs = (dwS > 0.f) ? static_cast<std::uint32_t>(dwS * 1000.f + 0.5f) : 0u;
        static const char* const kVia[6] = { "idx0", "idx1", "f3base", "f3tips", "PALM", "THUMB" };
        static const char* const kNeckTag[ChokeRule::kNeck] = { "F", "RB", "LB" };
        const int om = ChokeOrderMode();
        for (int hand = 0; hand < 2; ++hand) {
            ChokeRule::In in;
            in.enabled = enabled;
            in.allowed = allowed;
            in.grab    = hand ? grabL : grabR;
            in.touchU  = touchU;
            in.exitU   = exitU;
            in.dwellMs = dwellMs;
            in.nowMs   = now;
            int via[ChokeRule::kNeck] = { -1, -1, -1 };
            bool thumb = false;
            ChokeRule::OrderIn  oi;
            ChokeRule::OrderOut ordOut;
            bool ordOn = false;
            oi.hand   = hand;
            oi.touchU = touchU;
            if (enabled && allowed && in.grab) {
                const HandProbes& hp = g_hp[hand];
                float ta[3], tt[3];
                thumb = HandBox::ThumbSegmentWorldU(hand, ta, tt);
                for (int i = 0; i < ChokeRule::kNeck; ++i) {
                    float best = 1e9f;
                    for (int bx = 0; bx < kHandBoxN; ++bx) {
                        if (!hp.boxes[bx].live) continue;
                        const float d = (hp.boxes[bx].box
                                         ? SegObbDistU(ca[i], cb[i], hp.boxes[bx].bc, hp.boxes[bx].bR, hp.boxes[bx].bh)
                                         : SegPointDistU(ca[i], cb[i], hp.boxes[bx].p)) - cr[i];
                        if (bx < ChokeRule::kFing) oi.fing[bx][i] = d;
                        if (d < best) { best = d; via[i] = bx; }
                    }
                    if (thumb) {
                        const float d = SegSegDistU(ca[i], cb[i], ta, tt) - cr[i];
                        oi.thumb[i] = d;
                        if (d < best) { best = d; via[i] = 5; }
                    }
                    in.d[i] = best;
                }

                if (om >= 1) {
                    for (int bx = 0; bx < ChokeRule::kFing; ++bx) oi.fingLive[bx] = hp.boxes[bx].live;
                    oi.thumbLive = thumb;
                    GrabDiag::ObjBoxU ob{};
                    oi.palmLive = !HandBox::HiggsAway(hand) && !HandBox::HandLost(hand) && GrabDiag::HandSlabBoxU(hand == 1, ob);
                    if (oi.palmLive)
                        for (int i = 0; i < ChokeRule::kNeck; ++i) oi.palm[i] = SegObbDistU(ca[i], cb[i], ob.c, ob.R, ob.h) - cr[i];
                    ordOut = ChokeRule::Order(oi);
                    ordOn  = true;
                }
            }

            if (enabled && allowed && in.grab) {
                const int m = ChokeRule::ReachMask(in.d, touchU);
                if (m != cs->reach[hand] && ObjectHold::ApiLogEnabled()) {
                    char set[16] = "{";
                    for (int i = 0; i < ChokeRule::kNeck; ++i)
                        if (m & (1 << i)) { if (set[1]) std::strcat(set, ","); std::strcat(set, kNeckTag[i]); }
                    std::strcat(set, "}");
                    logger::info("API CHOKE REACH {:08X} {} {} | F={:.2f}u ({}) RB={:.2f}u ({}) LB={:.2f}u ({}) thumb={} | reach {:.2f}u / stay {:.2f}u",
                                 aid, hand ? "L" : "R", set, in.d[0], via[0] >= 0 ? kVia[via[0]] : "-", in.d[1], via[1] >= 0 ? kVia[via[1]] : "-",
                                 in.d[2], via[2] >= 0 ? kVia[via[2]] : "-", thumb ? "ok" : "none", touchU, exitU);
                }
                cs->reach[hand] = m;
            } else {
                cs->reach[hand] = -1;
            }
            const std::uint64_t candMs = cs->st[hand].candMs;
            if (om == 2) {
                in.orderGate = true;
                in.orderOk   = ordOn && ordOut.fail == 0;
            }
            const bool wasActive = cs->st[hand].cand || cs->st[hand].on;
            const ChokeRule::Out o = ChokeRule::Step(cs->st[hand], in);
            if (o.edge > 0) {
                std::string ordTxt;
                if (ordOn) {
                    ordTxt = ChokeOrderStartTxt(oi, ordOut);
                    if (om == 2) {
                        char w[40];
                        std::snprintf(w, sizeof w, " waited %.2fs", static_cast<float>(now - candMs - dwellMs) / 1000.f);
                        ordTxt += w;
                    }
                }
                logger::info("API CHOKE START {:08X} '{}' {} | F={:.2f}u ({}) RB={:.2f}u ({}) LB={:.2f}u ({}) | all three for {:.2f}s (dwell) -> PPB_ChokeStart \"{}|choke\"{}",
                             aid, actor->GetName(), hand ? "L" : "R", in.d[0], via[0] >= 0 ? kVia[via[0]] : "-", in.d[1], via[1] >= 0 ? kVia[via[1]] : "-",
                             in.d[2], via[2] >= 0 ? kVia[via[2]] : "-", static_cast<float>(now - candMs) / 1000.f, hand ? "L" : "R", ordTxt);
                SendChoke(aid, actor, hand, true, ChokeRule::kEndNone, 0.f);
                ChokeNotify(true);
                if (ordOn) {
                    ChokeOrderLine(aid, hand, (om == 1 && ordOut.fail) ? "WOULD WAIT" : "ok", oi, ordOut);
                    cs->ordSig[hand]    = ordOut.fail;
                    cs->ordTrack[hand]  = om == 1;
                    cs->ordHeld[hand]   = ordOut.fail == 0;
                    cs->ordWait[hand]   = false;
                    cs->todayOnMs[hand] = now;
                    cs->waitMs[hand]    = 0;
                }
                if (ChokeHudOn()) {
                    if (om == 1 && ordOn)
                        ChokeHud(ordOut.fail ? "Choke ON (old rule). Strict rule: no - " + ChokeOrderFailed(ordOut.fail, ", ") : std::string("Choke ON (old rule). Strict rule: yes"));
                    else
                        ChokeHudStart(actor, hand);
                }
            } else if (o.edge < 0) {
                logger::info("API CHOKE END {:08X} '{}' {} held={:.2f}s why={} -> PPB_ChokeEnd", aid, actor->GetName(), hand ? "L" : "R", o.heldS,
                             ChokeRule::EndName(o.why));
                SendChoke(aid, actor, hand, false, o.why, o.heldS);
                ChokeNotify(false);
                const bool never = ChokeOrderClose(*cs, hand, now, ChokeRule::EndName(o.why), true, o.heldS);
                if (ChokeHudOn()) {
                    if (never) ChokeHud("Choke OFF. Strict rule never started it");
                    else       ChokeHudEnd(o.why, o.heldS);
                }
            } else if (cs->st[hand].cand || cs->st[hand].on) {
                if (ordOn) ChokeOrderTick(*cs, hand, om, cs->st[hand], oi, ordOut, now, dwellMs);
            } else if (wasActive) {
                ChokeOrderClose(*cs, hand, now, !in.enabled ? "off" : (!in.allowed ? "gone" : (!in.grab ? "letgo" : "lost")), false, 0.f);
            }

            if (ChokePalmMode() && enabled && allowed && in.grab && (o.edge > 0 || ChokeRule::ReachMask(in.d, exitU) != 0)) {
                std::string ordV;
                if (ordOn) ordV = std::string(ordOut.fail ? "order FAILS | " : "order ok | ") + ChokeOrderTail(oi, ordOut) + " | PALMC " + ChokeOrderD3(oi.palmLive, oi.palm);
                ChokePalmLine(actor, tfA, hand, o.edge > 0 ? "START" : "tick", cs->st[hand], ca, cb, cr, touchU, ordOn ? ordV.c_str() : nullptr);
            }
        }

        if (!cs->st[0].cand && !cs->st[0].on && !cs->st[1].cand && !cs->st[1].on && !grabR && !grabL)
            *cs = ChokeSlot{};
    }

    namespace {
        struct FluidSlot : FluidRule::Life {
            PpbTouchContact pub{};
        };
        constexpr int kMaxFluid = kMaxContacts;
        FluidSlot     g_fluid[kMaxFluid];
        std::uint64_t g_fluidNo = 0;

        bool  FluidOn() { return Key1(ObjectHold::g_tune.apiFluidSource); }
        float FluidGap(const void* a_at, int, const float a[3], const float b[3]) { return SegPointDistU(a, b, static_cast<const float*>(a_at)); }

        bool FluidPlace(const ActorAsk& q, const FluidLanding& a, int& o_slot, bool& o_left, int& o_child)
        {
            const CDesc::FamilyDesc* const nf = q.tf.nf;
            o_left = false;
            if (a.inside) {
                static constexpr CDesc::Role kIn[3][3] = { { CDesc::Role::VagEntranceRingF, CDesc::Role::VagMiddleRingF, CDesc::Role::VagDeepRingF },
                                                           { CDesc::Role::AnalEntranceRingF, CDesc::Role::AnalDeepRingF, CDesc::Role::AnalDeepRingF },
                                                           { CDesc::Role::MouthSensorEntrance, CDesc::Role::MouthSensorDeep, CDesc::Role::MouthSensorDeep } };
                const int op = a.area == PPBAPI::kAreaVagina ? 0 : a.area == PPBAPI::kAreaAnus ? 1 : 2;
                return nf && a.stage >= 1 && a.stage <= 3 && TouchSurface::AddressOf(nf, static_cast<int>(kIn[op][a.stage - 1]), o_slot, o_child);
            }
            if (!a.atU || !std::isfinite(a.atU[0]) || !std::isfinite(a.atU[1]) || !std::isfinite(a.atU[2])) return false;
            const bool dark[3] = { false, DressGate::TouchDark(q.a, DressGate::kVaginal), DressGate::TouchDark(q.a, DressGate::kAnal) };
            const CDesc::FamilyDesc* const dgFam = nf ? nf : q.tf.lf;
            const bool beast = GrabDiag::IsBeastActorForNames(q.a), ww = GrabDiag::IsWerewolfActor(q.a);
            FluidRule::Choice pick;
            pick.area    = a.area;
            pick.side    = a.eye ? 0 : SideOfChar(a.side);
            pick.opening = (a.area == PPBAPI::kAreaVagina && !dark[1]) || (a.area == PPBAPI::kAreaAnus && !dark[2]);
            struct { int slot = 0, child = 0; bool left = false; } at[2];
            const auto see = [&](int s, bool l, int c, const float ca[3], const float cb[3], float r) {
                if (NeverPublished(q, s, l, c)) return;
                const int o = dgFam ? CDesc::DressOpeningOf(dgFam, s, l, c) : 0;
                if (o >= 1 && o <= 2 && dark[o]) return;
                const int  sub   = SubOfFor(q.tf, s, l, c, false, ww), ar = AreaByteOf(q.tf, s, l, c), part = TellOf(q.tf, s, l, c, false, beast, ww).part;
                const bool inner = part == PPBAPI::kPartInMouth || part == PPBAPI::kPartInVagina || part == PPBAPI::kPartInAnus || SubRegionDepthOf(sub) >= PPBAPI::kDepthInside;
                int        t     = 0;
                if (pick.See(SegPointDistU(ca, cb, a.atU) - r, ar, SideByteOf(q.tf, s, l, c, false, beast, ww), IsOpeningPlace(sub, ar), inner, t)) { at[t].slot = s; at[t].child = c; at[t].left = l; }
            };
            static TouchSurface::Set set;
            if (nf) {
                TouchSurface::Near nr;
                nr.n = 1; nr.gap = &FluidGap; nr.ctx = a.atU; nr.reachU = 1.0e6f;
                TouchSurface::Collect(q.a, nf, nr, set);
            }
            for (int s = 0; s < kSlots; ++s) {
                const int n = (std::max)(1, GrabDiag::SlotLiveChildren(q.a, s));
                for (int side = 0; side < (GrabDiag::SlotHasLeftTwin(s) ? 2 : 1); ++side)
                    for (int c = 0; c < n; ++c) {
                        float ca[3], cb[3], r = 0.f;
                        if (!GrabDiag::ReadCapsuleWorldUSide(q.a, s, side == 1, c, ca, cb, &r)) { if (c == 0) break; continue; }
                        if (nf && StoodDown(set, NewChild(nf, s, side == 1, c))) continue;
                        see(s, side == 1, c, ca, cb, r);
                    }
                for (int i = nf ? set.from[s] : 0, e = nf ? set.from[s] + set.cnt[s] : 0; i < e; ++i) see(set.p[i].slot, false, set.p[i].child, set.p[i].a, set.p[i].b, set.p[i].r);
            }
            const int t = pick.Tier();
            if (t < 0) return false;
            o_slot = at[t].slot; o_child = at[t].child; o_left = at[t].left;
            return true;
        }

        void FluidStamp(FluidSlot& f, const ActorAsk& q, const FluidLanding& a, int slot, bool left, int child)
        {
            const bool beast = GrabDiag::IsBeastActorForNames(q.a), ww = GrabDiag::IsWerewolfActor(q.a);
            const char* const skel = SkeletonOf(q.a);
            PpbTouchContact& p = f.pub;
            p               = PpbTouchContact{};
            p.actorFormId   = q.a->GetFormID();
            p.toucherFormId = 0x14;
            p.wand          = PPBAPI::kWandNone;
            p.slot          = slot;
            p.child         = child;
            p.leftTwin      = left ? 1 : 0;
            p.sourceKind    = PPBAPI::kSourceFluid;
            std::snprintf(p.skeleton, sizeof p.skeleton, "%s", skel ? skel : "");
            std::snprintf(p.sourceName, sizeof p.sourceName, "%s", "cum");
            BodyPartNameFor(q.tf, slot, left, child, p.bodyPart, sizeof p.bodyPart, false, beast, ww);
            StampClassFor(p, q.tf, slot, left, child, -1, false, ww);
            StampGenLevel(p, q.a);
            StampExtras(p, q.tf, slot, left, child, q.a);
            Told t;
            if (a.eye) { t.part = PPBAPI::kPartEye; t.side = static_cast<std::uint8_t>(SideOfChar(a.side)); t.eye = true; }
            else t = AsBreast(TellOf(q.tf, slot, left, child, false, beast, ww));
            StampParts(p, t);
            if (const char* const tn = ToldName(t); tn[0]) std::snprintf(p.bodyPart, sizeof p.bodyPart, "%s", tn);
            StampNow(p, a.inside ? a.stage : 0, a.inside ? a.pct : 0, 0, 0);
        }

        PpbTouchContact FluidOut(const FluidSlot& f, bool a_digest)
        {
            PpbTouchContact n = ForOutside(f.pub);
            if (a_digest && n.bodyPart[0] && !n._reserved[PPBAPI::kTailChild]) std::snprintf(n.bodyPart, sizeof n.bodyPart, "%s(%.40s)", RegionLabel(n.region), f.pub.bodyPart);
            return n;
        }

        void EmitFluid(FluidSlot& f, int a_phase, RE::Actor* a, const char* a_why)
        {
            PpbTouchContact n = FluidOut(f, true);
            if (a_phase == PPBAPI::kPhaseEnd) n.sourceKind = PPBAPI::kSourceFluid;
            for (int i = 0; i < g_cbN; ++i)
                if (g_cbs[i]) g_cbs[i](&n, a_phase);
            const bool adult = !n._reserved[PPBAPI::kTailChild];
            if (a_phase == PPBAPI::kPhaseStart && ObjectHold::g_tune.apiSayHud > 0.5f && adult) {
                const int st = n._reserved[PPBAPI::kTailStage];
                ChokeHud(fmt::format("Cum: {}{}", f.pub.bodyPart, st ? fmt::format(", stage {}", st) : std::string()), "SAYS HUD");
            }
            if (!ObjectHold::ApiLogEnabled() || a_phase == PPBAPI::kPhaseContinue) return;
            if (!adult) logger::info("API FLUID END {:08X} touch #{} dur={:.2f}s why={}: told without a place [the age guard]", f.at.her, f.no, f.pub.durationS, a_why);
            else if (a_phase == PPBAPI::kPhaseStart)
                logger::info("API FLUID START {:08X} '{}' {} touch #{} side={} inside={} | {}{} slot={} child={} | spurt {} of fire #{} [apiFluidSource 1]", f.at.her, a && a->GetName() ? a->GetName() : "", AreaLabel(f.at.area),
                             f.no, f.at.side, f.at.inside ? 1 : 0, n.bodyPart, PartsText(f.pub), f.pub.slot, f.pub.child, f.spurt, f.fire);
            else
                logger::info("API FLUID END {:08X} '{}' {} touch #{} side={} inside={} | {} dur={:.2f}s why={} | spurt {} of fire #{}", f.at.her, a && a->GetName() ? a->GetName() : "", AreaLabel(f.at.area), f.no,
                             f.at.side, f.at.inside ? 1 : 0, n.bodyPart, f.pub.durationS, a_why, f.spurt, f.fire);
        }

        void FluidTick(std::uint64_t a_now)
        {
            for (FluidSlot& f : g_fluid) {
                if (!f.live) continue;
                auto* const    a = RE::TESForm::LookupByID<RE::Actor>(f.at.her);
                FluidRule::Now n;
                n.adult = AdultAsk(a);
                const ActorAsk q = n.adult ? AskActor(f.at.her) : ActorAsk{};
                n.on   = FluidOn() && ObjectHold::ApiTouchEnabled();
                n.here = q.ok && a->Get3D(false) != nullptr;
                n.ms   = a_now;
                const char*          why = "";
                const FluidRule::Act act = FluidRule::Step(f, n, why);
                if (act == FluidRule::kNothing || act == FluidRule::kForget) continue;
                if (!a) why = "deleted";
                f.pub.durationS = static_cast<float>(a_now - f.bornMs) / 1000.f;
                if (!n.adult) StampKid(f.pub);
                else if (n.here) {
                    StampClassFor(f.pub, q.tf, f.pub.slot, f.pub.leftTwin != 0, f.pub.child, -1, false, GrabDiag::IsWerewolfActor(a));
                    StampGenLevel(f.pub, a);
                }
                EmitFluid(f, act == FluidRule::kStart ? PPBAPI::kPhaseStart : act == FluidRule::kEnd ? PPBAPI::kPhaseEnd : PPBAPI::kPhaseContinue, a, why);
            }
            FluidRule::Pack(g_fluid);
        }

        int AddFluid(PpbTouchContact* out, int n, int max, bool a_digest)
        {
            const int room = (std::min)(max, kMaxContacts);
            for (const FluidSlot& f : g_fluid)
                if (n < room && f.live && f.told && AdultAsk(RE::TESForm::LookupByID<RE::Actor>(f.at.her))) out[n++] = FluidOut(f, a_digest);
            return n;
        }
    }  // namespace

    const char* NoteFluid(RE::Actor* a_her, const FluidLanding& a)
    {
        if (!FluidOn() || !ObjectHold::ApiTouchEnabled()) return nullptr;
        if (!AdultAsk(a_her)) return "none [the age guard]";
        const ActorAsk q = AskActor(a_her->GetFormID());
        if (!q.ok || IsMaleActor(q.a)) return "none: she wears no body of PPB's";
        int  slot = 0, child = 0;
        bool left = false;
        if (!FluidPlace(q, a, slot, left, child)) return "none: no capsule of hers answers there";
        FluidSlot* const f = FluidRule::Land(g_fluid, FluidRule::Place{ a_her->GetFormID(), a.area, a.side, a.inside }, a.fire, a.spurt, NowMs(), g_fluidNo);
        if (!f) return "none: its list is full";
        FluidStamp(*f, q, a, slot, left, child);
        return "a touch of its own begins";
    }

    void OnFrame()
    {
        // consume-and-clear the roster even when throttled/off — the pointers are
        // same-frame-only and must never survive into a later frame.
        RosterEntry roster[kMaxRoster];
        int rosterN = g_rosterN;
        std::memcpy(roster, g_roster, sizeof(RosterEntry) * (size_t)rosterN);
        g_rosterN = 0;

        // ★ 2026-09-07 (report 33 §8.3): the engine's own hand contacts, resolved EVERY frame, BEFORE
        // the apiHz throttle below — this is the clock PushStep's hand-travel anchor lives on now.
        CollectEngineHandTouches(roster, rosterN);
        WordEngineFrame(roster, rosterN, ObjectHold::ApiTouchEnabled());

        // 2026-08-19: the ORIFICE DRIVE consumes the probe set (CopyProbes) and nothing else
        // from this tick, so it must be able to run with the contact engine off. Assemble the
        // probes for it, then leave — none of the contact/digest/event machinery below runs.
        const bool apiOn = ObjectHold::ApiTouchEnabled();
        if (!apiOn) WordWatchClear();
        if (!apiOn) FluidTick(NowMs());
        if (!apiOn && !ObjectHold::OrificeEnabled()) return;
        const std::uint64_t now = NowMs();
        const float hz = ObjectHold::ApiHz();
        if (now - g_lastTickMs < (std::uint64_t)(1000.f / (hz < 1.f ? 1.f : hz))) return;
        g_lastTickMs = now;
        if (!apiOn) { CollectProbes(); return; }
        {
            static int s_chokeSaid = -1;
            const int on = ObjectHold::ApiChokeEnabled() ? 1 : 0;
            if (on != s_chokeSaid) {
                s_chokeSaid = on;
                logger::info("PPB FEATURES: choke signal = {} [PPB_tuning.txt apiChoke] (Touch API build {}, PpbTouchAPI.h md5 {}) - {}", on ? "ON" : "OFF",
                             static_cast<unsigned int>(PPBAPI::kBuildStrokes), PPB_TOUCH_API_MD5, on ? "one hand HIGGS-holding an adult on a rebuilt skeleton, that hand (+ its choke-only thumb) within reach of all "
                                                  "three neck capsules -> PPB_ChokeStart / PPB_ChokeEnd + byte 148 (B94 s3: COMPILED ON = the standard; the in-game message "
                                                  "\"Choke on\" / \"Choke off\" at each START / END = apiChokeNotify)"
                                                : "no PPB_ChokeStart / End, byte 148 = 0 on every contact (= build 20108's contacts)");
            }
        }
        {
            static int s_orderSaid = 0;
            const int om = ChokeOrderMode();
            if (om != s_orderSaid) {
                s_orderSaid = om;
                logger::info("API CHOKE ORDER MODE {} = {} [PPB_tuning.txt apiChokeOrder] - {}", om, om == 2 ? "ENFORCE" : (om == 1 ? "SHADOW" : "OFF"),
                             om == 2 ? "a choke STARTs only on a tick where his ordered wrap holds (right hand: thumb on her Right Back Of Neck, a finger on her Left "
                                       "Back Of Neck, the palm at her front; the left hand mirrored)"
                                     : (om == 1 ? "today's rule decides every choke; API CHOKE ORDER says what his ordered wrap would do"
                                                : "today's rule alone (no ORDER line, no choke-only palm read)"));
            }
        }
        {
            g_wordOn = ObjectHold::ApiWordOn();
            g_wordFurn = ObjectHold::ApiWordFurnitureOn();
            WordParams(g_wordP);
            for (WordShot& w : g_wordNow) w.have = false;
            if (!g_wordOn) WordWatchClear();
            static std::uint32_t s_wordSaid = 0;
            std::uint32_t        wk         = 2166136261u;
            const auto           wmix       = [&](float f) { std::uint32_t b = 0; std::memcpy(&b, &f, sizeof b); wk = (wk ^ b) * 16777619u; };
            wmix(g_wordOn ? 1.f : 0.f);
            for (int g = 1; g < TW::kGroups; ++g) { wmix(g_wordP.gentle[g]); wmix(g_wordP.firm[g]); }
            wmix(g_wordP.firmX);
            wmix(g_wordP.gentleS);
            wmix(g_wordP.jumpU);
            for (const float f : { g_wordP.swing ? 1.f : 0.f, g_wordP.swingU, g_wordP.swingFirmU, g_wordP.dentFirmU, g_wordP.runCarry ? 1.f : 0.f, g_wordP.tapGentle ? 1.f : 0.f,
                                   g_wordP.pushFirm ? 1.f : 0.f, g_wordP.eye ? 1.f : 0.f, g_wordFurn ? 1.f : 0.f })
                wmix(f);
            if (wk != s_wordSaid) {
                s_wordSaid = wk;
                std::string bars;
                for (int g = 1; g < TW::kGroups; ++g)
                    bars += g == TW::kGEye && !g_wordP.eye ? std::string(", eye off")
                                                          : fmt::format("{}{} {:.2f}/{:.2f}", g > 1 ? ", " : "", TW::kGroupName[g], g_wordP.gentle[g],
                                                                        g_wordP.firm[g] > 0.f ? g_wordP.firm[g] : g_wordP.gentle[g] * g_wordP.firmX);
                logger::info("PPB FEATURES: touch word = {} [PPB_tuning.txt apiWord; PPB_Settings.ini [API] bTouchWord] - byte 157 of every contact (Touch API build {}): {}", g_wordOn ? "ON" : "OFF",
                             static_cast<unsigned int>(PPBAPI::kBuildStrokes),
                             g_wordOn ? fmt::format("(B125 v2) FIRM the moment the touched part reaches its own firm bar (it stays; a push reaction by that hand: {}), GENTLE after {:.2f} s under its gentle bar "
                                                    "(the run follows the hand: {}; a short tap = gentle at its end: {}), else none | gentle / firm u: {} | a Havok breast: {} | in furniture: {} | a jump "
                                                    "over {:.1f} u = not judged | his finger, palm, fist, hand, a held thing, his shaft, his head (her eye: his finger only); never a grab, a weapon, the fluid | "
                                                    "children, mannequins, an unread age: always 0", g_wordP.pushFirm ? "firm" : "no word (B124)", g_wordP.gentleS,
                                                    g_wordP.runCarry ? "on" : "off (B124)", g_wordP.tapGentle ? "on" : "off (B124)", bars,
                                                    g_wordP.swing ? fmt::format("its SWING (the mean of its shells) gentle {:.2f} / firm {:.2f} u, one shell {} = firm", g_wordP.swingU, g_wordP.swingFirmU,
                                                                                g_wordP.dentFirmU > 0.f ? fmt::format("{:.2f} u", g_wordP.dentFirmU) : std::string("never"))
                                                                  : std::string("its largest shell (B124)"),
                                                    g_wordFurn ? "judged where a Havok part reads (F1)" : "frozen (B124)", g_wordP.jumpU)
                                      : std::string("byte 157 = 0 on every contact (= B121), nothing is read"));
            }
        }

        // nearest-first, capped at apiMaxActors
        const int maxA = ObjectHold::ApiMaxActors();
        for (int i = 1; i < rosterN; ++i)                          // insertion sort, n ≤ 8
            for (int j = i; j > 0 && roster[j].d2 < roster[j-1].d2; --j)
                std::swap(roster[j], roster[j-1]);
        if (maxA > 0 && rosterN > maxA) rosterN = maxA;

        CollectProbes();
        CollectEngineWeaponHits(rosterN);   // real Havok weapon contacts, resolved to slot+child

        for (Contact& ct : g_contacts) ct.seen = false;
        ++g_apiTick;
        LiveSaid liveWas[kMaxRoster];
        std::memcpy(liveWas, g_live, sizeof liveWas);
        for (LiveSaid& l : g_live) l = LiveSaid{};
        for (MouthNow& m : g_mouthNow) m = MouthNow{};
        const float touchU = ObjectHold::ApiTouchU();
        const float exitU  = touchU + ObjectHold::ApiExitPadU();

        for (int ai = 0; ai < rosterN; ++ai) {
            RE::Actor* actor = roster[ai].actor;
            const char* skel = SkeletonOf(actor);
            if (!skel) continue;                                   // not driven — not covered
            Hit hits[2][kClsCount]{};
            ScanSays says;
            ScanActor(actor, hits, says);
            const TouchFam tfA = TouchFamOf(actor);
            const bool kidA = KidRules(actor);

            WordNow wn;
            if (g_wordOn && !kidA && ai < kMaxRoster) {
                auto* const you = RE::PlayerCharacter::GetSingleton();
                if (you && !PpbApi::IsExcludedActor(actor) && !PpbApi::IsExcludedActor(you)) {
                    WordShot& ws = g_wordNow[ai];
                    ws.id   = roster[ai].id;
                    ws.ms   = now;
                    ws.have = true;
                    WordShoot(actor, ws.s);
                    wn.on  = true;
                    wn.id  = ws.id;
                    wn.cur = &ws.s;
                    wn.why = WordWhyNot(actor, ws.id);
                    for (const WordShot& pv : g_wordPrev)
                        if (pv.have && pv.id == ws.id) { wn.prev = &pv; break; }
                    const std::uint64_t wTick = static_cast<std::uint64_t>(1000.f / (hz < 1.f ? 1.f : hz));
                    wn.prevAdjacent = wn.prev && now >= wn.prev->ms && now - wn.prev->ms <= wTick * 3 / 2 + 50;
                }
            }
            ChokeTick(actor, tfA, now);

            if (ai < kMaxRoster && !kidA) {
                g_live[ai]     = { roster[ai].id, says.live };
                g_mouthNow[ai] = { roster[ai].id, { says.stage[0][kClsGenital][3], says.stage[0][kClsHand][3], says.stage[1][kClsHand][3] } };
                std::uint32_t was = 0;
                for (const LiveSaid& l : liveWas)
                    if (l.id == roster[ai].id) was = l.bits;
                if (was != says.live && ObjectHold::ApiLogEnabled())
                    logger::info("API SURFACE {:08X} '{}': live now ={}{}{}{}{}{}{}{}{} [apiLiveSurface 1]", roster[ai].id, actor->GetName() ? actor->GetName() : "", says.live ? "" : " none (the static capsules)",
                                 says.live & PPBAPI::kLiveBreast ? " breasts" : "", says.live & PPBAPI::kLiveButt ? " butt" : "", says.live & PPBAPI::kLiveLips ? " lips" : "",
                                 says.live & PPBAPI::kLiveVaginal ? " vaginal" : "", says.live & PPBAPI::kLiveAnal ? " anal" : "", says.live & PPBAPI::kLiveShaft ? " shaft" : "",
                                 says.live & PPBAPI::kLiveTail ? " tail" : "", says.live & PPBAPI::kLiveEyes ? " eyes" : "");
            }
            const int shaftA = kidA ? 0 : PpbShlong::ShaftStateAny(roster[ai].id);
            int       armour = -1;

            for (int hand = 0; hand < 2; ++hand) {
                for (int cls = 0; cls < kClsCount; ++cls) {
                    const Hit& h = hits[hand][cls];
                    // find the existing contact for this identity
                    Contact* ex = nullptr;
                    for (Contact& ct : g_contacts)
                        if (ct.live && ct.actorId == roster[ai].id &&
                            ct.wand == hand && ct.cls == cls) { ex = &ct; break; }
                    const bool touching = h.found && h.dist <= (ex ? exitU : touchU);
                    if (!touching) continue;

                    if (kidA && (cls == kClsGenital || cls == kClsHead ||
                                 !KidTouchAllowed(tfA, h.slot, h.left, h.child, IsMaleActor(actor), GrabDiag::IsWerewolfActor(actor))))
                        continue;
                    Contact* ct = ex;
                    if (!ct) {                                     // ENTER
                        for (Contact& c : g_contacts) if (!c.live) { ct = &c; break; }
                        if (!ct) continue;                         // table full — drop newest
                        *ct = Contact{};
                        ct->live = true; ct->actorId = roster[ai].id;
                        ct->wand = (std::uint8_t)hand; ct->cls = (std::uint8_t)cls;
                        ct->startMs = now;
                    }
                    ct->seen = true;
                    ct->unseen = 0;

                    const bool maleT = IsMaleActor(actor);
                    const int  hSub  = SubOfFor(tfA, h.slot, h.left, h.child, maleT,
                                                GrabDiag::IsWerewolfActor(actor));

                    const std::uint8_t handKind = cls == kClsHand ? ClassifyHand(actor, hand, h) : static_cast<std::uint8_t>(0);
                    const auto tellOf = [&](int a_slot, bool a_left, int a_child) {
                        Told t = TellOf(tfA, a_slot, a_left, a_child, maleT, GrabDiag::IsBeastActorForNames(actor), GrabDiag::IsWerewolfActor(actor));
                        if (t.part == PPBAPI::kPartNipple || t.part == PPBAPI::kPartAreola) {
                            const bool may = cls == kClsHand    ? (h.viaBox == 0 || h.viaBox == 1) && (handKind == PPBAPI::kSourceFinger || handKind == PPBAPI::kSourceGrab)
                                           : cls == kClsGenital ? SrcPartOf(cls, h.viaBox, says.six) == PPBAPI::kSrcPartShaftTip
                                           : cls == kClsHead    ? h.viaBox == 2
                                           : cls == kClsObject  ? SmallEnough(g_hp[hand].object)
                                                                : true;
                            if (armour < 0) armour = PpbBreast::Softbody::ChestClassOf(actor);
                            if (!may || armour >= 2) t = AsBreast(t);
                        }
                        int eye = 0;
                        if (PartNowOn() && !kidA && cls == kClsHand && a_slot == 3 && (handKind == PPBAPI::kSourceFinger || handKind == PPBAPI::kSourceGrab) && EyeTouch::OnEye(roster[ai].id, hand, eye)) {
                            t       = Told{};
                            t.part  = PPBAPI::kPartEye;
                            t.side  = static_cast<std::uint8_t>(eye == 0 ? PPBAPI::kSideRight : PPBAPI::kSideLeft);
                            t.eye   = true;
                        }
                        return t;
                    };
                    const Told          hTold = kidA ? Told{} : tellOf(h.slot, h.left, h.child);
                    const std::uint32_t hPart = PartNowOn() ? hTold.Key() : 0u;

                    const int           hKind = OpeningKindOf(tfA, h.slot, h.left, h.child, hSub);
                    const int           hGrp  = DepthNamesOn() && !kidA && (hKind == 1 || hKind == 2) ? kVisitOpening + hKind : hSub;
                    if (hGrp != ct->candSub) {                 // NEW GROUP: restart the visit
                        ct->candSub = hGrp;

                        const std::uint64_t firstMs = ObjectHold::ApiRawGraceOn() ? static_cast<std::uint64_t>(1000.f / (hz < 1.f ? 1.f : hz)) : 0u;
                        ct->candSinceMs = now > firstMs ? now - firstMs : now;
                        ct->nParts = 0;
                        ct->lastMs = ct->candSinceMs;
                    } else if (hPart != ct->candPart)
                        ct->nParts = 0;
                    ct->candPart = hPart;
                    // per-capsule seconds inside this group — the winner is what gets reported,
                    // so a wandering touch names the capsule it actually spent its time on
                    // rather than whichever one happened to be nearest on the emitting tick.
                    {
                        const float dtS = ct->lastMs ? (float)(now - ct->lastMs) / 1000.f : 0.f;
                        ct->lastMs = now;
                        int pi = -1;
                        for (int k = 0; k < ct->nParts; ++k)
                            if (ct->parts[k].slot == h.slot && ct->parts[k].child == h.child &&
                                ct->parts[k].left == (h.left ? 1 : 0)) { pi = k; break; }
                        if (pi < 0 && ct->nParts < PartAccMax()) {
                            pi = ct->nParts++;
                            ct->parts[pi] = { h.slot, h.child, (std::uint8_t)(h.left ? 1 : 0), 0.f };
                        }
                        if (pi >= 0) ct->parts[pi].secs += dtS;
                    }
                    // the reported capsule = most seconds held in this group
                    int bi = -1; float bs = -1.f;
                    for (int k = 0; k < ct->nParts; ++k)
                        if (ct->parts[k].secs > bs) { bs = ct->parts[k].secs; bi = k; }
                    const int  rSlot  = bi >= 0 ? ct->parts[bi].slot  : h.slot;
                    const int  rChild = bi >= 0 ? ct->parts[bi].child : h.child;
                    const bool rLeft  = bi >= 0 ? ct->parts[bi].left != 0 : h.left;
                    // the GROUP has been held long enough — dwell class comes from the reported
                    // capsule, so the intimate ladder keeps its own (tighter) threshold
                    const bool qualified =
                        (float)(now - ct->candSinceMs) / 1000.f >= DwellSForFor(tfA, rSlot, rLeft, rChild);

                    PpbTouchContact& p = ct->pub;
                    p.actorFormId   = roster[ai].id;
                    p.toucherFormId = 0x14;
                    p.wand = (std::uint8_t)hand;
                    p.distU = h.dist;
                    p.durationS = (float)(now - ct->startMs) / 1000.f;
                    std::snprintf(p.skeleton, sizeof p.skeleton, "%s", skel);
                    const HandProbes& hp = g_hp[hand];
                    // keep-last-nonempty on the names — same release-tick race as the digest
                    if (cls == kClsWeapon) {
                        p.sourceKind = PPBAPI::kSourceWeapon;
                        if (hp.weapon.name[0])
                            std::snprintf(p.sourceName, sizeof p.sourceName, "%s", hp.weapon.name);
                    } else if (cls == kClsObject) {
                        p.sourceKind = PPBAPI::kSourceObject;
                        if (hp.object.name[0])
                            std::snprintf(p.sourceName, sizeof p.sourceName, "%s", hp.object.name);
                    } else if (cls == kClsGenital) {

                        p.sourceKind = PPBAPI::kSourceGenital;
                        const int gsp = SrcPartOf(cls, h.viaBox, says.six);
                        std::snprintf(p.sourceName, sizeof p.sourceName, "%s",
                                      gsp == PPBAPI::kSrcPartShaftTip ? "tip" : gsp == PPBAPI::kSrcPartScrotum ? "scrotum" : "shaft");
                    } else if (cls == kClsHead) {
                        // Same idiom: name the part of the HEAD that touched. "face" is the
                        // front end of the box — the half that makes a kiss a kiss — "head" is
                        // everything else (a forehead lean, the side of the skull, a headbutt).
                        p.sourceKind = PPBAPI::kSourceHead;
                        std::snprintf(p.sourceName, sizeof p.sourceName, "%s",
                                      h.viaBox == 2 ? "mouth" : h.viaBox == 1 ? "face" : "head");
                    } else {
                        p.sourceKind = handKind;
                        p.sourceName[0] = '\0';
                        g_hp[hand].lastViaBox = h.viaBox;      // apiLog hv= receipt
                    }
                    StampChoke(p);
                    const int srcPart = SrcPartOf(cls, h.viaBox, says.six);

                    const int wRi = static_cast<int>(ct - g_contacts);
                    TW::What  wWhat{};
                    if (!ex) {
                        g_wordRaw[wRi]     = TW::Touch{};
                        g_wordRawByte[wRi] = 0;
                        if (wn.on) TW::Begin(g_wordRaw[wRi], WordZero(wn, cls, hand, now, g_wordRawZero[wRi]));
                    }
                    if (wn.on) {
                        wWhat = TW::WhatOf(h.slot, h.left, hTold.side, AreaByteOf(tfA, h.slot, h.left, h.child), hSub, hTold.part, g_wordP.eye);
                        WordFold(g_wordRaw[wRi], g_wordRawZero[wRi], wn, wWhat, p.sourceKind, now, hand, ct->startMs);
                        g_wordRawByte[wRi] = static_cast<std::uint8_t>(TW::WordOf(g_wordRaw[wRi], g_wordP, static_cast<double>(now) / 1000.0));
                    } else
                        g_wordRawByte[wRi] = 0;

                    const auto stampNow = [&]() {
                        const int k = p.orificeKind == hKind ? hKind : 0;
                        if (kidA) StampNow(p, 0, 0, 0, 0);
                        else      StampNow(p, k ? says.stage[hand][cls][k] : 0, k ? says.pct[hand][cls][k] : 0, shaftA, srcPart);
                    };
                    if (qualified) {
                        // the WHERE fields carry the MOST-TOUCHED capsule of this group
                        p.slot = rSlot; p.child = rChild;
                        p.leftTwin = rLeft ? 1 : 0;
                        const bool wwT = GrabDiag::IsWerewolfActor(actor);
                        BodyPartNameFor(tfA, rSlot, rLeft, rChild, p.bodyPart, sizeof p.bodyPart,
                                        maleT, GrabDiag::IsBeastActorForNames(actor), wwT);
                        StampClassFor(p, tfA, rSlot, rLeft, rChild, -1, maleT, wwT);
                        StampWeapon(p, hand, EngineHitFor(roster[ai].id, hand));
                        StampGenLevel(p, actor);
                        StampExtras(p, tfA, rSlot, rLeft, rChild, actor);
                        if (kidA) StampKid(p);
                        else {
                            const bool same = rSlot == h.slot && rChild == h.child && rLeft == h.left;
                            const Told rTold = same ? hTold : tellOf(rSlot, rLeft, rChild);
                            StampParts(p, rTold);
                            if (const char* const tn = ToldName(rTold); tn[0]) std::snprintf(p.bodyPart, sizeof p.bodyPart, "%s", tn);
                            stampNow();
                            MouthByStage(p, says.mouthOk && (cls == kClsHand || cls == kClsGenital), nullptr);
                        }
                        StampWord(p, kidA ? static_cast<std::uint8_t>(0) : g_wordRawByte[wRi]);
                        if (!ct->emitted) { ct->emitted = true; Emit(p, PPBAPI::kPhaseStart, true); }
                        else              Emit(p, PPBAPI::kPhaseContinue, true);
                    } else if (ct->emitted) {
                        // still touching, sliding over an unqualified part: keep the stream
                        // alive with the LAST QUALIFIED part in the WHERE fields
                        if (kidA) StampKid(p);
                        else {
                            stampNow();
                            const int pp = p._reserved[PPBAPI::kTailPart];
                            if ((pp == PPBAPI::kPartNipple || pp == PPBAPI::kPartAreola) && !SourceMaySay(p.sourceKind, srcPart)) {
                                Told w;
                                w.part = static_cast<std::uint8_t>(pp);
                                w.side = p._reserved[PPBAPI::kTailSide];
                                w      = AsBreast(w);
                                StampParts(p, w);
                                if (const char* const tn = ToldName(w); tn[0]) std::snprintf(p.bodyPart, sizeof p.bodyPart, "%s", tn);
                            }
                        }
                        if (!kidA) MouthByStage(p, says.mouthOk && (cls == kClsHand || cls == kClsGenital), nullptr);
                        StampWord(p, kidA ? static_cast<std::uint8_t>(0) : g_wordRawByte[wRi]);
                        Emit(p, PPBAPI::kPhaseContinue, true);
                    }
                    SayChange(*ct);

                    // ── DIGEST: accumulate into the (actor, wand, region) contact ──────
                    {
                        // ★ 2026-08-01 (user spec): a contact's DURATION is timed per CAPSULE
                        // GROUP (sub-region), not per capsule and not per coarse region. So a
                        // finger wandering cheek->chin->nose stays ONE contact (all "Face
                        // surface"), while sliding from the cheek INTO the mouth correctly starts
                        // a new one — the groups differ, and so does the meaning.
                        // Identity is (actor, wand, GROUP). Because the wand is part of it, two
                        // hands on the same group are two independent contacts that qualify and
                        // emit in the SAME TICK — both hands reported together, per-hand detail
                        // preserved, exactly as asked.
                        const int reg = RegionOfFor(tfA, h.slot, h.left, h.child);
                        const int sub = hGrp;
                        const std::uint8_t lane =
                            (p.sourceKind == PPBAPI::kSourceGenital ||
                             p.sourceKind == PPBAPI::kSourceHead) ? p.sourceKind : 0;
                        DigestContact* dc = nullptr;
                        bool           dcBorn = false;
                        for (DigestContact& d : g_digest)
                            if (d.live && d.actorId == roster[ai].id && d.wand == hand &&
                                d.sub == sub && d.srcLane == lane) { dc = &d; break; }
                        if (!dc) {
                            for (DigestContact& d : g_digest) if (!d.live) { dc = &d; break; }
                            if (dc) {
                                *dc = DigestContact{};
                                dcBorn = true;
                                dc->live = true; dc->actorId = roster[ai].id;
                                dc->wand = (std::uint8_t)hand; dc->region = reg; dc->sub = sub;
                                dc->srcLane = lane;
                                dc->startMs = now;
                            }
                        }
                        if (dc) {
                            dc->seen = true;
                            const float dt = 1.f / (hz < 1.f ? 1.f : hz);   // one tick of time
                            dc->inRegionS += dt;
                            if (h.dist < dc->deepestU) dc->deepestU = h.dist;
                            // per-part accumulation — the longest-held part is the report
                            int pi = -1;
                            for (int k = 0; k < dc->nParts; ++k)
                                if (dc->parts[k].slot == h.slot && dc->parts[k].child == h.child &&
                                    dc->parts[k].left == (h.left ? 1 : 0) &&
                                    (!PartNowOn() || dc->parts[k].told.Key() == hTold.Key())) { pi = k; break; }
                            if (pi < 0 && dc->nParts < PartAccMax()) {
                                pi = dc->nParts++;
                                dc->parts[pi] = { h.slot, h.child, (std::uint8_t)(h.left ? 1 : 0), 0.f, hTold };
                            }
                            if (pi >= 0) { dc->parts[pi].secs += dt; dc->parts[pi].told = hTold; }

                            if (!kidA && hKind) {
                                dc->stage = (std::max)(dc->stage, says.stage[hand][cls][hKind]);
                                dc->pct   = (std::max)(dc->pct, says.pct[hand][cls][hKind]);
                            }
                            if (!kidA && says.mouthOk && (cls == kClsHand || cls == kClsGenital)) dc->mouthOk = true;
                            if (!kidA) dc->srcPartSecs[srcPart] += dt;
                            {
                                const int wDi = static_cast<int>(dc - g_digest);
                                if (dcBorn) {
                                    g_wordDig[wDi]     = TW::Touch{};
                                    g_wordDigByte[wDi] = 0;
                                    if (wn.on) {

                                        TW::Shot  fresh;
                                        const int freshKind = WordZero(wn, cls, hand, now, fresh);
                                        TW::BornZero(g_wordDig[wDi], g_wordDigZero[wDi], ex != nullptr, g_wordRaw[wRi], g_wordRawZero[wRi], freshKind, fresh, g_wordP.runCarry);
                                    }
                                }
                                if (wn.on) {
                                    WordFold(g_wordDig[wDi], g_wordDigZero[wDi], wn, wWhat, p.sourceKind, now, hand, dc->startMs);
                                    g_wordDigByte[wDi] = static_cast<std::uint8_t>(TW::WordOf(g_wordDig[wDi], g_wordP, static_cast<double>(now) / 1000.0));
                                } else
                                    g_wordDigByte[wDi] = 0;
                            }
                            // per-source accumulation — the longest-held pose is the report,
                            // so finger->fist mid-touch does NOT restart or flip-flop
                            const std::uint8_t sk = p.sourceKind;
                            if (sk < PPBAPI::kSourceCount) dc->srcSecs[sk] += dt;
                            // the sub-part name for the two nameless-at-emit kinds:
                            // GENITAL "shaft"/"tip" and HEAD "face"/"head". Both are resolved
                            // during the scan and would otherwise be lost by the digest fold.
                            if ((sk == PPBAPI::kSourceGenital || sk == PPBAPI::kSourceHead) &&
                                p.sourceName[0])
                                std::snprintf(dc->genPart, sizeof dc->genPart, "%s", p.sourceName);
                        }
                    }
                }
            }
        }

        for (int i = 0; i < kMaxRoster; ++i) {
            g_wordPrev[i] = g_wordNow[i];
            g_wordWatch[i].store(g_wordNow[i].have ? g_wordNow[i].id : 0u, std::memory_order_relaxed);
        }
        g_wordWatchAny = true;

        for (ChokeSlot& cs : g_choke) {
            if (!cs.actorId) continue;
            if (cs.seen) { cs.seen = false; continue; }
            for (int hand = 0; hand < 2; ++hand) {
                if (!cs.st[hand].on) { ChokeOrderClose(cs, hand, now, "gone", false, 0.f); continue; }
                const float heldS = static_cast<float>(now - cs.st[hand].onMs) / 1000.f;
                logger::info("API CHOKE END {:08X} {} held={:.2f}s why=gone (not scanned this tick) -> PPB_ChokeEnd", cs.actorId, hand ? "L" : "R", heldS);
                SendChoke(cs.actorId, nullptr, hand, false, ChokeRule::kEndGone, heldS);
                ChokeNotify(false);
                const bool never = ChokeOrderClose(cs, hand, now, "gone", true, heldS);
                if (ChokeHudOn()) {
                    if (never) ChokeHud("Choke OFF. Strict rule never started it");
                    else       ChokeHudEnd(ChokeRule::kEndGone, heldS);
                }
            }
            cs = ChokeSlot{};
        }

        // ── DIGEST emit + sweep ─────────────────────────────────────────────────────
        for (DigestContact& dc : g_digest) {
            if (!dc.live) continue;
            // resolve the report: longest-held part, longest-held source
            int bi = -1; float bs = -1.f;

            std::uint32_t bestKey = 0;
            const bool    byPart  = PartNowOn();
            if (byPart) {
                float bestS = -1.f;
                for (int k = 0; k < dc.nParts; ++k) {
                    float s = 0.f;
                    for (int j = 0; j < dc.nParts; ++j)
                        if (dc.parts[j].told.Key() == dc.parts[k].told.Key()) s += dc.parts[j].secs;
                    if (s > bestS) { bestS = s; bestKey = dc.parts[k].told.Key(); }
                }
            }
            for (int k = 0; k < dc.nParts; ++k)
                if (dc.parts[k].secs > bs && (!byPart || dc.parts[k].told.Key() == bestKey)) { bs = dc.parts[k].secs; bi = k; }
            // ⚠ seed from what the contact ALREADY carries, not from a fixed kind: with a
            // strictly-greater test an all-zero table used to resolve to index 0 and publish
            // FINGER for a source that had never accumulated a single tick.
            int bk = dc.pub.sourceKind; float bks = 0.f;
            for (int k = 0; k < PPBAPI::kSourceCount; ++k)
                if (dc.srcSecs[k] > bks) { bks = dc.srcSecs[k]; bk = k; }
            PpbTouchContact& p = dc.pub;
            p.actorFormId = dc.actorId; p.toucherFormId = 0x14;
            p.wand = dc.wand;
            p.sourceKind = (std::uint8_t)bk;
            StampChoke(p);
            p.durationS = (float)(now - dc.startMs) / 1000.f;
            // skeleton: resolved from the actor — this sweep runs OUTSIDE the roster
            // loop, so the per-actor `skel` string is not in scope here.
            if (auto* da = RE::TESForm::LookupByID<RE::Actor>(dc.actorId))
                if (const char* sk2 = SkeletonOf(da))
                    std::snprintf(p.skeleton, sizeof p.skeleton, "%s", sk2);
            p.distU = dc.deepestU;              // digest reports how FAR it got, not this frame
            // carry the live source name for WEAPON/OBJECT reports.
            // KEEP-LAST-NONEMPTY (2026-07-31, re-test log): the name is read LIVE, and on the
            // release/handoff tick it is already cleared — so the End event, the one carrying
            // the final duration, printed "OBJECT:" with no name (3 instances, e.g.
            // "R|OBJECT:|Intimate(vaginal opening L) dur=4.06s"). p persists in dc.pub, so an
            // empty live name keeps the last real one instead of overwriting it.
            if (bk == PPBAPI::kSourceWeapon) {
                const char* nm = g_hp[dc.wand & 1].weapon.name;
                if (nm[0]) std::snprintf(p.sourceName, sizeof p.sourceName, "%s", nm);
            } else if (bk == PPBAPI::kSourceObject) {
                const char* nm = g_hp[dc.wand & 1].object.name;
                if (nm[0]) std::snprintf(p.sourceName, sizeof p.sourceName, "%s", nm);
            } else if (bk == PPBAPI::kSourceGenital || bk == PPBAPI::kSourceHead) {
                // no live name to re-read for these kinds — carried in the digest as it folded.
                // ⛔ 2026-09-12: HEAD was folded into genPart (above, :2106) and then WIPED here by
                // the else branch, so digest events, callbacks and Papyrus GetContactSource never
                // said "face" / "head" / "mouth" — the one word that tells a consumer it was a kiss.
                if (dc.genPart[0])
                    std::snprintf(p.sourceName, sizeof p.sourceName, "%s", dc.genPart);
            } else p.sourceName[0] = '\0';
            if (bi >= 0) {
                p.slot = dc.parts[bi].slot; p.child = dc.parts[bi].child;
                p.leftTwin = dc.parts[bi].left;
                char part[48];

                const TouchFam tfD = TouchFamOf(RE::TESForm::LookupByID<RE::Actor>(dc.actorId));

                const bool dcResolves = RE::TESForm::LookupByID<RE::Actor>(dc.actorId) != nullptr;
                if (dcResolves) {
                    auto* dcA = RE::TESForm::LookupByID<RE::Actor>(dc.actorId);
                    BodyPartNameFor(tfD, p.slot, p.leftTwin != 0, p.child, part, sizeof part,
                                    IsMaleActor(dcA), GrabDiag::IsBeastActorForNames(dcA),
                                    GrabDiag::IsWerewolfActor(dcA));
                    std::snprintf(p.bodyPart, sizeof p.bodyPart, "%s(%s)",
                                  RegionLabel(dc.region), part);
                }
                // the digest's REGION is the contact's identity, not the part's — a wandering
                // touch keeps one region while the reported part moves inside it.
                if (dcResolves)
                    StampClassFor(p, tfD, p.slot, p.leftTwin != 0, p.child, dc.region,
                                  IsMaleActor(RE::TESForm::LookupByID<RE::Actor>(dc.actorId)),
                                  GrabDiag::IsWerewolfActor(RE::TESForm::LookupByID<RE::Actor>(dc.actorId)));
                StampWeapon(p, dc.wand, EngineHitFor(dc.actorId, dc.wand));
                StampGenLevel(p, RE::TESForm::LookupByID<RE::Actor>(dc.actorId));
                if (dcResolves)
                    StampExtras(p, tfD, p.slot, p.leftTwin != 0, p.child,
                                RE::TESForm::LookupByID<RE::Actor>(dc.actorId));

                if (dcResolves) {
                    if (p._reserved[PPBAPI::kTailChild]) StampKid(p);
                    else {

                        const int s0 = bk <= PPBAPI::kSourceGrab ? PPBAPI::kSrcPartIndex : bk == PPBAPI::kSourceGenital ? PPBAPI::kSrcPartShaftTip : bk == PPBAPI::kSourceHead ? PPBAPI::kSrcPartMouth : 1;
                        const int s1 = bk <= PPBAPI::kSourceGrab ? PPBAPI::kSrcPartPalm : bk == PPBAPI::kSourceGenital ? PPBAPI::kSrcPartScrotum : bk == PPBAPI::kSourceHead ? PPBAPI::kSrcPartHead : 0;
                        int       sp = 0;
                        for (int k = s0; k <= s1; ++k)
                            if (dc.srcPartSecs[k] > (sp ? dc.srcPartSecs[sp] : 0.f)) sp = k;
                        const Told bt = SourceMaySay(bk, sp) ? dc.parts[bi].told : AsBreast(dc.parts[bi].told);
                        StampParts(p, bt);
                        if (const char* const tn = ToldName(bt); tn[0]) std::snprintf(p.bodyPart, sizeof p.bodyPart, "%s(%s)", RegionLabel(dc.region), tn);
                        StampNow(p, dc.stage, dc.pct, PpbShlong::ShaftStateAny(dc.actorId), sp);
                        MouthByStage(p, dc.mouthOk && (bk <= PPBAPI::kSourceGrab || bk == PPBAPI::kSourceGenital), RegionLabel(dc.region));
                    }
                } else if (NoYou()) StampKid(p);
            }
            if (!dc.seen && dc.unseen + 1 >= 2 && dc.emitted)
                WordAtEnd(g_wordDig[&dc - g_digest], dc.actorId, dc.wand, dc.startMs, g_wordDigByte[&dc - g_digest]);
            StampWord(p, g_wordDigByte[&dc - g_digest]);
            const bool qual = dc.inRegionS >= DwellSForRegion(dc.region);
            if (dc.seen) {
                dc.unseen = 0;
                if (qual) {
                    if (!dc.emitted) { dc.emitted = true; Emit(p, PPBAPI::kPhaseStart, false); }
                    else              Emit(p, PPBAPI::kPhaseContinue, false);
                }
            } else if (++dc.unseen >= 2) {
                // ── EXIT GRACE (2026-07-31, measured in the re-test log): only ONE region can
                // be the winner each tick, so a hand straddling a region boundary (the crotch
                // touches Pelvis/Intimate/Leg/Waist capsules within a radius smaller than a
                // fingertip) flip-flops the winner and — at one-tick dwell — emitted an
                // End/Start ping-pong at 4 Hz (20+ events in 9 s, 14:54:15-24). Two consecutive
                // unseen ticks (~0.5 s) must pass before a region visit ENDS; a one-tick flip
                // now just re-seens the surviving contact. Cost: a genuine exit reports ~0.5 s
                // late and its End duration includes the grace. VRTE's report 16 §3.2(b)
                // predicted exactly this from the code; the log confirmed it.
                if (dc.emitted) {
                    WordEndLine("digest", p, g_wordDig[&dc - g_digest]);
                    Emit(p, PPBAPI::kPhaseEnd, false);
                }
                dc.live = false;
            }
            dc.seen = false;
        }

        // sweep: contacts not refreshed this tick have ended (source left, actor left
        // range/roster, or actor stopped being driven)
        for (Contact& ct : g_contacts) {
            if (!ct.live || ct.seen) continue;
            if (ObjectHold::ApiRawGraceOn() && ++ct.unseen < 2) continue;
            ct.pub.durationS = (float)(now - ct.startMs) / 1000.f;
            StampChoke(ct.pub);

            if (auto* const ea = RE::TESForm::LookupByID<RE::Actor>(ct.actorId); NoYou() || (ea && NotAdult(ea))) StampKid(ct.pub);
            if (ct.emitted) WordAtEnd(g_wordRaw[&ct - g_contacts], ct.actorId, ct.wand, ct.startMs, g_wordRawByte[&ct - g_contacts]);
            StampWord(ct.pub, g_wordRawByte[&ct - g_contacts]);
            if (ct.emitted) {
                WordEndLine("raw", ct.pub, g_wordRaw[&ct - g_contacts]);
                Emit(ct.pub, PPBAPI::kPhaseEnd, true);   // dwell filter: silent contacts
            }
            ct.live = false;                                   // end silently too
        }

        FluidTick(now);
        PublishSnapshot();
    }

    // ── MOUTH GATE bridge (2026-07-31) ──────────────────────────────────────────────────
    // Re-emits the gate's three stages as mod events so a consumer gets the SAME verdict the
    // gate acts on, instead of inferring it from whichever capsule won the nearest race.
    //   "PPB_MouthLips"   numArg = 1 at the lips, 0 on leaving
    //   "PPB_MouthEnter"  numArg = 1 entered, 0 exited
    //   "PPB_MouthThroat" numArg = 1 reached, 0 left
    // sender = the NPC. strArg = "WAND|STAGE" (WAND = L/R, STAGE = LIPS/ENTER/THROAT).
    // Edge-triggered: exactly one event per transition, so there is no dwell and no spam.
    // ── PROBE EXPORT (2026-08-19) — see PpbApi.h. Straight copy of what CollectProbes built
    // this tick; no filtering, so the consumer sees exactly what the contact engine sees.
    // Internal twin of the interface's GetContacts — same digest snapshot, no round trip.
    // The gesture layer (DeviceGesture.cpp) is inside PPB now and reads it directly.
    int CopyContacts(PPBAPI::PpbTouchContact* out, int max)
    {
        if (!out || max < 1) return 0;
        const Snapshot& s = g_snap[g_snapActive.load(std::memory_order_acquire)];
        const int n = s.n < max ? s.n : max;
        std::memcpy(out, s.c, sizeof(PpbTouchContact) * (size_t)n);
        return n;
    }

    int EngineTouchList(EngineTouch* out, int max)
    {
        if (!out || max < 1) return 0;
        int n = 0;
        for (const auto& r : g_engTouch)
            if (r.live && n < max) out[n++] = r.t;
        return n;
    }

    int CopyProbes(ProbeView* out, int max)
    {
        if (!out || max <= 0) return 0;
        int n = 0;
        for (int hand = 0; hand < 2; ++hand) {
            const HandProbes& hp = g_hp[hand];

            const Probe* all[6] = { &hp.boxes[0], &hp.boxes[1], &hp.boxes[2], &hp.boxes[3],
                                    &hp.weapon, &hp.object };
            const int   cls[6]  = { kClsHand, kClsHand, kClsHand, kClsHand,
                                    kClsWeapon, kClsObject };

            const bool boxAway   = HandBox::HandAway(hand);
            const bool higgsAway = HandBox::HiggsAway(hand) || HandBox::HandLost(hand);
            for (int i = 0; i < 6 && n < max; ++i) {
                const Probe* pr = all[i];
                if (!pr->live) continue;
                if (i < 4 ? boxAway : higgsAway) continue;
                ProbeView& v = out[n++];
                v.p[0] = pr->p[0]; v.p[1] = pr->p[1]; v.p[2] = pr->p[2];
                v.q[0] = pr->q[0]; v.q[1] = pr->q[1]; v.q[2] = pr->q[2];
                v.pad  = pr->pad;
                v.seg  = pr->seg ? 1 : 0;
                v.cls  = cls[i];
                v.wand = hand;
                v.grabActorId = hp.grabActorId;   // per-TARGET grab mute — applied by the consumer
                v.mouthOk = (i < 4 || pr->mgAccept) ? 1 : 0;
                v.sizeAvgU = (i == 5) ? pr->mgAvgU : -1.f;

                if (i == 5 && hp.hullCut.ok && HeldHullLineOn()) {
                    for (int k = 0; k < 3; ++k) { v.p[k] = hp.hullCut.p[k]; v.q[k] = hp.hullCut.q[k]; }
                    v.pad = hp.hullCut.r;
                    v.seg = 1;
                }
            }
        }
        // ── PLAYER GENITAL WAND (2026-08-23) ────────────────────────────────────────────────
        // The wand is a real Havok body and has been since it shipped — it pushes loose objects
        // through the ordinary narrowphase. But the ORIFICE drive is not a Havok-contact
        // consumer: it runs a geometric penetration gate over THIS list, so a source missing
        // here is invisible to it no matter how hard it is physically pushing. The wand was
        // file-local to HandBox, so the one thing a shaft most obviously ought to do, it could
        // not. It is a segment probe of exactly the same shape as the weapon blade — endpoints
        // plus a radius in `pad`, which the gate already uses as the intruder radius — so no new
        // consumer logic is needed anywhere.
        // APPENDED LAST on purpose: a caller passing the old max of 12 fills with hand probes
        // and simply drops the wand, which is the correct degradation, never a truncated hand.
        {
            float wa[2][3], wb[2][3], wr = 0.f;
            const int nw = HandBox::WandProbeSegments(wa, wb, &wr);
            for (int i = 0; i < nw && n < max; ++i) {
                ProbeView& v = out[n++];
                v.p[0] = wa[i][0]; v.p[1] = wa[i][1]; v.p[2] = wa[i][2];
                v.q[0] = wb[i][0]; v.q[1] = wb[i][1]; v.q[2] = wb[i][2];
                v.pad  = wr;                  // the shaft's own radius — a 1.3u intruder, not a fingertip
                v.seg  = 1;
                v.cls  = kClsGenital;
                v.wand = 0;                   // not a hand: no consumer reads .wand for this class
                v.grabActorId = 0;            // a shaft is never the thing HIGGS is holding
                v.mouthOk = 1;
                v.sizeAvgU = -1.f;
            }
        }
        // ── PLAYER HEAD BOX (2026-09-03) — same reasoning, appended after the wand ───────────
        // One segment, back-of-skull -> face, with the box's inscribed radius in `pad`. Appended
        // LAST so an older caller's smaller buffer degrades by dropping the head, never by
        // truncating a hand.
        {
            float ha[3], hb[3], hr = 0.f;
            if (n < max && HandBox::HeadProbeSegment(ha, hb, &hr)) {
                ProbeView& v = out[n++];
                v.p[0] = ha[0]; v.p[1] = ha[1]; v.p[2] = ha[2];
                v.q[0] = hb[0]; v.q[1] = hb[1]; v.q[2] = hb[2];
                v.pad  = hr;
                v.seg  = 1;
                v.cls  = kClsHead;
                v.wand = 0;                   // not a hand
                v.grabActorId = 0;            // a head is never the thing HIGGS is holding
                v.mouthOk = 1;
                v.sizeAvgU = -1.f;
            }
        }
        // ── THE MOUTH (2026-09-06) — appended after the head, same class, same reasoning ──────────
        {
            float ma[3], mb[3], mr = 0.f;
            if (n < max && HandBox::MouthProbeSegment(ma, mb, &mr)) {
                ProbeView& v = out[n++];
                v.p[0] = ma[0]; v.p[1] = ma[1]; v.p[2] = ma[2];
                v.q[0] = mb[0]; v.q[1] = mb[1]; v.q[2] = mb[2];
                v.pad  = mr;
                v.seg  = 1;
                v.cls  = kClsHead;
                v.wand = 0;
                v.grabActorId = 0;
                v.mouthOk = 1;
                v.sizeAvgU = -1.f;
            }
        }
        return n;
    }

    // ── v28 RELEASE REACH (2026-09-10) — see PpbApi.h ──────────────────────────────────────────────
    // A MIRROR of ScanActor's OBJECT branch: interior capsules (head C9/C10/C11, COM C22+) use the raw
    // distance; everything else subtracts the object's pad and the breast capsule pad. If that branch's
    // formula ever changes, change this with it - DeviceGesture's release decision is only honest while
    // the two agree.
    bool HeldObjectGapU(RE::Actor* actor, int hand, int slot, bool left, int child,
                        float* gapOut, float* rawOut, int* kindOut)
    {
        if (!actor || hand < 0 || hand > 1) return false;
        const HandProbes& hp = g_hp[hand];
        if (!hp.object.live) return false;
        float a[3], b[3], r = 0.f;
        if (!GrabDiag::ReadCapsuleWorldUSide(actor, slot, left, child, a, b, &r)) {

            const TouchFam tfp = TouchFamOf(actor);
            NearProbes np;
            np.her = actor;
            np.Add(hand, 6);
            TouchSurface::Near nr;
            nr.n = 1; nr.gap = &NearGap; nr.ctx = &np;
            if (!tfp.nf || !TouchSurface::ReadAddressU(actor, tfp.nf, slot, left, child, &nr, a, b, &r)) return false;
        }

        const TouchFam tf = TouchFamOf(actor);
        if (tf.nf || tf.unknown)
            return HeldObjectGapNewU(actor, tf, hp, slot, left, child, a, b, r, gapOut, rawOut, kindOut);

        const CDesc::ChildDesc* fx = LegacyFix(tf, slot, left, child);
        const bool interior = fx ? (fx->flags & CDesc::kInterior) != 0
                            : (!GrabDiag::IsWerewolfActor(actor) && slot == 3 && (child == 9 || child == 10 || child == 11)) ||
                              (slot == 11 && child >= 22);
        float capPad = 0.f;
        if (slot == 6 && (child == 11 || child == 12 || (child >= 19 && child <= 24)) && !IsMaleActor(actor) &&
            !KidRules(actor)) {
            const float brPadBase = ObjectHold::ApiBreastPadU();
            if (brPadBase > 0.f)
                capPad = brPadBase + ObjectHold::ApiBreastPadSlope() *
                                     (std::max)(0.f, GrabDiag::BreastCupOf(actor->GetFormID()) - 10.40f);
            if (capPad < 0.f) capPad = 0.f;           // the scan applies it only when brPad > 0
        }
        const float dRaw = (hp.object.box
                            ? ObjBoxOrHullU(hp, a, b, actor)
                            : hp.object.seg
                            ? SegSegDistU(a, b, hp.object.p, hp.object.q)
                            : SegPointDistU(a, b, hp.object.p)) - r;
        if (gapOut)  *gapOut  = interior ? dRaw : dRaw - hp.object.pad - capPad;
        if (rawOut)  *rawOut  = dRaw;
        if (kindOut) *kindOut = hp.object.box ? 2 : (hp.object.seg ? 1 : 0);
        return true;
    }

    void EmitMouthStage(RE::Actor* actor, int stage, bool entered, int hand, float distU)
    {

        if (actor && KidRules(actor)) return;
        if (actor) Orifice::NoteMouthStage(actor->GetFormID(), stage, entered);
        if (!actor || !ObjectHold::ApiEventsEnabled()) return;
        static const char* kName[3]  = { "PPB_MouthLips", "PPB_MouthEnter", "PPB_MouthThroat" };
        static const char* kStage[3] = { "LIPS", "ENTER", "THROAT" };
        if (stage < 0 || stage > 2) return;
        char packed[32];
        // ★ 2026-09-12: hand == 2 is the PLAYER'S MOUTH (a kiss; LIPS only by construction). The
        // WAND token keeps its L/R contract and a third field is APPENDED rather than inventing an
        // 'H' token that an L/R parser would misread: "R|LIPS|HEAD".
        if (hand == 2) std::snprintf(packed, sizeof packed, "R|%s|HEAD", kStage[stage]);
        else           std::snprintf(packed, sizeof packed, "%s|%s", hand == 1 ? "L" : "R", kStage[stage]);
        SKSE::ModCallbackEvent ev{ kName[stage], packed, entered ? 1.f : 0.f, actor };
        SKSE::GetModCallbackEventSource()->SendEvent(&ev);
        if (ObjectHold::ApiLogEnabled())
            logger::info("API MOUTH {:08X} {} {} hand={} d={:.2f}u", actor->GetFormID(),
                         kStage[stage], entered ? "ON" : "OFF",
                         hand == 2 ? "HEAD" : (hand == 1 ? "L" : "R"), distU);
    }

    void ClearOnLoad()
    {
        for (auto& L : g_engLatch) L.live = false;   // FormIDs recycle across saves
        g_engN = 0;
        for (Contact& ct : g_contacts) ct.live = false;
        for (DigestContact& dc : g_digest) dc.live = false;
        for (auto& r : g_engTouch) r.live = false;   // 2026-09-07: body pointers + FormIDs recycle across loads
        g_bodyResN = 0;
        g_bodyMissN = 0;
        g_rosterN = 0;
        for (ChokeSlot& cs : g_choke) cs = ChokeSlot{};
        for (LiveSaid& l : g_live) l = LiveSaid{};
        for (MouthNow& m : g_mouthNow) m = MouthNow{};
        for (Took& t : g_took) t = Took{};
        for (auto& s : g_osSaid) s = MouthGateRule::Said{};
        for (FluidSlot& f : g_fluid) f = FluidSlot{};
        for (WordShot& w : g_wordPrev) w = WordShot{};
        for (WordShot& w : g_wordNow) w = WordShot{};
        for (WordEng& e : g_wordEng) e = WordEng{};
        for (TW::Touch& t : g_wordRaw) t = TW::Touch{};
        for (TW::Touch& t : g_wordDig) t = TW::Touch{};
        std::memset(g_wordRawByte, 0, sizeof g_wordRawByte);
        std::memset(g_wordDigByte, 0, sizeof g_wordDigByte);
        g_wordWatchAny = true;
        WordWatchClear();
        PublishSnapshot();
    }

    // ── the native interface object ─────────────────────────────────────────
    class TouchInterfaceImpl : public PPBAPI::IPpbTouchInterface1 {
    public:

        unsigned int GetBuildNumber() override { return PPBAPI::kBuildStrokes; }
        bool IsDriven(unsigned int id) override {
            auto* a = RE::TESForm::LookupByID<RE::Actor>(id);
            return a && SkeletonOf(a) != nullptr;
        }
        int GetSkeleton(unsigned int id, char* out, int cap) override {
            if (!out || cap < 1) return 0;
            out[0] = '\0';
            auto* a = RE::TESForm::LookupByID<RE::Actor>(id);
            const char* s = a ? SkeletonOf(a) : nullptr;
            if (!s) return 0;
            std::snprintf(out, (size_t)cap, "%s", s);
            return (int)std::strlen(out);
        }
        int GetContacts(PpbTouchContact* out, int max) override {
            if (!out || max < 1) return 0;
            const Snapshot& s = g_snap[g_snapActive.load(std::memory_order_acquire)];
            const int n = s.n < max ? s.n : max;
            for (int i = 0; i < n; ++i) out[i] = ForOutside(s.c[i]);
            return AddFluid(out, n, max, true);
        }
        bool ReadCapsule(unsigned int id, int slot, bool left, int child,
                         float a[3], float b[3], float* r) override {
            auto* ac = RE::TESForm::LookupByID<RE::Actor>(id);
            if (!ac) return false;
            if (GrabDiag::ReadCapsuleWorldUSide(ac, slot, left, child, a, b, r)) return true;

            const TouchFam tf = TouchFamOf(ac);
            if (!tf.nf) return false;
            if (slot == PPBAPI::kSlotGen && child >= 0 && child < CDesc::kGenPartChildBase)
                return NpcFinger::GarmentChordU(id, 2, child, a, b, r);
            return TouchSurface::ReadAddressU(ac, tf.nf, slot, left, child, nullptr, a, b, r);
        }
        const char* CapsuleName(int slot, int child) override {
            return RefName(slot, child);
        }
        int ChildCount(unsigned int id, int slot) override {
            auto* ac = RE::TESForm::LookupByID<RE::Actor>(id);
            if (!ac) return -1;
            const int n = GrabDiag::SlotLiveChildren(ac, slot);

            if (n <= 0 && slot != PPBAPI::kSlotGen && slot != PPBAPI::kSlotTail) return n;
            const TouchFam tf = TouchFamOf(ac);
            if (!tf.nf) return n;
            const int pe = CDesc::PartAddressEnd(tf.nf, slot);
            return pe > n ? pe : n;
        }
        bool AddTouchCallback(PPBAPI::PpbTouchCallback cb) override {
            if (!cb || g_cbN >= kMaxCallbacks) return false;
            g_cbs[g_cbN++] = cb;
            return true;
        }
        int GetRawContacts(PpbTouchContact* out, int max) override {
            if (!out || max < 1) return 0;
            const Snapshot& s = g_snapRaw[g_snapRawActive.load(std::memory_order_acquire)];
            const int n = s.n < max ? s.n : max;
            for (int i = 0; i < n; ++i) out[i] = ForOutside(s.c[i]);
            return AddFluid(out, n, max, false);
        }
        int RegionOf(int slot, int child) override { return RefRegion(slot, child); }
        const char* RegionName(int region) override { return RegionLabel(region); }

        int SubRegionOf(int slot, int child) override { return RefSub(slot, child); }
        const char* SubRegionName(int sub) override { return SubRegionLabel(sub); }
        int SubRegionDepth(int sub) override { return SubRegionDepthOf(sub); }
        const char* WeaponClassName(int c) override { return WeaponClassLabel(c); }
        int WeaponEdgeOf(int c) override { return WeaponEdgeOfClass(c); }

        const char* CapsuleNameOf(unsigned int id, int slot, bool left, int child) override {
            return ActorCapsuleName(id, slot, left, child);
        }
        int SubRegionOfActor(unsigned int id, int slot, bool left, int child) override {
            return ActorSubRegion(id, slot, left, child);
        }
        int AreaOf(unsigned int id, int slot, bool left, int child) override { return ActorArea(id, slot, left, child); }
        const char* AreaName(int area) override { return AreaLabel(area); }
        const char* CapsuleRole(unsigned int id, int slot, bool left, int child) override {
            return ActorCapsuleRole(id, slot, left, child);
        }
        int ChildOfRole(unsigned int id, int slot, const char* roleName, bool* leftOut) override {
            return ActorChildOfRole(id, slot, roleName, leftOut);
        }

        bool IsChildActor(unsigned int id) override { auto* a = RE::TESForm::LookupByID<RE::Actor>(id); return a && ChildActor(a); }
        bool IsAdultActor(unsigned int id) override { auto* a = RE::TESForm::LookupByID<RE::Actor>(id); return a && !PpbApi::IsExcludedActor(a); }
        unsigned int LiveParts(unsigned int id) override { return TouchSurface::LiveParts(RE::TESForm::LookupByID<RE::Actor>(id)); }
        bool GetShaft(unsigned int id, PPBAPI::PpbShaftInfo* out) override { return ShaftInfoOf(id, out); }                                          // 25
        bool GetOpening(unsigned int id, int kind, PPBAPI::PpbOpeningInfo* out) override { return OpeningInfoOf(id, kind, out); }
        int  PartOf(unsigned int id, int slot, bool left, int child, int* whereOut) override { return PartOfAsk(id, slot, left, child, whereOut); }  // 27
        const char* CapsuleFullName(unsigned int id, int slot, bool left, int child) override { return ActorCapsuleName(id, slot, left, child, true); }   // 28
        const char* PartName(int p) override { return WordOf(kPartWord, p); }                 // 29
        const char* WhereName(int w) override { return WordOf(kWhereWord, w); }               // 30
        const char* SourcePartName(int s) override { return WordOf(kSourcePartWord, s); }     // 31
        const char* ShaftStateName(int s) override { return WordOf(kShaftStateWord, s); }     // 32
        const char* ChildPartName(int c) override { return WordOf(kChildPartWord, c); }       // 33
    };
    static TouchInterfaceImpl g_iface;

    static void* GetApiFunction(unsigned int revision)
    {
        return revision == 1 ? static_cast<PPBAPI::IPpbTouchInterface1*>(&g_iface) : nullptr;
    }

    void OnPluginMessage(SKSE::MessagingInterface::Message* msg)
    {
        if (!msg || msg->type != PPBAPI::PpbMessage::kGetTouchInterface || !msg->data) return;
        if (msg->dataLen < sizeof(PPBAPI::PpbMessage)) return;
        auto* req = static_cast<PPBAPI::PpbMessage*>(msg->data);
        req->GetApiFunction = &GetApiFunction;
        logger::info("API: touch interface handed to '{}' (revision query pattern). | build {} | PpbTouchAPI.h md5 {} (a consumer's vendored copy must "
                     "log the same md5 - byte-identical, B90 s5)", msg->sender ? msg->sender : "<unknown>", static_cast<unsigned int>(PPBAPI::kBuildStrokes), PPB_TOUCH_API_MD5);
    }

    // ── Papyrus natives (class PPB_Touch) — VM threads, snapshot reads only ─
    namespace {
        inline const Snapshot& Snap() { return g_snap[g_snapActive.load(std::memory_order_acquire)]; }
        inline const PpbTouchContact* At(int i) {
            const Snapshot& s = Snap();
            return (i >= 0 && i < s.n) ? &s.c[i] : nullptr;
        }
        std::int32_t N_GetContactCount(RE::StaticFunctionTag*) { return Snap().n; }
        RE::Actor* N_GetContactActor(RE::StaticFunctionTag*, std::int32_t i) {
            const auto* c = At(i);
            return c ? RE::TESForm::LookupByID<RE::Actor>(c->actorFormId) : nullptr;
        }
        RE::BSFixedString N_GetContactBodyPart(RE::StaticFunctionTag*, std::int32_t i) {
            const auto* c = At(i); return c ? ForOutside(*c).bodyPart : "";
        }
        RE::BSFixedString N_GetContactSource(RE::StaticFunctionTag*, std::int32_t i) {
            const auto* c0 = At(i);
            if (!c0) return "";
            const PpbTouchContact c = ForOutside(*c0);
            if (c.sourceName[0]) {
                char buf[64];
                std::snprintf(buf, sizeof buf, "%s:%s", SourceKindName(c.sourceKind), c.sourceName);
                return buf;
            }
            return SourceKindName(c.sourceKind);
        }
        RE::BSFixedString N_GetContactWand(RE::StaticFunctionTag*, std::int32_t i) {
            const auto* c = At(i); return c ? (c->wand ? "L" : "R") : "";
        }
        RE::BSFixedString N_GetContactSkeleton(RE::StaticFunctionTag*, std::int32_t i) {
            const auto* c = At(i); return c ? c->skeleton : "";
        }
        float N_GetContactDuration(RE::StaticFunctionTag*, std::int32_t i) {
            const auto* c = At(i); return c ? c->durationS : -1.f;
        }
        float N_GetContactDistance(RE::StaticFunctionTag*, std::int32_t i) {
            const auto* c = At(i); return c ? c->distU : 1e9f;
        }
        RE::BSFixedString N_GetContactPacked(RE::StaticFunctionTag*, std::int32_t i) {
            const auto* c = At(i);
            if (!c) return "";
            char packed[192];
            PackStr(ForOutside(*c), packed, sizeof packed);
            return packed;
        }
        // ── appended 2026-07-31: the sub-region layer ──────────────────────────────────
        RE::BSFixedString N_GetContactRegion(RE::StaticFunctionTag*, std::int32_t i) {
            const auto* c = At(i); return c && !PPBAPI::ContactIsChild(*c) ? RegionLabel(c->region) : "";
        }
        RE::BSFixedString N_GetContactSubRegion(RE::StaticFunctionTag*, std::int32_t i) {
            const auto* c = At(i); return c && !PPBAPI::ContactIsChild(*c) ? SubRegionLabel(c->subRegion) : "";
        }
        // 0 surface / 1 opening / 2 inside / 3 deepest — "did it go in, and how far"
        std::int32_t N_GetContactDepth(RE::StaticFunctionTag*, std::int32_t i) {
            const auto* c = At(i); return c ? (std::int32_t)ForOutside(*c).depth : -1;
        }
        // ── appended 2026-08-01 ── the fields a MOD EVENT cannot carry.
        // A Papyrus event gives one packed string and ONE number, so an event-only consumer
        // could not see depth, weapon class, or provenance, and could never have distance AND
        // duration together. FindContact bridges it: the event handler resolves its own contact
        // and then reads whatever it likes, each value separate and typed.
        RE::BSFixedString N_GetContactWeaponClass(RE::StaticFunctionTag*, std::int32_t i) {
            const auto* c = At(i); return c ? WeaponClassLabel(ForOutside(*c).weaponClass) : "";
        }
        RE::BSFixedString N_GetContactWeaponEdge(RE::StaticFunctionTag*, std::int32_t i) {
            const auto* c = At(i);
            if (!c) return "";
            switch (ForOutside(*c).weaponEdge) {
            case PPBAPI::kEdgeBlade:  return "Blade";
            case PPBAPI::kEdgeBlunt:  return "Blunt";
            case PPBAPI::kEdgePierce: return "Pierce";
            }
            return "";
        }
        // true = the game's own physics reported this collision; false = PPB proximity (hover)
        bool N_GetContactIsEngine(RE::StaticFunctionTag*, std::int32_t i) {
            const auto* c = At(i); return c && ForOutside(*c).engineContact != 0;
        }
        // Resolve an event back to its live contact. asWand "L"/"R"; "" = either hand.
        // Returns -1 if the contact has already ended (normal on a TouchEnd handler).
        std::int32_t N_FindContact(RE::StaticFunctionTag*, RE::Actor* who, RE::BSFixedString wand) {
            if (!who) return -1;
            const Snapshot& s = Snap();
            const char* w = wand.c_str();
            const bool anyWand = !w || !*w;
            const std::uint8_t want = (w && (*w == 'L' || *w == 'l')) ? 1 : 0;
            for (int i = 0; i < s.n; ++i) {
                if (s.c[i].actorFormId != who->GetFormID()) continue;
                if (!anyWand && s.c[i].wand != want) continue;
                return i;
            }
            return -1;
        }

        RE::BSFixedString N_GetContactArea(RE::StaticFunctionTag*, std::int32_t i) {
            const auto* c = At(i); return c ? AreaLabel(PPBAPI::ContactArea(ForOutside(*c))) : "";
        }

        RE::BSFixedString N_GetContactSide(RE::StaticFunctionTag*, std::int32_t i) {
            const auto* c = At(i);
            if (!c) return "";
            const int s = PPBAPI::ContactSide(ForOutside(*c));
            return s == PPBAPI::kSideRight ? "R" : (s == PPBAPI::kSideLeft ? "L" : "C");
        }

        bool N_GetContactIsChild(RE::StaticFunctionTag*, std::int32_t i) {
            const auto* c = At(i); return c && PPBAPI::ContactIsChild(*c);
        }

        std::int32_t N_GetBuildNumber(RE::StaticFunctionTag*) { return static_cast<std::int32_t>(PPBAPI::kBuildStrokes); }
        RE::BSFixedString N_GetContactPart(RE::StaticFunctionTag*, std::int32_t i) { const auto* c = At(i); return c ? WordOf(kPartWord, PPBAPI::ContactPart(ForOutside(*c))) : ""; }
        RE::BSFixedString N_GetContactWhere(RE::StaticFunctionTag*, std::int32_t i) { const auto* c = At(i); return c ? WordOf(kWhereWord, PPBAPI::ContactWhere(ForOutside(*c))) : ""; }
        std::int32_t N_GetContactStage(RE::StaticFunctionTag*, std::int32_t i) { const auto* c = At(i); return c ? PPBAPI::ContactStage(ForOutside(*c)) : 0; }
        std::int32_t N_GetContactDepthPercent(RE::StaticFunctionTag*, std::int32_t i) { const auto* c = At(i); return c ? PPBAPI::ContactDepthPercent(ForOutside(*c)) : 0; }
        RE::BSFixedString N_GetContactShaftState(RE::StaticFunctionTag*, std::int32_t i) {
            const auto* c = At(i);
            const int   s = c ? PPBAPI::ContactShaftState(ForOutside(*c)) : 0;
            return s > 0 ? WordOf(kShaftStateWord, s) : "";
        }
        RE::BSFixedString N_GetContactSourcePart(RE::StaticFunctionTag*, std::int32_t i) { const auto* c = At(i); return c ? WordOf(kSourcePartWord, PPBAPI::ContactSourcePart(ForOutside(*c))) : ""; }
        RE::BSFixedString N_GetContactChildWord(RE::StaticFunctionTag*, std::int32_t i) { const auto* c = At(i); return c ? WordOf(kChildPartWord, PPBAPI::ContactChildWord(ForOutside(*c))) : ""; }
        bool N_IsChild(RE::StaticFunctionTag*, RE::Actor* who) { return who && ChildActor(who); }
        bool N_IsAdult(RE::StaticFunctionTag*, RE::Actor* who) { return who && !PpbApi::IsExcludedActor(who); }
        std::int32_t N_GetShaftState(RE::StaticFunctionTag*, RE::Actor* who) { return AdultAsk(who) ? PpbShlong::ShaftStateAny(who->GetFormID()) : 0; }
        std::int32_t N_GetLiveParts(RE::StaticFunctionTag*, RE::Actor* who) {
            if (!AdultAsk(who)) return 0;
            for (const LiveSaid& l : Snap().live)
                if (l.id == who->GetFormID()) return static_cast<std::int32_t>(l.bits);
            return 0;
        }

        RE::Actor* N_GetActorFromId(RE::StaticFunctionTag*, RE::BSFixedString asHexId) {
            const char*   s = asHexId.c_str();
            std::uint32_t v = 0;
            int           n = 0;
            for (; s && *s; ++s, ++n) {
                const char c = *s;
                const int  d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
                if (d < 0 || n >= 8) return nullptr;
                v = (v << 4) | static_cast<std::uint32_t>(d);
            }
            return n > 0 && v ? RE::TESForm::LookupByID<RE::Actor>(v) : nullptr;
        }
    }

    bool RegisterNatives(RE::BSScript::IVirtualMachine* vm)
    {
        if (!vm) return false;
        constexpr const char* k = "PPB_Touch";
        vm->RegisterFunction("GetContactCount",    k, N_GetContactCount);
        vm->RegisterFunction("GetContactActor",    k, N_GetContactActor);
        vm->RegisterFunction("GetContactBodyPart", k, N_GetContactBodyPart);
        vm->RegisterFunction("GetContactSource",   k, N_GetContactSource);
        vm->RegisterFunction("GetContactWand",     k, N_GetContactWand);
        vm->RegisterFunction("GetContactSkeleton", k, N_GetContactSkeleton);
        vm->RegisterFunction("GetContactDuration", k, N_GetContactDuration);
        vm->RegisterFunction("GetContactDistance", k, N_GetContactDistance);
        vm->RegisterFunction("GetContactPacked",   k, N_GetContactPacked);
        vm->RegisterFunction("GetContactRegion",    k, N_GetContactRegion);
        vm->RegisterFunction("GetContactSubRegion", k, N_GetContactSubRegion);
        vm->RegisterFunction("GetContactDepth",       k, N_GetContactDepth);
        vm->RegisterFunction("GetContactWeaponClass", k, N_GetContactWeaponClass);
        vm->RegisterFunction("GetContactWeaponEdge",  k, N_GetContactWeaponEdge);
        vm->RegisterFunction("GetContactIsEngine",    k, N_GetContactIsEngine);
        vm->RegisterFunction("FindContact",           k, N_FindContact);
        vm->RegisterFunction("GetContactArea",        k, N_GetContactArea);
        vm->RegisterFunction("GetContactSide",        k, N_GetContactSide);
        vm->RegisterFunction("GetContactIsChild",     k, N_GetContactIsChild);

        vm->RegisterFunction("GetBuildNumber",          k, N_GetBuildNumber);
        vm->RegisterFunction("GetContactPart",          k, N_GetContactPart);
        vm->RegisterFunction("GetContactWhere",         k, N_GetContactWhere);
        vm->RegisterFunction("GetContactStage",         k, N_GetContactStage);
        vm->RegisterFunction("GetContactDepthPercent",  k, N_GetContactDepthPercent);
        vm->RegisterFunction("GetContactShaftState",    k, N_GetContactShaftState);
        vm->RegisterFunction("GetContactSourcePart",    k, N_GetContactSourcePart);
        vm->RegisterFunction("GetContactChildWord",     k, N_GetContactChildWord);
        vm->RegisterFunction("IsChild",                 k, N_IsChild);
        vm->RegisterFunction("IsAdult",                 k, N_IsAdult);
        vm->RegisterFunction("GetShaftState",           k, N_GetShaftState);
        vm->RegisterFunction("GetLiveParts",            k, N_GetLiveParts);
        vm->RegisterFunction("GetActorFromId",          k, N_GetActorFromId);
        logger::info("Papyrus natives registered: PPB_Touch (32 functions).");
        return true;
    }
}
