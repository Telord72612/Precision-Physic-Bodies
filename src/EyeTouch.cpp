// EyeTouch.cpp - an NPC closes the eye that is touched
#include "PCH.h"
#include "SceneGate.h"
#include "EyeTouch.h"
#include "EyeTouchRule.h"
#include "Tuning.h"
#include "HandBox.h"
#include "CapFix.h"
#include "NodeMemo.h"
#include "PpbApi.h"
#include "TouchReaders.h"
#include "Restraint.h"
#include "MouthMany.h"

#include <cfloat>
#include <chrono>
#include <cstdio>
#include <cstring>

namespace logger = SKSE::log;

namespace EyeTouch {
namespace {
    namespace R = EyeTouchRule;
    using Clock = std::chrono::steady_clock;

    constexpr int kSlots     = 32;
    constexpr int kSlotsB124 = 8;
    int SlotCap() { return MouthMany::On() ? kSlots : kSlotsB124; }
    R::Slot g_slot[kSlots];
    struct Rc {
        Clock::time_point onT{}, offT{};
        std::uint64_t     lastLog  = 0;
        const char*       why      = "finger left";
        bool              saidShut = false;
        char              probe[16] = "-";
        R::CloseMeter     meter;
        bool              evOn = false, evDrop = false;
        int               evHand = -1;
    };
    Rc            g_rc[kSlots];
    std::uint64_t g_tick = 0;

    struct Said {
        std::uint32_t owner         = 0;
        std::uint32_t sensorFid     = 0;
        float         sensorDial[9] = {};
        std::uint32_t gateFid[2]    = {};
        int           gateWhy[2]    = {};
    };
    Said g_said[MouthManyRule::kSlots];
    Said& SaidOf(std::uint32_t a_fid)
    {
        if (!MouthMany::On()) return g_said[0];
        Said* fr = nullptr;
        for (auto& r : g_said) {
            if (r.owner == a_fid) return r;
            if (!fr && !r.owner) fr = &r;
        }
        if (!fr) return g_said[0];
        *fr       = Said{};
        fr->owner = a_fid;
        return *fr;
    }
    bool          g_fullSaid = false;

    struct EyeNow { bool on = false, drop = false; int hand = -1; };

    struct EyeMark { std::uint32_t fid = 0; EyeNow e[2]; };
    EyeMark       g_mark[MouthManyRule::kSlots], g_now[MouthManyRule::kSlots];
    int           g_markN = 0, g_nowN = 0;
    EyeNow        g_markSpare[2];

    const char* Nm(RE::Actor* a)
    {
        const char* n = a ? a->GetName() : nullptr;
        return (n && *n) ? n : "?";
    }
    const char* SideTag(int a_side) { return a_side == 0 ? "R" : "L"; }
    const char* ModName(std::uint32_t a_mod) { return a_mod == R::kBlinkRight ? "BlinkRight" : "BlinkLeft"; }

    float SegPointDistU(const float a[3], const float b[3], const float pt[3])
    {
        const float ab[3] = { b[0]-a[0], b[1]-a[1], b[2]-a[2] };
        const float ap[3] = { pt[0]-a[0], pt[1]-a[1], pt[2]-a[2] };
        const float L2 = ab[0]*ab[0] + ab[1]*ab[1] + ab[2]*ab[2];
        float t = L2 > 1e-6f ? (ap[0]*ab[0] + ap[1]*ab[1] + ap[2]*ab[2]) / L2 : 0.f;
        t = t < 0.f ? 0.f : (t > 1.f ? 1.f : t);
        const float dx = pt[0]-(a[0]+ab[0]*t), dy = pt[1]-(a[1]+ab[1]*t), dz = pt[2]-(a[2]+ab[2]*t);
        return std::sqrt(dx*dx + dy*dy + dz*dz);
    }

    int HeadFamilyOf(RE::Actor* a)
    {
        auto* base = a ? a->GetActorBase() : nullptr;
        auto* race = base ? base->GetRace() : nullptr;
        if (!race) return 0;
        const char* mdl = race->skeletonModels[RE::SEXES::kFemale].GetModel();
        if (!mdl) return 0;
        bool kha = false, beast = false;
        for (const char* p = mdl; *p; ++p) {
            if ((*p == 'k' || *p == 'K') && _strnicmp(p, "khajiit", 7) == 0) kha = true;
            if ((*p == 'b' || *p == 'B') && _strnicmp(p, "beast", 5) == 0)   beast = true;
        }
        return kha ? 1 : (beast ? 2 : 0);
    }

    struct Rods {
        const R::Row* row = nullptr;
        R::Rod        dial{};
        float         la[2][3]{}, lb[2][3]{};
        float         wa[2][3]{}, wb[2][3]{};
        float         r     = 0.f;
        float         scale = 1.f;
    };
    bool MakeRods(RE::Actor* a, Rods& o)
    {
        if (GrabDiag::IsWerewolfActor(a)) return false;
        auto* base = a->GetActorBase();
        o.row = R::RowOf(HeadFamilyOf(a), base && base->IsFemale());
        auto* root = a->Get3D();
        auto* nd   = root ? root->GetObjectByName(RE::BSFixedString("NPC Head [Head]")) : nullptr;
        if (!nd) return false;
        const RE::NiTransform& W = nd->world;
        o.scale = W.scale > 0.f ? W.scale : 1.f;
        o.dial  = { ObjectHold::EyeOutU(), ObjectHold::EyeSensorR(), ObjectHold::EyeHalfW(), ObjectHold::EyeDx(), ObjectHold::EyeDy(), ObjectHold::EyeDz() };
        const float T[3] = { W.translate.x, W.translate.y, W.translate.z };
        for (int s = 0; s < 2; ++s) {
            R::LocalRod(*o.row, s, o.dial, o.la[s], o.lb[s]);
            for (int i = 0; i < 3; ++i) {
                o.wa[s][i] = T[i] + (W.rotate.entry[i][0] * o.la[s][0] + W.rotate.entry[i][1] * o.la[s][1] + W.rotate.entry[i][2] * o.la[s][2]) * o.scale;
                o.wb[s][i] = T[i] + (W.rotate.entry[i][0] * o.lb[s][0] + W.rotate.entry[i][1] * o.lb[s][1] + W.rotate.entry[i][2] * o.lb[s][2]) * o.scale;
            }
        }
        o.r = o.dial.r * o.scale;
        return true;
    }

    MouthManyRule::EyeHoldTableT<Clock::time_point, 2 * MouthManyRule::kSlots> g_cumEye;
    bool g_cumEyeFullSaid = false;
    bool CumEyeHeld(std::uint32_t a_fid, int a_s, Clock::time_point a_now) {
        return g_cumEye.Held(a_fid, a_s, a_now, MouthMany::On());
    }

    int GateFor(RE::Actor* a, RE::BSFaceGenAnimationData* fad)
    {
        auto* st = a->AsActorState();
        const int life  = st ? static_cast<int>(st->GetLifeState()) : 0;
        const int sit   = st ? static_cast<int>(st->GetSitSleepState()) : 0;
        const int blink = fad ? static_cast<int>(fad->eyesBlinkingStage) : 0;
        return R::GateOf(GrabDiag::IsWerewolfActor(a), life, sit, blink, SceneGate::ActorStandsDown(a));
    }

    int Find(std::uint32_t a_fid, int a_side)
    {
        for (int i = 0; i < kSlots; ++i)
            if (g_slot[i].fid == a_fid && g_slot[i].side == a_side) return i;
        return -1;
    }
    int Alloc(std::uint32_t a_fid, int a_side, std::uint32_t a_mod)
    {
        for (int i = 0, n = SlotCap(); i < n; ++i) {
            if (g_slot[i].fid) continue;
            g_slot[i] = R::Slot{};
            g_slot[i].fid = a_fid; g_slot[i].side = a_side; g_slot[i].mod = a_mod;
            g_rc[i] = Rc{};
            return i;
        }
        return -1;
    }

    struct Probe { float p[3]; int hand; int box; bool tip; };
    int Probes(Probe a_out[8], int* a_idxBox)
    {
        float fb = ObjectHold::MouthFingerBox();
        const int ib = !(fb >= 0.f) ? 1 : (fb > 3.f ? 3 : static_cast<int>(fb));
        *a_idxBox = ib;
        const bool more = ObjectHold::EyeProbeMode() == 2;
        int n = 0;
        for (int h = 0; h < 2; ++h) {
            if (HandBox::TipWorldU(h, ib, a_out[n].p)) { a_out[n].hand = h; a_out[n].box = ib; a_out[n].tip = true; ++n; }
            if (!more) continue;
            for (int b = 0; b < 4; ++b) {
                if (b == ib) continue;
                const bool tip = (b == 3);
                if (tip ? HandBox::TipWorldU(h, b, a_out[n].p) : HandBox::BoxCenterWorldU(h, b, a_out[n].p)) {
                    a_out[n].hand = h; a_out[n].box = b; a_out[n].tip = tip; ++n;
                }
            }
        }
        return n;
    }
    void ProbeName(const Probe& q, int a_idxBox, char a_out[16])
    {
        if (q.box == a_idxBox && q.tip) std::snprintf(a_out, 16, "%cidx", q.hand ? 'L' : 'R');
        else                            std::snprintf(a_out, 16, "%cbox%d%s", q.hand ? 'L' : 'R', q.box, q.tip ? "tip" : "");
    }

    void SensorReceipt(RE::Actor* a, const Rods& rd)
    {
        const float key[9] = { rd.dial.out, rd.dial.r, rd.dial.halfW, rd.dial.dx, rd.dial.dy, rd.dial.dz, ObjectHold::EyeTouchU(), ObjectHold::EyeExitU(),
                               static_cast<float>(ObjectHold::EyeProbeMode()) };
        Said& sd = SaidOf(a->GetFormID());
        if (sd.sensorFid == a->GetFormID() && std::memcmp(key, sd.sensorDial, sizeof key) == 0) return;
        sd.sensorFid = a->GetFormID();
        std::memcpy(sd.sensorDial, key, sizeof key);
        logger::info("EYE SENSOR {:08X} '{}' row '{}' (her head node, scale {:.3f}): R A({:+.2f} {:+.2f} {:+.2f}) B({:+.2f} {:+.2f} {:+.2f}) L A({:+.2f} {:+.2f} {:+.2f}) "
                     "B({:+.2f} {:+.2f} {:+.2f}) r {:.2f} (head-local u) - front surface {:.2f} u proud of her cornea | dials out {:.2f} r {:.2f} halfW {:.2f} dx {:+.2f} "
                     "dy {:+.2f} dz {:+.2f} | touch {:.2f} exit {:.2f} | probes: {} | close {:.1f}/s open {:.1f}/s | eyeSwapLR {} | Mfg Fix speed-0 call at each take "
                     "eyeMfgInstant {}",
                     a->GetFormID(), Nm(a), rd.row->name, rd.scale, rd.la[0][0], rd.la[0][1], rd.la[0][2], rd.lb[0][0], rd.lb[0][1], rd.lb[0][2],
                     rd.la[1][0], rd.la[1][1], rd.la[1][2], rd.lb[1][0], rd.lb[1][1], rd.lb[1][2], rd.dial.r, rd.dial.out + rd.dial.dy + rd.dial.r,
                     rd.dial.out, rd.dial.r, rd.dial.halfW, rd.dial.dx, rd.dial.dy, rd.dial.dz, ObjectHold::EyeTouchU(), ObjectHold::EyeExitU(),
                     ObjectHold::EyeProbeMode() == 2 ? "his index tips + his other finger boxes (eyeProbe 2)" : "his index fingertips (eyeProbe 1)",
                     ObjectHold::EyeCloseRate(), ObjectHold::EyeOpenRate(), ObjectHold::EyeSwapLROn() ? 1 : 0, ObjectHold::EyeMfgInstantOn() ? 1 : 0);
    }

    void EyeEvent(RE::Actor* a, int a_side, Rc& rc, bool a_start, bool a_drop, int a_hand)
    {
        if (a_start) {
            rc.evOn = false;
            if (!a || ObjectHold::g_tune.apiEyeEvent <= 0.5f) return;
            rc.evDrop = a_drop;
            rc.evHand = a_drop ? -1 : a_hand;
        } else if (!rc.evOn)
            return;
        const char* const hand = rc.evHand == 0 ? "R" : (rc.evHand == 1 ? "L" : "-");
        const std::string s    = fmt::format("{}|{}|{}|{}", a_start ? "start" : "end", SideTag(a_side), rc.evDrop ? "drop" : "finger", hand);
        const float       secs = a_start ? 0.f : std::chrono::duration<float>(Clock::now() - rc.onT).count();
        const bool        sent = a && PpbApi::SendAdult("PPB_EyeTouch", s, secs, a);
        rc.evOn = a_start && sent;
        if (ObjectHold::ApiLogEnabled()) logger::info("API EYE {:08X} '{}' PPB_EyeTouch \"{}\" {:.2f} {}", a ? a->GetFormID() : 0u, Nm(a), s, secs, sent ? "sent" : "NOT sent");
    }

    void Release(int i, RE::Actor* a, const char* a_why, bool a_zeroWritten)
    {
        const auto& s  = g_slot[i];
        const auto& rc = g_rc[i];
        const auto  now = Clock::now();
        const long long msOff = rc.offT.time_since_epoch().count() ? std::chrono::duration_cast<std::chrono::milliseconds>(now - rc.offT).count() : -1;
        logger::info("EYE RELEASE {:08X} '{}' {} open ({}) {} ms after OFF - her {} {} | {} re-claim(s) this hold", s.fid, Nm(a), SideTag(s.side), a_why, msOff,
                     ModName(s.mod), a_zeroWritten ? "back at EXACTLY 0 (PPB wrote 0.0): her own blink is back" : "untouched (not PPB's value)", s.reclaims);
    }

    int g_mfgExt = -1;
    bool MfgExtInstalled(RE::BSScript::Internal::VirtualMachine* a_vm)
    {
        if (g_mfgExt >= 0) return g_mfgExt == 1;
        if (!a_vm) return false;
        RE::BSTSmartPointer<RE::BSScript::ObjectTypeInfo> ti;
        g_mfgExt = (a_vm->GetScriptObjectType1(RE::BSFixedString("MfgConsoleFuncExt"), ti) && ti) ? 1 : 0;
        logger::info("EYE MFG FIX: Mfg Fix NG's script MfgConsoleFuncExt is {} - {}", g_mfgExt ? "INSTALLED" : "NOT installed",
                     g_mfgExt ? "at each eye PPB takes (eyeMfgInstant 1) PPB makes its speed-0 call once (SetPhonemeModifierSmooth mode 4, speed 0: her smoothing entry erased, "
                                "no face value written), so her eyelid follows PPB's close"
                              : "nothing can smooth her face (no Mfg Fix NG): PPB never calls it");
        return g_mfgExt == 1;
    }

    bool MfgUnsmooth(RE::Actor* a)
    {
        auto* vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
        if (!a || !MfgExtInstalled(vm)) return false;
        auto* args = RE::MakeFunctionArguments(static_cast<RE::Actor*>(a), static_cast<std::int32_t>(R::kMfgSpeedOnlyMode), static_cast<std::int32_t>(0),
                                               static_cast<std::int32_t>(0), static_cast<float>(0.f));
        RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> cb;
        const bool q = vm->DispatchStaticCall("MfgConsoleFuncExt", "SetPhonemeModifierSmooth", args, cb);
        delete args;
        return q;
    }

    void CloseLine(int i, RE::Actor* a, float a_rate, bool a_inst)
    {
        const auto& s = g_slot[i];
        auto&       m = g_rc[i].meter;
        m.said = true;
        m.on   = false;
        char ask[96];
        if (m.askMs >= 0.f)      std::snprintf(ask, sizeof ask, "made %.0f ms after his touch", m.askMs);
        else if (!a_inst)        std::snprintf(ask, sizeof ask, "off (eyeMfgInstant 0)");
        else if (g_mfgExt == 0)  std::snprintf(ask, sizeof ask, "not made (no MfgConsoleFuncExt: nothing smooths her)");
        else                     std::snprintf(ask, sizeof ask, "not made this touch (PPB took her eyelid before it, or the VM refused it)");
        char own[64];
        if (m.wShut) std::snprintf(own, sizeof own, "shut at %.0f ms", m.wMs);
        else         std::snprintf(own, sizeof own, "never shut");
        const char* face = m.lagFrames > 0 ? "her face was SMOOTHED (her final lagged PPB's value)" : "her face followed PPB's value frame by frame";
        if (m.fShut)
            logger::info("EYE CLOSE {:08X} '{}' {}: her eye SHUT {:.0f} ms after his touch (her face's final >= {:.2f}) | PPB's own value {} (eyeCloseRate {:.0f}/s) | {} on {} "
                         "frame(s), at most {:.2f} | Mfg Fix NG's speed-0 call: {} | {} frame(s) measured",
                         s.fid, Nm(a), SideTag(s.side), m.fMs, R::kShutFinal, own, a_rate, face, m.lagFrames, m.lagMax, ask, m.frames);
        else
            logger::info("EYE CLOSE {:08X} '{}' {}: NOT shut - his touch ended {:.0f} ms after it began, her face's final at {:.2f} at most | PPB's own value {} (eyeCloseRate "
                         "{:.0f}/s) | {} on {} frame(s), at most {:.2f} | Mfg Fix NG's speed-0 call: {} | {} frame(s) measured",
                         s.fid, Nm(a), SideTag(s.side), m.lastMs, m.finMax, own, a_rate, face, m.lagFrames, m.lagMax, ask, m.frames);
    }
}

void Sense(RE::Actor* a)
{

    NodeMemo::End();
    if (!ObjectHold::EyeTouchOn() || !a) return;
    if (PpbApi::IsExcludedActor(a)) return;
    if (!Restraint::OnPpbSkeleton(a)) return;
    auto* fad = a->GetFaceGenAnimationData();
    if (!fad) return;
    Rods rd;
    if (!MakeRods(a, rd)) return;
    SensorReceipt(a, rd);
    const std::uint32_t fid    = a->GetFormID();
    Said&               sd     = SaidOf(fid);
    const int           gate   = GateFor(a, fad);
    const bool          swap   = ObjectHold::EyeSwapLROn();
    const float         touchU = ObjectHold::EyeTouchU();
    const float         exitU  = ObjectHold::EyeExitU();
    Probe pr[8];
    int   ib = 1;
    const int np = Probes(pr, &ib);
    const auto now = Clock::now();
    EyeNow* mk = nullptr;
    for (int k = 0; k < g_markN && !mk; ++k)
        if (g_mark[k].fid == fid) mk = g_mark[k].e;
    if (!mk && g_markN < MouthManyRule::kSlots) {
        g_mark[g_markN].fid = fid;
        mk = g_mark[g_markN++].e;
    }
    if (!mk) mk = g_markSpare;
    mk[0] = mk[1] = EyeNow{};
    for (int s = 0; s < 2; ++s) {
        float best = FLT_MAX;
        int   bk   = -1;
        for (int k = 0; k < np; ++k) {
            const float d = SegPointDistU(rd.wa[s], rd.wb[s], pr[k].p) - rd.r;
            if (d < best) { best = d; bk = k; }
        }
        char pn[16] = "none";
        if (bk >= 0) ProbeName(pr[bk], ib, pn);
        int i = Find(fid, s);
        const bool was = i >= 0 && g_slot[i].on;
        if (gate != R::kGateNone) {
            if (i >= 0) {
                g_slot[i].sensedNow = true;
                g_slot[i].touchedNow = false;
                if (was) {
                    g_slot[i].on = false; g_rc[i].offT = now; g_rc[i].why = R::kGateName[gate];
                    logger::info("EYE TOUCH END {:08X} '{}' {} probe={} d={:+.2f}u held {:.2f}s - a gate: {}", fid, Nm(a), SideTag(s), pn, best,
                                 std::chrono::duration<float>(now - g_rc[i].onT).count(), R::kGateName[gate]);
                    EyeEvent(a, s, g_rc[i], false, false, -1);
                }
            }
            if (best <= touchU && (sd.gateFid[s] != fid || sd.gateWhy[s] != gate)) {
                sd.gateFid[s] = fid; sd.gateWhy[s] = gate;
                logger::info("EYE GATE {:08X} '{}' {} {} - his fingertip touches it ({} d={:+.2f}u), PPB does not close it", fid, Nm(a), SideTag(s), R::kGateName[gate], pn, best);
            }
            continue;
        }
        if (sd.gateFid[s] == fid) { sd.gateFid[s] = 0; sd.gateWhy[s] = 0; }

        const bool cumEye = CumEyeHeld(fid, s, now);
        if (cumEye && !R::TouchOn(was, best, touchU, exitU)) std::snprintf(pn, sizeof pn, "%s", "his drop");
        const bool on = R::TouchOn(was, best, touchU, exitU) || cumEye;
        const bool byDrop = cumEye && !R::TouchOn(was, best, touchU, exitU);
        const int  byHand = (!byDrop && bk >= 0) ? pr[bk].hand : -1;
        if (on && i < 0) {
            i = Alloc(fid, s, R::ModifierOf(s, swap));
            if (i < 0 && !g_fullSaid) {
                g_fullSaid = true;
                logger::info("EYE SLOTS FULL {:08X} '{}' {} - {} eyes are closing / opening already (said once)", fid, Nm(a), SideTag(s), SlotCap());
            }
        }
        if (i < 0) continue;
        auto& sl = g_slot[i];
        auto& rc = g_rc[i];
        sl.sensedNow  = true;
        sl.touchedNow = on;
        if (on && !was) {
            rc.onT = now; rc.saidShut = false;
            rc.meter = R::CloseMeter{};
            rc.meter.on = true;
            std::snprintf(rc.probe, sizeof rc.probe, "%s", pn);
            logger::info("EYE TOUCH START {:08X} '{}' {} probe={} d={:+.2f}u (touch {:.2f} / exit {:.2f}) - closes her {} (modifier {}{})", fid, Nm(a), SideTag(s), pn, best,
                         touchU, exitU, ModName(sl.mod), sl.mod, swap ? ", eyeSwapLR 1" : "");
            EyeEvent(a, s, rc, true, byDrop, byHand);
        } else if (!on && was) {
            rc.offT = now; rc.why = "finger left";
            logger::info("EYE TOUCH END {:08X} '{}' {} probe={} d={:+.2f}u held {:.2f}s", fid, Nm(a), SideTag(s), pn, best,
                         std::chrono::duration<float>(now - rc.onT).count());
            EyeEvent(a, s, rc, false, false, -1);
        }
        sl.on = on;
        if (on) { mk[s].on = true; mk[s].drop = byDrop; mk[s].hand = byHand; }
    }
}

void Tick()
{
    NodeMemo::End();
    for (int k = 0; k < g_markN; ++k) g_now[k] = g_mark[k];
    g_nowN  = g_markN;
    g_markN = 0;
    bool any = false;
    for (const auto& s : g_slot)
        if (s.fid) { any = true; break; }
    if (!any) return;
    ++g_tick;
    const bool  keyOn = ObjectHold::EyeTouchOn();
    const bool  swap  = ObjectHold::EyeSwapLROn();
    const float cRate = ObjectHold::EyeCloseRate();
    const float oRate = ObjectHold::EyeOpenRate();
    const bool  lg    = ObjectHold::EyeLogOn();
    const bool  inst  = ObjectHold::EyeMfgInstantOn();
    const bool  shut  = ObjectHold::EyeShutOn();
    const auto  now   = Clock::now();
    for (int i = 0; i < kSlots; ++i) {
        auto& s  = g_slot[i];
        auto& rc = g_rc[i];
        if (!s.fid) continue;
        auto* a   = RE::TESForm::LookupByID<RE::Actor>(s.fid);
        auto* fad = a ? a->GetFaceGenAnimationData() : nullptr;
        if (!keyOn || !s.sensedNow) {
            s.touchedNow = false;
            if (s.on) {
                s.on = false; rc.offT = now; rc.why = keyOn ? "not measured: tracking moved / out of range / ghostZones off" : "eyeTouch off";
                logger::info("EYE TOUCH END {:08X} '{}' {} probe={} held {:.2f}s - {}", s.fid, Nm(a), SideTag(s.side), rc.probe,
                             std::chrono::duration<float>(now - rc.onT).count(), rc.why);
                EyeEvent(a, s.side, rc, false, false, -1);
            }
        }
        if (!fad) {
            logger::info("EYE RELEASE {:08X} {} - her face is gone (unloaded): the slot is dropped", s.fid, SideTag(s.side));
            EyeEvent(a, s.side, rc, false, false, -1);
            s = R::Slot{}; rc = Rc{};
            continue;
        }
        const int  gate      = GateFor(a, fad);
        const bool swapMoved = s.mod != R::ModifierOf(s.side, swap);
        const float before   = s.written;
        float cur = 0.f, fin = -1.f, kfNow = 0.f;
        bool  noIdx = false;
        R::Act act;
        {
            RE::BSSpinLockGuard lk(fad->lock);
            auto& kf = fad->modifierKeyFrame;
            if (!kf.values || s.mod >= kf.count) {
                noIdx = true;
            } else {
                cur   = kf.values[s.mod];
                act   = R::Step(s, cur, gate != R::kGateNone || swapMoved, cRate, oRate, shut || CumEyeHeld(s.fid, s.side, now));
                if (act.write) kf.SetValue(s.mod, act.value);
                kfNow = kf.values[s.mod];
                if (fad->modifier3.values && s.mod < fad->modifier3.count) fin = fad->modifier3.values[s.mod];
            }
        }
        if (noIdx) {
            logger::info("EYE GATE {:08X} '{}' {} index - her modifier keyframe has no {} (count too small): the slot is dropped", s.fid, Nm(a), SideTag(s.side), ModName(s.mod));
            EyeEvent(a, s.side, rc, false, false, -1);
            s = R::Slot{}; rc = Rc{};
            continue;
        }
        if (act.yieldStart)
            logger::info("EYE YIELD {:08X} '{}' {}: another writer holds her {} at {:.2f} (PPB wrote {:.2f}) - PPB writes nothing until it reads 0.02 or less", s.fid, Nm(a),
                         SideTag(s.side), ModName(s.mod), cur, before);
        if (act.yieldEnd)
            logger::info("EYE YIELD END {:08X} '{}' {}: her {} reads {:.2f} again - PPB {}", s.fid, Nm(a), SideTag(s.side), ModName(s.mod), cur,
                         act.write ? "claims it again" : "has nothing to hold");

        const float onMs = std::chrono::duration<float, std::milli>(now - rc.onT).count();
        if (R::WantsInstant(inst, act)) {
            const bool q = MfgUnsmooth(a);
            if (q && rc.meter.on && rc.meter.askMs < 0.f) rc.meter.askMs = onMs;
            if (lg)
                logger::info("EYE INSTANT {:08X} '{}' {}: PPB {} her {} ({:.0f} ms after his touch) - Mfg Fix NG's speed-0 call {}", s.fid, Nm(a), SideTag(s.side),
                             act.reclaim ? "RE-CLAIMS" : "claims", ModName(s.mod), onMs,
                             q ? "queued (her smoothing entry erased, no face value written)"
                               : (g_mfgExt == 0 ? "not made (no MfgConsoleFuncExt: nothing smooths her)" : "NOT queued (the VM refused it)"));
        }
        R::MeterAdd(rc.meter, onMs, s.w, before, fin);
        if (lg && rc.meter.on && !rc.meter.said && (rc.meter.fShut || !s.touchedNow)) CloseLine(i, a, cRate, inst);
        if (act.reclaim && (s.reclaims & (s.reclaims - 1)) == 0)
            logger::info("EYE RECLAIM {:08X} '{}' {} #{}: her {} read {:.2f}, PPB had written {:.2f} - another writer RESET it - PPB wrote {:.2f} again (said at the 1st, 2nd, "
                         "4th, 8th ...)", s.fid, Nm(a), SideTag(s.side), s.reclaims, ModName(s.mod), cur, before, act.value);
        const bool shutNow = !rc.saidShut && s.w >= 1.f;
        if (lg && (act.free || shutNow || g_tick - rc.lastLog >= 22)) {
            rc.lastLog = g_tick;
            logger::info("EYE WRITE {:08X} '{}' {} mod {} ({}) w {:.3f} keyframe {:.3f} final {:.3f}{}", s.fid, Nm(a), SideTag(s.side), s.mod, ModName(s.mod), s.w, kfNow, fin,
                         act.yieldStart || s.yielded ? " (another writer holds it: PPB wrote nothing)" : (act.write ? "" : " (unchanged: no write)"));
        }
        if (shutNow) rc.saidShut = true;
        if (act.free) {
            const char* why = gate != R::kGateNone ? R::kGateName[gate] : (swapMoved ? "eyeSwapLR changed" : rc.why);
            Release(i, a, why, (act.write && act.value == 0.f) || (!act.write && before == 0.f && std::fabs(cur) <= R::kOwnTol));
            s = R::Slot{}; rc = Rc{};
            continue;
        }
        s.touchedNow = false;
        s.sensedNow  = false;
    }
}

int VizPoints(RE::Actor* a, float a_out[][3], int a_max)
{
    if (!ObjectHold::EyeTouchOn() || !a || a_max < 2) return 0;
    if (!Restraint::OnPpbSkeleton(a)) return 0;
    Rods rd;
    if (!MakeRods(a, rd)) return 0;
    for (int s = 0; s < 2; ++s)
        for (int i = 0; i < 3; ++i) a_out[s][i] = (rd.wa[s][i] + rd.wb[s][i]) * 0.5f;
    return 2;
}

void ClearOnLoad()
{
    for (auto& s : g_slot) s = R::Slot{};
    for (auto& r : g_rc) r = Rc{};
    g_tick = 0;
    for (auto& r : g_said) r = Said{};
    g_fullSaid = false;
    g_cumEye = decltype(g_cumEye){};
    g_cumEyeFullSaid = false;
    g_markN = g_nowN = 0;
    for (auto& m : g_mark) m = EyeMark{};
    for (auto& m : g_now) m = EyeMark{};
}

void Forget(std::uint32_t a_fid)
{
    if (!a_fid) return;
    for (auto& r : g_said)
        if (r.owner == a_fid) r = Said{};
}

namespace {
    const EyeMark* NowOf(std::uint32_t a_fid)
    {
        if (!a_fid) return nullptr;
        for (int k = 0; k < g_nowN; ++k)
            if (g_now[k].fid == a_fid) return &g_now[k];
        return nullptr;
    }
}
bool Reads(std::uint32_t a_fid) { return NowOf(a_fid) != nullptr; }
bool OnEye(std::uint32_t a_fid, int a_hand, int& a_side)
{
    const EyeMark* m = NowOf(a_fid);
    if (!m || a_hand < 0 || a_hand > 1) return false;
    for (int s = 0; s < 2; ++s)
        if (m->e[s].on && !m->e[s].drop && m->e[s].hand == a_hand) { a_side = s; return true; }
    return false;
}

bool EyeCentres(RE::Actor* a, float a_out[2][3])
{
    if (!a) return false;
    Rods rd;
    if (!MakeRods(a, rd)) return false;
    for (int s = 0; s < 2; ++s)
        for (int i = 0; i < 3; ++i) a_out[s][i] = (rd.wa[s][i] + rd.wb[s][i]) * 0.5f;
    return std::isfinite(a_out[0][0] + a_out[0][1] + a_out[0][2] + a_out[1][0] + a_out[1][1] + a_out[1][2]);
}

void CumEye(std::uint32_t a_fid, int a_side, float a_holdS)
{
    if (!a_fid || !(a_holdS > 0.f) || !std::isfinite(a_holdS)) return;
    const auto now  = Clock::now();
    const bool many = MouthMany::On();
    if (!g_cumEye.Put(a_fid, a_side, now + std::chrono::milliseconds(static_cast<long long>(a_holdS * 1000.f + 0.5f)), now, many)) {
        if (!g_cumEyeFullSaid) {
            g_cumEyeFullSaid = true;
            logger::info("EYE CUM {:08X} side {}: {} eyes are held by drops already - this one is not kept (said once) [mouthGateMany 1]", a_fid, a_side & 1, 2 * MouthManyRule::kSlots);
        }
        return;
    }
    logger::info("EYE CUM {:08X} side {}: his drop in her eye - held shut {:.1f} s (applied while she is the NPC the mouth gate tracks; eyeTouch {}) [hsOCumEyeS {:.1f}]{}", a_fid,
                 a_side & 1, a_holdS, ObjectHold::EyeTouchOn() ? 1 : 0, a_holdS,
                 many ? " | B125 mouthGateMany 1: HER own eye read applies it while she stands within mouthGateRadiusU" : "");
}
}
