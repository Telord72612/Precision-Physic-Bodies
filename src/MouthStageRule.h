// MouthStageRule.h - rules and helpers without a Havok body of their own
#pragma once

#include "PpbTouchAPI.h"

namespace MouthStageRule {
    struct Said {
        int  sub = 0, depth = 0, part = 0, where = 0;
        bool changed = false;
    };
    constexpr bool SaysIn(int a_sub, int a_part)
    {
        return a_sub == PPBAPI::kSubInMouth || a_sub == PPBAPI::kSubInMouthDeep || a_sub == PPBAPI::kSubMouthWall || a_part == PPBAPI::kPartInMouth;
    }
    constexpr Said ByStage(int a_sub, int a_depth, int a_part, int a_where, int a_stage)
    {
        Said s;
        s.sub = a_sub; s.depth = a_depth; s.part = a_part; s.where = a_where;
        if (!SaysIn(a_sub, a_part)) return s;
        if (a_stage < 1) {
            s.sub     = PPBAPI::kSubMouthOpening;
            s.depth   = PPBAPI::kDepthOpening;
            s.part    = a_part == PPBAPI::kPartInMouth ? static_cast<int>(PPBAPI::kPartLips) : a_part;
            s.where   = PPBAPI::kWhereNone;
            s.changed = true;
        } else if (a_stage < 2 && a_sub == PPBAPI::kSubMouthWall) {
            s.sub     = PPBAPI::kSubInMouth;
            s.depth   = PPBAPI::kDepthInside;
            s.part    = a_part == 0 ? 0 : static_cast<int>(PPBAPI::kPartInMouth);
            s.where   = PPBAPI::kWhereNone;
            s.changed = true;
        }
        return s;
    }
}
