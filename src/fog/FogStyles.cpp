// SPDX-License-Identifier: GPL-3.0-or-later
// Fog styles (see FogStyles.hpp).

#include "fog/FogStyles.hpp"

#include "fog/Json.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace wxl_modern_adt::fog::styles
{
    namespace
    {
        using json::Reader;
        using json::Value;

        float Lerp(float a, float b, float w) { return a + (b - a) * w; }

        /// Two colours with their shares blended so the result is the blend of what each does: x (1 - m) + c m is linear in
        /// (m, c m), so (m, c m) are blended and c is c m / m.
        void BlendColour(const float (&ca)[3], float ma, const float (&cb)[3], float mb, float w, float (&c)[3], float& m)
        {
            m = Lerp(ma, mb, w);
            for (int i = 0; i < 3; ++i)
                c[i] = m > 1.0e-6f ? Lerp(ca[i] * ma, cb[i] * mb, w) / m : Lerp(ca[i], cb[i], w);
        }

        bool Number(const Value* v, double& out)
        {
            if (!v || v->kind != Value::Number)
                return false;
            out = v->number;
            return true;
        }

        /// A style's member read, held to its range; false with `error` when present but not a number of the range's kind.
        bool ReadFloat(const Value& object, const char* key, float lo, float hi, float& out, std::string& error, const std::string& where)
        {
            const Value* v = object.Get(key);
            if (!v)
                return true;
            double d = 0.0;
            if (!Number(v, d) || !std::isfinite(d)) {
                error = where + ": \"" + key + "\" is not a number";
                return false;
            }
            out = static_cast<float>(std::clamp(d, static_cast<double>(lo), static_cast<double>(hi)));
            return true;
        }

        bool ReadColour(const Value& object, const char* key, float (&out)[3], std::string& error, const std::string& where)
        {
            const Value* v = object.Get(key);
            if (!v)
                return true;
            if (v->kind != Value::Array || v->items.size() != 3) {
                error = where + ": \"" + key + "\" is not [r, g, b]";
                return false;
            }
            for (int i = 0; i < 3; ++i) {
                double d = 0.0;
                if (!Number(&v->items[i], d) || !std::isfinite(d)) {
                    error = where + ": \"" + key + "\" is not [r, g, b]";
                    return false;
                }
                out[i] = static_cast<float>(std::clamp(d, 0.0, 1.0));
            }
            return true;
        }

        constexpr const char* kStyleKeys[] = {"wallDensity",   "wallHeight",      "wallFadeHeight",  "wallHeightWave",  "wallNoise",
                                              "wallNoiseScale","wallDetail",      "wallWind",        "wallLight",       "wallAnisotropy",
                                              "wallColour",    "wallColourMix",   "wallTopColour",   "wallTopColourMix","wallScatter",
                                              "vfogDensity",   "vfogNoise",       "vfogNoiseScale",  "vfogLight",       "vfogAnisotropy",
                                              "liquidFogDensity", "liquidFogNoise", "vfogInWall", "wallOutsideHeight"};

        bool ReadVector(const Value& object, const char* key, float lo, float hi, float (&out)[3], std::string& error, const std::string& where)
        {
            const Value* v = object.Get(key);
            if (!v)
                return true;
            if (v->kind != Value::Array || v->items.size() != 3) {
                error = where + ": \"" + key + "\" is not [x, y, z]";
                return false;
            }
            for (int i = 0; i < 3; ++i) {
                double d = 0.0;
                if (!Number(&v->items[i], d) || !std::isfinite(d)) {
                    error = where + ": \"" + key + "\" is not [x, y, z]";
                    return false;
                }
                out[i] = static_cast<float>(std::clamp(d, static_cast<double>(lo), static_cast<double>(hi)));
            }
            return true;
        }
        constexpr const char* kRuleKeys[] = {"map", "zone", "area", "center", "radius", "fade", "style", "frontier"};
        constexpr const char* kRootKeys[] = {"version", "fadeSeconds", "default", "styles", "rules"};

        template <size_t N>
        void Unknown(const Value& object, const char* const (&known)[N], const std::string& where, std::vector<std::string>& notes)
        {
            for (const auto& [k, v] : object.members) {
                bool found = false;
                for (const char* key : known)
                    found = found || k == key;
                if (!found)
                    notes.push_back(where + ": \"" + k + "\" not known (left out)");
            }
        }

        bool ReadStyle(const Value& v, const std::string& where, Style& s, std::string& error, std::vector<std::string>& notes)
        {
            if (v.kind != Value::Object) {
                error = where + " is not an object";
                return false;
            }
            Unknown(v, kStyleKeys, where, notes);
            // The ranges are chosen values (wide enough to try anything, narrow enough that nothing divides by 0 or overflows).
            return ReadFloat(v, "wallDensity", 0.0f, 20.0f, s.wallDensity, error, where) &&
                   ReadFloat(v, "wallHeight", 0.0f, 20.0f, s.wallHeight, error, where) &&
                   ReadFloat(v, "wallFadeHeight", 0.02f, 20.0f, s.wallFadeHeight, error, where) &&
                   ReadFloat(v, "wallHeightWave", 0.0f, 2.0f, s.wallHeightWave, error, where) &&
                   ReadFloat(v, "wallNoise", 0.0f, 4.0f, s.wallNoise, error, where) &&
                   ReadFloat(v, "wallNoiseScale", 8.0f, 4000.0f, s.wallNoiseScale, error, where) &&
                   ReadFloat(v, "wallDetail", 0.0f, 1.0f, s.wallDetail, error, where) &&
                   ReadVector(v, "wallWind", -200.0f, 200.0f, s.wallWind, error, where) &&
                   ReadFloat(v, "wallLight", 0.0f, 1.0f, s.wallLight, error, where) &&
                   ReadFloat(v, "wallAnisotropy", -0.9f, 0.9f, s.wallAnisotropy, error, where) &&
                   ReadColour(v, "wallColour", s.wallColour, error, where) &&
                   ReadFloat(v, "wallColourMix", 0.0f, 1.0f, s.wallColourMix, error, where) &&
                   ReadColour(v, "wallTopColour", s.wallTopColour, error, where) &&
                   ReadFloat(v, "wallTopColourMix", 0.0f, 1.0f, s.wallTopColourMix, error, where) &&
                   ReadFloat(v, "wallScatter", 0.0f, 2.0f, s.wallScatter, error, where) &&
                   ReadFloat(v, "wallOutsideHeight", 0.05f, 20.0f, s.wallOutsideHeight, error, where) &&
                   ReadFloat(v, "vfogDensity", 0.0f, 20.0f, s.vfogDensity, error, where) &&
                   ReadFloat(v, "vfogNoise", 0.0f, 1.0f, s.vfogNoise, error, where) &&
                   ReadFloat(v, "vfogNoiseScale", 4.0f, 4000.0f, s.vfogNoiseScale, error, where) &&
                   ReadFloat(v, "vfogLight", 0.0f, 4.0f, s.vfogLight, error, where) &&
                   ReadFloat(v, "vfogAnisotropy", -0.9f, 0.9f, s.vfogAnisotropy, error, where) &&
                   ReadFloat(v, "vfogInWall", 0.0f, 1.0f, s.vfogInWall, error, where) &&
                   ReadFloat(v, "liquidFogDensity", 0.0f, 20.0f, s.liquidFogDensity, error, where) &&
                   ReadFloat(v, "liquidFogNoise", 0.0f, 1.0f, s.liquidFogNoise, error, where);
        }

        uint64_t Mix(uint64_t h, uint64_t v)
        {
            h ^= v + 0x9E3779B97F4A7C15ull + (h << 6) + (h >> 2);
            return h;
        }
    }

    Style Blend(const Style& a, const Style& b, float w)
    {
        w = std::clamp(w, 0.0f, 1.0f);
        if (w <= 0.0f)
            return a;
        if (w >= 1.0f)
            return b;
        Style s;
        s.wallDensity = Lerp(a.wallDensity, b.wallDensity, w);
        s.wallHeight = Lerp(a.wallHeight, b.wallHeight, w);
        s.wallFadeHeight = Lerp(a.wallFadeHeight, b.wallFadeHeight, w);
        s.wallHeightWave = Lerp(a.wallHeightWave, b.wallHeightWave, w);
        s.wallNoise = Lerp(a.wallNoise, b.wallNoise, w);
        s.wallNoiseScale = Lerp(a.wallNoiseScale, b.wallNoiseScale, w);
        s.wallDetail = Lerp(a.wallDetail, b.wallDetail, w);
        for (int i = 0; i < 3; ++i)
            s.wallWind[i] = Lerp(a.wallWind[i], b.wallWind[i], w);
        s.wallLight = Lerp(a.wallLight, b.wallLight, w);
        s.wallAnisotropy = Lerp(a.wallAnisotropy, b.wallAnisotropy, w);
        BlendColour(a.wallColour, a.wallColourMix, b.wallColour, b.wallColourMix, w, s.wallColour, s.wallColourMix);
        BlendColour(a.wallTopColour, a.wallTopColourMix, b.wallTopColour, b.wallTopColourMix, w, s.wallTopColour, s.wallTopColourMix);
        s.wallScatter = Lerp(a.wallScatter, b.wallScatter, w);
        s.wallOutsideHeight = Lerp(a.wallOutsideHeight, b.wallOutsideHeight, w);
        s.vfogDensity = Lerp(a.vfogDensity, b.vfogDensity, w);
        s.vfogNoise = Lerp(a.vfogNoise, b.vfogNoise, w);
        s.vfogNoiseScale = Lerp(a.vfogNoiseScale, b.vfogNoiseScale, w);
        s.vfogLight = Lerp(a.vfogLight, b.vfogLight, w);
        s.vfogAnisotropy = Lerp(a.vfogAnisotropy, b.vfogAnisotropy, w);
        s.vfogInWall = Lerp(a.vfogInWall, b.vfogInWall, w);
        s.liquidFogDensity = Lerp(a.liquidFogDensity, b.liquidFogDensity, w);
        s.liquidFogNoise = Lerp(a.liquidFogNoise, b.liquidFogNoise, w);
        return s;
    }

    float PlaceWeight(const Rule& rule, float distance)
    {
        if (distance <= rule.radius)
            return 1.0f;
        if (!(rule.fade > 0.0f) || distance >= rule.radius + rule.fade)
            return 0.0f;
        const float x = 1.0f - (distance - rule.radius) / rule.fade;
        return x * x * (3.0f - 2.0f * x);
    }

    bool Parse(std::string_view text, StyleSet& out, std::string& error)
    {
        Reader reader(text);
        Value root;
        if (!reader.Parse(root)) {
            error = reader.error;
            return false;
        }
        double version = 0.0;
        if (root.kind != Value::Object || !Number(root.Get("version"), version) || version != 1.0) {
            error = "not a fog style file of version 1 (\"version\": 1)";
            return false;
        }
        StyleSet set;
        Unknown(root, kRootKeys, "the file", set.notes);
        double fade = set.fadeSeconds;
        if (root.Get("fadeSeconds") && !Number(root.Get("fadeSeconds"), fade)) {
            error = "\"fadeSeconds\" is not a number";
            return false;
        }
        set.fadeSeconds = static_cast<float>(std::clamp(fade, 0.0, 60.0));

        if (const Value* styles = root.Get("styles")) {
            if (styles->kind != Value::Object) {
                error = "\"styles\" is not an object of named styles";
                return false;
            }
            for (const auto& [name, v] : styles->members) {
                if (std::find(set.names.begin(), set.names.end(), name) != set.names.end()) {
                    error = "the style \"" + name + "\" is given twice";
                    return false;
                }
                Style s;
                if (!ReadStyle(v, "style \"" + name + "\"", s, error, set.notes))
                    return false;
                set.names.push_back(name);
                set.styles.push_back(s);
            }
        }
        auto find = [&](const std::string& name) -> int {
            for (size_t i = 0; i < set.names.size(); ++i)
                if (set.names[i] == name)
                    return static_cast<int>(i);
            return -1;
        };
        if (const Value* def = root.Get("default")) {
            if (def->kind != Value::String || find(def->text) < 0) {
                error = "\"default\" does not name a style of \"styles\"";
                return false;
            }
            set.defaultStyle = static_cast<uint32_t>(find(def->text));
        } else {
            int retail = find("retail");
            if (retail < 0) {
                set.names.push_back("retail");
                set.styles.push_back(Style{});
                retail = static_cast<int>(set.styles.size() - 1);
            }
            set.defaultStyle = static_cast<uint32_t>(retail);
        }

        if (const Value* rules = root.Get("rules")) {
            if (rules->kind != Value::Array) {
                error = "\"rules\" is not an array";
                return false;
            }
            for (size_t i = 0; i < rules->items.size(); ++i) {
                const Value& r = rules->items[i];
                const std::string where = "rule " + std::to_string(i);
                if (r.kind != Value::Object) {
                    error = where + " is not an object";
                    return false;
                }
                Unknown(r, kRuleKeys, where, set.notes);
                Rule rule;
                double map = 0.0;
                const Value* style = r.Get("style");
                if (!Number(r.Get("map"), map)) {
                    error = where + " has no \"map\"";
                    return false;
                }
                if (const Value* frontier = r.Get("frontier")) {
                    if (frontier->kind != Value::String ||
                        (frontier->text != "file" && frontier->text != "chunks" && frontier->text != "none")) {
                        error = where + ": \"frontier\" is not \"file\", \"chunks\" or \"none\"";
                        return false;
                    }
                    if (r.Get("center")) {
                        error = where + ": a place rule gives no \"frontier\" (map, zone and area rules do)";
                        return false;
                    }
                    rule.hasFrontier = true;
                    rule.frontier = frontier->text == "chunks" ? Frontier::Chunks : frontier->text == "none" ? Frontier::None : Frontier::File;
                }
                if (style || !rule.hasFrontier) {
                    if (!style || style->kind != Value::String || find(style->text) < 0) {
                        error = where + ": \"style\" does not name a style of \"styles\"";
                        return false;
                    }
                    rule.style = static_cast<uint32_t>(find(style->text));
                } else {
                    rule.style = Rule::kNoStyle;
                }
                rule.map = static_cast<int32_t>(map);
                double id = 0.0;
                const int kinds = (r.Get("zone") ? 1 : 0) + (r.Get("area") ? 1 : 0) + (r.Get("center") ? 1 : 0);
                if (kinds > 1) {
                    error = where + " gives more than one of \"zone\", \"area\" and \"center\"";
                    return false;
                }
                if (r.Get("zone")) {
                    if (!Number(r.Get("zone"), id) || id < 0.0) {
                        error = where + ": \"zone\" is not an AreaTable id";
                        return false;
                    }
                    rule.kind = Rule::Zone;
                    rule.id = static_cast<uint32_t>(id);
                } else if (r.Get("area")) {
                    if (!Number(r.Get("area"), id) || id < 0.0) {
                        error = where + ": \"area\" is not an AreaTable id";
                        return false;
                    }
                    rule.kind = Rule::Area;
                    rule.id = static_cast<uint32_t>(id);
                } else if (const Value* centre = r.Get("center")) {
                    double x = 0.0, y = 0.0, radius = 0.0, fadeYards = 0.0;
                    if (centre->kind != Value::Array || centre->items.size() < 2 || !Number(&centre->items[0], x) ||
                        !Number(&centre->items[1], y)) {
                        error = where + ": \"center\" is not [x, y]";
                        return false;
                    }
                    if (!Number(r.Get("radius"), radius) || !(radius >= 0.0)) {
                        error = where + ": a place without its \"radius\"";
                        return false;
                    }
                    if (r.Get("fade") && (!Number(r.Get("fade"), fadeYards) || fadeYards < 0.0)) {
                        error = where + ": \"fade\" is not a number of yards";
                        return false;
                    }
                    rule.kind = Rule::Place;
                    rule.x = static_cast<float>(x);
                    rule.y = static_cast<float>(y);
                    rule.radius = static_cast<float>(radius);
                    rule.fade = static_cast<float>(fadeYards);
                    if (!(rule.radius > 0.0f) && !(rule.fade > 0.0f)) {
                        error = where + ": a place of radius and fade 0";
                        return false;
                    }
                }
                set.rules.push_back(rule);
            }
        }
        out = std::move(set);
        return true;
    }

    const char* FrontierName(Frontier f)
    {
        return f == Frontier::Chunks ? "chunks" : f == Frontier::None ? "none" : "file";
    }

    Choice Choose(const StyleSet& set, const Where& where)
    {
        Choice c;
        c.base = set.defaultStyle;
        int best = -1, bestRank = 0, frontierRank = 0;   // rank: 3 area, 2 zone, 1 map
        for (size_t i = 0; i < set.rules.size(); ++i) {
            const Rule& r = set.rules[i];
            if (r.map != where.map || r.kind == Rule::Place)
                continue;
            const int rank = r.kind == Rule::Area ? (r.id == where.area && where.area ? 3 : 0)
                             : r.kind == Rule::Zone ? (r.id == where.zone && where.zone ? 2 : 0)
                                                    : 1;
            if (r.hasFrontier && rank > frontierRank) {
                c.frontierRule = static_cast<int>(i);
                c.frontier = r.frontier;
                frontierRank = rank;
            }
            if (r.style == Rule::kNoStyle)
                continue;
            if (rank > bestRank) {
                best = static_cast<int>(i);
                bestRank = rank;
            }
        }
        if (best >= 0)
            c.base = set.rules[best].style;
        c.baseRule = best;
        c.style = c.base < set.styles.size() ? set.styles[c.base] : Style{};
        const char* kinds[] = {"map", "zone", "area", "place"};
        char text[160];
        if (best >= 0) {
            const Rule& r = set.rules[best];
            if (r.kind == Rule::Map)
                std::snprintf(text, sizeof text, "\"%s\" by rule %d (map %d)", set.names[c.base].c_str(), best, r.map);
            else
                std::snprintf(text, sizeof text, "\"%s\" by rule %d (map %d, %s %u)", set.names[c.base].c_str(), best, r.map, kinds[r.kind], r.id);
        } else {
            std::snprintf(text, sizeof text, "\"%s\" (the default)", c.base < set.names.size() ? set.names[c.base].c_str() : "?");
        }
        c.why = text;
        c.key = Mix(0x51ull, static_cast<uint64_t>(best + 1));
        for (size_t i = 0; i < set.rules.size(); ++i) {
            const Rule& r = set.rules[i];
            if (r.map != where.map || r.kind != Rule::Place || r.style >= set.styles.size())
                continue;
            const float dx = where.x - r.x, dy = where.y - r.y;
            const float w = PlaceWeight(r, std::sqrt(dx * dx + dy * dy));
            if (!(w > 0.0f))
                continue;
            c.style = Blend(c.style, set.styles[r.style], w);
            c.key = Mix(c.key, 0x1000ull + i);
            std::snprintf(text, sizeof text, ", then \"%s\" of place rule %zu at %.2f", set.names[r.style].c_str(), i, w);
            c.why += text;
        }
        return c;
    }
}
