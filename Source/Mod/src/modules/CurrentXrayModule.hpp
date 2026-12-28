#pragma once
#include "../framework/Module.hpp"

namespace utility::modules {
class CurrentXrayModule final : public Module {
public:
    std::string_view name() const noexcept override { return "Xray"; }
    ModuleCategory category() const noexcept override { return ModuleCategory::visual; }
    bool available() const noexcept override;
    void on_register(EventBus&) override;
    void on_enable() override;
    void on_disable() override;
    std::wstring hud_line() const override;
    static void* callback() noexcept;
    static void set_dispatch(unsigned char* dispatch) noexcept;
    static bool showing() noexcept;
};
}
