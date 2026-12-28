// TouchBook.h - rules and helpers without a Havok body of their own
#pragma once

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace TouchBook {

    enum State : int { kNone = 0, kSoft = 1, kRising = 2, kHard = 3 };
    inline const char* Word(int a_state) { return a_state == kSoft ? "soft" : a_state == kRising ? "rising" : a_state == kHard ? "hard" : "none"; }

    inline int StateStep(int a_was, bool a_oneBody, int a_level, float a_erect) {
        if (a_oneBody) return kHard;
        if (a_level >= 1 || a_erect >= 0.5f) return kRising;
        return a_was >= kRising && !(a_level <= 0 && a_erect <= 0.3f) ? kRising : kSoft;
    }
    struct Shaft {
        std::uint32_t id{ 0 };
        int           state{ kNone };
        int           level{ -1 };
        int           saidLevel{ -1 };
        std::uint64_t missMs{ 0 };
        bool          here{ false }, missing{ false };
    };
    struct ShaftEvent {
        std::uint32_t id{ 0 };
        int           now{ kNone }, was{ kNone }, level{ -1 };
        const char*   why{ "" };
    };
    class Shafts {
    public:
        std::vector<Shaft> rows;
        Shaft* Find(std::uint32_t a_id) {
            for (auto& r : rows) if (r.id == a_id) return &r;
            return nullptr;
        }
        int  StateOf(std::uint32_t a_id) { const Shaft* r = Find(a_id); return r ? r->state : kNone; }
        void Begin() { for (auto& r : rows) r.here = false; }
        void Here(std::uint32_t a_id) {
            if (Shaft* r = Find(a_id)) { r->here = true; r->missing = false; }
        }
        bool See(std::uint32_t a_id, int a_state, int a_level, ShaftEvent& o) {
            Shaft* r = Find(a_id);
            if (!r) {
                Shaft n;
                n.id    = a_id;
                n.state = a_state;
                n.level = n.saidLevel = a_level;
                n.here  = true;
                rows.push_back(n);
                o = ShaftEvent{ a_id, a_state, kNone, a_level, "up" };
                return true;
            }
            r->here    = true;
            r->missing = false;
            r->level   = a_level;
            if (r->state == a_state) return false;
            o            = ShaftEvent{ a_id, a_state, r->state, a_level, a_level != r->saidLevel ? "level" : "length" };
            r->state     = a_state;
            r->saidLevel = a_level;
            return true;
        }
        template <class F>
        void End(std::uint64_t a_nowMs, double a_keepMs, F&& a_none) {
            for (std::size_t i = 0; i < rows.size();) {
                Shaft& r = rows[i];
                if (r.here) { ++i; continue; }
                if (!r.missing) { r.missing = true; r.missMs = a_nowMs; }
                if (static_cast<double>(a_nowMs - r.missMs) < a_keepMs) { ++i; continue; }
                const Shaft gone = r;
                rows.erase(rows.begin() + static_cast<std::ptrdiff_t>(i));
                a_none(gone);
            }
        }
    };

    inline std::string ShaftText(int a_now, int a_was, int a_level, const char* a_why, std::uint32_t a_id) {
        char b[96];
        std::snprintf(b, sizeof b, "%s|%s|%d|%s|%08X", Word(a_now), Word(a_was), a_level, a_why, a_id);
        return b;
    }

    enum Fate : int {
        kNotYet = 0,
        kOut    = 1,
        kFlies  = 2,
        kDown   = 3,
        kHeld   = 4,
        kLost   = 5
    };
    struct Spurt {
        int           fate{ kNotYet };
        std::uint32_t in{ 0 };
        const char*   inWord{ nullptr };
        std::uint32_t who{ 0 };
        const char*   where{ "unseen" };
        char          side{ 'C' };
        bool          inside{ false }, onHer{ false };
    };
    struct Book {
        static constexpr int kMax = 16;
        bool          open{ false };
        std::uint64_t fire{ 0 };
        int           planned{ 0 };
        Spurt         s[kMax + 1]{};

        bool Is(int i) const { return open && i >= 1 && i <= planned; }
        void Open(std::uint64_t a_fire, int a_planned) {
            *this   = Book{};
            open    = true;
            fire    = a_fire;
            planned = a_planned < 0 ? 0 : (a_planned > kMax ? kMax : a_planned);
        }
        void Out(int i, std::uint32_t a_in, const char* a_inWord) { if (Is(i)) { s[i].fate = kOut; s[i].in = a_inWord ? a_in : 0u; s[i].inWord = a_inWord; } }
        void Held(int i) { if (Is(i)) s[i].fate = kHeld; }
        void Lost(int i) { if (Is(i)) s[i].fate = kLost; }
        int  Born() {
            for (int i = 1; open && i <= planned; ++i)
                if (s[i].fate == kOut) { s[i].fate = kFlies; return i; }
            return 0;
        }
        int  Newest() const {
            for (int i = open ? planned : 0; i >= 1; --i)
                if (s[i].fate == kOut || s[i].fate == kFlies || s[i].fate == kDown) return i;
            return 0;
        }
        bool Told(int i) const { return Is(i) && s[i].onHer; }
        void Land(int i, std::uint32_t a_who, const char* a_where, char a_side, bool a_inside) {
            if (!Is(i) || s[i].onHer) return;
            s[i].fate   = kDown;
            s[i].who    = a_who;
            s[i].where  = a_where;
            s[i].side   = a_side;
            s[i].inside = a_inside;
            s[i].onHer  = true;
        }
        void Gone(int i, std::uint32_t a_who, const char* a_where) {
            if (!Is(i) || s[i].onHer) return;
            s[i].fate  = kDown;
            s[i].who   = a_who;
            s[i].where = a_where;
        }
        bool Waits() const { for (int i = 1; open && i <= planned; ++i) if (s[i].fate == kOut || s[i].fate == kFlies) return true; return false; }
        bool Tried() const { for (int i = 1; i <= planned; ++i) if (s[i].fate == kNotYet) return false; return true; }
        bool HeldSoFar() const {
            bool held = false;
            for (int i = 1; i <= planned; ++i) {
                if (s[i].fate == kOut || s[i].fate == kFlies || s[i].fate == kDown) return false;
                held = held || s[i].fate == kHeld;
            }
            return held;
        }
        bool NoneLetOut() const { return HeldSoFar() && Tried(); }

        template <class F>
        std::string List(F&& a_name, int& o_onHer) const {
            std::string t;
            o_onHer = 0;
            for (int i = 1; i <= planned; ++i) {
                const Spurt& x = s[i];
                if (x.fate == kNotYet) continue;
                const bool who = x.who != 0u, ok = who && a_name(x.who);
                const bool her = ok && x.onHer;
                char       b[96];
                std::snprintf(b, sizeof b, "%s%d:%08X:%s:%c:%d", t.empty() ? "" : ";", i, ok ? x.who : 0u, who && !ok ? "ground" : x.where, her ? x.side : 'C', her && x.inside ? 1 : 0);
                t += b;
                o_onHer += her ? 1 : 0;
            }
            return t;
        }
    };

    inline std::string FireText(char a_hand, const char* a_inWord, std::uint32_t a_her, std::uint64_t a_fire) {
        char b[96];
        std::snprintf(b, sizeof b, "spurts|%c|%s|%08X|%llu", a_hand, a_inWord ? a_inWord : "none", a_inWord ? a_her : 0u, static_cast<unsigned long long>(a_fire));
        return b;
    }

    struct AreaPart { int area, part; };
    inline AreaPart Numbers(const char* a_w, bool a_inside, bool a_lower) {
        struct Row { const char* w; int area, part, in; };
        static constexpr Row k[] = {
            { "mouth", 3, 1, 2 },      { "vagina", 16, 22, 23 },     { "anus", 17, 25, 26 },  { "breast", 8, 15, 15 }, { "butt", 14, 18, 18 }, { "belly", 10, 0, 0 },
            { "lower back", 11, 0, 0 }, { "face", 2, 0, 0 },         { "eye", 2, 8, 8 },      { "head", 1, 0, 0 },     { "neck", 4, 0, 0 },    { "chest", 7, 0, 0 },
            { "upper back", 9, 0, 0 }, { "hand", 23, 0, 0 },         { "foot", 28, 0, 0 } };
        if (!a_w) return { 0, 0 };
        if (std::strcmp(a_w, "arm") == 0) return { a_lower ? 21 : 20, 0 };
        if (std::strcmp(a_w, "leg") == 0) return { a_lower ? 26 : 24, 0 };
        for (const auto& r : k)
            if (std::strcmp(a_w, r.w) == 0) return { r.area, a_inside ? r.in : r.part };
        return { 0, 0 };
    }

    inline std::string HitText(const char* a_where, char a_side, bool a_lower, int a_spurt, std::uint64_t a_fire, bool a_inside) {
        const AreaPart n = Numbers(a_where, a_inside, a_lower);
        char           b[128];
        std::snprintf(b, sizeof b, "%s|%c|%d|%d|%d|%llu|%d", a_where, a_side, n.area, n.part, a_spurt, static_cast<unsigned long long>(a_fire), a_inside ? 1 : 0);
        return b;
    }

    inline std::string DoneText(std::uint64_t a_fire, const char* a_why, int a_planned, const std::string& a_list) {
        char b[64];
        std::snprintf(b, sizeof b, "%llu|%s|%d|", static_cast<unsigned long long>(a_fire), a_why, a_planned);
        return b + a_list;
    }
}
