// SceneGate.cpp - who is in an OStim or SexLab scene
#include "PCH.h"
#include "SceneGate.h"
#include "HandBox.h"
#include "PpbApi.h"
#include "DressGate.h"
#include "Tuning.h"

#include <atomic>
#include <cmath>
#include <mutex>
#include <unordered_map>
#ifndef NOMINMAX
#   define NOMINMAX
#endif
#include <Windows.h>

namespace logger = SKSE::log;

namespace SceneGate {
    namespace {
        struct Entry { bool in{ false }; bool known{ false }; std::uint32_t epoch{ 0 }; };
        std::mutex                               g_mx;
        std::unordered_map<std::uint32_t, Entry> g_cache;
        std::atomic<std::uint32_t>               g_epoch{ 1 };

        bool KeyOn(float a_v) { return std::isnan(a_v) ? true : a_v >= 0.5f; }

        struct Forms { RE::TESFaction* ostim{ nullptr }; RE::TESFaction* sexlab{ nullptr }; bool resolved{ false }; };
        const Forms& F() {
            static Forms s_f;
            if (!s_f.resolved)
                if (auto* dh = RE::TESDataHandler::GetSingleton()) {
                    s_f.ostim    = dh->LookupForm<RE::TESFaction>(0xECA, "OStim.esp");
                    s_f.sexlab   = dh->LookupForm<RE::TESFaction>(0xE50F, "SexLab.esm");
                    s_f.resolved = true;
                    logger::info("SCENEGATE: scene factions - OStim 'OStimActorCountFaction' (OStim.esp 0xECA) {}, SexLab 'SexLabAnimatingFaction' (SexLab.esm 0xE50F) {} | "
                                 "scenePerActor {:.0f}, scenePlayerOwn {:.0f}, hbScene {:.0f}, genBendScene {:.0f}, sdmSceneLet {:.0f}",
                                 s_f.ostim ? "FOUND" : "absent", s_f.sexlab ? "FOUND" : "absent", ObjectHold::g_tune.scenePerActor, ObjectHold::g_tune.scenePlayerOwn,
                                 ObjectHold::g_tune.hbScene, ObjectHold::g_tune.genBendScene, ObjectHold::g_tune.sdmSceneLet);
                }
            return s_f;
        }

        void Ranks(RE::Actor* a, int& o, int& s) {
            const Forms& f  = F();
            const bool   pc = a->IsPlayerRef();
            o = f.ostim ? a->GetFactionRank(f.ostim, pc) : -1;
            s = f.sexlab ? a->GetFactionRank(f.sexlab, pc) : -1;
        }
        bool PpaLoaded() {
            static const bool s_ppa = ::GetModuleHandleW(L"AccuratePenetration.dll") != nullptr;
            return s_ppa;
        }
    }

    bool PerActorOn() { return KeyOn(ObjectHold::g_tune.scenePerActor); }
    bool PlayerOwnOn() { return KeyOn(ObjectHold::g_tune.scenePlayerOwn); }
    std::uint32_t Epoch() { return g_epoch.load(std::memory_order_relaxed); }

    bool InScene(RE::Actor* a) {
        if (!a) return true;
        if (!HandBox::IsSceneSuspended()) return false;
        const std::uint32_t id = a->GetFormID();
        const std::uint32_t ep = g_epoch.load(std::memory_order_relaxed);
        {
            std::lock_guard<std::mutex> g(g_mx);
            if (auto it = g_cache.find(id); it != g_cache.end() && it->second.known && it->second.epoch == ep) return it->second.in;
        }

        const bool excluded = PpbApi::IsExcludedActor(a);
        int        o = -1, s = -1;
        if (!excluded) Ranks(a, o, s);
        const bool in = excluded || RankSaysScene(o, s);
        bool       said = false;
        {
            std::lock_guard<std::mutex> g(g_mx);
            if (g_cache.size() > 512) g_cache.clear();
            Entry& e = g_cache[id];
            said     = e.known && e.in == in;
            e        = Entry{ in, true, ep };
        }
        if (!said) {
            const char* nm = a->GetDisplayFullName();
            if (excluded)
                logger::info("SCENEGATE {:08X} '{}': counted as IN a scene (fail closed: the young / unread exclusion) - every part of hers that asks stands down", id, nm ? nm : "");
            else if (in)
                logger::info("SCENEGATE {:08X} '{}': IN an OStim / SexLab scene (OStim rank {}, SexLab rank {}) - her parts stand down, PPA / OStim / SexLab own her", id,
                             nm ? nm : "", o, s);
            else
                logger::info("SCENEGATE {:08X} '{}': NOT in a scene (a scene runs elsewhere: OStim rank {}, SexLab rank {}) - her parts stay", id, nm ? nm : "", o, s);
        }
        return in;
    }

    bool ActorStandsDown(RE::Actor* a) {
        const bool g = HandBox::IsSceneSuspended();
        if (!PerActorOn()) return g;
        return StandsDown(true, g, g ? InScene(a) : false);
    }
    bool PlayerStandsDown() {
        const bool g = HandBox::IsSceneSuspended();
        if (!PlayerOwnOn()) return g;
        return StandsDown(true, g, g ? InScene(RE::PlayerCharacter::GetSingleton()) : false);
    }
    bool ExtraActorStandsDown(RE::Actor* a) {
        if (!PerActorOn()) return false;
        const bool g = HandBox::IsSceneSuspended();
        return ExtraStandsDown(true, g, g ? InScene(a) : false);
    }
    bool ButtStandsDown(RE::Actor* a) {
        if (!KeyOn(ObjectHold::g_tune.hbScene) || !PpaLoaded()) return false;
        const bool g = HandBox::IsSceneSuspended();
        return ExtraStandsDown(true, g, g ? InScene(a) : false);
    }
    bool GenBendStandsDown(RE::Actor* a) {
        if (!KeyOn(ObjectHold::g_tune.genBendScene)) return false;
        const bool g = HandBox::IsSceneSuspended();
        return ExtraStandsDown(true, g, g ? InScene(a) : false);
    }
    bool SdmLets(RE::Actor* a) {
        if (!a || !KeyOn(ObjectHold::g_tune.sdmSceneLet)) return false;
        if (PpbApi::IsExcludedActor(a)) return false;
        int o = -1, s = -1;
        Ranks(a, o, s);
        return RankSaysScene(o, s);
    }

    void NoteEdge(bool a_start, int a_depth) {
        const std::uint32_t ep = g_epoch.fetch_add(1, std::memory_order_relaxed) + 1;
        if (PerActorOn()) DressGate::NoteSceneEdge();
        logger::info("SCENEGATE: a scene {} (count {}) - every actor's scene answer is read again at its next ask (edge {}){}", a_start ? "STARTED" : "ENDED", a_depth, ep,
                     PerActorOn() ? "; every woman's clothing read again (the dress gate)" : "");
    }
    void ClearOnLoad() {
        std::lock_guard<std::mutex> g(g_mx);
        g_cache.clear();
        g_epoch.fetch_add(1, std::memory_order_relaxed);
    }
}
