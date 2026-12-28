// GameFile.h - rules and helpers without a Havok body of their own
#pragma once

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

namespace GameFile
{

    inline bool Read(const std::string& a_path, std::vector<std::uint8_t>& out)
    {
        out.clear();
        RE::BSResourceNiBinaryStream in(a_path.c_str());
        if (!in.good()) return false;
        std::vector<std::uint8_t> chunk(65536);
        for (;;) {
            const std::uint32_t before = in.tell();
            const bool          ok     = in.read(chunk.data(), static_cast<std::uint32_t>(chunk.size()));
            const std::uint32_t got    = in.tell() - before;
            if (got) out.insert(out.end(), chunk.begin(), chunk.begin() + got);
            if (!ok || got == 0) break;
        }
        return !out.empty();
    }

    inline bool Has(const std::string& a_path)
    {
        RE::BSResourceNiBinaryStream in(a_path.c_str());
        return in.good();
    }

    inline const std::wstring& DataRoot()
    {
        static const std::wstring s = [] {
            std::wstring w(32768, L'\0');
            const DWORD  n = ::GetModuleFileNameW(nullptr, w.data(), static_cast<DWORD>(w.size()));
            w.resize(n < w.size() ? n : 0);
            const auto cut = w.find_last_of(L"\\/");
            return cut == std::wstring::npos ? std::wstring() : w.substr(0, cut + 1) + L"Data\\";
        }();
        return s;
    }
    inline bool ReadLoose(const std::string& a_path, std::vector<std::uint8_t>& out)
    {
        out.clear();
        const std::wstring& root = DataRoot();
        if (root.empty() || a_path.empty()) return false;

        const int wn = ::MultiByteToWideChar(CP_ACP, 0, a_path.c_str(), static_cast<int>(a_path.size()), nullptr, 0);
        if (wn <= 0) return false;
        std::wstring p(root.size() + static_cast<std::size_t>(wn), L'\0');
        std::copy(root.begin(), root.end(), p.begin());
        ::MultiByteToWideChar(CP_ACP, 0, a_path.c_str(), static_cast<int>(a_path.size()), p.data() + root.size(), wn);
        const HANDLE h = ::CreateFileW(p.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
        if (h == INVALID_HANDLE_VALUE) return false;
        struct Closer { HANDLE h; ~Closer() { ::CloseHandle(h); } } closer{ h };
        LARGE_INTEGER sz{};
        if (!::GetFileSizeEx(h, &sz) || sz.QuadPart <= 0 || sz.QuadPart > 0x7FFFFFFF) return false;
        out.resize(static_cast<std::size_t>(sz.QuadPart));
        for (std::size_t at = 0; at < out.size();) {
            DWORD       got  = 0;
            const DWORD want = static_cast<DWORD>((std::min)(out.size() - at, static_cast<std::size_t>(1u << 24)));
            if (!::ReadFile(h, out.data() + at, want, &got, nullptr) || got == 0) { out.clear(); return false; }
            at += got;
        }
        return true;
    }
}
