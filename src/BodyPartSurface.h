// BodyPartSurface.h - the fixed touch surface of the body parts (declarations)
#pragma once
#include <cstdint>

namespace RE { class Actor; }
namespace CapsuleDescriptor { struct FamilyDesc; }

namespace BodyPartSurface {
    struct Cap {
        int   slot;
        int   child;
        float a[3], b[3];
        float r;
    };

    int  Collect(RE::Actor* actor, const CapsuleDescriptor::FamilyDesc* nf, int slot, Cap* out, int max);

    bool ReadAddressU(RE::Actor* actor, const CapsuleDescriptor::FamilyDesc* nf, int slot, bool left, int child,
                      float aOut[3], float bOut[3], float* rOut);

    bool ReadCapsuleU(RE::Actor* actor, const CapsuleDescriptor::FamilyDesc* nf, int slot, bool left, int child,
                      float aOut[3], float bOut[3], float* rOut);
}
