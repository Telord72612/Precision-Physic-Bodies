// LegSet.h - hands out the World Collider interface to other plugins (declarations)
#pragma once
#include <cstdint>

namespace LegSet {

    void OnFrame(float a_dt);

    int FilterDecision(std::uint32_t a_infoA, std::uint32_t a_infoB);

    void OnPluginMessage(void* a_msg);

    void ClearOnLoad();

    void LogFeatures();

    bool RigAsked();

    int BodiesOf(std::uint32_t a_actorFormId, void* a_outHk[4]);

}
