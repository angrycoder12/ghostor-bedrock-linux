#pragma once
#include "../framework/Module.hpp"
#include <atomic>
#include <array>

namespace utility::modules {
// Picker occlusion branch. Player-only filtering is not yet ported.
class CurrentGhostHandModule final : public Module {
public:
    ~CurrentGhostHandModule() override;
    std::string_view name() const noexcept override { return "Ghost Hand"; }
    ModuleCategory category() const noexcept override { return ModuleCategory::combat; }
    bool available() const noexcept override { return ready_; }
    void on_register(EventBus&) override;
    void on_enable() override;
    void on_disable() override;
private:
    bool change(bool enable) noexcept;
    unsigned char* branch_{};
    std::array<unsigned char,17> original_{};
    bool ready_{};
    std::atomic_bool patched_{};
};
}
