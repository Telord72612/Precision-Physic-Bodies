// DecalGuard.h - blood decals are never taken for a body
#pragma once

#include <excpt.h>

#include <cstdint>
#include <cstring>
#include <functional>
#include <mutex>
#include <string_view>
#include <unordered_set>

namespace PpbDecal {

    inline std::uintptr_t VtSkinnedDecalShape()
    {
        static const std::uintptr_t s_vt = REL::Relocation<std::uintptr_t>{ RE::VTABLE_BSSkinnedDecalTriShape[0] }.address();
        return s_vt;
    }
    inline std::uintptr_t VtDecalNode()
    {
        static const std::uintptr_t s_vt = REL::Relocation<std::uintptr_t>{ RE::VTABLE_BGSDecalNode[0] }.address();
        return s_vt;
    }
    inline std::uintptr_t VtOf(const RE::NiAVObject* a_o) { return *reinterpret_cast<const std::uintptr_t*>(a_o); }

    inline bool PlausiblePtr(const void* a_p)
    {
        const auto a = reinterpret_cast<std::uintptr_t>(a_p);
        return a >= 0x10000ull && a < 0x00007FFFFFFF0000ull;
    }

    inline constexpr int kNameMax = 512;

    inline int NameSehFilter(unsigned long a_code)
    {
        return (a_code == 0xC0000005ul || a_code == 0xC0000006ul || a_code == 0x80000002ul) ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH;
    }

    inline const char* ReadNameSeh(const RE::NiAVObject* a_node)
    {
        __try {
            const char* s = a_node->name.c_str();
            if (!PlausiblePtr(s)) return nullptr;
            for (int i = 0; i < kNameMax; ++i)
                if (s[i] == '\0') return s;
            return nullptr;
        } __except (NameSehFilter(GetExceptionCode())) {
            return nullptr;
        }
    }

    inline const char* SafeNodeName(const RE::NiAVObject* a_node)
    {
        return PlausiblePtr(a_node) ? ReadNameSeh(a_node) : nullptr;
    }

    inline bool IsDecalNode(const RE::NiAVObject* a_o) { return a_o && VtOf(a_o) == VtDecalNode(); }

    inline bool IsDecalGeometry(const RE::NiAVObject* a_g)
    {
        if (!a_g) return false;
        if (VtOf(a_g) == VtSkinnedDecalShape()) return true;
        int k = 0;
        for (const RE::NiAVObject* p = a_g->parent; p && k < 4; p = p->parent, ++k)
            if (VtOf(p) == VtDecalNode()) return true;
        const char* nm = SafeNodeName(a_g);
        return nm && std::strcmp(nm, "SkinnedDecal") == 0;
    }

    inline bool IsDecal(RE::NiAVObject* a_o)
    {
        if (!a_o) return false;
        const std::uintptr_t vt = VtOf(a_o);
        if (vt == VtDecalNode() || vt == VtSkinnedDecalShape()) return true;
        return a_o->AsGeometry() && IsDecalGeometry(a_o);
    }

    inline std::uint32_t IdOf(const RE::NiAVObject* a_o)
    {
        const RE::TESObjectREFR* r = a_o ? a_o->GetUserData() : nullptr;
        return r ? r->GetFormID() : 0u;
    }

    inline bool FirstTime(std::uint32_t a_kind, std::uint32_t a_id, const char* a_where)
    {
        static std::mutex                      s_m;
        static std::unordered_set<std::uint64_t> s_seen;
        const std::uint32_t h   = static_cast<std::uint32_t>(std::hash<std::string_view>{}(std::string_view(a_where ? a_where : "")));
        const std::uint64_t key = (static_cast<std::uint64_t>(a_id) << 32) ^ static_cast<std::uint64_t>(h ^ (a_kind * 0x9E3779B9u));
        const std::lock_guard<std::mutex> lk(s_m);
        return s_seen.insert(key).second;
    }

    inline bool IsFluidNode(const RE::NiAVObject* a_o)
    {
        struct Names { RE::BSFixedString n[5]{ "OStrandsFluid", "StrandRoot", "GlintRoot", "SquirtFXWater", "OStrandsCollisionDebug" }; };
        static const Names* const s_n = new Names();
        const char* const         p   = a_o ? a_o->name.data() : nullptr;
        if (!p) return false;
        for (const auto& f : s_n->n)
            if (f.data() == p) return true;
        return false;
    }
    inline bool IsFluid(const RE::NiAVObject* a_o)
    {
        int k = 0;
        for (const RE::NiAVObject* p = a_o; p && k < 5; p = p->parent, ++k)
            if (IsFluidNode(p)) return true;
        return false;
    }
    inline bool SkipFluid(const RE::NiAVObject* a_o, std::uint32_t a_id, const char* a_where)
    {
        if (!(IsFluidNode(a_o) || (a_o && const_cast<RE::NiAVObject*>(a_o)->AsGeometry() && IsFluid(a_o)))) return false;
        const std::uint32_t id = a_id ? a_id : IdOf(a_o);
        if (FirstTime(2u, id, a_where)) {
            const char* nm = SafeNodeName(a_o);
            SKSE::log::info("FLUID skip {:08X} '{}' ({}) - a strand / drop / water mesh of OStrands or Squirt FX is never a body, outfit, tail or head source", id, nm ? nm : "?",
                            a_where);
        }
        return true;
    }

    inline bool SkipDecal(RE::NiAVObject* a_o, std::uint32_t a_id, const char* a_where)
    {
        if (!IsDecal(a_o)) return SkipFluid(a_o, a_id, a_where);
        const std::uint32_t id = a_id ? a_id : IdOf(a_o);
        if (FirstTime(0u, id, a_where)) {
            const char* nm = SafeNodeName(a_o);
            SKSE::log::info("DECAL skip {:08X} '{}' ({}) - a hit decal is never a body, outfit, tail or head source", id, nm ? nm : "?", a_where);
        }
        return true;
    }

    inline void NoteBadBoneName(std::uint32_t a_id, const RE::NiAVObject* a_shape, int a_i, const char* a_where)
    {
        const std::uint32_t id = a_id ? a_id : IdOf(a_shape);
        if (!FirstTime(1u, id, a_where)) return;
        const char* nm = a_shape ? SafeNodeName(a_shape) : nullptr;
        SKSE::log::info("BONE name unreadable {:08X} '{}' i={} — skipped ({})", id, nm ? nm : "?", a_i, a_where);
    }

}
