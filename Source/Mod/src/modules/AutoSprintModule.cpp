#include "AutoSprintModule.hpp"
#include "FreecamModule.hpp"
#include <algorithm>
#include <cmath>

#include "../framework/Logger.hpp"
#include "../integration/SyntheticInput.hpp"

namespace utility::modules {
namespace {
bool held(int key) noexcept { return (GetAsyncKeyState(key) & 0x8000) != 0; }
}

bool AutoSprintModule::send_sprint(bool down) noexcept {
    INPUT input{};
    input.type = INPUT_KEYBOARD;
    // Wine forwards wScan as RAWKEYBOARD.MakeCode. A virtual-key-only
    // press can therefore arrive at GameInput with a zero make code.
    input.ki.wScan = scan_code_;
    input.ki.dwFlags = KEYEVENTF_SCANCODE | (down ? 0 : KEYEVENTF_KEYUP);
    input.ki.dwExtraInfo = integration::synthetic_input_tag;
    return SendInput(1, &input, sizeof(input)) == 1;
}

void AutoSprintModule::release() noexcept {
    if (!owns_left_ctrl_) return;
    // A real Left Ctrl press takes ownership. Sending key-up in that case
    // would cancel a key the user is still physically holding.
    if (physical_left_ctrl_ || send_sprint(false)) {
        owns_left_ctrl_ = false;
        release_failed_ = false;
    } else if (!release_failed_) {
        release_failed_ = true;
        Logger::instance().info("AutoSprint: Ctrl release failed; retrying on input frames. Tap Left Ctrl if input remains held.");
    }
}

void AutoSprintModule::set_value(float value) noexcept {
    if (!std::isfinite(value)) return;
    delay_=static_cast<unsigned>(std::round(std::clamp(value,0.f,250.f)/25.f))*25;
    ready_at_=0;
}

void AutoSprintModule::on_enable() {
    if (!owns_left_ctrl_) {
        const auto scan = MapVirtualKeyW(VK_LCONTROL, MAPVK_VK_TO_VSC);
        if (!scan || scan > 0xff) {
            Logger::instance().info("AutoSprint could not map Left Ctrl in Wine.");
            set_enabled(false);
            return;
        }
        scan_code_ = static_cast<std::uint16_t>(scan);
    }
    ready_at_ = 0;
    Logger::instance().info("AutoSprint enabled with mapped Left Ctrl scan code.");
}

void AutoSprintModule::on_disable() {
    release();
    press_failed_ = false;
    ready_at_ = 0;
}

void AutoSprintModule::on_physical_key(unsigned key, bool down) noexcept {
    // Do not sample GetAsyncKeyState here: low-level keyboard callbacks run
    // before Windows updates that state. No logging or game calls here.
    if (key == VK_LCONTROL) {
        physical_left_ctrl_ = down;
        if (down) {
            owns_left_ctrl_ = false;
            release_failed_ = false;
        }
    }
}

void AutoSprintModule::on_input_frame(bool gameplay) noexcept {
    if (!enabled() && !owns_left_ctrl_) return;
    const auto now = GetTickCount64();
    const bool forward = held('W');
    if (!forward) press_failed_ = false;
    // Sampling Ctrl is safe only when our synthetic press is not held.
    if (!owns_left_ctrl_) physical_left_ctrl_ = held(VK_LCONTROL);
    DWORD foreground_pid{};
    const auto foreground = GetForegroundWindow();
    const bool focused = foreground && GetWindowThreadProcessId(foreground, &foreground_pid) &&
        foreground_pid == GetCurrentProcessId() && !IsIconic(foreground);
    CURSORINFO cursor{};
    cursor.cbSize = sizeof(cursor);
    const bool captured = GetCursorInfo(&cursor) && !(cursor.flags & CURSOR_SHOWING);
    const bool sprint = enabled() && gameplay && !FreecamModule::active() && focused && captured && forward &&
        !held('S') && !held(VK_SHIFT) && !held(VK_MENU) && !held(VK_LWIN) && !held(VK_RWIN);
    if (!sprint || held(VK_RCONTROL) || physical_left_ctrl_ || release_failed_) {
        ready_at_ = 0;
        release();
        return;
    }
    // Re-arm after a gameplay transition or sneak release, even with W held.
    if (!ready_at_) ready_at_ = now + delay_;
    if (!owns_left_ctrl_ && !press_failed_ && now >= ready_at_) {
        // Set ownership before dispatch: SendInput can re-enter the keyboard
        // hook, where an actual physical press may transfer ownership.
        owns_left_ctrl_ = true;
        if (!send_sprint(true)) {
            owns_left_ctrl_ = false;
            press_failed_ = true;
            Logger::instance().info("AutoSprint: Ctrl press was rejected; release W to retry.");
        }
    }
}
}
