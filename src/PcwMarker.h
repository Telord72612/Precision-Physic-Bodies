// PcwMarker.h - rules and helpers without a Havok body of their own
#pragma once

#ifndef NOMINMAX
#   define NOMINMAX
#endif
#include <Windows.h>

#include <atomic>
#include <cstdint>
#include <cstring>

namespace PcwMarker {
    inline wchar_t           g_path[600]{};
    inline std::atomic<bool> g_live{ false };
    inline char              g_stage[64]{};

    inline bool Put(const char* a_text, bool a_fresh) {
        const HANDLE h = CreateFileW(g_path, a_fresh ? GENERIC_WRITE : FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, a_fresh ? CREATE_ALWAYS : OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE) return false;
        const DWORD want = static_cast<DWORD>(std::strlen(a_text));
        DWORD       n    = 0;
        const BOOL  ok   = WriteFile(h, a_text, want, &n, nullptr);
        CloseHandle(h);
        return ok && n == want;
    }

    inline bool Read(char* a_buf, DWORD a_cap) {
        a_buf[0] = 0;
        if (!g_path[0] || GetFileAttributesW(g_path) == INVALID_FILE_ATTRIBUTES) return false;
        const HANDLE h = CreateFileW(g_path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE) return true;
        DWORD n = 0;
        if (!ReadFile(h, a_buf, a_cap - 1, &n, nullptr)) n = 0;
        a_buf[n] = 0;
        CloseHandle(h);
        return true;
    }
    inline bool Write(const char* a_text) {
        if (!g_path[0] || !Put(a_text, true)) return false;
        g_live.store(true, std::memory_order_release);
        return true;
    }
    inline void Stage(const char* a_what) {
        std::size_t i = 0;
        for (; a_what[i] && i + 1 < sizeof(g_stage); ++i) g_stage[i] = a_what[i];
        g_stage[i] = 0;
    }

    inline int Remove() {
        g_live.store(false, std::memory_order_release);
        if (!g_path[0] || GetFileAttributesW(g_path) == INVALID_FILE_ATTRIBUTES || DeleteFileW(g_path)) return 0;
        return Put("FINISHED - this check came to its end; Windows did not let PPB delete the file\r\n", true) ? 1 : 2;
    }
    inline char* Hex(char* a_p, std::uint64_t a_v, int a_digits) {
        for (int i = a_digits - 1; i >= 0; --i) *a_p++ = "0123456789ABCDEF"[(a_v >> (4 * i)) & 0xF];
        return a_p;
    }
    inline char* Str(char* a_p, const char* a_end, const char* a_s) {
        while (a_s && *a_s && a_p < a_end) *a_p++ = *a_s++;
        return a_p;
    }

    inline void Fault(std::uint32_t a_code, std::uint64_t a_addr, std::uint64_t a_base, const char* a_during) {
        if (!g_live.load(std::memory_order_acquire)) return;
        char  b[320];
        char* p = b;
        char* const e = b + sizeof(b) - 60;
        p = Str(p, e, "FAULT ");
        p = Hex(p, a_code, 8);
        p = Str(p, e, " at ");
        p = Hex(p, a_addr, 16);
        if (a_base && a_addr >= a_base && a_addr - a_base < 0x10000000ull) {
            p = Str(p, e, " = SkyrimVR.exe+");
            p = Hex(p, a_addr - a_base, 7);
        }
        p = Str(p, e, " during ");
        p = Str(p, e, a_during);
        p = Str(p, e, " | stage: ");
        p = Str(p, e, g_stage);
        p = Str(p, b + sizeof(b) - 3, "\r\n");
        *p = 0;
        (void)Put(b, false);
    }
}
