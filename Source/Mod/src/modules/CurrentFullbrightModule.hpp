#pragma once
#include "../framework/Module.hpp"

namespace utility::modules {
class CurrentFullbrightModule final : public Module {
public:
    ~CurrentFullbrightModule() override;
    std::string_view name() const noexcept override { return "fullbright"; }
    ModuleCategory category() const noexcept override { return ModuleCategory::visual; }
    bool available() const noexcept override;
    void on_register(EventBus&) override;
    void on_enable() override;
    void on_disable() override;
};
}
