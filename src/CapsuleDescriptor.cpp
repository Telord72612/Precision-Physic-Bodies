// CapsuleDescriptor.cpp - what every collision capsule of every skeleton family means (role, name, area, side)
#include "PCH.h"
#include "CapsuleDescriptor.h"
#include "CapFix.h"
#include "PpbTouchAPI.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace logger = SKSE::log;

namespace CapsuleDescriptor {

    namespace {
#define CAPDESC_INC_TABLES
#include "CapsuleDescriptor.inc"
#undef CAPDESC_INC_TABLES

        constexpr int kSlots = 12;

        struct Live {
            SlotShape shape{ SlotShape::Absent };
            int       count{ 0 };
        };

        Live ReadLive(RE::Actor* a_actor, int a_slot, bool a_left)
        {
            Live out;
            const char* nodeName = GrabDiag::SlotNodeName(a_slot, a_left);
            if (!nodeName) return out;
            auto* node = GrabDiag::FindBodyNode(a_actor, nodeName);
            if (!node) return out;
            auto* colObj = node->collisionObject.get();
            if (!colObj) return out;
            auto* body = static_cast<RE::bhkCollisionObject*>(colObj)->GetRigidBody();
            auto* hkp  = body ? body->GetRigidBody() : nullptr;
            auto* col  = hkp ? hkp->GetCollidableRW() : nullptr;
            const RE::hkpShape* shape = col ? col->shape : nullptr;
            if (!shape) return out;
            if (shape->type == RE::hkpShapeType::kList) {
                out.shape = SlotShape::List;
                out.count = static_cast<int>(static_cast<const RE::hkpListShape*>(shape)->childInfo.size());
            } else if (shape->type == RE::hkpShapeType::kCapsule) {
                out.shape = SlotShape::Capsule;
                out.count = 1;
            } else {
                out.shape = SlotShape::List;
                out.count = -1;
            }
            return out;
        }

        struct LiveSet {
            Live r[kSlots];
            Live l[kSlots];
        };

        bool Matches(const FamilyDesc& a_fam, const LiveSet& a_live)
        {
            for (int s = 0; s < kSlots; ++s) {
                const SlotDesc& d = a_fam.slots[s];
                if (d.shape != a_live.r[s].shape || static_cast<int>(d.count) != a_live.r[s].count) return false;
                if (GrabDiag::SlotHasLeftTwin(s)) {
                    const SlotDesc& dl = a_fam.slotsL[s];
                    if (dl.shape != a_live.l[s].shape || static_cast<int>(dl.count) != a_live.l[s].count) return false;
                }
            }
            return true;
        }

        void Describe(const LiveSet& a_live, char* a_out, std::size_t a_cap)
        {
            std::size_t n = 0;
            for (int s = 0; s < kSlots && n < a_cap; ++s) {
                const int w = std::snprintf(a_out + n, a_cap - n, "%s%s %d", s ? " | " : "", GrabDiag::SlotLabel(s),
                                            a_live.r[s].count);
                if (w < 0) break;
                n += static_cast<std::size_t>(w);
                if (GrabDiag::SlotHasLeftTwin(s) && n < a_cap) {
                    const int w2 = std::snprintf(a_out + n, a_cap - n, "/%d", a_live.l[s].count);
                    if (w2 < 0) break;
                    n += static_cast<std::size_t>(w2);
                }
            }
        }

        const FamilyDesc* Desc(Family a_f)
        {
            const auto i = static_cast<int>(a_f);
            if (i <= 0 || i >= kFamilyCount) return nullptr;
            return &kFamilies[i];
        }

        bool SexFits(const FamilyDesc& a_fam, bool a_female)
        {
            return a_fam.sex == '*' || a_fam.sex == (a_female ? 'F' : 'M');
        }

        std::string NormPath(const char* a_mdl)
        {
            std::string p = "\\";
            for (const char* c = a_mdl; c && *c; ++c) {
                const char ch = (*c == '/') ? '\\' : static_cast<char>(std::tolower(static_cast<unsigned char>(*c)));
                p.push_back(ch);
            }
            return p;
        }

        bool EndsWith(const std::string& a_s, const char* a_suffix)
        {
            const std::size_t n = std::strlen(a_suffix);
            return a_s.size() >= n && a_s.compare(a_s.size() - n, n, a_suffix) == 0;
        }

        struct ActorEntry {
            std::uint32_t raceId{ 0 };
            bool          female{ false };
            Family        family{ Family::Unknown };
        };
        std::mutex                                          g_mx;
        std::unordered_map<std::uint32_t, ActorEntry>       g_actor;
        std::unordered_map<std::uint64_t, std::string>      g_racePath;
        std::unordered_set<std::uint64_t>                   g_saidRace;
        std::unordered_set<std::uint32_t>                   g_saidFail;

        struct Addr {
            std::int8_t  slot{ -1 };
            bool         left{ false };
            std::uint8_t child{ 0 };
        };
        std::once_flag                                       g_roleOnce;
        std::array<std::vector<Addr>, kFamilyCount>          g_roleAddr;

        void BuildRoleIndex()
        {
            for (int f = 1; f < kFamilyCount; ++f) {
                auto& v = g_roleAddr[f];
                v.assign(kRoleValueEnd, Addr{});
                const FamilyDesc& fam = kFamilies[f];
                for (int s = 0; s < kSlots; ++s) {
                    for (int side = 0; side < 2; ++side) {
                        const SlotDesc& d = side ? fam.slotsL[s] : fam.slots[s];
                        if (!d.children) continue;
                        for (int c = 0; c < d.count; ++c) {
                            const auto r = static_cast<int>(d.children[c].role);
                            if (r <= static_cast<int>(Role::Pad) || r >= kRoleValueEnd) continue;
                            v[r] = Addr{ static_cast<std::int8_t>(s), side != 0, static_cast<std::uint8_t>(c) };
                        }
                    }
                }
            }
        }

        Family Resolve(RE::Actor* a_actor)
        {
            auto* base = a_actor ? a_actor->GetActorBase() : nullptr;
            auto* race = base ? base->GetRace() : nullptr;
            if (!race) return Family::Unknown;
            const bool female = base->IsFemale();
            const char* mdl = race->skeletonModels[female ? RE::SEXES::kFemale : RE::SEXES::kMale].GetModel();
            const std::string path = NormPath(mdl);

            LiveSet live;

            live.r[11] = ReadLive(a_actor, 11, false);
            if (live.r[11].shape == SlotShape::Absent) return Family::Unknown;
            for (int s = 0; s < kSlots; ++s) {
                if (s == 11) continue;
                live.r[s] = ReadLive(a_actor, s, false);
                if (GrabDiag::SlotHasLeftTwin(s)) live.l[s] = ReadLive(a_actor, s, true);
            }

            std::size_t best = 0;
            for (const auto& rule : kPathRules)
                if (EndsWith(path, rule.suffix)) best = (std::max)(best, std::strlen(rule.suffix));
            if (best) {
                for (const auto& rule : kPathRules) {
                    if (std::strlen(rule.suffix) != best || !EndsWith(path, rule.suffix)) continue;
                    const FamilyDesc* fam = Desc(rule.family);
                    if (fam && SexFits(*fam, female) && Matches(*fam, live)) return rule.family;
                }
            }

            const bool childRace = race->IsChildRace();
            for (int f = 1; f < kFamilyCount; ++f) {
                const FamilyDesc& fam = kFamilies[f];
                if (!SexFits(fam, female)) continue;
                if (((fam.famFlags & kFamChild) != 0) != childRace) continue;
                if (!Matches(fam, live)) continue;
                logger::info("CAPDESC {:08X} '{}': skeleton '{}' -> {} by CHILD COUNTS only (no path rule matched it)",
                             a_actor->GetFormID(), a_actor->GetDisplayFullName(), mdl ? mdl : "<null>", fam.key);
                return fam.id;
            }

            {
                std::lock_guard g(g_mx);
                if (g_saidFail.size() > 4096) g_saidFail.clear();
                if (!g_saidFail.insert(a_actor->GetFormID()).second) return Family::Unknown;
            }
            char counts[256]{};
            Describe(live, counts, sizeof(counts));
            logger::warn("CAPDESC {:08X} '{}': FAIL CLOSED - skeleton '{}' ({}) has live child counts [{}] that match NO "
                         "known capsule layout: no roles, no names, no sensor / orifice / mouth flags for this actor",
                         a_actor->GetFormID(), a_actor->GetDisplayFullName(), mdl ? mdl : "<null>",
                         female ? "female" : "male", counts);
            return Family::Unknown;
        }

        bool OwnSexPathIsPpb(RE::TESNPC* a_base, RE::TESRace* a_race)
        {
            const char* mdl = a_race->skeletonModels[a_base->IsFemale() ? RE::SEXES::kFemale : RE::SEXES::kMale].GetModel();
            for (const char* s = mdl; s && *s; ++s) {
                if (*s != '\\' && *s != '/') continue;
                if (std::tolower(static_cast<unsigned char>(s[1])) == 'p' && std::tolower(static_cast<unsigned char>(s[2])) == 'p' &&
                    std::tolower(static_cast<unsigned char>(s[3])) == 'b' && (s[4] == '\\' || s[4] == '/'))
                    return true;
            }
            return false;
        }

        const SlotDesc* SlotOf(const FamilyDesc* a_fam, int a_slot, bool a_left)
        {
            if (!a_fam || a_slot < 0 || a_slot >= kSlots) return nullptr;
            if (a_left && !GrabDiag::SlotHasLeftTwin(a_slot)) return nullptr;
            const SlotDesc& d = a_left ? a_fam->slotsL[a_slot] : a_fam->slots[a_slot];
            return d.children ? &d : nullptr;
        }

        struct PartAddr {
            std::uint8_t  part;
            std::uint16_t cap;
        };
        struct FamParts {
            std::vector<PartAddr>  slot[kSlots];
            std::vector<ChildDesc> rows[kSlots];
            std::vector<PartAddr>  gen;
            std::vector<ChildDesc> genRows;
            std::vector<PartAddr>  tail;
            std::vector<ChildDesc> tailRows;
        };
        std::once_flag                     g_partOnce;
        std::array<FamParts, kFamilyCount> g_partIdx;

        ChildDesc PartRow(const PartDesc& a_p, const PartCapsule& a_c)
        {
            ChildDesc r{};
            r.role        = a_c.role;
            r.name        = a_c.name;
            r.area        = a_c.area;
            r.side        = a_c.side;
            r.region      = a_c.region;
            r.subRegion   = a_c.subRegion;
            r.depth       = a_c.depth;
            r.reshape     = kReshapeNone;
            r.flags       = a_c.flags;
            r.mouthGate   = a_c.mouthGate;
            r.orifice     = a_c.orifice;
            r.equip       = a_c.equip;
            r.part        = a_p.part;
            r.level       = 0;
            r.breastLayer = -1;
            return r;
        }

        void BuildPartIndex()
        {
            for (int f = 1; f < kFamilyCount; ++f) {
                const FamilyDesc& fam = kFamilies[f];
                FamParts&         fp  = g_partIdx[f];
                for (int i = 0; fam.parts && i < fam.partCount; ++i) {
                    const PartDesc& p = fam.parts[i];
                    if (!p.caps) continue;
                    const bool gen  = p.part == BodyPart::Shlong;
                    const bool tail = p.part == BodyPart::Tail;
                    if (!gen && !tail && (p.carrierSlot < 0 || p.carrierSlot >= kSlots)) continue;
                    for (int c = 0; c < p.count; ++c) {
                        if (!(p.caps[c].flags & kExposed)) continue;
                        const PartAddr pa{ static_cast<std::uint8_t>(i), static_cast<std::uint16_t>(c) };
                        if (gen) {
                            fp.gen.push_back(pa);
                            fp.genRows.push_back(PartRow(p, p.caps[c]));
                        } else if (tail) {
                            fp.tail.push_back(pa);
                            fp.tailRows.push_back(PartRow(p, p.caps[c]));
                        } else {
                            fp.slot[p.carrierSlot].push_back(pa);
                            fp.rows[p.carrierSlot].push_back(PartRow(p, p.caps[c]));
                        }
                    }
                }
            }
        }

        int FamIndex(const FamilyDesc* a_fam)
        {
            if (!a_fam) return -1;
            const auto i = static_cast<int>(a_fam->id);
            return (i > 0 && i < kFamilyCount && &kFamilies[i] == a_fam) ? i : -1;
        }
    }

    Family FamilyOf(RE::Actor* a_actor)
    {
        if (!a_actor) return Family::Unknown;
        auto* base = a_actor->GetActorBase();
        auto* race = base ? base->GetRace() : nullptr;
        if (!race) return Family::Unknown;
        const std::uint32_t id = a_actor->GetFormID();
        const std::uint32_t raceId = race->GetFormID();
        const bool female = base->IsFemale();
        {
            std::lock_guard g(g_mx);
            auto it = g_actor.find(id);

            if (it != g_actor.end() && it->second.raceId == raceId && it->second.female == female) return it->second.family;
        }
        const Family fam = Resolve(a_actor);
        const bool pending = (fam == Family::Unknown) && ReadLive(a_actor, 11, false).shape == SlotShape::Absent;
        if (!pending) {
            std::lock_guard g(g_mx);
            if (g_actor.size() > 8192) g_actor.clear();
            g_actor[id] = ActorEntry{ raceId, female, fam };
            if (fam != Family::Unknown) {
                const std::uint64_t k = (static_cast<std::uint64_t>(raceId) << 16) | (female ? 0x100u : 0u) |
                                        static_cast<std::uint64_t>(fam);
                if (g_saidRace.size() > 4096) g_saidRace.clear();
                if (g_saidRace.insert(k).second) {
                    const char* mdl = race->skeletonModels[female ? RE::SEXES::kFemale : RE::SEXES::kMale].GetModel();
                    logger::info("CAPDESC race {:08X} {} skeleton '{}' -> capsule family {} (first actor {:08X})",
                                 raceId, female ? "female" : "male", mdl ? mdl : "<null>", FamilyKey(fam), id);
                }
            }
        }
        return fam;
    }

    const FamilyDesc* DescOf(RE::Actor* a_actor) { return Desc(FamilyOf(a_actor)); }
    const FamilyDesc* DescOfFamily(Family a_family) { return Desc(a_family); }

    const ChildDesc* ChildOf(RE::Actor* a_actor, int a_slot, bool a_left, int a_child)
    {
        const SlotDesc* d = SlotOf(DescOf(a_actor), a_slot, a_left);
        if (!d || a_child < 0 || a_child >= d->count) return nullptr;
        return &d->children[a_child];
    }
    Role RoleOf(RE::Actor* a_actor, int a_slot, bool a_left, int a_child)
    {
        const ChildDesc* c = ChildOf(a_actor, a_slot, a_left, a_child);
        return c ? c->role : Role::None;
    }
    const char* NameOf(RE::Actor* a_actor, int a_slot, bool a_left, int a_child)
    {
        const ChildDesc* c = ChildOf(a_actor, a_slot, a_left, a_child);
        return c ? c->name : nullptr;
    }
    Area AreaOf(RE::Actor* a_actor, int a_slot, bool a_left, int a_child)
    {
        const ChildDesc* c = ChildOf(a_actor, a_slot, a_left, a_child);
        return c ? c->area : Area::None;
    }
    std::uint32_t FlagsOf(RE::Actor* a_actor, int a_slot, bool a_left, int a_child)
    {
        const ChildDesc* c = ChildOf(a_actor, a_slot, a_left, a_child);
        return c ? c->flags : 0u;
    }
    bool ChildOfRole(RE::Actor* a_actor, Role a_role, int& a_slotOut, bool& a_leftOut, int& a_childOut)
    {
        return ChildOfRoleIn(FamilyOf(a_actor), a_role, a_slotOut, a_leftOut, a_childOut);
    }
    const PartDesc* BodyPartOf(RE::Actor* a_actor, BodyPart a_part)
    {
        const FamilyDesc* fam = DescOf(a_actor);
        if (!fam || !fam->parts) return nullptr;
        for (int i = 0; i < fam->partCount; ++i)
            if (fam->parts[i].part == a_part) return &fam->parts[i];
        return nullptr;
    }
    const PartCapsule* PartCapsuleOf(RE::Actor* a_actor, Role a_role, BodyPart* a_partOut)
    {
        const FamilyDesc* fam = DescOf(a_actor);
        if (!fam || !fam->parts) return nullptr;
        for (int i = 0; i < fam->partCount; ++i) {
            const PartDesc& p = fam->parts[i];
            for (int c = 0; c < p.count; ++c) {
                if (p.caps[c].role != a_role) continue;
                if (a_partOut) *a_partOut = p.part;
                return &p.caps[c];
            }
        }
        return nullptr;
    }

    const FamilyDesc* NewFamilyOf(RE::Actor* a_actor, bool* a_unknownOut)
    {
        if (a_unknownOut) *a_unknownOut = false;

        {
            auto* base = a_actor ? a_actor->GetActorBase() : nullptr;
            auto* race = base ? base->GetRace() : nullptr;
            const char* mdl = race ? race->skeletonModels[base->IsFemale() ? RE::SEXES::kFemale : RE::SEXES::kMale].GetModel()
                                   : nullptr;
            bool ppb = false;
            for (const char* s = mdl; s && *s && !ppb; ++s) {
                if (*s != '\\' && *s != '/') continue;
                ppb = std::tolower(static_cast<unsigned char>(s[1])) == 'p' &&
                      std::tolower(static_cast<unsigned char>(s[2])) == 'p' &&
                      std::tolower(static_cast<unsigned char>(s[3])) == 'b' && (s[4] == '\\' || s[4] == '/');
            }
            if (!ppb) return nullptr;
        }
        const Family f = FamilyOf(a_actor);
        if (a_unknownOut) *a_unknownOut = (f == Family::Unknown);
        const FamilyDesc* d = Desc(f);
        return (d && (d->famFlags & kFamNew)) ? d : nullptr;
    }
    const ChildDesc* ChildIn(const FamilyDesc* a_fam, int a_slot, bool a_left, int a_child)
    {
        const SlotDesc* d = SlotOf(a_fam, a_slot, a_left);
        if (!d || a_child < 0 || a_child >= d->count) return nullptr;
        return &d->children[a_child];
    }

    bool EquipRowIn(const FamilyDesc* a_fam, int a_slot, bool a_left, int a_child, EquipRow& a_out)
    {
        const ChildDesc* c = ChildIn(a_fam, a_slot, a_left, a_child);
        if (!c) {

            PartRef pr;
            if (!PartAt(a_fam, a_slot, a_left, a_child, pr)) return false;
            a_out = EquipRowOfPart(*pr.part, *pr.cap);
            return true;
        }
        a_out.zoneSlot = a_slot;
        a_out.equip    = c->equip;
        a_out.orifice  = c->orifice;
        return true;
    }
    EquipRow EquipRowOfPart(const PartDesc& a_part, const PartCapsule& a_cap)
    {
        EquipRow r{};
        r.zoneSlot = a_part.part == BodyPart::Shlong ? static_cast<int>(PPBAPI::kSlotGen)
                   : a_part.part == BodyPart::Tail   ? static_cast<int>(PPBAPI::kSlotTail)
                                                     : static_cast<int>(a_part.carrierSlot);
        r.equip    = a_cap.equip;
        r.orifice  = a_cap.orifice;
        return r;
    }

    const FamilyDesc* PeekNewFamilyOf(RE::Actor* a_actor, bool* a_unknownOut)
    {
        if (a_unknownOut) *a_unknownOut = false;
        auto* base = a_actor ? a_actor->GetActorBase() : nullptr;
        auto* race = base ? base->GetRace() : nullptr;
        if (!race || !OwnSexPathIsPpb(base, race)) return nullptr;
        Family f = Family::Unknown;
        {
            std::lock_guard g(g_mx);
            auto it = g_actor.find(a_actor->GetFormID());
            if (it == g_actor.end() || it->second.raceId != race->GetFormID() || it->second.female != base->IsFemale()) return nullptr;
            f = it->second.family;
        }
        if (a_unknownOut) *a_unknownOut = (f == Family::Unknown);
        const FamilyDesc* d = Desc(f);
        return (d && (d->famFlags & kFamNew)) ? d : nullptr;
    }

    Family PeekFamilyOf(RE::Actor* a_actor)
    {
        auto* base = a_actor ? a_actor->GetActorBase() : nullptr;
        auto* race = base ? base->GetRace() : nullptr;
        if (!race) return Family::Unknown;
        std::lock_guard g(g_mx);
        auto it = g_actor.find(a_actor->GetFormID());
        if (it == g_actor.end() || it->second.raceId != race->GetFormID() || it->second.female != base->IsFemale()) return Family::Unknown;
        return it->second.family;
    }

    const FamilyDesc* PeekLegacyFamilyOf(RE::Actor* a_actor)
    {
        auto* base = a_actor ? a_actor->GetActorBase() : nullptr;
        auto* race = base ? base->GetRace() : nullptr;
        if (!race || !OwnSexPathIsPpb(base, race)) return nullptr;
        const FamilyDesc* d = Desc(PeekFamilyOf(a_actor));
        return (d && (d->famFlags & kFamLegacy)) ? d : nullptr;
    }
    const ChildDesc* LegacyFixIn(const FamilyDesc* a_legacy, int a_slot, bool a_left, int a_child)
    {
        const ChildDesc* c = ChildIn(a_legacy, a_slot, a_left, a_child);
        return (c && (c->flags & kLegacyFix)) ? c : nullptr;
    }

    bool PartAt(const FamilyDesc* a_fam, int a_slot, bool a_left, int a_child, PartRef& a_out)
    {
        const int f = FamIndex(a_fam);
        if (f < 0 || a_left || !a_fam->parts) return false;
        std::call_once(g_partOnce, BuildPartIndex);
        const FamParts& fp = g_partIdx[f];
        const std::vector<PartAddr>* v = nullptr;
        int k = -1;
        if (a_slot >= 0 && a_slot < kSlots) {
            v = &fp.slot[a_slot];
            k = a_child - static_cast<int>(a_fam->slots[a_slot].count);
        } else if (a_slot == static_cast<int>(PPBAPI::kSlotGen)) {
            v = &fp.gen;
            k = a_child - kGenPartChildBase;
        } else if (a_slot == static_cast<int>(PPBAPI::kSlotTail)) {
            v = &fp.tail;
            k = a_child - kTailPartChildBase;
        }
        if (!v || k < 0 || k >= static_cast<int>(v->size())) return false;
        const PartAddr& pa = (*v)[static_cast<std::size_t>(k)];
        a_out.part  = &a_fam->parts[pa.part];
        a_out.cap   = &a_out.part->caps[pa.cap];
        a_out.index = pa.cap;
        return true;
    }
    bool PartAddress(const FamilyDesc* a_fam, const PartDesc* a_part, int a_index, int& a_slotOut, int& a_childOut)
    {
        const int f = FamIndex(a_fam);
        if (f < 0 || !a_part || !a_fam->parts) return false;
        const auto pi = a_part - a_fam->parts;
        if (pi < 0 || pi >= a_fam->partCount) return false;
        std::call_once(g_partOnce, BuildPartIndex);
        const FamParts& fp = g_partIdx[f];
        const auto find = [&](const std::vector<PartAddr>& a_v, int a_base, int a_slot) {
            for (std::size_t k = 0; k < a_v.size(); ++k) {
                if (static_cast<std::ptrdiff_t>(a_v[k].part) != pi || static_cast<int>(a_v[k].cap) != a_index) continue;
                a_slotOut  = a_slot;
                a_childOut = a_base + static_cast<int>(k);
                return true;
            }
            return false;
        };
        if (a_part->part == BodyPart::Shlong) return find(fp.gen, kGenPartChildBase, static_cast<int>(PPBAPI::kSlotGen));
        if (a_part->part == BodyPart::Tail) return find(fp.tail, kTailPartChildBase, static_cast<int>(PPBAPI::kSlotTail));
        const int s = a_part->carrierSlot;
        return s >= 0 && s < kSlots && find(fp.slot[s], static_cast<int>(a_fam->slots[s].count), s);
    }
    int PartAddressEnd(const FamilyDesc* a_fam, int a_slot)
    {
        const int f = FamIndex(a_fam);
        if (f < 0) return 0;
        std::call_once(g_partOnce, BuildPartIndex);
        const FamParts& fp = g_partIdx[f];
        if (a_slot >= 0 && a_slot < kSlots)
            return fp.slot[a_slot].empty() ? 0 : static_cast<int>(a_fam->slots[a_slot].count) + static_cast<int>(fp.slot[a_slot].size());
        if (a_slot == static_cast<int>(PPBAPI::kSlotGen))
            return fp.gen.empty() ? 0 : kGenPartChildBase + static_cast<int>(fp.gen.size());
        if (a_slot == static_cast<int>(PPBAPI::kSlotTail))
            return fp.tail.empty() ? 0 : kTailPartChildBase + static_cast<int>(fp.tail.size());
        return 0;
    }
    const ChildDesc* RowIn(const FamilyDesc* a_fam, int a_slot, bool a_left, int a_child)
    {
        if (const ChildDesc* c = ChildIn(a_fam, a_slot, a_left, a_child)) return c;
        PartRef pr;
        if (!PartAt(a_fam, a_slot, a_left, a_child, pr)) return nullptr;
        const FamParts& fp = g_partIdx[FamIndex(a_fam)];
        if (a_slot >= 0 && a_slot < kSlots)
            return &fp.rows[a_slot][static_cast<std::size_t>(a_child - static_cast<int>(a_fam->slots[a_slot].count))];
        if (a_slot == static_cast<int>(PPBAPI::kSlotTail))
            return &fp.tailRows[static_cast<std::size_t>(a_child - kTailPartChildBase)];
        return &fp.genRows[static_cast<std::size_t>(a_child - kGenPartChildBase)];
    }

    int DressOpeningOf(const FamilyDesc* a_fam, int a_slot, bool a_left, int a_child)
    {
        if (!a_fam || a_slot != 11 || a_left || (a_fam->famFlags & kFamChild)) return 0;
        const ChildDesc* r = RowIn(a_fam, a_slot, false, a_child);
        if (!r) return 0;
        if (r->part == BodyPart::Vaginal) return 1;
        if (r->part == BodyPart::Anal) return 2;
        const int k = OrificeKindOf(r->orifice);
        if (k == 1 || k == 2) return k;
        if (r->area == Area::Vagina) return 1;
        if (r->area == Area::Anus) return 2;
        if (r->equip == Equip::VaginalPress) return 1;
        if (a_fam->sex == 'M' && r->region == PPBAPI::kRegionIntimate && (r->flags & kSensor)) return 2;
        return 0;
    }
    const PartRide* RideOf(const FamilyDesc* a_fam, const PartDesc* a_part, int a_index)
    {
        if (!a_fam || !a_part || a_index < 0) return nullptr;
        for (const PartRideSet& s : kPartRides) {
            if (s.family != a_fam->id || s.part != a_part->part) continue;
            return (s.rides && s.count == a_part->count && a_index < s.count) ? &s.rides[a_index] : nullptr;
        }
        return nullptr;
    }
    const char* RideNodeName(int a_node)
    {
        return (a_node >= 0 && a_node < kRideNodeCount) ? kRideNodeNames[a_node] : nullptr;
    }
    bool ChildOfRoleIn(Family a_family, Role a_role, int& a_slotOut, bool& a_leftOut, int& a_childOut)
    {
        const auto f = static_cast<int>(a_family);
        const auto r = static_cast<int>(a_role);
        if (f <= 0 || f >= kFamilyCount || r <= static_cast<int>(Role::Pad) || r >= kRoleValueEnd) return false;
        std::call_once(g_roleOnce, BuildRoleIndex);
        const Addr& a = g_roleAddr[f][r];
        if (a.slot < 0) return false;
        a_slotOut  = a.slot;
        a_leftOut  = a.left;
        a_childOut = a.child;
        return true;
    }
    const char* RoleName(Role a_role)
    {
        const auto r = static_cast<int>(a_role);
        return (r >= 0 && r < kRoleValueEnd) ? kRoleNames[r] : nullptr;
    }
    const char* AreaName(Area a_area)
    {
        const auto a = static_cast<int>(a_area);
        return (a > 0 && a < kAreaCount) ? kAreaNames[a] : nullptr;
    }
    const char* FamilyKey(Family a_family)
    {
        const auto f = static_cast<int>(a_family);
        return (f >= 0 && f < kFamilyCount) ? kFamilies[f].key : "?";
    }
    Role RoleByName(const char* a_name)
    {
        if (!a_name || !*a_name) return Role::None;
        for (int r = static_cast<int>(Role::Pad) + 1; r < kRoleValueEnd; ++r)
            if (kRoleNames[r] && _stricmp(kRoleNames[r], a_name) == 0) return static_cast<Role>(r);
        return Role::None;
    }
    bool RoleAddressNew(Role a_role, int& a_slotOut, bool& a_leftOut, int& a_childOut, int* a_nFamOut)
    {
        int  n     = 0;
        bool agree = true;
        for (int f = 1; f < kFamilyCount; ++f) {
            if (!(kFamilies[f].famFlags & kFamNew)) continue;
            int  s = -1, c = -1;
            bool l = false;
            if (!ChildOfRoleIn(static_cast<Family>(f), a_role, s, l, c)) continue;
            if (n == 0) {
                a_slotOut  = s;
                a_leftOut  = l;
                a_childOut = c;
            } else if (s != a_slotOut || l != a_leftOut || c != a_childOut) {
                agree = false;
            }
            ++n;
        }
        if (a_nFamOut) *a_nFamOut = n;
        return n > 0 && agree;
    }

    void Forget(std::uint32_t a_formId)
    {
        std::lock_guard g(g_mx);
        g_actor.erase(a_formId);
        g_saidFail.erase(a_formId);
    }
    void ForgetAll()
    {
        std::lock_guard g(g_mx);
        g_actor.clear();
        g_saidFail.clear();
    }

    bool SelfCheck()
    {
        int bad = 0, children = 0, pads = 0, partCaps = 0;
        int dressGateRows = 0;
        const char* firstBad = nullptr;
        auto fail = [&](const char* a_what) { if (!firstBad) firstBad = a_what; ++bad; };
        for (int f = 1; f < kFamilyCount; ++f) {
            const FamilyDesc& fam = kFamilies[f];
            if (static_cast<int>(fam.id) != f) fail("family id != its table row");
            std::vector<std::uint8_t> seen(kRoleValueEnd, 0);
            for (int s = 0; s < kSlots; ++s) {
                for (int side = 0; side < 2; ++side) {
                    const SlotDesc& d = side ? fam.slotsL[s] : fam.slots[s];
                    if (side && !GrabDiag::SlotHasLeftTwin(s)) {
                        if (d.shape != SlotShape::Absent || d.count) fail("a centre slot has a left twin");
                        continue;
                    }
                    if ((d.shape == SlotShape::Absent) != (d.count == 0) || (d.count != 0) != (d.children != nullptr))
                        fail("slot shape / count / table disagree");
                    if (d.shape == SlotShape::Capsule && d.count != 1) fail("a single capsule with count != 1");
                    if ((fam.famFlags & kFamNew) && side && d.count != fam.slots[s].count) fail("L twin count != R");
                    for (int c = 0; c < d.count; ++c) {
                        const ChildDesc& ch = d.children[c];
                        ++children;
                        const auto r = static_cast<int>(ch.role);
                        if (r >= kRoleValueEnd) { fail("role out of range"); continue; }
                        if (ch.role == Role::Pad) {
                            ++pads;
                            if (!(ch.flags & kPad) || !(ch.flags & kNoTouch)) fail("a pad without kPad | kNoTouch");
                            continue;
                        }
                        if ((fam.famFlags & kFamNew) && ch.role == Role::None) fail("a new family child without a role");
                        if ((fam.famFlags & kFamLegacy) && ch.role != Role::None) fail("a legacy child with a role");
                        if (!(fam.famFlags & kFamLegacy) && (ch.flags & kLegacyFix)) fail("a WP9 legacy correction on a new family row");
                        if (r > static_cast<int>(Role::Pad) && seen[r]++) fail("a role twice in one family");
                        if (static_cast<int>(ch.area) >= kAreaCount) fail("area out of range");
                        if ((fam.famFlags & kFamNew) && c == 0 && !(ch.flags & kMain)) fail("child 0 is not the main");
                        if (ch.flags & kDressGate) {
                            ++dressGateRows;
                            if (s != 11 || side || fam.sex != 'F' || (fam.famFlags & kFamChild)) fail("a dress-gate row off a woman's COM");
                            if ((fam.famFlags & kFamNew) && ch.role != Role::PelvisRoofInnerR && ch.role != Role::PelvisRoofInnerL)
                                fail("a dress-gate row on another role");
                        }
                    }
                }
            }
            for (int i = 0; fam.parts && i < fam.partCount; ++i) {
                const PartDesc& p = fam.parts[i];
                if (!p.caps || !p.count || p.carrierSlot < 0 || p.carrierSlot >= kSlots) fail("a body part table");
                for (int c = 0; p.caps && c < p.count; ++c) {
                    ++partCaps;
                    const auto r = static_cast<int>(p.caps[c].role);
                    if (r <= static_cast<int>(Role::Pad) || r >= kRoleValueEnd) fail("a body part capsule role");
                    if (p.caps[c].flags & kDressGate) fail("a dress-gate flag on a body part capsule");
                    else if (seen[r]++) fail("a role twice in one family (part)");
                }
            }
        }

        int rideSets = 0, partAddrs = 0;
        for (const PartRideSet& s : kPartRides) {
            ++rideSets;
            const FamilyDesc* fam = Desc(s.family);
            const PartDesc*   p   = nullptr;
            for (int i = 0; fam && fam->parts && i < fam->partCount; ++i)
                if (fam->parts[i].part == s.part) p = &fam->parts[i];
            if (!p || p->count != s.count || !s.rides) { fail("a ride table without its part (or another count)"); continue; }
            for (int c = 0; c < s.count; ++c)
                if (s.rides[c].node < 0 || s.rides[c].node >= kRideNodeCount) fail("a ride node out of range");
        }
        std::call_once(g_partOnce, BuildPartIndex);
        for (int f = 1; f < kFamilyCount; ++f) {
            for (int s = 0; s < kSlots; ++s) partAddrs += static_cast<int>(g_partIdx[f].slot[s].size());
            partAddrs += static_cast<int>(g_partIdx[f].gen.size());
            partAddrs += static_cast<int>(g_partIdx[f].tail.size());
        }
        if (bad)
            logger::error("CAPDESC self-check FAILED: {} problem(s), first: {} ({} families, {} children, {} pads, {} body "
                          "part capsules)", bad, firstBad, kFamilyCount - 1, children, pads, partCaps);
        else
            logger::info("CAPDESC self-check OK: {} families, {} children ({} pads), {} body part capsules ({} addressed, {} ride "
                         "sets), {} roles, {} dress-gate rows", kFamilyCount - 1, children, pads, partCaps, partAddrs, rideSets,
                         kRoleValueEnd, dressGateRows);
        return bad == 0;
    }
}

#include "PpbCheckParts.h"
namespace CapsuleDescriptor {
    std::vector<const FamilyDesc*> KindsOfPath(const std::string& a_path) {
        std::vector<const FamilyDesc*> o;
        for (const int i : PpbCheckRule::RulesOf(kPathRules, a_path))
            if (const FamilyDesc* d = Desc(kPathRules[i].family)) o.push_back(d);
        return o;
    }
}
