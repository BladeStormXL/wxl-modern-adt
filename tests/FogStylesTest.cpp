// SPDX-License-Identifier: GPL-3.0-or-later
// The fog styles of the drawing (fog/FogStyles.hpp): the file read (and refused when it is not one, a height fog member noted
// as the scene's), the style chosen by map, zone, area and place with its blend, and the shipped example file
// (fog_styles.json) read as it is. How a style moves the height fog is the scene's (its tests).

#include "Check.hpp"
#include "fog/FogStyles.hpp"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>

namespace
{
    using namespace test;
    using namespace wxl_modern_adt::fog::styles;

    bool Near(float a, float b, float tolerance = 1.0e-5f) { return std::fabs(a - b) <= tolerance * std::fmax(1.0f, std::fabs(b)); }

    /// Whether `s` is the style as shipped (every member at its default).
    bool Shipped(const Style& s)
    {
        const Style d;
        return std::memcmp(&s, &d, sizeof s) == 0;
    }

    constexpr const char* kFile = R"({"version": 1, "fadeSeconds": 3,
      "default": "retail",
      "styles": {"retail": {},
                 "tale": {"wallDensity": 2, "wallNoise": 0.5, "wallHeight": 1.5, "wallColour": [1, 0, 1], "wallColourMix": 0.5},
                 "glade": {"wallTopColour": [0, 1, 0], "wallTopColourMix": 1, "wallLight": 0},
                 "inn": {"wallDensity": 0.25}},
      "rules": [{"map": 2863, "style": "tale"},
                {"map": 2863, "zone": 15120, "style": "glade"},
                {"map": 2863, "area": 15121, "style": "inn"},
                {"map": 2863, "center": [100, 200], "radius": 50, "fade": 50, "style": "inn"},
                {"map": 1, "zone": 7, "style": "glade"}]})";

    void Read()
    {
        StyleSet set;
        std::string error;
        Check(Parse(kFile, set, error), "a version 1 file is read");
        Check(set.styles.size() == 4 && set.rules.size() == 5 && set.names[set.defaultStyle] == "retail" && Near(set.fadeSeconds, 3.0f),
              "its 4 styles, 5 rules, default and fade");
        Check(set.rules[3].kind == Rule::Place && Near(set.rules[3].x, 100.0f) && Near(set.rules[3].radius, 50.0f) && set.rules[1].kind == Rule::Zone &&
                  set.rules[2].kind == Rule::Area && set.rules[2].id == 15121,
              "the rules' kinds and numbers");
        Check(Near(set.styles[1].wallDensity, 2.0f) && Near(set.styles[1].wallHeight, 1.5f) && Near(set.styles[1].wallColourMix, 0.5f),
              "a style's members");

        const char* bad[] = {
            "",
            R"({"version": 2})",
            R"({"version": 1, "styles": {"a": {"wallDensity": "x"}}})",
            R"({"version": 1, "rules": [{"map": 1, "style": "nowhere"}]})",
            R"({"version": 1, "styles": {"a": {}}, "rules": [{"style": "a"}]})",
            R"({"version": 1, "styles": {"a": {}}, "rules": [{"map": 1, "zone": 3, "area": 4, "style": "a"}]})",
            R"({"version": 1, "styles": {"a": {}}, "rules": [{"map": 1, "center": [1, 2], "style": "a"}]})",
            R"({"version": 1, "default": "none"})",
            R"({"version": 1, "styles": {"a": {"wallColour": [1, 2]}}})",
        };
        int refused = 0;
        for (const char* text : bad) {
            StyleSet s;
            std::string e;
            if (!Parse(text, s, e) && !e.empty())
                ++refused;
            else
                std::printf("     not refused: %s\n", text);
        }
        Check(refused == static_cast<int>(sizeof bad / sizeof bad[0]), "files that are not style files are refused, with a reason");

        StyleSet bare;
        Check(Parse(R"({"version": 1, "styles": {"x": {"wallDensty": 2}}})", bare, error) && bare.names[bare.defaultStyle] == "retail" &&
                  Shipped(bare.styles[bare.defaultStyle]) && bare.notes.size() == 1,
              "without a default, the retail style added; an unknown key noted, not fatal");
        StyleSet height;
        Check(Parse(R"({"version": 1, "styles": {"x": {"density": 2, "heightColourMix": 0.5}}})", height, error) && height.notes.size() == 2 &&
                  Shipped(height.styles[0]),
              "the height fog's members (the scene's file) noted and left out");
        StyleSet clamped;
        Check(Parse(R"({"version": 1, "styles": {"x": {"wallDensity": 1000, "wallColourMix": -1}}})", clamped, error) &&
                  Near(clamped.styles[0].wallDensity, 20.0f) && clamped.styles[0].wallColourMix == 0.0f,
              "a style's numbers held to their ranges");
    }

    void Choosing()
    {
        StyleSet set;
        std::string error;
        Parse(kFile, set, error);
        Where w;
        w.map = 2863, w.zone = 1, w.area = 2, w.x = 1000.0f, w.y = 1000.0f;
        Choice c = Choose(set, w);
        Check(set.names[c.base] == "tale" && c.baseRule == 0 && Near(c.style.wallDensity, 2.0f), "on the map, its map rule");
        w.zone = 15120;
        c = Choose(set, w);
        Check(set.names[c.base] == "glade" && c.baseRule == 1, "in the zone, the zone rule over the map's");
        w.area = 15121;
        c = Choose(set, w);
        Check(set.names[c.base] == "inn" && c.baseRule == 2, "in the area, the area rule over the zone's");
        w.map = 0;
        c = Choose(set, w);
        Check(set.names[c.base] == "retail" && c.baseRule == -1 && Shipped(c.style), "another map: the default");
        w.map = 1, w.zone = 7;
        c = Choose(set, w);
        Check(set.names[c.base] == "glade", "a zone rule of another map");

        // The place: whole inside its radius, half at the middle of its fade, none past it; over the map's style.
        w.map = 2863, w.zone = 1, w.area = 2;
        w.x = 100.0f, w.y = 230.0f;   // 30 yards from the centre
        const Choice in = Choose(set, w);
        w.y = 275.0f;                 // 75: the fade's middle
        const Choice mid = Choose(set, w);
        w.y = 320.0f;                 // 120: outside
        const Choice out = Choose(set, w);
        Check(Near(in.style.wallDensity, 0.25f) && Near(mid.style.wallDensity, 0.5f * (2.0f + 0.25f)) && Near(out.style.wallDensity, 2.0f),
              "a place: whole inside, half at the fade's middle (smoothstep 0.5), none outside");
        Check(in.key == mid.key && in.key != out.key, "the key changes when a place starts or stops being blended");
        Check(Near(mid.style.wallColourMix, 0.25f) && Near(mid.style.wallColour[0], 1.0f) && Near(mid.style.wallColour[1], 0.0f),
              "the colours blended by their shares");
    }

    /// The example file the extension ships (fog_styles.json at the repository's root): the wall and the volumes as shipped
    /// everywhere but on map 2863.
    void ShippedFile()
    {
        std::ifstream in(WXL_FOG_STYLES_FILE, std::ios::binary);
        const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        StyleSet set;
        std::string error;
        const bool read = !text.empty() && Parse(text, set, error);
        if (!read)
            std::printf("     %s: %s\n", WXL_FOG_STYLES_FILE, error.c_str());
        bool shipped = read;
        for (int32_t map : {0, 1, 2706, 2773, 2910}) {
            Where w;
            w.map = map;
            shipped = shipped && Shipped(Choose(set, w).style);
        }
        Check(shipped && set.notes.empty(), "the shipped fog_styles.json is read, without notes, and gives the wall and the volumes as shipped");
        // The VFOG halved on map 2863 by the style "tale".
        Where w;
        w.map = 2863;
        const Choice onQuillgrave = Choose(set, w);
        Check(onQuillgrave.style.vfogDensity == 0.5f, "the shipped style on 2863: the VFOG halved");
        Check(onQuillgrave.frontier == Frontier::Chunks, "the shipped file: map 2863's wall along its impassable chunks");
        bool fileElsewhere = true;
        for (int32_t map : {0, 1, 2706, 2773, 2910}) {
            Where o;
            o.map = map;
            fileElsewhere = fileElsewhere && Choose(set, o).frontier == Frontier::File && Choose(set, o).frontierRule == -1;
        }
        Check(fileElsewhere, "the shipped file: every other map's frontier from the boundary file, as before");
    }

    /// The frontier of a rule ("file", "chunks", "none"), chosen by area, zone, then map among the rules that give one.
    void Frontiers()
    {
        constexpr const char* kFile = R"({"version": 1,
          "styles": {"tale": {"wallNoise": 1.4}},
          "rules": [{"map": 2863, "style": "tale", "frontier": "chunks"},
                    {"map": 2863, "zone": 15120, "style": "tale"},
                    {"map": 2863, "area": 15121, "frontier": "none"},
                    {"map": 571, "style": "tale"},
                    {"map": 530, "frontier": "file"}]})";
        StyleSet set;
        std::string error;
        Check(Parse(kFile, set, error) && set.notes.empty(), "rules with \"frontier\" are read, one without \"style\" too");
        Where w;
        w.map = 2863;
        Check(Choose(set, w).frontier == Frontier::Chunks && Choose(set, w).frontierRule == 0, "the map's rule: the chunks");
        w.zone = 15120;
        const Choice zone = Choose(set, w);
        Check(zone.frontier == Frontier::Chunks && zone.baseRule == 1, "a zone rule without a frontier keeps the map's, its style chosen");
        w.area = 15121;
        const Choice area = Choose(set, w);
        Check(area.frontier == Frontier::None && area.frontierRule == 2 && area.baseRule == 1,
              "an area rule of the frontier alone: none there, the zone's style kept");
        w = Where{};
        w.map = 571;
        Check(Choose(set, w).frontier == Frontier::File && Choose(set, w).frontierRule == -1, "no rule gives one: the boundary file");
        w.map = 530;
        Check(Choose(set, w).frontier == Frontier::File && Choose(set, w).frontierRule == 4 && Choose(set, w).baseRule == -1,
              "\"file\" given: the boundary file, the default style");
        Check(std::string(FrontierName(Frontier::Chunks)) == "chunks" && std::string(FrontierName(Frontier::None)) == "none" &&
                  std::string(FrontierName(Frontier::File)) == "file",
              "the frontiers' names");
        for (const char* bad : {R"({"version": 1, "rules": [{"map": 1, "frontier": "walls"}]})",
                                R"({"version": 1, "rules": [{"map": 1, "frontier": 2}]})",
                                R"({"version": 1, "rules": [{"map": 1}]})",
                                R"({"version": 1, "styles": {"a": {}}, "rules": [{"map": 1, "center": [0, 0], "radius": 5, "style": "a", "frontier": "none"}]})"}) {
            StyleSet s;
            std::string e;
            Check(!Parse(bad, s, e) && !e.empty(), ("refused: " + e).c_str());
        }
    }
}

int main()
{
    Read();
    Choosing();
    ShippedFile();
    Frontiers();
    return Result();
}
