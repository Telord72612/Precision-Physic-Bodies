// PpbCheckRule.h - rules and helpers without a Havok body of their own
#pragma once

#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

namespace PpbCheckRule {

    inline constexpr int kScreenWords = 14;
    inline int Words(const std::string& a_s) {
        int  n  = 0;
        bool in = false;
        for (const char c : a_s) {
            const bool sp = c == ' ' || c == '\n' || c == '\t';
            if (!sp && !in) ++n;
            in = !sp;
        }
        return n;
    }

    inline std::string BuildText(unsigned a_build) {
        char s[40];
        const unsigned beta = a_build % 100u;
        if (beta) std::snprintf(s, sizeof s, "%u.%u.%u beta %u", a_build / 1000000u, a_build / 10000u % 100u, a_build / 100u % 100u, beta);
        else std::snprintf(s, sizeof s, "%u.%u.%u", a_build / 1000000u, a_build / 10000u % 100u, a_build / 100u % 100u);
        return s;
    }

    struct Reader {
        const std::uint8_t* p;
        std::size_t         n, at{ 0 };
        bool                ok{ true };
        bool Need(std::size_t a_k) { return ok = ok && a_k <= n - at; }
        template <class T>
        T Get() {
            T v{};
            if (Need(sizeof(T))) { std::memcpy(&v, p + at, sizeof(T)); at += sizeof(T); }
            return v;
        }
        void        Skip(std::size_t a_k) { if (Need(a_k)) at += a_k; }
        std::string Text(std::size_t a_k) {
            std::string s;
            if (Need(a_k)) { s.assign(reinterpret_cast<const char*>(p + at), a_k); at += a_k; }
            return s;
        }
    };
    inline bool ReadNifLists(const std::uint8_t* a_p, std::size_t a_n, std::vector<int>& a_lists) {
        a_lists.clear();
        static constexpr char kHead[] = "Gamebryo File Format, Version 20.2.0.7\n";
        constexpr std::size_t kH = sizeof(kHead) - 1;
        if (!a_p || a_n < kH || std::memcmp(a_p, kHead, kH) != 0) return false;
        Reader r{ a_p, a_n, kH };
        if (r.Get<std::uint32_t>() != 0x14020007u || r.Get<std::uint8_t>() != 1u) return false;
        r.Skip(4);
        const std::uint32_t blocks = r.Get<std::uint32_t>();
        r.Skip(4);
        for (int i = 0; i < 3; ++i) r.Skip(r.Get<std::uint8_t>());
        const std::uint16_t types = r.Get<std::uint16_t>();
        int                 list  = -1;
        for (int i = 0; i < types && r.ok; ++i) {
            const std::uint32_t k = r.Get<std::uint32_t>();
            if (r.Text(k) == "bhkListShape") list = i;
        }
        if (!r.ok || blocks > a_n) return false;
        std::vector<std::uint16_t> kind(blocks);
        std::vector<std::uint32_t> size(blocks);
        for (auto& k : kind) k = r.Get<std::uint16_t>();
        for (auto& s : size) s = r.Get<std::uint32_t>();
        const std::uint32_t strings = r.Get<std::uint32_t>();
        r.Skip(4);
        for (std::uint32_t i = 0; i < strings && r.ok; ++i) r.Skip(r.Get<std::uint32_t>());
        r.Skip(static_cast<std::size_t>(r.Get<std::uint32_t>()) * 4u);
        for (std::uint32_t i = 0; i < blocks && r.ok; ++i) {
            const std::size_t next = r.at + size[i];
            if (kind[i] == list && list >= 0) {
                if (size[i] < 4u) return false;
                a_lists.push_back(static_cast<int>(r.Get<std::uint32_t>()));
            }
            if (!r.ok || next > a_n) return false;
            r.at = next;
        }
        return r.ok;
    }

    inline bool ListsHold(std::vector<int> a_file, const std::vector<int>& a_kind) {
        if (a_kind.empty()) return false;
        for (const int k : a_kind) {
            bool found = false;
            for (int& f : a_file)
                if (f == k) { f = -1; found = true; break; }
            if (!found) return false;
        }
        return true;
    }

    template <class Rule, std::size_t N>
    std::vector<int> RulesOf(const Rule (&a_rules)[N], const std::string& a_path) {
        std::string p = "\\";
        for (const char c : a_path) p += c == '/' ? '\\' : static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        const auto ends = [&p](const char* s, std::size_t n) { return p.size() >= n && p.compare(p.size() - n, n, s) == 0; };
        std::size_t best = 0;
        for (const Rule& r : a_rules)
            if (const std::size_t n = std::strlen(r.suffix); n > best && ends(r.suffix, n)) best = n;
        std::vector<int> o;
        for (std::size_t i = 0; best && i < N; ++i)
            if (std::strlen(a_rules[i].suffix) == best && ends(a_rules[i].suffix, best)) o.push_back(static_cast<int>(i));
        return o;
    }
    enum class Skel : int { kRight = 0, kOlder, kOther, kMissing };
    struct Kind { std::vector<int> lists; bool older{ false }; };

    inline Skel FileState(const std::vector<int>& a_file, const std::vector<std::vector<int>>& a_own, const std::vector<Kind>& a_all) {
        bool older = false, right = false;
        for (const auto& k : a_all)
            if (ListsHold(a_file, k.lists)) (k.older ? older : right) = true;
        if (a_own.empty()) return right ? Skel::kRight : older ? Skel::kOlder : Skel::kOther;
        if (ListsHold(a_file, a_own.front())) return Skel::kRight;
        for (const auto& l : a_own) older = older || ListsHold(a_file, l);
        return right || older ? Skel::kOlder : Skel::kOther;
    }

    inline bool ReadPexNames(const std::uint8_t* a_p, std::size_t a_n, std::vector<std::string>& a_names) {
        a_names.clear();
        Reader     r{ a_p, a_n };
        const auto u16 = [&r] { const std::uint16_t v = r.Get<std::uint16_t>(); return static_cast<std::uint16_t>((v >> 8) | (v << 8)); };
        if (!a_p || a_n < 20) return false;
        if (u16() != 0xFA57u || u16() != 0xC0DEu) return false;
        r.Skip(2 + 2 + 8);
        for (int i = 0; i < 3; ++i) r.Skip(u16());
        const int n = u16();
        for (int i = 0; i < n && r.ok; ++i) a_names.push_back(r.Text(u16()));
        return r.ok && n > 0;
    }
    inline bool SameWord(const std::string& a, const char* b) {
        const std::size_t n = std::strlen(b);
        if (a.size() != n) return false;
        for (std::size_t i = 0; i < n; ++i)
            if (std::tolower(static_cast<unsigned char>(a[i])) != std::tolower(static_cast<unsigned char>(b[i]))) return false;
        return true;
    }
    inline bool Knows(const std::vector<std::string>& a_names, const char* a_fn) {
        for (const auto& s : a_names)
            if (SameWord(s, a_fn)) return true;
        return false;
    }

    enum class Mod : int { kAbsent = 0, kSilent  , kOk };
    struct ModFact { Mod a{ Mod::kAbsent }; unsigned build{ 0 }; };
    struct HookFact { const char* what; const char* loses; bool needed; bool in; };
    struct SkelFile { std::string path; int races{ 0 }; Skel state{ Skel::kRight }; int women{ 0 }, men{ 0 }; };
    struct FileFact { const char* name; const char* loses; bool there; };
    enum class Script : int { kRight = 0, kMissing, kOlder, kUnread };
    struct ScriptFact { const char* name; const char* loses; Script state{ Script::kRight }; std::string lacks; };

    enum class Map : int { kRight = 0, kOlderUsed, kNone };
    struct SoftFact {
        bool asked{ false };
        bool boneLimit{ true };
        Map  breast{ Map::kRight }, butt{ Map::kRight }, openings{ Map::kRight };
        std::string tied;
    };
    enum class Pcw : int { kNotYet = 0, kOn, kOff, kUnchecked  , kByYou   };
    struct Facts {
        std::string             ppb;
        ModFact                 higgs, planck, vrik, skee;
        bool                    higgsSeats{ false };
        bool                    library{ true };
        std::vector<HookFact>   hooks;
        bool                    tables{ true };
        int                     wcKindsOff{ 0 };
        bool                    mapThere{ true };
        int                     races{ 0 };
        int                     racesFirst{ -1 };
        std::vector<SkelFile>   skel;
        std::vector<FileFact>   files;
        std::vector<ScriptFact> scripts;
        bool                    plugin{ true };
        SoftFact                soft;
        Pcw                     pcw{ Pcw::kNotYet };
        std::string             pcwWhy;
        std::vector<std::string> byYou;
        std::vector<std::string> skelSkipped;
    };
    inline constexpr unsigned kHiggsSettings = 1100400;

    enum class Grade : int { kNeeded = 0, kPart };
    struct Line { Grade grade; std::string text; };
    struct Verdict {
        std::vector<Line> lines;
        int               needed{ 0 }, parts{ 0 };
        std::string       screen;
        bool              onlyBoneLimit{ false };
        std::string       mods;
        std::string       head;
    };
    inline std::string Num(int a_n) { return std::to_string(a_n); }
    inline Verdict Judge(const Facts& f) {
        Verdict v;
        std::vector<Line> parts;
        const auto need = [&](const std::string& a_t, const char* a_screen) {
            v.lines.push_back({ Grade::kNeeded, a_t });
            ++v.needed;
            if (v.screen.empty() && a_screen) v.screen = a_screen;
        };
        const auto part = [&](const std::string& a_t) { parts.push_back({ Grade::kPart, a_t }); ++v.parts; };
        std::string shown;
        const auto  show = [&](const char* a_t) { if (shown.empty()) shown = a_t; };

        const bool noH = f.higgs.a == Mod::kAbsent, noP = f.planck.a == Mod::kAbsent;
        if (noH) need("HIGGS is missing: PPB gets no hands and no frame of its own", noP ? "PPB: HIGGS and PLANCK are missing. PPB cannot work." : "PPB: HIGGS is missing. PPB cannot work.");
        if (noP) need("PLANCK is missing: nobody's body is driven, so nobody can be touched or pushed", "PPB: PLANCK is missing. PPB cannot work.");
        if (!noH && (f.higgs.a == Mod::kSilent || !f.higgsSeats)) need("HIGGS is loaded but did not answer PPB (a very old or damaged HIGGS)", "PPB: HIGGS did not answer. Update HIGGS. PPB cannot work.");
        else if (f.higgs.a == Mod::kOk && f.higgs.build < kHiggsSettings) part("an old HIGGS (" + BuildText(f.higgs.build) + "): your hand closes near a body, and two physics steps per frame cannot be held. Update HIGGS to 1.10.4 or newer");
        if (f.planck.a == Mod::kSilent) part("PLANCK is loaded but did not answer PPB (older than 0.7.1?): PPB cannot let go of a body that loses its head or a limb. Update PLANCK");

        for (const auto& h : f.hooks)
            if (!h.in && h.needed) need(std::string("the hook '") + h.what + "' is not in the game: " + h.loses, "PPB could not hook the game. PPB cannot work. See PPB.log.");

        if (!f.tables) need("the capsule tables inside PPB.dll do not fit together (a damaged PPB.dll)", "PPB: PPB.dll is damaged. Install PPB again.");

        int right = 0, allW = 0, allM = 0, badW = 0, badM = 0, offW = 0, offM = 0;
        for (const auto& s : f.skel) {
            allW += s.women;
            allM += s.men;
            if (s.state == Skel::kRight) { ++right; continue; }
            offW += s.women;
            offM += s.men;
            if (s.state != Skel::kOlder) { badW += s.women; badM += s.men; }
        }
        if (f.races <= 0) {
            if (!f.mapThere) need("PPB_Skeletons_Added_Race.ini is missing: nobody gets a PPB skeleton", "PPB: its skeleton list is missing. Install PPB again.");
            else need("no race wears a PPB skeleton: PPB does nothing on anybody", "PPB: nobody has a PPB skeleton. Install PPB again.");
        }
        const auto half = [](int a, int b) { return a > 0 && 2 * a >= b; };
        for (const auto& s : f.skel) {
            if (s.state == Skel::kRight) continue;
            const auto        hit = [&](int w, int m) { return (s.women && half(w, allW)) || (s.men && half(m, allM)); };
            const std::string on  = " (" + std::string(s.women && !s.men ? "the women of " : s.men && !s.women ? "the men of " : "") + Num(s.races) + " race(s)): meshes\\" + s.path;
            if (s.state == Skel::kOlder) {
                part("a skeleton file is an OLDER PPB's - an old PPB or another mod still carries it: fewer parts work on them" + on);
                if (hit(offW, offM)) show("PPB: an older PPB's skeleton files are in use. Remove the old PPB.");
            } else if (s.state == Skel::kMissing) {
                if (hit(badW, badM)) need("a skeleton file is missing" + on, "PPB: its skeleton files are missing. Install PPB again.");
                else part("the race list names a skeleton file that is not there" + on);
            } else if (hit(badW, badM)) need("a skeleton file is not PPB's - another mod replaces it: PPB does nothing on them" + on, "PPB: another mod replaces PPB's skeleton files. Let PPB's files win.");
            else part("a skeleton file is not PPB's - another mod replaces it: PPB does nothing on them" + on);
        }
        if (f.racesFirst > 0 && f.races > 0 && f.races < f.racesFirst) part(Num(f.racesFirst - f.races) + " race(s) lost their PPB skeleton after the game's start: another mod gave them its own");

        for (const auto& h : f.hooks)
            if (!h.in && !h.needed) part(std::string("the hook '") + h.what + "' is not in the game: " + h.loses);
        if (f.wcKindsOff > 0) part(Num(f.wcKindsOff) + " skeleton kind(s) use the older World Colliders: hair and clothes lie less well on them");
        if (f.vrik.a != Mod::kOk) part(std::string(f.vrik.a == Mod::kAbsent ? "VRIK is missing" : "VRIK did not answer PPB") + ": PPB cannot tell a finger from a palm or a fist");
        if (f.skee.a != Mod::kOk) part(std::string(f.skee.a == Mod::kAbsent ? "RaceMenu VR (skeevr.dll) is missing" : "RaceMenu VR did not answer PPB") + ": body shapes made with OBody or RaceMenu sliders are not followed");
        if (!f.library) part("the VR Address Library's file was not found where PPB looks (version-1-4-15-0.csv): some mods will not start");
        for (const auto& x : f.files)
            if (!x.there) part(std::string(x.name) + " is missing: " + x.loses);
        for (const auto& s : f.scripts) {
            if (s.state == Script::kRight) continue;
            part(std::string(s.name) + (s.state == Script::kMissing ? " is missing" : (s.state == Script::kOlder ? " is an older one (it does not know " + s.lacks + ") - another mod or an old PPB replaces it" : " could not be read")) + ": " + s.loses);
        }
        if (!f.plugin) part("Precision Physic Bodies.esp is not in the load order: what a hand gesture puts on an NPC may come off again");
        if (f.soft.asked) {
            const auto map = [&](const char* a_n, Map m, const char* a_none, const char* a_older) {
                if (m == Map::kRight) return;
                part(std::string("PPB is not installed completely, PPB\\OwnSkin\\") + a_n + " is missing or damaged: " + (m == Map::kNone ? a_none : a_older));
                show("PPB is not installed completely: a body map is missing. Install PPB again.");
            };
            map("breast_ppb_6810k.ppbmap", f.soft.breast, "PPB's own breast, butt and opening bones go on nobody", "an older map is used");
            map("butt_ppb_v5.ppbmap", f.soft.butt, "PPB's own breast and butt bones go on nobody", "the butt uses an older map");
            map("orifice_outer.ppbmap", f.soft.openings, "the Havok openings are off", "an older map is used");
            if (!f.soft.boneLimit) {
                part("Bone Limit Extender (skyrimbonelimitfix.dll) is missing: PPB's own breast, butt and opening bones go on nobody. Breasts and butt move on their old bones, the Havok openings are off");
                if (shown.empty()) { shown = "PPB: Bone Limit Extender is missing. The soft body parts need it."; v.onlyBoneLimit = true; }
            }
        }
        if (v.screen.empty()) v.screen = shown;
        else v.onlyBoneLimit = false;
        if (f.pcw == Pcw::kOff) part("private physics is off (" + f.pcwWhy + "): breasts, hair and clothes run in the game's own world. Type pcwcheck in the console to try again");
        v.lines.insert(v.lines.end(), parts.begin(), parts.end());

        const auto mod = [](const char* a_n, const ModFact& m, bool a_build) {
            return std::string(a_n) + (m.a == Mod::kAbsent ? " MISSING" : (m.a == Mod::kSilent ? " did not answer" : (a_build ? " " + BuildText(m.build) : std::string())));
        };
        int hooksIn = 0, filesIn = 0, scriptsOk = 0;
        for (const auto& h : f.hooks) hooksIn += h.in ? 1 : 0;
        for (const auto& x : f.files) filesIn += x.there ? 1 : 0;
        for (const auto& s : f.scripts) scriptsOk += s.state == Script::kRight ? 1 : 0;
        const auto of = [](int a, std::size_t b) { return std::to_string(a) + " of " + std::to_string(b); };
        v.mods = "PPB " + f.ppb + " | " + mod("HIGGS", f.higgs, true) + ", " + mod("PLANCK", f.planck, true) + ", " + mod("VRIK", f.vrik, true) + ", " + mod("RaceMenu", f.skee, false);
        v.head = v.mods + " | hooks " + of(hooksIn, f.hooks.size()) +
                 " | " + Num(f.races) + " race skeletons are PPB's, their files " + of(right, f.skel.size()) + " right" + (f.skelSkipped.empty() ? std::string() : ", " + Num(static_cast<int>(f.skelSkipped.size())) + " not installed (installer choice)") + " | files " + of(filesIn, f.files.size()) + " | scripts " + of(scriptsOk, f.scripts.size()) + " | private physics: " +
                 (f.pcw == Pcw::kOn ? "on" : f.pcw == Pcw::kOff ? "OFF" : f.pcw == Pcw::kUnchecked ? "on, not checked" : f.pcw == Pcw::kByYou ? "switched off" : "its own check comes at the main menu");
        if (!f.byYou.empty()) {
            v.head += " | switched off by you: ";
            for (std::size_t i = 0; i < f.byYou.size(); ++i) v.head += (i ? ", " : "") + f.byYou[i];
            if (!f.soft.tied.empty()) v.head += " (with the breasts off, these are off too: " + f.soft.tied + ")";
        }
        return v;
    }

    inline std::vector<std::string> SkippedLines(const Facts& f) {
        std::vector<std::string> o;
        for (const auto& s : f.skelSkipped) o.push_back("not installed (installer choice): meshes\\" + s);
        return o;
    }
    inline std::string LogHead(const Verdict& v) {
        if (v.needed) return "FAILED, " + Num(v.needed) + " needed thing(s) not there" + (v.parts ? ", " + Num(v.parts) + " part(s) off" : std::string()) + " - " + v.head;
        if (v.parts) return "PASSED, but " + Num(v.parts) + " part(s) off - " + v.head;
        return "PASSED - " + v.head;
    }

    inline void OpeningLines(const Verdict& v, const std::string& a_ppb, bool a_full, std::vector<std::string>& a_con, std::vector<std::string>& a_file) {
        const int         n     = v.needed + v.parts;
        const std::string works = "PPB " + a_ppb + (v.needed ? " does NOT work" : " works");
        if (!a_full) {
            const std::string rest = n ? ": " + Num(n) + " thing(s) to look at, PPB.log names them" : std::string();
            a_con.push_back(works + (n ? rest : "."));
            a_file.push_back(std::string(v.needed ? "FAILED - " : "PASSED - ") + v.mods + rest);
            return;
        }
        a_con.push_back(works + (v.needed ? ":" : v.parts ? ". " + Num(v.parts) + " part(s) off:" : "."));
        a_file.push_back(LogHead(v));
        for (const auto& l : v.lines) {
            a_con.push_back("  " + l.text);
            a_file.push_back((l.grade == Grade::kNeeded ? "NEEDED: " : "part off: ") + l.text);
        }
    }

    enum class Gate : int { kOpen = 0, kByYou, kRunning, kShut };
    inline Gate GateOf(bool a_asked  , bool a_open, bool a_decided  ) {
        return !a_asked ? Gate::kByYou : a_open ? Gate::kOpen : a_decided ? Gate::kShut : Gate::kRunning;
    }
    inline Pcw PcwOf(Gate a_g, bool a_unchecked) {
        return a_g == Gate::kByYou ? Pcw::kByYou : a_unchecked ? Pcw::kUnchecked : a_g == Gate::kOpen ? Pcw::kOn : a_g == Gate::kShut ? Pcw::kOff : Pcw::kNotYet;
    }

    inline std::string Join(const Verdict& v, const char* a_pcw, bool a_engineFixesMissing) {
        if (v.screen.empty() || !a_pcw) return v.screen;
        return v.onlyBoneLimit && a_engineFixesMissing ? std::string("PPB needs Engine Fixes and Bone Limit Extender for the soft body parts.") : v.screen;
    }
    inline std::string Finger(const Verdict& v) {
        std::string s;
        for (const auto& l : v.lines) s += (l.grade == Grade::kNeeded ? "N" : "P") + l.text + "\n";
        return s;
    }

    enum Break : int { kBreakNone = 0, kBreakHiggs, kBreakPlanck, kBreakSkel, kBreakHook, kBreakScript, kBreakBones, kBreakMap, kBreakLook = 9   };
    inline int  BreakOf(float a_key) { return a_key > 0.5f && a_key < 9.5f ? static_cast<int>(a_key + 0.5f) : 0; }
    inline void Pretend(Facts& f, int a_b) {
        if (a_b == kBreakHiggs) { f.higgs = ModFact{}; f.higgsSeats = false; }
        if (a_b == kBreakPlanck) f.planck = ModFact{};
        if (a_b == kBreakSkel)
            for (auto& s : f.skel) s.state = Skel::kOther;
        if (a_b == kBreakHook && !f.hooks.empty()) f.hooks[0].in = false;
        if (a_b == kBreakBones) { f.soft.asked = true; f.soft.boneLimit = false; }
        if (a_b == kBreakMap) { f.soft.asked = true; f.soft.butt = Map::kNone; }
        if (a_b == kBreakScript && !f.scripts.empty()) { f.scripts[0].state = Script::kOlder; f.scripts[0].lacks = "a made-up name"; }
    }

    enum class Why : int {
        kHavok = 0,
        kClosed,
        kOff,
        kFar,
        kScene,
        kNoWorld,
        kMesh,
        kNone,
        kOtherMod,
        kDead,
        kFull,
        kRefused,
        kWaiting,
        kGameCode,
        kBreastOff,
        kKind,
        kNotHers,
        kWhys
    };
    struct Say {
        Why         why{ Why::kNotHers };
        std::string raw;
        float       atU{ 0.f }, toU{ 0.f };
    };
    inline constexpr float kUPerM = 69.99f;

    struct Needle { const char* text; Why why; const char* file; };
    inline constexpr Needle kNeedles[] = {
        { "NO PCW HOME", Why::kNoWorld, "lips/HavokLips.cpp" },
        { "her lips are not driven by PPB now", Why::kMesh, "lips/HavokLips.cpp" },
        { "her lips are off their rest", Why::kWaiting, "lips/HavokLips.cpp" },
        { "the image check refused", Why::kGameCode, "lips/HavokLips.cpp" },
        { "Havok lip rigs stand already", Why::kFull, "lips/HavokLips.cpp" },
        { "her drawn skin is bound to none", Why::kMesh, "pelvis/HavokPelvis.cpp" },
        { "neither PPB's own breast bones", Why::kMesh, "breast/Softbody.cpp" },
        { "no readable body mesh", Why::kMesh, "breast/Softbody.cpp" },
        { "her chest is hidden", Why::kMesh, "breast/Softbody.cpp" },
        { "she has no physics world yet", Why::kWaiting, "breast/Softbody.cpp" },
        { "her body changed while her fit ran", Why::kWaiting, "breast/Softbody.cpp" },
        { "no shlong mesh showing", Why::kNone, "shlong/HavokShlong.cpp" },
        { "not showing (no mesh", Why::kNone, "shlong/HavokShlong.cpp" },
        { "no visible geometry under", Why::kNone, "shlong/HavokShlong.cpp" },
        { "not exposed (TNG", Why::kNone, "shlong/HavokShlong.cpp" },
        { "a woman (hsFuta 0)", Why::kNotHers, "shlong/HavokShlong.cpp" },
        { "dead or dying", Why::kDead, "shlong/HavokShlong.cpp" },
        { "the dismember guard excludes", Why::kDead, "shlong/HavokShlong.cpp" },
        { "not on a PPB skeleton", Why::kNotHers, "shlong/HavokShlong.cpp" },
        { "OStim / SexLab scene", Why::kScene, "shlong/HavokShlong.cpp" },
    };
    inline Why FromText(const std::string& a_raw, Why a_else) {
        for (const auto& n : kNeedles)
            if (a_raw.find(n.text) != std::string::npos) return n.why;
        return a_else;
    }

    inline std::string CleanRaw(const std::string& a_raw) {
        std::string low;
        for (const char c : a_raw) low += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        for (const char* w : { "child", "adult", "mannequin", " age", "age guard", "young", "minor" })
            if (low.find(w) != std::string::npos) return {};
        return a_raw.size() > 400 ? a_raw.substr(0, 397) + "..." : a_raw;
    }

    enum Part : int { kBreast = 0, kButt, kLips, kVaginal, kAnal, kTail, kShaft, kParts };
    inline const char* PartWord(int a_p) {
        static constexpr const char* k[kParts] = { "breasts", "butt", "lips", "vaginal opening", "anal opening", "tail", "shaft" };
        return a_p >= 0 && a_p < kParts ? k[a_p] : "?";
    }
    inline std::string WhyText(int a_part, const Say& s, bool a_him) {
        const std::string she = a_him ? "he" : "she", her = a_him ? "his" : "her";
        switch (s.why) {
        case Why::kHavok:    return "Havok";
        case Why::kClosed:   return "Havok, closed by " + her + " clothes right now";
        case Why::kOff:      return "off in PPB's settings";
        case Why::kFar: {
            char b[96] = "too far from you";
            if (s.atU > 0.f && s.toU > 0.f) std::snprintf(b, sizeof b, "too far from you (%.0f m; it works within %.0f m)", static_cast<double>(s.atU / kUPerM), static_cast<double>(s.toU / kUPerM));
            return b;
        }
        case Why::kScene:    return she + " is in a scene: the scene moves it";
        case Why::kNoWorld:  return "it needs " + her + " private world, and " + she + " has none";
        case Why::kMesh:     return a_part == kLips ? her + " head does not carry it" : "the body or outfit " + she + " wears now does not carry it";
        case Why::kNone:     return a_part == kTail ? she + " wears no tail" : (a_part == kShaft ? "none shows on " + std::string(a_him ? "him" : "her") : she + " has none");
        case Why::kOtherMod: return "another mod moves it";
        case Why::kDead:     return she + " is dead or lost a limb";
        case Why::kFull:     return "every place is taken by people nearer to you";
        case Why::kRefused:  return "it could not be built on " + std::string(a_him ? "him" : "her") + "; a new load tries again";
        case Why::kWaiting:  return "not yet: PPB is building it, stay near " + std::string(a_him ? "him" : "her");
        case Why::kGameCode: return "the game's code is not the one PPB knows";
        case Why::kBreastOff: return "off, because breasts are off";
        case Why::kKind:     return "PPB has none for " + her + " kind of skeleton";
        default:             return "?";
        }
    }

    inline std::string WorldText(const Say& s, bool a_him) {
        const std::string him = a_him ? "him" : "her";
        switch (s.why) {
        case Why::kHavok:    return "yes";
        case Why::kOff:      return "no: private physics is off in PPB's settings";
        case Why::kGameCode: return "no: PPB's start check keeps private physics off (type pcwcheck)";
        case Why::kNone:     return "no: nothing on " + him + " asks for one now";
        case Why::kWaiting:  return "not yet: it is being made";
        case Why::kRefused:  return "no: it failed on " + him + "; a new load tries again";
        default:             return "no";
        }
    }

    enum class SkelIs : int { kPpb = 0, kNotListed  , kCreature, kReplaced  , kNoBody   };
    enum class Drive : int { kYes = 0, kHeld, kDown, kNo };
    struct NpcFacts {
        std::string  name, id;
        std::string  origin;
        bool         him{ false };
        SkelIs       skel{ SkelIs::kNoBody };
        std::string  kind;
        std::string  race, path;
        Drive        drive{ Drive::kNo };
        float        size{ 1.f };
        bool         colliders{ false };
        std::string  collidersWhy;
        bool         full{ false };
        Say          world;
        Say          part[kParts];
    };
    inline std::string KindText(const std::string& a_key, bool a_him) {
        const char* who = a_him ? " man" : " woman";
        const auto  has = [&](const char* w) { return a_key.find(w) != std::string::npos; };
        if (has("werewolf")) return "werewolf";
        if (has("human")) return std::string("human") + who;
        if (has("erin")) return std::string("Erin") + who;
        if (has("argonian")) return std::string("Argonian") + who;
        if (has("khajiit")) return std::string("Khajiit") + who;
        if (has("draenei")) return std::string("Draenei") + who;
        if (has("spiny")) return std::string("Spiny") + who;
        return {};
    }
    inline std::vector<std::string> NpcLines(const NpcFacts& n, bool a_file) {
        std::vector<std::string> o;
        const std::string        her = n.him ? "his" : "her", him = n.him ? "him" : "her", she = n.him ? "he" : "she";
        const std::string        who = n.name.empty() ? std::string("this person") : n.name;
        char                     sz[48];
        std::snprintf(sz, sizeof sz, "%.2f", static_cast<double>(n.size));
        const auto file = [&](const std::string& a_t) { if (a_file && !a_t.empty()) o.push_back("    " + a_t); };
        if (!n.full && n.skel != SkelIs::kPpb && n.skel != SkelIs::kNoBody) o.push_back(who + ": not on a PPB skeleton");
        else switch (n.skel) {
        case SkelIs::kPpb:       o.push_back(who + ": on a PPB skeleton" + (n.full && !n.kind.empty() ? " (" + n.kind + ")" : std::string()) + ", size " + sz); break;
        case SkelIs::kReplaced:  o.push_back(who + ": another mod's skeleton is on " + him + ", PPB does nothing on " + him); break;
        case SkelIs::kNotListed: o.push_back(who + ": not on a PPB skeleton, " + her + " race is not in PPB's list"); break;
        case SkelIs::kCreature:  o.push_back(who + ": a creature, PPB works on people"); break;
        case SkelIs::kNoBody:    o.push_back(who + ": " + her + " body is not loaded, go near " + him); break;
        }
        file("id " + n.id + (n.full ? n.origin : std::string()));
        if (n.full) file("race " + (n.race.empty() ? std::string("?") : n.race) + ", skeleton file " + (n.path.empty() ? std::string("?") : n.path));
        if (n.skel != SkelIs::kPpb) return o;
        o.push_back("PLANCK drives " + her + " body: " + (n.drive == Drive::kYes ? std::string("yes") : n.drive == Drive::kDown ? "yes, " + she + " is down" :
                    n.drive == Drive::kHeld ? "not now, an animation holds " + him + " stiff" : "no, " + she + " is too far away or PLANCK leaves " + him + " out"));
        o.push_back(std::string(n.him ? "His" : "Her") + " World Colliders (hair and clothes rest on them): " + (n.colliders ? "up" : "not up"));
        if (!n.full) return o;
        const auto own = [&](const std::string& a_raw) { const std::string c = CleanRaw(a_raw); if (!c.empty()) file("PPB's own words: " + c); };
        if (!n.colliders) own(n.collidersWhy);
        o.push_back("Private world: " + WorldText(n.world, n.him));
        if (n.world.why != Why::kHavok) own(n.world.raw);
        std::string on;
        for (int p = 0; p < kParts; ++p)
            if (n.part[p].why == Why::kHavok) on += (on.empty() ? "" : ", ") + std::string(PartWord(p));
        o.push_back("Havok right now: " + (on.empty() ? std::string("nothing") : on));
        for (int p = 0; p < kParts; ++p) {
            const Say& s = n.part[p];
            if (s.why == Why::kHavok || s.why == Why::kNotHers) continue;
            o.push_back("  " + std::string(PartWord(p)) + ": " + WhyText(p, s, n.him));
            if (s.why != Why::kClosed) own(s.raw);
        }
        return o;
    }

    inline void WorldByGate(Say& w, Gate a_g, const char* a_why) {
        if (w.why != Why::kOff) return;
        if (a_g == Gate::kShut) w = Say{ Why::kGameCode, a_why ? a_why : "", 0.f, 0.f };
        else if (a_g == Gate::kRunning) w = Say{ Why::kWaiting, "the start check of the private worlds still runs", 0.f, 0.f };
    }

    inline void ByBreasts(NpcFacts& n, bool a_breastsOn) {
        if (a_breastsOn || n.him) return;
        for (const int p : { kLips, kVaginal, kAnal })
            if (Say& s = n.part[p]; s.why != Why::kHavok && s.why != Why::kClosed && s.why != Why::kOff && s.why != Why::kNotHers) s = Say{ Why::kBreastOff, {}, 0.f, 0.f };
    }
    inline void Settle(NpcFacts& n) {
        if (n.world.why != Why::kHavok) return;
        for (Say& s : n.part)
            if (s.why == Why::kNoWorld) s = Say{ Why::kWaiting, {}, 0.f, 0.f };
    }

    inline const char* AreaWord(int a_area) {
        static constexpr const char* k[] = { nullptr, "head", "face", "mouth", "neck", "throat", "shoulder", "chest", "breast", "upper back", "belly", "lower back", "waist", "hip", "butt", "groin", "vagina", "anus", "penis",
                                             "scrotum", "upper arm", "forearm", "wrist", "hand", "thigh", "knee", "calf", "ankle", "foot", "tail" };
        return a_area > 0 && a_area < static_cast<int>(sizeof(k) / sizeof(k[0])) ? k[a_area] : nullptr;
    }
    inline const char* ShortWord(int a_word) {
        static constexpr const char* k[] = { nullptr, "head", "face", "neck", "shoulder", "back", "arm", "hand", "knee", "lower leg", "foot" };
        return a_word > 0 && a_word < static_cast<int>(sizeof(k) / sizeof(k[0])) ? k[a_word] : nullptr;
    }
    inline std::string FeltLine(bool a_left, bool a_him, bool a_full, int a_area, int a_word) {
        const char* w = a_full ? AreaWord(a_area) : ShortWord(a_word);
        return std::string("PPB felt your ") + (a_left ? "left" : "right") + " hand on " + (w ? std::string(a_him ? "his " : "her ") + w : std::string(a_him ? "him" : "her")) + ".";
    }
    inline bool IsHand(int a_sourceKind) { return a_sourceKind >= 0 && a_sourceKind <= 4; }

    struct Speaker {
        bool        said{ false };
        std::string wait;
        void Offer(bool a_keyOn, const std::string& a_screen) { wait = a_keyOn && !said ? a_screen : std::string(); }
        std::string Take() {
            if (said || wait.empty()) return {};
            said = true;
            return std::exchange(wait, std::string());
        }
    };
}
