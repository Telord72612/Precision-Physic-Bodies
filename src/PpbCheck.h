// PpbCheck.h - the self-test at the start of the game and the console command ppbcheck (declarations)
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace RE { class Actor; }
namespace PpbCheck {
    void NoteTables(bool a_right);
    void NoteSkelSkipped(const std::vector<std::string>& a_sections);
    void RegisterConsole();
    void AtDataLoaded();
    void AtLoadDone();
    void AtLoadBegin();
    void OnFrame();

    struct Last {
        int  looks{ 0 };
        int  needed{ 0 }, parts{ 0 };
        int  brk{ 0 };
        int  screens{ 0 };
        int  lists{ 0 };
        int  touches{ 0 };
        int  screens0{ 0 }, lists0{ 0 }, touches0{ 0 };
        int  cleanNeeded{ -1 }, cleanParts{ 0 };
        int  fakeNeeded{ 0 };
    };
    Last LastRun();
}
