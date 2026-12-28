// PrivateWorld.cpp - bare Havok worlds and PPB's worker threads
#include "PrivateWorld.h"

#include "Softbody.h"
#include "../MtpProbe.h"
#include "../PcwCheck.h"

#ifndef NOMINMAX
#   define NOMINMAX
#endif
#include <Windows.h>

#include <bit>

namespace logger = SKSE::log;

namespace PpbBreast::PrivateWorld {

    namespace {
        namespace Off {
            constexpr std::uintptr_t RouterCtor      = 0xA024C0;
            constexpr std::uintptr_t ReplaceInstance = 0xA024A0;
            constexpr std::uintptr_t MonitorInit     = 0xA07440;
            constexpr std::uintptr_t InitThread      = 0xA125D0;
            constexpr std::uintptr_t MemSystemPtr    = 0x30A9F30;
            constexpr std::uintptr_t MemSystemVtbl   = 0x1831790;
            constexpr std::uintptr_t TlsRouterIndex  = 0x30A8C04;
            constexpr std::uintptr_t WorkerMain      = 0xE96660;
            constexpr std::uintptr_t GameCinfoCtor   = 0xDF9360;
            constexpr std::uintptr_t HkCinfoCtor     = 0xAAA0E0;
            constexpr std::uintptr_t GameCinfoVtbl   = 0x1823918;
            constexpr std::uintptr_t SetBroadSize    = 0xAAA440;
            constexpr std::uintptr_t WorldCtor       = 0xAAF300;
            constexpr std::uintptr_t WorldDtorSlot0  = 0xAB90E0;
            constexpr std::uintptr_t RegisterAgents  = 0xB8C930;
            constexpr std::uintptr_t RegisterAgents2 = 0xBDA260;
            constexpr std::uintptr_t SimStep         = 0xAC9150;
            constexpr std::uintptr_t RemoveReference = 0xA01340;
            constexpr std::uintptr_t VtblHkpWorld    = 0x17B70E8;
            constexpr std::uintptr_t VtblGameFilterLo = 0x18292D8;
            constexpr std::uintptr_t VtblGameFilterHi = 0x1829358;
            constexpr std::uintptr_t ThreadStartLock = 0x31890A0;
            constexpr std::uintptr_t GameThreadInit  = 0xE4DD56;
            constexpr std::size_t    WorldSize       = 0x440;
            constexpr std::size_t    WorldSim        = 0x10;
            constexpr std::size_t    WorldWatchdog   = 0x78;
            constexpr std::size_t    WorldKdTree     = 0x90;
            constexpr std::size_t    WorldFilter     = 0xD0;
            constexpr std::size_t    WorldDispatcher = 0xD8;
            constexpr std::size_t    WorldHybridBp   = 0x149;
            constexpr std::size_t    WorldBhkBack    = 0x430;
            constexpr std::size_t    WorldSolverIters = 0x3D4;
            constexpr std::size_t    RouterTemp      = 0x50;
            constexpr std::size_t    RouterHeap      = 0x58;
            constexpr std::size_t    RouterSolver    = 0x68;
            constexpr std::size_t    CinfoSimType    = 0xE9;
        }

        std::uintptr_t Base() {
            static const std::uintptr_t b = REL::Module::get().base();
            return b;
        }
        template <class T>
        T* P(std::uintptr_t a_off) { return reinterpret_cast<T*>(Base() + a_off); }
        template <class F>
        F Fn(std::uintptr_t a_off) { return reinterpret_cast<F>(Base() + a_off); }
        template <class T>
        T& Field(void* a_obj, std::size_t a_off) { return *reinterpret_cast<T*>(static_cast<char*>(a_obj) + a_off); }

        double NowUs() { return std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

        std::string OwnerOf(const void* a_addr, std::uintptr_t* a_off = nullptr) {
            HMODULE h = nullptr;
            if (!a_addr || !GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                               static_cast<LPCWSTR>(a_addr), &h) || !h)
                return "no module";
            if (a_off) *a_off = reinterpret_cast<std::uintptr_t>(a_addr) - reinterpret_cast<std::uintptr_t>(h);
            char path[MAX_PATH]{};
            const DWORD n = GetModuleFileNameA(h, path, MAX_PATH);
            std::string s(path, n);
            const auto slash = s.find_last_of("\\/");
            return slash == std::string::npos ? s : s.substr(slash + 1);
        }
        std::string Lower(std::string a_s) {
            for (auto& c : a_s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            return a_s;
        }

        bool BytesAt(std::uintptr_t a_off, std::initializer_list<std::uint8_t> a_bytes, const char* a_what, std::string& a_why) {
            const auto* p = P<const std::uint8_t>(a_off);
            std::size_t i = 0;
            for (auto b : a_bytes) {
                if (p[i] != b) {
                    if (a_why.empty()) a_why = fmt::format("{} at module+0x{:X}: byte {} is {:02X}, expected {:02X}", a_what, a_off, i, p[i], b);
                    return false;
                }
                ++i;
            }
            return true;
        }
        bool RelTarget(std::uintptr_t a_instrOff, std::size_t a_relPos, std::size_t a_len, std::uintptr_t a_target, const char* a_what, std::string& a_why) {
            const auto* p = P<const std::uint8_t>(a_instrOff);
            std::int32_t rel;
            std::memcpy(&rel, p + a_relPos, 4);
            const std::uintptr_t got = a_instrOff + a_len + static_cast<std::intptr_t>(rel);
            if (got != a_target) {
                if (a_why.empty()) a_why = fmt::format("{} at module+0x{:X} points at module+0x{:X}, expected module+0x{:X}", a_what, a_instrOff, got, a_target);
                return false;
            }
            return true;
        }

        bool                       g_mtpCoexist = false;
        std::atomic<int>           g_mtpPath{ -1 };
        std::atomic<std::uint32_t> g_mtpTypeForced{ 0 };
        std::uintptr_t             g_mtpStub = 0, g_mtpHook = 0;

        bool ReadRaw(const void* a_at, void* a_out, std::size_t a_n) {
            __try {
                std::memcpy(a_out, a_at, a_n);
                return true;
            } __except (EXCEPTION_EXECUTE_HANDLER) {
                return false;
            }
        }
        bool Readable(std::uintptr_t a_at, std::size_t a_n) {
            MEMORY_BASIC_INFORMATION m{};
            if (!VirtualQuery(reinterpret_cast<const void*>(a_at), &m, sizeof(m))) return false;
            constexpr DWORD kRead = PAGE_READONLY | PAGE_READWRITE | PAGE_WRITECOPY | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;
            return m.State == MEM_COMMIT && (m.Protect & kRead) != 0 && (m.Protect & PAGE_GUARD) == 0 &&
                   a_at + a_n <= reinterpret_cast<std::uintptr_t>(m.BaseAddress) + m.RegionSize;
        }

        bool WorkerRouterCall(std::string& a_why) {
            constexpr std::uintptr_t at = Off::WorkerMain + 0x61;
            std::int32_t rel;
            std::memcpy(&rel, P<const std::uint8_t>(at) + 1, 4);
            const std::uintptr_t tOff = at + 5 + static_cast<std::intptr_t>(rel);
            if (tOff == Off::RouterCtor) {
                g_mtpPath.store(0, std::memory_order_relaxed);
                return true;
            }
            if (!g_mtpCoexist) return RelTarget(at, 1, 5, Off::RouterCtor, "worker: call router ctor", a_why);
            const std::uintptr_t t  = Base() + tOff;
            HMODULE              hm = nullptr;
            const bool inModule = GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                                     reinterpret_cast<LPCWSTR>(t), &hm) && hm;
            std::uint8_t stub[16]{};
            const bool   readable = !inModule && Readable(t, sizeof(stub)) && ReadRaw(reinterpret_cast<const void*>(t), stub, sizeof(stub));
            std::uintptr_t target = 0;
            if (readable) std::memcpy(&target, stub + 8, sizeof(target));
            const std::string owner = readable ? Lower(OwnerOf(reinterpret_cast<const void*>(target))) : std::string();
            std::string       sub;
            const bool headOk = BytesAt(Off::RouterCtor, { 0x40, 0x53, 0x48, 0x83, 0xEC, 0x20, 0xBA, 0x00, 0x40, 0x00, 0x00, 0x48, 0x8B, 0xD9, 0xE8 },
                                        "router ctor head", sub);
            const bool gameOk = BytesAt(0xE4DC30, { 0x49, 0x8D, 0x8E, 0xC0, 0x01, 0x00, 0x00, 0xE8 }, "game thread object: lea rcx,[r14+1C0h]; call router ctor",
                                        sub) &&
                                RelTarget(0xE4DC37, 1, 5, Off::RouterCtor, "game thread object -> router ctor", sub);
            const int v = MtpProbe::RouterCallVerdict(false, true, inModule, readable ? stub : nullptr, owner.c_str(), headOk, gameOk);
            if (v == MtpProbe::kRcMtp) {
                g_mtpStub = t;
                g_mtpHook = target;
                g_mtpPath.store(1, std::memory_order_relaxed);
                return true;
            }
            if (a_why.empty())
                a_why = fmt::format("worker: call router ctor at module+0x{:X} leads to 0x{:X} - not Multithreaded Physics NG's hook as read ({}){}", at, t,
                                    MtpProbe::RcText(v), sub.empty() ? std::string() : " - " + sub);
            return false;
        }
        bool VerifyImage(std::string& a_why) {
            bool ok = true;
            ok &= BytesAt(Off::WorkerMain + 0x61, { 0xE8 }, "worker: call router ctor", a_why);
            ok &= WorkerRouterCall(a_why);
            ok &= BytesAt(Off::WorkerMain + 0x83, { 0x41, 0xFF, 0x52, 0x18 }, "worker: call [memsys vtbl+0x18] (threadInit)", a_why);
            ok &= BytesAt(Off::WorkerMain + 0x8C, { 0xE8 }, "worker: call initThread", a_why);
            ok &= RelTarget(Off::WorkerMain + 0x8C, 1, 5, Off::InitThread, "worker: call initThread", a_why);
            ok &= BytesAt(Off::InitThread, { 0x48, 0x83, 0xEC, 0x28, 0xE8 }, "initThread head", a_why);
            ok &= RelTarget(Off::InitThread + 4, 1, 5, Off::ReplaceInstance, "initThread: call replaceInstance", a_why);
            ok &= RelTarget(Off::InitThread + 9, 1, 5, Off::MonitorInit, "initThread: call hkMonitorStream::init", a_why);
            ok &= BytesAt(Off::GameCinfoCtor, { 0x40, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x8B, 0xD9, 0xE8 }, "bhkWorldCinfo ctor head", a_why);
            ok &= RelTarget(Off::GameCinfoCtor + 9, 1, 5, Off::HkCinfoCtor, "bhkWorldCinfo ctor: call hkpWorldCinfo ctor", a_why);
            ok &= BytesAt(Off::SetBroadSize, { 0x0F, 0x28, 0xD1, 0xF3, 0x0F, 0x59, 0x0D }, "setBroadPhaseWorldSize head", a_why);
            ok &= BytesAt(Off::WorldCtor, { 0x48, 0x8B, 0xC4, 0x48, 0x89, 0x58, 0x08, 0x48, 0x89, 0x70, 0x10, 0x48, 0x89, 0x78, 0x20, 0x55 }, "hkpWorld ctor head", a_why);
            ok &= BytesAt(Off::RegisterAgents, { 0x40, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x8B, 0xD9, 0xE8 }, "registerAllAgents head", a_why);
            ok &= RelTarget(Off::RegisterAgents + 9, 1, 5, 0xBB2650, "registerAllAgents: its first call", a_why);
            ok &= BytesAt(Off::RegisterAgents2, { 0x40, 0x53, 0x48, 0x83, 0xEC, 0x50, 0x48, 0x8D, 0x05 }, "the game's two extra agent pairs: head", a_why);
            ok &= RelTarget(Off::RegisterAgents2 + 6, 3, 7, 0xBDA460, "the game's two extra agent pairs: first function", a_why);
            ok &= BytesAt(Off::GameThreadInit, { 0x48, 0x8D, 0x0D }, "game thread set-up: lea rcx,[the thread-start lock]", a_why);
            ok &= RelTarget(Off::GameThreadInit, 3, 7, Off::ThreadStartLock, "game thread set-up: the thread-start lock", a_why);
            ok &= BytesAt(Off::GameThreadInit + 0x4D, { 0x41, 0xFF, 0x52, 0x18 }, "game thread set-up: call [memsys vtbl+0x18] under the lock", a_why);
            ok &= RelTarget(Off::GameThreadInit + 0x58, 1, 5, Off::InitThread, "game thread set-up: call initThread under the lock", a_why);
            ok &= BytesAt(Off::WorldDtorSlot0 + 0x20, { 0x0F, 0xB7, 0x43, 0x08, 0xB9, 0xFF, 0xFF, 0x00, 0x00, 0x66, 0x3B, 0xC1, 0x75, 0x07, 0xBF, 0x30, 0x04, 0x00, 0x00 },
                          "hkpWorld deleting destructor: the size it frees", a_why);
            ok &= BytesAt(Off::WorldCtor + 0x26, { 0xC7, 0x41, 0x08, 0xFF, 0xFF, 0x01, 0x00 }, "hkpWorld ctor: writes 0xFFFF / 1 at +8", a_why);
            ok &= BytesAt(Off::RemoveReference, { 0x40, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x66, 0x83, 0x79, 0x08, 0x00 }, "removeReference head", a_why);
            if (reinterpret_cast<std::uintptr_t>(*P<void*>(Off::VtblHkpWorld)) != Base() + Off::WorldDtorSlot0) {
                if (a_why.empty()) a_why = "the hkpWorld vtable's slot 0 is not the deleting destructor read";
                ok = false;
            }
            ok &= BytesAt(0xDFA918, { 0xE8 }, "bhkWorld::AddConstraint: its call of hkpWorld::addConstraint", a_why);
            ok &= RelTarget(0xDFA918, 1, 5, 0xAB1A80, "bhkWorld::AddConstraint -> hkpWorld::addConstraint", a_why);
            ok &= RelTarget(0xAB0166, 3, 7, 0x17ABBB8, "hkpWorld ctor: the null filter's vtable", a_why);
            ok &= BytesAt(0xAB01A2, { 0x44, 0x89, 0x73, 0x38 }, "hkpWorld ctor: the null filter's type at +0x38", a_why);
            ok &= RelTarget(0xAB0176, 3, 7, 0x17ABBE0, "hkpWorld ctor: the null filter's pair vtable", a_why);
            ok &= RelTarget(0xAB0181, 3, 7, 0x17ABBF8, "hkpWorld ctor: the null filter's shape-collection vtable", a_why);
            ok &= RelTarget(0xAB018C, 3, 7, 0x17ABC20, "hkpWorld ctor: the null filter's ray-shape vtable", a_why);
            ok &= RelTarget(0xAB0197, 3, 7, 0x17ABC38, "hkpWorld ctor: the null filter's ray-collidable vtable", a_why);
            ok &= BytesAt(0xAB1A80, { 0x48, 0x89, 0x5C, 0x24, 0x18, 0x57 }, "hkpWorld::addConstraint head (no detour)", a_why);
            ok &= BytesAt(Off::SimStep, { 0x40, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x83, 0x79, 0x38, 0x01 }, "hkpSimulation::stepDeltaTime head", a_why);
            return ok;
        }

        enum class MemSys { kNone, kGame, kEngineFixes, kUnknown };
        MemSys ClassifyMemSys(std::string& a_desc) {
            void* sys = *P<void*>(Off::MemSystemPtr);
            if (!sys) { a_desc = "null"; return MemSys::kNone; }
            void** vt = *static_cast<void***>(sys);
            std::uintptr_t off = 0;
            a_desc = fmt::format("{}+0x{:X}", OwnerOf(vt, &off), off);
            if (reinterpret_cast<std::uintptr_t>(vt) == Base() + Off::MemSystemVtbl) return MemSys::kGame;
            return Lower(OwnerOf(vt)) == "enginefixes.dll" ? MemSys::kEngineFixes : MemSys::kUnknown;
        }

        std::atomic<std::uint64_t> g_filterCalls{ 0 };

        std::uint8_t* CollidablePair(void*, std::uint8_t* a_ret, const void* a_collA, const void* a_collB) {
            const auto wa = *reinterpret_cast<const std::uint32_t*>(static_cast<const char*>(a_collA) + 0x2C);
            const auto wb = *reinterpret_cast<const std::uint32_t*>(static_cast<const char*>(a_collB) + 0x2C);
            g_filterCalls.fetch_add(1, std::memory_order_relaxed);
            *a_ret = Softbody::PrivatePairCollides(wa, wb) ? 1 : 0;
            return a_ret;
        }

        std::atomic<bool (*)(std::uint32_t, std::uint32_t)> g_rigRule{ nullptr };
        std::uint8_t* CollidablePairRig(void*, std::uint8_t* a_ret, const void* a_collA, const void* a_collB) {
            const auto wa = *reinterpret_cast<const std::uint32_t*>(static_cast<const char*>(a_collA) + 0x2C);
            const auto wb = *reinterpret_cast<const std::uint32_t*>(static_cast<const char*>(a_collB) + 0x2C);
            const auto rule = g_rigRule.load(std::memory_order_acquire);
            *a_ret = (rule && rule(wa, wb)) ? 1 : 0;
            return a_ret;
        }

        std::atomic<bool (*)(std::uint32_t, std::uint32_t)> g_trialRule{ nullptr };
        std::uint8_t* CollidablePairTrial(void*, std::uint8_t* a_ret, const void* a_collA, const void* a_collB) {
            const auto wa = *reinterpret_cast<const std::uint32_t*>(static_cast<const char*>(a_collA) + 0x2C);
            const auto wb = *reinterpret_cast<const std::uint32_t*>(static_cast<const char*>(a_collB) + 0x2C);
            const auto rule = g_trialRule.load(std::memory_order_acquire);
            *a_ret = (rule && rule(wa, wb)) ? 1 : 0;
            return a_ret;
        }

        void* MakeFilter(std::string& a_why, Kind a_kind = Kind::kBreast) {
            static void* s_filters[3] = { nullptr, nullptr, nullptr };
            void*& s_filter = s_filters[static_cast<int>(a_kind)];
            if (s_filter) return s_filter;
            struct V { std::uintptr_t rva; int slots; std::size_t sub; };
            const V vts[5] = { { 0x17ABBB8, 4, 0x00 }, { 0x17ABBE0, 2, 0x10 }, { 0x17ABBF8, 4, 0x18 }, { 0x17ABC20, 2, 0x20 }, { 0x17ABC38, 2, 0x28 } };
            auto* obj = static_cast<std::uint8_t*>(_aligned_malloc(0x50, 16));
            if (!obj) { a_why = "no memory for the filter"; return nullptr; }
            std::memset(obj, 0, 0x50);
            for (const auto& v : vts) {
                auto** tbl = static_cast<void**>(std::malloc(sizeof(void*) * static_cast<std::size_t>(v.slots + 1)));
                if (!tbl) { a_why = "no memory for the filter's tables"; return nullptr; }
                tbl[0] = *reinterpret_cast<void**>(Base() + v.rva - 8);
                for (int k = 0; k < v.slots; ++k) tbl[1 + k] = *reinterpret_cast<void**>(Base() + v.rva + 8 * static_cast<std::uintptr_t>(k));
                *reinterpret_cast<void***>(obj + v.sub) = tbl + 1;
            }
            void** cc = *reinterpret_cast<void***>(obj + 0x10);
            if (reinterpret_cast<std::uintptr_t>(cc[1]) != Base() + 0xA9A770) {
                a_why = "the null filter's pair slot is not 0xA9A770 ('yes')";
                return nullptr;
            }
            cc[1] = a_kind == Kind::kRig ? reinterpret_cast<void*>(&CollidablePairRig)
                  : a_kind == Kind::kTrial ? reinterpret_cast<void*>(&CollidablePairTrial) : reinterpret_cast<void*>(&CollidablePair);
            *reinterpret_cast<std::uint16_t*>(obj + 8)   = 0;
            *reinterpret_cast<std::int16_t*>(obj + 0xA)  = 1;
            *reinterpret_cast<std::uint32_t*>(obj + 0x38) = 4;
            s_filter = obj;
            return obj;
        }

        std::vector<int> HintLps(std::string& a_desc) {
            DWORD len = 0;
            GetLogicalProcessorInformationEx(RelationAll, nullptr, &len);
            if (!len) { a_desc = "no CPU topology"; return {}; }
            std::vector<std::uint8_t> buf(len);
            if (!GetLogicalProcessorInformationEx(RelationAll, reinterpret_cast<PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX>(buf.data()), &len)) {
                a_desc = "no CPU topology";
                return {};
            }
            std::vector<std::uint64_t> cores;
            std::vector<std::pair<std::uint64_t, std::uint32_t>> l3;
            for (DWORD off = 0; off + 8 <= len;) {
                auto* e = reinterpret_cast<PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX>(buf.data() + off);
                if (!e->Size || off + e->Size > len) break;
                if (e->Relationship == RelationProcessorCore && e->Processor.GroupCount >= 1 && e->Processor.GroupMask[0].Group == 0)
                    cores.push_back(e->Processor.GroupMask[0].Mask);
                else if (e->Relationship == RelationCache && e->Cache.Level == 3 && e->Cache.GroupMask.Group == 0)
                    l3.emplace_back(e->Cache.GroupMask.Mask, e->Cache.CacheSize);
                off += e->Size;
            }
            std::size_t big = 0;
            for (std::size_t i = 1; i < l3.size(); ++i)
                if (l3[i].second > l3[big].second) big = i;
            std::vector<int> bigCores, otherCores;
            for (auto m : cores) {
                if (!m) continue;
                const int first = std::countr_zero(m);
                bool inBig = l3.empty();
                if (!l3.empty()) inBig = (l3[big].first >> first) & 1;
                (inBig ? bigCores : otherCores).push_back(first);
            }
            std::sort(bigCores.begin(), bigCores.end());
            std::sort(otherCores.begin(), otherCores.end());
            const bool other = !otherCores.empty();
            const auto& v = other ? otherCores : bigCores;
            std::string lps;
            for (int x : v) lps += (lps.empty() ? "" : ",") + std::to_string(x);
            a_desc = fmt::format("{} (LP {})", other ? "one per physical core of the OTHER L3 (not the biggest)" : "one per physical core (one L3 size)",
                                 lps.empty() ? std::string("none") : lps);
            return v;
        }

        DWORD_PTR OtherL3Mask(std::string& a_why) {
            DWORD len = 0;
            GetLogicalProcessorInformationEx(RelationCache, nullptr, &len);
            if (!len) { a_why = "no CPU topology"; return 0; }
            std::vector<std::uint8_t> buf(len);
            if (!GetLogicalProcessorInformationEx(RelationCache, reinterpret_cast<PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX>(buf.data()), &len)) {
                a_why = "no CPU topology";
                return 0;
            }
            std::vector<std::pair<std::uint64_t, std::uint32_t>> l3;
            bool otherGroup = false;
            for (DWORD off = 0; off + 8 <= len;) {
                auto* e = reinterpret_cast<PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX>(buf.data() + off);
                if (!e->Size || off + e->Size > len) break;
                if (e->Relationship == RelationCache && e->Cache.Level == 3) {
                    if (e->Cache.GroupMask.Group == 0) l3.emplace_back(e->Cache.GroupMask.Mask, e->Cache.CacheSize);
                    else otherGroup = true;
                }
                off += e->Size;
            }
            if (otherGroup) { a_why = "the CPU has an L3 in another processor group"; return 0; }
            if (l3.size() < 2) { a_why = "the CPU has ONE L3 (one core group)"; return 0; }
            std::size_t big = 0;
            for (std::size_t i = 1; i < l3.size(); ++i)
                if (l3[i].second > l3[big].second) big = i;
            bool sameSize = true;
            for (const auto& c : l3) sameSize = sameSize && c.second == l3[big].second;
            if (sameSize) { a_why = "every L3 of the CPU is the same size (no V-Cache group to leave)"; return 0; }
            std::uint64_t m = 0;
            for (std::size_t i = 0; i < l3.size(); ++i)
                if (i != big) m |= l3[i].first;
            DWORD_PTR proc = 0, sys = 0;
            if (!GetProcessAffinityMask(GetCurrentProcess(), &proc, &sys)) { a_why = "the process's own mask cannot be read"; return 0; }
            m &= static_cast<std::uint64_t>(proc);
            if (!m) { a_why = "none of the other L3's processors is in the process's mask"; return 0; }
            return static_cast<DWORD_PTR>(m);
        }

        struct OvWin {
            std::uint64_t n{ 0 }, late{ 0 };
            double        byUs{ 0.0 }, byUsMax{ 0.0 };
            double        lateUs{ 0.0 }, lateUsMax{ 0.0 };
            std::uint64_t lateSubs{ 0 };
            int           lateSubsMax{ 0 };
            int           lateWorker{ -1 };
            std::uint64_t lateOtherWorker{ 0 };
            int           lateAheadMax{ 0 };
            double        waitUs{ 0.0 }, waitUsMax{ 0.0 };
        };
        struct Rec {
            void*             world{ nullptr };
            void*             sim{ nullptr };
            float             dt{ 0.f };
            int               steps{ 0 };
            bool              scheduled{ false };

            std::atomic<bool> faulted{ false };
            std::atomic<bool> timedOut{ false };
            std::atomic<std::uint32_t> refused{ 0 };
            bool              faultLogged{ false };
            double            us{ 0.0 };
            Kind              kind{ Kind::kBreast };

            bool              ovStarted{ false };
            std::atomic<std::int64_t> ovEndNs{ 0 };

            std::uint32_t     ownerId{ 0 };
            int               ovWorker{ -1 };
            int               ovAhead{ 0 };
            OvWin             ovWin;

            double            usAvg{ 0.0 };
            int               dealWorker{ -1 };
            int               dealRank{ 0 };
            bool              dealNoCost{ false };

            void            (*preFn)(void*){ nullptr };
            void*             preCtx{ nullptr };

            void            (*postFn)(void*, int, int){ nullptr };
            void*             postCtx{ nullptr };

            int               noteWorker{ -1 };
            int               noteAhead{ 0 };
            std::uint64_t     noteStart{ 0 };
        };
        struct Worker {
            HANDLE            thread{ nullptr }, go{ nullptr }, done{ nullptr };
            std::atomic<int>  state{ 0 };
            int               idx{ 0 }, lp{ -1 };
            std::string       initWhy;
            std::vector<Rec*> todo;
            bool              busy{ false };
            bool              dead{ false };
            bool              failLogged{ false };

            std::array<std::atomic<std::uint32_t>, 64> lpHits{};
            std::atomic<std::uint32_t> lpOther{ 0 };

            struct WkNow { std::uint32_t owner; double us; };

            DWORD_PTR          affPrev{ 0 };

            bool               trial{ false };
            ULONGLONG          trialSince{ 0 };
            std::uint64_t      wkFrames{ 0 };
            std::uint64_t      wkLenSum{ 0 };
            int                wkLenMax{ 0 };
            double             wkCostSum{ 0.0 }, wkCostMax{ 0.0 };
            std::vector<WkNow> wkNow;
        };
        std::vector<std::unique_ptr<Rec>>    g_recs;
        std::vector<std::unique_ptr<Worker>> g_workers;
        std::vector<int> g_lps;
        std::string      g_lpDesc;
        void*            g_filter = nullptr;
        std::uint64_t    g_faults = 0;
        int              g_abandoned = 0;
        std::uint64_t    g_joinEpoch = 0;
        bool             g_ccdOn   = false;
        DWORD_PTR        g_ccdMask = 0;
        bool             g_noteOn    = false;
        std::uint64_t    g_noteStart = 0;
        constexpr DWORD  kJoinTimeoutMs = 5000;

        std::atomic<bool>         g_ovOn{ false };
        std::atomic<std::int64_t> g_ovGameStepNs{ 0 };
        bool                      g_ovWasOn = false;
        bool                      g_ovArmed = false;
        std::int64_t              g_ovStartNs = 0;
        struct OvKind {
            std::uint64_t n{ 0 }, late{ 0 }, subs{ 0 };
            double        lateUs{ 0.0 }, lateUsMax{ 0.0 }, okUs{ 0.0 }, okUsMax{ 0.0 }, byUs{ 0.0 }, byUsMax{ 0.0 };
        };
        OvKind        g_ovKind[2];

        struct OvGone {
            std::uint64_t worlds{ 0 };
            OvWin         w;
            std::string   owners;
        };
        OvGone        g_ovGone[2];
        std::uint64_t g_ovFrames = 0, g_ovNoStep = 0;
        std::uint64_t g_wkFrames = 0;
        double        g_ovGapUs = 0.0, g_ovGapMinUs = 0.0;
        std::chrono::steady_clock::time_point g_ovLast{};
        bool          g_ovSaidNone = false;

        bool          g_dealByCost = false;
        std::uint64_t g_dealSig    = 0;
        std::uint64_t g_dealsWin   = 0;

        std::int64_t NowNs() {
            return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
        }
        void OvClear() {
            g_ovKind[0] = g_ovKind[1] = OvKind{};
            g_ovFrames = g_ovNoStep = 0;
            g_ovGapUs = g_ovGapMinUs = 0.0;

            for (auto& r : g_recs) r->ovWin = OvWin{};
            g_ovGone[0] = g_ovGone[1] = OvGone{};

            for (auto& w : g_workers) {
                w->wkFrames = w->wkLenSum = 0;
                w->wkLenMax  = 0;
                w->wkCostSum = w->wkCostMax = 0.0;
            }
            g_wkFrames = 0;
            g_dealsWin = 0;
        }

        std::string OvOwner(std::uint32_t a_formId) {
            return a_formId ? fmt::format("{:08X}", a_formId) : std::string("owner not set");
        }

        void OvCarryGone(const Rec& a_r) {
            const OvWin& w = a_r.ovWin;
            if (!w.late) return;
            OvGone& g = g_ovGone[a_r.kind == Kind::kRig ? 1 : 0];
            ++g.worlds;
            g.w.n            += w.n;
            g.w.late         += w.late;
            g.w.byUs         += w.byUs;
            g.w.byUsMax       = (std::max)(g.w.byUsMax, w.byUsMax);
            g.w.lateUs       += w.lateUs;
            g.w.lateUsMax     = (std::max)(g.w.lateUsMax, w.lateUsMax);
            g.w.lateSubs     += w.lateSubs;
            g.w.lateSubsMax   = (std::max)(g.w.lateSubsMax, w.lateSubsMax);
            g.w.lateAheadMax  = (std::max)(g.w.lateAheadMax, w.lateAheadMax);
            g.w.waitUs       += w.waitUs;
            g.w.waitUsMax     = (std::max)(g.w.waitUsMax, w.waitUsMax);
            g.owners         += (g.owners.empty() ? "" : ", ") + OvOwner(a_r.ownerId);
        }

        void OvCount() {
            g_ovArmed = false;
            const std::int64_t began = g_ovGameStepNs.load(std::memory_order_relaxed);
            ++g_ovFrames;
            if (began == 0) ++g_ovNoStep;
            else {
                const double gapUs = static_cast<double>(began - g_ovStartNs) / 1000.0;
                g_ovGapMinUs = (g_ovFrames - g_ovNoStep) == 1 ? gapUs : (std::min)(g_ovGapMinUs, gapUs);
                g_ovGapUs += gapUs;
            }
            for (auto& r : g_recs) {
                if (!r->ovStarted) continue;
                r->ovStarted = false;
                if (r->faulted.load(std::memory_order_acquire)) continue;
                const std::int64_t end = r->ovEndNs.load(std::memory_order_relaxed);
                if (end == 0) continue;
                OvKind&      k  = g_ovKind[r->kind == Kind::kRig ? 1 : 0];
                const double us = r->us;
                OvWin&       w  = r->ovWin;
                ++k.n;
                ++w.n;
                k.subs += static_cast<std::uint64_t>((std::max)(1, r->steps));
                if (began != 0 && end > began) {
                    const double byUs = static_cast<double>(end - began) / 1000.0;
                    ++k.late;
                    k.lateUs += us;
                    k.lateUsMax = (std::max)(k.lateUsMax, us);
                    k.byUs += byUs;
                    k.byUsMax = (std::max)(k.byUsMax, byUs);

                    const int subs = (std::max)(1, r->steps);
                    ++w.late;
                    w.byUs += byUs;
                    w.byUsMax = (std::max)(w.byUsMax, byUs);
                    w.lateUs += us;
                    w.lateUsMax = (std::max)(w.lateUsMax, us);
                    w.lateSubs += static_cast<std::uint64_t>(subs);
                    w.lateSubsMax = (std::max)(w.lateSubsMax, subs);
                    if (w.late == 1) w.lateWorker = r->ovWorker;
                    else if (r->ovWorker != w.lateWorker) ++w.lateOtherWorker;
                    w.lateAheadMax = (std::max)(w.lateAheadMax, r->ovAhead);

                    const double waitUs = (std::max)(0.0, static_cast<double>(end - g_ovStartNs) / 1000.0 - us);
                    w.waitUs += waitUs;
                    w.waitUsMax = (std::max)(w.waitUsMax, waitUs);
                } else {
                    k.okUs += us;
                    k.okUsMax = (std::max)(k.okUsMax, us);
                }
            }
        }

        bool          g_leanFind  = false;
        std::uint64_t g_recsEpoch = 0;
        struct RecMemo { void* world{ nullptr }; Rec* rec{ nullptr }; std::uint64_t epoch{ 0 }; };
        RecMemo       g_recMemo;
        Rec* Find(void* a_world) {
            if (g_leanFind) {
                const RecMemo& m = g_recMemo;
                if (m.rec && m.world == a_world && m.epoch == g_recsEpoch && m.rec->world == a_world) return m.rec;
                for (auto& r : g_recs)
                    if (r->world == a_world) {
                        g_recMemo = RecMemo{ a_world, r.get(), g_recsEpoch };
                        return r.get();
                    }
                return nullptr;
            }
            for (auto& r : g_recs)
                if (r->world == a_world) return r.get();
            return nullptr;
        }

        bool ThreadMemInit(std::string& a_why, volatile bool* a_lockHeld) {
            std::string desc;
            if (ClassifyMemSys(desc) != MemSys::kEngineFixes) { a_why = "not Engine Fixes' memory system (" + desc + ")"; return false; }
            void* router = _aligned_malloc(0x100, 16);
            if (!router) { a_why = "no memory for the router"; return false; }
            std::memset(router, 0, 0x100);
            Fn<void (*)(void*)>(Off::RouterCtor)(router);
            Field<void*>(router, 0x70) = nullptr;
            void*  sys = *P<void*>(Off::MemSystemPtr);
            void** vt  = *static_cast<void***>(sys);
            auto* startLock = P<RE::BSSpinLock>(Off::ThreadStartLock);
            startLock->Lock();
            *a_lockHeld = true;
            reinterpret_cast<void (*)(void*, void*, const char*, int)>(vt[3])(sys, router, "PPB_T3", 3);
            Fn<int (*)(void*)>(Off::InitThread)(router);
            *a_lockHeld = false;
            startLock->Unlock();
            void* tls    = TlsGetValue(*P<DWORD>(Off::TlsRouterIndex));
            void* heap   = Field<void*>(router, Off::RouterHeap);
            void* temp   = Field<void*>(router, Off::RouterTemp);
            void* solver = Field<void*>(router, Off::RouterSolver);
            if (tls != router || !heap || heap != temp || heap != solver || Lower(OwnerOf(*static_cast<void**>(solver))) != "enginefixes.dll") {
                a_why = fmt::format("this thread's Havok memory is not Engine Fixes' single allocator (TLS router {} ours {}, heap {} temp {} solver {})",
                                    tls, router, heap, temp, solver);
                return false;
            }
            void** svt = *static_cast<void***>(solver);
            void*  p   = reinterpret_cast<void* (*)(void*, int)>(svt[1])(solver, 256);
            if (!p || (reinterpret_cast<std::uintptr_t>(p) & 0xF) != 0) { a_why = "the allocator's self-test block was not usable"; return false; }
            std::memset(p, 0xA5, 256);
            reinterpret_cast<void (*)(void*, void*, int)>(svt[2])(solver, p, 256);
            _mm_setcsr(_mm_getcsr() | 0x8000);
            return true;
        }

        int FaultFilter(EXCEPTION_POINTERS* a_ep, const char* a_during, int a_worker, const void* a_world, volatile bool* a_lockHeld) {
            if (a_lockHeld && *a_lockHeld) {
                *a_lockHeld = false;
                P<RE::BSSpinLock>(Off::ThreadStartLock)->Unlock();
            }
            const auto addr = reinterpret_cast<std::uintptr_t>(a_ep->ExceptionRecord->ExceptionAddress);
            PcwCheck::NoteFault(static_cast<std::uint32_t>(a_ep->ExceptionRecord->ExceptionCode), addr, Base(), a_during);
            logger::critical("HSB PRIVATE WORLD FAULT on PPB worker {} (thread {}) during {} (world {}): exception 0x{:08X} at 0x{:X} (module+0x{:X} if "
                             "inside SkyrimVR.exe). The game will now crash normally (T1's policy - a swallowed Havok fault could leave a lock held = a "
                             "silent freeze).", a_worker, GetCurrentThreadId(), a_during, a_world,
                             static_cast<std::uint32_t>(a_ep->ExceptionRecord->ExceptionCode), addr, addr - Base());
            spdlog::default_logger()->flush();
            return EXCEPTION_CONTINUE_SEARCH;
        }

        bool StepSeh(void* a_sim, float a_dt, int a_worker, const void* a_world, int* a_ret, const char* a_during) {
            __try {
                void** vt = *static_cast<void***>(a_sim);
                *a_ret = reinterpret_cast<int (*)(void*, float)>(vt[3])(a_sim, a_dt);
                return true;
            } __except (FaultFilter(GetExceptionInformation(), a_during, a_worker, a_world, nullptr)) {
                return false;
            }
        }

        bool PreStepSeh(void (*a_fn)(void*), void* a_ctx, int a_worker, const void* a_world) {
            __try {
                a_fn(a_ctx);
                return true;
            } __except (FaultFilter(GetExceptionInformation(), "a pre-step (rig world)", a_worker, a_world, nullptr)) {
                return false;
            }
        }

        bool PostStepSeh(void (*a_fn)(void*, int, int), void* a_ctx, int a_steps, int a_refused, int a_worker, const void* a_world) {
            __try {
                a_fn(a_ctx, a_steps, a_refused);
                return true;
            } __except (FaultFilter(GetExceptionInformation(), "an after-step (rig world)", a_worker, a_world, nullptr)) {
                return false;
            }
        }

        bool InitBody(Worker* a_w, volatile bool* a_lockHeld) {
            std::string why;
            if (ThreadMemInit(why, a_lockHeld)) return true;
            a_w->initWhy = why;
            return false;
        }
        bool InitGuarded(Worker* a_w) {
            volatile bool lockHeld = false;
            __try {
                return InitBody(a_w, &lockHeld);
            } __except (FaultFilter(GetExceptionInformation(), "its Havok memory set-up", a_w->idx, nullptr, &lockHeld)) {
                return false;
            }
        }

        void WorkerBody(Worker& a_w) {
            if (a_w.lp >= 0) {
                PROCESSOR_NUMBER pn{};
                pn.Group  = 0;
                pn.Number = static_cast<BYTE>(a_w.lp);
                SetThreadIdealProcessorEx(GetCurrentThread(), &pn, nullptr);
            }
            if (!InitGuarded(&a_w)) {
                a_w.state.store(2, std::memory_order_release);
                return;
            }
            a_w.state.store(1, std::memory_order_release);
            for (;;) {
                WaitForSingleObject(a_w.go, INFINITE);
                for (Rec* r : a_w.todo) {
                    if (r->faulted.load(std::memory_order_relaxed)) continue;
                    const double t0 = NowUs();

                    if (r->preFn && !PreStepSeh(r->preFn, r->preCtx, a_w.idx, r->world)) {
                        r->faulted.store(true, std::memory_order_release);
                        continue;
                    }
                    const int    n  = (std::max)(1, r->steps);
                    const float  h  = r->dt / static_cast<float>(n);

                    auto* const  post     = r->postFn;
                    void* const  postCtx  = r->postCtx;
                    int          refusedN = 0;
                    for (int k = 0; k < n; ++k) {
                        int ret = 0;
                        if (!StepSeh(r->sim, h, a_w.idx, r->world, &ret,
                                     r->kind == Kind::kRig ? "a private step (rig world)" : r->kind == Kind::kTrial ? "a step of the PCW's start check" : "a private step")) {
                            r->faulted.store(true, std::memory_order_release);
                            break;
                        }
                        if (ret != 0) {
                            r->refused.fetch_add(1, std::memory_order_relaxed);
                            ++refusedN;
                        }

                        PROCESSOR_NUMBER pn{};
                        GetCurrentProcessorNumberEx(&pn);
                        const unsigned lpNow = static_cast<unsigned>(pn.Group) * 64u + pn.Number;
                        if (lpNow < 64u) a_w.lpHits[lpNow].fetch_add(1, std::memory_order_relaxed);
                        else a_w.lpOther.fetch_add(1, std::memory_order_relaxed);
                    }

                    if (post && !r->faulted.load(std::memory_order_acquire) && !PostStepSeh(post, postCtx, n, refusedN, a_w.idx, r->world))
                        r->faulted.store(true, std::memory_order_release);
                    const auto tEnd = std::chrono::steady_clock::now().time_since_epoch();
                    r->us = std::chrono::duration<double, std::micro>(tEnd).count() - t0;

                    if (g_ovOn.load(std::memory_order_relaxed))
                        r->ovEndNs.store(std::chrono::duration_cast<std::chrono::nanoseconds>(tEnd).count(), std::memory_order_relaxed);
                }
                SetEvent(a_w.done);
            }
        }
        DWORD WINAPI WorkerMain(LPVOID a_p) {
            auto* w = static_cast<Worker*>(a_p);
            WorkerBody(*w);
            return 0;
        }

        void Grow(int a_n, bool a_later) {
            a_n = std::clamp(a_n, 1, 32);

            auto usable = [] {
                int n = 0;
                for (auto& w : g_workers) n += (!w->dead && w->state.load(std::memory_order_acquire) != 2) ? 1 : 0;
                return n;
            };
            int failed = 0;
            for (auto& w : g_workers) failed += w->state.load(std::memory_order_acquire) == 2 ? 1 : 0;
            int have = usable();
            if (have < a_n && g_workers.size() >= 64) {
                static bool s_capLogged = false;
                if (!s_capLogged) {
                    s_capLogged = true;
                    logger::error("HSB PRIVATE WORLD: 64 worker threads were made this session ({} abandoned in a step, {} failed their set-up) - no more are "
                                  "started; {} of the {} wanted can step", g_abandoned, failed, have, a_n);
                }
            }
            for (; have < a_n && g_workers.size() < 64; ++have) {
                auto w  = std::make_unique<Worker>();
                w->idx  = static_cast<int>(g_workers.size());
                w->lp   = g_lps.empty() ? -1 : g_lps[static_cast<std::size_t>(w->idx) % g_lps.size()];

                DWORD err = 0;
                w->go = CreateEventW(nullptr, FALSE, FALSE, nullptr);
                if (!w->go) err = GetLastError();
                w->done = CreateEventW(nullptr, FALSE, FALSE, nullptr);
                if (!w->done && !err) err = GetLastError();
                if (w->go && w->done) {
                    w->thread = CreateThread(nullptr, 1 << 20, WorkerMain, w.get(), 0, nullptr);
                    if (!w->thread) err = GetLastError();

                    else if (g_ccdOn && g_ccdMask) w->affPrev = SetThreadAffinityMask(w->thread, g_ccdMask);
                }
                if (!w->go || !w->done || !w->thread) {
                    w->initWhy = fmt::format("could not create its {} (Windows error {})", (!w->go || !w->done) ? "event" : "thread", err);
                    w->state.store(2, std::memory_order_release);

                    w->failLogged = true;
                    logger::error("HSB PRIVATE WORLD: worker {} could NOT be started - {} ({} of at most 64 made; {} abandoned in a step, {} failed their "
                                  "set-up before it)", w->idx, w->initWhy, g_workers.size() + 1, g_abandoned, failed);
                } else if (a_later)
                    logger::warn("HSB PRIVATE WORLD: worker {} started - {} (usable before it: {} of the {} wanted; {} of at most 64 made; {} abandoned "
                                 "in a step, {} failed their set-up)", w->idx,
                                 (g_abandoned || failed) ? "it replaces a lost or failed worker" : "sbPrivThreads grew", have, a_n,
                                 g_workers.size() + 1, g_abandoned, failed);
                g_workers.push_back(std::move(w));
            }
        }
        int Pending() {
            int n = 0;
            for (auto& w : g_workers) n += w->state.load(std::memory_order_acquire) == 0 ? 1 : 0;
            return n;
        }
    }

    namespace {
        int         s_state = 0;
        std::string s_why, s_desc;
        void        AvailSettle(std::string why, int pending);
        void AvailChecks(int a_threads) {
            std::string why, desc;
            const MemSys ms = ClassifyMemSys(desc);
            if (!VerifyImage(why)) why = "the image check failed: " + why;
            else if (ms != MemSys::kEngineFixes)
                why = fmt::format("the Havok memory system is {} (vtable {}) - a private step needs Engine Fixes' (one thread-safe allocator; T1 ran only there)",
                                  ms == MemSys::kGame ? "the GAME's own class" : ms == MemSys::kNone ? "missing" : "unknown", desc);
            else if (!(g_filter = MakeFilter(why))) why = "our filter could not be made: " + why;
            s_desc = desc;
            if (!why.empty()) {
                AvailSettle(why, 0);
                return;
            }
            g_lps = HintLps(g_lpDesc);
            Grow(a_threads, false);
            s_state = 3;
        }
        void AvailSettle(std::string why, int pending) {
            const std::string& desc = s_desc;
            if (why.empty()) {

                if (!ReadyThreads() && !pending) {
                    why = "no worker thread could prepare its Havok memory";
                    for (auto& w : g_workers)
                        if (w->state.load(std::memory_order_acquire) == 2 && !w->initWhy.empty()) { why += ": " + w->initWhy; break; }
                }
            }
            s_state = why.empty() ? 1 : 2;
            s_why   = why;
            if (s_state == 1)
                logger::info("HSB PRIVATE WORLD: available - every address checked, Engine Fixes' memory system ({}), our filter {}, {} of {} worker "
                             "thread(s) ready{}, placement {}", desc, g_filter, ReadyThreads(), g_workers.size(),
                             pending ? fmt::format(" ({} still preparing their Havok memory after 3 s - asked again at the next build)", pending) : std::string(),
                             g_lpDesc);
            else
                logger::warn("HSB PRIVATE WORLD: NOT available for this session - {} -> every breast is built as sbWorld 1 (the game's world)", s_why);
            if (s_state == 1 && g_mtpPath.load(std::memory_order_relaxed) == 1)
                logger::info("HSB PRIVATE WORLD: the engine worker's router call at module+0xE966C1 is Multithreaded Physics NG's hook (stub 0x{:X} -> 0x{:X} {}) "
                             "- accepted (pcwWithMtp 1): the router constructor proven by its own first 15 bytes and the game's thread object's call "
                             "(module+0xE4DC37)", g_mtpStub, g_mtpHook, OwnerOf(reinterpret_cast<const void*>(g_mtpHook)));
        }

        void AvailSayFailed() {
            for (auto& w : g_workers)
                if (!w->failLogged && w->state.load(std::memory_order_acquire) == 2) {
                    w->failLogged = true;
                    logger::warn("HSB PRIVATE WORLD: worker {} failed: {}", w->idx, w->initWhy);
                }
        }
    }
    bool Available(int a_threads, std::string* a_why) {
        if (s_state == 0) AvailChecks(a_threads);
        else if (s_state == 1) Grow(a_threads, true);
        if (s_state == 3) {

            int        pending = 0;
            const auto t0      = std::chrono::steady_clock::now();
            for (;;) {
                pending = Pending();
                if (!pending || std::chrono::steady_clock::now() - t0 > std::chrono::seconds(3)) break;
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            AvailSettle({}, pending);
        }
        AvailSayFailed();
        if (a_why) *a_why = s_why;

        if (s_state == 1 && ReadyThreads() == 0) {
            if (a_why) {
                const int pend = Pending();
                *a_why = pend ? fmt::format("{} worker thread(s) still preparing their Havok memory - this build is refused, the next one asks again", pend)
                              : std::string("no worker thread is ready right now (a worker was lost or failed; its replacement is started at the next call)");
            }
            return false;
        }
        return s_state == 1;
    }

    bool AvailableBegin(int a_threads, std::string* a_why) {
        if (s_state == 2) s_state = 0;
        if (s_state == 0) AvailChecks(a_threads);
        else if (s_state == 1) Grow(a_threads, true);
        if (a_why) *a_why = s_why;
        return s_state != 2;
    }
    int AvailablePoll(int a_wanted, std::string* a_why) {
        if (Pending()) return 0;
        if (s_state == 3) AvailSettle({}, 0);
        AvailSayFailed();
        if (s_state == 1 && ReadyThreads() >= std::clamp(a_wanted, 1, 32)) return 1;
        if (a_why) {
            *a_why = s_why;
            for (auto& w : g_workers)
                if (a_why->empty() && w->state.load(std::memory_order_acquire) == 2) *a_why = fmt::format("worker {}: {}", w->idx, w->initWhy);
            if (a_why->empty()) *a_why = fmt::format("{} of {} worker threads can step", ReadyThreads(), a_wanted);
        }
        return -1;
    }
    int MemSystem(std::string* a_desc) {
        std::string  desc;
        const MemSys m = ClassifyMemSys(desc);
        if (a_desc) *a_desc = desc;
        return m == MemSys::kNone ? 0 : m == MemSys::kGame ? 1 : m == MemSys::kEngineFixes ? 2 : 3;
    }

    void SetRigPairRule(bool (*a_rule)(std::uint32_t, std::uint32_t)) { g_rigRule.store(a_rule, std::memory_order_release); }
    void SetTrialPairRule(bool (*a_rule)(std::uint32_t, std::uint32_t)) { g_trialRule.store(a_rule, std::memory_order_release); }

    bool ImageCheck(std::string* a_why) {
        std::string why;
        const bool  ok = VerifyImage(why);
        if (a_why) *a_why = why;
        return ok;
    }

    namespace {
        std::atomic<std::uint32_t> g_simTypeRefusals{ 0 };
        std::atomic<int>           g_simTypeLast{ -1 };
    }
    std::uint32_t SimTypeRefusals(int* a_lastType) {
        if (a_lastType) *a_lastType = g_simTypeLast.load(std::memory_order_relaxed);
        return g_simTypeRefusals.load(std::memory_order_relaxed);
    }

    bool SimTypeReads(int* a_type) {
        const int read  = *P<const std::uint8_t>(0x1EC829C);
        const int build = MtpProbe::SimTypeToBuild(read, g_mtpCoexist, g_mtpPath.load(std::memory_order_relaxed));
        if (a_type) *a_type = read;
        if (build == 1 || build == 2) return true;
        g_simTypeLast.store(read, std::memory_order_relaxed);
        g_simTypeRefusals.fetch_add(1, std::memory_order_relaxed);
        return false;
    }

    void SetMtpCoexist(bool a_on) { g_mtpCoexist = a_on; }
    int  MtpPath(std::uintptr_t* a_stub, std::uintptr_t* a_hook, std::uint32_t* a_forced) {
        if (a_stub) *a_stub = g_mtpStub;
        if (a_hook) *a_hook = g_mtpHook;
        if (a_forced) *a_forced = g_mtpTypeForced.load(std::memory_order_relaxed);
        return g_mtpPath.load(std::memory_order_relaxed);
    }

    void* Create(std::string* a_why, Kind a_kind, double* a_ctorUs) {
        auto fail = [&](std::string a_s) -> void* { if (a_why) *a_why = std::move(a_s); return nullptr; };
        if (!g_filter) return fail("not available");

        void* filterObj = g_filter;
        if (a_kind == Kind::kRig) {
            std::string fwhy;
            filterObj = MakeFilter(fwhy, Kind::kRig);
            if (!filterObj) return fail("the rig filter could not be made: " + fwhy);
        } else if (a_kind == Kind::kTrial) {
            std::string fwhy;
            filterObj = MakeFilter(fwhy, Kind::kTrial);
            if (!filterObj) return fail("the start check's filter could not be made: " + fwhy);
        }
        void* cinfo = _aligned_malloc(0x200, 16);
        if (!cinfo) return fail("no memory for the settings object");
        std::memset(cinfo, 0, 0x200);
        Fn<void* (*)(void*)>(Off::GameCinfoCtor)(cinfo);
        if (*static_cast<std::uintptr_t*>(cinfo) != Base() + Off::GameCinfoVtbl) return fail("the settings object's vtable is not the one read");
        Field<void*>(cinfo, 0x58) = filterObj;
        int simType = Field<std::uint8_t>(cinfo, Off::CinfoSimType);

        if (const int build = MtpProbe::SimTypeToBuild(simType, g_mtpCoexist, g_mtpPath.load(std::memory_order_relaxed)); build != simType) {
            Field<std::uint8_t>(cinfo, Off::CinfoSimType) = static_cast<std::uint8_t>(build);
            g_mtpTypeForced.fetch_add(1, std::memory_order_relaxed);
            simType = build;
        }
        if (simType != 1 && simType != 2) {
            g_simTypeLast.store(simType, std::memory_order_relaxed);
            g_simTypeRefusals.fetch_add(1, std::memory_order_relaxed);
            return fail(fmt::format("the game's simulation type reads {} (1 or 2 expected)", simType));
        }
        Fn<void (*)(void*, float)>(Off::SetBroadSize)(cinfo, kBroadPhaseM);

        void* router = TlsGetValue(*P<DWORD>(Off::TlsRouterIndex));
        void* heap   = router ? Field<void*>(router, Off::RouterHeap) : nullptr;
        if (!heap) return fail("this thread has no Havok heap");
        void** hvt = *static_cast<void***>(heap);
        void*  mem = reinterpret_cast<void* (*)(void*, int)>(hvt[1])(heap, static_cast<int>(Off::WorldSize));
        if (!mem) return fail("the Havok heap returned no memory");
        std::memset(mem, 0, Off::WorldSize);
        Field<std::uint16_t>(mem, 8) = static_cast<std::uint16_t>(Off::WorldSize);
        const double t0 = NowUs();
        void* w = Fn<void* (*)(void*, void*, int)>(Off::WorldCtor)(mem, cinfo, 20100200);
        const double ctorUs = NowUs() - t0;
        if (a_ctorUs) *a_ctorUs = ctorUs;

        Field<void*>(mem, Off::WorldBhkBack) = nullptr;
        if (w != mem || *static_cast<std::uintptr_t*>(mem) != Base() + Off::VtblHkpWorld ||
            reinterpret_cast<std::uintptr_t>((*static_cast<void***>(mem))[0]) != Base() + Off::WorldDtorSlot0)
            return fail("the constructed object is not an hkpWorld as read (left alone)");
        void* filter = Field<void*>(mem, Off::WorldFilter);
        const std::uintptr_t fvt = filter ? *static_cast<std::uintptr_t*>(filter) - Base() : 0;
        if (filter != filterObj || (fvt >= Off::VtblGameFilterLo && fvt <= Off::VtblGameFilterHi))
            return fail(fmt::format("the world took filter {} instead of ours {} (left alone)", filter, filterObj));
        void* disp = Field<void*>(mem, Off::WorldDispatcher);
        if (!disp) return fail("the world has no collision dispatcher (left alone)");
        Fn<void (*)(void*)>(Off::RegisterAgents)(disp);
        Fn<void (*)(void*)>(Off::RegisterAgents2)(disp);
        void* sim = Field<void*>(mem, Off::WorldSim);
        if (!sim || reinterpret_cast<std::uintptr_t>((*static_cast<void***>(sim))[3]) != Base() + Off::SimStep)
            return fail("the simulation object's step is not the one read (left alone)");
        if (Field<void*>(mem, Off::WorldWatchdog) || Field<void*>(mem, Off::WorldKdTree) || Field<std::uint8_t>(mem, Off::WorldHybridBp))
            return fail("the world has a memory watchdog / kd-tree / hybrid broad phase (left alone)");
        _aligned_free(cinfo);
        auto r   = std::make_unique<Rec>();
        r->world = mem;
        r->sim   = sim;
        r->kind  = a_kind;
        g_recs.push_back(std::move(r));
        ++g_recsEpoch;
        static bool s_logged = false;
        if (!s_logged && a_kind != Kind::kTrial) {
            s_logged = true;
            logger::info("HSB PRIVATE WORLD: the first world {} - constructor {:.0f} us, simulation type {}, broad phase {:.0f} m around its own origin, "
                         "solver iterations {} (as built), our filter{}", mem, ctorUs, simType, kBroadPhaseM, Field<std::int32_t>(mem, Off::WorldSolverIters),
                         a_kind == Kind::kRig ? " (a RIG world: the rig filter)" : "");
            if (g_mtpTypeForced.load(std::memory_order_relaxed))
                logger::info("HSB PRIVATE WORLD: the game's world settings read simulation type 3 (Multithreaded Physics NG's multithreaded type) - PPB's private "
                             "worlds are built as type 2, as without it (pcwWithMtp 1; that mod's router redirect accepted by the image check)");
        }
        return mem;
    }

    void SetOwner(void* a_world, std::uint32_t a_formId) {
        if (Rec* r = Find(a_world)) r->ownerId = a_formId;
    }

    void Destroy(void* a_world) {
        Rec* r = Find(a_world);
        if (!r) return;
        if (r->faulted.load(std::memory_order_acquire)) return;
        const auto refs = Field<std::uint16_t>(a_world, 0xA);
        if (refs != 1) {
            logger::error("HSB PRIVATE WORLD {}: {} references (1 expected) - left alone, not destroyed", a_world, refs);
        } else {
            Field<std::uint16_t>(a_world, 8) = static_cast<std::uint16_t>(Off::WorldSize);
            Fn<void (*)(void*)>(Off::RemoveReference)(a_world);
        }

        OvCarryGone(*r);
        std::erase_if(g_recs, [&](const std::unique_ptr<Rec>& x) { return x.get() == r; });
        ++g_recsEpoch;
    }

    void Schedule(void* a_world, float a_dt, int a_steps) {
        Rec* r = Find(a_world);
        if (!r || r->faulted.load(std::memory_order_relaxed) || !(a_dt > 0.f)) return;
        r->dt        = a_dt;
        r->steps     = (std::max)(1, a_steps);
        r->scheduled = true;
    }

    bool Scheduled(void* a_world) {
        Rec* r = Find(a_world);
        return r && r->scheduled && !r->faulted.load(std::memory_order_relaxed);
    }

    bool SetPreStep(void* a_world, void (*a_fn)(void*), void* a_ctx) {
        Rec* r = Find(a_world);
        if (!r || !a_fn || !r->scheduled || r->faulted.load(std::memory_order_relaxed)) return false;
        r->preFn  = a_fn;
        r->preCtx = a_ctx;
        return true;
    }

    bool SetPostStep(void* a_world, void (*a_fn)(void*, int, int), void* a_ctx) {
        Rec* r = Find(a_world);
        if (!r || !a_fn || r->kind == Kind::kTrial || !r->scheduled || r->faulted.load(std::memory_order_relaxed)) return false;
        r->postFn  = a_fn;
        r->postCtx = a_ctx;
        return true;
    }
    std::uint64_t JoinEpoch() { return g_joinEpoch; }

    void SetLeanFind(bool a_on) {
        if (a_on == g_leanFind) return;
        g_leanFind = a_on;
        g_recMemo  = RecMemo{};
    }
    bool WorkersBusy() {
        for (auto& w : g_workers)
            if (w->busy) return true;
        return false;
    }

    void StartAll() {
        if (g_noteOn) ++g_noteStart;
        std::vector<Worker*> ready;
        for (auto& w : g_workers)
            if (!w->dead && !w->busy && !w->trial && w->state.load(std::memory_order_acquire) == 1) ready.push_back(w.get());
        if (ready.empty()) {
            for (auto& r : g_recs) r->scheduled = false;
            return;
        }
        for (auto* w : ready) w->todo.clear();

        if (g_dealByCost) {
            std::vector<Rec*> booked;
            for (auto& r : g_recs) {
                if (!r->scheduled || r->faulted.load(std::memory_order_relaxed)) continue;
                r->scheduled = false;
                booked.push_back(r.get());
            }
            if (!booked.empty()) {

                double known[2]  = { 0.0, 0.0 };
                int    knownN[2] = { 0, 0 };
                for (Rec* r : booked) {
                    const double us = r->us;
                    if (us > 0.0) r->usAvg = r->usAvg > 0.0 ? 0.9 * r->usAvg + 0.1 * us : us;
                    if (r->usAvg > 0.0) {
                        known[r->kind == Kind::kRig ? 1 : 0] += r->usAvg;
                        ++knownN[r->kind == Kind::kRig ? 1 : 0];
                    }
                }

                const auto costOf = [&](const Rec* a_r) {
                    if (a_r->usAvg > 0.0) return a_r->usAvg;
                    const int kd = a_r->kind == Kind::kRig ? 1 : 0;
                    return knownN[kd] ? known[kd] / static_cast<double>(knownN[kd]) : 0.0;
                };

                std::uint64_t sig = 14695981039346656037ull;
                const auto mix = [&sig](std::uint64_t a_v) {
                    for (int b = 0; b < 8; ++b) {
                        sig ^= (a_v >> (8 * b)) & 0xFFull;
                        sig *= 1099511628211ull;
                    }
                };
                mix(static_cast<std::uint64_t>(ready.size()));
                for (auto* w : ready) mix(static_cast<std::uint64_t>(w->idx));
                for (Rec* r : booked) mix(static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(r)));
                const auto readyOf = [&ready](int a_idx) -> Worker* {
                    for (auto* w : ready)
                        if (w->idx == a_idx) return w;
                    return nullptr;
                };

                bool keep = sig == g_dealSig;
                for (std::size_t i = 0; keep && i < booked.size(); ++i)
                    keep = readyOf(booked[i]->dealWorker) != nullptr && !(booked[i]->dealNoCost && booked[i]->usAvg > 0.0);
                if (keep) {
                    std::stable_sort(booked.begin(), booked.end(), [](const Rec* a_l, const Rec* a_r) { return a_l->dealRank < a_r->dealRank; });
                    for (Rec* r : booked) readyOf(r->dealWorker)->todo.push_back(r);
                } else {

                    std::stable_sort(booked.begin(), booked.end(), [&](const Rec* a_l, const Rec* a_r) { return costOf(a_l) > costOf(a_r); });
                    std::vector<double> sum(ready.size(), 0.0);
                    for (Rec* r : booked) {
                        std::size_t best = 0;
                        for (std::size_t i = 1; i < ready.size(); ++i) {
                            const std::size_t ni = ready[i]->todo.size(), nb = ready[best]->todo.size();
                            const bool shorter = sum[i] < sum[best] || (sum[i] == sum[best] && ni < nb);
                            const bool equal   = sum[i] == sum[best] && ni == nb;

                            if (shorter || (equal && r->kind == Kind::kRig)) best = i;
                        }
                        r->dealWorker = ready[best]->idx;
                        r->dealRank   = static_cast<int>(ready[best]->todo.size());
                        r->dealNoCost = !(r->usAvg > 0.0);
                        sum[best]    += costOf(r);
                        ready[best]->todo.push_back(r);
                    }
                    g_dealSig = sig;
                    ++g_dealsWin;
                }
            }
        } else {
        std::size_t k = 0, kr = 0;
        for (auto& r : g_recs) {
            if (!r->scheduled || r->faulted.load(std::memory_order_relaxed)) continue;
            r->scheduled = false;
            if (r->kind == Kind::kRig) {
                ready[ready.size() - 1 - (kr % ready.size())]->todo.push_back(r.get());
                ++kr;
                continue;
            }
            ready[k % ready.size()]->todo.push_back(r.get());
            ++k;
        }
        }

        if (g_noteOn)
            for (auto* w : ready) {
                int ahead = 0;
                for (Rec* r : w->todo) {
                    r->noteWorker = w->idx;
                    r->noteAhead  = ahead++;
                    r->noteStart  = g_noteStart;
                }
            }

        if (g_ovOn.load(std::memory_order_relaxed)) {
            bool any = false;
            for (auto* w : ready) {

                int ahead = 0;

                double cost = 0.0;
                w->wkNow.clear();
                for (Rec* r : w->todo) {
                    r->ovStarted = true;
                    r->ovEndNs.store(0, std::memory_order_relaxed);
                    r->ovWorker  = w->idx;
                    r->ovAhead   = ahead++;
                    any = true;
                    const double us = r->us;
                    cost += us;
                    w->wkNow.push_back({ r->ownerId, us });
                }
                if (ahead) {
                    ++w->wkFrames;
                    w->wkLenSum  += static_cast<std::uint64_t>(ahead);
                    w->wkLenMax   = (std::max)(w->wkLenMax, ahead);
                    w->wkCostSum += cost;
                    w->wkCostMax  = (std::max)(w->wkCostMax, cost);
                }
            }
            if (any) {

                g_ovStartNs = NowNs();
                g_ovGameStepNs.store(0, std::memory_order_relaxed);
                g_ovArmed   = true;
                ++g_wkFrames;
            }
        }
        for (auto* w : ready)
            if (!w->todo.empty()) {
                w->busy = true;
                SetEvent(w->go);
            }
    }

    void NoteGameStep() {
        if (!g_ovOn.load(std::memory_order_relaxed)) return;
        if (g_ovGameStepNs.load(std::memory_order_relaxed) != 0) return;
        std::int64_t none = 0;
        g_ovGameStepNs.compare_exchange_strong(none, NowNs(), std::memory_order_relaxed);
    }

    void OverlapReceipt(bool a_on) {
        if (a_on != g_ovWasOn) {
            g_ovWasOn = a_on;
            g_ovOn.store(a_on, std::memory_order_relaxed);
            OvClear();
            g_ovSaidNone = false;
            g_ovLast     = std::chrono::steady_clock::now();
            if (a_on)
                logger::info("PCW OVERLAP: ON (pcwOverlapLog 1) - from PPB's next start every private step's end is compared with the "
                             "beginning of the game's next physics step; one line per 10 s per kind of private world that stepped (breast "
                             "worlds, rig worlds). Measuring only: nothing is limited, held or changed");
            else
                logger::info("PCW OVERLAP: OFF (pcwOverlapLog 0) - no time stamp is taken or compared");
            return;
        }
        if (!a_on) return;
        const auto now = std::chrono::steady_clock::now();
        if (now - g_ovLast < std::chrono::seconds(10)) return;
        g_ovLast = now;
        const std::uint64_t withStep = g_ovFrames - g_ovNoStep;
        bool any = false;
        for (int i = 0; i < 2; ++i) {
            const OvKind& k = g_ovKind[i];
            if (!k.n) continue;
            any = true;
            const std::uint64_t ok = k.n - k.late;
            if (!withStep) {

                logger::info("PCW OVERLAP (10 s) {} worlds: NOT MEASURED - in none of the {} frame(s) of this window that ran a private "
                             "step was a game physics step seen between PPB's start and its next join, so no private step's end was "
                             "compared with one | {} private step(s) ran: step time avg {:.0f} us max {:.0f} us, private substeps per "
                             "step avg {:.2f} | seen when the game runs no physics step in those frames (a pause, a load), or when PPB's "
                             "hook on the game's physics step is not installed (the log then has `step timer NOT installed` near its top)",
                             i ? "rig" : "breast", g_ovFrames, k.n, ok ? k.okUs / static_cast<double>(ok) : 0.0, k.okUsMax,
                             static_cast<double>(k.subs) / static_cast<double>(k.n));
                continue;
            }
            logger::info("PCW OVERLAP (10 s) {} worlds: {} of {} private step(s) ended AFTER the game's next physics step began ({:.2f} %) | "
                         "their step time avg {:.0f} us max {:.0f} us, late by avg {:.0f} us max {:.0f} us | the others' step time avg "
                         "{:.0f} us max {:.0f} us | the game's next physics step began avg {:.0f} us (min {:.0f}) after PPB's start; {} of "
                         "{} frame(s) with a private step had no game step before the join | private substeps per step avg {:.2f} | "
                         "PASS = under 1 %",
                         i ? "rig" : "breast", k.late, k.n, 100.0 * static_cast<double>(k.late) / static_cast<double>(k.n),
                         k.late ? k.lateUs / static_cast<double>(k.late) : 0.0, k.lateUsMax,
                         k.late ? k.byUs / static_cast<double>(k.late) : 0.0, k.byUsMax, ok ? k.okUs / static_cast<double>(ok) : 0.0, k.okUsMax,
                         withStep ? g_ovGapUs / static_cast<double>(withStep) : 0.0, g_ovGapMinUs, g_ovNoStep, g_ovFrames,
                         static_cast<double>(k.subs) / static_cast<double>(k.n));

            for (const auto& r : g_recs) {
                const OvWin& w = r->ovWin;
                if (!w.late || (r->kind == Kind::kRig ? 1 : 0) != i) continue;
                const double l = static_cast<double>(w.late);
                logger::info("PCW OVERLAP (10 s) LATE {} world {} ({} world): {} of {} of ITS step(s) ended after the game's next physics "
                             "step began | late by avg {:.0f} us max {:.0f} us | those steps' own time avg {:.0f} us max {:.0f} us, their "
                             "small steps avg {:.2f} max {} | those steps BEGAN avg {:.0f} us max {:.0f} us after PPB's start (its wait "
                             "for its worker) | it ran on worker {}{}, at most {} world(s) ahead of it on that worker in a "
                             "late step{}",
                             OvOwner(r->ownerId), r->world, i ? "rig" : "breast", w.late, w.n, w.byUs / l, w.byUsMax, w.lateUs / l,
                             w.lateUsMax, static_cast<double>(w.lateSubs) / l, w.lateSubsMax, w.waitUs / l, w.waitUsMax, w.lateWorker,
                             w.lateOtherWorker ? fmt::format(" ({} of those late steps ran on another worker)", w.lateOtherWorker)
                                               : std::string(),
                             w.lateAheadMax,
                             r->faulted.load(std::memory_order_acquire)
                                 ? " | it was abandoned later in this window (its worker did not come back from a step)" : "");
            }
            if (const OvGone& g = g_ovGone[i]; g.w.late) {
                const double l = static_cast<double>(g.w.late);
                logger::info("PCW OVERLAP (10 s) LATE {} {} world(s) destroyed in this window ({}): {} of {} of THEIR step(s) ended after "
                             "the game's next physics step began | late by avg {:.0f} us max {:.0f} us | those steps' own time avg "
                             "{:.0f} us max {:.0f} us, their small steps avg {:.2f} max {} | those steps BEGAN avg {:.0f} us max {:.0f} us "
                             "after PPB's start (the wait for a worker) | at most {} world(s) ahead of one of them on "
                             "its worker in a late step",
                             g.worlds, i ? "rig" : "breast", g.owners, g.w.late, g.w.n, g.w.byUs / l, g.w.byUsMax, g.w.lateUs / l,
                             g.w.lateUsMax, static_cast<double>(g.w.lateSubs) / l, g.w.lateSubsMax, g.w.waitUs / l, g.w.waitUsMax,
                             g.w.lateAheadMax);
            }
        }
        if (any) g_ovSaidNone = false;
        else if (!g_ovSaidNone) {
            g_ovSaidNone = true;
            logger::info("PCW OVERLAP (10 s): no private step ran in this window (no private world is stepping) - said once until one runs");
        }

        if (any && g_wkFrames) {
            std::string per;
            for (auto it = g_workers.rbegin(); it != g_workers.rend(); ++it) {
                const Worker& w = **it;
                if (!w.wkFrames) continue;
                const double f = static_cast<double>(w.wkFrames);
                std::string  list;
                for (const Worker::WkNow& n : w.wkNow) list += fmt::format("{}{} {:.0f} us", list.empty() ? "" : ", ", OvOwner(n.owner), n.us);
                per += fmt::format("worker {}: {:.2f} world(s) per frame avg, at most {}; its list's step times add up to avg {:.0f} us max {:.0f} us "
                                   "[now: {}] | ", w.idx, static_cast<double>(w.wkLenSum) / f, w.wkLenMax, w.wkCostSum / f, w.wkCostMax,
                                   list.empty() ? std::string("no world") : list);
            }
            if (g_dealByCost)
                logger::info("PCW WORKERS (10 s): {}{} frame(s) with a private step | deal: by cost, {} deal(s) in this window (pcwDealByCost 1)", per,
                             g_wkFrames, g_dealsWin);
            else
                logger::info("PCW WORKERS (10 s): {}{} frame(s) with a private step | deal: round-robin in the order the worlds were made "
                             "(pcwDealByCost 0)", per, g_wkFrames);
        }
        OvClear();
    }

    void SetDealByCost(bool a_on) {
        if (a_on == g_dealByCost) return;
        g_dealByCost = a_on;
        g_dealSig    = 0;
        if (a_on)
            logger::info("PCW WORKERS: pcwDealByCost 1 (was 0) - from PPB's next start the booked worlds are dealt to the workers by their last "
                         "step time, heaviest first, each to the shortest list; a world keeps its worker until the set of booked worlds changes");
        else
            logger::info("PCW WORKERS: pcwDealByCost 0 (was 1) - round-robin in the order the worlds were made, as before");
    }

    void SetWorkerCcd(bool a_on, bool a_say) {
        if (a_on == g_ccdOn) return;
        if (a_on) {
            std::string why;
            const DWORD_PTR m = OtherL3Mask(why);
            g_ccdOn   = true;
            g_ccdMask = m;
            if (!m) {
                if (a_say) logger::info("PCW WORKERS: pcwWorkerCcd 1 (was 0) - NOTHING changed (fail safe): {} - the workers keep the hint only", why);
                return;
            }
            int n = 0;
            for (auto& w : g_workers)
                if (w->thread && !w->dead) {
                    const DWORD_PTR prev = SetThreadAffinityMask(w->thread, m);
                    if (prev) {
                        w->affPrev = prev;
                        ++n;
                    }
                }
            if (a_say)
                logger::info("PCW WORKERS: pcwWorkerCcd 1 (was 0) - {} worker thread(s) now run ONLY on the other L3's processors (mask 0x{:X}, group 0) - the "
                             "game's V-Cache core group is left to the game", n, static_cast<std::uint64_t>(m));
            return;
        }
        int n = 0;
        if (g_ccdMask)
            for (auto& w : g_workers)
                if (w->thread && !w->dead && w->affPrev) {
                    SetThreadAffinityMask(w->thread, w->affPrev);
                    w->affPrev = 0;
                    ++n;
                }
        if (a_say && g_ccdMask)
            logger::info("PCW WORKERS: pcwWorkerCcd 0 (was 1) - {} worker thread(s) back on the mask they had (the hint only, as before)", n);
        g_ccdOn   = false;
        g_ccdMask = 0;
    }

    namespace {

        void AbandonWorker(Worker& a_w) {
            a_w.dead = true;
            ++g_abandoned;
            for (Rec* r : a_w.todo) {
                r->timedOut.store(true, std::memory_order_relaxed);
                r->faulted.store(true, std::memory_order_release);
            }
            logger::error("HSB PRIVATE WORLD: worker {} did not finish its step within the join's {} ms deadline - it and its {} world(s) are abandoned "
                          "(never stepped, read or destroyed again; the breasts in them are rebuilt in the game's world) - {} worker(s) abandoned this "
                          "session", a_w.idx, kJoinTimeoutMs, a_w.todo.size(), g_abandoned);
        }

        void AfterJoin(bool a_trial) {
            const auto mine = [a_trial](const Rec& a_r) { return (a_r.kind == Kind::kTrial) == a_trial; };

            for (auto& r : g_recs) {
                if (!mine(*r)) continue;
                r->preFn  = nullptr;
                r->preCtx = nullptr;
                r->postFn  = nullptr;
                r->postCtx = nullptr;
            }
            if (!a_trial) ++g_joinEpoch;

            if (!a_trial && g_ovArmed) OvCount();
            for (auto& r : g_recs)
                if (mine(*r) && r->faulted.load(std::memory_order_acquire) && !r->faultLogged) {
                    r->faultLogged = true;
                    ++g_faults;
                    if (r->timedOut.load(std::memory_order_relaxed))
                        logger::error("HSB PRIVATE WORLD {}: its step TIMED OUT (worker hung) - it is never stepped, read or destroyed again (leaked on purpose)",
                                      r->world);
                    else
                        logger::error("HSB PRIVATE WORLD {}: its step FAULTED - it is never stepped, read or destroyed again (leaked on purpose)", r->world);
                }
        }
    }

    double JoinAll() {
        const double t0 = NowUs();
        bool any = false;

        const ULONGLONG deadline = GetTickCount64() + kJoinTimeoutMs;
        for (auto& w : g_workers) {
            if (!w->busy) continue;
            any = true;
            const ULONGLONG now  = GetTickCount64();
            const DWORD     left = now >= deadline ? 0 : static_cast<DWORD>(deadline - now);
            if (WaitForSingleObject(w->done, left) != WAIT_OBJECT_0) {
                AbandonWorker(*w);
                PcwCheck::NoteWorkerLost();
            }
            w->busy = false;
        }
        AfterJoin(false);
        return any ? NowUs() - t0 : 0.0;
    }

    int ReadyWorkers(int* a_idx, int a_cap) {
        int n = 0;
        for (auto& w : g_workers)
            if (n < a_cap && !w->dead && !w->busy && !w->trial && w->state.load(std::memory_order_acquire) == 1) a_idx[n++] = w->idx;
        return n;
    }
    bool TrialStart(int a_worker, void* a_world, float a_dt, int a_steps, void (*a_fn)(void*), void* a_ctx) {
        Rec* const r = Find(a_world);
        if (!r || r->kind != Kind::kTrial || r->faulted.load(std::memory_order_relaxed) || !(a_dt > 0.f)) return false;
        for (auto& w : g_workers) {
            if (w->idx != a_worker) continue;
            if (w->dead || w->busy || w->trial || w->state.load(std::memory_order_acquire) != 1) return false;
            r->dt     = a_dt;
            r->steps  = (std::max)(1, a_steps);
            r->preFn  = a_fn;
            r->preCtx = a_ctx;
            w->todo.clear();
            w->todo.push_back(r);
            w->trial      = true;
            w->trialSince = GetTickCount64();
            SetEvent(w->go);
            return true;
        }
        return false;
    }
    int PollDone() {
        int  out  = 0;
        bool back = false;
        for (auto& w : g_workers) {
            if (!w->trial) continue;
            if (WaitForSingleObject(w->done, 0) != WAIT_OBJECT_0) {
                if (GetTickCount64() - w->trialSince < kJoinTimeoutMs) {
                    ++out;
                    continue;
                }
                AbandonWorker(*w);
            }
            w->trial = false;
            back     = true;
        }
        if (!out && back) AfterJoin(true);
        return out;
    }
    int LiveWorlds() {
        int n = 0;
        for (auto& r : g_recs) n += (r->kind != Kind::kTrial && !r->faulted.load(std::memory_order_acquire)) ? 1 : 0;
        return n;
    }

    bool Faulted(void* a_world) {
        Rec* r = Find(a_world);
        return !r || r->faulted.load(std::memory_order_acquire);
    }
    double StepUsOf(void* a_world) {
        Rec* r = Find(a_world);

        return r && !r->faulted.load(std::memory_order_acquire) ? r->us : 0.0;
    }

    void SetWorkerNote(bool a_on) { g_noteOn = a_on; }
    int  WorkerOf(void* a_world, int* a_ahead, int* a_lp) {
        if (a_ahead) *a_ahead = 0;
        if (a_lp) *a_lp = -1;
        Rec* r = Find(a_world);
        if (!r || !g_noteStart || r->noteStart != g_noteStart || r->noteWorker < 0) return -1;
        if (a_ahead) *a_ahead = r->noteAhead;
        if (a_lp)
            for (auto& w : g_workers)
                if (w->idx == r->noteWorker) *a_lp = w->lp;
        return r->noteWorker;
    }
    std::uint32_t RefusedStepsOf(void* a_world) {
        Rec* r = Find(a_world);
        return r ? r->refused.load(std::memory_order_relaxed) : 0u;
    }

    void ReadFaultCounters(std::uint32_t& a_workersLost, std::uint64_t& a_worldsLost, std::uint64_t& a_refusedSteps) {
        std::uint64_t refused = 0;
        for (auto& r : g_recs)
            if (r->kind != Kind::kTrial) refused += r->refused.load(std::memory_order_relaxed);
        a_workersLost  = static_cast<std::uint32_t>(g_abandoned);
        a_worldsLost   = g_faults;
        a_refusedSteps = refused;
    }
    int ReadyThreads() {
        int n = 0;
        for (auto& w : g_workers) n += (!w->dead && w->state.load(std::memory_order_acquire) == 1) ? 1 : 0;
        return n;
    }
    std::uint64_t FilterCalls() { return g_filterCalls.load(std::memory_order_relaxed); }
    std::string Describe() {
        std::uint64_t refused = 0;
        std::size_t   rig = 0, all = 0;
        for (auto& r : g_recs) {
            if (r->kind == Kind::kTrial) continue;
            ++all;
            refused += r->refused.load(std::memory_order_relaxed);
            rig     += r->kind == Kind::kRig ? 1 : 0;
        }

        return fmt::format("{} worker thread(s) ready ({}), {} abandoned in a step, {} private world(s){}, {} lost (timed out), {} refused step(s)",
                           ReadyThreads(), g_lpDesc, g_abandoned, all,
                           rig ? fmt::format(" ({} breast + {} rig)", all - rig, rig) : std::string(), g_faults, refused);
    }
    std::vector<int> PlacementPreview(std::string& a_desc) { return HintLps(a_desc); }

    namespace {
        WorkerCount::Cpu ReadCores() {
            WorkerCount::Cpu c;
            DWORD            len = 0;
            GetLogicalProcessorInformationEx(RelationProcessorCore, nullptr, &len);
            if (!len) return c;
            std::vector<std::uint8_t> buf(len);
            if (!GetLogicalProcessorInformationEx(RelationProcessorCore, reinterpret_cast<PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX>(buf.data()), &len)) return c;
            int of[256] = {};
            for (DWORD off = 0; off + 8 <= len;) {
                auto* e = reinterpret_cast<PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX>(buf.data() + off);
                if (!e->Size || off + e->Size > len) break;
                if (e->Relationship == RelationProcessorCore) {
                    ++c.cores;
                    ++of[e->Processor.EfficiencyClass];
                }
                off += e->Size;
            }
            for (int k = 255; k >= 0; --k)
                if (of[k]) {
                    if (!c.kinds) c.fast = of[k];
                    ++c.kinds;
                }
            return c;
        }
        const WorkerCount::Cpu& Cores() {
            static const WorkerCount::Cpu s_c = ReadCores();
            return s_c;
        }
    }
    int         WorkerThreads(float a_key) { return WorkerCount::Of(a_key, Cores()); }
    std::string WorkerThreadsWhy(float a_key) { return WorkerCount::Why(a_key, Cores()); }
    std::string WorkerLps() {
        std::string out;
        for (auto& w : g_workers) {
            std::vector<std::pair<std::uint32_t, int>> where;
            std::uint64_t total = w->lpOther.load(std::memory_order_relaxed);
            for (int c = 0; c < 64; ++c)
                if (const auto n = w->lpHits[static_cast<std::size_t>(c)].load(std::memory_order_relaxed)) { where.emplace_back(n, c); total += n; }
            if (!total) continue;
            std::sort(where.rbegin(), where.rend());
            std::string ran;
            for (std::size_t k = 0; k < where.size() && k < 3; ++k)
                ran += fmt::format("{}LP {} {:.0f} %", k ? ", " : "", where[k].second, 100.0 * where[k].first / static_cast<double>(total));
            if (const auto o = w->lpOther.load(std::memory_order_relaxed)) ran += fmt::format(", another group {:.0f} %", 100.0 * o / static_cast<double>(total));
            out += fmt::format("{}worker {} (hint LP {}{}): {}", out.empty() ? "" : "; ", w->idx, w->lp, w->dead ? ", ABANDONED" : "", ran);
        }
        return out.empty() ? std::string("no step yet") : out;
    }

    namespace {
        thread_local SpanMemo* t_spanMemo = nullptr;
    }
    SpanScope::SpanScope(SpanMemo* a_m) : was(t_spanMemo) {
        if (a_m) a_m->n = a_m->at = 0;
        t_spanMemo = a_m;
    }
    SpanScope::~SpanScope() { t_spanMemo = was; }
    bool SpanReadable(const void* a_base, std::size_t a_bytes) {
        if (!a_base || a_bytes == 0) return false;
        SpanMemo* const m   = t_spanMemo;
        bool            hit = false;
        if (m) {
            ++m->asked;
            const auto p = reinterpret_cast<std::uintptr_t>(a_base);
            for (int i = 0; i < m->n && !hit; ++i) hit = p >= m->r[i].lo && p < m->r[i].hi && a_bytes <= m->r[i].hi - p;
            if (hit) {
                ++m->kept;
                if (!m->both) return true;
                ++m->wrong;
            }
        }
        auto addr = reinterpret_cast<const std::uint8_t*>(a_base);
        std::size_t covered = 0;
        while (covered < a_bytes) {
            MEMORY_BASIC_INFORMATION mbi{};
            if (m && !hit) ++m->os;
            if (::VirtualQuery(addr + covered, &mbi, sizeof(mbi)) != sizeof(mbi)) return false;
            if (mbi.State != MEM_COMMIT) return false;
            constexpr DWORD kNoRead = PAGE_NOACCESS | PAGE_GUARD;
            if (mbi.Protect == 0 || (mbi.Protect & kNoRead)) return false;
            const auto regionEnd = reinterpret_cast<const std::uint8_t*>(mbi.BaseAddress) + mbi.RegionSize;
            const std::size_t adv = static_cast<std::size_t>(regionEnd - (addr + covered));
            if (adv == 0) return false;
            if (m && !hit) {
                const SpanMemo::Block nb{ reinterpret_cast<std::uintptr_t>(mbi.BaseAddress), reinterpret_cast<std::uintptr_t>(regionEnd) };
                int k = 0;
                while (k < m->n && m->r[k].hi != nb.hi) ++k;
                if (k < m->n) {
                    if (nb.lo < m->r[k].lo) m->r[k] = nb;
                } else {
                    m->r[m->at] = nb;
                    m->at       = (m->at + 1) % 16;
                    if (m->n < 16) ++m->n;
                }
            }
            covered += adv;
        }
        if (hit) --m->wrong;
        return true;
    }

    bool ThreadHasHavokHeap() {
        void* router = TlsGetValue(*P<DWORD>(Off::TlsRouterIndex));
        void* heap   = router ? Field<void*>(router, Off::RouterHeap) : nullptr;
        return heap != nullptr;
    }
}
