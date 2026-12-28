#pragma once
#include "../framework/Module.hpp"
#include <cstdint>

namespace utility::modules {
class CurrentAirjumpModule final : public Module {
public:
    std::string_view name() const noexcept override { return "Airjump"; }
    ModuleCategory category() const noexcept override { return ModuleCategory::movement; }
    bool available() const noexcept override;
    void on_register(EventBus&) override;
    void on_enable() override;
    void on_disable() override;
    void on_physical_key(unsigned key, bool down) noexcept override;
    void on_key_down(unsigned key) noexcept override;
    void on_input_frame(bool gameplay) noexcept override;

    // Share the verified local-player observation and pinned code page with
    // the crosshair adapter. Neither reach toggle needs to be enabled.
    static void* callback() noexcept;
    static void set_dispatch(unsigned char* dispatch) noexcept;
    static void observe_player(const void* player) noexcept;

private:
    bool held_{}, fresh_{};
};
}
