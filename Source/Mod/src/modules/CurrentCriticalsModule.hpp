#pragma once
#include "../framework/Module.hpp"
#include <mutex>

namespace utility::modules {
class CurrentCriticalsModule final : public Module {
public:
    ~CurrentCriticalsModule() override;
    std::string_view name() const noexcept override { return "Criticals"; }
    ModuleCategory category() const noexcept override { return ModuleCategory::combat; }
    bool available() const noexcept override;
    std::string_view boolean_setting_name() const noexcept override { return "Local damage"; }
    bool boolean_setting() const noexcept override { return local_; }
    void set_boolean_setting(bool value) noexcept override;
    std::wstring hud_line() const override;
    void on_input_frame(bool gameplay) noexcept override;
    static void observe(const void* player, const void* hit) noexcept;
    void on_register(EventBus&) override;
    void on_enable() override;
    void on_disable() override;
private:
    bool change(bool enable) noexcept;
    unsigned char* image_{};
    bool newer_{}, ready_{}, patched_{}, local_{};
    std::mutex mutex_;
};
}
