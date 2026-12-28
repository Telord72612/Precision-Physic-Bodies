// NodeMemo.h - rules and helpers without a Havok body of their own
#pragma once

#include "MtpProbe.h"
#include "PerfCut.h"

#include <atomic>
#include <cstdint>

namespace NodeMemo {
    struct Row {
        RE::NiAVObject* root;
        const char*     name;
        RE::NiAVObject* node;
    };
    inline constexpr int              kRows = 32;
    inline Row                        g_row[kRows];
    inline int                        g_n    = 0;
    inline bool                       g_both = false;
    inline std::atomic<std::uint32_t> g_tid{ 0 };
    inline std::uint64_t              g_hits = 0, g_first = 0;

    inline void End() {
        if (g_tid.load(std::memory_order_relaxed) != MtpProbe::Tid()) return;
        g_tid.store(0, std::memory_order_relaxed);
        g_n = 0;
    }
    struct Scope {
        Scope() {
            const int m = PerfCut::Mode(ObjectHold::g_tune.nodeMemo);
            g_n    = 0;
            g_both = m == 2;
            g_tid.store(m ? MtpProbe::Tid() : 0u, std::memory_order_relaxed);
        }
        ~Scope() { End(); }
        Scope(const Scope&) = delete;
        Scope& operator=(const Scope&) = delete;
    };

    inline RE::NiAVObject* Find(RE::NiAVObject* a_root, const char* a_name) {
        if (g_tid.load(std::memory_order_relaxed) != MtpProbe::Tid()) return a_root->GetObjectByName(RE::BSFixedString(a_name));
        for (int i = 0; i < g_n; ++i)
            if (g_row[i].root == a_root && g_row[i].name == a_name) {
                ++g_hits;
                if (!g_both) return g_row[i].node;
                auto* const now = a_root->GetObjectByName(RE::BSFixedString(a_name));
                PerfCut::Count(PerfCut::kNode, 1, now != g_row[i].node ? 1 : 0, 1);
                return now;
            }
        auto* const n = a_root->GetObjectByName(RE::BSFixedString(a_name));
        ++g_first;
        if (g_both) PerfCut::Count(PerfCut::kNode, 0, 0, 0, 1);
        if (n && g_n < kRows) g_row[g_n++] = { a_root, a_name, n };
        return n;
    }
}
