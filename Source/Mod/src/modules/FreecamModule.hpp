#pragma once
#include "../framework/Module.hpp"
#include "EspWireframe.hpp"
#include <array>
#include <optional>

namespace utility::modules {
class FreecamModule final : public Module {
public:
    std::string_view name() const noexcept override { return "Freecam"; }
    ModuleCategory category() const noexcept override { return ModuleCategory::visual; }
    bool available() const noexcept override;
    bool has_value() const noexcept override { return true; }
    std::string_view value_label() const noexcept override { return "Speed"; }
    std::string_view value_suffix() const noexcept override { return " blocks/s"; }
    int value_decimals() const noexcept override { return 0; }
    float minimum_value() const noexcept override { return 1; }
    float maximum_value() const noexcept override { return 40; }
    float value() const noexcept override;
    void set_value(float speed) noexcept override;
    void adjust_value(int direction) noexcept override;
    FreecamModule() { set_keybind(0xdc); } // VK_OEM_5, backslash/pipe
    void on_register(EventBus&) override;
    void on_enable() override;
    void on_disable() override;
    void on_input_frame(bool gameplay) noexcept override;

    static bool active() noexcept;
    struct Origins { esp_projection::Vec anchor, eye; };
    static std::optional<Origins> origins() noexcept;
    static void camera(const esp_projection::Camera& camera) noexcept;
    static std::array<void*, 5> callbacks() noexcept;
    static void set_dispatch(unsigned char* dispatch) noexcept;
};
}
