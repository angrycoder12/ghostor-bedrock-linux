#pragma once
#include "../framework/Module.hpp"
#include "../integration/WorldHud.hpp"
#include <cwchar>

namespace utility::modules {
class SpeedometerModule final : public Module {
public:
    std::string_view name() const noexcept override { return "Speedometer"; }
    ModuleCategory category() const noexcept override { return ModuleCategory::movement; }
    bool available() const noexcept override { return integration::WorldHud::instance().ready(); }
    std::string_view boolean_setting_name() const noexcept override { return "Vertical speed"; }
    bool boolean_setting() const noexcept override { return vertical_; }
    void set_boolean_setting(bool value) noexcept override { vertical_=value; }
    void on_disable() override { integration::WorldHud::instance().measure(false); }
    void on_input_frame(bool gameplay) noexcept override {
        integration::WorldHud::instance().measure(enabled() && gameplay);
    }
    std::wstring hud_line() const override {
        float horizontal{}, vertical{};
        if (!integration::WorldHud::instance().speed(horizontal, vertical)) return L"Speed  --  blocks/s";
        wchar_t line[64]{};
        if (!vertical_) swprintf_s(line, L"XZ  %.1f   blocks/s", double(horizontal));
        else swprintf_s(line, L"XZ  %.1f    Y  %+.1f   blocks/s", double(horizontal), double(vertical));
        return line;
    }
private:
    bool vertical_{true};
};
}
