// PpbCheck.cpp - the self-test at the start of the game and the console command ppbcheck
#include "PCH.h"

#include "PpbCheck.h"
#include "PpbCheckParts.h"

#include "CapFix.h"
#include "CapsuleDescriptor.h"
#include "DismemberGuard.h"
#include "FrameLanes.h"
#include "GameFile.h"
#include "HiggsInterface.h"
#include "Ini.h"
#include "Interop.h"
#include "PcwCheck.h"
#include "PcwRule.h"
#include "PerfSys.h"
#include "PpbApi.h"
#include "Restraint.h"
#include "TestSeq.h"
#include "Tuning.h"
#include "UserSettings.h"
#include "WcBody.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <string>
#include <vector>

namespace logger = SKSE::log;

namespace {
    namespace R  = PpbCheckRule;
    namespace CD = CapsuleDescriptor;
    using Clock  = std::chrono::steady_clock;

    bool                          g_tables = true;
    std::vector<R::HookFact>      g_hooks;
    int                           g_racesFirst = -1;
    std::string                   g_fingerFirst;
    bool                          g_secondDone = false;
    std::uint32_t                 g_tid = 0;
    PpbCheck::Last                g_last;
    std::mutex                    g_skelMx;
    std::vector<std::string>      g_skelSkipped;

    std::mutex                    g_spMx;
    R::Speaker                    g_speaker;
    std::atomic<bool>             g_inWorld{ false };
    std::atomic<bool>             g_busy{ false };

    std::uint32_t                 g_wait = 0;
    bool                          g_waitHim = false, g_waitFull = false;
    std::vector<std::string>      g_fileLines;
    std::atomic<std::uint32_t>    g_askFrom{ 0 };

    int                           g_brkWas = 0;
    bool                          g_testWas = false;
    std::string                   g_testScreen;
    Clock::time_point             g_testAt{};

    std::filesystem::path FilePath() {
        auto dir = SKSE::log::log_directory();
        return dir ? *dir / "PPB_check.txt" : std::filesystem::path();
    }
    bool There(const char* a_rel) {
        const DWORD at = ::GetFileAttributesA(a_rel);
        return at != INVALID_FILE_ATTRIBUTES && !(at & FILE_ATTRIBUTE_DIRECTORY);
    }
    std::string PpbVersion() {
        const auto v = SKSE::PluginDeclaration::GetSingleton()->GetVersion();
        return fmt::format("{}.{}.{}", v.major(), v.minor(), v.patch());
    }

    bool LeadsToPpb(std::uintptr_t a_off) {
        const auto  site = REL::Module::get().base() + a_off;
        const auto* p    = reinterpret_cast<const std::uint8_t*>(site);
        if (p[0] != 0xE8) return false;
        std::int32_t d = 0;
        std::memcpy(&d, p + 1, 4);
        std::uintptr_t to = site + 5 + static_cast<std::intptr_t>(d);
        MEMORY_BASIC_INFORMATION mi{};
        if (!::VirtualQuery(reinterpret_cast<const void*>(to), &mi, sizeof mi) || mi.State != MEM_COMMIT) return false;
        const auto* t = reinterpret_cast<const std::uint8_t*>(to);
        if (t[0] == 0xFF && t[1] == 0x25) {
            std::memcpy(&d, t + 2, 4);
            std::memcpy(&to, reinterpret_cast<const void*>(to + 6 + static_cast<std::intptr_t>(d)), 8);
        }
        HMODULE at = nullptr, me = nullptr;
        ::GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<const char*>(to), &at);
        ::GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<const char*>(&g_tables), &me);
        return at && at == me;
    }
    void ReadHooks() {
        struct Row { std::uintptr_t off; const char* what; const char* loses; bool needed; };
        static constexpr Row k[] = {
            { 0xB266AB, "body drive", "nobody's body is fitted, touched or pushed by PPB", true },
            { 0xA26C05, "heels, first half", "the bodies of people in heels stand too low", false },
            { 0xB268DC, "heels, second half", "people in heels are drawn too high", false },
            { 0xDFB722, "physics step", "PPB cannot count the game's physics steps", false },
            { 0x5E0885, "push walk", "nobody steps back when you push", false },
            { 0x116D362, "walk speed 1", "a pushed person walks at the wrong speed", false },
            { 0x116D39D, "walk speed 2", "a pushed person walks at the wrong speed", false },
            { 0x5BBAB9, "physics clock", "no third physics step below 30 frames per second", false },
        };
        g_hooks.clear();
        for (const auto& r : k) g_hooks.push_back({ r.what, r.loses, r.needed, LeadsToPpb(r.off) });
    }

    bool IsPpbPath(const char* a_m) { return a_m && (std::strstr(a_m, "\\PPB\\") || std::strstr(a_m, "/PPB/")); }
    std::vector<int> ListsOf(const CD::FamilyDesc& d) {
        std::vector<int> o;
        for (const auto* side : { d.slots, d.slotsL })
            for (int i = 0; i < 12; ++i)
                if (side[i].shape == CD::SlotShape::List) o.push_back(side[i].count);
        return o;
    }
    const std::vector<R::Kind>& Kinds() {
        static const std::vector<R::Kind> s = [] {
            std::vector<R::Kind> o;
            for (int f = 1; const auto* d = CD::DescOfFamily(static_cast<CD::Family>(f)); ++f) {
                R::Kind k{ ListsOf(*d), false };
                if (d->key && std::strncmp(d->key, "legacy_", 7) == 0)
                    for (int g = 1; const auto* n = CD::DescOfFamily(static_cast<CD::Family>(g)); ++g)
                        if (n->key && std::strcmp(n->key, d->key + 7) == 0) k.older = true;
                o.push_back(std::move(k));
            }
            return o;
        }();
        return s;
    }
    R::Skel ReadState(const std::string& a_path) {
        std::vector<std::uint8_t> b;
        if (!GameFile::Read("meshes\\" + a_path, b)) return R::Skel::kMissing;
        std::vector<int> lists;
        if (!R::ReadNifLists(b.data(), b.size(), lists)) return R::Skel::kOther;
        std::vector<std::vector<int>> own;
        for (const auto* d : CD::KindsOfPath(a_path)) own.push_back(ListsOf(*d));
        return R::FileState(lists, own, Kinds());
    }
    R::Skel StateOf(const std::string& a_path) {
        static std::map<std::string, R::Skel> s_was;
        const auto [it, fresh] = s_was.try_emplace(a_path, R::Skel::kRight);
        if (fresh) it->second = ReadState(a_path);
        return it->second;
    }
    struct Wearers { int all{ 0 }, women{ 0 }, men{ 0 }; };
    int RacesNow(std::map<std::string, Wearers>* a_files) {
        int   n  = 0;
        auto* dh = RE::TESDataHandler::GetSingleton();
        if (!dh) return 0;
        for (auto* rc : dh->GetFormArray<RE::TESRace>()) {
            if (!rc) continue;
            for (const auto sex : { RE::SEXES::kMale, RE::SEXES::kFemale }) {
                const char* m = rc->skeletonModels[sex].GetModel();
                if (!IsPpbPath(m)) continue;
                ++n;
                if (!a_files) continue;
                Wearers& w = (*a_files)[m];
                ++w.all;
                if (!rc->IsChildRace()) ++(sex == RE::SEXES::kFemale ? w.women : w.men);
            }
        }
        return n;
    }

    void Scripts(std::vector<R::ScriptFact>& a_out) {
        static std::vector<R::ScriptFact> o;
        if (!o.empty()) { a_out = o; return; }
        struct Row { const char* file; const char* words; const char* loses; const char* names[6]; };
        static constexpr Row k[] = {
            { "PPB_DeviceEquip.pex", "PPB's equip script", "your hand cannot put things on people or take them off", { "DoEquip", "DoUnequipDevice", "DoOutfitRecord", "DoHold", "DoRelease", "ReleaseMovement" } },
            { "PPB_Touch.pex", "PPB's touch script", "other mods get no touch, or not all of it", { "GetContactPacked", "GetContactPart", "GetLiveParts", "GetActorFromId" } },
            { "PPB_Native.pex", "PPB's own script", "other mods cannot ask PPB to pause its gestures", { "SetGesturePaused", "UprightActor" } },
            { "PPB_OCumMarks.pex", "PPB's marks script", "your climax leaves no marks on her skin", { "Layers" } },
        };
        for (const auto& r : k) {
            R::ScriptFact             s{ r.words, r.loses };
            std::vector<std::uint8_t> b;
            std::vector<std::string>  names;
            const std::string         path = std::string("Scripts\\") + r.file;
            if (!GameFile::Read(path, b) && !GameFile::ReadLoose(path, b)) s.state = R::Script::kMissing;
            else if (!R::ReadPexNames(b.data(), b.size(), names)) s.state = R::Script::kUnread;
            else
                for (const char* fn : r.names)
                    if (fn && !R::Knows(names, fn)) {
                        s.state = R::Script::kOlder;
                        s.lacks += (s.lacks.empty() ? "" : ", ") + std::string(fn);
                    }
            if (s.state != R::Script::kRight) logger::warn("PPB CHECK: {} = Scripts\\{}: {}", r.words, r.file, s.state == R::Script::kMissing ? "missing" : s.state == R::Script::kUnread ? "not readable" : "does not know " + s.lacks);
            o.push_back(std::move(s));
        }
        a_out = o;
    }

    struct Switch { const char* key; const char* words; bool on; bool def; };
    std::vector<Switch> Switches() {
        return {

            { "bPushShoveTripLegSweep", "push, shove, trip and leg sweep", Ini::FeaturePushShove(), true },
            { "bPush", "push: she steps back", Ini::FeaturePushWalk(), true },
            { "bShove", "shove: she stumbles", Ini::FeaturePushStumble(), true },
            { "bTrip", "trip: she falls down", Ini::FeatureShoveRagdoll(), true },
            { "bLegSweep", "leg sweep", Ini::FeatureFeetLift(), true },
            { "bEquipGesture", "equip gesture", Ini::FeatureEquipGestures(), true },
            { "bKeepOutfit", "she keeps her outfit", Ini::FeatureOutfitGuard(), true },
            { "bCaptiveFix", "captive fix", Ini::FeatureSetDontMoveGuard(), true },
            { "bHeelsFixFollow", "Heels Fix poses", Ini::FeatureHeelsFixFollow(), true },
            { "iBreasts", "Havok breast", Ini::FeatureHavokBreast(), true },
            { "bButt", "Havok butt", Ini::FeatureHavokButt(), true },
            { "bOpenings", "Havok openings", Ini::FeatureHavokOpenings(), true },
            { "bTails", "Havok tail", Ini::FeatureHavokTail(), true },
        };
    }

    struct Door { R::Gate gate; const char* why; };
    Door DoorNow() {
        const PcwCheck::Last l = PcwCheck::LastRun();
        return { R::GateOf(ObjectHold::RigWorldAsked(), l.open, !l.running && l.reason != PcwRule::kRun), PcwRule::ReasonName(l.reason) };
    }

    R::Facts Gather() {
        R::Facts   f;
        const auto dll = [](const char* a_n) { return ::GetModuleHandleA(a_n) != nullptr; };
        const auto mod = [&](const char* a_dll, bool a_iface, unsigned a_build) {
            R::ModFact m;
            m.a     = a_iface ? R::Mod::kOk : (dll(a_dll) ? R::Mod::kSilent : R::Mod::kAbsent);
            m.build = a_build;
            return m;
        };
        f.ppb        = PpbVersion();
        auto* hg     = Interop::GetHiggs();
        auto* vk     = Interop::GetVrik();
        f.higgs      = mod("higgs_vr.dll", hg != nullptr, hg ? hg->GetBuildNumber() : 0u);
        f.planck     = mod("activeragdoll.dll", DismemberGuard::PlanckBuild() != 0u, DismemberGuard::PlanckBuild());
        f.vrik       = mod("vrik.dll", vk != nullptr, vk ? vk->getBuildNumber() : 0u);
        f.skee       = mod(dll("skeevr.dll") ? "skeevr.dll" : "skee64.dll", Interop::HasSkee(), 0u);
        f.higgsSeats = PerfSys::HiggsRegistered();
        f.library    = There("Data/SKSE/Plugins/version-1-4-15-0.csv");
        f.hooks      = g_hooks;
        f.tables     = g_tables;
        f.wcKindsOff = WcBody::DataKindsOff();
        f.mapThere   = There("Data/SKSE/Plugins/PPB_Skeletons_Added_Race.ini");
        std::map<std::string, Wearers> files;
        f.races      = RacesNow(&files);
        f.racesFirst = g_racesFirst;
        for (const auto& [path, n] : files) f.skel.push_back({ path, n.all, StateOf(path), n.women, n.men });
        {
            std::lock_guard lk(g_skelMx);
            f.skelSkipped = g_skelSkipped;
        }
        f.files.push_back({ "PPB_tuning.txt", "PPB runs on its built-in numbers, bodies fit less well", There("Data/SKSE/Plugins/PPB_tuning.txt") });

        const bool settings = There("Data/SKSE/Plugins/PPB_Settings.ini");
        f.files.push_back({ "PPB_Settings.ini", "PPB.ini and PPB_Options.ini decide", settings });
        if (!settings) {
            f.files.push_back({ "PPB.ini", "every switch in it is at its default", There("Data/SKSE/Plugins/PPB.ini") });
            f.files.push_back({ "PPB_Options.ini", "the Havok breast stays off, its other switches are at their default", There("Data/SKSE/Plugins/PPB_Options.ini") });
        }
        if (Ini::FeatureHavokBreast()) f.files.push_back({ "PPB\\HavokBreast\\Softbody_Havok.hsb", "no Havok breast", There("Data/SKSE/Plugins/PPB/HavokBreast/Softbody_Havok.hsb") });
        PpbBreast::OwnSkin::SoftAnswer(f.soft);
        Scripts(f.scripts);
        if (auto* dh = RE::TESDataHandler::GetSingleton()) {
            const auto* esp = dh->LookupModByName("Precision Physic Bodies.esp");
            f.plugin        = esp && esp->compileIndex != 0xFF;
        }
        const Door dr = DoorNow();
        f.pcw         = R::PcwOf(dr.gate, PcwRule::KeyOff(ObjectHold::g_tune.pcwCheck));
        if (f.pcw == R::Pcw::kOff) f.pcwWhy = dr.why;
        for (const auto& s : Switches())
            if (!s.on) f.byYou.push_back(s.words);
        return f;
    }

    R::Verdict Look(const char* a_when, int a_brk) {
        const auto t0 = Clock::now();
        R::Facts   f  = Gather();
        R::Pretend(f, a_brk);
        R::Verdict   v  = R::Judge(f);
        const double ms = std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
        ++g_last.looks;
        g_last.needed = v.needed;
        g_last.parts  = v.parts;
        g_last.brk    = a_brk;
        logger::info("PPB CHECK{}: {} | {:.1f} ms", a_when, R::LogHead(v), ms);
        for (const auto& l : v.lines) logger::warn("PPB CHECK{}: {} - {}", a_when, l.grade == R::Grade::kNeeded ? "NEEDED" : "PART OFF", l.text);
        return v;
    }

    void Screen(const std::string& a_t) { RE::SendHUDMessage::ShowHUDMessage(a_t.c_str()); }
    void SayNow(const char* a_seat) {
        std::string s;
        {
            std::lock_guard lk(g_spMx);
            s = g_speaker.Take();
        }
        if (s.empty()) return;
        ++g_last.screens;
        Screen(s);
        logger::info("PPB CHECK: on screen ({}): \"{}\"", a_seat, s);
    }

    class LoadScreenSink final : public RE::BSTEventSink<RE::MenuOpenCloseEvent> {
        RE::BSEventNotifyControl ProcessEvent(const RE::MenuOpenCloseEvent* a_e, RE::BSTEventSource<RE::MenuOpenCloseEvent>*) override {
            if (a_e && !a_e->opening && g_inWorld.load(std::memory_order_relaxed) && a_e->menuName == RE::LoadingMenu::MENU_NAME) SayNow("the loading screen closed");
            return RE::BSEventNotifyControl::kContinue;
        }
    };
    bool KeyOn() { return ObjectHold::g_tune.ppbCheck > 0.5f || !std::isfinite(ObjectHold::g_tune.ppbCheck); }
    void Offer(const std::string& a_screen) {
        const bool on = KeyOn();
        bool       wait;
        {
            std::lock_guard lk(g_spMx);
            g_speaker.Offer(on, a_screen);
            wait = !g_speaker.wait.empty();
        }
        if (!wait) return;
        static LoadScreenSink s_sink;
        static bool           s_in = false;
        if (auto* ui = RE::UI::GetSingleton(); ui && !s_in) {
            s_in = true;
            ui->AddEventSink<RE::MenuOpenCloseEvent>(&s_sink);
        }
    }

    RE::Actor* Nearest() {
        auto* pl = RE::ProcessLists::GetSingleton();
        auto* pc = RE::PlayerCharacter::GetSingleton();
        if (!pl || !pc) return nullptr;
        RE::Actor* best = nullptr;
        float      bd   = 5.f * R::kUPerM;
        for (auto& h : pl->highActorHandles) {
            auto  ap = h.get();
            auto* a  = ap.get();
            if (!a || a->IsPlayerRef() || a->IsDisabled() || !a->Get3D(false)) continue;
            auto* rc = a->GetRace();
            if (!rc || (!rc->HasKeywordString("ActorTypeNPC") && !Restraint::OnPpbSkeleton(a))) continue;
            const float d = a->GetPosition().GetDistance(pc->GetPosition());
            if (d <= bd) { bd = d; best = a; }
        }
        return best;
    }
    R::Drive DriveOf(RE::Actor* a) {
        int in = 0, free = 0;
        for (int s = 0; s < 12; ++s)
            for (const bool left : { false, true }) {
                if (left && !GrabDiag::SlotHasLeftTwin(s)) continue;
                const auto* hk = static_cast<const RE::hkpRigidBody*>(GrabDiag::SlotBodyRaw(a, s, left));
                if (!hk || !hk->world) continue;
                ++in;
                const auto mt = hk->motion.type.get();
                free += mt != RE::hkpMotion::MotionType::kKeyframed && mt != RE::hkpMotion::MotionType::kFixed ? 1 : 0;
            }
        if (!in) return R::Drive::kNo;
        if (a->IsInRagdollState()) return R::Drive::kDown;
        return free ? R::Drive::kYes : R::Drive::kHeld;
    }
    R::NpcFacts Person(RE::Actor* a) {
        R::NpcFacts n;
        auto* const pc   = RE::PlayerCharacter::GetSingleton();
        n.full           = pc && !PpbApi::IsExcludedActor(a) && !PpbApi::IsExcludedActor(pc);
        auto* const base = a->GetActorBase();
        auto* const race = base ? base->GetRace() : nullptr;
        const auto* file = base ? base->GetFile(0) : nullptr;
        n.him            = base && base->GetSex() == RE::SEX::kMale;
        n.name           = a->GetName() ? a->GetName() : "";
        n.id             = fmt::format("{:08X}", a->GetFormID());
        if (n.full) n.origin = fmt::format(", base {:08X} ({})", base ? base->GetFormID() : 0u, file ? file->GetFilename() : std::string_view("made in game"));
        if (race && n.full) {
            const char* m = race->skeletonModels[n.him ? RE::SEXES::kMale : RE::SEXES::kFemale].GetModel();
            n.path        = m ? m : "";
            n.race        = race->GetFormEditorID() && *race->GetFormEditorID() ? race->GetFormEditorID() : (race->GetName() ? race->GetName() : "");
        }
        if (!a->Get3D(false)) return n;
        if (!Restraint::OnPpbSkeleton(a)) {
            n.skel = race && race->HasKeywordString("ActorTypeNPC") ? R::SkelIs::kNotListed : R::SkelIs::kCreature;
            return n;
        }
        const auto fam = CD::FamilyOf(a);
        if (fam == CD::Family::Unknown) {
            if (GrabDiag::SlotBodyRaw(a, 11, false)) n.skel = R::SkelIs::kReplaced;
            return n;
        }
        const std::uint32_t id = a->GetFormID();
        n.skel  = R::SkelIs::kPpb;
        n.kind  = R::KindText(CD::FamilyKey(fam), n.him);
        n.drive = DriveOf(a);
        n.size  = GrabDiag::CapsuleScaleOf(a);
        void* hk[5]{};
        n.colliders = WcBody::BodiesOf(id, hk, nullptr) == 5;
        if (!n.full) return n;
        if (!n.colliders) {
            const char* why = nullptr;
            if (!ObjectHold::WcBodyOn()) why = "wcBody 0";
            else if (const char* bone = WcBody::MissingBone(id, a->Get3D(false)); bone) why = bone;
            else (void)WcBody::TemplatesReady(id, &why);
            n.collidersWhy = why ? why : "";
        }
        RigWorld::CheckOf(a, n.world);
        const Door dr = DoorNow();
        R::WorldByGate(n.world, dr.gate, dr.why);
        PpbBreast::Softbody::CheckOf(a, n.part[R::kBreast]);
        PpbButt::CheckOf(a, n.part[R::kButt]);
        PpbLips::CheckOf(a, n.part[R::kLips]);
        PpbPelvis::CheckOf(a, 0, n.part[R::kVaginal]);
        PpbPelvis::CheckOf(a, 1, n.part[R::kAnal]);
        PpbTail::CheckOf(a, n.part[R::kTail]);
        PpbShlong::CheckOf(a, n.part[R::kShaft]);
        R::ByBreasts(n, Ini::FeatureHavokBreast());
        R::Settle(n);
        return n;
    }

    void WriteFile() {
        const auto p = FilePath();
        if (p.empty()) return;
        std::ofstream o(p, std::ios::binary | std::ios::trunc);
        for (const auto& l : g_fileLines) o << l << "\r\n";
        if (!o) logger::warn("PPB CHECK: PPB_check.txt could not be written");
    }
    std::string Clocked() {
        const std::time_t t = std::time(nullptr);
        std::tm           l{};
        ::localtime_s(&l, &t);
        char s[32];
        std::strftime(s, sizeof s, "%Y-%m-%d %H:%M:%S", &l);
        return s;
    }
    void Command(RE::Actor* a_sel) {
        auto*      con = RE::ConsoleLog::GetSingleton();
        const auto say = [&](const std::string& s) {
            if (con) con->Print("%s", s.c_str());
            logger::info("PPBCHECK | {}", s);
        };
        if (a_sel && a_sel->IsPlayerRef()) a_sel = nullptr;
        RE::Actor* const a = a_sel ? a_sel : Nearest();
        R::Facts         f = Gather();
        const R::Verdict v = R::Judge(f);
        ++g_last.looks;
        g_last.needed = v.needed;
        g_last.parts  = v.parts;
        g_last.brk    = 0;
        g_wait        = 0;

        auto& o = g_fileLines;
        o.clear();
        o.push_back("PRECISION PHYSIC BODIES - SELF-TEST (ppbcheck)");
        o.push_back("Written " + Clocked() + ". Send this file with a bug report, together with PPB.log.");
        o.push_back("");
        o.push_back("1. PPB ITSELF");
        const R::NpcFacts        n = a ? Person(a) : R::NpcFacts{};
        const bool               all = !a || n.full;
        std::vector<std::string> con1;
        R::OpeningLines(v, f.ppb, all, con1, o);
        if (all)
            for (const auto& l : R::SkippedLines(f)) o.push_back(l);
        for (const auto& l : con1) say(l);

        o.push_back("");
        o.push_back("2. THE PERSON");
        if (!a) {
            const std::string t = "Nobody within 5 m. Click a person in the console, then type ppbcheck.";
            o.push_back(t);
            say(t);
        } else {
            for (const auto& l : R::NpcLines(n, true)) o.push_back(l);
            for (const auto& l : R::NpcLines(n, false)) say(l);
            ++g_last.lists;
            if (n.skel == R::SkelIs::kPpb && PpbApi::IsDrivenActor(a) && !v.needed) {
                g_wait     = a->GetFormID();
                g_waitHim  = n.him;
                g_waitFull = n.full;
                o.push_back("Touch: not felt yet when this file was written");
                say(std::string("Now close the console and touch ") + (n.him ? "him" : "her") + " with your hand: PPB says on screen what it felt.");
            }
        }

        const std::size_t end2 = o.size();
        o.push_back("");
        o.push_back("3. SETTINGS THAT ARE NOT AT THEIR DEFAULT");

        const std::string changed = UserSettings::ChangedList();
        int off = 0;
        const int nch = UserSettings::ChoiceCount();
        if (!changed.empty()) o.push_back((nch ? "PPB_Settings.ini + the choice files: " : "PPB_Settings.ini: ") + changed), ++off;
        for (const auto& s : Switches())
            if (s.on != s.def && (changed.empty() || std::strcmp(s.key, "bHeelsFixFollow") == 0)) {
                o.push_back(fmt::format("{}={} ({})", s.key, s.on ? 1 : 0, s.words));
                ++off;
            }
        if (!off) o.push_back("none");
        for (const auto& l : UserSettings::ChoiceLines()) o.push_back(l);
        {
            std::vector<std::string> keys;
            ObjectHold::NotBuiltIn(keys);
            std::uint64_t h = 14695981039346656037ull;
            std::size_t   n = 0;
            std::ifstream in("Data/SKSE/Plugins/PPB_tuning.txt", std::ios::binary);
            char          buf[4096];
            while (in.read(buf, sizeof buf) || in.gcount() > 0) {
                for (std::streamsize i = 0; i < in.gcount(); ++i) h = (h ^ static_cast<std::uint8_t>(buf[i])) * 1099511628211ull;
                n += static_cast<std::size_t>(in.gcount());
            }
            o.push_back(fmt::format("PPB_tuning.txt: {} bytes, number {:016X}, {} value(s) are not PPB.dll's built-in ones:", n, h, keys.size()));
            std::string l;
            for (const auto& k : keys) {
                if (l.size() + k.size() > 150) { o.push_back("  " + l); l.clear(); }
                l += (l.empty() ? "" : ", ") + k;
            }
            if (!l.empty()) o.push_back("  " + l);
        }
        if (!all) o.resize(end2);
        WriteFile();
        say("The whole list: Documents\\My Games\\Skyrim VR\\SKSE\\PPB_check.txt");
        g_busy.store(true, std::memory_order_relaxed);
    }

    void WatchTouch() {
        PPBAPI::PpbTouchContact c[64];
        const int               n = PpbApi::CopyContacts(c, 64);
        for (int i = 0; i < n; ++i) {
            if (c[i].actorFormId != g_wait || c[i].toucherFormId != 0x14u || !R::IsHand(c[i].sourceKind)) continue;

            auto*      a    = RE::TESForm::LookupByID<RE::Actor>(g_wait);
            auto*      pc   = RE::PlayerCharacter::GetSingleton();
            const bool full = g_waitFull && a && pc && !PpbApi::IsExcludedActor(a) && !PpbApi::IsExcludedActor(pc) && !PPBAPI::ContactIsChild(c[i]);
            const auto t    = R::FeltLine(c[i].wand == 1, g_waitHim, full, PPBAPI::ContactArea(c[i]), c[i]._reserved[PPBAPI::kTailChildWord]);
            g_wait          = 0;
            ++g_last.touches;
            Screen(t);
            if (auto* con = RE::ConsoleLog::GetSingleton()) con->Print("%s", t.c_str());
            logger::info("PPBCHECK | on screen: \"{}\"", t);
            for (auto& l : g_fileLines)
                if (l.rfind("Touch:", 0) == 0) l = "Touch: " + t;
            WriteFile();
            return;
        }
    }

    RE::Actor* Selected(RE::TESObjectREFR* a_this) {
        if (a_this)
            if (auto* a = a_this->As<RE::Actor>()) return a;
        if (auto* ui = RE::UI::GetSingleton(); ui && ui->GetMenu<RE::Console>()) {
            const auto h = RE::Console::GetSelectedRef();
            if (auto ref = h.get(); ref) return ref->As<RE::Actor>();
        }
        return nullptr;
    }
    bool Exec(const RE::SCRIPT_PARAMETER*, RE::SCRIPT_FUNCTION::ScriptData*, RE::TESObjectREFR* a_this, RE::TESObjectREFR*, RE::Script*, RE::ScriptLocals*, double&, std::uint32_t&) {
        auto*               a   = Selected(a_this);
        const std::uint32_t tid = ::GetCurrentThreadId(), join = FrameLanes::MainTid();
        if (tid == g_tid || (join && tid == join)) Command(a);
        else {
            g_askFrom.store(a ? a->GetFormID() : 1u, std::memory_order_release);
            g_busy.store(true, std::memory_order_release);
            if (auto* con = RE::ConsoleLog::GetSingleton()) con->Print("%s", "PPB: the list comes in a moment.");
        }
        return true;
    }
}

namespace PpbCheck {
    void NoteTables(bool a_right) { g_tables = a_right; }
    void NoteSkelSkipped(const std::vector<std::string>& a_sections)
    {
        std::lock_guard lk(g_skelMx);
        g_skelSkipped = a_sections;
    }
    Last LastRun() { return g_last; }

    void RegisterConsole() {

        static const char* const k[] = { "ToggleActorMover", "TogglePathingInfoFunction", "ToggleEventLog", "DumpLoadedAnimationFiles", "ToggleNavmeshInfo", "ToggleMapCam" };
        for (const char* donor : k)
            if (auto* cmd = RE::SCRIPT_FUNCTION::LocateConsoleCommand(donor)) {
                cmd->functionName        = "PPBCheck";
                cmd->shortName           = "ppbcheck";
                cmd->helpString          = "'ppbcheck' - does PPB work? Click a person first (or stand near one): a short list, PPB_check.txt for a bug report, then touch that person";
                cmd->referenceFunction   = false;
                cmd->SetParameters();
                cmd->executeFunction     = &Exec;
                cmd->conditionFunction   = nullptr;
                cmd->editorFilter        = false;
                cmd->invalidatesCellList = false;
                logger::info("Console command registered: 'ppbcheck' (on donor '{}') - PPB's own self-test (PPB CHECK / PPBCHECK in PPB.log, PPB_check.txt).", donor);
                return;
            }
        logger::warn("Console-command donors for 'ppbcheck' all missing - command unavailable.");
    }

    void AtDataLoaded() {
        g_tid = ::GetCurrentThreadId();
        ReadHooks();
        const R::Verdict v = Look("", 0);
        g_racesFirst       = RacesNow(nullptr);
        g_fingerFirst      = R::Finger(v);
        Offer(v.screen);
    }
    void AtLoadDone() {
        g_tid = ::GetCurrentThreadId();
        g_inWorld.store(true, std::memory_order_relaxed);
        if (!g_secondDone) {
            g_secondDone       = true;
            const R::Verdict v = R::Judge(Gather());
            if (R::Finger(v) != g_fingerFirst) {
                logger::info("PPB CHECK (after the first load, the answer changed): {}", R::LogHead(v));
                for (const auto& l : v.lines) logger::warn("PPB CHECK (after the first load): {} - {}", l.grade == R::Grade::kNeeded ? "NEEDED" : "PART OFF", l.text);
            }
            ++g_last.looks;
            g_last.needed = v.needed;
            g_last.parts  = v.parts;

            const bool on = KeyOn();
            const int  r  = !on || !v.screen.empty() ? PcwCheck::TakeScreenLine() : static_cast<int>(PcwRule::kRun);
            const char* const theirs = r > 0 ? PcwRule::ScreenLine(r) : nullptr;
            const std::string one    = R::Join(v, theirs, r == PcwRule::kNoEngineFixes);
            if (theirs && !on) logger::info("PPB CHECK: ppbCheck 0 - not shown on screen: \"{}\"", theirs);
            else if (theirs) logger::info("PPB CHECK: one line on screen for two things: \"{}\" - not shown on its own: \"{}\"", one, theirs);
            Offer(one);
        }
        bool wait;
        {
            std::lock_guard lk(g_spMx);
            wait = !g_speaker.wait.empty();
        }
        if (wait) g_busy.store(true, std::memory_order_relaxed);
    }
    void AtLoadBegin() { g_wait = 0; }

    void OnFrame() {
        const bool test = TestSeq::Running();
        if (test && !g_testWas) {
            g_last.cleanNeeded = -1;
            g_last.cleanParts = g_last.fakeNeeded = 0;
            g_last.screens0 = g_last.screens;
            g_last.lists0   = g_last.lists;
            g_last.touches0 = g_last.touches;
        }
        g_testWas = test;
        if (!test && !g_brkWas && !g_busy.load(std::memory_order_relaxed)) return;

        if (const int k = test ? R::BreakOf(ObjectHold::g_tune.ppbCheckBreak) : 0; k != g_brkWas) {
            g_brkWas = k;
            g_testScreen.clear();
            if (k) {
                const R::Verdict v = Look(k == R::kBreakLook ? " (TEST, no fault)" : " (TEST, a made-up fault)", k);
                g_testScreen       = k == R::kBreakLook ? std::string() : v.screen;
                if (k == R::kBreakLook) { g_last.cleanNeeded = v.needed; g_last.cleanParts = v.parts; }
                else g_last.fakeNeeded = v.needed;
                g_testAt     = Clock::now() + std::chrono::seconds(5);
            }
        }
        if (const std::uint32_t id = g_askFrom.exchange(0u, std::memory_order_acq_rel)) Command(id == 1u ? nullptr : RE::TESForm::LookupByID<RE::Actor>(id));
        auto* ui = RE::UI::GetSingleton();
        if (ui && ui->GameIsPaused()) return;
        if (!g_testScreen.empty() && Clock::now() >= g_testAt) {
            ++g_last.screens;
            Screen(g_testScreen);
            logger::info("PPB CHECK (TEST): on screen: \"{}\"", g_testScreen);
            g_testScreen.clear();
        }
        if (g_inWorld.load(std::memory_order_relaxed)) SayNow("PPB's frame");
        if (g_wait) WatchTouch();
        g_busy.store(g_wait != 0u || g_askFrom.load(std::memory_order_relaxed) != 0u, std::memory_order_relaxed);
    }
}
