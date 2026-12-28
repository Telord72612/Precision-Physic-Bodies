// RigidRule.h - rules and helpers without a Havok body of their own
#pragma once

namespace RigidRule {
    enum class Rule : int {
        kDrawn    = 0,
        kLevel    = 1,
        kDrawnTwo = 2
    };

    constexpr Rule Pick(bool a_byLevel, bool a_player, int a_lvl)
    {
        if (!a_byLevel || a_lvl < 0) return Rule::kDrawn;
        if (a_player || a_lvl > 0) return Rule::kLevel;
        return Rule::kDrawnTwo;
    }

    constexpr float OffPoint(float a_offS) { return a_offS < 0.f ? 0.f : a_offS; }

    constexpr bool Want(Rule a_rule, bool a_on, int a_lvl, float a_s, float a_atS, float a_offS, int a_onLvl, int a_offLvl)
    {
        if (a_rule == Rule::kLevel) return a_on ? a_lvl > a_offLvl : a_lvl >= a_onLvl;
        if (a_rule == Rule::kDrawnTwo && a_offS < a_atS) return a_on ? a_s > a_offS : a_s >= a_atS;
        return a_s >= a_atS;
    }

    constexpr bool OneBody(bool a_hard, bool a_byLevel, bool a_player, int a_lvl, bool a_on, float a_s, float a_atS, float a_offS, int a_onLvl, int a_offLvl)
    {
        return a_hard && Want(Pick(a_byLevel, a_player, a_lvl), a_on, a_lvl, a_s, a_atS, a_offS, a_onLvl, a_offLvl);
    }

    constexpr bool HardPoint(bool a_byLevel, bool a_player, int a_lvl, bool a_was, float a_s, float a_atS, float a_offS, int a_onLvl, int a_offLvl)
    {
        return Want(Pick(a_byLevel, a_player, a_lvl), a_was, a_lvl, a_s, a_atS, a_offS, a_onLvl, a_offLvl);
    }

    constexpr float kRiseS = 0.1f;
    struct Mem {
        int   lvlWas{ -1 };
        bool  lowered{ false };
        float sLow{ 1.f };
        bool  held{ false };
        bool  saidLowered{ false }, saidHeld{ false };
    };
    struct Step {
        bool want{ false };
        bool blockedOn{ false };
        bool keptOn{ false };
    };

    constexpr bool Down(float a_s, float a_atS, float a_offS) { return !(a_s == a_s) || (a_offS < a_atS ? a_s <= a_offS : a_s < a_atS); }

    constexpr Step OneBodyStep(Mem& m, bool a_hard, bool a_byLevel, bool a_player, int a_lvl, bool a_on, float a_s, float a_atS, float a_offS, int a_onLvl, int a_offLvl)
    {
        Step st;
        st.want = OneBody(a_hard, a_byLevel, a_player, a_lvl, a_on, a_s, a_atS, a_offS, a_onLvl, a_offLvl);
        if (!a_byLevel || a_player || a_lvl < 0) {
            m.lvlWas = a_lvl;
            return st;
        }
        const bool down = Down(a_s, a_atS, a_offS);
        if (a_lvl == 0 && m.lvlWas >= 1) {
            m.lowered     = true;
            m.sLow        = (a_s == a_s) ? a_s : 0.f;
            m.saidLowered = false;
        }
        if (m.lowered) {
            if (a_s < m.sLow) m.sLow = a_s;
            if (down || a_s > m.sLow + kRiseS) m.lowered = false;
        }
        if (m.held && down) m.held = false;
        if (a_lvl == 0 && m.lowered && !a_on && st.want) {
            st.want      = false;
            st.blockedOn = true;
        }
        if (a_hard && a_lvl >= 1 && a_lvl < a_onLvl && m.held && !st.want) {
            st.want   = true;
            st.keptOn = true;
        }
        if (a_lvl == 0 && st.want) {
            if (!m.held) m.saidHeld = false;
            m.held = true;
        }
        m.lvlWas = a_lvl;
        return st;
    }
}
