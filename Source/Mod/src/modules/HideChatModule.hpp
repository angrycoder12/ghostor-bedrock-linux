#pragma once
#include "../framework/Module.hpp"
#include <array>

namespace utility::modules {
class HideChatModule final : public Module {
public:
    std::string_view name() const noexcept override { return "HideChat"; }
    ModuleCategory category() const noexcept override { return ModuleCategory::gui; }
    std::string_view boolean_setting_name() const noexcept override { return "On combat"; }
    bool boolean_setting() const noexcept override { return combat_; }
    void set_boolean_setting(bool value) noexcept override;
    bool has_value() const noexcept override { return true; }
    bool value_visible() const noexcept override { return combat_; }
    std::string_view value_label() const noexcept override { return "Duration"; }
    std::string_view value_suffix() const noexcept override { return " s"; }
    int value_decimals() const noexcept override { return 0; }
    float minimum_value() const noexcept override { return 1; }
    float maximum_value() const noexcept override { return 30; }
    float value() const noexcept override { return static_cast<float>(seconds_); }
    void set_value(float value) noexcept override;
    void adjust_value(int direction) noexcept override { set_value(value()+direction); }
    bool available() const noexcept override;
    void on_register(EventBus&) override;
    void on_enable() override;
    void on_disable() override;
    static std::array<void*, 2> callbacks() noexcept;
    static void set_dispatch(unsigned char* dispatch) noexcept;
private:
    bool combat_{};
    unsigned seconds_{10};
};
}
