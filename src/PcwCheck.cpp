// PcwCheck.cpp - the self-test of the Private Collider Worlds at the main menu
#include "PCH.h"

#include "PcwCheck.h"
#include "UserSettings.h"

#include "PcwMarker.h"
#include <Psapi.h>
#include "PcwRule.h"

#include "FrameLanes.h"
#include "MtpProbe.h"
#include "RigWorld.h"
#include "TestSeq.h"
#include "Tuning.h"
#include "breast/BreastTuning.h"
#include "breast/Engine.h"
#include "breast/PrivateWorld.h"

#include "RE/H/hkpContactListener.h"
#include "RE/H/hkpContactPointEvent.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <limits>
#include <mutex>
#include <string>
#include <vector>

namespace logger = SKSE::log;

namespace {
    namespace E  = PpbBreast::Engine;
    namespace PW = PpbBreast::PrivateWorld;
    namespace R  = PcwRule;
    constexpr int kMaxW = 32;

    struct Trial {
        void*            world{ nullptr };
        int              worker{ -1 };
        void*            bhk[9]{};
        void*            hk[9]{};
        float            slabTop{ 0.f }, g{ -9.81f };
        int              done{ 0 }, n{ 0 };
        int              ran{ 0 };
        int              brk{ 0 };
        std::uint32_t    tid{ 0 };
        bool             oneThread{ true }, ftz{ true };
        R::Result        r{};
        std::atomic<std::uint32_t> asked{ 0 }, yes{ 0 }, no{ 0 }, heard[3]{};
    };

    constexpr int            kMaxT = 64;
    std::array<Trial, kMaxT> g_all;
    std::array<bool, kMaxT>  g_dead{};
    std::array<int, kMaxW>   g_slot{};
    int                      g_n = 0;
    Trial& T(int a_i) { return g_all[static_cast<std::size_t>(g_slot[static_cast<std::size_t>(a_i)])]; }
    std::atomic<int>         g_filterBreak{ 0 };

#pragma code_seg(push, ".pcwtr")
    __declspec(noinline) bool TrialPair(std::uint32_t a, std::uint32_t b) {
        const std::uint32_t w = R::WorldOf(a);
        bool                y = R::PairKind(a, b) != 0;
        const int           k = g_filterBreak.load(std::memory_order_relaxed);
        if (k) y = k == R::kBreakYes;
        if (w < static_cast<std::uint32_t>(kMaxT)) {
            g_all[w].asked.fetch_add(1, std::memory_order_relaxed);
            (y ? g_all[w].yes : g_all[w].no).fetch_add(1, std::memory_order_relaxed);
        }
        return y;
    }
#pragma code_seg(pop)

    struct TrialHeard final : RE::hkpContactListener {
        void ContactPointCallback(const RE::hkpContactPointEvent& e) override;
    } g_heard;
#pragma code_seg(push, ".pcwtr")
    __declspec(noinline) void TrialHeard::ContactPointCallback(const RE::hkpContactPointEvent& e) {
        if (!e.bodies[0] || !e.bodies[1]) return;
        const std::uint32_t a = e.bodies[0]->collidable.broadPhaseHandle.collisionFilterInfo.filter, b = e.bodies[1]->collidable.broadPhaseHandle.collisionFilterInfo.filter;
        const std::uint32_t w = R::WorldOf(a);
        if (w < static_cast<std::uint32_t>(kMaxT)) g_all[w].heard[R::PairKind(a, b)].fetch_add(1, std::memory_order_relaxed);
    }
#pragma code_seg(pop)

    void TrialPre(void* a_p) {
        Trial& t = *static_cast<Trial*>(a_p);
        if (t.brk == R::kBreakHang && t.r.steps == -1)
            for (;;) ::Sleep(1000);
        const std::uint32_t tid = ::GetCurrentThreadId();
        if (t.tid && t.tid != tid) t.oneThread = false;
        t.tid = tid;
        if (!(_mm_getcsr() & 0x8000)) t.ftz = false;
        if (t.brk == R::kBreakDrive) return;
        const float x      = R::kDriveMs * R::kStepS * static_cast<float>(t.done + t.n);
        const float inv    = 1.f / (R::kStepS * static_cast<float>(t.n));
        const float a[3]   = { x, R::kChainY, R::kChainZ }, h[3] = { x, R::kHandY, R::kChainZ };
        const float q[4]   = { 0.f, 0.f, 0.f, 1.f };
        E::KeyframeTo(t.hk[R::kAnchor], a, q, inv);
        E::KeyframeTo(t.hk[R::kHand], h, q, inv);
        if (t.brk == R::kBreakNaN && t.done <= 40 && 40 < t.done + t.n) {
            const float nan  = std::numeric_limits<float>::quiet_NaN();
            const float p[3] = { nan, nan, nan };
            E::SetPose(t.hk[R::kStrand], p, q);
        }
    }

    std::string g_why;
    std::string g_receipt;
    std::string g_suspects;
    bool        g_pagesRead = false;

    struct Head { std::uint32_t rva; const char* what; std::uint8_t n, b[48]; };

    constexpr Head kHeads[] = {
        { 0xE06110, "bhkRigidBodyCinfo ctor", 16, { 0x48, 0x89, 0x4C, 0x24, 0x08, 0x53, 0x48, 0x83, 0xEC, 0x30, 0x48, 0xC7, 0x44, 0x24, 0x20, 0xFE } },
        { 0x2AEC80, "bhkRigidBody ctor", 16, { 0x48, 0x89, 0x4C, 0x24, 0x08, 0x57, 0x48, 0x83, 0xEC, 0x30, 0x48, 0xC7, 0x44, 0x24, 0x20, 0xFE } },
        { 0xAB0CB0, "hkpWorld::addEntity", 16, { 0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x74, 0x24, 0x10, 0x57, 0x48, 0x83, 0xEC, 0x40, 0x83 } },
        { 0xAB0E50, "hkpWorld::removeEntity", 16, { 0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x74, 0x24, 0x10, 0x57, 0x48, 0x83, 0xEC, 0x30, 0x83 } },
        { 0xAF6DD0, "applyHardKeyFrame", 16, { 0x48, 0x8B, 0xC4, 0x48, 0x89, 0x58, 0x10, 0x48, 0x89, 0x70, 0x18, 0x57, 0x48, 0x81, 0xEC, 0x90 } },
        { 0xAA9030, "setPositionAndRotation", 16, { 0x40, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x8B, 0xD9, 0x48, 0x81, 0xC1, 0x50, 0x01, 0x00, 0x00 } },
        { 0xE62630, "bhkGroupConstraint ctor", 16, { 0x48, 0x89, 0x4C, 0x24, 0x08, 0x57, 0x48, 0x83, 0xEC, 0x30, 0x48, 0xC7, 0x44, 0x24, 0x20, 0xFE } },
        { 0xAB1BA0, "hkpWorld::removeConstraint", 16, { 0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x74, 0x24, 0x10, 0x57, 0x48, 0x83, 0xEC, 0x30, 0x83 } },
        { 0x2AEB70, "bhkBoxShape ctor", 16, { 0x48, 0x89, 0x4C, 0x24, 0x08, 0x57, 0x48, 0x83, 0xEC, 0x30, 0x48, 0xC7, 0x44, 0x24, 0x20, 0xFE } },
        { 0xE08B10, "bhkRigidBody: a joint into its list", 16, { 0x40, 0x57, 0x48, 0x83, 0xEC, 0x30, 0x48, 0xC7, 0x44, 0x24, 0x20, 0xFE, 0xFF, 0xFF, 0xFF, 0x48 } },
        { 0xE08A70, "bhkRigidBody: a joint out of its list", 16, { 0x40, 0x57, 0x48, 0x83, 0xEC, 0x30, 0x48, 0xC7, 0x44, 0x24, 0x20, 0xFE, 0xFF, 0xFF, 0xFF, 0x48 } },
        { 0xE08040, "bhkRigidBody::SetMotionType", 16, { 0x40, 0x57, 0x48, 0x83, 0xEC, 0x40, 0x48, 0xC7, 0x44, 0x24, 0x20, 0xFE, 0xFF, 0xFF, 0xFF, 0x48 } },
        { 0xAB3110, "updateCollisionFilterOnEntity", 16, { 0x44, 0x89, 0x4C, 0x24, 0x20, 0x55, 0x53, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56, 0x48, 0x8D, 0xAC } },
        { 0xAC16E0, "ragdoll joint: setInBodySpace", 16, { 0x48, 0x83, 0xEC, 0x28, 0x48, 0x8B, 0x44, 0x24, 0x58, 0x0F, 0x29, 0x74, 0x24, 0x10, 0x0F, 0x29 } },
        { 0xE3DE70, "malleable: setWrapped", 16, { 0x48, 0x8B, 0x49, 0x08, 0x48, 0x85, 0xC9, 0x0F, 0x85, 0x13, 0xFC, 0xFF, 0xFF, 0xC3, 0xCC, 0xCC } },
        { 0xE3DE90, "malleable: setStrength", 16, { 0x48, 0x8B, 0x41, 0x08, 0x48, 0x85, 0xC0, 0x74, 0x05, 0xF3, 0x0F, 0x11, 0x48, 0x38, 0xC3, 0xCC } },
        { 0xE18840, "bhkListShape ctor", 16, { 0x48, 0x89, 0x4C, 0x24, 0x08, 0x57, 0x48, 0x83, 0xEC, 0x30, 0x48, 0xC7, 0x44, 0x24, 0x20, 0xFE } },
        { 0xAB5580, "hkpWorld::addContactListener", 16, { 0x48, 0x89, 0x5C, 0x24, 0x08, 0x57, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x8D, 0x99, 0x58, 0x02, 0x00 } },
        { 0xAA6FE0, "hkpEntity::addContactListener", 16, { 0x48, 0x89, 0x5C, 0x24, 0x08, 0x57, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x8D, 0x99, 0x90, 0x02, 0x00 } },
        { 0xA01280, "addReference", 16, { 0x40, 0x57, 0x48, 0x83, 0xEC, 0x20, 0x66, 0x83, 0x79, 0x08, 0x00, 0x48, 0x8B, 0xF9, 0x0F, 0x84 } },
        { 0xE085D0, "bhkRigidBody::setActivated", 16, { 0x40, 0x57, 0x48, 0x83, 0xEC, 0x40, 0x48, 0xC7, 0x44, 0x24, 0x20, 0xFE, 0xFF, 0xFF, 0xFF, 0x48 } },
        { 0xE311E0, "room row R1", 18, { 0x40, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x8B, 0x01, 0x48, 0x8B, 0xD9, 0xFF, 0x90, 0x38, 0x01, 0x00, 0x00 } },
        { 0xE311F2, "room row R2", 21, { 0x48, 0x85, 0xC0, 0x74, 0x09, 0x48, 0x8B, 0x88, 0x30, 0x04, 0x00, 0x00, 0xEB, 0x02, 0x33, 0xC9, 0x48, 0x85, 0xC9, 0x74, 0x0E } },
        { 0xE31215, "room row R3", 8, { 0x32, 0xC0, 0x48, 0x83, 0xC4, 0x20, 0x5B, 0xC3 } },
        { 0xE30A5C, "room row R4", 10, { 0x48, 0x83, 0xB8, 0x30, 0x04, 0x00, 0x00, 0x00, 0x74, 0x0C } },
        { 0xDF90B0, "room row R5", 15, { 0x40, 0x53, 0x48, 0x83, 0xEC, 0x30, 0x48, 0xC7, 0x44, 0x24, 0x20, 0xFE, 0xFF, 0xFF, 0xFF } },
        { 0xDF90E7, "room row R6", 48, { 0x48, 0x8B, 0x41, 0x10, 0x48, 0x85, 0xC0, 0x74, 0x2B, 0x48, 0x83, 0xC0, 0x20, 0x74, 0x25, 0x48, 0x8B, 0x08, 0x48, 0x85, 0xC9, 0x74, 0x1D, 0x48,
                                         0x8B, 0x49, 0x10, 0x48, 0x85, 0xC9, 0x74, 0x14, 0x83, 0xC8, 0xFF, 0xF0, 0x0F, 0xC1, 0x41, 0x08, 0x83, 0xF8, 0x01, 0x75, 0x07, 0x48, 0x8B, 0x01 } },
        { 0xE0744B, "room row R7", 48, { 0x0F, 0x57, 0xC0, 0x0F, 0x2E, 0x82, 0xD0, 0x00, 0x00, 0x00, 0x74, 0x33, 0x0F, 0xBE, 0x8A, 0xFC, 0x00, 0x00, 0x00, 0x8D, 0x41, 0xFC, 0x83, 0xF8,
                                         0x01, 0x77, 0x12, 0x8B, 0xE9, 0xC6, 0x82, 0xFC, 0x00, 0x00, 0x00, 0x01, 0xC6, 0x82, 0xFF, 0x00, 0x00, 0x00, 0x04 } },
        { 0xABDC4E, "room row R8", 22, { 0x41, 0x83, 0xFC, 0x05, 0x44, 0x89, 0xB7, 0xF8, 0x00, 0x00, 0x00, 0x48, 0x8D, 0x4C, 0x24, 0x50, 0x0F, 0x95, 0xC0, 0x88, 0x47, 0x4A } },
    };
    constexpr std::uint32_t kPages[] = {
#include "PcwPages.inc"
    };
    constexpr std::uint32_t kPageLo = 0xA00000, kPageN = 496;
    static_assert(std::size(kPages) == kPageN);

    std::uintptr_t Base() {
        static const std::uintptr_t b = REL::Module::get().base();
        return b;
    }
    std::string ModuleOf(std::uintptr_t a_at) {
        HMODULE h = nullptr;
        if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCWSTR>(a_at), &h) || !h) return {};
        char        path[MAX_PATH]{};
        std::string s(path, GetModuleFileNameA(h, path, MAX_PATH));
        const auto  slash = s.find_last_of("\\/");
        return slash == std::string::npos ? s : s.substr(slash + 1);
    }
    bool ReadAt(std::uintptr_t a_at, std::size_t a_n) {
        MEMORY_BASIC_INFORMATION m{};
        if (!VirtualQuery(reinterpret_cast<const void*>(a_at), &m, sizeof m) || m.State != MEM_COMMIT) return false;
        return m.Protect != 0 && (m.Protect & (PAGE_NOACCESS | PAGE_GUARD | PAGE_EXECUTE)) == 0 && a_at + a_n <= reinterpret_cast<std::uintptr_t>(m.BaseAddress) + m.RegionSize;
    }
    bool ExecAt(std::uintptr_t a_at, std::size_t a_n) {
        MEMORY_BASIC_INFORMATION m{};
        if (!VirtualQuery(reinterpret_cast<const void*>(a_at), &m, sizeof m) || m.State != MEM_COMMIT) return false;
        constexpr DWORD x = PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;
        return (m.Protect & x) != 0 && (m.Protect & (PAGE_GUARD | PAGE_EXECUTE)) == 0 && a_at + a_n <= reinterpret_cast<std::uintptr_t>(m.BaseAddress) + m.RegionSize;
    }

    std::string LeadsTo(std::uintptr_t a_at) {
        for (int i = 0; i < 3; ++i) {
            if (std::string m = ModuleOf(a_at); !m.empty()) return m;
            if (!ExecAt(a_at, 16)) return {};
            const auto*  p = reinterpret_cast<const std::uint8_t*>(a_at);
            std::int32_t d = 0;
            if (p[0] == 0xFF && p[1] == 0x25) {
                std::memcpy(&d, p + 2, 4);
                const std::uintptr_t slot = a_at + 6 + static_cast<std::intptr_t>(d);
                if (!ReadAt(slot, 8)) return {};
                std::memcpy(&a_at, reinterpret_cast<const void*>(slot), 8);
            } else if (p[0] == 0xE9) {
                std::memcpy(&d, p + 1, 4);
                a_at += 5 + static_cast<std::intptr_t>(d);
            } else if (p[0] == 0x48 && p[1] == 0xB8) std::memcpy(&a_at, p + 2, 8);
            else return "a stub in no module";
        }
        return ModuleOf(a_at);
    }
    std::uint32_t Crc(const std::uint8_t* a_p, std::size_t a_n) {
        static const auto t = [] {
            std::array<std::array<std::uint32_t, 256>, 8> o{};
            for (std::uint32_t i = 0; i < 256; ++i) {
                std::uint32_t c = i;
                for (int k = 0; k < 8; ++k) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
                o[0][i] = c;
            }
            for (std::uint32_t i = 0; i < 256; ++i)
                for (int k = 1; k < 8; ++k) o[k][i] = (o[k - 1][i] >> 8) ^ o[0][o[k - 1][i] & 0xFF];
            return o;
        }();
        std::uint32_t c = 0xFFFFFFFFu;
        for (; a_n >= 8; a_p += 8, a_n -= 8) {
            std::uint32_t lo, hi;
            std::memcpy(&lo, a_p, 4);
            std::memcpy(&hi, a_p + 4, 4);
            lo ^= c;
            c = t[7][lo & 0xFF] ^ t[6][(lo >> 8) & 0xFF] ^ t[5][(lo >> 16) & 0xFF] ^ t[4][lo >> 24] ^ t[3][hi & 0xFF] ^ t[2][(hi >> 8) & 0xFF] ^ t[1][(hi >> 16) & 0xFF] ^ t[0][hi >> 24];
        }
        for (; a_n; ++a_p, --a_n) c = t[0][(c ^ *a_p) & 0xFF] ^ (c >> 8);
        return c ^ 0xFFFFFFFFu;
    }

    void ReadReceipts() {
        const auto  t0 = std::chrono::steady_clock::now();
        std::string heads;
        int         off = 0;
        for (const Head& h : kHeads) {
            const std::size_t n = h.rva == 0xE0744B ? 43u : h.n;
            const auto*       p = reinterpret_cast<const std::uint8_t*>(Base() + h.rva);
            if (std::memcmp(p, h.b, n) == 0) continue;
            ++off;
            std::string who;
            if (p[0] == 0xE9 || p[0] == 0xE8) {
                std::int32_t d = 0;
                std::memcpy(&d, p + 1, 4);
                who = LeadsTo(Base() + h.rva + 5 + static_cast<std::intptr_t>(d));
            }
            heads += fmt::format("{}{} (module+0x{:X}{})", heads.empty() ? "" : ", ", h.what, h.rva, who.empty() ? std::string() : " -> " + who);
        }
        for (const auto& [o, target] : std::initializer_list<std::pair<std::uint32_t, std::uint32_t>>{ { 0x000u, 0x2B0590u }, { 0x008u, 0xCA6FE0u }, { 0x128u, 0xE30A30u }, { 0x130u, 0xDF8F80u }, { 0x138u, 0xDF89F0u }, { 0x150u, 0xE07FA0u } })
            if (*reinterpret_cast<const std::uintptr_t*>(Base() + 0x15E21D8 + o) != Base() + target) {
                ++off;
                heads += fmt::format("{}room row R9 slot +0x{:X}", heads.empty() ? "" : ", ", o);
            }
        std::vector<std::pair<std::string, int>> who;
        std::string                              pages;
        int                                      changed = 0;
        const auto                               exeEnd  = Base() + reinterpret_cast<const IMAGE_NT_HEADERS*>(Base() + reinterpret_cast<const IMAGE_DOS_HEADER*>(Base())->e_lfanew)->OptionalHeader.SizeOfImage;
        for (std::uint32_t i = 0; i < kPageN; ++i) {
            const auto* p = reinterpret_cast<const std::uint8_t*>(Base() + kPageLo + 4096 * i);
            if (Crc(p, 4096) == kPages[i]) continue;
            ++changed;
            if (changed <= 40) pages += fmt::format("{}{:X}", pages.empty() ? "" : " ", kPageLo + 4096 * i);
            for (int k = 0; k + 5 <= 4096; ++k) {
                if (p[k] != 0xE8 && p[k] != 0xE9) continue;
                std::int32_t d = 0;
                std::memcpy(&d, p + k + 1, 4);
                const std::uintptr_t to = reinterpret_cast<std::uintptr_t>(p) + k + 5 + static_cast<std::intptr_t>(d);
                if ((to >= Base() && to < exeEnd) || !ExecAt(to, 16)) continue;
                std::string m = LeadsTo(to);
                if (m.empty()) m = "?";
                const auto it = std::find_if(who.begin(), who.end(), [&](const auto& x) { return x.first == m; });
                if (it == who.end()) who.emplace_back(m, 1);
                else ++it->second;
            }
        }
        g_suspects.clear();
        for (const auto& [m, k] : who) g_suspects += fmt::format("{}{} ({} jump{})", g_suspects.empty() ? "" : ", ", m, k, k == 1 ? "" : "s");
        if (g_suspects.empty()) g_suspects = changed ? "no jump found" : "nobody";
        g_receipt = fmt::format("Havok's code: {} of {} pages differ from the stock game{} | changed by: {} | functions PPB calls on bodies and joints that read differently: {}{} | read in {:.1f} ms",
                                changed, kPageN, changed ? " [" + pages + (changed > 40 ? " ..." : "") + "]" : std::string(), g_suspects, off, off ? " - " + heads : std::string(),
                                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
        g_pagesRead = true;
    }

    void ReadReceiptsSafe() {
        __try {
            ReadReceipts();
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            g_pagesRead = false;
        }
    }

    std::uint64_t g_pluginNo = 0;
    int           g_pluginN  = 0;
    void ReadPlugins() {
        std::vector<HMODULE> h(2048);
        DWORD                need = 0;
        if (!K32EnumProcessModules(GetCurrentProcess(), h.data(), static_cast<DWORD>(h.size() * sizeof(HMODULE)), &need)) return;
        if (need > h.size() * sizeof(HMODULE)) {
            h.resize(need / sizeof(HMODULE));
            if (!K32EnumProcessModules(GetCurrentProcess(), h.data(), static_cast<DWORD>(h.size() * sizeof(HMODULE)), &need)) return;
        }
        h.resize((std::min)(h.size(), static_cast<std::size_t>(need / sizeof(HMODULE))));
        std::vector<R::Plugin> l;
        for (HMODULE m : h) {
            char        path[1024]{};
            std::string s(path, GetModuleFileNameA(m, path, sizeof path));
            std::string low = s;
            for (char& c : low) c = c == '/' ? '\\' : static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            const auto at = low.rfind("\\skse\\plugins\\");
            if (at == std::string::npos) continue;
            const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(m);
            const auto* nt  = reinterpret_cast<const IMAGE_NT_HEADERS*>(reinterpret_cast<const std::uint8_t*>(m) + dos->e_lfanew);
            if (dos->e_magic != IMAGE_DOS_SIGNATURE || nt->Signature != IMAGE_NT_SIGNATURE) continue;
            l.push_back({ s.substr(at + 14), nt->FileHeader.TimeDateStamp, nt->OptionalHeader.SizeOfImage });
        }
        g_pluginN  = static_cast<int>(l.size());
        g_pluginNo = R::PluginNumber(std::move(l));
    }

    R::Machine                g_m;
    std::atomic<bool>         g_tick{ false };
    std::atomic<bool>         g_noHeap{ false };
    std::atomic<int>          g_ask{ 0 };
    std::atomic<int>          g_hud{ R::kRun };
    std::atomic<bool>         g_armed{ false };
    std::atomic<bool>         g_lostInPlay{ false };
    float                     g_earlySbWorld = 0.f, g_earlyThreads = 3.f;
    std::uint64_t             g_frames = 0;
    const char*               g_seatName = "?";
    int                       g_wantThreads = 0;
    std::uint32_t             g_mainTid = 0;

    std::mutex                g_lastMx;
    std::string               g_lastText = "no check ran yet";
    PcwCheck::Last            g_last;

    double                    g_usRead = 0.0, g_usMake = 0.0, g_usTick = 0.0, g_usTickMax = 0.0, g_usDown = 0.0;
    double                    g_tBegin = 0.0;
    int                       g_by = 0, g_brk = 0, g_ticks = 0;
    bool                      g_saidWait = false, g_read = false;

    double NowS() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

    bool                      g_markerStuck = false;
    double                    g_markerAt    = 0.0;
    double NowUs() { return NowS() * 1e6; }
    float  SbWorld() { return g_frames >= 2 ? PpbBreast::Tuning::Get().sbWorld : g_earlySbWorld; }
    static_assert(kMaxW >= WorkerCount::kCap);
    int    Threads() { return PW::WorkerThreads(g_frames >= 2 ? PpbBreast::Tuning::Get().sbPrivThreads : g_earlyThreads); }
    bool   KeyOffNow() { return R::KeyOff(ObjectHold::g_tune.pcwCheck); }

    bool MakeOne(int a_i, int a_worker, int a_brk) {
        Trial&    t  = T(a_i);
        const int no8 = g_slot[static_cast<std::size_t>(a_i)];
        t.world = nullptr;
        t.worker = a_worker;
        for (int k = 0; k < 9; ++k) t.bhk[k] = t.hk[k] = nullptr;
        t.done = t.n = t.ran = 0;
        t.brk  = a_brk;
        t.tid  = 0;
        t.oneThread = t.ftz = true;
        t.r = R::Result{};
        t.asked.store(0, std::memory_order_relaxed);
        t.yes.store(0, std::memory_order_relaxed);
        t.no.store(0, std::memory_order_relaxed);
        for (auto& h : t.heard) h.store(0, std::memory_order_relaxed);
        const auto no = [&](const char* a_what) {
            g_why = fmt::format("the test world of worker {}: {} could not be made", a_worker, a_what);
            return false;
        };
        std::string why;
        if (!(t.world = PW::Create(&why, PW::Kind::kTrial))) {
            g_why = fmt::format("the test world of worker {} could not be made: {}", a_worker, why);
            return false;
        }
        float g[3]{};
        if (!E::WorldGravity(t.world, g)) return no("its gravity");
        t.g = g[2];
        const auto keep = [&](int a_k, void* a_bhk) {
            t.bhk[a_k] = a_bhk;
            t.hk[a_k]  = E::HkOf(a_bhk);
            return t.hk[a_k] != nullptr;
        };

        E::BodyDesc d;
        d.posM[1] = R::kChainY;
        d.posM[2] = R::kChainZ;
        d.lengthM = R::kCapL;
        d.radiusM = R::kCapR;
        d.restitution    = 0.f;
        d.inertiaIsoKgM2 = 1e-4f;
        d.comAtOrigin    = true;
        d.filterInfo     = R::Word(no8, R::kAnchor);
        d.keyframed      = true;
        if (!keep(R::kAnchor, E::CreateCapsuleBodyInHkpWorld(t.world, d))) return no("the driven anchor");
        d.keyframed  = false;
        d.filterInfo = R::Word(no8, R::kStrand);
        if (!keep(R::kStrand, E::CreateCapsuleBodyInHkpWorld(t.world, d))) return no("the strand's first piece");
        d.posM[0] = R::kCapL;
        if (!keep(8, E::CreateCapsuleBodyInHkpWorld(t.world, d))) return no("the strand's second piece");

        const float half[3] = { R::kSlabHalfXY, R::kSlabHalfXY, R::kSlabHalfZ };
        void*       box     = nullptr;
        if (!E::MakeOwnBoxShape(half, &box) || !box) return no("the slab's box");
        const float rad = *reinterpret_cast<const float*>(static_cast<const char*>(box) + 0x20);
        if (!(rad >= 0.f && rad <= 1.f)) return no("the slab's box (its convex radius does not read)");
        E::RoomBodyDesc rd;
        rd.hkShape     = box;
        rd.filterInfo  = R::Word(no8, R::kSlab);
        rd.posM[2]     = -(R::kSlabHalfZ + rad);
        rd.friction    = 0.5f;
        rd.quality     = E::kQualityFixed;
        E::RoomBodyMade made;
        if (!keep(R::kSlab, E::CreateRoomBodyDetached(rd, made)) || made.refused) {
            if (made.refused) g_why = fmt::format("the test world of worker {}: the slab was refused - {}", a_worker, made.refused);
            else no("the slab");
            if (made.refused) t.bhk[R::kSlab] = nullptr;
            return false;
        }
        if (!E::SetContactReport(t.hk[R::kSlab], 0, 1) || !E::AddBodyToHkpWorld(t.world, t.bhk[R::kSlab])) return no("the slab in its world");

        const float a0[3] = { -R::kListHalfL, -R::kListY, 0.f }, b0[3] = { R::kListHalfL, -R::kListY, 0.f };
        const float xa[1][3] = { { -R::kListHalfL, R::kListY, 0.f } }, xb[1][3] = { { R::kListHalfL, R::kListY, 0.f } }, xr[1] = { R::kListR };
        E::BodyDesc l;
        l.customEnds = true;
        std::memcpy(l.endA, a0, sizeof a0);
        std::memcpy(l.endB, b0, sizeof b0);
        l.radiusM = R::kListR;
        l.nExtra  = 1;
        l.extraA  = xa;
        l.extraB  = xb;
        l.extraR  = xr;
        l.massKg  = 0.5f;
        l.restitution    = 0.f;
        l.inertiaIsoKgM2 = 1e-3f;
        l.comAtOrigin    = true;
        l.posM[0] = -0.2f;
        l.posM[2] = R::kDropZ;
        l.filterInfo = R::Word(no8, R::kLands);
        if (!keep(R::kLands, E::CreateCapsuleBodyInHkpWorld(t.world, l))) return no("the piece that must land");
        l.posM[0]    = 0.2f;
        l.filterInfo = R::Word(no8, R::kPasses);
        if (!keep(R::kPasses, E::CreateCapsuleBodyInHkpWorld(t.world, l))) return no("the piece that must fall through");
        const auto lists = E::TakeListShapeReport();
        if (!lists.first.empty()) g_receipt += " | the session's first list shape: " + lists.first;
        if (lists.fellBack) {
            g_why = fmt::format("the test world of worker {}: a list shape could not be made - {}", a_worker, lists.lastFailure);
            return false;
        }

        E::BoxDesc h;
        h.posM[1] = R::kHandY;
        h.posM[2] = R::kChainZ;
        for (float& v : h.halfM) v = R::kHandHalf;
        h.filterInfo = R::Word(no8, R::kHand);
        if (!keep(R::kHand, E::CreateBoxBodyInHkpWorld(t.world, h))) return no("the driven box");
        E::BodyDesc b = d;
        b.posM[0] = R::kBallX;
        b.posM[1] = R::kHandY;
        b.massKg  = 0.2f;
        b.inertiaIsoKgM2 = 1e-3f;
        b.gravityFactor  = 0.f;
        b.filterInfo     = R::Word(no8, R::kBall);
        if (!keep(R::kBall, E::CreateCapsuleBodyDetached(b)) || !E::SetContactReport(t.hk[R::kBall], 0, 1) || !E::AddBodyToHkpWorld(t.world, t.bhk[R::kBall])) return no("the piece the box pushes");

        if (a_brk != R::kBreakJoint) {
            E::JointDesc j;
            j.twistLo = -0.5f;
            j.twistHi = 0.5f;
            j.cone    = 2.8f;
            void* w   = E::MakeRagdollJoint(t.hk[R::kAnchor], t.hk[R::kStrand], j, 0, nullptr);
            if (!w || !E::AddJointToHkpWorld(t.world, w, t.bhk[R::kAnchor], t.bhk[R::kStrand])) return no("the ragdoll joint");
        }
        const float pa[3] = { R::kCapL, 0.f, 0.f }, pb[3] = { 0.5f * R::kCapL, 0.f, 0.f };
        void*       link  = E::MakeDistanceLink(t.hk[R::kStrand], t.hk[8], pa, pb, R::kLinkM, 0, &why);
        if (!link || !E::AddJointToHkpWorld(t.world, link, t.bhk[R::kStrand], t.bhk[8])) return no("the distance link");

        auto&      L      = static_cast<RE::hkpWorld*>(t.world)->contactListeners;
        const auto before = L.size();
        using Add = void* (*)(RE::hkpWorld*, RE::hkpContactListener*);
        static REL::Relocation<Add> add{ REL::Offset(0xAB5580) };
        add(static_cast<RE::hkpWorld*>(t.world), &g_heard);
        if (L.size() != before + 1 || L[L.size() - 1] != &g_heard) return no("the contact listener");
        return true;
    }
    void ReadOne(Trial& t) {
        R::Result r;
        r.steps   = t.ran;
        r.refused = PW::RefusedStepsOf(t.world);
        float R9[9][9], P[9][3];
        r.finite = true;
        for (int k = 1; k < 9; ++k)
            if (!E::BodyTransform(t.hk[k], R9[k], P[k])) {
                r.finite = false;
                for (float& v : P[k]) v = std::numeric_limits<float>::quiet_NaN();
                for (float& v : R9[k]) v = std::numeric_limits<float>::quiet_NaN();
            }
        const float X = R::kDriveMs * R::kStepS * static_cast<float>(R::kSteps);
        const auto  far3 = [](const float* a, const float* b) { return std::sqrt((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2])); };
        r.anchorErr = P[R::kAnchor][0] - X;
        r.handErr   = P[R::kHand][0] - X;
        r.jointGap  = far3(P[R::kAnchor], P[R::kStrand]);
        const float ea[3] = { R::kCapL, 0.f, 0.f }, eb[3] = { 0.5f * R::kCapL, 0.f, 0.f };
        float       a[3], b[3];
        E::MulVec(R9[R::kStrand], ea, a);
        E::MulVec(R9[8], eb, b);
        for (int k = 0; k < 3; ++k) {
            a[k] += P[R::kStrand][k];
            b[k] += P[8][k];
        }
        r.linkErr = far3(a, b) - R::kLinkM;
        r.landZ   = P[R::kLands][2];
        r.passErr = P[R::kPasses][2] - R::FallZ(t.g, R::kStepS, R::kSteps);
        r.ballX   = P[R::kBall][0];
        r.ballGap = (P[R::kBall][0] - R::kCapR) - (P[R::kHand][0] + R::kHandHalf);
        r.heardOther = t.heard[0].load(std::memory_order_relaxed);
        r.heardLand  = t.heard[1].load(std::memory_order_relaxed);
        r.heardBall  = t.heard[2].load(std::memory_order_relaxed);
        r.asked = t.asked.load(std::memory_order_relaxed);
        r.yes   = t.yes.load(std::memory_order_relaxed);
        r.no    = t.no.load(std::memory_order_relaxed);
        t.r = r;
    }

    struct Env {
        bool KeyOff() const { return KeyOffNow(); }

        bool Wanted() const { return !UserSettings::PcwOff() && (ObjectHold::RigWorldAsked() || ObjectHold::PcwOneLevelAsked() > 0 || SbWorld() >= 1.5f); }
        int  TakeAsk() const { return g_ask.exchange(0, std::memory_order_acq_rel); }
        int  BreakNow() const { return TestSeq::Running() ? R::BreakOf(ObjectHold::g_tune.pcwCheckBreak) : 0; }
        void Gate(bool a_open) const {
            if (PcwCheck::g_open.load(std::memory_order_relaxed) != a_open) PcwCheck::g_open.store(a_open, std::memory_order_release);
        }
        void Begin(int a_by, int a_brk) const {
            g_by  = a_by;
            g_brk = a_brk;
            g_why.clear();
            g_n   = 0;
            g_read = false;
            g_usRead = g_usMake = g_usTick = g_usTickMax = g_usDown = 0.0;
            g_ticks  = 0;
            g_tBegin = NowS();
            g_saidWait = false;
            g_wantThreads = Threads();
            g_hud.store(R::kRun, std::memory_order_relaxed);
            if (a_by == 1) {
                g_pagesRead = false;
                if (const int left = PcwMarker::Remove()) logger::warn("PCW CHECK: the old marker file could not be deleted ({})", left == 1 ? "marked as finished instead" : "it stands as it was");
            }
            logger::info("PCW CHECK begins - {}{} | the PCW is OFF until it has passed (rigWorld and pcwOne read 0, every Havok breast in the game's world) | {} worker thread(s) wanted | seat: {}",
                         a_by == 0 ? "the game's start" : a_by == 1 ? "asked in the console (pcwcheck)" : "asked by a test script", a_brk ? fmt::format(" | TEST FAULT {} (pcwCheckBreak)", a_brk) : std::string(),
                         g_wantThreads, g_seatName);
        }
        R::MarkerSays Marker() const {
            char                buf[2048];
            const bool          there = PcwMarker::Read(buf, sizeof buf);
            const R::MarkerSays m     = R::MarkerRule(there, buf, g_pluginNo);
            for (char* c = buf; *c; ++c)
                if (*c == '\r' || *c == '\n') *c = ' ';
            if (m == R::kMarkerCounts) g_why = fmt::format("the marker file of the last check is still there: that check did not come to its end (a crash, a hang ended by hand, the power). It says: {}", buf[0] ? buf : "(nothing)");
            if (m == R::kMarkerOtherList)
                logger::warn("PCW CHECK: the last check did not come to its end, but your SKSE plugins changed since then ({:016X} now, {} DLLs) - one new try. The old marker said: {}", g_pluginNo, g_pluginN, buf);
            return m;
        }
        bool MarkerWrite() const {
            SYSTEMTIME s{};
            GetLocalTime(&s);
            const std::string t = fmt::format("PCW CHECK STARTED {:04}-{:02}-{:02} {:02}:{:02}:{:02}\r\nplugins={:016X} ({} SKSE plugin DLLs)\r\nwho changed Havok's code: {}\r\n"
                                              "PPB writes this file before its private physics check and deletes it when the check ends. Still here at the next start = the game stopped inside that check: PPB then keeps its "
                                              "private physics off. It tries again when your SKSE plugins change, or when you type pcwcheck in the console.\r\n",
                                              s.wYear, s.wMonth, s.wDay, s.wHour, s.wMinute, s.wSecond, g_pluginNo, g_pluginN, g_suspects);
            PcwMarker::Stage("the workers' start");
            g_markerStuck = false;
            if (PcwMarker::Write(t.c_str())) return true;
            g_why = fmt::format("the marker file could not be written beside PPB.log (Windows error {}) - without it a crash could not be kept to one", GetLastError());
            return false;
        }
        void MarkerRemove() const {
            const int left = PcwMarker::Remove();
            g_markerStuck  = left == 2;
            g_markerAt     = NowS();
            if (left) logger::warn("PCW CHECK: the marker file could not be deleted ({})", left == 1 ? "it was marked as finished: the next start does not count it" : "it stands: the next start may keep the PCW off - delete PPB_pcw_check.txt beside PPB.log, or type pcwcheck");
        }
        int LiveWorlds() const {
            const int n = PW::LiveWorlds() + (PW::WorkersBusy() ? 1 : 0);
            if (n && !g_saidWait) {
                g_saidWait = true;
                logger::info("PCW CHECK: waits for the {} private world(s) in use to be taken down (PPB's next frames; not while the game is paused)", PW::LiveWorlds());
            }
            return n;
        }
        R::Reason Read(int a_brk) const {
            const double t0 = NowUs();
            const auto   r  = ReadAll(a_brk);
            g_usRead = NowUs() - t0;
            return r;
        }
        R::Reason ReadAll(int a_brk) const {
            const bool  mt = RigWorld::MtNgRefused(), ef = ::GetModuleHandleA("EngineFixes.dll") != nullptr;
            std::string desc;
            int         mem = PW::MemSystem(&desc);
            if (a_brk == R::kBreakMemory) {
                mem  = 1;
                desc = "TEST FAULT 2: said to be the game's own";
            }
            if (!g_pagesRead) {
                ReadReceiptsSafe();
                if (!g_pagesRead) {
                    g_suspects = "could not be read";
                    g_receipt  = "Havok's code: the look at who changed it could not be finished (a read fault)";
                }
            }
            if (mem != 2) {
                g_why = fmt::format("the Havok memory system is {} ({}); Engine Fixes is {}", mem == 1 ? "the game's own class" : mem == 0 ? "not there" : "another mod's", desc, ef ? "loaded" : "NOT loaded");
                return mem == 3 ? R::kHavokChanged : ef ? R::kEfMemoryOff : R::kNoEngineFixes;
            }
            std::string why;
            bool        ok = PW::ImageCheck(&why);
            if (a_brk == R::kBreakByte) {
                ok  = false;
                why = "TEST FAULT 1: said to differ";
            }
            if (!ok) {
                g_why = "a byte of the Havok code PPB's private worlds call is not the game's: " + why;
                return mt && a_brk == 0 ? R::kMtPhysics : R::kHavokChanged;
            }
            int type = -1;
            if (!PW::SimTypeReads(&type)) {
                g_why = fmt::format("the game's simulation type reads {} (1 or 2 is what PPB's private worlds are built as)", type);
                return mt ? R::kMtPhysics : R::kHavokChanged;
            }
            return R::kPassed;
        }
        R::Reason WorkersBegin() const {
            std::string why;
            if (PW::AvailableBegin(g_wantThreads, &why)) return R::kPassed;
            g_why = why;
            return R::kHavokChanged;
        }
        int WorkersPoll(int a_brk) const {
            std::string why;
            const int   p = PW::AvailablePoll(g_wantThreads, &why);
            if (p > 0 && a_brk == R::kBreakSetup) {
                g_why = "TEST FAULT 3: a worker's Havok memory set-up is said to have failed";
                return -1;
            }
            g_why = p > 0 ? std::string() : p ? "a worker thread could not be prepared: " + why : std::string("a worker thread did not get ready within 5 s");
            return p;
        }
        bool Make(int a_brk) const {
            const double t0 = NowUs();
            PcwMarker::Stage("the test worlds are made");
            int idx[kMaxW];
            g_n = (std::min)(PW::ReadyWorkers(idx, kMaxW), g_wantThreads);
            PW::SetTrialPairRule(&TrialPair);
            g_filterBreak.store(a_brk == R::kBreakYes || a_brk == R::kBreakNo ? a_brk : 0, std::memory_order_relaxed);
            bool ok = g_n > 0;
            if (!ok) g_why = "no worker thread is ready";
            int s = 0;
            for (int i = 0; ok && i < g_n; ++i, ++s) {
                while (s < kMaxT && g_dead[static_cast<std::size_t>(s)]) ++s;
                if (s >= kMaxT) {
                    ok    = false;
                    g_n   = i;
                    g_why = "too many worker threads were lost in this session";
                    break;
                }
                g_slot[static_cast<std::size_t>(i)] = s;
                T(i).world = nullptr;
            }
            for (int i = 0; ok && i < g_n; ++i) ok = MakeOne(i, idx[i], a_brk);
            if (ok && a_brk == R::kBreakHang) T(0).r.steps = -1;
            g_usMake = NowUs() - t0;
            PcwMarker::Stage("the test worlds step");
            return ok;
        }
        void HandOut(int a_done, int a_n, int a_brk) const {
            for (int i = 0; i < g_n; ++i) {
                if (a_brk == R::kBreakNoStep && i == 0) continue;
                Trial& t = T(i);
                t.done = a_done;
                t.n    = a_n;
                if (!PW::TrialStart(t.worker, t.world, R::kStepS * static_cast<float>(a_n), a_n, &TrialPre, &t)) t.n = 0;
            }
        }
        int Poll() const {
            const int out = PW::PollDone();
            if (out == 0)
                for (int i = 0; i < g_n; ++i) {
                    Trial& t = T(i);
                    if (t.world && !PW::Faulted(t.world)) t.ran += t.n;
                    t.n = 0;
                }
            return out;
        }
        int Lost() const {
            int n = 0;
            for (int i = 0; i < g_n; ++i)
                if (T(i).world && PW::Faulted(T(i).world)) {
                    if (!n) g_why = fmt::format("a test step never came back: worker {} (after 5 s; that thread is never used again)", T(i).worker);
                    g_dead[static_cast<std::size_t>(g_slot[static_cast<std::size_t>(i)])] = true;
                    ++n;
                }
            return n;
        }
        void ReadResults() const {
            for (int i = 0; i < g_n; ++i) ReadOne(T(i));
            g_read = true;
        }
        void TakeApart() const {
            const double t0 = NowUs();
            PcwMarker::Stage("the test worlds are taken apart");
            for (int i = 0; i < g_n; ++i) {
                Trial& t = T(i);
                if (t.world && !PW::Faulted(t.world)) {
                    for (int k = 8; k >= 1; --k)
                        if (t.bhk[k]) E::RemoveBodyFromHkpWorld(t.bhk[k], t.world);
                    PW::Destroy(t.world);
                    t.world = nullptr;
                }
            }
            g_filterBreak.store(0, std::memory_order_relaxed);
            g_usDown = NowUs() - t0;
        }
        std::uint32_t JudgeAll() const {
            std::uint32_t all = 0;
            for (int i = 0; i < g_n; ++i) {
                Trial& t = T(i);
                t.r.ftz       = t.tid != 0 && t.ftz;
                t.r.ownThread = t.tid != 0 && t.oneThread && t.tid != g_mainTid;
                for (int k = 0; k < i; ++k)
                    if (T(k).tid == t.tid) t.r.ownThread = false;
                const std::uint32_t m = R::Judge(t.r);
                if (m && g_why.empty()) {
                    for (int b = 0; b < R::kMisses; ++b)
                        if (m & (1u << b)) g_why += (g_why.empty() ? std::string() : std::string("; ")) + R::MissText(b);
                    g_why = fmt::format("worker {}: {}", t.worker, g_why);
                }
                all |= m;
            }
            return all;
        }
        double Now() const { return NowS(); }
        void   Finish(R::Reason a_r, std::uint32_t a_miss) const {
            const bool pass = a_r == R::kPassed;
            const std::string head = fmt::format(
                "PCW CHECK: {} - {}{}{} | {} worker(s), {} steps of 1/90 s each | {} | time: {:.2f} s in all; the main thread's part: reading {:.2f} ms, making {:.2f} ms, taking apart {:.2f} ms, the other frames {:.0f} us "
                "(worst {:.0f} us) | {} | {}",
                pass ? "PASSED, the PCW is ON" : a_r == R::kKeyOff ? "ended by pcwCheck 0, the PCW is ON unchecked" : "FAILED, the PCW is OFF for this session", R::ReasonName(a_r), g_why.empty() ? "" : ": ", g_why, g_n,
                R::kSteps, R::kBandsText, NowS() - g_tBegin, g_usRead / 1000.0, g_usMake / 1000.0, g_usDown / 1000.0, g_ticks ? g_usTick / g_ticks : 0.0, g_usTickMax, g_receipt,
                g_brk ? fmt::format("TEST FAULT {}: {}", g_brk, R::BreakRight(g_brk, a_r, a_miss) ? "seen as expected" : "NOT seen as expected") : std::string("no test fault"));
            if (pass || a_r == R::kKeyOff || g_brk) logger::info("{}", head);
            else logger::warn("{}", head);
            if (g_read)
                for (int i = 0; i < g_n; ++i) {
                    const Trial&     t = T(i);
                    const R::Result& r = t.r;
                    logger::info("PCW CHECK worker {}: {} | {} of {} steps, {} refused | driven {:+.4f} m | joint {:.5f} m | link {:+.5f} m | lands at {:.4f} m | falls {:+.4f} m off the formula (gravity {:.3f}) | box {:+.4f} m | "
                                 "pushed {:+.4f} m ahead, at {:.3f} m | heard: slab {} box {} others {} | filter {} asked, {} yes, {} no | numbers {} | flush-to-zero {} | own thread {} ({})",
                                 t.worker, R::Judge(r) ? "WRONG" : "right", r.steps, R::kSteps, r.refused, r.anchorErr, r.jointGap, r.linkErr, r.landZ, r.passErr, t.g, r.handErr, r.ballGap, r.ballX, r.heardLand, r.heardBall,
                                 r.heardOther, r.asked, r.yes, r.no, r.finite ? "ok" : "BAD", r.ftz ? "on" : "OFF", r.ownThread ? "yes" : "NO", t.tid);
                }
            if (!g_brk && R::ScreenLine(a_r)) g_hud.store(a_r, std::memory_order_release);
            std::lock_guard lk(g_lastMx);
            ++g_last.no;
            g_last.reason = a_r;
            g_last.brk    = g_brk;
            g_last.miss   = a_miss;
            g_lastText    = fmt::format("{}{}{}{}", pass ? "PASSED - the PCW is on" : a_r == R::kKeyOff ? "pcwCheck 0 - the PCW is on, unchecked" : "FAILED - the PCW is off", pass ? "" : ": ", pass ? "" : R::ReasonName(a_r),
                                     pass || g_why.empty() ? std::string() : " (" + g_why + ")");
        }
    };
    Env g_env;

    void TickBody() {
        const double t0 = NowUs();
        if (g_markerStuck && !g_m.Running() && NowS() - g_markerAt >= 1.0) {
            g_markerAt = NowS();
            if (const int left = PcwMarker::Remove(); left != 2) {
                g_markerStuck = false;
                logger::info("PCW CHECK: the marker file is settled now ({}) - another program had held it; the next start does not count it", left ? "marked as finished" : "deleted");
            }
        }
        g_m.Tick(g_env);
        const double us = NowUs() - t0;
        if (g_m.stage == R::Stage::kSteps && g_m.done > 0) {
            g_usTick += us;
            g_usTickMax = (std::max)(g_usTickMax, us);
            ++g_ticks;
        }
        if (!g_m.Running() && g_m.ran && !g_markerStuck && g_ask.load(std::memory_order_relaxed) == 0) g_tick.store(false, std::memory_order_release);
    }
    int TickFilter(EXCEPTION_POINTERS* a_e) {
        const auto at = reinterpret_cast<std::uint64_t>(a_e->ExceptionRecord->ExceptionAddress);
        PcwCheck::NoteFault(static_cast<std::uint32_t>(a_e->ExceptionRecord->ExceptionCode), at, Base(), "the check's own part (the seat's thread)");
        logger::critical("PCW CHECK FAULT on the seat's thread ({}): exception 0x{:08X} at 0x{:X} (module+0x{:X} if inside SkyrimVR.exe), stage: {}. The game will now crash normally; the marker file keeps the PCW off at the next "
                         "start", g_seatName, static_cast<std::uint32_t>(a_e->ExceptionRecord->ExceptionCode), at, at - Base(), PcwMarker::g_stage);
        spdlog::default_logger()->flush();
        return EXCEPTION_CONTINUE_SEARCH;
    }
    void Tick(const char* a_seat) {
        g_seatName = a_seat;
        __try {
            TickBody();
        } __except (TickFilter(GetExceptionInformation())) {
        }
    }
}

namespace PcwCheck {
    void Arm() {
        if (g_armed.exchange(true)) return;
        if (const auto dir = SKSE::log::log_directory()) {
            const std::wstring p = (*dir / "PPB_pcw_check.txt").wstring();
            if (p.size() < std::size(PcwMarker::g_path)) std::memcpy(PcwMarker::g_path, p.c_str(), (p.size() + 1) * sizeof(wchar_t));
        }
        g_mainTid      = ::GetCurrentThreadId();
        g_earlySbWorld = ObjectHold::EarlyReadKnob("sbWorld", 0.f);
        g_earlyThreads = ObjectHold::EarlyReadKnob("sbPrivThreads", 0.f);
        ReadPlugins();
        logger::info("PPB FEATURES: PCW start check = {} [PPB_tuning.txt pcwCheck] | {} | seat: {} | plugin list {:016X} ({} SKSE plugin DLLs)", KeyOffNow() ? "OFF - the PCW is on from the start, unchecked (B115)" : "ON",
                     KeyOffNow() ? "no trial, no marker looked at" : g_env.Wanted() ? "the PCW stays off until the check has passed at the main menu (the PCW CHECK lines)" : "nothing asks for a PCW (rigWorld, pcwOne, sbWorld 2): no check",
                     FrameLanes::SeatInstalled() ? "the main thread after the engine's jobs, also at the main menu" : "PPB's frame callback (the join's seat is not installed): in play", g_pluginNo, g_pluginN);
        g_tick.store(true, std::memory_order_release);
    }
    void AtJoin() {
        if (!g_tick.load(std::memory_order_relaxed)) return;
        const bool heap = PW::ThreadHasHavokHeap();
        if (g_noHeap.load(std::memory_order_relaxed) == heap) g_noHeap.store(!heap, std::memory_order_relaxed);
        if (heap) Tick("the main thread, after the engine's jobs");
    }
    void OnFrame() {
        ++g_frames;
        if (g_lostInPlay.exchange(false, std::memory_order_acq_rel) && !KeyOffNow()) {
            g_open.store(false, std::memory_order_release);
            g_hud.store(R::kWorkerLost, std::memory_order_release);
            logger::error("PCW CHECK: a worker thread was lost IN PLAY (its step did not come back within 5 s) - the PCW is OFF for this session: breasts, hair and clothes go to the game's world. pcwcheck in the "
                          "console checks it again and turns it on. (A PC put to sleep in the middle of a step can look like this)");
            std::lock_guard lk(g_lastMx);
            g_last.reason = R::kWorkerLost;
            g_last.brk    = 0;
            g_lastText    = "the PCW is off: a worker thread was lost in play (a step did not come back within 5 s)";
        }

        static int s_brk = 0;
        const float v    = ObjectHold::g_tune.pcwCheckBreak;
        const int   k    = TestSeq::Running() && v > 0.5f && v < 99.f ? static_cast<int>(v + 0.5f) : 0;
        if (k != s_brk) {
            s_brk = k;
            bool ask = k > 0;
            if (!ask) {
                std::lock_guard lk(g_lastMx);
                ask = g_last.brk != 0 || (g_m.Running() && g_brk != 0);
            }
            if (ask) {
                g_ask.store(2, std::memory_order_release);
                g_tick.store(true, std::memory_order_release);
            }
        }
        if (g_ask.load(std::memory_order_relaxed) || (!g_open.load(std::memory_order_relaxed) && KeyOffNow())) g_tick.store(true, std::memory_order_release);
        if (g_tick.load(std::memory_order_relaxed) && (!FrameLanes::SeatInstalled() || g_noHeap.load(std::memory_order_relaxed))) Tick("PPB's frame callback");
        if (const int r = g_hud.load(std::memory_order_acquire); r > 0) {
            auto* ui = RE::UI::GetSingleton();
            if (!(ui && ui->GameIsPaused())) {
                if (const char* s = R::ScreenLine(r)) {
                    RE::SendHUDMessage::ShowHUDMessage(s);
                    logger::info("PCW CHECK: on screen: \"{}\"", s);
                }
                g_hud.store(R::kRun, std::memory_order_relaxed);
            }
        }
    }
    void NoteLoad() {
        if (g_m.Running()) logger::info("PCW CHECK: a game load begins while the check runs ({}) - it goes on during the loading screen; the PCW stays off until it has passed", R::StageName(g_m.stage));
    }
    void NoteWorkerLost() { g_lostInPlay.store(true, std::memory_order_release); }
    void NoteFault(std::uint32_t a_code, std::uint64_t a_addr, std::uint64_t a_base, const char* a_during) { PcwMarker::Fault(a_code, a_addr, a_base, a_during); }

    void ConsoleCheck(char* a_out, std::size_t a_cap) {
        std::string last;
        {
            std::lock_guard lk(g_lastMx);
            last = g_lastText;
        }
        if (last.size() > 300) last = last.substr(0, 297) + "...";
        std::string s;
        if (!g_armed.load()) s = "PPB pcwcheck: not ready yet.";
        else if (UserSettings::PcwOff()) s = "PPB pcwcheck: the private worlds are switched off (bPrivateWorlds = 0 in PPB_Settings.ini). Write 1 there.";
        else if (KeyOffNow()) s = "PPB pcwcheck: pcwCheck is 0 in PPB_tuning.txt - the PCW is on, unchecked. Set it to 1 to use the check.";
        else {
            g_ask.store(1, std::memory_order_release);
            g_tick.store(true, std::memory_order_release);
            s = "PPB private physics check. Last answer: " + last + "\nA new check starts now: the PCW goes off for about two seconds, then on again if all is right. If the last check crashed the game, this one can too. Type pcwcheck again later for the answer.";
        }
        for (std::size_t at; (at = s.find("the PCW")) != std::string::npos;) s.replace(at, 7, "private physics");
        if (a_out && a_cap) std::snprintf(a_out, a_cap, "%s", s.c_str());
        logger::info("PCW CHECK: pcwcheck typed | {}", last);
    }
    Last LastRun() {
        Last l;
        {
            std::lock_guard lk(g_lastMx);
            l = g_last;
        }
        l.running = g_m.Running() || g_ask.load(std::memory_order_relaxed) != 0;
        l.open    = g_open.load(std::memory_order_relaxed) || KeyOffNow();
        l.worlds  = PW::LiveWorlds();
        return l;
    }
}

#include "PpbCheckParts.h"
namespace PcwCheck {
    int TakeScreenLine() { return g_hud.exchange(PcwRule::kRun, std::memory_order_acq_rel); }
}
