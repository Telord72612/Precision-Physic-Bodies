// OpeningsSwitch.h - rules and helpers without a Havok body of their own
#pragma once

namespace PpbPelvis::Switch {

    constexpr bool Runs(bool a_master, bool a_women, bool a_menKey) { return a_master && (a_women || a_menKey); }

    constexpr bool Women(bool a_master, bool a_women) { return a_master && a_women; }

    constexpr bool Men(bool a_master, bool a_menKey) { return a_master && a_menKey; }

    constexpr bool RunsB122(bool a_master, bool a_women) { return a_master && a_women; }
    constexpr bool MenB122(bool a_master, bool a_women, bool a_menKey) { return a_master && a_women && a_menKey; }
}
