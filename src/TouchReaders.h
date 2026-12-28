// TouchReaders.h - rules and helpers without a Havok body of their own
#pragma once

#include <cstdint>
#include <string>

namespace RE { class Actor; }
namespace TouchReaders { inline constexpr int kContract = 1; }

namespace PpbApi {

    bool SendAdult(const char* a_event, const std::string& a_strArg, float a_numArg, RE::Actor* a_sender, RE::Actor* a_other = nullptr);

    bool SendAdultGone(const char* a_event, const std::string& a_strArg, float a_numArg);

    struct FluidLanding {
        int           area   = 0;
        char          side   = 'C';
        bool          inside = false;
        bool          eye    = false;
        int           stage  = 0, pct = 0;
        const float*  atU    = nullptr;
        std::uint64_t fire   = 0;
        int           spurt  = 0;
    };
    const char* NoteFluid(RE::Actor* a_her, const FluidLanding& a);
}
namespace TouchSurface {

    int MouthStageOf(RE::Actor* a_her, const float a_tipU[3]);
}

namespace PpbBreast::Softbody {
    struct LivePiece {
        std::uint8_t body;
        bool         layoutB;
        char         side;
        float        a[3];
        float        b[3];
        float        r;
    };
    inline constexpr int kMaxLivePieces = 60;
    int ReadLiveShells(std::uint32_t a_actorId, LivePiece* a_out, int a_max);
}

namespace PpbButt {
    struct LivePad {
        std::uint8_t cheek;
        std::uint8_t pad;
        std::int8_t  row;
        float        a[3];
        float        b[3];
        float        r;
    };
    inline constexpr int kMaxLivePads = 38;
    int ReadLivePads(std::uint32_t a_actorId, LivePad* a_out, int a_max);
}

namespace TouchReaders {
    struct PiecePlace {
        std::uint8_t   side;
        std::uint8_t   piece;
        std::uintptr_t epoch;
        float          p[3];
    };
}
namespace PpbBreast::Softbody { int ReadShellPlaces(std::uint32_t a_actorId, TouchReaders::PiecePlace* a_out, int a_max); }
namespace PpbButt { int ReadPadPlaces(std::uint32_t a_actorId, TouchReaders::PiecePlace* a_out, int a_max); }

namespace PpbLips {
    bool ReadLiveLips(std::uint32_t a_actorId, float a_a[12][3], float a_b[12][3], float a_r[12]);
}

namespace PpbPelvis {
    struct LiveOpenings {
        std::uint32_t built = 0;
        float a[29][3]{}, b[29][3]{}, r[29]{};
        float sa[3][4][3]{}, sb[3][4][3]{}, sr[3][4]{};
        bool  sensors[2]{};
        bool  dark[2]{};
        bool  men   = false;
        bool  inner = false;
        bool  canal[2]{};
        float lenU[2]{}, mouthU[2][3]{}, endU[2][3]{};
    };
    bool ReadLiveOpenings(std::uint32_t a_actorId, LiveOpenings& o);

    struct Depth {
        struct By {
            std::uint8_t level = 0;
            bool         atEnd = false;
            float        inU   = 0.f;
            float        pct   = 0.f;
        };
        By by[2][3];
    };
    bool TakeDepth(std::uint32_t a_actorId, Depth& o);
    bool NowDepth(std::uint32_t a_actorId, Depth& o);
}

namespace PpbShlong {
    struct LiveShaft {
        bool         player = false, futa = false;
        std::uint8_t state  = 0;
        int          level  = -1;
        int          heldBy = -1;
        float        erect  = 0.f;
        int          n      = 0;
        float        a[6][3]{}, b[6][3]{}, r[6]{};
        int          nScr   = 0;
        float        sa[5][3]{}, sb[5][3]{}, sr[5]{};
    };
    bool         ReadShaft(std::uint32_t a_actorId, LiveShaft& o);
    std::uint8_t ShaftStateAny(std::uint32_t a_actorId);
    bool         PlayerFireLive();
}
