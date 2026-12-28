// YoungRace.h - the child guard: who counts as a child although the game does not say so (declarations)
#pragma once

#include <cstddef>

namespace RE { class Actor; class TESNPC; class TESRace; }

namespace YoungRace {

    enum class Why : unsigned char { kNo = 0, kChildName, kTeenName, kPlugin, kVoice, kNpc, kRace, kFlag, kWord, kClass, kFile, kKidSkeleton };

    constexpr char Low(char c) { return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c; }

    constexpr bool Holds(const char* a_s, const char* a_lowWord)
    {
        if (!a_s) return false;
        for (; *a_s; ++a_s) {
            std::size_t k = 0;
            while (a_lowWord[k] && a_s[k] && Low(a_s[k]) == a_lowWord[k]) ++k;
            if (!a_lowWord[k]) return true;
        }
        return false;
    }
    constexpr bool Same(const char* a_s, const char* a_low)
    {
        if (!a_s) return false;
        for (; *a_s && *a_low; ++a_s, ++a_low)
            if (Low(*a_s) != *a_low) return false;
        return !*a_s && !*a_low;
    }
    inline constexpr const char* kPlugins[] = { "teendolls.esm", "sassy teen dolls - (females only).esp", "sassygirls.esp" };
    constexpr bool PluginListed(const char* a_file)
    {
        for (const char* p : kPlugins)
            if (Same(a_file, p)) return true;
        return false;
    }

    inline constexpr const char* kRaces[] = { "-" };
    constexpr bool RaceListed(const char* a_edid)
    {
        for (const char* r : kRaces)
            if (Same(a_edid, r)) return true;
        return false;
    }

    constexpr Why Rule(const char* a_edid, const char* a_name, const char* a_file)
    {
        if (Holds(a_edid, "child") || Holds(a_name, "child")) return Why::kChildName;
        if (Holds(a_edid, "teen") || Holds(a_name, "teen")) return Why::kTeenName;
        if (RaceListed(a_edid)) return Why::kRace;
        if (PluginListed(a_file)) return Why::kPlugin;
        return Why::kNo;
    }

    inline constexpr const char* kWords[]     = { "little", "enfant", "moli", "117" };
    inline constexpr const char* kSizeWords[] = { "elin", "monli" };
    constexpr float              kSmall       = 0.92f;
    constexpr bool Upper(char c) { return c >= 'A' && c <= 'Z'; }
    constexpr bool Letter(char c) { return Upper(c) || (c >= 'a' && c <= 'z'); }

    constexpr bool HoldsWord(const char* a_s, const char* a_low)
    {
        if (!a_s) return false;
        for (const char* p = a_s; *p; ++p) {
            std::size_t k = 0;
            while (a_low[k] && p[k] && Low(p[k]) == a_low[k]) ++k;
            if (!a_low[k] && (p == a_s || !Letter(p[-1]) || (Upper(p[0]) && !Upper(p[1])))) return true;
        }
        return false;
    }
    constexpr bool SizeWord(const char* a_edid, const char* a_name)
    {
        for (const char* w : kSizeWords)
            if (Holds(a_edid, w) || Holds(a_name, w)) return true;
        return false;
    }

    constexpr bool OtherWords(const char* a_edid, const char* a_name, float a_size)
    {
        for (const char* w : kWords)
            if (Holds(a_edid, w) || Holds(a_name, w)) return true;
        for (const char* w : kSizeWords)
            if (HoldsWord(a_edid, w) || HoldsWord(a_name, w)) return true;
        return SizeWord(a_edid, a_name) && !(a_size >= kSmall);
    }

    constexpr Why RaceRule(const char* a_edid, const char* a_name, const char* a_file, bool a_people, float a_size)
    {
        const Why w = Rule(a_edid, a_name, a_file);
        if (w != Why::kNo) return w;
        return a_people && OtherWords(a_edid, a_name, a_size) ? Why::kWord : Why::kNo;
    }
    static_assert(RaceRule("XLittleGirlRace", "Nord", nullptr, true, 1.f) == Why::kWord && RaceRule("zzzRevSkeletonLittleRace", "Skeleton Little Race", "Glenmoril.esm", false, 1.f) == Why::kNo &&
                  RaceRule("FemaleElinRace", "Elin", nullptr, true, 1.f) == Why::kWord && RaceRule("TERAElinRace", nullptr, nullptr, true, 1.f) == Why::kWord &&
                  RaceRule("FelineRace", "Feline", nullptr, true, 1.f) == Why::kNo && RaceRule("FelineRace", "Feline", nullptr, true, 0.91f) == Why::kWord &&
                  RaceRule("MonliRace", nullptr, nullptr, true, 1.f) == Why::kWord && RaceRule("Race117", nullptr, nullptr, true, 1.f) == Why::kWord &&
                  RaceRule("BretonRaceChildArnima", "Breton", nullptr, false, 1.f) == Why::kChildName && RaceRule("JKJKhajiitDagiRaht", "Khajiit, Dagi-Raht", nullptr, true, 0.87f) == Why::kNo);

    struct NpcId { const char* file; unsigned local; };
    inline constexpr NpcId kNpcs[] = { { "glenmoril.esm", 0x006F16u },

                                          { "glenmoril.esm", 0x012DBDu },
                                          { "legacyofthedragonborn.esm", 0x1B18D2u },

                                          { "skyrim.esm", 0x05224Bu } };
    constexpr bool ChildVoice(const char* a_voiceEdid) { return Holds(a_voiceEdid, "malechild"); }
    constexpr bool NpcListed(const char* a_file, unsigned a_local)
    {
        for (const auto& n : kNpcs)
            if (n.local == a_local && Same(a_file, n.file)) return true;
        return false;
    }
    constexpr Why NpcRule(const char* a_voiceEdid, const char* a_file, unsigned a_local)
    {
        if (ChildVoice(a_voiceEdid)) return Why::kVoice;
        if (NpcListed(a_file, a_local)) return Why::kNpc;
        if (PluginListed(a_file)) return Why::kPlugin;
        return Why::kNo;
    }

    constexpr Why RecordRule(const char* a_voiceEdid, const char* a_file, unsigned a_local, bool a_people, bool a_childClass, bool a_sizeWord, float a_size)
    {
        const Why w = NpcRule(a_voiceEdid, a_file, a_local);
        if (w != Why::kNo) return w;
        if (a_people && a_childClass) return Why::kClass;
        return a_people && a_sizeWord && !(a_size >= kSmall) ? Why::kWord : Why::kNo;
    }
    static_assert(RecordRule("MaleEvenToned", "Skyrim.esm", 0x05224Bu, true, false, false, 1.f) == Why::kNpc && RecordRule("MaleNord", "X.esp", 1u, true, true, false, 1.f) == Why::kClass &&
                  RecordRule("MaleNord", "X.esp", 1u, false, true, false, 1.f) == Why::kNo && RecordRule("MaleKhajiit", "X.esp", 1u, true, false, false, 0.74f) == Why::kNo &&
                  RecordRule("FemaleNord", "X.esp", 1u, true, false, true, 0.9f) == Why::kWord && RecordRule("FemaleNord", "X.esp", 1u, true, false, true, 0.92f) == Why::kNo);

    constexpr float kGrownSize = 0.95f;
    constexpr bool  PlainMannequin(bool a_oneRace, bool a_mannequin, bool a_childSign, float a_scale) { return a_oneRace && a_mannequin && !a_childSign && a_scale >= kGrownSize && a_scale < 1000.f; }
    static_assert(PlainMannequin(true, true, false, 1.03f) && !PlainMannequin(true, true, false, 0.8f) && !PlainMannequin(true, true, true, 1.03f) && !PlainMannequin(false, true, false, 1.03f) &&
                  !PlainMannequin(true, false, false, 1.03f));
    static_assert(NpcRule("FemaleChild", "Vigilant.esm", 1u) == Why::kVoice && NpcRule("CYRR01MaleChild", nullptr, 0u) == Why::kVoice &&
                  NpcRule("ZoraFairChildVoice", "3DNPC.esp", 0x0EF4A6u) == Why::kNo && NpcRule("FemaleYoungEager", "Glenmoril.esm", 0x006F16u) == Why::kNpc &&
                  NpcRule("FemaleYoungEager", "Glenmoril.esm", 0x007BBFu) == Why::kNo && NpcRule(nullptr, nullptr, 0u) == Why::kNo);
    static_assert(Rule("MRTMrissiRace", "Magically Alterated Khajiit", "MrissiTailOfTroubles.esp") == Why::kNo && Rule("KhajiitRace", "Khajiit", "Skyrim.esm") == Why::kNo &&
                  NpcRule("MRTMrissiVoice", "MrissiTailOfTroubles.esp", 0x00AA19u) == Why::kNo && Rule(nullptr, nullptr, nullptr) == Why::kNo);
    static_assert(NpcRule("MaleKhajiit", "Glenmoril.esm", 0x012DBDu) == Why::kNpc && NpcRule("MaleKhajiit", "Glenmoril.esm", 0x012DBEu) == Why::kNo &&
                  NpcRule(nullptr, "LegacyoftheDragonborn.esm", 0x1B18D2u) == Why::kNpc && NpcRule("N78MS_NornUrdVoice", "Maelstrom.esp", 0x16D8FCu) == Why::kNo);
    static_assert(NpcRule("FemaleNord", "DeviouslyAccessible.esp", 0x10749Du) == Why::kNo && NpcRule("FemaleNord", "DeviouslyAccessible.esp", 0x10749Eu) == Why::kNo &&
                  NpcRule("FemaleChild", "DeviouslyAccessible.esp", 0x10749Eu) == Why::kVoice && NpcRule("MaleEvenToned", "Skyrim.esm", 0x05224Bu) == Why::kNpc);
    static_assert(Rule("BretonRaceChildArnima", "Breton", nullptr) == Why::kChildName && Rule("NordRace", "Nord", "Skyrim.esm") == Why::kNo);

    constexpr bool CopyOf(const void* a_race, const void* a_voice, const char* a_name, const void* a_race2, const void* a_voice2, const char* a_name2)
    {
        if (!a_race || a_race != a_race2 || a_voice != a_voice2 || !a_name || !a_name2 || !*a_name) return false;
        while (*a_name && *a_name == *a_name2) { ++a_name; ++a_name2; }
        return *a_name == *a_name2;
    }

    void BuildAtLoad();

    void OnSkeletonsMapped();

    const char* WhyActor(RE::Actor* a_actor);

    bool Is(const RE::TESRace* a_race);

    bool IsActor(RE::Actor* a_actor);

    bool IsRecord(const RE::TESNPC* a_n);

}
