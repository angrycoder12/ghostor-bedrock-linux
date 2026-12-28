#pragma once
#include "../integration/EspFrame.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace utility::modules::esp_projection {
struct Vec { float x, y, z; };
inline Vec operator-(Vec a, Vec b) { return {a.x-b.x, a.y-b.y, a.z-b.z}; }
inline Vec operator*(Vec a, float n) { return {a.x*n, a.y*n, a.z*n}; }
inline float dot(Vec a, Vec b) { return a.x*b.x + a.y*b.y + a.z*b.z; }
struct Camera { Vec origin, right, up, forward; float sx{}, sy{}; };

// Clip in homogeneous coordinates before perspective division. A corner
// behind the eye can cut a few edges without invalidating the other faces.
struct Vertex { double x, y, w; };
inline bool clip(Vertex a, Vertex b, int width, int height, integration::esp::Line& line) noexcept {
    double first = 0, last = 1;
    const auto plane = [&](double u, double v) {
        if (!std::isfinite(u) || !std::isfinite(v) || (u < 0 && v < 0)) return false;
        if (u < 0) first = (std::max)(first, u/(u-v));
        if (v < 0) last = (std::min)(last, u/(u-v));
        return first <= last;
    };
    if (!plane(a.w-.05, b.w-.05) ||
        !plane(a.w+a.x, b.w+b.x) || !plane(a.w-a.x, b.w-b.x) ||
        !plane(a.w+a.y, b.w+b.y) || !plane(a.w-a.y, b.w-b.y)) return false;

    const auto screen = [&](double t, float& x, float& y) {
        // Use the exact shared endpoints for every unclipped corner.
        const auto w = (1-t)*a.w + t*b.w;
        const auto nx = ((1-t)*a.x + t*b.x)/w;
        const auto ny = ((1-t)*a.y + t*b.y)/w;
        x = static_cast<float>(std::clamp(1+nx, 0., 2.) * width * .5);
        y = static_cast<float>(std::clamp(1-ny, 0., 2.) * height * .5);
    };
    screen(first, line.x1, line.y1);
    screen(last, line.x2, line.y2);
    return true;
}

inline void wireframe(const Camera& camera, Vec lower, Vec upper, int width, int height,
                      std::vector<integration::esp::Line>& lines) {
    if (width <= 0 || height <= 0 || !(camera.sx > 0 && camera.sy > 0)) return;
    std::array<Vertex, 8> corners;
    for (unsigned i = 0; i < corners.size(); ++i) {
        const Vec point{i&1 ? upper.x : lower.x, i&2 ? upper.y : lower.y, i&4 ? upper.z : lower.z};
        const Vec d = point - camera.origin;
        corners[i] = {dot(d, camera.right)*camera.sx, dot(d, camera.up)*camera.sy, dot(d, camera.forward)};
    }
    // Flip one coordinate at a time, emitting each undirected edge once.
    for (unsigned i = 0; i < corners.size(); ++i) {
        for (unsigned axis : {1u, 2u, 4u}) {
            if (i & axis) continue;
            integration::esp::Line line{};
            if (clip(corners[i], corners[i | axis], width, height, line)) lines.push_back(line);
        }
    }
}
}
