// PerfCut.h - rules and helpers without a Havok body of their own
#pragma once

#include "TestSeq.h"
#include "Tuning.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <string>

namespace PerfCut {
    enum Key : int { kTouch = 0, kBw, kLabel, kNode, kSmall, kRoom, kSmall2, kCr, kWc, kSeatMv, kKeys };

    inline int Mode(float a_v) {
        if (a_v < 0.5f) return 0;
        return (a_v >= 1.5f && TestSeq::Running()) ? 2 : 1;
    }

    inline bool  FarStop() { return !(ObjectHold::g_tune.bodyFarStop <= 0.5f); }
    inline float FarK(bool a_has) { return FarStop() ? (a_has ? 1.1f : 1.0f) : (a_has ? 1.5f : 1.1f); }
    inline float FarShaftIn(float a_rangeU) { return FarStop() && a_rangeU > 1500.f ? 1500.f : a_rangeU; }
    inline float FarShaftOutK() { return FarStop() ? 1.1f : 1.25f; }

    inline float Raw(int a_k) {
        const auto& t = ObjectHold::g_tune;
        switch (a_k) {
        case kTouch: return t.hbTouchOnce;
        case kBw:    return t.bwOnWorker;
        case kLabel: return t.labelMemo;
        case kNode:  return t.nodeMemo;
        case kSmall: return t.perfSmall;
        case kRoom:   return t.roomAskOnce;
        case kSmall2: return t.perfSmall2;
        case kCr:     return t.crNearFirst;
        case kWc:     return t.wcOnDemand;
        default:      return t.pcwSeatMove;
        }
    }

    struct Tally {
        std::atomic<std::uint64_t> n{ 0 }, diff{ 0 }, a{ 0 }, b{ 0 }, c{ 0 };
        std::atomic<std::uint64_t> d{ 0 };
        std::atomic<std::uint32_t> where{ 0 };
    };
    inline Tally g_tally[kKeys];

    inline void Count(Key a_k, std::uint64_t a_n, std::uint64_t a_diff, std::uint64_t a_a = 0, std::uint64_t a_b = 0, std::uint64_t a_c = 0, std::uint32_t a_where = 1u) {
        Tally& t = g_tally[a_k];
        if (a_n) t.n.fetch_add(a_n, std::memory_order_relaxed);
        if (a_diff) {
            t.diff.fetch_add(a_diff, std::memory_order_relaxed);
            t.where.fetch_or(a_where, std::memory_order_relaxed);
        }
        if (a_a) t.a.fetch_add(a_a, std::memory_order_relaxed);
        if (a_b) t.b.fetch_add(a_b, std::memory_order_relaxed);
        if (a_c) t.c.fetch_add(a_c, std::memory_order_relaxed);
    }

    inline std::string Detail(int a_k, const Tally& t) {
        const auto a = t.a.load(std::memory_order_relaxed), b = t.b.load(std::memory_order_relaxed), c = t.c.load(std::memory_order_relaxed);
        switch (a_k) {
        case kTouch: return fmt::format("with a finger on them {}, cheeks {}, collider centres {}", a, b, c);
        case kBw:    return fmt::format("pieces pressed {}, codes {}, worlds {}", a, b, c);
        case kLabel: return fmt::format("labels {}", a);
        case kNode:  return fmt::format("hits {}, first look-ups {}", a, b);
        case kSmall: return fmt::format("copies {}, signatures {}, far hands {}", a, b, c);
        case kRoom:   return fmt::format("kept {}, pieces {}", a, b);
        case kSmall2: return fmt::format("follow records {}, tail walks {}, refused openings {}", a, b, c);
        case kCr:     return fmt::format("tables {}, taken within reach {}, passed over as far {}", a, b, c);
        case kWc:     return fmt::format("people {}, core asks {}, limb asks {}, people nobody asked for {}", a, b, c, t.d.load(std::memory_order_relaxed));
        default:      return fmt::format("moving pieces {}, passes {}, read again in the window {}", a, b, c);
        }
    }
    inline void Say(int a_k, bool a_last) {
        static constexpr const char* kName[kKeys] = { "hbTouchOnce", "bwOnWorker", "labelMemo", "nodeMemo", "perfSmall", "roomAskOnce", "perfSmall2", "crNearFirst", "wcOnDemand", "pcwSeatMove" };
        static constexpr const char* kWhere[kKeys][5] = {
            { "a shell's finger answer", "any finger on this cheek", "the collider's centre", "?", "?" },
            { "her body's push on a piece", "a BODY WINS code", "a soft hold code", "the counts", "?" },
            { "a name's answer", "?", "?", "?", "?" },
            { "a bone", "its body", "its pose", "?", "?" },
            { "the turn text", "his far hands (firm breast)", "his far hands (soft breast)", "the room signature", "a stand-in's copy" },
            { "a block kept in one gather", "a live counter", "?", "?", "?" },
            { "the follow records", "her tail's answer", "the tail's words", "an opening's refusal", "the nodes it held" },
            { "who is within reach", "its kind", "the order", "?", "?" },
            { "a core place", "a limb's place", "the ride on her template", "the ready answer", "the offset" },
            { "its word", "its place", "its speed", "its motion", "found at one place only" },
        };
        const Tally&        t = g_tally[a_k];
        const std::uint32_t w = t.where.load(std::memory_order_relaxed);
        std::string         in;
        for (int b = 0; b < 5; ++b)
            if (w & (1u << b)) in += fmt::format("{}{}", in.empty() ? " | DIFFERENT IN: " : ", ", kWhere[a_k][b]);
        SKSE::log::info("PERF COMPARE {}: {} answers compared, {} different | {}{} | {} (key 2: {}'s answer was used) | test-only", kName[a_k],
                        t.n.load(std::memory_order_relaxed), t.diff.load(std::memory_order_relaxed), Detail(a_k, t), in, a_last ? "the compare ended" : "so far",
                        a_k >= kSmall2 ? "B113" : "B112r2");
    }

    inline void Tick() {
        static unsigned                              s_mask = 0;
        static std::chrono::steady_clock::time_point s_at{};
        const bool run = TestSeq::Running();
        if (!run && !s_mask) return;
        unsigned now = 0;
        if (run)
            for (int k = 0; k < kKeys; ++k)
                if (Raw(k) >= 1.5f) now |= 1u << k;
        const auto t   = std::chrono::steady_clock::now();
        const bool due = now && s_mask && t - s_at >= std::chrono::seconds(10);
        if (!s_mask || due) s_at = t;
        for (int k = 0; k < kKeys; ++k) {
            const unsigned bit = 1u << k;
            const bool     was = (s_mask & bit) != 0, is = (now & bit) != 0;
            if (was && !is) Say(k, true);
            else if (was && is && due) Say(k, false);
            if (was != is) {
                Tally& y = g_tally[k];
                y.n = y.diff = y.a = y.b = y.c = y.d = 0;
                y.where = 0;
            }
        }
        s_mask = now;
    }
}
