// UserSettingsRule.h - the table of player settings
#pragma once

#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace UserRule {

    inline constexpr float kKeep = -1.0e9f;
    enum class In : std::uint8_t {
        kMain,
        kBreast,
        kGesture,
        kIni,
        kPcwOff,
    };
    enum class How : std::uint8_t {
        kSame,
        kFlip,
        kPercent,
        kOnOff,
        kMap,
    };
    struct Target {
        In          in{ In::kMain };
        const char* key{ nullptr };
        How         how{ How::kSame };
        float       m0{ kKeep }, m1{ kKeep }, m2{ kKeep };
    };
    inline constexpr int kMaxT = 7;
    struct Row {
        const char* section;
        const char* name;
        float       def;
        float       lo, hi;
        bool        always;
        Target      t[kMaxT];
    };

    inline constexpr Row kTable[] = {

        { "PushShoveTripLegSweep", "bPushShoveTripLegSweep", 1.f, 0.f, 1.f, true, { { In::kIni, "Features|bPushShove" } } },
        { "PushShoveTripLegSweep", "bPush", 1.f, 0.f, 1.f, true, { { In::kIni, "Features|bPushWalk" } } },

        { "PushShoveTripLegSweep", "bShove", 1.f, 0.f, 1.f, true, { { In::kIni, "Features|bPushStumble" } } },
        { "PushShoveTripLegSweep", "bTrip", 1.f, 0.f, 1.f, true, { { In::kIni, "Features|bShoveRagdoll" } } },
        { "PushShoveTripLegSweep", "bLegSweep", 1.f, 0.f, 1.f, true, { { In::kIni, "Features|bFeetLift" } } },
        { "PushShoveTripLegSweep", "fPushDistancePercent", 100.f, 50.f, 300.f, false, { { In::kMain, "pushStepTravelWalkU", How::kPercent }, { In::kMain, "pushStepTravelStumbleU", How::kPercent }, { In::kMain, "pushStepTravelRagdollU", How::kPercent }, { In::kMain, "pushStepBarStumbleNeck", How::kPercent }, { In::kMain, "pushStepBarStumbleHead", How::kPercent }, { In::kMain, "pushStepBarRagNeck", How::kPercent }, { In::kMain, "pushStepBarRagHead", How::kPercent } } },
        { "PushShoveTripLegSweep", "bPushOnlyInView", 1.f, 0.f, 1.f, false, { { In::kMain, "pushFaceGuard" } } },
        { "PushShoveTripLegSweep", "bPushInCombat", 0.f, 0.f, 1.f, false, { { In::kMain, "pushStepCombatGate", How::kFlip } } },

        { "EquipGesture", "bEquipGesture", 1.f, 0.f, 1.f, true, { { In::kIni, "Features|bEquipGestures" }, { In::kGesture, "enabled" } } },
        { "EquipGesture", "bUndressGesture", 1.f, 0.f, 1.f, false, { { In::kGesture, "undressEnabled" } } },
        { "EquipGesture", "fEquipHoldSeconds", 0.5f, 0.1f, 10.f, false, { { In::kGesture, "equipDwellS" } } },
        { "EquipGesture", "bReplaceWornPiece", 0.f, 0.f, 1.f, false, { { In::kIni, "Equip|bSlotOccupiedRefuse", How::kFlip } } },
        { "EquipGesture", "bKeepOutfit", 1.f, 0.f, 1.f, true, { { In::kIni, "Features|bOutfitGuard" } } },

        { "BodyReactions", "iSquirtStrokes", 30.f, 0.f, 1000.f, false, { { In::kMain, "sqfxSwipes" } } },
        { "BodyReactions", "iSquirtDeepHits", 5.f, 0.f, 1000.f, false, { { In::kMain, "sqfxDeepHits" } } },
        { "BodyReactions", "fSquirtSeconds", 10.f, 0.f, 60.f, false, { { In::kMain, "sqfxWindowS" } } },
        { "BodyReactions", "iClimaxStrokes", 10.f, 0.f, 1000.f, false, { { In::kMain, "hsOCum", How::kOnOff }, { In::kMain, "hsOCumPairs" } } },
        { "BodyReactions", "fClimaxSeconds", 5.f, 1.f, 60.f, false, { { In::kMain, "hsOCumWindowS" } } },
        { "BodyReactions", "bClimaxMarks", 1.f, 0.f, 1.f, false, { { In::kMain, "hsOCumMarks" } } },
        { "BodyReactions", "fClimaxEyeSeconds", 15.f, 0.f, 600.f, false, { { In::kMain, "hsOCumEyeS" } } },
        { "BodyReactions", "fClimaxMouthSeconds", 5.f, 0.f, 600.f, false, { { In::kMain, "hsOCumMouthS" } } },
        { "BodyReactions", "bSoftAfterClimax", 1.f, 0.f, 1.f, false, { { In::kMain, "hsOCumSoft" } } },
        { "BodyReactions", "fClimaxArousalDrop", 50.f, 0.f, 100.f, false, { { In::kMain, "hsOCumArousal" } } },
        { "BodyReactions", "fStaysHardSeconds", 60.f, 0.f, 3600.f, false, { { In::kMain, "genBendHoldSec" } } },
        { "BodyReactions", "bStrands", 1.f, 0.f, 1.f, false, { { In::kMain, "ostrLink" } } },
        { "BodyReactions", "bEyesClose", 1.f, 0.f, 1.f, false, { { In::kMain, "eyeShut" } } },
        { "BodyReactions", "fSpellWindPercent", 100.f, 0.f, 300.f, false, { { In::kMain, "pjAirTail", How::kPercent }, { In::kMain, "pjAirHair", How::kPercent }, { In::kMain, "pjAirCape", How::kPercent } } },

        { "BodyReactions", "fTailWindPercent", 100.f, 0.f, 300.f, false, { { In::kMain, "htWindScale", How::kPercent } } },
        { "BodyReactions", "bTailWater", 1.f, 0.f, 1.f, false, { { In::kMain, "htWater" } } },

        { "YourBody", "bYourShaftPhysics", 1.f, 0.f, 1.f, true, { { In::kMain, "hsPlayer" } } },
        { "YourBody", "bHipsFollowHand", 1.f, 0.f, 1.f, false, { { In::kMain, "hsHold" } } },
        { "YourBody", "bSolidHead", 1.f, 0.f, 1.f, false, { { In::kMain, "headBox" } } },
        { "YourBody", "bFingerBoxes", 1.f, 0.f, 1.f, false, { { In::kMain, "handBoxEnable", How::kMap, 0.f, kKeep, kKeep }, { In::kMain, "higgsSlabHalfX", How::kMap, -1.f, kKeep, kKeep }, { In::kMain, "higgsSlabHalfY", How::kMap, -1.f, kKeep, kKeep }, { In::kMain, "higgsSlabHalfZ", How::kMap, -1.f, kKeep, kKeep } } },
        { "YourBody", "iHandsInScenes", 0.f, 0.f, 2.f, false, { { In::kMain, "sceneSuspendHands", How::kMap, 1.f, 0.f, 2.f } } },

        { "Skeleton", "iBreasts", 1.f, 0.f, 2.f, true, { { In::kIni, "Features|bHavokBreast", How::kMap, 0.f, 1.f, 1.f }, { In::kIni, "Features|iBreastModel", How::kMap, kKeep, 1.f, 2.f } } },
        { "Skeleton", "bButt", 1.f, 0.f, 1.f, true, { { In::kIni, "Features|bHavokButt" } } },
        { "Skeleton", "bOpenings", 1.f, 0.f, 1.f, true, { { In::kIni, "Features|bHavokOpenings" } } },
        { "Skeleton", "bMenOpening", 1.f, 0.f, 1.f, false, { { In::kMain, "pelvHavokMen" } } },
        { "Skeleton", "bLips", 1.f, 0.f, 1.f, false, { { In::kMain, "lipHavok" } } },
        { "Skeleton", "bNPCShafts", 1.f, 0.f, 1.f, false, { { In::kMain, "hsNpc" } } },
        { "Skeleton", "bTails", 1.f, 0.f, 1.f, true, { { In::kIni, "Features|bHavokTail" } } },
        { "Skeleton", "bTouchHair", 1.f, 0.f, 1.f, true, { { In::kMain, "npcFollower" } } },
        { "Skeleton", "bHeelFix", 1.f, 0.f, 1.f, false, { { In::kMain, "heelFix" } } },
        { "Skeleton", "bCaptiveFix", 1.f, 0.f, 1.f, true, { { In::kIni, "Features|bSetDontMoveGuard" } } },

        { "PrivateWorlds", "bPrivateWorlds", 1.f, 0.f, 1.f, true, { { In::kPcwOff, "(the private worlds' gate)" }, { In::kMain, "rigWorld", How::kMap, kKeep, 1.f, kKeep }, { In::kMain, "pcwOne", How::kMap, kKeep, 2.f, kKeep }, { In::kBreast, "sbWorld", How::kMap, kKeep, 2.f, kKeep } } },
        { "PrivateWorlds", "iThreads", 0.f, 0.f, 32.f, false, { { In::kBreast, "sbPrivThreads" } } },
        { "PrivateWorlds", "bFurniture", 1.f, 0.f, 1.f, false, { { In::kMain, "rigWorldRoom", How::kMap, 0.f, 3.f, kKeep } } },
        { "PrivateWorlds", "bOtherPeople", 1.f, 0.f, 1.f, false, { { In::kMain, "pcwOthers", How::kMap, 0.f, 3.f, kKeep } } },
        { "PrivateWorlds", "bCreatures", 1.f, 0.f, 1.f, false, { { In::kMain, "pcwCreatures", How::kMap, 0.f, 2.f, kKeep } } },
        { "PrivateWorlds", "bYourBody", 1.f, 0.f, 1.f, false, { { In::kMain, "rigWorldPlayerBody", How::kMap, 0.f, 2.f, kKeep } } },

        { "Fixes", "bHiggsDropTagFix", 1.f, 0.f, 1.f, false, { { In::kMain, "higgsTagFix" } } },

        { "API", "bTouchEvents", 1.f, 0.f, 1.f, false, { { In::kMain, "apiEvents" } } },
        { "API", "iTouchNPCs", 3.f, 1.f, 8.f, false, { { In::kMain, "apiMaxActors" } } },
        { "API", "fTouchDelaySeconds", 0.25f, 0.f, 1.f, false, { { In::kMain, "apiDwellS" }, { In::kMain, "apiDwellHeadS" }, { In::kMain, "apiDwellComS" }, { In::kMain, "apiDwellSensorS" }, { In::kMain, "apiDwellTailS" } } },
        { "API", "iTouchChecksPerSecond", 4.f, 2.f, 30.f, false, { { In::kMain, "apiHz" } } },
        { "API", "bChokeSignal", 1.f, 0.f, 1.f, false, { { In::kMain, "apiChoke" } } },
        { "API", "bChokeMessage", 1.f, 0.f, 1.f, false, { { In::kMain, "apiChokeNotify" } } },
        { "API", "bTouchWord", 1.f, 0.f, 1.f, false, { { In::kMain, "apiWord" } } },

        { "Log", "bStartMessage", 1.f, 0.f, 1.f, false, { { In::kMain, "ppbCheck" } } },
        { "Log", "bDetailedLog", 0.f, 0.f, 1.f, false, { { In::kMain, "logVerbose" }, { In::kMain, "apiLog" }, { In::kMain, "hsLog", How::kMap, 0.f, 2.f, kKeep } } },
    };
    inline constexpr int kRows = static_cast<int>(std::size(kTable));

    constexpr bool IsSwitch(const Row& r) { return r.name[0] == 'b'; }
    constexpr bool IsWhole(const Row& r) { return r.name[0] == 'i'; }
    constexpr char Low(char c) { return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c; }
    constexpr bool Same(std::string_view a, std::string_view b)
    {
        if (a.size() != b.size()) return false;
        for (std::size_t i = 0; i < a.size(); ++i)
            if (Low(a[i]) != Low(b[i])) return false;
        return true;
    }
    constexpr int RowOf(std::string_view a_name)
    {
        for (int i = 0; i < kRows; ++i)
            if (Same(kTable[i].name, a_name)) return i;
        return -1;
    }

    inline constexpr int kFlat = kRows * kMaxT;
    constexpr const Target& T(int a_flat) { return kTable[a_flat / kMaxT].t[a_flat % kMaxT]; }
    constexpr const Row&    R(int a_flat) { return kTable[a_flat / kMaxT]; }
    constexpr int FlatOf(In a_in, std::string_view a_key)
    {
        for (int f = 0; f < kFlat; ++f)
            if (T(f).key && T(f).in == a_in && Same(T(f).key, a_key)) return f;
        return -1;
    }

    inline bool Give(const Target& t, float a_v, float a_under, float& a_out)
    {
        switch (t.how) {
        case How::kSame:    a_out = a_v; return true;
        case How::kFlip:    a_out = 1.f - a_v; return true;
        case How::kPercent: a_out = a_v == 100.f ? a_under : a_under * a_v / 100.f; return true;
        case How::kOnOff:   a_out = a_v > 0.f ? 1.f : 0.f; return true;
        case How::kMap: {
            const float m = a_v < 0.5f ? t.m0 : (a_v < 1.5f ? t.m1 : t.m2);
            if (m == kKeep) return false;
            a_out = m;
            return true;
        }
        }
        return false;
    }

    struct Read {
        float                    v[kRows];
        bool                     seen[kRows]{};
        bool                     there{ false };
        std::vector<std::string> notes;
        Read()
        {
            for (int i = 0; i < kRows; ++i) v[i] = kTable[i].def;
        }
        [[nodiscard]] int Found() const
        {
            int n = 0;
            for (const bool s : seen) n += s ? 1 : 0;
            return n;
        }
    };

    inline bool Changed(const Read& r, int a_row) { return r.v[a_row] != kTable[a_row].def; }

    inline bool Active(const Read& r, int a_row) { return Changed(r, a_row) || (kTable[a_row].always && (r.there || r.seen[a_row])); }

    inline std::string TextOf(std::string_view b)
    {
        const auto at = [&](std::size_t i) { return static_cast<unsigned char>(b[i]); };
        if (b.size() >= 3 && at(0) == 0xEF && at(1) == 0xBB && at(2) == 0xBF) return std::string(b.substr(3));
        const bool le = b.size() >= 2 && at(0) == 0xFF && at(1) == 0xFE, be = b.size() >= 2 && at(0) == 0xFE && at(1) == 0xFF;
        if (!le && !be) return std::string(b);
        std::string o;
        o.reserve(b.size() / 2);
        for (std::size_t i = 2; i + 1 < b.size(); i += 2) {
            const unsigned u = le ? (at(i) | (at(i + 1) << 8)) : ((at(i) << 8) | at(i + 1));
            o.push_back(u < 128u ? static_cast<char>(u) : (u == 0xA0u ? ' ' : '?'));
        }
        return o;
    }
    inline std::string_view Strip(std::string_view s)
    {
        const auto blank = [](char a_c) {
            const unsigned c = static_cast<unsigned char>(a_c);
            return c == 32u || (c >= 9u && c <= 13u) || (c >= 0x1Cu && c <= 0x1Fu) || c == 0x85u || c == 0xA0u;
        };
        while (!s.empty() && blank(s.front())) s.remove_prefix(1);
        while (!s.empty() && blank(s.back())) s.remove_suffix(1);
        return s;
    }
    inline std::string Num(float v)
    {
        char b[32];
        std::snprintf(b, sizeof b, "%g", v);
        return b;
    }
    inline std::string DefText(const Row& r) { return "default " + Num(r.def); }

    inline std::string Shown(std::string_view s)
    {
        std::string o;
        for (const char c : s.substr(0, 60)) o.push_back(c >= 32 && c < 127 ? c : '?');
        return s.size() > 60 ? o + "..." : o;
    }

    inline int ValueOf(const Row& r, std::string_view a_text, float& a_out, std::string& a_why)
    {
        std::string_view s = Strip(a_text);
        while (!s.empty() && s.front() == '"') s.remove_prefix(1);
        while (!s.empty() && s.back() == '"') s.remove_suffix(1);
        s = Strip(s);
        if (s.empty()) { a_why = "nothing behind the ="; return -1; }
        if (Same(s, "default")) return 0;
        const bool on = Same(s, "on") || Same(s, "yes") || Same(s, "true"), off = Same(s, "off") || Same(s, "no") || Same(s, "false");
        double     d  = on ? 1.0 : 0.0;
        if (!on && !off) {
            while (!s.empty() && s.back() == '%') s.remove_suffix(1);
            s = Strip(s);
            std::string t(s);
            int         digits = 0, dots = 0;
            bool        big    = false, ok = !t.empty();
            for (std::size_t i = 0; i < t.size(); ++i) {
                char& c = t[i];
                if (c == ',') c = '.';
                if (c >= '0' && c <= '9') { ++digits; big = big || (c != '0' && !dots); }
                else if (c == '.') ++dots;
                else if (!((c == '+' || c == '-') && i == 0)) ok = false;
            }
            if (!ok || !digits || dots > 1) { a_why = "not a number"; return -1; }
            const char* b = t.c_str() + (t[0] == '+' ? 1 : 0);
            const auto  e = std::from_chars(b, t.c_str() + t.size(), d);
            if (e.ec == std::errc::result_out_of_range) d = big ? (t[0] == '-' ? -1.0e30 : 1.0e30) : 0.0;
            else if (e.ec != std::errc{} || e.ptr != t.c_str() + t.size()) { a_why = "not a number"; return -1; }
        }
        if (IsSwitch(r)) {
            if (d != 0.0 && d != 1.0) a_why = "read as 1";
            a_out = d != 0.0 ? 1.f : 0.f;
            return 1;
        }
        if (IsWhole(r)) d = std::floor(d + 0.5);
        const float f = static_cast<float>(d);
        a_out         = f < r.lo ? r.lo : (f > r.hi ? r.hi : f);
        if (a_out != f) a_why = "brought to " + Num(a_out) + ", this goes from " + Num(r.lo) + " to " + Num(r.hi);
        return 1;
    }

    inline Read ReadText(std::string_view a_bytes)
    {
        Read              o;
        int               at[kRows]{};
        o.there = true;
        const std::string text = TextOf(a_bytes);
        std::size_t       p    = 0;
        const auto        note = [&](int a_n, std::string_view a_l, const std::string& a_what) { o.notes.push_back("line " + std::to_string(a_n) + " '" + Shown(a_l) + "': " + a_what); };
        for (int n = 1; p <= text.size(); ++n) {
            std::size_t e = p;
            while (e < text.size() && text[e] != '\r' && text[e] != '\n') ++e;
            std::string_view l(text.data() + p, e - p);
            p = e + ((e + 1 < text.size() && text[e] == '\r' && text[e + 1] == '\n') ? 2 : 1);
            if (const auto c = l.find_first_of(";#"); c != std::string_view::npos) l = l.substr(0, c);
            l = Strip(l);
            if (l.empty() || l[0] == '[') continue;
            const auto q = l.find('=');
            if (q == std::string_view::npos) { note(n, l, "no = in it, so it does nothing"); continue; }
            const int i = RowOf(Strip(l.substr(0, q)));
            if (i < 0) { note(n, l, "PPB has no setting of this name, so it does nothing"); continue; }
            if (o.seen[i]) note(n, l, "this name stands in line " + std::to_string(at[i]) + " too: this one counts");
            std::string why;
            float       v = 0.f;
            const int   k = ValueOf(kTable[i], l.substr(q + 1), v, why);
            o.seen[i] = true;
            at[i]     = n;
            o.v[i]    = k > 0 ? v : kTable[i].def;
            if (k < 0) note(n, l, why + " - " + DefText(kTable[i]));
            else if (!why.empty()) note(n, l, why);
        }
        return o;
    }

    inline Read Over(const Read& a_base, const Read& a_top)
    {
        Read o = a_base;
        for (int i = 0; i < kRows; ++i)
            if (a_top.seen[i]) { o.seen[i] = true; o.v[i] = a_top.v[i]; }
        return o;
    }

    inline bool SameRun(const Read& a, const Read& b)
    {
        for (int i = 0; i < kRows; ++i) {
            const bool x = Active(a, i), y = Active(b, i);
            if (x != y || (x && a.v[i] != b.v[i])) return false;
        }
        return true;
    }

    inline bool Effective(const Read& r, int a_flat, float a_under, float& a_out)
    {
        a_out         = a_under;
        const int row = a_flat / kMaxT;
        return Active(r, row) && Give(T(a_flat), r.v[row], a_under, a_out);
    }

    inline constexpr const char* kChoiceDir = "Data/SKSE/Plugins/PPB/Choices";
    constexpr bool SectionKnown(std::string_view a_s)
    {
        for (const Row& r : kTable)
            if (Same(r.section, a_s)) return true;
        return false;
    }

    constexpr bool IsChoiceName(std::string_view a_n) { return a_n.size() > 4 && Same(a_n.substr(a_n.size() - 4), ".ini"); }

    constexpr bool ChoiceBefore(std::string_view a, std::string_view b)
    {
        const std::size_t n = a.size() < b.size() ? a.size() : b.size();
        for (std::size_t i = 0; i < n; ++i)
            if (Low(a[i]) != Low(b[i])) return static_cast<unsigned char>(Low(a[i])) < static_cast<unsigned char>(Low(b[i]));
        if (a.size() != b.size()) return a.size() < b.size();
        return a < b;
    }
    struct Choice {
        Read                     r;
        std::vector<std::string> notes;
    };

    inline bool ExactOf(const Row& r, std::string_view a_text, float& a_out, std::string& a_why)
    {
        std::string why;
        const int   k = ValueOf(r, a_text, a_out, why);
        if (k < 0) { a_why = why; return false; }
        if (k == 0) { a_why = "the word default is no value in a choice file"; return false; }
        if (!why.empty()) { a_why = why; return false; }
        if (IsWhole(r)) {
            float       raw = 0.f;
            std::string w2;
            if (ValueOf(Row{ "", "fRaw", 0.f, -1.0e30f, 1.0e30f, false, {} }, a_text, raw, w2) > 0 && raw != std::floor(raw)) { a_why = "a whole number, without a fraction"; return false; }
        }
        return true;
    }

    inline Choice ReadChoice(std::string_view a_bytes)
    {
        Choice            o;
        int               at[kRows]{};
        const std::string text = TextOf(a_bytes);
        std::size_t       p    = 0;
        std::string       sec;
        const auto        note = [&](int a_n, std::string_view a_l, const std::string& a_what) { o.notes.push_back("line " + std::to_string(a_n) + " '" + Shown(a_l) + "': " + a_what); };
        for (int n = 1; p <= text.size(); ++n) {
            std::size_t e = p;
            while (e < text.size() && text[e] != '\r' && text[e] != '\n') ++e;
            std::string_view l(text.data() + p, e - p);
            p = e + ((e + 1 < text.size() && text[e] == '\r' && text[e + 1] == '\n') ? 2 : 1);
            if (const auto c = l.find_first_of(";#"); c != std::string_view::npos) l = l.substr(0, c);
            l = Strip(l);
            if (l.empty()) continue;
            if (l[0] == '[') {
                sec.clear();
                const auto close = l.find(']');
                if (close == std::string_view::npos) note(n, l, "no ] in it - ignored");
                else if (const auto s = Strip(l.substr(1, close - 1)); !SectionKnown(s)) note(n, l, "PPB has no section of this name - ignored (the lines below it are read by their names)");
                else sec = std::string(s);
                continue;
            }
            const auto q = l.find('=');
            if (q == std::string_view::npos) { note(n, l, "no = in it - ignored"); continue; }
            const int i = RowOf(Strip(l.substr(0, q)));
            if (i < 0) { note(n, l, "PPB has no setting of this name - ignored"); continue; }
            std::string why;
            float       v = 0.f;
            if (!ExactOf(kTable[i], l.substr(q + 1), v, why)) { note(n, l, why + " - ignored"); continue; }
            if (!sec.empty() && !Same(sec, kTable[i].section)) note(n, l, "it stands under [" + sec + "], its place is [" + kTable[i].section + "] - read by its name");
            if (o.r.seen[i]) note(n, l, "this name stands in line " + std::to_string(at[i]) + " too: this one counts");
            o.r.seen[i] = true;
            o.r.v[i]    = v;
            at[i]       = n;
        }
        return o;
    }
    struct ChoiceFile {
        std::string name;
        bool        read{ true };
        Choice      c;
    };
    struct ChoiceSet {
        Read                     r;
        int                      from[kRows];
        std::vector<std::string> notes;
        ChoiceSet()
        {
            for (int& f : from) f = -1;
        }
    };

    inline ChoiceSet MergeChoices(const std::vector<ChoiceFile>& a_files)
    {
        ChoiceSet o;
        for (int i = 0; i < kRows; ++i) {
            std::string who;
            int         n = 0;
            for (int k = 0; k < static_cast<int>(a_files.size()); ++k) {
                const ChoiceFile& f = a_files[k];
                if (!f.read || !f.c.r.seen[i]) continue;
                who += std::string(n ? ", '" : "'") + f.name + "' says " + Num(f.c.r.v[i]);
                ++n;
                o.r.seen[i] = true;
                o.r.v[i]    = f.c.r.v[i];
                o.from[i]   = k;
            }
            if (n > 1) o.notes.push_back(std::string(kTable[i].name) + " is in " + std::to_string(n) + " choice files: " + who + " - '" + a_files[o.from[i]].name + "' counts (the later one)");
        }
        return o;
    }

    inline Read Under(const Read& a_choices, const Read& a_his)
    {
        Read o = a_his;
        for (int i = 0; i < kRows; ++i)
            if (a_choices.seen[i] && !a_his.seen[i]) { o.seen[i] = true; o.v[i] = a_choices.v[i]; }
        return o;
    }

    inline std::vector<std::string> ChoiceReceipt(const std::vector<ChoiceFile>& a_files, const ChoiceSet& a_set, const Read& a_his)
    {
        std::vector<std::string> o;
        if (a_files.empty()) { o.push_back(std::string("choice files: none in ") + kChoiceDir); return o; }
        for (const ChoiceFile& f : a_files) {
            if (!f.read) { o.push_back("choice file '" + f.name + "' could not be read - ignored"); continue; }
            std::string s;
            for (int i = 0; i < kRows; ++i)
                if (f.c.r.seen[i]) s += (s.empty() ? "" : ", ") + std::string(kTable[i].name) + " = " + Num(f.c.r.v[i]);
            o.push_back("choice file '" + f.name + "': " + (s.empty() ? std::string("nothing PPB can use in it") : s));
            for (const auto& n : f.c.notes) o.push_back("choice file '" + f.name + "' " + n);
        }
        for (const auto& n : a_set.notes) o.push_back(n);
        for (int i = 0; i < kRows; ++i)
            if (a_set.r.seen[i] && a_his.seen[i] && a_set.from[i] >= 0)
                o.push_back(std::string(kTable[i].name) + ": PPB_Settings.ini's own line (" + kTable[i].name + " = " + Num(a_his.v[i]) + ") wins over the choice file '" + a_files[a_set.from[i]].name + "' (" +
                            kTable[i].name + " = " + Num(a_set.r.v[i]) + ")");
        return o;
    }

    inline std::vector<std::string> ChoiceCheckLines(const std::vector<ChoiceFile>& a_files, const ChoiceSet& a_set, const Read& a_his)
    {
        std::vector<std::string> o;
        if (a_files.empty()) { o.push_back(std::string("Choice files (") + kChoiceDir + "): none"); return o; }
        o.push_back(std::string("Choice files (") + kChoiceDir + ", read in this order, a later one wins): " + std::to_string(a_files.size()));
        for (int k = 0; k < static_cast<int>(a_files.size()); ++k) {
            const ChoiceFile& f = a_files[k];
            if (!f.read) { o.push_back("  " + f.name + ": could not be read"); continue; }
            std::string s;
            for (int i = 0; i < kRows; ++i) {
                if (!f.c.r.seen[i]) continue;
                std::string w = std::string(kTable[i].name) + " = " + Num(f.c.r.v[i]);
                if (a_his.seen[i]) w += " (your PPB_Settings.ini line runs instead: " + Num(a_his.v[i]) + ")";
                else if (a_set.from[i] != k && a_set.from[i] >= 0) w += " ('" + a_files[a_set.from[i]].name + "' comes later and counts)";
                s += (s.empty() ? "" : ", ") + w;
            }
            o.push_back("  " + f.name + ": " + (s.empty() ? std::string("nothing PPB can use in it") : s) + (f.c.notes.empty() ? std::string() : " | " + std::to_string(f.c.notes.size()) + " line(s) noted in PPB.log"));
        }
        return o;
    }

    constexpr bool Holds(std::string_view a_s, std::string_view a_low)
    {
        for (std::size_t i = 0; i + a_low.size() <= a_s.size(); ++i)
            if (Same(a_s.substr(i, a_low.size()), a_low)) return true;
        return false;
    }
    constexpr bool GuardWord(std::string_view a_s)
    {
        for (const std::string_view w : { "child", "kid", "young", "teen", "minor", "adult", "ageguard", "agetest", "ageverdict", "exclude", "mannequin", "nochild", "isrecord" })
            if (Holds(a_s, w)) return true;
        return false;
    }
    constexpr bool TableClean()
    {
        for (const Row& r : kTable) {
            if (GuardWord(r.name) || GuardWord(r.section)) return false;
            for (const Target& t : r.t)
                if (t.key && GuardWord(t.key)) return false;
        }
        return true;
    }
    static_assert(TableClean(), "PPB_Settings.ini: a row or a target names the child guard. It is SEALED: no setting may ever reach it (00_CHILD_GUARD_SEALED.md)");
    constexpr bool TableSound()
    {
        for (int i = 0; i < kRows; ++i) {
            const Row& r = kTable[i];
            if (!(r.name[0] == 'b' || r.name[0] == 'i' || r.name[0] == 'f') || !r.t[0].key || r.def < r.lo || r.def > r.hi) return false;
            for (int k = 0; k < i; ++k)
                if (Same(kTable[k].name, r.name)) return false;
        }
        for (int a = 0; a < kFlat; ++a)
            for (int b = 0; T(a).key && b < a; ++b)
                if (T(b).key && Same(T(a).key, T(b).key)) return false;
        return true;
    }
    static_assert(TableSound(), "PPB_Settings.ini: a name or a key stands in the table twice, or a default is outside its range");
}
