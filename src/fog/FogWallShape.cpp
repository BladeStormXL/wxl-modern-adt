// SPDX-License-Identifier: GPL-3.0-or-later
// The fog wall's frontier as numbers (see FogWallShape.hpp).

#include "fog/FogWallShape.hpp"

#include <algorithm>
#include <cmath>

namespace wxl_modern_adt::fog::wall
{
    namespace
    {
        /// Yards to the polygon's edge, positive inside (even-odd), negative outside: the same rule as wxl-db2's zone lights
        /// (LightStore.cpp PolygonDepth).
        float PolygonDistance(const Polygon& poly, float x, float y)
        {
            const size_t n = poly.points.size();
            if (n < 3)
                return -1.0e30f;
            bool inside = false;
            float best = 3.4e38f;
            for (size_t i = 0, j = n - 1; i < n; j = i++) {
                const float ax = poly.points[i][0], ay = poly.points[i][1];
                const float bx = poly.points[j][0], by = poly.points[j][1];
                if ((ay > y) != (by > y) && x < (bx - ax) * (y - ay) / (by - ay) + ax)
                    inside = !inside;
                const float ex = bx - ax, ey = by - ay;
                const float len2 = ex * ex + ey * ey;
                float t = len2 > 0.0f ? ((x - ax) * ex + (y - ay) * ey) / len2 : 0.0f;
                t = std::clamp(t, 0.0f, 1.0f);
                const float dx = x - (ax + t * ex), dy = y - (ay + t * ey);
                best = std::min(best, std::sqrt(dx * dx + dy * dy));
            }
            return inside ? best : -best;
        }

        float Smoothstep(float a, float b, float x)
        {
            const float t = std::clamp((x - a) / (b - a), 0.0f, 1.0f);
            return t * t * (3.0f - 2.0f * t);
        }
    }

    bool Shape::Bounds(float (&box)[4]) const
    {
        if (Empty())
            return false;
        box[0] = box[1] = 3.4e38f;
        box[2] = box[3] = -3.4e38f;
        auto grow = [&](float x0, float y0, float x1, float y1) {
            box[0] = std::min(box[0], x0);
            box[1] = std::min(box[1], y0);
            box[2] = std::max(box[2], x1);
            box[3] = std::max(box[3], y1);
        };
        for (const Circle& c : circles)
            grow(c.x - c.radius, c.y - c.radius, c.x + c.radius, c.y + c.radius);
        for (const Polygon& p : polygons)
            for (const auto& q : p.points)
                grow(q[0], q[1], q[0], q[1]);
        return box[0] <= box[2] && box[1] <= box[3];
    }

    float SignedDistance(const Shape& shape, float x, float y)
    {
        float best = -1.0e30f;
        for (const Circle& c : shape.circles)
            best = std::max(best, c.radius - std::sqrt((x - c.x) * (x - c.x) + (y - c.y) * (y - c.y)));
        for (const Polygon& p : shape.polygons)
            best = std::max(best, PolygonDistance(p, x, y));
        return best;
    }

    namespace
    {
        float Bilinear(const std::vector<float>& values, uint32_t width, uint32_t height, float fx, float fy)
        {
            fx = std::clamp(fx, 0.0f, static_cast<float>(width - 1));
            fy = std::clamp(fy, 0.0f, static_cast<float>(height - 1));
            const uint32_t i = std::min(static_cast<uint32_t>(fx), width > 1 ? width - 2 : 0u);
            const uint32_t j = std::min(static_cast<uint32_t>(fy), height > 1 ? height - 2 : 0u);
            const float u = width > 1 ? fx - static_cast<float>(i) : 0.0f, v = height > 1 ? fy - static_cast<float>(j) : 0.0f;
            const uint32_t i1 = width > 1 ? i + 1 : i, j1 = height > 1 ? j + 1 : j;
            const float a = values[j * width + i], b = values[j * width + i1];
            const float c = values[j1 * width + i], d = values[j1 * width + i1];
            return (a * (1.0f - u) + b * u) * (1.0f - v) + (c * (1.0f - u) + d * u) * v;
        }
    }

    float Field::FloorAt(float x, float y, float fallback) const
    {
        if (floors.empty() || floors.size() != values.size())
            return fallback;
        return Bilinear(floors, width, height, (x - x0) / step, (y - y0) / step);
    }

    float Field::At(float x, float y) const
    {
        if (values.empty())
            return -1.0e30f;
        const float fx = std::clamp((x - x0) / step, 0.0f, static_cast<float>(width - 1));
        const float fy = std::clamp((y - y0) / step, 0.0f, static_cast<float>(height - 1));
        const uint32_t i = std::min(static_cast<uint32_t>(fx), width > 1 ? width - 2 : 0u);
        const uint32_t j = std::min(static_cast<uint32_t>(fy), height > 1 ? height - 2 : 0u);
        const float u = width > 1 ? fx - static_cast<float>(i) : 0.0f, v = height > 1 ? fy - static_cast<float>(j) : 0.0f;
        const uint32_t i1 = width > 1 ? i + 1 : i, j1 = height > 1 ? j + 1 : j;
        const float a = values[j * width + i], b = values[j * width + i1];
        const float c = values[j1 * width + i], d = values[j1 * width + i1];
        return (a * (1.0f - u) + b * u) * (1.0f - v) + (c * (1.0f - u) + d * u) * v;
    }

    Field Bake(const Shape& shape, float margin, float leastStep, uint32_t maxSamples)
    {
        Field f;
        float box[4];
        if (!shape.Bounds(box) || maxSamples < 2)
            return f;
        box[0] -= margin, box[1] -= margin, box[2] += margin, box[3] += margin;
        const float extent = std::max(box[2] - box[0], box[3] - box[1]);
        f.step = std::max(leastStep, extent / static_cast<float>(maxSamples - 1));
        f.x0 = box[0], f.y0 = box[1];
        f.width = std::min(maxSamples, static_cast<uint32_t>(std::ceil((box[2] - box[0]) / f.step)) + 1);
        f.height = std::min(maxSamples, static_cast<uint32_t>(std::ceil((box[3] - box[1]) / f.step)) + 1);
        f.values.resize(static_cast<size_t>(f.width) * f.height);
        for (uint32_t j = 0; j < f.height; ++j)
            for (uint32_t i = 0; i < f.width; ++i)
                f.values[static_cast<size_t>(j) * f.width + i] =
                    std::clamp(SignedDistance(shape, f.x0 + i * f.step, f.y0 + j * f.step), -kSpan, kSpan);
        return f;
    }

    uint16_t Encode(float distance)
    {
        const float u = std::clamp((distance + kSpan) / (2.0f * kSpan), 0.0f, 1.0f);
        return static_cast<uint16_t>(std::lround(u * 65535.0f));
    }

    float Decode(uint16_t value) { return static_cast<float>(value) / 65535.0f * (2.0f * kSpan) - kSpan; }

    uint16_t EncodeFloor(float height)
    {
        const float u = std::clamp((height + kFloorSpan) / (2.0f * kFloorSpan), 0.0f, 1.0f);
        return static_cast<uint16_t>(std::lround(u * 65535.0f));
    }

    float DecodeFloor(uint16_t value) { return static_cast<float>(value) / 65535.0f * (2.0f * kFloorSpan) - kFloorSpan; }

    std::vector<uint32_t> Texels(const Field& field, float fallback)
    {
        std::vector<uint32_t> out(field.values.size());
        const bool floors = field.floors.size() == field.values.size();
        for (size_t i = 0; i < out.size(); ++i)
            out[i] = static_cast<uint32_t>(Encode(field.values[i])) | (static_cast<uint32_t>(EncodeFloor(floors ? field.floors[i] : fallback)) << 16);
        return out;
    }

    float LeastStep(const Params& p) { return std::max((p.inside + p.outside) * 0.125f, 1.0f); }

    float Density(const Params& p, float distance, float z) { return Density(p, distance, z, p.seaLevel, false); }

    float Density(const Params& p, float distance, float z, float floor, bool lift)
    {
        const float o = Smoothstep(p.inside, -p.outside, distance);
        float h = 1.0f - Smoothstep(p.fullHeight, p.fullHeight + p.fadeHeight, z - floor);
        if (lift && z < floor)
            h *= std::max(Smoothstep(kLayerStart, 0.0f, distance), Smoothstep(-(kFloorFade + LeastStep(p)), 0.0f, z - floor));
        return p.density * o * h;
    }

    March MarchRay(const Field& field, const Params& p, const float (&camera)[3], const float (&dir)[3], float length, float jitter)
    {
        March m;
        float end = std::min(length, p.reach);
        // Over the sea level, a ray going down stops on it (the water writes no depth); with the floors, the density is
        // nothing under them instead.
        if (!field.lift && dir[2] < -1.0e-4f && camera[2] > p.seaLevel)
            end = std::min(end, (camera[2] - p.seaLevel) / -dir[2]);
        const float flat = std::max(std::sqrt(dir[0] * dir[0] + dir[1] * dir[1]), 1.0e-3f);
        const float least = LeastStep(p);
        float t = 0.0f;
        float weighted = 0.0f, weight = 0.0f;
        for (int i = 0; i < kMaxSteps; ++i) {
            if (t >= end || m.depth > kOpaqueDepth)
                break;
            ++m.steps;
            const float s = field.At(camera[0] + dir[0] * t, camera[1] + dir[1] * t);
            float step;
            if (s > p.inside) {
                // Nothing to fog until the band: skip to it along the ground (the distance changes at most a yard a yard).
                step = std::max((s - p.inside) / flat, least);
            } else {
                // A segment from t, its density taken at a point moved by `jitter` of it (against banding; from the camera on).
                step = std::max(least, t * 0.08f);
                const float seg = std::min(step, end - t);
                const float at = t + seg * jitter;
                const float px = camera[0] + dir[0] * at, py = camera[1] + dir[1] * at;
                const float a = Density(p, field.At(px, py), camera[2] + dir[2] * at, field.FloorAt(px, py, p.seaLevel), field.lift) * seg;
                const float lit = std::exp(-m.depth) * (1.0f - std::exp(-a));
                weighted += lit * at;
                weight += lit;
                m.depth += a;
            }
            t += step;
        }
        m.distance = weight > 0.0f ? weighted / weight : end;
        return m;
    }
}
