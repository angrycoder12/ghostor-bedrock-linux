#pragma once
#include "../framework/Module.hpp"

namespace utility::modules {
// Build-specific ray and distance checks for Bedrock 1.26.65.1 and 1.26.71.1.
class CurrentReachModule final : public Module {
public:
    explicit CurrentReachModule(bool block) : block_(block) {}
    ~CurrentReachModule() override;
    std::string_view name() const noexcept override { return block_ ? "BlockReach" : "EntityReach"; }
    ModuleCategory category() const noexcept override { return block_ ? ModuleCategory::world : ModuleCategory::combat; }
    bool available() const noexcept override;
    bool has_value() const noexcept override { return true; }
    float value() const noexcept override;
    float minimum_value() const noexcept override { return 3.0F; }
    float maximum_value() const noexcept override { return 7.0F; }
    void set_value(float value) noexcept override;
    void adjust_value(int direction) noexcept override;
    void on_register(EventBus&) override;
    void on_enable() override;
    void on_disable() override;
private:
    bool block_;
};
}
