// HavokButt.h - the Havok butt (declarations)
#pragma once

#include <cstdint>

namespace PpbButt {

    void OnFrame(float a_dt, bool a_rigHost);

    int  FilterDecision(std::uint32_t a_infoA, std::uint32_t a_infoB);

    int  PcwPairDecision(std::uint32_t a_wordA, std::uint32_t a_wordB, bool a_levelTwo);

    void NoteWorldLeaving(std::uint32_t a_actorId, void* a_hkpWorld, bool a_ok);

    void NoteWorldShift(std::uint32_t a_actorId, void* a_hkpWorld, const float a_dM[3]);

    void ClearOnLoad();

    int  LiveCount();

    bool BlockerFitOf(std::uint32_t a_refId, int a_side, float* a_xFree);

    bool UnderButtInOf(std::uint32_t a_refId, float* a_inFree);

    bool HomeIn(const void* a_hkpWorld);

    bool BlockerDeepOf(std::uint32_t a_refId, int a_which, float* a_dyFree);

    bool BlockerEdgeOf(std::uint32_t a_refId, int a_side, int a_which, float* a_dFree);

    bool BuiltFor(std::uint32_t a_actorId, int a_side);
}
