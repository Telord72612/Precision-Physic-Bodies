// YoungRace.cpp - the child guard: who counts as a child although the game does not say so
#include "YoungRace.h"
#include "YoungFile.h"

#include <algorithm>
#include <atomic>
#include <fstream>
#include <functional>
#include <string>
#include <vector>

namespace logger = SKSE::log;

namespace YoungRace {

    namespace {
        std::vector<const RE::TESRace*> g_set;
        std::vector<const RE::TESNPC*>  g_bases;
        std::vector<const RE::BGSVoiceType*> g_voices;
        std::vector<const RE::TESNPC*>  g_named;
        std::atomic<bool>               g_ready{ false };

        std::vector<const RE::TESRace*> g_sizeRaces;
        const RE::TESClass*             g_childClass = nullptr;
        YoungFile::List                 g_file;

        std::atomic<const std::vector<const RE::TESRace*>*> g_late{ nullptr };

        const char* DefiningFile(const RE::TESForm* a_form)
        {
            if (!a_form) return nullptr;
            const std::uint32_t fid = a_form->GetFormID();
            if ((fid >> 24) == 0xFFu) return nullptr;
            auto*       dh    = RE::TESDataHandler::GetSingleton();
            const char* fname = nullptr;
            if ((fid >> 24) == 0xFEu) {
                if (auto* f = dh ? dh->LookupLoadedLightModByIndex(static_cast<std::uint16_t>((fid >> 12) & 0xFFFu)) : nullptr) fname = f->fileName;
            } else if (auto* f = dh ? dh->LookupLoadedModByIndex(static_cast<std::uint8_t>(fid >> 24)) : nullptr)
                fname = f->fileName;
            if (!fname)
                if (const auto* f0 = a_form->GetFile(0)) fname = f0->fileName;
            return fname;
        }

        bool People(const RE::TESRace* a_race)
        {
            if (!a_race) return false;
            const RE::BGSKeywordForm& kf = *a_race;
            for (std::uint32_t i = 0; kf.keywords && i < kf.numKeywords; ++i)
                if (kf.keywords[i] && kf.keywords[i]->GetFormID() == 0x00013794u) return true;
            return false;
        }
        bool OnPpbPath(const RE::TESRace* a_race, const char* a_word1, const char* a_word2)
        {
            for (const auto sex : { RE::SEXES::kFemale, RE::SEXES::kMale }) {
                const char* m = a_race->skeletonModels[sex].GetModel();
                if ((Holds(m, "\\ppb\\") || Holds(m, "/ppb/")) && (!a_word1 || Holds(m, a_word1) || Holds(m, a_word2))) return true;
            }
            return false;
        }
        bool KidSkeleton(const RE::TESRace* a_race) { return OnPpbPath(a_race, "child", "kids"); }
        float RaceSize(const RE::TESRace* a_race) { return (std::min)(a_race->data.height[RE::SEXES::kFemale], a_race->data.height[RE::SEXES::kMale]); }
        Why Judge(const RE::TESRace* a_race)
        {
            if (!a_race) return Why::kNo;
            const char* const df = DefiningFile(a_race);
            const Why         w  = RaceRule(a_race->GetFormEditorID(), a_race->GetFullName(), df, People(a_race), RaceSize(a_race));
            return w != Why::kNo ? w : g_file.Race(a_race->GetFormEditorID(), df) ? Why::kFile : Why::kNo;
        }
        const char* VoiceEd(const RE::BGSVoiceType* a_v) { return a_v ? a_v->GetFormEditorID() : nullptr; }

        std::uint32_t LocalId(const RE::TESForm* a_f)
        {
            const std::uint32_t f = a_f->GetFormID();
            return (f >> 24) == 0xFEu ? (f & 0xFFFu) : (f & 0xFFFFFFu);
        }
        const RE::TESClass* ChildClass()
        {
            if (g_ready.load(std::memory_order_acquire)) return g_childClass;
            const auto* f = RE::TESForm::LookupByID(0x00013279u);
            return f && f->Is(RE::FormType::Class) ? static_cast<const RE::TESClass*>(f) : nullptr;
        }
        float RecordSize(const RE::TESNPC* a_n)
        {
            const auto sex = a_n->actorData.actorBaseFlags.all(RE::ACTOR_BASE_DATA::Flag::kFemale) ? RE::SEXES::kFemale : RE::SEXES::kMale;
            return a_n->race ? a_n->height * a_n->race->data.height[sex] : 0.f;
        }
        Why JudgeNpc(const RE::TESNPC* a_n)
        {
            if (!a_n) return Why::kNo;
            const char* const df = DefiningFile(a_n);
            const char* const ve = VoiceEd(a_n->voiceType);
            const bool        cc = a_n->npcClass && a_n->npcClass == ChildClass(), sw = a_n->race && SizeWord(a_n->race->GetFormEditorID(), a_n->race->GetFullName());
            const Why         w  = RecordRule(ve, df, LocalId(a_n), (cc || sw) && People(a_n->race), cc, sw, sw ? RecordSize(a_n) : 1.f);
            return w != Why::kNo ? w : g_file.Npc(ve, df, LocalId(a_n), (a_n->GetFormID() >> 24) == 0xFEu) ? Why::kFile : Why::kNo;
        }
        const char* WhyText(Why a_w)
        {
            switch (a_w) {
            case Why::kChildName: return "\"child\" in its name";
            case Why::kTeenName:  return "\"teen\" in its name";
            case Why::kPlugin:    return "a listed plugin";
            case Why::kVoice:     return "a child's voice";
            case Why::kNpc:       return "listed by hand";
            case Why::kRace:      return "listed by hand";
            case Why::kFlag:      return "the game's Child flag";
            case Why::kWord:      return "SexLab's words for young races";
            case Why::kClass:     return "the game's class \"Child\"";
            case Why::kFile:      return "a line of PPB_ChildGuard.ini";
            case Why::kKidSkeleton: return "one of PPB's child skeletons";
            default:              return "-";
            }
        }

        void ReadFile()
        {
            constexpr const char* kPath = "Data/SKSE/Plugins/PPB_ChildGuard.ini";
            std::ifstream f(kPath);
            if (!f) { logger::info("CHILDGUARD FILE: no PPB_ChildGuard.ini - PPB's own rules alone"); return; }
            std::string line;
            int         no = 0;
            while (std::getline(f, line)) {
                ++no;
                if (!g_file.Take(YoungFile::Parse(line)))
                    logger::warn("CHILDGUARD FILE: line {} of PPB_ChildGuard.ini is not understood and does nothing: '{}' (race = / npc = / plugin = / voice = ; the file can only ADD somebody)", no, line);
            }
            logger::info("CHILDGUARD FILE: PPB_ChildGuard.ini adds {} race(s), {} NPC(s), {} plugin(s), {} voice(s) | {} line(s) not understood", g_file.races.size(), g_file.npcs.size(),
                         g_file.plugins.size(), g_file.voices.size(), g_file.bad);
        }
    }

    void BuildAtLoad()
    {
        if (g_ready.load(std::memory_order_acquire)) return;
        auto* dh = RE::TESDataHandler::GetSingleton();
        if (!dh) { logger::warn("CHILDGUARD: no TESDataHandler - no list; the rule is asked per race"); return; }
        ReadFile();
        g_childClass = ChildClass();
        if (!g_childClass) logger::warn("CHILDGUARD: the game's class \"Child\" (Skyrim.esm 013279) was not found - that test is blind, every other one stands");
        int nRaces = 0, nFlag = 0;
        int by[16]{};
        std::vector<const RE::TESRace*> v;
        for (auto* rc : dh->GetFormArray<RE::TESRace>()) {
            if (!rc) continue;
            ++nRaces;
            const bool flag = rc->IsChildRace();
            nFlag += flag ? 1 : 0;
            const Why w = Judge(rc);
            if (w == Why::kNo && !flag && SizeWord(rc->GetFormEditorID(), rc->GetFullName())) g_sizeRaces.push_back(rc);
            if (w == Why::kNo) continue;
            v.push_back(rc);
            if (flag) continue;
            const char* ed = rc->GetFormEditorID();
            const char* fm = rc->skeletonModels[RE::SEXES::kFemale].GetModel();
            const char* df = DefiningFile(rc);
            logger::info("CHILDGUARD: race {} ({:08X}, {}) has NO Child flag but is young ({}) -> treated as a child: no adult skeleton, no Havok body part | skeleton '{}'",
                         ed && *ed ? ed : "?", rc->GetFormID(), df ? df : "?", WhyText(w), fm ? fm : "?");
        }
        std::vector<const RE::TESNPC*> nb, nl;
        std::vector<const RE::BGSVoiceType*> vt;
        for (auto* t : dh->GetFormArray<RE::BGSVoiceType>())
            if (t && (ChildVoice(VoiceEd(t)) || YoungFile::List::In(g_file.voices, VoiceEd(t)))) vt.push_back(t);
        int nOnAdult = 0;
        for (auto* n : dh->GetFormArray<RE::TESNPC>()) {
            const Why w = JudgeNpc(n);
            if (w == Why::kNo) continue;
            nb.push_back(n);
            ++by[static_cast<int>(w) & 15];
            if (w == Why::kNpc || w == Why::kPlugin || w == Why::kFile) nl.push_back(n);
            const auto* rc = n->GetRace();
            if (!rc || rc->IsChildRace() || Judge(rc) != Why::kNo) continue;
            ++nOnAdult;
            const char* re = rc->GetFormEditorID();
            const char* nm = n->GetFullName();
            const char* df = DefiningFile(n);
            logger::info("CHILDGUARD: NPC '{}' ({:08X}, {}) is a child on race {} ({}) -> treated as a child: no Havok body part, no adult path",
                         nm && *nm ? nm : "?", n->GetFormID(), df ? df : "?", re && *re ? re : "?", WhyText(w));
        }
        std::sort(nb.begin(), nb.end(), std::less<const RE::TESNPC*>{});
        std::sort(v.begin(), v.end(), std::less<const RE::TESRace*>{});
        std::sort(vt.begin(), vt.end(), std::less<const RE::BGSVoiceType*>{});
        std::sort(g_sizeRaces.begin(), g_sizeRaces.end(), std::less<const RE::TESRace*>{});
        const auto nVoices = vt.size();
        const auto nYoung = v.size();
        const auto nBases = nb.size();
        g_set   = std::move(v);
        g_bases = std::move(nb);
        g_named = std::move(nl);
        g_voices = std::move(vt);
        g_ready.store(true, std::memory_order_release);
        logger::info("PPB FEATURES: child guard = ON (always)  |  {} race record(s) read, {} with the Child flag, {} young by name or plugin | {} NPC record(s) young by voice / plugin / hand, {} of them on an "
                     "adult or creature race | {} child voice type(s)",
                     nRaces, nFlag, nYoung, nBases, nOnAdult, nVoices);
        logger::info("CHILDGUARD: of the NPC records: {} by a child's voice, {} by hand, {} by plugin, {} by the class \"Child\" (most of them on a child race too), {} by SexLab's words (size), {} by PPB_ChildGuard.ini | never "
                     "asked: anybody's own name, and nobody is called a child or an adult for the size alone", by[static_cast<int>(Why::kVoice)], by[static_cast<int>(Why::kNpc)],
                     by[static_cast<int>(Why::kPlugin)], by[static_cast<int>(Why::kClass)], by[static_cast<int>(Why::kWord)], by[static_cast<int>(Why::kFile)]);
        if (!nVoices) logger::warn("CHILDGUARD: no child voice type found (the vanilla FemaleChild / MaleChild should be here) - the voice half is blind");
    }

    bool Is(const RE::TESRace* a_race)
    {
        if (!a_race) return false;
        if (!g_ready.load(std::memory_order_acquire)) return Judge(a_race) != Why::kNo;
        if (std::binary_search(g_set.begin(), g_set.end(), a_race, std::less<const RE::TESRace*>{})) return true;
        const auto* late = g_late.load(std::memory_order_acquire);
        return late && std::binary_search(late->begin(), late->end(), a_race, std::less<const RE::TESRace*>{});
    }

    void OnSkeletonsMapped()
    {
        auto* dh = RE::TESDataHandler::GetSingleton();
        if (!dh || g_late.load(std::memory_order_acquire)) return;
        auto* v = new std::vector<const RE::TESRace*>;
        int   nKid = 0;
        for (auto* rc : dh->GetFormArray<RE::TESRace>()) {
            if (!rc) continue;
            const bool kid = KidSkeleton(rc);
            nKid += kid ? 1 : 0;
            if (rc->IsChildRace() || Is(rc)) continue;
            const bool word = !kid && !People(rc) && OnPpbPath(rc, nullptr, nullptr) && OtherWords(rc->GetFormEditorID(), rc->GetFullName(), RaceSize(rc));
            if (!kid && !word) continue;
            v->push_back(rc);
            const char* ed = rc->GetFormEditorID();
            const char* df = DefiningFile(rc);
            logger::info("CHILDGUARD: race {} ({:08X}, {}) stands on {} -> treated as a child", ed && *ed ? ed : "?", rc->GetFormID(), df ? df : "?",
                         kid ? "one of PPB's child skeletons without the Child flag" : "a PPB skeleton and its name is one of SexLab's words for young races");
        }
        std::sort(v->begin(), v->end(), std::less<const RE::TESRace*>{});
        g_late.store(v, std::memory_order_release);
        logger::info("CHILDGUARD: after PPB's race map: {} race(s) on PPB's child skeletons, {} race(s) added to the guard by it", nKid, v->size());
    }

    namespace {

        bool RecordYoung(const RE::TESNPC* a_n)
        {
            if (Is(a_n->race)) return true;
            if (!g_ready.load(std::memory_order_acquire)) return JudgeNpc(a_n) != Why::kNo;
            if (std::binary_search(g_bases.begin(), g_bases.end(), a_n, std::less<const RE::TESNPC*>{})) return true;
            const RE::BGSVoiceType* vt = a_n->voiceType;
            if (vt && std::binary_search(g_voices.begin(), g_voices.end(), vt, std::less<const RE::BGSVoiceType*>{})) return true;

            if (g_childClass && a_n->npcClass == g_childClass && People(a_n->race)) return true;
            return !g_sizeRaces.empty() && std::binary_search(g_sizeRaces.begin(), g_sizeRaces.end(), static_cast<const RE::TESRace*>(a_n->race), std::less<const RE::TESRace*>{}) &&
                   People(a_n->race) && !(RecordSize(a_n) >= kSmall);
        }
        bool RunTime(const RE::TESForm* a_f) { return (a_f->GetFormID() >> 24) == 0xFFu; }

        const RE::TESNPC* MadeFromYoung(RE::Actor* a_actor, const RE::TESNPC* a_base)
        {
            constexpr int     kMax = 32;
            const RE::TESNPC* q[kMax];
            int               n   = 0;
            auto              add = [&](const RE::TESForm* a_f) {
                const auto* r = a_f && a_f->Is(RE::FormType::NPC) ? static_cast<const RE::TESNPC*>(a_f) : nullptr;
                if (!r || n >= kMax) return;
                for (int i = 0; i < n; ++i)
                    if (q[i] == r) return;
                q[n++] = r;
            };
            add(a_base);
            if (a_actor && RunTime(a_base))
                if (const auto* x = a_actor->extraList.GetByType<RE::ExtraLeveledCreature>()) {
                    add(x->originalBase);
                    add(x->templateBase);
                }
            for (int i = 0; i < n; ++i) {
                if (RecordYoung(q[i]) || (i && q[i]->race && q[i]->race->IsChildRace())) return q[i];
                add(q[i]->faceNPC);
                if (RunTime(q[i])) add(q[i]->baseTemplateForm);
            }
            if (RunTime(a_base) && g_ready.load(std::memory_order_acquire))
                for (const auto* l : g_named)
                    if (CopyOf(a_base->race, a_base->voiceType, a_base->GetFullName(), l->race, l->voiceType, l->GetFullName())) return l;
            return nullptr;
        }

        void SayMadeFrom(const RE::TESNPC* a_base, const RE::TESNPC* a_from)
        {
            static std::atomic<std::uint32_t> s_said[32]{};
            const std::uint32_t               id = a_base->GetFormID();
            for (auto& s : s_said) {
                std::uint32_t v = 0;
                if (s.compare_exchange_strong(v, id)) {
                    const char* nm = a_base->GetFullName();
                    const char* df = DefiningFile(a_from);
                    logger::info("CHILDGUARD: '{}' - her record {:08X} was made from {:08X} ({}), a child -> treated as a child: no Havok body part, no adult path (B110)", nm && *nm ? nm : "?", id,
                                 a_from->GetFormID(), df ? df : "?");
                    return;
                }
                if (v == id) return;
            }
        }
    }

    const char* WhyActor(RE::Actor* a_actor)
    {
        if (!a_actor) return nullptr;
        auto*      base = a_actor->GetActorBase();
        const auto race = [](const RE::TESRace* rc) -> const char* {
            if (!rc) return nullptr;
            if (rc->IsChildRace()) return WhyText(Why::kFlag);
            if (!Is(rc)) return nullptr;
            const Why w = Judge(rc);
            return WhyText(w != Why::kNo ? w : KidSkeleton(rc) ? Why::kKidSkeleton : Why::kWord);
        };
        if (const char* t = race(base ? base->GetRace() : nullptr)) return t;
        if (const char* t = race(a_actor->GetRace())) return t;
        if (!base || a_actor->IsPlayerRef()) return nullptr;
        const auto* from = MadeFromYoung(a_actor, base);
        if (!from) return nullptr;
        if (const char* t = race(from->race)) return t;
        const Why w = JudgeNpc(from);
        return w != Why::kNo ? WhyText(w) : "what her record was made from";
    }

    bool IsActor(RE::Actor* a_actor)
    {
        if (!a_actor || a_actor->IsPlayerRef()) return false;
        auto* base = a_actor->GetActorBase();
        if (base) {
            if (const auto* from = MadeFromYoung(a_actor, base)) {
                if (from != base) SayMadeFrom(base, from);
                return true;
            }
        }
        return Is(a_actor->GetRace());
    }
    bool IsRecord(const RE::TESNPC* a_n)
    {
        if (!a_n) return true;
        if (a_n->race && a_n->race->IsChildRace()) return true;
        return MadeFromYoung(nullptr, a_n) != nullptr;
    }

}
