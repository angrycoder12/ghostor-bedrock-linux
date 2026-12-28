#pragma once
#include "EspWireframe.hpp"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace utility::modules::freecam {
using esp_projection::Vec;
using esp_projection::Camera;

struct Intent { float forward{}, right{}, vertical{}; };

// Both supported builds use a 24-byte local RawMoveInputComponent. Change
// only movement bits and the two vectors, preserving unrelated actions.
inline Intent take_input(void* raw) noexcept {
    auto* bytes = static_cast<unsigned char*>(raw);
    std::uint32_t flags{};
    float analog[2]{};
    std::memcpy(&flags, bytes, 4);
    std::memcpy(analog, bytes+4, 8);
    const auto held = [flags](unsigned bit) { return float((flags >> bit) & 1u); };
    Intent input{analog[1], -analog[0], held(7)-held(0)};
    if (input.forward == 0 && input.right == 0) {
        input.forward = held(13)-held(14);
        input.right = held(16)-held(15);
    }
    flags &= ~(0x1e000u | 0x100u | 0x80u | 1u);
    std::memcpy(bytes, &flags, 4);
    std::memset(bytes+4, 0, 8);
    std::memset(bytes+16, 0, 8);
    if (!std::isfinite(input.forward) || !std::isfinite(input.right)) return {};
    return input;
}

struct Position {
    double x{}, y{}, z{};
    explicit Position(Vec start = {}) : x(start.x), y(start.y), z(start.z) {}
    Vec point() const noexcept { return {float(x),float(y),float(z)}; }

    void advance(const Camera& cam, Intent input, float speed, double seconds) noexcept {
        // Move along the view direction. Ascend and descend stay world vertical.
        const auto forward = cam.forward * input.forward;
        const auto right = cam.right * input.right;
        Vec v{forward.x+right.x, forward.y+right.y+input.vertical, forward.z+right.z};
        const auto length = std::sqrt(dot(v,v));
        if (!(length > .0001F) || !std::isfinite(length) || !(seconds > 0)) return;
        const double scale = (std::min)(seconds, .1) * speed / (std::max)(1.f, length);
        x += v.x * scale;
        y += v.y * scale;
        z += v.z * scale;
    }
};
}
