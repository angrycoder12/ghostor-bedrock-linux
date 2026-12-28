#pragma once
#include "../framework/Config.hpp"
#include "../framework/ModuleManager.hpp"
#include <Windows.h>
#include <algorithm>
#include <array>

namespace utility::integration {

struct HudRow {
    static constexpr int toggle=-1, value=-2, key=-3;
    Module* module{};
    int setting{toggle};
    std::string_view field() const noexcept {
        if (setting==toggle) return {};
        if (setting==value) return "value";
        if (setting==key) return "key";
        return module->boolean_setting_name(setting);
    }
};

class HudNavigation {
    static constexpr int count = static_cast<int>(ModuleCategory::gui)+1;
    void select(const ModuleManager& modules, std::string_view name, std::string_view option) {
        const auto items=rows(modules);
        int parent=-1;
        for (int i=0; i<static_cast<int>(items.size()); ++i) {
            if (items[i].module->name()!=name) continue;
            if (items[i].setting==HudRow::toggle) parent=i;
            if (items[i].field()==option) { row=i; return; }
        }
        row=parent>=0 ? parent : 0;
    }
public:
    int category{}, row{};
    bool expanded{};
    Module *open{}, *binding{}, *conflict{};

    std::vector<HudRow> rows(const ModuleManager& modules) const {
        std::vector<HudRow> result;
        for (const auto& entry : modules.modules()) {
            auto* m=entry.get();
            if (static_cast<int>(m->category())!=category) continue;
            result.push_back({m});
            if (m!=open) continue;
            if (m->available()) {
                for (std::size_t n=0; n<m->boolean_setting_count(); ++n)
                    result.push_back({m,static_cast<int>(n)});
                if (m->value_visible()) result.push_back({m,HudRow::value});
            }
            result.push_back({m,HudRow::key});
        }
        return result;
    }

    void cancel() noexcept { binding=conflict=nullptr; }
    void restore(const ModuleManager& modules, const HudPosition& saved) {
        cancel();
        category=std::clamp(saved.category,0,count-1);
        expanded=saved.expanded;
        open=nullptr;
        row=0;
        if (!expanded) return;
        for (const auto& m : modules.modules())
            if (static_cast<int>(m->category())==category && m->name()==saved.open) open=m.get();
        if (!saved.selected.empty()) select(modules,saved.selected,saved.option);
        else if (saved.row>=0 && saved.row<static_cast<int>(rows(modules).size())) row=saved.row;
    }

    HudPosition position(const ModuleManager& modules) const {
        HudPosition saved{category,row,expanded};
        if (!expanded) return saved;
        if (open) saved.open=open->name();
        const auto items=rows(modules);
        if (row>=0 && row<static_cast<int>(items.size())) {
            saved.selected=items[row].module->name();
            saved.option=items[row].field();
        }
        return saved;
    }

    // Return true for changes that need saving. Temporary capture and
    // conflict feedback are intentionally excluded from the profile.
    bool arrow(const ModuleManager& modules, int key, bool ctrl) {
        if (binding && !(ctrl && key==VK_LEFT)) return false;
        const auto items=rows(modules);
        const int size=static_cast<int>(items.size());
        if (row<0 || row>=size) row=0;
        if (ctrl && (key==VK_LEFT || key==VK_RIGHT)) {
            if (!expanded || !size) return false;
            auto* selected=items[row].module;
            auto* next=key==VK_RIGHT ? selected : nullptr;
            if (open==next) return false;
            cancel();
            open=next;
            select(modules,selected->name(),{});
            return true;
        }
        if (key==VK_LEFT) {
            if (!expanded) return false;
            expanded=false; open=nullptr; row=0;
        } else if (key==VK_RIGHT) {
            if (!expanded) { expanded=true; row=0; return true; }
            if (!size) return false;
            const auto [module,setting]=items[row];
            if (setting==HudRow::key) { binding=module; conflict=nullptr; return false; }
            if (!module->available()) return false;
            if (setting==HudRow::toggle) module->set_enabled(!module->enabled());
            else if (setting==HudRow::value) {
                if (module->value()>=module->maximum_value()) module->set_value(module->minimum_value());
                else module->adjust_value(1);
            } else module->set_boolean_setting(setting,!module->boolean_setting(setting));
        } else if (key==VK_DOWN || key==VK_UP) {
            const int direction=key==VK_DOWN ? 1 : -1;
            if (!expanded) category=(category+direction+count)%count;
            else if (size) row=(row+direction+size)%size;
            else return false;
        } else return false;
        return true;
    }

    bool assign(const ModuleManager& modules, unsigned vk) noexcept {
        if (!binding) return false;
        if (vk==VK_ESCAPE) { cancel(); return false; }
        if (vk==VK_BACK) vk=0;
        else if (!Module::valid_keybind(vk)) return false;
        if (vk) for (const auto& m : modules.modules()) {
            if (m.get()!=binding && m->keybind()==vk) { conflict=m.get(); return false; }
        }
        binding->set_keybind(vk);
        cancel();
        return true;
    }
    static Module* bound(const ModuleManager& modules, unsigned key) noexcept {
        if (Module::valid_keybind(key))
            for (const auto& m : modules.modules())
                if (m->available() && m->keybind()==key) return m.get();
        return nullptr;
    }
};

// Only event-time physical Ctrl state qualifies. Wine's asynchronous key
// state also includes the Left Ctrl generated by AutoSprint.
struct HudKeys {
    std::array<bool,256> held{};
    std::array<bool,256> consumed{};
    // XWayland can deliver a key-down in Wine and the matching release
    // in another workspace. Only drop stale presses when gameplay resumes.
    // Never infer a physical Ctrl press from AutoSprint's synthetic key.
    template<class IsDown> void resume(IsDown is_down) noexcept {
        for (unsigned vk=0; vk<held.size(); ++vk)
            if (held[vk] && !is_down(vk)) held[vk]=consumed[vk]=false;
    }
    bool control() const noexcept { return held[VK_LCONTROL] || held[VK_RCONTROL]; }
    bool system() const noexcept {
        return held[VK_MENU] || held[VK_LMENU] || held[VK_RMENU] || held[VK_LWIN] || held[VK_RWIN];
    }
    enum class Action { pass, consume, arrow, assign, toggle };
    Action route(const HudNavigation& nav, const ModuleManager& modules, unsigned vk,
                 unsigned flags, bool down, bool gameplay) noexcept {
        if (vk>=held.size() || (flags & LLKHF_INJECTED)) return Action::pass;
        const bool first = down && !held[vk];
        held[vk] = down;
        if (consumed[vk]) {
            if (!down) consumed[vk]=false;
            return Action::consume;
        }
        // A key pressed in chat or with a modifier must also be released
        // there normally, even if focus changes while it auto-repeats.
        if (!first || !gameplay || system() || (flags & LLKHF_ALTDOWN)) return Action::pass;
        const bool ctrl=control();
        Action action=Action::pass;
        if (nav.binding && (!ctrl || vk==VK_ESCAPE)) {
            if (Module::valid_keybind(vk) || vk==VK_ESCAPE || vk==VK_BACK) action=Action::assign;
            else if (vk!=VK_SHIFT && vk!=VK_LSHIFT && vk!=VK_RSHIFT) action=Action::consume;
        } else if (vk>=VK_LEFT && vk<=VK_DOWN && (!nav.binding || (ctrl && vk==VK_LEFT))) {
            action=Action::arrow;
        } else if (!ctrl && HudNavigation::bound(modules,vk)) {
            action=Action::toggle;
        }
        if (action==Action::pass) return action;
        consumed[vk]=true;
        return action;
    }
    static unsigned physical(unsigned vk, unsigned flags) noexcept {
        return vk == VK_CONTROL ? (flags & LLKHF_EXTENDED ? VK_RCONTROL : VK_LCONTROL) : vk;
    }
};

} // namespace utility::integration
