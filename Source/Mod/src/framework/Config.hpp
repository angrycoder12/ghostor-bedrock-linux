#pragma once
#include <filesystem>
#include <map>
#include <optional>
#include <string>

namespace utility {
class ModuleManager;

struct HudPosition {
    int category{}, row{};
    bool expanded{};
    // Names survive adding settings, availability changes and row reordering.
    std::string open{}, selected{}, option{};
};

class Config final {
public:
    HudPosition restore(const std::filesystem::path& path, ModuleManager& modules) noexcept;
    void save(const ModuleManager& modules, HudPosition position) noexcept;

private:
    struct Settings {
        bool enabled{};
        std::optional<float> number;
        std::optional<unsigned> keybind;
        std::map<std::string, bool> switches;
    };
    bool parse(HudPosition& position);
    std::map<std::string, Settings> entries_;
    std::filesystem::path path_;
    bool legacy_rows_{};
    bool preserve_invalid_{};
    bool write_failed_{};
};
}
