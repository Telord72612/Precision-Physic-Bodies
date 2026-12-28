// OStrandsLink.cpp - asks OStrands and Squirt FX for their effects
#include "OStrandsLink.h"

#include "CapFix.h"
#include "CapsuleDescriptor.h"
#include "DismemberGuard.h"
#include "BodyPartSurface.h"
#include "HandBox.h"
#include "PpbApi.h"
#include "StrandRule.h"
#include "StrokeSliceRule.h"
#include "TouchReaders.h"
#include "Tuning.h"
#include "YoungRace.h"
#include "breast/Engine.h"
#include "lips/HavokLips.h"
#include "pelvis/HavokPelvis.h"
#include "shlong/HavokShlong.h"

#include <windows.h>

#include <algorithm>
#include <string>
#include <unordered_map>
#include <vector>

namespace logger = SKSE::log;

namespace PpbStrands {

    namespace {
        namespace SR = StrandRule;
        namespace E  = PpbBreast::Engine;
        namespace CD = CapsuleDescriptor;
        constexpr float kU2M = E::kSkyrimToHavok;

        struct LinkTable {
            std::uint32_t bytes;
            std::uint32_t version;    // 1
            bool (*setPair)(std::uint32_t a_channel, std::uint32_t a_giverId, std::uint32_t a_receiverId, std::uint32_t a_act);
            void* setPairsUnused;
            bool (*clearChannel)(std::uint32_t a_channel);
            void (*clearAll)();
            void* climaxUnused;
        };
        static_assert(sizeof(LinkTable) == 48);
        using GetTableFn = const LinkTable* (*)();

        const LinkTable* g_os    = nullptr;
        bool             g_squirt = false;
        bool             g_sceneWas = false;
        SR::Pairs        g_pairs;
        SR::Squirts      g_counts;
        double           g_sqNowS = 0.0;

        namespace SSR = StrokeSliceRule;
        SSR::Strokes     g_strokes;
        double           g_strokeNowS = 0.0;

        bool  LinkOn() { const float v = ObjectHold::g_tune.ostrLink; return std::isfinite(v) ? v >= 0.5f : true; }
        SR::Need NeedNow() { return SR::Need{ SR::NeedOf(ObjectHold::g_tune.sqfxDeepHits, 5), SR::NeedOf(ObjectHold::g_tune.sqfxSwipes, 30) }; }
        float SquirtWindowS() { return SR::WindowOf(ObjectHold::g_tune.sqfxWindowS); }
        std::string WithinText() { const float w = SquirtWindowS(); return w > 0.f ? fmt::format(" within {:g} s", w) : std::string(); }
        bool     g_noOral = false;
        float KeepU() { const float v = ObjectHold::g_tune.ostrKeepU; return std::isfinite(v) ? (v > 0.f ? v : 0.f) : 14.f; }
        bool  SquirtOn() { const float v = ObjectHold::g_tune.sqfxLink; return std::isfinite(v) ? v >= 0.5f : true; }
        bool  StrokesOn() { return SSR::OnOf(ObjectHold::g_tune.apiStrokes); }
        float StrokeSliceS() { return SSR::SliceOf(ObjectHold::g_tune.apiStrokeSliceS); }

        class Pass {
        public:
            explicit operator bool() const { return her != nullptr; }
            RE::Actor* Her() const { return her; }
            RE::Actor* Partner() const { return partner; }

        private:
            friend Pass StrandActorsOk(RE::Actor* a_her, RE::Actor* a_partner, int a_place, const char** a_why);
            RE::Actor*  her{ nullptr };
            RE::Actor*  partner{ nullptr };
        };
        SR::Facts FactsOf(RE::Actor* a)
        {
            SR::Facts f;
            if (!a) return f;
            f.there         = true;
            f.player        = a->IsPlayerRef();
            auto*      base = a->GetActorBase();
            auto*      rec  = base ? base->GetRace() : nullptr;
            auto*      now  = a->GetRace();
            if (!base || !rec || !now) return f;
            f.baseRace      = true;

            f.child         = rec->IsChildRace() || now->IsChildRace() || YoungRace::Is(rec) || YoungRace::Is(now) || YoungRace::IsActor(a) || PpbApi::IsChildActor(a);
            f.excluded      = PpbApi::IsExcludedActor(a);
            f.werewolf      = GrabDiag::IsWerewolfActor(a);
            f.dismembered   = DismemberGuard::IsExcluded(a);
            return f;
        }
        Pass StrandActorsOk(RE::Actor* a_her, RE::Actor* a_partner, int a_place, const char** a_why)
        {
            const SR::Facts h = FactsOf(a_her), p = FactsOf(a_partner);
            const bool      part = h.there && (a_place == SR::kMouth ? PpbLips::Owns(a_her->GetFormID())
                                               : a_place == SR::kVaginal && PpbPelvis::OpeningStands(a_her->GetFormID(), 0));
            const char* const why = SR::Refuse(h, p, part);
            if (a_why) *a_why = why;
            Pass o;
            if (why) return o;
            o.her     = a_her;
            o.partner = a_partner;
            return o;
        }

        bool SendPair(int a_channel, const Pass& a_ok, int a_act)
        {
            if (!a_ok || !g_os || a_act < 0) return false;
            return g_os->setPair(static_cast<std::uint32_t>(a_channel), a_ok.Partner()->GetFormID(), a_ok.Her()->GetFormID(), static_cast<std::uint32_t>(a_act));
        }

        bool SendSquirt(const Pass& a_ok, const std::string& a_text)
        {
            if (!a_ok || !g_squirt) return false;

            const auto  at    = a_ok.Her()->GetPosition();
            const float p[3]  = { at.x, at.y, at.z };
            float       nearU = 0.f;
            if (const int no = PpbShlong::FluidNo(p, nearU)) {
                logger::info("SQFX: no squirt - {} person(s) not read as an adult close by, the nearest {:.0f} u from her [the child guard]", no, nearU);
                return false;
            }
            auto* src = SKSE::GetModCallbackEventSource();
            if (!src) return false;
            SKSE::ModCallbackEvent ev{ "SquirtFX_Squirt", "", 0.f, a_ok.Her() };
            src->SendEvent(&ev);
            const bool told = PpbApi::SendAdult("PPB_Squirt", a_text, 1.f, a_ok.Her());
            logger::info("SQUIRT PPB_Squirt '{}' {:08X} {}", a_text, a_ok.Her()->GetFormID(), told ? "sent" : "NOT sent (the adult gate, or no event source)");
            return true;
        }

        std::string NameOf(std::uint32_t a_id)
        {
            auto*       a = RE::TESForm::LookupByID<RE::Actor>(a_id);
            const char* n = a ? a->GetName() : nullptr;
            return fmt::format("{:08X} '{}'", a_id, n && *n ? n : "?");
        }

        struct Port {
            Pass Gate(std::uint32_t a_her, int a_place)
            {
                const char* why = nullptr;
                Pass        p   = StrandActorsOk(RE::TESForm::LookupByID<RE::Actor>(a_her), RE::PlayerCharacter::GetSingleton(), a_place, &why);
                static std::unordered_map<std::uint64_t, const char*> s_said;
                const std::uint64_t key = (static_cast<std::uint64_t>(a_her) << 1) | static_cast<std::uint64_t>(a_place & 1);
                if (why) {
                    const char*& was = s_said[key];
                    if (was != why) logger::info("OSTR REFUSED {} {}: {} - no strand, no count, no squirt", NameOf(a_her), SR::PlaceName(a_place), why);
                    was = why;
                } else if (!s_said.empty())
                    s_said.erase(key);
                return p;
            }
            bool Set(int a_probe, const Pass& a_ok, std::uint32_t a_her, int a_place, int a_act)
            {
                const bool ok = SendPair(a_probe, a_ok, a_act);
                if (!ok && a_act == SR::kActOralFinger) {
                    g_noOral = true;
                    logger::info("OSTR PAIR NONE {} mouth by {}: this 0_OStrands.dll refused act 11 (a finger in a mouth: the build of 12-21 has it) - no strand from a finger in a mouth, not asked "
                                 "again this session; everything else works", NameOf(a_her), SR::ProbeName(a_probe));
                    return false;
                }
                logger::info("OSTR PAIR SET {} {} by {}{}", NameOf(a_her), SR::PlaceName(a_place), SR::ProbeName(a_probe),
                             ok ? fmt::format(" (channel {}, act {})", a_probe, a_act) : std::string(" - REFUSED by OStrands"));
                return true;
            }
            void Clear(int a_probe, std::uint32_t a_her, int a_place, const char* a_why)
            {
                if (g_os) (void)g_os->clearChannel(static_cast<std::uint32_t>(a_probe));
                logger::info("OSTR PAIR CLEAR {} {} by {}: {}", NameOf(a_her), SR::PlaceName(a_place), SR::ProbeName(a_probe), a_why);
            }
            bool Knows(int a_act) const { return a_act != SR::kActOralFinger || !g_noOral; }
            bool Squirt(const Pass& a_ok, const std::string& a_text) { return SendSquirt(a_ok, a_text); }
            void Counted(std::uint32_t a_her, int a_deep, int a_swipe, bool a_fire, bool a_sent)
            {
                logger::info("SQFX: {} deep hits {}/{} | swipes {}/{}{}{}", NameOf(a_her), a_deep, NeedNow().deep, a_swipe, NeedNow().swipe, WithinText(),
                             !a_fire ? "" : a_sent ? " -> squirt (SquirtFX_Squirt sent; both counts start again)" : " -> squirt NOT sent (somebody close by, said above, or no event source)");
            }
        };

        struct StrokeCensus { int clit = 0, deep = 0, opened = 0, sent = 0, notSent = 0, dropped = 0; };
        StrokeCensus g_sc;
        double       g_scAtS = 0.0;
        void StrokeSaid(const SSR::Slice& a_s, float a_lenS, const std::string& a_what)
        {
            logger::info("API STROKES {} clit {} deep {} hand {} slice {:.1f} s {}", NameOf(a_s.her), a_s.clit, a_s.deep, a_s.hand, a_lenS, a_what);
        }
        void SendStrokes(const SSR::Slice& a_s, float a_lenS)
        {
            auto* const a    = RE::TESForm::LookupByID<RE::Actor>(a_s.her);
            const auto  life = a ? a->GetLifeState() : RE::ACTOR_LIFE_STATE::kDead;
            if (!a || life == RE::ACTOR_LIFE_STATE::kDead || life == RE::ACTOR_LIFE_STATE::kDying) {
                ++g_sc.dropped;
                StrokeSaid(a_s, a_lenS, !a ? "DROPPED untold: she is gone" : "DROPPED untold: she is dead");
                return;
            }
            const std::string t    = SSR::Text(a_s.clit, a_s.deep, a_s.hand);
            const bool        told = PpbApi::SendAdult("PPB_Strokes", t, a_lenS, a);
            ++(told ? g_sc.sent : g_sc.notSent);
            StrokeSaid(a_s, a_lenS, told ? "sent '" + t + "'" : std::string("NOT sent (the adult gate, or no event source)"));
        }

        struct StrokePort {
            Port& p;
            bool  Gate(std::uint32_t a_her) { return static_cast<bool>(p.Gate(a_her, SR::kVaginal)); }
            void  Dropped(const SSR::Slice& a_s, const char* a_why)
            {
                ++g_sc.dropped;
                StrokeSaid(a_s, StrokeSliceS(), std::string("DROPPED untold: ") + a_why);
            }
            void Counted(std::uint32_t a_her, int a_ev, const SSR::Slice& a_now, bool a_opened)
            {
                g_sc.clit += (a_ev & 2) ? 1 : 0;
                g_sc.deep += a_ev & 1;
                if (!a_opened) return;
                ++g_sc.opened;
                logger::info("API STROKES {} slice OPEN at {:.2f} s by {} (hand {})", NameOf(a_her), a_now.openS, (a_ev & 2) ? "a clitoris stroke" : "a deep hit", a_now.hand);
            }
        };

        bool StrokesTick()
        {
            if (!StrokesOn()) {
                if (g_strokes.Any()) {
                    logger::info("API STROKES: apiStrokes 0 - {} open slice(s) dropped untold, every count forgotten", g_strokes.book.Open());
                    g_strokes.Forget();
                }
                return false;
            }
            g_strokeNowS += SSR::DtOf(RE::GetSecondsSinceLastFrame());
            const float len = StrokeSliceS();
            g_strokes.book.Due(g_strokeNowS, len, [len](const SSR::Slice& a_s) { SendStrokes(a_s, len); });
            if (g_strokeNowS - g_scAtS >= 10.0) {
                const StrokeCensus& c = g_sc;
                if (c.clit || c.deep || c.opened || c.sent || c.notSent || c.dropped || g_strokes.book.Any())
                    logger::info("API STROKES CENSUS {:.0f} s: counted clitoris {} deep {} | slices opened {}, sent {}, NOT sent {}, dropped {} | open now {} | women on record {}",
                                 g_strokeNowS - g_scAtS, c.clit, c.deep, c.opened, c.sent, c.notSent, c.dropped, g_strokes.book.Open(), g_strokes.c.size());
                g_sc    = StrokeCensus{};
                g_scAtS = g_strokeNowS;
            }
            return true;
        }

        void DropPairs(const char* a_why)
        {
            if (g_pairs.Any()) {
                if (g_os) g_os->clearAll();
                logger::info("OSTR CLEAR ALL: {}", a_why);
            }
            g_pairs.Forget();
        }

        constexpr int kTips = 9;
        constexpr int ProbeOf(int a_tip) { return a_tip == 0 ? SR::kShaft : a_tip <= 4 ? SR::kHandR : SR::kHandL; }
        bool ShaftTip(float o[3])
        {
            PpbLips::ShaftView v;
            if (!PpbLips::ShaftOnce(v) || v.n <= 0) return false;
            int   bi = -1;
            bool  bB = false;
            float bd = -1.f;
            for (int i = 0; i < v.n && i < 32; ++i)
                for (int e = 0; e < 2; ++e) {
                    const float* q = e ? v.b[i] : v.a[i];
                    const float  d = q[0] * q[0] + q[1] * q[1] + q[2] * q[2];
                    if (d > bd) { bd = d; bi = i; bB = e != 0; }
                }
            if (bi < 0) return false;
            const float* q  = bB ? v.b[bi] : v.a[bi];
            const float* q2 = bB ? v.a[bi] : v.b[bi];
            const float  d[3] = { q[0] - q2[0], q[1] - q2[1], q[2] - q2[2] };
            const float  l    = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
            float        tl[3], tw[3];
            for (int k = 0; k < 3; ++k) tl[k] = q[k] + (l > 1e-6f ? d[k] / l * v.r[bi] : 0.f);
            E::MulVec(v.R0, tl, tw);
            for (int k = 0; k < 3; ++k) o[k] = (v.P0[k] + tw[k]) / kU2M;
            return std::isfinite(o[0]) && std::isfinite(o[1]) && std::isfinite(o[2]);
        }

        struct MouthAt { float e0[3], e1[3], er, d0[3], d1[3], dr, at[3]; };
        bool MouthOf(RE::Actor* a, MouthAt& o)
        {
            const CD::FamilyDesc* f = CD::NewFamilyOf(a);
            if (!f || !f->slots[3].children) return false;
            static std::unordered_map<const CD::FamilyDesc*, std::pair<int, int>> s_at;
            auto it = s_at.find(f);
            if (it == s_at.end()) {
                std::pair<int, int> c{ -1, -1 };
                const int           end = CD::PartAddressEnd(f, 3);
                for (int k = 0; k < end; ++k) {
                    const CD::ChildDesc* row = CD::RowIn(f, 3, false, k);
                    if (!row) continue;
                    if (row->role == CD::Role::MouthSensorEntrance) c.first = k;
                    if (row->role == CD::Role::MouthSensorDeep) c.second = k;
                }
                it = s_at.emplace(f, c).first;
            }
            if (it->second.first < 0 || it->second.second < 0) return false;
            if (!BodyPartSurface::ReadAddressU(a, f, 3, false, it->second.first, o.e0, o.e1, &o.er) ||
                !BodyPartSurface::ReadAddressU(a, f, 3, false, it->second.second, o.d0, o.d1, &o.dr))
                return false;
            for (int k = 0; k < 3; ++k) o.at[k] = 0.5f * (o.e0[k] + o.e1[k]);
            return true;
        }
        void AddSight(std::vector<SR::Sight>& v, std::uint32_t a_her, int a_place, int a_probe, bool a_in, float a_distU)
        {
            for (auto& s : v)
                if (s.her == a_her && s.place == a_place && s.probe == a_probe) {
                    s.inside = s.inside || a_in;
                    s.distU  = (std::min)(s.distU, a_distU);
                    return;
                }
            v.push_back(SR::Sight{ a_her, a_place, a_probe, a_in, a_distU });
        }
    }  // namespace

    void OnDataLoaded()
    {
        std::string os;
        if (const HMODULE m = ::GetModuleHandleA("0_OStrands.dll")) {
            const auto       get = reinterpret_cast<GetTableFn>(reinterpret_cast<void*>(::GetProcAddress(m, "OStrands_GetAPI_V1")));
            const LinkTable* t   = get ? get() : nullptr;
            if (t && t->version == 1u && t->bytes >= sizeof(LinkTable) && t->setPair && t->clearChannel && t->clearAll) {
                g_os = t;
                os   = fmt::format("found (0_OStrands.dll, link V{}, {} bytes)", t->version, t->bytes);
            } else
                os = get ? "0_OStrands.dll is loaded but its link is another version - no strands from PPB"
                         : "0_OStrands.dll is loaded WITHOUT the outside link (OStrands_GetAPI_V1: the \"OStrands for PPB\" build has it) - no strands from PPB";
        } else
            os = "absent - no strands from PPB";
        g_squirt = ::GetModuleHandleA("SquirtFX.dll") != nullptr;
        logger::info("OSTR LINK: OStrands {} | Squirt FX {} | adults only (PPB's child guard on both actors at every call) | ostrLink {:.0f}, ostrKeepU {:.1f}, sqfxLink {:.0f} | (B109) a finger in a mouth = act 11, at \"Back Of Mouth\" | a squirt after {} deep hits or {} swipes{}", os,
                     g_squirt ? "found (SquirtFX.dll)" : "absent - no squirt from PPB", ObjectHold::g_tune.ostrLink, ObjectHold::g_tune.ostrKeepU, ObjectHold::g_tune.sqfxLink, NeedNow().deep, NeedNow().swipe, WithinText());
        if (StrokesOn())
            logger::info("API STROKES: PPB_Strokes \"<clitoris strokes>|<deep hits>|<R|L|->\", numArg = the slice ({:.1f} s), sender = her, once per woman per slice that holds a stroke | "
                         "counted as the squirt counts (StrandRule CountStep), whatever Squirt FX, OStrands, sqfxLink, sqfxDeepHits, sqfxSwipes say | adults only: the squirt's gate + PpbApi::SendAdult",
                         StrokeSliceS());
    }

    void OnFrame(bool a_rigHost)
    {
        const bool st = StrokesTick();
        g_sqNowS += SSR::DtOf(RE::GetSecondsSinceLastFrame());
        if (!g_os && !g_squirt && !st) return;
        const bool scene = HandBox::IsSceneSuspended();
        if (scene) {
            if (!g_sceneWas) DropPairs("a scene started - OStrands follows it by itself");
            g_sceneWas = true;
            return;
        }
        g_sceneWas = false;
        const bool os = g_os && LinkOn(), sq = g_squirt && SquirtOn();
        if (!os && g_pairs.Any()) DropPairs("ostrLink 0");
        if (!sq) g_counts.Forget();
        if ((!os && !sq && !st) || !a_rigHost) return;
        const bool lips = os && PpbLips::LiveCount() > 0;
        if (PpbPelvis::LiveCount() <= 0 && !lips) {
            if (g_pairs.Any()) DropPairs("no Havok opening and no Havok lips stand any more");
            return;
        }
        float tip[kTips][3]{};
        bool  tipOk[kTips]{};
        tipOk[0] = ShaftTip(tip[0]);
        bool any = tipOk[0];
        for (int h = 0; h < 2; ++h)
            for (int b = 0; b < 4; ++b) {
                tipOk[1 + 4 * h + b] = HandBox::TipWorldU(h, b, tip[1 + 4 * h + b]);
                any = any || tipOk[1 + 4 * h + b];
            }

        Port                             port;
        static std::vector<SR::Sight>    s_sights;
        s_sights.clear();
        static PpbPelvis::StrandWoman    s_w[PpbPelvis::kStrandWomen];
        const int                        nw = PpbPelvis::StrandWomen(tip, tipOk, s_w, PpbPelvis::kStrandWomen);
        const float                      padKey = ObjectHold::ApiExitPadU();
        const float                      pad = std::isfinite(padKey) ? padKey : 0.75f;
        const SR::Need                   need = NeedNow();
        const float                      winS = SquirtWindowS();
        for (int i = 0; i < nw; ++i) {
            const PpbPelvis::StrandWoman& w = s_w[i];
            if (os)
                for (int t = 0; t < kTips; ++t)
                    if (tipOk[t]) AddSight(s_sights, w.id, SR::kVaginal, ProbeOf(t), w.tipIn[t], w.tipDistU[t]);
            if (!sq && !st) continue;
            SR::SqSight q;
            q.her       = w.id;
            q.tip       = tipOk[0];
            q.inCanal   = tipOk[0] && w.tipIn[0];
            q.inU       = w.tipInU[0];
            q.lenU      = w.lenU;
            q.clitTouch = w.clitFinger;
            if (w.clitOk)
                for (int h = 0; h < 2; ++h)
                    for (int b = 0; b < 4; ++b) {
                        float c[3], R[9], hf[3];
                        if (!HandBox::BoxFrameU(h, b, c, R, hf)) continue;
                        if (const float gap = SR::CapBoxGap(w.clitA, w.clitB, w.clitR, c, R, hf); gap < q.clitGapU) { q.clitGapU = gap; q.clitHand = h == 0 ? 'R' : 'L'; }
                    }
            if (sq) g_counts.Step(q, pad, need, g_sqNowS, winS, port);
            if (st) {
                StrokePort sp{ port };
                g_strokes.Step(q, pad, g_strokeNowS, sp);
            }
        }
        if (!os) return;
        if (lips && (any || g_pairs.Any())) {
            std::uint32_t id[PpbPelvis::kStrandWomen];
            const int     nl = PpbLips::Standing(id, PpbPelvis::kStrandWomen);
            for (int i = 0; i < nl; ++i) {
                auto*   a = RE::TESForm::LookupByID<RE::Actor>(id[i]);
                MouthAt m;
                if (!a || !MouthOf(a, m)) continue;
                for (int t = 0; t < kTips; ++t) {
                    if (!tipOk[t]) continue;

                    const bool in = t == 0 ? SR::InMouth(m.e0, m.e1, m.er, m.d0, m.d1, m.dr, tip[t]) : (((t - 1) & 1) != 0 && SR::AtMouthBack(m.d0, m.d1, m.dr, tip[t]));
                    AddSight(s_sights, id[i], SR::kMouth, ProbeOf(t), in, SR::SegPoint(m.at, m.at, tip[t]));
                }
            }
        }
        g_pairs.Step(s_sights.data(), static_cast<int>(s_sights.size()), KeepU(), port);
    }

    void ClearOnLoad()
    {
        DropPairs("a game is being loaded");
        g_counts.Forget();
        if (g_strokes.book.Any()) logger::info("API STROKES: {} open slice(s) dropped untold - a game is being loaded", g_strokes.book.Open());
        g_strokes.Forget();
        g_sceneWas = false;
    }

}
