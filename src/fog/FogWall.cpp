// SPDX-License-Identifier: GPL-3.0-or-later
// The fog wall at the frontier of a map's playable area (see FogWall.hpp): the Direct3D 9 wall and the frontier. The native wall
// is FogWallNative.cpp.

#include "fog/FogWall.hpp"

#include "client/Types.hpp"
#include "draw/ProgramLibrary.hpp"
#include "bind/Liquids.hpp"
#include "fog/FogStyleFile.hpp"
#include "fog/FogWallDevice.hpp"
#include "fog/FogWallFrontier.hpp"
#include "fog/FogWallShape.hpp"
#include "fog/FogWallState.hpp"

#include "wxl/Log.hpp"
#include "wxl/offsets/CMap.hpp"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <string>
#include <vector>

namespace wxl_modern_adt::fog::wall
{
    namespace detail
    {
        bool g_on = true;
        int g_debug = 0;
        Params g_params;
        int g_veilMs = 1500;
        bool g_lastValid = false;
        float g_last[3] = {};
        float g_lastInside = 0.0f;
        uint64_t g_veilStart = 0;
        uint32_t g_veils = 0;

        float VeilNow(uint64_t now)
        {
            if (!g_veilStart || g_veilMs <= 0)
                return 0.0f;
            const uint64_t since = now - g_veilStart;
            if (since < kVeilHold)
                return 1.0f;
            const float x = std::clamp(static_cast<float>(since - kVeilHold) / static_cast<float>(g_veilMs), 0.0f, 1.0f);
            if (x >= 1.0f) {
                g_veilStart = 0;
                return 0.0f;
            }
            return 1.0f - x * x * (3.0f - 2.0f * x);
        }

        int32_t g_map = -1;
        Shape g_shape;
        Field g_field;
        styles::Frontier g_kind = styles::Frontier::File;
        ChunkMask g_chunks;
        ChunkMask g_past;
        uint32_t g_enclosed = 0;
        HeightGrid g_heights;
        std::vector<uint32_t> g_heightDirty;
    }

    using namespace detail;

    namespace
    {
        /// The centre pixel read back before and after the pass (a trace): at a map's first draw, then once a minute while the
        /// camera is in the wall's band or past it.
        bool g_probeDue = true;
        bool g_probeFirst = true;

        device::FogWallDevice g_gpu;

        /// The field's texels.
        std::vector<uint32_t> g_texels;
        uint32_t g_version = 0;
        std::string g_source;

        /// The server's boundary file's name (map_boundary.json of its map-boundary tool, copied beside the DLL as it is).
        constexpr const char* kBoundaryFile = "map_boundary.json";

        /// The server's boundary file beside this extension's DLL (FogWallFrontier.hpp), read again at each new map.
        std::string BoundaryPath()
        {
            HMODULE module = nullptr;
            char path[MAX_PATH] = {};
            if (!GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                    reinterpret_cast<LPCSTR>(&BoundaryPath), &module) ||
                !GetModuleFileNameA(module, path, MAX_PATH))
                return kBoundaryFile;
            std::string dir = path;
            const size_t slash = dir.find_last_of("\\/");
            return (slash == std::string::npos ? std::string() : dir.substr(0, slash + 1)) + kBoundaryFile;
        }

        /// The map's frontier from the file, and what it was made from for the log; empty: the map has none.
        Shape ShapeOf(int32_t mapId, std::string& source)
        {
            source.clear();
            const std::string path = BoundaryPath();
            std::FILE* file = std::fopen(path.c_str(), "rb");
            if (!file) {
                static bool s_told = false;
                if (!s_told) {
                    s_told = true;
                    wxl::Log::Info("fog wall: no boundary file ({}): no map has a frontier, no wall", path);
                }
                return {};
            }
            std::string text;
            char buffer[4096];
            for (size_t n; (n = std::fread(buffer, 1, sizeof buffer, file)) > 0;)
                text.append(buffer, n);
            std::fclose(file);
            std::vector<MapFrontier> maps;
            std::string error;
            if (!ParseBoundary(text, maps, error)) {
                wxl::Log::Warn("fog wall: the boundary file {} is refused ({}): no wall", path, error);
                return {};
            }
            for (const MapFrontier& m : maps) {
                if (m.mapId != mapId)
                    continue;
                source = path + ":";
                char line[200];
                for (const MapFrontier::Note& n : m.notes) {
                    std::snprintf(line, sizeof line, " shape %d (light %u, fade radius %.1f indicative, teleport margin %.1f)", n.id, n.sourceLight,
                                  n.fadeRadius, n.teleportMargin);
                    source += line;
                }
                for (const Circle& c : m.shape.circles) {
                    std::snprintf(line, sizeof line, "; a circle at (%.1f, %.1f) of radius %.1f", c.x, c.y, c.radius);
                    source += line;
                }
                for (const Polygon& p : m.shape.polygons) {
                    std::snprintf(line, sizeof line, "; a polygon of %zu points", p.points.size());
                    source += line;
                }
                return m.shape;
            }
            return {};
        }

        /// The top of the liquids of a chunk (NaN: none): its tile's MH2O instances for the chunk (Liquid::CAreaData::GetChunkDesc
        /// 0x008A3070 takes the chunk's aIndex x + 16 y, as CMapChunk::CreateLiquids 0x007C5690 asks it: wow_tlk_x64
        /// LiquidSystem/LiquidData.cpp lines 32-40, WorldClient/MapChunk.cpp lines 754-792), the largest max_height_level
        /// (wowdev ADT/v18.md lines 537-560), a depth-only instance at 0 (the same page, lines 609-657); a fog volume (a
        /// visual-only material) is no surface.
        float LiquidTop(const client::CMapArea* area, const client::CMapChunk* chunk)
        {
            float top = std::numeric_limits<float>::quiet_NaN();
            if (!area->m_liquid)
                return top;
            const limits::Liquids m = bind::LiquidsOf(area->m_liquid);
            const uint32_t c = static_cast<uint32_t>(chunk->m_aIndex.x) + 16u * static_cast<uint32_t>(chunk->m_aIndex.y);
            if (!m.data || chunk->m_aIndex.x < 0 || chunk->m_aIndex.y < 0 || chunk->m_aIndex.x >= 16 || !limits::ChunkFits(m, c))
                return top;
            uint32_t instancesAt, count, attributesAt;
            m.Chunk(c, instancesAt, count, attributesAt);
            for (uint32_t k = 0; k < count; ++k) {
                const limits::Instance i = m.At(instancesAt + k * limits::kInstanceBytes);
                if (bind::FogLiquidType(i.type))
                    continue;
                const float h = limits::VertexFormat(m, i) == limits::kDepthOnly ? 0.0f : i.maxHeight;
                if (std::isfinite(h) && !(top >= h))
                    top = h;
            }
            return top;
        }

        /// A chunk's ground: the mean of its 145 heights (CMapChunk::m_height, over topLeftCoords.z as CMapChunk::CreateBounds
        /// 0x007C5220 reads them), NaN while they are not there.
        float GroundOf(const client::CMapChunk* chunk)
        {
            if (!chunk->m_height)
                return std::numeric_limits<float>::quiet_NaN();
            double sum = 0.0;
            for (int i = 0; i < 145; ++i)
                sum += chunk->m_height[i];
            return static_cast<float>(sum / 145.0) + chunk->m_topLeftCoords.z;
        }

        /// The impassable chunks of the tiles loaded: CMap::m_areaTable (64 x 64 CMapArea*, 0x00CE48D0), an area read once
        /// its file is (no async object, as CMap::GetChunkFacets 0x007A5A60 asks), each chunk's MAPOBJ_FLAG_IMPASSABLE (64,
        /// CMapBaseObj +0x0C) that CMapChunk::Create (0x007C64B0) sets from the MCNK flag 0x2, its cell from m_cOffset. The
        /// floor of each chunk not known yet goes into g_heights (its cell then into g_heightDirty); `floors` tells whether
        /// one did.
        ChunkMask ReadChunks(bool& floors)
        {
            constexpr uint32_t kImpassable = 64;
            floors = false;
            ChunkMask mask;
            const auto* table = reinterpret_cast<client::CMapArea* const*>(::wxl::offsets::CMap::m_areaTable);
            for (uint32_t i = 0; i < 64u * 64u; ++i) {
                const client::CMapArea* area = table[i];
                if (!area || area->m_asyncObject)
                    continue;
                for (const client::CMapChunk* chunk : area->m_mapChunks) {
                    if (!chunk)
                        continue;
                    const int32_t u = CellU(chunk->m_cOffset.y), v = CellV(chunk->m_cOffset.x);
                    const uint32_t flags = *reinterpret_cast<const uint32_t*>(reinterpret_cast<const uint8_t*>(chunk) + 0x0C);
                    if (flags & kImpassable)
                        mask.Set(u, v);
                    if (!g_heights.Known(u, v)) {
                        const float ground = GroundOf(chunk);
                        if (ground == ground && g_heights.Set(u, v, ChunkFloor(ground, LiquidTop(area, chunk)))) {
                            g_heightDirty.push_back(static_cast<uint32_t>(v) * kWorldChunks + static_cast<uint32_t>(u));
                            floors = true;
                        }
                    }
                }
            }
            return mask;
        }

        /// The Direct3D 9 field's floors from g_heights (the sea level where none is known), and its texels.
        void MakeFloors()
        {
            if (g_kind == styles::Frontier::Chunks && !g_field.Empty()) {
                g_field.floors.resize(g_field.values.size());
                for (uint32_t j = 0; j < g_field.height; ++j)
                    for (uint32_t i = 0; i < g_field.width; ++i)
                        g_field.floors[static_cast<size_t>(j) * g_field.width + i] =
                            g_heights.At(g_field.x0 + i * g_field.step, g_field.y0 + j * g_field.step, g_params.seaLevel);
            }
            g_texels = Texels(g_field, g_params.seaLevel);
            ++g_version;
        }

        uint64_t g_chunksPolled = 0;
        double Milliseconds()
        {
            LARGE_INTEGER c, f;
            QueryPerformanceCounter(&c);
            QueryPerformanceFrequency(&f);
            return static_cast<double>(c.QuadPart) * 1000.0 / static_cast<double>(f.QuadPart);
        }
    }

    namespace detail
    {
        bool FollowFrontier(int32_t mapId)
        {
            const styles::Frontier kind = styles::CurrentFrontier();
            const uint64_t now = GetTickCount64();
            bool floors = false;
            if (mapId != g_map || kind != g_kind) {
                if (mapId != g_map) {
                    g_heights.Clear();
                    g_heightDirty.clear();
                }
                g_kind = kind;
                if (kind == styles::Frontier::Chunks) {
                    g_chunks = ReadChunks(floors);
                    g_chunksPolled = now;
                }
                MakeFrontier(mapId);
                return true;
            }
            if (kind != styles::Frontier::Chunks || now - g_chunksPolled < kChunkPollMs)
                return false;
            g_chunksPolled = now;
            ChunkMask chunks = ReadChunks(floors);
            if (chunks == g_chunks) {
                // New floors alone (a tile streamed in): the Direct3D 9 field's floors made again; the native wall sends the
                // cells of g_heightDirty.
                if (floors)
                    MakeFloors();
                return false;
            }
            g_chunks = std::move(chunks);
            MakeFrontier(mapId);
            return true;
        }

        float Inside(float x, float y)
        {
            if (g_kind != styles::Frontier::Chunks)
                return g_field.At(x, y);
            // As far as the wall can be seen from: the field's own search ends at the band.
            const int32_t cells = static_cast<int32_t>(std::ceil((g_params.inside + g_params.reach) / kChunkYards)) + 1;
            return ChunkDistance(g_past, x, y, cells);
        }

        void MakeFrontier(int32_t mapId)
        {
            g_map = mapId;
            // Baked for the farthest reach the client allows (BakeMargin): the reach follows the far clip without a new bake.
            g_past = {};
            g_enclosed = 0;
            if (g_kind == styles::Frontier::Chunks) {
                g_shape = {};
                const double start = Milliseconds();
                g_past = PastFrontier(g_chunks, g_enclosed);
                g_field = BakeChunks(g_past, BakeMargin(g_params), 8.0f, 1024, SearchCells(g_params));
                SmoothGrid(g_field.values, g_field.width, g_field.height, SmoothWeights(kSmoothYards / g_field.step));
                g_field.lift = true;
                char line[400];
                std::snprintf(line, sizeof line,
                              "the map's impassable chunks (fog_styles.json \"frontier\": \"chunks\"): %u loaded, cells u %d..%d v %d..%d, %s; "
                              "searched %d chunks out, baked and smoothed (a chunk's Gaussian) in %.1f ms; the fog over the floors of %zu chunks known (their ground or the "
                              "liquid above it), past the frontier a layer on the terrain faded in from %.0f yards inside it",
                              g_chunks.count, g_chunks.box[0], g_chunks.box[2], g_chunks.box[1], g_chunks.box[3],
                              g_enclosed ? ("they enclose " + std::to_string(g_enclosed) + " passable chunks: all around them is past the frontier").c_str()
                                         : "they enclose no passable chunk (a line or an open ring): only they are past the frontier",
                              SearchCells(g_params), Milliseconds() - start, g_heights.keys.size(), kLayerStart);
                g_source = line;
            } else if (g_kind == styles::Frontier::None) {
                g_shape = {};
                g_field = {};
                g_source = "none (fog_styles.json \"frontier\": \"none\")";
            } else {
                g_shape = ShapeOf(mapId, g_source);
                g_field = Bake(g_shape, BakeMargin(g_params), 8.0f, 1024);
            }
            MakeFloors();
            g_probeDue = true;
            g_probeFirst = true;
            g_lastValid = false;
            g_veilStart = 0;
            if (g_field.Empty()) {
                if (!g_source.empty())
                    wxl::Log::Info("fog wall: map {}: {}; no frontier made: no wall", mapId, g_source);
                return;
            }
            wxl::Log::Info("fog wall: map {}: frontier {}; {} circles, {} polygons; field {} x {} samples of {:.1f} yards from ({:.0f}, {:.0f}); the "
                           "fog from {:.0f} yards inside to whole {:.0f} yards past it, {:.3f} a yard, whole up to {:.0f} yards above the sea's "
                           "level {:.0f} and gone {:.0f} higher, marched {:.0f} yards at most (the world's far clip, followed live; the field "
                           "covers {:.0f}) in {} steps; drawn after the world (the water and the transparent things fogged as the scene behind "
                           "them); every number is a chosen value",
                           mapId, g_source, g_shape.circles.size(), g_shape.polygons.size(), g_field.width, g_field.height, g_field.step,
                           g_field.x0, g_field.y0, g_params.inside, g_params.outside, g_params.density, g_params.fullHeight,
                           g_params.seaLevel, g_params.fadeHeight, g_params.reach, kFarCeiling, kMaxSteps);
        }

        void FollowFarClip(float farClip, const char* who)
        {
            static float s_told = 0.0f;
            static uint64_t s_toldMs = 0;
            g_params.reach = FarOf(farClip);
            if (g_params.reach == s_told)
                return;
            const uint64_t now = GetTickCount64();
            if (s_toldMs && now - s_toldMs < 1000)
                return;
            wxl::Log::Info("{}: the march reaches {:.0f} yards (the world's far clip {:.1f}{}); the camera sees the wall from {:.0f} yards inside the "
                           "frontier",
                           who, g_params.reach, farClip, !std::isfinite(farClip) || !(farClip > 0.0f) ? ", none sensible: the fallback" : "",
                           g_params.inside + g_params.reach);
            s_told = g_params.reach;
            s_toldMs = now;
        }
    }

    namespace
    {
        /// The minute's tally.
        struct Tally
        {
            uint32_t frames = 0, drawn = 0, deep = 0, underwater = 0, failed = 0, held = 0;
            float nearest = 3.4e38f, farthest = -3.4e38f;
            double cpu = 0.0, cpuWorst = 0.0;
            uint32_t timed = 0;
            double gpu = 0.0, gpuWorst = 0.0;
            uint64_t since = 0;
            const char* error = "";
        };
        Tally g_tally;

        double Now()
        {
            LARGE_INTEGER c, f;
            QueryPerformanceCounter(&c);
            QueryPerformanceFrequency(&f);
            return static_cast<double>(c.QuadPart) * 1000.0 / static_cast<double>(f.QuadPart);
        }

        /// What the wall leaves of the scene looking from the camera straight out, level, toward the frontier's nearest point.
        std::string LookOut(const float (&camera)[3])
        {
            const float e = g_field.step;
            const float gx = g_field.At(camera[0] + e, camera[1]) - g_field.At(camera[0] - e, camera[1]);
            const float gy = g_field.At(camera[0], camera[1] + e) - g_field.At(camera[0], camera[1] - e);
            const float len = std::sqrt(gx * gx + gy * gy);
            if (!(len > 1.0e-6f))
                return "no direction out";
            const float dir[3] = {-gx / len, -gy / len, 0.0f};
            std::string out;
            char text[64];
            for (float at : {50.0f, 200.0f, 1000.0f}) {
                const March m = MarchRay(g_field, g_params, camera, dir, at, 0.5f);
                std::snprintf(text, sizeof text, "%s%.0f%% at %.0f yd", out.empty() ? "" : ", ", 100.0 * std::exp(-m.depth), at);
                out += text;
            }
            return out;
        }

        void TellMinute(const float (&camera)[3])
        {
            const uint64_t now = GetTickCount64();
            if (!g_tally.since)
                g_tally.since = now;
            if (now - g_tally.since < 60000)
                return;
            const Tally& t = g_tally;
            if (t.frames && !g_field.Empty()) {
                const float here = Inside(camera[0], camera[1]);
                wxl::Log::Info("fog wall: the last minute: map {}: {} frames, {} drawn, {} with the camera too deep inside to see it (more than {:.0f} "
                               "yards), {} under a liquid, {} failed ({}); the camera {:.0f} to {:.0f} yards inside the frontier (negative: past "
                               "it); the pass's processor time {:.3f} ms a frame drawn on average (at most {:.3f}); its GPU time {:.3f} ms on "
                               "average over {} timed frames (at most {:.3f}); the height fog held the last light state in {} frames; now {:.0f} "
                               "yards inside, looking straight out the wall leaves {}; {} veils after a jump out of the wall",
                               g_map, t.frames, t.drawn, t.deep, g_params.inside + g_params.reach, t.underwater, t.failed, t.error,
                               t.nearest < 3.0e38f ? t.nearest : 0.0f, t.farthest > -3.0e38f ? t.farthest : 0.0f, t.drawn ? t.cpu / t.drawn : 0.0,
                               t.cpuWorst, t.timed ? t.gpu / t.timed : 0.0, t.timed, t.gpuWorst, t.held, here, LookOut(camera), g_veils);
            }
            g_tally = Tally{};
            g_tally.since = now;
            g_probeDue = true;
        }
    }

    void Configure(bool on, int inside, int debug, int veilMs)
    {
        veilMs = std::clamp(veilMs, 0, 10000);
        if (veilMs != g_veilMs)
            wxl::Log::Info("fog wall: RetailFogWallVeil {} ms (the screen held in the fog's colour {} ms after a jump out of the wall, then "
                           "cleared over this; 0: no veil)", veilMs, kVeilHold);
        g_veilMs = veilMs;
        if (debug != g_debug)
            wxl::Log::Info("fog wall: RetailFogWallDebug {} ({})", debug, debug ? "the pass's whole cover in magenta" : "the wall as drawn");
        g_debug = debug;
        g_probeDue = true;
        const float want = static_cast<float>(std::clamp(inside, 25, 1000));
        if (on != g_on || want != g_params.inside)
            wxl::Log::Info("fog wall: RetailFogWall {}, the fog from {:.0f} yards inside the frontier (RetailFogWallInside)", on ? "on" : "off", want);
        g_on = on;
        if (want != g_params.inside) {
            g_params.inside = want;
            g_map = -1;   // the field's margin follows: made again at the next frame
        }
    }

    void Draw(const Frame& f)
    {
        if (!draw::programs::Ready(draw::programs::Feature::FogWall) || !g_on || !f.device || !f.depth || f.mapId < 0)
            return;
        // The march reaches the world's far clip (the player's view distance), followed live.
        FollowFarClip(f.farClip, "fog wall");
        FollowFrontier(f.mapId);
        if (g_field.Empty())
            return;
        Tally& t = g_tally;
        ++t.frames;
        t.held += f.held ? 1u : 0u;
        const float here = Inside(f.camera[0], f.camera[1]);
        t.nearest = std::min(t.nearest, here);
        t.farthest = std::max(t.farthest, here);
        // A jump of the camera out of the wall's thick part (a quarter of its band inside the frontier, or past it): the veil.
        const uint64_t now = GetTickCount64();
        if (g_lastValid) {
            const float dx = f.camera[0] - g_last[0], dy = f.camera[1] - g_last[1], dz = f.camera[2] - g_last[2];
            const float jump = std::sqrt(dx * dx + dy * dy + dz * dz);
            if (jump > kJumpYards && g_lastInside < g_params.inside * 0.25f && g_veilMs > 0) {
                g_veilStart = now;
                ++g_veils;
                wxl::Log::Info("fog wall: the camera jumped {:.0f} yards, from {:.0f} to {:.0f} yards inside the frontier (the server's send "
                               "back): the veil, the fog's colour over the whole screen for {} ms, then cleared over {} ms (RetailFogWallVeil; chosen values)",
                               jump, g_lastInside, here, kVeilHold, g_veilMs);
            }
        }
        g_lastValid = true;
        std::memcpy(g_last, f.camera, sizeof g_last);
        g_lastInside = here;
        const float veil = VeilNow(now);
        if (!Reaches(g_params, here) && veil <= 0.0f) {
            ++t.deep;
            TellMinute(f.camera);
            return;
        }
        if (f.underwater && veil <= 0.0f) {
            ++t.underwater;
            TellMinute(f.camera);
            return;
        }

        device::WallPass pass;
        auto row = [&](int r, float a, float b, float c, float d) {
            pass.rows[r][0] = a, pass.rows[r][1] = b, pass.rows[r][2] = c, pass.rows[r][3] = d;
        };
        if (f.record)
            std::memcpy(&pass.rows[0][0], f.record->f, sizeof f.record->f);
        std::memcpy(pass.rows[14], f.depthRange, sizeof f.depthRange);
        std::memcpy(pass.rows[15], f.lens, sizeof f.lens);
        std::memcpy(pass.rows[16], f.window, sizeof f.window);
        std::memcpy(pass.rows[17], f.toWorld, sizeof f.toWorld);
        row(20, f.camera[0], f.camera[1], f.camera[2], g_params.seaLevel);
        row(21, g_field.x0, g_field.y0, 1.0f / g_field.step, 1.0f / g_field.step);
        row(22, 1.0f / static_cast<float>(g_field.width), 1.0f / static_cast<float>(g_field.height), 2.0f * kSpan, -kSpan);
        row(23, g_params.inside, g_params.outside, g_params.density, g_params.reach);
        row(24, g_params.fullHeight, g_params.fadeHeight, LeastStep(g_params), f.record ? 1.0f : 0.0f);
        row(25, f.plain[0], f.plain[1], f.plain[2], 1.0f);
        row(26, 0.0f, g_debug ? 1.0f : 0.0f, 0.0f, 0.0f);
        // The floors and the layer past the frontier (the "chunks" frontier: the layer's start, 0 none), their decode.
        row(27, veil, g_field.lift ? kLayerStart : 0.0f, 2.0f * kFloorSpan, -kFloorSpan);

        double gpu = 0.0;
        if (g_gpu.GpuTime(gpu)) {
            ++t.timed;
            t.gpu += gpu;
            t.gpuWorst = std::max(t.gpuWorst, gpu);
        }
        // The trace: the centre pixel of the bound target before and after the pass (the GPU waited for twice, once a minute).
        const bool probe = g_probeDue && f.width && f.height && (g_probeFirst || here < g_params.inside);
        float before[3] = {}, after[3] = {};
        bool backBefore = false, backAfter = false, readBefore = false, readAfter = false;
        const UINT px = f.width / 2, py = f.height / 2;
        if (probe)
            readBefore = g_gpu.Probe(f.device, px, py, before, backBefore);
        const double start = Now();
        const char* error = "";
        const bool ok = g_gpu.Draw(f.device, f.depth, pass, g_texels, g_field.width, g_field.height, g_version, (t.frames % 16) == 0, &error);
        const double spent = Now() - start;
        if (probe) {
            g_probeDue = false;
            g_probeFirst = false;
            readAfter = g_gpu.Probe(f.device, px, py, after, backAfter);
            float numbers[3] = {};
            const bool marched = ok && g_gpu.ProbeMarch(f.device, f.depth, pass, px, py, numbers);
            if (marched)
                wxl::Log::Info("fog wall: probe of the march at the pixel ({}, {}) on the GPU: the scene's view depth {} yards, the ray's end {:.0f} yards, "
                               "the wall's opacity {:.3f} (8 bits each); the rows to world it marched with ({:.3f} {:.3f} {:.3f}) ({:.3f} {:.3f} {:.3f}) "
                               "({:.3f} {:.3f} {:.3f}); the camera ({:.1f}, {:.1f}, {:.1f})",
                               px, py, numbers[0] >= 0.999f ? std::string("the sky (or 1000 and more)") : std::to_string(static_cast<int>(numbers[0] * 1000.0f)),
                               numbers[1] * g_params.reach, numbers[2], f.toWorld[0][0], f.toWorld[0][1], f.toWorld[0][2], f.toWorld[1][0],
                               f.toWorld[1][1], f.toWorld[1][2], f.toWorld[2][0], f.toWorld[2][1], f.toWorld[2][2], f.camera[0], f.camera[1], f.camera[2]);
            wxl::Log::Info("fog wall: probe of the bound target's pixel ({}, {}) of {}x{} ({}the swap chain's back buffer): before the pass {} "
                           "({:.3f} {:.3f} {:.3f}), after it {} ({:.3f} {:.3f} {:.3f}); drawn {}; the camera {:.0f} yards inside; colour {} ({:.3f} "
                           "{:.3f} {:.3f}); debug view {}; the device's viewport before the pass {},{} {}x{} (depth {:.2f}..{:.2f}), the pass draws the whole target; "
                           "the veil {:.2f}",
                           px, py, f.width, f.height, backBefore ? "" : "not ", readBefore ? "read" : "not read", before[0], before[1], before[2],
                           readAfter ? "read" : "not read", after[0], after[1], after[2], ok ? "yes" : error, here,
                           f.record ? "the height fog's record" : "the client's fog colour", f.plain[0], f.plain[1], f.plain[2], g_debug,
                           g_gpu.LastViewport().X, g_gpu.LastViewport().Y, g_gpu.LastViewport().Width, g_gpu.LastViewport().Height,
                           g_gpu.LastViewport().MinZ, g_gpu.LastViewport().MaxZ, veil);
        }
        if (ok) {
            ++t.drawn;
            t.cpu += spent;
            t.cpuWorst = std::max(t.cpuWorst, spent);
        } else {
            ++t.failed;
            t.error = error;
        }
        TellMinute(f.camera);
    }

    void DeviceLost() { g_gpu.ReleaseDefault(); }

    void DeviceChanged() { g_gpu.Release(); }

    void AliveDefault(std::string& out)
    {
        if (!g_gpu.HasDefault())
            return;
        if (!out.empty())
            out += ", ";
        out += "the fog wall's field, state block or timers";
    }
}
