#include "Renderer.hpp"
#include "SyntheticInput.hpp"
#include "OverlayRegion.hpp"
#include "WorldHud.hpp"
#include "../framework/ModuleManager.hpp"
#include <algorithm>

#include <string>
#include <string_view>
#ifdef GHOSTOR_RENDER_PREVIEW
#include <cstdio>
#endif
#include <windowsx.h>
#include <dwmapi.h>
#pragma comment(lib, "dwmapi.lib")

namespace utility::integration {
namespace {
thread_local Renderer* active_renderer = nullptr;
constexpr UINT toggle_menu_message = WM_APP + 41;
constexpr UINT legacy_key_message = WM_APP + 42;
constexpr COLORREF transparent_key = RGB(255, 0, 255);
constexpr UINT module_key_message = WM_APP + 43;
constexpr unsigned enter_world_ticks = 8;
std::wstring binding_name(unsigned key) {
    if (!key) return L"None";
    if (key == VK_OEM_5) return L"\\|";
    const auto scan = MapVirtualKeyW(key, MAPVK_VK_TO_VSC_EX);
    wchar_t name[64]{};
    if (scan && GetKeyNameTextW(static_cast<LONG>(((scan & 255) << 16) |
        ((scan & 0xff00) ? (1u<<24) : 0)), name, 64)) return name;
    return L"VK " + std::to_wstring(key);
}
constexpr wchar_t panel_class_name[] = L"GhostorLinuxPanel";
constexpr wchar_t overlay_class_name[] = L"BedrockUtilityFrameworkOverlay";
struct Category { ModuleCategory category; const wchar_t* name; };
constexpr Category categories[] = {
 {ModuleCategory::combat,L"Combat"},{ModuleCategory::visual,L"Visual"},
 {ModuleCategory::movement,L"Movement"},{ModuleCategory::player,L"Player"},
 {ModuleCategory::world,L"World"},{ModuleCategory::misc,L"Misc"},{ModuleCategory::gui,L"Gui"}};
struct Row { Module* module; int setting{-1}; };
bool has_settings(const Module* module) noexcept {
    return module && (module->has_value() || module->boolean_setting_count()!=0);
}
std::vector<Row> rows_for_category(ModuleManager& manager, ModuleCategory category) {
 std::vector<Row> result;
 for (const auto& m:manager.modules()) if(m->category()==category) result.push_back({m.get()});
 return result;
}
std::wstring widen(std::string_view text) {
 int n=MultiByteToWideChar(CP_UTF8,0,text.data(),static_cast<int>(text.size()),nullptr,0);
 std::wstring result(n,L'\0');
 MultiByteToWideChar(CP_UTF8,0,text.data(),static_cast<int>(text.size()),result.data(),n);return result;
}
struct ArrayLabel {
    std::wstring name, key;
    LONG width{}, box{};
};
ArrayLabel array_label(const Module& m, bool show_keys) {
    return {widen(m.name()), show_keys && m.keybind() ? binding_name(m.keybind()) : L""};
}
void fill_rectangle(HDC dc, const RECT& r, COLORREF color) {
 auto b=CreateSolidBrush(color);FillRect(dc,&r,b);DeleteObject(b);
}
// Keep the armor popup separate from the menu in the Wine fallback.
// A single bounding rectangle spanning both would black out the left side.
RECT paint_armor(HDC dc, int width, int height, const ModuleManager& modules, armor::Textures& textures) {
    armor::Frame pieces{};
    for (const auto& m:modules.modules()) if (m->enabled()) m->armor_frame(pieces);
    const int count=static_cast<int>(std::count_if(pieces.begin(),pieces.end(),[](auto& p){return p.maximum!=0;}));
    if (!count || width<32+60*count || height<190) return {};
    RECT bounds{12,height-88,20+60*count,height-12};
    fill_rectangle(dc,bounds,RGB(16,22,29));
    const auto rgb=[](unsigned c) { return RGB(c>>16,(c>>8)&255,c&255); };
    const auto font=CreateFontW(-13,0,0,0,FW_SEMIBOLD,FALSE,FALSE,FALSE,DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,ANTIALIASED_QUALITY,DEFAULT_PITCH,L"Arial");
    const auto previous=SelectObject(dc,font);
    const int mode=SetBkMode(dc,TRANSPARENT);
    LONG x=bounds.left+4, y=bounds.top+22;
    for (const auto& p:pieces) if (p.maximum) {
        const auto& pixels=textures.get(p).pixels;
        const auto material=widen(p.material);
        RECT label{x,y-19,x+60,y-2};
        SetTextColor(dc,p.glint?RGB(226,194,255):RGB(208,223,231));
        DrawTextW(dc,material.c_str(),-1,&label,DT_CENTER|DT_VCENTER|DT_SINGLELINE|DT_NOPREFIX);
        // Composite the transparent item on the native panel at an integer
        // scale. One DIB per piece, with no per-pixel GDI allocations.
        std::array<DWORD,256> dib{};
        for (unsigned i=0; i<dib.size(); ++i) {
            const auto& c=pixels[i];
            const auto channel=[&](unsigned v,unsigned bg){ return (v*c.a+bg*(255-c.a)+127)/255; };
            dib[i]=(channel(c.r,16)<<16)|(channel(c.g,22)<<8)|channel(c.b,29);
        }
        BITMAPINFO info{};
        info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);
        info.bmiHeader.biWidth=16;
        info.bmiHeader.biHeight=-16;
        info.bmiHeader.biPlanes=1;
        info.bmiHeader.biBitCount=32;
        info.bmiHeader.biCompression=BI_RGB;
        StretchDIBits(dc,x+14,y-2,32,32,0,0,16,16,dib.data(),&info,DIB_RGB_COLORS,SRCCOPY);
        if (p.bar) {
            RECT track{x+10,y+37,x+50,y+42};
            fill_rectangle(dc,track,RGB(57,74,86));
            track.right=track.left+static_cast<LONG>((40*p.percent()+99)/100);
            if (p.remaining) fill_rectangle(dc,track,rgb(p.color()));
        } else {
            RECT text{x,y+30,x+60,y+48};
            SetTextColor(dc,rgb(p.color()));
            const auto value=std::to_wstring(p.percent())+L"%";
            DrawTextW(dc,value.c_str(),-1,&text,DT_CENTER|DT_SINGLELINE|DT_VCENTER);
        }
        x+=60;
    }
    SetBkMode(dc,mode);
    SelectObject(dc,previous);
    DeleteObject(font);
    return bounds;
}
struct Search { DWORD pid; HWND overlay; HWND best{}; long long area{}; };
BOOL CALLBACK child_match(HWND w, LPARAM p) {
 auto* pid=reinterpret_cast<DWORD*>(p);DWORD found{};GetWindowThreadProcessId(w,&found);
 if(found==*pid){*pid=0;return FALSE;}return TRUE;
}
BOOL CALLBACK window_match(HWND w, LPARAM p) {
 auto& s=*reinterpret_cast<Search*>(p);if(w==s.overlay || !IsWindowVisible(w))return TRUE;
 wchar_t class_name[100]{};GetClassNameW(w,class_name,100);
 if(!wcscmp(class_name,panel_class_name))return TRUE;
 DWORD pid{};GetWindowThreadProcessId(w,&pid);
 if(pid!=s.pid){DWORD child=s.pid;EnumChildWindows(w,child_match,reinterpret_cast<LPARAM>(&child));if(child)return TRUE;}
 RECT r{};GetClientRect(w,&r);long long area=static_cast<long long>(r.right)*r.bottom;
 if(area>s.area){s.area=area;s.best=w;}return TRUE;
}
}
bool Renderer::initialize(HMODULE module, ModuleManager& modules) noexcept {
 module_=module;modules_=&modules;
 nav_.restore(modules,saved_position_);
 stop_event_=CreateEventW(nullptr,TRUE,FALSE,nullptr);ready_event_=CreateEventW(nullptr,TRUE,FALSE,nullptr);
 if(!stop_event_ || !ready_event_){shutdown();return false;}
 thread_=CreateThread(nullptr,0,thread_entry,this,0,nullptr);
 if(!thread_ || WaitForSingleObject(ready_event_,2000)!=WAIT_OBJECT_0 || !initialized_){shutdown();return false;}
 return true;
}
void Renderer::shutdown() noexcept {
 if(stop_event_)SetEvent(stop_event_);
 if(thread_){
  // A GUI caller must keep dispatching: child-window destruction can send
  // synchronous messages back to its parent while the renderer exits.
  bool quit{};WPARAM exit_code{};
  while(MsgWaitForMultipleObjects(1,&thread_,FALSE,INFINITE,QS_ALLINPUT)==WAIT_OBJECT_0+1){
   MSG message{};
   while(PeekMessageW(&message,nullptr,0,0,PM_REMOVE)){
    if(message.message==WM_QUIT){quit=true;exit_code=message.wParam;}
    else {TranslateMessage(&message);DispatchMessageW(&message);}
   }
  }
  CloseHandle(thread_);thread_=nullptr;
  if(quit)PostQuitMessage(static_cast<int>(exit_code));
 }
 esp_canvas_.close();
 if(stop_event_){CloseHandle(stop_event_);stop_event_=nullptr;}
 if(ready_event_){CloseHandle(ready_event_);ready_event_=nullptr;}
 initialized_=false;
}
bool Renderer::initialized() const noexcept {return initialized_.load();}
DWORD WINAPI Renderer::thread_entry(void* p) noexcept {return static_cast<Renderer*>(p)->run();}
DWORD Renderer::run() noexcept {
 WNDCLASSEXW c{};c.cbSize=sizeof(c);c.lpfnWndProc=window_procedure;c.hInstance=module_;
 c.hCursor=LoadCursorW(nullptr,IDC_ARROW);c.lpszClassName=overlay_class_name;
 WNDCLASSEXW panel_class=c;panel_class.lpfnWndProc=panel_procedure;panel_class.lpszClassName=panel_class_name;
 if(!RegisterClassExW(&panel_class) && GetLastError()!=ERROR_CLASS_ALREADY_EXISTS){SetEvent(ready_event_);return 1;}
 if(!RegisterClassExW(&c) && GetLastError()!=ERROR_CLASS_ALREADY_EXISTS){SetEvent(ready_event_);return 1;}
 overlay_window_=CreateWindowExW(WS_EX_TRANSPARENT|WS_EX_TOOLWINDOW|WS_EX_TOPMOST,overlay_class_name,L"Ghostor Client",WS_POPUP,
  0,0,1,1,nullptr,nullptr,module_,this);
 if(!overlay_window_){UnregisterClassW(overlay_class_name,module_);SetEvent(ready_event_);return 1;}
 active_renderer=this;keyboard_hook_=SetWindowsHookExW(WH_KEYBOARD_LL,keyboard_hook,module_,0);
 if(!keyboard_hook_){DestroyWindow(overlay_window_);overlay_window_=nullptr;UnregisterClassW(overlay_class_name,module_);active_renderer=nullptr;SetEvent(ready_event_);return 1;}
 initialized_=true;SetEvent(ready_event_);
 while(WaitForSingleObject(stop_event_,0)==WAIT_TIMEOUT){
  MSG msg{};while(PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)){TranslateMessage(&msg);DispatchMessageW(&msg);}
  const auto frame_start=GetTickCount64();
  tick();
  if(overlay_active_) {
   // Paint this iteration, then pace to desktop presentation. The old 16 ms
   // sleep drifted against refresh and deferred each paint to the next loop.
   if(compatibility_mode_)paint(overlay_window_);else UpdateWindow(overlay_window_);GdiFlush();
   DwmFlush();
   // Wine can report a successful DwmFlush without blocking for presentation.
   const auto elapsed=GetTickCount64()-frame_start;
   if(elapsed<16)WaitForSingleObject(stop_event_,static_cast<DWORD>(16-elapsed));
  } else WaitForSingleObject(stop_event_,16);
 }
 if(modules_){modules_->commands().suspend();modules_->input_frame(false);}
 set_menu_open(false,false);UnhookWindowsHookEx(keyboard_hook_);keyboard_hook_=nullptr;active_renderer=nullptr;
 if(back_buffer_device_){SelectObject(back_buffer_device_,back_buffer_previous_bitmap_);DeleteObject(back_buffer_bitmap_);DeleteDC(back_buffer_device_);back_buffer_device_=nullptr;}
 for(auto& panel:panels_)if(panel->window)DestroyWindow(panel->window);
 panels_.clear();UnregisterClassW(panel_class_name,module_);
 DestroyWindow(overlay_window_);overlay_window_=nullptr;UnregisterClassW(overlay_class_name,module_);initialized_=false;return 0;
}
LRESULT CALLBACK Renderer::window_procedure(HWND window,UINT message,WPARAM wparam,LPARAM lparam) noexcept {
 auto* renderer=reinterpret_cast<Renderer*>(GetWindowLongPtrW(window,GWLP_USERDATA));
 if(message==WM_NCCREATE){renderer=static_cast<Renderer*>(reinterpret_cast<CREATESTRUCTW*>(lparam)->lpCreateParams);SetWindowLongPtrW(window,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(renderer));}
 switch(message){
 case WM_ERASEBKGND:return 1;
 case WM_PAINT:if(renderer)renderer->paint(window);return 0;
 case WM_NCHITTEST:return renderer && renderer->menu_visible_ ? HTCLIENT : HTTRANSPARENT;
 case module_key_message:if(renderer)renderer->module_key(static_cast<unsigned>(wparam),lparam!=0);return 0;
 case legacy_key_message:if(renderer)renderer->legacy_key(static_cast<int>(wparam),lparam!=0);return 0;
 case WM_SETCURSOR:SetCursor(LoadCursorW(nullptr,IDC_ARROW));return TRUE;
 case toggle_menu_message:if(renderer)renderer->set_menu_open(!renderer->menu_visible_);return 0;
 case WM_LBUTTONDOWN:case WM_RBUTTONDOWN:
  if(renderer)renderer->click_at(window,GET_X_LPARAM(lparam),GET_Y_LPARAM(lparam),message==WM_RBUTTONDOWN);return 0;
 case WM_MOUSEMOVE:
  if(renderer && renderer->slider_module_) renderer->drag_slider(GET_X_LPARAM(lparam));return 0;
 case WM_LBUTTONUP:
  if(renderer && renderer->slider_module_){renderer->drag_slider(GET_X_LPARAM(lparam));renderer->cancel_drag();}return 0;
 case WM_CANCELMODE:if(renderer)renderer->cancel_drag();return 0;
 case WM_CAPTURECHANGED:if(renderer)renderer->slider_module_=nullptr;return 0;
 case WM_MOUSEWHEEL:
  if(renderer){renderer->scroll_offset_=std::clamp(renderer->scroll_offset_-GET_WHEEL_DELTA_WPARAM(wparam)/WHEEL_DELTA*48,0,(std::max)(0,renderer->content_height_-renderer->viewport_height_));renderer->hits_.clear();InvalidateRect(window,nullptr,FALSE);}return 0;
 case WM_CLOSE:if(renderer)renderer->set_menu_open(false);return 0;
 }
 return DefWindowProcW(window,message,wparam,lparam);
}
HWND Renderer::find_game_window() const noexcept {Search s{GetCurrentProcessId(),overlay_window_};EnumWindows(window_match,reinterpret_cast<LPARAM>(&s));return s.best;}
bool Renderer::owns_input_window(HWND window) const noexcept {
 if(!window)return false;
 const auto root=GetAncestor(window,GA_ROOT);
 for(const auto& panel:panels_)if(panel->window && (window==panel->window || root==panel->window))return true;
 return game_window_ && (window==overlay_window_ || window==game_window_ || root==GetAncestor(game_window_,GA_ROOT));
}
bool Renderer::game_is_foreground() const noexcept {
 const auto foreground=GetForegroundWindow();
 if(owns_input_window(foreground))return true;
 // XWayland can report no Wine foreground while the pointer crosses an
 // override-redirect panel. Only the open menu may use pointer ownership as
 // a fallback, and never when another known application has focus.
 if(compatibility_mode_ && menu_visible_ && overlay_active_ &&
    (!foreground || foreground==GetDesktopWindow() || foreground==GetShellWindow())) {
  POINT pointer{};
  return GetCursorPos(&pointer) && owns_input_window(WindowFromPoint(pointer));
 }
 return false;
}
LRESULT CALLBACK Renderer::keyboard_hook(int code, WPARAM wparam, LPARAM lparam) noexcept {
    auto* self = active_renderer;
    if (code == HC_ACTION && self) {
        const auto& key = *reinterpret_cast<KBDLLHOOKSTRUCT*>(lparam);
        // Let generated movement keys reach the game without toggling a
        // Ghostor bind or impersonating the user taking over a modifier.
        if (key.dwExtraInfo == synthetic_input_tag)
            return CallNextHookEx(nullptr, code, wparam, lparam);
        const bool down = wparam == WM_KEYDOWN || wparam == WM_SYSKEYDOWN;
        const bool physical = !(key.flags & LLKHF_INJECTED);
        const unsigned vk = HudKeys::physical(key.vkCode,key.flags);
        auto& keys=self->keys_;
        const bool tracked=physical && vk<keys.held.size();
        if (tracked && self->modules_)
            for (const auto& module : self->modules_->modules()) module->on_physical_key(vk,down);
        CURSORINFO input_cursor{};
        input_cursor.cbSize=sizeof(input_cursor);
        const bool gameplay = !self->menu_visible_ && self->world_ready_ && self->game_is_foreground() &&
            GetCursorInfo(&input_cursor) && !(input_cursor.flags & CURSOR_SHOWING);
        if (tracked && self->modules_) {
            using Action=HudKeys::Action;
            const auto action=keys.route(self->nav_,*self->modules_,vk,key.flags,down,gameplay);
            switch (action) {
                case Action::arrow:
                    // Preserve physical Ctrl at the time of the press. It can
                    // be released before the queued arrow is processed.
                    PostMessageW(self->overlay_window_,legacy_key_message,vk,keys.control());
                    return 1;
                case Action::toggle: case Action::assign:
                    PostMessageW(self->overlay_window_,module_key_message,vk,action==Action::assign);
                    return 1;
                case Action::consume: return 1;
                case Action::pass: break;
            }
        }
        if (self->modules_) self->modules_->commands().key(key.vkCode, down, gameplay);
        // Releases must clear module edge state even after focus/menu changes.
        if (!down && self->modules_)
            for (const auto& module : self->modules_->modules()) module->on_key_up(key.vkCode);
        // Preserve short gameplay taps until the next native player tick.
        // Do not queue typing from chat, inventory, or clickGUI.
        if (down && gameplay && self->modules_)
            for (const auto& module : self->modules_->modules())
                if (module->enabled()) module->on_key_down(key.vkCode);
        if (!self->arrows_only_ && (key.vkCode == VK_INSERT || key.vkCode == VK_TAB)) {
            if (!down) { self->tab_held_ = false; }
            if (self->game_is_foreground() && (gameplay || self->menu_visible_ || key.vkCode == VK_INSERT)) {
                if (down && !self->tab_held_) PostMessageW(self->overlay_window_, toggle_menu_message, 0, 0);
                self->tab_held_ = down;
                return 1;
            }
        }
        if (key.vkCode == VK_ESCAPE && self->menu_visible_ && self->game_is_foreground()) {
            if (down) PostMessageW(self->overlay_window_, WM_CLOSE, 0, 0);
            return 1;
        }
    }
    return CallNextHookEx(nullptr, code, wparam, lparam);
}

void Renderer::set_menu_open(bool open, bool return_focus) noexcept {
    if (open && arrows_only_) return;
    if (open == menu_visible_) return;
    const bool had_game_focus = return_focus && game_is_foreground();
    RECT current_game_rect{};
    const bool current_rect_valid = game_window_ && GetWindowRect(game_window_, &current_game_rect);
    const bool can_restore_cursor = had_game_focus && menu_game_rect_valid_ && current_rect_valid &&
        EqualRect(&menu_game_rect_, &current_game_rect);
    if (open) {
        if (modules_) modules_->input_frame(false);
        menu_game_rect_ = current_game_rect; menu_game_rect_valid_ = current_rect_valid;
        if (menu_input_handler_) menu_mouse_captured_ = menu_input_handler_(true, false);
    }
    menu_visible_ = open;
    if (open && modules_) modules_->commands().suspend();
    cancel_drag();
    hits_.clear();
    SetWindowLongPtrW(overlay_window_, GWL_EXSTYLE, WS_EX_TOPMOST |
        (open ? WS_EX_APPWINDOW : WS_EX_TOOLWINDOW | WS_EX_TRANSPARENT));
    SetWindowPos(overlay_window_, nullptr, 0, 0, 0, 0,
        SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    if (open) {
        settings_module_ = nullptr;
        scroll_offset_ = 0;
        // Populate the window shape before showing or focusing it.
        if (!IsWindow(game_window_)) game_window_ = find_game_window();
        if (game_window_) {
            // ReleaseCapture on this overlay thread cannot release a capture
            // owned by the game's window thread. Cancel that mode there too.
            DWORD_PTR ignored{};
            SendMessageTimeoutW(game_window_, WM_CANCELMODE, 0, 0,
                SMTO_ABORTIFHUNG | SMTO_BLOCK, 100, &ignored);
        }
        RECT client{}; POINT origin{};
        if (game_window_ && GetClientRect(game_window_, &client) && ClientToScreen(game_window_, &origin)) {
            SetWindowPos(overlay_window_, HWND_TOPMOST, origin.x, origin.y, client.right, client.bottom,
                SWP_NOACTIVATE);
        }
        InvalidateRect(overlay_window_, nullptr, FALSE);
        tick();
        if(compatibility_mode_ && overlay_active_) {
            paint(overlay_window_);
            // Opening from the HUD may reuse a pre-existing no-activate
            // surface, so creation-time activation alone is not sufficient.
            if(!panels_.empty() && IsWindow(panels_.front()->window) && game_is_foreground() &&
               GetForegroundWindow()!=panels_.front()->window) {
                SetForegroundWindow(panels_.front()->window);
                SetFocus(panels_.front()->window);
                ReleaseCapture();
                ClipCursor(nullptr);
            }
        }
        else if(overlay_active_) {
            UpdateWindow(overlay_window_);
            ShowWindow(overlay_window_, SW_SHOW);
            SetForegroundWindow(overlay_window_);
            SetFocus(overlay_window_);
        }
    } else {
        // Re-enable game input before destroying the focused popup: Wine can
        // restore game focus (and its cursor grab) during DestroyWindow.
        if (menu_input_handler_) menu_input_handler_(false, can_restore_cursor);
        hide_overlay();
        menu_mouse_captured_ = false;
        if (had_game_focus && IsWindow(game_window_)) SetForegroundWindow(game_window_);
    }
}

void Renderer::tick() noexcept {
    CURSORINFO bind_cursor{};
    bind_cursor.cbSize=sizeof(bind_cursor);
    if (modules_ && (menu_visible_ || !world_ready_ || !game_is_foreground() ||
        !GetCursorInfo(&bind_cursor) || (bind_cursor.flags & CURSOR_SHOWING))) modules_->commands().suspend();
    if (!IsWindow(game_window_)) game_window_ = find_game_window();
    if (!game_window_) {
        world_ready_=false;
        hidden_cursor_ticks_=0;
        if (modules_) modules_->input_frame(false);
        set_menu_open(false, false); hide_overlay(); return;
    }
    const bool foreground = game_is_foreground();
    if (!foreground) {
        if (modules_) modules_->input_frame(false);
        if(!compatibility_mode_)set_menu_open(false, false);
        hide_overlay();
        world_ready_ = false;
        hidden_cursor_ticks_ = 0;
        return;
    }
    if (!menu_visible_) {
        CURSORINFO cursor{};
        cursor.cbSize=sizeof(cursor);
        if (GetCursorInfo(&cursor)) {
            if (!(cursor.flags & CURSOR_SHOWING)) {
                hidden_cursor_ticks_ = (std::min)(hidden_cursor_ticks_ + 1, enter_world_ticks);
                world_ready_ = hidden_cursor_ticks_ >= enter_world_ticks;
            } else { hidden_cursor_ticks_ = 0; world_ready_ = false; }
        } else { hidden_cursor_ticks_ = 0; world_ready_ = false; }
    }
    if (modules_) modules_->input_frame(world_ready_ && !menu_visible_ && !IsIconic(game_window_));
    if (modules_ && world_ready_ && !menu_visible_) modules_->tick();
    if (!menu_visible_ && !world_ready_) { hide_overlay(); return; }
    RECT client{}; POINT origin{};
    if (!GetClientRect(game_window_, &client) || !ClientToScreen(game_window_, &origin) || IsIconic(game_window_)) {
        if(!compatibility_mode_)set_menu_open(false, false);
        hide_overlay(); return;
    }
    if (menu_visible_) {
        ClipCursor(nullptr);
        if(!cursor_increments_)do { ++cursor_increments_; } while (ShowCursor(TRUE)<0);
    }
    if (!overlay_active_) {
        ++hud_session_;
        keys_.resume([](unsigned vk) { return (GetAsyncKeyState(vk)&0x8000)!=0; });
    }
    overlay_active_=true;
    SetWindowPos(overlay_window_, HWND_TOPMOST, origin.x, origin.y, client.right, client.bottom,
        SWP_NOACTIVATE | (compatibility_mode_ ? 0 : SWP_SHOWWINDOW));
    InvalidateRect(overlay_window_, nullptr, FALSE);
}

void Renderer::cancel_drag() noexcept {
    slider_module_=nullptr;
    // Only release a capture belonging to one of our renderer windows.
    const auto captured=GetCapture();
    if(captured && (captured==overlay_window_ || std::any_of(panels_.begin(),panels_.end(),
        [captured](const auto& panel){return panel->window==captured;})))ReleaseCapture();
}

void Renderer::click_at(HWND source, int x, int y, bool right) noexcept {
    if (!menu_visible_) return;
    const POINT point{x, y};
    for (const auto& hit : hits_) {
        if (!PtInRect(&hit.rect, point)) continue;
        if (hit.action == 0) {
            if (right) {
                if (has_settings(hit.module))
                    settings_module_ = settings_module_ == hit.module ? nullptr : hit.module;
            }
            else hit.module->set_enabled(!hit.module->enabled());
        } else if (hit.action == 2 && !right && hit.module->available()) {
            hit.module->set_boolean_setting(hit.setting,!hit.module->boolean_setting(hit.setting));
        } else if (!right && hit.module->available()) {
            slider_module_ = hit.module;
            slider_rect_ = hit.rect;
            SetCapture(source);
            drag_slider(x);
            if(GetCapture()!=source)slider_module_=nullptr;
        }
        hits_.clear();
        InvalidateRect(overlay_window_, nullptr, FALSE);
        return;
    }
}


void Renderer::drag_slider(int x) noexcept {
    if (!slider_module_ || !menu_visible_) return;
    const float fraction = std::clamp(static_cast<float>(x - slider_rect_.left) /
        (std::max)(1L, slider_rect_.right - slider_rect_.left - 1), 0.0F, 1.0F);
    slider_module_->set_value(slider_module_->minimum_value() + fraction *
        (slider_module_->maximum_value() - slider_module_->minimum_value()));
    InvalidateRect(overlay_window_, nullptr, FALSE);
}

std::wstring Renderer::key_label(const Module* module) const {
    if (nav_.binding != module) return binding_name(module->keybind());
    if (nav_.conflict) return L"Used by " + widen(nav_.conflict->name());
    return L"Press a key";
}

void Renderer::module_key(unsigned key, bool rebind) noexcept {
    CURSORINFO cursor{};
    cursor.cbSize = sizeof(cursor);
    if (!modules_ || !world_ready_ || menu_visible_ || !game_is_foreground() || IsIconic(game_window_) ||
        !GetCursorInfo(&cursor) || (cursor.flags & CURSOR_SHOWING)) {
        nav_.cancel();
        return;
    }
    if (rebind) {
        refresh_hud(nav_.assign(*modules_,key));
        return;
    }
    if (nav_.binding) return;
    auto* module=HudNavigation::bound(*modules_,key);
    if (!module) return;
    module->set_enabled(!module->enabled());
    refresh_hud(true);
}

void Renderer::legacy_key(int key, bool ctrl) noexcept {
    CURSORINFO cursor{};
    cursor.cbSize = sizeof(cursor);
    if (menu_visible_ || !world_ready_ || !game_is_foreground() || !IsWindow(game_window_) ||
        IsIconic(game_window_) || !GetCursorInfo(&cursor) || (cursor.flags & CURSOR_SHOWING)) return;
    refresh_hud(nav_.arrow(*modules_,key,ctrl));
}

void Renderer::refresh_hud(bool save) noexcept {
    // Persist this revision across frames. A shortcut can change a module
    // outside the current category while the visible rows stay identical.
    ++hud_revision_;
    // Wine may restack the game above the independent ArrayList popup
    // when navigation repaints. Reassert it on this frame and once after
    // the compositor settles, without destroying the window or toggling it.
    if (list_visible_) {
        list_refresh_at_ = 0;
        list_retries_ = 2;
    }
    if (save && save_hud_) save_hud_(nav_.position(*modules_));
    InvalidateRect(overlay_window_, nullptr, FALSE);
}

// Only data crosses the bridge. Encode UTF-16 code units so localized key
// names, quotes and non-ASCII settings are safe in a JSON string.
static std::string quoted_hud(std::wstring_view text) {
    constexpr char hex[]="0123456789abcdef";
    std::string out="\"";
    for (const auto c:text) {
        if (c>=32 && c<127 && c!='"' && c!='\\') out+=static_cast<char>(c);
        else {
            out+="\\u";
            for (int shift=12;shift>=0;shift-=4) out+=hex[(c>>shift)&15];
        }
    }
    return out+'"';
}

bool Renderer::web_hud(RECT client) {
    POINT origin{};
    if (!ClientToScreen(game_window_,&origin)) { esp_canvas_.hide_web(); return false; }
    const auto category=categories[nav_.category];
    auto rows=nav_.rows(*modules_);
    std::string json="{\"session\":"+std::to_string(hud_session_)+
        ",\"revision\":"+std::to_string(hud_revision_)+",\"title\":"+quoted_hud(nav_.expanded?category.name:L"Ghostor Client")+
        ",\"selected\":"+std::to_string(nav_.expanded?nav_.row:nav_.category)+",\"rows\":[";
    auto row=[&](std::wstring_view label,std::wstring_view value,bool setting=false,int disclosure=0) {
        if (json.back()!='[') json+=',';
        json+="["+quoted_hud(label)+","+quoted_hud(value)+(setting?",1,":",0,")+std::to_string(disclosure)+"]";
    };
    if (!nav_.expanded) for (auto& item:categories) row(item.name,L"›");
    else if (rows.empty()) row(L"No modules",L"");
    else for (const auto& [m,setting]:rows) {
        if (setting==-1) row(widen(m->name()),!m->available()?L"N/A":m->enabled()?L"ON":L"OFF",false,m==nav_.open?2:1);
        else if (setting==-3) row(L"Keybind",key_label(m),true);
        else if (setting==-2) {
            wchar_t number[32]{};
            swprintf_s(number,L"%.*f",m->value_decimals(),static_cast<double>(m->value()));
            row(widen(m->value_label()),number+widen(m->value_suffix()),true);
        } else row(widen(m->boolean_setting_name(setting)),widen(m->boolean_setting_text(setting)),true);
    }
    json+="],\"status\":[";
    bool list{},left{},show_keys{};
    armor::Frame equipment{};
    if (nav_.binding) json+=quoted_hud(L"Esc cancels · Backspace clears");
    for (const auto& m:modules_->modules()) if (m->enabled()) {
        if (m->shows_array_list()) { list=true; left=m->boolean_setting(); show_keys=m->show_array_keys(); }
        m->armor_frame(equipment);
        const auto line=m->hud_line();
        if (!line.empty()) {
            if (json.back()!='[') json+=',';
            json+=quoted_hud(line);
        }
    }
    json+=left?"],\"left\":true,\"active\":[":"],\"left\":false,\"active\":[";
    if (list) for (const auto& m:modules_->modules()) if (m->enabled()) {
        if (json.back()!='[') json+=',';
        const auto label=array_label(*m,show_keys);
        if (label.key.empty()) json+=quoted_hud(label.name);
        else json+="["+quoted_hud(label.name)+","+quoted_hud(label.key)+"]";
    }
    json+="],\"armor\":[";
    for (const auto& piece:equipment) if (piece.maximum) {
        if (json.back()!='[') json+=',';
        const auto& icon=armor_textures_.get(piece);
        json+="["+std::to_string(piece.percent())+","+(piece.bar?"1":"0")+","+std::to_string(piece.color());
        json+=","+quoted_hud(widen(piece.material))+(piece.glint?",1,\"":",0,\"");
        json.append(icon.rgba_hex.data(),icon.rgba_hex.size());
        json+="\"]";
    }
    json+="]}";
    if (!esp_canvas_.web_frame(origin,client.right,client.bottom,json)) return false;
    for (auto& panel:panels_) if (panel->window && IsWindowVisible(panel->window)) ShowWindow(panel->window,SW_HIDE);
    list_visible_=false;
    world_lines_.clear();
    for (const auto& m:modules_->modules()) if (m->enabled()) m->overlay_lines(world_lines_,client.right,client.bottom);
    esp_canvas_.publish(origin,client,{},{},world_lines_);
    return true;
}

void Renderer::paint_legacy(HDC device) noexcept {
    hits_.clear();
    const auto rows = nav_.rows(*modules_);
    const int count = nav_.expanded ? (std::max)(1, static_cast<int>(rows.size())) : 7;
    std::vector<std::wstring> status;
    if (nav_.binding) status.emplace_back(L"Esc cancels / Backspace clears");
    for (const auto& module : modules_->modules()) {
        if (!module->enabled()) continue;
        auto text = module->hud_line();
        if (!text.empty()) status.push_back(std::move(text));
    }
    const int room=IsRectEmpty(&armor_bounds_)?back_buffer_height_:armor_bounds_.top;
    const int capacity=(std::max)(1,(room-76)/26);
    if (static_cast<int>(status.size())>=capacity) status.resize(capacity-1);
    const int visible=(std::min)(count,capacity-static_cast<int>(status.size()));
    const int cursor=nav_.expanded ? nav_.row : nav_.category;
    const int first=std::clamp(cursor-visible/2,0,count-visible);
    panel_bounds_.push_back({12,12,266,64+visible*26+static_cast<int>(status.size())*26});
    fill_rectangle(device, panel_bounds_.back(), RGB(25, 29, 34));
    const auto font = CreateFontW(-16, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH, L"Arial");
    const auto previous = SelectObject(device, font);
    SetBkMode(device, TRANSPARENT);
    auto line = [&](std::wstring text, int y, COLORREF color, bool selected_off=false) {
        RECT rect{22, y, 256, y + 26};
        if (selected_off) {
            SIZE width{};
            GetTextExtentPoint32W(device,text.c_str(),static_cast<int>(text.size()),&width);
            RECT label{(std::min)(rect.left+width.cx,rect.right-36L),y,rect.right,y+26};
            rect.right=label.left;
            SetTextColor(device,RGB(255,181,154));
            DrawTextW(device,L"OFF",-1,&label,DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        }
        SetTextColor(device, color);
        DrawTextW(device, text.c_str(), -1, &rect, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
    };
    line(nav_.expanded ? categories[nav_.category].name : L"Ghostor Client", 18, RGB(86, 213, 234));
    for (int i = first; i < first+visible; ++i) {
        const bool selected = i == cursor;
        bool selected_off=false;
        std::wstring text = selected ? L"> " : L"  ";
        COLORREF color = selected ? RGB(86, 213, 234) : RGB(205, 211, 216);
        if (!nav_.expanded) text += categories[i].name;
        else if (rows.empty()) text = L"No modules";
        else {
            const auto [module, setting] = rows[i];
            if (setting == -1) {
                text += (module==nav_.open ? L"[-] " : L"[+] ") + widen(module->name());
                selected_off=selected && module->available() && !module->enabled();
                if (selected_off) text += L"  ";
                else text += !module->available() ? L"  N/A" : module->enabled() ? L"  ON" : L"  OFF";
            } else if (setting == -3) {
                text += L"    Keybind  ";
                text += key_label(module);
            } else if (setting == -2) {
                wchar_t number[32]{};
                swprintf_s(number, L"%.*f", module->value_decimals(), static_cast<double>(module->value()));
                text += L"    " + widen(module->value_label()) + L"  " + number + widen(module->value_suffix());
            } else {
                text += L"    " + widen(module->boolean_setting_name(setting));
                text += L"  " + widen(module->boolean_setting_text(setting));
            }
            if (!module->available() && !selected && setting==-1) color = RGB(111, 119, 129);
        }
        line(text, 48 + (i-first) * 26, color, selected_off);
    }
    int y = 52 + visible*26;
    for (const auto& text : status) {
        line(text, y, text == L"Crit  Hit now" ? RGB(112, 255, 146) : RGB(86, 213, 234));
        y += 26;
    }
    SelectObject(device, previous); DeleteObject(font);
}

void Renderer::hide_overlay() noexcept {
    esp_canvas_.hide_web();
    esp_canvas_.hide();
    nav_.cancel();
    overlay_active_=false;
    list_visible_=false;
    list_retries_=0;
    cancel_drag();
    hits_.clear();
    while(cursor_increments_>0){ShowCursor(FALSE);--cursor_increments_;}
    ShowWindow(overlay_window_,SW_HIDE);
    // Rebuild the menu surface on resume after focus/geometry changes.
    for(const auto& panel:panels_)if(panel->window)DestroyWindow(panel->window);
    panels_.clear();
}
LRESULT CALLBACK Renderer::panel_procedure(HWND window,UINT message,WPARAM wp,LPARAM lp) noexcept {
    auto* panel=reinterpret_cast<PanelWindow*>(GetWindowLongPtrW(window,GWLP_USERDATA));
    if(message==WM_NCCREATE){panel=static_cast<PanelWindow*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);SetWindowLongPtrW(window,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(panel));}
    if(!panel)return DefWindowProcW(window,message,wp,lp);
    if(message==WM_NCDESTROY){panel->window=nullptr;SetWindowLongPtrW(window,GWLP_USERDATA,0);return DefWindowProcW(window,message,wp,lp);}
    auto& self=*panel->renderer;
    if(message==WM_ERASEBKGND)return 1;
    if(message==WM_PAINT){
        PAINTSTRUCT ps{};const auto dc=BeginPaint(window,&ps);
        if(dc && self.back_buffer_device_)BitBlt(dc,0,0,panel->source.right-panel->source.left,panel->source.bottom-panel->source.top,self.back_buffer_device_,panel->source.left,panel->source.top,SRCCOPY);
        EndPaint(window,&ps);return 0;
    }
    if(message==WM_MOUSEACTIVATE)return self.menu_visible_?MA_ACTIVATE:MA_NOACTIVATE;
    if(message==WM_NCHITTEST)return self.menu_visible_?HTCLIENT:HTTRANSPARENT;
    if(message==WM_LBUTTONDOWN || message==WM_RBUTTONDOWN){
        self.click_at(window,GET_X_LPARAM(lp)+panel->source.left,GET_Y_LPARAM(lp)+panel->source.top,message==WM_RBUTTONDOWN);return 0;
    }
    if(message==WM_CAPTURECHANGED){self.slider_module_=nullptr;return 0;}
    if(message==WM_CANCELMODE){self.cancel_drag();return 0;}
    if((message==WM_MOUSEMOVE || message==WM_LBUTTONUP) && self.slider_module_ && GetCapture()==window){
        self.drag_slider(GET_X_LPARAM(lp)+panel->source.left);
        if(message==WM_LBUTTONUP)self.cancel_drag();
        return 0;
    }
    if(message==WM_MOUSEWHEEL)return SendMessageW(self.overlay_window_,message,wp,lp);
    if(message==WM_CLOSE){self.set_menu_open(false);return 0;}
    if(message==WM_SETCURSOR){SetCursor(LoadCursorW(nullptr,IDC_ARROW));return TRUE;}
    return DefWindowProcW(window,message,wp,lp);
}
void Renderer::present_panels() noexcept {
    if(!overlay_active_)return;
    POINT origin{};
    if (!IsWindow(game_window_) || !ClientToScreen(game_window_, &origin)) {
        esp_canvas_.hide();
        return;
    }
    const RECT canvas{0,0,back_buffer_width_,back_buffer_height_};
    // Opaque Wine popups expose every pixel of their bounding box. Keep the
    // click menu together, but never span the gap between the two HUD widgets.
    std::array<RECT, 3> surfaces{};
    for(const auto& bounds:panel_bounds_) {
        RECT clipped{};
        if(IntersectRect(&clipped,&bounds,&canvas))UnionRect(&surfaces[0],&surfaces[0],&clipped);
    }
    if(!menu_visible_) { surfaces[1]=array_list_bounds_; surfaces[2]=armor_bounds_; }
    // Submit all players together. The native canvas leaves both Wine
    // widgets clear, even when ArrayList moves to the other side.
    world_lines_.clear();
    if (!menu_visible_) {
        for (const auto& module : modules_->modules())
            if (module->enabled()) module->overlay_lines(world_lines_, canvas.right, canvas.bottom);
    }
    esp_canvas_.publish(origin, canvas, surfaces[0], surfaces[1], world_lines_);
    // A world can be replaced while the Wine window and captured cursor
    // remain unchanged. Republish the list once on entry, then reassert its
    // position after the game finishes raising its own window.
    const auto generation = WorldHud::instance().generation();
    const auto now = GetTickCount64();
    const bool show_list = !menu_visible_ && !IsRectEmpty(&surfaces[1]);
    const bool resume = !menu_visible_ && (panels_.empty() || generation != hud_generation_ ||
        !panels_.front()->window || !IsWindowVisible(panels_.front()->window));
    const bool refresh = show_list && (!list_visible_ || resume);
    if (refresh || resume) {
        list_refresh_at_ = now + 300;
        list_retries_ = 2;
    }
    const bool retry = !menu_visible_ && list_retries_ && now >= list_refresh_at_;
    if (retry) { --list_retries_; list_refresh_at_ = now + 900; }
    hud_generation_ = generation;
    list_visible_ = show_list;
    std::size_t index{};
    for(;index<surfaces.size();++index){
        const auto& bounds=surfaces[index];
        if(index==panels_.size()){
            auto panel=std::make_unique<PanelWindow>();panel->renderer=this;
            panels_.push_back(std::move(panel));
        }
        auto& panel=*panels_[index];
        RECT clipped{};
        if(!IntersectRect(&clipped,&bounds,&canvas)){
            if (panel.window && IsWindowVisible(panel.window)) ShowWindow(panel.window,SW_HIDE);
            continue;
        }
        const bool list = index == 1 && show_list;
        if (list && refresh && panel.window) DestroyWindow(panel.window);
        if (panel.window && !IsWindow(panel.window)) panel.window = nullptr;
        panel.source=clipped;
        const bool created = !panel.window;
        if(created){
            panel.window=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_TOPMOST|(menu_visible_?0:WS_EX_NOACTIVATE),panel_class_name,L"Ghostor Client Menu",WS_POPUP,
                0,0,1,1,game_window_,nullptr,module_,&panel);
            if(!panel.window)continue;
        }
        const LONG_PTR style=WS_EX_TOOLWINDOW|WS_EX_TOPMOST|
            (menu_visible_?0:WS_EX_NOACTIVATE|WS_EX_TRANSPARENT);
        const auto current_style=GetWindowLongPtrW(panel.window,GWL_EXSTYLE);
        if(current_style!=style)SetWindowLongPtrW(panel.window,GWL_EXSTYLE,style);
        RECT desired=clipped, current{};
        OffsetRect(&desired,origin.x,origin.y);
        const bool restack = (list ? refresh : resume) || retry;
        const bool showing = created || !IsWindowVisible(panel.window);
        const bool moving = showing || !GetWindowRect(panel.window,&current) || !EqualRect(&current,&desired);
        const auto w = desired.right - desired.left, h = desired.bottom - desired.top;
        const bool navigation = index == 0 && arrows_only_ && !menu_visible_;
        if (navigation && (moving || restack || current_style != style)) {
            // Wine may recreate the backing X window on remap. Apply the
            // shape before SWP_SHOWWINDOW, even at the same width and height.
            // CreateRoundRectRgn excludes one unit at its right/bottom edges.
            const auto region = CreateRoundRectRgn(0, 0, w + 1, h + 1, 22, 22);
            if (!region || !SetWindowRgn(panel.window, region, FALSE)) {
                if (region) DeleteObject(region);
                ShowWindow(panel.window, SW_HIDE);
                continue; // Retry next frame rather than exposing a square popup.
            }
        }
        if (moving || restack || current_style != style)
            SetWindowPos(panel.window,HWND_TOPMOST,desired.left,desired.top,w,h,
                SWP_NOACTIVATE|SWP_NOOWNERZORDER|SWP_SHOWWINDOW);
        if (restack)
            RedrawWindow(panel.window,nullptr,nullptr,RDW_INVALIDATE|RDW_UPDATENOW|RDW_FRAME);
        else { InvalidateRect(panel.window,nullptr,FALSE);UpdateWindow(panel.window); }
        // Transfer focus once when showing the menu, including workspace
        // recovery. A no-activate popup leaves Wine's game capture in charge.
        // Do not steal focus on subsequent paint frames or from another app.
        if(created && menu_visible_ && game_is_foreground()) {
            SetForegroundWindow(panel.window);
            SetFocus(panel.window);
            ReleaseCapture();
            ClipCursor(nullptr);
        }
    }
    for(;index<panels_.size();++index)
        if(panels_[index]->window && IsWindowVisible(panels_[index]->window))ShowWindow(panels_[index]->window,SW_HIDE);
}
void Renderer::present(HWND window, HDC target) noexcept {
    if(compatibility_mode_){GdiFlush();present_panels();return;}
    GdiFlush(); // Complete GDI writes before touching DIB pixels.
    const auto count=static_cast<std::size_t>(back_buffer_width_)*back_buffer_height_;
#ifdef GHOSTOR_RENDER_PREVIEW
    static ULONGLONG last_dump{};
    if(GetTickCount64()-last_dump>1000){
        last_dump=GetTickCount64();std::size_t magenta{},black{};
        for(std::size_t i=0;i<count;++i){const auto rgb=back_buffer_pixels_[i]&0xffffffu;magenta+=rgb==0xff00ffu;black+=rgb==0;}
        std::printf("DIB %dx%d magenta=%zu black=%zu total=%zu\n",back_buffer_width_,back_buffer_height_,magenta,black,count);std::fflush(stdout);
    }
#endif
    for(std::size_t i=0;i<count;++i) {
        const auto rgb=back_buffer_pixels_[i]&0x00ffffffu;
        back_buffer_pixels_[i]=rgb==0x00ff00ffu ? 0 : rgb|0xff000000u;
    }
    const auto region=overlay_region(back_buffer_pixels_,back_buffer_width_,back_buffer_height_);
    if(region) {
        const auto current=CreateRectRgn(0,0,0,0);
        const bool same=current && GetWindowRgn(window,current)!=ERROR && EqualRgn(current,region);
        if(current)DeleteObject(current);
        if(same || !SetWindowRgn(window,region,FALSE))DeleteObject(region);
        // A successful SetWindowRgn transfers ownership to the window system.
    }
    // An ordinary shaped X11 window avoids Wine's broken layered-window path.
    // Fetch a new DC because SetWindowRgn can change the target clipping region.
    const auto dc=GetDC(window);
    if(dc) { BitBlt(dc,0,0,back_buffer_width_,back_buffer_height_,back_buffer_device_,0,0,SRCCOPY);ReleaseDC(window,dc); }
    else BitBlt(target,0,0,back_buffer_width_,back_buffer_height_,back_buffer_device_,0,0,SRCCOPY);
}

void Renderer::paint(HWND window) noexcept {
 PAINTSTRUCT ps{};HDC target_device=BeginPaint(window,&ps);if(!target_device)return;
 if(!overlay_active_){EndPaint(window,&ps);return;}
 RECT client{};GetClientRect(window,&client);const int client_width=client.right,client_height=client.bottom;
 if(client_width<=0 || client_height<=0){EndPaint(window,&ps);return;}
 if(compatibility_mode_ && arrows_only_ && !menu_visible_) {
    try {
        if(web_hud(client)){EndPaint(window,&ps);return;}
    } catch (...) { esp_canvas_.hide_web(); }
 } else esp_canvas_.hide_web();
 if(!back_buffer_device_ || back_buffer_width_!=client_width || back_buffer_height_!=client_height){
  if(back_buffer_device_){SelectObject(back_buffer_device_,back_buffer_previous_bitmap_);DeleteObject(back_buffer_bitmap_);DeleteDC(back_buffer_device_);back_buffer_device_=nullptr;}
  back_buffer_device_=CreateCompatibleDC(target_device);
  BITMAPINFO info{};info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);
  info.bmiHeader.biWidth=client_width;info.bmiHeader.biHeight=-client_height;
  info.bmiHeader.biPlanes=1;info.bmiHeader.biBitCount=32;info.bmiHeader.biCompression=BI_RGB;
  back_buffer_bitmap_=CreateDIBSection(target_device,&info,DIB_RGB_COLORS,
      reinterpret_cast<void**>(&back_buffer_pixels_),nullptr,0);
  if(back_buffer_device_ && back_buffer_bitmap_){back_buffer_previous_bitmap_=SelectObject(back_buffer_device_,back_buffer_bitmap_);back_buffer_width_=client_width;back_buffer_height_=client_height;}
  else {if(back_buffer_device_)DeleteDC(back_buffer_device_);if(back_buffer_bitmap_)DeleteObject(back_buffer_bitmap_);back_buffer_device_=nullptr;}
 }
 if(!back_buffer_device_ || !back_buffer_pixels_){EndPaint(window,&ps);return;}
 HDC device=back_buffer_device_;
    panel_bounds_.clear();
    array_list_bounds_={};
    armor_bounds_={};
    // Draw offscreen; current-version Wine menus publish only their panel rectangles.
    fill_rectangle(device, client, compatibility_mode_?RGB(18,22,27):transparent_key);
    for (const auto& module : modules_->modules()) if (module->enabled()) module->draw_overlay(device, client_width, client_height);
    if (!menu_visible_) {
        armor_bounds_=paint_armor(device,client_width,client_height,*modules_,armor_textures_);
        paint_legacy(device);
        const auto array_list = std::find_if(modules_->modules().begin(), modules_->modules().end(),
            [](const auto& module) { return module->enabled() && module->shows_array_list(); });
        if (array_list != modules_->modules().end()) {
            bool left=(*array_list)->boolean_setting();
            const auto font = CreateFontW(-17,0,0,0,FW_SEMIBOLD,FALSE,FALSE,FALSE,DEFAULT_CHARSET,
                OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,ANTIALIASED_QUALITY,DEFAULT_PITCH,L"Arial");
            const auto old_font = SelectObject(device, font);
            SetBkMode(device, TRANSPARENT);
            const RECT navigation=panel_bounds_.front();
            const auto key_font=CreateFontW(-13,0,0,0,FW_SEMIBOLD,FALSE,FALSE,FALSE,DEFAULT_CHARSET,
                OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,ANTIALIASED_QUALITY,DEFAULT_PITCH,L"Arial");
            auto measure=[&](const std::wstring& text) {
                SIZE size{};
                if (!GetTextExtentPoint32W(device,text.c_str(),static_cast<int>(text.size()),&size) || size.cx<=0)
                    size.cx=static_cast<LONG>(text.size()*11);
                return size.cx;
            };
            std::vector<ArrayLabel> labels;
            const bool show_keys=(*array_list)->show_array_keys();
            for (const auto& module:modules_->modules()) if (module->enabled()) {
                auto& item=labels.emplace_back(array_label(*module,show_keys));
                item.width=measure(item.name);
                if (!item.key.empty()) {
                    SelectObject(device,key_font);
                    item.box=(std::max)(17L,measure(item.key)+8);
                    SelectObject(device,font);
                    item.width+=7+item.box;
                }
            }
            std::sort(labels.begin(),labels.end(),[](const ArrayLabel& a,const ArrayLabel& b) {
                return a.width==b.width ? a.name<b.name : a.width>b.width;
            });
            const LONG widest=labels.empty()?0:labels.front().width;
            // On narrow game windows the right column may overlap navigation.
            const bool fits_right = client_width-18-widest >= navigation.right+10;
            // Preserve the chosen alignment in the profile, but do not hide
            // the entire list below a tall expanded category on a short HUD.
            if (compatibility_mode_ && left && fits_right &&
                navigation.bottom + 11 + 23*static_cast<int>(labels.size()) >
                    (IsRectEmpty(&armor_bounds_)?client_height:armor_bounds_.top)) left=false;
            const bool stack=left || (compatibility_mode_ && !fits_right);
            int y = stack ? navigation.bottom+10 : 14;
            if(compatibility_mode_ && !labels.empty()) {
                array_list_bounds_={left?12:client_width-18-widest,y,left?18+widest:client_width-12,
                    y+23*static_cast<int>(labels.size())+1};
                fill_rectangle(device,array_list_bounds_,RGB(25,29,34));
            }
            constexpr UINT flags=DT_SINGLELINE|DT_VCENTER|DT_NOPREFIX;
            for (const auto& item : labels) {
                const LONG x=left?15:client_width-15-item.width;
                RECT line{x,y,x+item.width,y+23};
                if (item.box) {
                    RECT box{line.right-item.box,y+3,line.right,y+20};
                    line.right=box.left-7;
                    fill_rectangle(device,box,RGB(39,69,82));
                    SelectObject(device,key_font);
                    SetTextColor(device,RGB(225,249,255));
                    DrawTextW(device,item.key.c_str(),-1,&box,flags|DT_CENTER);
                    SelectObject(device,font);
                }
                RECT shadow=line;
                OffsetRect(&shadow,1,1);
                SetTextColor(device,RGB(0,0,0));
                DrawTextW(device,item.name.c_str(),-1,&shadow,flags|DT_LEFT);
                SetTextColor(device,RGB(86,213,234));
                DrawTextW(device,item.name.c_str(),-1,&line,flags|DT_LEFT);
                y += 23;
            }
            DeleteObject(key_font);
            SelectObject(device,old_font); DeleteObject(font);
        }
        present(window, target_device);
        EndPaint(window, &ps);
        return;
    }
    SetBkMode(device, TRANSPARENT);
    const int gap = 12;
    const int columns = (std::max)(1, (std::min)(7, (client_width - gap) / 180));
    const int width = (client_width - gap * (columns + 1)) / columns;
    const HFONT body_font = CreateFontW(-16, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH, L"Arial");
    const HGDIOBJ previous_font = SelectObject(device, body_font);
    auto label = [&](std::wstring_view text, RECT rect, COLORREF color, UINT align = DT_LEFT) {
        SetTextColor(device, color);
        DrawTextW(device, text.data(), static_cast<int>(text.size()), &rect,
            align | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
    };
    if (compatibility_mode_) {
        panel_bounds_.push_back({0,0,client_width,38});
        fill_rectangle(device, RECT{0, 0, client_width, 38}, RGB(25, 29, 34));
        label(menu_input_handler_ && !menu_mouse_captured_
            ? L"Ghostor Linux | Mouse capture unavailable; see client log | Insert closes"
            : L"Ghostor Linux | Experimental gameplay port: N/A = not ported | Insert closes",
            RECT{12, 0, client_width - 12, 38}, RGB(240, 199, 110));
    }
    hits_.clear();
    if (settings_module_ && !has_settings(settings_module_)) settings_module_ = nullptr;
    viewport_height_ = (std::max)(1, client_height - 45);
    const int viewport_top = compatibility_mode_ ? 38 : 0;
    const int saved_device = SaveDC(device);
    IntersectClipRect(device, 0, viewport_top, client_width, viewport_height_);
    int y = (compatibility_mode_ ? 46 : 16) - scroll_offset_;
    int group_height = 0;
    // Include Gui, wrapping categories on narrower game windows.
    for (int category = 0; category < 7; ++category) {
        if (category && category % columns == 0) { y += group_height + gap; group_height = 0; }
        const int x = gap + (category % columns) * (width + gap);
        const auto rows = rows_for_category(*modules_, categories[category].category);
        int height = 42 + static_cast<int>((std::max)(size_t{1}, rows.size())) * 30 + 8;
        const auto settings_height=[](const Module* module){
            return module->has_value()?66:(std::max)(66,static_cast<int>(module->boolean_setting_count())*30+12);
        };
        for (const auto& row : rows) if (row.module == settings_module_) height += settings_height(row.module);
        group_height = (std::max)(group_height, height);
        HBRUSH brush = CreateSolidBrush(RGB(25, 29, 34));
        HPEN pen = CreatePen(PS_SOLID, 1, RGB(52, 183, 204));
        const auto old_brush = SelectObject(device, brush);
        const auto old_pen = SelectObject(device, pen);
        if(compatibility_mode_)Rectangle(device,x,y,x+width,y+height);
        else RoundRect(device, x, y, x + width, y + height, 12, 12);
        panel_bounds_.push_back({x,(std::max)(y,compatibility_mode_?38:0),x+width,(std::min)(y+height,viewport_height_)});
        SelectObject(device, old_pen); SelectObject(device, old_brush);
        DeleteObject(pen); DeleteObject(brush);
        label(categories[category].name, {x + 8, y + 3, x + width - 8, y + 38}, RGB(238, 242, 245), DT_CENTER);
        int row_y = y + 42;
        if (rows.empty()) label(L"No modules", {x + 12, row_y, x + width - 10, row_y + 30}, RGB(117, 125, 135));
        for (const auto& row : rows) {
            auto* module = row.module;
            RECT rect{x + 5, row_y, x + width - 5, row_y + 30};
            if (module->enabled()) fill_rectangle(device, rect, RGB(28, 58, 66));
            label(widen(module->name()), {x + 12, row_y, x + width - 42, row_y + 30},
                !module->available() ? RGB(111, 119, 129) : module->enabled() ? RGB(86, 213, 234) : RGB(205, 211, 216));
            label(module->available() ? (has_settings(module) ? (settings_module_ == module ? L"-" : L"+") : L"") : L"N/A",
                {x + width - 42, row_y, x + width - 12, row_y + 30}, RGB(170, 185, 195), DT_RIGHT);
            if (rect.top >= viewport_top && rect.bottom <= viewport_height_) hits_.push_back({rect, module, 0});
            row_y += 30;
            if (settings_module_ == module) {
                const int expanded_height=settings_height(module);
                fill_rectangle(device, {x + 6, row_y, x + width - 6, row_y + expanded_height - 4}, RGB(18, 22, 27));
                if (module->has_value()) {
                    wchar_t value[80]{};
                    swprintf_s(value, L"%ls: %.*f%ls", widen(module->value_label()).c_str(),
                        module->value_decimals(), static_cast<double>(module->value()), widen(module->value_suffix()).c_str());
                    label(value, {x + 12, row_y, x + width - 12, row_y + 28}, RGB(203, 215, 225));
                    RECT slider{x + 12, row_y + 30, x + width - 12, row_y + 58};
                    const float range = module->maximum_value() - module->minimum_value();
                    const float fraction = range > 0 ? std::clamp((module->value() - module->minimum_value()) / range, 0.0F, 1.0F) : 0;
                    const int thumb = slider.left + static_cast<int>(fraction * (slider.right - slider.left - 1));
                    const int middle = (slider.top + slider.bottom) / 2;
                    fill_rectangle(device, {slider.left, middle - 2, slider.right, middle + 3}, RGB(60, 72, 82));
                    fill_rectangle(device, {slider.left, middle - 2, thumb, middle + 3}, RGB(52, 183, 204));
                    fill_rectangle(device, {(std::max)(slider.left, static_cast<LONG>(thumb - 4)), middle - 8,
                        (std::min)(slider.right, static_cast<LONG>(thumb + 5)), middle + 9}, RGB(86, 213, 234));
                    if (slider.top >= viewport_top && slider.bottom <= viewport_height_) hits_.push_back({slider, module, 1});
                } else if (module->boolean_setting_count()) {
                    for(std::size_t setting=0;setting<module->boolean_setting_count();++setting){
                        RECT toggle{x + 12, row_y + 6 + static_cast<int>(setting)*30,
                            x + width - 12, row_y + 36 + static_cast<int>(setting)*30};
                        auto text = std::wstring(module->boolean_setting(setting) ? L"[x] " : L"[ ] ") + widen(module->boolean_setting_name(setting));
                        label(text, toggle, RGB(203,215,225));
                        if (toggle.top >= viewport_top && toggle.bottom <= viewport_height_) hits_.push_back({toggle, module, 2, setting});
                    }
                }
                row_y += expanded_height;
            }
        }
    }
    if(saved_device)RestoreDC(device,saved_device);
    content_height_ = y + scroll_offset_ + group_height + 12;
    const int maximum_scroll = (std::max)(0, content_height_ - viewport_height_);
    if (scroll_offset_ > maximum_scroll) {
        scroll_offset_ = maximum_scroll;
        hits_.clear();
        InvalidateRect(window, nullptr, FALSE);
    }
    const int footer_top=compatibility_mode_?(std::min)(viewport_height_,content_height_):viewport_height_;
    const int footer_bottom=(std::min)(client_height,footer_top+45);
    panel_bounds_.push_back({0,footer_top,client_width,footer_bottom});
    fill_rectangle(device, {0, footer_top, client_width, footer_bottom}, compatibility_mode_?RGB(25,29,34):transparent_key);
    label(L"TAB / ESC  Close     Left click  Toggle     Right click  Settings     Scroll  More",
        {16, footer_top, client_width - 16, footer_bottom}, RGB(146, 163, 175));

    SelectObject(device,previous_font);DeleteObject(body_font);
    present(window, target_device);
    EndPaint(window,&ps);
}
} // namespace utility::integration







