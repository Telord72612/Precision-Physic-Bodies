// StandLink.cpp - link to the StandPoint mod (developer tests)
#include "PCH.h"
#include "StandLink.h"
#include "StandpointAPI.h"
#include "Ini.h"
#include "RigWorld.h"

#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <deque>
#include <mutex>
#include <string>
#include <system_error>
#include <thread>
#ifndef NOMINMAX
#   define NOMINMAX
#endif
#include <Windows.h>

namespace logger = SKSE::log;

namespace StandLink {
namespace {

    constexpr const char* kDefWalker = "Carmella";
    constexpr const char* kDefTarget = "M'rissi";
    constexpr const char* kDefAnim   = "IdleApplaud2";
    constexpr float       kDefDistCm = 30.f;
    constexpr float       kDefEveryS = 8.f;

    constexpr std::uint32_t kOldestVersion = 0x00090080u;
    constexpr int           kCrowdRoom     = 32;

    std::atomic<StandpointAPI::IStandpoint2*> g_move{ nullptr };

    std::atomic<std::uint32_t> g_gen{ 1 };

    std::atomic<std::uint32_t> g_tickGen{ 1 };
    std::atomic<std::uint32_t> g_ticket{ 0 };

    std::atomic<std::uint32_t> g_waiting{ 0 };

    std::atomic<std::uint32_t> g_staleTasks{ 0 }, g_staleCallbacks{ 0 }, g_staleAnswers{ 0 }, g_lostAnswers{ 0 };

    struct Queued { std::uint32_t gen; Answer a; };
    std::mutex         g_mx;
    std::deque<Queued> g_q;

    void Push(std::uint32_t a_gen, const Answer& a_a) noexcept {
        try {
            std::scoped_lock lk(g_mx);
            g_q.push_back(Queued{ a_gen, a_a });
            g_waiting.fetch_add(1, std::memory_order_release);
        } catch (...) {
            g_lostAnswers.fetch_add(1, std::memory_order_relaxed);
        }
    }

    Answer Never(std::uint32_t a_ticket, const Line& a_line, std::int32_t a_code) {
        Answer a{};
        a.ticket = a_ticket;
        a.kind   = 0;
        a.letter = 'N';
        a.detail = a_code;
        a.who    = a_line.who;
        a.where  = a_line.where;
        return a;
    }
    Answer AnimAnswer(std::uint32_t a_ticket, std::uint32_t a_who, std::int32_t a_code) {
        Answer a{};
        a.ticket = a_ticket;
        a.kind   = 1;
        a.detail = a_code;
        a.who    = a_who;
        return a;
    }

    void* Pack(std::uint32_t a_gen, std::uint32_t a_ticket) {
        return reinterpret_cast<void*>(static_cast<std::uintptr_t>((static_cast<std::uint64_t>(a_gen) << 32) | a_ticket));
    }

    void OnMoveDone(std::uint32_t  , const StandpointAPI::MoveResult& a_r, void* a_user) {
        const auto          packed = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(a_user));
        const std::uint32_t gen    = static_cast<std::uint32_t>(packed >> 32);
        if (gen != g_gen.load(std::memory_order_acquire)) {
            g_staleCallbacks.fetch_add(1, std::memory_order_relaxed);
            return;
        }
        Answer a{};
        a.ticket = static_cast<std::uint32_t>(packed & 0xFFFFFFFFu);
        a.kind   = 0;
        a.letter = a_r.outcome;

        a.detail = (a_r.detail > -100000.f && a_r.detail < 100000.f) ? static_cast<std::int32_t>(a_r.detail) : -1;
        a.who    = a_r.who;
        a.where  = a_r.where;
        a.distCm = a_r.distanceCm;
        a.facing = a_r.facing;
        a.orient = a_r.orientation;
        Push(gen, a);
    }

    void Say(char* a_out, std::size_t a_cap, const std::string& a_text) {
        if (a_out && a_cap) std::snprintf(a_out, a_cap, "%s", a_text.c_str());
    }
    std::string VersionText(std::uint32_t a_v) {
        return fmt::format("{}.{}.{}", (a_v >> 24) & 0xFFu, (a_v >> 16) & 0xFFu, (a_v >> 4) & 0xFFFu);
    }

    struct Cand { std::uint32_t id; float x, y, toHeadU; bool mate; std::string name; };

    std::string Lower(const char* a_s) {
        std::string t = a_s ? a_s : "";
        for (char& c : t)
            if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + 32);
        return t;
    }

    int MatchRank(const std::string& a_nameLower, const std::string& a_textLower) {
        if (a_textLower.empty() || a_nameLower.empty()) return 0;
        if (a_nameLower == a_textLower) return 3;
        if (a_nameLower.rfind(a_textLower, 0) == 0) return 2;
        return a_nameLower.find(a_textLower) != std::string::npos ? 1 : 0;
    }

    int FindByName(const Cand* a_c, int a_n, const char* a_text, int& a_rank) {
        const std::string want = Lower(a_text);
        int               best = -1;
        a_rank = 0;
        for (int i = 0; i < a_n; ++i) {
            const int r = MatchRank(Lower(a_c[i].name.c_str()), want);
            if (r > a_rank) {
                a_rank = r;
                best   = i;
            }
        }
        return best;
    }
    float Between(const Cand& a_a, const Cand& a_b) {
        const float dx = a_a.x - a_b.x, dy = a_a.y - a_b.y;
        return std::sqrt(dx * dx + dy * dy);
    }

    std::string HowByName(const char* a_key, const char* a_text, const char* a_default, int a_rank) {
        char        inFile[64] = "";
        const bool  has = Ini::GetString("Diagnostics", a_key, "", inFile, sizeof(inFile));
        const char* how = a_rank == 3 ? "the whole name" : (a_rank == 2 ? "her name begins with it" : "her name contains it");
        if (has && std::strcmp(inFile, a_text) == 0) return fmt::format("PPB.ini {} '{:.40}' ({})", a_key, a_text, how);
        if (std::strcmp(a_text, a_default) == 0) return fmt::format("the compiled default '{:.40}' ({})", a_text, how);
        return fmt::format("the name read at the start '{:.40}' ({})", a_text, how);
    }

}  // namespace

    void ReadSetup(Setup& a_out) {
        a_out = Setup{};
        Ini::GetString("Diagnostics", "sContactWalker", kDefWalker, a_out.walker, sizeof(a_out.walker));
        Ini::GetString("Diagnostics", "sContactTarget", kDefTarget, a_out.target, sizeof(a_out.target));
        Ini::GetString("Diagnostics", "sContactAnim", kDefAnim, a_out.anim, sizeof(a_out.anim));
        Ini::GetString("Diagnostics", "sContactAnimEnd", "", a_out.animEnd, sizeof(a_out.animEnd));

        const float dist  = Ini::GetFloat("Diagnostics", "fContactDistCm", kDefDistCm);
        const float every = Ini::GetFloat("Diagnostics", "fContactAnimEveryS", kDefEveryS);
        const float pose  = Ini::GetFloat("Diagnostics", "iContactPose", 0.f);
        a_out.distCm     = (std::isfinite(dist) && dist >= 0.f) ? dist : kDefDistCm;
        a_out.animEveryS = std::isfinite(every) ? every : kDefEveryS;
        a_out.pose       = (std::isfinite(pose) && pose >= -0.5f && pose < 3.5f) ? static_cast<int>(pose + 0.5f) : 0;
    }

    bool Ready(std::uint32_t* a_version, char* a_why, std::size_t a_cap) {
        if (a_version) *a_version = 0;
        Say(a_why, a_cap, "");

        const HMODULE h = ::GetModuleHandleA("Standpoint.dll");
        if (!h) {
            Say(a_why, a_cap, "StandPoint is not installed (Standpoint.dll is not loaded)");
            return false;
        }

        std::uint32_t version = 0;
        if (const auto* data = reinterpret_cast<const std::uint32_t*>(reinterpret_cast<const void*>(::GetProcAddress(h, "SKSEPlugin_Version"))))
            version = data[1];
        if (a_version) *a_version = version;

        auto* move = g_move.load(std::memory_order_acquire);
        const bool had = move != nullptr;
        if (!move) {
            StandpointAPI::StandpointMessage msg{};
            if (const auto* messaging = SKSE::GetMessagingInterface())
                messaging->Dispatch(StandpointAPI::StandpointMessage::kGetInterface, &msg, static_cast<std::uint32_t>(sizeof(msg)), "Standpoint");
            if (!msg.GetApiFunction) {
                Say(a_why, a_cap, "StandPoint did not answer the interface message");
                return false;
            }
            move = static_cast<StandpointAPI::IStandpoint2*>(msg.GetApiFunction(2));
            if (!move) {
                Say(a_why, a_cap, "this StandPoint has no move request (interface revision 2; it is older than 0.8.0)");
                return false;
            }
        }

        if (version != 0 && version < kOldestVersion) {
            Say(a_why, a_cap, fmt::format("StandPoint {} is older than 0.9.8 (the oldest build that walked this program in VR)", VersionText(version)));
            return false;
        }
        if (!had) {
            g_move.store(move, std::memory_order_release);
            logger::info("STANDLINK: StandPoint {} (Standpoint.dll export; 0.0.0 = unreadable) - the move interface (revision 2) was handed over; "
                         "request lines are sent inside SKSE tasks, answers come back by callback", VersionText(version));
        }
        return true;
    }

    bool Pick(const Setup& a_setup, Pair& a_out, char* a_why, std::size_t a_cap) {
        a_out = Pair{};
        Say(a_why, a_cap, "");

        RigWorld::CrowdNpc crowd[kCrowdRoom];
        const int          seen = RigWorld::ReadCrowd(crowd, kCrowdRoom);
        Cand               c[kCrowdRoom];
        int                n = 0;
        for (int i = 0; i < seen && i < kCrowdRoom; ++i) {
            auto* a = RE::TESForm::LookupByID<RE::Actor>(crowd[i].id);
            if (!a || !a->Is3DLoaded()) continue;
            if (a->GetLifeState() != RE::ACTOR_LIFE_STATE::kAlive) continue;
            if (a->IsInCombat()) continue;
            const char* nm = a->GetDisplayFullName();
            const auto  p  = a->GetPosition();
            c[n++] = Cand{ crowd[i].id, p.x, p.y, crowd[i].toPlayerU, a->IsPlayerTeammate(), nm ? nm : "" };
        }
        a_out.candidates = n;
        if (n < 2) {
            Say(a_why, a_cap, fmt::format("{} NPC(s) PPB covers stand near you alive, with 3D and out of combat - two are needed", n));
            return false;
        }
        const char* wantW = a_setup.walker;
        const char* wantT = a_setup.target;
        int         rankW = 0, rankT = 0;
        int         w = FindByName(c, n, wantW, rankW);
        int         t = FindByName(c, n, wantT, rankT);
        const bool  nameW = w >= 0, nameT = t >= 0;
        if (nameW && nameT && w == t) {
            Say(a_why, a_cap, fmt::format("the walker's name '{}' and the target's name '{}' both found the same NPC, {:08X} '{}'", wantW, wantT, c[w].id,
                                          c[w].name));
            return false;
        }
        std::string howW, howT;
        if (nameW) howW = HowByName("sContactWalker", wantW, kDefWalker, rankW);
        if (nameT) howT = HowByName("sContactTarget", wantT, kDefTarget, rankT);
        if (!nameW && !nameT) {

            int   bi = -1, bj = -1;
            float bd = 0.f;
            for (int i = 0; i < n; ++i) {
                if (!c[i].mate) continue;
                for (int j = i + 1; j < n; ++j) {
                    if (!c[j].mate) continue;
                    const float d = Between(c[i], c[j]);
                    if (bi < 0 || d < bd) {
                        bi = i;
                        bj = j;
                        bd = d;
                    }
                }
            }
            if (bi < 0) {
                Say(a_why, a_cap, fmt::format("no NPC is named like '{}' or '{}', and fewer than two of the {} near you are your followers", wantW, wantT, n));
                return false;
            }
            const bool iWalks = c[bi].toHeadU > c[bj].toHeadU;
            w    = iWalks ? bi : bj;
            t    = iWalks ? bj : bi;
            howW = "fall-back: the two teammates nearest each other; the one farther from you walks";
            howT = "fall-back: the two teammates nearest each other; the one nearer to you";
        } else if (!nameW || !nameT) {

            const int   have = nameW ? w : t;
            int         best = -1;
            float       bd   = 0.f;
            for (int i = 0; i < n; ++i) {
                if (i == have || !c[i].mate) continue;
                const float d = Between(c[i], c[have]);
                if (best < 0 || d < bd) {
                    best = i;
                    bd   = d;
                }
            }
            if (best < 0) {
                Say(a_why, a_cap, fmt::format("no NPC is named like '{}', and no follower of yours stands near {:08X} '{}'", nameW ? wantT : wantW, c[have].id,
                                              c[have].name));
                return false;
            }
            const std::string how = fmt::format("fall-back: the teammate nearest to '{:.40}'", c[have].name);
            if (nameW) {
                t    = best;
                howT = how;
            } else {
                w    = best;
                howW = how;
            }
        }
        a_out.walker = c[w].id;
        a_out.target = c[t].id;
        std::snprintf(a_out.walkerName, sizeof(a_out.walkerName), "%s", c[w].name.c_str());
        std::snprintf(a_out.targetName, sizeof(a_out.targetName), "%s", c[t].name.c_str());
        std::snprintf(a_out.walkerHow, sizeof(a_out.walkerHow), "%s", howW.c_str());
        std::snprintf(a_out.targetHow, sizeof(a_out.targetHow), "%s", howT.c_str());
        a_out.apartU          = Between(c[w], c[t]);
        a_out.walkerToPlayerU = c[w].toHeadU;
        a_out.targetToPlayerU = c[t].toHeadU;
        return true;
    }

    std::uint32_t Post(const Line& a_line) {
        const std::uint32_t ticket = g_ticket.fetch_add(1, std::memory_order_relaxed) + 1;
        const std::uint32_t gen    = g_tickGen.load(std::memory_order_relaxed);
        if (!g_move.load(std::memory_order_acquire)) {
            Push(gen, Never(ticket, a_line, 1));
            return ticket;
        }
        try {

            std::thread([a_line, ticket, gen]() {
                try {
                    if (const auto* task = SKSE::GetTaskInterface()) {
                        task->AddTask([a_line, ticket, gen]() {

                            if (gen != g_gen.load(std::memory_order_acquire)) {
                                g_staleTasks.fetch_add(1, std::memory_order_relaxed);
                                return;
                            }
                            auto* move = g_move.load(std::memory_order_acquire);
                            if (!move) {
                                Push(gen, Never(ticket, a_line, 1));
                                return;
                            }
                            StandpointAPI::MoveRequest q{};
                            q.who         = a_line.who;
                            q.where       = a_line.where;
                            q.distanceCm  = a_line.distCm;
                            q.facing      = a_line.facing;
                            q.orientation = a_line.orient;
                            q.pose        = a_line.pose;
                            q.holdSeconds = a_line.holdS;
                            q.close       = a_line.close;
                            std::uint32_t handle = 0;
                            try {
                                handle = move->RequestMove(q, &OnMoveDone, Pack(gen, ticket));
                            } catch (...) {
                                handle = 0;
                            }
                            if (handle == 0) Push(gen, Never(ticket, a_line, 3));
                        });
                    } else
                        Push(gen, Never(ticket, a_line, 2));
                } catch (...) {
                    Push(gen, Never(ticket, a_line, 2));
                }
            }).detach();
        } catch (...) {
            Push(gen, Never(ticket, a_line, 4));
        }
        return ticket;
    }

    std::uint32_t Anim(std::uint32_t a_who, const char* a_event) {
        const std::uint32_t ticket = g_ticket.fetch_add(1, std::memory_order_relaxed) + 1;
        const std::uint32_t gen    = g_tickGen.load(std::memory_order_relaxed);
        try {

            std::thread([a_who, ticket, gen, event = std::string(a_event ? a_event : "")]() {
                try {
                    if (const auto* task = SKSE::GetTaskInterface()) {
                        task->AddTask([a_who, ticket, gen, event]() {

                            if (gen != g_gen.load(std::memory_order_acquire)) {
                                g_staleTasks.fetch_add(1, std::memory_order_relaxed);
                                return;
                            }
                            std::int32_t took  = -1;
                            auto*        actor = RE::TESForm::LookupByID<RE::Actor>(a_who);
                            if (actor && actor->Is3DLoaded()) took = actor->NotifyAnimationGraph(RE::BSFixedString(event.c_str())) ? 1 : 0;
                            Push(gen, AnimAnswer(ticket, a_who, took));
                        });
                    } else
                        Push(gen, AnimAnswer(ticket, a_who, -2));
                } catch (...) {
                    Push(gen, AnimAnswer(ticket, a_who, -2));
                }
            }).detach();
        } catch (...) {
            Push(gen, AnimAnswer(ticket, a_who, -2));
        }
        return ticket;
    }

    bool Poll(Answer& a_out) {
        const std::uint32_t gen = g_gen.load(std::memory_order_acquire);
        g_tickGen.store(gen, std::memory_order_relaxed);
        if (g_waiting.load(std::memory_order_acquire) == 0) return false;
        std::scoped_lock lk(g_mx);
        while (!g_q.empty()) {
            const Queued q = g_q.front();
            g_q.pop_front();
            g_waiting.fetch_sub(1, std::memory_order_release);
            if (q.gen != gen) {
                g_staleAnswers.fetch_add(1, std::memory_order_relaxed);
                continue;
            }
            a_out = q.a;
            return true;
        }
        return false;
    }

    bool Apart(std::uint32_t a_a, std::uint32_t a_b, float& a_apartU, float& a_aToPlayerU, float& a_bToPlayerU) {
        a_apartU = a_aToPlayerU = a_bToPlayerU = -1.f;
        auto* a = a_a ? RE::TESForm::LookupByID<RE::Actor>(a_a) : nullptr;
        auto* b = a_b ? RE::TESForm::LookupByID<RE::Actor>(a_b) : nullptr;
        if (!a || !b || !a->Is3DLoaded() || !b->Is3DLoaded()) return false;
        const auto pa = a->GetPosition(), pb = b->GetPosition();
        a_apartU = std::sqrt((pa.x - pb.x) * (pa.x - pb.x) + (pa.y - pb.y) * (pa.y - pb.y));
        if (auto* pc = RE::PlayerCharacter::GetSingleton()) {
            const auto pp = pc->GetPosition();
            a_aToPlayerU = std::sqrt((pa.x - pp.x) * (pa.x - pp.x) + (pa.y - pp.y) * (pa.y - pp.y));
            a_bToPlayerU = std::sqrt((pb.x - pp.x) * (pb.x - pp.x) + (pb.y - pp.y) * (pb.y - pp.y));
        }
        return true;
    }

    void Forget() {
        g_gen.fetch_add(1, std::memory_order_acq_rel);
    }

}
