// MouthMany.h - rules and helpers without a Havok body of their own
#pragma once

#include "Tuning.h"
#include "MouthManyRule.h"

namespace MouthMany {
    inline bool  On()      { return MouthManyRule::ManyOn(ObjectHold::g_tune.mouthGateMany); }
    inline float RadiusU() { return MouthManyRule::RadiusU(ObjectHold::g_tune.mouthGateRadiusU); }
}
