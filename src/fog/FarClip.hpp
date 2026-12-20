// SPDX-License-Identifier: GPL-3.0-or-later
// The world's far clip (World::s_farClip, the player's view distance) as the fog's passes use it: the volumetric fog's
// froxels end there (fog/VolumetricFog.hpp) and the fog wall marches that far (fog/FogWallShape.hpp Params::reach). No
// client code: the tests include it.

#pragma once

#include <algorithm>
#include <cmath>

namespace wxl_modern_adt::fog
{
    /// World::ValidateFarClip's floor and ceiling (Wow.exe 12340 0x00780770: 550 / 3 and 4750 / 3 yards): the client draws
    /// no nearer and no farther, so a far clip outside them is held to them.
    inline constexpr float kFarFloor = 550.0f / 3.0f, kFarCeiling = 4750.0f / 3.0f;
    /// The distance used when the frame gives no sensible far clip (not a number, or not above 0): the fixed distance the
    /// froxels and the wall had before they followed the far clip. A chosen value.
    inline constexpr float kFallbackFar = 1200.0f;

    /// The distance for the frame's far clip `farClip` (yards): held to kFarFloor..kFarCeiling; kFallbackFar when it is not a
    /// number or not above 0.
    inline float FarOf(float farClip)
    {
        if (!std::isfinite(farClip) || !(farClip > 0.0f))
            return kFallbackFar;
        return std::clamp(farClip, kFarFloor, kFarCeiling);
    }
}
