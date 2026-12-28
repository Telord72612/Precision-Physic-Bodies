// UserSettings.h - reads PPB_Settings.ini and the installer's choice files (declarations)
#pragma once

#include <string>
#include <vector>

#include "UserSettingsRule.h"

namespace UserSettings {

    bool Poll();

    unsigned Gen();

    bool PcwOff();

    float Over(UserRule::In a_in, const char* a_key, float a_under, bool a_line);

    float OverEarly(const char* a_key, float a_under);

    bool IniOver(const char* a_key, const char* a_under, float& a_out);

    std::vector<std::string> ChoiceLines();
    int                      ChoiceCount();

    std::string ChangedList();

    void Say();

    void SayNotes();

    void TestText(const char* a_text);
}
