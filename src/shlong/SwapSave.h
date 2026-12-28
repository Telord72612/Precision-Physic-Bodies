// SwapSave.h - rules and helpers without a Havok body of their own
#pragma once

#include <charconv>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace SwapSave {

    inline std::string FileOf(std::string_view a_save)
    {
        if (const auto z = a_save.find('\0'); z != std::string_view::npos) a_save = a_save.substr(0, z);
        const std::string_view stem = a_save.substr(0, a_save.find_last_of('.'));
        if (stem.empty() || stem.find_first_of("/\\:") != std::string_view::npos) return std::string();
        return "Data/SKSE/Plugins/hdtOverrideSaves/" + std::string(stem) + ".dhdt";
    }
    inline bool SameText(std::string_view a, std::string_view b)
    {
        if (a.size() != b.size()) return false;
        const auto low = [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; };
        for (std::size_t i = 0; i < a.size(); ++i)
            if (low(a[i]) != low(b[i])) return false;
        return true;
    }

    inline std::vector<std::uint32_t> MenOn(std::string_view a_text, std::string_view a_file)
    {
        std::vector<std::uint32_t> men;
        const auto next = [&a_text](std::string_view& o) {
            if (a_text.empty()) return false;
            const auto e = a_text.find('\n');
            o            = a_text.substr(0, e);
            a_text       = e == std::string_view::npos ? std::string_view() : a_text.substr(e + 1);
            if (!o.empty() && o.back() == '\r') o.remove_suffix(1);
            return true;
        };
        std::string_view l;
        while (next(l)) {
            if (l.empty()) continue;
            std::uint32_t id = 0, n = 0;
            const char*   end = l.data() + l.size();
            const auto    a   = std::from_chars(l.data(), end, id, 16);
            if (a.ec != std::errc() || a.ptr == end || *a.ptr != ' ') return men;
            const auto b = std::from_chars(a.ptr + 1, end, n, 10);
            if (b.ec != std::errc() || b.ptr != end) return men;
            bool on = false;
            for (std::uint32_t i = 0; i < n; ++i) {
                if (!next(l)) break;
                const auto t = l.find('\t');
                if (t == std::string_view::npos) { n = 0; a_text = std::string_view(); break; }
                on = on || SameText(l.substr(t + 1), a_file);
            }
            if (on) {
                bool have = false;
                for (const auto m : men) have = have || m == id;
                if (!have) men.push_back(id);
            }
        }
        return men;
    }
}
