// SPDX-License-Identifier: GPL-3.0-or-later
// The fog wall's frontier as numbers (fog/FogWallShape.hpp): the signed distance of circles and polygons, its grid and its
// 16-bit coding, and the march the pass makes (deep inside nothing, at the frontier looking out opaque, the height fading),
// with a frontier taken from a light of map 2863 (Light 15200's circle).

#include "Check.hpp"
#include "fog/FogWallFrontier.hpp"
#include "fog/FogWallShape.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>

using namespace test;
using namespace wxl_modern_adt::fog::wall;

int main()
{
    Shape circle;
    circle.circles.push_back({100.0f, -50.0f, 500.0f});
    Check(std::fabs(SignedDistance(circle, 100.0f, -50.0f) - 500.0f) < 1.0e-3f, "a circle's centre is its radius inside");
    Check(std::fabs(SignedDistance(circle, 610.0f, -50.0f) + 10.0f) < 1.0e-3f, "10 yards past its edge is -10");

    Shape square;
    square.polygons.push_back({{{{0.0f, 0.0f}}, {{100.0f, 0.0f}}, {{100.0f, 100.0f}}, {{0.0f, 100.0f}}}});
    Check(std::fabs(SignedDistance(square, 50.0f, 20.0f) - 20.0f) < 1.0e-3f, "a square's inside: yards to its nearest side");
    Check(std::fabs(SignedDistance(square, 130.0f, 140.0f) + 50.0f) < 1.0e-3f, "past its corner: yards to the corner, negative");

    Shape both = circle;
    both.polygons = square.polygons;
    Check(SignedDistance(both, 50.0f, 20.0f) >= SignedDistance(circle, 50.0f, 20.0f) && SignedDistance(both, 2000.0f, 0.0f) < 0.0f,
          "the union: the deepest part inside, outside past both");
    Check(SignedDistance(Shape{}, 0.0f, 0.0f) < -1.0e29f, "no shape: everything outside");

    // The grid against the exact distance.
    const Field field = Bake(circle, 1400.0f, 8.0f, 1024);
    Check(!field.Empty() && field.width <= 1024 && field.height <= 1024 && field.step >= 8.0f, "the field is baked within its bounds");
    float worst = 0.0f;
    std::srand(706);
    for (int i = 0; i < 4000; ++i) {
        const float x = -1600.0f + 3400.0f * (std::rand() / static_cast<float>(RAND_MAX));
        const float y = -1700.0f + 3400.0f * (std::rand() / static_cast<float>(RAND_MAX));
        const float exact = std::fmax(std::fmin(SignedDistance(circle, x, y), kSpan), -kSpan);
        worst = std::fmax(worst, std::fabs(field.At(x, y) - exact));
    }
    std::printf("     field %u x %u of %.2f yards, worst error %.3f yards\n", field.width, field.height, field.step, worst);
    Check(worst < 0.5f, "bilinear between the samples, the distance within half a yard of the exact one");
    float coding = 0.0f;
    for (float d = -2000.0f; d <= 2000.0f; d += 0.37f)
        coding = std::fmax(coding, std::fabs(Decode(Encode(d)) - d));
    Check(coding < 0.04f, "16 bits keep the distance within 0.04 yards");

    // The march.
    const Params p;
    const float out[3] = {1.0f, 0.0f, 0.0f}, in[3] = {-1.0f, 0.0f, 0.0f};
    {
        const float cam[3] = {100.0f, -50.0f, 50.0f};   // 500 inside: the band starts 350 yards ahead
        const March inner = MarchRay(field, p, cam, out, 300.0f, 0.5f);
        Check(inner.depth == 0.0f && inner.steps <= 2, "a scene nearer than the band: no fog, one or two steps");
        const March sky = MarchRay(field, p, cam, out, 1.0e9f, 0.5f);
        std::printf("     500 inside, the sky's ray: depth %.2f in %d steps, the fog %.0f yards away\n", sky.depth, sky.steps, sky.distance);
        Check(std::exp(-sky.depth) < 0.01f && sky.distance > 350.0f && sky.distance < 700.0f, "the sky's ray meets the wall: opaque, past the band's start");
    }
    {
        const float cam[3] = {600.0f, -50.0f, 50.0f};   // on the frontier
        const March ahead = MarchRay(field, p, cam, out, 200.0f, 0.5f);
        const March back = MarchRay(field, p, cam, in, 200.0f, 0.5f);
        const March close = MarchRay(field, p, cam, out, 20.0f, 0.5f);
        std::printf("     on the frontier: out 200 yd leaves %.4f, in %.3f, 20 yd out %.3f\n", std::exp(-ahead.depth), std::exp(-back.depth),
                    std::exp(-close.depth));
        Check(std::exp(-ahead.depth) < 0.01f, "on the frontier, 200 yards out is hidden");
        Check(std::exp(-back.depth) > std::exp(-ahead.depth) && std::exp(-close.depth) > 0.2f, "looking back in, and what is near, less fogged");
    }
    {
        const float high[3] = {700.0f, -50.0f, p.seaLevel + p.fullHeight + p.fadeHeight + 10.0f};
        Check(MarchRay(field, p, high, out, 300.0f, 0.5f).depth == 0.0f, "above the wall's height, no fog");
        const float down[3] = {0.6f, 0.0f, -0.8f};
        const float cam[3] = {550.0f, -50.0f, 40.0f};   // the ray meets the sea 50 yards on: stopped there
        const March sea = MarchRay(field, p, cam, down, 1.0e9f, 0.5f);
        Check(sea.distance <= 50.5f, "a ray going down stops on the sea's level");
    }
    Check(Reaches(p, p.inside + p.reach - 1.0f) && !Reaches(p, p.inside + p.reach + 1.0f), "past inside + reach the camera cannot see it");

    // The reach follows the world's far clip (fog/FarClip.hpp FarOf); the field is baked for the farthest one.
    {
        Check(p.reach == wxl_modern_adt::fog::kFallbackFar, "no far clip seen yet: the reach is the fallback's 1200 yards");
        Params nearest = p, farthest = p;
        nearest.reach = wxl_modern_adt::fog::FarOf(100.0f);
        farthest.reach = wxl_modern_adt::fog::FarOf(1583.3334f);
        Check(nearest.reach == wxl_modern_adt::fog::kFarFloor && farthest.reach == wxl_modern_adt::fog::kFarCeiling,
              "the slider's ends: the reach held to World::ValidateFarClip's 183.33 and 1583.33 yards");
        const float cam[3] = {100.0f, -50.0f, 50.0f};   // 500 inside: the band starts 350 yards ahead
        Check(MarchRay(field, nearest, cam, out, 1.0e9f, 0.5f).depth == 0.0f, "a far clip of 183 yards: the sky's ray stops short of the band");
        // A frontier of 2000 yards' radius, the camera 1700 yards inside looking out.
        Shape wide;
        wide.circles.push_back({0.0f, 0.0f, 2000.0f});
        const Field big = Bake(wide, BakeMargin(p), 8.0f, 1024);
        const float deep[3] = {300.0f, 0.0f, 50.0f};   // 1700 inside: the band starts 1550 yards ahead
        const March atFallback = MarchRay(big, p, deep, out, 1.0e9f, 0.5f);
        const March atCeiling = MarchRay(big, farthest, deep, out, 1.0e9f, 0.5f);
        std::printf("     1700 inside, the sky's ray: depth %.2f at 1200 yards' reach, %.2f in %d steps at 1583\n", atFallback.depth, atCeiling.depth,
                    atCeiling.steps);
        Check(atFallback.depth == 0.0f && atCeiling.depth > 0.0f && atCeiling.steps < kMaxSteps,
              "1700 yards inside: the wall unseen at 1200 yards' reach, seen at the far clip's 1583, within the steps");
        Check(!Reaches(p, 1700.0f) && Reaches(farthest, 1700.0f), "Reaches follows the reach");
        float box[4];
        Check(circle.Bounds(box) && BakeMargin(p) == p.inside + wxl_modern_adt::fog::kFarCeiling + 64.0f, "the margin: inside, the farthest reach, 64 yards");
        const Field baked = Bake(circle, BakeMargin(p), 8.0f, 1024);
        Check(baked.x0 <= box[0] - p.inside - wxl_modern_adt::fog::kFarCeiling && baked.y0 <= box[1] - p.inside - wxl_modern_adt::fog::kFarCeiling &&
                  baked.x0 + (baked.width - 1) * baked.step >= box[2] + p.inside + wxl_modern_adt::fog::kFarCeiling &&
                  baked.y0 + (baked.height - 1) * baked.step >= box[3] + p.inside + wxl_modern_adt::fog::kFarCeiling,
              "the baked field covers inside + the farthest reach around the frontier");
        Shape smaller;
        smaller.circles.push_back({3612.8f, -104.6f, 510.8f});
        const Field q = Bake(smaller, BakeMargin(p), 8.0f, 1024);
        std::printf("     a circle of 510.8 yards' field at the farthest reach: %u x %u of %.2f yards\n", q.width, q.height, q.step);
        Check(q.step == 8.0f && q.width <= 1024 && q.height <= 1024, "a circle of 510.8 yards' field: still 8 yards a sample, under 1024 a side");
    }

    // The server's boundary file (the map-boundary tool, version 1), read as it is.
    {
        const char* frozen = R"({"version":1,"maps":[{"map":2863,"shapes":[{"id":0,"shape":"circle","center":[3612.75341796875,-104.60243225097656],"fade_radius":426.75146484375,"radius":510.7935485839844,"teleport_margin":25.0,"source_light":15200,"teleport":286301,"points":[]}]}]})";
        std::vector<MapFrontier> maps;
        std::string error;
        const bool ok = ParseBoundary(frozen, maps, error);
        Check(ok && maps.size() == 1 && maps[0].mapId == 2863 && maps[0].shape.circles.size() == 1 &&
                  std::fabs(maps[0].shape.circles[0].radius - 510.7935f) < 1.0e-3f && std::fabs(maps[0].shape.circles[0].x - 3612.7534f) < 1.0e-3f &&
                  maps[0].notes.size() == 1 && maps[0].notes[0].sourceLight == 15200 && std::fabs(maps[0].notes[0].teleportMargin - 25.0f) < 1.0e-6f,
              "the frozen file: map 2863, one circle of radius 510.79 at Light 15200's centre");
        const char* poly = R"({ "version": 1, "maps": [ { "map": 7, "shapes": [ { "id": 3, "shape": "polygon", "points": [[0,0],[100,0],[100,100],[0,100]] } ] },
                                 { "map": 8, "shapes": [] } ] })";
        Check(ParseBoundary(poly, maps, error) && maps.size() == 2 && maps[0].shape.polygons.size() == 1 && maps[0].shape.polygons[0].points.size() == 4 &&
                  maps[1].shape.Empty(),
              "a polygon read, a map without shapes has none");
        Check(!ParseBoundary(R"({"version":2,"maps":[]})", maps, error) && maps.empty(), "another version is refused");
        Check(!ParseBoundary(R"({"version":1,"maps":[{"map":1,"shapes":[{"shape":"circle","center":[0,0]}]}]})", maps, error),
              "a circle without its radius is refused");
        Check(!ParseBoundary("{\"version\":1,", maps, error) && !error.empty(), "a cut file is refused, with why");
    }

    // Map 2863, a frontier taken from a light: Light 15200 (light.db2: GameCoords 3612.8, -104.6, 103.5; FalloffEnd 510.8).
    Shape ofLight;
    ofLight.circles.push_back({3612.8f, -104.6f, 510.8f});
    const float centre = SignedDistance(ofLight, 3700.0f, -50.0f);
    std::printf("     Light 15200's circle: the point (3700, -50) %.1f yards inside\n", centre);
    Check(std::fabs(centre - 407.9f) < 0.5f && Reaches(p, centre), "the point (3700, -50) is 408 yards inside: the pass runs there");
    return Result();
}
