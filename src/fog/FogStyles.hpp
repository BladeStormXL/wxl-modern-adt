// SPDX-License-Identifier: GPL-3.0-or-later
// Fog styles of the drawing: data that shapes the volumetric fog wall at a map's frontier, the volumetric fogs of _fogs.wdt
// and the liquid fog volumes, chosen by map, zone, area or place. The style by default is the wall and the volumes as shipped.
// The height fog's styles are the scene extension's (its own fog_styles.json): they reach the drawing through the record of
// wxl.scene.fog.
//
// The file (fog_styles.json beside the DLL, read again when it changes), version 1:
//
//   {"version": 1, "fadeSeconds": 2,
//    "default": "retail",
//    "styles": {"retail": {},
//               "tale": {"wallNoise": 1.4, "wallWind": [6, 2, 1], "wallLight": 0.8, "vfogDensity": 0.5}},
//    "rules": [{"map": 2863, "style": "tale"},
//              {"map": 2863, "zone": 15120, "style": "tale"},
//              {"map": 2863, "area": 15121, "style": "retail"},
//              {"map": 2863, "center": [3612.8, -104.6], "radius": 120, "fade": 60, "style": "tale"}]}
//
// Choice at a point: the first "area" rule of the map whose id is the client's subzone, else the first "zone" rule whose id
// is its zone, else the first rule with the map alone, else "default"; then every "place" rule of the map (a circle, world
// x and y as the client's and the server's boundary file's) blended over it in the file's order, whole inside its radius,
// none past radius + fade (a smoothstep between). Kept apart from the client so the tests read it.
//
// The fog wall's frontier (a map, zone or area rule's "frontier"): "file" (the server's boundary file, map_boundary.json:
// the default), "chunks" (the map's impassable chunks, fog/FogWallChunks.hpp) or "none" (no wall), chosen the same way
// among the rules that give one: {"map": 2863, "style": "tale", "frontier": "chunks"}. A rule that gives a frontier may
// leave out "style" (it then chooses no style).
//
// The members named wall... shape the volumetric fog wall at a map's frontier (fog/VolumetricFog.hpp, under a renderer of
// the GX stream), those named vfog... and liquidFog... its other sources; the style at the camera shapes what the camera
// sees. Their defaults are the wall and the volumes as shipped (chosen values throughout).

#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace wxl_modern_adt::fog::styles
{
    /// How a style shapes the wall and the volumes. Every member at its default: as shipped.
    struct Style
    {
        // The volumetric wall. The defaults are chosen values.
        float wallDensity = 1.0f;        ///< the wall's density (0.06 a yard, fog/FogWallShape.hpp Params) times this
        float wallHeight = 1.0f;         ///< its full height above the sea (200 yards) times this
        float wallFadeHeight = 1.0f;     ///< its fade height above fullHeight (300 yards) times this
        float wallHeightWave = 0.0f;     ///< how much the 3D noise undulates the wall's upper crest (0: flat)
        float wallNoise = 1.0f;          ///< the strength of its forms (0: the plain wall of the Direct3D 9 pass)
        float wallNoiseScale = 160.0f;   ///< yards over which its noise tiles
        float wallDetail = 0.35f;        ///< how much the fine noise frays its forms' edges
        float wallWind[3] = {4.0f, 1.5f, 0.6f};  ///< yards a second its noise drifts by (world x, y, z)
        float wallLight = 1.0f;          ///< how much the sun lights it (0: the height fog's colour as it is)
        float wallAnisotropy = 0.45f;    ///< its forward scattering (Henyey-Greenstein g, -0.9..0.9)
        float wallColour[3] = {};        ///< base wall colour moved toward this...
        float wallColourMix = 0.0f;      ///< ...by this share (0: height fog colour unchanged)
        float wallTopColour[3] = {};     ///< upper crest colour moved toward this...
        float wallTopColourMix = 0.0f;   ///< ...by this share as height rises through the wall
        float wallScatter = 0.0f;        ///< 0: legacy single-octave light; >0: 3-octave multiple scattering approximation + powder
        /// With the "chunks" frontier, the fog's layer past the frontier lying on the terrain: the wall's own heights over the
        /// floor (wallHeight, wallFadeHeight) times this (1: the same layer as the band's).
        float wallOutsideHeight = 1.0f;

        // The other sources of the volumetric fog: the map's volumetric fogs of _fogs.wdt (VFOG) and its
        // liquid fog volumes. The defaults: the data as read (what each field does is not confirmed, fog/VolumeFogData.hpp NativeVfog).
        float vfogDensity = 1.0f;        ///< a VFOG's density (intensity[0] a yard) times this
        float vfogNoise = 1.0f;          ///< how much of its noise's value multiplies it (0: no noise)
        float vfogNoiseScale = 100.0f;   ///< yards over which its noise's first layer tiles (the second: half)
        float vfogLight = 1.0f;          ///< the sun's strength in its phase (0: lit by the ambient alone)
        float vfogAnisotropy = 0.3f;     ///< its phase's g (retail's material injection phase, -0.9..0.9)
        float vfogInWall = 0.0f;         ///< how much of it is kept in the wall's band (0: none, the wall as it was; 1: all)
        float liquidFogDensity = 1.0f;   ///< a liquid fog volume's density (LiquidType Float[1]) times this
        float liquidFogNoise = 1.0f;     ///< how much of its noise's value multiplies it (0: no noise)
    };

    /// `a` moved toward `b` by `w` (0: a, 1: b), member by member; the colours blended by their shares.
    Style Blend(const Style& a, const Style& b, float w);

    /// Where the fog wall's frontier comes from (a rule's "frontier"): the server's boundary file (map_boundary.json, the
    /// default), the map's impassable chunks (fog/FogWallChunks.hpp), or none (no wall).
    enum class Frontier : uint8_t { File, Chunks, None };
    const char* FrontierName(Frontier f);

    struct Rule
    {
        enum Kind { Map, Zone, Area, Place } kind = Map;
        int32_t map = -1;
        uint32_t id = 0;                 ///< Zone, Area: the AreaTable id
        float x = 0.0f, y = 0.0f;        ///< Place: the circle's centre (world axes)
        float radius = 0.0f, fade = 0.0f;
        static constexpr uint32_t kNoStyle = ~0u;
        uint32_t style = 0;              ///< index in StyleSet::styles; kNoStyle: the rule gives a frontier only
        bool hasFrontier = false;        ///< the rule gives "frontier" (map, zone and area rules only)
        Frontier frontier = Frontier::File;
    };

    struct StyleSet
    {
        std::vector<std::string> names;  ///< styles' names, by index
        std::vector<Style> styles;
        uint32_t defaultStyle = 0;
        std::vector<Rule> rules;
        float fadeSeconds = 2.0f;        ///< how long a change of style takes (a new rule, a new file)
        std::vector<std::string> notes;  ///< what was read but not understood (unknown keys), for the log
    };

    /// The set a file gives; false, with `error`, when it is not a version 1 style file (nothing kept then). An empty text
    /// is refused too. Without a "default", the style as shipped is added as "retail". A member the drawing does not know (the
    /// height fog's among them: they belong to the scene's file) is noted and left out.
    bool Parse(std::string_view text, StyleSet& out, std::string& error);

    /// Where the camera is: the map, the client's zone and subzone (CGGameUI::m_areaID and m_subzoneID, which
    /// CGGameUI::NewZoneFeedback 0x005204C0 keeps), the camera's world x and y.
    struct Where
    {
        int32_t map = -1;
        uint32_t zone = 0, area = 0;
        float x = 0.0f, y = 0.0f;
    };

    struct Choice
    {
        Style style;
        uint32_t base = 0;        ///< the style the area, zone, map or default gave
        int baseRule = -1;        ///< its rule (-1: the default)
        uint64_t key = 0;         ///< changes when another rule is chosen or a place starts or stops being blended
        std::string why;          ///< for the log
        /// The frontier: the first area rule of the subzone that gives one, else the first zone rule, else the first map
        /// rule, else File; frontierRule its rule (-1: none gave one).
        Frontier frontier = Frontier::File;
        int frontierRule = -1;
    };

    /// The style at `where` (see the file's head).
    Choice Choose(const StyleSet& set, const Where& where);

    /// A place's weight at `distance` yards from its centre: 1 inside the radius, 0 past radius + fade, a smoothstep between.
    float PlaceWeight(const Rule& rule, float distance);
}
