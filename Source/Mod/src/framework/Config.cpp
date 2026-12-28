#include "Config.hpp"
#include "Logger.hpp"
#include "ModuleManager.hpp"
#include <Windows.h>
#include <array>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <limits>
#include <locale>
#include <sstream>

namespace utility {
namespace {
constexpr std::size_t max_size = 65536;
bool replace_file(const std::filesystem::path& path, const std::string& text) {
    if (text.empty() || text.size() > max_size) return false;
    auto temp = path;
    temp += L"." + std::to_wstring(GetCurrentProcessId()) + L".tmp";
    const HANDLE file = CreateFileW(temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    DWORD written{};
    const bool complete = WriteFile(file, text.data(), static_cast<DWORD>(text.size()), &written, nullptr)
        && written == text.size() && FlushFileBuffers(file);
    const bool closed = CloseHandle(file) != FALSE;
    if (complete && closed && MoveFileExW(temp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
        return true;
    DeleteFileW(temp.c_str());
    return false;
}
}

bool Config::parse(HudPosition& position) {
    std::ifstream in(path_, std::ios::binary | std::ios::ate);
    if (!in || in.tellg() <= 0 || in.tellg() > static_cast<std::streamoff>(max_size)) return false;
    in.seekg(0);
    in.imbue(std::locale::classic());
    std::string header;
    unsigned count{};
    if (!(in >> header >> position.category >> position.row >> position.expanded >> count)
        || (header != "Ghostor-1" && header != "Ghostor-2" && header != "Ghostor-3") || position.category < 0 || position.category > 6 ||
        position.row < 0 || position.row > 1024 || count > 128) return false;
    legacy_rows_ = header != "Ghostor-3";
    if (!legacy_rows_ && (!(in >> std::quoted(position.open) >> std::quoted(position.selected) >>
        std::quoted(position.option)) || position.open.size()>128 || position.selected.size()>128 ||
        position.option.size()>128)) return false;
    decltype(entries_) parsed;
    for (unsigned i = 0; i < count; ++i) {
        Settings entry;
        std::string name;
        bool numeric{};
        if (!(in >> std::quoted(name) >> entry.enabled >> numeric) || name.empty() || name.size() > 128) return false;
        if (numeric) {
            float value{};
            if (!(in >> value) || !std::isfinite(value)) return false;
            entry.number = value;
        }
        if (header != "Ghostor-1") {
            unsigned key{};
            if (!(in >> key) || key > 255) return false;
            if (!key || Module::valid_keybind(key)) entry.keybind = key;
        }
        unsigned switches{};
        if (!(in >> switches) || switches > 64) return false;
        for (unsigned j = 0; j < switches; ++j) {
            std::string key;
            bool value{};
            if (!(in >> std::quoted(key) >> value) || key.empty() || key.size() > 128 ||
                !entry.switches.emplace(key, value).second) return false;
        }
        if (!parsed.emplace(name, std::move(entry)).second) return false;
    }
    std::string end;
    if (!(in >> end) || end != "end" || !(in >> std::ws).eof() || in.bad()) return false;
    entries_ = std::move(parsed);
    return true;
}

HudPosition Config::restore(const std::filesystem::path& path, ModuleManager& modules) noexcept {
    try {
        path_ = path;
        entries_.clear();
        preserve_invalid_ = false;
        if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES && GetLastError() == ERROR_FILE_NOT_FOUND) return {};
        HudPosition position;
        if (!parse(position)) {
            preserve_invalid_ = true;
            Logger::instance().info("Invalid or unreadable settings. Defaults active. Original retained for recovery.");
            return {};
        }
        // Validate the entire file before applying anything. Set all distances
        // and options before any enabled module can observe another's state.
        for (const auto& m : modules.modules()) {
            const auto it = entries_.find(std::string(m->name()));
            // Before the Linux Jetpack port, the unavailable module had no
            // setting row. Row 5 in those Movement profiles was Speedometer.
            if (legacy_rows_ && position.expanded && position.category == static_cast<int>(ModuleCategory::movement) &&
                position.row == 5 && m->name() == "Jetpack" && m->available() && m->has_value() &&
                it == entries_.end() && entries_.contains("Speedometer")) ++position.row;
            if (it == entries_.end()) continue;
            const auto& settings = it->second;
            if (settings.keybind) m->set_keybind(*settings.keybind);
            if (!m->available()) continue;
            if (m->has_value() && settings.number && *settings.number >= m->minimum_value() &&
                *settings.number <= m->maximum_value()) m->set_value(*settings.number);
            for (std::size_t i = 0; i < m->boolean_setting_count(); ++i) {
                auto option = settings.switches.find(std::string(m->boolean_setting_name(i)));
                if (option != settings.switches.end()) m->set_boolean_setting(i, option->second);
            }
        }
        // Older versions showed every setting inline and stored a flat row
        // index. Resolve it using the previous profile, before new rows appear.
        int old_row{};
        std::array<bool,256> assigned{};
        for (const auto& m : modules.modules()) {
            const auto it = entries_.find(std::string(m->name()));
            if (m->keybind()) {
                if (assigned[m->keybind()]) m->set_keybind(0);
                else assigned[m->keybind()] = true;
            }
            if (legacy_rows_ && position.expanded && static_cast<int>(m->category())==position.category) {
                const auto visit = [&](std::string_view field) {
                    if (old_row++ != position.row) return;
                    position.selected = m->name();
                    position.option = field;
                    if (!field.empty()) position.open = position.selected;
                };
                visit({});
                if (it != entries_.end()) {
                    if (it->second.number) visit("value");
                    if (m->name()=="Freecam") visit("key");
                    for (std::size_t i=0; i<m->boolean_setting_count(); ++i) {
                        const std::string name(m->boolean_setting_name(i));
                        if (it->second.switches.contains(name)) visit(name);
                    }
                } else if (m->name()=="Jetpack" && m->has_value() && m->available()) {
                    // The pre-Jetpack Movement index was adjusted above.
                    visit("value");
                }
            }
            if (it != entries_.end() && m->available()) m->set_enabled(it->second.enabled);
        }
        Logger::instance().info("Restored Ghostor settings and arrow HUD position.");
        return position;
    } catch (...) {
        path_.clear();
        Logger::instance().info("Could not load settings. Saving disabled for this session.");
        return {};
    }
}

void Config::save(const ModuleManager& modules, HudPosition position) noexcept {
    if (path_.empty()) return;
    try {
        // Keep settings for modules that were unavailable at this launch.
        for (const auto& m : modules.modules()) {
            auto& entry = entries_[std::string(m->name())];
            entry.keybind = m->keybind();
            if (!m->available()) continue;
            entry.enabled = m->enabled();
            if (m->has_value()) entry.number = m->value();
            for (std::size_t i = 0; i < m->boolean_setting_count(); ++i)
                entry.switches[std::string(m->boolean_setting_name(i))] = m->boolean_setting(i);
        }
        std::ostringstream out;
        out.imbue(std::locale::classic());
        out << std::setprecision(std::numeric_limits<float>::max_digits10)
            << "Ghostor-3 " << position.category << ' ' << position.row << ' ' << position.expanded << ' ' << entries_.size()
            << ' ' << std::quoted(position.open) << ' ' << std::quoted(position.selected) << ' ' << std::quoted(position.option) << '\n';
        for (const auto& [name, entry] : entries_) {
            out << std::quoted(name) << ' ' << entry.enabled << ' ' << entry.number.has_value();
            if (entry.number) out << ' ' << *entry.number;
            out << ' ' << entry.keybind.value_or(0) << ' ' << entry.switches.size();
            for (const auto& [key, value] : entry.switches) out << ' ' << std::quoted(key) << ' ' << value;
            out << '\n';
        }
        out << "end\n";
        if (preserve_invalid_) {
            auto backup = path_;
            backup += L"." + std::to_wstring(GetTickCount64()) + L".bak";
            if (CopyFileW(path_.c_str(), backup.c_str(), TRUE)) preserve_invalid_ = false;
        }
        if (!preserve_invalid_ && out && replace_file(path_, out.str())) {
            write_failed_ = false;
            return;
        }
    } catch (...) {}
    if (!write_failed_) Logger::instance().info("Settings save failed. Previous file retained. Will retry on next arrow change.");
    write_failed_ = true;
}
}
