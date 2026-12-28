#pragma once
#include "../framework/Module.hpp"
#include "../integration/ArmorReader.hpp"
#include "../integration/WorldHud.hpp"

namespace utility::modules {
class ArmorHudModule final : public Module {
    static constexpr std::array<std::string_view,4> labels{"Helmet","Chestplate","Leggings","Boots"};
    std::array<bool,4> bars_{};
public:
    std::string_view name() const noexcept override { return "ArmorHUD"; }
    ModuleCategory category() const noexcept override { return ModuleCategory::gui; }
    bool available() const noexcept override { return integration::armor::Monitor::instance().ready(); }
    std::size_t boolean_setting_count() const noexcept override { return labels.size(); }
    std::string_view boolean_setting_name(std::size_t i) const noexcept override {
        return i<labels.size()?labels[i]:std::string_view{};
    }
    bool boolean_setting(std::size_t i) const noexcept override { return i<bars_.size() && bars_[i]; }
    std::string_view boolean_setting_text(std::size_t i) const noexcept override {
        return boolean_setting(i)?"Bar":"%";
    }
    void set_boolean_setting(std::size_t i,bool value) noexcept override {
        if (i<bars_.size()) bars_[i]=value;
    }
    void on_input_frame(bool gameplay) noexcept override {
        integration::armor::Monitor::instance().enable(enabled() && gameplay);
    }
    void on_disable() override { integration::armor::Monitor::instance().enable(false); }
    void armor_frame(integration::armor::Frame& frame) const noexcept override {
        frame=integration::armor::Monitor::instance().read(
            integration::WorldHud::instance().generation(),GetTickCount64());
        for (std::size_t i=0; i<bars_.size(); ++i) frame[i].bar=bars_[i];
    }
};
} // namespace utility::modules
