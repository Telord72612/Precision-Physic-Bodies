// GtBones.h - rules and helpers without a Havok body of their own
#pragma once

#include "../BodyDiskCore.h"

#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace PpbBreast::GtBones {
    inline constexpr int kAll = 99;

    enum class Kind : std::uint8_t { kNone = 0, kBreast, kOther };
    inline Kind KindOf(const char* a_n) {
        if (!a_n) return Kind::kNone;
        const auto one = [](char c, const char* a_of) { return c != '\0' && std::strchr(a_of, c) != nullptr; };
        if (std::strncmp(a_n, "Soft_", 5) == 0) return Kind::kBreast;
        if (std::strncmp(a_n, "VaginaD", 7) == 0) return (one(a_n[7], "BFLR") && a_n[8] == '0') || std::strcmp(a_n + 7, "eep2") == 0 ? Kind::kOther : Kind::kNone;
        if (std::strncmp(a_n, "NPC Anus", 8) == 0) {
            const char* p = a_n + 8;
            return std::strcmp(p, "00") == 0 || (one(p[0], "BFLR") && p[1] == '0' && one(p[2], "12") && p[3] == '\0') ? Kind::kOther : Kind::kNone;
        }
        if (std::strncmp(a_n, "Mouth", 5) == 0) return std::strcmp(a_n + 5, "00") == 0 || (one(a_n[5], "UDLR") && a_n[6] == '\0') ? Kind::kOther : Kind::kNone;
        if (std::strncmp(a_n, "SmpBrsGravity0", 14) == 0) return one(a_n[14], "01") && a_n[15] == '\0' ? Kind::kOther : Kind::kNone;
        return Kind::kNone;
    }

    struct Node {
        std::string   name, parent;
        float         v[13]{};
        std::uint32_t flags{ 0 };
        Kind          kind{ Kind::kNone };
    };
    inline bool IsNodeBlock(const std::string& a_t) {
        for (const char* t : { "NiNode", "BSFadeNode", "BSLeafAnimNode", "BSTreeNode", "BSOrderedNode", "BSValueNode", "BSMultiBoundNode", "NiSwitchNode", "NiBillboardNode" })
            if (a_t == t) return true;
        return false;
    }

    inline bool ReadFile(const std::uint8_t* a_d, std::size_t a_n, std::vector<Node>& a_out, std::string& a_why) {
        a_out.clear();
        BodyDiskCore::NifInfo n;
        if (!BodyDiskCore::ReadNifInfo(a_d, a_n, n, a_why)) return false;
        if (n.bsver < 83 || n.bsver > 100) { a_why = "not a Skyrim file"; return false; }
        const BodyDiskCore::Reader r{ a_d, a_n };
        struct Raw {
            const std::string* name{ nullptr };
            std::size_t        at{ 0 };
            std::vector<int>   kids;
            bool               node{ false }, child{ false };
        };
        std::vector<Raw> raw(n.blocks.size());
        for (std::size_t b = 0; b < n.blocks.size(); ++b) {
            const auto& k = n.blocks[b];
            if (!IsNodeBlock(k.type)) continue;
            const std::size_t end = k.off + k.size;
            std::size_t       p   = k.off;
            if (p + 8 > end) { a_why = "a node block is cut"; return false; }
            raw[b].name           = BodyDiskCore::NifStr(n, r.I32(p));
            const std::uint32_t x = r.U32(p + 4);
            p += 8;
            if (x > 4096 || p + 4ull * x + 4 + 4 + 52 + 4 + 4 > end) { a_why = "a node block is cut"; return false; }
            p += 4ull * x + 4;
            raw[b].at   = p;
            raw[b].node = true;
            p += 4 + 52 + 4;
            const std::uint32_t c = r.U32(p);
            p += 4;
            if (c > 65536 || p + 4ull * c > end) { a_why = "a node's child list is cut"; return false; }
            for (std::uint32_t i = 0; i < c; ++i)
                if (const std::int32_t q = r.I32(p + 4ull * i); q >= 0 && static_cast<std::size_t>(q) < raw.size()) raw[b].kids.push_back(q);
        }
        for (const auto& a : raw)
            for (int q : a.kids) raw[static_cast<std::size_t>(q)].child = true;
        std::vector<std::pair<int, int>> todo;
        std::vector<bool>                met(raw.size(), false);
        for (std::size_t b = raw.size(); b-- > 0;)
            if (raw[b].node && !raw[b].child) todo.push_back({ static_cast<int>(b), -1 });
        while (!todo.empty()) {
            const auto [b, par] = todo.back();
            todo.pop_back();
            const auto& a = raw[static_cast<std::size_t>(b)];
            if (!a.node || met[static_cast<std::size_t>(b)]) continue;
            met[static_cast<std::size_t>(b)] = true;
            if (const Kind kd = a.name ? KindOf(a.name->c_str()) : Kind::kNone; kd != Kind::kNone && par >= 0 && raw[static_cast<std::size_t>(par)].name) {
                Node o;
                o.name   = *a.name;
                o.parent = *raw[static_cast<std::size_t>(par)].name;
                o.kind   = kd;
                o.flags  = r.U32(a.at);
                for (int i = 0; i < 9; ++i) o.v[i] = r.F32(a.at + 16 + 4ull * i);
                for (int i = 0; i < 3; ++i) o.v[9 + i] = r.F32(a.at + 4 + 4ull * i);
                o.v[12] = r.F32(a.at + 52);
                bool twice = false;
                for (const auto& q : a_out) twice = twice || q.name == o.name;
                if (!twice) a_out.push_back(std::move(o));
            }
            for (auto k = a.kids.rbegin(); k != a.kids.rend(); ++k) todo.push_back({ *k, b });
        }
        return true;
    }

    inline bool PpbFile(const char* a_lower) { return a_lower && std::strstr(a_lower, "character assets female/ppb/") != nullptr; }
    inline bool BeastFile(const char* a_lower) {
        const char* b = a_lower ? std::strrchr(a_lower, '/') : nullptr;
        return std::strncmp(b ? b + 1 : a_lower ? a_lower : "", "skeletonbeast", 13) == 0;
    }

    struct Add {
        int node{ -1 };
        int under{ -1 };
    };

    inline int Choose(const Node* a_l, int a_n, const bool* a_there, const bool* a_parent, bool a_breast, Add* a_out) {
        int k = 0;
        for (int i = 0; i < a_n; ++i) {
            if (a_there[i] || (a_l[i].kind == Kind::kBreast && !a_breast)) continue;
            Add o{ i, -1 };
            if (!a_parent[i]) {
                for (int j = 0; j < k && o.under < 0; ++j)
                    if (a_l[a_out[j].node].name == a_l[i].parent) o.under = j;
                if (o.under < 0) continue;
            }
            a_out[k++] = o;
        }
        return k;
    }
}
