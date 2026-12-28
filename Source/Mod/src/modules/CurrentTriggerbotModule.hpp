#pragma once
#include "../framework/Module.hpp"
#include "../framework/Logger.hpp"
#include "../integration/WorldHud.hpp"
#include "../integration/SyntheticInput.hpp"
#include "FreecamModule.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>

namespace utility::modules {
// Only the final, range-checked crosshair result crosses into the input loop.
// Do not retain game pointers, queue attacks or catch up after a stall.
class CurrentTriggerbotModule final : public Module {
    using Clock = std::chrono::steady_clock;
    inline static std::atomic<ULONGLONG> seen_{};
    inline static std::atomic<unsigned> world_{};
    Clock::time_point next_{};
    float cps_{30};
    bool release_pending_{};

    bool reported_target_{}, reported_click_{}, reported_error_{};

    bool send_button(bool down) noexcept {
        INPUT input{};
        input.type = INPUT_MOUSE;
        input.mi.dwFlags = down ? MOUSEEVENTF_LEFTDOWN : MOUSEEVENTF_LEFTUP;
        input.mi.dwExtraInfo = integration::synthetic_input_tag;
        if (SendInput(1, &input, sizeof(input)) == 1) return true;
        if (!reported_error_) {
            reported_error_ = true;
            Logger::instance().info(down ? "Triggerbot mouse press failed in Wine."
                                        : "Triggerbot mouse release failed in Wine. Retrying.");
        }
        return false;
    }
    void release() noexcept {
        if (!release_pending_ || !send_button(false)) return;
        release_pending_ = false;
        if (!reported_click_) {
            reported_click_ = true;
            Logger::instance().info("Triggerbot sent a complete press and release through Wine.");
        }
    }
public:
    std::string_view name() const noexcept override { return "Triggerbot"; }
    ModuleCategory category() const noexcept override { return ModuleCategory::combat; }
    bool available() const noexcept override { return integration::WorldHud::instance().ready(); }
    bool has_value() const noexcept override { return true; }
    std::string_view value_label() const noexcept override { return "Click rate"; }
    std::string_view value_suffix() const noexcept override { return " CPS"; }
    int value_decimals() const noexcept override { return 0; }
    float minimum_value() const noexcept override { return 5; }
    float maximum_value() const noexcept override { return 40; }
    float value() const noexcept override { return cps_; }
    void set_value(float v) noexcept override {
        if (std::isfinite(v)) cps_=std::clamp(std::round(v),minimum_value(),maximum_value());
    }
    void adjust_value(int direction) noexcept override { set_value(cps_+direction*5.f); }
    static void observe(const void* hit) noexcept {
        int type=-1;
        if (hit) std::memcpy(&type,static_cast<const unsigned char*>(hit)+0x18,sizeof(type));
        if (type!=1) { seen_.store(0); return; }
        world_.store(integration::WorldHud::instance().generation());
        seen_.store(GetTickCount64());
    }
    void on_enable() override {
        seen_.store(0);
        next_ = {};
        reported_target_ = reported_click_ = reported_error_ = false;
        Logger::instance().info("Triggerbot enabled. Waiting for an entity under the crosshair.");
    }
    void on_disable() override { seen_.store(0); release(); }
    void on_input_frame(bool gameplay) noexcept override {
        const bool watching = enabled() && gameplay && !FreecamModule::active();
        if (!watching) seen_.store(0);
        // Bedrock polls button state. A down/up pair in the same SendInput
        // call can vanish between polls. Leave one frame in each state.
        // Release even if gameplay, focus, or the target changed meanwhile.
        if (release_pending_) { release(); return; }
        if (!watching) return;
        const auto now = Clock::now();
        if (now < next_) return;
        const auto sample = seen_.load();
        if (!sample || GetTickCount64() - sample > 65 ||
            world_.load() != integration::WorldHud::instance().generation()) return;
        if (!reported_target_) {
            reported_target_ = true;
            Logger::instance().info("Triggerbot detected a fresh entity pick.");
        }
        DWORD pid{};
        CURSORINFO cursor{};
        cursor.cbSize = sizeof(cursor);
        const auto window = GetForegroundWindow();
        if (!window || !GetWindowThreadProcessId(window, &pid) || pid != GetCurrentProcessId() ||
            IsIconic(window) || !GetCursorInfo(&cursor) || (cursor.flags & CURSOR_SHOWING) ||
            ((GetAsyncKeyState(VK_LBUTTON) | GetAsyncKeyState(VK_RBUTTON) | GetAsyncKeyState(VK_MENU)) & 0x8000) ||
            !seen_.load() || world_.load() != integration::WorldHud::instance().generation()) return;
        if (!send_button(true)) {
            next_ = now + std::chrono::milliseconds(250);
            return;
        }
        release_pending_ = true;
        const auto interval = std::chrono::microseconds(static_cast<int>(1000000 / cps_));
        next_ = (now - next_ >= interval ? now : next_) + interval;
    }
};
}
