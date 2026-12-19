// SPDX-License-Identifier: GPL-3.0-or-later
// The volumetric fogs of retail maps (<map>_fogs.wdt), lit by the light's colours and the map's lights (the scene's
// wxl.maplight lamps, as the surfaces are lit: fog/VolumeLightGrid.hpp):
// read natively when the map changes, marched at half size and laid over the opaque world at the second liquid pass, after
// the height fog and before the water copies the scene (fog/FogPass.cpp calls Draw). Every use of a field that is not
// confirmed is described in fog/VolumeFogData.hpp.

#pragma once

#include <string>

#include "fog/FogStyles.hpp"
#include "fog/RetailFogPixel.hpp"
#include "fog/VolumetricFog.hpp"

#include <d3d9.h>

#include <cstdint>

namespace wxl_modern_adt::fog::volume
{
    /// On (the extension's Enabled setting), RetailVolumeFogDebug and RetailVolumeFogGridShift, followed live. The steps, level,
    /// density, top fade, edge noise and light softness are fixed (VolumeFog.cpp).
    void Configure(bool on, int debug, bool gridShift);
    bool On();

    /// What the frame gives the pass.
    struct Frame
    {
        IDirect3DDevice9* device = nullptr;
        IDirect3DBaseTexture9* depth = nullptr;
        uint32_t width = 0, height = 0;
        float depthRange[4] = {};
        float lens[4] = {};
        float window[4] = {};
        float toWorld[3][4] = {};
        const FogRecord* record = nullptr;
        float ambient[3] = {};   ///< the light state's ambient colour (wxl.scene.fog ambient)
        float direct[3] = {};    ///< its direct colour (wxl.scene.fog direct)
        float camera[3] = {};
        float sunDir[3] = {};
        float farClip = 1000.0f;
    };

    /// Draws this frame's volumes (none near: nothing).
    void Draw(const Frame& f);

    /// The default-pool objects released (OnDeviceLost, before the client releases its device resources).
    void DeviceLost();
    /// The names of its default-pool objects alive now, appended to `out` (", " between), for the release's log line.
    void AliveDefault(std::string& out);
    /// The device changed: everything released.
    void DeviceChanged();

    // --- Under a renderer that draws the GX stream itself: the volumes as sources of the volumetric fog
    // (fog/VolumetricFog.hpp), in place of this pass (a Direct3D 9 draw, never made there) ---

    /// RetailFogVolumesNative: 0 none, 1 as shipped (noise, light), 2 plain (no noise, unlit), 3 the debug view (each source
    /// in a colour of its own). Followed live.
    void ConfigureNative(int mode);
    int NativeMode();

    /// The map's VFOG near `camera` (fogLevel at most the pass's, closer than their far fade's end and the froxels' far end
    /// `farEnd`, volumetric::FarOf of the frame's far clip) as sources, the nearest first, at most volumetric::kMaxVfogs (the
    /// farther of them fading out by their rank's distance, as this pass's sixth); `out.vfogs` replaced. Returns how many
    /// were near before the cut.
    uint32_t NativeSources(const float (&camera)[3], float farEnd, const styles::Style& style, volumetric::Sources& out);
}
