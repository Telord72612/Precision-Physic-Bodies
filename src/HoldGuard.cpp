// HoldGuard.cpp - the SetDontMove guard
#include "PCH.h"
#include "SceneGate.h"
#include "HoldGuard.h"
#include "Restraint.h"
#include "CapFix.h"
#include "Tuning.h"
#include "HoldGuardRule.h"

#include <atomic>
#include <chrono>
#include <mutex>
#include <string>
#include <unordered_map>

namespace {

    inline bool GuardCovers(RE::Actor* actor)
    {
        return Restraint::Covers(actor) && !GrabDiag::IsWerewolfActor(actor);
    }
}

namespace logger = SKSE::log;

namespace HoldGuard {
    namespace {
        enum Kind : int { kDontMove = 0, kRestrained = 1, kUnconscious = 2 };
        constexpr const char* kKindName[3] = { "SetDontMove", "SetRestrained", "SetUnconscious" };

        constexpr int kLandMode[2] = { 3, 4 };

        struct Pend { bool want[2] = { false, false }; float sinceS[2] = { 0.f, 0.f }; int deferredCalls[2] = { 0, 0 };
              bool everHeld = false;
              bool downReleased = false;
              int  restrainedCalls = 0;

            };
        std::mutex                               s_mx;
        std::unordered_map<std::uint32_t, Pend>  s_pend;

        struct SelfClear { int n[2] = { 0, 0 }; };
        std::unordered_map<std::uint32_t, SelfClear> s_selfClear;
        RE::BSTSmartPointer<RE::BSScript::IFunction> s_orig[3];
        bool                                     s_installed = false;

        float NowS()
        {
            using namespace std::chrono;
            static const auto t0 = steady_clock::now();
            return duration<float>(steady_clock::now() - t0).count();
        }

        bool Grounded(RE::Actor* a)
        {
            if (!a) return false;
            if (a->IsInRagdollState()) return false;
            auto* st = a->AsActorState();
            if (!st || st->GetKnockState() != RE::KNOCK_STATE_ENUM::kNormal) return false;
            auto* cc = a->GetCharController();
            if (!cc) return false;
            if (static_cast<int>(cc->context.currentState) != 0) return false;
            return cc->surfaceInfo.supportedState.get() == RE::hkpSurfaceInfo::SupportedState::kSupported;
        }

        const char* WhyNot(RE::Actor* a)
        {
            if (a->IsInRagdollState()) return "she is RAGDOLLED";
            if (auto* st = a->AsActorState(); st && st->GetKnockState() != RE::KNOCK_STATE_ENUM::kNormal) return "she is mid knock/get-up";
            auto* cc = a->GetCharController();
            if (!cc) return "no character controller";
            if (static_cast<int>(cc->context.currentState) != 0) return "her controller is AIRBORNE (reference floating)";
            return "no supporting surface under her";
        }

        std::mutex                             s_corpseMx;
        std::unordered_map<std::uint32_t, int> s_corpseN[3];
        bool CorpseRefuse(RE::Actor* a_actor, std::uint32_t a_id, int a_kind)
        {
            if (!ObjectHold::CorpsePinGuardOn()) return false;
            auto* st = a_actor->AsActorState();
            const int life = st ? static_cast<int>(st->GetLifeState()) : -1;
            if (!HoldGuardRule::CorpseRefuses(true, true, life)) return false;
            int n = 0;
            {
                std::lock_guard<std::mutex> g(s_corpseMx);
                n = ++s_corpseN[a_kind][a_id];
            }
            if (n == 1 || (n % 16) == 0)
                logger::info("HOLD {:08X} '{}' {}(true) on a CORPSE (life {} {}) REFUSED (corpsePinGuard 1, every actor) - the engine has no dead test and "
                             "would write {} over 'dead': she would read alive to every exact-dead test, and a later (false) would leave her alive (0). "
                             "Nothing announced. call #{}", a_id, a_actor->GetName(), kKindName[a_kind], life,
                             life == HoldGuardRule::kLifeDying ? "Dying" : "Dead", a_kind == kDontMove ? 9 : (a_kind == kRestrained ? 6 : 3), n);
            return true;
        }

        void DispatchMode(std::uint32_t id, int papyrusMode);

        class Gate final : public RE::BSScript::NF_util::NativeFunctionBase
        {
        public:
            Gate(Kind k, const char* fnName) :
                NativeFunctionBase(fnName, "Actor",   false,   1), _kind(k)
            {
                _descTable.entries[0].first = RE::BSFixedString(k == kDontMove ? "abDontMove" : (k == kRestrained ? "abRestrained" : "abUnconscious"));
                _descTable.entries[0].second.SetType(RE::BSScript::TypeInfo::RawType::kBool);
                _retType.SetType(RE::BSScript::TypeInfo::RawType::kNone);
            }
            ~Gate() override = default;

            bool HasStub() const override { return true; }

            bool MarshallAndDispatch(RE::BSScript::Variable& a_baseValue, RE::BSScript::Internal::VirtualMachine& a_vm,
                                     RE::VMStackID a_stackID, RE::BSScript::Variable& a_resultValue,
                                     const RE::BSScript::StackFrame& a_frame) const override
            {
                auto* orig = static_cast<RE::BSScript::NF_util::NativeFunctionBase*>(s_orig[_kind].get());
                auto passThrough = [&]() -> bool {
                    if (!orig) { a_resultValue.SetNone(); return true; }
                    return orig->MarshallAndDispatch(a_baseValue, a_vm, a_stackID, a_resultValue, a_frame);
                };

                RE::Actor* actor = a_baseValue.Unpack<RE::Actor*>();
                const auto page  = a_frame.GetPageForFrame();
                const bool want  = a_frame.GetStackFrameVariable(0, page).GetBool();
                if (!actor) return passThrough();
                const std::uint32_t id = actor->GetFormID();

                if (want && CorpseRefuse(actor, id, _kind)) {
                    a_resultValue.SetNone();
                    return true;
                }

                if (_kind == kUnconscious) return passThrough();

                if (!want) {

                    bool synthetic = false;
                    {
                        std::lock_guard<std::mutex> g(s_mx);

                        if (auto sc = s_selfClear.find(id); sc != s_selfClear.end() && sc->second.n[_kind] > 0) {
                            synthetic = true;
                            --sc->second.n[_kind];
                            if (sc->second.n[0] <= 0 && sc->second.n[1] <= 0) s_selfClear.erase(sc);
                        }
                        if (auto it = s_pend.find(id); it != s_pend.end() && it->second.want[_kind]) {
                            it->second.want[_kind] = false;
                            logger::info("HOLD {:08X} {}(false) arrived while a deferred {}(true) was pending -> pending DROPPED, "
                                         "release passed through", id, kKindName[_kind], kKindName[_kind]);
                            if (!it->second.want[0] && !it->second.want[1]) s_pend.erase(it);
                        }
                    }

                    if (!synthetic && Restraint::Covers(actor)) {
                        SKSE::ModCallbackEvent ev{ "PPB_RestraintRelease",
                                                   _kind == kRestrained ? "SetRestrained(false)" : "SetDontMove(false)",
                                                   0.f, actor };
                        if (auto* src = SKSE::GetModCallbackEventSource()) src->SendEvent(&ev);
                        logger::info("HOLD {:08X} {}(false) — her owner let her go; announced as "
                                     "PPB_RestraintRelease.", id, kKindName[_kind]);
                    }
                    return passThrough();
                }

                if ((_kind == kDontMove || _kind == kRestrained) && SceneGate::SdmLets(actor)) {
                    static std::atomic<std::uint32_t> s_lastId{ 0 };
                    if (s_lastId.exchange(id) != id)
                        logger::info("HOLD {:08X} {}(true) LET THROUGH: she is in her own OStim / SexLab scene - the scene framework's pin, untouched and announced to "
                                     "nobody (sdmSceneLet 1; her release is announced as always)", id, kKindName[_kind]);
                    return passThrough();
                }

                if (_kind == kRestrained) {
                    const bool ok = passThrough();
                    if (GuardCovers(actor)) {
                        int n = 0;
                        {
                            std::lock_guard<std::mutex> g(s_mx);
                            if (s_pend.size() > 128) s_pend.clear();
                            n = ++s_pend[id].restrainedCalls;
                        }
                        const auto  p  = actor->GetPosition();
                        auto* const pc = actor->GetParentCell();
                        char payload[160];
                        std::snprintf(payload, sizeof payload, "restrained|%.1f|%.1f|%.1f|%08X|applied",
                                      p.x, p.y, p.z, pc ? pc->GetFormID() : 0u);
                        SKSE::ModCallbackEvent ev{ "PPB_RestraintIntercept", payload, 0.f, actor };
                        if (auto* src = SKSE::GetModCallbackEventSource()) src->SendEvent(&ev);
                        if (n == 1 || (n % 16) == 0)
                            logger::info("HOLD {:08X} SetRestrained(true) APPLIED by the game (never refused) and "
                                         "announced as PPB_RestraintIntercept 'restrained' — call #{}", id, n);
                    }
                    return ok;
                }

                if (!ObjectHold::HoldGuardOn()) return passThrough();

                if (!GuardCovers(actor)) return passThrough();

                const float mode = ObjectHold::HoldGuardMode();

                if (mode >= 3.f) {
                    bool firstForHer = false;
                    {
                        std::lock_guard<std::mutex> g(s_mx);
                        if (s_pend.size() > 128) s_pend.clear();
                        auto& p = s_pend[id];
                        firstForHer = !p.everHeld;
                        p.everHeld = true;
                        ++p.deferredCalls[_kind];
                        if (firstForHer || (p.deferredCalls[_kind] % 16) == 0)
                            logger::info("HOLD {:08X} {}(true) BLOCKED (mode {:.0f}: every pin is refused, "
                                         "standing or not) — call #{}{}", id, kKindName[_kind], mode,
                                         p.deferredCalls[_kind],
                                         firstForHer ? "; also clearing any pin already on her" : "");
                    }

                    if (firstForHer) {

                        {
                            std::lock_guard<std::mutex> g(s_mx);
                            ++s_selfClear[id].n[kDontMove];
                        }
                        if (auto* task = SKSE::GetTaskInterface())
                            task->AddTask([id]() { DispatchMode(id, 1  ); });
                    }

                    {
                        const auto  p  = actor->GetPosition();
                        auto* const pc = actor->GetParentCell();
                        char payload[160];
                        std::snprintf(payload, sizeof payload, "dontmove|%.1f|%.1f|%.1f|%08X|refused",
                                      p.x, p.y, p.z, pc ? pc->GetFormID() : 0u);
                        SKSE::ModCallbackEvent ev{ "PPB_RestraintIntercept", payload, 0.f, actor };
                        if (auto* src = SKSE::GetModCallbackEventSource()) src->SendEvent(&ev);
                    }

                    a_resultValue.SetNone();
                    return true;
                }

                if (Grounded(actor)) return passThrough();

                if (ObjectHold::HoldGuardMode() >= 2.f) {
                    {
                        std::lock_guard<std::mutex> g(s_mx);
                        if (s_pend.size() > 128) s_pend.clear();
                        auto& p = s_pend[id];
                        p.everHeld = true;
                        ++p.deferredCalls[_kind];
                        if (p.deferredCalls[_kind] == 1 || (p.deferredCalls[_kind] % 8) == 0)
                            logger::info("HOLD {:08X} {}(true) DROPPED — {} (drop mode: nothing remembered; the owner's own "
                                         "re-assert lands it once she is standing). call #{}",
                                         id, kKindName[_kind], WhyNot(actor), p.deferredCalls[_kind]);
                    }
                    a_resultValue.SetNone();
                    return true;
                }

                std::lock_guard<std::mutex> g(s_mx);
                if (s_pend.size() > 128) s_pend.clear();
                auto& p = s_pend[id];
                p.everHeld = true;
                if (!p.want[_kind]) {
                    p.want[_kind]  = true;
                    p.sinceS[_kind] = NowS();
                    p.deferredCalls[_kind] = 0;
                    logger::info("HOLD {:08X} {}(true) DEFERRED — {} (a hold that lands now strands her: the walk "
                                 "cycle plays, nothing translates). Will land the frame she is standing and grounded.",
                                 id, kKindName[_kind], WhyNot(actor));
                }
                ++p.deferredCalls[_kind];
                a_resultValue.SetNone();
                return true;
            }

        private:
            Kind _kind;
        };

        RE::BSTSmartPointer<RE::BSScript::IFunction> s_gate[3];

        void DispatchMode(std::uint32_t id, int papyrusMode)
        {
            auto* vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
            if (!vm) return;
            auto* args = RE::MakeFunctionArguments(static_cast<std::int32_t>(id), static_cast<std::int32_t>(papyrusMode));
            RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> cb;
            vm->DispatchStaticCall("PPB_DeviceEquip", "ReleaseMovement", args, cb);
            delete args;
        }

        void LandOnMain(std::uint32_t id, int kind)
        {
            if (kind < 0 || kind > 1) return;
            DispatchMode(id, kLandMode[kind]);
        }

        using SdmSetter = void (*)(RE::Actor*, bool);
        SdmSetter                s_sdmSetter    = nullptr;
        std::string              s_sdmSetterWhy = "not checked yet";
        constexpr std::uintptr_t kSdmSetterOff  = 0x5EB9D0;
        constexpr std::uint8_t   kSdmSetterPro[12] = { 0x40, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x8B, 0xD9, 0x84, 0xD2, 0x74 };
        void SdmSetterCheck()
        {
            const auto  addr = REL::Offset(kSdmSetterOff).address();
            const auto* p    = reinterpret_cast<const std::uint8_t*>(addr);
            std::string got;
            bool        same = true;
            for (int i = 0; i < 12; ++i) {
                got += fmt::format("{}{:02X}", i ? " " : "", p[i]);
                same = same && p[i] == kSdmSetterPro[i];
            }
            if (same) {
                s_sdmSetter    = reinterpret_cast<SdmSetter>(addr);
                s_sdmSetterWhy = "prologue " + got + " = SD1's measured bytes";
            } else
                s_sdmSetterWhy = "prologue " + got + " is NOT SD1's 40 53 48 83 EC 20 48 8B D9 84 D2 74 (another plugin's hook here, or another game build)";
        }
        int LifeOf(RE::Actor* a) { auto* st = a ? a->AsActorState() : nullptr; return st ? static_cast<int>(st->GetLifeState()) : -1; }

        struct DownWin { float sinceS = 0.f; int clears = 0; bool queued = false; bool corpseSaid = false; bool offSaid = false; };
        std::mutex                                 s_winMx;
        std::unordered_map<std::uint32_t, DownWin> s_win;
        std::atomic<int>                           s_winN{ 0 };
        std::atomic<std::uint32_t>                 s_loadGen{ 0 };

        std::string DownWhy(RE::Actor* a, int a_knock)
        {
            if (a->IsInRagdollState()) return "RAGDOLLED";
            if (a_knock == 6) return "GETTING UP (knock state 6)";
            if (a_knock != 0) return fmt::format("knocked down (knock state {})", a_knock);
            return fmt::format("not standing yet - {}", WhyNot(a));
        }

        void ClearTask(std::uint32_t a_id, std::uint32_t a_gen, const std::string& a_why)
        {
            if (a_gen != s_loadGen.load(std::memory_order_relaxed)) return;
            int  n       = 0;
            auto release = [&](bool a_counted) {
                std::lock_guard<std::mutex> g(s_winMx);
                if (auto it = s_win.find(a_id); it != s_win.end()) {
                    it->second.queued = false;
                    if (a_counted) n = ++it->second.clears;
                }
            };
            auto* a = RE::TESForm::LookupByID<RE::Actor>(a_id);
            if (!a || a->IsPlayerRef() || !s_sdmSetter || !ObjectHold::SdmRagdollClearOn() || LifeOf(a) != HoldGuardRule::kLifePinned) { release(false); return; }
            auto* av = a->AsActorValueOwner();
            const float hp = av ? av->GetActorValue(RE::ActorValue::kHealth) : 0.f;
            if (!(hp > 0.f)) { release(false); return; }
            s_sdmSetter(a, false);
            const int after = LifeOf(a);
            release(true);
            logger::info("SDMCLEAR {:08X} '{}' ({}): life 9 (the SetDontMove pin) -> {} {} by the engine's own SetDontMove(false) setter (0x5EB9D0, address "
                         "library id 36490) while she is {} (health {:.0f}); clear #{} of this down window; nothing announced (no event, no Papyrus call)",
                         a_id, a->GetName(), Restraint::Covers(a) ? "covered by PPB" : "not covered by PPB: a creature / child / other race", after,
                         after == 0 ? "- cleared SILENTLY" : "- NOT cleared (the setter wrote nothing)", a_why, hp, n);
        }
    }

    void Install()
    {
        if (s_installed) return;
        auto* vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
        if (!vm) { logger::warn("HOLDGUARD: no VM at install — hold gate NOT installed"); return; }

        RE::BSTSmartPointer<RE::BSScript::ObjectTypeInfo> ti;
        if (!vm->GetScriptObjectType1(RE::BSFixedString("Actor"), ti) || !ti) {
            logger::warn("HOLDGUARD: could not load the Actor script type — hold gate NOT installed");
            return;
        }

        int found = 0;
        auto* it = ti->GetMemberFuncIter();
        const std::uint32_t n = ti->GetNumMemberFuncs();
        for (std::uint32_t i = 0; i < n && it; ++i) {
            auto& fn = it[i].func;
            if (!fn) continue;
            const char* nm = fn->GetName().c_str();
            if (!nm) continue;
            int kind = -1;
            if (_stricmp(nm, "SetDontMove") == 0)   kind = kDontMove;
            if (_stricmp(nm, "SetRestrained") == 0) kind = kRestrained;
            if (_stricmp(nm, "SetUnconscious") == 0) kind = kUnconscious;
            if (kind < 0) continue;
            if (s_orig[kind]) continue;
            s_orig[kind] = fn;
            s_gate[kind] = RE::BSTSmartPointer<RE::BSScript::IFunction>(new Gate(static_cast<Kind>(kind), kKindName[kind]));
            fn = s_gate[kind];
            const bool bound = vm->BindNativeMethod(s_gate[kind].get());
            logger::info("HOLDGUARD: Actor.{} wrapped — table slot {} of {} swapped (original kept), BindNativeMethod={} ",
                         kKindName[kind], i, n, bound ? "accepted" : "declined (table swap still holds)");
            ++found;
        }
        s_installed = (found == 3);
        if (found != 3)
            logger::warn("HOLDGUARD: wrapped {} of 3 natives — {}{}{}", found,
                         s_orig[kDontMove] ? "" : "SetDontMove not found in the Actor table; ",
                         s_orig[kRestrained] ? "" : "SetRestrained not found in the Actor table; ",
                         s_orig[kUnconscious] ? "" : "SetUnconscious not found in the Actor table (the corpse guard misses it)");
        else

            logger::info("HOLDGUARD: installed — on actors PPB covers: SetDontMove(true) is REFUSED while the guard is on "
                         "(holdGuard 3/4); SetRestrained(true) is NEVER refused, the game applies it; both are announced "
                         "(PPB_RestraintIntercept, last field refused|applied) and every genuine (false) is announced "
                         "(PPB_RestraintRelease). PPB never holds anyone. Anyone else: untouched.");

        SdmSetterCheck();
        logger::info("HOLDGUARD: (B54 d) SetUnconscious {} - with SetDontMove / SetRestrained: a (true) on a DYING / DEAD actor (life 1 / 2) is REFUSED for "
                     "EVERY actor while corpsePinGuard is 1, announced to nobody | the engine's SetDontMove setter 0x5EB9D0 (address library id 36490): {} -> "
                     "the pin clear on a DOWN actor (sdmRagdollClear 1: ragdolled / knocked down / getting up, every NPC + creature, never the player, never a "
                     "corpse, nothing announced) {}", s_orig[kUnconscious] ? "wrapped" : "NOT wrapped", s_sdmSetterWhy,
                     s_sdmSetter ? "ARMED" : "OFF (fail closed)");
    }

    void RagdollPinTick(RE::Actor* actor)
    {
        if (!actor) return;
        const bool knob = ObjectHold::SdmRagdollClearOn();
        if (!knob && s_winN.load(std::memory_order_relaxed) == 0) return;
        if (actor->IsPlayerRef()) return;
        auto* st = actor->AsActorState();
        if (!st) return;
        const int  life  = static_cast<int>(st->GetLifeState());
        const int  knock = static_cast<int>(st->GetKnockState());
        const bool down  = HoldGuardRule::IsDown(knock, knock == 0 && actor->IsInRagdollState());
        const std::uint32_t id = actor->GetFormID();
        bool wasIn = false;
        if (s_winN.load(std::memory_order_relaxed) > 0) {
            std::lock_guard<std::mutex> g(s_winMx);
            wasIn = s_win.find(id) != s_win.end();
        }
        if (!down && !wasIn) return;
        const bool grounded = (!down && wasIn) ? Grounded(actor) : false;
        const auto w        = HoldGuardRule::DownWindow(knob, false, life, down, wasIn, grounded);
        if (w.close) {
            DownWin was;
            {
                std::lock_guard<std::mutex> g(s_winMx);
                if (auto it = s_win.find(id); it != s_win.end()) {
                    was = it->second;
                    s_win.erase(it);
                    s_winN.fetch_sub(1, std::memory_order_relaxed);
                }
            }
            if (was.clears > 0)
                logger::info("SDMCLEAR {:08X} '{}' down window over after {:.1f} s - {}; {} clear(s) this window; life now {}", id, actor->GetName(),
                             NowS() - was.sinceS, (life == HoldGuardRule::kLifeDying || life == HoldGuardRule::kLifeDead) ? "she died"
                                                  : !knob ? "sdmRagdollClear is 0" : "she stands on a supported floor again (not ragdolled, knock state normal)",
                             was.clears, life);
            return;
        }
        if (!w.in) return;
        bool queue = false, sayCorpse = false, sayOff = false;
        float hp = 0.f;
        if (life == HoldGuardRule::kLifePinned) {
            auto* av = actor->AsActorValueOwner();
            hp = av ? av->GetActorValue(RE::ActorValue::kHealth) : 0.f;
        }
        const auto act = HoldGuardRule::PinAction(true, life, hp);
        {
            std::lock_guard<std::mutex> g(s_winMx);
            auto [it, fresh] = s_win.try_emplace(id);
            if (fresh) {
                it->second.sinceS = NowS();
                s_winN.fetch_add(1, std::memory_order_relaxed);
            }
            DownWin& d = it->second;
            if (act == HoldGuardRule::PinAct::kCorpse && !d.corpseSaid) d.corpseSaid = sayCorpse = true;
            if (act == HoldGuardRule::PinAct::kClear) {
                if (!s_sdmSetter) {
                    if (!d.offSaid) d.offSaid = sayOff = true;
                } else if (!d.queued)
                    d.queued = queue = true;
            }
        }
        if (sayCorpse)
            logger::info("SDMCLEAR {:08X} '{}': life 9 (the SetDontMove pin) on a CORPSE (health {:.0f}) - NOT cleared: SetDontMove(false) would write 0 = alive "
                         "over a dead body (said once per down window)", id, actor->GetName(), hp);
        if (sayOff)
            logger::info("SDMCLEAR {:08X} '{}': life 9 (the SetDontMove pin) while she is {} - NOT cleared: the engine's setter is OFF ({}) (said once per down "
                         "window)", id, actor->GetName(), DownWhy(actor, knock), s_sdmSetterWhy);
        if (queue) {
            auto* task = SKSE::GetTaskInterface();
            if (!task) {
                std::lock_guard<std::mutex> g(s_winMx);
                if (auto it = s_win.find(id); it != s_win.end()) it->second.queued = false;
                return;
            }
            const std::uint32_t gen = s_loadGen.load(std::memory_order_relaxed);
            task->AddTask([id, gen, why = DownWhy(actor, knock)]() { ClearTask(id, gen, why); });
        }
    }

    std::string DevPin(RE::Actor* a, int a_mode)
    {
        if (!a) return "PPB sdmpin: no NPC selected - click one in the console first";
        const std::uint32_t id     = a->GetFormID();
        const int           before = LifeOf(a);
        if (a->IsPlayerRef()) return "PPB sdmpin: REFUSED - never on the player";
        if (a_mode <= 0) {
            if (before == HoldGuardRule::kLifeDying || before == HoldGuardRule::kLifeDead)
                return fmt::format("PPB sdmpin {:08X}: REFUSED - she is dying / dead (life {}): the engine pin has no dead test and would write 9 over 'dead'. "
                                   "Test the corpse guard with 'sdmpin 1' (through Papyrus)", id, before);
            if (!s_sdmSetter) return fmt::format("PPB sdmpin {:08X}: REFUSED - the engine's setter is OFF ({})", id, s_sdmSetterWhy);
            s_sdmSetter(a, true);
            const int after = LifeOf(a);
            logger::info("SDMPIN {:08X} '{}': SetDontMove(true) written by the ENGINE setter 0x5EB9D0 (PPB's Papyrus gate NOT asked: the DEV test pin) - life "
                         "{} -> {}", id, a->GetName(), before, after);
            return fmt::format("PPB sdmpin {:08X}: engine pin written - life {} -> {} (9 = pinned)", id, before, after);
        }
        const char* fn = a_mode == 1 ? "SetDontMove" : (a_mode == 2 ? "SetRestrained" : "SetUnconscious");
        auto*       vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
        auto*       policy = vm ? vm->GetObjectHandlePolicy() : nullptr;
        const RE::VMHandle h = policy ? policy->GetHandleForObject(a->GetFormType(), a) : 0;
        bool sent = false;
        if (policy && h != policy->EmptyHandle()) {
            auto* args = RE::MakeFunctionArguments(true);
            RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> cb;
            sent = vm->DispatchMethodCall(h, "Actor", fn, args, cb);
            delete args;
        }
        logger::info("SDMPIN {:08X} '{}': Actor.{}(true) {} through Papyrus (PPB's gate decides: on a corpse the corpse guard REFUSES it) - life {} now",
                     id, a->GetName(), fn, sent ? "dispatched" : "could NOT be dispatched (no VM handle)", before);
        return fmt::format("PPB sdmpin {} {:08X}: Actor.{}(true) {} through Papyrus - life {} now; see PPB.log", a_mode, id, fn,
                           sent ? "dispatched" : "NOT dispatched", before);
    }

    void Tick(RE::Actor* actor)
    {
        if (!actor || !ObjectHold::HoldGuardOn()) return;
        const std::uint32_t id = actor->GetFormID();

        const float tmode = ObjectHold::HoldGuardMode();
        if (tmode >= 3.f) return;

        if (tmode >= 2.f) {
            const bool grounded = Grounded(actor);
            bool fire = false;
            {
                std::lock_guard<std::mutex> g(s_mx);
                auto it = s_pend.find(id);
                if (it != s_pend.end() && it->second.everHeld) {
                    if (!grounded && !it->second.downReleased) { it->second.downReleased = true; fire = true; }
                    else if (grounded && it->second.downReleased) { it->second.downReleased = false; }
                }
            }
            if (fire) {

                {
                    std::lock_guard<std::mutex> g(s_mx);
                    ++s_selfClear[id].n[kDontMove];
                }
                if (auto* task = SKSE::GetTaskInterface())
                    task->AddTask([id]() { DispatchMode(id, 1  ); });
                logger::info("HOLD {:08X} she went DOWN carrying a hold — SetDontMove(false) dispatched so she can FALL and "
                             "get up clean; her owner's re-assert will pin her again once she is standing.", id);
            }
        }

        bool land[2] = { false, false };
        float held[2] = { 0.f, 0.f };
        int   calls[2] = { 0, 0 };
        {
            std::lock_guard<std::mutex> g(s_mx);
            auto it = s_pend.find(id);
            if (it == s_pend.end()) return;
            if (!Grounded(actor)) return;
            for (int k = 0; k < 2; ++k) {
                if (!it->second.want[k]) continue;
                land[k] = true; held[k] = NowS() - it->second.sinceS[k]; calls[k] = it->second.deferredCalls[k];
                it->second.want[k] = false;
            }
            s_pend.erase(it);
        }
        for (int k = 0; k < 2; ++k) {
            if (!land[k]) continue;

            if (auto* task = SKSE::GetTaskInterface()) {
                const int kind = k;
                task->AddTask([id, kind]() { LandOnMain(id, kind); });
            }
            logger::info("HOLD {:08X} {}(true) LANDED after {:.1f}s deferred ({} call(s) held back) — she is standing "
                         "and grounded now, so the hold reaches her the way its owner intended.",
                         id, kKindName[k], held[k], calls[k]);
        }
    }

    void ClearOnLoad()
    {
        std::lock_guard<std::mutex> g(s_mx);
        s_pend.clear();
        s_selfClear.clear();
        {
            std::lock_guard<std::mutex> gw(s_winMx);
            s_win.clear();
            s_winN.store(0, std::memory_order_relaxed);
            s_loadGen.fetch_add(1, std::memory_order_relaxed);
        }
        std::lock_guard<std::mutex> gc(s_corpseMx);
        for (auto& m : s_corpseN) m.clear();
    }

    bool Pending(std::uint32_t actorFormId, bool& dontMove, bool& restrained, float& sinceS)
    {
        std::lock_guard<std::mutex> g(s_mx);
        auto it = s_pend.find(actorFormId);
        dontMove = restrained = false; sinceS = 0.f;
        if (it == s_pend.end()) return false;
        dontMove   = it->second.want[kDontMove];
        restrained = it->second.want[kRestrained];
        const float s0 = dontMove ? it->second.sinceS[kDontMove] : it->second.sinceS[kRestrained];
        sinceS = NowS() - s0;
        return dontMove || restrained;
    }
}
