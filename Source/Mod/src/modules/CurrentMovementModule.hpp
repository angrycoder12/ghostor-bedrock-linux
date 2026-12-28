#pragma once
#include "../framework/Module.hpp"
#include "JetpackPolicy.hpp"

namespace utility::modules {
class CurrentMovementModule final : public Module {
public:
    enum class Mode { speed, jetpack };
    explicit CurrentMovementModule(Mode mode) : mode_(mode) {}
    std::string_view name() const noexcept override { return has_value() ? "Jetpack" : "Speed"; }
    ModuleCategory category() const noexcept override { return ModuleCategory::movement; }
    bool available() const noexcept override;
    bool has_value() const noexcept override { return mode_ == Mode::jetpack; }
    std::string_view value_label() const noexcept override { return "Speed"; }
    std::string_view value_suffix() const noexcept override { return " blocks/s"; }
    float value() const noexcept override;
    float minimum_value() const noexcept override { return jetpack::minimum_speed; }
    float maximum_value() const noexcept override { return jetpack::maximum_speed; }
    void set_value(float speed) noexcept override;
    void adjust_value(int direction) noexcept override;
    void on_disable() override;
    void on_input_frame(bool gameplay) noexcept override;

    static void configure(bool newer) noexcept;
    static void apply(void* player, const void* hit) noexcept;
private:
    Mode mode_;
};
}
