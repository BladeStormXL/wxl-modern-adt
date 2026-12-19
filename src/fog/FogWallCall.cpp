// SPDX-License-Identifier: GPL-3.0-or-later
// The call of the fog wall (fog/FogWall.hpp) from the retail fog: the world's view rows of wxl.scene.fog, the projection taken
// where the world's camera is on the device, and the wall's frame made of them and of this frame's record, for the Direct3D 9
// wall and the native one.

#include "fog/FogShared.hpp"

#include "fog/FogStyles.hpp"
#include "fog/FogWall.hpp"
#include "fog/VolumeFog.hpp"

#include "wxl/Log.hpp"

#include <d3d9.h>

#include <cmath>
#include <cstring>

namespace wxl_modern_adt::fog
{
    using namespace detail;

    namespace
    {
        /// The frame whose wall is drawn (once a frame: at FFX::Finish, else at the world's end).
        uint32_t g_wallFrame = ~0u;

        /// The world's far clip (the player's view distance): wxl.scene.fog's viewDistance (World::s_farClip after
        /// RetailViewDistance), else the day and night code's; 0 when neither holds one. The froxels end there and the wall
        /// marches that far (fog/FarClip.hpp FarOf).
        float FarClipOf(const WXL_SceneFogState& state) { return state.viewDistance > 0.0f ? state.viewDistance : state.farClip; }

        /// The fog wall over the whole world, at its end (fog/FogWall.hpp): the scene's depth, this frame's record for its
        /// colour (else the client's fog colour).
        /// The fog wall as the volumetric fog of a renderer of the GX stream: its passes written now. `onDevice`: the
        /// world's camera is on the client's device (FFX::Finish), else the view and projection of OnWorldSceneEnd.
        void WallNative(const wxl::GxNative& gx, const char* where, bool onDevice)
        {
            if (!wall::NativeMode() && !volume::NativeMode())
                return;
            if (gx.ApiVersion() < 2) {
                static bool s_told = false;
                if (!s_told) {
                    s_told = true;
                    wxl::Log::Info("fog wall (native): the renderer's wxl.gxnative is version {}: no compute passes, no volumes: no wall there",
                                   gx.ApiVersion());
                }
                return;
            }
            {
                static const char* s_where = nullptr;
                if (s_where != where) {
                    s_where = where;
                    wxl::Log::Info("fog wall (native): written {}", where);
                }
            }
            // The projection now on the device (onDevice) or OnWorldSceneEnd's: both after the outer viewport was put back,
            // given the world's depth range (read with 0..1, the whole world stood within 3.3 yards of the eye).
            NativeProjection projection;
            if (onDevice) {
                projection = WorldDepthOf(ReadProjection(), "by the volumetric fog at FFX::Finish");
            } else if (g_sceneProjectionFrame == g_frames) {
                projection = WorldDepthOf(g_sceneProjection, "by the volumetric fog at the world's end");
            }
            WXL_SceneFogState state{};
            float toView[3][4] = {}, toWorld[3][4] = {};
            const bool rows = ReadFog(state) && ViewOf(state, toView, toWorld);
            if (!rows || !projection.valid) {
                static bool s_told = false;
                if (!s_told) {
                    s_told = true;
                    wxl::Log::Warn("fog wall (native): the world's {} not readable {} (frame {}): no wall this frame",
                                   !rows ? "view (wxl.scene.fog)" : "projection", where, g_frames);
                }
                return;
            }
            const WXL_GxNativeFrame frame = gx.Frame();
            wall::NativeFrame f;
            f.gx = &gx;
            std::memcpy(f.depthRange, projection.depthRange, sizeof f.depthRange);
            f.lens[0] = projection.lens[0], f.lens[1] = projection.lens[1];
            std::memcpy(f.window, projection.window, sizeof f.window);
            f.viewportWidth = projection.u1 - projection.u0;
            f.viewportHeight = projection.v1 - projection.v0;
            std::memcpy(f.toWorld, toWorld, sizeof f.toWorld);
            std::memcpy(f.toView, toView, sizeof f.toView);
            const C3Vector camera = CameraPosition();
            f.camera[0] = camera.x, f.camera[1] = camera.y, f.camera[2] = camera.z;
            f.width = frame.width, f.height = frame.height;
            f.record = g_recordFrame == g_frames ? &g_record : nullptr;
            const auto* c = reinterpret_cast<const uint8_t*>(&Info().m_fog.m_color);   // b, g, r, a
            f.plain[0] = c[2] / 255.0f, f.plain[1] = c[1] / 255.0f, f.plain[2] = c[0] / 255.0f;
            // The sun's colour: the light state's direct colour (wxl.scene.fog direct), the frame's or the last.
            if (g_lightFrame != ~0u) {
                f.sunColour[0] = g_direct[0], f.sunColour[1] = g_direct[1], f.sunColour[2] = g_direct[2];
            } else {
                f.sunColour[0] = f.sunColour[1] = f.sunColour[2] = 0.8f;   // a chosen value: no state seen yet
            }
            f.mapId = MapId();
            f.underwater = UnderwaterLiquid() != 0;
            f.held = g_heldThisFrame;
            f.where = where;
            f.farClip = FarClipOf(state);
            const float farEnd = volumetric::FarOf(f.farClip);
            // The other sources: the map's VFOG and liquid fog volumes near the camera, on a world lit by the
            // retail tables, not under a liquid (as their Direct3D 9 passes).
            static volumetric::Sources s_sources;
            s_sources.vfogs.clear();
            s_sources.liquids.clear();
            const int mode = volume::NativeMode();
            // The light state's ambient (a VFOG's light).
            if (g_lightFrame != ~0u) {
                s_sources.ambient[0] = g_ambient[0], s_sources.ambient[1] = g_ambient[1], s_sources.ambient[2] = g_ambient[2];
            } else {
                s_sources.ambient[0] = s_sources.ambient[1] = s_sources.ambient[2] = 0.4f;   // a chosen value: no state seen yet
            }
            if (mode && !f.underwater && RetailServed()) {
                const styles::Style& style = styles::Shown();
                s_sources.mode = mode;
                volume::NativeSources(f.camera, farEnd, style, s_sources);
                NativeLiquids(camera, style, s_sources);
                s_sources.anisotropy = style.vfogAnisotropy;
                s_sources.sunStrength = style.vfogLight;
                s_sources.vfogInWall = style.vfogInWall;
                s_sources.vfogNoise = mode == 2 ? 0.0f : style.vfogNoise;
                s_sources.liquidNoise = mode == 2 ? 0.0f : style.liquidFogNoise;
            }
            wall::DrawNative(f, &s_sources);
        }
    }

    namespace detail
    {
        void Wall(const char* where, bool onDevice)
        {
            if (!g_installed || g_wallFrame == g_frames)
                return;
            if (const wxl::GxNative* gx = NativeNow()) {
                g_wallFrame = g_frames;
                WallNative(*gx, where, onDevice);
                return;
            }
            if (!g_device)
                return;
            g_wallFrame = g_frames;
            {
                static const char* s_where = nullptr;
                if (s_where != where) {
                    s_where = where;
                    wxl::Log::Info("fog wall: drawn {}", where);
                }
            }
            wxl::Scene* scene = SceneNow();
            if (!scene)
                return;
            const WXL_SceneFrame frame = scene->Frame();
            auto* depth = static_cast<IDirect3DBaseTexture9*>(scene->DepthTexture());
            if (!frame.valid || frame.stage < WXL_SCENE_STAGE_OPAQUE || !depth)
                return;
            IDirect3DSurface9* target = nullptr;
            D3DSURFACE_DESC desc{};
            if (SUCCEEDED(g_device->GetRenderTarget(0, &target)) && target) {
                target->GetDesc(&desc);
                target->Release();
            }
            if (desc.Width != frame.width || desc.Height != frame.height)
                return;
            wall::Frame f;
            WXL_SceneFogState state{};
            float toView[3][4] = {};
            if (!ReadFog(state) || !ViewOf(state, toView, f.toWorld)) {
                static bool s_told = false;
                if (!s_told) {
                    s_told = true;
                    wxl::Log::Info("fog wall: no world view rows this frame (wxl.scene.fog holds none): the wall left out");
                }
                return;
            }
            const float range = frame.zMax - frame.zMin;
            if (!(range > 0.0f) || !std::isfinite(frame.xScale) || !std::isfinite(frame.yScale) || frame.xScale == 0.0f || frame.yScale == 0.0f)
                return;
            f.device = g_device;
            f.depth = depth;
            f.width = frame.width, f.height = frame.height;
            f.depthRange[0] = frame.zMin, f.depthRange[1] = 1.0f / range, f.depthRange[2] = frame.projA, f.depthRange[3] = frame.projB;
            f.lens[0] = frame.xScale, f.lens[1] = frame.yScale;
            f.lens[2] = 1.0f / static_cast<float>(frame.width), f.lens[3] = 1.0f / static_cast<float>(frame.height);
            const float spanU = frame.viewport[2] - frame.viewport[0], spanV = frame.viewport[3] - frame.viewport[1];
            f.window[0] = frame.viewport[0], f.window[1] = frame.viewport[1];
            f.window[2] = spanU > 0.0f ? 1.0f / spanU : 1.0f, f.window[3] = spanV > 0.0f ? 1.0f / spanV : 1.0f;
            const C3Vector camera = CameraPosition();
            f.camera[0] = camera.x, f.camera[1] = camera.y, f.camera[2] = camera.z;
            f.record = g_recordFrame == g_frames ? &g_record : nullptr;
            const auto* c = reinterpret_cast<const uint8_t*>(&Info().m_fog.m_color);   // b, g, r, a
            f.plain[0] = c[2] / 255.0f, f.plain[1] = c[1] / 255.0f, f.plain[2] = c[0] / 255.0f;
            f.mapId = MapId();
            f.underwater = UnderwaterLiquid() != 0;
            f.held = g_heldThisFrame;
            f.farClip = FarClipOf(state);
            wall::Draw(f);
        }
    }

    void WorldSceneEnd()
    {
        // The projection, for a native pass at the world's end (the Direct3D 9 pass has wxl.scene's), and for the native
        // wall's.
        if (g_frameNative || NativeNow()) {
            g_sceneProjection = ReadProjection();
            if (g_sceneProjection.valid)
                g_sceneProjectionFrame = g_frames;
        }
    }
}
