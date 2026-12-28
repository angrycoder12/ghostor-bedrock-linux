#include "MenuInputGuard.hpp"
#include "SyntheticInput.hpp"
#include "HostCompatibility.hpp"
#include "NativePatchSet.hpp"
#include "../framework/Logger.hpp"
#include <atomic>
#include <cstring>
#include <cstddef>

namespace utility::integration {
namespace {
using RawData = decltype(&GetRawInputData);
using RawBuffer = decltype(&GetRawInputBuffer);
using CursorPosition = decltype(&GetCursorPos);
using CursorMove = decltype(&SetCursorPos);
using CursorClip = decltype(&ClipCursor);
using MouseCapture = decltype(&SetCapture);
using MouseFeed = void(__fastcall*)(void*, char, signed char, short, short, short, short, bool);
using MouseFeed71 = void(__fastcall*)(void*, char, signed char, short, short, short, short, std::uint32_t, bool);
struct State {
    std::atomic_bool blocked{};
    std::atomic<std::uint64_t> pointer{};
    std::atomic<std::uint32_t> mouse_position{};
    RawData raw_data{};
    RawBuffer raw_buffer{};
    CursorPosition cursor_position{};
    CursorMove cursor_move{};
    CursorClip cursor_clip{};
    MouseCapture mouse_capture{};
    MouseFeed mouse_feed{};
    MouseFeed71 mouse_feed71{};
    bool feed_installed{}, ready{}, cursor_was_hidden{};
};
// Hooks and their original functions remain valid for the lifetime of the
// pinned client, including callbacks already in flight during shutdown.
State& state() { static auto* s = new State; return *s; }
std::uint64_t pack(POINT p) noexcept {
    return std::uint32_t(p.x) | (std::uint64_t(std::uint32_t(p.y)) << 32);
}
POINT unpack(std::uint64_t p) noexcept { return {LONG(p), LONG(p >> 32)}; }

void suppress_mouse(RAWINPUT& input) noexcept {
    if (input.header.dwType != RIM_TYPEMOUSE) return;
    // Keep releases so opening while holding attack/use cannot leave a button
    // stuck. A zero relative sample changes neither absolute nor relative
    // position. The real Win32 pointer/messages still reach the overlay.
    constexpr USHORT releases = RI_MOUSE_LEFT_BUTTON_UP | RI_MOUSE_RIGHT_BUTTON_UP |
        RI_MOUSE_MIDDLE_BUTTON_UP | RI_MOUSE_BUTTON_4_UP | RI_MOUSE_BUTTON_5_UP;
    const auto up = static_cast<USHORT>(input.data.mouse.usButtonFlags & releases);
    input.data.mouse = {};
    input.data.mouse.usButtonFlags = up;
}
UINT WINAPI raw_data_hook(HRAWINPUT handle, UINT command, LPVOID data, PUINT size, UINT header_size) {
    auto& s = state();
    const UINT capacity = data && size ? *size : 0;
    const bool blocked = s.blocked.load();
    const auto result = s.raw_data(handle, command, data, size, header_size);
    // A keyboard record can be shorter than a mouse record. Observe only
    // Ghostor's tagged sprint press, without changing any keyboard data.
    if (command == RID_INPUT && data && header_size == sizeof(RAWINPUTHEADER) &&
        result != UINT(-1) && result >= sizeof(RAWINPUTHEADER) && result <= capacity) {
        auto& input = *static_cast<RAWINPUT*>(data);
        if (input.header.dwSize <= result) {
            observe_sprint_input(input);
            if ((blocked || s.blocked.load()) && input.header.dwSize >= offsetof(RAWINPUT, data) + sizeof(RAWMOUSE))
                suppress_mouse(input);
        }
    }
    return result;
}
UINT WINAPI raw_buffer_hook(PRAWINPUT data, PUINT size, UINT header_size) {
    auto& s = state();
    const UINT capacity = data && size ? *size : 0;
    const bool blocked = s.blocked.load();
    const auto count = s.raw_buffer(data, size, header_size);
    if (!data || count == UINT(-1) || header_size != sizeof(RAWINPUTHEADER)) return count;
    const bool block_mouse = blocked || s.blocked.load();
    auto* bytes = reinterpret_cast<unsigned char*>(data);
    std::size_t offset{};
    for (UINT i = 0; i < count && offset <= capacity && capacity - offset >= sizeof(RAWINPUTHEADER); ++i) {
        auto& input = *reinterpret_cast<RAWINPUT*>(bytes + offset);
        const auto length = input.header.dwSize;
        if (length < sizeof(RAWINPUTHEADER) || length > capacity - offset) break;
        observe_sprint_input(input);
        if (block_mouse && length >= offsetof(RAWINPUT, data) + sizeof(RAWMOUSE)) suppress_mouse(input);
        // Align the absolute address, as required even if the caller supplies
        // a DWORD-aligned (rather than QWORD-aligned) initial buffer.
        const auto begin = reinterpret_cast<std::uintptr_t>(bytes);
        constexpr auto mask = std::uintptr_t{sizeof(void*) - 1};
        offset = ((begin + offset + length + mask) & ~mask) - begin;
    }
    return count;
}
BOOL WINAPI cursor_position_hook(LPPOINT point) {
    auto& s = state();
    if (!point || !s.blocked.load()) return s.cursor_position(point);
    *point = unpack(s.pointer.load());
    return TRUE;
}
BOOL WINAPI cursor_move_hook(int x, int y) {
    auto& s = state();
    return s.blocked.load() ? TRUE : s.cursor_move(x, y);
}
BOOL WINAPI cursor_clip_hook(const RECT* rect) {
    auto& s = state();
    if (!s.blocked.load()) return s.cursor_clip(rect);
    // Wine may own its clipping window on the game's input thread. Release
    // it from that caller too, rather than merely refusing a replacement rect.
    // Never clear another foreground application's clipping rectangle.
    DWORD foreground_process{};
    GetWindowThreadProcessId(GetForegroundWindow(), &foreground_process);
    if (foreground_process == GetCurrentProcessId()) return s.cursor_clip(nullptr);
    return TRUE;
}
HWND WINAPI mouse_capture_hook(HWND window) {
    auto& s = state();
    if (!s.blocked.load()) return s.mouse_capture(window);
    // ReleaseCapture only affects the caller's capture. The overlay keeps
    // its own unmodified SetCapture import for dragging sliders.
    const auto previous = GetCapture();
    if (previous) ReleaseCapture();
    return previous;
}
bool filter_mouse(char button, signed char data, short& x, short& y, short& dx, short& dy, bool& motionless) {
    auto& s = state();
    if (s.blocked.load()) {
        // Native button IDs 1..3 are left/right/middle; ID 4 is wheel.
        if (button < 1 || button > 3 || data != 0) return false;
        const auto position = s.mouse_position.load();
        x = static_cast<short>(position); y = static_cast<short>(position >> 16);
        dx = dy = 0; motionless = true;
    } else s.mouse_position.store(std::uint16_t(x) | (std::uint32_t(std::uint16_t(y)) << 16));
    return true;
}
void __fastcall mouse_feed_hook(void* mouse, char button, signed char data, short x, short y,
                               short dx, short dy, bool motionless) {
    if (filter_mouse(button,data,x,y,dx,dy,motionless))
        state().mouse_feed(mouse, button, data, x, y, dx, dy, motionless);
}
void __fastcall mouse_feed_hook71(void* mouse, char button, signed char data, short x, short y,
                                 short dx, short dy, std::uint32_t extra, bool motionless) {
    if (filter_mouse(button,data,x,y,dx,dy,motionless))
        state().mouse_feed71(mouse, button, data, x, y, dx, dy, extra, motionless);
}
void jump(unsigned char* output, const void* destination) noexcept {
    output[0] = 0xFF; output[1] = 0x25; std::memset(output + 2, 0, 4);
    std::memcpy(output + 6, &destination, sizeof(destination));
}
bool install_feed() noexcept {
    auto& s = state();
    if (s.feed_installed) return true;
    constexpr unsigned char prologue[]{0x41,0x57,0x41,0x56,0x41,0x55,0x41,0x54,0x56,0x57,0x55,0x53,0x48,0x83,0xEC,0x48};
    const auto layout = current_layout();
    if (layout != HostLayout::bedrock65 && layout != HostLayout::bedrock71) return false;
    const bool newer = layout == HostLayout::bedrock71;
    auto* target = reinterpret_cast<unsigned char*>(GetModuleHandleW(nullptr)) + (newer ? 0xF4A630 : 0x427530);
    if (std::memcmp(target, prologue, sizeof(prologue))) return false;
    // Same stack frame in both versions, different argument lists. Verify the
    // argument loads through the final flag before picking a callback ABI.
    constexpr unsigned char args65[]{
        0x44,0x89,0xcf,0x44,0x89,0xc3,0x89,0xd5,0x48,0x89,0xce,
        0x44,0x0f,0xb7,0xa4,0x24,0xc0,0,0,0,0x44,0x0f,0xb7,0xac,0x24,0xb8,0,0,0,
        0x44,0x0f,0xb7,0xbc,0x24,0xb0,0,0,0,0x0f,0xb6,0x84,0x24,0xc8,0,0,0};
    constexpr unsigned char args71[]{
        0x44,0x89,0xcf,0x44,0x89,0xc3,0x89,0xd5,0x48,0x89,0xce,0x44,0x8b,0xb4,0x24,0xc8,0,0,0,
        0x44,0x0f,0xb7,0xa4,0x24,0xc0,0,0,0,0x44,0x0f,0xb7,0xac,0x24,0xb8,0,0,0,
        0x44,0x0f,0xb7,0x84,0x24,0xb0,0,0,0,0x0f,0xb6,0x84,0x24,0xd0,0,0,0};
    if (std::memcmp(target+sizeof(prologue),newer?args71:args65,newer?sizeof(args71):sizeof(args65))) return false;
    auto* relay = static_cast<unsigned char*>(VirtualAlloc(nullptr, 30, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    if (!relay) return false;
    // All displaced instructions are register pushes or stack adjustment.
    std::memcpy(relay, prologue, sizeof(prologue)); jump(relay + 16, target + 16);
    DWORD protection{};
    if (!VirtualProtect(relay, 30, PAGE_EXECUTE_READ, &protection) || !FlushInstructionCache(GetCurrentProcess(), relay, 30)) {
        VirtualFree(relay, 0, MEM_RELEASE); return false;
    }
    NativePatchSet::Patch patch{}; patch.address = target; patch.size = 16;
    std::memcpy(patch.before.data(), prologue, 16); patch.after.fill(0x90);
    jump(patch.after.data(), newer ? reinterpret_cast<void*>(&mouse_feed_hook71) : reinterpret_cast<void*>(&mouse_feed_hook));
    if (newer) s.mouse_feed71 = reinterpret_cast<MouseFeed71>(relay);
    else s.mouse_feed = reinterpret_cast<MouseFeed>(relay);
    if (!NativePatchSet::apply({patch})) {
        s.mouse_feed = nullptr; s.mouse_feed71 = nullptr; VirtualFree(relay, 0, MEM_RELEASE); return false;
    }
    s.feed_installed = true;
    return true;
}
struct Import { void* original; void* replacement; unsigned bit; };
// Only these three consumers are touched. In particular the overlay's import
// table and user32's exports are untouched, as are all other applications.
bool install_imports(HMODULE module, unsigned& found) noexcept {
    if (!module) return true;
    HMODULE pinned{};
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
        reinterpret_cast<LPCWSTR>(module), &pinned)) return false;
    auto& s = state();
    const Import imports[]{
        {reinterpret_cast<void*>(s.raw_data), reinterpret_cast<void*>(&raw_data_hook), 1},
        {reinterpret_cast<void*>(s.raw_buffer), reinterpret_cast<void*>(&raw_buffer_hook), 2},
        {reinterpret_cast<void*>(s.cursor_position), reinterpret_cast<void*>(&cursor_position_hook), 4},
        {reinterpret_cast<void*>(s.cursor_move), reinterpret_cast<void*>(&cursor_move_hook), 8},
        {reinterpret_cast<void*>(s.cursor_clip), reinterpret_cast<void*>(&cursor_clip_hook), 16},
        {reinterpret_cast<void*>(s.mouse_capture), reinterpret_cast<void*>(&mouse_capture_hook), 32}};
    auto* base = reinterpret_cast<unsigned char*>(module);
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew < 64 || dos->e_lfanew > 0x100000) return false;
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE || nt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC) return false;
    const auto image_size = nt->OptionalHeader.SizeOfImage;
    const auto& directory = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!directory.VirtualAddress || !directory.Size) return true;
    if (directory.VirtualAddress > image_size || directory.Size > image_size - directory.VirtualAddress) return false;
    auto* descriptors = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR*>(base + directory.VirtualAddress);
    for (std::size_t d = 0; d < directory.Size / sizeof(*descriptors) && descriptors[d].Name; ++d) {
        auto rva = std::size_t(descriptors[d].FirstThunk);
        if (!rva) continue;
        for (; rva <= image_size && image_size - rva >= sizeof(void*); rva += sizeof(void*)) {
            auto** slot = reinterpret_cast<void**>(base + rva);
            // Even a failed CMPXCHG requires writable memory. The read must be
            // an ordinary atomic load while the import page is read-only.
            auto* current = std::atomic_ref<void*>(*slot).load();
            if (!current) break;
            for (const auto& item : imports) {
                if (current == item.replacement) { found |= item.bit; break; }
                if (current != item.original) continue;
                DWORD previous{};
                if (!VirtualProtect(slot, sizeof(void*), PAGE_READWRITE, &previous)) return false;
                const auto replaced = InterlockedCompareExchangePointer(slot, item.replacement, item.original);
                DWORD ignored{}; const bool restored = VirtualProtect(slot, sizeof(void*), previous, &ignored) != FALSE;
                if (!restored || (replaced != item.original && replaced != item.replacement)) return false;
                found |= item.bit;
                break;
            }
        }
    }
    return true;
}
bool install() noexcept {
    if (!supported_current_host(true) || supported_current_host()) return false;
    auto& s = state();
    if (!s.raw_data) {
        // Resolve before publishing any callback. Do not use patched consumers
        // to obtain original functions, and never hold loader locks in hooks.
        const auto user32 = GetModuleHandleW(L"user32.dll");
        s.raw_data = reinterpret_cast<RawData>(GetProcAddress(user32, "GetRawInputData"));
        s.raw_buffer = reinterpret_cast<RawBuffer>(GetProcAddress(user32, "GetRawInputBuffer"));
        s.cursor_position = reinterpret_cast<CursorPosition>(GetProcAddress(user32, "GetCursorPos"));
        s.cursor_move = reinterpret_cast<CursorMove>(GetProcAddress(user32, "SetCursorPos"));
        s.cursor_clip = reinterpret_cast<CursorClip>(GetProcAddress(user32, "ClipCursor"));
        s.mouse_capture = reinterpret_cast<MouseCapture>(GetProcAddress(user32, "SetCapture"));
    }
    if (!s.raw_data || !s.raw_buffer || !s.cursor_position || !s.cursor_move || !s.cursor_clip || !s.mouse_capture) return false;
    HMODULE pinned{};
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
        reinterpret_cast<LPCWSTR>(&set_menu_input_guard), &pinned)) return false;
    unsigned game{}, redist{}, wine{};
    // Rescan on each opening: GameInput may load after injection at the menu.
    const auto redist_module = GetModuleHandleW(L"GameInputRedist.dll");
    return install_imports(GetModuleHandleW(nullptr), game) &&
        install_imports(redist_module, redist) &&
        install_imports(GetModuleHandleW(L"gameinput.dll"), wine) &&
        (game & 21) == 21 && (!redist_module || (redist & 7) == 7) && install_feed();
}
}
bool set_menu_input_guard(bool open, bool restore_cursor) noexcept {
    auto& s = state();
    if (open) {
        if (s.blocked.load()) return s.ready;
        s.ready = install();
        if (!s.ready) {
            Logger::instance().info("Menu mouse capture unavailable: input signatures/imports did not match.");
            return false;
        }
        POINT pointer{};
        if (!s.cursor_position(&pointer)) return false;
        s.pointer.store(pack(pointer));
        CURSORINFO cursor{}; cursor.cbSize = sizeof(cursor);
        s.cursor_was_hidden = GetCursorInfo(&cursor) && !(cursor.flags & CURSOR_SHOWING);
        s.blocked.store(true);
        s.cursor_clip(nullptr);
        return true;
    }
    if (s.blocked.load()) {
        // Only return a captured in-world cursor while Minecraft still has
        // focus. Eject/focus loss must never warp the pointer in another app.
        if (restore_cursor && s.cursor_was_hidden) {
            const auto pointer = unpack(s.pointer.load());
            s.cursor_move(pointer.x, pointer.y);
            // Do not restore an old clip rectangle. Minecraft may recapture
            // through its normal input path after the menu has closed.
        }
        s.blocked.store(false);
    }
    return s.ready;
}
}
