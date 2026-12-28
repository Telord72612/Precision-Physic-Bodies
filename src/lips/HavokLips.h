// HavokLips.h - the Havok lips (declarations)
#pragma once

#include <cstdint>

namespace PpbLips {

    void OnFrame(float a_dt, bool a_rigHost);

    int PcwPairDecision(std::uint32_t a_wordA, std::uint32_t a_wordB, bool a_levelTwo);

    bool Owns(std::uint32_t a_actorId);

    void NoteOpeningAsk(std::uint32_t a_actorId, float a_ask);
    bool RidesOpening(std::uint32_t a_actorId, float a_key, float a_match);

    int Standing(std::uint32_t* a_out, int a_max);

    bool FitOf(std::uint32_t a_actorId, float a_d[12][3], float a_mid[3]);

    bool MouthFitOf(std::uint32_t a_actorId, float a_d[12][3], float a_mid[3]);

    bool ReadLiveLips(std::uint32_t a_actorId, float a_a[12][3], float a_b[12][3], float a_r[12]);

    void NoteWorldLeaving(std::uint32_t a_actorId, void* a_hkpWorld, bool a_ok);

    void NoteBreastLeaving(std::uint32_t a_actorId, void* a_hkpWorld, const char* a_why);

    void NoteHomeStands(std::uint32_t a_actorId);
    void NoteWornChanged(std::uint32_t a_actorId);

    void NoteWorldShift(std::uint32_t a_actorId, void* a_hkpWorld, const float a_dM[3]);

    void ClearOnLoad();

    int LiveCount();

    struct ShaftView {
        bool        ok{ false };
        int         n{ 0 }, pieces{ 0 };
        float       R0[9]{}, P0[3]{};
        float       a[32][3]{}, b[32][3]{}, r[32]{};
        const char* why{ nullptr };
    };

    bool ShaftOnce(ShaftView& a_out);

    bool ImageOnce(float a_tab[256], const char** a_why);
}
