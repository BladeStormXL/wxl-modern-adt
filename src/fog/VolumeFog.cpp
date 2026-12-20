// SPDX-License-Identifier: GPL-3.0-or-later
// The volumetric fogs of retail maps (see VolumeFog.hpp; the fields' uses in VolumeFogData.hpp).

#include "fog/VolumeFog.hpp"

#include "draw/ProgramLibrary.hpp"
#include "fog/VolumeFogData.hpp"
#include "fog/FogWallState.hpp"
#include "fog/VolumeFogDevice.hpp"
#include "fog/VolumeLightGrid.hpp"
#include "lights/MapLightUse.hpp"

#include "wxl/Log.hpp"
#include "wxl/offsets/CMap.hpp"
#include "wxl/offsets/free/S.hpp"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <unordered_set>
#include <vector>

namespace wxl_modern_adt::fog::volume
{
    namespace
    {
        namespace off = ::wxl::offsets;

        constexpr uint32_t kNoiseSize = 32;
        constexpr uint32_t kMaxVolumes = 6;
        /// One noise tile spans 48 yards (a chosen value; the boxes span 100 to 400).
        constexpr float kNoiseTilesPerYard = 1.0f / 48.0f;
        /// Henyey-Greenstein's g for the light the fog turns toward the camera (forward scattering, a little; a chosen value).
        constexpr float kPhaseG = 0.3f;
        /// The farthest a ray is marched over the sky, in yards (a chosen value).
        constexpr float kSkyReach = 2000.0f;

        bool g_on = true;
        // Fixed at the values chosen for the volumetric fog. The scene's map lights always light the volumes.
        constexpr int g_steps = 14;          // steps marched through each volume a pixel
        constexpr int g_level = 2;           // the volumes drawn: fogLevel at most this (the newer client's volumeFogLevel)
        constexpr float g_density = 1.0f;    // the volumes' density times this (1: as read, a chosen unit)
        constexpr float g_topFade = 20.0f;   // yards over which a volume's density fades to 0 below its top (a chosen value)
        constexpr float g_edgeNoise = 0.4f;  // how much a coarse noise moves a volume's surface (a chosen value); 0.400000006 installed
        constexpr float g_softness = 0.5f;   // the least distance a map light is seen from: 1.5 yards plus this times half its reach (a chosen value)
        int g_debug = 0;
        bool g_shift = true;
        /// The minute's grid builds: whole and shifted, their processor time (ms) and worst.
        struct Builds
        {
            uint32_t whole = 0, shifted = 0;
            double wholeMs = 0.0, shiftedMs = 0.0, worstWhole = 0.0, worstShifted = 0.0;
        } g_buildTimes;
        float g_lampPeak = 0.0f, g_skyPeak = 0.0f, g_scalePeak = 0.0f;
        uint32_t g_builds = 0;

        /// Whether a volume reaches past the fog wall's "chunks" frontier (its box's footprint over a cell past it). Such a
        /// volume is the map's own edge fog (map 2863's 4920, 4922 and 4924: boxes 800 to 900 yards long, 655 to 900 high, of
        /// 0.125 to 0.25 a yard, across its frontier): the wall stands for it, and drawn it rose out of the wall as dark
        /// columns. It is left out (told once a volume).
        std::unordered_set<uint32_t> g_pastTold;
        bool PastFrontier(const FogVolumeDef& v, const VolumeBox& b)
        {
            float ex = 0.0f, ey = 0.0f;
            for (int a = 0; a < 3; ++a) {
                ex += std::fabs(b.axis[a][0]) * b.half[a];
                ey += std::fabs(b.axis[a][1]) * b.half[a];
            }
            if (!wall::detail::PastFrontierIn(b.centre[0] - ex, b.centre[1] - ey, b.centre[0] + ex, b.centre[1] + ey))
                return false;
            if (g_pastTold.insert(v.id).second)
                wxl::Log::Info("fog volumes: VFOG {} (centre ({:.0f}, {:.0f}, {:.0f}), {:.0f} x {:.0f} x {:.0f} yards) reaches past the fog wall's "
                               "frontier (the impassable chunks): left out, the wall stands for it",
                               v.id, b.centre[0], b.centre[1], b.centre[2], 2.0f * b.half[0], 2.0f * b.half[1], 2.0f * b.half[2]);
            return true;
        }

        std::string g_map;
        std::vector<FogVolumeDef> g_defs;
        std::vector<WXL_MapLightLamp> g_lamps;   // the lamps reaching the grid's box, as the grid was last built
        LightGrid g_grid;
        std::vector<uint8_t> g_noise;
        device::VolumeFogDevice g_gpu;
        std::unordered_set<uint32_t> g_told;
        bool g_errorTold = false;

        // The minute's counters.
        uint64_t g_minuteStart = 0;
        uint32_t g_frames = 0, g_volumeSum = 0, g_lightSum = 0;

        bool ReadFile(const char* name, std::vector<uint8_t>& out)
        {
            void* file = nullptr;
            if (!reinterpret_cast<int32_t(__stdcall*)(const char*, void**)>(off::SFileOpenFile)(name, &file) || !file)
                return false;
            const uint32_t size = reinterpret_cast<uint32_t(__stdcall*)(void*, uint32_t*)>(off::SFileGetFileSize)(file, nullptr);
            bool ok = size > 0 && size <= (16u << 20);
            if (ok) {
                out.resize(size);
                uint32_t read = 0;
                ok = reinterpret_cast<off::SFileReadFileFn>(off::SFileReadFile)(file, out.data(), size, &read, nullptr, 0) && read == size;
            }
            reinterpret_cast<int32_t(__stdcall*)(void*)>(off::SFileCloseFile)(file);
            return ok;
        }

        lights::MapLightUse& MapLights()
        {
            static lights::MapLightUse use("the volumetric fog's lamps");
            return use;
        }

        /// The map's fogs file, when its directory name changes.
        void Load()
        {
            const char* name = reinterpret_cast<const char*>(off::CMap::mapName);
            if (!name || !name[0] || g_map == name)
                return;
            g_map = name;
            g_defs.clear();
            g_told.clear();
            char path[260];
            std::vector<uint8_t> bytes;
            std::string why;
            std::snprintf(path, sizeof path, "World\\Maps\\%s\\%s_fogs.wdt", name, name);
            if (!ReadFile(path, bytes))
                wxl::Log::Info("volume fog: {} has no {}: no volumetric fog", g_map, path);
            else if (!ReadFogVolumes(bytes.data(), bytes.size(), g_defs, why))
                wxl::Log::Warn("volume fog: {} is not read: {}", path, why);
            uint32_t extras = 0, drawn = 0;
            for (const FogVolumeDef& v : g_defs) {
                extras += v.hasExtra;
                drawn += static_cast<int>(v.level) <= g_level;
            }
            if (!g_defs.empty())
                wxl::Log::Info("volume fog: map {}: {} volumes in its _fogs.wdt ({} with a VFEX), {} at fogLevel <= {}; "
                               "the map's lights are the scene's (wxl.maplight)",
                               g_map, g_defs.size(), extras, drawn, g_level);
        }

        void TellVolume(const FogVolumeDef& v, const VolumeBox& b)
        {
            if (!g_told.insert(v.id).second)
                return;
            const float yaw = std::atan2(b.axis[0][1], b.axis[0][0]) * 57.29578f;
            wxl::Log::Info("volume fog: VFOG {} drawn: centre ({:.1f}, {:.1f}, {:.1f}), box {:.0f} x {:.0f} x {:.0f} yards ({}) turned {:.0f} degrees, "
                           "colour ({:.3f}, {:.3f}, {:.3f}); density {:.4g} a yard (intensity[0]), noise {:.2f} (intensity[1]), halved every "
                           "{:.0f} yards up (intensity[2]), the box's inscribed ellipsoid softened over {:.2f} of its radius (radius[2] {:.2f}), "
                           "gone between {:.0f} and {:.0f} yards (radius[0] {:.0f}, radius[1] {:.0f}), noise scrolled over {} / {} / {} ms "
                           "(animationPeriods); flags {:#x}, shape model {} (not drawn: the ellipsoid), fogLevel {}; every use not confirmed",
                           v.id, b.centre[0], b.centre[1], b.centre[2], 2 * b.half[0], 2 * b.half[1], 2 * b.half[2],
                           v.hasExtra ? "VFEX sizes" : "no VFEX: 40 yards", yaw, b.colour[0], b.colour[1], b.colour[2], b.density, b.noise,
                           b.falloff, b.soft, v.radius[2], b.fadeStart, b.fadeEnd, v.radius[0], v.radius[1], v.periods[0], v.periods[1],
                           v.periods[2], v.flags, v.model, v.level);
        }

        void Count(uint32_t volumes, uint32_t lights)
        {
            const uint64_t now = GetTickCount64();
            if (!g_minuteStart)
                g_minuteStart = now;
            ++g_frames, g_volumeSum += volumes, g_lightSum += lights;
            if (now - g_minuteStart < 60000)
                return;
            wxl::Log::Info("volume fog: the last minute: {} frames drew volumes, {:.2f} volumes and {:.2f} point lights a frame, {} steps, "
                           "half-size target {}; the light state's ambient + direct at most {:.2f}; the lamps' grid built {} times, its largest "
                           "sum {:.2f} (surface curve, softness {:.2f}: least distance {:.1f} yards + {:.2f} of the reach), times the map lights' "
                           "scale at most {:.2f}; the light held under 1 a channel; debug view {}",
                           g_frames, g_frames ? static_cast<double>(g_volumeSum) / g_frames : 0.0,
                           g_frames ? static_cast<double>(g_lightSum) / g_frames : 0.0, g_steps,
                           g_gpu.TargetFormat() == D3DFMT_A16B16G16R16F ? "16-bit float" : "8-bit", g_skyPeak, g_builds, g_lampPeak, g_softness,
                           kLampMinRadius, 0.5f * g_softness, g_scalePeak, g_debug);
            const device::VolumeFogDevice::Uploads up = g_gpu.TakeUploads();
            const Builds& b = g_buildTimes;
            wxl::Log::Info("volume fog: the lamps' grid, the last minute: {} builds whole ({:.3f} ms each on average, at most {:.3f}), {} "
                           "shifted with the camera ({:.3f} ms each on average, at most {:.3f}; RetailVolumeFogGridShift {}: the cells both "
                           "grids share kept, the new ones summed, the same texels to the bit); {} uploads ({:.3f} ms each on average, at "
                           "most {:.3f}); {:.3f} ms a frame in all",
                           b.whole, b.whole ? b.wholeMs / b.whole : 0.0, b.worstWhole, b.shifted, b.shifted ? b.shiftedMs / b.shifted : 0.0,
                           b.worstShifted, g_shift ? "on" : "off", up.count, up.count ? up.ms / up.count : 0.0, up.worst,
                           g_frames ? (b.wholeMs + b.shiftedMs + up.ms) / g_frames : 0.0);
            g_buildTimes = {};
            wxl::Log::Info("volume fog: tops fade over {:.0f} yards, edges cut by noise {:.2f} (chosen values)",
                           g_topFade, g_edgeNoise);
            g_minuteStart = now, g_frames = g_volumeSum = g_lightSum = 0;
            g_skyPeak = g_lampPeak = g_scalePeak = 0.0f;
            g_builds = 0;
        }

        void Row(float (&rows)[77][4], int at, float x, float y, float z, float w)
        {
            rows[at][0] = x, rows[at][1] = y, rows[at][2] = z, rows[at][3] = w;
        }
    }

    void Configure(bool on, int debug, bool gridShift)
    {
        if (gridShift != g_shift)
            wxl::Log::Info("volume fog: RetailVolumeFogGridShift {} -> {} (the lamps' grid {} as the camera moves)", g_shift ? "on" : "off",
                           gridShift ? "on" : "off", gridShift ? "shifted, the new cells summed" : "built whole");
        g_shift = gridShift;
        g_debug = std::clamp(debug, 0, 3);
        g_on = on;
    }

    bool On() { return g_on; }

    void Draw(const Frame& f)
    {
        if (!draw::programs::Ready(draw::programs::Feature::VolumeFog) || !g_on || !f.device || !f.depth || !f.record)
            return;
        Load();
        if (g_defs.empty())
            return;

        // The volumes near enough, nearest first, at most six; past six, the farther ones fade out by their rank's distance (the
        // seventh's), so one leaving the set as the camera moves goes smoothly (a cut set popped volumes in and out).
        struct Candidate
        {
            float distance, fade;
            const FogVolumeDef* def;
            VolumeBox box;
        };
        std::vector<Candidate> nearby;
        for (const FogVolumeDef& v : g_defs) {
            if (static_cast<int>(v.level) > g_level)
                continue;
            const VolumeBox b = BoxOf(v);
            const float distance = DistanceToBox(b, f.camera);
            const float fade = DistanceFade(b, distance);
            if (fade > 0.0f && distance < f.farClip && b.density > 0.0f && !PastFrontier(v, b))
                nearby.push_back({distance, fade, &v, b});
        }
        std::sort(nearby.begin(), nearby.end(), [](const Candidate& a, const Candidate& b) { return a.distance < b.distance; });
        if (nearby.size() > kMaxVolumes) {
            const float cutoff = nearby[kMaxVolumes].distance;
            nearby.resize(kMaxVolumes);
            for (Candidate& c : nearby)
                if (cutoff > 0.0f) {
                    const float x = std::clamp((c.distance - 0.7f * cutoff) / (0.3f * cutoff), 0.0f, 1.0f);
                    c.fade *= 1.0f - x * x * (3.0f - 2.0f * x);
                }
        }
        if (nearby.empty())
            return;
        // The lamps: every map light of the grid's reach (the scene's Lamps over the grid's box, asked when the grid is built
        // again: the camera's cell, the softness or the lights' generation changed), summed with the surfaces' curve and colour
        // (VolumeLightGrid.hpp), times the map lights' scale now (the day); none without the service or the map's lights.
        const wxl::MapLight* map = MapLights().Get();
        const float lampScale = map ? map->ColourScale() : 0.0f;
        const uint32_t generation = map ? map->Generation() : 0u;
        LARGE_INTEGER t0, t1, hz;
        QueryPerformanceCounter(&t0);
        if (lampScale > 0.0f && LightGridStale(g_grid, f.camera, g_softness, generation)) {
            float box[6];
            LightGridBox(f.camera, box);
            uint32_t reached = 0;
            map->Lamps(box, nullptr, 0, &reached);
            g_lamps.resize(reached);
            g_lamps.resize(map->Lamps(box, g_lamps.data(), reached));
            BuildLightGrid(g_lamps, generation, f.camera, g_softness, g_grid, g_shift);
            QueryPerformanceCounter(&t1);
            QueryPerformanceFrequency(&hz);
            const double ms = 1000.0 * static_cast<double>(t1.QuadPart - t0.QuadPart) / static_cast<double>(hz.QuadPart);
            if (g_grid.shifted)
                ++g_buildTimes.shifted, g_buildTimes.shiftedMs += ms, g_buildTimes.worstShifted = (std::max)(g_buildTimes.worstShifted, ms);
            else
                ++g_buildTimes.whole, g_buildTimes.wholeMs += ms, g_buildTimes.worstWhole = (std::max)(g_buildTimes.worstWhole, ms);
            ++g_builds;
            g_lampPeak = std::max(g_lampPeak, g_grid.peak);
        }
        const uint32_t lights = lampScale > 0.0f ? g_grid.lights : 0;
        g_scalePeak = std::max(g_scalePeak, lampScale);

        device::VolumeFogFrame frame{};
        float(&r)[77][4] = frame.march;
        std::memcpy(r[0], f.record->f, sizeof f.record->f);
        std::memcpy(r[14], f.depthRange, sizeof f.depthRange);
        std::memcpy(r[15], f.lens, sizeof f.lens);
        std::memcpy(r[16], f.window, sizeof f.window);
        std::memcpy(r[17], f.toWorld, sizeof f.toWorld);
        Row(r, 20, static_cast<float>(g_steps), 1.0f / static_cast<float>(g_steps), std::min(f.farClip, kSkyReach), g_edgeNoise);
        // Lit by the light state's ambient and direct colours (a chosen value: retail lights its froxels on its compute shaders).
        Row(r, 21, f.ambient[0], f.ambient[1], f.ambient[2], kPhaseG);
        Row(r, 22, f.direct[0], f.direct[1], f.direct[2], 0.0f);
        Row(r, 23, f.sunDir[0], f.sunDir[1], f.sunDir[2], static_cast<float>(g_debug));
        g_skyPeak = std::max({g_skyPeak, f.ambient[0] + f.direct[0], f.ambient[1] + f.direct[1], f.ambient[2] + f.direct[2]});
        const uint64_t ms = GetTickCount64();
        for (uint32_t i = 0; i < nearby.size(); ++i) {
            const Candidate& n = nearby[i];
            const VolumeBox& b = n.box;
            const int at = 24 + 6 * static_cast<int>(i);
            Row(r, at, b.centre[0] - f.camera[0], b.centre[1] - f.camera[1], b.centre[2] - f.camera[2], b.density * n.fade * g_density);
            const float extraW[3] = {b.noise, b.falloff, b.soft};
            for (int a = 0; a < 3; ++a)
                Row(r, at + 1 + a, b.axis[a][0] / b.half[a], b.axis[a][1] / b.half[a], b.axis[a][2] / b.half[a], extraW[a]);
            Row(r, at + 4, b.colour[0], b.colour[1], b.colour[2], b.half[2]);
            float scroll[3];
            NoiseOffset(*n.def, ms, scroll);
            float offset[3];
            for (int a = 0; a < 3; ++a) {
                const double o = static_cast<double>(f.camera[a]) * kNoiseTilesPerYard + scroll[a];
                offset[a] = static_cast<float>(o - std::floor(o));
            }
            Row(r, at + 5, offset[0], offset[1], offset[2], kNoiseTilesPerYard);
            TellVolume(*n.def, b);
        }
        Row(r, 60, g_grid.origin[0] - f.camera[0], g_grid.origin[1] - f.camera[1], g_grid.origin[2] - f.camera[2], lampScale);
        Row(r, 61, 1.0f / (LightGrid::kX * LightGrid::kCell), 1.0f / (LightGrid::kY * LightGrid::kCell), 1.0f / (LightGrid::kZ * LightGrid::kCell),
            LightGrid::kRange);
        Row(r, 76, static_cast<float>(lights), static_cast<float>(nearby.size()), 0.0f, g_topFade);
        frame.fullWidth = f.width;
        frame.fullHeight = f.height;
        std::memcpy(frame.depthRange, f.depthRange, sizeof frame.depthRange);

        if (g_noise.empty())
            g_noise = MakeNoise(kNoiseSize, 0x5EEDu);
        const char* error = "";
        if (!g_gpu.Draw(f.device, f.depth, frame, g_noise, kNoiseSize, lampScale > 0.0f ? &g_grid : nullptr, &error)) {
            if (!g_errorTold) {
                g_errorTold = true;
                wxl::Log::Warn("volume fog: not drawn: {}", error);
            }
            return;
        }
        Count(static_cast<uint32_t>(nearby.size()), lights);
    }

    void DeviceLost() { g_gpu.ReleaseDefault(); }

    void AliveDefault(std::string& out)
    {
        const auto add = [&](bool alive, const char* name) {
            if (!alive)
                return;
            if (!out.empty())
                out += ", ";
            out += name;
        };
        add(g_gpu.HasTarget(), "the volumetric fog's half-size target");
        add(g_gpu.HasNoise(), "the volumetric fog's noise");
        add(g_gpu.HasLamps(), "the volumetric fog's lamps' grid");
        add(g_gpu.HasBlock(), "the volumetric fog's state block");
    }

    void DeviceChanged() { g_gpu.Release(); }

    // --- The VFOG as sources of the native volumetric fog ---

    namespace
    {
        int g_nativeMode = 1;
        std::string g_nativeMap;
        std::unordered_set<uint32_t> g_nativeTold;
        uint64_t g_nativeClock = 0;

        void TellNative(const FogVolumeDef& v, const volumetric::Vfog& f, float distance)
        {
            if (!g_nativeTold.insert(v.id).second)
                return;
            wxl::Log::Info("fog volumes (native): VFOG {} a source of the volumetric fog ({:.0f} yards from the camera): centre ({:.1f}, {:.1f}, "
                           "{:.1f}), {} {:.0f} x {:.0f} x {:.0f} yards ({}), colour ({:.3f}, {:.3f}, {:.3f}), density {:.4g} a yard (intensity[0]), "
                           "edge over {:.2f} of half its largest size (_unk18) to the power {:.2f} (radius[2]), gone at {:.0f} yards of view depth "
                           "over {:.0f} (radius[0], radius[1]), {:.2f} of its density near the eye back over {:.0f} yards (intensity[1], "
                           "intensity[2]), noise drifting a tile every {} / {} ms (animationPeriods[2], [3]); flags {:#x}, fogLevel {}; retail's "
                           "material injection program (sourced), every field's use not confirmed",
                           v.id, distance, f.centre[0], f.centre[1], f.centre[2], f.ellipsoid ? "an ellipsoid in" : "a box", f.size[0], f.size[1],
                           f.size[2], v.hasExtra ? "VFEX sizes" : "no VFEX: 40 yards",
                           f.colour[0], f.colour[1], f.colour[2], f.density, f.softness, f.exponent, f.farStart, f.farWidth, f.nearDensity,
                           f.nearDistance, v.periods[2], v.periods[3], v.flags, v.level);
        }
    }

    void ConfigureNative(int mode)
    {
        mode = std::clamp(mode, 0, 3);
        if (mode != g_nativeMode)
            wxl::Log::Info("fog volumes: RetailFogVolumesNative {} (under a renderer of the GX stream: {})", mode,
                           mode == 0   ? "no VFOG nor liquid fog volumes"
                           : mode == 1 ? "the VFOG and the liquid fog volumes as sources of the volumetric fog"
                           : mode == 2 ? "the same plain and unlit, to compare"
                                       : "the debug view: the wall red, a VFOG green, a liquid fog blue");
        g_nativeMode = mode;
    }

    int NativeMode() { return g_nativeMode; }

    uint32_t NativeSources(const float (&camera)[3], float farEnd, const styles::Style& style, volumetric::Sources& out)
    {
        out.vfogs.clear();
        if (!g_on || !g_nativeMode)
            return 0;
        Load();
        if (g_defs.empty())
            return 0;
        if (g_nativeMap != g_map) {
            g_nativeMap = g_map;
            g_nativeTold.clear();
            uint32_t drawn = 0, boxes = 0;
            for (const FogVolumeDef& v : g_defs) {
                drawn += static_cast<int>(v.level) <= g_level;
                boxes += static_cast<int>(v.level) <= g_level && v.model == 0;
            }
            wxl::Log::Info("fog volumes (native): map {}: {} VFOG of its _fogs.wdt at fogLevel <= {} as sources of the volumetric fog ({} boxes: "
                           "model 0, the errorcube; {} ellipsoids: a shape model), the {} nearest a frame at most; the scene's map lights do not "
                           "light them there (the Direct3D 9 pass's grid is not made)",
                           g_map, drawn, g_level, boxes, drawn - boxes, volumetric::kMaxVfogs);
        }
        struct Candidate
        {
            float distance;
            const FogVolumeDef* def;
        };
        std::vector<Candidate> nearby;
        for (const FogVolumeDef& v : g_defs) {
            if (static_cast<int>(v.level) > g_level || !(v.intensity[0] > 0.0f))
                continue;
            const VolumeBox b = BoxOf(v);
            const float distance = DistanceToBox(b, camera);
            if (distance < std::max(v.radius[0], 1.0f) && distance < farEnd && !PastFrontier(v, b))
                nearby.push_back({distance, &v});
        }
        std::sort(nearby.begin(), nearby.end(), [](const Candidate& a, const Candidate& b) { return a.distance < b.distance; });
        const uint32_t nearCount = static_cast<uint32_t>(nearby.size());
        // Past the most a frame takes, the farther ones fade out by the next one's distance (as this pass's sixth).
        float cutoff = 0.0f;
        if (nearby.size() > volumetric::kMaxVfogs) {
            cutoff = nearby[volumetric::kMaxVfogs].distance;
            nearby.resize(volumetric::kMaxVfogs);
        }
        if (!g_nativeClock)
            g_nativeClock = GetTickCount64();
        const double seconds = static_cast<double>(GetTickCount64() - g_nativeClock) / 1000.0;
        const float scale = std::max(style.vfogNoiseScale, 1.0f);
        const float tiles[2] = {1.0f / scale, 2.0f / scale};
        for (const Candidate& c : nearby) {
            float fade = 1.0f;
            if (cutoff > 0.0f) {
                const float x = std::clamp((c.distance - 0.7f * cutoff) / (0.3f * cutoff), 0.0f, 1.0f);
                fade = 1.0f - x * x * (3.0f - 2.0f * x);
            }
            const volumetric::Vfog f = NativeVfog(*c.def, camera, seconds, tiles, style.vfogDensity * fade);
            out.vfogs.push_back(f);
            TellNative(*c.def, f, c.distance);
        }
        out.vfogTiles[0] = tiles[0], out.vfogTiles[1] = tiles[1];
        return nearCount;
    }
}
