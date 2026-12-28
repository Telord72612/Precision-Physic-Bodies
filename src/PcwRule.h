// PcwRule.h - rules and helpers without a Havok body of their own
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace PcwRule {

    inline constexpr int           kSteps   = 90;
    inline constexpr float         kStepS   = 1.f / 90.f;
    inline constexpr double        kTrialS  = 1.0;
    inline constexpr float         kDriveMs = 0.2f;
    inline constexpr float         kLinkM   = 0.05f;
    inline constexpr float         kSlabHalfXY = 0.5f, kSlabHalfZ = 0.05f, kHandHalf = 0.05f, kCapR = 0.01f, kCapL = 0.10f, kListR = 0.02f, kListY = 0.02f, kListHalfL = 0.05f;
    inline constexpr float         kDropZ   = 0.07f;
    inline constexpr float         kBallX   = 0.07f;
    inline constexpr float         kChainY  = 2.f, kHandY = -2.f, kChainZ = 1.f;
    enum Piece : std::uint32_t { kAnchor = 1, kStrand = 2, kSlab = 3, kLands = 4, kPasses = 5, kHand = 6, kBall = 7 };

    inline constexpr std::uint32_t Word(int a_world, std::uint32_t a_piece) { return (static_cast<std::uint32_t>(a_world & 0xFF) << 24) | (a_piece << 16) | 56u; }

    __forceinline constexpr std::uint32_t WorldOf(std::uint32_t a_word) { return a_word >> 24; }
    __forceinline constexpr std::uint32_t PieceOf(std::uint32_t a_word) { return (a_word >> 16) & 0xFFu; }

    __forceinline constexpr int PairKind(std::uint32_t a, std::uint32_t b) {
        const std::uint32_t x = PieceOf(a), y = PieceOf(b), lo = x < y ? x : y, hi = x < y ? y : x;
        return (lo == kSlab && hi == kLands) ? 1 : ((lo == kHand && hi == kBall) ? 2 : 0);
    }

    inline float FallZ(float a_g, float a_h, int a_n) { return kDropZ + a_g * a_h * a_h * 0.5f * static_cast<float>(a_n) * static_cast<float>(a_n + 1); }

    struct Result {
        int           steps{ 0 };
        std::uint32_t refused{ 0 };
        float         anchorErr{ 9.f };
        float         jointGap{ 9.f };
        float         linkErr{ 9.f };
        float         landZ{ 9.f };
        float         passErr{ 9.f };
        float         handErr{ 9.f };
        float         ballGap{ -9.f }, ballX{ 0.f };
        std::uint32_t heardLand{ 0 }, heardBall{ 0 }, heardOther{ 0 };
        std::uint32_t asked{ 0 }, yes{ 0 }, no{ 0 };
        bool          finite{ false };
        bool          ftz{ false };
        bool          ownThread{ false };
    };
    enum Miss : std::uint32_t {
        kMissSteps = 1u << 0, kMissRefused = 1u << 1, kMissNumber = 1u << 2, kMissAnchor = 1u << 3, kMissJoint = 1u << 4, kMissLink = 1u << 5, kMissLand = 1u << 6, kMissPass = 1u << 7,
        kMissHand = 1u << 8, kMissPush = 1u << 9, kMissHeard = 1u << 10, kMissFilter = 1u << 11, kMissFtz = 1u << 12, kMissThread = 1u << 13,
    };
    inline constexpr int kMisses = 14;
    inline const char* MissText(int a_bit) {
        static constexpr const char* k[kMisses] = {
            "its worker did not run every step", "Havok refused a step", "a place is not a number", "the driven piece did not follow its drive", "the joint is not closed", "the link has not its length",
            "the piece that must land does not rest on the slab", "the piece that must fall through did not", "the driven box did not follow its drive", "the box did not push the piece",
            "the contact listener did not hear exactly the two right pairs", "the filter did not say both yes and no", "flush-to-zero is off on the worker", "its steps did not run on one worker thread of its own" };
        return a_bit >= 0 && a_bit < kMisses ? k[a_bit] : "?";
    }

    inline constexpr float kBandDrive = 0.002f, kBandJoint = 0.005f, kBandLink = 0.005f, kBandLandLo = 0.010f, kBandLandHi = 0.030f, kBandPass = 0.010f, kBandInside = 0.005f, kBandPushX = 0.20f;
    inline constexpr const char* kBandsText = "bands: driven +-2 mm, joint < 5 mm, link +-5 mm, lands at 10-30 mm, falls to the formula +-10 mm, pushed: not inside > 5 mm and past 200 mm";
    inline std::uint32_t Judge(const Result& r) {
        std::uint32_t m = 0;
        if (r.steps != kSteps) m |= kMissSteps;
        if (r.refused) m |= kMissRefused;
        if (!r.finite) m |= kMissNumber;
        if (!(std::fabs(r.anchorErr) < kBandDrive)) m |= kMissAnchor;
        if (!(r.jointGap < kBandJoint)) m |= kMissJoint;
        if (!(std::fabs(r.linkErr) < kBandLink)) m |= kMissLink;
        if (!(r.landZ > kBandLandLo && r.landZ < kBandLandHi)) m |= kMissLand;
        if (!(std::fabs(r.passErr) < kBandPass)) m |= kMissPass;
        if (!(std::fabs(r.handErr) < kBandDrive)) m |= kMissHand;
        if (!(r.ballGap > -kBandInside && r.ballX > kBandPushX)) m |= kMissPush;
        if (!(r.heardLand > 0 && r.heardBall > 0 && r.heardOther == 0)) m |= kMissHeard;
        if (!(r.yes > 0 && r.no > 0)) m |= kMissFilter;
        if (!r.ftz) m |= kMissFtz;
        if (!r.ownThread) m |= kMissThread;
        return m;
    }

    enum Reason : int {
        kRun = -1,
        kPassed = 0,
        kKeyOff,
        kNoEngineFixes,
        kEfMemoryOff,
        kHavokChanged,
        kMtPhysics,
        kTrialFailed,
        kMarkerLeft,
        kNoMarker,
        kWorkerLost,
        kReasons
    };
    inline const char* ReasonName(int a_r) {
        static constexpr const char* k[kReasons] = { "passed", "pcwCheck 0", "Engine Fixes missing", "Engine Fixes' Havok memory off", "Havok code changed", "Multithreaded Physics NG", "the trial failed",
                                                     "the last check crashed", "the marker cannot be written", "a worker was lost in play" };
        return a_r >= 0 && a_r < kReasons ? k[a_r] : (a_r == kRun ? "not decided yet" : "?");
    }
    inline const char* ScreenLine(int a_r) {
        switch (a_r) {
        case kNoEngineFixes: return "PPB: private physics is off - Engine Fixes is missing";
        case kEfMemoryOff:   return "PPB: private physics is off - Engine Fixes' Havok memory is disabled";
        case kHavokChanged:  return "PPB: private physics is off - another mod changed Havok (see PPB.log)";
        case kTrialFailed:
        case kNoMarker:      return "PPB: private physics is off - its start check failed (see PPB.log)";
        case kMarkerLeft:    return "PPB: private physics is off - the last check crashed. Console: pcwcheck";
        case kWorkerLost:    return "PPB: private physics is off - a step never came back (see PPB.log)";
        default:             return nullptr;
        }
    }

    enum Break : int { kBreakNone = 0, kBreakByte, kBreakMemory, kBreakSetup, kBreakYes, kBreakNo, kBreakJoint, kBreakDrive, kBreakNoStep, kBreakHang, kBreakNaN, kBreaks   };
    inline int BreakOf(float a_key) { return a_key > 0.5f && a_key < 10.5f ? static_cast<int>(a_key + 0.5f) : 0; }
    inline Reason BreakReason(int a_b) { return a_b == kBreakByte ? kHavokChanged : (a_b == kBreakMemory ? kEfMemoryOff : (a_b >= kBreakSetup && a_b <= kBreakNaN ? kTrialFailed : kPassed)); }
    inline std::uint32_t BreakMiss(int a_b) {
        switch (a_b) {
        case kBreakYes: return kMissPass | kMissHeard;
        case kBreakNo: return kMissLand | kMissPush;
        case kBreakJoint: return kMissJoint;
        case kBreakDrive: return kMissHand | kMissAnchor;
        case kBreakNoStep: return kMissSteps;
        case kBreakNaN: return kMissNumber;
        default: return 0;
        }
    }
    inline bool BreakRight(int a_b, int a_reason, std::uint32_t a_miss) {
        const std::uint32_t want = BreakMiss(a_b);
        return a_reason == BreakReason(a_b) && (want ? (a_miss & want) != 0 : a_miss == 0);
    }

    struct Plugin { std::string name; std::uint32_t stamp{ 0 }, size{ 0 }; };
    inline std::uint64_t PluginNumber(std::vector<Plugin> a_l) {
        for (auto& p : a_l)
            for (char& c : p.name) c = c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c;
        std::sort(a_l.begin(), a_l.end(), [](const Plugin& x, const Plugin& y) { return x.name != y.name ? x.name < y.name : (x.stamp != y.stamp ? x.stamp < y.stamp : x.size < y.size); });
        std::uint64_t h = 14695981039346656037ull;
        const auto mix = [&h](const void* a_p, std::size_t a_n) { for (std::size_t i = 0; i < a_n; ++i) { h ^= static_cast<const std::uint8_t*>(a_p)[i]; h *= 1099511628211ull; } };
        for (const auto& p : a_l) { mix(p.name.c_str(), p.name.size() + 1); mix(&p.stamp, 4); mix(&p.size, 4); }
        return h ? h : 1;
    }

    inline constexpr const char* kMarkerNumber = "plugins=";
    inline constexpr const char* kMarkerDone   = "FINISHED";
    inline std::uint64_t MarkerNumber(const char* a_text) {
        const char* p = a_text ? std::strstr(a_text, kMarkerNumber) : nullptr;
        if (!p) return 0;
        p += std::strlen(kMarkerNumber);
        std::uint64_t v = 0;
        int n = 0;
        for (; n < 16; ++n) {
            const char c = p[n];
            const int  d = c >= '0' && c <= '9' ? c - '0' : (c >= 'A' && c <= 'F' ? c - 'A' + 10 : (c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1));
            if (d < 0) break;
            v = v * 16 + static_cast<std::uint64_t>(d);
        }
        return n == 16 ? v : 0;
    }
    enum MarkerSays : int { kMarkerNone = 0, kMarkerCounts, kMarkerOtherList, kMarkerFinished };
    inline MarkerSays MarkerRule(bool a_exists, const char* a_text, std::uint64_t a_now) {
        if (!a_exists) return kMarkerNone;
        if (a_text && std::strncmp(a_text, kMarkerDone, std::strlen(kMarkerDone)) == 0) return kMarkerFinished;
        const std::uint64_t was = MarkerNumber(a_text);
        return was != 0 && was != a_now ? kMarkerOtherList : kMarkerCounts;
    }

    inline bool KeyOff(float a_pcwCheck) { return a_pcwCheck < 0.5f; }

    enum class Stage : int { kIdle, kRealWorlds, kWorkers, kSteps, kStop };
    inline const char* StageName(Stage a_s) {
        static constexpr const char* k[] = { "idle", "waits for the PCWs in use to go", "the workers prepare their Havok memory", "the trial steps", "pcwCheck 0: the trial is taken apart" };
        return k[static_cast<int>(a_s)];
    }
    struct Machine {
        Stage  stage{ Stage::kIdle };
        bool   ran{ false };
        int    brk{ 0 };
        bool   marked{ false }, made{ false }, extra{ false };
        int    done{ 0 };
        double t0{ 0.0 };
        static constexpr double kWaitS = 5.0;

        [[nodiscard]] bool Running() const { return stage != Stage::kIdle; }

        template <class Env>
        void End(Env& e, Reason a_r, std::uint32_t a_miss = 0) {
            if (made) e.TakeApart();
            if (marked) e.MarkerRemove();
            made = marked = extra = false;
            done  = 0;
            stage = Stage::kIdle;
            e.Gate(a_r == kPassed || a_r == kKeyOff);
            e.Finish(a_r, a_miss);
        }
        template <class Env>
        void Tick(Env& e) {
            if (e.KeyOff()) {
                e.Gate(true);
                (void)e.TakeAsk();
                if (stage == Stage::kIdle) { ran = true; return; }
                stage = Stage::kStop;
                if (made && e.Poll() > 0) return;
                End(e, kKeyOff);
                return;
            }
            if (stage == Stage::kStop) {
                if (made && e.Poll() > 0) return;
                End(e, kKeyOff);
                return;
            }
            if (stage == Stage::kIdle) {
                const int ask = e.TakeAsk();
                if (!ask && (ran || !e.Wanted())) return;
                ran = true;
                brk = e.BreakNow();
                e.Gate(false);
                e.Begin(ask, brk);
                if (!ask) {
                    if (e.Marker() == kMarkerCounts) { End(e, kMarkerLeft); return; }
                }
                stage = Stage::kRealWorlds;
            }
            if (stage == Stage::kRealWorlds) {
                if (e.LiveWorlds() > 0) return;
                const Reason r = e.Read(brk);
                if (r != kPassed) { End(e, r); return; }
                if (!e.MarkerWrite()) { End(e, kNoMarker); return; }
                marked = true;
                const Reason w = e.WorkersBegin();
                if (w != kPassed) { End(e, w); return; }
                stage = Stage::kWorkers;
                t0    = e.Now();
            }
            if (stage == Stage::kWorkers) {
                const int p = e.WorkersPoll(brk);
                if (p == 0) {
                    if (e.Now() - t0 >= kWaitS) End(e, kTrialFailed);
                    return;
                }
                if (p < 0) { End(e, kTrialFailed); return; }
                made = true;
                if (!e.Make(brk)) { End(e, kTrialFailed); return; }
                stage = Stage::kSteps;
                t0    = e.Now();
                done  = 0;
            }
            if (stage == Stage::kSteps) {
                if (e.Poll() > 0) return;
                if (e.Lost() > 0) { End(e, kTrialFailed); return; }
                if (done >= kSteps) {
                    if (!extra) {
                        extra = true;
                        e.ReadResults();
                        e.HandOut(done, 1, brk);
                        return;
                    }
                    const std::uint32_t miss = e.JudgeAll();
                    End(e, miss ? kTrialFailed : kPassed, miss);
                    return;
                }
                const double t    = (e.Now() - t0) / kTrialS;
                const int    want = t >= 1.0 ? kSteps : static_cast<int>(t * kSteps);
                if (want > done) {
                    e.HandOut(done, want - done, brk);
                    done = want;
                }
            }
        }
    };
}
