#include "integration/Renderer.hpp"
#include "framework/ModuleManager.hpp"
#include <Windows.h>
#include <memory>
#include <string>
#include <cstdio>

class PreviewModule final: public utility::Module {
    std::string label_;utility::ModuleCategory category_;
public:
    PreviewModule(const char* label,utility::ModuleCategory category):label_(label),category_(category){}
    std::string_view name()const noexcept override{return label_;}
    utility::ModuleCategory category()const noexcept override{return category_;}
    bool available()const noexcept override{return false;}
};
LRESULT CALLBACK procedure(HWND window,UINT message,WPARAM wp,LPARAM lp) {
    if(message==WM_PAINT){
        PAINTSTRUCT ps{};const auto dc=BeginPaint(window,&ps);RECT r{};GetClientRect(window,&r);
        const auto brush=CreateSolidBrush(RGB(40,135,110));FillRect(dc,&r,brush);DeleteObject(brush);
        SetBkMode(dc,TRANSPARENT);SetTextColor(dc,RGB(255,255,255));
        const wchar_t text[]=L"PREVIEW BACKGROUND — this green area should remain visible around Ghostor panels";
        TextOutW(dc,20,320,text,static_cast<int>(std::size(text)-1));EndPaint(window,&ps);return 0;
    }
    if(message==WM_DESTROY){PostQuitMessage(0);return 0;}
    return DefWindowProcW(window,message,wp,lp);
}
int main(){
    SetProcessDPIAware();
    const auto instance=GetModuleHandleW(nullptr);
    WNDCLASSW c{};c.hInstance=instance;c.lpfnWndProc=procedure;c.lpszClassName=L"GhostorPreviewHost";RegisterClassW(&c);
    const auto window=CreateWindowW(c.lpszClassName,L"Ghostor rendering preview",WS_OVERLAPPEDWINDOW|WS_VISIBLE,200,100,1100,650,nullptr,nullptr,instance,nullptr);
    UpdateWindow(window);SetForegroundWindow(window);
    utility::ModuleManager manager;
    for(int i=0;i<7;++i)manager.add(std::make_unique<PreviewModule>("Unavailable feature",static_cast<utility::ModuleCategory>(i)));
    utility::integration::Renderer renderer;renderer.set_compatibility_mode(true);
    if(!renderer.initialize(instance,manager))return 1;
    HWND overlay{};
    EnumWindows([](HWND w,LPARAM context)->BOOL {
        DWORD pid{};GetWindowThreadProcessId(w,&pid);wchar_t name[100]{};GetClassNameW(w,name,100);
        if(pid==GetCurrentProcessId()&&!wcscmp(name,L"BedrockUtilityFrameworkOverlay")){*reinterpret_cast<HWND*>(context)=w;return FALSE;}return TRUE;
    },reinterpret_cast<LPARAM>(&overlay));
    const auto start=GetTickCount64();
    wchar_t recovery_flag[2]{};
    const bool recovery=GetEnvironmentVariableW(L"GHOSTOR_PREVIEW_RECOVERY",recovery_flag,2)!=0;
    const auto deadline=start+(recovery?28000:60000);
    int recovery_step{};
    bool opened_after_mapping=false;
    ULONGLONG diagnostic_tick{};
    while(GetTickCount64()<deadline&&IsWindow(window)){
        MSG message{};while(PeekMessageW(&message,nullptr,0,0,PM_REMOVE)){TranslateMessage(&message);DispatchMessageW(&message);}
        if(!opened_after_mapping && GetTickCount64()-start>2000) {
            SetForegroundWindow(window);
            SendMessageW(overlay,WM_APP+41,0,0);
            opened_after_mapping=true;
        }
        if(recovery && recovery_step<6 && GetTickCount64()-start>=static_cast<ULONGLONG>(6000+(recovery_step/2)*6000+(recovery_step%2)*2000)){
            if(recovery_step%2){ShowWindow(window,SW_SHOW);SetForegroundWindow(window);}
            else ShowWindow(window,SW_HIDE);
            std::printf("recovery step %d\n",++recovery_step);std::fflush(stdout);
        }
        if(GetTickCount64()-diagnostic_tick>1000){
            diagnostic_tick=GetTickCount64();RECT rect{},host_rect{},bounds{};GetWindowRect(overlay,&rect);GetWindowRect(window,&host_rect);
            const auto shape=CreateRectRgn(0,0,0,0);GetWindowRgn(overlay,shape);GetRgnBox(shape,&bounds);DeleteObject(shape);
            std::printf("host=%p overlay=%p foreground=%p visible=%d overlay rect=%ld,%ld,%ld,%ld host rect=%ld,%ld,%ld,%ld region=%ld,%ld,%ld,%ld\n",window,overlay,GetForegroundWindow(),IsWindowVisible(overlay),rect.left,rect.top,rect.right,rect.bottom,host_rect.left,host_rect.top,host_rect.right,host_rect.bottom,bounds.left,bounds.top,bounds.right,bounds.bottom);std::fflush(stdout);
            int panels{};EnumWindows([](HWND w,LPARAM context)->BOOL {
                DWORD pid{};GetWindowThreadProcessId(w,&pid);wchar_t name[100]{};GetClassNameW(w,name,100);
                if(pid==GetCurrentProcessId() && !wcscmp(name,L"GhostorLinuxPanel") && IsWindowVisible(w))++*reinterpret_cast<int*>(context);
                return TRUE;
            },reinterpret_cast<LPARAM>(&panels));
            std::printf("visible panels=%d\n",panels);std::fflush(stdout);
        }
        Sleep(10);
    }
    renderer.shutdown();if(IsWindow(window))DestroyWindow(window);return 0;
}
