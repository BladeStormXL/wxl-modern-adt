// SPDX-License-Identifier: GPL-3.0-or-later
// The fog wall at the frontier of a map's playable area (RetailFogWall): a dense fog that rises as the camera nears the
// frontier and hides what lies past it, drawn over the whole world at its end (after the water and the transparent things,
// before the scene's colour grading). The frontier is a shape (circles, polygons: fog/FogWallShape.hpp) given per map; the server
// sends the player back when he crosses it. Ours, not retail's: every number is a chosen value (not taken from the client's data).
//
// The frontier's source, chosen at the camera by fog_styles.json's "frontier" (fog/FogStyles.hpp; FogWallState.hpp
// FollowFrontier):
//   - "file" (the default): the server's boundary file (map_boundary.json, fog/FogWallFrontier.hpp), copied beside this DLL
//     as the server's tool writes it, read again at each new map; a map it does not name has no wall. The server sends the
//     player back past a shape's radius plus its margin: the wall is whole on the radius (FogWallShape.hpp Params::outside 0);
//   - "chunks": the map's impassable chunks (the MCNK flag 0x2 the client walls, fog/FogWallChunks.hpp), read from the tiles
//     loaded and followed as they stream in; the Direct3D 9 wall bakes their field, the native wall has vfog_frontier write
//     it around the camera each frame;
//   - "none": no wall.

#pragma once

#include "fog/RetailFogPixel.hpp"
#include "fog/VolumetricFog.hpp"

#include <d3d9.h>

#include <cstdint>
#include <string>

namespace wxl { class GxNative; }

namespace wxl_modern_adt::fog::wall
{
    /// On (RetailFogWall), the yards inside the frontier where the fog starts (RetailFogWallInside), the debug view
    /// (RetailFogWallDebug: 1 the pass's whole cover in magenta). Followed live.
    /// RetailFogWallVeil: the milliseconds over which the veil clears after a jump out of the wall (0: none).
    void Configure(bool on, int inside, int debug, int veilMs);

    /// What the frame gives the pass.
    struct Frame
    {
        IDirect3DDevice9* device = nullptr;
        IDirect3DBaseTexture9* depth = nullptr;   ///< wxl.scene's INTZ
        float depthRange[4] = {};                 ///< zMin, 1 / (zMax - zMin), projA, projB
        float lens[4] = {};                       ///< xScale, yScale, 1 / width, 1 / height
        float window[4] = {};                     ///< the world's viewport in the texture
        float toWorld[3][4] = {};                 ///< view space back to world axes
        float camera[3] = {};
        uint32_t width = 0, height = 0;          ///< the render target's size
        const FogRecord* record = nullptr;        ///< this frame's height fog record (its colour), null: `plain`
        float plain[3] = {};                      ///< the client's fog colour
        int32_t mapId = -1;
        bool underwater = false;
        bool held = false;                        ///< the height fog held the last light state this frame
        float farClip = 0.0f;                     ///< the world's far clip (World::s_farClip), yards; 0: none sensible
    };

    /// The world is drawn: the wall over it when the map has a frontier and the camera is near enough to see it.
    void Draw(const Frame& frame);

    // --- Under a renderer that draws the GX stream itself: the wall as a volumetric fog (fog/VolumetricFog.hpp) ---

    /// RetailFogWallNative: 0 no wall there, 1 the volumetric wall (the fog style's wall members), 2 the same volume plain
    /// and unlit (the Direct3D 9 wall's look, to compare). Followed live.
    void ConfigureNative(int mode);
    int NativeMode();

    /// What such a frame gives the wall.
    struct NativeFrame
    {
        const wxl::GxNative* gx = nullptr;
        float depthRange[4] = {};                 ///< the world's projection, SceneApi.h's terms
        float lens[2] = {};
        float window[4] = {0.0f, 0.0f, 1.0f, 1.0f};
        float toWorld[3][4] = {};
        float toView[3][4] = {};
        float camera[3] = {};
        uint32_t width = 0, height = 0;           ///< the back buffer
        const FogRecord* record = nullptr;        ///< this frame's height fog record (its colour), null: `plain`
        float plain[3] = {};
        float sunColour[3] = {};                  ///< the light state's direct colour
        int32_t mapId = -1;
        bool underwater = false;
        bool held = false;
        float viewportWidth = 1.0f, viewportHeight = 1.0f;  ///< the world's viewport as shares of the target
        float farClip = 0.0f;                     ///< the world's far clip (World::s_farClip), yards; 0: none sensible
        const char* where = "";                   ///< for the log: the point of the frame it is written at
    };

    /// The volumetric fog's passes written: the wall (when the map has a frontier and the camera can see it) and the other
    /// sources (the map's VFOG and liquid fog volumes near the camera, null or empty: none), their
    /// densities added in the same froxels; nothing when none is there.
    void DrawNative(const NativeFrame& frame, const volumetric::Sources* sources = nullptr);

    /// The default-pool objects, before a Reset.
    void DeviceLost();
    /// Everything, when the device changes.
    void DeviceChanged();
    void AliveDefault(std::string& out);
}
