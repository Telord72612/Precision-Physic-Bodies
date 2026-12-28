// YoungFile.h - reads PPB_ChildGuard.ini
#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace YoungFile {

    enum class Kind : unsigned char { kNothing = 0, kRace, kNpc, kPlugin, kVoice, kBad };
    struct Line {
        Kind          kind{ Kind::kNothing };
        std::string   what;
        std::uint32_t id{ 0 };
    };

    inline std::string Clean(std::string_view a_s)
    {
        auto junk = [](char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '"' || c == '\''; };
        while (!a_s.empty() && junk(a_s.front())) a_s.remove_prefix(1);
        while (!a_s.empty() && junk(a_s.back())) a_s.remove_suffix(1);
        std::string o(a_s);
        for (char& c : o)
            if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
        return o;
    }
    inline Line Parse(std::string_view a_line)
    {
        Line l;
        if (a_line.size() >= 3 && a_line.substr(0, 3) == "\xEF\xBB\xBF") a_line.remove_prefix(3);
        if (const auto c = a_line.find_first_of(";#"); c != std::string_view::npos) a_line = a_line.substr(0, c);
        const std::string all = Clean(a_line);
        if (all.empty() || (all.front() == '[' && all.back() == ']')) return l;
        l.kind        = Kind::kBad;
        const auto eq = all.find('=');
        if (eq == std::string::npos) return l;
        const std::string key = Clean(std::string_view(all).substr(0, eq)), val = Clean(std::string_view(all).substr(eq + 1));
        if (val.empty()) return l;
        if (key == "race" || key == "plugin" || key == "voice") {
            l.what = val;
            l.kind = key == "race" ? Kind::kRace : key == "plugin" ? Kind::kPlugin : Kind::kVoice;
            return l;
        }
        if (key != "npc") return l;
        const auto bar = val.find('|');
        if (bar == std::string::npos) return l;
        std::string id = Clean(std::string_view(val).substr(0, bar)), pl = Clean(std::string_view(val).substr(bar + 1));
        if (id.size() > 2 && id[0] == '0' && id[1] == 'x') id.erase(0, 2);
        if (id.empty() || id.size() > 8 || pl.empty()) return l;
        std::uint32_t v = 0;
        for (const char c : id) {
            const int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
            if (d < 0) return l;
            v = (v << 4) | static_cast<std::uint32_t>(d);
        }
        l.id   = v & 0xFFFFFFu;
        l.what = std::move(pl);
        l.kind = Kind::kNpc;
        return l;
    }

    struct List {
        std::vector<std::string>                            races, plugins, voices;
        std::vector<std::pair<std::string, std::uint32_t>>  npcs;
        int                                                 bad{ 0 };
        bool Take(const Line& a_l)
        {
            switch (a_l.kind) {
            case Kind::kRace:   races.push_back(a_l.what); break;
            case Kind::kPlugin: plugins.push_back(a_l.what); break;
            case Kind::kVoice:  voices.push_back(a_l.what); break;
            case Kind::kNpc:    npcs.emplace_back(a_l.what, a_l.id); break;
            case Kind::kBad:    ++bad; return false;
            default: break;
            }
            return true;
        }
        std::size_t Size() const { return races.size() + plugins.size() + voices.size() + npcs.size(); }
        static bool In(const std::vector<std::string>& a_v, const char* a_s)
        {
            if (!a_s || !*a_s || a_v.empty()) return false;
            const std::string s = Clean(a_s);
            for (const auto& x : a_v)
                if (x == s) return true;
            return false;
        }
        bool Race(const char* a_edid, const char* a_file) const { return In(races, a_edid) || In(plugins, a_file); }

        bool Npc(const char* a_voice, const char* a_file, std::uint32_t a_local, bool a_light) const
        {
            if (In(voices, a_voice) || In(plugins, a_file)) return true;
            if (!a_file || npcs.empty()) return false;
            const std::string f = Clean(a_file);
            for (const auto& [p, id] : npcs)
                if (p == f && (a_light ? (id & 0xFFFu) : id) == a_local) return true;
            return false;
        }
    };
}
