#pragma once
#include <cstdint>
#include <cstddef>
#include <atomic>
#include <vector>

namespace utility::integration::esp {
// Shared by the x64 Wine client and the native X11 canvas. All coordinates
// except the window origin are relative to the Minecraft client area.
struct Line { float x1, y1, x2, y2; };
// Private to the producer. The refresh number travels with the exact batch
// of lines it belongs to, even when the canvas skips intermediate frames.
struct Drawing {
    std::vector<Line> lines;
    std::uint32_t refresh{};
    void clear() noexcept { lines.clear(); refresh = 0; }
};
struct Rect { std::int32_t left, top, right, bottom; };
struct Frame {
    std::uint32_t count;
    std::int32_t x, y, width, height;
    Rect navigation, list;
    std::uint32_t refresh;
};
struct Header {
    std::uint32_t sequence;
    Frame frame;
};
static_assert(sizeof(Header) == 60 && sizeof(Line) == 16);
static_assert(std::atomic_ref<std::uint32_t>::is_always_lock_free);
// The sparse mapping covers every possible entity index, with 12 edges per
// box. Only the pages containing the current frame need to be touched.
inline constexpr std::size_t entity_slots = 1u << 18;
inline constexpr std::size_t max_lines = entity_slots * 12;
// WebKit runs as an unprivileged native process. Its only feedback is a
// heartbeat. Input, module changes and persistence stay on the Wine side.
static_assert(sizeof(Header) <= 4096);
inline constexpr std::size_t hud_offset = 4096 + max_lines * sizeof(Line);
struct Hud {
    std::uint32_t sequence, heartbeat;
    std::int32_t x,y,width,height;
    std::uint32_t length;
    char json[32768-28];
};
static_assert(sizeof(Hud)==32768 && offsetof(Hud,json)==28);
inline constexpr std::size_t bytes = hud_offset + sizeof(Hud);
}
