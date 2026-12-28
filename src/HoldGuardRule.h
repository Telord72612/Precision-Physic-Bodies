// HoldGuardRule.h - rules and helpers without a Havok body of their own
#pragma once

namespace HoldGuardRule {

    constexpr int kLifeDying  = 1;
    constexpr int kLifeDead   = 2;
    constexpr int kLifePinned = 9;
    constexpr int kKnockNormal = 0;

    constexpr bool IsDown(int a_knock, bool a_ragdolled) { return a_ragdolled || a_knock != kKnockNormal; }

    struct Window {
        bool in;
        bool open;
        bool close;
    };
    constexpr Window DownWindow(bool a_knobOn, bool a_isPlayer, int a_life, bool a_down, bool a_wasIn, bool a_grounded) {
        if (!a_knobOn || a_isPlayer || a_life == kLifeDying || a_life == kLifeDead) return Window{ false, false, a_wasIn };
        const bool in = a_down || (a_wasIn && !a_grounded);
        return Window{ in, in && !a_wasIn, !in && a_wasIn };
    }

    enum class PinAct : int { kNone = 0, kClear = 1, kCorpse = 2 };
    constexpr PinAct PinAction(bool a_inWindow, int a_life, float a_health) {
        if (!a_inWindow || a_life != kLifePinned) return PinAct::kNone;
        return a_health > 0.f ? PinAct::kClear : PinAct::kCorpse;
    }

    constexpr bool CorpseRefuses(bool a_knobOn, bool a_want, int a_life) { return a_knobOn && a_want && (a_life == kLifeDying || a_life == kLifeDead); }
}
