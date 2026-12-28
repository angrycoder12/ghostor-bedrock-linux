#pragma once

#include <Windows.h>
#include <atomic>
#include <cstddef>

namespace utility::integration {
// Our generated keys must reach Minecraft, but must not trigger Ghostor binds
// or be mistaken for a physical key taking ownership of a modifier.
// RAWKEYBOARD.ExtraInformation is only 32 bits, even in a 64-bit process.
inline constexpr ULONG_PTR synthetic_input_tag = 0x47535052u;
inline std::atomic_uint sprint_raw_presses{};

inline void observe_sprint_input(const RAWINPUT& input) noexcept {
    if (input.header.dwType != RIM_TYPEKEYBOARD ||
        input.header.dwSize < offsetof(RAWINPUT, data) + sizeof(RAWKEYBOARD)) return;
    const auto& key = input.data.keyboard;
    if (key.ExtraInformation == synthetic_input_tag && key.MakeCode != 0 &&
        (key.VKey == VK_CONTROL || key.VKey == VK_LCONTROL) && !(key.Flags & RI_KEY_BREAK))
        sprint_raw_presses.fetch_add(1, std::memory_order_relaxed);
}
}
