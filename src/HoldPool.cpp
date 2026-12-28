// HoldPool.cpp - keeps NPCs the way the player dressed or undressed them
#include "PCH.h"
#include "HoldPool.h"
#include "OutfitGuard.h"
#include "DeviceGesture.h"
#include <chrono>

namespace logger = SKSE::log;

namespace HoldPool
{
    namespace
    {
        constexpr const char*   kPlugin     = "Precision Physic Bodies.esp";
        constexpr RE::FormID    kQuestLocal = 0x806;
        constexpr int           kAliases    = 32;
        constexpr double        kPendingS   = 5.0;   // a dispatched DoHold that never lands is dropped after this
        constexpr int           kMaxBase    = 32;
        constexpr int           kMaxCand    = 16;
        constexpr double        kRecheckS   = 0.25;

        RE::TESQuest* g_quest = nullptr;
        bool          g_installed = false;
        bool          g_saidAbsent = false;
        double        g_lastSweep = 0.0;

        // Per-alias receipts. The FILL itself is engine save state (refAliasMap); this only carries
        // the LRU age and the PENDING marker. A slot is PENDING while `actorFid != 0` and the engine
        // does not (yet) report that actor in the alias: either our DoHold is in flight, or a
        // DoRelease of the previous occupant must land first (eviction) before DoHold may be sent.
        struct Slot {
            std::uint32_t actorFid     = 0;      // who we intend to hold there (engine truth may lag)
            double        heldAt       = 0.0;    // LRU age
            double        pendingSince = 0.0;    // 0 = confirmed by the engine
            bool          dispatched   = false;

            bool          undressed    = false;
            bool          reasonKnown  = false;
            int           baseN        = 0;
            std::uint32_t base[kMaxBase]{};
        };
        Slot g_slots[kAliases];

        struct Candidate { std::uint32_t fid = 0; double dueAt = 0.0; };
        Candidate g_cand[kMaxCand];

        double NowS()
        {
            using namespace std::chrono;
            static const auto t0 = steady_clock::now();
            return duration<double>(steady_clock::now() - t0).count();
        }

        void Dispatch(const char* fn, std::int32_t a, std::int32_t b, std::int32_t c, bool three)
        {
            auto* vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
            if (!vm) return;
            RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> cb;
            RE::BSScript::IFunctionArguments* args = three
                ? RE::MakeFunctionArguments(std::int32_t(a), std::int32_t(b), std::int32_t(c))
                : RE::MakeFunctionArguments(std::int32_t(a), std::int32_t(b));
            vm->DispatchStaticCall("PPB_DeviceEquip", fn, args, cb);
            delete args;
        }

        // Who the ENGINE says is in alias i right now (survives loads; the source of truth).
        // GetAliasedRef takes the quest's aliasAccessLock — the VM thread's ForceRefTo/Clear mutate
        // the same hash map and a bare find() during a rehash reads freed memory.
        std::uint32_t EngineHeld(int i)
        {
            if (!g_quest) return 0;
            auto h = g_quest->GetAliasedRef(static_cast<std::uint32_t>(i));
            auto p = h.get();
            return p ? p->GetFormID() : 0;
        }

        bool IsPending(const Slot& s, std::uint32_t eng) { return s.actorFid != 0 && eng != s.actorFid; }

        // Another RUNNING quest holds her. Presence of the extra alone is not the answer: our own
        // Clear() may leave the array on the reference (empty or not), and po3's IsQuestItem
        // iterates the same way. Entries are (quest, alias, packages).
        bool HeldByAnotherQuest(RE::Actor* a)
        {
            if (!a) return false;
            auto* x = a->extraList.GetByType<RE::ExtraAliasInstanceArray>();
            if (!x) return false;
            RE::BSReadLockGuard guard(x->lock);
            for (auto* d : x->aliases) {
                if (d && d->quest && d->quest != g_quest && d->quest->IsRunning()) return true;
            }
            return false;
        }

        // The ONLY correct death test in this codebase (CapFix.cpp PpbTrulyDead): Actor::IsDead()
        // reports kRestrained / bleedout as dead, and a restrained generic NPC is exactly who the
        // pool exists for.
        bool TrulyDead(RE::Actor* a)
        {
            if (!a) return false;
            const auto l = a->GetLifeState();
            return l == RE::ACTOR_LIFE_STATE::kDead || l == RE::ACTOR_LIFE_STATE::kDying;
        }

        const char* NameOf(RE::Actor* a)
        {
            const char* n = a ? a->GetDisplayFullName() : nullptr;
            return n ? n : "?";
        }

        int WornOrdinary(RE::Actor* a, std::uint32_t* out, int cap)
        {
            int n = 0;
            if (!a) return 0;
            for (int b = 0; b < 32; ++b) {
                auto* w = a->GetWornArmor(static_cast<RE::BGSBipedObjectForm::BipedObjectSlot>(1u << b), true);
                if (!w || DeviceGesture::IsFrameworkDeviceArmor(w)) continue;
                const std::uint32_t id = w->GetFormID();
                bool dup = false;
                for (int k = 0; k < n; ++k) if (out[k] == id) { dup = true; break; }
                if (!dup && n < cap) out[n++] = id;
            }
            return n;
        }

        void SnapshotBaseline(Slot& s, RE::Actor* a) { s.baseN = WornOrdinary(a, s.base, kMaxBase); }

        const char* ArmourName(std::uint32_t fid)
        {
            auto* f = RE::TESForm::LookupByID(fid);
            auto* armo = f ? f->As<RE::TESObjectARMO>() : nullptr;
            const char* n = armo ? armo->GetName() : nullptr;
            return (n && n[0]) ? n : "an unnamed piece";
        }

        bool HoldImpl(RE::Actor* a, const char* why, bool undressed, const char* piece)
        {
            const std::uint32_t fid = a->GetFormID();
            const char* nm = NameOf(a);
            const double now = NowS();

            bool mine = false;
            for (int i = 0; i < kAliases; ++i) {
                const bool engineHas = (EngineHeld(i) == fid);
                const bool receipt   = (g_slots[i].actorFid == fid);
                if (!engineHas && !receipt) continue;
                mine = true;
                g_slots[i].heldAt = now;
                if (!receipt) continue;
                Slot& s = g_slots[i];
                if (undressed) {
                    const bool was = s.undressed;
                    s.undressed = true; s.reasonKnown = true;
                    SnapshotBaseline(s, a);
                    logger::info("HOLDPOOL {:08X} '{}': {} — alias {}, baseline {} piece(s) still worn",
                                 fid, nm, was ? "stripped bare AGAIN — undressed tracking restarts from what she wears now"
                                              : "already held for a gesture equip, now ALSO tracked as UNDRESSED by PPB",
                                 i, s.baseN);
                } else if (s.undressed) {
                    s.undressed = false; s.reasonKnown = true;
                    logger::info("HOLDPOOL {:08X} '{}': gesture-equipped gear on an undressed NPC — undressed tracking ENDS; "
                                 "she stays held in alias {} for the equip ({})", fid, nm, i, why ? why : "");
                }
            }
            if (mine) return true;

            // a truly free slot: the engine holds nobody AND no hold of ours is in flight there
            int slot = -1;
            for (int i = 0; i < kAliases; ++i)
                if (!EngineHeld(i) && g_slots[i].actorFid == 0) { slot = i; break; }
            if (slot >= 0) {
                Dispatch("DoHold", std::int32_t(g_quest->GetFormID()), slot, std::int32_t(fid), true);
                Slot s{ fid, now, now, true };
                s.undressed = undressed; s.reasonKnown = true;
                if (undressed) SnapshotBaseline(s, a);
                g_slots[slot] = s;
                if (undressed)
                    logger::info("HOLDPOOL {:08X} '{}': UNDRESSED by PPB — '{}' was the last piece of her outfit; tracked in "
                                 "alias {} -> OutfitGuard keeps the engine from re-dressing her until she WEARS something new "
                                 "(devices never count; baseline {} piece(s) she still wears never count)",
                                 fid, nm, piece ? piece : "the ripped piece", slot, g_slots[slot].baseN);
                else
                    logger::info("HOLDPOOL {:08X} '{}': HELD in alias {} ({}) — persistent once the engine confirms; "
                                 "a cell respawn should no longer reset her", fid, nm, slot, why ? why : "");
                return true;
            }
            // pool full: release the least recently held CONFIRMED slot, and defer this hold until the
            // sweep sees that alias empty — never a Clear and a ForceRefTo on one alias in one frame.
            double oldest = 1e300; int oi = -1;
            for (int i = 0; i < kAliases; ++i) {
                if (IsPending(g_slots[i], EngineHeld(i))) continue;           // someone's hold is in flight
                if (g_slots[i].heldAt < oldest) { oldest = g_slots[i].heldAt; oi = i; }
            }
            if (oi < 0) {
                logger::info("HOLDPOOL {:08X} '{}': pool full and every alias is mid-transition — try again next {}",
                             fid, nm, undressed ? "rip" : "equip");
                return false;
            }
            const std::uint32_t evicted = EngineHeld(oi);
            const bool evictedUndressed = g_slots[oi].undressed;
            Dispatch("DoRelease", std::int32_t(g_quest->GetFormID()), oi, 0, false);
            Slot s{ fid, now, now, false };
            s.undressed = undressed; s.reasonKnown = true;
            if (undressed) SnapshotBaseline(s, a);
            g_slots[oi] = s;
            logger::info("HOLDPOOL: pool full — releasing alias {} (actor {:08X}, least recently held{}); hold of {:08X} '{}' "
                         "deferred until the alias reads empty ({})", oi, evicted,
                         evictedUndressed ? " — ⚠ she was tracked as undressed, the engine may re-dress her now" : "",
                         fid, nm, undressed ? "undressed by PPB" : (why ? why : ""));
            return true;
        }

        bool TrackUndressed(RE::Actor* a, const char* piece)
        {
            if (!a || !g_quest || a->IsPlayerRef() || TrulyDead(a)) return false;
            return HoldImpl(a, "undressed by PPB", true, piece);
        }

        void Classify(Slot& s, RE::Actor* a, int i)
        {
            s.reasonKnown = true;
            const int owns = OutfitGuard::OwnsOutfitItems(a);
            s.undressed = (owns == 0);
            if (s.undressed) {
                SnapshotBaseline(s, a);
                logger::info("HOLDPOOL {:08X} '{}': alias {} re-read -> UNDRESSED (she owns none of her outfit) — tracking "
                             "resumes, baseline {} piece(s) she wears now", s.actorFid, NameOf(a), i, s.baseN);
            } else {
                logger::info("HOLDPOOL {:08X} '{}': alias {} re-read -> held for a gesture equip ({})", s.actorFid, NameOf(a),
                             i, owns > 0 ? "she owns her outfit" : "no default outfit / guard not installed");
            }
        }
    }

    void Resync()
    {
        if (!g_quest) return;
        const double now = NowS();
        int n = 0;
        for (int i = 0; i < kAliases; ++i) {
            const std::uint32_t fid = EngineHeld(i);
            g_slots[i] = Slot{};
            g_slots[i].actorFid = fid;
            g_slots[i].heldAt   = fid ? now : 0.0;   // unknown age after a load: treat as fresh
            if (fid) ++n;
        }
        logger::info("HOLDPOOL: resync from the engine — {} of {} aliases holding an actor", n, kAliases);
    }

    void ClearOnLoad()
    {
        for (auto& s : g_slots) s = Slot{};
        for (auto& c : g_cand) c = Candidate{};
        g_lastSweep = 0.0;
    }

    void Install()
    {
        if (g_installed) return;
        g_installed = true;
        auto* dh = RE::TESDataHandler::GetSingleton();
        g_quest = dh ? dh->LookupForm<RE::TESQuest>(kQuestLocal, kPlugin) : nullptr;
        if (!g_quest) {
            logger::info("HOLDPOOL: quest 0x{:03X} in '{}' not found — the hold pool is INERT (the ESP record "
                         "has not been added yet; generic NPCs keep normal respawn behaviour)", kQuestLocal, kPlugin);
            return;
        }
        logger::info("HOLDPOOL: '{}' resolved ({} aliases in the record, running={})",
                     g_quest->GetFormEditorID() ? g_quest->GetFormEditorID() : "PPB_HoldPoolQuest",
                     g_quest->aliases.size(), g_quest->IsRunning() ? 1 : 0);
        Resync();
    }

    bool IsHeldByUs(RE::Actor* a, bool* undressed)
    {
        if (undressed) *undressed = false;
        if (!a || !g_quest) return false;
        const std::uint32_t fid = a->GetFormID();
        for (int i = 0; i < kAliases; ++i) {
            const bool receipt = (g_slots[i].actorFid == fid);
            if (EngineHeld(i) == fid || receipt) {
                if (undressed && receipt) *undressed = g_slots[i].undressed;
                return true;
            }
        }
        return false;
    }

    int Count()
    {
        int n = 0;
        for (int i = 0; i < kAliases && g_quest; ++i) if (EngineHeld(i)) ++n;
        return n;
    }

    bool Hold(RE::Actor* a, const char* why)
    {
        if (!a) return false;
        if (!g_quest) {
            if (!g_saidAbsent) { g_saidAbsent = true; logger::info("HOLDPOOL: Hold requested but the pool is inert (no ESP record)"); }
            return false;
        }
        if (a->IsPlayerRef()) return false;
        const std::uint32_t fid = a->GetFormID();
        const char* nm = NameOf(a);
        if (auto* npc = a->GetActorBase(); npc && npc->IsUnique()) {
            logger::info("HOLDPOOL {:08X} '{}': UNIQUE — already persistent by nature, not pooled", fid, nm);
            return false;
        }
        if (!IsHeldByUs(a) && HeldByAnotherQuest(a)) {
            logger::info("HOLDPOOL {:08X} '{}': another quest already holds her (alias present) — not pooled", fid, nm);
            return false;
        }
        return HoldImpl(a, why, false, nullptr);
    }

    void NoteRip(RE::Actor* a, const char* piece)
    {
        if (!a || !g_quest || a->IsPlayerRef() || TrulyDead(a)) return;
        if (!OutfitGuard::IsActive()) return;
        const int owns = OutfitGuard::OwnsOutfitItems(a);
        if (owns < 0) return;
        if (owns == 0) { TrackUndressed(a, piece); return; }

        const std::uint32_t fid = a->GetFormID();
        const double due = NowS() + kRecheckS;
        Candidate* freeC = nullptr;
        for (auto& c : g_cand) {
            if (c.fid == fid) { c.dueAt = due; return; }
            if (!c.fid && !freeC) freeC = &c;
        }
        if (freeC) *freeC = Candidate{ fid, due };
        else logger::info("HOLDPOOL {:08X}: re-check queue full — this rip is judged on its immediate read only", fid);
    }

    void Release(RE::Actor* a, const char* why)
    {
        if (!a || !g_quest) return;
        const std::uint32_t fid = a->GetFormID();
        for (int i = 0; i < kAliases; ++i) {
            const std::uint32_t eng = EngineHeld(i);
            if (eng != fid && g_slots[i].actorFid != fid) continue;
            if (eng == fid) Dispatch("DoRelease", std::int32_t(g_quest->GetFormID()), i, 0, false);
            g_slots[i] = Slot{};
            logger::info("HOLDPOOL {:08X}: released alias {} ({})", fid, i, why ? why : "");
        }
    }

    void OnFrame()
    {
        if (!g_quest) return;
        const double now = NowS();
        if (now - g_lastSweep < 1.0) return;
        g_lastSweep = now;

        for (auto& c : g_cand) {
            if (!c.fid || now < c.dueAt) continue;
            const std::uint32_t cf = c.fid;
            c = Candidate{};
            auto* f = RE::TESForm::LookupByID(cf);
            auto* a = f ? f->As<RE::Actor>() : nullptr;
            if (!a || TrulyDead(a) || !OutfitGuard::IsActive()) continue;
            if (OutfitGuard::OwnsOutfitItems(a) == 0) TrackUndressed(a, nullptr);
        }

        for (int i = 0; i < kAliases; ++i) {
            Slot& s = g_slots[i];
            const std::uint32_t eng = EngineHeld(i);

            if (IsPending(s, eng)) {
                if (!s.dispatched) {
                    if (eng == 0) {                                   // the eviction's Clear has landed
                        Dispatch("DoHold", std::int32_t(g_quest->GetFormID()), i, std::int32_t(s.actorFid), true);
                        s.dispatched = true; s.pendingSince = now;
                        logger::info("HOLDPOOL {:08X}: deferred hold dispatched into alias {}", s.actorFid, i);
                    } else if (now - s.pendingSince > kPendingS) {
                        logger::info("HOLDPOOL: alias {} still holds {:08X} {:.0f}s after its release was sent — "
                                     "dropping the deferred hold of {:08X}", i, eng, now - s.pendingSince, s.actorFid);
                        s = Slot{ eng, now, 0.0, false };
                    }
                    continue;
                }
                if (now - s.pendingSince > kPendingS) {
                    logger::info("HOLDPOOL: alias {} expected {:08X} but the engine holds {:08X} — hold did not land "
                                 "(quest not running? alias not optional?); dropping the receipt", i, s.actorFid, eng);
                    s = eng ? Slot{ eng, now, 0.0, false } : Slot{};
                }
                continue;
            }

            if (eng == 0) { if (s.actorFid) s = Slot{}; continue; }   // released elsewhere (Clear landed)

            if (s.actorFid == 0) { s = Slot{ eng, now, 0.0, false }; }  // engine holds someone we had no receipt for
            else if (s.pendingSince != 0.0) {
                s.pendingSince = 0.0;                                 // confirmed by the engine
                logger::info("HOLDPOOL {:08X}: alias {} confirmed by the engine — she is persistent now", eng, i);
            }

            auto* f = RE::TESForm::LookupByID(eng);
            auto* a = f ? f->As<RE::Actor>() : nullptr;
            const char* reason = !a ? "actor gone" : (TrulyDead(a) ? "dead — let her respawn" : nullptr);
            if (!reason) {

                if (!s.reasonKnown) Classify(s, a, i);
                if (s.undressed) {
                    std::uint32_t cur[kMaxBase];
                    const int cn = WornOrdinary(a, cur, kMaxBase);
                    std::uint32_t fresh = 0;
                    for (int k = 0; k < cn && !fresh; ++k) {
                        bool known = false;
                        for (int m = 0; m < s.baseN; ++m) if (s.base[m] == cur[k]) { known = true; break; }
                        if (!known) fresh = cur[k];
                    }
                    if (fresh) {
                        Dispatch("DoRelease", std::int32_t(g_quest->GetFormID()), i, 0, false);
                        logger::info("HOLDPOOL {:08X} '{}': DRESSED again — wearing '{}' ({:08X}), which she did not have "
                                     "on when PPB stripped her -> undressed tracking ENDS, alias {} released; the engine's "
                                     "own outfit rules apply to her again", eng, NameOf(a), ArmourName(fresh), fresh, i);
                        s = Slot{};
                    }
                }
                continue;
            }
            Dispatch("DoRelease", std::int32_t(g_quest->GetFormID()), i, 0, false);
            logger::info("HOLDPOOL {:08X}: released alias {} ({})", eng, i, reason);
            s = Slot{};
        }
    }
}
