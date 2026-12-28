// PoseSmooth.h - filter for single-frame pose jumps (off) (declarations)
#pragma once

#include <cstdint>
#include <string>

namespace RE { class Actor; class hkQsTransform; }

namespace PoseSmooth {

    void ApplyPose(RE::Actor* a_actor, RE::hkQsTransform* a_pose, int a_n, bool a_ragdolled);

    void OnFrame();

    void ClearOnLoad();

    std::string LastSpikeText(std::uint32_t a_id);
}
