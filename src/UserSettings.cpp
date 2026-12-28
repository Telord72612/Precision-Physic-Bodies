// UserSettings.cpp - reads PPB_Settings.ini and the installer's choice files
#include "PCH.h"
#include "UserSettings.h"

#include "TestSeq.h"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <mutex>

namespace logger = SKSE::log;
namespace UR     = UserRule;

namespace {
    constexpr const char* kPath = "Data/SKSE/Plugins/PPB_Settings.ini";

    struct Stamp {
        bool                            ok{ false };
        std::filesystem::file_time_type t{};
        std::uintmax_t                  n{ 0 };
        bool operator==(const Stamp& o) const { return ok == o.ok && t == o.t && n == o.n; }
    };
    Stamp StampNow()
    {
        static const std::filesystem::path s_path{ kPath };
        Stamp           s;
        std::error_code e1, e2;
        s.t  = std::filesystem::last_write_time(s_path, e1);
        s.n  = std::filesystem::file_size(s_path, e2);
        s.ok = !e1 && !e2;
        if (!s.ok) s = Stamp{};
        return s;
    }

    std::mutex            g_mx;
    UR::Read              g_his;
    UR::Read              g_test;
    bool                  g_testOn = false;
    UR::Read              g_now;
    std::string           g_note[UR::kFlat], g_noteSaid[UR::kFlat];

    std::vector<UR::ChoiceFile> g_chFiles;
    UR::ChoiceSet               g_ch;

    std::atomic<unsigned> g_gen{ 0 };
    std::atomic<bool>     g_pcwOff{ false };

    bool        g_loaded = false, g_sayFile = true;
    Stamp       g_stamp;
    const char* g_testText  = nullptr;
    bool        g_testDirty = false;

    void ComposeLocked()
    {
        const UR::Read base = UR::Under(g_ch.r, g_his);
        const UR::Read next = g_testOn ? UR::Over(base, g_test) : base;
        const bool     same = UR::SameRun(g_now, next);
        g_now               = next;
        if (same) return;
        constexpr int kPcw = UR::RowOf("bPrivateWorlds");
        static_assert(kPcw >= 0);
        g_pcwOff.store(UR::Active(g_now, kPcw) && g_now.v[kPcw] < 0.5f, std::memory_order_relaxed);
        g_gen.fetch_add(1, std::memory_order_acq_rel);
    }

    void ReadChoicesLocked()
    {
        g_chFiles.clear();
        try {
            std::vector<std::pair<std::string, std::filesystem::path>> found;
            try {
                std::error_code             ec;
                const std::filesystem::path dir{ UR::kChoiceDir };
                if (std::filesystem::is_directory(dir, ec) && !ec)
                    for (std::filesystem::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
                        std::error_code e2;
                        if (!it->is_regular_file(e2) || e2) continue;
                        std::string n;
                        for (const wchar_t c : it->path().filename().wstring()) n.push_back(c > 0 && c < 128 ? static_cast<char>(c) : '?');
                        if (UR::IsChoiceName(n)) found.emplace_back(std::move(n), it->path());
                    }
            } catch (...) {
                found.clear();
                g_chFiles.push_back(UR::ChoiceFile{ "(the folder could not be listed)", false, {} });
            }
            std::sort(found.begin(), found.end(), [](const auto& a, const auto& b) {
                if (UR::ChoiceBefore(a.first, b.first)) return true;
                if (UR::ChoiceBefore(b.first, a.first)) return false;
                return a.second.native() < b.second.native();
            });
            for (const auto& [n, p] : found) {
                UR::ChoiceFile f;
                f.name = n;
                try {
                    std::ifstream in(p, std::ios::binary);
                    std::string   b;
                    if (in.is_open()) b.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
                    f.read = in.is_open() && !in.bad();
                    if (f.read) f.c = UR::ReadChoice(b);
                } catch (...) {
                    f.read = false;
                    f.c    = UR::Choice{};
                }
                g_chFiles.push_back(std::move(f));
            }
        } catch (...) {
            g_chFiles.clear();
            g_chFiles.push_back(UR::ChoiceFile{ "(the folder could not be read)", false, {} });
        }
        g_ch = UR::MergeChoices(g_chFiles);
    }

    bool LookLocked(bool a_first)
    {
        const Stamp now = StampNow();
        if (!a_first && (!now.ok || now == g_stamp)) return false;
        std::string b;
        bool        good = now.ok && (now.n > 0 || a_first);
        if (good) {
            std::ifstream f(kPath, std::ios::binary);
            good = f.is_open();
            if (good) b.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
            good = good && !f.bad() && StampNow() == now;
        }
        if (a_first || good) ReadChoicesLocked();
        if (!good) return false;
        g_stamp = now;
        g_his   = UR::ReadText(b);
        return true;
    }
    void LoadOnceLocked()
    {
        if (g_loaded) return;
        g_loaded = true;
        (void)LookLocked(true);
        ComposeLocked();
    }

    const char* FileOf(UR::In a_in) { return a_in == UR::In::kIni ? "PPB.ini / PPB_Options.ini" : "PPB_tuning.txt"; }

    void NoteLocked(int a_flat, float a_under, bool a_line, bool a_over, float a_eff)
    {
        std::string&      n = g_note[a_flat];
        const UR::Target& t = UR::T(a_flat);
        const UR::Row&    r = UR::R(a_flat);
        const char*       k = std::strchr(t.key, '|');
        k                   = k ? k + 1 : t.key;
        n.clear();
        if (a_over) {
            if (a_line && a_eff != a_under) n = fmt::format("OVER {}: {} {:g} (its line says {:g}) [{}]", FileOf(t.in), k, a_eff, a_under, r.name);
        } else if (g_now.there && !r.always) {
            float d = a_under;
            if (UR::Give(t, r.def, a_under, d) && d != a_under)
                n = fmt::format("NOTE {}: the settings file shows its default {:g} (= {} {:g}), but {} {:g} runs", r.name, r.def, k, d,
                                a_line ? fmt::format("{} says {:g}:", FileOf(t.in), a_under) : fmt::format("no line of {} sets it: PPB's own", FileOf(t.in)), a_under);
        }
    }
}

namespace UserSettings {

    unsigned Gen()
    {
        {
            std::scoped_lock lk(g_mx);
            LoadOnceLocked();
        }
        return g_gen.load(std::memory_order_acquire);
    }
    bool PcwOff() { return g_pcwOff.load(std::memory_order_relaxed); }

    bool Poll()
    {
        std::scoped_lock lk(g_mx);
        LoadOnceLocked();
        bool again = false;
        if (g_testDirty) {
            g_testDirty = false;
            g_testOn    = g_testText != nullptr;
            g_test      = g_testOn ? UR::ReadText(g_testText) : UR::Read{};
            again       = true;
        }
        if (!TestSeq::Running() && LookLocked(false)) again = true;
        if (!again) return false;
        ComposeLocked();
        g_sayFile = true;
        return true;
    }

    float Over(UR::In a_in, const char* a_key, float a_under, bool a_line)
    {
        const int f = UR::FlatOf(a_in, a_key ? a_key : "");
        if (f < 0) return a_under;
        std::scoped_lock lk(g_mx);
        LoadOnceLocked();
        float      v    = a_under;
        const bool over = UR::Effective(g_now, f, a_under, v);
        NoteLocked(f, a_under, a_line, over, v);
        return v;
    }
    float OverEarly(const char* a_key, float a_under)
    {
        int f = UR::FlatOf(UR::In::kMain, a_key ? a_key : "");
        if (f < 0) f = UR::FlatOf(UR::In::kBreast, a_key ? a_key : "");
        if (f < 0) return a_under;
        std::scoped_lock lk(g_mx);
        LoadOnceLocked();
        float v = a_under;
        (void)UR::Effective(g_now, f, a_under, v);
        return v;
    }
    bool IniOver(const char* a_key, const char* a_under, float& a_out)
    {
        const int f = UR::FlatOf(UR::In::kIni, a_key ? a_key : "");
        if (f < 0) return false;
        std::scoped_lock lk(g_mx);
        LoadOnceLocked();
        float under = 0.f, v = 0.f;
        bool  line  = false;
        if (a_under) {
            std::string why;
            line = UR::ValueOf(UR::Row{ "", "f", 0.f, -1.0e6f, 1.0e6f, false, {} }, a_under, under, why) > 0;
        }
        const bool over = UR::Effective(g_now, f, under, v);
        if (line || over) NoteLocked(f, under, line, over, v);
        else g_note[f].clear();
        a_out = v;
        return over;
    }

    std::vector<std::string> ChoiceLines()
    {
        std::scoped_lock lk(g_mx);
        LoadOnceLocked();
        return UR::ChoiceCheckLines(g_chFiles, g_ch, g_his);
    }
    int ChoiceCount()
    {
        std::scoped_lock lk(g_mx);
        LoadOnceLocked();
        return static_cast<int>(g_chFiles.size());
    }

    std::string ChangedList()
    {
        UR::Read r;
        {
            std::scoped_lock lk(g_mx);
            LoadOnceLocked();
            r = g_now;
        }
        std::string s;
        for (int i = 0; i < UR::kRows; ++i) {
            if (UR::Changed(r, i)) s += fmt::format("{}{} {:g} ({:g})", s.empty() ? "" : ", ", UR::kTable[i].name, r.v[i], UR::kTable[i].def);
        }
        return s;
    }

    void SayNotes()
    {
        std::vector<std::string> say;
        {
            std::scoped_lock lk(g_mx);
            for (int f = 0; f < UR::kFlat; ++f)
                if (g_note[f] != g_noteSaid[f]) {
                    if (!g_note[f].empty()) say.push_back(g_note[f]);
                    g_noteSaid[f] = g_note[f];
                }
        }
        for (const auto& s : say) logger::info("PPB SETTINGS: {}", s);
    }

    void Say()
    {
        UR::Read                 his;
        bool                     say = false, test = false;
        std::vector<std::string> ch;
        int                      nch = 0;
        {
            std::scoped_lock lk(g_mx);
            LoadOnceLocked();
            say       = g_sayFile;
            g_sayFile = false;
            his       = g_his;
            test      = g_testOn;
            if (say) {
                ch  = UR::ChoiceReceipt(g_chFiles, g_ch, g_his);
                nch = static_cast<int>(g_chFiles.size());
            }
        }
        if (say) {
            const std::string changed = ChangedList();
            if (his.there)
                logger::info("PPB SETTINGS: PPB_Settings.ini read, {} of {} found{}{} | changed: {}", his.Found(), UR::kRows, nch ? fmt::format(" | {} choice file(s) under it", nch) : std::string(),
                             test ? " | A TEST SCRIPT's LINES are laid over it, in memory" : "", changed.empty() ? std::string("nothing, every setting is at its default") : changed);
            else if (!nch)
                logger::info("PPB SETTINGS: PPB_Settings.ini is not there (Data/SKSE/Plugins): PPB.ini, PPB_Options.ini and PPB_tuning.txt decide{}",
                             changed.empty() ? std::string() : " | a test script's lines: " + changed);
            else
                logger::info("PPB SETTINGS: PPB_Settings.ini is not there (Data/SKSE/Plugins): {} choice file(s), PPB.ini, PPB_Options.ini and PPB_tuning.txt decide{} | changed: {}", nch,
                             test ? " | A TEST SCRIPT's LINES are laid over them, in memory" : "", changed.empty() ? std::string("nothing, every setting is at its default") : changed);
            for (const auto& n : his.notes) logger::info("PPB SETTINGS: {}", n);
            for (const auto& l : ch) logger::info("PPB SETTINGS: {}", l);
        }
        SayNotes();
    }

    void TestText(const char* a_text)
    {
        std::scoped_lock lk(g_mx);
        if (a_text == g_testText) return;
        g_testText  = a_text;
        g_testDirty = true;
    }
}
