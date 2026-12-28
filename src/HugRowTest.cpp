// HugRowTest.cpp - test guest for garment fitting (developer switch)
#include "PCH.h"
#include "breast/BreastCommon.h"
#include "RigWorld.h"
#include "PpbRigWorldAPI.h"
#include "Tuning.h"
#include "V8Rule.h"
#include "CapsuleDescriptor.h"

#include <algorithm>
#include <cstring>
#include <iterator>
#include <string>
#include <vector>

namespace HugRowTest {
    namespace {
        constexpr std::uint32_t kGroupLo = 0xF900, kGroupHi = 0xF90F;
        PPBRW::IRigWorldInterface1* g_rw = nullptr;
        std::uint32_t               g_id = 0;
        bool                        g_regFailed = false;
        int                         g_preset = 0;
        struct Lease {
            std::uint32_t id{ 0 };
            int           sent{ -1 };

            const char*     fam{ nullptr };
            bool            man{ false };
            std::uint64_t   resent{ 0 };
            bool            resentRef{ false };
            PPBRW::HugTaken took{};
            bool            tookSaid{ false };
            bool            tookRef{ false };
        };
        std::vector<Lease> g_leases;

        PPBRW::HugRow Row(const char* a_name, float a_inset) {
            PPBRW::HugRow r{};
            std::strncpy(r.name, a_name, sizeof(r.name) - 1);
            r.insetU   = a_inset;
            r.reserved = 0;
            return r;
        }
#include "HugRowTestNames.inc"
        const DevFamNames* MenListOf(const DevFamNames* a_tab, std::size_t a_n, const char* a_fam) {
            for (std::size_t i = 0; a_fam && i < a_n; ++i)
                if (std::strcmp(a_tab[i].fam, a_fam) == 0) return &a_tab[i];
            return nullptr;
        }
        std::vector<PPBRW::HugRow> Preset(int a_p, const Lease& a_l) {
            std::vector<PPBRW::HugRow> v;
            if (a_p == 9 || a_p == 10) {
                const DevFamNames* m = a_p == 9 ? MenListOf(kAllRows, std::size(kAllRows), a_l.fam) : MenListOf(kUpperRows, std::size(kUpperRows), a_l.fam);
                for (int i = 0; m && i < m->n; ++i) v.push_back(Row(m->names[i], 0.5f));
                return v;
            }
            if (a_p >= 6 && a_p <= 8) {
                const DevFamNames* m = a_l.man ? (a_p == 8 ? MenListOf(kMenAll, std::size(kMenAll), a_l.fam) : MenListOf(kMenHip, std::size(kMenHip), a_l.fam)) : nullptr;
                for (int i = 0; m && i < m->n; ++i) v.push_back(Row(m->names[i], 0.5f));
                return v;
            }
            if (a_p == 1 || a_p == 2 || a_p == 4)
                for (const char* n : { "WcCom", "WcButtR", "WcButtL", "WcSpine0Part1", "WcSpine0Part2R", "WcSpine0Part3L" }) v.push_back(Row(n, 0.5f));
            if (a_p == 2)
                for (const char* n : { "WcThighPart3R", "WcThighPart3L" }) v.push_back(Row(n, 0.5f));
            if (a_p == 3) {
                for (const char* n : { "WcSpine2Part4R", "WcSpine2Part5L", "WcSpine2Part1R", "WcSpine2Part2L" }) v.push_back(Row(n, 0.5f));
                for (const char* n : { "WcBreastUpperR", "WcBreastLowerR", "WcBreastUpperL", "WcBreastLowerL", "WcSpine2Part3" }) v.push_back(Row(n, 0.f));
            }
            if (a_p == 4) {
                v.push_back(Row("WcComUpper", 0.f));
                v.push_back(Row("NoSuchRow", 0.5f));
                PPBRW::HugRow full{};
                std::memset(full.name, 'X', sizeof full.name);
                v.push_back(full);
            }
            return v;
        }
        std::uint8_t Rule(void*, std::uint32_t, std::uint32_t) { return PPBRW::kPairContinue; }
        void Frame(void*, const PPBRW::FrameInfo* a_f) {
            if (!g_rw || !g_id || !a_f || !(a_f->flags & PPBRW::kFrameHostOn)) return;
            for (Lease& l : g_leases) {

                const bool resend = g_preset == 7 && l.sent == 7;
                if (l.sent != g_preset || resend) {
                    const std::vector<PPBRW::HugRow> rows = Preset(g_preset, l);
                    const bool ok = (g_preset == 5 || rows.empty()) ? g_rw->SetHugRows(g_id, l.id, nullptr, 0u)
                                                                    : g_rw->SetHugRows(g_id, l.id, rows.data(), static_cast<std::uint32_t>(rows.size()));
                    if (resend) {
                        if (ok) ++l.resent;
                        else if (!l.resentRef) {
                            l.resentRef = true;
                            logger::info("HUGROWTEST {:08X}: slot 21 re-send (preset 7) REFUSED (refusal {}) - said once", l.id, g_rw->GetLastRefusal(g_id));
                        }
                    } else
                        logger::info("HUGROWTEST {:08X}: slot 21 SetHugRows preset {} ({} row(s){}) -> {}{}{}", l.id, g_preset, rows.size(),
                                     g_preset >= 6 ? fmt::format(", {} {}", l.fam ? l.fam : "family not resolved yet", g_preset >= 9 ? "(her / his family's names)" : l.man ? "(a man: his family's names)" : "(not a man: an EMPTY list)")
                                                   : std::string(),
                                     ok ? "stored" : "REFUSED", ok ? std::string() : fmt::format(" (refusal {})", g_rw->GetLastRefusal(g_id)),
                                     g_preset == 7 ? " - preset 7: this list is sent AGAIN in every window from now on (the unchanged re-send)" : "");
                    l.sent = g_preset;
                }

                PPBRW::HugTaken tk{};
                if (g_rw->GetHugRowsTaken(g_id, l.id, &tk)) {
                    if (!l.tookSaid || std::memcmp(&tk, &l.took, sizeof tk) != 0) {
                        static constexpr const char* kState[] = { "PPB ACTS", "STORED ONLY (rwHugRows 0)", "NO LEASE", "NO LIST (none / count 0 / a new generation)",
                                                                  "NO HUG ROW (a child / a LEGACY NPC)" };
                        logger::info("HUGROWTEST {:08X} ({}): slot 22 GetHugRowsTaken (preset {}) -> {}: named {}, acts on {} (FITTED {}, kept from growing {}, fitting {}), "
                                     "ignored {}, waiting {} | size {}", l.id, l.fam ? l.fam : "?", g_preset, tk.state < std::size(kState) ? kState[tk.state] : "a state this tenant does not know",
                                     tk.named, tk.acts, tk.fitted, tk.kept, tk.fitting, tk.ignored, tk.waiting, tk.size);
                        l.took     = tk;
                        l.tookSaid = true;
                    }
                } else if (!l.tookRef) {
                    l.tookRef = true;
                    logger::info("HUGROWTEST {:08X}: slot 22 GetHugRowsTaken REFUSED (refusal {}) - said once per lease", l.id, g_rw->GetLastRefusal(g_id));
                }
            }
        }

        void ResolveFamily(Lease& a_l) {
            if (a_l.fam) return;
            RE::Actor* const                     a       = RE::TESForm::LookupByID<RE::Actor>(a_l.id);
            bool                                 unknown = false;
            const CapsuleDescriptor::FamilyDesc* fd      = a ? CapsuleDescriptor::PeekNewFamilyOf(a, &unknown) : nullptr;
            if (!fd || !fd->key) return;
            a_l.fam = fd->key;
            a_l.man = fd->sex == 'M';
            if (g_preset >= 6) a_l.sent = -1;
        }
        void Notice(void*, const PPBRW::Notice* a_n) {
            if (!a_n) return;

            std::erase_if(g_leases, [&](const Lease& l) { return l.id == a_n->actorFormId && (a_n->why == PPBRW::kWhyRefused || a_n->why == PPBRW::kWhyGameLoad); });
            for (Lease& l : g_leases)
                if (l.id == a_n->actorFormId) l.sent = -1;
        }
    }  // namespace

    void HostTick(PPBRW::IRigWorldInterface1* a_iface, bool a_hostOn, std::uint64_t) {
        const int preset = ObjectHold::RwHugRowsDevPreset();
        if (preset == 0 && !g_id) return;
        g_rw = a_iface;
        if (!g_rw) return;
        if (!g_id && preset >= 1 && !g_regFailed) {
            PPBRW::TenantDesc d{};
            d.size          = sizeof(d);
            d.headerVersion = PPBRW::kVersion;
            d.name          = "PPB hug-row test (DEV)";
            d.pairRule      = &Rule;
            d.frame         = &Frame;
            d.notice        = &Notice;
            d.partMask      = 1u << 23;
            d.groupLo       = kGroupLo;
            d.groupHi       = kGroupHi;
            g_id = g_rw->RegisterTenant(&d);
            if (!g_id) {
                g_regFailed = true;
                logger::warn("HUGROWTEST: the DEV hug-row tenant could not register (refusal {}) - rwHugRowsDev does nothing this session", g_rw->GetLastRefusal(0));
                return;
            }
            logger::info("HUGROWTEST: the DEV hug-row tenant registered (id {}, header version {}; the host answers GetVersion {}) - it leases only an NPC another "
                         "tenant holds, hosts nothing, votes far 1 / step 0 there and names rows by slot 21 (preset {})", g_id, PPBRW::kVersion, g_rw->GetVersion(), preset);
        }
        if (!g_id) return;
        if (!a_hostOn || preset == 0) {
            if (!g_leases.empty()) {
                for (const Lease& l : g_leases) g_rw->ReleaseWorld(g_id, l.id);
                logger::info("HUGROWTEST: {} - {} lease(s) released (their lists end with them)", preset == 0 ? "rwHugRowsDev 0" : "rigWorld 0", g_leases.size());
                g_leases.clear();
            }
            g_preset = 0;
            return;
        }
        if (preset != g_preset) {
            if (g_preset == 7)
                for (const Lease& l : g_leases)
                    logger::info("HUGROWTEST {:08X}: preset 7 ends - preset 6's list was sent again {} time(s) unchanged (harmless if this window of PPB.log holds no "
                                 "new RIGWORLD HUGROWS line and no 'her hug rows changed' RESIZED reason for her)", l.id, l.resent);
            g_preset = preset;
            for (Lease& l : g_leases) {
                l.sent      = -1;
                l.resent    = 0;
                l.resentRef = false;
            }
        }
        for (Lease& l : g_leases) ResolveFamily(l);

        std::vector<std::uint32_t> others;
        RigWorld::LeasedByOthers(g_id, others);
        for (const std::uint32_t id : others) {
            if (std::any_of(g_leases.begin(), g_leases.end(), [&](const Lease& l) { return l.id == id; })) continue;
            if (!g_rw->RequestWorld(g_id, id)) continue;
            g_rw->SetFarWanted(g_id, id, 1u);
            g_rw->SetStepWanted(g_id, id, false);
            g_leases.push_back({ id, -1 });
            ResolveFamily(g_leases.back());
            logger::info("HUGROWTEST {:08X}: leased (another tenant holds her world; far 1, step 0) - preset {} goes in our next window{}", id, g_preset,
                         g_leases.back().fam ? fmt::format(" ({}{})", g_leases.back().fam, g_leases.back().man ? ", a man" : "") : std::string(" (family not resolved yet)"));
        }
        for (auto it = g_leases.begin(); it != g_leases.end();) {
            if (std::find(others.begin(), others.end(), it->id) != others.end()) { ++it; continue; }
            g_rw->ReleaseWorld(g_id, it->id);
            logger::info("HUGROWTEST {:08X}: released (no other tenant holds her any more)", it->id);
            it = g_leases.erase(it);
        }
    }

    void ClearOnLoad() {
        g_leases.clear();
        g_preset = 0;
    }
}
