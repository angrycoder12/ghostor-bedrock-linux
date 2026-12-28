#pragma once

#include "../framework/Module.hpp"
#include <cstdint>

namespace utility::modules {

// Input-only adapter for the default W / Left Ctrl bindings. All input-frame
// and physical-key callbacks run on the renderer thread. Shutdown disables
// modules only after joining that thread.
class AutoSprintModule final : public Module {
public:
    std::string_view name() const noexcept override { return "autosprint"; }
    ModuleCategory category() const noexcept override { return ModuleCategory::movement; }
    bool has_value() const noexcept override { return true; }
    std::string_view value_label() const noexcept override { return "Start delay"; }
    std::string_view value_suffix() const noexcept override { return " ms"; }
    int value_decimals() const noexcept override { return 0; }
    float value() const noexcept override { return static_cast<float>(delay_); }
    float maximum_value() const noexcept override { return 250; }
    void set_value(float value) noexcept override;
    void adjust_value(int direction) noexcept override { set_value(value()+25.f*direction); }
    void on_enable() override;
    void on_disable() override;
    void on_input_frame(bool gameplay) noexcept override;
    void on_physical_key(unsigned key, bool down) noexcept override;

private:
    bool send_sprint(bool down) noexcept;
    void release() noexcept;
    bool owns_left_ctrl_{};
    bool physical_left_ctrl_{};
    bool release_failed_{};
    bool press_failed_{};
    std::uint16_t scan_code_{};
    unsigned delay_{50};
    std::uint64_t ready_at_{};
};
}
