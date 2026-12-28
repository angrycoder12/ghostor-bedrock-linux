#pragma once

#include <Windows.h>

#include <array>
#include <atomic>
#include <vector>
#include <memory>
#include <cstdint>
#include <functional>
#include "../framework/Config.hpp"
#include "EspPublisher.hpp"
#include "HudNavigation.hpp"
#include "ArmorTextures.hpp"

namespace utility {
class ModuleManager;
class Module;
}

namespace utility::integration {

class Renderer final {
public:
    using MenuInputHandler = bool(*)(bool open, bool restore_cursor) noexcept;
    void set_menu_input_handler(MenuInputHandler handler) noexcept { menu_input_handler_ = handler; }
    bool prepare_esp(HMODULE module) noexcept { return esp_canvas_.open(module); }
    void set_compatibility_mode(bool value) noexcept { compatibility_mode_ = value; }
    void set_arrows_only(bool value) noexcept { arrows_only_ = value; }
    void configure_hud(HudPosition position, std::function<void(HudPosition)> save) {
        saved_position_ = std::move(position);
        save_hud_ = std::move(save);
    }
    bool initialize(HMODULE module, ModuleManager& modules) noexcept;
    void shutdown() noexcept;
    [[nodiscard]] bool initialized() const noexcept;

private:
    MenuInputHandler menu_input_handler_{};
    bool menu_mouse_captured_{};
    RECT menu_game_rect_{};
    bool menu_game_rect_valid_{};
    bool compatibility_mode_{};
    bool arrows_only_{};
    struct PanelWindow { Renderer* renderer{}; HWND window{}; RECT source{}; };
    std::vector<std::unique_ptr<PanelWindow>> panels_;
    std::vector<RECT> panel_bounds_;
    RECT array_list_bounds_{}, armor_bounds_{};
    armor::Textures armor_textures_;
    unsigned hud_generation_{}, hud_session_{}, hud_revision_{};
    ULONGLONG list_refresh_at_{};
    unsigned list_retries_{};
    bool list_visible_{};
    EspPublisher esp_canvas_;
    esp::Drawing world_lines_;
    void hide_overlay() noexcept;
    void present_panels() noexcept;
    static LRESULT CALLBACK panel_procedure(HWND,UINT,WPARAM,LPARAM) noexcept;
    static DWORD WINAPI thread_entry(void* context) noexcept;
    static LRESULT CALLBACK window_procedure(HWND window, UINT message, WPARAM wparam, LPARAM lparam) noexcept;
    DWORD run() noexcept;
    void tick() noexcept;
    void paint(HWND window) noexcept;
    void present(HWND window, HDC target) noexcept;
    [[nodiscard]] HWND find_game_window() const noexcept;
    [[nodiscard]] bool owns_input_window(HWND window) const noexcept;
    [[nodiscard]] bool game_is_foreground() const noexcept;
    void set_menu_open(bool open, bool return_focus = true) noexcept;
    void legacy_key(int key, bool ctrl) noexcept;
    std::wstring key_label(const Module* module) const;
    void paint_legacy(HDC device) noexcept;
    bool web_hud(RECT client);
    HudPosition saved_position_{};
    HudNavigation nav_;
    HudKeys keys_;
    std::function<void(HudPosition)> save_hud_;
    void module_key(unsigned key, bool rebind) noexcept;
    void refresh_hud(bool save) noexcept;
    Module* slider_module_{};
    RECT slider_rect_{};
    void drag_slider(int x) noexcept;
    void click_at(HWND source, int x, int y, bool right) noexcept;
    void cancel_drag() noexcept;
    static LRESULT CALLBACK keyboard_hook(int code, WPARAM wparam, LPARAM lparam) noexcept;
    struct Hit { RECT rect; Module* module; int action; std::size_t setting{}; };
    std::vector<Hit> hits_;
    Module* settings_module_{};
    HHOOK keyboard_hook_{};
    bool tab_held_{};
    bool world_ready_{};
    int cursor_increments_{};
    int scroll_offset_{};
    int content_height_{};
    int viewport_height_{};

    HMODULE module_{};
    ModuleManager* modules_{};
    HANDLE thread_{};
    HANDLE stop_event_{};
    HANDLE ready_event_{};
    HWND overlay_window_{};
    HWND game_window_{};
    HDC back_buffer_device_{};
    HBITMAP back_buffer_bitmap_{};
    std::uint32_t* back_buffer_pixels_{};
    HGDIOBJ back_buffer_previous_bitmap_{};
    int back_buffer_width_{};
    int back_buffer_height_{};
    std::atomic_bool initialized_{false};
    unsigned hidden_cursor_ticks_{};
    bool menu_visible_{};
    bool overlay_active_{};
};

} // namespace utility::integration
