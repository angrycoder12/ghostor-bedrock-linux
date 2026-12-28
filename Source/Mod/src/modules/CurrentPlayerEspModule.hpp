#pragma once
#include "../framework/Module.hpp"

namespace utility::modules {
class CurrentPlayerEspModule final : public Module {
public:
    std::string_view name() const noexcept override { return "PlayerESP"; }
    ModuleCategory category() const noexcept override { return ModuleCategory::visual; }
    bool available() const noexcept override;
    void on_enable() override;
    void on_disable() override;
    void on_input_frame(bool gameplay) noexcept override;
    void overlay_lines(integration::esp::Drawing& drawing, int width, int height) noexcept override;
    static void set_layout(bool newer) noexcept;
    static void capture(const void* player, const void* hit) noexcept;
};
}
