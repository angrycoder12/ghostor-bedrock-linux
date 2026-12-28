#pragma once
#include "../framework/Module.hpp"
namespace utility::modules {
class ArrayListModule final : public Module {
public:
    std::string_view name() const noexcept override { return "ArrayList"; }
    ModuleCategory category() const noexcept override { return ModuleCategory::gui; }
    bool shows_array_list() const noexcept override { return true; }
    std::string_view boolean_setting_name() const noexcept override { return "Left"; }
    bool boolean_setting() const noexcept override { return left_.load(); }
    void set_boolean_setting(bool left) noexcept override { left_=left; }
    std::size_t boolean_setting_count() const noexcept override { return 2; }
    std::string_view boolean_setting_name(std::size_t index) const noexcept override {
        return index==0 ? "Left" : index==1 ? "Show keys" : "";
    }
    bool boolean_setting(std::size_t index) const noexcept override {
        return index==0 ? boolean_setting() : index==1 && show_keys_;
    }
    void set_boolean_setting(std::size_t index, bool value) noexcept override {
        if (!index) set_boolean_setting(value);
        else if (index==1) show_keys_=value;
    }
    bool show_array_keys() const noexcept override { return show_keys_; }
private:
    bool show_keys_{};
    std::atomic_bool left_{false};
};
}
