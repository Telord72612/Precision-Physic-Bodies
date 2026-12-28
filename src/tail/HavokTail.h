// HavokTail.h - the Havok tail (declarations)
#pragma once

#include <cstdint>

namespace PpbTail {

    void OnFrame();

    int  FilterDecision(std::uint32_t a_infoA, std::uint32_t a_infoB);

    bool Owns(std::uint32_t a_actorId);

    bool SeamWanted();

    void OnPoseTrack(std::uint32_t a_actorId, const void* a_skel, void* a_pose, int a_n, void* a_poseLocal, int a_nPL);

    struct WcOffer { void* hk; float R[9]; float P[3]; };
    int  WcOffersOf(std::uint32_t a_actorId, WcOffer* a_out, int a_max);

    int  TakeRetiredWc(std::uint32_t a_actorId, void** a_out, int a_max);

    int  WcPosesOf(std::uint32_t a_actorId, WcOffer a_out[5]);

    void NoteWcPcw(std::uint32_t a_tailOwner, std::uint32_t a_pcwOwner, std::uint32_t a_gen, int a_offered, int a_live, int a_listed);
    void NoteGhosts(std::uint32_t a_actorId, int a_n);

    void ClearOnLoad();
}
