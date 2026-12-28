// Interop.cpp - HIGGS, VRIK, PLANCK and RaceMenu interfaces
#include "PCH.h"
#include "Interop.h"
#include "HiggsInterface.h"
#include "SKEE.h"        // RaceMenu VR body-morph interface (Body-Scale, 2026-07-14)
#include "Tuning.h"      // ObjectHold::HiggsPokeFix (2026-07-30)
#include "HiggsDropTag.h"

#include <Windows.h>  // GetModuleHandleA
#include <atomic>
#include <cmath>
#include <cstring>
#include <string>
#include <algorithm>
#include <tuple>
#include <vector>
#include "PhysStepsRule.h"

namespace logger = SKSE::log;

namespace {
    Higgs::IHiggsInterface001* g_higgs = nullptr;
    std::atomic<std::uint32_t> g_grabPend[2]{};
    constexpr unsigned int     kHiggsNodeNameBuild = 1101000;
    SKEE::IBodyMorphInterface* g_skeeMorph = nullptr;   // null until AcquireSkee succeeds

    // ── Body-Scale region -> morph key tables (2026-07-14) ──────────────────────────────────
    // GetMorph(actor, name, "OBody") returns the slider value for one morph NAME under the NAKED
    // OBody key ONLY (see GetRegionMorph); here we combine the several NAMES that make up a body
    // region. Antonym ("Small"/"Slim") names are SUBTRACTED so every entry pushes the region's
    // signed deviation the same way (positive = bigger than the zero-slider capsule base).
    // Order matches BodyScale::Region 0..6 (chest,breasts,belly,waist,butt,thighs,upperArms).
    // 2026-07-18 EXTENSION (Report 21, from CBBE Petite's real XML): slim presets slim via sliders
    // the original tables never read — the petite waist/butt were INVISIBLE. Sign rule: sliders
    // whose POSITIVE value means SMALLER go in the INVERTED table; sliders that store negatives
    // for smaller (Belly, ChestWidth, ChestDepth) live in ADDITIVE and carry their own sign.
    // ★ 2026-07-18b VOCABULARY HARVEST: scanned all 117 installed SliderPresets XMLs — the MODERN
    // 3BA volume sliders (BreastsNewSH x194 presets, BreastsGone, ButtClassic, RoundAss, Thigh*
    // Thicc_v2...) were entirely missing, which is why Lydia's O-key preset read ALL-ZERO nets
    // (the auto re-fit pipeline fired correctly; the reads were blind). Shape/position sliders
    // (Height/Gravity/Perkiness/TopSlope/Together/Nipple*/Areola*...) stay excluded on purpose —
    // they move flesh, not volume. Unknown names now surface via the UNMAPPED log line at latch.
    constexpr const char* kRegionAdd[BodyScale::kMorphRegionCount][7] = {
        { "ChestWidth", "BigTorso",  "ChestDepth", nullptr, nullptr, nullptr, nullptr },  // chest
        { "Breasts",    "BreastWidth", "BreastsNewSH", nullptr, nullptr, nullptr, nullptr }, // breasts
        { "BigBelly",   "Belly",     nullptr, nullptr, nullptr, nullptr, nullptr },       // belly ("Belly" additive since 2026-07-16)
        { "Waist",      "ChubbyWaist", "WideWaistLine", "Hips", nullptr, nullptr, nullptr }, // waist (pelvis width rides spine0)
        { "Butt",       "BigButt",   "ButtClassic", "RoundAss", "AppleCheeks", "MuscleButt", nullptr }, // butt
        { "Thighs",     "ThighOutsideThicc_v2", "ThighInsideThicc_v2", "MuscleLegs", nullptr, nullptr, nullptr }, // thighs
        { "Arms",       "MuscleArms", nullptr, nullptr, nullptr, nullptr, nullptr },      // upperArms
    };
    constexpr const char* kRegionInv[BodyScale::kMorphRegionCount][5] = {
        { nullptr, nullptr, nullptr, nullptr, nullptr },   // chest
        { "BreastsSmall", "BreastsSmall2", "BreastsGone", "BreastFlatness2", "BreastFlatness" }, // breasts
        { nullptr, nullptr, nullptr, nullptr, nullptr },   // belly
        { "TummyTuck", "HipNarrow_v2", nullptr, nullptr, nullptr },  // waist
        { "ButtSmall", "ButtPressed_v2", nullptr, nullptr, nullptr },// butt
        { "SlimThighs", "LegsThin", nullptr, nullptr, nullptr },     // thighs
        { nullptr, nullptr, nullptr, nullptr, nullptr },   // upperArms
    };

    // HIGGS hands its interface to other plugins via an SKSE messaging handshake
    // (NOT a DLL export). Dispatch the magic message to "HIGGS"; HIGGS writes a
    // GetApiFunction pointer into our struct, which we call to fetch the iface.
    // Layout matches HiggsPluginAPI::GetHiggsInterface001 (higgsinterface001.cpp):
    //   struct HiggsMessage { void* (*GetApiFunction)(unsigned int); };
    struct HiggsMessage { void* (*GetApiFunction)(unsigned int revisionNumber) = nullptr; };
    constexpr std::uint32_t kHiggsGetInterface = 0xF9279A57u;  // HiggsMessage::kMessage_GetInterface
}

namespace Interop {

    void ApplyHiggsPokeFix(const char* whenTag)
    {
        if (ObjectHold::HiggsPokeFix() < 0.5f) return;
        auto* h = GetHiggs();
        if (!h) return;
        constexpr const char* kKey = "SelectedCloseFingerAnimMaxHandSpeed";
        const double want = -1.0;
        double cur = 0.0;
        const bool gotOk = h->GetSettingDouble(kKey, cur);
        if (gotOk && cur == want) return;                       // already correct — silent
        const bool setOk = h->SetSettingDouble(kKey, want);
        static bool s_logged = false;
        if (!s_logged) {
            s_logged = true;
            if (setOk) {
                logger::info("HIGGS poke fix ({}): {} {} -> {:.1f} via HIGGS's own settings API. "
                             "HIGGS closes the fingers near a grabbable, which defeats PPB's finger "
                             "colliders; -1 keeps the hand open so poking works. Your higgs_vr.ini is "
                             "NOT modified. Set higgsPokeFix 0 in PPB_tuning.txt to leave it alone.",
                             whenTag, kKey,
                             gotOk ? std::to_string(cur) : std::string("<unreadable>"), want);
            } else {
                logger::warn("HIGGS poke fix ({}): SetSettingDouble('{}') FAILED — HIGGS build may not "
                             "expose it. Poking will need the ini set by hand.", whenTag, kKey);
            }
        }
    }

    namespace {
        constexpr unsigned int kHiggsSettingsBuild = 1100400;
        constexpr const char*  kMinFpsKey          = "minPhysicsFrameRate";
        float             g_stepSeen    = -1.f;
        float             g_stepSet     = -1.f;
        double            g_stepOwn     = 0.0;
        bool              g_stepHaveOwn = false;
        std::atomic<bool> g_stepRecheck{ false };
    }

    void HiggsMinPhysFpsOnLoad()
    {
        g_stepRecheck.store(true, std::memory_order_relaxed);
        PhysSteps::NoteLoad();
    }

    void HiggsMinPhysFpsTick()
    {
        const float want = ObjectHold::HiggsMinPhysFps();
        const bool  load = g_stepRecheck.load(std::memory_order_relaxed);
        if (want == g_stepSeen && !load) return;
        if (load) g_stepRecheck.store(false, std::memory_order_relaxed);
        if (want == g_stepSeen && !(g_stepSet > 0.f)) return;
        auto* h = GetHiggs();
        const unsigned int build = h ? h->GetBuildNumber() : 0u;
        const bool         api   = h && build >= kHiggsSettingsBuild;
        if (load && api && g_stepSet > 0.f) {
            double cur = 0.0;
            if (h->GetSettingDouble(kMinFpsKey, cur) && static_cast<float>(cur) != g_stepSet) {
                const bool ok = h->SetSettingDouble(kMinFpsKey, static_cast<double>(g_stepSet));
                double     rb = 0.0;
                const bool rk = h->GetSettingDouble(kMinFpsKey, rb);
                logger::info("HIGGS STEP: minPhysicsFrameRate {} changed under PPB (its ini re-read?) -> set again to {} (set {}, read back {})", cur, g_stepSet, ok,
                             rk ? std::to_string(rb) : std::string("<unreadable>"));
            }
        }
        if (want == g_stepSeen) return;
        g_stepSeen = want;
        if (!api) {
            if (want > 0.f)
                logger::info("HIGGS STEP: higgsMinPhysFps {} not applied: {}", want,
                             !h ? std::string("HIGGS is absent (no interface)")
                                : "HIGGS build " + std::to_string(build) + " has no settings API (slots 38 / 39 came in 1.10.4)");
            return;
        }
        if (want > 0.f) {
            if (!g_stepHaveOwn) {
                double own = 0.0;
                if (!h->GetSettingDouble(kMinFpsKey, own)) {
                    logger::warn("HIGGS STEP: higgsMinPhysFps {} not applied: HIGGS does not know '{}' (build {})", want, kMinFpsKey, build);
                    return;
                }
                g_stepOwn     = own;
                g_stepHaveOwn = true;
            }
            double     fix = -1.0, steps = -1.0, before = 0.0, rb = 0.0;
            const bool fixOk = h->GetSettingDouble("EnableHavokFix", fix);
            if (fixOk && fix == 0.0) {
                logger::info("HIGGS STEP: higgsMinPhysFps {} not applied: HIGGS's EnableHavokFix is 0 - its step-split hook is not installed: no effect", want);
                return;
            }
            const bool stepsOk = h->GetSettingDouble("maxNumPhysicsStepsPerUpdate", steps);
            const bool bOk     = h->GetSettingDouble(kMinFpsKey, before);
            const bool ok      = h->SetSettingDouble(kMinFpsKey, static_cast<double>(want));
            const bool rOk     = h->GetSettingDouble(kMinFpsKey, rb);
            if (ok) g_stepSet = want;
            logger::info("HIGGS STEP: higgsMinPhysFps {} -> HIGGS minPhysicsFrameRate {} -> {} (set {}) | a frame over {:.2f} ms is split into 2 Havok steps (at "
                         "most {}) | EnableHavokFix {} | build {} | HIGGS's own value {} kept for the way back",
                         want, bOk ? std::to_string(before) : std::string("<unreadable>"), rOk ? std::to_string(rb) : std::string("<unreadable>"), ok,
                         1000.0 / static_cast<double>(want), stepsOk ? std::to_string(static_cast<int>(steps)) : std::string("?"),
                         fixOk ? std::to_string(static_cast<int>(fix)) : std::string("?"), build, g_stepOwn);
            return;
        }
        if (g_stepSet > 0.f && g_stepHaveOwn) {
            double     cur = 0.0, rb = 0.0;
            const bool cOk = h->GetSettingDouble(kMinFpsKey, cur);
            const bool ok  = h->SetSettingDouble(kMinFpsKey, g_stepOwn);
            const bool rOk = h->GetSettingDouble(kMinFpsKey, rb);
            logger::info("HIGGS STEP: higgsMinPhysFps -1 -> minPhysicsFrameRate {} -> {} (HIGGS's own value given back; set {})",
                         cOk ? std::to_string(cur) : std::string("<unreadable>"), rOk ? std::to_string(rb) : std::string("<unreadable>"), ok);
            if (ok) g_stepSet = -1.f;
        }
    }

    bool HiggsMinPhysRateInForce(double& a_out)
    {
        a_out  = -1.0;
        auto* h = GetHiggs();
        if (!h || h->GetBuildNumber() < kHiggsSettingsBuild) return false;
        double v = 0.0;
        if (!h->GetSettingDouble(kMinFpsKey, v)) return false;
        a_out = v;
        return true;
    }

    Vrik::IVrikInterface001* g_vrik = nullptr;

    void AcquireVrik()
    {
        if (g_vrik) return;  // idempotent
        if (!::GetModuleHandleA("vrik.dll")) {
            logger::info("PPB VRIK interface=ABSENT (vrik.dll not loaded) - touch-API hand pose "
                         "falls back to box geometry");
            return;
        }
        auto* msging = SKSE::GetMessagingInterface();
        if (!msging) return;
        Vrik::VrikMessage vm;

        msging->Dispatch(Vrik::VrikMessage::kMessage_GetInterface, static_cast<void*>(&vm),
                         sizeof(Vrik::VrikMessage*), "VRIK");
        if (!vm.getApiFunction) { logger::info("PPB VRIK interface=FAILED (no reply)"); return; }
        g_vrik = static_cast<Vrik::IVrikInterface001*>(vm.getApiFunction(1));
        if (g_vrik)
            logger::info("PPB VRIK interface=OK build={} - finger-pose classification live "
                         "(getFingerPos: 0=closed 1=open)", g_vrik->getBuildNumber());
        else
            logger::info("PPB VRIK interface=FAILED (getApiFunction(1) null)");
    }

    void AcquireHiggs()
    {
        if (g_higgs) return;  // idempotent

        if (!::GetModuleHandleA("higgs_vr.dll")) {
            logger::info("PPB HIGGS interface=ABSENT (higgs_vr.dll not loaded) - grab gate falls back to the drift heuristic");

            static bool s_psSaid = false;
            if (!s_psSaid) {
                s_psSaid = true;
                logger::info("PPB FEATURES: physics steps = NOT FIXED for the game world (HIGGS is absent: no interface) - its own stepping "
                             "untouched, nothing written (seat C3 included) | private worlds: none run (PPB's frame code is HIGGS's frame callback)");
            }
            return;
        }
        auto* msging = SKSE::GetMessagingInterface();
        if (!msging) { logger::info("PPB HIGGS interface=FAILED (no SKSE messaging)"); return; }

        HiggsMessage hm;
        msging->Dispatch(kHiggsGetInterface, static_cast<void*>(&hm), sizeof(HiggsMessage*), "HIGGS");
        if (!hm.GetApiFunction) { logger::info("PPB HIGGS interface=FAILED (HIGGS did not respond)"); return; }
        g_higgs = static_cast<Higgs::IHiggsInterface001*>(hm.GetApiFunction(1));
        if (!g_higgs) { logger::info("PPB HIGGS interface=FAILED (GetApiFunction(1) null)"); return; }

        logger::info("PPB HIGGS interface=OK build={} - grab gate live", g_higgs->GetBuildNumber());

        // ── ACTOR-GRAB DIAGNOSTIC (2026-07-28, the severed-head "grab does nothing" hunt) ──
        // Log every HIGGS grab/drop of an ACTOR ref (quiet: object grabs are ignored). This
        // gives a comparison signal: dragging a normal corpse logs GRAB — so if the severed
        // head never logs while corpses do, HIGGS is refusing the head BEFORE the held state
        // (selection/transition), not failing to move it after.
        g_higgs->AddGrabbedCallback([](bool isLeft, RE::TESObjectREFR* refr) {
            if (!refr || !refr->As<RE::Actor>()) return;
            logger::info("HIGGS GRAB [{}] actor {:08X} '{}'", isLeft ? "L" : "R",
                         refr->GetFormID(), refr->GetName());
            g_grabPend[isLeft ? 1 : 0].store(refr->GetFormID(), std::memory_order_relaxed);
        });
        g_higgs->AddDroppedCallback([](bool isLeft, RE::TESObjectREFR* refr) {
            if (!refr || !refr->As<RE::Actor>()) return;
            logger::info("HIGGS DROP [{}] actor {:08X} '{}'", isLeft ? "L" : "R",
                         refr->GetFormID(), refr->GetName());
            HiggsDropTag::NoteDrop(refr, isLeft);
        });
    }

    bool HasHiggs() { return g_higgs != nullptr; }
    Higgs::IHiggsInterface001* GetHiggs() { return g_higgs; }
    Vrik::IVrikInterface001* GetVrik() { return g_vrik; }

    bool IsActorGrabbedByPlayer(RE::Actor* actor)
    {
        auto* h = g_higgs;
        if (!h || !actor) return false;
        for (bool isLeft : { false, true }) {
            if (!h->IsHoldingObject(isLeft)) continue;
            auto* ref = h->GetGrabbedObject(isLeft);
            if (ref && ref->GetFormID() == actor->GetFormID()) return true;
        }
        return false;
    }

    void HiggsGrabNodeTick()
    {
        for (int h = 0; h < 2; ++h) {
            const std::uint32_t id = g_grabPend[h].exchange(0, std::memory_order_relaxed);
            auto* hg = g_higgs;
            if (!id || !hg) continue;
            const bool  left = h == 1;
            const char* side = left ? "L" : "R";
            if (hg->GetBuildNumber() < kHiggsNodeNameBuild) {
                static bool s_said = false;
                if (!s_said) {
                    s_said = true;
                    logger::info("HIGGS GRAB NODE [{}] actor {:08X}: not read - HIGGS build {} (PPB calls GetGrabbedNodeName, slot 40, from build {})", side, id, hg->GetBuildNumber(),
                                 kHiggsNodeNameBuild);
                }
                continue;
            }
            auto* ref = hg->IsHoldingObject(left) ? hg->GetGrabbedObject(left) : nullptr;
            if (!ref || ref->GetFormID() != id) {
                logger::info("HIGGS GRAB NODE [{}] actor {:08X}: no hold of him at PPB's frame (HIGGS dropped him or holds another) - no node", side, id);
                continue;
            }
            const RE::BSFixedString node = hg->GetGrabbedNodeName(left);
            logger::info("HIGGS GRAB NODE [{}] actor {:08X} '{}': HIGGS holds his node '{}'", side, id, ref->GetName() ? ref->GetName() : "", node.c_str() ? node.c_str() : "");
        }
    }

    void AcquireSkee()
    {
        if (g_skeeMorph) return;  // idempotent (mirrors AcquireHiggs)

        // VR SKEE ships as skeevr.dll; the flat/SE build is skee64.dll — check both so the build
        // is correct whichever name this RaceMenu VR install carries.
        if (!::GetModuleHandleA("skee64.dll") && !::GetModuleHandleA("skeevr.dll")) {
            logger::info("PPB SKEE interface=ABSENT (skee not loaded) - Body-Scale falls back to the capsule base");
            return;
        }
        auto* msging = SKSE::GetMessagingInterface();
        if (!msging) { logger::info("PPB SKEE interface=FAILED (no SKSE messaging)"); return; }

        SKEE::InterfaceExchangeMessage msg;
        msging->Dispatch(SKEE::InterfaceExchangeMessage::kExchangeInterface,   // 0x9E3779B9
                         static_cast<void*>(&msg),
                         sizeof(SKEE::InterfaceExchangeMessage*),              // ptr-size, matches AcquireHiggs
                         "skee");
        if (!msg.interfaceMap) { logger::info("PPB SKEE interface=FAILED (skee did not respond)"); return; }

        g_skeeMorph = static_cast<SKEE::IBodyMorphInterface*>(
                          msg.interfaceMap->QueryInterface("BodyMorph"));
        if (!g_skeeMorph) { logger::info("PPB SKEE interface=FAILED (QueryInterface(\"BodyMorph\") null)"); return; }

        logger::info("PPB SKEE interface=OK version={} - Body-Scale morph reads live", g_skeeMorph->GetVersion());
    }

    bool HasSkee() { return g_skeeMorph != nullptr; }
    SKEE::IBodyMorphInterface* GetSkee() { return g_skeeMorph; }

    bool SkeeHasMorphs(RE::Actor* actor)
    {
        return g_skeeMorph && actor && g_skeeMorph->HasMorphs(actor);
    }

    // Net signed morph deviation for one BodyScale::Region (0..6). Morph values exist only AFTER
    // the 3D/skin is applied — tolerate HasMorphs==false by returning the base (0), so the caller
    // skips the region and retries on a later frame rather than baking a wrong ratio.
    float GetRegionMorph(RE::Actor* actor, int region)
    {
        auto* m = g_skeeMorph;
        if (!m || !actor || region < 0 || region >= BodyScale::kMorphRegionCount) return 0.0f;
        if (!m->HasMorphs(actor)) return 0.0f;                       // SKEE.h HasMorphs
        float net = 0.0f;
        // Read the NAKED OBody preset only (morphKey "OBody"), NOT the summed value: GetBodyMorphs sums
        // across ALL SKEE keys, folding OBody's clothed "OClothe" refit into the number, so a dressed NPC
        // reads her CLOTHED shape. OBody writes the naked preset under key "OBody" and the clothed refit
        // under "OClothe"; keying on "OBody" gives the naked body regardless of what she is wearing. A
        // slider with no OBody value returns 0 = at base (correct). Arg order: (actor, morphName, morphKey).
        for (const char* key : kRegionAdd[region]) if (key) net += m->GetMorph(actor, key, "OBody");  // additive names
        for (const char* key : kRegionInv[region]) if (key) net -= m->GetMorph(actor, key, "OBody");  // antonym names
        return net;   // ~0 => at base => caller skips the region
    }

    // ── UNMAPPED-SLIDER DETECTOR (2026-07-18b, the Lydia all-zero lesson) ────────────────────
    // Enumerates every "OBody"-keyed morph on the actor via VisitMorphValues and reports the ones
    // with real values that NO region table knows — the log line that turns "preset reads zero"
    // from a mystery into a copy-paste table extension. Main thread only (called at latch).
    int CollectUnmappedObodyMorphs(RE::Actor* actor, char* out, std::size_t outSz)
    {
        auto* m = g_skeeMorph;
        if (!m || !actor || !out || outSz < 8) return 0;
        struct V : SKEE::IBodyMorphInterface::MorphValueVisitor {
            char*       buf; std::size_t sz, len = 0; int count = 0;
            void Visit(RE::TESObjectREFR*, const char* name, const char* key, float val) override
            {
                if (!name || !key || _stricmp(key, "OBody") != 0) return;
                if (val > -0.05f && val < 0.05f) return;
                for (auto& row : kRegionAdd) for (const char* k : row)
                    if (k && _stricmp(k, name) == 0) return;
                for (auto& row : kRegionInv) for (const char* k : row)
                    if (k && _stricmp(k, name) == 0) return;
                ++count;
                if (len + 40 < sz) {
                    const int n = std::snprintf(buf + len, sz - len, "%s=%.2f ", name, val);
                    if (n > 0) len += static_cast<std::size_t>(n);
                }
            }
        } v;
        v.buf = out; v.sz = outSz; out[0] = 0;
        m->VisitMorphValues(actor, v);
        return v.count;
    }

    std::uint64_t MorphSignature(RE::Actor* actor)
    {
        auto* m = g_skeeMorph;
        if (!m || !actor || !m->HasMorphs(actor)) return 0;
        struct V : SKEE::IBodyMorphInterface::MorphValueVisitor {
            std::vector<std::tuple<std::string, std::string, std::uint32_t>> rows;
            void Visit(RE::TESObjectREFR*, const char* name, const char* key, float val) override
            {
                if (!name || !key || _stricmp(key, "OClothe") == 0) return;
                std::uint32_t bits = 0;
                std::memcpy(&bits, &val, sizeof bits);
                rows.emplace_back(name, key, bits);
            }
        } v;
        m->VisitMorphValues(actor, v);
        if (v.rows.empty()) return 0;
        std::sort(v.rows.begin(), v.rows.end());
        std::uint64_t h   = 14695981039346656037ull;
        const auto    mix = [&h](const void* a_p, std::size_t a_n) {
            const auto* p = static_cast<const unsigned char*>(a_p);
            for (std::size_t i = 0; i < a_n; ++i) {
                h ^= p[i];
                h *= 1099511628211ull;
            }
        };
        const unsigned char z = 0;
        for (const auto& [nm, ky, bits] : v.rows) {
            mix(nm.data(), nm.size());
            mix(&z, 1);
            mix(ky.data(), ky.size());
            mix(&z, 1);
            mix(&bits, sizeof bits);
        }
        return h;
    }

}

namespace Interop {
    namespace {

        double PsTakeKey(double a_inHiggs)
        {
            const double own = (g_stepSet > 0.f && g_stepHaveOwn) ? g_stepOwn : a_inHiggs;
            g_stepSet  = -1.f;
            g_stepSeen = -2.f;
            return own;
        }
        void PsGiveKey() { g_stepSeen = -2.f; }
    }
}

namespace PhysSteps {
    namespace {
        namespace PSR = PhysStepsRule;
        std::atomic<int>           g_mode{ 0 };
        std::atomic<bool>          g_load{ false };
        std::atomic<std::uint32_t> g_steps{ 0 };
        std::atomic<std::uint32_t> g_minBits{ 0xFFFFFFFFu };
        std::atomic<std::uint32_t> g_maxBits{ 0 };
        std::atomic<std::uint64_t> g_dtUs{ 0 };
        std::atomic<int>           g_priv{ 0 };

        std::atomic<float>         g_c3Fps{ 0.f };
        std::atomic<bool>          g_c3Busy{ false };
        std::atomic<std::uint32_t> g_c3Last{ 0 };
        std::atomic<std::uint32_t> g_c3Foreign{ 0 };
        std::atomic<std::uint64_t> g_c3ForeignAll{ 0 };
        std::atomic<std::uint32_t> g_c3ForeignSeen{ 0 };
        std::uint32_t              s_c3Wrote = 0;
        std::atomic<bool>          g_c3Installed{ false };
        std::string                g_c3Why = "its install did not run";

        bool          g_c3Armed       = false;
        float         g_c3FpsSeen     = -1.f;
        bool          g_c3DeadSaid    = false;
        bool          g_c3ForeignSaid = false;
        std::uint32_t g_c3Prev        = 0;
        bool          g_offWait       = false;

        bool          g_said     = false;
        bool          g_on       = false;
        bool          g_failed   = false;
        std::string   g_failWhy;
        bool          g_haveOwn  = false;
        PSR::Own      g_own;
        bool          g_multSet  = false;
        double        g_lineWant = 0.0;
        int           g_modeSeen = -1;
        float         g_oneSeen  = 0.f;
        float         g_ignSaid  = -1.f;
        bool          g_resetSaid = false;
        std::uint32_t g_reset    = 0;
        PSR::Window   g_win;
        PSR::Window   g_all;
        double        g_winS     = 0.0;

        std::uintptr_t Base() { return REL::Module::get().base(); }
        std::uint32_t& CapRef(int a_k) { return *reinterpret_cast<std::uint32_t*>(Base() + (a_k ? PSR::kRvaCapCplx : PSR::kRvaCap)); }
        std::uint32_t  CapRead(int a_k) { return std::atomic_ref<std::uint32_t>(CapRef(a_k)).load(std::memory_order_relaxed); }
        void           CapWrite(int a_k, std::uint32_t a_v) { std::atomic_ref<std::uint32_t>(CapRef(a_k)).store(a_v, std::memory_order_relaxed); }
        float          BitsF(std::uint32_t a_b) { float f; std::memcpy(&f, &a_b, sizeof f); return f; }
        std::string    Num(bool a_ok, double a_v) { return a_ok ? fmt::format("{:g}", a_v) : std::string("<unreadable>"); }
        double         LineFor(float a_one) { return a_one > 0.f ? static_cast<double>(a_one) : PSR::kLineStd; }

        struct LivePort final : PSR::Port {
            Higgs::IHiggsInterface001* h;
            explicit LivePort(Higgs::IHiggsInterface001* a_h) : h(a_h) {}
            std::uint32_t Cap(int a_k) override { return CapRead(a_k); }
            void          SetCap(int a_k, std::uint32_t a_v) override { CapWrite(a_k, a_v); }
            bool          Get(const char* a_key, double& a_v) override { return h->GetSettingDouble(a_key, a_v); }
            bool          Set(const char* a_key, double a_v) override { return h->SetSettingDouble(a_key, a_v); }
        };

        PSR::Probe Read(Higgs::IHiggsInterface001* a_h)
        {
            PSR::Probe p;
            p.higgs = a_h != nullptr;
            p.build = a_h ? a_h->GetBuildNumber() : 0u;
            if (p.higgs && p.build >= PSR::kMinBuild) {
                p.fixOk  = a_h->GetSettingDouble(PSR::kKeyFix, p.fix);
                p.lineOk = a_h->GetSettingDouble(PSR::kKeyLine, p.line);
                p.multOk = a_h->GetSettingDouble(PSR::kKeyMult, p.mult);
            }
            const std::uintptr_t base = Base();
            p.hook = *reinterpret_cast<const std::uint8_t*>(base + PSR::kRvaHook);
            std::memcpy(p.entry, reinterpret_cast<const void*>(base + PSR::kRvaEntry), sizeof p.entry);
            p.cap  = CapRead(0);
            p.capC = CapRead(1);
            return p;
        }

        std::string PrivTxt(float a_one)
        {

            const float       k3    = ObjectHold::PhysStepsThreeBelowFps();
            const std::string three = k3 > 0.f ? fmt::format(", THREE of frame / 3 for a frame over {:.4f} ms (physStepsThreeBelowFps {:g})", 1000.0 / k3 + 1e-3, k3)
                                               : std::string();
            return a_one > 0.f ? fmt::format("2 substeps of frame / 2{}, ONE for a frame of {:.2f} ms or shorter (physStepsOneAboveFps {:g})", three, 1000.0 / a_one, a_one)
                               : "2 substeps of frame / 2" + three;
        }

        std::string C3Feat()
        {
            const float k3 = ObjectHold::PhysStepsThreeBelowFps();
            if (!g_c3Installed.load(std::memory_order_acquire)) return " (no third step: seat C3 NOT installed - " + g_c3Why + ")";
            if (!(k3 > 0.f)) return " (no third step: seat C3 installed, physStepsThreeBelowFps 0 = off = nov6c)";
            return fmt::format(" - below {:g} fps (a frame over {:.4f} ms of game time) THREE steps of frame / 3, seat C3 at 0x5BBAB9 [PPB_tuning.txt "
                               "physStepsThreeBelowFps {:g}]", k3, 1000.0 / k3 + 1e-3, k3);
        }

        void TryOn(const char* a_edge)
        {
            auto*             h = Interop::GetHiggs();
            const PSR::Probe  p = Read(h);
            const float       one = ObjectHold::PhysStepsOneAboveFps();
            const double      want = LineFor(one);

            LivePort          port(h);
            const PSR::Edge   e = PSR::EdgeOn(p, port, want, g_own, g_haveOwn, &Interop::PsTakeKey);
            if (e.pre) {
                const bool fresh = !g_failed || g_failWhy != e.fail;
                g_failed  = true;
                g_failWhy = e.fail;
                if (!g_said)
                    logger::info("PPB FEATURES: physics steps = NOT FIXED for the game world ({}) - its own stepping untouched, nothing written (seat C3 included); "
                                 "higgsMinPhysFps works as at physSteps 0 | private worlds: {} [PPB_tuning.txt physSteps 2]", e.fail, PrivTxt(one));
                else if (fresh)
                    logger::info("PHYS STEPS: {} - NOT FIXED for the game world ({}) - nothing written (seat C3 included); higgsMinPhysFps works as at physSteps 0 | private "
                                 "worlds: {}", a_edge, e.fail, PrivTxt(one));
                g_said = true;
                return;
            }
            g_failed = false;
            g_failWhy.clear();
            const PSR::OnOut& o = e.on;
            if (e.backed) {
                const PSR::OffOut& b = e.back;
                Interop::PsGiveKey();
                g_failed  = true;
                g_failWhy = e.fail;
                logger::warn("{}physics steps = NOT FIXED for the game world ({}) - given back at once: minPhysicsFrameRate {}, HavokMaxTimeComplexMultiplier {}, "
                             "uMaxNumPhysicsStepsPerUpdate {}, Complex {} (read back); higgsMinPhysFps works as at physSteps 0 | private worlds: {}",
                             g_said ? fmt::format("PHYS STEPS: {} - ", a_edge) : std::string("PPB FEATURES: "), e.fail, Num(b.rbLine, b.line1),
                             Num(b.rbMult, b.mult1), b.cap1, b.capC1, PrivTxt(one));
                g_said = true;
                return;
            }
            g_on       = true;
            g_multSet  = o.multSet;
            g_lineWant = want;
            g_oneSeen  = one;
            g_ignSaid  = -1.f;
            const std::string vals = fmt::format("uMaxNumPhysicsStepsPerUpdate {} -> {}, Complex {} -> {}, minPhysicsFrameRate {} -> {}{}, "
                                                 "HavokMaxTimeComplexMultiplier {}{} (each read back)",
                                                 o.cap0, o.cap1, o.capC0, o.capC1, Num(p.lineOk, p.line), Num(o.rbLine, o.line1),
                                                 one > 0.f ? fmt::format(" (physStepsOneAboveFps {:g}: a frame of {:.2f} ms or shorter takes ONE step)", one, 1000.0 / one)
                                                           : std::string(),
                                                 o.multSet ? fmt::format("{:g} -> ", p.mult) : std::string(), Num(o.rbMult, o.mult1));
            if (!g_said)
                logger::info("PPB FEATURES: physics steps = FIXED 2 per frame [PPB_tuning.txt physSteps 2] | game world through HIGGS build {} (EnableHavokFix 1, "
                             "its hook at 0x5BBAEF = E9, 0xDFB3C0 entry untouched): {} | private worlds: {} (sbPrivStepHz not used) | every step = frame / 2{} | "
                             "the drive's counters count {} [physStepsCountFrames {}] | HIGGS's own line {:g} kept for the way back",
                             p.build, vals, PrivTxt(one), C3Feat(), ObjectHold::PhysStepsCountFramesOn() ? "FRAMES" : "drives (as nov6b)",
                             ObjectHold::PhysStepsCountFramesOn() ? 1 : 0, g_own.line);
            else
                logger::info("PHYS STEPS: {} | {} | private worlds: {} | HIGGS's own line {:g} kept for the way back", a_edge, vals, PrivTxt(one), g_own.line);
            g_said = true;
        }

        void TurnOffNow()
        {
            auto* h = Interop::GetHiggs();
            g_on = false;
            if (!h) return;
            LivePort          port(h);
            const PSR::OffOut b = PSR::TurnOff(port, g_own, g_multSet);
            Interop::PsGiveKey();
            logger::info("PHYS STEPS: physSteps 2 -> 0 | minPhysicsFrameRate {} -> {} (set {}), HavokMaxTimeComplexMultiplier {}, uMaxNumPhysicsStepsPerUpdate {} -> {}{}, "
                         "Complex {} -> {}{} (read back) | given back - higgsMinPhysFps and sbPrivStepHz work as in nov6b",
                         Num(b.rb0, b.line0), Num(b.rbLine, b.line1), b.lineOk,
                         b.multSet ? fmt::format("-> {} (set {})", Num(b.rbMult, b.mult1), b.multOk) : fmt::format("{} (never PPB's)", Num(b.rbMult, b.mult1)),
                         b.cap0, b.cap1, b.capBack ? "" : " (not 2 any more: another writer's value left alone)", b.capC0, b.capC1,
                         b.capCBack ? "" : " (not 2 any more: another writer's value left alone)");
            g_multSet = false;
        }

        void KeepOn(bool a_load, bool a_window)
        {
            const std::uint32_t c0 = CapRead(0), c1 = CapRead(1);
            const float         one = ObjectHold::PhysStepsOneAboveFps();

            const bool          c3own  = g_c3Armed || g_c3Busy.load(std::memory_order_acquire);
            const bool          capsOk = c3own || (c0 == PSR::kCapStd && c1 == PSR::kCapStd);
            if (capsOk && one == g_oneSeen && !a_load && !a_window) return;
            if (!capsOk) {
                CapWrite(0, PSR::kCapStd);
                CapWrite(1, PSR::kCapStd);
                ++g_reset;
                if (!g_resetSaid) {
                    g_resetSaid = true;
                    logger::info("PHYS STEPS: the step caps read {} / {} - changed under PPB (another mod?) -> 2 / 2 again (read back {} / {}); every "
                                 "later re-set is counted in the 10 s line", c0, c1, CapRead(0), CapRead(1));
                }
            }
            auto* h = Interop::GetHiggs();
            if (!h) return;
            if (one != g_oneSeen) {
                const double want = LineFor(one);
                double       before = 0.0, rb = 0.0;
                const bool   bOk = h->GetSettingDouble(PhysStepsRule::kKeyLine, before);
                const bool   ok  = h->SetSettingDouble(PhysStepsRule::kKeyLine, want);
                const bool   rOk = h->GetSettingDouble(PhysStepsRule::kKeyLine, rb);
                logger::info("PHYS STEPS: physStepsOneAboveFps {:g} -> {:g} | minPhysicsFrameRate {} -> {} (set {}) | game world + private worlds: {}", g_oneSeen, one,
                             Num(bOk, before), Num(rOk, rb), ok, PrivTxt(one));
                g_oneSeen  = one;
                g_lineWant = want;
            }
            if (a_load || a_window) {
                double     line = 0.0, mult = 0.0;
                const bool lOk = h->GetSettingDouble(PhysStepsRule::kKeyLine, line);
                const bool mOk = h->GetSettingDouble(PhysStepsRule::kKeyMult, mult);
                if (lOk && static_cast<float>(line) != static_cast<float>(g_lineWant)) {
                    const bool ok = h->SetSettingDouble(PhysStepsRule::kKeyLine, g_lineWant);
                    double     rb = 0.0;
                    const bool rOk = h->GetSettingDouble(PhysStepsRule::kKeyLine, rb);
                    ++g_reset;
                    logger::info("PHYS STEPS: HIGGS's minPhysicsFrameRate read {:g} {} - changed under PPB (its ini re-read?) -> {:g} again (set {}, read back {})",
                                 line, a_load ? "after a load" : "at the 10 s check", g_lineWant, ok, Num(rOk, rb));
                }
                if (mOk && mult != 1.0) {
                    const bool ok = h->SetSettingDouble(PhysStepsRule::kKeyMult, 1.0);
                    if (!g_multSet) g_own.mult = mult;
                    g_multSet = g_multSet || ok;
                    ++g_reset;
                    logger::info("PHYS STEPS: HIGGS's HavokMaxTimeComplexMultiplier read {:g} {} - changed under PPB -> 1.0 again (set {})", mult,
                                 a_load ? "after a load" : "at the 10 s check", ok);
                }
            }
        }

        void C3Disarm(const char* a_why)
        {
            if (!g_c3Armed) return;
            g_c3Armed   = false;
            g_c3FpsSeen = -1.f;
            g_c3Fps.store(0.f, std::memory_order_release);
            logger::info("PHYS STEPS C3: OFF ({}) - the seat gives the step caps back 2 / 2 at its next call (main thread, before HIGGS's hook reads them): "
                         "2 steps at every frame rate (nov6c)", a_why);
        }

        void C3Keep()
        {
            const float k3   = ObjectHold::PhysStepsThreeBelowFps();
            const bool  inst = g_c3Installed.load(std::memory_order_acquire);
            if (g_on && inst && k3 > 0.f) {
                if (!g_c3Armed || k3 != g_c3FpsSeen) {
                    logger::info("PHYS STEPS C3: {} | a frame over {:.4f} ms of game time (1 / {:g} s + 1 us: the 1/6-ms grid point {:.3f} ms stays 2) takes THREE "
                                 "Havok steps of frame / 3, every other frame TWO | the seat at 0x5BBAB9 writes both step caps at every call (main thread, right "
                                 "after BSTimer::Update, before HIGGS's hook) | private worlds: the same rule from their own dt",
                                 g_c3Armed ? fmt::format("physStepsThreeBelowFps {:g} -> {:g}", g_c3FpsSeen, k3) : fmt::format("ON [physStepsThreeBelowFps {:g}]", k3),
                                 1000.0 / k3 + 1e-3, k3, 1000.0 / k3);
                    g_c3Fps.store(k3, std::memory_order_release);
                    g_c3Armed   = true;
                    g_c3FpsSeen = k3;
                }
                return;
            }
            if (g_c3Armed) C3Disarm(!g_on ? "the standard does not hold the game world" : !inst ? "the seat is not installed" : "physStepsThreeBelowFps 0");
            if (k3 > 0.f && !inst && !g_c3DeadSaid) {
                g_c3DeadSaid = true;
                logger::info("PHYS STEPS C3: physStepsThreeBelowFps {:g} has no effect on the game world - seat C3 is NOT installed ({}): 2 steps at every frame "
                             "rate (nov6c); the private worlds still follow the knob", k3, g_c3Why);
            }
        }

        void C3SayForeign()
        {
            if (g_c3ForeignSaid || g_c3ForeignAll.load(std::memory_order_relaxed) == 0) return;
            g_c3ForeignSaid = true;
            const std::uint32_t v = g_c3ForeignSeen.load(std::memory_order_relaxed);
            logger::info("PHYS STEPS C3: the step caps read {} / {} at the seat, where it had written {} - changed under PPB (another mod?) -> written again at "
                         "every call of the seat; each one is counted in the 10 s line (foreign cap writes)", (v >> 16) & 0xFFu, (v >> 8) & 0xFFu, v & 0xFFu);
        }

        std::string C3Window(const PSR::Window& a_w, std::uint32_t a_foreign)
        {
            const float       k3 = ObjectHold::PhysStepsThreeBelowFps();
            const std::string st = g_c3Armed ? fmt::format("ON (physStepsThreeBelowFps {:g}: over {:.4f} ms)", g_c3FpsSeen, 1000.0 / g_c3FpsSeen + 1e-3)
                                 : !g_c3Installed.load(std::memory_order_acquire) ? "NOT INSTALLED (" + g_c3Why + ")"
                                 : !(k3 > 0.f) ? std::string("off (physStepsThreeBelowFps 0)")
                                               : std::string("not armed (the standard does not hold the game world)");
            return fmt::format("C3 {}: cap 3 set in {} frames, cap 2 in {} | line crossings 2<->3 {} | game steps = C3's cap in {} of {} frames | foreign cap writes {}",
                               st, a_w.c3Set3, a_w.c3Set2, a_w.c3Flips, a_w.c3Match, a_w.c3Frames, a_foreign);
        }

        void SayWindow(int a_mode)
        {
            const PSR::Window& w = g_win;
            const double       fr = w.frames ? static_cast<double>(w.frames) : 1.0;
            double             hr = -1.0;
            const bool         hOk = Interop::HiggsMinPhysRateInForce(hr);
            logger::info("PHYS STEPS (10 s): {} frames, {:.1f} s [physSteps {}: {}] | game world steps per frame 0:{} 1:{} 2:{} 3:{} 4+:{}{} | EXACTLY 2: {:.2f} % | unequal "
                         "two-step frames {} (the engine's race) | step dt min/avg/max {}/{}/{} ms | private worlds frames 2: {} 3: {} other: {} none: {} | caps {}/{}, "
                         "HIGGS line {} [re-set: {}] | {}",
                         w.frames, g_winS, a_mode,
                         a_mode == 2 ? (g_on ? std::string("FIXED 2") : "NOT FIXED (" + g_failWhy + ")") : std::string("off - HIGGS's own line, sbPrivStepHz"),
                         w.b[0], w.b[1], w.b[2], w.b[3], w.b[4],
                         w.b[4] ? fmt::format(" (largest {} steps: a warm start at a load)", w.largest) : std::string(), 100.0 * w.b[2] / fr, w.unequal,
                         w.steps ? fmt::format("{:.3f}", 1000.f * BitsF(w.minBits)) : std::string("-"),
                         w.steps ? fmt::format("{:.3f}", static_cast<double>(w.dtUs) / 1000.0 / w.steps) : std::string("-"),
                         w.steps ? fmt::format("{:.3f}", 1000.f * BitsF(w.maxBits)) : std::string("-"), w.priv2, w.priv3, w.privOther, w.privNone, CapRead(0),
                         CapRead(1), hOk ? fmt::format("{:.1f}", hr) : std::string("<unreadable>"), g_reset,
                         C3Window(w, g_c3Foreign.exchange(0, std::memory_order_relaxed)));
            g_win   = PSR::Window{};
            g_winS  = 0.0;
            g_reset = 0;
        }
    }

    int  FrameMode() { return g_mode.load(std::memory_order_relaxed); }
    int  Private(float a_dt) { return PSR::PrivateSteps(a_dt, ObjectHold::PhysStepsOneAboveFps(), ObjectHold::PhysStepsThreeBelowFps()); }
    std::uint32_t EngineCap() { return CapRead(0); }
    void NoteLoad() { g_load.store(true, std::memory_order_relaxed); }
    void NotePrivate(int a_steps) { g_priv.fetch_or(a_steps == 2 ? 1 : (a_steps == 3 ? 4 : 2), std::memory_order_relaxed); }

    static void C3Foreign(std::uint32_t a_c0, std::uint32_t a_c1, std::uint32_t a_mine)
    {
        g_c3Foreign.fetch_add(1, std::memory_order_relaxed);
        if (g_c3ForeignAll.fetch_add(1, std::memory_order_relaxed) == 0)
            g_c3ForeignSeen.store(((a_c0 & 0xFFu) << 16) | ((a_c1 & 0xFFu) << 8) | (a_mine & 0xFFu), std::memory_order_relaxed);
    }
    void AfterTimer()
    {
        const float fps = g_c3Fps.load(std::memory_order_acquire);
        if (!(fps > 0.f)) {
            if (s_c3Wrote) {
                const std::uint32_t c0 = CapRead(0), c1 = CapRead(1);
                if (c0 == s_c3Wrote) CapWrite(0, PSR::kCapStd);
                if (c1 == s_c3Wrote) CapWrite(1, PSR::kCapStd);
                if (c0 != s_c3Wrote || c1 != s_c3Wrote) C3Foreign(c0, c1, s_c3Wrote);
                s_c3Wrote = 0;
                g_c3Last.store(0, std::memory_order_relaxed);
                g_c3Busy.store(false, std::memory_order_release);
            }
            return;
        }
        const float         g    = *reinterpret_cast<const float*>(Base() + PSR::kRvaGameTime);
        const std::uint32_t want = PSR::ThreeCap(g, fps);
        const std::uint32_t c0 = CapRead(0), c1 = CapRead(1);
        const std::uint32_t mine = s_c3Wrote ? s_c3Wrote : PSR::kCapStd;
        if (c0 != mine || c1 != mine) C3Foreign(c0, c1, mine);
        if (!s_c3Wrote) g_c3Busy.store(true, std::memory_order_release);
        if (c0 != want) CapWrite(0, want);
        if (c1 != want) CapWrite(1, want);
        s_c3Wrote = want;
        g_c3Last.store(want, std::memory_order_relaxed);
    }
    void C3Installed(bool a_ok, const char* a_why)
    {
        if (!a_ok) g_c3Why = a_why ? a_why : "?";
        g_c3Installed.store(a_ok, std::memory_order_release);
    }
    Totals GetTotals()
    {
        const PSR::Window& a = g_all;
        Totals             t;
        t.frames    = a.frames;
        t.b0        = a.b[0];
        t.b1        = a.b[1];
        t.b2        = a.b[2];
        t.b3        = a.b[3];
        t.b4        = a.b[4];
        t.c3Set3    = a.c3Set3;
        t.c3Set2    = a.c3Set2;
        t.c3Flips   = a.c3Flips;
        t.c3Match   = a.c3Match;
        t.c3Frames  = a.c3Frames;
        t.priv2     = a.priv2;
        t.priv3     = a.priv3;
        t.privOther = a.privOther;
        t.privNone  = a.privNone;
        t.c3Foreign = g_c3ForeignAll.load(std::memory_order_relaxed);
        return t;
    }

    void NoteStep(float a_dt)
    {
        g_steps.fetch_add(1, std::memory_order_relaxed);
        std::uint32_t b = 0;
        if (a_dt > 0.f && std::isfinite(a_dt)) std::memcpy(&b, &a_dt, sizeof b);
        for (std::uint32_t m = g_maxBits.load(std::memory_order_relaxed); b > m && !g_maxBits.compare_exchange_weak(m, b, std::memory_order_relaxed);) {}
        for (std::uint32_t m = g_minBits.load(std::memory_order_relaxed); b < m && !g_minBits.compare_exchange_weak(m, b, std::memory_order_relaxed);) {}
        g_dtUs.fetch_add(b ? static_cast<std::uint64_t>(a_dt * 1e6f + 0.5f) : 0u, std::memory_order_relaxed);
    }

    void Tick()
    {
        const int  mode = ObjectHold::PhysStepsMode();
        g_mode.store(mode, std::memory_order_relaxed);
        const bool load = g_load.load(std::memory_order_relaxed);
        if (load) g_load.store(false, std::memory_order_relaxed);

        const std::uint32_t fSteps = g_steps.exchange(0, std::memory_order_relaxed);
        const std::uint32_t fMin   = g_minBits.exchange(0xFFFFFFFFu, std::memory_order_relaxed);
        const std::uint32_t fMax   = g_maxBits.exchange(0, std::memory_order_relaxed);
        const std::uint64_t fUs    = g_dtUs.exchange(0, std::memory_order_relaxed);
        const int           fPriv  = g_priv.exchange(0, std::memory_order_relaxed);
        g_win.Frame(fSteps, fMin, fMax, fUs, fPriv);
        g_all.Frame(fSteps, fMin, fMax, fUs, fPriv);
        const std::uint32_t c3 = g_c3Last.load(std::memory_order_relaxed);
        g_win.C3(c3, g_c3Prev, fSteps);
        g_all.C3(c3, g_c3Prev, fSteps);
        g_c3Prev = c3;
        C3SayForeign();
        const float dt = RE::GetSecondsSinceLastFrame();
        if (dt > 0.f && std::isfinite(dt)) g_winS += dt;
        const bool window = g_winS >= 10.0;
        if (mode == 2) {
            g_offWait = false;
            if (!g_on && (mode != g_modeSeen || (g_failed && load)))
                TryOn(g_modeSeen < 0 ? "the first frame" : (mode != g_modeSeen ? "physSteps 0 -> 2" : "after a load"));
            if (g_on) {
                KeepOn(load, window);
                const float hm = ObjectHold::HiggsMinPhysFps();
                if (hm > 0.f && hm != g_ignSaid) {
                    g_ignSaid = hm;
                    logger::info("PHYS STEPS: higgsMinPhysFps {:g} ignored: physSteps 2 owns HIGGS's minPhysicsFrameRate (it applies at physSteps 0)", hm);
                }
            }
            C3Keep();
        } else {
            if (g_on) {

                C3Disarm("physSteps 2 -> 0");
                if (!g_c3Busy.load(std::memory_order_acquire)) {
                    g_offWait = false;
                    TurnOffNow();
                } else if (!g_offWait) {
                    g_offWait = true;
                    logger::info("PHYS STEPS: physSteps 2 -> 0 waits for seat C3 to give the step caps back 2 / 2 (one main-thread pass) - then the line, "
                                 "the multiplier and the caps go back in nov6c's order");
                }
            }
            g_failed = false;
            g_failWhy.clear();
            if (!g_said) {
                g_said = true;
                logger::info("PPB FEATURES: physics steps = OFF [PPB_tuning.txt physSteps 0] - the game world steps by HIGGS's own line (higgsMinPhysFps {:g}: "
                             "-1 = HIGGS's own), the private worlds by sbPrivStepHz / sbPrivMaxSteps - nov6b's rules", ObjectHold::HiggsMinPhysFps());
            }
        }
        g_modeSeen = mode;
        if (!g_on) Interop::HiggsMinPhysFpsTick();
        if (window) SayWindow(mode);
    }
}
