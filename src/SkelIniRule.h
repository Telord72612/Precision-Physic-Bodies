// SkelIniRule.h - rules and helpers without a Havok body of their own
#pragma once

#include <algorithm>
#include <string>
#include <string_view>
#include <vector>

namespace SkelIniRule {

    inline std::string GamePath(std::string_view a_section)
    {
        std::string p = "meshes";
        p.push_back('\\');
        p.append(a_section);
        return p;
    }

    inline std::string KeptText(std::string_view a_section, const std::vector<std::string>& a_kept)
    {
        return "SKELINI: section '" + std::string(a_section) + "' not installed - its " + std::to_string(a_kept.size()) + " race(s) keep their own skeleton" +
               (a_kept.empty() ? std::string() : " (e.g. " + a_kept.front() + ")");
    }

    struct Gate {
        bool                     skip{ false };
        std::string              cur;
        std::vector<std::string> kept;
        int                      writes{ 0 };
        std::vector<std::string> skipped;

        template <class Has>
        bool Enter(const std::string& a_section, Has&& a_has)
        {
            cur = a_section;
            kept.clear();
            skip = !a_section.empty() && !a_has(GamePath(a_section));
            if (skip) skipped.push_back(a_section);
            return !skip;
        }

        void Kept(const std::string& a_race)
        {
            ++writes;
            if (std::find(kept.begin(), kept.end(), a_race) == kept.end()) kept.push_back(a_race);
        }

        std::string Close()
        {
            if (!skip) return {};
            skip = false;
            return KeptText(cur, kept);
        }
    };

    inline const std::string& Target(const Gate& a_g, const std::string& a_section, const std::string& a_own) { return a_g.skip ? a_own : a_section; }

    inline std::string HeadText(std::string_view a_section) { return "SKELINI: section '" + std::string(a_section) + "' not installed - the races it names keep their own skeleton"; }
    inline const char* Dest(const Gate& a_g) { return a_g.skip ? "its own skeleton (its section is not installed)" : "section"; }
    inline const char* Done(const Gate& a_g) { return a_g.skip ? "kept on their own skeleton (their section is not installed)" : "repointed"; }
    inline const char* HerRace(const Gate& a_g) { return a_g.skip ? "giving its own skeleton back to her race" : "mapping her race"; }
    inline const char* TheRace(const Gate& a_g) { return a_g.skip ? "giving its own skeleton back to race" : "mapping race"; }
    inline const char* TheyAll(const Gate& a_g) { return a_g.skip ? "keep their own skeleton" : "get this skeleton"; }

    inline std::string SummaryText(const Gate& a_g)
    {
        return "SKELINI: " + std::to_string(a_g.skipped.size()) + " section(s) not installed (an installer choice): " + std::to_string(a_g.writes) +
               " race write(s) gave races their own skeleton back (not counted in the race assignments above)";
    }
}
