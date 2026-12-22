// SPDX-License-Identifier: GPL-3.0-or-later
// The settings of the fog drawing: the late draws, the frontier wall, the volumetric fogs and the native fog passes. Those
// marked followed live are read again as they change. The settings of the fog state itself (the distance the world is drawn
// to, the hold of the last light state, the height curve of older rows, the fog styles) belong to the scene extension.

#pragma once

#include <wxl/Annotate.hpp>

struct WXL_SETTINGS("ModernAdt") ModernAdtFogSettings
{
    /// The draws after the retail fog's pass (the second liquid pass: the water; weather; the blended models, those fading
    /// between levels of detail among them) take the retail fog through the client's own (its ramp made an exponential;
    /// not confirmed). Off: the client's sky fog, weak on retail maps. Followed live.
    /// Off by default: with it on, the screen went all the fog's colour at some camera poses (to find; turned off in play, the
    /// log tells the last frame's late phase).
    WXL_SETTING() bool RetailFogLateDraws = false;
    /// Which of those draws take it (to narrow the screen all one colour down): 1 the second liquid pass (the water), 2 the
    /// models' CM2Scene::Draw(1), 4 weather, 8 everything after the pass (the fog in place from the pass to the end, as
    /// before). Followed live; a change in play tells the last frame's late phase.
    WXL_SETTING(range(0, 15), step = 1) int RetailFogLateDrawsMask = 15;
    /// A fog wall at the frontier of a map's playable area (fog/FogWall.hpp): a dense fog rising as the camera nears it, whole
    /// past it, hiding what lies beyond (the server sends the player back when he crosses it); drawn over the whole world at
    /// its end. Only the maps the server's boundary file (map_boundary.json beside the DLL) names. Ours, every number
    /// a chosen value. Off: no wall. Followed live; "fog wall:" lines tell the frontier and, each minute, the pass's cost.
    WXL_SETTING() bool RetailFogWall = true;
    /// The yards inside the frontier where the wall's fog starts (it is whole on the frontier). A chosen value. Followed live.
    WXL_SETTING(range(25, 1000), step = 25) int RetailFogWallInside = 150;
    /// A debug view of the fog wall: 1 the pass's whole cover in magenta (where it draws, at full opacity), to see that it
    /// reaches the screen; 0 the wall as drawn. Followed live; the line "fog wall: probe" reads the centre pixel back.
    WXL_SETTING(range(0, 1), step = 1) int RetailFogWallDebug = 0;
    /// After the camera jumps out of the wall's thick part (the server sends the player back inside the frontier), the whole
    /// screen stays the fog's colour a quarter of a second, then clears over this many milliseconds: no cut from the fog to
    /// the world inside. 0: no veil. A chosen value. Followed live.
    WXL_SETTING(range(0, 10000), step = 100) int RetailFogWallVeil = 1500;
    /// Under a renderer that draws the client's GX stream itself (wxl.gxnative: no Direct3D 9 device), the height fog as that
    /// renderer's native pass wxl-modern-adt/fog (shaders/fog.spv beside the DLL), at the same moment and with the same
    /// numbers as the Direct3D 9 pass, over the window's depth. Off: the client's own fog there. Direct3D 9 is not touched.
    /// Followed live; lines "retail fog (native)" tell the pass written or refused.
    /// Off by default; the native programs (.spv files) are built whenever the build finds DXC (-DWXL_NATIVE_PROGRAMS=OFF: not built).
    WXL_SETTING() bool RetailFogNative = false;
    /// Under a renderer that draws the client's GX stream itself and runs compute passes (wxl.gxnative version 2), the fog
    /// wall as a volumetric fog (fog/VolumetricFog.hpp, the programs vfog_*.spv beside the DLL): froxels filled by the wall,
    /// shaped by a moving noise and lit by the sun, then laid over the world by its depth. 1 the volumetric wall (its forms,
    /// wind and light from the fog style's wall members), 2 the same volume plain and unlit (the Direct3D 9 wall's look, to
    /// compare), 0 no wall there. Direct3D 9 is not touched. Every number is a chosen value. Followed live; lines "fog wall (native)".
    /// Off by default; the native programs (.spv files) are built whenever the build finds DXC (-DWXL_NATIVE_PROGRAMS=OFF: not built).
    WXL_SETTING(range(0, 2), step = 1) int RetailFogWallNative = 0;
    /// Under a renderer that draws the client's GX stream itself and runs compute passes (wxl.gxnative version 2), the map's
    /// volumetric fogs (VFOG of its _fogs.wdt) and its liquid fog volumes (liquids of a visual-only LiquidMaterial) as more
    /// sources of the same volumetric fog as the wall (fog/VolumetricFog.hpp): their densities added in its froxels, a VFOG
    /// as retail's material injection program fills them (its box or ellipsoid, edge, fades and phase; which field does what
    /// is not confirmed), a liquid fog under its surface. 1 as shipped (noise, lit by the sun and the ambient, shaped by the fog style's
    /// vfog... and liquidFog... members), 2 the same plain and unlit (to compare), 3 the debug view (the wall red, a VFOG
    /// green, a liquid fog blue), 0 none there. Their Direct3D 9 draws are not touched. Followed live; lines "fog volumes
    /// (native)" and "volumetric fog (native)".
    /// Off by default; the native programs (.spv files) are built whenever the build finds DXC (-DWXL_NATIVE_PROGRAMS=OFF: not built).
    WXL_SETTING(range(0, 3), step = 1) int RetailFogVolumesNative = 0;
    /// The lamps' grid as the camera moves into another of its 8-yard cells: the cells the old and new grids share kept,
    /// only the new ones summed (the same texels to the bit as a whole build; a whole build took about 5 ms, 260 to 500
    /// times a minute walking in the city). Off: built whole at each cell. Followed live; the line "volume fog: the lamps'
    /// grid" gives both costs.
    WXL_SETTING() bool RetailVolumeFogGridShift = true;
    /// A debug view of the volumes: 1 their density alone (white fog), 2 lit by the light's colours alone (no lamps), 3 lit by
    /// the lamps alone; 0 the fog as drawn.
    WXL_SETTING(range(0, 3), step = 1) int RetailVolumeFogDebug = 0;
};
