#pragma once
#include "EspFrame.hpp"
#include <Windows.h>
#include <cstring>
#include <filesystem>
#include <vector>
#include <string_view>

namespace utility::integration {
// One writer on the HUD thread. The launcher removes the per-session file
// name after initialization. Both views remain valid until unmapped.
class EspPublisher final {
    esp::Header* view_{};
    bool showing_{}, hud_visible_{};
    std::uint32_t last_heartbeat_{}, first_visible_{};
    ULONGLONG last_alive_{};
    esp::Hud* hud() const noexcept {
        return reinterpret_cast<esp::Hud*>(reinterpret_cast<char*>(view_)+esp::hud_offset);
    }

    void store(const esp::Frame& frame, const esp::Line* lines) noexcept {
        std::atomic_ref sequence(view_->sequence);
        sequence.fetch_add(1, std::memory_order_acq_rel);
        view_->frame = frame;
        if (frame.count)
            std::memcpy(view_+1, lines, frame.count * sizeof(esp::Line));
        sequence.fetch_add(1, std::memory_order_release);
    }

public:
    EspPublisher() = default;
    EspPublisher(const EspPublisher&) = delete;
    EspPublisher& operator=(const EspPublisher&) = delete;
    bool open(HMODULE module) noexcept {
        try {
            std::wstring path(32768, L'\0');
            const auto n = GetModuleFileNameW(module, path.data(), static_cast<DWORD>(path.size()));
            if (!n || n >= path.size()) return false;
            path.resize(n);
            const auto file = std::filesystem::path(path).parent_path().parent_path() /
                              L"logs" / L"playeresp-v2.frame";
            const auto handle = CreateFileW(file.c_str(), GENERIC_READ | GENERIC_WRITE,
                FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (handle == INVALID_HANDLE_VALUE) return false;
            LARGE_INTEGER size{};
            const auto mapping = GetFileSizeEx(handle, &size) && size.QuadPart == esp::bytes
                ? CreateFileMappingW(handle, nullptr, PAGE_READWRITE, 0, 0, nullptr) : nullptr;
            CloseHandle(handle);
            if (!mapping) return false;
            view_ = static_cast<esp::Header*>(MapViewOfFile(mapping, FILE_MAP_WRITE, 0, 0, esp::bytes));
            CloseHandle(mapping);
            if (view_) store({}, nullptr);
            return view_ != nullptr;
        } catch (...) { return false; }
    }
    bool web_frame(POINT origin, int width, int height, std::string_view json) noexcept {
        if (!view_) return false;
        auto* h=hud();
        if (json.size()>sizeof(h->json)) { width=height=0; json={}; }
        std::atomic_ref sequence(h->sequence);
        sequence.fetch_add(1,std::memory_order_acq_rel);
        h->x=origin.x; h->y=origin.y; h->width=width; h->height=height;
        h->length=static_cast<std::uint32_t>(json.size());
        if (!json.empty()) std::memcpy(h->json,json.data(),json.size());
        const auto published = sequence.fetch_add(1,std::memory_order_release) + 1;
        if (width <= 0) {
            hud_visible_ = false;
            last_alive_ = 0;
            return false;
        }
        if (!hud_visible_) {
            first_visible_ = published;
            hud_visible_ = true;
        }
        // A delayed WebKit callback from before Escape must never hide the
        // fallback. Only accept a frame displayed during this visible session.
        const auto beat=std::atomic_ref(h->heartbeat).load(std::memory_order_acquire);
        const auto now=GetTickCount64();
        if (beat && beat != last_heartbeat_ && beat - first_visible_ < 0x80000000u) {
            last_heartbeat_ = beat;
            last_alive_ = now;
        }
        return last_alive_ && now - last_alive_ < 500;
    }
    void hide_web() noexcept {
        if (hud_visible_) web_frame({},0,0,{});
    }
    void hide() noexcept {
        if (showing_) store({}, nullptr);
        showing_ = false;
    }
    void close() noexcept {
        if (view_) {
            web_frame({},-1,0,{});
            esp::Frame shutdown{};
            shutdown.width = -1;
            store(shutdown, nullptr);
            UnmapViewOfFile(view_);
        }
        showing_ = false;
        view_ = nullptr;
    }
    void publish(POINT origin, RECT canvas, RECT navigation, RECT list,
                 const esp::Drawing& drawing) noexcept {
        const auto& lines = drawing.lines;
        if (!view_ || lines.empty() || lines.size() > esp::max_lines) { hide(); return; }
        const auto rect = [](RECT r) -> esp::Rect { return {r.left, r.top, r.right, r.bottom}; };
        store({static_cast<std::uint32_t>(lines.size()), origin.x, origin.y, canvas.right, canvas.bottom,
               rect(navigation), rect(list), drawing.refresh}, lines.data());
        showing_ = true;
    }
};
}
