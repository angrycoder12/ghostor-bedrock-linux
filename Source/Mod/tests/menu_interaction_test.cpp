#include "integration/Renderer.hpp"
#include "framework/ModuleManager.hpp"
#include <algorithm>
#include <iostream>

// Child windows share activation messages with the host. Exercise a real
// host message loop while waiting for asynchronous focus/paint transitions.
void pump_for(DWORD duration) {
    const auto end=GetTickCount64()+duration;
    do {
        MSG message{};
        while(PeekMessageW(&message,nullptr,0,0,PM_REMOVE)){TranslateMessage(&message);DispatchMessageW(&message);}
        MsgWaitForMultipleObjects(0,nullptr,FALSE,10,QS_ALLINPUT);
    } while(GetTickCount64()<end);
}

class Adjustable final : public utility::Module {
public:
    std::string_view name() const noexcept override { return "Test distance"; }
    utility::ModuleCategory category() const noexcept override { return utility::ModuleCategory::combat; }
    bool has_value() const noexcept override { return true; }
    float value() const noexcept override { return distance; }
    void adjust_value(int direction) noexcept override { distance = std::clamp(distance + direction * 0.5F, 3.0F, 7.0F); }
    float minimum_value() const noexcept override { return 3; }
    float maximum_value() const noexcept override { return 7; }
    void set_value(float value) noexcept override { distance = std::clamp(value, 3.0F, 7.0F); }
    float distance = 5;
};


HWND own_overlay() {
    HWND result{};
    EnumWindows([](HWND window, LPARAM context) -> BOOL {
        DWORD pid{}; GetWindowThreadProcessId(window, &pid);
        wchar_t name[100]{}; GetClassNameW(window, name, 100);
        if (pid == GetCurrentProcessId() && wcscmp(name, L"BedrockUtilityFrameworkOverlay") == 0) {
            *reinterpret_cast<HWND*>(context) = window; return FALSE;
        }
        return TRUE;
    }, reinterpret_cast<LPARAM>(&result));
    return result;
}

int visible_panels(HWND host) {
    int count{};
    EnumWindows([](HWND window,LPARAM context)->BOOL {
        DWORD pid{};GetWindowThreadProcessId(window,&pid);wchar_t name[100]{};GetClassNameW(window,name,100);
        if(pid==GetCurrentProcessId() && !wcscmp(name,L"GhostorLinuxPanel") && IsWindowVisible(window))++*reinterpret_cast<int*>(context);
        return TRUE;
    },reinterpret_cast<LPARAM>(&count));return count;
}
bool panels_keep_game_focus(HWND host) {
    struct Probe { HWND host; bool passed{true}; int count{}; } probe{host};
    EnumWindows([](HWND window,LPARAM context)->BOOL {
        auto& probe=*reinterpret_cast<Probe*>(context);
        DWORD pid{};GetWindowThreadProcessId(window,&pid);
        wchar_t name[100]{};GetClassNameW(window,name,100);
        if(pid!=GetCurrentProcessId() || wcscmp(name,L"GhostorLinuxPanel") || !IsWindowVisible(window))return TRUE;
        ++probe.count;
        probe.passed &= (GetWindowLongPtrW(window,GWL_EXSTYLE)&WS_EX_NOACTIVATE)!=0;
        probe.passed &= (GetWindowLongPtrW(window,GWL_STYLE)&WS_POPUP)!=0;
        probe.passed &= GetWindow(window,GW_OWNER)==probe.host;
        RECT menu{},game{};GetClientRect(window,&menu);GetClientRect(probe.host,&game);
        probe.passed &= menu.bottom>200 && menu.bottom<game.bottom;
        probe.passed &= SendMessageW(window,WM_MOUSEACTIVATE,reinterpret_cast<WPARAM>(probe.host),MAKELPARAM(HTCLIENT,WM_LBUTTONDOWN))==MA_NOACTIVATE;
        SendMessageW(window,WM_MOUSEMOVE,0,MAKELPARAM(20,20));
        probe.passed &= GetForegroundWindow()==probe.host;
        return TRUE;
    },reinterpret_cast<LPARAM>(&probe));
    pump_for(150); // Allow the renderer's focus poll to process the transition.
    return probe.passed && probe.count==1 && visible_panels(host)==1;
}
std::uint64_t header_pixels(HWND host) {
    struct Search { POINT origin{}; HWND panel{}; } search;
    ClientToScreen(host,&search.origin);
    EnumWindows([](HWND window,LPARAM context)->BOOL {
        auto& result=*reinterpret_cast<Search*>(context);
        DWORD pid{};GetWindowThreadProcessId(window,&pid);
        wchar_t name[100]{};GetClassNameW(window,name,100);RECT rect{};GetWindowRect(window,&rect);
        if(pid==GetCurrentProcessId() && !wcscmp(name,L"GhostorLinuxPanel") && IsWindowVisible(window) &&
            rect.left==result.origin.x && rect.top==result.origin.y){result.panel=window;return FALSE;}
        return TRUE;
    },reinterpret_cast<LPARAM>(&search));
    if(!search.panel)return 0;
    const auto dc=GetDC(search.panel);if(!dc)return 0;
    std::uint64_t hash=14695981039346656037ULL;
    for(int y=0;y<38;++y)for(int x=0;x<300;++x){hash^=GetPixel(dc,x,y);hash*=1099511628211ULL;}
    ReleaseDC(search.panel,dc);return hash;
}
void send_click(HWND controller, HWND host, UINT message, int x, int y, bool split) {
    if(!split){SendMessageW(controller,message,MK_LBUTTON,MAKELPARAM(x,y));return;}
    struct Search { POINT point; HWND panel{}; } search{{x,y}};
    ClientToScreen(host,&search.point);
    EnumWindows([](HWND window,LPARAM context)->BOOL {
        auto& result=*reinterpret_cast<Search*>(context);DWORD pid{};GetWindowThreadProcessId(window,&pid);
        wchar_t name[100]{};GetClassNameW(window,name,100);RECT rect{};GetWindowRect(window,&rect);
        if(pid==GetCurrentProcessId() && !wcscmp(name,L"GhostorLinuxPanel") && IsWindowVisible(window) && PtInRect(&rect,result.point)) {result.panel=window;return FALSE;}
        return TRUE;
    },reinterpret_cast<LPARAM>(&search));
    if(search.panel){ScreenToClient(search.panel,&search.point);SendMessageW(search.panel,message,MK_LBUTTON,MAKELPARAM(search.point.x,search.point.y));}
}
int main() {
#ifdef GHOSTOR_TEST_SPLIT
    constexpr bool split=true;constexpr int dy=30;
#else
    constexpr bool split=false;constexpr int dy=0;
#endif
    const auto instance = GetModuleHandleW(nullptr);
    WNDCLASSW c{}; c.hInstance = instance; c.lpfnWndProc = DefWindowProcW; c.lpszClassName = L"MenuInteractionTest";
    RegisterClassW(&c);
    const auto host = CreateWindowW(c.lpszClassName, L"Menu interaction test", WS_OVERLAPPEDWINDOW | WS_VISIBLE,
        100, 100, 1240, 600, nullptr, nullptr, instance, nullptr);
    ShowWindow(host, SW_SHOW);
    UpdateWindow(host);
    SetForegroundWindow(host);
    if (GetForegroundWindow() != host) {
        std::cout << "SKIP: menu interaction needs foreground access to its test window.\n";
        DestroyWindow(host); UnregisterClassW(c.lpszClassName, instance);
        return 77;
    }
    utility::ModuleManager manager;
    auto module = std::make_unique<Adjustable>(); auto* adjustable = module.get(); manager.add(std::move(module));
    utility::integration::Renderer renderer;
    renderer.set_compatibility_mode(split);
    if (!renderer.initialize(instance, manager)) return 1;
    const auto overlay = own_overlay();
    bool passed = overlay && !IsWindowVisible(overlay);
    SendMessageW(overlay, WM_APP + 41, 0, 0);
    SendMessageW(overlay, WM_PAINT, 0, 0);
    if (!(split ? (!IsWindowVisible(overlay) && visible_panels(host)==1) : IsWindowVisible(overlay)!=FALSE)) { passed = false; std::cerr << "Check failed at line " << __LINE__ << "\n"; }
    if(split && !panels_keep_game_focus(host)){passed=false;std::cerr<<"Panel mouse input must preserve the game focus and open menu.\n";}
    if(split){
        const auto other=CreateWindowW(c.lpszClassName,L"Other focus target",WS_OVERLAPPEDWINDOW,
            20,20,300,200,nullptr,nullptr,instance,nullptr);
        for(int cycle=0;cycle<3;++cycle){
            ShowWindow(other,SW_SHOW);SetForegroundWindow(other);pump_for(150);
            SendMessageW(overlay,WM_PAINT,0,0);
            if(GetForegroundWindow()!=other || visible_panels(host)!=0){passed=false;std::cerr<<"Hidden overlay must ignore queued paints after focus loss.\n";}
            ShowWindow(other,SW_HIDE);SetForegroundWindow(host);pump_for(150);
            SendMessageW(overlay,WM_PAINT,0,0);
            if(visible_panels(host)!=1){passed=false;std::cerr<<"Focus return must restore the menu surface without toggling.\n";}
        }
        DestroyWindow(other);
    }
    if(!split) {
        const auto shape=CreateRectRgn(0,0,0,0);
        if (GetWindowRgn(overlay,shape)==ERROR || PtInRegion(shape,0,200) || !PtInRegion(shape,40,70)) {
            passed=false;std::cerr << "Overlay shape must exclude the backdrop and include panels.\n";
        }
        DeleteObject(shape);
    }
    send_click(overlay,host,WM_LBUTTONDOWN,40,70+dy,split);
    if (!(adjustable->enabled())) { passed = false; std::cerr << "Check failed at line " << __LINE__ << "\n"; }
    SendMessageW(overlay, WM_PAINT, 0, 0);
    send_click(overlay,host,WM_RBUTTONDOWN,40,70+dy,split);
    if (!(adjustable->enabled() && adjustable->distance == 5)) { passed = false; std::cerr << "Check failed at line " << __LINE__ << "\n"; }
    SendMessageW(overlay, WM_PAINT, 0, 0);
    send_click(overlay,host,WM_LBUTTONDOWN,100,130+dy,split);
    SendMessageW(overlay, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(999, 130+dy));
    SendMessageW(overlay, WM_LBUTTONUP, 0, MAKELPARAM(999, 130+dy));
    if (!(adjustable->distance == 7)) { passed = false; std::cerr << "Check failed at line " << __LINE__ << "\n"; }
    SendMessageW(overlay, WM_PAINT, 0, 0);
    send_click(overlay,host,WM_LBUTTONDOWN,100,130+dy,split);
    SendMessageW(overlay, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(-100, 130+dy));
    SendMessageW(overlay, WM_LBUTTONUP, 0, MAKELPARAM(-100, 130+dy));
    if (!(adjustable->distance == 3)) { passed = false; std::cerr << "Check failed at line " << __LINE__ << "\n"; }
    SendMessageW(overlay, WM_PAINT, 0, 0);
    send_click(overlay,host,WM_LBUTTONDOWN,40,70+dy,split);
    if (!(!adjustable->enabled())) { passed = false; std::cerr << "Check failed at line " << __LINE__ << "\n"; }
    if(split){
        SetWindowPos(host,nullptr,0,0,420,340,SWP_NOMOVE|SWP_NOZORDER|SWP_NOACTIVATE);
        pump_for(150);
        SendMessageW(overlay,WM_PAINT,0,0);
        const auto before=header_pixels(host);
        SendMessageW(overlay,WM_MOUSEWHEEL,MAKEWPARAM(0,static_cast<WORD>(-2*WHEEL_DELTA)),0);
        SendMessageW(overlay,WM_PAINT,0,0);
        if(!before || before!=header_pixels(host)){passed=false;std::cerr<<"Scrolling must not draw over the fixed header.\n";}
    }
    SendMessageW(overlay, WM_CLOSE, 0, 0);
    SendMessageW(overlay, WM_PAINT, 0, 0);
    if (!(!IsWindowVisible(overlay) && (!split || visible_panels(host)==0))) { passed = false; std::cerr << "Check failed at line " << __LINE__ << "\n"; }
    renderer.shutdown();
    manager.shutdown(); DestroyWindow(host); UnregisterClassW(c.lpszClassName, instance);
    std::cout << (passed ? "Menu toggle, settings and close passed.\n" : "Menu interaction failed.\n");
    return passed ? 0 : 1;
}






