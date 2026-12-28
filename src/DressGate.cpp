// DressGate.cpp - closes an NPC's openings to touch while she is dressed
#include "PCH.h"
#include "DressGate.h"
#include "CapsuleDescriptor.h"
#include "DeviceGesture.h"
#include "PpbApi.h"
#include "Tuning.h"

#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <functional>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>

namespace logger = SKSE::log;

namespace DressGate {

    namespace {
        namespace CD = CapsuleDescriptor;

        struct Written {
            int   child{ -1 };
            float dzU{ 0.f };
            float az{ 0.f }, bz{ 0.f };
        };
        struct State {
            bool        known{ false };
            bool        famSeen{ false };
            bool        dirty{ false };
            bool        vag{ false };
            bool        anal{ false };
            bool        roof{ false };
            std::int8_t applied{ -1 };
            unsigned    appliedEpoch{ 0 };
            int         attempt{ -1 };
            bool        bvdDue{ false };
            Written     w[4];
            std::size_t said{ 0 };
            RE::TESObjectARMO* cover{ nullptr };
            RE::TESObjectARMO* belt{ nullptr };
        };
        std::unordered_map<std::uint32_t, State> g_state;
        std::mutex                               g_markMx;
        std::unordered_set<std::uint32_t>        g_marks;
        std::atomic<bool>                        g_anyMark{ false };
        std::atomic<bool>                        g_sceneEdge{ false };
        unsigned                                 g_epoch = 1;
        struct KnobSeen {
            bool  init{ false };
            bool  on{ false };
            float drop{ 0.f };
            float dropL{ 0.f };
        } g_knobs;

        int Key(bool a_roof, unsigned a_epoch) { return static_cast<int>((a_epoch << 1) | (a_roof ? 1u : 0u)); }

        bool TrulyDead(RE::Actor* a)
        {
            const auto l = a->GetLifeState();
            return l == RE::ACTOR_LIFE_STATE::kDead || l == RE::ACTOR_LIFE_STATE::kDying;
        }

        struct SceneForms {
            bool             resolved{ false };
            RE::TESFaction*  ostim{ nullptr };
            RE::TESFaction*  sexlab{ nullptr };
        };
        SceneForms& Forms()
        {
            static SceneForms s_f;
            if (!s_f.resolved) {
                auto* dh = RE::TESDataHandler::GetSingleton();
                if (dh) {
                    s_f.ostim    = dh->LookupForm<RE::TESFaction>(0xECA, "OStim.esp");
                    s_f.sexlab   = dh->LookupForm<RE::TESFaction>(0xE50F, "SexLab.esm");
                    s_f.resolved = true;
                }
            }
            return s_f;
        }

        void KnobWatch()
        {
            const bool  on = ObjectHold::DressGateOn();
            const float d  = ObjectHold::DressGateDropU();
            const float dl = ObjectHold::DressGateDropLegacyU();
            if (g_knobs.init && on == g_knobs.on && d == g_knobs.drop && dl == g_knobs.dropL) return;
            const bool first = !g_knobs.init;
            g_knobs.init  = true;
            g_knobs.on    = on;
            g_knobs.drop  = d;
            g_knobs.dropL = dl;
            if (first) return;
            ++g_epoch;
            for (auto& [id, s] : g_state) s.dirty = true;
            logger::info("DRESSGATE knobs: dressGate {} | dressGateDropU {:.2f} u | dressGateDropLegacyU {:.2f} u -> every NPC is read "
                         "again; a lowered pair is dressed again at the new drop", on ? 1 : 0, d, dl);
        }

        void DrainMarks()
        {
            if (!g_anyMark.exchange(false)) return;
            if (g_sceneEdge.exchange(false))
                for (auto& [id, s] : g_state) s.dirty = true;
            std::unordered_set<std::uint32_t> m;
            {
                std::lock_guard<std::mutex> g(g_markMx);
                m.swap(g_marks);
            }
            for (const std::uint32_t id : m)
                if (auto it = g_state.find(id); it != g_state.end()) it->second.dirty = true;
        }

        bool FamilyHasRoof(const CD::FamilyDesc* a_fam)
        {
            if (!a_fam) return false;
            const CD::SlotDesc& sd = a_fam->slots[11];
            for (int c = 0; sd.children && c < sd.count; ++c)
                if (sd.children[c].flags & CD::kDressGate) return true;
            return false;
        }

        std::string AndKeywords(RE::TESObjectARMO* a_armo)
        {
            std::string out;
            if (!a_armo) return out;
            int n = 0;
            for (std::uint32_t i = 0; i < a_armo->GetNumKeywords() && n < 6; ++i) {
                auto kw = a_armo->GetKeywordAt(i);
                if (!kw || !*kw) continue;
                const char* e = (*kw)->GetFormEditorID();
                if (!e || _strnicmp(e, "AND_", 4) != 0) continue;
                out += n ? " " : " [";
                out += e;
                ++n;
            }
            if (n) out += "]";
            return out;
        }
        std::string NameOf(RE::TESObjectARMO* a_armo)
        {
            if (!a_armo) return "?";
            const char* n = a_armo->GetName();
            if (n && n[0]) return n;
            char buf[32];
            std::snprintf(buf, sizeof buf, "(unnamed %08X)", a_armo->GetFormID());
            return buf;
        }

        void Read(RE::Actor* a, State& s)
        {
            s.dirty = false;
            if (s.known && TrulyDead(a)) return;
            s.known = true;

            if (a->IsPlayerRef() || PpbApi::IsChildActor(a)) {
                s.vag = s.anal = s.roof = false;
                s.cover = s.belt = nullptr;
                s.famSeen = true;
                return;
            }
            const bool on = ObjectHold::DressGateOn();
            const CD::FamilyDesc* fam = CD::DescOf(a);
            s.famSeen = fam != nullptr;
            const bool male    = fam && fam->sex == 'M';
            const bool famRoof = FamilyHasRoof(fam);
            const int  priv    = ObjectHold::PrivateShapesLevel();
            DeviceGesture::PelvisCover pc{};
            int rankO = -1, rankS = -1;
            if (on) {
                DeviceGesture::ReadPelvisCover(a, pc);
                const SceneForms& f = Forms();
                const bool isPc = a->IsPlayerRef();
                if (f.ostim)  rankO = a->GetFactionRank(f.ostim, isPc);
                if (f.sexlab) rankS = a->GetFactionRank(f.sexlab, isPc);
            }
            const bool scene = rankO >= 0 || rankS >= 1;
            const bool vag   = on && !scene && (pc.cover != nullptr || (pc.belt && !pc.beltPermitsVaginal));
            const bool anal  = on && !scene && (pc.cover != nullptr || (pc.belt && !pc.beltPermitsAnal));
            const bool physOk = famRoof && priv > 0;
            s.vag  = vag;
            s.anal = anal;
            s.roof = physOk && vag && anal;
            s.cover = pc.cover;
            s.belt  = pc.belt;

            if (!on && s.said == 0) return;
            if (!fam) return;
            std::string cover;
            if (pc.cover)
                cover = fmt::format("covered by '{}' slot {}{}", NameOf(pc.cover), pc.coverSlot, AndKeywords(pc.cover));
            else
                cover = "nothing but devices on 32 / 49 / 52";
            if (pc.belt)
                cover += fmt::format(" + belt '{}' permits {}", NameOf(pc.belt),
                                     pc.beltPermitsVaginal && pc.beltPermitsAnal ? "vaginal + anal"
                                     : pc.beltPermitsVaginal                     ? "vaginal"
                                     : pc.beltPermitsAnal                        ? "anal"
                                                                                 : "neither");
            std::string sceneTxt;
            if (rankO >= 0) sceneTxt = fmt::format("OStim, OStimActorCountFaction rank {}", rankO);
            if (rankS >= 1) sceneTxt += fmt::format("{}SexLab, SexLabAnimatingFaction rank {}", sceneTxt.empty() ? "" : " + ", rankS);
            std::string roof;
            if (!physOk) {
                const char* why = !fam      ? "an unknown capsule layout"
                                : male      ? "a man"
                                : !famRoof  ? "no dress-gate pair on her skeleton (a legacy beast woman: C32 / C33 are buried seeds)"
                                            : "privateShapes 0: her ragdoll shapes are shared, a move would reach every NPC on that NIF";
                roof = fmt::format("NO ROOF ({}; touch only{}{})", why, on ? " - " : "", on ? cover : std::string());
                if (on && scene) roof = fmt::format("NO ROOF ({}; touch only - scene: {})", why, sceneTxt);
                if (!on) roof = fmt::format("NO ROOF ({}; dressGate 0)", why);
            } else if (s.roof) {
                roof = fmt::format("DOWN ({})", cover);
            } else if (!on) {
                roof = "UP (dressGate 0: the gate is off)";
            } else if (scene) {
                roof = fmt::format("UP (scene: {}; {})", sceneTxt, cover);
            } else if (!vag && !anal) {
                roof = fmt::format("UP (undressed: {})", cover);
            } else {
                roof = fmt::format("UP (one opening stays open: {})", cover);
            }
            const std::string line = fmt::format("{}: {} | vaginal={} anal={}", fam ? fam->key : "?", roof,
                                                 male ? "-" : (vag ? "closed" : "open"), anal ? "closed" : "open");
            const std::size_t h = std::hash<std::string>{}(line);
            if (h == s.said) return;
            s.said = h;
            const char* nm = a->GetDisplayFullName();
            logger::info("DRESSGATE {:08X} '{}' {}", a->GetFormID(), nm ? nm : "", line);
        }

        State& StateOf(RE::Actor* a)
        {
            KnobWatch();
            DrainMarks();
            State& s = g_state[a->GetFormID()];
            if (!s.known || s.dirty) Read(a, s);
            return s;
        }
        Written* WrittenOf(State& s, int a_child, bool a_make)
        {
            for (auto& w : s.w)
                if (w.child == a_child) return &w;
            if (!a_make) return nullptr;
            for (auto& w : s.w)
                if (w.child < 0) { w.child = a_child; return &w; }
            return &s.w[0];
        }
    }

    void NoteEquip(std::uint32_t a_formId)
    {
        {
            std::lock_guard<std::mutex> g(g_markMx);
            g_marks.insert(a_formId);
        }
        g_anyMark.store(true);
    }

    void NoteProbe(std::uint32_t a_formId)
    {
        if (auto it = g_state.find(a_formId); it != g_state.end()) it->second.dirty = true;
    }

    void NoteSceneEdge()
    {
        g_sceneEdge.store(true);
        g_anyMark.store(true);
    }

    bool Tick(RE::Actor* a_actor)
    {
        if (!a_actor) return false;
        State& s = StateOf(a_actor);
        if (s.applied < 0) return false;
        const bool want  = s.roof;
        const bool stale = (s.applied != (want ? 1 : 0)) || (want && s.appliedEpoch != g_epoch);
        return stale && s.attempt != Key(want, g_epoch);
    }

    void NoteRedressAttempt(RE::Actor* a_actor)
    {
        if (!a_actor) return;
        if (auto it = g_state.find(a_actor->GetFormID()); it != g_state.end()) it->second.attempt = Key(it->second.roof, g_epoch);
    }

    float RoofDropForDress(RE::Actor* a_actor, bool a_legacy)
    {
        if (!a_actor) return 0.f;
        State& s = StateOf(a_actor);
        if (!s.famSeen) Read(a_actor, s);
        const std::int8_t prev = s.applied;
        s.applied      = s.roof ? 1 : 0;
        s.appliedEpoch = g_epoch;
        s.attempt      = Key(s.roof, g_epoch);
        if (s.roof || prev == 1) s.bvdDue = true;
        if (!s.roof) return 0.f;
        return a_legacy ? ObjectHold::DressGateDropLegacyU() : ObjectHold::DressGateDropU();
    }

    void NoteRoofWritten(RE::Actor* a_actor, int a_child, float a_dzU, float a_az, float a_bz)
    {
        if (!a_actor) return;
        State& s = g_state[a_actor->GetFormID()];
        Written* w = WrittenOf(s, a_child, true);
        w->dzU = a_dzU > 0.f ? a_dzU : 0.f;
        w->az  = a_az;
        w->bz  = a_bz;
    }

    bool HeldDrop(RE::Actor* a_actor, int a_child, float a_liveAz, float a_liveBz, float* a_dzOut)
    {
        if (!a_actor) return false;
        auto it = g_state.find(a_actor->GetFormID());
        if (it == g_state.end()) return false;
        const Written* w = WrittenOf(it->second, a_child, false);
        if (!w || !(w->dzU > 0.f)) return false;
        if (!(std::fabs(a_liveAz - w->az) <= 0.05f) || !(std::fabs(a_liveBz - w->bz) <= 0.05f)) return false;
        if (a_dzOut) *a_dzOut = w->dzU;
        return true;
    }

    bool AnyHeld(RE::Actor* a_actor)
    {
        if (!a_actor) return false;
        auto it = g_state.find(a_actor->GetFormID());
        if (it == g_state.end()) return false;
        for (const auto& w : it->second.w)
            if (w.child >= 0 && w.dzU > 0.f) return true;
        return false;
    }

    bool TakeBvdDue(RE::Actor* a_actor)
    {
        if (!a_actor) return false;
        auto it = g_state.find(a_actor->GetFormID());
        if (it == g_state.end() || !it->second.bvdDue) return false;
        it->second.bvdDue = false;
        return true;
    }

    bool RoofDown(RE::Actor* a_actor)
    {
        if (!a_actor) return false;
        auto it = g_state.find(a_actor->GetFormID());
        return it != g_state.end() && it->second.roof;
    }

    bool TouchDark(RE::Actor* a_actor, int a_opening)
    {
        if (!a_actor || (a_opening != kVaginal && a_opening != kAnal)) return false;
        if (!ObjectHold::DressGateOn() || !ObjectHold::DressGateTouchOn()) return false;
        const State& s = StateOf(a_actor);
        return a_opening == kVaginal ? s.vag : s.anal;
    }

    const char* ClosedBy(RE::Actor* a_actor, int a_opening)
    {
        if (!TouchDark(a_actor, a_opening)) return nullptr;
        const State& s = g_state[a_actor->GetFormID()];

        if (s.cover) return (s.cover->GetName() && s.cover->GetName()[0]) ? s.cover->GetName() : "her clothing";
        if (s.belt)  return (s.belt->GetName() && s.belt->GetName()[0]) ? s.belt->GetName() : "her chastity belt";
        return "her clothing";
    }

    void ClearOnLoad()
    {
        g_state.clear();
        {
            std::lock_guard<std::mutex> g(g_markMx);
            g_marks.clear();
        }
        g_anyMark.store(false);
    }

    void LogFeatures()
    {
        const SceneForms& f = Forms();
        const bool on = ObjectHold::DressGateOn();
        logger::info("PPB FEATURES: dress gate = {} [PPB_tuning.txt dressGate] | the Inner Pelvic Roof pair drops {:.2f} u (rebuilt, "
                     "dressGateDropU) / {:.2f} u (legacy C32 / C33, dressGateDropLegacyU) while BOTH openings are closed | touch while an "
                     "opening is closed: {} [dressGateTouch] | dressed = a non-device garment on slot 32 / 49 / 52, a DD belt closes what it "
                     "does not permit | scene test PER ACTOR: OStim 'OStimActorCountFaction' (OStim.esp 0xECA) {}, SexLab "
                     "'SexLabAnimatingFaction' (SexLab.esm 0xE50F) {} | privateShapes {}{}",
                     on ? "ON" : "OFF", ObjectHold::DressGateDropU(), ObjectHold::DressGateDropLegacyU(),
                     ObjectHold::DressGateTouchOn() ? "crotch only (its parts and sensors publish nothing)" : "parts stay live",
                     f.ostim ? "FOUND" : "ABSENT", f.sexlab ? "FOUND" : "ABSENT", ObjectHold::PrivateShapesLevel(),
                     ObjectHold::PrivateShapesLevel() > 0 ? "" : " - the pair NEVER moves (shared shapes)");
    }
}
