#pragma once

namespace utility::integration {
// Called on the overlay thread. Published callbacks retain no renderer/module
// pointers and become pass-through when the menu closes.
bool set_menu_input_guard(bool open, bool restore_cursor) noexcept;
}
